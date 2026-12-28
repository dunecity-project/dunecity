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

#ifndef OBJECTDATA_H
#define OBJECTDATA_H

#include <string>

#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <fixmath/FixPoint.h>
#include <data.h>
#include <DataTypes.h>

#include <bitset>
#include <array>
#include <vector>

class INIFile;

/// This class stores all the unit/structure data
class ObjectData {
public:
    /**
        Default constructur. Initializes everything with zero
    */
    ObjectData();

    /**
        Destructor.
    */
    virtual ~ObjectData();

    /**
        This method loads all data from an INI-File specified by filename. There should be two sections
        in the INI-File for default values: "default structure" and "default unit". The other sections are
        for exactly one unit.
        Example:<br>
            [structure name]<br>
            Enabled = true<br>
            HitPoints = 500<br>
            Price = 300<br>
            Power = 10<br>
            ViewRange = 3<br>
            Capacity = 1000<br>
            BuildTime = 80<br>
            InfSpawnProp = 45<br>
            <br>
            [unit name]
            Enabled = true<br>
            HitPoints = 100<br>
            Price = 100<br>
            ViewRange = 5<br>
            WeaponDamage = 10<br>
            WeaponRange = 4<br>
            WeaponReloadTime = 100<br>
            Speed = 3.0<br>
            TurnSpeed = 0.25<br>
            BuildTime = 56<br>
            InfSpawnProp = 45<br>
        \param filename the INI-File to load.
    */
    void loadFromINIFile(const std::string& filename, bool preferUserConfig = true, bool applyContentPolicy = true);

    /// Applies the [OBJECT CHANGES] of a mission file ("Light Factory.TechLevel=1") to every house.
    void applyMissionChanges(const INIFile& mission);

    /// New city matches only: unlock ordinary production for every house without
    /// changing prices, combat data, technology, upgrades or prerequisites.
    /// The resulting table is saved normally; legacy saves are not rewritten.
    void applyAllUnitsForAllHouses();

    /**
        Saves all stored data out into a binary stream.
        For SAVEGAMEVERSION >= 9811, writes an item count before the table
        so future item additions are self-describing.
        \param stream   the stream to save to
        \see load
    */
    void save(OutputStream& stream) const;

    /**
        Loads all stored data from a stream.
        \param stream       the stream to load from
        \param savedItemCount  number of ItemID rows stored in the save.
                               For SAVEGAMEVERSION >= 9811 this is read from
                               the stream (pass 0 to auto-read).
                               For older saves, caller must supply the correct
                               count (e.g. LEGACY_NUM_ITEM_ID_9810 for v1.0.7).
        \see save
    */
    void load(InputStream& stream, int savedItemCount = 0, int savedHouseCount = NUM_HOUSES);

    /// Item rows the last load() read from its stream (Num_ItemID when nothing was loaded).
    /// Rows from there up to Num_ItemID were appended after that save was written.
    int getLoadedItemCount() const { return loadedItemCount; }

    /**
        Logs all loaded object data to SDL log for debugging.
    */
    void logSettings() const;

    /**
        Returns a hash of all object data for multiplayer verification.
        This hashes the in-memory loaded values, not the raw file text.
        \return 16-character hex string (FNV-1a hash)
    */
    std::string getEffectiveHash() const;

    /// Apply once to fresh standard-content blueprints, before units spawn.
    /// 0 preserves data; 7 restores only Soldier price60; 1 adds sight, 2 speed,
    /// 3 Soldier range, and 6 combines sight+speed+range. Selectors 4/5 are unsupported.
    void applyInfantryBalanceVariant(int house, int variant);
    int getInfantryBalanceVariant(int house) const { return infantryBalanceVariants[house]; }

    struct ObjectDataStruct {
        bool     enabled;                                             ///< is this unit/structure available?
        Sint32   hitpoints;                                           ///< what is the maximum health of this unit/structure?
        Sint32   price;                                               ///< how much does this structure cost?
        Sint32   power;                                               ///< how much power do this structure require. Wind traps have negative values because they produce power?
        Sint32   viewrange;                                           ///< much terrain is revealed when this structure is placed or this unit moves?
        Sint32   capacity;                                            ///< how much spice can this structure contain?
        Sint32   weapondamage;                                        ///< how much damage does the weapon of this unit/structure have?
        Sint32   weaponrange;                                         ///< how far can this unit/structure shoot?
        Sint32   weaponreloadtime;                                    ///< how many frames does it take to reload the weapon?
        FixPoint maxspeed;                                            ///< how fast can this unit move?
        FixPoint turnspeed;                                           ///< how fast can this unit turn around?
        Sint32   buildtime;                                           ///< how much time does the production of this structure/unit take?
        Sint32   infspawnprop;                                        ///< what is the probability (in percent) that a infantry soldier is spawn on destruction?
        int      builder;                                             ///< In which building can this item be built
        std::bitset<Structure_LastID + 1>   prerequisiteStructuresSet;    ///< What buildings are prerequisite for building this item
        // Only IDs below this mask's size are representable prerequisites. Extended
        // structure IDs are not prerequisites; bound scans to size(), not Num_ItemID.
        Sint8    techLevel;                                           ///< What techLevel is needed to build this item (in campaign mode this equals to mission number)
        Sint8    upgradeLevel;                                        ///< How many upgrades must the builder already have made
    };

