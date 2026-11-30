// Included only by the native private-access campaign probe, never by the game.
#include <Game.h>
#include <House.h>
#include <Tile.h>
#include <dunecity/CityConstants.h>
#include <players/QuantBot.h>
#include <structures/ConstructionYard.h>
#include <structures/Refinery.h>
#include <units/MCV.h>
#include <mod/RadarResearch.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

// Acceptance, Stefan: "building placement algorithm look at current logs and save
// 'place by sand' - refineries don't need road between them and the sand - save
// space place BY THE FUCKING SAND".
// A distance-to-sand result is not a pass: the ordinary AI must drive its first
// MCV, deploy a yard, pay for its next refinery and actually place that refinery.
namespace McvOpeningShoreProbe {

void require(bool okay, const char* reason) {
    if (!okay) {
        SDL_Log("MCV_OPENING_SHORE_FAIL: %s", reason);
        throw std::runtime_error(reason);
    }
}

bool contains(Coord at, Coord size, int x, int y) {
    return x >= at.x && x < at.x + size.x && y >= at.y && y < at.y + size.y;
}

bool overlaps(Coord a, Coord as, Coord b, Coord bs) {
    return a.x < b.x + bs.x && b.x < a.x + as.x && a.y < b.y + bs.y && b.y < a.y + as.y;
}

bool sand(int x, int y) {
    if (!currentGameMap->tileExists(x, y)) return false;
    const auto* tile = currentGameMap->getTile(x, y);
    return !tile->hasAStructure() && !tile->hasCityZone() && !tile->isRoad()
        && (tile->isSand() || tile->isDunes() || tile->hasSpice());
}

// Literal cardinal sides, independent of the production refinery helper. A
// corner alone is not sand frontage, and the *whole* facing strip includes corners.
unsigned sidesAt(Coord at, Coord size) {
    unsigned sides = 0;
    for (int dx = 0; dx < size.x; ++dx) {
        if (sand(at.x + dx, at.y - 1)) sides |= 1;
        if (sand(at.x + dx, at.y + size.y)) sides |= 2;
    }
    for (int dy = 0; dy < size.y; ++dy) {
        if (sand(at.x - 1, at.y + dy)) sides |= 4;
        if (sand(at.x + size.x, at.y + dy)) sides |= 8;
    }
    return sides;
}

bool facing(unsigned sides, Coord size, int dx, int dy) {
    return ((sides & 1) && dy == -1) || ((sides & 2) && dy == size.y)
        || ((sides & 4) && dx == -1) || ((sides & 8) && dx == size.x);
}

struct Scene {
    Game& game;
    House& house;
    QuantBot& bot;
    Uint32 mcv;
    Coord start;
    std::vector<Coord> originalRoads;

    MCV* worker() const {
        return dynamic_cast<MCV*>(game.getObjectManager().getObject(mcv));
    }

    ConstructionYard* yardAt(Coord at) const {
        for (auto* structure : structureList)
            if (structure->getOwner() == &house && structure->getItemID() == Structure_ConstructionYard
                && structure->getLocation() == at) return static_cast<ConstructionYard*>(structure);
        return nullptr;
    }

    ConstructionYard* firstYard() const {
        for (auto* structure : structureList)
            if (structure->getOwner() == &house && structure->getItemID() == Structure_ConstructionYard)
                return static_cast<ConstructionYard*>(structure);
        return nullptr;
    }

    void roadsIntact() const {
        for (Coord at : originalRoads)
            require(currentGameMap->getTile(at)->isRoad(), "The fixture or AI bulldozed an unrelated existing road");
    }

