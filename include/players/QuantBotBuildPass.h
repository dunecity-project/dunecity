/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef QUANTBOT_BUILD_PASS_H
#define QUANTBOT_BUILD_PASS_H

// The state of one QuantBot::build() pass, split out of the former single build()
// function. BuildPass holds what the pass plans before the producers run and what
// they share across one pass (cash still unspent, queue-inclusive counts, capital
// plan); BuilderTurn holds one producer's turn in that pass; YardTurn holds one
// construction yard's structure selection. Members keep the names and initial
// values of the locals they replaced and are written in the original order.

#include <players/QuantBot.h>
#include <players/CityEconomyInvestmentPolicy.h>
#include <players/QuantBotCityPolicy.h>
#include <players/QuantBotSpendingPolicy.h>
#include <players/QuantBotStrategy.h>
#include <players/UnitMixPolicy.h>

#include <array>
#include <list>
#include <map>
#include <set>
#include <utility>
#include <vector>

// A required civic the yard cannot build yet is not an absent demand: the
// missing link in the mod's own prerequisite chain - including the legal
// yard upgrade - is what has to be bought first. Houses whose Radar was
// destroyed or never built stayed capped for a whole match because
// availability erased the demand instead of producing this plan. Nothing
// about the chain is hard-coded; it is walked out of ObjectData exactly as
// the core-defence rule walks it.
struct QuantBot::CivicPlan {
    Uint32 civic = NONE_ID;   ///< the needed civic itself
    Uint32 order = NONE_ID;   ///< the civic, or the prerequisite to buy before it
    bool upgrade = false;     ///< the yard needs its own legal upgrade first
    bool pending = false;     ///< already ordered; nothing more to buy this pass
    const char* reason = "no_structural_need";
};

struct QuantBot::CapitalCandidate {
    Uint32 builder=NONE_ID, item=NONE_ID;
    int price=0, cost=0, proceeds=0, score=0, delay=0, capacity=0, foundationCost=0;
    const char* kind="economy";
    const char* reason="unavailable";
    /// The service evaluation actually found a present emergency behind this
    /// candidate: dangerous crime in occupied buildings, or enemy aircraft
    /// already over our own structures. Deliberately not "this candidate
    /// scored highly" and not "this is a protection candidate" - treating
    /// routine coverage as urgent is what starved required civics.
    bool urgent=false;
    Coord site=Coord::Invalid();
};

struct QuantBot::BuildPass {
    explicit BuildPass(int militaryValue) : militaryValue(militaryValue), completedMilitaryValue(militaryValue) {}

    // build(): the queue-inclusive army value; producers add what they order.
    int militaryValue;
    // Live force at build() entry, before planning or producers add queued value.
    int completedMilitaryValue;
    /// The army's performance this pass: value destroyed by all unit-mix types per credit of
    /// them lost, times a million (0 until the unit mix has been scored). Planes are bought
    /// against it (CityAircraft::planeBuyScore).
    int64_t armyPerformanceScore = 0;

    // planBuildInventory()
    // Family economy projects the two original slots as worker/unload-bay
    // totals. Use rawPlannedItemCount() when pricing actual objects or queues.
    int itemCount[Num_ItemID]{};
    int activeHeavyFactoryCount{};
    std::vector<const BuilderBase*> harvesterFactories{};
    bool carryallBuildAvailable{};
    bool mcvBuildAvailable{};
    bool windBuildAvailable{};
    bool nuclearBuildAvailable{};
    int activeLightFactoryCount{};
    int activeHighTechFactoryCount{};
    int ornithopterFactoryCount{};
    int ornithopterCapableFactoryCount{};
    int activeRepairYardCount{};
    int queuedProductionCost{};
    int queuedTechnologyCost{};
    int queuedMilitaryValue{};
    int mcvUpgradesInProgress{};

