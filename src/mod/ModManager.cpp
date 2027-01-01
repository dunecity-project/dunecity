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

#include <mod/ModManager.h>
#include <mod/BundledGameOptions.h>
#include <mod/Workshop.h>
#include <mod/ModPayloadIntegrity.h>
#include <mod/ModTransferValidation.h>
#include <mod/Dune2RAssetManager.h>
#include <mod/CustomHouseConfig.h>
#include <mod/ModMentatConfig.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/HeadlessAssets.h>
#include <FileClasses/SFXManager.h>
#include <FileClasses/music/AlternativeMusicPlayer.h>
#include <FileClasses/TextManager.h>
#include <misc/fnkdat.h>
#include <misc/FileSystem.h>
#include <misc/SDL2pp.h>
#include <misc/exceptions.h>
#include <misc/Dune2RPresentation.h>
#include <misc/MegaDriveGraphics.h>
#include <Definitions.h>
#include <globals.h>
#include <main.h>
#include <FileClasses/INIFile.h>
#include <config.h>
#include <players/QuantBotConfig.h>

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdint>
#include <cstdio>
#include <climits>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <vector>

// File names
static const char* ACTIVE_MOD_FILE = "active_mod.txt";
static const char* MOD_INI_FILE = "mod.ini";
static const char* OBJECT_DATA_FILE = "ObjectData.ini";
static const char* QUANTBOT_CONFIG_FILE = "QuantBot Config.ini";
static const char* GAME_OPTIONS_FILE = "GameOptions.ini";
static const char* VANILLA_MOD_NAME = "vanilla";
static const char* DUNECITY_MOD_NAME = "dunecity";
static const char* CIVWARS_MOD_NAME = "CivWars";
static const char* TORNIE_MOD_NAME = "Tornie";
static const char* DUNE2R_MOD_NAME = "Dune2R";
static const char* RAZOR_MOD_NAME = "Razor";
static const char* FULL_VERSION_MOD_NAME = "FullVersion";
static const char* TOURNAMENT_EDITION_MOD_NAME = "TournamentEdition";
static const char* SEGA_ORIGINAL_MOD_NAME = "SegaOriginal";
static const char* MANAGED_MOD_STAMP = ".dunecity-managed";
static const char* TORNIE_ENGINE_COMPATIBILITY = "dunecity-tornie-engine/2-save9878-protocol108";
static constexpr const char* BUNDLED_TORNIE_FAMILY_MOD_NAMES[] = {
    "Tornie", "Jericho", "ArcaKev"
};
// Keep retired Lite names recognized as Tornie-family content so older saves
// and Workshop snapshots continue to load with Tornie-family engine rules.
static constexpr const char* TORNIE_FAMILY_MOD_NAMES[] = {
    "Tornie", "TornieLite", "Jericho", "JerichoLite", "ArcaKev", "ArcaKevLite"
};
// Installer-seeded mods retired from distribution; remove managed copies on
// startup while leaving any user-authored mod without a managed stamp alone.
static constexpr const char* RETIRED_BUNDLED_MOD_NAMES[] = {
    "TornieLite", "JerichoLite", "ArcaKevLite",
    "community-93d3ab43ccc64ade", "community-c8baed9d35d53315"
};

// Install config file names (with .default suffix)
static const char* OBJECT_DATA_DEFAULT = "ObjectData.ini.default";
static const char* DUNECITY_OBJECT_DATA_DEFAULT = "ObjectData.dunecity.default";
static const char* QUANTBOT_CONFIG_DEFAULT = "QuantBot Config.ini.default";
static const char* WORKSHOP_REVISION_FILE = "workshop-revision.ini";

namespace {
std::string canonicalShippedModIni(bool city) {
    INIFile ini(false, std::string("Mod metadata"));
    ini.setStringValue("Mod", "Display Name", city ? "Dune City" : "Vanilla");
    ini.setStringValue("Mod", "Author", "Dune Legacy Team");
    ini.setStringValue("Mod", "Description", city
        ? "Hybrid RTS + city-builder mode (zones, overlays, city sim)." : "Default game settings");
    ini.setStringValue("Mod", "Version", city ? DUNECITY_MOD_VERSION : "");
    ini.setStringValue("Mod", "Game Version", VERSION);
    ini.setStringValue("Mod", "Base Mod", "");
    ini.setBoolValue("Mod", "Enables City Mode", city);
    std::string bytes(512, '\0');
    auto rw = sdl2::RWops_ptr{SDL_RWFromMem(bytes.data(), static_cast<int>(bytes.size()))};
    if(!rw || !ini.saveChangesTo(rw.get(), false)) return {};
    const auto size = SDL_RWtell(rw.get());
    if(size < 0) return {};
    bytes.resize(static_cast<size_t>(size));
    return bytes;
}

bool writeCanonicalShippedModIni(const std::string& modPath, bool city) {
    const std::string bytes = canonicalShippedModIni(city);
    if(bytes.empty()) return false;
    const auto path = std::filesystem::path(modPath) / MOD_INI_FILE;
    const auto temp = path.parent_path() / ".mod-metadata-writing";
    try {
        if(!BundledGameOptions::write(temp, bytes))
            throw std::runtime_error("Cannot finish writing canonical mod metadata");
        Workshop::replaceFile(temp, path);
        std::error_code ignored;
        std::filesystem::remove(path.parent_path() / WORKSHOP_REVISION_FILE, ignored);
        return true;
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Cannot save canonical metadata: %s", e.what());
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        return false;
    }
}
}
static const char* CUSTOM_HOUSE_CONFIG = "CustomHouse.ini";

namespace {
const char* defaultObjectDataTemplateFor(const std::string& modName) {
    return modName == DUNECITY_MOD_NAME ? DUNECITY_OBJECT_DATA_DEFAULT : OBJECT_DATA_DEFAULT;
}

bool isBundledTornieFamilyBase(const std::string& name) {
    return std::any_of(std::begin(BUNDLED_TORNIE_FAMILY_MOD_NAMES), std::end(BUNDLED_TORNIE_FAMILY_MOD_NAMES),
                       [&](const char* candidate) { return name == candidate; });
}

bool isRetiredBundledMod(const std::string& name) {
    return std::any_of(std::begin(RETIRED_BUNDLED_MOD_NAMES), std::end(RETIRED_BUNDLED_MOD_NAMES),
                       [&](const char* candidate) { return name == candidate; });
}

bool isTornieFamilyBase(const std::string& name) {
    return std::any_of(std::begin(TORNIE_FAMILY_MOD_NAMES), std::end(TORNIE_FAMILY_MOD_NAMES),
                       [&](const char* candidate) { return name == candidate; });
}

std::filesystem::path findBundledModPath(const std::string& modName) {
    const std::filesystem::path dataRoot = getDuneLegacyDataDir();
    const std::filesystem::path candidates[] = {
        dataRoot / "mods" / modName,
        dataRoot / ".." / "mods" / modName,
        dataRoot / ".." / ".." / "mods" / modName,
        dataRoot / ".." / ".." / ".." / "mods" / modName
    };

    for(const auto& candidate : candidates) {
        // DuneCity configuration is generated from the engine defaults. Its
        // bundled directory contains graphics only, so it has no mod.ini.
        const bool citySkins = modName == DUNECITY_MOD_NAME
            && std::filesystem::is_directory(candidate / "graphics_skins");
        if(citySkins || std::filesystem::is_regular_file(candidate / MOD_INI_FILE)) {
            return std::filesystem::weakly_canonical(candidate);
        }
    }
    return {};
}

// True when both paths name the same directory in the filesystem. Lexical
// normalization catches the common Android layout where the bundled payload is
// staged in place; equivalent() additionally catches symlinked or bind-mounted
// install trees, where copying source over destination would truncate the art.
bool isSameDirectoryTree(const std::filesystem::path& left, const std::filesystem::path& right) {
    if(left.lexically_normal() == right.lexically_normal()) {
        return true;
    }
    std::error_code error;
    const bool equivalent = std::filesystem::equivalent(left, right, error);
    return !error && equivalent;
}

// Razor's CD soundtrack (67 MB) is played from where the game is installed. It is not copied into the
// player's own folder, the browser version leaves it out, and it does not count as the mod's content.
bool isInstallOnlyPath(const std::string& modName, const std::string& relative) {
    return modName == RAZOR_MOD_NAME && relative.rfind("data/music_cd", 0) == 0;
}

void appendFingerprintBytes(uint64_t& hash, const std::string& value) {
    constexpr uint64_t prime = 1099511628211ULL;
    for(const unsigned char c : value) {
        hash ^= c;
        hash *= prime;
    }
}

std::string bundledModFingerprint(const std::filesystem::path& source) {
    if(source.empty() || !std::filesystem::is_directory(source)) {
        return {};
    }

    std::vector<std::string> entries;
    for(const auto& entry : std::filesystem::recursive_directory_iterator(source)) {
        if(entry.is_regular_file() && entry.path().filename() != MANAGED_MOD_STAMP) {
            entries.push_back(std::filesystem::relative(entry.path(), source).generic_string()
                              + "\n" + std::to_string(entry.file_size()));
        }
    }
    std::sort(entries.begin(), entries.end());

    uint64_t hash = 14695981039346656037ULL;
    for(const auto& entry : entries) {
        appendFingerprintBytes(hash, entry);
    }

    // Skin test APKs and desktop builds can replace artwork without changing
    // the game version or a PNG's byte count. Hash the bundled art itself.
    const bool citySkins = source.filename() == "graphics_skins";
    if(citySkins || source.filename() == DUNE2R_MOD_NAME) {
        for(const auto& entry : entries) {
            if(!citySkins && entry.rfind("graphics_hd/terrain/", 0) != 0) continue;
            const auto relative = entry.substr(0, entry.find('\n'));
            std::ifstream file(source / relative, std::ios::binary);
            if(!file) return {};
            std::vector<char> buffer(65536); // heap: reached from mod activation under Game::initGame
            while(file.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || file.gcount() > 0) {
                appendFingerprintBytes(hash, std::string(buffer.data(), static_cast<size_t>(file.gcount())));
            }
            if(file.bad()) return {};
        }
    }

    // Include authoritative metadata contents so same-sized release updates
    // still refresh the installed managed copy.
    for(const char* metadata : {MOD_INI_FILE, "manifest.json", "checksums.sha256"}) {
        std::ifstream file(source / metadata, std::ios::binary);
        if(file) {
            std::ostringstream contents;
            contents << file.rdbuf();
            appendFingerprintBytes(hash, contents.str());
        }
    }

    char value[17];
    std::snprintf(value, sizeof(value), "%016llx", static_cast<unsigned long long>(hash));
    return value;
}

std::string readManagedModStamp(const std::filesystem::path& installed) {
    std::ifstream file(installed / MANAGED_MOD_STAMP);
    std::string value;
    if(file) {
        std::getline(file, value);
    }
    return value;
}

bool managedModNeedsRefresh(const std::filesystem::path& installed,
                            const std::filesystem::path& bundled) {
    if(bundled.empty()) {
        return false;
    }
    const std::string expected = bundledModFingerprint(bundled);
    return expected.empty() || readManagedModStamp(installed) != expected
           || !std::filesystem::is_regular_file(installed / MOD_INI_FILE);
}

bool refreshManagedMod(const std::string& modName,
                       const std::filesystem::path& destination,
                       const std::filesystem::path& source) {
    if(source.empty()) {
        SDL_Log("ModManager: Warning - bundled %s mod was not found", modName.c_str());
        return false;
    }

    if(isTornieFamilyBase(modName)) {
        std::string integrityError;
        if(!ModPayloadIntegrity::verifyChecksummedPayload(source, integrityError,
                                                          MANAGED_MOD_STAMP)) {
            SDL_Log("ModManager: Warning - bundled %s payload failed integrity verification: %s",
                    modName.c_str(), integrityError.c_str());
            return false;
        }
    }

    const std::filesystem::path staged = destination.string() + ".update";
    const std::filesystem::path backup = destination.string() + ".previous";
    try {
        std::filesystem::remove_all(staged);
        std::filesystem::remove_all(backup);
        // Android libc++ lacks recursive filesystem::copy; use the same
        // explicit tree walk as the portable authored-mod copy path.
        std::filesystem::create_directories(staged);
        for(const auto& entry : std::filesystem::recursive_directory_iterator(source)) {
            const auto relative = std::filesystem::relative(entry.path(), source);
            if(isInstallOnlyPath(modName, relative.generic_string())) continue;
            const auto target = staged / relative;
            if(entry.is_directory()) std::filesystem::create_directories(target);
            else if(entry.is_regular_file())
                std::filesystem::copy_file(entry.path(), target,
                    std::filesystem::copy_options::overwrite_existing);
        }

        // File-only packages (including Emscripten preload data) omit empty
        // directories. Recreate the optional asset roots before validating
        // the installed Dune2R shell, even when no art packs are installed.
        if(modName == DUNE2R_MOD_NAME) {
            std::filesystem::create_directories(staged / "graphics_hd" / "units");
            std::filesystem::create_directories(staged / "graphics_compact" / "objpics");
        }

        // Dune2R art is downloaded independently of the managed mod shell.
        // Carry user-installed packs into the replacement before the atomic
        // swap so a game update never erases a large, verified download.
        if(modName == DUNE2R_MOD_NAME && std::filesystem::is_directory(destination)) {
            const std::filesystem::path persistentDirectories[] = {
                std::filesystem::path("graphics_hd") / "units",
                std::filesystem::path("graphics_hd") / ".atlas-backups",
                std::filesystem::path("graphics_compact") / "objpics"
            };
            for(const auto& relative : persistentDirectories) {
                const auto installedAssets = destination / relative;
                if(!std::filesystem::is_directory(installedAssets)) {
                    continue;
                }
                const auto stagedAssets = staged / relative;
                std::filesystem::remove_all(stagedAssets);
                std::filesystem::create_directories(stagedAssets.parent_path());
                std::filesystem::copy(installedAssets, stagedAssets,
                    std::filesystem::copy_options::recursive |
                    std::filesystem::copy_options::overwrite_existing);
            }
            for(const auto* filename : {"asset-catalog-online.ini", ".asset-catalog.previous"}) {
                const auto installedCatalog = destination / filename;
                if(std::filesystem::is_regular_file(installedCatalog)) {
                    std::filesystem::copy_file(installedCatalog, staged / filename,
                        std::filesystem::copy_options::overwrite_existing);
                }
            }
        }

        const std::string fingerprint = bundledModFingerprint(source);
        std::ofstream stamp(staged / MANAGED_MOD_STAMP, std::ios::trunc);
        stamp << fingerprint << "\n";
        stamp.close();
        if(fingerprint.empty() || !stamp) {
            throw std::runtime_error("could not write managed-mod stamp");
        }

        if(std::filesystem::exists(destination)) {
            std::filesystem::rename(destination, backup);
        }
        try {
            std::filesystem::rename(staged, destination);
        } catch(...) {
            if(std::filesystem::exists(backup) && !std::filesystem::exists(destination)) {
                std::filesystem::rename(backup, destination);
            }
            throw;
        }
        std::filesystem::remove_all(backup);
        SDL_Log("ModManager: Refreshed managed mod '%s' from %s",
                modName.c_str(), source.string().c_str());
        return true;
    } catch(const std::exception& e) {
        std::error_code ignored;
        std::filesystem::remove_all(staged, ignored);
        SDL_Log("ModManager: Warning - managed mod '%s' refresh failed: %s",
                modName.c_str(), e.what());
        return false;
    }
}


// Optional presentation media is omitted from shipped packages and preserved
// across managed reseeds. Downloading it must not change the canonical mod's
// installed-rules identity. Dune2RAssetManager separately checks the published
// catalog and file hashes when preparing artwork; required bundled metadata,
// rules and asset-catalog.ini remain in the installer comparison below.
bool isDune2RDownloadManagedPath(const std::string& relative) {
    static constexpr const char* managedDirectories[] = {
        "graphics_hd/units/",          // installed packs, <unit>.download staging, .mount-revision
        "graphics_compact/objpics/",   // optional compact presentation media
        "graphics_hd/.atlas-backups/"  // local atlas cache, preserved across a reseed
    };
    for(const char* directory : managedDirectories) {
        if(relative.rfind(directory, 0) == 0) return true;
    }
    // The refreshed online catalog and the backup/pending files of its atomic swap.
    return relative == "asset-catalog-online.ini"
        || relative == ".asset-catalog.previous"
        || relative == ".asset-catalog.pending";
}

// The mod.ini "Parent Mod" of the mod whose own files are in @a directory, or empty.
std::string declaredParentMod(const std::filesystem::path& directory) {
    const auto path = directory / MOD_INI_FILE;
    std::error_code error;
    if(!std::filesystem::is_regular_file(path, error)) return {};
    try {
        return INIFile(path.string()).getStringValue("Mod", "Parent Mod", "");
    } catch(const std::exception&) {
        return {};
    }
}

// The "Key = Value" lines of a GameOptions.ini in file order, without comments or section headers.
std::vector<std::pair<std::string, std::string>> readGameOptionsEntries(const std::string& path) {
    std::vector<std::pair<std::string, std::string>> entries;
    std::ifstream file(path);
    const auto trim = [](std::string& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    };
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) continue;
        std::string key = line.substr(0, eqPos);
        std::string value = line.substr(eqPos + 1);
        trim(key);
        trim(value);
        entries.emplace_back(std::move(key), std::move(value));
    }
    return entries;
}

