/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

// QuantBot MCV deployment and colonisation: rock expansion sites, formations, expansion cover,
// lost colonists and colonist escorts.

#include "QuantBotInternal.h"

#include <players/AgentSeat.h>

#include <FormationOrders.h>

#include <array>
#include <iterator>
#include <players/QuantBotFieldExpansionPolicy.h>
#include <players/CityExpansionPolicy.h>
#include <players/CityLessonsPolicy.h>
#include <dunecity/RefineryPlacement.h>
#include <players/QuantBotBuildPass.h>
#include <sand.h>
#include <MapSeed.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/FileManager.h>

bool QuantBot::fieldExpansionActive() const {
    if (botConfig().force.spiceFieldExpansion <= 0 || gameMode != GameMode::Custom
        || builderOnly() || campaignPolicyApplies()
        || ModManager::instance().isTornieFamilyContentActive()) return false;
    if (!fieldExpansionInitialSpice) {
        // Immutable terrain: spills from destroyed harvesters must not activate
        // the experiment on an initially no-spice map.
        const auto& setup = getGameInitSettings();
        auto file = setup.getFiledata().empty() ? pFileManager->openFile(setup.getFilename())
            : sdl2::RWops_ptr(SDL_RWFromConstMem(setup.getFiledata().data(), int(setup.getFiledata().size())));
        INIFile source(file.get());
        bool spice = !source.getStringValue("MAP", "Field").empty();
        if (source.getIntValue("BASIC", "Version", 1) >= 2) {
            for (int y = 0; y < getMap().getSizeY() && !spice; ++y) {
                const auto row = source.getStringValue("MAP", fmt::sprintf("%.3d", y));
                spice = row.find_first_of("~+gGrRlLwW") != std::string::npos;
            }
        } else {
            Uint16 seedMap[64 * 64];
            createMapWithSeed(source.getIntValue("MAP", "Seed", 0), seedMap);
            const int scale = source.getIntValue("BASIC", "MapScale", 0);
            const int offset = scale == 1 ? 16 : scale == 2 ? 11 : 1;
            for (int y = 0; y < getMap().getSizeY() && !spice; ++y)
                for (int x = 0; x < getMap().getSizeX(); ++x) {
                    const int terrain = seedMap[(y + offset) * 64 + x + offset] >> 4;
                    if (terrain == 0xb || terrain == 0xc) { spice = true; break; }
                }
        }
        fieldExpansionInitialSpice = spice;
    }
    return *fieldExpansionInitialSpice;
}

QuantBot::FieldExpansionPlan QuantBot::surveyFieldExpansion(const MCV* mcv) {
    using namespace QuantBotFieldExpansionPolicy;
    FieldExpansionPlan plan;
    if (!fieldExpansionActive() || getHouse()->getNumItems(Structure_ConstructionYard) == 0) return plan;
    const int w = getMap().getSizeX(), h = getMap().getSizeY();
    const auto* mainYard = getObject(mainConstructionYardID());
    if (!mainYard) return plan;
    const Coord home = mainYard->getLocation();
    std::vector<uint8_t> passable(w * h), local(w * h, 0), contested(w * h, 0);
    std::vector<int> starts;
    std::vector<const StructureBase*> refineries;
    auto stamp = [&](std::vector<uint8_t>& grid, Coord at, int radius) {
        for (int y = std::max(0, at.y - radius); y <= std::min(h - 1, at.y + radius); ++y)
            for (int x = std::max(0, at.x - radius); x <= std::min(w - 1, at.x + radius); ++x)
                grid[y * w + x] = 1;
    };
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const auto* tile = getMap().getTile(x,y);
        passable[y * w + x] = !tile->isMountain() && !planningHasStructure(tile);
    }
    const bool honest = honestEnemyKnowledgeActive();
    for (const auto* structure : getStructureList()) {
        if (honest && (!structure->getOwner()
            || structure->getOwner()->getTeamID() != getHouse()->getTeamID())) continue;
        if (!structure->getOwner() || structure->getHealth() <= 0) continue;
        const auto at = structure->getLocation(), size = structure->getStructureSize();
        if (structure->getOwner() == getHouse()) {
            if (structure->acceptsHarvesterDropoff()) {
                refineries.push_back(structure);
                stamp(local, at, kLocalRadius);
            }
            if (structure->acceptsHarvesterDropoff() || structure->getItemID() == Structure_ConstructionYard)
                for (int y = std::max(0,at.y - 1); y <= std::min(h - 1,at.y + size.y); ++y)
                    for (int x = std::max(0,at.x - 1); x <= std::min(w - 1,at.x + size.x); ++x)
                        if (passable[y * w + x]) starts.push_back(y * w + x);
        } else if (structure->getOwner()->getTeamID() != getHouse()->getTeamID()) {
            const bool economy = structure->acceptsHarvesterDropoff()
                || structure->getItemID() == Structure_ConstructionYard;
            if (economy || structure->getItemID() == Structure_GunTurret || structure->getItemID() == Structure_RocketTurret)
                stamp(contested, at, economy ? 20 : std::max(12,int(structure->getWeaponRange()) + 2));
        }
    }
    if (!honest) for (const auto* unit : getUnitList())
        if (unit->getOwner() && unit->getHealth() > 0 && unit->isActive()
            && unit->getOwner()->getTeamID() != getHouse()->getTeamID()
            && unit->getLocation().isValid()
            && (QuantBotInternal::mobileCombatItem(unit->getItemID()) || QuantBotInternal::harvesterItem(unit->getItemID())))
            stamp(contested, unit->getLocation(), 12);
    if (honest) for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
        if (!QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
            || !QuantBotKnowledge::retained(contact, getGameCycleCount())) continue;
        if (contact.structure) {
            const bool economy = RefineryPlacement::refinery(contact.item) || contact.item == Structure_ConstructionYard;
            if (economy || contact.item == Structure_GunTurret || contact.item == Structure_RocketTurret)
                stamp(contested, contact.location, economy ? 20 : std::max(12, contact.range + 2));
        } else if (QuantBotInternal::mobileCombatItem(contact.item) || QuantBotInternal::harvesterItem(contact.item))
            stamp(contested, contact.location, 12);
    }
    if (mcv && mcv->getLocation().isValid()) starts = {mcv->getY() * w + mcv->getX()};
    const auto reach = reachable(w,h,passable,starts);
    int competitors = 0;
    for (const auto& row : getGameInitSettings().getHouseInfoList())
        if (!row.playerInfoList.empty()) ++competitors;
    competitors = std::max(1,competitors);
    int64_t total = 0;
    std::vector<int64_t> prefix((w + 1) * (h + 1), 0);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const int at = y * w + x;
        const int spice = !reach[at] ? 0 : honest ? knownSpiceAmount(Coord(x,y)).value_or(0)
            : getMap().getTile(x,y)->getSpice().lround();
        total += spice;
        if (local[at]) plan.localSpice += spice;
        const int64_t available = contested[at] || local[at] ? 0 : spice;
        prefix[(y + 1) * (w + 1) + x + 1] = available + prefix[y * (w + 1) + x + 1]
            + prefix[(y + 1) * (w + 1) + x] - prefix[y * (w + 1) + x];
    }
    plan.sharedSpice = static_cast<int>(std::min<int64_t>(std::numeric_limits<int>::max(),total / competitors));
    auto stock = [&](Coord at) {
        const int x0 = std::max(0,at.x - kFieldRadius), x1 = std::min(w,at.x + kFieldRadius + 1);
        const int y0 = std::max(0,at.y - kFieldRadius), y1 = std::min(h,at.y + kFieldRadius + 1);
        return prefix[y1 * (w + 1) + x1] - prefix[y0 * (w + 1) + x1]
            - prefix[y1 * (w + 1) + x0] + prefix[y0 * (w + 1) + x0];
    };
    // A colony refinery goes by the sand; inland is only for a field without one such site.
    bool shore = true;
    auto legal = [&](Uint32 item, Coord at, bool inRange) {
        const auto size = getStructureSize(item);
        return planningOkayToPlaceStructure(at.x,at.y,size.x,size.y,false,inRange ? getHouse() : nullptr,true)
            && (!shore || !RefineryPlacement::refinery(item)
                || RefineryPlacement::roadFreeSandSides(getMap(), at.x, at.y, size.x, size.y, planningOccupancy()))
            && !overlapsReservedStructure(at.x,at.y,size.x,size.y)
            && !nearRecentStructureLoss(at.x,at.y,size.x,size.y)
            && preservesGroundAccess(item,at) && dangerAt(at,size) == 0;
    };
    // A remote working refinery gets a permanent guard after its escort's trip.
    for (const auto* ref : refineries) {
        const Coord at = ref->getLocation();
        if (blockDistance(home,at) <= kLocalRadius) continue;
        bool hasSpice = false;
        for (int y = std::max(0,at.y - kFieldRadius); y <= std::min(h - 1,at.y + kFieldRadius) && !hasSpice; ++y)
            for (int x = std::max(0,at.x - kFieldRadius); x <= std::min(w - 1,at.x + kFieldRadius); ++x)
                if (reach[y * w + x] && (honest ? knownSpiceAmount(Coord(x,y)).value_or(0) > 0
                    : getMap().getTile(x,y)->hasSpice())) { hasSpice = true; break; }
        if (!hasSpice) continue;
        bool covered = false;
        for (const auto* s : getStructureList())
            if (s->getOwner() == getHouse() && s->getHealth() > 0
                && (s->getItemID() == Structure_GunTurret || s->getItemID() == Structure_RocketTurret)
                && blockDistance(at,s->getLocation()) <= 6) { covered = true; break; }
        if (!covered) for (const auto& reservation : plannedStructures())
            if ((reservation.second.item == Structure_GunTurret || reservation.second.item == Structure_RocketTurret)
                && blockDistance(at,reservation.second.location) <= 6) { covered = true; break; }
        if (covered) continue;
        for (int y = std::max(0,at.y - 3); y <= std::min(h - 1,at.y + 4); ++y)
            for (int x = std::max(0,at.x - 3); x <= std::min(w - 1,at.x + 4); ++x)
                if (legal(Structure_GunTurret,Coord(x,y),true)) { plan.guard = Coord(x,y); break; }
        if (plan.guard.isValid()) break;
    }
    const int threshold = botConfig().force.spiceFieldExpansion;
    if (!due(threshold,plan.localSpice,int(refineries.size()),plan.sharedSpice)) return plan;
    const auto refSize = getStructureSize(Structure_Refinery);
    int bestDistance = std::numeric_limits<int>::max();
    const int yardLimit = getGameInitSettings().getGameOptions().maximumNumberOfConstructionYardsOverride;
    const bool canAddYard = (yardLimit <= 0 || getHouse()->getNumItems(Structure_ConstructionYard) < yardLimit)
        && getHouse()->getNumItems(Structure_HeavyFactory) > 0;
    const auto survey = [&] {
        for (int y = 0; y + refSize.y <= h; ++y) for (int x = 0; x + refSize.x <= w; ++x) {
            const Coord at(x,y);
            if (local[y * w + x] || contested[y * w + x] || !reach[y * w + x]) continue;
            const int distance = blockDistance(home,at).lround();
            if (distance >= bestDistance) continue;
            const auto available = stock(at);
            if (available < threshold || !legal(Structure_Refinery,at,false)) continue;
            if (legal(Structure_Refinery,at,true)) {
                plan.refinery = at; plan.yard = Coord::Invalid();
            } else {
                if (!canAddYard || available < int64_t(threshold) * 2) continue;
                Coord yard = Coord::Invalid();
                for (const Coord offset : {Coord(-3,0),Coord(refSize.x + 1,0),Coord(0,-3),Coord(0,refSize.y + 1)}) {
                    const Coord site = at + offset;
                    if (getMap().tileExists(site) && getMap().tileExists(site.x + 1,site.y + 1)
                        && reach[site.y * w + site.x] && !contested[site.y * w + site.x]
                        && legal(Structure_ConstructionYard,site,false)
                        && (!mcv || mcvSiteUsable(mcv,site))) { yard = site; break; }
                }
                if (!yard.isValid()) continue;
                plan.yard = yard; plan.refinery = Coord::Invalid();
            }
            bestDistance = distance;
            plan.fieldSpice = static_cast<int>(std::min<int64_t>(available,std::numeric_limits<int>::max()));
        }
    };
    survey();
    if (bestDistance == std::numeric_limits<int>::max()) {
        shore = false;
        survey();
    }
    traceDecision("spice_field_expansion",AITelemetry::Record()
        .set("local_spice",plan.localSpice).set("shared_spice",plan.sharedSpice).set("field_spice",plan.fieldSpice)
        .set("refinery_x",plan.refinery.x).set("refinery_y",plan.refinery.y)
        .set("yard_x",plan.yard.x).set("yard_y",plan.yard.y).set("threshold",threshold));
    return plan;
}

bool QuantBot::manageFieldExpansionMcv(const MCV* mcv) {
    if (!fieldExpansionActive() || getHouse()->getNumItems(Structure_ConstructionYard) == 0) return false;
    // A native colonist may already have a saved destination. It is not a
    // spice mission unless the current depletion survey selects a new field.
    const auto plan = surveyFieldExpansion(mcv);
    if (!plan.yard.isValid()) return false;
    const Uint32 id = mcv->getObjectID(), now = getGameCycleCount();
    auto it = mcvExpansionSites.find(id);
    Coord target = it == mcvExpansionSites.end() ? Coord::Invalid() : it->second;
    if (target != plan.yard || !mcvSiteUsable(mcv,target)) {
        if (mcvSurveyCycles.count(id) && now - mcvSurveyCycles[id] < MILLI2CYCLES(5000)) return true;
        mcvSurveyCycles[id] = now;
        target = plan.yard;
        mcvExpansionSites[id] = target;
        colonistEscortCycle = std::numeric_limits<Uint32>::max();
    }
    if (mcv->getLocation() == target) {
        if (mcvMayDeployHere(mcv,true) && doDeploy(mcv)) {
            mcvExpansionSites.erase(id); mcvSurveyCycles.erase(id);
            clearPlacementCache();
        } else if (botConfig().force.clearMcvFootprint) clearMcvFootprint(mcv);
        return true;
    }
    bool gathered = true;
    const int escorts = colonistEscortCount(mcv,&gathered);
    // Assemble before departure, but do not strand a trip already away from home.
    if (blockDistance(mcv->getLocation(),findBaseCentre(getHouse()->getHouseID())) <= 12
        && (escorts == 0 || !gathered)) return true;
    doMove2Pos(mcv,target.x,target.y,true);
    return true;
}

