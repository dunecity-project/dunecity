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

#ifndef HOUSE_H
#define HOUSE_H

#include <players/CombatReward.h>
#include <players/DeviationReward.h>
#include <players/QuantBotAirDefencePolicy.h>
#include <players/QuantBotMissionAuthority.h>
namespace AITelemetry { class Record; }
class ObjectData;

#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <Definitions.h>
#include <DataTypes.h>
#include <SpiceIncome.h>
#include <AITeamInfo.h>
#include <data.h>
#include <Choam.h>
#include <mod/RadarResearch.h>

#include <players/Player.h>

#include <memory>
#include <unordered_map>

// forward declarations
class UnitBase;
class StructureBase;
class ObjectBase;
class HumanPlayer;

class House
{
public:
    House(int newHouse, int newCredits, int maxUnits, int maxHarvesters, Uint8 teamID = 0, int quota = 0);
    explicit House(InputStream& stream);
    void init();
    virtual ~House();
    virtual void save(OutputStream& stream) const;

    void addPlayer(std::unique_ptr<Player> newPlayer);
    void configureNetworkPlayers(const std::vector<std::pair<std::string, std::string>>& desired);
    void configureCoopPlayers(const std::vector<std::pair<std::string, std::string>>& desired);
    void configureCampaignCoopPlayers(const std::vector<std::pair<std::string, std::string>>& desired);

    inline int getHouseID() const { return houseID; }
    /// The match technology when Research Lab is off; otherwise this house's researched level.
    int getTechLevel() const;
    bool isTechResearchActive() const { return techResearchTarget != 0; }
    int getTechResearchTarget() const { return techResearchTarget; }
    int getTechResearchRemaining() const { return techResearchRemaining; }
    Uint32 getTechResearchLabID() const { return techResearchLabID; }
    /// Captured terms of the active study; all amounts are zero while idle.
    bool isTechResearchInstallment() const { return techResearchInstallment; }
    int getTechResearchTotalCost() const { return techResearchTotalCost; } ///< whole credits
    int getTechResearchTotalCycles() const { return techResearchTotalCycles; }
    FixPoint getTechResearchPaid() const { return techResearchPaid; } ///< exact 32.32 credits
    bool isTechResearchPaused() const;
    int getTechResearchCost() const;
    int techResearchCycles(int target) const;
    bool canStartTechResearch(Uint32 labObjectID) const;
    bool startTechResearch(Uint32 labObjectID);
    /// Losing the particular lab doing the work cancels it without a refund.
    void cancelTechResearch(Uint32 labObjectID);
    /// Ownership stays on the runtime house; co-op duplicates retain their chosen faction rules.
    int getFactionID() const;
    static int factionForRuntimeHouse(int runtimeHouse);
    inline int getTeamID() const { return teamID; }
    /// The non-player owner of sandworms and crime troopers (see HOUSE_NATIVES).
    inline bool isNatives() const { return houseID == HOUSE_NATIVES; }

