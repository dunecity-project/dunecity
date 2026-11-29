// AiPlanBuilding (Stefan, 2026-11-29: "the AI should use planning mode for constructing buildings"),
// through the real build pass and the real Construction Yard, from one saved fixture: a QuantBot yard
// with an empty queue and money, Stefan's plan rules and no concrete.
//  - Switch off: the yard orders its building, keeps the site itself (reservedStructures) and places
//    the finished building there, as before.
//  - Switch on: the same building is planned on the same site through the human's plan executor
//    (CMD_BUILDER_RESERVE_PLACEMENT). A spectator checkpoint carries the plan record; a disk load
//    adopts the plan again. AiPlanBuildingAhead 1 orders nothing behind it, 2 plans the next building.
//  - A second yard's finished Residential zone and Road, sited on the plot before it was planned, take
//    it when nothing protects the plan (control) and keep off it with the switch on; so does the
//    house's road builder (manageCityBuilding).
//  - The yard builds the plan on its plot by itself, and the AI reports it built.
namespace PlanBuildingProbe {

const StructureBase* structureAt(const House* house, Uint32 item, Coord at) {
    for(const StructureBase* structure : structureList)
        if(structure->getOwner() == house && structure->getItemID() == item && structure->getLocation() == at)
            return structure;
    return nullptr;
}

/// Any structure of the house covering a tile of the footprint.
const StructureBase* structureOver(const House* house, Coord at, Coord size) {
    for(const StructureBase* structure : structureList) {
        if(structure->getOwner() != house) continue;
        const Coord location = structure->getLocation(), span = structure->getStructureSize();
        if(PlacementReservation::overlaps({at.x, at.y, size.x, size.y}, {location.x, location.y, span.x, span.y}))
            return structure;
    }
    return nullptr;
}

bool roadOver(Coord at, Coord size) {
    for(int dy = 0; dy < size.y; ++dy)
        for(int dx = 0; dx < size.x; ++dx)
            if(currentGameMap->getTile(at.x + dx, at.y + dy)->isRoad()) return true;
    return false;
}

} // namespace PlanBuildingProbe

