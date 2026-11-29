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
// Full QuantBot::build() decides; the planes are the real Airport's.

#include <structures/Airport.h>
#include <units/AmbientAirplane.h>

namespace PlaneSpamProbe {
using TechProductionProbe::require;

struct Arm {
    int planes = 0;           ///< own city airplanes in the air after the first pass
    int bought = 0;           ///< of them bought (paid and launched in that pass)
    int afterSecond = 0;      ///< after a second pass
    Uint64 spamBought = 0;    ///< planes PlaneSpam bought
    int credits = 0;          ///< house credits after the first pass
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
};

Arm play(bool planeSpam, int credits) {
    Fixture fixture(planeSpam);
    auto& world = fixture.world;
    fixture.cap();
    world.cash(credits);
    Arm arm;
    world.build();
    arm.planes = fixture.planes();
    arm.credits = world.owner->getCredits();
    arm.spamBought = world.bot->planeSpamBuys_;
    for (const AmbientAirplane* plane : AmbientAirplane::all())
        arm.bought += plane->getOwner() == world.owner && plane->isBought();
    world.build();
    arm.afterSecond = fixture.planes();
    SDL_Log("PLANE_SPAM_PROBE_ARM: spam=%d credits=%d planes=%d bought=%d after_second_pass=%d spam_bought=%llu "
            "credits_after=%d", planeSpam ? 1 : 0, credits, arm.planes, arm.bought, arm.afterSecond,
            static_cast<unsigned long long>(arm.spamBought), arm.credits);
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
} // namespace PlaneSpamProbe

void runPlaneSpamProbe() {
    using namespace PlaneSpamProbe;
    namespace CA = DuneCity::CityAircraft;
    gate();
    const Arm off = play(false, 100000);
    const Arm on = play(true, 100000);
    const Arm poor = play(true, 7000);
    // Off: the record or heaps of money buy one plane per Airport and pass, never PlaneSpam.
    require(off.spamBought == 0 && off.planes <= 1, "With PlaneSpam off the AI bought more than one plane a pass");
    // On, with excess money and a capped army: the in-flight cap in one pass, each paid plane in the air.
    require(on.planes == CA::kMaxPlanesPerHouse && on.bought == on.planes
                && on.spamBought >= Uint64(CA::kMaxPlanesPerHouse - 1),
            "With PlaneSpam on and excess money the AI did not buy planes up to the ten in the air");
    require(on.afterSecond == CA::kMaxPlanesPerHouse, "PlaneSpam bought past the ten planes in the air");
    // On, with 7,000 (under twice the 3,000 cash floor plus a plane): no excess, no spam.
    require(poor.spamBought == 0 && poor.planes == 0, "PlaneSpam bought planes without excess money");
    SDL_Log("PLANE_SPAM_PROBE_CASE: off_planes=%d on_planes=%d on_spam=%llu poor_planes=%d passed=1",
            off.planes, on.planes, static_cast<unsigned long long>(on.spamBought), poor.planes);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=plane-spam outcome=passed");
}
