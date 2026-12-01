// Private balance executable only. Initial assets are ordinary tech-1 scenario
// assets. The measured lab is selected by full QuantBot::build(), paid by the
// real Construction Yard, placed by the production AI and researched by House.
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <Map.h>
#include <TechResearch.h>
#include <dunecity/CityConstants.h>
#include <dunecity/CitySimulation.h>
#include <dunecity/CityStructurePopulation.h>
#include <mod/ModManager.h>
#include <players/HumanPlayer.h>
#include <players/QuantBot.h>
#include <players/QuantBotBuildPass.h>
#include <players/QuantBotConfig.h>
#include <structures/ConstructionYard.h>
#include <structures/ResearchLab.h>
#include <structures/ZoneStructure.h>
#include <units/Harvester.h>

#include <array>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace ResearchLabAIProbe {

inline void require(bool value, const char* why) {
    if (!value) {
        SDL_Log("RESEARCH_LAB_AI_FAIL: %s", why);
        throw std::runtime_error(why);
    }
}

// City is Crime's physical tax-only city without the injected crime. NoIncome is a city of empty lots with
// plenty of cash, no spice field and no windtrap: nothing pays tax, as on Stefan's tech-6 Metropolis.
enum class Control { Solvent, RuleOff, MissingYard, NoCash, ExistingLab, Crime, City, NoIncome };

inline std::string mapText(Control control, int startTech) {
    std::ostringstream map;
    map << "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=1\n"
        << "[MAP]\nSizeX=64\nSizeY=64\n";
    for (int y = 0; y < 64; ++y) {
        char row[16];
        std::snprintf(row, sizeof(row), "%03d=", y);
        map << row << std::string(64, '%') << '\n';
    }
    // Named houses keep the same assets and locations in both switch arms. A later-tech
    // human opponent can pay for its own studies.
    map << "[Harkonnen]\nCredits="
        << (control == Control::NoCash ? 0 : control == Control::NoIncome ? 500000 : 30000)
        << "\nBrain=Team1\n[Atreides]\nCredits=" << (startTech > 1 ? 30000 : 1000) << "\nBrain=Team2\n[STRUCTURES]\n"
        << "ID000=Harkonnen," << (control == Control::MissingYard ? "Windtrap" : "Const Yard")
        << ",256," << 8 + 8 * 64 << '\n'
        << "ID001=Atreides,Const Yard,256," << 56 + 54 * 64 << '\n';
    return map.str();
}

struct World {
    std::unique_ptr<Game> game;
    House* owner = nullptr;
    QuantBot* bot = nullptr;
    ConstructionYard* yard = nullptr;
    std::string hash;

    World(const char* mod, const char* playerClass, bool enabled, Control control = Control::Solvent,
          bool installments = false, int startTech = 1, bool steadyResearch = false) {
        require(currentGame == nullptr, "Lab fixtures share live engine globals");
        require(ModManager::instance().setActiveMod(mod), "Cannot activate lab fixture mod");
        getQuantBotConfig().strategy.random = false;
        getQuantBotConfig().strategy.fixedMix = QuantBotStrategy::Mix::Learned;
        getQuantBotConfig().strategy.fixedTempo = QuantBotStrategy::Tempo::Base;
        auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        options.garrisoningAndCapturing = false;
        options.fogOfWar = false;
        options.startWithExploredMap = true;
        options.immortalHumanPlayer = true;
        options.instantBuild = false;
        options.concreteRequired = false;
        options.researchLab = control != Control::RuleOff;
        options.researchPace = TechResearch::Pace::Normal;
        options.technologyInstallments = installments;
        options.maximumNumberOfHarvestersOverride = 8;
        if (startTech > 1) options.startTechLevel = startTech;
        GameInitSettings init("research-lab-ai.ini", mapText(control, startTech), true, options);
        init.randomSeed = static_cast<Uint32>(std::stoul(std::getenv("BALANCE_SEED")));
        GameInitSettings::HouseInfo defender(HOUSE_HARKONNEN, 1);
        defender.addPlayerInfo({"Research progression QuantBot", playerClass});
        init.addHouseInfo(defender);
        GameInitSettings::HouseInfo opponent(HOUSE_ATREIDES, 2);
        opponent.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        init.addHouseInfo(opponent);
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true;
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        game->bPause = false;
        game->frameTiming.unitPhases = false;
        owner = game->getHouse(HOUSE_HARKONNEN);
        require(owner && game->gameType == GameType::CustomGame && owner->getTechLevel() == startTech,
                "Lab fixture is not a real Custom match at its start technology");
        for (const auto& player : owner->getPlayerList())
            if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) bot = candidate;
        for (auto* structure : structureList)
            if (structure->getOwner() == owner && structure->getItemID() == Structure_ConstructionYard)
                yard = dynamic_cast<ConstructionYard*>(structure);
        require(bot && pLocalHouse == game->getHouse(HOUSE_ATREIDES) && game->localHumanImmortalityApplies(),
                "Missing registered QuantBot or passive real Human opponent");
        require((yard != nullptr) == (control != Control::MissingYard), "Wrong initial lab supplier");
        auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
        config->force.researchLab = true;
        config->force.researchLabProgression = enabled;
        config->force.simpleTechSavings = false;
        config->force.aiSteadyResearch = steadyResearch;
        bot->configOverride = config;
        hash = config->getConfigHash();