    inline bool isAI() const { return ai; }
    // The live value can differ from the controller-list load default after promotion.
    void restoreObserverAI(bool enabled) { ai = enabled; }
    bool isAutoRepairEnabled() const { return autoRepairEnabled; }
    void setAutoRepairEnabled(bool enabled) { autoRepairEnabled = enabled; }
    /// The sidebar's "Auto upgrade" switch (CMD_HOUSE_AUTO_UPGRADE): updateAutoUpgrades.
    bool isAutoUpgradeEnabled() const { return autoUpgradeEnabled; }
    void setAutoUpgradeEnabled(bool enabled) { autoUpgradeEnabled = enabled; }
    /// The Repair Yard side panel's "Return units" switch (CMD_HOUSE_REPAIR_RETURN). On: a free
    /// Carryall flies a repaired unit back to where it was picked up (a unit that drove in goes
    /// back to the spot it guarded). Off: the yard releases it beside itself. One switch for the
    /// whole house, because a unit takes whichever yard is free, not one the player chose. It
    /// only matters where the match rule Manual Carryall Drops allows the flight at all.
    bool isRepairReturnEnabled() const { return repairReturnEnabled; }
    void setRepairReturnEnabled(bool enabled) { repairReturnEnabled = enabled; }
    /// The Construction Yard side panel's "Concrete first" switch (CMD_HOUSE_CONCRETE_FIRST). On:
    /// with concrete required, each building the house plans gets the concrete slabs its plot
    /// still lacks planned right before it, so it is placed at full health. Off: it is planned
    /// alone. One switch for the house, because its plans run through all of its yards.
    bool isConcreteFirstEnabled() const { return concreteFirstEnabled; }
    void setConcreteFirstEnabled(bool enabled) { concreteFirstEnabled = enabled; }
    /// Bombs of enemy city airplanes on this house's buildings, and the Rocket Turrets its
    /// QuantBot ordered in answer (AirRaidTurrets, QuantBotAirDefencePolicy.h). Deterministic
    /// simulation state: the bomb's impact writes the hits (Bullet.cpp), QuantBot the orders.
    const QuantBotAirDefencePolicy::RaidRecord& getAirRaid() const { return airRaid; }
    void noteBombHit(int x, int y, Uint32 cycle) { airRaid.noteHit(x, y, cycle); }
    void noteAirRaidTurretOrdered(Uint32 cycle) { airRaid.noteTurretOrdered(cycle); }
    /// Team 0 (anonymous houses) and the Natives house never die: neither is a side of the match.
    bool isAlive() const;

    inline bool hasCarryalls() const { return (numItem[Unit_Carryall] + numItem[Unit_ChemicalCarryall] > 0); }
    inline bool hasBarracks() const { return (numItem[Structure_Barracks] > 0); }
    inline bool hasIX() const { return (numItem[Structure_IX] > 0); }
    inline bool hasLightFactory() const { return (numItem[Structure_LightFactory] > 0); }
    inline bool hasHeavyFactory() const { return (numItem[Structure_HeavyFactory] > 0); }
    bool hasRefinery() const;
    inline bool hasRepairYard() const { return (numItem[Structure_RepairYard] > 0); }
    inline bool hasStarPort() const { return (numItem[Structure_StarPort] > 0); }
    inline bool hasLoveFactory() const { return (numItem[Structure_LoveFactory] > 0); }
    inline bool hasWindTrap() const { return (numItem[Structure_WindTrap] > 0); }
    inline bool hasSandworm() const { return (numItem[Unit_Sandworm] > 0); }
    inline bool hasRadar() const { return (numItem[Structure_Radar] > 0); }

    // Radar always needs its full power allocation, even when other
    // production is allowed to operate without power (vanilla rules).
    inline bool hasRadarOn() const { return hasRadar() && producedPower >= powerRequirement; }
    bool isPowerRequired() const;
    bool hasPower() const;

    inline int getNumStructures() const { return numStructures; };
    inline int getNumUnits() const { return numUnits; };
    int getNumHarvesters() const;
    inline int getNumItems(int itemID) const { return (isStructure(itemID) || isUnit(itemID)) ? numItem[itemID] : 0; };

    inline int getCapacity() const { return capacity; }

    inline int getProducedPower() const { return producedPower; }
    void setProducedPower(int newPower);
    inline int getPowerRequirement() const { return powerRequirement; }

    /// Apply a runtime adjustment to the power requirement pool. Use this
    /// for state that isn't captured by the static ObjectData.power field —
    /// e.g. city zones whose draw scales with density.
    inline void adjustPowerRequirement(int delta) { powerRequirement += delta; }