// One GameOptions.ini over @a result. A malformed number stops at that line, as it always has.
void applyGameOptionsFile(const std::string& path, SettingsClass::GameOptionsClass& result) {
    try {
        // "Turrets Target Units Only" (the rule's first key, its inverse) counts only without the current key.
        bool turretsFireOnBuildingsKey = false;
        const auto parseBool = [](const std::string& v) {
            return v == "true" || v == "1" || v == "yes";
        };
        for (const auto& [key, value] : readGameOptionsEntries(path)) {
            if (key == "Game Speed") result.gameSpeed = std::stoi(value);
            else if (key == "Concrete Required") result.concreteRequired = parseBool(value);
            else if (key == "Fog of War") result.fogOfWar = parseBool(value);
            else if (key == "Start with Explored Map") result.startWithExploredMap = parseBool(value);
            else if (key == "Instant Build") result.instantBuild = parseBool(value);
            else if (key == "Only One Palace") result.onlyOnePalace = parseBool(value);
            else if (key == "Rocket-Turrets Need Power") result.rocketTurretsNeedPower = parseBool(value);
            else if (key == "Sandworms Respawn") result.sandwormsRespawn = parseBool(value);
            else if (key == "Killed Sandworms Drop Spice") result.killedSandwormsDropSpice = parseBool(value);
            else if (key == "Manual Carryall Drops") result.manualCarryallDrops = parseBool(value);
            else if (key == "Maximum Number of Units Override") result.maximumNumberOfUnitsOverride = std::stoi(value);
            else if (key == "Maximum Number of Harvesters Override") result.maximumNumberOfHarvestersOverride = std::stoi(value);
            else if (key == "Maximum Number of Construction Yards Override") result.maximumNumberOfConstructionYardsOverride = std::stoi(value);
            else if (key == "Original Unit Damage") result.originalUnitDamage = parseBool(value);
            else if (key == "Plan Building Sites") result.planBuildingSites = parseBool(value);
            else if (key == "Continuous Ground Steps") result.continuousGroundSteps = parseBool(value);
            else if (key == "Retry Planned Placement") result.retryPlannedPlacement = parseBool(value);
            else if (key == "Shared Yard Queue") result.sharedYardQueue = parseBool(value);
            else if (key == "Shared Factory Queue") result.sharedFactoryQueue = parseBool(value);
            else if (key == "Slow City Year") result.slowCityYear = parseBool(value);
            else if (key == "Micropolis Land Value") result.micropolisLandValue = parseBool(value);
            else if (key == "Research Lab") result.researchLab = parseBool(value);
            else if (key == "Research Pace") result.researchPace = TechResearch::sanitize(std::stoi(value));
            else if (key == "Trooper Anti-Air") result.trooperAntiAir = parseBool(value);
            else if (key == "Trooper Ornithopter Reach") result.trooperOrnithopterReach = parseBool(value);
            else if (key == "City Plane Defence") result.cityPlaneDefence = parseBool(value);
            else if (key == "City Plane Bombing") result.cityPlaneBombing = parseBool(value);
            else if (key == "Airport Ornithopter Patrol") result.airportOrnithopterPatrol = parseBool(value);
            else if (key == "City Plane Carpet Bombing") result.cityPlaneCarpetBombing = parseBool(value);
            else if (key == "City Plane Bombing Runs") result.cityPlaneBombingRuns = parseBool(value);
            else if (key == "City Plane Purchase") result.cityPlanePurchase = parseBool(value);
            else if (key == "City Plane Free Per Airport") result.cityPlaneFreePerAirport = parseBool(value);
            else if (key == "City Plane Crash Bombs") result.cityPlaneCrashBombs = parseBool(value);
            else if (key == "Garrisoning and Capturing") result.garrisoningAndCapturing = parseBool(value);
            else if (key == "All Units for All Houses") result.allUnitsForAllHouses = parseBool(value);
            else if (key == "Fremen Palace Worm") result.fremenPalaceWorm = parseBool(value);
            else if (key == "Parks Count As Roads") result.parksCountAsRoads = parseBool(value);
            else if (key == "Saboteur Hunt") result.saboteurHunt = parseBool(value);
            else if (key == "Saboteurs Skip City Zones") result.saboteurSkipsCityZones = parseBool(value);
            else if (key == "Hospital Care") result.hospitalCare = parseBool(value);
            else if (key == "Wounded Infantry Seek Hospital") result.woundedInfantrySeekHospital = parseBool(value);
            else if (key == "Turrets Can Fire On Buildings") {
                result.turretsFireOnBuildings = parseBool(value);
                turretsFireOnBuildingsKey = true;
            }
            else if (key == "Turrets Target Units Only" && !turretsFireOnBuildingsKey) result.turretsFireOnBuildings = !parseBool(value);
            else if (key == "Starport Population") result.starportPopulation = parseBool(value);
            else if (key == "Immortal Human Player") result.immortalHumanPlayer = parseBool(value);
            else if (key == "City Effects") result.cityEffects = parseBool(value);
            else if (key == "Selling Buildings") result.sellingBuildings = parseBool(value);
            else if (key == "Allied Control") result.alliedControl = parseBool(value);
            else if (key == "Allied Building") result.alliedBuilding = parseBool(value);
            else if (key == "Easy Mode") result.easyMode = parseBool(value);
            else if (key == "Chaos Mode") result.chaosMode = parseBool(value);
        }
        SDL_Log("ModManager: Loaded game options from %s", path.c_str());
    } catch (const std::exception& e) {
        SDL_Log("ModManager: Warning - failed to load game options from mod: %s", e.what());
    }
}

} // namespace

ModManager& ModManager::instance() {
    static ModManager instance;
    return instance;
}

ModManager::ModManager()
    : activeMod(VANILLA_MOD_NAME)
    , checksumsDirty(true)
    , initialized(false)
{
}

bool ModManager::isInitialized() const {
    return initialized;
}

ModManager::~ModManager() = default;

std::string ModManager::installerContentHash(const std::string& name) const {
    namespace fs = std::filesystem;
    if(name != VANILLA_MOD_NAME && name != DUNECITY_MOD_NAME && name != CIVWARS_MOD_NAME && megaDriveHackOf(name) == MegaDriveHack::None
       && !isBundledTornieFamilyBase(name) && name != DUNE2R_MOD_NAME) return {};
    try {
        // Cache individual file digests, not approval: every check enumerates the
        // payload again and invalidates changed files. No upload or profile stamp
        // can grant approval. The trusted side always comes from the installer.
        struct Cached { fs::file_time_type time; uintmax_t size; std::string hash; };
        static std::map<std::string, Cached> cache;
        const auto digest = [&](const fs::path& path) {
            if(!fs::is_regular_file(path) || fs::is_symlink(path))
                throw std::runtime_error("Missing or linked mod payload");
            const auto time = fs::last_write_time(path);
            const auto size = fs::file_size(path);
            auto& entry = cache[path.string()];
            if(entry.hash.empty() || entry.time != time || entry.size != size) {
                std::ifstream input(path, std::ios::binary);
                if(!input) throw std::runtime_error("Unreadable mod payload");
                std::ostringstream bytes; bytes << input.rdbuf();
                if(input.bad()) throw std::runtime_error("Cannot read mod payload");
                entry = {time, size, Workshop::hashBytes(bytes.str())};
            }
            return entry.hash;
        };
        const auto metadata = [](const INIFile& ini) {
            std::map<std::string, std::string> values;
            for(auto section = ini.begin(); section != ini.end(); ++section)
                for(auto key = section->begin(); key != section->end(); ++key)
                    values[section->getSectionName()+"/"+key->getKeyName()] = key->getStringValue();
            return values;
        };
        const auto collect = [&](const fs::path& root) {
            std::map<std::string, std::string> files;
            if(!fs::is_directory(root)) throw std::runtime_error("Missing installer payload");
            for(const auto& entry : fs::recursive_directory_iterator(root)) {
                if(entry.is_symlink()) throw std::runtime_error("Linked mod payload");
                if(!entry.is_regular_file()) continue;
                const auto relative = entry.path().lexically_relative(root).generic_string();
                if(relative == "mod.ini" || relative == "workshop-revision.ini"
                   || relative == MANAGED_MOD_STAMP || entry.path().filename() == ".DS_Store") continue;
                // Local extraction/refresh bookkeeping is not mod content. Keep
                // approval identical across desktop and Android, while still
                // hashing every actual skin manifest, icon and atlas.
                if(name == DUNECITY_MOD_NAME
                   && (relative == "graphics_skins/.bundled-skin-fingerprint"
                       || relative.rfind("graphics_skins/.dune2r_graphics_skins_", 0) == 0)) continue;
                // Applied to both the trusted and the actual collection, so approval
                // is the same whether the bundled payload is a shipped package (which
                // has no optional media) or a source checkout (which does).
                if(name == DUNE2R_MOD_NAME && isDune2RDownloadManagedPath(relative)) continue;
                if(isInstallOnlyPath(name, relative)) continue;
                files[relative] = digest(entry.path());
            }
            return files;
        };
        const fs::path installed = getModPath(name);
        // A submod's payload is only its own files. The rules it inherits are its parent's, and
        // that parent must itself be exactly its shipped mod.
        const auto chain = getRuleChain(name);
        const bool submod = chain.size() > 1;
        const std::string parentHash = submod ? installerContentHash(chain[1]) : std::string();
        if(submod && parentHash.empty()) return {};
        std::map<std::string, std::string> expected;
        INIFile expectedMetadata(false, std::string("Installer mod"));
        std::map<std::string, std::string> expectedValues;
        if(name == VANILLA_MOD_NAME || name == DUNECITY_MOD_NAME) {
            const bool city = name == DUNECITY_MOD_NAME;
            if(city) expected = collect(findBundledModPath(name));
            expectedMetadata.setStringValue("Mod", "Display Name", city ? "Dune City" : "Vanilla");
            expectedMetadata.setStringValue("Mod", "Author", "Dune Legacy Team");
            expectedMetadata.setStringValue("Mod", "Description", city
                ? "Hybrid RTS + city-builder mode (zones, overlays, city sim)." : "Default game settings");
            expectedMetadata.setStringValue("Mod", "Version", city ? DUNECITY_MOD_VERSION : "");
            expectedMetadata.setStringValue("Mod", "Game Version", VERSION);
            expectedMetadata.setStringValue("Mod", "Base Mod", "");
            expectedMetadata.setBoolValue("Mod", "Enables City Mode", city);
            expected[GAME_OPTIONS_FILE] = Workshop::hashBytes(city ? BundledGameOptions::city() : BundledGameOptions::vanilla());
        } else {
            const auto bundled = findBundledModPath(name);
            expected = collect(bundled);
            expectedValues = metadata(INIFile((bundled / MOD_INI_FILE).string()));
        }
        if(expectedValues.empty()) expectedValues = metadata(expectedMetadata);
        const fs::path defaults = getInstallConfigPath();
        if(!submod) {
            if(!expected.count(OBJECT_DATA_FILE)) expected[OBJECT_DATA_FILE] = digest(defaults / defaultObjectDataTemplateFor(name));
            if(!expected.count(QUANTBOT_CONFIG_FILE)) expected[QUANTBOT_CONFIG_FILE] = digest(defaults / QUANTBOT_CONFIG_DEFAULT);
            if(!expected.count(GAME_OPTIONS_FILE)) expected[GAME_OPTIONS_FILE] = Workshop::hashBytes(BundledGameOptions::vanilla());
        }
        if(!fs::is_regular_file(installed / MOD_INI_FILE)
           || metadata(INIFile((installed / MOD_INI_FILE).string())) != expectedValues) return {};
        auto actual = collect(installed);
        // Managed graphics mods can legitimately inherit the default rules.
        if(!submod) for(const auto* file : {OBJECT_DATA_FILE, QUANTBOT_CONFIG_FILE, GAME_OPTIONS_FILE})
            if(!actual.count(file)) actual[file] = digest(fs::path(getModPath(VANILLA_MOD_NAME)) / file);
        if(actual != expected) return {};
        std::string manifest;
        for(const auto& file : expected) manifest += file.first + "\n" + file.second + "\n";
        for(const auto& value : expectedValues) manifest += value.first + "=" + value.second + "\n";
        if(submod) manifest += "parent=" + parentHash + "\n";
        return Workshop::hashBytes(manifest);
    } catch(const std::exception&) {
        return {}; // Custom/missing/changed content remains usable through a lobby.
    }
}