        // These assets are all available at match tech 1. In particular there
        // is no free Starport, factory, Silo, Radar or higher-tech worker supplier.
        if (control != Control::NoIncome) for (int x : {4, 8, 12, 16, 20, 24}) place(Structure_WindTrap, Coord(x, 3));
        place(Structure_Refinery, Coord(5, 13));
        place(Structure_Refinery, Coord(12, 13));
        if (game->isCitySimEnabled()) {
            place(Structure_PoliceStation, Coord(6, 21));
            place(Structure_PoliceStation, Coord(24, 21));
            for (int x : {10, 13, 16, 19}) zone(Structure_ZoneResidential, Coord(x, 25));
            for (int x : {10, 13}) zone(Structure_ZoneCommercial, Coord(x, 21));
            for (int x : {16, 19}) zone(Structure_ZoneIndustrial, Coord(x, 21));
            for (int y = 2; y < 35; ++y) for (int x = 2; x < 35; ++x)
                if (!currentGameMap->getTile(x, y)->hasAStructure()) {
                    owner->placeStructure(NONE_ID, Structure_Road, x, y, true, true);
                    require(currentGameMap->getTile(x, y)->isRoad(), "Initial city road placement failed");
                }
        }
        if (control != Control::Crime && control != Control::City && control != Control::NoIncome)
        for (int y = 6; y < 35; ++y) for (int x = 39; x < 62; ++x) {
            auto* tile = currentGameMap->getTile(x, y);
            tile->setType(Terrain_Spice);
            tile->setSpice(1000);
        }
        while (owner->getNumItems(Unit_Harvester) < 2) {
            auto* worker = dynamic_cast<Harvester*>(owner->createUnit(Unit_Harvester, true));
            require(worker, "Could not create the scenario's working harvester");
            worker->deploy(Coord(39 + owner->getNumItems(Unit_Harvester), 16));
            worker->doSetAttackMode(HARVEST);
        }
        require(owner->getNumItems(Unit_Harvester) == 2, "Unexpected free opening harvesters");
        if (control == Control::ExistingLab) place(Structure_ResearchLab, legalLabSite());
        game->gameCycleCount = MILLI2CYCLES(300000);
        if (game->isCitySimEnabled()) {
            if (control == Control::Crime || control == Control::City || control == Control::NoIncome)
                for (auto* structure : structureList)
                    if (structure->getOwner() == owner)
                        if (auto* lot = dynamic_cast<ZoneStructure*>(structure))
                            lot->setStartingLevel(control == Control::NoIncome ? 0 : 3);
            initializePhysicalCity();
            if (control == Control::Crime || control == Control::City) {
                // Crime injects dangerous crime; City pins the same lots crime-free.
                auto& crime = game->getCitySimulation()->crimeRateMap_;
                for (const auto* structure : structureList)
                    if (structure->getOwner() == owner && DuneCity::isCityZoneStructure(structure->getItemID())) {
                        const Coord p = structure->getLocation();
                        crime.set(p.x / crime.getBlockSize(), p.y / crime.getBlockSize(),
                                  control == Control::Crime ? 220 : 0);
                    }
            }
        }
        owner->updateBuildLists();
        bot->buildTimer = INT_MAX;
        bot->attackTimer = INT_MAX;
        // Let production initialization derive the difficulty's actual worker
        // target from this map and its real initial assets; do not fake a fleet gap.
        bot->update();
        require(!bot->infantryStrategy(), "Lab fixture inherited an unrelated Infantry strategy");
        require(owner->getNumItems(Structure_HeavyFactory) == 0
                && owner->getNumItems(Structure_StarPort) == 0,
                "Tech-1 fixture contains an impossible higher-tech supplier");
    }

    ~World() {
        game.reset();
        currentGame = nullptr;
        pLocalPlayer = nullptr;
        pLocalHouse = nullptr;
    }

    StructureBase* place(Uint32 item, Coord at) {
        const auto& data = game->objectData.data[item][owner->getFactionID()];
        require(data.enabled && data.techLevel <= 1, "Initial asset is not a shipped tech-1 building");
        auto* structure = owner->placeStructure(NONE_ID, item, at.x, at.y, true, true);
        require(structure, "Initial lab scenario structure placement failed");
        return structure;
    }

    void zone(Uint32 item, Coord at) {
        auto* structure = dynamic_cast<ZoneStructure*>(place(item, at));
        require(structure, "City fixture lot is not a real zone");
        structure->setStartingLevel(1);
    }

    void initializePhysicalCity() {
        auto* sim = game->getCitySimulation();
        require(sim && sim->isInitialized(), "Real city simulation did not initialize");
        auto& state = sim->getHouseStateMut(owner->getHouseID());
        int residential = 0, commercial = 0, industrial = 0, taxBase = 0;
        for (auto* structure : structureList) {
            if (structure->getOwner() != owner) continue;
            const auto* lot = dynamic_cast<const ZoneStructure*>(structure);
            if (!lot) structure->setCityOccupancy(1);
            const int level = lot ? currentGameMap->getTile(structure->getLocation())->getCityZoneDensity()
                                  : structure->getCityOccupancy();
            const int population = DuneCity::getStructurePopulation(structure, level);
            switch (DuneCity::getStructureCityRole(structure->getItemID())) {
            case DuneCity::CityRole::Residential: residential += population; break;
            case DuneCity::CityRole::Commercial: commercial += population; break;
            case DuneCity::CityRole::Industrial: industrial += population; break;
            default: break;
            }
            taxBase += DuneCity::getStructureTaxBaseEighths(structure, level);
        }
        // Seed a census of physical map assets, not invented population, taxes,
        // power or crime. The real engine recomputes every value immediately.
        state.resPop = state.prevResPop = residential;
        state.comPop = state.prevComPop = commercial;
        state.indPop = state.prevIndPop = industrial;
        state.taxBaseEighths = taxBase;
        state.resValve = state.comValve = state.indValve = 0;
        sim->reconcileLoadedMapState(game->getGameCycleCount());
        state.prevResPop = state.resPop;
        state.prevComPop = state.comPop;
        state.prevIndPop = state.indPop;
    }

    Coord legalLabSite() const {
        const Coord size = getStructureSize(Structure_ResearchLab);
        for (int y = 2; y + size.y < 35; ++y) for (int x = 2; x + size.x < 35; ++x)
            if (currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, owner, false,
                                                    Structure_ResearchLab)) return Coord(x, y);
        throw std::runtime_error("No human-legal lab site beside the initial base");
    }

    QuantBot::BuildPass observePlan() {
        QuantBot::BuildPass pass(bot->militaryUnitValue());
        bot->resetBuildPass();
        bot->planBuildInventory(pass);
        bot->planBuildBudget(pass);
        bot->planCityState(pass);
        bot->planStrategicReserve(pass);
        bot->planSpiceEconomy(pass);
        bot->planPowerAndYards(pass);
        bot->planCityPopulation(pass);
        bot->planCivicNeedAndTrips(pass);
        bot->planUnitMix(pass);
        bot->planCapitalForecast(pass);
        bot->planCityBootstrap(pass);
        bot->planOpeningProduction(pass);
        bot->planDefenceCoverage(pass);
        bot->planTechSavings(pass);
        // Funding checks consume the selected capital reserve. Complete the
        // production evaluation before observing it, but issue no orders here.
        bot->planCapitalCandidates(pass);
        bot->chooseCapitalPlan(pass);
        return pass;
    }

    int queuedLabs() const {
        int count = 0;
        for (const auto* structure : structureList) {
            const auto* builder = dynamic_cast<const BuilderBase*>(structure);
            if (!builder || structure->getOwner() != owner) continue;
            for (const auto& offer : builder->getBuildList())
                if (offer.itemID == Structure_ResearchLab) count += offer.num;
        }
        return count;
    }

    const ResearchLab* lab() const {
        for (const auto* structure : structureList)
            if (structure->getOwner() == owner)
                if (const auto* found = dynamic_cast<const ResearchLab*>(structure)) return found;
        return nullptr;
    }

    void build() { bot->build(bot->militaryUnitValue()); }

    void tick() {
        // As in the technology probes, full builds are sampled every 25 cycles;
        // unit orders, payment, placement and House research use normal updates.
        bot->buildTimer = INT_MAX;
        bot->attackTimer = INT_MAX;
        game->negotiatedBudget = 15000;
        game->carryOverTokens = 0;
        game->updateGameState();
        require(!game->finished, "Passive lab fixture ended before collecting evidence");
    }
};

