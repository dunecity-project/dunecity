#include <dunecity/CityFactionPolicy.h>
#include <players/AIDecisionLog.h>
#include <players/AgentSeat.h>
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

#include <structures/BuilderBase.h>
#include <dunecity/InfantrySquadPolicy.h>
#include <structures/PlacementReservationPolicy.h>
#include <structures/FactoryQueuePolicy.h>
#include <structures/FullVersionFactoryRomData.h>

#include <FileClasses/TextManager.h>

#include <globals.h>

#include <SoundPlayer.h>
#include <Map.h>
#include <House.h>
#include <Game.h>
#include <dunecity/CitySimulation.h>
#include <mod/ModManager.h>
#include <units/UnitBase.h>
#include <units/HarvesterHelpers.h>
#include <structures/Worfinery.h>

#include <players/HumanPlayer.h>
#include <players/CampaignAIPlayer.h>

#include <GUI/ObjectInterfaces/BuilderInterface.h>

#include <algorithm>

const int BuilderBase::itemOrder[] = {    Unit_Troopers5, Unit_Infantry5, Unit_ChemicalCarryall,
                                           Structure_Slab4, Structure_Slab1, Structure_Road, Structure_Park, Structure_IX, Structure_StarPort,
                                           Structure_HighTechFactory, Structure_HeavyFactory, Structure_RocketTurret,
                                           Structure_Scoutpost, Structure_Flamepost, Structure_Chemipost, Structure_LoveFactory, Structure_ChaosFactory,
                                           Structure_RepairYard, Structure_GunTurret, Structure_TechCenter, Structure_WOR,
                                           Structure_ResearchLab,
                                           Structure_Worfinery, Structure_Slowpost, Structure_Doublefinery,
                                           Structure_Barracks, Structure_Wall, Structure_LightFactory,
                                           Structure_Silo, Structure_Radar, Structure_Refinery, Structure_WindTrap,
                                           Structure_AdvancedWindTrap, Structure_AdvancedWindTrapMK2, Structure_AdvancedWindTrapMK3,
                                           Structure_NuclearPlant, Structure_PoliceStation, Structure_Palace,
                                           Structure_Stadium, Structure_Airport,
                                           Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial,
                                           Unit_SonicTank, Unit_Devastator, Unit_Deviator, Unit_Special,
                                           Unit_EliteLauncher, Unit_EliteSiegeTank, Unit_ChemicalSiegeTank, Unit_FlameTank,
                                           Unit_Launcher, Unit_SiegeTank, Unit_Tank, Unit_MCV,
                                           Unit_RebelHarvester, Unit_Harvester,
                                           Unit_RaiderQuad, Unit_RangedTank, Unit_SlowTank,
                                           Unit_CapacityHarvester, Unit_FastHarvester, Unit_TameSandworm, Unit_EliteOrnithopter,
                                           Unit_Ornithopter, Unit_Carryall, Unit_Quad, Unit_RocketTrike, Unit_SonicTrike, Unit_RaiderTrike,
                                           Unit_Trike, Unit_FlameQuad, Unit_GasInfantry, Unit_FlameTrooper,
                                           Unit_Troopers, Unit_Trooper, Unit_Infantry, Unit_Soldier,
                                           Unit_Frigate, Unit_Sandworm, Unit_Saboteur, ItemID_Invalid };

namespace {
bool isWorfineryDirectProduct(Uint32 itemID) {
    return itemID == Unit_Trooper
        || itemID == Unit_Troopers
        || itemID == Unit_Harvester;
}

bool isCityHarkonnenProductBuilder(Uint32 builderID, Uint32 productID, int originalHouseID) {
    return DuneCity::cityHarkonnenProduct(currentGame && currentGame->isCitySimEnabled(),
        originalHouseID,builderID,productID);
}

bool isAlternateTornieBuilder(Uint32 builderID, Uint32 itemID) {
    return builderID == Structure_Worfinery && isWorfineryDirectProduct(itemID);
}

/// The Mega Drive hacks list some items in two factories; ObjectData.ini names the first one, or none for a house that
/// does not have the item.
bool isMegaDriveSecondBuilder(Uint32 builderID, Uint32 itemID, const ObjectData::ObjectDataStruct& objData) {
    if(!ModManager::instance().isMegaDriveContentActive()) return false;
    if(currentGame->megaDriveRules().ownFactoryLists) {
        if(objData.builder == ItemID_Invalid) return false;
        for(const auto& product : FullVersionFactoryRomData::kProducts)
            if(product.factory == static_cast<int>(builderID) && product.unit == static_cast<int>(itemID)) return true;
        return false;
    }
    return (itemID == Unit_MCV && builderID == Structure_LightFactory)
        || (itemID == Unit_Infantry && builderID == Structure_WOR)
        || (itemID == Unit_Troopers && builderID == Structure_Barracks);
}

/// Full Version's upgrade level of a factory in the game's mission; -1 for a building it has none for.
int fullVersionLevel(const FullVersionFactoryRomData::Levels& levels, int factory, int houseID) {
    const auto& init = currentGame->getGameInitSettings();
    const int mission = init.isRazorMissionsCampaign() && init.getMission() > 0 ? init.getMission() : currentGame->techLevel;
    const auto& row = levels[std::clamp(mission, 1, static_cast<int>(levels.size())) - 1];
    // The mercenaries use the Sardaukar's row, as everywhere in the ROM.
    const auto& levelsOfHouse = row[std::clamp(houseID, 0, static_cast<int>(row.size()) - 1)];
    for(size_t i = 0; i < levelsOfHouse.size(); ++i)
        if(FullVersionFactoryRomData::kFactories[i] == factory) return levelsOfHouse[i];
    return -1;
}

void logTechCenterBuildGate(const BuilderBase* builder,
                            const House* owner,
                            const ObjectData::ObjectDataStruct& objData,
                            bool producedHere,
                            bool prerequisitesMet,
                            int missingPrerequisite,
                            const char* reason,
                            bool available) {
    if(builder == nullptr || owner == nullptr || currentGame == nullptr || !objData.enabled || objData.techLevel < 0) {
        return;
    }

    SDL_Log("TornieBuild: TechCenter builderObject=%u house=%d originalHouse=%d "
            "gameTech=%d itemTech=%d enabled=%d builder=%d currentBuilder=%d "
            "producedHere=%d upgrade=%d/%d prereqMet=%d missingPrereq=%d "
            "hasWindtrap=%d hasIX=%d hasPalace=%d available=%d reason=%s",
            builder->getObjectID(),
            owner->getHouseID(),
            builder->getOriginalHouseID(),
            owner->getTechLevel(),
            objData.techLevel,
            objData.enabled ? 1 : 0,
            objData.builder,
            builder->getItemID(),
            producedHere ? 1 : 0,
            builder->getCurrentUpgradeLevel(),
            objData.upgradeLevel,
            prerequisitesMet ? 1 : 0,
            missingPrerequisite,
            owner->getNumItems(Structure_WindTrap),
            owner->getNumItems(Structure_IX),
            owner->getNumItems(Structure_Palace),
            available ? 1 : 0,
            reason);
}
}

// SAVEGAMEVERSION 9846 persists which part of a payment came from exempt
// starting cash. Older saves have no provenance: their progress counts as
// earned income, which refunds conservatively instead of inventing exempt
// cash the house never had.
//
// The fields are written only once SAVEGAMEVERSION actually reaches 9846, so
// this build stays byte-compatible with the save format it declares until the
// version bump lands. Both sides of the stream use the same constant.
static constexpr Uint32 kCreditProvenanceSaveVersion = 9846;
static constexpr bool kSavesCreditProvenance = SAVEGAMEVERSION >= kCreditProvenanceSaveVersion;