void runPlanBuildingProbe(std::unique_ptr<Game>& game) {
    using namespace PlanBuildingProbe;
    auto require = [](bool ok, const std::string& why) {
        if(!ok) { SDL_Log("PLAN_BUILDING_FAIL: %s", why.c_str()); throw std::runtime_error(why); }
    };
    require(game->isCitySimEnabled(), "Run the plan-building fixture with the Dune City mod");
    {
        const auto& options = game->getGameInitSettings().getGameOptions();
        require(options.planBuildingSites && options.retryPlannedPlacement && options.sharedYardQueue
            && !options.concreteRequired, "The fixture plays Stefan's plan rules without concrete");
    }
    QuantBot* bot = nullptr;
    ConstructionYard* yard = nullptr;
    for(auto* building : structureList) if(building->getItemID() == Structure_ConstructionYard && !yard)
        for(const auto& player : building->getOwner()->getPlayerList())
            if(auto* candidate = dynamic_cast<QuantBot*>(player.get())) {
                bot = candidate; yard = static_cast<ConstructionYard*>(building); break;
            }
    require(bot && yard && bot->getHouse()->isAI(), "Missing an AI-only QuantBot construction yard");
    const Uint32 yardID = yard->getObjectID();
    House* house = const_cast<House*>(bot->getHouse());
    const int houseID = house->getHouseID();
    while(yard->getProductionQueueSize()) yard->doCancelItem(yard->getCurrentProducedItem());
    yard->upgrading = false;
    house->addCredits(20000);
    const std::string fixturePath = "plan-building-fixture.sav";
    require(game->saveGame(fixturePath), "Cannot save the plan-building fixture");

    auto reload = [&](const std::string& path) {
        game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
        game = std::make_unique<Game>(); currentGame = game.get();
        game->bReplay = true; game->initGame(GameInitSettings(path)); game->bReplay = false;
        game->initializeGameLoop(); game->bPause = false;
        yard = dynamic_cast<ConstructionYard*>(game->getObjectManager().getObject(yardID));
        require(yard && yard->getItemID() == Structure_ConstructionYard, "A reload lost the fixture yard");
        bot = nullptr;
        for(const auto& player : yard->getOwner()->getPlayerList())
            if(auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
        require(bot, "A reload lost the yard's QuantBot");
        house = const_cast<House*>(bot->getHouse());
    };
    auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
    config->force.aiPlanBuildingStaleSeconds = 60;
    auto configure = [&](bool on, int ahead) {
        config->force.aiPlanBuilding = on;
        config->force.aiPlanBuildingAhead = ahead;
        bot->configOverride = config;
        bot->clearPlacementCache();
    };
    auto planOf = [&](Coord at) -> const QuantBot::PlanRecord* {
        const auto it = bot->plans.find({at.x, at.y});
        return it == bot->plans.end() ? nullptr : &it->second;
    };

    // Off: an ordinary order, the yard keeps its own site and places the building there itself.
    reload(fixturePath);
    configure(false, 2);
    require(!bot->planBuildingActive() && bot->yardOrderSlots(yard) == 1, "Switch off: planning is active");
    bot->build(0);
    require(yard->getProductionQueueSize() == 1, "Switch off: the yard did not order exactly one building");
    const ProductionQueueItem offOrder = yard->getProductionQueue().front();
    const Uint32 item = offOrder.itemID;
    require(isStructure(item) && item != Structure_Road && item != Structure_Slab1 && item != Structure_Slab4,
        "The fixture's first order is not a building");
    require(offOrder.reservationID == 0 && bot->plans.empty() && ConstructionYard::reservedFootprints(house).empty(),
        "Switch off: the order is a plan");
    const auto kept = bot->reservedStructures.find(yardID);
    require(kept != bot->reservedStructures.end() && kept->second.item == item && kept->second.location.isValid(),
        "Switch off: the yard did not keep the site of its order");
    const Coord site = kept->second.location, size = getStructureSize(item);
    yard->productionProgress = yard->getCurrentProductionPrice();
    require(yard->isWaitingToPlace(), "Switch off: the finished building does not wait for the AI to place it");
    bot->build(0);
    require(structureAt(house, item, site) != nullptr, "Switch off: the AI did not place its building on its site");
    SDL_Log("PLAN_BUILDING_OFF: house=%d yard=%u item=%u x=%d y=%d", houseID, yardID, item, site.x, site.y);

    // On: the same building is planned on the same site; the yard keeps no site of its own.
    reload(fixturePath);
    configure(true, 1);
    require(bot->planBuildingActive(), "Switch on: planning is not active in this custom game");
    const Uint32 plannedAt = game->getGameCycleCount();
    bot->build(0);
    require(yard->getProductionQueueSize() == 1, "Switch on: the yard did not order exactly one building");
    const ProductionQueueItem onOrder = yard->getProductionQueue().front();
    const Coord plot(onOrder.plotX, onOrder.plotY);
    require(onOrder.itemID == item && onOrder.reservationID != 0 && !onOrder.reservationFailed,
        "Switch on: the building was not planned");
    require(plot == site, "Switch on: the plan is not on the site the placement rules chose");
    const QuantBot::PlanRecord* record = planOf(plot);
    require(record && record->item == item && record->yard == yardID && record->planned == plannedAt
        && record->staleSince == 0, "Switch on: the plan was not recorded");
    const size_t planCount = bot->plans.size();
    require(!bot->reservedStructures.count(yardID) && bot->builderPlaceLocations[yardID].empty(),
        "Switch on: the yard kept its own site as well as the plan");
    require(bot->overlapsReservedStructure(plot.x, plot.y, size.x, size.y) && bot->onPlannedSite(plot),
        "Switch on: the house's own searches do not see the plan");

    // A spectator checkpoint carries the plan record and the order times exactly.
    {
        const size_t ordered = bot->orderedBuildings.size();
        const bool yardOrdered = bot->orderedBuildings.count(yardID) != 0;
        const auto checkpoint = game->saveObserverRuntime();
        bot->plans.clear();
        bot->orderedBuildings[yardID] = {item, 1};
        game->loadObserverRuntime(checkpoint);
        record = planOf(plot);
        require(bot->plans.size() == planCount && record && record->item == item && record->yard == yardID
            && record->planned == plannedAt && record->staleSince == 0, "A spectator checkpoint lost the plan");
        require(bot->orderedBuildings.size() == ordered && (bot->orderedBuildings.count(yardID) != 0) == yardOrdered,
            "A spectator checkpoint lost the order times");
    }

    // A disk save keeps the plan (the engine's reservation); the AI adopts it again after the load.
    const std::string plannedPath = "plan-building-planned.sav";
    require(game->saveGame(plannedPath), "Cannot save the planned fixture");
    reload(plannedPath);
    configure(true, 1);
    require(bot->plans.empty(), "A disk load kept the AI's plan records");
    require(yard->getProductionQueueSize() == 1 && yard->getProductionQueue().front().reservationID != 0
        && Coord(yard->getProductionQueue().front().plotX, yard->getProductionQueue().front().plotY) == plot,
        "The save lost the plan");
    require(bot->yardOrderSlots(yard) == 1, "AiPlanBuildingAhead 1: the planning yard gets a second slot");
    bot->build(0);
    record = planOf(plot);
    require(record && record->item == item && record->yard == yardID && record->planned == game->getGameCycleCount(),
        "After a disk load the AI did not adopt its plan");
    require(yard->getProductionQueueSize() == 1, "AiPlanBuildingAhead 1: the yard ordered behind its plan");

    // AiPlanBuildingAhead 2: the yard chooses its next building while the first is built. Behind its plan
    // it only plans: no ordinary order, and no upgrade (which would stop the planned building; before that
    // was refused, the AI's pick here at game start was the yard upgrade). Whether a second building is
    // wanted is the AI's choice; one made is a plan clear of the first.
    configure(true, 2);
    require(bot->yardOrderSlots(yard) == 2, "AiPlanBuildingAhead 2: the planning yard gets no second slot");
    bot->build(0);
    require(!yard->isUpgrading(), "AiPlanBuildingAhead 2: the yard upgraded behind its plan");
    require(yard->getProductionQueueSize() <= 2 && yard->getProductionQueue().front().reservationID == onOrder.reservationID,
        "AiPlanBuildingAhead 2: the yard's plan was disturbed or it ordered past its slots");
    for(const auto& entry : yard->getProductionQueue())
        require(entry.reservationID != 0 && planOf(Coord(entry.plotX, entry.plotY))
            && planOf(Coord(entry.plotX, entry.plotY))->item == entry.itemID,
            "AiPlanBuildingAhead 2: an ordinary order behind the plan");
    Uint32 aheadItem = 0;
    Coord aheadPlot = Coord::Invalid(), aheadSize(0, 0);
    if(yard->getProductionQueueSize() == 2) {
        const ProductionQueueItem& ahead = yard->getProductionQueue().back();
        aheadItem = ahead.itemID;
        aheadPlot = Coord(ahead.plotX, ahead.plotY);
        aheadSize = getStructureSize(ahead.itemID);
        require(!PlacementReservation::overlaps({aheadPlot.x, aheadPlot.y, aheadSize.x, aheadSize.y},
            {plot.x, plot.y, size.x, size.y}), "AiPlanBuildingAhead 2: the next plan overlaps the first");
    }
    bot->build(0);
    require(!yard->isUpgrading() && yard->getProductionQueueSize() <= 2,
        "AiPlanBuildingAhead 2: the yard upgraded or planned past its slots");

    // The contest: a zone site over the plot and a road tile on it, chosen as if before the plan, and a
    // second yard (clear of both plans) to hold them finished.
    configure(true, 1);
    const Uint32 zone = Structure_ZoneResidential;
    const Coord zoneSize = getStructureSize(zone);
    auto zoneSiteOk = [&](Coord at) {
        return currentGameMap->okayToPlaceStructure(at.x, at.y, zoneSize.x, zoneSize.y, false, house, false, zone)
            && !PlacementReservation::overlaps({at.x, at.y, zoneSize.x, zoneSize.y},
                {aheadPlot.x, aheadPlot.y, aheadSize.x, aheadSize.y});
    };
    Coord zoneSite = Coord::Invalid();
    if(size.x >= zoneSize.x && size.y >= zoneSize.y && zoneSiteOk(plot)) zoneSite = plot;
    for(int y = plot.y - zoneSize.y + 1; y < plot.y + size.y && zoneSite.isInvalid(); ++y)
        for(int x = plot.x - zoneSize.x + 1; x < plot.x + size.x && zoneSite.isInvalid(); ++x)
            if(currentGameMap->tileExists(x, y) && zoneSiteOk(Coord(x, y))) zoneSite = Coord(x, y);
    require(zoneSite.isValid(), "No Residential zone site over the planned plot");
    Coord roadTile = Coord::Invalid();
    std::string roadTiles;
    for(int dy = 0; dy < size.y && roadTile.isInvalid(); ++dy)
        for(int dx = 0; dx < size.x && roadTile.isInvalid(); ++dx) {
            const Coord at(plot.x + dx, plot.y + dy);
            const Tile* tile = currentGameMap->getTile(at);
            const bool legal = currentGameMap->okayToPlaceStructure(at.x, at.y, 1, 1, false, house, false, Structure_Road);
            roadTiles += " (" + std::to_string(at.x) + "," + std::to_string(at.y) + ") legal=" + std::to_string(legal)
                + " connection=" + std::to_string(tile->isRoadConnection()) + " blocked=" + std::to_string(tile->isBlocked())
                + " rock=" + std::to_string(tile->isRock()) + " type=" + std::to_string(tile->getType());
            if(legal && !tile->isRoadConnection()) roadTile = at;
        }
    require(roadTile.isValid(), "No road tile on the planned plot:" + roadTiles);
    Coord secondSite = Coord::Invalid();
    const Coord home = yard->getLocation();
    auto clearOf = [](Coord at, Coord span, Coord other, Coord otherSpan) {
        return !PlacementReservation::overlaps({at.x - 1, at.y - 1, span.x + 2, span.y + 2},
            {other.x, other.y, otherSpan.x, otherSpan.y});
    };
    for(int r = 2; r <= 14 && secondSite.isInvalid(); ++r)
        for(int dy = -r; dy <= r && secondSite.isInvalid(); ++dy)
            for(int dx = -r; dx <= r && secondSite.isInvalid(); ++dx) {
                if(std::max(std::abs(dx), std::abs(dy)) != r) continue;
                const Coord at(home.x + dx, home.y + dy);
                if(!currentGameMap->tileExists(at.x, at.y) || !currentGameMap->tileExists(at.x + 1, at.y + 1)) continue;
                bool free = true;
                for(int ty = 0; ty < 2; ++ty)
                    for(int tx = 0; tx < 2; ++tx) {
                        const Tile* tile = currentGameMap->getTile(at.x + tx, at.y + ty);
                        free = free && !tile->hasAGroundObject() && !tile->hasCityZone() && !tile->isRoad();
                    }
                if(free && currentGameMap->okayToPlaceStructure(at.x, at.y, 2, 2, false, nullptr, false, Structure_ConstructionYard)
                   && clearOf(at, {2, 2}, plot, size) && clearOf(at, {2, 2}, aheadPlot, aheadSize)
                   && clearOf(at, {2, 2}, zoneSite, zoneSize)) secondSite = at;
            }
    require(secondSite.isValid(), "No site for the second yard");
    auto* second = dynamic_cast<ConstructionYard*>(house->placeStructure(NONE_ID, Structure_ConstructionYard,
        secondSite.x, secondSite.y, true, true));
    require(second != nullptr, "Could not place the second yard");
    const Uint32 secondID = second->getObjectID();
    second->upgrading = false;
    auto stock = [&](ConstructionYard* builder) {
        for(const Uint32 extra : {zone, Uint32(Structure_Road)})
            if(!builder->getBuildItem(extra))
                builder->buildList.push_back(BuildItem(extra, game->objectData.data[extra][houseID].price));
    };
    stock(second);
    const std::string contestPath = "plan-building-contest.sav";
    require(game->saveGame(contestPath), "Cannot save the contest fixture");

    // One real build pass with the second yard's finished item sited on the plot before the plan.
    auto contest = [&](bool protect, Uint32 what, Coord at) {
        reload(contestPath);
        configure(protect, 1);
        second = dynamic_cast<ConstructionYard*>(game->getObjectManager().getObject(secondID));
        require(second && second->getProductionQueueSize() == 0, "The save lost the second yard");
        stock(second);
        second->doProduceItem(what, false);
        require(second->getCurrentProducedItem() == what, "The second yard did not take the contest order");
        second->productionProgress = second->getCurrentProductionPrice();
        require(second->isWaitingToPlace(), "The contest item is not finished");
        bot->builderPlaceLocations[secondID] = {at};
        bot->build(0);
        require(yard->getProductionQueue().front().reservationID != 0
            && Coord(yard->getProductionQueue().front().plotX, yard->getProductionQueue().front().plotY) == plot,
            "The contest disturbed the plan");
    };
    contest(false, zone, zoneSite);
    require(structureAt(house, zone, zoneSite) != nullptr,
        "Control: with nothing protecting the plan the zone did not take its site");
    contest(true, zone, zoneSite);
    require(structureOver(house, plot, size) == nullptr, "Switch on: a zone took the planned plot");
    contest(false, Structure_Road, roadTile);
    require(currentGameMap->getTile(roadTile)->isRoad(),
        "Control: with nothing protecting the plan the road did not take its tile");
    contest(true, Structure_Road, roadTile);
    require(!roadOver(plot, size), "Switch on: a road took the planned plot");

    // The house's road builder (CMD_CITY_TOOL roads) keeps off the plot too.
    reload(contestPath);
    auto cityRoads = [&](bool protect) {
        configure(protect, 1);
        auto& commands = game->getCommandManager();
        commands.bReadOnly = false;
        commands.timeslot.clear();
        bot->manageCityBuilding();
        std::pair<int, int> roads{0, 0};
        for(const auto& [cycle, slot] : commands.timeslot)
            for(const auto& command : slot) {
                const auto parameter = command.getParameter();
                if(command.getCommandID() != CMD_CITY_TOOL || parameter.size() < 3
                   || parameter[2] != static_cast<Uint32>(DuneCity::CityTool_Road)) continue;
                ++roads.second;
                if(PlacementReservation::overlaps({int(parameter[0]), int(parameter[1]), 1, 1},
                        {plot.x, plot.y, size.x, size.y})) ++roads.first;
            }
        commands.timeslot.clear();
        return roads;
    };
    const auto cityControl = cityRoads(false);
    const auto cityOn = cityRoads(true);
    require(cityOn.first == 0, "Switch on: the house's road builder laid road on the planned plot");

    // The yard builds the plan on its plot by itself; the AI reports it built and lets the record go.
    reload(contestPath);
    configure(true, 2);
    bot->build(0);
    require(planOf(plot) && (aheadItem == 0 || planOf(aheadPlot)), "The AI did not adopt its plans after the load");
    yard->productionProgress = yard->getCurrentProductionPrice();
    require(yard->getCurrentProducedItem() == item && yard->isAwaitingReservedPlacement() && !yard->isWaitingToPlace(),
        "The finished plan does not wait for the yard to place it");
    bool built = false;
    for(Uint32 cycle = 0; cycle < MILLI2CYCLES(30000) && !built; ++cycle) {
        game->updateGameState();
        built = structureAt(house, item, plot) != nullptr;
    }
    require(built, "The yard did not build the plan on its plot");
    bot->build(0);
    require(!planOf(plot), "The built plan is still recorded");
    SDL_Log("PLAN_BUILDING_PASS: house=%d yard=%u item=%u x=%d y=%d ahead_item=%u ahead_x=%d ahead_y=%d "
        "zone_x=%d zone_y=%d road_x=%d road_y=%d city_roads_control=%d/%d city_roads_on=%d/%d",
        houseID, yardID, item, plot.x, plot.y, aheadItem, aheadPlot.x, aheadPlot.y, zoneSite.x, zoneSite.y,
        roadTile.x, roadTile.y, cityControl.first, cityControl.second, cityOn.first, cityOn.second);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=plan_building outcome=passed");
}
