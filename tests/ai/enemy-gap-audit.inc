// How close each AI city builds to enemy buildings (tests/ai/enemy-gap-audit.py; Stefan, 2026-11-29:
// "penalise a little like pollution for building near enemy buildings. but you can build next to enemy
// buildings see the save noman. they dont build near each other but turrets cant target buildings anyway").
//
// ENEMY_GAP: per AI house, its buildings' Chebyshev distance to the nearest enemy building (1 = touching;
// turrets and walls are not counted as own buildings, walls not as enemy ones), and the buildings it placed
// since the load: how many touch an enemy building, and how many stand closer to the enemy than any of the
// buildings it had at the load (into the gap it kept). ENEMY_GAP_PLACED: one line per new building.
// ENEMY_GAP_ABLATION (at the load): QuantBot::findPlaceLocation for R/C/I zones and a Windtrap, as is and with
// one safety input removed at a time (enemy Gun/Rocket Turret danger, all enemy fire danger, recent-loss
// danger), and where each choice lands. ENEMY_GAP_CENSUS: the legal 2x2 origins within 3 tiles of an enemy
// building, and which rule of the search stops them.
#include <dunecity/CityConstants.h>
#include <players/QuantBot.h>
#include <players/TacticalSafetyPolicy.h>
#include <players/TurretFrontPolicy.h>
#include <map>
#include <set>

namespace EnemyGapAudit {
constexpr int kCap = 64;

inline bool military(Uint32 item) {
    return item == Structure_GunTurret || item == Structure_RocketTurret || item == Structure_Wall;
}

inline QuantBot* bot(House* house) {
    for (const auto& player : house->getPlayerList())
        if (auto* b = dynamic_cast<QuantBot*>(player.get())) return b;
    return nullptr;
}

// Chebyshev distance of every tile to the nearest building of a house outside \a team.
inline std::vector<uint16_t> enemyField(int team) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    std::vector<uint8_t> seed(size_t(w) * h, 0);
    for (const auto* s : structureList) {
        if (s->getHealth() <= 0 || !s->getOwner() || s->getOwner()->getTeamID() == team || s->getItemID() == Structure_Wall)
            continue;
        const Coord o = s->getLocation(), size = s->getStructureSize();
        for (int y = o.y; y < o.y + size.y; ++y)
            for (int x = o.x; x < o.x + size.x; ++x)
                if (x >= 0 && y >= 0 && x < w && y < h) seed[size_t(y) * w + x] = 1;
    }
    return TurretFrontPolicy::chebyshevDistance(seed, w, h, kCap);
}

inline int gap(const std::vector<uint16_t>& field, Coord o, Coord size) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    int best = kCap;
    for (int y = std::max(0, o.y); y < std::min(h, o.y + size.y); ++y)
        for (int x = std::max(0, o.x); x < std::min(w, o.x + size.x); ++x) best = std::min(best, int(field[size_t(y) * w + x]));
    return best;
}

inline int gridMax(const std::vector<int>& grid, Coord o, Coord size) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    if (grid.size() != size_t(w) * h) return 0;
    int best = 0;
    for (int y = std::max(0, o.y); y < std::min(h, o.y + size.y); ++y)
        for (int x = std::max(0, o.x); x < std::min(w, o.x + size.x); ++x) best = std::max(best, grid[size_t(y) * w + x]);
    return best;
}

struct HouseState { std::set<Uint32> atLoad, logged; int loadMinGap = kCap; bool loaded = false; };
inline std::map<int, HouseState>& states() { static std::map<int, HouseState> s; return s; }

inline double minute(const Game& game) { return game.getGameCycleCount() / double(MILLI2CYCLES(60000)); }

// Danger stamped by observed enemy Gun and Rocket Turrets alone, as QuantBot::refreshTacticalDanger stamps it.
inline std::vector<int> turretDanger(QuantBot& b) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    std::vector<int> grid(size_t(w) * h, 0);
    const bool civWars = b.civWarsRules();
    for (const auto* s : structureList) {
        const Uint32 item = s->getItemID();
        if (item != Structure_GunTurret && item != Structure_RocketTurret) continue;
        if (!TacticalSafetyPolicy::observedThreat(s, b.getHouse()->getTeamID(), true) || !s->canAttack()) continue;
        const Coord p = s->getLocation() + Coord(s->getStructureSizeX() / 2, s->getStructureSizeY() / 2);
        const int radius = TacticalSafetyPolicy::tacticalThreatRadius(item, s->getWeaponRange(), civWars);
        const bool rock = TacticalSafetyPolicy::threatReachesRock(item, civWars);
        for (int y = std::max(0, p.y - radius); y <= std::min(h - 1, p.y + radius); ++y)
            for (int x = std::max(0, p.x - radius); x <= std::min(w - 1, p.x + radius); ++x)
                if (rock || !currentGameMap->getTile(x, y)->isRock()) grid[size_t(y) * w + x] += 100;
    }
    return grid;
}

