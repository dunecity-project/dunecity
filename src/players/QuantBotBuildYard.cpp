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

// QuantBot build pass: a construction yard's turn. The legacy campaign rebuild list or the
// rule-ordered custom selection, then ordering, foundations and placement.

#include "QuantBotInternal.h"
#include <cstdlib>
#include <players/QuantBotBuildPass.h>
#include <players/CityLessonsPolicy.h>
#include <structures/Airport.h>
#include <dunecity/CityAircraftPolicy.h>
#include <dunecity/RefineryPlacement.h>
#include <string_view>

using QuantBotInternal::cityRoadImpact;
using QuantBotInternal::wouldLandlockNeighbouringZone;

namespace {
// Check the real build-list gates while allowing only this missing prerequisite.
bool prerequisiteBlocksBuild(const BuilderBase* builder, Uint32 goal, Uint32 prerequisite) {
    if (!builder || !builder->getOwner() || !currentGame || goal >= Num_ItemID) return false;
    const int technology = ModManager::instance().isTornieFamilyContentActive()
        ? builder->getTechnologyHouseID() : builder->getOriginalHouseID();
    const auto& data = currentGame->objectData.data[goal][technology];
    if (prerequisite >= data.prerequisiteStructuresSet.size()
        || !data.enabled || data.builder != static_cast<int>(builder->getItemID())
        || data.techLevel > builder->getOwner()->getTechLevel()
        || data.upgradeLevel > builder->getCurrentUpgradeLevel()
        || !data.prerequisiteStructuresSet[prerequisite]
        || builder->getOwner()->getNumItems(prerequisite) > 0) return false;
    for (int item = ItemID_FirstID; item < std::min<int>(Num_ItemID, data.prerequisiteStructuresSet.size()); ++item) {
        if (item != static_cast<int>(prerequisite) && isStructure(item)
            && data.prerequisiteStructuresSet[item] && builder->getOwner()->getNumItems(item) <= 0) return false;
    }
    return true;
}
} // namespace

void QuantBot::buildConstructionYard(BuildPass& pass, BuilderTurn& turn) {
    YardTurn yardTurn;
    yardTurn.pConstYard = static_cast<const ConstructionYard*>(turn.pBuilder);

    planYardLanes(pass, turn, yardTurn);

    // Each yard owns its concrete/structure placement sequence. Sharing
    // a single FIFO lets the faster yard consume the other's locations.
    planningBuilder = turn.pBuilder->getObjectID();
    clearPlacementCache(false,true);
    yardTurn.placeLocations = &builderPlaceLocations[turn.pBuilder->getObjectID()];
    if (turn.pBuilder->getProductionQueueSize() == 0) yardTurn.placeLocations->clear();
    traceYardStatus(pass, turn, yardTurn);

    // AiPlanBuilding: a yard holding only its plans plans its next building while the first is built.
    if (!turn.pBuilder->isUpgrading() && getHouse()->getCredits() >= 100
        && (turn.pBuilder->getProductionQueueSize() < yardOrderSlots(turn.pBuilder)) && turn.pBuilder->getBuildListSize()) {
        // Campaign Build order, iterate through the buildings, if the number that exist
        // is less than the number that should exist, then build the one that is missing

        // City campaigns need the same economy/civic planner as
        // city custom games. The classic rebuild list puts zones
        // behind upgrades and defences and can starve them forever.
        if (!pass.citySimEnabled && gameMode == GameMode::Campaign && difficulty != Difficulty::Brutal) {
            if (buildCampaignYard(pass, turn, yardTurn)) return;
        }
        else {
            if (buildCustomYard(pass, turn, yardTurn)) return;
        }
    }

    if (placeYardStructure(pass, turn, yardTurn)) return;

    // Pre-plan queue=0 often means a yard is about to receive
    // an order, not that it stayed idle. Record the outcome too.
    if (pass.emitStatsLog && AITelemetry::log().enabled()) {
        const char* result = turn.pBuilder->isUpgrading() ? "upgrading"
            : turn.pBuilder->getProductionQueueSize() > 0 ? "queued"
            : getHouse()->getCredits() <= 100 ? "insufficient_cash"
            : turn.pBuilder->getBuildListSize() == 0 ? "no_build_options"
            : "empty_after_planning";
        traceDecision("yard_planning_result", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("result", result)
            .set("queue", turn.pBuilder->getProductionQueueSize())
            .set("upgrading", turn.pBuilder->isUpgrading()).set("hold", turn.pBuilder->isOnHold())
            .set("state", decisionState(pass)));
    }
}

void QuantBot::planYardLanes(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // Compare the funded next-wave mix with fielded AND queued units.
    // Cash targets must not hide a heavy-unit production bottleneck.
    const int fundedArmy = pass.vehiclePlanValue;
    int heavyValue = 0;
    for (size_t slot = 0; slot < UnitMixPolicy::kOrnithopterSlot; ++slot) heavyValue += int(mixSlotValue(pass, slot));
    if (ModManager::instance().isTornieFamilyContentActive())
        heavyValue += pass.itemCount[Unit_TameSandworm] * data[Unit_TameSandworm][houseID].price;
    yardTurn.heavyDeficit = std::max(0,
        (fundedArmy * (pass.tankPercent + pass.siegePercent + pass.launcherPercent + pass.specialPercent)).lround() - heavyValue);
    yardTurn.lightDeficit = std::max<int64_t>(0,int64_t(fundedArmy)*pass.lightVehicleBps/10000-pass.lightVehicleValue);
    yardTurn.lightBacklog = !getHouse()->isGroundUnitLimitReached()
        && QuantBotBuildPolicy::needsProductionLane(getHouse()->getNumItems(Structure_LightFactory),
            pass.itemCount[Structure_LightFactory],pass.activeLightFactoryCount,yardTurn.lightDeficit,
            pass.money,pass.economyReserve,data[Structure_LightFactory][houseID].price);
    yardTurn.airDeficit = std::max(0, (fundedArmy * pass.ornithopterPercent).lround()
        - int(mixSlotValue(pass, UnitMixPolicy::kOrnithopterSlot)));
    yardTurn.heavyBacklog = !getHouse()->isGroundUnitLimitReached()
        && QuantBotBuildPolicy::needsProductionLane(getHouse()->getNumItems(Structure_HeavyFactory),
            pass.itemCount[Structure_HeavyFactory], pass.activeHeavyFactoryCount, yardTurn.heavyDeficit,
            pass.money, pass.economyReserve, data[Structure_HeavyFactory][houseID].price);
    // InfantryLanes (docs/infantry-squads.md): another Barracks or WOR by the same lane rule.
    yardTurn.infantryBacklog = infantryLaneBacklog(pass, yardTurn.infantryLaneProducer);
    yardTurn.airBacklog = QuantBotBuildPolicy::needsAirProductionLane(
        getHouse()->getNumItems(Structure_HighTechFactory), pass.itemCount[Structure_HighTechFactory],
        pass.activeHighTechFactoryCount, pass.ornithopterCapableFactoryCount, yardTurn.airDeficit,
        pass.money, pass.economyReserve, data[Structure_HighTechFactory][houseID].price,
        data[Unit_Ornithopter][houseID].price, pass.militaryBudget-pass.militaryValue,
        getHouse()->isAirUnitLimitReached());
}

void QuantBot::traceYardStatus(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    if (pass.emitStatsLog) {
        logDebug("PRODUCTION: CY=%u upgrading=%d queue=%d hold=%d credits=%d buildList=%d R/C/I=%d/%d/%d reserve=%u/%d",
            turn.pBuilder->getObjectID(), turn.pBuilder->isUpgrading(), turn.pBuilder->getProductionQueueSize(),
            turn.pBuilder->isOnHold(), pass.money, turn.pBuilder->getBuildListSize(),
            pass.itemCount[Structure_ZoneResidential], pass.itemCount[Structure_ZoneCommercial],
            pass.itemCount[Structure_ZoneIndustrial], pass.strategicReserveItem, pass.strategicReserveCost);
        auto* balanceCity = currentGame ? currentGame->getCitySimulation() : nullptr;
        const int taxIncome = pass.citySimEnabled
            ? DuneCity::annualPerMinute(DuneCity::computeAnnualTaxRevenue(pass.ownTaxBaseEighths, balanceCity ? balanceCity->getCityTax(getHouse()->getHouseID()) : DuneCity::kDefaultCityTaxRate, pass.ownAvgLandValue)) / 60 : 0;
        int factoryTarget = QuantBotBuildPolicy::desiredHeavyFactories(pass.citySimEnabled, taxIncome, pass.money, getHouse()->getNumItems(Structure_HeavyFactory), pass.activeHeavyFactoryCount, recentFactoryLossCount());
        if (pass.vanillaEconomy) factoryTarget = DuneCity::vanillaFactoryTarget(factoryTarget, getAIHarvesterCount(), pass.money);
        const int tech = currentGame ? getHouse()->getTechLevel() : 8;
        const bool policyPrerequisites = pass.citySimEnabled || pass.vanillaEconomy || tech <= 4
            || (pass.itemCount[Structure_RepairYard] > 0 && (tech <= 6 || pass.itemCount[Structure_IX] > 0));
        const char* factoryReason = !campaignAvailableToBuild(turn.pBuilder,Structure_HeavyFactory) ? "unavailable"
            : pass.money <= std::max(2000, pass.economyReserve + data[Structure_HeavyFactory][houseID].price) ? "cash-reserve"
            : pass.militaryValue >= pass.militaryBudget ? "military-limit"
            : getHouse()->isGroundUnitLimitReached() ? "unit-limit"
            : yardTurn.heavyBacklog && pass.itemCount[Structure_HeavyFactory] < 24 ? "funded-unit-backlog"
            : pass.itemCount[Structure_HeavyFactory] >= factoryTarget ? "target-met"
            : !policyPrerequisites ? "tech-policy" : "expansion-due";
        traceDecision("builder_status", AITelemetry::Record().set("builder", turn.pBuilder->getObjectID())
            .set("queue", turn.pBuilder->getProductionQueueSize()).set("hold", turn.pBuilder->isOnHold())
            .set("upgrading", turn.pBuilder->isUpgrading()).set("heavy_target", factoryTarget)
            .set("heavy_reason", factoryReason).set("heavy_busy", pass.activeHeavyFactoryCount)
            .set("heavy_deficit", yardTurn.heavyDeficit).set("air_deficit", yardTurn.airDeficit)
            .set("heavy_backlog", yardTurn.heavyBacklog).set("air_backlog", yardTurn.airBacklog)
            .set("light_backlog",yardTurn.lightBacklog).set("light_busy",pass.activeLightFactoryCount).set("light_deficit",yardTurn.lightDeficit)
            .set("high_tech_busy", pass.activeHighTechFactoryCount)
            .set("high_tech_air_capable", pass.ornithopterCapableFactoryCount)
            .set("air_army_room", pass.militaryBudget-pass.militaryValue)
            .set("high_tech_building_ornithopters", pass.ornithopterFactoryCount)
            .set("heavy_economy_target", pass.vanillaEconomy ? std::max(1, getAIHarvesterCount() / 3) : 0)
            .set("heavy_cash_target", pass.vanillaEconomy ? 1 + std::max(0, pass.money - 10000) / 4000 : 0)
            .set("heavy_opening_target", pass.vanillaEconomy ? std::min(factoryTarget, 2 * std::clamp(pass.itemCount[Structure_ConstructionYard], 1, 8)) : 0)
            .set("heavy_losses_2min", recentFactoryLossCount())
            .set("repair_busy", pass.observedBusyRepairBays).set("repair_target",pass.repairTarget)
            .set("state", decisionState(pass)));
        logDebug("BUILD-BALANCE: CY=%u HF=%d queued=%d busy=%d target=%d reason=%s RY=%d queued=%d busy=%d cap=%d taxPerSec=%d power=%d/%d",
            turn.pBuilder->getObjectID(), getHouse()->getNumItems(Structure_HeavyFactory),
            pass.itemCount[Structure_HeavyFactory] - getHouse()->getNumItems(Structure_HeavyFactory),
            pass.activeHeavyFactoryCount, factoryTarget, factoryReason,
            getHouse()->getNumItems(Structure_RepairYard),
            pass.itemCount[Structure_RepairYard] - getHouse()->getNumItems(Structure_RepairYard),
            pass.activeRepairYardCount, pass.repairTarget,
            taxIncome, getHouse()->getProducedPower(), getHouse()->getPowerRequirement());
    }
}

bool QuantBot::buildCampaignYard(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    //logDebug("GameMode Campaign.. ");

    const Uint32 storage = storageExpansionItem(pass,turn.pBuilder);
    if (storage!=NONE_ID && getHouse()->hasPower()
        && findPlaceLocation(storage).isValid()
        && queueFoundedStructure(pass,turn,storage,__LINE__,
            botConfig().force.storageCapacity ? "storage_capacity" : "spice_storage_priority")) {
        ++pass.itemCount[storage];
        if (storage==Structure_Doublefinery) pass.itemCount[Structure_Refinery]+=2;
        else if (storage==Structure_Worfinery) ++pass.itemCount[Structure_Refinery];
        return true;
    }

    const int lastStructure = ModManager::instance().isTornieFamilyContentActive() ? ItemID_LastID : Structure_LastID;
    for (int i = Structure_FirstID; i <= lastStructure; i++) {
        // The option's lab policy owns its reserve and rebuilding, not the
        // authored-structure loop (which would bypass the hashed switch).
        if (i == Structure_ResearchLab) continue;
        const Uint32 rebuildItem = i == Structure_Slowpost ? Uint32(Structure_Scoutpost) : Uint32(i);
        if (isStructure(i) && pass.itemCount[i] < initialItemCount[i]
            && (i != Structure_Slowpost || pass.itemCount[Structure_Scoutpost] == 0)
            && campaignAvailableToBuild(turn.pBuilder,rebuildItem)
            && findPlaceLocation(rebuildItem).isValid()
            && !turn.pBuilder->isUpgrading()
            && turn.pBuilder->getProductionQueueSize() < 1) {

            if (queueCampaignWindtrap(pass, turn, std::max(0,data[rebuildItem][houseID].power))) break;
            logDebug("***CampAI Build itemID: %o structure count: %o, initial count: %o", i, pass.itemCount[i], initialItemCount[i]);
            if (queueFoundedStructure(pass, turn, rebuildItem, __LINE__)) {
                ++pass.itemCount[rebuildItem];
                if (i == Structure_Doublefinery) pass.itemCount[Structure_Refinery] += 2;
                else if (i == Structure_Worfinery) ++pass.itemCount[Structure_Refinery];
            }
        }
    }

    if (buildResearchLab(pass,turn)) return true;

    // If Campaign AI can't build military, let it build up its cash reserves and defenses

    if (turn.pStructure->getHealth() < turn.pStructure->getMaxHealth()) {
        doRepair(turn.pBuilder);
        int health = turn.pStructure->getHealth().lround();
        int maxHealth = turn.pStructure->getMaxHealth();
        logDebug("PRODUCTION: Repairing CY, health: %d/%d", health, maxHealth);
    }
    else if (turn.pBuilder->getCurrentUpgradeLevel() < turn.pBuilder->getMaxUpgradeLevel()
        && !turn.pBuilder->isUpgrading()
        && pass.itemCount[Unit_Harvester] >= harvesterLimit
        && pass.money > 1500 && campaignYardUpgradeReady(pass, turn.pBuilder)) {  // Don't upgrade if low on money (need money for structures/units)

        upgradeWithLogging(pass, turn, __LINE__);
        logDebug("PRODUCTION: Upgrading CY to level %d, credits: %d", turn.pBuilder->getCurrentUpgradeLevel() + 1, pass.money);
    }
    else if ((!getHouse()->hasPower())
        && turn.pBuilder->getProductionQueueSize() == 0) {
        // Prefer nuclear plant over windtrap
        if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
            && findPlaceLocation(Structure_NuclearPlant).isValid()) {
            if (queueFoundedStructure(pass, turn, Structure_NuclearPlant, __LINE__))
                pass.itemCount[Structure_NuclearPlant]++;
            logDebug("***CampAI Build Nuclear Plant: power %d/%d", getHouse()->getProducedPower(), getHouse()->getPowerRequirement());
        } else if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))
            && findPlaceLocation(Structure_WindTrap).isValid()) {
            if (queueFoundedStructure(pass, turn, Structure_WindTrap, __LINE__)) pass.itemCount[Structure_WindTrap]++;
            logDebug("***CampAI Build windtrap: power %d/%d", getHouse()->getProducedPower(), getHouse()->getPowerRequirement());
        }
    }
    // Legacy campaign reconstruction shares the economic
    // generation gate: Vanilla's hasPower() above never
    // reports the raw shortage that degrades the base.
    else if (const Uint32 generator = economicGenerator(pass, turn); generator != NONE_ID) {
        if (queueFoundedStructure(pass, turn, generator, __LINE__, "power_investment"))
            ++pass.itemCount[generator];
    }
    else if (pass.money > 3000
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && turn.pBuilder->getProductionQueueSize() == 0
        && (pass.itemCount[Structure_RocketTurret] <
            (pass.itemCount[Structure_Silo] + pass.itemCount[Structure_Refinery]) * 2)
        && findEffectiveTurretPlaceLocation(Structure_RocketTurret).isValid()) {

        if (queueFoundedStructure(pass, turn, Structure_RocketTurret, __LINE__)) pass.itemCount[Structure_RocketTurret]++;

        logDebug("***CampAI Build A new Rocket turret increasing count to: %d", pass.itemCount[Structure_RocketTurret]);
    }
    // City zone structures for campaign AI — pick by live demand AND ratio.
    else if (currentGame && currentGame->isCitySimEnabled()
        && pass.money > 200
        && turn.pBuilder->getProductionQueueSize() == 0
        && pass.itemCount[Structure_WindTrap] > 0) {
        const int resCount = pass.itemCount[Structure_ZoneResidential];
        const int comCount = pass.itemCount[Structure_ZoneCommercial];
        const int indCount = pass.itemCount[Structure_ZoneIndustrial];
        const Uint32 zoneID = chooseCityZone(pass, turn.pBuilder, false);

        if (zoneID != NONE_ID && campaignAvailableToBuild(turn.pBuilder,zoneID)
            && findPlaceLocation(zoneID, cityPlacementPurpose(pass, zoneID)).isValid()) {
            if (queueFoundedStructure(pass, turn, zoneID, __LINE__)) pass.itemCount[zoneID]++;
            logDebug("***CampAI CITY-ZONE: Building %s (R:%d C:%d I:%d valves=R%+d C%+d I%+d)",
                getItemNameByID(zoneID).c_str(), resCount, comCount, indCount,
                pass.ownResValve, pass.ownComValve, pass.ownIndValve);
        }
    }

    // MULTIPLAYER FIX: Use deterministic timer instead of random
    buildTimer = 5 + (getHouse()->getHouseID() % 10);  // 5-14 cycles
    return false;
}

bool QuantBot::buildCustomYard(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    startYardSelection(pass, turn, yardTurn);
    // CampaignHelperBeeline (default off): the opening ladder's next step owns this yard; every
    // later selector is skipped and vetYardChoice drops anything else.
    if (pass.campaignHelperBeeline) chooseYardHelperBeeline(pass, turn, yardTurn);
    Uint32 admittedItem = NONE_ID;
    auto releaseUnfundedChoice = [&]() {
        const Uint32 item = yardTurn.itemID;
        // The turret arm replaces native early buying too, not merely an extra minimum.
        // A refused turret yields the slot to power/civics/zoning rather than pinning the yard.
        if ((pass.economyFirstActive || (cityLessons.economyFirstStoodDown
            && economyFirstEnabled() && pass.citySimEnabled && gameMode==GameMode::Custom))
            && getGameCycleCount()<MILLI2CYCLES(31*60000) && economyFirstTurretsEnabled() && item==Structure_RocketTurret
            && cityLessons.economyFirstTurretOrders >= CityLessonsPolicy::economyFirstTurretTarget(
                getGameCycleCount(), MILLI2CYCLES(60000))) {
            if (pass.emitStatsLog)
                SDL_Log("ECONOMY_FIRST: house=%d event=turret_paced spent=%d allowance=%d cycle=%u",
                    getHouse()->getHouseID(), cityLessons.economyFirstTurretOrders,
                    CityLessonsPolicy::economyFirstTurretTarget(getGameCycleCount(), MILLI2CYCLES(60000)), getGameCycleCount());
            yardTurn.itemID=NONE_ID;yardTurn.crimeServiceSite=Coord::Invalid();
            yardTurn.skipRemainingStructureLogic=yardTurn.serviceSavingHold=false;
            turn.installmentProject=NONE_ID;turn.installmentProjectStartBudget=0;
            return;
        }
        const bool incomeGate = pass.techIncomeLevel > 0 || pass.cityTechRefineries > 0;
        if ((!pass.techSavings && !incomeGate && !pass.rushUpgradeDelay && !pass.rushTransportDelay
                && pass.vanillaPlan == QuantBotVanillaPolicy::Plan::None)
            || item == NONE_ID || item == admittedItem
            || turn.pBuilder->isUpgrading() || turn.pBuilder->getProductionQueueSize() > 0) return;
        const bool boomAdmitted = vanillaBoomAdmits(pass, item);
        if (boomAdmitted && ((!pass.techSavings && !incomeGate) || spendingEmergency(pass, item))) {
            admittedItem = item;
            return;
        }
        const Coord site = yardTurn.crimeServiceSite.isValid() ? yardTurn.crimeServiceSite
            : item == Structure_RocketTurret || item == Structure_GunTurret
                ? findEffectiveTurretPlaceLocation(item) : findPlaceLocation(item);
        int cost = purchasePrice(turn.pBuilder, item);
        if (site.isValid())
            for (const auto& slab : foundationPlan(turn.pBuilder, item, site).orders)
                cost += purchasePrice(turn.pBuilder, slab.item);
        if (boomAdmitted && spendingAdmits(pass, item, cost)) {
            admittedItem = item;
            return;
        }
        // A rejected technology project does not own this yard's remaining
        // selectors; another admitted project may use the slot.
        if (capitalPending(pass)
            && pass.capitalCandidates[pass.capitalChoice].builder == turn.pBuilder->getObjectID()
            && pass.capitalCandidates[pass.capitalChoice].item == item) {
            pass.capitalChoice = -1;
            pass.protectionCapital = pass.cityGrowthProtected = false;
            yardTurn.higherPriorityCapital = false;
        }
        yardTurn.itemID = NONE_ID;
        yardTurn.structureRule = boomAdmitted ? "technology_plan_hold" : "vanilla_boom_hold";
        yardTurn.crimeServiceSite = Coord::Invalid();
        yardTurn.unfundedHold = costlyEconomy();
        yardTurn.skipRemainingStructureLogic = yardTurn.serviceSavingHold = false;
        turn.installmentProject = NONE_ID;
        turn.installmentProjectStartBudget = 0;
    };
    chooseYardOrnithopterDefence(pass, turn, yardTurn);
    if (pass.itemCount[Structure_HeavyFactory] == 0) chooseYardCostlyOpening(pass, turn, yardTurn);
    chooseYardAirDefence(pass, turn, yardTurn);
    releaseUnfundedChoice();
    chooseYardEssentials(pass, turn, yardTurn);
    releaseUnfundedChoice();
    chooseYardCostlyOpening(pass, turn, yardTurn);
    if (pass.vanillaCoreDefence.active) {
        // VanillaCoreDefence (default off): live-threat cover after power recovery and
        // the essentials, ahead of optional growth. Off or out of scope it never runs.
        chooseYardVanillaCoreDefence(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (pass.turretClusterReserve > 0) {
        // TurretClusters (default off): clustered core turrets while outnumbered.
        chooseYardTurretCluster(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (airportGuardPlan.active) {
        // AirportTurrets (default off): a ring of Rocket Turrets round every own Airport.
        chooseYardAirportTurrets(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (turretFrontPlan.active) {
        // FrontTurrets / TurretCreep / AdvancingTurrets (default off): a turret at the front.
        chooseYardTurretFront(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (beachheadPlan_.active) {
        // InfantryBeachhead (default off): Rocket Turrets, then zones, on a formation held through a capture.
        chooseYardInfantryBeachhead(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (extraAirportPlan.active) {
        // ExtraAirports (default off): another Airport while its free planes would repay it.
        chooseYardExtraAirport(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (airRaidPlan.active) {
        // AirRaidTurrets (default on): while city airplanes bomb the house, Rocket Turrets
        // spread through its city. Never set unless a bomb landed in the last three minutes.
        chooseYardAirRaidDefence(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if ((pass.economyFirstActive || (cityLessons.economyFirstStoodDown
            && economyFirstEnabled() && pass.citySimEnabled && gameMode==GameMode::Custom))
            && getGameCycleCount()<MILLI2CYCLES(31*60000) && economyFirstTurretsEnabled()
        && (yardTurn.itemID==NONE_ID || (pass.itemCount[Structure_ConstructionYard]>1 && DuneCity::isCityZoneStructure(yardTurn.itemID)))
        && !yardTurn.skipRemainingStructureLogic
        && cityLessons.economyFirstTurretOrders < CityLessonsPolicy::economyFirstTurretTarget(
            getGameCycleCount(), MILLI2CYCLES(60000))
        && campaignAvailableToBuild(turn.pBuilder, Structure_RocketTurret)
        && hasPowerBufferForTurret(pass)) {
        yardTurn.itemID = Structure_RocketTurret;
        yardTurn.crimeServiceSite = Coord::Invalid();
        yardTurn.structureRule = "economy_first_turret";
        releaseUnfundedChoice();
    }
    // HousingDemandGrowth: the housing lot that took the capital turn is zoned before the
    // economy project's saving can hold the yard.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && capitalPending(pass)
        && std::string_view(pass.capitalCandidates[pass.capitalChoice].reason) == "housing_demand_growth"
        && campaignAvailableToBuild(turn.pBuilder, Structure_ZoneResidential)
        && findPlaceLocation(Structure_ZoneResidential).isValid()) {
        yardTurn.itemID = Structure_ZoneResidential;
        yardTurn.structureRule = "housing_demand_growth";
        yardTurn.skipRemainingStructureLogic = true;
    }
    if (pass.economyProject != NONE_ID) {
        // NuclearConsolidation / PalaceDistricts (default off): the city economy project.
        chooseYardEconomyProject(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (botConfig().force.parkDistricts) {
        // ParkDistricts (default off): a 10-credit Micropolis park where it raises our R/C land value.
        chooseYardParkDistrict(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    if (botConfig().force.roadLaneParks || botConfig().force.lotParks || botConfig().force.pollutionRelocation) {
        // City redevelopment for land value (default off; QuantBotRedevelop.cpp).
        chooseYardRedevelopment(pass, turn, yardTurn);
        releaseUnfundedChoice();
    }
    // Duel plans spend the opening grant differently, after real power/air
    // emergencies but before optional city growth, imports and repair support.
    const int duelPlan = duelOpeningPlan();
    const bool mcvOpeningFactory = botConfig().force.rushMcvArmySpending && mcvRushStart() && customWave.launched == 0;
    if ((duelPlan || mcvOpeningFactory) && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && getAIRefineryBays() > 0) {
        const int house = getHouse()->getHouseID();
        const auto& data = currentGame->objectData.data;
        Uint32 goal = NONE_ID;
        if (!mcvOpeningFactory && duelPlan == 1 && pass.itemCount[Structure_Refinery] < 2) {
            const int cost = buildingCapitalCost(pass, Structure_Refinery);
            const int share = duelReachableSpiceShare(turn.pBuilder);
            // Two processing bays must each have at least two purchase prices
            // of reachable spice left; no expansion on an empty/stranded field.
            if (cost > 0 && int64_t(share) >= int64_t(cost) * 4) goal = Structure_Refinery;
            traceDecision("duel_opening_spice", AITelemetry::Record()
                .set("share", share).set("price", cost).set("goal", goal == Structure_Refinery ? 2 : 1));
        } else if ((duelPlan == 2 || mcvOpeningFactory) && pass.itemCount[Structure_LightFactory] == 0) {
            goal = Structure_LightFactory;
        } else if (duelPlan == 3 && pass.itemCount[Structure_HeavyFactory] == 0) {
            goal = Structure_HeavyFactory;
        }
        if (goal != NONE_ID && data[goal][house].enabled
            && data[goal][house].techLevel <= getHouse()->getTechLevel()) {
            Uint32 step = goal;
            for (int depth = 0; step != NONE_ID && depth < Structure_LastID; ++depth) {
                if (pass.itemCount[step] > 0) break;
                if (campaignAvailableToBuild(turn.pBuilder, step)) {
                    if (findPlaceLocation(step).isValid()) {
                        yardTurn.skipRemainingStructureLogic = true;
                        yardTurn.serviceSavingHold = pass.money < buildingCapitalCost(pass, step);
                        yardTurn.itemID = yardTurn.serviceSavingHold ? NONE_ID : step;
                        yardTurn.structureRule = yardTurn.serviceSavingHold ? "save_duel_opening" : "duel_opening";
                        traceDecision("duel_opening", AITelemetry::Record()
                            .set("plan", duelPlan).set("goal", int(goal)).set("step", int(step))
                            .set("funded", !yardTurn.serviceSavingHold));
                    }
                    break;
                }
                Uint32 prerequisite = NONE_ID;
                for (int i = Structure_FirstID; i <= Structure_LastID; ++i)
                    if (data[step][house].prerequisiteStructuresSet[i] && getHouse()->getNumItems(i) == 0) {
                        prerequisite = i;
                        break;
                    }
                step = prerequisite;
            }
        }
    }
    if (pass.vanillaBoomArmy) {
        // Conversion keeps actual power/defence recovery and the planner's
        // one required prerequisite. Do not re-enter the native growth ladder.
        if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
            && pass.protectionCapital && capitalPending(pass)
            && pass.capitalCandidates[pass.capitalChoice].builder == turn.pBuilder->getObjectID()
            && (vanillaBoomAdmits(pass, pass.capitalCandidates[pass.capitalChoice].item)
                || (pass.capitalCandidates[pass.capitalChoice].urgent
                    && (pass.defendingEconomy || pass.airEngaged || pass.groundThreatAsset.isValid())
                    && vanillaBoomUpgradeAdmitted(pass, turn.pBuilder))))
            chooseYardCityFoundations(pass, turn, yardTurn);
        const Uint32 required = pass.vanillaBoomRequiredItem;
        if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
            && !turn.pBuilder->isUpgrading() && required != NONE_ID
            && vanillaBoomAdmits(pass, required) && campaignAvailableToBuild(turn.pBuilder, required)) {
            yardTurn.itemID = required;
            yardTurn.structureRule = "vanilla_boom_required";
        }
        yardTurn.skipRemainingStructureLogic = true;
        vetYardChoice(pass, turn, yardTurn);
        return placeYardChoice(pass, turn, yardTurn);
    }
    // CampaignHelperFactoryFirst (default off, docs/campaign-support-research.md): a support
    // house below its army floor, with two refineries, walks to its first Heavy Factory before
    // field outposts, the Starport ladder (third/fourth refinery, port, repair) and the
    // campaign repair walk can take the yard. Saving holds the yard; a pending step waits.
    if (pass.campaignHelperFactoryFirst
        && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic) {
        const int house = getHouse()->getHouseID();
        const auto& data = currentGame->objectData.data;
        Uint32 step = Structure_HeavyFactory;
        for (int depth = 0; step != NONE_ID && depth < Structure_LastID; ++depth) {
            if (pass.itemCount[step] > 0) {
                yardTurn.skipRemainingStructureLogic = true;
                yardTurn.structureRule = "helper_factory_first_pending";
                break;
            }
            if (campaignAvailableToBuild(turn.pBuilder, step)) {
                if (findPlaceLocation(step).isValid()) {
                    yardTurn.skipRemainingStructureLogic = true;
                    yardTurn.itemID = pass.money >= buildingCapitalCost(pass, step) ? step : NONE_ID;
                    yardTurn.serviceSavingHold = yardTurn.itemID == NONE_ID;
                    yardTurn.structureRule = yardTurn.itemID == NONE_ID
                        ? "save_helper_factory_first" : "helper_factory_first";
                }
                break;
            }
            Uint32 prerequisite = NONE_ID;
            for (int item = Structure_FirstID; item <= Structure_LastID; ++item)
                if (data[step][house].prerequisiteStructuresSet[item]
                    && getHouse()->getNumItems(item) == 0) { prerequisite = item; break; }
            step = prerequisite;
        }
    }
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && getHouse()->hasPower()) {
        const Uint32 item = fieldExpansion.guard.isValid() ? Uint32(Structure_GunTurret)
            : fieldExpansion.refinery.isValid() ? Uint32(Structure_Refinery) : Uint32(NONE_ID);
        const Coord site = item == Structure_GunTurret ? fieldExpansion.guard : fieldExpansion.refinery;
        if (item != NONE_ID && campaignAvailableToBuild(turn.pBuilder,item)
            && pass.money >= purchasePrice(turn.pBuilder,item) + 1000
            && spendingAdmits(pass,item,purchasePrice(turn.pBuilder,item))) {
            yardTurn.itemID = item;
            yardTurn.crimeServiceSite = site;
            yardTurn.structureRule = "spice_field_outpost";
            yardTurn.skipRemainingStructureLogic = true;
            // Subsequent yards must not reserve a second order for this site.
            if (item == Structure_GunTurret) fieldExpansion.guard = Coord::Invalid();
            else fieldExpansion.refinery = Coord::Invalid();
        }
    }
    // Existing processing capacity lost in a raid is recovery, not another
    // optional refinery expansion behind factory/Starport prerequisites.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic) {
        const int replacement = campaignRefineryReplacementCost(pass);
        if (replacement > 0 && campaignAvailableToBuild(turn.pBuilder, Structure_Refinery)
            && findPlaceLocation(Structure_Refinery).isValid()) {
            yardTurn.skipRemainingStructureLogic = true;
            yardTurn.itemID = pass.money >= replacement ? Structure_Refinery : NONE_ID;
            yardTurn.serviceSavingHold = yardTurn.itemID == NONE_ID;
            yardTurn.structureRule = yardTurn.itemID == NONE_ID
                ? "save_campaign_refinery_replacement" : "campaign_refinery_replacement";
        }
    }
    // A campaign's small starting army needs replacements before the
    // economy can compound. The normal refinery/starport ladders otherwise
    // consume every opening order, including on missions with no factory.
    if (botConfig().force.campaignMilitaryOpening && !pass.citySimEnabled
        && campaignPolicyApplies() && isAlliedWithHuman()
        && !builderOnly() && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_Refinery] > 0
        && pass.itemCount[Structure_LightFactory] == 0 && pass.itemCount[Structure_HeavyFactory] == 0
        && pass.itemCount[Structure_Barracks] == 0 && pass.itemCount[Structure_WOR] == 0
        // CampaignHelperOpeningRefineries (default 6): the opening refineries come first.
        && !(pass.campaignHelperOpeningRefineries > 0 && getHouse()->getNumItems(Structure_StarPort) == 0
            && pass.itemCount[Structure_Refinery] < pass.campaignHelperOpeningRefineries)) {
        const int house = getHouse()->getHouseID();
        const auto& data = currentGame->objectData.data;
        for (Uint32 producer : {Structure_LightFactory, Structure_Barracks, Structure_WOR}) {
            const auto& spec = data[producer][house];
            if (!spec.enabled || spec.builder != int(turn.pBuilder->getItemID())
                || spec.techLevel > getHouse()->getTechLevel()) continue;
            if (producer == Structure_LightFactory && botConfig().force.campaignFundedLightOpening) {
                // A paid-for empty factory is not a replacement army. Leave the
                // yard to its normal economy until a legal first vehicle fits
                // beside the cash that its producer would have to protect.
                int protectedCash = pass.campaignThreatProduction ? 0
                    : std::max({pass.strategicReserveCost, pass.economyReserve,
                        pass.civicReserveCost, harvesterInvestmentReserve(pass),
                        capitalReserve(pass, NONE_ID)});
                if (turn.campaignLightWorkingCash)
                    protectedCash = std::max(pass.strategicReserveCost, pass.civicReserveCost);
                if (!pass.campaignThreatProduction && openingWorkersNeeded(pass))
                    protectedCash = std::max(protectedCash, data[Unit_Harvester][house].price);
                if (!pass.campaignThreatProduction && needsFirstTransport(pass))
                    protectedCash = std::max(protectedCash, data[Unit_Carryall][house].price);
                // The idle-cash experiment changes first-factory admission,
                // not unit prices, composition or existing queue commitments.
                if (botConfig().force.campaignIdleCashFactory && lastCalculatedSpice > 0
                    && pass.money >= botConfig().force.campaignIdleCashFactoryCredits)
                    protectedCash = 0;
                const int factoryCost = buildingCapitalCost(pass, producer);
                const int entryCash = turn.campaignLightWorkingCash ? 1 : 701;
                bool fundedUnit = false;
                for (size_t slot = UnitMixPolicy::kFirstLightSlot; slot < UnitMixPolicy::kSlots; ++slot) {
                    const auto& unit = data[kMixItems[slot]][house];
                    if (!unit.enabled || unit.builder != int(producer) || unit.upgradeLevel > 0
                        || unit.techLevel > getHouse()->getTechLevel()
                        || getHouse()->isUnitLimitReached(kMixItems[slot])
                        || int64_t(pass.militaryValue) + unit.price > pass.lightBudget) continue;
                    bool prerequisites = true;
                    for (int item = Structure_FirstID; item <= Structure_LastID; ++item)
                        if (item != int(producer) && unit.prerequisiteStructuresSet[item]
                            && getHouse()->getNumItems(item) == 0) { prerequisites = false; break; }
                    if (prerequisites && int64_t(pass.money) >= int64_t(factoryCost) + protectedCash
                            + std::max(entryCash, unit.price)) { fundedUnit = true; break; }
                }
                if (!fundedUnit) {
                    // Low-tech support already uses actual working cash. Save
                    // the complete factory/foundation/first-unit quote instead
                    // of repeatedly spending its partial runway on extra bays.
                    if (botConfig().force.campaignFactoryRunway && turn.campaignLightWorkingCash
                        && lastCalculatedSpice > 0 && campaignAvailableToBuild(turn.pBuilder, producer)
                        && findPlaceLocation(producer).isValid()) {
                        yardTurn.skipRemainingStructureLogic = true;
                        yardTurn.serviceSavingHold = true;
                        yardTurn.structureRule = "save_campaign_factory_runway";
                    }
                    break;
                }
            }
            Uint32 step = producer;
            for (int depth = 0; step != NONE_ID && depth < Structure_LastID; ++depth) {
                if (pass.itemCount[step] > 0) break;
                if (campaignAvailableToBuild(turn.pBuilder, step)) {
                    if (findPlaceLocation(step).isValid()) {
                        yardTurn.skipRemainingStructureLogic = true;
                        yardTurn.itemID = pass.money >= buildingCapitalCost(pass, step) ? step : NONE_ID;
                        yardTurn.serviceSavingHold = yardTurn.itemID == NONE_ID;
                        yardTurn.structureRule = yardTurn.itemID == NONE_ID
                            ? "save_campaign_combat_producer" : "campaign_combat_producer";
                    }
                    break;
                }
                Uint32 prerequisite = NONE_ID;
                for (int item = Structure_FirstID; item <= Structure_LastID; ++item)
                    if (data[step][house].prerequisiteStructuresSet[item]
                        && getHouse()->getNumItems(item) == 0) { prerequisite = item; break; }
                step = prerequisite;
            }
            if (yardTurn.skipRemainingStructureLogic) break;
        }
    }
    // Idle money is a production shortage. A silo would only hold more of it, and with one yard an endless
    // run of silos kept the second factory from being built.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && cashFactoryDue(pass, turn.pBuilder)) {
        yardTurn.itemID = Structure_HeavyFactory; yardTurn.structureRule = "cash_factory_expansion";
        yardTurn.skipRemainingStructureLogic = true;
    }
    // Power recovery and a present air threat keep priority. Storage consumes
    // only its own price, leaving useful army/defence/city spending available.
    if ((botConfig().force.storageCapacity || pass.techSavings)
        && yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic) {
        const Uint32 storage = storageExpansionItem(pass,turn.pBuilder);
        if (storage!=NONE_ID) {
            // Physical capacity recovery retains its ordinary priority.
            if (pass.techSavings) pass.emergencyCivic[storage] = true;
            yardTurn.itemID=storage;yardTurn.structureRule="storage_capacity";
            yardTurn.skipRemainingStructureLogic=true;
        }
    }
    if (researchRequired(pass) && pass.itemCount[Structure_ResearchLab] == 0
        && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic) {
        // Only this lab-building yard may spend the reservation. Repeatable city
        // orders and other producers still save the lab's up-front capital.
        const int researchCash = turn.reserve.reserved;
        pass.money += researchCash;
        const bool queued = buildResearchLab(pass,turn);
        pass.money -= researchCash;
        if (queued) return true;
    }
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !yardTurn.civicClaimsYard && buildTechSavings(pass, turn)) return true;
    chooseYardCityFoundations(pass, turn, yardTurn);
    releaseUnfundedChoice();
    chooseYardCoreEconomy(pass, turn, yardTurn);
    releaseUnfundedChoice();
    chooseYardCityOpening(pass, turn, yardTurn);
    releaseUnfundedChoice();
    // Advance one legal, fully funded tier when true rival armies cannot
    // threaten us. Required power, city bootstrap, first workers and transports
    // above keep their authority; no borrowed income or empty tech reservation.
    if (pass.techIncomeLevel > 0 && pass.techRivalsSafe
        && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_HeavyFactory] > 0 && !openingWorkersNeeded(pass)
        && getHouse()->hasPower()) {
        for (Uint32 item : {Structure_RepairYard, Structure_HighTechFactory, Structure_IX, Structure_Palace}) {
            if (pass.itemCount[item] > 0
                || (item == Structure_RepairYard && !repairYardAdmitted(pass))
                || !campaignAvailableToBuild(turn.pBuilder, item)) continue;
            const int cost = buildingCapitalCost(pass, item);
            if (cost <= 0 || pass.money < cost + std::max(pass.economyReserve, pass.cityWorkingReserve)
                || !incomeTechAdmits(pass, item, cost)
                || !findPlaceLocation(item).isValid()
                || ((pass.citySimEnabled || pass.powerRules) && getHouse()->getProducedPower()
                    < getHouse()->getPowerRequirement() + pass.committedPowerDemand
                        + std::max(0, currentGame->objectData.data[item][getHouse()->getHouseID()].power))) continue;
            yardTurn.itemID = item;
            yardTurn.structureRule = "income_safe_technology";
            if (AITelemetry::log().enabled())
                traceDecision("income_tech_early", AITelemetry::Record().set("item", item).set("cost", cost)
                    .set("income_per_minute", pass.techIncomePerMinute).set("level", pass.techIncomeLevel)
                    .set("own_army", pass.techOwnArmy).set("largest_rival", pass.techLargestRival));
            break;
        }
    }
    chooseYardServicesAndRefineries(pass, turn, yardTurn);
    releaseUnfundedChoice();
    // Spend the first-WOR allocation only after actual emergency choices. Its
    // reserved full price/working cash must not become another cheap growth lot.
    if (yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !yardTurn.civicClaimsYard && capitalPending(pass)) {
        const auto& capital = pass.capitalCandidates[pass.capitalChoice];
        if (std::string_view(capital.kind)=="trooper_support"
            && capital.builder==turn.pBuilder->getObjectID()) {
            yardTurn.itemID = trooperInfrastructureItem(pass, turn.pBuilder, true);
            yardTurn.structureRule = yardTurn.itemID==NONE_ID ? "save_first_wor"
                : yardTurn.itemID==Structure_WOR ? "trooper_support" : "trooper_prerequisite";
            yardTurn.skipRemainingStructureLogic = true;
        }
    }
    chooseYardProductionLanes(pass, turn, yardTurn);
    releaseUnfundedChoice();
    chooseYardMilitaryInfrastructure(pass, turn, yardTurn);
    releaseUnfundedChoice();
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && buildResearchLab(pass,turn)) return true;
    chooseYardTechAndExpansion(pass, turn, yardTurn);
    releaseUnfundedChoice();
    chooseYardCivicAndDefence(pass, turn, yardTurn);
    releaseUnfundedChoice();
    // CampaignHelperPowerPayback (default off): a yard with nothing else to build or save for.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !yardTurn.serviceSavingHold && campaignHelperPowerPaybackActive()) {
        const Uint32 generator = economicGenerator(pass, turn);
        if (generator != NONE_ID) {
            yardTurn.itemID = generator; yardTurn.structureRule = "power_payback";
        }
    }
    vetYardChoice(pass, turn, yardTurn);
    if (placeYardChoice(pass, turn, yardTurn)) return true;
    useSpareYardCapacity(pass, turn, yardTurn);
    return false;
}

void QuantBot::startYardSelection(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    // custom AI starts here:

    yardTurn.itemID = NONE_ID;
    yardTurn.structureRule = "no_eligible_structure";
    yardTurn.crimeServiceSite = Coord::Invalid();
    // Set when this yard is short of a demanded service's price and
    // the forecast can still reach it. Cheap zoning must not spend
    // that budget, or the service is never ordered at all.
    yardTurn.serviceSavingHold = false;
    yardTurn.skipRemainingStructureLogic = false;
    // Evaluated once for this yard and this pass, then used by both
    // the protected-plot guard below and the civic rule itself, so
    // the bounded site search runs once rather than per rule.
    yardTurn.civicPlan = planCivicForYard(pass, turn.pBuilder);
    yardTurn.civicClaimsYard = yardTurn.civicPlan.order != NONE_ID || yardTurn.civicPlan.upgrade;
    // Protection that the service evaluation actually found to be an
    // emergency, plus enemy aircraft already over our own buildings,
    // keep their place above required civics. Routine coverage, its
    // saving and a merely high capital score do not: that is what
    // took the yard on pass after pass while the city stayed capped.
    yardTurn.urgentProtection = pass.airEngaged
        || (capitalPending(pass) && pass.capitalCandidates[pass.capitalChoice].urgent);

    if (!botConfig().force.storageCapacity && !pass.techSavings && storageExpansionItem(pass,turn.pBuilder)!=NONE_ID
        && getHouse()->hasPower()
        && pass.money >= buildingCapitalCost(pass, Structure_Silo)
        && findPlaceLocation(Structure_Silo).isValid()) {
        yardTurn.itemID=Structure_Silo;
        yardTurn.structureRule="spice_storage_priority";
        yardTurn.skipRemainingStructureLogic=true;
    }

    // A demanded plot can be blocked by generation rather than its own
    // hundred-credit price. Its selected, bounded power project owns the
    // savings and this yard until queued; other producers keep the remainder.
    if (yardTurn.itemID==NONE_ID && capitalPending(pass) && !yardTurn.civicClaimsYard
        && std::string_view(pass.capitalCandidates[pass.capitalChoice].kind)=="city_growth_power"
        && pass.capitalCandidates[pass.capitalChoice].builder==turn.pBuilder->getObjectID()) {
        const auto& power=pass.capitalCandidates[pass.capitalChoice];
        const bool funded=pass.money>=power.price+power.foundationCost;
        yardTurn.itemID=funded ? power.item : Uint32(NONE_ID);
        yardTurn.structureRule=funded ? "city_growth_power" : "save_city_growth_power";
        yardTurn.skipRemainingStructureLogic=true;
    }

    // Honour the growth allocation in the actual yard decision,
    // not just the shared cash reserve. Previously this yard could
    // immediately spend the protected plot's budget on a service.
    // An announced growth cap outranks the protected plot: while the
    // civic is missing the valve for that plot's own demand is pinned
    // at 0, so this allocation would buy a lot that cannot develop and
    // spend the civic's down payment doing it. The civic rule below
    // owns the decision in that case.
    // A funded production backlog outranks the growth allocation (productionBeforeCityGrowth):
    // this yard falls through to the heavy/light unit backlog rules below instead of zoning.
    const bool productionLaneDue = botConfig().force.productionBeforeCityGrowth
        && (yardTurn.heavyBacklog || yardTurn.lightBacklog)
        && cityCampaignSkill(QuantBotCityCampaignSkills::FactoriesFirst);
    if (yardTurn.itemID==NONE_ID && pass.cityGrowthProtected && capitalPending(pass)
        && pass.capitalCandidates[pass.capitalChoice].builder==turn.pBuilder->getObjectID()
        && !yardTurn.civicClaimsYard && !productionLaneDue) {
        const auto& growth=pass.capitalCandidates[pass.capitalChoice];
        if (std::string_view(growth.reason)=="housing_demand_growth") {
            if (findPlaceLocation(Structure_ZoneResidential).isValid()) {
                yardTurn.itemID=Structure_ZoneResidential;
                yardTurn.structureRule="housing_demand_growth";
            }
        } else {
            yardTurn.itemID=affordableCityZone(pass, turn.pBuilder,pass.money);
            if (yardTurn.itemID!=NONE_ID) yardTurn.structureRule="dedicated_city_growth";
        }
    }

    // Skip build order if something is already queued. AiPlanBuilding: a yard holding only its
    // plans still to be finished chooses its next plan (yardOrderSlots); off, this is queue > 0.
    if (turn.pBuilder->getProductionQueueSize() >= yardOrderSlots(turn.pBuilder)) {
        yardTurn.skipRemainingStructureLogic = true;
    }
}

// True once a growth-cap rule below has selected its project on a
// production start budget rather than its full price.
bool QuantBot::onInstallments(BuilderTurn& turn, Uint32 item) {
    return item != Uint32(NONE_ID) && item == turn.installmentProject;
}

void QuantBot::chooseYardAirDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // Known recent wings in honest mode; use the largest house as well as the total.
    yardTurn.maxEnemyOrnithopters = 0;
    int totalEnemyOrnithopters = 0;
    if (honestEnemyKnowledgeActive()) {
        std::array<int, NUM_HOUSES> wings{};
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if (QuantBotInternal::ornithopterItem(contact.item)
                && QuantBotKnowledge::retained(contact, getGameCycleCount())
                && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID()))
                ++wings[contact.owner];
        for (const int wing : wings) {
            totalEnemyOrnithopters += wing;
            yardTurn.maxEnemyOrnithopters = std::max(yardTurn.maxEnemyOrnithopters, wing);
        }
    } else
    if (currentGame) {
        for (int i = 0; i < NUM_HOUSES; i++) {
            const House* pHouse = currentGame->getHouse(i);
            if (pHouse && pHouse->getTeamID() != getHouse()->getTeamID()) {
                int houseOrnis = pHouse->getNumItems(Unit_Ornithopter);
                if (ModManager::instance().isTornieFamilyContentActive())
                    houseOrnis += pHouse->getNumItems(Unit_EliteOrnithopter);
                totalEnemyOrnithopters += houseOrnis;
                if (houseOrnis > yardTurn.maxEnemyOrnithopters) {
                    yardTurn.maxEnemyOrnithopters = houseOrnis;
                }
            }
        }
    }
    // Counter-air demand, as before. It is no longer the only
    // driver: a base facing a purely ground opponent used to cap
    // itself at the two baseline emplacements for the whole match,
    // because this figure is zero without enemy aircraft.
    yardTurn.counterAirTurrets = std::max(yardTurn.maxEnemyOrnithopters * 2, totalEnemyOrnithopters);
    // Demand-scaled enemy-facing battery for Custom Hard/Brutal,
    // gated on the economy that pays for it and bounded to one
    // order per pass below. Zero outside that mode.
    if (recoveryActive() && lastSurveyCycle != getGameCycleCount()) {
        lastSurvey = surveyArmy();
        lastSurveyCycle = getGameCycleCount();
    }
    yardTurn.batteryTurrets = frontBatteryGoal(
        RocketTurretPolicy::coverageTurretCap(pass.coverageDemand),
        pass.itemCount[Structure_Refinery], pass.itemCount[Structure_HeavyFactory],
        pass.itemCount[Structure_RepairYard]);
    const int requiredTurrets = std::max(yardTurn.counterAirTurrets, yardTurn.batteryTurrets);
    const bool ixExpected = data[Structure_IX][houseID].enabled
        && data[Structure_IX][houseID].techLevel <= getHouse()->getTechLevel();
    const bool palaceExpected = data[Structure_Palace][houseID].enabled
        && data[Structure_Palace][houseID].techLevel <= getHouse()->getTechLevel();
    const bool strategicInfrastructureIncomplete = pass.customStrategicPlanning
        && ((ixExpected && pass.itemCount[Structure_IX] == 0)
            || (palaceExpected && pass.itemCount[Structure_Palace] == 0));
    // The interim cap left a large base with two emplacements
    // while optional tech finished, which cannot span it.
    // Scale it with the cover the base actually demands —
    // which now grows with difficulty — while the enemy
    // wing still caps the goal itself.
    yardTurn.activeRocketTurretGoal = strategicInfrastructureIncomplete
        ? std::min(requiredTurrets, RocketTurretPolicy::coverageTurretCap(pass.coverageDemand))
        : requiredTurrets;


    // CRITICAL: Counter enemy ornithopters ASAP (prep prerequisites if needed)
    // An enemy wing seen elsewhere on the map is a plan, not a
    // present loss: it buys the baseline emplacements and its own
    // prerequisites, then waits behind the production core.
    const bool costly = costlyEconomy();
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && (!pass.vanillaBoomArmy || pass.airEngaged)
        && yardTurn.counterAirTurrets > 0
        && pass.routineRocketsAllowed
        && (!costly || (data[Structure_RocketTurret][houseID].enabled
            && data[Structure_RocketTurret][houseID].techLevel <= getHouse()->getTechLevel()))
        && pass.itemCount[Structure_RocketTurret] < yardTurn.activeRocketTurretGoal) {
        const int rocketUpgrade = rocketYardLevel();

        if (turn.pBuilder->getCurrentUpgradeLevel() < rocketUpgrade) {
            if (!vanillaBoomUpgradeAdmitted(pass, turn.pBuilder)) return;
            if (turn.pBuilder->getHealth() < turn.pBuilder->getMaxHealth() && !turn.pBuilder->isRepairing()) {
                doRepair(turn.pBuilder);
                logDebug("COUNTER-ORNITHOPTER: Repairing CY before upgrade (level %d)", turn.pBuilder->getCurrentUpgradeLevel());
            } else if (!turn.pBuilder->isUpgrading() && turn.pBuilder->getHealth() >= turn.pBuilder->getMaxHealth()) {
                upgradeWithLogging(pass, turn, __LINE__);
                logDebug("COUNTER-ORNITHOPTER: Upgrading CY (level %d -> %d)", turn.pBuilder->getCurrentUpgradeLevel(), turn.pBuilder->getCurrentUpgradeLevel() + 1);
            }
        } else if (!costly && pass.itemCount[Structure_WindTrap] == 0
            && !powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap)) {
            yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
            logDebug("COUNTER-ORNITHOPTER: Building windtrap prerequisite (enemy ornis: %d)", yardTurn.maxEnemyOrnithopters);
        } else if (!costly && pass.itemCount[Structure_Radar] == 0
            && campaignAvailableToBuild(turn.pBuilder,Structure_Radar) && getHouse()->hasPower()) {
            yardTurn.itemID = Structure_Radar; yardTurn.structureRule = "radar_prerequisite";
            logDebug("COUNTER-ORNITHOPTER: Building radar prerequisite (enemy ornis: %d)", yardTurn.maxEnemyOrnithopters);
        } else if (costly && !campaignAvailableToBuild(turn.pBuilder, Structure_RocketTurret)) {
            const Uint32 step = nextUnlockStep(pass, turn.pBuilder, Structure_RocketTurret);
            if (step == Structure_WindTrap) {
                if (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder, Structure_WindTrap)) {
                    yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
                    logDebug("COUNTER-ORNITHOPTER: Building windtrap prerequisite (enemy ornis: %d)", yardTurn.maxEnemyOrnithopters);
                }
            } else if (step != NONE_ID && getHouse()->hasPower()
                && campaignAvailableToBuild(turn.pBuilder, step)
                && findPlaceLocation(step).isValid()) {
                const int cost = buildingCapitalCost(pass, step);
                if (pass.money >= cost) {
                    yardTurn.itemID = step;
                    yardTurn.structureRule = step == Structure_Radar ? "radar_prerequisite" : "anti_air_prerequisite";
                    logDebug("COUNTER-ORNITHOPTER: Building prerequisite %s (enemy ornis: %d)", getItemNameByID(step).c_str(), yardTurn.maxEnemyOrnithopters);
                } else if (pass.antiAirReserve > 0) {
                    yardTurn.skipRemainingStructureLogic = true;
                    yardTurn.serviceSavingHold = true;
                    yardTurn.structureRule = "save_anti_air_prerequisite";
                }
            }
        } else if (!hasPowerBufferForTurret(pass)) {
            int powerExcess = getHouse()->getProducedPower() - getHouse()->getPowerRequirement();
            if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
                && findPlaceLocation(Structure_NuclearPlant).isValid()) {
                yardTurn.itemID = Structure_NuclearPlant; yardTurn.structureRule = "power";
                logDebug("COUNTER-ORNITHOPTER: Nuclear Plant for turret power (excess: %d)", powerExcess);
            } else if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))
                && findPlaceLocation(Structure_WindTrap).isValid()) {
                yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
                logDebug("COUNTER-ORNITHOPTER: Windtrap for turret power (excess: %d)", powerExcess);
            }
        } else if (campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
            && hasPowerBufferForTurret(pass)
            && findEffectiveTurretPlaceLocation(Structure_RocketTurret).isValid()) {
            const int cost = buildingCapitalCost(pass, Structure_RocketTurret);
            if (!costly || pass.money >= cost) {
                yardTurn.itemID = Structure_RocketTurret; yardTurn.structureRule = "rocket_defense";
                logDebug("COUNTER-ORNITHOPTER: Building rocket turret (enemy ornis: %d, target turrets: %d)", yardTurn.maxEnemyOrnithopters, yardTurn.activeRocketTurretGoal);
            } else if (pass.antiAirReserve > 0) {
                yardTurn.skipRemainingStructureLogic = true;
                yardTurn.serviceSavingHold = true;
                yardTurn.structureRule = "save_rocket_defense";
            }
        }
    }
}