static bool savegameHasCreditProvenance() {
    return kSavesCreditProvenance
        && (currentGame == nullptr || currentGame->getLoadedSavegameVersion() >= kCreditProvenanceSaveVersion);
}

// SAVEGAMEVERSION 9856 persists Construction Yard placement reservations: each
// queue entry's reservation id, plot and fallback flag, and each builder's next
// reservation id and unit-clearing wait. Older saves load without reservations,
// so every queued order keeps the place-it-yourself flow it was ordered with.
static constexpr Uint32 kPlacementReservationSaveVersion = 9856;
static constexpr bool kSavesPlacementReservations = SAVEGAMEVERSION >= kPlacementReservationSaveVersion;

static bool savegameHasPlacementReservations() {
    return kSavesPlacementReservations
        && (currentGame == nullptr || currentGame->getLoadedSavegameVersion() >= kPlacementReservationSaveVersion);
}

// SAVEGAMEVERSION 9876 adds each reserved order's place in the house's shared yard queue.
// Older saves load it as 0 and order by queue position.
static constexpr Uint32 kPlanOrderSaveVersion = 9876;
static constexpr bool kSavesPlanOrder = SAVEGAMEVERSION >= kPlanOrderSaveVersion;

static bool savegameHasPlanOrder() {
    return kSavesPlanOrder
        && (currentGame == nullptr || currentGame->getLoadedSavegameVersion() >= kPlanOrderSaveVersion);
}

// SAVEGAMEVERSION_CONCRETE_FIRST links each slab Concrete first planned to its building.
// Older saves load it as 0: an ordinary planned slab.
static constexpr bool kSavesFoundationFor = SAVEGAMEVERSION >= SAVEGAMEVERSION_CONCRETE_FIRST;

static bool savegameHasFoundationFor() {
    return kSavesFoundationFor
        && (currentGame == nullptr || currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_CONCRETE_FIRST);
}

void ProductionQueueItem::save(OutputStream& stream) const {
    stream.writeUint32(itemID);
    stream.writeUint32(price);
    if(kSavesCreditProvenance) {
        stream.writeFixPoint(startingCreditsPaid);
    }
    if(kSavesPlacementReservations) {
        stream.writeUint32(reservationID);
        stream.writeSint32(plotX);
        stream.writeSint32(plotY);
        stream.writeBool(reservationFailed);
    }
    if(kSavesPlanOrder) {
        stream.writeUint32(planOrder);
    }
    if(kSavesFoundationFor) {
        stream.writeUint32(foundationFor);
    }
}

void ProductionQueueItem::load(InputStream& stream) {
    origin = {};
    itemID = stream.readUint32();
    price = stream.readUint32();
    startingCreditsPaid = savegameHasCreditProvenance() ? stream.readFixPoint() : FixPoint(0);
    if(savegameHasPlacementReservations()) {
        reservationID = stream.readUint32();
        plotX = stream.readSint32();
        plotY = stream.readSint32();
        reservationFailed = stream.readBool();
    }
    if(savegameHasPlanOrder()) {
        planOrder = stream.readUint32();
    }
    foundationFor = savegameHasFoundationFor() ? stream.readUint32() : 0;
}

BuilderBase::BuilderBase(House* newOwner) : StructureBase(newOwner) {
    BuilderBase::init();

    curUpgradeLev = 0;
    upgradeProgress = 0;
    upgrading = false;

    currentProducedItem = ItemID_Invalid;
    bCurrentItemOnHold = false;
    clearProductionProgress();
    deployTimer = 0;

    buildSpeedLimit = 1.0_fix;
}

BuilderBase::BuilderBase(InputStream& stream) : StructureBase(stream) {
    BuilderBase::init();

    upgrading = stream.readBool();
    upgradeProgress = stream.readFixPoint();
    curUpgradeLev = stream.readUint8();

    bCurrentItemOnHold = stream.readBool();
    currentProducedItem = stream.readUint32();
    productionProgress = stream.readFixPoint();
    productionProgressFromStartingCredits = savegameHasCreditProvenance() ? stream.readFixPoint() : FixPoint(0);
    deployTimer = stream.readUint32();

    buildSpeedLimit = stream.readFixPoint();

    int numProductionQueueItem = stream.readUint32();
    for(int i=0;i<numProductionQueueItem;i++) {
        ProductionQueueItem tmp;
        tmp.load(stream);
        currentProductionQueue.push_back(tmp);
    }

    int numBuildItem = stream.readUint32();
    for(int i=0;i<numBuildItem;i++) {
        BuildItem tmp;
        tmp.load(stream);
        buildList.push_back(tmp);
    }

    if(currentGame->getLoadedSavegameVersion() >= 9855) {
        repeatItems.load(stream);
    }
    if(savegameHasPlacementReservations()) {
        nextReservationID = stream.readUint32();
        reservedPlacementWaitCycles = stream.readUint32();
    }
    if(currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_TORNIE546)
        upgradeProgressFromStartingCredits = stream.readFixPoint();
    if(currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_HUMAN_STUCK_BUILD)
        stuckPlacementWaitCycles = stream.readUint32();
    // An old native rally/default has no authenticated controller. Schema3 can restore its
    // recorded origin (including the known absence of an explicit rally) after native load.
    hasRallyOrigin = true;
}

void BuilderBase::init() {
    aBuilder = true;
}

BuilderBase::~BuilderBase() {
    AITelemetry::log().repairCapitalEnded(getObjectID());
}


void BuilderBase::save(OutputStream& stream) const {
    StructureBase::save(stream);

    stream.writeBool(upgrading);
    stream.writeFixPoint(upgradeProgress);
    stream.writeUint8(curUpgradeLev);

    stream.writeBool(bCurrentItemOnHold);
    stream.writeUint32(currentProducedItem);
    stream.writeFixPoint(productionProgress);
    if(kSavesCreditProvenance) {
        stream.writeFixPoint(productionProgressFromStartingCredits);
    }
    stream.writeUint32(deployTimer);

    stream.writeFixPoint(buildSpeedLimit);

    stream.writeUint32(currentProductionQueue.size());
    for(const ProductionQueueItem& queueItem : currentProductionQueue) {
        queueItem.save(stream);
    }

    stream.writeUint32(buildList.size());
    for(const BuildItem& buildItem : buildList) {
        buildItem.save(stream);
    }

    repeatItems.save(stream);
    if(kSavesPlacementReservations) {
        stream.writeUint32(nextReservationID);
        stream.writeUint32(reservedPlacementWaitCycles);
    }
    stream.writeFixPoint(upgradeProgressFromStartingCredits);
    stream.writeUint32(stuckPlacementWaitCycles);
}

ObjectInterface* BuilderBase::getInterfaceContainer() {
    if(mayShowOwnerInterface()) {
        return BuilderInterface::create(objectID);
    } else {
        return DefaultObjectInterface::create(objectID);
    }
}