    // planBuildBudget()
    int money{};
    bool militaryBudgetOverridden{};
    int militaryBudget{};
    bool surplusArmy{};
    int lightBudget{};
    bool citySimEnabled{};
    bool rushArmySpending{}, rushUpgradeDelay{};
    bool rushTransportDelay{};
    bool rushMcvArmySpending{};
    int mcvArmyReserve{}, mcvArmyTarget{}, mcvVisibleThreat{};
    CityBoomKind cityBoom = CityBoomKind::Native;
    int cityBoomWorkers{}, cityBoomBays{};
    bool cityBoomFunding{}, cityBoomArmy{};
    int spiceCompetitors{};
    int citySpiceWorkerTarget{};
    bool starportMarketAvailable{};
    int engineHarvesterLimit{};
    int actualHarvesters{};
    int combatVehicles{};
    int busyTransports{};
    int busyRepairBays{};
    std::set<Uint32> pickupQueue{};
    int waitingRepairVehicles{};
    int repairBaseline{};
    int repairTarget{};
    bool repairCapacityDemand{};
    int observedBusyRepairBays{};
    int completedRepairReturns{};
    int serviceableRepairVehicles{};
    int transportBlockedRepairVehicles{};
    int inFlightRepairVehicles{};
    int accessBlockedRepairVehicles{};
    int usableLocalRepairBays{};
    int busyLocalRepairBays{};
    int waitingLocalRepairVehicles{};
    Uint32 repairPressureCycles{};
    const char* repairCapacityReason{"legacy"};
    bool powerRules{};
    bool turretPowerRequired{};
    bool vanillaEconomy{};
    bool campaignEconomyPush{};
    int clearanceCommitmentShortfall{};
    int economyReserve{};
    bool lightWarfare{}; ///< lightWarfareHouse(): no Heavy Factory to save for
    Uint32 costlyStep{NONE_ID};  ///< planCostlyOpening(): the base's next building, NONE_ID once it stands
    int costlyReserve{};         ///< what unit factories leave in the bank for costlyStep
    int costlyWorkers{};         ///< harvesters the opening buys before costlyStep
    int civWarsResearchReserve{};

    // planCityState()
    int ownResPop{};
    int ownComPop{};
    int ownIndPop{};
    int ownTotalPop{};
    int ownTaxBaseEighths{};
    int ownAvgLandValue{};
    int16_t ownResValve{};
    int16_t ownComValve{};
    int16_t ownIndValve{};
    Uint32 currentBuildCycle{};

    // planStrategicReserve()
    bool anyConstructionYardCanBuildIX{};
    bool anyConstructionYardCanBuildRefinery{};
    bool customStrategicPlanning{};
    bool stablePower{};
    int palaceTarget{};
    bool ixOverdue{};
    bool palaceOverdue{};
    Uint32 strategicReserveItem{};
    int strategicReserveCost{};

    // planSpiceEconomy()
    int spiceShare{};
    bool fleetRatios{};
    int fleetSpiceShare{};
    int fleetNearestSpiceDistance{-1};
    int fleetRefineryTarget{};
    int mapSpiceHarvesterTarget{};
    int spiceHarvesterTarget{};
    int fundedHarvesterTarget{};
    bool citySpiceCapacityRunway{};
    int busyRefineries{};
    int freeRefineries{};
    int unbookedRefineries{};
    int waitingHarvesters{};
    int waitingCargo{};
    int blockedRefineryReturns{};
    int fieldReturnersBlocked{};
    AITelemetry::Record refineryQueues{};
    bool unloadingBacklog{};
    bool rockExpansionNeeded{};
    int cityWorkingReserve{};
    bool orderedSpiceHarvester{};
    bool transportTechAvailable{};
    bool brutalCityEconomy{};
    bool brutalEconomy{};
    bool openingWorkerFloor{};

