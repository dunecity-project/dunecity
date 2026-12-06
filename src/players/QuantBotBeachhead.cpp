/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 */

// InfantryBeachhead (default off). Stefan, 2026-11-29: "you can use infantry to capture enemy buildings
// on different rock formations and use them as a beachhead to grow a base of rocket turrets and other
// buildings to capture the terrain".
//
// A rock formation is a 4-connected area of rock and slab, mountains excluded (onOwnRockFormation).
// The unit pass sends a capture crew (the nearest free Trooper or Soldier, and the next one as its
// escort) to a lightly defended enemy zone on a formation where the house has no building: no
// visible enemy turret within kTurretGuardRadius, at most kMaxGuards visible enemy fighters within
// kGuardRadius (ZoneCaptureRaid's radii). A crew member is fit to go (at least kCrewHealthPercent
// healthy) and its straight way to the zone stays out of every observed enemy attacker's reach
// (tacticalDanger) until the zone's guard radius. One mission at a time. Once on its way the crew
// belongs to the Zone Garrisons pass, which ends an order that stalls or meets a garrison.
//
// A formation without our Construction Yard where we hold a captured zone (from any tactic) is a
// beachhead, and stays one while we hold a building there. The build pass picks one beachhead order
// per scan: Rocket Turrets first (kFirstTurrets, then one for every kZonesPerTurret zones), then the
// zones the city demands, each at a legal site on that formation; the yard places it through the
// ordinary yard path. Custom city games only, never a campaign.
//
// Nothing here is saved. The labels are the terrain's; the mission, the retry times, the beachheads
// already made and the order log are runtime memory that every peer rebuilds the same way after a load.
// INFANTRY_BEACHHEAD lines record every mission and order, and why an abandoned mission ended (target
// defended, taken by another house, crew killed or deviated, no progress, released, zone gone, timeout)
// with each crew member's fate; INFANTRY_BEACHHEAD_STATE, every minute for every custom-city QuantBot
// house (switch on or off), the rock it holds, where the mission scans stopped and the build-out sites
// the Rocket Turret range rule refused.

#include "QuantBotInternal.h"
#include <players/QuantBotBuildPass.h>
#include <players/FrontBatteryPolicy.h>
#include <players/QuantBotAirDefencePolicy.h>
#include <dunecity/CityEffects.h>
#include <dunecity/CitySimulation.h>
#include <structures/ZoneStructure.h>
#include <units/InfantryBase.h>

#include <algorithm>
#include <climits>
#include <cstring>
#include <limits>
#include <map>
#include <vector>

using QuantBotInternal::capturedZone;
using QuantBotInternal::cityRoadImpact;
using QuantBotInternal::wouldLandlockNeighbouringZone;

namespace {

/// A target formation has at least this many tiles: room for the turrets and zones that follow.
constexpr int kMinFormationTiles = 16;
/// The crew walks at most this far (tiles); a Trooper covers it in well under a minute.
constexpr int kReach = 96;
/// Lightly defended (ZoneCaptureRaid's radii): no visible enemy turret within kTurretGuardRadius of
/// the zone and at most kMaxGuards visible enemy fighters within kGuardRadius.
constexpr int kTurretGuardRadius = 9;
constexpr int kGuardRadius = 6;
constexpr int kMaxGuards = 1;
/// The nearest kGuardChecks candidates are examined for guards, nearest first.
constexpr int kGuardChecks = 24;
/// A crew member starts at least this healthy (percent) and outside every observed enemy attacker's
/// reach (tacticalDanger), and walks a straight way that stays outside it until the zone's guard radius.
/// bh225 air-1v3 (b6d09edca): the whole crew died on the way in 110 of 167 missions; in the logged
/// rerun soldiers were picked mid-fight at half health with 6 to 16 enemy fighters within six tiles.
constexpr int kCrewHealthPercent = 75;
/// The nearest kWayChecks soldiers able to take a candidate are examined for a clear way, nearest first.
constexpr int kWayChecks = 6;
/// A new target is looked for every kScanMs; the next mission waits kMissionGapMs after one ends.
constexpr Uint32 kScanMs = 4000;
constexpr Uint32 kMissionGapMs = 30000;
/// A mission that has not captured in kMissionTimeoutMs is abandoned; its zone waits kRetryMs.
constexpr Uint32 kMissionTimeoutMs = 240000;
constexpr Uint32 kRetryMs = 300000;
/// Terrain labels are recomputed this often (slabs and craters can join or split formations).
constexpr Uint32 kRelabelMs = 120000;
/// The build-out: kFirstTurrets Rocket Turrets, then one more for every kZonesPerTurret zones up
/// to kMaxTurrets, and at most kMaxZones zones on one beachhead.
constexpr int kFirstTurrets = 2;
constexpr int kZonesPerTurret = 3;
constexpr int kMaxTurrets = 8;
constexpr int kMaxZones = 16;
/// Sites are searched this far around our buildings on the formation (build range 2, +2 with
/// the base-expansion radar).
constexpr int kSiteMargin = 4;
/// An order whose building does not stand at its site after this long is missed (log only).
constexpr Uint32 kPlaceTimeoutMs = 180000;
constexpr size_t kTrackedOrders = 64;
constexpr Uint32 kStatePeriodMs = 60000;

bool buildableRock(const Tile* tile) { return tile->isRock() && !tile->isMountain(); }

bool captureSoldier(const UnitBase* unit) {
    return unit->getItemID() == Unit_Soldier || unit->getItemID() == Unit_Trooper;
}

int tenths(FixPoint distance) { return (distance * 10).lround(); }

/// A soldier enters from a tile beside the zone (diagonals too); QuantBotGarrison.cpp's hasOpenSide.
bool hasOpenSide(const Map& map, Coord at, Coord size, const QuantBot* occupancy) {
    for (int y = at.y - 1; y <= at.y + size.y; ++y)
        for (int x = at.x - 1; x <= at.x + size.x; ++x) {
            if (x >= at.x && x < at.x + size.x && y >= at.y && y < at.y + size.y) continue;
            if (!map.tileExists(x, y)) continue;
            const Tile* tile = map.getTile(x, y);
            if (occupancy) {
                // Known buildings and own/freshly seen vehicles block; hidden infantry stays uncertain.
                if (!occupancy->planningHasStructure(tile) && !occupancy->planningNonInfantryGroundObject(tile)) return true;
                continue;
            }
            if (!tile->hasANonInfantryGroundObject() && tile->infantryNotFull()) return true;
        }
    return false;
}

bool hasOpenSide(const Map& map, const ZoneStructure* zone) {
    return hasOpenSide(map, zone->getLocation(), zone->getStructureSize(), nullptr);
}

/// Chebyshev tile gap between a point and a footprint (0 inside it).
int gapTo(Coord at, Coord origin, Coord size) {
    const int dx = at.x < origin.x ? origin.x - at.x : std::max(0, at.x - (origin.x + size.x - 1));
    const int dy = at.y < origin.y ? origin.y - at.y : std::max(0, at.y - (origin.y + size.y - 1));
    return std::max(dx, dy);
}

/// Chebyshev tile gap between two footprints.
int footprintGap(Coord a, Coord aSize, Coord b, Coord bSize) {
    const auto gap = [](int from, int size, int otherFrom, int otherSize) {
        return otherFrom >= from + size ? otherFrom - (from + size - 1)
            : from >= otherFrom + otherSize ? from - (otherFrom + otherSize - 1) : 0;
    };
    return std::max(gap(a.x, aSize.x, b.x, bSize.x), gap(a.y, aSize.y, b.y, bSize.y));
}

/// Every tile of the straight line from @a from to @a to (Bresenham), @a from first, passes @a ok.
template<class Ok> bool everyLineTile(Coord from, Coord to, Ok&& ok) {
    int x = from.x, y = from.y;
    const int dx = std::abs(to.x - x), dy = -std::abs(to.y - y);
    const int sx = x < to.x ? 1 : -1, sy = y < to.y ? 1 : -1;
    int error = dx + dy;
    while (true) {
        if (!ok(Coord(x, y))) return false;
        if (x == to.x && y == to.y) return true;
        const int twice = 2 * error;
        if (twice >= dy) { error += dy; x += sx; }
        if (twice <= dx) { error += dx; y += sy; }
    }
}

} // namespace

