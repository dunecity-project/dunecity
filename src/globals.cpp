#include <dunecity/HouseColors.h>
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

#include <globals.h>
#include <mod/ModManager.h>
#include <main.h>
#include <FileClasses/INIFile.h>

#include <SoundPlayer.h>
#include <FileClasses/music/MusicPlayer.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/SFXManager.h>
#include <FileClasses/FontManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/Palfile.h>
#include <misc/MegaDriveGraphics.h>
#include <Network/NetworkManager.h>

// Explicit definitions of global variables (instead of relying on EXTERN macro)
// SDL stuff
SDL_Window*          window = nullptr;
SDL_Renderer*        renderer = nullptr;
SDL_Texture*         screenTexture = nullptr;
Palette              palette;
Palette              customPalette;
bool                 customPaletteLoaded = false;
std::array<SDL_Color, 8> rebelsColorRamp{{
    SDL_Color{ 82, 82, 82, 255 },
    SDL_Color{ 72, 72, 72, 255 },
    SDL_Color{ 62, 62, 62, 255 },
    SDL_Color{ 52, 52, 52, 255 },
    SDL_Color{ 42, 42, 42, 255 },
    SDL_Color{ 34, 34, 34, 255 },
    SDL_Color{ 27, 27, 27, 255 },
    SDL_Color{ 20, 20, 20, 255 }
}};
int                  drawnMouseX = 0;
int                  drawnMouseY = 0;
int                  currentZoomlevel = 0;

// abstraction layers
std::unique_ptr<SoundPlayer>         soundPlayer;
std::unique_ptr<MusicPlayer>         musicPlayer;
std::unique_ptr<FileManager>         pFileManager;
std::unique_ptr<GFXManager>          pGFXManager;
std::unique_ptr<SFXManager>          pSFXManager;
std::unique_ptr<FontManager>         pFontManager;
std::unique_ptr<TextManager>         pTextManager;
std::unique_ptr<NetworkManager>      pNetworkManager;

// game stuff
Game*                currentGame = nullptr;
ScreenBorder*        screenborder = nullptr;
Map*                 currentGameMap = nullptr;
House*               pLocalHouse = nullptr;
HumanPlayer*         pLocalPlayer = nullptr;

RobustList<UnitBase*>       unitList;
RobustList<StructureBase*>  structureList;
RobustList<Bullet*>         bulletList;

// misc
SettingsClass    settings;
SettingsClass::GameOptionsClass effectiveGameOptions;
bool debug = false;
std::array<int, NUM_HOUSES> houseToVisualHouse = {
    HOUSE_HARKONNEN,
    HOUSE_ATREIDES,
    HOUSE_ORDOS,
    HOUSE_FREMEN,
    HOUSE_SARDAUKAR,
    HOUSE_MERCENARY,
    HOUSE_NEUTRAL,
    HOUSE_REBELS,
    HOUSE_CUSTOM,
    HOUSECOLOR_GUEST_1,
    HOUSECOLOR_GUEST_2,
    HOUSECOLOR_GUEST_3,
    HOUSECOLOR_NATIVES
};

