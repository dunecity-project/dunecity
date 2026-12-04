#include <dunecity/RefineryPlacement.h>
#include <structures/BuilderBase.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <memory>
#include <string_view>


// Read-only observations of ordinary all-AI games; no seat or controller orders.
namespace FirstRefineryProbe {
inline bool enabled() {
    static const bool value = std::getenv("BALANCE_FIRST_REFINERY_OBSERVER") != nullptr;
    return value;
}
inline void observe(Game& game) {
    static std::array<bool, NUM_HOUSES> refinerySeen{}, stallSeen{};
    if (!enabled()) return;
    const Uint32 cycle = game.getGameCycleCount();
    static const bool mcvAudit = std::getenv("BALANCE_FIRST_REFINERY_MCV_AUDIT") != nullptr;
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        if (cycle == 0 || cycle == MILLI2CYCLES(240000)) {
            Coord yard = Coord::Invalid(), mcv = Coord::Invalid();
            for (const auto* structure : structureList)
                if (structure->getOwner() == house && structure->getItemID() == Structure_ConstructionYard) {
                    yard = structure->getLocation();
                    break;
                }
            for (const auto* unit : unitList)
                if (unit->getOwner() == house && unit->getItemID() == Unit_MCV) {
                    mcv = unit->getLocation();
                    break;
                }
            int bridge = -1;
            for (const auto& player : house->getPlayerList())
                if (const auto* bot = dynamic_cast<const QuantBot*>(player.get())) {
                    bridge = int(bot->botConfig().force.firstRefineryBridge);
                    break;
                }
            SDL_Log("FIRST_REFINERY_OPENING: cycle=%u house=%d credits=%d yards=%d mcvs=%d yard_x=%d yard_y=%d mcv_x=%d mcv_y=%d bridge=%d tech=%d city_mode=%d",
                cycle, h, house->getCredits(), house->getNumItems(Structure_ConstructionYard),
                house->getNumItems(Unit_MCV), yard.x, yard.y, mcv.x, mcv.y, bridge,
                house->getTechLevel(), int(game.isCitySimEnabled()));
        }
        if (mcvAudit && cycle % MILLI2CYCLES(5000) == 0)
            for (const auto* unit : unitList)
                if (unit->getOwner() == house && unit->getItemID() == Unit_MCV) {
                    const auto* mcv = static_cast<const MCV*>(unit);
                    SDL_Log("FIRST_REFINERY_MCV: cycle=%u house=%d object=%u x=%d y=%d dest_x=%d dest_y=%d moving=%d forced=%d next_spot=%d health=%d can_deploy=%d",
                        cycle, h, unit->getObjectID(), unit->getLocation().x, unit->getLocation().y,
                        unit->getDestination().x, unit->getDestination().y, int(unit->isMoving()),
                        int(unit->wasForced()), int(unit->hasNextSpot()), unit->getHealth().lround(), int(mcv->canDeploy()));
                    const Coord target = unit->getDestination();
                    const Coord size = getStructureSize(Structure_ConstructionYard);
                    for (const auto* blocker : unitList) {
                        const Coord at = blocker->getLocation();
                        if (blocker == unit || blocker->getOwner() != house || !blocker->isAGroundUnit()
                            || at.x < target.x || at.x >= target.x + size.x
                            || at.y < target.y || at.y >= target.y + size.y) continue;
                        SDL_Log("FIRST_REFINERY_MCV_BLOCKER: cycle=%u house=%d mcv=%u object=%u item=%u x=%d y=%d dest_x=%d dest_y=%d moving=%d forced=%d mode=%d",
                            cycle, h, unit->getObjectID(), blocker->getObjectID(), blocker->getItemID(),
                            at.x, at.y, blocker->getDestination().x, blocker->getDestination().y,
                            int(blocker->isMoving()), int(blocker->wasForced()), int(blocker->getAttackMode()));
                    }
                }
        if (!refinerySeen[h] && house->getNumItems(Structure_Refinery)) {
            refinerySeen[h] = true;
            for (const auto* structure : structureList) {
                if (structure->getOwner() != house || structure->getItemID() != Structure_Refinery) continue;
                SDL_Log("FIRST_REFINERY_COMPLETE: cycle=%u house=%d x=%d y=%d foundation_degrades=%d health=%d max_health=%d",
                    cycle, h, structure->getLocation().x, structure->getLocation().y,
                    int(structure->foundationDegrades), structure->getHealth().lround(), structure->getMaxHealth());
                break;
            }
        }
        if (cycle % MILLI2CYCLES(60000) == 0)
            SDL_Log("FIRST_REFINERY_INCOME: cycle=%u house=%d refineries=%d harvesters=%d income=%d credits=%d",
                cycle, h, house->getNumItems(Structure_Refinery), house->getNumItems(Unit_Harvester),
                house->getHarvestedSpice().lround(), house->getCredits());
        if (refinerySeen[h] || stallSeen[h] || house->getCredits() > 500) continue;
        stallSeen[h] = true;
        QuantBot* bot = nullptr;
        for (const auto& player : house->getPlayerList())
            if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) { bot = candidate; break; }
        if (!bot) continue;
        const Coord size = getStructureSize(Structure_Refinery);
        int physical = 0, reachable = 0, reachableShore = 0, shore = 0, safeShore = 0;
        for (int y = 0; y <= currentGameMap->getSizeY() - size.y; ++y)
            for (int x = 0; x <= currentGameMap->getSizeX() - size.x; ++x) {
                if (!currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, nullptr, false, Structure_Refinery)) continue;
                ++physical;
                const bool inRange = currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, house, false, Structure_Refinery);
                const unsigned sides = RefineryPlacement::roadFreeSandSides(*currentGameMap, x, y, size.x, size.y);
                reachable += inRange;
                reachableShore += inRange && sides;
                shore += sides != 0;
                if (!sides) continue;
                const bool access = bot->preservesGroundAccess(Structure_Refinery, Coord(x, y));
                const bool reserved = bot->overlapsReservedStructure(x, y, size.x, size.y);
                const bool safe = bot->siteDangerAt(Coord(x, y), size, Structure_Refinery) == 0;
                safeShore += access && !reserved && safe;
                bool visible = true;
                for (int ty = std::max(0, y - 1); ty <= std::min(currentGameMap->getSizeY() - 1, y + size.y); ++ty)
                    for (int tx = std::max(0, x - 1); tx <= std::min(currentGameMap->getSizeX() - 1, x + size.x); ++tx) {
                        const auto* tile = currentGameMap->getTile(tx, ty);
                        visible = visible && tile->isExploredByTeam(house->getTeamID()) && !tile->isFoggedByTeam(house->getTeamID());
                    }
                SDL_Log("FIRST_REFINERY_SITE: cycle=%u house=%d x=%d y=%d in_range=%d sand_sides=%u access=%d reserved=%d safe=%d visible=%d",
                    cycle, h, x, y, int(inRange), sides, int(access), int(reserved), int(safe), int(visible));
            }
        SDL_Log("FIRST_REFINERY_CENSUS: cycle=%u house=%d credits=%d physical=%d in_range=%d in_range_shore=%d shore=%d safe_shore=%d",
            cycle, h, house->getCredits(), physical, reachable, reachableShore, shore, safeShore);
        if (bot->botConfig().force.firstRefineryBridge) {
            for (const auto* structure : structureList) {
                if (structure->getOwner() != house || structure->getItemID() != Structure_ConstructionYard) continue;
                const auto* yard = static_cast<const BuilderBase*>(structure);
                Coord refinery = Coord::Invalid();
                int steps = 0, cost = 0;
                const Coord slab = bot->firstRefineryBridgeSlab(yard, house->getCredits(), refinery, steps, cost);
                SDL_Log("FIRST_REFINERY_BRIDGE_AUDIT: cycle=%u house=%d mode=%d campaign=%d lost_refineries=%d workers=%d refinery_available=%d slab_available=%d slab_x=%d slab_y=%d refinery_x=%d refinery_y=%d steps=%d cost=%d",
                    cycle, h, int(bot->gameMode), int(bot->campaignPolicyApplies()), house->getNumLostItems(Structure_Refinery),
                    bot->getAIHarvesterCount(), int(bot->campaignAvailableToBuild(yard, Structure_Refinery)),
                    int(bot->campaignAvailableToBuild(yard, Structure_Slab1)), slab.x, slab.y, refinery.x, refinery.y, steps, cost);
                break;
            }
        }
    }
}

