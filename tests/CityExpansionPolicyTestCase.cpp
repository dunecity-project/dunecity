// AiParallelYards and AiRockExpansion (CityExpansionPolicy.h, docs/handover/2026-11-29-ai-city-expansion.md):
// the yard target, its cap and backlog rule, the zone-room trigger, how both reach the colonisation decision,
// and the three config keys (off by default, read, written and hashed only when they change anything).

#include <players/CityExpansionPolicy.h>
#include <players/QuantBotColonisationPolicy.h>
#include <players/QuantBotConfig.h>
#include <players/RockExpansionPolicy.h>

#include <catch2/catch_all.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace P = CityExpansionPolicy;
namespace C = QuantBotColonisationPolicy;

TEST_CASE("AiParallelYards: one yard per 1,500 credits a minute of income, at least one, at most the cap",
          "[ai][city-expansion][policy]") {
    REQUIRE(P::incomeYards(-500) == 0);
    REQUIRE(P::incomeYards(0) == 0);
    REQUIRE(P::incomeYards(1) == 1);
    REQUIRE(P::incomeYards(1500) == 1);
    REQUIRE(P::incomeYards(1501) == 2);
    REQUIRE(P::incomeYards(4500) == 3);
    REQUIRE(P::incomeYards(7500) == 5);
    // Stefan's winning city: 25.8k a minute of tax paid for his 18 yards.
    REQUIRE(P::incomeYards(25800) == 18);
    REQUIRE(P::yardTarget(25800, 6, false, P::kMaxYardCap) == 18);
    // Monotonic in income.
    for (int income = 0; income < 60000; income += 250)
        REQUIRE(P::yardTarget(income, 3, false, P::kMaxYardCap) <= P::yardTarget(income + 250, 3, false, P::kMaxYardCap));
    // The floor is one yard, the cap the configured one (default 16), and the cap itself is held to 1..32.
    REQUIRE(P::yardTarget(0, 0, false, P::kDefaultYardCap) == 1);
    REQUIRE(P::yardTarget(-9000, 4, false, P::kDefaultYardCap) == 1);
    REQUIRE(P::yardTarget(25800, 6, false, P::kDefaultYardCap) == 16);
    REQUIRE(P::yardTarget(25800, 6, false, 8) == 8);
    REQUIRE(P::yardTarget(25800, 6, false, 0) == 1);
    REQUIRE(P::yardTarget(900000, 6, false, 99) == P::kMaxYardCap);
    REQUIRE(P::kDefaultYardCap == 16);
    REQUIRE(P::kIncomePerYard == 1500);
}

TEST_CASE("AiParallelYards: a backlog asks for one yard more than stand, the income rule otherwise",
          "[ai][city-expansion][policy]") {
    // Every yard busy for longer than the wait: one more than the standing yards, however poor.
    REQUIRE(P::yardTarget(0, 2, true, P::kDefaultYardCap) == 3);
    REQUIRE(P::yardTarget(0, 5, true, P::kDefaultYardCap) == 6);
    // The larger of the two rules wins.
    REQUIRE(P::yardTarget(9000, 2, true, P::kDefaultYardCap) == 6);
    REQUIRE(P::yardTarget(1500, 4, true, P::kDefaultYardCap) == 5);
    // Still capped.
    REQUIRE(P::yardTarget(0, 16, true, P::kDefaultYardCap) == 16);

    const int64_t wait = 20 * 3750 / 60;   // kBacklogSeconds of game cycles
    REQUIRE(P::kBacklogSeconds == 20);
    // No yards, an idle yard, or one that finishes within the wait: no backlog.
    REQUIRE_FALSE(P::backlogged({}, wait));
    REQUIRE_FALSE(P::backlogged({wait + 500, P::kIdle}, wait));
    REQUIRE_FALSE(P::backlogged({wait + 500, wait}, wait));
    REQUIRE_FALSE(P::backlogged({wait + 500, 0}, wait));
    // Every yard busy past the wait.
    REQUIRE(P::backlogged({wait + 1}, wait));
    REQUIRE(P::backlogged({wait + 1, wait * 9}, wait));

    // A yard's remaining cycles: the unpaid share of its item plus everything queued behind it.
    REQUIRE(P::remainingBuildCycles(1000, 0, 1200, 0) == 1200);
    REQUIRE(P::remainingBuildCycles(1000, 500, 1200, 0) == 600);
    REQUIRE(P::remainingBuildCycles(1000, 1000, 1200, 300) == 300);
    REQUIRE(P::remainingBuildCycles(1000, 1500, 1200, 0) == 0);
    REQUIRE(P::remainingBuildCycles(1000, -10, 1200, 0) == 1200);
    REQUIRE(P::remainingBuildCycles(0, 0, 1200, 600) == 600);
    REQUIRE(P::remainingBuildCycles(900, 0, 0, -5) == 1);
}