void BuilderBase::insertItem(std::list<BuildItem>& buildItemList, std::list<BuildItem>::iterator& iter, Uint32 itemID, int price) {
    if(ModManager::instance().isTornieFamilyContentActive()) {
        if(price == -1) price = currentGame->objectData.data[itemID][getTechnologyHouseID()].price;
        price = owner->radarUnitPrice(itemID,
            currentGame->getGameInitSettings().campaignPurchasePrice(price, owner->getHouseID()));
    }
    if(iter != buildItemList.end()) {
        if(iter->itemID == itemID) {
            if(price != -1) {
                iter->price = price;
            }
            ++iter;
            return;
        }
    }

    if(price == -1) {
        price = currentGame->objectData.data[itemID][originalHouseID].price;
    }

    buildItemList.insert(iter, BuildItem(itemID, price));
}

void BuilderBase::removeItem(std::list<BuildItem>& buildItemList, std::list<BuildItem>::iterator& iter, Uint32 itemID) {
    if(iter != buildItemList.end()) {
        if(iter->itemID == itemID) {
            std::list<BuildItem>::iterator iter2 = iter;
            ++iter;
            buildItemList.erase(iter2);
            repeatItems.set(itemID, false);     // nothing left to repeat
            repeatOrigins.erase(itemID);

            // is this item currently produced?
            if(currentProducedItem == itemID) {
                // Losing a prerequisite cancels the order: pay the owner back
                // into the pools that funded it.
                refundProductionProgress();
                currentProducedItem = ItemID_Invalid;
            }

            // remove from production list
            std::list<ProductionQueueItem>::iterator iter3 = currentProductionQueue.begin();
            while(iter3 != currentProductionQueue.end()) {
                if(iter3->itemID == itemID) {
                    std::list<ProductionQueueItem>::iterator iter4 = iter3;
                    ++iter3;
                    currentProductionQueue.erase(iter4);
                } else {
                    ++iter3;
                }
            }

            produceNextAvailableItem();
            productionQueueChanged();
        }
    }
}


void BuilderBase::refundProductionProgress() {
    if(owner != nullptr) {
        const auto requested = productionProgress;
        const auto returned = owner->returnCredits(productionProgress, productionProgressFromStartingCredits);
        if(currentProducedItem == Structure_RepairYard && AITelemetry::log().repairActive())
            AITelemetry::log().repairCapitalRefund(currentGame->getGameCycleCount(), owner->getHouseID(),
                getObjectID(), requested.getRawValue(), returned.total.getRawValue());
    }
    clearProductionProgress();
}


void BuilderBase::setOwner(House *no) {
    // The money already sunk into the current order was paid by the previous
    // owner. Keep the progress, but drop its claim on the new owner's exempt
    // starting cash, so capturing a builder cannot mint starting credits.
    if(no != this->owner) {
        if(no && currentProducedItem == Structure_RepairYard && AITelemetry::log().repairActive()) {
            AITelemetry::log().repairCapitalEnded(getObjectID());
            AITelemetry::log().repairCapitalBaseline(no->getHouseID(), getObjectID(), productionProgress.getRawValue());
        }
        productionProgressFromStartingCredits = 0;
        upgradeProgressFromStartingCredits = 0;
        for(auto& order : currentProductionQueue) {
            order.startingCreditsPaid = 0;
            order.origin = {};
            // The plots were planned by the previous owner; the new one never saw them.
            order.reservationID = 0;
            order.reservationFailed = false;
        }
        reservedPlacementWaitCycles = 0;
        stuckPlacementWaitCycles = 0;
        repeatOrigins.clear();
        rallyOrigin = {};
        hasRallyOrigin = false;
        currentGame->getQuantBotMissionAuthority().release(objectID);
    }
    this->owner = no;
}

bool BuilderBase::isAwaitingReservedPlacement() const {
    if(!PlacementReservation::frontAwaitsReservedPlacement(currentProductionQueue,
            currentGame->getGameInitSettings().getGameOptions().retryPlannedPlacement)
       || currentProducedItem != currentProductionQueue.front().itemID) {
        return false;
    }
    const BuildItem* tmp = getBuildItem(currentProducedItem);
    return tmp != nullptr && productionProgress >= getCurrentProductionPrice();
}

bool BuilderBase::isWaitingToPlace() const {
    if((currentProducedItem == ItemID_Invalid) || isUnit(currentProducedItem)) {
        return false;
    }

    // A finished reserved order is placed by the simulation, not by hand (or by a
    // partner AI), until it falls back.
    if(isAwaitingReservedPlacement()) {
        return false;
    }

    const BuildItem* tmp = getBuildItem(currentProducedItem);
    if(tmp == nullptr) {
        return false;
    } else {
        return productionProgress >= getCurrentProductionPrice();
    }
}

bool BuilderBase::isUnitLimitReached(Uint32 itemID) const {
    if((currentProducedItem == ItemID_Invalid) || isStructure(currentProducedItem)) {
        return false;
    }

    return getOwner()->isUnitLimitReached(itemID);
}


int BuilderBase::getCurrentProductionPrice() const {
    if((ModManager::instance().isTornieFamilyContentActive() || itemID == Structure_StarPort)
       && !currentProductionQueue.empty() && currentProductionQueue.front().itemID == currentProducedItem)
        return currentProductionQueue.front().price;
    const auto* item = getBuildItem(currentProducedItem);
    return item ? item->price : 0;
}

void BuilderBase::updateProductionProgress() {
    if(currentProducedItem != ItemID_Invalid) {
        const int price = getCurrentProductionPrice();

        if((productionProgress < price)
           && ProductionRepeat::productionAdvances(isOnHold(), isUnitLimitReached(currentProducedItem), owner->getCredits() > 0)) {

            FixPoint oldProgress = productionProgress;

            if(currentGame->getGameInitSettings().getGameOptions().instantBuild == true) {
                FixPoint totalBuildCosts = price;
                FixPoint buildCosts = totalBuildCosts - productionProgress;

                const auto payment = owner->payCredits(buildCosts);
                productionProgress += payment.total;
                productionProgressFromStartingCredits += payment.fromStarting;
            } else {

                FixPoint buildSpeed = std::min( getHealth() / getMaxHealth(), buildSpeedLimit);
                FixPoint totalBuildCosts = price;
                const int technology = ModManager::instance().isTornieFamilyContentActive()
                    ? getTechnologyHouseID() : originalHouseID;
                int buildTime = currentGame->objectData.data[currentProducedItem][technology].buildtime;
                if (currentGame->isCitySimEnabled()) {
                    buildTime = DuneCity::getCityBuildTime(currentProducedItem, buildTime);
                }
                FixPoint totalBuildGameTicks = currentGame->productionCycles(buildTime);
                FixPoint buildCosts = totalBuildCosts / totalBuildGameTicks;

                const auto payment = owner->payCredits(buildCosts*buildSpeed);
                productionProgress += payment.total;
                productionProgressFromStartingCredits += payment.fromStarting;

                /* That was wrong. Build speed does not depend on power production
                if (getOwner()->hasPower() || (((isCampaignGameType(currentGame->gameType)) || ((currentGame->gameType == GameType::Skirmish || currentGame->gameType == GameType::SkirmishCoop))) && getOwner()->isAI())) {
                    //if not enough power, production is halved
                    ProductionProgress += owner->takeCredits(0.25_fix);
                } else {
                    ProductionProgress += owner->takeCredits(0.125_fix);
                }*/

            }
            AgentSeat::productionPaid(this, (productionProgress - oldProgress).toDouble());
            if(currentProducedItem == Structure_RepairYard && AITelemetry::log().repairActive())
                AITelemetry::log().repairCapitalPaid(owner->getHouseID(), (productionProgress - oldProgress).getRawValue());
            if (AITelemetry::log().enabled() && (currentProducedItem == Structure_WindTrap || currentProducedItem == Structure_NuclearPlant
                || currentProducedItem == Structure_AdvancedWindTrap
                || currentProducedItem == Structure_AdvancedWindTrapMK2
                || currentProducedItem == Structure_AdvancedWindTrapMK3))
                AITelemetry::log().account(owner->getHouseID(), "generator_spent",
                    (productionProgress - oldProgress).getRawValue());

            if ((oldProgress == productionProgress) && (owner == pLocalHouse)) {
                currentGame->addToNewsTicker(_("Not enough money"));
            }

            if(productionProgress >= price) {
                setWaitingToPlace();
            }
        } else if(owner == pLocalHouse && productionProgress < price) {
            // The queue is stalled and nothing tells the player why: say so in
            // the log (every 10 s) and on the ticker (every 30 s).
            static Uint32 lastStallLog = 0;
            static Uint32 lastStallTicker = 0;
            const Uint32 now = SDL_GetTicks();
            const bool unitLimit = isUnitLimitReached(currentProducedItem);
            const bool noCredits = owner->getCredits() <= 0;
            if(now - lastStallLog >= 10000) {
                lastStallLog = now;
                SDL_Log("Production stalled: item %d in builder %u (item %d): onHold=%d unitLimit=%d (units %d/%d) credits=%d (city %ld, stored %ld, starting %ld)",
                        currentProducedItem, getObjectID(), getItemID(),
                        isOnHold() ? 1 : 0, unitLimit ? 1 : 0, owner->getNumUnits(), owner->getMaxUnits(),
                        owner->getCredits(), lround(owner->getCityCredits()), lround(owner->getStoredCredits()), lround(owner->getStartingCredits()));
            }
            if(!isOnHold() && now - lastStallTicker >= 30000) {
                lastStallTicker = now;
                if(unitLimit) {
                    currentGame->addToNewsTicker(_("Unit limit reached") + " (" + std::to_string(owner->getMaxUnits()) + ")");
                } else if(noCredits) {
                    currentGame->addToNewsTicker(_("Not enough money"));
                }
            }
        }
    }
}