namespace {

bool tornieGuestHousesActive() {
    return ModManager::instance().isInitialized()
        && ModManager::instance().isTornieFamilyContentActive();
}

const std::array<SDL_Color, 8> wildspadeRamp{{
    {168, 20, 96, 255}, {148, 12, 84, 255}, {128, 12, 72, 255}, {108, 8, 60, 255},
    {88, 4, 48, 255}, {68, 4, 40, 255}, {48, 0, 28, 255}, {28, 0, 16, 255}
}};
const std::array<SDL_Color, 8> kleshmershOrangeRamp{{
    {255, 126, 91, 255}, {255, 96, 58, 255}, {248, 65, 24, 255}, {233, 45, 0, 255},
    {196, 35, 0, 255}, {158, 27, 0, 255}, {120, 20, 0, 255}, {82, 13, 0, 255}
}};
const std::array<SDL_Color, 8> kleshmershBrownRamp{{
    {112, 84, 64, 255}, {100, 76, 56, 255}, {88, 64, 52, 255}, {76, 56, 44, 255},
    {64, 48, 36, 255}, {52, 36, 28, 255}, {40, 28, 24, 255}, {28, 20, 16, 255}
}};
const std::array<SDL_Color, 8> tharpiqueRamp{{
    {108, 176, 228, 255}, {72, 156, 212, 255}, {48, 136, 196, 255}, {36, 120, 180, 255},
    {20, 96, 152, 255}, {12, 76, 120, 255}, {8, 52, 88, 255}, {4, 32, 52, 255}
}};
const std::array<SDL_Color, 8> darkGreyRamp{{
    {82, 82, 82, 255}, {72, 72, 72, 255}, {62, 62, 62, 255}, {52, 52, 52, 255},
    {42, 42, 42, 255}, {34, 34, 34, 255}, {27, 27, 27, 255}, {20, 20, 20, 255}
}};
// Natives: weathered leather brown. No vanilla, DuneCity or Tornie house is brown at this
// lightness (Tornie's 'Brown' bonus colour is darker and greyer), and it stays readable both on
// sand and on the subdued DuneCity radar terrain.
const std::array<SDL_Color, 8> nativesRamp{{
    {196, 140, 84, 255}, {176, 124, 72, 255}, {156, 108, 60, 255}, {136, 92, 52, 255},
    {116, 78, 44, 255}, {96, 64, 36, 255}, {76, 50, 28, 255}, {56, 36, 20, 255}
}};

}

const char* const kDuneCityGameOptionsSection = "Game Options dunecity";
const char* const kCarryallDropDefaultKey = "Carryall Drop Default";

std::string userGameOptionsSection() {
    const ModManager& mods = ModManager::instance();
    if(!mods.isInitialized() || mods.getActiveModName() == "vanilla") {
        return std::string();
    }
    // A submod plays its parent's Game Rules choices: Civilization Wars reads and saves Dune City's.
    return "Game Options " + mods.getRulesOwner(mods.getActiveModName());
}