    // planPowerAndYards()
    int generationCostPerThousand{};
    int largestGenerator{};
    int currentZonePower{};
    int matureZonePower{};
    int committedPowerDemand{};
    std::array<int,3> developingZones{};
    int zoneGrowthHeadroom{};
    int cityPowerReserve{};
    bool nuclearPlan{};
    int cityYardTarget{};
    int yardLimit{};
    int cityConstructionCapacity{};
    bool colonisationNeeded{};
    bool postponeCapacityMcv{};

    // planCityPopulation()
    int populationCeiling{};
    QuantBotCityPolicy::Limits cityGrowthLimits{};
    int cityZonesIncludingQueued{};
    int cityDisplayPopulation{};
    int cityPendingDisplayPopulation{};

    // planCivicNeedAndTrips()
    bool campaignPowerBudget{};
    uint8_t civicDemandClipped{};
    uint8_t civicStructuralNeed{};
    int refineryTripCycles{};
    int walkingTripCycles{};
    int refineryFieldRisk{};
    int fillCycles{};
    int unloadCycles{};
    int bayAnnualIncome{};
    bool citySpiceTransition{};
    CityEconomyInvestmentPolicy::Investment lastEconomyInvestment{};
    bool cityRefineryCatchup{};
    bool cityRefineryOpening{};

    // traceBuildState()
    bool emitStatsLog{};

    // planUnitMix()
    int infantryPercent{};
    int trooperPercent{};
    int soldierPercent{};
    const QuantBotStrategy::MixProfile* strategyMixProfile = nullptr;
    bool learningUnitMix{};
    UnitMixPolicy::Mix unitMix{};
    bool cityAntiAirInfantryDemand{};
    bool trooperSupport{};
    int trooperTarget{};
    int trooperCount{};
    int trooperReserveValue{};
    int infantrySquadCashReserve{}; ///< Full quote held for one genuinely wanted, available squad.
    Uint32 infantrySquadSavingsItem = NONE_ID;
    int hostileAircraft{};
    FixPoint tankPercent{};
    FixPoint siegePercent{};
    FixPoint launcherPercent{};
    FixPoint specialPercent{};
    FixPoint ornithopterPercent{};
    int lightVehicleBps{};
    int lightVehicleValue{};
    int infantryValue{};
    int trooperValue{};
    int soldierValue{};
    int lightVehicleCount{};
    int infantryCount{};
    int64_t cityWorCashReserve{};
    int vehiclePlanValue{};
    bool techSavings{}; // Stateless owned-composition and installment policy.
    bool techFundingPriority{};
    UnitMixPolicy::Weights compositionValue{};
    UnitMixPolicy::Weights compositionPrice{};
    std::bitset<Num_ItemID> mixProducible;      ///< Mix units one of the house's factories offers now.
    UnitMixPolicy::Slots compositionAvailable{};
    int compositionArmyValue{};

