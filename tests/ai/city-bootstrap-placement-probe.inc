// Stefan's unconditional rule: "building placement algorithm look at current logs and save 'place by sand' - refineries don't need road between them and the sand - save space place BY THE FUCKING SAND".
// Keep the existing paid four-lot tax opening without weakening coastal placement,
// real blueprints, concrete, road/ground access, fire or rocket-turret exclusion.
namespace CityBootstrapPlacementProbe {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void run(Game& game) {
    while (!game.finished && game.getGameCycleCount() < 6850) game.updateGameState();
    auto* house = game.getHouse(0);
    auto* q = const_cast<QuantBot*>(RefinerySandSave::bot(house));
    require(q, "Bootstrap placement needs the real house-0 QuantBot");
    const Uint32 item = Structure_ZoneResidential;
    const Coord size = getStructureSize(item);
    const auto purpose = QuantBot::PlacementPurpose::CityBootstrap;
    const Uint32 key = QuantBot::placementCacheKey(item, purpose);
    auto report = [&](const char* name, Coord location, QuantBot* tested = nullptr) {
        if (!tested) tested = q;
        AITelemetry::Record record;
        record.set("case", name)
            .set("x", location.x).set("y", location.y)
            .set("direct_site_threat", location.isValid() ? tested->siteDangerAt(location, size, item) : 0)
            .set("quality", tested->placementScoreDetails[key]);
        SDL_Log("BOOTSTRAP_PLACEMENT_CASE: %s", record.json().c_str());
    };
    q->clearPlacementCache();
    require(q->findPlaceLocation(item).isInvalid(), "Ordinary placement must retain the virtual production plot");
    const Coord seed = q->findPlaceLocation(item, purpose);
    require(seed.isValid(), "Required fourth tax lot has no virtual-plot fallback");
    require(q->siteDangerAt(seed, size, item) == 0 && !q->rocketTurretRangeBans(seed, size, item)
        && q->preservesGroundAccess(item, seed) && q->placeableAmongOwnUnits(seed.x, seed.y, size.x, size.y, item),
        "Bootstrap fallback bypassed a physical or safety gate");
    report("bootstrap_only", seed);
    require(q->findPlaceLocation(item).isInvalid(), "Bootstrap cache leaked into purpose-OFF placement");
    require(q->placementCache.at(QuantBot::placementCacheKey(item)).isInvalid()
        && q->placementCache.at(key) == seed, "Placement cache did not bind its purpose");
    require(q->cityProductionPlots.size() == 1, "The retained-map fixture no longer has one virtual production plot");
    const auto virtualPlot = q->cityProductionPlots.front();

    // The other real towns have room outside their virtual production plots.
    // Require an actual safe fallback as well as an ordinary alternative;
    // the runner checks the collected candidate counts, not just the winner.
    for (int id = 1; id < 4; ++id) {
        auto* otherHouse = game.getHouse(id);
        auto* other = otherHouse ? const_cast<QuantBot*>(RefinerySandSave::bot(otherHouse)) : nullptr;
        if (!other) continue;
        other->clearPlacementCache();
        const Coord ordinary = other->findPlaceLocation(item);
        if (ordinary.isInvalid()) continue;
        const Coord preferred = other->findPlaceLocation(item, purpose);
        require(preferred == ordinary, "Bootstrap stole virtual production space despite an ordinary safe site");
        report("ordinary_preferred", preferred, other);
    }