bool QuantBot::beachheadCityGame() const {
    return currentGame != nullptr && currentGame->isCitySimEnabled() && gameMode == GameMode::Custom
        && !campaignPolicyApplies() && !currentGame->getGameInitSettings().isDuneCityCampaign();
}

bool QuantBot::infantryBeachheadEnabled() const {
    return botConfig().force.infantryBeachhead && !switchedOff() && beachheadCityGame();
}

void QuantBot::refreshBeachheadFormations(Uint32 now) {
    const Map& map = getMap();
    const int w = map.getSizeX(), h = map.getSizeY();
    const size_t tiles = size_t(std::max(0, w)) * size_t(std::max(0, h));
    if (beachheadLabels_.size() == tiles && beachheadLabelsCycle_ != std::numeric_limits<Uint32>::max()
        && now >= beachheadLabelsCycle_ && now - beachheadLabelsCycle_ < Uint32(MILLI2CYCLES(kRelabelMs))) return;
    beachheadLabelsCycle_ = now;
    beachheadLabels_.assign(tiles, 0);
    beachheadFormationTiles_.assign(1, 0);
    beachheadFormationKey_.assign(1, -1);
    std::vector<int> open;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const int start = y * w + x;
        if (beachheadLabels_[start] != 0 || !buildableRock(map.getTile(x, y))) continue;
        const Uint32 label = Uint32(beachheadFormationTiles_.size());
        beachheadFormationTiles_.push_back(0);
        beachheadFormationKey_.push_back(start);
        beachheadLabels_[start] = label;
        open.assign(1, start);
        while (!open.empty()) {
            const int index = open.back();
            open.pop_back();
            ++beachheadFormationTiles_[label];
            const int tx = index % w, ty = index / w;
            const int next[4][2] = {{tx - 1, ty}, {tx + 1, ty}, {tx, ty - 1}, {tx, ty + 1}};
            for (const auto& n : next) {
                if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
                const int other = n[1] * w + n[0];
                if (beachheadLabels_[other] != 0 || !buildableRock(map.getTile(n[0], n[1]))) continue;
                beachheadLabels_[other] = label;
                open.push_back(other);
            }
        }
    }
}

int QuantBot::beachheadFormationAt(int x, int y) const {
    const int w = getMap().getSizeX();
    if (!getMap().tileExists(x, y) || beachheadLabels_.size() != size_t(w) * size_t(getMap().getSizeY())) return 0;
    return int(beachheadLabels_[size_t(y) * size_t(w) + size_t(x)]);
}

int QuantBot::beachheadFormationOf(Coord origin, Coord size) const {
    // The first rock tile of the footprint names it: a zone that spills onto sand sits on its rock.
    for (int y = origin.y; y < origin.y + size.y; ++y)
        for (int x = origin.x; x < origin.x + size.x; ++x)
            if (const int label = beachheadFormationAt(x, y); label > 0) return label;
    return 0;
}

std::map<int, QuantBot::BeachheadHold> QuantBot::surveyBeachheadFormations() const {
    std::map<int, BeachheadHold> held;
    const Map& map = getMap();
    for (const StructureBase* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getHealth() <= 0) continue;
        const Coord at = structure->getLocation(), size = structure->getStructureSize();
        const int label = beachheadFormationOf(at, size);
        if (label <= 0) continue;
        BeachheadHold& hold = held[label];
        ++hold.structures;
        const Uint32 item = structure->getItemID();
        if (item == Structure_ConstructionYard) ++hold.yards;
        else if (item == Structure_RocketTurret) ++hold.turrets;
        else if (dynamic_cast<const ZoneStructure*>(structure) != nullptr) {
            ++hold.zones;
            if (capturedZone(structure)) ++hold.captured;
            hold.zoneRects.emplace_back(at, size);
        }
        for (int y = at.y; y < at.y + size.y; ++y)
            for (int x = at.x; x < at.x + size.x; ++x)
                if (map.tileExists(x, y) && buildableRock(map.getTile(x, y))) ++hold.rockTiles;
        if (hold.low.isInvalid()) { hold.low = at; hold.high = at + size - Coord(1, 1); }
        hold.low = Coord(std::min(hold.low.x, at.x), std::min(hold.low.y, at.y));
        hold.high = Coord(std::max(hold.high.x, at.x + size.x - 1), std::max(hold.high.y, at.y + size.y - 1));
    }
    // Orders our yards already hold a site for, or plan, count towards the build-out.
    for (const auto& entry : plannedStructures()) {
        const Uint32 item = entry.second.item;
        if (item != Structure_RocketTurret && !DuneCity::isCityZoneStructure(item)) continue;
        const auto it = held.find(beachheadFormationOf(entry.second.location, getStructureSize(item)));
        if (it == held.end()) continue;
        if (item == Structure_RocketTurret) ++it->second.pendingTurrets;
        else ++it->second.pendingZones;
    }
    return held;
}

bool QuantBot::isBeachhead(int formation, const BeachheadHold& hold) const {
    if (formation <= 0 || hold.yards > 0 || hold.structures <= 0) return false;
    return hold.captured > 0 || beachheadKnown_.count(beachheadFormationKey_[size_t(formation)]) > 0;
}

void QuantBot::noteBeachheadCrewEnded(Uint32 unit, const char* why) {
    if (!beachheadMission_.active || unit == NONE_ID) return;
    for (size_t i = 0; i < beachheadMission_.crew.size(); ++i) {
        BeachheadCrewWatch& watch = beachheadMission_.watch[i];
        if (beachheadMission_.crew[i] != unit || watch.fate != nullptr) continue;
        watch.fate = why;
        watch.left = getGameCycleCount();
    }
}

