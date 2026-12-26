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

// QuantBot harvesters: harvester safety and harvester strike telemetry.

#include "QuantBotInternal.h"

const std::vector<int>& QuantBot::cityHarvestTrueDanger() {
    const Uint32 now = getGameCycleCount();
    if (cityHarvestDangerCycle == now) return cityHarvestDanger;
    cityHarvestDangerCycle = now;
    const int mapW = getMap().getSizeX(), mapH = getMap().getSizeY();
    cityHarvestDanger.assign(static_cast<size_t>(mapW)*mapH, 0);
    const int radius = botConfig().force.cityHarvestFieldSafetyTiles;
    const int ownTeam = getHouse()->getTeamID();
    auto hostile = [&](const ObjectBase* object) {
        return object->getOwner() && object->getOwner()->getTeamID()!=ownTeam
            && object->getHealth()>0 && object->isActive() && object->canAttack()
            && getMap().tileExists(object->getLocation());
    };
    auto stamp = [&](Coord at, Coord size) {
        for (int y = std::max(0,at.y-radius); y <= std::min(mapH-1,at.y+size.y-1+radius); ++y)
            for (int x = std::max(0,at.x-radius); x <= std::min(mapW-1,at.x+size.x-1+radius); ++x)
                cityHarvestDanger[static_cast<size_t>(y)*mapW+x] += 100;
    };
    if (honestEnemyKnowledgeActive()) {
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
            if (!contact.armed || !QuantBotKnowledge::retained(contact, now)
                || (!contact.structure && contact.item == Unit_Sandworm)
                || !QuantBotKnowledge::hostile(contact, *currentGame, ownTeam)) continue;
            stamp(contact.location, contact.size);
        }
        return cityHarvestDanger;
    }
    // One full-knowledge stamp per live armed object, never a visibility or path query.
    for (const auto* unit : getUnitList()) {
        if (!hostile(unit) || (!unit->isAGroundUnit() && !unit->isAFlyingUnit())) continue;
        const int item = unit->getItemID();
        if (item==Unit_Harvester || item==Unit_CapacityHarvester || item==Unit_FastHarvester
            || item==Unit_RebelHarvester || isCarryallUnit(item) || item==Unit_MCV) continue;
        stamp(unit->getLocation(),Coord(1,1));
    }
    for (const auto* structure : getStructureList())
        if (hostile(structure)) stamp(structure->getLocation(),structure->getStructureSize());
    return cityHarvestDanger;
}

