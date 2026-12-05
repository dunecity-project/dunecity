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
    int marched = 0, turretLosses = 0, mobileLosses = 0;
    Uint32 firstHold = 0, released = 0, enemyLaunch = 0;
    bool deadline = false;
};

Result play(const char* playerClass, HOUSETYPE seatHouse, bool swapped, int seconds = 1800,
            const char* base = "medium", int army = 0, bool enabled = false, int turretWeight = 400,
            bool firstWave = true, bool enemyAi = true, int margin = 125, bool fog = false,
            bool honestSightings = false) {
    require(!currentGame, "Wave-defence worlds cannot overlap engine globals");
    require(ModManager::instance().setActiveMod("vanilla"), "Wave-defence vanilla fixture missing");
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = fog;
    options.startWithExploredMap = !fog;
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
    if (enemyAi) enemy.addPlayerInfo({"Wave-defence control", playerClass});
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
    require(game->getGameInitSettings().getGameOptions().fogOfWar == fog, "Native fog options were not applied");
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
                config->force.rushFirstWave = firstWave;
                config->force.rushStartKitGuard = true;
                config->force.rushWaveDefenceCheck = house == side && enabled;
                config->force.rushWaveDefenceMarginPercent = margin;
                config->force.rushWaveDefenceTurretWeightPercent = turretWeight;
                config->force.fogHonestSightings = house == side && honestSightings;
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
    row["switch"] = enabled;
    row["turret_weight_percent"] = turretWeight;
    row["margin_percent"] = margin;
    row["first_wave_switch"] = firstWave;
    row["enemy_ai"] = enemyAi;
    row["fog"] = fog;
    row["fog_honest_switch"] = honestSightings;
    std::set<Uint32> cohort;
    std::map<Uint32, Coord> origins;
    std::set<Uint32> marched;
    struct HomeEngagement { Uint32 cycle, unit, target; };
    std::vector<HomeEngagement> homeEngagements;
    Json launchTargets = Json::array(), visibleTurrets = Json::array();
    int winner = 0;
    int income4 = 0;
    Uint32 income4Cycle = 0;
    const Uint32 end = MILLI2CYCLES(seconds * 1000);
    while (game->getGameCycleCount() < end && (winner = EliminationMatch::survivingTeam(*game)) == 0) {
        game->updateGameState();
        const Uint32 now = game->getGameCycleCount();
        if (!income4Cycle && now >= MILLI2CYCLES(240000)) {
            income4 = bot->getHouse()->getHarvestedSpice().lround();
            income4Cycle = now;
        }
        if (now == MILLI2CYCLES(3000)) {
            require(bot->initialMilitaryValue >= 0, "The real first updates did not capture the starting kit");
            if (enabled && (std::string(base) != "medium" || army > 0 || !firstWave))
                require(!bot->rushWaveDefenceActive(), "A protected starting kit entered the wave-defence gate");
        }
        if (!result.launch && now < MILLI2CYCLES(6 * 60000) && now % 64 == 0)
            for (const auto* unit : unitList) {
                const auto* target = unit->getTarget();
                if (unit->getOwner() != bot->getHouse() || !unit->isActive() || !unit->canAttack()
                    || !bot->orderableCombatUnit(unit) || !target
                    || target->getOwner()->getTeamID() == bot->getHouse()->getTeamID()
                    || !unit->isInWeaponRange(target)) continue;
                for (const auto* turret : structureList)
                    if (turret->getOwner() == bot->getHouse() && turret->getHealth() > 0
                        && (turret->getItemID() == Structure_RocketTurret || turret->getItemID() == Structure_GunTurret)
                        && blockDistance(turret->getClosestPoint(target->getLocation()), target->getLocation()).lround()
                            <= turret->getWeaponRange()) {
                        homeEngagements.push_back({now, unit->getObjectID(), target->getObjectID()});
                        break;
                    }
            }
        if (!result.launch && bot->customWave.launched) {
            result.launch = bot->customWave.launched;
            for (const auto id : bot->customWave.members)
                if (const auto* unit = dynamic_cast<const UnitBase*>(bot->getObject(id))) {
                    cohort.insert(id);
                    origins.emplace(id, unit->getLocation());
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
                    && building->getHealth() > 0 && building->isVisible(bot->getHouse()->getTeamID())
                    && (!fog || (currentGameMap->getTile(building->getLocation())->isExploredByTeam(bot->getHouse()->getTeamID())
                        && !currentGameMap->getTile(building->getLocation())->isFoggedByTeam(bot->getHouse()->getTeamID())))) {
                    Json turret = Json::object();
                    turret["id"] = building->getObjectID();
                    turret["item"] = building->getItemID();
                    turret["at"] = Json::Array{building->getX(), building->getY()};
                    turret["range"] = building->getWeaponRange();
                    visibleTurrets.push(std::move(turret));
                }
        }
        if (result.launch && now <= result.launch + MILLI2CYCLES(120000) && now % 64 == 0)
            for (const auto& [id, origin] : origins)
                if (const auto* unit = bot->getObject(id); unit && unit->isActive()
                    && blockDistance(origin, unit->getLocation()).lround() >= 6) marched.insert(id);
    }
    row["spice_income_4min"] = income4Cycle ? Json(income4) : Json();
    row["income_4min_seconds"] = income4Cycle * .016;
    row["spice_income_total"] = bot->getHouse()->getHarvestedSpice().lround();
    result.digest = ProbeDigest::deep(*game);
    logger.stream.flush();
    std::ifstream input(logger.path());
    input.seekg(std::streamoff(logStart));
    std::string line;
    Uint32 contact = 0;
    int turretLosses = 0, mobileLosses = 0, otherLosses = 0, turretHits = 0;
    int heldMobileHits = 0, heldTurretHits = 0, incomingHits = 0;
    Json deferrals = Json::object();
    Json gates = Json::array();
    while (std::getline(input, line)) {
        const auto event = Json::parse(line);
        if (!event.has("event")) continue;
        const auto kind = event.at("event").text();
        const auto cycle = Uint32(event.at("cycle").integer());
        const auto& data = event.at("data");
        if (event.at("house").integer() == side && kind == "rush_wave_defence") {
            gates.push(event);
            if (data.at("hold").integer() != 0) {
                ++result.holds;
                if (!result.firstHold) result.firstHold = cycle;
            } else if (result.firstHold && !result.released) result.released = cycle;
            if (data.at("deadline").integer() != 0) result.deadline = true;
        }
        if (kind == "ground_hunt" && event.at("house").integer() == other && !result.enemyLaunch)
            result.enemyLaunch = cycle;
        if ((!result.launch || cycle < result.launch) && kind == "attack_deferred" && event.at("house").integer() == side) {
            const auto reason = data.at("reason").text();
            const int previous = deferrals.has(reason) ? deferrals.at(reason).integer() : 0;
            deferrals[reason] = previous + 1;
        }
        if (result.firstHold && (!result.launch || cycle < result.launch) && cycle < MILLI2CYCLES(6 * 60000)
            && kind == "combat_target_hit") {
            const int source = data.at("attacker_item").integer();
            if (event.at("house").integer() == side) {
                if (source == Structure_RocketTurret || source == Structure_GunTurret) ++heldTurretHits;
                else if (source >= Unit_FirstID && source <= Unit_LastID) ++heldMobileHits;
            } else if (data.at("target_house").integer() == side) ++incomingHits;
        }
        if (!result.launch || cycle < result.launch) continue;
        if (!contact && kind == "lethal_damage" && cohort.count(Uint32(data.at("object").integer())))
            contact = cycle;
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
    result.marched = int(marched.size());
    result.turretLosses = turretLosses;
    result.mobileLosses = mobileLosses;
    std::set<Uint32> homeDefenders, homeTargets;
    for (const auto& engagement : homeEngagements)
        if (result.firstHold && engagement.cycle >= result.firstHold
            && (!result.launch || engagement.cycle < result.launch)) {
            homeDefenders.insert(engagement.unit);
            homeTargets.insert(engagement.target);
        }
    row["no_wave"] = result.launch == 0;
    row["marched"] = result.marched;
    row["first_hold_seconds"] = result.firstHold * .016;
    row["release_seconds"] = result.released * .016;
    row["gate_hold_seconds"] = result.firstHold ? ((result.released ? result.released
        : std::min<Uint32>(game->getGameCycleCount(), MILLI2CYCLES(6 * 60000))) - result.firstHold) * .016 : 0;
    row["enemy_launch_seconds"] = result.enemyLaunch * .016;
    row["enemy_launched_during_hold"] = result.firstHold && result.enemyLaunch >= result.firstHold
        && (!result.released || result.enemyLaunch < result.released);
    row["deadline_fired"] = result.deadline;
    row["held_mobile_hits"] = heldMobileHits;
    row["held_turret_hits"] = heldTurretHits;
    row["held_incoming_hits"] = incomingHits;
    row["home_defenders_under_own_cover"] = int(homeDefenders.size());
    row["home_targets_under_own_cover"] = int(homeTargets.size());
    row["prelaunch_deferrals"] = std::move(deferrals);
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
    if (mode == "baseline" || mode == "weight2" || mode == "weight4") {
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES})
            for (const bool swapped : {false, true}) {
                const auto result = play(playerClass.c_str(), house, swapped, 1800, "medium", 0,
                    mode != "baseline", mode == "weight2" ? 200 : 400);
                require(!result.launch || result.members >= 6, "A dispatched native mirror wave was not viable");
            }
    } else if (mode == "scope") {
        for (const auto house : {HOUSE_HARKONNEN, HOUSE_ATREIDES})
            for (int kit = 0; kit < 4; ++kit) {
                const char* base = kit == 0 ? "cy" : kit == 1 ? "fortress" : "medium";
                const int army = kit == 2 ? 3 : 0;
                const bool firstWave = kit != 3;
                const auto off = play("qBotHard", house, false, 420, base, army, false, 400, firstWave);
                const auto on = play("qBotHard", house, false, 420, base, army, true, 400, firstWave);
                require(on.holds == 0 && !on.deadline, "Wave defence acted outside its ready-made opening scope");
                require(on.digest == off.digest, "Wave defence changed a protected complete-world digest");
            }
    } else if (mode == "assert") {
        QuantBotConfig defaults;
        require(!defaults.force.rushWaveDefenceCheck && defaults.force.rushWaveDefenceMarginPercent == 125
            && defaults.force.rushWaveDefenceTurretWeightPercent == 400, "Wave-defence defaults changed");
        const auto hash = defaults.getConfigHash();
        defaults.force.rushWaveDefenceTurretWeightPercent = 200;
        require(defaults.getConfigHash() == hash, "Inactive wave-defence tuning changed the legacy config hash");
        defaults.force.rushWaveDefenceCheck = true;
        const auto lightHash = defaults.getConfigHash();
        defaults.force.rushWaveDefenceTurretWeightPercent = 400;
        require(defaults.getConfigHash() != lightHash, "Active wave-defence tuning is not hashed");
        for (const bool swapped : {false, true}) {
            const auto off = play("qBotHard", HOUSE_ATREIDES, swapped, 480, "medium", 0, false, 400, true, false);
            const auto on = play("qBotHard", HOUSE_ATREIDES, swapped, 480, "medium", 0, true, 400, true, false);
            require(off.holds == 0 && off.launch > 0, "OFF passive-opening control did not exercise a real paid wave");
            if (swapped) require(on.holds > 0 && on.launch > off.launch && on.value > off.value,
                "Overlapping visible base defence did not retain and grow the real paid first wave");
            if (!swapped) require(on.holds == 0 && on.launch == off.launch && on.digest == off.digest,
                "The separated-turret slot lost its unchanged native early pressure");
            require(on.launch > 0 && on.launch <= MILLI2CYCLES(375000),
                "Wave defence did not release the paid wave within its six-minute bound and one retry");
            require(on.marched * 2 >= on.members, "Another controller cancelled most of the released first wave");
        }
        const auto exposedOff = play("qBotHard", HOUSE_ATREIDES, true, 600, "medium", 0, false);
        const auto exposedOn = play("qBotHard", HOUSE_ATREIDES, true, 600, "medium", 0, true);
        require(exposedOff.turretLosses > 0 && exposedOn.holds > 0 && exposedOn.value > exposedOff.value,
            "The native mirror did not exercise the exposed paid first-wave cohort");
        require(exposedOn.turretLosses * exposedOff.members < exposedOff.turretLosses * exposedOn.members,
            "The held paid wave did not reduce first-contact cohort losses to turrets");
        const auto fogOff = play("qBotHard", HOUSE_ATREIDES, true, 180, "medium", 0, false, 400, true, false, 125, true);
        const auto fogOn = play("qBotHard", HOUSE_ATREIDES, true, 180, "medium", 0, true, 400, true, false, 125, true);
        require(fogOff.launch > 0 && fogOn.holds == 0 && fogOn.digest == fogOff.digest
            && fogOn.row.at("visible_turrets").items().empty(),
            "Unseen base defences changed the real fogged opening");
        const auto expiry = play("qBotHard", HOUSE_ATREIDES, true, 480, "medium", 0, true, 800, true, false, 300);
        require(expiry.holds > 0 && expiry.deadline && expiry.launch >= MILLI2CYCLES(360000)
            && expiry.launch <= MILLI2CYCLES(375000) && expiry.marched * 2 >= expiry.members,
            "The first-wave expiry did not release a held real army into an actual march");
    } else require(false, "Unknown wave-defence probe mode");
    SDL_Log("RUSH_WAVE_PASS: mode=%s difficulty=%s", mode.c_str(), difficulty.c_str());
}
} // namespace RushWaveDefenceProbe
