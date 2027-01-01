// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RAZORAIPLAYER_H
#define RAZORAIPLAYER_H

#include <players/Player.h>
#include <DataTypes.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>

#include <vector>

class BuilderBase;
class ConstructionYard;
class House;
class MCV;
class ObjectBase;
class StructureBase;
class UnitBase;

/**
 * Razor AI Player — faithful port of the Mega Drive "Dune: Razor Missions" (R82 V25)
 * ROM AI, using tables extracted straight from the ROM in RazorAIRomData.h:
 * - Four ROM difficulties (Easy, Normal, Hard, Brutal) with exact ROM harvest scaling
 *   and attack wave staging thresholds.
 * - 50-slot rebuild queue with Refinery > Heavy Factory > FIFO priority and concrete-first slabs.
 * - Razor tech-tree base building for skirmish and MCV-start missions.
 * - Exact ROM reverse-order unit production with 25% early-pick and ROM build priorities,
 *   Carryall/Combat-Air/Harvester/MCV limits, and MCV CY recovery.
 * - Staged AreaGuard->Hunt attack waves, base-attack defense scrambles, ROM target priorities,
 *   and Palace superweapon auto-fire.
 */
class RazorAIPlayer : public Player {
public:
    enum class Difficulty : Uint8 {
        Easy = 0,
        Normal = 1,
        Hard = 2,
        Brutal = 3
    };

    RazorAIPlayer(House* associatedHouse, const std::string& playername, Difficulty difficulty);
    RazorAIPlayer(InputStream& stream, House* associatedHouse);
    ~RazorAIPlayer() override;

    void save(OutputStream& stream) const override;
    void update() override;

    void onObjectWasBuilt(const ObjectBase* pObject) override;
    void onDecrementStructures(int itemID, const Coord& location) override;
    void onCapturedStructureLost(int itemID, const Coord& location) override;
    void onDamage(const ObjectBase* pObject, int damage, Uint32 damagerID) override;

    /// Queue a scripted base building from [PLANNED_STRUCTURES] (ROM health==0 entries).
    void addPlannedStructure(int itemID, const Coord& location);

    Difficulty getDifficulty() const { return difficulty; }
    size_t getRebuildQueueSize() const { return rebuildQueue.size(); }
    size_t getCombatTeamCount() const { return combatTeams.size(); }

    /// ROM 0x25368 harvest credit rate (tenths of normal; player = 10).
    int getHarvestRateTenths() const;
    /// The rate of any house, whoever plays it.
    static int harvestRateTenths(const House& house);

    static int romUnitIdForItem(Uint32 itemID);
    static Uint32 itemForRomUnitId(int romId);
    static int romStructureIdForItem(Uint32 itemID);
    static int romHouseIndex(HOUSETYPE houseID);

private:
    struct RebuildQueueEntry {
        Sint32 itemID = ItemID_Invalid;
        Coord location = Coord::Invalid();

        RebuildQueueEntry() = default;
        RebuildQueueEntry(Sint32 id, const Coord& loc) : itemID(id), location(loc) {}
        explicit RebuildQueueEntry(InputStream& stream);
        void save(OutputStream& stream) const;
    };

    int campaignSet() const;            ///< whose ROM's tables apply (RazorMissionsCampaign::kSets)
    int effectiveMissionIndex() const;
    int waveThreshold() const;
    int harvesterTarget() const;
    bool isCombatUnit(const UnitBase* pUnit) const;
    bool needsCoreBaseFunds() const;
    /// Campaign bases consist of the mission file's buildings, each on its own site; nothing is ever added.
    bool buildsOnlyMissionSites() const;

    void refundLostStructure(int itemID);
    void queueRebuild(int itemID, const Coord& location);
    bool canRebuildNow(const RebuildQueueEntry& entry) const;
    void clearSite(const RebuildQueueEntry& entry) const;
    int pickRebuildEntry(const ConstructionYard* pConstYard) const;

    void updateStructures();
    void updateConstructionYard(const ConstructionYard* pConstYard);
    void placeOnMissionSite(const ConstructionYard* pConstYard);
    void updateFactory(const BuilderBase* pBuilder);
    void updateUnits();
    void updateMCV(const MCV* pMCV);

    Uint32 pickNextBaseStructure(const ConstructionYard* pConstYard) const;
    Uint32 pickNextUnitToBuild(const BuilderBase* pBuilder);
    Coord findBuildLocation(Uint32 itemID) const;
    Coord findMcvDeployLocation(const MCV* pMCV) const;
    bool findSlabToLay(const ConstructionYard* pConstYard, const Coord& pos, Uint32 itemID,
                       Uint32& outSlabID, Coord& outSlabPos) const;

    int scoreTarget(const UnitBase* pUnit, const ObjectBase* pTarget) const;
    const ObjectBase* findBestTarget(const UnitBase* pUnit) const;
    void scrambleUnitsAndDefend(const ObjectBase* pIntruder);
    void launchStagedWave();

    struct CombatTeam {
        bool attacking = false;
        int targetSize = 4;
        std::vector<Uint32> memberIDs;
    };

    int nextTeamTargetSize();
    void assignUnitToFormingTeam(Uint32 unitID);
    void ensureCombatTeamsPopulated();
    void updateCombatTeams(bool hasRepairYard, int credits);

    Difficulty difficulty = Difficulty::Normal;
    Uint32 attackWaveCounter = 0;
    Sint32 pendingPlaceItem = ItemID_Invalid;
    Coord pendingPlaceTarget = Coord::Invalid();
    Sint32 pendingRebuildIndex = -1;
    Uint32 placeWaitCycles = 0;
    std::vector<RebuildQueueEntry> rebuildQueue;
    std::vector<CombatTeam> combatTeams;
};

#endif // RAZORAIPLAYER_H