bool QuantBot::manageHarvesterSafety(const Harvester* harvester, SpiceFieldCache* spiceCache) {
    const bool cityFieldChoice = botConfig().force.cityHarvestFieldChoice && citySpiceFfaScope(4);
    const bool honest = honestEnemyKnowledgeActive();
    // A safety pass is not a new issuer: preserve Human/Unknown jobs and queues.
    if (honest && !defenceOrdersAllowed(harvester)) return true;
    if (cityFieldChoice && (harvester->getOwner()!=getHouse() || !harvester->isActive()
        || unitRole(harvester, {UnitRole::Human, UnitRole::Repair, UnitRole::Defence,
            UnitRole::Wave, UnitRole::Escort, UnitRole::ColonyGuard}) != UnitRole::Free))
        return true;
    // Lazy even within this call: a throttled worker needs no new danger survey.
    auto cityDangerAt = [&](Coord p) {
        return getMap().tileExists(p)
            ? cityHarvestTrueDanger()[static_cast<size_t>(p.y)*getMap().getSizeX()+p.x] : 0;
    };
    // Captured workers have only a temporary earning window. Do this before the
    // safety cache's two-second throttle, using the real (damage-shortenable)
    // deviation clock rather than the capture episode's age. No new saved state.
    if (botConfig().deviatedHarvesterEarlyReturn && harvester->getOwner()==getHouse()
        && harvester->wasDeviated() && harvester->getDeviationEpisode().credits()
        && harvester->isActive()) {
        if (unitRole(harvester, {UnitRole::Human, UnitRole::Repair, UnitRole::Defence,
                UnitRole::Wave, UnitRole::Escort, UnitRole::ColonyGuard}) != UnitRole::Free)
            return true;
        const StructureBase* refinery = nullptr;
        FixPoint nearest = FixPt32_MAX;
        for (const auto* structure : getStructureList()) {
            if (structure->getOwner()!=getHouse() || structure->getHealth()<=0
                || !structure->acceptsHarvesterDropoff()) continue;
            const FixPoint distance = blockDistance(harvester->getLocation(),
                structure->getClosestPoint(harvester->getLocation()));
            if (distance < nearest) { nearest=distance; refinery=structure; }
        }
        // Without somewhere to cash in, retain the existing worker policy.
        if (refinery) {
            const FixPoint cargo = harvester->getAmountOfSpice();
            const auto* target = dynamic_cast<const StructureBase*>(harvester->getTarget());
            auto safeCapturedTrip = [&]() {
                if (!cityFieldChoice) return true;
                const Coord entry = refinery->getClosestPoint(harvester->getLocation());
                return cityDangerAt(harvester->getLocation())==0
                    && cityDangerAt(harvester->getDestination())==0
                    && cityDangerAt(harvester->getGuardPoint())==0 && cityDangerAt(entry)==0
                    && TacticalSafetyPolicy::escapeCorridor(harvester->getX(),harvester->getY(),entry.x,entry.y,
                        [&](int x,int y) { return cityDangerAt(Coord(x,y)); });
            };
            if (harvester->isReturning() && cargo>0 && target
                && target->getOwner()==getHouse() && target->getHealth()>0
                && target->acceptsHarvesterDropoff() && safeCapturedTrip()) return true;
            const bool due = cargo>0 && (cargo>=harvester->getSpiceCapacity()/2
                || harvester->getDeviationTimeRemaining()<=MILLI2CYCLES(10000));
            if (due && safeCapturedTrip()) {
                doMove2Object(harvester,refinery);
                traceDecision("captured_harvester_return",AITelemetry::Record()
                    .set("object",harvester->getObjectID()).set("refinery",refinery->getObjectID())
                    .set("cargo",cargo.lround()).set("remaining_cycles",harvester->getDeviationTimeRemaining()));
                return true;
            }
            // Deviating sets GUARD and clears the former owner's job. Put the
            // borrowed worker to work; ordinary safety still chooses its field.
            if (harvester->getAttackMode()==GUARD && !harvester->wasForced()
                && !harvester->hasATarget() && safeCapturedTrip()) doSetAttackMode(harvester,HARVEST);
        }
    }
    const Uint32 now = getGameCycleCount();
    auto& state = harvesterSafety[harvester->getObjectID()];
    const bool newHarvester = state.lastLocation.isInvalid();
    state.lastLocation = harvester->getLocation();
    if (now < state.nextCheck) return state.controlled;
    state.nextCheck = now + MILLI2CYCLES(2000);
    AITelemetry::PerformanceScope safetyScope("ai.harvesterSafety",
        getGameCycleCount(), getHouse()->getHouseID());
    const Coord origin = harvester->getLocation(), destination = harvester->getDestination();
    const auto* heldMission = honest && state.controlled && harvester->getAttackMode()==STOP
        ? currentGame->getQuantBotMissionAuthority().find(harvester->getObjectID()) : nullptr;
    const bool safetyHold = heldMission && heldMission->target==NONE_ID
        && (state.plannedDestination.isValid() ? heldMission->goal==state.plannedDestination
                                               : heldMission->goal==destination);
    auto distance = [](Coord a, Coord b) { return std::max(std::abs(a.x-b.x),std::abs(a.y-b.y)); };
    const int mapW = getMap().getSizeX(), mapH = getMap().getSizeY();
    const std::vector<int>* trueDanger = cityFieldChoice ? &cityHarvestTrueDanger() : nullptr;
    int homeFieldsLevel = 0;
    if (botConfig().force.campaignHomeFields > 0
        && campaignEconomySupport() && lastCalculatedSpice > 0) {
        const auto& heavy = currentGame->objectData.data[Structure_HeavyFactory][getHouse()->getHouseID()];
        if (TacticalSafetyPolicy::homeFieldOpeningScope(
                currentGame->getGameInitSettings().getInitialSpiceTilePermille(),
                heavy.enabled, heavy.techLevel, getHouse()->getTechLevel()))
            homeFieldsLevel = botConfig().force.campaignHomeFields;
    }
    const Coord home = homeFieldsLevel > 0
        ? findBaseCentre(getHouse()->getHouseID()) : Coord::Invalid();
    if (home.isInvalid()) homeFieldsLevel = 0;
    std::array<Coord, NUM_HOUSES> enemyBases;
    int enemyBaseCount = 0;
    if (homeFieldsLevel > 0) {
        for (int house = 0; house < NUM_HOUSES; ++house) {
            const House* enemy = getHouse(house);
            if (!enemy || enemy->isNatives() || enemy->getTeamID() == getHouse()->getTeamID()) continue;
            const Coord centre = honest ? knownEnemyKnowledge().baseCentre(house) : findBaseCentre(house);
            if (centre.isValid()) enemyBases[enemyBaseCount++] = centre;
        }
    }
    auto homeField = [&](Coord p) {
        if (homeFieldsLevel == 0) return true;
        if (p.isInvalid()) return false;
        int enemyDistance = std::numeric_limits<int>::max();
        for (int i = 0; i < enemyBaseCount; ++i)
            enemyDistance = std::min(enemyDistance, distance(p, enemyBases[i]));
        return TacticalSafetyPolicy::homeFieldAllowed(distance(p, home), enemyDistance, homeFieldsLevel);
    };
    // harvesterDanger's size stays a live test: scrambleUnitsAndDefend() below can refresh it.
    auto danger = [&](Coord p) {
        if (trueDanger) return getMap().tileExists(p) ? (*trueDanger)[static_cast<size_t>(p.y)*mapW+p.x] : 0;
        return p.isValid() && p.x < mapW && p.y < mapH
            && harvesterDanger.size() == static_cast<size_t>(mapW*mapH)
            ? harvesterDanger[p.y*mapW+p.x] : 0;
    };
    const bool threatened = danger(origin) > 0
        || (cityFieldChoice && (danger(destination)>0 || danger(harvester->getGuardPoint())>0));
    // Ordinary field choice never steals a promised lift. A real threat still
    // reaches the existing evacuation policy, whatever the worker's cargo state.
    if (cityFieldChoice && !threatened
        && (harvester->isAwaitingPickup() || harvester->hasBookedCarrier())) return true;
    // Remember evacuations before the first hit too. Losing sight of an enemy
    // must not immediately make its spice field attractive again.
    auto rememberUnsafe = [&](Coord p) {
        if (!p.isValid() || danger(p)==0) return;
        for (auto& field : unsafeFields) if (distance(p,field.location)<=3) {
            field.cycle=now; return;
        }
        unsafeFields.push_back({p,now});
    };
    rememberUnsafe(origin);
    rememberUnsafe(destination);
    if (cityFieldChoice) rememberUnsafe(harvester->getGuardPoint());
    // Recently evacuated fields cool down for two minutes, even under fog.
    auto memoryPenalty = [&](Coord p) {
        int penalty = 0;
        for (const auto& field : unsafeFields)
            if (distance(p,field.location) <= 6 && now-field.cycle < MILLI2CYCLES(120000))
                penalty = std::max(penalty, 12-static_cast<int>((now-field.cycle)/MILLI2CYCLES(10000)));
        return penalty;
    };
    auto routeSafe = [&](Coord end) {
        return TacticalSafetyPolicy::escapeCorridor(origin.x,origin.y,end.x,end.y,
            [&](int x,int y) { return danger(Coord(x,y)); });
    };
    const bool generatedCivWars = isCivWarsMatch();
    auto spiceRouteSafe = [&](Coord end) {
        return routeSafe(end) && TacticalSafetyPolicy::spiceCorridor(origin.x,origin.y,end.x,end.y,
            [&](int x,int y) { return getMap().getTile(x,y)->isMountain(); }, generatedCivWars || cityFieldChoice);
    };
    auto fieldPassable = [&](Coord at) {
        if (!honest) return harvester->canPass(at.x, at.y);
        if (!getMap().tileExists(at)) return false;
        const auto* tile = getMap().getTile(at);
        if (tile->isMountain()) return false;
        const auto& knowledge = knownEnemyKnowledge();
        if (knowledge.hasKnownBuildingAt(at)) return false;
        const int team = getHouse()->getTeamID();
        for (const Uint32 id : tile->getNonInfantryGroundObjectList()) {
            if (id == harvester->getObjectID()) return true;
            const auto* object = getObject(id);
            if (!object) continue;
            if (object->getOwner() && object->getOwner()->getTeamID() == team)
                return harvester->canPass(at.x, at.y); // Our service bay/vehicle, not a hostile occupancy query.
            if (currentlyObserves(object, team)) return false;
        }
        // Tracked workers can crush hostile infantry, but not allied infantry.
        for (const Uint32 id : tile->getInfantryList()) {
            const auto* object = getObject(id);
            if (object && object->getOwner() && object->getOwner()->getTeamID() == team) return false;
        }
        return true;
    };
    // Ask for help before the first missile lands. Use the cached visible
    // launcher list, and one nearest threat per check; incident debounce and
    // already-committed forces keep many harvesters from recruiting repeatedly.
    const ObjectBase* clearingTarget=nullptr;
    const bool preserve = retreatPreserveActive();
    int nearestThreat=std::numeric_limits<int>::max();
    for (Uint32 id:visibleHarvestLaunchers) {
        const auto* enemy=getObject(id);
        const auto* known = honest ? defenceContact(id) : nullptr;
        if (honest && (!enemy || !known || !currentlyObserves(enemy, getHouse()->getTeamID()))) continue;
        if (!enemy || enemy->getHealth()<=0 || !enemy->canAttack(harvester)
            || (!preserve && !enemy->isVisible(getHouse()->getTeamID()))
            || enemy->getOwner()->getTeamID()==getHouse()->getTeamID()) continue;
        const int reach = honest ? known->range : enemy->getWeaponRange();
        const int radius = preserve ? std::max(4, reach + 3)
            : TacticalSafetyPolicy::harvesterThreatRadius(enemy->getItemID(),reach);
        const int fromHarvester=distance(origin,enemy->getLocation());
        const int fromJob=destination.isValid() ? distance(destination,enemy->getLocation()) : fromHarvester;
        if (std::min(fromHarvester,fromJob)>radius || fromHarvester>radius+6) continue;
        if (fromHarvester<nearestThreat) { clearingTarget=enemy; nearestThreat=fromHarvester; }
    }
    if (clearingTarget) scrambleUnitsAndDefend(clearingTarget,true);
    // Leave an established safe unloading trip alone when its next job is safe.
    if (harvester->isReturning() && harvester->getAmountOfSpice()>0) {
        const auto* target=dynamic_cast<const StructureBase*>(harvester->getTarget());
        const Coord job=harvester->getGuardPoint();
        if (target && target->getOwner()==getHouse() && target->getHealth()>0
            && target->acceptsHarvesterDropoff() && danger(target->getClosestPoint(origin))==0
            && routeSafe(target->getClosestPoint(origin))
            && (harvester->getAttackMode()==STOP
                || (job.isValid() && homeField(job) && danger(job)==0 && memoryPenalty(job)==0 && spiceRouteSafe(job)))) {
            state.controlled=true;
            if (cityFieldChoice) state.plannedDestination = target->getLocation();
            balanceRefineryReturn(harvester);
            return true;
        }
    }
    // Do not hold a safe vehicle after enemies leave. Keep its existing safe job.
    if (!cityFieldChoice && !threatened && !harvester->isReturning() && destination.isValid()
        && danger(destination)==0 && memoryPenalty(destination)==0
        && harvester->getAttackMode() != STOP && !newHarvester && homeField(destination) && spiceRouteSafe(destination)) {
        state.controlled = false;
        state.retreatUntil = 0;
        return false;
    }
    const CitySpiceShare* share = cityFieldChoice ? &citySpiceShare() : nullptr;
    auto ownDistance = [&](Coord p) {
        return share && getMap().tileExists(p)
            ? static_cast<int>(share->ownDistance[static_cast<size_t>(p.y)*mapW+p.x]) : -1;
    };
    auto ownField = [&](Coord p) {
        if (!share || !getMap().tileExists(p)) return false;
        const uint8_t owner = share->owner[static_cast<size_t>(p.y)*mapW+p.x];
        if (owner!=1 && owner!=2) return false;
        if (!honest) return getMap().getTile(p)->hasSpice();
        const auto amount = knownSpiceAmount(p);
        return amount && *amount > 0;
    };
    bool newCityTrip = newHarvester;
    if (cityFieldChoice && !harvester->isReturning() && harvester->getAmountOfSpice()==0
        && state.plannedDestination.isValid()) {
        // The existing saved reservation records the last unloading refuge;
        // no extra trip history needs to survive a checkpoint.
        for (const auto* structure : getStructureList())
            if (structure->getOwner()==getHouse() && structure->getHealth()>0
                && structure->acceptsHarvesterDropoff()
                && structure->getLocation()==state.plannedDestination) {
                newCityTrip = true;
                break;
            }
    }
    auto traceFieldChoice = [&](Coord from, Coord to, const char* reason) {
        traceDecision("harvester_field_choice",AITelemetry::Record().set("object",harvester->getObjectID())
            .set("from_x",from.x).set("from_y",from.y)
            .set("to_x",to.x).set("to_y",to.y)
            .set("own_distance_old",ownDistance(from))
            .set("own_distance_new",ownDistance(to)).set("reason",reason));
    };
    state.controlled = true;
    std::vector<Coord> peers;
    for (const auto* unit : getUnitList())
        if (unit != harvester && unit->isActive() && unit->getOwner() == getHouse()
            && QuantBotInternal::harvesterItem(unit->getItemID()))
        {
            const auto peer = harvesterSafety.find(unit->getObjectID());
            const Coord reserved = peer != harvesterSafety.end() && peer->second.controlled
                ? peer->second.plannedDestination : Coord::Invalid();
            peers.push_back(reserved.isValid() ? reserved
                : unit->getDestination().isValid() ? unit->getDestination() : unit->getLocation());
        }
    // crowdPenalty summed over every peer for every safe-spice candidate, and
    // the candidate sweep below is the whole map. Stamping each peer's 7x7
    // Chebyshev falloff once makes the query O(1) for the same total: the
    // addends are the same integers, added in a different order, and integer
    // addition is commutative, so scores and therefore tie-breaks are
    // bit-identical. Built here, after peers are gathered, so the reservations
    // earlier harvesters just wrote into plannedDestination are included
    // exactly as before; nothing is retained across harvester decisions.
    DuneCity::ChebyshevWeightField crowdField(3, 12);
    crowdField.build(peers, mapW, mapH);
    AITelemetry::log().performance(getGameCycleCount(),getHouse()->getHouseID(),
        "harvester.crowd_peers",static_cast<int64_t>(peers.size()),-1,false);
    AITelemetry::log().performance(getGameCycleCount(),getHouse()->getHouseID(),
        "harvester.crowd_cells",static_cast<int64_t>(crowdField.storedCells()),-1,false);
    auto crowdPenalty = [&](Coord candidate) { return crowdField.at(candidate.x,candidate.y); };
    Coord best = Coord::Invalid();
    int bestScore = std::numeric_limits<int>::max();
    int safeFields = 0, rejectedRoutes = 0, rejectedHomeFields = 0;
    // Spice membership and plain-tile flags are the only things shared between the
    // harvesters of one checkAllUnits() pass; they are properties of the tile, not
    // of a harvester. Everything that genuinely varies per harvester or changes as
    // earlier harvesters are ordered — danger, remembered unsafe fields, passability
    // of occupied tiles, routes, peers and their plannedDestination reservations —
    // is still evaluated per candidate below. F0 keeps the exact original y-then-x
    // spice order; F1 takes retained shared terrain observations in that same
    // order, without consulting hidden live spice membership.
    SpiceFieldCache localSpice;
    SpiceFieldCache& spice = spiceCache ? *spiceCache : localSpice;
    if (!spice.valid) {
        AITelemetry::PerformanceScope spiceScope("ai.harvester.spice_list",
            getGameCycleCount(), getHouse()->getHouseID());
        spice.tiles.clear();
        spice.plain.clear();
        // 1 = spice on a plain tile (no mountain, no ground object: canPass() is true for
        // every unit there), 2 = spice on any other tile, whose canPass() stays a live
        // per-harvester call.
        auto spiceKind = [&](const Tile* tile) -> uint8_t {
            return !tile->hasSpice() ? 0 : !tile->isMountain() && (honest || !tile->hasAGroundObject()) ? 1 : 2;
        };
        if (honest) {
            size_t knownTiles = 0;
            for (const auto& [at, sight] : knownEnemyKnowledge().terrain) {
                if (!QuantBotKnowledge::recent(sight, now)) continue;
                ++knownTiles;
                if (sight.spice <= 0) continue;
                const Coord candidate(at.second, at.first);
                spice.tiles.push_back(candidate);
                spice.plain.push_back(!getMap().getTile(candidate)->isMountain());
            }
            spice.surveyComplete = knownTiles == static_cast<size_t>(mapW) * mapH;
        } else if (const Uint64* spiceBits = &getMap() == currentGameMap ? currentGameMap->spiceTileBits() : nullptr) {
            // Map::spiceTileBits() marks exactly the tiles whose hasSpice() holds, by tile
            // index (column by column), so only those tiles are read, in storage order. A
            // counting sort by row then lists them in the scan's y-then-x order.
            struct SpiceAt { Coord at; uint8_t kind; };
            std::vector<SpiceAt> columnOrder;
            std::vector<int> rowStart(static_cast<size_t>(mapH) + 1, 0);
            const size_t words = (static_cast<size_t>(mapW) * mapH + 63) / 64;
            for (size_t word = 0; word < words; ++word) {
                Uint64 bits = spiceBits[word];
                for (size_t bit = 0; bits != 0; ++bit, bits >>= 1) {
                    if (!(bits & 1)) continue;
                    const size_t index = word * 64 + bit;
                    const Coord at(static_cast<int>(index / mapH), static_cast<int>(index % mapH));
                    if (const uint8_t kind = spiceKind(getMap().getTile(at.x, at.y))) {
                        columnOrder.push_back({at, kind});
                        ++rowStart[static_cast<size_t>(at.y) + 1];
                    }
                }
            }
            for (int y = 0; y < mapH; ++y) rowStart[static_cast<size_t>(y) + 1] += rowStart[static_cast<size_t>(y)];
            spice.tiles.resize(columnOrder.size());
            spice.plain.resize(columnOrder.size());
            for (const SpiceAt& entry : columnOrder) {
                const int slot = rowStart[static_cast<size_t>(entry.at.y)]++;
                spice.tiles[static_cast<size_t>(slot)] = entry.at;
                spice.plain[static_cast<size_t>(slot)] = entry.kind == 1;
            }
        } else {
            // Tiles are stored column by column: read them in that order, then list
            // the spice tiles in the scan's y-then-x order.
            std::vector<uint8_t> spiceAt(static_cast<size_t>(mapW)*mapH, 0);
            for (int x = 0; x < mapW; ++x) for (int y = 0; y < mapH; ++y)
                spiceAt[static_cast<size_t>(y)*mapW+x] = spiceKind(getMap().getTile(x,y));
            for (int y = 0; y < mapH; ++y) for (int x = 0; x < mapW; ++x)
                if (const uint8_t at = spiceAt[static_cast<size_t>(y)*mapW+x]) {
                    spice.tiles.emplace_back(x,y);
                    spice.plain.push_back(at == 1);
                }
        }
        spice.valid = true;
        ++spice.builds;
    } else {
        ++spice.hits;
    }
    AITelemetry::log().performance(getGameCycleCount(),getHouse()->getHouseID(),
        "harvester.spice_tiles",static_cast<int64_t>(spice.tiles.size()),-1,false);
    // memoryPenalty(p) > 0 exactly when some field that is still cooling down
    // with a positive penalty lies within 6 tiles: stamp those once instead of
    // walking every remembered field for every spice tile. unsafeFields does not
    // change during the sweep. Without such a field nothing is stamped and the
    // map-sized marks are never allocated: every cell reads as unmarked.
    std::vector<uint8_t> remembered;
    for (const auto& field : unsafeFields) {
        if (now-field.cycle >= MILLI2CYCLES(120000)
            || 12-static_cast<int>((now-field.cycle)/MILLI2CYCLES(10000)) <= 0) continue;
        if (remembered.empty()) remembered.assign(static_cast<size_t>(mapW)*mapH, 0);
        const Coord at = field.location;
        for (int y = std::max(0,at.y-6); y <= std::min(mapH-1,at.y+6); ++y)
            for (int x = std::max(0,at.x-6); x <= std::min(mapW-1,at.x+6); ++x)
                remembered[static_cast<size_t>(y)*mapW+x] = 1;
    }
    // The scan's predicates in the same order: spice tiles are on the map, so
    // danger() is the cell's value when the danger field covers the map (it does
    // not change during the sweep), and a plain tile passes canPass(). The scan
    // then kept the first route-safe candidate of the lowest score, which
    // lowestSafeCandidate() finds testing only candidates at least as good: the
    // scan tested every candidate that beat its running best, thousands of long
    // failing corridors from the far map rows for a harvester at the other end
    // of a 384x384 map. rejectedRoutes counts those failed tests (telemetry).
    const int* dangerCells = trueDanger ? trueDanger->data()
        : harvesterDanger.size() == static_cast<size_t>(mapW*mapH) ? harvesterDanger.data() : nullptr;
    std::vector<int> scores;
    std::vector<Coord> candidates;
    scores.reserve(spice.tiles.size());
    candidates.reserve(spice.tiles.size());
    for (size_t i = 0; i < spice.tiles.size(); ++i) {
        const Coord candidate = spice.tiles[i];
        const size_t cell = static_cast<size_t>(candidate.y)*mapW+candidate.x;
        if (share && (share->owner[cell]!=1 && share->owner[cell]!=2)) continue;
        if ((dangerCells && dangerCells[cell]>0) || (!remembered.empty() && remembered[cell])
            || ((honest || !spice.plain[i]) && !fieldPassable(candidate))) continue;
        if (!homeField(candidate)) { ++rejectedHomeFields; continue; }
        ++safeFields;
        scores.push_back(share ? share->ownDistance[cell]*3 + (share->owner[cell]==2 ? 18 : 0)
                + crowdPenalty(candidate) : distance(origin,candidate)*3 + crowdPenalty(candidate));
        candidates.push_back(candidate);
    }
    const int pick = TacticalSafetyPolicy::lowestSafeCandidate(scores,
        [&](int k) { return spiceRouteSafe(candidates[k]); }, rejectedRoutes);
    if (pick >= 0) { bestScore = scores[pick]; best = candidates[pick]; }
    const bool foundSpice = best.isValid();
    // A partial load can continue harvesting elsewhere. Only unload a full load,
    // finish a real return trip, or salvage cargo when no safe field exists.
    if (TacticalSafetyPolicy::needsRefineryRefuge(harvester->isReturning(),
            harvester->getAmountOfSpice()>=harvesterGetSpiceCapacity(harvester),
            harvester->getAmountOfSpice()>0,foundSpice)) {
        const StructureBase* refuge = nullptr;
        int bestRefineryScore = std::numeric_limits<int>::max();
        for (const auto* structure : getStructureList()) {
            if (structure->getOwner() != getHouse() || structure->getHealth() <= 0
                || !structure->acceptsHarvesterDropoff()) continue;
            const Coord entry = structure->getClosestPoint(origin);
            if (danger(entry) > 0 || !routeSafe(entry)) continue;
            const int score = distance(origin,entry) + structure->getHarvesterDropoffBookings()*3;
            if (score < bestRefineryScore) { refuge=structure; bestRefineryScore=score; }
        }
        if (harvester->isReturning()) {
            const auto* target=dynamic_cast<const StructureBase*>(harvester->getTarget());
            if (target && target->getOwner()==getHouse() && target->getHealth()>0
                && target->acceptsHarvesterDropoff() && danger(target->getClosestPoint(origin))==0
                && routeSafe(target->getClosestPoint(origin))) refuge=target;
        }
        if (refuge) {
            state.controlled = true;
            state.plannedDestination = refuge->getLocation();
            // Replace the remembered job before unloading, so deploy/carryall
            // return resumes at the alternate field rather than the old one.
            const Coord job=harvester->getGuardPoint();
            const bool replaceJob=job.isInvalid() || !homeField(job) || danger(job)>0 || memoryPenalty(job)>0 || !spiceRouteSafe(job);
            if (replaceJob) {
                doSetAttackMode(harvester,foundSpice ? HARVEST : STOP);
                if (foundSpice) {
                    doMove2Pos(harvester,best.x,best.y,false);
                    if (cityFieldChoice) traceFieldChoice(job,best,"unsafe_return_job");
                }
            }
            if (harvester->getTarget() != refuge) {
                doMove2Object(harvester,refuge);
                traceDecision("harvester_safety",AITelemetry::Record().set("object",harvester->getObjectID())
                    .set("action","retreat_refinery").set("refinery",refuge->getObjectID())
                    .set("x",origin.x).set("y",origin.y).set("cargo",harvester->getAmountOfSpice().lround()));
            }
            return true;
        }
    }
    // An incomplete survey cannot prove exhaustion. Keep native harvest jobs
    // searching, and release only this controller's matching prior safety STOP.
    if (honest && spice.tiles.empty() && !spice.surveyComplete && !threatened
        && !harvester->isReturning() && (harvester->getAttackMode()==HARVEST || safetyHold)
        && danger(destination)==0 && danger(harvester->getGuardPoint())==0
        && memoryPenalty(origin)==0 && memoryPenalty(destination)==0 && memoryPenalty(harvester->getGuardPoint())==0
        && (destination.isInvalid() || routeSafe(destination))) {
        if (safetyHold) doSetAttackMode(harvester, HARVEST);
        state.controlled = false;
        state.plannedDestination = Coord::Invalid();
        state.retreatUntil = 0;
        return false;
    }

    const char* fieldChoiceReason = threatened ? (honest ? "known_threat" : "true_threat") : "unsafe_field";
    if (cityFieldChoice && !threatened && !harvester->isReturning() && foundSpice) {
        const bool currentSafe = ownField(destination) && danger(destination)==0
            && memoryPenalty(destination)==0 && spiceRouteSafe(destination);
        bool shorter = false;
        if (currentSafe) {
            const size_t cell = static_cast<size_t>(destination.y)*mapW+destination.x;
            const int currentScore = ownDistance(destination)*3 + (share->owner[cell]==2 ? 18 : 0)
                + crowdPenalty(destination);
            shorter = ownDistance(destination)-ownDistance(best)>=6 && bestScore<currentScore;
        }
        // Depletion/contestation and a new unloading trip may choose freely.
        // Otherwise crowding alone cannot keep reordering a working harvester:
        // a cadence recheck needs at least six tiles of drop-off improvement.
        if ((currentSafe && !newCityTrip && !shorter && harvester->getAttackMode()!=STOP)
            || (best==destination && harvester->getAttackMode()==HARVEST)) {
            state.plannedDestination = destination;
            state.controlled = false;
            state.retreatUntil = 0;
            return false;
        }
        auto unavailableField = [&]() {
            if (honest) {
                const auto amount = knownSpiceAmount(destination);
                return !amount ? "unknown_field" : *amount > 0 ? "contested_field" : "depleted_field";
            }
            return getMap().tileExists(destination) && getMap().getTile(destination)->hasSpice()
                ? "contested_field" : "depleted_field";
        };
        fieldChoiceReason = newCityTrip ? "new_trip" : !ownField(destination)
            ? unavailableField() : shorter ? "shorter_trip" : "unsafe_field";
    }

    // If no safe spice corridor exists, disperse to the nearest safe open tile.
    // There is deliberately no base-centre attraction.
    if (!foundSpice) {
        for (int y = std::max(0,origin.y-20); y <= std::min(mapH-1,origin.y+20); ++y)
            for (int x = std::max(0,origin.x-20); x <= std::min(mapW-1,origin.x+20); ++x) {
                const Coord candidate(x,y);
                if (danger(candidate)>0 || !fieldPassable(candidate)) continue;
                const int score = distance(origin,candidate)*3 + crowdPenalty(candidate);
                if (score < bestScore && routeSafe(candidate)) { bestScore=score; best=candidate; }
            }
    }
    state.plannedDestination = best; // reserve immediately, before queued movement commands execute
    if (best.isValid()) {
        const auto mode = foundSpice ? HARVEST : STOP;
        if (best != destination || harvester->getAttackMode() != mode) {
            doSetAttackMode(harvester, mode);
            doMove2Pos(harvester,best.x,best.y,!foundSpice);
            if (cityFieldChoice && foundSpice) traceFieldChoice(destination,best,fieldChoiceReason);
        }
    } else doSetAttackMode(harvester, STOP);
    state.retreatUntil = 0;
    // Retrying the same evacuation route is execution noise. Preserve every
    // distinct safe-field decision, which is what later tuning can use.
    const uint64_t safetySignature = (uint64_t(foundSpice) << 32)
        | (uint64_t(best.x & 0xffff) << 16) | uint64_t(best.y & 0xffff);
    if (lastHarvesterSafetyTrace[harvester->getObjectID()] != safetySignature) {
        traceDecision("harvester_safety", AITelemetry::Record().set("object",harvester->getObjectID())
            .set("action",foundSpice ? "redirect_spice" : best.isValid() ? "disperse" : "no_safe_route")
            .set("x",origin.x).set("y",origin.y).set("destination_x",best.x).set("destination_y",best.y)
            .set("danger",danger(origin)).set("old_destination_danger",danger(destination))
            .set("safe_fields",safeFields).set("rejected_routes",rejectedRoutes)
            .set("home_fields_level",homeFieldsLevel).set("home_fields_rejected",rejectedHomeFields)
            .set("home_x",home.x).set("home_y",home.y)
            .set("memory_penalty",best.isValid()?memoryPenalty(best):0)
            .set("crowding_penalty",best.isValid()?crowdPenalty(best):0)
            .set("cargo",harvester->getAmountOfSpice().lround()));
        lastHarvesterSafetyTrace[harvester->getObjectID()] = safetySignature;
    }
    return true;
}

