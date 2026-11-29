// Private balance executable: QuantBot PlaneSpam (default off) and the paid plane that takes off at once.
// Stefan, 2026-11-29: "revert planes so that they take no build time so you can spam them when you have
// excess money. see stale save on mba. the ai cant break the gridlock. the mass assaults will help but
// also mass airplanes will too".
//  - Excess money is cash beyond twice the house's spending reserve (CityAircraft::planeSpamBuys): the
//    reserve buyCityAirplanes always keeps after a plane, held twice over.
//  - The army is capped (queue-inclusive value at its military budget) or stalled (every military
//    producer busy, or none): QuantBot::planeSpamArmyHeld.
//  - Then one build pass buys plane after plane, each taking off as it is paid for, up to the ten in
//    the air; the next pass buys none while ten fly. Off, the same house buys at most one per Airport.
// Not before the economy is built out (Main, 2026-11-29, after every AI spent its starting cash on planes
// in Stefan's Alkozeltser game: "Starting cash isn't 'excess'"):
//  - nothing in the first ten minutes, whatever the starting cash; at ten minutes the same house spams;
//  - nothing while a zone kind the city still admits has a legal site (QuantBot::cityBuiltOutForPlanes);
//    the fixture blocks every site by turning the free rock to mountain;
//  - heaps of money (CityAircraft::richBuys, a game rule) wait for the same ten minutes and built-out
//    city since protocol 224, PlaneSpam on or off;
//  - at most 30% of the window's income on planes (CityAircraft::PlaneSpamWindow), saved with QuantBot.
// Full QuantBot::build() decides; the planes are the real Airport's.

#include <structures/Airport.h>
#include <units/AmbientAirplane.h>

namespace PlaneSpamProbe {
using TechProductionProbe::require;
namespace CA = DuneCity::CityAircraft;

struct Arm {
    int planes = 0;           ///< own city airplanes in the air after the first pass
    int bought = 0;           ///< of them bought (paid and launched in that pass)
    int afterSecond = 0;      ///< after a second pass
    Uint64 spamBought = 0;    ///< planes PlaneSpam bought in the first pass
    Uint64 spamSecond = 0;    ///< and in both passes
    int credits = 0;          ///< house credits after the first pass
    int64_t allowance = 0;    ///< the window's plane budget after the first pass
    int reserve = 0;          ///< the reserve the first pass kept after a plane
};

struct Fixture {
    TechProductionProbe::World world;
    Airport* airport = nullptr;

    explicit Fixture(bool planeSpam)
        : world("dunecity", "qBotHard", false, TechProductionProbe::Stage::Complete,
                TechProductionProbe::Army::ReadyLight) {
        const auto& options = world.game->getGameInitSettings().getGameOptions();
        require(world.game->isCitySimEnabled() && options.cityPlanePurchase && options.cityPlaneBombing
                    && options.cityPlaneBombingRuns,
                "PlaneSpam fixture does not play the Dune City plane rules");
        airport = dynamic_cast<Airport*>(world.place(Structure_Airport));
        require(airport != nullptr, "PlaneSpam fixture could not place an Airport");
        for (int i = 0; i < 8 && !world.owner->hasPower(); ++i) world.place(Structure_WindTrap);
        require(world.owner->hasPower(), "PlaneSpam fixture Airport is not powered");
        bool enemyBuilding = false;
        for (const auto* structure : structureList)
            enemyBuilding |= structure->getOwner() == world.enemy && structure->getHealth() > 0;
        require(enemyBuilding, "PlaneSpam fixture has no enemy building to bomb");
        auto config = std::make_shared<QuantBotConfig>(world.bot->botConfig());
        config->force.planeSpam = planeSpam;
        world.bot->configOverride = config;
        require(world.owner->getNumItems(Unit_AmbientAirplane) == 0, "PlaneSpam fixture started with a plane");
    }

    int planes() const { return world.owner->getNumItems(Unit_AmbientAirplane); }

    /// The army at its value limit: production can take no more of the money.
    void cap() { world.bot->militaryValueLimit = world.bot->militaryUnitValue(); }

    void at(Uint32 cycle) { world.game->gameCycleCount = cycle; }

    /// The house has earned `credits` (spice harvested, no tax). With `fullWindow`, a whole window ends
    /// at this cycle with nothing counted before it, so its income is exactly `credits`.
    void earned(int64_t credits, bool fullWindow) {
        world.owner->harvestedSpice = FixPoint(static_cast<int>(credits));
        world.owner->cityTaxReceipts = 0;
        require(world.bot->planeSpamIncome() == credits, "PlaneSpam fixture income is not the house's");
        if (fullWindow) world.bot->planeSpamWindow_ = {world.game->gameCycleCount - CA::kPlaneSpamWindowCycles, 0, 0, 0};
    }