struct Evidence {
    bool queued = false;
    bool paid = false;
    bool placed = false;
    int queuedCycle = -1;
    int placedCycle = -1;
    int researchCycle = -1;
    int completedCycle = -1;
    int researchDuration = 0;

    void observe(const World& world) {
        const int count = world.queuedLabs();
        require(count + world.owner->getNumItems(Structure_ResearchLab) <= 1,
                "QuantBot ordered a duplicate existing or already queued lab");
        if (count > 0 && !queued) {
            queued = true;
            queuedCycle = world.game->getGameCycleCount();
        }
        for (const auto* structure : structureList) {
            const auto* builder = dynamic_cast<const BuilderBase*>(structure);
            if (builder && structure->getOwner() == world.owner
                && builder->getCurrentProducedItem() == Structure_ResearchLab
                && builder->getProductionProgress() > 0) paid = true;
        }
        if (world.owner->getNumItems(Structure_ResearchLab) > 0 && !placed) {
            require(queued && paid && world.owner->getNumBuiltItems(Structure_ResearchLab) == 1,
                    "Measured lab was not selected, paid and placed by the real AI production path");
            placed = true;
            placedCycle = world.game->getGameCycleCount();
        }
        if (world.owner->getTechLevel() >= 2 && completedCycle < 0) {
            completedCycle = world.game->getGameCycleCount();
            require(researchCycle >= 0 && completedCycle - researchCycle == researchDuration,
                    "Normal research completed without its exact real engine duration");
        }
    }

    void build(World& world) {
        const bool active = world.owner->isTechResearchActive();
        const int cost = world.owner->getTechResearchCost();
        const int cash = world.owner->getCredits();
        const FixPoint exactCash = world.owner->storedCredits + world.owner->startingCredits + world.owner->cityCredits;
        const auto* labBefore = world.lab();
        const bool legalBefore = labBefore && world.owner->canStartTechResearch(labBefore->getObjectID());
        const bool placedBefore = placed;
        const bool houseLegalBefore = world.game->getGameInitSettings().getGameOptions().researchLab
            && !world.owner->isNatives() && !active && world.owner->getTechLevel() == 1
            && exactCash >= FixPoint(cost);
        world.build();
        // Legacy build() may place the completed lab in its producer pass and
        // start research later in that same call. Observe placement before
        // judging the research transition, not one full build afterwards.
        observe(world);
        if (!active && world.owner->isTechResearchActive()) {
            const auto* lab = world.lab();
            // canStartTechResearch() now correctly rejects already-active
            // research. For a same-call new lab, check its original House
            // predicates read-only, plus the observed real paid placement and
            // exact accepted lab ID; never rewind or alter research state.
            const bool sameCallLabLegal = !labBefore && !placedBefore && placed
                && placedCycle == int(world.game->getGameCycleCount())
                && houseLegalBefore && world.owner->getTechLevel() == 1
                && lab && lab->getOwner() == world.owner && lab->isActive() && lab->getHealth() > 0;
            require(placed && lab && world.owner->getTechResearchLabID() == lab->getObjectID()
                    && (labBefore ? legalBefore : sameCallLabLegal)
                    && world.owner->getTechResearchTarget() == 2
                    && world.owner->getCredits() == cash - cost
                    && world.owner->storedCredits + world.owner->startingCredits + world.owner->cityCredits
                        == exactCash - FixPoint(cost),
                    "AI research did not use the same lab legality and full payment as a human");
            researchCycle = world.game->getGameCycleCount();
            researchDuration = world.owner->techResearchCycles(2);
            require(cost == 1000 && researchDuration == 7500
                    && world.owner->getTechResearchRemaining() == researchDuration,
                    "Fixture changed the Normal research price or timer");
        }
    }
};

