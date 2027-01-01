#include <dunecity/PowerRules.h>
#include <dunecity/VanillaEconomy.h>
#include <INIMap/INIMapLoader.h>

#include <FileClasses/FileManager.h>

#include <Game.h>
#include <House.h>
#include <players/PlayerFactory.h>
#include <players/Player.h>
#include <players/AIPlayer.h>
#include <players/RazorAIPlayer.h>
#include <players/HumanPlayer.h>
#include <players/OriginalCampaignPolicy.h>
#include <players/QuantBotConfig.h>
#include <Map.h>
#include <ScreenBorder.h>
#include <MapSeed.h>
#include <GameInitSettings.h>
#include <RadarView.h>

#include <structures/StructureBase.h>
#include <structures/Airport.h>
#include <structures/WindTrap.h>
#include <units/UnitBase.h>
#include <structures/ZoneStructure.h>
#include <INIMap/ZoneStartLevel.h>
#include <units/TankBase.h>

#include <Trigger/ReinforcementTrigger.h>
#include <Trigger/TimeoutTrigger.h>
#include <Trigger/BreachTrigger.h>
#include <MissionObjectives.h>

#include <misc/format.h>
#include <misc/exceptions.h>
#include <misc/SpiceGeneration.h>
#include <misc/ModContentPolicy.h>
#include <misc/RazorMissionRules.h>
#include <INIMap/SpiceVariants.h>
#include <dunecity/AllUnitsRules.h>

#include <SpecialVehicle.h>

#include <mod/ModManager.h>

#include <sand.h>
#include <globals.h>

#include <algorithm>
#include <map>
#include <sstream>
#include <vector>

namespace {

bool isTornieContentActive() {
    return ModManager::instance().isInitialized()
        && ModManager::instance().isTornieFamilyContentActive();
}

int chooseSpecialVehicle(Game* pGame, int houseID) {
    if(pGame == nullptr || houseID < 0 || houseID >= NUM_HOUSES) {
        return ItemID_Invalid;
    }

    const bool tornieActive = ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled();
    const bool neutralContent = isTornieContentActive() && !tornieActive;
    const int faction = House::factionForRuntimeHouse(houseID);
    const auto objectDataIxCandidates = discoverHouseSpecialVehicleCandidates([&](int candidate) {
        const auto& data = pGame->objectData.data[candidate][faction];
        return HouseSpecialVehicleCandidateData{
            data.enabled,
            data.builder,
            data.prerequisiteStructuresSet[Structure_IX]
        };
    });

    const auto pool = resolveSpecialVehiclePoolForHouse(
        neutralContent ? HOUSE_NEUTRAL : faction, tornieActive, objectDataIxCandidates);

    std::vector<int> enabledPool;
    enabledPool.reserve(pool.size());

    for(const int candidate : pool) {
        if(isSpecialVehicleSelectionCandidate(candidate) && pGame->objectData.data[candidate][faction].enabled) {
            enabledPool.push_back(candidate);
        }
    }

    if(enabledPool.empty()) {
        return ItemID_Invalid;
    }

    // Avoid consuming the synchronized game RNG when there is only one
    // enabled result. This keeps single-entry pools fully deterministic.
    if(enabledPool.size() == 1) {
        return enabledPool.front();
    }

    // Use the game's synchronized RNG so scenario loading remains identical
    // for every multiplayer peer and reproducible from the same game state.
    const Sint32 randomIndex = pGame->randomGen.rand(
        static_cast<Sint32>(0),
        static_cast<Sint32>(enabledPool.size() - 1));

    return enabledPool[static_cast<size_t>(randomIndex)];
}

int resolveCoopGuestUnit(Game* game, int houseID, int itemID) {
    const int faction = House::factionForRuntimeHouse(houseID);
    const auto available = [&](int candidate) {
        return candidate != ItemID_Invalid && isUnit(candidate)
            && game->objectData.data[candidate][faction].enabled;
    };
    if(available(itemID)) return itemID;
    const auto firstAvailable = [&](std::initializer_list<int> candidates) {
        for(const int candidate : candidates) if(available(candidate)) return candidate;
        return static_cast<int>(ItemID_Invalid);
    };
    switch(itemID) {
        case Unit_RaiderQuad:
        case Unit_Trike:
        case Unit_RaiderTrike:
        case Unit_RocketTrike:
        case Unit_SonicTrike:
        case Unit_Quad:
            return firstAvailable({Unit_Trike, Unit_RaiderTrike, Unit_RocketTrike, Unit_SonicTrike, Unit_Quad});
        case Unit_CapacityHarvester:
        case Unit_FastHarvester:
        case Unit_Harvester:
        case Unit_RebelHarvester:
            return firstAvailable({Unit_Harvester, Unit_RebelHarvester});
        case Unit_Soldier:
        case Unit_Trooper:
        case Unit_Saboteur:
            return firstAvailable({Unit_Trooper, Unit_Soldier});
        case Unit_Carryall:
        case Unit_ChemicalCarryall:
            return firstAvailable({Unit_Carryall, Unit_ChemicalCarryall});
        case Unit_EliteOrnithopter:
        case Unit_Ornithopter:
        case Unit_Frigate:
            return firstAvailable({Unit_Ornithopter, Unit_Carryall, Unit_ChemicalCarryall});
        case Unit_MCV:
            return ItemID_Invalid;
        case Unit_RangedTank:
        case Unit_SlowTank:
        case Unit_Devastator:
        case Unit_Deviator:
        case Unit_SonicTank:
        case Unit_FlameTank:
        case Unit_EliteLauncher:
        case Unit_EliteSiegeTank:
        case Unit_ChemicalSiegeTank:
            return chooseSpecialVehicle(game, houseID);
        case Unit_Tank:
        case Unit_SiegeTank:
        case Unit_Launcher:
            return firstAvailable({Unit_Tank, Unit_SiegeTank, Unit_Launcher});
        default:
            return ItemID_Invalid;
    }
}

} // namespace

INIMapLoader::INIMapLoader(Game* pGame, const std::string& mapname, const std::string& mapdata)
 : INIMap(pGame->gameType, mapname, mapdata), pGame(pGame)
{
    load();
}

INIMapLoader::~INIMapLoader() {
}


/**
    Loads a map from an INI-File.
*/
void INIMapLoader::load() {
    checkFeatures();
    const auto& init = pGame->getGameInitSettings();
    if(init.isDuneCityCampaign()) DuneCityCampaign::applySettings(init.getFilename(), *inifile);

    loadMap();
    loadHouses();
    loadUnits();
    loadStructures();
    loadExtraCoopForces();
    loadReinforcements();
    loadAITeams();
    loadView();
    loadChoam();
    loadObjectivesAndEvents();
}

int INIMapLoader::authoredTechLevel(const INIFile& map) {
    const int defaultTechLevel = (ModManager::instance().isInitialized()
                                  && ModManager::instance().getContentBase(ModManager::instance().getActiveModName()) == "Tornie") ? 9 : 8;
    return map.getIntValue("BASIC","TechLevel", defaultTechLevel);
}