void QuantBot::updateInfantryBeachhead() {
    if (!infantryBeachheadEnabled() || builderOnly() || !ZoneStructure::garrisonsEnabled()) return;
    AITelemetry::PerformanceScope perfScope("ai.infantryBeachhead", getGameCycleCount(), getHouse()->getHouseID());
    const House* house = getHouse();
    const int houseID = house->getHouseID();
    const int team = house->getTeamID();
    const Uint32 now = getGameCycleCount();
    if (honestEnemyKnowledgeActive()) {
        // FogHonestSightings: targets, guards and turrets come from the team ledger. A zone is taken
        // by a native capture order only once freshly seen; a remembered one is walked to (its known
        // origin tile) until sight confirms or disproves it. Unseen garrisons are uncertain, not read.
        const auto& contacts = knownEnemyKnowledge().contacts;
        auto& authority = currentGame->getQuantBotMissionAuthority();
        using Contact = QuantBotKnowledge::Contact;
        const auto observedZone = [&](Uint32 id) -> const ZoneStructure* {
            const auto* live = getObject(id);
            return live && currentlyObserves(live, team) ? dynamic_cast<const ZoneStructure*>(live) : nullptr;
        };
        const auto nearest = [](const Contact& c, Coord from) {
            return Coord(std::clamp(from.x, c.location.x, c.location.x + c.size.x - 1),
                         std::clamp(from.y, c.location.y, c.location.y + c.size.y - 1));
        };
        const auto send = [&](const UnitBase* unit, const Contact& c) {
            if (const auto* zone = observedZone(c.id)) doCaptureStructure(static_cast<const InfantryBase*>(unit), zone);
            else doMove2Pos(unit, c.location.x, c.location.y, true);
        };
        const auto onWay = [&](const UnitBase* unit, const Contact& c) {
            const auto* order = authority.find(unit->getObjectID());
            return order && defenceOrdersAllowed(unit) && (unit->getAttackMode() == CAPTURE
                ? order->target == c.id : order->target == NONE_ID && order->goal == c.location);
        };
        if (beachheadMission_.active) {
            BeachheadMission& mission = beachheadMission_;
            const ZoneStructure* taken = nullptr;
            for (const StructureBase* structure : getStructureList())
                if (structure->getObjectID() == mission.zone && structure->getOwner() == house)
                    taken = dynamic_cast<const ZoneStructure*>(structure);
            const auto found = contacts.find(mission.zone);
            const Contact* c = found != contacts.end() && QuantBotKnowledge::hostile(found->second, *currentGame, team)
                ? &found->second : nullptr;
            const ZoneStructure* seen = c ? observedZone(c->id) : nullptr;
            const char* end = nullptr;
            size_t lead = 0;
            if (!taken && !c) {
                // Forgotten only by sight (destroyed or footprint disproved) or by own/allied ownership.
                const auto* live = getObject(mission.zone);
                end = live && live->getOwner() && live->getOwner()->getTeamID() == team ? "allied" : "zone_gone";
            } else if (!taken) {
                bool underway = false;
                for (size_t i = 0; i < mission.crew.size(); ++i) {
                    BeachheadCrewWatch& watch = mission.watch[i];
                    if (mission.crew[i] == NONE_ID) continue;
                    if (watch.fate == nullptr) {
                        const auto* unit = dynamic_cast<const UnitBase*>(getObject(mission.crew[i]));
                        if (unit == nullptr || unit->getHealth() <= 0) watch.fate = "killed";
                        else if (unit->getOwner() != house) watch.fate = "deviated";
                        else if (!onWay(unit, *c))
                            watch.fate = seen && seen->heldAgainst(unit) ? "held_by_other"
                                : watch.left10 >= 0 && watch.left10 <= 10 ? "refused_at_zone" : "released";
                        else {
                            underway = true;
                            if (unit->isActive() && unit->getLocation().isValid()) {
                                watch.last = unit->getLocation();
                                watch.left10 = tenths(blockDistance(watch.last, nearest(*c, watch.last)));
                                watch.health = (unit->getHealth() * 100 / unit->getMaxHealth()).lround();
                                watch.nearEnemies = 0;
                                for (const auto& [id, other] : contacts)
                                    watch.nearEnemies += !other.structure && other.armed && !isSandwormUnit(other.item)
                                        && QuantBotKnowledge::recent(other, now) && QuantBotKnowledge::hostile(other, *currentGame, team)
                                        && gapTo(other.location, watch.last, Coord(1, 1)) <= kGuardRadius;
                                // A remembered walk becomes the native capture once the zone is seen again.
                                if (seen && unit->getAttackMode() != CAPTURE) send(unit, *c);
                            }
                            continue;
                        }
                        watch.left = now;
                    }
                    if (mission.watch[lead].fate == nullptr || mission.crew[lead] == NONE_ID
                        || watch.left >= mission.watch[lead].left) lead = i;
                }
                if (!underway) {
                    const auto fated = [&](const char* fate) {
                        for (size_t i = 0; i < mission.crew.size(); ++i)
                            if (mission.crew[i] != NONE_ID && std::strcmp(mission.watch[i].fate, fate) == 0) return true;
                        return false;
                    };
                    bool allKilled = true;
                    for (size_t i = 0; i < mission.crew.size(); ++i)
                        if (mission.crew[i] != NONE_ID && std::strcmp(mission.watch[i].fate, "killed") != 0) allKilled = false;
                    // Sandbags show a garrison's house only in fresh sight (ZoneStructure::blitToScreen).
                    const House* holder = seen ? seen->getGarrisonHouse() : nullptr;
                    end = fated("held_by_other") || (holder != nullptr && holder->getTeamID() != team) ? "target_defended"
                        : c->owner != mission.zoneHouse ? "taken_by_other"
                        : allKilled ? "crew_killed"
                        : fated("deviated") ? "crew_deviated"
                        : fated("no_progress") ? "no_progress"
                        : "released";
                } else if (now - mission.cycle >= Uint32(MILLI2CYCLES(kMissionTimeoutMs))) end = "timeout";
            }
            if (taken) {
                ++beachheadCounts_.captured;
                beachheadCapturedKeys_.insert(mission.formationKey);
                SDL_Log("INFANTRY_BEACHHEAD: event=captured house=%d zone=%u formation=%d delay=%u garrison=%d known_goal=1 cycle=%u",
                        houseID, mission.zone, mission.formationKey, now - mission.cycle, taken->getGarrisonSize(), now);
            } else if (end != nullptr) {
                ++beachheadCounts_.abandoned;
                beachheadRetryAfter_[mission.zone] = now + MILLI2CYCLES(kRetryMs);
                const BeachheadCrewWatch& watch = mission.watch[lead];
                const bool sand = watch.last.isValid() && !getMap().getTile(watch.last)->isRock();
                const auto fateName = [&](size_t i) {
                    return mission.crew[i] == NONE_ID ? "none" : mission.watch[i].fate ? mission.watch[i].fate : "underway";
                };
                // zone_now is the last legitimately observed owner, -1 once forgotten.
                SDL_Log("INFANTRY_BEACHHEAD: event=abandoned house=%d zone=%u formation=%d why=%s fate0=%s fate1=%s"
                        " x=%d y=%d left10=%d health=%d near=%d sand=%d zone_now=%d delay=%u known_goal=1 cycle=%u",
                        houseID, mission.zone, mission.formationKey, end, fateName(0), fateName(1),
                        watch.last.x, watch.last.y, watch.left10, watch.health, watch.nearEnemies, int(sand),
                        c ? c->owner : -1, now - mission.cycle, now);
            }
            if (!taken && end == nullptr) return;
            mission = BeachheadMission();
            beachheadNextMission_ = now + MILLI2CYCLES(kMissionGapMs);
            return;
        }
        if (now < beachheadNextMission_) return;
        beachheadNextMission_ = now + MILLI2CYCLES(kScanMs);
        for (auto it = beachheadRetryAfter_.begin(); it != beachheadRetryAfter_.end();)
            it = now >= it->second ? beachheadRetryAfter_.erase(it) : std::next(it);
        BeachheadFunnel& funnel = beachheadFunnel_;
        ++funnel.scans;
        std::vector<const UnitBase*> crew;
        for (const UnitBase* unit : getUnitList()) {
            if (unit->getOwner() != house || !unit->isActive() || unit->getHealth() <= 0) continue;
            if (!captureSoldier(unit) || !unit->canCaptureStructures() || !spareForZoneGarrison(unit)) continue;
            if (unit->getHealth() * 100 < unit->getMaxHealth() * kCrewHealthPercent || dangerAt(unit->getLocation()) > 0)
                ++funnel.crewUnfit;
            else crew.push_back(unit);
        }
        if (crew.empty()) {
            ++funnel.noCrew;
            return;
        }
        refreshBeachheadFormations(now);
        std::vector<char> ours(beachheadFormationTiles_.size(), 0);
        for (const StructureBase* structure : getStructureList()) {
            if (structure->getOwner() != house || structure->getHealth() <= 0) continue;
            const int label = beachheadFormationOf(structure->getLocation(), structure->getStructureSize());
            if (label > 0) ours[size_t(label)] = 1;
        }
        // An observed zone states who may take it; an unseen one is a one-capturer uncertainty proxy.
        const auto mayTake = [&](const ZoneStructure* zone, const UnitBase* unit) {
            return !zone || zone->getGarrisonSize() < zone->getGarrisonCapacity() || zone->mayCaptureWithoutGarrison(unit);
        };
        struct Candidate { const Contact* zone; int label; FixPoint distance; };
        std::vector<Candidate> candidates;
        for (const auto& [id, c] : contacts) {
            if (!c.structure || !isZoneStructure(c.item) || !QuantBotKnowledge::hostile(c, *currentGame, team)) continue;
            ++funnel.zones;
            const int label = beachheadFormationOf(c.location, c.size);
            if (label <= 0) { ++funnel.offRock; continue; }
            if (ours[size_t(label)]) { ++funnel.ownRock; continue; }
            if (beachheadFormationTiles_[size_t(label)] < kMinFormationTiles) { ++funnel.smallRock; continue; }
            const auto* zone = observedZone(id);
            if (zone && (zone->getGarrisonSize() > 0 || zone->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital)) {
                ++funnel.held;
                continue;
            }
            if (beachheadRetryAfter_.count(id) > 0) { ++funnel.retry; continue; }
            FixPoint best = FixPt_MAX;
            for (const UnitBase* unit : crew) {
                const FixPoint distance = blockDistance(unit->getLocation(), nearest(c, unit->getLocation()));
                if (distance < best && mayTake(zone, unit)) best = distance;
            }
            if (best > kReach) { ++funnel.unreachable; continue; }
            if (!hasOpenSide(getMap(), c.location, c.size, this)) { ++funnel.noSide; continue; }
            candidates.push_back({&c, label, best});
        }
        if (candidates.empty()) return;
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return a.distance != b.distance ? a.distance < b.distance : a.zone->id < b.zone->id;
        });
        const int checked = std::min<int>(kGuardChecks, int(candidates.size()));
        for (int i = 0; i < checked; ++i) {
            const Contact& c = *candidates[size_t(i)].zone;
            const auto* zone = observedZone(c.id);
            bool turret = false;
            int nearby = 0;
            for (const auto& [otherID, other] : contacts) {
                if (!QuantBotKnowledge::hostile(other, *currentGame, team)) continue;
                if (other.structure && (other.item == Structure_RocketTurret || other.item == Structure_GunTurret))
                    turret |= footprintGap(c.location, c.size, other.location, other.size) <= kTurretGuardRadius;
                else if (!other.structure && (other.armed || isInfantryUnit(other.item)) && !isSandwormUnit(other.item)
                         && QuantBotKnowledge::recent(other, now))
                    nearby += gapTo(other.location, c.location, c.size) <= kGuardRadius;
            }
            if (turret) { ++funnel.turret; continue; }
            if (nearby > kMaxGuards) { ++funnel.guarded; continue; }
            std::vector<std::pair<FixPoint, const UnitBase*>> able;
            for (const UnitBase* unit : crew) {
                const FixPoint d = blockDistance(unit->getLocation(), nearest(c, unit->getLocation()));
                if (d <= kReach && mayTake(zone, unit)) able.emplace_back(d, unit);
            }
            std::sort(able.begin(), able.end(), [](const auto& a, const auto& b) {
                return a.first != b.first ? a.first < b.first : a.second->getObjectID() < b.second->getObjectID();
            });
            std::array<const UnitBase*, 2> team2{nullptr, nullptr};
            std::array<FixPoint, 2> distance{FixPt_MAX, FixPt_MAX};
            for (size_t a = 0; a < able.size() && a < size_t(kWayChecks) && team2[1] == nullptr; ++a) {
                const Coord from = able[a].second->getLocation();
                if (!everyLineTile(from, nearest(c, from), [&](Coord at) {
                        return gapTo(at, c.location, c.size) <= kGuardRadius || dangerAt(at) == 0;
                    })) continue;
                const size_t member = team2[0] == nullptr ? 0 : 1;
                team2[member] = able[a].second;
                distance[member] = able[a].first;
            }
            if (team2[0] == nullptr) {
                ++funnel.wayUnsafe;
                continue;
            }
            BeachheadMission mission;
            mission.zone = c.id;
            mission.cycle = now;
            mission.formationKey = beachheadFormationKey_[size_t(candidates[size_t(i)].label)];
            mission.zoneHouse = c.owner;
            for (size_t member = 0; member < team2.size(); ++member) {
                const UnitBase* unit = team2[member];
                if (unit == nullptr) continue;
                const Uint32 id = unit->getObjectID();
                send(unit, c);
                const auto* after = dynamic_cast<const UnitBase*>(getObject(id));
                if (after != nullptr && after->isActive() && !onWay(after, c)) continue;
                mission.crew[member] = id;
            }
            if (mission.crew[0] == NONE_ID && mission.crew[1] == NONE_ID) {
                beachheadRetryAfter_[c.id] = now + MILLI2CYCLES(kRetryMs);
                continue;
            }
            ++beachheadCounts_.orders;
            SDL_Log("INFANTRY_BEACHHEAD: event=order house=%d zone=%u zone_house=%d zone_item=%d formation=%d formation_tiles=%d"
                    " unit=%u item=%d escort=%u escort_item=%d distance10=%d guards=%d candidates=%d known_goal=%d cycle=%u",
                    houseID, c.id, c.owner, int(c.item), mission.formationKey,
                    beachheadFormationTiles_[size_t(candidates[size_t(i)].label)],
                    mission.crew[0], team2[0] ? int(team2[0]->getItemID()) : -1,
                    mission.crew[1], team2[1] ? int(team2[1]->getItemID()) : -1,
                    tenths(distance[0]), nearby, int(candidates.size()), int(zone == nullptr), now);
            traceDecision("infantry_beachhead_order", AITelemetry::Record().set("zone", c.id)
                .set("zone_house", c.owner).set("formation", mission.formationKey)
                .set("unit", mission.crew[0]).set("escort", mission.crew[1]).set("guards", nearby));
            mission.active = true;
            beachheadMission_ = mission;
            return;
        }
        return;
    }

    // The mission under way: captured, or abandoned when its zone is gone or taken by an ally, its
    // crew is no longer on the way (dead, or the Zone Garrisons pass ended the order), or it times out.
    // Every member on its way is watched each pass, so the abandoned line says where and why it ended.
    if (beachheadMission_.active) {
        BeachheadMission& mission = beachheadMission_;
        const auto* zone = dynamic_cast<const ZoneStructure*>(getObject(mission.zone));
        const char* end = nullptr;
        bool captured = false;
        size_t lead = 0;   // the member the abandoned line describes: the last to leave the way
        if (zone == nullptr || zone->getHealth() <= 0) end = "zone_gone";
        else if (zone->getOwner() == house) captured = true;
        else if (zone->getOwner()->getTeamID() == team) end = "allied";
        else {
            bool underway = false;
            std::vector<Coord> enemies;
            bool enemiesKnown = false;
            for (size_t i = 0; i < mission.crew.size(); ++i) {
                BeachheadCrewWatch& watch = mission.watch[i];
                if (mission.crew[i] == NONE_ID) continue;
                if (watch.fate == nullptr) {
                    const auto* unit = dynamic_cast<const UnitBase*>(getObject(mission.crew[i]));
                    if (unit == nullptr || unit->getHealth() <= 0) watch.fate = "killed";
                    else if (unit->getOwner() != house) watch.fate = "deviated";
                    else if (unit->getAttackMode() != CAPTURE || unit->getTarget() != zone)
                        watch.fate = zone->heldAgainst(unit) ? "held_by_other"
                            : watch.left10 >= 0 && watch.left10 <= 10 ? "refused_at_zone" : "released";
                    else {
                        underway = true;
                        if (unit->isActive() && unit->getLocation().isValid()) {
                            if (!enemiesKnown) {
                                enemiesKnown = true;
                                for (const UnitBase* other : getUnitList())
                                    if (other->isActive() && other->getHealth() > 0 && other->getOwner()->getTeamID() != team
                                        && other->getItemID() != Unit_Sandworm && other->isVisible(team) && other->canAttack())
                                        enemies.push_back(other->getLocation());
                            }
                            watch.last = unit->getLocation();
                            watch.left10 = tenths(blockDistance(watch.last, zone->getClosestPoint(watch.last)));
                            watch.health = (unit->getHealth() * 100 / unit->getMaxHealth()).lround();
                            watch.nearEnemies = int(std::count_if(enemies.begin(), enemies.end(), [&](Coord at) {
                                return gapTo(at, watch.last, Coord(1, 1)) <= kGuardRadius;
                            }));
                        }
                        continue;
                    }
                    watch.left = now;
                }
                if (mission.watch[lead].fate == nullptr || mission.crew[lead] == NONE_ID
                    || watch.left >= mission.watch[lead].left) lead = i;
            }
            if (!underway) {
                const auto fated = [&](const char* fate) {
                    for (size_t i = 0; i < mission.crew.size(); ++i)
                        if (mission.crew[i] != NONE_ID && std::strcmp(mission.watch[i].fate, fate) == 0) return true;
                    return false;
                };
                bool allKilled = true;
                for (size_t i = 0; i < mission.crew.size(); ++i)
                    if (mission.crew[i] != NONE_ID && std::strcmp(mission.watch[i].fate, "killed") != 0) allKilled = false;
                // Target defended (an enemy garrison holds it), taken by another house, pair killed,
                // deviated, stalled (Zone Garrisons: no progress) or released to another order.
                const House* holder = zone->getGarrisonHouse();
                end = fated("held_by_other") || (holder != nullptr && holder->getTeamID() != team) ? "target_defended"
                    : zone->getOwner()->getHouseID() != mission.zoneHouse ? "taken_by_other"
                    : allKilled ? "crew_killed"
                    : fated("deviated") ? "crew_deviated"
                    : fated("no_progress") ? "no_progress"
                    : "released";
            } else if (now - mission.cycle >= Uint32(MILLI2CYCLES(kMissionTimeoutMs))) end = "timeout";
        }
        if (captured) {
            ++beachheadCounts_.captured;
            beachheadCapturedKeys_.insert(mission.formationKey);
            SDL_Log("INFANTRY_BEACHHEAD: event=captured house=%d zone=%u formation=%d delay=%u garrison=%d cycle=%u",
                    houseID, mission.zone, mission.formationKey, now - mission.cycle, zone->getGarrisonSize(), now);
        } else if (end != nullptr) {
            ++beachheadCounts_.abandoned;
            beachheadRetryAfter_[mission.zone] = now + MILLI2CYCLES(kRetryMs);
            const BeachheadCrewWatch& watch = mission.watch[lead];
            const bool sand = watch.last.isValid() && !getMap().getTile(watch.last)->isRock();
            const auto fateName = [&](size_t i) {
                return mission.crew[i] == NONE_ID ? "none" : mission.watch[i].fate ? mission.watch[i].fate : "underway";
            };
            SDL_Log("INFANTRY_BEACHHEAD: event=abandoned house=%d zone=%u formation=%d why=%s fate0=%s fate1=%s"
                    " x=%d y=%d left10=%d health=%d near=%d sand=%d zone_now=%d delay=%u cycle=%u",
                    houseID, mission.zone, mission.formationKey, end, fateName(0), fateName(1),
                    watch.last.x, watch.last.y, watch.left10, watch.health, watch.nearEnemies, int(sand),
                    zone != nullptr ? zone->getOwner()->getHouseID() : -1, now - mission.cycle, now);
        }
        if (!captured && end == nullptr) return;
        mission = BeachheadMission();
        beachheadNextMission_ = now + MILLI2CYCLES(kMissionGapMs);
        return;
    }
    if (now < beachheadNextMission_) return;
    beachheadNextMission_ = now + MILLI2CYCLES(kScanMs);
    for (auto it = beachheadRetryAfter_.begin(); it != beachheadRetryAfter_.end();)
        it = now >= it->second ? beachheadRetryAfter_.erase(it) : std::next(it);
    BeachheadFunnel& funnel = beachheadFunnel_;
    ++funnel.scans;

    // Free capture-capable infantry fit to go (healthy, out of every observed enemy attacker's reach),
    // and the visible enemy units that could fight or capture.
    std::vector<const UnitBase*> crew;
    std::vector<Coord> guards;
    for (const UnitBase* unit : getUnitList()) {
        if (!unit->isActive() || unit->getHealth() <= 0) continue;
        if (unit->getOwner() == house) {
            if (!captureSoldier(unit) || !unit->canCaptureStructures() || !spareForZoneGarrison(unit)) continue;
            if (unit->getHealth() * 100 < unit->getMaxHealth() * kCrewHealthPercent || dangerAt(unit->getLocation()) > 0)
                ++funnel.crewUnfit;
            else crew.push_back(unit);
        } else if (unit->getOwner()->getTeamID() != team && unit->getItemID() != Unit_Sandworm
                   && unit->isVisible(team) && (unit->canAttack() || unit->canCaptureStructures())) {
            guards.push_back(unit->getLocation());
        }
    }
    if (crew.empty()) {
        ++funnel.noCrew;
        return;
    }

    refreshBeachheadFormations(now);
    const Map& map = getMap();
    std::vector<char> ours(beachheadFormationTiles_.size(), 0);
    std::vector<std::pair<Coord, Coord>> turrets;
    for (const StructureBase* structure : getStructureList()) {
        if (structure->getHealth() <= 0) continue;
        if (structure->getOwner() == house) {
            const int label = beachheadFormationOf(structure->getLocation(), structure->getStructureSize());
            if (label > 0) ours[size_t(label)] = 1;
        } else if (structure->getOwner()->getTeamID() != team && structure->isVisible(team)
                   && (structure->getItemID() == Structure_RocketTurret || structure->getItemID() == Structure_GunTurret)) {
            turrets.emplace_back(structure->getLocation(), structure->getStructureSize());
        }
    }

    // Candidate zones on formations we hold nothing on, nearest free soldier first. The funnel counts
    // each enemy zone's first refusal.
    struct Candidate { const ZoneStructure* zone; int label; FixPoint distance; };
    std::vector<Candidate> candidates;
    for (const StructureBase* structure : getStructureList()) {
        const auto* zone = dynamic_cast<const ZoneStructure*>(structure);
        if (zone == nullptr || zone->getHealth() <= 0 || zone->getOwner()->getTeamID() == team
            || !zone->isVisible(team)) continue;
        ++funnel.zones;
        const int label = beachheadFormationOf(zone->getLocation(), zone->getStructureSize());
        if (label <= 0) { ++funnel.offRock; continue; }
        if (ours[size_t(label)]) { ++funnel.ownRock; continue; }
        if (beachheadFormationTiles_[size_t(label)] < kMinFormationTiles) { ++funnel.smallRock; continue; }
        if (zone->getGarrisonSize() > 0 || zone->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital) {
            ++funnel.held;
            continue;
        }
        if (beachheadRetryAfter_.count(zone->getObjectID()) > 0) { ++funnel.retry; continue; }
        FixPoint best = FixPt_MAX;
        for (const UnitBase* unit : crew) {
            const FixPoint distance = blockDistance(unit->getLocation(), zone->getClosestPoint(unit->getLocation()));
            if (distance < best && (zone->mayEnterGarrison(unit) || zone->mayCaptureWithoutGarrison(unit))) best = distance;
        }
        if (best > kReach) { ++funnel.unreachable; continue; }
        if (!hasOpenSide(map, zone)) { ++funnel.noSide; continue; }
        candidates.push_back({zone, label, best});
    }
    if (candidates.empty()) return;
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.zone->getObjectID() < b.zone->getObjectID();
    });
    const int checked = std::min<int>(kGuardChecks, int(candidates.size()));
    for (int i = 0; i < checked; ++i) {
        const ZoneStructure* zone = candidates[size_t(i)].zone;
        const Coord origin = zone->getLocation(), size = zone->getStructureSize();
        if (std::any_of(turrets.begin(), turrets.end(), [&](const auto& turret) {
                return footprintGap(origin, size, turret.first, turret.second) <= kTurretGuardRadius;
            })) {
            ++funnel.turret;
            continue;
        }
        const int nearby = int(std::count_if(guards.begin(), guards.end(), [&](Coord at) {
            return gapTo(at, origin, size) <= kGuardRadius;
        }));
        if (nearby > kMaxGuards) {
            ++funnel.guarded;
            continue;
        }

        // The nearest soldier that may take it and whose straight way there stays out of every observed
        // enemy attacker's reach until the zone's guard radius captures; the next such soldier goes with it.
        std::vector<std::pair<FixPoint, const UnitBase*>> able;
        for (const UnitBase* unit : crew) {
            const FixPoint d = blockDistance(unit->getLocation(), zone->getClosestPoint(unit->getLocation()));
            if (d > kReach || !(zone->mayEnterGarrison(unit) || zone->mayCaptureWithoutGarrison(unit))) continue;
            able.emplace_back(d, unit);
        }
        std::sort(able.begin(), able.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->getObjectID() < b.second->getObjectID();
        });
        const auto clearWay = [&](const UnitBase* unit) {
            const Coord from = unit->getLocation();
            return everyLineTile(from, zone->getClosestPoint(from), [&](Coord at) {
                return gapTo(at, origin, size) <= kGuardRadius || dangerAt(at) == 0;
            });
        };
        std::array<const UnitBase*, 2> team2{nullptr, nullptr};
        std::array<FixPoint, 2> distance{FixPt_MAX, FixPt_MAX};
        for (size_t a = 0; a < able.size() && a < size_t(kWayChecks) && team2[1] == nullptr; ++a) {
            if (!clearWay(able[a].second)) continue;
            const size_t member = team2[0] == nullptr ? 0 : 1;
            team2[member] = able[a].second;
            distance[member] = able[a].first;
        }
        if (team2[0] == nullptr) {
            ++funnel.wayUnsafe;
            continue;
        }
        BeachheadMission mission;
        mission.zone = zone->getObjectID();
        mission.cycle = now;
        mission.formationKey = beachheadFormationKey_[size_t(candidates[size_t(i)].label)];
        mission.zoneHouse = zone->getOwner()->getHouseID();
        for (size_t member = 0; member < team2.size(); ++member) {
            const UnitBase* unit = team2[member];
            if (unit == nullptr) continue;
            const Uint32 id = unit->getObjectID();
            doCaptureStructure(static_cast<const InfantryBase*>(unit), zone);
            // Accepted: on its way, or already inside (a soldier beside the zone walks straight in).
            const auto* after = dynamic_cast<const UnitBase*>(getObject(id));
            if (after != nullptr && after->isActive() && after->getAttackMode() != CAPTURE) continue;
            mission.crew[member] = id;
        }
        if (mission.crew[0] == NONE_ID && mission.crew[1] == NONE_ID) {
            beachheadRetryAfter_[zone->getObjectID()] = now + MILLI2CYCLES(kRetryMs);
            continue;
        }
        ++beachheadCounts_.orders;
        SDL_Log("INFANTRY_BEACHHEAD: event=order house=%d zone=%u zone_house=%d zone_item=%d formation=%d formation_tiles=%d"
                " unit=%u item=%d escort=%u escort_item=%d distance10=%d guards=%d candidates=%d cycle=%u",
                houseID, zone->getObjectID(), zone->getOwner()->getHouseID(), int(zone->getItemID()), mission.formationKey,
                beachheadFormationTiles_[size_t(candidates[size_t(i)].label)],
                mission.crew[0], team2[0] ? int(team2[0]->getItemID()) : -1,
                mission.crew[1], team2[1] ? int(team2[1]->getItemID()) : -1,
                tenths(distance[0]), nearby, int(candidates.size()), now);
        traceDecision("infantry_beachhead_order", AITelemetry::Record().set("zone", zone->getObjectID())
            .set("zone_house", zone->getOwner()->getHouseID()).set("formation", mission.formationKey)
            .set("unit", mission.crew[0]).set("escort", mission.crew[1]).set("guards", nearby));
        mission.active = true;
        beachheadMission_ = mission;
        return;
    }
}

