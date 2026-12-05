// Test executable only: ordinary starting kits, real bot updates, funded queues and births.
#include <players/QuantBotBuildPass.h>
#include <fstream>
#include <map>
#include <string_view>
#include <set>
#include <units/Carryall.h>

namespace AntiRushProbe {
using TechProductionProbe::require;
using Json = AgentSeat::Json;
using Force = QuantBotConfig::ForceSettings;
constexpr std::array<bool Force::*, 2> switches{{&Force::rushArmySpending, &Force::rushUpgradeDelay}};
constexpr std::array<const char*, 2> events{{"rush_army_spending", "rush_upgrade_hold"}};

struct Result {
    std::map<std::string, int> fired;
    int militaryBuilt = 0, basicBuilt = 0, workers = 0;
    int earlyProducerUpgrades = 0;
    int producerUpgrades = 0;
    bool emptyArmyOpening = false;
    Uint32 firstWaveCycle = 0;
    int firstWaveValue = 0, firstWaveMembers = 0, marched = 0;
    Uint32 thirdRefineryCycle = 0;
    int militaryBeforeThirdRefinery = 0, factoryWorkersBefore30 = 0;
    int completedRefineries = 0, freeRefineryWorkersArrived = 0;
    bool thirdRefineryBornFullHealth = false;
    Uint32 firstAdequateArmyCycle = 0, firstHighTechCycle = 0;
    Uint32 firstCarryallCycle = 0, firstPaidCarryallOrderCycle = 0;
    int highTechBuilt = 0;
    int refineryOrders = 0, fourthRefineryOrderArmy = -1;
    std::uint64_t digest = 0;
    std::array<int, 3> mcvArmyAt{}, mcvHomeAt{};
    int mcvHomeAtLaunch = 0, mcvRecoveredWorkers = 0;
    Uint32 mcvWorkerLoss = 0;
    bool mcvScope = false;
};

Result play(const char* playerClass, HOUSETYPE side, int arm, int seconds = 180, int army = 0,
            const char* base = "medium", bool firstWave = false, bool guard = true, bool baseTempo = false,
            bool thirdRefinery = false, bool transportDelay = false, int mcvMask = 0,
            const char* mod = "vanilla", bool loseMcvWorker = false) {
    require(!currentGame, "Anti-rush worlds cannot overlap engine globals");
    require(ModManager::instance().setActiveMod(mod), "Anti-rush requested mod missing");
    const bool mcvFixture = std::getenv("BALANCE_MCV_RUSH_PROBE") != nullptr;
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = mcvFixture;
    options.startWithExploredMap = !mcvFixture;
    options.immortalHumanPlayer = true;
    options.instantBuild = false;
    if (!mcvFixture) options.researchLab = false;
    if (mcvFixture) options.concreteRequired = true;
    options.maximumNumberOfHarvestersOverride = 0;
    options.maximumNumberOfUnitsOverride = 0;
    const auto skirmish = ScenarioMatch::parseSkirmish(std::string("size=64,base=") + base + ",army=" + std::to_string(army)
        + (mcvFixture ? ",city=0,seed=42,tech=8,credits=2000,symmetric=1"
                      : ",city=0,seed=7301,tech=9,credits=3000,symmetric=1"), 2);
    auto init = ScenarioMatch::makeSkirmishInit(skirmish, options);
    init.randomSeed = side == HOUSE_HARKONNEN ? 42 : 43;
    init.setMultiplePlayersPerHouse(false);
    const HOUSETYPE opposite = side == HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN;
    GameInitSettings::HouseInfo own(side, 1), enemy(opposite, 2);
    own.addPlayerInfo({"Anti-rush QuantBot", playerClass});
    enemy.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    init.addHouseInfo(own);
    init.addHouseInfo(enemy);
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    struct Cleanup {
        std::unique_ptr<Game>& game;
        ~Cleanup() { game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr; }
    } cleanup{game};
    game->bReplay = true;
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();
    game->bPause = false;
    // The CY generator supplies MCVs; use its native first-click deployment.
    if (std::string_view(base) == "cy") ScenarioMatch::deployMcvs(*game);
    auto* owner = game->getHouse(side);
    QuantBot* bot = nullptr;
    for (const auto& player : owner->getPlayerList())
        if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
    const bool fortress = std::string_view(base) == "fortress";
    const bool bareYard = std::string_view(base) == "cy";
    const bool mcvOnly = std::string_view(base) == "none";
    if (mcvOnly)
        require(bot && owner->getNumItems(Unit_MCV) == 1 && owner->getNumStructures() == 0
            && (army == 0 ? bot->militaryUnitValue() == 0 : bot->militaryUnitValue() > 0),
            "MCV-only fixture did not start with one MCV and the declared army");
    else if (bareYard)
        require(bot && owner->getNumItems(Structure_ConstructionYard) == 1
            && owner->getNumItems(Structure_Refinery) == 0 && !owner->hasHeavyFactory()
            && owner->getNumItems(Structure_LightFactory) == 0, "Bare-yard fixture contains working factories");
    else
        require(bot && owner->getNumItems(Structure_Refinery) == (fortress ? 3 : 2) && owner->hasHeavyFactory(),
            "Anti-rush fixture must use the requested ordinary starting kit");
    auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
    for (size_t i = 0; i < switches.size(); ++i) config->force.*switches[i] = arm == int(i) || arm == int(switches.size());
    bot->configOverride = config;
    config->force.rushFirstWave = firstWave;
    config->force.rushStartKitGuard = guard;
    config->force.rushThirdRefinery = thirdRefinery;
    config->force.rushTransportDelay = transportDelay;
    if (mcvFixture) {
        const char* baseline = std::getenv("BALANCE_MCV_RUSH_BASELINE");
        require(baseline && config->applyOverrides(baseline), "MCV fixture needs the actual Air dev baseline");
        config->force.rushMcvArmySpending = (mcvMask & 1) != 0;
        config->force.rushMcvGarrison = (mcvMask & 2) != 0;
        config->force.rushMcvFirstWave = (mcvMask & 4) != 0;
    }
    if (baseTempo) {
        require(!bot->strategyPicked, "Readiness fixture must choose its tempo before the first AI update");
        config->strategy.random = false;
        config->strategy.fixedTempo = QuantBotStrategy::Tempo::Base;
    }
    // The standard7301 kit has two refineries but ONE harvester, not two.
    // Its mandatory worker recovery may be paid or supplied by the new refinery.
    // Attribute the free arrival from actual new active workers minus factory births;
    // neither a third-worker total nor a ban on mandatory recovery proves that source.
    std::set<Uint32> initialWorkers, newWorkersArrived;
    const int builtRefineriesBefore = owner->getNumBuiltItems(Structure_Refinery);
    for (const auto* unit : unitList)
        if (unit->getOwner() == owner && unit->getItemID() == Unit_Harvester)
            initialWorkers.insert(unit->getObjectID());
    std::set<Uint32> initialRefineries;
    for (const auto* structure : structureList)
        if (structure->getOwner() == owner && structure->getItemID() == Structure_Refinery)
            initialRefineries.insert(structure->getObjectID());
    std::array<int, UnitMixPolicy::kSlots> before{};
    for (size_t i = 0; i < before.size(); ++i) before[i] = owner->getNumBuiltItems(TechProductionProbe::vehicles[i]);
    const int initialHighTechBuilt = owner->getNumBuiltItems(Structure_HighTechFactory);
    // Initial-kit scope is captured by the real controller update, not its constructor.
    while (bot->initialMilitaryValue < 0 && game->getGameCycleCount() < MILLI2CYCLES(3000))
        game->updateGameState();
    require(bot->initialMilitaryValue >= 0, "Native controller did not capture its starting kit");
    if (mcvFixture) {
        const bool eligible = std::string_view(mod) == "dunecity" && mcvOnly && army == 0
            && std::string_view(playerClass) != "qBotEasy";
        require(bot->mcvRushStart() == eligible, "MCV scope did not match the real native starting kit/mode/tier");
        require(bot->mcvRushFirstWaveActive() == (eligible && (mcvMask & 4)),
            "MCV first-wave switch is not independently gated");
        if (eligible && (mcvMask & 4)) {
            require(bot->rushFirstWaveReadiness(800) == 800, "MCV commander delayed a smaller native wave");
            require(bot->rushFirstWaveReadiness(int64_t{3000000000}) == 900,
                "MCV commander narrowed readiness before relaxing its first gate");
            const auto launched = bot->customWave.launched;
            const bool guardWasActive = bot->mcvRushGarrisonActive();
            bot->customWave.launched = 1;
            require(!bot->mcvRushFirstWaveActive()
                && bot->rushFirstWaveReadiness(int64_t{3000000000}) == int64_t{3000000000},
                "MCV commander changed a later wave");
            require(bot->mcvRushGarrisonActive() == guardWasActive,
                "The MCV home guard retired when the first wave left");
            bot->customWave.launched = launched;
            const auto cycle = game->gameCycleCount;
            game->gameCycleCount = MILLI2CYCLES(10 * 60000);
            require(bot->mcvRushFirstWaveActive(), "MCV opening expired before a late factory could fund its force");
            game->gameCycleCount = cycle;
            const auto mode = bot->gameMode;
            bot->gameMode = QuantBot::GameMode::Campaign;
            require(!bot->mcvRushStart(), "MCV opening acted in a campaign");
            bot->gameMode = mode;
        }
    }
    if (transportDelay && !bareYard && !fortress && army == 0 && std::string(playerClass) != "qBotEasy") {
        require(bot->rushTransportDelayActive(2399) && !bot->rushTransportDelayActive(2400),
            "Transport gate must release at the completed-army threshold, never queued value");
        const auto cycle = game->gameCycleCount;
        game->gameCycleCount = MILLI2CYCLES(7 * 60000);
        require(bot->rushTransportDelayActive(0), "Transport gate inherited the upgrade delay's deadline");
        game->gameCycleCount = cycle;
        const auto mode = bot->gameMode;
        bot->gameMode = QuantBot::GameMode::Campaign;
        require(!bot->rushTransportDelayActive(0), "Transport gate acted in a campaign");
        bot->gameMode = mode;
    }
    const bool easy = std::string(playerClass) == "qBotEasy";
    if (arm >= 0 && !easy && army == 0 && !fortress && !bareYard) {
        require(bot->rushOpeningActive(0), "Eligible opening switch is not active");
        require(!bot->rushOpeningActive(2400), "Army floor must release all opening experiments");
        const auto cycle = game->gameCycleCount;
        game->gameCycleCount = MILLI2CYCLES(6 * 60000);
        require(!bot->rushOpeningActive(0), "Six-minute deadline must release opening experiments");
        game->gameCycleCount = cycle;
        const auto mode = bot->gameMode;
        bot->gameMode = QuantBot::GameMode::Campaign;
        require(!bot->rushOpeningActive(0), "Anti-rush changes must never affect campaigns");
        bot->gameMode = mode;
        const auto launched = bot->customWave.launched;
        config->force.rushFirstWave = true;
        require(bot->rushFirstWaveActive(), "First-wave commander is not eligible");
        require(bot->rushFirstWaveReadiness(1200) == 1200, "Commander must not delay a native smaller launch");
        require(bot->rushFirstWaveReadiness(10000) == 2400, "Commander did not relax first-wave readiness");
        require(bot->rushFirstWaveReadiness(int64_t{3000000000}) == 2400,
            "Commander narrowed a scaled readiness value before applying its first-wave cap");
        bot->customWave.launched = 1;
        require(!bot->rushFirstWaveActive() && bot->rushFirstWaveReadiness(10000) == 10000,
            "Commander changed a later wave");
        require(bot->rushFirstWaveReadiness(int64_t{3000000000}) == int64_t{3000000000},
            "Commander narrowed a later-wave readiness value");
        bot->customWave.launched = launched;
        bot->gameMode = QuantBot::GameMode::Campaign;
        require(!bot->rushFirstWaveActive(), "First-wave commander acted in a campaign");
        bot->gameMode = mode;
        config->force.rushFirstWave = firstWave;
    }
    if (thirdRefinery && !easy && army == 0 && !fortress && !bareYard) {
        QuantBot::BuildPass admission(2399);
        admission.itemCount[Structure_Refinery] = 3;
        admission.itemCount[Unit_Harvester] = 2;
        require(bot->rushThirdRefineryHold(admission), "Fourth-refinery army hold is not active below its floor");
        admission.queuedMilitaryValue = 600;
        admission.militaryValue += admission.queuedMilitaryValue;
        require(bot->rushThirdRefineryHold(admission),
            "Queued army released the fourth refinery while completed surviving force was only2399");
        QuantBot::BuildPass ready(2400);
        ready.itemCount[Structure_Refinery] = 3;
        ready.itemCount[Unit_Harvester] = 2;
        require(!bot->rushThirdRefineryHold(ready), "Completed surviving army did not release the fourth refinery");
        admission.itemCount[Unit_Harvester] = 1;
        require(!bot->rushThirdRefineryHold(admission), "Fourth-refinery hold suppressed mandatory worker recovery");
        admission.itemCount[Unit_Harvester] = 2;
        config->force.rushThirdRefinery = false;
        require(!bot->rushThirdRefineryHold(admission), "Disabled refinery switch still held ordinary investment");
        config->force.rushThirdRefinery = true;
    }
    Result result;
    std::map<Uint32, bool> upgrading;
    std::map<Uint32, Coord> departure;
    std::set<Uint32> marched;
    const Uint32 end = MILLI2CYCLES(seconds * 1000);
    std::set<Uint32> removedMcvWorkers;
    while (game->getGameCycleCount() < end && !game->finished) {
        const bool restricted = arm == 1 && bot->rushOpeningActive(bot->militaryUnitValue())
            && bot->getAIHarvesterCount() >= 2;
        game->updateGameState();
        if (mcvFixture) {
            const Uint32 now = game->getGameCycleCount();
            for (size_t sample = 0; sample < result.mcvArmyAt.size(); ++sample)
                if (now == Uint32(MILLI2CYCLES((sample == 0 ? 3 : sample == 1 ? 5 : 8) * 60000))) {
                    result.mcvArmyAt[sample] = bot->militaryUnitValue();
                    result.mcvHomeAt[sample] = bot->mcvRushHomeArmyValue();
                }
            if (loseMcvWorker && !result.mcvWorkerLoss && now >= Uint32(MILLI2CYCLES(4 * 60000))) {
                std::vector<UnitBase*> workers;
                bool inactive = false;
                for (auto* unit : unitList)
                    if (unit->getOwner() == owner && unit->getItemID() == Unit_Harvester) {
                        workers.push_back(unit);
                        inactive |= !unit->isActive();
                    }
                // Use real native destruction only after all workers leave their
                // bays/transports; never edit a count or inject recovery money.
                if (!workers.empty() && !inactive) {
                    result.mcvWorkerLoss = now;
                    for (auto* worker : workers) {
                        removedMcvWorkers.insert(worker->getObjectID());
                        worker->destroy();
                    }
                }
            }
        }
        if (thirdRefinery)
            for (const auto* unit : unitList)
                if (unit->getOwner() == owner && unit->getItemID() == Unit_Harvester
                    && unit->isActive() && !initialWorkers.count(unit->getObjectID()))
                    newWorkersArrived.insert(unit->getObjectID());
        if (!result.thirdRefineryCycle && owner->getNumBuiltItems(Structure_Refinery) > builtRefineriesBefore) {
            result.thirdRefineryCycle = game->getGameCycleCount();
            for (size_t i = 0; i < before.size(); ++i)
                result.militaryBeforeThirdRefinery += owner->getNumBuiltItems(TechProductionProbe::vehicles[i]) - before[i];
            for (const auto* structure : structureList)
                if (structure->getOwner() == owner && structure->getItemID() == Structure_Refinery
                    && !initialRefineries.count(structure->getObjectID()))
                    result.thirdRefineryBornFullHealth = structure->getHealth() == structure->getMaxHealth();
        }
        if (!result.firstAdequateArmyCycle && bot->militaryUnitValue() >= 2400)
            result.firstAdequateArmyCycle = game->getGameCycleCount();
        if (!result.firstHighTechCycle && owner->getNumBuiltItems(Structure_HighTechFactory) > initialHighTechBuilt)
            result.firstHighTechCycle = game->getGameCycleCount();
        if (!result.firstCarryallCycle)
            for (const auto* unit : unitList)
                if (const auto* carrier = dynamic_cast<const Carryall*>(unit);
                    carrier && carrier->getOwner() == owner && carrier->isOwnedCarrier() && !carrier->isDropOfferer()) {
                    result.firstCarryallCycle = game->getGameCycleCount();
                    break;
                }
        if (!result.firstWaveCycle && bot->customWave.launched) {
            result.firstWaveCycle = bot->customWave.launched;
            for (const auto id : bot->customWave.members)
                if (const auto* unit = dynamic_cast<const UnitBase*>(bot->getObject(id))) {
                    departure.emplace(id, unit->getLocation());
                    ++result.firstWaveMembers;
                    result.firstWaveValue += currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price;
                }
            if (mcvFixture) result.mcvHomeAtLaunch = bot->mcvRushHomeArmyValue();
        }
        if (game->getGameCycleCount() % 64 == 0)
            for (const auto& [id, origin] : departure)
                if (const auto* unit = dynamic_cast<const UnitBase*>(bot->getObject(id)); unit && unit->isActive()
                    && std::abs(unit->getLocation().x-origin.x) + std::abs(unit->getLocation().y-origin.y) >= 6)
                    marched.insert(id);
        for (const auto* structure : structureList) {
            const auto* builder = dynamic_cast<const BuilderBase*>(structure);
            if (!builder || structure->getOwner() != owner || builder->getItemID() == Structure_ConstructionYard) continue;
            if (builder->isUpgrading() && !upgrading[builder->getObjectID()]) {
                ++result.producerUpgrades;
                if (restricted) ++result.earlyProducerUpgrades;
            }
            upgrading[builder->getObjectID()] = builder->isUpgrading();
        }
    }
    for (size_t i = 0; i < before.size(); ++i) {
        const auto item = TechProductionProbe::vehicles[i];
        const int built = owner->getNumBuiltItems(item) - before[i];
        result.militaryBuilt += built;
        if (item == Unit_Tank || TechProductionProbe::light(item)) result.basicBuilt += built;
    }
    result.workers = bot->getAIHarvesterCount();
    result.emptyArmyOpening = bot->rushOpeningActive(0);
    result.marched = int(marched.size());
    result.digest = ProbeDigest::deep(*game);
    result.mcvScope = mcvFixture && bot->mcvRushStart();
    if (result.mcvWorkerLoss)
        for (const auto* worker : unitList)
            if (worker->getOwner() == owner && worker->getItemID() == Unit_Harvester && worker->isActive()
                && !removedMcvWorkers.count(worker->getObjectID())) ++result.mcvRecoveredWorkers;
    result.completedRefineries = owner->getNumBuiltItems(Structure_Refinery) - builtRefineriesBefore;
    int factoryWorkerBirths = 0;
    result.highTechBuilt = owner->getNumBuiltItems(Structure_HighTechFactory) - initialHighTechBuilt;
    auto& logger = AITelemetry::log();
    require(logger.enabled(), "Anti-rush activation assertions require the real decision log");
    logger.stream.flush();
    std::ifstream input(logger.path());
    std::string line;
    while (std::getline(input, line)) {
        const auto row = Json::parse(line);
        if (row.has("house") && row.at("house").integer() == side && row.has("event")) {
            ++result.fired[row.at("event").text()];
            if (!result.firstPaidCarryallOrderCycle && row.at("event").text() == "production_order"
                && row.at("data").at("item").integer() == Unit_Carryall
                && row.at("data").at("accepted").integer() == 1)
                result.firstPaidCarryallOrderCycle = static_cast<Uint32>(row.at("cycle").integer());
            if (row.at("event").text() == "unit_produced") {
                const auto& data = row.at("data");
                if (data.at("item").integer() == Unit_Harvester)
                    if (const auto* builder = bot->getObject(Uint32(data.at("builder").integer()));
                        builder && builder->getItemID() == Structure_HeavyFactory) {
                        ++factoryWorkerBirths;
                        if (row.at("cycle").integer() <= MILLI2CYCLES(30000)) ++result.factoryWorkersBefore30;
                    }
            }
        }
        if (row.has("house") && row.at("house").integer() == side && row.has("event")
            && row.at("event").text() == "production_order") {
            const auto& data = row.at("data");
            if (data.at("item").integer() == Structure_Refinery && data.at("accepted").integer()) {
                ++result.refineryOrders;
                if (result.refineryOrders == 2)
                    result.fourthRefineryOrderArmy = int(data.at("state").at("completed_military").integer());
            }
        }
    }
    result.freeRefineryWorkersArrived = thirdRefinery ? int(newWorkersArrived.size()) - factoryWorkerBirths : 0;
    const auto fired = [&](const char* event) {
        const auto found = result.fired.find(event);
        return found == result.fired.end() ? 0 : found->second;
    };
    SDL_Log("ANTI_RUSH_CASE: class=%s house=%d arm=%d army=%d base=%s military_built=%d basic_built=%d workers=%d producer_upgrades=%d premature_upgrades=%d empty_army_opening=%d spend=%d delay=%d digest=%llu",
        playerClass, side, arm, army, base, result.militaryBuilt, result.basicBuilt, result.workers,
        result.producerUpgrades, result.earlyProducerUpgrades, int(result.emptyArmyOpening),
        fired(events[0]), fired(events[1]), static_cast<unsigned long long>(result.digest));
    SDL_Log("FIRST_WAVE_CASE: class=%s house=%d on=%d guard=%d cycle=%u members=%d value=%d marched=%d fired=%d",
        playerClass, side, int(firstWave), int(guard), result.firstWaveCycle, result.firstWaveMembers,
        result.firstWaveValue, result.marched, fired("rush_first_wave"));
    SDL_Log("THIRD_REFINERY_CASE: class=%s house=%d on=%d cycle=%u military_parallel=%d workers=%d factory_workers_before30=%d fired=%d completed=%d free_workers_arrived=%d",
        playerClass, side, int(thirdRefinery), result.thirdRefineryCycle, result.militaryBeforeThirdRefinery,
        result.workers, result.factoryWorkersBefore30, fired("rush_third_refinery"),
        result.completedRefineries, result.freeRefineryWorkersArrived);
    SDL_Log("TRANSPORT_DELAY_CASE: class=%s house=%d on=%d holds=%d high_tech=%d first_tech=%u first_adequate_army=%u military_built=%d first_paid_carryall_order=%u first_owned_carryall=%u",
        playerClass, side, int(transportDelay), fired("rush_transport_hold"), result.highTechBuilt,
        result.firstHighTechCycle, result.firstAdequateArmyCycle, result.militaryBuilt,
        result.firstPaidCarryallOrderCycle, result.firstCarryallCycle);
    SDL_Log("THIRD_REFINERY_BOUND: class=%s house=%d on=%d seconds=%d orders=%d fourth_order_completed_army=%d holds=%d",
        playerClass, side, int(thirdRefinery), seconds, result.refineryOrders,
        result.fourthRefineryOrderArmy, fired("rush_third_refinery_hold"));
    if (mcvFixture)
        SDL_Log("MCV_RUSH_CASE: class=%s house=%d mod=%s mask=%d base=%s army=%d scope=%d recovery=%d "
                "army3=%d army5=%d army8=%d home5=%d home8=%d home_launch=%d wave_cycle=%u wave_value=%d wave_units=%d "
                "marched=%d spend=%d hold=%d wave=%d duel=%d military_built=%d worker_loss=%u recovered_workers=%d digest=%llu",
            playerClass, side, mod, mcvMask, base, army, int(result.mcvScope), int(loseMcvWorker),
            result.mcvArmyAt[0], result.mcvArmyAt[1], result.mcvArmyAt[2], result.mcvHomeAt[1], result.mcvHomeAt[2],
            result.mcvHomeAtLaunch, result.firstWaveCycle, result.firstWaveValue, result.firstWaveMembers,
            result.marched, fired("rush_mcv_army_spending"), fired("rush_mcv_garrison"),
            fired("rush_mcv_first_wave"), fired("duel_opening_raid"), result.militaryBuilt, result.mcvWorkerLoss,
            result.mcvRecoveredWorkers,
            static_cast<unsigned long long>(result.digest));
    return result;
}

inline Result mcvPlay(const char* difficulty, HOUSETYPE house, int mask, int seconds = 600,
                      const char* base = "none", int army = 0, const char* mod = "dunecity",
                      bool loseWorker = false) {
    return play(difficulty, house, -1, seconds, army, base, false, false, false, false, false, mask, mod, loseWorker);
}

inline void runMcv(std::string_view mode) {
    if (mode == "opening") {
        // One shared set of real worlds feeds all three independent behaviour
        // assertions. Counterfactual arms are functional evidence, not scores.
        for (const auto* difficulty : {"qBotMedium", "qBotHard", "qBotBrutal"})
            for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES})
                mcvPlay(difficulty, house, 7);
        for (const int mask : {0, 6, 5, 3}) mcvPlay("qBotHard", HOUSE_HARKONNEN, mask);
        mcvPlay("qBotHard", HOUSE_HARKONNEN, 7, 600, "none", 0, "dunecity", true);
    } else if (mode == "scope-city") {
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            for (const auto& kit : std::array<std::pair<const char*, int>, 4>{{
                    {"cy", 0}, {"medium", 0}, {"fortress", 0}, {"none", 1}}}) {
                const auto off = mcvPlay("qBotHard", house, 0, 30, kit.first, kit.second);
                for (const int mask : {1, 2, 4, 7}) {
                    const auto on = mcvPlay("qBotHard", house, mask, 30, kit.first, kit.second);
                    require(on.digest == off.digest, "An MCV switch changed an excluded starting-kit world");
                    require(on.fired.count("rush_mcv_army_spending") == 0
                        && on.fired.count("rush_mcv_garrison") == 0 && on.fired.count("rush_mcv_first_wave") == 0,
                        "An MCV activation escaped its literal initial-kit scope");
                }
            }
            const auto easyOff = mcvPlay("qBotEasy", house, 0, 30);
            const auto easyOn = mcvPlay("qBotEasy", house, 7, 30);
            require(easyOn.digest == easyOff.digest, "MCV experiments changed a tier below Medium");
        }
    } else {
        require(mode == "scope-vanilla" || mode == "scope-Dune2R", "Unknown native MCV probe group");
        const char* mod = mode == "scope-vanilla" ? "vanilla" : "Dune2R";
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            const auto off = mcvPlay("qBotHard", house, 0, 30, "none", 0, mod);
            const auto on = mcvPlay("qBotHard", house, 7, 30, "none", 0, mod);
            require(on.digest == off.digest, "MCV experiments changed another game mode");
        }
    }
    SDL_Log("MCV_RUSH_NATIVE_PASS: group=%s", std::string(mode).c_str());
}

