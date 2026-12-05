// Native Stage 1 consumers only; later HUNT, raid and aircraft roots are not claimed here.
#include <players/QuantBotKnowledge.h>
#include <units/InfantryBase.h>
#include <tuple>

namespace TeamKnowledgeProbe {
using FogHonestProbe::World;
using FogHonestProbe::Fixture;
using FogHonestProbe::spawn;
using FogHonestProbe::require;
using Contact = QuantBotKnowledge::Contact;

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

std::string ledgerBytes(Game& game) {
    OMemoryStream stream; stream.open();
    game.getQuantBotKnowledge().save(stream);
    return {stream.getData(), stream.getDataLength()};
}

void stableEpoch(Game& game, QuantBot& bot) {
    const auto savedLedger = ledgerBytes(game);
    const auto savedOrders = humanOrders();
    const auto& epoch = bot.knownEnemyKnowledge();
    const auto counts = std::tuple{epoch.candidates, epoch.seen, epoch.rejected};
    size_t objects = 0;
    game.getObjectManager().forEachObject([&](Uint32, const ObjectBase*) { ++objects; });
    require(epoch.candidates > 0 && epoch.candidates <= objects && epoch.rejected > 0,
            "Observation missed rejected objects or visited more candidates than native objects");
    for (int read = 0; read < 96; ++read) {
        const auto& cached = bot.knownEnemyKnowledge();
        require(&cached == &epoch && cached.epoch == game.getGameCycleCount()
            && std::tuple{cached.candidates, cached.seen, cached.rejected} == counts
            && ledgerBytes(game) == savedLedger && humanOrders() == savedOrders,
            "Same-epoch reads expanded hidden contacts, repeated candidate work or changed orders/authority");
    }
}

void coverageAndLifetime() {
    World world(true, true);
    require(world.bot->honestEnemyKnowledgeActive(), "Flag-ON fog path did not activate");
    const auto cold = ledgerBytes(*world.game);
    const auto coldOrders = humanOrders();
    const auto runtime = world.game->saveObserverRuntime();
    require(world.game->getQuantBotKnowledge().empty() && ledgerBytes(*world.game) == cold
        && humanOrders() == coldOrders, "Cold checkpoint capture observed enemies or changed human orders");
    world.game->loadObserverRuntime(runtime);
    require(ledgerBytes(*world.game) == cold && humanOrders() == coldOrders,
            "Cold checkpoint restoration enriched knowledge or changed human orders");
    const int team = world.own->getTeamID();
    auto* firstRocket = place(*world.enemy, Structure_RocketTurret, Coord(29, 31));
    auto* secondRocket = place(*world.enemy, Structure_RocketTurret, Coord(31, 31));
    auto* gun = place(*world.enemy, Structure_GunTurret, Coord(30, 32));
    const std::array<Uint32, 3> buildings{firstRocket->getObjectID(), secondRocket->getObjectID(), gun->getObjectID()};
    const Coord overlap(30, 31), neverAt(18, 16), movedAt(18, 30);
    auto* hiddenRocket = place(*world.enemy, Structure_RocketTurret, Coord(17, 16));
    auto* hiddenRocket2 = place(*world.enemy, Structure_RocketTurret, Coord(19, 16));
    auto* hiddenGun = place(*world.enemy, Structure_GunTurret, Coord(18, 17));
    world.never = spawn(*world.enemy, Unit_Tank, Coord(18, 18));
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

    world.tracked->setHealth(world.tracked->getMaxHealth() / 2); // Labelled hidden scenario damage, not vision.
    move(*world.game, *world.tracked, movedAt);
    require(!currentGameMap->getTile(movedAt)->isExploredByTeam(team), "Hidden mobile did not reach unexplored ground");
    refresh(*world.game, *world.bot);
    frozen(world.bot->knownEnemyKnowledge(), initial);
    frozen(world.bot->knownEnemyKnowledge(), ghost);
    expect(coverage(*world.bot, movedAt), 0, 0, 0);
    expect(coverage(*world.bot, overlap), 400, 200, 2);
    require(world.bot->enemyThreatEstimate() == initial.value, "Hidden HP changed remembered army value");
    stableEpoch(*world.game, *world.bot);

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
    stableEpoch(*world.game, *world.bot);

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
    expect(coverage(*world.bot, overlap), 300, 100, 2);
    expect(coverage(*world.bot, movedAt), 0, 0, 0);
    expect(coverage(*world.bot, neverAt), 0, 0, 0);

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
    SDL_Log("TEAM_KNOWLEDGE_CASE: phase=coverage_lifetime hidden_hp_move_death_frozen=1 same_epoch_bounded=1 mobile_expired=1 stale_building_recon=1 empty_footprint_disproved=1");
}

// A separate real lobby roster is necessary: the reused two-house World cannot
// demonstrate an allied observer and an unrelated third team.
struct AlliedWorld : Fixture {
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
        start(init);
        own = game->getHouse(HOUSE_HARKONNEN);
        ally = game->getHouse(HOUSE_ORDOS);
        enemy = game->getHouse(HOUSE_ATREIDES);
        unrelated = game->getHouse(HOUSE_FREMEN);
        require(own && ally && enemy && unrelated && pLocalHouse == ally && game->localHumanImmortalityApplies(),
                "Real allied/unrelated house roster did not bind the local scout owner");
        bot = botFor(*own); allyBot = botFor(*ally); unrelatedBot = botFor(*unrelated);
        for (auto* controller : {bot, allyBot, unrelatedBot}) configure(*controller, true);
        scout = spawn(*ally, Unit_MCV, Coord(30, 30));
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
    move(*world.game, *world.scout, Coord(32, 32));
    until(*world.game, [&] { return footprintSeen(original, team); }, "Allied scout did not reacquire the full captured footprint");
    refresh(*world.game, *world.bot);
    const auto& reacquired = world.bot->knownEnemyKnowledge();
    require(!reacquired.contacts.count(siloID), "Fully observed captured footprint retained the previous owner's ghost");
    const auto& changed = contact(reacquired, capturedID);
    const auto* visibleNative = world.game->getObjectManager().getObject(capturedID);
    require(visibleNative, "Captured structure did not survive the native sight controls");
    require(changed.current && changed.owner == world.unrelated->getHouseID()
        && changed.health == lround(visibleNative->getHealth())
        && changed.maxHealth == lround(visibleNative->getMaxHealth())
        && changed.observed > original.observed, "Visible reacquisition did not observe the real captured owner/HP/time");
    SDL_Log("TEAM_KNOWLEDGE_CASE: phase=allied_ledger team_shared=1 unrelated_isolated=1 hidden_capture_frozen=1 partial_footprint_preserved=1 origin_replacement_disproved=1 owner_hp_reacquired=1");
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
    configure(*world.bot, false);
    require(!world.bot->honestEnemyKnowledgeActive(), "Runtime flag disable did not restore legacy mode");
    world.bot->refreshTacticalDanger();
    expect(coverage(*world.bot, at), 300, 100, 2);
    require(world.game->getGameCycleCount() == cycle && humanOrders() == orders,
            "Cache-mode cutover advanced the game or changed human unit orders");
    SDL_Log("TEAM_KNOWLEDGE_CASE: phase=same_cycle_cache_cutover legacy_hidden_coverage=1 honest_rejected=1 legacy_restored=1 human_orders_unchanged=1");
}


void run() {
    coverageAndLifetime();
    alliedSightAndCapture();
    legacyControl();
    SDL_Log("TEAM_KNOWLEDGE_PASS:");
}
} // namespace TeamKnowledgeProbe