void ModManager::initialize() {
    const HeadlessAssets::StartupTimer startupTimer("bundled_mods");
    activeContentBase.clear();
    activeDune2RRemasterPresentation = false;
    // Get mods base path in user config directory
    char tmp[FILENAME_MAX];
    if (fnkdat("mods", tmp, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT) < 0) {
        THROW(std::runtime_error, "fnkdat() failed for mods directory!");
    }
    modsBasePath = std::string(tmp);
    
    // Create mods directory if it doesn't exist
    // Note: createDir() handles "already exists" case gracefully
    createDir(modsBasePath);

    sharedBundledModsPath.clear();
    if(HeadlessAssets::enabled()) {
        if(const char* shared = std::getenv("DUNECITY_SHARED_MODS")) {
            sharedBundledModsPath = shared;
            if(vanillaNeedsReseed() || dunecityNeedsReseed()) {
                SDL_Log("ModManager: Shared probe payload is stale; using private profile copies");
                sharedBundledModsPath.clear();
            }
        }
    }
    const bool privateBundledMods = sharedBundledModsPath.empty();
    const bool seedOtherMods = privateBundledMods
        && !(HeadlessAssets::enabled() && std::getenv("DUNECITY_HEADLESS_SEED_ONLY"));
    
    // Seed vanilla mod if needed
    if (privateBundledMods && (!modExists(VANILLA_MOD_NAME) || vanillaNeedsReseed())) {
        seedVanillaFromDefaults();
    }

    // Seed built-in dunecity mod if needed
    if (privateBundledMods && (!modExists(DUNECITY_MOD_NAME) || dunecityNeedsReseed())) {
        seedDunecityFromDefaults();
    } else if(privateBundledMods) {
        // graphics_skins is a managed presentation payload, but the DuneCity
        // mod directory also holds user-facing configuration. An existing
        // profile therefore receives new Compacts and Icon Sprites - and
        // recovers a cache cleared from Settings > Advanced - without a
        // destructive full reseed.
        refreshBundledDunecityGraphicsSkins();
    }

    // Rules-only mods. CivWars derives from DuneCity: arbitrary scenarios retain their authored
    // starts and tech. The others are ROM hacks of the Mega Drive game (mod/MegaDriveHack.h).
    for(const char* name : {CIVWARS_MOD_NAME, RAZOR_MOD_NAME, FULL_VERSION_MOD_NAME, TOURNAMENT_EDITION_MOD_NAME, SEGA_ORIGINAL_MOD_NAME}) {
        const auto bundle = findBundledModPath(name);
        if(seedOtherMods && (!modExists(name) || managedModNeedsRefresh(getModPath(name), bundle)))
            refreshManagedMod(name, getModPath(name), bundle);
    }

    if(seedOtherMods) {
        for(const char* name : BUNDLED_TORNIE_FAMILY_MOD_NAMES) {
            if(!modExists(name) || tornieFamilyNeedsReseed(name)) {
                seedTornieFamilyFromDefaults(name);
            }
        }
    }

    // Dune2R is a bundled graphics payload. Refresh stale installed copies so
    // new manifests and atlases are not hidden by an older user-data folder.
    if (seedOtherMods && (!modExists(DUNE2R_MOD_NAME) || dune2rNeedsReseed())) {
        seedDune2RFromDefaults();
    }

    // Extra installer payloads are selectable, not approved/default mods.
    // Seed only missing folders; never replace a player's existing authored mod.
    const auto bundledMods = findBundledModPath(TORNIE_MOD_NAME).parent_path();
    if(seedOtherMods && !bundledMods.empty() && std::filesystem::is_directory(bundledMods)) {
        for(const auto& entry : std::filesystem::directory_iterator(bundledMods)) {
            const auto name = entry.path().filename().string();
            if(!entry.is_directory() || !isValidModName(name) || isRetiredBundledMod(name)
               || modExists(name)
               || !std::filesystem::is_regular_file(entry.path() / MOD_INI_FILE)) continue;
            const auto destination = std::filesystem::path(getModPath(name));
            if(!isSameDirectoryTree(entry.path(), destination))
                refreshManagedMod(name, destination, entry.path());
        }
    }

    // Remove stale installer-seeded copies of retired bundled mods so
    // existing profiles get the same clean mod picker as fresh installs.
    // Only delete folders carrying MANAGED_MOD_STAMP so authored mods are safe.
    if(seedOtherMods) {
        for(const char* retired : RETIRED_BUNDLED_MOD_NAMES) {
            const std::filesystem::path installed = getModPath(retired);
            std::error_code ec;
            if(std::filesystem::is_regular_file(installed / MANAGED_MOD_STAMP, ec)) {
                std::filesystem::remove_all(installed, ec);
                if(!ec) {
                    SDL_Log("ModManager: Removed retired managed mod '%s'", retired);
                }
            }
        }
    }

    // Load active mod from file
    loadActiveMod();

    // If the player previously had a retired bundled Tornie variant selected
    // and its managed folder was removed above, switch cleanly to Tornie.
    if(isRetiredBundledMod(activeMod) && !modExists(activeMod) && modExists(TORNIE_MOD_NAME)) {
        SDL_Log("ModManager: Active mod '%s' was retired from bundled distribution; switching to %s",
                activeMod.c_str(), TORNIE_MOD_NAME);
        activeMod = TORNIE_MOD_NAME;
        saveActiveMod();
    }

    // A new game on a shipped mod that was not this build's bytes (seededRulesDrift) was moved
    // onto an automatic snapshot of that copy, and the snapshot stayed the stored selection:
    // every picker shows it under the shipped mod's name, so nothing tells the player that new
    // games still run the old rules. The shipped mod was refreshed above; return to it. A save
    // or replay names its revision and activates it itself (WorkshopGameContent::resolveMod).
    if(isWorkshopSnapshotMod(activeMod) && modExists(activeMod)) {
        try {
            const std::string shipped = shippedModOfSnapshot(Workshop::store().get(activeMod.substr(3)), true);
            if(!shipped.empty()) {
                SDL_Log("ModManager: Active mod '%s' is an automatic snapshot of the shipped '%s' mod; "
                        "new games use the shipped mod", activeMod.c_str(), shipped.c_str());
                activeMod = shipped;
                saveActiveMod();
            }
        } catch(const std::exception&) { /* Not a stored revision: verified below like any other mod. */ }
    }

    // Dune 2R is now a Graphics Style rather than a gameplay mod. Migrate any
    // profile still pointing at it onto Vanilla with Dune 2R graphics enabled.
    if(isGraphicsOnlyMod(activeMod)) {
        SDL_Log("ModManager: Active mod '%s' is now a Graphics Style; migrating to vanilla",
                activeMod.c_str());
        settings.video.dune2rBeta = true;
        if(validatedGraphicsStyle(settings.video.graphicsStyle, settings.video.dune2rBeta) == GRAPHICS_STYLE_CLASSIC) {
            settings.video.graphicsStyle = GRAPHICS_STYLE_DUNE2R;
        }
        activeMod = VANILLA_MOD_NAME;
        saveActiveMod();
    }

    // A failed refresh must never leave startup pointing at a stale bundled
    // payload. Preserve user data, but disable the managed mod until a later
    // launch can refresh it successfully.
    const bool activeManagedModInvalid =
        (isBundledTornieFamilyBase(activeMod) && tornieFamilyNeedsReseed(activeMod))
        || (activeMod == DUNE2R_MOD_NAME && dune2rNeedsReseed())
        || ((activeMod == CIVWARS_MOD_NAME || megaDriveHackOf(activeMod) != MegaDriveHack::None)
            && managedModNeedsRefresh(getModPath(activeMod), findBundledModPath(activeMod)));

    // Verify the selected mod before any of its metadata or assets are read.
    if (!modExists(activeMod) || activeManagedModInvalid) {
        SDL_Log("ModManager: Active mod '%s' is missing or stale, falling back to vanilla",
                activeMod.c_str());
        activeMod = VANILLA_MOD_NAME;
        saveActiveMod();
    }

    try {
        std::string verifiedModPath;
        activeContentBase = resolveContentBase(activeMod, &verifiedModPath);
        const ModInfo activeInfo = readModIni(getModPath(activeMod));
        const ModInfo verifiedInfo = verifiedModPath.empty()
            ? activeInfo : readModIni(verifiedModPath);
        activeDune2RRemasterPresentation = dune2rUsesRemasterPresentation(
            activeMod, activeContentBase, verifiedInfo.baseMod.empty());
        loadActiveContentMetadata(verifiedInfo);
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Active mod '%s' metadata is invalid, falling back to vanilla: %s",
                activeMod.c_str(), e.what());
        activeMod = VANILLA_MOD_NAME;
        activeContentBase = VANILLA_MOD_NAME;
        activeVanillaRules = true;
        activeDune2RRemasterPresentation = false;
        activeTornieFamily = false;
        activeTornieFamilyLite = false;
        activeSpiceVariantMask = 0;
        activeTornieCustomUnitsAndBuildings = false;
        activeCustomHouse = {};
        activeGuestCustomHouse = {};
        activeMentats.clear();
        activePlayableHouses.clear();
        saveActiveMod();
    }
    initialized = true;
    invalidateQuantBotConfig();
    SDL_Log("ModManager: Initialized with active mod '%s'", activeMod.c_str());
}

std::string ModManager::getActiveModName() const {
    return activeMod;
}

bool ModManager::isTornieFamilyContent(const std::string& name) const {
    if(initialized && name == activeMod) return activeTornieFamily;
    return isTornieFamilyBase(getContentBase(name));
}


void ModManager::loadActiveContentMetadata(const ModInfo& info) {
    activeVanillaRules = activeContentBase == VANILLA_MOD_NAME && info.baseMod.empty();
    activeTornieFamily = isTornieFamilyBase(activeContentBase);
    activeTornieFamilyLite = activeContentBase == "TornieLite"
        || activeContentBase == "JerichoLite" || activeContentBase == "ArcaKevLite";
    activeCustomHouse = info.customHouse;
    activeGuestCustomHouse = {};
    activeMentats = info.mentats;
    activePlayableHouses = info.playableHouses;
    activeSpiceVariantMask = 0;
    activeTornieCustomUnitsAndBuildings = activeTornieFamily && info.customUnitsAndBuildings;
    if(activeTornieFamily) {
        activeGuestCustomHouse = info.guestCustomHouse;
        unsigned inheritedSpice = activeContentBase.compare(0, 7, "Jericho") == 0 ? 10u
            : activeContentBase.compare(0, 7, "ArcaKev") == 0 ? 9u : 5u;
        if(activeMod != activeContentBase) {
            const ModInfo base = readModIni(getModPath(activeContentBase));
            if(activePlayableHouses.empty()) activePlayableHouses = base.playableHouses;
            if(!activeCustomHouse.enabled) activeCustomHouse = base.customHouse;
            if(!activeGuestCustomHouse.enabled) activeGuestCustomHouse = base.guestCustomHouse;
            inheritedSpice = (inheritedSpice & ~base.spiceVariantOverrideMask) | base.spiceVariantMask;
            if(!info.customUnitsAndBuildingsOverride)
                activeTornieCustomUnitsAndBuildings = base.customUnitsAndBuildings;
        }
        activeSpiceVariantMask = (inheritedSpice & ~info.spiceVariantOverrideMask) | info.spiceVariantMask;
        if(activePlayableHouses.empty()) {
            throw std::runtime_error("Tornie-family content has no playable house roster");
        }
    } else if(activePlayableHouses.empty()) {
        for(int house = HOUSE_HARKONNEN; house < NUM_CAMPAIGN_HOUSES; ++house)
            activePlayableHouses.push_back(house);
    }
}

const CustomHouseInfo& ModManager::getActiveCustomHouseInfo() const {
    return activeCustomHouse;
}

const CustomHouseInfo& ModManager::getCustomHouseInfo(int house) const {
    static const CustomHouseInfo noHouse;
    if(house == HOUSE_CUSTOM) {
        return activeCustomHouse;
    }
    if(isTornieFamilyContentActive() && house == HOUSE_THARPIQUE) {
        return activeGuestCustomHouse;
    }
    return noHouse;
}

bool ModManager::isCustomHouseRegistered() const {
    return initialized && activeCustomHouse.enabled;
}

bool ModManager::isCustomHouseRegistered(int house) const {
    return initialized && getCustomHouseInfo(house).enabled;
}

const ModMentatInfo& ModManager::getActiveMentatInfo(int house) const {
    static const ModMentatInfo noOverride;
    if(isTornieFamilyContentActive() && house >= HOUSE_WILDSPADE && house <= HOUSE_THARPIQUE
       && (static_cast<std::size_t>(house) >= activeMentats.size() || !activeMentats[house].enabled)) {
        house = HOUSE_NEUTRAL + (house - HOUSE_WILDSPADE);
    }
    if(!initialized || house < 0 || static_cast<std::size_t>(house) >= activeMentats.size()) {
        return noOverride;
    }
    return activeMentats[house];
}

int ModManager::getEffectiveMentatIdentity(int house) const {
    const ModMentatInfo& overrideInfo = getActiveMentatInfo(house);
    int identity = overrideInfo.enabled && overrideInfo.identityHouse >= 0
        ? overrideInfo.identityHouse
        : house;

    if(identity == HOUSE_CUSTOM) {
        const CustomHouseInfo& info = getCustomHouseInfo(house);
        identity = info.enabled ? info.fallbackHouse : HOUSE_HARKONNEN;
    } else if(isTornieFamilyContentActive()
              && identity >= HOUSE_WILDSPADE && identity <= HOUSE_THARPIQUE) {
        const int localIdentity = HOUSE_NEUTRAL + (identity - HOUSE_WILDSPADE);
        if(localIdentity == HOUSE_CUSTOM) {
            identity = activeGuestCustomHouse.enabled
                ? activeGuestCustomHouse.fallbackHouse
                : HOUSE_HARKONNEN;
        } else {
            identity = localIdentity;
        }
    }

    switch(identity) {
        case HOUSE_HARKONNEN:
        case HOUSE_ATREIDES:
        case HOUSE_ORDOS:
        case HOUSE_FREMEN:
        case HOUSE_SARDAUKAR:
        case HOUSE_MERCENARY:
            return identity;
        case HOUSE_NEUTRAL:
            return HOUSE_HARKONNEN;
        case HOUSE_REBELS:
            return HOUSE_ATREIDES;
        default:
            return HOUSE_HARKONNEN;
    }
}

bool ModManager::isCityModeActive() const {
    if (!initialized) {
        return false;
    }
    if (!modExists(activeMod)) {
        return false;
    }
    return getModInfo(activeMod).enablesCityMode;
}