inline std::string progression(const char* mod, const char* playerClass, bool enabled) {
    World world(mod, playerClass, enabled);
    require(world.yard->isAvailableToBuild(Structure_ResearchLab),
            "Real tech-1 yard does not offer the human-legal lab");
    world.legalLabSite();
    auto plan = world.observePlan();
    require(plan.forecastNetIncome > 0 && world.owner->hasPower()
            && world.owner->getCredits() >= 30000 && !world.bot->cityBootstrapNeeded(plan),
            "Solvent lab fixture lacks a genuine funded, powered, bootstrapped economy");
    const bool fleetGap = world.bot->openingFleetIncomplete(plan);
    const bool investmentReady = world.bot->techInvestmentReady(plan);
    if (fleetGap) require(investmentReady == enabled,
                         "Lab progression switch did not isolate the unreachable opening-fleet prerequisite");
    Evidence evidence;
    evidence.build(world);
    if (!enabled && fleetGap) {
        require(!evidence.queued && !world.owner->isTechResearchActive(),
                "Legacy full build did not reproduce the legal solvent opening-fleet lab refusal");
        SDL_Log("RESEARCH_LAB_AI_CASE: mod=%s class=%s switch=off hash=%s initial_tech=1 lab_legal=1 "
                "solvent=1 opening_fleet_incomplete=1 observation=first_full_build legacy_refusal=1",
                mod, playerClass, world.hash.c_str());
        return world.hash;
    }
    const Uint32 end = world.game->getGameCycleCount() + MILLI2CYCLES(600000);
    while (world.game->getGameCycleCount() < end && world.owner->getTechLevel() < 2) {
        world.tick();
        evidence.observe(world);
        if (world.owner->getTechLevel() < 2 && world.game->getGameCycleCount() % 25 == 0)
            evidence.build(world);
    }
    require(evidence.queued && evidence.paid && evidence.placed && evidence.researchCycle >= 0
            && evidence.completedCycle >= 0 && world.owner->getTechLevel() == 2,
            "Full QuantBot failed to queue, pay, place, start and finish its first legal lab research");
    require(world.game->getHouse(HOUSE_ATREIDES)->getTechLevel() == 1,
            "AI research changed another house's technology");
    SDL_Log("RESEARCH_LAB_AI_CASE: mod=%s class=%s switch=%s hash=%s initial_tech=1 lab_legal=1 "
            "solvent=1 opening_fleet_incomplete=%d queue_cycle=%d paid=1 place_cycle=%d "
            "research_cycle=%d complete_cycle=%d research_cycles=%d final_tech=2 duplicates=0",
            mod, playerClass, enabled ? "on" : "off", world.hash.c_str(), int(fleetGap),
            evidence.queuedCycle, evidence.placedCycle, evidence.researchCycle, evidence.completedCycle,
            evidence.researchDuration);
    return world.hash;
}

inline void negative(const char* mod, const char* playerClass, Control control, const char* name) {
    World world(mod, playerClass, true, control);
    if (control == Control::RuleOff)
        require(world.yard && !world.yard->isAvailableToBuild(Structure_ResearchLab),
                "Research-rule-off fixture still has a lab catalogue offer");
    if (control == Control::MissingYard)
        require(!world.yard, "Unavailable-prerequisite fixture still has a Construction Yard supplier");
    if (control == Control::NoCash)
        require(world.owner->getCredits() < world.game->objectData.data[Structure_ResearchLab][HOUSE_HARKONNEN].price,
                "Insufficient-cash fixture can pay for a lab");
    if (control == Control::ExistingLab) require(world.lab(), "Duplicate control is missing its initial lab");
    world.build();
    require(world.queuedLabs() == 0, "Negative legality/funding/existing-lab case ordered a lab");
    if (control != Control::ExistingLab)
        require(!world.owner->isTechResearchActive() && world.owner->getNumItems(Structure_ResearchLab) == 0,
                "Negative lab case started impossible research or created a free lab");
    else require(world.owner->getNumItems(Structure_ResearchLab) == 1,
                 "Existing-lab control changed its one real scenario lab");
    SDL_Log("RESEARCH_LAB_AI_NEGATIVE: mod=%s class=%s case=%s hash=%s queued_labs=0 existing_labs=%d pass=1",
            mod, playerClass, name, world.hash.c_str(), world.owner->getNumItems(Structure_ResearchLab));
}