Coord QuantBot::findRockExpansionSite(const MCV* mcv, bool needsLocalSpace) {
    // The base survey notices colonists that died on the way since it last
    // ran; colonySiteOpen() holds further ones back while that is remembered.
    if(!mcv) recordLostColonists();
    // A per-MCV query is a trip about to start, so the shut gates refuse it
    // before the survey costs anything. The lost-colonist hold stops new
    // colonists, not one already bought that has no footprint at home
    // (needsLocalSpace): parking that MCV until the losses age out is the
    // idle MCV this rule must never create. The base survey always runs to
    // the end: it measures how much room the base has left, which tells
    // production the city has nowhere left to build, and it reports whether
    // new rock exists at all while colonising it is blocked, which keeps
    // production yards from stacking on the home rock in the meantime.
    // Whether a colonist may set out for that rock is colonySiteOpen()'s
    // decision.
    if(mcv && ((!needsLocalSpace && colonistsLost()>=kRepeatedYardLossLimit)
            || !expansionDefenceReady(needsLocalSpace)))
        return Coord::Invalid();
    AITelemetry::PerformanceScope survey("ai.rock_survey.anchor_field",
        getGameCycleCount(), getHouse()->getHouseID());
    const int w=getMap().getSizeX(),h=getMap().getSizeY();
    const bool civWars=isCivWarsMatch();
    const int end=w/4;
    std::array<bool,NUM_HOUSES> alliedHouses{};
    if(civWars) for(int i=0;i<NUM_HOUSES;++i)
        if(const auto* house=getHouse(i);house&&!house->isNatives()&&house->getTeamID()==getHouse()->getTeamID())
            alliedHouses[i]=true;
    // Map::isWithinBuildRange() is a box dilation of the owned-tile set, but it
    // is evaluated pointwise: BUILDRANGE 2 means a 5x5 probe for every rock
    // tile on the map. One summed-area table over the anchor indicator answers
    // the same question in four lookups. isConstructionAnchor() is exactly
    // tileOwner==houseID, and getTile_internal() simply skips off-map probes,
    // which is the same clipping the box query performs — so the predicate is
    // unchanged for every input, including map edges.
    const DuneCity::BoxAnyField& anchors=anchorField();
    survey.next("ai.rock_survey.tilescan");
    // The loss tests per tile, stamped once from the loss history instead of
    // walking the whole history for each of the w*h tiles: blocked[] is
    // nearRecentStructureLoss(x,y,1,1) (each loss marks the tiles its test can
    // accept), yardLosses[] counts lostYardsNear(x,y,kRepeatedYardLossRadius).
    std::vector<char> blocked(static_cast<size_t>(w)*h,0);
    std::vector<int> yardLosses(static_cast<size_t>(w)*h,0);
    const Uint32 now=getGameCycleCount();
    for(const auto& loss:recentStructureLosses) {
        const Coord at=loss.location,size=loss.size;
        for(int y=std::max(0,at.y-1);y<=std::min(h-1,at.y+size.y);++y)
            for(int x=std::max(0,at.x-1);x<=std::min(w-1,at.x+size.x);++x)
                if(CityPlacementPolicy::recentLossBlocks(x,y,1,1,at.x,at.y,size.x,size.y,now-loss.cycle,MILLI2CYCLES(60000)))
                    blocked[y*w+x]=1;
        if(loss.item!=Structure_ConstructionYard) continue;
        const int r=kRepeatedYardLossRadius;
        for(int y=std::max(0,at.y-r);y<=std::min(h-1,at.y+r);++y)
            for(int x=std::max(0,at.x-r);x<=std::min(w-1,at.x+r);++x) ++yardLosses[y*w+x];
    }
    const bool dangerKnown=tacticalDanger.size()==static_cast<size_t>(w*h);
    std::vector<RockExpansionPolicy::Tile> tiles(w*h);
    std::vector<char> buildable(static_cast<size_t>(w)*h,0);
    std::vector<char> freeInRange(static_cast<size_t>(w)*h,0);
    std::vector<int> starts,enemies,reserved;
    // Column by column (tiles are stored x-major); every value is per tile, and
    // the order-dependent start list is collected row by row afterwards.
    for(int x=0;x<w;++x) for(int y=0;y<h;++y) {
        const auto* tile=getMap().getTile(x,y);
        const bool structure=planningHasStructure(tile);
        auto& out=tiles[y*w+x];
        out.rock=tile->isRock()&&!tile->isMountain();
        out.free=!structure && (!planningHasGroundObject(tile) || planningNonInfantryGroundObject(tile)==mcv);
        out.walkable=!tile->isMountain()&&!structure;
        const int owner=tile->getOwner();
        // The generated map's outer quarters are team ends, never strategic
        // islands, even when the opposite end has not been seen. Occupancy
        // only excludes destinations: free room and routes keep their normal
        // meaning. Allied buildings also claim their whole island.
        out.owned=(structure&&(owner==getHouse()->getHouseID()
            ||(civWars&&owner>=0&&owner<NUM_HOUSES&&alliedHouses[owner])))
            ||(civWars&&(x<end||x>=w-end));
        // A site that already swallowed repeated construction yards is not
        // expanded onto again just because the short-term loss block expired:
        // redeploying there without cover is what turned single losses into a
        // chain of replacements. (dangerAt() of one tile is its grid value.)
        out.unsafe=(dangerKnown&&tacticalDanger[y*w+x]>0)||blocked[y*w+x]
            ||yardLosses[y*w+x]>=kRepeatedYardLossLimit;
        const bool inBuildRange=out.rock&&anchors.anyWithin(x,y,BUILDRANGE);
        out.home=inBuildRange;
        freeInRange[y*w+x]=inBuildRange&&out.free;
        // Room for a future building, which is not the same as a free tile:
        // zoned and reserved ground is spoken for, and a unit parked on rock
        // is traffic, not a reason to call the base full.
        if(!mcv) buildable[y*w+x]=inBuildRange&&!out.unsafe&&!structure&&!planningHasCityZone(tile)
            &&!overlapsReservedStructure(x,y,1,1);
    }
    int freeBase=0;
    for(int i=0;i<w*h;++i) if(freeInRange[i]) {
        ++freeBase;
        if(!mcv)starts.push_back(i);
    }
    if(!mcv) {
        survey.next("ai.rock_survey.footprints");
        availableBaseRock=freeBase;
        availableBaseFootprints=QuantBotColonisationPolicy::freeFootprints(w,h,buildable,2,2,
            QuantBotColonisationPolicy::kCrampedFootprints);
        // Diagnostic only (ECONOMY_STATE free_footprints): how much room the home rock has, uncapped.
        // Free room counted up to 400 footprints: EconomyFirst's yard target, and ECONOMY_STATE free_footprints.
        availableBaseFootprintsWide=currentGame->isCitySimEnabled() && (economyFirstEnabled() || economyLogEnabled())
            ? QuantBotColonisationPolicy::freeFootprints(w,h,buildable,2,2,400) : -1;
    }
    if(mcv && mcv->getLocation().isValid()) starts.push_back(mcv->getY()*w+mcv->getX());
    if(!mcv && starts.empty()) {
        // A base with no free rock left still stands somewhere. Start the route
        // survey from the open ground around its buildings: the city that most
        // needs to settle elsewhere is exactly the one with nothing left to
        // start from, and it must not be the one that finds nowhere to go.
        for(const auto* structure:getStructureList()) {
            if(structure->getOwner()!=getHouse()) continue;
            const Coord at=structure->getLocation(),size=structure->getStructureSize();
            for(int x=at.x-1;x<=at.x+size.x;++x) for(int y=at.y-1;y<=at.y+size.y;++y)
                if(getMap().tileExists(x,y)&&tiles[y*w+x].walkable) starts.push_back(y*w+x);
        }
    }
    survey.next("ai.rock_survey.enemies");
    const bool honest = honestEnemyKnowledgeActive();
    if (honest) for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
        if (!getHouse(contact.owner)->isNatives()
            && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
            && QuantBotKnowledge::retained(contact, now) && getMap().tileExists(contact.location))
            enemies.push_back(contact.location.y*w + contact.location.x);
    auto enemy=[&](const ObjectBase* object) {
        // Worms and crime troopers (the Natives) hold no ground a colony must keep clear of.
        if(object->getOwner() && !object->getOwner()->isNatives() && object->getOwner()->getTeamID()!=getHouse()->getTeamID()
            && object->isVisible(getHouse()->getTeamID())&&object->getLocation().isValid())
            enemies.push_back(object->getY()*w+object->getX());
    };
    if (!honest) for(const auto* structure:getStructureList())enemy(structure);
    for(const auto* unit:getUnitList()) {
        if (!honest) enemy(unit);
        if(unit->getOwner()==getHouse()&&unit->getItemID()==Unit_MCV&&unit!=mcv) {
            const auto it=mcvExpansionSites.find(unit->getObjectID());
            if(it!=mcvExpansionSites.end()&&getMap().tileExists(it->second.x,it->second.y))reserved.push_back(it->second.y*w+it->second.x);
        }
    }
    if(civWars) for(int i=0;i<NUM_HOUSES;++i) {
        if(!alliedHouses[i]) continue;
        const auto* house=getHouse(i);
        for(const auto& player:house->getPlayerList()) {
            const auto* bot=dynamic_cast<const QuantBot*>(player.get());
            if(!bot||bot==this) continue;
            // Read saved assignments only for live MCVs still owned by that
            // ally. Their order is immaterial: choose() marks whole formations.
            for(const auto& entry:bot->mcvExpansionSites) {
                const auto* colonist=getObject(entry.first);
                if(!colonist||colonist==mcv||colonist->getOwner()!=house
                    ||colonist->getItemID()!=Unit_MCV||colonist->getHealth()<=0) continue;
                if(getMap().tileExists(entry.second.x,entry.second.y))
                    reserved.push_back(entry.second.y*w+entry.second.x);
            }
        }
    }
    const StructureBase* mainYard=nullptr;
    for(const auto* structure:getStructureList())
        if(structure->getOwner()==getHouse() && structure->getItemID()==Structure_ConstructionYard
            && structure->isActive() && structure->getHealth()>0
            && (!mainYard || structure->getObjectID()<mainYard->getObjectID())) mainYard=structure;
    const int mainBase=mainYard ? mainYard->getY()*w+mainYard->getX() : -1;
    survey.next("ai.rock_survey.choose");
    RockExpansionPolicy::Rejects rejects;
    // AiRockExpansion: while its city has nowhere left to zone, far ground on a formation it already holds counts
    // as other rock too (CityExpansionPolicy::kOwnFormationGap). Civ Wars team ends keep their own rule.
    const int ownFormationGap=rockExpansionEnabled()&&cityExpansion.zoneRoomExhausted&&!civWars
        ? CityExpansionPolicy::kOwnFormationGap : 0;
    const auto result=RockExpansionPolicy::choose(w,h,tiles,starts,enemies,reserved,mainBase,civWars?24:48,
        ownFormationGap,mcv ? nullptr : &rejects);
    if(!mcv) {rockSurveyRejects=rejects;rockSurveyRefused=false;}
    if(!result.valid())return Coord::Invalid();
    const Coord site(result.x,result.y);
    if(!overlapsReservedStructure(site.x,site.y,2,2)&&preservesGroundAccess(Structure_ConstructionYard,site)) {
        traceDecision("rock_expansion_site",AITelemetry::Record().set("mcv",mcv?mcv->getObjectID():NONE_ID)
            .set("x",site.x).set("y",site.y).set("free_base_rock",freeBase)
            .set("local_free_rock",result.room).set("enemy_clearance",result.clearance).set("route_tiles",result.distance)
            .set("main_base_x",mainYard?mainYard->getX():-1).set("main_base_y",mainYard?mainYard->getY():-1)
            .set("base_distance",result.baseDistance).set("selection_rule","nearest_main_base_safe_rock")
            .set("base_free_footprints",availableBaseFootprints)
            .set("base_production_room_blocked",baseProductionRoomBlocked));
        return site;
    }
    if(!mcv) rockSurveyRefused=true;
    return Coord::Invalid();
}

bool QuantBot::baseBuiltOut() const {
    QuantBotColonisationPolicy::Demand demand;
    demand.productionRoomBlocked=baseProductionRoomBlocked;
    demand.freeFootprints=availableBaseFootprints;
    return QuantBotColonisationPolicy::builtOut(demand);
}

bool QuantBot::colonySiteOpen() const {
    // The survey's destination says where new rock lies. Whether a colonist
    // may set out for it now is decided against the current base: its core,
    // and colonists already lost on the way.
    return rockExpansionSite.isValid() && colonistsLost()<kRepeatedYardLossLimit && expansionDefenceReady();
}

QuantBotColonisationPolicy::Demand QuantBot::colonisationDemand(int mcvsIncludingQueued, int yardLimit) const {
    QuantBotColonisationPolicy::Demand demand;
    demand.citySim=currentGame->isCitySimEnabled();
    demand.customGame=gameMode==GameMode::Custom;
    // Campaign missions keep the base the script gave them, whatever mode the
    // helper bot runs in. Colonisation is a custom-game rule only.
    demand.campaignGame=campaignPolicyApplies();
    demand.supportMode=builderOnly();
    demand.siteAvailable=colonySiteOpen();
    demand.productionRoomBlocked=baseProductionRoomBlocked;
    demand.freeFootprints=availableBaseFootprints;
    demand.yards=getHouse()->getNumItems(Structure_ConstructionYard);
    demand.mcvsIncludingQueued=mcvsIncludingQueued;
    demand.yardLimit=yardLimit;
    // AiRockExpansion: the city has nowhere left to zone or its zones stopped growing (planCityExpansion).
    // AiParallelYards: further yards stay home as production capacity.
    demand.zoneRoomExhausted=rockExpansionEnabled()&&cityExpansion.zoneRoomExhausted;
    demand.homeYards=parallelYardsEnabled();
    // Strategic islands become a separate reason to buy/send one colonist
    // only after the first ground wave. colonySiteOpen() keeps the core,
    // danger, reachability and lost-colonist gates; a roomy home means its
    // production-core prerequisite has not been waived for lack of space.
    if(isCivWarsMatch()&&customWave.launched!=0&&demand.siteAvailable
        &&QuantBotColonisationPolicy::colonisationAllowed(demand)
        &&!QuantBotColonisationPolicy::builtOut(demand)&&mcvsIncludingQueued==0
        &&(yardLimit<=0||demand.yards<yardLimit)) {
        bool income=lastCalculatedSpice>0&&getAIHarvesterCount()>0&&getAIRefineryBays()>0;
        if(!income&&getHouse()->getCapacity()>0) {
            if(const auto* sim=currentGame->getCitySimulation()) {
                const int house=getHouse()->getHouseID();
                const auto& state=sim->getHouseState(house);
                const int land=state.avgLandValue>0?state.avgLandValue:128;
                const int tax=DuneCity::annualPerMinute(DuneCity::computeAnnualTaxRevenue(
                    state.taxBaseEighths,sim->getCityTax(house),land));
                const int upkeep=DuneCity::annualPerMinute(state.lastPoliceExpense)
                    +(getHouse()->isPowerRequired()?getHouse()->getPowerRequirement()/8:0);
                income=tax>upkeep;
            }
        }
        // Existing health-weighted active ground value, not another map or
        // tactical survey. Departure still requires its gathered escort.
        demand.strategicSiteWanted=income&&ownGroundArmyValue()>=std::max(1,minWaveValue());
    }
    return demand;
}

bool QuantBot::colonisationMcvDue(int mcvsIncludingQueued, int yardLimit) const {
    return QuantBotColonisationPolicy::due(colonisationDemand(mcvsIncludingQueued,yardLimit));
}