    inline int getBuiltValue() const { return unitBuiltValue + structureBuiltValue; }
    inline int getUnitBuiltValue() const { return unitBuiltValue; }
    inline int getMilitaryValue() const { return militaryValue; }
    inline int getKillValue() const { return killValue; }
    inline int getLossValue() const { return lossValue; }
    inline int getStructureBuiltValue() const { return structureBuiltValue; }
    inline int getNumBuiltUnits() const { return numBuiltUnits; }
    inline int getNumBuiltStructures() const { return numBuiltStructures; }
    inline int getDestroyedValue() const { return destroyedValue; }
    inline int getNumDestroyedUnits() const { return numDestroyedUnits; }
    inline int getNumDestroyedStructures() const { return numDestroyedStructures; }
    inline int getNumBuiltItems(int itemID) const { return numItemBuilt[itemID]; }
    inline int getNumKilledItems(int itemID) const { return numItemKills[itemID]; }
    inline int getNumLostItems(int itemID) const { return numItemLosses[itemID]; }
    inline Sint32 getNumItemDamageInflicted(int itemID) const { return numItemDamageInflicted[itemID]; }
    const CombatReward::Totals& getCombatReward(int itemID) const { return combatRewards[itemID]; }
    void addCombatReward(Uint32 itemID, const CombatReward::Totals& reward);
    /// Match log only: one UNIT_ECONOMY line per unit or structure type this house has built,
    /// lost or scored with (built, lost, price, the combat record's damage value and kills), to
    /// set what each type destroyed beside what it cost (tests/ai/unit-economy-report.py).
    void logUnitEconomy(const char* phase) const;
    /// Scale of the learning bonus for destroying one of this house's units of \a itemID,
    /// read from this house's own measured record with that type. O(1), no scan.
    int killBonusPermilleForOwnType(int itemID, int price) const;
    /**
        The single lookup both killing-blow paths use - the ordinary lethal hit and the
        commanded Devastator completion - so the two can never disagree about one type.
        \a itemID and \a originalHouseID are the victim's natural type and natural owner,
        which is also how its price is keyed: a captured victim is therefore scored by the
        record of the house whose unit it really is, never by its captor's Deviator.
        Falls back to the flat baseline when that house or type cannot be resolved.
    */
    static int killBonusPermilleForVictim(int itemID, Sint32 originalHouseID, int price);
    AITelemetry::Record combatRewardStats(const ObjectData& objectData) const;
    /// Measured Deviator contribution totals. Deterministic simulation state, always maintained.
    const DeviationReward::HouseCounters& getDeviationCounters() const { return deviationCounters; }
    DeviationReward::HouseCounters& deviationCounters_() { return deviationCounters; }
    AITelemetry::Record deviationRewardStats() const;
    /**
        Clears the unit-mix learning ledger - rewards, raw damage and unit losses - so a
        pre-9849 save cannot mix the old flat conversion estimate and the old shooter-type
        attribution with measured contributions. Structure losses and general match
        statistics are preserved. See DeviationReward::migrateLegacyLedger().
    */
    void resetLearningLedgerForMeasuredScoring();
    inline FixPoint getHarvestedSpice() const { return harvestedSpice; }
    inline int getNumVisibleEnemyUnits() const { return numVisibleEnemyUnits; }
    inline int getNumVisibleFriendlyUnits() const { return numVisibleFriendlyUnits; }

    inline int getQuota() const { return quota; };
    int getMaxUnits() const;
    inline void setMaxUnits(int newMaxUnits) { maxUnits = newMaxUnits; }
    int getMaxHarvesters() const;

    inline void informContactWithEnemy() { bHadContactWithEnemy = true; };
    inline bool hadContactWithEnemy() const { return bHadContactWithEnemy; };
    inline void informDirectContactWithEnemy() { bHadDirectContactWithEnemy = true; };
    inline bool hadDirectContactWithEnemy() const { return bHadDirectContactWithEnemy; };
    
