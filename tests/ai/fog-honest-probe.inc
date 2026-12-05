// Test executable only: natural tile vision and native QuantBot observation queries.
namespace FogHonestProbe {
using TechProductionProbe::require;
using Json = AgentSeat::Json;

struct Fixture {
    std::unique_ptr<Game> game;
    Fixture() = default;
    explicit Fixture(const GameInitSettings& init) { start(init); }
    void start(const GameInitSettings& init) {
        require(!currentGame, "Native fixtures cannot share engine globals");
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        game->bPause = false;
    }
    ~Fixture() {
        game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
    }
};

UnitBase* spawn(House& house, Uint32 item, Coord at) {
    auto* unit = house.createUnit(item);
    require(unit, "Fog fixture unit creation failed");
    unit->deploy(at);
    unit->doSetAttackMode(HOLD);
    return unit;
}

struct World : Fixture {
    House* own = nullptr;
    House* enemy = nullptr;
    QuantBot* bot = nullptr;
    UnitBase* scout = nullptr;
    UnitBase* defender = nullptr;
    UnitBase* tracked = nullptr;
    UnitBase* never = nullptr;
    bool fog;
    bool honest;

    explicit World(bool fogEnabled, bool enabled = false) : fog(fogEnabled), honest(enabled) {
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
        start(init);
        own = game->getHouse(HOUSE_HARKONNEN);
        enemy = game->getHouse(HOUSE_ATREIDES);
        for (const auto& player : own->getPlayerList())
            if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
        require(bot && !debug, "Fog fixture needs a real bot and normal vision rules");
        require(pLocalHouse == own && game->localHumanImmortalityApplies(),
                "Ground scout needs the fixture's native local-human damage protection");
        auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
        config->force.fogHonestSightings = honest;
        bot->configOverride = config;
        // Pause this controller's orders, not unit simulation or fog. Queries below
        // call the unchanged production methods; the scout and tank move normally.
        bot->setRole(AIRole::Off);
        scout = spawn(*own, Unit_MCV, Coord(30, 30));
        defender = spawn(*own, Unit_Quad, Coord(8, 11));
        tracked = spawn(*enemy, Unit_Tank, Coord(30, 31));
        require(bot->ownGroundArmyValue() > 0, "Missing calibrated own combat strength");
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
    std::optional<QuantBot::Sighting> sighting(const UnitBase& unit) const {
        if (honest && fog) {
            const auto& contacts = bot->knownEnemyKnowledge().contacts;
            const auto it = contacts.find(unit.getObjectID());
            if (it != contacts.end() && it->second.groundFighter)
                return QuantBot::Sighting{it->second.value, it->second.observed};
            return std::nullopt;
        }
        const auto it = bot->enemySightings.find(unit.getObjectID());
        return it == bot->enemySightings.end() ? std::nullopt : std::optional<QuantBot::Sighting>(it->second);
    }
    size_t memoryCount() const {
        if (!honest || !fog) return bot->enemySightings.size();
        const auto& contacts = bot->knownEnemyKnowledge().contacts;
        return std::count_if(contacts.begin(), contacts.end(), [](const auto& entry) { return entry.second.groundFighter; });
    }
    Json memory(const UnitBase& unit) const {
        Json result = Json::object();
        const auto found = sighting(unit);
        result["exists"] = bool(found);
        if (found) {
            result["value"] = std::to_string(found->value);
            result["cycle"] = int(found->cycle);
        }
        return result;
    }
    Json sample(const char* phase, UnitBase& unit) {
        const auto* tile = currentGameMap->getTile(unit.getLocation());
        Json row = Json::object();
        row["phase"] = phase;
        row["fog"] = fog;
        row["fog_honest_switch"] = honest;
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
        if (honest && fog && !sees(*tracked) && (!never || !sees(*never))) {
            require(!bot->outnumberedByObservedArmy(), "Unseen enemies entered observed-army strength");
            require(!planned.frontObserved && !automatic.frontObserved,
                    "Unseen current position entered a survey front fallback");
            require(planned.hostileFront.units == 0 && planned.hostileFront.ground == 0,
                    "Unseen enemies entered hostile-front population");
        }
        SDL_Log("FOG_HONEST_CASE: %s", row.dump().c_str());
        return row;
    }
};

std::uint64_t diagnose(bool fog, bool enabled = false) {
    World world(fog, enabled);
    world.until([&] { return world.sees(*world.tracked); }, "Scout did not naturally reveal the tracked enemy");
    const auto seen = world.sample("seen", *world.tracked);
    require(world.bot->outnumberedByObservedArmy(), "Calibration did not expose the full visible enemy");
    require(world.bot->surveyArmy(world.tracked).frontAnchor == world.tracked->getLocation()
            && seen.at("hostile_units").integer() == 1,
            "Visible enemy did not enter both production survey paths");
    const auto remembered = world.sighting(*world.tracked).value();
    const auto frozenMemory = [&] {
        if (!enabled || !fog) return;
        const auto found = world.sighting(*world.tracked);
        require(found && found->value == remembered.value && found->cycle == remembered.cycle,
                "Unseen movement/health refreshed the remembered observation");
    };
    world.scout->doMove2Pos(38, 30, true);
    world.until([&] { return world.scout->getLocation() == Coord(38, 30); }, "Scout did not move away naturally");
    world.tracked->doMove2Pos(29, 30, true);
    world.until([&] { return world.tracked->getLocation() == Coord(29, 30)
        && (!fog || !world.sees(*world.tracked)); }, "Seen enemy did not naturally enter old fog");
    if (fog) require(currentGameMap->getTile(world.tracked->getLocation())->isExploredByTeam(world.own->getTeamID()),
                     "Old-fog control was never explored");
    world.sample("seen_then_fogged", *world.tracked);
    frozenMemory();
    // Labelled scenario input: change hidden HP without writing any vision state.
    world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
    world.advance(1000);
    world.sample("hidden_health_halved", *world.tracked);
    frozenMemory();
    world.tracked->doMove2Pos(18, 30, true);
    world.until([&] { return world.tracked->getLocation() == Coord(18, 30); }, "Tracked enemy did not reach unexplored ground");
    if (fog) require(!currentGameMap->getTile(world.tracked->getLocation())->isExploredByTeam(world.own->getTeamID()),
                     "Unexplored tracked-enemy control was already seen");
    world.sample("seen_then_unexplored", *world.tracked);
    frozenMemory();
    const Coord neverAt(18, 16);
    if (fog) require(!currentGameMap->getTile(neverAt)->isExploredByTeam(world.own->getTeamID()),
                     "Never-seen spawn was already explored");
    world.never = spawn(*world.enemy, Unit_Tank, neverAt);
    world.advance(1000);
    if (fog) require(!world.sees(*world.never), "Never-seen enemy became observed");
    world.sample("never_seen", *world.never);
    frozenMemory();
    if (enabled && fog) require(!world.sighting(*world.never), "Never-seen enemy entered remembered sightings");
    world.advance(ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    if (fog) require(!world.sees(*world.tracked) && !world.sees(*world.never), "Memory-age control regained sight");
    world.sample("after_memory_age", *world.tracked);
    world.sample("never_seen_after_memory_age", *world.never);
    if (enabled && fog) require(world.memoryCount() == 0, "Unseen memory did not age out at the native deadline");
    world.scout->doMove2Pos(20, 30, true);
    world.until([&] { return world.sees(*world.tracked); }, "Scout did not naturally reacquire the enemy");
    const auto reacquired = world.sample("reacquired", *world.tracked);
    require(world.sighting(*world.tracked)->value < remembered.value,
            "Legitimate reacquisition did not observe the changed health");
    if (enabled && fog) {
        require(world.sighting(*world.tracked)->cycle > remembered.cycle,
                "Legitimate reacquisition did not refresh time");
        require(reacquired.at("hostile_units").integer() == 1 && !world.sighting(*world.never),
                "Reacquisition also revealed the still-unseen enemy");
    }
    return ProbeDigest::deep(*world.game);
}

void edgeCases(bool enabled) {
    World world(true, enabled);
    world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
    const Coord neverAt(18, 16);
    require(!currentGameMap->getTile(neverAt)->isExploredByTeam(world.own->getTeamID()),
            "Cold-start enemy tile was already explored");
    world.never = spawn(*world.enemy, Unit_Tank, neverAt);
    const auto cold = world.sample("early_unexplored", *world.never);
    if (enabled) {
        require(!world.bot->outnumberedByObservedArmy() && !world.sighting(*world.never),
                "Unexplored tiles were treated as seen before the fog clock aged");
        require(world.bot->surveyArmy(world.never).frontAnchor == world.tracked->getLocation()
                && cold.at("hostile_units").integer() == 1,
                "Cold-start survey included an unobserved enemy");
    }
    auto* aircraft = spawn(*world.enemy, Unit_Ornithopter, Coord(61, 30));
    aircraft->doMove2Pos(63, 30, true);
    world.until([&] { return !currentGameMap->tileExists(aircraft->getLocation()); },
                "Native aircraft did not circle beyond its valid edge destination");
    require(aircraft->isActive() && aircraft->getHealth() > 0, "Off-map aircraft was not active");
    const auto survey = world.bot->surveyArmy(aircraft);
    Json row = Json::object();
    row["phase"] = "off_map_aircraft";
    row["fog_honest_switch"] = enabled;
    row["at"] = Json::Array{aircraft->getX(), aircraft->getY()};
    row["object_visible"] = aircraft->isVisible(world.own->getTeamID());
    row["front"] = Json::Array{survey.frontAnchor.x, survey.frontAnchor.y};
    row["hostile_air_power"] = std::to_string(survey.hostileFront.air);
    if (enabled) require(survey.frontAnchor != aircraft->getLocation() && survey.hostileFront.air == 0,
                          "Off-map aircraft was counted as currently observed");
    SDL_Log("FOG_HONEST_CASE: %s", row.dump().c_str());
}

RushWaveDefenceProbe::Result mirror(const char* playerClass, HOUSETYPE seat, bool swapped,
                                   bool fog, bool enabled, int seconds) {
    auto& logger = AITelemetry::log();
    const auto previousPath = logger.path();
    const auto previousSize = std::filesystem::exists(previousPath) ? std::filesystem::file_size(previousPath) : 0;
    auto result = RushWaveDefenceProbe::play(playerClass, seat, swapped, seconds, "medium", 0,
                                           false, 400, true, true, 125, fog, enabled);
    logger.stream.flush();
    std::ifstream input(logger.path());
    input.seekg(std::streamoff(logger.path() == previousPath ? previousSize : 0));
    Json denials = Json::object();
    int events = 0, rejected = 0;
    std::string line;
    while (std::getline(input, line)) {
        const auto event = Json::parse(line);
        if (!event.has("event") || event.at("event").text() != "fog_honest_sightings"
            || event.at("house").integer() != result.row.at("house").integer()) continue;
        const auto& data = event.at("data");
        const auto site = data.at("site").text();
        const int count = data.at("rejected").integer();
        denials[site] = (denials.has(site) ? denials.at(site).integer() : 0) + count;
        rejected += count;
        ++events;
    }
    result.row["phase"] = "mirror";
    result.row["denial_events"] = events;
    result.row["rejected_observations"] = rejected;
    result.row["denials_by_site"] = std::move(denials);
    if (!fog || !enabled) require(rejected == 0, "Fog honesty activated with the switch or fog off");
    SDL_Log("FOG_HONEST_CASE: %s", result.row.dump().c_str());
    return result;
}

void scope() {
    for (const char* playerClass : {"qBotMedium", "qBotHard", "qBotBrutal"})
        for (const auto seat : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            const bool swapped = seat == HOUSE_ATREIDES;
            const auto off = mirror(playerClass, seat, swapped, false, false, 420);
            const auto on = mirror(playerClass, seat, swapped, false, true, 420);
            require(off.digest == on.digest, "Fog-OFF game changed with FogHonestSightings enabled");
            Json row = Json::object();
            row["phase"] = "fog_off_digest";
            row["class"] = playerClass;
            row["seat_house"] = int(seat);
            row["swapped"] = swapped;
            row["off_digest"] = std::to_string(off.digest);
            row["on_digest"] = std::to_string(on.digest);
            SDL_Log("FOG_HONEST_CASE: %s", row.dump().c_str());
        }
}

void run(const std::string& cases) {
    const auto split = cases.find(':');
    const auto mode = cases.substr(0, split);
    if (mode == "diagnose") {
        diagnose(true);
        diagnose(false);
    } else if (mode == "assert") {
        diagnose(true);
        diagnose(true, true);
        const auto off = diagnose(false);
        const auto on = diagnose(false, true);
        require(off == on, "Fog-OFF query world changed with the switch enabled");
        Json row = Json::object();
        row["phase"] = "fog_off_query_digest";
        row["off_digest"] = std::to_string(off);
        row["on_digest"] = std::to_string(on);
        SDL_Log("FOG_HONEST_CASE: %s", row.dump().c_str());
        edgeCases(false);
        edgeCases(true);
    } else if (mode == "scope") {
        scope();
    } else {
        require(mode == "baseline" || mode == "treated", "Unknown fog observation probe mode");
        const auto difficulty = split == std::string::npos ? "hard" : cases.substr(split + 1);
        require(difficulty == "medium" || difficulty == "hard" || difficulty == "brutal",
                "Unknown fog mirror difficulty");
        const std::string playerClass = "qBot" + std::string(difficulty == "medium" ? "Medium"
                                                          : difficulty == "brutal" ? "Brutal" : "Hard");
        for (const auto seat : {HOUSE_HARKONNEN, HOUSE_ATREIDES})
            for (const bool swapped : {false, true})
                mirror(playerClass.c_str(), seat, swapped, true, mode == "treated", 1800);
    }
    SDL_Log("FOG_HONEST_PASS: mode=%s", cases.c_str());
}
} // namespace FogHonestProbe