void QuantBot::trackBeachheadOrders(Uint32 now) {
    // Logging and counts only: an order is placed when our building of its kind stands at its site.
    if (beachheadOrders_.empty()) return;
    const Map& map = getMap();
    const int houseID = getHouse()->getHouseID();
    for (auto it = beachheadOrders_.begin(); it != beachheadOrders_.end();) {
        const BeachheadOrder& order = *it;
        const ObjectBase* object = map.tileExists(order.site) ? map.getTile(order.site)->getGroundObject() : nullptr;
        const bool turret = order.item == Structure_RocketTurret;
        if (object != nullptr && object->isAStructure() && object->getOwner() == getHouse()
            && Uint32(object->getItemID()) == order.item
            && static_cast<const StructureBase*>(object)->getLocation() == order.site) {
            ++(turret ? beachheadCounts_.turretsPlaced : beachheadCounts_.zonesPlaced);
            SDL_Log("INFANTRY_BEACHHEAD: event=%s house=%d formation=%d item=%d x=%d y=%d object=%u delay=%u cycle=%u",
                    turret ? "turret_placed" : "zone_placed", houseID, order.formationKey, int(order.item),
                    order.site.x, order.site.y, object->getObjectID(), now - order.cycle, now);
            it = beachheadOrders_.erase(it);
        } else if (now < order.cycle || now - order.cycle > Uint32(MILLI2CYCLES(kPlaceTimeoutMs))) {
            ++beachheadCounts_.missed;
            SDL_Log("INFANTRY_BEACHHEAD: event=missed house=%d formation=%d item=%d x=%d y=%d cycle=%u",
                    houseID, order.formationKey, int(order.item), order.site.x, order.site.y, now);
            it = beachheadOrders_.erase(it);
        } else {
            ++it;
        }
    }
}