bool ModManager::setActiveMod(const std::string& name) {
    const HeadlessAssets::StartupTimer startupTimer("activate_mod");
    if (!modExists(name)) {
        SDL_Log("ModManager: Cannot activate mod '%s' - does not exist", name.c_str());
        return false;
    }
    if(isBundledTornieFamilyBase(name)) {
        std::string integrityError;
        if(!ModPayloadIntegrity::verifyChecksummedPayload(getModPath(name), integrityError,
                                                          MANAGED_MOD_STAMP)) {
            SDL_Log("ModManager: Cannot activate %s - integrity verification failed: %s",
                    name.c_str(), integrityError.c_str());
            return false;
        }
    }
    
    const std::string previousMod = activeMod;
    const std::string previousContentBase = activeContentBase;
    const bool previousDune2RRemasterPresentation = activeDune2RRemasterPresentation;
    const bool previousVanillaRules = activeVanillaRules;
    const bool previousTornieFamily = activeTornieFamily;
    const bool previousTornieFamilyLite = activeTornieFamilyLite;
    const unsigned previousSpiceVariantMask = activeSpiceVariantMask;
    const bool previousCustomUnitsAndBuildings = activeTornieCustomUnitsAndBuildings;
    const CustomHouseInfo previousCustomHouse = activeCustomHouse;
    const CustomHouseInfo previousGuestCustomHouse = activeGuestCustomHouse;
    const std::vector<ModMentatInfo> previousMentats = activeMentats;
    const std::vector<int> previousPlayableHouses = activePlayableHouses;

    try {
        activeMod = name;
        activeContentBase.clear();
        activeDune2RRemasterPresentation = false;
        std::string verifiedModPath;
        activeContentBase = resolveContentBase(activeMod, &verifiedModPath);
        const ModInfo activeInfo = readModIni(getModPath(activeMod));
        const ModInfo verifiedInfo = verifiedModPath.empty()
            ? activeInfo : readModIni(verifiedModPath);
        activeDune2RRemasterPresentation = dune2rUsesRemasterPresentation(
            activeMod, activeContentBase, verifiedInfo.baseMod.empty());
        loadActiveContentMetadata(verifiedInfo);
        checksumsDirty = true;
        resetHouseVisualHouseMapping();
        loadCustomPalette();
        applyCustomPaletteRuntimeHouseRamps();
        if(pTextManager != nullptr) {
            pTextManager->loadData();
        }
        if(pGFXManager != nullptr) {
            pGFXManager->invalidateAllSpriteTextures();
            pGFXManager->reloadAllObjectGraphicsForActiveMod();
        }
        if(pSFXManager != nullptr) {
            pSFXManager->reloadVoices();
        }
        updateMusicPlayerForActiveMod();
        saveActiveMod();
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Activation of '%s' failed, restoring '%s': %s",
                name.c_str(), previousMod.c_str(), e.what());
        activeMod = previousMod;
        activeContentBase = previousContentBase;
        activeDune2RRemasterPresentation = previousDune2RRemasterPresentation;
        activeVanillaRules = previousVanillaRules;
        activeTornieFamily = previousTornieFamily;
        activeTornieFamilyLite = previousTornieFamilyLite;
        activeSpiceVariantMask = previousSpiceVariantMask;
        activeTornieCustomUnitsAndBuildings = previousCustomUnitsAndBuildings;
        activeCustomHouse = previousCustomHouse;
        activeGuestCustomHouse = previousGuestCustomHouse;
        activeMentats = previousMentats;
        activePlayableHouses = previousPlayableHouses;
        checksumsDirty = true;
        resetHouseVisualHouseMapping();
        loadCustomPalette();
        applyCustomPaletteRuntimeHouseRamps();
        saveActiveMod();

        try {
            if(pTextManager != nullptr) {
                pTextManager->loadData();
            }
            if(pGFXManager != nullptr) {
                pGFXManager->invalidateAllSpriteTextures();
                pGFXManager->reloadAllObjectGraphicsForActiveMod();
            }
            if(pSFXManager != nullptr) {
                pSFXManager->reloadVoices();
            }
            updateMusicPlayerForActiveMod();
        } catch(const std::exception& restoreError) {
            SDL_Log("ModManager: Warning - restoring '%s' also failed: %s",
                    previousMod.c_str(), restoreError.what());
        }
        return false;
    }
    
    invalidateQuantBotConfig();
    SDL_Log("ModManager: Activated mod '%s'", name.c_str());
    return true;
}

bool ModManager::modExists(const std::string& name) const {
    if(!isValidModName(name)) {
        return false;
    }
    std::string modPath = getModPath(name);
    // Just check if mod.json exists - if file exists, directory must exist
    return existsFile(modPath + "/" + MOD_INI_FILE);
}

bool ModManager::isValidModName(const std::string& name) const {
    return ModTransferValidation::isValidModName(name);
}

bool ModManager::isGraphicsOnlyMod(const std::string& name) const {
    if(name == DUNE2R_MOD_NAME) return true;
    if(!isWorkshopSnapshotMod(name)) return false;
    try {
        std::string verifiedModPath;
        const std::string base = resolveContentBase(name, &verifiedModPath);
        if(base != DUNE2R_MOD_NAME) return false;
        const ModInfo info = readModIni(verifiedModPath.empty() ? getModPath(name) : verifiedModPath);
        return info.baseMod.empty();
    } catch(const std::exception&) {
        return false;
    }
}

std::vector<ModInfo> ModManager::listMods() const {
    std::vector<ModInfo> mods;
    
    SDL_Log("ModManager::listMods() - modsBasePath: %s", modsBasePath.c_str());
    
    // List directories in mods folder
    std::list<std::string> entries = getDirectoryList(modsBasePath);
    
    SDL_Log("ModManager::listMods() - found %zu directory entries", entries.size());
    
    for (const std::string& entry : entries) {
        std::string modPath = modsBasePath + "/" + entry;
        std::string jsonPath = modPath + "/" + MOD_INI_FILE;
        SDL_Log("ModManager::listMods() - checking entry '%s', json exists: %d", 
                entry.c_str(), existsFile(jsonPath) ? 1 : 0);
        if (existsFile(jsonPath)) {
            mods.push_back(getModInfo(entry));
        }
    }

    // Keep Vanilla, the Mega Drive hacks, Dune City, and Tornie at the top of every mod selection list,
    // followed by remaining mods sorted case-insensitively by display name.
    const auto priorityRank = [](const ModInfo& mod) -> int {
        if(mod.name == VANILLA_MOD_NAME) return 0;
        if(mod.name == RAZOR_MOD_NAME) return 1;
        if(mod.name == FULL_VERSION_MOD_NAME) return 2;
        if(mod.name == TOURNAMENT_EDITION_MOD_NAME) return 3;
        if(mod.name == SEGA_ORIGINAL_MOD_NAME) return 4;
        if(mod.name == DUNECITY_MOD_NAME) return 5;
        if(mod.name == TORNIE_MOD_NAME) return 6;
        return 7;
    };
    const auto lowerStr = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    };
    std::stable_sort(mods.begin(), mods.end(), [&](const ModInfo& a, const ModInfo& b) {
        const int rankA = priorityRank(a);
        const int rankB = priorityRank(b);
        if(rankA != rankB) return rankA < rankB;
        if(rankA < 7) return false;
        const std::string nameA = lowerStr(a.displayName.empty() ? a.name : a.displayName);
        const std::string nameB = lowerStr(b.displayName.empty() ? b.name : b.displayName);
        if(nameA != nameB) return nameA < nameB;
        return lowerStr(a.name) < lowerStr(b.name);
    });
    
    SDL_Log("ModManager::listMods() - returning %zu mods", mods.size());
    return mods;
}

std::string ModManager::shippedModOfSnapshot(const Workshop::Revision& revision, bool sameNameOnly) const {
    if(revision.kind != "mod") return {};
    auto manifest = revision.manifest;
    const auto field = manifest.find("\nid=" + revision.id + "\n");
    if(field == std::string::npos) return {};
    manifest.replace(field + 4, revision.id.size(), std::string(32, '0'));
    if(Workshop::hashBytes(manifest).substr(0,32) != revision.id) return {};   // an authored mod
    std::string byBase;
    for(const char* shipped : {VANILLA_MOD_NAME, DUNECITY_MOD_NAME, CIVWARS_MOD_NAME, TORNIE_MOD_NAME, DUNE2R_MOD_NAME, RAZOR_MOD_NAME,
                               FULL_VERSION_MOD_NAME, TOURNAMENT_EDITION_MOD_NAME, SEGA_ORIGINAL_MOD_NAME}) {
        if(!modExists(shipped) || resolveContentBase(shipped) != revision.base) continue;
        const std::string displayName = readModIni(getModPath(shipped)).displayName;
        if(revision.name == (displayName.empty() ? std::string(shipped) : displayName)) return shipped;
        if(byBase.empty() && revision.base == shipped) byBase = shipped;
    }
    return sameNameOnly ? std::string() : byBase;
}

std::vector<ModInfo> ModManager::listModChoices(bool includeGraphicsPacks) const {
    auto mods = listMods();
    const auto revisions = Workshop::store().list("mod"); // Metadata only; activation verifies file bytes.
    std::map<std::string, const Workshop::Revision*> byHash;
    for(const auto& revision : revisions) byHash.emplace(revision.hash, &revision);
    // A shipped mod that is not the installer's bytes is captured as an automatic Workshop
    // snapshot when a game starts on it. Its content-derived ID identifies it independently of
    // the current build; an authored mod has its own ID and must remain a separate choice.
    for(const auto& cached : mods) {
        if(!isWorkshopSnapshotMod(cached.name) || cached.revisionHash.empty()) continue;
        try {
            const auto found = byHash.find(cached.revisionHash);
            if(found == byHash.end()) continue;
            const std::string shipped = shippedModOfSnapshot(*found->second, false);
            for(auto& owner : mods) if(owner.name == shipped) owner.selectionAliases.push_back(cached.name);
        } catch(const std::exception&) { /* Unverified copies remain visible. */ }
    }
    std::vector<ModInfo> choices;
    for(const auto& mod : mods) {
        const bool alias = std::any_of(mods.begin(), mods.end(), [&](const ModInfo& owner) {
            return owner.name != mod.name && owner.matchesSelectionName(mod.name);
        });
        if(alias) continue;
        if(!includeGraphicsPacks && isGraphicsOnlyMod(mod.name)) continue;
        choices.push_back(mod);
    }
    return withoutRedundantWorkshopSnapshots(choices, [this, &byHash](const ModInfo& owner, const std::string& hash) {
        try {
            const auto found = byHash.find(hash);
            if(found == byHash.end()) return false;
            Workshop::store().verifyDirectory(*found->second, getModPath(owner.name));
            return true;
        } catch(const std::exception&) { return false; }
    });
}

ModInfo ModManager::getModInfo(const std::string& name) const {
    ModInfo info;
    info.name = name;
    
    std::string modPath = getModPath(name);
    
    // Check which files exist
    info.hasObjectData = existsFile(modPath + "/" + OBJECT_DATA_FILE);
    info.hasQuantBotConfig = existsFile(modPath + "/" + QUANTBOT_CONFIG_FILE);
    info.hasGameOptions = existsFile(modPath + "/" + GAME_OPTIONS_FILE);
    
    // Read mod.json if it exists
    std::string jsonPath = modPath + "/" + MOD_INI_FILE;
    if (existsFile(jsonPath)) {
        info = readModIni(modPath);
        info.name = name;  // Ensure name matches folder
    } else {
        info.displayName = name;
        info.author = "Unknown";
        info.description = "";
        info.gameVersion = "";
    }
    
    // Ensure string fields are never null (defensive)
    if(info.displayName.empty()) info.displayName = name;
    if(info.author.empty()) info.author = "Unknown";
    if(info.description.empty()) info.description = "";
    if(info.gameVersion.empty()) info.gameVersion = "";
    
    const auto revisionPath = std::filesystem::path(modPath) / "workshop-revision.ini";
    if(std::filesystem::exists(revisionPath)) {
        INIFile revision(revisionPath.string());
        info.revisionVersion = std::max(0, revision.getIntValue("Workshop", "Version", 0));
        const auto hash = revision.getStringValue("Workshop", "Hash", "");
        if(hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos) {
            info.revisionHash = hash;
            std::ifstream version(Workshop::store().root() / "revisions" / hash / "version");
            unsigned canonical = 0;
            if(version >> canonical) info.revisionVersion = canonical;
        }
    }

    // Mod releases are independent of application builds and Workshop revisions.
    if(name == DUNECITY_MOD_NAME) info.officialVersion = info.version;
    return info;
}

std::vector<std::string> ModManager::getRuleChain(const std::string& name) const {
    return ruleChainFrom(name, getModPath(name));
}

std::vector<std::string> ModManager::ruleChainFrom(const std::string& name,
                                                   const std::filesystem::path& directory) const {
    // A submod and its parent; the bound only stops a misconfigured chain.
    constexpr size_t maximumDepth = 4;
    std::vector<std::string> chain{name};
    if(isWorkshopSnapshotMod(name)) return chain;
    for(std::filesystem::path own = directory; chain.size() < maximumDepth; own = getModPath(chain.back())) {
        const std::string parent = declaredParentMod(own);
        if(parent.empty() || parent == VANILLA_MOD_NAME || isWorkshopSnapshotMod(parent) || !modExists(parent)
           || std::find(chain.begin(), chain.end(), parent) != chain.end()) break;
        chain.push_back(parent);
    }
    return chain;
}

std::string ModManager::getRulesOwner(const std::string& name) const {
    return getRuleChain(name).back();
}

std::vector<std::filesystem::path> ModManager::ruleDirectories(const std::vector<std::string>& chain,
                                                               const std::filesystem::path& own) const {
    std::vector<std::filesystem::path> directories{own};
    for(size_t i = 1; i < chain.size(); ++i) directories.emplace_back(getModPath(chain[i]));
    return directories;
}

std::string ModManager::resolveRuleFile(const std::vector<std::filesystem::path>& directories, bool vanillaItself,
                                        const char* file, const char* templateName) const {
    for(const auto& directory : directories) {
        const std::string path = directory.string() + "/" + file;
        if(existsFile(path)) return path;
    }
    // Fall back to vanilla, then to the install template if vanilla is missing it too.
    const std::string filePath = vanillaItself ? directories.front().string() + "/" + file
                                               : getModPath(VANILLA_MOD_NAME) + "/" + file;
    if(!existsFile(filePath) && templateName) {
        const std::string templatePath = getInstallConfigPath() + "/" + templateName;
        if(existsFile(templatePath)) {
            SDL_Log("ModManager: %s missing, using template: %s", file, templatePath.c_str());
            return templatePath;
        }
    }
    return filePath;
}

std::vector<std::string> ModManager::gameOptionsLayers(const std::vector<std::filesystem::path>& directories,
                                                       bool vanillaItself) const {
    // The rules owner's file, vanilla's when it has none; then each submod's own, if it has one.
    const std::string owner = directories.back().string() + "/" + GAME_OPTIONS_FILE;
    std::vector<std::string> layers{existsFile(owner) || vanillaItself
        ? owner : getModPath(VANILLA_MOD_NAME) + "/" + GAME_OPTIONS_FILE};
    for(auto directory = std::next(directories.rbegin()); directory != directories.rend(); ++directory) {
        const std::string path = directory->string() + "/" + GAME_OPTIONS_FILE;
        if(existsFile(path)) layers.push_back(path);
    }
    return layers;
}

std::vector<std::string> ModManager::getGameOptionsLayers(const std::string& name) const {
    return gameOptionsLayers(ruleDirectories(getRuleChain(name), getModPath(name)), name == VANILLA_MOD_NAME);
}

std::vector<std::string> ModManager::getActiveSubmodGameOptionKeys() const {
    std::vector<std::string> keys;
    if(!initialized) return keys;
    const auto layers = getGameOptionsLayers(activeMod);
    for(size_t layer = 1; layer < layers.size(); ++layer)
        for(const auto& entry : readGameOptionsEntries(layers[layer]))
            if(std::find(keys.begin(), keys.end(), entry.first) == keys.end()) keys.push_back(entry.first);
    return keys;
}