bool QuantBot::colonyMissionDue(const MCV* pMCV, bool* byZoneRoom) const {
    // The MCV in hand may have been bought for anything; what decides its job
    // is the base it stands in. A built-out base sends it away, and so does a
    // formation that already runs its share of yards or a ready generated
    // Civ Wars base claiming a strategic island. Only a surveyed
    // destination ever sends one across the map, under exactly the rules that
    // would have bought a colonist, so campaigns, helpers and capped games
    // keep the behaviour they had.
    if(byZoneRoom) *byZoneRoom=false;
    auto demand=colonisationDemand(0,getGameInitSettings().getGameOptions().maximumNumberOfConstructionYardsOverride);
    // The formation flood only runs for an MCV that could actually leave.
    if(!QuantBotColonisationPolicy::colonisationAllowed(demand)||!demand.siteAvailable) return false;
    if(pMCV&&pMCV->getLocation().isValid()) demand.yardsOnFormation=yardsOnFormation(pMCV->getLocation());
    auto due=[&](const QuantBotColonisationPolicy::Demand& d) {
        // EconomyFirst (Stefan, 2026-11-28: "the mcvs can expand whenever ... but sometimes if there is a lot of
        // rock connected to main base there is no need to expand. expansion is for when you lack space"): a house
        // the switch acts for leaves only when its home rock is built out (fewer than kCrampedFootprints free 2x2
        // footprints in build range), it has nowhere left to zone (AiRockExpansion) or a strategic formation is
        // wanted; a formation's yard share alone is not a reason.
        if(cityLessons.economyFirstActiveNow) {
            if(d.yardLimit > 0 && d.yards >= d.yardLimit) return false;
            return QuantBotColonisationPolicy::builtOut(d) || d.strategicSiteWanted || d.zoneRoomExhausted;
        }
        return QuantBotColonisationPolicy::missionDue(d);
    };
    const bool mission=due(demand);
    if(byZoneRoom&&mission&&demand.zoneRoomExhausted) {
        auto without=demand;
        without.zoneRoomExhausted=false;
        *byZoneRoom=!due(without);
    }
    return mission;
}

bool QuantBot::openingRefineryAvailable(Uint32 item, int technology) const {
    if (!currentGame || !campaignPermitsStructure(item)
        || (item != Structure_Refinery && !ModManager::instance().isTornieFamilyContentActive())) return false;
    const auto& spec = currentGame->objectData.data[item][technology];
    // These are scenario/technology gates, not today's missing Wind Trap,
    // yard upgrade or other prerequisite: the opening has yet to build those.
    // Produced Refineries/Doublefineries include a worker even below its
    // manufacturing tech. A Worfinery includes none, but its enabled direct
    // Harvester offer bypasses technology and prerequisite gates.
    return spec.enabled && spec.builder == Structure_ConstructionYard
        && spec.techLevel <= getHouse()->getTechLevel()
        && (item != Structure_Worfinery || getAIHarvesterCount() > 0
            || currentGame->objectData.data[Unit_Harvester][technology].enabled);
}

bool QuantBot::openingNeedsRefineryShore() {
    if (!currentGame || getHouse()->getNumItems(Structure_ConstructionYard) > 0
        || getAIRefineryBays() > 0) return false;
    if (currentGame->isCitySimEnabled() && getHouse()->getCapacity() > 0) {
        if (const auto* sim = currentGame->getCitySimulation()) {
            const auto& state = sim->getHouseState(getHouse()->getHouseID());
            const int land = state.avgLandValue > 0 ? state.avgLandValue : 128;
            const int tax = DuneCity::annualPerMinute(DuneCity::computeAnnualTaxRevenue(
                state.taxBaseEighths, sim->getCityTax(getHouse()->getHouseID()), land));
            const int upkeep = DuneCity::annualPerMinute(state.lastPoliceExpense)
                + (getHouse()->isPowerRequired() ? getHouse()->getPowerRequirement() / 8 : 0);
            if (tax > upkeep) return false;
        }
    }

    const bool workers = getAIHarvesterCount() > 0;
    if (!workers && (getHouse()->isHarvesterLimitReached() || !campaignCanAddHarvester())) return false;
    auto& regions = openingShoreGeometry.spiceRegions;
    regions.clear();
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner() != getHouse() || unit->getItemID() != Unit_MCV
            || unit->getHealth() <= 0 || !getMap().tileExists(unit->getLocation())) continue;
        const int technology = unit->getProductionHouseID();
        bool refinery = false;
        for (const Uint32 item : {Structure_Refinery, Structure_Doublefinery, Structure_Worfinery})
            refinery = refinery || openingRefineryAvailable(item, technology);
        if (!refinery) continue;
        const int region = getMap().vehicleTerrainRegion(unit->getLocation());
        if (region && std::none_of(regions.begin(), regions.end(),
                [&](const auto& entry) { return entry.first == region; }))
            regions.emplace_back(region, 0);
    }
    if (regions.empty()) return false;

    int competitors = 0;
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const auto* house = getHouse(h);
        if (house && !house->isNatives()
            && (honestEnemyKnowledgeActive() && house->getTeamID() != getHouse()->getTeamID()
                ? house->isAlive() : house->getNumStructures() > 0 || house->getNumItems(Unit_MCV) > 0)) ++competitors;
    }
    // Use the economy's worker-viability rule with legitimately known spice.
    // The opening can precede the first lastCalculatedSpice refresh.
    const int limit = std::max(harvesterLimit, workers ? 1 : 0);
    if (limit <= 0) return false;
    const int w = getMap().getSizeX(), h = getMap().getSizeY();
    const size_t count = static_cast<size_t>(w) * h;
    if (honestEnemyKnowledgeActive()) {
        size_t knownTiles = 0;
        for (const auto& [key, record] : knownEnemyKnowledge().terrain) {
            if (!QuantBotKnowledge::recent(record, getGameCycleCount())) continue;
            ++knownTiles;
            const Coord at(key.second, key.first);
            const auto spice = knownSpiceAmount(at);
            if (!spice || *spice <= 0) continue;
            const auto* tile = getMap().getTile(at);
            if (planningHasStructure(tile) || planningHasCityZone(tile) || tile->isMountain()) continue;
            const int region = getMap().vehicleTerrainRegion(at);
            const auto available = std::find_if(regions.begin(), regions.end(),
                [&](const auto& entry) { return entry.first == region; });
            if (available == regions.end()) continue;
            available->second += *spice;
            if (QuantBotBuildPolicy::desiredSpiceHarvesters(static_cast<int>(std::min<int64_t>(
                    available->second, std::numeric_limits<int>::max())), competitors, limit) > 0) return true;
        }
        // Unknown supply cannot justify stranding the opening yard away from sand.
        return knownTiles < count;
    }
    const Uint64* bits = &getMap() == currentGameMap ? currentGameMap->spiceTileBits() : nullptr;
    for (size_t first = 0; first < count; first += 64) {
        const Uint64 word = bits ? bits[first >> 6] : ~Uint64{0};
        if (!word) continue;
        for (unsigned bit = 0; bit < 64 && first + bit < count; ++bit) {
            if (!(word & (Uint64{1} << bit))) continue;
            const size_t index = first + bit;
            const Coord at(static_cast<int>(index / h), static_cast<int>(index % h));
            const auto* tile = getMap().getTile(at);
            if (!tile->hasSpice() || planningHasStructure(tile) || planningHasCityZone(tile) || tile->isMountain()) continue;
            const int region = getMap().vehicleTerrainRegion(at);
            const auto available = std::find_if(regions.begin(), regions.end(),
                [&](const auto& entry) { return entry.first == region; });
            if (available == regions.end()) continue;
            available->second += tile->getSpice().lround();
            if (QuantBotBuildPolicy::desiredSpiceHarvesters(static_cast<int>(std::min<int64_t>(
                    available->second, std::numeric_limits<int>::max())), competitors, limit) > 0) return true;
        }
    }
    return false;
}

bool QuantBot::openingRefineryReachable(Coord yardOrigin) {
    const MCV* source = nullptr;
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner() != getHouse() || unit->getItemID() != Unit_MCV || unit->getHealth() <= 0) continue;
        const auto* mcv = static_cast<const MCV*>(unit);
        if (!source || mcv->getLocation() == yardOrigin) source = mcv;
        if (mcv->getLocation() == yardOrigin) break;
    }
    if (!source || !currentGame) return false;
    const auto danger = buildingSiteDanger();
    return openingRefineryReachable(yardOrigin, source->getProductionHouseID(), danger.get());
}

bool QuantBot::openingRefineryReachable(Coord yardOrigin, int technology, const SiteDanger* danger,
                                      const MCV* deployingMcv) {
    const auto& map = getMap();
    const Coord yardSize = getStructureSize(Structure_ConstructionYard);
    const bool city = currentGame->isCitySimEnabled();
    auto inside = [](int x, int y, Coord at, Coord size) {
        return x >= at.x && x < at.x + size.x && y >= at.y && y < at.y + size.y;
    };
    auto footprint = [&](Uint32 item, Coord at, Coord size) {
        // Ignore the absent build anchor, not occupancy. Only our own movable
        // traffic may stand on a prospective footprint, exactly as placement.
        // A CY item can have city placement rules; MCV::canDeploy cannot.
        // Its entire actual footprint must satisfy the raw all-rock rule.
        // This future yard consumes its deploying MCV. A stalled order must
        // not make that same MCV obstruct the yard or its first refinery.
        const bool legal = item == Structure_ConstructionYard
            ? planningOkayToPlaceStructure(at.x, at.y, size.x, size.y, false, nullptr, true)
            : planningOkayToPlaceStructure(at.x, at.y, size.x, size.y, false, nullptr, true, item);
        if (!legal) return false;
        for (int y = at.y; y < at.y + size.y; ++y)
            for (int x = at.x; x < at.x + size.x; ++x) {
                const auto* tile = map.getTile(x, y);
                if (tileBlocksOwnPlacement(tile, deployingMcv) || (item == Structure_ConstructionYard && !tile->isRock())) return false;
            }
        return !overlapsReservedStructure(at.x, at.y, size.x, size.y)
            && !nearRecentStructureLoss(at.x, at.y, size.x, size.y)
            && !rocketTurretRangeBans(at, size, item, danger)
            && siteDangerAt(at, size, item, danger) == 0
            && reactorClearance(item, at) && preservesGroundAccess(item, at)
            && (!city || (QuantBotInternal::cityRoadImpact(map, at.x, at.y, size.x, size.y, item, planningOccupancy()).preservesConnections
                && !QuantBotInternal::wouldLandlockNeighbouringZone(map, getHouse()->getHouseID(),
                    at.x, at.y, size.x, size.y, nullptr, planningOccupancy())));
    };
    if (!footprint(Structure_ConstructionYard, yardOrigin, yardSize)) return false;
    const int range = BUILDRANGE + (getHouse()->hasRadarResearch(radar::BaseExpansion) ? 2 : 0);
    for (const Uint32 item : {Structure_Refinery, Structure_Doublefinery, Structure_Worfinery}) {
        if (!openingRefineryAvailable(item, technology)) continue;
        const Coord size = getStructureSize(item);
        // Exact Map::isWithinBuildRange box dilation of the future yard tiles,
        // not a guessed radius around a centred MCV.
        const int x0 = std::max(0, yardOrigin.x - range - size.x + 1);
        const int y0 = std::max(0, yardOrigin.y - range - size.y + 1);
        const int x1 = std::min(map.getSizeX() - size.x, yardOrigin.x + yardSize.x - 1 + range);
        const int y1 = std::min(map.getSizeY() - size.y, yardOrigin.y + yardSize.y - 1 + range);
        for (int x = x0; x <= x1; ++x) for (int y = y0; y <= y1; ++y) {
            const Coord at(x, y);
            if (CityPlacementPolicy::overlaps(x, y, size.x, size.y,
                    yardOrigin.x, yardOrigin.y, yardSize.x, yardSize.y)) continue;
            const unsigned sides = RefineryPlacement::roadFreeSandSides(map, x, y, size.x, size.y, planningOccupancy());
            if (!sides || RefineryPlacement::overlapsSandSide(sides, x, y, size.x, size.y,
                    yardOrigin.x, yardOrigin.y, yardSize.x, yardSize.y)) continue;
            bool edgeTaken = false;
            for (int ey = y - 1; ey <= y + size.y && !edgeTaken; ++ey)
                for (int ex = x - 1; ex <= x + size.x; ++ex)
                    if (RefineryPlacement::onSandSide(sides, ex - x, ey - y, size.x, size.y)
                        && overlapsReservedStructure(ex, ey, 1, 1)) { edgeTaken = true; break; }
            if (edgeTaken) continue;
            if (city) {
                // House::placeStructure paves the CY ring before any refinery
                // is planned. A future road on ANY sand-facing strip invalidates
                // this pair; do not rely on later bulldozing somebody's road.
                for (int dy = -1; dy <= yardSize.y && !edgeTaken; ++dy)
                    for (int dx = -1; dx <= yardSize.x; ++dx) {
                        const int tx = yardOrigin.x + dx, ty = yardOrigin.y + dy;
                        if (inside(tx, ty, yardOrigin, yardSize) || !map.tileExists(tx, ty)
                            || !RefineryPlacement::overlapsSandSide(sides, x, y, size.x, size.y, tx, ty, 1, 1)) continue;
                        const auto* tile = map.getTile(tx, ty);
                        // Passing units may leave before the deploy command:
                        // never use their temporary presence to suppress a road.
                        if (planningHasStructure(tile) || !DuneCity::isCityBuildableTerrain(tile->getType())
                            || RefineryPlacement::sandFrontageAt(map, tx, ty, planningOccupancy())) continue;
                        edgeTaken = true;
                        break;
                    }
                if (edgeTaken || !RefineryPlacement::cityFrontage(map, x, y, size.x, size.y, sides,
                        [&](int tx, int ty) {
                            return !inside(tx, ty, yardOrigin, yardSize)
                                && !overlapsReservedStructure(tx, ty, 1, 1);
                        }, planningOccupancy())) continue;
            }
            if (!footprint(item, at, size)) continue;
            if (!openingPairPreservesAccess(yardOrigin, item, at)) continue;
            return true;
        }
    }
    return false;
}

const UnitBase* QuantBot::stationaryOwnOriginBlocker(const MCV* mcv, Coord at) const {
    for (const auto* unit : getUnitList())
        if (unit != mcv && unit->getOwner() == getHouse() && unit->isActive()
            && unit->isAGroundUnit() && unit->getLocation() == at
            && !unit->isMoving() && unit->getDestination() == at)
            return unit;
    return nullptr;
}

int QuantBot::rockFormationBuildTiles(Coord at, int cap) const {
    const auto& map = getMap();
    const int w = map.getSizeX(), h = map.getSizeY();
    if (!map.tileExists(at) || cap <= 0) return 0;
    std::vector<uint8_t> seen(static_cast<size_t>(w) * h, 0);
    std::vector<int> q;
    q.reserve(static_cast<size_t>(cap));
    const Coord yardSize = getStructureSize(Structure_ConstructionYard);
    auto push = [&](int x, int y) {
        if (!map.tileExists(x, y)) return;
        const size_t idx = static_cast<size_t>(y) * w + x;
        if (seen[idx]) return;
        const auto* tile = map.getTile(x, y);
        if (!map.isBuildableRock(x, y) || tile->isMountain() || planningHasStructure(tile)) return;
        seen[idx] = 1;
        q.push_back(static_cast<int>(idx));
    };
    for (int dy = 0; dy < yardSize.y; ++dy)
        for (int dx = 0; dx < yardSize.x; ++dx)
            push(at.x + dx, at.y + dy);
    for (size_t i = 0; i < q.size() && static_cast<int>(q.size()) < cap; ++i) {
        const int p = q[i], x = p % w, y = p / w;
        for (int dy = -1; dy <= 1 && static_cast<int>(q.size()) < cap; ++dy)
            for (int dx = -1; dx <= 1 && static_cast<int>(q.size()) < cap; ++dx)
                if (dx || dy) push(x + dx, y + dy);
    }
    return static_cast<int>(q.size());
}