    /// No legal zone site: every rock or slab tile without a structure or zone becomes mountain (zones
    /// anchor on rock or slab; units do not count, a zone may be placed where they stand).
    void blockZoneSites() {
        auto* map = currentGameMap;
        for (int x = 0; x < map->getSizeX(); ++x)
            for (int y = 0; y < map->getSizeY(); ++y) {
                auto* tile = map->getTile(x, y);
                const auto type = tile->getType();
                if ((type == Terrain_Rock || type == Terrain_Slab) && !tile->hasAStructure() && !tile->hasCityZone())
                    tile->setType(Terrain_Mountain);
            }
    }

    bool builtOut() {
        auto pass = world.observePlan();
        const bool builtOut = world.bot->cityBuiltOutForPlanes(pass);
        for (const Uint32 zone : {Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial}) {
            pass = world.observePlan();
            const bool admitted = world.bot->cityAdmitsStructure(pass, zone);
            const Coord site = world.bot->findPlaceLocation(zone);
            const auto* tile = site.isValid() ? currentGameMap->getTile(site) : nullptr;
            SDL_Log("PLANE_SPAM_PROBE_ZONE_SITE: zone=%u admitted=%d site=%d,%d terrain=%d structure=%d built_out=%d",
                    zone, admitted ? 1 : 0, site.x, site.y, tile ? int(tile->getType()) : -1,
                    tile && tile->hasAStructure() ? 1 : 0, builtOut ? 1 : 0);
        }
        return builtOut;
    }