void writeGameOptionsToConfig(INIFile& config, const std::string& section, const SettingsClass::GameOptionsClass& options) {
    config.removeKey(section, "Structures Degrade On Concrete"); // obsolete option
    config.setIntValue(section, "Game Speed", options.gameSpeed);
    config.setBoolValue(section, "Concrete Required", options.concreteRequired);
    config.setBoolValue(section, "Fog of War", options.fogOfWar);
    config.setBoolValue(section, "Start with Explored Map", options.startWithExploredMap);
    config.setBoolValue(section, "Instant Build", options.instantBuild);
    config.setBoolValue(section, "Only One Palace", options.onlyOnePalace);
    config.setBoolValue(section, "Rocket-Turrets Need Power", options.rocketTurretsNeedPower);
    config.setBoolValue(section, "Sandworms Respawn", options.sandwormsRespawn);
    config.setBoolValue(section, "Killed Sandworms Drop Spice", options.killedSandwormsDropSpice);
    config.setBoolValue(section, "Manual Carryall Drops", options.manualCarryallDrops);
    // From here on the value above is the player's own (see adoptCarryallDropDefault).
    if(section == kDuneCityGameOptionsSection) config.setIntValue(section, kCarryallDropDefaultKey, 1);
    config.setIntValue(section, "Maximum Number of Units Override", options.maximumNumberOfUnitsOverride);
    config.setIntValue(section, "Maximum Number of Harvesters Override", options.maximumNumberOfHarvestersOverride);
    config.setIntValue(section, "Maximum Number of Construction Yards Override", options.maximumNumberOfConstructionYardsOverride);
    config.setBoolValue(section, "Immortal Human Player", options.immortalHumanPlayer);
    config.setBoolValue(section, "City Effects", options.cityEffects);
    config.setBoolValue(section, "Original Unit Damage", options.originalUnitDamage);
    config.setBoolValue(section, "Plan Building Sites", options.planBuildingSites);
    config.setBoolValue(section, "Continuous Ground Steps", options.continuousGroundSteps);
    config.setBoolValue(section, "Retry Planned Placement", options.retryPlannedPlacement);
    config.setBoolValue(section, "Shared Yard Queue", options.sharedYardQueue);
    config.setBoolValue(section, "Shared Factory Queue", options.sharedFactoryQueue);
    config.setBoolValue(section, "Slow City Year", options.slowCityYear);
    config.setBoolValue(section, "Micropolis Land Value", options.micropolisLandValue);
    config.setBoolValue(section, "Damage Lowers Land Value", options.damageLowersLandValue);
    config.setBoolValue(section, "Mountain Scenery", options.mountainScenery);
    config.setBoolValue(section, "Unpowered Zones Vacate", options.unpoweredZonesVacate);
    config.setBoolValue(section, "Research Lab", options.researchLab);
    config.setIntValue(section, "Research Pace", static_cast<int>(options.researchPace));
    config.setBoolValue(section, "Technology Installments", options.technologyInstallments);
    config.setBoolValue(section, "Trooper Anti-Air", options.trooperAntiAir);
    config.setBoolValue(section, "Trooper Ornithopter Reach", options.trooperOrnithopterReach);
    config.setBoolValue(section, "City Plane Defence", options.cityPlaneDefence);
    config.setBoolValue(section, "City Plane Bombing", options.cityPlaneBombing);
    config.setBoolValue(section, "Airport Ornithopter Patrol", options.airportOrnithopterPatrol);
    config.setBoolValue(section, "City Plane Carpet Bombing", options.cityPlaneCarpetBombing);
    config.setBoolValue(section, "City Plane Bombing Runs", options.cityPlaneBombingRuns);
    config.setBoolValue(section, "City Plane Purchase", options.cityPlanePurchase);
    config.setBoolValue(section, "City Plane Free Per Airport", options.cityPlaneFreePerAirport);
    config.setBoolValue(section, "City Plane Crash Bombs", options.cityPlaneCrashBombs);
    config.removeKey(section, "Zone Garrisons");
    config.removeKey(section, "AI Infantry Tactics");
    config.setBoolValue(section, "Garrisoning and Capturing", options.garrisoningAndCapturing);
    config.setBoolValue(section, "All Units for All Houses", options.allUnitsForAllHouses);
    config.setBoolValue(section, "Fremen Palace Worm", options.fremenPalaceWorm);
    config.setBoolValue(section, "Parks Count As Roads", options.parksCountAsRoads);
    config.setBoolValue(section, "Saboteur Hunt", options.saboteurHunt);
    config.setBoolValue(section, "Saboteurs Skip City Zones", options.saboteurSkipsCityZones);
    config.setBoolValue(section, "Hospital Care", options.hospitalCare);
    config.setBoolValue(section, "Wounded Infantry Seek Hospital", options.woundedInfantrySeekHospital);
    config.setBoolValue(section, "Turrets Can Fire On Buildings", options.turretsFireOnBuildings);
    config.setBoolValue(section, "Starport Population", options.starportPopulation);
    config.setBoolValue(section, "Allied Control", options.alliedControl);
    config.setBoolValue(section, "Allied Building", options.alliedBuilding);
    config.setBoolValue(section, "Easy Mode", options.easyMode);
    config.setBoolValue(section, "Chaos Mode", options.chaosMode);
    config.setBoolValue(section, "Selling Buildings", options.sellingBuildings);
}

bool adoptCarryallDropDefault(INIFile& config) {
    if(!config.hasSection(kDuneCityGameOptionsSection)
       || config.getIntValue(kDuneCityGameOptionsSection, kCarryallDropDefaultKey, 0) >= 1) {
        return false;
    }
    // A section written before this revision holds every option of the day it was saved, so an
    // "off" in it does not say the player chose off: it is there for anyone who ever kept a
    // change to any other option. It is dropped once and the mod's default (on) takes over. The
    // revision stays in the section, so an "off" saved from now on is the player's and is kept.
    if(config.hasKey(kDuneCityGameOptionsSection, "Manual Carryall Drops")
       && !config.getBoolValue(kDuneCityGameOptionsSection, "Manual Carryall Drops", true)) {
        config.removeKey(kDuneCityGameOptionsSection, "Manual Carryall Drops");
    }
    config.setIntValue(kDuneCityGameOptionsSection, kCarryallDropDefaultKey, 1);
    return true;
}