Coord QuantBot::findOpeningShoreLocation(const MCV* mcv, bool avoidBlockedOrigins) {
    const auto& map = getMap();
    const Coord from = mcv->getLocation(), yardSize = getStructureSize(Structure_ConstructionYard);
    if (!map.tileExists(from)) return Coord::Invalid();
    const int w = map.getSizeX(), h = map.getSizeY(), technology = mcv->getProductionHouseID();
    int extent = 0;
    for (const Uint32 item : {Structure_Refinery, Structure_Doublefinery, Structure_Worfinery})
        if (openingRefineryAvailable(item, technology)) {
            const Coord size = getStructureSize(item);
            extent = std::max({extent, size.x, size.y});
        }
    if (!extent) return Coord::Invalid();
    const int radius = BUILDRANGE + (getHouse()->hasRadarResearch(radar::BaseExpansion) ? 2 : 0) + extent;
    const size_t count = static_cast<size_t>(w) * h, start = static_cast<size_t>(from.y) * w + from.x;
    auto& geometry = openingShoreGeometry;
    if (geometry.map != &map || geometry.revision != map.getPathingRevision() || geometry.radius != radius
        || geometry.reachable.size() != count || !geometry.reachable[start]) {
        geometry.map = &map; geometry.revision = map.getPathingRevision(); geometry.radius = radius;
        geometry.reachable.assign(count, 0);
        geometry.flood.clear(); geometry.flood.reserve(count);
        geometry.sites.clear();
        geometry.sortedFrom = Coord::Invalid();
        geometry.reachable[start] = 1;
        geometry.flood.push_back(static_cast<int>(start));
        // One reachable component per geometry revision, NOT a map flood for
        // each yard or refinery candidate. Passing traffic is not topology.
        for (size_t i = 0; i < geometry.flood.size(); ++i) {
            const int p = geometry.flood[i], x = p % w, y = p / w;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if ((!dx && !dy) || !map.tileExists(x + dx, y + dy)) continue;
                const int n = (y + dy) * w + x + dx;
                if (geometry.reachable[n]) continue;
                const auto* tile = map.getTile(x + dx, y + dy);
                if (tile->isMountain() || planningHasStructure(tile) || planningHasCityZone(tile)) continue;
                geometry.reachable[n] = 1;
                geometry.flood.push_back(n);
            }
        }
        geometry.sand.build(w, h, [&](int x, int y) {
            const auto* tile = map.getTile(x, y);
            // Shore geometry is the sand substrate, independent of hidden spice stock.
            return honestEnemyKnowledgeActive() ? !tile->isRock()
                : tile->isSand() || tile->isDunes() || tile->hasSpice();
        });
        for (int x = 0; x + yardSize.x <= w; ++x) for (int y = 0; y + yardSize.y <= h; ++y) {
            if (!geometry.reachable[static_cast<size_t>(y) * w + x]
                || !geometry.sand.anyNearFootprint(x, y, yardSize.x, yardSize.y, radius)
                || !planningOkayToPlaceStructure(x, y, yardSize.x, yardSize.y, false, nullptr, true)) continue;
            bool clear = true;
            for (int dy = 0; dy < yardSize.y && clear; ++dy) for (int dx = 0; dx < yardSize.x; ++dx)
                if (planningHasStructure(map.getTile(x + dx, y + dy))
                    || map.getTile(x + dx, y + dy)->isMountain()) { clear = false; break; }
            if (clear) geometry.sites.emplace_back(x, y);
        }
    }
    // The radius-25 window is exhausted before any distant shore is offered.
    // Stable geometry reuses ONLY coastal origins, including after failure:
    // there is no repeated full-map/inner-room scan on the five-second retry.
    auto distance = [&](Coord at) { return std::max(std::abs(at.x - from.x), std::abs(at.y - from.y)); };
    if (geometry.sortedFrom != from) {
        std::sort(geometry.sites.begin(), geometry.sites.end(), [&](Coord a, Coord b) {
            const int da = distance(a), db = distance(b);
            return da != db ? da < db : a.x != b.x ? a.x < b.x : a.y < b.y;
        });
        geometry.sortedFrom = from;
    }
    const auto danger = buildingSiteDanger();
    // The partner of a real-time builder seat (a player's agent) weighs spice: of the legal shores
    // within three tiles of the nearest, it takes the one with the most spice tiles within ten.
    // By distance alone ties fall to the lower x and then y, which on a symmetric map can park one
    // side's first yard on the map edge, far from its field. QuantBot's own houses keep the nearest.
    const bool weighSpice = AgentSeat::realtimeBuilder(this);
    const bool honest = honestEnemyKnowledgeActive();
    auto spiceTiles = [&](Coord at) {
        int tiles = 0;
        for (int y = std::max(0, at.y - 10); y < std::min(h, at.y + yardSize.y + 10); ++y)
            for (int x = std::max(0, at.x - 10); x < std::min(w, at.x + yardSize.x + 10); ++x)
                if (honest ? knownSpiceAmount(Coord(x, y)).value_or(0) > 0 : map.getTile(x, y)->hasSpice()) ++tiles;
        return tiles;
    };
    // A tiny rock islet fits a refinery and a windtrap, then strands the base with no room for
    // factories. When a first yard starts on one, prefer a nearby plateau with room for a real base.
    constexpr int kOpeningPlateauTiles = 60;
    const bool firstYard = costlyEconomy() && getHouse()->getNumItems(Structure_ConstructionYard) == 0;
    Coord chosen = Coord::Invalid(), fallback = Coord::Invalid();
    int nearest = -1, chosenSpice = -1;
    for (const Coord at : geometry.sites) {
        if (chosen.isValid() && nearest >= 0 && distance(at) > nearest + 3) break;
        if (fallback.isValid() && distance(at) > 25) break;
        if (!openingRefineryReachable(at, technology, danger.get(), avoidBlockedOrigins ? mcv : nullptr)) continue;
        // Ordinary selection and footprint clearance keep their old ordering.
        // Only a proven stalled first-yard move excludes occupied origins.
        if (avoidBlockedOrigins && stationaryOwnOriginBlocker(mcv, at)) continue;
        if (firstYard && rockFormationBuildTiles(at, kOpeningPlateauTiles) < kOpeningPlateauTiles) {
            if (fallback.isInvalid()) fallback = at;
            continue;
        }
        if (!weighSpice) { chosen = at; break; }
        if (nearest < 0) nearest = distance(at);
        if (const int spice = spiceTiles(at); spice > chosenSpice) { chosen = at; chosenSpice = spice; }
    }
    if (chosen.isInvalid()) chosen = fallback;
    if (chosen.isValid()) {
        if (AITelemetry::log().enabled()) {
            auto record = AITelemetry::Record().set("mcv", mcv->getObjectID())
                .set("result", "shore_found").set("x", from.x).set("y", from.y)
                .set("target_x", chosen.x).set("target_y", chosen.y).set("local", distance(chosen) <= 25);
            if (weighSpice) record.set("spice_tiles", chosenSpice);
            traceDecision("mcv_opening_shore", record);
        }
        return chosen;
    }
    if (AITelemetry::log().enabled())
        traceDecision("mcv_opening_shore", AITelemetry::Record().set("mcv", mcv->getObjectID())
            .set("result", "no_legal_shore").set("x", from.x).set("y", from.y)
            .set("reachable_tiles", static_cast<int>(geometry.flood.size()))
            .set("coastal_origins", static_cast<int>(geometry.sites.size())));
    return Coord::Invalid();
}

// The opening search, for an MCV that is not growing an existing city base:
// city growth and colonisation are chosen by manageMcv instead.
Coord QuantBot::findMcvPlaceLocation(const MCV* pMCV) {
    AITelemetry::PerformanceScope perfScope("ai.findMcvPlaceLocation", getGameCycleCount(), getHouse()->getHouseID());
    // A first yard by the sand is preferred. With no such site in reach it is built on the best rock near here.
    if (openingNeedsRefineryShore())
        if (const Coord shore = findOpeningShoreLocation(pMCV, false); shore.isValid()) return shore;
    const bool firstYard = getHouse()->getNumItems(Structure_ConstructionYard) == 0;
    const auto openingDanger = firstYard ? buildingSiteDanger() : nullptr;
	// Always search for best location near the MCV's current position
	// This works for both first MCV and expansion MCVs.
	//
	// Perf bound: the distance penalty (-10 per tile) makes any spot more
	// than ~30 tiles away strictly worse than a closer candidate, so a full
	// map scan is pointless. Cap the outer search to a window around the
	// MCV and the inner rock-count to a small radius — the inner is just an
	// "is there room here" heuristic, not a precise survey. Without these
	// caps this function is O(W*H*innerR^2) ~= 23M ops per call on a 192^2
	// map, and gets called per undeployed MCV per AI tick.
	constexpr int kOuterRadius = 25;
	constexpr int kInnerRadius = 6;

	int bestLocationScore = -10000;
	Coord bestLocation = Coord::Invalid();
	Coord mcvLocation = pMCV->getLocation();

	const int mapW = getMap().getSizeX();
	const int mapH = getMap().getSizeY();
	const int xLo = std::max(1, mcvLocation.x - kOuterRadius);
	const int xHi = std::min(mapW - 2, mcvLocation.x + kOuterRadius);
	const int yLo = std::max(1, mcvLocation.y - kOuterRadius);
	const int yHi = std::min(mapH - 2, mcvLocation.y + kOuterRadius);

	for (int placeLocationX = xLo; placeLocationX <= xHi; placeLocationX++) {
		for (int placeLocationY = yLo; placeLocationY <= yHi; placeLocationY++) {
			Coord placeLocation(placeLocationX, placeLocationY);

			if (planningOkayToPlaceStructure(placeLocationX, placeLocationY, 2, 2, false, nullptr)
                && !overlapsReservedStructure(placeLocationX,placeLocationY,2,2)
                && preservesGroundAccess(Structure_ConstructionYard,placeLocation)
                && (!firstYard || (!rocketTurretRangeBans(placeLocation, getStructureSize(Structure_ConstructionYard),
                        Structure_ConstructionYard, openingDanger.get())
                    && siteDangerAt(placeLocation, getStructureSize(Structure_ConstructionYard),
                        Structure_ConstructionYard, openingDanger.get()) == 0))) {
				int locationScore = 0;

				// Calculate distance penalty (closer is better)
				int distance = lround(blockDistance(mcvLocation, placeLocation));
				locationScore -= distance * 10;  // Strong penalty for distance - MCVs should deploy near where they spawn

				// Calculate available rock in the area (more buildable space is better)
				int availableRock = 0;

				for (int x = placeLocationX - kInnerRadius; x <= placeLocationX + kInnerRadius; x++) {
					for (int y = placeLocationY - kInnerRadius; y <= placeLocationY + kInnerRadius; y++) {
						if (getMap().tileExists(x, y)) {
							const Tile* pTile = getMap().getTile(x, y);
							// Count rock tiles that aren't mountains (buildable with concrete)
							if (getMap().isBuildableRock(x, y) && !pTile->isMountain() && !planningHasGroundObject(pTile)) {
								availableRock++;
							}
						}
					}
				}

				// Score based on available rock
				// A 2x2 building needs 4 tiles, so 6 buildings = 24 tiles minimum
				// But we want more space for growth
				int buildingSites = availableRock / 4;  // Rough estimate of potential building count

				if (buildingSites >= 6) {
					// Location has room for 6+ buildings, give good base score
					locationScore += 200;
					// Additional bonus for even more space (diminishing returns)
					locationScore += (buildingSites - 6) * 5;
				} else {
					// Not enough space - heavy penalty
					locationScore += buildingSites * 15;  // Still give some credit
					locationScore -= 100;  // But penalize insufficient space heavily
				}

				// Bonus for being somewhat central but not too far
				// Prefer locations that aren't at extreme corners
				int distanceFromCenter = lround(blockDistance(placeLocation, 
					Coord(getMap().getSizeX() / 2, getMap().getSizeY() / 2)));
				int mapRadius = (getMap().getSizeX() + getMap().getSizeY()) / 4;

				if (distanceFromCenter < mapRadius / 2) {
					locationScore += 20;  // Bonus for being near map center
				}

				// Pick best location
				if (locationScore > bestLocationScore) {
					bestLocationScore = locationScore;
					bestLocation = placeLocation;
				}
			}
		}
	}

	if (bestLocation.isValid()) {
		logDebug("MCV deployment location found at (%d, %d) with score %d", 
			bestLocation.x, bestLocation.y, bestLocationScore);
	}

	return bestLocation;
}

std::vector<Coord> QuantBot::otherMcvSites(const MCV* mcv) const {
    // Read through the live unit list so a destroyed MCV cannot keep a tile
    // reserved, exactly as the rock expansion survey does.
    std::vector<Coord> sites;
    for(const auto* unit:getUnitList()) {
        if(unit->getOwner()!=getHouse()||unit->getItemID()!=Unit_MCV||unit==mcv) continue;
        const auto it=mcvExpansionSites.find(unit->getObjectID());
        if(it!=mcvExpansionSites.end()&&it->second.isValid()) sites.push_back(it->second);
    }
    return sites;
}

bool QuantBot::onOwnRockFormation(Coord site) const {
    if(site.isInvalid()) return false;
    const auto& map=getMap();
    const int houseID=getHouse()->getHouseID();
    const int w=map.getSizeX(),h=map.getSizeY();
    if(!map.tileExists(site.x,site.y)) return false;
    // Build range can bridge sand: ownership requires connected buildable rock.
    std::vector<bool> seen(static_cast<size_t>(w)*h,false);
    std::vector<int> queue{site.y*w+site.x};
    seen[queue.front()]=true;
    for(size_t at=0;at<queue.size();++at) {
        const int index=queue[at],x=index%w,y=index/w;
        const auto* tile=map.getTile(x,y);
        if(!tile->isRock()||tile->isMountain()) continue;
        if(planningHasStructure(tile)&&tile->getOwner()==houseID) return true;
        const int steps[4][2]={{-1,0},{1,0},{0,-1},{0,1}};
        for(const auto& step:steps) {
            const int nx=x+step[0],ny=y+step[1];
            if(!map.tileExists(nx,ny)||seen[ny*w+nx]) continue;
            const auto* next=map.getTile(nx,ny);
            if(!next->isRock()||next->isMountain()) continue;
            seen[ny*w+nx]=true;queue.push_back(ny*w+nx);
        }
    }
    return false;
}

bool QuantBot::farFromBuildRange(Coord site) const {
    const auto& map=getMap();
    const int gap=CityExpansionPolicy::kOwnFormationGap;
    for(int y=site.y-gap+1;y<=site.y+gap;++y) for(int x=site.x-gap+1;x<=site.x+gap;++x) {
        if(!map.tileExists(x,y)) continue;
        const auto* tile=map.getTile(x,y);
        if(tile->isRock()&&!tile->isMountain()&&map.isWithinBuildRange(x,y,getHouse())) return false;
    }
    return true;
}