    // planCapitalForecast()
    // Track unique structures ordered this tick to prevent multiple CYs
    // from building the same thing. Zones and turrets are excluded (want multiples).
    std::set<Uint32> orderedThisTick{};
    bool roadMaintenanceAttempted{};
    /// RoadLaneParks / LotParks / PollutionRelocation: one redevelopment search per pass.
    bool redevelopmentSearched{};
    bool defendingEconomy{};
    bool campaignThreatProduction{};
    // CampaignHelperFactoryFirst: support house below its army floor still lacks a Heavy Factory.
    bool campaignHelperFactoryFirst{};
    // CampaignHelperStarportArmy: support house's ground army value short of that target
    // (0 = switch off, out of scope or target met). The Starport imports heavies against it.
    int64_t campaignHelperStarportDeficit{};
    // CampaignHelperImportCap: support house below its army target; no seventh harvester
    // or third carryall, owned or queued.
    bool campaignHelperImportCap{};
    // CampaignHelperFactoryLast: support house with a Starport holds its first Heavy Factory.
    bool campaignHelperFactoryLast{};
    // CampaignHelperEarlyStarport: support house's refineries before its Starport (0 = off or
    // out of scope); the remaining opening refineries follow the port, before the Repair Yard.
    int campaignHelperEarlyStarport{};
    // CampaignHelperBeeline: support house whose opening ladder is unfinished. Only this goal
    // (next refinery, the Starport or the Repair Yard), its missing prerequisites and the
    // switch's exceptions are bought; NONE_ID whenever the flag is false.
    bool campaignHelperBeeline{};
    Uint32 campaignHelperBeelineGoal = NONE_ID;
    // CampaignHelperOpeningRefineries: support house's bounded opening refinery goal before the
    // Starport (0 = off or out of scope; the default goal then applies).
    int campaignHelperOpeningRefineries{};
    // CampaignHelperRefineryGoal: support house's bounded refinery total once its Repair Yard
    // stands or cannot be built (0 = off, out of scope or not yet due).
    int campaignHelperRefineryGoal{};
    // CampaignHelperCarryallRatio: harvesting carryalls the support house keeps, owned or
    // queued (0 = off or out of scope).
    int campaignHelperCarryallTarget{};
    // CampaignHelperSecondYard: the support house's one Starport MCV is due now.
    bool campaignHelperSecondYard{};
    bool vanillaFfaStarportDeferred{};
    int vanillaFfaWaveCapitalReserve{};
    /// TurretClusters (default off): a Rocket Turret's price while a cluster turret is wanted.
    int turretClusterReserve{};
    /// TurretDrill (default off): what no factory spends while a drill site waits for its turret.
    int turretDrillReserve{};
    bool turretClusterOrdered{};
    Coord turretClusterSite = Coord::Invalid();
    /// No yard can build a Rocket Turret yet: the reserve funds this yard's upgrade first.
    Uint32 turretClusterUpgradeYard = NONE_ID;
    /// Rocket Turret, or Gun Turret while no yard can build (or be upgraded to build) a Rocket Turret.
    Uint32 turretClusterItem = NONE_ID;
    /// PalaceTurrets (default off): the turret guards a Palace and is bought from spare cash only.
    bool turretClusterPalace{};
    /// NuclearConsolidation / PalaceDistricts (default off): the planned economy project, its price
    /// protected from every non-yard producer this pass, and its site (palace).
    Uint32 economyProject = NONE_ID;
    int economyProjectReserve{};
    /// EconomyFirst (default off): cash unit producers leave for the yards this pass.
    int economyFirstHold{};
    bool economyFirstActive{};       ///< EconomyFirst acts this pass (the Starport is held even under threat)
    int economyFirstMcvsOrdered{};   ///< MCVs EconomyFirst ordered this pass (the yard target counts them)
    /// AiParallelYards (default off): it acts this pass, the yard target before it raised it, the cash
    /// unit producers leave for its MCVs, and the MCVs it ordered this pass.
    bool parallelYardsActive{};
    int parallelYardsBase{};
    int parallelYardsHold{};
    int parallelYardsMcvsOrdered{};
    Coord economyProjectSite = Coord::Invalid();
    bool economyProjectOrdered{};
    /// Beyond the core limits: bought only from cash kSpareCashReserve above its price, never saved for.
    bool economyProjectSpareOnly{};
    bool vanillaFfaLargeScope{};
    bool vanillaFfaThreatProduction{};
    bool vanillaFfaLightWorkingCash{};
    bool vanillaFfaTechDeferred{};
    QuantBotVanillaPolicy::Plan vanillaPlan{QuantBotVanillaPolicy::Plan::None};
    bool vanillaBoldTechDeferred{};
    bool vanillaBoldMilitaryHeld{};
    bool vanillaBoomArmy{};
    QuantBotVanillaPolicy::Targets vanillaBoomTargets{};
    Uint32 vanillaBoomRequiredItem{NONE_ID};
    Uint32 vanillaBoomUpgradeBuilder{NONE_ID};
    int vanillaBoldCapital{-1};
    std::vector<CapitalCandidate> capitalCandidates{};
    AITelemetry::Record capitalProducers{};
    AITelemetry::Record capitalUnitOptions{};
    int forecastTax{};
    int forecastUpkeep{};
    int forecastSpice{};
    int forecastNetIncome{};
    bool cityResearchAllowed = true;
    int forecastFunding{};
    int techIncomeLevel{};
    int techIncomePerMinute{};
    int64_t techOwnArmy{};
    int64_t techLargestRival{};
    bool techRivalsSafe{};
    // Batch3 refinery gates: bays required before optional producer technology
    // (CityTechRefineries) or an optional extra yard (CityYardRefineries); 0 = none.
    int cityTechRefineries{};
    int cityYardRefineries{};
    int existingMilitaryCapacity{};
    int constructionCapacity{};
    int readyYards{};
    int continuedMilitaryCost{};
    int continuedConstructionCost{};
    int activeProductionBurn{};
    std::map<Uint32,int> laneCapacity{};
    std::vector<const BuilderBase*> capitalBuilders{};
    int cashBuffer{};
    QuantBotSpendingPolicy::CashFlow cashFlow{};
    bool capacityMcvRunway{};
    int capacityMcvOrderedCost{};
    bool sharedSpending{};
    int militaryFunding{};