void applyGameOptionsFromConfig(const INIFile& config, const std::string& section, SettingsClass::GameOptionsClass& options) {
    if(section.empty() || !config.hasSection(section)) {
        return;
    }
    auto readBool = [&](const char* key, bool& field) {
        if(config.hasKey(section, key)) field = config.getBoolValue(section, key, field);
    };
    auto readInt = [&](const char* key, int& field) {
        if(config.hasKey(section, key)) field = config.getIntValue(section, key, field);
    };
    readInt("Game Speed", options.gameSpeed);
    readBool("Concrete Required", options.concreteRequired);
    readBool("Fog of War", options.fogOfWar);
    readBool("Start with Explored Map", options.startWithExploredMap);
    readBool("Instant Build", options.instantBuild);
    readBool("Only One Palace", options.onlyOnePalace);
    readBool("Rocket-Turrets Need Power", options.rocketTurretsNeedPower);
    readBool("Sandworms Respawn", options.sandwormsRespawn);
    readBool("Killed Sandworms Drop Spice", options.killedSandwormsDropSpice);
    readBool("Manual Carryall Drops", options.manualCarryallDrops);
    readInt("Maximum Number of Units Override", options.maximumNumberOfUnitsOverride);
    readInt("Maximum Number of Harvesters Override", options.maximumNumberOfHarvestersOverride);
    readInt("Maximum Number of Construction Yards Override", options.maximumNumberOfConstructionYardsOverride);
    readBool("Immortal Human Player", options.immortalHumanPlayer);
    readBool("City Effects", options.cityEffects);
    readBool("Original Unit Damage", options.originalUnitDamage);
    readBool("Plan Building Sites", options.planBuildingSites);
    readBool("Continuous Ground Steps", options.continuousGroundSteps);
    readBool("Retry Planned Placement", options.retryPlannedPlacement);
    readBool("Shared Yard Queue", options.sharedYardQueue);
    readBool("Shared Factory Queue", options.sharedFactoryQueue);
    readBool("Slow City Year", options.slowCityYear);
    readBool("Micropolis Land Value", options.micropolisLandValue);
    readBool("Damage Lowers Land Value", options.damageLowersLandValue);
    readBool("Mountain Scenery", options.mountainScenery);
    readBool("Unpowered Zones Vacate", options.unpoweredZonesVacate);
    readBool("Research Lab", options.researchLab);
    if(config.hasKey(section, "Research Pace"))
        options.researchPace = TechResearch::sanitize(config.getIntValue(section, "Research Pace", static_cast<int>(options.researchPace)));
    readBool("Technology Installments", options.technologyInstallments);
    readBool("Trooper Anti-Air", options.trooperAntiAir);
    readBool("Trooper Ornithopter Reach", options.trooperOrnithopterReach);
    readBool("City Plane Defence", options.cityPlaneDefence);
    readBool("City Plane Bombing", options.cityPlaneBombing);
    readBool("Airport Ornithopter Patrol", options.airportOrnithopterPatrol);
    readBool("City Plane Carpet Bombing", options.cityPlaneCarpetBombing);
    readBool("City Plane Bombing Runs", options.cityPlaneBombingRuns);
    readBool("City Plane Purchase", options.cityPlanePurchase);
    readBool("City Plane Free Per Airport", options.cityPlaneFreePerAirport);
    readBool("City Plane Crash Bombs", options.cityPlaneCrashBombs);
    readBool("Garrisoning and Capturing", options.garrisoningAndCapturing);
    readBool("All Units for All Houses", options.allUnitsForAllHouses);
    readBool("Fremen Palace Worm", options.fremenPalaceWorm);
    readBool("Parks Count As Roads", options.parksCountAsRoads);
    readBool("Saboteur Hunt", options.saboteurHunt);
    readBool("Saboteurs Skip City Zones", options.saboteurSkipsCityZones);
    readBool("Hospital Care", options.hospitalCare);
    readBool("Wounded Infantry Seek Hospital", options.woundedInfantrySeekHospital);
    // The rule's first key, "Turrets Target Units Only" (its inverse), still counts when the
    // current key is absent.
    if(config.hasKey(section, "Turrets Can Fire On Buildings"))
        readBool("Turrets Can Fire On Buildings", options.turretsFireOnBuildings);
    else if(config.hasKey(section, "Turrets Target Units Only"))
        options.turretsFireOnBuildings = !config.getBoolValue(section, "Turrets Target Units Only", true);
    readBool("Starport Population", options.starportPopulation);
    readBool("Allied Control", options.alliedControl);
    readBool("Allied Building", options.alliedBuilding);
    readBool("Easy Mode", options.easyMode);
    readBool("Chaos Mode", options.chaosMode);
    readBool("Selling Buildings", options.sellingBuildings);
}