namespace {
// Marks the rock formation containing \a start in \a seen and returns whether
// \a start is buildable rock at all. Formations are edge-connected rock
// without mountains, exactly as onOwnRockFormation() reads them.
bool markFormation(const Map& map, int start, std::vector<char>& seen) {
    const int w=map.getSizeX();
    const auto* first=map.getTile(start%w,start/w);
    if(!first||!first->isRock()||first->isMountain()) return false;
    std::vector<int> queue{start};
    seen[start]=1;
    for(size_t at=0;at<queue.size();++at) {
        const int x=queue[at]%w,y=queue[at]/w;
        const int steps[4][2]={{-1,0},{1,0},{0,-1},{0,1}};
        for(const auto& step:steps) {
            const int nx=x+step[0],ny=y+step[1];
            if(!map.tileExists(nx,ny)||seen[ny*w+nx]) continue;
            const auto* next=map.getTile(nx,ny);
            if(!next->isRock()||next->isMountain()) continue;
            seen[ny*w+nx]=1;queue.push_back(ny*w+nx);
        }
    }
    return true;
}
} // namespace

int QuantBot::yardsOnFormation(Coord at) const {
    const auto& map=getMap();
    if(at.isInvalid()||!map.tileExists(at.x,at.y)) return 0;
    const int w=map.getSizeX();
    std::vector<char> seen(static_cast<size_t>(w)*map.getSizeY(),0);
    if(!markFormation(map,at.y*w+at.x,seen)) return 0;
    int yards=0;
    for(const auto* structure:getStructureList()) {
        if(structure->getOwner()!=getHouse()||structure->getItemID()!=Structure_ConstructionYard
            ||structure->getHealth()<=0) continue;
        const Coord pos=structure->getLocation();
        if(map.tileExists(pos.x,pos.y)&&seen[pos.y*w+pos.x]) ++yards;
    }
    return yards;
}

int QuantBot::yardFormations() const {
    const auto& map=getMap();
    const int w=map.getSizeX();
    std::vector<char> seen(static_cast<size_t>(w)*map.getSizeY(),0);
    int formations=0;
    for(const auto* structure:getStructureList()) {
        if(structure->getOwner()!=getHouse()||structure->getItemID()!=Structure_ConstructionYard
            ||structure->getHealth()<=0) continue;
        const Coord pos=structure->getLocation();
        if(!map.tileExists(pos.x,pos.y)||seen[pos.y*w+pos.x]) continue;
        if(markFormation(map,pos.y*w+pos.x,seen)) ++formations;
    }
    return formations;
}

bool QuantBot::mcvSiteUsable(const MCV* pMCV, Coord site) const {
    if(site.isInvalid()) return false;
    for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
        if(!getMap().tileExists(site.x+dx,site.y+dy)) return false;
        const auto* tile=getMap().getTile(site.x+dx,site.y+dy);
        // Permanent obstacles only. A unit crossing the site is transient and
        // must not throw away a destination the MCV is still driving towards.
        if(!getMap().isBuildableRock(site.x+dx,site.y+dy)||tile->isMountain()||planningHasCityZone(tile)||planningHasStructure(tile)) return false;
    }
    if(overlapsReservedStructure(site.x,site.y,2,2)) return false;
    for(const auto& taken:otherMcvSites(pMCV))
        if(CityPlacementPolicy::overlaps(site.x,site.y,2,2,taken.x,taken.y,2,2)) return false;
    return true;
}

Coord QuantBot::findLocalDeploySite(const MCV* pMCV, Coord current) {
    AITelemetry::PerformanceScope perfScope("ai.findLocalDeploySite", getGameCycleCount(), getHouse()->getHouseID());
    if(pMCV==nullptr||pMCV->getLocation().isInvalid()) return Coord::Invalid();
    const auto& map=getMap();
    const Coord centre=pMCV->getLocation();
    const int xLo=std::max(0,centre.x-kMcvLocalRadius),xHi=std::min(map.getSizeX()-1,centre.x+kMcvLocalRadius);
    const int yLo=std::max(0,centre.y-kMcvLocalRadius),yHi=std::min(map.getSizeY()-1,centre.y+kMcvLocalRadius);
    const int w=xHi-xLo+1,h=yHi-yLo+1;
    if(w<2||h<2) return Coord::Invalid();
    const int houseID=getHouse()->getHouseID();
    std::vector<McvDeployPolicy::Tile> tiles(static_cast<size_t>(w)*h);
    for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
        const auto* tile=map.getTile(xLo+x,yLo+y);
        const auto* ground=planningNonInfantryGroundObject(tile);
        auto& out=tiles[y*w+x];
        out.rock=map.isBuildableRock(xLo+x,yLo+y)&&!tile->isMountain();
        out.free=!planningHasStructure(tile)&&(!planningHasGroundObject(tile)||ground==pMCV);
        out.passable=!tile->isMountain()&&!planningHasStructure(tile);
        out.owned=planningHasStructure(tile)&&tile->getOwner()==houseID;
        out.blocked=planningHasCityZone(tile)||overlapsReservedStructure(xLo+x,yLo+y,1,1)
            ||dangerAt(Coord(xLo+x,yLo+y))>0
            ||lostYardsNear(xLo+x,yLo+y,kRepeatedYardLossRadius)>=kRepeatedYardLossLimit;
    }
    // One yard per remembered site: two MCVs never drive at the same tile.
    for(const auto& taken:otherMcvSites(pMCV))
        for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
            const int x=taken.x+dx-xLo,y=taken.y+dy-yLo;
            if(x>=0&&x<w&&y>=0&&y<h) tiles[y*w+x].blocked=true;
        }
    const int start=(centre.y-yLo)*w+(centre.x-xLo);
    int prefer=-1;
    if(current.isValid()&&current.x>=xLo&&current.x<=xHi&&current.y>=yLo&&current.y<=yHi)
        prefer=(current.y-yLo)*w+(current.x-xLo);
    // Ownership can lie outside this local window on the same formation.
    if(onOwnRockFormation(centre)) tiles[start].owned=true;
    if(std::none_of(tiles.begin(),tiles.end(),[](const auto& tile) { return tile.owned; }))
        return Coord::Invalid();
    const auto site=McvDeployPolicy::choose(w,h,tiles,start,kMcvDeployRoom,prefer,
        [&](int x,int y) {
            const Coord chosen(xLo+x,yLo+y);
            return preservesGroundAccess(Structure_ConstructionYard,chosen);
        });
    return site.valid() ? Coord(xLo+site.x,yLo+site.y) : Coord::Invalid();
}

bool QuantBot::mcvMayDeployHere(const MCV* pMCV, bool expansion) {
    return pMCV->canDeploy()&&mcvSiteRulesAllow(pMCV,expansion);
}

bool QuantBot::mcvSiteRulesAllow(const MCV* pMCV, bool expansion) {
    const Coord at=pMCV->getLocation();
    if(overlapsReservedStructure(at.x,at.y,2,2)
        || !preservesGroundAccess(Structure_ConstructionYard,at)
        // Stefan's Rocket Turret range rule (TacticalSafetyPolicy.h): a yard is a building.
        || rocketTurretRangeBans(at,getStructureSize(Structure_ConstructionYard),Structure_ConstructionYard)) return false;
    // Tax/no-spice/authored exemptions skip shore, never the first yard's
    // no-fire rule. Later yards retain their existing expansion checklist.
    if(!expansion) {
        const bool firstYard = getHouse()->getNumItems(Structure_ConstructionYard) == 0;
        if (firstYard && siteDangerAt(at, getStructureSize(Structure_ConstructionYard), Structure_ConstructionYard) != 0)
            return false;
        if (openingNeedsRefineryShore()) {
            if (!openingRefineryReachable(at))
                return const_cast<QuantBot*>(this)->findOpeningShoreLocation(pMCV, false).isInvalid();
            constexpr int kOpeningPlateauTiles = 60;
            if (firstYard && costlyEconomy() && rockFormationBuildTiles(at, kOpeningPlateauTiles) < kOpeningPlateauTiles) {
                const Coord roomy = const_cast<QuantBot*>(this)->findOpeningShoreLocation(pMCV, false);
                if (roomy.isValid() && rockFormationBuildTiles(roomy, kOpeningPlateauTiles) >= kOpeningPlateauTiles)
                    return false;
            }
        }
        return true;
    }
    if(dangerAt(at,Coord(2,2))>0
        || lostYardsNear(at.x,at.y,kRepeatedYardLossRadius)>=kRepeatedYardLossLimit) return false;
    // Growth on the rock the base already holds is ordinary building work. It
    // is covered by the base's own defences, so it must not wait for the
    // outlying-colony checklist (repair yard, high tech factory and three
    // rocket turrets over every expansion yard) the way a new formation does.
    if(onOwnRockFormation(at)) return true;
    // A mission that was already approved deploys where it was sent. The core
    // prerequisite is waived for exactly the site this MCV was given and for no
    // other tile, so a colonist that arrives after the base regains a little
    // room is not turned away from the formation it just crossed the map for.
    const auto assigned=mcvExpansionSites.find(pMCV->getObjectID());
    const bool approvedSite=assigned!=mcvExpansionSites.end()&&assigned->second==at;
    return expansionDefenceReady(approvedSite)&&!nearRecentStructureLoss(at.x,at.y,2,2);
}

/**
    Our own units parked on the yard footprint keep MCV::canDeploy() false for
    as long as they stand there, and nothing else moves them: a generated
    MCV-only start puts the whole army on the nearest tiles round the MCV, and
    on an all-rock plateau the opening step has no sand to send them to.

    When such units are all that stands in the way, step them, and the ring
    hemming them in, out to the nearest free ground, while the MCV stays put.
    Anything else on the footprint (another house's unit, a human-commanded
    unit, another MCV, the wrong ground) is left to the ordinary relocation.
*/
bool QuantBot::clearMcvFootprint(const MCV* pMCV) {
    const Coord at=pMCV->getLocation();
    const Coord size=getStructureSize(Structure_ConstructionYard);
    const int limit=currentGame->getGameInitSettings().getGameOptions().maximumNumberOfConstructionYardsOverride;
    if(limit>0&&getHouse()->getNumItems(Structure_ConstructionYard)>=limit) return false;
    const auto& map=getMap();
    for(int dy=0;dy<size.y;++dy) for(int dx=0;dx<size.x;++dx) {
        if(!map.tileExists(at.x+dx,at.y+dy)) return false;
        const auto* tile=map.getTile(at.x+dx,at.y+dy);
        if(!map.isBuildableRock(at.x+dx,at.y+dy)||planningHasStructure(tile)) return false;
    }
    // Margin 0 is the footprint, margin 1 the ring round it.
    auto within=[&](Coord p,int margin) {
        return p.x>=at.x-margin&&p.x<at.x+size.x+margin&&p.y>=at.y-margin&&p.y<at.y+size.y+margin;
    };
    auto ours=[&](const UnitBase* unit) {
        return unit->getOwner()==getHouse()&&unit->isRespondable()&&unit->getItemID()!=Unit_MCV
            &&unitRole(unit,{UnitRole::Human})==UnitRole::Free;
    };
    auto leaving=[&](const UnitBase* unit) { return unit->isMoving()&&!within(unit->getDestination(),1); };
    std::vector<const UnitBase*> movers;
    int blockers=0,departing=0;
    for(const auto* unit:getUnitList()) {
        if (honestEnemyKnowledgeActive() && (!unit->getOwner()
            || unit->getOwner()->getTeamID() != getHouse()->getTeamID())
            && !QuantBotKnowledge::currentlyObserves(*unit,map,getHouse()->getTeamID())) continue;
        if(unit==pMCV||!unit->isActive()||!unit->isAGroundUnit()||unit->isAFlyingUnit()) continue;
        const Coord p=unit->getLocation();
        if(!within(p,1)) continue;
        const bool onFootprint=within(p,0);
        if(!ours(unit)) {
            if(onFootprint) return false;
            continue;
        }
        blockers+=onFootprint;
        if(leaving(unit)) departing+=onFootprint;
        else movers.push_back(unit);
    }
    if(blockers==0) return false;
    std::sort(movers.begin(),movers.end(),
        [](const UnitBase* a,const UnitBase* b) { return a->getObjectID()<b->getObjectID(); });
    std::set<std::pair<int,int>> taken;
    int ordered=0;
    for(const auto* unit:movers) {
        const Coord from=unit->getLocation();
        Coord best=Coord::Invalid();
        int bestWalk=std::numeric_limits<int>::max();
        // The nearest ring of free ground outside the cleared zone that has any.
        for(int margin=2;margin<=kMcvClearanceReach&&best.isInvalid();++margin)
            for(int y=at.y-margin;y<at.y+size.y+margin;++y)
                for(int x=at.x-margin;x<at.x+size.x+margin;++x) {
                    const Coord p(x,y);
                    if(within(p,margin-1)||!map.tileExists(p)||taken.count({x,y})) continue;
                    const auto* tile=map.getTile(p);
                    if(tile->isMountain()||planningHasStructure(tile)||planningHasGroundObject(tile)
                        ||planningSpiceBloom(p)||(!honestEnemyKnowledgeActive()&&!unit->canPass(x,y))||dangerAt(p)>0) continue;
                    const int walk=blockDistance(from,p).lround();
                    if(walk<bestWalk) { bestWalk=walk; best=p; }
                }
        if(best.isInvalid()) continue;
        doMove2Pos(unit,best.x,best.y,true);
        taken.insert({best.x,best.y});
        ++ordered;
        traceDecision("mcv_footprint_step",AITelemetry::Record().set("mcv",pMCV->getObjectID())
            .set("unit",unit->getObjectID()).set("item",unit->getItemID())
            .set("from_x",from.x).set("from_y",from.y).set("x",best.x).set("y",best.y));
    }
    return ordered>0||departing>0;
}

