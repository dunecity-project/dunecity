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

#ifndef MODMANAGER_H
#define MODMANAGER_H

#include <mod/MegaDriveHack.h>
#include <mod/ModInfo.h>
#include <DataTypes.h>
#include <data.h>
#include <filesystem>
#include <string>
#include <vector>

namespace Workshop { struct Revision; }

/**
 * Singleton class for managing game mods.
 * 
 * Mods are stored in the user config directory under mods/:
 *   mods/
 *     active_mod.txt          - Contains name of active mod
 *     vanilla/                - Pristine game defaults (seeded from install)
 *       mod.json
 *       ObjectData.ini
 *       QuantBot Config.ini
 *       GameOptions.ini
 *     <user-mod>/             - User-created mods
 *       mod.json
 *       ObjectData.ini
 *       ...
 */
class ModManager {
public:
    /**
     * Get the singleton instance.
     */
    static ModManager& instance();
    
    // Prevent copying
    ModManager(const ModManager&) = delete;
    ModManager& operator=(const ModManager&) = delete;
    
    /**
     * Initialize the mod system. Must be called once at startup.
     * Seeds vanilla mod from install defaults if needed.
     */
    void initialize();
    
    /**
     * Check if ModManager has been initialized.
     * \return true if initialize() has been called
     */
    bool isInitialized() const;

    // Empty unless this mod exactly matches the installer payload; never trusts user metadata.
    std::string installerContentHash(const std::string& name) const;
    
    /**
     * Get the name of the currently active mod.
     * \return Mod name (e.g., "vanilla")
     */
    std::string getActiveModName() const;
    std::string getContentBase(const std::string& name) const;
    // Cached presentation capability: builtin Dune2R or its canonical immutable snapshot.
    // Derived mods retain their existing scale, including when saved to Workshop.
    bool usesDune2RRemasterPresentation() const {
        return initialized && activeDune2RRemasterPresentation;
    }
    bool isTornieContentActive() const {
        return activeContentBase == "Tornie";
    }
    bool isDune2RContentActive() const {
        return initialized && activeContentBase == "Dune2R";
    }
    bool isVanillaContentActive() const {
        return initialized && activeContentBase == "vanilla";
    }
    /// The shipped vanilla rules: "vanilla", or the stored copy of them that a save from an older build
    /// runs under its "ws-" name. A player's own mod based on vanilla is not.
    bool isVanillaRules(const std::string& name) const {
        return name == "vanilla" || (initialized && activeVanillaRules && name == activeMod);
    }
    /// The Razor mod (the Mega Drive hack "Razor Missions") or a copy based on it.
    bool isRazorContentActive() const {
        return initialized && activeContentBase == "Razor";
    }
    bool isFullVersionContentActive() const { return initialized && activeContentBase == "FullVersion"; }
    bool isTournamentEditionContentActive() const { return initialized && activeContentBase == "TournamentEdition"; }
    bool isSegaOriginalContentActive() const { return initialized && activeContentBase == "SegaOriginal"; }
    /// Which ROM hack of the Mega Drive game the active mod is, or is based on.
    MegaDriveHack getMegaDriveHack() const { return initialized ? megaDriveHackOf(activeContentBase) : MegaDriveHack::None; }
    /// Any of them: the rules of the Mega Drive game's engine, which the hacks share.
    bool isMegaDriveContentActive() const { return getMegaDriveHack() != MegaDriveHack::None; }
    /// Mods whose rosters use object IDs above Unit_LastID.
    bool usesExtendedUnits() const { return activeTornieFamily || isMegaDriveContentActive(); }
    /// False for a mod-only item the active mod does not have.
    bool supportsItem(int itemID) const {
        return !isTornieExclusiveItem(itemID) || activeTornieFamily
            || isMegaDriveHackUnit(getMegaDriveHack(), itemID);
    }
    const std::string& getActiveContentBase() const {
        return activeContentBase;
    }
    /**
     * Dune City or a mod built on it: a submod such as Civilization Wars, an editable copy, or a
     * pinned Workshop revision of either, by declared content base. Every Dune City rule gate
     * asks this (or isDuneCityContentActive() for the active mod); a folder name never decides it.
     */
    bool isDuneCityFamily(const std::string& name) const;
    /// isDuneCityFamily() for the active mod, cached on activation for per-frame gates.
    bool isDuneCityContentActive() const {
        return initialized && activeContentBase == "dunecity";
    }
    // Includes immutable/derived Workshop copies through their declared content base.
    bool isTornieFamilyContent(const std::string& name) const;
    bool isTornieFamilyContentActive() const { return activeTornieFamily; }
    bool isTornieFamilyLiteContentActive() const { return activeTornieFamilyLite; }
    const std::vector<int>& getPlayableHouses() const { return activePlayableHouses; }
    unsigned getActiveSpiceVariantMask() const { return activeSpiceVariantMask; }
    bool isTornieCustomUnitsAndBuildingsEnabled() const { return activeTornieCustomUnitsAndBuildings; }
    const CustomHouseInfo& getActiveCustomHouseInfo() const;
    const CustomHouseInfo& getCustomHouseInfo(int house) const;
    bool isCustomHouseRegistered() const;
    bool isCustomHouseRegistered(int house) const;
    const ModMentatInfo& getActiveMentatInfo(int house) const;
    int getEffectiveMentatIdentity(int house) const;