namespace OpeningReplay {
constexpr Uint32 kEndCycle = 15000;
constexpr Uint32 kDigestStride = 50;

struct Digest {
    std::uint64_t world, bots, queues;
    std::uint64_t combined() const {
        GameStateDigest::Hasher hash;
        hash.mixUint64(world); hash.mixUint64(bots); hash.mixUint64(queues);
        return hash.value();
    }
    bool operator==(const Digest& other) const {
        return world == other.world && bots == other.bots && queues == other.queues;
    }
};

inline std::uint64_t hashBytes(const OMemoryStream& bytes) {
    GameStateDigest::Hasher hash;
    for (size_t i = 0; i < bytes.getDataLength(); ++i)
        hash.mixUint8(static_cast<unsigned char>(bytes.getData()[i]));
    return hash.value();
}

inline Digest digest(Game& game) {
    // Include controller schedules and paid, ordered production, not only the
    // physical world/RNG/credit fingerprint used by ordinary probe digests.
    OMemoryStream bots, queues;
    bots.open(); queues.open();
    for (int h = 0; h < NUM_HOUSES; ++h) if (const auto* house = game.getHouse(h))
        for (const auto& player : house->getPlayerList())
            if (const auto* bot = dynamic_cast<const QuantBot*>(player.get())) {
                bots.writeUint32(h); bot->save(bots);
            }
    for (const auto* structure : structureList)
        if (const auto* builder = dynamic_cast<const BuilderBase*>(structure)) {
            queues.writeUint32(builder->getObjectID());
            queues.writeUint32(builder->getCurrentProducedItem());
            queues.writeSint64(builder->getProductionProgress().getRawValue());
            queues.writeSint64(builder->getProductionProgressFromStartingCredits().getRawValue());
            queues.writeBool(builder->isOnHold());
            queues.writeBool(builder->isUpgrading());
            queues.writeUint32(builder->getProductionQueueSize());
            for (const auto& order : builder->getProductionQueue()) order.save(queues);
        }
    return {ProbeDigest::deep(game), hashBytes(bots), hashBytes(queues)};
}

struct Completion {
    int yard = -1, refinery = -1;
};

inline void observeCompletion(Game& game, int houseID, Completion& times) {
    if (times.yard >= 0 && times.refinery >= 0) return;
    const House* house = game.getHouse(houseID);
    for (const auto* structure : structureList) {
        if (structure->getOwner() != house || structure->getHealth() <= 0) continue;
        if (times.yard < 0 && structure->getItemID() == Structure_ConstructionYard)
            times.yard = static_cast<int>(game.getGameCycleCount());
        if (times.refinery < 0 && structure->getItemID() == Structure_Refinery)
            times.refinery = static_cast<int>(game.getGameCycleCount());
    }
}

struct Checkpoint {
    const char* moment;
    Uint32 cycle = 0;
    bool saved = false;
    std::string savePath, runtimePath, runtime;
    Completion completion;
};

struct Sample {
    Uint32 cycle;
    Digest state;
};

inline void run(std::unique_ptr<Game>& game, const char* requestedHouse, int minutes) {
    int houseID = HOUSE_INVALID;
    const char* branch = "setup";
    try {
        const auto require = [](bool okay, const char* reason) {
            if (!okay) throw std::runtime_error(reason);
        };
        const std::string_view value(requestedHouse);
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), houseID);
        require(parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size()
            && houseID >= 0 && houseID < NUM_HOUSES, "invalid_house");
        require(game->getGameCycleCount() == 0, "opening_must_start_at_cycle_zero");
        require(minutes > 0, "invalid_deadline");
        const Uint32 end = std::min(kEndCycle, static_cast<Uint32>(MILLI2CYCLES(minutes * 60000)));
        const auto botFor = [&]() -> QuantBot& {
            const House* house = game->getHouse(houseID);
            require(house && house->getPlayerList().size() == 1, "need_one_hard_quantbot");
            auto* bot = dynamic_cast<QuantBot*>(house->getPlayerList().front().get());
            require(bot && bot->getPlayerclass() == "qBotHard"
                && bot->difficulty == QuantBot::Difficulty::Hard && bot->role == AIRole::Both,
                "need_ordinary_hard_quantbot");
            require(bot->gameMode == QuantBot::GameMode::Custom && !bot->campaignPolicyApplies()
                && !game->isCitySimEnabled(), "need_non_city_custom_opening");
            return *bot;
        };
        require(game->isObserving() && !pLocalHouse, "need_all_ai_observer");
        for (int h = 0; h < NUM_HOUSES; ++h) if (const auto* house = game->getHouse(h))
            for (const auto& player : house->getPlayerList())
                require(!dynamic_cast<const HumanPlayer*>(player.get()), "human_controller_in_opening");
        QuantBot& initialBot = botFor();
        const House* initialHouse = game->getHouse(houseID);
        require(initialHouse->getNumItems(Structure_Refinery) == 0
            && initialHouse->getNumLostItems(Structure_Refinery) == 0
            && initialHouse->getNumItems(Unit_Harvester) == 0, "opening_already_has_refinery_income");
        const bool bridge = initialHouse->getNumItems(Structure_ConstructionYard) > 0;
        require(initialHouse->getNumLostItems(Structure_ConstructionYard) == 0, "opening_already_lost_yard");
        const auto requireSwitch = [&](const QuantBot& bot) {
            require(bridge ? bot.botConfig().force.firstRefineryBridge
                           : bot.botConfig().force.firstMcvSiteRecovery, "relevant_switch_not_on");
        };
        requireSwitch(initialBot);
        const std::string configHash = initialBot.botConfig().getConfigHash();
        std::map<Uint32, Coord> initialDestinations;
        for (const auto* unit : unitList)
            if (unit->getOwner() == initialHouse && unit->getItemID() == Unit_MCV)
                initialDestinations.emplace(unit->getObjectID(), unit->getDestination());
        require(bridge || !initialDestinations.empty(), "opening_has_no_initial_mcv");

