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

#ifndef QuantBot_H
#define QuantBot_H

#include <players/Player.h>
#include <players/AIRole.h>
#include <players/CityPlanningPolicy.h>
#include <players/CityDistanceField.h>
#include <players/CityServiceInvestmentPolicy.h>
#include <players/CombatReward.h>
#include <players/GroundAccessPolicy.h>
#include <players/UnitMixPolicy.h>
#include <players/QuantBotColonisationPolicy.h>
#include <players/RockExpansionPolicy.h>
#include <players/QuantBotFoundationPolicy.h>
#include <units/MCV.h>
class Harvester;
class ZoneStructure;
namespace AgentSeat { class Access; }
#include <players/QuantBotConfig.h>
#include <players/QuantBotKnowledge.h>
#include <players/QuantBotCityCampaignPolicy.h>
#include <players/CampaignDifficultyPolicy.h>
#include <players/EasiestPolicy.h>
#include <players/ArmyPosturePolicy.h>
#include <players/BlobWavePolicy.h>
#include <players/ForceConcentrationPolicy.h>
#include <players/CombatPowerPolicy.h>
#include <players/FrontBatteryPolicy.h>
#include <players/QuantBotVanillaPolicy.h>
#include <players/QuantBotCoreDefencePolicy.h>
#include <players/QuantBotAirDefencePolicy.h>
#include <players/UnitMixPolicy.h>
#include <players/AIDecisionLog.h>
#include <dunecity/SpatialFields.h>
#include <dunecity/CityAircraftPolicy.h>
#include <dunecity/ParkTerrainPolicy.h>
#include <players/RedevelopmentPolicy.h>

#include <DataTypes.h>
#include <algorithm>
#include <iterator>
#include <limits>
#include <set>
#include <map>
#include <unordered_map>
#include <memory>
#include <array>
#include <optional>
#include <vector>
#include <list>
#include <structures/PlacementReservationPolicy.h>

#include <players/QuantBotBuildPolicy.h>

class QuantBot : public Player
{
public:
    enum class Difficulty {
        Easy = 0,
        Medium = 1,
        Hard = 2,
        Brutal = 3,
        Defend = 4
    };

    enum class GameMode {
        Custom = 4,
        Campaign = 5
    };

    QuantBot(House* associatedHouse, const std::string& playername, Difficulty difficulty, AIRole role = AIRole::Both);
    /// The Easiest class is Difficulty::Easy plus this mark (EasiestPolicy.h). PlayerFactory sets
    /// it for qBotEasiest when the player is created or loaded; the save keeps the class string.
    void setEasiest() { easiest = true; }
    bool isEasiest() const { return easiest; }
    QuantBot(InputStream& stream, House* associatedHouse);
    /// Tag: the stream holds a player saved by the retired Mentat AI (PlayerFactory's legacy table).
    struct RetiredMentatSave {};
    QuantBot(InputStream& stream, House* associatedHouse, RetiredMentatSave);
    void init();
    ~QuantBot();
    void save(OutputStream& stream) const override;
    /// save()'s variable-length tails newer than `version`, in stream order (0 writes them all).
    /// A block saved by that version is the current block without exactly these bytes.
    void saveTailsAfter(OutputStream& stream, Uint32 version) const;
    void saveObserverRuntime(OutputStream& stream) const;
    void loadObserverRuntime(InputStream& stream, bool hasKnowledgeProvenance = true);
    /// Read-only receipt from the last normal build pass; inspecting it never runs AI planning.
    const QuantBotVanillaPolicy::Observation& vanillaBoomObservation() const { return vanillaBoomReceipt; }
    bool isStorageOverflowRecovering() const { return storageOverflowRecovery; }

    void update() override;
    void onHumanUnitOrder(Uint32 id);
    /// Uses the existing human-order lease to distinguish AI orders in shared houses.
    bool managesAutonomousOrnithopter(const UnitBase* unit) const;
    /**
        Offensive air hunts are a Hard and Brutal behaviour. Every other
        autonomous difficulty may only answer an attack on
        something this house owns, plus a strike on an enemy base building with
        no observed anti-air over it. Keyed to the difficulty rather than the
        INI flag, so a settings copy cannot re-enable the restriction.
    */
    bool autonomousAircraftRaids() const;
    /**
        Is this candidate a legal target for one of our autonomous aircraft?
        Bounded lookups: the raid permission, what the air planner
        authorized for this hull on its last pass, and the candidate's own
        current target. Engine target searches, held targets and the shot
        itself all consult this, so the restriction cannot be bypassed.
    */
    bool authorizesAircraftTarget(const UnitBase* aircraft, const ObjectBase* candidate) const;
    /// Controller authority for autonomous launcher target searches.
    bool managesAutonomousLauncherHunt(const UnitBase* unit) const;
    /// Controller authority for autonomous rocket target searches: launchers and the
    /// Troopers that answer aircraft with their own shorter-range SmallRocket. Used
    /// only by the in-range aircraft candidate filter, which both need for the same
    /// out-of-range release, not by launcher spacing or wave tracking.
    bool managesAutonomousRocketHunt(const UnitBase* unit) const;
    /// AirliftReserve: is \a carrier one of the army's own Carryalls, and \a passenger not a
    /// manoeuvre's unit? Asked by the engine before a harvester, repair or stall lift books it.
    bool airliftReserves(const UnitBase* carrier, const GroundUnit* passenger) const;
    /// Shared by automatic repair and the AI reservation: an exhausted economy
    /// cannot finish this AI-owned repair. Explicit human and defence claims win.
    bool declinesUnfundedRepair(const UnitBase* unit) const;
    /// Called at actual repair-bay departure; replaces an unsafe return with the protected base rally.
    bool reconsiderRepairReturn(UnitBase* unit, Coord yard, bool carried);
    /// Observes the real cargo landing, not the chosen order.
    void noteRepairReturnLanding(const UnitBase* unit);
    void onScriptedReinforcement(const UnitBase* unit);
    /// Shared native boundaries reuse this exact switch and fog scope.
    bool honestEnemyKnowledgeActive() const;
    /// Read-only AI planning view. Native placement remains the execution authority.
    const QuantBot* planningOccupancy() const { return honestEnemyKnowledgeActive() ? this : nullptr; }
    bool planningHasStructure(const Tile* tile) const;
    bool planningHasGroundObject(const Tile* tile) const;
    bool planningHasCityZone(const Tile* tile) const;
    const ObjectBase* planningGroundObject(const Tile* tile) const;
    const ObjectBase* planningNonInfantryGroundObject(const Tile* tile) const;
    bool planningRefineryAt(const Tile* tile, Coord& at, Coord& size) const;
    bool planningOkayToPlaceStructure(int x, int y, int w, int h, bool tilesRequired,
        const House* house, bool ignoreUnits = false, int item = -1) const;
    /// Palace experiments are confined to original spice-bearing Custom maps.
    bool palaceExperimentScope() const;
    bool palaceWeaponDue(bool useKnowledge = true) const;
    struct PalaceGoal {
        Uint32 id = NONE_ID, item = 0;
        Coord location = Coord::Invalid(), size = Coord(1, 1);
        int64_t value = 0;
        Coord closestPoint(Coord from) const {
            return Coord(std::clamp(from.x, location.x, location.x + size.x - 1),
                         std::clamp(from.y, location.y, location.y + size.y - 1));
        }
    };
    /// Native human/Unknown/unclaimed spells explicitly retain the legacy live-value policy.
    PalaceGoal palaceValueTarget(bool useKnowledge = true) const;
    /// The Fremen Palace worm's orders each pass (src/players/QuantBotPalaceWorm.cpp).
    void managePalaceWorm(const class Sandworm* worm);
    /// Where the worm bursts for spice: near a refinery, most plain sand, away from enemies.
    Coord palaceWormBloomSite(const class Sandworm* worm) const;
    void finishTelemetry() override;
    void onCombatReward(Uint32 attacker, Uint32 target, const CombatReward::Totals& reward) override;
    /**
        Drops the cached unit-mix performance window when the House-side learning ledger is
        reset for measured Deviator scoring, so the two cannot disagree after a legacy load.
    */
    void resetLearningForMeasuredScoring();

    /// Observational data for the compact end-of-match metaserver summary.
    /// It is not saved or consulted by simulation decisions.
    const UnitMixPolicy::Mix& getLastUnitMixBps() const { return lastUnitMixBps; }
    /// The unit of each mix slot (UnitMixPolicy::kSlots order).
    static constexpr std::array<Uint32, UnitMixPolicy::kSlots> kMixItems = {Unit_Tank, Unit_SiegeTank,
        Unit_Launcher, Unit_Devastator, Unit_SonicTank, Unit_Deviator, Unit_Ornithopter, Unit_Trike,
        Unit_RaiderTrike, Unit_Quad};
    /// Units only the Razor and Tornie-family mods have. Each shares the mix slot of its Dune II relative
    /// (compositionSlot); mixItem() divides the slot between the types a house can build.
    static constexpr std::array<Uint32, 11> kMixVariants = {Unit_RangedTank, Unit_SlowTank, Unit_FlameTank,
        Unit_EliteSiegeTank, Unit_ChemicalSiegeTank, Unit_EliteLauncher, Unit_EliteOrnithopter, Unit_RocketTrike,
        Unit_SonicTrike, Unit_FlameQuad, Unit_RaiderQuad};

    /**
        Read-only record of the allocation the last production pass actually used: the
        same performance scores and the same intended army-value shares that produced
        lastUnitMixBps, taken at that pass. Purely observational - nothing in the
        simulation reads it, and a reader must never recompute learning from it.
        Slot order is the production mix order: Tank, Siege Tank, Launcher, Devastator,
        Sonic Tank, Deviator, Ornithopter, Trike, Raider Trike, Quad (UnitMixPolicy::kSlots).
    */
    struct AllocationSnapshot {
        struct Slot {
            Uint32 itemID = 0;       ///< Representative item of this mix slot.
            int64_t score = 0;       ///< UnitMixPolicy::performanceScore() as used.
            int targetBps = 0;       ///< Intended share of army value, basis points.
            bool allocated = false;  ///< Producible in that pass; otherwise no target exists.
        };
        std::array<Slot, UnitMixPolicy::kSlots> slots{};
        bool ready = false;          ///< A real production pass has filled this.
        Uint32 cycle = 0;            ///< Game cycle of that pass.
        bool learning = false;       ///< Scores came from the measured learning window.
        int militaryValue = 0;       ///< Army value the shares were measured against.
        /// Mobile anti-air share protected in that pass while a hostile wing was
        /// observed, in basis points; zero when no floor was in force.
        int antiAirFloorBps = 0;
        /// Aggregate infantry admission quota, separate from the unit-mix slots.
        int infantryQuotaBps = 0;
        /// Separate WOR (Trooper) and Barracks (Soldier) shares and explored scores used by planUnitMix.
        struct InfantryLine {
            Uint32 itemID = 0;
            int64_t score = 0;
            int targetBps = 0;
            bool allocated = false;
        };
        InfantryLine trooper{};
        InfantryLine soldier{};
        /// The unit types behind the slots, in slot order: one each in Dune II, several where a mod's units
        /// share a slot (kMixVariants). Not saved: empty from a load until the next production pass.
        struct Type {
            Uint32 itemID = 0;
            size_t slot = 0;
            int64_t score = 0;       ///< The type's own performance score.
            int shareBps = 0;        ///< Its part of the slot's share; the types of a slot add up to 10000.
            bool allocated = false;  ///< Producible in that pass.
        };
        std::vector<Type> types;
    };
    const AllocationSnapshot& getAllocationSnapshot() const { return allocationSnapshot; }
    /// The score a city airplane must reach to be bought, from the last build pass (0: no pass
    /// yet). Not saved: the next pass sets it again. The Stats window shows it.
    int64_t getCityPlaneBuyScore() const { return cityPlaneBuyScore; }
    std::string getDifficultyName() const;
    bool permitsPoliceReinforcement(int unitValue) const;
    /// True when the lobby selected an explicit "Maximum Number of Units Override"
    /// (0 = unlimited, positive = that many). -1 leaves the map/ObjectData default.
    bool hasExplicitUnitCountOverride() const;
    /// True when the lobby selected an explicit "Maximum Number of Harvesters Override"
    /// (0 = unlimited, positive = that many). It replaces the difficulty's own harvester limit.
    bool hasExplicitHarvesterOverride() const;
    /// Hard keeps its authored behaviour. Brutal only ignores the count ceiling while
    /// no explicit override exists; with one it honours the engine limit, which an
    /// override of 0 reports as unlimited anyway.
    bool ignoresUnitCountLimit() const;
    /// Brutal plus an explicit override plans against rolling headroom instead of the
    /// configured military value cap. Nothing else about the difficulty changes.
    bool overridesMilitaryValueCap() const;
    /// Effective planning budget for this build pass. Equals militaryValueLimit unless
    /// overridesMilitaryValueCap(), which never mutates the serialized field.
    int planningMilitaryBudget(int committedValue, int productionCash, int largestUnitValue) const;
    /// QuantBot Easiest (EasiestPolicy.h): this house plays a custom game / is a campaign
    /// opponent as the Easiest class. Always false for every other class.
    bool easiestCustom() const;
    bool easiestCampaign() const;
    /// The army value an Easiest house builds up to; 0 for every other class. Never changes the
    /// serialized militaryValueLimit.
    int easiestArmyCeiling() const;
    bool isAlliedWithHuman() const;
    int harvesterCountCeiling() const;
    /// The difficulty's configured harvester limit for this map's size class (HarvesterLimit*Map)
    /// in a custom game the house plays itself; 0 elsewhere and under an explicit Game Options
    /// override (no ceiling from the config).
    int configuredCustomHarvesterLimit() const;
    /// OpeningCombatBudget: reserve a small start's first full combat wave before growing the fleet
    /// and optional yard capacity. Uses saved start counts and the existing first-wave marker.
    bool openingCombatBudgetActive() const;
    /// CampaignCombatBudget: the human's Hard/Brutal partner funds its first wave before fleet growth.
    bool campaignCombatBudgetActive() const;
    int getCityPopulationLimit(int mapArea) const override;
    int campaignAllyHarvesterLimit() const;
    bool canAddRepairYard(int includingQueued) const;
    bool economicFleetRatioActive() const;
    /// The active fleet-ratio treatment: EconomicFleetRatios' configured values, or
    /// CityFleetRatios' fixed level when only that City switch is in scope.
    QuantBotBuildPolicy::FleetRatioLevel fleetRatioTreatment() const;
    /// CivWars rules only for two occupied opposing initial houses, never team games.
    /// Ordinary Research Lab matches remain unchanged; shared-house copilots do not add houses.
    bool civWarsRules() const;
    /// Lane geometry is authorised only by the generated map's canonical marker.
    bool isCivWarsMatch() const;
    AIRole getRole() const { return role; }
    /// The Builder role (formerly "AI Support"): builds and runs the economy, never commands the army.
    bool builderOnly() const { return role == AIRole::Builder; }
    /// The Fighter role: commands units, attacks and defends; never builds, produces or repairs.
    bool fighterOnly() const { return role == AIRole::Fighter; }
    /// Off (docs/ai-roles.md): its human partner switched it off in game. It issues no orders,
    /// builds nothing and imposes none of its difficulty's house rules until switched back on.
    bool switchedOff() const { return role == AIRole::Off; }
    /// HospitalInfantry on, the bot not switched off, and Hospital Care in a city game: its wounded
    /// infantry go to Hospitals (dunecity/HospitalCare.h).
    bool sendsInfantryToHospital() const;
    /// The in-game role switch (CMD_AI_SUPPORT_ROLE), run on every peer at the same cycle.
    /// Builder and Off stop the attack timer; a switch back to Both or Fighter restarts it the
    /// way a human-allied controller's timer starts. Queued production and given orders stay.
    void setRole(AIRole newRole);

    // Only opposing QuantBots in Dune City campaigns use this policy.
    QuantBotCityCampaignPolicy::Limits campaignCityLimits() const;
    bool campaignCityEconomy() const;
    bool campaignPermitsStructure(Uint32 itemID) const;
    bool campaignAllowsZone(int zonesIncludingQueued) const;
    bool campaignCanAddHarvester() const;
    /// Full campaign policy, plus Single mission/co-op when its hashed switch is on.
    bool campaignPolicyApplies() const;
    /// This bot serves the house whose [OBJECTIVES] goals decide the mission (cityObjectivePlanning).
    bool objectivePlanningActive() const;
    /// The goal's target when objectivePlanningActive() and the map sets it, else 0.
    int objectiveTarget(int goal) const;
    /// This house is hostile to the objective house and the map's FirstEnemyAttack has not passed.
    bool objectiveGracePeriod() const;
    /// A Custom Game (single or multiplayer), or the DuneCity campaign, whose missions are Custom
    /// city maps: QuantBot's Custom-only policy scopes apply to both.
    bool customRulesGame() const;
    int campaignHarvesterCeiling() const; // -1 outside policy; zero forbids new workers
    void doProduceItem(const BuilderBase* builder, Uint32 itemID, bool allowEmergencySingle = false) const;
    /// FogHonestSightings resources: fresh team sight or a shared snapshot at most five minutes old.
    /// Unknown (including outside the active scope) is distinct from a legitimately seen zero.
    std::optional<int> knownSpiceAmount(Coord at) const;

    void onObjectWasBuilt(const ObjectBase* pObject) override;
    void onDecrementStructures(int itemID, const Coord& location) override;
    void onDecrementUnits(int itemID) override;
    void onIncrementUnitKills(int itemID) override;
    void onHostileUnitKilled(Uint32 itemID, Uint32 originalHouseID) override;
    void onHostileStructureDestroyed(Uint32 itemID, Uint32 originalHouseID, Uint32 attackerID) override;
    void onDamage(const ObjectBase* pObject, int damage, Uint32 damagerID) override;

private:
    /// Reads the saved fields both stream constructors start with (difficulty to placeLocations).
    void loadSavedPrefix(InputStream& stream);


    struct OrnithopterStrikeTeam {
        int minMembers = 0;
        Uint32 targetId = 0;
        std::set<Uint32> memberIds;

        bool isActive() const {
            return targetId != 0 && !memberIds.empty();
        }

        void reset() {
            minMembers = 0;
            targetId = 0;
            memberIds.clear();
        }

        void setTarget(Uint32 newTargetId, int requiredMembers) {
            targetId = newTargetId;
            minMembers = requiredMembers;
        }
    };

    Difficulty difficulty;  ///< difficulty level
    bool easiest = false;   ///< the Easiest class: Difficulty::Easy plus EasiestPolicy.h (not serialized)
    GameMode  gameMode;     ///< game mode (custom or campaign)
    Sint32  buildTimer;     ///< When to build the next structure/unit
    Sint32  attackTimer;    ///< When to build the next structure/unit
    Sint32  retreatTimer;   ///< When you last retreated>

    int initialItemCount[Num_ItemID]{};
    // Negative until the first update, after scenario/save objects are loaded.
    // This sentinel also survives saving before a newly added partner updates.
    int initialMilitaryValue = -1;
    int militaryValueLimit = 0;
    int harvesterLimit = 4;
    int lastCalculatedSpice = 0;
    bool refreshSpiceEstimate();
    bool campaignAIAttackFlag = false;
    // Legacy squad fields retained for save compatibility; released on first update.
    Uint32 groundSquadPhase = 0, groundSquadStarted = 0, groundSquadNextControl = 0;
    Uint32 groundSquadInitialCount = 0, groundSquadObjective = NONE_ID, groundSquadObjectiveCycle = 0;
    Uint32 groundSquadProgressCycle = 0;
    Coord groundSquadProgressLocation = Coord::Invalid();
    UnitMixPolicy::PerformanceHistory performanceHistory;
    std::set<Uint32> groundSquad;
    std::map<Uint32, Uint32> manualUnitOrders, defenceAssignments;
    // Air difficulty policy, both transient: what the air planner authorized
    // for each of our aircraft on its last pass, and the hostile ids last seen
    // actually hitting a building or worker we own. Ordinary disk saves rebuild
    // plans; the supplemental observer checkpoint preserves these permissions
    // so a peer joining mid-sortie makes the same immediate targeting decisions.
    std::map<Uint32, Uint32> aircraftTargetAuthority;
    struct AssetContact { Uint32 cycle = 0; bool base = false; };
    std::map<Uint32, AssetContact> assetAttackerContacts;
    /// A contact that is itself attacking a live asset of ours, or hit one
    /// within the grace below. The grace is what stops a reload being read as
    /// the end of an attack.
    bool aircraftDefenceTarget(const ObjectBase* candidate, bool honest) const;
    static constexpr int kAircraftDefenceGraceMs = 3000;
    void launchGroundHunt();
    CampaignDifficultyPolicy::Wave campaignWave;
    std::set<Uint32> scriptedAssaults;
    bool isCampaignEnemy() const;
    QuantBotCityCampaignPolicy::Baseline campaignBaseline;
    std::set<Uint32> campaignOriginalStructures;
    bool campaignBaselineCaptured = false;
    bool campaignMapHasSpice = true;
    Uint32 campaignSpiceZeroSince = std::numeric_limits<Uint32>::max();
    void noteCampaignOriginalState(bool legacySave = false);
    int campaignIncomeForecastPerMinute() const;
    int campaignCommittedCount(Uint32 itemID) const;
    int campaignHarvesterTarget() const;
    bool campaignPostSpice() const;
    bool campaignAvailableToBuild(const BuilderBase* builder, Uint32 itemID) const;
    CampaignDifficultyPolicy::Profile campaignProfile() const;
    CampaignDifficultyPolicy::Pressure campaignPressure() const;
    bool campaignCanLaunch() const;
    int campaignRequiredArmy(int configuredThreshold) const;
    bool campaignCombatUnit(const UnitBase* unit) const;
    bool reserveDamagedUnitForRepair(const UnitBase* unit) const;
    bool campaignLocalContact(Uint32 targetID) const;
    bool campaignDefensiveContact(const UnitBase* unit, Uint32 targetID) const;
    bool campaignControlsUnit(const UnitBase* unit);
    bool scoutCampaignFront(const UnitBase* unit);
    void updateCampaignWave();
    void holdCampaignUnit(const UnitBase* unit);
    const ObjectBase* campaignObjective(const UnitBase* unit, int group) const;
    void releaseLegacyGroundSquad();
    std::map<Uint32,Uint32> defenceResponseCycles;
    bool humanControls(const UnitBase* unit) const;
    /// Who holds a unit's orders. Each claim keeps its own registry - human
    /// orders (manualUnitOrders), the repair reservation, defenceAssignments,
    /// customWave.members and the per-cycle colonistEscorts() and
    /// colonyGuardPosts() - and unitRole() is the one place controllers ask
    /// whether a unit holds one. Only the controller that grants a claim
    /// iterates, updates or releases its registry. Listed by authority, highest
    /// first; when a unit holds several of the claims asked for, unitRole()
    /// reports the first. The three defence roles are different readings of one
    /// defenceAssignments entry.
    enum class UnitRole : Uint8 {
        Human,       ///< A recent human order (humanControls()).
        Repair,      ///< Held back for the repair yard (reserveDamagedUnitForRepair()).
        BaseDefence, ///< Hunting an attacker of a building we own (baseDefenceAssignment()).
        LiveDefence, ///< Answering a live emergency or anti-air contact (activeDefenceAssignment()).
        Defence,     ///< Booked by base or air defence, live or not (a defenceAssignments entry).
        Wave,        ///< A member of the Custom Hard/Brutal offensive (customWave.members).
        Escort,      ///< Escorting a colonist (colonistEscorts()).
        ColonyGuard, ///< Holding a colony while recovery is active (colonyGuardPosts()).
        Free,
    };
    /// The claims a controller defers to.
    struct UnitRoles {
        constexpr UnitRoles(std::initializer_list<UnitRole> roles) {
            for (const UnitRole role : roles) bits |= 1u << static_cast<unsigned>(role);
        }
        constexpr bool contains(UnitRole role) const { return (bits >> static_cast<unsigned>(role)) & 1u; }
        unsigned bits = 0;
    };
    /// The highest-authority claim in \a among that \a unit holds, or Free.
    /// Only the claims in \a among are evaluated. Escorts and colony guards are
    /// derived on first use in each game cycle, so asking for them fixes them
    /// for the rest of that cycle: ask only for the claims a controller defers to.
    UnitRole unitRole(const UnitBase* unit, UnitRoles among) const;
    Coord squadRallyLocation = Coord::Invalid();
    Uint32 rallySelectedCycle = std::numeric_limits<Uint32>::max();
    Uint32 nonServiceConstructionOrders = 3; // Respond immediately to a new crime emergency.
    /// Required earned-income storage: trigger at 80%, continue until below 60% (save 9916).
    bool storageOverflowRecovery = false;
    Uint32 powerDemandSampleCycle = 0;
    Sint32 powerDemandSample = 0;
    Sint32 projectedPowerDemandGrowth = 0;
    /// RepairCapacityDemand's sustained local queue, saved from version 9885.
    Uint32 repairPressureYard = NONE_ID;
    Uint32 repairPressureSince = std::numeric_limits<Uint32>::max();
    Coord squadRetreatLocation = Coord::Invalid();
    AIRole role = AIRole::Both;
    Uint32 lastStatsLogCycle = 0;
    Uint32 lastPoliceBudgetReviewCycle = 0;
    Uint32 lastTelemetrySnapshotCycle = 0;
    Uint32 lastCityBuildingSnapshotCycle = 0;
    uint64_t telemetryState = 0; // Runtime only; never part of save/simulation state.
    UnitMixPolicy::Mix lastUnitMixBps{};
    /// Written once per production pass beside lastUnitMixBps, read only by the
    /// observational Stats UI and the supplemental observer runtime.
    AllocationSnapshot allocationSnapshot{};
    int64_t cityPlaneBuyScore = 0;
    // Diagnostic de-duplication only. These must never affect a game decision,
    // save, or lockstep state.
    std::map<Uint32, uint64_t> lastKiteTrace;
    std::map<Uint32, uint64_t> lastMcvTrace;
    std::map<Uint32, uint64_t> lastHarvesterSafetyTrace;
    std::map<Uint32, std::pair<uint64_t, Uint32>> lastHeavyAllocationTrace;
    std::map<Uint32, AITelemetry::Record> placementScoreDetails;
    std::map<Uint32, Uint32> lastEconomyTraceCycle;
    std::map<Uint32, uint64_t> zoneDecisionIds;
    std::map<Uint32, Uint32> lastZoneTraceCycle;
    uint64_t traceDecision(const std::string& event, AITelemetry::Record details) const;
    // Game-log throttle for "attack_deferred" only; diagnostic, never saved or hashed.
    mutable Uint32 campaignDeferralLogged = std::numeric_limits<Uint32>::max();

    Uint32 ixEligibleSinceCycle = std::numeric_limits<Uint32>::max();
    Uint32 palaceEligibleSinceCycle = std::numeric_limits<Uint32>::max();
    
    std::map<Uint32, int> idleHarvesterCounters; ///< Track idle time for each harvester (objectID -> cycle count)
    std::map<Uint32, int> harvesterMovingCounters; ///< Track continuous movement time (objectID -> cycle count)

