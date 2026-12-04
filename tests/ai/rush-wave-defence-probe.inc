// Test executable only: ordinary generated starts, real QuantBot updates and lethal-hit attribution.
#include <fstream>
#include <map>
#include <set>
#include <string>

namespace RushWaveDefenceProbe {
using TechProductionProbe::require;
using Json = AgentSeat::Json;

struct Result {
    Json row = Json::object();
    std::uint64_t digest = 0;
    Uint32 launch = 0;
    int value = 0, members = 0, holds = 0;
};

Result play(const char* playerClass, HOUSETYPE seatHouse, bool swapped, int seconds = 1800,
            const char* base = "medium", int army = 0) {
    require(!currentGame, "Wave-defence worlds cannot overlap engine globals");
    require(ModManager::instance().setActiveMod("vanilla"), "Wave-defence vanilla fixture missing");
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = false;
    options.startWithExploredMap = true;
    options.immortalHumanPlayer = false;
    options.instantBuild = false;
    options.researchLab = false;
    options.maximumNumberOfHarvestersOverride = 0;
    options.maximumNumberOfUnitsOverride = 0;
    const auto skirmish = ScenarioMatch::parseSkirmish(std::string("size=64,base=") + base
        + ",army=" + std::to_string(army) + ",city=0,seed=7301,tech=9,credits=3000,symmetric=1", 2);
    auto init = ScenarioMatch::makeSkirmishInit(skirmish, options);
    init.randomSeed = seatHouse == HOUSE_HARKONNEN ? 42 : 43;
    init.setMultiplePlayersPerHouse(true);
    const auto side = seatHouse == HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN;
    const auto other = seatHouse;
    GameInitSettings::HouseInfo own(side, 2), enemy(other, 1);
    own.addPlayerInfo({"Wave-defence candidate", playerClass});
    enemy.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    enemy.addPlayerInfo({"Wave-defence control", playerClass});
    if (swapped) { init.addHouseInfo(own); init.addHouseInfo(enemy); }
    else { init.addHouseInfo(enemy); init.addHouseInfo(own); }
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
    QuantBot* bot = nullptr;
    for (const auto house : {side, other})
        for (const auto& player : game->getHouse(house)->getPlayerList())
            if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) {
                auto config = std::make_shared<QuantBotConfig>(candidate->botConfig());
                config->force.rushArmySpending = true;
                config->force.rushUpgradeDelay = true;
                config->force.rushFirstWave = true;
                config->force.rushStartKitGuard = true;
                candidate->configOverride = config;
                if (house == side) bot = candidate;
            }
    require(bot, "Wave-defence QuantBot fixture missing");
    auto& logger = AITelemetry::log();
    require(logger.enabled(), "Wave-defence assertions need the real combat/decision log");
    logger.stream.flush();
    const auto logStart = std::filesystem::file_size(logger.path());
    Result result;
    auto& row = result.row;
    row["class"] = playerClass;
    row["house"] = int(side);
    row["seat_house"] = int(seatHouse);
    row["swapped"] = swapped;
    row["base"] = base;
    row["army"] = army;
    row["seed"] = int(init.randomSeed);
    std::set<Uint32> cohort;
    Json launchTargets = Json::array(), visibleTurrets = Json::array();
    int winner = 0;
    const Uint32 end = MILLI2CYCLES(seconds * 1000);
    while (game->getGameCycleCount() < end && (winner = EliminationMatch::survivingTeam(*game)) == 0) {
        game->updateGameState();
        if (!result.launch && bot->customWave.launched) {
            result.launch = bot->customWave.launched;
            for (const auto id : bot->customWave.members)
                if (const auto* unit = dynamic_cast<const UnitBase*>(bot->getObject(id))) {
                    cohort.insert(id);
                    result.value += currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price;
                    Json target = Json::object();
                    target["unit"] = id;
                    target["at"] = Json::Array{unit->getX(), unit->getY()};
                    const auto* object = unit->getTarget();
                    if (!object) object = unit->findClosestTarget();
                    if (object) {
                        target["target"] = object->getObjectID();
                        target["item"] = object->getItemID();
                        target["target_at"] = Json::Array{object->getX(), object->getY()};
                    }
                    launchTargets.push(std::move(target));
                }
            result.members = int(cohort.size());
            for (const auto* building : structureList)
                if (building->getOwner()->getTeamID() != bot->getHouse()->getTeamID()
                    && (building->getItemID() == Structure_RocketTurret || building->getItemID() == Structure_GunTurret)
                    && building->getHealth() > 0 && building->isVisible(bot->getHouse()->getTeamID())) {
                    Json turret = Json::object();
                    turret["id"] = building->getObjectID();
                    turret["item"] = building->getItemID();
                    turret["at"] = Json::Array{building->getX(), building->getY()};
                    turret["range"] = building->getWeaponRange();
                    visibleTurrets.push(std::move(turret));
                }
        }
    }
    result.digest = ProbeDigest::deep(*game);
    logger.stream.flush();
    std::ifstream input(logger.path());
    input.seekg(std::streamoff(logStart));
    std::string line;
    Uint32 contact = 0;
    int turretLosses = 0, mobileLosses = 0, otherLosses = 0, turretHits = 0;
    Json gates = Json::array();
    while (std::getline(input, line)) {
        const auto event = Json::parse(line);
        if (!event.has("event")) continue;
        const auto kind = event.at("event").text();
        const auto cycle = Uint32(event.at("cycle").integer());
        const auto& data = event.at("data");
        if (event.at("house").integer() == side && kind == "rush_wave_defence") {
            gates.push(event);
            if (data.at("hold").integer() != 0) ++result.holds;
        }
        if (!result.launch || cycle < result.launch) continue;
        if (kind == "combat_target_hit"
            && (cohort.count(Uint32(data.at("attacker").integer())) || cohort.count(Uint32(data.at("target").integer())))) {
            if (!contact) contact = cycle;
            if (cycle <= contact + MILLI2CYCLES(120000) && cohort.count(Uint32(data.at("target").integer()))
                && (data.at("attacker_item").integer() == Structure_RocketTurret
                    || data.at("attacker_item").integer() == Structure_GunTurret)) ++turretHits;
        }
        if (contact && cycle <= contact + MILLI2CYCLES(120000) && kind == "lethal_damage"
            && cohort.count(Uint32(data.at("object").integer()))) {
            const int item = data.at("attacker_item").integer();
            if (item == Structure_RocketTurret || item == Structure_GunTurret) ++turretLosses;
            else if (item >= Unit_FirstID && item <= Unit_LastID && item != Unit_Sandworm) ++mobileLosses;
            else ++otherLosses;
        }
    }
    row["launch_seconds"] = result.launch * .016;
    row["wave_value"] = result.value;
    row["members"] = result.members;
    row["contact_seconds"] = contact * .016;
    row["turret_losses"] = turretLosses;
    row["mobile_losses"] = mobileLosses;
    row["other_losses"] = otherLosses;
    row["turret_hits"] = turretHits;
    row["contact_window_complete"] = contact > 0 && game->getGameCycleCount() >= contact + MILLI2CYCLES(120000);
    row["end_seconds"] = game->getGameCycleCount() * .016;
    row["outcome"] = winner == 0 ? "time_limit" : winner == bot->getHouse()->getTeamID() ? "won" : "lost";
    row["digest"] = std::to_string(result.digest);
    row["launch_targets"] = std::move(launchTargets);
    row["visible_turrets"] = std::move(visibleTurrets);
    row["gates"] = std::move(gates);
    SDL_Log("RUSH_WAVE_CASE: %s", row.dump().c_str());
    return result;
}

inline void run(const std::string& cases) {
    const auto split = cases.find(':');
    const auto mode = cases.substr(0, split);
    const auto difficulty = split == std::string::npos ? "hard" : cases.substr(split + 1);
    const std::string playerClass = "qBot" + std::string(difficulty == "medium" ? "Medium" : difficulty == "brutal" ? "Brutal" : "Hard");
    require(mode == "baseline", "Unknown wave-defence probe mode");
    for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES})
        for (const bool swapped : {false, true}) {
            const auto result = play(playerClass.c_str(), house, swapped);
            require(result.launch > 0 && result.members >= 6, "Native mirror never dispatched a real first wave");
        }
    SDL_Log("RUSH_WAVE_PASS: mode=%s difficulty=%s", mode.c_str(), difficulty.c_str());
}
} // namespace RushWaveDefenceProbe
