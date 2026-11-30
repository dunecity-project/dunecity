// Land-value audit of a running city match (tests/ai/land-value-report.py; Stefan, 2026-11-27:
// "there's still lots of low value see mba save low"). Read-only: it plays the match on and,
// at the start and every BALANCE_LAND_VALUE_AUDIT_EVERY game minutes, logs one
// LAND_VALUE_AUDIT line per city house with its R/C lot land value and what holds it down.
//
// A lot's land value is Micropolis's (CityEffects.h computeBaseLandValue): a distance term
// (34 - d/2) * 4 with d the Manhattan distance to its city's zone centre (clamped to 64; a city
// is a house's own connected developed blocks and the ownerless ones touching them,
// CityEffects.h cityCentreDistances), plus park terrain and sand, minus pollution and 20 for
// crime above 190, plus the Palace/Stadium stamp (+40 falling off over 8 tiles). The audit
// recomputes the distance term with the engine's cityCentreDistances and reads every other
// input from the live maps, so the parts it prints are the engine's, not a model of them.
#include <dunecity/CityEffects.h>
#include <dunecity/CitySimulation.h>
#include <structures/StructureBase.h>
#include <players/QuantBot.h>
#include <players/RedevelopmentPolicy.h>
#include <string_view>
#include <map>

namespace LandValueAudit {
struct Lot { int x, y, lv, pollution, crime, park, distanceTerm, palace, polluterTiles; Uint32 item; };

inline bool landmark(Uint32 item) { return item == Structure_Palace || item == Structure_Stadium; }

// Each block's distance term, from the developed blocks, their owners and the zone centres as
// runEffectsScans() collects them (micropolis rules).
inline std::vector<int> distanceTerms(int bs, int blocksW, int blocksH) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    constexpr int kNoBuilding = -2;
    std::vector<int> building(size_t(w) * h, kNoBuilding);
    std::vector<DuneCity::CityZoneCentre> zones;
    for (const auto* s : structureList) {
        const Coord o = s->getLocation(), size = s->getStructureSize();
        const int owner = s->getOwner() ? s->getOwner()->getHouseID() : -1;
        if (DuneCity::developsLandValueBlock(s->getItemID()))
            for (int y = o.y; y < o.y + size.y; ++y) for (int x = o.x; x < o.x + size.x; ++x)
                if (x >= 0 && y >= 0 && x < w && y < h) building[size_t(y) * w + x] = owner;
        if (s->getItemID() != Structure_Wall && s->getItemID() != Structure_Park)
            zones.push_back({std::min(w - 1, o.x + size.x / 2), std::min(h - 1, o.y + size.y / 2),
                             owner >= 0 && owner < DuneCity::kMaxCityHouses ? owner : -1});
    }
    std::vector<uint8_t> developed(size_t(blocksW) * blocksH, 0);
    std::vector<uint32_t> owners(developed.size(), 0);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const Tile* tile = currentGameMap->getTile(x, y);
        const int b = building[size_t(y) * w + x];
        if (!tile->isRoad() && b == kNoBuilding) continue;
        const size_t i = size_t(y / bs) * blocksW + x / bs;
        developed[i] = 1;
        const int owner = b != kNoBuilding ? b : tile->getOwner();
        if (owner >= 0 && owner < DuneCity::kMaxCityHouses) owners[i] |= 1u << owner;
    }
    const auto distance = DuneCity::cityCentreDistances(blocksW, blocksH, bs, developed, owners, zones);
    std::vector<int> term(developed.size(), 0);
    for (size_t i = 0; i < term.size(); ++i)
        if (distance[i] >= 0) term[i] = (34 - std::min(DuneCity::kLandValueDistanceClamp, distance[i]) / 2) * 4;
    return term;
}

