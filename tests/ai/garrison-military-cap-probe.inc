// Private balance executable: garrisoned occupants, the AI military value limit and InfantryCap.
// Stefan, 2026-11-29: "make garrisons count to mvalue limit but cap troopers at 25% of army".
//  - Garrisoned occupants count toward the AI's military value limit (as before protocol 171): the
//    same Troopers worth more than the limit block production whether they are inside or outside.
//  - InfantryCap (QuantBot switch, default off): all of the house's infantry, garrisoned and queued
//    included, stays at most 25% of its whole army military value. Every controller's order goes
//    through QuantBot::doProduceItem; over the cap the house stops buying infantry, keeps every man
//    it has, and still builds other units.
// Full QuantBot::build() decides production; the orders are the real builder queues.

namespace GarrisonMilitaryCapProbe {
using TechProductionProbe::require;

constexpr int kTroopers = 15;
constexpr int kBuildPasses = 3;
// Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
constexpr int kPlaces = 3; // Fifteen Troopers occupy five legal density-3 lots.

struct Result {
    int armyValue = 0;
    int houseMilitaryValue = 0;
    int occupants = 0;
    int militaryOrders = 0;
    int nonMilitaryOrders = 0;
};

int orders(const TechProductionProbe::World& world, bool military) {
    int count = 0;
    for (const auto* structure : structureList) {
        const auto* builder = dynamic_cast<const BuilderBase*>(structure);
        if (!builder || structure->getOwner() != world.owner) continue;
        for (const auto& order : builder->getBuildList())
            if (isUnit(order.itemID) && QuantBotBuildPolicy::militaryItem(order.itemID) == military)
                count += order.num;
    }
    return count;
}

int infantryOrders(const TechProductionProbe::World& world) {
    int count = 0;
    for (const auto* structure : structureList) {
        const auto* builder = dynamic_cast<const BuilderBase*>(structure);
        if (!builder || structure->getOwner() != world.owner) continue;
        for (const auto& order : builder->getBuildList())
            if (QuantBot::infantryCapItem(order.itemID)) count += order.num;
    }
    return count;
}

struct Fixture {
    TechProductionProbe::World world;
    std::vector<ZoneStructure*> zones;
    int needed = 0;

    explicit Fixture(bool infantryCap)
        : world("dunecity", "qBotHard", false, TechProductionProbe::Stage::Complete, TechProductionProbe::Army::Empty) {
        require(world.game->isCitySimEnabled(), "Garrison cap fixture needs a real city game");
        world.game->gameInitSettings.gameOptions.garrisoningAndCapturing = true;
        require(ZoneStructure::garrisonsEnabled(), "Garrison cap fixture could not enable the Garrisoning rule");
        require(orders(world, true) == 0, "Garrison cap fixture started with queued military");
        auto config = std::make_shared<QuantBotConfig>(world.bot->botConfig());
        config->force.infantryCap = infantryCap;
        world.bot->configOverride = config;
        for (auto* structure : structureList)
            if (auto* zone = dynamic_cast<ZoneStructure*>(structure); zone && zone->getOwner() == world.owner
                    && zone->getItemID() == Structure_ZoneResidential)
                zones.push_back(zone);
        // Stefan's density=capacity rule: use five lots of three, preserving all fifteen witnesses.
        needed = (kTroopers + kPlaces - 1) / kPlaces;
        require(int(zones.size()) >= needed, "Garrison cap fixture lacks residential zones for its Troopers");
        for (int z = 0; z < needed; ++z) {
            zones[z]->setStartingLevel(3);
            require(zones[z]->getGarrisonCapacity() == kPlaces, "A density-3 fixture lot does not hold three");
        }
        for (int i = 0; i < kTroopers; ++i) {
            auto* trooper = world.spawn(world.owner, Unit_Trooper, Coord(4 + i, 40));
            require(zones[i / kPlaces]->enterGarrison(trooper), "A fixture Trooper could not enter its own zone");
        }
    }

    void evacuate() {
        for (int z = 0; z < needed; ++z)
            require(zones[z]->evacuateGarrison() == kPlaces && !zones[z]->isGarrisoned(),
                "Fixture Troopers did not leave their garrison");
    }

    int occupants() const {
        int count = 0;
        for (const auto* zone : zones) count += zone->getGarrisonSize();
        return count;
    }

