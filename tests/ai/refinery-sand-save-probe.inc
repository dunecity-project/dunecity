#include <players/CityPlacementPolicy.h>
#include <dunecity/RefineryPlacement.h>

// Stefan, 2026-11-30: "place BY THE FUCKING SAND". Exact private save, real AI continuation.
// The unchanged-save arm injects nothing; the separate labelled positive fixture sets up terrain/material.
namespace RefinerySandSave {

bool refinery(int item) {
    return item == Structure_Refinery || item == Structure_Doublefinery || item == Structure_Worfinery;
}

bool sand(int x, int y) {
    if (!currentGameMap->tileExists(x, y)) return false;
    const Tile* tile = currentGameMap->getTile(x, y);
    return !tile->hasAStructure() && !tile->hasCityZone() && !tile->isRoad()
        && (tile->isSand() || tile->isDunes() || tile->hasSpice());
}

const QuantBot* bot(const House* house) {
    for (const auto& player : house->getPlayerList())
        if (const auto* candidate = dynamic_cast<const QuantBot*>(player.get())) return candidate;
    return nullptr;
}

// Independent exhaustive origin walk: never ask findPlaceLocation for its verdict.
// The engine answers footprint/build reach; literal sides/roads below and the
// point safety/access predicates answer the remaining constraints.
int enumerate(Game& game, QuantBot& quantBot, const House& house, const char* phase,
              Coord ownPlan = Coord::Invalid()) {
    const Coord size = getStructureSize(Structure_Refinery);
    int legal = 0, terrain = 0, units = 0, noSand = 0, roaded = 0, reserved = 0;
    int rocket = 0, fire = 0, access = 0, frontage = 0, loss = 0, reactor = 0, plots = 0;
    quantBot.refreshTacticalDanger();
    const auto danger = quantBot.buildingSiteDanger(), cover = quantBot.rocketTurretCover();
    auto overlaps = [](int x, int y, int w, int h, int bx, int by, int bw, int bh) {
        return x < bx + bw && bx < x + w && y < by + bh && by < y + h;
    };
    for (int x = 0; x + size.x <= currentGameMap->getSizeX(); ++x)
        for (int y = 0; y + size.y <= currentGameMap->getSizeY(); ++y) {
            if (!currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, &house, true, Structure_Refinery)) {
                ++terrain; continue;
            }
            if (!quantBot.placeableAmongOwnUnits(x, y, size.x, size.y, Structure_Refinery)) { ++units; continue; }
            unsigned sides = 0;
            for (int dx = 0; dx < size.x; ++dx) {
                if (sand(x + dx, y - 1)) sides |= 1;
                if (sand(x + dx, y + size.y)) sides |= 2;
            }
            for (int dy = 0; dy < size.y; ++dy) {
                if (sand(x - 1, y + dy)) sides |= 4;
                if (sand(x + size.x, y + dy)) sides |= 8;
            }
            if (!sides) { ++noSand; continue; }
            auto sandSide = [&](int dx, int dy) {
                return ((sides & 1) && dy == -1) || ((sides & 2) && dy == size.y)
                    || ((sides & 4) && dx == -1) || ((sides & 8) && dx == size.x);
            };
            bool road = false, citySide = false;
            for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx) {
                if (dx >= 0 && dx < size.x && dy >= 0 && dy < size.y) continue;
                if (!currentGameMap->tileExists(x + dx, y + dy)) continue;
                const Tile* tile = currentGameMap->getTile(x + dx, y + dy);
                if (sandSide(dx, dy)) road |= tile->isRoad();
                else citySide |= !quantBot.overlapsReservedStructure(x + dx, y + dy, 1, 1)
                    && (tile->isRoad() || (!tile->hasAGroundObject() && !tile->hasCityZone()
                        && DuneCity::isCityBuildableTerrain(tile->getType())
                        && !RefineryPlacement::sandFrontageAt(*currentGameMap, x + dx, y + dy)));
            }
            if (road) { ++roaded; continue; }
            bool taken = false, productionPlot = false;
            for (const auto& entry : quantBot.plannedStructures()) {
                const auto& plan = entry.second;
                if (plan.location == ownPlan) continue;
                const Coord span = getStructureSize(plan.item);
                if (overlaps(x, y, size.x, size.y, plan.location.x, plan.location.y, span.x, span.y)) taken = true;
                // This candidate's desert side cannot be promised to a later building.
                for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx)
                    if (sandSide(dx, dy) && overlaps(x + dx, y + dy, 1, 1,
                            plan.location.x, plan.location.y, span.x, span.y)) taken = true;
            }
            if (taken) { ++reserved; continue; }
            for (const auto& plot : quantBot.cityProductionPlots) {
                if (plot.item == Structure_Refinery) continue;
                const Coord span = getStructureSize(plot.item);
                productionPlot |= overlaps(x, y, size.x, size.y, plot.location.x - 1, plot.location.y - 1,
                    span.x + 2, span.y + 2);
            }
            if (game.isCitySimEnabled() && productionPlot) { ++plots; continue; }
            const Coord at(x, y);
            if (quantBot.rocketTurretRangeBans(at, size, Structure_Refinery, cover.get())) { ++rocket; continue; }
            if (quantBot.siteDangerAt(at, size, Structure_Refinery, danger.get()) > 0) { ++fire; continue; }
            if (quantBot.nearRecentStructureLoss(x, y, size.x, size.y)) { ++loss; continue; }
            if (!quantBot.reactorClearance(Structure_Refinery, at)) { ++reactor; continue; }
            if (!quantBot.preservesGroundAccess(Structure_Refinery, at)) { ++access; continue; }
            const auto roadImpact = CityPlacementPolicy::assessRoadsOnMap(
                currentGameMap->getSizeX(), currentGameMap->getSizeY(), x, y, size.x, size.y, false,
                [&](int tx, int ty) { return currentGameMap->tileExists(tx, ty)
                    && currentGameMap->getTile(tx, ty)->isRoadConnection(); },
                [&](int tx, int ty) {
                    const Tile* tile = currentGameMap->getTile(tx, ty);
                    return tile && !tile->hasAGroundObject() && DuneCity::isCityBuildableTerrain(tile->getType());
                });
            if (game.isCitySimEnabled() && !roadImpact.preservesConnections) { ++roaded; continue; }
            if (game.isCitySimEnabled() && !citySide) { ++frontage; continue; }
            ++legal;
        }
    SDL_Log("REFINERY_SAND_ENUM: %s", AITelemetry::Record().set("house", house.getHouseID()).set("phase", phase)
        .set("cycle", game.getGameCycleCount()).set("legal", legal).set("terrain_or_reach", terrain)
        .set("occupied", units).set("no_sand", noSand).set("sand_side_road", roaded).set("reserved", reserved)
        .set("production_plot", plots).set("rocket_range", rocket).set("under_fire", fire)
        .set("recent_loss", loss).set("reactor", reactor).set("ground_access", access).set("city_frontage", frontage).json().c_str());
    return legal;
}