inline void report(Game& game, const char* phase) {
    auto* sim = game.getCitySimulation();
    if (!sim || !game.isCitySimEnabled()) return;
    const auto& lv = sim->getLandValueMap();
    const int bs = std::max(1, lv.getBlockSize());
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    const int blocksW = (w + bs - 1) / bs, blocksH = (h + bs - 1) / bs;
    const auto term = distanceTerms(bs, blocksW, blocksH);
    const double minute = game.getGameCycleCount() / double(MILLI2CYCLES(60000));
    for (int hid = 0; hid < NUM_HOUSES; ++hid) {
        const House* house = game.getHouse(hid);
        if (!house) continue;
        std::vector<Lot> lots;
        std::vector<Coord> landmarks, polluters;
        std::map<std::string, int> items;
        for (const auto* s : structureList) {
            const Uint32 item = s->getItemID();
            if (s->getOwner() != house) continue;
            items[getItemNameByID(item)]++;
            if (landmark(item)) landmarks.push_back(s->getLocation() + Coord(1, 1));
        }
        for (const auto* s : structureList) {
            const Uint32 item = s->getItemID();
            if (item != Structure_ZoneResidential && item != Structure_ZoneCommercial) continue;
            if (s->getOwner() != house) continue;
            const Coord o = s->getLocation();
            const int bx = o.x / bs, by = o.y / bs;
            Lot lot{o.x, o.y, lv.get(bx, by), sim->getPollutionDensityMap().get(bx, by),
                    int(sim->getCrimeRateMap().get(bx, by)),
                    sim->getParkTerrain().landValueContribution(bx * bs, by * bs, bs),
                    term[size_t(by) * blocksW + bx], 0, 0, item};
            for (const Coord c : landmarks)
                lot.palace = std::max(lot.palace, DuneCity::falloff(DuneCity::kStadiumLandValueBonus,
                    std::max(std::abs(c.x - o.x), std::abs(c.y - o.y)), 8));
            lots.push_back(lot);
        }
        // Polluting buildings (Industrial zones and factories) within 5 tiles of each lot.
        for (const auto* s : structureList) {
            if (s->getOwner() != house) continue;
            const Uint32 item = s->getItemID();
            const int level = DuneCity::isCityZoneStructure(item) ? currentGameMap->getTile(s->getLocation())->getCityZoneDensity()
                                                                  : DuneCity::getStructureMaxLevel(item);
            if (DuneCity::getPollutionEmission(item, std::max(1, level)) <= 0) continue;
            polluters.push_back(s->getLocation());
        }
        for (auto& lot : lots)
            for (const Coord p : polluters)
                lot.polluterTiles += std::max(std::abs(p.x - lot.x), std::abs(p.y - lot.y)) <= DuneCity::kPollutionRadius;
        // Road tiles of this house and those in a 2x2 all-road square (a two-lane strip).
        int roads = 0, doubled = 0;
        // As QuantBot::findLaneParkSite: the house's road tiles, or unowned road beside its buildings.
        auto ownRoad = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= w || y >= h) return false;
            const Tile* tile = currentGameMap->getTile(x, y);
            if (!tile->isRoad()) return false;
            if (tile->getOwner() == hid) return true;
            if (tile->getOwner() >= 0) return false;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h) continue;
                const auto* o = currentGameMap->getTile(x + dx, y + dy)->getNonInfantryGroundObject();
                if (o && o->isAStructure() && o->getOwner() == house) return true;
            }
            return false;
        };
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            if (!ownRoad(x, y)) continue;
            ++roads;
            bool square = false;
            for (int oy = -1; oy <= 0 && !square; ++oy) for (int ox = -1; ox <= 0 && !square; ++ox)
                square = ownRoad(x + ox, y + oy) && ownRoad(x + ox + 1, y + oy) && ownRoad(x + ox, y + oy + 1)
                    && ownRoad(x + ox + 1, y + oy + 1);
            doubled += square;
        }
        if (lots.empty() && roads == 0) continue;
        int buckets[4] = {0, 0, 0, 0};
        long long sumLv = 0;
        int low = 0, lowPolluted = 0, lowCrime = 0, lowNoPalace = 0, lowFar = 0, lowNoPark = 0;
        long long lowPollution = 0, lowTerm = 0, lowPark = 0, lowPalace = 0;
        for (const auto& lot : lots) {
            sumLv += lot.lv;
            buckets[lot.lv <= 40 ? 0 : lot.lv <= 80 ? 1 : lot.lv <= 120 ? 2 : 3]++;
            if (lot.lv > 80) continue;
            ++low; lowPollution += lot.pollution; lowTerm += lot.distanceTerm; lowPark += lot.park; lowPalace += lot.palace;
            lowPolluted += lot.pollution >= 20; lowCrime += lot.crime > DuneCity::kCrimeLandValueThreshold;
            lowNoPalace += lot.palace == 0; lowFar += lot.distanceTerm <= 40; lowNoPark += lot.park == 0;
        }
        const auto& state = sim->getHouseState(hid);
        std::ostringstream items_json;
        bool first = true;
        for (const char* name : {"Residential Zone", "Commercial Zone", "Industrial Zone", "Park", "Palace", "Stadium",
                                 "Airport", "Light Factory", "Heavy Factory", "High-Tech Factory", "Refinery", "Repair Yard",
                                 "Police Station", "Starport"}) {
            const auto it = items.find(name);
            items_json << (first ? "" : ",") << "\"" << name << "\":" << (it == items.end() ? 0 : it->second);
            first = false;
        }
        const int n = std::max(1, int(lots.size())), l = std::max(1, low);
        SDL_Log("LAND_VALUE_AUDIT: {\"phase\":\"%s\",\"minute\":%.2f,\"house\":%d,\"credits\":%d,\"avg_land_value\":%d,"
                "\"pop_r\":%d,\"pop_c\":%d,\"pop_i\":%d,\"lots\":%d,\"lot_lv_mean\":%lld,\"lv_le40\":%d,\"lv_41_80\":%d,"
                "\"lv_81_120\":%d,\"lv_gt120\":%d,\"low\":%d,\"low_pollution_mean\":%lld,\"low_polluted20\":%d,"
                "\"low_crime190\":%d,\"low_distance_term_mean\":%lld,\"low_distance_le40\":%d,\"low_park_mean\":%lld,"
                "\"low_no_park\":%d,\"low_palace_mean\":%lld,\"low_no_palace\":%d,\"low_polluter_tiles_mean_x10\":%lld,"
                "\"roads\":%d,\"roads_in_2x2\":%d,\"items\":{%s}}",
            phase, minute, hid, house->getCredits(), state.avgLandValue, state.resPop, state.comPop, state.indPop,
            int(lots.size()), sumLv / n, buckets[0], buckets[1], buckets[2], buckets[3], low, lowPollution / l, lowPolluted,
            lowCrime, lowTerm / l, lowFar, lowPark / l, lowNoPark, lowPalace / l, lowNoPalace,
            [&] { long long t = 0; for (const auto& lot : lots) if (lot.lv <= 80) t += lot.polluterTiles; return t * 10 / l; }(),
            roads, doubled, items_json.str().c_str());
    }
}