Coord QuantBot::findBeachheadTurretSite(int formation, const BeachheadHold& hold, bool* rtRefused) {
    const Map& map = getMap();
    const int houseID = getHouse()->getHouseID();
    if (hold.low.isInvalid()) return Coord::Invalid();
    const int x0 = std::max(0, hold.low.x - kSiteMargin), y0 = std::max(0, hold.low.y - kSiteMargin);
    const int x1 = std::min(map.getSizeX() - 1, hold.high.x + kSiteMargin);
    const int y1 = std::min(map.getSizeY() - 1, hold.high.y + kSiteMargin);
    auto ownTurretNear = [&](int x, int y) {
        for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox) {
            if (!map.tileExists(x + ox, y + oy)) continue;
            const ObjectBase* object = map.getTile(x + ox, y + oy)->getGroundObject();
            if (object != nullptr && object->isAStructure() && object->getOwner() == getHouse()
                && object->getItemID() == Structure_RocketTurret) return true;
        }
        const auto planned = plannedStructures();
        return std::any_of(planned.begin(), planned.end(), [&](const auto& entry) {
            return entry.second.item == Structure_RocketTurret
                && std::abs(entry.second.location.x - x) <= 1 && std::abs(entry.second.location.y - y) <= 1;
        });
    };
    const Coord centre((hold.low.x + hold.high.x) / 2, (hold.low.y + hold.high.y) / 2);
    Coord best = Coord::Invalid();
    int bestScore = INT_MIN;
    const auto rocketCover = rocketTurretCover();  // Stefan's Rocket Turret range rule (TacticalSafetyPolicy.h)
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        if (beachheadFormationAt(x, y) != formation || ownTurretNear(x, y)) continue;
        // The legality of every turret search (findAirportGuardSite, the front turrets).
        if (!placeableAmongOwnUnits(x, y, 1, 1, Structure_RocketTurret)) continue;
        if (overlapsReservedStructure(x, y, 1, 1) || !preservesGroundAccess(Structure_RocketTurret, Coord(x, y))) continue;
        if (!cityRoadImpact(map, x, y, 1, 1, Structure_RocketTurret, planningOccupancy()).preservesConnections) continue;
        if (wouldLandlockNeighbouringZone(map, houseID, x, y, 1, 1, nullptr, planningOccupancy())) continue;
        int passable = 0;
        for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox) {
            if ((!ox && !oy) || !map.tileExists(x + ox, y + oy)) continue;
            const Tile* tile = map.getTile(x + ox, y + oy);
            if (!tile->isMountain() && !planningHasStructure(tile)) ++passable;
        }
        if (!FrontBatteryPolicy::keepsCorridor(passable)) continue;
        // Last, so a refusal here is the range rule's alone.
        if (rocketTurretRangeBans(Coord(x, y), Coord(1, 1), Structure_RocketTurret, rocketCover.get())) {
            if (rtRefused != nullptr) *rtRefused = true;
            continue;
        }
        // Beside the zones we hold there, out of the line of fire where there is a choice.
        int gap = std::max(std::abs(x - centre.x), std::abs(y - centre.y));
        for (const auto& rect : hold.zoneRects) gap = std::min(gap, gapTo(Coord(x, y), rect.first, rect.second));
        const int score = -10 * gap - dangerAt(Coord(x, y)) / 100;
        if (score > bestScore) { bestScore = score; best = Coord(x, y); }
    }
    return best;
}

