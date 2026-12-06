#include <sand.h>
#include "plane-world.inc"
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

} // namespace PlaneSpamProbe
int runPlaneSpamProbe() {
    using namespace PlaneSpamProbe;
    const Arm on=play("excess-income",true,100000,200000);
    require(on.planes==CA::kMaxPlanesPerHouse && on.bought==on.planes,
            "AI did not pay for and launch its planes");
    require(on.afterSecond==CA::kMaxPlanesPerHouse,"AI bought past the in-flight plane cap");
    SDL_Log("SCENARIO_PASS: ai_planes planes=%d",on.planes);
    return MENU_QUIT_DEFAULT;
}