void saveGameOptionsAsDefaults(const SettingsClass::GameOptionsClass& chosen) {
    // The Custom Game tech level belongs to one match setup. As a default it would also replace
    // the level a Random Skirmish map is generated for.
    auto options = chosen;
    options.startTechLevel = 0;
    INIFile config(getConfigFilepath());
    const std::string section = userGameOptionsSection();
    if(section.empty()) {
        // Vanilla has no per-mod section, so its choices are the global defaults.
        settings.gameOptions = options;
        writeGameOptionsToConfig(config, "Game Options", options);
    } else {
        // The mod's own GameOptions.ini stays untouched: it is hashed for
        // multiplayer config checks. The player's choices live here instead
        // and are layered over the mod's defaults.
        //
        // The global section is deliberately NOT written from here. What is being saved is the
        // effective rule set, which already has the active mod's defaults folded into it, so
        // copying it to "Game Options" exported those mod defaults to vanilla and every other mod:
        // changing any single option while Dune City was active used to carry Dune City's whole
        // rule set - now including its carryall default - into vanilla play.
        //
        // A submod saves into its rules owner's section (Civilization Wars into Dune City's). Its own
        // rules (Civilization Wars: Research Lab) are not choices: the owner's choices for those
        // keys stay exactly as they were.
        struct Kept { std::string key; bool present; std::string value; };
        std::vector<Kept> kept;
        for(const auto& key : ModManager::instance().getActiveSubmodGameOptionKeys())
            kept.push_back({key, config.hasKey(section, key), config.getStringValue(section, key)});
        writeGameOptionsToConfig(config, section, options);
        for(const auto& entry : kept) {
            if(entry.present) config.setStringValue(section, entry.key, entry.value);
            else config.removeKey(section, entry.key);
        }
    }
    if(!config.saveChangesTo(getConfigFilepath())) {
        SDL_Log("Warning: could not save the game option defaults to the configuration file");
    }

    effectiveGameOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    SDL_Log("Game options saved as defaults%s%s", section.empty() ? "" : " in ", section.c_str());
}

void loadCustomPalette() {
    customPaletteLoaded = false;

    if(pFileManager == nullptr || !pFileManager->exists("Custom_IBM.PAL")) {
        return;
    }

    try {
        customPalette = LoadPalette_RW(pFileManager->openFile("Custom_IBM.PAL").get());
        customPaletteLoaded = customPalette.getNumColors() >= 256;

    if(customPaletteLoaded && tornieGuestHousesActive()) {
        const int darkVioletBase = houseColorToPaletteIndex[HOUSECOLOR_CUSTOM_DARK_VIOLET];
        for(int i = 0; i < 8; ++i) {
            SDL_Color& color = customPalette[darkVioletBase + i];
            color.r = static_cast<Uint8>((static_cast<unsigned int>(color.r) * 9U) / 10U);
            color.g = static_cast<Uint8>((static_cast<unsigned int>(color.g) * 9U) / 10U);
            color.b = static_cast<Uint8>((static_cast<unsigned int>(color.b) * 9U) / 10U);
        }
    }
        if(customPaletteLoaded && validatedGraphicsStyle(settings.video.graphicsStyle) == GRAPHICS_STYLE_MEGADRIVE) {
            MegaDriveGraphics::applyQuantizeOnly(customPalette);
        }
    } catch(const std::exception& e) {
        SDL_Log("Warning: Could not load Custom_IBM.PAL: %s", e.what());
        customPalette = Palette();
        customPaletteLoaded = false;
    }
}

bool isTornieGuestHouseColorSlot(int colorSlot) {
    return tornieGuestHousesActive()
        && colorSlot >= HOUSECOLOR_GUEST_1 && colorSlot <= HOUSECOLOR_GUEST_3;
}