Uint32 QuantBot::nextUnlockStep(BuildPass& pass, const BuilderBase* yard, Uint32 item) const {
    const auto& data = currentGame->objectData.data;
    const int houseID = getHouse()->getHouseID();
    for (int depth = 0; depth < Structure_LastID; ++depth) {
        if (campaignAvailableToBuild(yard, item)) return item;
        Uint32 missing = NONE_ID;
        for (Uint32 pre = Structure_FirstID; pre <= Structure_LastID; ++pre)
            if (data[item][houseID].prerequisiteStructuresSet[pre] && getHouse()->getNumItems(pre) == 0) {
                missing = pre;
                break;
            }
        if (missing == NONE_ID || pass.itemCount[missing] > getHouse()->getNumItems(missing)) return NONE_ID;
        item = missing;
    }
    return NONE_ID;
}

void QuantBot::planOrnithopterDefence(BuildPass& pass) {
    namespace Air = QuantBotAirDefencePolicy;
    ornithopterDefence = OrnithopterDefencePlan();
    const auto& turret = currentGame->objectData.data[Structure_RocketTurret][getHouse()->getHouseID()];
    // City games answer from the city's own budget (planAirRaidDefence). A campaign house that
    // only rebuilds its authored base has no yard selection to take the step. Without income the
    // harvester and the refinery come first.
    if (pass.citySimEnabled || builderOnly()
        || (gameMode == GameMode::Campaign && difficulty != Difficulty::Brutal)
        || !turret.enabled || turret.techLevel > getHouse()->getTechLevel()
        || pass.itemCount[Structure_Refinery] == 0 || pass.actualHarvesters == 0) return;

    if (Air::orderHold(getHouse()->getAirRaid(), getGameCycleCount(), pass.itemCount[Structure_RocketTurret]) == Air::Hold::None) {
        bool nearHit = false;
        const Coord site = findAirRaidTurretSite(nullptr, &nearHit);
        ornithopterDefence.attacked = site.isValid() && nearHit;
        if (ornithopterDefence.attacked) ornithopterDefence.site = site;
    }
    // Not hit yet, but an enemy has ornithopters: the first turret, once the house has an economy.
    if (!ornithopterDefence.attacked
        && (costlyEconomy() || !pass.enemyOrnithopters || pass.itemCount[Structure_RocketTurret] > 0
            || pass.itemCount[Structure_Refinery] < 2
            || (pass.itemCount[Structure_HeavyFactory] == 0 && pass.itemCount[Structure_LightFactory] == 0
                && pass.itemCount[Structure_StarPort] == 0)
            || !findEffectiveTurretPlaceLocation(Structure_RocketTurret).isValid())) return;

    // One yard takes the step: one that can build the turret now, else the one with the most
    // upgrades. Without a yard that can ever build it there is nothing to save for.
    const int level = rocketYardLevel();
    const BuilderBase* best = nullptr;
    int bestRank = -1;
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getHealth() <= 0
            || structure->getItemID() != Structure_ConstructionYard) continue;
        const auto* yard = static_cast<const BuilderBase*>(structure);
        if (yard->getMaxUpgradeLevel() < level) continue;
        const int rank = campaignAvailableToBuild(yard, Structure_RocketTurret) ? 1000 : yard->getCurrentUpgradeLevel();
        if (rank > bestRank) { bestRank = rank; best = yard; }
    }
    if (best == nullptr) return;
    // While the upgrade or a prerequisite is under way the turret's own price is kept.
    ornithopterDefence.cost = buildingCapitalCost(pass, Structure_RocketTurret);
    if (best->getCurrentUpgradeLevel() < level) {
        if (!best->isUpgrading()) {
            ornithopterDefence.yard = best->getObjectID();
            ornithopterDefence.cost = best->getUpgradeCost();
        }
    } else {
        Uint32 step = nextUnlockStep(pass, best, Structure_RocketTurret);
        if (step == Structure_RocketTurret && !hasPowerBufferForTurret(pass))
            step = !powerGenerationPending(pass) && campaignAvailableToBuild(best, Structure_WindTrap)
                ? Uint32(Structure_WindTrap) : Uint32(NONE_ID);
        if (step != NONE_ID && (step == Structure_RocketTurret || findPlaceLocation(step).isValid())) {
            ornithopterDefence.yard = best->getObjectID();
            ornithopterDefence.item = step;
            ornithopterDefence.cost = buildingCapitalCost(pass, step);
        }
    }
    pass.antiAirReserve = std::max(pass.antiAirReserve, ornithopterDefence.cost);
    if (pass.emitStatsLog)
        logDebug("ORNITHOPTER-DEFENCE: attacked=%d step=%d yard=%d price=%d credits=%d", int(ornithopterDefence.attacked),
                 int(ornithopterDefence.item), int(ornithopterDefence.yard), ornithopterDefence.cost, pass.money);
}

void QuantBot::chooseYardOrnithopterDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    auto& plan = ornithopterDefence;
    if (plan.yard == NONE_ID || yardTurn.itemID != NONE_ID || yardTurn.skipRemainingStructureLogic) return;
    if (pass.money < plan.cost) {
        // Every yard waits: another one would spend what this one is saving.
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.serviceSavingHold = true;
        yardTurn.structureRule = "save_rocket_defense";
        return;
    }
    if (plan.yard != turn.pBuilder->getObjectID() || turn.pBuilder->isUpgrading()) return;
    yardTurn.skipRemainingStructureLogic = true;
    if (plan.item == NONE_ID) {
        if (turn.pBuilder->getProductionQueueSize() > 0) return;
        if (turn.pBuilder->getHealth() < turn.pBuilder->getMaxHealth()) {
            if (!turn.pBuilder->isRepairing()) doRepair(turn.pBuilder);
        } else {
            upgradeWithLogging(pass, turn, __LINE__);
        }
    } else {
        yardTurn.itemID = plan.item;
        if (plan.item == Structure_RocketTurret) {
            // The raid record paces the answer to an attack (noteAirRaidTurretOrdered).
            yardTurn.structureRule = plan.attacked ? "air_raid_defence" : "rocket_defense";
            yardTurn.crimeServiceSite = plan.site;
        } else {
            yardTurn.structureRule = plan.item == Structure_WindTrap ? "power" : "anti_air_prerequisite";
        }
    }
    plan.yard = NONE_ID;   // one step per pass
}

// Power buffer check for the next turret and city growth.
// Only applies if rocketTurretsNeedPower is enabled
bool QuantBot::hasPowerBufferForTurret(BuildPass& pass) {
    if (!pass.turretPowerRequired) {
        return true; // No power requirement, always allow
    }
    int powerExcess = getHouse()->getProducedPower() - getHouse()->getPowerRequirement();
    // Keep the city-specific headroom after powering the turret.
    return powerExcess >= pass.rocketPowerBuffer;
}

void QuantBot::planVanillaCoreDefence(BuildPass& pass) {
    // Transient and per pass: the same true-state survey the unit pass reads
    // (QuantBotArmy.cpp). Inactive when the switch is off or the game is out of scope.
    pass.vanillaCoreDefence = surveyVanillaCoreDefence();
}

void QuantBot::chooseYardVanillaCoreDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    namespace Policy = QuantBotCoreDefencePolicy;
    // One emplacement per pass across all yards; the house-wide cap counts queued turrets.
    if (pass.vanillaCoreTurretOrdered || yardTurn.itemID != NONE_ID || yardTurn.skipRemainingStructureLogic
        || pass.itemCount[Structure_GunTurret] + pass.itemCount[Structure_RocketTurret] >= Policy::kTurretTotalCap)
        return;
    const int houseID = getHouse()->getHouseID();
    const auto& data = currentGame->objectData.data;
    // Only legal, funded emplacements: this rule never holds a yard to save for one.
    const bool gun = campaignAvailableToBuild(turn.pBuilder, Structure_GunTurret)
        && pass.money >= data[Structure_GunTurret][houseID].price;
    const bool rocket = campaignAvailableToBuild(turn.pBuilder, Structure_RocketTurret)
        && hasPowerBufferForTurret(pass) && pass.money >= data[Structure_RocketTurret][houseID].price;
    if (!gun && !rocket) return;
    const int bps = botConfig().force.vanillaCoreDefenceThreatBps;
    for (const auto& core : pass.vanillaCoreDefence.cores) {
        const int groundGoal = Policy::turretGoal(core.groundThreat, bps, false);
        const int airGoal = Policy::turretGoal(core.airThreat, bps, true);
        // Only a Rocket Turret answers aircraft; ground cover takes the cheaper Gun
        // Turret (no rocket power rule) when it is legal, else a Rocket Turret.
        Uint32 item = NONE_ID;
        if (core.airCover < airGoal && rocket) item = Structure_RocketTurret;
        else if (core.groundCover < groundGoal) item = gun ? Uint32(Structure_GunTurret)
            : rocket ? Uint32(Structure_RocketTurret) : Uint32(NONE_ID);
        if (item == NONE_ID) continue;
        const Coord site = findVanillaCoreTurretPlaceLocation(item, core);
        if (site.isInvalid()) continue;
        pass.vanillaCoreTurretOrdered = true;
        yardTurn.itemID = item;
        yardTurn.crimeServiceSite = site;
        yardTurn.structureRule = "vanilla_core_defence";
        yardTurn.skipRemainingStructureLogic = true;
        traceDecision("vanilla_core_defence", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("item", item).set("core", core.id)
            .set("x", site.x).set("y", site.y)
            .set("ground_threat", core.groundThreat).set("air_threat", core.airThreat)
            .set("ground_cover", core.groundCover).set("air_cover", core.airCover)
            .set("ground_goal", groundGoal).set("air_goal", airGoal).set("threat_bps", Policy::level(bps)));
        return;
    }
}

void QuantBot::planTurretClusters(BuildPass& pass) {
    // TurretClusters (default off, docs/formations.md "Turret clusters and the held mass"): while
    // outnumbered and short of the cluster goal, every non-yard producer protects a Rocket Turret's
    // price this pass (with a legal cluster site), or - while no yard can build one yet - the price
    // of the yard upgrade that unlocks it.
    pass.turretClusterReserve = 0;
    pass.turretClusterOrdered = false;
    pass.turretClusterSite = Coord::Invalid();
    pass.turretClusterUpgradeYard = NONE_ID;
    pass.turretClusterItem = NONE_ID;
    pass.turretClusterPalace = false;
    if (!botConfig().force.turretClusters) return;
    const int goal = clusterTurretGoal();
    const int have = goal > 0 ? clusterTurrets() : 0;
    const char* reason = goal <= 0 ? "not_outnumbered" : have >= goal ? "goal_met" : nullptr;
    const BuilderBase* buildable = nullptr;
    const BuilderBase* upgradable = nullptr;
    const BuilderBase* gunYard = nullptr;
    if (!reason) {
        const int rocketUpgrade = rocketYardLevel();
        for (const auto* structure : getStructureList()) {
            if (structure->getOwner() != getHouse() || structure->getHealth() <= 0
                || structure->getItemID() != Structure_ConstructionYard) continue;
            const auto* yard = static_cast<const BuilderBase*>(structure);
            if (yard->getCurrentUpgradeLevel() >= rocketUpgrade && campaignAvailableToBuild(yard, Structure_RocketTurret)) {
                buildable = yard;
                break;
            }
            // Only an upgrade the yard is actually allowed now (the tech level caps it).
            if (!upgradable && yard->getCurrentUpgradeLevel() < rocketUpgrade && yard->isAllowedToUpgrade() && !yard->isUpgrading())
                upgradable = yard;
            if (!gunYard && campaignAvailableToBuild(yard, Structure_GunTurret)) gunYard = yard;
        }
        if (!buildable && upgradable) {
            pass.turretClusterUpgradeYard = upgradable->getObjectID();
            pass.turretClusterReserve = upgradable->getUpgradeCost();
            reason = "upgrade_yard";
        } else if (!buildable && !gunYard) {
            reason = "no_turret_yard";
        } else {
            // Gun Turrets while no yard can build or unlock a Rocket Turret yet.
            pass.turretClusterItem = buildable ? Uint32(Structure_RocketTurret) : Uint32(Structure_GunTurret);
            pass.turretClusterSite = findClusterTurretLocation();
            if (pass.turretClusterSite.isInvalid()) reason = "no_site";
            else {
                pass.turretClusterReserve = currentGame->objectData.data[pass.turretClusterItem][getHouse()->getHouseID()].price;
                reason = buildable ? "rocket_turret" : "gun_turret";
            }
        }
    }
    traceDecision("turret_cluster_plan", AITelemetry::Record().set("reason", reason).set("goal", goal)
        .set("cluster_turrets", have).set("reserve", pass.turretClusterReserve)
        .set("own_estimate", int(teamGroundArmyValue())).set("enemy_estimate", int(enemyThreatEstimate())));
}

void QuantBot::planPalaceTurrets(BuildPass& pass) {
    // PalaceTurrets (default off, ForceConcentrationPolicy::kPalaceGuardTurrets): city skirmish games,
    // the economy package's scope; bought when cash covers it on top of what the house is saving for
    // a Palace or reactor (planned after planCityEconomyProjects), never saved for itself.
    namespace Force = ForceConcentrationPolicy;
    if (!botConfig().force.palaceTurrets || gameMode != GameMode::Custom || !currentGame->isCitySimEnabled()
        || pass.turretClusterReserve > 0 || pass.turretClusterUpgradeYard != NONE_ID) return;
    using QuantBotInternal::footprintDistance;
    std::vector<std::pair<Coord, Coord>> palaces;
    std::vector<Coord> turrets;
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getHealth() <= 0) continue;
        if (structure->getItemID() == Structure_Palace)
            palaces.emplace_back(structure->getLocation(), structure->getStructureSize());
        else if (structure->getItemID() == Structure_RocketTurret)   // anti-air: Gun Turrets do not count
            turrets.push_back(structure->getLocation());
    }
    if (palaces.empty()) return;
    for (const auto& entry : plannedStructures())
        if (entry.second.item == Structure_RocketTurret) turrets.push_back(entry.second.location);
    int unguarded = 0;
    for (const auto& [origin, size] : palaces) {
        int have = 0;
        for (const Coord turret : turrets) have += int(footprintDistance(turret, origin, size) <= Force::kClusterReachTiles);
        unguarded += int(have < Force::kPalaceGuardTurrets);
    }
    const char* reason = unguarded == 0 ? "goal_met" : nullptr;
    Uint32 item = NONE_ID;
    if (!reason) {
        const int rocketUpgrade = rocketYardLevel();
        for (const auto* structure : getStructureList()) {
            if (structure->getOwner() != getHouse() || structure->getHealth() <= 0
                || structure->getItemID() != Structure_ConstructionYard) continue;
            const auto* yard = static_cast<const BuilderBase*>(structure);
            if (yard->getCurrentUpgradeLevel() >= rocketUpgrade && campaignAvailableToBuild(yard, Structure_RocketTurret)) {
                item = Structure_RocketTurret;
                break;
            }
        }
        if (item == NONE_ID) reason = "no_rocket_yard";
    }
    int price = 0;
    if (!reason) {
        price = currentGame->objectData.data[item][getHouse()->getHouseID()].price;
        if (pass.money < price + pass.cityWorkingReserve + pass.economyProjectReserve) reason = "cash";
    }
    Coord site = Coord::Invalid();
    if (!reason) {
        site = findClusterTurretLocation(true);
        if (site.isInvalid()) reason = "no_site";
    }
    if (!reason) {
        pass.turretClusterItem = item;
        pass.turretClusterSite = site;
        pass.turretClusterReserve = price;
        pass.turretClusterPalace = true;
        reason = "rocket_turret";
    }
    traceDecision("palace_turret_plan", AITelemetry::Record().set("reason", reason)
        .set("palaces", int(palaces.size())).set("unguarded", unguarded).set("money", pass.money)
        .set("x", site.x).set("y", site.y));
}

// The policy keeps its own cycles-per-minute so the unit tests include it without the city headers.
static_assert(QuantBotAirDefencePolicy::kCyclesPerMinute == DuneCity::kCyclesPerMinute,
              "QuantBotAirDefencePolicy counts game minutes differently from the city simulation");

void QuantBot::planAirRaidDefence(BuildPass& pass) {
    // AirRaidTurrets (on by default). Stefan, 2026-11-23: "also make the ai respond when being
    // bombed by planes by having more turrets dispersed". The core and perimeter rules above put
    // turrets where ground attacks arrive and around the assets the city cannot lose; a plane
    // flies over all of it. While bombs land on the house's buildings this adds Rocket Turrets
    // through the city (QuantBotAirDefencePolicy.h has the numbers).
    namespace Air = QuantBotAirDefencePolicy;
    airRaidPlan = AirRaidPlan();
    if (!pass.citySimEnabled) return;
    const bool raidSwitch = botConfig().force.airRaidTurrets;
    // AirThreatTurrets (off by default, measured: QuantBotAirDefencePolicy.h). Stefan, 2026-11-24: "on skirmish with fully built base the
    // ai doesn't build rocket turret defenes and everyones base gets steamrolled by a plane".
    // DUNECITY_TEST_AIR_THREAT_TURRETS (0 or 1) is an experiment-only override for match arms,
    // read once per process and never a match rule.
    static const int threatOverride = [] {
        const char* text = std::getenv("DUNECITY_TEST_AIR_THREAT_TURRETS");
        return text != nullptr && (text[0] == '0' || text[0] == '1') ? text[0] - '0' : -1;
    }();
    const bool threatSwitch = threatOverride >= 0 ? threatOverride == 1 : botConfig().force.airThreatTurrets;
    if (!raidSwitch && !threatSwitch) return;
    const auto& raid = getHouse()->getAirRaid();
    const Uint32 now = getGameCycleCount();
    Air::Hold hold = Air::Hold::NotBombed;
    if (raidSwitch && Air::bombedRecently(raid.lastHitCycle, now)) {
        hold = Air::orderHold(raid, now, pass.itemCount[Structure_RocketTurret]);
    } else if (threatSwitch && cityPlaneThreat()) {
        // Not bombed lately, but another team can bomb: the baseline before the first bomb.
        airRaidPlan.threat = true;
        hold = Air::threatHold(true, raid, now, pass.itemCount[Structure_RocketTurret]);
    } else {
        // Neither bombed nor threatened: with the switches on, a game without city airplanes
        // plays exactly as with them off.
        return;
    }
    // With AirThreatTurrets the turret is paid ahead of the strategic and civic savings, keeping
    // the economy's reserve. Without it: the same reserves a city airplane purchase respects
    // (buyCityAirplanes), with this rule's own floor on top.
    airRaidPlan.reserve = threatSwitch ? Air::threatReserve(pass.economyReserve)
        : Air::cashReserve(pass.economyReserve, pass.strategicReserveCost,
                           pass.civicReserveCost, pass.cityWorkingReserve);
    airRaidPlan.active = hold == Air::Hold::None;
    if (!airRaidPlan.active && pass.emitStatsLog)
        traceDecision("air_raid_defence_hold", AITelemetry::Record().set("reason", Air::holdName(hold))
            .set("threat_only", airRaidPlan.threat)
            .set("bombed_cycle", raid.lastHitCycle).set("raid_turrets", int(raid.turretsOrdered))
            .set("rocket_turrets", pass.itemCount[Structure_RocketTurret]));
}