    // planCityBootstrap()
    int cityYards{};
    int cityGrowthYardsBusy{};
    int civicReserveCost{};
    bool spiceEconomyViable{};
    int cityBootstrapLotCost{};
    int cityStorageCapacityIncludingQueued{};
    Uint32 cityStorageItem{};
    int cityStorageCost{};
    bool cityParallelBootstrapFunding{};

    // planOpeningProduction()
    int firstFactoryCapital{};
    int firstFactoryProduction{};
    bool fundedFactoryOpening{};
    int nextHeavyRunway{};
    bool fundedCityProduction{};
    int desiredWorkers{};
    int transportBaseline{};
    int transportTarget{};

    // planDefenceCoverage()
    int coverageTier{};
    int earlyRocketLimit{2};
    bool airEngaged{};
    int antiAirReserve{};
    bool enemyOrnithopters{};   ///< an enemy house owns ornithopters, as far as this house knows
    int uncoveredCoreAssets{};
    int coverageDemand{};
    Coord groundThreatAsset = Coord::Invalid();
    Coord groundThreatApproach = Coord::Invalid();
    int groundThreatValue{};
    int groundTurretGoal{};
    int groundTurretCover{};
    CoreDefenceSurvey vanillaCoreDefence{};
    bool vanillaCoreTurretOrdered{};
    Uint32 missingCoreInfrastructure{};
    bool coreInfrastructureReady{};
    bool cityCoreInfrastructureReady{};
    bool routineRocketsUnrestricted{};
    bool routineRocketsAllowed{};
    int cityPlotPrice{};
    int rocketPowerBuffer{};
    bool openingSupplierDue{};
    int moderateCrimeProperties{};
    int dangerousCrimeProperties{};
    // planTechSavings(): all decisions are transient; no saved budget.
    int defenceMinimumValue{};
    bool militaryEmergency{};
    std::array<bool, Num_ItemID> emergencyCivic{};
    int readyGroundUnits{};
    int readyGroundValue{};
    int committedGroundUnits{};
    int committedGroundValue{};
    CapitalCandidate techCandidate{};
    bool techUpgrade{};
    bool techResearch{};
    bool techSavingActive{};
    int techWorkingReserve{};
    int techCandidateIndex{-1};

    // chooseCapitalPlan()
    int capitalChoice{};
    bool protectionCapital{};
    bool cityGrowthProtected{};
    bool capitalConsumed{};
    int capitalOrderedCost{};
    AITelemetry::Record capitalOrders{};
    int capitalInitialCount{};
    uint64_t capitalDecision{};