        auto& telemetry = AITelemetry::log();
        require(telemetry.enabled(), "activation_requires_ai_telemetry");
        telemetry.stream.flush();
        std::ifstream events(telemetry.path());
        require(bool(events), "cannot_read_activation_telemetry");
        events.seekg(0, std::ios::end); // No chooser/planner is called by this observation.
        require(bool(events), "cannot_seek_activation_telemetry");
        auto eventOffset = events.tellg();
        auto readSequence = telemetry.sequence;
        const std::string houseToken = "\"house\":" + std::to_string(houseID) + ",";
        bool activated = false;
        Uint32 activationCycle = 0, actor = NONE_ID;
        unsigned activations = 0;
        Coord at = Coord::Invalid(), target = Coord::Invalid();
        const auto integer = [&](const std::string& row, const char* key) {
            const std::string token = std::string("\"") + key + "\":";
            const auto start = row.find(token);
            require(start != std::string::npos, "activation_telemetry_missing_field");
            std::int64_t number = 0;
            const auto field = std::from_chars(row.data() + start + token.size(), row.data() + row.size(), number);
            require(field.ec == std::errc{}, "activation_telemetry_invalid_number");
            return number;
        };
        const auto readActivation = [&] {
            require(telemetry.enabled() && !telemetry.captureLimited, "activation_telemetry_incomplete");
            if (readSequence == telemetry.sequence) return;
            telemetry.stream.flush();
            require(bool(telemetry.stream), "cannot_flush_activation_telemetry");
            events.clear();
            // clear() alone leaves libc++'s file buffer at the old EOF while the
            // telemetry writer appends. Seeking also refreshes that file buffer.
            events.seekg(eventOffset);
            require(bool(events), "cannot_seek_new_activation_telemetry");
            std::string row;
            while (std::getline(events, row)) {
                eventOffset = events.tellg();
                if (row.find(houseToken) == std::string::npos) continue;
                const bool event = row.find(bridge ? "\"event\":\"first_refinery_bridge\""
                    : "\"event\":\"first_mcv_site_recovery\"") != std::string::npos;
                if (event) {
                    activated = true; ++activations;
                    activationCycle = static_cast<Uint32>(integer(row, "cycle"));
                    actor = static_cast<Uint32>(integer(row, bridge ? "builder" : "mcv"));
                    at = Coord(static_cast<int>(integer(row, "x")), static_cast<int>(integer(row, "y")));
                    target = bridge
                        ? Coord(static_cast<int>(integer(row, "refinery_x")), static_cast<int>(integer(row, "refinery_y")))
                        : Coord::Invalid();
                    SDL_Log("FIRST_OPENING_REPLAY_EVENT: house=%d row=%s", houseID, row.c_str());
                } else if (!bridge && activated
                    && row.find("\"event\":\"mcv_opening_shore\"") != std::string::npos
                    && row.find("\"result\":\"shore_found\"") != std::string::npos
                    && integer(row, "mcv") == actor && integer(row, "cycle") == activationCycle) {
                    target = Coord(static_cast<int>(integer(row, "target_x")), static_cast<int>(integer(row, "target_y")));
                }
            }
            require(!events.bad(), "cannot_read_activation_telemetry");
            readSequence = telemetry.sequence;
        };
        const auto inMiddle = [&] {
            if (!activated || game->getHouse(houseID)->getNumItems(Structure_Refinery) != 0) return false;
            const ObjectBase* object = game->getObjectManager().getObject(actor);
            if (!object || object->getOwner() != game->getHouse(houseID)) return false;
            if (bridge) {
                const auto* yard = dynamic_cast<const BuilderBase*>(object);
                if (!yard || yard->getItemID() != Structure_ConstructionYard) return false;
                for (const auto& order : yard->getProductionQueue())
                    if (order.itemID == Structure_Slab1) return true;
                return false;
            }
            const auto* mcv = dynamic_cast<const MCV*>(object);
            const auto original = initialDestinations.find(actor);
            return mcv && original != initialDestinations.end() && target.isValid() && target != at
                && mcv->getDestination() == target && target != original->second
                && target != mcv->getLocation()
                && game->getHouse(houseID)->getNumItems(Structure_ConstructionYard) == 0;
        };
        const auto tick = [&] {
            const Uint32 before = game->getGameCycleCount();
            game->negotiatedBudget = 5000; game->carryOverTokens = 0;
            game->updateGameState();
            require(game->getGameCycleCount() == before + 1, "game_cycle_did_not_advance");
        };
        std::array<Checkpoint, 3> checkpoints{{{"before"}, {"middle"}, {"after"}}};
        for (auto& checkpoint : checkpoints) {
            const std::string prefix = "first-opening-replay-h" + std::to_string(houseID) + "-" + checkpoint.moment;
            checkpoint.savePath = prefix + ".sav";
            checkpoint.runtimePath = prefix + ".runtime";
        }
        Completion completion;
        observeCompletion(*game, houseID, completion);
        std::vector<Sample> baseline;
        baseline.reserve(end / kDigestStride + checkpoints.size() + 1);
        const auto logDigest = [&](const char* arm, const Sample& sample, const Digest& expected) {
            SDL_Log("FIRST_OPENING_REPLAY_DIGEST: house=%d branch=%s cycle=%u digest=%016llx expected=%016llx world=%016llx bots=%016llx queues=%016llx result=%s",
                houseID, arm, sample.cycle, static_cast<unsigned long long>(sample.state.combined()),
                static_cast<unsigned long long>(expected.combined()), static_cast<unsigned long long>(sample.state.world),
                static_cast<unsigned long long>(sample.state.bots), static_cast<unsigned long long>(sample.state.queues),
                sample.state == expected ? "pass" : "fail");
        };
        const auto sampleBaseline = [&]() {
            baseline.push_back({game->getGameCycleCount(), digest(*game)});
            logDigest("baseline", baseline.back(), baseline.back().state);
        };
        const auto save = [&](Checkpoint& checkpoint) {
            checkpoint.cycle = game->getGameCycleCount();
            checkpoint.completion = completion;
            require(game->saveGame(checkpoint.savePath), "cannot_save_checkpoint_world");
            checkpoint.runtime = game->saveObserverRuntime();
            std::ofstream runtime(checkpoint.runtimePath, std::ios::binary);
            runtime.write(checkpoint.runtime.data(), static_cast<std::streamsize>(checkpoint.runtime.size()));
            runtime.close();
            require(bool(runtime), "cannot_save_checkpoint_runtime");
            checkpoint.saved = true;
            SDL_Log("FIRST_OPENING_REPLAY_SAVE: house=%d moment=%s cycle=%u digest=%016llx yard_cycle=%d refinery_cycle=%d save=%s runtime=%s runtime_bytes=%zu",
                houseID, checkpoint.moment, checkpoint.cycle, static_cast<unsigned long long>(baseline.back().state.combined()),
                completion.yard, completion.refinery, checkpoint.savePath.c_str(), checkpoint.runtimePath.c_str(), checkpoint.runtime.size());
        };
        SDL_Log("FIRST_OPENING_REPLAY_SETUP: house=%d mode=%s end_cycle=%u digest_stride=%u class=qBotHard first_refinery_bridge=%d first_mcv_site_recovery=%d config_hash=%s",
            houseID, bridge ? "bridge" : "mcv_site_recovery", end, kDigestStride,
            int(initialBot.botConfig().force.firstRefineryBridge), int(initialBot.botConfig().force.firstMcvSiteRecovery), configHash.c_str());
        branch = "baseline";
        game->bPause = false;
        sampleBaseline(); save(checkpoints[0]);
        while (game->getGameCycleCount() < end) {
            tick();
            if (!checkpoints[1].saved) readActivation();
            observeCompletion(*game, houseID, completion);
            const bool middle = !checkpoints[1].saved && inMiddle();
            const bool after = !checkpoints[2].saved && completion.refinery >= 0;
            if (after && !checkpoints[1].saved)
                SDL_Log("FIRST_OPENING_REPLAY_MIDDLE_AUDIT: house=%d activated=%d activations=%u object=%u x=%d y=%d target_x=%d target_y=%d sequence=%llu",
                    houseID, int(activated), activations, actor, at.x, at.y, target.x, target.y,
                    static_cast<unsigned long long>(readSequence));
            require(!after || checkpoints[1].saved, "refinery_completed_before_middle_checkpoint");
            if (middle || after || game->getGameCycleCount() % kDigestStride == 0 || game->getGameCycleCount() == end)
                sampleBaseline();
            if (middle) {
                SDL_Log("FIRST_OPENING_REPLAY_ACTIVATION: house=%d event=%s event_cycle=%u snapshot_cycle=%u object=%u activations=%u x=%d y=%d target_x=%d target_y=%d slab_queued=%d redirected_mcv=%d yards=%d refineries=%d",
                    houseID, bridge ? "first_refinery_bridge" : "first_mcv_site_recovery", activationCycle,
                    game->getGameCycleCount(), actor, activations, at.x, at.y, target.x, target.y,
                    int(bridge), int(!bridge), game->getHouse(houseID)->getNumItems(Structure_ConstructionYard),
                    game->getHouse(houseID)->getNumItems(Structure_Refinery));
                save(checkpoints[1]); events.close();
            }
            if (after) save(checkpoints[2]);
        }
        require(checkpoints[1].saved, "real_middle_activation_not_reached");
        require(checkpoints[2].saved && completion.yard >= 0, "refinery_or_yard_not_completed_before_deadline");
        require(checkpoints[0].cycle < checkpoints[1].cycle && checkpoints[1].cycle < checkpoints[2].cycle,
            "checkpoint_moments_not_distinct");
        const Completion uninterrupted = completion;
        SDL_Log("FIRST_OPENING_REPLAY_BRANCH: house=%d branch=baseline start_cycle=0 end_cycle=%u checkpoints=%zu digest=%016llx yard_cycle=%d refinery_cycle=%d result=pass",
            houseID, end, baseline.size(), static_cast<unsigned long long>(baseline.back().state.combined()),
            uninterrupted.yard, uninterrupted.refinery);