void BuilderBase::doBuildRandom() {
    if(!buildList.empty()) {
        int item2Produce = std::next(buildList.begin(), currentGame->randomGen.rand(0, static_cast<Sint32>(buildList.size())-1))->itemID;
        doProduceItem(item2Produce);
    }
}

void BuilderBase::produceNextAvailableItem() {
    if(currentProductionQueue.empty() == true) {
        currentProducedItem = ItemID_Invalid;
    } else {
        currentProducedItem = currentProductionQueue.front().itemID;
    }

    clearProductionProgress();
    bCurrentItemOnHold = false;
    reservedPlacementWaitCycles = 0;
    stuckPlacementWaitCycles = 0;
}

int BuilderBase::getMaxUpgradeLevel() const {
    const bool tornieFamily = ModManager::instance().isTornieFamilyContentActive();
    const int technology = tornieFamily ? getTechnologyHouseID() : originalHouseID;
    if(tornieFamily && itemID == Structure_Worfinery) {
        const auto& squad = currentGame->objectData.data[Unit_Troopers5][technology];
        return squad.enabled && owner->getTechLevel() >= 7
            && owner->getNumItems(Structure_IX) > 0 ? 1 : 0;
    }
    int upgradeLevel = 0;

    for(int i = ItemID_FirstID; i <= ItemID_LastID; i++) {
        if (!currentGame->isCitySimEnabled() && DuneCity::isCityOnlyStructure(i)) continue;
        if(!ModManager::instance().supportsItem(i)) continue;
        const int dataHouseID = tornieFamily ? technology
            : (i == Unit_ChemicalCarryall ? owner->getHouseID() : originalHouseID);
        const ObjectData::ObjectDataStruct& objData = currentGame->objectData.data[i][dataHouseID];

        if(objData.enabled && (objData.builder == (int) itemID
            || isCityHarkonnenProductBuilder(itemID, i, originalHouseID) || isMegaDriveSecondBuilder(itemID, i, objData))
            && (objData.techLevel <= owner->getTechLevel())) {
            upgradeLevel = std::max(upgradeLevel, (int) objData.upgradeLevel);
        }
    }

    if(itemID == Structure_HighTechFactory && owner != nullptr && tornieFamily
       && getHouseScenarioLetter(static_cast<HOUSETYPE>(technology)) == 'W') {
        const int chemicalTech = currentGame->objectData.data[Unit_ChemicalCarryall][technology].techLevel;
        const bool revisedChemical = chemicalTech == 5 || chemicalTech == 6;
        const int firstUpgradeTech = revisedChemical ? chemicalTech : 6;
        if(owner->getTechLevel() >= firstUpgradeTech && (revisedChemical || owner->getTechLevel() >= 7))
            upgradeLevel = std::max(upgradeLevel, owner->getTechLevel() >= 7 ? 2 : 1);
    }
    if(ModManager::instance().isMegaDriveContentActive() && currentGame->megaDriveRules().ownFactoryLists) {
        const int limit = fullVersionLevel(FullVersionFactoryRomData::kMaximum, itemID, originalHouseID);
        if(limit >= 0) upgradeLevel = std::min(upgradeLevel, limit);
    }
    return upgradeLevel;
}

void BuilderBase::applyStartUpgradeLevel() {
    if(!ModManager::instance().isMegaDriveContentActive() || !currentGame->megaDriveRules().ownFactoryLists) return;
    const auto& levels = owner->isAI() ? FullVersionFactoryRomData::kComputerStart : FullVersionFactoryRomData::kHumanStart;
    curUpgradeLev = std::max(0, fullVersionLevel(levels, itemID, originalHouseID));
}

bool BuilderBase::meetsRequirement(const House* house, int structure) {
    if(house->getNumItems(structure) > 0) return true;
    if(structure == Structure_Palace || !ModManager::instance().isMegaDriveContentActive()
       || !currentGame->megaDriveRules().allyMeetsRequirements) return false;
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const House* ally = currentGame->getHouse(h);
        if(ally != nullptr && ally != house && ally->getTeamID() == house->getTeamID()
           && ally->getNumItems(structure) > 0) return true;
    }
    return false;
}

bool BuilderBase::hasOriginalCampaignController() const
{
    for(const auto& player : owner->getPlayerList()) {
        const auto* campaign = dynamic_cast<const CampaignAIPlayer*>(player.get());
        if(campaign && campaign->usesOriginalRules()) return true;
    }
    return false;
}

void BuilderBase::grantOriginalCampaignUpgrades()
{
    if(!hasOriginalCampaignController()) return;
    const int maximum = getMaxUpgradeLevel();
    if(curUpgradeLev >= maximum) return;
    curUpgradeLev = maximum;
    upgrading = false;
    upgradeProgress = 0;
    upgradeProgressFromStartingCredits = 0;
    updateBuildList();
}