void site(Game& game, const StructureBase& building, bool loaded, const char* marker = "REFINERY_SAND_SITE") {
    const Coord at = building.getLocation(), size = building.getStructureSize();
    int sandGap = 1000000, spiceGap = 1000000, roads = 0, sandSideRoads = 0, sandTiles = 0;
    unsigned sides = 0;
    for (int x = 0; x < currentGameMap->getSizeX(); ++x)
        for (int y = 0; y < currentGameMap->getSizeY(); ++y) {
            const Tile* tile = currentGameMap->getTile(x, y);
            const int dx = std::max({0, at.x - x, x - (at.x + size.x - 1)});
            const int dy = std::max({0, at.y - y, y - (at.y + size.y - 1)});
            const int gap = dx + dy - 1; // touching sides have zero intervening tiles; a corner does not.
            if (sand(x, y)) sandGap = std::min(sandGap, gap);
            if (tile->hasSpice()) spiceGap = std::min(spiceGap, gap);
        }
    for (int dx = 0; dx < size.x; ++dx) {
        if (sand(at.x + dx, at.y - 1)) { sides |= 1; ++sandTiles; }
        if (sand(at.x + dx, at.y + size.y)) { sides |= 2; ++sandTiles; }
    }
    for (int dy = 0; dy < size.y; ++dy) {
        if (sand(at.x - 1, at.y + dy)) { sides |= 4; ++sandTiles; }
        if (sand(at.x + size.x, at.y + dy)) { sides |= 8; ++sandTiles; }
    }
    for (int dy = -1; dy <= size.y; ++dy) for (int dx = -1; dx <= size.x; ++dx) {
        if (dx >= 0 && dx < size.x && dy >= 0 && dy < size.y) continue;
        if (!currentGameMap->tileExists(at.x + dx, at.y + dy)) continue;
        if (!currentGameMap->getTile(at.x + dx, at.y + dy)->isRoad()) continue;
        ++roads;
        if (((sides & 1) && dy == -1) || ((sides & 2) && dy == size.y)
            || ((sides & 4) && dx == -1) || ((sides & 8) && dx == size.x)) ++sandSideRoads;
    }
    auto* quantBot = const_cast<QuantBot*>(bot(building.getOwner()));
    quantBot->refreshTacticalDanger();
    const int threat = quantBot->siteDangerAt(at, size, building.getItemID());
    const bool rocketBanned = quantBot->rocketTurretRangeBans(at, size, building.getItemID());
    SDL_Log("%s: %s", marker, AITelemetry::Record().set("loaded", loaded).set("house", building.getOwner()->getHouseID())
        .set("object", building.getObjectID()).set("item", building.getItemID()).set("x", at.x).set("y", at.y)
        .set("w", size.x).set("h", size.y).set("sand_gap", sandGap).set("spice_gap", spiceGap)
        .set("sand_tiles", sandTiles).set("sand_sides", int(sides)).set("roads", roads)
        .set("site_threat", threat).set("rocket_banned", rocketBanned)
        .set("sand_side_roads", sandSideRoads).set("cycle", game.getGameCycleCount()).json().c_str());
}