std::string ModManager::getObjectDataPath(const std::string& name) const {
    const auto chain = getRuleChain(name);
    return resolveRuleFile(ruleDirectories(chain, getModPath(name)),
                           name == VANILLA_MOD_NAME, OBJECT_DATA_FILE,
                           defaultObjectDataTemplateFor(chain.back()));
}

std::string ModManager::getQuantBotConfigPath(const std::string& name) const {
    return resolveRuleFile(ruleDirectories(getRuleChain(name), getModPath(name)),
                           name == VANILLA_MOD_NAME, QUANTBOT_CONFIG_FILE, QUANTBOT_CONFIG_DEFAULT);
}

std::string ModManager::getActiveObjectDataPath() const {
    return getObjectDataPath(activeMod);
}

std::string ModManager::getActiveQuantBotConfigPath() const {
    return getQuantBotConfigPath(activeMod);
}

SettingsClass::GameOptionsClass ModManager::loadEffectiveGameOptions(
    const SettingsClass::GameOptionsClass& baseOptions) const {
    
    // Start with base options
    SettingsClass::GameOptionsClass result = baseOptions;
    
    // The Research Lab belongs to Dune City. Elsewhere the Game Rules do not list it, so a choice kept
    // from an older version must not stay on where nobody can turn it off.
    const auto withoutResearch = [](SettingsClass::GameOptionsClass options) {
        options.researchLab = false;
        options.researchPace = TechResearch::Pace::Normal;
        return options;
    };

    // If vanilla mod or no mod system, just return base options
    if (!initialized || activeMod == VANILLA_MOD_NAME) {
        return withoutResearch(result);
    }

    // The rules owner's GameOptions.ini, then the player's own choices for that mod (saved from
    // the Options screen or a game lobby), then each submod's own GameOptions.ini. A submod's
    // rules win over its parent's and over the choices made for it: Civilization Wars keeps its
    // Research Lab whatever Dune City's Game Rules say, and plays every other Dune City choice.
    const auto layers = getGameOptionsLayers(activeMod);
    for(size_t layer = 0; layer < layers.size(); ++layer) {
        if(existsFile(layers[layer])) applyGameOptionsFile(layers[layer], result);
        if(layer > 0) continue;
        try {
            applyGameOptionsFromConfig(INIFile(getConfigFilepath()), userGameOptionsSection(), result);
        } catch (const std::exception& e) {
            SDL_Log("ModManager: Warning - could not read the player's game option overrides: %s", e.what());
        }
    }
    return isCityModeActive() ? result : withoutResearch(result);
}

ModChecksums ModManager::getEffectiveChecksums() const {
    if (checksumsDirty) {
        // Force recalculation by casting away const (cache pattern)
        const_cast<ModManager*>(this)->updateChecksums();
    }
    return cachedChecksums;
}

std::string ModManager::hashFileCanonical(const std::string& path) {
    // Compute canonical FNV-1a hash of an INI-style file.
    // "Canonical" means: skip comments, skip empty lines, trim whitespace,
    // so cosmetic edits don't change the hash.
    std::ifstream file(path);
    if (!file.is_open()) {
        return "FILE_NOT_FOUND";
    }

    std::string contents;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos) {
            continue;
        }
        size_t end = line.find_last_not_of(" \t");
        line = line.substr(start, end - start + 1);

        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }

        // Strip inline " ;" comments (whitespace-prefixed semicolon).
        size_t commentPos = line.find(" ;");
        if (commentPos != std::string::npos) {
            line = line.substr(0, commentPos);
            end = line.find_last_not_of(" \t");
            if (end != std::string::npos) {
                line = line.substr(0, end + 1);
            }
        }

        if (!line.empty()) {
            contents += line + '\n';
        }
    }
    file.close();

    uint64_t hash = 14695981039346656037ULL;
    const uint64_t prime = 1099511628211ULL;
    for (char c : contents) {
        hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        hash *= prime;
    }

    char hashStr[17];
    snprintf(hashStr, sizeof(hashStr), "%016llx", (unsigned long long)hash);
    return std::string(hashStr);
}

std::string ModManager::hashGameOptionsLayers(const std::vector<std::string>& layers) {
    // No GameOptions.ini file: a constant hash to indicate "no game options file".
    const auto hash = [](const std::string& path) {
        return existsFile(path) ? hashFileCanonical(path) : std::string("0000000000000000");
    };
    if(layers.size() == 1) return hash(layers.front());
    // A submod's rules: its parent's file, then its own, in order.
    uint64_t combined = 14695981039346656037ULL;
    for(const auto& layer : layers) appendFingerprintBytes(combined, hash(layer) + "\n");
    char value[17];
    std::snprintf(value, sizeof(value), "%016llx", static_cast<unsigned long long>(combined));
    return value;
}

bool ModManager::installedObjectDataDiffersFromDefaults(const std::string& modName) const {
    const std::string installed = getModPath(modName) + "/" + OBJECT_DATA_FILE;
    std::string defaults = getInstallConfigPath() + "/" + defaultObjectDataTemplateFor(modName);

    if(isTornieFamilyBase(modName)) {
        const auto bundled = findBundledModPath(modName);
        if(!bundled.empty()) defaults = (bundled / OBJECT_DATA_FILE).string();
    }

    if (!existsFile(installed) || !existsFile(defaults)) {
        return false;  // Existence check already triggers reseed; don't double-fire.
    }

    return hashFileCanonical(installed) != hashFileCanonical(defaults);
}

const char* ModManager::seededRulesDrift(const std::string& modName) const {
    const std::string installed = getModPath(modName) + "/";
    const std::string defaults = getInstallConfigPath() + "/";
    // The two files seeding copies. Without the shipped file there is nothing to reseed from.
    const std::pair<const char*, const char*> copied[] = {
        {OBJECT_DATA_FILE, defaultObjectDataTemplateFor(modName)},
        {QUANTBOT_CONFIG_FILE, QUANTBOT_CONFIG_DEFAULT}};
    for(const auto& [file, shipped] : copied) {
        if(existsFile(defaults + shipped) && readCompleteFile(installed + file) != readCompleteFile(defaults + shipped))
            return file;
    }
    const bool city = modName == DUNECITY_MOD_NAME;
    const std::string options = city ? BundledGameOptions::city() : BundledGameOptions::vanilla();
    if(readCompleteFile(installed + GAME_OPTIONS_FILE) != options) return GAME_OPTIONS_FILE;
    const std::string canonicalIni = canonicalShippedModIni(city);
    if(!canonicalIni.empty() && readCompleteFile(installed + MOD_INI_FILE) != canonicalIni) return MOD_INI_FILE;
    if(existsFile(installed + WORKSHOP_REVISION_FILE)) return WORKSHOP_REVISION_FILE;
    return nullptr;
}

std::string ModManager::combineChecksumParts(const std::string& objectDataHash,
                                             const std::string& quantBotHash,
                                             const std::string& gameOptionsHash,
                                             const std::string& customHouseHash,
                                             const std::string& engineCompatibility) {
    const std::string combined = objectDataHash + quantBotHash + gameOptionsHash
        + customHouseHash + engineCompatibility;

    uint64_t hash = 14695981039346656037ULL;
    const uint64_t prime = 1099511628211ULL;
    for (char c : combined) {
        hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        hash *= prime;
    }

    char hashStr[17];
    snprintf(hashStr, sizeof(hashStr), "%016llx", (unsigned long long)hash);
    return std::string(hashStr);
}

std::string ModManager::computeCombinedChecksumForDirectory(const std::string& modName,
                                                            const std::filesystem::path& directory) const {
    // Mirrors updateChecksums(), but resolves the mod's own files inside 'directory' instead
    // of inside the installed mod, so a staged payload can be checked before it is installed.
    const auto chain = ruleChainFrom(modName, directory);
    const auto directories = ruleDirectories(chain, directory);
    const bool vanillaItself = modName == VANILLA_MOD_NAME;
    const std::string root = directory.string();

    const std::string objectDataHash =
        hashFileCanonical(resolveRuleFile(directories, vanillaItself, OBJECT_DATA_FILE,
                                          defaultObjectDataTemplateFor(chain.back())));
    const std::string quantBotHash =
        hashFileCanonical(resolveRuleFile(directories, vanillaItself, QUANTBOT_CONFIG_FILE, QUANTBOT_CONFIG_DEFAULT));
    const std::string gameOptionsHash = hashGameOptionsLayers(gameOptionsLayers(directories, vanillaItself));

    const std::string customHousePath = root + "/" + CUSTOM_HOUSE_CONFIG;
    const std::string customHouseHash = existsFile(customHousePath)
        ? hashFileCanonical(customHousePath)
        : std::string();

    std::string engineCompatibility;
    if(isTornieFamilyBase(modName) || isTornieFamilyBase(readModIni(root).baseMod)) {
        const std::string manifestPath = root + "/manifest.json";
        const std::string checksumsPath = root + "/checksums.sha256";
        engineCompatibility = TORNIE_ENGINE_COMPATIBILITY;
        engineCompatibility += ':';
        engineCompatibility += existsFile(manifestPath)
            ? hashFileCanonical(manifestPath)
            : "MANIFEST_NOT_FOUND";
        engineCompatibility += ':';
        engineCompatibility += existsFile(checksumsPath)
            ? Dune2RAssetManager::sha256File(checksumsPath)
            : "CHECKSUMS_NOT_FOUND";
        engineCompatibility += ':' + hashFileCanonical(root + "/" + MOD_INI_FILE);
    }

    return combineChecksumParts(objectDataHash, quantBotHash, gameOptionsHash,
                                customHouseHash, engineCompatibility);
}

bool ModManager::acceptsSavedChecksum(const std::string& saved) const {
    const ModChecksums current = getEffectiveChecksums();
    if(saved == current.combined) return true;
    // Razor's GameOptions.ini before manual carryall drops became its default.
    return activeMod == "Razor"
        && saved == combineChecksumParts(current.objectData, current.quantBotConfig, "735b3895d9b652d0", current.customHouse, "");
}

void ModManager::updateChecksums() {
    cachedChecksums.objectData = hashFileCanonical(getActiveObjectDataPath());
    cachedChecksums.quantBotConfig = hashFileCanonical(getActiveQuantBotConfigPath());

    // Game options: always hash the mod's GameOptions.ini files (for all mods including vanilla).
    // This ensures all players with the same mod version get the same checksum.
    // Runtime game settings (from Dune Legacy.ini) are synced separately via the game lobby.
    cachedChecksums.gameOptions = hashGameOptionsLayers(getGameOptionsLayers(activeMod));
    
    const std::string customHousePath = getModPath(activeMod) + "/" + CUSTOM_HOUSE_CONFIG;
    cachedChecksums.customHouse = existsFile(customHousePath)
        ? hashFileCanonical(customHousePath)
        : std::string();

    std::string engineCompatibility;
    if(isTornieFamilyContentActive()) {
        const std::string manifestPath = getModPath(activeMod) + "/manifest.json";
        const std::string checksumsPath = getModPath(activeMod) + "/checksums.sha256";
        engineCompatibility = TORNIE_ENGINE_COMPATIBILITY;
        engineCompatibility += ':';
        engineCompatibility += existsFile(manifestPath)
            ? hashFileCanonical(manifestPath)
            : "MANIFEST_NOT_FOUND";
        engineCompatibility += ':';
        engineCompatibility += existsFile(checksumsPath)
            ? Dune2RAssetManager::sha256File(checksumsPath)
            : "CHECKSUMS_NOT_FOUND";
        engineCompatibility += ':' + hashFileCanonical(getModPath(activeMod) + "/" + MOD_INI_FILE);
    }

    // Leave all non-family checksums unchanged; family peers additionally pin
    // the engine capability, manifest and complete checksummed payload.
    cachedChecksums.combined = combineChecksumParts(cachedChecksums.objectData,
                                                    cachedChecksums.quantBotConfig,
                                                    cachedChecksums.gameOptions,
                                                    cachedChecksums.customHouse,
                                                    engineCompatibility);

    checksumsDirty = false;
    SDL_Log("ModManager: Updated checksums - OD:%s QB:%s GO:%s Combined:%s",
            cachedChecksums.objectData.c_str(), cachedChecksums.quantBotConfig.c_str(),
            cachedChecksums.gameOptions.c_str(), cachedChecksums.combined.c_str());
}

void ModManager::setChecksums(const std::string& objectDataHash, 
                              const std::string& quantBotHash,
                              const std::string& gameOptionsHash) {
    // Set checksums from externally computed values (e.g., from loaded in-memory data)
    cachedChecksums.objectData = objectDataHash;
    cachedChecksums.quantBotConfig = quantBotHash;
    cachedChecksums.gameOptions = gameOptionsHash;
    
    // Compute combined hash
    std::string combined = objectDataHash + quantBotHash + gameOptionsHash;
    uint64_t hash = 14695981039346656037ULL;
    const uint64_t prime = 1099511628211ULL;
    for (char c : combined) {
        hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        hash *= prime;
    }
    char hashStr[17];
    snprintf(hashStr, sizeof(hashStr), "%016llx", (unsigned long long)hash);
    cachedChecksums.combined = std::string(hashStr);
    
    checksumsDirty = false;
}

bool ModManager::createMod(const std::string& name, const std::string& baseMod) {
    if (!isValidModName(name) || name == VANILLA_MOD_NAME) {
        SDL_Log("ModManager: Invalid mod name '%s'", name.c_str());
        return false;
    }
    
    if (modExists(name)) {
        SDL_Log("ModManager: Mod '%s' already exists", name.c_str());
        return false;
    }
    
    if (!modExists(baseMod)) {
        SDL_Log("ModManager: Base mod '%s' does not exist", baseMod.c_str());
        return false;
    }
    
    std::string newModPath = getModPath(name);
    std::string baseModPath = getModPath(baseMod);
    
    SDL_Log("ModManager::createMod - newModPath: %s", newModPath.c_str());
    SDL_Log("ModManager::createMod - baseModPath: %s", baseModPath.c_str());
    
    const std::filesystem::path stage = newModPath + ".stage-" + Workshop::newID();
    bool installedDraft = false;
    try {
        // Capture first: every copied asset, campaign, palette and rule is hash checked.
        const auto base = Workshop::saveMod(baseMod);
        std::filesystem::create_directories(stage);
        // Android libc++ does not support recursive filesystem::copy. Copy the
        // verified manifest explicitly, including every nested authored asset.
        for(const auto& file : base.files) {
            const auto destination = stage / file.path;
            std::filesystem::create_directories(destination.parent_path());
            std::filesystem::copy_file(std::filesystem::path(base.directory) / file.path, destination);
        }
        ModInfo info = getModInfo(baseMod);
        info.description = "Custom mod based on " + info.displayName;
        info.name = name;
        info.displayName = name;
        info.author = "User";
        info.baseMod = getContentBase(baseMod);
        info.gameVersion = VERSION;
        if(!writeModInfo(stage.string(), info)) throw std::runtime_error("Cannot write copied mod metadata");
        // The new item gets a new permanent identity when first saved; no ownership is copied.
        std::filesystem::rename(stage, newModPath);
        installedDraft = true;
        Workshop::saveMod(name);
        return true;
    } catch(const std::exception& e) {
        std::error_code ignored;
        std::filesystem::remove_all(stage, ignored);
        if(installedDraft) std::filesystem::remove_all(newModPath, ignored);
        SDL_Log("ModManager: Cannot create mod: %s", e.what());
        return false;
    }
}

