// Native Stage 1 consumers only; later HUNT, raid and aircraft roots are not claimed here.
#include <players/QuantBotKnowledge.h>
#include <units/InfantryBase.h>
#include <chrono>
#include <tuple>

namespace TeamKnowledgeProbe {
using FogHonestProbe::World;
using Contact = QuantBotKnowledge::Contact;
using Json = AgentSeat::Json;

void require(bool ok, const char* reason) {
    if (!ok) {
        SDL_Log("TEAM_KNOWLEDGE_FAIL: %s", reason);
        throw std::runtime_error(reason);
    }
}

void advance(Game& game, int milliseconds) {
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(milliseconds);
    while (game.getGameCycleCount() < end) game.updateGameState();
}

template<class Predicate> void until(Game& game, Predicate done, const char* reason) {
    const Uint32 end = game.getGameCycleCount() + MILLI2CYCLES(90000);
    while (!done() && game.getGameCycleCount() < end) game.updateGameState();
    require(done(), reason);
}

void move(Game& game, UnitBase& unit, Coord at) {
    unit.doMove2Pos(at.x, at.y, true);
    until(game, [&] { return unit.getLocation() == at; }, "Ground scout/mobile did not complete its native move");
}

bool tileSeen(Coord at, int team) {
    const auto* tile = currentGameMap->getTile(at);
    return tile && tile->isExploredByTeam(team) && !tile->isFoggedByTeam(team);
}

bool footprintSeen(const Contact& contact, int team) {
    for (int y = 0; y < contact.size.y; ++y)
        for (int x = 0; x < contact.size.x; ++x)
            if (!tileSeen(contact.location + Coord(x, y), team)) return false;
    return true;
}

StructureBase* place(House& owner, Uint32 item, Coord at) {
    auto* structure = owner.placeStructure(NONE_ID, item, at.x, at.y, true, true);
    require(structure && structure->getLocation() == at, "Native knowledge fixture structure placement failed");
    return structure;
}

void configure(QuantBot& bot, bool enabled) {
    auto config = std::make_shared<QuantBotConfig>(bot.botConfig());
    config->force.fogHonestSightings = enabled;
    bot.configOverride = config;
    // Only controller decisions are paused. Unit movement, visibility, combat,
    // destruction, capture and the fog clock continue through Game cycles.
    bot.setRole(AIRole::Off);
}

QuantBot* botFor(House& house) {
    for (const auto& player : house.getPlayerList())
        if (auto* bot = dynamic_cast<QuantBot*>(player.get())) return bot;
    throw std::runtime_error("Knowledge fixture has no registered QuantBot");
}

using Orders = std::vector<std::tuple<Uint32, Coord, Uint32, int>>;
Orders humanOrders() {
    Orders result;
    for (const auto* unit : unitList) {
        bool human = false;
        for (const auto& player : unit->getOwner()->getPlayerList())
            human |= dynamic_cast<const HumanPlayer*>(player.get()) != nullptr;
        if (human) result.emplace_back(unit->getObjectID(), unit->getDestination(),
                                      unit->target.getObjectID(), int(unit->attackMode));
    }
    return result;
}

struct Coverage {
    int tactical, site, rockets, siteRockets;
};

Coverage coverage(QuantBot& bot, Coord at) {
    const auto site = bot.buildingSiteDanger();
    const auto rockets = bot.rocketTurretCover();
    require(site && rockets, "Native site/rocket consumers returned no game grids");
    return {bot.dangerAt(at), bot.siteDangerAt(at, Coord(1, 1), Structure_WindTrap, site.get()),
            rockets->rocketCover(at, Coord(1, 1)), site->rocketCover(at, Coord(1, 1))};
}

void expect(const Coverage& actual, int tactical, int site, int rockets) {
    require(actual.tactical == tactical, "Tactical danger stamped the wrong observed/remembered attackers");
    require(actual.site == site, "Building-site danger lost a Gun/mobile threat or retained Rocket fire");
    require(actual.rockets == rockets && actual.siteRockets == rockets,
            "Native Rocket coverage omitted or invented overlapping turrets");
}

void refresh(Game& game, QuantBot& bot, int milliseconds = 2100) {
    // Respect the production two-second tactical refresh cadence; never write a cache epoch.
    advance(game, milliseconds);
    const auto orders = humanOrders();
    bot.updateEnemySightings();
    bot.refreshTacticalDanger();
    bot.buildingSiteDanger();
    bot.rocketTurretCover();
    require(humanOrders() == orders, "Knowledge consumers changed a human-controlled unit's orders");
}

const Contact& contact(const QuantBotKnowledge::Team& view, Uint32 id) {
    const auto found = view.contacts.find(id);
    require(found != view.contacts.end(), "A legitimate observation disappeared from the team ledger");
    return found->second;
}

bool sameObservation(const Contact& a, const Contact& b) {
    return a.id == b.id && a.item == b.item && a.owner == b.owner && a.location == b.location
        && a.size == b.size && a.value == b.value && a.health == b.health && a.maxHealth == b.maxHealth
        && a.range == b.range && a.observed == b.observed && a.structure == b.structure
        && a.armed == b.armed && a.groundFighter == b.groundFighter;
}

void frozen(const QuantBotKnowledge::Team& view, const Contact& observed) {
    const auto& remembered = contact(view, observed.id);
    require(!remembered.current && sameObservation(remembered, observed),
            "Hidden position, HP, death or capture refreshed/erased a frozen contact");
}

void report(const char* phase, Game& game, QuantBot& bot, Coord at) {
    const auto values = coverage(bot, at);
    Json row = Json::object();
    row["phase"] = phase;
    row["cycle"] = int(game.getGameCycleCount());
    row["at"] = Json::Array{at.x, at.y};
    row["honest_active"] = bot.honestEnemyKnowledgeActive();
    row["tactical"] = values.tactical;
    row["site"] = values.site;
    row["rocket_cover"] = values.rockets;
    int fresh = 0, remembered = 0, stale = 0;
    if (const auto* view = game.getQuantBotKnowledge().find(bot.getHouse()->getTeamID())) {
        row["seen"] = int(view->seen);
        row["rejected"] = int(view->rejected);
        for (const auto& [id, known] : view->contacts) {
            if (!QuantBotKnowledge::recent(known, game.getGameCycleCount())) ++stale;
            else if (known.armed) (known.current ? fresh : remembered)++;
        }
    }
    row["fresh_threats"] = fresh;
    row["remembered_threats"] = remembered;
    row["stale_locations"] = stale;
    row["army_memory_value"] = std::to_string(bot.enemyThreatEstimate());
    SDL_Log("TEAM_KNOWLEDGE_CASE: %s", row.dump().c_str());
}

void coverageAndLifetime() {
    World world(true, true);
    require(world.bot->honestEnemyKnowledgeActive(), "Flag-ON fog path did not activate");
    const int team = world.own->getTeamID();
    auto* firstRocket = place(*world.enemy, Structure_RocketTurret, Coord(29, 31));
    auto* secondRocket = place(*world.enemy, Structure_RocketTurret, Coord(31, 31));
    auto* gun = place(*world.enemy, Structure_GunTurret, Coord(30, 32));
    const std::array<Uint32, 3> buildings{firstRocket->getObjectID(), secondRocket->getObjectID(), gun->getObjectID()};
    const Coord overlap(30, 31), neverAt(18, 16), movedAt(18, 30);
    auto* hiddenRocket = place(*world.enemy, Structure_RocketTurret, Coord(17, 16));
    auto* hiddenRocket2 = place(*world.enemy, Structure_RocketTurret, Coord(19, 16));
    auto* hiddenGun = place(*world.enemy, Structure_GunTurret, Coord(18, 17));
    world.never = world.spawn(*world.enemy, Unit_Tank, Coord(18, 18));
    const std::array<Uint32, 4> neverIDs{hiddenRocket->getObjectID(), hiddenRocket2->getObjectID(),
                                      hiddenGun->getObjectID(), world.never->getObjectID()};
    require(!currentGameMap->getTile(neverAt)->isExploredByTeam(team), "Never-seen base was already explored");
    until(*world.game, [&] {
        return QuantBotKnowledge::currentlyObserves(*firstRocket, *currentGameMap, team)
            && QuantBotKnowledge::currentlyObserves(*secondRocket, *currentGameMap, team)
            && QuantBotKnowledge::currentlyObserves(*gun, *currentGameMap, team)
            && QuantBotKnowledge::currentlyObserves(*world.tracked, *currentGameMap, team);
    }, "Native ground scout did not reveal the base and mobile");
    refresh(*world.game, *world.bot);
    const auto& seen = world.bot->knownEnemyKnowledge();
    require(seen.seen >= 4 && seen.rejected >= neverIDs.size(), "Fresh/rejected ledger paths did not both activate");
    for (const auto id : neverIDs) require(!seen.contacts.count(id), "Never-seen base/mobile entered the ledger");
    for (const auto id : buildings) require(contact(seen, id).current, "Observed base did not create fresh coverage");
    const Contact initial = contact(seen, world.tracked->getObjectID());
    const Contact ghost = contact(seen, buildings.front());
    expect(coverage(*world.bot, overlap), 400, 200, 2);
    expect(coverage(*world.bot, neverAt), 0, 0, 0);
    require(world.bot->rocketTurretRangeBans(overlap, Coord(1, 1), Structure_RocketTurret),
            "Two observed Rocket Turrets did not ban an overlapping offensive turret site");
    report("seen_and_never_seen", *world.game, *world.bot, overlap);

    // Firing legitimately reveals a turret; retreat beyond its range, not just the scout's view.
    const Coord retreat(38, 4);
    move(*world.game, *world.scout, retreat);
    move(*world.game, *world.tracked, Coord(29, 30));
    until(*world.game, [&] { return !tileSeen(Coord(29, 30), team) && !tileSeen(ghost.location, team)
        && !tileSeen(secondRocket->getLocation(), team) && !tileSeen(gun->getLocation(), team); },
        "Observed base/mobile did not naturally enter old fog");
    require(currentGameMap->getTile(world.tracked->getLocation())->isExploredByTeam(team),
            "Seen-to-oldfog mobile control was never explored");
    refresh(*world.game, *world.bot);
    frozen(world.bot->knownEnemyKnowledge(), initial);
    frozen(world.bot->knownEnemyKnowledge(), ghost);
    const auto& oldfog = world.bot->knownEnemyKnowledge();
    require(oldfog.seen == 0 && oldfog.rejected >= neverIDs.size()
        && std::count_if(oldfog.contacts.begin(), oldfog.contacts.end(), [&](const auto& entry) {
            return entry.second.armed && !entry.second.current
                && QuantBotKnowledge::recent(entry.second, world.game->getGameCycleCount());
        }) == 4, "Remembered/rejected native threat paths did not activate without fresh sightings");
    expect(coverage(*world.bot, overlap), 400, 200, 2);
    report("remembered_oldfog", *world.game, *world.bot, overlap);

    world.tracked->setHealth(world.tracked->getMaxHealth() / 2); // Labelled hidden scenario damage, not vision.
    move(*world.game, *world.tracked, movedAt);
    require(!currentGameMap->getTile(movedAt)->isExploredByTeam(team), "Hidden mobile did not reach unexplored ground");
    refresh(*world.game, *world.bot);
    frozen(world.bot->knownEnemyKnowledge(), initial);
    frozen(world.bot->knownEnemyKnowledge(), ghost);
    expect(coverage(*world.bot, movedAt), 0, 0, 0);
    expect(coverage(*world.bot, overlap), 400, 200, 2);
    require(world.bot->enemyThreatEstimate() == initial.value, "Hidden HP changed remembered army value");
    report("hidden_position_hp_unexplored", *world.game, *world.bot, movedAt);

    move(*world.game, *world.scout, Coord(20, 30));
    until(*world.game, [&] { return QuantBotKnowledge::currentlyObserves(*world.tracked, *currentGameMap, team); },
          "Native ground scout did not reacquire the moved mobile");
    refresh(*world.game, *world.bot);
    const Contact reacquired = contact(world.bot->knownEnemyKnowledge(), initial.id);
    require(reacquired.current && reacquired.location == movedAt && reacquired.health < initial.health
        && reacquired.value < initial.value && reacquired.observed > initial.observed,
        "Reacquisition did not refresh frozen location, HP, value and time");
    expect(coverage(*world.bot, movedAt), 100, 100, 0);
    expect(coverage(*world.bot, overlap), 300, 100, 2);
    report("reacquired", *world.game, *world.bot, movedAt);

    move(*world.game, *world.scout, retreat);
    until(*world.game, [&] { return !tileSeen(movedAt, team) && !footprintSeen(ghost, team); },
          "Death controls remained visible");
    world.tracked->destroy();
    world.tracked = nullptr;
    firstRocket->destroy();
    firstRocket = nullptr;
    refresh(*world.game, *world.bot);
    require(!world.game->getObjectManager().getObject(initial.id)
        && !world.game->getObjectManager().getObject(ghost.id), "Native hidden destruction did not remove its objects");
    frozen(world.bot->knownEnemyKnowledge(), reacquired);
    frozen(world.bot->knownEnemyKnowledge(), ghost);
    expect(coverage(*world.bot, movedAt), 100, 100, 0);
    expect(coverage(*world.bot, overlap), 300, 100, 2);
    require(world.bot->enemyThreatEstimate() == reacquired.value, "Hidden death erased legitimate army memory");
    report("hidden_death_retained", *world.game, *world.bot, movedAt);

    advance(*world.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    refresh(*world.game, *world.bot);
    const auto& expired = world.bot->knownEnemyKnowledge();
    require(!expired.contacts.count(initial.id) && world.bot->enemyThreatEstimate() == 0,
            "The native 300-second deadline did not expire mobile/current-value threat");
    for (const auto id : buildings) {
        const auto& stale = contact(expired, id);
        require(stale.structure && !stale.current && !QuantBotKnowledge::recent(stale, world.game->getGameCycleCount()),
                "An unobserved stale building location was lost instead of retained for reconnaissance");
    }
    expect(coverage(*world.bot, overlap), 0, 0, 0);
    expect(coverage(*world.bot, movedAt), 0, 0, 0);
    expect(coverage(*world.bot, neverAt), 0, 0, 0);
    report("expired_values_recon_locations_only", *world.game, *world.bot, overlap);

    move(*world.game, *world.scout, Coord(30, 30));
    until(*world.game, [&] { return footprintSeen(ghost, team); }, "Scout did not observe the entire empty ghost footprint");
    for (const auto* structure : structureList)
        require(structure->getLocation() != ghost.location, "Destroyed Rocket footprint was not empty");
    refresh(*world.game, *world.bot);
    require(!world.bot->knownEnemyKnowledge().contacts.count(ghost.id), "Observed empty footprint did not disprove the building ghost");
    const auto remaining = coverage(*world.bot, overlap);
    require(remaining.rockets == 1 && remaining.siteRockets == 1,
            "Disproved Rocket ghost still contributed overlapping range coverage");
    require(!world.bot->rocketTurretRangeBans(overlap, Coord(1, 1), Structure_RocketTurret)
        && world.bot->rocketTurretRangeBans(overlap, Coord(1, 1), Structure_WindTrap),
        "Native placement rule did not distinguish one Rocket from overlapping Rockets");
    report("observed_empty_footprint", *world.game, *world.bot, overlap);
}

// A separate real lobby roster is necessary: the reused two-house World cannot
// demonstrate an allied observer and an unrelated third team.
struct AlliedWorld {
    std::unique_ptr<Game> game;
    House *own, *ally, *enemy, *unrelated;
    QuantBot *bot, *allyBot, *unrelatedBot;
    UnitBase* scout;

    AlliedWorld() {
        require(!currentGame, "Allied knowledge worlds cannot share engine globals");
        require(ModManager::instance().setActiveMod("vanilla"), "Allied fixture needs vanilla");
        auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        options.fogOfWar = true;
        options.startWithExploredMap = false;
        options.immortalHumanPlayer = true;
        options.researchLab = false;
        options.instantBuild = false;
        auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
        map.insert(map.find("[STRUCTURES]"), "[Ordos]\nCredits=100000\nBrain=Team1\n[Fremen]\nCredits=100000\nBrain=Team3\n");
        map += "ID002=Ordos,Const Yard,256,3464\nID003=Fremen,Const Yard,256,568\n";
        GameInitSettings init("allied-team-knowledge.ini", map, true, options);
        init.randomSeed = 42;
        init.setMultiplePlayersPerHouse(true);
        for (const auto [house, team] : {std::pair{HOUSE_HARKONNEN, 1}, std::pair{HOUSE_ATREIDES, 2},
                                       std::pair{HOUSE_FREMEN, 3}, std::pair{HOUSE_ORDOS, 1}}) {
            GameInitSettings::HouseInfo seat(house, team);
            if (house != HOUSE_ATREIDES) seat.addPlayerInfo({"Knowledge controller", "qBotHard"});
            if (house == HOUSE_ATREIDES || house == HOUSE_FREMEN || house == HOUSE_ORDOS)
                seat.addPlayerInfo({house == HOUSE_ORDOS ? settings.general.playerName : getHouseNameByNumber(house), HUMANPLAYERCLASS});
            init.addHouseInfo(seat); // The allied human is last, and protects its native ground scout.
        }
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        game->bPause = false;
        own = game->getHouse(HOUSE_HARKONNEN);
        ally = game->getHouse(HOUSE_ORDOS);
        enemy = game->getHouse(HOUSE_ATREIDES);
        unrelated = game->getHouse(HOUSE_FREMEN);
        require(own && ally && enemy && unrelated && pLocalHouse == ally && game->localHumanImmortalityApplies(),
                "Real allied/unrelated house roster did not bind the local scout owner");
        bot = botFor(*own); allyBot = botFor(*ally); unrelatedBot = botFor(*unrelated);
        for (auto* controller : {bot, allyBot, unrelatedBot}) configure(*controller, true);
        scout = ally->createUnit(Unit_MCV);
        require(scout, "Allied ground scout creation failed");
        scout->deploy(Coord(30, 30));
        scout->doSetAttackMode(HOLD);
    }
    ~AlliedWorld() {
        game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
    }
};

void alliedSightAndCapture() {
    AlliedWorld world;
    const int team = world.own->getTeamID();
    require(team == world.ally->getTeamID() && team != world.unrelated->getTeamID(), "Lobby teams were not distinct");
    auto* rocket = place(*world.enemy, Structure_RocketTurret, Coord(29, 31));
    auto* silo = place(*world.enemy, Structure_Silo, Coord(30, 31));
    const Uint32 rocketID = rocket->getObjectID(), siloID = silo->getObjectID();
    for (const auto* unit : unitList) require(unit->getOwner() != world.own, "Own-house units contaminated allied-only sight");
    for (const auto* structure : structureList)
        if (structure->getOwner() == world.own)
            require(blockDistance(structure->getLocation(), silo->getLocation()) > structure->getViewRange() + 3,
                    "Own-house base contaminated allied-only sight");
    until(*world.game, [&] { return QuantBotKnowledge::currentlyObserves(*silo, *currentGameMap, team)
        && QuantBotKnowledge::currentlyObserves(*rocket, *currentGameMap, team); }, "Allied ground scout did not share native team sight");
    refresh(*world.game, *world.bot);
    const auto& shared = world.bot->knownEnemyKnowledge();
    require(&shared == &world.allyBot->knownEnemyKnowledge()
        && &shared == world.game->getQuantBotKnowledge().find(team), "Allied QuantBots did not use one Game-owned team ledger");
    const Contact original = contact(shared, siloID);
    const Contact knownRocket = contact(shared, rocketID);
    require(original.current && knownRocket.current, "Allied sight did not create fresh contacts");
    require(!tileSeen(original.location, world.unrelated->getTeamID()), "Unrelated team naturally saw the allied-only fixture");
    refresh(*world.game, *world.unrelatedBot, 0);
    require(!world.unrelatedBot->knownEnemyKnowledge().contacts.count(siloID)
        && !world.unrelatedBot->knownEnemyKnowledge().contacts.count(rocketID), "Unrelated team inherited allied contacts");
    expect(coverage(*world.unrelatedBot, knownRocket.location), 0, 0, 0);
    require(coverage(*world.bot, knownRocket.location).rockets == 1
        && coverage(*world.allyBot, knownRocket.location).rockets == 1, "Shared sight did not reach allied native Rocket consumers");
    report("allied_sight_shared_unrelated_isolated", *world.game, *world.bot, knownRocket.location);

    move(*world.game, *world.scout, Coord(38, 30));
    until(*world.game, [&] { return !footprintSeen(original, team) && !tileSeen(original.location, team)
        && !tileSeen(knownRocket.location, team); }, "Allied capture target did not naturally become hidden");
    silo->setHealth(1); // The native capture threshold, applied only after the observer lost sight.
    auto* captor = dynamic_cast<InfantryBase*>(world.unrelated->createUnit(Unit_Soldier));
    require(captor, "Native hidden capture infantry creation failed");
    captor->deploy(original.location);
    captor->doCaptureStructure(silo);
    // Same native arrival edge used by credit-capture-probe.inc; no owner/id/vision writes.
    captor->justStoppedMoving = true;
    captor->checkPos();
    silo = nullptr; captor = nullptr; // Legacy capture destroys/recreates both native objects.
    StructureBase* captured = nullptr;
    for (auto* structure : structureList)
        if (structure->getItemID() == Structure_Silo && structure->getLocation() == original.location
            && structure->getOwner() == world.unrelated) captured = structure;
    require(captured && captured->getObjectID() != siloID, "Native hidden capture did not actually change the building owner");
    const Uint32 capturedID = captured->getObjectID();
    refresh(*world.game, *world.bot);
    frozen(world.bot->knownEnemyKnowledge(), original);
    frozen(world.allyBot->knownEnemyKnowledge(), original);
    require(!world.bot->knownEnemyKnowledge().contacts.count(capturedID), "Hidden capture enriched the ledger with a new owner/object");
    require(coverage(*world.bot, knownRocket.location).rockets == 1, "Hidden capture erased unrelated legitimate remembered coverage");
    report("hidden_capture_frozen_owner", *world.game, *world.bot, knownRocket.location);

    // Stop hidden turret fire from legitimately revealing the nearby silo during this sight-edge control.
    rocket->destroy();
    rocket = nullptr;
    const Coord farCorner = original.location + original.size - Coord(1, 1);
    const int sight = world.scout->getViewRange();
    move(*world.game, *world.scout, farCorner + Coord(sight, 0));
    until(*world.game, [&] { return tileSeen(farCorner, team) && !tileSeen(original.location, team); },
          "Native corner-only sight did not leave the captured building's origin hidden");
    require(!footprintSeen(original, team), "Corner-only control revealed the whole captured footprint");
    refresh(*world.game, *world.bot);
    frozen(world.bot->knownEnemyKnowledge(), original);
    require(!world.bot->knownEnemyKnowledge().contacts.count(capturedID),
            "Non-origin corner sight leaked the hidden capture's new identity");
    report("partial_footprint_keeps_previous_ghost", *world.game, *world.bot, original.location);
    // Approach the opposite edge without crossing the site; the observed replacement itself
    // contradicts the old ghost even while the far corner is still in fog.
    move(*world.game, *world.scout, Coord(38, 4));
    move(*world.game, *world.scout, Coord(original.location.x - sight, 4));
    move(*world.game, *world.scout, original.location - Coord(sight, 0));
    until(*world.game, [&] { return tileSeen(original.location, team) && !footprintSeen(original, team); },
          "Native origin-only sight did not preserve a partially fogged footprint");
    refresh(*world.game, *world.bot);
    require(!world.bot->knownEnemyKnowledge().contacts.count(siloID)
        && contact(world.bot->knownEnemyKnowledge(), capturedID).current,
        "Observed replacement retained the contradicted ghost until full-footprint sight");
    report("origin_seen_replacement_disproves_ghost", *world.game, *world.bot, original.location);
    move(*world.game, *world.scout, Coord(32, 32));
    until(*world.game, [&] { return footprintSeen(original, team); }, "Allied scout did not reacquire the full captured footprint");
    refresh(*world.game, *world.bot);
    const auto& reacquired = world.bot->knownEnemyKnowledge();
    require(!reacquired.contacts.count(siloID), "Fully observed captured footprint retained the previous owner's ghost");
    const auto& changed = contact(reacquired, capturedID);
    const auto* visibleNative = world.game->getObjectManager().getObject(capturedID);
    require(visibleNative, "Captured structure did not survive the native sight controls");
    SDL_Log("TEAM_KNOWLEDGE_REACQUIRE: current=%d owner=%d expected_owner=%d hp=%d native_hp=%d initial_hp=%d observed=%u initial_observed=%u",
        int(changed.current), changed.owner, world.unrelated->getHouseID(), changed.health,
        int(lround(visibleNative->getHealth())), original.health, changed.observed, original.observed);
    require(changed.current && changed.owner == world.unrelated->getHouseID()
        && changed.health == lround(visibleNative->getHealth())
        && changed.maxHealth == lround(visibleNative->getMaxHealth())
        && changed.observed > original.observed, "Visible reacquisition did not observe the real captured owner/HP/time");
    report("captured_footprint_reacquired", *world.game, *world.bot, changed.location);
}

std::string ledgerBytes(Game& game) {
    OMemoryStream stream;
    stream.open();
    game.getQuantBotKnowledge().save(stream);
    return std::string(stream.getData(), stream.getDataLength());
}

void checkpointDoesNotObserve() {
    World world(true, true);
    require(world.game->getQuantBotKnowledge().empty(), "Cold checkpoint fixture already observed enemies");
    const auto before = ledgerBytes(*world.game);
    const auto orders = humanOrders();
    const auto runtime = world.game->saveObserverRuntime();
    require(ledgerBytes(*world.game) == before, "Taking a checkpoint made a new enemy observation");
    require(humanOrders() == orders, "Taking a checkpoint changed human orders");
    world.game->loadObserverRuntime(runtime);
    require(ledgerBytes(*world.game) == before, "Restoring a cold checkpoint enriched enemy knowledge");
    require(humanOrders() == orders, "Restoring a cold checkpoint changed human orders");
    SDL_Log("TEAM_KNOWLEDGE_CASE: {\"phase\":\"checkpoint_read_only\",\"ledger_unchanged\":true,\"human_orders_unchanged\":true}");
}

struct LoadedGame {
    std::unique_ptr<Game> game;
    explicit LoadedGame(const std::string& path) {
        require(!currentGame, "Save roundtrip reused live engine globals");
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;
        game->initGame(GameInitSettings(path));
        game->bReplay = false;
        game->initializeGameLoop();
        game->bPause = false;
    }
    ~LoadedGame() {
        game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
    }
};

void saveRoundtrip() {
    const std::string path = "team-knowledge-roundtrip.dls"; // Runner owns a fresh per-test cwd/profile.
    Contact rememberedMobile, rememberedBuilding;
    Uint32 savedCycle = 0;
    int team = 0;
    std::string savedLedger;
    std::string savedRuntime;
    Uint32 savedDangerCycle = 0;
    GameStateDigest::Digest savedDigest;
    Orders savedOrders;
    {
        World world(true, true);
        team = world.own->getTeamID();
        auto* rocket = place(*world.enemy, Structure_RocketTurret, Coord(29, 31));
        refresh(*world.game, *world.bot);
        const auto& seen = world.bot->knownEnemyKnowledge();
        rememberedMobile = contact(seen, world.tracked->getObjectID());
        rememberedBuilding = contact(seen, rocket->getObjectID());
        require(rememberedMobile.current && rememberedBuilding.current, "Save fixture never observed its contacts");
        move(*world.game, *world.scout, Coord(38, 30));
        until(*world.game, [&] { return !tileSeen(rememberedMobile.location, team)
            && !tileSeen(rememberedBuilding.location, team); }, "Save fixture did not naturally lose sight");
        world.tracked->setHealth(world.tracked->getMaxHealth() / 2);
        move(*world.game, *world.tracked, Coord(18, 30));
        refresh(*world.game, *world.bot);
        frozen(world.bot->knownEnemyKnowledge(), rememberedMobile);
        frozen(world.bot->knownEnemyKnowledge(), rememberedBuilding);
        savedCycle = world.game->getGameCycleCount();
        savedLedger = ledgerBytes(*world.game);
        savedOrders = humanOrders();
        require(world.game->saveGame(path), "Real Game save failed for frozen team knowledge");
        savedRuntime = world.game->saveObserverRuntime();
        savedDangerCycle = world.bot->dangerUpdated;
        savedDigest = world.game->computeStateDigest();
        require(ledgerBytes(*world.game) == savedLedger, "Checkpoint capture changed frozen team knowledge");
        require(humanOrders() == savedOrders, "Game save changed existing human unit orders");
    }
    {
        LoadedGame loaded(path);
        require(loaded.game->getLoadedSavegameVersion() == SAVEGAMEVERSION
            && loaded.game->getGameCycleCount() == savedCycle, "Real Game load lost its saved version/cycle");
        require(ledgerBytes(*loaded.game) == savedLedger, "Game save/load changed frozen contact fields or observation times");
        require(humanOrders() == savedOrders, "Game save/load changed existing human unit orders");
        const auto* view = loaded.game->getQuantBotKnowledge().find(team);
        require(view, "Real Game load did not restore the team ledger");
        frozen(*view, rememberedMobile);
        frozen(*view, rememberedBuilding);
        const auto* actual = loaded.game->getObjectManager().getObject(rememberedMobile.id);
        require(actual && actual->getLocation() != rememberedMobile.location
            && actual->getHealth().lround() < rememberedMobile.health
            && !QuantBotKnowledge::currentlyObserves(*actual, *currentGameMap, team),
            "Roundtrip did not retain the distinct hidden live position/HP control");
        auto* bot = botFor(*loaded.game->getHouse(HOUSE_HARKONNEN));
        configure(*bot, true);
        loaded.game->loadObserverRuntime(savedRuntime);
        require(ledgerBytes(*loaded.game) == savedLedger && bot->dangerKnowledgeHonest
            && bot->dangerUpdated == savedDangerCycle, "Honest observer checkpoint did not resume its exact knowledge/cache epoch");
        require(GameStateDigest::describe(loaded.game->computeStateDigest()) == GameStateDigest::describe(savedDigest),
                "Honest observer checkpoint changed the deterministic game state");
        require(humanOrders() == savedOrders, "Honest observer restore changed human unit orders");
        refresh(*loaded.game, *bot);
        frozen(bot->knownEnemyKnowledge(), rememberedMobile);
        frozen(bot->knownEnemyKnowledge(), rememberedBuilding);
        expect(coverage(*bot, Coord(18, 30)), 0, 0, 0);
        expect(coverage(*bot, rememberedMobile.location), 200, 100, 1);
        report("real_game_save_load_frozen", *loaded.game, *bot, rememberedMobile.location);
    }
    const char* oldPath = std::getenv("BALANCE_TEAM_KNOWLEDGE_OLD_SAVE");
    require(oldPath && *oldPath, "Missing existing true 9854 save fixture path");
    {
        LoadedGame old(oldPath);
        require(old.game->getLoadedSavegameVersion() == 9854, "Legacy control is not the retained true 9854 save");
        require(!unitList.empty() && !structureList.empty(), "Legacy save control has no real native state");
        for (int t = 0; t < NUM_TEAM_SLOTS; ++t)
            require(!old.game->getQuantBotKnowledge().find(t), "Old save fabricated a team ledger from hidden live state");
        SDL_Log("TEAM_KNOWLEDGE_CASE: {\"phase\":\"true_9854_save_empty_ledger\",\"version\":%u,\"cycle\":%u,\"units\":%zu}",
                old.game->getLoadedSavegameVersion(), old.game->getGameCycleCount(), unitList.size());
    }
}

void legacyControl() {
    World world(true, false);
    const Coord at(18, 16);
    auto* first = place(*world.enemy, Structure_RocketTurret, Coord(17, 16));
    auto* second = place(*world.enemy, Structure_RocketTurret, Coord(19, 16));
    auto* gun = place(*world.enemy, Structure_GunTurret, Coord(18, 17));
    require(!world.bot->honestEnemyKnowledgeActive() && !tileSeen(at, world.own->getTeamID()),
            "Switch-OFF legacy control activated honesty or acquired sight");
    require(first->isVisible(world.own->getTeamID()) && second->isVisible(world.own->getTeamID())
        && gun->isVisible(world.own->getTeamID()), "Legacy structure-bit control did not arise naturally");
    refresh(*world.game, *world.bot);
    expect(coverage(*world.bot, at), 300, 100, 2);
    require(!world.game->getQuantBotKnowledge().find(world.own->getTeamID()), "Switch OFF populated the new ledger");
    report("switch_off_legacy_hidden_base", *world.game, *world.bot, at);
    const auto orders = humanOrders();
    const Uint32 cycle = world.game->getGameCycleCount();
    configure(*world.bot, true);
    require(world.bot->honestEnemyKnowledgeActive(), "Runtime flag enable did not enter honest mode");
    world.bot->refreshTacticalDanger(); // Same cycle: the ordinary refresh timer is deliberately not due.
    expect(coverage(*world.bot, at), 0, 0, 0);
    const auto& honest = world.bot->knownEnemyKnowledge();
    require(!honest.contacts.count(first->getObjectID()) && !honest.contacts.count(second->getObjectID())
        && !honest.contacts.count(gun->getObjectID()) && honest.rejected >= 3,
        "Enabling honesty adopted hidden legacy cache entries as observations");
    report("same_cycle_legacy_to_honest_cache_cutover", *world.game, *world.bot, at);
    configure(*world.bot, false);
    require(!world.bot->honestEnemyKnowledgeActive(), "Runtime flag disable did not restore legacy mode");
    world.bot->refreshTacticalDanger();
    expect(coverage(*world.bot, at), 300, 100, 2);
    require(world.game->getGameCycleCount() == cycle && humanOrders() == orders,
            "Cache-mode cutover advanced the game or changed human unit orders");
    report("same_cycle_honest_to_legacy_cache_cutover", *world.game, *world.bot, at);
}

void boundedObservation() {
    World world(true, true);
    place(*world.enemy, Structure_RocketTurret, Coord(29, 31));
    constexpr int scans = 96;
    Uint32 candidates = 0, seen = 0, rejected = 0;
    long long microseconds = 0;
    for (int i = 0; i < scans; ++i) {
        world.game->updateGameState();
        const auto orders = humanOrders();
        const auto start = ProbeDigest::Clock::now();
        const auto& view = world.bot->knownEnemyKnowledge();
        const auto& cached = world.bot->knownEnemyKnowledge();
        microseconds += std::chrono::duration_cast<std::chrono::microseconds>(ProbeDigest::Clock::now() - start).count();
        require(&view == &cached && view.epoch == world.game->getGameCycleCount(), "Same-cycle observation did not reuse one team epoch");
        size_t objects = 0;
        world.game->getObjectManager().forEachObject([&](Uint32, const ObjectBase*) { ++objects; });
        require(view.candidates <= objects, "One team observation visited more candidates than native live objects");
        candidates += view.candidates; seen += view.seen; rejected += view.rejected;
        require(humanOrders() == orders, "Bounded observation changed human orders");
    }
    require(candidates > 0 && seen > 0 && rejected > 0, "Bounded scan missed fresh or rejected native contacts");
    SDL_Log("TEAM_KNOWLEDGE_CASE: {\"phase\":\"bounded_scan_time\",\"cycles\":%d,\"observe_calls\":%d,\"candidate_visits\":%u,\"seen\":%u,\"rejected\":%u,\"observation_us\":%lld}",
            scans, scans * 2, candidates, seen, rejected, microseconds);
}

void scope() {
    legacyControl();
    // Real active QuantBot matches, not synthetic state hashes or a full balance/performance arm.
    const auto off = FogHonestProbe::mirror("qBotHard", HOUSE_HARKONNEN, false, false, false, 30);
    const auto on = FogHonestProbe::mirror("qBotHard", HOUSE_HARKONNEN, false, false, true, 30);
    require(off.digest == on.digest, "Fog-OFF actual game cycles changed when the switch was enabled");
    SDL_Log("TEAM_KNOWLEDGE_CASE: {\"phase\":\"fog_off_actual_match_digest\",\"game_seconds\":30,\"off_digest\":\"%llu\",\"on_digest\":\"%llu\"}",
            static_cast<unsigned long long>(off.digest), static_cast<unsigned long long>(on.digest));
    boundedObservation();
}

void run(const std::string& mode) {
    if (mode == "assert") {
        coverageAndLifetime();
        alliedSightAndCapture();
        checkpointDoesNotObserve();
        saveRoundtrip();
    } else if (mode == "scope") {
        scope();
    } else {
        throw std::runtime_error("Unknown Stage 1 team-knowledge probe mode");
    }
    SDL_Log("TEAM_KNOWLEDGE_PASS: mode=%s", mode.c_str());
}
} // namespace TeamKnowledgeProbe