    // Original AI activation control (from Dune Dynasty)
    inline void activateAI() { isAIActive = true; };
    inline bool isAIActivated() const { return isAIActive; };
    inline void triggerFullScaleAttack() { doneFullScaleAttack = true; };
    inline bool hasTriggeredFullScaleAttack() const { return doneFullScaleAttack; };

    inline void informVisibleEnemyUnit() {
        numVisibleEnemyUnits++;
    }

    inline void informVisibleFriendlyUnit() {
        numVisibleFriendlyUnits++;
    }

    /**
        This function checks if the limit for ground units is already reached. Infantry units are only counted as 1/3.
        Sandworms (all the Natives') are no army: they never count, so a map full of worms does not
        stop city crime from raising its troopers.
        \return true, if the limit is already reached, false if building further ground units is allowed
    */
    bool isGroundUnitLimitReached() const;

    /**
        This function checks if the limit for infantry units is already reached. Infantry units are only counted as 1/3.
        \return true, if the limit is already reached, false if building further infantry units is allowed
    */
    bool isInfantryUnitLimitReached() const;

    /**
        This function checks if the limit for air units is already reached.
        \return true, if the limit is already reached, false if building further air units is allowed
    */
    bool isAirUnitLimitReached() const;

    /**
        Check the appropriate house limit for a specific unit type.
        \return true if creating itemID would exceed its unit category limit
    */
    bool isUnitLimitReached(int itemID) const;

    /**
        This function checks if the limit for harvesters is already reached.
        \return true, if the limit is already reached, false if building further harvesters is allowed
    */
    inline bool isHarvesterLimitReached() const {
        const int limit = getMaxHarvesters();
        if (limit == 0) return false;  // 0 = unlimited harvesters
        return getNumHarvesters() >= limit;
    }

    inline Choam& getChoam() { return choam; };
    inline const Choam& getChoam() const { return choam; };


    /// What a refinery pays this house per unit of spice a harvester delivers, relative to the
    /// original rate. Chosen per house row in the Custom Game lobby; 1 everywhere else.
    inline Uint32 getSpiceIncomeMultiplier() const { return spiceIncomeMultiplier; }
    /**
        Sets the delivery income factor. Refuses anything outside SpiceIncome's range instead of
        clamping: a factor that silently became 1 would make this house earn at a different rate
        than the peers it is playing against.
        \param  multiplier  the factor to use
    */
    void setSpiceIncomeMultiplier(Uint32 multiplier);

    inline FixPoint getStartingCredits() const { return startingCredits; }
    inline FixPoint getStoredCredits() const { return storedCredits; }
    inline FixPoint getCityCredits() const { return cityCredits; }
    inline FixPoint getCityTaxReceipts() const { return cityTaxReceipts; }
    static constexpr int MAX_GAME_CREDITS = 999999;
    /// Cap for the cumulative tax statistic. Far above any reachable mission
    /// total, but small enough that the 32.32 fixed-point total cannot overflow.
    static constexpr int MAX_CITY_TAX_RECEIPTS = 1000000000;
    inline int getCredits() const { return lround(storedCredits+startingCredits+cityCredits); }
    /// Credits the house earned this mission (refined spice plus city taxes).
    /// These share the refinery/silo storage and never exceed getCapacity().
    inline FixPoint getEarnedCredits() const { return storedCredits + cityCredits; }
    /// How much more earned income the house can still store right now.
    FixPoint getEarnedCreditRoom() const;
    void enforceCreditCapacity();
    FixPoint addCredits(FixPoint newCredits, bool wasRefined = false);
    void addCityCredits(FixPoint amount);
    void addCityTaxReceipts(FixPoint grossAmount);
    /// How a credit movement was funded or refunded. Starting cash is storage-exempt, so a
    /// refund has to know how much of the payment came from that pool: paying
    /// it back as earned income would either destroy it (no refinery yet) or
    /// launder exempt cash into the capacity-limited earned balance.
    struct CreditPayment {
        FixPoint total = 0;         ///< what was actually withdrawn or accepted
        FixPoint fromStarting = 0;  ///< the exempt starting-cash share of that transfer
    };
    /// Withdraw up to \a amount and report which pools paid for it.
    CreditPayment payCredits(FixPoint amount);
    /// Same debit order/accounting, including balances below one displayed credit.
    CreditPayment payCreditsExact(FixPoint amount);
    /// Refund \a newCredits, of which \a fromStartingCredits was originally
    /// paid out of starting cash and returns there. The rest is earned income
    /// and stays subject to storage capacity; the total never exceeds the
    /// absolute credit ceiling.
    CreditPayment returnCredits(FixPoint newCredits, FixPoint fromStartingCredits = 0);
    FixPoint takeCredits(FixPoint amount);
    void addUnstoredCredits(FixPoint amount);
    void recordBuildingSale(int refund);
    Uint32 getStructuresSold() const { return structuresSold; }
    Uint32 getSaleCredits() const { return saleCredits; }