/// Whether a ground unit can leave the yard for the map's edge: 4-connected over tiles with no
/// structure and no mountain, from the tiles around its footprint (Stefan: "remove some roads as
/// long as we maintain paths out of the base").
inline bool yardHasPathOut(const StructureBase* yard) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    auto open = [&](int x, int y) {
        const Tile* t = currentGameMap->getTile(x, y);
        return !t->isMountain() && !t->hasAStructure();
    };
    std::vector<uint8_t> seen(size_t(w) * h, 0);
    std::vector<int> stack;
    const Coord o = yard->getLocation(), size = yard->getStructureSize();
    for (int y = o.y - 1; y <= o.y + size.y; ++y)
        for (int x = o.x - 1; x <= o.x + size.x; ++x)
            if (currentGameMap->tileExists(x, y) && open(x, y) && !seen[size_t(y) * w + x]) {
                seen[size_t(y) * w + x] = 1;
                stack.push_back(y * w + x);
            }
    while (!stack.empty()) {
        const int i = stack.back(), x = i % w, y = i / w;
        stack.pop_back();
        if (x == 0 || y == 0 || x == w - 1 || y == h - 1) return true;
        const int next[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
        for (const auto& n : next) {
            const size_t j = size_t(n[1]) * w + n[0];
            if (seen[j] || !open(n[0], n[1])) continue;
            seen[j] = 1;
            stack.push_back(int(j));
        }
    }
    return false;
}

