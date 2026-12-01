// AiPlanBuilding plans count as standing services (Stefan, 2026-11-29: "it seems to plan but not think about
// what is already being planned to be built so it builds 5 police in same spot").
// Three yards and two compact districts on rock, Stefan's plan rules, dangerous crime in the districts:
//  - The first yard plans one police station in the occupied district. With that plan held, neither of
//    the other yards wants another one, and the second district needs none while it stands empty.
//  - Once the second district fills, its yard plans exactly one station there, and then no other yard
//    wants a third.
//  - A building planned by a yard and the same building ordered for that site (reservedStructures) give
//    identical answers for police coverage (selectCityServiceInvestment's whole search),
//    findCityTurretPlaceLocation, coreCoverageShortfall and plannedParkTerrain. The ordered station
//    changes the police search, and the ordered turret core cover and park terrain, against the same city
//    without it, so the comparison is not empty.
namespace PlanServicesProbe {

constexpr int kDistrict = 24;  // tiles; four 6-tile police blocks
// Four 2x2 residences around a 2-tile road cross, all four top-left tiles in the district's police block
// (2,2). A station on the cross covers all four from their own block, one beside the homes from the next
// (crime 250 -> 32 or 139, both under the dangerous band), so a second station relieves no dangerous
// crime. Only the homes' blocks carry crime: the yards are occupied properties too, and crime there would
// rightly want stations of its own.
const Coord kHomes[] = {Coord(12, 12), Coord(16, 12), Coord(12, 16), Coord(16, 16)};
constexpr int kCrimeFrom = 10, kCrimeTo = 20;  // district-relative tiles with dangerous crime

bool clear(Coord origin) {
    if (origin.x < 2 || origin.y < 2 || origin.x + kDistrict + 2 > currentGameMap->getSizeX()
        || origin.y + kDistrict + 2 > currentGameMap->getSizeY()) return false;
    for (int dy = 0; dy < kDistrict; ++dy)
        for (int dx = 0; dx < kDistrict; ++dx)
            if (currentGameMap->getTile(origin.x + dx, origin.y + dy)->hasAGroundObject()) return false;
    return true;
}

bool inside(Coord at, Coord origin) {
    return at.x >= origin.x && at.y >= origin.y && at.x < origin.x + kDistrict && at.y < origin.y + kDistrict;
}

/// The station's police source (its top-left tile) in or beside the homes' block: it leaves them all
/// below the dangerous band. A site further out would rightly want a second station.
bool coversHomes(Coord at, Coord origin) {
    constexpr int block = DuneCity::kPoliceMapBlockSize;
    return inside(at, origin) && std::abs((at.x - origin.x) / block - 2) + std::abs((at.y - origin.y) / block - 2) <= 1;
}

struct Snapshot {
    bool police = false, any = false;
    Uint32 policeItem = NONE_ID, anyItem = NONE_ID;
    Coord policeSite = Coord::Invalid(), anySite = Coord::Invalid();
    std::vector<int> service;  // the whole cached search: every mode and item, site and value
    Coord turret = Coord::Invalid();
    int defense = 0, amenity = 0, crime = 0, hotspot = 0;
    int shortfall = 0, uncovered = 0;
    std::vector<int> park;     // plannedParkTerrain().valueAt over the map

    bool operator==(const Snapshot& o) const {
        return police == o.police && any == o.any && policeItem == o.policeItem && anyItem == o.anyItem
            && policeSite == o.policeSite && anySite == o.anySite && service == o.service
            && turret == o.turret && defense == o.defense && amenity == o.amenity && crime == o.crime
            && hotspot == o.hotspot && shortfall == o.shortfall && uncovered == o.uncovered && park == o.park;
    }
};

} // namespace PlanServicesProbe