inline void paymentAccounting(const char* mod, const char* playerClass, bool installments) {
    World world(mod, playerClass, true, Control::ExistingLab, installments);
    auto* inactive = const_cast<ResearchLab*>(world.lab());
    require(inactive, "Payment fixture lacks its ordinary initial lab");
    inactive->setActive(false);
    const auto* active = world.place(Structure_ResearchLab, world.legalLabSite());
    auto pass = world.observePlan();
    const int cost = world.owner->getTechResearchCost();
    require(world.bot->canFundTechInvestment(pass, cost),
            "Installed-reference policy did not admit the solvent research fixture");
    const int cash = world.owner->getCredits(), plannedCash = pass.money;
    const int ordered = pass.capitalOrderedCost;
    world.bot->startTechResearch(pass);
    const int upfront = installments ? 0 : cost;
    require(world.owner->isTechResearchActive()
            && world.owner->getTechResearchLabID() == active->getObjectID()
            && world.owner->isTechResearchInstallment() == installments
            && world.owner->getTechResearchPaid() == FixPoint(upfront)
            && world.owner->getCredits() == cash - upfront
            && pass.money == plannedCash - upfront
            && pass.capitalOrderedCost == ordered + upfront,
            "Feature adapter selected an inactive lab or booked a payment the engine did not collect");
    SDL_Log("RESEARCH_AI_PAYMENT_ACCOUNTING_PASS: installments=%d upfront=%d active_lab=1 installed_policy=3710464d",
            installments, upfront);
}


inline void crimePolicy(bool enabled) {
    World world("dunecity", "qBotHard", enabled, Control::Crime);
    auto pass = world.observePlan();
    require(pass.citySimEnabled && pass.forecastNetIncome > 0 && !world.bot->cityBootstrapNeeded(pass)
            && !world.bot->openingFleetIncomplete(pass) && pass.dangerousCrimeProperties > 0
            && world.owner->getCredits() >= 30000 && world.yard->isAvailableToBuild(Structure_ResearchLab),
            "Synthetic crime-only fixture lost its physical city, income, legality or fleet isolation");
    world.legalLabSite();
    require(world.bot->techInvestmentReady(pass) == enabled
            && world.bot->canFundTechInvestment(pass, world.bot->buildingCapitalCost(pass, Structure_ResearchLab)) == enabled,
            "Crime-only lab prerequisite did not independently follow ResearchLabProgression");
    SDL_Log("RESEARCH_LAB_CRIME_POLICY_PASS: enabled=%d dangerous=%d opening_fleet=0 funded=%d synthetic=1",
            enabled, pass.dangerousCrimeProperties, enabled);
}

// CityResearchOrder clears pass.cityResearchAllowed once technology reaches the
// plan ceiling (always at tech 9, QuantBotBuildPolicy::cityResearchOrderAdmits).
// That deferral limits new studies only: the Research Lab building keeps its
// ordinary optional-capital admission, and an existing lab starts no study.
inline void researchOrderLabCapital() {
    {
        World world("dunecity", "qBotHard", false, Control::City);
        auto pass = world.observePlan();
        SDL_Log("RESEARCH_ORDER_LAB_FIXTURE: city=%d allowed=%d net=%d bootstrap=%d fleet_gap=%d crime=%d "
                "research_required=%d credits=%d lab_buildable=%d",
                int(pass.citySimEnabled), int(pass.cityResearchAllowed), pass.forecastNetIncome,
                int(world.bot->cityBootstrapNeeded(pass)), int(world.bot->openingFleetIncomplete(pass)),
                pass.dangerousCrimeProperties, int(world.bot->researchRequired(pass)), world.owner->getCredits(),
                int(world.yard->isAvailableToBuild(Structure_ResearchLab)));
        require(pass.citySimEnabled && pass.cityResearchAllowed && pass.forecastNetIncome > 0
                && !world.bot->cityBootstrapNeeded(pass) && !world.bot->openingFleetIncomplete(pass)
                && pass.dangerousCrimeProperties <= 0 && !world.bot->researchRequired(pass)
                && world.owner->getCredits() >= 30000 && world.yard->isAvailableToBuild(Structure_ResearchLab),
                "Crime-free city fixture lost its income, legality, fleet or optional-lab isolation");
        world.legalLabSite();
        const int labCapital = world.bot->buildingCapitalCost(pass, Structure_ResearchLab);
        const bool ready = world.bot->techInvestmentReady(pass);
        const bool funded = world.bot->canFundTechInvestment(pass, labCapital);
        require(ready, "Solvent crime-free city is not ready for optional lab capital");
        pass.cityResearchAllowed = false;
        require(!world.bot->researchRequired(pass) && world.bot->techInvestmentReady(pass) == ready
                && world.bot->canFundTechInvestment(pass, labCapital) == funded
                && funded == world.bot->canFundWorkingCapital(pass, labCapital, NONE_ID),
                "A deferred research order vetoed the Research Lab building's optional capital");
        SDL_Log("RESEARCH_ORDER_LAB_CAPITAL_PASS: deferred=1 ready=%d funded=%d lab_capital=%d",
                int(ready), int(funded), labCapital);
    }
    {
        World world("dunecity", "qBotHard", false, Control::ExistingLab);
        auto pass = world.observePlan();
        require(world.lab() && !world.owner->isTechResearchActive(), "Deferred-study fixture lacks its idle lab");
        const int reserve = pass.civWarsResearchReserve;
        const int credits = world.owner->getCredits();
        pass.cityResearchAllowed = false;
        world.bot->planTechResearch(pass);
        world.bot->startTechResearch(pass);
        require(!world.owner->isTechResearchActive() && pass.civWarsResearchReserve == reserve
                && world.owner->getCredits() == credits,
                "A deferred research order still reserved, paid or started a study");
        SDL_Log("RESEARCH_ORDER_STUDY_DEFERRED_PASS: existing_lab=1 started=0 reserve=%d", reserve);
    }
}

