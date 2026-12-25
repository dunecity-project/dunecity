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

#include <GameInitSettings.h>
#include <misc/ReworkedCampaign.h>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionsCampaign.h>
#include <misc/CampaignControls.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/FileManager.h>
#include <MapSeed.h>
#include <Network/CustomGamePlayerPolicy.h>
#include <misc/SDL2pp.h>
#include <algorithm>
#include <charconv>
#include <limits>
#include <string_view>

#include <misc/IFileStream.h>
#include <misc/IMemoryStream.h>
#include <misc/InputStream.h>
#include <misc/string_util.h>
#include <misc/exceptions.h>
#include <misc/SaveCompat.h>
#include <mmath.h>

#include <globals.h>
#include <mod/ModManager.h>

namespace {
constexpr Uint32 GAMEINIT_MOD_MARKER = 0x4D4F4421;   // "MOD!"
constexpr Uint32 GAMEINIT_MOD2_MARKER = 0x4D4F4432;  // "MOD2"
constexpr Uint32 GAMEINIT_MOD6_MARKER = 0x4D4F4436; // MOD6: original unit damage option
constexpr Uint32 GAMEINIT_MOD5_MARKER = 0x4D4F4435; // MOD5: construction yard limit
constexpr Uint32 GAMEINIT_MOD4_MARKER = 0x4D4F4434;  // "MOD4": immutable Workshop revisions
constexpr Uint32 GAMEINIT_MOD3_MARKER = 0x4D4F4433;  // "MOD3": graphics-only DuneCity skins
constexpr Uint32 GAMEINIT_MOD7_MARKER = 0x4D4F4437; // MOD7: per-house spice income multiplier
constexpr Uint32 GAMEINIT_MOD8_MARKER = 0x4D4F4438; // MOD8: plan-building-sites match rule
constexpr Uint32 GAMEINIT_MOD10_MARKER = 0x4D4F4441; // MODA: retry planned placement (MOD10)
constexpr Uint32 GAMEINIT_MOD11_MARKER = 0x4D4F4442; // MODB: slow city year (MOD11)
constexpr Uint32 GAMEINIT_MOD12_MARKER = 0x4D4F4443; // MODC: Tornie-family match rules
constexpr Uint32 GAMEINIT_MOD13_MARKER = 0x4D4F4444; // MODD: shared factory queue
constexpr Uint32 GAMEINIT_MOD14_MARKER = 0x4D4F4445; // MODE: Micropolis land value
constexpr Uint32 GAMEINIT_MOD15_MARKER = 0x4D4F4446; // MODF: per-house research and trooper anti-air
constexpr Uint32 GAMEINIT_MOD16_MARKER = 0x4D4F4447; // MODG: Starport city population requirement
constexpr Uint32 GAMEINIT_MOD17_MARKER = 0x4D4F4448; // MODH: research pace/map area and damage land value
constexpr Uint32 GAMEINIT_MOD18_MARKER = 0x4D4F4449; // MODI: fixed research pace and mountain scenery
constexpr Uint32 GAMEINIT_MOD19_MARKER = 0x4D4F444A; // MODJ: technology installments and all-house units
constexpr Uint32 GAMEINIT_MOD20_MARKER = 0x4D4F444B; // MODK: Custom Game starting tech level
constexpr Uint32 GAMEINIT_MOD9_MARKER = 0x4D4F4439; // MOD9: continuous-ground-steps match rule

/// Every marker this build can read. A newer marker is not in the list, so it is not parsed -
/// which is why a format that adds one has to raise SAVEGAMEVERSION and the protocol version.
constexpr bool isKnownModMarker(Uint32 marker) {
    return marker == GAMEINIT_MOD_MARKER || marker == GAMEINIT_MOD2_MARKER
        || marker == GAMEINIT_MOD3_MARKER || marker == GAMEINIT_MOD4_MARKER
        || marker == GAMEINIT_MOD5_MARKER || marker == GAMEINIT_MOD6_MARKER
        || marker == GAMEINIT_MOD7_MARKER || marker == GAMEINIT_MOD8_MARKER
        || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD2 and later carry the per-house colour array.
constexpr bool markerHasHouseColors(Uint32 marker) {
    return marker != GAMEINIT_MOD_MARKER;
}

/// MOD3 and later carry the per-house skin array and the campaign skin.
constexpr bool markerHasGraphicsSkins(Uint32 marker) {
    return marker == GAMEINIT_MOD3_MARKER || marker == GAMEINIT_MOD4_MARKER
        || marker == GAMEINIT_MOD5_MARKER || marker == GAMEINIT_MOD6_MARKER
        || marker == GAMEINIT_MOD7_MARKER || marker == GAMEINIT_MOD8_MARKER
        || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD4 and later carry the immutable Workshop revision descriptors. A stream that announced
/// one of these and then ran out is a truncated stream, not an old format: the read rethrows.
constexpr bool markerHasWorkshopRevisions(Uint32 marker) {
    return marker == GAMEINIT_MOD4_MARKER || marker == GAMEINIT_MOD5_MARKER
        || marker == GAMEINIT_MOD6_MARKER || marker == GAMEINIT_MOD7_MARKER
        || marker == GAMEINIT_MOD8_MARKER || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD5 and later carry the construction yard limit.
constexpr bool markerHasYardLimit(Uint32 marker) {
    return marker == GAMEINIT_MOD5_MARKER || marker == GAMEINIT_MOD6_MARKER
        || marker == GAMEINIT_MOD7_MARKER || marker == GAMEINIT_MOD8_MARKER
        || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD6 and later carry the original-unit-damage rule.
constexpr bool markerHasOriginalUnitDamage(Uint32 marker) {
    return marker == GAMEINIT_MOD6_MARKER || marker == GAMEINIT_MOD7_MARKER
        || marker == GAMEINIT_MOD8_MARKER || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD7 and later carry the per-house spice income multipliers.
constexpr bool markerHasSpiceIncome(Uint32 marker) {
    return marker == GAMEINIT_MOD7_MARKER || marker == GAMEINIT_MOD8_MARKER
        || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD8 and later carry the plan-building-sites rule, after the spice income block. Older
/// markers keep the default (on) and read nothing more.
constexpr bool markerHasPlanBuildingSites(Uint32 marker) {
    return marker == GAMEINIT_MOD8_MARKER || marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD9 and later carry the continuous-ground-steps rule, after the plan-building-sites byte.
/// Older markers keep the default (off: the 1.0.852 movement) and read nothing more.
constexpr bool markerHasContinuousGroundSteps(Uint32 marker) {
    return marker == GAMEINIT_MOD9_MARKER || marker == GAMEINIT_MOD10_MARKER
        || marker == GAMEINIT_MOD11_MARKER || marker == GAMEINIT_MOD12_MARKER
        || marker == GAMEINIT_MOD13_MARKER || marker == GAMEINIT_MOD14_MARKER;
}

/// MOD10 and later carry the planned-construction rules (retry, shared yard queue).
constexpr bool markerHasPlannedConstruction(Uint32 marker) {
    return marker == GAMEINIT_MOD10_MARKER || marker == GAMEINIT_MOD11_MARKER
        || marker == GAMEINIT_MOD12_MARKER || marker == GAMEINIT_MOD13_MARKER
        || marker == GAMEINIT_MOD14_MARKER;
}

template<typename T>
bool parseInitialSpiceInteger(std::string_view text, T& value) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if(first == std::string_view::npos) return false;
    text = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    if(text.front() == '+') text.remove_prefix(1);
    if(text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

int seededInitialSpiceTilePermille(const INIFile& map) {
    Uint32 seed;
    int scale;
    if(!parseInitialSpiceInteger(map.getStringValue("MAP", "Seed"), seed)
       || !parseInitialSpiceInteger(map.getStringValue("BASIC", "MapScale"), scale)
       || scale < 0 || scale > 2) return -1;

    const int size = scale == 0 ? 62 : (scale == 1 ? 32 : 21);
    const int offset = scale == 0 ? 1 : (scale == 1 ? 16 : 11);
    Uint16 terrain[64 * 64];
    createMapWithSeed(seed, terrain);
    for(int y = offset; y < offset + size; ++y) {
        for(int x = offset; x < offset + size; ++x) {
            auto& tile = terrain[y * 64 + x];
            tile >>= 4;
            switch(tile) {
                case 0x2: case 0x7: case 0x8: case 0x9: case 0xa: case 0xb: case 0xc:
                    break;
                default: tile = 0x7; break; // Native unknown terrain fallback is sand.
            }
        }
    }

    // Native overlays replace blooms first, then add fields only on Terrain_Sand.
    // Keep the original 64-wide coordinates, including fields centred outside the crop.
    for(const char* key : {"Bloom", "Special", "Field"}) {
        const auto positions = map.getStringValue("MAP", key);
        if(positions.empty()) continue;
        std::string_view remaining(positions);
        while(true) {
            const auto separator = remaining.find(',');
            int position;
            if(!parseInitialSpiceInteger(remaining.substr(0, separator), position)) return -1;
            const int x = position % 64 - offset;
            const int y = position / 64 - offset;
            if(key[0] == 'F') {
                for(int dx = -5; dx <= 5; ++dx) {
                    for(int dy = -5; dy <= 5; ++dy) {
                        const int tileX = x + dx;
                        const int tileY = y + dy;
                        if(tileX < 0 || tileX >= size || tileY < 0 || tileY >= size
                           || dx * dx + dy * dy > 25) continue;
                        auto& tile = terrain[(tileY + offset) * 64 + tileX + offset];
                        if(tile == 0x7) tile = 0xb;
                    }
                }
            } else if(x >= 0 && x < size && y >= 0 && y < size) {
                terrain[(y + offset) * 64 + x + offset] = 0; // Bloom, not sand or spice.
            }
            if(separator == std::string_view::npos) break;
            remaining.remove_prefix(separator + 1);
        }
    }

    int fields = 0;
    for(int y = offset; y < offset + size; ++y) {
        for(int x = offset; x < offset + size; ++x) {
            const auto tile = terrain[y * 64 + x];
            if(tile == 0xb || tile == 0xc) ++fields;
        }
    }
    // SpiceVariant transforms change colour/thickness, never the spice tile footprint.
    return fields * 1000 / (size * size);
}
}

// Helper to capture current mod info
static void setModInfo(std::string& modName, std::string& modChecksum) {
    if (ModManager::instance().isInitialized()) {
        modName = ModManager::instance().getActiveModName();
        modChecksum = ModManager::instance().getEffectiveChecksums().combined;
    } else {
        modName = "vanilla";
        modChecksum = "";
    }
}

GameInitSettings::GameInitSettings() {
    randomSeed = getRandomInt();
    setModInfo(modName, modChecksum);
    campaignGraphicsSkin = sanitizeGraphicsSkin(settings.general.duneCityCampaignSkin);
}

GameInitSettings::GameInitSettings(HOUSETYPE newHouseID, const SettingsClass::GameOptionsClass& gameOptions, int startLevel)
 : gameType(GameType::Campaign), houseID(newHouseID), mission(CampaignControls::firstMission(startLevel)), alreadyShownTutorialHints(0), gameOptions(gameOptions) {
    if(gameOptions.easyMode && ModManager::instance().isTornieFamilyContentActive() && mission == 1) mission = 2;
    chaosCampaignEligible = gameOptions.chaosMode && ModManager::instance().isTornieFamilyContentActive() && startLevel == 1;
    filename = getScenarioFilename(houseID, mission);
    randomSeed = getRandomInt();
    setModInfo(modName, modChecksum);
    campaignGraphicsSkin = sanitizeGraphicsSkin(settings.general.duneCityCampaignSkin);
}

GameInitSettings::GameInitSettings(const GameInitSettings& prevGameInitInfoClass, int nextMission, Uint32 alreadyPlayedRegions, Uint32 alreadyShownTutorialHints) {
    *this = prevGameInitInfoClass;
    mission = nextMission;
    this->alreadyPlayedRegions = alreadyPlayedRegions;
    this->alreadyShownTutorialHints = alreadyShownTutorialHints;
    if(const auto* campaign = prevGameInitInfoClass.cityCampaign()) {
        filename = campaign->filename(mission);
    } else if(prevGameInitInfoClass.isRazorMissionsCampaign()) {
        filename = RazorMissionsCampaign::filename(houseID, mission, RazorMissionsCampaign::setOf(prevGameInitInfoClass.getFilename()));
    } else {
        filename = getScenarioFilename(houseID, mission);
        // A reworked campaign continues (or retries) with the reworked map of the next mission.
        if(prevGameInitInfoClass.isReworkedCampaign()) filename = ReworkedCampaign::toReworked(filename);
    }
    setScenarioData({});
    randomSeed = getRandomInt();
}

GameInitSettings::GameInitSettings(HOUSETYPE newHouseID, int newMission, const SettingsClass::GameOptionsClass& gameOptions)
 : gameType(GameType::Skirmish), houseID(newHouseID), mission(newMission), gameOptions(gameOptions) {
    filename = getScenarioFilename(houseID, mission);
    randomSeed = getRandomInt();
    setModInfo(modName, modChecksum);
}

GameInitSettings::GameInitSettings(const std::string& mapfile, const std::string& filedata, bool multiplePlayersPerHouse, const SettingsClass::GameOptionsClass& gameOptions)
 : gameType(GameType::CustomGame), filename(mapfile), filedata(filedata), multiplePlayersPerHouse(multiplePlayersPerHouse), gameOptions(gameOptions) {
    randomSeed = getRandomInt();
    setModInfo(modName, modChecksum);
}

GameInitSettings::GameInitSettings(const std::string& mapfile, const std::string& filedata, const std::string& serverName, bool multiplePlayersPerHouse, const SettingsClass::GameOptionsClass& gameOptions)
 : gameType(GameType::CustomMultiplayer), filename(mapfile), filedata(filedata), servername(serverName), multiplePlayersPerHouse(multiplePlayersPerHouse), gameOptions(gameOptions) {
    randomSeed = getRandomInt();
    setModInfo(modName, modChecksum);
}

GameInitSettings::GameInitSettings(const std::string& savegame)
 : gameType(GameType::LoadSavegame) {
    checkSaveGame(savegame);
    filename = savegame;
}

GameInitSettings::GameInitSettings(const std::string& savegame, const std::string& filedata, const std::string& serverName)
 : gameType(GameType::LoadMultiplayer), filename(savegame), filedata(filedata), servername(serverName) {
    IMemoryStream memStream(filedata.c_str(), filedata.size());
    checkSaveGame(memStream);
}

GameInitSettings::GameInitSettings(InputStream& stream) {
    gameType = static_cast<GameType>(stream.readSint8());
    houseID = static_cast<HOUSETYPE>(stream.readSint8());

    filename = stream.readString();
    filedata = stream.readString();

    mission = stream.readUint8();
    alreadyPlayedRegions = stream.readUint32();
    alreadyShownTutorialHints = stream.readUint32();
    randomSeed = stream.readUint32();

    multiplePlayersPerHouse = stream.readBool();
    gameOptions.gameSpeed = stream.readUint32();
    gameOptions.concreteRequired = stream.readBool();
    // Reserved: the removed "Structures Degrade On Concrete" option. Read and
    // discarded so existing saves and lobby payloads keep their layout.
    stream.readBool();
    gameOptions.fogOfWar = stream.readBool();
    gameOptions.startWithExploredMap = stream.readBool();
    gameOptions.instantBuild = stream.readBool();
    gameOptions.onlyOnePalace = stream.readBool();
    gameOptions.rocketTurretsNeedPower = stream.readBool();
    gameOptions.sandwormsRespawn = stream.readBool();
    gameOptions.killedSandwormsDropSpice = stream.readBool();
    gameOptions.manualCarryallDrops = stream.readBool();
    gameOptions.maximumNumberOfUnitsOverride = stream.readSint32();
    gameOptions.maximumNumberOfHarvestersOverride = stream.readSint32();
    gameOptions.immortalHumanPlayer = stream.readBool();

    Uint32 numHouseInfo = stream.readUint32();
    // A house info is at least houseID + team + player count = 12 bytes.
    stream.requireReadableElements(numHouseInfo, 12);
    for(Uint32 i=0;i<numHouseInfo;i++) {
        houseInfoList.push_back(HouseInfo(stream));
    }
    
    // Older streams used the 1.0.852 scheduler and the 1.0.859 placement fallback,
    // independently of future new-game defaults, so their saves and replays stay exact.
    gameOptions.continuousGroundSteps = false;
    gameOptions.retryPlannedPlacement = false;
    gameOptions.sharedYardQueue = false;
    gameOptions.sharedFactoryQueue = false;
    gameOptions.slowCityYear = false;
    gameOptions.micropolisLandValue = false;
    gameOptions.researchLab = false;
    gameOptions.researchPace = TechResearch::Pace::Normal;
    gameOptions.technologyInstallments = false;
    gameOptions.allUnitsForAllHouses = false;
    gameOptions.startTechLevel = 0;
    // Not a setup choice but the unit's rule: a stream without the bit plays the current one.
    gameOptions.saboteurHunt = true;
    gameOptions.saboteurSkipsCityZones = true;
    gameOptions.hospitalCare = true;
    // Wounded Infantry Seek Hospital (protocol 198) is a new rule: only a stream carrying its on bit
    // plays it, so every older save, replay and peer keeps the old behaviour.
    gameOptions.woundedInfantrySeekHospital = false;
    gameOptions.turretsFireOnBuildings = false;
    // Likewise the Trooper Ornithopter reach: only an explicit off bit turns it off.
    gameOptions.trooperOrnithopterReach = true;
    // The city plane rules are the units' current rules too: a stream without their bits plays them.
    gameOptions.cityPlaneDefence = true;
    gameOptions.cityPlaneBombing = true;
    gameOptions.airportOrnithopterPatrol = false;
    gameOptions.cityPlaneCarpetBombing = true;
    gameOptions.cityPlaneBombingRuns = true;
    gameOptions.cityPlanePurchase = true;
    gameOptions.cityPlaneFreePerAirport = true;
    gameOptions.cityPlaneCrashBombs = true;
    // A Park counts as a road unless the stream carries the off bit (bit 6 of the city rules).
    gameOptions.parksCountAsRoads = true;
    // Garrisoning and Capturing is on unless the city-rules byte carries its off bit.
    gameOptions.garrisoningAndCapturing = true;
    // The Fremen Palace calls its worm unless the stream carries the off bit (bit 7 of the city rules).
    gameOptions.fremenPalaceWorm = true;
    gameOptions.damageLowersLandValue = false;
    gameOptions.mountainScenery = false;
    gameOptions.unpoweredZonesVacate = false;
    gameOptions.trooperAntiAir = false;
    gameOptions.starportPopulation = false;

    // Read mod info (added in version with mod system)
    // Use marker to detect presence for backward compatibility
    Uint32 modMarker = 0;
    try {
        modMarker = stream.readUint32();
        const bool hasStartTechLevel = modMarker == GAMEINIT_MOD20_MARKER;
        const bool hasTechnologyInstallments = modMarker == GAMEINIT_MOD19_MARKER || hasStartTechLevel;
        const bool hasMountainScenery = modMarker == GAMEINIT_MOD18_MARKER || hasTechnologyInstallments;
        const bool hasLegacyResearchArea = modMarker == GAMEINIT_MOD17_MARKER;
        const bool hasResearchPace = hasLegacyResearchArea || hasMountainScenery;
        const bool hasStarportPopulation = modMarker == GAMEINIT_MOD16_MARKER || hasResearchPace;
        const bool hasResearchOptions = modMarker == GAMEINIT_MOD15_MARKER || hasStarportPopulation;
        // MOD15..20 share the complete MOD14 prefix.
        if(hasResearchOptions) modMarker = GAMEINIT_MOD14_MARKER;
        if (isKnownModMarker(modMarker)) {
            modName = stream.readString();
            modChecksum = stream.readString();

            if(markerHasHouseColors(modMarker)) {
                Uint32 numHouseColors = stream.readUint32();
                stream.requireReadableElements(numHouseColors, 4);
                for(Uint32 i = 0; i < numHouseColors; i++) {
                    const int colorOfHouse = stream.readSint32();
                    if(i < houseInfoList.size()) {
                        houseInfoList[i].colorOfHouse = colorOfHouse;
                    }
                }
            }
            if(markerHasGraphicsSkins(modMarker)) {
                const Uint32 numHouseSkins = stream.readUint32();
                stream.requireReadableElements(numHouseSkins, 4);
                for(Uint32 i = 0; i < numHouseSkins; ++i) {
                    const GraphicsSkin skin = sanitizeGraphicsSkin(stream.readUint32());
                    if(i < houseInfoList.size()) {
                        houseInfoList[i].graphicsSkin = skin;
                    }
                }
                campaignGraphicsSkin = sanitizeGraphicsSkin(stream.readUint32());
            }
            if(markerHasWorkshopRevisions(modMarker)) {
                modRevisionHash = stream.readString();
                modRevisionVersion = stream.readUint32();
                mapRevisionHash = stream.readString();
                mapRevisionVersion = stream.readUint32();
                mapRevisionManifest = stream.readString();
                if(markerHasYardLimit(modMarker))
                    gameOptions.maximumNumberOfConstructionYardsOverride = stream.readSint32();
                if(markerHasOriginalUnitDamage(modMarker))
                    gameOptions.originalUnitDamage = stream.readBool();
                const auto validHash = [](const std::string& hash) {
                    return hash.empty() || (hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos);
                };
                if(!validHash(modRevisionHash) || !validHash(mapRevisionHash) || mapRevisionManifest.size() > 65536)
                    throw std::runtime_error("Invalid Workshop revision descriptor.");
            }
            if(markerHasSpiceIncome(modMarker)) {
                // The factors the lobby chose, in row order. A row may still be Random here,
                // so these are matched by position, never by house identity.
                const Uint32 numSpiceFactors = stream.readUint32();
                if(numSpiceFactors > static_cast<Uint32>(MAX_CUSTOM_GAME_PLAYERS)
                   || numSpiceFactors != houseInfoList.size()) {
                    throw std::runtime_error("Invalid spice income factor count.");
                }
                stream.requireReadableElements(numSpiceFactors, 4);
                for(Uint32 i = 0; i < numSpiceFactors; ++i) {
                    const Uint32 factor = stream.readUint32();
                    // Refused, not clamped: a factor this build does not recognise would make
                    // this peer pay a different rate than the one that wrote the stream.
                    if(!SpiceIncome::isValid(factor)) {
                        throw std::runtime_error("Invalid spice income factor.");
                    }
                    if(i < houseInfoList.size()) {
                        houseInfoList[i].spiceIncomeMultiplier = factor;
                    }
                }
            }
            if(markerHasPlanBuildingSites(modMarker)) {
                gameOptions.planBuildingSites = stream.readBool();
            }
            if(markerHasContinuousGroundSteps(modMarker)) {
                gameOptions.continuousGroundSteps = stream.readBool();
            }
            if(markerHasPlannedConstruction(modMarker)) {
                gameOptions.retryPlannedPlacement = stream.readBool();
                gameOptions.sharedYardQueue = stream.readBool();
            }
            if(modMarker == GAMEINIT_MOD11_MARKER || modMarker == GAMEINIT_MOD12_MARKER
               || modMarker == GAMEINIT_MOD13_MARKER || modMarker == GAMEINIT_MOD14_MARKER) {
                gameOptions.slowCityYear = stream.readBool();
            }
            if(modMarker == GAMEINIT_MOD12_MARKER || modMarker == GAMEINIT_MOD13_MARKER
               || modMarker == GAMEINIT_MOD14_MARKER) {
                gameOptions.alliedControl = stream.readBool();
                gameOptions.alliedBuilding = stream.readBool();
                gameOptions.easyMode = stream.readBool();
                gameOptions.chaosMode = stream.readBool();
                gameOptions.sellingBuildings = stream.readBool();
                chaosCampaignEligible = stream.readBool();
            }
            if(modMarker == GAMEINIT_MOD13_MARKER || modMarker == GAMEINIT_MOD14_MARKER) {
                gameOptions.sharedFactoryQueue = stream.readBool();
            }
            if(modMarker == GAMEINIT_MOD14_MARKER) {
                gameOptions.micropolisLandValue = stream.readBool();
            }
            if(hasResearchOptions) {
                gameOptions.researchLab = stream.readBool();
                // MOD15 wrote a bool (0/1) here. Bit 1 is set when the Trooper Ornithopter
                // reach is off, so a stream that plays the default rule is the byte it always was.
                const Uint8 trooperRules = stream.readUint8();
                // Bits 2-7 are the city plane rules, each set only in its non-default state.
                // Every bit of the byte now has a meaning, so no value is invalid.
                gameOptions.trooperAntiAir = (trooperRules & 1) != 0;
                gameOptions.trooperOrnithopterReach = (trooperRules & 2) == 0;
                gameOptions.cityPlaneDefence = (trooperRules & 4) == 0;
                gameOptions.cityPlaneBombing = (trooperRules & 8) == 0;
                gameOptions.airportOrnithopterPatrol = (trooperRules & 16) != 0;
                gameOptions.cityPlaneCarpetBombing = (trooperRules & 32) == 0;
                gameOptions.cityPlaneBombingRuns = (trooperRules & 64) == 0;
                gameOptions.cityPlanePurchase = (trooperRules & 128) == 0;
            }
            if(hasStarportPopulation) {
                gameOptions.starportPopulation = stream.readBool();
            }
            if(hasResearchPace) {
                const Uint32 pace = stream.readUint32();
                if(hasLegacyResearchArea) stream.readUint32(); // frozen MOD17 area; no longer affects research
                if(!TechResearch::isValid(pace))
                    throw std::runtime_error("Invalid research pace.");
                gameOptions.researchPace = static_cast<TechResearch::Pace>(pace);
                gameOptions.damageLowersLandValue = stream.readBool();
                if(hasMountainScenery) {
                    // MOD18 originally wrote a bool (0/1). Reserve bit 1 for
                    // vacancy without extending that unframed settings block:
                    // earlier MOD18 saves and protocol-112 packets read it off.
                    const Uint8 cityRules = stream.readUint8();
                    // Every bit of the byte is now a rule (bit 7, protocol 145: Fremen Palace Worm),
                    // so no value is invalid.
                    gameOptions.mountainScenery = (cityRules & 1) != 0;
                    gameOptions.unpoweredZonesVacate = (cityRules & 2) != 0;
                    // Bit 2 (protocols 137-201) was set when City Plane Build Time was off. That rule is
                    // retired (protocol 202: a bought plane launches at once); the bit is consumed and
                    // kept only for a 9899-9912 save's Airports still building a plane.
                    legacyPlaneBuildTime = (cityRules & 4) == 0;
                    // Protocol 137: bit 3 is set when City Plane Free Per Airport is off, so a stream
                    // that plays the default rule is the byte it was.
                    gameOptions.cityPlaneFreePerAirport = (cityRules & 8) == 0;
                    // Protocol 139: bit 4 is set when City Plane Crash Bombs is off.
                    gameOptions.cityPlaneCrashBombs = (cityRules & 16) == 0;
                    // Bit 6 is set when Parks Count As Roads is off.
                    gameOptions.parksCountAsRoads = (cityRules & 64) == 0;
                    // Bit 5 (originally protocol 144) is set when Garrisoning and Capturing is off.
                    gameOptions.garrisoningAndCapturing = (cityRules & 32) == 0;
                    // Protocol 145: bit 7 is set when Fremen Palace Worm is off.
                    gameOptions.fremenPalaceWorm = (cityRules & 128) == 0;
                }
            }
            if(hasTechnologyInstallments) {
                // Bit 0 is installments, bit 2 is All Units for All Houses, bit 3 (protocol 198) is
                // Wounded Infantry Seek Hospital. Released protocol 152 used bit 1 for a retired
                // rule; it must not enable any current rule.
                const Uint8 rules = stream.readUint8();
                gameOptions.technologyInstallments = (rules & 1) != 0;
                gameOptions.allUnitsForAllHouses = (rules & 4) != 0;
                gameOptions.woundedInfantrySeekHospital = (rules & 8) != 0;
            }
            if(hasStartTechLevel) {
                // Refused, not clamped: both peers must play the level the host chose.
                // Bit 7 of the same byte is set when the Saboteur hunt is off, so a
                // stream that plays the default rule is the byte MOD20 always was.
                const Uint8 packed = stream.readUint8();
                // Bit 6 (protocol 146) is set when Hospital Care is off, bit 5 (protocol 147)
                // when Turrets Can Fire On Buildings is on, bit 4 (protocol 151) when Saboteurs
                // Skip City Zones is off. The level is the low four bits (at most 9).
                const Uint8 level = packed & 0x0F;
                if(level > 9)
                    throw std::runtime_error("Invalid starting tech level.");
                gameOptions.startTechLevel = level;
                gameOptions.saboteurHunt = (packed & 0x80) == 0;
                gameOptions.saboteurSkipsCityZones = (packed & 0x10) == 0;
                gameOptions.hospitalCare = (packed & 0x40) == 0;
                gameOptions.turretsFireOnBuildings = (packed & 0x20) != 0;
            }
        }
    } catch (InputStream::eof&) {
        if(markerHasWorkshopRevisions(modMarker)) throw;
        // Old format without mod info - use defaults
        modName = "vanilla";
        modChecksum = "";
    }
}

void GameInitSettings::configureCoopSave(const GameInitSettings& saved, const HouseInfoList& houses) {
    houseID = saved.houseID;
    mission = saved.mission;
    alreadyPlayedRegions = saved.alreadyPlayedRegions;
    gameOptions = saved.gameOptions;
    chaosCampaignEligible = saved.chaosCampaignEligible;
    setModIdentity(saved.modName, saved.modChecksum);
    modRevisionHash = saved.modRevisionHash;
    modRevisionVersion = saved.modRevisionVersion;
    savedGameVersion = saved.savedGameVersion;
    mapRevisionHash = saved.mapRevisionHash;
    mapRevisionVersion = saved.mapRevisionVersion;
    mapRevisionManifest = saved.mapRevisionManifest;
    campaignGraphicsSkin = saved.campaignGraphicsSkin;
    houseInfoList = houses;
    // Future campaign missions can introduce enemies not present in this save.
    for(const auto& planned : saved.houseInfoList) {
        if(std::none_of(houseInfoList.begin(), houseInfoList.end(), [&](const HouseInfo& h) { return h.houseID == planned.houseID; }))
            houseInfoList.push_back(planned);
    }
}

void GameInitSettings::enableCoop(bool campaign, const std::string& serverName) {
    gameType = (gameType == GameType::LoadMultiplayer || gameType == GameType::LoadCoop)
        ? GameType::LoadCoop : (campaign ? GameType::CampaignCoop : GameType::SkirmishCoop);
    multiplePlayersPerHouse = true;
    servername = serverName;
    gameOptions.immortalHumanPlayer = false;
}

GameInitSettings GameInitSettings::readSaveSetup(InputStream& stream, HouseInfoList& houses) {
    if(stream.readUint32() != SAVEMAGIC) THROW(std::runtime_error, "Not a valid savegame.");
    const auto version = stream.readUint32();
    const auto writtenBy = stream.readString();
    if(version < 9705 || version > SAVEGAMEVERSION) THROW(std::runtime_error, "Unsupported savegame version.");
    if(version >= 9806) { stream.readString(); stream.readString(); }
    GameInitSettings saved(stream);
    saved.savedGameVersion = savedGameVersionOf(writtenBy);
    if(version <= 9820) saved.migrateLegacyHouseColorSlots();
    const auto count = stream.readUint32();
    if(count > NUM_HOUSES) THROW(std::runtime_error, "Invalid saved house count.");
    houses.clear();
    for(Uint32 i = 0; i < count; ++i) houses.emplace_back(stream);
    if(version >= 9814) {
        if(stream.readUint32() != 0x53434F4C) THROW(std::runtime_error, "Invalid saved house colors.");
        const auto colors = stream.readUint32();
        if(colors != count) THROW(std::runtime_error, "Invalid saved color count.");
        for(auto& house : houses) {
            house.colorOfHouse = stream.readSint32();
            if(version <= 9820) house.colorOfHouse = migrateLegacyHouseColorSlot(house.colorOfHouse);
        }
    }
    // HouseInfo's standalone save block predates skins; MOD3 owns that data.
    // Match by house identity because setup rows can differ from init ordering.
    for(auto& house : houses) {
        const auto init = std::find_if(saved.houseInfoList.begin(), saved.houseInfoList.end(),
            [&](const HouseInfo& candidate) { return candidate.houseID == house.houseID; });
        if(init != saved.houseInfoList.end()) house.graphicsSkin = init->graphicsSkin;
    }
    if(version >= SpiceIncome::kFirstSavegameVersion) {
        // Deliberately *not* matched by identity against saved.houseInfoList: a row that was
        // played as Random still says HOUSE_INVALID there, so identity matching would silently
        // hand that row the default factor. SMUL carries the resolved rows instead, and it is
        // the only authority for them.
        if(stream.readUint32() != SpiceIncome::kSetupMarker)
            THROW(std::runtime_error, "Invalid saved spice income factors.");
        const auto factors = stream.readUint32();
        if(factors != count) THROW(std::runtime_error, "Invalid saved spice income count.");
        for(auto& house : houses) {
            const Uint32 factor = stream.readUint32();
            if(!SpiceIncome::isValid(factor))
                THROW(std::runtime_error, "Invalid saved spice income factor.");
            house.spiceIncomeMultiplier = factor;
        }
    }
    return saved;
}

GameInitSettings::~GameInitSettings() {
}

void GameInitSettings::save(OutputStream& stream) const {
    if(!TechResearch::isValid(static_cast<Uint32>(gameOptions.researchPace)))
        THROW(std::runtime_error, "GameInitSettings::save(): invalid research pace.");
    if(houseInfoList.size() > static_cast<std::size_t>(CustomGamePlayerPolicy::maxPlayers(isTornieFamilyMatch())))
        THROW(std::runtime_error, "GameInitSettings::save(): too many house rows.");
    stream.writeSint8(static_cast<Sint8>(gameType));
    stream.writeSint8(houseID);

    stream.writeString(filename);
    stream.writeString(filedata);

    stream.writeUint8(mission);
    stream.writeUint32(alreadyPlayedRegions);
    stream.writeUint32(alreadyShownTutorialHints);
    stream.writeUint32(randomSeed);

    stream.writeBool(multiplePlayersPerHouse);
    stream.writeUint32(gameOptions.gameSpeed);
    stream.writeBool(gameOptions.concreteRequired);
    stream.writeBool(false);    // reserved: removed "Structures Degrade On Concrete" option
    stream.writeBool(gameOptions.fogOfWar);
    stream.writeBool(gameOptions.startWithExploredMap);
    stream.writeBool(gameOptions.instantBuild);
    stream.writeBool(gameOptions.onlyOnePalace);
    stream.writeBool(gameOptions.rocketTurretsNeedPower);
    stream.writeBool(gameOptions.sandwormsRespawn);
    stream.writeBool(gameOptions.killedSandwormsDropSpice);
    stream.writeBool(gameOptions.manualCarryallDrops);
    stream.writeSint32(gameOptions.maximumNumberOfUnitsOverride);
    stream.writeSint32(gameOptions.maximumNumberOfHarvestersOverride);
    stream.writeBool(gameOptions.immortalHumanPlayer);

    stream.writeUint32(houseInfoList.size());
    for(const HouseInfo& houseInfo : houseInfoList) {
        houseInfo.save(stream);
    }
    
    // Write mod info with marker for forward compatibility
    stream.writeUint32(GAMEINIT_MOD20_MARKER);
    stream.writeString(modName);
    stream.writeString(modChecksum);

    stream.writeUint32(houseInfoList.size());
    for(const HouseInfo& houseInfo : houseInfoList) {
        stream.writeSint32(houseInfo.colorOfHouse);
    }

    stream.writeUint32(houseInfoList.size());
    for(const HouseInfo& houseInfo : houseInfoList) {
        stream.writeUint32(static_cast<Uint32>(houseInfo.graphicsSkin));
    }
    stream.writeUint32(static_cast<Uint32>(campaignGraphicsSkin));
    stream.writeString(modRevisionHash);
    stream.writeUint32(modRevisionVersion);
    stream.writeString(mapRevisionHash);
    stream.writeUint32(mapRevisionVersion);
    stream.writeString(mapRevisionManifest);
    stream.writeSint32(gameOptions.maximumNumberOfConstructionYardsOverride);
    stream.writeBool(gameOptions.originalUnitDamage);

    // MOD7: the chosen per-row spice income factors. Written last so the block stays append
    // only. The writer refuses an out-of-range factor rather than normalising it, so a bug
    // upstream surfaces here instead of becoming a save that two builds read differently.
    stream.writeUint32(houseInfoList.size());
    for(const HouseInfo& houseInfo : houseInfoList) {
        if(!SpiceIncome::isValid(houseInfo.spiceIncomeMultiplier)) {
            THROW(std::runtime_error, "GameInitSettings::save(): invalid spice income factor "
                + std::to_string(houseInfo.spiceIncomeMultiplier) + ".");
        }
        stream.writeUint32(houseInfo.spiceIncomeMultiplier);
    }

    // MOD8: the plan-building-sites rule, appended after the MOD7 block.
    stream.writeBool(gameOptions.planBuildingSites);
    // MOD9: the continuous-ground-steps rule, appended after the MOD8 byte.
    stream.writeBool(gameOptions.continuousGroundSteps);
    // MOD10: the planned-construction rules; streams without them read as off (legacy).
    stream.writeBool(gameOptions.retryPlannedPlacement);
    stream.writeBool(gameOptions.sharedYardQueue);
    // MOD11: the slow city year; streams without it keep the 60 s year.
    stream.writeBool(gameOptions.slowCityYear);
    // MOD12 is append-only; map-embedded co-op metadata uses the existing filedata string.
    stream.writeBool(gameOptions.alliedControl);
    stream.writeBool(gameOptions.alliedBuilding);
    stream.writeBool(gameOptions.easyMode);
    stream.writeBool(gameOptions.chaosMode);
    stream.writeBool(gameOptions.sellingBuildings);
    stream.writeBool(chaosCampaignEligible);
    // MOD13: ordinary factories share waiting orders; all older streams keep it off.
    stream.writeBool(gameOptions.sharedFactoryQueue);
    // MOD14: Micropolis land value; all older streams keep the legacy calculation.
    stream.writeBool(gameOptions.micropolisLandValue);
    // MOD15: old saves keep both mechanics off.
    stream.writeBool(gameOptions.researchLab);
    // Bit 1: the Trooper Ornithopter reach is off (the default, on, leaves the byte as it was).
    stream.writeUint8(static_cast<Uint8>((gameOptions.trooperAntiAir ? 1 : 0)
        | (gameOptions.trooperOrnithopterReach ? 0 : 2)
        // Bits 2-4: City Plane Defence off, City Plane Bombing off, Airport Ornithopter Patrol on.
        | (gameOptions.cityPlaneDefence ? 0 : 4) | (gameOptions.cityPlaneBombing ? 0 : 8)
        | (gameOptions.airportOrnithopterPatrol ? 16 : 0)
        // Bits 5-7: City Plane Carpet Bombing off, City Plane Bombing Runs off, City Plane Purchase off.
        | (gameOptions.cityPlaneCarpetBombing ? 0 : 32) | (gameOptions.cityPlaneBombingRuns ? 0 : 64)
        | (gameOptions.cityPlanePurchase ? 0 : 128)));
    // MOD16: older streams keep the Starport without a population requirement.
    stream.writeBool(gameOptions.starportPopulation);
    // MOD18: pace4 + damage1 + city rules1 (bit0 scenery, bit1 vacancy).
    stream.writeUint32(static_cast<Uint32>(gameOptions.researchPace));
    stream.writeBool(gameOptions.damageLowersLandValue);
    stream.writeUint8((gameOptions.mountainScenery ? 1 : 0)
        | (gameOptions.unpoweredZonesVacate ? 2 : 0)
        // Bit 2 retired (City Plane Build Time, protocols 137-201), written clear. Bit 3 (protocol
        // 137): City Plane Free Per Airport off.
        | (gameOptions.cityPlaneFreePerAirport ? 0 : 8)
        // Bit 4 (protocol 139): City Plane Crash Bombs off.
        | (gameOptions.cityPlaneCrashBombs ? 0 : 16)
        // Bit 5 (originally protocol 144): Garrisoning and Capturing off.
        | (gameOptions.garrisoningAndCapturing ? 0 : 32)
        // Bit 6: Parks Count As Roads off.
        | (gameOptions.parksCountAsRoads ? 0 : 64)
        // Bit 7 (protocol 145): Fremen Palace Worm off.
        | (gameOptions.fremenPalaceWorm ? 0 : 128));
    // MOD19: bit 0 is installments, bit 2 is All Units for All Houses, bit 3 (protocol 198) is
    // Wounded Infantry Seek Hospital; retired bit 1 stays clear. Older setups keep upfront payments,
    // their house-specific unit rosters and no automatic Hospital trips.
    stream.writeUint8(static_cast<Uint8>((gameOptions.technologyInstallments ? 1 : 0)
        | (gameOptions.allUnitsForAllHouses ? 4 : 0)
        | (gameOptions.woundedInfantrySeekHospital ? 8 : 0)));
    // MOD20: 0 keeps the map's tech level, which is what every older stream means.
    // Bit 7: the Saboteur hunt is off (the default, on, leaves the byte as it was).
    stream.writeUint8(static_cast<Uint8>(std::clamp(gameOptions.startTechLevel, 0, 9)
        | (gameOptions.saboteurHunt ? 0 : 0x80)
        // Bit 6: Hospital Care is off (the default, on, leaves the byte as it was).
        | (gameOptions.hospitalCare ? 0 : 0x40)
        // Bit 5 (protocol 147): Turrets Can Fire On Buildings is on.
        | (gameOptions.turretsFireOnBuildings ? 0x20 : 0)
        // Bit 4 (protocol 151): Saboteurs Skip City Zones is off.
        | (gameOptions.saboteurSkipsCityZones ? 0 : 0x10)));
}

bool GameInitSettings::isTornieFamilyMatch() const {
    if(!tornieFamilyCached) {
        tornieFamilyMatch = ModManager::instance().isTornieFamilyContent(modName);
        tornieFamilyCached = true;
    }
    return tornieFamilyMatch;
}

int GameInitSettings::getInitialSpiceTilePermille() const {
    const bool originalMap = gameType == GameType::Campaign || gameType == GameType::Skirmish;
    if(!originalMap && gameType != GameType::CustomGame && gameType != GameType::CustomMultiplayer) return -1;
    if(initialSpiceTilePermille != -2) return initialSpiceTilePermille;
    initialSpiceTilePermille = -1;
    try {
        sdl2::RWops_ptr source;
        if(!filedata.empty()) {
            if(filedata.size() > static_cast<size_t>(std::numeric_limits<int>::max())
               || (originalMap && filedata.find('\0') != std::string::npos)) return initialSpiceTilePermille;
            source.reset(SDL_RWFromConstMem(filedata.data(), static_cast<int>(filedata.size())));
        } else if(originalMap && pFileManager && !filename.empty()) {
            // Use the saved canonical filename and exactly the native campaign/mod resolver.
            source = pFileManager->openCampaignFile(filename);
        }
        if(!source) return initialSpiceTilePermille;
        INIFile map(source.get());
        if(originalMap) {
            int version = 1;
            if(map.hasKey("BASIC", "Version")
               && !parseInitialSpiceInteger(map.getStringValue("BASIC", "Version"), version))
                return initialSpiceTilePermille;
            if(version < 2) {
                initialSpiceTilePermille = seededInitialSpiceTilePermille(map);
                return initialSpiceTilePermille;
            }
        }
        const int width = map.getIntValue("MAP", "SizeX", 0);
        const int height = map.getIntValue("MAP", "SizeY", 0);
        if(width <= 0 || height <= 0 || (!originalMap && map.hasKey("MAP", "Seed"))) return initialSpiceTilePermille;
        int64_t fields = 0;
        for(int y = 0; y < height; ++y) {
            auto key = std::to_string(y);
            if(key.size() < 3) key.insert(0, 3-key.size(), '0');
            const auto row = map.getStringValue("MAP", key);
            if(row.size() != static_cast<size_t>(width)) return initialSpiceTilePermille;
            for(char tile : row) {
                switch(tile) {
                    case '~': case '+': case 'g': case 'G': case 'r': case 'R':
                    case 'l': case 'L': case 'w': case 'W': ++fields; break;
                    default: break;
                }
            }
        }
        initialSpiceTilePermille = int(fields*1000/(int64_t(width)*height));
    } catch(const std::exception&) {
        // Missing assets, failed streams and malformed scenarios are unknown, not zero spice.
    }
    return initialSpiceTilePermille;
}

const InitialTerrain& GameInitSettings::getInitialTerrain() const {
    // The same scenario source and validity rules as getInitialSpiceTilePermille(), except that a
    // seeded original map has no explicit grid to measure and stays unknown.
    static const InitialTerrain unknown{};
    const bool originalMap = gameType == GameType::Campaign || gameType == GameType::Skirmish;
    if(!originalMap && gameType != GameType::CustomGame && gameType != GameType::CustomMultiplayer) return unknown;
    if(initialTerrainCached) return initialTerrain;
    initialTerrainCached = true;
    initialTerrain = InitialTerrain{};
    try {
        sdl2::RWops_ptr source;
        if(!filedata.empty()) {
            if(filedata.size() > static_cast<size_t>(std::numeric_limits<int>::max())
               || (originalMap && filedata.find('\0') != std::string::npos)) return initialTerrain;
            source.reset(SDL_RWFromConstMem(filedata.data(), static_cast<int>(filedata.size())));
        } else if(originalMap && pFileManager && !filename.empty()) {
            source = pFileManager->openCampaignFile(filename);
        }
        if(!source) return initialTerrain;
        INIFile map(source.get());
        if(originalMap) {
            int version = 1;
            if(map.hasKey("BASIC", "Version")
               && !parseInitialSpiceInteger(map.getStringValue("BASIC", "Version"), version))
                return initialTerrain;
            if(version < 2) return initialTerrain;
        }
        const int width = map.getIntValue("MAP", "SizeX", 0);
        const int height = map.getIntValue("MAP", "SizeY", 0);
        if(width <= 0 || height <= 0 || (!originalMap && map.hasKey("MAP", "Seed"))) return initialTerrain;
        std::vector<std::string> rows;
        rows.reserve(static_cast<size_t>(height));
        for(int y = 0; y < height; ++y) {
            auto key = std::to_string(y);
            if(key.size() < 3) key.insert(0, 3-key.size(), '0');
            rows.push_back(map.getStringValue("MAP", key));
            if(rows.back().size() != static_cast<size_t>(width)) return initialTerrain;
        }
        initialTerrain = countInitialTerrain(width, rows);
    } catch(const std::exception&) {
        // Missing assets, failed streams and malformed scenarios stay unknown.
    }
    return initialTerrain;
}

bool GameInitSettings::isCivilizationWars() const {
    // LoadMultiplayer.filedata holds a binary checkpoint until its saved map settings
    // replace it. Never scan those bytes, a filename or a mod name for a marker.
    if(gameType != GameType::CustomGame && gameType != GameType::CustomMultiplayer) return false;
    if(!civilizationWarsCached) {
        civilizationWars = false;
        if(!filedata.empty()) {
            auto source = sdl2::RWops_ptr{SDL_RWFromConstMem(filedata.data(), static_cast<int>(filedata.size()))};
            INIFile map(source.get());
            // getIntValue accepts numeric prefixes; only this complete version opts in.
            civilizationWars = map.getStringValue("CIVILIZATIONWARS", "Version") == "1";
        }
        civilizationWarsCached = true;
    }
    return civilizationWars;
}

bool GameInitSettings::hasStrictChoam() const {
    if(gameType != GameType::CustomGame && gameType != GameType::CustomMultiplayer) return false;
    if(!strictChoamCached) {
        strictChoam = false;
        if(!filedata.empty() && filedata.size() <= static_cast<size_t>(std::numeric_limits<int>::max())) {
            try {
                auto source = sdl2::RWops_ptr{SDL_RWFromConstMem(filedata.data(), static_cast<int>(filedata.size()))};
                if(source) {
                    INIFile map(source.get());
                    strictChoam = map.getBoolValue("BASIC", "StrictChoam", false);
                }
            } catch(const std::exception&) {
            }
        }
        strictChoamCached = true;
    }
    return strictChoam;
}

const std::optional<coop::Context>& GameInitSettings::getCoopCampaignContext() const {
    if(!coopContextCached) {
        coopContext.reset();
        // LoadMultiplayer.filedata is a binary checkpoint, never an executable INI map.
        // Its saved CustomMultiplayer settings are restored before this accessor is used.
        if(isTornieFamilyMatch()
           && (gameType == GameType::CustomMultiplayer || gameType == GameType::CustomGame)) {
            coopContext = coop::readContext(filedata);
            if(coopContext && coopContext->modName != ModManager::instance().getContentBase(modName))
                throw std::invalid_argument("Co-op campaign content base does not match the selected mod.");
        }
        coopContextCached = true;
    }
    return coopContext;
}

const GameInitSettings::CoopHarvestObjective& GameInitSettings::getCoopHarvestObjective() const {
    if(!coopHarvestCached) {
        coopHarvestObjective = {};
        if(const auto& context = getCoopCampaignContext()) {
            auto source = sdl2::RWops_ptr{SDL_RWFromConstMem(filedata.data(), static_cast<int>(filedata.size()))};
            INIFile map(source.get());
            const int quota = map.getIntValue("COOP_TEMPLATE", "SharedQuota", 0);
            if(quota > 0 && (map.getIntValue("BASIC", "WinFlags", 3) & WINLOSEFLAGS_QUOTA)) {
                int active = 0;
                for(const int index : context->alliedSlots()) {
                    const auto& slot = context->slots[index];
                    if(slot.active()) coopHarvestObjective.houses[active++] = slot.house;
                }
                coopHarvestObjective.quota = quota * active / 2;
            }
        }
        coopHarvestCached = true;
    }
    return coopHarvestObjective;
}

bool GameInitSettings::isEasyModeEnabled() const {
    if(!isTornieFamilyMatch() || !gameOptions.easyMode) return false;
    if(gameType == GameType::Campaign || gameType == GameType::CampaignCoop) return true;
    const auto& context = getCoopCampaignContext();
    return context && context->easyMode;
}

bool GameInitSettings::isEasyModeHouse(int ownerHouse) const {
    if(!isEasyModeEnabled()) return false;
    if(gameType == GameType::Campaign || gameType == GameType::CampaignCoop) return ownerHouse == houseID;
    const auto& context = getCoopCampaignContext();
    for(const int index : context->alliedSlots()) {
        const auto& slot = context->slots[index];
        if(slot.active() && slot.house == ownerHouse) return true;
    }
    return false;
}

int GameInitSettings::campaignPurchasePrice(int price, int ownerHouse) const {
    return isEasyModeHouse(ownerHouse) ? std::max(1, price - 25) : price;
}

int GameInitSettings::campaignStartingCredits(int credits, int ownerHouse) const {
    if(!isEasyModeHouse(ownerHouse)) return credits;
    const auto& context = getCoopCampaignContext();
    return context || mission == 2 ? credits + 500 : credits;
}

bool GameInitSettings::isChaosModeEnabled() const {
    return isTornieFamilyMatch() && gameOptions.chaosMode;
}

bool GameInitSettings::isChaosCampaignEligible() const {
    if(!isChaosModeEnabled()) return false;
    if(gameType == GameType::Campaign || gameType == GameType::CampaignCoop) return chaosCampaignEligible;
    const auto& context = getCoopCampaignContext();
    return context && context->chaosEligible;
}



void GameInitSettings::migrateLegacyHouseColorSlots() {
    for(HouseInfo& houseInfo : houseInfoList) {
        houseInfo.colorOfHouse = migrateLegacyHouseColorSlot(houseInfo.colorOfHouse);
    }
}

bool GameInitSettings::isReworkedCampaign() const {
    return isScenarioGameType(gameType) && ReworkedCampaign::isReworkedFilename(filename);
}

const DuneCityCampaign::Campaign* GameInitSettings::cityCampaign() const {
    return isScenarioGameType(gameType) ? DuneCityCampaign::find(filename) : nullptr;
}

bool GameInitSettings::isDuneCityCampaign() const {
    return cityCampaign() != nullptr;
}

GameInitSettings GameInitSettings::duneCityCampaign(const DuneCityCampaign::Campaign& campaign, int mission,
                                                    bool singleMission, const SettingsClass::GameOptionsClass& gameOptions) {
    GameInitSettings init = singleMission ? GameInitSettings(DuneCityCampaign::kHouse, 1, gameOptions)
                                          : GameInitSettings(DuneCityCampaign::kHouse, gameOptions, 1);
    init.mission = mission;
    init.filename = campaign.filename(mission);
    return init;
}

bool GameInitSettings::isRazorMissionsCampaign() const {
    return isScenarioGameType(gameType) && RazorMissionsCampaign::isCampaignFilename(filename);
}

bool GameInitSettings::isLegacyRazorCampaign() const {
    return isScenarioGameType(gameType) && RazorMissionsCampaign::isLegacyFilename(filename);
}

GameInitSettings GameInitSettings::razorMissionsCampaign(HOUSETYPE house, int mission,
                                                         bool singleMission, const SettingsClass::GameOptionsClass& gameOptions, int set) {
    GameInitSettings init = singleMission ? GameInitSettings(house, 1, gameOptions)
                                          : GameInitSettings(house, gameOptions, 1);
    init.mission = mission;
    init.filename = RazorMissionsCampaign::filename(house, mission, set);
    return init;
}

void GameInitSettings::useReworkedMaps() {
    if(!isScenarioGameType(gameType)) {
        THROW(std::invalid_argument, "GameInitSettings::useReworkedMaps(): only campaign missions have reworked maps.");
    }
    filename = ReworkedCampaign::toReworked(filename);
}

std::string GameInitSettings::getScenarioFilename(HOUSETYPE newHouse, int mission) {
    if((newHouse < 0) || (newHouse >= NUM_PLAYER_HOUSES) || !isHouseAvailable(newHouse)) {
        THROW(std::invalid_argument, "GameInitSettings::getScenarioFilename(): Invalid house id " + std::to_string(newHouse) + ".");
    }

    if( (mission < 0) || (mission > 22)) {
        THROW(std::invalid_argument, "GameInitSettings::getScenarioFilename(): There is no mission number " + std::to_string(mission) + ".");
    }

    std::string name = "SCEN?0??.INI";
    name[4] = getHouseScenarioLetter(newHouse);

    name[6] = '0' + (mission / 10);
    name[7] = '0' + (mission % 10);

    return name;
}

void GameInitSettings::checkSaveGame(const std::string& savegame) {
    IFileStream fs;

    if(fs.open(savegame) == false) {
        THROW(std::runtime_error, "Cannot open savegame. Make sure you have read access to this savegame!");
    }

    checkSaveGame(fs);

    fs.close();
}


void GameInitSettings::checkSaveGame(InputStream& stream) {
    Uint32 magicNum;
    Uint32 savegameVersion;
    std::string duneVersion;
    try {
        magicNum = stream.readUint32();
        savegameVersion = stream.readUint32();
        duneVersion = stream.readString();
    } catch (std::exception&) {
        THROW(std::runtime_error, "Cannot load this savegame,\n because it seems to be truncated!");
    }

    if(magicNum != SAVEMAGIC) {
        THROW(std::runtime_error, "Cannot load this savegame,\n because it has a wrong magic number!");
    }

    // Support backward compatibility: Accept version 9705 (pre-Original AI) and newer
    constexpr Uint32 MINIMUM_SUPPORTED_VERSION = 9705;
    
    if(savegameVersion < MINIMUM_SUPPORTED_VERSION) {
        THROW(std::runtime_error, "Cannot load this savegame,\n because it was created with an older version:\n" + duneVersion);
    }

    if(savegameVersion > SAVEGAMEVERSION) {
        THROW(std::runtime_error, "Cannot load this savegame,\n because it was created with a newer version:\n" + duneVersion);
    }
}