void BuilderBase::updateBuildList()
{
    std::list<BuildItem>::iterator iter = buildList.begin();
    const bool originalCampaignYard = itemID == Structure_ConstructionYard && hasOriginalCampaignController();
    const bool tornieFamily = ModManager::instance().isTornieFamilyContentActive();
    const int technology = tornieFamily ? getTechnologyHouseID() : originalHouseID;
    const auto contentBase = tornieFamily
        ? ModManager::instance().getContentBase(ModManager::instance().getActiveModName()) : std::string{};

    std::vector<int> effectiveOrder;
    const bool useConfigOrder = ModManager::instance().isMegaDriveContentActive()
        && !currentGame->objectData.configItemOrder.empty();
    if(useConfigOrder) {
        effectiveOrder = currentGame->objectData.configItemOrder;
        for(int i = 0; itemOrder[i] != ItemID_Invalid; i++) {
            if(std::find(effectiveOrder.begin(), effectiveOrder.end(), itemOrder[i]) == effectiveOrder.end()) {
                effectiveOrder.push_back(itemOrder[i]);
            }
        }
    } else {
        for(int i = 0; itemOrder[i] != ItemID_Invalid; i++) {
            effectiveOrder.push_back(itemOrder[i]);
        }
    }

    if(useConfigOrder) {
        const auto before = [&](const BuildItem& a, const BuildItem& b) {
            return std::find(effectiveOrder.begin(), effectiveOrder.end(), a.itemID)
                < std::find(effectiveOrder.begin(), effectiveOrder.end(), b.itemID);
        };
        if(!std::is_sorted(buildList.begin(), buildList.end(), before)) buildList.sort(before);
        iter = buildList.begin();
    }

    for(const int itemID2Add : effectiveOrder) {
        if(!ModManager::instance().supportsItem(itemID2Add)) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        if(tornieFamily && itemID2Add == Structure_Slowpost) {
            // Slowposts are Scoutpost conversions, not direct yard products.
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        if(itemID2Add == Unit_TameSandworm
           && !(ModManager::instance().isMegaDriveContentActive() && currentGame->megaDriveRules().ownFactoryLists)) {
            const auto* combo = dynamic_cast<const Worfinery*>(this);
            if(!tornieFamily || !combo || !combo->hasTameWormOffer()
               || !currentGame->getGameInitSettings().getGameOptions().chaosMode) {
                removeItem(buildList, iter, itemID2Add);
                continue;
            }
        }
        if ((itemID2Add == Structure_Slab1 || itemID2Add == Structure_Slab4)
            && !currentGame->getGameInitSettings().getGameOptions().concreteRequired) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }

        // City zones and Road are only available when the active mod opts into
        // DuneCity city-sim features. Hide them from the build list otherwise.
        // (Concrete slabs stay available in vanilla mode — they pre-date the
        // city-sim fork and are core Dune Legacy.)
        const bool isCityOnly = DuneCity::isCityOnlyStructure(itemID2Add);
        if (isCityOnly && !currentGame->isCitySimEnabled()) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }

        const bool specialChemicalCarryall = itemID2Add == Unit_ChemicalCarryall
            && itemID == Structure_HighTechFactory && owner != nullptr && tornieFamily
            && ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled()
            && (isHouseFaction(static_cast<HOUSETYPE>(technology), HOUSE_WILDSPADE)
                || ((contentBase == "Tornie" || contentBase == "TornieLite") && technology == HOUSE_ATREIDES));
        if(itemID2Add == Unit_ChemicalCarryall && !specialChemicalCarryall) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        const bool neutralSaboteur = tornieFamily && itemID2Add == Unit_Saboteur
            && !ModManager::instance().isTornieFamilyLiteContentActive()
            && ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled()
            && owner && isHouseFaction(static_cast<HOUSETYPE>(owner->getFactionID()), HOUSE_NEUTRAL)
            && itemID == Structure_Worfinery;
        if(tornieFamily && itemID2Add == Unit_Saboteur && !neutralSaboteur) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        const int dataHouseID = (neutralSaboteur || itemID2Add == Unit_TameSandworm)
            ? owner->getFactionID() : tornieFamily ? technology
            : itemID2Add == Unit_ChemicalCarryall ? owner->getHouseID() : originalHouseID;
        const ObjectData::ObjectDataStruct& objData = currentGame->objectData.data[itemID2Add][dataHouseID];
        if(itemID2Add == Unit_Infantry5 && (!tornieFamily || itemID != Structure_Barracks
            || curUpgradeLev < 2 || owner->getTechLevel() < 4)) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        if(itemID2Add == Unit_Troopers5 && (!tornieFamily || itemID != Structure_Worfinery
            || curUpgradeLev < 1 || owner->getTechLevel() < 7 || owner->getNumItems(Structure_IX) <= 0)) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }

        const bool itemEnabled = objData.enabled || specialChemicalCarryall;
        if(itemID2Add == Structure_ResearchLab
           && !currentGame->getGameInitSettings().getGameOptions().researchLab) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        // City games: a Starport needs the house's city population (match rule). An order already
        // started stays, so a city dipping under the threshold never cancels a paid Starport.
        if(itemID2Add == Structure_StarPort && owner && !owner->meetsStarportPopulation()
           && currentProducedItem != Structure_StarPort
           && std::none_of(currentProductionQueue.begin(), currentProductionQueue.end(),
                           [](const ProductionQueueItem& q) { return q.itemID == Structure_StarPort; })) {
            removeItem(buildList, iter, itemID2Add);
            continue;
        }
        const bool wildspadeChemical = specialChemicalCarryall
            && isHouseFaction(static_cast<HOUSETYPE>(technology), HOUSE_WILDSPADE)
            && (objData.techLevel == 5 || objData.techLevel == 6);
        const int requiredUpgrade = specialChemicalCarryall ? (wildspadeChemical ? 1 : 2) : objData.upgradeLevel;
        const int configuredTechLevel = specialChemicalCarryall ? (wildspadeChemical ? objData.techLevel : 1) : objData.techLevel;
        const int requiredTechLevel = itemID2Add == Structure_ChaosFactory
            ? std::max(9, configuredTechLevel)
            : configuredTechLevel;
        const bool producedHere = objData.builder == static_cast<int>(itemID)
                               || isCityHarkonnenProductBuilder(itemID, itemID2Add, originalHouseID)
                               || isAlternateTornieBuilder(itemID, itemID2Add)
                               || isMegaDriveSecondBuilder(itemID, itemID2Add, objData)
                               || (tornieFamily && itemID == Structure_Worfinery && objData.builder == Structure_WOR
                                   && (itemID2Add == Unit_GasInfantry || itemID2Add == Unit_FlameTrooper))
                               || specialChemicalCarryall;
        const bool directWorfineryProduct = itemID == Structure_Worfinery
                                          && isWorfineryDirectProduct(itemID2Add);
        const bool traceTechCenter = (itemID2Add == Structure_TechCenter)
                                  && (itemID == Structure_ConstructionYard);

        // Trooper, Troopers and the normal Harvester are always available in
        // the Worfinery: no tech-center, upgrade or structure prerequisite.
        if(!itemEnabled || !producedHere
           || (!directWorfineryProduct && (requiredUpgrade > curUpgradeLev))
           || (!directWorfineryProduct && (requiredTechLevel > owner->getTechLevel()))) {
            // first simple checks have rejected this item as being available for built in this builder
            if(traceTechCenter) {
                const char* reason = "available";
                if(!objData.enabled) {
                    reason = "disabled";
                } else if(!producedHere) {
                    reason = "wrong-builder";
                } else if(objData.upgradeLevel > curUpgradeLev) {
                    reason = "upgrade-too-low";
                } else if(objData.techLevel > owner->getTechLevel()) {
                    reason = "tech-too-low";
                }
                logTechCenterBuildGate(this, owner, objData, producedHere, false, ItemID_Invalid, reason, false);
            }
            removeItem(buildList, iter, itemID2Add);
        } else {

            // check if prerequisites are met. Worfinery direct products bypass
            // all prerequisite structures by design.
            bool bPrerequisitesMet = directWorfineryProduct || originalCampaignYard;
            int missingPrerequisite = ItemID_Invalid;
            if(!directWorfineryProduct && !originalCampaignYard) {
                bPrerequisitesMet = true;
                const int prerequisiteLimit = std::min<int>(Num_ItemID, static_cast<int>(objData.prerequisiteStructuresSet.size()));
                for(int itemID2Test = ItemID_FirstID; itemID2Test < prerequisiteLimit; itemID2Test++) {
                    if(!isStructure(itemID2Test)) {
                        continue;
                    }

                    if(objData.prerequisiteStructuresSet[itemID2Test] && !meetsRequirement(owner, itemID2Test)) {
                        bPrerequisitesMet = false;
                        missingPrerequisite = itemID2Test;
                        break;
                    }
                }
            }

            if(specialChemicalCarryall && !wildspadeChemical && owner->getNumItems(Structure_IX) <= 0) {
                bPrerequisitesMet = false;
                missingPrerequisite = Structure_IX;
            }

            if(itemID2Add == Structure_ChaosFactory) {
                const int chaosPrerequisites[] = {
                    Structure_WindTrap,
                    Structure_LightFactory,
                    Structure_Radar,
                    Structure_HeavyFactory,
                    Structure_HighTechFactory
                };
                for(const int prerequisite : chaosPrerequisites) {
                    if(owner->getNumItems(prerequisite) <= 0) {
                        bPrerequisitesMet = false;
                        missingPrerequisite = prerequisite;
                        break;
                    }
                }
            }

            if(bPrerequisitesMet) {
                if(traceTechCenter) {
                    logTechCenterBuildGate(this, owner, objData, producedHere, true, ItemID_Invalid, "available", true);
                }
                const int buildListPrice = itemID2Add == Unit_Infantry5
                    ? 3 * currentGame->objectData.data[Unit_Soldier][technology].price
                    : itemID2Add == Unit_Troopers5
                    ? 3 * currentGame->objectData.data[Unit_Trooper][technology].price
                    : specialChemicalCarryall ? 950
                    : (directWorfineryProduct && itemID2Add == Unit_Harvester ? 425 : -1);
                insertItem(buildList, iter, itemID2Add, buildListPrice);
            } else {
                if(traceTechCenter) {
                    logTechCenterBuildGate(this, owner, objData, producedHere, false, missingPrerequisite, "missing-prerequisite", false);
                }
                removeItem(buildList, iter, itemID2Add);
            }
        }
    }

}