// Stefan's techbroke-20261130 (2026-11-30): "tech research is broken. i started at level 6 and no house is
// researching". Tech-6 Custom matches with Technology Installments, his rules, AiSteadyResearch OFF/ON.

// QuantBot::planCapitalForecast's defendingEconomy census, read from the live units.
inline bool underFire(const World& world) {
    for (const auto* unit : unitList) {
        if (!unit->isActive() || !unit->isVisible(world.owner->getTeamID())
            || unit->getOwner()->getTeamID() == world.owner->getTeamID()) continue;
        const auto* victim = unit->getTarget();
        if (victim && victim->getOwner() == world.owner && victim->isAStructure() && unit->isInWeaponRange(victim))
            return true;
    }
    return false;
}

// One human soldier keeps shooting the house's first windtrap all match: a fallen soldier is replaced
// at once and the windtrap never falls, so every build pass is a pass under fire.
struct Attacker {
    World& world;
    House* enemy;
    Uint32 windtrap = NONE_ID;
    Uint32 soldier = NONE_ID;
    int soldiers = 0;

    explicit Attacker(World& owner) : world(owner), enemy(owner.game->getHouse(HOUSE_ATREIDES)) {
        for (const auto* structure : structureList)
            if (structure->getOwner() == world.owner && structure->getItemID() == Structure_WindTrap
                && structure->getLocation() == Coord(4, 3)) windtrap = structure->getObjectID();
        require(windtrap != NONE_ID, "Fire fixture lacks the house's windtrap");
        keep();
    }

    void keep() {
        auto* target = dynamic_cast<StructureBase*>(world.game->getObjectManager().getObject(windtrap));
        require(target && target->getOwner() == world.owner, "The fired-on windtrap fell or changed hands");
        if (target->getHealth() < FixPoint(target->getMaxHealth()) / 2) target->setHealth(FixPoint(target->getMaxHealth()));
        auto* unit = dynamic_cast<UnitBase*>(world.game->getObjectManager().getObject(soldier));
        if (!unit || unit->getOwner() != enemy || unit->getHealth() <= 0) {
            unit = enemy->createUnit(Unit_Soldier, true);
            require(unit, "Could not create the attacking soldier");
            unit->deploy(Coord(4, 1));
            soldier = unit->getObjectID();
            ++soldiers;
        }
        unit->setHealth(FixPoint(unit->getMaxHealth()));
        if (unit->getTarget() != target) unit->doAttackObject(target, true);
    }
};

// The tax-only city under fire. OFF: fighting at the base vetoes the Lab and every study (the bug).
// ON: the house builds its Lab and starts a study under fire with nothing up front, and reaches tech 7.
// In the same match the human presses Research on its own Lab and also reaches tech 7.
inline std::string tech6UnderFire(const char* mod, const char* playerClass, bool steady) {
    World world(mod, playerClass, true, Control::City, true, 6, steady);
    House* human = world.game->getHouse(HOUSE_ATREIDES);
    auto* humanLab = dynamic_cast<ResearchLab*>(
        human->placeStructure(NONE_ID, Structure_ResearchLab, 50, 50, true, true));
    require(humanLab && human->placeStructure(NONE_ID, Structure_WindTrap, 46, 50, true, true),
            "Human Lab fixture placement failed");
    require(human->getTechLevel() == 6 && !world.lab() && world.queuedLabs() == 0
            && world.game->getGameInitSettings().getGameOptions().technologyInstallments,
            "Tech-6 fixture lost its start technology, its Lab-less house or Technology Installments");
    auto calm = world.observePlan();
    const bool calmReady = world.bot->techInvestmentReady(calm);
    SDL_Log("RESEARCH_LAB_TECH6_FIXTURE: case=fire switch=%s city=%d net=%d tax=%d upkeep=%d bootstrap=%d "
            "fleet_gap=%d produced=%d need=%d credits=%d calm_ready=%d",
            steady ? "on" : "off", int(calm.citySimEnabled), calm.forecastNetIncome, calm.forecastTax,
            calm.forecastUpkeep, int(world.bot->cityBootstrapNeeded(calm)), int(world.bot->openingFleetIncomplete(calm)),
            world.owner->getProducedPower(), world.owner->getPowerRequirement(), world.owner->getCredits(),
            int(calmReady));
    require(calm.citySimEnabled && calm.forecastNetIncome > 0 && calm.forecastTax > calm.forecastUpkeep && calmReady,
            "Tax-only tech-6 city is not ready for research before the fire starts");
    Attacker attacker(world);
    for (int i = 0; i < 100 && !underFire(world); ++i) {
        world.tick();
        attacker.keep();
    }
    require(underFire(world), "The soldier is not shooting the house's windtrap");
    auto fire = world.observePlan();
    require(fire.defendingEconomy, "QuantBot does not see its windtrap under fire");
    require(world.bot->techInvestmentReady(fire) == steady,
            "AiSteadyResearch did not decide whether fighting at the base vetoes research");
    humanLab->handleResearchClick();

    const Uint32 start = world.game->getGameCycleCount();
    const Uint32 end = start + MILLI2CYCLES(steady ? 900000 : 480000);
    int passes = 0, studyCycle = -1, labCycle = -1, humanStudyCycle = -1;
    while (world.game->getGameCycleCount() < end
           && (human->getTechLevel() < 7 || (steady && world.owner->getTechLevel() < 7))) {
        world.tick();
        attacker.keep();
        if (humanStudyCycle < 0 && human->isTechResearchActive()) {
            require(human->getTechResearchLabID() == humanLab->getObjectID() && human->getTechResearchTarget() == 7
                    && human->isTechResearchInstallment(), "The human's Research press did not start its study");
            humanStudyCycle = world.game->getGameCycleCount();
        }
        if (labCycle < 0 && world.lab()) labCycle = world.game->getGameCycleCount();
        if (world.game->getGameCycleCount() % 25 != 0 || world.owner->getTechLevel() >= 7) continue;
        require(underFire(world), "The fire fixture let a build pass run without fire");
        const bool active = world.owner->isTechResearchActive();
        world.build();
        ++passes;
        if (!steady)
            require(world.queuedLabs() == 0 && !world.lab() && !world.owner->isTechResearchActive(),
                    "Switch off: the house ordered a Lab or a study under fire");
        if (!active && world.owner->isTechResearchActive()) {
            require(world.owner->getTechResearchTarget() == 7 && world.owner->isTechResearchInstallment()
                    && world.owner->getTechResearchPaid() == FixPoint(0),
                    "Switch on: the study under fire did not start with nothing up front");
            studyCycle = world.game->getGameCycleCount();
        }
    }
    require(human->getTechLevel() == 7, "The human's own study did not reach tech 7");
    if (steady)
        require(labCycle >= 0 && world.owner->getNumBuiltItems(Structure_ResearchLab) == 1 && studyCycle >= 0
                && world.owner->getTechLevel() == 7,
                "Switch on: the house did not build its Lab, start a study under fire and reach tech 7");
    else
        require(world.owner->getTechLevel() == 6 && labCycle < 0 && studyCycle < 0,
                "Switch off: the house researched under fire");
    SDL_Log("RESEARCH_LAB_TECH6_CASE: case=fire mod=%s class=%s switch=%s hash=%s passes_all_under_fire=%d "
            "soldiers=%d lab_cycle=%d study_cycle=%d final_tech=%d human_study_cycle=%d human_tech=%d start=%u",
            mod, playerClass, steady ? "on" : "off", world.hash.c_str(), passes, attacker.soldiers,
            labCycle, studyCycle, world.owner->getTechLevel(), humanStudyCycle, human->getTechLevel(), start);
    return world.hash;
}