inline void ablation(Game& game, House* house, QuantBot& b) {
    const int w = currentGameMap->getSizeX(), h = currentGameMap->getSizeY();
    const auto field = enemyField(house->getTeamID());
    b.dangerUpdated = std::numeric_limits<Uint32>::max();
    b.refreshTacticalDanger();
    const auto savedDanger = b.tacticalDanger, savedLoss = b.lossDanger;
    const auto savedLosses = b.recentStructureLosses;
    const auto turrets = turretDanger(b);
    std::vector<int> noTurret(savedDanger.size(), 0);
    for (size_t i = 0; i < savedDanger.size() && i < turrets.size(); ++i) noTurret[i] = std::max(0, savedDanger[i] - turrets[i]);
    const Uint32 items[] = {Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial, Structure_WindTrap};
    for (const Uint32 item : items) {
        const Coord size = getStructureSize(item);
        auto choose = [&](const char* arm) {
            b.placementCache.erase(item);
            b.factoryEnemyClearanceStale = true;
            const Coord site = b.findPlaceLocation(item);
            b.placementCache.erase(item);
            SDL_Log("ENEMY_GAP_ABLATION: house=%d item=%d arm=%s x=%d y=%d gap=%d danger=%d turret_danger=%d loss=%d minute=%.2f",
                    house->getHouseID(), int(item), arm, site.x, site.y,
                    site.isValid() ? gap(field, site, size) : -1, site.isValid() ? gridMax(savedDanger, site, size) : -1,
                    site.isValid() ? gridMax(turrets, site, size) : -1, site.isValid() ? gridMax(savedLoss, site, size) : -1,
                    minute(game));
        };
        choose("base");
        b.tacticalDanger = noTurret;
        choose("no_turret_danger");
        b.tacticalDanger.assign(savedDanger.size(), 0);
        choose("no_fire_danger");
        b.tacticalDanger = savedDanger;
        b.lossDanger.assign(savedLoss.size(), 0);
        b.recentStructureLosses.clear();
        choose("no_loss_danger");
        b.lossDanger = savedLoss;
        b.recentStructureLosses = savedLosses;
        b.factoryEnemyClearanceStale = true;

        // Census: 2x2-sized legal origins within 3 tiles of an enemy building, as the search would admit them.
        int near = 0, inRange = 0, placeable = 0, recentLoss = 0, danger = 0, heavy = 0, dangerNoTurret = 0, heavyNoTurret = 0,
            lossRisk = 0, enemyUnitBeside = 0, free = 0;
        const auto& anchors = b.anchorField();
        for (int y = 0; y + size.y <= h; ++y)
            for (int x = 0; x + size.x <= w; ++x) {
                const Coord o(x, y);
                const int g = gap(field, o, size);
                if (g < 1 || g > 3) continue;
                ++near;
                if (!anchors.anyNearFootprint(x, y, size.x, size.y, BUILDRANGE)) continue;
                ++inRange;
                if (!b.placeableAmongOwnUnits(x, y, size.x, size.y, item)) continue;
                ++placeable;
                if (b.nearRecentStructureLoss(x, y, size.x, size.y)) { ++recentLoss; continue; }
                const int d = gridMax(savedDanger, o, size), dn = gridMax(noTurret, o, size);
                danger += d > 0; heavy += d > TacticalSafetyPolicy::kLightFire;
                dangerNoTurret += dn > 0; heavyNoTurret += dn > TacticalSafetyPolicy::kLightFire;
                lossRisk += gridMax(savedLoss, o, size) > 0;
                bool unit = false;
                for (int j = y - 1; j <= y + size.y && !unit; ++j)
                    for (int i = x - 1; i <= x + size.x && !unit; ++i) {
                        if (!currentGameMap->tileExists(i, j)) continue;
                        const Tile* t = currentGameMap->getTile(i, j);
                        unit = !t->hasAStructure() && t->hasAGroundObject() && t->getOwner() != house->getHouseID();
                    }
                enemyUnitBeside += unit;
                free += d == 0 && !unit;
            }
        SDL_Log("ENEMY_GAP_CENSUS: house=%d item=%d near=%d in_build_range=%d placeable=%d recent_loss_rejected=%d "
                "under_fire=%d heavy_fire=%d under_fire_without_turrets=%d heavy_fire_without_turrets=%d loss_risk=%d "
                "enemy_unit_beside=%d clear=%d",
                house->getHouseID(), int(item), near, inRange, placeable, recentLoss, danger, heavy,
                dangerNoTurret, heavyNoTurret, lossRisk, enemyUnitBeside, free);
    }
}

