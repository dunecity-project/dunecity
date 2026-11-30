// Stefan, 2026-11-30: "place BY THE FUCKING SAND". Exact private save, real AI continuation.
// No orders, placements, resources or AI configuration are injected by this probe.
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

void site(Game& game, const StructureBase& building, bool loaded) {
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
    SDL_Log("REFINERY_SAND_SITE: %s", AITelemetry::Record().set("loaded", loaded).set("house", building.getOwner()->getHouseID())
        .set("object", building.getObjectID()).set("item", building.getItemID()).set("x", at.x).set("y", at.y)
        .set("w", size.x).set("h", size.y).set("sand_gap", sandGap).set("spice_gap", spiceGap)
        .set("sand_tiles", sandTiles).set("sand_sides", int(sides)).set("roads", roads)
        .set("site_threat", threat).set("rocket_banned", rocketBanned)
        .set("sand_side_roads", sandSideRoads).set("cycle", game.getGameCycleCount()).json().c_str());
}

void run(Game& game, int minutes) {
    std::set<Uint32> known;
    std::array<int, NUM_HOUSES> added{};
    auto check = [&](bool loaded) {
        for (const auto* structure : structureList) {
            if (!refinery(structure->getItemID()) || !structure->getOwner() || !bot(structure->getOwner())
                || structure->getHealth() <= 0 || !known.insert(structure->getObjectID()).second) continue;
            site(game, *structure, loaded);
            if (!loaded) ++added[structure->getOwner()->getHouseID()];
        }
    };
    check(true);
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(minutes * 60000);
    while (!game.finished && game.getGameCycleCount() < end) {
        game.updateGameState();
        check(false);
    }
    for (int h = 0; h < NUM_HOUSES; ++h)
        if (const House* house = game.getHouse(h); house && bot(house)) {
            // Only after the measured continuation: expose a zero-activation
            // house's actual safe-sand-site/funding state, without ordering one.
            auto* quantBot = const_cast<QuantBot*>(bot(house));
            quantBot->clearPlacementCache();
            const Coord nextSite = quantBot->findPlaceLocation(Structure_Refinery);
            SDL_Log("REFINERY_SAND_HOUSE: house=%d added=%d safe_edge=%d site_x=%d site_y=%d credits=%d cycle=%u",
                h, added[h], int(nextSite.isValid()), nextSite.x, nextSite.y, house->getCredits(), game.getGameCycleCount());
        }
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=refinery_sand_save",
        game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
} // namespace RefinerySandSave