void QuantBot::manageMcv(const MCV* pMCV) {
    if(pMCV->getDeploymentTimer() > 0) return;
    if(planningBuilder!=NONE_ID) {
        planningBuilder=NONE_ID;
        clearPlacementCache();
    }
    const Uint32 id=pMCV->getObjectID();
    if (const auto lift=airliftJobs.find(id); lift!=airliftJobs.end()) {
        if (lift->second.kind==AirliftKind::Colonist) return;
        // A ground mission's drop is persisted by the existing airlift save format too.
        // Reconstitute the ordinary MCV assignment if this was a reload during preparation/transit.
        if (lift->second.kind==AirliftKind::ColonistGround && !mcvExpansionSites.count(id)) {
            mcvExpansionSites[id]=lift->second.drop;mcvSurveyCycles[id]=getGameCycleCount();
        }
    }
    // MCV_LOST evidence (EconomyFirst, Stefan 2026-11-28: "the mcvs can expand whenever"): where each MCV goes,
    // so a loss before deploying can be told apart by site, distance, escort and attacker.
    if (currentGame->isCitySimEnabled() && economyLogEnabled()) {
        auto& track=cityLessons.mcvTracks[id];
        if (track.born==0) { track.born=getGameCycleCount()+1; track.start=pMCV->getLocation(); }
        track.last=pMCV->getLocation();
        if (const auto it=mcvExpansionSites.find(id); it!=mcvExpansionSites.end()) track.target=it->second;
        int escorts=0;
        for (const auto& entry : colonistEscorts()) escorts+=entry.second==id;
        track.escorts=escorts;
    }
    // Progress refreshes the retry timer; traffic gets a grace period after arrival.
    if(pMCV->isMoving()) {
        mcvSurveyCycles[id]=getGameCycleCount();
        return;
    }
    if(pMCV->wasForced()) {
        if (botConfig().force.firstMcvSiteRecovery && pMCV->getFailedPathAttempts() >= 2
            && gameMode == GameMode::Custom && !campaignPolicyApplies() && !currentGame->isCitySimEnabled()
            && getHouse()->getNumLostItems(Structure_ConstructionYard) == 0) {
            const Coord from = pMCV->getLocation(), blocked = pMCV->getDestination();
            // Native route failure is saved. Taking a step/new order resets it,
            // and consecutive failures are separated by a 500+ cycle retry.
            // Do not use the transient stall clock or remember rejected sites.
            if (blocked.isValid() && blocked != from
                && std::max(std::abs(blocked.x - from.x), std::abs(blocked.y - from.y)) == 1) {
                const auto* blocker = stationaryOwnOriginBlocker(pMCV, blocked);
                if (blocker && openingNeedsRefineryShore()) {
                    const Coord target = findOpeningShoreLocation(pMCV, true);
                    if (target.isValid()) {
                        if (AITelemetry::log().enabled())
                            traceDecision("first_mcv_site_recovery", AITelemetry::Record().set("mcv", id)
                                .set("result", "stalled_own_origin").set("unit", blocker->getObjectID())
                                .set("x", blocked.x).set("y", blocked.y).set("from_x", from.x).set("from_y", from.y)
                                .set("target_x", target.x).set("target_y", target.y)
                                .set("failed_paths", static_cast<int>(pMCV->getFailedPathAttempts())));
                        doMove2Pos(pMCV, target.x, target.y, true);
                        mcvSurveyCycles[id] = getGameCycleCount();
                    }
                }
            }
        }
        return;
    }
    if (manageFieldExpansionMcv(pMCV)) return;
    const Coord location=pMCV->getLocation();
    const bool expansion=currentGame->isCitySimEnabled()&&getHouse()->getNumItems(Structure_ConstructionYard)>0;
    const Uint32 cycle=getGameCycleCount();
    const auto surveyed=mcvSurveyCycles.find(id);
    const bool stale=surveyed==mcvSurveyCycles.end()||cycle-surveyed->second>=MILLI2CYCLES(5000);

    auto remembered=[&]() {
        const auto it=mcvExpansionSites.find(id);
        return it!=mcvExpansionSites.end() ? it->second : Coord::Invalid();
    };
    Coord target=expansion ? remembered() : Coord::Invalid();
    const char* choice="remembered";
    bool surveyedNow=false;
    // After five seconds without movement, a blocked destination can be
    // replaced. Progress and brief traffic keep the existing assignment.
    const bool deployableHere=mcvMayDeployHere(pMCV,expansion);
    if(expansion&&(stale||(target.isValid()&&!mcvSiteUsable(pMCV,target)))) {
        mcvSurveyCycles[id]=cycle;
        surveyedNow=true;
        // Grow on the formation the base already stands on first unless it
        // has no room, already runs its share of yards, or a ready generated
        // Civ Wars base wants a strategic island. A stalled trip can use the
        // nearest clear footprint; moving MCVs retain their
        // assignments above.
        //
        // A colony mission reverses the order: new rock is offered first and
        // the local search stays the fallback, so an MCV with nowhere safe to
        // go still becomes a yard where it stands instead of waiting.
        //
        // A trip already under way to a remote formation is kept while its
        // site is still a legal footprint. The survey re-runs every five
        // seconds and ranks formations by distance from the main base, and an
        // MCV that has left its home rock no longer stands on a full
        // formation, so without this it could be sent between two equally good
        // formations, or back home, for ever.
        const bool onTrip=target.isValid()&&mcvSiteUsable(pMCV,target)&&!onOwnRockFormation(target);
        bool byZoneRoom=false;
        const bool colonise=onTrip||colonyMissionDue(pMCV,&byZoneRoom);
        Coord site=onTrip ? target : colonise ? findRockExpansionSite(pMCV) : Coord::Invalid();
        const bool colonyChosen=!onTrip&&site.isValid();
        choice=site.isValid() ? "colony" : "local";
        if(!site.isValid()) {
            site=findLocalDeploySite(pMCV,(deployableHere||stale) ? Coord::Invalid() : target);
            if(!site.isValid()) {
                choice="expansion";
                if(!colonise) site=findRockExpansionSite(pMCV);
            }
            if(!site.isValid()) {
                // The local search has just failed for this MCV: there is no
                // usable yard footprint on the rock the base stands on, whatever
                // the base survey last measured. A core building that could only
                // ever be built at home must not keep the colonist parked, so
                // the remote survey runs once more with that prerequisite
                // waived. The delivered colonist in the reported match waited a
                // minute here because the base briefly reported room again.
                // A trip already under way never reaches this point: it was
                // kept above.
                site=findRockExpansionSite(pMCV,true);
                if(site.isValid()) choice="expansion_no_local";
            }
        }
        if(site.isValid()) {
            target=site;
            mcvExpansionSites[id]=site;
            // AiRockExpansion: a colonist committed to new rock (own=1: no other rule would have sent it).
            if(colonyChosen&&rockExpansionEnabled()&&cityExpansion.colonists.emplace(id,byZoneRoom).second)
                SDL_Log("ROCK_EXPANSION: house=%d event=sent own=%d mcv=%u x=%d y=%d target_x=%d target_y=%d "
                        "no_zone_site=%d zones=%d free_footprints=%d yards=%d cycle=%u", getHouse()->getHouseID(),
                        int(byZoneRoom), id, location.x, location.y, site.x, site.y, int(cityExpansion.noZoneSite),
                        cityExpansion.zoneCount, availableBaseFootprints,
                        getHouse()->getNumItems(Structure_ConstructionYard), cycle);
        } else if(!mcvSiteUsable(pMCV,target)) {
            target=Coord::Invalid();
            mcvExpansionSites.erase(id);
            choice="none";
        }
    }

    if (target.isValid() && prepareColonistTrip(pMCV,target)) return;
    const bool atTarget=target.isValid()&&target==location;
    const bool ready=(!expansion||atTarget)&&deployableHere;
    // Read what the trace needs while the MCV still exists: a successful
    // deployment destroys it. The formation checks are only worth their flood
    // fills when a stalled MCV is actually being reported.
    const uint64_t signature=(static_cast<uint64_t>(target.isValid()?target.x+1:0)<<40)
        ^(static_cast<uint64_t>(target.isValid()?target.y+1:0)<<24)
        ^(static_cast<uint64_t>(ready?1:0)<<16)^(static_cast<uint64_t>(atTarget?1:0)<<8)
        ^static_cast<uint64_t>(expansion?1:0);
    const bool report=ready||lastMcvTrace[id]!=signature;
    const bool couldDeploy=pMCV->canDeploy();
    const bool ownFormation=report&&onOwnRockFormation(location);
    // AiRockExpansion: far ground on a formation the city already holds is a colony too (kOwnFormationGap).
    const bool farGround=ownFormation&&rockExpansionEnabled()&&farFromBuildRange(location);
    const int formationYards=report&&expansion ? yardsOnFormation(location) : 0;
    const bool colonyMission=report&&colonyMissionDue(pMCV);
    const bool deployed=ready&&doDeploy(pMCV);
    // A builder seat deploys at its own turns: an MCV ready here waits for it where native QuantBot
    // deploys, instead of being sent to another site every five seconds.
    const bool seatHolds=ready&&!deployed&&botConfig().force.seatMcvHold&&AgentSeat::ownsBuild(this);
    bool clearing=false;
    if(deployed && currentGame->isCitySimEnabled() && economyLogEnabled()) {
        // MCV_DEPLOYED (EconomyFirst evidence): where a yard went up and how far the nearest enemy building is.
        int enemyGap=-1;
        if (honestEnemyKnowledgeActive()) {
            for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
                if (!contact.structure || !QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())) continue;
                const Coord point(std::clamp(location.x, contact.location.x, contact.location.x+contact.size.x-1),
                                  std::clamp(location.y, contact.location.y, contact.location.y+contact.size.y-1));
                const int gap = blockDistance(location, point).lround();
                if (enemyGap < 0 || gap < enemyGap) enemyGap = gap;
            }
        } else
        for (const auto* structure : getStructureList()) {
            if (!structure->getOwner() || structure->getHealth() <= 0
                || structure->getOwner()->getTeamID() == getHouse()->getTeamID()) continue;
            const int gap=blockDistance(location, structure->getClosestPoint(location)).lround();
            if (enemyGap < 0 || gap < enemyGap) enemyGap=gap;
        }
        SDL_Log("MCV_DEPLOYED: house=%d mcv=%u x=%d y=%d enemy_tiles=%d yards=%d choice=%s home=%d cycle=%u",
                getHouse()->getHouseID(), id, location.x, location.y, enemyGap,
                getHouse()->getNumItems(Structure_ConstructionYard), choice, int(ownFormation),
                getGameCycleCount());
    }
    if(deployed) {
        noteCityExpansionDeploy(id,location,ownFormation&&!farGround);
        colonistDeployed(id,location);
        cityLessons.mcvTracks.erase(id);
        mcvExpansionSites.erase(id);
        mcvSurveyCycles.erase(id);
        rockSurveyCycle=std::numeric_limits<Uint32>::max();
        clearPlacementCache();
    } else if(!deployableHere&&(!expansion||atTarget)&&botConfig().force.clearMcvFootprint
        &&mcvSiteRulesAllow(pMCV,expansion)&&clearMcvFootprint(pMCV)) {
        // Our own units are all that block the yard here: they step aside and
        // the MCV stays. The survey clock restarts, so it is not driven off or
        // given another site while they leave.
        mcvSurveyCycles[id]=cycle;
        clearing=true;
    } else if(!expansion&&stale&&!seatHolds) {
        mcvSurveyCycles[id]=cycle;
        const Coord pos=findMcvPlaceLocation(pMCV);
        if(pos.isValid()) doMove2Pos(pMCV,pos.x,pos.y,true);
    } else if(target.isValid()&&!atTarget&&surveyedNow) {
        // A colonist leaves its home rock only with its escort gathered beside
        // it; the escort is ordered to it in checkAllUnits meanwhile. Once off
        // the home rock it keeps going, escort or not: turning back would
        // strand it between the two formations.
        bool awaitingEscort=false;
        if(expansion&&!onOwnRockFormation(target)) {
            bool gathered=true;
            const int escorts=colonistEscortCount(pMCV,&gathered);
            awaitingEscort=(escorts==0||!gathered)&&onOwnRockFormation(location);
            traceDecision("colonist_escort",AITelemetry::Record().set("mcv",id)
                .set("x",location.x).set("y",location.y).set("target_x",target.x).set("target_y",target.y)
                .set("escorts",escorts).set("gathered",gathered).set("departing",!awaitingEscort));
        }
        // Reissue only at the retry cadence or after a permanent obstruction.
        if(!awaitingEscort) doMove2Pos(pMCV,target.x,target.y,true);
    }

    if(report) {
        lastMcvTrace[id]=signature;
        traceDecision("mcv_deployment",AITelemetry::Record().set("mcv",id)
            .set("x",location.x).set("y",location.y)
            .set("target_x",target.isValid()?target.x:-1).set("target_y",target.isValid()?target.y:-1)
            .set("site",choice).set("expansion",expansion).set("deployed",deployed)
            .set("at_target",atTarget).set("can_deploy",couldDeploy).set("clearing_footprint",clearing)
            .set("own_formation",ownFormation)
            .set("formation_yards",formationYards)
            .set("colony_mission",colonyMission)
            .set("base_free_footprints",availableBaseFootprints)
            .set("base_production_room_blocked",baseProductionRoomBlocked)
            .set("danger",dangerAt(location,Coord(2,2)))
            .set("defence_ready",expansionDefenceReady())
            .set("yards",getHouse()->getNumItems(Structure_ConstructionYard)));
    }
    if(deployed) lastMcvTrace.erase(id);
}

Uint32 QuantBot::mainConstructionYardID() const {
    // The oldest surviving yard anchors the main base and already sits inside
    // its defence.
    Uint32 mainYard = NONE_ID;
    for (const auto* structure : getStructureList())
        if (structure->getOwner() == getHouse() && structure->getHealth() > 0
            && structure->getItemID() == Structure_ConstructionYard
            && (mainYard == NONE_ID || structure->getObjectID() < mainYard))
            mainYard = structure->getObjectID();
    return mainYard;
}

QuantBot::ExpansionCoverFacts QuantBot::collectExpansionCoverFacts() const {
    // One pass yields both facts the cover test needs. The main-yard rule is
    // mainConstructionYardID()'s: the lowest object id among living owned
    // yards. The turret list keeps structure-list order, so the coverage
    // count below is the same count the per-call walk produced.
    ExpansionCoverFacts facts;
    facts.turretRadius =
        std::max(1,currentGame->objectData.data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange-1);
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getHealth() <= 0) continue;
        const auto item = structure->getItemID();
        if (item == Structure_ConstructionYard
            && (facts.mainYardID == NONE_ID || structure->getObjectID() < facts.mainYardID))
            facts.mainYardID = structure->getObjectID();
        if (item == Structure_RocketTurret) facts.turrets.push_back(structure->getLocation());
    }
    return facts;
}

int QuantBot::expansionTurretsMissing(const StructureBase* yard, bool planned,
                                      const ExpansionCoverFacts& facts) const {
    // Reject anything that is not a construction yard before touching the
    // main-yard anchor: isExpansionYard() already returns false for every
    // other item, so this returns 0 on exactly the same inputs as before
    // while skipping the structure-list walk for the whole base.
    if (!yard || yard->getItemID()!=Structure_ConstructionYard
        || yard->getOwner()!=getHouse() || yard->getHealth()<=0
        || !isExpansionYard(yard->getItemID(),yard->getObjectID(),facts.mainYardID)) return 0;
    const int radius=facts.turretRadius;
    int coverage=0;
    for (const auto& turret : facts.turrets)
        if (RocketTurretPolicy::coversBuilding(turret,yard->getLocation(),yard->getStructureSize(),radius)) ++coverage;
    if (planned) for (const auto& entry:plannedStructures())
        if (entry.second.item==Structure_RocketTurret
            && RocketTurretPolicy::coversBuilding(entry.second.location,yard->getLocation(),yard->getStructureSize(),radius)) ++coverage;
    return std::max(0,3-coverage);
}

int QuantBot::expansionTurretsMissing(const StructureBase* yard, bool planned) const {
    // Single-shot callers keep the original signature and behaviour. The
    // original guard's cheap rejections run first, so an unowned or destroyed
    // structure still costs nothing and never triggers a structure-list walk.
    if (!yard || yard->getItemID()!=Structure_ConstructionYard
        || yard->getOwner()!=getHouse() || yard->getHealth()<=0) return 0;
    return expansionTurretsMissing(yard,planned,collectExpansionCoverFacts());
}