    void scrambleUnitsAndDefend(const ObjectBase* pIntruder, bool clearingSpice = false,
                                const ObjectBase* protectedAsset = nullptr);
    bool defenceOrdersAllowed(const UnitBase* unit) const;
    const QuantBotKnowledge::Contact* defenceContact(Uint32 id) const;
    const ObjectBase* observedDefenceTarget(const QuantBotKnowledge::Contact& contact) const;
    const ObjectBase* threatenedDefenceAsset(const QuantBotKnowledge::Contact& contact, bool allied = false) const;
    bool localDefenceRequestActive(const UnitBase* unit) const;
    void scrambleKnownContact(Uint32 id, bool clearingSpice = false, const ObjectBase* protectedAsset = nullptr);
    void upkeepKnownDefence();
    Coord defenceSlot(const UnitBase* unit, Coord centre, int radius, std::set<int64_t>& reserved) const;
    static constexpr int kLocalDamageResponseMs = 30000;

    /// Aircraft attacking any building we own — the main base or an outlying
    /// colony — are answered by the units that can actually shoot them down.
    /// Runs on the ordinary checkAllUnits cadence, records its responders in
    /// the saved defenceAssignments map and adds no state of its own.
    void defendStructuresFromAircraft();
    /// Finish visible hostile aircraft after the last observed ground/building target is gone.
    /// Uses ordinary reachable ground movement and real anti-air weapons, never other roles.
    void huntResidualAircraft();
    /// May this unit be committed to shooting an aircraft down? Human orders,
    /// helper mode, workers, saboteurs and units needed at the repair yard are
    /// never taken; an ordinary ground skirmish or rally order is.
    bool availableAirDefender(const UnitBase* unit, const UnitBase* aircraft) const;
    /// Reachable ground near \a victim that \a unit can defend from.
    /// Search from this unit, respecting terrain and structures. Invalid when there
    /// is none: the tile the aircraft is flying over may be a mountain or a
    /// building, and is never an order for a ground unit.
    Coord findAntiAirFiringPosition(const UnitBase* unit, const ObjectBase* victim) const;
    /// Is this rescue still live — the aircraft still attacking something of
    /// ours, or still inside this defender's weapon range?
    bool airAttackContinues(const UnitBase* defender, Uint32 aircraftID) const;
    /// How far a defender will travel to reach an attacked building, and how
    /// many answer one aircraft. Both bound the work this pass can create.
    static constexpr int kAirRescueRadius = 40;
    static constexpr int kAirRescueDefenders = 3;
    /// How far an attack on one of our own buildings or workers pulls troops
    /// from. Scaled by the observed local threat between these bounds, so a
    /// raid stays a district response and a real assault reaches the army.
    static constexpr int kEmergencyBandMin = 12;
    static constexpr int kEmergencyBandMax = 40;
    /// JoinAllyWaves: how long after an allied QuantBot's wave left our ready troops still join it.
    static constexpr int kAllyWaveJoinMs = 30000;
    static int emergencyResponseRadius(int threatValue);

    /// Does this house answer a real attack on a building it owns with its whole
    /// ground army? Scoped exactly like the whole-army dispatch and the hunting
    /// launcher spacing - Custom Medium/Hard/Brutal, no campaign, no helper - and
    /// deliberately independent of the optional recovery policy.
    bool wholeArmyBaseDefence() const;
    /// Is this an autonomous Custom Medium/Hard/Brutal controller? No campaign, no
    /// support/helper house. The shared scope of the whole-army behaviours (one
    /// concentrated wave instead of Easy's standing raid share) and of the mobile
    /// anti-air floor (docs/ai-scenario-matrix.md, "Difficulty ladder").
    bool autonomousCustomArmy() const;
    /// Easy, and Custom Medium under MediumClassic 2 (Regression807, default off): the 1.0.807
    /// standing raid share whose uncommitted reserve stays at home.
    bool raidShareDifficulty() const;
    /// Does this house play a production strategy (QuantBotStrategy: the default Fixed:Tuned,Swarm
    /// mix and tempo)? Custom Hard and Brutal only: the strategies were tuned there, and Custom
    /// Medium keeps its learned mix and the configured wave readiness, so the strategy is one of
    /// Hard's real advantages over Medium (docs/ai-scenario-matrix.md, "Difficulty separation").
    bool playsStrategy() const;
    /// Count of hostile Ornithopters this house can actually see right now:
    /// alive, active and visible to our team. No fog cheating, and no sticky
    /// "was once attacked from the air" flag - the demand disappears with the
    /// aircraft. One bounded pass, used only where the unit mix is recomputed.
    int visibleHostileAircraft() const;
    /// Is \a contact right now shooting at a building we own? A live hostile
    /// attacker, our structure as its target, and inside weapon range of it. A dead,
    /// stopped, friendly or merely nearby enemy is not.
    bool attackingOwnedBuilding(const ObjectBase* contact) const;
    /// Was this unit scrambled to an attacked building and is it still on that
    /// job (walking there or fighting)? Such a unit is not scrambled again.
    bool baseDefenceAssignment(const UnitBase* unit) const;
    /// Custom Hard/Brutal answer to an attack on a building we own - the main
    /// base or an outlying colony, including an R/C/I zone. The free ground
    /// combat troops nearest to \a building, within the threat-scaled
    /// emergencyResponseRadius() band, are sent to it with a Hunt order, nearest
    /// first, until together with the troops already in that fight they outweigh
    /// the local threat (SimpleArmyPolicy::reinforcements). They walk there with
    /// UnitBase::doHuntToward, so Hunt overrides the move: they attack any enemy
    /// they meet on the way. A unit already under a forced order (a spacing
    /// step, a transit) is not moved, and a scrambled unit is not scrambled
    /// again until it has finished: not walking, not fighting, and no enemy left
    /// at its building. Human orders, repair runs, booked carryall pickups,
    /// workers, builders, transports and aircraft keep their units.
    void scrambleWholeArmyToDefend(const ObjectBase* intruder, const ObjectBase* building);
    /// VanillaCoreDefence (default off; docs/ai-play-styles.md): one refinery or combat factory
    /// of ours that the strongest single hostile team's live mobile army can reach. Threats are
    /// purchase price x health share of armed units within QuantBotCoreDefencePolicy's band.
    struct CoreDefenceCore {
        Uint32 id{NONE_ID};
        Coord at{Coord::Invalid()};          ///< The core's centre tile.
        Coord approach{Coord::Invalid()};    ///< That team's nearest contact of its larger arm.
        int groundThreat{}, airThreat{};
        int groundCover{}, airCover{};       ///< Live, powered and reserved turrets reaching the centre.
        Uint32 groundContact{NONE_ID}, airContact{NONE_ID};
    };
    /// Transient per-pass survey of the true simulation state; never saved or cached.
    struct CoreDefenceSurvey {
        bool active{};
        int ownValue{}, ownUnits{};          ///< Our live mobile ground army.
        std::vector<CoreDefenceCore> cores;  ///< Threatened cores only, strongest threat first.
    };
    /// A standing post: AREAGUARD plus a saved defenceAssignments entry naming the
    /// core itself. Scrambles, rescues and district responses replace it as before.
    bool vanillaCoreGuardAssignment(const UnitBase* unit) const;
    CoreDefenceSurvey surveyVanillaCoreDefence() const;
    void holdVanillaCoreDefence(const CoreDefenceSurvey& survey);
    /// How close to the attacked building a troop's own fight, or the enemy
    /// strength it faces, counts as this battle.
    static constexpr int kBaseScrambleContactTiles = 8;


    Coord findMcvPlaceLocation(const MCV* pMCV);
    /// A first yard needs shore only for an available, sustainable spice startup;
    /// existing processing or bankable tax income does not need another refinery.
    bool openingNeedsRefineryShore();
    /// \a yardOrigin is the MCV's actual deployment tile, not a centred footprint.
    bool openingRefineryReachable(Coord yardOrigin);
    bool openingRefineryAvailable(Uint32 item, int technology) const;
    struct SiteDanger;
    bool openingRefineryReachable(Coord yardOrigin, int technology, const SiteDanger* danger,
                                  const MCV* deployingMcv = nullptr);
    bool openingPairPreservesAccess(Coord yardOrigin, Uint32 refineryItem, Coord refineryOrigin);
    const UnitBase* stationaryOwnOriginBlocker(const MCV* mcv, Coord at) const;
    Coord findOpeningShoreLocation(const MCV* mcv, bool avoidBlockedOrigins);
    /// Buildable non-mountain rock tiles contiguous with a 2x2 yard footprint at \a at, capped at \a cap.
    int rockFormationBuildTiles(Coord at, int cap) const;
    /// Derived geometry only: no orders, safety verdicts or retry state are cached.
    struct OpeningShoreGeometry {
        const Map* map = nullptr;
        Uint32 revision = std::numeric_limits<Uint32>::max();
        int radius = -1;
        Coord sortedFrom = Coord::Invalid();
        std::vector<uint8_t> reachable;
        std::vector<int> flood;
        std::vector<std::pair<int, int64_t>> spiceRegions;
        std::vector<Coord> sites;
        std::vector<const StructureBase*> neighbours;
        DuneCity::BoxAnyField sand;
    } openingShoreGeometry;
    /// \a needsLocalSpace states that this MCV has already failed to find a
    /// site on the rock the base stands on. The core prerequisite below then
    /// cannot be satisfied where it stands, so it is waived for this query.
    Coord findRockExpansionSite(const MCV* mcv = nullptr, bool needsLocalSpace = false);
    /// Orders one undeployed MCV: keep its remembered site, drive there, deploy.
    void manageMcv(const MCV* pMCV);
    bool fieldExpansionActive() const;
    struct FieldExpansionPlan {
        Coord refinery = Coord::Invalid(), yard = Coord::Invalid(), guard = Coord::Invalid();
        int localSpice = 0, sharedSpice = 0, fieldSpice = 0;
    };
    FieldExpansionPlan surveyFieldExpansion(const MCV* mcv = nullptr);
    bool manageFieldExpansionMcv(const MCV* mcv);
    FieldExpansionPlan fieldExpansion;
    mutable std::optional<bool> fieldExpansionInitialSpice;
    /// A reachable 2x2 yard footprint on the rock formation the base already
    /// occupies, or invalid when this formation has no room left. \a current
    /// is the site this MCV is already driving at; it is kept while it stays
    /// reachable rock of ours.
    Coord findLocalDeploySite(const MCV* pMCV, Coord current = Coord::Invalid());
    /// Is this remembered site still a legal yard footprint for this MCV?
    /// Only permanent obstacles count, so passing traffic never rerolls it.
    bool mcvSiteUsable(const MCV* pMCV, Coord site) const;
    /// May this MCV turn into a yard where it stands right now?
    bool mcvMayDeployHere(const MCV* pMCV, bool expansion);
    /// mcvMayDeployHere() without MCV::canDeploy(): every rule but the footprint itself.
    bool mcvSiteRulesAllow(const MCV* pMCV, bool expansion);
    /// Step our own units off this MCV's yard footprint when they are all that
    /// stands in the way; true while that clearance is under way.
    bool clearMcvFootprint(const MCV* pMCV);
    /// Does this footprint share a rock formation with one of our structures?
    bool onOwnRockFormation(Coord site) const;
    /// AiRockExpansion: a 2x2 yard footprint at \a site lies at least CityExpansionPolicy::kOwnFormationGap tiles
    /// (chessboard) from every rock tile now in build range, as RockExpansionPolicy::choose() measures it.
    bool farFromBuildRange(Coord site) const;
    /// Sites remembered by our other, still undeployed MCVs.
    std::vector<Coord> otherMcvSites(const MCV* mcv) const;
    /// Has the base built out its own rock, so that further growth needs a new
    /// formation? Read from the last rock survey, never from a memory of an
    /// earlier one: clearing an enemy out restores the ground it denied us.
    bool baseBuiltOut() const;
    /// Should another MCV be bought to settle free rock? This is colonisation
    /// only: local production yards and replacing a lost yard are separate.
    /// \a mcvsIncludingQueued counts MCVs alive, paid for and queued, and
    /// \a yardLimit is the game-option ceiling (0 = none).
    bool colonisationMcvDue(int mcvsIncludingQueued, int yardLimit) const;
    /// Inputs shared by the colonist purchase and the per-MCV mission decision.
    QuantBotColonisationPolicy::Demand colonisationDemand(int mcvsIncludingQueued, int yardLimit) const;
    /// May a colonist set out for the surveyed new rock now? rockExpansionSite
    /// is where new rock lies; this adds the expansion defence gate and the
    /// colonists already lost on the way.
    bool colonySiteOpen() const;
    /// Is this MCV's job settling another formation rather than growing the
    /// base? A built-out base, or a formation already running its share of
    /// yards, sends it to a surveyed destination when one exists.
    /// \a byZoneRoom receives whether AiRockExpansion's reason alone sent it.
    bool colonyMissionDue(const MCV* pMCV, bool* byZoneRoom = nullptr) const;
    /// Our construction yards on the rock formation containing \a at.
    int yardsOnFormation(Coord at) const;
    /// Distinct rock formations holding at least one of our yards.
    int yardFormations() const;
    /// AiParallelYards and AiRockExpansion (default off; QuantBotColonisation.cpp, CityExpansionPolicy.h).
    bool parallelYardsEnabled() const;
    bool rockExpansionEnabled() const;
    /// Custom city game, no campaign or helper, a yard standing: where either switch may act.
    bool cityExpansionScope() const;
    /// Every yard busy, the soonest of them done more than CityExpansionPolicy::kBacklogSeconds away.
    bool yardBuildBacklog() const;
    /// MCV_DEPLOYED's counterpart for both switches: PARALLEL_YARDS and ROCK_EXPANSION deployed lines.
    void noteCityExpansionDeploy(Uint32 mcv, Coord site, bool homeFormation);
    /// ROCK_EXPANSION placed: a zone or Rocket Turret whose nearest yard is one AiRockExpansion founded.
    void noteColonyPlacement(Uint32 item, Coord location);
    struct CityExpansionState {
        /// AiRockExpansion's trigger, part of the observer checkpoint (protocol 219): the last zone-site
        /// survey found no legal site for any zone type the city wants, the zones counted at the last
        /// pass, when they last grew, and when the sites were last surveyed. A disk load restarts them.
        bool zoneRoomExhausted = false, noZoneSite = false;
        int zoneCount = -1;
        Uint32 zoneGrowthCycle = 0, zoneSurveyCycle = std::numeric_limits<Uint32>::max();
        /// Evidence for the logs only (not saved): the last pass's yard target before AiParallelYards,
        /// the MCVs AiRockExpansion sent (whether its reason alone sent them), and the yards they founded.
        int parallelBase = 0;
        Uint32 refusedMinute = 0;   ///< 1 + the minute of the last refused MCV logged
        std::map<Uint32, bool> colonists;
        struct Colony { Coord yard; bool own = false; };
        std::vector<Colony> colonies;
    } cityExpansion;
    Uint32 rockSurveyCycle = std::numeric_limits<Uint32>::max();
    Coord rockExpansionSite = Coord::Invalid();
    /// Diagnostics only (ROCK_EXPANSION gate line, not saved): the last base survey's free 2x2 rock sites by
    /// the rules that refused them, and whether its chosen site then failed the reserved-structure or
    /// ground-access check.
    RockExpansionPolicy::Rejects rockSurveyRejects;
    bool rockSurveyRefused = false;
    int availableBaseRock = 0;
    /// Building slots left on the base's own rock, and whether the placement
    /// search can still find room for another production building. Both are
    /// refreshed by the rock survey and are part of the observer checkpoint.
    int availableBaseFootprints = 0;
    int availableBaseFootprintsWide = -1;   ///< diagnostic: free 2x2 footprints in build range, up to 400 (ECONOMY_STATE)
    bool baseProductionRoomBlocked = false;
    Uint32 refineryQueueSince = std::numeric_limits<Uint32>::max();
    std::unordered_map<Uint32,Coord> mcvExpansionSites;
    std::unordered_map<Uint32,Uint32> mcvSurveyCycles;
    /// Local deploy search window, and the free rock wanted around a new yard.
    static constexpr int kMcvLocalRadius = 20;
    static constexpr int kMcvDeployRoom = 12;
    /// How far past the footprint clearMcvFootprint() looks for free ground.
    static constexpr int kMcvClearanceReach = 6;
    enum class PlacementPurpose : Uint32 { Ordinary = 0, CityBootstrap = Uint32{1} << 31 };
    static_assert(ItemID_LastID < (Uint32{1} << 31), "Placement-purpose bit must not overlap item IDs");
    static Uint32 placementCacheKey(Uint32 item, PlacementPurpose purpose = PlacementPurpose::Ordinary) {
        return item | static_cast<Uint32>(purpose);
    }
    Coord findPlaceLocation(Uint32 itemID, PlacementPurpose purpose = PlacementPurpose::Ordinary);
    void invalidatePlacementCache(Uint32 itemID);
    /// `clearedZones` are object ids this placement is about to demolish; their
    /// tiles count as passable, because by the time the building stands they
    /// are. Pass nothing for an ordinary placement.
    bool preservesGroundAccess(Uint32 item, Coord pos,
                               const std::vector<Uint32>* clearedZones = nullptr);
    void clearPlacementCache(bool geometryChanged = true, bool reuseForBuilder = false);
    Coord findRedevelopmentSite(Uint32 itemID);
    bool redevelopmentZones(Uint32 itemID, Coord pos, std::vector<Uint32>& zones) const;
    Coord findPlaceLocationSimple(Uint32 itemID);
    Coord findSlabPlaceLocation(Uint32 itemID);
    Coord findTurretPlaceLocation(Uint32 itemID);
    bool selectCityServiceInvestment(const BuilderBase* builder, int money, bool emergency,
                                    Uint32& item, Coord& site, bool landValueOnly = false, Uint32 requiredItem = NONE_ID);
    Coord findCityTurretPlaceLocation(Uint32 itemID, int* defenseScore = nullptr, int* amenityScore = nullptr,
                                      int* crimeBenefit = nullptr, int* crimeHotspot = nullptr);

    Coord findEffectiveTurretPlaceLocation(Uint32 itemID);
    /// A legal 1x1 emplacement within \a item's reach of \a core's centre, facing its approach
    /// and outside the live contacts' own reach where possible. One bounded window per call.
    Coord findVanillaCoreTurretPlaceLocation(Uint32 item, const CoreDefenceCore& core);
    Coord findThreatTurretPlaceLocation(Coord asset, Coord approach);
    Coord findCoveredDefencePlaceLocation(Uint32 item, Coord home);
    /// Site for an enemy-facing battery emplacement, in city mode as well as
    /// outside it. The ordinary city coverage planner keeps every other
    /// rocket-turret decision; see the definition for why the battery needs its
    /// own search rather than reusing a coverage score that has no front.
    Coord findFrontBatteryPlaceLocation();
    /// Last resort for an established city with no free legal ground left on
    /// the side the enemy comes from: a tile of an eligible own R/C/I lot,
    /// preferring lower displacement cost. Invalid - and no lot is
    /// ever touched - whenever findFrontBatteryPlaceLocation() has an answer,
    /// whenever the battery rule's own gates are shut, and outside Custom
    /// Hard/Brutal city mode. Choosing this site commits nothing: the lot is
    /// still standing when the order is accepted and is displaced only by
    /// commitBatteryClearance(), at the moment finished material is placed on
    /// it.
    ///
    /// With a valid `requiredSite` the same search becomes a re-validation of
    /// that one tile and returns it only if every rule still holds; this is
    /// how the commit re-applies the whole decision to the live map instead of
    /// keeping a second copy of its conditions.
    Coord findBatteryClearanceSite(Coord requiredSite = Coord::Invalid());
    /// The single own R/C/I lot an emplacement at `pos` would displace, or false
    /// if that tile is not a legal clearance candidate. Revalidates ownership,
    /// type, services, growth, occupancy, reservations and the local
    /// economic floor around `anchor`, so it is also the check made again
    /// immediately before the lot is demolished.
    /// Local R/C/I lot counts followed by their population/job totals.
    std::array<int,6> batteryZoneCounts(Coord anchor) const;
    bool batteryClearanceZones(Coord pos, std::vector<Uint32>& zones, Coord anchor,
                               const std::array<int,6>* localCounts = nullptr) const;
    /// Displace the lot under a reserved battery emplacement, at the moment the
    /// finished material that will stand on it is about to be placed. Returns
    /// true when a lot was demolished in this call; the caller then places the
    /// finished item on the ground it freed, in the same synchronous build
    /// call. Returns false - and touches nothing - in every other case,
    /// including when free ground has opened in the meantime, in which case the
    /// reservation is retargeted onto that free ground instead.
    bool commitBatteryClearance(const BuilderBase* builder, Uint32 itemToBePlaced,
                                std::list<Coord>& placeLocations, int spendable,
                                int economyReserve, int commitmentShortfall = 0,
                                bool* defer = nullptr);
    /// Lots displaced so far in this construction pass, across every yard.
    /// Reset by build(); bounds the work a single pass may do regardless of
    /// how many yards hold a clearance reservation. Derived, never serialised.
    int batteryClearancesThisPass = 0;
    /// Anchor a battery belongs to: the colony of the yard planning it, then the
    /// shelter cluster, then the house centre. Shared by the free-ground search
    /// and the clearance fallback so both face the same way.
    Coord batteryAnchor();
    /// Geometry a battery search needs once per pass rather than per candidate.
    struct BatteryGeometry {
        Coord anchor = Coord::Invalid();
        Coord forward = Coord(0, 0);
        std::vector<Coord> turrets;   ///< Standing and already reserved emplacements.
        int frontTurrets = 0;         ///< Of those, how many are on the enemy side.
        int localTurrets = 0;         ///< Of those, how many belong to this colony.
        int coverRadius = 1, clusterRadius = 2, frontAllowance = 0;
    };
    BatteryGeometry batteryGeometry(Coord anchor, Coord forward);
    /// Clearance site already chosen for this anchor in this build pass.
    /// Derived exactly like turretSiteCache: retired by clearPlacementCache()
    /// on any geometry change or planning-builder change, never serialised.
    std::optional<Coord> batteryClearanceCache;
    /// Planning builder the two caches below were filled for. Both are anchored
    /// on that yard's colony, so an unreserved yard must not inherit another
    /// unreserved yard's answer. Derived, never serialised.
    Uint32 turretSearchBuilder = NONE_ID;
    /// Non-city emplacement sites already chosen in this build pass, keyed by
    /// item. findTurretPlaceLocation is called as a validity probe by several
    /// rules and then once more for the real site, and the world does not change
    /// between those calls; a geometry change retires the entry in
    /// clearPlacementCache(). Derived state: never serialised, and it returns
    /// exactly what a repeated search would have returned.
    std::map<Uint32, Coord> turretSiteCache;
    // preferHunting=false returns the body at home instead of the attack
    // centroid, for troops that must not be dragged towards the front.
    Coord findSquadCenter(int houseID, bool preferHunting = true);
    Coord findBaseCentre(int houseID) const;
    Coord findBestDeathHandTarget(int enemyHouseID);
    const UnitBase* findLightRaiderTarget(const UnitBase* raider) const;
    const UnitBase* findThreateningTank(const UnitBase* raider) const;
    /// Re-derived each controller pass; enemy targets are value snapshots, never held pointers.
    /// An incomplete group stays in the ordinary home reserve until it fills.
    struct HarvesterRaidPlan {
        std::array<const UnitBase*, 4> members{};
        QuantBotKnowledge::Contact target;
        int count = 0, required = 0;
        bool contains(const UnitBase* unit) const {
            return target.id != NONE_ID && std::find(members.begin(), members.end(), unit) != members.end();
        }
        bool ready() const { return target.id != NONE_ID && count == required; }
        Coord targetPoint(Coord from) const {
            return Coord(std::clamp(from.x, target.location.x, target.location.x + target.size.x - 1),
                         std::clamp(from.y, target.location.y, target.location.y + target.size.y - 1));
        }
    };
    HarvesterRaidPlan planHarvesterRaid() const;
    /// SpiceBloomHarvest (docs/ai-scenario-matrix.md, "Spice bloom harvest"; default OFF): an
    /// autonomous Custom Medium/Hard/Brutal house outside human alliances, in Vanilla, DuneCity and
    /// its submods (Civilization Wars) alike.
    bool spiceBloomHarvestScope() const;
    /// The unit pass hook: on every fourth pass, at most one cheap idle ranged unit is sent to
    /// fire at a useful, unwasteful bloom on our side (players/QuantBotSpiceBloomPolicy.h).
    void updateSpiceBloomHarvest(const HarvesterRaidPlan& raid);
    /// One evaluation without the cadence; true when a shooter was ordered.
    bool orderSpiceBloomShot(const HarvesterRaidPlan& raid);
    /// An idle, freely available ranged ground unit whose projectile bursts a bloom.
    bool spiceBloomShooter(const UnitBase* unit, const HarvesterRaidPlan& raid) const;
    /// A held-home posture, a core building under attack or a live defence response.
    bool spiceBloomEmergency() const;
    /// Every bloom on the map, special ones as hazards only (fire never sets them off). Derived
    /// from the map on first use - blooms are only ever placed by the map, so a reloaded game
    /// rebuilds the same list - and pruned as they burst; never serialised.
    struct SpiceBloomSite { Coord at; bool special = false; bool wasteNoted = false; };
    std::vector<SpiceBloomSite> spiceBloomSites;
    bool spiceBloomSitesScanned = false;
    /// Runtime telemetry only: never consulted by a decision, never saved. Orders sent, and
    /// blooms held back by the waste rule (each counted once).
    struct SpiceBloomStats { Uint32 orders = 0, wasteful = 0; };
    SpiceBloomStats spiceBloomStats;
    double getProductionBuildingMultiplier(int itemID) const;
    // Runtime-only observations. Never consulted by tactical/production decisions.
    struct HarvesterStrikeMemberTrace { Uint32 id, item; int price; CombatReward::Totals reward; };
    struct HarvesterStrikeTrace {
        uint64_t id; Uint32 target, start, sampled, logged, lastVisible;
        Uint32 transitCycles = 0, engagementCycles = 0;
        bool targetKilledByStrike = false;
        std::vector<HarvesterStrikeMemberTrace> members;
    };
    std::vector<HarvesterStrikeTrace> harvesterStrikeTraces;
    void updateHarvesterStrikeTelemetry(bool final = false);
    Coord findSquadRallyLocation();
    /// Opening space only, kept apart from the harvesting rally above: the
    /// units a custom game starts with stand on the home rock the base needs
    /// for its buildings, so each takes one short step towards the enemy onto
    /// free sand. Units already off the rock are left alone, and a unit with no
    /// safe site within reach receives no opening order at all.
    void applyOpeningSpaceDispersal();
    /// Where the opening build-out happens: the base centre, or the starting
    /// MCV while no yard exists yet.
    Coord openingAnchor();
    /// Offset from \a anchor towards the nearest visible enemy, or towards the
    /// middle of the map while nothing hostile has been seen. Zero when there
    /// is no forward direction at all.
    Coord openingForwardOffset(Coord anchor) const;
    /// Is this unit still walking to, or holding, its opening site? Regrouping
    /// leaves those units alone until the bounded opening window ends.
    bool holdsOpeningPosition(const UnitBase* unit) const;
    /// Opening sites handed out at game start, and the cycle at which ordinary
    /// regrouping takes over again. Both decide orders — whether a unit is left
    /// standing where it was stepped to, or marched back onto the home rock —
    /// so both are part of the ordinary save from SAVEGAMEVERSION 9848 and of
    /// every network checkpoint taken during the opening window.
    std::unordered_map<Uint32,Coord> openingDispersal;
    Uint32 openingDispersalUntil = 0;
    static constexpr int kOpeningStepMin = 2;      ///< Off the rock, not a twitch.
    static constexpr int kOpeningStepMax = 6;      ///< Still inside the base pocket.
    static constexpr int kOpeningWormClearance = 8;
    static constexpr Uint32 kOpeningHoldMs = 90000;
    /// A custom game never starts with this many units; a larger count in a
    /// save is corruption, not an opening.
    static constexpr Uint32 kOpeningDispersalLimit = 4096;
    Coord findSquadRetreatLocation();
    void moveToOptimalSquadPosition(const UnitBase* pUnit, FixPoint squadRadius, int* orderBudget = nullptr);
    /// CampaignHelperRockHold: the least reach, in tiles around the base centre, searched for rock.
    static constexpr int kRockHoldReach = 6;
    /// True while CampaignHelperRockHold governs this idle support troop: \a recall asks about
    /// the sandworm call-back (levels 2 and 3), otherwise about the base-rock regroup (1 and 2).
    bool campaignRockHoldApplies(const UnitBase* unit, bool recall) const;
    /// Orders \a unit to a free rock tile around \a anchor unless it already holds one or is
    /// walking to one. \a forced also drops its current target. Returns whether it ordered a move.
    bool holdOnCampaignRock(const UnitBase* unit, Coord anchor, int radius, int* orderBudget, bool forced);
    /// Campaign helper tactics switches (CampaignHelperDefenceLeash, FrontPost, FocusFire,
    /// CounterAttack, SingleTarget; QuantBotConfig.h). Every caller tests its switch and
    /// campaignEconomySupport() first, so none of these runs while the switch is off.
    /// Tiles from \a at to the nearest live building this house owns (INT_MAX with none).
    int campaignHelperStructureDistance(Coord at) const;
    /// DefenceLeash: where a leashed troop walks back to - the front post when set, else the
    /// assembly anchor when that is inside the leash, else the base centre.
    Coord campaignHelperLeashAnchor() const;
    /// DefenceLeash: drops a chase beyond the leash and sends \a unit home. Returns whether it
    /// gave an order (one from \a orderBudget).
    bool campaignHelperLeash(const UnitBase* unit, int radius, int& orderBudget);
    /// FrontPost: rock or concrete beside the Repair Yard facing the enemy, or invalid.
    /// Computed once per game cycle; the cache is not game state and is never saved.
    Coord campaignHelperFrontPost() const;
    mutable Uint32 helperFrontPostCycle = std::numeric_limits<Uint32>::max();
    mutable Coord helperFrontPost = Coord::Invalid();
    /// FocusFire: 3 Deviator, 2 Sonic Tank, 1 Launcher, 0 anything else.
    static int campaignHelperPriorityRank(Uint32 itemID);
    /// FocusFire: the visible hostile priority unit ranked above \a aboveRank that \a unit can
    /// attack within its weapon range + 4 tiles: highest rank, lowest health, lowest object ID.
    const UnitBase* campaignHelperPriorityTarget(const UnitBase* unit, int aboveRank) const;
    /// True on the one AI pass per \a periodMs (rounded up to whole passes) on which \a unit
    /// may be re-ordered; derived from the game cycle and the object ID only.
    bool campaignHelperOrderSlot(const UnitBase* unit, int periodMs) const;
    /// CounterAttack: whether a beaten wave lets the helper launch below readiness now.
    bool campaignHelperCounterAttackReady(int militaryValue, int requiredMilitary) const;
    /// SingleTarget: the hostile house whose visible buildings (one at least reachable by
    /// \a unit when given) have the lowest health-weighted price total; -1 when none.
    int campaignHelperTargetHouse(const UnitBase* unit) const;
    /// SingleTarget: the nearest visible live building of \a house that \a unit can reach.
    const StructureBase* campaignHelperTargetStructure(const UnitBase* unit, int house) const;
    void kiteAwayFromThreat(const UnitBase* pUnit, const ObjectBase* pThreat, int desiredRange);
    void kiteAwayFromThreat(const UnitBase* unit, Coord threatLocation, Uint32 threatID, int desiredRange);