TEST_CASE("AiRockExpansion: the zone-room trigger needs demand and either no zone site or a five-minute stall",
          "[ai][city-expansion][policy]") {
    constexpr uint32_t minute = 3750;
    REQUIRE(P::kZoneStallMinutes == 5);
    REQUIRE_FALSE(P::zoneStalled(5 * minute - 1, 0, minute));
    REQUIRE(P::zoneStalled(5 * minute, 0, minute));
    REQUIRE(P::zoneStalled(100 * minute, 20 * minute, minute));
    // A growth stamp after the clock (a reload, a fresh count) is no stall.
    REQUIRE_FALSE(P::zoneStalled(10, 20, minute));
    REQUIRE(P::zoneRoomExhausted(true, true, false));
    REQUIRE(P::zoneRoomExhausted(true, false, true));
    REQUIRE_FALSE(P::zoneRoomExhausted(true, false, false));
    // No demand: neither a missing site nor a standstill sends anyone.
    REQUIRE_FALSE(P::zoneRoomExhausted(false, true, true));
}

TEST_CASE("City expansion flags reach the colonisation decision only through their own switches",
          "[ai][city-expansion][policy]") {
    C::Demand demand;
    demand.citySim = demand.customGame = demand.siteAvailable = true;
    demand.freeFootprints = C::kCrampedFootprints + 10;   // room at home: not built out
    demand.yards = 1;
    demand.yardsOnFormation = 1;
    REQUIRE_FALSE(C::due(demand));
    REQUIRE_FALSE(C::missionDue(demand));
    // AiRockExpansion: nowhere left to zone buys and sends a colonist although the base has room.
    demand.zoneRoomExhausted = true;
    REQUIRE(C::due(demand));
    REQUIRE(C::missionDue(demand));
    // ...but never without a destination, a standing yard, outside custom city games, or past the lobby limit.
    for (auto blocked : {&C::Demand::siteAvailable, &C::Demand::citySim, &C::Demand::customGame}) {
        auto d = demand;
        d.*blocked = false;
        REQUIRE_FALSE(C::due(d));
        REQUIRE_FALSE(C::missionDue(d));
    }
    {
        auto d = demand;
        d.campaignGame = true;
        REQUIRE_FALSE(C::due(d));
        REQUIRE_FALSE(C::missionDue(d));
        d = demand;
        d.yards = 0;
        REQUIRE_FALSE(C::due(d));
        REQUIRE_FALSE(C::missionDue(d));
        d = demand;
        d.yardLimit = 1;
        REQUIRE_FALSE(C::due(d));
        REQUIRE_FALSE(C::missionDue(d));
        d = demand;
        d.mcvsIncludingQueued = 1;   // one colonist at a time
        REQUIRE_FALSE(C::due(d));
    }
    // AiParallelYards: a formation's yard share no longer sends an MCV away; built-out rock still does.
    demand.zoneRoomExhausted = false;
    demand.yardsOnFormation = C::kYardsPerFormation;
    REQUIRE(C::missionDue(demand));
    demand.homeYards = true;
    REQUIRE_FALSE(C::missionDue(demand));
    demand.freeFootprints = C::kCrampedFootprints - 1;
    REQUIRE(C::missionDue(demand));
    demand.freeFootprints = C::kCrampedFootprints + 10;
    demand.zoneRoomExhausted = true;
    REQUIRE(C::missionDue(demand));
}