    void tanks(int count) {
        for (int i = 0; i < count; ++i) world.spawn(world.owner, Unit_Tank, Coord(4 + i % 24, 44 + i / 24));
    }

    void settle(int limit) {
        world.bot->militaryValueLimit = limit;
        world.bot->initialMilitaryValue = 0;
        for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item)
            world.bot->initialItemCount[item] = world.owner->getNumItems(item);
        world.owner->updateBuildLists();
    }

    double ratio() const {
        int64_t infantry = 0, army = 0;
        world.bot->infantryCapState(infantry, army);
        return army > 0 ? double(infantry) / double(army) : 0.0;
    }
};

// Garrisoned occupants count toward the military value limit again: the same Troopers block
// production at the limit inside a garrison and outside it.
Result limitArm(bool garrisoned) {
    Fixture fixture(false);
    auto& world = fixture.world;
    if (!garrisoned) fixture.evacuate();
    const int trooperValue = kTroopers * world.price(Unit_Trooper);
    fixture.settle(trooperValue - 1); // The Troopers alone exceed the limit.
    require(world.bot->militaryValueLimit > world.price(Unit_Tank) + world.price(Unit_Quad),
        "Garrison cap fixture limit leaves no room for a field unit");
    Result result;
    result.armyValue = world.bot->militaryUnitValue();
    result.houseMilitaryValue = world.owner->getMilitaryValue();
    result.occupants = fixture.occupants();
    require(world.owner->getNumItems(Unit_Trooper) == kTroopers, "Garrisoned Troopers left the house's unit counts");
    require(result.armyValue == trooperValue, "Garrisoned Troopers stopped counting in the army value");
    const auto plan = world.observePlan();
    require(plan.militaryValue == trooperValue && plan.infantryValue == trooperValue,
        "The build plan's army or infantry value left out garrisoned Troopers");
    require(plan.militaryBudget == world.bot->militaryValueLimit && plan.lightBudget == plan.militaryBudget,
        "Garrisoned Troopers still widen the military budget");
    for (int pass = 0; pass < kBuildPasses; ++pass) world.build();
    result.militaryOrders = orders(world, true);
    result.nonMilitaryOrders = orders(world, false);
    require(world.owner->getNumItems(Unit_Trooper) == kTroopers && world.bot->militaryUnitValue() == trooperValue,
        "Build passes changed the fixture army");
    SDL_Log("GARRISON_MILITARY_CAP_ARM: garrisoned=%d troopers=%d occupants=%d army_value=%d house_military_value=%d"
        " limit=%d budget=%d military_orders=%d other_orders=%d",
        garrisoned ? 1 : 0, kTroopers, result.occupants, result.armyValue, result.houseMilitaryValue,
        world.bot->militaryValueLimit, plan.militaryBudget, result.militaryOrders, result.nonMilitaryOrders);
    return result;
}

// InfantryCap at the authoritative order boundary, with the garrisoned Troopers in the numerator.
void capBoundary() {
    const int capPercent = QuantBot::kInfantryCapPercent;
    for (const bool on : {false, true}) {
        Fixture fixture(on);
        auto& world = fixture.world;
        fixture.tanks(4); // 15 Troopers garrisoned against 4 Tanks: far above a quarter of the army.
        fixture.settle(10000000);
        auto* wor = world.producer(Structure_WOR);
        require(wor != nullptr && wor->isAvailableToBuild(Unit_Trooper), "Cap fixture has no WOR offering Troopers");
        const double before = fixture.ratio();
        require(before * 100 > capPercent, "Cap fixture does not start above the cap");
        const int queued = wor->getProductionQueueSize();
        world.bot->doProduceItem(wor, Unit_Trooper);
        const bool placed = wor->getProductionQueueSize() > queued;
        require(placed == !on, on ? "InfantryCap let an over-cap Trooper order through"
                                  : "InfantryCap OFF refused an ordinary Trooper order");
        if (on) {
            require(world.bot->infantryCapBlocks_ > 0, "InfantryCap refusal was not counted");
            require(world.bot->infantryCapRoom() == 0, "Over-cap house still reports infantry room");
            // A unit leaving a garrison changes nothing: garrisoned men were already counted, and
            // nobody is removed. The house just keeps refusing infantry.
            const int64_t troopers = world.owner->getNumItems(Unit_Trooper);
            fixture.evacuate();
            require(fixture.ratio() == before && world.owner->getNumItems(Unit_Trooper) == troopers,
                "Leaving the garrison changed the cap measure or the men");
            world.bot->doProduceItem(wor, Unit_Trooper);
            require(wor->getProductionQueueSize() == queued, "InfantryCap admitted a Trooper after evacuation");
        }
        SDL_Log("GARRISON_INFANTRY_CAP_BOUNDARY: cap=%d infantry_ratio_bps=%d placed=%d blocked=%llu",
            on ? 1 : 0, int(before * 10000), placed ? 1 : 0, static_cast<unsigned long long>(world.bot->infantryCapBlocks_));
    }
}