    ObjectDataStruct data[Num_ItemID][NUM_HOUSES];      ///< here is all the data stored. It is public for easy and fast access. Use only read-only.

    // Map settings
    int harvesterLimitSmallMap;      ///< Max harvesters for small maps (32x32 or smaller)
    int harvesterLimitMediumMap;     ///< Max harvesters for medium maps (64x64 or smaller)
    int harvesterLimitLargeMap;      ///< Max harvesters for large maps (between 64x64 and 128x128)
    int harvesterLimitHugeMap;       ///< Max harvesters for huge maps (128x128 or larger)
    
    int unitLimitSmallMap;           ///< Max units per house for small maps (32x32 or smaller)
    int unitLimitMediumMap;          ///< Max units per house for medium maps (64x64 or smaller)
    int unitLimitLargeMap;           ///< Max units per house for large maps (between 64x64 and 128x128)
    int unitLimitHugeMap;            ///< Max units per house for huge maps (128x128 or larger)
    int garrisonCollapseDamagePercent = 50; ///< Maximum HP lost on collapse after ejection; Map Settings/GarrisonCollapseDamagePercent.

    // Razor Missions V25 projectile-type vs movement-class damage multipliers (8.8 fixed point, 256 = 100%).
    // Weapon classes: 0=SmallArms, 1=LightRocket, 2=HeavyRocket, 3=CannonShell, 4=StingrayOrka, 5=SonicWave.
    // Target classes: 0=Foot, 1=Tracked, 2=Harvester, 3=Wheeled, 4=Air, 5=Sandworm.
    // Loaded from optional [RazorDamageMultipliers] in ObjectData.ini; never serialized in saves.
    // Razor uses the first six rows, Full Version all but StingrayOrka.
    static constexpr int kRazorWeaponClasses = 10;
    static constexpr const char* kRazorWeaponKeys[kRazorWeaponClasses] = {
        "SmallArms", "LightRocket", "HeavyRocket", "CannonShell", "StingrayOrka", "SonicWave",
        "HeavyRocketOnSand", "AntiAirRocket", "DeathHand", "Wreck"
    };
    static constexpr int kRazorTargetClasses = 6;
    bool hasRazorDamageMultipliers = false;
    std::array<std::array<int, kRazorTargetClasses>, kRazorWeaponClasses> razorDamageMultipliers = [] {
        std::array<std::array<int, kRazorTargetClasses>, kRazorWeaponClasses> rows{};
        for(auto& row : rows) row.fill(256);
        return rows;
    }();
    /// Order in which unit/structure sections appeared in ObjectData.ini (runtime only, never saved).
    std::vector<int> configItemOrder;

private:
    int loadedItemCount = Num_ItemID; ///< runtime only, never saved
    std::array<Uint8, NUM_HOUSES> infantryBalanceVariants{};

    int loadIntValue(const INIFile& objectDataFile, const std::string& section, const std::string& key, char houseChar, int defaultValue = 0);
    bool loadBoolValue(const INIFile& objectDataFile, const std::string& section, const std::string& key, char houseChar, bool defaultValue = false);
    FixPoint loadFixPointValue(const INIFile& objectDataFile, const std::string& section, const std::string& key, char houseChar, FixPoint defaultValue = 0);
    std::string loadStringValue(const INIFile& objectDataFile, const std::string& section, const std::string& key, char houseChar, const std::string& defaultValue = "");
    int loadItemID(const INIFile& objectDataFile, const std::string& section, const std::string& key, char houseChar, int defaultValue = ItemID_Invalid);
    std::bitset<Structure_LastID + 1> loadPrerequisiteStructuresSet(const INIFile& objectDataFile, const std::string& section, const std::string& key, char houseChar, std::bitset<Structure_LastID + 1> defaultValue = std::bitset<Structure_LastID + 1>());
    void applyNeutralVanillaRules();
};

#endif // OBJECTDATA_H