    void tick() {
        require(!game.finished, "The native game ended before the opening obligation was observed");
        const auto before = game.getGameCycleCount();
        game.updateGameState();
        require(game.getGameCycleCount() == before + 1, "The ordinary simulation did not advance a cycle");
        roadsIntact();
    }
};

// These are supporting geometric counterexamples, NOT the success oracle. Raw
// legality comes from Map; after real deployment the build-range assertion uses
// the actual house/Map predicate, and paid production is observed independently.
// No tile, owner, road, production progress or AI rule is changed by these queries.
bool prospectiveRange(const House& house, Coord yard, Coord ref, Coord refSize) {
    const Coord yardSize = getStructureSize(Structure_ConstructionYard);
    const int range = BUILDRANGE + (house.hasRadarResearch(radar::BaseExpansion) ? 2 : 0);
    for (int dy = 0; dy < refSize.y; ++dy) for (int dx = 0; dx < refSize.x; ++dx) {
        const int x = ref.x + dx, y = ref.y + dy;
        if (currentGameMap->isWithinBuildRange(x, y, &house)
            || (x >= yard.x - range && x < yard.x + yardSize.x + range
                && y >= yard.y - range && y < yard.y + yardSize.y + range)) return true;
    }
    return false;
}

bool prospectiveRoad(Coord yard, int x, int y) {
    const Coord size = getStructureSize(Structure_ConstructionYard);
    if (!currentGameMap->tileExists(x, y) || contains(yard, size, x, y)
        || x < yard.x - 1 || x > yard.x + size.x || y < yard.y - 1 || y > yard.y + size.y) return false;
    const auto* tile = currentGameMap->getTile(x, y);
    return !tile->hasAGroundObject() && DuneCity::isCityBuildableTerrain(tile->getType());
}

struct Layout {
    Coord at;
    unsigned sides;
};

std::vector<Layout> naturalLayouts(Scene& scene, bool safeOnly) {
    const Coord size = getStructureSize(Structure_Refinery);
    std::vector<Layout> layouts;
    scene.bot.refreshTacticalDanger();
    const auto danger = scene.bot.buildingSiteDanger(), cover = scene.bot.rocketTurretCover();
    for (int y = 0; y + size.y <= currentGameMap->getSizeY(); ++y)
        for (int x = 0; x + size.x <= currentGameMap->getSizeX(); ++x) {
            if (!currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, nullptr, true,
                                                     Structure_Refinery)) continue;
            const Coord at(x, y);
            const unsigned sides = sidesAt(at, size);
            if (!sides) continue;
            bool road = false;
            for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx)
                if (facing(sides, size, dx, dy) && currentGameMap->tileExists(x + dx, y + dy))
                    road |= currentGameMap->getTile(x + dx, y + dy)->isRoad();
            if (road) continue;
            if (safeOnly && (scene.bot.rocketTurretRangeBans(at, size, Structure_Refinery, cover.get())
                || scene.bot.siteDangerAt(at, size, Structure_Refinery, danger.get()) > 0)) continue;
            layouts.push_back({at, sides});
        }
    return layouts;
}

bool fitsProspectiveYard(Scene& scene, const Layout& layout, Coord yard, bool autoRoads) {
    const Coord size = getStructureSize(Structure_Refinery), yardSize = getStructureSize(Structure_ConstructionYard);
    if (overlaps(layout.at, size, yard, yardSize)
        || !prospectiveRange(scene.house, yard, layout.at, size)) return false;
    bool cityFrontage = false;
    for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx) {
        if (dx >= 0 && dx < size.x && dy >= 0 && dy < size.y) continue;
        const int x = layout.at.x + dx, y = layout.at.y + dy;
        if (!currentGameMap->tileExists(x, y)) continue;
        const auto* tile = currentGameMap->getTile(x, y);
        const bool covered = contains(yard, yardSize, x, y);
        if (facing(layout.sides, size, dx, dy)) {
            if (covered || tile->isRoad() || (autoRoads && prospectiveRoad(yard, x, y))) return false;
        } else if (!covered && !scene.bot.overlapsReservedStructure(x, y, 1, 1)) {
            cityFrontage |= tile->isRoad() || (!tile->hasAGroundObject() && !tile->hasCityZone()
                && DuneCity::isCityBuildableTerrain(tile->getType()));
        }
    }
    return cityFrontage;
}

int actualReachableLayouts(Scene& scene) {
    int count = 0;
    const Coord size = getStructureSize(Structure_Refinery);
    for (const auto& layout : naturalLayouts(scene, true)) {
        if (!currentGameMap->okayToPlaceStructure(layout.at.x, layout.at.y, size.x, size.y,
                                                 false, &scene.house, true, Structure_Refinery)) continue;
        if (!scene.bot.placeableAmongOwnUnits(layout.at.x, layout.at.y, size.x, size.y, Structure_Refinery)
            || !scene.bot.preservesGroundAccess(Structure_Refinery, layout.at)
            || !scene.bot.reactorClearance(Structure_Refinery, layout.at)) continue;
        bool cityFrontage = false;
        for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx) {
            if ((dx >= 0 && dx < size.x && dy >= 0 && dy < size.y)
                || facing(layout.sides, size, dx, dy)) continue;
            if (!currentGameMap->tileExists(layout.at.x + dx, layout.at.y + dy)) continue;
            const auto* tile = currentGameMap->getTile(layout.at.x + dx, layout.at.y + dy);
            cityFrontage |= tile->isRoad() || (!tile->hasAGroundObject() && !tile->hasCityZone()
                && DuneCity::isCityBuildableTerrain(tile->getType()));
        }
        count += cityFrontage;
    }
    return count;
}