bool QuantBot::expansionDefenceReady(bool needsLocalSpace) const {
    if (gameMode != GameMode::Custom || !currentGame->isCitySimEnabled() || builderOnly()
        || getHouse()->getNumItems(Structure_ConstructionYard) == 0) return true;
    const auto& data = currentGame->objectData.data;
    const int house = getHouse()->getHouseID();
    // A base with nowhere left to put a production building cannot finish its
    // core where it stands: the missing factory is the very thing the colony
    // has to make room for. Waive that prerequisite only once the survey has
    // measured the base as built out, so the gate cannot close on itself.
    //
    // A caller that has just failed to find any site at home knows the same
    // thing first-hand, and more recently than the survey: the reported
    // colonist stood idle for a minute because the base measurement briefly
    // reported room again while its rock held no legal footprint at all.
    const bool builtOut = needsLocalSpace
        || (rockSurveyCycle != std::numeric_limits<Uint32>::max() && baseBuiltOut());
    // Complete the core first. Rocket cover is not a prerequisite: the new
    // rock has no turrets until a yard stands on it, and the yard is what
    // builds them there (expansionTurretsMissing() orders its three covers).
    // The escort protects the trip; a yard lost before its covers stand
    // leaves the rock free for the next one. Recovery of the only yard is exempt.
    if (!builtOut)
        for (Uint32 item : {Structure_HeavyFactory, Structure_HighTechFactory, Structure_RepairYard})
            if (data[item][house].enabled && data[item][house].techLevel <= getHouse()->getTechLevel()
                && getHouse()->getNumItems(item) == 0) return false;
    return true;
}

bool QuantBot::isExpansionYard(Uint32 item, Uint32 objectID, Uint32 mainYardID) {
    // Every yard other than the anchor — and every yard still only planned —
    // belongs to an expansion that has to be covered from scratch.
    return item == Structure_ConstructionYard && mainYardID != NONE_ID && objectID != mainYardID;
}

int QuantBot::lostYardsNear(int x, int y, int radius) const {
    // Yard losses stay in the retained history far longer than the placement
    // block, so a site that keeps eating construction yards stays recognisable
    // after the short-term block expires.
    int lost = 0;
    for (const auto& loss : recentStructureLosses)
        if (loss.item == Structure_ConstructionYard
            && std::max(std::abs(loss.location.x-x),std::abs(loss.location.y-y)) <= radius) ++lost;
    return lost;
}

int QuantBot::colonistsLost() const {
    return static_cast<int>(std::count_if(recentStructureLosses.begin(),recentStructureLosses.end(),
        [](const auto& loss) { return loss.item == Unit_MCV; }));
}

void QuantBot::recordLostColonists() {
    // Deployment erases an MCV's remembered site, so a site whose MCV no
    // longer exists belongs to one that never arrived. One bound for another
    // formation was a colonist lost on the way; it joins the retained loss
    // history (and ages out with it) at the site it was sent to, which keeps
    // the saved layout unchanged. Ids are handled in order so every peer
    // records the same history whatever its hash map iteration order.
    std::vector<Uint32> vanished;
    for (const auto& entry : mcvExpansionSites)
        if (currentGame->getObjectManager().getObject(entry.first) == nullptr) vanished.push_back(entry.first);
    std::sort(vanished.begin(), vanished.end());
    for (Uint32 id : vanished) {
        const Coord site = mcvExpansionSites[id];
        if (site.isValid() && !onOwnRockFormation(site)) {
            recentStructureLosses.push_back({site, Coord(2,2), getGameCycleCount(), static_cast<Uint32>(Unit_MCV)});
            traceDecision("colonist_lost", AITelemetry::Record().set("mcv", id).set("x", site.x).set("y", site.y)
                .set("colonists_lost", colonistsLost()));
        }
        mcvExpansionSites.erase(id);
        mcvSurveyCycles.erase(id);
        lastMcvTrace.erase(id);
    }
}

const std::map<Uint32,Uint32>& QuantBot::colonistEscorts() const {
    const Uint32 now = getGameCycleCount();
    if (colonistEscortCycle == now) return colonistEscortSet;
    colonistEscortCycle = now;
    colonistEscortSet.clear();
    if (currentGame == nullptr || builderOnly() || gameMode != GameMode::Custom
        || (!currentGame->isCitySimEnabled() && !fieldExpansionActive())) return colonistEscortSet;
    // A colonist is an MCV on its way to another formation: its saved site
    // says so. In id order, so every peer gives escorts out the same way.
    std::vector<const UnitBase*> colonists;
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner() != getHouse() || unit->getItemID() != Unit_MCV || unit->getHealth() <= 0) continue;
        const auto site = mcvExpansionSites.find(unit->getObjectID());
        if (site == mcvExpansionSites.end() || site->second.isInvalid()
            || (onOwnRockFormation(site->second) && !fieldExpansionActive())) continue;
        colonists.push_back(unit);
    }
    if (colonists.empty()) return colonistEscortSet;
    std::sort(colonists.begin(), colonists.end(),
        [](const UnitBase* a, const UnitBase* b) { return a->getObjectID() < b->getObjectID(); });
    // Free vehicles only: never an attacker already committed, an emergency
    // defender, a repair run or a human order. Infantry cannot keep pace.
    std::vector<const UnitBase*> pool;
    for (const auto* unit : getUnitList()) {
        if (!orderableCombatUnit(unit) || !unit->isAGroundUnit() || unit->isInfantry()) continue;
        if (unitRole(unit, {UnitRole::Repair, UnitRole::Defence, UnitRole::Wave}) != UnitRole::Free) continue;
        if (unit->getAttackMode() == HUNT || unit->getAttackMode() == RETREAT) continue;
        pool.push_back(unit);
    }
    std::vector<bool> taken(pool.size(), false);
    for (const auto* colonist : colonists) {
        struct Pick { size_t index; int distance; Uint32 id; };
        std::vector<Pick> picks;
        for (size_t i = 0; i < pool.size(); ++i)
            if (!taken[i]) picks.push_back({i, blockDistance(colonist->getLocation(), pool[i]->getLocation()).lround(),
                pool[i]->getObjectID()});
        std::sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) {
            return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
        });
        for (size_t i = 0; i < picks.size() && i < size_t(kColonistEscortSize); ++i) {
            taken[picks[i].index] = true;
            colonistEscortSet[picks[i].id] = colonist->getObjectID();
        }
    }
    return colonistEscortSet;
}

int QuantBot::colonistEscortCount(const UnitBase* mcv, bool* gathered) const {
    if (gathered) *gathered = true;
    if (mcv == nullptr) return 0;
    int escorts = 0;
    for (const auto& entry : colonistEscorts()) {
        if (entry.second != mcv->getObjectID()) continue;
        ++escorts;
        const auto* unit = getObject(entry.first);
        if (gathered && (!unit || blockDistance(unit->getLocation(), mcv->getLocation()).lround() > kEscortAssemblyRadius))
            *gathered = false;
    }
    return escorts;
}

bool QuantBot::escortColonist(const UnitBase* unit) {
    if (unit == nullptr || unit->getOwner() != getHouse()) return false;
    const auto& escorts = colonistEscorts();
    const auto entry = escorts.find(unit->getObjectID());
    if (entry == escorts.end()) return false;
    const auto* colonist = getObject(entry->second);
    if (colonist == nullptr) return false;
    // Area Guard, never a forced march: the escort turns on whatever comes near it on the way
    // and at the new rock, and re-forms afterwards.
    if (unit->getAttackMode() != AREAGUARD) doSetAttackMode(unit, AREAGUARD);
    // No formation pace: an escort is never capped to a group's speed, so it always catches up
    // with its MCV.
    if (unit->isInFormation()) const_cast<UnitBase*>(unit)->leaveFormation();
    // The escort forms round the colonist as a moving anchor (docs/formations.md): a ring
    // facing where the MCV is going, from its tile. The MCV keeps its own order and path; the
    // escort only follows its ring place. Sonic escorts take the front places, so no escort and
    // not the MCV stands ahead of one. The guard point follows the ring place, so Area Guard
    // never pulls the escort back onto the MCV.
    const Coord ringTile = colonistEscortPlace(unit, colonist);
    const_cast<UnitBase*>(unit)->setGuardPoint(ringTile.isValid() ? ringTile : colonist->getLocation());
    if (unit->hasATarget()) return true;
    const Coord at = unit->getLocation();
    if (ringTile.isInvalid() || at == ringTile) return true;
    // Every new order resets the route and the escort waits for a new path, so a small shift
    // of the place never re-orders an escort already walking to near it.
    const Coord walkingTo = unit->getDestination();
    const bool walking = walkingTo.isValid() && walkingTo != at;
    if (walking && std::max(std::abs(walkingTo.x - ringTile.x), std::abs(walkingTo.y - ringTile.y)) <= kEscortPlaceSlack)
        return true;
    // A new order aims where the place will be one MCV tile on, so it stays good for longer;
    // an escort standing there waits for the MCV to come up.
    Coord leadTile = colonistEscortPlace(unit, colonist, 1);
    if (leadTile.isInvalid()) leadTile = ringTile;
    if (walkingTo == leadTile) return true;
    if (currentGame->getPathRequestQueueSize() > 150) return true;
    doMove2Pos(unit, leadTile.x, leadTile.y, false);
    const_cast<UnitBase*>(unit)->setGuardPoint(ringTile);
    return true;
}

void QuantBot::keepColonistEscortsInPlace() {
    if (currentGame == nullptr || builderOnly() || gameMode != GameMode::Custom || !currentGame->isCitySimEnabled()) return;
    // Only while an MCV with a site drives: the escort set is not even derived otherwise.
    bool driving = false;
    for (const auto& entry : mcvExpansionSites) {
        const auto* mcv = dynamic_cast<const UnitBase*>(getObject(entry.first));
        if (mcv != nullptr && entry.second.isValid() && mcv->getDestination().isValid()
            && mcv->getDestination() != mcv->getLocation()) {
            driving = true;
            break;
        }
    }
    if (!driving) return;
    std::vector<Uint32> ids;
    for (const auto& entry : colonistEscorts()) ids.push_back(entry.first);
    for (Uint32 id : ids) {
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(id));
        if (unit == nullptr) continue;
        // As in checkAllUnits(): a human order, and a captured Devastator's arming, come first.
        if (unitRole(unit, {UnitRole::Human}) != UnitRole::Free) continue;
        if (unit->getItemID() == Unit_Devastator && unit->getDeviationEpisode().credits()) continue;
        escortColonist(unit);
    }
    // The unit pass later this cycle derives the escort set afresh, after its own role changes,
    // exactly as it did without this upkeep.
    colonistEscortCycle = std::numeric_limits<Uint32>::max();
}

Coord QuantBot::colonistEscortPlace(const UnitBase* escort, const ObjectBase* colonist, int lead) const {
    const auto* mcv = dynamic_cast<const UnitBase*>(colonist);
    if (mcv == nullptr) return Coord::Invalid();
    // Heading: where the MCV is driving, else towards its colony site, else north.
    const Coord here = mcv->getLocation();
    Coord ahead = mcv->getDestination();
    if (ahead.isInvalid() || ahead == here) {
        const auto site = mcvExpansionSites.find(mcv->getObjectID());
        ahead = site != mcvExpansionSites.end() ? site->second : Coord::Invalid();
    }
    Coord forward = (ahead.isValid() && ahead != here) ? FormationPlanner::facing(here, ahead) : Coord(0, -1);
    if (forward == Coord(0, 0)) forward = Coord(0, -1);
    const Coord lateral(-forward.y, forward.x);
    // The ring's centre: the MCV's tile, or \a lead tiles on along its heading.
    const Coord anchor(here.x + forward.x * lead, here.y + forward.y * lead);
    // This colonist's escorts: sonic units first, then by object id (the map's order).
    std::vector<const UnitBase*> ring;
    for (const auto& entry : colonistEscorts())
        if (entry.second == mcv->getObjectID())
            if (const auto* member = dynamic_cast<const UnitBase*>(getObject(entry.first))) ring.push_back(member);
    std::stable_sort(ring.begin(), ring.end(), [](const UnitBase* a, const UnitBase* b) {
        return FormationPlanner::isSonic(a->getItemID()) && !FormationPlanner::isSonic(b->getItemID());
    });
    // Places as (ahead, across): the two front corners first (each covers the front and a
    // side; three tiles ahead, so an escort still leads while the MCV closes up), then
    // behind, then the flanks. Sonic escorts only take front-row places.
    constexpr int kFrontRow = 3;
    static const std::pair<int, int> places[] = {{kFrontRow, -2}, {kFrontRow, 2}, {-2, 0}, {0, -2}, {0, 2}, {-2, -2}, {-2, 2},
                                                 {kFrontRow, -4}, {kFrontRow, 4}};
    std::vector<bool> taken(std::size(places), false);
    for (const UnitBase* member : ring) {
        const bool sonic = FormationPlanner::isSonic(member->getItemID());
        size_t pick = std::size(places);
        for (size_t i = 0; i < std::size(places) && pick == std::size(places); ++i)
            if (!taken[i] && (!sonic || places[i].first == kFrontRow)) pick = i;
        if (pick == std::size(places)) {
            if (member == escort) return Coord::Invalid();
            continue;
        }
        taken[pick] = true;
        if (member != escort) continue;
        const int along = places[pick].first, across = places[pick].second;
        const Coord wanted(anchor.x + forward.x * along + lateral.x * across,
                           anchor.y + forward.y * along + lateral.y * across);
        // A place is passable when the escort can stand there and nothing but a unit on its way
        // elsewhere (or the escort itself) holds it: a route to a tile a unit stands on fails, and
        // the engine then leaves the escort waiting out a long route-retry delay.
        const auto passable = [&](const Coord& tile) {
            if (honestEnemyKnowledgeActive()) {
                if (!currentGameMap->tileExists(tile) || tile == here) return false;
                const auto* at = currentGameMap->getTile(tile);
                if (planningHasStructure(at) || (at->isMountain() && !escort->crossesMountains()) || planningSpiceBloom(tile)) return false;
                const auto* holder = planningGroundObject(at);
                if (!holder || holder == escort) return true;
                // A hostile unit's intent is private even when it is seen.
                if (!holder->getOwner() || holder->getOwner()->getTeamID() != getHouse()->getTeamID()
                    || !holder->isAUnit()) return false;
                const auto* ally = static_cast<const UnitBase*>(holder);
                return ally->isMoving() || (ally->getDestination().isValid() && ally->getDestination() != tile);
            }
            if (!currentGameMap->tileExists(tile) || tile == here || !FormationOrders::canStand(escort, tile)) return false;
            const Tile* pTile = currentGameMap->getTile(tile);
            if (!planningHasGroundObject(pTile)) return true;
            const ObjectBase* holder = planningGroundObject(pTile);
            if (holder == nullptr || holder == escort) return true;
            if (!holder->isAUnit()) return false;
            const Coord going = static_cast<const UnitBase*>(holder)->getDestination();
            return static_cast<const UnitBase*>(holder)->isMoving() || (going.isValid() && going != tile);
        };
        // An unpassable place: the nearest passable tile still on the same side of the MCV -
        // ahead or behind for a front or rear place, left or right for a corner or flank - and
        // clear of its lane, at least two tiles to that side, so the MCV's own one-tile weaves
        // neither move the escort to another side nor put it in the MCV's way.
        const int unit = forward.x * forward.x + forward.y * forward.y;   // 1, or 2 diagonally
        const auto onSide = [unit](int offset, int place) {
            if (place == 0) return true;
            const int clear = std::min(std::abs(place), 2) * unit;
            return place > 0 ? offset >= clear : offset <= -clear;
        };
        const auto sameSide = [&](const Coord& tile) {
            const Coord d(tile.x - anchor.x, tile.y - anchor.y);
            return onSide(d.x * forward.x + d.y * forward.y, along) && onSide(d.x * lateral.x + d.y * lateral.y, across);
        };
        if (passable(wanted)) return wanted;
        return FormationPlanner::nearestStandable(FormationOrders::memberOf(escort), wanted,
            currentGameMap->getSizeX(), currentGameMap->getSizeY(),
            [&](const FormationPlanner::Member&, const Coord& tile) { return sameSide(tile) && passable(tile); });
    }
    return Coord::Invalid();
}