// Under the cap, orders fill it exactly to 25% and no further.
void capFill() {
    Fixture fixture(true);
    auto& world = fixture.world;
    fixture.tanks(20);
    fixture.settle(10000000);
    require(fixture.ratio() * 100 < QuantBot::kInfantryCapPercent, "Fill fixture does not start below the cap");
    auto* wor = world.producer(Structure_WOR);
    const int price = world.price(Unit_Trooper);
    int admitted = 0;
    for (int i = 0; i < 1000; ++i) {
        const int queued = wor->getProductionQueueSize();
        world.bot->doProduceItem(wor, Unit_Trooper);
        if (wor->getProductionQueueSize() == queued) break;
        ++admitted;
    }
    int64_t infantry = 0, army = 0;
    world.bot->infantryCapState(infantry, army);
    require(admitted > 0, "InfantryCap refused infantry the cap admits");
    require(infantry * 100 <= army * QuantBot::kInfantryCapPercent, "Queued infantry crossed the cap");
    require((infantry + price) * 100 > (army + price) * QuantBot::kInfantryCapPercent,
        "InfantryCap stopped before the cap was full");
    SDL_Log("GARRISON_INFANTRY_CAP_FILL: admitted=%d infantry_value=%lld army_value=%lld",
        admitted, static_cast<long long>(infantry), static_cast<long long>(army));
}

// The full planner over the cap: no infantry orders from any build-pass path, other units still.
void capBuild() {
    Fixture fixture(true);
    auto& world = fixture.world;
    auto config = std::make_shared<QuantBotConfig>(world.bot->botConfig());
    config->force.infantryInMix = true;
    config->strategy.random = false;
    config->strategy.fixedMix = QuantBotStrategy::Mix::Infantry;
    world.bot->configOverride = config;
    world.bot->strategyPicked = false;
    world.bot->pickStrategy();
    fixture.tanks(4);
    fixture.settle(10000000);
    world.cash(100000);
    require(fixture.ratio() * 100 > QuantBot::kInfantryCapPercent, "Build fixture does not start above the cap");
    for (int pass = 0; pass < kBuildPasses; ++pass) world.build();
    const int infantry = infantryOrders(world);
    const int military = orders(world, true);
    require(infantry == 0, "The planner placed infantry orders above the cap");
    require(military > 0, "Over the infantry cap the AI built no other military units");
    SDL_Log("GARRISON_INFANTRY_CAP_BUILD: infantry_orders=%d other_military_orders=%d blocked=%llu",
        infantry, military, static_cast<unsigned long long>(world.bot->infantryCapBlocks_));
}
} // namespace GarrisonMilitaryCapProbe

void runGarrisonMilitaryCapProbe() {
    using namespace GarrisonMilitaryCapProbe;
    const Result inside = limitArm(true);
    const Result outside = limitArm(false);
    require(inside.occupants == kTroopers && outside.occupants == 0, "Fixture arms did not hold/release the Troopers");
    require(inside.armyValue == outside.armyValue && inside.houseMilitaryValue == outside.houseMilitaryValue,
        "Garrisoning changed the house's military value accounting");
    require(inside.militaryOrders == 0 && outside.militaryOrders == 0,
        "Troopers over the military value limit no longer block production (inside or outside a garrison)");
    SDL_Log("GARRISON_MILITARY_CAP_CASE: inside_orders=%d outside_orders=%d army_value=%d passed=1",
        inside.militaryOrders, outside.militaryOrders, inside.armyValue);
    capBoundary();
    capFill();
    capBuild();
    SDL_Log("GARRISON_INFANTRY_CAP_CASE: passed=1");
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=garrison-military-cap outcome=passed");
}