inline void report(Game& game, const char* phase) {
    for (int hid = 0; hid < NUM_HOUSES; ++hid) {
        House* house = game.getHouse(hid);
        if (!house || !bot(house)) continue;
        const auto field = enemyField(house->getTeamID());
        auto& state = states()[hid];
        int buildings = 0, minGap = kCap, le1 = 0, le3 = 0, le6 = 0, fresh = 0, freshLe1 = 0, freshLe3 = 0, intoGap = 0;
        int freshMin = kCap, zonesLe3 = 0, turretsNear = 0;
        for (const auto* s : structureList) {
            if (s->getOwner() != house || s->getHealth() <= 0) continue;
            const Uint32 item = s->getItemID();
            const int g = gap(field, s->getLocation(), s->getStructureSize());
            if (item == Structure_GunTurret || item == Structure_RocketTurret) { turretsNear += g <= 8; continue; }
            if (military(item)) continue;
            ++buildings;
            minGap = std::min(minGap, g);
            le1 += g <= 1; le3 += g <= 3; le6 += g <= 6;
            zonesLe3 += g <= 3 && DuneCity::isCityZoneStructure(item);
            if (!state.loaded) { state.atLoad.insert(s->getObjectID()); continue; }
            if (state.atLoad.count(s->getObjectID())) continue;
            ++fresh;
            freshLe1 += g <= 1; freshLe3 += g <= 3;
            intoGap += g < state.loadMinGap;
            freshMin = std::min(freshMin, g);
        }
        if (!state.loaded) { state.loaded = true; state.loadMinGap = minGap; state.logged = state.atLoad; }
        SDL_Log("ENEMY_GAP: phase=%s minute=%.2f house=%d team=%d switch=%d buildings=%d min_gap=%d le1=%d le3=%d le6=%d "
                "zones_le3=%d own_turrets_le8=%d load_min_gap=%d new=%d new_le1=%d new_le3=%d new_into_gap=%d new_min_gap=%d",
                phase, minute(game), hid, house->getTeamID(), int(bot(house)->botConfig().force.enemyProximitySoftPenalty),
                buildings, minGap, le1, le3, le6, zonesLe3, turretsNear, state.loadMinGap, fresh, freshLe1, freshLe3, intoGap,
                fresh ? freshMin : -1);
    }
}

// One ENEMY_GAP_PLACED line per building an AI house finishes placing after the load.
inline void placements(Game& game) {
    for (int hid = 0; hid < NUM_HOUSES; ++hid) {
        House* house = game.getHouse(hid);
        if (!house || !bot(house)) continue;
        auto& state = states()[hid];
        std::vector<const StructureBase*> fresh;
        for (const auto* s : structureList)
            if (s->getOwner() == house && !military(s->getItemID()) && !state.logged.count(s->getObjectID())) fresh.push_back(s);
        if (fresh.empty()) continue;
        const auto field = enemyField(house->getTeamID());
        for (const auto* s : fresh) {
            state.logged.insert(s->getObjectID());
            const int g = gap(field, s->getLocation(), s->getStructureSize());
            SDL_Log("ENEMY_GAP_PLACED: house=%d item=%d zone=%d x=%d y=%d gap=%d load_min_gap=%d into_gap=%d minute=%.2f", hid,
                    int(s->getItemID()), int(DuneCity::isCityZoneStructure(s->getItemID())), s->getLocation().x, s->getLocation().y, g, state.loadMinGap,
                    int(g < state.loadMinGap), minute(game));
        }
    }
}

inline void run(Game& game) {
    SDL_Log("ENEMY_GAP_RULES: turrets_fire_on_buildings=%d", int(game.getGameInitSettings().getGameOptions().turretsFireOnBuildings));
    report(game, "loaded");
    for (int hid = 0; hid < NUM_HOUSES; ++hid)
        if (House* house = game.getHouse(hid))
            if (QuantBot* b = bot(house)) ablation(game, house, *b);
    // Play on (BALANCE_ENEMY_GAP_AUDIT_EXTRA minutes), reporting every 2 minutes and at the end.
    const int extra = std::getenv("BALANCE_ENEMY_GAP_AUDIT_EXTRA") ? std::atoi(std::getenv("BALANCE_ENEMY_GAP_AUDIT_EXTRA")) : 0;
    const Uint32 start = game.getGameCycleCount(), minuteCycles = MILLI2CYCLES(60000);
    const Uint32 end = start + minuteCycles * Uint32(std::max(0, extra));
    Uint32 next = start + 2 * minuteCycles, scan = start;
    while (game.getGameCycleCount() < end && !game.finished) {
        game.updateGameState();
        if (game.getGameCycleCount() - scan >= MILLI2CYCLES(1000)) { scan = game.getGameCycleCount(); placements(game); }
        if (game.getGameCycleCount() >= next) { report(game, "periodic"); next += 2 * minuteCycles; }
    }
    report(game, "end");
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=enemy_gap_audit",
            game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
} // namespace EnemyGapAudit