bool isTornieRebelsColorSlot(int colorSlot) {
    if(!ModManager::instance().isInitialized()) return colorSlot == HOUSE_REBELS;
    return ModManager::instance().isTornieContentActive() && colorSlot == HOUSE_REBELS;
}

bool isVanillaRebelsColorSlot(int colorSlot) {
    return colorSlot == HOUSE_REBELS
        && ModManager::instance().isVanillaContentActive();
}

int getHouseColorPaletteIndexFromSlot(int colorSlot) {
    if(!isValidHouseColorSlot(colorSlot)) {
        return PALCOLOR_HARKONNEN;
    }

    const bool tornieMainActive = ModManager::instance().isInitialized()
        && ModManager::instance().isTornieContentActive();
    if(tornieMainActive && colorSlot == HOUSECOLOR_CUSTOM_BRIGHT_YELLOW) {
        return PALCOLOR_NEUTRAL;
    }

    if(colorSlot >= HOUSECOLOR_GUEST_1 && colorSlot <= HOUSECOLOR_GUEST_3) {
        if(!tornieGuestHousesActive()) {
            return PALCOLOR_HARKONNEN;
        }
        static const int tornieGuestPalette[3] = {
            PALCOLOR_NEUTRAL, PALCOLOR_REBELS, 136
        };
        return tornieGuestPalette[colorSlot - HOUSECOLOR_GUEST_1];
    }

    return colorSlot == HOUSE_CUSTOM
        ? getHousePaletteIndex(HOUSE_CUSTOM)
        : houseColorToPaletteIndex[colorSlot];
}

bool isDuneCityHouseColorSlot(int colorSlot) {
    return colorSlot >= HOUSE_HARKONNEN && colorSlot <= HOUSE_REBELS
        && ModManager::instance().isDuneCityContentActive();
}

SDL_Color getHouseColorSDL(int colorSlot, int shadeOffset) {
    if(!isValidHouseColorSlot(colorSlot) || shadeOffset < 0 || shadeOffset >= 8) {
        return SDL_Color{ 0, 0, 0, 255 };
    }

    if(colorSlot == HOUSECOLOR_NATIVES) {
        return nativesRamp[shadeOffset];
    }

    if(isDuneCityHouseColorSlot(colorSlot)) {
        return DuneCity::houseColorShade(colorSlot, shadeOffset);
    }

    if(isVanillaRebelsColorSlot(colorSlot)) {
        return darkGreyRamp[shadeOffset];
    }

    if(colorSlot == HOUSECOLOR_CUSTOM_APPLE_GREEN && tornieGuestHousesActive()) {
        return darkGreyRamp[shadeOffset];
    }

    if(colorSlot == HOUSECOLOR_CUSTOM_BRIGHT_YELLOW
       && ModManager::instance().isInitialized()
       && ModManager::instance().isTornieContentActive()) {
        return kleshmershBrownRamp[shadeOffset];
    }

    if(isTornieRebelsColorSlot(colorSlot)) {
        return rebelsColorRamp[shadeOffset];
    }

    if(colorSlot >= HOUSECOLOR_GUEST_1 && colorSlot <= HOUSECOLOR_GUEST_3
       && tornieGuestHousesActive()) {
        if(colorSlot == HOUSECOLOR_GUEST_1) return wildspadeRamp[shadeOffset];
        if(colorSlot == HOUSECOLOR_GUEST_2) return kleshmershOrangeRamp[shadeOffset];
        return tharpiqueRamp[shadeOffset];
    }

    const Palette& sourcePalette = getPaletteForHouseColorSlot(colorSlot);
    const int paletteIndex = getHouseColorPaletteIndexFromSlot(colorSlot) + shadeOffset;
    if(paletteIndex >= 0 && paletteIndex < sourcePalette.getNumColors()) {
        SDL_Color color = sourcePalette[paletteIndex];
        return color;
    }
    return SDL_Color{ 0, 0, 0, 255 };
}

Uint32 getHouseColorRGB(int colorSlot, int shadeOffset) {
    return SDL2RGB(getHouseColorSDL(colorSlot, shadeOffset));
}