bool QuantBot::cityPlaneThreat() const {
    if (!currentGame->getGameInitSettings().getGameOptions().cityPlaneBombing) return false;
    if (honestEnemyKnowledgeActive()) {
        // A remembered Airport is potential bombing capacity, not evidence of
        // a current fleet or historical losses. Static capacity survives fog.
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if ((contact.item == Structure_Airport || contact.item == Unit_AmbientAirplane)
                && QuantBotKnowledge::retained(contact, getGameCycleCount())
                && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
                && getHouse(contact.owner)->isAlive()) return true;
        return false;
    }
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* other = currentGame->getHouse(h);
        if (other == nullptr || !other->isAlive() || other->getTeamID() == getHouse()->getTeamID()) continue;
        if (other->getNumItems(Structure_Airport) > 0 || other->getNumItems(Unit_AmbientAirplane) > 0
            || other->getNumLostItems(Unit_AmbientAirplane) > 0) return true;
    }
    return false;
}

void QuantBot::chooseYardAirRaidDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    namespace Air = QuantBotAirDefencePolicy;
    // One order per pass across all yards, after power recovery and the essentials and ahead of
    // optional growth. Only a yard that can build the turret now: unlocking it (the yard upgrade,
    // the Radar) stays with the coverage rules that already do that for aircraft over the base.
    if (!airRaidPlan.active || airRaidPlan.ordered || yardTurn.itemID != NONE_ID
        || yardTurn.skipRemainingStructureLogic
        || !campaignAvailableToBuild(turn.pBuilder, Structure_RocketTurret)) return;
    if (!hasPowerBufferForTurret(pass)) {
        // Rocket Turrets need power in this game and the house has none to spare. No turret it
        // cannot power: one Wind Trap first, under the same cash rule, unless generation is
        // already on its way.
        if (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder, Structure_WindTrap)
            && Air::affordable(pass.money, buildingCapitalCost(pass, Structure_WindTrap), airRaidPlan.reserve)
            && findPlaceLocation(Structure_WindTrap).isValid()) {
            airRaidPlan.ordered = true;
            yardTurn.itemID = Structure_WindTrap;
            yardTurn.structureRule = "air_raid_defence_power";
            yardTurn.skipRemainingStructureLogic = true;
        }
        return;
    }
    // A house in a blackout adds no consumer; restoring power is the essentials' work.
    if (!getHouse()->hasPower()) return;
    int cost = purchasePrice(turn.pBuilder, Structure_RocketTurret);
    if (!Air::affordable(pass.money, cost, airRaidPlan.reserve)) return;
    if (!airRaidPlan.searched) {
        airRaidPlan.searched = true;
        airRaidPlan.site = findAirRaidTurretSite(&airRaidPlan.uncovered, &airRaidPlan.nearHit);
        if (airRaidPlan.site.isInvalid() && pass.emitStatsLog)
            traceDecision("air_raid_defence_hold", AITelemetry::Record()
                .set("reason", airRaidPlan.uncovered > 0 ? "no_site" : "city_covered")
                .set("uncovered_buildings", airRaidPlan.uncovered)
                .set("bombed_cycle", getHouse()->getAirRaid().lastHitCycle));
    }
    if (airRaidPlan.site.isInvalid()) return;
    for (const auto& slab : foundationOrders(turn.pBuilder, Structure_RocketTurret, airRaidPlan.site))
        cost += purchasePrice(turn.pBuilder, slab.item);
    if (!Air::affordable(pass.money, cost, airRaidPlan.reserve)) return;
    airRaidPlan.ordered = true;
    yardTurn.itemID = Structure_RocketTurret;
    yardTurn.crimeServiceSite = airRaidPlan.site;
    yardTurn.structureRule = "air_raid_defence";
    yardTurn.skipRemainingStructureLogic = true;
}

void QuantBot::noteAirRaidTurretOrdered(BuildPass& pass, const BuilderTurn& turn, Coord site) {
    const Uint32 now = getGameCycleCount();
    const int houseID = getHouse()->getHouseID();
    // The pace and the per-raid count live with the house, which saves them: after a load the
    // next order waits exactly as long as it would have. Every peer runs this same pass, so the
    // record changes identically everywhere.
    currentGame->getHouse(houseID)->noteAirRaidTurretOrdered(now);
    const auto& raid = getHouse()->getAirRaid();
    const int standing = getHouse()->getNumItems(Structure_RocketTurret);
    traceDecision("air_raid_turret_ordered", AITelemetry::Record()
        .set("builder", turn.pBuilder->getObjectID()).set("x", site.x).set("y", site.y)
        .set("bombed_cycle", raid.lastHitCycle).set("cycles_since_bomb", now - raid.lastHitCycle)
        .set("near_hit", airRaidPlan.nearHit).set("uncovered_buildings", airRaidPlan.uncovered)
        .set("raid_turrets", int(raid.turretsOrdered)).set("own_rocket_turrets", standing)
        .set("rocket_turrets_with_queued", pass.itemCount[Structure_RocketTurret] + 1)
        .set("spendable_after", pass.money).set("reserve", airRaidPlan.reserve));
    // One line per turret for the match tables, like CITY_PLANE_KILL. own_rocket_turrets counts
    // the standing ones, without this order.
    SDL_Log("CITY_AIR_DEFENCE: house=%d turret_at=%d/%d bombed_cycle=%u own_rocket_turrets=%d threat=%d cycle=%u",
            houseID, site.x, site.y, raid.lastHitCycle, standing, airRaidPlan.threat ? 1 : 0, now);
}

bool QuantBot::airportTurretsEnabled() const {
    // DUNECITY_TEST_AIRPORT_TURRETS (0 or 1) is an experiment-only override for match arms in one
    // build, read once per process and never a match rule.
    static const int override = [] {
        const char* text = std::getenv("DUNECITY_TEST_AIRPORT_TURRETS");
        return text != nullptr && (text[0] == '0' || text[0] == '1') ? text[0] - '0' : -1;
    }();
    return override >= 0 ? override == 1 : botConfig().force.airportTurrets;
}

void QuantBot::planAirportTurrets(BuildPass& pass) {
    // AirportTurrets (off by default; QuantBotAirDefencePolicy.h). Stefan, 2026-11-26: "also
    // airports need decent rocket turret defenses". The cheap checks only; the site search runs
    // once a yard is free and the turret is affordable (chooseYardAirportTurrets).
    namespace Air = QuantBotAirDefencePolicy;
    airportGuardPlan = AirportGuardPlan();
    if (!airportTurretsEnabled() || !pass.citySimEnabled
        || !currentGame->getGameInitSettings().getGameOptions().cityPlaneBombing
        || getHouse()->getNumItems(Structure_Airport) == 0) return;
    airportGuardPlan.airports = getHouse()->getNumItems(Structure_Airport);
    airportGuardPlan.reserve = Air::threatReserve(pass.economyReserve);
    airportGuardPlan.active = true;
}

void QuantBot::chooseYardAirportTurrets(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    namespace Air = QuantBotAirDefencePolicy;
    // One order per pass across all yards, after power recovery and the essentials, ahead of
    // the raid answer and of optional growth. Only a yard that can build the turret now.
    if (!airportGuardPlan.active || airportGuardPlan.ordered || yardTurn.itemID != NONE_ID
        || yardTurn.skipRemainingStructureLogic
        || !campaignAvailableToBuild(turn.pBuilder, Structure_RocketTurret)) return;
    if (!airportGuardPlan.searched) {
        airportGuardPlan.searched = true;
        airportGuardPlan.site = findAirportGuardSite(&airportGuardPlan.airport, &airportGuardPlan.ring,
                                                     &airportGuardPlan.unguarded);
        if (airportGuardPlan.site.isInvalid() && pass.emitStatsLog)
            traceDecision("airport_guard_hold", AITelemetry::Record()
                .set("reason", airportGuardPlan.unguarded > 0 ? "no_site" : "guarded")
                .set("airports", airportGuardPlan.airports).set("unguarded", airportGuardPlan.unguarded));
    }
    if (airportGuardPlan.site.isInvalid()) return;
    if (!hasPowerBufferForTurret(pass)) {
        // As the raid answer: no turret the house cannot power, one Wind Trap first.
        if (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder, Structure_WindTrap)
            && Air::affordable(pass.money, buildingCapitalCost(pass, Structure_WindTrap), airportGuardPlan.reserve)
            && findPlaceLocation(Structure_WindTrap).isValid()) {
            airportGuardPlan.ordered = true;
            yardTurn.itemID = Structure_WindTrap;
            yardTurn.structureRule = "airport_guard_power";
            yardTurn.skipRemainingStructureLogic = true;
        }
        return;
    }
    if (!getHouse()->hasPower()) return;
    int cost = purchasePrice(turn.pBuilder, Structure_RocketTurret);
    for (const auto& slab : foundationOrders(turn.pBuilder, Structure_RocketTurret, airportGuardPlan.site))
        cost += purchasePrice(turn.pBuilder, slab.item);
    if (!Air::affordable(pass.money, cost, airportGuardPlan.reserve)) return;
    airportGuardPlan.ordered = true;
    airportGuardPlan.cost = cost;
    yardTurn.itemID = Structure_RocketTurret;
    yardTurn.crimeServiceSite = airportGuardPlan.site;
    yardTurn.structureRule = "airport_guard";
    yardTurn.skipRemainingStructureLogic = true;
}

bool QuantBot::extraAirportsEnabled() const {
    // DUNECITY_TEST_EXTRA_AIRPORTS (0 or 1) is an experiment-only override for match arms in one
    // build, read once per process and never a match rule.
    static const int override = [] {
        const char* text = std::getenv("DUNECITY_TEST_EXTRA_AIRPORTS");
        return text != nullptr && (text[0] == '0' || text[0] == '1') ? text[0] - '0' : -1;
    }();
    return override >= 0 ? override == 1 : botConfig().force.extraAirports;
}

void QuantBot::planExtraAirport(BuildPass& pass) {
    // ExtraAirports (on by default; CityAircraft::extraAirportPays). Stefan, 2026-11-26: "the
    // airport economic value should be factored in by the ai to determine if it makes sense to buy
    // more airports", then "you get a free plane per airport. you need to think that the free plane
    // alone gets you free damage". An extra Airport is worth the free planes it adds (City Plane Free
    // Per Airport); a bought plane launches at once from any Airport, so it adds no production. The
    // first Airport is the city's civic (planCivicForYard).
    namespace CA = DuneCity::CityAircraft;
    extraAirportPlan = ExtraAirportPlan();
    if (!extraAirportsEnabled() || !pass.citySimEnabled || !Airport::freePlanePerAirport()
        || !currentGame->getGameInitSettings().getGameOptions().cityPlaneBombing
        || getHouse()->getNumItems(Structure_Airport) == 0
        || pass.itemCount[Structure_Airport] > getHouse()->getNumItems(Structure_Airport)
        || pass.itemCount[Structure_Airport] >= CA::kMaxAirportsPerHouse) return;
    const int houseID = getHouse()->getHouseID();
    if (!currentGame->objectData.data[Unit_AmbientAirplane][houseID].enabled) return;
    extraAirportPlan.airports = pass.itemCount[Structure_Airport];
    extraAirportPlan.flightsEnded = getHouse()->getNumLostItems(Unit_AmbientAirplane);
    const int64_t rewardMilli = std::max<int64_t>(0, getHouse()->getCombatReward(Unit_AmbientAirplane).total());
    extraAirportPlan.valuePerFlight = extraAirportPlan.flightsEnded > 0
        ? rewardMilli / 1000 / extraAirportPlan.flightsEnded : 0;
    const int64_t price = currentGame->objectData.data[Structure_Airport][houseID].price;
    if (!CA::extraAirportPays(extraAirportPlan.valuePerFlight, extraAirportPlan.flightsEnded, price,
                              int64_t(Airport::freePlaneCharge()) * GAMESPEED_DEFAULT)) return;
    extraAirportPlan.reserve = std::max({pass.economyReserve, pass.strategicReserveCost, pass.civicReserveCost,
                                         pass.cityWorkingReserve, ForceConcentrationPolicy::kSpareCashReserve});
    extraAirportPlan.active = true;
}

void QuantBot::chooseYardExtraAirport(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    // One order per pass across all yards, after the Airport ring turrets; spare cash only.
    if (!extraAirportPlan.active || extraAirportPlan.ordered || yardTurn.itemID != NONE_ID
        || yardTurn.skipRemainingStructureLogic || pass.orderedThisTick.count(Structure_Airport)
        || !campaignAvailableToBuild(turn.pBuilder, Structure_Airport)) return;
    const int houseID = getHouse()->getHouseID();
    const auto& data = currentGame->objectData.data[Structure_Airport][houseID];
    const int cost = purchasePrice(turn.pBuilder, Structure_Airport);
    if (pass.money < cost + extraAirportPlan.reserve) return;
    if (data.power > getHouse()->getProducedPower() - getHouse()->getPowerRequirement()) return;
    if (findPlaceLocation(Structure_Airport).isInvalid()) return;
    extraAirportPlan.ordered = true;
    yardTurn.itemID = Structure_Airport;
    yardTurn.structureRule = "extra_airport";
    yardTurn.skipRemainingStructureLogic = true;
    traceDecision("extra_airport", AITelemetry::Record().set("builder", turn.pBuilder->getObjectID())
        .set("airports", extraAirportPlan.airports).set("flights_ended", extraAirportPlan.flightsEnded)
        .set("value_per_flight", extraAirportPlan.valuePerFlight).set("price", cost)
        .set("money", pass.money).set("reserve", extraAirportPlan.reserve));
    // One line per order for the match tables (tests/ai/city_plane_economics.py).
    SDL_Log("CITY_AIRPORT_EXTRA: house=%d airports=%d flights_ended=%d value_per_flight=%lld price=%d cycle=%u",
            houseID, extraAirportPlan.airports, extraAirportPlan.flightsEnded,
            static_cast<long long>(extraAirportPlan.valuePerFlight), cost, getGameCycleCount());
}

void QuantBot::chooseYardTurretCluster(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    // One cluster turret (or the upgrade that unlocks it) per pass across all yards, after power
    // recovery and the essentials and ahead of optional growth; the yard saves for it meanwhile.
    if (pass.turretClusterOrdered || pass.turretClusterReserve <= 0
        || yardTurn.itemID != NONE_ID || yardTurn.skipRemainingStructureLogic) return;
    if (pass.turretClusterUpgradeYard != NONE_ID) {
        if (turn.pBuilder->getObjectID() != pass.turretClusterUpgradeYard || turn.pBuilder->isUpgrading()) return;
        yardTurn.skipRemainingStructureLogic = true;
        if (pass.money < pass.turretClusterReserve || turn.pBuilder->getHealth() < turn.pBuilder->getMaxHealth()) {
            if (turn.pBuilder->getHealth() < turn.pBuilder->getMaxHealth() && !turn.pBuilder->isRepairing())
                doRepair(turn.pBuilder);
            yardTurn.serviceSavingHold = true;
            yardTurn.structureRule = "save_turret_cluster_upgrade";
            return;
        }
        pass.turretClusterOrdered = true;
        const bool accepted = upgradeWithLogging(pass, turn, __LINE__);
        yardTurn.structureRule = "turret_cluster_upgrade";
        traceDecision("turret_cluster", AITelemetry::Record().set("builder", turn.pBuilder->getObjectID())
            .set("upgrade", true).set("accepted", accepted).set("money", pass.money));
        return;
    }
    const Uint32 item = pass.turretClusterItem;
    const bool rocket = item == Structure_RocketTurret;
    const auto& data = currentGame->objectData.data;
    const int houseID = getHouse()->getHouseID();
    const int rocketUpgrade = rocketYardLevel();
    if (pass.turretClusterSite.isInvalid() || item == NONE_ID || pass.orderedThisTick.count(item)
        || (rocket && turn.pBuilder->getCurrentUpgradeLevel() < rocketUpgrade)
        || !campaignAvailableToBuild(turn.pBuilder, item)) return;
    if (rocket && !hasPowerBufferForTurret(pass)) {
        // A Palace guard never builds its own Wind Trap (NuclearConsolidation would retire it again).
        if (pass.turretClusterPalace) return;
        if (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder, Structure_WindTrap)
            && pass.money >= data[Structure_WindTrap][houseID].price && findPlaceLocation(Structure_WindTrap).isValid()) {
            yardTurn.itemID = Structure_WindTrap;
            yardTurn.structureRule = "turret_cluster_power";
            yardTurn.skipRemainingStructureLogic = true;
        }
        return;
    }
    if (pass.money < pass.turretClusterReserve) {
        if (pass.turretClusterPalace) return;   // never saved for
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.serviceSavingHold = true;
        yardTurn.structureRule = "save_turret_cluster";
        return;
    }
    pass.turretClusterOrdered = true;
    ++forceStats.clusterTurretOrders;
    yardTurn.itemID = item;
    yardTurn.crimeServiceSite = pass.turretClusterSite;
    yardTurn.structureRule = pass.turretClusterPalace ? "palace_turret" : "turret_cluster";
    yardTurn.skipRemainingStructureLogic = true;
    traceDecision("turret_cluster", AITelemetry::Record()
        .set("builder", turn.pBuilder->getObjectID()).set("item", item)
        .set("x", pass.turretClusterSite.x).set("y", pass.turretClusterSite.y)
        .set("goal", clusterTurretGoal()).set("cluster_turrets", clusterTurrets()).set("money", pass.money));
}

void QuantBot::planCityEconomyProjects(BuildPass& pass) {
    // NuclearConsolidation / PalaceDistricts (default off, docs/formations.md "Economy: nuclear
    // consolidation and palace districts").
    namespace Force = ForceConcentrationPolicy;
    pass.economyProject = NONE_ID;
    pass.economyProjectReserve = 0;
    pass.economyProjectSite = Coord::Invalid();
    pass.economyProjectOrdered = false;
    pass.economyProjectSpareOnly = false;
    const auto& force = botConfig().force;
    if ((!force.nuclearConsolidation && !force.palaceDistricts) || !pass.citySimEnabled
        || gameMode != GameMode::Custom) return;
    const auto& data = currentGame->objectData.data;
    const int houseID = getHouse()->getHouseID();
    auto buildable = [&](Uint32 item) {
        for (const auto* structure : getStructureList())
            if (structure->getOwner() == getHouse() && structure->getHealth() > 0
                && structure->getItemID() == Structure_ConstructionYard
                && campaignAvailableToBuild(static_cast<const BuilderBase*>(structure), item)) return true;
        return false;
    };
    if (force.nuclearConsolidation) {
        const int windOutput = std::max(1, -int(data[Structure_WindTrap][houseID].power));
        const int64_t produced = getHouse()->getProducedPower(), required = getHouse()->getPowerRequirement();
        const int traps = getHouse()->getNumItems(Structure_WindTrap);
        // Retire one Wind Trap (the one with most of our lots around it) while the rest still
        // covers demand plus the city power reserve and one more Wind Trap of margin.
        const bool spare = produced - windOutput - required
            >= int64_t(std::max(pass.cityPowerReserve, pass.rocketPowerBuffer)) + pass.committedPowerDemand + windOutput;
        // Only for room: a base with room to build keeps its Wind Traps (windTrapRetirementRoomLow).
        const bool roomLow = Force::windTrapRetirementRoomLow(baseBuiltOut(), availableBaseRock);
        if (traps > Force::kKeepWindTraps && getHouse()->getNumItems(Structure_NuclearPlant) > 0 && spare && roomLow) {
            std::vector<Coord> lots;
            for (const auto* structure : getStructureList())
                if (structure->getOwner() == getHouse() && structure->getHealth() > 0
                    && DuneCity::isCityZoneStructure(structure->getItemID())) lots.push_back(structure->getLocation());
            Uint32 chosen = NONE_ID;
            int best = -1;
            for (const auto* structure : getStructureList()) {
                // Only a trap it built may go (StructureBase::mayBeRemovedBy): a captured one stays.
                if (!structure->mayBeRemovedBy(getHouse()) || structure->getHealth() <= 0
                    || structure->getItemID() != Structure_WindTrap) continue;
                int near = 0;
                const Coord at = structure->getLocation();
                for (const Coord lot : lots)
                    if (std::max(std::abs(lot.x - at.x), std::abs(lot.y - at.y)) <= 6) ++near;
                if (near > best) { best = near; chosen = structure->getObjectID(); }
            }
            if (auto* trap = dynamic_cast<StructureBase*>(currentGame->getObjectManager().getObject(chosen))) {
                const Coord at = trap->getLocation();
                traceDecision("wind_trap_retired", AITelemetry::Record().set("object", chosen).set("x", at.x)
                    .set("y", at.y).set("lots_near", best).set("produced", int(produced)).set("required", int(required))
                    .set("reserve", pass.cityPowerReserve).set("wind_traps", traps)
                    .set("free_rock", availableBaseRock).set("free_footprints", availableBaseFootprints)
                    .set("production_room_blocked", baseProductionRoomBlocked).set("built_out", baseBuiltOut()));
                // The room the base had left when it gave up a Wind Trap (vanilla-match.py windtraps.csv).
                SDL_Log("WIND_TRAP_RETIRED: house=%d object=%u cycle=%u wind_traps=%d nuclear=%d lots_near=%d "
                        "free_rock=%d footprints=%d room_blocked=%d built_out=%d produced=%lld required=%lld",
                    getHouse()->getHouseID(), chosen, getGameCycleCount(), traps,
                    getHouse()->getNumItems(Structure_NuclearPlant), best, availableBaseRock, availableBaseFootprints,
                    int(baseProductionRoomBlocked), int(baseBuiltOut()), (long long)produced, (long long)required);
                trap->demolish();
                pass.itemCount[Structure_WindTrap]--;
            }
        }
        // A Nuclear Plant is the project while there are Wind Traps to replace and they cannot be
        // retired yet (and none is already queued): funded first from kConsolidateWindTraps Wind
        // Traps, from spare cash only below that.
        if (traps > Force::kKeepWindTraps && !spare
            && pass.itemCount[Structure_NuclearPlant] == getHouse()->getNumItems(Structure_NuclearPlant)
            && buildable(Structure_NuclearPlant)) {
            pass.economyProject = Structure_NuclearPlant;
            pass.economyProjectSpareOnly = traps < Force::kConsolidateWindTraps;
            pass.economyProjectReserve = pass.economyProjectSpareOnly ? 0 : data[Structure_NuclearPlant][houseID].price;
        }
    }
    if (lowValuePalacesEnabled()) trackLowValuePalaces();
    if (frontPalacesEnabled()) trackFrontPalaces();
    if (currentGame->isCitySimEnabled()) logCityLots();
    if (force.palaceDistricts && pass.economyProject == NONE_ID && pass.stablePower) {
        // Every R+C district gets a Palace where one can be built (one only with the Only One Palace
        // option); a house that cannot build one yet gets its one Stadium (Stefan: "we only need one
        // stadium, palaces are more efficient otherwise"). One pending at a time.
        const int lots = pass.itemCount[Structure_ZoneResidential] + pass.itemCount[Structure_ZoneCommercial];
        const bool palaceCapped = getGameInitSettings().getGameOptions().onlyOnePalace && pass.itemCount[Structure_Palace] >= 1;
        // StadiumDistricts (default off; Stefan: "if we don't have tech 8 then yes you could look at
        // stadiums"): while no Palace can be built at all, every district gets a Stadium.
        // v5: the core Palaces (one per 30 R+C lots, 1-4, 12 lots per site) are funded first; more
        // Palaces (8 lots per site), the one Stadium and Stadium districts come from spare cash only.
        const bool palaceBuildable = !palaceCapped && buildable(Structure_Palace);
        const bool pending = pass.itemCount[Structure_Palace] != getHouse()->getNumItems(Structure_Palace)
            || pass.itemCount[Structure_Stadium] != getHouse()->getNumItems(Structure_Stadium);
        // LandmarkAnchoring: the first landmark goes down as the city starts, the district grows round it.
        const bool firstLandmark = force.landmarkAnchoring && pass.itemCount[Structure_Palace] + pass.itemCount[Structure_Stadium] == 0;
        // LowValuePalaces (default off; QuantBotCityLessons.cpp): a Palace saved for where most of our
        // low-value lots are, reached by another landmark or not; it takes the project first.
        // FrontPalaces (default off; Stefan's placement): Palaces on the enemy side behind our turrets.
        if (pending) {   // why a lesson plan waits (logged at its expiry)
            if (cityLessons.palace.active && !cityLessons.palace.placed) ++cityLessons.palace.pendingPasses;
            if (cityLessons.front.active && !cityLessons.front.placed) ++cityLessons.front.pendingPasses;
        }
        if (!pending && palaceBuildable && frontPalacesEnabled()) planFrontPalace(pass);
        if (pass.economyProject == NONE_ID && !pending && palaceBuildable && lowValuePalacesEnabled()) planLowValuePalace(pass);
        if (pass.economyProject == NONE_ID && !pending && palaceBuildable
            && lots >= (firstLandmark ? Force::kLandmarkFirstLots : Force::kPalaceOutnumberedMinLots)
            && pass.itemCount[Structure_Palace] < Force::outnumberedPalaceCap(lots)) {
            pass.economyProjectSite = findPalaceDistrictSite(Structure_Palace, Force::kPalaceOutnumberedMinLots);
            if (pass.economyProjectSite.isValid()) {
                pass.economyProject = Structure_Palace;
                pass.economyProjectReserve = data[Structure_Palace][houseID].price;
            }
        }
        const bool stadiumDistricts = force.stadiumDistricts && !buildable(Structure_Palace);
        const Uint32 extra = palaceBuildable ? Uint32(Structure_Palace)
            : (pass.itemCount[Structure_Stadium] == 0 || stadiumDistricts) && buildable(Structure_Stadium)
                ? Uint32(Structure_Stadium) : Uint32(NONE_ID);
        if (pass.economyProject == NONE_ID && !pending && extra != NONE_ID && lots >= Force::kPalaceDistrictMinLots
            && pass.money >= int(data[extra][houseID].price) + std::max(Force::kSpareCashReserve, pass.cityWorkingReserve)) {
            pass.economyProjectSite = findPalaceDistrictSite(extra, Force::kPalaceDistrictMinLots);
            if (pass.economyProjectSite.isValid()) {
                pass.economyProject = extra;
                pass.economyProjectSpareOnly = true;
                pass.economyProjectReserve = 0;
            }
        }
    }
}

void QuantBot::chooseYardEconomyProject(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    if (pass.economyProjectOrdered || pass.economyProject == NONE_ID || yardTurn.itemID != NONE_ID
        || yardTurn.skipRemainingStructureLogic || pass.orderedThisTick.count(pass.economyProject)
        || !campaignAvailableToBuild(turn.pBuilder, pass.economyProject)) return;
    // A required civic (a missing Stadium or Airport, or the prerequisite or yard upgrade that
    // unlocks it) and urgent protection outrank the economy project, as they outrank planned
    // reactor capacity: while the civic is missing the valve for the zones we already own is
    // pinned at 0, so saving for a Palace or a reactor first buys growth that cannot happen
    // (quantbot_growth_installments case 0). The yard goes on to those rules instead.
    auto* lessonWatch = pass.economyProject == Structure_Palace ? lessonWatchAt(pass.economyProjectSite) : nullptr;
    if (yardTurn.civicClaimsYard || yardTurn.urgentProtection) {
        if (lessonWatch) ++lessonWatch->preemptedPasses;
        return;
    }
    const Uint32 item = pass.economyProject;
    const bool palace = item == Structure_Palace || item == Structure_Stadium;
    // Beyond the core limits: only from spare cash, never saved for (the yard goes on as usual).
    if (pass.economyProjectSpareOnly && pass.money < int(currentGame->objectData.data[item][getHouse()->getHouseID()].price)
            + std::max(ForceConcentrationPolicy::kSpareCashReserve, pass.cityWorkingReserve)) return;
    if (pass.money < pass.economyProjectReserve) {
        if (lessonWatch) ++lessonWatch->savingPasses;
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.serviceSavingHold = true;
        yardTurn.structureRule = palace ? "save_palace_district" : "save_nuclear_consolidation";
        return;
    }
    if (!palace && findPlaceLocation(item).isInvalid()) return;
    pass.economyProjectOrdered = true;
    if (lessonWatch) ++lessonWatch->orderedPasses;
    yardTurn.itemID = item;
    yardTurn.crimeServiceSite = palace ? pass.economyProjectSite : Coord::Invalid();
    // LowValuePalaces / FrontPalaces name their own rule: their planned site is kept to placement.
    const bool lessonSite = palace && ((cityLessons.palace.active && cityLessons.palace.site == pass.economyProjectSite)
        || (cityLessons.front.active && cityLessons.front.site == pass.economyProjectSite));
    yardTurn.structureRule = !palace ? "nuclear_consolidation"
        : !lessonSite ? "palace_district"
        : cityLessons.front.active && cityLessons.front.site == pass.economyProjectSite ? "front_palace" : "low_value_palace";
    yardTurn.skipRemainingStructureLogic = true;
    traceDecision("economy_project", AITelemetry::Record().set("builder", turn.pBuilder->getObjectID())
        .set("item", item).set("x", pass.economyProjectSite.x).set("y", pass.economyProjectSite.y)
        .set("money", pass.money).set("spare_only", pass.economyProjectSpareOnly)
        .set("wind_traps", getHouse()->getNumItems(Structure_WindTrap))
        .set("palaces", pass.itemCount[Structure_Palace]));
}

void QuantBot::chooseYardCostlyOpening(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    if (pass.costlyStep == NONE_ID || yardTurn.itemID != NONE_ID || yardTurn.skipRemainingStructureLogic) return;
    // One yard walks the ladder; its step, funded or still being saved for, owns the slot.
    yardTurn.skipRemainingStructureLogic = true;
    const bool workersFirst = pass.itemCount[Unit_Harvester] < pass.costlyWorkers;
    if (!workersFirst && campaignAvailableToBuild(turn.pBuilder, pass.costlyStep)
        && pass.money * 10 >= buildingCapitalCost(pass, pass.costlyStep) * 9) {
        // The engine charges as it builds; the last tenth arrives meanwhile.
        yardTurn.itemID = pass.costlyStep;
        turn.installmentProject = pass.costlyStep;
        turn.installmentProjectStartBudget = 0;
        yardTurn.structureRule = "costly_opening";
    } else {
        yardTurn.serviceSavingHold = true;
        yardTurn.structureRule = workersFirst ? "costly_opening_workers" : "save_costly_opening";
    }
}

void QuantBot::chooseYardEssentials(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // The bulk-concrete upgrade already ran ahead of this
    // whole selection, for every mode and difficulty.

    // Essential infrastructure - Build Order:
    // 1. WindTrap (if 0)
    // 2. Refinery (if 0)
    // 3. Refinery (ratio with harvesters)
    // 4. Refinery (< 4, money < 2000)
    // 5. Starport when the map offers useful imports
    // 6. Radar
    // 7. Light Factory
    // 8. Repair Yard (if starport or heavy factory exists)
    // 8b. 2 Rocket Turrets (if starport or heavy factory exists)
    // 8c. Counter ornithopters (turrets < 2x max enemy ornis)
    // 9. Heavy Factory (money > 500)
    // 10. High Tech Factory (if no carryalls in CHOAM or no starport)

    // 1. WindTrap
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_WindTrap] == 0
        && (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))) {
        yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
    }
    // 1b. Power Deficit Recovery - prefer nuclear plant, fall back to windtrap
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && (!getHouse()->hasPower() || (pass.turretPowerRequired
            && pass.itemCount[Structure_RocketTurret] > 0
            && getHouse()->getProducedPower() < getHouse()->getPowerRequirement()))) {
        int powerDeficit = getHouse()->getPowerRequirement() - getHouse()->getProducedPower();
        if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
            && pass.money >= data[Structure_NuclearPlant][houseID].price
            && findPlaceLocation(Structure_NuclearPlant).isValid()) {
            yardTurn.itemID = Structure_NuclearPlant; yardTurn.structureRule = "power";
            logDebug("POWER-RECOVERY: Building Nuclear Plant for power deficit (%d)", powerDeficit);
        } else if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))
            && findPlaceLocation(Structure_WindTrap).isValid()) {
            yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
            logDebug("POWER-RECOVERY: Building windtrap for power deficit (%d)", powerDeficit);
        }
    }
    // 1c. Economic generation outside the city simulation. Ahead of
    // every optional purchase below, behind the first windtrap and
    // the functional recovery above, and only when the documented
    // gate accepts the whole package.
    // CampaignHelperPowerPayback (default off) moves the support house's purchase to the
    // end of buildCustomYard: generation is never mission critical for it.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !campaignHelperPowerPaybackActive()) {
        const Uint32 generator = economicGenerator(pass, turn);
        if (generator != NONE_ID) {
            yardTurn.itemID = generator; yardTurn.structureRule = "power_investment";
            yardTurn.skipRemainingStructureLogic = true;
        }
    }
}