Coord QuantBot::findBeachheadZoneSite(int formation, const BeachheadHold& hold, bool* rtRefused) {
    const Map& map = getMap();
    const int houseID = getHouse()->getHouseID();
    if (hold.low.isInvalid()) return Coord::Invalid();
    // Residential: R and C keep off pollution, so the site suits every zone kind.
    const Uint32 item = Structure_ZoneResidential;
    const Coord size = getStructureSize(item);
    auto* citySim = currentGame->getCitySimulation();
    const auto role = DuneCity::getStructureCityRole(item);
    const bool concrete = getGameInitSettings().getGameOptions().concreteRequired;
    const auto siteDanger = buildingSiteDanger();
    const int x0 = std::max(0, hold.low.x - kSiteMargin - size.x + 1);
    const int y0 = std::max(0, hold.low.y - kSiteMargin - size.y + 1);
    const int x1 = std::min(map.getSizeX() - size.x, hold.high.x + kSiteMargin);
    const int y1 = std::min(map.getSizeY() - size.y, hold.high.y + kSiteMargin);
    const Coord centre((hold.low.x + hold.high.x) / 2, (hold.low.y + hold.high.y) / 2);
    Coord best = Coord::Invalid();
    int bestScore = INT_MIN;
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        // At least half of the lot on this formation.
        int onFormation = 0;
        for (int ty = y; ty < y + size.y; ++ty)
            for (int tx = x; tx < x + size.x; ++tx)
                if (beachheadFormationAt(tx, ty) == formation) ++onFormation;
        if (onFormation * 2 < size.x * size.y) continue;
        // The ordinary zone placement filters (findPlaceLocation), cheapest first.
        if (!placeableAmongOwnUnits(x, y, size.x, size.y, item)) continue;
        if (concrete && !planningOkayToPlaceStructure(x, y, size.x, size.y, false, getHouse(), true)) continue;
        if (overlapsReservedStructure(x, y, size.x, size.y) || nearRecentStructureLoss(x, y, size.x, size.y)) continue;
        if (std::any_of(cityProductionPlots.begin(), cityProductionPlots.end(), [&](const auto& plot) {
                const auto plotSize = getStructureSize(plot.item);
                return CityPlacementPolicy::overlaps(x, y, size.x, size.y,
                    plot.location.x - 1, plot.location.y - 1, plotSize.x + 2, plotSize.y + 2);
            })) continue;
        if (citySim && DuneCity::isPollutionBlockingGrowth(citySim->getPollutionDensityMap().worldGet(x, y), role, 1)) continue;
        if (siteDangerAt(Coord(x, y), size, item, siteDanger.get()) > 0) continue;
        if (!preservesGroundAccess(item, Coord(x, y))) continue;
        const auto roads = cityRoadImpact(map, x, y, size.x, size.y, item, planningOccupancy());
        if (!roads.preservesConnections
            || wouldLandlockNeighbouringZone(map, houseID, x, y, size.x, size.y, nullptr, planningOccupancy())) continue;
        // Last, so a refusal here is the range rule's alone.
        if (rocketTurretRangeBans(Coord(x, y), size, item, siteDanger.get())) {
            if (rtRefused != nullptr) *rtRefused = true;
            continue;
        }
        // On the formation, beside what we hold there, close to its middle.
        int touching = 0;
        for (int ty = y - 1; ty <= y + size.y; ++ty)
            for (int tx = x - 1; tx <= x + size.x; ++tx) {
                if ((tx >= x && tx < x + size.x && ty >= y && ty < y + size.y) || !map.tileExists(tx, ty)) continue;
                const ObjectBase* object = map.getTile(tx, ty)->getGroundObject();
                if (object != nullptr && object->isAStructure() && object->getOwner() == getHouse()) ++touching;
            }
        const int gap = std::max(std::abs(x - centre.x), std::abs(y - centre.y));
        const int score = 10 * onFormation + 4 * touching + roads.junctionBonus - 3 * gap;
        if (score > bestScore) { bestScore = score; best = Coord(x, y); }
    }
    return best;
}

