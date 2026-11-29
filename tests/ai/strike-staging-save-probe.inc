// Exact-save diagnostics only; never linked into the shipped executable.
// Stefan's save "group" (2026-11-29): "the ai needs to monitor the success of its assaults. if it is
// unsuccessful at a certain assault size it needs to use a larger assault force next time, up until it
// gets to a large percentage of total mlimit. it needs to pool existing units as well as newly built
// units into this attack squad." Continue the save and report, per QuantBot house, every whole-army
// wave it launches (QuantBot::forceStats, the telemetry the duel reports read) with the strike that
// left (its size, its members and how many of them did not exist when the save was loaded), and every
// 30 s its army by state - hunting, idle on the ground, standing at its pool (staging) point,
// defending and garrisoned - with the adaptive strike size, the success streak and the units built
// after the load that have stood in the pool or left in a strike. The bot's own STRIKE_STAGING lines
// (hold, strike, scored) carry every size decision. tests/ai/strike-staging-save.py asserts the arms.

namespace StrikeStagingSave {

const QuantBot* bot(const House* house) {
    for (const auto& player : house->getPlayerList())
        if (const auto* candidate = dynamic_cast<const QuantBot*>(player.get())) return candidate;
    return nullptr;
}

int priceOf(const UnitBase* unit) {
    return std::max(100, currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price);
}

/// Per house: the units that existed when the save was loaded, and the units built after it that
/// have stood idle in the pool or left in a strike (the pool's newcomers).
struct Pool {
    std::set<Uint32> loaded;
    std::set<Uint32> joined;
    std::set<Uint32> struck;     // every unit that left in a strike
    int rejoined = 0;            // strike members that had left in an earlier strike (survivors)
};

Coord poolPoint(const QuantBot* quantBot) {
    return quantBot->bundlePoint.isValid() ? quantBot->bundlePoint : quantBot->bundleCentre;
}

bool atPoint(const UnitBase* unit, Coord point) {
    const Coord at = unit->getLocation();
    return point.isValid() && std::max(std::abs(at.x - point.x), std::abs(at.y - point.y))
        <= ForceConcentrationPolicy::kBundleClearMaxTiles + 2;
}

void sample(Game& game, const char* phase, Uint32 first, std::array<Pool, NUM_HOUSES>& pools) {
    std::array<int64_t, NUM_HOUSES> garrisoned{};
    for (const auto* structure : structureList)
        if (const auto* zone = dynamic_cast<const ZoneStructure*>(structure))
            for (const Uint32 id : zone->getGarrison())
                if (const auto* unit = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id)))
                    garrisoned[unit->getOwner()->getHouseID()] += priceOf(unit);
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        const QuantBot* quantBot = house ? bot(house) : nullptr;
        if (!quantBot || !house->isAlive()) continue;
        auto& pool = pools[h];
        const Coord point = poolPoint(quantBot);
        int64_t ground = 0, hunting = 0, idle = 0, staged = 0, defending = 0, air = 0, stagedNew = 0;
        int groundUnits = 0, stagedNewUnits = 0;
        for (const auto* unit : unitList) {
            if (unit->getOwner() != house || unit->getHealth() <= 0 || !unit->isActive() || !unit->canAttack()
                || !QuantBotBuildPolicy::militaryItem(unit->getItemID()) || unit->getItemID() == Unit_Saboteur) continue;
            const int price = priceOf(unit);
            if (!unit->isAGroundUnit()) { air += price; continue; }
            ground += price; ++groundUnits;
            const auto role = quantBot->unitRole(unit, {QuantBot::UnitRole::Defence, QuantBot::UnitRole::LiveDefence,
                                                        QuantBot::UnitRole::BaseDefence});
            if (role != QuantBot::UnitRole::Free) defending += price;
            else if (unit->getAttackMode() == HUNT) hunting += price;
            else {
                idle += price;
                if (atPoint(unit, point)) {
                    staged += price;
                    if (!pool.loaded.count(unit->getObjectID())) {
                        stagedNew += price; ++stagedNewUnits;
                        pool.joined.insert(unit->getObjectID());
                    }
                }
            }
        }
        const auto& stats = quantBot->forceStats;
        const auto& force = quantBot->botConfig().force;
        SDL_Log("STRIKE_STAGING_SAVE: %s", AITelemetry::Record().set("phase", phase).set("house", h)
            .set("team", house->getTeamID()).set("difficulty", static_cast<int>(quantBot->difficulty))
            .set("cycle", game.getGameCycleCount()).set("elapsed", game.getGameCycleCount() - first)
            .set("strike_staging", int(quantBot->strikeStaging()))
            .set("strike_max_percent", force.strikeStagingMaxPercent)
            .set("strike_growth_percent", quantBot->strikeGrowthPercent())
            .set("limit", quantBot->militaryValueLimit).set("army_value", quantBot->militaryUnitValue())
            .set("ground_value", ground).set("ground_units", groundUnits).set("hunting_value", hunting)
            .set("idle_value", idle).set("staged_value", staged).set("staged_new_value", stagedNew)
            .set("staged_new_units", stagedNewUnits).set("defending_value", defending)
            .set("air_value", air).set("garrisoned_value", garrisoned[h]).set("credits", house->getCredits())
            .set("bundle_x", point.isValid() ? point.x : -1).set("bundle_y", point.isValid() ? point.y : -1)
            .set("wave_launched", quantBot->customWave.launched).set("gate_since", quantBot->bundleGateSince)
            .set("attack_timer", quantBot->attackTimer)
            .set("strike_size", quantBot->strike.size).set("strike_streak", quantBot->strike.successes)
            .set("strike_out", int(quantBot->strike.out())).set("strikes_scored", stats.strikesScored)
            .set("strike_successes", stats.strikeSuccesses)
            .set("pool_joined", static_cast<int64_t>(pool.joined.size()))
            .set("struck_units", static_cast<int64_t>(pool.struck.size())).set("rejoined", pool.rejoined)
            .set("waves", stats.wavesLaunched).set("strike_holds", stats.strikeHolds)
            .set("sized_responses", stats.sizedResponses).set("declined_responses", stats.declinedResponses)
            .set("kill_value", house->getKillValue()).set("loss_value", house->getLossValue())
            .set("structures_destroyed", house->getNumDestroyedStructures())
            .set("units_destroyed", house->getNumDestroyedUnits()).json().c_str());
    }
}
} // namespace StrikeStagingSave