void BuilderBase::setWaitingToPlace() {
    if (currentProducedItem != ItemID_Invalid)  {
        if (owner == pLocalHouse) {
            if(isStructure(currentProducedItem)) {
                soundPlayer->playVoice(ConstructionComplete, getOwner()->getHouseID());
            } else if(isFlyingUnit(currentProducedItem)) {
                soundPlayer->playVoice(UnitLaunched, getOwner()->getHouseID());
            } else if(isHarvesterLikeUnit(currentProducedItem)) {
                soundPlayer->playVoice(HarvesterDeployed, getOwner()->getHouseID());
            } else {
                soundPlayer->playVoice(UnitDeployed, getOwner()->getHouseID());
            }
        }

        if (isUnit(currentProducedItem)) {
            //if its a unit
            deployTimer = MILLI2CYCLES(750);
        } else {
            //its a structure
            if (owner == pLocalHouse) {
                currentGame->addToNewsTicker(_("@DUNE.ENG|51#Construction is complete"));
            }
        }
    }
}

void BuilderBase::unSetWaitingToPlace() {
    removeBuiltItemFromProductionQueue();
}

int BuilderBase::getUpgradeCost() const {
    const int technology = ModManager::instance().isTornieFamilyContentActive()
        ? getTechnologyHouseID() : originalHouseID;
    return currentGame->objectData.data[itemID][technology].price / 2;
}

bool BuilderBase::canStartUpgrade() const {
    return !upgrading && isAllowedToUpgrade()
        && (currentGame->getGameInitSettings().getGameOptions().technologyInstallments
            || owner->getCredits() >= getUpgradeCost());
}

bool BuilderBase::isUpgradePaused() const {
    if(!upgrading || upgradeProgress >= FixPoint(getUpgradeCost())) return false;
    return currentGame->getGameInitSettings().getGameOptions().technologyInstallments
        ? owner->getStartingCredits() + owner->getEarnedCredits() <= 0
        : owner->getCredits() <= 0;
}



void BuilderBase::takeSharedFactoryQueueWork() {
    if(ModManager::instance().isMegaDriveContentActive()) return;
    if(!FactoryQueue::builderSharesQueue(itemID)
       || !currentGame->getGameInitSettings().getGameOptions().sharedFactoryQueue
       || !currentProductionQueue.empty() || isUpgrading() || isOnHold()
       || owner->isAI() || owner->getNumItems(itemID) < 2) {
        return;
    }
    const Uint32 period = MILLI2CYCLES(500);
    if(period != 0 && (currentGame->getGameCycleCount() + objectID) % period != 0) {
        return;
    }

    BuilderBase* donor = nullptr;
    std::list<ProductionQueueItem>::iterator selectedEntry;
    FactoryQueue::SharedSlot selectedSlot;
    std::size_t structureOrder = 0;
    for(StructureBase* structure : structureList) {
        const std::size_t order = structureOrder++;
        if(structure == this || structure->getOwner() != owner || structure->getItemID() != itemID) {
            continue;
        }
        auto* builder = static_cast<BuilderBase*>(structure);
        if(builder->isOnHold() || builder->isUpgrading()) {
            continue;
        }
        const auto waiting = FactoryQueue::firstWaitingOrder(builder->currentProductionQueue,
            builder->currentProducedItem, [&](Uint32 product) {
                // BuilderBase::isUnitLimitReached depends on the current item, which is invalid
                // on an idle receiver. Ask the house about the offered unit directly.
                return isAvailableToBuild(product) && !owner->isUnitLimitReached(product);
            });
        if(waiting.first == builder->currentProductionQueue.end()) {
            continue;
        }
        const FactoryQueue::SharedSlot slot{waiting.second, order};
        if(donor == nullptr || FactoryQueue::shouldPickOrder(slot, selectedSlot)) {
            donor = builder;
            selectedEntry = waiting.first;
            selectedSlot = slot;
        }
    }
    if(donor == nullptr) {
        return;
    }

    // Ordinary factories charge only updateProductionProgress(), never doProduceItem(). The
    // protected current entry holds all paid progress; firstWaitingOrder also rejects any
    // entry with startingCreditsPaid. Splicing a waiting entry moves no money or repeat flags.
    const Uint32 product = selectedEntry->itemID;
    if(BuildItem* item = donor->getBuildItem(product); item != nullptr && item->num > 0) {
        --item->num;
    }
    BuildItem* item = getBuildItem(product);
    ++item->num;
    selectedEntry->price = item->price;
    currentProductionQueue.splice(currentProductionQueue.end(), donor->currentProductionQueue, selectedEntry);
    clearProductionProgress();
    donor->productionQueueChanged();
    currentGame->getQuantBotMissionAuthority().productionChanged(*this,
        currentProductionQueue.front().origin.issuer != QuantBotMissionAuthority::UnknownIssuer);
    currentProducedItem = product;
}