void QuantBot::logBeachheadState(Uint32 now, const std::map<int, BeachheadHold>& held) const {
    int formationTiles = 0, rockTiles = 0, beachheads = 0, beachheadTiles = 0, beachheadTurrets = 0, beachheadZones = 0;
    for (const auto& [label, hold] : held) {
        formationTiles += beachheadFormationTiles_[size_t(label)];
        rockTiles += hold.rockTiles;
        if (!isBeachhead(label, hold)) continue;
        ++beachheads;
        beachheadTiles += hold.rockTiles;
        beachheadTurrets += hold.turrets;
        beachheadZones += hold.zones;
    }
    const auto& c = beachheadCounts_;
    const auto& f = beachheadFunnel_;
    SDL_Log("INFANTRY_BEACHHEAD_STATE: house=%d switch=%d formations=%d formation_tiles=%d rock_tiles=%d beachheads=%d"
            " beachhead_tiles=%d beachhead_turrets=%d beachhead_zones=%d made=%d lost=%d orders=%d captured=%d abandoned=%d"
            " turrets_ordered=%d turrets_placed=%d zones_ordered=%d zones_placed=%d missed=%d scans=%d crew_unfit=%d"
            " no_crew=%d zones_seen=%d off_rock=%d own_rock=%d small_rock=%d held=%d retry=%d unreachable=%d no_side=%d"
            " turret=%d guarded=%d way_unsafe=%d no_site=%d rt_refused=%d cycle=%u",
            getHouse()->getHouseID(), int(infantryBeachheadEnabled()), int(held.size()), formationTiles, rockTiles,
            beachheads, beachheadTiles, beachheadTurrets, beachheadZones, c.made, c.lost, c.orders, c.captured, c.abandoned,
            c.turretsOrdered, c.turretsPlaced, c.zonesOrdered, c.zonesPlaced, c.missed, f.scans, f.crewUnfit, f.noCrew,
            f.zones, f.offRock, f.ownRock, f.smallRock, f.held, f.retry, f.unreachable, f.noSide, f.turret, f.guarded,
            f.wayUnsafe, beachheadNoSite_, beachheadRtRefused_, now);
}