bool ModManager::deleteMod(const std::string& name) {
    if (!isValidModName(name) || name == VANILLA_MOD_NAME) {
        SDL_Log("ModManager: Cannot delete vanilla mod");
        return false;
    }
    
    if (!modExists(name)) {
        SDL_Log("ModManager: Mod '%s' does not exist", name.c_str());
        return false;
    }
    
    // If this is the active mod, switch to vanilla first
    if (activeMod == name) {
        setActiveMod(VANILLA_MOD_NAME);
    }
    
    std::string modPath = getModPath(name);
    
    // Delete mod files
    const char* filesToDelete[] = {
        OBJECT_DATA_FILE,
        QUANTBOT_CONFIG_FILE,
        GAME_OPTIONS_FILE,
        MOD_INI_FILE
    };
    
    for (const char* file : filesToDelete) {
        std::string filePath = modPath + "/" + file;
        if (existsFile(filePath)) {
            deleteFile(filePath);
        }
    }
    
    // Delete mod directory
    deleteFile(modPath);
    
    SDL_Log("ModManager: Deleted mod '%s'", name.c_str());
    return true;
}

bool ModManager::saveReceivedMod(const std::string& modName, const std::string& packagedData) {
    return saveReceivedMod(modName, packagedData, std::string());
}

bool ModManager::saveReceivedMod(const std::string& modName, const std::string& packagedData,
                                 const std::string& expectedChecksum) {
    if (!isValidModName(modName) || modName == VANILLA_MOD_NAME) {
        SDL_Log("ModManager: Invalid mod name for save: '%s'", modName.c_str());
        return false;
    }

    constexpr std::size_t MAX_RECEIVED_MOD_SIZE = 10U * 1024U * 1024U;
    constexpr uint32_t MAX_RECEIVED_MOD_FILES = 4096;
    constexpr uint32_t MAX_RECEIVED_PATH_LENGTH = 512;
    if(packagedData.size() > MAX_RECEIVED_MOD_SIZE) {
        SDL_Log("ModManager: Received mod exceeds the size limit");
        return false;
    }

    SDL_Log("ModManager: Saving received mod '%s' (%zu bytes)", modName.c_str(), packagedData.size());

    const std::filesystem::path modPath = getModPath(modName);
    const std::filesystem::path stagedPath = modPath.string() + ".incoming";
    const std::filesystem::path backupPath = modPath.string() + ".previous";
    std::error_code ignored;
    std::filesystem::remove_all(stagedPath, ignored);
    std::filesystem::remove_all(backupPath, ignored);

    auto fail = [&](const char* message) {
        SDL_Log("ModManager: %s", message);
        std::error_code cleanupError;
        std::filesystem::remove_all(stagedPath, cleanupError);
        return false;
    };

    try {
        std::filesystem::create_directories(stagedPath);
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Could not create received-mod staging directory: %s", e.what());
        return false;
    }

    // Unpack the packaged data
    // Format: numFiles (4 bytes) + [nameLen (4 bytes) + name + dataLen (4 bytes) + data] * numFiles
    if (packagedData.size() < sizeof(uint32_t)) {
        return fail("Packaged data too small");
    }

    size_t offset = 0;
    uint32_t numFiles;
    memcpy(&numFiles, packagedData.data() + offset, sizeof(numFiles));
    offset += sizeof(numFiles);
    if(numFiles == 0 || numFiles > MAX_RECEIVED_MOD_FILES) {
        return fail("Received mod has an invalid file count");
    }

    SDL_Log("ModManager: Unpacking %u files", numFiles);

    std::set<std::string> receivedPathKeys;

    // Subtraction form throughout: 'offset' never exceeds packagedData.size(), while the
    // additive form wraps on 32-bit size_t targets (wasm32) and lets a crafted length pass.
    for (uint32_t i = 0; i < numFiles; i++) {
        if (!ModTransferValidation::fitsWithinPayload(offset, sizeof(uint32_t), packagedData.size())) {
            return fail("Unexpected end of received mod while reading a path length");
        }

        uint32_t nameLen;
        memcpy(&nameLen, packagedData.data() + offset, sizeof(nameLen));
        offset += sizeof(nameLen);

        if (nameLen == 0 || nameLen > MAX_RECEIVED_PATH_LENGTH
            || !ModTransferValidation::fitsWithinPayload(offset, nameLen, packagedData.size())) {
            return fail("Received mod contains an invalid path length");
        }

        std::string fileName(packagedData.data() + offset, nameLen);
        offset += nameLen;

        std::filesystem::path relativePath;
        if(!ModTransferValidation::normalizeRelativeFilePath(fileName, relativePath)) {
            return fail("Received mod contains an invalid or non-portable path");
        }
        if(relativePath.generic_string() == MANAGED_MOD_STAMP) {
            return fail("Received mod contains reserved local metadata");
        }
        if(!receivedPathKeys.insert(ModTransferValidation::portablePathKey(relativePath)).second) {
            return fail("Received mod contains duplicate or case-colliding paths");
        }

        if (!ModTransferValidation::fitsWithinPayload(offset, sizeof(uint32_t), packagedData.size())) {
            return fail("Unexpected end of received mod while reading a file length");
        }

        uint32_t dataLen;
        memcpy(&dataLen, packagedData.data() + offset, sizeof(dataLen));
        offset += sizeof(dataLen);

        if (!ModTransferValidation::fitsWithinPayload(offset, dataLen, packagedData.size())) {
            return fail("Unexpected end of received mod while reading file data");
        }

        const std::filesystem::path filePath = stagedPath / relativePath;
        try {
            std::filesystem::create_directories(filePath.parent_path());
        } catch(const std::exception&) {
            return fail("Could not create a received-mod subdirectory");
        }
        std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            return fail("Could not create a received-mod file");
        }

        file.write(packagedData.data() + offset, dataLen);
        file.close();
        if(!file) {
            return fail("Could not finish writing a received-mod file");
        }
        offset += dataLen;
    }

    if(offset != packagedData.size()) {
        return fail("Received mod contains trailing data");
    }
    if(!std::filesystem::is_regular_file(stagedPath / MOD_INI_FILE)) {
        return fail("Received mod does not contain mod.ini");
    }
    if(isTornieFamilyBase(modName)) {
        std::string integrityError;
        if(!ModPayloadIntegrity::verifyChecksummedPayload(stagedPath, integrityError,
                                                          MANAGED_MOD_STAMP)) {
            SDL_Log("ModManager: Received %s payload failed integrity verification: %s",
                    modName.c_str(), integrityError.c_str());
            return fail("Received family payload failed integrity verification");
        }
    }

    // Verify while still staged: nothing is installed, and nothing can be activated, unless
    // the payload produces the checksum the lobby verified against. This is an integrity and
    // ordering guarantee, not authentication - the same peer supplied both.
    if(!expectedChecksum.empty()) {
        const std::string stagedChecksum = computeCombinedChecksumForDirectory(modName, stagedPath);
        if(stagedChecksum != expectedChecksum) {
            SDL_Log("ModManager: Received mod checksum mismatch (staged=%s, expected=%s)",
                    stagedChecksum.c_str(), expectedChecksum.c_str());
            return fail("Received mod failed checksum verification");
        }
    }

    if(modName.rfind("ws-", 0) == 0) {
        try {
            INIFile meta((stagedPath / "workshop-revision.ini").string());
            const auto hash = meta.getStringValue("Workshop", "Hash", "");
            if(modName != "ws-" + hash || !meta.getBoolValue("Workshop", "Immutable", false))
                return fail("Received revision identity does not match its installed name");
            const auto revision = Workshop::store().importRevision(
                Workshop::unhex(meta.getStringValue("Workshop", "Manifest", "")), hash,
                meta.getIntValue("Workshop", "Version", 0), stagedPath);
            if(revision.kind != "mod") return fail("Received revision is not a mod");
            Workshop::store().verifyDirectory(revision, stagedPath);
        } catch(const std::exception& error) {
            SDL_Log("ModManager: Workshop verification failed: %s", error.what());
            return fail("Received mod failed complete revision verification");
        }
    }

    try {
        if(std::filesystem::exists(modPath)) {
            std::filesystem::rename(modPath, backupPath);
        }
        try {
            std::filesystem::rename(stagedPath, modPath);
        } catch(...) {
            if(std::filesystem::exists(backupPath) && !std::filesystem::exists(modPath)) {
                std::filesystem::rename(backupPath, modPath);
            }
            throw;
        }
        std::filesystem::remove_all(backupPath);
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Could not install received mod atomically: %s", e.what());
        std::filesystem::remove_all(stagedPath, ignored);
        return false;
    }

    SDL_Log("ModManager: Mod '%s' saved successfully", modName.c_str());
    checksumsDirty = true;  // Checksums need recalculation
    return true;
}

void ModManager::seedVanillaFromDefaults() {
    SDL_Log("ModManager: Seeding vanilla mod from install defaults...");
    
    std::string vanillaPath = getModPath(VANILLA_MOD_NAME);
    std::string installConfigPath = getInstallConfigPath();
    
    // Create vanilla directory (createDir handles "already exists" gracefully)
    createDir(vanillaPath);
    
    // Copy ObjectData.ini.default -> ObjectData.ini
    std::string srcObjectData = installConfigPath + "/" + OBJECT_DATA_DEFAULT;
    std::string dstObjectData = vanillaPath + "/" + OBJECT_DATA_FILE;
    if (existsFile(srcObjectData)) {
        copyFile(srcObjectData, dstObjectData);
        SDL_Log("ModManager: Copied %s", OBJECT_DATA_FILE);
    } else {
        SDL_Log("ModManager: Warning - %s not found at %s", OBJECT_DATA_DEFAULT, srcObjectData.c_str());
    }
    
    // Copy QuantBot Config.ini.default -> QuantBot Config.ini
    std::string srcQuantBot = installConfigPath + "/" + QUANTBOT_CONFIG_DEFAULT;
    std::string dstQuantBot = vanillaPath + "/" + QUANTBOT_CONFIG_FILE;
    if (existsFile(srcQuantBot)) {
        copyFile(srcQuantBot, dstQuantBot);
        SDL_Log("ModManager: Copied %s", QUANTBOT_CONFIG_FILE);
    } else {
        SDL_Log("ModManager: Warning - %s not found at %s", QUANTBOT_CONFIG_DEFAULT, srcQuantBot.c_str());
    }
    
    // Create GameOptions.ini with defaults (extracted from Dune Legacy.ini defaults)
    std::string gameOptionsPath = vanillaPath + "/" + GAME_OPTIONS_FILE;
    if (BundledGameOptions::write(gameOptionsPath, BundledGameOptions::vanilla())) {
        SDL_Log("ModManager: Created %s", GAME_OPTIONS_FILE);
    }
    
    // Write canonical LF-only mod.ini so every install produces the same Workshop revision hash.
    writeCanonicalShippedModIni(vanillaPath, false);

    SDL_Log("ModManager: Vanilla mod seeded successfully");
}

void ModManager::seedDunecityFromDefaults() {
    SDL_Log("ModManager: Seeding dunecity mod from install defaults...");

    std::string dunecityPath = getModPath(DUNECITY_MOD_NAME);
    std::string installConfigPath = getInstallConfigPath();

    createDir(dunecityPath);

    // Copy ObjectData.dunecity.default -> ObjectData.ini (separate from vanilla's ObjectData.ini.default)
    std::string srcObjectData = installConfigPath + "/" + DUNECITY_OBJECT_DATA_DEFAULT;
    std::string dstObjectData = dunecityPath + "/" + OBJECT_DATA_FILE;
    if (existsFile(srcObjectData)) {
        copyFile(srcObjectData, dstObjectData);
        SDL_Log("ModManager: Copied %s -> %s (dunecity)", DUNECITY_OBJECT_DATA_DEFAULT, OBJECT_DATA_FILE);
    } else {
        SDL_Log("ModManager: Warning - %s not found at %s", DUNECITY_OBJECT_DATA_DEFAULT, srcObjectData.c_str());
    }

    // Copy QuantBot Config.ini.default -> QuantBot Config.ini
    std::string srcQuantBot = installConfigPath + "/" + QUANTBOT_CONFIG_DEFAULT;
    std::string dstQuantBot = dunecityPath + "/" + QUANTBOT_CONFIG_FILE;
    if (existsFile(srcQuantBot)) {
        copyFile(srcQuantBot, dstQuantBot);
        SDL_Log("ModManager: Copied %s (dunecity)", QUANTBOT_CONFIG_FILE);
    } else {
        SDL_Log("ModManager: Warning - %s not found at %s", QUANTBOT_CONFIG_DEFAULT, srcQuantBot.c_str());
    }

    // GameOptions.ini: dunecity tunes game switches for city-builder play
    // (open map, sandworm respawn/spice, concrete required, rocket-turrets
    // need power). The city-mode toggle itself lives in mod.ini.
    std::string gameOptionsPath = dunecityPath + "/" + GAME_OPTIONS_FILE;
    if (BundledGameOptions::write(gameOptionsPath, BundledGameOptions::city())) {
        SDL_Log("ModManager: Created %s (dunecity)", GAME_OPTIONS_FILE);
    }

    writeCanonicalShippedModIni(dunecityPath, true);

    // Install bundled graphics-only skins without deleting locally mounted
    // authored assets. The normal config files above remain authoritative;
    // this directory carries presentation payloads only.
    refreshBundledDunecityGraphicsSkins();

    SDL_Log("ModManager: Dunecity mod seeded successfully");
}