        size_t comparisons = 0;
        for (const auto& checkpoint : checkpoints) {
            branch = checkpoint.moment;
            // The same ownership/global-pointer and observer-runtime handoff as
            // runOriginalCampaignContinuation; never reapply styles or orders.
            game.reset(); currentGame = nullptr; pLocalPlayer = nullptr; pLocalHouse = nullptr;
            game = std::make_unique<Game>(); currentGame = game.get();
            game->bReplay = true; game->initGame(GameInitSettings(checkpoint.savePath)); game->bReplay = false;
            game->initializeGameLoop(); game->bPause = false;
            game->frameTiming.unitPhases = std::getenv("BALANCE_UNIT_PHASE_TIMING") != nullptr;
            require(game->getGameCycleCount() == checkpoint.cycle, "loaded_checkpoint_cycle_changed");
            QuantBot& loadedBot = botFor();
            requireSwitch(loadedBot);
            require(loadedBot.botConfig().getConfigHash() == configHash, "saved_rules_config_changed");
            game->loadObserverRuntime(checkpoint.runtime);
            SDL_Log("FIRST_OPENING_REPLAY_LOAD: house=%d moment=%s cycle=%u first_refinery_bridge=%d first_mcv_site_recovery=%d config_hash=%s rules_pinned=1",
                houseID, checkpoint.moment, checkpoint.cycle, int(loadedBot.botConfig().force.firstRefineryBridge),
                int(loadedBot.botConfig().force.firstMcvSiteRecovery), configHash.c_str());
            completion = checkpoint.completion;
            auto expected = std::lower_bound(baseline.begin(), baseline.end(), checkpoint.cycle,
                [](const Sample& sample, Uint32 cycle) { return sample.cycle < cycle; });
            size_t checked = 0;
            for (;;) {
                if (expected != baseline.end() && game->getGameCycleCount() == expected->cycle) {
                    const Sample actual{game->getGameCycleCount(), digest(*game)};
                    logDigest(checkpoint.moment, actual, expected->state);
                    require(actual.state == expected->state, "checkpoint_continuation_digest_drift");
                    ++expected; ++checked;
                }
                if (game->getGameCycleCount() == end) break;
                tick(); observeCompletion(*game, houseID, completion);
            }
            require(expected == baseline.end(), "continuation_missed_digest_checkpoints");
            require(completion.yard == uninterrupted.yard && completion.refinery == uninterrupted.refinery,
                "yard_or_refinery_completion_cycle_drift");
            comparisons += checked;
            SDL_Log("FIRST_OPENING_REPLAY_BRANCH: house=%d branch=%s start_cycle=%u end_cycle=%u checkpoints=%zu digest=%016llx yard_cycle=%d refinery_cycle=%d result=pass",
                houseID, checkpoint.moment, checkpoint.cycle, end, checked,
                static_cast<unsigned long long>(baseline.back().state.combined()), completion.yard, completion.refinery);
        }
        SDL_Log("FIRST_OPENING_REPLAY_RESULT: house=%d mode=%s before_cycle=%u middle_cycle=%u after_cycle=%u end_cycle=%u loaded=3 comparisons=%zu digest=%016llx yard_cycle=%d refinery_cycle=%d result=pass",
            houseID, bridge ? "bridge" : "mcv_site_recovery", checkpoints[0].cycle, checkpoints[1].cycle,
            checkpoints[2].cycle, end, comparisons, static_cast<unsigned long long>(baseline.back().state.combined()),
            uninterrupted.yard, uninterrupted.refinery);
    } catch (const std::exception& error) {
        SDL_Log("FIRST_OPENING_REPLAY_RESULT: house=%d branch=%s cycle=%u result=fail reason=%s",
            houseID, branch, game ? game->getGameCycleCount() : 0, error.what());
        throw;
    }
}
} // namespace OpeningReplay
} // namespace FirstRefineryProbe