    Arm pass2() {
        Arm arm;
        const Uint64 before = world.bot->planeSpamBuys_;
        world.build();
        arm.planes = planes();
        arm.credits = world.owner->getCredits();
        arm.spamBought = world.bot->planeSpamBuys_ - before;
        arm.allowance = world.bot->planeSpamWindow_.allowance(world.bot->planeSpamIncome());
        arm.reserve = world.bot->cityPlaneReserve_;
        for (const AmbientAirplane* plane : AmbientAirplane::all())
            arm.bought += plane->getOwner() == world.owner && plane->isBought();
        world.build();
        arm.afterSecond = planes();
        arm.spamSecond = world.bot->planeSpamBuys_ - before;
        return arm;
    }
};

constexpr Uint32 kLate = MILLI2CYCLES(20 * 60 * 1000);

/// Twenty minutes in, city built out (sites blocked), the army capped: the PlaneSpam rule as landed,
/// with `income` the last window's.
Arm play(const char* name, bool planeSpam, int credits, int64_t income) {
    Fixture fixture(planeSpam);
    fixture.at(kLate);
    fixture.blockZoneSites();
    require(fixture.builtOut(), "Blocking every free rock tile left a legal zone site");
    fixture.cap();
    fixture.world.cash(credits);
    fixture.earned(income, true);
    const Arm arm = fixture.pass2();
    SDL_Log("PLANE_SPAM_PROBE_ARM: arm=%s spam=%d credits=%d income=%lld planes=%d bought=%d after_second_pass=%d "
            "spam_bought=%llu spam_both=%llu credits_after=%d allowance=%lld", name, planeSpam ? 1 : 0, credits,
            static_cast<long long>(income), arm.planes, arm.bought, arm.afterSecond,
            static_cast<unsigned long long>(arm.spamBought), static_cast<unsigned long long>(arm.spamSecond),
            arm.credits, static_cast<long long>(arm.allowance));
    return arm;
}

// The gate: an idle uncapped army takes the money; capped, or every producer busy, it cannot.
void gate() {
    Fixture fixture(true);
    auto& world = fixture.world;
    bool capped = true, stalled = true;
    auto pass = world.observePlan();
    world.bot->planeSpamArmyHeld(pass, capped, stalled);
    require(!capped && !stalled, "An idle army below its limit counts as capped or stalled");
    fixture.cap();
    pass = world.observePlan();
    require(world.bot->planeSpamArmyHeld(pass, capped, stalled) && capped,
            "An army at its value limit does not count as capped");
    SDL_Log("PLANE_SPAM_PROBE_GATE: idle_held=0 capped_held=1");
}

// A fresh start with plenty of cash, everything else allowing PlaneSpam: no plane at all in the first
// ten minutes, then at ten minutes the same house spams (or, PlaneSpam off, heaps of money buy their
// one plane a pass). 25,000 is excess (beyond twice the 3,000 cash floor) but not heaps of money
// (CityAircraft::richBuys); 100,000 is heaps. Main, 2026-11-29: "gate the 'heaps of money' rule ...
// so starting cash never goes to planes ... The test: a 100k-cash new game buys 0 planes in its first
// 10 minutes" (until protocol 224 heaps of money bought one plane a pass from the start).
void opening(int credits, bool planeSpam) {
    const bool rich = CA::richBuys(credits - QuantBot::kCityAirplaneCashFloor);
    Fixture fixture(planeSpam);
    auto& world = fixture.world;
    fixture.blockZoneSites();
    require(fixture.builtOut(), "Blocking every free rock tile left a legal zone site");
    fixture.cap();
    world.cash(credits);
    int passes = 0;
    for (const Uint32 cycle : {Uint32(MILLI2CYCLES(30 * 1000)), Uint32(MILLI2CYCLES(2 * 60 * 1000)),
                               Uint32(MILLI2CYCLES(5 * 60 * 1000)), Uint32(MILLI2CYCLES(9 * 60 * 1000)),
                               CA::kPlaneOpeningCycles - 1}) {
        fixture.at(cycle);
        // Income enough for every plane: only the clock holds it back.
        fixture.earned(100000, false);
        require(world.bot->planeSpamWindow_.allows(world.bot->planeSpamIncome()),
                "PlaneSpam opening fixture has no plane budget");
        world.build();
        ++passes;
        require(world.bot->planeSpamBuys_ == 0 && fixture.planes() == 0,
                "A fresh start bought a plane in its first ten minutes");
    }
    fixture.at(CA::kPlaneOpeningCycles);
    world.build();
    const int planes = fixture.planes();
    if (planeSpam) {
        // Only PlaneSpam buys more than one plane a pass.
        require(world.bot->planeSpamBuys_ >= 1 && planes > 1,
                "At ten minutes the same house with excess money did not spam planes");
    } else {
        require(rich && world.bot->planeSpamBuys_ == 0 && planes == 1,
                "At ten minutes heaps of money did not buy their one plane a pass");
    }
    SDL_Log("PLANE_SPAM_PROBE_OPENING: credits=%d spam=%d passes=%d planes_before_10min=0 planes_at_10min=%d "
            "spam_at_10min=%llu", credits, planeSpam ? 1 : 0, passes, planes,
            static_cast<unsigned long long>(world.bot->planeSpamBuys_));
}

// Twenty minutes in, capped, the city still able to zone. 14,000 is excess (beyond twice the reserve plus
// a plane) but not abundant (under five times the reserve) nor heaps of money: no plane, neither by
// PlaneSpam nor by heaps of money. 100,000 is abundant: with no budget at all and the city able to zone,
// PlaneSpam fills the ten in one pass (Main, 2026-11-29: "an AI with credits >= 5x its reserve after
// the 10-minute mark must not wait more than about 1 minute for planes (the built-out or 30% cap must
// not hold it)"; until protocol 239 open zone sites held it).
Arm zoneSites(int credits, int64_t income, bool expectAbundant) {
    Fixture fixture(true);
    auto& world = fixture.world;
    fixture.at(kLate);
    fixture.cap();
    world.cash(credits);
    fixture.earned(income, true);
    require(!fixture.builtOut(), "The PlaneSpam fixture city has no legal zone site to grow into");
    const Arm arm = fixture.pass2();
    const bool abundant = CA::planeMoneyAbundant(credits, arm.reserve);
    require(abundant == expectAbundant, "The zone-site fixture's reserve moved its money across five reserves");
    if (abundant) {
        require(arm.planes == CA::kMaxPlanesPerHouse && arm.spamBought >= Uint64(CA::kMaxPlanesPerHouse - 1),
                "Abundant money with open zone sites and no budget did not spam planes");
    } else {
        require(CA::planeSpamBuys(credits, arm.reserve) && !CA::richBuys(credits - arm.reserve),
                "The zone-site fixture's money is not plain excess");
        require(arm.spamSecond == 0, "PlaneSpam bought planes while the city could still zone");
        require(arm.afterSecond == 0, "Heaps of money bought a plane while the city could still zone");
    }
    SDL_Log("PLANE_SPAM_PROBE_SITES: built_out=0 credits=%d reserve=%d abundant=%d income=%lld spam_bought=%llu "
            "planes=%d", credits, arm.reserve, abundant ? 1 : 0, static_cast<long long>(income),
            static_cast<unsigned long long>(arm.spamSecond), arm.afterSecond);
    return arm;
}

// The window survives a reload; a save from before it (9917) starts with nothing counted.
void saveRoundTrip() {
    Fixture fixture(true);
    auto& world = fixture.world;
    auto& game = *world.game;
    fixture.at(kLate);
    world.bot->planeSpamWindow_ = {kLate - 100, 123456, 54321, 4500};
    const auto previous = game.loadedSavegameVersion;
    game.loadedSavegameVersion = SAVEGAMEVERSION;
    OMemoryStream full;
    full.open();
    world.bot->save(full);
    OMemoryStream tail;
    tail.open();
    world.bot->saveTailsAfter(tail, SAVEGAMEVERSION_PLANE_SPAM_WINDOW - 1);
    // Later save versions append their own tails after this block.
    OMemoryStream newer;
    newer.open();
    world.bot->saveTailsAfter(newer, SAVEGAMEVERSION_PLANE_SPAM_WINDOW);
    bool restoredSame = false, legacyEmpty = false;
    {
        IMemoryStream input(full.getData(), full.getDataLength());
        QuantBot restored(input, world.owner);
        restoredSame = input.getRemainingLength() == 0 && restored.planeSpamWindow_ == world.bot->planeSpamWindow_;
    }
    game.loadedSavegameVersion = SAVEGAMEVERSION_PLANE_SPAM_WINDOW - 1;
    {
        IMemoryStream legacyInput(full.getData(), full.getDataLength() - tail.getDataLength());
        QuantBot legacy(legacyInput, world.owner);
        legacyEmpty = legacyInput.getRemainingLength() == 0 && legacy.planeSpamWindow_ == CA::PlaneSpamWindow{};
    }
    game.loadedSavegameVersion = previous;
    require(tail.getDataLength() - newer.getDataLength() == 4 + 3 * 8, "The PlaneSpam window tail is not its 28 bytes");
    require(restoredSame, "A reload changed the PlaneSpam window");
    require(legacyEmpty, "A 9917 QuantBot stream read or invented a PlaneSpam window");
    SDL_Log("PLANE_SPAM_PROBE_SAVE: version=%d legacy_version=%d tail_bytes=%d restored=1 legacy_empty=1",
            int(SAVEGAMEVERSION), int(SAVEGAMEVERSION_PLANE_SPAM_WINDOW - 1), int(tail.getDataLength() - newer.getDataLength()));
}
} // namespace PlaneSpamProbe