void applyCustomPaletteRuntimeHouseRamps() {
    static const Uint8 rebelsGreyRamp[8] = { 82, 72, 62, 52, 42, 34, 27, 20 };
    const bool tornieMainActive =
        ModManager::instance().isInitialized()
        && ModManager::instance().getContentBase(ModManager::instance().getActiveModName()) == "Tornie";
    const bool tornieHouseColorsActive =
        tornieMainActive
        && customPaletteLoaded
        && customPalette.getNumColors() >= PALCOLOR_SARDAUKAR + 8;

    if(!tornieMainActive) {
        if(palette.getNumColors() < 256) {
            return;
        }
        const bool megaDrive = validatedGraphicsStyle(settings.video.graphicsStyle) == GRAPHICS_STYLE_MEGADRIVE;
        for(int k = 0; k < 8; ++k) {
            SDL_Color& color = palette[PALCOLOR_REBELS + k];
            SDL_Color base{ rebelsGreyRamp[k], rebelsGreyRamp[k], rebelsGreyRamp[k], 255 };
            color = megaDrive ? MegaDriveGraphics::quantizeColor(base) : base;
            rebelsColorRamp[k] = color;
        }
        return;
    }

    for(int k = 0; k < 8; ++k) {
        const SDL_Color greyColor{
            rebelsGreyRamp[k], rebelsGreyRamp[k], rebelsGreyRamp[k], 255
        };
        SDL_Color rebelsColor = greyColor;

        if(tornieHouseColorsActive) {
            const SDL_Color customRebelsColor = customPalette[PALCOLOR_SARDAUKAR + k];
            const bool customSlotAlreadySwapped = customRebelsColor.r == greyColor.r
                && customRebelsColor.g == greyColor.g
                && customRebelsColor.b == greyColor.b;
            rebelsColor = customSlotAlreadySwapped ? rebelsColorRamp[k] : customRebelsColor;
            rebelsColor.a = 255;
            if(tornieMainActive) {
                customPalette[PALCOLOR_SARDAUKAR + k] = greyColor;
            }
        }

        rebelsColorRamp[k] = rebelsColor;
    }
}
bool isHouseAvailable(HOUSETYPE house) {
    if(ModManager::instance().isTornieFamilyContentActive()) {
        const auto& roster = ModManager::instance().getPlayableHouses();
        return isPlayerHouseID(house)
            && std::find(roster.begin(), roster.end(), house) != roster.end();
    }
    if(house >= HOUSE_HARKONNEN && house < NUM_LEGACY_HOUSES) return true;
    return house == HOUSE_CUSTOM
        && ModManager::instance().isInitialized()
        && ModManager::instance().isCustomHouseRegistered();
}

int getNumAvailableHouses() {
    if(ModManager::instance().isTornieFamilyContentActive())
        return static_cast<int>(ModManager::instance().getPlayableHouses().size());
    return NUM_LEGACY_HOUSES + (isHouseAvailable(HOUSE_CUSTOM) ? 1 : 0);
}

bool isCustomGameHouseAvailable(HOUSETYPE house) {
    return isHouseAvailable(house);
}

int getNumCustomGameHouses() {
    return getNumAvailableHouses();
}

HOUSETYPE getHouseFactionIdentity(HOUSETYPE house) {
    return house;
}

HOUSETYPE getRuntimeHouseForIdentity(HOUSETYPE identity) {
    return identity;
}

bool isHouseFaction(HOUSETYPE house, HOUSETYPE identity) {
    return getHouseFactionIdentity(house) == identity;
}

int getDefaultHouseColorSlot(HOUSETYPE house) {
    if(house == HOUSE_NATIVES) {
        return HOUSECOLOR_NATIVES;
    }
    if(tornieGuestHousesActive()
       && house >= HOUSE_WILDSPADE && house <= HOUSE_THARPIQUE) {
        return HOUSECOLOR_GUEST_1 + (house - HOUSE_WILDSPADE);
    }
    return house >= HOUSE_HARKONNEN && house < NUM_CAMPAIGN_HOUSES
        ? static_cast<int>(house)
        : HOUSE_HARKONNEN;
}