TEST_CASE("City expansion: the switches default off, round trip, clamp the cap and hash only when they matter",
          "[ai][city-expansion][config]") {
    const QuantBotConfig defaults;
    REQUIRE_FALSE(defaults.force.aiParallelYards);
    REQUIRE_FALSE(defaults.force.aiRockExpansion);
    REQUIRE(defaults.force.aiParallelYardsCap == P::kDefaultYardCap);
    // An explicit default changes nothing, so it keeps the hash.
    std::vector<std::string> hashes{defaults.getConfigHash()};
    auto load = [](const std::string& body, QuantBotConfig& into) {
        const auto path = std::filesystem::temp_directory_path() / ("quantbot-city-expansion-"
            + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ini");
        {
            std::ofstream file(path);
            file << "[Force Concentration]\n" << body;
        }
        const bool ok = into.applyOverrides(path.string());
        std::filesystem::remove(path);
        return ok;
    };
    {
        QuantBotConfig explicitDefaults;
        REQUIRE(load("AiParallelYards=false\nAiParallelYardsCap=16\nAiRockExpansion=false\n", explicitDefaults));
        REQUIRE(explicitDefaults.getConfigHash() == defaults.getConfigHash());
    }
    for (const char* body : {"AiParallelYards=true\n", "AiRockExpansion=true\n", "AiParallelYardsCap=8\n",
                             "AiParallelYards=true\nAiParallelYardsCap=24\n",
                             "AiParallelYards=true\nAiRockExpansion=true\n"}) {
        QuantBotConfig loaded;
        REQUIRE(load(body, loaded));
        for (const auto& hash : hashes) REQUIRE(loaded.getConfigHash() != hash);
        hashes.push_back(loaded.getConfigHash());
        const auto path = std::filesystem::temp_directory_path() / ("quantbot-city-expansion-saved-"
            + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ini");
        REQUIRE(loaded.save(path.string()));
        QuantBotConfig restored;
        REQUIRE(restored.applyOverrides(path.string()));
        std::filesystem::remove(path);
        REQUIRE(restored.force.aiParallelYards == loaded.force.aiParallelYards);
        REQUIRE(restored.force.aiParallelYardsCap == loaded.force.aiParallelYardsCap);
        REQUIRE(restored.force.aiRockExpansion == loaded.force.aiRockExpansion);
        REQUIRE(restored.getConfigHash() == loaded.getConfigHash());
    }
    QuantBotConfig low, high;
    REQUIRE(load("AiParallelYardsCap=0\n", low));
    REQUIRE(load("AiParallelYardsCap=99\n", high));
    REQUIRE(low.force.aiParallelYardsCap == P::kMinYardCap);
    REQUIRE(high.force.aiParallelYardsCap == P::kMaxYardCap);
}

TEST_CASE("AiRockExpansion: far ground on a formation the city already holds is a site only with the gap",
          "[ai][city-expansion][policy]") {
    // One long formation (x 2..61, y 2..17), a building of ours at its west end with build range x 2..7, and sand
    // around it. Alkozeltser 4 Cities' shared formations: the only other rock is the far end of our own.
    constexpr int w = 70, h = 20;
    std::vector<RockExpansionPolicy::Tile> tiles(w * h);
    auto at = [&](int x, int y) { return y * w + x; };
    for (auto& tile : tiles) { tile.free = true; tile.walkable = true; }
    for (int y = 2; y < 18; ++y)
        for (int x = 2; x < 62; ++x) {
            tiles[at(x, y)].rock = true;
            tiles[at(x, y)].home = x < 8;
        }
    tiles[at(3, 3)].owned = true;
    tiles[at(3, 3)].free = false;
    tiles[at(3, 3)].walkable = false;
    const std::vector<int> starts{at(5, 5)}, none;

    // Without the gap the whole formation is home: no site.
    REQUIRE_FALSE(RockExpansionPolicy::choose(w, h, tiles, starts, none, none, at(3, 3)).valid());
    RockExpansionPolicy::Rejects refused;
    REQUIRE_FALSE(RockExpansionPolicy::choose(w, h, tiles, starts, none, none, at(3, 3), 48, 0, &refused).valid());
    REQUIRE(refused.owned > 0);
    REQUIRE(refused.onlyOwned == refused.owned);
    REQUIRE(refused.eligible == 0);

    // With it: the nearest site whose every tile is at least the gap from the build range (x <= 7).
    RockExpansionPolicy::Rejects counted;
    const auto site = RockExpansionPolicy::choose(w, h, tiles, starts, none, none, at(3, 3), 48, P::kOwnFormationGap,
                                                  &counted);
    REQUIRE(site.valid());
    REQUIRE(site.x == 7 + P::kOwnFormationGap);
    REQUIRE(counted.eligible > 0);
    REQUIRE(counted.owned > 0);   // the ground inside the gap is still home

    // The gap is measured from the build range, not the formation: a range reaching x 30 pushes the site past 36.
    for (int y = 2; y < 18; ++y)
        for (int x = 8; x <= 30; ++x) tiles[at(x, y)].home = true;
    const auto farther = RockExpansionPolicy::choose(w, h, tiles, starts, none, none, at(3, 3), 48, P::kOwnFormationGap);
    REQUIRE(farther.valid());
    REQUIRE(farther.x == 30 + P::kOwnFormationGap);

    // The other rules still hold: an enemy at x 38 refuses far ground within 12 tiles of it, so the site moves
    // to x 50.
    const std::vector<int> enemy{at(38, 9)};
    const auto guarded = RockExpansionPolicy::choose(w, h, tiles, starts, enemy, none, at(3, 3), 48, P::kOwnFormationGap);
    REQUIRE(guarded.valid());
    REQUIRE(guarded.x == 50);
}