// A fresh tech-6 start with 500000 credits and no income: no spice field, and in a Dune City match empty
// lots without power that pay no tax. ON: cash covering Lab + study + reserve is a ready economy; the house
// builds its power first when the Lab would be short, and its study starts within 5 minutes. OFF: never
// ready without income; a Dune City house may research only once its growing city pays tax.
inline std::string tech6NoIncome(const char* mod, const char* playerClass, bool steady) {
    World world(mod, playerClass, true, Control::NoIncome, true, 6, steady);
    const auto& data = world.game->objectData.data;
    const int labPower = std::max(0, data[Structure_ResearchLab][world.owner->getHouseID()].power);
    auto plan = world.observePlan();
    const bool spiceIncome = plan.spiceEconomyViable && world.bot->getAIRefineryBays() > 0;
    const bool taxIncome = plan.citySimEnabled && world.owner->getCapacity() > 0 && plan.forecastTax > plan.forecastUpkeep;
    const bool powerRules = plan.citySimEnabled || plan.powerRules;
    const bool powerShort = powerRules
        && world.owner->getProducedPower() < world.owner->getPowerRequirement() + labPower;
    const bool ready = world.bot->techInvestmentReady(plan);
    SDL_Log("RESEARCH_LAB_TECH6_FIXTURE: case=no_income switch=%s city=%d spice_viable=%d tax=%d upkeep=%d net=%d "
            "bootstrap=%d fleet_gap=%d produced=%d need=%d lab_power=%d credits=%d ready=%d",
            steady ? "on" : "off", int(plan.citySimEnabled), int(plan.spiceEconomyViable), plan.forecastTax,
            plan.forecastUpkeep, plan.forecastNetIncome, int(world.bot->cityBootstrapNeeded(plan)),
            int(world.bot->openingFleetIncomplete(plan)), world.owner->getProducedPower(),
            world.owner->getPowerRequirement(), labPower, world.owner->getCredits(), int(ready));
    require(!spiceIncome && !taxIncome && world.owner->getCredits() >= 500000 && !world.lab(),
            "No-income fixture has spice or tax income, too little cash or a Lab");
    require(ready == steady, "AiSteadyResearch did not decide whether cash without income is a ready economy");
    auto generators = [&]() {
        return world.owner->getNumItems(Structure_WindTrap) + world.owner->getNumItems(Structure_NuclearPlant);
    };
    const int initialGenerators = generators();
    const Uint32 start = world.game->getGameCycleCount();
    const Uint32 end = start + MILLI2CYCLES(300000);
    int labCycle = -1, studyCycle = -1, generatorsAtLab = -1;
    while (world.game->getGameCycleCount() < end && studyCycle < 0) {
        world.tick();
        if (labCycle < 0 && world.lab()) {
            labCycle = world.game->getGameCycleCount();
            generatorsAtLab = generators();
        }
        if (world.game->getGameCycleCount() % 25 != 0) continue;
        const bool active = world.owner->isTechResearchActive();
        world.build();
        if (labCycle < 0 && world.lab()) {
            labCycle = world.game->getGameCycleCount();
            generatorsAtLab = generators();
        }
        if (!active && world.owner->isTechResearchActive()) {
            require(world.owner->getTechResearchTarget() == 7 && world.owner->isTechResearchInstallment()
                    && world.owner->getTechResearchPaid() == FixPoint(0),
                    "No-income study did not start as an installment study");
            studyCycle = world.game->getGameCycleCount();
        }
    }
    auto after = world.observePlan();
    const bool incomeAfter = (after.spiceEconomyViable && world.bot->getAIRefineryBays() > 0)
        || (after.citySimEnabled && world.owner->getCapacity() > 0 && after.forecastTax > after.forecastUpkeep);
    SDL_Log("RESEARCH_LAB_TECH6_AFTER: case=no_income switch=%s spice_viable=%d bays=%d harvesters=%d tax=%d "
            "upkeep=%d net=%d capacity=%d produced=%d need=%d labs=%d study_cycle=%d income=%d",
            steady ? "on" : "off", int(after.spiceEconomyViable), world.bot->getAIRefineryBays(),
            after.actualHarvesters, after.forecastTax, after.forecastUpkeep, after.forecastNetIncome,
            world.owner->getCapacity(), world.owner->getProducedPower(), world.owner->getPowerRequirement(),
            world.owner->getNumItems(Structure_ResearchLab), studyCycle, int(incomeAfter));
    if (steady) {
        require(labCycle >= 0 && world.owner->getNumBuiltItems(Structure_ResearchLab) == 1 && studyCycle >= 0
                && studyCycle - int(start) <= MILLI2CYCLES(300000),
                "Switch on: a cash-rich house without income did not start research within 5 minutes");
        if (powerShort)
            require(generatorsAtLab > initialGenerators, "Switch on: the Lab was built before the power it needs");
    } else {
        require(studyCycle < 0 || incomeAfter, "Switch off: a house without income researched");
    }
    SDL_Log("RESEARCH_LAB_TECH6_CASE: case=no_income mod=%s class=%s switch=%s hash=%s power_short=%d "
            "generators=%d generators_at_lab=%d lab_cycle=%d study_cycle=%d start=%u study_seconds=%d",
            mod, playerClass, steady ? "on" : "off", world.hash.c_str(), int(powerShort), initialGenerators,
            generatorsAtLab, labCycle, studyCycle, start,
            studyCycle < 0 ? -1 : (studyCycle - int(start)) / MILLI2CYCLES(1000));
    return world.hash;
}

} // namespace ResearchLabAIProbe