/// The redevelopment acceptance readings (land-value-continuation.py --ctest): every own Construction
/// Yard's path out; at the end every own Park as a road tile (a road connection, no unit road speed,
/// its road side neighbours still joined without it) and each QuantBot's switch counters.
inline void redevelopAudit(Game& game, const char* phase) {
    for (int hid = 0; hid < NUM_HOUSES; ++hid) {
        const House* house = game.getHouse(hid);
        if (!house) continue;
        for (const auto* s : structureList)
            if (s->getOwner() == house && s->getItemID() == Structure_ConstructionYard && s->getHealth() > 0)
                SDL_Log("YARD_PATH_AUDIT: phase=%s house=%d x=%d y=%d path_out=%d", phase, hid, s->getLocation().x,
                        s->getLocation().y, int(yardHasPathOut(s)));
        if (std::string_view(phase) != "end") continue;
        for (const auto* s : structureList) {
            if (s->getOwner() != house || s->getItemID() != Structure_Park) continue;
            const Coord p = s->getLocation();
            constexpr int r = RedevelopmentPolicy::kPassageWindow, side = 2 * r + 1;
            bool road[side * side];
            for (int dy = -r; dy <= r; ++dy) for (int dx = -r; dx <= r; ++dx)
                road[(dy + r) * side + dx + r] = currentGameMap->tileExists(p.x + dx, p.y + dy)
                    && currentGameMap->getTile(p.x + dx, p.y + dy)->isRoad();
            const Tile* t = currentGameMap->getTile(p.x, p.y);
            // Roads: the Park is a road connection, so the city's traffic still crosses it; whether its
            // road neighbours also meet over road alone is logged for reference. Units cannot cross a
            // Park: units_joined says whether its open side neighbours still meet over open ground
            // without it, inside the same window (the passage RoadLaneParks promises).
            bool open[side * side];
            for (int dy = -r; dy <= r; ++dy) for (int dx = -r; dx <= r; ++dx) {
                const bool exists = currentGameMap->tileExists(p.x + dx, p.y + dy);
                const Tile* n = exists ? currentGameMap->getTile(p.x + dx, p.y + dy) : nullptr;
                open[(dy + r) * side + dx + r] = n && !n->isMountain() && !n->hasAStructure();
            }
            SDL_Log("PARK_AUDIT: house=%d x=%d y=%d road_connection=%d unit_road=%d roads_joined=%d units_joined=%d", hid,
                    p.x, p.y, int(t->isRoadConnection()), int(t->isRoad()), int(RedevelopmentPolicy::sidesStayConnected(road)),
                    int(RedevelopmentPolicy::sidesStayConnected(open)));
        }
        for (const auto& player : house->getPlayerList())
            if (const auto* bot = dynamic_cast<const QuantBot*>(player.get())) {
                SDL_Log("SCENARIO_SWITCH_ACTIVITY: house=%d %s", hid, bot->getRedevelopmentActivity().format().c_str());
                break;
            }
    }
}

inline void run(Game& game, Uint32 end) {
    // A continuation of a save runs this many minutes past its own clock (land-value-continuation.py).
    if (const char* extra = std::getenv("BALANCE_LAND_VALUE_AUDIT_EXTRA"))
        end = game.getGameCycleCount() + MILLI2CYCLES(60000) * Uint32(std::max(1, std::atoi(extra)));
    // The rule-off arm: match rule Parks Count As Roads off for the continuation.
    if (const char* rule = std::getenv("BALANCE_PARKS_COUNT_AS_ROADS"))
        const_cast<SettingsClass::GameOptionsClass&>(game.getGameInitSettings().getGameOptions()).parksCountAsRoads
            = std::atoi(rule) != 0;
    SDL_Log("LAND_VALUE_AUDIT_SETUP: parks_count_as_roads=%d end_cycle=%u",
            int(game.getGameInitSettings().getGameOptions().parksCountAsRoads), end);
    const char* every = std::getenv("BALANCE_LAND_VALUE_AUDIT_EVERY");
    const Uint32 step = MILLI2CYCLES(60000) * Uint32(std::max(1, every ? std::atoi(every) : 5));
    report(game, "loaded");
    redevelopAudit(game, "loaded");
    Uint32 next = game.getGameCycleCount() + step;
    while (game.getGameCycleCount() < end && !game.finished) {
        game.updateGameState();
        if (game.getGameCycleCount() >= next) { report(game, "periodic"); next += step; }
    }
    report(game, "end");
    redevelopAudit(game, "end");
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=land_value_audit",
            game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
} // namespace LandValueAudit