    // `emergencyOnBase` reports whether the reported attacker was hitting one of
    // our buildings rather than a worker in the field; a base emergency outranks
    // a remote rescue when aircraft choose between two live interceptions.
    bool tryLaunchOrnithopterStrike(const QuantBotConfig::DifficultySettings& diffSettings,
                                    const QuantBotConfig& config, const ObjectBase* emergencyAttacker = nullptr,
                                    bool emergencyOnBase = false);

    std::list<Coord> placeLocations;    ///< Where to place structures
    // Runtime-only plans; the legacy list above remains in the save layout.
    // After loading, each yard safely finds positions for its own queued items.
    std::map<Uint32, std::list<Coord>> builderPlaceLocations;
    struct PlannedStructure { Uint32 item; Coord location; };
    std::map<Uint32, PlannedStructure> reservedStructures;
    /// Every building the house has ordered on a site and not yet got standing: reservedStructures (an
    /// ordinary order's site, keyed by the yard that keeps it) and, while AiPlanBuilding plans, every plan
    /// the house's yards hold (keyed kPlannedPlot, never a yard: a yard planning again counts its own
    /// plans). Every coverage and need count reads this, never reservedStructures alone, so a planned,
    /// queued or building service counts as standing in every yard's decision (Stefan, 2026-11-29: "it
    /// seems to plan but not think about what is already being planned to be built so it builds 5 police
    /// in same spot").
    static constexpr Uint32 kPlannedPlot = NONE_ID - 1;
    using PlannedEntry = std::pair<const Uint32, PlannedStructure>;
    class PlannedStructures {
    public:
        class iterator {
        public:
            using iterator_category = std::forward_iterator_tag;
            using value_type = PlannedEntry;
            using difference_type = std::ptrdiff_t;
            using pointer = const PlannedEntry*;
            using reference = const PlannedEntry&;
            iterator(std::map<Uint32, PlannedStructure>::const_iterator site,
                     std::map<Uint32, PlannedStructure>::const_iterator sitesEnd, const PlannedEntry* plan)
                : site(site), sitesEnd(sitesEnd), plan(plan) {}
            reference operator*() const { return site != sitesEnd ? *site : *plan; }
            pointer operator->() const { return &**this; }
            iterator& operator++() { if (site != sitesEnd) ++site; else ++plan; return *this; }
            iterator operator++(int) { iterator old = *this; ++*this; return old; }
            bool operator==(const iterator& other) const { return site == other.site && plan == other.plan; }
            bool operator!=(const iterator& other) const { return !(*this == other); }
        private:
            std::map<Uint32, PlannedStructure>::const_iterator site, sitesEnd;
            const PlannedEntry* plan;
        };
        PlannedStructures(const std::map<Uint32, PlannedStructure>& sites, const std::vector<PlannedEntry>& planned)
            : sites(sites), planned(planned) {}
        iterator begin() const { return {sites.begin(), sites.end(), planned.data()}; }
        iterator end() const { return {sites.end(), sites.end(), planned.data() + planned.size()}; }
        size_t size() const { return sites.size() + planned.size(); }
    private:
        const std::map<Uint32, PlannedStructure>& sites;
        const std::vector<PlannedEntry>& planned;
    };
    PlannedStructures plannedStructures() const;
    // Recomputed every planning pass; zoning leaves two usable production plots.
    std::vector<PlannedStructure> cityProductionPlots;
    bool planningCityProductionPlots = false;
    struct RecentStructureLoss { Coord location; Coord size; Uint32 cycle; Uint32 item; };
    mutable std::vector<int> tacticalDanger, harvesterDanger, lossDanger;
    /// TacticalSafetyPolicy::enemyClearance(tacticalDanger): read through factoryClearance().
    /// refreshTacticalDanger() only marks it stale; the two map-sized passes run when a
    /// placement (or the save) reads it. tacticalDanger changes only in that refresh and
    /// in load, so the deferred value is the one the refresh would have computed.
    mutable std::vector<int> factoryEnemyClearance;
    mutable bool factoryEnemyClearanceStale = false;
    const std::vector<int>& factoryClearance() const;
    mutable std::vector<Coord> visibleEnemyBases;
    mutable std::vector<Uint32> visibleHarvestLaunchers;
    struct GroundTurretContact { Coord at; int value; int weaponRange; };
    // Refilled by the build's shared visible-unit survey before every use.
    // Transient scratch, not an inter-pass cache or supplemental save field.
    std::vector<GroundTurretContact> visibleGroundTurretThreats;
    mutable Uint32 dangerUpdated = std::numeric_limits<Uint32>::max();
    mutable bool dangerKnowledgeHonest = false;
    /// A finished building no safe site could take: the yard (builder ID) and the cycle it was
    /// first held for want of one. After kHeldThreatGrace the yard searches with
    /// placementToleratesThreat, so a base inside enemy turret range (Stefan's acantplace.dls:
    /// a Stadium held for 26 minutes, the yard building nothing else) is not stalled for good.
    /// Network checkpoint state (saveObserverRuntime); a disk load starts the wait again.
    std::map<Uint32, Uint32> heldWithoutSiteSince;
    static constexpr Uint32 kHeldThreatGrace = MILLI2CYCLES(60000);
    /// AiCancelStuckBuild (default off; Stefan, 2026-11-29: "if a building is stuck on waiting for too
    /// long, cancel it"): each yard (builder ID) whose finished building waits to be placed, with that
    /// item and the build pass that first saw it finished. Kept with the switch off as well, where it
    /// only dates the AI_STUCK_BUILD held line (`reported`); on, the building is cancelled and refunded
    /// once it has waited stuckBuildTimeout(). Network checkpoint state (saveObserverRuntime, protocol
    /// 213); a disk load starts every wait again, as it does heldWithoutSiteSince.
    struct StuckBuild { Uint32 item = 0; Uint32 since = 0; bool reported = false; };
    std::map<Uint32, StuckBuild> stuckBuilds;
    /// AiCancelStuckBuildSeconds in game cycles.
    Uint32 stuckBuildTimeout() const;
    /// Starts, keeps or ends the yard's wait in stuckBuilds for this pass (and drops yards we lost).
    void trackStuckBuild(const BuilderBase* yard);
    /// AiPlanBuilding (default off; Stefan, 2026-11-29: "AI should use the plan building feature for
    /// planning building placement like humans do" / "the AI should use planning mode for constructing
    /// buildings"): the house's own plans (engine reservations it made), by plot: the building, the yard
    /// holding it (Shared Yard Queue moves plans), the cycle it was planned, and since when it has been
    /// stale (0: it is not). Network checkpoint state (saveObserverRuntime, protocol 234); a disk load
    /// adopts an AI-only house's plans again, dated from the load, on every peer alike.
    struct PlanRecord { Uint32 item = 0; Uint32 yard = 0; Uint32 planned = 0; Uint32 staleSince = 0; };
    std::map<std::pair<int,int>, PlanRecord> plans;
    bool planBuildingActive() const;
    /// Every plot the house's yards hold planned (ConstructionYard::reservedFootprints), cached for
    /// the cycle; planBuilding() and managePlans() refresh it when they change a plan.
    const std::vector<PlacementReservation::Footprint>& housePlans() const;
    mutable std::vector<PlacementReservation::Footprint> housePlansCache;
    /// The same plans as buildings on their plots, for plannedStructures(). A plan whose plot failed
    /// (Retry Planned Placement off) is an ordinary finished building with no site, and is left out.
    mutable std::vector<PlannedEntry> housePlannedCache;
    mutable Uint32 housePlansCycle = std::numeric_limits<Uint32>::max();
    void refreshHousePlans() const;
    /// When each yard ordered the building it is producing (an ordinary order, not a plan): the
    /// order-to-placement time AI_PLACED reports (order_s). Log only; checkpointed with the plans.
    struct OrderedBuilding { Uint32 item = 0; Uint32 cycle = 0; };
    std::map<Uint32, OrderedBuilding> orderedBuildings;
    bool overlapsHousePlan(int x, int y, int width, int height) const;
    /// Set only around a held building's site search: threatened sites are accepted, least
    /// threatened first, and the search bypasses placementCache.
    bool placementToleratesThreat = false;
    /// Probe-only: the enemy spacing before protocol 141, as BuildUpToEnemy=false gives it.
    bool oldEnemySpacing = false;
    bool usesOldEnemySpacing() const { return oldEnemySpacing || !botConfig().force.buildUpToEnemy; }
    mutable Uint32 lastSafetyTrace = std::numeric_limits<Uint32>::max();
    struct HarvesterSafety { Uint32 nextCheck = 0, retreatUntil = 0; Coord lastLocation = Coord::Invalid(), plannedDestination = Coord::Invalid(); bool controlled = false; };
    mutable std::map<Uint32, HarvesterSafety> harvesterSafety;
    struct UnsafeField { Coord location; Uint32 cycle; };
    mutable std::vector<UnsafeField> unsafeFields;
    void refreshTacticalDanger() const;
    int dangerAt(Coord pos, Coord size = Coord(1, 1), bool losses = false) const;
    /// A building site's view of enemy fire (game rule, every AI; TacticalSafetyPolicy.h, "Rocket Turret
    /// range"). `danger` is tacticalDanger without observed enemy Rocket Turrets: tacticalDanger, except on
    /// the tiles a Rocket Turret's stamp covers now, where it is today's other attackers plus whatever
    /// tacticalDanger holds beyond today's stamps (a turret missing from a stale cache never cancels another
    /// attacker's fire). `rocketRange` counts, per tile, the observed enemy Rocket Turrets whose weapon range
    /// reaches it, measured as the turret measures a target; empty when none is observed.
    struct SiteDanger {
        std::vector<int> danger;
        std::vector<uint8_t> rocketRange;
        int w = 0;
        /// The most enemy Rocket Turrets reaching any tile of the footprint.
        int rocketCover(Coord pos, Coord size) const;
    };
    /// Null without a game. The last grids are reused while their exact inputs (every attacker's stamp,
    /// tacticalDanger, map size) are unchanged.
    std::shared_ptr<const SiteDanger> buildingSiteDanger() const;
    /// Derived state for buildingSiteDanger; never serialised.
    struct SiteDangerCache {
        struct Stamp {
            int x = 0, y = 0, radius = 0, range = 0;
            bool reachesRock = false, spared = false;
            bool operator==(const Stamp& o) const {
                return x == o.x && y == o.y && radius == o.radius && range == o.range
                    && reachesRock == o.reachesRock && spared == o.spared;
            }
        };
        std::vector<Stamp> stamps, scratch;
        std::vector<int> tactical;
        int w = 0, h = 0;
        std::shared_ptr<const SiteDanger> grid;
    };
    mutable SiteDangerCache siteDangerCache;
    /// Only the Rocket Turret range part of a SiteDanger (`danger` left empty): what the range rule reads,
    /// without the attacker-wide danger grid. Null without a game; reused while the observed enemy Rocket
    /// Turrets (tile and range) and the map size are unchanged.
    std::shared_ptr<const SiteDanger> rocketTurretCover() const;
    struct RocketCoverCache {
        std::vector<std::array<int, 3>> turrets, scratch;  ///< x, y, weapon range
        int w = 0, h = 0;
        std::shared_ptr<const SiteDanger> grid;
    };
    mutable RocketCoverCache rocketCoverCache;
    /// A building site's tactical danger: dangerAt for turrets, walls and Nuclear Plants, otherwise the most
    /// of @a siteDanger's danger (buildingSiteDanger(), or null to compute it) over the footprint.
    int siteDangerAt(Coord pos, Coord size, Uint32 item, const SiteDanger* siteDanger = nullptr) const;
    /// Stefan's Rocket Turret range rule (TacticalSafetyPolicy::rocketTurretRangeBans): true when @a item may
    /// not stand on this footprint: any building but a Rocket Turret within one enemy Rocket Turret's range,
    /// a Rocket Turret within two.
    bool rocketTurretRangeBans(Coord pos, Coord size, Uint32 item, const SiteDanger* siteDanger = nullptr) const;
    bool reactorClearance(Uint32 item, Coord pos) const;
    /// The footprints (x, y, w, h) a placement of @a item must keep reactor blast clearance from:
    /// for a reactor every own protected building, for a protected building every own reactor
    /// (standing or reserved by another builder); empty for anything else. reactorClearance()
    /// is clearsBlastSites() over this list; a placement search builds it once per search.
    std::vector<std::array<int, 4>> reactorBlastSites(Uint32 item) const;
    static bool clearsBlastSites(const std::vector<std::array<int, 4>>& sites, Coord pos, Coord size);
    int rearScore(Coord pos, Coord base) const;
    int recentFactoryLossCount() const;
    struct SpiceFieldCache;
    bool manageHarvesterSafety(const Harvester* harvester, SpiceFieldCache* spice = nullptr);
    // CityHarvestFieldChoice: true armed-threat stamps, derived only for this cycle.
    const std::vector<int>& cityHarvestTrueDanger();
    Uint32 cityHarvestDangerCycle = std::numeric_limits<Uint32>::max();
    std::vector<int> cityHarvestDanger;

    std::vector<RecentStructureLoss> recentStructureLosses;
    bool nearRecentStructureLoss(int x, int y, int width, int height) const;
    /// Total price of this house's military units: every unit type except
    /// carryalls, harvesters, MCVs and sandworms. Computed live at each use.
    int militaryUnitValue() const;
    /// InfantryCap (Stefan, 2026-11-29: "cap troopers at 25% of army"): the value of infantry orders
    /// the house may still place, so that all its infantry - garrisoned, fielded and in production -
    /// stays at most kInfantryCapPercent of its whole army military value (militaryUnitValue() plus
    /// military in production). INT_MAX with the switch off. Live, never cached or saved.
    int infantryCapRoom() const;
    /// The house's infantry value and whole army value under the InfantryCap measure.
    void infantryCapState(int64_t& infantry, int64_t& army) const;
    /// May BUILDER's order of ITEM be placed under InfantryCap? Always true for non-infantry or OFF.
    bool infantryCapAdmits(const BuilderBase* builder, Uint32 item) const;
    /// A Soldier, Infantry squad, Trooper, Troopers squad or Tornie infantry type.
    static bool infantryCapItem(Uint32 item);
    static constexpr int kInfantryCapPercent = 25;
    /// Infantry orders InfantryCap refused (match log only; not saved, no effect on play).
    mutable Uint64 infantryCapBlocks_ = 0;
    mutable Uint32 infantryCapLogCycle_ = std::numeric_limits<Uint32>::max();
    int initialRefineryBays() const;
    /// This house's owned-tile indicator, so Map::isWithinBuildRange() can be
    /// answered in O(1) instead of a 5x5 probe per tile.
    ///
    /// The field is a pure function of {tile owner == this house}, which changes
    /// only through Tile::setOwner() and tiles being constructed or loaded; all of
    /// them move Tile::ownerRevision(houseID). The field is therefore rebuilt only
    /// when that revision (or the map) differs from the one it was built at, and is
    /// otherwise exactly the field a fresh scan of all tiles would produce. The
    /// reference stays valid until ownership next changes. Derived state, never
    /// serialised.
    const DuneCity::BoxAnyField& anchorField() const;
    struct AnchorFieldCache {
        DuneCity::BoxAnyField field;
        Uint64 ownership = 0;
        const Map* map = nullptr;
        int width = 0, height = 0;
        bool valid = false;
        uint64_t builds = 0, hits = 0;
    };
    mutable AnchorFieldCache anchorFieldCache;

    /// Ordered spice-tile membership shared by the harvester candidate sweeps of
    /// ONE checkAllUnits() invocation. Holds tile hasSpice() membership, in the
    /// original y-then-x order, and per tile whether it is plain: neither mountain
    /// nor holding a ground object, so every unit's canPass() is true there and no
    /// per-harvester rule applies. Nothing in the pass moves objects onto tiles or
    /// changes terrain except an MCV deploy, which invalidates the cache. Everything
    /// that can change as earlier harvesters are ordered — peers, plannedDestination
    /// reservations, unsafeFields memory, danger, passability of occupied tiles and
    /// routes — is still evaluated per candidate, per harvester. Lives in a
    /// checkAllUnits() local and is passed down by pointer; other callers pass
    /// nothing and get a fresh scan.
    struct SpiceFieldCache {
        bool valid = false;
        bool surveyComplete = false;
        std::vector<Coord> tiles;
        std::vector<uint8_t> plain;   // parallel to tiles
        uint64_t builds = 0, hits = 0, invalidations = 0;
    };
    /// The house's oldest surviving construction yard: the main base anchor.
    Uint32 mainConstructionYardID() const;
    /// May a colonist set out at all: the core (heavy factory, high tech
    /// factory, repair yard) stands. Rocket cover is not required; the colony
    /// yard orders its own. \a needsLocalSpace waives the core exactly as a
    /// measured built-out base does, for a caller that has already established
    /// there is no usable site at home.
    bool expansionDefenceReady(bool needsLocalSpace = false) const;
    int expansionTurretsMissing(const StructureBase* yard, bool planned = true) const;
    /// The owner-invariant inputs of an expansion cover test: the main base
    /// anchor and the house's living rocket turrets, in structure-list order.
    /// Collected once so a reduction over every yard does not rewalk the
    /// structure list per candidate. Purely a hoist: the facts are exactly
    /// what expansionTurretsMissing() would have recomputed per call.
    struct ExpansionCoverFacts {
        Uint32 mainYardID = NONE_ID;
        int    turretRadius = 1;
        std::vector<Coord> turrets;
    };
    ExpansionCoverFacts collectExpansionCoverFacts() const;
    int expansionTurretsMissing(const StructureBase* yard, bool planned,
                               const ExpansionCoverFacts& facts) const;
    /// Is this construction yard (or planned yard, NONE_ID) an expansion
    /// outside the main base rather than the base's own anchor?
    static bool isExpansionYard(Uint32 item, Uint32 objectID, Uint32 mainYardID);
    /// Construction yards lost within \a radius tiles in the retained history.
    int lostYardsNear(int x, int y, int radius) const;
    /// A site that already swallowed this many yards is not expanded onto
    /// again while the loss is still remembered.
    static constexpr int kRepeatedYardLossLimit = 2;
    static constexpr int kRepeatedYardLossRadius = 6;
    /// Colonists that died on the way to another formation, remembered in the
    /// retained loss history beside lost yards. kRepeatedYardLossLimit of them
    /// suspend colonisation until the history ages out, so MCVs are not fed
    /// one by one to an enemy holding the route.
    int colonistsLost() const;
    /// Remembers undeployed MCVs that vanished on a trip to another formation.
    void recordLostColonists();
    Uint32 planningBuilder = NONE_ID;
    bool overlapsReservedStructure(int x, int y, int width, int height) const;
    // ---- The footprint rule (docs/formations.md "Planned sites and the army") --------------
    // This house's own ground units are traffic on a site it plans, not an obstacle: the site
    // is chosen as if they were not there, they are asked off it (the pre-placement queue's
    // idle-unit rule) and the finished building waits for them while they leave. Another
    // house's unit, a structure, or an own unit that was ordered away and cannot leave still
    // blocks the site.
    /// An own unit standing here is in the way for good: unresponsive, or ordered away and stuck.
    bool ownUnitCannotLeave(const UnitBase* unit) const;
    /// A mountain, a structure, another house's unit or an own unit that cannot leave.
    /// ignoredUnit is consumed by this prospective construction.
    bool tileBlocksOwnPlacement(const Tile* tile, const UnitBase* ignoredUnit = nullptr) const;
    /// Map::okayToPlaceStructure with own leaving-capable units ignored (other units, structures
    /// and mountains still block). tilesRequired/item as the engine check.
    bool placeableAmongOwnUnits(int x, int y, int width, int height, Uint32 item) const;
    /// Does any unit of this house stand on the footprint?
    bool ownUnitsOnFootprint(int x, int y, int width, int height) const;
    /// Is p inside any planned site of this house (every yard's reservation)? Holding, bundle,
    /// muster, recall and guard slots skip such tiles.
    bool onPlannedSite(Coord p) const;
    /// Once per unit pass: idle own units standing on a planned site are asked off it.
    void keepPlannedSitesClear();
    OrnithopterStrikeTeam ornithopterStrikeTeam;
    std::unordered_map<Uint32, Coord> placementCache; ///< Per-build-cycle cache for findPlaceLocation results
    Uint32 placementCacheExcludedBuilder = NONE_ID;
    // Rebuilt by planRepairCapacity before every repeat-bay choice; not saved.
    bool repairPlacementReady = false;
    QuantBotBuildPolicy::RepairServiceAccess repairPlacementAccess;

    /// The four placement distance fields (CityDistanceField), reused across searches.
    /// The key is the contribution list itself -- every live owned structure and
    /// every reservation that is not the planning builder's, in the order
    /// findPlaceLocation visits them -- so reuse is exact rather than inferred
    /// from builder identity, which cannot see a structure dying or a
    /// reservation changing mid-pass. The pollution field additionally depends
    /// on the planned item's own sensitive/polluter roles; the three nearest-
    /// origin fields do not depend on the planned item at all. Derived state:
    /// never serialised, unlike placementCache.
    struct PlacementDistanceCache {
        struct Contribution {
            Uint32 item = 0;
            Sint32 x = 0, y = 0, w = 0, h = 0;
            bool operator==(const Contribution& o) const {
                return item == o.item && x == o.x && y == o.y && w == o.w && h == o.h;
            }
        };
        std::vector<Contribution> key;
        Sint32 width = 0, height = 0;
        bool originFieldsValid = false;
        bool pollutionValid = false;
        bool sensitive = false, polluter = false;
        /// How many times each group of fields was actually rebuilt. Diagnostic
        /// only -- never serialised and never read by a decision -- but it is the
        /// one observable that distinguishes a reuse from a silent rebuild, so
        /// the cache tests assert on it rather than re-deriving the key.
        Uint32 originBuilds = 0, pollutionBuilds = 0;
        CityDistanceField nearestResidential{0,0}, nearestCommercial{0,0},
            nearestIndustrial{0,0}, pollutionSeparation{0,0};
        void invalidate() {
            originFieldsValid = false; pollutionValid = false;
            key.clear(); key.shrink_to_fit();
            width = 0; height = 0;
            // Release the source lists too; a finished build pass keeps nothing.
            nearestResidential = CityDistanceField(0,0); nearestCommercial = CityDistanceField(0,0);
            nearestIndustrial = CityDistanceField(0,0); pollutionSeparation = CityDistanceField(0,0);
        }
    };
    PlacementDistanceCache placementDistances;

    struct CityServiceSite {
        Coord site = Coord::Invalid();
        CityServiceInvestmentPolicy::Value value;
    };
    // [normal/emergency/land-value-only][police/rocket], scored together.
    using CityServiceResults = std::array<std::array<CityServiceSite, 2>, 3>;
    CityPlanningPolicy::PassSearch<Uint32, CityServiceResults> cityServiceSearch;
    struct CityTurretResult {
        Coord site = Coord::Invalid();
        int defense = 0, amenity = 0, crime = 0, hotspot = 0;
    };
    CityPlanningPolicy::PassSearch<Uint32, CityTurretResult> cityTurretSearch;
    unsigned cityReadyYardCount = 1; // Derived each build pass, for fair replan sweeps.