void QuantBot::planInfantryBeachhead(BuildPass& pass) {
    beachheadPlan_.ordered = false;
    if (!pass.citySimEnabled || !beachheadCityGame()) { beachheadPlan_.active = false; return; }
    const Uint32 now = getGameCycleCount();
    const bool on = infantryBeachheadEnabled();
    if (on) trackBeachheadOrders(now);
    const Uint32 bucket = now / Uint32(MILLI2CYCLES(kStatePeriodMs));
    const bool stateDue = bucket != beachheadStateBucket_;
    const bool scanDue = on && (beachheadScanCycle_ == std::numeric_limits<Uint32>::max()
        || now < beachheadScanCycle_ || now - beachheadScanCycle_ >= Uint32(MILLI2CYCLES(kScanMs)));
    if (!on) beachheadPlan_.active = false;
    if (!scanDue && !stateDue) return;
    AITelemetry::PerformanceScope perfScope("ai.planInfantryBeachhead", now, getHouse()->getHouseID());
    refreshBeachheadFormations(now);
    const auto held = surveyBeachheadFormations();
    const int houseID = getHouse()->getHouseID();
    if (scanDue) {
        beachheadScanCycle_ = now;
        beachheadPlan_ = BeachheadPlan();
        // Beachheads made (a captured zone on a formation without our yard) and lost (nothing of
        // ours left there, or a yard of ours stands there now).
        std::set<int> current;
        for (const auto& [label, hold] : held) {
            if (!isBeachhead(label, hold)) continue;
            const int key = beachheadFormationKey_[size_t(label)];
            current.insert(key);
            if (beachheadKnown_.count(key)) continue;
            ++beachheadCounts_.made;
            const bool byOrder = beachheadCapturedKeys_.erase(key) > 0;
            SDL_Log("INFANTRY_BEACHHEAD: event=made house=%d formation=%d formation_tiles=%d captured=%d structures=%d via=%s"
                    " cycle=%u", houseID, key, beachheadFormationTiles_[size_t(label)], hold.captured, hold.structures,
                    byOrder ? "order" : "other", now);
        }
        for (const int key : beachheadKnown_) {
            if (current.count(key)) continue;
            const bool yard = std::any_of(held.begin(), held.end(), [&](const auto& entry) {
                return beachheadFormationKey_[size_t(entry.first)] == key && entry.second.yards > 0;
            });
            if (!yard) ++beachheadCounts_.lost;
            SDL_Log("INFANTRY_BEACHHEAD: event=lost house=%d formation=%d why=%s cycle=%u",
                    houseID, key, yard ? "yard" : "gone", now);
        }
        beachheadKnown_ = std::move(current);

        // The next order: the beachhead furthest below its turret goal, else the one with the
        // fewest zones; a beachhead without a legal site gives way to the next.
        struct Need { int rank, count, key, label; bool turret; };
        std::vector<Need> needs;
        for (const auto& [label, hold] : held) {
            if (!isBeachhead(label, hold)) continue;
            const int turrets = hold.turrets + hold.pendingTurrets, zones = hold.zones + hold.pendingZones;
            const int goal = std::min(kMaxTurrets, kFirstTurrets + zones / kZonesPerTurret);
            const int key = beachheadFormationKey_[size_t(label)];
            if (turrets < goal) needs.push_back({0, turrets, key, label, true});
            if (zones < kMaxZones) needs.push_back({turrets < goal ? 2 : 1, zones, key, label, false});
        }
        std::sort(needs.begin(), needs.end(), [](const Need& a, const Need& b) {
            return a.rank != b.rank ? a.rank < b.rank : a.count != b.count ? a.count < b.count : a.key < b.key;
        });
        for (const Need& need : needs) {
            const BeachheadHold& hold = held.at(need.label);
            bool rtRefused = false;
            const Coord site = need.turret ? findBeachheadTurretSite(need.label, hold, &rtRefused)
                                           : findBeachheadZoneSite(need.label, hold, &rtRefused);
            if (site.isInvalid()) {
                ++beachheadNoSite_;
                if (rtRefused) ++beachheadRtRefused_;
                continue;
            }
            beachheadPlan_.active = true;
            beachheadPlan_.turret = need.turret;
            beachheadPlan_.formationKey = need.key;
            beachheadPlan_.site = site;
            beachheadPlan_.turrets = hold.turrets + hold.pendingTurrets;
            beachheadPlan_.zones = hold.zones + hold.pendingZones;
            break;
        }
    }
    if (beachheadPlan_.active) beachheadPlan_.reserve = QuantBotAirDefencePolicy::threatReserve(pass.economyReserve);
    if (stateDue) {
        beachheadStateBucket_ = bucket;
        logBeachheadState(now, held);
    }
}

void QuantBot::chooseYardInfantryBeachhead(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    namespace Air = QuantBotAirDefencePolicy;
    if (!beachheadPlan_.active || beachheadPlan_.ordered) return;
    if (yardTurn.itemID != NONE_ID || yardTurn.skipRemainingStructureLogic) return;
    const Coord site = beachheadPlan_.site;
    const int houseID = getHouse()->getHouseID();
    const Uint32 now = getGameCycleCount();
    auto siteGone = [&]() {
        // The next scan picks another site.
        beachheadPlan_.active = false;
        beachheadPlan_.site = Coord::Invalid();
    };
    Uint32 item = NONE_ID;
    int cost = 0;
    if (beachheadPlan_.turret) {
        if (!campaignAvailableToBuild(turn.pBuilder, Structure_RocketTurret)) return;
        if (!placeableAmongOwnUnits(site.x, site.y, 1, 1, Structure_RocketTurret) || overlapsReservedStructure(site.x, site.y, 1, 1)
            || rocketTurretRangeBans(site, Coord(1, 1), Structure_RocketTurret)) {
            siteGone();
            return;
        }
        if (!hasPowerBufferForTurret(pass)) {
            // As the front turrets: no turret the house cannot power, one Wind Trap first.
            if (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder, Structure_WindTrap)
                && Air::affordable(pass.money, buildingCapitalCost(pass, Structure_WindTrap), beachheadPlan_.reserve)
                && findPlaceLocation(Structure_WindTrap).isValid()) {
                beachheadPlan_.ordered = true;
                yardTurn.itemID = Structure_WindTrap;
                yardTurn.structureRule = "beachhead_power";
                yardTurn.skipRemainingStructureLogic = true;
                SDL_Log("INFANTRY_BEACHHEAD: event=power_ordered house=%d formation=%d cycle=%u",
                        houseID, beachheadPlan_.formationKey, now);
            }
            return;
        }
        if (!getHouse()->hasPower()) return;
        item = Structure_RocketTurret;
        cost = purchasePrice(turn.pBuilder, item);
        for (const auto& slab : foundationOrders(turn.pBuilder, item, site)) cost += purchasePrice(turn.pBuilder, slab.item);
        if (!Air::affordable(pass.money, cost, beachheadPlan_.reserve)) return;
        yardTurn.structureRule = "beachhead_turret";
        ++beachheadCounts_.turretsOrdered;
    } else {
        // The zone the city demands now, as the yard's own zoning would choose it.
        item = affordableCityZone(pass, turn.pBuilder, pass.money);
        if (item == NONE_ID || !campaignAvailableToBuild(turn.pBuilder, item)) return;
        const Coord size = getStructureSize(item);
        auto* citySim = currentGame->getCitySimulation();
        if (!placeableAmongOwnUnits(site.x, site.y, size.x, size.y, item) || overlapsReservedStructure(site.x, site.y, size.x, size.y)
            || nearRecentStructureLoss(site.x, site.y, size.x, size.y) || siteDangerAt(site, size, item) > 0
            || rocketTurretRangeBans(site, size, item)
            || (citySim && DuneCity::isPollutionBlockingGrowth(citySim->getPollutionDensityMap().worldGet(site.x, site.y),
                                                               DuneCity::getStructureCityRole(item), 1))) {
            siteGone();
            return;
        }
        cost = purchasePrice(turn.pBuilder, item);
        for (const auto& slab : foundationOrders(turn.pBuilder, item, site)) cost += purchasePrice(turn.pBuilder, slab.item);
        if (cost > pass.money) return;
        yardTurn.structureRule = "beachhead_zone";
        ++beachheadCounts_.zonesOrdered;
    }
    beachheadPlan_.ordered = true;
    yardTurn.itemID = item;
    yardTurn.crimeServiceSite = site;
    yardTurn.skipRemainingStructureLogic = true;
    const bool turret = item == Structure_RocketTurret;
    SDL_Log("INFANTRY_BEACHHEAD: event=%s house=%d formation=%d item=%d x=%d y=%d cost=%d turrets=%d zones=%d cycle=%u",
            turret ? "turret_ordered" : "zone_ordered", houseID, beachheadPlan_.formationKey, int(item), site.x, site.y,
            cost, beachheadPlan_.turrets, beachheadPlan_.zones, now);
    traceDecision("infantry_beachhead_build", AITelemetry::Record().set("item", item).set("x", site.x).set("y", site.y)
        .set("formation", beachheadPlan_.formationKey).set("cost", cost)
        .set("turrets", beachheadPlan_.turrets).set("zones", beachheadPlan_.zones));
    if (beachheadOrders_.size() >= kTrackedOrders) beachheadOrders_.erase(beachheadOrders_.begin());
    beachheadOrders_.push_back({site, item, beachheadPlan_.formationKey, now});
    siteGone();
}