    void printStat() const;

    void updateBuildLists();
    /// False only in a non-campaign city game with the `Starport Population` rule on while this
    /// house's displayed city population is below DuneCity::kStarportPopulation.
    bool meetsStarportPopulation() const;

    void update();
    bool hasRadarResearch(int kind) const;
    bool hasRadarSpecialization(HOUSETYPE identity) const;
    bool canStartRadarResearch(int kind) const;
    bool startRadarResearch(int kind);
    void updateRadarResearch();
    int radarUnitPrice(int item, int price) const;
    FixPoint radarSpeedFactor(int item) const;
    int radarSightBonus(int item) const;
    int radarWeaponRangeBonus(int item, int base) const;
    int radarAttackDamage(int item, int damage) const;
    int getRadarResearchActive() const { return radarResearch.active; }
    int getRadarResearchRemaining() const { return radarResearch.remaining; }
    void saveRadarResearch(OutputStream& stream) const;
    void loadRadarResearch(InputStream& stream);
    void saveAirRaid(OutputStream& stream) const;
    void loadAirRaid(InputStream& stream);

    void incrementUnits(int itemID, bool addMilitaryValue = true);
    /// A unit of this type is gone. LOST counts it in getNumLostItems(); a spent unit (a
    /// Saboteur that blew up its target) leaves the house without being a loss.
    void decrementUnits(int itemID, bool lost = true);
    void cancelCreatedUnit(int itemID);
    void incrementStructures(int itemID);
    /// CAPTURED: another house built it.
    void decrementStructures(int itemID, const Coord& location, bool recordLoss = true, bool captured = false);
    void transformStructure(int oldItemID, int newItemID);

    /**
        An object was hit by something or damaged somehow else.
        \param  pObject     the object that was damaged
        \param  damage      the damage taken
        \param  damagerID   the shooter of the bullet, rocket, etc. if known; NONE_ID otherwise
    */
    void noteDamageLocation(ObjectBase* pObject, int damage, Uint32 damagerID);

    void informWasBuilt(ObjectBase* pObject, bool produced = true);
    void informHasKilled(Uint32 itemID);
    void informHasDamaged(Uint32 itemID, Uint32 damage);

    void lose(bool bSilent = false);
    void win();

