// Private balance executable: garrisoned occupants and the AI military value limit.
// Stefan, after playing: "most of the ai military value limit is soaked up by garrisoned troopers".
// His rule: units inside a zone garrison do not count toward the AI's military value limit; they
// still count for everything else, and a unit that leaves its garrison counts again at once.
// Two identical worlds hold the same Troopers worth more than the limit, garrisoned in one and
// evacuated back onto the map in the other; full QuantBot::build() decides production in both.

namespace GarrisonMilitaryCapProbe {
using TechProductionProbe::require;

constexpr int kTroopers = 15;
constexpr int kBuildPasses = 3;

struct Result {
    int armyValue = 0;
    int houseMilitaryValue = 0;
    int garrisonedValue = 0;
    int occupants = 0;
    int militaryOrders = 0;
    int nonMilitaryOrders = 0;
};

int militaryOrders(const TechProductionProbe::World& world, bool military) {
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

Result run(bool garrisoned) {
    TechProductionProbe::World world("dunecity", "qBotHard", false,
        TechProductionProbe::Stage::Complete, TechProductionProbe::Army::Empty);
    require(world.game->isCitySimEnabled(), "Garrison cap fixture needs a real city game");
    world.game->gameInitSettings.gameOptions.garrisoningAndCapturing = true;
    require(ZoneStructure::garrisonsEnabled(), "Garrison cap fixture could not enable the Garrisoning rule");
    require(militaryOrders(world, true) == 0, "Garrison cap fixture started with queued military");

    std::vector<ZoneStructure*> zones;
    for (auto* structure : structureList)
        if (auto* zone = dynamic_cast<ZoneStructure*>(structure); zone && zone->getOwner() == world.owner
                && zone->getItemID() == Structure_ZoneResidential)
            zones.push_back(zone);
    // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0". The district's
    // residential lots are density 1, one place each; the Troopers' lots become density 3, five each.
    constexpr int kPlaces = 5;
    constexpr int needed = (kTroopers + kPlaces - 1) / kPlaces;
    require(int(zones.size()) >= needed, "Garrison cap fixture lacks residential zones for its Troopers");
    for (int z = 0; z < needed; ++z) {
        zones[z]->setStartingLevel(3);
        require(zones[z]->getGarrisonCapacity() == kPlaces, "A density-3 fixture lot does not hold five");
    }
    for (int i = 0; i < kTroopers; ++i) {
        auto* trooper = world.spawn(world.owner, Unit_Trooper, Coord(4 + i, 40));
        require(zones[i / kPlaces]->enterGarrison(trooper),
            "A fixture Trooper could not enter its own residential zone");
    }
    // The other world's Troopers leave again: the same men, counted again as soon as they are out.
    if (!garrisoned)
        for (int z = 0; z < needed; ++z)
            require(zones[z]->evacuateGarrison() == kPlaces
                    && !zones[z]->isGarrisoned(), "Fixture Troopers did not leave their garrison");

    const int trooperValue = kTroopers * world.price(Unit_Trooper);
    // The Troopers alone exceed the limit; the limit still leaves room for field units.
    world.bot->militaryValueLimit = trooperValue - 1;
    require(world.bot->militaryValueLimit > world.price(Unit_Tank) + world.price(Unit_Quad),
        "Garrison cap fixture limit leaves no room for a field unit");
    world.bot->initialMilitaryValue = 0;
    for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item)
        world.bot->initialItemCount[item] = world.owner->getNumItems(item);
    world.owner->updateBuildLists();

    Result result;
    result.armyValue = world.bot->militaryUnitValue();
    result.houseMilitaryValue = world.owner->getMilitaryValue();
    result.garrisonedValue = world.bot->garrisonedMilitaryValue();
    for (const auto* zone : zones) result.occupants += zone->getGarrisonSize();
    require(world.owner->getNumItems(Unit_Trooper) == kTroopers,
        "Garrisoned Troopers left the house's unit counts");
    require(result.armyValue == trooperValue, "Garrisoned Troopers stopped counting in the army value");
    require(result.garrisonedValue == (garrisoned ? trooperValue : 0),
        "Garrisoned value does not match the Troopers inside");
    // Only the limit leaves occupants out: the planner's army (the base of the infantry share and
    // the composition) still holds every Trooper, and the occupants become budget headroom.
    const auto plan = world.observePlan();
    require(plan.militaryValue == trooperValue && plan.infantryValue == trooperValue,
        "The build plan's army or infantry value left out garrisoned Troopers");
    require(plan.garrisonedValue == result.garrisonedValue
            && plan.militaryBudget == world.bot->militaryValueLimit + result.garrisonedValue
            && plan.lightBudget == plan.militaryBudget,
        "Garrisoned Troopers did not become exactly their value of limit headroom");
    for (int pass = 0; pass < kBuildPasses; ++pass) world.build(); // Full planning and ordinary orders.
    result.militaryOrders = militaryOrders(world, true);
    result.nonMilitaryOrders = militaryOrders(world, false);
    require(world.owner->getNumItems(Unit_Trooper) == kTroopers && world.bot->militaryUnitValue() == trooperValue,
        "Build passes changed the fixture army");
    SDL_Log("GARRISON_MILITARY_CAP_ARM: garrisoned=%d troopers=%d occupants=%d army_value=%d house_military_value=%d"
        " garrisoned_value=%d limit=%d military_orders=%d other_orders=%d",
        garrisoned ? 1 : 0, kTroopers, result.occupants, result.armyValue, result.houseMilitaryValue,
        result.garrisonedValue, world.bot->militaryValueLimit, result.militaryOrders, result.nonMilitaryOrders);
    SDL_Log("GARRISON_MILITARY_CAP_PLAN: garrisoned=%d plan_military_value=%d plan_infantry_value=%d budget=%d light_budget=%d",
        garrisoned ? 1 : 0, plan.militaryValue, plan.infantryValue, plan.militaryBudget, plan.lightBudget);
    return result;
}
} // namespace GarrisonMilitaryCapProbe

void runGarrisonMilitaryCapProbe() {
    using namespace GarrisonMilitaryCapProbe;
    const Result inside = run(true);
    const Result outside = run(false);
    require(inside.occupants == kTroopers && outside.occupants == 0, "Fixture arms did not hold/release the Troopers");
    require(inside.armyValue == outside.armyValue && inside.houseMilitaryValue == outside.houseMilitaryValue,
        "Garrisoning changed the house's military value accounting");
    require(inside.militaryOrders > 0,
        "AI with garrisoned Troopers over the limit produced no field units");
    require(outside.militaryOrders == 0,
        "The same Troopers outside the garrison no longer block production at the limit");
    SDL_Log("GARRISON_MILITARY_CAP_CASE: inside_orders=%d outside_orders=%d army_value=%d passed=1",
        inside.militaryOrders, outside.militaryOrders, inside.armyValue);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=garrison-military-cap outcome=passed");
}
