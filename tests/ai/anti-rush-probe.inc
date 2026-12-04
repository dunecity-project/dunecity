// Test executable only: ordinary starting kits, real bot updates, funded queues and births.
#include <fstream>
#include <map>
#include <string_view>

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
    std::uint64_t digest = 0;
};

Result play(const char* playerClass, HOUSETYPE side, int arm, int seconds = 180, int army = 0,
            const char* base = "medium") {
    require(!currentGame, "Anti-rush worlds cannot overlap engine globals");
    require(ModManager::instance().setActiveMod("vanilla"), "Anti-rush vanilla fixture missing");
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = false;
    options.startWithExploredMap = true;
    options.immortalHumanPlayer = true;
    options.instantBuild = false;
    options.researchLab = false;
    options.maximumNumberOfHarvestersOverride = 0;
    options.maximumNumberOfUnitsOverride = 0;
    const auto skirmish = ScenarioMatch::parseSkirmish(std::string("size=64,base=") + base + ",army=" + std::to_string(army)
        + ",city=0,seed=7301,tech=9,credits=3000,symmetric=1", 2);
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
    auto* owner = game->getHouse(side);
    QuantBot* bot = nullptr;
    for (const auto& player : owner->getPlayerList())
        if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
    const bool fortress = std::string_view(base) == "fortress";
    require(bot && owner->getNumItems(Structure_Refinery) == (fortress ? 3 : 2) && owner->hasHeavyFactory(),
        "Anti-rush fixture must use the requested ordinary starting kit");
    auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
    for (size_t i = 0; i < switches.size(); ++i) config->force.*switches[i] = arm == int(i) || arm == int(switches.size());
    bot->configOverride = config;
    std::array<int, UnitMixPolicy::kSlots> before{};
    for (size_t i = 0; i < before.size(); ++i) before[i] = owner->getNumBuiltItems(TechProductionProbe::vehicles[i]);
    const bool easy = std::string(playerClass) == "qBotEasy";
    if (arm >= 0 && !easy && army == 0 && !fortress) {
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
    }
    Result result;
    std::map<Uint32, bool> upgrading;
    const Uint32 end = MILLI2CYCLES(seconds * 1000);
    while (game->getGameCycleCount() < end && !game->finished) {
        const bool restricted = arm == 1 && bot->rushOpeningActive(bot->militaryUnitValue())
            && bot->getAIHarvesterCount() >= 2;
        game->updateGameState();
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
    result.digest = ProbeDigest::deep(*game);
    auto& logger = AITelemetry::log();
    require(logger.enabled(), "Anti-rush activation assertions require the real decision log");
    logger.stream.flush();
    std::ifstream input(logger.path());
    std::string line;
    while (std::getline(input, line)) {
        const auto row = Json::parse(line);
        if (row.has("house") && row.at("house").integer() == side && row.has("event"))
            ++result.fired[row.at("event").text()];
    }
    const auto fired = [&](const char* event) {
        const auto found = result.fired.find(event);
        return found == result.fired.end() ? 0 : found->second;
    };
    SDL_Log("ANTI_RUSH_CASE: class=%s house=%d arm=%d army=%d base=%s military_built=%d basic_built=%d workers=%d producer_upgrades=%d premature_upgrades=%d empty_army_opening=%d spend=%d delay=%d digest=%llu",
        playerClass, side, arm, army, base, result.militaryBuilt, result.basicBuilt, result.workers,
        result.producerUpgrades, result.earlyProducerUpgrades, int(result.emptyArmyOpening),
        fired(events[0]), fired(events[1]), static_cast<unsigned long long>(result.digest));
    return result;
}

inline void run() {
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
        auto guarded = play("qBotHard", house, int(switches.size()), 180, 0, "fortress");
        require(!guarded.emptyArmyOpening, "An advanced starting kit must stand down");
        for (const auto* event : events) require(guarded.fired[event] == 0,
            "The protected starting kit still received an opening intervention");
        require(guarded.producerUpgrades > 0 && guarded.producerUpgrades == off.producerUpgrades,
            "Standing down must restore real paid producer upgrades");
        require(guarded.militaryBuilt == off.militaryBuilt && guarded.workers == off.workers,
            "Standing down changed ordinary fortress production");
    }
    SDL_Log("ANTI_RUSH_PASS: real_path=1 activation=1 paid_completion=1 boundary_negatives=1 protected_start=1");
}
} // namespace AntiRushProbe