    void freeHarvester(int xPos, int yPos,
                       const QuantBotMissionAuthority::Origin& origin = QuantBotMissionAuthority::Origin());
    void freeHarvester(const Coord& coord) { freeHarvester(coord.x, coord.y); };
    StructureBase* placeStructure(Uint32 builderID, int itemID, int xPos, int yPos, bool byScenario = false, bool bForcePlacing = false, int productionHouseID = HOUSE_INVALID);
    /// A tile on the sand side of one of this house's planned Refineries, plans at except aside: its
    /// harvesters' way into the desert, which placeStructure keeps free of roads and of city frontage.
    bool plannedRefinerySandFrontage(int x, int y, std::initializer_list<Coord> except = {}) const;
    /// placeStructure's city rule for an AI house's Refinery at x,y while the city simulation runs: a
    /// tile beside it, off its own and the planned Refineries' sand sides, is road or free city ground
    /// (RefineryPlacement::cityFrontage). Every other item and house passes. ignoreUnits judges the
    /// ground as a planner does, units being transient traffic; replacing treats a plan there as gone.
    bool refineryKeepsCityFrontage(int itemID, int x, int y, bool ignoreUnits = false,
                                   Coord replacing = Coord::Invalid()) const;
    UnitBase* createUnit(int itemID, bool byScenario = false, int productionHouseID = HOUSE_INVALID);
    UnitBase* placeUnit(int itemID, int xPos, int yPos, bool byScenario = false);

    Coord getCenterOfMainBase() const;

    Coord getStrongestUnitPosition() const;

    const std::vector<AITeamInfo> getAITeams() const { return aiteams; };
    void addAITeam(AITeamBehavior aiTeamBehavior, AITeamType aiTeamType, int minUnits, int maxUnits) {
        aiteams.emplace_back(houseID, aiTeamBehavior, aiTeamType, minUnits, maxUnits);
    }

    const std::list<std::unique_ptr<Player> >& getPlayerList() const { return players; };

    /// Capture targets: a structure one of this house's units has as its Capture target, including
    /// on its way there. UnitBase::syncCaptureClaim keeps this as orders change; derived, not saved.
    void addCaptureClaim(Uint32 structureID) { ++captureClaims[structureID]; }
    void releaseCaptureClaim(Uint32 structureID);
    /// Does this house or an ally have \a target as a Capture target? Its turrets and garrisons then
    /// leave it to the capturer instead of auto-targeting it; units and explicit attack orders still may.
    bool spareForCapture(const ObjectBase* target) const;

protected:
    bool autoRepairEnabled = false;
    bool repairReturnEnabled = true;   ///< saved from SAVEGAMEVERSION_REPAIR_RETURN; on is the behaviour before it
    bool concreteFirstEnabled = true;  ///< saved from SAVEGAMEVERSION_CONCRETE_FIRST; an older save loads it on
    bool autoUpgradeEnabled = false;   ///< saved from SAVEGAMEVERSION_AUTO_UPGRADE; an older save loads it off
    QuantBotAirDefencePolicy::RaidRecord airRaid;   ///< saved from SAVEGAMEVERSION_AIR_RAID_RECORD; an older save has none
    void decrementHarvesters(int itemID);

    /**
        Books as much of \a amount as the refinery/silo storage can still hold.
        The rest is destroyed and reported as storage_lost; the caller adds the
        returned amount to whichever earned pool it belongs to. \a cityTax
        only selects the warning text shown to the local player.
    */
    FixPoint acceptEarnedCredits(FixPoint amount, bool cityTax = false);
    void enforceCreditCeiling();
    FixPoint nextTechResearchDue() const;
    void updateTechResearch();
    /// Once a second, with the Auto upgrade switch on: starts the next upgrade of the house's
    /// builders, cheapest first, while the credits cover it and what the running ones still cost.
    void updateAutoUpgrades();

    /// Tells the local player that storage is full, at most once every 5 seconds.
    /// \a cityTax names city tax income as what is lost instead of spice.
    void warnStorageFull(bool cityTax = false);

    std::list<std::unique_ptr<Player> > players;        ///< List of associated players that control this house

    bool    ai;             ///< Is this an ai player?

    Uint8   houseID;        ///< The house number
    Uint8   teamID;         ///< The team number