bool BuilderBase::update() {
    if(StructureBase::update() == false) {
        return false;
    }

    takeSharedFactoryQueueWork();

    if(isUnit(currentProducedItem) && (productionProgress >= getCurrentProductionPrice())) {
        deployTimer--;
        if(deployTimer == 0) {
            int finishedItemID = currentProducedItem;
            const Uint32 builtItemID = currentProducedItem;
            const int builtPrice = int(getCurrentProductionPrice());
            const auto origin = getProductionOrigin();
            removeBuiltItemFromProductionQueue();
            // Deployment/defaults are native continuations, not newly accepted controller inputs.
            const QuantBotMissionAuthority::IssuerScope nativeDefaults(*currentGame, QuantBotMissionAuthority::NoScope);

            int num2Place = 1;

            if(finishedItemID == Unit_Infantry) {
                finishedItemID = currentGame->fieldedItem(Unit_Infantry);
                num2Place = currentGame->menPerOrder(Unit_Infantry);
            } else if(finishedItemID == Unit_Troopers) {
                finishedItemID = currentGame->fieldedItem(Unit_Troopers);
                num2Place = currentGame->menPerOrder(Unit_Troopers);
            } else if(finishedItemID == Unit_Infantry5) {
                finishedItemID = Unit_Soldier;
                num2Place = 5;
            } else if(finishedItemID == Unit_Troopers5) {
                finishedItemID = Unit_Trooper;
                num2Place = 5;
            }

            Coord groupDeploySpot = Coord::Invalid();
            int placed = 0;
            for(int i = 0; i < num2Place; i++) {
                UnitBase* newUnit = getOwner()->createUnit(finishedItemID, false,
                    ModManager::instance().isTornieFamilyContentActive() ? getTechnologyHouseID() : HOUSE_INVALID);

                if(newUnit != nullptr) {
                    Coord unitDestination;
                    bool usesRally = true;
                    if( getOwner()->isAI()
                        && ((isCarryallUnit(newUnit->getItemID()))
                            || isHarvesterLikeUnit(newUnit->getItemID())
                            || (newUnit->getItemID() == Unit_MCV))) {
                        // Don't want harvesters going to the rally point
                        unitDestination = location;
                        usesRally = false;
                    } else {
                        unitDestination = destination;
                    }

                    Coord spot = newUnit->isAFlyingUnit() ? location + Coord(1,1) : Coord::Invalid();
                    if(!newUnit->isAFlyingUnit()) {
                        if((num2Place > 1) && groupDeploySpot.isValid()) {
                            spot = groupDeploySpot;
                        } else {
                            spot = currentGameMap->findDeploySpot(newUnit, location, currentGame->randomGen, unitDestination, structureSize);
                            if(num2Place > 1) {
                                groupDeploySpot = spot;
                            }
                        }
                    }
                    newUnit->deploy(spot);

                    // Set AI unit default mode
                    if(getOwner()->isAI()) {
                        int unitType = newUnit->getItemID();
                        // Harvesters should start harvesting automatically
                        if(isHarvesterLikeUnit(unitType)) {
                            newUnit->doSetAttackMode(HARVEST);
                        }
                        // All other units keep their default GUARD/STOP until AI orders them
                    }

                    if(unitDestination.isValid()) {
                        newUnit->setGuardPoint(unitDestination);
                        newUnit->setDestination(unitDestination);
                        newUnit->setAngle(destinationDrawnAngle(newUnit->getLocation(), newUnit->getDestination()));
                    }
                    currentGame->getQuantBotMissionAuthority().created(*currentGame, *newUnit,
                        deploymentOrigin(origin, usesRally));

                    // inform owner of its new unit
                    newUnit->getOwner()->informWasBuilt(newUnit);
                    AgentSeat::produced(this, newUnit, builtItemID);
                    ++placed;
                    AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1, "unit_produced",
                        AITelemetry::Record().set("builder", getObjectID()).set("item", finishedItemID)
                            .set("object", newUnit->getObjectID()).set("x", spot.x).set("y", spot.y));
                }
            }
            if(currentGame->menPerOrder(builtItemID) > 0) {
                // Actual factory output only: soldiers escaping destroyed buildings never reach this path.
                SDL_Log("INFANTRY_DELIVERY: house=%d builder=%u item=%u price=%d men=%d expected=%d cycle=%u",
                    owner->getHouseID(), getObjectID(), builtItemID, builtPrice, placed, num2Place,
                    currentGame->getGameCycleCount());
            }
            if(DuneCity::InfantrySquad::threeManSquad(builtItemID)) {
                // docs/infantry-squads.md: every squad puts its three men on the map.
                SDL_Log("INFANTRY_SQUAD: event=delivered house=%d builder=%u builder_item=%u item=%u men=%d expected=%d cycle=%u",
                    owner->getHouseID(), getObjectID(), getItemID(), builtItemID, placed, num2Place,
                    currentGame->getGameCycleCount());
            }

            // Repeat production: one more copy joins the back of the queue. It waits for
            // credits, the unit limit and on-hold exactly like any other queued item.
            if(repeatItems.requeueAfterCompletion(builtItemID, isAvailableToBuild(builtItemID))) {
                auto& authority = currentGame->getQuantBotMissionAuthority();
                const auto repeat = repeatOrigins.find(builtItemID);
                const QuantBotMissionAuthority::Origin repeated = repeat == repeatOrigins.end()
                    ? QuantBotMissionAuthority::Origin{} : repeat->second;
                const QuantBotMissionAuthority::IssuerScope issuer(*currentGame,
                    authority.dispatchOrigin(*currentGame, *this, repeated));
                doProduceItem(builtItemID, false);
            }
        }
    }

    if(upgrading == true) {
        const auto seatUpgradeBefore = upgradeProgress;
        FixPoint totalUpgradePrice = getUpgradeCost();
        // The price is paid in equal per-tick shares over the nominal upgrade time.
        const FixPoint totalUpgradeGameTicks = 30 * 100 / 5;

        const auto& options = currentGame->getGameInitSettings().getGameOptions();
        if(options.technologyInstallments) {
            const FixPoint remaining = std::max(FixPoint(0), totalUpgradePrice - upgradeProgress);
            // The legacy rounded share, so a funded upgrade completes on the same tick with the
            // rule on or off; only the last payment is clamped, so the total is exactly the price.
            const FixPoint share = totalUpgradePrice / totalUpgradeGameTicks;
            const auto payment = owner->payCreditsExact(options.instantBuild ? remaining : std::min(remaining, share));
            upgradeProgress += payment.total;
            upgradeProgressFromStartingCredits += payment.fromStarting;
        } else if(options.instantBuild == true) {
            FixPoint upgradePriceLeft = totalUpgradePrice - upgradeProgress;
            const auto payment = owner->payCredits(upgradePriceLeft);
            upgradeProgress += payment.total;
            upgradeProgressFromStartingCredits += payment.fromStarting;
        } else {
            const auto payment = owner->payCredits(totalUpgradePrice / totalUpgradeGameTicks);
            upgradeProgress += payment.total;
            upgradeProgressFromStartingCredits += payment.fromStarting;
        }

        AgentSeat::buildingPaid(this, (upgradeProgress - seatUpgradeBefore).toDouble());
        if(upgradeProgress >= totalUpgradePrice) {
            upgrading = false;
            curUpgradeLev++;
            updateBuildList();

            upgradeProgress = 0;
            upgradeProgressFromStartingCredits = 0;
        }
    } else {
        updateProductionProgress();
    }

    return true;
}