    /**
     * \return true if the active mod opts into DuneCity city-sim features
     *         (i.e. its mod.ini sets `Enables City Mode = true`).
     */
    bool isCityModeActive() const;
    
    /**
     * Set the active mod by name.
     * \param name Mod folder name
     * \return true if mod exists and was activated
     */
    bool setActiveMod(const std::string& name);
    
    /**
     * Check if a mod exists.
     * \param name Mod folder name
     * \return true if mod exists
     */
    bool modExists(const std::string& name) const;
    
    /**
     * True for bundled graphics-only layers (Dune2R and its immutable snapshots)
     * that are selected via Graphics Style instead of gameplay mod pickers.
     */
    bool isGraphicsOnlyMod(const std::string& name) const;

    /**
     * List all available mods.
     * \return Vector of ModInfo for each mod
     */
    std::vector<ModInfo> listMods() const;

    /// User-facing gameplay choices, excluding graphics-only packs (such as Dune2R)
    /// and redundant cached revisions. Pass includeGraphicsPacks=true for Asset Editors.
    /// listMods() remains the complete registry for saved games and pinned dependencies.
    std::vector<ModInfo> listModChoices(bool includeGraphicsPacks = false) const;
    
    /**
     * Get info for a specific mod.
     * \param name Mod folder name
     * \return ModInfo (empty if not found)
     */
    ModInfo getModInfo(const std::string& name) const;
    
    // === Submods ===

    /**
     * The mods whose rules @a name plays, its own first: the mod, then the installed mod its
     * mod.ini names as `Parent Mod`, and so on. A submod ships only its own differences and plays
     * everything else from its parent, including that parent's later changes (Civilization Wars
     * is Dune City's submod). Vanilla is every mod's base already and never a parent; a pinned
     * Workshop revision is a complete copy of its effective rules and never inherits.
     */
    std::vector<std::string> getRuleChain(const std::string& name) const;

    /// The mod whose Game Rules choices @a name plays and saves: the root of its rule chain.
    std::string getRulesOwner(const std::string& name) const;

    /**
     * The GameOptions.ini files that make @a name's rules, in the order they apply: its rules
     * owner's own (vanilla's when it has none), then each submod's own down to @a name. The
     * player's Game Rules choices apply after the first file, so a submod's own rules win.
     */
    std::vector<std::string> getGameOptionsLayers(const std::string& name) const;

    /**
     * Game Rules keys the active mod's submod GameOptions.ini files set (Civilization Wars:
     * Research Lab). The submod owns them: player choices never override them, and saving Game
     * Rules from the submod keeps the rules owner's own choices for them unchanged.
     */
    std::vector<std::string> getActiveSubmodGameOptionKeys() const;

    /**
     * The ObjectData.ini / QuantBot Config.ini @a name plays: its own, else its parent mods'
     * (getRuleChain()), else vanilla's, else the install template.
     */
    std::string getObjectDataPath(const std::string& name) const;
    std::string getQuantBotConfigPath(const std::string& name) const;

    // === Path getters for active mod ===
    
    /// getObjectDataPath() for the active mod.
    std::string getActiveObjectDataPath() const;
    
    /// getQuantBotConfigPath() for the active mod.
    std::string getActiveQuantBotConfigPath() const;
    
    /**
     * Load game options from the active mod's GameOptions.ini layers (getGameOptionsLayers()).
     * \param baseOptions The base options to override (usually settings.gameOptions)
     * \return Options with mod overrides applied
     */
    SettingsClass::GameOptionsClass loadEffectiveGameOptions(
        const SettingsClass::GameOptionsClass& baseOptions) const;
    
    // === Checksums ===
    
    /**
     * Get checksums for the effective configuration (active mod + fallbacks).
     * \return ModChecksums with hashes for multiplayer verification
     */
    ModChecksums getEffectiveChecksums() const;

    /// True if a game saved with combined checksum \a saved can run on the active mod: the same rules, or
    /// the rules of a release whose GameOptions.ini alone differed (the save carries its own options).
    bool acceptsSavedChecksum(const std::string& saved) const;
    
    /**
     * Recalculate and cache checksums for current state.
     * Call after loading configs.
     */
    void updateChecksums();
    