inline void run() {
    if (const char* mode = std::getenv("BALANCE_MCV_RUSH_PROBE")) { runMcv(mode); return; }
    for (const auto* difficulty : {"qBotHard", "qBotBrutal", "qBotMedium"})
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            const auto off = play(difficulty, house, -1);
            for (const auto* event : events) require(off.fired.count(event) == 0, "OFF emitted an activation");
            for (int arm = 0; arm < int(switches.size()); ++arm) {
                auto on = play(difficulty, house, arm);
                require(on.fired[events[size_t(arm)]] > 0, "ON failed its real-path activation assertion");
                if (arm == 0) require(on.militaryBuilt > 0, "Affordable army orders never completed paid units");
                if (arm == 1) require(on.earlyProducerUpgrades == 0 && on.militaryBuilt > 0,
                    "Upgrade delay did not retain current-tier paid production");
            }
        }
    for (const auto* difficulty : {"qBotEasy", "qBotHard"}) {
        const int army = std::string(difficulty) == "qBotEasy" ? 0 : 3;
        auto negative = play(difficulty, HOUSE_HARKONNEN, int(switches.size()), 60, army);
        for (const auto* event : events) require(negative.fired[event] == 0,
            "Anti-rush acted below Medium or with an adequate starting army");
        if (army > 0) require(!negative.emptyArmyOpening,
            "A pre-armed start must not re-enter the opening after losing its starting force");
    }
    for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
        const auto off = play("qBotHard", house, -1, 180, 0, "fortress");
        auto guarded = play("qBotHard", house, int(switches.size()), 180, 0, "fortress", true);
        require(!guarded.emptyArmyOpening, "An advanced starting kit must stand down");
        for (const auto* event : events) require(guarded.fired[event] == 0,
            "The protected starting kit still received an opening intervention");
        require(guarded.digest == off.digest,
            "Standing down must preserve the entire ordinary fortress world, not just its purchase counts");
        require(guarded.militaryBuilt == off.militaryBuilt && guarded.workers == off.workers,
            "Standing down changed ordinary fortress production");
        require(guarded.fired["rush_start_kit_guard"] > 0 && guarded.fired["rush_first_wave"] == 0,
            "Fortress guard did not suppress the commander through the real AI path");
    }
    for (const auto* difficulty : {"qBotMedium", "qBotHard", "qBotBrutal"})
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            auto off = play(difficulty, house, int(switches.size()), 420, 0, "medium", false, true, true);
            auto on = play(difficulty, house, int(switches.size()), 420, 0, "medium", true, true, true);
            require(off.fired["rush_first_wave"] == 0, "OFF emitted a commander activation");
            require(on.fired["rush_first_wave"] == 1 && on.firstWaveCycle > 0,
                "Commander failed to launch exactly one relaxed first wave through real AI updates");
            require(off.firstWaveCycle == 0 || on.firstWaveCycle <= off.firstWaveCycle,
                "Commander delayed a native first wave");
            require(on.firstWaveMembers >= 6 && on.firstWaveValue >= 2400 && on.militaryBuilt >= 6,
                "Commander launched without a paid viable early force");
            require(on.marched * 2 >= on.firstWaveMembers,
                "Another controller cancelled or redirected most of the early wave before it marched");
        }
    // The shipped Swarm tempo already permits a smaller force. Do not turn 2,400 into a new hold.
    auto swarmOff = play("qBotHard", HOUSE_HARKONNEN, int(switches.size()), 420, 0, "medium", false);
    auto swarmOn = play("qBotHard", HOUSE_HARKONNEN, int(switches.size()), 420, 0, "medium", true);
    require(swarmOn.firstWaveCycle > 0 && swarmOff.firstWaveCycle > 0
        && swarmOn.firstWaveCycle < swarmOff.firstWaveCycle && swarmOn.firstWaveValue < 2400,
        "Commander delayed the existing smaller Swarm force instead of retrying its first gate sooner");
    require(swarmOn.fired["rush_first_wave"] == 1 && swarmOn.fired["rush_first_wave_retry"] > 0
        && swarmOn.marched * 2 >= swarmOn.firstWaveMembers,
        "The smaller native force did not complete its real expedited first-wave march");
    auto easyCommander = play("qBotEasy", HOUSE_HARKONNEN, int(switches.size()), 60, 0, "medium", true);
    require(easyCommander.fired["rush_first_wave"] == 0, "Commander acted below Medium");
    for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
        const auto off = play("qBotHard", house, -1, 180, 3, "medium", false);
        auto guarded = play("qBotHard", house, int(switches.size()), 180, 3, "medium", true);
        require(guarded.digest == off.digest && guarded.fired["rush_start_kit_guard"] > 0,
            "Pre-armed guard did not preserve the OFF world through the real AI path");
        require(guarded.fired["rush_first_wave"] == 0, "Commander ignored the protected starting army");
    }
    for (const auto* difficulty : {"qBotMedium", "qBotHard", "qBotBrutal"})
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            auto off = play(difficulty, house, int(switches.size()), 60, 0, "medium", true);
            auto on = play(difficulty, house, int(switches.size()), 60, 0, "medium", true, true, false, true);
            require(off.fired["rush_third_refinery"] == 0 && off.thirdRefineryCycle == 0,
                "OFF already received the proposed third refinery");
            // Full foundations are mandatory: measured first completion42.016s.
            // Main approved45s modest headroom for "as fast as QuantBot can pave",
            // replacing the unmeasured30s estimate, not bypassing concrete.
            require(on.fired["rush_third_refinery"] == 1 && on.thirdRefineryCycle > 0
                && on.thirdRefineryCycle <= MILLI2CYCLES(45000) && on.thirdRefineryBornFullHealth,
                "One fully founded, full-health early refinery was not actually completed");
            require(on.completedRefineries == 1 && on.freeRefineryWorkersArrived == 1 && on.workers >= 2,
                "Exactly one refinery must supply its free active worker without suppressing mandatory recovery");
            require(on.militaryBeforeThirdRefinery > 0, "The refinery starved parallel paid military production");
            // Keep every original 60-second provenance assertion above. Observe
            // another native run for four minutes: the ordinary Starport opening
            // used to accept a fourth at44s, after capital rejected its return.
            auto bounded = play(difficulty, house, int(switches.size()), 240, 0, "medium", true, true, false, true);
            require(bounded.fired["rush_third_refinery_hold"] > 0,
                "The one-extra-refinery bound never intercepted a real ordinary fourth-refinery attempt");
            require(bounded.fourthRefineryOrderArmy < 0 || bounded.fourthRefineryOrderArmy >= 2400,
                "A fourth refinery was actually committed before completed surviving army reached2400");
            require(bounded.militaryBuilt > 0 && bounded.workers >= 2,
                "The bounded refinery opening suppressed paid military or mandatory worker recovery");
        }
    for (const auto* difficulty : {"qBotMedium", "qBotHard", "qBotBrutal"})
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES}) {
            // Some ordinary native tempos do not request High-Tech within3min.
            // Observe the real first purchase/release, keeping every assertion.
            const auto off = play(difficulty, house, -1, 600);
            auto on = play(difficulty, house, -1, 600, 0, "medium", false, true, false, false, true);
            // Fixture correction: five named native pairs buy High-Tech; Brutal
            // Atreides instead keeps importing paid Carryalls from its Starport.
            // Never replace the five positive checks with an aggregate quota.
            const bool importsOnly = std::string_view(difficulty) == "qBotBrutal" && house == HOUSE_ATREIDES;
            if (importsOnly) {
                require(off.firstHighTechCycle == 0 && on.firstHighTechCycle == 0,
                    "Brutal Atreides transport fixture changed its baseline High-Tech opportunity");
                require(off.firstPaidCarryallOrderCycle > 0 && on.firstPaidCarryallOrderCycle > off.firstPaidCarryallOrderCycle
                    && on.firstAdequateArmyCycle > 0 && on.firstPaidCarryallOrderCycle >= on.firstAdequateArmyCycle,
                    "Transport delay did not hold and then release the actual paid Starport Carryall");
                require(off.firstCarryallCycle > off.firstPaidCarryallOrderCycle
                    && on.firstCarryallCycle > on.firstPaidCarryallOrderCycle && on.firstCarryallCycle > off.firstCarryallCycle,
                    "Paid transport orders did not complete into the owner's permanent Carryall fleet");
            } else {
                require(off.firstHighTechCycle > 0, "Transport fixture never offered the native first High-Tech purchase");
                require(on.firstHighTechCycle == 0 || on.firstHighTechCycle > off.firstHighTechCycle,
                    "Transport experiment did not actually delay native technology");
            }
            require(on.fired["rush_transport_hold"] > 0 && on.militaryBuilt > 0,
                "Transport hold did not act through real purchases while paid military production continued");
            require(on.firstHighTechCycle == 0
                || (on.firstAdequateArmyCycle > 0 && on.firstHighTechCycle >= on.firstAdequateArmyCycle),
                "First High-Tech completed without the required surviving army");
            require(on.workers >= 2, "Transport delay suppressed mandatory worker recovery");
            for (const auto& kit : std::array<std::pair<const char*, int>, 4>{{
                    {"cy", 0}, {"medium", 1}, {"medium", 3}, {"fortress", 0}}}) {
                const auto baseline = play(difficulty, house, -1, 180, kit.second, kit.first, false, false);
                auto scoped = play(difficulty, house, int(switches.size()), 180, kit.second, kit.first,
                    true, true, false, true, true);
                require(scoped.digest == baseline.digest, "Ready-base scope changed an excluded starting world");
                for (const auto* event : {"rush_army_spending", "rush_upgrade_hold", "rush_first_wave",
                        "rush_third_refinery", "rush_third_refinery_hold", "rush_transport_hold"})
                    require(scoped.fired[event] == 0, "A ready-base intervention escaped its initial-state scope");
            }
        }
    SDL_Log("ANTI_RUSH_PASS: real_path=1 activation=1 paid_completion=1 boundary_negatives=1 protected_start=1");
}
} // namespace AntiRushProbe