void QuantBot::updateHarvesterStrikeTelemetry(bool final) {
    AITelemetry::PerformanceScope perfScope("ai.updateHarvesterStrikeTelemetry", getGameCycleCount(), getHouse()->getHouseID());
    if (!AITelemetry::log().enabled()) { harvesterStrikeTraces.clear(); return; }
    const Uint32 now=getGameCycleCount();
    const bool honest = honestEnemyKnowledgeActive();
    const auto* knowledge = honest ? &knownEnemyKnowledge() : nullptr;
    for (auto it=harvesterStrikeTraces.begin(); it!=harvesterStrikeTraces.end();) {
        auto& raid=*it;
        const auto* target=currentGame->getObjectManager().getObject(raid.target);
        const QuantBotKnowledge::Contact* known = nullptr;
        if (knowledge) {
            const auto found = knowledge->contacts.find(raid.target);
            if (found != knowledge->contacts.end()) known = &found->second;
        }
        const bool visible = target && (honest ? currentlyObserves(target, getHouse()->getTeamID())
                                              : target->isVisible(getHouse()->getTeamID()));
        if (visible) raid.lastVisible=now;
        // A strike may outlive the initial forced attack command. Only abandon
        // a visible harvester when it moves under meaningful protection; a
        // harmless command expiry must reissue the same target instead.
        int64_t targetDefence = 0;
        bool protectedByTurret = false;
        if (honest && known) {
            const auto* owner = currentGame->getHouse(known->owner);
            for (const auto& [id, defender] : knowledge->contacts) {
                if (!defender.armed || !QuantBotKnowledge::retained(defender, now)
                    || currentGame->getHouse(defender.owner)->getTeamID() != owner->getTeamID()) continue;
                const Coord closest(std::clamp(known->location.x, defender.location.x, defender.location.x + defender.size.x - 1),
                                    std::clamp(known->location.y, defender.location.y, defender.location.y + defender.size.y - 1));
                if (blockDistance(known->location, closest)
                    > (defender.structure ? defender.range + 3 : std::max(6, defender.range + 2))) continue;
                if (defender.structure) { protectedByTurret = true; break; }
                targetDefence += defender.value;
            }
        } else if (!honest && visible && target && target->isActive()) {
            for (const auto* building : getStructureList()) {
                if (building->getOwner()->getTeamID() != target->getOwner()->getTeamID()
                    || !building->isVisible(getHouse()->getTeamID()) || !building->canAttack()) continue;
                if (blockDistance(target->getLocation(), building->getLocation())
                    <= building->getWeaponRange() + 3) {
                    protectedByTurret = true;
                    break;
                }
            }
            if (!protectedByTurret) for (const auto* guard : getUnitList()) {
                if (!guard->isActive() || !guard->canAttack() || !guard->isVisible(getHouse()->getTeamID())
                    || guard->getOwner()->getTeamID() != target->getOwner()->getTeamID()) continue;
                if (blockDistance(target->getLocation(), guard->getLocation())
                    <= std::max(6, guard->getWeaponRange() + 2))
                    targetDefence += currentGame->objectData.data[guard->getItemID()][guard->getProductionHouseID()].price;
            }
        }
        const bool targetDefended = protectedByTurret || targetDefence > 2000;
        int alive=0, lost=0, captured=0, lostValue=0;
        bool engaged=false, stillAssigned=false;
        int64_t damage=0, bonus=0;
        AITelemetry::Record members;
        for (const auto& member : raid.members) {
            const auto* unit=dynamic_cast<const UnitBase*>(currentGame->getObjectManager().getObject(member.id));
            // A former member hidden after capture is unavailable to us, not a
            // live enemy whose later HP/death may change the strike's outcome.
            const bool memberKnown = !honest || (unit && ((unit->getOwner()
                && unit->getOwner()->getTeamID() == getHouse()->getTeamID())
                || currentlyObserves(unit, getHouse()->getTeamID())));
            const bool dead=!unit || !memberKnown || unit->getHealth()<=0;
            const bool changedOwner=unit && !dead && unit->getOwner()!=getHouse();
            if (dead) { ++lost; lostValue+=member.price; }
            else if (changedOwner) ++captured;
            else {
                ++alive;
                if (honest) {
                    const auto* mission = currentGame->getQuantBotMissionAuthority().find(unit->getObjectID());
                    const bool assigned = mission && mission->target == raid.target;
                    stillAssigned |= assigned;
                    engaged |= assigned && visible && unit->isActive()
                        && blockDistance(unit->getLocation(), target->getLocation()) <= unit->getWeaponRange();
                } else {
                    const auto* currentTarget=unit->getTarget();
                    stillAssigned |= currentTarget && currentTarget->getObjectID()==raid.target;
                    engaged |= currentTarget && unit->isActive()
                        && blockDistance(unit->getLocation(),currentTarget->getLocation())<=unit->getWeaponRange();
                }
            }
            damage+=member.reward.damageMilli; bonus+=member.reward.killBonusMilli;
            members.set(std::to_string(member.id),AITelemetry::Record().set("item",member.item)
                .set("lost",dead).set("captured",changedOwner).set("damage_value_milli",member.reward.damageMilli)
                .set("kill_bonus_milli",member.reward.killBonusMilli).set("reward_milli",member.reward.total()));
        }
        int retargeted = 0;
        // Observation only: squad orders must not depend on telemetry being enabled.
        (engaged ? raid.engagementCycles : raid.transitCycles) += now-raid.sampled;
        raid.sampled=now;
        const char* outcome=nullptr;
        if (raid.targetKilledByStrike) outcome="target_killed_by_strike";
        else if (!honest && (!target || target->getHealth()<=0)) outcome="target_removed";
        else if (target && (!honest || visible)
            && target->getOwner()->getTeamID()==getHouse()->getTeamID()) outcome="target_captured";
        else if (alive==0) outcome="force_lost_or_captured";
        else if (!visible && now-raid.lastVisible>=MILLI2CYCLES(15000)) outcome="target_lost_contact";
        else if (visible && !target->isActive()) outcome="target_transport_or_inactive";
        else if (targetDefended) outcome=honest ? "known_defended_area" : "target_entered_defended_area";
        else if (!stillAssigned && now-raid.start>=MILLI2CYCLES(5000))
            outcome=honest ? "attackers_unavailable" : "attackers_unavailable_target_survived";
        else if (now-raid.start>=MILLI2CYCLES(120000)) outcome=honest ? "timeout" : "timeout_target_survived";
        if (!outcome && final) outcome="game_ended_while_active";
        if (outcome || now-raid.logged>=MILLI2CYCLES(5000)) {
            traceDecision(outcome ? "harvester_strike_outcome" : "harvester_strike_progress",AITelemetry::Record()
                .set("raid_id",raid.id).set("target",raid.target).set("outcome",outcome ? outcome : "active")
                .set("target_visible",visible).set(honest ? "target_known" : "target_present",honest ? known != nullptr : target != nullptr)
                .set("elapsed_cycles",now-raid.start).set("transit_cycles",raid.transitCycles)
                .set("engagement_cycles",raid.engagementCycles).set("survivors",alive).set("losses",lost)
                .set("captured",captured).set("lost_value",lostValue).set("damage_value_milli",damage)
                .set("kill_bonus_milli",bonus).set("reward_milli",damage+bonus).set("members",members)
                .set("target_defence",targetDefence).set("target_turret_covered",protectedByTurret)
                .set("retargeted_members",retargeted));
            raid.logged=now;
        }
        if (outcome) it=harvesterStrikeTraces.erase(it); else ++it;
    }
}