    // planBuildOrder()
    // Give city construction first access to this pass's planning budget.
    // Air gets its allocation before ground production, then light precedes heavy overflow.
    // Stable ordering keeps peers deterministic.
    // Keep IDs, not pointers: an earlier yard may demolish a later zone.
    std::vector<std::pair<int, Uint32>> planningOrder{};

    // CityHarvesterReplacement: a pass-local snapshot, never saved runtime state.
    bool cityReplacementEvaluated{};
    int cityReplacementFloor{-1};
    int cityReplacementSpiceCap{};
    int cityReplacementCapacity{};
    // CityBoomSpiceGate: enforce the recomputed targets at shared purchase
    // admission too, including a refinery's promised free worker.
    bool cityBoomSpiceGate{};
    int cityBoomWorkerCap{}, cityBoomBayCap{};
    // cityLandValueServices / cityGrowthStageTax: one finite, fully funded police allocation.
    bool cityLandValueServices{};
    int cityLandValuePoliceCandidate{-1};
};

struct QuantBot::BuilderTurn {
    // Restore the reserved portion after this builder's decisions, keeping
    // charges made by the acceptance wrapper for subsequent builders.
    struct RestoreReservedCredits {
        int& money;
        int reserved;
        ~RestoreReservedCredits() { money += reserved; }
    };

    explicit BuilderTurn(int& money) : reserve{money, 0} {}

    // buildProducer()
    const StructureBase* pStructure = nullptr;
    const BuilderBase* pBuilder = nullptr;

    // beginBuilderTurn()
    Uint32 installmentProject{};
    int installmentProjectStartBudget{};
    bool emergencyFoundationOrder{};
    /// Foundation orders inherit their actual building's budget and emergency.
    Uint32 spendingItem{NONE_ID};
    /// AiPlanBuilding: the site this building order is planned on (invalid: an ordinary order).
    Coord planSite = Coord::Invalid();

    // reserveBuilderCash()
    bool expansionProducer{};
    bool workerProducer{};
    bool transportProducer{};
    bool capitalSupplier{};
    bool campaignLightWorkingCash{};

    // Set by reserveBuilderCash(); restored when the turn ends.
    RestoreReservedCredits reserve;
};

struct QuantBot::YardTurn {
    // buildConstructionYard()
    const ConstructionYard* pConstYard = nullptr;
    std::list<Coord>* placeLocations = nullptr;

    // planYardLanes()
    int heavyDeficit{};
    int lightDeficit{};
    bool lightBacklog{};
    int airDeficit{};
    bool heavyBacklog{};
    bool airBacklog{};
    /// InfantryLanes (docs/infantry-squads.md): another Barracks or WOR is due, and which.
    bool infantryBacklog{};
    Uint32 infantryLaneProducer{};

    // startYardSelection()
    Uint32 itemID{};
    const char* structureRule = nullptr;
    Coord crimeServiceSite{};
    bool serviceSavingHold{};
    bool unfundedHold{};
    bool skipRemainingStructureLogic{};
    CivicPlan civicPlan{};
    bool civicClaimsYard{};
    bool urgentProtection{};

    // chooseYardAirDefence()
    int maxEnemyOrnithopters{};
    int counterAirTurrets{};
    int batteryTurrets{};
    int activeRocketTurretGoal{};

    // chooseYardCityFoundations()
    bool higherPriorityCapital{};

    // chooseYardCityOpening()
    bool lowSpiceEconomy{};
    bool isCitySim{};
    int coreShortfall{};
    bool holdExtraHeavy{};

    // chooseYardServicesAndRefineries()
    int developedZones{};
    int dangerousZones{};
    int moderateZones{};
    unsigned serviceInterval{};
    bool serviceEvaluated{};
    int servicePriceFloor{};

    // chooseYardProductionLanes()
    bool cityIncomeReady{};
};

#endif // QUANTBOT_BUILD_PASS_H