void auditRefinery(Scene& scene, const StructureBase& refinery) {
    const Coord at = refinery.getLocation(), size = refinery.getStructureSize();
    const unsigned sides = sidesAt(at, size);
    require(sides != 0, "The paid refinery has no cardinal harvestable-sand/spice frontage");
    int cityRoads = 0;
    for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx) {
        if (dx >= 0 && dx < size.x && dy >= 0 && dy < size.y) continue;
        if (!currentGameMap->tileExists(at.x + dx, at.y + dy)) continue;
        const bool road = currentGameMap->getTile(at.x + dx, at.y + dy)->isRoad();
        if (facing(sides, size, dx, dy)) require(!road, "The paid refinery paved part of an entire sand-facing strip");
        else cityRoads += road;
    }
    require(cityRoads > 0, "The paid refinery has no real city-side road frontage");
    scene.bot.refreshTacticalDanger();
    require(!scene.bot.rocketTurretRangeBans(at, size, refinery.getItemID()),
            "The paid refinery violated the hard enemy Rocket Turret exclusion");
    require(scene.bot.siteDangerAt(at, size, refinery.getItemID()) == 0,
            "The paid refinery was built under enemy fire");
    SDL_Log("MCV_OPENING_SHORE_REFINERY: x=%d y=%d sides=%u sand_side_roads=0 city_roads=%d rocket_banned=0 fire=0",
            at.x, at.y, sides, cityRoads);
}

void spiceOpening(Scene& scene, double minutes) {
    auto* mcv = scene.worker();
    require(scene.house.getNumItems(Structure_ConstructionYard) == 0, "Spice opening already owns a yard");
    require(scene.house.getNumItems(Structure_Refinery) == 0 && scene.house.getNumItems(Unit_Harvester) == 0,
            "Spice opening already owns refinery income");
    require(scene.bot.lastCalculatedSpice == 0, "Fixture lost the real cold spice-cache boundary");
    require(scene.bot.openingNeedsRefineryShore(), "Live viable spice was mistaken for a cold zero-spice cache");
    require(mcv->canDeploy(), "The original inland MCV is not a legal raw yard footprint");
    require(!scene.bot.openingRefineryReachable(scene.start), "The inland yard unexpectedly reaches a legal shore refinery");
    require(!scene.bot.mcvMayDeployHere(mcv, false), "A spice-needed first MCV was allowed to strand its refinery inland");
    const Coord selected = scene.bot.findMcvPlaceLocation(mcv);
    require(selected.isValid() && scene.bot.openingRefineryReachable(selected),
            "The first-MCV chooser did not offer a real safe shore-access yard");
    require(std::max(std::abs(selected.x - scene.start.x), std::abs(selected.y - scene.start.y)) > 25,
            "The natural inland fixture no longer exercises search beyond the old local window");

    const FixPoint grant = scene.house.getStartingCredits();
    const int builtBefore = scene.house.getNumBuiltStructures();
    const Uint32 end = scene.game.getGameCycleCount() + MILLI2CYCLES(minutes * 60000);
    bool moved = false, deployed = false, queued = false;
    int refineryPrice = 0;
    FixPoint paidProgress = 0;
    while (scene.game.getGameCycleCount() < end) {
        if (auto* travelling = scene.worker()) moved |= travelling->getLocation() != scene.start;
        scene.tick();
        if (!deployed && !scene.worker()) {
            auto* yard = scene.firstYard();
            require(yard != nullptr && moved, "The original MCV did not really travel and become a construction yard");
            require(yard->getLocation() != scene.start, "The first yard silently fell back to the original inland site");
            require(!scene.bot.rocketTurretRangeBans(yard->getLocation(), yard->getStructureSize(), Structure_ConstructionYard)
                && scene.bot.siteDangerAt(yard->getLocation(), yard->getStructureSize(), Structure_ConstructionYard) == 0,
                "The opening yard violated Rocket Turret/fire safety");
            const int available = actualReachableLayouts(scene);
            require(available > 0, "Prospective CY auto-roads self-blocked every actually reachable refinery footprint");
            SDL_Log("MCV_OPENING_SHORE_YARD: start_x=%d start_y=%d x=%d y=%d actual_safe_refinery_sites=%d",
                scene.start.x, scene.start.y, yard->getX(), yard->getY(), available);
            deployed = true;
        }
        for (auto* structure : structureList) {
            if (structure->getOwner() != &scene.house) continue;
            if (structure->getItemID() == Structure_ConstructionYard) {
                const auto* yard = static_cast<const ConstructionYard*>(structure);
                for (const auto& order : yard->getProductionQueue()) if (order.itemID == Structure_Refinery) {
                    queued = true;
                    refineryPrice = order.price;
                }
                if (yard->getCurrentProducedItem() == Structure_Refinery)
                    paidProgress = std::max(paidProgress, yard->getProductionProgressFromStartingCredits());
            } else if (structure->getItemID() == Structure_Refinery) {
                require(deployed && queued && refineryPrice > 0 && paidProgress > 0,
                        "A refinery appeared without ordinary AI queuing and paid production progress");
                require(grant - scene.house.getStartingCredits() >= FixPoint(refineryPrice)
                    && scene.house.getNumBuiltStructures() > builtBefore,
                    "The next refinery was not actually paid for and counted as constructed");
                auditRefinery(scene, *structure);
                SDL_Log("MCV_OPENING_SHORE_PAID: price=%d observed_starting_payment=%d grant_spent=%d",
                    refineryPrice, paidProgress.lround(), (grant - scene.house.getStartingCredits()).lround());
                return;
            }
        }
    }
    require(false, "No paid next refinery was built by the ordinary AI before the bounded opening deadline");
}