// === AiParallelYards and AiRockExpansion (default off; CityExpansionPolicy.h) ===
// Stefan's winning city, 2026-11-29: 18 Construction Yards by minute 20 from MCVs deployed at home, then about
// 2,300 placements on other rock formations, while the AIs kept 4-6 yards and never left their home rock.

bool QuantBot::parallelYardsEnabled() const { return botConfig().force.aiParallelYards; }

bool QuantBot::rockExpansionEnabled() const { return botConfig().force.aiRockExpansion; }

bool QuantBot::cityExpansionScope() const {
    return currentGame->isCitySimEnabled() && gameMode == GameMode::Custom && !campaignPolicyApplies()
        && !builderOnly() && getHouse()->getNumItems(Structure_ConstructionYard) > 0;
}

bool QuantBot::yardBuildBacklog() const {
    namespace P = CityExpansionPolicy;
    const auto& data = currentGame->objectData.data;
    const int houseID = getHouse()->getHouseID();
    const bool city = currentGame->isCitySimEnabled();
    const auto buildCycles = [&](Uint32 item) -> int64_t {
        if (!isStructure(item) && !isUnit(item)) return 0;
        const int configured = data[item][houseID].buildtime;
        return currentGame->productionCycles(std::max(1, city ? DuneCity::getCityBuildTime(int(item), configured) : configured));
    };
    std::vector<int64_t> remaining;
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getItemID() != Structure_ConstructionYard
            || structure->getHealth() <= 0) continue;
        const auto* yard = static_cast<const BuilderBase*>(structure);
        if (yard->isUpgrading()) {
            // BuilderBase pays an upgrade in equal shares over 600 ticks.
            const int64_t cost = std::max(1, yard->getUpgradeCost());
            remaining.push_back(std::clamp<int64_t>(cost - yard->getUpgradeProgress().lround(), 0, cost) * 600 / cost);
            continue;
        }
        const auto& queue = yard->getProductionQueue();
        const Uint32 item = yard->getCurrentProducedItem();
        // Nothing to do, held, or a finished building about to be placed: this yard takes the next order now.
        if (queue.empty() || yard->isOnHold() || yard->isWaitingToPlace() || (!isStructure(item) && !isUnit(item))) {
            remaining.push_back(P::kIdle);
            continue;
        }
        int64_t queued = 0;
        for (auto it = std::next(queue.begin()); it != queue.end(); ++it) queued += buildCycles(it->itemID);
        remaining.push_back(P::remainingBuildCycles(yard->getCurrentProductionPrice(),
            yard->getProductionProgress().lround(), buildCycles(item), queued));
    }
    return P::backlogged(remaining, MILLI2CYCLES(P::kBacklogSeconds * 1000));
}

void QuantBot::planCityExpansion(BuildPass& pass) {
    namespace P = CityExpansionPolicy;
    auto& state = cityExpansion;
    const Uint32 now = getGameCycleCount();
    const auto* house = getHouse();
    const int houseID = house->getHouseID();
    const bool scope = pass.citySimEnabled && cityExpansionScope();

    // AiRockExpansion: is there a legal site left for a zone the city wants, and are its zones still growing?
    if (rockExpansionEnabled() && scope) {
        const int zones = house->getNumItems(Structure_ZoneResidential) + house->getNumItems(Structure_ZoneCommercial)
            + house->getNumItems(Structure_ZoneIndustrial);
        if (state.zoneCount < 0 || zones > state.zoneCount) state.zoneGrowthCycle = now;
        state.zoneCount = zones;
        // The zone-site search runs with the rock survey (every 15 s, and again after a yard deploys).
        const bool survey = state.zoneSurveyCycle == std::numeric_limits<Uint32>::max()
            || now - state.zoneSurveyCycle >= Uint32(MILLI2CYCLES(15000)) || rockSurveyCycle == now;
        const auto& data = currentGame->objectData.data;
        bool wanted = false, site = false;
        for (const Uint32 zone : {Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial}) {
            const int valve = zone == Structure_ZoneResidential ? pass.ownResValve
                : zone == Structure_ZoneCommercial ? pass.ownComValve : pass.ownIndValve;
            // Wanted: demand, the mod and tech have it, and the city's size limit still admits it (a city at
            // its limit has no reason to move).
            if (valve <= 0 || !data[zone][houseID].enabled || data[zone][houseID].techLevel > house->getTechLevel()
                || !cityAdmitsStructure(pass, zone)) continue;
            wanted = true;
            if (survey && !site) site = findPlaceLocation(zone).isValid();
        }
        if (survey) {
            state.noZoneSite = wanted && !site;
            state.zoneSurveyCycle = now;
            // Colonists that died on the way are forgotten.
            for (auto it = state.colonists.begin(); it != state.colonists.end();)
                it = getObject(it->first) ? std::next(it) : state.colonists.erase(it);
        }
        // Growth is owed only while the city wants zones: without demand the stall clock starts again.
        if (!wanted) state.zoneGrowthCycle = now;
        const bool stalled = P::zoneStalled(now, state.zoneGrowthCycle, MILLI2CYCLES(60000));
        const bool exhausted = P::zoneRoomExhausted(wanted, state.noZoneSite, stalled);
        if (exhausted && !state.zoneRoomExhausted)
            SDL_Log("ROCK_EXPANSION: house=%d event=due reason=%s zones=%d stall_s=%u free_footprints=%d site_open=%d "
                    "yards=%d cycle=%u", houseID, state.noZoneSite ? "no_zone_site" : "zone_stall", zones,
                    (now - state.zoneGrowthCycle) / Uint32(MILLI2CYCLES(1000)), availableBaseFootprints,
                    int(colonySiteOpen()), house->getNumItems(Structure_ConstructionYard), now);
        state.zoneRoomExhausted = exhausted;
        // Diagnostics (no decision reads it): each survey while the trigger holds, why a colonist may or may not go.
        if (exhausted && survey) {
            const int limit = getGameInitSettings().getGameOptions().maximumNumberOfConstructionYardsOverride;
            const auto demand = colonisationDemand(house->getNumItems(Unit_MCV), limit);
            const auto& r = rockSurveyRejects;
            SDL_Log("ROCK_EXPANSION: house=%d event=gate site=%d lost=%d defence=%d allowed=%d mcvs=%d yards=%d limit=%d "
                    "mcv_due=%d owned=%d small=%d unreachable=%d reserved=%d room=%d enemy=%d eligible=%d refused=%d "
                    "only_owned=%d only_small=%d only_unreachable=%d only_reserved=%d only_room=%d only_enemy=%d "
                    "danger_route=%d starts=%d near0=%d near1=%d near3=%d own_far=%d own_far_eligible=%d "
                    "own_far_small=%d own_far_unreachable=%d own_far_reserved=%d own_far_room=%d own_far_enemy=%d "
                    "cycle=%u", houseID, int(rockExpansionSite.isValid()), colonistsLost(),
                    int(expansionDefenceReady()), int(QuantBotColonisationPolicy::colonisationAllowed(demand)),
                    house->getNumItems(Unit_MCV), house->getNumItems(Structure_ConstructionYard), limit,
                    int(QuantBotColonisationPolicy::due(demand)), r.owned, r.small, r.unreachable, r.reserved, r.room,
                    r.enemy, r.eligible, int(rockSurveyRefused), r.onlyOwned, r.onlySmall, r.onlyUnreachable,
                    r.onlyReserved, r.onlyRoom, r.onlyEnemy, r.dangerRoute, r.starts, r.onlyOwnedNear[0],
                    r.onlyOwnedNear[1], r.onlyOwnedNear[2], r.ownFar, r.ownFarEligible, r.ownFarFirst[0],
                    r.ownFarFirst[1], r.ownFarFirst[2], r.ownFarFirst[3], r.ownFarFirst[4], now);
        }
    } else {
        state.zoneRoomExhausted = state.noZoneSite = false;
        state.zoneCount = -1;
        state.zoneSurveyCycle = std::numeric_limits<Uint32>::max();
    }

    // AiParallelYards: the yard target follows income and build backlog; the base rules' target stays the floor.
    state.parallelBase = pass.cityYardTarget;
    if (!parallelYardsEnabled() || !scope || pass.postponeCapacityMcv || baseBuiltOut()) return;
    const int yards = house->getNumItems(Structure_ConstructionYard);
    const int income = pass.forecastNetIncome / QuantBotSpendingPolicy::horizonMinutes;
    const bool backlog = yardBuildBacklog();
    int target = P::yardTarget(income, yards, backlog, botConfig().force.aiParallelYardsCap);
    if (pass.yardLimit > 0) target = std::min(target, pass.yardLimit);
    const int base = pass.cityYardTarget;
    pass.cityYardTarget = std::max(base, target);
    pass.parallelYardsActive = true;
    pass.parallelYardsBase = base;
    // Save for the MCVs this switch orders: EconomyFirst holds for those below its own target. Half the cash
    // above 2,000 at most (CityLessonsPolicy::economyFirstHold): a poor house keeps its ordinary spending.
    const int from = pass.economyFirstActive ? std::max(base, pass.cityConstructionCapacity) : pass.cityConstructionCapacity;
    const int missing = std::max(0, pass.cityYardTarget - from);
    const int price = currentGame->objectData.data[Unit_MCV][houseID].price;
    pass.parallelYardsHold = std::min(missing * price, CityLessonsPolicy::economyFirstHold(house->getCredits()));
    if (pass.emitStatsLog)
        SDL_Log("PARALLEL_YARDS: house=%d event=target income=%d backlog=%d target=%d base=%d yards=%d capacity=%d "
                "hold=%d cap=%d credits=%d cycle=%u", houseID, income, int(backlog), pass.cityYardTarget, base, yards,
                pass.cityConstructionCapacity, pass.parallelYardsHold, botConfig().force.aiParallelYardsCap,
                house->getCredits(), now);
}

bool QuantBot::parallelYardsMcv(BuildPass& pass, BuilderTurn& turn) {
    if (!pass.parallelYardsActive || turn.pBuilder->getItemID() != Structure_HeavyFactory) return false;
    const int capacity = pass.cityConstructionCapacity + pass.economyFirstMcvsOrdered + pass.parallelYardsMcvsOrdered;
    if (capacity >= pass.cityYardTarget) return false;
    // EconomyFirst orders the MCVs its own target still lacks.
    if (pass.economyFirstActive && capacity < pass.parallelYardsBase) return false;
    const auto* builder = turn.pBuilder;
    // A busy or held factory, or one that cannot add a unit, does its ordinary work.
    if (builder->isUpgrading() || builder->isOnHold() || builder->getProductionQueueSize() > 0
        || getHouse()->isGroundUnitLimitReached()) return false;
    // The held cash is the MCV's: give it back for this order only.
    const int held = turn.reserve.reserved;
    pass.money += held;
    bool ordered = false, mcv = false;
    const char* what = "ordered";
    // EconomyFirst's working runway: production keeps max(1000, the city working reserve) after paying.
    const int price = currentGame->objectData.data[Unit_MCV][getHouse()->getHouseID()].price;
    if (pass.money - price < std::max(1000, pass.cityWorkingReserve)) what = "runway";
    else if (campaignAvailableToBuild(builder, Unit_MCV)) {
        ordered = mcv = produceItemWithLogging(pass, turn, Unit_MCV, __LINE__, "parallel_yards_mcv");
        if (ordered) ++pass.parallelYardsMcvsOrdered;
        else what = "refused";
    } else if (builder->getCurrentUpgradeLevel() < builder->getMaxUpgradeLevel()
               && getHouse()->getCredits() >= builder->getUpgradeCost()) {
        what = "upgrade";
        ordered = upgradeWithLogging(pass, turn, __LINE__);
    } else what = "unavailable";
    pass.money -= held;
    // Every order, and the first refusal of each minute.
    const Uint32 minute = getGameCycleCount() / MILLI2CYCLES(60000);
    if (ordered || cityExpansion.refusedMinute != minute + 1) {
        if (!ordered) cityExpansion.refusedMinute = minute + 1;
        SDL_Log("PARALLEL_YARDS: house=%d event=%s mcv=%d capacity=%d target=%d base=%d credits=%d cycle=%u",
                getHouse()->getHouseID(), what, int(mcv), capacity, pass.cityYardTarget, pass.parallelYardsBase,
                getHouse()->getCredits(), getGameCycleCount());
    }
    // Only an MCV or upgrade actually ordered takes this factory's turn.
    return ordered;
}

void QuantBot::noteCityExpansionDeploy(Uint32 mcv, Coord site, bool homeFormation) {
    const Uint32 now = getGameCycleCount();
    const int houseID = getHouse()->getHouseID();
    const int yards = getHouse()->getNumItems(Structure_ConstructionYard);
    // AiParallelYards: a yard on the home rock, beyond=1 when it takes the yards past the base rules' target.
    if (parallelYardsEnabled() && cityExpansionScope() && homeFormation)
        SDL_Log("PARALLEL_YARDS: house=%d event=deployed mcv=%u x=%d y=%d home=1 beyond=%d yards=%d base=%d cycle=%u",
                houseID, mcv, site.x, site.y, int(yards > cityExpansion.parallelBase), yards, cityExpansion.parallelBase,
                now);
    const auto sent = cityExpansion.colonists.find(mcv);
    if (sent == cityExpansion.colonists.end()) return;
    const bool own = sent->second;
    cityExpansion.colonists.erase(sent);
    if (homeFormation) return;   // it fell back to a site at home: no colony
    cityExpansion.colonies.push_back({site, own});
    // The new formation's room ends the trigger at the next zone survey, and its growth clock starts now.
    cityExpansion.zoneGrowthCycle = now;
    cityExpansion.zoneSurveyCycle = std::numeric_limits<Uint32>::max();
    SDL_Log("ROCK_EXPANSION: house=%d event=deployed own=%d mcv=%u x=%d y=%d colonies=%d yards=%d cycle=%u", houseID,
            int(own), mcv, site.x, site.y, int(cityExpansion.colonies.size()), yards, now);
}

void QuantBot::noteColonyPlacement(Uint32 item, Coord location) {
    if (cityExpansion.colonies.empty() || location.isInvalid()) return;
    // The nearest of our yards says whose ground a placement grows.
    const StructureBase* nearest = nullptr;
    int best = std::numeric_limits<int>::max();
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getItemID() != Structure_ConstructionYard
            || structure->getHealth() <= 0) continue;
        const int distance = blockDistance(location, structure->getLocation()).lround();
        if (distance < best) { best = distance; nearest = structure; }
    }
    if (!nearest) return;
    const Coord yard = nearest->getLocation();
    const auto colony = std::find_if(cityExpansion.colonies.begin(), cityExpansion.colonies.end(),
                                     [&](const auto& founded) { return founded.yard == yard; });
    if (colony == cityExpansion.colonies.end()) return;
    SDL_Log("ROCK_EXPANSION: house=%d event=placed item=%u zone=%d own=%d x=%d y=%d colony_x=%d colony_y=%d distance=%d "
            "cycle=%u", getHouse()->getHouseID(), item, int(DuneCity::isCityZoneStructure(item)), int(colony->own),
            location.x, location.y, yard.x, yard.y, best, getGameCycleCount());
}