    ConstructionYard* yard = nullptr;
    for (auto* structure : structureList)
        if (structure->getOwner() == house && structure->getItemID() == Structure_ConstructionYard)
            yard = static_cast<ConstructionYard*>(structure);
    require(yard && !yard->isUpgrading() && yard->getProductionQueueSize() == 0,
        "Paid-blueprint fixture needs the real idle starting yard");
    const Uint32 yardID = yard->getObjectID();
    require(!q->reservedStructures.count(yardID), "Paid-blueprint fixture would overwrite a real reservation");
    const int before = house->getCredits();
    yard->doProduceItem(item);
    require(yard->getProductionQueueSize() == 1, "Real construction-yard admission rejected the funded lot");
    const Uint32 paidUntil = game.getGameCycleCount() + 20;
    while (!game.finished && game.getGameCycleCount() < paidUntil) game.updateGameState();
    require(house->getCredits() < before && yard->getProductionQueueSize() == 1,
        "Admitted blueprint did not actually pay construction costs");
    q->reservedStructures[yardID] = {item, seed};
    const Uint32 oldBuilder = q->planningBuilder;
    q->planningBuilder = NONE_ID; // A house-wide query must honour this yard's real paid order.
    q->clearPlacementCache();
    require(q->siteDangerAt(seed, size, item) == 0 && q->overlapsReservedStructure(seed.x, seed.y, size.x, size.y),
        "Paid-blueprint negative did not isolate an actual reserved footprint");
    const Coord blocked = q->findPlaceLocation(item, purpose);
    require(blocked.isInvalid(), "Bootstrap overlapped a real admitted, paid construction order");
    report("paid_blueprint_blocked", blocked);
    SDL_Log("BOOTSTRAP_PAID_BLUEPRINT: queue=%d paid=%d", yard->getProductionQueueSize(), before-house->getCredits());
    yard->doCancelItem(item);
    require(yard->getProductionQueueSize() == 0, "Paid fixture did not cancel through the normal yard API");
    q->reservedStructures.erase(yardID);
    q->planningBuilder = oldBuilder;
    q->clearPlacementCache();

    // Separate, explicitly labelled adversarial fixtures after the untouched-map
    // checks. Real hostile weapons exercise the same production safety gates.
    auto* enemy = game.getHouse(1);
    auto* attacker = enemy->createUnit(Unit_SiegeTank, true);
    require(attacker, "Could not create the hostile fire fixture");
    attacker->deploy(Coord(63, 24));
    attacker->setVisible(house->getTeamID(), true);
    const Uint32 fireUntil = game.getGameCycleCount() + 100;
    while (!game.finished && game.getGameCycleCount() < fireUntil) game.updateGameState();
    // Keep the observed virtual marker while the real AI refreshes its plans.
    q->cityProductionPlots.assign(1, virtualPlot);
    q->clearPlacementCache();
    require(q->siteDangerAt(seed, size, item) > 0, "Hostile weapon does not cover the fallback, so this tests nothing");
    const Coord underFire = q->findPlaceLocation(item, purpose);
    report("under_fire_blocked", underFire);
    // The new space must be refused; inherited ordinary light-fire eligibility
    // must remain exactly the same rather than becoming a blanket no-site rule.
    require(underFire == q->findPlaceLocation(item) && underFire != seed,
        "Unsafe virtual fallback changed ordinary eligibility or admitted the forbidden site");
    attacker->destroy();
    auto* turret = enemy->placeStructure(NONE_ID, Structure_RocketTurret, 56, 24, true, true);
    require(turret, "Could not place the rocket-range fixture on existing rock");
    turret->setVisible(house->getTeamID(), true);
    if (std::find(structureList.begin(), structureList.end(), turret) == structureList.end()) structureList.push_back(turret);
    const Uint32 rocketUntil = game.getGameCycleCount() + 100;
    while (!game.finished && game.getGameCycleCount() < rocketUntil) game.updateGameState();
    q->cityProductionPlots.assign(1, virtualPlot);
    q->clearPlacementCache();
    require(q->rocketTurretRangeBans(seed, size, item), "Rocket turret does not cover the fallback, so this tests nothing");
    const Coord inRocketRange = q->findPlaceLocation(item, purpose);
    report("rocket_range_blocked", inRocketRange);
    require(inRocketRange.isInvalid(), "Tax bootstrap bypassed Stefan's enemy Rocket Turret rule");
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=4 seed=%u attack_percent=25 partner=brutal enemy=brutal cycle=%u outcome=city_bootstrap_placement",
        game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
} // namespace CityBootstrapPlacementProbe