void runStrikeStagingSave(Game& game, int minutes) {
    const Uint32 first = game.getGameCycleCount();
    std::array<int, NUM_HOUSES> waves{};
    std::array<StrikeStagingSave::Pool, NUM_HOUSES> pools;
    for (int h = 0; h < NUM_HOUSES; ++h)
        if (const House* house = game.getHouse(h))
            if (const QuantBot* quantBot = StrikeStagingSave::bot(house)) waves[h] = quantBot->forceStats.wavesLaunched;
    for (const auto* unit : unitList)
        if (unit->getOwner()) pools[unit->getOwner()->getHouseID()].loaded.insert(unit->getObjectID());
    StrikeStagingSave::sample(game, "loaded", first, pools);
    const Uint32 end = first + MILLI2CYCLES(minutes * 60000);
    Uint32 next = first + MILLI2CYCLES(30000);
    while (!game.finished && game.getGameCycleCount() < end) {
        game.updateGameState();
        // Every whole-army wave, as the house launched it (forceStats and the strike record are
        // updated at the launch).
        for (int h = 0; h < NUM_HOUSES; ++h) {
            const House* house = game.getHouse(h);
            const QuantBot* quantBot = house ? StrikeStagingSave::bot(house) : nullptr;
            if (!quantBot || quantBot->forceStats.wavesLaunched == waves[h]) continue;
            waves[h] = quantBot->forceStats.wavesLaunched;
            const auto& stats = quantBot->forceStats;
            const int limit = quantBot->militaryValueLimit;
            auto& pool = pools[h];
            // The strike's members built after the load (the pool's newcomers) and those that left
            // in an earlier strike (its survivors).
            int newMembers = 0, survivors = 0;
            const bool struck = stats.lastWaveRelease != 0 && quantBot->strike.out();
            if (struck)
                for (const Uint32 id : quantBot->strike.members) {
                    if (!pool.loaded.count(id)) { ++newMembers; pool.joined.insert(id); }
                    if (pool.struck.count(id)) ++survivors;
                    pool.struck.insert(id);
                }
            pool.rejoined += survivors;
            SDL_Log("STRIKE_STAGING_SAVE_WAVE: %s", AITelemetry::Record().set("house", h)
                .set("cycle", game.getGameCycleCount()).set("elapsed", game.getGameCycleCount() - first)
                .set("wave", stats.wavesLaunched).set("value", stats.lastWaveValue).set("members", stats.lastWaveMembers)
                .set("limit", limit).set("limit_bps", limit > 0 ? int(int64_t(stats.lastWaveValue) * 10000 / limit) : 0)
                .set("release", ForceConcentrationPolicy::strikeReleaseName(stats.lastWaveRelease))
                .set("strike_staging", int(quantBot->strikeStaging()))
                .set("strike", int(struck)).set("strike_size", struck ? quantBot->strike.gatheredFor : 0)
                .set("strike_start", struck ? quantBot->strike.start : 0)
                .set("strike_members", struck ? static_cast<int64_t>(quantBot->strike.members.size()) : 0)
                .set("new_members", newMembers).set("survivors", survivors)
                .set("strike_holds", stats.strikeHolds).set("army_value", quantBot->militaryUnitValue()).json().c_str());
        }
        if (game.getGameCycleCount() >= next) {
            StrikeStagingSave::sample(game, "sample", first, pools);
            next += MILLI2CYCLES(30000);
        }
    }
    StrikeStagingSave::sample(game, "finished", first, pools);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=strike_staging_save",
        game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