void runPlanServicesProbe(Game& game) {
    using namespace PlanServicesProbe;
    auto require = [](bool ok, const std::string& why) {
        if (!ok) { SDL_Log("PLAN_SERVICES_FAIL: %s", why.c_str()); throw std::runtime_error(why); }
    };
    require(game.isCitySimEnabled(), "Run the plan-services fixture with the Dune City mod");
    require(game.getGameInitSettings().getGameOptions().planBuildingSites, "The fixture plays Stefan's plan rules");
    auto* house = game.getHouse(HOUSE_HARKONNEN);
    QuantBot* bot = nullptr;
    for (const auto& p : house->getPlayerList()) if (auto* q = dynamic_cast<QuantBot*>(p.get())) bot = q;
    require(bot != nullptr, "Plan-services fixture needs a city QuantBot");
    game.gameType = GameType::CustomGame; bot->gameMode = QuantBot::GameMode::Custom; bot->role = AIRole::Both;
    auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
    config->force.aiPlanBuilding = true;
    config->force.aiPlanBuildingAhead = 1;
    bot->configOverride = config;
    require(bot->planBuildingActive(), "AiPlanBuilding is not active in the fixture");

    // Two empty districts on 6-tile police-block boundaries, far beyond each other's police reach
    // (three blocks) and the AI's 23-tile property search.
    const int mapW = currentGameMap->getSizeX(), mapH = currentGameMap->getSizeY();
    Coord districtA = Coord::Invalid(), districtB = Coord::Invalid();
    for (int y = mapH / 3 / 6 * 6; y + kDistrict < mapH && districtA.isInvalid(); y += 6)
        for (int x = 6; x + kDistrict < mapW && districtA.isInvalid(); x += 6)
            if (clear(Coord(x, y))) districtA = Coord(x, y);
    require(districtA.isValid(), "No empty space for the first district");
    for (int y = 6; y + kDistrict < mapH && districtB.isInvalid(); y += 6)
        for (int x = 6; x + kDistrict < mapW && districtB.isInvalid(); x += 6)
            if (std::max(std::abs(x - districtA.x), std::abs(y - districtA.y)) >= 2 * kDistrict + 12
                && clear(Coord(x, y))) districtB = Coord(x, y);
    require(districtB.isValid(), "No empty space for the second district");
    for (const Coord origin : {districtA, districtB})
        for (int y = origin.y; y < origin.y + kDistrict; ++y)
            for (int x = origin.x; x < origin.x + kDistrict; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Rock);

    auto placeYard = [&](Coord at) {
        auto* yard = dynamic_cast<ConstructionYard*>(house->placeStructure(NONE_ID, Structure_ConstructionYard,
            at.x, at.y, true, true));
        require(yard != nullptr, "Plan-services fixture yard failed");
        return yard;
    };
    ConstructionYard* yards[3] = {placeYard(districtA + Coord(2, 2)), placeYard(districtA + Coord(19, 2)),
                                  placeYard(districtB + Coord(2, 2))};
    std::vector<StructureBase*> properties(std::begin(yards), std::end(yards));
    auto populate = [&](Coord origin) {
        for (const Coord home : kHomes) {
            auto* zone = house->placeStructure(NONE_ID, Structure_ZoneResidential, origin.x + home.x, origin.y + home.y,
                true, true);
            require(zone != nullptr, "Plan-services fixture residence failed");
            static_cast<ZoneStructure*>(zone)->setResidentialPopulation(40);
            properties.push_back(zone);
        }
    };
    populate(districtA);
    const auto prerequisites = game.objectData.data[Structure_PoliceStation][HOUSE_HARKONNEN].prerequisiteStructuresSet
        | game.objectData.data[Structure_RocketTurret][HOUSE_HARKONNEN].prerequisiteStructuresSet;
    for (unsigned item = 0; item < prerequisites.size(); ++item) if (prerequisites.test(item) && !house->getNumItems(item)) {
        bool placed = false;
        const auto footprint = getStructureSize(item);
        for (int y = 2; y + footprint.y < mapH && !placed; ++y) for (int x = 2; x + footprint.x < mapW && !placed; ++x) {
            if (PlacementReservation::overlaps({x, y, footprint.x, footprint.y},
                    {districtA.x - 4, districtA.y - 4, kDistrict + 8, kDistrict + 8})
                || PlacementReservation::overlaps({x, y, footprint.x, footprint.y},
                    {districtB.x - 4, districtB.y - 4, kDistrict + 8, kDistrict + 8})) continue;
            bool free = true;
            for (int dy = 0; dy < footprint.y; ++dy) for (int dx = 0; dx < footprint.x; ++dx)
                free &= !currentGameMap->getTile(x + dx, y + dy)->hasAGroundObject();
            if (free) placed = house->placeStructure(NONE_ID, item, x, y, true, true) != nullptr;
        }
        require(placed, "Plan-services prerequisite could not be placed");
    }
    for (auto* yard : yards) {
        yard->setCityOccupancy(1); yard->curUpgradeLev = yard->getMaxUpgradeLevel(); yard->updateBuildList();
        require(yard->mayReserveItem(Structure_PoliceStation) && yard->mayReserveItem(Structure_RocketTurret),
            "A fixture yard cannot plan police stations and rocket turrets");
    }
    auto roads = [&](Coord origin) {
        for (int y = origin.y; y < origin.y + kDistrict; ++y) for (int x = origin.x; x < origin.x + kDistrict; ++x)
            if (!currentGameMap->getTile(x, y)->hasAStructure()) currentGameMap->getTile(x, y)->setRoad(true);
    };
    roads(districtA);
    house->producedPower = 10000;
    auto* sim = game.getCitySimulation();
    auto& state = sim->houseState_[HOUSE_HARKONNEN];
    state.policeFundingPercent = 100; state.avgLandValue = 100; state.resValve = 2000;
    for (int y = 0; y < mapH; ++y) for (int x = 0; x < mapW; ++x) {
        bool dangerous = false;
        for (const Coord origin : {districtA, districtB})
            dangerous |= x >= origin.x + kCrimeFrom && x < origin.x + kCrimeTo
                && y >= origin.y + kCrimeFrom && y < origin.y + kCrimeTo;
        const int crime = dangerous ? 250 : 0;
        sim->crimeRateMap_.set(x / sim->crimeRateMap_.getBlockSize(), y / sim->crimeRateMap_.getBlockSize(), crime);
        sim->crimeBeforePoliceMap_.set(x / sim->crimeBeforePoliceMap_.getBlockSize(),
            y / sim->crimeBeforePoliceMap_.getBlockSize(), crime);
    }
    auto saved = structureList;
    auto keepFixtureList = [&] { structureList.clear(); for (auto* p : properties) structureList.push_back(p); };
    keepFixtureList();
    bot->reservedStructures.clear();

    // A changed plan or order: every per-cycle cache the searches read starts again.
    auto fresh = [&] {
        bot->housePlansCycle = std::numeric_limits<Uint32>::max();
        bot->cityServiceSearch.reset(); bot->cityTurretSearch.reset(); bot->clearPlacementCache();
    };
    // The yard's own police choice, from a search that really ran (a deferred search also says no).
    auto policeChoice = [&](ConstructionYard* yard, Coord& site) {
        bot->planningBuilder = yard->getObjectID();
        fresh();
        Uint32 item = NONE_ID; site = Coord::Invalid();
        const bool chosen = bot->selectCityServiceInvestment(yard, 10000, true, item, site, false,
            Structure_PoliceStation);
        require(bot->cityServiceSearch.get(bot->reservedStructures.count(bot->planningBuilder)
            ? bot->planningBuilder : NONE_ID) != nullptr, "The police search did not run");
        require(!chosen || item == Structure_PoliceStation, "A police-only search returned another building");
        return chosen;
    };
    auto plan = [&](ConstructionYard* yard, Uint32 item, Coord site) {
        require(yard->doReservePlacement(item, site.x, site.y), "The yard could not plan the chosen site");
        fresh();
    };
    auto stations = [&] {
        int planned = 0;
        for (auto* yard : yards) for (const auto& entry : yard->getProductionQueue())
            planned += entry.reservationID != 0 && entry.itemID == Structure_PoliceStation;
        return planned;
    };

    try {
        // The occupied district gets one station, from the first yard that looks.
        Coord first = Coord::Invalid();
        require(policeChoice(yards[0], first) && inside(first, districtA),
            "The first yard did not choose a police station for the dangerous district");
        SDL_Log("PLAN_SERVICES: event=chosen district=A yard=%u x=%d y=%d rel_x=%d rel_y=%d", yards[0]->getObjectID(),
            first.x, first.y, first.x - districtA.x, first.y - districtA.y);
        require(coversHomes(first, districtA), "Fixture: the first station is too far from the homes to cover them");
        plan(yards[0], Structure_PoliceStation, first);
        SDL_Log("PLAN_SERVICES: event=planned district=A yard=%u x=%d y=%d", yards[0]->getObjectID(), first.x, first.y);
        // Its plan covers the district: neither other yard wants a second station, and the empty district
        // needs none. (Yards holding a plan are not asked again: they order nothing behind it.)
        for (auto* yard : {yards[1], yards[2]}) {
            Coord site = Coord::Invalid();
            const bool chosen = policeChoice(yard, site);
            SDL_Log("PLAN_SERVICES: event=after_first yard=%u chosen=%d x=%d y=%d", yard->getObjectID(), int(chosen),
                site.x, site.y);
            require(!chosen, "A yard planned another police station beside a planned one");
        }
        require(stations() == 1, "The fixture holds more than one planned station");

        // The second district fills: its yard plans exactly one station there.
        populate(districtB); roads(districtB); keepFixtureList();
        Coord second = Coord::Invalid();
        require(policeChoice(yards[2], second) && inside(second, districtB),
            "The filled district did not get a police station");
        SDL_Log("PLAN_SERVICES: event=chosen district=B yard=%u x=%d y=%d rel_x=%d rel_y=%d", yards[2]->getObjectID(),
            second.x, second.y, second.x - districtB.x, second.y - districtB.y);
        require(coversHomes(second, districtB), "Fixture: the second district's station is too far from its homes");
        plan(yards[2], Structure_PoliceStation, second);
        SDL_Log("PLAN_SERVICES: event=planned district=B yard=%u x=%d y=%d", yards[2]->getObjectID(), second.x, second.y);
        for (auto* yard : {yards[1]}) {
            Coord site = Coord::Invalid();
            const bool chosen = policeChoice(yard, site);
            SDL_Log("PLAN_SERVICES: event=after_second yard=%u chosen=%d x=%d y=%d", yard->getObjectID(), int(chosen),
                site.x, site.y);
            require(!chosen, "A yard planned a third police station for two covered districts");
        }
        require(stations() == 2, "The fixture does not hold exactly two planned stations");
        // The first district's plan goes; the second keeps its station planned throughout, so the police
        // search below answers for the first district alone.
        {
            std::vector<Uint32> ids;
            for (const auto& entry : yards[0]->getProductionQueue()) if (entry.reservationID) ids.push_back(entry.reservationID);
            for (const Uint32 id : ids) require(yards[0]->doCancelReservation(id), "Could not cancel a fixture plan");
        }
        fresh();
        require(stations() == 1, "The first district's plan survived cancellation");

        // Plan against order: the first yard's building on one site, seen from the second yard.
        auto snapshot = [&] {
            Snapshot s;
            bot->planningBuilder = yards[1]->getObjectID();
            fresh();
            s.police = bot->selectCityServiceInvestment(yards[1], 10000, true, s.policeItem, s.policeSite, false,
                Structure_PoliceStation);
            s.any = bot->selectCityServiceInvestment(yards[1], 10000, true, s.anyItem, s.anySite);
            const auto* results = bot->cityServiceSearch.get(NONE_ID);
            require(results != nullptr, "The service search did not run");
            for (const auto& mode : *results) for (const auto& candidate : mode) {
                const auto& v = candidate.value;
                s.service.insert(s.service.end(), {candidate.site.x, candidate.site.y, v.crime, v.tax, v.growthTax,
                    v.defense, v.buildCost, v.upkeep, v.powerCost, v.overlapPenalty, v.neighbourhoodTax,
                    v.crimeUtility, v.dangerousRelief, v.preOutbreakRelief});
            }
            s.turret = bot->findCityTurretPlaceLocation(Structure_RocketTurret, &s.defense, &s.amenity, &s.crime,
                &s.hotspot);
            QuantBot::BuildPass pass(0);
            pass.citySimEnabled = true; pass.itemCount[Structure_Refinery] = 1; pass.coverageTier = 1;
            s.shortfall = bot->coreCoverageShortfall(pass);
            s.uncovered = pass.uncoveredCoreAssets;
            const auto terrain = bot->plannedParkTerrain();
            s.park.reserve(size_t(mapW) * mapH);
            for (int y = 0; y < mapH; ++y) for (int x = 0; x < mapW; ++x) s.park.push_back(terrain.valueAt(x, y));
            return s;
        };
        // A rocket turret within cover of the first yard (a core asset), plannable by it.
        const int radius = std::max(1, game.objectData.data[Structure_RocketTurret][HOUSE_HARKONNEN].weaponrange - 1);
        Coord turret = Coord::Invalid();
        for (int d = 1; d <= radius && turret.isInvalid(); ++d)
            for (int dy = -d; dy <= d && turret.isInvalid(); ++dy) for (int dx = -d; dx <= d && turret.isInvalid(); ++dx) {
                const Coord at = yards[0]->getLocation() + Coord(dx, dy);
                if (inside(at, districtA) && RocketTurretPolicy::coversBuilding(at, yards[0]->getLocation(),
                        yards[0]->getStructureSize(), radius)
                    && yards[0]->checkReservationPlot(Structure_RocketTurret, at.x, at.y)
                        == PlacementReservation::Verdict::Valid) turret = at;
            }
        require(turret.isValid(), "No plannable rocket turret site beside the first yard");
        require(yards[0]->checkReservationPlot(Structure_PoliceStation, first.x, first.y)
            == PlacementReservation::Verdict::Valid, "The first station's site is no longer plannable");
        for (const auto& [item, site, label] : {std::tuple{Structure_PoliceStation, first, "police"},
                                                std::tuple{Structure_RocketTurret, turret, "rocket_turret"}}) {
            bot->reservedStructures.clear();
            const Snapshot none = snapshot();
            bot->reservedStructures[yards[0]->getObjectID()] = {Uint32(item), site};
            const Snapshot ordered = snapshot();
            bot->reservedStructures.clear();
            plan(yards[0], item, site);
            const Snapshot planned = snapshot();
            std::vector<Uint32> ids;
            for (const auto& entry : yards[0]->getProductionQueue()) if (entry.reservationID) ids.push_back(entry.reservationID);
            for (const Uint32 id : ids) require(yards[0]->doCancelReservation(id), "Could not cancel a fixture plan");
            SDL_Log("PLAN_SERVICES: event=compare item=%s x=%d y=%d none_police=%d ordered_police=%d planned_police=%d "
                "none_turret=%d,%d ordered_turret=%d,%d planned_turret=%d,%d none_defense=%d ordered_defense=%d "
                "planned_defense=%d none_shortfall=%d ordered_shortfall=%d planned_shortfall=%d park_same=%d "
                "park_changed=%d service_same=%d", label, site.x, site.y, int(none.police), int(ordered.police),
                int(planned.police), none.turret.x, none.turret.y, ordered.turret.x, ordered.turret.y,
                planned.turret.x, planned.turret.y, none.defense, ordered.defense, planned.defense, none.shortfall,
                ordered.shortfall, planned.shortfall, int(ordered.park == planned.park), int(none.park != ordered.park),
                int(ordered.service == planned.service));
            require(ordered.service == planned.service && ordered.police == planned.police
                && ordered.policeSite == planned.policeSite && ordered.any == planned.any
                && ordered.anyItem == planned.anyItem && ordered.anySite == planned.anySite,
                std::string("A planned ") + label + " and an ordered one give different police coverage");
            require(ordered.turret == planned.turret && ordered.defense == planned.defense
                && ordered.amenity == planned.amenity && ordered.crime == planned.crime
                && ordered.hotspot == planned.hotspot,
                std::string("A planned ") + label + " and an ordered one give different rocket turret sites");
            require(ordered.shortfall == planned.shortfall && ordered.uncovered == planned.uncovered,
                std::string("A planned ") + label + " and an ordered one give different core cover");
            require(ordered.park == planned.park,
                std::string("A planned ") + label + " and an ordered one give different park terrain");
            require(ordered == planned, std::string("A planned ") + label + " and an ordered one differ");
            if (item == Structure_PoliceStation) {
                require(none.police && !ordered.police && none.service != ordered.service,
                    "An ordered police station does not change the police search: the comparison is empty");
            } else {
                require(ordered.shortfall < none.shortfall && none.park != ordered.park,
                    "An ordered rocket turret changes neither core cover nor park terrain: the comparison is empty");
            }
        }
        bot->reservedStructures.clear();
    } catch (...) { structureList = saved; throw; }
    structureList = saved;
    SDL_Log("PLAN_SERVICES_PASS: one planned station per district; plans and orders agree on police coverage, "
        "rocket turret sites, core cover and park terrain");
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=plan_services outcome=passed");
}