// Separate positive fixture, never the unchanged-save continuation: give Rebels
// one legal desert frontage and paid finished material, then let its ordinary
// QuantBot placement path find the site and the engine build it.
void prepareRebelPositive(Game& game) {
    House* house = game.getHouse(7);
    auto* quantBot = house ? const_cast<QuantBot*>(bot(house)) : nullptr;
    ConstructionYard* yard = nullptr;
    for (auto* structure : structureList)
        if (structure->getOwner() == house && structure->getItemID() == Structure_ConstructionYard) {
            auto* candidate = static_cast<ConstructionYard*>(structure);
            while (candidate->getProductionQueueSize()) candidate->doCancelItem(candidate->getCurrentProducedItem());
            if (!yard) yard = candidate;
        }
    if (!quantBot || !yard) throw std::runtime_error("Rebels positive fixture needs its real AI and yard");
    quantBot->plans.clear(); quantBot->reservedStructures.clear(); quantBot->builderPlaceLocations.clear();
    quantBot->clearPlacementCache();
    const Coord size = getStructureSize(Structure_Refinery);
    bool edge = false;
    std::vector<Uint32> terrain(size.x + 2);
    for (int x = 1; x + size.x < currentGameMap->getSizeX() && !edge; ++x)
        for (int y = 1; y + size.y < currentGameMap->getSizeY() && !edge; ++y) {
            const Coord at(x, y);
            if (!quantBot->placeableAmongOwnUnits(x, y, size.x, size.y, Structure_Refinery)
                || quantBot->siteDangerAt(at, size, Structure_Refinery) > 0
                || quantBot->rocketTurretRangeBans(at, size, Structure_Refinery)) continue;
            bool clear = true;
            for (int dx = -1; dx <= size.x; ++dx) {
                const Tile* tile = currentGameMap->getTile(x + dx, y - 1);
                if (tile->hasAGroundObject() || tile->hasCityZone() || tile->isRoad()) { clear = false; break; }
                terrain[dx + 1] = tile->getType();
            }
            if (!clear) continue;
            for (int dx = -1; dx <= size.x; ++dx) currentGameMap->getTile(x + dx, y - 1)->setType(Terrain_Sand);
            if (enumerate(game, *quantBot, *house, "positive_given_edge") > 0) edge = true;
            else for (int dx = -1; dx <= size.x; ++dx)
                currentGameMap->getTile(x + dx, y - 1)->setType(terrain[dx + 1]);
        }
    if (!edge) throw std::runtime_error("Could not give Rebels a legal safe sand edge");
    yard->upgrading = false;
    yard->doProduceItem(Structure_Refinery);
    if (yard->getCurrentProducedItem() != Structure_Refinery) throw std::runtime_error("Rebels refinery order refused");
    const FixPoint price = yard->getProductionQueue().front().price;
    house->startingCredits += 5000 - price.lround();
    yard->productionProgress = price;
    yard->productionProgressFromStartingCredits = price;
    yard->setWaitingToPlace();
    SDL_Log("REFINERY_SAND_POSITIVE: house=7 fixture=1 paid_material=%d", price.lround());
}