void ModManager::refreshBundledDunecityGraphicsSkins() const {
    const std::filesystem::path bundledRoot = findBundledModPath(DUNECITY_MOD_NAME);
    const std::filesystem::path bundledSkins = bundledRoot / "graphics_skins";
    if(bundledRoot.empty() || !std::filesystem::is_directory(bundledSkins)) {
        SDL_Log("ModManager: Bundled DuneCity graphics skins are unavailable");
        return;
    }

    if(HeadlessAssets::enabled() && std::getenv("DUNECITY_HEADLESS_SEED_ONLY")) {
        // This transient process never starts a game or pins a revision. The
        // shared fixture publisher stages these exact installer bytes before
        // hashing/sealing the complete mod, outside the native rules-seed bound.
        SDL_Log("HEADLESS_MOD_ARTWORK_V1: %s", bundledSkins.string().c_str());
        return;
    }

    try {
        const std::filesystem::path installedSkins =
            std::filesystem::path(getModPath(DUNECITY_MOD_NAME)) / "graphics_skins";
        // Android extracts its bundled payload directly into the app's
        // writable mod directory, and a portable install can symlink the two
        // together. In that layout source and destination are the same tree, so
        // copying would truncate the art; the APK skin marker refreshes it.
        if(isSameDirectoryTree(bundledSkins, installedSkins)) {
            SDL_Log("ModManager: DuneCity graphics skins already staged in app storage");
            return;
        }

        // The fingerprint covers bundled art bytes, so an unchanged payload
        // exits here. Repeated launches therefore copy nothing at all; this is
        // the only refresh trigger, a changed skin no longer forces a
        // destructive reseed of the DuneCity gameplay configuration.
        const auto fingerprint = bundledModFingerprint(bundledSkins);
        const std::filesystem::path stampPath = installedSkins / ".bundled-skin-fingerprint";
        std::ifstream installedStamp(stampPath);
        std::string installedFingerprint;
        std::getline(installedStamp, installedFingerprint);
        if(!fingerprint.empty() && installedFingerprint == fingerprint) {
            SDL_Log("ModManager: DuneCity graphics cache is current (%s)", fingerprint.c_str());
            return;
        }

        std::filesystem::create_directories(installedSkins);
        std::size_t copiedFiles = 0;
        // The fingerprint above is the only skip: once it says the payload
        // moved, every bundled file is rewritten. A per-file size or timestamp
        // shortcut would keep stale bytes whenever authored art changed without
        // changing its byte count, and the stamp below would then claim the
        // cache is current.
        //
        // Android's libc++ filesystem implementation reports
        // "Function not implemented" for recursive directory copy.
        // Copy files individually; this also preserves locally authored
        // files that are absent from the bundled presentation payload.
        for(const auto& entry : std::filesystem::recursive_directory_iterator(bundledSkins)) {
            const auto relative = std::filesystem::relative(entry.path(), bundledSkins);
            const auto destination = installedSkins / relative;
            if(entry.is_directory()) {
                std::filesystem::create_directories(destination);
                continue;
            }
            if(!entry.is_regular_file()) continue;

            std::filesystem::create_directories(destination.parent_path());
            // Android's external-storage filesystem may reject
            // copy_file(overwrite_existing) with EEXIST. Stream the
            // bundled bytes to a replacement file instead.
            std::ifstream sourceFile(entry.path(), std::ios::binary);
            std::ofstream destinationFile(destination, std::ios::binary | std::ios::trunc);
            if(sourceFile && destinationFile) {
                std::vector<char> buffer(65536); // heap: reached from mod activation under Game::initGame
                while(sourceFile.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || sourceFile.gcount() > 0) {
                    destinationFile.write(buffer.data(), sourceFile.gcount());
                    if(!destinationFile) break;
                }
                destinationFile.flush();
            }
            if(!sourceFile.eof() || sourceFile.bad() || !destinationFile) {
                throw std::runtime_error("could not refresh bundled skin " + relative.string());
            }
            ++copiedFiles;
        }
        // Stamp only after every bundled file landed: an exception above leaves
        // the previous fingerprint (or none) in place so the next start retries.
        if(fingerprint.empty()) {
            throw std::runtime_error("could not fingerprint the bundled skin payload");
        }
        std::ofstream stamp(stampPath, std::ios::trunc);
        stamp << fingerprint << "\n";
        stamp.close();
        if(stamp.fail()) {
            throw std::runtime_error("could not write bundled-skin fingerprint");
        }
        SDL_Log("ModManager: Refreshed bundled DuneCity graphics skins (%zu files, %s)",
                copiedFiles, fingerprint.c_str());
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Warning - DuneCity graphics skins were not copied: %s", e.what());
    }
}

bool ModManager::clearDunecityGraphicsCache() const {
    const std::filesystem::path modRoot =
        std::filesystem::path(getModPath(DUNECITY_MOD_NAME)).lexically_normal();
    const std::filesystem::path graphicsCache =
        (modRoot / "graphics_skins").lexically_normal();

    // Keep this operation deliberately narrower than a mod reset. It is exposed
    // in Settings > Advanced and must never remove gameplay configuration,
    // saves, or another selectable mod.
    if(graphicsCache.filename() != "graphics_skins"
       || graphicsCache.parent_path() != modRoot) {
        SDL_Log("ModManager: Refusing unsafe DuneCity graphics-cache path: %s",
                graphicsCache.string().c_str());
        return false;
    }

    const std::filesystem::path bundledRoot = findBundledModPath(DUNECITY_MOD_NAME);
    const bool cacheIsBundledTree = !bundledRoot.empty()
        && isSameDirectoryTree(bundledRoot / "graphics_skins", graphicsCache);
#ifndef __ANDROID__
    // A desktop install that mounts its shipped payload directly as the profile
    // copy has no second source to recover from: removing it would require a
    // reinstall, so refuse rather than destroy the artwork.
    if(cacheIsBundledTree) {
        SDL_Log("ModManager: DuneCity graphics cache is the bundled payload; nothing to clear");
        return false;
    }
#else
    // Android stages the APK payload in place, so bundled and installed are the
    // same tree - but the APK is still a second source. The staging marker lives
    // inside graphics_skins, so removing the directory removes the marker and
    // the launcher re-extracts exactly this subtree on the next start. Gameplay
    // configuration, other mods, saves, and settings keep their own markers and
    // are not re-extracted.
    (void)cacheIsBundledTree;
#endif

    std::error_code error;
    const auto removed = std::filesystem::remove_all(graphicsCache, error);
    if(error) {
        SDL_Log("ModManager: Could not clear DuneCity graphics cache '%s': %s",
                graphicsCache.string().c_str(), error.message().c_str());
        return false;
    }

    SDL_Log("ModManager: Cleared DuneCity graphics cache (%llu entries removed)",
            static_cast<unsigned long long>(removed));
    return true;
}

void ModManager::seedTornieFamilyFromDefaults(const std::string& name) {
    SDL_Log("ModManager: Seeding %s mod from bundled install...", name.c_str());
    refreshManagedMod(name, getModPath(name), findBundledModPath(name));
}

void ModManager::seedDune2RFromDefaults() {
    SDL_Log("ModManager: Seeding Dune2R mod from bundled install...");
    refreshManagedMod(DUNE2R_MOD_NAME, getModPath(DUNE2R_MOD_NAME),
                      findBundledModPath(DUNE2R_MOD_NAME));
}

bool ModManager::dune2rNeedsReseed() const {
    const std::filesystem::path installed = getModPath(DUNE2R_MOD_NAME);
    const std::filesystem::path bundled = findBundledModPath(DUNE2R_MOD_NAME);

    if(managedModNeedsRefresh(installed, bundled)) {
        SDL_Log("ModManager: Dune2R managed payload changed, needs reseed");
        return true;
    }

    // Workshop capture can materialize Vanilla's effective rules inside the
    // managed Dune2R shell. Refresh that copy when the installer defaults
    // change, even if the independently versioned graphics shell did not.
    if(!std::filesystem::is_regular_file(bundled / OBJECT_DATA_FILE)
       && installedObjectDataDiffersFromDefaults(DUNE2R_MOD_NAME)) {
        SDL_Log("ModManager: Dune2R inherited ObjectData drifted from defaults, needs reseed");
        return true;
    }

    if(!std::filesystem::is_regular_file(installed / MOD_INI_FILE)
       || !std::filesystem::is_regular_file(installed / GAME_OPTIONS_FILE)
       || !std::filesystem::is_directory(installed / "graphics_hd" / "units")) {
        SDL_Log("ModManager: Dune2R payload is incomplete, needs reseed");
        return true;
    }

    if(!std::filesystem::is_regular_file(bundled / MOD_INI_FILE)) {
        return false;
    }

    const ModInfo installedInfo = readModIni(installed.string());
    const ModInfo bundledInfo = readModIni(bundled.string());
    if(installedInfo.version != bundledInfo.version
       || installedInfo.gameVersion != bundledInfo.gameVersion) {
        SDL_Log("ModManager: Dune2R version mismatch (%s/%s vs %s/%s), needs reseed",
                installedInfo.version.c_str(), installedInfo.gameVersion.c_str(),
                bundledInfo.version.c_str(), bundledInfo.gameVersion.c_str());
        return true;
    }

    return false;
}

bool ModManager::dunecityNeedsReseed() const {
    std::string dunecityPath = getModPath(DUNECITY_MOD_NAME);

    std::string objectDataPath = dunecityPath + "/" + OBJECT_DATA_FILE;
    std::string quantBotPath = dunecityPath + "/" + QUANTBOT_CONFIG_FILE;
    std::string gameOptionsPath = dunecityPath + "/" + GAME_OPTIONS_FILE;
    std::string modIniPath = dunecityPath + "/" + MOD_INI_FILE;

    if (!existsFile(objectDataPath)) {
        SDL_Log("ModManager: Dunecity missing %s, needs reseed", OBJECT_DATA_FILE);
        return true;
    }
    if (!existsFile(quantBotPath)) {
        SDL_Log("ModManager: Dunecity missing %s, needs reseed", QUANTBOT_CONFIG_FILE);
        return true;
    }
    if (!existsFile(gameOptionsPath)) {
        SDL_Log("ModManager: Dunecity missing %s, needs reseed", GAME_OPTIONS_FILE);
        return true;
    }
    if (!existsFile(modIniPath)) {
        SDL_Log("ModManager: Dunecity missing %s, needs reseed", MOD_INI_FILE);
        return true;
    }

    ModInfo info = readModIni(dunecityPath);
    if (info.gameVersion != VERSION) {
        SDL_Log("ModManager: Dunecity version mismatch (%s vs %s), needs reseed",
                info.gameVersion.c_str(), VERSION);
        return true;
    }

    // Self-heal: if a previous build wrote the mod.ini without the city-mode
    // flag set, reseed so it gets the correct metadata.
    if (!info.enablesCityMode) {
        SDL_Log("ModManager: Dunecity mod.ini missing 'Enables City Mode = true', needs reseed");
        return true;
    }

    // A missing, stale, or manually cleared graphics_skins tree is repaired by
    // refreshBundledDunecityGraphicsSkins(), which only touches that subtree.
    // Reseeding for presentation payloads would also rewrite gameplay config.

    if (installedObjectDataDiffersFromDefaults(DUNECITY_MOD_NAME)) {
        SDL_Log("ModManager: Dunecity %s drifted from defaults, needs reseed", OBJECT_DATA_FILE);
        return true;
    }

    if (info.version != DUNECITY_MOD_VERSION) {
        SDL_Log("ModManager: Dunecity mod version mismatch (%s vs %s), needs reseed",
                info.version.c_str(), DUNECITY_MOD_VERSION);
        return true;
    }

    if (const char* file = seededRulesDrift(DUNECITY_MOD_NAME)) {
        SDL_Log("ModManager: Dunecity %s is not this build's shipped file, needs reseed", file);
        return true;
    }

    return false;
}

bool ModManager::tornieFamilyNeedsReseed(const std::string& name) const {
    const std::filesystem::path installed = getModPath(name);
    const auto bundled = findBundledModPath(name);
    if(managedModNeedsRefresh(installed, bundled)) return true;

    for(const char* file : {MOD_INI_FILE, OBJECT_DATA_FILE, QUANTBOT_CONFIG_FILE,
                           GAME_OPTIONS_FILE, CUSTOM_HOUSE_CONFIG, "manifest.json",
                           "checksums.sha256"}) {
        if(!std::filesystem::is_regular_file(installed / file)) return true;
    }
    if(!std::filesystem::is_directory(installed / "campaign")
       || !std::filesystem::is_directory(installed / "data")) return true;
    if(!bundled.empty()
       && hashFileCanonical((installed / "checksums.sha256").string())
          != hashFileCanonical((bundled / "checksums.sha256").string())) return true;

    std::string integrityError;
    if(!ModPayloadIntegrity::verifyChecksummedPayload(installed, integrityError,
                                                      MANAGED_MOD_STAMP)) {
        SDL_Log("ModManager: %s payload integrity check failed (%s), needs refresh",
                name.c_str(), integrityError.c_str());
        return true;
    }
    return installedObjectDataDiffersFromDefaults(name);
}


bool ModManager::vanillaNeedsReseed() const {
    std::string vanillaPath = getModPath(VANILLA_MOD_NAME);
    
    // Check if all required files exist
    std::string objectDataPath = vanillaPath + "/" + OBJECT_DATA_FILE;
    std::string quantBotPath = vanillaPath + "/" + QUANTBOT_CONFIG_FILE;
    std::string gameOptionsPath = vanillaPath + "/" + GAME_OPTIONS_FILE;
    std::string modIniPath = vanillaPath + "/" + MOD_INI_FILE;
    
    if (!existsFile(objectDataPath)) {
        SDL_Log("ModManager: Vanilla missing %s, needs reseed", OBJECT_DATA_FILE);
        return true;
    }
    if (!existsFile(quantBotPath)) {
        SDL_Log("ModManager: Vanilla missing %s, needs reseed", QUANTBOT_CONFIG_FILE);
        return true;
    }
    if (!existsFile(gameOptionsPath)) {
        SDL_Log("ModManager: Vanilla missing %s, needs reseed", GAME_OPTIONS_FILE);
        return true;
    }
    if (!existsFile(modIniPath)) {
        SDL_Log("ModManager: Vanilla missing %s, needs reseed", MOD_INI_FILE);
        return true;
    }
    
    // Also reseed if game version doesn't match
    ModInfo info = readModIni(vanillaPath);
    if (info.gameVersion != VERSION) {
        SDL_Log("ModManager: Vanilla version mismatch (%s vs %s), needs reseed",
                info.gameVersion.c_str(), VERSION);
        return true;
    }

    if (installedObjectDataDiffersFromDefaults(VANILLA_MOD_NAME)) {
        SDL_Log("ModManager: Vanilla %s drifted from defaults, needs reseed", OBJECT_DATA_FILE);
        return true;
    }

    if (const char* file = seededRulesDrift(VANILLA_MOD_NAME)) {
        SDL_Log("ModManager: Vanilla %s is not this build's shipped file, needs reseed", file);
        return true;
    }

    return false;
}

std::string ModManager::getModsBasePath() const {
    return modsBasePath;
}

std::string ModManager::getModPath(const std::string& name) const {
    if(name.empty()) {
        return modsBasePath;  // Safety: avoid trailing slash + empty name
    }
    if(!sharedBundledModsPath.empty() && (name == VANILLA_MOD_NAME || name == DUNECITY_MOD_NAME))
        return sharedBundledModsPath + "/" + name;
    return modsBasePath + "/" + name;
}

void ModManager::loadActiveMod() {
    std::string activeModFile = modsBasePath + "/" + ACTIVE_MOD_FILE;
    
    if (existsFile(activeModFile)) {
        std::ifstream file(activeModFile);
        if (file.is_open()) {
            std::getline(file, activeMod);
            file.close();
            
            // Trim whitespace
            while (!activeMod.empty() && (activeMod.back() == '\n' || activeMod.back() == '\r' || activeMod.back() == ' ')) {
                activeMod.pop_back();
            }
        }
    }
    
    // Default to vanilla if empty or invalid
    if (activeMod.empty()) {
        activeMod = VANILLA_MOD_NAME;
    }
}

void ModManager::saveActiveMod() const {
    std::string activeModFile = modsBasePath + "/" + ACTIVE_MOD_FILE;
    
    std::ofstream file(activeModFile);
    if (file.is_open()) {
        file << activeMod << "\n";
        file.close();
    }
}