void QuantBot::chooseYardCityFoundations(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // No usable spice: the demanded lots ARE the opening. They do
    // not wait for a harvesting economy, but they do need somewhere
    // to bank what they earn. This sits directly below essential
    // power and a live air attack, and above crime service, opening
    // tech, repair capacity, peaceful coverage and production: a
    // 500-credit police station cannot pay for itself while the
    // house owns no taxable lot, and buying it first is how the
    // grant ran out. The zone is demand-ranked by the ordinary
    // chooser, so a negative-demand lot is never forced; when no
    // lot is available this rule yields the pass rather than
    // holding the cash.
    const bool liveAirThreat = pass.protectionCapital && capitalPending(pass)
        && pass.capitalCandidates[pass.capitalChoice].reason == std::string("air_coverage");
    // Reserve the vault footprint before housing can occupy it.
    // Keeping the zone seed protected after this purchase prevents
    // the first tiny tax receipt from unlocking optional technology.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !liveAirThreat && cityBootstrapNeeded(pass)
        && CityEconomyInvestmentPolicy::cityStorageMissing(pass.cityStorageCapacityIncludingQueued)
        && pass.cityStorageItem != NONE_ID) {
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.structureRule = "city_saving_for_income_storage";
        if (pass.money >= buildingCapitalCost(pass, pass.cityStorageItem)) {
            yardTurn.itemID = pass.cityStorageItem;
            yardTurn.structureRule = "city_income_storage";
        }
        if (pass.emitStatsLog) traceDecision("city_income_storage", AITelemetry::Record()
            .set("item",pass.cityStorageItem).set("cost",pass.cityStorageCost)
            .set("capacity",data[pass.cityStorageItem][houseID].capacity)
            .set("capacity_including_queued",pass.cityStorageCapacityIncludingQueued)
            .set("zones_including_queued",pass.cityZonesIncludingQueued)
            .set("credits",pass.money).set("spice_remaining",lastCalculatedSpice)
            .set("funded",yardTurn.itemID != NONE_ID));
    }
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !liveAirThreat && cityBootstrapNeeded(pass)
        && pass.cityZonesIncludingQueued < CityEconomyInvestmentPolicy::kBootstrapZoneSeed) {
        const Uint32 seed = chooseCityZone(pass, turn.pBuilder,true);
        if (seed != NONE_ID) {
            yardTurn.skipRemainingStructureLogic = true;
            yardTurn.structureRule = "city_saving_for_no_spice_bootstrap";
            const int storageSaving=CityEconomyInvestmentPolicy::cityStorageMissing(
                pass.cityStorageCapacityIncludingQueued) ? pass.cityStorageCost : 0;
            if (pass.money >= buildingCapitalCost(pass, seed)+storageSaving) {
                yardTurn.itemID = seed;
                yardTurn.structureRule = "city_no_spice_bootstrap";
            } else if (storageSaving>0 && pass.money>=storageSaving) {
                // Bank income from the lots already committed before
                // another lot consumes the vault's remaining cash.
                yardTurn.skipRemainingStructureLogic=false;
            }
            if (pass.emitStatsLog) traceDecision("city_no_spice_bootstrap", AITelemetry::Record()
                .set("item",seed).set("zones_including_queued",pass.cityZonesIncludingQueued)
                .set("seed_target",CityEconomyInvestmentPolicy::kBootstrapZoneSeed)
                .set("tax_base_eighths",pass.ownTaxBaseEighths).set("credits",pass.money)
                .set("price",purchasePrice(turn.pBuilder,seed))
                .set("lot_cost",pass.cityBootstrapLotCost).set("reserved",cityBootstrapReserve(pass))
                .set("spice_remaining",lastCalculatedSpice).set("funded",yardTurn.itemID != NONE_ID));
        }
    }
    // A structural civic cap is required infrastructure, not optional
    // growth. While the civic is missing, the valve for the zones this
    // house already owns is pinned at 0 (DuneCity::computeDemandValves),
    // so every optional purchase below buys capacity that cannot
    // develop and spends the civic's down payment doing it. It
    // therefore outranks routine protection coverage and its saving,
    // profitable-spice and opening tech, planned reactor capacity and
    // ordinary zoning. Live blackout recovery, storage overflow,
    // observed enemy aircraft and an actual dangerous-crime emergency
    // all stay above it.
    //
    // When the civic itself is not buildable yet, this orders or saves
    // for the missing link in the mod's own prerequisite chain - the
    // reason houses whose Radar was destroyed stayed capped for the
    // rest of the match. The project is charged in installments by the
    // engine out of arriving income, exactly as the reactor above is;
    // nothing here demands the full price inside a forecast window.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !yardTurn.urgentProtection && yardTurn.civicClaimsYard) {
        if (yardTurn.civicPlan.upgrade) {
            const int cost = turn.pBuilder->getUpgradeCost();
            if (campaignYardUpgradeReady(pass, turn.pBuilder)
                && cost > 0 && (pass.money >= cost || pass.cashFlow.projectedCash >= cost)) {
                yardTurn.serviceSavingHold = true;
                yardTurn.skipRemainingStructureLogic = true;
                yardTurn.structureRule = "unlock_demanded_civic";
                if (pass.money >= cost && !turn.pBuilder->isUpgrading()
                    && turn.pBuilder->getHealth() >= turn.pBuilder->getMaxHealth())
                    upgradeWithLogging(pass, turn, __LINE__);
            }
        } else {
            const Uint32 project = yardTurn.civicPlan.order;
            const bool isCivic = project == yardTurn.civicPlan.civic;
            const int price = data[project][houseID].price;
            const int foundationBudget = std::max(0, buildingCapitalCost(pass, project) - price);
            const auto funding = CityEconomyInvestmentPolicy::installmentOrder(
                pass.money, price, foundationBudget, cityBuildTicks(pass, project), pass.forecastNetIncome);
            if (funding.funded()) {
                yardTurn.skipRemainingStructureLogic = true;
                yardTurn.serviceSavingHold = funding.reserve;
                if (funding.order) {
                    turn.installmentProject = project;
                    // Execution asks only for the installment: the foundation
                    // orders are queued and charged separately before it, so
                    // demanding their cost again here would double count them.
                    turn.installmentProjectStartBudget = CityEconomyInvestmentPolicy::firstInstallment(
                        price,cityBuildTicks(pass, project));
                }
                yardTurn.itemID = funding.order ? project : NONE_ID;
                yardTurn.structureRule = yardTurn.itemID == NONE_ID
                    ? (isCivic ? "save_demanded_civic" : "save_civic_prerequisite")
                    : isCivic ? (project == Structure_Stadium ? "residential_civic" : "commercial_civic")
                    : "civic_prerequisite";
            }
        }
    }
    // Record the derived need, the clip mask it is deliberately not
    // taken from, and why this yard did or did not act on it. Emitted
    // at normal planning frequency only while a structural need
    // exists, so the next starvation report is falsifiable without
    // re-deriving the condition from demand valves.
    if (pass.civicStructuralNeed != 0) traceDecision("city_civic_demand",
        AITelemetry::Record().set("builder",turn.pBuilder->getObjectID())
            .set("structural_need",int(pass.civicStructuralNeed))
            .set("demand_clipped_now",int(pass.civicDemandClipped))
            .set("res_pop",pass.ownResPop).set("com_pop",pass.ownComPop)
            .set("res_demand",pass.ownResValve).set("com_demand",pass.ownComValve)
            .set("civic",yardTurn.civicPlan.civic).set("planned_order",yardTurn.civicPlan.order)
            .set("plan_reason",yardTurn.civicPlan.reason).set("yard_upgrade",yardTurn.civicPlan.upgrade)
            .set("already_ordered",yardTurn.civicPlan.pending)
            .set("stadium_committed",pass.itemCount[Structure_Stadium])
            .set("airport_committed",pass.itemCount[Structure_Airport])
            .set("urgent_protection",yardTurn.urgentProtection)
            .set("power_headroom",getHouse()->getProducedPower()-getHouse()->getPowerRequirement())
            .set("spendable",pass.money).set("continuing_income",pass.forecastNetIncome)
            .set("reserved",pass.civicReserveCost).set("rule",yardTurn.structureRule));
    // Honour the winning service before optional power headroom,
    // opening tech and production expansion. Required civics above and
    // actual blackout recovery stay ahead of it.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.protectionCapital && capitalPending(pass)
        && std::string_view(pass.capitalCandidates[pass.capitalChoice].kind)!="trooper_support"
        && std::string_view(pass.capitalCandidates[pass.capitalChoice].kind)!="tech_progression"
        && std::string_view(pass.capitalCandidates[pass.capitalChoice].kind)!="tech_upgrade"
        && pass.capitalCandidates[pass.capitalChoice].builder == turn.pBuilder->getObjectID()) {
        const auto& service = pass.capitalCandidates[pass.capitalChoice];
        const bool defenceUpgrade=service.kind==std::string("defence_upgrade");
        const bool boldUpgrade=service.kind==std::string("vanilla_bold_upgrade");
        const int working=std::max(0,pass.cityPlotPrice);
        if (std::string_view(service.reason)=="early_rocket"
            && int64_t(pass.money)<int64_t(service.price)+service.foundationCost+working) {
            yardTurn.skipRemainingStructureLogic=true;yardTurn.serviceSavingHold=true;
            yardTurn.structureRule="save_early_rocket";
        } else if (service.kind==std::string("expansion_upgrade") || defenceUpgrade || boldUpgrade) {
            yardTurn.skipRemainingStructureLogic=campaignYardUpgradeReady(pass, turn.pBuilder);
            yardTurn.serviceSavingHold=yardTurn.skipRemainingStructureLogic;
            yardTurn.structureRule=defenceUpgrade ? "save_defence_upgrade" : "save_expansion_upgrade";
            if (pass.money>=service.price && turn.pBuilder->getHealth()>=turn.pBuilder->getMaxHealth()
                && upgradeWithLogging(pass, turn, __LINE__)) {
                pass.capitalConsumed=true;yardTurn.structureRule=defenceUpgrade ? "defence_upgrade" : "expansion_turret_upgrade";
            }
        } else if (campaignAvailableToBuild(turn.pBuilder, service.item) && service.site.isValid()) {
            const bool prerequisite=service.kind==std::string("defence_prerequisite");
            yardTurn.itemID = pass.money >= service.price + service.foundationCost ? service.item : NONE_ID;
            yardTurn.crimeServiceSite = service.site;
            yardTurn.structureRule = yardTurn.itemID == NONE_ID
                ? (prerequisite ? "save_defence_prerequisite" : "save_city_protection")
                : (prerequisite ? "defence_prerequisite" : "city_protection");
            if (service.reason==std::string("ground_threat"))
                yardTurn.structureRule=yardTurn.itemID==NONE_ID ? "save_ground_threat" : "ground_threat";
            else if (service.kind==std::string("city_supply"))
                yardTurn.structureRule=yardTurn.itemID==NONE_ID ? "save_city_starport_supply" : "city_starport_supply";
            else if (std::string_view(service.kind)=="city_construction")
                yardTurn.structureRule=yardTurn.itemID==NONE_ID ? "save_city_construction" : "city_construction";
            else if (std::string_view(service.reason)=="early_rocket")
                yardTurn.structureRule=yardTurn.itemID==NONE_ID ? "save_early_rocket" : "early_rocket_cover";
            else if (std::string_view(service.kind)=="city_land_value_service")
                yardTurn.structureRule=yardTurn.itemID==NONE_ID
                    ? "save_city_land_value_police" : "city_land_value_police";
            yardTurn.skipRemainingStructureLogic = true;
        }
    }
    yardTurn.higherPriorityCapital = capitalPending(pass)
        && pass.capitalCandidates[pass.capitalChoice].builder == turn.pBuilder->getObjectID()
        && pass.capitalCandidates[pass.capitalChoice].score > 2600;
    // Seed each demanded part of the tax economy once the spice
    // opening is running. Optional upgrades must not monopolize a
    // single yard before residents and jobs can start developing.
    // Active air defence, dangerous crime and blackouts stay above.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !yardTurn.higherPriorityCapital && pass.cityYards == 1 && pass.itemCount[Structure_Refinery] >= 2) {
        const Uint32 seed = chooseCityZone(pass, turn.pBuilder, true, true);
        if (seed != NONE_ID) {
            if (getHouse()->getProducedPower()-getHouse()->getPowerRequirement() >= 24
                && pass.money >= buildingCapitalCost(pass, seed)) {
                yardTurn.itemID = seed;
                yardTurn.structureRule = "opening_city_seed";
            } else if (getHouse()->getProducedPower()-getHouse()->getPowerRequirement() < 24
                && !powerGenerationPending(pass)
                && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap)
                && pass.money >= buildingCapitalCost(pass, Structure_WindTrap)
                && findPlaceLocation(Structure_WindTrap).isValid()) {
                yardTurn.itemID = Structure_WindTrap;
                yardTurn.structureRule = "opening_city_power";
            }
        }
    }
    // On a rich field, keep compounding a profitable refinery's
    // included worker beyond four bays before optional construction.
    // One housing seed and the first two rockets retain their slots.
    if (yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !yardTurn.higherPriorityCapital && pass.itemCount[Structure_RocketTurret]>=2
        && openingFleetIncomplete(pass) && pass.itemCount[Structure_ZoneResidential]>0) {
        const Uint32 investment=chooseCityEconomy(pass, turn.pBuilder,false);
        if (investment==Structure_Refinery) {
            yardTurn.itemID=pass.money>=buildingCapitalCost(pass, investment) ? investment : NONE_ID;
            yardTurn.structureRule=yardTurn.itemID==NONE_ID ? "save_profitable_spice" : "profitable_spice_expansion";
            yardTurn.skipRemainingStructureLogic=true;
            yardTurn.serviceSavingHold=yardTurn.itemID==NONE_ID;
        }
    }
}

void QuantBot::chooseYardCoreEconomy(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // Protect the income/rebuild core before optional tech. Walk the
    // actual mod prerequisites and save their cost, rather than
    // waiting for enemy aircraft to reveal that the yard is unready.
    const bool familySupplier = pass.cityBoomWorkers > 0;
    const bool defenceReady = pass.itemCount[Structure_RocketTurret] >= 2 || (familySupplier && pass.cityBoomFunding);
    const bool completingCore = defenceReady && pass.missingCoreInfrastructure != NONE_ID;
    const bool openingWorkerSupplier = pass.openingSupplierDue || completingCore;
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !yardTurn.higherPriorityCapital
        && ((openingWorkerSupplier && defenceReady)
            || (!(pass.cityBoom == CityBoomKind::Greedy && pass.cityBoomFunding)
                && (pass.itemCount[Structure_Refinery] >= 3 || pass.airEngaged)
                && proactiveCoverageShortfall(pass) > 0
                && data[Structure_RocketTurret][houseID].enabled
                && data[Structure_RocketTurret][houseID].techLevel <= getHouse()->getTechLevel()))) {
        // Once basic defence exists, unlock the producer that can
        // fill the opening fleet. Starport upgrades otherwise wait
        // behind cheap lots even on a rich spice field.
        const bool supplyingWorkers = openingWorkerSupplier && defenceReady;
        const int supplierRefineries = QuantBotBuildPolicy::supplierRefineryGoal(
            familySupplier ? 2 : QuantBotBuildPolicy::kOpeningSupplierRefineries,
            pass.fleetRatios, pass.fleetRefineryTarget);
        Uint32 step = completingCore ? pass.missingCoreInfrastructure : supplyingWorkers
            ? (pass.itemCount[Structure_Refinery] < supplierRefineries ? Structure_Refinery
                : pass.starportMarketAvailable ? Structure_StarPort : Structure_HeavyFactory)
            : Structure_RocketTurret;
        if (!supplyingWorkers && !hasPowerBufferForTurret(pass)) step = Structure_WindTrap;
        if (completingCore && data[step][houseID].power>
            getHouse()->getProducedPower()-getHouse()->getPowerRequirement()) step=Structure_WindTrap;
        for (int depth=0; depth<Structure_LastID && step!=NONE_ID; ++depth) {
            if (!data[step][houseID].enabled || data[step][houseID].techLevel>getHouse()->getTechLevel()) break;
            if (step!=Structure_RocketTurret && pass.itemCount[step]>getHouse()->getNumItems(step)) break;
            if (campaignAvailableToBuild(turn.pBuilder,step)) {
                int coverage=0;
                const Coord site=step==Structure_RocketTurret
                    ? findCityTurretPlaceLocation(step,&coverage) : findPlaceLocation(step);
                if (site.isValid() && (step!=Structure_RocketTurret || coverage>0)) {
                    const int cost=buildingCapitalCost(pass, step);
                    if ((pass.money>=cost || pass.cashFlow.projectedCash>=cost)
                        && spendingAdmits(pass,step,cost)) {
                        yardTurn.itemID=pass.money>=cost ? step : NONE_ID;
                        if (yardTurn.itemID!=NONE_ID) yardTurn.crimeServiceSite=site;
                        yardTurn.serviceSavingHold=yardTurn.itemID==NONE_ID && proactiveSavingHold(pass, cost);
                        yardTurn.skipRemainingStructureLogic=true;
                        yardTurn.structureRule=supplyingWorkers ? (yardTurn.itemID==NONE_ID ? "save_opening_supplier" : "opening_supplier")
                            : yardTurn.itemID==NONE_ID ? "save_core_defence" : "core_defence";
                    }
                }
                break;
            }
            if (turn.pBuilder->getCurrentUpgradeLevel()<data[step][houseID].upgradeLevel
                && turn.pBuilder->getMaxUpgradeLevel()>=data[step][houseID].upgradeLevel) {
                const int cost=turn.pBuilder->getUpgradeCost();
                if (campaignYardUpgradeReady(pass, turn.pBuilder)
                    && cost>0 && (pass.money>=cost || pass.cashFlow.projectedCash>=cost)
                    && spendingAdmits(pass,turn.pBuilder->getItemID(),cost,true)) {
                    yardTurn.serviceSavingHold=proactiveSavingHold(pass, cost);yardTurn.skipRemainingStructureLogic=true;
                    yardTurn.structureRule=supplyingWorkers ? "unlock_opening_supplier" : "unlock_core_defence";
                    if (pass.money>=cost && !turn.pBuilder->isUpgrading()
                        && turn.pBuilder->getHealth()>=turn.pBuilder->getMaxHealth()) upgradeWithLogging(pass, turn, __LINE__);
                }
                break;
            }
            Uint32 missing=NONE_ID;
            for (int prerequisite=Structure_FirstID;prerequisite<=Structure_LastID;++prerequisite)
                if (data[step][houseID].prerequisiteStructuresSet[prerequisite]
                    && getHouse()->getNumItems(prerequisite)==0) {missing=prerequisite;break;}
            step=missing;
        }
    }
    // 1c. Cover zone maturation/recovery and queued consumers as
    // well as the normal reserve. Keep one generator in flight.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && currentGame && currentGame->isCitySimEnabled()
        && pass.itemCount[Structure_Refinery] >= QuantBotBuildPolicy::openingSpiceRefineries(pass.spiceHarvesterTarget)) {
        const int produced  = getHouse()->getProducedPower();
        const int required  = getHouse()->getPowerRequirement();
        const int buffer    = produced - required;
        const int targetBuffer = pass.cityPowerReserve;
        if (required > 0 && buffer < targetBuffer) {
            // Prefer an affordable nuclear plant for capacity; the shared
            // investment policy below retains cheap wind for small starts.
            if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
                && pass.money >= data[Structure_NuclearPlant][houseID].price
                && findPlaceLocation(Structure_NuclearPlant).isValid()) {
                yardTurn.itemID = Structure_NuclearPlant; yardTurn.structureRule = "power";
                logDebug("CITY-POWER: Building Nuclear Plant (buffer=%d, target=%d, required=%d)",
                         buffer, targetBuffer, required);
            } else if (((!powerGenerationPending(pass) || !getHouse()->hasPower())
                    && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))
                && findPlaceLocation(Structure_WindTrap).isValid()) {
                // A reactor already in flight normally satisfies the one
                // generator this rule keeps pending. An actual blackout is
                // different: the reactor is charged in installments out of
                // income the blackout itself is destroying, so waiting for
                // it can starve its own funding indefinitely. Cheap wind is
                // buildable now and produceItemWithLogging's emergency
                // generator path pays for it even with the reactor's
                // obligation booked, so recovery never waits for capacity.
                yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
                logDebug("CITY-POWER: Building Windtrap (no Nuclear available, buffer=%d, target=%d, blackout=%d)",
                         buffer, targetBuffer, getHouse()->hasPower() ? 0 : 1);
            }
        }
    }
    // Accumulate reactor funds before optional orders consume them.
    // An actual blackout can still buy an immediately affordable windtrap.
    if (pass.nuclearPlan && !(pass.protectionCapital && capitalPending(pass))
        && getHouse()->hasPower() && !powerGenerationPending(pass)
        && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant)
        && (yardTurn.itemID == NONE_ID || yardTurn.itemID == Structure_WindTrap || yardTurn.itemID == Structure_NuclearPlant)
        && findPlaceLocation(Structure_NuclearPlant).isValid()) {
        // The house still has power here - this is planned capacity, not
        // a blackout - so the reactor can be ordered on a down payment and
        // charged in installments like any other order. An actual shortfall
        // is answered above, where an immediately affordable windtrap still
        // wins, so emergency power never waits for a reactor's instalments.
        const int price = data[Structure_NuclearPlant][houseID].price;
        const int foundationBudget = std::max(0, buildingCapitalCost(pass, Structure_NuclearPlant) - price);
        const auto funding = CityEconomyInvestmentPolicy::installmentOrder(
            pass.money, price, foundationBudget, cityBuildTicks(pass, Structure_NuclearPlant),
            pass.forecastNetIncome);
        if (funding.funded() && spendingAdmits(pass,Structure_NuclearPlant,price+foundationBudget)) {
            yardTurn.skipRemainingStructureLogic = true;
            yardTurn.serviceSavingHold = funding.reserve;
            if (funding.order) {
                turn.installmentProject = Structure_NuclearPlant;
                // Execution asks only for the installment: the foundation
                // orders are queued and charged separately before it, so
                // demanding their cost again here would double count them.
                turn.installmentProjectStartBudget = CityEconomyInvestmentPolicy::firstInstallment(
                    price,cityBuildTicks(pass, Structure_NuclearPlant));
            }
            yardTurn.itemID = funding.order ? Structure_NuclearPlant : NONE_ID;
            yardTurn.structureRule = yardTurn.itemID == NONE_ID ? "save_nuclear_growth" : "nuclear_growth_investment";
        }
        if (pass.emitStatsLog) traceDecision("nuclear_investment",AITelemetry::Record()
            .set("funded",yardTurn.itemID != NONE_ID).set("cash",pass.money)
            .set("price",price).set("foundation_budget",foundationBudget)
            .set("start_budget",CityEconomyInvestmentPolicy::productionStartBudget(
                price,foundationBudget,cityBuildTicks(pass, Structure_NuclearPlant)))
            .set("continuing_income",pass.forecastNetIncome).set("saving",funding.reserve)
            .set("reserve",pass.cityPowerReserve));
    }
    // Restore a lost heavy production line before optional growth.
    // Walk missing prerequisites (e.g. the light factory lost in the
    // same attack); pending buildings prevent duplicate orders.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_HeavyFactory] == 0
        && getHouse()->getNumLostItems(Structure_HeavyFactory) > 0
        && data[Structure_HeavyFactory][houseID].enabled
        && data[Structure_HeavyFactory][houseID].techLevel <= getHouse()->getTechLevel()) {
        Uint32 step = Structure_HeavyFactory;
        for (int depth = 0; step != NONE_ID && depth < Structure_LastID; ++depth) {
            if (pass.itemCount[step] > 0) {
                yardTurn.skipRemainingStructureLogic = true;
                yardTurn.structureRule = "heavy_recovery_pending";
                break;
            }
            if (campaignAvailableToBuild(turn.pBuilder,step)) {
                if (findPlaceLocation(step).isValid()) {
                    yardTurn.skipRemainingStructureLogic = true;
                    yardTurn.structureRule = "save_heavy_recovery";
                    if (pass.money >= data[step][houseID].price) {
                        yardTurn.itemID = step;
                        yardTurn.structureRule = "heavy_production_recovery";
                    }
                }
                break;
            }
            Uint32 prerequisite = NONE_ID;
            for (int i = Structure_FirstID; i <= Structure_LastID; ++i)
                if (data[step][houseID].prerequisiteStructuresSet[i]
                    && getHouse()->getNumItems(i) == 0) { prerequisite = i; break; }
            step = prerequisite;
        }
    }
    if (yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.fundedFactoryOpening) {
        Uint32 step=Structure_HeavyFactory;
        for (int depth=0;step!=NONE_ID && depth<Structure_LastID;++depth) {
            if (pass.itemCount[step]>0) {
                // A pending prerequisite will complete normally; let
                // other yards use their own slots for useful growth.
                break;
            }
            if (campaignAvailableToBuild(turn.pBuilder,step)) {
                if (pass.money>=data[step][houseID].price && findPlaceLocation(step).isValid()) {
                    yardTurn.itemID=step;yardTurn.structureRule="funded_factory_opening";
                    yardTurn.skipRemainingStructureLogic=true;
                }
                break;
            }
            Uint32 prerequisite=NONE_ID;
            for (int i=Structure_FirstID;i<=Structure_LastID;++i)
                if (data[step][houseID].prerequisiteStructuresSet[i]
                    && getHouse()->getNumItems(i)==0) {prerequisite=i;break;}
            step=prerequisite;
        }
    }
    // Starport opening: four income-producing refineries, the port,
    // then its repair support before optional factories. Small/spice-poor
    // maps use fewer workers; missions that lock the port keep their
    // normal early-tech progression. Authored campaign rebuild lists
    // are handled above and do not acquire extra opening structures.
    // This is a spice-income ladder: income-producing refineries,
    // the port, then its repair support. On a city map whose spice
    // cannot support a worker that premise is false - the refinery
    // earns nothing and the port's prerequisite walk charges the
    // whole grant to it. Wait for the city's own tax base to fund
    // the port; the ladder then proceeds unchanged, prerequisites
    // included, so military imports stay reachable.
    const bool expensiveStarportOpening = data[Structure_HeavyFactory][houseID].enabled
        && data[Structure_HeavyFactory][houseID].techLevel <= getHouse()->getTechLevel()
        && data[Structure_StarPort][houseID].price > data[Structure_HeavyFactory][houseID].price * 2;
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !cityBootstrapNeeded(pass)
        && pass.starportMarketAvailable && !pass.fundedFactoryOpening
        && !expensiveStarportOpening
        && data[Structure_StarPort][houseID].enabled
        && getHouse()->getTechLevel() >= data[Structure_StarPort][houseID].techLevel) {
        Uint32 step = NONE_ID;
        if (getHouse()->getNumItems(Structure_StarPort) == 0) {
            // CampaignHelperOpeningRefineries (default 6): its bounded goal replaces the four.
            const int refineryGoal = pass.campaignHelperOpeningRefineries > 0 ? pass.campaignHelperOpeningRefineries
                : QuantBotBuildPolicy::supplierRefineryGoal(
                    std::min(QuantBotBuildPolicy::kOpeningSupplierRefineries, pass.mapSpiceHarvesterTarget),
                    pass.fleetRatios, pass.fleetRefineryTarget);
            const bool campaignFactory = botConfig().force.campaignFactoryBeforeStarport
                && campaignEconomySupport() && lastCalculatedSpice > 0
                && pass.itemCount[Structure_LightFactory] == 0
                && pass.itemCount[Structure_HeavyFactory] == 0
                && data[Structure_LightFactory][houseID].enabled
                && getHouse()->getTechLevel() >= data[Structure_LightFactory][houseID].techLevel;
            // CampaignHelperEarlyStarport (default off): the port once that many refineries
            // are built or queued; the rest of the goal follows the port (below).
            const int portRefineries = pass.campaignHelperEarlyStarport > 0
                ? std::min(pass.campaignHelperEarlyStarport, refineryGoal) : refineryGoal;
            step = pass.itemCount[Structure_Refinery] < portRefineries ? Structure_Refinery
                : campaignFactory ? Structure_LightFactory
                : pass.vanillaFfaStarportDeferred ? NONE_ID : Structure_StarPort;
            if (step == NONE_ID && pass.vanillaFfaWaveCapitalReserve > 0)
                step = Structure_RepairYard;
        } else if (pass.campaignHelperEarlyStarport > 0
            && pass.itemCount[Structure_Refinery] < (pass.campaignHelperOpeningRefineries > 0
                ? pass.campaignHelperOpeningRefineries : QuantBotBuildPolicy::supplierRefineryGoal(
                    std::min(QuantBotBuildPolicy::kOpeningSupplierRefineries, pass.mapSpiceHarvesterTarget),
                    pass.fleetRatios, pass.fleetRefineryTarget))) {
            // CampaignHelperEarlyStarport: the port came early; finish the opening
            // refineries before its Repair Yard.
            step = Structure_Refinery;
        } else if (getHouse()->getNumItems(Structure_RepairYard) == 0
            && repairYardAdmitted(pass)
            && data[Structure_RepairYard][houseID].enabled
            && getHouse()->getTechLevel() >= data[Structure_RepairYard][houseID].techLevel) {
            step = Structure_RepairYard;
        } else if (!repairYardAdmitted(pass)
            && !(botConfig().force.mediumClassic >= 1 && difficulty == Difficulty::Medium
                 && gameMode == GameMode::Custom && !campaignPolicyApplies())
            && pass.itemCount[Structure_HeavyFactory] == 0
            && data[Structure_HeavyFactory][houseID].enabled
            && getHouse()->getTechLevel() >= data[Structure_HeavyFactory][houseID].techLevel) {
            // Medium builds no repair yard of its own, but the yard was also this
            // ladder's only way to the light factory and so to vehicle production:
            // walk to the heavy factory instead (7P FFA: Medium idle with 17
            // harvesters and no factory, docs/ai-scenario-matrix.md). MediumClassic
            // 1-2 (default off) keeps the 1.0.807 Custom Medium opening without it.
            step = Structure_HeavyFactory;
        }
        // Walk missing prerequisites, stopping at a pending build.
        // This uses each mod's actual tech tree, without adding heavy
        // or high-tech factories unless that tree requires them.
        for (int depth = 0; step != NONE_ID && depth < Structure_LastID; ++depth) {
            if (pass.itemCount[step] > 0 && step != Structure_Refinery) {
                yardTurn.skipRemainingStructureLogic = true;
                yardTurn.structureRule = "starport_opening_pending";
                break;
            }
            if (campaignAvailableToBuild(turn.pBuilder,step)) {
                if (findPlaceLocation(step).isValid()
                    && (!pass.techSavings || spendingAdmits(pass,step,buildingCapitalCost(pass,step)))) {
                    yardTurn.skipRemainingStructureLogic = true;
                    yardTurn.structureRule = "starport_opening";
                    if (pass.money >= data[step][houseID].price) yardTurn.itemID = step;
                    // Keep the next worker supplier's savings intact.
                    // Cheap fallback zoning otherwise spends them
                    // every pass and postpones the opening fleet.
                    yardTurn.serviceSavingHold = yardTurn.itemID == NONE_ID && openingFleetIncomplete(pass)
                        && getHouse()->getNumItems(Structure_StarPort) == 0
                        && proactiveSavingHold(pass, data[step][houseID].price);
                }
                break;
            }
            Uint32 prerequisite = NONE_ID;
            for (int i = Structure_FirstID; i <= Structure_LastID; ++i) {
                if (data[step][houseID].prerequisiteStructuresSet[i]
                    && getHouse()->getNumItems(i) == 0) { prerequisite = i; break; }
            }
            step = prerequisite;
        }
    }
    // CampaignHelperRefineryGoal (default 8): with its Repair Yard standing (or none it can
    // build) the support house adds refineries up to the goal, back to back as cash allows, ahead
    // of optional structures and its first Heavy Factory. Without a site the yard runs on.
    if (pass.campaignHelperRefineryGoal > 0
        && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_Refinery] < pass.campaignHelperRefineryGoal
        && campaignAvailableToBuild(turn.pBuilder, Structure_Refinery)
        && findPlaceLocation(Structure_Refinery).isValid()
        && (!pass.techSavings || spendingAdmits(pass, Structure_Refinery,
            buildingCapitalCost(pass, Structure_Refinery)))) {
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.structureRule = "campaign_helper_refinery_goal";
        if (pass.money >= buildingCapitalCost(pass, Structure_Refinery)) yardTurn.itemID = Structure_Refinery;
    }
}

void QuantBot::chooseYardHelperBeeline(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    const int house = getHouse()->getHouseID();
    const auto& data = currentGame->objectData.data;
    // Replaces whatever startYardSelection chose (silo, capital); nothing else may use the yard.
    yardTurn.itemID = NONE_ID;
    yardTurn.crimeServiceSite = Coord::Invalid();
    yardTurn.serviceSavingHold = false;
    yardTurn.skipRemainingStructureLogic = true;
    yardTurn.structureRule = "helper_beeline_blocked";
    if (turn.pBuilder->getProductionQueueSize() > 0 || turn.pBuilder->isUpgrading()) {
        yardTurn.structureRule = "helper_beeline_busy";
        return;
    }
    // The one windtrap needed to place anything comes first; then the ladder's goal, walking
    // its missing prerequisites as chooseYardCoreEconomy does and stopping at a pending one.
    Uint32 step = pass.itemCount[Structure_WindTrap] == 0
        && campaignAvailableToBuild(turn.pBuilder, Structure_WindTrap)
        ? Uint32(Structure_WindTrap) : pass.campaignHelperBeelineGoal;
    for (int depth = 0; step != NONE_ID && depth < Structure_LastID; ++depth) {
        if (pass.itemCount[step] > 0 && step != Structure_Refinery) {
            yardTurn.structureRule = "helper_beeline_pending";
            break;
        }
        if (campaignAvailableToBuild(turn.pBuilder, step)) {
            if (findPlaceLocation(step).isValid()) {
                const bool funded = pass.money >= buildingCapitalCost(pass, step);
                yardTurn.itemID = funded ? step : NONE_ID;
                yardTurn.serviceSavingHold = !funded;
                yardTurn.structureRule = funded ? "helper_beeline" : "save_helper_beeline";
            } else {
                yardTurn.structureRule = "helper_beeline_no_site";
            }
            break;
        }
        Uint32 prerequisite = NONE_ID;
        for (int item = Structure_FirstID; item <= Structure_LastID; ++item)
            if (data[step][house].prerequisiteStructuresSet[item]
                && getHouse()->getNumItems(item) == 0) { prerequisite = item; break; }
        // Every prerequisite stands, so the step waits for this yard's next upgrade level.
        if (prerequisite == NONE_ID && data[step][house].builder == int(turn.pBuilder->getItemID())
            && data[step][house].upgradeLevel > turn.pBuilder->getCurrentUpgradeLevel()) {
            yardTurn.structureRule = upgradeWithLogging(pass, turn, __LINE__)
                ? "helper_beeline_upgrade" : "save_helper_beeline_upgrade";
            break;
        }
        step = prerequisite;
    }
    if (pass.emitStatsLog && AITelemetry::log().enabled())
        traceDecision("helper_beeline", AITelemetry::Record().set("builder", turn.pBuilder->getObjectID())
            .set("goal", pass.campaignHelperBeelineGoal).set("step", step).set("item", yardTurn.itemID)
            .set("rule", yardTurn.structureRule).set("spendable", pass.money));
}

void QuantBot::chooseYardCityOpening(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // Low-spice economy: skip additional refineries, pivot to R/I/C zones
    yardTurn.lowSpiceEconomy = (lastCalculatedSpice < 500);
    yardTurn.isCitySim = (currentGame && currentGame->isCitySimEnabled());

    // The first refinery supplies income and unlocks the tech tree.
    // Further processing capacity competes with demanded tax growth.
    const int openingRefineries = QuantBotBuildPolicy::openingSpiceRefineries(pass.spiceHarvesterTarget);
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.isCitySim
        && pass.spiceEconomyViable
        && pass.itemCount[Structure_Refinery] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_Refinery)
        && findPlaceLocation(Structure_Refinery).isValid()) {
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.structureRule = "city_saving_for_spice_opening";
        if (pass.money >= data[Structure_Refinery][houseID].price) {
            yardTurn.itemID = Structure_Refinery;
            yardTurn.structureRule = "city_spice_opening";
        }
        if (pass.emitStatsLog) traceDecision("city_spice_opening", AITelemetry::Record()
            .set("target",openingRefineries).set("refineries",pass.itemCount[Structure_Refinery])
            .set("spice_share",pass.spiceShare).set("credits",pass.money)
            .set("price",data[Structure_Refinery][houseID].price).set("funded",yardTurn.itemID != NONE_ID));
    }
    // InfantryInMix: a city house with a measured infantry share and no Barracks or WOR builds its first one
    // (Atreides never had one: the city AI built a WOR only for TrooperSupport, and Atreides have no WOR).
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled) {
        const Uint32 first = infantryFirstProducer(pass, turn.pBuilder);
        if (first != NONE_ID && findPlaceLocation(first).isValid()) {
            yardTurn.itemID = first; yardTurn.structureRule = "infantry_first_producer";
            SDL_Log("INFANTRY_LANE: event=first house=%d producer=%u share_bps=%d cycle=%u", getHouse()->getHouseID(),
                first, pass.infantryPercent * 100, currentGame->getGameCycleCount());
        }
    }

    // One demanded residential plot hedges spice income immediately.
    // After that, buy the better return until the small opening
    // economy exists; don't force a commercial/industrial seed.
    const int openingZones = pass.itemCount[Structure_ZoneResidential]
        + pass.itemCount[Structure_ZoneCommercial] + pass.itemCount[Structure_ZoneIndustrial];
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.isCitySim
        && pass.itemCount[Structure_Refinery] > 0
        && pass.itemCount[Structure_HeavyFactory] == 0
        && ((pass.itemCount[Structure_ZoneResidential] == 0 && pass.ownResValve>0)
            || ((pass.brutalCityEconomy || openingZones<6) && pass.itemCount[Structure_Refinery]<openingRefineries))) {
        const Uint32 investment = chooseCityEconomy(pass, turn.pBuilder,true);
        if (investment != NONE_ID && (!pass.brutalCityEconomy || investment == Structure_Refinery
            || pass.itemCount[Structure_ZoneResidential] == 0)) {
            yardTurn.skipRemainingStructureLogic = true;
            yardTurn.structureRule = "city_saving_for_opening_investment";
            if (pass.money>=data[investment][houseID].price) {
                yardTurn.itemID=investment;
                yardTurn.structureRule="city_opening_investment";
            }
        }
    }

    // After the seed economy, save for the first vehicle factory and
    // its available prerequisite. Cheap zoning must not spend that
    // money afresh on every tick. Unavailable/unplaceable tech does
    // not reserve cash, and essential power above still takes priority.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.isCitySim
        && pass.itemCount[Structure_Refinery] > 0
        && pass.itemCount[Structure_HeavyFactory] == 0
        && (pass.itemCount[Structure_ZoneResidential] > 0 || pass.ownResValve<=0)) {
        for (Uint32 candidate : {Structure_HeavyFactory, Structure_Radar, Structure_LightFactory}) {
            // A committed light factory already supplies the MCV opening.
            // Do not reserve its military cash for optional heavy tech first.
            if (pass.rushMcvArmySpending && candidate != Structure_LightFactory
                && !(candidate == Structure_Radar && pass.mcvVisibleThreat > 0)) continue;
            if (pass.itemCount[candidate] > 0 || !campaignAvailableToBuild(turn.pBuilder,candidate)
                || !findPlaceLocation(candidate).isValid()) continue;
            yardTurn.skipRemainingStructureLogic = true;
            yardTurn.structureRule = "city_saving_for_vehicle_production";
            if (pass.money >= data[candidate][houseID].price) {
                yardTurn.itemID = candidate;
                yardTurn.structureRule = "city_vehicle_production_bootstrap";
            }
            if (pass.emitStatsLog) traceDecision("city_bootstrap_reserve", AITelemetry::Record()
                .set("item",candidate).set("price",data[candidate][houseID].price)
                .set("credits",pass.money).set("funded",yardTurn.itemID != NONE_ID));
            break;
        }
    }

    // Cash already harvested but trapped at unloading bays takes
    // priority over optional civic/defence/zoning investments.
    if(yardTurn.itemID==NONE_ID&&!yardTurn.skipRemainingStructureLogic&&pass.unloadingBacklog) {
        const Uint32 investment=yardTurn.isCitySim ? chooseCityEconomy(pass, turn.pBuilder,false) : Uint32(Structure_Refinery);
        if(investment==Structure_Refinery && campaignAvailableToBuild(turn.pBuilder,investment)
            && findPlaceLocation(investment).isValid()) {
            yardTurn.skipRemainingStructureLogic=true;
            yardTurn.itemID=pass.money>=data[investment][houseID].price?investment:NONE_ID;
            yardTurn.structureRule="city_refinery_capacity";
        }
    }

    // The demanded-civic rule used to sit here, below routine
    // protection saving, profitable-spice/opening tech and planned
    // reactor capacity. In a contested city those branches win every
    // pass, so it was never reached and the city stayed capped. It now
    // runs above them; see "A structural civic cap is required
    // infrastructure" earlier in this chain.

    // Proactively cover the whole city, not just the first two
    // factories. Planned turrets count, so parallel yards fill gaps.
    // Preserve the opening worker investment and interleave peaceful
    // coverage with growth; observed enemy aircraft make it urgent.
    // Observed aircraft are a present loss, not a growth trade-off:
    // do not make that coverage wait for the opening worker fleet,
    // a heavy factory or a spare zone's price. Peaceful coverage
    // keeps interleaving with growth on the established terms.
    // A wing counted from the enemy's item list is a plan; aircraft
    // that have reached our buildings are the present loss.
    const bool airThreatSeen = pass.airEngaged;
    // An uncovered yard, refinery or factory is the same kind of
    // present loss as an enemy wing: it does not wait for the
    // opening worker fleet, a heavy factory or a spare zone's price.
    // Deepening the overlap on assets already covered does.
    yardTurn.coreShortfall = yardTurn.isCitySim ? proactiveCoverageShortfall(pass) : 0;
    const bool coreDefenceDue = airThreatSeen
        || (yardTurn.coreShortfall > 0 && pass.uncoveredCoreAssets > 0);
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.isCitySim
        && !yardTurn.higherPriorityCapital
        && (!(pass.cityBoom == CityBoomKind::Greedy && pass.cityBoomFunding) || pass.airEngaged
            || pass.groundThreatAsset.isValid())
        && (coreDefenceDue
            || (!openingWorkersNeeded(pass) && pass.itemCount[Structure_HeavyFactory] > 0
                && nonServiceConstructionOrders >= 3))
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && hasPowerBufferForTurret(pass)
        && pass.money >= data[Structure_RocketTurret][houseID].price
            + (coreDefenceDue ? 0 : data[Structure_ZoneResidential][houseID].price)) {
        int uncoveredWeight=0;
        const Coord site=findCityTurretPlaceLocation(Structure_RocketTurret,&uncoveredWeight);
        if(site.isValid() && uncoveredWeight>0) {
            yardTurn.itemID=Structure_RocketTurret;
            yardTurn.crimeServiceSite=site;
            yardTurn.structureRule="base_air_coverage";
            yardTurn.skipRemainingStructureLogic=true; // Do not replace this funded coverage slot with optional tech.
            traceDecision("base_air_coverage",AITelemetry::Record()
                .set("x",site.x).set("y",site.y).set("uncovered_building_weight",uncoveredWeight)
                .set("core_coverage_shortfall",yardTurn.coreShortfall).set("coverage_tier",pass.coverageTier)
                .set("coverage_turret_cap",RocketTurretPolicy::coverageTurretCap(pass.coverageDemand))
                .set("uncovered_core_assets",pass.uncoveredCoreAssets).set("air_engaged",pass.airEngaged)
                .set("enemy_aircraft",yardTurn.maxEnemyOrnithopters));
        }
    }

    // Unlock the first transport before extra ground production.
    // Save the actual factory price; high cash thresholds delayed this
    // until 3-5 heavy factories in 638. Never reserve an impossible site.
    const bool firstTransport = needsFirstTransport(pass);
    const bool firstHighTechSite = firstTransport && pass.itemCount[Structure_HighTechFactory] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_HighTechFactory)
        && findPlaceLocation(Structure_HighTechFactory).isValid();
    yardTurn.holdExtraHeavy = !pass.fundedCityProduction && (openingWorkersNeeded(pass) || (firstTransport
        && (firstHighTechSite || pass.carryallBuildAvailable || pass.itemCount[Structure_HighTechFactory]
            > getHouse()->getNumItems(Structure_HighTechFactory))));
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && firstHighTechSite) {
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.structureRule = "save_first_transport_factory";
        if (pass.money >= data[Structure_HighTechFactory][houseID].price) {
            yardTurn.itemID = Structure_HighTechFactory;
            yardTurn.structureRule = "first_transport_factory";
        }
    }
}