void run(Game& game, int minutes) {
    const bool positive = std::getenv("BALANCE_REFINERY_SAND_POSITIVE") != nullptr;
    if (positive) prepareRebelPositive(game);
    std::set<Uint32> known;
    std::set<Uint32> readyAudited;
    std::set<Uint32> built;
    std::set<Uint64> selfBlockReported;
    struct WatchedEdge { Coord at, size; unsigned sides; };
    std::map<Uint64, WatchedEdge> watchedEdges;
    std::array<int, NUM_HOUSES> added{};
    auto check = [&](bool loaded) {
        for (const auto* structure : structureList) {
            if (positive && (!structure->getOwner() || structure->getOwner()->getHouseID() != 7)) continue;
            if (structure->getItemID() == Structure_ConstructionYard && structure->getOwner()
                && bot(structure->getOwner())) {
                const auto* yard = static_cast<const ConstructionYard*>(structure);
                for (const auto& entry : yard->getProductionQueue()) {
                    if (!entry.reservationID || entry.reservationFailed || !refinery(entry.itemID)) continue;
                    const Coord at(entry.plotX, entry.plotY), size = getStructureSize(entry.itemID);
                    const Uint64 key = (Uint64(yard->getObjectID()) << 32) | entry.reservationID;
                    auto watched = watchedEdges.find(key);
                    if (watched == watchedEdges.end()) {
                        unsigned sides = 0;
                        for (int dx = 0; dx < size.x; ++dx) {
                            if (sand(at.x + dx, at.y - 1)) sides |= 1;
                            if (sand(at.x + dx, at.y + size.y)) sides |= 2;
                        }
                        for (int dy = 0; dy < size.y; ++dy) {
                            if (sand(at.x - 1, at.y + dy)) sides |= 4;
                            if (sand(at.x + size.x, at.y + dy)) sides |= 8;
                        }
                        if (!sides) continue; // inherited inland plan: the AI must drop/replan it.
                        watched = watchedEdges.emplace(key, WatchedEdge{at, size, sides}).first;
                    }
                    const auto& edge = watched->second;
                    int roads = 0;
                    for (int dy = -1; dy <= edge.size.y; ++dy) for (int dx = -1; dx <= edge.size.x; ++dx) {
                        const bool side = ((edge.sides & 1) && dy == -1) || ((edge.sides & 2) && dy == edge.size.y)
                            || ((edge.sides & 4) && dx == -1) || ((edge.sides & 8) && dx == edge.size.x);
                        if (side && currentGameMap->tileExists(edge.at.x + dx, edge.at.y + dy)
                            && currentGameMap->getTile(edge.at.x + dx, edge.at.y + dy)->isRoad()) ++roads;
                    }
                    if (roads && selfBlockReported.insert(key).second)
                        SDL_Log("REFINERY_SAND_SELF_BLOCK: house=%d reservation=%u roads=%d cycle=%u",
                            yard->getOwner()->getHouseID(), entry.reservationID, roads, game.getGameCycleCount());
                }
                const bool ready = refinery(yard->getCurrentProducedItem())
                    && (yard->isWaitingToPlace() || yard->isAwaitingReservedPlacement());
                if (ready && readyAudited.insert(yard->getObjectID()).second) {
                    const auto& queue = yard->getProductionQueue();
                    const Coord ownPlan = !queue.empty() && queue.front().reservationID
                        ? Coord(queue.front().plotX, queue.front().plotY) : Coord::Invalid();
                    enumerate(game, *const_cast<QuantBot*>(bot(yard->getOwner())), *yard->getOwner(), "ready", ownPlan);
                } else if (!ready) readyAudited.erase(yard->getObjectID());
            }
            if (!refinery(structure->getItemID()) || !structure->getOwner() || !bot(structure->getOwner())
                || structure->getHealth() <= 0 || !known.insert(structure->getObjectID()).second) continue;
            site(game, *structure, loaded);
            if (!loaded) { ++added[structure->getOwner()->getHouseID()]; built.insert(structure->getObjectID()); }
        }
    };
    check(true);
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(minutes * 60000);
    while (!game.finished && game.getGameCycleCount() < end) {
        game.updateGameState();
        check(false);
    }
    for (const auto* structure : structureList)
        if (built.count(structure->getObjectID())) site(game, *structure, false, "REFINERY_SAND_FINAL");
    for (int h = 0; h < NUM_HOUSES; ++h)
        if (const House* house = game.getHouse(h); house && bot(house) && (!positive || h == 7)) {
            // Only after the measured continuation: expose a zero-activation
            // house's actual safe-sand-site/funding state, without ordering one.
            auto* quantBot = const_cast<QuantBot*>(bot(house));
            const int legal = enumerate(game, *quantBot, *house, "finished");
            SDL_Log("REFINERY_SAND_HOUSE: house=%d added=%d legal_sites=%d credits=%d cycle=%u",
                h, added[h], legal, house->getCredits(), game.getGameCycleCount());
        }
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=refinery_sand_save",
        game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
} // namespace RefinerySandSave
