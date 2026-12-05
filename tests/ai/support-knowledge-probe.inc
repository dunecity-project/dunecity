#include <units/Harvester.h>
#include <structures/BuilderBase.h>
namespace SupportKnowledgeProbe {
using namespace TeamKnowledgeProbe;
using MissionKnowledgeProbe::observes; using MissionKnowledgeProbe::until; using MissionKnowledgeProbe::orderBytes;
GameInitSettings supportInit(bool fog) {
    auto init = MissionKnowledgeProbe::specializedInit("dunecity", HOUSE_HARKONNEN, false);
    auto options = init.getGameOptions(); options.fogOfWar = fog; options.startWithExploredMap = !fog;
    options.concreteRequired = false; options.garrisoningAndCapturing = false; options.maximumNumberOfHarvestersOverride = 8;
    auto map = init.getFiledata();
    map.insert(map.find("[STRUCTURES]"), "[Ordos]\nCredits=100000\nBrain=Team3\n[Fremen]\nCredits=100000\nBrain=Team4\n");
    map += "ID002=Ordos,Const Yard,256,564\nID003=Fremen,Const Yard,256,2612\n";
    for (const Coord origin : {Coord(20, 28), Coord(10, 42)}) for (int y = origin.y; y < origin.y + 3; ++y) {
        char row[16]; std::snprintf(row, sizeof(row), "%03d=", y); map.replace(map.find(row) + 4 + origin.x, 3, "~~~");
    }
    const auto seats = init.getHouseInfoList(); init.clearHouseInfo();
    for (const auto [house, team] : {std::pair{HOUSE_ORDOS, 3}, std::pair{HOUSE_FREMEN, 4}}) {
        GameInitSettings::HouseInfo seat(house, team); seat.addPlayerInfo({"Passive field rival", HUMANPLAYERCLASS}); init.addHouseInfo(seat);
    }
    for (const auto& seat : seats) init.addHouseInfo(seat); // Keep the real local-human seat last.
    init.setScenarioData(map); init.setGameOptions(options);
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
    // HOLD workers still search for spice and would crowd the near field despite this enclosure.
    Command(MissionKnowledgeProbe::humanFor(*w.own).getPlayerID(), CMD_UNIT_SETMODE, parked->getObjectID(), STOP).executeCommand();
    const auto parkedOrders = orderBytes(*parked);
    auto* refinery = place(*w.own, Structure_Refinery, Coord(8, 22));
    auto* scout = spawn(*w.own, Unit_MCV, input == 6 ? Coord(18, 22) : history ? Coord(23, 27) : Coord(42, 5));
    UnitBase* fieldScout = nullptr;
    if (input != 6) { fieldScout = spawn(*w.own, Unit_MCV, Coord(21-scout->getViewRange(), 27)); spawn(*w.own, Unit_MCV, Coord(10, 43)); }
    ObjectBase* threat = structure ? static_cast<ObjectBase*>(place(*w.enemy, Structure_GunTurret, Coord(23, 29)))
                                 : static_cast<ObjectBase*>(spawn(*w.enemy, Unit_Tank, input == 6 ? Coord(20, 28) : Coord(23, 29)));
    Uint32 threatID = threat->getObjectID();
    advance(*w.game, 2100);
    require(!fog || observes(*threat, team) == (history != 0), "Support threat controls lack distinct natural sight");
    const bool honest = enabled && fog;
    auto fieldsKnown = [&] {
        for (const Coord at : {Coord(20, 28), Coord(10, 42)})
            if (w.bot->knownEnemyKnowledge().spiceAmount(at, w.game->getGameCycleCount()).value_or(0) <= 0) return false;
        return true;
    };
    if (honest && input != 6) until(*w.game, 20000, fieldsKnown, "Resource scouts never earned the two field observations");
    const Contact saved = honest && history ? contact(w.bot->knownEnemyKnowledge(), threatID) : Contact{};
    if (history >= 2) {
        move(*w.game, *scout, Coord(42, 5)); until(*w.game, 30000, [&] { return !observes(*threat, team); }, "Support scout never left natural sight");
        frozen(w.bot->knownEnemyKnowledge(), saved);
    }
    if (input == 1) {
        threat->setHealth(threat->getMaxHealth() / 2); move(*w.game, *static_cast<UnitBase*>(threat), Coord(40, 35));
        require(!observes(*threat, team), "Support moved-threat input became visible");
    } else if (input == 2) {
        threat->destroy();
        // StructureBase::destroy ejects Soldiers; this arm tests an empty footprint, not a surviving defender.
        for (auto it = unitList.begin(); it != unitList.end();) {
            auto* survivor = *it;
            ++it;
            if (survivor->getOwner() == w.enemy && survivor->getItemID() == Unit_Soldier) survivor->destroy();
        }
    }
    if (honest && history == 2) frozen(w.bot->knownEnemyKnowledge(), saved);
    if (input == 4 || input == 5) {
        move(*w.game, *fieldScout, Coord(5, 42)); until(*w.game, 30000, [&] { return !tileSeen(Coord(20, 28), team); }, "Resource field never entered natural fog");
        if (input == 4) for (int y = 28; y < 31; ++y) for (int x = 20; x < 23; ++x) currentGameMap->getTile(x, y)->setSpice(0);
    }
    if (history >= 3) {
        advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
        if (structure) frozen(w.bot->knownEnemyKnowledge(), saved);
        else require(!w.bot->knownEnemyKnowledge().contacts.count(threatID), "Expired support mobile threat remained known");
    }
    if (honest && history >= 3) until(*w.game, 20000, fieldsKnown, "Visible resources were not refreshed by the bounded shared observer");
    if (history == 4) {
        move(*w.game, *scout, Coord(23, 27));
        until(*w.game, 30000, [&] { return footprintSeen(saved, team) && !w.bot->knownEnemyKnowledge().contacts.count(threatID); }, "Support reconnaissance never disproved the empty turret footprint");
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
            for (auto* unit : unitList) if (unit->getOwner() == w.own && unit->getItemID() == Unit_Harvester && unit != parked) worker = static_cast<Harvester*>(unit);
            return worker != nullptr;
        }, "Normal native factory production never delivered the support worker");
    } else {
        worker = static_cast<Harvester*>(spawn(*w.own, Unit_Harvester, Coord(11, 28)));
        // The real Harvest order admits this worker before its first field decision.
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
        require(orderBytes(*parked) == parkedOrders && parked->getAttackMode() == STOP && !w.game->getQuantBotMissionAuthority().find(parked->getObjectID()), "Safety recovery commandeered a Human STOP");
        SDL_Log("SUPPORT_KNOWLEDGE_CASE: input=6 actual_production=1 safety_stop_expired=1 capacity_not_collapsed=1 native_harvest_progress=1");
        return Coord::Invalid();
    }
    std::array<UnitBase*, 4> protectedWorkers{spawn(*w.own, Unit_Harvester, Coord(8, 34)), spawn(*w.own, Unit_Harvester, Coord(8, 36)), spawn(*w.own, Unit_Harvester, Coord(8, 38)), parked};
    auto& player = MissionKnowledgeProbe::humanFor(*w.own);
    MissionKnowledgeProbe::moveCommand(player, *protectedWorkers[0], Coord(14, 34)); MissionKnowledgeProbe::queueMove(player, *protectedWorkers[0], Coord(16, 34));
    protectedWorkers[1]->doMove2Pos(14, 36, true);
    std::array<std::string, 4> orders;
    for (size_t i = 0; i < orders.size(); ++i) orders[i] = orderBytes(*protectedWorkers[i]);
    if (honest) require(orderBytes(*parked) == parkedOrders && parked->getAttackMode() == STOP, "Native setup cycles resumed or changed the early Human STOP");
    if (input == 3) static_cast<UnitBase*>(threat)->doAttackObject(refinery, true);
    w.bot->doSetAttackMode(worker, STOP); // Decide from a real controller pause, not an autonomous harvest already in flight.
    w.bot->setRole(AIRole::Both);
    require(w.game->isCitySimEnabled() && w.bot->citySpiceFfaScope(4), "Support fixture bypassed real city/spice/FFA eligibility");
    if (honest) {
        for (size_t i = 0; i < orders.size(); ++i) {
            w.bot->manageHarvesterSafety(static_cast<Harvester*>(protectedWorkers[i]));
            require(orderBytes(*protectedWorkers[i]) == orders[i], "City field choice replaced Human/STOP/queued or unresolved Unknown orders");
            MissionKnowledgeProbe::unclaimed(*w.game, *protectedWorkers[i]);
        }
    }
    require(w.bot->manageHarvesterSafety(worker), "City field choice never dispatched its real worker");
    w.bot->setRole(AIRole::Off); const Coord goal = w.bot->harvesterSafety.at(worker->getObjectID()).plannedDestination;
    require(worker->getDestination() == goal && worker->getAttackMode() == HARVEST, "City field decision never reached a native harvest move");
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
    struct Case { int input, history; bool structure = false, fog = true, enabled = true; };
    struct Group { std::initializer_list<Case> cases; Coord expected; const char* failure; };
    for (const auto& group : {
            Group{{{0,0}, {1,0}, {2,0}}, near, "Unseen live/move/dead inputs changed the real city field choice"},
            Group{{{0,1}, {3,1}}, safe, "Observed city threat was ignored or its private intent changed field dispatch"},
            Group{{{0,2}, {1,2}, {2,2}}, safe, "Hidden movement, HP or death changed remembered city danger"},
            Group{{{2,3}, {2,4,true}}, near, "Mobile expiry or legitimate turret footprint recheck did not change real field dispatch"},
            Group{{{2,3,true}}, safe, "Expired turret memory lost its persistent field danger"},
            Group{{{4,0}, {5,0}}, near, "Hidden depletion/live resources changed the remembered-field dispatch"},
            Group{{{0,0,false,false}, {0,0,false,true,false}}, safe, "Fog-OFF or default-OFF lost its legacy full-knowledge city field choice"}})
        for (const auto& c : group.cases) require(fieldChoice(c.input, c.history, c.structure, c.fog, c.enabled) == group.expected, group.failure);
    fieldChoice(6, 0);
    SDL_Log("SUPPORT_KNOWLEDGE_PASS: city production/trips/harvest, hidden unit/resource equality, memory/expiry/recheck, private intent, Human/Unknown, legacy scopes");
}
} // namespace SupportKnowledgeProbe