void BuilderBase::removeBuiltItemFromProductionQueue() {
    clearProductionProgress();

    auto currentBuildItemIter = std::find_if(   buildList.begin(),
                                                buildList.end(),
                                                [&](BuildItem& buildItem) {
                                                    return ((buildItem.itemID == currentProducedItem) && (buildItem.num > 0));
                                                });

    if(currentBuildItemIter != buildList.end()) {
        currentBuildItemIter->num--;
    }

    deployTimer = 0;
    if(!currentProductionQueue.empty()) {
        currentProductionQueue.pop_front();
    }
    produceNextAvailableItem();
    productionQueueChanged();
}

void BuilderBase::handleUpgradeClick() {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_UPGRADE, objectID));
}

void BuilderBase::handleProduceItemClick(Uint32 itemID, bool multipleMode) {
    for(const BuildItem& buildItem : buildList) {
        if(buildItem.itemID == itemID) {
            if(currentGame->limitedToOne(itemID) && (buildItem.num > 0 || owner->getNumItems(itemID) > 0)) {
                soundPlayer->playSound(Sound_InvalidAction);
                return;
            }
        }
    }

    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_PRODUCEITEM, objectID, itemID, (Uint32) multipleMode));
}

void BuilderBase::handleCancelItemClick(Uint32 itemID, bool multipleMode) {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_CANCELITEM, objectID, itemID, (Uint32) multipleMode));
}

void BuilderBase::handleSetOnHoldClick(bool OnHold) {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_SETONHOLD, objectID, (Uint32) OnHold));
}

void BuilderBase::handleSetRepeatClick(Uint32 itemID, bool enabled) {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_BUILDER_SETREPEAT, objectID, itemID, (Uint32) enabled));
}
void BuilderBase::doSetDeployPosition(int xPos, int yPos) {
    StructureBase::doSetDeployPosition(xPos, yPos);
    if(!currentGameMap->tileExists(xPos, yPos)) return;
    auto& authority = currentGame->getQuantBotMissionAuthority();
    rallyOrigin = authority.productionOrigin(*currentGame, *this);
    // Unknown is an explicit event too: it must override an earlier bot rally.
    hasRallyOrigin = true;
    authority.productionChanged(*this, rallyOrigin.issuer != QuantBotMissionAuthority::UnknownIssuer);
}

void BuilderBase::noteProductionOrder() {
    auto& authority = currentGame->getQuantBotMissionAuthority();
    auto& order = currentProductionQueue.back();
    order.origin = authority.productionOrigin(*currentGame, *this);
    authority.productionChanged(*this, order.origin.issuer != QuantBotMissionAuthority::UnknownIssuer);
}

void BuilderBase::productionQueueChanged() {
    currentGame->getQuantBotMissionAuthority().productionChanged(*this);
}


bool BuilderBase::supportsRepeat(Uint32 itemID) const {
    return ProductionRepeat::itemSupportsRepeat(static_cast<int>(this->itemID), static_cast<int>(itemID))
        && isAvailableToBuild(itemID);
}

void BuilderBase::doSetRepeat(Uint32 itemID, bool enabled) {
    if(!enabled) {
        repeatItems.set(itemID, false);
        repeatOrigins.erase(itemID);
        productionQueueChanged();
        return;
    }
    if(!supportsRepeat(itemID)) {
        return;
    }
    repeatItems.set(itemID, true);
    auto& authority = currentGame->getQuantBotMissionAuthority();
    const auto origin = authority.productionOrigin(*currentGame, *this);
    if(origin.issuer == QuantBotMissionAuthority::UnknownIssuer) repeatOrigins.erase(itemID);
    else repeatOrigins[itemID] = origin;
    authority.productionChanged(*this, origin.issuer != QuantBotMissionAuthority::UnknownIssuer);
    const BuildItem* pBuildItem = getBuildItem(itemID);
    if(pBuildItem != nullptr && pBuildItem->num == 0) {
        doProduceItem(itemID, false);
    }
}


bool BuilderBase::doUpgrade() {
    if(!canStartUpgrade()) return false;
    upgrading = true;
    upgradeProgress = 0;
    upgradeProgressFromStartingCredits = 0;
    return true;
}

void BuilderBase::doProduceItem(Uint32 itemID, bool multipleMode) {
    if ((itemID == Structure_Slab1 || itemID == Structure_Slab4)
        && !currentGame->getGameInitSettings().getGameOptions().concreteRequired) return;
    for(BuildItem& buildItem : buildList) {
        if(buildItem.itemID == itemID) {
            for(int i = 0; i < (multipleMode ? 5 : 1); i++) {
                if(currentGame->limitedToOne(itemID) && (buildItem.num > 0 || owner->getNumItems(itemID) > 0)) {
                    return;
                }

                buildItem.num++;
                currentProductionQueue.emplace_back(itemID, buildItem.price );
                noteProductionOrder();
                if(const int men = currentGame->menPerOrder(itemID); men > 0) {
                    // docs/infantry-squads.md: every foot-soldier order, the price paid and whether this
                    // builder offered the three-man squad at the time (the SquadOrders assertions read it).
                    const Uint32 squad = DuneCity::InfantrySquad::squadOf(itemID);
                    const Uint32 squadOffer = squad != ItemID_Invalid ? squad
                        : (DuneCity::InfantrySquad::threeManSquad(itemID) ? itemID : ItemID_Invalid);
                    const bool squadOffered = squadOffer != ItemID_Invalid && isAvailableToBuild(squadOffer);
                    SDL_Log("INFANTRY_ORDER: house=%d builder=%u builder_item=%u item=%u men=%d price=%d squad_offered=%d ai=%d cycle=%u",
                        owner->getHouseID(), getObjectID(), getItemID(), itemID, men, int(buildItem.price),
                        squadOffered ? 1 : 0, owner->isAI() ? 1 : 0, currentGame->getGameCycleCount());
                }
                if(currentProducedItem == ItemID_Invalid) {
                    clearProductionProgress();
                    currentProducedItem = itemID;
                }

                if(pLocalHouse == getOwner()) {
                    pLocalPlayer->onProduceItem(itemID);
                }
            }
            break;
        }
    }
}

void BuilderBase::doCancelItem(Uint32 itemID, bool multipleMode) {
    // Cancelling an item also ends its repeat; otherwise the loop would refill it.
    repeatItems.set(itemID, false);
    repeatOrigins.erase(itemID);
    productionQueueChanged();
    for(BuildItem& buildItem : buildList) {
        if(buildItem.itemID == itemID) {
            for(int i = 0; i < (multipleMode ? 5 : 1); i++) {
                if(buildItem.num > 0) {
                    buildItem.num--;

                    bool bCancelCurrentItem = (itemID == currentProducedItem);

                    auto queueItemIter = std::find_if(  currentProductionQueue.rbegin(),
                                                        currentProductionQueue.rend(),
                                                        [&](ProductionQueueItem& queueItem) {
                                                            return (queueItem.itemID == itemID);
                                                        });

                    if(queueItemIter != currentProductionQueue.rend()) {
                        if(buildItem.num == 0 && bCancelCurrentItem) {
                            refundProductionProgress();
                        } else {
                            bCancelCurrentItem = false;
                        }
                        currentProductionQueue.erase(std::next(queueItemIter).base());
                        productionQueueChanged();
                    }

                    if(bCancelCurrentItem) {
                        deployTimer = 0;
                        produceNextAvailableItem();
                    }
                }
            }
            break;
        }
    }
}
