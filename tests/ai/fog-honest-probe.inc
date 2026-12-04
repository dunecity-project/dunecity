// Test executable only: natural tile vision and native QuantBot observation queries.
namespace FogHonestProbe {
using TechProductionProbe::require;
using Json = AgentSeat::Json;

struct World {
    std::unique_ptr<Game> game;
    House* own = nullptr;
    House* enemy = nullptr;
    QuantBot* bot = nullptr;
    UnitBase* scout = nullptr;
    UnitBase* defender = nullptr;
    UnitBase* tracked = nullptr;
    UnitBase* never = nullptr;
    bool fog;

    explicit World(bool fogEnabled) : fog(fogEnabled) {
        require(!currentGame, "Fog worlds cannot share engine globals");
        require(ModManager::instance().setActiveMod("vanilla"), "Fog fixture needs vanilla");
        auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        options.fogOfWar = fog;
        options.startWithExploredMap = !fog;
        options.immortalHumanPlayer = true; // Keep the non-combat ground scout alive without editing vision.
        options.instantBuild = false;
        options.researchLab = false;
        GameInitSettings init("fog-honest.ini", TechProductionProbe::mapText(HOUSE_HARKONNEN), true, options);
        init.randomSeed = 42;
        init.setMultiplePlayersPerHouse(true);
        GameInitSettings::HouseInfo observer(HOUSE_HARKONNEN, 1), opponent(HOUSE_ATREIDES, 2);
        observer.addPlayerInfo({"Fog observer", "qBotHard"});
        observer.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        opponent.addPlayerInfo({"Passive enemy", HUMANPLAYERCLASS});
        init.addHouseInfo(opponent);
        init.addHouseInfo(observer); // Offline INI loading selects the last real human as local.
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        game->bPause = false;
        own = game->getHouse(HOUSE_HARKONNEN);
        enemy = game->getHouse(HOUSE_ATREIDES);
        for (const auto& player : own->getPlayerList())
            if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
        require(bot && !debug, "Fog fixture needs a real bot and normal vision rules");
        require(pLocalHouse == own && game->localHumanImmortalityApplies(),
                "Ground scout needs the fixture's native local-human damage protection");
        // Pause this controller's orders, not unit simulation or fog. Queries below
        // call the unchanged production methods; the scout and tank move normally.
        bot->setRole(AIRole::Off);
        scout = spawn(*own, Unit_MCV, Coord(30, 30));
        defender = spawn(*own, Unit_Quad, Coord(8, 11));
        tracked = spawn(*enemy, Unit_Tank, Coord(30, 31));
        require(bot->ownGroundArmyValue() > 0, "Missing calibrated own combat strength");
    }
    ~World() {
        game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
    }
    UnitBase* spawn(House& house, Uint32 item, Coord at) {
        auto* unit = house.createUnit(item);
        require(unit, "Fog fixture unit creation failed");
        unit->deploy(at);
        unit->doSetAttackMode(HOLD);
        return unit;
    }
    bool sees(const UnitBase& unit) const {
        const auto* tile = currentGameMap->getTile(unit.getLocation());
        return tile && tile->isExploredByTeam(own->getTeamID()) && !tile->isFoggedByTeam(own->getTeamID());
    }
    template<class Predicate> void until(Predicate done, const char* reason) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(90000);
        while (!done() && game->getGameCycleCount() < end) game->updateGameState();
        require(done(), reason);
        require(tracked->getHealth() > 0 && tracked->isActive(), "Tracked tank died or left the map");
    }
    void advance(int milliseconds) {
        const Uint32 end = game->getGameCycleCount() + MILLI2CYCLES(milliseconds);
        while (game->getGameCycleCount() < end) game->updateGameState();
    }
    Json memory(const UnitBase& unit) const {
        Json result = Json::object();
        const auto it = bot->enemySightings.find(unit.getObjectID());
        result["exists"] = it != bot->enemySightings.end();
        if (it != bot->enemySightings.end()) {
            result["value"] = std::to_string(it->second.value);
            result["cycle"] = int(it->second.cycle);
        }
        return result;
    }
    Json sample(const char* phase, UnitBase& unit) {
        const auto* tile = currentGameMap->getTile(unit.getLocation());
        Json row = Json::object();
        row["phase"] = phase;
        row["fog"] = fog;
        row["cycle"] = int(game->getGameCycleCount());
        row["unit"] = int(unit.getObjectID());
        row["at"] = Json::Array{unit.getX(), unit.getY()};
        row["health"] = unit.getHealth().lround();
        row["object_visible"] = unit.isVisible(own->getTeamID());
        row["explored"] = tile->isExploredByTeam(own->getTeamID());
        row["fogged"] = tile->isFoggedByTeam(own->getTeamID());
        row["own_value"] = std::to_string(bot->ownGroundArmyValue());
        row["outnumbered"] = bot->outnumberedByObservedArmy();
        row["memory_before"] = memory(unit);
        bot->updateEnemySightings();
        row["memory_after"] = memory(unit);
        const auto planned = bot->surveyArmy(&unit);
        const auto automatic = bot->surveyArmy(nullptr);
        row["planned_front"] = Json::Array{planned.frontAnchor.x, planned.frontAnchor.y};
        row["automatic_front"] = Json::Array{automatic.frontAnchor.x, automatic.frontAnchor.y};
        row["planned_uses_current_position"] = planned.frontAnchor == unit.getLocation();
        row["automatic_uses_current_position"] = automatic.frontAnchor == unit.getLocation();
        row["hostile_units"] = planned.hostileFront.units;
        row["hostile_power"] = std::to_string(planned.hostileFront.ground);
        SDL_Log("FOG_HONEST_CASE: %s", row.dump().c_str());
        return row;
    }
};