void runResearchLabAIProbe(const char* mod, const char* playerClass) {
    struct RestoreConfig {
        QuantBotConfig saved = getQuantBotConfig();
        ~RestoreConfig() { getQuantBotConfig() = saved; }
    } restore;
    using namespace ResearchLabAIProbe;
    if (std::getenv("BALANCE_RESEARCH_LAB_CRIME_ONLY")) {
        crimePolicy(false); crimePolicy(true);
        SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=research_lab_crime_policy outcome=passed synthetic=1");
        return;
    }
    if (std::getenv("BALANCE_RESEARCH_ORDER_LAB_ONLY")) {
        researchOrderLabCapital();
        SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=research_order_lab_capital outcome=passed synthetic=1");
        return;
    }
    if (const char* tech6 = std::getenv("BALANCE_RESEARCH_LAB_TECH6")) {
        const std::string which = tech6;
        require(which == "fire" || which == "no_income", "BALANCE_RESEARCH_LAB_TECH6 is fire or no_income");
        auto run = which == "fire" ? tech6UnderFire : tech6NoIncome;
        const auto on = run(mod, playerClass, true);
        const auto off = run(mod, playerClass, false);
        require(off != on, "AiSteadyResearch is absent from the effective config hash");
        SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=research_lab_tech6 case=%s outcome=passed mod=%s difficulty=%s",
                which.c_str(), mod, playerClass);
        return;
    }
    auto pair = [&](const std::string& controller) {
        const auto off = progression(mod, controller.c_str(), false);
        const auto on = progression(mod, controller.c_str(), true);
        require(off != on, "ResearchLabProgression switch is absent from the effective config hash");
    };
    pair(playerClass);
    const std::string base = playerClass;
    require(base.rfind("qBot", 0) == 0, "Lab fixture needs a registered QuantBot difficulty");
    pair("qBotSupport" + base.substr(4));
    paymentAccounting(mod, playerClass, false);
    paymentAccounting(mod, playerClass, true);
    // Defend is a real fifth difficulty, not a role or a renamed Hard bot.
    // Once per mod is sufficient; Builder variants above cover every CLI tier.
    if (base == "qBotHard") {
        pair("qBotDefend");
        pair("qBotSupportDefend");
        negative(mod, playerClass, Control::RuleOff, "research_rule_disabled");
        negative(mod, playerClass, Control::MissingYard, "construction_yard_unavailable");
        negative(mod, playerClass, Control::NoCash, "insufficient_cash");
        negative(mod, playerClass, Control::ExistingLab, "existing_lab_no_duplicate");
    }
    SDL_Log("CAMPAIGN_BALANCE_RESULT: probe=research_lab_ai outcome=passed mod=%s difficulty=%s "
            "full_build=1 human_legality=1 paid_lab=1 normal_research_completion=1 hashed_off_on=1 builder=1",
            mod, playerClass);
}