    // ---- Army posture, cohesion and the outnumbered dispatch gate ----------
    //
    // Custom Hard/Brutal only. Campaign pacing and roles, helper bots, support
    // mode and the established Easy/Medium home-reserve behaviour are untouched:
    // recoveryActive() is the single gate and every call site checks it.
    //
    // Saved state. The posture and its age decide orders, so a save or a network
    // checkpoint taken mid-withdrawal has to carry them; the attrition ledger is
    // cumulative, so recomputing it after a load is impossible. Appended under
    // the SAVEGAMEVERSION 9852 gate.
    ArmyPosturePolicy::Posture armyPosture = ArmyPosturePolicy::Posture::Offensive;
    Uint32 postureSince = 0;
    ArmyPosturePolicy::AttritionLedger attrition;
    /// Test-only (tests/ai play styles, docs/ai-play-styles.md): this player's own copy of the
    /// QuantBot config with a style's keys applied (QuantBotConfig::applyOverrides), so two
    /// QuantBots of one match can play different styles. Never set by the game, not saved and
    /// not part of the config hash; null = the one global config, as in every real game.
    std::shared_ptr<const QuantBotConfig> configOverride;
    /// The config this player plays by: configOverride if set, else getQuantBotConfig().
    const QuantBotConfig& botConfig() const { return configOverride ? *configOverride : getQuantBotConfig(); }
    /// Configured preference OR the city's default zone tactics; the global permission is
    /// independently enforced by ZoneStructure::garrisonsEnabled before any orders execute.
    bool wantsGarrisonTactic(bool configured) const;
    /// Test-only play-style behaviours a config key cannot express (tests/ai play styles,
    /// `[Play Style]` in a tests/ai/play-styles/*.ini file; docs/ai-play-styles.md). The
    /// defaults are inert: every real game plays with them. Custom Hard/Brutal only. Never set by
    /// the game, not saved, not hashed.
    struct PlayStyle {
        /// Share (basis points) of the final unit mix taken from `mix` (0 = the learned mix only).
        int mixBps = 0;
        /// The style's composition in the group form (tank, siege tank, launcher, special,
        /// ornithopter, trike, raider trike, quad; the special share is split between the specials
        /// the house can build); unavailable slots are dropped.
        UnitMixPolicy::GroupWeights mix{};
        /// Game minutes the style mix applies for (0 = the whole game).
        int mixMinutes = 0;
        /// Counter-composition: blend the mix towards the counters of the remembered enemy army
        /// (light -> tanks, armour -> launchers and siege, launchers -> quads and tanks, air -> launchers).
        int counterBps = 0;
        /// Rush opening: the light factory right after the first refinery, before every other
        /// structure, and ground waves do not wait for a repair yard.
        bool lightFirst = false;
        /// A viable main wave (default 6 units and 3,000 credits).
        int minWaveUnits = 6, minWaveValue = 3000;
        /// Baseline rocket turrets after the repair yard (default 2).
        int rocketTurrets = 2;
        /// Harvest as if no other house shared the spice (more harvesters and refineries).
        bool greedyHarvest = false;
        /// Refineries beyond the harvester-driven target.
        int extraRefineries = 0;
        /// Construction yards (incl. MCVs) the house keeps at least once a heavy factory stands.
        int minYards = 0;
        /// Light vehicles kept raiding: each hunts the nearest enemy harvester (else refinery).
        int raidUnits = 0;
        /// The in-game unit-mix learning (false: production keeps the bounded starting mix all
        /// game; the "learning off" arm of docs/ai-play-styles.md, section 8).
        bool learning = true;
        /// The starting-mix bounds (false: the 1.0.847 unbounded starting mix, for comparison).
        bool startBounds = true;
        bool active() const {
            return mixBps > 0 || counterBps > 0 || lightFirst || minWaveUnits != 6 || minWaveValue != 3000
                || rocketTurrets != 2 || greedyHarvest || extraRefineries > 0 || minYards > 0 || raidUnits > 0;
        }
    };
    PlayStyle playStyle;
    /// playStyle if this is a Custom Hard/Brutal QuantBot, else the inert defaults.
    const PlayStyle& style() const;
    /// The raiders of PlayStyle::raidUnits (id order; runtime only, not saved).
    std::set<Uint32> styleRaiders;
    /// Re-selects the raiders (unit pass): drops the lost and busy, tops up with free light vehicles.
    void updateStyleRaiders();
    /// Orders a raider at the nearest enemy harvester (else refinery); false if it has no prey.
    bool raidWithStyle(const UnitBase* raider);
    /// The unit mix with the style mix and counter-composition applied (unit production).
    UnitMixPolicy::Mix styledUnitMix(const UnitMixPolicy::Mix& mix, const UnitMixPolicy::Slots& available) const;
    /// The strategy this house plays (QuantBotStrategy; docs/ai-play-styles.md, "Strategies"):
    /// picked once by pickStrategy() from the game seed, the house and the config, saved
    /// (SAVEGAMEVERSION 9865); a 9864 save picks it afresh by the same function.
    QuantBotStrategy::Choice strategy;
    bool strategyPicked = false;
    /// The starting ratios a Tuned or Bounded strategy resolved to when it was picked (the house's
    /// [Unit Ratios Tuned] for the game's tech band, or QuantBotStrategy::randomMix of seed and
    /// house), bounded over the slots the house can produce; all zero for every other mix. Saved
    /// (SAVEGAMEVERSION 9866; ten slots, one per special, since 9868 - an older save's special
    /// share is split between the house's specials): a reload plays the mix it drew whatever
    /// config is loaded then. A 9865 save has no such mix.
    UnitMixPolicy::Mix strategyPrior{};
    /// Picks the strategy if none is set (first update of a new game or a pre-9865 load).
    void pickStrategy();
    /// The strategy's mix / tempo while it applies (Custom Hard/Brutal; the tempo within its
    /// minutes), else null: the learned default and the configured readiness.
    const QuantBotStrategy::MixProfile* strategyMix() const;
    const QuantBotStrategy::TempoProfile* strategyTempo() const;
    /// The mix slots this house can produce at \a tech (default: its researched tech level): the unit
    /// is enabled, priced and has a builder, its tech level is at most \a tech, and its builder
    /// and every prerequisite structure can be obtained at \a tech (ObjectData, recursively).
    UnitMixPolicy::Slots fieldableMixSlots(int tech = -1) const;
    /// Outside the city game, a mod whose refineries cost well above Dune II's 400 (Razor: 1,000, like its
    /// wind traps). Its economy, opening and tech rules are its own; every other mod keeps the stock ones.
    bool costlyEconomy() const;
    /// Construction Yard upgrade level that sells Rocket Turrets.
    int rocketYardLevel() const;
    /// Whether this house can get \a item (a structure) at \a tech: enabled, priced, within the tech
    /// level, and its builder and every prerequisite structure obtainable too.
    bool structureObtainable(int item, int tech) const;
    /// A costlyEconomy() house that has no Heavy Factory and cannot get one at its tech level
    /// (early missions): light vehicles and infantry are its whole army, refineries and the Light
    /// Factory its only source of harvesters.
    bool lightWarfareHouse() const;
    /// The first tech level of the current house tech band: the lowest level at which the
    /// house fields the same slots as now (tests/ai/tech-bands.py).
    int techBand() const;
    /// fieldableMixSlots() cached per house tech level (runtime only, not saved).
    mutable UnitMixPolicy::Slots fieldableSlots{};
    mutable bool fieldableSlotsCached = false;
    mutable int fieldableSlotsTech = -1;
    /// The starting mix over the \a available slots, before any combat evidence: the configured
    /// opening, the strategy's prior in its place, then the starting-mix bounds (unless a test
    /// style turns them off). The prior UnitMixPolicy::allocate blends the learning into.
    UnitMixPolicy::Weights startingPrior(const UnitMixPolicy::Slots& available) const;
    /// The opening and wave rules of the style (if a test style is active) or else the tempo.
    bool lightFirstOpening() const;
    int duelOpeningPlan() const;
    bool duelOpeningRaider(const UnitBase* unit) const;
    int duelReachableSpiceShare(const StructureBase* yard) const;
    int minWaveUnits() const;
    int minWaveValue() const;
    /// An Infantry mix strategy: Custom vanilla then founds a barracks and a WOR too.
    bool infantryStrategy() const { const auto* mix = strategyMix(); return mix && mix->infantryPercent > 0; }
    /// QuantBotStrategy::counterPrior of the remembered enemy army and the hostile wing in sight.
    UnitMixPolicy::Weights enemyCounterPrior() const;
    /// Test-only (tests/ai/formation-duel.py): this player's attack-wave shape instead of
    /// QuantBotConfig::waveFormation, so two QuantBots of one match can march in different
    /// shapes. Never set by the game, not saved and not part of the config hash; production
    /// always uses the one config value. kNoWaveFormationOverride = no override.
    static constexpr int kNoWaveFormationOverride = -2;
    int waveFormationOverride = kNoWaveFormationOverride;
    /// The attack-wave shape this player uses: the override if set, else the config value.
    int waveFormationShape() const;

    /// profile(strategy.mix) with a Tuned/Bounded strategyPrior in place (strategyMix()).
    QuantBotStrategy::MixProfile strategyProfile;
    /// The strategy's starting ratios over this house's mix slots: strategyPrior (Tuned,
    /// Bounded) or the preset's group form expanded over the house's specials.
    UnitMixPolicy::Weights strategyStart{};
    int strategyTechLevel = -1; ///< Runtime expansion of the saved strategy, not a new draw.
    void resolveStrategyProfile();
    // ---- Blob waves (docs/formations.md, "Blob waves") ------------------------------------
    //
    // A Custom Hard/Brutal ground wave with WaveFormation=Blob is a hunt party: it gathers at a
    // rally point towards its objective, marches as one blob leg by leg (the fast members wait
    // at each leg's end for the rest), releases into engine Hunt on contact, reforms when the
    // fight is quiet and, when locally outmatched, falls back a few tiles to reform instead of
    // going home (the tactical retreat). Saved under the SAVEGAMEVERSION 9862 gate.
    struct BlobParty {
        BlobWavePolicy::Phase phase = BlobWavePolicy::Phase::Gather;
        Uint32 since = 0;                   ///< cycle the phase (or the march's leg) began
        Uint32 objective = NONE_ID;         ///< what the march heads for
        Coord goal = Coord::Invalid();      ///< the march's destination (objective's nearest point)
        Coord rally = Coord::Invalid();     ///< gather, reform or fall-back point; the leg's end
        Coord threat = Coord::Invalid();    ///< where the last contact was
        Uint32 lastContact = 0;             ///< last cycle a member was in contact or hit
        Uint32 lastArrival = 0;             ///< gather/reform: last cycle the gathered count grew
        Uint32 gathered = 0;                ///< gather/reform: that count
        Uint32 legCycles = 0;               ///< time limit of the current gather, reform or leg
        Uint32 outmatchedSince = std::numeric_limits<Uint32>::max();
        Uint32 progressCycle = 0;           ///< march: last cycle the anchor got closer
        Sint32 progressRemaining = std::numeric_limits<Sint32>::max();
        Uint8 fallbacks = 0;                ///< tactical fall-backs so far
        /// Test-only (+e): cycle the staged party began holding for superiority (max: not
        /// holding). Not saved: never set without the test-only override.
        Uint32 holdSince = std::numeric_limits<Uint32>::max();
        std::set<Uint32> members;           ///< ordered: identical iteration on every peer
    };
    std::vector<BlobParty> blobParties;
    /// Corruption bound for a loaded party list, not a design limit (one party per launch).
    static constexpr Uint32 kBlobPartyLimit = 256;
    /// Test-only (tests/ai/formation-duel.py ablations): -1 = the tactical fall-back runs with
    /// Blob waves, 0 = never, 1 = also for plain Hunt waves. Never set by the game, not saved,
    /// not hashed.
    int tacticalRetreatOverride = -1;
    /// Test-only Blob-wave variants (tests/ai/formation-duel.py, label suffix +v/+r/+k): bits of
    /// kBlobVehiclePace (foot infantry neither sets the pace nor holds a gather or leg; 75%
    /// quorum), kBlobRealFight (only a real fight releases the blob; a lone scout or harvester
    /// is shot by the nearest members while the blob marches on) and kBlobKeepDamaged (members
    /// below 60% stay with a party that has not met a fight yet instead of driving to repair).
    /// Never set by the game, not saved, not hashed.
    static constexpr int kBlobVehiclePace = 1, kBlobRealFight = 2, kBlobKeepDamaged = 4;
    /// kBlobStage (+s): no gather at home; the blob marches in one leg to a staging point just
    /// outside enemy reach near its objective, waits there for the rest and then attacks all
    /// at once. kBlobSuperiority (+e, with +s): it attacks from the staging point only with
    /// local superiority, else holds for reinforcements (later waves join it) for a while.
    static constexpr int kBlobStage = 8, kBlobSuperiority = 16;
    int blobVariantOverride = 0;

