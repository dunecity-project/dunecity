#include <units/Harvester.h>
#include <structures/BuilderBase.h>
namespace SupportKnowledgeProbe {
using namespace TeamKnowledgeProbe;
using MissionKnowledgeProbe::observes; using MissionKnowledgeProbe::until; using MissionKnowledgeProbe::orderBytes;
GameInitSettings supportInit(bool fog) {
    auto source = MissionKnowledgeProbe::specializedInit("dunecity", HOUSE_HARKONNEN, false);
    auto options = source.getGameOptions();
    options.fogOfWar = fog; options.startWithExploredMap = !fog;
    options.concreteRequired = false; options.garrisoningAndCapturing = false;
    options.maximumNumberOfHarvestersOverride = 8;
    auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
    map.insert(map.find("[STRUCTURES]"), "[Ordos]\nCredits=100000\nBrain=Team3\n[Fremen]\nCredits=100000\nBrain=Team4\n");
    map += "ID002=Ordos,Const Yard,256,564\nID003=Fremen,Const Yard,256,2612\n";
    for (const Coord origin : {Coord(20, 28), Coord(10, 42)})
        for (int y = origin.y; y < origin.y + 3; ++y) {
            char row[16]; std::snprintf(row, sizeof(row), "%03d=", y); map.replace(map.find(row) + 4 + origin.x, 3, "~~~");
        }
    GameInitSettings init("support-knowledge.ini", map, true, options); init.randomSeed = 42; init.setMultiplePlayersPerHouse(true); init.setHouseID(HOUSE_HARKONNEN);
    for (const auto [house, team] : {std::pair{HOUSE_ATREIDES, 2}, std::pair{HOUSE_ORDOS, 3},
                                   std::pair{HOUSE_FREMEN, 4}, std::pair{HOUSE_HARKONNEN, 1}}) {
        GameInitSettings::HouseInfo seat(house, team);
        if (house == HOUSE_HARKONNEN) seat.addPlayerInfo({"City field partner", "qBotHard"});
        seat.addPlayerInfo({house == HOUSE_HARKONNEN ? settings.general.playerName : "Passive field rival", HUMANPLAYERCLASS});
        init.addHouseInfo(seat);
    }
    return init;
}
// history: never seen, visible, remembered, expired, or rechecked empty footprint.
// input: hidden-live, hidden move/HP, hidden death, or visible private attack intent.
Coord fieldChoice(int input, int history, bool structure = false, bool fog = true, bool enabled = true) {
    MissionKnowledgeProbe::NativeWorld w(supportInit(fog), HOUSE_HARKONNEN);
    auto config = std::make_shared<QuantBotConfig>(w.bot->botConfig());
    config->force.fogHonestSightings = enabled; config->force.cityHarvestFieldChoice = true;
    config->force.cityHarvestFieldSafetyTiles = 6; w.bot->configOverride = config;
    if (input == 6) w.bot->setRole(AIRole::Fighter);
    const int team = w.own->getTeamID();
    for (int y = 21; y <= 23; ++y) for (int x = 3; x <= 5; ++x) if (x != 4 || y != 22) currentGameMap->getTile(x, y)->setType(Terrain_Mountain);
    auto* parked = spawn(*w.own, Unit_Harvester, Coord(4, 22)); // Prevent an unrelated free-refinery worker.
    if (input == 6) Command(MissionKnowledgeProbe::humanFor(*w.own).getPlayerID(), CMD_UNIT_SETMODE, parked->getObjectID(), STOP).executeCommand();
    auto* refinery = place(*w.own, Structure_Refinery, Coord(8, 22));
    auto* scout = spawn(*w.own, Unit_MCV, input == 6 ? Coord(18, 22) : history ? Coord(23, 27) : Coord(42, 5));
    UnitBase* fieldScout = nullptr;
    if (input != 6) {
        fieldScout = spawn(*w.own, Unit_MCV, Coord(21-scout->getViewRange(), 27));
        spawn(*w.own, Unit_MCV, Coord(10, 43));
    }
    ObjectBase* threat = structure ? static_cast<ObjectBase*>(place(*w.enemy, Structure_GunTurret, Coord(23, 29)))
                                 : static_cast<ObjectBase*>(spawn(*w.enemy, Unit_Tank, input == 6 ? Coord(20, 28) : Coord(23, 29)));
    Uint32 threatID = threat->getObjectID();
    advance(*w.game, 2100);
    require(!fog || observes(*threat, team) == (history != 0), "Support threat controls lack distinct natural sight");
    const bool honest = enabled && fog;
    auto fieldsKnown = [&] {
        const auto& terrain = w.bot->knownEnemyKnowledge().terrain;
        const auto near = terrain.find({28, 20}), far = terrain.find({42, 10});
        return near != terrain.end() && far != terrain.end() && near->second.spice > 0 && far->second.spice > 0
            && QuantBotKnowledge::recent(near->second, w.game->getGameCycleCount()) && QuantBotKnowledge::recent(far->second, w.game->getGameCycleCount());
    };
    if (honest && input != 6) until(*w.game, 20000, fieldsKnown, "Resource scouts never earned the two field observations");
    std::optional<Contact> saved;
    if (honest && history) saved = contact(w.bot->knownEnemyKnowledge(), threatID);
    if (history >= 2) {
        move(*w.game, *scout, Coord(42, 5));
        until(*w.game, 30000, [&] { return !observes(*threat, team); }, "Support scout never left natural sight");
        frozen(w.bot->knownEnemyKnowledge(), *saved);
    }
    if (input == 1) {
        threat->setHealth(threat->getMaxHealth() / 2);
        move(*w.game, *static_cast<UnitBase*>(threat), Coord(40, 35));
        require(!observes(*threat, team), "Support moved-threat input became visible");
    } else if (input == 2) threat->destroy();
    if (honest && history >= 2 && history < 3) frozen(w.bot->knownEnemyKnowledge(), *saved);
    if (input == 4 || input == 5) {
        move(*w.game, *fieldScout, Coord(5, 42)); until(*w.game, 30000, [&] { return !tileSeen(Coord(20, 28), team); }, "Resource field never entered natural fog");
        if (input == 4) for (int y = 28; y < 31; ++y) for (int x = 20; x < 23; ++x)
            currentGameMap->getTile(x, y)->setSpice(0);
    }
    if (history >= 3) {
        advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
        if (structure) frozen(w.bot->knownEnemyKnowledge(), *saved);
        else require(!w.bot->knownEnemyKnowledge().contacts.count(threatID), "Expired support mobile threat remained known");
    }
    if (honest && history >= 3) until(*w.game, 20000, fieldsKnown, "Visible resources were not refreshed by the bounded shared observer");
    if (history == 4) {
        move(*w.game, *scout, Coord(23, 27));
        until(*w.game, 30000, [&] {
            return footprintSeen(*saved, team) && !w.bot->knownEnemyKnowledge().contacts.count(threatID);
        }, "Support reconnaissance never disproved the empty turret footprint");
    }
    Harvester* worker = nullptr;
    const bool produced = (history == 1 && input == 0 && !structure) || input == 6;
    if (produced) {
        place(*w.own, Structure_WindTrap, Coord(12, 16)); place(*w.own, Structure_WindTrap, Coord(16, 16));
        auto* factory = static_cast<BuilderBase*>(place(*w.own, Structure_HeavyFactory, Coord(8, 26)));
        until(*w.game, 2000, [&] { return w.own->hasPower() && factory->isAvailableToBuild(Unit_Harvester); }, "Native support factory never offered a powered legal worker");
        w.bot->setRole(AIRole::Both); w.bot->doProduceItem(factory, Unit_Harvester); w.bot->setRole(AIRole::Off);
        require(factory->getProductionQueueSize() == 1 && w.own->getCredits() >= factory->getCurrentProductionPrice(), "Native support order lacked acceptance/funding");
        if (input == 6) { w.own->takeCredits(FixPoint(std::max(0, w.own->getCredits()-factory->getCurrentProductionPrice()-200))); w.bot->setRole(AIRole::Fighter); }
        until(*w.game, 180000, [&] {
            for (auto* unit : unitList) if (unit->getOwner() == w.own && unit->getItemID() == Unit_Harvester && unit != parked)
                worker = static_cast<Harvester*>(unit);
            return worker != nullptr;
        }, "Normal native factory production never delivered the support worker");
    } else {
        worker = static_cast<Harvester*>(w.own->createUnit(Unit_Harvester)); require(worker, "Native support worker creation failed"); worker->deploy(Coord(11, 28));
        // A completed native movement input, not a synthetic mission or STOP bootstrap.
        w.bot->doMove2Pos(worker, 12, 28, false);
        until(*w.game, 10000, [&] { return worker->getLocation() == Coord(12, 28); }, "Support worker never completed its native input trip");
        w.bot->doSetAttackMode(worker, HARVEST);
    }
    if (honest) MissionKnowledgeProbe::claimed(*w.game, *worker, *w.bot);
    const Coord start = worker->getLocation();
    if (input == 6) {
        w.bot->doSetAttackMode(worker, HARVEST); const auto native = orderBytes(*worker);
        w.bot->setRole(AIRole::Both); require(!w.bot->manageHarvesterSafety(worker) && orderBytes(*worker) == native, "Unknown resources stopped an admitted native harvest job");
        w.bot->checkAllUnits(); require(orderBytes(*worker) == native, "Unknown-resource fall-through replaced the native harvest job");
        for (int y = 28; y < 31; ++y) for (int x = 20; x < 23; ++x) currentGameMap->getTile(x, y)->setSpice(x == 20 && y == 28 ? 1000 : 0); threat = spawn(*w.enemy, Unit_Launcher, Coord(18, 26)); threatID = threat->getObjectID();
        w.bot->setRole(AIRole::Fighter); MissionKnowledgeProbe::moveCommand(MissionKnowledgeProbe::humanFor(*w.own), *scout, Coord(20, 27));
        until(*w.game, 30000, [&] { const auto amount = w.bot->knownEnemyKnowledge().spiceAmount(Coord(20, 28), w.game->getGameCycleCount()); return amount && *amount > 0 && worker->getAttackMode() == STOP; }, "Known blocked field never caused a real safety STOP");
        MissionKnowledgeProbe::moveCommand(MissionKnowledgeProbe::humanFor(*w.own), *scout, Coord(12, 20)); until(*w.game, 60000, [&] { return !observes(*threat, team) && !tileSeen(Coord(20, 28), team) && !worker->isMoving(); }, "Safety hold/resource did not enter natural fog");
        const auto held = orderBytes(*worker); currentGameMap->getTile(20, 28)->setSpice(0); MissionKnowledgeProbe::moveCommand(MissionKnowledgeProbe::humanFor(*w.enemy), *static_cast<UnitBase*>(threat), Coord(40, 35));
        until(*w.game, 90000, [&] { return threat->getLocation() == Coord(40, 35); }, "Hidden threat did not complete its real Human move"); require(worker->getAttackMode() == STOP && orderBytes(*worker) == held && w.bot->harvesterSafety.at(worker->getObjectID()).controlled, "Safety hold was lost before memory expiry");
        until(*w.game, 400000, [&] { return !w.bot->knownEnemyKnowledge().contacts.count(threatID) && !w.bot->knownSpiceAmount(Coord(20, 28)); }, "Threat/resource memories did not legitimately expire");
        require(w.bot->harvesterLimit > 1, "Incomplete resource knowledge collapsed fleet capacity to one worker");
        until(*w.game, 120000, [&] { return worker->getAttackMode() == HARVEST && worker->getAmountOfSpice() > 0; }, "Expired safety STOP never resumed native cargo progress");
        require(parked->getAttackMode() == STOP && !w.game->getQuantBotMissionAuthority().find(parked->getObjectID()), "Safety recovery commandeered a Human STOP");
        SDL_Log("SUPPORT_KNOWLEDGE_CASE: input=6 actual_production=1 safety_stop_expired=1 capacity_not_collapsed=1 native_harvest_progress=1");
        return Coord::Invalid();
    }
    auto* human = static_cast<Harvester*>(spawn(*w.own, Unit_Harvester, Coord(8, 34)));
    auto* unknown = static_cast<Harvester*>(spawn(*w.own, Unit_Harvester, Coord(8, 36)));
    auto* held = static_cast<Harvester*>(spawn(*w.own, Unit_Harvester, Coord(8, 38)));
    auto& player = MissionKnowledgeProbe::humanFor(*w.own);
    MissionKnowledgeProbe::moveCommand(player, *human, Coord(14, 34));
    MissionKnowledgeProbe::queueMove(player, *human, Coord(16, 34));
    unknown->doMove2Pos(14, 36, true);
    const auto humanOrders = orderBytes(*human), unknownOrders = orderBytes(*unknown), heldOrders = orderBytes(*held);
    if (input == 3) static_cast<UnitBase*>(threat)->doAttackObject(refinery, true);
    w.bot->setRole(AIRole::Both);
    require(w.game->isCitySimEnabled() && w.bot->citySpiceFfaScope(4), "Support fixture bypassed real city/spice/FFA eligibility");
    if (honest) {
        w.bot->manageHarvesterSafety(human); w.bot->manageHarvesterSafety(unknown); w.bot->manageHarvesterSafety(held);
        require(orderBytes(*human) == humanOrders && orderBytes(*unknown) == unknownOrders && orderBytes(*held) == heldOrders,
                "City field choice replaced Human/queued or unresolved Unknown orders");
        MissionKnowledgeProbe::unclaimed(*w.game, *human); MissionKnowledgeProbe::unclaimed(*w.game, *unknown); MissionKnowledgeProbe::unclaimed(*w.game, *held);
    }
    require(w.bot->manageHarvesterSafety(worker), "City field choice never dispatched its real worker");
    w.bot->setRole(AIRole::Off);
    const Coord goal = w.bot->harvesterSafety.at(worker->getObjectID()).plannedDestination;
    require(worker->getDestination() == goal && worker->getAttackMode() == HARVEST,
            "City field decision never reached a native harvest move");
    if (honest) require(MissionKnowledgeProbe::claimed(*w.game, *worker, *w.bot).goal == goal, "City field dispatch lost its actual bot issuer");
    else require(w.game->getQuantBotKnowledge().empty(), "Legacy city field choice allocated honest knowledge");
    until(*w.game, 10000, [&] { return worker->getLocation() != start; }, "City field dispatch never physically moved");
    if (history == 1 && input == 0 && !structure) {
        until(*w.game, 60000, [&] { return worker->getAmountOfSpice() > 0; }, "Observed threat diversion never reached real harvesting");
        require(worker->getLocation() == goal, "Diverted worker harvested a different field");
    }
    SDL_Log("SUPPORT_KNOWLEDGE_CASE: input=%d history=%d structure=%d fog=%d enabled=%d goal=%d,%d native_move=1 human_unknown_preserved=%d",
            input, history, int(structure), int(fog), int(enabled), goal.x, goal.y, int(honest));
    return goal;
}
void run() {
    const Coord near(20, 28), safe(10, 42);
    require(fieldChoice(0, 0) == near && fieldChoice(1, 0) == near && fieldChoice(2, 0) == near,
            "Unseen live/move/dead inputs changed the real city field choice");
    require(fieldChoice(0, 1) == safe && fieldChoice(3, 1) == safe,
            "Observed city threat was ignored or its private intent changed field dispatch");
    require(fieldChoice(0, 2) == safe && fieldChoice(1, 2) == safe && fieldChoice(2, 2) == safe,
            "Hidden movement, HP or death changed remembered city danger");
    require(fieldChoice(2, 3) == near && fieldChoice(2, 3, true) == safe && fieldChoice(2, 4, true) == near,
            "Mobile expiry or legitimate turret footprint recheck did not change real field dispatch");
    require(fieldChoice(4, 0) == near && fieldChoice(5, 0) == near, "Hidden depletion/live resources changed the remembered-field dispatch");
    fieldChoice(6, 0);
    require(fieldChoice(0, 0, false, false) == safe && fieldChoice(0, 0, false, true, false) == safe,
            "Fog-OFF or default-OFF lost its legacy full-knowledge city field choice");
    SDL_Log("SUPPORT_KNOWLEDGE_PASS: city production/trips/harvest, hidden unit/resource equality, memory/expiry/recheck, private intent, Human/Unknown, legacy scopes");
}
} // namespace SupportKnowledgeProbe