void runPlaneSpamProbe() {
    using namespace PlaneSpamProbe;
    gate();
    opening(25000, true);
    opening(100000, true);
    opening(100000, false);
    zoneSites(14000, 1000000, false);
    zoneSites(100000, 0, true);
    saveRoundTrip();
    // A budget for every plane: 30% of 200,000 is 60,000.
    const Arm off = play("off", false, 100000, 200000);
    const Arm on = play("on", true, 100000, 200000);
    const Arm poor = play("poor", true, 7000, 200000);
    // 30% of 10,000 is 3,000: two planes, from 14,000 (excess, under five reserves).
    const Arm capped = play("budget", true, 14000, 10000);
    // 100,000 is abundant: 30% of 20,000 (four planes) does not hold it (Main, 2026-11-29: "the built-out
    // or 30% cap must not hold it"; until protocol 239 this arm bought exactly four).
    const Arm abundant = play("abundant-budget", true, 100000, 20000);
    // Off: the record or heaps of money buy one plane per Airport and pass, never PlaneSpam.
    require(off.spamSecond == 0 && off.planes <= 1, "With PlaneSpam off the AI bought more than one plane a pass");
    // On, with excess money and a capped army: the in-flight cap in one pass, each paid plane in the air.
    require(on.planes == CA::kMaxPlanesPerHouse && on.bought == on.planes
                && on.spamBought >= Uint64(CA::kMaxPlanesPerHouse - 1),
            "With PlaneSpam on and excess money the AI did not buy planes up to the ten in the air");
    require(on.afterSecond == CA::kMaxPlanesPerHouse, "PlaneSpam bought past the ten planes in the air");
    // On, with 7,000 (under twice the 3,000 cash floor plus a plane): no excess, no spam.
    require(poor.spamSecond == 0 && poor.planes == 0, "PlaneSpam bought planes without excess money");
    // On, 14,000 with a 3,000 budget: exactly two planes by PlaneSpam, in this pass and the next together.
    require(!CA::planeMoneyAbundant(14000, capped.reserve) && CA::planeSpamBuys(14000 - 2 * 1500, capped.reserve),
            "The budget arm's money is abundant, or too little for more than two planes");
    require(capped.allowance == 3000, "The PlaneSpam budget is not 30% of the window's income");
    require(capped.spamBought == 2 && capped.spamSecond == 2,
            "PlaneSpam spent more or less than 30% of the window's income on planes");
    require(CA::planeMoneyAbundant(100000, abundant.reserve) && abundant.allowance == 6000
                && abundant.planes == CA::kMaxPlanesPerHouse && abundant.spamBought >= Uint64(CA::kMaxPlanesPerHouse - 1),
            "Abundant money was held by the 30% budget");
    SDL_Log("PLANE_SPAM_PROBE_CASE: off_planes=%d on_planes=%d on_spam=%llu poor_planes=%d budget_spam=%llu "
            "budget_planes=%d passed=1", off.planes, on.planes, static_cast<unsigned long long>(on.spamBought),
            poor.planes, static_cast<unsigned long long>(capped.spamSecond), capped.afterSecond);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=plane-spam outcome=passed");
}