/**
    This method loads the game map. This is based on the [MAP] section in the INI file.
*/
void INIMapLoader::loadMap() {
    version = inifile->getIntValue("BASIC", "Version", 1);
    const unsigned spiceMask = activeSpiceVariantMask();

    pGame->winFlags = inifile->getIntValue("BASIC","WinFlags",3);
    pGame->loseFlags = inifile->getIntValue("BASIC","LoseFlags",1);

    if(pGame->techLevel == 0) {
        pGame->techLevel = authoredTechLevel(*inifile.get());
    }

    if(!inifile->getBoolValue("BASIC", "Research", true)) {
        pGame->gameInitSettings.disableResearch();
    }

    int timeout = inifile->getIntValue("BASIC","TIMEOUT",0);

    if((timeout != 0) && ((pGame->winFlags & WINLOSEFLAGS_TIMEOUT) != 0)) {
        pGame->getTriggerManager().addTrigger(std::make_unique<TimeoutTrigger>(MILLI2CYCLES(timeout * 60 * 1000)));
    }

    if(version < 2) {
        if(inifile->hasKey("MAP","Seed") == false) {
            logError("Cannot find seed value for this map!");
        }

        // old map format with seed value

        if(inifile->hasKey("BASIC","MapScale") == false) {
            logError("Cannot find MapScale for this map!");
        }

        int mapscale = inifile->getIntValue("BASIC","MapScale",0);

        switch(mapscale) {
            case 0: {
                sizeX = 62;
                sizeY = 62;
                logicalOffsetX = 1;
                logicalOffsetY = 1;
            } break;

            case 1: {
                sizeX = 32;
                sizeY = 32;
                logicalOffsetX = 16;
                logicalOffsetY = 16;
            } break;

            case 2: {
                sizeX = 21;
                sizeY = 21;
                logicalOffsetX = 11;
                logicalOffsetY = 11;
            } break;

            default: {
                 logError(inifile->getKey("BASIC", "MapScale")->getLineNumber(), "Unknown MapScale '" + std::to_string(mapscale) + "'!");
            } break;
        }

        logicalSizeX = 64;
        logicalSizeY = 64;

        currentGameMap = new Map(sizeX, sizeY);
        pGame->initializeSpatialGrid(sizeX, sizeY);

        int SeedNum = inifile->getIntValue("MAP","Seed",-1);
        Uint16 SeedMap[64*64];
        createMapWithSeed(SeedNum,SeedMap);

        for (int j = 0; j < currentGameMap->getSizeY(); j++) {
            for (int i = 0; i < currentGameMap->getSizeX(); i++) {
                int type = Terrain_Sand;
                unsigned char seedmaptype = SeedMap[(j+logicalOffsetY)*64+i+logicalOffsetX] >> 4;
                switch(seedmaptype) {

                    case 0x7:   /* Sand */
                        type = Terrain_Sand;
                        break;

                    case 0x2:   /* Building */
                    case 0x8:   /* Rock */
                        type = Terrain_Rock;
                        break;

                    case 0x9:   /* Dunes */
                        type = Terrain_Dunes;
                        break;

                    case 0xa:   /* Mountain */
                        type = Terrain_Mountain;
                        break;

                    case 0xb:   /* Spice */
                        type = Terrain_Spice;
                        break;

                    case 0xc:   /* ThickSpice */
                        type = Terrain_ThickSpice;
                        break;

                    default:
                        logWarning(inifile->getKey("MAP", "Seed")->getLineNumber(), "Unknown map type '" + std::to_string(seedmaptype) + "' for tile (" + std::to_string(i) + ", " + std::to_string(j) + ")!");
                        type = Terrain_Sand;
                        break;
                }

                currentGameMap->getTile(i,j)->setType(type);
            }

        }

        currentGameMap->createSandRegions();

        std::string BloomString = inifile->getStringValue("MAP","Bloom");
        if(BloomString != "") {
            std::vector<std::string> BloomPositions  = splitStringToStringVector(BloomString);

            for(unsigned int i=0; i < BloomPositions.size();i++) {
                // set bloom
                int BloomPos;
                if(parseString(BloomPositions[i], BloomPos)) {
                    int xpos = getXPos(BloomPos);
                    int ypos = getYPos(BloomPos);
                    if(currentGameMap->tileExists(xpos, ypos)) {
                        currentGameMap->getTile(xpos,ypos)->setType(Terrain_SpiceBloom);
                    } else {
                        logWarning(inifile->getKey("MAP", "Bloom")->getLineNumber(), "Spice bloom position '" + BloomPositions[i] + "' outside map!");
                    }
                } else {
                    logWarning(inifile->getKey("MAP", "Bloom")->getLineNumber(), "Invalid spice bloom position: '" + BloomPositions[i] + "'");
                }
            }

        }

        std::string SpecialString = inifile->getStringValue("MAP","Special");
        if(SpecialString != "") {
            std::vector<std::string> SpecialPositions  = splitStringToStringVector(SpecialString);

            for(unsigned int i=0; i < SpecialPositions.size();i++) {
                // set special
                int SpecialPos;
                if(parseString(SpecialPositions[i], SpecialPos)) {
                    int xpos = getXPos(SpecialPos);
                    int ypos = getYPos(SpecialPos);
                    if(currentGameMap->tileExists(xpos, ypos)) {
                        currentGameMap->getTile(xpos,ypos)->setType(Terrain_SpecialBloom);
                    } else {
                        logWarning(inifile->getKey("MAP", "Special")->getLineNumber(), "Special bloom position '" + SpecialPositions[i] + "' outside map!");
                    }
                } else {
                    logWarning(inifile->getKey("MAP", "Special")->getLineNumber(), "Invalid special bloom position: '" + SpecialPositions[i] + "'");
                }
            }

        }

        std::string FieldString = inifile->getStringValue("MAP","Field");
        if(FieldString != "") {
            std::vector<std::string> FieldPositions  = splitStringToStringVector(FieldString);

            for(unsigned int i=0; i < FieldPositions.size();i++) {
                // set bloom
                int FieldPos;
                if(parseString(FieldPositions[i], FieldPos)) {
                    int xpos = getXPos(FieldPos);
                    int ypos = getYPos(FieldPos);

                    currentGameMap->createSpiceField(Coord(xpos, ypos), 5, true);
                } else {
                    logWarning(inifile->getKey("MAP", "Field")->getLineNumber(), "Invalid spice field position: '" + FieldPositions[i] + "'");
                }
            }

        }

    } else {
        // new map format with saved map

        if((inifile->hasKey("MAP","SizeX") == false) || (inifile->hasKey("MAP","SizeY") == false)) {
            logError("SizeX and SizeY must be specified!");
        }

        sizeX = inifile->getIntValue("MAP","SizeX", 0);
        sizeY = inifile->getIntValue("MAP","SizeY", 0);

        if(sizeX <= 0) {
            logError(inifile->getKey("MAP", "SizeX")->getLineNumber(), "Invalid map size: " + std::to_string(sizeX) + "x" + std::to_string(sizeY) + "!");
        }

        if(sizeY <= 0) {
            logError(inifile->getKey("MAP", "SizeY")->getLineNumber(), "Invalid map size: " + std::to_string(sizeX) + "x" + std::to_string(sizeY) + "!");
        }

        logicalSizeX = sizeX;
        logicalSizeY = sizeY;
        logicalOffsetX = 0;
        logicalOffsetY = 0;

        currentGameMap = new Map(sizeX, sizeY);
        pGame->initializeSpatialGrid(sizeX, sizeY);

        for(int y=0;y<sizeY;y++) {
            std::string rowKey = fmt::sprintf("%.3d", y);

            if(inifile->hasKey("MAP", rowKey) == false) {
                logWarning(inifile->getSection("MAP").getLineNumber(), "Map row " + std::to_string(y) + " does not exist!");
                continue;
            }

            std::string rowString = inifile->getStringValue("MAP",rowKey);

            int rowLength = rowString.size();

            if(rowLength < sizeX) {
                logWarning(inifile->getKey("MAP", rowKey)->getLineNumber(), "Map row " + std::to_string(y) + " is not long enough!");
            } else if(rowLength > sizeX) {
                logWarning(inifile->getKey("MAP", rowKey)->getLineNumber(), "Map row " + std::to_string(y) + " is too long!");
                rowLength = sizeX;
            }

            for(int x=0;x<rowLength;x++) {
                int type = Terrain_Sand;

                switch(rowString.at(x)) {
                    case '-': {
                        // Normal sand
                        type = Terrain_Sand;
                    } break;

                    case '^': {
                        // Sand dunes
                        type = Terrain_Dunes;
                    } break;

                    case '~': {
                        // Spice
                        type = Terrain_Spice;
                    } break;

                    case '+': {
                        // Thick spice
                        type = Terrain_ThickSpice;
                    } break;

                    case 'g': {
                        // Tornie green spice
                        type = Terrain_GreenSpice;
                    } break;

                    case 'G': {
                        // Tornie thick green spice
                        type = Terrain_ThickGreenSpice;
                    } break;

                    case 'b': {
                        // Tornie green spice bloom
                        type = Terrain_GreenSpiceBloom;
                    } break;

                    case 'r': {
                        // Tornie red spice
                        type = Terrain_RedSpice;
                    } break;

                    case 'R': {
                        // Tornie thick red spice
                        type = Terrain_ThickRedSpice;
                    } break;

                    case 'B': {
                        // Tornie red spice bloom
                        type = Terrain_RedSpiceBloom;
                    } break;
                    case 'l':
                    case 'L':
                    case 'i':
                    case 'w':
                    case 'W':
                    case 'x':
                        type = spiceTerrainForMapChar(rowString.at(x));
                        break;

                    case '%': {
                        // Rock
                        type = Terrain_Rock;
                    } break;

                    case '@': {
                        // Mountain
                        type = Terrain_Mountain;
                    } break;

                    case 'O': {
                        // Spice Bloom
                        type = Terrain_SpiceBloom;
                    } break;

                    case 'Q': {
                        // Special Bloom
                        type = Terrain_SpecialBloom;
                    } break;

                    default: {
                        logWarning(inifile->getKey("MAP", rowKey)->getLineNumber(), std::string("Unknown map tile type '") + rowString.at(x) + "' in map tile (" + std::to_string(x) + ", " + std::to_string(y) + ")!");
                        type = Terrain_Sand;
                    } break;
                }

                currentGameMap->getTile(x,y)->setType(
                    allowedSpiceTerrain(type, spiceMask));
            }
        }

        currentGameMap->createSandRegions();

        currentGameMap->loadMegaDriveMetatiles(*inifile);
    }

    const int variantPercent = inifile->getIntValue("MAP", "SpiceVariantPercent", 0);
    if(spiceMask != 0 && variantPercent > 0) {
        const int width = currentGameMap->getSizeX();
        const int height = currentGameMap->getSizeY();
        std::string terrain(static_cast<size_t>(width) * height, '-');
        for(int y = 0; y < height; ++y) {
            for(int x = 0; x < width; ++x) {
                const int type = currentGameMap->getTile(x, y)->getType();
                terrain[static_cast<size_t>(y) * width + x] =
                    type == Terrain_Spice ? '~' : type == Terrain_ThickSpice ? '+' : '-';
            }
        }
        const auto variants = SpiceVariants::apply(std::move(terrain), width, variantPercent,
            static_cast<uint32_t>(inifile->getIntValue("MAP", "SpiceVariantSeed", 0)),
            inifile->getIntValue("MAP", "SpiceVariantVersion", 1));
        for(int y = 0; y < height; ++y) {
            for(int x = 0; x < width; ++x) {
                const int type = allowedSpiceTerrain(
                    spiceTerrainForMapChar(variants[static_cast<size_t>(y) * width + x]), spiceMask);
                auto* tile = currentGameMap->getTile(x, y);
                if(type == Terrain_Sand || type == tile->getType()) continue;
                const auto amount = tile->getSpice();
                tile->setType(type);
                tile->setSpice(amount);
            }
        }
    }

    const auto startRock = inifile->getStringValue("MAP", "CoopStartRock", "");
    if(!startRock.empty() && pGame->getCoopCampaignContext()) {
        if(pGame->getCoopCampaignContext()->alliedCapacity != 4)
            throw std::runtime_error("Invalid optional co-op terrain");
        for(const auto& value : splitStringToStringVector(startRock)) {
            int position = -1;
            if(!parseString(value, position) || !currentGameMap->tileExists(getXPos(position), getYPos(position)))
                throw std::runtime_error("Invalid optional co-op rock position");
            auto* tile = currentGameMap->getTile(getXPos(position), getYPos(position));
            if(tile->getType() != Terrain_Sand && tile->getType() != Terrain_Dunes && tile->getType() != Terrain_Rock)
                throw std::runtime_error("Optional co-op start overwrites protected terrain");
            tile->setType(Terrain_Rock);
        }
    }
    screenborder->adjustScreenBorderToMapsize(currentGameMap->getSizeX(), currentGameMap->getSizeY());
}