    /**
     * Set checksums from externally computed values.
     * Use this after loading configs to set in-memory hashes.
     */
    void setChecksums(const std::string& objectDataHash, 
                      const std::string& quantBotHash,
                      const std::string& gameOptionsHash);
    
    // === Mod CRUD ===
    
    /**
     * Create a new mod by copying from another mod.
     * \param name New mod folder name
     * \param baseMod Mod to copy from (default: "vanilla")
     * \return true if created successfully
     */
    bool createMod(const std::string& name, const std::string& baseMod = "vanilla");

    /** Return true when a mod name is safe to use as one directory component. */
    bool isValidModName(const std::string& name) const;
    
    /**
     * Delete a mod (cannot delete "vanilla").
     * \param name Mod folder name
     * \return true if deleted successfully
     */
    bool deleteMod(const std::string& name);
    
    /**
     * Save a received mod from network transfer.
     * Unpacks the packaged data and creates the mod directory.
     * \param  modName     Name of the mod to save
     * \param  packagedData  Packaged mod data (from network transfer)
     * \return true if successful
     */
    bool saveReceivedMod(const std::string& modName, const std::string& packagedData);

    /**
     * Save a received mod, but only install it if the staged payload really produces the
     * checksum the sender announced.
     *
     * The payload is unpacked into a staging directory, its combined checksum is computed
     * there, and the mod directory is only replaced when that matches expectedChecksum. This
     * is an integrity and ordering guarantee, not an authentication one: the same peer sends
     * both the payload and the expected checksum, and the checksum is FNV-1a, not a signature.
     * What it does buy is that nothing is written into the active mod - and nothing is
     * activated - unless the content matches what the lobby verified against.
     *
     * \param  modName          Name of the mod to save
     * \param  packagedData     Packaged mod data (from network transfer)
     * \param  expectedChecksum Combined checksum the sender announced; empty disables the check
     * \return true if the mod was installed
     */
    bool saveReceivedMod(const std::string& modName, const std::string& packagedData,
                         const std::string& expectedChecksum);
    
    // === Vanilla seeding ===
    
    /**
     * Seed vanilla mod from install defaults.
     * Called automatically during initialize() if needed.
     */
    void seedVanillaFromDefaults();

    /**
     * Check if vanilla mod needs to be re-seeded (version mismatch).
     * \return true if game version doesn't match vanilla mod version
     */
    bool vanillaNeedsReseed() const;

    /**
     * Seed the built-in "dunecity" mod from install defaults.
     * Uses DuneCity's own ObjectData.dunecity.default (separate from vanilla's
     * ObjectData.ini.default), and mod.ini sets `Enables City Mode = true`.
     */
    void seedDunecityFromDefaults();

    /**
     * Refresh the bundled DuneCity presentation payload in the installed
     * user-data mod without touching authored gameplay configuration. Safe to
     * call on every start: an unchanged bundle copies nothing.
     */
    void refreshBundledDunecityGraphicsSkins() const;

    /**
     * Remove only the installed DuneCity presentation cache
     * (`<mod>/graphics_skins`). The bundled copy is restored on the next
     * application start - on Android by the launcher, which keeps its
     * graphics-skin extraction marker inside that directory. Saves,
     * configuration, and every other mod directory are left untouched.
     * Returns false without deleting anything when no second source exists.
     */
    bool clearDunecityGraphicsCache() const;

    void seedTornieFamilyFromDefaults(const std::string& name);
    void seedDune2RFromDefaults();

    /**
     * \return true if the dunecity mod is missing required files or has
     *         a stale game version and should be re-seeded.
     */
    bool dunecityNeedsReseed() const;

    bool tornieFamilyNeedsReseed(const std::string& name) const;
    void loadActiveContentMetadata(const ModInfo& info);

    /**
     * Return true when the installed bundled Dune2R payload is incomplete or
     * older than the copy shipped with the application.
     */
    bool dune2rNeedsReseed() const;
    
    // === Paths ===
    
    /**
     * Get the base mods directory path.
     */
    std::string getModsBasePath() const;
    
    /**
     * Get path to a specific mod's directory.
     */
    std::string getModPath(const std::string& name) const;
    
    /**
     * Write mod.ini metadata for a mod.
     */
    bool writeModInfo(const std::string& modPath, const ModInfo& info) const;
    
private:
    ModManager();
    ~ModManager();
    
    /**
     * Load active mod name from active_mod.txt.
     */
    void loadActiveMod();
    
    /**
     * Save active mod name to active_mod.txt.
     */
    void saveActiveMod() const;
    
    /**
     * Read mod.ini metadata for a mod.
     */
    ModInfo readModIni(const std::string& modPath) const;

    // Resolve identity without the active cache and optionally return the
    // checksummed Workshop metadata root from the same verification pass.
    std::string resolveContentBase(const std::string& name,
                                   std::string* verifiedModPath = nullptr) const;
    