void QuantBot::chooseYardServicesAndRefineries(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // Ongoing economic expansion uses the same comparison after
    // essential services and military infrastructure below.
    // Occupied zones are exactly the buildings that supply rebels to
    // an outbreak, so they are the right denominator. Count the
    // moderate band as well: that is the population still climbing
    // towards the dangerous band and the last chance to prevent it.
    yardTurn.developedZones = 0; yardTurn.dangerousZones = 0; yardTurn.moderateZones = 0;
    if (yardTurn.isCitySim) {
        const auto* sim = currentGame->getCitySimulation();
        if (sim && sim->isInitialized()) {
            for (const auto* structure : getStructureList()) {
                const auto* zone = dynamic_cast<const ZoneStructure*>(structure);
                if (!zone || zone->getOwner() != getHouse() || zone->getHealth() <= 0) continue;
                const Coord p = zone->getLocation();
                if (!getMap().tileExists(p.x, p.y)
                    || DuneCity::getStructurePopulation(zone,getMap().getTile(p.x,p.y)->getCityZoneDensity()) == 0) continue;
                ++yardTurn.developedZones;
                const int zoneCrime = sim->getCrimeRateMap().worldGet(p.x, p.y);
                if (zoneCrime >= DuneCity::kCrimeDangerousThreshold) ++yardTurn.dangerousZones;
                else if (zoneCrime >= 128) ++yardTurn.moderateZones;
            }
        }
    }
    yardTurn.serviceInterval = QuantBotBuildPolicy::crimeServiceOrderInterval(
        yardTurn.developedZones, yardTurn.dangerousZones, yardTurn.moderateZones);
    yardTurn.serviceEvaluated = false;
    // The scorer used to refuse to even look while the till held
    // less than a station, so a demanded service disappeared from
    // the pass and the yard spent the same cash on a cheap plot —
    // the city then never reached the price and crime ran to an
    // outbreak. Evaluate at the service price, then keep the budget
    // when the forecast can actually reach it inside the horizon.
    yardTurn.servicePriceFloor = std::max(data[Structure_PoliceStation][houseID].price,
        data[Structure_RocketTurret][houseID].price);
    // A turret that repays its entire cost through land-value tax
    // alone earns an early investment slot when it also reduces
    // existing crime and improves residential/commercial value.
    // Keep cash for harvesters/refineries and a combat unit; cap the
    // frequency so it cannot monopolise the construction yards.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.isCitySim
        && pass.itemCount[Structure_HeavyFactory] > 0
        && yardTurn.serviceInterval != 2 // Widespread dangerous crime still gets the strongest service comparison first.
        && QuantBotBuildPolicy::crimeServiceOrderDue(3, nonServiceConstructionOrders)
        && selectCityServiceInvestment(turn.pBuilder,
            std::max(0,pass.money-pass.cityWorkingReserve), false,
            yardTurn.itemID, yardTurn.crimeServiceSite, true)) {
        yardTurn.structureRule = "turret_land_value_investment";
    }
    if (QuantBotBuildPolicy::crimeServiceOrderDue(yardTurn.serviceInterval, nonServiceConstructionOrders))
        selectCrimeService(pass, turn, yardTurn, "city_crime_reserved_order");
    // 2. Refinery (if 0) — non-city-sim path; city sim handles refineries above.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !yardTurn.isCitySim
        && pass.itemCount[Structure_Refinery] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_Refinery)
        && findPlaceLocation(Structure_Refinery).isValid()) {
        yardTurn.itemID = Structure_Refinery; yardTurn.structureRule = "refinery_economy";
    }

    // Light-first opening (Rush tempo, or the test rush style; docs/ai-play-styles.md):
    // light production right after the first refinery, ahead of repairs, radar and the
    // heavy factory.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && !yardTurn.isCitySim
        && lightFirstOpening()
        && pass.itemCount[Structure_LightFactory] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_LightFactory)
        && pass.money > 500) {
        yardTurn.itemID = Structure_LightFactory; yardTurn.structureRule = "style_light_first";
    }
    // Establish repairs before more factories/tech consume the opening
    // grant. Count queued yards to avoid duplicate orders from parallel CYs.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && gameMode == GameMode::Custom && repairYardAdmitted(pass)
        && !openingWorkersNeeded(pass)
        && pass.itemCount[Structure_RepairYard] < pass.repairBaseline
        && getAIRefineryBays() > 0
        && pass.money >= data[Structure_RepairYard][houseID].price + 1000
        && campaignAvailableToBuild(turn.pBuilder,Structure_RepairYard)
        && findPlaceLocation(Structure_RepairYard).isValid()) {
        yardTurn.itemID = Structure_RepairYard;
        yardTurn.structureRule = "early_repair_capacity";
    }
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.fleetRatios
        && pass.itemCount[Structure_Refinery] < pass.fleetRefineryTarget
        && pass.money >= buildingCapitalCost(pass, Structure_Refinery) + 300
        && getHouse()->hasPower()
        && campaignAvailableToBuild(turn.pBuilder, Structure_Refinery)
        && findPlaceLocation(Structure_Refinery).isValid()) {
        yardTurn.itemID = Structure_Refinery;
        yardTurn.structureRule = "fleet_ratio_capacity";
    }


    // A house without heavy industry gets its army's producers right after its second refinery.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.lightWarfare
        && pass.itemCount[Structure_Refinery] >= 2)
        for (const Uint32 producer : {Structure_LightFactory, Structure_WOR, Structure_Barracks})
            if (pass.itemCount[producer] == 0 && campaignAvailableToBuild(turn.pBuilder, producer)
                && findPlaceLocation(producer).isValid()) {
                yardTurn.itemID = producer; yardTurn.structureRule = "light_warfare_production";
                break;
            }
    // 3. Refinery (ratio: 1 refinery per 3 harvesters) — non-city-sim only.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !yardTurn.isCitySim
        && !yardTurn.lowSpiceEconomy
        && pass.itemCount[Structure_Refinery] < (pass.vanillaEconomy
            ? QuantBotBuildPolicy::desiredSpiceRefineries(pass.spiceHarvesterTarget, pass.itemCount[Unit_Harvester])
                + style().extraRefineries
            : pass.itemCount[Unit_Harvester] / 3)
        && campaignAvailableToBuild(turn.pBuilder,Structure_Refinery)
        && !(gameMode == GameMode::Campaign && (difficulty!=Difficulty::Medium || initialItemCount[Structure_RepairYard]>0) && pass.itemCount[Structure_Refinery] >= 2 && pass.itemCount[Structure_RepairYard] == 0 && currentGame && getHouse()->getTechLevel() >= 5)
        && findPlaceLocation(Structure_Refinery).isValid()) {
        yardTurn.itemID = Structure_Refinery; yardTurn.structureRule = "refinery_economy";
    }
    // 4. Refinery (< 4, money < 2000) — non-city-sim only.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !yardTurn.isCitySim
        && !yardTurn.lowSpiceEconomy
        && gameMode != GameMode::Campaign
        && pass.itemCount[Structure_Refinery] < 4
        && campaignAvailableToBuild(turn.pBuilder,Structure_Refinery)
        && pass.money < 2000
        && findPlaceLocation(Structure_Refinery).isValid()) {
        yardTurn.itemID = Structure_Refinery; yardTurn.structureRule = "refinery_economy";
    }
}

void QuantBot::selectCrimeService(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn, const char* rule) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    if (yardTurn.itemID != NONE_ID || yardTurn.skipRemainingStructureLogic || !yardTurn.isCitySim || yardTurn.serviceEvaluated) return;
    yardTurn.serviceEvaluated = true;
    const bool selected = selectCityServiceInvestment(turn.pBuilder,
        std::max(pass.money, yardTurn.servicePriceFloor),
        yardTurn.serviceInterval > 0, yardTurn.itemID, yardTurn.crimeServiceSite);
    const int price = selected ? data[yardTurn.itemID][houseID].price : 0;
    const bool shortOfPrice = selected && pass.money < price;
    if (shortOfPrice) {
        yardTurn.serviceSavingHold = yardTurn.dangerousZones>0 && pass.cashFlow.projectedCash >= price;
        yardTurn.itemID = NONE_ID;
        yardTurn.crimeServiceSite = Coord::Invalid();
        yardTurn.structureRule = yardTurn.serviceSavingHold ? "save_city_service" : yardTurn.structureRule;
        yardTurn.skipRemainingStructureLogic = yardTurn.serviceSavingHold;
    } else if (selected) yardTurn.structureRule = rule;
    traceDecision("crime_service_reservation", AITelemetry::Record()
        .set("rule",rule).set("interval",int(yardTurn.serviceInterval))
        .set("developed_zones",yardTurn.developedZones).set("dangerous_zones",yardTurn.dangerousZones)
        .set("moderate_zones",yardTurn.moderateZones)
        .set("non_service_orders",int(nonServiceConstructionOrders))
        .set("selected",selected).set("item",int(yardTurn.itemID)).set("price",price)
        .set("spendable",pass.money).set("projected_cash",pass.cashFlow.projectedCash)
        .set("saving",yardTurn.serviceSavingHold));
}

// CashFactories: another Heavy Factory while the money for it and its tanks lies idle. The target grows by
// one for every 4,000 spare credits, within what the harvesters support. One yard stays free for the rest.
// Idle money is the whole test: a new factory that is still upgrading is not busy, but no reason to wait.
bool QuantBot::cashFactoryDue(BuildPass& pass, const BuilderBase* yard) {
    const int factories = getHouse()->getNumItems(Structure_HeavyFactory);
    const int planned = pass.itemCount[Structure_HeavyFactory];
    return botConfig().force.cashFactories && gameMode == GameMode::Custom && pass.vanillaEconomy
        && !campaignPolicyApplies() && !builderOnly() && !costlyEconomy()
        && factories > 0 && planned - factories < std::max(1, getHouse()->getNumItems(Structure_ConstructionYard) - 1)
        && !openingWorkersNeeded(pass)
        && pass.militaryValue < pass.militaryBudget && !getHouse()->isGroundUnitLimitReached()
        && planned < DuneCity::vanillaFactoryTarget(
            QuantBotBuildPolicy::desiredHeavyFactories(false, 0, pass.money, factories,
                pass.activeHeavyFactoryCount, recentFactoryLossCount()), getAIHarvesterCount(), pass.money)
        && (!pass.sharedSpending || pass.fundedCityProduction
            || std::any_of(pass.capitalCandidates.begin(), pass.capitalCandidates.end(), [&](const auto& c) {
                return c.builder == yard->getObjectID() && c.item == Structure_HeavyFactory && c.score > 0;
            }))
        && campaignAvailableToBuild(yard, Structure_HeavyFactory)
        && findPlaceLocation(Structure_HeavyFactory).isValid();
}

void QuantBot::chooseYardProductionLanes(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // City income gate: in city sim mode, defer military infrastructure
    // (StarPort/Radar/LightFactory) until the city has at least the
    // seed economy in place. Uses zone *count*, not population —
    // zones stay at density 0 (and contribute 0 pop) until growth
    // conditions kick in, so a pop-based gate locks military out
    // indefinitely if the AI hasn't laid roads/supply yet.
    constexpr int kCityIncomeReadyZones = 3;
    const int kCityZoneCount = pass.itemCount[Structure_ZoneResidential]
        + pass.itemCount[Structure_ZoneCommercial]
        + pass.itemCount[Structure_ZoneIndustrial];
    yardTurn.cityIncomeReady = !yardTurn.isCitySim || kCityZoneCount >= kCityIncomeReadyZones || pass.money > 3000;

    // One light line is enough until the first heavy line exists.
    // Do not mistake an opening's temporary all-light mix for a need
    // to build several light factories before unlocking tanks.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_LightFactory] > 0
        && pass.itemCount[Structure_HeavyFactory] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_HeavyFactory)
        && findPlaceLocation(Structure_HeavyFactory).isValid()) {
        yardTurn.skipRemainingStructureLogic = true;
        yardTurn.structureRule = "save_first_heavy";
        if (pass.money >= data[Structure_HeavyFactory][houseID].price) {
            yardTurn.itemID = Structure_HeavyFactory;
            yardTurn.structureRule = "first_heavy_before_expansion";
        }
    }
    // The high-tech factory and IX unlock the units the extra lanes
    // would build, so a wealthy base finishes them before repeating
    // optional factory expansion. Only tech this yard (or another)
    // can actually order counts, so a locked tree never stalls
    // production, and the first factory is never delayed.
    const bool techProgressionPending = pass.customStrategicPlanning
        && pass.itemCount[Structure_HeavyFactory] > 0
        && ((pass.itemCount[Structure_HighTechFactory] == 0
                && campaignAvailableToBuild(turn.pBuilder,Structure_HighTechFactory))
            || (pass.itemCount[Structure_IX] == 0 && pass.anyConstructionYardCanBuildIX));
    // Wealthy vanilla openings need parallel MCV/troop production
    // before optional infrastructure. First/expanding refineries above
    // keep their priority; queued factories count towards this target.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.vanillaEconomy && gameMode == GameMode::Custom && !yardTurn.holdExtraHeavy
        && !techProgressionPending
        && pass.itemCount[Structure_Refinery] > 0
        && pass.militaryValue < pass.militaryBudget && !getHouse()->isGroundUnitLimitReached()
        && campaignAvailableToBuild(turn.pBuilder,Structure_HeavyFactory)) {
        const int target = DuneCity::vanillaFactoryTarget(
            QuantBotBuildPolicy::desiredHeavyFactories(false, 0, pass.money,
                getHouse()->getNumItems(Structure_HeavyFactory), pass.activeHeavyFactoryCount, recentFactoryLossCount()),
            getAIHarvesterCount(), pass.money);
        if (DuneCity::prioritizeVanillaFactory(pass.money, pass.itemCount[Structure_HeavyFactory],
                pass.itemCount[Structure_ConstructionYard], target)
            && findPlaceLocation(Structure_HeavyFactory).isValid()) {
            yardTurn.itemID = Structure_HeavyFactory; yardTurn.structureRule = "cash_factory_expansion";
        }
    }
    // Unlock one defensive yard before repeat zoning can occupy every
    // construction slot. Other yards keep growing the city in parallel.
    // The upgrade is the prerequisite for any emplacement at all, so
    // demanded core coverage buys it once the first refinery pays the
    // bills rather than after the whole opening worker fleet.
    const int rocketUpgrade=data[Structure_RocketTurret][houseID].upgradeLevel;
    // Extra tax-city cover uses the fully budgeted capital project above, not
    // the old next-upgrade-only saving path while its whole bridge is unfunded.
    const bool quietExtraTaxCover=pass.earlyRocketLimit>2 && !pass.routineRocketsUnrestricted
        && pass.itemCount[Structure_RocketTurret]>=2 && pass.spiceShare<=0 && pass.desiredWorkers==0
        && !pass.airEngaged && pass.groundThreatAsset.isInvalid();
    if (yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.citySimEnabled
        && !yardTurn.higherPriorityCapital
        && !quietExtraTaxCover
        && (!(pass.cityBoom == CityBoomKind::Greedy && pass.cityBoomFunding) || pass.airEngaged
            || pass.groundThreatAsset.isValid())
        && (yardTurn.coreShortfall>0
            || (!openingWorkersNeeded(pass) && pass.itemCount[Structure_HeavyFactory]>0
                && pass.itemCount[Structure_RocketTurret]<2))
        && data[Structure_RocketTurret][houseID].enabled
        && data[Structure_RocketTurret][houseID].techLevel<=getHouse()->getTechLevel()
        && turn.pBuilder->getCurrentUpgradeLevel()<rocketUpgrade
        && turn.pBuilder->getMaxUpgradeLevel()>=rocketUpgrade
        && pass.money>=turn.pBuilder->getUpgradeCost()+data[Structure_ZoneResidential][houseID].price
        && std::none_of(pass.capitalBuilders.begin(),pass.capitalBuilders.end(),[&](const auto* other) {
            return other!=turn.pBuilder && other->getItemID()==Structure_ConstructionYard
                && (other->isUpgrading() || other->getCurrentUpgradeLevel()>=rocketUpgrade);
        })) {
        if (turn.pBuilder->getHealth()<turn.pBuilder->getMaxHealth()) doRepair(turn.pBuilder);
        else if (upgradeWithLogging(pass, turn, __LINE__)) {
            yardTurn.skipRemainingStructureLogic=true;
            traceDecision("city_yard_upgrade",AITelemetry::Record()
                .set("builder",turn.pBuilder->getObjectID()).set("accepted",true)
                .set("reason","unlock_base_defence"));
        }
    }
    // Demanded core coverage also saves for its own prerequisite:
    // the emplacement, or the yard upgrade that unlocks it. Bounded
    // by the forecast, so a city that cannot reach the price keeps
    // growing instead of idling.
    if (yardTurn.isCitySim && yardTurn.coreShortfall > 0 && !yardTurn.serviceSavingHold && !quietExtraTaxCover
        && (!(pass.cityBoom == CityBoomKind::Greedy && pass.cityBoomFunding) || pass.airEngaged
            || pass.groundThreatAsset.isValid())) {
        const int upgradeStep=turn.pBuilder->getCurrentUpgradeLevel()<rocketUpgrade
            && turn.pBuilder->getMaxUpgradeLevel()>=rocketUpgrade ? turn.pBuilder->getUpgradeCost() : 0;
        const int wanted=upgradeStep>0 ? upgradeStep : data[Structure_RocketTurret][houseID].price;
        if ((upgradeStep == 0 || campaignYardUpgradeReady(pass, turn.pBuilder))
            && pass.money<wanted && pass.cashFlow.projectedCash>=wanted
            && proactiveSavingHold(pass, wanted)
            && data[Structure_RocketTurret][houseID].enabled
            && data[Structure_RocketTurret][houseID].techLevel<=getHouse()->getTechLevel())
            yardTurn.serviceSavingHold=true;
    }
    if (yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.sharedSpending && !pass.fundedCityProduction) {
        const CapitalCandidate* choice=nullptr;
        for (const auto& candidate:pass.capitalCandidates)
            if (candidate.builder==turn.pBuilder->getObjectID() && candidate.score>0
                && (!choice || candidate.score>choice->score)) choice=&candidate;
        if (choice) {
            Uint32 candidate=choice->item;
            // Re-evaluate after earlier yards have committed lots/bays.
            if (pass.citySimEnabled && std::string(choice->kind)=="economy") candidate=chooseCityEconomy(pass, turn.pBuilder,false);
            if (candidate!=NONE_ID && (!pass.orderedThisTick.count(candidate)
                || DuneCity::isCityZoneStructure(candidate))) {
                yardTurn.itemID=pass.money>=data[candidate][houseID].price ? candidate : NONE_ID;
                if (yardTurn.itemID!=NONE_ID && choice->site.isValid()) yardTurn.crimeServiceSite=choice->site;
                // A civic allocation that the till cannot cover yet
                // keeps its budget; the fallback below used to spend
                // it on a plot every pass, so the price never came.
                if (yardTurn.itemID==NONE_ID && std::string(choice->kind)=="civic"
                    && pass.cashFlow.projectedCash>=data[candidate][houseID].price
                    && (choice->reason==std::string("crime_prevention")
                        || proactiveSavingHold(pass, data[candidate][houseID].price)))
                    yardTurn.serviceSavingHold=true;
                yardTurn.structureRule=yardTurn.itemID==NONE_ID ? "save_shared_capital" : choice->reason==std::string("crime_prevention")
                    ? "city_crime_prevention" : (choice->reason==std::string("uncovered_base")
                        || choice->reason==std::string("core_coverage")
                        || choice->reason==std::string("air_coverage"))
                    ? "base_air_coverage" : "shared_capital_investment";
                yardTurn.skipRemainingStructureLogic=true;
            }
        }
    }
    if (yardTurn.itemID==NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.fundedCityProduction
        && pass.itemCount[Structure_RepairYard]<pass.repairTarget
        && repairYardAdmitted(pass)
        && campaignAvailableToBuild(turn.pBuilder,Structure_RepairYard)
        && pass.money>=buildingCapitalCost(pass, Structure_RepairYard)+pass.cashBuffer
        && findPlaceLocation(Structure_RepairYard).isValid()) {
        yardTurn.itemID=Structure_RepairYard;yardTurn.structureRule="funded_repair_capacity";
    }
    // Fund combat-air capacity before optional ground-factory expansion.
    // Pending factories prevent duplicate lanes across parallel yards.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.airBacklog
        && campaignAvailableToBuild(turn.pBuilder,Structure_HighTechFactory)
        && findPlaceLocation(Structure_HighTechFactory).isValid()) {
        yardTurn.itemID = Structure_HighTechFactory; yardTurn.structureRule = "air_unit_backlog";
    }
    // Expand saturated light production before optional heavy capacity.
    // Pending factories count, so parallel yards add one lane at a time.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.lightBacklog
        && (pass.itemCount[Structure_HeavyFactory] > 0
            || !data[Structure_HeavyFactory][houseID].enabled
            || data[Structure_HeavyFactory][houseID].techLevel > getHouse()->getTechLevel())
        && campaignAvailableToBuild(turn.pBuilder,Structure_LightFactory)
        && findPlaceLocation(Structure_LightFactory).isValid()) {
        yardTurn.itemID = Structure_LightFactory; yardTurn.structureRule = "light_unit_backlog";
    }
    // InfantryLanes: saturated infantry production gets another Barracks or WOR, as the factories do.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && yardTurn.infantryBacklog
        && campaignAvailableToBuild(turn.pBuilder, yardTurn.infantryLaneProducer)
        && findPlaceLocation(yardTurn.infantryLaneProducer).isValid()) {
        yardTurn.itemID = yardTurn.infantryLaneProducer; yardTurn.structureRule = "infantry_unit_backlog";
        noteInfantryLaneOrdered(yardTurn.infantryLaneProducer);
    }
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && !yardTurn.holdExtraHeavy && yardTurn.heavyBacklog
        && pass.itemCount[Structure_HeavyFactory] < 24
        && campaignAvailableToBuild(turn.pBuilder,Structure_HeavyFactory)
        && findPlaceLocation(Structure_HeavyFactory).isValid()) {
        yardTurn.itemID = Structure_HeavyFactory; yardTurn.structureRule = "heavy_unit_backlog";
    }
    // 5. Starport only if this map offers enabled imports (sold-out entries restock).
    const bool luxuryStarport = data[Structure_HeavyFactory][houseID].enabled
        && data[Structure_HeavyFactory][houseID].techLevel <= getHouse()->getTechLevel()
        && data[Structure_StarPort][houseID].price > data[Structure_HeavyFactory][houseID].price * 2;
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && yardTurn.cityIncomeReady
        && !pass.vanillaFfaStarportDeferred
        && (!luxuryStarport || (pass.itemCount[Structure_HeavyFactory] > 0
            && pass.money >= data[Structure_StarPort][houseID].price))
        && pass.itemCount[Structure_StarPort] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_StarPort)
        && findPlaceLocation(Structure_StarPort).isValid()
        && (gameMode != GameMode::Campaign || pass.money > 1000)
        && pass.starportMarketAvailable) {
        yardTurn.itemID = Structure_StarPort; yardTurn.structureRule = "starport_supply";
    }
    // 6. Radar
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && yardTurn.cityIncomeReady
        && pass.itemCount[Structure_Radar] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_Radar)
        && pass.money > 500) {
        yardTurn.itemID = Structure_Radar; yardTurn.structureRule = "radar_prerequisite";
    }
    // 7. Light Factory
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && yardTurn.cityIncomeReady
        && pass.itemCount[Structure_LightFactory] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_LightFactory)
        && pass.money >= (costlyEconomy() ? data[Structure_LightFactory][houseID].price : 501)) {
        yardTurn.itemID = Structure_LightFactory; yardTurn.structureRule = "light_production";
    }
}

void QuantBot::chooseYardMilitaryInfrastructure(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // Custom vanilla invests in vehicle production; retain infantry
    // infrastructure for campaign and other-mod build policies.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && !yardTurn.isCitySim
        && (!(pass.vanillaEconomy && gameMode == GameMode::Custom) || infantryStrategy() || pass.lightWarfare || costlyEconomy())
        && pass.itemCount[Structure_Barracks] == 0
        // At Razor's prices the WOR's rocket infantry costs the same as the Barracks' and does far more.
        && !(costlyEconomy() && currentGame->getGameInitSettings().isRazorMissionsCampaign()
            && structureObtainable(Structure_WOR, getHouse()->getTechLevel()))
        && campaignAvailableToBuild(turn.pBuilder,Structure_Barracks)
        && pass.money > 400) {
        yardTurn.itemID = Structure_Barracks; yardTurn.structureRule = "infantry_production";
    }
    // A city builds no infantry barracks for its own sake, but the producer
    // the close-range part of its anti-air answer needs has to exist before
    // anything can be made. An observed hostile wing - and nothing else -
    // unblocks it, behind every economy and progression rule above, behind
    // the opening worker fleet, and only out of cash the city's working
    // reserve and its next zone do not need. A WOR with no enabled, unlocked
    // troop content, or with no room left in the infantry quota, is not worth
    // founding at all.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !pass.trooperSupport
        && (!(pass.vanillaEconomy && gameMode == GameMode::Custom) || infantryStrategy() || pass.lightWarfare || costlyEconomy())
        && (!yardTurn.isCitySim || (pass.cityAntiAirInfantryDemand && troopContentExists(pass, turn.pBuilder)
            && !openingWorkersNeeded(pass)
            && int64_t(pass.money) >= data[Structure_WOR][houseID].price + pass.cityWorCashReserve))
        && pass.itemCount[Structure_WOR] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_WOR)
        && pass.money > 600) {
        yardTurn.itemID = Structure_WOR;
        yardTurn.structureRule = yardTurn.isCitySim ? "city_anti_air_infantry" : "infantry_production";
    }
    // 8. Repair Yard (only if starport or heavy factory exists)
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && repairYardAdmitted(pass) && pass.itemCount[Structure_RepairYard] == 0
        && (pass.itemCount[Structure_StarPort] > 0 || pass.itemCount[Structure_HeavyFactory] > 0)
        && campaignAvailableToBuild(turn.pBuilder,Structure_RepairYard)
        && (!yardTurn.isCitySim || (!openingWorkersNeeded(pass)
            && pass.money >= data[Structure_RepairYard][houseID].price
                + data[Structure_ZoneResidential][houseID].price))) {
        yardTurn.itemID = Structure_RepairYard; yardTurn.structureRule = "repair_capacity";
        logDebug("Build Repair Yard... money: %d", pass.money);
    }
    // 8a. Upgrade CY for rocket turrets (mod's own Rocket-Turret upgrade level)
    //     City sim: upgrade early (no repair yard needed) so turrets protect the colony
    //     Non-city: requires repair yard + starport/heavy factory
    const int rocketUpgrade = rocketYardLevel();
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && turn.pBuilder->getCurrentUpgradeLevel() < rocketUpgrade
        && (!yardTurn.isCitySim || (!openingWorkersNeeded(pass)
            && pass.money >= turn.pBuilder->getUpgradeCost() + data[Structure_ZoneResidential][houseID].price))
        && !turn.pBuilder->isUpgrading()
        && ((currentGame && currentGame->isCitySimEnabled() && pass.money > 500)
            || (pass.itemCount[Structure_RepairYard] > 0
                && (pass.itemCount[Structure_StarPort] > 0 || pass.itemCount[Structure_HeavyFactory] > 0)
                && pass.itemCount[Structure_RocketTurret] < style().rocketTurrets
        && (!pass.vanillaEconomy || pass.money > pass.economyReserve + data[Structure_RocketTurret][houseID].price)))) {
        if (turn.pBuilder->getHealth() < turn.pBuilder->getMaxHealth() && !turn.pBuilder->isRepairing()) {
            doRepair(turn.pBuilder);
            logDebug("TURRET-PREP: Repairing CY before upgrade (level %d)", turn.pBuilder->getCurrentUpgradeLevel());
        } else if (turn.pBuilder->getHealth() >= turn.pBuilder->getMaxHealth()) {
            const int upgradeCost = turn.pBuilder->getUpgradeCost();
            const bool accepted = upgradeWithLogging(pass, turn, __LINE__);
            if (accepted) {  yardTurn.skipRemainingStructureLogic = true; }
            traceDecision("city_yard_upgrade", AITelemetry::Record().set("builder",turn.pBuilder->getObjectID())
                .set("accepted",accepted).set("cost",upgradeCost).set("spendable",pass.money));
            logDebug("TURRET-PREP: Upgrading CY to level %d for rocket turrets", turn.pBuilder->getCurrentUpgradeLevel() + 1);
        }
    }
    // Windtrap damage does not reduce output; repair for survival
    // uses the ordinary building-repair policy, not power recovery.
    // 8b-pre. Build power for turret buffer — prefer nuclear, fall back to windtrap
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && getGameInitSettings().getGameOptions().rocketTurretsNeedPower
        && pass.itemCount[Structure_RepairYard] > 0
        && (pass.itemCount[Structure_StarPort] > 0 || pass.itemCount[Structure_HeavyFactory] > 0)
        && turn.pBuilder->getCurrentUpgradeLevel() >= rocketUpgrade
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && pass.money >= data[Structure_RocketTurret][houseID].price
        && !hasPowerBufferForTurret(pass)) {
        int powerExcess = getHouse()->getProducedPower() - getHouse()->getPowerRequirement();
        if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
            && findPlaceLocation(Structure_NuclearPlant).isValid()) {
            yardTurn.itemID = Structure_NuclearPlant; yardTurn.structureRule = "power";
            logDebug("TURRET-POWER: Nuclear Plant for turret buffer (excess: %d, need: %d)", powerExcess, pass.rocketPowerBuffer);
        } else if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))
            && findPlaceLocation(Structure_WindTrap).isValid()) {
            yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
            logDebug("TURRET-POWER: Windtrap for turret buffer (excess: %d, need: %d)", powerExcess, pass.rocketPowerBuffer);
        }
    }
    // 8b. Two baseline rocket turrets after repair yard
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_RepairYard] > 0
        && pass.itemCount[Structure_RocketTurret] < style().rocketTurrets
        && (pass.itemCount[Structure_StarPort] > 0 || pass.itemCount[Structure_HeavyFactory] > 0)
        && hasPowerBufferForTurret(pass)
        && turn.pBuilder->getCurrentUpgradeLevel() >= rocketUpgrade
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && pass.money >= data[Structure_RocketTurret][houseID].price
        && findEffectiveTurretPlaceLocation(Structure_RocketTurret).isValid()) {
        yardTurn.itemID = Structure_RocketTurret; yardTurn.structureRule = "rocket_defense";
        logDebug("INSURANCE: Building baseline rocket turret (%d/2) after repair yard", pass.itemCount[Structure_RocketTurret] + 1);
    }
    // 8c. Counter enemy ornithopters.
    //     The enemy-facing battery is deliberately NOT here: this
    //     slot sits ahead of the refinery, factory, tech and city
    //     growth rules below, and a demand-scaled battery placed
    //     here took those slots away from the economy that pays for
    //     it. It has its own rule after the whole economy chain.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && pass.itemCount[Structure_RepairYard] > 0
        && (pass.itemCount[Structure_StarPort] > 0 || pass.itemCount[Structure_HeavyFactory] > 0)
        && hasPowerBufferForTurret(pass)
        && turn.pBuilder->getCurrentUpgradeLevel() >= rocketUpgrade
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && pass.money >= data[Structure_RocketTurret][houseID].price
        && yardTurn.counterAirTurrets > 0
                        && pass.routineRocketsAllowed
        && pass.itemCount[Structure_RocketTurret] < yardTurn.activeRocketTurretGoal
        && findEffectiveTurretPlaceLocation(Structure_RocketTurret).isValid()) {
        yardTurn.itemID = Structure_RocketTurret; yardTurn.structureRule = "rocket_defense";
        logDebug("COUNTER-ORNITHOPTER: Building rocket turret to counter enemy ornithopters");
    }
    // 8d. Threat turrets on the base perimeter (U, on by default, docs/formations.md
    //     "Round 5"): while the remembered enemy army outnumbers ours, one rocket
    //     turret per pass on the enemy-facing perimeter, one per 1,000 credits of the
    //     enemy's lead and at most eight there, never below the economy reserve plus a
    //     unit reserve; power first when turrets need it. Nothing once we are not outnumbered.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && forceVariant(kForceThreatTurrets)
        && turn.pBuilder->getCurrentUpgradeLevel() >= rocketUpgrade
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && !pass.orderedThisTick.count(Structure_RocketTurret)
        && pass.money >= pass.economyReserve + data[Structure_RocketTurret][houseID].price
            + ForceConcentrationPolicy::kPerimeterUnitReserve
        && perimeterTurrets() < perimeterTurretGoal()) {
        if (!hasPowerBufferForTurret(pass)) {
            if (!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap)
                && findPlaceLocation(Structure_WindTrap).isValid()) {
                yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "perimeter_battery_power";
            }
        } else if (findPerimeterTurretLocation().isValid()) {
            yardTurn.itemID = Structure_RocketTurret; yardTurn.structureRule = "perimeter_battery";
            ++forceStats.perimeterTurretOrders;
        }
    }
    // 9. Heavy Factory
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && yardTurn.cityIncomeReady
        && pass.itemCount[Structure_HeavyFactory] == 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_HeavyFactory)
        && pass.money > 500) {
        yardTurn.itemID = Structure_HeavyFactory; yardTurn.structureRule = "heavy_production";
        logDebug("Build first Heavy Factory... money: %d", pass.money);
    }
    // 10. High Tech Factory (first one - after heavy factory)
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && yardTurn.cityIncomeReady
        && pass.itemCount[Structure_HighTechFactory] == 0
        && !openingWorkersNeeded(pass)
        && pass.itemCount[Structure_HeavyFactory] > 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_HighTechFactory)
        && pass.money >= std::max(1001, data[Structure_HighTechFactory][houseID].price)) {
        yardTurn.itemID = Structure_HighTechFactory; yardTurn.structureRule = "air_production";
        logDebug("Build first High Tech Factory... money: %d", pass.money);
    }
}

bool QuantBot::buildResearchLab(BuildPass& pass, BuilderTurn& turn) {
    if (pass.vanillaBoomArmy || !researchLabPolicyActive() || getHouse()->isTechResearchActive()
        || pass.itemCount[Structure_ResearchLab] > 0
        || turn.pBuilder->getProductionQueueSize() > 0 || turn.pBuilder->isUpgrading()
        || turn.pBuilder->isOnHold()
        || !campaignAvailableToBuild(turn.pBuilder,Structure_ResearchLab)) return false;
    const int labCapital = buildingCapitalCost(pass,Structure_ResearchLab);
    if (!canFundTechInvestment(pass,labCapital)
        || !findPlaceLocation(Structure_ResearchLab).isValid()) return false;
    Uint32 item = Structure_ResearchLab;
    const char* rule = "research_lab";
    const auto& data = currentGame->objectData.data;
    const int house = getHouse()->getHouseID();
    const int labPower = std::max(0,data[Structure_ResearchLab][house].power);
    if ((pass.citySimEnabled || pass.powerRules) && getHouse()->getProducedPower()
        < getHouse()->getPowerRequirement() + pass.committedPowerDemand + labPower) {
        if (powerGenerationPending(pass)) return false;
        item = NONE_ID;
        int bestCost = INT_MAX;
        for (Uint32 generator : {Structure_WindTrap,Structure_NuclearPlant}) {
            if (data[generator][house].power >= 0 || !campaignAvailableToBuild(turn.pBuilder,generator)) continue;
            const int cost = buildingCapitalCost(pass,generator);
            if (cost >= bestCost || !canFundTechInvestment(pass,labCapital+cost)
                || !findPlaceLocation(generator).isValid()) continue;
            item = generator;
            bestCost = cost;
        }
        if (item == NONE_ID) return false;
        rule = "research_lab_power";
    }
    // Reuse the real placement, foundation and shared queue-acceptance path.
    // Its queue-inclusive count makes another yard wait, including after a loss.
    if (!queueFoundedStructure(pass,turn,item,__LINE__,rule)) return false;
    ++pass.itemCount[item];
    pass.orderedThisTick.insert(item);
    return true;
}