void applicabilityNegative(Scene& scene, bool unavailable) {
    // ObjectData is a legitimate starting scenario/mod input. Set this before
    // the first AI action; neither the production policy nor a bypass is changed.
    if (unavailable) scene.game.objectData.data[Structure_Refinery][scene.house.getHouseID()].enabled = false;
    require(scene.house.getNumItems(Structure_ConstructionYard) == 0, "Applicability fixture already owns a yard");
    require(scene.worker()->canDeploy(), "Applicability fixture is not a valid raw first deployment");
    require(!scene.bot.openingNeedsRefineryShore(), unavailable
        ? "A scenario with refinery access disabled still imposed a spice opening"
        : "A genuinely zero-spice tax city still imposed a spice opening");
    require(scene.bot.mcvMayDeployHere(scene.worker(), false),
            "An inapplicable shore rule rejected an otherwise valid first deployment");
    const Uint32 end = scene.game.getGameCycleCount() + MILLI2CYCLES(10000);
    while (scene.worker() && scene.game.getGameCycleCount() < end) scene.tick();
    auto* yard = scene.yardAt(scene.start);
    require(!scene.worker() && yard, "An inapplicable shore rule displaced or prevented a valid first deployment");
    require(actualReachableLayouts(scene) == 0, "The applicability negative accidentally has a reachable shore refinery");
    if (unavailable) require(!yard->isAvailableToBuild(Structure_Refinery), "Scenario refinery restriction did not reach the real yard build list");
    SDL_Log("MCV_OPENING_SHORE_APPLICABILITY: unavailable=%d deployed_at_start=1 reachable_shore=0", int(unavailable));
}

void taxUnderFire(Scene& scene) {
    require(scene.worker()->canDeploy() && !scene.bot.openingNeedsRefineryShore(),
            "Under-fire tax-city fixture is not an otherwise valid inapplicable opening");
    scene.bot.refreshTacticalDanger();
    require(scene.bot.siteDangerAt(scene.start, getStructureSize(Structure_ConstructionYard), Structure_ConstructionYard) > 0,
            "The real enemy Tank never threatened the prospective first yard");
    require(!scene.bot.mcvMayDeployHere(scene.worker(), false),
            "Shore-rule inapplicability bypassed the first yard's don't-build-under-fire rule");
    const Uint32 end = scene.game.getGameCycleCount() + MILLI2CYCLES(3000);
    while (scene.game.getGameCycleCount() < end) scene.tick();
    require(scene.yardAt(scene.start) == nullptr, "The ordinary AI deployed a tax-only first yard under fire");
    if (auto* yard = scene.firstYard()) {
        scene.bot.refreshTacticalDanger();
        require(scene.bot.siteDangerAt(yard->getLocation(), yard->getStructureSize(), Structure_ConstructionYard) == 0,
                "The under-fire first MCV relocated to another threatened yard site");
    } else {
        require(scene.worker() && scene.worker()->getDestination() != scene.start,
                "The under-fire first MCV never received a real relocation order");
    }
    SDL_Log("MCV_OPENING_SHORE_FIRE: spice_needed=0 initial_fire_positive=1 deployed_under_fire=0 ordinary_relocation=1");
}