    /**
     * Get path to install config defaults directory.
     */
    std::string getInstallConfigPath() const;

    /**
     * Compute a canonical FNV-1a hash of an INI-style file (skips comments and
     * blank lines so cosmetic edits don't change the hash). Returns
     * "FILE_NOT_FOUND" if the file is missing.
     */
    static std::string hashFileCanonical(const std::string& path);

    /**
     * Combine the per-file hashes into the checksum that is exchanged in multiplayer.
     * Shared by updateChecksums() and the staged verification of a received mod so both
     * produce byte-identical results.
     */
    static std::string combineChecksumParts(const std::string& objectDataHash,
                                            const std::string& quantBotHash,
                                            const std::string& gameOptionsHash,
                                            const std::string& customHouseHash,
                                            const std::string& engineCompatibility);

    /**
     * Compute the combined checksum a mod directory would produce if it were the active mod.
     * Used to verify a received mod while it is still staged, before anything is installed.
     */
    std::string computeCombinedChecksumForDirectory(const std::string& modName,
                                                    const std::filesystem::path& directory) const;

    /// getRuleChain() for a mod whose own files are in @a directory (a staged received copy).
    std::vector<std::string> ruleChainFrom(const std::string& name, const std::filesystem::path& directory) const;

    /// The folders @a chain's rules come from: @a own for its first mod, then each parent's.
    std::vector<std::filesystem::path> ruleDirectories(const std::vector<std::string>& chain,
                                                       const std::filesystem::path& own) const;

    /// The first of @a directories holding @a file, else vanilla's file, else the install's
    /// @a templateName (when given and present); the mod's own path when nothing exists.
    std::string resolveRuleFile(const std::vector<std::filesystem::path>& directories, bool vanillaItself,
                                const char* file, const char* templateName) const;

    /// getGameOptionsLayers() over explicit folders.
    std::vector<std::string> gameOptionsLayers(const std::vector<std::filesystem::path>& directories,
                                               bool vanillaItself) const;

    /// The checksum part for @a layers: one file hashes exactly as it always has.
    static std::string hashGameOptionsLayers(const std::vector<std::string>& layers);

    /**
     * Returns true when the installed mod's ObjectData.ini canonical hash
     * differs from the install's ObjectData.ini.default canonical hash.
     * Used to auto-reseed mods when the shipped defaults are updated.
     */
    bool installedObjectDataDiffersFromDefaults(const std::string& modName) const;

    /**
     * The rules file of the installed vanilla or dunecity mod that no longer has the bytes this
     * build seeds (ObjectData.ini, QuantBot Config.ini, GameOptions.ini), or nullptr.
     *
     * These are the files installerContentHash() compares, byte for byte. A reseed that looks at
     * less leaves a copy that is not the build's shipped mod: builds of one version that ship
     * other QuantBot defaults (every staging build) kept the old settings, and because that copy
     * is not approved, each new game was moved onto a `ws-<hash>` snapshot of it.
     */
    const char* seededRulesDrift(const std::string& modName) const;

    /**
     * The installed shipped mod that @a revision is an automatic snapshot of, or empty.
     *
     * Automatic: its ID is derived from its content, as Workshop::saveMod() captures a shipped mod;
     * an authored mod has its own ID and is never matched. The shipped mod is the one with the
     * revision's content base and display name. With @a sameNameOnly false, a revision whose name
     * matches none is given to the shipped mod its base names (snapshots from releases that named
     * the mod differently), which is how the pickers have always grouped them.
     */
    std::string shippedModOfSnapshot(const Workshop::Revision& revision, bool sameNameOnly) const;
    
    std::string modsBasePath;        ///< Base path for mods directory
    std::string sharedBundledModsPath; ///< Verified read-only probe payload; private active_mod.txt stays local
    std::string activeMod;
    std::string activeContentBase; // Capability identity, refreshed on activation; no per-tile filesystem reads.
    bool activeDune2RRemasterPresentation = false;
    bool activeTornieFamily = false;
    bool activeTornieFamilyLite = false;
    unsigned activeSpiceVariantMask = 0;
    bool activeTornieCustomUnitsAndBuildings = false;
    bool activeVanillaRules = false;
    CustomHouseInfo activeCustomHouse;           ///< Active mod's campaign custom house
    CustomHouseInfo activeGuestCustomHouse;      ///< Tornie guest custom house for custom games
    std::vector<ModMentatInfo> activeMentats;     ///< Mentat overrides owned by the active mod
    std::vector<int> activePlayableHouses;        ///< Mod-declared roster, excluding the Natives
    mutable ModChecksums cachedChecksums;  ///< Cached checksums
    mutable bool checksumsDirty;     ///< Do checksums need recalculation?
    bool initialized;                ///< Has initialize() been called?
};

#endif // MODMANAGER_H