void QuantBot::chooseYardTechAndExpansion(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // 11. House IX (after essential production buildings)
    //     Neither IX rule may choose an IX that has no site: the overdue rule replaces the
    //     choice of every rule above it, and an unplaceable IX was then rejected each pass
    //     (no_site) and nothing at all was built. The Palace below likewise.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !pass.vanillaFfaTechDeferred && !pass.vanillaBoldTechDeferred
        && pass.itemCount[Structure_IX] == 0
        && pass.itemCount[Structure_HeavyFactory] > 0
        && pass.itemCount[Structure_HighTechFactory] > 0
        && pass.itemCount[Structure_RepairYard] > 0
        && campaignAvailableToBuild(turn.pBuilder,Structure_IX)
        && pass.money > 1000
        && (!botConfig().strategicSiteGuards || findPlaceLocation(Structure_IX).isValid())) {
        yardTurn.itemID = Structure_IX; yardTurn.structureRule = "advanced_tech";
        logDebug("Build IX... money: %d", pass.money);
    }
    if (pass.ixOverdue && !yardTurn.skipRemainingStructureLogic
        && !pass.vanillaFfaTechDeferred && !pass.vanillaBoldTechDeferred
        && pass.itemCount[Structure_IX] == 0
        && pass.stablePower
        && pass.money > 1000
        && campaignAvailableToBuild(turn.pBuilder,Structure_IX)
        && yardTurn.itemID != Structure_IX
        && yardTurn.itemID != Structure_WindTrap
        && yardTurn.itemID != Structure_NuclearPlant
        && (!botConfig().strategicSiteGuards || findPlaceLocation(Structure_IX).isValid())) {
        yardTurn.itemID = Structure_IX; yardTurn.structureRule = "advanced_tech";
    }
    // Missing prerequisites never start the IX overdue timer.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !pass.vanillaFfaTechDeferred && !pass.vanillaBoldTechDeferred
        && pass.itemCount[Structure_IX] == 0
        && pass.itemCount[Structure_HeavyFactory] > 0
        && pass.itemCount[Structure_HighTechFactory] > 0
        && pass.itemCount[Structure_RepairYard] > 0
        && pass.money > 1000
        && starportUnlocks(pass, turn, Structure_IX)) {
        yardTurn.itemID = Structure_StarPort; yardTurn.structureRule = "starport_prerequisite";
        logDebug("Build Starport as House IX prerequisite... money: %d", pass.money);
    }
    // 12. Additional Heavy Factories (expansion).
    //     Income supports steady expansion; large cash surpluses fund
    //     extra tank capacity, bounded while military demand remains.
    //     Non-city uses the existing money/4000 target, also bounded.
    //     City mode uses actual build availability; classic prerequisites remain.
    //     Requirements outside city mode are progressive based on tech level:
    //     Tech 4: No prerequisites (just money and need)
    //     Tech 5-6: Require Repair Yard
    //     Tech 7+: Require Repair Yard + IX
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
                    && !yardTurn.holdExtraHeavy && pass.money > std::max(2000, pass.economyReserve + data[Structure_HeavyFactory][houseID].price) && campaignAvailableToBuild(turn.pBuilder,Structure_HeavyFactory)) {

        int creditsPerSec = 0;
        if (yardTurn.isCitySim) {
            auto* citySim = currentGame ? currentGame->getCitySimulation() : nullptr;
            int tax = citySim ? citySim->getCityTax(getHouse()->getHouseID()) : DuneCity::kDefaultCityTaxRate;
            int32_t annual = DuneCity::computeAnnualTaxRevenue(pass.ownTaxBaseEighths, tax, pass.ownAvgLandValue);
            creditsPerSec = DuneCity::annualPerMinute(annual) / 60;
        }
        int desiredHFs = QuantBotBuildPolicy::desiredHeavyFactories(yardTurn.isCitySim, creditsPerSec, pass.money, getHouse()->getNumItems(Structure_HeavyFactory), pass.activeHeavyFactoryCount, recentFactoryLossCount());

        if (pass.vanillaEconomy) desiredHFs = DuneCity::vanillaFactoryTarget(desiredHFs, getAIHarvesterCount(), pass.money);
        const bool needMore = pass.itemCount[Structure_HeavyFactory] < desiredHFs
            && pass.militaryValue < pass.militaryBudget && !getHouse()->isGroundUnitLimitReached();

        if (needMore) {
            int techLevel = currentGame ? getHouse()->getTechLevel() : 8;
            bool prerequisitesMet = false;

            if (yardTurn.isCitySim || pass.vanillaEconomy || techLevel <= 4) {
                // City and vanilla production use the actual tech tree, not an extra IX policy gate.
                prerequisitesMet = true;
            }
            else if (techLevel <= 6) {
                // Tech 5-6: Require Repair Yard
                prerequisitesMet = (pass.itemCount[Structure_RepairYard] >= 1);
            }
            else {
                // Tech 7+: Require both Repair Yard and IX
                prerequisitesMet = (pass.itemCount[Structure_RepairYard] >= 1 && pass.itemCount[Structure_IX] >= 1);
            }

            if (prerequisitesMet) {
                yardTurn.itemID = Structure_HeavyFactory; yardTurn.structureRule = "heavy_production";
                logDebug("PRIORITY Heavy Factory - active: %d  total: %d  money: %d  desired: %d  tech: %d",
                    pass.activeHeavyFactoryCount, getHouse()->getNumItems(Structure_HeavyFactory), pass.money, desiredHFs, techLevel);
            }
        }
    }
    // 13. Vanilla refinery ratio. City mode compares capacity and tax returns.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && !yardTurn.isCitySim
            && !yardTurn.lowSpiceEconomy
            && ((pass.itemCount[Structure_Refinery] * 3.5_fix < pass.itemCount[Unit_Harvester])
        || (currentGame && getHouse()->getTechLevel() < 4))
            && campaignAvailableToBuild(turn.pBuilder,Structure_Refinery)
            && !(gameMode == GameMode::Campaign && (difficulty!=Difficulty::Medium || initialItemCount[Structure_RepairYard]>0) && pass.itemCount[Structure_Refinery] >= 2 && pass.itemCount[Structure_RepairYard] == 0 && currentGame && getHouse()->getTechLevel() >= 5)) {
        yardTurn.itemID = Structure_Refinery; yardTurn.structureRule = "refinery_economy";
    }
    // 14. Expand repair only when existing capacity is busy and production supports it.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
                && repairYardAdmitted(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_RepairYard) && pass.money > std::max(2000, pass.economyReserve + data[Structure_RepairYard][houseID].price)
                && pass.itemCount[Structure_RepairYard]<pass.repairTarget) {
        yardTurn.itemID = Structure_RepairYard; yardTurn.structureRule = "repair_capacity";
        logDebug("Build Repair Yard: have=%d busy=%d cap=%d military=%d", pass.itemCount[Structure_RepairYard], pass.activeRepairYardCount,
            pass.repairTarget, pass.militaryValue);
    }
}

// Buy a prerequisite port at the tech goal's priority, even
// without imports. Count queued ports across all yards.
bool QuantBot::starportUnlocks(BuildPass& pass, BuilderTurn& turn, Uint32 goal) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    return !pass.vanillaFfaStarportDeferred && pass.itemCount[Structure_StarPort] == 0
        && !pass.orderedThisTick.count(Structure_StarPort)
        && campaignPermitsStructure(goal)
        && prerequisiteBlocksBuild(turn.pBuilder,goal,Structure_StarPort)
        && campaignAvailableToBuild(turn.pBuilder,Structure_StarPort)
        && pass.money >= data[Structure_StarPort][houseID].price
        && findPlaceLocation(Structure_StarPort).isValid();
}

void QuantBot::chooseYardCivicAndDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    selectCrimeService(pass, turn, yardTurn, "city_service_investment");
    // Civic turrets use the shared investment comparison above.
    // 17b. Palace (after military infrastructure)
    //       City sim: 1 palace per 30000 population
    {
        const bool palaceAllowed = !pass.vanillaFfaTechDeferred && !pass.vanillaBoldTechDeferred
            && pass.itemCount[Structure_Palace] < pass.palaceTarget
            && !pass.orderedThisTick.count(Structure_Palace);
        // CityLandValueSiting: a palace is also a land-value investment (+40 within 8 tiles of the
        // lots it is sited among), worth its price once a city has a dozen residential and
        // commercial lots to lift; it no longer waits for 5,000 spare credits and both factories.
        if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && palaceAllowed
            && botConfig().force.cityLandValueSiting && pass.citySimEnabled && pass.stablePower
            && cityCampaignSkill(QuantBotCityCampaignSkills::PalaceForTax)
            && pass.itemCount[Structure_ZoneResidential] + pass.itemCount[Structure_ZoneCommercial] >= 12
            && pass.money >= int(data[Structure_Palace][houseID].price) + 1000
            && campaignAvailableToBuild(turn.pBuilder,Structure_Palace)
            && findPlaceLocation(Structure_Palace).isValid()) {
            yardTurn.itemID = Structure_Palace; yardTurn.structureRule = "palace_land_value";
        }
        if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
                            && pass.money > 5000
                            && campaignAvailableToBuild(turn.pBuilder,Structure_Palace)
                            && palaceAllowed
                            && pass.itemCount[Structure_HeavyFactory] > 0
                            && (pass.itemCount[Structure_LightFactory] > 0 || data[Structure_LightFactory][houseID].builder == ItemID_Invalid)
                            && (!botConfig().strategicSiteGuards || findPlaceLocation(Structure_Palace).isValid())) {
            yardTurn.itemID = Structure_Palace; yardTurn.structureRule = "palace_strategy";
        }
        if (pass.palaceOverdue && !yardTurn.skipRemainingStructureLogic
            && pass.stablePower
            && pass.money > 5000
            && campaignAvailableToBuild(turn.pBuilder,Structure_Palace)
            && palaceAllowed
            && pass.itemCount[Structure_HeavyFactory] > 0
            && (pass.itemCount[Structure_LightFactory] > 0 || data[Structure_LightFactory][houseID].builder == ItemID_Invalid)
            && yardTurn.itemID != Structure_Palace
            && yardTurn.itemID != Structure_IX
            && yardTurn.itemID != Structure_WindTrap
            && yardTurn.itemID != Structure_NuclearPlant
            && (!botConfig().strategicSiteGuards || findPlaceLocation(Structure_Palace).isValid())) {
            yardTurn.itemID = Structure_Palace; yardTurn.structureRule = "palace_strategy";
        }
        // Same demand as the palace rules above, for a map whose Palace
        // lists a Starport this base does not own.
        if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
            && pass.money > 5000
            && palaceAllowed
            && pass.itemCount[Structure_HeavyFactory] > 0
            && (pass.itemCount[Structure_LightFactory] > 0 || data[Structure_LightFactory][houseID].builder == ItemID_Invalid)
            && starportUnlocks(pass, turn, Structure_Palace)) {
            yardTurn.itemID = Structure_StarPort; yardTurn.structureRule = "starport_prerequisite";
            logDebug("Build Starport as Palace prerequisite... money: %d", pass.money);
        }
    }
    // Round out vanilla bases with regular turrets and short wall lines.
    // Fixed count targets keep this deterministic and prevent defence spam.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && !yardTurn.isCitySim
        && pass.itemCount[Structure_HeavyFactory] > 0 && pass.money > std::max(1000, pass.economyReserve + 1000)
        && (!pass.vanillaEconomy || pass.itemCount[Unit_Harvester] >= pass.spiceHarvesterTarget)) {
        const int productionBuildings = pass.itemCount[Structure_LightFactory]
            + pass.itemCount[Structure_HeavyFactory] + pass.itemCount[Structure_Barracks]
            + pass.itemCount[Structure_WOR];
        const bool rocketTech = data[Structure_RocketTurret][houseID].enabled
            && data[Structure_RocketTurret][houseID].techLevel <= getHouse()->getTechLevel();
        const Uint32 defenceTurret = rocketTech ? Structure_RocketTurret : Structure_GunTurret;
        const int desiredDefenceTurrets = 1 + productionBuildings / 3;
        // Short wall lines for the turrets this rule builds, not one pair per
        // emplacement of a counter-air or front battery: that grew with every
        // battery turret into a hundred walls on a rich base.
        const int desiredWalls = 2 + std::min(pass.itemCount[Structure_GunTurret]
            + pass.itemCount[Structure_RocketTurret], desiredDefenceTurrets) * 2;
        if (pass.itemCount[defenceTurret] < desiredDefenceTurrets
            && campaignAvailableToBuild(turn.pBuilder,defenceTurret)
            && (!rocketTech || hasPowerBufferForTurret(pass))
            && findEffectiveTurretPlaceLocation(defenceTurret).isValid()) {
            yardTurn.itemID = defenceTurret;
            yardTurn.structureRule = rocketTech ? "rocket_defense" : "ground_defense";
        } else if (pass.itemCount[Structure_Wall] < desiredWalls
            && campaignAvailableToBuild(turn.pBuilder,Structure_Wall)
            && findPlaceLocation(Structure_Wall).isValid()) {
            yardTurn.itemID = Structure_Wall; yardTurn.structureRule = "ground_defense";
        }
    }
    // 17b. Enemy-facing rocket battery, Custom Hard/Brutal.
    //
    // Deliberately the last defensive rule, after the refineries,
    // factories, repair yards, tech, Palace, Starport and the
    // established fixed-count defence above: the goal scales with
    // base size, so placed any earlier it starves the economy that
    // funds it. It also keeps every existing restriction - the
    // production-core gate (routineRocketsAllowed), the actual mod
    // power setting, the CY upgrade level, the tech check - and adds
    // two of its own: the economy gate inside frontBatteryGoal(),
    // and one emplacement per construction pass across all yards, so
    // a belt is built over minutes rather than in one cash dump.
    // The growth interleave is the established one, so city and
    // economy orders keep their share of the yards.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && yardTurn.batteryTurrets > 0
        && pass.routineRocketsAllowed
        && pass.itemCount[Structure_RocketTurret] < yardTurn.batteryTurrets
        && FrontBatteryPolicy::mayOrderThisPass(
            pass.orderedThisTick.count(Structure_RocketTurret) ? 1 : 0)
        && RocketTurretPolicy::proactiveCoverageTurn(pass.airEngaged, pass.uncoveredCoreAssets,
            nonServiceConstructionOrders)
        && turn.pBuilder->getCurrentUpgradeLevel() >= rocketYardLevel()
        && hasPowerBufferForTurret(pass)
        && campaignAvailableToBuild(turn.pBuilder,Structure_RocketTurret)
        && pass.money >= pass.economyReserve + data[Structure_RocketTurret][houseID].price
        // An established city runs out of free legal ground on the side
        // the enemy comes from long before the goal is met, and the
        // belt then stops growing exactly where it is needed. The
        // fallback prefers one of this house's own cheaper eligible
        // R/C/I lots - and only after the free-ground search has
        // already answered that there is none. Every gate above still
        // has to pass first, so a lot is never displaced for an
        // emplacement this base does not want, cannot power, cannot
        // reach or cannot pay for. Choosing the site commits nothing:
        // the lot is still standing when this order is accepted and
        // goes only when finished material is placed on it.
        && (findFrontBatteryPlaceLocation().isValid()
            || findBatteryClearanceSite().isValid())) {
        yardTurn.itemID = Structure_RocketTurret; yardTurn.structureRule = "front_battery";
        logDebug("FRONT-BATTERY: rocket turret %d/%d (counter-air goal %d)",
            pass.itemCount[Structure_RocketTurret] + 1, yardTurn.batteryTurrets, yardTurn.counterAirTurrets);
    }
    // 18. City zone structures (when city sim is active)
    // Zones are 2x2 structures built via the CY; runZoneGrowth()
    // requires an actual structure object, so tile-flag placement
    // (CMD_CITY_PLACE_ZONE without a structure) does not work.

    // Rank zones by live demand and the R/I/C balance. Try the next
    // candidate if the preferred zone has no available building site.
    // In city sim, zones are the economic base — only windtrap is
    // required so the AI doesn't gate growth behind military
    // infrastructure that itself requires population (e.g. Starport
    // now needs 10000 pop). Outside city sim there's no zone path
    // here at all.
    if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && currentGame && currentGame->isCitySimEnabled()
        && pass.money > 200
        && pass.itemCount[Structure_WindTrap] > 0) {
        // Zones consume power as they grow. Before placing one,
        // ensure we have surplus power. If not, build a nuclear
        // plant (or windtrap fallback) first.
        constexpr int kZonePowerHeadroom = 24;  // worst case: industrial L3
        const int powerSurplus = getHouse()->getProducedPower() - getHouse()->getPowerRequirement();
        if (powerSurplus < kZonePowerHeadroom) {
            if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
                && findPlaceLocation(Structure_NuclearPlant).isValid()) {
                yardTurn.itemID = Structure_NuclearPlant; yardTurn.structureRule = "power";
                logDebug("CITY-ZONE-POWER: Building Nuclear Plant before zoning (surplus=%d, need=%d)",
                    powerSurplus, kZonePowerHeadroom);
            } else if ((!powerGenerationPending(pass) && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap))
                && findPlaceLocation(Structure_WindTrap).isValid()) {
                yardTurn.itemID = Structure_WindTrap; yardTurn.structureRule = "power";
                logDebug("CITY-ZONE-POWER: Building Windtrap before zoning (surplus=%d, need=%d)",
                    powerSurplus, kZonePowerHeadroom);
            }
        } else {
            const int resCount = pass.itemCount[Structure_ZoneResidential];
            const int comCount = pass.itemCount[Structure_ZoneCommercial];
            const int indCount = pass.itemCount[Structure_ZoneIndustrial];
            const Uint32 zoneID = chooseCityEconomy(pass, turn.pBuilder, false);

            if (zoneID != NONE_ID && campaignAvailableToBuild(turn.pBuilder,zoneID)
                && findPlaceLocation(zoneID, cityPlacementPurpose(pass, zoneID)).isValid()) {
                yardTurn.itemID = zoneID; yardTurn.structureRule = "city_economy";
                logDebug("CITY-ZONE: Building %s (R:%d C:%d I:%d valves=R%+d C%+d I%+d surplus=%d)",
                    getItemNameByID(zoneID).c_str(), resCount, comCount, indCount,
                    pass.ownResValve, pass.ownComValve, pass.ownIndValve, powerSurplus);
            }
        }
    }
}

void QuantBot::vetYardChoice(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    // CampaignHelperFactoryLast (default on): the support house's first Heavy Factory waits
    // for its first Repair Yard and for the Starport to run out of heavy imports at or below
    // list price (or cash above 2,500). Every selector's choice is vetted here; the rule that
    // chose it keeps any hold it set, and its prerequisites are unaffected.
    if (pass.campaignHelperFactoryLast && yardTurn.itemID == Structure_HeavyFactory) {
        traceDecision("construction_rejected", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("item", yardTurn.itemID)
            .set("rule", yardTurn.structureRule).set("reason", "campaign_helper_factory_last"));
        yardTurn.itemID = NONE_ID;
        yardTurn.crimeServiceSite = Coord::Invalid();
    }
    // Common admission applies even to prerequisite and capital selectors.
    if (yardTurn.itemID == Structure_RepairYard && pass.repairCapacityDemand
        && !repairYardAdmitted(pass)) {
        traceDecision("construction_rejected", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("item", yardTurn.itemID)
            .set("rule", yardTurn.structureRule).set("reason", pass.repairCapacityReason));
        yardTurn.itemID = NONE_ID;
        yardTurn.crimeServiceSite = Coord::Invalid();
    }
    // All city power branches share the same investment decision.
    // Include committed consumers, but never change vanilla policy.
    // NuclearConsolidation (default off) chose a reactor to replace Wind Traps, not to size demand.
    if (yardTurn.isCitySim && (yardTurn.itemID == Structure_NuclearPlant || yardTurn.itemID == Structure_WindTrap)
        && (pass.itemCount[Structure_WindTrap] > 0
            || (botConfig().force.nuclearConsolidation && getHouse()->getNumItems(Structure_NuclearPlant) > 0))
        && std::string_view(yardTurn.structureRule) != "nuclear_consolidation") {
        const int need = std::max(1,getHouse()->getPowerRequirement()
            + pass.cityPowerReserve - getHouse()->getProducedPower());
        const Coord windSite = campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap)
            ? findPlaceLocation(Structure_WindTrap) : Coord::Invalid();
        // The selectors may deliberately choose emergency wind alongside a
        // pending reactor. Sizing must preserve that choice, not reopen the
        // already-reserved capacity project as a second nuclear order.
        const Coord nuclearSite = (!pass.techSavings || !powerGenerationPending(pass))
            && campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant)
            ? findPlaceLocation(Structure_NuclearPlant) : Coord::Invalid();
        const int windOutput = std::max(1,-data[Structure_WindTrap][houseID].power);
        const int windNeeded = (need+windOutput-1)/windOutput;
        const int cash = std::max(0,pass.money);
        // The footprint survey is capped once the base is roomy; its cap is
        // not a claim that only four windtraps fit. A genuinely cramped base
        // can still justify compact nuclear capacity.
        const int windSites = !windSite.isValid() ? 0
            : availableBaseFootprints >= QuantBotColonisationPolicy::kCrampedFootprints
                ? std::max(availableBaseFootprints, windNeeded) : std::max(1, availableBaseFootprints);
        const int protectedCash = std::max({1000, pass.cityWorkingReserve, cityBootstrapReserve(pass)});
        const bool nuclear = nuclearSite.isValid()
            && (onInstallments(turn, Structure_NuclearPlant)
                || (botConfig().force.cityPowerSizing || pass.techSavings
                    ? QuantBotBuildPolicy::preferNuclearPower(need, windOutput,
                        data[Structure_WindTrap][houseID].price, data[Structure_NuclearPlant][houseID].price,
                        windSites, cash, protectedCash, !getHouse()->hasPower() && !pass.techSavings)
                    : cash >= data[Structure_NuclearPlant][houseID].price));
        // NuclearConsolidation (default off): once a reactor stands, new capacity is a reactor too;
        // the Wind Traps it would otherwise add are exactly what consolidation retires.
        const bool consolidating = botConfig().force.nuclearConsolidation
            && getHouse()->getNumItems(Structure_NuclearPlant) > 0;
        const bool consolidated = consolidating && nuclearSite.isValid();
        // A yard that cannot build (or site) a reactor leaves new capacity to one that can, or to
        // the reactor already pending, unless the house is short of power right now.
        bool reactorElsewhere = false;
        if (consolidating && !consolidated && getHouse()->hasPower())
            for (const auto* structure : getStructureList())
                if (structure->getOwner() == getHouse() && structure->getHealth() > 0
                    && structure->getItemID() == Structure_ConstructionYard
                    && campaignAvailableToBuild(static_cast<const BuilderBase*>(structure), Structure_NuclearPlant)) {
                    reactorElsewhere = true;
                    break;
                }
        yardTurn.itemID = nuclear || consolidated ? Structure_NuclearPlant
            : reactorElsewhere ? NONE_ID : windSite.isValid() ? Structure_WindTrap : NONE_ID;
        if (yardTurn.itemID == NONE_ID) yardTurn.skipRemainingStructureLogic = true;
        traceDecision("city_generator_choice", AITelemetry::Record().set("item",yardTurn.itemID)
            .set("need",need).set("committed_demand",pass.committedPowerDemand).set("cash",cash)
            .set("forecast_growth",projectedPowerDemandGrowth).set("forecast_seconds",120)
            .set("zone_power_current",pass.currentZonePower).set("zone_power_mature",pass.matureZonePower)
            .set("zone_growth_headroom",pass.zoneGrowthHeadroom).set("power_shortage",!getHouse()->hasPower())
            .set("nuclear_available",campaignAvailableToBuild(turn.pBuilder,Structure_NuclearPlant))
            .set("nuclear_placement",placementScoreDetails[Structure_NuclearPlant])
            .set("nuclear_site",nuclearSite.isValid()).set("nuclear_price",data[Structure_NuclearPlant][houseID].price)
            .set("wind_needed",windNeeded).set("wind_site",windSite.isValid()).set("nuclear",nuclear)
            .set("installments",nuclear && onInstallments(turn, Structure_NuclearPlant))
            .set("sized_power",botConfig().force.cityPowerSizing).set("protected_cash",protectedCash)
            .set("wind_sites",windSites)
            .set("industrial_demand",pass.ownIndValve));
    }
    // Native measurements show long raw shortages in Vanilla (building decay),
    // and shorter city blackouts. Size anticipation from the actual next chosen
    // consumer, plus demand already committed by every yard; never invent growth.
    if (!pass.campaignHelperBeeline && botConfig().force.powerLeadBuildings>0 && lastCalculatedSpice>0
        && yardTurn.itemID!=NONE_ID && data[yardTurn.itemID][houseID].power>0
        && !powerGenerationPending(pass)
        && getHouse()->getProducedPower()<getHouse()->getPowerRequirement()
            + pass.committedPowerDemand
            + botConfig().force.powerLeadBuildings*data[yardTurn.itemID][houseID].power
        && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap)
        && pass.money>=buildingCapitalCost(pass,Structure_WindTrap)
        && findPlaceLocation(Structure_WindTrap).isValid()) {
        yardTurn.itemID=Structure_WindTrap;
        yardTurn.structureRule="power_lead_buildings";
        yardTurn.crimeServiceSite=Coord::Invalid();
    }
    if (!pass.campaignHelperBeeline && yardTurn.itemID!=NONE_ID && yardTurn.itemID!=Structure_WindTrap
        && campaignPowerNeeded(pass, std::max(0,data[yardTurn.itemID][houseID].power))
        && campaignAvailableToBuild(turn.pBuilder,Structure_WindTrap)) {
        yardTurn.itemID=Structure_WindTrap; yardTurn.structureRule="campaign_planned_power";
        yardTurn.crimeServiceSite=Coord::Invalid();
    }
    if (pass.sharedSpending && !pass.fundedCityProduction
        && (yardTurn.itemID==Structure_LightFactory || yardTurn.itemID==Structure_HeavyFactory || yardTurn.itemID==Structure_HighTechFactory)
        && getHouse()->getNumItems(yardTurn.itemID)>0) {
        const bool fundedLane=std::any_of(pass.capitalCandidates.begin(),pass.capitalCandidates.end(),[&](const auto& c) {
            return c.builder==turn.pBuilder->getObjectID() && c.item==yardTurn.itemID && c.score>0;
        });
        if (!fundedLane) {
            traceDecision("capital_order_blocked",AITelemetry::Record().set("plan",pass.capitalDecision)
                .set("builder",turn.pBuilder->getObjectID()).set("item",yardTurn.itemID).set("rule",yardTurn.structureRule)
                .set("reason","no_funded_production_bottleneck"));
            yardTurn.itemID=NONE_ID;
        }
    }
    // Dedup: skip if another CY already ordered this unique structure
    // this tick. Zones and turrets are allowed in multiples.
    if (yardTurn.itemID != NONE_ID) {
        bool isMultiBuild = (yardTurn.itemID == Structure_ZoneResidential
            || yardTurn.itemID == Structure_ZoneCommercial
            || yardTurn.itemID == Structure_ZoneIndustrial
            || yardTurn.itemID == Structure_RocketTurret
            || yardTurn.itemID == Structure_GunTurret
            || yardTurn.itemID == Structure_PoliceStation
            || yardTurn.itemID == Structure_Wall
            || yardTurn.itemID == Structure_Slab1);
        if (!isMultiBuild && pass.orderedThisTick.count(yardTurn.itemID)) {
            logDebug("DEDUP: Skipping %s — already ordered by another CY this tick",
                getItemNameByID(yardTurn.itemID).c_str());
            if (pass.emitStatsLog) traceDecision("construction_rejected", AITelemetry::Record()
                .set("builder", turn.pBuilder->getObjectID()).set("item", yardTurn.itemID)
                .set("rule", yardTurn.structureRule).set("reason", "deduplicated"));
            yardTurn.itemID = NONE_ID;
            yardTurn.crimeServiceSite = Coord::Invalid();
        }
    }

    // Retry useful economic work when another yard claimed the strategic
    // order, or a chosen structure has no feasible footprint. Never
    // default to residential regardless of demand or power.
    // A beachhead zone's site is the point of its order (InfantryBeachhead), whatever the general search finds.
    if (yardTurn.itemID != NONE_ID && yardTurn.itemID != Structure_RocketTurret
        && yardTurn.itemID != Structure_GunTurret && yardTurn.itemID != Structure_PoliceStation
        && !(yardTurn.structureRule && std::string_view(yardTurn.structureRule) == "beachhead_zone")
        && !findPlaceLocation(yardTurn.itemID, cityPlacementPurpose(pass, yardTurn.itemID)).isValid()) {
        if (pass.emitStatsLog) logDebug("PRODUCTION: CY=%u no site for item=%u", turn.pBuilder->getObjectID(), yardTurn.itemID);
        if (pass.emitStatsLog) traceDecision("construction_rejected", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("item", yardTurn.itemID)
            .set("rule", yardTurn.structureRule).set("reason", "no_site")
            .set("placement",placementScoreDetails[placementCacheKey(yardTurn.itemID, cityPlacementPurpose(pass, yardTurn.itemID))]));
        yardTurn.itemID = NONE_ID;
    }
    if (yardTurn.isCitySim && yardTurn.itemID != NONE_ID
        && (yardTurn.structureRule == std::string("city_economy") || yardTurn.structureRule == std::string("city_economy_fallback"))
        && pass.money < data[yardTurn.itemID][houseID].price) {
        yardTurn.itemID=NONE_ID;
        yardTurn.skipRemainingStructureLogic=true;
    }
    // A validated growth-cap project is the one order that may stand below
    // its price here: the engine charges it in installments out of arriving
    // income, and queuedProductionCost already withholds its whole unpaid
    // remainder from every later pass, so nothing else spends that income.
    if ((pass.vanillaEconomy || yardTurn.isCitySim) && yardTurn.itemID != NONE_ID && pass.money < data[yardTurn.itemID][houseID].price
        && !onInstallments(turn, yardTurn.itemID)
        && !(yardTurn.isCitySim && !getHouse()->hasPower()
            && (yardTurn.itemID == Structure_WindTrap || yardTurn.itemID == Structure_NuclearPlant))) {
        if (pass.emitStatsLog) traceDecision("construction_rejected", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("item", yardTurn.itemID)
            .set("rule", yardTurn.structureRule).set("reason", "committed_cash")
            .set("spendable", pass.money).set("queued_production_cost", pass.queuedProductionCost));
        yardTurn.itemID = NONE_ID;
        yardTurn.unfundedHold = costlyEconomy();
    }
    // Paid imports must still be delivered. If they fill the last slots,
    // wait before adding a refinery that could spawn another worker first.
    // Once the fleet has arrived, capacity-only refineries are safe again.
    if (yardTurn.itemID==Structure_Refinery && pass.engineHarvesterLimit>0
        && pass.actualHarvesters<pass.engineHarvesterLimit
        && pass.itemCount[Unit_Harvester]+pass.itemCount[Unit_RebelHarvester]>=pass.engineHarvesterLimit) {
        traceDecision("construction_rejected", AITelemetry::Record()
            .set("builder",turn.pBuilder->getObjectID()).set("item",yardTurn.itemID)
            .set("rule",yardTurn.structureRule).set("reason","pending_worker_capacity"));
        yardTurn.itemID=NONE_ID;
    }
    if (yardTurn.isCitySim && DuneCity::isCityZoneStructure(yardTurn.itemID)
        && getHouse()->getProducedPower()-getHouse()->getPowerRequirement()<24) {
        traceDecision("construction_rejected",AITelemetry::Record()
            .set("builder",turn.pBuilder->getObjectID()).set("item",yardTurn.itemID)
            .set("rule",yardTurn.structureRule).set("reason","city_growth_power_headroom"));
        yardTurn.itemID=NONE_ID;
        yardTurn.skipRemainingStructureLogic=true;
    }
    if (yardTurn.itemID==Structure_RocketTurret && !pass.routineRocketsAllowed
        && std::string_view(yardTurn.structureRule)!="perimeter_battery"
        && std::string_view(yardTurn.structureRule)!="ground_threat"
        && std::string_view(yardTurn.structureRule)!="vanilla_core_defence"
        && std::string_view(yardTurn.structureRule)!="turret_cluster"
        && std::string_view(yardTurn.structureRule)!="air_raid_defence"
        // InfantryBeachhead: the first turrets hold a captured formation; they cannot wait for the core.
        && std::string_view(yardTurn.structureRule)!="beachhead_turret") {
        yardTurn.itemID=NONE_ID;
        yardTurn.crimeServiceSite=Coord::Invalid();
        yardTurn.structureRule="core_infrastructure_before_more_rockets";
    }
    if (yardTurn.itemID==Structure_RocketTurret && pass.citySimEnabled && pass.spiceShare<=0
        && pass.desiredWorkers==0 && pass.earlyRocketLimit>2 && !pass.routineRocketsUnrestricted
        && pass.itemCount[Structure_RocketTurret]>=2 && !pass.airEngaged
        && std::string_view(yardTurn.structureRule)!="ground_threat"
        && std::string_view(yardTurn.structureRule)!="perimeter_battery"
        && std::string_view(yardTurn.structureRule)!="turret_cluster"
        && std::string_view(yardTurn.structureRule)!="early_rocket_cover"
        && std::string_view(yardTurn.structureRule)!="air_raid_defence"
        && std::string_view(yardTurn.structureRule)!="beachhead_turret") {
        yardTurn.itemID=NONE_ID;yardTurn.crimeServiceSite=Coord::Invalid();
        yardTurn.structureRule="funded_standing_battery_required";
    }
    // CampaignHelperBeeline (default off): while the opening ladder is unfinished no choice
    // outside it is placed (the substitutions above are skipped, so its step is not replaced).
    if (pass.campaignHelperBeeline && yardTurn.itemID != NONE_ID
        && !campaignHelperBeelineAdmits(pass, yardTurn.itemID)) {
        traceDecision("construction_rejected", AITelemetry::Record()
            .set("builder", turn.pBuilder->getObjectID()).set("item", yardTurn.itemID)
            .set("rule", yardTurn.structureRule).set("reason", "campaign_helper_beeline"));
        yardTurn.itemID = NONE_ID;
        yardTurn.crimeServiceSite = Coord::Invalid();
    }
    if (pass.emitStatsLog) logDebug("BUILD-CHOICE: CY=%u item=%u credits=%d skip=%d",
        turn.pBuilder->getObjectID(), yardTurn.itemID, pass.money, yardTurn.skipRemainingStructureLogic);
    // A later power/tech override cannot reuse a service's 1x1 site.
    const auto* protectedProject=pass.protectionCapital && capitalPending(pass)
        ? &pass.capitalCandidates[pass.capitalChoice] : nullptr;
    const bool protectedSite=protectedProject
        && protectedProject->builder==turn.pBuilder->getObjectID()
        && protectedProject->item==yardTurn.itemID
        && (std::string_view(protectedProject->reason)=="ground_threat"
            || std::string_view(protectedProject->kind)=="city_supply");
    // VanillaCoreDefence chose its emplacement beside the threatened core (Gun Turrets too).
    const bool coreDefenceSite = yardTurn.structureRule
        && std::string_view(yardTurn.structureRule) == "vanilla_core_defence";
    const bool fieldSite = yardTurn.structureRule
        && std::string_view(yardTurn.structureRule) == "spice_field_outpost"
        && (yardTurn.itemID == Structure_Refinery || yardTurn.itemID == Structure_GunTurret);
    // TurretClusters / PalaceDistricts / ParkDistricts (default off) chose their sites (cluster Gun Turrets too).
    const bool economySite = yardTurn.structureRule
        && (std::string_view(yardTurn.structureRule) == "turret_cluster"
            || std::string_view(yardTurn.structureRule) == "palace_district"
            || std::string_view(yardTurn.structureRule) == "park_district"
            // Redevelopment (default off; QuantBotRedevelop.cpp): the site is the point of the order.
            || std::string_view(yardTurn.structureRule) == "lane_park"
            || std::string_view(yardTurn.structureRule) == "lot_park_clear"
            || std::string_view(yardTurn.structureRule) == "lot_park_fill"
            || std::string_view(yardTurn.structureRule) == "pollution_relocation"
            // LowValuePalaces / FrontPalaces (default off; QuantBotCityLessons.cpp): the planned site is the
            // behaviour. Without these two the site was cleared here and the Palace placed by the general search.
            || std::string_view(yardTurn.structureRule) == "low_value_palace"
            || std::string_view(yardTurn.structureRule) == "front_palace"
            // InfantryBeachhead (default off): the zone's lot on the captured formation.
            || std::string_view(yardTurn.structureRule) == "beachhead_zone");
    if (yardTurn.itemID != Structure_RocketTurret && yardTurn.itemID != Structure_PoliceStation && !protectedSite
        && !coreDefenceSite && !fieldSite && !economySite)
        yardTurn.crimeServiceSite = Coord::Invalid();
}