void expansion(Scene& scene) {
    require(scene.house.getNumItems(Structure_ConstructionYard) == 1, "Expansion fixture needs one real existing yard");
    require(!scene.bot.expansionDefenceReady(), "Expansion fixture unexpectedly completed its advanced defensive core");
    require(actualReachableLayouts(scene) == 0, "Expansion fixture accidentally has refinery shore access");
    require(scene.worker()->canDeploy() && scene.bot.mcvMayDeployHere(scene.worker(), true),
            "Ordinary same-formation expansion inherited the first-yard shore condition");
    const Uint32 end = scene.game.getGameCycleCount() + MILLI2CYCLES(10000);
    while (scene.worker() && scene.game.getGameCycleCount() < end) scene.tick();
    require(!scene.worker() && scene.yardAt(scene.start) && scene.house.getNumItems(Structure_ConstructionYard) == 2,
            "The shore fix changed prompt ordinary same-formation expansion");
    SDL_Log("MCV_OPENING_SHORE_EXPANSION: same_formation=1 advanced_core_ready=0 deployed_at_start=1");
}

void autoRoadCounterexample(Scene& scene) {
    require(scene.worker()->canDeploy(), "The natural auto-road counterexample is not a raw legal MCV footprint");
    const auto layouts = naturalLayouts(scene, true);
    std::vector<Layout> beforeLayouts;
    int before = 0, after = 0;
    for (const auto& layout : layouts) {
        if (fitsProspectiveYard(scene, layout, scene.start, false)) {
            ++before;
            beforeLayouts.push_back(layout);
        }
        after += fitsProspectiveYard(scene, layout, scene.start, true);
    }
    SDL_Log("MCV_OPENING_SHORE_AUTOROAD_SETUP: x=%d y=%d before=%d after=%d",
            scene.start.x, scene.start.y, before, after);
    require(before > 0 && after == 0, "Natural fixture no longer isolates prospective CY auto-road self-blocking");
    require(scene.bot.openingNeedsRefineryShore() && !scene.bot.openingRefineryReachable(scene.start)
        && !scene.bot.mcvMayDeployHere(scene.worker(), false),
        "The first-MCV rule ignored the yard's prospective sand-strip auto-roads");
    // Explicitly labelled manual negative control: players may deploy here, the
    // AI must not. Use MCV::doDeploy, not a planted yard or invented road flags,
    // to prove the engine really causes the predicted failure.
    require(scene.worker()->doDeploy(), "The manual negative control could not exercise real MCV deployment");
    require(scene.yardAt(scene.start) != nullptr, "MCV top-left was offset during the actual deployment");
    int paved = 0;
    const Coord size = getStructureSize(Structure_Refinery);
    for (const auto& layout : beforeLayouts) {
        for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx)
            if (facing(layout.sides, size, dx, dy) && currentGameMap->tileExists(layout.at.x + dx, layout.at.y + dy))
                paved += currentGameMap->getTile(layout.at.x + dx, layout.at.y + dy)->isRoad();
    }
    // The previously recorded layouts still name their original sand sides;
    // reads after deployment must not rediscover only whichever sides survived.
    require(paved > 0 && actualReachableLayouts(scene) == 0,
            "Real CY auto-roads did not exhibit the predicted refinery self-blocking");
    require(scene.bot.findPlaceLocation(Structure_Refinery).isInvalid(),
            "Ordinary placement found a refinery behind the allegedly blocking CY road ring");
    scene.roadsIntact();
    SDL_Log("MCV_OPENING_SHORE_AUTOROAD: fixture=manual_negative_engine_control before=%d after=%d paved_facing_tiles=%d ai_rejected=1",
            before, after, paved);
}