ModInfo ModManager::readModIni(const std::string& modPath) const {
    ModInfo info;
    std::string iniPath = modPath + "/" + MOD_INI_FILE;
    
    std::ifstream file(iniPath);
    if (!file.is_open()) {
        return info;
    }
    
    // Simple INI parsing (key = value format)
    auto trim = [](std::string& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    };

    // Use the shared parser so quoted values and other sections cannot override metadata.
    INIFile metadata(iniPath);
    info.displayName = metadata.getStringValue("Mod", "Display Name", "");
    info.author = metadata.getStringValue("Mod", "Author", "");
    info.description = metadata.getStringValue("Mod", "Description", "");
    info.version = metadata.getStringValue("Mod", "Version", "");
    info.baseMod = metadata.getStringValue("Mod", "Base Mod", "");
    info.gameVersion = metadata.getStringValue("Mod", "Game Version", "");
    info.enablesCityMode = metadata.getBoolValue("Mod", "Enables City Mode", false);
    std::istringstream roster(metadata.getStringValue("Content Options", "Playable Houses", ""));
    std::string houseValue;
    while(std::getline(roster, houseValue, ',')) {
        trim(houseValue);
        int house = -1;
        if(CustomHouseConfig::parseInteger(houseValue, house) && isPlayerHouseID(house)
           && std::find(info.playableHouses.begin(), info.playableHouses.end(), house) == info.playableHouses.end())
            info.playableHouses.push_back(house);
    }
    for(const auto& option : {std::pair{"Green Spice", 1u}, std::pair{"Red Spice", 2u},
                             std::pair{"Purple Spice", 4u}, std::pair{"Blue Spice", 8u}}) {
        if(metadata.hasKey("Content Options", option.first)) {
            info.spiceVariantOverrideMask |= option.second;
            if(metadata.getBoolValue("Content Options", option.first, false))
                info.spiceVariantMask |= option.second;
        }
    }
    info.customUnitsAndBuildingsOverride = metadata.hasKey("Content Options", "Custom Units and Buildings");
    info.customUnitsAndBuildings = metadata.getBoolValue("Content Options", "Custom Units and Buildings", true);
    file.close();
    std::string line;

    info.mentats.resize(NUM_HOUSE_COLOR_SLOTS);
    std::vector<bool> requestedMentatEnabled(NUM_HOUSE_COLOR_SLOTS, false);
    std::vector<bool> mentatFieldsValid(NUM_HOUSE_COLOR_SLOTS, true);
    std::ifstream mentatFile(iniPath);
    if(mentatFile.is_open()) {
        int mentatHouse = -1;
        while(std::getline(mentatFile, line)) {
            trim(line);
            if(line.empty() || line[0] == '#' || line[0] == ';') continue;

            if(line.front() == '[' && line.back() == ']') {
                std::string section = line.substr(1, line.size() - 2);
                trim(section);
                mentatHouse = -1;
                const std::string prefix = "Mentat ";
                if(section.rfind(prefix, 0) == 0) {
                    int parsedHouse = -1;
                    if(CustomHouseConfig::parseInteger(section.substr(prefix.size()), parsedHouse)
                       && parsedHouse >= 0 && parsedHouse < NUM_HOUSE_COLOR_SLOTS) {
                        mentatHouse = parsedHouse;
                    }
                }
                continue;
            }

            if(mentatHouse < 0) continue;
            const size_t mentatEqualsPos = line.find('=');
            if(mentatEqualsPos == std::string::npos) continue;

            std::string mentatKey = line.substr(0, mentatEqualsPos);
            std::string mentatValue = line.substr(mentatEqualsPos + 1);
            trim(mentatKey);
            trim(mentatValue);
            ModMentatInfo& mentat = info.mentats[mentatHouse];

            auto parseIntegerField = [&](int& destination) {
                if(!CustomHouseConfig::parseInteger(mentatValue, destination)) {
                    mentatFieldsValid[mentatHouse] = false;
                }
            };
            auto parseDoubleField = [&](double& destination) {
                if(!ModMentatConfig::parseDouble(mentatValue, destination)) {
                    mentatFieldsValid[mentatHouse] = false;
                }
            };
            auto parseBooleanField = [&](bool& destination) {
                if(!ModMentatConfig::parseBoolean(mentatValue, destination)) {
                    mentatFieldsValid[mentatHouse] = false;
                }
            };

            if(mentatKey == "Enabled") {
                bool requestedEnabled = false;
                if(ModMentatConfig::parseBoolean(mentatValue, requestedEnabled)) {
                    requestedMentatEnabled[mentatHouse] = requestedEnabled;
                } else {
                    mentatFieldsValid[mentatHouse] = false;
                }
            }
            else if(mentatKey == "Identity House") parseIntegerField(mentat.identityHouse);
            else if(mentatKey == "Background") mentat.backgroundAsset = mentatValue;
            else if(mentatKey == "Foreground") mentat.foregroundAsset = mentatValue;
            else if(mentatKey == "Eyes") mentat.eyesAsset = mentatValue;
            else if(mentatKey == "Eyes Frames") parseIntegerField(mentat.eyesFrames);
            else if(mentatKey == "Eyes Frame Rate") parseDoubleField(mentat.eyesFrameRate);
            else if(mentatKey == "Eyes Double") parseBooleanField(mentat.doubleEyes);
            else if(mentatKey == "Eyes Transparent Color") parseIntegerField(mentat.eyesTransparentColor);
            else if(mentatKey == "Eyes X") parseIntegerField(mentat.eyesX);
            else if(mentatKey == "Eyes Y") parseIntegerField(mentat.eyesY);
            else if(mentatKey == "Mouth") mentat.mouthAsset = mentatValue;
            else if(mentatKey == "Mouth Frames") parseIntegerField(mentat.mouthFrames);
            else if(mentatKey == "Mouth Frame Rate") parseDoubleField(mentat.mouthFrameRate);
            else if(mentatKey == "Mouth Double") parseBooleanField(mentat.doubleMouth);
            else if(mentatKey == "Mouth Transparent Color") parseIntegerField(mentat.mouthTransparentColor);
            else if(mentatKey == "Mouth X") parseIntegerField(mentat.mouthX);
            else if(mentatKey == "Mouth Y") parseIntegerField(mentat.mouthY);
            else if(mentatKey == "Use Base Extras") parseBooleanField(mentat.useBaseExtras);
            else if(mentatKey == "Eyes Crop Y") parseIntegerField(mentat.eyesCropY);
            else if(mentatKey == "Eyes Crop Height") parseIntegerField(mentat.eyesCropHeight);
            else if(mentatKey == "Eyes Width") parseIntegerField(mentat.eyesWidth);
            else if(mentatKey == "Eyes Height") parseIntegerField(mentat.eyesHeight);
            else if(mentatKey == "Mouth Crop Y") parseIntegerField(mentat.mouthCropY);
            else if(mentatKey == "Mouth Crop Height") parseIntegerField(mentat.mouthCropHeight);
            else if(mentatKey == "Mouth Width") parseIntegerField(mentat.mouthWidth);
            else if(mentatKey == "Mouth Height") parseIntegerField(mentat.mouthHeight);
            else if(mentatKey == "Eyes Brightness") parseIntegerField(mentat.eyesBrightness);
            else if(mentatKey == "Mouth Brightness") parseIntegerField(mentat.mouthBrightness);
            else if(mentatKey == "Rest From Background") parseBooleanField(mentat.restFromBackground);
            else if(mentatKey == "Faction Tint") parseBooleanField(mentat.factionTint);
            else if(mentatKey == "Eyes Patch") {
                if(!ModMentatConfig::parsePatch(mentatValue, mentat.eyesPatches))
                    mentatFieldsValid[mentatHouse] = false;
            } else if(mentatKey == "Mouth Patch") {
                if(!ModMentatConfig::parsePatch(mentatValue, mentat.mouthPatches))
                    mentatFieldsValid[mentatHouse] = false;
            } else if(mentatKey == "Foreground Polygon") {
                if(!ModMentatConfig::parsePolygon(mentatValue, mentat.foregroundPolygon))
                    mentatFieldsValid[mentatHouse] = false;
            }
        }
    }

    for(int house = 0; house < NUM_HOUSE_COLOR_SLOTS; ++house) {
        ModMentatInfo& mentat = info.mentats[house];
        mentat.enabled = requestedMentatEnabled[house]
            && mentatFieldsValid[house]
            && ModMentatConfig::isValid(mentat);
        if(requestedMentatEnabled[house] && !mentat.enabled) {
            SDL_Log("ModManager: Ignoring invalid Mentat %d configuration in %s", house, modPath.c_str());
        }
    }

    // Keep the existing raw House-field parsing semantics for non-family mods.
    // The second registration uses exactly the same validation and path rules.
    std::ifstream customFile(modPath + "/" + CUSTOM_HOUSE_CONFIG);
    if(customFile.is_open()) {
        CustomHouseInfo* registrations[] = {&info.customHouse, &info.guestCustomHouse};
        bool requestedEnabled[] = {false, false};
        bool numericFieldsValid[] = {true, true};
        int registration = -1;
        while(std::getline(customFile, line)) {
            trim(line);
            if(line.empty() || line[0] == '#' || line[0] == ';') continue;
            if(line.front() == '[' && line.back() == ']') {
                std::string section = line.substr(1, line.size() - 2);
                trim(section);
                registration = section == "House" ? 0 : section == "Guest House" ? 1 : -1;
                continue;
            }
            if(registration < 0) continue;
            const auto equals = line.find('=');
            if(equals == std::string::npos) continue;
            std::string key = line.substr(0, equals), value = line.substr(equals + 1);
            trim(key);
            trim(value);
            CustomHouseInfo& house = *registrations[registration];
            if(key == "Enabled") {
                requestedEnabled[registration] = value == "true" || value == "1" || value == "yes";
            } else if(key == "Display Name") {
                house.displayName = value;
            } else if(key == "Scenario Letter" && value.size() == 1) {
                const char c = value[0];
                house.scenarioLetter = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
            } else if(key == "Region Prefix") {
                house.regionPrefix = value;
                for(char& c : house.regionPrefix) if(c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
            } else if(key == "Palette Index") {
                if(!CustomHouseConfig::parseInteger(value, house.paletteIndex)) numericFieldsValid[registration] = false;
            } else if(key == "Fallback House") {
                if(!CustomHouseConfig::parseInteger(value, house.fallbackHouse)) numericFieldsValid[registration] = false;
            } else if(key == "Herald") {
                if(CustomHouseConfig::isSafeAssetPath(value)) house.heraldAsset = value;
                else SDL_Log("ModManager: Ignoring unsafe custom-house herald path in %s", modPath.c_str());
            } else if(key == "House Name Voice") {
                if(CustomHouseConfig::isSafeAssetPath(value)) house.houseNameVoiceAsset = value;
                else SDL_Log("ModManager: Ignoring unsafe custom-house voice path in %s", modPath.c_str());
            } else if(key == "Voice Playback Rate") {
                double parsed = house.voicePlaybackRate;
                if(CustomHouseConfig::parseDouble(value, parsed) && CustomHouseConfig::isValidVoicePlaybackRate(parsed))
                    house.voicePlaybackRate = parsed;
                else SDL_Log("ModManager: Ignoring invalid custom-house voice playback rate in %s", modPath.c_str());
            } else if(key == "Voice Gain") {
                double parsed = house.voiceGain;
                if(CustomHouseConfig::parseDouble(value, parsed) && CustomHouseConfig::isValidVoiceGain(parsed))
                    house.voiceGain = parsed;
                else SDL_Log("ModManager: Ignoring invalid custom-house voice gain in %s", modPath.c_str());
            }
        }
        for(int i = 0; i < 2; ++i) {
            CustomHouseInfo& house = *registrations[i];
            house.enabled = requestedEnabled[i] && !house.displayName.empty() && numericFieldsValid[i]
                && house.scenarioLetter >= 'A' && house.scenarioLetter <= 'Z'
                && house.regionPrefix.size() == 3
                && house.regionPrefix.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos
                && house.paletteIndex >= 0 && house.paletteIndex <= 248
                && house.fallbackHouse >= 0 && house.fallbackHouse < NUM_LEGACY_HOUSES;
            if(requestedEnabled[i] && !house.enabled)
                SDL_Log("ModManager: Ignoring invalid generic custom-house registration in %s", modPath.c_str());
        }
    }
    return info;
}

bool ModManager::writeModInfo(const std::string& modPath, const ModInfo& info) const {
    const auto path = std::filesystem::path(modPath) / MOD_INI_FILE;
    const auto temp = (path.parent_path() / ".mod-metadata-writing").string();
    try {
        auto metadataFile = std::filesystem::exists(path)
            ? std::make_unique<INIFile>(path.string())
            : std::make_unique<INIFile>(false, std::string("Mod metadata"));
        INIFile& ini = *metadataFile;
        ini.setStringValue("Mod", "Display Name", info.displayName);
        ini.setStringValue("Mod", "Author", info.author);
        ini.setStringValue("Mod", "Description", info.description);
        ini.setStringValue("Mod", "Version", info.version);
        ini.setStringValue("Mod", "Game Version", info.gameVersion);
        ini.setStringValue("Mod", "Base Mod", info.baseMod);
        ini.setBoolValue("Mod", "Enables City Mode", info.enablesCityMode);
        if(!ini.saveChangesTo(temp)) throw std::runtime_error("Cannot finish writing mod metadata");
        Workshop::replaceFile(temp, path);
        return true;
    } catch(const std::exception& e) {
        SDL_Log("ModManager: Cannot save metadata: %s", e.what());
        std::error_code ignored; std::filesystem::remove(temp, ignored);
        return false;
    }
}

std::string ModManager::getContentBase(const std::string& name) const {
    if(name == activeMod && !activeContentBase.empty()) return activeContentBase;
    return resolveContentBase(name);
}

bool ModManager::isDuneCityFamily(const std::string& name) const {
    return getContentBase(name) == DUNECITY_MOD_NAME;
}

std::string ModManager::resolveContentBase(const std::string& name,
                                           std::string* verifiedModPath) const {
    if(verifiedModPath) verifiedModPath->clear();
    if(!isValidModName(name)) return name;
    const auto path = std::filesystem::path(getModPath(name));
    if(name.rfind("ws-", 0) == 0) {
        // This sidecar is excluded from package hashing. It may locate a verified
        // manifest but must never supply simulation capabilities itself.
        INIFile meta((path / "workshop-revision.ini").string());
        const auto hash = meta.getStringValue("Workshop", "Hash", "");
        if(hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos
           || name != "ws-" + hash || !meta.getBoolValue("Workshop", "Immutable", false))
            throw std::runtime_error("Invalid immutable mod identity.");
        const auto revision = Workshop::store().get(hash);
        if(revision.kind != "mod") throw std::runtime_error("The selected revision is not a mod.");
        if(verifiedModPath) *verifiedModPath = revision.directory;
        return revision.base;
    }
    try {
        const auto info = readModIni(path.string());
        return info.baseMod.empty() ? name : info.baseMod;
    } catch(...) { return name; }

}

std::string ModManager::getInstallConfigPath() const {
    // Template files (.default) are in the game's data directory under config/
    return getDuneLegacyDataDir() + "/config";
}