bool QuantBot::placeYardChoice(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    const Uint32 variant = yardTurn.itemID != NONE_ID || !yardTurn.skipRemainingStructureLogic
        ? chooseTornieStructure(turn.pBuilder, yardTurn.itemID, pass.money) : Uint32(NONE_ID);
    if (yardTurn.structureRule!=std::string_view("storage_capacity")
        && variant != yardTurn.itemID && campaignAvailableToBuild(turn.pBuilder,variant)
        && findPlaceLocation(variant).isValid()) {
        yardTurn.itemID = variant;
        yardTurn.crimeServiceSite = Coord::Invalid();
    }
    // Recheck after variant selection and earlier yards' accepted decisions.
    if (yardTurn.itemID == Structure_RepairYard && pass.repairCapacityDemand
        && !repairYardAdmitted(pass)) yardTurn.itemID = NONE_ID;
    if (yardTurn.itemID != NONE_ID && !vanillaBoomAdmits(pass, yardTurn.itemID)) return false;
    Coord selectedPlaceLocation = Coord::Invalid();
    if (yardTurn.itemID != NONE_ID && campaignAvailableToBuild(turn.pBuilder,yardTurn.itemID)) {
        if (yardTurn.itemID == Structure_RepairYard && pass.repairCapacityDemand)
            selectedPlaceLocation = repairCapacitySite(pass);
        else if (yardTurn.crimeServiceSite.isValid()) selectedPlaceLocation = yardTurn.crimeServiceSite;
        else if (yardTurn.itemID == Structure_PoliceStation) {
            // Legacy demand/emergency rules use the same bounded service
            // scorer; no alternate full-map search bypasses its overlap costs.
            Uint32 service = NONE_ID;
            selectCityServiceInvestment(turn.pBuilder,pass.money,true,service,selectedPlaceLocation,false,yardTurn.itemID);
        } else if (yardTurn.itemID == Structure_RocketTurret
            && yardTurn.structureRule == std::string("perimeter_battery")) {
            selectedPlaceLocation = findPerimeterTurretLocation();
        } else if (yardTurn.itemID == Structure_RocketTurret
            && yardTurn.structureRule == std::string("front_battery")) {
            // The battery rule chose this order, so it also chooses the
            // site: the city coverage planner has no front. Free ground
            // first; the clearance fallback answers only when there is
            // none, and it answers with the tile of the single own lot
            // the emplacement will displace.
            selectedPlaceLocation = findFrontBatteryPlaceLocation();
            if (selectedPlaceLocation.isInvalid())
                selectedPlaceLocation = findBatteryClearanceSite();
        } else selectedPlaceLocation = (yardTurn.itemID == Structure_RocketTurret || yardTurn.itemID == Structure_GunTurret)
            ? findEffectiveTurretPlaceLocation(yardTurn.itemID) : findPlaceLocation(yardTurn.itemID, cityPlacementPurpose(pass, yardTurn.itemID));
    }

    // An idle yard does not wait for a dearer project while it can
    // afford a demanded plot. This also covers deduplication, failed
    // placement and saving rules that set skipRemainingStructureLogic.
    int selectedCost=yardTurn.itemID!=NONE_ID ? purchasePrice(turn.pBuilder,yardTurn.itemID) : 0;
    if (selectedPlaceLocation.isValid())
        for (const auto& foundation:foundationOrders(turn.pBuilder,yardTurn.itemID,selectedPlaceLocation))
            selectedCost+=purchasePrice(turn.pBuilder,foundation.item);
    // Elective service orders cannot spend the working till or money owed to
    // paid queues. Actual dangerous-crime responses retain their native route.
    if (pass.cityLandValueServices && yardTurn.itemID==Structure_PoliceStation
        && pass.dangerousCrimeProperties==0
        && int64_t(pass.money)<int64_t(selectedCost)+std::max(2000,pass.cityWorkingReserve)) {
        if (capitalPending(pass)
            && pass.capitalCandidates[pass.capitalChoice].builder==turn.pBuilder->getObjectID()
            && pass.capitalCandidates[pass.capitalChoice].item==Structure_PoliceStation) {
            pass.capitalChoice=-1;pass.protectionCapital=false;
        }
        yardTurn.itemID=NONE_ID;selectedPlaceLocation=Coord::Invalid();
        yardTurn.crimeServiceSite=Coord::Invalid();yardTurn.skipRemainingStructureLogic=false;
        yardTurn.structureRule="city_land_value_working_cash";
    }
    if (yardTurn.isCitySim && !turn.pBuilder->isUpgrading() && !turn.pBuilder->isOnHold()
        && turn.pBuilder->getProductionQueueSize()==0
        && !(pass.protectionCapital && capitalPending(pass))
        && !yardTurn.serviceSavingHold
        // An installment-funded growth-cap project is deliberately short
        // of its full price. That is not "cannot afford it": replacing it
        // with a plot here is what prevented it from ever being ordered.
        && !onInstallments(turn, yardTurn.itemID)
        && (!selectedPlaceLocation.isValid() || pass.money<selectedCost
            || !spendingAdmits(pass, yardTurn.itemID, selectedCost))) {
        Uint32 zone=affordableCityZone(pass, turn.pBuilder,pass.money);
        const char* zoneRule="idle_city_growth";
        // EconomyFirst (low / no spice city maps): with no demanded zone, an idle yard still zones in Stefan's mix,
        // while zones are under his share of its orders (QuantBot::economyFirstZone). Here, after every other rule,
        // the ordinary ladder chooses first (quantbot_no_spice_city at 32601bbb0: the zone used to take the first order).
        if (zone==NONE_ID && pass.economyFirstActive) { zone=economyFirstZone(pass); zoneRule="economy_first_zone"; }
        if (zone!=NONE_ID) {
            yardTurn.itemID=zone;selectedPlaceLocation=findPlaceLocation(zone, cityPlacementPurpose(pass, zone));
            yardTurn.crimeServiceSite=Coord::Invalid();yardTurn.structureRule=zoneRule;
            yardTurn.skipRemainingStructureLogic=false;
        }
    }
    if (yardTurn.serviceSavingHold && yardTurn.itemID==NONE_ID)
        traceDecision("city_service_saving",AITelemetry::Record()
            .set("builder",turn.pBuilder->getObjectID()).set("rule",yardTurn.structureRule)
            .set("spendable",pass.money).set("projected_cash",pass.cashFlow.projectedCash));

    // Refuse the optional fourth before queuing any of its foundations.
    if (yardTurn.itemID == Structure_Refinery && !rushPurchaseAdmitted(pass, yardTurn.itemID)) return true;

    if (AITelemetry::log().enabled() && (yardTurn.itemID != NONE_ID || pass.emitStatsLog)) {
        AITelemetry::Record site;
        site.set("valid", selectedPlaceLocation.isValid()).set("x", selectedPlaceLocation.x).set("y", selectedPlaceLocation.y);
        if (selectedPlaceLocation.isValid() && currentGame->getCitySimulation()) {
            auto* sim = currentGame->getCitySimulation();
            const int x = selectedPlaceLocation.x, y = selectedPlaceLocation.y;
            const auto size = getStructureSize(yardTurn.itemID);
            const auto roads = cityRoadImpact(getMap(), x, y, size.x, size.y, yardTurn.itemID, planningOccupancy());
            const auto cacheKey = placementCacheKey(yardTurn.itemID, cityPlacementPurpose(pass, yardTurn.itemID));
            const auto cached = placementCache.find(cacheKey);
            if (cached != placementCache.end() && cached->second == selectedPlaceLocation)
                site.set("placement_quality", placementScoreDetails[cacheKey]);
            site.set("road_connections_preserved", roads.preservesConnections)
                .set("roads_covered", roads.roadsCovered).set("redundant_roads_reused",roads.redundantRoadsCovered).set("junction_bonus", roads.junctionBonus);
            site.set("pollution", sim->getPollutionDensityMap().worldGet(x, y))
                .set("crime", sim->getCrimeRateMap().worldGet(x, y))
                .set("traffic", sim->getTrafficDensityMap().worldGet(x, y))
                .set("land_value", sim->getLandValueMap().worldGet(x, y));
        }
        traceDecision("construction_selection", AITelemetry::Record().set("capital_plan",pass.capitalDecision).set("builder", turn.pBuilder->getObjectID())
            .set("item", yardTurn.itemID).set("rule", yardTurn.structureRule).set("skip", yardTurn.skipRemainingStructureLogic)
            .set("state", decisionState(pass)).set("site", site));
    }

    if (selectedPlaceLocation.isValid()) {
        // Plan redevelopment against the ground after its zones are
        // removed. Buildings consumed their old foundations at placement,
        // so replacement buildings need newly queued slabs as well.
        std::vector<Uint32> zonesToRemove;
        const bool redevelop = redevelopmentZones(yardTurn.itemID, selectedPlaceLocation, zonesToRemove);
        // The battery clearance fallback deliberately does NOT join the
        // redevelopment route here. Accepting an order into a yard's
        // queue is not payment and does not place anything: the order
        // can still be cancelled, outbid, re-sited or lost with the
        // yard, and a lot demolished now would be a pure loss. The lot
        // stays standing; it is displaced by commitBatteryClearance()
        // at the moment finished material is actually placed on it.
        // Plan foundations against the ground after clearance, without
        // changing the live map. The former building consumed its old
        // foundation, so a new slab is queued where needed.
        std::vector<Uint32> clearanceLots;
        const bool batteryClearance = !redevelop && yardTurn.itemID == Structure_RocketTurret
            && yardTurn.structureRule == std::string("front_battery")
            && batteryClearanceZones(selectedPlaceLocation, clearanceLots, batteryAnchor());
        const auto plan = foundationPlan(turn.pBuilder,yardTurn.itemID,selectedPlaceLocation,
            batteryClearance ? clearanceLots : zonesToRemove);
        if (!plan.complete) {
            traceDecision("construction_rejected",AITelemetry::Record()
                .set("builder",planningBuilder).set("item",yardTurn.itemID).set("rule",yardTurn.structureRule)
                .set("reason","foundation_incomplete")
                .set("x",selectedPlaceLocation.x).set("y",selectedPlaceLocation.y));
            return true;
        }
        const auto& foundations=plan.orders;
        // A Park needs no foundation, but the site its rule chose (a spare lane, a cleared lot,
        // a district block) is the point of the order: keep it rather than re-searching at placement.
        // So is a relocated Industrial zone's site, clear of our homes.
        const bool keepsChosenSite = yardTurn.crimeServiceSite.isValid()
            && (yardTurn.itemID == Structure_Park
                || (yardTurn.itemID == Structure_ZoneIndustrial && yardTurn.structureRule
                    && std::string_view(yardTurn.structureRule) == "pollution_relocation")
                // LowValuePalaces / FrontPalaces: the planned site is the behaviour (their first test runs
                // showed every Palace placed elsewhere by the placement re-search).
                || (yardTurn.itemID == Structure_Palace && yardTurn.structureRule
                    && (std::string_view(yardTurn.structureRule) == "low_value_palace"
                        || std::string_view(yardTurn.structureRule) == "front_palace")));
        // AiPlanBuilding: the building is planned on its site as a human plans one; the yard places it
        // there when it is finished. Not a building on foundations (a slab under a planned plot would
        // overlap it), a redevelopment or battery-clearance site (occupied until the building comes),
        // a site its rule watches itself (keepsChosenSite), a road or a slab.
        const bool planOrder = planBuildingActive() && foundations.empty() && !redevelop && !batteryClearance
            && !keepsChosenSite && ConstructionYard::isReservableItem(yardTurn.itemID)
            && yardTurn.itemID != Structure_Road && yardTurn.itemID != Structure_Slab1
            && yardTurn.itemID != Structure_Slab4;
        // Behind its plans (AiPlanBuildingAhead, yardOrderSlots) a yard only plans.
        if (turn.pBuilder->getProductionQueueSize() > 0 && !planOrder) return true;
        int foundationCost=0;
        for (const auto& foundation:foundations) foundationCost+=purchasePrice(turn.pBuilder,foundation.item);
        if (!spendingAdmits(pass, yardTurn.itemID, purchasePrice(turn.pBuilder, yardTurn.itemID) + foundationCost))
            return true;
        turn.spendingItem = yardTurn.itemID;
        // Foundations are queued ahead of the building, so this is where the
        // whole production start budget has to be payable: the foundations
        // plus the building's first installment. The execution check then
        // asks for the installment alone, because queueing the foundations
        // has already charged their cost against this pass's money.
        //
        // A blackout exemption matches produceItemWithLogging(): the cheap
        // generator that restores income must not be refused here because an
        // unpaid queue has withheld the planner's virtual money, or a city
        // with a reactor in flight could never recover under concrete rules.
        const bool emergencyGenerator = !getHouse()->hasPower()
            && (yardTurn.itemID == Structure_WindTrap || yardTurn.itemID == Structure_NuclearPlant);
        const int acceptanceFloor = onInstallments(turn, yardTurn.itemID)
            ? CityEconomyInvestmentPolicy::productionStartBudget(
                  purchasePrice(turn.pBuilder,yardTurn.itemID),foundationCost,cityBuildTicks(pass, yardTurn.itemID))
            : purchasePrice(turn.pBuilder,yardTurn.itemID)+foundationCost;
        const bool cityWorOrder = pass.citySimEnabled && yardTurn.itemID == Structure_WOR;
        const int64_t fundingFloor = int64_t(acceptanceFloor)
            + (cityWorOrder ? pass.cityWorCashReserve : 0);
        if ((!foundations.empty() || cityWorOrder) && !emergencyGenerator && pass.money < fundingFloor) {
            traceDecision("capital_order_blocked",AITelemetry::Record().set("plan",pass.capitalDecision)
                .set("builder",planningBuilder).set("item",yardTurn.itemID)
                .set("reason",cityWorOrder ? "city_anti_air_reserve" : "foundation_budget")
                .set("price",purchasePrice(turn.pBuilder,yardTurn.itemID)).set("foundation_cost",foundationCost)
                .set("acceptance_floor",fundingFloor).set("installments",onInstallments(turn, yardTurn.itemID))
                .set("spendable",pass.money));
            return true;
        }
        size_t foundationsQueued=0;
        // Only this order's slabs and sites go: an order already in the
        // queue keeps the site it was planned for.
        auto cancelFoundations=[&]() {
            for (size_t i=0;i<foundationsQueued;++i) {
                doCancelItem(turn.pBuilder,foundations[i].item);
                yardTurn.placeLocations->pop_back();
            }
        };
        for (const auto& foundation : foundations) {
            // These slabs belong to the validated blackout recovery site.
            // Its unpaid reactor reservation must not block the slabs while
            // allowing only the generator itself through the same guard.
            turn.emergencyFoundationOrder = emergencyGenerator;
            if (!produceItemWithLogging(pass, turn, foundation.item,__LINE__,"building_foundation")) break;
            yardTurn.placeLocations->push_back(Coord(foundation.x,foundation.y));
            ++foundationsQueued;
        }
        turn.emergencyFoundationOrder = false;
        if (foundationsQueued!=foundations.size()) {
            cancelFoundations();
            return true;
        }
        if (!foundations.empty() || keepsChosenSite)
            yardTurn.placeLocations->push_back(selectedPlaceLocation);
        turn.planSite = planOrder ? selectedPlaceLocation : Coord::Invalid();
        const bool ordered = produceItemWithLogging(pass, turn, yardTurn.itemID, __LINE__, yardTurn.structureRule);
        turn.planSite = Coord::Invalid();
        // The engine holds a plan's plot: no site of our own to keep or place for it.
        const bool asPlan = ordered && planOrder && turn.pBuilder->getProductionQueue().back().reservationID != 0;
        if (ordered && !asPlan) orderedBuildings[planningBuilder] = {yardTurn.itemID, getGameCycleCount()};
        if (ordered) {
            if (pass.cityLandValueServices && yardTurn.itemID==Structure_PoliceStation)
                traceDecision("city_land_value_police_order",AITelemetry::Record()
                    .set("builder",turn.pBuilder->getObjectID()).set("x",selectedPlaceLocation.x)
                    .set("y",selectedPlaceLocation.y).set("rule",yardTurn.structureRule)
                    .set("protected_allocation",std::string_view(yardTurn.structureRule)=="city_land_value_police")
                    .set("target_funding",botConfig().force.cityGrowthStageTax
                        ? 100 : botConfig().force.cityLandValueFundingPercent)
                    .set("price",purchasePrice(turn.pBuilder,yardTurn.itemID)).set("foundation_cost",foundationCost)
                    .set("remaining_planning_cash",pass.money).set("working_cash_floor",2000));
            if (yardTurn.isCitySim && yardTurn.itemID != Structure_Road && yardTurn.itemID != Structure_Slab1
                && yardTurn.itemID != Structure_Slab4) {
                if (yardTurn.crimeServiceSite.isValid()) nonServiceConstructionOrders = 0;
                else nonServiceConstructionOrders = std::min<Uint32>(6, nonServiceConstructionOrders + 1);
            }
            if (redevelop) {
                AITelemetry::Record removed;
                for (Uint32 id : zonesToRemove) {
                    auto* zone=dynamic_cast<ZoneStructure*>(currentGame->getObjectManager().getObject(id));
                    if (!zone || !zone->mayBeRemovedBy(getHouse())) continue;
                    const Coord z=zone->getLocation();
                    const auto* sim=currentGame->getCitySimulation();
                    const auto& state=sim->getHouseState(getHouse()->getHouseID());
                    const int demand=zone->getItemID()==Structure_ZoneResidential ? state.resValve
                        : zone->getItemID()==Structure_ZoneCommercial ? state.comValve : state.indValve;
                    removed.set(std::to_string(id),AITelemetry::Record().set("item",zone->getItemID())
                        .set("demand",demand).set("land_value",sim->getLandValueMap().worldGet(z.x,z.y))
                        .set("density",getMap().getTile(z.x,z.y)->getCityZoneDensity()));
                    pass.itemCount[zone->getItemID()]--;
                    zone->demolish();
                }
                traceDecision("redevelopment_committed", AITelemetry::Record().set("builder",planningBuilder)
                    .set("item",yardTurn.itemID).set("x",selectedPlaceLocation.x).set("y",selectedPlaceLocation.y)
                    .set("removed_zones",removed));
            }
            // A clearance reservation records an intention only. The
            // lot named here is still standing and stays standing
            // unless and until commitBatteryClearance() displaces it.
            if (batteryClearance) traceDecision("front_battery_clearance_reserved",
                AITelemetry::Record().set("builder",planningBuilder)
                    .set("x",selectedPlaceLocation.x).set("y",selectedPlaceLocation.y)
                    .set("lot",clearanceLots.empty() ? Uint32(NONE_ID) : clearanceLots.front())
                    .set("foundation_orders",int(foundations.size())));
            if (yardTurn.itemID==Structure_Refinery || yardTurn.itemID==Structure_Doublefinery) {
                const int freeWorkers = yardTurn.itemID == Structure_Doublefinery ? 2 : 1;
                pass.itemCount[Unit_Harvester] += pass.engineHarvesterLimit == 0 ? freeWorkers
                    : std::min(freeWorkers, std::max(0,pass.engineHarvesterLimit
                        - pass.itemCount[Unit_Harvester] - pass.itemCount[Unit_RebelHarvester]));
            }
            if (!asPlan) reservedStructures[planningBuilder] = {yardTurn.itemID, selectedPlaceLocation};
            // AirRaidTurrets: the order stands, so it counts against the pace and the raid's cap.
            if (yardTurn.itemID == Structure_RocketTurret && yardTurn.structureRule
                && std::string_view(yardTurn.structureRule) == "air_raid_defence")
                noteAirRaidTurretOrdered(pass, turn, selectedPlaceLocation);
            // AirportTurrets: one line per order for the match tables (the turret's price with its
            // foundation; for the Wind Trap that powers it, its price).
            if (yardTurn.structureRule && (std::string_view(yardTurn.structureRule) == "airport_guard"
                                           || std::string_view(yardTurn.structureRule) == "airport_guard_power")) {
                const bool turret = yardTurn.itemID == Structure_RocketTurret;
                SDL_Log("CITY_AIRPORT_GUARD: house=%d item=%d turret_at=%d/%d airport=%u ring=%d price=%d cycle=%u",
                        getHouse()->getHouseID(), int(yardTurn.itemID), selectedPlaceLocation.x, selectedPlaceLocation.y,
                        airportGuardPlan.airport, airportGuardPlan.ring,
                        turret ? airportGuardPlan.cost : purchasePrice(turn.pBuilder, yardTurn.itemID), getGameCycleCount());
                traceDecision("airport_guard_ordered", AITelemetry::Record().set("item", yardTurn.itemID)
                    .set("x", selectedPlaceLocation.x).set("y", selectedPlaceLocation.y)
                    .set("airport", airportGuardPlan.airport).set("ring", airportGuardPlan.ring)
                    .set("unguarded", airportGuardPlan.unguarded).set("money", pass.money));
            }
            if (!asPlan && yardTurn.placeLocations->empty()) yardTurn.placeLocations->push_back(selectedPlaceLocation);
            traceDecision("site_reserved", AITelemetry::Record().set("builder", planningBuilder)
                .set("item", yardTurn.itemID).set("x", selectedPlaceLocation.x).set("y", selectedPlaceLocation.y));
            pass.orderedThisTick.insert(yardTurn.itemID);
            pass.itemCount[yardTurn.itemID]++;
            // Other yards share the pending count. Close the new early allowance
            // immediately, without changing mature coverage or the legacy control.
            if (yardTurn.itemID==Structure_RocketTurret && pass.earlyRocketLimit>2
                && !pass.routineRocketsUnrestricted
                && pass.itemCount[Structure_RocketTurret]>=pass.earlyRocketLimit)
                pass.routineRocketsAllowed=false;
            if (yardTurn.itemID == Structure_Doublefinery) pass.itemCount[Structure_Refinery] += 2;
            else if (yardTurn.itemID == Structure_Worfinery) ++pass.itemCount[Structure_Refinery];

            if (yardTurn.itemID == pass.strategicReserveItem) pass.strategicReserveCost = 0;
            clearPlacementCache();
        } else {
            cancelFoundations();
        }
    }
    else if (yardTurn.itemID != NONE_ID && campaignAvailableToBuild(turn.pBuilder,yardTurn.itemID)) {
        // Extend the buildable area with concrete for anything QuantBot
        // would have founded anyway; the same policy decides both, so a
        // building never waits for ground it would not have prepared.
        bool needsConcreteExpansion = getGameInitSettings().getGameOptions().concreteRequired
            && QuantBotBuildPolicy::foundationRequiredForItem(yardTurn.itemID);

        // CampaignHelperNoConcrete (default on): that support house never lays a slab.
        if (needsConcreteExpansion && !campaignHelperNoConcrete()
            && campaignAvailableToBuild(turn.pBuilder,Structure_Slab1)) {
            Coord slabLocation = findSlabPlaceLocation(Structure_Slab1);
            if (slabLocation.isValid()) {
                produceItemWithLogging(pass, turn, Structure_Slab1,__LINE__,"concrete_expansion");
                logDebug("Building concrete slab to expand buildable area for itemID %d at (%d,%d)", yardTurn.itemID, slabLocation.x, slabLocation.y);
            } else {
                // Cannot place slab - silenced (too spammy)
            }
        } else {
            logDebug("Cannot build itemID %d: no place to build and slabs not available", yardTurn.itemID);
        }
    }
    else if (yardTurn.itemID != NONE_ID && !campaignAvailableToBuild(turn.pBuilder,yardTurn.itemID)) {
        logDebug("Cannot build itemID %d: not available (prerequisites not met)", yardTurn.itemID);
    }
    else if (yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic && pass.emitStatsLog) {
        logDebug("No structure selected to build (money: %d, skipRemaining: %d)", pass.money, yardTurn.skipRemainingStructureLogic);
    }
    return false;
}

void QuantBot::useSpareYardCapacity(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    auto& data = currentGame->objectData.data;
    if (pass.vanillaBoomArmy) return;
    // Only use spare yard capacity, after all strategic/city choices.
    if (yardTurn.isCitySim && yardTurn.itemID == NONE_ID && !yardTurn.skipRemainingStructureLogic
        && !pass.roadMaintenanceAttempted && !turn.pBuilder->isUpgrading()
        && turn.pBuilder->getProductionQueueSize() == 0 && campaignAvailableToBuild(turn.pBuilder,Structure_Road)) {
        pass.roadMaintenanceAttempted = true;
        const int roadPrice = std::max(1,data[Structure_Road][houseID].price);
        const int roadBudget = std::max(0, pass.money - pass.economyReserve);
        const int repaired = queueCityRoadRepairs(turn.pBuilder, std::min(8, roadBudget / roadPrice));
        pass.money -= repaired*roadPrice;
        pass.capitalOrderedCost += repaired*roadPrice;
        if (repaired) traceDecision("capital_road_batch",AITelemetry::Record().set("capital_plan",pass.capitalDecision)
            .set("builder",planningBuilder).set("count",repaired).set("price",roadPrice).set("cost",repaired*roadPrice));
    }

    // The ordinary spare-concrete rule stops at 500 credits. An inland bare
    // yard can reach that floor before any sand-fronted refinery is in range.
    // Rescue only that first-income dead end; working openings keep their exact orders.
    if (botConfig().force.firstRefineryBridge && gameMode == GameMode::Custom && !campaignPolicyApplies()
        && !pass.citySimEnabled && pass.money <= 500 && pass.itemCount[Structure_Refinery] == 0
        && getGameInitSettings().getGameOptions().concreteRequired
        && pass.actualHarvesters == 0 && getHouse()->getNumLostItems(Structure_Refinery) == 0
        && pass.mapSpiceHarvesterTarget > 0 && !yardTurn.skipRemainingStructureLogic
        && yardTurn.itemID == NONE_ID && turn.pBuilder->getProductionQueueSize() == 0
        && campaignAvailableToBuild(turn.pBuilder, Structure_Refinery)
        && campaignAvailableToBuild(turn.pBuilder, Structure_Slab1)
        && findPlaceLocation(Structure_Refinery).isInvalid()) {
        Coord refinery = Coord::Invalid();
        int steps = 0, cost = 0;
        const Coord slab = firstRefineryBridgeSlab(turn.pBuilder, pass.money, refinery, steps, cost);
        if (slab.isValid() && produceItemWithLogging(pass, turn, Structure_Slab1, __LINE__, "first_refinery_bridge")) {
            yardTurn.placeLocations->push_back(slab);
            traceDecision("first_refinery_bridge", AITelemetry::Record()
                .set("builder", planningBuilder).set("x", slab.x).set("y", slab.y)
                .set("refinery_x", refinery.x).set("refinery_y", refinery.y)
                .set("remaining_slabs", steps).set("project_cost", cost).set("cash", pass.money)
                .set("placement_quality", placementScoreDetails[placementCacheKey(Structure_Refinery, PlacementPurpose::Ordinary)]));
        }
    }

    // City yards use the demand-ranked fallback before placement above.
    // Outside city mode an otherwise idle yard can extend concrete, but
    // only where concrete means something.
    if (!yardTurn.isCitySim && getGameInitSettings().getGameOptions().concreteRequired && !campaignHelperNoConcrete()
        && !yardTurn.skipRemainingStructureLogic && !yardTurn.unfundedHold && pass.money > 500
        && turn.pBuilder->getProductionQueueSize() < 1
        && yardTurn.itemID == NONE_ID && campaignAvailableToBuild(turn.pBuilder,Structure_Slab1)) {
        Coord slabLocation = findSlabPlaceLocation(Structure_Slab1);
        if (slabLocation.isValid()) produceItemWithLogging(pass, turn, Structure_Slab1,__LINE__,"concrete_expansion");
    }
}

