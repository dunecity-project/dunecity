// Native raid/transport/field decisions with natural team vision; no vision or authority edits.
#include <units/Carryall.h>
#include <units/Harvester.h>

namespace HarvesterKnowledgeProbe {
using namespace TeamKnowledgeProbe;
using MissionKnowledgeProbe::observes;
using MissionKnowledgeProbe::orderBytes;
using MissionKnowledgeProbe::claimed;

struct RaidWorld : Fixture {
    House *own, *enemy;
    QuantBot* bot;
    UnitBase* scout;
    std::array<UnitBase*, 4> raiders;
    std::shared_ptr<QuantBotConfig> config;
    explicit RaidWorld(Coord scoutAt = Coord(45, 45)) {
        require(ModManager::instance().setActiveMod("vanilla"), "Raid fixture needs vanilla");
        auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        options.fogOfWar = true; options.startWithExploredMap = false;
        options.immortalHumanPlayer = true; options.manualCarryallDrops = true;
        options.researchLab = false; options.instantBuild = false; options.concreteRequired = false;
        GameInitSettings init("harvester-knowledge.ini", TechProductionProbe::mapText(HOUSE_HARKONNEN), true, options);
        init.randomSeed = 42;
        GameInitSettings::HouseInfo owner(HOUSE_HARKONNEN, 1), rival(HOUSE_ATREIDES, 2);
        owner.addPlayerInfo({"Autonomous raid bot", "qBotHard"});
        rival.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        init.addHouseInfo(owner); init.addHouseInfo(rival); start(init);
        own = game->getHouse(HOUSE_HARKONNEN); enemy = game->getHouse(HOUSE_ATREIDES); bot = botFor(*own);
        configure(*bot, true);
        config = std::make_shared<QuantBotConfig>(bot->botConfig());
        config->force.harvesterRaid = true; config->force.harvesterRaidLevel = 1;
        config->force.airliftHarvesterDrop = false; config->force.airliftPerimeterDrop = false;
        config->force.airliftHarvesterDropEverywhere = true; config->force.airliftRaidGroup = 2;
        bot->configOverride = config;
        for (int i = 0; i < 4; ++i) {
            raiders[i] = spawn(*own, Unit_Quad, Coord(8 + i, 15));
            MissionKnowledgeProbe::completedBotMove(*game, *bot, *raiders[i], Coord(8 + i, 17));
            require(bot->defenceOrdersAllowed(raiders[i]), "Raid rally retained Human/queued control");
        }
        scout = spawn(*own, Unit_Devastator, scoutAt);
        require(!bot->isAlliedWithHuman() && game->gameType == GameType::CustomGame,
                "Raid proof needs a genuinely autonomous Custom house, not altered human eligibility");
    }
    QuantBot::HarvesterRaidPlan raid() {
        bot->setRole(AIRole::Both); const auto plan = bot->planHarvesterRaid(); bot->setRole(AIRole::Off); return plan;
    }
    void orders() { bot->setRole(AIRole::Both); bot->checkAllUnits(); bot->setRole(AIRole::Off); }
    void hold(UnitBase& unit) {
        bot->doMove2Pos(&unit, unit.getX(), unit.getY(), false); bot->doSetAttackMode(&unit, HOLD);
    }
    void refresh() { TeamKnowledgeProbe::refresh(*game, *bot); }
};

void groundRaid() {
    RaidWorld world;
    auto* worker = spawn(*world.enemy, Unit_Harvester, Coord(45, 46));
    auto* never = spawn(*world.enemy, Unit_Harvester, Coord(22, 20));
    world.refresh();
    require(observes(*worker, world.own->getTeamID()) && !observes(*never, world.own->getTeamID()),
            "Ground raid positive/never-seen controls were not naturally separated");
    const auto seen = world.raid();
    require(seen.ready() && seen.target.id == worker->getObjectID(), "Known economy proxy did not choose the observed worker");
    world.orders();
    require(world.bot->forceStats.raidOrders >= 2 && seen.members[0]->getTarget() == worker,
            "Visible raid never activated the native forced attack");
    for (auto* unit : world.raiders) world.hold(*unit);
    move(*world.game, *world.scout, Coord(54, 38)); world.refresh();
    const auto memory = world.raid();
    require(memory.ready() && !observes(*worker, world.own->getTeamID()), "Raid worker did not enter natural fog");
    worker->doMove2Pos(35, 46, true);
    until(*world.game, [&] { return worker->getLocation() == Coord(35, 46); }, "Hidden worker did not move natively");
    worker->setHealth(worker->getMaxHealth() / 2); never->destroy(); world.refresh();
    const auto unchanged = world.raid();
    require(unchanged.target.id == memory.target.id && sameObservation(unchanged.target, memory.target),
            "Hidden movement, health or never-seen membership changed the economic raid target");
    world.orders();
    require(memory.members[0]->getDestination() == memory.target.location && memory.members[0]->wasForced(),
            "Remembered ground raid failed to issue its native move to last-known coordinates");
    const auto hiddenOrders = orderBytes(*memory.members[0]);
    worker->destroy(); world.orders();
    require(orderBytes(*memory.members[0]) == hiddenOrders && world.raid().target.id == memory.target.id,
            "Hidden-live and hidden-absent workers changed the native raid decision");
    for (auto* unit : world.raiders) world.hold(*unit);
    move(*world.game, *world.scout, Coord(45, 45));
    auto* next = spawn(*world.enemy, Unit_Harvester, Coord(45, 46));
    auto* guard = spawn(*world.enemy, Unit_Quad, Coord(45, 48));
    world.refresh(); world.config->force.harvesterRaidLevel = 2;
    require(observes(*guard, world.own->getTeamID()) && !world.raid().ready(), "Observed protection did not veto the exposed-worker raid");
    guard->doMove2Pos(45, 60, true);
    until(*world.game, [&] { return guard->getLocation() == Coord(45, 60); }, "Guard did not leave sight naturally");
    world.refresh();
    require(!observes(*guard, world.own->getTeamID()) && !world.raid().ready(), "Remembered mobile protection was discarded under fog");
    guard->destroy(); world.refresh();
    require(!world.raid().ready(), "Hidden guard destruction erased legitimate protection");
    advance(*world.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000); world.refresh();
    const auto expired = world.raid();
    require(expired.ready() && expired.target.id == next->getObjectID(), "Expired mobile protection permanently held the raid at home");
    SDL_Log("HARVESTER_KNOWLEDGE_CASE: root=ground attacks=%d hidden_move=1 hidden_absent=1 protection_expired=1", world.bot->forceStats.raidOrders);
}

void airliftRaid() {
    RaidWorld world;
    world.config->force.airliftHarvesterDrop = true; world.config->force.harvesterRaid = false;
    world.config->force.airliftRaidGroup = 3; // One planned passenger is genuinely taken over before dispatch.
    auto* worker = spawn(*world.enemy, Unit_Harvester, Coord(45, 46));
    place(*world.own, Structure_WindTrap, Coord(8, 12));
    std::array<BuilderBase*, 2> factories;
    for (int i = 0; i < 2; ++i)
        factories[i] = static_cast<BuilderBase*>(place(*world.own, Structure_HighTechFactory, Coord(8 + i * 4, 4 + i * 4)));
    const auto buyCarryalls = [&] {
        const int before = world.own->getNumItems(Unit_Carryall);
        for (auto* factory : factories) {
            world.bot->doProduceItem(factory, Unit_Carryall);
            require(world.own->hasPower() && factory->getProductionQueueSize() == 1,
                "Funded native raid fleet production lacked power, tech or an accepted purchase");
        }
        MissionKnowledgeProbe::until(*world.game, 90000,
            [&] { return world.own->getNumItems(Unit_Carryall) == before + 2; },
            "Parallel paid native Carryalls never deployed");
        for (const auto* unit : unitList) if (unit->getOwner() == world.own && unit->getItemID() == Unit_Carryall) {
            claimed(*world.game, *unit, *world.bot);
            require(world.bot->defenceOrdersAllowed(unit), "Paid Carryall retained a Human or queued order");
        }
    };
    buyCarryalls();
    place(*world.enemy, Structure_Wall, Coord(44, 45));
    auto* rocket = place(*world.enemy, Structure_RocketTurret, Coord(43, 47));
    world.refresh();
    require(observes(*rocket, world.own->getTeamID()), "Airlift AA positive control was not observed");
    move(*world.game, *world.scout, Coord(54, 38)); world.refresh();
    rocket->destroy(); world.refresh();
    require(!world.bot->planAirliftRaid() && world.bot->airliftStats.raidNoTarget > 0,
            "Remembered hidden AA did not block the real raid planner");
    move(*world.game, *world.scout, Coord(45, 45)); world.refresh();
    move(*world.game, *world.scout, Coord(54, 38)); advance(*world.game, 21000); world.refresh();
    require(!observes(*worker, world.own->getTeamID()) && !tileSeen(Coord(45, 45), world.own->getTeamID()),
            "Airlift memory/landing controls did not naturally fog over");
    auto* unseen = spawn(*world.enemy, Unit_Tank, Coord(45, 45));
    require(world.bot->planAirliftRaid() && world.bot->airliftRaid.point == Coord(45, 45)
        && world.bot->knownEnemyKnowledge().hasKnownBuildingAt(Coord(44, 45)),
        "Landing planner used unseen occupancy or forgot a remembered building footprint");
    unseen->setHealth(unseen->getMaxHealth() / 2); unseen->destroy();
    require(std::find(world.bot->airliftRaid.pending.begin(), world.bot->airliftRaid.pending.end(),
        world.raiders[0]->getObjectID()) != world.bot->airliftRaid.pending.end(),
        "Pending takeover control was never admitted to the real raid");
    buyCarryalls(); // Fresh paid service aircraft are ready together, rather than midway through a loiter return.
    world.own->addPlayer(std::make_unique<HumanPlayer>(world.own, "Raid takeover"));
    auto& human = MissionKnowledgeProbe::humanFor(*world.own);
    auto* pending = world.raiders[0];
    MissionKnowledgeProbe::moveCommand(human, *pending, Coord(16, 18));
    MissionKnowledgeProbe::unclaimed(*world.game, *pending);
    const auto pendingOrders = orderBytes(*pending);
    require(world.bot->airliftHarvesterDropActive(), "Human takeover silently disabled the enabled native raid control");
    world.bot->updateAirliftRaid();
    require(world.bot->airliftStats.raidUnits == 2 && world.bot->airliftStats.ordered == 2,
            "Remembered raid did not book two native carryall trips");
    require(orderBytes(*pending) == pendingOrders && !world.bot->airliftJobs.count(pending->getObjectID()),
            "Pending raid replaced the accepted Human route or retained a stale lift job");
    MissionKnowledgeProbe::until(*world.game, 120000, [&] {
        world.bot->trackAirliftJobs(); return world.bot->airliftStats.landed == 2;
    }, "Native raid flights never reached real landings");
    auto& job = world.bot->airliftJobs.at(world.raiders[1]->getObjectID());
    auto* actor = world.raiders[1];
    require(world.bot->continueAirliftRaid(actor, job) && observes(*worker, world.own->getTeamID())
        && actor->getTarget() == worker, "Landed visible positive control never received its native attack");
    for (auto* unit : world.raiders) if (unit != pending) world.hold(*unit);
    worker->doMove2Pos(30, 46, true);
    until(*world.game, [&] { return worker->getLocation() == Coord(30, 46); }, "Raid target did not leave landed vision naturally");
    require(!observes(*worker, world.own->getTeamID()), "Landed hidden-target control remained visible");
    const auto memory = contact(world.bot->knownEnemyKnowledge(), worker->getObjectID());
    require(world.bot->continueAirliftRaid(actor, job) && actor->getDestination() == memory.location
        && claimed(*world.game, *actor, *world.bot).goal == memory.location,
        "Landed raid failed to continue with a native remembered-location move");
    const auto hiddenOrders = orderBytes(*actor);
    worker->setHealth(worker->getMaxHealth() / 2); world.hold(*actor);
    require(world.bot->continueAirliftRaid(actor, job) && orderBytes(*actor) == hiddenOrders,
            "Hidden HP changed the landed continuation");
    worker->destroy(); world.hold(*actor);
    require(world.bot->continueAirliftRaid(actor, job) && orderBytes(*actor) == hiddenOrders,
            "Hidden death cancelled or retargeted the landed mission");
    MissionKnowledgeProbe::moveCommand(human, *actor, actor->getLocation() + Coord(4, 0));
    MissionKnowledgeProbe::unclaimed(*world.game, *actor);
    const auto humanOrders = orderBytes(*actor), pendingBeforeTrack = orderBytes(*pending);
    const int ordered = world.bot->airliftStats.ordered;
    require(!world.bot->continueAirliftRaid(actor, job) && orderBytes(*actor) == humanOrders,
            "Direct landed-raid continuation replaced an actual Human takeover");
    world.bot->trackAirliftJobs(); world.bot->updateAirliftRaid();
    require(!world.bot->airliftJobs.count(actor->getObjectID()) && orderBytes(*actor) == humanOrders
        && orderBytes(*pending) == pendingBeforeTrack && world.bot->airliftStats.ordered == ordered,
        "Relinquished landed/pending raid issued new input or retained stale ownership");
    SDL_Log("HARVESTER_KNOWLEDGE_CASE: root=airlift raids=%d trips=%d landed=%d hidden_continue=1 remembered_aa=1 pending_human_preserved=1 landed_human_released=1", world.bot->airliftStats.harvesterRaids, world.bot->airliftStats.raidUnits, world.bot->airliftStats.landed);
}

Coord safetyChoice(bool visible, bool absent) {
    RaidWorld world(Coord(19, 26));
    for (int x : {20, 21}) {
        currentGameMap->getTile(x, 28)->setType(Terrain_Sand); currentGameMap->getTile(x, 28)->setSpice(100);
    }
    MissionKnowledgeProbe::until(*world.game, 5000, [&] {
        return world.bot->knownSpiceAmount(Coord(20, 28)) == 100
            && world.bot->knownSpiceAmount(Coord(21, 28)) == 100;
    }, "Safety resources were not legitimately observed");
    if (!visible) {
        move(*world.game, *world.scout, Coord(45, 45));
        MissionKnowledgeProbe::until(*world.game, 30000, [&] {
            return currentGameMap->getTile(20, 28)->isFoggedByTeam(world.own->getTeamID());
        }, "Safety resource control did not naturally enter fog before the unseen threat");
    }
    auto* enemy = spawn(*world.enemy, Unit_Tank, Coord(20, 28));
    world.refresh();
    require(observes(*enemy, world.own->getTeamID()) == visible, "Safety threat control has the wrong natural vision");
    if (absent) { enemy->destroy(); world.refresh(); }
    auto* worker = static_cast<Harvester*>(spawn(*world.own, Unit_Harvester, Coord(8, 26)));
    world.bot->setRole(AIRole::Both);
    world.bot->doSetAttackMode(worker, HARVEST);
    MissionKnowledgeProbe::claimed(*world.game, *worker, *world.bot);
    require(world.bot->manageHarvesterSafety(worker), "Harvester safety never issued a real field/dispersal decision");
    world.bot->setRole(AIRole::Off);
    const Coord goal = world.bot->harvesterSafety.at(worker->getObjectID()).plannedDestination;
    require(worker->getDestination() == goal && goal.isValid(), "Safety decision never reached the native move");
    return goal;
}

void run() {
    groundRaid(); airliftRaid();
    const Coord hidden = safetyChoice(false, false), absent = safetyChoice(false, true), visible = safetyChoice(true, false);
    require(hidden == Coord(20, 28) && absent == hidden && visible != hidden,
            "Harvester safety leaked unknown live occupancy or ignored the observed positive threat");
    SDL_Log("HARVESTER_KNOWLEDGE_CASE: root=safety hidden_absent_equal=1 visible_threat_changes_field=1");
    SDL_Log("HARVESTER_KNOWLEDGE_PASS: roots=3");
}
} // namespace HarvesterKnowledgeProbe