void noSafeShore(Scene& scene) {
    require(scene.bot.openingNeedsRefineryShore(), "Safety case has no genuine spice startup obligation");
    require(scene.worker()->canDeploy(), "Safety case lost its otherwise valid inland MCV footprint");
    scene.bot.refreshTacticalDanger();
    require(!scene.bot.rocketTurretRangeBans(scene.start, getStructureSize(Structure_ConstructionYard), Structure_ConstructionYard)
        && scene.bot.siteDangerAt(scene.start, getStructureSize(Structure_ConstructionYard), Structure_ConstructionYard) == 0,
        "Safety fixture threatens the initial inland MCV instead of only excluding its shore economy");
    const auto physical = naturalLayouts(scene, false), safe = naturalLayouts(scene, true);
    require(!physical.empty() && safe.empty(), "Safety fixture must retain real shore footprints but no safe one");
    int rocketBanned = 0;
    for (const auto& layout : physical)
        rocketBanned += scene.bot.rocketTurretRangeBans(layout.at, getStructureSize(Structure_Refinery), Structure_Refinery);
    require(rocketBanned > 0, "Safety fixture never exercised the hard enemy Rocket Turret exclusion");
    require(!scene.bot.openingRefineryReachable(scene.start)
        && scene.bot.findMcvPlaceLocation(scene.worker()).isInvalid(),
        "No-safe-shore search returned an unsafe site or silently fell back inland");
    const FixPoint credits = scene.house.getStartingCredits();
    const Uint32 end = scene.game.getGameCycleCount() + MILLI2CYCLES(15000);
    while (scene.game.getGameCycleCount() < end) scene.tick();
    require(scene.worker() && scene.house.getNumItems(Structure_ConstructionYard) == 0
        && scene.house.getNumItems(Structure_Refinery) == 0 && scene.house.getStartingCredits() == credits,
        "No-safe-shore opening built unsafely or hid an inland deployment/spend");
    SDL_Log("MCV_OPENING_SHORE_SAFETY: physical_shore_sites=%zu safe_sites=0 rocket_banned=%d deployed=0 grant_unchanged=1",
            physical.size(), rocketBanned);
}

void run(Game& game, double minutes) {
    const char* requested = std::getenv("BALANCE_OPENING_SHORE_CASE");
    require(requested && *requested, "Opening-shore probe needs an explicit fixture case");
    const std::string name(requested);
    const int houseID = std::atoi(std::getenv("BALANCE_HOUSE"));
    auto* house = game.getHouse(houseID);
    QuantBot* bot = nullptr;
    if (house) for (const auto& player : house->getPlayerList())
        if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
    require(house && bot && game.isCitySimEnabled(), "Opening-shore fixture needs its real city QuantBot");
    MCV* mcv = nullptr;
    for (auto* unit : unitList) if (unit->getOwner() == house && unit->getItemID() == Unit_MCV) {
        require(mcv == nullptr, "Opening-shore fixture has more than one starting MCV");
        mcv = static_cast<MCV*>(unit);
    }
    require(mcv != nullptr && minutes > 0 && minutes <= 6, "Invalid opening MCV or bounded duration");
    Scene scene{game, *house, *bot, mcv->getObjectID(), mcv->getLocation(), {}};
    int64_t spice = 0;
    for (int y = 0; y < currentGameMap->getSizeY(); ++y) for (int x = 0; x < currentGameMap->getSizeX(); ++x) {
        const auto* tile = currentGameMap->getTile(x, y);
        if (tile->isRoad()) scene.originalRoads.emplace_back(x, y);
        if (tile->hasSpice()) spice += tile->getSpice().lround();
    }
    require(!scene.originalRoads.empty(), "Fixture lost its unrelated pre-existing road sentinel");
    require((name == "tax-only" || name == "tax-under-fire") ? spice == 0 : spice >= 2250,
            "Authored starting spice does not match this fixture's applicability");
    SDL_Log("MCV_OPENING_SHORE_SETUP: case=%s house=%d natural_spice=%lld original_roads=%zu grant=%d",
            name.c_str(), houseID, static_cast<long long>(spice), scene.originalRoads.size(), house->getStartingCredits().lround());
    if (name == "spice") spiceOpening(scene, minutes);
    else if (name == "tax-only" || name == "refinery-unavailable") applicabilityNegative(scene, name == "refinery-unavailable");
    else if (name == "tax-under-fire") taxUnderFire(scene);
    else if (name == "expansion") expansion(scene);
    else if (name == "auto-road") autoRoadCounterexample(scene);
    else if (name == "no-safe-shore") noSafeShore(scene);
    else require(false, "Unknown opening-shore fixture case");
    scene.roadsIntact();
    SDL_Log("MCV_OPENING_SHORE_PASS: case=%s house=%d cycle=%u", name.c_str(), houseID, game.getGameCycleCount());
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=mcv_opening_shore case=%s cycle=%u outcome=passed",
            name.c_str(), game.getGameCycleCount());
}
} // namespace McvOpeningShoreProbe