char getHouseScenarioLetter(HOUSETYPE house) {
    const HOUSETYPE identity = getHouseFactionIdentity(house);
    if(identity == HOUSE_CUSTOM) {
        const CustomHouseInfo& info = ModManager::instance().getActiveCustomHouseInfo();
        return isHouseAvailable(identity) ? info.scenarioLetter : '?';
    }
    if(identity >= HOUSE_WILDSPADE && identity <= HOUSE_THARPIQUE) {
        return tornieGuestHousesActive() ? houseChar[identity] : '?';
    }
    switch(identity) {
        case HOUSE_HARKONNEN: return 'H';
        case HOUSE_ATREIDES: return 'A';
        case HOUSE_ORDOS: return 'O';
        case HOUSE_FREMEN: return 'F';
        case HOUSE_SARDAUKAR: return 'S';
        case HOUSE_MERCENARY: return 'M';
        case HOUSE_NEUTRAL: return 'N';
        case HOUSE_REBELS: return 'R';
        default: return '?';
    }
}

std::string getHouseRegionPrefix(HOUSETYPE house) {
    const HOUSETYPE identity = getHouseFactionIdentity(house);
    if(identity == HOUSE_CUSTOM) {
        const CustomHouseInfo& info = ModManager::instance().getActiveCustomHouseInfo();
        return isHouseAvailable(identity) ? info.regionPrefix : std::string();
    }
    if(identity >= HOUSE_WILDSPADE && identity <= HOUSE_THARPIQUE) {
        static const char* const guestPrefixes[] = { "WIL", "KLE", "THA" };
        return tornieGuestHousesActive()
            ? guestPrefixes[identity - HOUSE_WILDSPADE]
            : std::string();
    }
    static const char* const prefixes[NUM_LEGACY_HOUSES] = {
        "HAR", "ATR", "ORD", "FRE", "SAR", "MER", "NEU", "REB"
    };
    return identity >= HOUSE_HARKONNEN && identity < NUM_LEGACY_HOUSES
        ? prefixes[identity]
        : std::string();
}

int getHousePaletteIndex(HOUSETYPE house) {
    const HOUSETYPE identity = getHouseFactionIdentity(house);
    if(identity >= HOUSE_WILDSPADE && identity <= HOUSE_THARPIQUE
       && !tornieGuestHousesActive()) {
        return PALCOLOR_HARKONNEN;
    }
    if(identity == HOUSE_CUSTOM || identity == HOUSE_THARPIQUE) {
        const CustomHouseInfo& info = ModManager::instance().getCustomHouseInfo(house);
        return info.enabled ? info.paletteIndex : PALCOLOR_HARKONNEN;
    }
    return (identity >= HOUSE_HARKONNEN && identity < NUM_HOUSES)
        ? houseToPaletteIndex[identity]
        : PALCOLOR_HARKONNEN;
}

HOUSETYPE getHouseFallbackHouse(HOUSETYPE house) {
    const HOUSETYPE identity = getHouseFactionIdentity(house);
    if(identity == HOUSE_CUSTOM || identity == HOUSE_THARPIQUE) {
        const CustomHouseInfo& info = ModManager::instance().getCustomHouseInfo(house);
        return info.enabled ? static_cast<HOUSETYPE>(info.fallbackHouse) : HOUSE_HARKONNEN;
    }
    if(identity == HOUSE_WILDSPADE) return tornieGuestHousesActive() ? HOUSE_NEUTRAL : HOUSE_HARKONNEN;
    if(identity == HOUSE_KLESHMERSH) return tornieGuestHousesActive() ? HOUSE_REBELS : HOUSE_HARKONNEN;
    if(identity == HOUSE_THARPIQUE && !tornieGuestHousesActive()) return HOUSE_HARKONNEN;
    // Natives has no faction content of its own (voices, mentat, palace); it never uses them.
    if(identity == HOUSE_NATIVES) return HOUSE_HARKONNEN;
    return identity;
}

void resetHouseVisualHouseMapping() {
    for(int house = 0; house < NUM_HOUSES; ++house) {
        houseToVisualHouse[house] = getDefaultHouseColorSlot(static_cast<HOUSETYPE>(house));
    }
}

void setHouseVisualHouse(HOUSETYPE house, int visualHouse) {
    if(house < 0 || house >= NUM_HOUSES) {
        return;
    }

    if(!isValidHouseColorSlot(visualHouse)) {
        houseToVisualHouse[house] = getDefaultHouseColorSlot(house);
        return;
    }

    houseToVisualHouse[house] = visualHouse;
}