    int numStructures;          ///< How many structures does this player have?
    int numUnits;               ///< How many units does this player have?
    int numItem[Num_ItemID];    ///< This array contains the number of structures/units of a certain type this player has
    int numItemBuilt[Num_ItemID];  /// Number of items built by player
    int numItemKills[Num_ItemID]; /// Number of items killed by player
    int numItemLosses [Num_ItemID]; /// Number of items lost by player
    CombatReward::Totals combatRewards[Num_ItemID];
    Sint32 numItemDamageInflicted[Num_ItemID]; /// Amount of damage inflicted by a specific unit type owned by the player
    DeviationReward::HouseCounters deviationCounters; ///< measured Deviator contribution (SAVEGAMEVERSION 9849)
    radar::State radarResearch;
    int researchedTechLevel = 1;
    int techResearchTarget = 0;
    int techResearchRemaining = 0;
    Uint32 techResearchLabID = NONE_ID;
    bool techResearchInstallment = false;
    int techResearchTotalCost = 0;
    int techResearchTotalCycles = 0;
    FixPoint techResearchPaid = 0;
    bool starportPopulationMet = true; ///< last meetsStarportPopulation(); derived, not saved
    Uint32 structuresSold = 0;
    Uint32 saleCredits = 0;

    int capacity;             ///< Total spice capacity
    int producedPower;        ///< Power prodoced by this player
    int powerRequirement;     ///< How much power does this player use?

    FixPoint storedCredits;   ///< current number of credits that are stored in refineries/silos
    FixPoint startingCredits; ///< number of starting credits this player still has
    FixPoint cityCredits;     ///< spendable city tax income; counts towards a spice quota like stored spice
    FixPoint cityTaxReceipts; ///< cumulative gross city tax collected this mission (statistic only: never spent, never reduced by police costs or credit caps)
    /// Delivery income factor for this house (SAVEGAMEVERSION 9851). Part of the simulation:
    /// it is mixed into the state digest and read at every refinery payout.
    Uint32 spiceIncomeMultiplier;
    /// Next game cycle at which the "storage is full" ticker may repeat.
    /// Presentation only; it never influences the simulation.
    Uint32 nextStorageWarningCycle;
    int oldCredits;           ///< amount of credits in the last game cycle (used for playing the credits tick sound)

    int maxUnits;             ///< maximum number of units this house is allowed to build
    int maxHarvesters;        ///< maximum number of harvesters this house is allowed to build
    int quota;                ///< number of credits to win

    Choam   choam;            ///< the things that are deliverable at the starport

    std::vector<AITeamInfo> aiteams;    ///< the ai teams that were loaded from the map

    int powerUsageTimer;      ///< every N ticks you have to pay for your power usage

    bool bHadContactWithEnemy;      ///< did this house already have contact with an enemy (= tiles with enemy units were explored by this house or allied houses)
    bool bHadDirectContactWithEnemy;///< did this house already have direct contact with an enemy (= tiles with enemy units were explored by this house)
    
        // Original AI activation flags (from Dune Dynasty)
        // SAVE COMPATIBILITY NOTE: Adding these flags requires SAVEGAMEVERSION bump (9803).
        // Old saves will fail to load with clear error message. This is intentional for major AI replacement.
        bool isAIActive;                ///< AI is "awake" - activated when ground units make contact (mutual activation)
        bool doneFullScaleAttack;       ///< One-time all-in assault flag - prevents repeated full-scale attacks

    int numVisibleEnemyUnits;   ///< the number of enemy units visible; will be reset to 0 each cycle
    int numVisibleFriendlyUnits;///< the number of visible units from the same team; will be reset to 0 each cycle

    // statistic
    int unitBuiltValue;
    int structureBuiltValue;
    int militaryValue;
    int killValue;
    int lossValue;
    int numBuiltUnits;
    int numBuiltStructures;
    int destroyedValue;
    int numDestroyedUnits;
    int numDestroyedStructures;
    FixPoint harvestedSpice;

    std::unordered_map<Uint32, Uint32> captureClaims; ///< structure ID -> units holding it as Capture target
};

#endif // HOUSE_H
