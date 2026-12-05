#include <filesystem>
#include <units/Harvester.h>

void runHumanHarvesterStopProbe() {
    auto require = TechProductionProbe::require;
    for (int arm = 0; arm < 3; ++arm) {
        require(!currentGame && ModManager::instance().setActiveMod("vanilla"), "Stop fixture could not activate vanilla");
        auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        options.fogOfWar = false; options.startWithExploredMap = true;
        options.researchLab = false; options.instantBuild = false;
        auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
        map.replace(map.find("012=") + 4 + 10, 5, "~~~~~");
        const bool hasHuman = arm != 1;
        GameInitSettings init("human-harvester-stop.ini", map, true, options);
        init.randomSeed = 42; init.setHouseID(hasHuman ? HOUSE_HARKONNEN : HOUSE_ATREIDES);
        GameInitSettings::HouseInfo own(HOUSE_HARKONNEN, 1), enemy(HOUSE_ATREIDES, 2);
        if (arm != 2) own.addPlayerInfo({"Stopped AI partner", "qBotHard"});
        if (hasHuman) own.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        enemy.addPlayerInfo({hasHuman ? "Passive opponent" : settings.general.playerName, HUMANPLAYERCLASS});
        init.addHouseInfo(enemy); init.addHouseInfo(own);
        std::unique_ptr<Game> game;
        auto close = [&] { game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr; };
        auto boot = [&](const GameInitSettings& setup) {
            game = std::make_unique<Game>(); currentGame = game.get(); game->bReplay = true;
            game->initGame(setup); game->bReplay = false; game->initializeGameLoop(); game->bPause = false;
            auto* owner = game->getHouse(HOUSE_HARKONNEN);
            for (const auto& player : owner->getPlayerList())
                if (auto* bot = dynamic_cast<QuantBot*>(player.get())) bot->setRole(AIRole::Off);
            return owner;
        };
        auto advance = [&](int ms) {
            const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(ms);
            while (game->getGameCycleCount() < end) game->updateGameState();
        };
        auto* owner = boot(init);
        auto* partner = arm == 0 ? dynamic_cast<QuantBot*>(owner->getPlayerList().front().get()) : nullptr;
        Player* issuer = nullptr;
        for (const auto& player : owner->getPlayerList())
            if ((dynamic_cast<HumanPlayer*>(player.get()) != nullptr) == hasHuman) issuer = player.get();
        auto* worker = static_cast<Harvester*>(owner->createUnit(Unit_Harvester));
        require(issuer && worker, "Stop fixture lost its actual issuer or native worker");
        worker->deploy(Coord(10, 12));
        const Uint32 id = worker->getObjectID();
        if (arm == 0) {
            require(partner, "Mixed house lost its native AI partner");
            const auto leases = partner->manualUnitOrders;
            const Coord goal = worker->getDestination();
            const auto mode = worker->getAttackMode();
            Command(issuer->getPlayerID(), CMD_UNIT_MOVE2POS, id, 14, 12, 2).executeCommand();
            require(partner->manualUnitOrders == leases && !partner->humanControls(worker)
                && worker->getDestination() == goal && worker->getAttackMode() == mode,
                "Rejected Human input took the unit away from the AI partner");
        }
        if (hasHuman) {
            Command(issuer->getPlayerID(), CMD_UNIT_MOVE2POS, id, 14, 12, 1).executeCommand();
            const Uint32 limit = game->getGameCycleCount() + MILLI2CYCLES(10000);
            while (!worker->isMoving() && game->getGameCycleCount() < limit) game->updateGameState();
            require(worker->isMoving(), "Human Stop control never entered real ground movement");
        }
        if (arm == 0) {
            require(partner->humanControls(worker), "Accepted Human movement never reserved its unit");
            const auto leases = partner->manualUnitOrders;
            const Coord goal = worker->getDestination();
            Command(issuer->getPlayerID(), CMD_UNIT_SETMODE, id, Uint32(ATTACKMODE_MAX)).executeCommand();
            require(partner->manualUnitOrders == leases && worker->getDestination() == goal,
                "Rejected Human input refreshed a lease or replaced the accepted move");
        }
        Command(issuer->getPlayerID(), CMD_UNIT_SETMODE, id, STOP).executeCommand();
        require(worker->getAttackMode() == STOP, "Accepted Stop did not reach the native harvester");
        const Coord stoppedAt = worker->getDestination();
        advance(3000);
        require(hasHuman ? worker->getAttackMode() == STOP && worker->getLocation() == stoppedAt
                         : worker->getAttackMode() == HARVEST && worker->getAmountOfSpice() > 0,
            "Human Stop was overridden or AI-only native harvesting no longer resumed");
        if (arm == 0) {
            const auto save = std::filesystem::absolute("human-harvester-stop.dls").string();
            require(game->saveGame(save), "Native stopped-worker save failed");
            close(); owner = boot(GameInitSettings(save));
            worker = dynamic_cast<Harvester*>(game->getObjectManager().getObject(id));
            require(worker && worker->getAttackMode() == STOP && worker->wasForced(), "Save lost the explicit Human Stop");
            advance(3000);
            require(worker->getAttackMode() == STOP && worker->getLocation() == stoppedAt, "Loading resumed a Human-stopped worker");
            for (const auto& player : owner->getPlayerList())
                if (dynamic_cast<HumanPlayer*>(player.get())) issuer = player.get();
            Command(issuer->getPlayerID(), CMD_UNIT_SETMODE, id, HARVEST).executeCommand();
            advance(3000);
            require(worker->getAttackMode() == HARVEST && worker->getAmountOfSpice() > 0, "A new Human Harvest order could not resume work");
        }
        SDL_Log("HUMAN_HARVESTER_STOP_CASE: %s", arm == 0
            ? "mixed: rejected orders preserve leases; Stop survives save; Human Harvest resumes"
            : arm == 1 ? "AI-only: native harvesting resumes" : "Human-only: stopped on spice");
        close();
    }
    SDL_Log("HUMAN_HARVESTER_STOP_PASS: mixed_stop_and_save human_only_preserved ai_only_resumed human_restart");
}