/**
    This method loads the houses on the map specified by the various house sections in the INI file ([Atreides], [Ordos], [Harkonnen]).
*/
void INIMapLoader::loadHouses()
{
    const GameInitSettings::HouseInfoList& houseInfoList = pGame->getGameInitSettings().getHouseInfoList();
    const auto& coopContext = pGame->getCoopCampaignContext();
    originalCoopOwners = coopContext && coopContext->followsOriginalCampaign();
    if(coopContext && houseInfoList.size() != static_cast<std::size_t>(
        std::count_if(coopContext->slots.begin(), coopContext->slots.end(), [](const coop::Slot& slot) { return slot.active(); })))
        throw std::runtime_error("Invalid co-op campaign house setup.");
    if(originalCoopOwners) {
        const auto wildlife = strToLower(inifile->getStringValue("COOP_TEMPLATE", "WildlifeOwner", ""));
        if(!wildlife.empty()) {
            if(wildlife != "coopwildlife") logError("Invalid co-op wildlife owner.");
            // DuneCity already reserves an independent, unselectable wildlife house.
            housename2house["coopwildlife"] = HOUSE_NATIVES;
        }
    }

    // find "player?" sections
    std::vector<std::string> playerSectionsOnMap;
    const int playerSectionLimit = coopContext ? MAX_CUSTOM_GAME_PLAYERS : getNumAvailableHouses();
    for(int i=1;i<=playerSectionLimit;i++) {
        std::string sectionname = "player" + std::to_string(i);
        if(inifile->hasSection(sectionname)) {
            playerSectionsOnMap.push_back(sectionname);
        }
    }

    // find unbounded houses
    std::vector<HOUSETYPE> unboundedHouses;

    for(int h=0;h<NUM_HOUSES;h++) {
        if(!isCustomGameHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
        bool bFound = false;
        for(const GameInitSettings::HouseInfo& houseInfo : houseInfoList) {
            if(houseInfo.houseID == (HOUSETYPE) h) {
                bFound = true;
                break;
            }
        }

        std::string houseName = getHouseNameByNumber((HOUSETYPE) h);
        if((bFound == false) && (inifile->hasSection(houseName) || (playerSectionsOnMap.empty() == false))) {
            unboundedHouses.push_back((HOUSETYPE) h);
        }
    }

    // init housename2house mapping with every house section marked as unused
    for(int i=0;i<NUM_HOUSES;i++) {
        if(!isCustomGameHouseAvailable(static_cast<HOUSETYPE>(i))) continue;
        std::string houseName = getHouseNameByNumber((HOUSETYPE) i);
        convertToLower(houseName);

        if(inifile->hasSection(houseName)) {
            housename2house[houseName] = HOUSE_UNUSED;
        }
    }

    // init housename2house mapping with every player section on map marked as unused
    for(const std::string& playSection : playerSectionsOnMap) {
        housename2house[playSection] = HOUSE_UNUSED;
    }

    // A campaign fixes the player's position before any computer can draw it. For a
    // named house, exchange sections so all units, roads, structures and credits follow.
    const auto& init = pGame->getGameInitSettings();
    const auto* cityMap = init.isDuneCityCampaign() ? DuneCityCampaign::mapFor(init.getFilename()) : nullptr;
    const bool razorMap = init.isRazorMissionsCampaign();
    const bool fixedStart = cityMap && cityMap->playerSection;
    if(fixedStart && !playerSectionsOnMap.empty()) {
        const auto player = std::find(playerSectionsOnMap.begin(), playerSectionsOnMap.end(), cityMap->playerSection);
        if(player == playerSectionsOnMap.end() || playerSectionsOnMap.size() <= HOUSE_ATREIDES)
            logError("Missing city campaign starting slot");
        std::iter_swap(player, playerSectionsOnMap.begin() + HOUSE_ATREIDES);
    }
    const auto mapTeam = [&](const std::string& section, int fallback) {
        const auto brain = strToLower(inifile->getStringValue(section, "Brain", ""));
        int team = 0;
        return brain.rfind("team", 0) == 0 && parseString(brain.substr(4), team) && team >= 1 && team < NUM_TEAMS
            ? team : fallback;
    };
    const int playerTeam = fixedStart ? mapTeam(cityMap->playerSection, 1) : 1;

    // Team-authored PlayerN maps (e.g. 2v2 with Brain=Team1/Team2 on opposite corners):
    // keep teammates together in the same map team group when the lobby team sizes match.
    std::map<int, std::vector<std::string>> teamPlayerBuckets;
    bool useTeamPlayerBuckets = false;
    if(!coopContext && !fixedStart && !playerSectionsOnMap.empty()
       && houseInfoList.size() == playerSectionsOnMap.size()) {
        bool anyNamedSection = false;
        for(int i = 0; i < NUM_HOUSES; ++i) {
            if(!isCustomGameHouseAvailable(static_cast<HOUSETYPE>(i))) continue;
            if(inifile->hasSection(getHouseNameByNumber(static_cast<HOUSETYPE>(i)))) {
                anyNamedSection = true;
                break;
            }
        }
        if(!anyNamedSection) {
            struct BrainGroup {
                std::string label;
                std::vector<std::string> sections;
            };
            std::vector<BrainGroup> mapGroups;
            bool allTeamBrains = true;
            for(const std::string& sec : playerSectionsOnMap) {
                const std::string brain = strToLower(inifile->getStringValue(sec, "Brain", ""));
                if(brain.rfind("team", 0) != 0) {
                    allTeamBrains = false;
                    break;
                }
                auto it = std::find_if(mapGroups.begin(), mapGroups.end(),
                    [&](const BrainGroup& g) { return g.label == brain; });
                if(it != mapGroups.end()) it->sections.push_back(sec);
                else mapGroups.push_back(BrainGroup{brain, {sec}});
            }
            const bool hasMultiPlayerTeam = std::any_of(mapGroups.begin(), mapGroups.end(),
                [](const BrainGroup& g) { return g.sections.size() >= 2; });
            if(allTeamBrains && mapGroups.size() >= 2 && hasMultiPlayerTeam) {
                std::vector<std::pair<int, size_t>> lobbyTeamCounts;
                for(const GameInitSettings::HouseInfo& hi : houseInfoList) {
                    auto it = std::find_if(lobbyTeamCounts.begin(), lobbyTeamCounts.end(),
                        [&](const auto& p) { return p.first == hi.team; });
                    if(it != lobbyTeamCounts.end()) ++it->second;
                    else lobbyTeamCounts.emplace_back(hi.team, 1);
                }
                std::vector<size_t> mapSizes, lobbySizes;
                for(const auto& g : mapGroups) mapSizes.push_back(g.sections.size());
                for(const auto& p : lobbyTeamCounts) lobbySizes.push_back(p.second);
                std::sort(mapSizes.begin(), mapSizes.end());
                std::sort(lobbySizes.begin(), lobbySizes.end());
                if(mapSizes == lobbySizes) {
                    std::vector<bool> usedGroup(mapGroups.size(), false);
                    for(const auto& [lobbyTeam, teamSize] : lobbyTeamCounts) {
                        std::vector<size_t> candidates;
                        for(size_t gi = 0; gi < mapGroups.size(); ++gi) {
                            if(!usedGroup[gi] && mapGroups[gi].sections.size() == teamSize)
                                candidates.push_back(gi);
                        }
                        const size_t pick = candidates[static_cast<size_t>(
                            pGame->randomGen.rand(0, static_cast<int>(candidates.size()) - 1))];
                        usedGroup[pick] = true;
                        teamPlayerBuckets[lobbyTeam] = mapGroups[pick].sections;
                    }
                    useTeamPlayerBuckets = true;
                }
            }
        }
    }

    // now set up all the houses
    resetHouseVisualHouseMapping();
    for(const GameInitSettings::HouseInfo& houseInfo : houseInfoList) {
        GameInitSettings::HouseInfo resolvedHouseInfo = houseInfo;
        HOUSETYPE houseID = houseInfo.houseID;

        if(houseInfo.houseID == HOUSE_INVALID) {
            // random house => select one unbound house
            if(unboundedHouses.empty()) {
                // skip this house
                continue;
            }
            int randomIndex = pGame->randomGen.rand(0, (int) unboundedHouses.size() - 1);
            houseID = unboundedHouses[randomIndex];
            unboundedHouses.erase(unboundedHouses.begin() + randomIndex);
            resolvedHouseInfo.houseID = houseID;
        }

        int colorOfHouse = houseInfo.colorOfHouse;
        if(!isValidHouseColorSlot(colorOfHouse)) {
            const int faction = coopContext ? coop::factionForHouse(*coopContext, houseID) : houseID;
            colorOfHouse = getDefaultHouseColorSlot(static_cast<HOUSETYPE>(faction));
        }
        resolvedHouseInfo.colorOfHouse = colorOfHouse;

        std::string houseName = getHouseNameByNumber(houseID);
        convertToLower(houseName);

        if(coopContext) {
            const int slot = coop::mapSlotForHouse(*coopContext, houseID);
            if(slot < 1 || pGame->house[houseID]) throw std::runtime_error("Invalid or duplicate co-op house slot.");
            houseName = "player" + std::to_string(slot);
            const auto section = std::find(playerSectionsOnMap.begin(), playerSectionsOnMap.end(), houseName);
            if(section == playerSectionsOnMap.end()) throw std::runtime_error("Missing co-op map player section.");
            playerSectionsOnMap.erase(section);
        } else if(fixedStart && !playerSectionsOnMap.empty()) {
            if(static_cast<size_t>(houseID) >= playerSectionsOnMap.size()) continue;
            houseName = playerSectionsOnMap[houseID];
        } else if(fixedStart && houseID == HOUSE_ATREIDES) {
            houseName = cityMap->playerSection;
        } else if(fixedStart && houseName == cityMap->playerSection) {
            if(!inifile->hasSection("Atreides")) continue;
            houseName = "atreides";
        } else if(inifile->hasSection(houseName) == false) {
            // select one of the Player sections
            if(useTeamPlayerBuckets) {
                auto& bucket = teamPlayerBuckets[resolvedHouseInfo.team];
                if(bucket.empty()) {
                    continue;
                }
                const int randomIndex = pGame->randomGen.rand(0, static_cast<int>(bucket.size()) - 1);
                houseName = bucket[randomIndex];
                bucket.erase(bucket.begin() + randomIndex);
                const auto flat = std::find(playerSectionsOnMap.begin(), playerSectionsOnMap.end(), houseName);
                if(flat != playerSectionsOnMap.end()) playerSectionsOnMap.erase(flat);
            } else {
                if(playerSectionsOnMap.empty()) {
                    // skip this house
                    continue;
                }

                int randomIndex = pGame->randomGen.rand(0, (int) playerSectionsOnMap.size() - 1);
                houseName = playerSectionsOnMap[randomIndex];
                playerSectionsOnMap.erase(playerSectionsOnMap.begin() + randomIndex);
            }
        }

        // Preserve map alliances and rivalries while making the player's team number 1.
        if((cityMap || razorMap) && houseID != init.getHouseID()) {
            const int team = mapTeam(houseName, resolvedHouseInfo.team);
            resolvedHouseInfo.team = team == playerTeam ? 1 : team == 1 ? playerTeam : team;
        }
        // Keep only fully resolved entries. A skipped Random entry used to remain
        // in houseInfoListSetup and could later bind local vision to the wrong slot.
        pGame->houseInfoListSetup.push_back(resolvedHouseInfo);
        setHouseVisualHouse(houseID, colorOfHouse);
        SDL_Log("INIMapLoader: player setup requestedHouse=%d resolvedHouse=%d requestedColor=%d resolvedColor=%d section=%s",
                static_cast<int>(houseInfo.houseID),
                static_cast<int>(houseID),
                houseInfo.colorOfHouse,
                colorOfHouse,
                houseName.c_str());

        housename2house[houseName] = houseID;

        int startingCredits = inifile->getIntValue(houseName,"Credits",DEFAULT_STARTINGCREDITS);
        if(coopContext && coopContext->alliedCapacity == 4) {
            const int slot = coop::mapSlotForHouse(*coopContext, houseID) - 1;
            if(slot >= 0 && coopContext->isAlliedSlot(slot))
                startingCredits = inifile->getIntValue("Player1", "Credits", DEFAULT_STARTINGCREDITS);
        }

        // The grace period follows the strongest enemy (loadObjectivesAndEvents).
        if((cityMap || razorMap) && houseID != init.getHouseID()) {
            std::string difficulty;
            for(const auto& info : resolvedHouseInfo.playerInfoList) {
                const auto* data = PlayerFactory::getByPlayerClass(info.playerClass);
                // A local model's reasoning level must never scale campaign credits.
                if(data != nullptr && !data->isLocalOnly() && !data->getDifficulty().empty()) { difficulty = data->getDifficulty(); break; }
            }
            const int permille = MissionObjectivePolicy::enemyStrengthPermille(*inifile.get(), difficulty);
            if(permille != 1000) {
                const int scaled = MissionObjectivePolicy::scaledCredits(startingCredits, permille);
                SDL_Log("DuneCity campaign: %s (%s) at strength %d per mille, credits %d -> %d",
                        houseName.c_str(), difficulty.c_str(), permille, startingCredits, scaled);
                startingCredits = scaled;
            }
            if(!difficulty.empty()) enemyStrengthPermille = std::max(enemyStrengthPermille, permille);
        }

        int maxUnits = 0;
        const int unitOverride = currentGame->getGameInitSettings().getGameOptions().maximumNumberOfUnitsOverride;
        const bool originalCampaignHouse = getQuantBotConfig().originalCampaignAI
            && std::any_of(resolvedHouseInfo.playerInfoList.begin(), resolvedHouseInfo.playerInfoList.end(),
                           [](const GameInitSettings::PlayerInfo& info) { return info.playerClass == "CampaignAIPlayer"; });
        if(OriginalCampaignPolicy::keepsAuthoredUnitCap(originalCampaignHouse, isScenarioGameType(pGame->gameType), unitOverride)) {
            // Dune II: every computer house keeps the MaxUnit its mission authored. The shipped
            // "unlimited" override would otherwise let it build without end (docs/original-campaign-ai.md).
            const int maxUnit = inifile->getIntValue(houseName, "MaxUnit", OriginalCampaignPolicy::defaultUnitCap);
            maxUnits = inifile->getIntValue(houseName, "MaxUnits", maxUnit);
        } else if(unitOverride >= 0) {
            maxUnits = unitOverride;
        } else {
            // Use map size defaults from ObjectData.ini
            const int mapsize = currentGameMap->getSizeX() * currentGameMap->getSizeY();
            int defaultMaxUnit;
            if (mapsize <= 1024) {
                defaultMaxUnit = currentGame->objectData.unitLimitSmallMap;
            } else if (mapsize < 4096) {
                defaultMaxUnit = currentGame->objectData.unitLimitMediumMap;
            } else if (mapsize < 16384) {
                defaultMaxUnit = currentGame->objectData.unitLimitLargeMap;
            } else {
                defaultMaxUnit = currentGame->objectData.unitLimitHugeMap;
            }
            int maxUnit = inifile->getIntValue(houseName,"MaxUnit",defaultMaxUnit);
            maxUnits = inifile->getIntValue(houseName,"MaxUnits",maxUnit);
        }

        // Only an explicit lobby setting imposes a harvester ceiling.
        const int maxHarvesters = currentGame->getGameInitSettings().getGameOptions().harvesterCeiling();

        int quota = inifile->getIntValue(houseName,"Quota",0);

        pGame->house[houseID] = std::make_unique<House>(houseID, startingCredits, maxUnits, maxHarvesters, resolvedHouseInfo.team, quota);
        House* pNewHouse = pGame->house[houseID].get();

        // The lobby chose this per row, and a Random row only learns which house it is here.
        // resolvedHouseInfo is the row that was actually bound, so the factor follows the row
        // rather than the house identity.
        pNewHouse->setSpiceIncomeMultiplier(resolvedHouseInfo.spiceIncomeMultiplier);

        // Mega Drive missions have houses nobody commands: their units only stand where the mission put them.
        if(razorMap && houseID != init.getHouseID()
           && strToLower(inifile->getStringValue(houseName, "Players", "")) == "none") continue;

        // add players
        for(const GameInitSettings::PlayerInfo& playerInfo : resolvedHouseInfo.playerInfoList) {
            const PlayerFactory::PlayerData* pPlayerData = PlayerFactory::getByPlayerClass(playerInfo.playerClass);
            if(pPlayerData == nullptr) {
                logWarning("Cannot load '" + playerInfo.playerClass + "', using default AI player!");
                pPlayerData = PlayerFactory::getByPlayerClass(DEFAULTAIPLAYERCLASS);
                if(pPlayerData == nullptr) {
                    logWarning("Cannot load default AI player!");
                    continue;
                }
            }

            auto pPlayer = pPlayerData->create(pNewHouse, playerInfo.playerName);

            // Only a real human player may become the local pair. Matching the local
            // name alone used to adopt an AI slot as pLocalHouse while leaving
            // pLocalPlayer null - an observed game names an AI slot after the
            // watching player, and the inconsistent pair crashed unit deployment.
            if( auto* pHuman = dynamic_cast<HumanPlayer*>(pPlayer.get());
                pHuman != nullptr
                && (!isNetworkGameType(pGame->getGameInitSettings().getGameType())
                    || playerInfo.playerName == pGame->getLocalPlayerName())) {
                pLocalHouse = pNewHouse;
                pLocalPlayer = pHuman;
            }

            pNewHouse->addPlayer(std::move(pPlayer));
        }
    }
}

/**
    This method loads the choam section of the INI file
*/
void INIMapLoader::loadChoam()
{
    const bool strictChoam = inifile->getBoolValue("BASIC", "StrictChoam", false);
    const auto addMissingCityStock = [this, strictChoam]() {
        if(strictChoam
           || !pGame->isCitySimEnabled()
           || !pGame->getGameInitSettings().getGameOptions().allUnitsForAllHouses) return;
        // An authored quantity (including sold out) is kept. Newly offered products
        // start with one unit and use the ordinary CHOAM price/restock cycle.
        for(const int unit : DuneCity::AllUnitsRules::kUnits) {
            for(const auto& house : pGame->house) {
                if(house && pGame->objectData.data[unit][house->getHouseID()].enabled
                   && house->getChoam().getNumAvailable(unit) == INVALID)
                    house->getChoam().addItem(unit, 1);
            }
        }
    };
    if(!inifile->hasSection("CHOAM")) {
        addMissingCityStock();
        return;
    }
    const bool familyContent = ModManager::instance().isTornieFamilyContentActive();
    const bool customUnitsEnabled = ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled();

    for(const INIFile::Key& key : inifile->getSection("CHOAM")) {
        Uint32 unitID = getItemIDByName(key.getKeyName());
        if((unitID == ItemID_Invalid) || !isUnit(unitID)) {
            logWarning(key.getLineNumber(), "Invalid unit string: '" + key.getKeyName() + "'");
            continue;
        }
        if((unitID >= Unit_Troopers5 && !ModManager::instance().supportsItem(unitID))
           || (familyContent && !customUnitsEnabled && isTornieExclusiveItem(unitID))) continue;

        int num = key.getIntValue(-2);
        if(num == -2) {
            logWarning(key.getLineNumber(), "Invalid choam number!");
            continue;

        }

        if(num == -1) {
            num = 0;
        }

        for(int i=0;i<NUM_HOUSES;i++) {
            if(pGame->house[i] != nullptr) {
                pGame->house[i]->getChoam().addItem(unitID, num);
            }
        }
    }
    addMissingCityStock();

}

namespace {
/// Health in a map file is in 256ths. Full Version starts some of its units and buildings above their full health, up to
/// ten times.
int maxAuthoredHealth() {
    return ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion ? 2560 : 256;
}
}

/**
    This method loads the units specified by the [Units] section.
*/
void INIMapLoader::loadUnits()
{
    if(!inifile->hasSection("UNITS")) {
        return;
    }

    const bool neutralContent = isTornieContentActive()
        && !ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled();
    const auto& coopContext = pGame->getCoopCampaignContext();
    for(const INIFile::Key& key : inifile->getSection("UNITS")) {
        if(key.getKeyName().find("ID") == 0) {
            std::string HouseStr, UnitStr, health, PosStr, rotation, mode;
            splitString(key.getStringValue(), HouseStr, UnitStr, health, PosStr, rotation, mode);

            int houseID = getHouseID(HouseStr);
            const bool wildlife = coopContext && coopContext->followsOriginalCampaign()
                && strToLower(HouseStr) == "coopwildlife";
            if(wildlife && strToLower(UnitStr) != "sandworm")
                logError(key.getLineNumber(), "Invalid independent co-op wildlife unit.");
            if(houseID == HOUSE_UNUSED) {
                // skip unit for unused house
                continue;
            } else if(houseID == HOUSE_INVALID) {
                logWarning(key.getLineNumber(), "Invalid house string for '" + UnitStr + "': '" + HouseStr + "'!");
                continue;
            }
            const bool guestCopy = coopContext && coopContext->followsOriginalCampaign()
                && houseID != coopContext->slots[0].house
                && std::any_of(coopContext->slots.begin(), coopContext->slots.end(), [&](const coop::Slot& slot) {
                    return slot.allied && slot.active() && slot.house == houseID;
                }) && key.getKeyName().rfind("IDCOOP", 0) == 0;

            int pos;
            if(!parseString(PosStr, pos) || (pos < 0)) {
                if(guestCopy || wildlife) logError(key.getLineNumber(), "Invalid required co-op unit position.");
                logWarning(key.getLineNumber(), "Invalid position string for '" + UnitStr + "': '" + PosStr + "'!");
                continue;
            }

            int angle;
            if(!parseString(rotation, angle) || (angle < 0) || (angle > 255)) {
                logWarning(key.getLineNumber(), "Invalid rotation string: '" + rotation + "'!");
                angle = 64;
            }
            angle = (angle+16)/32;
            angle = ((NUM_ANGLES - angle) + 2) % NUM_ANGLES;


            int Num2Place = 1;
            int itemID = getItemIDByName(UnitStr);
            if((itemID == ItemID_Invalid) || !isUnit(itemID)) {
                if(guestCopy || wildlife) logError(key.getLineNumber(), "Invalid required co-op unit type.");
                logWarning(key.getLineNumber(), "Invalid unit string: '" + UnitStr + "'!");
                continue;
            }

            if(neutralContent) {
                itemID = neutralVanillaMapItem(itemID);
            }

            if(!ModManager::instance().supportsItem(itemID)) {
                continue;
            }

            if(itemID == Unit_Infantry5) {
                itemID = Unit_Soldier;
                Num2Place = 5;
            } else if(itemID == Unit_Troopers5) {
                itemID = Unit_Trooper;
                Num2Place = 5;
            } else if(itemID == Unit_Infantry) {
                Num2Place = pGame->menPerOrder(itemID);
                itemID = pGame->fieldedItem(itemID);
            } else if(itemID == Unit_Troopers) {
                Num2Place = pGame->menPerOrder(itemID);
                itemID = pGame->fieldedItem(itemID);
            } else if(itemID == Unit_Special) {
                itemID = chooseSpecialVehicle(pGame, houseID);
                if(itemID == ItemID_Invalid) {
                    if(guestCopy) logError(key.getLineNumber(), "No enabled Special unit for the co-op guest.");
                    continue;
                }
            }

            if(neutralContent) {
                itemID = neutralVanillaMapItem(itemID);
            }

            if(!ModManager::instance().supportsItem(itemID)) {
                continue;
            }
            if(guestCopy) {
                itemID = resolveCoopGuestUnit(pGame, houseID, itemID);
                if(itemID == ItemID_Invalid)
                    logError(key.getLineNumber(), "No compatible unit for the co-op guest: '" + UnitStr + "'.");
            }

            // Editor-placed Chemical Carryalls are valid for every faction;
            // production availability remains controlled separately by the builder rules.
            const bool editorPlacedChemicalCarryall =
                itemID == Unit_ChemicalCarryall && isTornieContentActive();
            if(!pGame->objectData.data[itemID][House::factionForRuntimeHouse(houseID)].enabled && !editorPlacedChemicalCarryall) {
                if(guestCopy || wildlife) logError(key.getLineNumber(), "Required co-op unit is disabled.");
                continue;
            }

            int iHealth;
            if(!parseString(health, iHealth) || (iHealth < 0) || (iHealth > maxAuthoredHealth())) {
                logWarning(key.getLineNumber(), "Invalid health string: '" + health + "'!");
                iHealth = 256;
            }

            const FixPoint percentHealth = std::min(FixPoint(iHealth) / 256, FixPoint(1));

            ATTACKMODE attackmode = getAttackModeByName(mode);
            if(attackmode == ATTACKMODE_INVALID) {
                logWarning(key.getLineNumber(), "Invalid attackmode string: '" + mode + "'!");
                attackmode = AREAGUARD;
            }

            // A worm's house string only decides whether it is placed (unused houses still
            // drop it); the worm itself belongs to the Natives house, and naming a house that
            // has no other units must not conjure up an empty anonymous house for it.
            House* placer = itemID == Unit_Sandworm ? pGame->getOrCreateNativesHouse() : getOrCreateHouse(houseID);
            for(int i = 0; i < Num2Place; i++) {
                UnitBase* newUnit = placer->placeUnit(itemID, getXPos(pos), getYPos(pos), true);
                if(newUnit == nullptr) {
                    if(guestCopy || wildlife)
                        logError(key.getLineNumber(), "Cannot place required co-op unit '" + UnitStr + "' at " + std::to_string(pos));
                    logWarning(key.getLineNumber(), "Invalid or occupied position for '" + UnitStr + "': '" + std::to_string(pos) + "'!");
                    continue;
                } else {
                    newUnit->setHealth((newUnit->getMaxHealth() * percentHealth));
                    if(iHealth > 256) newUnit->multiplyHealth(FixPoint(iHealth) / 256);
                    newUnit->doSetAttackMode(attackmode);
                    newUnit->setAngle(angle);

                    TankBase* pTankBase = dynamic_cast<TankBase*>(newUnit);
                    if(pTankBase != nullptr) {
                        pTankBase->setTurretAngle(angle);
                    }
                }
            }
        } else {
            logWarning(key.getLineNumber(), "Invalid unit key: '" + key.getKeyName() + "'!");
            continue;
        }
    }
}

/**
    This method loads the structures specified by the [Structures] section.
*/
void INIMapLoader::loadStructures()
{
    if(!inifile->hasSection("STRUCTURES")) {
        return;
    }

    const bool neutralContent = isTornieContentActive()
        && !ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled();

    // ---- Airport footprints ----
    // Stefan, 2026-11-23: "make an airport 4x4 squares not 3x3". Maps written before that give
    // every Airport the room of a 3x3 building, and on many of them a fourth row or column would
    // land on a neighbour, a pre-placed unit or the map edge. The map files stay as they are;
    // every Airport line is decided here, before any structure is placed, the same way on every
    // machine:
    //   1. Count, per tile, the structure lines whose footprint covers it. An Airport line counts
    //      as the 3x3 at its file position, every other line as getStructureSize() of its item.
    //      Road lines are noted apart; concrete is a foundation and counts as free ground.
    //   2. In file order, each Airport tries the 4x4 footprints that contain that 3x3: growing
    //      east and south, west and south, east and north, west and north. It takes the first
    //      that lies inside the map and none of whose tiles another structure line or an earlier
    //      Airport's chosen footprint covers, or holds a ground object (the units, which are
    //      loaded before the structures) or a city zone. Its choice is counted for later Airports.
    //   3. Step 2 runs twice: first for a footprint that also leaves every road line of the map
    //      alone, and only if there is none for one that takes road tiles, as any building placed
    //      on a road does. Those road lines are then skipped (airportTookRoad).
    //   4. An Airport with no such footprint stays compact: 3x3 at its file position.
    struct AirportFootprint { int fileX, fileY, x, y; bool compact; };
    std::map<int, AirportFootprint> airportFootprints;      // by line number in the map file
    const int mapSizeX = currentGameMap->getSizeX();
    const int mapSizeY = currentGameMap->getSizeY();
    std::vector<char> airportTookRoad(static_cast<size_t>(mapSizeX) * mapSizeY, 0);    // road tiles under a grown Airport
    {
        // Reads a [STRUCTURES] line the way the placement loop below does, without logging:
        // true, with the item and its top-left tile, for a line that loop tries to place as a
        // wall, a road or a structure. Concrete is left out.
        const auto readStructureLine = [&](const INIFile::Key& key, int& itemID, int& x, int& y) {
            const std::string keyName = key.getKeyName();
            const bool gen = keyName.compare(0,3,"GEN") == 0;
            if(!gen && keyName.compare(0,2,"ID") != 0) return false;
            std::string HouseStr, BuildingStr, health, PosStr;
            if(gen) {
                PosStr = keyName.substr(3);
                splitString(key.getStringValue(), HouseStr, BuildingStr);
            } else {
                splitString(key.getStringValue(), HouseStr, BuildingStr, health, PosStr);
            }
            int pos;
            if(!parseString(PosStr, pos) || (pos < 0)) return false;
            const int houseID = getHouseID(HouseStr);
            if(houseID == HOUSE_UNUSED || houseID == HOUSE_INVALID) return false;
            if(gen) {
                if(BuildingStr == "Wall") itemID = Structure_Wall;
                else if(BuildingStr == "Road") itemID = Structure_Road;
                else return false;
            } else {
                itemID = getItemIDByName(BuildingStr);
                if((itemID == ItemID_Invalid) || !isStructure(itemID)) return false;
                if(neutralContent) itemID = neutralVanillaMapItem(itemID);
                if(!ModManager::instance().supportsItem(itemID)) return false;
                if(itemID == Structure_Slab1 || itemID == Structure_Slab4) return false;
            }
            if(itemID == 0 || !pGame->objectData.data[itemID][House::factionForRuntimeHouse(houseID)].enabled) return false;
            x = getXPos(pos);
            y = getYPos(pos);
            return true;
        };

        std::vector<int> claims(airportTookRoad.size(), 0);
        std::vector<char> roadLine(airportTookRoad.size(), 0);
        const auto claim = [&](int x, int y, const Coord& size, int delta) {
            for(int j = y; j < y + size.y; ++j)
                for(int i = x; i < x + size.x; ++i)
                    if(currentGameMap->tileExists(i, j)) claims[j * mapSizeX + i] += delta;
        };

        std::vector<int> airportLines;
        for(const INIFile::Key& key : inifile->getSection("STRUCTURES")) {
            int itemID = ItemID_Invalid, x = 0, y = 0;
            if(!readStructureLine(key, itemID, x, y)) continue;
            if(itemID == Structure_Road) {
                if(currentGameMap->tileExists(x, y)) roadLine[y * mapSizeX + x] = 1;
            } else if(itemID == Structure_Airport) {
                claim(x, y, Coord(3, 3), 1);
                airportFootprints[key.getLineNumber()] = AirportFootprint{x, y, x, y, true};
                airportLines.push_back(key.getLineNumber());
            } else {
                claim(x, y, getStructureSize(itemID), 1);
            }
        }

        const Coord fullSize = getStructureSize(Structure_Airport);
        for(const int line : airportLines) {
            AirportFootprint& airport = airportFootprints[line];
            claim(airport.fileX, airport.fileY, Coord(3, 3), -1);     // its own 3x3 never blocks it
            for(const bool keepRoads : {true, false}) {
                for(const Coord shift : {Coord(0, 0), Coord(-1, 0), Coord(0, -1), Coord(-1, -1)}) {
                    const int x = airport.fileX + shift.x;
                    const int y = airport.fileY + shift.y;
                    bool fits = x >= 0 && y >= 0 && x + fullSize.x <= mapSizeX && y + fullSize.y <= mapSizeY;
                    for(int j = y; fits && j < y + fullSize.y; ++j) {
                        for(int i = x; fits && i < x + fullSize.x; ++i) {
                            const Tile* pTile = currentGameMap->getTile(i, j);
                            fits = claims[j * mapSizeX + i] == 0 && !(keepRoads && roadLine[j * mapSizeX + i])
                                && !pTile->hasAGroundObject() && !pTile->hasCityZone();
                        }
                    }
                    if(fits) {
                        airport.x = x;
                        airport.y = y;
                        airport.compact = false;
                        break;
                    }
                }
                if(!airport.compact) break;
            }
            claim(airport.x, airport.y, airport.compact ? Coord(3, 3) : fullSize, 1);
            if(!airport.compact) {
                // Only the added row and column: a road line under the file's own 3x3 is the
                // map's business and loads as it always did.
                for(int j = airport.y; j < airport.y + fullSize.y; ++j) {
                    for(int i = airport.x; i < airport.x + fullSize.x; ++i) {
                        const bool own = i >= airport.fileX && i < airport.fileX + 3 && j >= airport.fileY && j < airport.fileY + 3;
                        if(!own && roadLine[j * mapSizeX + i]) airportTookRoad[j * mapSizeX + i] = 1;
                    }
                }
            }
        }
    }

    for(const INIFile::Key& key : inifile->getSection("STRUCTURES")) {
        std::string tmpkey = key.getKeyName();
        std::string tmp = key.getStringValue();

        if(tmpkey.compare(0,3,"GEN") == 0) {
            // Gen Object/Structure
            std::string PosStr = tmpkey.substr(3,tmpkey.size()-3);
            int pos;
            if(!parseString(PosStr, pos) || (pos < 0)) {
                logWarning(key.getLineNumber(), "Invalid position string: '" + PosStr + "'!");
                continue;
            }

            std::string HouseStr, BuildingStr;
            splitString(tmp, HouseStr, BuildingStr);

            int houseID = getHouseID(HouseStr);
            if(houseID == HOUSE_UNUSED) {
                // skip structure for unused house
                continue;
            } else if(houseID == HOUSE_INVALID) {
                logWarning(key.getLineNumber(), "Invalid house string for '" + BuildingStr + "': '" + HouseStr + "'!");
                continue;
            }

            const int faction = House::factionForRuntimeHouse(houseID);
            if(BuildingStr == "Concrete"
               && (pGame->objectData.data[Structure_Slab1][faction].enabled
                   || pGame->objectData.data[Structure_Slab4][faction].enabled)) {
                getOrCreateHouse(houseID)->placeStructure(NONE_ID, Structure_Slab1, getXPos(pos), getYPos(pos), true);
            } else if(BuildingStr == "Wall" && pGame->objectData.data[Structure_Wall][faction].enabled) {
                if(getOrCreateHouse(houseID)->placeStructure(NONE_ID, Structure_Wall, getXPos(pos), getYPos(pos), true) == nullptr) {
                    logWarning(key.getLineNumber(), "Invalid or occupied position for '" + BuildingStr + "': '" + PosStr + "'!");
                    continue;
                }
            } else if(BuildingStr == "Road" && pGame->objectData.data[Structure_Road][faction].enabled) {
                // A road under the row or column an Airport grew by ("Airport footprints" above)
                // is not laid: the Airport stands there, or will once its line is reached. The
                // house is still created here, in the order it always was.
                House* roadOwner = getOrCreateHouse(houseID);
                const bool underAirport = currentGameMap->tileExists(getXPos(pos), getYPos(pos))
                    && airportTookRoad[getYPos(pos) * mapSizeX + getXPos(pos)];
                if(!underAirport) roadOwner->placeStructure(NONE_ID, Structure_Road, getXPos(pos), getYPos(pos), true);
            } else if((BuildingStr != "Concrete") && (BuildingStr != "Wall") && (BuildingStr != "Road")) {
                logWarning(key.getLineNumber(), "Invalid building string: '" + BuildingStr + "'!");
                continue;
            }
        } else if(tmpkey.compare(0,2,"ID") == 0) {
            // other structure
            std::string HouseStr, BuildingStr, health, PosStr;
            splitString(tmp, HouseStr, BuildingStr, health, PosStr);

            int pos;
            if(!parseString(PosStr, pos) || (pos < 0)) {
                logWarning(key.getLineNumber(), "Invalid position string for '" + BuildingStr + "': '" + PosStr + "'!");
                continue;
            }

            int houseID = getHouseID(HouseStr);
            if(houseID == HOUSE_UNUSED) {
                // skip structure for unused house
                continue;
            } else if(houseID == HOUSE_INVALID) {
                logWarning(key.getLineNumber(), "Invalid house string for '" + BuildingStr + "': '" + HouseStr + "'!");
                continue;
            }

            int iHealth;
            if(!parseString(health, iHealth) || (iHealth < 0) || (iHealth > maxAuthoredHealth())) {
                logWarning(key.getLineNumber(), "Invalid health string: '" + health + "'!");
                iHealth = 256;
            }
            const FixPoint percentHealth = std::min(FixPoint(iHealth) / 256, FixPoint(1));

            int itemID = getItemIDByName(BuildingStr);

            if((itemID == ItemID_Invalid) || !isStructure(itemID)) {
                logWarning(key.getLineNumber(), "Invalid building string: '" + BuildingStr + "'!");
                continue;
            }

            if(neutralContent) {
                itemID = neutralVanillaMapItem(itemID);
            }

            if(!ModManager::instance().supportsItem(itemID)) {
                continue;
            }

            const int faction = House::factionForRuntimeHouse(houseID);
            if (itemID != 0 && pGame->objectData.data[itemID][faction].enabled) {
                House* placer = getOrCreateHouse(houseID);
                ObjectBase* newStructure = nullptr;
                if(itemID == Structure_Airport) {
                    // "Airport footprints" above: 4x4 where the map has the room, else compact.
                    const auto chosen = airportFootprints.find(key.getLineNumber());
                    const bool full = chosen != airportFootprints.end() && !chosen->second.compact;
                    if(full) {
                        newStructure = placer->placeStructure(NONE_ID, itemID, chosen->second.x, chosen->second.y, true);
                    }
                    if(newStructure == nullptr) {
                        // Also the way out if the game refuses a chosen 4x4 site after all: the
                        // map keeps its Airport, at the size it was written for.
                        Airport::CompactPlacement compactAirport;
                        newStructure = placer->placeStructure(NONE_ID, itemID, getXPos(pos), getYPos(pos), true);
                    }
                    // One line per Airport line, for the map checks.
                    const auto* placed = dynamic_cast<const Airport*>(newStructure);
                    SDL_Log("AIRPORT_FOOTPRINT: map=%s line=%d file=(%d,%d) chosen=(%d,%d) chosen_size=%s placed=(%d,%d) placed_size=%dx%d",
                            mapname.c_str(), key.getLineNumber(), getXPos(pos), getYPos(pos),
                            full ? chosen->second.x : getXPos(pos), full ? chosen->second.y : getYPos(pos),
                            full ? "4x4" : "3x3",
                            placed ? placed->getLocation().x : -1, placed ? placed->getLocation().y : -1,
                            placed ? placed->getStructureSizeX() : 0, placed ? placed->getStructureSizeY() : 0);
                } else {
                    newStructure = placer->placeStructure(NONE_ID, itemID, getXPos(pos), getYPos(pos), true);
                }
                if(newStructure == nullptr) {
                    logWarning(key.getLineNumber(), "Invalid or occupied position for '" + BuildingStr + "': '" + PosStr + "'!");
                    continue;
                } else {
                    newStructure->setHealth(newStructure->getMaxHealth() * percentHealth);
                    if(iHealth > 256) newStructure->multiplyHealth(FixPoint(iHealth) / 256);
                    if(auto* trap = dynamic_cast<WindTrap*>(newStructure);
                       trap && isTornieContentActive()
                            && WindTrap::supportsPowerUpgrade(static_cast<HOUSETYPE>(trap->getTechnologyHouseID()))
                            && inifile->getBoolValue("WINDTRAPUPGRADES", tmpkey, false)) {
                        trap->inheritPowerUpgrade(true);
                    }
                    // Optional fifth field: a pre-developed zone (INIMap/ZoneStartLevel.h).
                    // Entries without it keep the empty lot every older map relies on.
                    const int startLevel = ZoneStartLevel::parse(tmp);
                    if(startLevel >= 0) {
                        if(auto* zone = dynamic_cast<ZoneStructure*>(newStructure)) zone->setStartingLevel(startLevel);
                        else logWarning(key.getLineNumber(), "Zone level given for non-zone '" + BuildingStr + "' ignored");
                    }
                }
            }
        } else {
            logWarning(key.getLineNumber(), "Invalid structure key: '" + tmpkey + "'!");
            continue;
        }
    }

    if(inifile->hasSection("PLANNED_STRUCTURES")) {
        for(const INIFile::Key& key : inifile->getSection("PLANNED_STRUCTURES")) {
            std::string HouseStr, BuildingStr, PosStr;
            splitString(key.getStringValue(), HouseStr, BuildingStr, PosStr);
            int pos = -1;
            if(!parseString(PosStr, pos) || pos < 0) continue;
            const int houseID = getHouseID(HouseStr);
            if(houseID == HOUSE_UNUSED || houseID == HOUSE_INVALID) continue;
            const int itemID = getItemIDByName(BuildingStr);
            if(itemID == ItemID_Invalid || !isStructure(itemID)) continue;
            House* house = getOrCreateHouse(houseID);
            if(house == nullptr) continue;
            const Coord loc(getXPos(pos), getYPos(pos));
            for(const auto& player : house->getPlayerList()) {
                if(auto* razorAI = dynamic_cast<RazorAIPlayer*>(player.get())) {
                    razorAI->addPlannedStructure(itemID, loc);
                }
            }
        }
    }
}

void INIMapLoader::loadExtraCoopForces() {
    const auto& context = pGame->getCoopCampaignContext();
    if(!context || (!context->extraEnemyForces && !context->extraHardEnemyForces)) return;
    for(std::size_t slot = 2; slot < context->enemyPresent.size() + 2; ++slot) {
        if(!context->enemyPresent[slot - 2]) continue;
        const auto& binding = context->slots[slot];
        auto* house = pGame->getHouse(binding.house);
        if(!house) continue;
        std::vector<Coord> anchors;
        for(const auto* structure : structureList)
            if(structure->getOwner() == house) anchors.push_back(structure->getLocation());
        for(const auto* unit : unitList)
            if(unit->getOwner() == house) anchors.push_back(unit->getLocation());
        if(anchors.empty()) {
            const auto host = pGame->getHouse(context->slots[0].house)->getCenterOfMainBase();
            anchors.emplace_back(host.x < currentGameMap->getSizeX()/2 ? currentGameMap->getSizeX()-2 : 1,
                                 host.y < currentGameMap->getSizeY()/2 ? currentGameMap->getSizeY()-2 : 1);
        }
        std::array<int, 6> pool{};
        int poolSize = 0;
        for(const int item : {Unit_Trooper, Unit_Quad, Unit_Tank, Unit_SiegeTank, Unit_Launcher, Unit_Soldier}) {
            const auto& data = pGame->objectData.data[item][binding.faction];
            if(data.enabled && data.techLevel <= pGame->techLevel) pool[poolSize++] = item;
        }
        if(poolSize == 0) throw std::runtime_error("No technology-appropriate co-op enemy unit.");
        const int count = (context->extraEnemyForces ? 5 : 0) + (context->extraHardEnemyForces ? 10 : 0);
        for(int index = 0; index < count; ++index) {
            auto* unit = house->createUnit(pool[index % poolSize], true);
            if(!unit) throw std::runtime_error("Cannot create extra co-op enemy unit.");
            bool placed = false;
            const auto origin = anchors[index % anchors.size()];
            const int maxRadius = std::max(currentGameMap->getSizeX(), currentGameMap->getSizeY());
            for(int radius = 1; radius < maxRadius && !placed; ++radius)
                for(int y = origin.y-radius; y <= origin.y+radius && !placed; ++y)
                    for(int x = origin.x-radius; x <= origin.x+radius && !placed; ++x) {
                        if(std::max(std::abs(x-origin.x), std::abs(y-origin.y)) != radius
                           || !currentGameMap->tileExists(x, y)) continue;
                        const auto* tile = currentGameMap->getTile(x, y);
                        if(tile->hasAGroundObject() || !unit->canPass(x, y)) continue;
                        unit->deployAtMapStart(Coord(x, y));
                        unit->doSetAttackMode(AREAGUARD);
                        placed = true;
                    }
            if(!placed) throw std::runtime_error("No free tile for extra co-op enemy unit.");
        }
    }
}

/**
    This method loads the reinforcements from the [REINFORCEMENTS] section.
*/
void INIMapLoader::loadReinforcements()
{
    if(!inifile->hasSection("REINFORCEMENTS")) {
        return;
    }

    const bool neutralContent = isTornieContentActive()
        && !ModManager::instance().isTornieCustomUnitsAndBuildingsEnabled();
    for(const INIFile::Key& key : inifile->getSection("REINFORCEMENTS")) {
        std::string strHouseName;
        std::string strUnitName;
        std::string strDropLocation;
        std::string strTime;
        std::string strPlus;

        if(splitString(key.getStringValue(), strHouseName, strUnitName, strDropLocation, strTime) == false) {
            if(splitString(key.getStringValue(), strHouseName, strUnitName, strDropLocation, strTime, strPlus) == false) {
                logWarning(key.getLineNumber(), "Invalid reinforcement string: " + key.getKeyName() + " = " + key.getStringValue());
                continue;
            }
        }

        int houseID = getHouseID(strHouseName);
        if(houseID == HOUSE_UNUSED) {
            // skip reinforcement for unused house
            continue;
        } else if(houseID == HOUSE_INVALID) {
            logWarning(key.getLineNumber(), "Invalid house string: '" + strHouseName + "'!");
            continue;
        }

        int Num2Drop = 1;
        Uint32 itemID = getItemIDByName(strUnitName);
        if((itemID == ItemID_Invalid) || !isUnit(itemID)) {
            logWarning(key.getLineNumber(), "Invalid unit string: '" + strUnitName + "'!");
            continue;
        }

        if(neutralContent) {
            itemID = neutralVanillaMapItem(itemID);
        }

        if(!ModManager::instance().supportsItem(static_cast<int>(itemID))) {
            continue;
        }

        if(itemID == Unit_Infantry5) {
            itemID = Unit_Soldier;
            Num2Drop = 5;
        } else if(itemID == Unit_Troopers5) {
            itemID = Unit_Trooper;
            Num2Drop = 5;
        } else if(itemID == Unit_Infantry) {
            Num2Drop = pGame->menPerOrder(itemID);
            itemID = pGame->fieldedItem(itemID);
        } else if(itemID == Unit_Troopers) {
            Num2Drop = pGame->menPerOrder(itemID);
            itemID = pGame->fieldedItem(itemID);
        }

        const auto& context = pGame->getCoopCampaignContext();
        const bool hostDelivery = context && houseID == context->slots[0].house;
        if(!pGame->objectData.data[itemID][House::factionForRuntimeHouse(houseID)].enabled && !hostDelivery) {
            continue;
        }

        DropLocation dropLocation = getDropLocationByName(strDropLocation);
        if(dropLocation == Drop_Invalid) {
            logWarning(key.getLineNumber(), "Invalid drop location string: '" + strDropLocation + "'!");
            dropLocation = Drop_Homebase;
        }

        Uint32 droptime;
        if(!parseString(strTime, droptime)) {
            logWarning(key.getLineNumber(), "Invalid drop time string: '" + strTime + "'!");
            continue;
        }
        Uint32 dropCycle = MILLI2CYCLES(droptime * 60 * 1000);

        bool bRepeat = (strTime.rfind('+') == (strTime.length() - 1)) || (strPlus == "+");

        const auto addDelivery = [&](int recipient, Uint32 unit) {
            for(int i=0;i<Num2Drop;i++) {
                bool inserted = false;
                for(const auto& trigger : pGame->getTriggerManager().getTriggers()) {
                    auto* reinforcement = dynamic_cast<ReinforcementTrigger*>(trigger.get());
                    if(reinforcement && reinforcement->getCycleNumber() == dropCycle
                       && reinforcement->getHouseID() == recipient
                       && reinforcement->isRepeat() == bRepeat
                       && reinforcement->getDropLocation() == dropLocation) {
                        reinforcement->addUnit(unit);
                        inserted = true;
                        break;
                    }
                }
                if(!inserted) {
                    getOrCreateHouse(recipient);
                    pGame->getTriggerManager().addTrigger(std::make_unique<ReinforcementTrigger>(
                        recipient, unit, dropLocation, bRepeat, dropCycle));
                }
            }
        };
        if(pGame->objectData.data[itemID][House::factionForRuntimeHouse(houseID)].enabled)
            addDelivery(houseID, itemID);
        if(hostDelivery) {
            for(const int index : context->alliedSlots()) {
                if(index == 0 || !context->slots[index].active()) continue;
                const int guest = context->slots[index].house;
                const int adapted = resolveCoopGuestUnit(pGame, guest, itemID);
                if(adapted != ItemID_Invalid) addDelivery(guest, adapted);
            }
        }
    }
}

/**
    This method loads the AI teams from the [TEAMS] section.
*/
void INIMapLoader::loadAITeams()
{
    if(!inifile->hasSection("TEAMS")) {
        return;
    }

    for(const INIFile::Key& key : inifile->getSection("TEAMS")) {
        std::string strHouseName;
        std::string strAITeamBehavior;
        std::string strAITeamType;
        std::string strMinUnits;
        std::string strMaxUnits;

        if(splitString(key.getStringValue(), strHouseName, strAITeamBehavior, strAITeamType, strMinUnits, strMaxUnits) == false) {
            logWarning(key.getLineNumber(), "Invalid teams string: " + key.getKeyName() + " = " + key.getStringValue());
            continue;
        }

        int houseID = getHouseID(strHouseName);
        if(houseID == HOUSE_UNUSED) {
            // skip reinforcement for unused house
            continue;
        } else if(houseID == HOUSE_INVALID) {
            logWarning(key.getLineNumber(), "Invalid house string: '" + strHouseName + "'!");
            continue;
        }

        AITeamBehavior aiTeamBehavior = getAITeamBehaviorByName(strAITeamBehavior);
        if(aiTeamBehavior == AITeamBehavior_Invalid) {
            logWarning(key.getLineNumber(), "Invalid team behavior string: '" + strAITeamBehavior + "'!");
            aiTeamBehavior = AITeamBehavior_Normal;
        }

        AITeamType aiTeamType = getAITeamTypeByName(strAITeamType);
        if(aiTeamType == AITeamType_Invalid) {
            logWarning(key.getLineNumber(), "Invalid team type string: '" + strAITeamType + "'!");
            aiTeamType = AITeamType_Foot;
        }

        int minUnits;
        if(!parseString(strMinUnits, minUnits)) {
            logWarning(key.getLineNumber(), "Invalid min units string: '" + strMinUnits + "'!");
            continue;
        }

        int maxUnits;
        if(!parseString(strMaxUnits, maxUnits)) {
            logWarning(key.getLineNumber(), "Invalid max units string: '" + strMaxUnits + "'!");
            continue;
        }

        getOrCreateHouse(houseID)->addAITeam(aiTeamBehavior, aiTeamType, minUnits, maxUnits);
    }
}

/**
    This method sets up the view specified by "TacticalPos" in the [BASIC] section.
*/
void INIMapLoader::loadView()
{
    if(inifile->hasKey("BASIC", "TacticalPos")) {
        int tacticalPosInt = inifile->getIntValue("BASIC","TacticalPos",-10000) + 64*5 + 7;
        Coord tacticalPos(getXPos(tacticalPosInt), getYPos(tacticalPosInt));

        if(tacticalPos.x < 0 || tacticalPos.x >= sizeX || tacticalPos.y < 0 || tacticalPos.y >= sizeY) {
            logWarning(inifile->getKey("BASIC", "TacticalPos")->getLineNumber(), "Invalid TacticalPos: '" + std::to_string(tacticalPosInt) + "'!");
            pGame->setupView();
        } else {
            screenborder->setNewScreenCenter(tacticalPos*TILESIZE);
        }
    } else {
        pGame->setupView();
    }
}

/**
    This method returns the house object of the specified house id. If it does not already exist a new AI Player is created and returned.
    \param houseID the house to return or create
    \return the house specified by house
*/
House* INIMapLoader::getOrCreateHouse(int houseID) {
    if(pGame->house[houseID]) {
        return pGame->house[houseID].get();
    } else {
        Uint8 team = 0;
        if(isScenarioGameType(pGame->gameType)) {
            // in campaign all "other" units are in the same team as the AI
            team = 2;
        }

        // Use map size defaults from ObjectData.ini
        const int mapsize = currentGameMap->getSizeX() * currentGameMap->getSizeY();

        int maxUnits = 0;
        if(currentGame->getGameInitSettings().getGameOptions().maximumNumberOfUnitsOverride >= 0) {
            maxUnits = currentGame->getGameInitSettings().getGameOptions().maximumNumberOfUnitsOverride;
        } else {
            if (mapsize <= 1024) {
                maxUnits = currentGame->objectData.unitLimitSmallMap;
            } else if (mapsize < 4096) {
                maxUnits = currentGame->objectData.unitLimitMediumMap;
            } else if (mapsize < 16384) {
                maxUnits = currentGame->objectData.unitLimitLargeMap;
            } else {
                maxUnits = currentGame->objectData.unitLimitHugeMap;
            }
        }

        const int maxHarvesters = currentGame->getGameInitSettings().getGameOptions().harvesterCeiling();
        auto pNewHouse = std::make_unique<House>(houseID, 0, maxUnits, maxHarvesters, team, 0);

        const GameInitSettings::HouseInfoList& houseInfoList = pGame->getGameInitSettings().getHouseInfoList();

        for(const GameInitSettings::HouseInfo& houseInfo : houseInfoList) {
            if(houseInfo.houseID == houseID) {
                // loadHouses skipped this row - the map had neither a section of its own nor a
                // spare Player slot for it - but the row still described this house, so its
                // delivery income factor applies here exactly as it would have there. A row
                // that is still on Random matches no house id and is correctly left alone.
                pNewHouse->setSpiceIncomeMultiplier(houseInfo.spiceIncomeMultiplier);
                for(const GameInitSettings::PlayerInfo& playerInfo : houseInfo.playerInfoList) {
                    const PlayerFactory::PlayerData* pPlayerData = PlayerFactory::getByPlayerClass(playerInfo.playerClass);
                    if(pPlayerData == nullptr) {
                        logWarning("Cannot load '" + playerInfo.playerClass + "', using default AI player!");
                        pPlayerData = PlayerFactory::getByPlayerClass(DEFAULTAIPLAYERCLASS);
                        if(pPlayerData == nullptr) {
                            logWarning("Cannot load default AI player!");
                            continue;
                        }
                    }

                    auto pPlayer = pPlayerData->create(pNewHouse.get(), playerInfo.playerName);

                    // Same rule as loadHouses(): the local name on an AI slot must not
                    // leave pLocalHouse set with a null pLocalPlayer.
                    if(auto* pHuman = dynamic_cast<HumanPlayer*>(pPlayer.get());
                       pHuman != nullptr && playerInfo.playerName == pGame->getLocalPlayerName()) {
                        pLocalHouse = pNewHouse.get();
                        pLocalPlayer = pHuman;
                    }

                    pNewHouse->addPlayer(std::move(pPlayer));
                }
                break;
            }
        }

        /*
        // probably not a good idea to treat any "anonymous" house as an AI player
        if(pNewHouse->getPlayerList().empty()) {
            const PlayerFactory::PlayerData* pPlayerData = PlayerFactory::getByPlayerClass(DEFAULTAIPLAYERCLASS);
            Player* pPlayer = pPlayerData->create(pNewHouse.get(), getHouseNameByNumber((HOUSETYPE) pNewHouse->getHouseID()));
            pNewHouse->addPlayer(std::unique_ptr<Player>(pPlayer));
        }
        */

        pGame->house[houseID] = std::move(pNewHouse);
        return pGame->house[houseID].get();
    }
}

HOUSETYPE INIMapLoader::getHouseID(const std::string& name) {
    std::string lowerName = strToLower(name);

    if(originalCoopOwners) {
        const auto owner = housename2house.find(lowerName);
        if(owner == housename2house.end() || owner->second < 0
           || (lowerName != "coopwildlife" && lowerName.rfind("player", 0) != 0))
            logError("Unmapped original co-op owner: '" + name + "'.");
        return owner->second;
    }
    if(housename2house.count(lowerName) > 0) {
        return housename2house[lowerName];
    } else {
        return getHouseByName(lowerName);
    }
}


void INIMapLoader::loadObjectivesAndEvents() {
    auto& objectives = pGame->getMissionObjectives();
    objectives.loadFromINI(*inifile.get());
    if(enemyStrengthPermille > 0 && enemyStrengthPermille != 1000) {
        objectives.enemyFirstAttackCycle = MissionObjectivePolicy::scaledGrace(objectives.enemyFirstAttackCycle, enemyStrengthPermille);
        SDL_Log("DuneCity campaign: enemy grace period %u cycles at strength %d per mille",
                objectives.enemyFirstAttackCycle, enemyStrengthPermille);
    }
    objectives.conquestWins = (pGame->winFlags & WINLOSEFLAGS_AI_NO_BUILDINGS) != 0
        && (pGame->loseFlags & WINLOSEFLAGS_AI_NO_BUILDINGS) != 0;
    if(RazorMissionRules::active(*pGame)) {
        // RazorMissionRules reads the deadline; the classic TimeoutTrigger stays out of it.
        const Uint32 seconds = std::max(0, inifile->getIntValue("BASIC", "TimeoutSeconds", 0));
        objectives.deadlineCycle = MILLI2CYCLES(seconds * 1000);
        objectives.deadlineWins = ((pGame->winFlags >> RazorMissionRules::kFlagShift) & RazorMissionRules::Survive) != 0;
    }
    const int timeout = inifile->getIntValue("BASIC", "TIMEOUT", 0);
    if(timeout > 0 && (pGame->winFlags & WINLOSEFLAGS_TIMEOUT) != 0) {
        objectives.deadlineCycle = MILLI2CYCLES(timeout * 60 * 1000);
        objectives.deadlineWins = (pGame->loseFlags & WINLOSEFLAGS_TIMEOUT) != 0;
    }

    if(!inifile->hasSection("EVENTS")) return;
    for(const INIFile::Key& key : inifile->getSection("EVENTS")) {
        const std::string name = key.getKeyName();
        if(name.rfind("Breach", 0) != 0 || name.find("Message") != std::string::npos) continue; // FirstEnemyAttack: MissionObjectives
        std::vector<int> values;
        std::string field;
        std::istringstream input(key.getStringValue());
        bool valid = true;
        while(std::getline(input, field, ',')) {
            int value = 0;
            if(!parseString(field, value)) { valid = false; break; }
            values.push_back(value);
        }
        if(!valid || values.size() < 5 || values[0] < 0 || values[3] <= 0 || values[4] <= 0) {
            logWarning(key.getLineNumber(), "Invalid breach event (minute,x,y,width,height[,worms]): " + key.getStringValue());
            continue;
        }
        const int worms = values.size() > 5 ? std::clamp(values[5], 0, 8) : 0;
        const std::string message = inifile->getStringValue("EVENTS", name + "Message", "");
        pGame->getTriggerManager().addTrigger(std::make_unique<BreachTrigger>(
            MILLI2CYCLES(static_cast<Uint32>(values[0]) * 60 * 1000), values[1], values[2], values[3], values[4], worms, message));
    }
}