bool QuantBot::placeYardStructure(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn) {
    int houseID = getHouse()->getHouseID();
    const Uint32 yardID = turn.pBuilder->getObjectID();
    if (!turn.pBuilder->isWaitingToPlace()) heldWithoutSiteSince.erase(yardID);
    // AiCancelStuckBuild: how long this yard's finished building has waited (with the switch off
    // only for the AI_STUCK_BUILD held line), and why it waits this pass.
    trackStuckBuild(turn.pBuilder);
    const char* waitReason = "waiting";
    // Once the finished building has waited the timeout, the wait is counted (AI_STUCK_BUILD held,
    // switch off too) and, switch on, the building is cancelled and refunded.
    auto settleStuckWait = [&]() {
        if (!turn.pBuilder->isWaitingToPlace()) return;
        const auto stuck = stuckBuilds.find(yardID);
        if (stuck == stuckBuilds.end() || stuck->second.item != turn.pBuilder->getCurrentProducedItem()
            || getGameCycleCount() - stuck->second.since < stuckBuildTimeout()) return;
        if (!stuck->second.reported) {
            stuck->second.reported = true;
            SDL_Log("AI_STUCK_BUILD: house=%d event=held builder=%u item=%d wait_s=%u reason=%s switch=%d cycle=%u",
                houseID, yardID, int(stuck->second.item),
                (getGameCycleCount() - stuck->second.since) * GAMESPEED_DEFAULT / 1000, waitReason,
                int(botConfig().force.aiCancelStuckBuild), getGameCycleCount());
        }
        if (botConfig().force.aiCancelStuckBuild) cancelStuckBuild(pass, yardTurn, waitReason);
    };
    if (turn.pBuilder->isWaitingToPlace()) {
        Uint32 itemToBePlaced = turn.pBuilder->getCurrentProducedItem();
        // A finished building held for want of a safe site for kHeldThreatGrace takes the least
        // threatened legal site instead: enemy turrets in range of the whole base do not leave.
        // Reactors keep their own safety rule (cancelled and refunded below), roads and slabs
        // their own ground rules.
        const auto held = heldWithoutSiteSince.find(yardID);
        // AiCancelStuckBuild: a building about to be cancelled gets this fallback first, whatever held it.
        const auto stuckClock = stuckBuilds.find(yardID);
        const bool stuckDue = botConfig().force.aiCancelStuckBuild && stuckClock != stuckBuilds.end()
            && getGameCycleCount() - stuckClock->second.since >= stuckBuildTimeout();
        const bool threatTolerant = ((held != heldWithoutSiteSince.end()
            && getGameCycleCount() - held->second >= kHeldThreatGrace) || stuckDue)
            && itemToBePlaced != Structure_NuclearPlant && itemToBePlaced != Structure_Road
            && !RefineryPlacement::refinery(itemToBePlaced)
            && itemToBePlaced != Structure_Slab1 && itemToBePlaced != Structure_Slab4;
        auto searchSite = [&](Uint32 item) {
            if (!threatTolerant) return findPlaceLocation(item, cityPlacementPurpose(pass, item));
            placementToleratesThreat = true;
            const Coord site = findPlaceLocation(item, cityPlacementPurpose(pass, item));
            placementToleratesThreat = false;
            return site;
        };
        auto noteHeld = [&]() { heldWithoutSiteSince.emplace(yardID, getGameCycleCount()); };
        logDebug("PRODUCTION: CY waiting to place itemID: %d, credits: %d, queued locations: %zu", itemToBePlaced, pass.money, yardTurn.placeLocations->size());
        Coord location;
        bool placementIssueHandled = false;
        auto tracePlacementIssue = [&](const char* event, const char* reason, const Coord& site) {
            if (!AITelemetry::log().enabled()) return;
            AITelemetry::Record tiles;
            const Coord size = getStructureSize(itemToBePlaced);
            if (site.isValid()) for (int dx = 0; dx < size.x; ++dx) for (int dy = 0; dy < size.y; ++dy) {
                const int x = site.x + dx, y = site.y + dy;
                const Tile* tile = getMap().tileExists(x,y) ? getMap().getTile(x, y) : nullptr;
                AITelemetry::Record state;
                state.set("x", x).set("y", y).set("exists", tile != nullptr);
                if (tile) {
                    state.set("terrain", tile->getType()).set("blocked", (tile->isMountain() || planningHasGroundObject(tile)))
                        .set("zone", static_cast<int>(tile->getCityZoneType())).set("road", tile->isRoad())
                        .set("in_build_range", getMap().isWithinBuildRange(x, y, getHouse()));
                    if (const auto* object = planningGroundObject(tile))
                        state.set("occupant", object->getObjectID()).set("occupant_item", object->getItemID())
                            .set("occupant_structure", object->isAStructure());
                }
                tiles.set(std::to_string(dx) + "," + std::to_string(dy), state);
            }
            traceDecision(event, AITelemetry::Record().set("builder", yardTurn.pConstYard->getObjectID())
                .set("item", itemToBePlaced).set("reason", reason).set("x", site.x).set("y", site.y)
                .set("reserved_overlap", site.isValid() && overlapsReservedStructure(site.x, site.y, size.x, size.y))
                .set("recent_loss_nearby", site.isValid() && nearRecentStructureLoss(site.x, site.y, size.x, size.y))
                .set("enemy_fire_risk", dangerAt(site,size)).set("recent_loss_risk", dangerAt(site,size,true))
                .set("reactor_clearance", site.isValid() && reactorClearance(itemToBePlaced,site))
                .set("own_units_clear", site.isValid() && placeableAmongOwnUnits(site.x, site.y, size.x, size.y, itemToBePlaced))
                .set("road_connections_kept", site.isValid()
                    && cityRoadImpact(getMap(), site.x, site.y, size.x, size.y, itemToBePlaced, planningOccupancy()).preservesConnections)
                .set("ground_access_kept", site.isValid() && preservesGroundAccess(itemToBePlaced, site))
                .set("placement_quality",placementScoreDetails[placementCacheKey(itemToBePlaced, cityPlacementPurpose(pass, itemToBePlaced))]).set("planned_locations_remaining", yardTurn.placeLocations->size()).set("tiles", tiles));
        };


        // House::placeStructure paves whatever tile it is given and
        // clears its road flag, so the only guard a slab has is this
        // one. Rock only, nothing standing on it, no road erased.
        const bool placingSlab = itemToBePlaced == Structure_Slab1
            || itemToBePlaced == Structure_Slab4;

        // Finished material in hand is the first honest moment to
        // displace a lot for an enemy-facing battery, so the
        // clearance is committed here and the freed ground is used
        // by the very next statements. If it declines - free ground
        // opened, the emplacement is no longer queued or funded, a
        // guard has changed, or this pass has already displaced its
        // one lot - the lot stays standing and the ordinary
        // validity checks below simply re-plan or defer.
        bool deferClearance = false;
        commitBatteryClearance(turn.pBuilder, itemToBePlaced, (*yardTurn.placeLocations), pass.money,
            pass.economyReserve, pass.clearanceCommitmentShortfall, &deferClearance);
        // A refused clearance is still occupied by its lot. Never
        // feed that finished slab through ordinary foundation
        // replanning, which would cancel it as blocked and leave
        // the turret behind it without concrete. Temporary cash or
        // pass-budget pressure retains the material; a lost site,
        // prerequisite or scope releases the project and its cash.
        const auto pendingBattery = reservedStructures.find(planningBuilder);
        if (pendingBattery != reservedStructures.end()
            && pendingBattery->second.item == Structure_RocketTurret
            && getMap().tileExists(pendingBattery->second.location.x,
                                   pendingBattery->second.location.y)
            && planningHasCityZone(getMap().getTile(pendingBattery->second.location))) {
            if (!deferClearance) {
                if (placingSlab) doCancelItem(turn.pBuilder,itemToBePlaced);
                doCancelItem(turn.pBuilder,Structure_RocketTurret);
                reservedStructures.erase(planningBuilder);
                yardTurn.placeLocations->clear();
                clearPlacementCache();
            } else {
                // The material waits for its lot's clearance (pass budget or cash).
                waitReason = "battery_clearance_deferred";
                settleStuckWait();
            }
            return true;
        }

        auto plannedSlabLegal = [&](Uint32 slab, const Coord& site) {
            const Coord span = getStructureSize(slab);
            if (!site.isValid()) return false;
            for (int dx = 0; dx < span.x; ++dx) for (int dy = 0; dy < span.y; ++dy) {
                const int x = site.x + dx, y = site.y + dy;
                if (!getMap().tileExists(x, y)) return false;
                const Tile* tile = getMap().getTile(x, y);
                if (tile->isRoad() || !getMap().isBuildableRock(x, y) || tile->isMountain()
                    || planningHasCityZone(tile)) return false;
            }
            // Nothing standing on it but our own traffic (the footprint rule).
            return placeableAmongOwnUnits(site.x, site.y, span.x, span.y, slab);
        };

        // Check if we have a pre-stored location (from concrete pre-placement)
        if (!yardTurn.placeLocations->empty()) {
            location = yardTurn.placeLocations->front();
            Coord itemsize = getStructureSize(itemToBePlaced);
            // IndustrySeparation: the site was clear of our homes when it was chosen, but a home placed
            // since then (another yard's order) must move this zone rather than have it stand within
            // the pollution stamp's reach.
            const bool industryCrowded = itemToBePlaced == Structure_ZoneIndustrial
                && botConfig().force.industrySeparation
                && RedevelopmentPolicy::industryTooCloseToHomes(industryHomeDistance(location));

            // Verify the location is still valid
            if (!industryCrowded && (!placingSlab || plannedSlabLegal(itemToBePlaced, location))
                && !rocketTurretRangeBans(location, itemsize, itemToBePlaced)
                && (!RefineryPlacement::refinery(itemToBePlaced) || refineryInteriorSiteAllowed(itemToBePlaced)
                    || RefineryPlacement::roadFreeSandSides(getMap(), location.x, location.y, itemsize.x, itemsize.y, planningOccupancy()))
                && placeableAmongOwnUnits(location.x, location.y, itemsize.x, itemsize.y, itemToBePlaced)
                && (itemToBePlaced != Structure_Road || !getMap().getTile(location.x,location.y)->isRoadConnection())
                && cityRoadImpact(getMap(), location.x, location.y, itemsize.x, itemsize.y, itemToBePlaced, planningOccupancy()).preservesConnections
                && !overlapsReservedStructure(location.x, location.y, itemsize.x, itemsize.y)
                && preservesGroundAccess(itemToBePlaced,location)
                && (itemToBePlaced == Structure_RocketTurret || itemToBePlaced == Structure_GunTurret
                    || itemToBePlaced == Structure_Wall || itemToBePlaced == Structure_Road
                    || itemToBePlaced == Structure_Slab1 || itemToBePlaced == Structure_Slab4
                    || (!nearRecentStructureLoss(location.x, location.y, itemsize.x, itemsize.y)
                        && (threatTolerant || siteDangerAt(location,itemsize,itemToBePlaced) == 0)
                        && TacticalSafetyPolicy::reactorPlacementAllowed(itemToBePlaced,reactorClearance(itemToBePlaced,location))))) {
                yardTurn.placeLocations->pop_front();
                logDebug("PRODUCTION: Using pre-stored location (%d,%d) for itemID: %d", location.x, location.y, itemToBePlaced);
            } else if (itemToBePlaced == Structure_Road) {
                const Coord oldSite = location;
                location = Coord::Invalid();
                // Rate-limit unsuccessful searches by yard; a finished
                // road remains ready and can be used when a gap opens.
                if (!pass.roadMaintenanceAttempted) {
                    pass.roadMaintenanceAttempted = true;
                    location = findFinishedRoadSite(turn.pBuilder);
                }
                if (location.isValid()) {
                    yardTurn.placeLocations->pop_front();
                    tracePlacementIssue("placement_replan","road_redirected_to_gap",location);
                } else {
                    waitReason = "road_waiting_for_useful_gap";
                    if (pass.emitStatsLog) tracePlacementIssue("placement_deferred","road_waiting_for_useful_gap",oldSite);
                }
                placementIssueHandled = true;
            } else if (placingSlab) {
                // A foundation slab is never dropped on its own: that
                // is exactly how a building ends up on bare ground.
                // Re-plan the reserved building's foundation against
                // the map as it is now and use the first order of this
                // kind. Concrete the ground no longer needs is
                // refunded while the reserved building keeps its
                // queue position and can use incomplete foundations.
                const Coord oldSite = location;
                location = Coord::Invalid();
                const auto reserved = reservedStructures.find(planningBuilder);
                QuantBotFoundationPolicy::Plan replan;
                replan.complete = true;
                if (reserved != reservedStructures.end())
                    replan = foundationPlan(turn.pBuilder, reserved->second.item, reserved->second.location);
                for (const auto& order : replan.orders)
                    if (order.item == itemToBePlaced
                        && plannedSlabLegal(order.item, Coord(order.x, order.y))) {
                        location = Coord(order.x, order.y);
                        break;
                    }
                if (location.isValid()) {
                    yardTurn.placeLocations->pop_front();
                    tracePlacementIssue("placement_replan", "foundation_replanned", location);
                } else if (replan.complete && replan.orders.empty()) {
                    tracePlacementIssue("placement_cancel", "foundation_already_prepared", oldSite);
                    doCancelItem(yardTurn.pConstYard, itemToBePlaced);
                    yardTurn.placeLocations->pop_front();
                } else {
                    // The ground can no longer take this slab. Refund
                    // the concrete only: the building behind it is
                    // finished or paid for and keeps both its queue
                    // place and its planned site. Placing it on a
                    // partly bare footprint incurs normal foundation
                    // damage instead of wasting its construction time.
                    tracePlacementIssue("placement_cancel", "foundation_unavailable", oldSite);
                    doCancelItem(yardTurn.pConstYard, itemToBePlaced);
                    yardTurn.placeLocations->pop_front();
                    clearPlacementCache();
                }
                placementIssueHandled = true;
            } else if (itemToBePlaced == Structure_Palace
                       && ((cityLessons.palace.active && !cityLessons.palace.placed && cityLessons.palace.site == location)
                           || (cityLessons.front.active && !cityLessons.front.placed && cityLessons.front.site == location))) {
                // LowValuePalaces / FrontPalaces (default off): the planned site is the behaviour. Wait for it
                // to clear (traffic on its road tiles) until the plan expires (CityLessonsPolicy::kPlanExpiryMs);
                // then the watch ends and this Palace is placed by the ordinary search.
                noteHeld();
                if (auto* watch = lessonWatchAt(location)) {
                    namespace L = CityLessonsPolicy;
                    const Coord sz = getStructureSize(itemToBePlaced);
                    ++watch->heldPasses;
                    watch->blockedChecks |=
                        (placeableAmongOwnUnits(location.x, location.y, sz.x, sz.y, itemToBePlaced) ? 0 : L::kBlockOwnUnits)
                        | (cityRoadImpact(getMap(), location.x, location.y, sz.x, sz.y, itemToBePlaced, planningOccupancy()).preservesConnections
                            ? 0 : L::kBlockRoadConnections)
                        | (overlapsReservedStructure(location.x, location.y, sz.x, sz.y) ? L::kBlockReserved : 0)
                        | (preservesGroundAccess(itemToBePlaced, location) ? 0 : L::kBlockGroundAccess)
                        | (nearRecentStructureLoss(location.x, location.y, sz.x, sz.y) ? L::kBlockRecentLoss : 0)
                        | (threatTolerant || dangerAt(location, sz) == 0 ? 0 : L::kBlockDanger)
                        | (TacticalSafetyPolicy::reactorPlacementAllowed(itemToBePlaced, reactorClearance(itemToBePlaced, location))
                            ? 0 : L::kBlockReactor)
                        | (planningOkayToPlaceStructure(location.x, location.y, sz.x, sz.y, false, getHouse(), true, itemToBePlaced)
                            ? 0 : L::kBlockEngine);
                    for (int ty = location.y; ty < location.y + sz.y; ++ty)
                        for (int tx = location.x; tx < location.x + sz.x; ++tx) {
                            if (!getMap().tileExists(tx, ty)) continue;
                            const Tile* tile = getMap().getTile(tx, ty);
                            if (tile->isMountain() || planningHasStructure(tile)) watch->blockedChecks |= L::kBlockStructure;
                            else if (tileBlocksOwnPlacement(tile)) watch->blockedChecks |= L::kBlockUnit;
                        }
                }
                waitReason = "lesson_palace_site_blocked";
                if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "lesson_palace_site_blocked", location);
                location = Coord::Invalid();
                placementIssueHandled = true;
            } else if (redevelopmentSiteHeld(itemToBePlaced, location)) {
                // A redevelopment order's site is its whole point: wait for it to clear (an
                // evacuated garrison, a passing unit) rather than build somewhere it does nothing.
                // The order is dropped after RedevelopmentPolicy::kOrderTimeoutMs, and then this
                // finished building is placed by the ordinary search.
                noteHeld();
                waitReason = "redevelopment_site_blocked";
                if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "redevelopment_site_blocked", location);
                location = Coord::Invalid();
                placementIssueHandled = true;
            } else if (itemToBePlaced == Structure_RocketTurret && drillOrderWaiting(location)) {
                // TurretDrill: a drill turret stays in the mass. It takes the drill's waiting site, or
                // waits for the next scan; the city turret search below put 22-37 drill turrets a game
                // 15 tiles or more from the mass. Once the drill finds no site, or the order is missed
                // (TurretFrontPolicy::kPlaceTimeoutCycles), it is placed by that search.
                const Coord blocked = location;
                location = takeDrillSite(blocked);
                if (location.isValid()) {
                    yardTurn.placeLocations->pop_front();
                    tracePlacementIssue("placement_replan", "drill_site_moved", blocked);
                } else {
                    noteHeld();
                    waitReason = "drill_site_blocked";
                    if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "drill_site_blocked", blocked);
                }
                placementIssueHandled = true;
            } else {
                // Try another legal site if this one was blocked. The
                // final foundation check below still applies to that site.
                const Coord oldSite = location;
                yardTurn.placeLocations->pop_front();
                invalidatePlacementCache(itemToBePlaced);
                location = (itemToBePlaced == Structure_RocketTurret || itemToBePlaced == Structure_GunTurret)
                    ? findEffectiveTurretPlaceLocation(itemToBePlaced) : searchSite(itemToBePlaced);
                if (location.isInvalid() && industryCrowded) {
                    // No other site keeps clear of our homes. Refund the zone rather than hold the
                    // yard for ground that may never open: ordering one needs a clear site as well.
                    tracePlacementIssue("placement_cancel", "industry_site_near_homes", oldSite);
                    doCancelItem(yardTurn.pConstYard, itemToBePlaced);
                    yardTurn.placeLocations->clear();
                    reservedStructures.erase(planningBuilder);
                    --pass.itemCount[itemToBePlaced];
                    clearPlacementCache();
                } else if (location.isInvalid()) {
                    yardTurn.placeLocations->push_front(oldSite);
                    noteHeld();
                    waitReason = "planned_site_blocked";
                    if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "planned_site_blocked", oldSite);
                } else {
                    tracePlacementIssue("placement_replan",
                        industryCrowded ? "industry_site_near_homes" : "planned_site_blocked", oldSite);
                }
                placementIssueHandled = true; // Suppress the no-dynamic-site branch below.
            }
        } else {
            // No pre-stored location, find one dynamically
            if (itemToBePlaced == Structure_Road) {
                location = Coord::Invalid();
                if (!pass.roadMaintenanceAttempted) {
                    pass.roadMaintenanceAttempted = true;
                    location = findFinishedRoadSite(turn.pBuilder);
                }
            } else if (placingSlab) {
                // For concrete slabs, use specialized slab placement method.
                // It is still held to the same ground rule as a planned one.
                location = findSlabPlaceLocation(itemToBePlaced);
                if (!plannedSlabLegal(itemToBePlaced, location)) location = Coord::Invalid();
            } else if (itemToBePlaced == Structure_RocketTurret || itemToBePlaced == Structure_GunTurret) {
                // For turrets, try city placement first (near crime hotspots),
                // falling back to normal perimeter placement
                location = findEffectiveTurretPlaceLocation(itemToBePlaced);
            } else {
                // For other structures, use normal method that favors adjacency
                location = searchSite(itemToBePlaced);
            }
        }

        // Only windtraps may use an exposed emergency power site.
        // A reactor under known fire risks another blackout and
        // collateral damage; normal placement must find it safety.
        if (location.isInvalid() && itemToBePlaced == Structure_WindTrap) {
            const Coord size = getStructureSize(itemToBePlaced);
            int bestRisk = std::numeric_limits<int>::max();
            int bestDistance = std::numeric_limits<int>::max();
            for (int x=0; x<=getMap().getSizeX()-size.x; ++x) {
                for (int y=0; y<=getMap().getSizeY()-size.y; ++y) {
                    const Coord site(x,y);
                    if (!planningOkayToPlaceStructure(x,y,size.x,size.y,false,getHouse(),false,itemToBePlaced)
                        || overlapsReservedStructure(x,y,size.x,size.y)
                        || !preservesGroundAccess(itemToBePlaced,site)
                        || !TacticalSafetyPolicy::reactorPlacementAllowed(itemToBePlaced,reactorClearance(itemToBePlaced,site))
                        || !cityRoadImpact(getMap(),x,y,size.x,size.y,itemToBePlaced, planningOccupancy()).preservesConnections
                        || (currentGame->isCitySimEnabled()
                            && wouldLandlockNeighbouringZone(getMap(),houseID,x,y,size.x,size.y, nullptr, planningOccupancy()))) continue;
                    const int risk = dangerAt(site,size)
                        + (nearRecentStructureLoss(x,y,size.x,size.y) ? 1000 : 0);
                    const Coord yard = yardTurn.pConstYard->getLocation();
                    const int distance = std::abs(x-yard.x)+std::abs(y-yard.y);
                    if (risk < bestRisk || (risk == bestRisk && distance < bestDistance)) {
                        bestRisk = risk; bestDistance = distance; location = site;
                    }
                }
            }
            if (location.isValid()) {
                yardTurn.placeLocations->clear();
                traceDecision("placement_power_recovery", AITelemetry::Record()
                    .set("builder",planningBuilder).set("item",itemToBePlaced)
                    .set("x",location.x).set("y",location.y).set("risk",bestRisk));
            }
        }
        if (location.isInvalid() && itemToBePlaced==Structure_NuclearPlant) {
            const Coord size=getStructureSize(itemToBePlaced);
            bool potentialSite=false;
            for (int y=0;y<=getMap().getSizeY()-size.y && !potentialSite;++y)
                for (int x=0;x<=getMap().getSizeX()-size.x && !potentialSite;++x) {
                    if (!planningOkayToPlaceStructure(x,y,size.x,size.y,false,getHouse(),true,itemToBePlaced)
                        || overlapsReservedStructure(x,y,size.x,size.y)
                        || dangerAt(Coord(x,y),size)>0) continue;
                    bool structure=false;
                    for(int dy=0;dy<size.y;++dy) for(int dx=0;dx<size.x;++dx) {
                        structure |= planningHasStructure(getMap().getTile(x+dx,y+dy));
                    }
                    potentialSite=!structure;
                }
            if (!potentialSite) {
                // Refund through the ordinary production API. The
                // next planning pass can buy a smaller windtrap.
                tracePlacementIssue("placement_cancel","no_safe_nuclear_footprint",Coord::Invalid());
                doCancelItem(yardTurn.pConstYard,itemToBePlaced);
                yardTurn.placeLocations->clear();
                reservedStructures.erase(planningBuilder);
                --pass.itemCount[itemToBePlaced];
                clearPlacementCache();
                placementIssueHandled=true;
            }
        }
        if (location.isValid() && !preservesGroundAccess(itemToBePlaced,location)) {
            waitReason = "ground_exit_blocked";
            tracePlacementIssue("placement_deferred", "ground_exit_blocked", location);
            location=Coord::Invalid();
            placementIssueHandled=true;
        }
        // Last gate before the ground is committed. Foundations
        // are still planned and ordered before every building,
        // but once a building is finished, cancelling it because
        // its slabs were lost throws away the whole building and
        // the yard time that made it: forty-eight were refunded
        // this way in one match, three of them inside the first
        // ten minutes. Prefer an equally good prepared footprint
        // nearby, and otherwise place it where it was planned and
        // let the engine apply its own foundation damage.
        if (location.isValid() && !placingSlab
            && getGameInitSettings().getGameOptions().concreteRequired
            && QuantBotBuildPolicy::foundationRequiredForItem(itemToBePlaced)) {
            const Coord span=getStructureSize(itemToBePlaced);
            auto footprintPrepared=[&](const Coord& site) {
                for (int dx=0;dx<span.x;++dx)
                    for (int dy=0;dy<span.y;++dy) {
                        const int x=site.x+dx, y=site.y+dy;
                        if (!getMap().tileExists(x,y)
                            || !getMap().getTile(x,y)->hasPreparedFoundation()) return false;
                    }
                return true;
            };
            if (!footprintPrepared(location)) {
                // Same legality the planned site had to satisfy:
                // real engine placement, no reservation overlap,
                // ground access, roads and neighbouring lots. A
                // substitute is only taken if it is free now: the
                // planned site is the one that waits for our units.
                auto usableSite=[&](const Coord& site) {
                    return footprintPrepared(site)
                        && planningOkayToPlaceStructure(site.x,site.y,span.x,span.y,
                            false,getHouse(),false,itemToBePlaced)
                        && (!RefineryPlacement::refinery(itemToBePlaced) || refineryInteriorSiteAllowed(itemToBePlaced)
                            || RefineryPlacement::roadFreeSandSides(getMap(), site.x, site.y, span.x, span.y, planningOccupancy()))
                        && !overlapsReservedStructure(site.x,site.y,span.x,span.y)
                        && preservesGroundAccess(itemToBePlaced,site)
                        && (itemToBePlaced==Structure_RocketTurret || itemToBePlaced==Structure_GunTurret
                            || (!nearRecentStructureLoss(site.x,site.y,span.x,span.y)
                                && dangerAt(site,span)==0
                                && TacticalSafetyPolicy::reactorPlacementAllowed(itemToBePlaced,
                                    reactorClearance(itemToBePlaced,site))))
                        && cityRoadImpact(getMap(),site.x,site.y,span.x,span.y,itemToBePlaced, planningOccupancy()).preservesConnections
                        && !(currentGame->isCitySimEnabled()
                            && wouldLandlockNeighbouringZone(getMap(),houseID,site.x,site.y,span.x,span.y, nullptr, planningOccupancy()));
                };
                constexpr int preparedSearchRadius=8;
                Coord prepared=Coord::Invalid();
                int bestDistance=std::numeric_limits<int>::max();
                for (int y=location.y-preparedSearchRadius;y<=location.y+preparedSearchRadius;++y)
                    for (int x=location.x-preparedSearchRadius;x<=location.x+preparedSearchRadius;++x) {
                        const Coord site(x,y);
                        const int distance=std::abs(x-location.x)+std::abs(y-location.y);
                        if (distance>=bestDistance || !usableSite(site)) continue;
                        bestDistance=distance; prepared=site;
                    }
                if (prepared.isValid()) {
                    tracePlacementIssue("placement_replan","prepared_footprint_preferred",prepared);
                    location=prepared;
                } else {
                    // Never a cancellation, and never a perpetual
                    // block: the building goes up on the ground
                    // it was planned for.
                    tracePlacementIssue("placement_unprepared","footprint_not_prepared",location);
                }
            }
        }
        if (location.isValid() && RefineryPlacement::refinery(itemToBePlaced)) {
            const Coord size = getStructureSize(itemToBePlaced);
            const unsigned sides = RefineryPlacement::roadFreeSandSides(getMap(), location.x, location.y, size.x, size.y, planningOccupancy());
            if ((!sides && !refineryInteriorSiteAllowed(itemToBePlaced)) || siteDangerAt(location, size, itemToBePlaced) > 0
                || (currentGame->isCitySimEnabled()
                    && !RefineryPlacement::cityFrontage(getMap(), location.x, location.y, size.x, size.y, sides, planningOccupancy()))) {
                invalidatePlacementCache(itemToBePlaced);
                waitReason = "refinery_needs_safe_sand_edge";
                tracePlacementIssue("placement_deferred", waitReason, location);
                location = Coord::Invalid();
                placementIssueHandled = true;
            }
        }
        // Stefan's Rocket Turret range rule (TacticalSafetyPolicy.h): whichever search chose this site, nothing
        // but a Rocket Turret goes up within an enemy Rocket Turret's range, and no Rocket Turret within two.
        // A stored site was already taken off the queue above; the next entry belongs to the next
        // order, even where it names the same tile (a turret behind its own slab).
        if (location.isValid() && rocketTurretRangeBans(location, getStructureSize(itemToBePlaced), itemToBePlaced)) {
            invalidatePlacementCache(itemToBePlaced);
            turretSiteCache.erase(itemToBePlaced);
            cityTurretSearch.invalidate();
            waitReason = "enemy_rocket_turret_range";
            if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "enemy_rocket_turret_range", location);
            location = Coord::Invalid();
            placementIssueHandled = true;
        }
        // The footprint rule: our own units on the site are asked off it, as the
        // pre-placement queue asks them off a planned plot, and the building waits
        // for them instead of moving elsewhere. A unit that was ordered off and
        // cannot leave makes the site illegal (placeableAmongOwnUnits), so the
        // next pass plans another one. The site goes back to the front of the
        // queue even when the next entry names the same tile: that entry is the
        // next order's (a turret behind its own slab), and taking it would leave
        // that order without a site.
        if (location.isValid()) {
            const Coord span = getStructureSize(itemToBePlaced);
            if (ownUnitsOnFootprint(location.x, location.y, span.x, span.y)) {
                doMoveOwnUnitsOffPlot(yardTurn.pConstYard, itemToBePlaced, location.x, location.y);
                yardTurn.placeLocations->push_front(location);
                if (!placingSlab && itemToBePlaced != Structure_Road)
                    reservedStructures[planningBuilder] = {itemToBePlaced, location};
                waitReason = "own_units_leaving_site";
                if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "own_units_leaving_site", location);
                location = Coord::Invalid();
                placementIssueHandled = true;
            }
        }
        if (location.isValid()) {
            traceDecision("placement_request", AITelemetry::Record().set("builder", yardTurn.pConstYard->getObjectID())
                .set("item", itemToBePlaced).set("x", location.x).set("y", location.y)
                .set("threat_tolerated", threatTolerant).set("site_threat", dangerAt(location, getStructureSize(itemToBePlaced)))
                .set("held_cycles", held != heldWithoutSiteSince.end() ? getGameCycleCount() - held->second : 0));
            const bool placed = doPlaceStructure(yardTurn.pConstYard, location.x, location.y);
            // A refused placement keeps its site ahead of the remaining
            // queue; do not accidentally consume the next plan.
            if (!placed) yardTurn.placeLocations->push_front(location);
            traceDecision("placement_result", AITelemetry::Record().set("builder", planningBuilder)
                .set("item", itemToBePlaced).set("x", location.x).set("y", location.y).set("success", placed));
            if (!placed) waitReason = "placement_refused";
            if (const auto clock = stuckBuilds.find(yardID); placed && clock != stuckBuilds.end()) {
                // A building reported stuck (AI_STUCK_BUILD held) found its site after all.
                if (clock->second.reported)
                    SDL_Log("AI_STUCK_BUILD: house=%d event=placed builder=%u item=%d wait_s=%u tolerated=%d cycle=%u",
                        houseID, yardID, int(itemToBePlaced),
                        (getGameCycleCount() - clock->second.since) * GAMESPEED_DEFAULT / 1000, int(threatTolerant),
                        getGameCycleCount());
                stuckBuilds.erase(clock);
            }
            if (placed) {
                int orderSeconds = -1;
                if (const auto order = orderedBuildings.find(yardID);
                    order != orderedBuildings.end() && order->second.item == itemToBePlaced) {
                    orderSeconds = int((getGameCycleCount() - order->second.cycle) * GAMESPEED_DEFAULT / 1000);
                    orderedBuildings.erase(order);
                }
                notePlaced(pass, yardID, itemToBePlaced, location, threatTolerant, orderSeconds, false);
            }
            if (itemToBePlaced != Structure_Slab1 && itemToBePlaced != Structure_Slab4) {
                if (placed) { reservedStructures.erase(planningBuilder); heldWithoutSiteSince.erase(yardID); }
                else reservedStructures[planningBuilder] = {itemToBePlaced, location};
            }
            clearPlacementCache();
            logDebug("PRODUCTION: Placed structure itemID: %d at (%d,%d)", itemToBePlaced, location.x, location.y);
        }
        else if (!placementIssueHandled) {
            noteHeld();
            if (pass.emitStatsLog) logDebug("PRODUCTION: Holding finished item %d until a legal site is available; search=%s",
                itemToBePlaced, placementScoreDetails[placementCacheKey(itemToBePlaced, cityPlacementPurpose(pass, itemToBePlaced))].json().c_str());
            waitReason = "no_dynamic_site";
            if (pass.emitStatsLog) tracePlacementIssue("placement_deferred", "no_dynamic_site", location);
        }
    }
    settleStuckWait();
    return false;
}

Uint32 QuantBot::stuckBuildTimeout() const {
    return MILLI2CYCLES(Uint32(botConfig().force.aiCancelStuckBuildSeconds) * 1000);
}

void QuantBot::trackStuckBuild(const BuilderBase* yard) {
    const Uint32 now = getGameCycleCount();
    // A yard that is gone (destroyed, sold or captured) leaves no wait behind.
    for (auto it = stuckBuilds.begin(); it != stuckBuilds.end();) {
        const auto* builder = dynamic_cast<const BuilderBase*>(getObject(it->first));
        if (builder && builder->getOwner() == getHouse()) ++it;
        else it = stuckBuilds.erase(it);
    }
    const Uint32 yardID = yard->getObjectID(), item = yard->getCurrentProducedItem();
    const bool waiting = yard->isWaitingToPlace();
    auto found = stuckBuilds.find(yardID);
    if (found != stuckBuilds.end() && (!waiting || found->second.item != item)) {
        // Another rule cancelled it, or the player did: a reported wait ends here.
        if (found->second.reported)
            SDL_Log("AI_STUCK_BUILD: house=%d event=ended builder=%u item=%d wait_s=%u cycle=%u",
                getHouse()->getHouseID(), yardID, int(found->second.item),
                (now - found->second.since) * GAMESPEED_DEFAULT / 1000, now);
        stuckBuilds.erase(found);
        found = stuckBuilds.end();
    }
    if (waiting && found == stuckBuilds.end()) stuckBuilds.emplace(yardID, StuckBuild{item, now, false});
}

void QuantBot::cancelStuckBuild(BuildPass& pass, YardTurn& yardTurn, const char* reason) {
    const ConstructionYard* yard = yardTurn.pConstYard;
    const Uint32 yardID = yard->getObjectID(), item = yard->getCurrentProducedItem(), now = getGameCycleCount();
    const auto stuck = stuckBuilds.find(yardID);
    const Uint32 waited = stuck == stuckBuilds.end() ? 0 : (now - stuck->second.since) * GAMESPEED_DEFAULT / 1000;
    const int progress = yard->getProductionProgress().lround(), creditsBefore = getHouse()->getCredits();
    // The player's own cancel (CMD_BUILDER_CANCEL_ITEM): BuilderBase::doCancelItem removes the newest
    // queued order of the item and refunds the finished one's progress when that is the one it removes.
    // A later order of the same building goes first, so the finished one is cancelled on a later pass.
    doCancelItem(yard, item);
    const bool freed = !yard->isWaitingToPlace() || yard->getCurrentProducedItem() != item;
    SDL_Log("AI_STUCK_BUILD: house=%d event=cancelled builder=%u item=%d wait_s=%u refund=%d credits_before=%d "
        "credits_after=%d freed=%d next_item=%d reason=%s cycle=%u", getHouse()->getHouseID(), yardID, int(item),
        waited, freed ? progress : 0, creditsBefore, getHouse()->getCredits(), int(freed),
        int(yard->getCurrentProducedItem()), reason, now);
    traceDecision("placement_cancel", AITelemetry::Record().set("builder", yardID).set("item", item)
        .set("reason", "stuck_timeout").set("wait_reason", reason).set("wait_s", waited).set("freed", freed));
    if (pass.itemCount[item] > 0) --pass.itemCount[item];
    if (!freed) return;
    yardTurn.placeLocations->clear();
    reservedStructures.erase(yardID);
    heldWithoutSiteSince.erase(yardID);
    stuckBuilds.erase(yardID);
    clearPlacementCache();
}

void QuantBot::notePlaced(BuildPass& pass, Uint32 yardID, Uint32 item, Coord location, bool threatTolerant,
                          int orderSeconds, bool plan) {
    const int houseID = getHouse()->getHouseID();
    if (pass.economyFirstActive) {
        if (DuneCity::isCityZoneStructure(item)) ++cityLessons.economyFirstZonesPlaced;
        if (item == Structure_RocketTurret && cityLessons.economyFirstTurretBuilders.erase(yardID)>0)
            SDL_Log("ECONOMY_FIRST: house=%d event=turret_placed x=%d y=%d cycle=%u", houseID,
                location.x, location.y, getGameCycleCount());
    }
    if (item == Structure_ZoneIndustrial) noteIndustryPlaced(location);
    if (item == Structure_ZoneResidential || item == Structure_ZoneCommercial) noteHomePlaced(location);
    // AiRockExpansion: a zone or Rocket Turret growing a colony it founded (ROCK_EXPANSION placed), whether
    // the yard placed it or the engine built it on our plan (AiPlanBuilding).
    if (rockExpansionEnabled() && (DuneCity::isCityZoneStructure(item) || item == Structure_RocketTurret))
        noteColonyPlacement(item, location);
    if (item == Structure_Slab1 || item == Structure_Slab4 || item == Structure_Road) return;
    // How close the base grows to the enemy's (protocol 141): clear tiles between the new
    // footprint and the nearest enemy building (0 = touching, -1 = none standing). order_s: seconds
    // from the order (-1: not known); plan=1: the engine placed it on our plan (AiPlanBuilding).
    // vanilla-match.py collects these lines into placements.csv.
    const Coord span = getStructureSize(item);
    int enemyGap = -1, enemyItem = -1;
    if (honestEnemyKnowledgeActive()) {
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
            if (!contact.structure || !QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())) continue;
            const int gap = CityPlacementPolicy::footprintDistance(location.x, location.y, span.x, span.y,
                contact.location.x, contact.location.y, contact.size.x, contact.size.y) - 1;
            if (enemyGap < 0 || gap < enemyGap) { enemyGap = gap; enemyItem = contact.item; }
        }
    } else for (const auto* structure : getStructureList()) {
        if (!structure->getOwner() || structure->getHealth() <= 0
            || structure->getOwner()->getTeamID() == getHouse()->getTeamID()) continue;
        const Coord at = structure->getLocation(), size = structure->getStructureSize();
        const int gap = CityPlacementPolicy::footprintDistance(location.x, location.y, span.x, span.y,
            at.x, at.y, size.x, size.y) - 1;
        if (enemyGap < 0 || gap < enemyGap) { enemyGap = gap; enemyItem = structure->getItemID(); }
    }
    SDL_Log("AI_PLACED: house=%d item=%d x=%d y=%d enemy_gap=%d enemy_item=%d threat=%d tolerated=%d "
        "old_spacing=%d order_s=%d plan=%d cycle=%u", houseID, int(item), location.x, location.y, enemyGap,
        enemyItem, dangerAt(location, span), int(threatTolerant),
        int(usesOldEnemySpacing()), orderSeconds, int(plan), getGameCycleCount());
    // EnemyProximitySoftPenalty: a building placed in reach of enemy turrets that cannot fire on it
    // (in_turret_reach=1: only those turrets threatened the site) or within the penalty band.
    if (botConfig().force.enemyProximitySoftPenalty && TacticalSafetyPolicy::enemyProximityScored(item)) {
        const int threat = dangerAt(location, span), siteThreat = siteDangerAt(location, span, item);
        const int distance = enemyGap < 0 ? -1 : enemyGap + 1;
        if (threat > siteThreat || (distance > 0 && distance <= TacticalSafetyPolicy::kEnemyProximityTiles))
            SDL_Log("ENEMY_PROXIMITY: house=%d event=placed item=%d x=%d y=%d enemy_gap=%d penalty=%d threat=%d "
                "site_threat=%d in_turret_reach=%d cycle=%u", houseID, int(item), location.x, location.y,
                enemyGap, distance > 0 ? TacticalSafetyPolicy::enemyProximityPenalty(distance) : 0, threat,
                siteThreat, int(threat > siteThreat && siteThreat == 0), getGameCycleCount());
    }
}

bool QuantBot::planBuildingActive() const {
    // Custom and multiplayer games only, never a campaign; and only where the match lets
    // everyone plan (the command's own rule).
    return botConfig().force.aiPlanBuilding && currentGame && gameMode == GameMode::Custom
        && !campaignPolicyApplies() && !currentGame->getGameInitSettings().isDuneCityCampaign()
        && currentGame->getGameInitSettings().getGameOptions().planBuildingSites;
}

void QuantBot::refreshHousePlans() const {
    if (housePlansCycle == getGameCycleCount()) return;
    // ConstructionYard::reservedFootprints' walk (structure-list order), keeping each plan's building.
    housePlansCache.clear();
    housePlannedCache.clear();
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getItemID() != Structure_ConstructionYard) continue;
        for (const auto& entry : static_cast<const ConstructionYard*>(structure)->getProductionQueue()) {
            if (entry.reservationID == 0) continue;
            const Coord size = getStructureSize(entry.itemID);
            housePlansCache.push_back({entry.plotX, entry.plotY, size.x, size.y});
            if (!entry.reservationFailed)
                housePlannedCache.emplace_back(kPlannedPlot, PlannedStructure{entry.itemID, Coord(entry.plotX, entry.plotY)});
        }
    }
    housePlansCycle = getGameCycleCount();
}

const std::vector<PlacementReservation::Footprint>& QuantBot::housePlans() const {
    refreshHousePlans();
    return housePlansCache;
}

QuantBot::PlannedStructures QuantBot::plannedStructures() const {
    static const std::vector<PlannedEntry> none;
    if (!planBuildingActive()) return {reservedStructures, none};
    refreshHousePlans();
    return {reservedStructures, housePlannedCache};
}

bool QuantBot::overlapsHousePlan(int x, int y, int width, int height) const {
    if (!planBuildingActive()) return false;
    for (const auto& plot : housePlans())
        if (PlacementReservation::overlaps({x, y, width, height}, plot)) return true;
    return false;
}

int QuantBot::yardOrderSlots(const BuilderBase* yard) const {
    if (!planBuildingActive() || yard->getItemID() != Structure_ConstructionYard
        || yard->isWaitingToPlace() || yard->isAwaitingReservedPlacement()) return 1;
    const auto& queue = yard->getProductionQueue();
    if (queue.empty()) return 1;
    for (const auto& entry : queue)
        if (entry.reservationID == 0 || entry.reservationFailed || !plans.count({entry.plotX, entry.plotY})) return 1;
    return botConfig().force.aiPlanBuildingAhead;
}

bool QuantBot::planBuilding(BuildPass& pass, BuilderTurn& turn, Uint32 item, Coord site, const char* rule) {
    const auto* yard = dynamic_cast<const ConstructionYard*>(turn.pBuilder);
    // The same order boundary an ordinary order passes (QuantBot::doProduceItem).
    if (!yard || site.isInvalid() || !campaignAvailableToBuild(yard, item)) return false;
    // The engine places a finished plan on its plot by itself, past placeYardStructure's guard: Stefan's
    // Rocket Turret range rule (TacticalSafetyPolicy.h) is kept here and in managePlans.
    if (rocketTurretRangeBans(site, getStructureSize(item), item)) return false;
    if (RefineryPlacement::refinery(item)) {
        const Coord size = getStructureSize(item);
        const unsigned sides = RefineryPlacement::roadFreeSandSides(getMap(), site.x, site.y, size.x, size.y, planningOccupancy());
        if ((!sides && !refineryInteriorSiteAllowed(item)) || siteDangerAt(site, size, item) > 0
            || (currentGame->isCitySimEnabled()
                && !RefineryPlacement::cityFrontage(getMap(), site.x, site.y, size.x, size.y, sides, planningOccupancy()))) return false;
    }
    const int queued = yard->getProductionQueueSize();
    if (!doReservePlacement(yard, item, site.x, site.y)) {
        // The engine's own answer for the plot; the order is placed as before.
        static constexpr const char* kVerdicts[] = {"valid", "blocked", "overlap", "out_of_range"};
        SDL_Log("AI_PLAN: house=%d event=refused builder=%u item=%d x=%d y=%d verdict=%s rule=%s cycle=%u",
            getHouse()->getHouseID(), yard->getObjectID(), int(item), site.x, site.y,
            kVerdicts[int(yard->checkReservationPlot(item, site.x, site.y))], rule ? rule : "", getGameCycleCount());
        return false;
    }
    plans[{site.x, site.y}] = PlanRecord{item, yard->getObjectID(), getGameCycleCount(), 0};
    housePlansCycle = std::numeric_limits<Uint32>::max();
    clearPlacementCache();
    SDL_Log("AI_PLAN: house=%d event=planned builder=%u item=%d x=%d y=%d queue=%d money=%d rule=%s cycle=%u",
        getHouse()->getHouseID(), yard->getObjectID(), int(item), site.x, site.y, queued, pass.money,
        rule ? rule : "", getGameCycleCount());
    traceDecision("plan_reserved", AITelemetry::Record().set("builder", yard->getObjectID()).set("item", item)
        .set("x", site.x).set("y", site.y).set("queue_before", queued));
    return true;
}

void QuantBot::managePlans(BuildPass& pass) {
    // Order times of yards we no longer own.
    for (auto it = orderedBuildings.begin(); it != orderedBuildings.end();) {
        const auto* yard = dynamic_cast<const BuilderBase*>(getObject(it->first));
        if (yard && yard->getOwner() == getHouse()) ++it;
        else it = orderedBuildings.erase(it);
    }
    const bool active = planBuildingActive();
    if (!active && plans.empty()) return;
    const Uint32 now = getGameCycleCount();
    const int houseID = getHouse()->getHouseID();
    const auto seconds = [now](Uint32 since) { return int((now - since) * GAMESPEED_DEFAULT / 1000); };
    // Every plan the house's yards hold, by plot (plans never overlap, so plots are unique).
    struct Live { const ConstructionYard* yard; const ProductionQueueItem* entry; bool front; };
    std::map<std::pair<int,int>, Live> live;
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getItemID() != Structure_ConstructionYard) continue;
        const auto* yard = static_cast<const ConstructionYard*>(structure);
        bool front = true;
        for (const auto& entry : yard->getProductionQueue()) {
            if (entry.reservationID != 0) live.emplace(std::pair{entry.plotX, entry.plotY}, Live{yard, &entry, front});
            front = false;
        }
    }
    bool changed = false;
    // Plans the yards no longer hold: built (the engine placed the building on its plot) or gone
    // (cancelled by the engine, a hostile unit on the plot or its range lost, or the yard lost).
    for (auto it = plans.begin(); it != plans.end();) {
        const auto held = live.find(it->first);
        if (held != live.end() && held->second.entry->itemID == it->second.item) { ++it; continue; }
        const Coord plot(it->first.first, it->first.second);
        const auto* standing = getMap().tileExists(plot)
            ? dynamic_cast<const StructureBase*>(planningGroundObject(getMap().getTile(plot))) : nullptr;
        const bool built = standing && standing->getOwner() == getHouse() && standing->getItemID() == it->second.item
            && standing->getLocation() == plot;
        SDL_Log("AI_PLAN: house=%d event=%s builder=%u item=%d x=%d y=%d order_s=%d cycle=%u", houseID,
            built ? "built" : "gone", it->second.yard, int(it->second.item), plot.x, plot.y,
            seconds(it->second.planned), now);
        if (built) notePlaced(pass, it->second.yard, it->second.item, plot, false, seconds(it->second.planned), true);
        it = plans.erase(it);
        changed = true;
    }
    if (active) {
        // An AI-only house's plans are all ours: after a disk load (the records start empty) they are
        // adopted, dated from now. A house a player shares keeps its player's plans out of our hands.
        const bool adopt = getHouse()->isAI();
        std::shared_ptr<const SiteDanger> rocketCover;
        if (!live.empty()) rocketCover = rocketTurretCover();
        const Uint32 timeout = MILLI2CYCLES(Uint32(botConfig().force.aiPlanBuildingStaleSeconds) * 1000);
        for (const auto& [plot, plan] : live) {
            auto record = plans.find(plot);
            if (record == plans.end()) {
                if (!adopt) continue;
                record = plans.emplace(plot, PlanRecord{plan.entry->itemID, plan.yard->getObjectID(), now, 0}).first;
                SDL_Log("AI_PLAN: house=%d event=adopted builder=%u item=%d x=%d y=%d cycle=%u", houseID,
                    plan.yard->getObjectID(), int(plan.entry->itemID), plot.first, plot.second, now);
            }
            PlanRecord& rec = record->second;
            rec.yard = plan.yard->getObjectID();
            const Uint32 item = plan.entry->itemID;
            // A plan whose plot failed (Retry Planned Placement off) is an ordinary finished building
            // now: the yard's placement (placeYardStructure) and AiCancelStuckBuild deal with it.
            if (plan.entry->reservationFailed) { rec.staleSince = 0; continue; }
            // Stefan's Rocket Turret range rule: a plot an enemy Rocket Turret now reaches is dropped at once,
            // before the engine places the finished building on it.
            const bool rocketBanned = rocketTurretRangeBans(Coord(plot.first, plot.second), getStructureSize(item), item,
                rocketCover.get());
            const Coord at(plot.first, plot.second), size = getStructureSize(item);
            const unsigned refinerySides = RefineryPlacement::refinery(item)
                ? RefineryPlacement::roadFreeSandSides(getMap(), at.x, at.y, size.x, size.y, planningOccupancy()) : 0;
            const bool refineryBanned = RefineryPlacement::refinery(item)
                && ((!refinerySides && !refineryInteriorSiteAllowed(item)) || siteDangerAt(at, size, item) > 0 || (currentGame->isCitySimEnabled()
                    && !RefineryPlacement::cityFrontage(getMap(), at.x, at.y, size.x, size.y, refinerySides, planningOccupancy())));
            // Stale: its plot is blocked (finished and waiting on it, or no longer usable) or the
            // building is no longer in the yard's list.
            const char* reason = nullptr;
            if (rocketBanned) reason = "enemy_rocket_turret_range";
            else if (refineryBanned) reason = "refinery_needs_safe_sand_edge";
            else if (plan.front && plan.yard->isReservedPlacementBlocked()) reason = "plot_blocked";
            else if (!ConstructionYard::plotTilesUsable(item, plot.first, plot.second)) reason = "plot_blocked";
            else if (!plan.yard->isAvailableToBuild(item)) reason = "not_available";
            if (!reason) { rec.staleSince = 0; continue; }
            if (rocketBanned || refineryBanned) { if (rec.staleSince == 0) rec.staleSince = std::max<Uint32>(now, 1); }
            else {
                if (rec.staleSince == 0) { rec.staleSince = std::max<Uint32>(now, 1); continue; }
                if (now - rec.staleSince < timeout) continue;
            }
            const Uint32 yardID = plan.yard->getObjectID();
            const int refund = plan.front ? plan.yard->getProductionProgress().lround() : 0;
            const int creditsBefore = getHouse()->getCredits();
            if (!doCancelReservation(plan.yard, plan.entry->reservationID)) continue;
            SDL_Log("AI_PLAN: house=%d event=dropped builder=%u item=%d x=%d y=%d reason=%s stale_s=%d order_s=%d "
                "refund=%d credits_before=%d credits_after=%d cycle=%u", houseID, yardID, int(item), plot.first,
                plot.second, reason, seconds(rec.staleSince), seconds(rec.planned), refund, creditsBefore,
                getHouse()->getCredits(), now);
            traceDecision("plan_dropped", AITelemetry::Record().set("builder", yardID).set("item", item)
                .set("x", plot.first).set("y", plot.second).set("reason", reason));
            if (pass.itemCount[item] > 0) --pass.itemCount[item];
            plans.erase(record);
            changed = true;
        }
    }
    if (changed) {
        housePlansCycle = std::numeric_limits<Uint32>::max();
        clearPlacementCache();
    }
}