    // ---- Concentrating force (docs/formations.md, "Concentrating force") -----------------
    /// The rules as bits (tests/ai/formation-duel.py label flags, uppercase): bits of
    /// kForceFocusFire (F: hunting ground units shoot the best target in reach - fighters
    /// first, then the one with the fewest hit points), kForceConverge (C: wave members not
    /// fighting join a fight of their army nearby), kForcePool (P: an attacked building gets
    /// 2x the threat within 12 tiles from up to 40 tiles), kForceRecall (H: when the troops
    /// nearby cannot answer a base attack, the raiding army comes home for it), kForceMuster
    /// (M: distant defenders muster just outside the fight and engage together),
    /// kForceBigWaves / kForceSmallWaves (L / Q: wave readiness 150% / 60%), kForceNoOverkill
    /// (N: focus fire by attack value - the most enemy damage per hit point - without overkill,
    /// in object-id order), kForceBundle (B: the idle reserve keeps bundled at a forward rally a
    /// quarter of the way to the observed enemy base), kForceBundleOld (O, with B: the pre-1.0.602
    /// rule - the closer of that rally and the army's centre of mass), kForceBundleGate (W, with
    /// B: a ready wave launches only once 70% of it stands in the bundle, at most 60 s late),
    /// kForceSplit (S: the wave splits in two halves that approach the objective from 90 degrees
    /// apart and attack together) and kForceFlank (T: 70% main force head-on, 30% flanking from
    /// 90 degrees, attacking together). Custom Hard/Brutal only. The game takes F, C, B, W, U, X and I
    /// from QuantBotConfig::force (and the wave size from its WaveReadinessPercent); the duel
    /// harness sets forceVariantOverride to exactly the bits of a label (0 = all off: the
    /// rules before protocol 78). The override is never set by the game, not saved, not hashed.
    /// kForceStrengthReadiness (D, test-only: while the observed enemy ground army outweighs
    /// ours by kOutnumberedReadinessBps, waves wait for full readiness - 100% - instead of a
    /// smaller configured one). Round 5 defence rules (docs/formations.md "Round 5"; U and X
    /// are taken from QuantBotConfig::force, the others are test-only; the perimeter hold V was
    /// removed in protocol 84 - docs/formations.md "Free-for-all: finishing the game"):
    /// kForceEstimate (E: D measures the remembered enemy army,
    /// enemyThreatEstimate(), instead of what is visible this cycle), kForceGarrison (G: while
    /// that estimate outnumbers us, no wave launches and the reserve holds the protected
    /// rally under turret cover; the enemy attacks into it), kForceStrengthWaves (A: a ready
    /// wave launches only when its value is forceStrengthBps of the estimate), kForceReserve
    /// (R: while the estimate exceeds our army, the share it exceeds it by - at most half -
    /// stays home, the units nearest the protected rally), kForceSizedDefence (X: a defence
    /// counts the enemy within 12 tiles, sends 1.5x it from up to 40 tiles with the bundle
    /// first, distant defenders muster for a building, and a worker under attack gets nobody
    /// when the troops in reach cannot match the threat) and kForceFallBack (Y: a wave
    /// locally outmatched for the configured time falls back to the protected rally - the
    /// recovery's local withdrawal, which is off with withdrawals - and relaunches from there).
    /// kForceOpeningReadiness (I - recorded as E before the 1.0.846 merge - [Force Concentration]
    /// OpeningReadiness, default on since protocol 81: a house that started without an army able
    /// to launch a wave - a Construction Yard start - holds its first ground wave for full
    /// readiness; ForceConcentrationPolicy::openingReadiness, docs/formations.md "Scenario tests").
    /// Late game (docs/formations.md, "Free-for-all: finishing the game"; [Force Concentration]
    /// TurretPriority, PressOn, FinishWeakest, FortifiedWaves): kForceTurretPriority (T: a wave
    /// hunter in an enemy turret's reach that is not shooting an armed unit attacks the turret),
    /// kForcePressOn (P: a wave member out of visible targets hunts on to the nearest enemy
    /// structure seen), kForceFinishWeakest (H: a ground wave hunts towards the weakest known
    /// enemy house's production and economy), kForceFortifiedWaves (K: against an objective
    /// guarded by many seen turrets a ready wave waits, at most three minutes, for a bigger army)
    /// and kForceSonicClearLane (S, SonicClearLane: a hunting sonic tank whose wave would pass over
    /// one of our own units shoots another enemy in reach whose lane is clear). Round 2 candidates
    /// (all test-only, default off): kForceSpendAtCap (M, SpendAtCap: banked credits raise the
    /// production budget above the military limit, for siege tanks, launchers and specials only),
    /// kForceSiegeStandoff (O, SiegeStandoff: wave launchers shell known turrets from outside their
    /// reach while the rest of the wave holds short of the turrets) and kForceMassAssault (Z,
    /// MassAssault: against a fortified objective the army waits for kAssaultLimitPercent of the
    /// limit, then all of it hunts towards one objective of the weakest house). On by default since
    /// 1.0.848: kForceFinishLeading (FinishWhenLeading: H's target choice for the waves of a house
    /// whose team army leads the strongest enemy team's remembered army, finishLeading()).
    static constexpr int kForceFocusFire = 1, kForceConverge = 2, kForcePool = 4, kForceRecall = 8,
        kForceMuster = 16, kForceBigWaves = 32, kForceSmallWaves = 64, kForceNoOverkill = 128,
        kForceBundle = 256, kForceBundleOld = 512, kForceBundleGate = 1024, kForceSplit = 2048,
        kForceFlank = 4096, kForceStrengthReadiness = 8192, kForceEstimate = 16384, kForceGarrison = 32768,
        kForceStrengthWaves = 65536, kForceReserve = 131072, kForceSizedDefence = 262144, kForceFallBack = 524288,
        kForceThreatTurrets = 1048576, kForceFinishLeading = 2097152, kForceOpeningReadiness = 4194304,
        kForceTurretPriority = 8388608, kForcePressOn = 16777216, kForceFinishWeakest = 33554432,
        kForceFortifiedWaves = 67108864, kForceSonicClearLane = 134217728, kForceSpendAtCap = 268435456,
        kForceSiegeStandoff = 536870912, kForceMassAssault = 1073741824;
    static constexpr int kNoForceOverride = -1;
    int forceVariantOverride = kNoForceOverride;
    /// kForceStrengthWaves' k, basis points of the enemy estimate (duel variant /k<percent>).
    int forceStrengthBps = 10000;
    /// The force bits in effect: the override if set, else the configured F, C, B, W, U, X, I,
    /// T, P, H, K and S.
    int forceBits() const;
    /// Immutable original-map spice scope; unknown and zero-spice maps stay native.
    bool combatTargetTuningActive() const;
    /// Map-scoped repairs (players/QuantBotMapScopePolicy.h; docs/ai-scenario-matrix.md,
    /// "Map-scoped repairs"). ClosingMountainScope: the native force settings on a mountain-rich
    /// original map, else the configured ones. Read only PressOn, FinishWhenLeading and
    /// JoinAllyWaves through it.
    const QuantBotConfig::ForceSettings& closingForce() const;
    /// ConvergeChokepointScope restores native Converge on a small mountainous original duel map.
    bool convergeChokepointNative() const;
    /// OpeningOpenMapScope restores native OpeningReadiness on an open flat original crowded map.
    bool openingOpenMapNative() const;
    /// FocusFireLevel in effect: native (0) where FocusFireMapScope applies (map or roster).
    int effectiveFocusFireLevel() const;
    /// TargetPriorityLevel in effect.
    int effectiveTargetPriorityLevel() const;
    /// A QuantBot with the EarlyAttack skill in the DuneCity campaign (Brutal by default) attacks at
    /// CityCampaignBrutalAttackPercent of its army ceiling (docs/city-campaign.md, "The tiers
    /// in the campaign: the skill ladder"); 0 when it does not.
    int cityCampaignBrutalAttackPercent() const;
    /// Whether this house plays a skill of the DuneCity campaign skill ladder
    /// (QuantBotCityCampaignSkills.h): its tier's skills in campaign missions, native behaviour elsewhere.
    bool cityCampaignSkill(QuantBotCityCampaignSkills::Skill skill) const;
    /// AI passes per decision on the campaign ladder (thinking speed); 1 everywhere else.
    int cityCampaignThinkPasses() const;
    /// The game is a DuneCity campaign mission; cached, the init settings never change in a game.
    bool duneCityCampaignGame() const;
    mutable std::optional<bool> duneCityCampaignGameCache;
    /// VanillaArmyCounterMapScope: VanillaArmyCounters stays inert on this original map or roster.
    bool armyCountersMapExcluded() const;
    bool forceVariant(int bit) const { return (forceBits() & bit) != 0 && autonomousCustomArmy(); }
    /// StrikeStaging (docs/formations.md "Strike staging"): this house pools its free ground army at
    /// home and launches it as one strike of the adaptive strike size. Never in a campaign game (the
    /// vanilla, co-op and Dune City campaigns and single campaign missions), and only with the army
    /// posture (recoveryActive), whose tracked wave is how a strike is followed.
    bool strikeStaging() const;
    /// Vanilla Custom games whose original roster has at least two hostile teams.
    /// The tuning switches never activate in campaigns, duels or two-team matches.
    bool vanillaMultiEnemyGame() const;
    bool vanillaBoomGame() const;
    /// Independent scope for the two default-OFF policies: original occupied
    /// no-allies FFA4/6, autonomous Custom Brutal Vanilla with sustainable spice.
    bool vanillaFfaTuningGame() const;
    bool vanillaReactiveKnowledge() const;
    QuantBotVanillaPolicy::Plan vanillaBoldPlan(QuantBotVanillaPolicy::Observation& receipt) const;
    void vanillaReactiveSurvey(QuantBotVanillaPolicy::Observation& receipt, int* firstTeam = nullptr,
                              const UnitBase* lead = nullptr) const;
    QuantBotVanillaPolicy::Observation vanillaBoomReceipt{};
    /// Economic experiments use original occupied controllers and saved grid
    /// metadata, never surviving Houses or map/mission identifiers.
    bool citySpiceFfaScope(unsigned minimumControllers) const;
    /// Any-roster Dune City family (isDuneCityContentActive: Dune City, Civilization Wars, copies)
    /// Custom skirmish whose original map starts with spice; also the Batch3 City economy scope.
    bool citySpiceScope() const;
    /// Stefan's spice rule (full knowledge, true simulation state, never fog):
    /// spice on tiles whose vehicle terrain region one of our anchors opens onto
    /// is credited to the house whose nearest anchor (Chebyshev to the footprint)
    /// is closest; exact ties split equally among competing houses. Anchors are
    /// a house's drop-offs, or its yards while it has none. Allies count as
    /// ours. Rebuilt in each new game cycle it is read in and never carried across
    /// cycles, so checkpoint continuation does not depend on it.
    struct CitySpiceShare {
        int64_t ownSpice = 0;       ///< spice credited to this house
        int64_t reachableSpice = 0; ///< all spice in regions our anchors open onto
        int ownTiles = 0, reachableTiles = 0;
        int ownAnchors = 0;         ///< our drop-offs (or yards while none) counted
        int rivals = 0;             ///< hostile houses with an anchor in our regions
        /// Per map tile (y*width+x): 0 no spice or unreachable, 1 ours, 2 tied, 3 a rival's.
        std::vector<uint8_t> owner;
        /// Chebyshev tiles from each labelled spice tile to our nearest anchor (-1 elsewhere).
        std::vector<int16_t> ownDistance;
    };
    const CitySpiceShare& citySpiceShare() const;
    mutable Uint32 citySpiceShareCycle = std::numeric_limits<Uint32>::max();
    mutable CitySpiceShare citySpiceShareCache;
    enum class CityBoomKind { Native, Workers, Refineries, Greedy, ShortTax, Reactive };
    CityBoomKind cityBoomKind() const;
    mutable Uint32 cityBoomKindCycle = std::numeric_limits<Uint32>::max();
    mutable CityBoomKind cityBoomKindCache = CityBoomKind::Native;
    /// True simulation state, never visibility: health-weighted mobile armies
    /// whose terrain connects to our base, and the strongest local incursion.
    /// Economic capital is cash + workers/bays + four minutes of observed
    /// average spice income and the actual city's current tax-income forecast.
    struct CityBoomSurvey {
        int64_t ownArmy = 0, strongestArmy = 0, ownNearbyArmy = 0, nearbyArmy = 0;
        int64_t ownEconomy = 0, leaderEconomy = 0;
        int targetTeam = -1;
        bool threatened = false, funding = false;
    };
    const CityBoomSurvey& cityBoomSurvey() const;
    mutable Uint32 cityBoomSurveyCycle = std::numeric_limits<Uint32>::max();
    mutable CityBoomSurvey cityBoomSurveyCache;
    mutable std::vector<const StructureBase*> cityBoomBaseSites;
    /// Wave readiness and house attack threshold, percent of the difficulty's: the override's
    /// L (150) or Q (60) if set, else the configured WaveReadinessPercent; 100 outside Custom
    /// Medium/Hard/Brutal.
    int waveReadinessPercent() const;
    /// The readiness before any outnumbered raise: waveReadinessPercent(), or 100 under I while
    /// the house has not launched a ground wave yet (the opening).
    int openingReadinessPercent() const;
    /// The readiness a launch uses now: openingReadinessPercent(), raised to 100 by D while the
    /// house is outnumbered (outnumberedByObservedArmy(), with E outnumberedByEstimate()).
    int launchReadinessPercent();
    /// Health-weighted value of the visible enemy mobile ground fighters of the strongest enemy
    /// team against ours (wherever they stand): ForceConcentrationPolicy::outnumbered. One
    /// unit-list pass.
    bool outnumberedByObservedArmy() const;
    /// Object visibility also encodes deployment/cloaking, not current tile sight.
    bool currentlyObserves(const ObjectBase* object, int team, bool requireCurrent = false) const;
    friend class QuantBotMissionAuthority;
    friend class AgentSeat::Access; // an agent seat directs its QuantBot's army (AgentSeat.cpp)
    const QuantBotKnowledge::Team& knownEnemyKnowledge() const;
    static Coord knownObjectivePoint(const QuantBotKnowledge::Contact& contact, Coord from);
    bool knownObjectiveReachable(const UnitBase* unit, const QuantBotKnowledge::Contact& contact) const;
    bool armyPlanningPassable(const UnitBase* unit, Coord at) const;
    bool planningSpiceBloom(Coord at) const;
    bool armyPlanningRoad(Coord at) const;
    const ObjectBase* observedArmyTarget(const UnitBase* unit) const;
    const QuantBotKnowledge::Contact* knownOffensiveObjective(const UnitBase* unit, int team = -1,
                                                              int house = -1, int group = -1) const;
    const QuantBotKnowledge::Contact* alliedOffensiveContact(bool synchronised) const;
    bool advanceKnownObjective(const UnitBase* unit, const QuantBotKnowledge::Contact* contact, bool forced = false);
    /// Legacy OFF-path army memory. Honest mode reads the shared team ledger instead.
    struct Sighting { int64_t value = 0; Uint32 cycle = 0; };
    std::map<Uint32, Sighting> enemySightings;
    /// Records the visible enemy fighters and forgets the dead and the long unseen (unit pass).
    void updateEnemySightings();
    /// The threat the remembered enemy army poses: the strongest single enemy team's share of it
    /// (every remembered fighter in a 1v1 or against one alliance; in a free-for-all not the sum
    /// of houses that also fight each other).
    int64_t enemyThreatEstimate() const;
    /// Health-weighted value of our own mobile ground fighters.
    int64_t ownGroundArmyValue() const;
    /// Health-weighted value of our team's mobile ground fighters (ours and our allies'; ours
    /// alone in a free-for-all or a 1v1).
    int64_t teamGroundArmyValue() const;
    /// Stateless experiment: -1 native dispatch, -2 hold for mutual rivals' combat,
    /// otherwise the weakened rival team to finish (true health-weighted armies).
    int vultureOpportunity(const std::vector<Uint32>& strikeUnits);
    const ObjectBase* vultureObjective(const UnitBase* lead, int team) const;
    /// JoinAllyWaves (Custom Hard/Brutal team play): the objective of an allied QuantBot's
    /// whole-army wave launched within the last kAllyWaveJoinMs, or nullptr.
    const ObjectBase* allyWaveObjective() const;
    /// Scope comes from occupied original controllers, never ambient/runtime houses.
    bool teamCoordinationGame() const;
    /// Lowest-house-id live allied bot advertising the shared synchronised plan.
    const QuantBot* teamAttackCoordinator() const;
    bool teamAttackReady() const;
    const ObjectBase* teamAttackObjective() const;
    void wakeTeamAttackPartners();
    bool alliedDefenceBuilding(const ObjectBase* building) const;
    void helpAttackedAlly();
    /// FinishWhenLeading: our team's ground army is worth more than the strongest enemy team's
    /// remembered army (enemyThreatEstimate) - the leader of a free-for-all.
    bool finishLeading() const { return teamGroundArmyValue() > enemyThreatEstimate(); }
    /// ForceConcentrationPolicy::outnumbered on teamGroundArmyValue() and enemyThreatEstimate(),
    /// once per cycle.
    bool outnumberedByEstimate() const;
    mutable Uint32 estimateCycle = std::numeric_limits<Uint32>::max();
    mutable bool estimateOutnumbered = false;
    /// kForceGarrison (G, test-only) in effect now: outnumbered by the estimate, so no wave
    /// leaves and the reserve holds at the protected rally.
    bool garrisoned() const { return forceVariant(kForceGarrison) && outnumberedByEstimate(); }
    /// The base perimeter on the observed enemy side (docs/formations.md "Round 5"): from the
    /// base centre along the observed front direction, the farthest own building within
    /// kPerimeterBaseTiles (its projection, depth) and a standable tile kPerimeterStandoffTiles
    /// beyond it (point) - further out if that is still among our buildings or roads (a city
    /// base; builtUpDistance). Derived from the world once per cycle; invalid without a base or a front.
    struct Perimeter {
        Coord anchor = Coord::Invalid(), forward = Coord(0, 0), point = Coord::Invalid();
        int length = 0;         ///< isqrt of |forward|^2
        int depth = 0;          ///< tiles from the anchor to the outermost building, along forward
    };
    const Perimeter& perimeter() const;
    mutable Perimeter perimeterCache;
    mutable Uint32 perimeterCycle = std::numeric_limits<Uint32>::max();
    /// kForceThreatTurrets (U): rocket turrets wanted on the perimeter now - one per
    /// kPerimeterCreditsPerTurret of the estimate's lead over our army, at most
    /// kPerimeterTurretsMax, none when we are not outnumbered.
    int perimeterTurretGoal() const;
    /// Our rocket turrets standing on the perimeter band.
    int perimeterTurrets() const;
    /// A legal rocket-turret site on the perimeter band (bounded box, deterministic), or invalid.
    Coord findPerimeterTurretLocation();
    /// Health-weighted value of the living units among \a ids.
    int64_t groundValueOf(const std::vector<Uint32>& ids) const;
    /// kForceReserve: of a wave about to launch (\a ids), the units that stay home -
    /// ForceConcentrationPolicy::reserveShareBps of its value, nearest the protected rally first
    /// (ties by id). Empty when we are not outnumbered.
    std::vector<Uint32> homeReserve(const std::vector<Uint32>& ids) const;
    /// Does \a unit stand in the bundle (within 8 tiles of the bundle point or centre)?
    bool standsInBundle(const UnitBase* unit) const;
    /// One pass of the force rules over the army (unit phase, after the hunt parties).
    void concentrateForces();
    /// Focus fire for one hunting ground unit; true if it was given a new target.
    bool focusFire(const UnitBase* unit, const std::vector<const ObjectBase*>& enemies);
    /// Attack-value focus fire without overkill over \a hunters (sorted by object id).
    void focusFireNoOverkill(const std::vector<const UnitBase*>& hunters, const std::vector<const ObjectBase*>& enemies);
    /// kForceTurretPriority (T): \a unit, a hunter not shooting an armed unit in its reach, attacks
    /// the nearest enemy turret among \a turrets that has it in reach (or that it reaches); true if
    /// it was given that target.
    bool attackTurretInReach(const UnitBase* unit, const std::vector<const ObjectBase*>& turrets);
    /// kForceSonicClearLane (S): \a unit, a hunting sonic tank, keeps a target whose lane is clear
    /// of \a friends (our team's ground units within reach, sonic tanks excluded) or switches to the
    /// nearest enemy in its reach among \a enemies whose lane is; true if it is now on a clear-lane
    /// target (no other targeting rule then applies to it this pass).
    bool sonicClearTarget(const UnitBase* unit, const std::vector<const ObjectBase*>& enemies,
                          const std::vector<const UnitBase*>& friends);
    /// kForceSiegeStandoff (O, test-only): wave launchers not shooting an armed unit in their reach
    /// attack the nearest known enemy turret within kSiegeReachTiles beyond their range (they
    /// outrange rocket turrets by a tile); wave members walking into a known turret's reach while
    /// at least kSiegeMinLaunchers of those launchers are near them guard a point just outside it
    /// (siegeHeld), released when the turret is gone, the launchers are, or after kSiegeMaxHoldMs.
    /// Adds every unit it ordered or holds to \a handled (no other targeting rule this pass).
    void siegeStandoff(std::set<Uint32>& handled);
    /// O's held escorts: unit id -> the cycle its hold began. Not saved: the rule is test-only.
    std::map<Uint32, Uint32> siegeHeld;
    /// An enemy structure our team has seen (its tile is explored), alive, not a wall, slab, road
    /// or power line: what a player knows stands there.
    bool knownEnemyStructure(const StructureBase* structure) const;
    /// kForceFinishWeakest (H): the enemy team to finish - of the teams with a known structure,
    /// the weakest by remembered army plus kKnownTurretValue per known turret (ties: fewer known
    /// structures, then the lower team id); -1 when none is known.
    int finishTargetTeam(const UnitBase* lead) const;
    /// H's objective for a wave led by \a lead: the nearest known structure of \a team the lead can
    /// reach by ground, production and economy (yard, factories, refinery) counted 20 tiles nearer.
    const ObjectBase* finishObjective(const UnitBase* lead, int team) const;
    /// kForcePressOn (P): the nearest known enemy structure to \a unit (of \a team, or any when -1)
    /// it can reach by ground, from \a known (the known enemy structures of this pass), or nullptr.
    const StructureBase* pressOnTarget(const UnitBase* unit, const std::vector<const StructureBase*>& known,
                                       int team) const;
    /// kForceFortifiedWaves (K): known enemy turrets within kFortifiedRadiusTiles of \a objective.
    int knownTurretsNear(const ObjectBase* objective) const;
    /// Distant defenders gathering before they engage at an attacked building (kForceMuster).
    struct Muster {
        Uint32 building = NONE_ID;
        Coord point = Coord::Invalid();
        Uint32 since = 0;
        std::set<Uint32> members;
    };
    std::vector<Muster> musters;
    const Muster* musterOf(Uint32 id) const;
    /// Sends \a ids to muster for \a building (joining its muster if there is one).
    void startMuster(const ObjectBase* building, const std::vector<Uint32>& ids);
    void updateMusters();
    /// Bundling (kForceBundle; QuantBotConfig::force.bundle, on by default): where the idle
    /// reserve gathers, chosen at most every 30 s (bundleCycle) or when it becomes unsafe; while a
    /// strike stages (StrikeStaging, bundleGateSince set) it stays where it is.
    /// Saved with bundleCentre and bundleGateSince (SAVEGAMEVERSION 9863): the throttle and
    /// the gate's wait decide orders, so a reload must not re-run them early.
    Coord bundlePoint = Coord::Invalid();
    /// With kForceBundleOld: the army's centre of mass at the last unit pass (the second
    /// gathering point; the launch gate reads it between passes).
    Coord bundleCentre = Coord::Invalid();
    Uint32 bundleCycle = std::numeric_limits<Uint32>::max();
    /// First cycle a ready wave waited for the bundle (kForceBundleGate), or for its strike
    /// (StrikeStaging, which then replaces that gate and only a launch ends); 0 = not waiting.
    Uint32 bundleGateSince = 0;
    /// The bundle point, out of our own base by \a clearance tiles where the line towards the
    /// enemy allows it (ForceConcentrationPolicy::bundleClearance; docs/formations.md
    /// "Free-for-all: the army deploys"). With StrikeStaging, the home staging point instead.
    Coord forwardBundlePoint(int clearance);
    /// StrikeStaging's pool point: the army's home assembly point (armyAssemblyAnchor) when it is
    /// open ground at least \a clearance tiles from our buildings and roads, else the nearest such
    /// tile within kStrikeHomeSearchTiles of it (rings outward; on a ring, the one farthest towards
    /// the enemy front, then scan order), else the anchor itself.
    Coord strikeHomePoint(int clearance);
    static constexpr int kStrikeHomeSearchTiles = 48;
    /// StrikeStaging's adaptive size and the strike that is out. Saved as the last QuantBot tail
    /// (SAVEGAMEVERSION_STRIKE_STAGING); an older save starts with Strike{}: size 0 (the
    /// readiness), no streak, no strike out.
    struct Strike {
        /// The next strike's size (credits of military value; 0: none scored yet, the readiness)
        /// and the successes in a row before it.
        Sint32 size = 0;
        Sint32 successes = 0;
        /// The strike that is out: the cycle it left (0: none out), the value it left with, the
        /// size it gathered for and the readiness that size started from (the next size's floor),
        /// its members, its objective and where that stood when it left, whether a member has come
        /// within kStrikeReachTiles of that, and the enemy structure value its members have
        /// destroyed since it left.
        Uint32 launched = 0;
        Sint32 value = 0;
        Sint32 gatheredFor = 0;
        Sint32 start = 0;
        std::set<Uint32> members;
        Uint32 target = NONE_ID;
        Coord targetAt = Coord::Invalid();
        bool reached = false;
        Sint32 destroyed = 0;
        bool out() const { return launched != 0; }
    };
    Strike strike;
    /// StrikeStagingGrowth in percent (1.5: 150).
    int strikeGrowthPercent() const;
    /// The size the pool gathers for now (ForceConcentrationPolicy::strikeSize) from the
    /// readiness \a start; \a cap receives the largest strike.
    int64_t strikeSizeNow(int64_t start, int64_t& cap) const;
    /// Records the staged launch of \a ids, worth \a value and gathered for \a size from the
    /// readiness \a start, at \a objective (may be null).
    void startStrike(const std::vector<Uint32>& ids, int64_t value, int64_t size, int64_t start,
                     const ObjectBase* objective);
    /// A crowded house's pool (ForceConcentrationPolicy::kStrikeJoin): \a ids, worth \a value, join
    /// the strike that is out, so it is scored with them.
    void joinStrike(const std::vector<Uint32>& ids, int64_t value);
    /// Follows the strike that is out and scores it once it retreated, died or went idle, or
    /// kStrikeMaxMs after it left (ForceConcentrationPolicy::strikeEnd), sizing the next one with
    /// nextStrikeSize. Called by updateCustomWave every AI pass.
    void updateStrike();
    void saveStrikeState(OutputStream& stream) const;
    void loadStrikeState(InputStream& stream);
    /// Tiles (Chebyshev, at most \a limit) from \a p to the nearest tile of one of our buildings
    /// or a road: how far a point is from the built-up base. Rings outward, bounded box.
    int builtUpDistance(Coord p, int limit) const;
    /// The house attack threshold attack() starts from (credits of military value, before the
    /// campaign adjustment and the wave readiness scaling).
    int houseAttackThreshold() const;
    /// The custom-game threshold actually required (campaign: \a required unchanged): 0 when the
    /// house's credits and the spice left on the map cannot buy the difference to it
    /// (SimpleArmyPolicy::reachableReadiness), and during a whole-army house's held opening (no
    /// starting army able to launch, no wave yet) at most its own threshold share of Medium's
    /// limit on this map (docs/ai-scenario-matrix.md, "Difficulty ladder").
    int reachableAttackThreshold(int required) const;
    bool exhaustedArmyEconomy() const;
    void releaseExhaustedArmyRepairs();
    // Derived within one simulation cycle; no orders, RNG or persisted state.
    mutable Uint32 exhaustedEconomyCycle = std::numeric_limits<Uint32>::max();
    mutable int64_t exhaustedEconomyCredits = -1;
    mutable bool exhaustedEconomyResult = false;
    /// Bundling waits until the house could attack: its military value reaches the house
    /// attack threshold at the configured wave readiness. Below it - an opening, a rebuild after
    /// losses - the reserve keeps to the home rally and defends the base.
    bool bundleArmyReady() const;
    /// A withdrawal or recovery holds reinforcements at the protected shelter (so does the
    /// garrison, kForceGarrison): bundling and its launch gate stand aside for the home rally then.
    bool reserveHeldHome() const {
        return recoveryActive() && (ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) || localSquadWithdraw
                                    || garrisoned());
    }
    /// A reserve unit that has to walk to the bundle, ordered after the unit pass.
    struct BundleWalker { Uint32 id; int distance; Coord at; };
    /// Keeps an idle reserve unit posted at the bundle. False when bundling does not own the
    /// unit (a role, a tracked wave member, a posture that holds reinforcements at home, no
    /// bundle): the home rally decides then. A unit outside the bundle that can take an order
    /// is appended to \a walkers.
    bool bundleUnit(const UnitBase* unit, int radius, std::vector<BundleWalker>& walkers);
    /// Orders at most kBundleOrdersPerPass of \a walkers to the bundle, farthest first (object
    /// id on ties), whatever the order of the unit list.
    void orderBundleWalkers(std::vector<BundleWalker>& walkers, int radius);
    /// The value of \a ids standing within \a radius of the bundle (\a total: all of them), each
    /// unit at its price as launchGroundHunt counts it.
    int64_t bundledValue(const std::vector<Uint32>& ids, int radius, int64_t& total);
    /// Share of \a ids (value, basis points) standing within \a radius of the bundle.
    int bundledShareBps(const std::vector<Uint32>& ids, int radius);
    void saveForceState(OutputStream& stream) const;
    void loadForceState(InputStream& stream);
    /// The remembered enemy army and the musters (SAVEGAMEVERSION 9864); a 9863 save has neither.
    void saveDefenceMemory(OutputStream& stream) const;
    void loadDefenceMemory(InputStream& stream);
    /// A split wave (kForceSplit / kForceFlank): two groups walk to release points on two
    /// sides of the objective, wait for each other and then attack it together.
    struct Split {
        Uint32 since = 0;
        Uint32 objective = NONE_ID;
        Coord target = Coord::Invalid();
        Coord point[2] = {Coord::Invalid(), Coord::Invalid()};
        std::set<Uint32> members[2];
    };
    std::vector<Split> splits;
    const Split* splitOf(Uint32 id) const;
    /// Splits the launched ground units; false (nothing ordered) when the wave cannot split.
    bool startSplit(const std::vector<const UnitBase*>& units, const ObjectBase* objective);
    void updateSplits();
    /// Held by a force controller (a split group, a muster or O's siege hold): no rally or regroup orders.
    bool forceHeld(Uint32 id) const {
        return (!musters.empty() && musterOf(id)) || (!splits.empty() && splitOf(id)) || (!siegeHeld.empty() && siegeHeld.count(id))
            || (!airliftJobs.empty() && airliftHolds(id));
    }
    // ---- Mass Carryall manoeuvres (QuantBotAirlift.cpp; docs/formations.md) ----
    enum class AirliftKind : Uint8 { Rear, Flank, Retreat, Rescue, Ferry, Defence, HarvesterRaid, PerimeterRaid,
        Colonist, ColonistGround, ColonyTurret, ColonistPreparing };
    /// One unit under a lift order, from the order until it is set down (a rear or flank
    /// unit until its group strikes). Held like a split group: no rally or regroup orders.
    struct AirliftJob {
        AirliftKind kind = AirliftKind::Rear;
        Coord drop = Coord::Invalid();
        Uint32 ordered = 0;
        bool lifted = false, landed = false;
        Uint32 objective = NONE_ID;         ///< what a defender or raider attacks once it is down
    };
    std::map<Uint32, AirliftJob> airliftJobs;
    /// The rear or flank drop of the current wave; point is invalid while there is none.
    struct AirliftDrop {
        AirliftKind kind = AirliftKind::Rear;
        Coord point = Coord::Invalid();     ///< where the group is set down
        Coord target = Coord::Invalid();    ///< the enemy base centre it then hunts towards
        Uint32 wave = 0;                    ///< customWave.launched of the wave it was planned for
        Uint32 planned = 0, firstLanding = 0;
        std::vector<Uint32> pending;        ///< not yet ordered, dearest first
        Uint32 objective = NONE_ID;         ///< a raid's harvester or building
    };
    AirliftDrop airliftDrop;
    AirliftDrop airliftRaid;                ///< the harvester or perimeter raid being flown out
    Uint32 airliftRaidNext = 0;             ///< no new raid is planned before this cycle
    mutable Uint32 airliftBooking = NONE_ID; ///< the unit a manoeuvre is booking right now (airliftReserves)
    bool airliftLocalDefeat = false;        ///< the wave is outmatched where it stands (updateArmyPosture)
    bool airliftRetreating = false;         ///< a retreat lift of this defeat has been counted
    /// For the match reports; rearDrops and flankDrops also decide whose turn it is and are saved.
    struct AirliftStats {
        int rearDrops = 0, flankDrops = 0, retreatLifts = 0, retreatUnits = 0, rescues = 0, strikes = 0,
            ordered = 0, lifted = 0, landed = 0, lostInLift = 0, lostWaiting = 0, cancelled = 0, carryallsLost = 0;
        /// Why a wave got no drop (every refused attempt, one a pass) and why a defeat got no lift.
        int declinedFront = 0, declinedTrip = 0, declinedCarryalls = 0, declinedGroup = 0, declinedPoint = 0,
            defeatPasses = 0, retreatNoCarryall = 0, retreatNoFighter = 0, rescuesDamaged = 0, rescuesAlone = 0,
            ferried = 0, squadRetreats = 0, harvesterRaids = 0, perimeterRaids = 0, raidUnits = 0, raidRetargets = 0,
            raidNoTarget = 0, raidNoGroup = 0, raidNoCarryall = 0, baseDefenceLifts = 0, harvesterDefenceLifts = 0;
    };
    enum class AirliftDecline : Uint8 { None, Front, Trip, Carryalls, Group, Point };
    AirliftStats airliftStats;
    bool airliftActive() const;
    bool airliftHolds(Uint32 id) const;
    Coord colonistTurretSite(Coord yard, Uint32 supplier = NONE_ID) const;
    bool prepareColonistTrip(const MCV* mcv, Coord site);
    void colonistDeployed(Uint32 id, Coord site);
    void releaseColonistTurret(const AirliftJob& job);
    int airliftFreeCarryalls() const;
    Coord airliftHome();
    bool orderAirlift(const UnitBase* unit, Coord drop, AirliftKind kind, Uint32 objective = NONE_ID);
    bool airliftOrdersAllowed(const UnitBase* unit) const;
    /// A live, standing vehicle of ours that no Carryall or Repair Yard has a claim on.
    bool airliftable(const UnitBase* unit) const;
    bool squadRetreatActive() const;
    /// AirliftHarvesterDrop in the scope it is a default in (or everywhere, test-only).
    bool airliftHarvesterDropActive() const;
    /// SquadRetreatAirlift: a withdrawal to \a destination by Carryall instead of on the ground.
    bool airliftRetreatByAir(const UnitBase* unit, Coord destination);
    /// AirliftBaseDefence / AirliftHarvesterDefence: fly to the known attacker \a objective.
    bool airliftDefender(const UnitBase* unit, Uint32 objective, bool worker);
    Coord airliftFrontTarget() const;
    QuantBotKnowledge::Contact airliftRaidTarget(AirliftKind kind, Coord near, int maxTiles) const;
    bool planAirliftRaid();
    void updateAirliftRaid();
    /// A landed raider's next step; false when it is done and the job ends.
    bool continueAirliftRaid(const UnitBase* unit, AirliftJob& job);
    void releaseAirliftJob(const UnitBase* unit, const AirliftJob& job);
    void trackAirliftJobs();
    AirliftDecline planAirliftDrop();
    void updateAirliftDrop();
    void updateAirliftRetreat();
    void updateAirliftRescue();
    void updateAirliftFerry();
    void updateAirlift();
    void saveAirlift(OutputStream& stream) const;
    void loadAirlift(InputStream& stream);
    /// Telemetry for the duel reports only: never read by a decision, not saved.
    struct ForceStats {
        int focusSwitches = 0, converges = 0, pooled = 0, recalled = 0, musters = 0, musterReleases = 0,
            stageHolds = 0, staged = 0, bundleOrders = 0, gateHolds = 0, gateTimeouts = 0, splits = 0,
            splitReleases = 0, splitTimeouts = 0, fullReadiness = 0, garrisonHolds = 0, strengthHolds = 0,
            reserveKept = 0, sizedResponses = 0, declinedResponses = 0, fallBacks = 0, perimeterTurretOrders = 0,
            turretsBuilt = 0, turretsLost = 0, raidOrders = 0, turretTargets = 0, pressOnOrders = 0,
            finishWaves = 0, fortifiedHolds = 0, sonicRetargets = 0, surplusPeak = 0, siegeOrders = 0,
            siegeHolds = 0, assaultHolds = 0, assaultWaves = 0, massHolds = 0, clusterTurretOrders = 0;
        /// Whole-army waves launched (any setting): how many, their summed value in basis points of
        /// the military value limit, and the last one's value, members and StrikeStaging release
        /// (ForceConcentrationPolicy::StrikeRelease; 0: not staged).
        int wavesLaunched = 0, waveLimitBps = 0, lastWaveValue = 0, lastWaveMembers = 0, lastWaveRelease = 0;
        /// StrikeStaging: attack checks it held, strikes released by rule, crowded pools that joined
        /// the strike out, and whether the current staging has logged its STRIKE_STAGING hold line;
        /// strikes scored, the successes among them, and the strike size after the last one.
        int strikeHolds = 0, strikeThreshold = 0, strikeCaps = 0, strikeTimeouts = 0, strikeJoins = 0,
            strikeHoldLogged = 0;
        int strikesScored = 0, strikeSuccesses = 0, strikeSize = 0;
    };
    ForceStats forceStats;
    /// Staged (+e): is the party strong enough against the visible enemy fighters and turrets
    /// around its objective (ForceConcentrationPolicy::superior)?
    bool huntPartySuperior(const BlobParty& party) const;
    /// Is \a contact (met at \a at) a real fight for this party rather than a lone scout?
    bool huntPartyRealFight(const BlobParty& party, const ObjectBase* contact) const;
    /// Sends the members nearest \a contact (at most three) to shoot it; the party marches on.
    void huntPartySkirmish(const BlobParty& party, const ObjectBase* contact);
    /// Telemetry for the duel reports only: never read by a decision, not saved.
    struct BlobStats {
        int parties = 0, gathered = 0, gatherTimeouts = 0, releases = 0, reforms = 0, fallbacks = 0,
            fallbackReturns = 0, legs = 0, dissolved = 0, stalls = 0, repairs = 0;
    };
    BlobStats blobStats;
    /// This house's waves gather and march as a blob (WaveFormation=Blob, Custom Hard/Brutal).
    bool blobMarch() const;
    /// This house's hunt parties fall back a few tiles to reform when locally outmatched.
    bool tacticalRetreat() const;
    /// Hunt parties run at all (either of the two above).
    bool huntParties() const { return blobMarch() || tacticalRetreat(); }
    /// The party \a id belongs to, or nullptr.
    BlobParty* huntPartyOf(Uint32 id);
    const BlobParty* huntPartyOf(Uint32 id) const;
    /// Makes the launched ground units one hunt party heading for \a objective.
    void startHuntParty(const std::vector<const UnitBase*>& units, const ObjectBase* objective);
    /// One pass over every party (the unit phase of update()).
    void updateHuntParties();
    /// A member was hit: a gathering, marching or reforming party releases into the fight.
    void huntPartyMemberHit(const UnitBase* unit, const ObjectBase* damager);
    void huntPartyMemberHit(const UnitBase* unit, Uint32 damagerID);
    /// Ends a party; \a hunt gives its idle members engine Hunt (as None would have).
    void dissolveHuntParty(BlobParty& party, bool hunt, const char* reason);
    void releaseHuntParty(BlobParty& party, Coord contact, const char* reason);
    void startPartyMarch(BlobParty& party);
    void startPartyLeg(BlobParty& party, const UnitBase* anchor);
    void startPartyGather(BlobParty& party, BlobWavePolicy::Phase phase, Coord point);
    void startPartyFallback(BlobParty& party);
    /// Sends every active member to its own tile around \a point in Area Guard; \a onlyIdle
    /// re-sends only members that stand idle away from it.
    void sendHuntParty(const BlobParty& party, Coord point, bool forced, bool onlyIdle);
    /// The member closest to the members' centroid (vehicles first), or nullptr.
    const UnitBase* huntPartyAnchor(const BlobParty& party) const;
    /// A usable rally/leg/fall-back tile near \a desired that a party standing at \a anchor can
    /// reach; \a safe also keeps it out of observed enemy weapon reach.
    Coord huntPartyPoint(Coord desired, const UnitBase* anchor, bool safe) const;
    /// A tile within \a radius of \a centre for \a unit not yet in \a reserved, or Coord::Invalid().
    Coord huntPartySlot(const UnitBase* unit, Coord centre, int radius, std::set<int64_t>& reserved) const;
    /// The visible enemy nearest the anchor within a member's huntTowardRange(), or nullptr.
    const ObjectBase* huntPartyContact(const BlobParty& party, const UnitBase* anchor) const;
    const ObjectBase* huntPartyObjective(const BlobParty& party, const UnitBase* anchor) const;
    void saveHuntParties(OutputStream& stream) const;
    void loadHuntParties(InputStream& stream);
    /// Tracked Custom wave. Same type as the campaign wave, so membership,
    /// objective and save/load are the proven ones.
    CampaignDifficultyPolicy::Wave customWave;
    /// Protected assembly point, chosen for turret cover and distance from the
    /// observed enemy rather than for screening workers.
    Coord protectedRally = Coord::Invalid();
    Uint32 protectedRallyCycle = std::numeric_limits<Uint32>::max();
    /// Observational counters only: not decision state and deliberately not saved.
    unsigned repairReturnChecks = 0, repairReturnRedirects = 0, repairReturnLandings = 0;
    std::map<Uint32, std::pair<Coord, Coord>> repairReturnFlights;
    /// Corruption bound only. It is NOT a wave size cap: an unlimited or a
    /// ten-thousand unit override can legitimately field far more than a few
    /// thousand attackers, so this is sized to the engine's own object space
    /// rather than to an assumed army size. A count beyond it cannot describe
    /// any reachable world state and means the stream is damaged.
    static constexpr Uint32 kCustomWaveLimit = 1u << 20;
    /// Deterministic fair recall cursor: an index into the wave's sorted member
    /// ids, so every pass continues where the last one stopped and no member can
    /// be starved by a permanently higher-priority neighbour.
    Uint32 recallCursor = 0;
    /// When the main squad's local disadvantage started, for the persistence
    /// requirement. Reset while the squad is not outmatched.
    Uint32 localPressureSince = std::numeric_limits<Uint32>::max();
    /// A sustained local withdrawal holds until the squad is actually home or
    /// the house is ready again. Without this the recall stopped the moment the
    /// enemy drifted out of the measuring radius and the same units resumed the
    /// attack they were being pulled off.
    Uint32 localWithdrawSince = std::numeric_limits<Uint32>::max();
    /// Cycle of the most recent material mobile-combat loss, for the quiet test
    /// that gates every resume path.
    Uint32 lastMaterialLossCycle = std::numeric_limits<Uint32>::max();

    /// True when this controller runs the recovery/cohesion behaviour at all.
    bool recoveryActive() const;
    /// Thresholds from config, converted to cycles once per use.
    ArmyPosturePolicy::Thresholds postureThresholds() const;
    /// One bounded pass over units and structures: deployable power, assembly,
    /// the observed front and the core-attack emergency. Fog and team respecting;
    /// neutral worms and ambient units are never observed as hostile.
    struct ArmySurvey {
        CombatPowerPolicy::Force deployable;   ///< Ours, active, healthy, orderable.
        /// Ours plus allied troops that are actually NEAR the chosen front or the
        /// main cohort. A distant ally's home army is not strength this house can
        /// bring to a fight and must never bypass the outnumbered veto.
        CombatPowerPolicy::Force allied;
        CombatPowerPolicy::Force hostileFront; ///< Observed, near the front anchor.
        CombatPowerPolicy::Force squad;        ///< The tracked wave, where it stands.
        CombatPowerPolicy::Force squadHostile; ///< Observed hostiles around the wave.
        /// Friendly strength near the squad, including allies and the static
        /// cover that actually reaches it, on the same radius as squadHostile.
        CombatPowerPolicy::Force squadSupport;
        /// Wave members actually present in the local engagement. A dispersed
        /// wave's empty centroid cannot establish that its main force is losing.
        int64_t localWavePower = 0;
        /// Healthy deployable military value in credits, over the SAME combat
        /// population the configured militaryValueLimit covers: every armed
        /// unit including aircraft, excluding support, inactive cargo/bay
        /// occupants and units withheld for repair. This is the 80% numerator.
        int64_t deployableValue = 0;
        /// The ground-only part of the same figure, kept separate so the
        /// telemetry can distinguish an air-heavy army from a ground one and so
        /// the ground power comparisons are never contaminated by it.
        int64_t deployableGroundValue = 0;
        int64_t deployableAirValue = 0;
        int64_t assembledPower = 0;            ///< Healthy power already at the rally.
        int64_t designatedPower = 0;           ///< Healthy power that belongs there.
        /// Tracked wave power already inside the assembly radius, for the ready
        /// gate: a wave is ready when it is gathered, not merely when it exists.
        int64_t assembledWavePower = 0;
        bool coreUnderAttack = false;
        bool frontObserved = false;
        Coord frontAnchor = Coord::Invalid();
        int waveMembers = 0;
        /// Derived this survey only: an owned offensive fighter (including a
        /// raider outside customWave) has a live hostile contact at this fight.
        bool preservationContact = false;
        /// Local holding strength around the attacked core asset, and the
        /// hostile power actually attacking it. A minor raid that the local
        /// defenders and turret cover outweigh is not a house emergency.
        /// Measured per attacked asset, and reported for the one that actually
        /// decided: a house-wide total lets a strong colony's garrison answer
        /// for a raid on an undefended one, and describes no real place.
        int64_t coreThreatPower = 0;
        int64_t coreHoldingPower = 0;
        bool coreSeriouslyDamaged = false;
        Coord coreAt = Coord::Invalid();
    };
    ArmySurvey surveyArmy(const ObjectBase* plannedFront = nullptr);
    /// One default-OFF experiment; never campaign, Builder/Off or a human ally.
    bool retreatPreserveActive() const;
    /// Repair first, then the saved house withdrawal. True means this controller
    /// retains the unit; raids, Hunt spacing and ordinary rally must stand aside.
    bool preserveCombatUnit(const UnitBase* unit, int& orderBudget, int radius = 3);
    /// Posture evaluation, once per AI pass this house actually takes.
    void updateArmyPosture();
    /// Apply the current posture to units: hold reinforcements, recall the wave.
    /// Bounded by the configured order budget and the path queue; never touches a
    /// unit under a human order, a forced player order, cargo, a repair run or an
    /// emergency base-defence assignment.
    void applyArmyPosture(int& orderBudget);
    /// Withdraw one unit to \a destination. AREAGUARD plus a forced move: the
    /// forced flag suppresses target acquisition on the way (UnitBase.cpp:1756)
    /// and the engine clears it on arrival (UnitBase.cpp:903,962), which is what
    /// re-enables area defence at the rally. RETREAT is deliberately not used:
    /// it returns false from isInGuardRange/isInAttackRange (UnitBase.cpp:1446,
    /// 1492), so a retreating army cannot shoot back at all.
    /// \a radius is the assembly spread around \a anchor, derived from the size
    /// of the force coming home exactly as the established rally radius is.
    /// \a slots is the shared list of standable tiles near the anchor, scanned
    /// once per pass by assemblySlots(); per-unit passability is still checked,
    /// because infantry and vehicles do not share terrain rules.
    bool withdrawUnit(const UnitBase* unit, Coord anchor, int radius = 3,
                      const std::vector<Coord>* slots = nullptr,
                      std::set<int64_t>* reserved = nullptr);
    /// Assembly spread for a force of \a members units: large enough that the
    /// resume share of that force can actually stand inside it. A radius that
    /// cannot hold eighty percent of the army would make "assembled" unreachable
    /// and the house would never resume.
    static int assemblyRadius(int members);
    int assemblyForceSize() const;
    int armyAssemblyRadius() const;
    /// On the map, not mountain, not built on or planned, an allowed staging
    /// tile and not in observed danger.
    bool assemblySlotOpen(Coord p) const;
    /// One bounded scan per pass: the open tiles within \a radius of \a anchor.
    std::vector<Coord> assemblySlots(Coord anchor, int radius) const;
    /// Is this unit ours to order right now?
    bool orderableCombatUnit(const UnitBase* unit) const;
    /// Is this unit still answering a live emergency contact? Stale entries are
    /// dropped by checkAllUnits(), so a true answer means an actual defence or
    /// anti-air rescue in progress, not a reserve being held back.
    bool activeDefenceAssignment(const UnitBase* unit) const;
    /// Custom Hard/Brutal attacks use engine Hunt without tactical overrides.
    bool engineHuntAttack(const UnitBase* unit) const;
    /// A true launcher — rocket artillery, not a Deviator — attacking under
    /// engine Hunt. Only these keep their close-range spacing while hunting.
    bool huntingLauncher(const UnitBase* unit) const;
    /// How far a hunting launcher should stand off \a threat, or 0 when that
    /// enemy is not close enough to be worth breaking contact for. Proximity is
    /// measured against the enemy's own reach and the inner part of the
    /// launcher's band, never its whole range: an outranged enemy at the edge of
    /// that range is a target, not a threat.
    int launcherEscapeRange(const UnitBase* launcher, const ObjectBase* threat) const;
    int launcherEscapeRange(const UnitBase* launcher, const QuantBotKnowledge::Contact& threat) const;
    /// The enemy a hunting launcher has to step away from this pass (the escape's own
    /// choice: \a knownThreat if it qualifies, else the nearest qualifying enemy in a bounded
    /// tile box, lowest id on ties), or nullptr when the escape does not apply. \a desiredRange
    /// receives the stand-off. Focus fire and converging leave such a launcher to the escape.
    const ObjectBase* closeThreatWhileHunting(const UnitBase* launcher, const ObjectBase* knownThreat = nullptr,
                                              int* desiredRange = nullptr) const;
    /// Short close-range escape for a hunting launcher. \a knownThreat is the
    /// authoritative damager of a damage callback; without one the nearest
    /// qualifying closing enemy is used. Hunt and tracked army membership are
    /// kept, so the launcher resumes firing across the gap it opens. Returns
    /// true when this pass belongs to the escape.
    bool escapeCloseThreatWhileHunting(const UnitBase* launcher,
                                       const ObjectBase* knownThreat = nullptr);
    bool escapeKnownThreatWhileHunting(const UnitBase* launcher, Uint32 knownThreatID = NONE_ID);
    /// One of this house's colonies: a core building, the core buildings
    /// clustered with it and the living emplacements that actually reach it.
    /// Derived once per search from the structure list, so "colony" means a real
    /// group of this house's own buildings rather than a map region.
    struct ColonyCluster {
        Coord at = Coord::Invalid();
        Uint32 id = 0;
        int cores = 0;     ///< Own core buildings in the cluster.
        int cover = 0;     ///< Living emplacements whose range reaches it.
        int64_t score = 0; ///< The established shelter score.
    };
    std::vector<ColonyCluster> colonyClusters() const;
    /// The production/repair cluster this house would actually shelter at: the
    /// strongest accessible group of its own core buildings, not the arithmetic
    /// mean of every structure it owns. On a two-colony map the mean sits in open
    /// sand between them, which is the worst possible place to gather.
    Coord shelterAnchor();
    /// The colony an offensive should form up at: the most enemy-facing colony
    /// that has real local defence, otherwise the shelter cluster. A forward
    /// colony with no cover is never chosen, because massing the army on exposed
    /// ground is worse than walking a little further.
    Coord stagingAnchor() const;
    /// How far this colony's own buildings actually extend from \a anchor, so a
    /// staging point can be placed outside the built-up area instead of in the
    /// gaps between its buildings.
    int colonyFootprintRadius(Coord anchor) const;
    /// Protected assembly point with hysteresis and a bounded search.
    Coord findProtectedRallyLocation();
    /// Offensive form-up point: a safe, standable, bounded, deterministic slot
    /// just OUTSIDE the staging colony's own footprint, preferring the enemy
    /// facing side and leaving roads and exits clear. An army gathering inside
    /// its own base cannot deploy out of it; the shelter is a separate place and
    /// stays inside. Falls back to the shelter when there is no usable exterior
    /// ground at all, so this is never worse than the previous behaviour.
    Coord offensiveStagingLocation() const;
    /// Actual reserve slots must be exterior too, not just their centre.
    bool offensiveAssemblySlot(Coord at) const;
    /// How far outside the colony footprint the form-up search may look. Fixed
    /// and narrow: it bounds the scan, and "a little outside" is the intent.
    static constexpr int kStagingBand = 8;
    /// Where this house currently gathers: the exterior staging point while
    /// offensive, the protected shelter while withdrawing or recovering, and the
    /// established squad rally outside Custom Hard/Brutal.
    Coord assemblyPoint();
    /// The anchor the assembly measurements and the arrival tests use. Same
    /// posture split as assemblyPoint(), as a const helper for the survey.
    Coord armyAssemblyAnchor() const;
    /// Bounded local protection for a threatened or observed forward colony.
    /// Finite: at most a few units, and never
    /// the troops already committed to an offensive, so a quiet colony cannot
    /// drain the army and a raided one is not simply ignored.
    void assignColonyGuards(int& orderBudget);
    /// Which units this house currently wants holding which colony, derived
    /// fresh from observed world state and cached for the current cycle only.
    /// Derived rather than remembered on purpose: a remembered assignment would
    /// differ between a live host and a reloaded peer on the first pass after a
    /// load, and the posture state that must survive a save is already saved.
    const std::map<Uint32,Coord>& colonyGuardPosts() const;
    mutable std::map<Uint32,Coord> colonyGuardSet;
    mutable Uint32 colonyGuardCycle = std::numeric_limits<Uint32>::max();
    /// Finite reserve. A raided colony gets real help; it can never become a
    /// second army that starves the offensive.
    static constexpr int kColonyGuardMax = 4;
    /// Ground units escorting each colonist (an MCV whose remembered site lies
    /// on another formation), keyed by unit and valued by MCV. Derived from
    /// live state and cached for the current cycle only, for the same reason
    /// as colonyGuardPosts(): the colonist's site is saved, and the escort is
    /// always the nearest free vehicles to it. Escorts take precedence over
    /// colony guards, attacks and regrouping.
    const std::map<Uint32,Uint32>& colonistEscorts() const;
    mutable std::map<Uint32,Uint32> colonistEscortSet;
    mutable Uint32 colonistEscortCycle = std::numeric_limits<Uint32>::max();
    static constexpr int kColonistEscortSize = 3;
    /// An escort within this many tiles has gathered beside its colonist.
    static constexpr int kEscortAssemblyRadius = 5;
    /// Keeps an escort guarding beside its colonist. True when \a unit is one,
    /// so no other controller orders it this pass.
    bool escortColonist(const UnitBase* unit);
    /// Escort upkeep between passes, every cycle: while a colonist drives, each escort whose
    /// order no longer leads to its ring place is sent on again (escortColonist), so a place
    /// that moved with the MCV's tile is followed at once. Derived from live state only.
    void keepColonistEscortsInPlace();
    /// An escort walking to within this many tiles of its ring place keeps its route.
    static constexpr int kEscortPlaceSlack = 2;
    /// The escort's place in the ring round its colonist (docs/formations.md): relative to the
    /// MCV's tile and heading, sonic escorts in the front row; \a lead MCV tiles further along
    /// the heading; on an unpassable place, the nearest passable tile on the same side of the
    /// MCV. Invalid when it has none.
    Coord colonistEscortPlace(const UnitBase* escort, const ObjectBase* colonist, int lead = 0) const;
    /// Escorts assigned to this colonist, and whether all of them have gathered.
    int colonistEscortCount(const UnitBase* mcv, bool* gathered = nullptr) const;
    /// Runtime-only exterior staging cache. Recomputed whenever the cycle
    /// changes, exactly like lastSurvey, so it is never carried across a save
    /// and a reload reproduces it from live state rather than restoring it.
    mutable Coord offensiveStaging = Coord::Invalid();
    mutable Uint32 offensiveStagingCycle = std::numeric_limits<Uint32>::max();
    mutable Coord offensiveColonyAnchor = Coord::Invalid();
    mutable int offensiveColonyFootprint = 0;
    mutable bool exteriorStagingAvailable = false;
    /// Tracked-wave bookkeeping: drop the dead, expire a stalled sortie, keep the
    /// shared objective. Mirrors the campaign wave rules for Custom Hard/Brutal.
    void updateCustomWave();
    /// Shared reachable objective for a Custom wave, or null when none is
    /// observed. Visible enemy structures only, and only ones the wave can
    /// actually reach over ground: an objective behind impassable terrain
    /// otherwise sends the whole wave into a forced path search it can never
    /// satisfy.
    const ObjectBase* customWaveObjective(const UnitBase* unit) const;
    /// Can this ground unit actually reach attacking range of this object over
    /// terrain it can cross? A bounded reachability answer, not a full path.
    bool groundAttackReachable(const UnitBase* unit, const ObjectBase* target) const;
    /// Adopt this house's existing autonomous attackers into the tracked wave.
    /// A save written before the posture existed carries Hard/Brutal units that
    /// are already hunting; without this they would never be recalled, because
    /// the recall only ever touches tracked members.
    void adoptLegacyHuntersIntoWave();
    bool legacyHuntersAdopted = false;
    /// Outnumbered dispatch gate, including the 80%-of-configured-limit bypass.
    ArmyPosturePolicy::DispatchGate offensiveDispatchGate(const ArmySurvey& survey) const;
    /// Front battery goal for this base, zero when the feature is off or the
    /// economy is not ready. Never lowers the established counter-air goal.
    int frontBatteryGoal(int coverageCap, int refineries, int heavyFactories, int repairYards) const;
    /// Observed enemy approach direction for battery siting, from visible enemy
    /// bases and remembered structure losses only.
    Coord observedFrontDirection(Coord anchor) const;
    /// Cached survey for this AI pass. Runtime only: recomputed by
    /// updateArmyPosture() on every pass this house takes, so a reload or an
    /// observer checkpoint reproduces it from live state rather than carrying it.
    ArmySurvey lastSurvey;
    Uint32 lastSurveyCycle = std::numeric_limits<Uint32>::max();
    /// The tracked squad is locally outmatched and should disengage even though
    /// the house as a whole is still offensive. Recomputed every pass alongside
    /// the survey, so it is derived state and not part of the save.
    bool localSquadWithdraw = false;

    void checkAllUnits();
    void retreatAllUnits();
    void build(int militaryValue);
    // build() runs one pass in stages; the pass state is in players/QuantBotBuildPass.h.
    struct BuildPass;
    int rawPlannedItemCount(const BuildPass& pass, Uint32 item) const;
    struct BuilderTurn;
    struct YardTurn;
    struct CivicPlan;
    struct CapitalCandidate;
    // Planning, in order (QuantBotBuild.cpp).
    /// Clears the per-pass caches and expired reservations.
    void resetBuildPass();
    /// Queue-inclusive item counts and the producers' current load.
    void planBuildInventory(BuildPass& pass);
    bool repairCapacityDemandActive() const;
    void planRepairCapacity(BuildPass& pass, std::set<Uint32>& repairQueue);
    bool repairYardAdmitted(const BuildPass& pass) const;
    Coord repairCapacitySite(const BuildPass& pass);
    /// Spendable cash, military budget, spice competition, support queues and reserves.
    void planBuildBudget(BuildPass& pass);
    void planCityBoom(BuildPass& pass);
    /// Measured native FFA winners' realised 5-15 minute yield, not the
    /// optimistic trip forecast: credits of spice per worker-minute.
    static constexpr int kCityBoomWorkerSpicePerMinute = 200;
    struct CityBoomSpiceGate {
        CityBoomKind kind = CityBoomKind::Native;
        int kindWorkers = 0, kindBays = 0, workerCap = 0, bayCap = 0;
        /// Capital for kindWorkers workers and kindBays bays, crediting each
        /// bay's free harvester once. Keep the ratio exact until telemetry.
        int64_t workerCapitalNumerator = 0;
        bool inert = false;
    };
    /// Every boom consumer uses this effective kind. Native is returned when
    /// the enabled gate cannot fund even its first worker; ShortTax is untouched.
    CityBoomKind cityBoomSpiceKind(const CitySpiceShare* share = nullptr) const;
    mutable Uint32 cityBoomSpiceGateCycle = std::numeric_limits<Uint32>::max();
    mutable CityBoomSpiceGate cityBoomSpiceGateCache;
    // Telemetry-only change detection; never an input to a game decision.
    bool cityBoomSpiceGateTraceValid = false;
    std::array<int64_t, 6> lastCityBoomSpiceGateTrace{};
    void planFleetResourceBudget(BuildPass& pass);
    // Scratch is recomputed before every ratio decision; no unsaved tactical cache.
    std::vector<Uint8> fleetSurveySeen;
    std::vector<int> fleetSurveyQueue;
    /// Per-house city statistics, custom-city valve tuning and power demand sampling.
    void planCityState(BuildPass& pass);
    /// Default-OFF spice-FFA service packages; all inputs come from saved simulation state.
    bool cityLandValueServiceScope() const;
    struct CityLandValueBudget {
        int spiceIncome = 0, taxIncome = 0, powerCost = 0;
        int allowance = 0, targetFunding = 0, funding = 0;
    };
    CityLandValueBudget cityLandValueBudget(int spendable, int fullPoliceCost) const;
    bool cityFirstPoliceAllocationReady() const;
    /// IX/Palace eligibility timers and the strategic reserve they protect.
    void planStrategicReserve(BuildPass& pass);
    /// Harvester targets, refinery queues, rock expansion and the opening fleet.
    void planSpiceEconomy(BuildPass& pass);
    /// Generation costs, city power reserve, nuclear plan and the yard target.
    void planPowerAndYards(BuildPass& pass);
    /// Population ceiling and the city growth limits.
    void planCityPopulation(BuildPass& pass);
    /// Structural civic need and the spice trip forecast.
    void planCivicNeedAndTrips(BuildPass& pass);
    /// Periodic stats log and telemetry snapshot.
    void traceBuildState(BuildPass& pass);
    /// Learned unit mix, anti-air floor and the funded army plan.
    void planUnitMix(BuildPass& pass);
    /// VanillaArmyCounters: the native mix blended toward counters of the strongest
    /// terrain-reachable hostile team's live army (players/QuantBotArmyCounterPolicy.h).
    UnitMixPolicy::Mix vanillaArmyCounterMix(const BuildPass& pass, const UnitMixPolicy::Mix& native) const;
    /// Income forecast, producer lanes and the shared-spending decision.
    void planCapitalForecast(BuildPass& pass);
    void planStorageRecovery(BuildPass& pass);
    /// City yards, civic reserve, storage and the no-spice bootstrap.
    void planCityBootstrap(BuildPass& pass);
    /// First heavy factory funding and transport targets.
    void planOpeningProduction(BuildPass& pass);
    /// Rocket coverage, core infrastructure and crime exposure.
    void planDefenceCoverage(BuildPass& pass);
    /// VanillaCoreDefence: this pass's transient core-threat survey (inactive when off/out of scope).
    void planVanillaCoreDefence(BuildPass& pass);
    /// TurretClusters (default off, docs/formations.md "Turret clusters and the held mass"):
    /// while outnumbered and short of the cluster goal, a Rocket Turret's price is protected
    /// from every non-yard producer this pass (pass.turretClusterReserve).
    void planTurretClusters(BuildPass& pass);
    /// NuclearConsolidation / PalaceDistricts (default off; docs/formations.md "Economy: nuclear
    /// consolidation and palace districts"): retire surplus Wind Traps now, and choose this pass's
    /// economy project (a Nuclear Plant, else a Palace with its district site).
    void planCityEconomyProjects(BuildPass& pass);
    void chooseYardEconomyProject(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// PalaceDistricts: the site for \a item (Palace or Stadium) with the most R+C lots within
    /// kPalaceReachTiles that no Palace or Stadium reaches yet (at least kPalaceDistrictMinLots), its
    /// footprint free or only own lots of low density, fewest such lots first; invalid when none.
    /// With lowValueLots (LowValuePalaces) the lots counted are those of land value at most
    /// CityLessonsPolicy::kLowLandValue, whether or not a landmark reaches them, and no room is counted.
    /// With allowedCentres (FrontPalaces) every own R/C lot in reach counts and only sites whose
    /// stamp centre is set in that w*h mask are taken.
    Coord findPalaceDistrictSite(Uint32 item, int minLots, bool lowValueLots = false,
                                 const std::vector<uint8_t>* allowedCentres = nullptr);
    /// Lessons from Stefan's Metropolis save seewhatidid (default off; QuantBotCityLessons.cpp,
    /// CityLessonsPolicy.h). Each logs what it did: LAUNCHER_ARMY and LOW_VALUE_PALACE lines.
    bool cityLauncherArmyEnabled() const;
    bool lowValuePalacesEnabled() const;
    bool frontPalacesEnabled() const;
    /// EconomyFirst: space-based yard capacity and purpose-sized savings in low/no-spice cities.
    /// Opening variants pace military orders and/or add Stefan's defensive turret schedule.
    bool economyFirstEnabled() const;
    void planEconomyFirst(BuildPass& pass);
    int economyFirstUnitPacing() const;
    bool economyFirstTurretsEnabled() const;
    /// An idle Heavy Factory buys a missing MCV from the hold, preserving production runway.
    /// Only an accepted MCV/upgrade consumes this factory turn; Starports retain ordinary buying.
    bool economyFirstMcv(BuildPass& pass, BuilderTurn& turn);
    /// AiRockExpansion's zone-room trigger and AiParallelYards' yard target and hold, after EconomyFirst's
    /// (QuantBotColonisation.cpp, CityExpansionPolicy.h).
    void planCityExpansion(BuildPass& pass);
    /// AiParallelYards: an idle Heavy Factory buys an MCV the raised yard target lacks, from the hold, with
    /// EconomyFirst's working runway; below the base target EconomyFirst orders its own.
    bool parallelYardsMcv(BuildPass& pass, BuilderTurn& turn);
    /// EconomyFirst: the zone an idle yard orders now (his R/I/C mix), NONE_ID while zones already have his
    /// share of the yard's orders, power is short or none is affordable or placeable.
    Uint32 economyFirstZone(BuildPass& pass);
    /// ECONOMY_STATE every game minute (switch on, or DUNECITY_TEST_ECONOMY_LOG=1 for every QuantBot
    /// house): the control arm logs the same numbers.
    void logEconomyState(const BuildPass& pass);
    bool economyLogEnabled() const;
    /// CityLauncherArmy: this pass's vehicle mix without Ornithopters and Launchers floored.
    void applyCityLauncherArmy(BuildPass& pass);
    /// LowValuePalaces: plan (or keep planning) a Palace on the site with most low-value lots in
    /// reach as this pass's economy project; true when it set the project.
    bool planLowValuePalace(BuildPass& pass);
    /// FrontPalaces: plan (or keep planning) a Palace on the enemy side behind our turrets.
    bool planFrontPalace(BuildPass& pass);
    /// Both Palace switches: the planned Palace placed, expired, or its effect read.
    void trackLowValuePalaces();
    void trackFrontPalaces();
    /// Mean land value of those of \a lots still standing as our zones (standing receives how many).
    int lowValueLotsMean(const std::vector<Coord>& lots, int* standing) const;
    /// Not saved: a loaded game plans again on its first pass.
    struct CityLessonsState {
        int launcherArmyPasses = 0;
        int palacesPlanned = 0, palacesPlaced = 0;
        int frontPlanned = 0, frontPlaced = 0;
        struct PalaceWatch {
            bool active = false, placed = false;
            Coord site = Coord::Invalid();
            std::vector<Coord> lots;
            Uint32 plannedCycle = 0, placedCycle = 0;
            int lvBefore = 0;
            int enemyTiles = 0, turretsAhead = 0;   // FrontPalaces only
            // Why a plan did not stand, logged when it expires: build passes it was the economy project,
            // passes another Palace was pending, the yard held it saving, a civic or urgent protection came
            // first, the yard ordered it, and its finished Palace was held off a blocked site.
            int projectPasses = 0, pendingPasses = 0, savingPasses = 0, preemptedPasses = 0, orderedPasses = 0,
                heldPasses = 0;
            /// Which placement checks failed while held (OR over the held passes; CityLessonsPolicy::kBlock*).
            int blockedChecks = 0;
        } palace, front;
        /// Placed Palaces whose effect is not read yet: the next plan does not wait for it (Stefan placed 19
        /// in 43 minutes; one plan at a time until the effect was read reached 8.5 by minute 72 at 86dcb77ea).
        std::vector<PalaceWatch> palaceEffects, frontEffects;
        /// Sites whose plan expired and when: neither switch plans within 2 tiles of one for 10 minutes.
        std::vector<std::pair<Coord, Uint32>> expiredSites;
        Uint32 lastFrontPlan = 0, lastLotsLog = 0;
        Uint32 lastEconomyLog = 0;
        bool economyFirstStoodDown = false, economyFirstFootprintLogged = false, economyFirstRichLogged = false;
        int economyFirstHoldPasses = 0, economyFirstThreatPasses = 0;
        int economyFirstYardOrders = 0, economyFirstMcvs = 0;
        int economyFirstUnitSpend = 0, economyFirstPortSpend = 0, economyFirstTurretOrders = 0;
        int economyFirstZonesPlaced = 0;
        std::set<Uint32> economyFirstTurretBuilders;   ///< accepted scheduled material, cleared by replacement or placement
        bool economyFirstThreatNow = false;
        Uint32 economyFirstPaceLoggedMinute = 0;
        bool economyFirstActiveNow = false;   ///< the last build pass had EconomyFirst acting
        /// MCV_LOST evidence: each MCV seen by manageMcv (logged when it disappears without deploying).
        struct McvTrack { Coord start = Coord::Invalid(), last = Coord::Invalid(), target = Coord::Invalid();
                          Uint32 born = 0, hitCycle = 0; int hitBy = -1, escorts = 0; };
        std::map<Uint32, McvTrack> mcvTracks;
        std::array<int, 3> economyFirstZoneOrders{};   ///< R, C, I ordered by the yard while the switch acted
        Uint32 economyFirstRefusedMinute = 0;   ///< 1 + the minute of the last refused MCV logged
        int economyFirstStartZones = -1;   ///< zones at the first pass (the map's prebuilt city)
    } cityLessons;
    void saveEconomyFirstState(OutputStream& stream) const;
    void loadEconomyFirstState(InputStream& stream);
    bool ownPalaceAt(Coord site) const;
    /// A lesson Palace site whose plan expired lately lies within 2 tiles of \a pos.
    bool nearExpiredLessonSite(Coord pos) const;
    /// CITY_LOTS: every few game minutes, our R/C lots, how many are low value and their mean land
    /// value (every QuantBot house in a city game, switch on or off, so arms compare with the control).
    void logCityLots();
    /// The watch whose plan is this site (LowValuePalaces or FrontPalaces), nullptr when none.
    CityLessonsState::PalaceWatch* lessonWatchAt(Coord site);
    void trackPalaceWatch(CityLessonsState::PalaceWatch& watch, std::vector<CityLessonsState::PalaceWatch>& effects,
                          const char* tag, Uint32 effectDelayMs, bool riseCounts, int& placedCount);
    /// ParkDistricts (default off; docs/formations.md "Parks in the districts", QuantBotParks.cpp):
    /// a Park when one is due (ParkDistrictPolicy) and a site raises our R/C land value enough.
    void chooseYardParkDistrict(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// The legal Park tile in the 3x3 park-terrain block that adds the most land value to the
    /// blocks of our R/C lots (at least ParkDistrictPolicy::kMinGain; open ground before roads that
    /// can be spared); invalid when none.  gain receives that land value.
    Coord findParkDistrictSite(int* gain = nullptr);
    /// Zone Garrisons (QuantBotGarrison.cpp): cover threatened/front zones and capture empty enemy lots.
    void updateZoneGarrisons();
    bool spareForZoneGarrison(const UnitBase* unit) const;
    const UnitBase* rushZoneGarrison(const ZoneStructure* zone);
    void recordZoneGarrisonHoldBlocked(const ZoneStructure* zone, bool replacement);
    /// Recent confirmed hits keep a rear shelter defended even after the attacker leaves sight.
    /// As with progress clocks, all peers restart this short-lived memory together after a load.
    std::map<Uint32, Uint32> zoneGarrisonAttacks_;
    /// Zone Garrisons: per soldier on its way into a zone, the cycle it last got closer and its
    /// distance then (tenths of a tile). An order with no progress for kNoProgressSeconds ends. Not
    /// saved: after a load every peer restarts the clocks the same way.
    std::map<Uint32, std::pair<Uint32, int>> zoneGarrisonProgress_;
    bool zoneGarrisonRulesLogged_ = false; ///< Diagnostic only; restart after loading a save.
    Uint32 zoneFrontLastLogCycle_ = std::numeric_limits<Uint32>::max();
    int zoneFrontTrooperDemand_ = 0; ///< Derived on the unit pass; also funds a missing infantry producer.
    /// Diagnostic only, not saved or consulted for orders: GarrisonHold kept a density-3 crew from a
    /// quiet release (0) or a Soldier replacement (1).
    std::array<Uint64, 2> zoneGarrisonHoldBlocked_{};
    std::array<Uint32, 2> zoneGarrisonHoldLastLog_ = {
        std::numeric_limits<Uint32>::max(), std::numeric_limits<Uint32>::max()};
    /// GarrisonGrowRelease (QuantBotGarrison.cpp), saved from SAVEGAMEVERSION_GARRISON_GROW_RELEASE
    /// because both decide later orders: the cycle each tracked lot of ours became quiet (no visible
    /// hostile within 12 tiles, no confirmed attack), and each lot the policy emptied so it can grow,
    /// with the crew that left. Contact returns up to that crew; density 3 or loss ends the rest.
    std::map<Uint32, Uint32> zoneGrowQuietSince_;
    std::map<Uint32, Uint32> zoneGrowResting_;
    void saveGarrisonGrowState(OutputStream& stream) const;
    void loadGarrisonGrowState(InputStream& stream);
    /// Diagnostic only, not saved or consulted for orders: density-3 holds (0), suppressed front
    /// refills (1) and suppressed front Trooper demand (2), with their last log cycles.
    struct ZoneGrowStats {
        Uint64 releases = 0, releasedMen = 0, ingressEnded = 0, returnOrders = 0, complete = 0;
        std::array<Uint64, 3> kept{};
        std::array<Uint32, 3> lastLog = {std::numeric_limits<Uint32>::max(), std::numeric_limits<Uint32>::max(),
                                         std::numeric_limits<Uint32>::max()};
    } zoneGrowStats_;
    /// Strict SquadOrders: reject an ordinary single whenever its squad is available; count only genuine
    /// observed-aircraft exceptions whose three-second income forecast cannot fund a squad.
    const char* squadOrderRefusal(const BuildPass& pass, const BuilderBase* builder, Uint32 item) const;
    Uint32 infantryOrderFor(const BuilderBase* builder, Uint32 single) const;
    bool infantrySingleEmergency(const BuildPass& pass, const BuilderBase* builder, Uint32 single) const;
    void planInfantrySquadSavings(BuildPass& pass);
    /// INFANTRY_MIX, once a game minute: the measured infantry share and its score (planUnitMix).
    void logInfantryMix(const BuildPass& pass, int bps, bool learning, int64_t reward, int64_t loss, int64_t score,
                        bool troopers);
    /// InfantryLanes: the producer infantry production needs (WOR once Troopers are fielded, else Barracks).
    Uint32 infantryLaneProducer() const;
    /// InfantryLanes: whether \a producer (set here) needs another lane, by the factory lane rule.
    bool infantryLaneBacklog(BuildPass& pass, Uint32& producer);
    void noteInfantryLaneOrdered(Uint32 producer);
    /// InfantryInMix is on and this is not Tornie content (its own infantry rules).
    bool cityInfantryShare() const;
    /// Preserve the original single's demand/admission when replacing it with a squad. Cash/accounting
    /// still charge the entire actual squad; this never permits falling back to an ordinary single.
    int infantryDemandValue(Uint32 item, int value) const;
    /// InfantryInMix: the first Barracks or WOR \a yard should build for a city house with a measured infantry
    /// share of 2% or more and neither; NONE_ID otherwise.
    Uint32 infantryFirstProducer(BuildPass& pass, const BuilderBase* yard) const;
    /// INFANTRY_LANE standing: a lane ordered by the rule now stands.
    void updateInfantryLanes();
    /// Logging state of the lines above only (no decision reads it); not saved.
    int infantryMixOpeningBps_ = -1;
    bool infantryMixLogged_ = false;
    Uint32 infantryMixLogCycle_ = 0;
    std::array<Uint32, 2> infantryLaneLogCycle_{};
    std::array<Uint32, 2> infantryLaneStateLogCycle_{}; ///< Sampled demand diagnostics only; not saved.
    /// InfantryLanes: the cycle each producer's lane rule has held since (0: not holding). Transient, like the
    /// factory lanes' busy counts it reads: after a load the clock restarts the same way on every peer.
    std::array<Uint32, 2> infantryLaneRuleSince_{};
    /// Lanes ordered by InfantryLanes not yet standing, and the producers counted last pass (Barracks, WOR).
    /// Read only for the INFANTRY_LANE standing line; not saved.
    std::array<int, 2> infantryLaneOrdered_{};
    std::array<int, 2> infantryLaneSeen_{};
    /// City redevelopment for land value (default off; QuantBotRedevelop.cpp, RedevelopmentPolicy.h):
    /// RoadLaneParks, LotParks and PollutionRelocation, each its own [Force Concentration] switch.
    void chooseYardRedevelopment(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// A redevelopment order followed from choice to placement to its effect on the lots it is for.
    struct RedevelopmentOrder {
        int kind = 0;
        Uint32 item = NONE_ID;
        Coord site = Coord::Invalid();
        Uint32 oldZone = NONE_ID;                    ///< PollutionRelocation: the zone to demolish once placed.
        Uint32 orderCycle = 0, placedCycle = 0;
        int harm = 0, newHarm = 0;                   ///< PollutionRelocation: harm to our lots at the old and new site.
        std::vector<std::pair<Coord, int>> lots;     ///< Affected own R/C lots and their land value at the order.
        std::vector<int> pollution;                  ///< Their pollution at the order.
    };
    std::vector<RedevelopmentOrder> redevelopmentOrders;  ///< Not saved (see QuantBotRedevelop.cpp).
    RedevelopmentPolicy::Activity redevelopmentActivity;
    Uint32 nextRelocationSearch = 0, nextParkSearch = 0;
    /// Set around PollutionRelocation's site search: Industrial siting then keeps clear of our homes.
    bool industrySeparationSearch = false;
    /// Sites Industrial zones were relocated away from, with the cycle (no new Industrial zone near them
    /// for RedevelopmentPolicy::kRelocatedFromMs). Not saved.
    std::vector<std::pair<Coord, Uint32>> relocatedFrom;
    bool nearRelocatedFrom(int x, int y) const;
    /// RoadLaneParks / LotParks: once a game second, an own Park whose open side neighbours no longer
    /// meet without it (later building closed the way round) is demolished and its tile made road.
    void keepParkPassages();
    bool parkKeepsUnitPassage(int x, int y) const;
    void noteRedevelopmentOrder(int kind, Uint32 item, Coord site, Uint32 oldZone, Coord effectCentre);
    void updateRedevelopmentOrders();
    void noteIndustryPlaced(Coord site);
    /// Footprint distance (Chebyshev, 1 = touching) from an Industrial zone at \a site to the
    /// nearest own R/C lot standing now; 1000000 when there is none.
    int industryHomeDistance(Coord site) const;
    void noteHomePlaced(Coord site);
    /// Whether a pending redevelopment order of \a item is waiting for \a site (the yard holds it).
    bool redevelopmentSiteHeld(Uint32 item, Coord site) const;
    std::vector<std::pair<Coord, int>> redevelopmentLots(Coord centre, int reach, Coord skip) const;
public:
    /// What the redevelopment switches did this game (SCENARIO_SWITCH_ACTIVITY, the probe).
    const RedevelopmentPolicy::Activity& getRedevelopmentActivity() const { return redevelopmentActivity; }
private:
    Coord findLaneParkSite(int* gain = nullptr);
    Coord findLotParkSite(int* gain = nullptr, bool* lotCleared = nullptr);
    bool findPollutionRelocation(Uint32& zoneID, Coord& site, int& harm, int& newHarm);
    int parkSourceLotGain(const DuneCity::ParkTerrainPolicy& terrain, int cx, int cy, int strength,
                          Coord skip = Coord::Invalid()) const;
    DuneCity::ParkTerrainPolicy knownParkTerrain() const;
    DuneCity::ParkTerrainPolicy plannedParkTerrain() const;
    bool parkKeepsPassage(int x, int y) const;
    bool turretClustersActive() const;
    int clusterTurretGoal() const;
    /// Our live or reserved turrets within kClusterReachTiles of one of our core buildings.
    int clusterTurrets() const;
    /// A legal Rocket Turret site beside the first core (yard, factories, refinery, port,
    /// repair yard, in that order) with fewer than kClusterPerCore turrets: packed next to
    /// the cluster's turrets, facing the observed front. One bounded window per core.
    /// With \a palaces, the cores are our Palaces and each takes kPalaceGuardTurrets Rocket Turrets (PalaceTurrets).
    Coord findClusterTurretLocation(bool palaces = false);
    void chooseYardTurretCluster(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// PalaceTurrets (default off): plan one Palace guard turret from spare cash into the
    /// TurretClusters pass fields when no cluster turret is planned.
    void planPalaceTurrets(BuildPass& pass);
    /// AirRaidTurrets (on by default; QuantBotAirDefencePolicy.h). Stefan, 2026-11-23: "also make
    /// the ai respond when being bombed by planes by having more turrets dispersed". This build
    /// pass's plan. It is scratch refilled by planAirRaidDefence every pass, like
    /// visibleGroundTurretThreats; what a save must keep is the house's own record
    /// (House::getAirRaid), which House saves.
    struct AirRaidPlan {
        bool active = false;     ///< bombed lately (or under threat) and the pace and caps allow an order this pass
        bool threat = false;     ///< not bombed lately: the order answers the threat alone (AirThreatTurrets)
        bool searched = false;   ///< the site search has run this pass
        bool ordered = false;    ///< a yard took the turret (or its Wind Trap) this pass
        int reserve = 0;         ///< cash that must remain after paying (QuantBotAirDefencePolicy::cashReserve)
        int uncovered = 0;       ///< own buildings with no own Rocket Turret within kCoverTiles, at the search
        bool nearHit = false;    ///< the chosen site serves a building in a recent hit's neighbourhood
        Coord site = Coord::Invalid();
    } airRaidPlan;
    /// Opens this pass's plan when the house was bombed lately and may order: the cheap checks
    /// only (switch, record, pace, caps) and the cash that has to remain.
    void planAirRaidDefence(BuildPass& pass);
    /// Outside city games: the next step towards a Rocket Turret against ornithopters, and its
    /// price. Scratch refilled by planOrnithopterDefence every pass.
    struct OrnithopterDefencePlan {
        bool attacked = false;       ///< an ornithopter hit the base lately and no Rocket Turret covers that place
        Uint32 yard = NONE_ID;       ///< the yard that takes the step; NONE_ID while a step is under way
        Uint32 item = NONE_ID;       ///< what it builds; NONE_ID with a yard = upgrade the yard
        int cost = 0;                ///< cash kept for the step
        Coord site = Coord::Invalid();   ///< the turret's tile; invalid = the ordinary turret search
    } ornithopterDefence;
    /// Stefan, 2026-12-28: "if you are being attacked by ornithopter build a fucking rocket turret
    /// to defend the area." While ornithopters hit the base, or an enemy has some and the house has
    /// no Rocket Turret, the price of the next step is kept from unit production.
    void planOrnithopterDefence(BuildPass& pass);
    /// Takes the planned step, or holds the yards until it is paid.
    void chooseYardOrnithopterDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// The structure this yard can order now on the way to \a item: the item itself or its first
    /// missing prerequisite. NONE_ID while that prerequisite is already on order, or without one.
    Uint32 nextUnlockStep(BuildPass& pass, const BuilderBase* yard, Uint32 item) const;
    /// AirThreatTurrets: another team can bomb this house (it has an Airport or has flown a city
    /// airplane, and City Plane Bombing is on).
    bool cityPlaneThreat() const;
    /// One Rocket Turret per pass across all yards at the plan's dispersed site, or the Wind Trap
    /// that powers it; from spare cash only, the yard never saves for it.
    void chooseYardAirRaidDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// A legal Rocket Turret tile within kSiteReachTiles of an own building that has no own
    /// Rocket Turret (standing or planned) within kCoverTiles: buildings near a recent bomb hit
    /// first, then the one farthest from the turrets; beside it the tile farthest from them.
    /// Invalid when every building is covered or no tile is legal. \a uncovered receives the
    /// number of uncovered buildings, \a nearHit whether the site serves a hit's neighbourhood.
    Coord findAirRaidTurretSite(int* uncovered = nullptr, bool* nearHit = nullptr);
    /// The order was accepted: the house's record, the decision trace and the match log line.
    void noteAirRaidTurretOrdered(BuildPass& pass, const BuilderTurn& turn, Coord site);
    /// AirportTurrets (default off; QuantBotAirDefencePolicy.h). This build pass's plan, scratch
    /// refilled by planAirportTurrets every pass: the ring counts come from the map and the
    /// reservations, so nothing here needs saving.
    struct AirportGuardPlan {
        bool active = false;     ///< switch on, city game with bombing, an Airport short of its ring
        bool searched = false;   ///< the site search has run this pass
        bool ordered = false;    ///< a yard took the turret (or its Wind Trap) this pass
        int reserve = 0;         ///< cash that must remain after paying (threatReserve)
        int airports = 0;        ///< own Airports
        int unguarded = 0;       ///< own Airports with fewer than kAirportGuardTurrets in their ring
        int ring = 0;            ///< ring turrets of the Airport the site serves, at the search
        int cost = 0;            ///< the chosen turret with its foundation
        Uint32 airport = NONE_ID;   ///< the Airport the site serves
        Coord site = Coord::Invalid();
    } airportGuardPlan;
    /// AirportTurrets switch, with the experiment-only DUNECITY_TEST_AIRPORT_TURRETS override.
    bool airportTurretsEnabled() const;
    void planAirportTurrets(BuildPass& pass);
    /// One Rocket Turret per pass across all yards at the ring site, or the Wind Trap that powers
    /// it; from cash beyond the economy's reserve only, the yard never saves for it.
    void chooseYardAirportTurrets(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// A legal Rocket Turret tile in the ring (QuantBotAirDefencePolicy::kAirportGuardReachTiles)
    /// of the first own Airport, by object id, short of its ring; invalid when every Airport has
    /// its ring or no tile is legal. \a airport and \a ring receive that Airport and its count.
    Coord findAirportGuardSite(Uint32* airport = nullptr, int* ring = nullptr, int* unguarded = nullptr);
    /// Rocket Turrets at the front: FrontTurrets, AdvancingTurrets, TurretCreep, RearTurretRetire
    /// and TurretDrill (all default off; TurretFrontPolicy.h, QuantBotTurretFront.cpp). The site
    /// comes from a scan every TurretFrontPolicy::kScanPeriodCycles and waits here for a yard;
    /// nothing is saved, a loaded game scans on its first pass.
    enum class TurretFrontMode { None, Reinforce, Creep, Advance, Drill };
    struct TurretFrontPlan {
        bool active = false;     ///< a site waits and this pass may order it
        bool ordered = false;    ///< a yard took the turret (or its Wind Trap) this pass
        int reserve = 0;         ///< cash that must remain after paying (threatReserve)
        TurretFrontMode mode = TurretFrontMode::None;
        Coord site = Coord::Invalid();
        Coord anchor = Coord::Invalid();  ///< attacked building (a) or the base's enemy-facing edge (b)
        int cover = 0;           ///< own turrets near the anchor at the scan
        int goal = 0;            ///< cover wanted there
        int attackValue = 0;     ///< (a) value of the attack served
        int forward = 0;         ///< (c) own turrets already in range of enemy buildings
        int edge = 0;            ///< the edge's distance to the nearest enemy building
        int armyLead = -1;       ///< (b) the army lead's distance to it (-1: not computed)
        int armyUnits = 0;       ///< (b) own ground combat units counted for the lead
        int drillBase = -1;      ///< (e) the enemy house whose base the drill builds into (-1: none)
    } turretFrontPlan;
    Uint32 turretFrontScanCycle = std::numeric_limits<Uint32>::max();
    Uint32 turretRetireBucket = std::numeric_limits<Uint32>::max();
    Uint32 turretLedgerBucket = std::numeric_limits<Uint32>::max();
    Uint32 turretStateBucket = std::numeric_limits<Uint32>::max();
    /// Every front order, followed until its turret stands at the site (placed) and has a unit as
    /// its target (engaged), or it is missed (TurretFrontPolicy::kPlaceTimeoutCycles): the
    /// activation counts of the match logs (TURRET_FRONT_PLACED/ENGAGED/MISSED, TURRET_FRONT_STATE)
    /// and of turret_front_probe. Logging only, not saved.
    struct TurretFrontOrder {
        Coord site = Coord::Invalid();
        TurretFrontMode mode = TurretFrontMode::None;
        Uint32 cycle = 0;
        Uint32 turret = NONE_ID;
    };
    std::vector<TurretFrontOrder> turretFrontOrders;
    struct TurretFrontCounts { int ordered = 0, placed = 0, engaged = 0, missed = 0; };
    std::array<TurretFrontCounts, 5> turretFrontCounts{};   ///< by TurretFrontMode
    bool turretDrilling = false;                              ///< (e) the last scan found a drill site
    int turretRetired = 0;                                    ///< (d) turrets sold or demolished
    /// Why a waiting front site was not ordered on a pass (no silent override; TURRET_FRONT_STATE):
    /// the yard never reached the front step, it already had an item, turrets were not buildable,
    /// the site went, power, or funds.
    enum TurretFrontBlock { BlockNotReached, BlockYardBusy, BlockUnavailable, BlockSiteGone, BlockPower, BlockFunds, BlockCount };
    std::array<int, BlockCount> turretFrontBlocked{};
    bool turretFrontYardSeen = false;                         ///< chooseYardTurretFront ran this pass
    void trackTurretFrontOrders(Uint32 now);
    /// The TURRET_FRONT rule name of an order's mode (front_reinforce, turret_creep, ...).
    static const char* turretFrontRule(TurretFrontMode mode);
    void logTurretFrontState(Uint32 now);
    /// The four switches, each with an experiment-only DUNECITY_TEST_* override (0 or 1).
    bool frontTurretsEnabled() const;
    bool advancingTurretsEnabled() const;
    bool turretCreepEnabled() const;
    bool rearTurretRetireEnabled() const;
    bool turretDrillEnabled() const;
    void planTurretFront(BuildPass& pass);
    void scanTurretFront(BuildPass& pass, bool reinforce, bool advance, bool creep, bool drill, bool retireDue);
    /// One Rocket Turret per pass across all yards at the waiting site, or the Wind Trap that
    /// powers it; from cash beyond the economy's reserve only.
    void chooseYardTurretFront(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// TurretDrill: a drill order whose turret is not up yet stands at \a site, and the drill's last
    /// scan found a site (it is still drilling).
    bool drillOrderWaiting(Coord site) const;
    /// TurretDrill: for the finished turret of the drill order at \a blocked, whose site the yard refused
    /// at placement, the drill's waiting site, checked as a stored site is; the order moves with it.
    /// Invalid while none waits: the turret waits for the next scan (kDrillScanPeriodCycles) instead of
    /// the city turret search, which put 22-37 drill turrets a game 15 tiles or more from the mass.
    Coord takeDrillSite(Coord blocked);
    /// TURRET_LEDGER: every city house's turret count and upkeep, every two game minutes.
    void logTurretLedger(Uint32 now);
    /// InfantryBeachhead (default off; QuantBotBeachhead.cpp). Stefan, 2026-11-29: "you can use infantry
    /// to capture enemy buildings on different rock formations and use them as a beachhead to grow a
    /// base of rocket turrets and other buildings to capture the terrain". A rock formation is a
    /// 4-connected area of rock and slab (as onOwnRockFormation). The unit pass sends two free
    /// Troopers/Soldiers, fit to go and with a straight way clear of observed enemy fire, to a lightly
    /// defended enemy zone on a formation where the house has no building; a formation without our
    /// Construction Yard where we hold a captured zone is a beachhead, and the yards build Rocket
    /// Turrets there first, then zones. Nothing here is saved:
    /// a loaded game relabels the terrain and starts a new mission the same way on every peer.
    /// A custom city game outside every campaign: where the switch acts and the state line is logged.
    bool beachheadCityGame() const;
    bool infantryBeachheadEnabled() const;
    void updateInfantryBeachhead();
    void planInfantryBeachhead(BuildPass& pass);
    /// One beachhead order per scan across all yards: the waiting Rocket Turret (or the Wind Trap that
    /// powers it) or zone, at its site.
    void chooseYardInfantryBeachhead(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// What the house holds on one formation, with the turrets and zones its yards hold sites for there.
    struct BeachheadHold {
        int structures = 0, yards = 0, zones = 0, captured = 0, turrets = 0, rockTiles = 0;
        int pendingTurrets = 0, pendingZones = 0;
        Coord low = Coord::Invalid(), high = Coord::Invalid();   ///< bounds of our buildings there
        std::vector<std::pair<Coord, Coord>> zoneRects;          ///< our zones there (origin, size)
    };
    void refreshBeachheadFormations(Uint32 now);
    int beachheadFormationAt(int x, int y) const;
    int beachheadFormationOf(Coord origin, Coord size) const;
    std::map<int, BeachheadHold> surveyBeachheadFormations() const;
    bool isBeachhead(int formation, const BeachheadHold& hold) const;
    /// The best legal site for the next Rocket Turret (zone) there; @a rtRefused is set when Stefan's Rocket
    /// Turret range rule refused a site every other test passed.
    Coord findBeachheadTurretSite(int formation, const BeachheadHold& hold, bool* rtRefused = nullptr);
    Coord findBeachheadZoneSite(int formation, const BeachheadHold& hold, bool* rtRefused = nullptr);
    void trackBeachheadOrders(Uint32 now);
    void logBeachheadState(Uint32 now, const std::map<int, BeachheadHold>& held) const;
    std::vector<Uint32> beachheadLabels_;          ///< formation label of every tile, 0 off rock
    std::vector<int> beachheadFormationTiles_;     ///< tiles of each label
    std::vector<int> beachheadFormationKey_;       ///< each label's first tile index: its name in the logs
    Uint32 beachheadLabelsCycle_ = std::numeric_limits<Uint32>::max();
    /// One crew member's way to the zone, for the abandoned line: where it was last seen on its way, its
    /// distance to the zone then (tenths of a tile), its health (percent) and the visible enemy fighters
    /// within kGuardRadius of it then, and why and when it left the way (fate null while it is on it).
    struct BeachheadCrewWatch {
        Coord last = Coord::Invalid();
        int left10 = -1, health = 0, nearEnemies = 0;  // not "near": a Windows header macro
        const char* fate = nullptr;
        Uint32 left = 0;
    };
    struct BeachheadMission {
        bool active = false;
        Uint32 zone = NONE_ID, cycle = 0;
        int formationKey = -1, zoneHouse = -1;
        std::array<Uint32, 2> crew{{NONE_ID, NONE_ID}};
        std::array<BeachheadCrewWatch, 2> watch{};
    } beachheadMission_;
    /// The Zone Garrisons pass ended @a unit's Capture order (@a why, a literal): a crew member keeps it.
    void noteBeachheadCrewEnded(Uint32 unit, const char* why);
    /// Formations our missions captured on: a beachhead made there was made by an order (log only).
    std::set<int> beachheadCapturedKeys_;
    /// Where the scans without a mission stopped (cumulative, on the state line): scans, free soldiers
    /// refused as hurt or under enemy fire, scans without a fit soldier, the enemy zones they saw, each
    /// zone's first refusal, and lightly defended zones no fit soldier had a clear way to.
    struct BeachheadFunnel {
        int scans = 0, crewUnfit = 0, noCrew = 0, zones = 0, offRock = 0, ownRock = 0, smallRock = 0, held = 0,
            retry = 0, unreachable = 0, noSide = 0, turret = 0, guarded = 0, wayUnsafe = 0;
    } beachheadFunnel_;
    /// Build-out needs that found no legal site, and those of them where the Rocket Turret range rule
    /// (protocol 252) refused a site every earlier test had passed (cumulative, on the state line).
    int beachheadNoSite_ = 0, beachheadRtRefused_ = 0;
    std::map<Uint32, Uint32> beachheadRetryAfter_;  ///< zone -> cycle it may be tried again
    Uint32 beachheadNextMission_ = 0;
    std::set<int> beachheadKnown_;                  ///< formation keys that are beachheads
    struct BeachheadPlan {
        bool active = false, ordered = false, turret = false;
        int formationKey = -1, reserve = 0, turrets = 0, zones = 0;
        Coord site = Coord::Invalid();
    } beachheadPlan_;
    Uint32 beachheadScanCycle_ = std::numeric_limits<Uint32>::max();
    struct BeachheadOrder { Coord site; Uint32 item; int formationKey; Uint32 cycle; };
    std::vector<BeachheadOrder> beachheadOrders_;   ///< logging only: placed or missed
    struct BeachheadCounts {
        int orders = 0, captured = 0, abandoned = 0, made = 0, lost = 0;
        int turretsOrdered = 0, turretsPlaced = 0, zonesOrdered = 0, zonesPlaced = 0, missed = 0;
    } beachheadCounts_;
    Uint32 beachheadStateBucket_ = std::numeric_limits<Uint32>::max();
    /// ExtraAirports (default off; CityAircraft::extraAirportPays). This build pass's plan, scratch
    /// refilled by planExtraAirport every pass from the house's own plane record; nothing is saved.
    struct ExtraAirportPlan {
        bool active = false;          ///< switch on and another Airport would repay its price
        bool ordered = false;         ///< a yard took the Airport this pass
        int airports = 0;             ///< own Airports, standing and queued
        int flightsEnded = 0;         ///< own plane flights that have ended
        int64_t valuePerFlight = 0;   ///< combat record of the plane over its ended flights, credits
        int reserve = 0;              ///< cash that must remain after paying
    } extraAirportPlan;
    /// ExtraAirports switch, with the experiment-only DUNECITY_TEST_EXTRA_AIRPORTS override.
    bool extraAirportsEnabled() const;
    void planExtraAirport(BuildPass& pass);
    /// One more Airport per pass across all yards while extraAirportPlan is active: from spare cash
    /// only, never saved for, with power to run it and a site for it.
    void chooseYardExtraAirport(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// MassHold: health-weighted value of our live (Rocket Turrets: powered) turrets within
    /// kMassTurretSupportTiles of \a building.
    int64_t turretSupportNear(const ObjectBase* building) const;
    /// MassHold: free troops (\a ids) not yet at the home rally walk there in Area Guard;
    /// returns how many were ordered.
    int gatherHeldMass(const std::vector<Uint32>& ids);
    /// MassHold applies: the switch is on and this is a city skirmish game (city simulation on,
    /// custom game), the economy package's scope (docs/formations.md, "Default-change checks").
    bool massHoldActive() const;
    /// Directed waves (CounterPunch / LeaderRaid / GangUpLeader, default off; docs/formations.md
    /// "Counter-punch, leader raids and ganging up"). Derived from live state and the saved wave,
    /// defence and sighting state at each attack check; nothing new is saved.
    struct DirectedWave {
        int team = -1;              ///< Target team, -1 for the ordinary wave objective.
        bool bypass = false;        ///< Skip the army threshold, wave readiness, bundle and outnumbered gates.
        bool watch = false;         ///< A window may open soon: recheck the attack in 15 s.
        const char* kind = "";
        int64_t own = 0, leader = 0, others = 0, guard = 0, away = 0;
    };
    bool directedWaveSwitches() const;
    DirectedWave directedWave() const;
    DirectedWave pendingDirected;               ///< attack()'s verdict for its own launchGroundHunt()
    Uint32 pendingDirectedCycle = std::numeric_limits<Uint32>::max();
    /// Net-income buckets, a legal next technology and its bounded savings plan.
    bool simpleTechPolicyActive() const;
    bool mcvRushStart() const;
    bool mcvRushFirstWaveActive() const;
    bool mcvRushGarrisonActive() const;
    Coord mcvRushHome() const;
    int mcvRushVisibleThreatValue() const;
    int mcvRushHomeUnitValue(const UnitBase* unit, Coord home) const;
    int mcvRushHomeArmyValue() const;
    void maintainMcvHomeGuard();
    bool rushReadyFactoryStart() const;
    bool rushThirdRefineryActive(const BuildPass& pass) const;
    bool rushThirdRefineryHold(const BuildPass& pass) const;
    bool rushThirdRefineryInteriorSite(Uint32 item) const;
    /// Whether \a item, a refinery, may stand away from the sand. With a costlyEconomy() any house may
    /// once no site by the sand is left: a base on a rock plateau earned from one refinery for ever.
    bool refineryInteriorSiteAllowed(Uint32 item) const;
    /// costlyEconomy(): light vehicles are behind their share of the unit mix and there is money for one factory only.
    bool lightVehiclesFirst(const BuildPass& pass) const;
    /// costlyEconomy(): the base in order - two refineries, wind trap, Light Factory, harvesters, Heavy
    /// Factory, then refineries, Radar, Repair Yard and Hi-Tech as the army grows. Light vehicles used to
    /// eat every credit above 700, so the 1,000-credit Heavy Factory was never affordable.
    void planCostlyOpening(BuildPass& pass);
    /// costlyEconomy(): the factory of this house that makes its harvesters, or ItemID_Invalid if it has none.
    int harvesterFactory() const;
    void chooseYardCostlyOpening(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Opening refineries and wind traps go on bare rock: the engine repairs a building of more than 512
    /// hit points for free, and their concrete left the house a few credits short of its next building,
    /// which then waited 7,000 cycles for the first harvest.
    bool costlyOpeningBare(Uint32 item) const;
    bool rushTransportDelayActive(int completedArmyValue) const;
    bool rushOpeningActive(int completedArmyValue) const;
    bool rushStartKitAllowsOpening() const;
    bool rushFirstWaveActive() const;
    int64_t rushFirstWaveReadiness(int64_t required) const;
    bool rushWaveDefenceActive() const;
    bool rushWaveDefenceAllowsLaunch(const std::vector<Uint32>& selected, const ObjectBase* objective) const;
    bool rushPurchaseAdmitted(const BuildPass& pass, Uint32 item) const;
    bool buildRushArmy(BuildPass& pass, BuilderTurn& turn);
    bool buildFreeWorm(BuildPass& pass, BuilderTurn& turn);
    void planTechSavings(BuildPass& pass);
    /// DuneCity campaign goals: keep a treasury goal's bank (docs/city-campaign.md).
    void planMissionObjectives(BuildPass& pass);
    bool spendingEmergency(BuildPass& pass, Uint32 item);
    bool incomeTechAdmits(BuildPass& pass, Uint32 item, int cost, bool upgrade = false);
    bool spendingAdmits(BuildPass& pass, Uint32 item, int cost, bool upgrade = false);
    static size_t compositionSlot(Uint32 item);
    /// The unit types that share mix slot \a slot under the active mod, the kMixItems one first.
    static std::vector<Uint32> mixSlotItems(size_t slot);
    /// List value of the fielded and queued units of mix slot \a slot.
    int64_t mixSlotValue(const BuildPass& pass, size_t slot) const;
    /// A unit type, its share of the army in basis points and the value of it fielded and queued.
    struct MixChoice { Uint32 item; int targetBps; int64_t value; };
    /// The type of mix slot \a slot that \a builder should make next (nullptr: any factory of the house).
    MixChoice mixItem(const BuildPass& pass, size_t slot, const BuilderBase* builder) const;
    /// Divides \a items by combat reward per value lost, exactly as the mix divides the slots, and returns
    /// the \a offered type furthest below its share.
    /// \param shares, measured  if given, receive each item's part of 10000 and its score
    MixChoice measuredChoice(const BuildPass& pass, const std::vector<Uint32>& items, const std::vector<bool>& offered,
                             UnitMixPolicy::Mix* shares = nullptr, UnitMixPolicy::Weights* measured = nullptr) const;
    /// Records the types behind the allocation snapshot's slots for the Stats window.
    void recordAllocatedTypes(const BuildPass& pass);
    bool compositionAdmits(BuildPass& pass, Uint32 item);
    /// Scores every producer's candidate purchases.
    void planCapitalCandidates(BuildPass& pass);
    void planVanillaBoldCapital(BuildPass& pass);
    bool vanillaBoomAdmits(BuildPass& pass, Uint32 item);
    bool vanillaBoomUpgradeAdmitted(BuildPass& pass, const BuilderBase* builder);
    /// Chooses the protected capital purchase for this pass.
    void chooseCapitalPlan(BuildPass& pass);
    /// Orders this pass's producers.
    void planBuildOrder(BuildPass& pass);
    /// Records what the capital plan achieved.
    void traceCapitalOutcome(BuildPass& pass);
    /// Match option and hashed policy switch; never consumes RNG or adds saved AI state.
    bool researchLabPolicyActive() const;
    /// Stefan, 2026-11-29: Civ Wars "is really just dune city mod with a different map seeding to
    /// start and research at beginning" ... "plus research on". Its research is its own (generated
    /// match or CivWars mod): never Dune City's deferral (CityResearchOrder) or income pacing of its
    /// Lab and studies (CityCapitalPacing), and a tax-covered city funds them from cash in hand
    /// without the working reserve (canFundTechInvestment). Every other Dune City AI rule applies.
    bool civWarsResearch() const;
    /// AiSteadyResearch (Stefan, 2026-11-30: "i started at level 6 and no house is researching"): a Custom,
    /// non-campaign house under the Research Lab rule researches to tech 9 as required technology, through
    /// fighting at its base, never deferred (CityResearchOrder) or income-paced (CityCapitalPacing).
    bool steadyResearch() const;
    /// AiSteadyResearch with Technology Installments: a study takes nothing up front, so it needs no price
    /// test and no savings, only a ready economy and an active Lab.
    bool steadyResearchInstallments() const;
    /// AiSteadyResearch economy (Main, 2026-11-30): cash in hand covers the Lab still to be built, the next
    /// study and the research reserve, with or without spice or tax income.
    bool steadyResearchFunded(BuildPass& pass);
    /// Break ordinary fleet/crime research vetoes; Civ Wars always retains progression.
    bool researchRequired(const BuildPass& pass) const;
    void planCityResearchOrder(BuildPass& pass);
    bool techInvestmentReady(BuildPass& pass);
    bool economyReadyForCapital(BuildPass& pass);
    bool canFundWorkingCapital(BuildPass& pass, int cost, Uint32 supplier);
    bool cityOpeningCapitalFunded(BuildPass& pass, int cost, Uint32 supplier);
    bool canFundProductionUpgrade(BuildPass& pass, const BuilderBase* builder);
    /// Reserve required technology before repeatable orders spend its capital.
    void planTechResearch(BuildPass& pass);
    /// Preserve working capital, protected purchases and existing production runway.
    bool canFundTechInvestment(BuildPass& pass, int cost);
    /// Required progression researches before producers; legacy optional policy afterward.
    void startTechResearch(BuildPass& pass);
    // Planning helpers shared by the producers and yards (QuantBotBuild.cpp).
    bool openingFleetIncomplete(const BuildPass& pass) const;
    bool economyRecoveryActive(const BuildPass& pass) const;
    bool cashFactoryDue(BuildPass& pass, const BuilderBase* yard);
    bool facesLargerEnemyTeam() const;
    bool openingWorkersNeeded(BuildPass& pass);
    int harvesterInvestmentReserve(BuildPass& pass);
    bool campaignEconomySupport() const;
    bool campaignHelperPowerPaybackActive() const;
    bool vanillaCustomEconomy() const;
    int powerPaybackMinutes() const;
    /// CampaignHelperNoConcrete (default on) applies: the switch is read first, so with it off
    /// nothing else is evaluated. This house then orders no slab and plans no foundation.
    bool campaignHelperNoConcrete() const;
    /// The same for one building: false for a production building while
    /// CampaignHelperFactoryConcrete keeps its foundation.
    bool campaignHelperNoConcrete(Uint32 item) const;
    /// CampaignHelperBeeline: whether the unfinished opening ladder admits this purchase (its goal,
    /// a missing prerequisite at any depth, the first windtrap, or a harvester while fewer than two
    /// exist). Callers test pass.campaignHelperBeeline first.
    bool campaignHelperBeelineAdmits(const BuildPass& pass, Uint32 item) const;
    /// CampaignHelperBeeline: a builder upgrade is admitted only when the goal or one of its missing
    /// prerequisites needs that builder's next level. Callers test pass.campaignHelperBeeline first.
    bool campaignHelperBeelineAdmitsUpgrade(const BuildPass& pass, const BuilderBase* builder) const;
    int campaignRefineryReplacementCost(BuildPass& pass);
    bool needsFirstTransport(BuildPass& pass);
    static int initialCityPopulation(Uint32 item);
    bool cityAdmitsStructure(BuildPass& pass, Uint32 item);
    AITelemetry::Record decisionState(BuildPass& pass);
    bool campaignPowerNeeded(BuildPass& pass, int nextDemand);
    bool powerGenerationPending(BuildPass& pass);
    Uint32 chooseCityZone(BuildPass& pass, const BuilderBase* builder, bool bootstrap, bool missingOnly = false);
    bool canBuildMilitaryVehicle(BuildPass& pass, const BuilderBase* factory);
    CivicPlan planCivicForYard(BuildPass& pass, const BuilderBase* yard);
    void forecastSpiceTrip(BuildPass& pass, Coord site);
    /// CityRefineryLogistics: called only after safety accepts an established return.
    bool balanceRefineryReturn(const Harvester* harvester);
    /// Derived drop-off membership only; bookings stay live after every immediate order.
    Uint32 refineryReturnDropoffsCycle = std::numeric_limits<Uint32>::max();
    std::vector<Uint32> refineryReturnDropoffs;
    /// Telemetry debounce only, never read by placement or return decisions.
    std::array<Coord, 2> refinerySpiceSiteTrace{{Coord::Invalid(), Coord::Invalid()}};
    int workerAnnualIncome(BuildPass& pass);
    bool factoryPrefersHarvester(BuildPass& pass, const BuilderBase* factory);
    int cityHarvesterReplacementFloor(BuildPass& pass);
    bool cityHarvesterReplacementFactoryReady(BuildPass& pass);
    bool buildCityHarvesterReplacement(BuildPass& pass, BuilderTurn& turn);
    Uint32 chooseCityEconomy(BuildPass& pass, const BuilderBase* builder, bool opening);
    bool infantryQuotaAdmits(BuildPass& pass, int value, Uint32 item = NONE_ID);
    bool cityInfantryItem(BuildPass& pass, Uint32 item);
    bool troopContentExists(BuildPass& pass, const BuilderBase* builder);
    int rocketMen(Uint32 item) const;    // Rocket Troopers that walk out of an order for this item
    bool trooperOrderAdmitted(BuildPass& pass, Uint32 item, int value);
    Uint32 supportTrooperOrder(BuildPass& pass, const BuilderBase* builder, int money, int target);
    Uint32 trooperInfrastructureItem(BuildPass& pass, const BuilderBase* yard, bool requireCash);
    static int purchasePrice(const BuilderBase* builder, Uint32 item);
    QuantBotFoundationPolicy::Plan foundationPlan(const BuilderBase* builder, Uint32 item, Coord site, const std::vector<Uint32>& clearedZones = std::vector<Uint32>{});
    std::vector<QuantBotFoundationPolicy::SlabOrder> foundationOrders(const BuilderBase* builder, Uint32 item, Coord site);
    Coord firstRefineryBridgeSlab(const BuilderBase* builder, int budget, Coord& refinery, int& steps, int& cost);
    Sint32 repairPrice(const StructureBase* structure);
    bool repairPolicyMaintains(BuildPass& pass, const StructureBase* structure);
    bool canFundCapacityMcv(BuildPass& pass, int price, Uint32 supplier);
    Uint32 affordableCityZone(BuildPass& pass, const BuilderBase* builder, int budget);
    int buildingCapitalCost(BuildPass& pass, Uint32 item);
    int cityBuildTicks(BuildPass& pass, Uint32 item);
    bool cityBootstrapNeeded(BuildPass& pass);
    PlacementPurpose cityPlacementPurpose(BuildPass& pass, Uint32 item);
    int cityBootstrapReserve(BuildPass& pass);
    int coreCoverageShortfall(BuildPass& pass);
    Uint32 storageExpansionItem(BuildPass& pass, const BuilderBase* builder);
    int proactiveCoverageShortfall(BuildPass& pass);
    bool proactiveSavingHold(BuildPass& pass, int price);
    bool capitalPending(BuildPass& pass);
    int capitalReserve(BuildPass& pass, Uint32 builder);
    // One producer's turn (QuantBotBuildProducers.cpp).
    /// Repairs a damaged structure under the repair policy.
    void buildRepair(BuildPass& pass, const StructureBase* pStructure);
    /// One producer's turn: shared rules, then its type's handler.
    bool buildColonistTurret(BuildPass& pass, BuilderTurn& turn);
    bool buildColonistTransport(BuildPass& pass, BuilderTurn& turn);
    void buildProducer(BuildPass& pass, const StructureBase* pStructure);
    bool buildTechSavings(BuildPass& pass, BuilderTurn& turn);
    /// Per-builder bookkeeping and status telemetry.
    void beginBuilderTurn(BuildPass& pass, BuilderTurn& turn);
    /// Starport MCV recovery; true ends the turn.
    bool recoverBuilderConstruction(BuildPass& pass, BuilderTurn& turn);
    /// Bulk-slab yard upgrade; true ends the turn.
    bool upgradeYardForConcrete(BuildPass& pass, BuilderTurn& turn);
    bool campaignHelperTimedYardUpgrade(BuildPass& pass, BuilderTurn& turn);
    bool enemyAirCapable() const;
    /// Campaign repair capacity; true ends the turn.
    bool buildCampaignRepairYard(BuildPass& pass, BuilderTurn& turn);
    /// Withholds the cash this builder must not spend.
    void reserveBuilderCash(BuildPass& pass, BuilderTurn& turn);
    /// Capital and low-priority unit purchases; true ends the turn.
    bool buildCapitalUnits(BuildPass& pass, BuilderTurn& turn);
    /// Light factory production.
    void buildLightFactory(BuildPass& pass, BuilderTurn& turn);
    /// WOR production.
    void buildWOR(BuildPass& pass, BuilderTurn& turn);
    /// Barracks production.
    void buildBarracks(BuildPass& pass, BuilderTurn& turn);
    /// High-tech factory production.
    void buildHighTechFactory(BuildPass& pass, BuilderTurn& turn);
    /// Heavy factory production.
    void buildHeavyFactory(BuildPass& pass, BuilderTurn& turn);
    /// Starport purchases.
    void buildStarPort(BuildPass& pass, BuilderTurn& turn);
    bool produceItemWithLogging(BuildPass& pass, BuilderTurn& turn, Uint32 itemID, int sourceLine, const char* rule = "unit_mix_or_prerequisite");
    bool campaignYardUpgradeReady(BuildPass& pass, const BuilderBase* builder);
    bool upgradeWithLogging(BuildPass& pass, BuilderTurn& turn, int sourceLine);
    bool queueFoundedStructure(BuildPass& pass, BuilderTurn& turn, Uint32 item, int sourceLine, const char* rule="campaign_rebuild");
    bool queueCampaignWindtrap(BuildPass& pass, BuilderTurn& turn, int nextDemand);
    Uint32 economicGenerator(BuildPass& pass, BuilderTurn& turn);
    // A construction yard's turn (QuantBotBuildYard.cpp).
    /// A construction yard's turn: selection, ordering and placement.
    void buildConstructionYard(BuildPass& pass, BuilderTurn& turn);
    /// Production lane backlogs for the yard's factory rules.
    void planYardLanes(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Yard status logging.
    void traceYardStatus(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Legacy campaign rebuild list; true ends the turn.
    bool buildCampaignYard(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Rule-ordered structure selection and ordering; true ends the turn.
    bool buildCustomYard(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Selection state, storage priority and protected growth.
    void startYardSelection(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Turret goals and counter-air defence.
    void chooseYardAirDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Essential infrastructure, power recovery and economic generation.
    void chooseYardEssentials(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// VanillaCoreDefence: at most one Gun/Rocket Turret per pass for the most threatened short core.
    void chooseYardVanillaCoreDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// No-spice opening, civics, services and the seed economy.
    void chooseYardCityFoundations(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Core protection, power reserve, reactor and production recovery.
    void chooseYardCoreEconomy(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// CampaignHelperBeeline: the opening ladder's next step owns the yard, saving for it if short.
    void chooseYardHelperBeeline(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// City opening refineries, zones, vehicle factory and first transport.
    void chooseYardCityOpening(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Crime services, refineries and repair support.
    void chooseYardServicesAndRefineries(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Tech progression, production lanes, starport, radar and light factory.
    void chooseYardProductionLanes(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Barracks, repair yard, yard upgrade, turrets and factories.
    void chooseYardMilitaryInfrastructure(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Queues one founded lab or its power supply, after essentials and before optional tech.
    bool buildResearchLab(BuildPass& pass, BuilderTurn& turn);
    /// IX, heavy factory expansion, refineries and repair expansion.
    void chooseYardTechAndExpansion(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Crime service, palace, vanilla defences, battery and zones.
    void chooseYardCivicAndDefence(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Power investment, deduplication, retries and budget checks.
    void vetYardChoice(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Sites and orders the chosen structure; true ends the turn.
    bool placeYardChoice(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Spare-capacity zoning and concrete.
    void useSpareYardCapacity(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// Places a finished structure; true ends the turn.
    bool placeYardStructure(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn);
    /// AiCancelStuckBuild: the yard's finished building is cancelled through the ordinary cancel/refund
    /// path (Player::doCancelItem) and its site plans dropped, so the yard goes on with its queue.
    void cancelStuckBuild(BuildPass& pass, YardTurn& yardTurn, const char* reason);
    /// AiPlanBuilding: how many orders the yard may hold before its planner runs again. 1, or
    /// AiPlanBuildingAhead while every order in it is a plan of ours still to be finished.
    int yardOrderSlots(const BuilderBase* yard) const;
    /// AiPlanBuilding: plans the yard's building on site as a human plans one (Player::doReservePlacement).
    /// False: the plan was refused and the building is ordered as before.
    bool planBuilding(BuildPass& pass, BuilderTurn& turn, Uint32 item, Coord site, const char* rule);
    /// AiPlanBuilding: reports plans the yards finished, dates stale plans and cancels those stale for
    /// AiPlanBuildingStaleSeconds (Player::doCancelReservation). Once a build pass.
    void managePlans(BuildPass& pass);
    /// Bookkeeping and the AI_PLACED line for a building of ours just placed, by the yard's
    /// placement (placeYardStructure) or by the engine on its plan (managePlans).
    void notePlaced(BuildPass& pass, Uint32 yardID, Uint32 item, Coord location, bool threatTolerant,
                    int orderSeconds, bool plan);
    bool onInstallments(BuilderTurn& turn, Uint32 item);
    bool hasPowerBufferForTurret(BuildPass& pass);
    void selectCrimeService(BuildPass& pass, BuilderTurn& turn, YardTurn& yardTurn, const char* rule);
    bool starportUnlocks(BuildPass& pass, BuilderTurn& turn, Uint32 goal);
    /// Fires a ready palace weapon: summon/saboteur, or the Death Hand at the largest enemy base.
    void firePalaceWeapon(const Palace* pPalace);
    /// Cash a house keeps, beyond this pass's reserves, after paying for a city airplane.
    static constexpr int kCityAirplaneCashFloor = 3000;
    /// City Plane Purchase: buys a city airplane at each own Airport that can sell one, from
    /// what this pass left over (QuantBotBuild.cpp).
    void buyCityAirplanes(BuildPass& pass);
    /// PlaneSpam: the army cannot take this pass's money. `capped`: the queue-inclusive army is at
    /// its military budget; `stalled`: every own military producer is busy, or the house has none.
    bool planeSpamArmyHeld(const BuildPass& pass, bool& capped, bool& stalled) const;
    /// Planes PlaneSpam bought (match log and probes only; not saved, no effect on play).
    Uint64 planeSpamBuys_ = 0;
    /// Minute of the last CITY_PLANE_SPAM_HELD line (log only; not saved, no effect on play).
    Uint32 planeSpamHeldLogMinute_ = std::numeric_limits<Uint32>::max();
    /// The reserve the last buyCityAirplanes pass kept after a plane (probes only; not saved, no effect on play).
    int cityPlaneReserve_ = 0;
    /// PlaneSpam's economy gate: no zone kind the city's growth target still admits
    /// (cityAdmitsStructure) has a legal site (findPlaceLocation). True outside Dune City.
    bool cityBuiltOutForPlanes(BuildPass& pass);
    /// The house's cumulative income: spice harvested plus city tax received (whole credits).
    int64_t planeSpamIncome() const;
    /// This house's plane spend in the current ten-minute window (SAVEGAMEVERSION 9918).
    DuneCity::CityAircraft::PlaneSpamWindow planeSpamWindow_{};
    void savePlaneSpamWindow(OutputStream& stream) const;
    void loadPlaneSpamWindow(InputStream& stream);
    /// The Fighter role's build-phase work instead of build(): retreat point and palace weapons.
    void fighterPass();
    void attack(int militaryValue);
    void manageCityBuilding();
    std::map<Uint32,Uint32> roadRedirectRetryCycle;
    Coord findFinishedRoadSite(const BuilderBase* yard);
    std::vector<std::pair<int,int>> cityRoadRepairSites();
    int queueCityRoadRepairs(const BuilderBase* yard, int limit);

    Sint32 cityBuildTimer = 0;
};

#endif //QuantBot_H