void diagnose(bool fog) {
    World world(fog);
    world.until([&] { return world.sees(*world.tracked); }, "Scout did not naturally reveal the tracked enemy");
    const auto seen = world.sample("seen", *world.tracked);
    require(world.bot->outnumberedByObservedArmy(), "Calibration did not expose the full visible enemy");
    require(world.bot->surveyArmy(world.tracked).frontAnchor == world.tracked->getLocation()
            && seen.at("hostile_units").integer() == 1,
            "Visible enemy did not enter both production survey paths");
    world.scout->doMove2Pos(38, 30, true);
    world.until([&] { return world.scout->getLocation() == Coord(38, 30); }, "Scout did not move away naturally");
    world.tracked->doMove2Pos(29, 30, true);
    world.until([&] { return world.tracked->getLocation() == Coord(29, 30)
        && (!fog || !world.sees(*world.tracked)); }, "Seen enemy did not naturally enter old fog");
    if (fog) require(currentGameMap->getTile(world.tracked->getLocation())->isExploredByTeam(world.own->getTeamID()),
                     "Old-fog control was never explored");
    world.sample("seen_then_fogged", *world.tracked);
    // Labelled scenario input: change hidden HP without writing any vision state.
    world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
    world.advance(1000);
    world.sample("hidden_health_halved", *world.tracked);
    world.tracked->doMove2Pos(18, 30, true);
    world.until([&] { return world.tracked->getLocation() == Coord(18, 30); }, "Tracked enemy did not reach unexplored ground");
    if (fog) require(!currentGameMap->getTile(world.tracked->getLocation())->isExploredByTeam(world.own->getTeamID()),
                     "Unexplored tracked-enemy control was already seen");
    world.sample("seen_then_unexplored", *world.tracked);
    const Coord neverAt(18, 16);
    if (fog) require(!currentGameMap->getTile(neverAt)->isExploredByTeam(world.own->getTeamID()),
                     "Never-seen spawn was already explored");
    world.never = world.spawn(*world.enemy, Unit_Tank, neverAt);
    world.advance(1000);
    if (fog) require(!world.sees(*world.never), "Never-seen enemy became observed");
    world.sample("never_seen", *world.never);
    world.advance(ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    if (fog) require(!world.sees(*world.tracked) && !world.sees(*world.never), "Memory-age control regained sight");
    world.sample("after_memory_age", *world.tracked);
    world.sample("never_seen_after_memory_age", *world.never);
}

void run(const std::string& mode) {
    require(mode == "diagnose", "Unknown fog observation probe mode");
    diagnose(true);
    diagnose(false);
    SDL_Log("FOG_HONEST_PASS: mode=%s", mode.c_str());
}
} // namespace FogHonestProbe
