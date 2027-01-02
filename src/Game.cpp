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

#include <Game.h>
#include <Achievements/AchievementEvents.h>
#include <Achievements/AchievementManager.h>
#include <FramePacing.h>
#include <FormationOrders.h>
#include <misc/StartLink.h>
#include <misc/OMemoryStream.h>
#include <misc/Dune2RPresentation.h>
#include <misc/MegaDriveGraphics.h>
#include <FileClasses/INIFile.h>
#include <misc/GameActivity.h>
#include <misc/MacTrackpad.h>
#include <misc/WatchedResultLayout.h>
#include <misc/AnalyticsInstallID.h>
#include <GUI/dune/JoinProgressWindow.h>
#include <GUI/dune/JoinRequestsWindow.h>
#include <GUI/dune/FeedbackWindow.h>
#include <misc/CampaignControls.h>
#include <main.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <chrono>
#include <cmath>

// Initialize static performance logging members
std::ofstream Game::performanceLogFile;
std::mutex Game::performanceLogMutex;

#include <globals.h>
#include <config.h>
#include <players/AIDecisionLog.h>
#include <main.h>

#include <FileClasses/FileManager.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/FontManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/music/MusicPlayer.h>
#include <FileClasses/LoadSavePNG.h>
#include <SoundPlayer.h>
#include <misc/IFileStream.h>
#include <misc/OFileStream.h>
#include <misc/IMemoryStream.h>
#include <misc/FileSystem.h>
#include <misc/DisplayVersion.h>
#include <misc/FrameYield.h>
#include <misc/fnkdat.h>
#include <misc/WebRuntime.h>
#include <misc/draw_util.h>
#include <WeaponRangeOverlay.h>
#include <misc/md5.h>
#include <misc/exceptions.h>
#include <misc/format.h>
#include <misc/SDL2pp.h>
#include <misc/DiscordManager.h>
#include <misc/SaveCompat.h>
#include <misc/TouchInput.h>
#include <misc/MobilePlatform.h>
#include <CursorManager.h>
#include <misc/CursorAppearance.h>

#include <players/HumanPlayer.h>
#include <players/QuantBot.h>
#include <players/QuantBotConfig.h>
#include <players/PlayerFactory.h>
#include <players/AgentSeat.h>

#include <CommandBufferPolicy.h>

#include <Network/NetworkManager.h>
#include <Network/ObserverStreamPolicy.h>
#include <Network/MetaServerClient.h>
#include <Network/PathBudgetSync.h>
#include <PathWorkerPool.h>
#include <mod/ModManager.h>
#include <Network/WorkshopGameContent.h>

#include <GUI/dune/InGameMenu.h>
#include <GUI/QstBox.h>
#include <GUI/dune/WaitingForOtherPlayers.h>
#include <GUI/dune/CityBudgetWindow.h>
#include <GUI/dune/HouseStatsWindow.h>
#include <Menu/MentatHelp.h>
#include <Menu/BriefingMenu.h>
#include <Menu/MapChoice.h>
#include <misc/ReworkedCampaign.h>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionRules.h>
#include <dunecity/InfantrySquadPolicy.h>
#include <misc/RazorMissionsCampaign.h>

#include <House.h>
#include <HighResEffects.h>
#include <HighResLighting.h>
#include <HighResTerrain.h>
#include <Map.h>
#include <SpatialGrid.h>
#include <Bullet.h>
#include <AStarSearch.h>
#include <Explosion.h>
#include <GameInitSettings.h>
#include <ScreenBorder.h>
#include <sand.h>

#include <structures/StructureBase.h>
#include <structures/Refinery.h>
#include <structures/ZoneStructure.h>
#include <structures/WindTrap.h>
#include <structures/AdvancedWindTrap.h>
#include <structures/NuclearPlant.h>
#include <structures/Scoutpost.h>
#include <structures/ConstructionYard.h>
#include <units/RazorMovement.h>
#include <units/UnitBase.h>
#include <units/SandWorm.h>
#include <units/Saboteur.h>
#include <structures/BuilderBase.h>
#include <structures/RepairYard.h>
#include <structures/Palace.h>
#include <structures/TurretBase.h>
#include <units/Harvester.h>
#include <units/HarvesterHelpers.h>
#include <units/InfantryBase.h>
#include <units/GroundUnit.h>
#include <units/Carryall.h>
#include <units/Devastator.h>
#include <units/MCV.h>
#include <units/AmbientAirplane.h>
#include <units/AmbientHelicopter.h>
#include <structures/Airport.h>
#include <misc/ZoomSteps.h>

#include <algorithm>
#include <exception>
#include <sstream>
#include <iomanip>

namespace {

constexpr Uint32 SAVE_SETUP_COLOR_MARKER = 0x53434F4C; // "SCOL"

bool dune2RContentActive() {
    return ModManager::instance().isInitialized()
        && ModManager::instance().getContentBase(ModManager::instance().getActiveModName()) == "Dune2R";
}

std::string analyticsGameType(GameType type) {
    switch (type) {
        case GameType::Campaign: return "campaign";
        case GameType::Skirmish: return "skirmish";
        case GameType::CustomGame: return "single_custom";
        case GameType::CustomMultiplayer: return "multiplayer";
        case GameType::LoadSavegame:
        case GameType::LoadMultiplayer: return "load";
        default: return "unknown";
    }
}

std::string analyticsArray(const std::vector<std::string>& rows) {
    std::string output = "[";
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i != 0) output += ',';
        output += rows[i];
    }
    return output + ']';
}

std::string analyticsAIType(const std::string& playerClass) {
    if (playerClass.rfind("qBot", 0) == 0) return "qbot";
    if (playerClass.rfind("razor", 0) == 0) return "razor";
    if (playerClass.rfind("AIPlayer", 0) == 0) return "classic";
    if (playerClass == "CampaignAIPlayer") return "campaign";
    if (playerClass == "SmartBot") return "smartbot";
    return "unknown";
}

std::string analyticsAIDifficulty(const std::string& playerClass) {
    static constexpr std::array<std::pair<const char*, const char*>, 7> suffixes = {{
        {"Defend", "defend"}, {"Easiest", "easiest"}, {"Easy", "easy"}, {"Normal", "normal"},
        {"Medium", "medium"}, {"Hard", "hard"}, {"Brutal", "brutal"},
    }};
    for (const auto& [suffix, name] : suffixes) {
        const size_t suffixLength = std::char_traits<char>::length(suffix);
        if (playerClass.size() >= suffixLength
            && playerClass.compare(playerClass.size() - suffixLength, suffixLength, suffix) == 0) {
            return name;
        }
    }
    if (playerClass == "SmartBot") return "normal";
    return {};
}

std::string analyticsMatchID(const GameInitSettings& settings) {
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::ostringstream id;
    id << "m1-" << std::hex << static_cast<uint64_t>(micros) << '-'
       << settings.getRandomSeed() << '-' << SDL_GetPerformanceCounter();
    return id.str();
}

DuneCity::CityTilePlacementState makeCityTilePlacementState(const Tile& tile) {
    return DuneCity::makeCityTilePlacementState(
        tile.isRock(),
        tile.isMountain(),
        tile.hasAGroundObject(),
        tile.hasCityZone(),
        tile.isRoad());
}

bool hasVisibleRoadNeighbor(int x, int y) {
    constexpr int dx[] = {0, 1, 0, -1};
    constexpr int dy[] = {-1, 0, 1, 0};

    for (int i = 0; i < 4; ++i) {
        const int nx = x + dx[i];
        const int ny = y + dy[i];

        if (!currentGameMap->tileExists(nx, ny)) {
            continue;
        }

        const Tile* neighbor = currentGameMap->getTile(nx, ny);
        if (neighbor->isRoad() && !neighbor->hasCityZone()) {
            return true;
        }
    }

    return false;
}

struct StructurePlacementPreview {
    unsigned int objectPic = NUM_OBJPICS;
    int framesX = 1;
    int framesY = 1;
    int frame = 0;
    int overlayFrame = -1;
};

constexpr int TornieStructureFrame_BuildSite = 0;
constexpr int TornieStructureFrame_Destroyed = 1;
constexpr int TornieStructureFrame_Active = 2;
constexpr int TornieWindtrapPreviewFramesX = 10;
constexpr int TornieWindtrapPreviewFramesY = 7;

bool getTornieStructurePlacementPreview(int itemID, StructurePlacementPreview& preview) {
    switch(itemID) {
        case Structure_AdvancedWindTrap:
            preview = {
                ObjPic_AdvancedWindTrap,
                TornieWindtrapPreviewFramesX,
                TornieWindtrapPreviewFramesY,
                TornieStructureFrame_BuildSite,
                -1
            };
            return true;

        case Structure_AdvancedWindTrapMK2:
            preview = {
                ObjPic_AdvancedWindTrap2x3,
                TornieWindtrapPreviewFramesX,
                TornieWindtrapPreviewFramesY,
                TornieStructureFrame_BuildSite,
                -1
            };
            return true;

        case Structure_AdvancedWindTrapMK3:
            preview = {
                ObjPic_AdvancedWindTrap3x2,
                TornieWindtrapPreviewFramesX,
                TornieWindtrapPreviewFramesY,
                TornieStructureFrame_BuildSite,
                -1
            };
            return true;

        case Structure_Worfinery:
            preview = { ObjPic_Worfinery, 10, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        case Structure_TechCenter:
        case Structure_ResearchLab:
            preview = { ObjPic_TechCenter, 4, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        case Structure_Scoutpost:
            preview = { ObjPic_Scoutpost, 4, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        case Structure_Flamepost:
            preview = { ObjPic_Flamepost, 4, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        case Structure_Chemipost:
            preview = { ObjPic_Chemipost, 4, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        case Structure_LoveFactory:
            preview = { ObjPic_LoveFactory, 10, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        case Structure_ChaosFactory:
            preview = { ObjPic_ChaosFactory, 4, 1, TornieStructureFrame_BuildSite, -1 };
            return true;

        default:
            return false;
    }
}

} // namespace

Game::Game() {
    // One match at a time: nothing from an earlier match may be the local pair of this one,
    // also when that match never reached its destructor's reset (see ~Game).
    pLocalPlayer = nullptr;
    pLocalHouse = nullptr;
    localPlayerName = pNetworkManager && pNetworkManager->isSpectating()
        ? pNetworkManager->localPlayerName() : settings.general.playerName;

    // City-sim features are gated by the active mod. A savegame load may
    // re-enable this later if the save contains city-sim state.
    citySimEnabled_ = ModManager::instance().isCityModeActive();

    unitList.clear();       //holds all the units
    structureList.clear();  //all the structures
    bulletList.clear();

    sideBarPos = calcAlignedDrawingRect(pGFXManager->getUIGraphic(UI_SideBar), HAlign::Right, VAlign::Top);
    topBarPos = calcAlignedDrawingRect(pGFXManager->getUIGraphic(UI_TopBar), HAlign::Left, VAlign::Top);

    // set to true for now
    debug = false;

    powerIndicatorPos.h = spiceIndicatorPos.h = settings.video.height - 146 - 2;

    soundPlayer->onNewGame();
    musicPlayer->changeMusic(MUSIC_PEACE);
    //////////////////////////////////////////////////////////////////////////
    SDL_Rect gameBoardRect = { 0, topBarPos.h, sideBarPos.x, getRendererHeight() - topBarPos.h };
    screenborder = new ScreenBorder(gameBoardRect);
    // The Settings choice is one of the three sprite levels, which always fits.
    applyZoomStepView(ZoomSteps::stepForLevel(settings.video.preferredZoomLevel));
}

void Game::initializeSpatialGrid(int mapWidth, int mapHeight) {
    constexpr int kSpatialGridCellSize = 4;

    if(mapWidth <= 0 || mapHeight <= 0) {
        spatialGrid.reset();
        return;
    }

    try {
        spatialGrid = std::make_unique<SpatialGrid>(mapWidth, mapHeight, kSpatialGridCellSize);
    } catch(const std::exception& ex) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Failed to initialize spatial grid (%s)", ex.what());
        spatialGrid.reset();
    }
}

void Game::queueTargetRequest(Uint32 objectId) {
    if(objectId == NONE_ID) {
        return;
    }

    if(pendingTargetRequestIds.insert(objectId).second) {
        targetRequestQueue.push_back({objectId});
    }
}

void Game::queuePathRequest(Uint32 objectId) {
    if(objectId == NONE_ID) {
        return;
    }

    if(pendingPathRequestIds.insert(objectId).second) {
        pathRequestQueue.push_back({objectId});
    }
}

void Game::invalidateCarryallCandidateIds() {
    carryallCandidateCycle = std::numeric_limits<Uint32>::max();
    carryallCandidateUnitCount = std::numeric_limits<size_t>::max();
    carryallCandidateIds.clear();
}

const std::vector<Uint32>& Game::getCarryallCandidateIds() {
    // Unit creation/removal invalidates this index, including equal-count replacements within
    // one cycle. The count check also catches bulk lifecycle changes. Existence, owner, activity,
    // health and booking are revalidated by the caller on every lookup.
    if(carryallCandidateCycle != gameCycleCount || carryallCandidateUnitCount != unitList.size()) {
        carryallCandidateIds.clear();
        for(const UnitBase* unit : unitList) {
            if(unit != nullptr && isCarryallUnit(unit->getItemID())) {
                carryallCandidateIds.push_back(unit->getObjectID());
            }
        }
        carryallCandidateCycle = gameCycleCount;
        carryallCandidateUnitCount = unitList.size();
    }
    return carryallCandidateIds;
}

bool Game::isLegalRecoveryTile(const UnitBase* pUnit, const Coord& candidate) const {
    if(!currentGameMap->tileExists(candidate)) {
        return false;
    }

    // The unit's own rule for the tile: terrain, occupancy and, for infantry, how many of its own
    // team already stand there.
    if(!pUnit->canPass(candidate.x, candidate.y)) {
        return false;
    }

    const Tile* pTile = currentGameMap->getTile(candidate);

    // canPass() lets a vehicle drive onto enemy infantry because it would squash them on the way
    // through. Arriving on top of them is not the same thing, so a recovery takes a free tile, the
    // way a carryall drop does.
    if(!pUnit->isInfantry() && pTile->hasAGroundObject()) {
        return false;
    }

    // Recovery must not be a quiet way of destroying the unit, and deploying onto a bloom
    // triggers it under the unit's feet.
    return !pTile->isSpiceBloom() && !pTile->isSpecialBloom();
}

Coord Game::findPassengerRecoverySpot(const UnitBase* pUnit, const Coord& anchor) const {
    // Near where it was lost first: a recovery that searched the whole map before looking next
    // door would scatter an army. The map-wide fallback below handles a corner that stays blocked.
    static constexpr int maxRecoveryRadius = 12;

    for(int radius = 0; radius <= maxRecoveryRadius; ++radius) {
        for(int dy = -radius; dy <= radius; ++dy) {
            for(int dx = -radius; dx <= radius; ++dx) {
                if(std::max(std::abs(dx), std::abs(dy)) != radius) {
                    continue;  // Only the new ring; the inner ones were searched already.
                }

                const Coord candidate(anchor.x + dx, anchor.y + dy);
                if(isLegalRecoveryTile(pUnit, candidate)) {
                    return candidate;
                }
            }
        }
    }

    return Coord::Invalid();
}

Coord Game::findGlobalRecoverySpot(const UnitBase* pUnit, Uint32 windowIndex) const {
    // When nothing near the anchor is legal, a bounded window of the map is searched instead.
    // The window start advances by its own width every turn in the recovery queue, so turns walk the whole
    // map and a unit whose own corner is permanently walled in still gets out. Derived from the
    // queue round and the unit id only: no cursor is kept, so nothing has to be saved.
    static constexpr Uint32 globalWindowTiles = 1024;

    const Uint32 width = static_cast<Uint32>(currentGameMap->getSizeX());
    const Uint32 total = width * static_cast<Uint32>(currentGameMap->getSizeY());
    if(total == 0) {
        return Coord::Invalid();
    }

    const Uint32 start = static_cast<Uint32>((static_cast<Uint64>(windowIndex) * globalWindowTiles
                                            + pUnit->getObjectID()) % total);
    const Uint32 examined = std::min(globalWindowTiles, total);
    for(Uint32 step = 0; step < examined; ++step) {
        const Uint32 index = (start + step) % total;
        const Coord candidate(static_cast<int>(index % width), static_cast<int>(index / width));
        if(isLegalRecoveryTile(pUnit, candidate)) {
            return candidate;
        }
    }

    return Coord::Invalid();
}

bool Game::recoverOrphanedPassenger(UnitBase* pUnit, const Coord& anchor, Uint32 windowIndex) {
    // Stale bookings go first, and reciprocally: leaving the other aircraft's target set would
    // send it after a unit that is back on the map and no longer expecting a lift. The anchor was
    // captured before any of this, because clearing the target is what makes the tile search see
    // the unit's real options.
    if(pUnit->isAGroundUnit()) {
        auto* passenger = static_cast<GroundUnit*>(pUnit);
        passenger->releaseReplacementPickup(nullptr);
        passenger->bookCarrier(nullptr);
    }
    pUnit->setTarget(nullptr);

    Coord spot = currentGameMap->tileExists(anchor) ? findPassengerRecoverySpot(pUnit, anchor)
                                                    : Coord::Invalid();
    if(spot.isInvalid()) {
        spot = findGlobalRecoverySpot(pUnit, windowIndex);
    }
    if(spot.isInvalid()) {
        return false;
    }

    // The same path a carryall drop uses: map occupancy, the spatial grid, visibility,
    // respondability and a sane attack mode all come from deploy().
    pUnit->setForced(false);
    pUnit->deploy(spot);
    return true;
}

void Game::reconcileTransportContainment() {
    // Pass one: what the containers actually hold. Every house is scanned, not just one: a
    // deviated carryall keeps flying its original owner's cargo, and a passenger's own house can
    // change while it is hidden, so ownership says nothing about who holds whom.
    std::unordered_set<Uint32> contained;
    std::unordered_map<Uint32, Carryall*> claimant;   ///< Actual cargo ownership only.
    std::vector<std::pair<Carryall*, Uint32>> staleCargo;        ///< Entries that are not cargo.
    std::vector<std::pair<Carryall*, Uint32>> duplicateCargo;    ///< One extra entry in one carrier.
    std::vector<Uint32> candidates;
    Coord houseAnchor[NUM_HOUSES];
    for(Coord& anchor : houseAnchor) {
        anchor.invalidate();
    }

    for(UnitBase* pUnit : unitList) {
        if(pUnit == nullptr) {
            continue;
        }

        if(auto* carryall = dynamic_cast<Carryall*>(pUnit)) {
            for(const Uint32 cargoID : carryall->getCargoIds()) {
                // Live passenger validity, not merely "the id resolves": a structure or a unit
                // standing on the map is not cargo, and an entry naming one is unusable.
                auto* passenger = dynamic_cast<UnitBase*>(objectManager.getObject(cargoID));
                if(passenger == nullptr || !passenger->isPickedUp() || passenger->isActive()) {
                    staleCargo.emplace_back(carryall, cargoID);   // Including NONE_ID.
                    continue;
                }

                const auto claim = claimant.emplace(cargoID, carryall);
                if(claim.second) {
                    contained.insert(cargoID);   // The one claim that counts as containment.
                } else if(claim.first->second == carryall) {
                    duplicateCargo.emplace_back(carryall, cargoID);  // Listed twice by one carrier.
                } else {
                    staleCargo.emplace_back(carryall, cargoID);      // A second carrier's claim.
                }
            }

            // A pickup request is not cargo. An inactive ground target cannot be collected;
            // release the stale request just as engageTarget() does, without letting it displace
            // a later carrier's real passenger claim.
            if(ObjectBase* pTarget = carryall->getTarget();
               pTarget != nullptr && pTarget->isAGroundUnit() && !pTarget->isActive()) {
                carryall->setTarget(nullptr);
            }
        }

        const int houseID = pUnit->getOwner()->getHouseID();
        if(pUnit->isActive() && !pUnit->isPickedUp() && currentGameMap->tileExists(pUnit->getLocation())
           && houseAnchor[houseID].isInvalid()) {
            houseAnchor[houseID] = pUnit->getLocation();
        }

        if(pUnit->isAGroundUnit() && pUnit->isPickedUp() && !pUnit->isActive() && pUnit->getHealth() > 0) {
            candidates.push_back(pUnit->getObjectID());
        }
    }

    for(StructureBase* pStructure : structureList) {
        if(pStructure == nullptr) {
            continue;
        }

        // Only a running job counts. A refinery keeps pointing at the last harvester it released,
        // so a free drop-off's pointer is history; believing it would hide a unit for ever.
        if(pStructure->getItemID() == Structure_Doublefinery
           && ModManager::instance().isTornieFamilyContentActive()) {
            const auto* refinery = static_cast<const Refinery*>(pStructure);
            for(int bay = 0; bay < refinery->getNumBays(); ++bay)
                if(const UnitBase* occupant = refinery->getContainedHarvester(bay))
                    contained.insert(occupant->getObjectID());
        } else if(pStructure->acceptsHarvesterDropoff() && !pStructure->isHarvesterDropoffFree()) {
            if(const UnitBase* occupant = pStructure->getContainedHarvesterUnit()) {
                contained.insert(occupant->getObjectID());
            }
        }
        if(const UnitBase* occupant = pStructure->getContainedRepairUnit()) {
            contained.insert(occupant->getObjectID());   // Already gated on an actual repair job.
        }
        if(const auto* zone = dynamic_cast<const ZoneStructure*>(pStructure)) {
            for(const Uint32 occupantID : zone->getGarrison()) contained.insert(occupantID);   // Zone Garrisons
        }

        const int houseID = pStructure->getOwner()->getHouseID();
        if(houseAnchor[houseID].isInvalid() && currentGameMap->tileExists(pStructure->getLocation())) {
            houseAnchor[houseID] = pStructure->getLocation();
        }
    }

    for(const auto& entry : staleCargo) {
        entry.first->releaseCargoId(entry.second);
    }
    for(const auto& entry : duplicateCargo) {
        entry.first->releaseExtraCargoId(entry.second);   // Keeps the one real claim.
    }

    // Pass two: hidden units no container holds. Object-id order, so the batch below is the same
    // batch on every peer whatever order the unit list happens to be in.
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                    [&contained](const Uint32 id) { return contained.count(id) > 0; }),
                     candidates.end());

    // Bounded work per pass, rotated by the pass index so a long queue of hidden units is worked
    // through instead of the same prefix being retried. Both the batch position and the map-wide
    // search window below come from the cycle counter and the candidate order alone: no chooser
    // cursor exists, so nothing new has to be saved and every peer makes the same choices.
    static constexpr size_t recoveryBatch = 32;
    const Uint32 passIndex = gameCycleCount / transportContainmentIntervalCycles;
    int recovered = 0;
    int unplaceable = 0;
    const size_t attempts = std::min(recoveryBatch, candidates.size());
    const Uint64 firstSlot = static_cast<Uint64>(passIndex) * attempts;
    const size_t offset = candidates.empty() ? 0 : static_cast<size_t>(firstSlot % candidates.size());

    for(size_t step = 0; step < attempts; ++step) {
        const Uint32 candidateID = candidates[(offset + step) % candidates.size()];
        auto* pUnit = dynamic_cast<UnitBase*>(objectManager.getObject(candidateID));
        if(pUnit == nullptr) {
            continue;
        }

        // Where it was lost, then where it was told to hold, then anything its house still holds,
        // and finally the middle of the map: a unit whose house owns nothing else must still have
        // somewhere to come back to.
        Coord anchor = pUnit->getLocation();
        if(!currentGameMap->tileExists(anchor)) {
            anchor = pUnit->getGuardPoint();
        }
        if(!currentGameMap->tileExists(anchor)) {
            anchor = houseAnchor[pUnit->getOwner()->getHouseID()];
        }
        if(!currentGameMap->tileExists(anchor)) {
            anchor = Coord(currentGameMap->getSizeX() / 2, currentGameMap->getSizeY() / 2);
        }

        // Advance the map window once per queue round, rather than once per global pass.
        // Otherwise a unit in a 64-unit batch is only tried on alternate passes and its windows
        // can permanently skip half of a power-of-two map. No saved cursor is needed.
        const Uint32 windowIndex = static_cast<Uint32>((firstSlot + step) / candidates.size());
        if(recoverOrphanedPassenger(pUnit, anchor, windowIndex)) {
            ++recovered;
        } else {
            ++unplaceable;
        }
    }

    recoveredPassengerCount += static_cast<Uint32>(recovered);
    unplaceablePassengerCount = static_cast<Uint32>(unplaceable);
    pendingPassengerCount = static_cast<Uint32>(candidates.size() - attempts + unplaceable);

    if(recovered > 0 || unplaceable > 0 || !staleCargo.empty() || !duplicateCargo.empty()) {
        SDL_Log("Transport containment at cycle %u: recovered %d hidden unit(s), %d with no legal"
                " tile yet, %u still queued, dropped %zu unusable and %zu duplicate cargo entries",
                gameCycleCount, recovered, unplaceable, pendingPassengerCount, staleCargo.size(),
                duplicateCargo.size());
    }
}

/**
    The destructor frees up all the used memory.
*/
bool Game::usesRazorUnitRules() const {
    // Only Razor has saves from before these rules: its squads then cost more than a single man.
    return ModManager::instance().isMegaDriveContentActive()
        && (!ModManager::instance().isRazorContentActive()
            || objectData.data[Unit_Soldier][HOUSE_HARKONNEN].price == objectData.data[Unit_Infantry][HOUSE_HARKONNEN].price);
}

bool Game::limitedToOne(int itemID) const {
    return (itemID == Structure_Palace && gameInitSettings.getGameOptions().onlyOnePalace)
        || (itemID == Structure_StarPort && ModManager::instance().getMegaDriveHack() == MegaDriveHack::TournamentEdition);
}

const MegaDriveRules& Game::megaDriveRules() const {
    return megaDriveRulesOf(ModManager::instance().getMegaDriveHack());
}

bool Game::fieldsSquads() const {
    return ModManager::instance().isMegaDriveContentActive() && !ModManager::instance().isRazorContentActive();
}

Uint32 Game::fieldedItem(Uint32 ordered) const {
    if(!DuneCity::InfantrySquad::threeManSquad(ordered) || fieldsSquads()) return ordered;
    return ordered == Unit_Infantry ? Unit_Soldier : Unit_Trooper;
}

int Game::menPerOrder(Uint32 item) const {
    return DuneCity::InfantrySquad::threeManSquad(item) && usesRazorUnitRules() ? 1 : DuneCity::InfantrySquad::orderSize(item);
}

OrdinaryDamagePolicy::Mode Game::ordinaryDamageMode() const {
    return usesRazorUnitRules() ? (megaDriveRules().wideBlast ? OrdinaryDamagePolicy::Mode::Razor : OrdinaryDamagePolicy::Mode::MegaDrive)
        : OrdinaryDamagePolicy::modeOf(gameInitSettings.getGameOptions().originalUnitDamage);
}

Game::~Game() {
    AgentSeat::stopSeats();
    MacTrackpad::setMapArea(nullptr);
    achievements::AchievementManager::instance().end();
    // No path task can be outstanding here -- runBatch joins before returning --
    // but the threads themselves must not outlive the match, so they are stopped
    // and joined rather than left idle across a new game.
    activePathJobs.clear();
    PathWorkerPool::instance().shutdown();
    finishMatchAnalytics();
    if (AITelemetry::log().enabled()) {
        AITelemetry::log().finishRepairCapture(gameCycleCount);
        AITelemetry::Record roster;
        // The Natives house is no participant: match reports list the houses that play.
        for (int h = 0; h < NUM_HOUSES; ++h) if (house[h] && !house[h]->isNatives()) {
            for (const auto& player : house[h]->getPlayerList()) player->finishTelemetry();
            AITelemetry::Record actual, built, lost;
            for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item) {
                if (house[h]->getNumItems(item)) actual.set(std::to_string(item), house[h]->getNumItems(item));
                if (house[h]->getNumBuiltItems(item)) built.set(std::to_string(item), house[h]->getNumBuiltItems(item));
                if (house[h]->getNumLostItems(item)) lost.set(std::to_string(item), house[h]->getNumLostItems(item));
            }
            roster.set(std::to_string(h), AITelemetry::Record().set("name", getHouseNameByNumber(static_cast<HOUSETYPE>(h)))
                .set("team", house[h]->getTeamID()).set("alive", house[h]->isAlive()).set("credits", house[h]->getCredits())
                .set("actual", actual).set("built", built).set("lost", lost)
                .set("economy_totals", AITelemetry::log().economyTotals(h))
                .set("repair_quality", AITelemetry::log().repairQuality(h, gameCycleCount))
                .set("combat_rewards", house[h]->combatRewardStats(objectData))
                .set("deviation_rewards", house[h]->deviationRewardStats()));
        }
        AITelemetry::log().write(gameCycleCount, -1, -1, "game_summary", AITelemetry::Record()
            .set("local_result", finished ? (missionSkipped ? "skipped" : watchedWinnerTeam >= 0 ? "watched_to_end" : won ? "victory" : "defeat") : "ended_without_result")
            .set("winner_team", watchedWinnerTeam)
            .set("local_house", pLocalHouse ? pLocalHouse->getHouseID() : -1).set("houses", roster));
    }
    AITelemetry::log().stop();
    // Close performance log
    closePerformanceLog();
    
    // Clean up cursor manager
    cursorManager.cleanup();

    if(pNetworkManager != nullptr) {
        pNetworkManager->setOnReceiveChatMessage(std::function<void (const std::string&, const std::string&)>());
        pNetworkManager->setOnReceiveCommandList(std::function<void (const std::string&, const CommandList&)>());
        pNetworkManager->setOnReceiveSelectionList(std::function<void (const std::string&, const std::set<Uint32>&, int)>());
        pNetworkManager->setOnPeerDisconnected(std::function<void (const std::string&, bool, int)>());
        pNetworkManager->setOnReceiveClientStats({});
        pNetworkManager->setOnReceiveSetPathBudget({});
        pNetworkManager->setOnReceiveMatchControl({});
        pNetworkManager->setOnReceiveMatchResumeRequest({});
        pNetworkManager->setOnReceiveRelayDiagnostic({});
    }

    for(StructureBase* pStructure : structureList) {
        delete pStructure;
    }
    structureList.clear();

    for(UnitBase* pUnit : unitList) {
        delete pUnit;
    }
    unitList.clear();

    for(Bullet* pBullet : bulletList) {
        delete pBullet;
    }
    bulletList.clear();

    for(Explosion* pExplosion : explosionList) {
        delete pExplosion;
    }
    explosionList.clear();

    if(spatialGrid) {
        spatialGrid->clear();
        spatialGrid.reset();
    }

    // The local pair points into this match's house and player, which are gone with it. Left
    // set, the next match's map loader saw a non-null pLocalPlayer, and a new House allocated
    // at the old pLocalHouse's address made UnitBase::deploy call the freed player: the crash
    // on starting a second game in one session (1.0.880, 2026-11-28).
    pLocalPlayer = nullptr;
    pLocalHouse = nullptr;
    spectatorViewPlayer.reset();
    delete currentGameMap;
    currentGameMap = nullptr;
    delete screenborder;
    screenborder = nullptr;
}

void Game::initPerformanceLog() {
    if (!settings.general.diagnosticLogs) return;
    std::lock_guard<std::mutex> lock(performanceLogMutex);
    
    if(performanceLogFile.is_open()) {
        return;  // Already initialized
    }
    
    std::string logPath = getPerformanceLogFilepath();
    performanceLogFile.open(logPath, std::ios::out | std::ios::trunc);
    
    if(performanceLogFile.is_open()) {
        auto now = std::chrono::system_clock::now();
        std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
        char timeStr[100];
        std::strftime(timeStr, sizeof(timeStr), "%Y-%m-%d %H:%M:%S", std::localtime(&nowTime));
        
        performanceLogFile << "=== Dune City Performance Log Started " << timeStr << " ===" << std::endl;
        performanceLogFile << "Version: " << getDisplayVersion() << std::endl;
        performanceLogFile << "Platform: " << SDL_GetPlatform() << std::endl;
        performanceLogFile << std::endl;
        performanceLogFile.flush();
        SDL_Log("Performance log initialized: %s", logPath.c_str());
    } else {
        SDL_Log("Warning: Could not open performance log file: %s", logPath.c_str());
    }
}

void Game::closePerformanceLog() {
    std::lock_guard<std::mutex> lock(performanceLogMutex);
    
    if(performanceLogFile.is_open()) {
        auto now = std::chrono::system_clock::now();
        std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
        char timeStr[100];
        std::strftime(timeStr, sizeof(timeStr), "%Y-%m-%d %H:%M:%S", std::localtime(&nowTime));
        
        performanceLogFile << std::endl;
        performanceLogFile << "=== Performance Log Closed " << timeStr << " ===" << std::endl;
        performanceLogFile.close();
    }
}

void Game::logPerformance(const char* format, ...) {
    if (!settings.general.diagnosticLogs) return;
    AITelemetry::PerformanceScope perfScope("telemetry.text_flush",gameCycleCount);
    std::lock_guard<std::mutex> lock(performanceLogMutex);
    
    if(!performanceLogFile.is_open()) {
        return;
    }
    
    char buffer[2048];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    
    performanceLogFile << buffer << std::endl;
    performanceLogFile.flush();
}


void Game::applyDuneCityGraphicsSkins() {
    if(!pGFXManager) {
        return;
    }

    pGFXManager->resetDuneCityGraphicsSkins();
    if(!citySimEnabled_) {
        return;
    }

    // Campaign and single-mission Skirmish pick one skin for every house (house-choice and
    // Skirmish screens); custom and co-op games choose per row.
    if(gameInitSettings.getGameType() == GameType::Campaign || gameInitSettings.getGameType() == GameType::Skirmish) {
        const bool useDune2 = gameInitSettings.getCampaignGraphicsSkin()
            == GameInitSettings::GraphicsSkin::Dune2;
        for(int house = 0; house < static_cast<int>(NUM_HOUSES); ++house) {
            pGFXManager->setDuneCityHouseGraphicsSkin(house, useDune2);
        }
        return;
    }

    // A Random row has no house until the map loader resolves it; houseInfoListSetup holds the
    // resolved rows (with their skins) once a map or save is loaded. Before that, only the rows
    // that name a house can be applied.
    const auto& rows = houseInfoListSetup.empty() ? gameInitSettings.getHouseInfoList() : houseInfoListSetup;
    for(const GameInitSettings::HouseInfo& houseInfo : rows) {
        pGFXManager->setDuneCityHouseGraphicsSkin(
            static_cast<int>(houseInfo.houseID),
            houseInfo.graphicsSkin == GameInitSettings::GraphicsSkin::Dune2);
    }
}

bool Game::canPlayerControlHouse(const House* playerHouse, const House* owner) const {
    if(!playerHouse || !owner || playerHouse->isNatives() || owner->isNatives()) return false;
    if(playerHouse == owner) return true;
    if(!ModManager::instance().isTornieFamilyContentActive()) return false;
    if(const auto& context = getCoopCampaignContext(); context)
        return coop::canControlHouse(*context, playerHouse->getHouseID(), owner->getHouseID());
    return (gameType == GameType::CustomMultiplayer || gameType == GameType::CustomGame)
        && gameInitSettings.getGameOptions().alliedControl && playerHouse->getTeamID() != 0
        && playerHouse->getTeamID() == owner->getTeamID();
}

bool Game::canPlayerControlHouse(Uint8 playerID, const House* owner) const {
    const auto* player = getPlayerByID(playerID);
    return player && canPlayerControlHouse(player->getHouse(), owner);
}

bool Game::canControlHouse(const House* owner) const {
    return !isObserving() && canPlayerControlHouse(pLocalHouse, owner);
}

bool Game::canBuildOnAlliedLand(const House* builderHouse, int landHouse) const {
    if(!builderHouse || builderHouse->isNatives() || !isPlayerHouseID(landHouse)
       || !ModManager::instance().isTornieFamilyContentActive()) return false;
    if(const auto& context = getCoopCampaignContext(); context)
        return coop::canBuildOnAlliedLand(*context, builderHouse->getHouseID(), landHouse);
    const auto* landOwner = house[landHouse].get();
    return (gameType == GameType::CustomMultiplayer || gameType == GameType::CustomGame)
        && gameInitSettings.getGameOptions().alliedBuilding && landOwner
        && builderHouse->getTeamID() != 0 && builderHouse->getTeamID() == landOwner->getTeamID();
}

void Game::initGame(const GameInitSettings& newGameInitSettings) {
    achievements::AchievementManager::instance().end();
    achievementResumed = newGameInitSettings.getGameType() == GameType::LoadSavegame
        || newGameInitSettings.getGameType() == GameType::LoadMultiplayer;
    achievementCheckpointKey = newGameInitSettings.getGameType() == GameType::LoadSavegame
        ? AchievementEvents::fileKey(newGameInitSettings.getFilename())
        : newGameInitSettings.getGameType() == GameType::LoadMultiplayer
            ? AchievementEvents::dataKey(newGameInitSettings.getFiledata()) : std::string();
    gameInitSettings = newGameInitSettings;
    chaosMode.reset();
    const bool loadedSave = WorkshopGameContent::isSave(gameInitSettings);
    if(!loadedSave) {
        if(!gameInitSettings.getModRevisionHash().empty()) WorkshopGameContent::resolveMod(gameInitSettings);
        else { WorkshopGameContent::resolveMod(gameInitSettings); WorkshopGameContent::pin(gameInitSettings); }
        refreshQuantBotConfig(gameInitSettings.getModRevisionHash());
    }
    applyCustomPaletteRuntimeHouseRamps();

    // DuneCity 1.0.487: invalidate sprite texture cache to fix
    // the first-launch invisibility bug. Preserves uiGraphic.
    if(pGFXManager) {
        pGFXManager->invalidateAllSpriteTextures();
    }

    // The host's mod choice is the source of truth for whether the
    // city-sim feature flag is on — not whatever mod the local player
    // happens to have active in their main menu. This matters most for
    // multiplayer clients (their local ModManager may be on vanilla),
    // but also keeps single-player consistent if mod state drifted
    // between menu navigation and game start.
    {
        const std::string& sessionMod = gameInitSettings.getModName();
        if (!sessionMod.empty()) {
            ModInfo info = ModManager::instance().getModInfo(sessionMod);
            // If the named mod isn't installed locally we keep the
            // earlier value (set in the Game constructor) so single
            // player still works — but for any installed mod the
            // session's choice wins.
            if (!info.name.empty()) {
                citySimEnabled_ = info.enablesCityMode;
            }
        }
    }

    applyDuneCityGraphicsSkins();

    targetRequestQueue.clear();
    pendingTargetRequestIds.clear();
    pathRequestQueue.clear();
    pendingPathRequestIds.clear();
    // Suspended searches hold scratch buffers and a unit id; neither may outlive
    // the match they belong to. Dropping them is a cancellation, and counting it
    // keeps the request-lifecycle conservation check honest across a load.
    pathRequestsCancelled += activePathJobs.size();
    activePathJobs.clear();
    invalidateCarryallCandidateIds();

    // Initialize performance logging
    initPerformanceLog();

    // Initialize cursor manager
    cursorManager.initialize();

    switch(gameInitSettings.getGameType()) {
        case GameType::LoadSavegame: {
            if(loadSaveGame(gameInitSettings.getFilename()) == false) {
                THROW(std::runtime_error, "Loading save game failed!");
            }
        } break;

        case GameType::LoadCoop:
        case GameType::LoadMultiplayer: {
            IMemoryStream memStream(gameInitSettings.getFiledata().c_str(), gameInitSettings.getFiledata().size());

            if(loadSaveGame(memStream) == false) {
                THROW(std::runtime_error, "Loading save game failed!");
            }
        } break;

        case GameType::CampaignCoop:
        case GameType::SkirmishCoop:
        case GameType::Campaign:
        case GameType::Skirmish:
        case GameType::CustomGame:
        case GameType::CustomMultiplayer: {
            gameType = gameInitSettings.getGameType();
            randomGen.setSeed(gameInitSettings.getRandomSeed());

            objectData.loadFromINIFile(ModManager::instance().getActiveObjectDataPath(), false);
            // The hacks after Razor Missions unlock a few buildings earlier. The save keeps the result.
            if(gameInitSettings.isRazorMissionsCampaign())
                objectData.applyMissionChanges(INIFile(pFileManager->openCampaignFile(gameInitSettings.getFilename()).get()));
            if(citySimEnabled_ && gameInitSettings.getGameOptions().allUnitsForAllHouses)
                objectData.applyAllUnitsForAllHouses();
            AmbientAirplane::applyBalance(objectData);   // the city airplane's hit points (and test overrides)

            // City-only structures (zones, roads, civic and extended city buildings
            // such as Stadium, Airport and Park) must not be buildable when the
            // active mod doesn't opt into DuneCity city-sim features. Force-disable
            // them across the full ItemID range so every consumer (build lists,
            // catalog, prerequisites, AI, save/load) sees them as unavailable.
            if (!citySimEnabled_) {
                for (int h = 0; h < NUM_HOUSES; h++) {
                    for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item)
                        if (DuneCity::isCityOnlyStructure(item)) objectData.data[item][h].enabled = false;
                }
            }

            // Apply the city reactor balance only to a city match. ObjectData
            // also loads non-city mods and must preserve their configured stats.
            // City matches also give the Construction Yard 1000 credits of storage,
            // so city tax is banked before the first Refinery or Silo (Stefan,
            // 1.0.862). Stored in the save: older city saves keep a yard with none.
            // City matches also give the Soldier and the Infantry squad weapon range 3 (Stefan, 2026-11-29,
            // after the infantry balance study: "make range 3"; "the range change should only be for
            // dunecity mod"). Vanilla keeps the configured 2.
            if (citySimEnabled_) for (int h = 0; h < NUM_HOUSES; ++h) {
                objectData.data[Structure_NuclearPlant][h].hitpoints = 750;
                objectData.data[Structure_ConstructionYard][h].capacity = 1000;
                objectData.data[Unit_Soldier][h].weaponrange = 3;
                objectData.data[Unit_Infantry][h].weaponrange = 3;
            }

            chaosMode.generate(objectData.data, gameInitSettings.isChaosModeEnabled(), randomGen);
            objectData.logSettings();

            // DuneCity and Razor Missions campaigns keep their authored TechLevel.
            if(gameInitSettings.getMission() != 0 && !gameInitSettings.isDuneCityCampaign() && !gameInitSettings.isRazorMissionsCampaign()) {
                techLevel = ((gameInitSettings.getMission() + 1)/3) + 1 ;
            } else if(gameInitSettings.getMission() == 0
                      && gameInitSettings.getGameOptions().startTechLevel != 0) {
                // Custom Game "Tech level": the chosen level replaces the map's [BASIC] TechLevel,
                // which INIMapLoader only reads while techLevel is still 0.
                techLevel = std::clamp(gameInitSettings.getGameOptions().startTechLevel, 1, 9);
            }

            try {
                INIMapLoader(this, gameInitSettings.getFilename(), gameInitSettings.getFiledata());
            } catch(const std::exception& e) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                    "Game::init: scenario load failed (gameType=%d, mission=%d): %s",
                    static_cast<int>(gameInitSettings.getGameType()),
                    gameInitSettings.getMission(), e.what());
                if(isCoopCampaign()) throw; // A partial co-op map cannot enter deterministic play.
            }
            // Random rows are only now bound to houses; apply their chosen skins to them.
            applyDuneCityGraphicsSkins();

            // Sandworms belong to nobody who plays: the unit factory already hands every new
            // worm to the Natives house; this catches any other path a map takes.
            if(currentGameMap != nullptr) retagSandwormsToNatives();
            // Record the explicit fresh setup controller once, never when loading a save.
            getQuantBotMissionAuthority().freshGameStarted(*this);

            // Do not carry per-map city timing state into the next mission.
            if (citySimEnabled_ && currentGameMap != nullptr) {
                citySimulation_.reset();
            }

            if(bReplay == false && gameInitSettings.getGameType() != GameType::CustomGame && !isNetworkGameType(gameInitSettings.getGameType())) {
                /* do briefing */
                SDL_Log("Briefing...");
                BriefingMenu briefing(gameInitSettings.getHouseID(), gameInitSettings.getMission(),BRIEFING,gameInitSettings.getFilename());
                // DuneCity and Razor Missions campaigns: the Mentat ends on the mission's goals.
                if(gameInitSettings.isDuneCityCampaign() || gameInitSettings.isRazorMissionsCampaign()) briefing.setObjectives(missionObjectives.briefing()); // a Razor map brings its own
                briefing.showMenu();
            }
        } break;

        default: {
        } break;
    }
    if(pGFXManager && pGFXManager->isDune2RGraphicsActive()) pGFXManager->prepareMissionGraphics();
    // Offline Custom Game observation. loadSaveGame() has already restored this from the
    // savegame's local-player byte, so only a fresh game takes it from the init settings.
    if(!localObserver && newGameInitSettings.isLocalSpectator() && !isNetworkGameType(gameType)) {
        localObserver = true;
    }
    if(isObserving() && !spectatorViewPlayer) setupSpectatorView();
    const auto& quantBotConfig = getQuantBotConfig();
    SDL_Log("QUANTBOT_GAME_CONFIG: entry_type=%d replay=%d active=%s revision=%s"
            " config_hash=%s grow=%d hold=%d front=%d path=\"%s\"",
        int(newGameInitSettings.getGameType()), int(bReplay),
        ModManager::instance().getActiveModName().c_str(), gameInitSettings.getModRevisionHash().c_str(),
        quantBotConfig.getConfigHash().c_str(), int(quantBotConfig.force.garrisonGrowRelease),
        int(quantBotConfig.force.garrisonHold), int(quantBotConfig.force.zoneFrontGarrison),
        getQuantBotConfigFilepath().c_str());
    AITelemetry::startGame(AITelemetry::Record().set("version", VERSION)
        .set("mod", ModManager::instance().getActiveModName())
        .set("source", newGameInitSettings.getFilename()).set("seed", gameInitSettings.getRandomSeed())
        .set("entry_type", static_cast<int>(newGameInitSettings.getGameType()))
        .set("game_type", static_cast<int>(gameType)).set("tech", techLevel)
        .set("city_sim", isCitySimEnabled()).set("cycles_per_30_seconds", MILLI2CYCLES(30000))
        .set("deviation_reward_version", DeviationReward::kLedgerVersion)
        .set("kill_bonus_policy_version", CombatReward::kKillBonusPolicyVersion)
        .set("kill_bonus_baseline_permille", CombatReward::kBaselineBonusPermille)
        .set("kill_bonus_min_permille", CombatReward::kMinBonusPermille)
        .set("kill_bonus_max_permille", CombatReward::kMaxBonusPermille)
        .set("kill_bonus_prior_units", CombatReward::kPerformancePriorUnits)
        .set("start_cycle", gameCycleCount)
        .set("options", AITelemetry::Record()
            .set("concrete_required", gameInitSettings.getGameOptions().concreteRequired)
            .set("fog_of_war", gameInitSettings.getGameOptions().fogOfWar)
            .set("immortal_human_player", gameInitSettings.getGameOptions().immortalHumanPlayer)
            .set("harvester_limit_override", gameInitSettings.getGameOptions().maximumNumberOfHarvestersOverride))
        .set("map_width", currentGameMap ? currentGameMap->getSizeX() : 0)
        .set("map_height", currentGameMap ? currentGameMap->getSizeY() : 0), settings.general.aiDecisionLog);
    if(AITelemetry::log().enabled()) {
        auto& telemetry = AITelemetry::log();
        telemetry.beginRepairCapture(gameCycleCount, WorkshopGameContent::isSave(newGameInitSettings) || gameCycleCount != 0);
        for(auto* structure : structureList) {
            if(structure->getItemID() == Structure_RepairYard)
                static_cast<RepairYard*>(structure)->beginRepairTelemetry(true);
            if(auto* builder = dynamic_cast<BuilderBase*>(structure);
               builder && builder->getCurrentProducedItem() == Structure_RepairYard && builder->getProductionProgress() > 0)
                telemetry.repairCapitalBaseline(builder->getOwner()->getHouseID(), builder->getObjectID(),
                    builder->getProductionProgress().getRawValue());
        }
    }
    startMatchAnalytics();
}

House* Game::getOrCreateNativesHouse() {
    if(house[HOUSE_NATIVES]) return house[HOUSE_NATIVES].get();
    // The map-size unit limit every house of a map without its own MaxUnits gets
    // (INIMapLoader::getOrCreateHouse); it bounds how many crime troopers may be out at once.
    int maxUnits = gameInitSettings.getGameOptions().maximumNumberOfUnitsOverride;
    if(maxUnits < 0) {
        const int mapsize = currentGameMap ? currentGameMap->getSizeX() * currentGameMap->getSizeY() : 0;
        maxUnits = mapsize <= 1024 ? objectData.unitLimitSmallMap
                 : mapsize < 4096  ? objectData.unitLimitMediumMap
                 : mapsize < 16384 ? objectData.unitLimitLargeMap
                 : objectData.unitLimitHugeMap;
    }
    // NATIVES_TEAM is nobody else's team: hostile to every house, the anonymous team-0 houses a
    // custom map creates included. isAlive() is always true and every win/lose check skips the
    // house by name, so it is never a survivor or a blocker.
    house[HOUSE_NATIVES] = std::make_unique<House>(HOUSE_NATIVES, 0, maxUnits, 0, NATIVES_TEAM, 0);
    setHouseVisualHouse(HOUSE_NATIVES, HOUSECOLOR_NATIVES);
    return house[HOUSE_NATIVES].get();
}

int Game::retagSandwormsToNatives() {
    int retagged = 0;
    for(UnitBase* unit : unitList) {
        if(unit->getItemID() != Unit_Sandworm) continue;
        if(unit->getOwner()->isNatives() && unit->getOriginalHouseID() == HOUSE_NATIVES) continue;
        // The Fremen Palace worm is its house's own (Sandworm::createPalaceWorm).
        if(static_cast<const Sandworm*>(unit)->isPalaceWorm()) continue;
        unit->transferOwnership(getOrCreateNativesHouse());
        ++retagged;
    }
    if(retagged > 0) SDL_Log("Game: %d sandworm(s) re-tagged to the Natives house", retagged);
    return retagged;
}

void Game::startMatchAnalytics() {
    if (bReplay || gameInitSettings.getGameType() == GameType::LoadSavegame
        || gameInitSettings.getGameType() == GameType::LoadMultiplayer) {
        return;
    }
    // DUNECITY_USERDIR selects an isolated profile, which only probe games and local multiplayer
    // tests use. Their games must not appear in the public usage statistics.
    if (const char* isolatedProfile = std::getenv("DUNECITY_USERDIR"); isolatedProfile && *isolatedProfile) {
        return;
    }
    // A multiplayer game is reported by its host only. The reporter is kept
    // separate from lobby announcement state, which is deliberately stopped
    // once the countdown ends.
    if (isNetworkGameType(gameInitSettings.getGameType())
        && (!pNetworkManager || !pNetworkManager->isServer())) {
        return;
    }
    matchAnalyticsID = analyticsMatchID(gameInitSettings);
#ifdef __EMSCRIPTEN__
    // Browser builds have no SDL worker threads. Submit asynchronously through
    // the same-origin web shell instead of creating a native MetaServerClient.
    WebRuntime::reportMatchStats("start", matchAnalyticsID, buildMatchAnalyticsPayload(false));
    matchAnalyticsStarted = true;
#else
    try {
        matchAnalyticsClient = std::make_unique<MetaServerClient>(settings.network.metaServer);
        matchAnalyticsClient->reportGameStats("start", matchAnalyticsID, buildMatchAnalyticsPayload(false));
        matchAnalyticsStarted = true;
    } catch (const std::exception& exception) {
        SDL_Log("Game: Match analytics reporter unavailable: %s", exception.what());
        matchAnalyticsClient.reset();
    }
#endif
}

void Game::finishMatchAnalytics() {
#ifdef __EMSCRIPTEN__
    if (!matchAnalyticsStarted) return;
    WebRuntime::reportMatchStats("end", matchAnalyticsID, buildMatchAnalyticsPayload(true));
    matchAnalyticsStarted = false;
#else
    if (!matchAnalyticsStarted || !matchAnalyticsClient) return;
    matchAnalyticsClient->reportGameStats("end", matchAnalyticsID, buildMatchAnalyticsPayload(true));
    // The client's worker drains the queued end event before joining. A failed
    // request is caught inside MetaServerClient and can never affect teardown.
    matchAnalyticsClient.reset();
    matchAnalyticsStarted = false;
#endif
}

std::string Game::buildMatchAnalyticsPayload(bool finishedMatch) const {
    int totalSpice = 0;
    int totalUnitsDestroyed = 0;
    int totalStructuresDestroyed = 0;
    int winnerHouse = -1;
    int winningTeam = -1;
    // `won` only describes the local player. Derive the winner from the game
    // state so a host that lost still records the actual winning team.
    // A skipped campaign mission is never a victory.
    if (finishedMatch && !missionSkipped) {
        std::set<int> survivingTeams;
        for (const auto& currentHouse : house) {
            // The Natives house (NATIVES_TEAM) is never a survivor (see survivingTeams below).
            if (currentHouse && currentHouse->getTeamID() != 0 && !currentHouse->isNatives() && currentHouse->isAlive()) {
                survivingTeams.insert(currentHouse->getTeamID());
            }
        }
        if (survivingTeams.size() == 1) winningTeam = *survivingTeams.begin();
        else if (pLocalHouse && won) winningTeam = pLocalHouse->getTeamID();
    }
    std::vector<std::string> playerRows;
    int playerSlot = 0;

    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* currentHouse = house[h].get();
        if (!currentHouse) continue;
        const auto& players = currentHouse->getPlayerList();
        if (players.empty()) continue;
        totalSpice += currentHouse->getHarvestedSpice().lround();
        totalUnitsDestroyed += currentHouse->getNumDestroyedUnits();
        totalStructuresDestroyed += currentHouse->getNumDestroyedStructures();
        // The local house names a winning team it belongs to, ahead of its computer allies.
        if (finishedMatch && winningTeam >= 0 && currentHouse->getTeamID() == winningTeam
            && (winnerHouse < 0 || currentHouse == pLocalHouse))
            winnerHouse = currentHouse->getHouseID();

        int unitsLost = 0;
        int structuresLost = 0;
        for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item) {
            if (isUnit(item)) unitsLost += currentHouse->getNumLostItems(item);
            else if (isStructure(item)) structuresLost += currentHouse->getNumLostItems(item);
        }
        std::vector<std::string> itemRows;
        if (finishedMatch) {
            for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item) {
                if (!isUnit(item) && !isStructure(item)) continue;
                const int produced = currentHouse->getNumBuiltItems(item);
                const int killed = currentHouse->getNumKilledItems(item);
                const int lost = currentHouse->getNumLostItems(item);
                if (produced == 0 && killed == 0 && lost == 0) continue;
                std::ostringstream itemRow;
                // Compact positional rows keep a full item breakdown bounded:
                // [item id, item name, kind, produced, killed, lost].
                itemRow << '[' << item << ',' << AITelemetry::Record::quote(getItemNameByID(item))
                        << ",\"" << (isUnit(item) ? "unit" : "structure") << "\"," << produced << ','
                        << killed << ',' << lost << ']';
                itemRows.push_back(itemRow.str());
            }
        }

        for (const auto& player : players) {
            const auto* qbot = dynamic_cast<const QuantBot*>(player.get());
            const std::string playerClass = player->getPlayerclass();
            const char* controller = qbot ? "qbot"
                : playerClass == HUMANPLAYERCLASS ? "human"
                : playerClass == "SpectatorPlayer" ? "spectator" : "ai";
            const std::string aiType = analyticsAIType(playerClass);
            const std::string aiDifficulty = qbot ? qbot->getDifficultyName() : analyticsAIDifficulty(playerClass);
            std::ostringstream row;
            row << "{\"slot\":" << playerSlot++
                << ",\"player_id\":" << static_cast<int>(player->getPlayerID())
                << ",\"player_name\":" << AITelemetry::Record::quote(player->getPlayername())
                << ",\"house_slot\":" << h
                << ",\"house_id\":" << currentHouse->getHouseID()
                << ",\"house_name\":" << AITelemetry::Record::quote(getHouseNameByNumber(static_cast<HOUSETYPE>(h)))
                << ",\"team\":" << currentHouse->getTeamID()
                << ",\"controller\":\"" << controller << '"'
                << ",\"player_class\":" << AITelemetry::Record::quote(playerClass)
                << ",\"shared_house_players\":" << players.size();
            // The anonymous installation id goes on this client's own human row only: never on an
            // AI's, a remote player's (a multiplayer game is reported by its host) or the root.
            row << AnalyticsInstallID::playerRowField(
                player.get() == pLocalPlayer && std::string(controller) == "human",
                settings.general.analyticsInstallID);
            if (std::string(controller) == "ai" || qbot) {
                // A QuantBot's role can be switched in game (CMD_AI_SUPPORT_ROLE): report its live one.
                const auto* playerData = PlayerFactory::getByPlayerClass(playerClass);
                const AIRole role = qbot ? qbot->getRole()
                    : playerData != nullptr ? playerData->getRole() : AIRole::Both;
                row << ",\"ai_type\":" << AITelemetry::Record::quote(aiType)
                    << ",\"ai_support\":" << (role == AIRole::Builder ? "true" : "false")
                    << ",\"ai_role\":" << AITelemetry::Record::quote(aiRoleName(role));
                if (!aiDifficulty.empty())
                    row << ",\"ai_difficulty\":" << AITelemetry::Record::quote(aiDifficulty);
            }
            if (qbot) row << ",\"qbot_difficulty\":" << AITelemetry::Record::quote(aiDifficulty);
            if(gameInitSettings.getGameOptions().researchLab)
                row << ",\"tech_level\":" << currentHouse->getTechLevel()
                    << ",\"research_target\":" << currentHouse->getTechResearchTarget()
                    << ",\"research_remaining\":" << currentHouse->getTechResearchRemaining();

            if (finishedMatch) {
                const char* playerResult = (missionSkipped && player.get() == pLocalPlayer) ? "skipped"
                    : (!missionSkipped && winningTeam >= 0 && currentHouse->getTeamID() == winningTeam) ? "winner"
                    : currentHouse->isAlive() ? "alive" : "defeated";
                row << ",\"result\":\"" << playerResult << '"'
                    << ",\"final_credits\":" << currentHouse->getCredits()
                    << ",\"spice_harvested\":" << currentHouse->getHarvestedSpice().lround()
                    << ",\"units_built\":" << currentHouse->getNumBuiltUnits()
                    << ",\"structures_built\":" << currentHouse->getNumBuiltStructures()
                    << ",\"units_destroyed\":" << currentHouse->getNumDestroyedUnits()
                    << ",\"structures_destroyed\":" << currentHouse->getNumDestroyedStructures()
                    << ",\"units_lost\":" << unitsLost
                    << ",\"structures_lost\":" << structuresLost
                    << ",\"military_value\":" << currentHouse->getMilitaryValue()
                    << ",\"item_stats\":" << analyticsArray(itemRows);
                if (citySimulation_ && citySimulation_->isInitialized()) {
                    const auto& city = citySimulation_->getHouseState(currentHouse->getHouseID());
                    row << ",\"city_population\":" << city.getTotalPop() * DuneCity::CitySimulation::kPopDisplayMultiplier
                        << ",\"city_value\":" << city.avgLandValue
                        << ",\"city_tax_collected\":" << currentHouse->getCityTaxReceipts().lround()
                        << ",\"city_residential_population\":" << city.resPop * DuneCity::CitySimulation::kPopDisplayMultiplier
                        << ",\"city_commercial_population\":" << city.comPop * DuneCity::CitySimulation::kPopDisplayMultiplier
                        << ",\"city_industrial_population\":" << city.indPop * DuneCity::CitySimulation::kPopDisplayMultiplier
                        << ",\"city_unemployment_percent\":" << city.unemploymentRate
                        << ",\"city_residential_demand\":" << city.resValve
                        << ",\"city_commercial_demand\":" << city.comValve
                        << ",\"city_industrial_demand\":" << city.indValve;
                }
            }
            if (qbot && finishedMatch) {
                std::vector<std::string> unitRows;
                const auto& mix = qbot->getLastUnitMixBps();
                for (size_t i = 0; i < QuantBot::kMixItems.size(); ++i) {
                    const Uint32 item = QuantBot::kMixItems[i];
                    const auto& reward = currentHouse->getCombatReward(item);
                    const int built = currentHouse->getNumBuiltItems(item);
                    const int lost = currentHouse->getNumLostItems(item);
                    const int destroyed = currentHouse->getNumKilledItems(item);
                    const int64_t rewardMilli = reward.total();
                    const int64_t damageValueMilli = reward.damageMilli;
                    const int64_t killBonusMilli = reward.killBonusMilli;
                    const int64_t lostValue = int64_t(lost) * objectData.data[item][h].price;
                    std::ostringstream unit;
                    unit << "{\"item_id\":" << item
                         << ",\"item_name\":" << AITelemetry::Record::quote(getItemNameByID(item))
                         << ",\"target_weight_bps\":" << mix[i]
                         << ",\"built\":" << built
                         << ",\"lost\":" << lost
                         << ",\"destroyed\":" << destroyed
                         << ",\"reward_milli\":" << rewardMilli
                         << ",\"damage_value_milli\":" << damageValueMilli
                         << ",\"kill_bonus_milli\":" << killBonusMilli
                         << ",\"lost_value\":" << lostValue << '}';
                    unitRows.push_back(unit.str());
                }
                row << ",\"qbot_units\":" << analyticsArray(unitRows);
            }
            row << '}';
            playerRows.push_back(row.str());
        }
    }

    const std::string mapName = getBasename(gameInitSettings.getFilename(), true);
    std::ostringstream payload;
    payload << "{\"schema_version\":3"
#ifdef __EMSCRIPTEN__
            << ",\"client_runtime\":\"browser\""
#elif defined(DUNECITY_IOS)
            << ",\"client_runtime\":\"ios\""       // iPhone and iPad
#elif defined(__ANDROID__)
            << ",\"client_runtime\":\"android\""
#else
            << ",\"client_runtime\":\"native\""    // desktop
#endif
            << ",\"game_type\":" << AITelemetry::Record::quote(analyticsGameType(gameInitSettings.getGameType()))
            << ",\"game_version\":" << AITelemetry::Record::quote(VERSION)
            << ",\"map\":{\"name\":" << AITelemetry::Record::quote(mapName)
            << ",\"width\":" << (currentGameMap ? currentGameMap->getSizeX() : 0)
            << ",\"height\":" << (currentGameMap ? currentGameMap->getSizeY() : 0)
            << ",\"seed\":" << gameInitSettings.getRandomSeed() << '}'
            << ",\"mod\":{\"name\":" << AITelemetry::Record::quote(gameInitSettings.getModName()) << '}'
            << ",\"players\":" << analyticsArray(playerRows);
    if (isScenarioGameType(gameInitSettings.getGameType())) {
        const auto* campaign = gameInitSettings.cityCampaign();
        const bool razor = gameInitSettings.isRazorMissionsCampaign();
        const int mission = gameInitSettings.getMission();
        const char* campaignKind = campaign ? "dunecity"
            : razor ? "razor"
            : gameInitSettings.isReworkedCampaign() ? "reworked" : "original";
        payload << ",\"campaign\":{\"kind\":" << AITelemetry::Record::quote(campaignKind)
                << ",\"mission\":" << mission
                << ",\"total_missions\":" << (campaign ? campaign->count : razor ? RazorMissionsCampaign::kMissionCount : 9)
                << ",\"skipped\":" << (missionSkipped ? "true" : "false");
        if (campaign) {
            const char* mode = campaign->code == 'S' ? "sprawl"
                : campaign->code == 'U' || (campaign == &DuneCityCampaign::legacy && mission % 2 == 0)
                    ? "street_fight" : "build";
            payload << ",\"name\":" << AITelemetry::Record::quote(campaign->name)
                    << ",\"mode\":" << AITelemetry::Record::quote(mode)
                    << ",\"mission_name\":" << AITelemetry::Record::quote(DuneCityCampaign::missionName(gameInitSettings.getFilename()));
        } else if (razor) {
            payload << ",\"name\":" << AITelemetry::Record::quote(RazorMissionsCampaign::kSets[RazorMissionsCampaign::setOf(gameInitSettings.getFilename())].name)
                    << ",\"mission_name\":" << AITelemetry::Record::quote(RazorMissionsCampaign::missionName(gameInitSettings.getFilename(), false));
        }
        payload << '}';
    }
    if (finishedMatch) {
        const char* outcome = missionSkipped ? "skipped" : (finished ? "finished" : "abandoned");
        payload << ",\"outcome\":" << AITelemetry::Record::quote(outcome)
                << ",\"skipped\":" << (missionSkipped ? "true" : "false")
                << ",\"duration_cycles\":" << gameCycleCount
                << ",\"duration_seconds\":" << getGameTime() / 1000
                << ",\"winning_house\":" << winnerHouse
                << ",\"total_spice_harvested\":" << totalSpice
                << ",\"total_units_destroyed\":" << totalUnitsDestroyed
                << ",\"total_structures_destroyed\":" << totalStructuresDestroyed;
        if (isScenarioGameType(gameInitSettings.getGameType()) && !missionSkipped && won && pLocalHouse) {
            const int scoreLevel = (gameInitSettings.isDuneCityCampaign() || gameInitSettings.isRazorMissionsCampaign())
                ? gameInitSettings.getMission()
                : missionNumberToLevelNumber(gameInitSettings.getMission());
            const int localTeam = pLocalHouse->getTeamID();
            int campaignScore = scoreLevel * 45;
            double teamCredits = 0.0;
            for (int h = 0; h < NUM_HOUSES; ++h) {
                const House* currentHouse = house[h].get();
                if (!currentHouse || currentHouse->isNatives()) continue;
                if (currentHouse->getTeamID() != localTeam) {
                    campaignScore -= currentHouse->getDestroyedValue();
                } else {
                    campaignScore += currentHouse->getDestroyedValue();
                    teamCredits += currentHouse->getCredits();
                }
            }
            campaignScore += static_cast<int>(teamCredits) / 100;
            for (const StructureBase* pStructure : structureList) {
                if (pStructure->getOwner()->getTeamID() == localTeam) {
                    campaignScore += objectData.data[pStructure->getItemID()][pStructure->getOriginalHouseID()].price / 100;
                }
            }
            campaignScore -= (static_cast<int>(getGameTime() / 1000) / 60) + 1;
            payload << ",\"campaign_score\":" << campaignScore;
        }
    }
    payload << '}';
    return payload.str();
}

void Game::initReplay(const std::string& filename) {
    bReplay = true;

    IFileStream fs;

    if(fs.open(filename) == false) {
        THROW(io_error, "Error while opening '%s'!", filename);
    }

    // override local player name as it was when the replay was created
    localPlayerName = fs.readString();

    // read GameInitInfo
    GameInitSettings loadedGameInitSettings(fs);

    // load all commands
    cmdManager.load(fs);

    initGame(loadedGameInitSettings);
    // The local-only Spectate setting is deliberately absent from serialized settings.
    // An all-AI replay therefore has no local human seat to restore.
    if(!pLocalPlayer) {
        localObserver = true;
        gameInitSettings.setLocalSpectator(true);
        setupSpectatorView();
    }
}


void Game::processObjects()
{
    processTargetRequests();
    
    // Time pathfinding
    Uint64 pathStart = SDL_GetPerformanceCounter();
    processPathRequests();
    Uint64 pathEnd = SDL_GetPerformanceCounter();
    const double pathMs = getElapsedMs(pathStart, pathEnd);
    frameTiming.pathfindingMs += pathMs;
    frameTiming.pathfindingMsThisFrame += pathMs;

    {
        AITelemetry::PerformanceScope perfScope("objects.tiles",gameCycleCount);
        // Only tiles holding a dead-unit timer have anything to do; the rest of
        // Tile::update() was an early-out. Same per-tile work, same results.
        currentGameMap->updateActiveDeadUnitTiles();
    }

    // Time structure updates
    Uint64 structStart = SDL_GetPerformanceCounter();
    for(StructureBase* pStructure : structureList) {
        pStructure->revalidateMissionTarget();
        pStructure->update();
    }
    ZoneStructure::reconcileGarrisonOverflow();
    Uint64 structEnd = SDL_GetPerformanceCounter();
    const double structMs = getElapsedMs(structStart, structEnd);
    frameTiming.structuresMs += structMs;
    frameTiming.structuresMsThisFrame += structMs;

    if ((currentCursorMode == CursorMode_Placing) && selectedList.empty()) {
        setCursorMode(CursorMode_Normal);
    }

    // Formation upkeep before anything moves: membership ends and catch-up flags are decided
    // from this cycle's starting state, identically on every peer and after a load.
    FormationOrders::update();

    // Time unit updates
    Uint64 unitStart = SDL_GetPerformanceCounter();
    frameTiming.unitCount = unitList.size();
    for(UnitBase* pUnit : unitList) {
        pUnit->revalidateMissionTarget();
        pUnit->update();
    }
    Uint64 unitEnd = SDL_GetPerformanceCounter();
    const double unitMs = getElapsedMs(unitStart, unitEnd);
    frameTiming.unitsMs += unitMs;
    frameTiming.unitsMsThisFrame += unitMs;

    for(Bullet* pBullet : bulletList) {
        pBullet->update();
    }

    for(Explosion* pExplosion : explosionList) {
        pExplosion->update();
    }
}

void Game::processTargetRequests() {
    AITelemetry::PerformanceScope perfScope("objects.target_queue",gameCycleCount);
    if(targetRequestQueue.empty()) {
        return;
    }

    // MULTIPLAYER FIX (Issue #2): Removed time-based budget check
    // Now uses ONLY deterministic per-cycle request limit
    // Timing is still measured for profiling, but does NOT affect execution

    const Uint64 start = SDL_GetPerformanceCounter();  // PROFILING ONLY

    // Deterministic per-cycle limit (same on all clients regardless of performance)
    // Target acquisition is fast (~0.05ms each), so we can process many per cycle
    static constexpr int TargetRequestsPerCycle = 50;  // ~2.5ms budget at 0.05ms each
    
    int processedCount = 0;
    while(!targetRequestQueue.empty() && processedCount < TargetRequestsPerCycle) {
        TargetRequest request = targetRequestQueue.front();
        targetRequestQueue.pop_front();
        pendingTargetRequestIds.erase(request.objectId);

        ObjectBase* obj = objectManager.getObject(request.objectId);
        auto* unit = (obj != nullptr && obj->isAUnit()) ? static_cast<UnitBase*>(obj) : nullptr;
        if(unit != nullptr) {
            unit->revalidateMissionTarget();
            unit->resolvePendingTargetRequest();
        }

        processedCount++;
    }
    
    const Uint64 end = SDL_GetPerformanceCounter();  // PROFILING ONLY
    const double elapsedMs = getElapsedMs(start, end);  // PROFILING ONLY
    
    // MULTIPLAYER TELEMETRY: Log synchronization info and queue starvation warnings
    if(pNetworkManager != nullptr && processedCount > 0) {
        // Log every 10 seconds to verify synchronization
        if((gameCycleCount % MILLI2CYCLES(10000)) == 0) {
            SDL_Log("[MP-Sync Cycle %d] Targets: %d, Queue: %zu, Time: %.2fms",
                    gameCycleCount,
                    processedCount,
                    targetRequestQueue.size(),
                    elapsedMs);
        }
    }
    
    // Queue starvation warning (deterministic across clients)
    if(!targetRequestQueue.empty() && processedCount >= TargetRequestsPerCycle) {
        // Log every 5 seconds if queue is growing
        if((gameCycleCount % MILLI2CYCLES(5000)) == 0 && targetRequestQueue.size() > 50) {
            SDL_Log("[MP-Sync WARNING Cycle %d] Target queue may be starved: %zu requests pending",
                    gameCycleCount, targetRequestQueue.size());
        }
    }
}

void Game::recordPathTokens(size_t totalTokens) {
    const size_t lastIndex = frameTiming.pathTokenHistogram.size() - 1;
    for(size_t i = 0; i < PathTokenBucketBounds.size(); ++i) {
        if(totalTokens < PathTokenBucketBounds[i]) {
            frameTiming.pathTokenHistogram[i]++;
            return;
        }
    }
    frameTiming.pathTokenHistogram[lastIndex]++;
}

void Game::recordCompletedPathTokens(size_t totalTokens) {
    frameTiming.tokensPerCompletedPathStats.add(static_cast<double>(totalTokens));
    if(totalTokens < frameTiming.minTokensPerCompletedPath) {
        frameTiming.minTokensPerCompletedPath = totalTokens;
    }
    if(totalTokens > frameTiming.maxTokensPerCompletedPath) {
        frameTiming.maxTokensPerCompletedPath = totalTokens;
    }
}

void Game::recordFailedPathTokens(size_t totalTokens) {
    frameTiming.tokensPerFailedPathStats.add(static_cast<double>(totalTokens));
    if(totalTokens < frameTiming.minTokensPerFailedPath) {
        frameTiming.minTokensPerFailedPath = totalTokens;
    }
    if(totalTokens > frameTiming.maxTokensPerFailedPath) {
        frameTiming.maxTokensPerFailedPath = totalTokens;
    }
}

void Game::logPathInstrumentationIfNeeded() {
    constexpr Uint32 kInstrumentationInterval = MILLI2CYCLES(30 * 1000);
    if(gameCycleCount - lastPathInstrumentationLogCycle < kInstrumentationInterval) {
        return;
    }

    lastPathInstrumentationLogCycle = gameCycleCount;

    size_t hits = frameTiming.pathReuseHitsWindow;
    size_t misses = frameTiming.pathReuseMissesWindow;
    size_t totalChecks = hits + misses;

    frameTiming.totalPathReuseHits += hits;
    frameTiming.totalPathReuseMisses += misses;

    frameTiming.pathReuseHitsWindow = 0;
    frameTiming.pathReuseMissesWindow = 0;

    const auto poolStats = AStarSearch::getPoolUsageStats();
    const double reuseRate = (totalChecks > 0)
        ? (100.0 * static_cast<double>(hits) / static_cast<double>(totalChecks))
        : 0.0;

    const int mapSize = (currentGameMap != nullptr)
        ? currentGameMap->getSizeX()
        : 0;

    logPerformance("[PathInstrumentation] Cycle %u | Map: %dx%d | Reuse: %zu/%zu (%.1f%%) | Pool hits=%zu grow=%zu fallback=%zu | Pool usage=%zu/%zu",
                   gameCycleCount, mapSize, mapSize, hits, totalChecks, reuseRate,
                   poolStats.reuseHits, poolStats.bufferExpansions, poolStats.fallbackAllocs,
                   poolStats.buffersInUse, poolStats.totalBuffers);
    
    // Log path invalidation reasons
    if(misses > 0) {
        logPerformance("[PathInvalidation] DestChanged=%zu HuntTooFar=%zu Blocked=%zu",
                       frameTiming.pathInvalidDestChanged,
                       frameTiming.pathInvalidHuntTooFar,
                       frameTiming.pathInvalidBlocked);
        
        // Reset counters
        frameTiming.pathInvalidDestChanged = 0;
        frameTiming.pathInvalidHuntTooFar = 0;
        frameTiming.pathInvalidBlocked = 0;
    }
    
    // Log movement pause reasons (for debugging stuttering)
    uint64_t totalPauses = frameTiming.pauseWaitingForPath + frameTiming.pauseWaitingForBlocker +
                           frameTiming.pauseRecalcCooldown + frameTiming.pauseTurningToFace;
    if(totalPauses > 0) {
        logPerformance("[MovementPauses] Total=%llu | WaitPath=%llu WaitBlocker=%llu RecalcCD=%llu Turning=%llu",
                       totalPauses,
                       frameTiming.pauseWaitingForPath,
                       frameTiming.pauseWaitingForBlocker,
                       frameTiming.pauseRecalcCooldown,
                       frameTiming.pauseTurningToFace);
        
        // Reset counters
        frameTiming.pauseWaitingForPath = 0;
        frameTiming.pauseWaitingForBlocker = 0;
        frameTiming.pauseRecalcCooldown = 0;
        frameTiming.pauseTurningToFace = 0;
    }
}

void Game::finishPathJob(PathJob& job, UnitBase* unit, PathJobOutcome outcome) {
    // One place closes a request, so the invariant "a pending id is either queued
    // or active, never both and never neither" cannot drift.
    job.search.reset();
    if(outcome == PathJobOutcome::Applied) {
        ++pathResultsApplied;
    }
    if(outcome == PathJobOutcome::Requeued) {
        ++pathRequestsRequeued;
        // The id stays pending and the unit's flag stays set: this is the same
        // request continuing, now at the back of the queue. Going through the
        // queue rather than restarting in place is what bounds the work a unit
        // with changing orders can take from everyone else.
        pathRequestQueue.push_back({job.objectId});
        return;
    }
    if(outcome == PathJobOutcome::Cancelled) ++pathRequestsCancelled;
    pendingPathRequestIds.erase(job.objectId);
    if(unit != nullptr) {
        unit->markPathRequestFinished();
    }
}

void Game::collectPathBatch(size_t& startsThisCycle) {
    // Suspended jobs keep their slots and their order, so a long search cannot be
    // starved by a stream of new requests, and new requests enter in queue order.
    while(activePathJobs.size() < kPathBatchSize
          && startsThisCycle < kMaxPathStartsPerCycle
          && !pathRequestQueue.empty()) {
        const PathRequest request = pathRequestQueue.front();
        pathRequestQueue.pop_front();
        ++startsThisCycle;

        // The id stays in pendingPathRequestIds for as long as the request is
        // active. queuePathRequest() keys off that set and UnitBase::update() keys
        // off pathRequestQueued, so neither can add a second request for a unit
        // that already has one in flight.
        ObjectBase* obj = objectManager.getObject(request.objectId);
        auto* unit = (obj != nullptr && obj->isAUnit()) ? static_cast<UnitBase*>(obj) : nullptr;
        if(unit == nullptr) {
            pendingPathRequestIds.erase(request.objectId);
            continue;
        }

        unit->revalidateMissionTarget();
        // Main-thread precheck: destination resolution, the HUNT reachability rule
        // and the lazy terrain-connectivity cache it consults all stay here.
        UnitBase::PathRequestStats stats;
        Coord destinationCoord;
        if(!unit->beginPathRequest(stats, destinationCoord)) {
            auto& perf = AITelemetry::log();
            const int owner = unit->getOwner() ? unit->getOwner()->getHouseID() : -1;
            perf.performance(gameCycleCount,owner,
                stats.invalidDestination ? "path.invalid_nodes" : "path.failed_nodes",0,unit->getItemID(),false);
            frameTiming.pathsProcessedThisCycle++;
            frameTiming.totalPathsProcessedThisFrame++;
            frameTiming.totalPathsProcessed++;
            pendingPathRequestIds.erase(request.objectId);
            unit->markPathRequestFinished();
            continue;  // No nodes charged, and the request is finished.
        }

        PathJob job;
        job.objectId = request.objectId;
        job.destinationCoord = destinationCoord;
        job.inputs = unit->capturePathInputs();
        job.search.reset(new AStarSearch(currentGameMap, unit, unit->getLocation(),
                                         destinationCoord, AStarSearch::Resumable{}));
        // Asserted rather than assumed: for as long as this job is active the unit
        // holds its pending flag, so neither update() nor queuePathRequest() can
        // add a second request for it. Anything that cleared the flag earlier in
        // the unit's own update cannot reopen that window.
        unit->markPathRequestActive();
        ++pathRequestsStarted;
        activePathJobs.push_back(std::move(job));
    }
}

void Game::processPathRequests() {
    frameTiming.pathsProcessedThisCycle = 0;
    frameTiming.pathfindingMsThisCycle = 0.0;
    frameTiming.pathTokensThisCycle = 0;
    if(pathRequestQueue.empty() && activePathJobs.empty()) {
        frameTiming.pathsPerCycleStats.add(0.0);
        frameTiming.pathTokensPerCycleStats.add(0.0);
        logPathInstrumentationIfNeeded();
        return;
    }

    // MULTIPLAYER FIX (Issue #1): Removed time-based budget checks
    // Now uses ONLY deterministic token budget for multiplayer synchronization
    // Timing is still measured for profiling, but does NOT affect execution

    const Uint64 start = SDL_GetPerformanceCounter();  // PROFILING ONLY

    // Track queue depth
    const int queueDepth = static_cast<int>(pathRequestQueue.size());
    if(queueDepth > frameTiming.maxPathQueueLength) {
        frameTiming.maxPathQueueLength = queueDepth;
    }

    // PHASE 1: NEGOTIATED TOKEN BUDGET WITH CARRY-OVER (single-player only)
    // Start at 15k tokens/cycle, adapt between 5k-25k based on FPS
    // NEVER scale UP aggressively (that caused the freeze!)
    // Carry-over is DISABLED in multiplayer to prevent desync
    
    // Calculate budget with carry-over (capped at kHardCap)
    // Note: carryOverTokens is always 0 in multiplayer
    size_t budget = std::min<size_t>(
        negotiatedBudget + carryOverTokens,
        kHardCap
    );
    carryOverTokens = 0;  // Reset for this cycle
    
    size_t tokensRemaining = budget;
    size_t tokensUsedThisCycle = 0;
    
    // STRICT NODE BUDGET (recommendation 4)
    // A whole search can close far more nodes than one cycle's budget: the
    // MAX_NODES_CHECKED threshold only stops neighbour expansion, after which the
    // frontier still has to be drained. So searches are sliced instead of run to
    // completion, and no slice is ever allowed to exceed what is left.
    //
    // The schedule is simulation state, not a scheduling convenience: a fixed
    // batch is collected in queue order, each member is given its quota before
    // any work starts, and results are applied in that same order. A worker count
    // can therefore only change wall time, never which nodes get spent or in what
    // order paths are handed back.
    size_t startsThisCycle = 0;
    for(size_t round = 0; round < kMaxPathRoundsPerCycle && tokensRemaining > 0; ++round) {
        collectPathBatch(startsThisCycle);
        if(activePathJobs.empty()) {
            break;
        }

        // Deterministic quotas: an even split of what is left, with the remainder
        // going to the earliest jobs. The sum is exactly tokensRemaining, so the
        // batch cannot overshoot even if every job uses all of its quota.
        const size_t batch = activePathJobs.size();
        std::vector<size_t> quotas(batch, tokensRemaining / batch);
        for(size_t i = 0; i < tokensRemaining % batch; ++i) {
            quotas[i] += 1;
        }

        std::vector<AStarSearch::Status> status(batch, AStarSearch::Status::Completed);
        std::vector<size_t> closed(batch, 0);
        std::vector<Uint64> elapsed(batch, 0);
        std::vector<UnitBase*> units(batch, nullptr);

        // PASS 1 (main thread, every slot): resolve and validate inputs.
        //
        // This has to happen for all slots before any step runs, because it is the
        // part that is not read-only: resolvePathDestination() reaches through
        // ObjectPointer::getObjPointer(), which clears its own cached id when the
        // target has gone, and the lazy terrain-connectivity cache behind the HUNT
        // rule is built here too. After this pass a slot either holds a search that
        // can be advanced against a read-only world, or is marked for collection.
        for(size_t i = 0; i < batch; ++i) {
            PathJob& job = activePathJobs[i];
            ObjectBase* obj = objectManager.getObject(job.objectId);
            auto* unit = (obj != nullptr && obj->isAUnit()) ? static_cast<UnitBase*>(obj) : nullptr;
            units[i] = unit;
            if(unit == nullptr || job.search == nullptr) {
                continue;  // Collected below as a cancellation.
            }

            // Cross-tick input validation.
            //
            // A global geometry bump or an unrelated unit moving does NOT discard
            // the frontier. That counter moves whenever anyone anywhere builds or
            // loses blocking geometry -- measured at roughly every 2.4 cycles on a
            // busy city map -- and restarting on it meant no cross-tick search
            // ever finished: 170 restarts and 450k wasted nodes per slot, zero
            // late completions, ~950 requests queued. Costs in a retained frontier
            // may reflect slightly older observations of the map, which is the
            // normal approximation for a plan that spans world updates; the route
            // is probed before the unit commits to it and revalidated per step
            // while it walks, and cached passability is refreshed per slice.
            //
            // What does invalidate the plan is the request itself changing. Then
            // the answer being computed is to a question nobody asked any more, so
            // it is discarded and the unit's current request goes to the BACK of
            // the queue. Requeueing rather than restarting in place means a unit
            // whose orders keep changing cannot hold a slot or spend the budget on
            // abandoned frontiers, and a stale order can never be applied.
            unit->revalidateMissionTarget();
            const UnitBase::PathInputFingerprint current = unit->capturePathInputs();
            const Uint32 difference = current.differenceMask(job.inputs);
            job.restartReasons |= difference;
            if((difference & UnitBase::PathInputFingerprint::RestartForcingMask) != 0) {
                job.search.reset();
                job.requeue = true;
                continue;  // Collected below; nothing more is charged to it.
            }

        }

        // PASS 2 (dispatchable): advance the owned frontiers. Each task touches
        // only its own search's scratch and reads the world; quotas and order were
        // fixed above, so a worker count or a completion order cannot change any
        // outcome. The whole batch is joined before anything mutates the world.
        std::vector<std::function<void()>> slices;
        slices.reserve(batch);
        std::vector<size_t> sliceSlots;
        sliceSlots.reserve(batch);
        for(size_t i = 0; i < batch; ++i) {
            if(units[i] == nullptr || activePathJobs[i].search == nullptr) continue;
            sliceSlots.push_back(i);
        }
        for(const size_t slot : sliceSlots) {
            slices.push_back([this, slot, &status, &closed, &elapsed, &units, &quotas] {
                PathJob& job = activePathJobs[slot];
                const Uint64 sliceStart = SDL_GetPerformanceCounter();
                status[slot] = job.search->step(currentGameMap, units[slot],
                                                quotas[slot], quotas[slot] + kPathIterationSlack);
                // Measured only for telemetry; never read by a decision.
                elapsed[slot] = SDL_GetPerformanceCounter() - sliceStart;
                closed[slot] = job.search->getNodesClosedLastStep();
            });
        }
        PathWorkerPool::instance().runBatch(slices);
        for(const size_t slot : sliceSlots) {
            activePathJobs[slot].chargedNodes += closed[slot];
        }

        // Collect in the same fixed order: charge every node actually spent, then
        // apply finished searches. Unused quota is only redistributed by the next
        // round, after the whole batch has been collected.
        auto& perf = AITelemetry::log();
        size_t usedThisRound = 0;
        for(size_t i = 0; i < batch; ++i) {
            PathJob& job = activePathJobs[i];
            UnitBase* unit = units[i];
            usedThisRound += closed[i];

            frameTiming.pathTokensThisCycle += closed[i];
            frameTiming.pathTokensThisFrame += closed[i];
            frameTiming.totalPathTokens += closed[i];
            tokensUsedThisCycle += closed[i];

            if(unit == nullptr || job.search == nullptr) {
                finishPathJob(job, unit, job.requeue ? PathJobOutcome::Requeued : PathJobOutcome::Cancelled);
                continue;
            }
            if(status[i] == AStarSearch::Status::Running) {
                continue;  // Keeps its slot and its place in the order.
            }

            UnitBase::PathRequestStats stats;
            stats.nodesExpanded = job.chargedNodes;
            unit->applyPathResult(job.search->getFoundPath(), job.destinationCoord,
                                  job.inputs.pathingRevision, stats);
            job.search.reset();
            finishPathJob(job, unit, PathJobOutcome::Applied);

            const int owner = unit->getOwner() ? unit->getOwner()->getHouseID() : -1;
            perf.performance(gameCycleCount,owner,"path.search",static_cast<int64_t>(getElapsedMs(0,elapsed[i])*1000),unit->getItemID());
            perf.performance(gameCycleCount,owner,stats.invalidDestination ? "path.invalid_nodes" : stats.pathFound ? "path.found_nodes" : "path.failed_nodes",stats.nodesExpanded,unit->getItemID(),false);
            if(job.restarts > 0) {
                perf.performance(gameCycleCount,owner,"path.restarts",job.restarts,unit->getItemID(),false);
            }

            frameTiming.pathsProcessedThisCycle++;
            frameTiming.totalPathsProcessedThisFrame++;
            frameTiming.totalPathsProcessed++;
            recordPathTokens(stats.nodesExpanded);
            if(!stats.invalidDestination) {
                if(stats.pathFound) {
                    recordCompletedPathTokens(stats.nodesExpanded);
                } else {
                    frameTiming.pathsFailedThisFrame++;
                    frameTiming.totalPathsFailed++;
                    recordFailedPathTokens(stats.nodesExpanded);
                }
            }
        }

        if(frameTiming.pathTokensThisCycle > frameTiming.maxPathTokensPerCycle) {
            frameTiming.maxPathTokensPerCycle = frameTiming.pathTokensThisCycle;
        }

        // Drop finished and cancelled jobs, preserving the order of the rest.
        activePathJobs.erase(std::remove_if(activePathJobs.begin(), activePathJobs.end(),
            [](const PathJob& job) { return job.search == nullptr; }), activePathJobs.end());

        tokensRemaining -= std::min(usedThisRound, tokensRemaining);
    }

    auto& perf = AITelemetry::log();
    perf.performance(gameCycleCount,-1,"path.nodes",tokensUsedThisCycle,-1,false);
    perf.performance(gameCycleCount,-1,"path.effective_budget",budget,-1,false);
    perf.performance(gameCycleCount,-1,"path.budget_overshoot",tokensUsedThisCycle > budget ? tokensUsedThisCycle-budget : 0,-1,false);
    perf.performance(gameCycleCount,-1,"path.queue",pathRequestQueue.size(),-1,false);
    perf.performance(gameCycleCount,-1,"path.suspended",activePathJobs.size(),-1,false);

    // PHASE 1.2: BANK UNUSED TOKENS FOR NEXT CYCLE
    // MULTIPLAYER FIX: Disable carry-over in multiplayer to prevent desync
    // Carry-over can accumulate drift if pathfinding is even slightly non-deterministic
    if (tokensUsedThisCycle < budget && pNetworkManager == nullptr) {
        // Bank unused tokens (capped at kDebtCap) - SINGLE-PLAYER ONLY
        carryOverTokens = std::min<size_t>(
            kDebtCap,
            budget - tokensUsedThisCycle
        );
    } else if(pNetworkManager != nullptr) {
        // Multiplayer: Always discard unused tokens to maintain sync
        carryOverTokens = 0;
    }
    
    // DESYNC DETECTION: Log token usage on specific cycles for debugging
    if(pNetworkManager != nullptr && (gameCycleCount % 375 == 0)) {
        SDL_Log("[DESYNC DEBUG] Cycle %d: budget=%zu, tokensUsed=%zu, carryOver=%zu (always 0 in MP), queue=%zu",
                gameCycleCount, negotiatedBudget, tokensUsedThisCycle, carryOverTokens, pathRequestQueue.size());
    }
    
    // Track token budget exhaustion
    if (tokensRemaining == 0 && !pathRequestQueue.empty()) {
        frameTiming.tokenBudgetExhaustedCount++;
    }
    
    const Uint64 end = SDL_GetPerformanceCounter();  // PROFILING ONLY
    frameTiming.pathfindingMsThisCycle = getElapsedMs(start, end);  // PROFILING ONLY
    
    // Record cycle statistics
    frameTiming.pathsPerCycleStats.add(static_cast<double>(frameTiming.pathsProcessedThisCycle));
    frameTiming.pathTokensPerCycleStats.add(static_cast<double>(frameTiming.pathTokensThisCycle));
    
    // Track max tokens per frame
    if(frameTiming.pathTokensThisFrame > frameTiming.maxPathTokensPerFrame) {
        frameTiming.maxPathTokensPerFrame = frameTiming.pathTokensThisFrame;
    }
    
    // Track max per-cycle values (PROFILING ONLY - does not affect gameplay)
    if(frameTiming.pathfindingMsThisCycle > frameTiming.maxPathfindingMsPerCycle) {
        frameTiming.maxPathfindingMsPerCycle = frameTiming.pathfindingMsThisCycle;
    }
    if(frameTiming.pathsProcessedThisCycle > frameTiming.maxPathsPerCycle) {
        frameTiming.maxPathsPerCycle = frameTiming.pathsProcessedThisCycle;
    }
    
    // MULTIPLAYER TELEMETRY: Log synchronization info
    if(pNetworkManager != nullptr && frameTiming.pathsProcessedThisCycle > 0) {
        // Log every 10 seconds to verify synchronization
        if((gameCycleCount % MILLI2CYCLES(10000)) == 0) {
            SDL_Log("[MP-Sync Cycle %d] Budget: %zu (carry: %zu), Paths: %d, Tokens Used: %zu, Queue: %zu",
                    gameCycleCount,
                    negotiatedBudget,
                    carryOverTokens,
                    frameTiming.pathsProcessedThisCycle,
                    frameTiming.pathTokensThisCycle,
                    pathRequestQueue.size());
        }
    }

    logPathInstrumentationIfNeeded();
}


void Game::requestLowerBudget(int steps) {
    // PHASE 1.4: REQUEST LOWER BUDGET VIA NETWORK COMMAND
    SDL_Log("[PathBudget] requestLowerBudget triggered (current=%zu, steps=%d)",
            negotiatedBudget, steps);
    
    // Calculate target: reduce by steps × 500
    // Examples:
    //   1 step: 15k → 14.5k (gradual reduction)
    //   4 steps: 15k → 13k (aggressive FPS recovery)
    size_t reduction = steps * 500;
    size_t targetBudget;
    if (negotiatedBudget > kMinBudget + reduction) {
        targetBudget = negotiatedBudget - reduction;
    } else {
        targetBudget = kMinBudget;  // Floor at minimum (8k)
    }
    
    targetBudget = std::clamp(targetBudget, kMinBudget, kMaxBudget);
    
    // Don't request if already at minimum
    if (targetBudget >= negotiatedBudget) {
        SDL_Log("[PathBudget] Already at minimum (%zu tokens/cycle)", negotiatedBudget);
        return;
    }
    
    SDL_Log("[PathBudget] Requesting reduction: %zu -> %zu tokens/cycle (%d steps × 500)",
            negotiatedBudget, targetBudget, steps);
    logPerformance("[BUDGET CHANGE] Cycle %d: Requesting reduction %zu -> %zu tokens/cycle (%d steps × 500, queue=%zu)",
            gameCycleCount, negotiatedBudget, targetBudget, steps, pathRequestQueue.size());
    
    // In single-player, apply immediately
    if (pNetworkManager == nullptr) {
        negotiatedBudget = targetBudget;
        carryOverTokens = 0;  // Reset carry-over on budget change
        lastBudgetAction = BudgetAction::DECREASED;  // Track emergency drop for anti-oscillation
        SDL_Log("[PathBudget] Applied immediately (single-player)");
        logPerformance("[BUDGET CHANGE] Cycle %d: Applied immediately - new budget=%zu", 
                gameCycleCount, negotiatedBudget);
        return;
    }
    
    // In multiplayer, use the proper budget negotiation system
    // Only the host can broadcast budget changes
    if(pNetworkManager->isServer()) {
        // HOST: Broadcast the change to all clients
        SDL_Log("[PathBudget] Host broadcasting budget reduction: %zu -> %zu", 
                negotiatedBudget, targetBudget);
        lastBudgetAction = BudgetAction::DECREASED;  // Track emergency drop for anti-oscillation
        broadcastBudgetChange(targetBudget);
    } else {
        // CLIENT: This shouldn't happen - clients don't request budget changes
        // Budget changes are driven by the host's decision logic
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
            "[PathBudget] Client called requestLowerBudget() - ignoring (host controls budget in multiplayer)");
        logPerformance("[PathBudget] Cycle %d: Client incorrectly called requestLowerBudget() - ignoring",
                gameCycleCount);
    }
}

// MULTIPLAYER BUDGET NEGOTIATION IMPLEMENTATION

void Game::checkBudgetAdjustment() {
    if(isSpectating()) return;
    if(pNetworkManager != nullptr && !pNetworkManager->isServer()) {
        // CLIENT: Send stats ONE CYCLE BEFORE the check interval
        // This ensures the host has fresh data when it makes its decision
        if((gameCycleCount + 1) % kBudgetCheckInterval == 0 && frameTiming.frameCount > 0) {
            const double avgFps = (frameTiming.frameCount * 1000.0 / frameTiming.totalMs);
            
            // Send the budget we'll have at decision time (next cycle), not current budget
            // This avoids false DESYNC detection when a budget change is pending
            size_t budgetAtDecisionTime = negotiatedBudget;
            for (const auto& pending : pendingBudgetChanges) {
                if (pending.applyCycle == gameCycleCount + 1) {
                    budgetAtDecisionTime = pending.newBudget;
                    break;  // Use the first pending change for next cycle
                }
            }
            
            sendStatsToHost(avgFps, frameTiming.simMsAvg, pathRequestQueue.size(), budgetAtDecisionTime);
        }
    }
    else if(gameCycleCount % kBudgetCheckInterval == 0 && frameTiming.frameCount > 0) {
        const double avgFps = (frameTiming.frameCount * 1000.0 / frameTiming.totalMs);
        
        if(pNetworkManager != nullptr && pNetworkManager->isServer()) {
            // HOST: Make decision based on collected stats + handle missing stats
            // At this point, client stats from (cycle - 1) have arrived
            makeHostBudgetDecision();
        } else {
            // SINGLE-PLAYER: Apply adjustment immediately
            applySinglePlayerBudgetAdjustment(avgFps);
        }
    }
}

void Game::applySinglePlayerBudgetAdjustment(float avgFps) {
    // VSync-compatible thresholds: 50/55/58 FPS for decrease, 59.5 FPS for increase
    const double fpsIncreaseThreshold = 59.5;
    const double fpsDecreaseThresholdModerate = 58.0;
    const double fpsDecreaseThresholdAggressive = 55.0;
    const double fpsDecreaseThresholdSevere = 50.0;

    // Pathfinding's own cost over the interval — the same measure the raise
    // branch below already uses to block increases. Reductions now consult it
    // too, so an AI or city-simulation stall cannot shrink the path budget and
    // starve unit movement. Single-player only; see kPathReductionFloorMs.
    const double avgPathfindingMs = (frameTiming.frameCount > 0)
        ? (frameTiming.pathfindingMs / frameTiming.frameCount)
        : 0.0;
    if(PathBudgetSync::shouldHoldBudgetDespiteLowFps(
           avgFps, avgPathfindingMs, fpsDecreaseThresholdModerate, kPathReductionFloorMs)) {
        SDL_Log("[PathBudget] Cycle %d: FPS=%.1f low but pathfinding only %.1fms/frame "
                "(floor %.1fms) - holding budget at %zu, cost is elsewhere",
                gameCycleCount, avgFps, avgPathfindingMs, kPathReductionFloorMs, negotiatedBudget);
        logPerformance("[PathBudget] Cycle %d: FPS=%.1f low but pathfinding only %.1fms/frame "
                "(floor %.1fms) - holding budget at %zu, cost is elsewhere",
                gameCycleCount, avgFps, avgPathfindingMs, kPathReductionFloorMs, negotiatedBudget);
        lastBudgetAction = BudgetAction::NONE;
        return;
    }

    // DROP: Three-tier reduction based on severity
    if(avgFps < fpsDecreaseThresholdSevere && negotiatedBudget > kMinBudget) {
        // Severe lag: massive reduction
        size_t oldBudget = negotiatedBudget;
        requestLowerBudget(8);  // Reduce by 4k (8 × 500)
        
        SDL_Log("[PathBudget] Cycle %d: Average FPS below 50: %.1f FPS - reducing budget severely (8 steps × 500) %zu -> %zu", 
                gameCycleCount, avgFps, oldBudget, negotiatedBudget);
        logPerformance("[PathBudget] Cycle %d: Average FPS below 50: %.1f FPS - reducing budget severely %zu -> %zu", 
                gameCycleCount, avgFps, oldBudget, negotiatedBudget);
        
        lastBudgetAction = BudgetAction::DECREASED;
        logFrameTiming();
    }
    else if(avgFps < fpsDecreaseThresholdAggressive && negotiatedBudget > kMinBudget) {
        // Aggressive lag: strong reduction
        size_t oldBudget = negotiatedBudget;
        requestLowerBudget(4);  // Reduce by 2k (4 × 500)
        
        SDL_Log("[PathBudget] Cycle %d: Average FPS below 55: %.1f FPS - reducing budget aggressively (4 steps × 500) %zu -> %zu", 
                gameCycleCount, avgFps, oldBudget, negotiatedBudget);
        logPerformance("[PathBudget] Cycle %d: Average FPS below 55: %.1f FPS - reducing budget aggressively %zu -> %zu", 
                gameCycleCount, avgFps, oldBudget, negotiatedBudget);
        
        lastBudgetAction = BudgetAction::DECREASED;
        logFrameTiming();
    }
    else if(avgFps < fpsDecreaseThresholdModerate && negotiatedBudget > kMinBudget) {
        // Moderate lag: gentle reduction
        size_t oldBudget = negotiatedBudget;
        requestLowerBudget(2);  // Reduce by 1k (2 × 500)
        
        SDL_Log("[PathBudget] Cycle %d: Average FPS below 58: %.1f FPS - reducing budget moderately (2 steps × 500) %zu -> %zu", 
                gameCycleCount, avgFps, oldBudget, negotiatedBudget);
        logPerformance("[PathBudget] Cycle %d: Average FPS below 58: %.1f FPS - reducing budget moderately %zu -> %zu", 
                gameCycleCount, avgFps, oldBudget, negotiatedBudget);
        
        lastBudgetAction = BudgetAction::DECREASED;
        logFrameTiming();
    }
    // RAISE: If average FPS stable at 59.5+ AND pathfinding isn't consuming too much time
    else if(avgFps >= fpsIncreaseThreshold && negotiatedBudget < kMaxBudget) {
        // ANTI-OSCILLATION: Don't increase if we just increased last cycle
        // This ensures at least 2 intervals (12 seconds) between increases
        if(lastBudgetAction == BudgetAction::INCREASED) {
            SDL_Log("[PathBudget] Cycle %d: Skipping increase - just increased last check (anti-oscillation)", 
                    gameCycleCount);
            logPerformance("[PathBudget] Cycle %d: Skipping increase - stabilizing after last increase", 
                    gameCycleCount);
            lastBudgetAction = BudgetAction::NONE;  // Reset for next cycle
            return;
        }
        
        const size_t queueDepth = pathRequestQueue.size();

        // avgPathfindingMs is computed once above and shared with the reduction
        // gate; it is still frameTiming.pathfindingMs (cumulative) averaged over
        // the interval's frames, not a single frame's cost.

        // Safety check: don't increase if pathfinding is already eating too much time
        if(avgPathfindingMs > 10.0) {
            SDL_Log("[PathBudget] Cycle %d: FPS=%.1f but pathfinding time too high (%.1fms) - blocking budget increase", 
                    gameCycleCount, avgFps, avgPathfindingMs);
            logPerformance("[PathBudget] Cycle %d: FPS=%.1f but pathfinding time too high (%.1fms) - blocking budget increase", 
                    gameCycleCount, avgFps, avgPathfindingMs);
            lastBudgetAction = BudgetAction::NONE;
        } else {
            // KEY INSIGHT: High queue + good FPS = we have CPU headroom to drain the queue!
            // Use consistent 500 token increments with 12-second spacing to prevent oscillation
            size_t oldBudget = negotiatedBudget;
            size_t increaseAmount = 500;  // Always 500, but with anti-oscillation delay
            const char* increaseReason = (queueDepth > 300) ? "queue>300" : "queue<=300";
            
            size_t newBudget = std::min<size_t>(negotiatedBudget + increaseAmount, kMaxBudget);
            
            SDL_Log("[PathBudget] Cycle %d: %s FPS>=59.5 (%.1f) pathfinding=%.1fms queue=%zu - increasing budget %zu -> %zu", 
                    gameCycleCount, increaseReason, avgFps, avgPathfindingMs, queueDepth, oldBudget, newBudget);
            logPerformance("[BUDGET CHANGE] Cycle %d: %s - %zu -> %zu tokens/cycle (FPS=%.1f, pathfinding=%.1fms, queue=%zu)",
                    gameCycleCount, increaseReason, oldBudget, newBudget, avgFps, avgPathfindingMs, queueDepth);
            
            negotiatedBudget = newBudget;
            carryOverTokens = 0;  // Reset carry-over when budget changes
            lastBudgetAction = BudgetAction::INCREASED;  // Track action
            
            SDL_Log("[PathBudget] Applied immediately - new budget=%zu", negotiatedBudget);
            logPerformance("[BUDGET CHANGE] Cycle %d: Applied immediately - new budget=%zu", 
                    gameCycleCount, negotiatedBudget);
        }
    }
    // NOTE: Don't reset lastBudgetAction when FPS is stable (60-80)!
    // We need to preserve the action state for anti-oscillation to work.
    // lastBudgetAction is only reset after we've skipped an increase cycle.
}

void Game::sendStatsToHost(float avgFps, float simMsAvg, size_t queueDepth, size_t currentBudget) {
    if(pNetworkManager == nullptr) {
        return;  // Single-player, nothing to send
    }
    
    // Host doesn't need to send stats to itself (it computes them locally in makeHostBudgetDecision)
    if(pNetworkManager->isServer()) {
        return;  // Host, nothing to send
    }
    
    // LOGGING: Outbound stats to host (before sending)
    SDL_Log("[PathBudget CLIENT] → OUTBOUND to host: FPS=%.1f, SimAvg=%.2fms, queue=%zu, budget=%zu (cycle %d)",
            avgFps, simMsAvg, queueDepth, currentBudget, gameCycleCount);
    logPerformance("[CLIENT OUTBOUND] Cycle %d: Sending stats to host: FPS=%.1f, SimAvg=%.2fms, queue=%zu, budget=%zu, carryOver=%zu",
            gameCycleCount, avgFps, simMsAvg, queueDepth, currentBudget, carryOverTokens);
    
    // Send via NetworkManager (including simulation timing)
    pNetworkManager->sendClientStats(avgFps, simMsAvg, queueDepth, currentBudget, gameCycleCount);
    
    SDL_Log("[PathBudget CLIENT] ✓ Stats sent to host");
    logPerformance("[CLIENT OUTBOUND] Cycle %d: Stats packet sent successfully", gameCycleCount);
}

void Game::handleClientStats(Uint32 clientId, Uint32 gameCycle, float avgFps, float simMsAvg, Uint32 queueDepth, Uint32 currentBudget) {
    // HOST ONLY: Collect stats from clients
    if(pNetworkManager == nullptr || !pNetworkManager->isServer()) {
        return;  // Only host processes client stats
    }

    // Advisory numbers from a peer: non-finite values poison every later comparison and a
    // report from the future would defeat the staleness logic.
    if(!std::isfinite(avgFps) || !std::isfinite(simMsAvg) || avgFps < 0.0f || simMsAvg < 0.0f) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[PathBudget HOST] Ignoring non-finite stats from client %u", clientId);
        return;
    }
    if(gameCycle > gameCycleCount + static_cast<Uint32>(kBudgetCheckInterval)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[PathBudget HOST] Ignoring stats from client %u for future cycle %u (current %u)",
                    clientId, gameCycle, gameCycleCount);
        return;
    }

    // One entry per connected client; a peer cannot grow this map.
    if(clientStats.size() >= kMaxTrackedClients && clientStats.find(clientId) == clientStats.end()) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[PathBudget HOST] Ignoring stats from client %u: tracking limit reached", clientId);
        return;
    }


    // Store client stats
    ClientPerformanceStats stats;
    stats.clientId = clientId;
    stats.lastUpdateCycle = gameCycle;
    stats.avgFps = avgFps;
    stats.simMsAvg = simMsAvg;  // POST-VSYNC: Primary metric for CPU load
    stats.queueDepth = queueDepth;  // Instantaneous at cycle boundary
    stats.currentBudget = currentBudget;
    stats.missedUpdates = 0;  // Reset counter on successful receive
    
    clientStats[clientId] = stats;
    
    // LOGGING: Inbound client stats
    SDL_Log("[PathBudget HOST] ← INBOUND from Client %d: FPS=%.1f, SimAvg=%.2fms, queue=%d, budget=%d (cycle %d)",
            clientId, avgFps, simMsAvg, queueDepth, currentBudget, gameCycle);
    logPerformance("[HOST INBOUND] Cycle %d: Client %d stats: FPS=%.1f, SimAvg=%.2fms, queue=%d, budget=%d",
            gameCycleCount, clientId, avgFps, simMsAvg, queueDepth, currentBudget);
    
    // Mark that we received stats from this client
    // Don't immediately make a decision - wait for checkBudgetAdjustment to trigger it
}

bool Game::haveStatsFromAllClients() const {
    // NOTE: This function is currently unused since we switched to time-based decision making
    // The host makes decisions every kBudgetCheckInterval, not when all stats arrive
    // Missing stats are handled by handleMissingClientStats() which uses stale data
    
    if(pNetworkManager == nullptr) {
        return false;
    }
    
    // TODO: If we ever need this again, implement getConnectedClientCount()
    // const size_t expectedClientCount = pNetworkManager->getConnectedClientCount();
    // return clientStats.size() >= expectedClientCount;
    
    return false;  // Unused
}

void Game::handleMissingClientStats() {
    // HOST ONLY: Handle clients that haven't sent stats
    if(pNetworkManager == nullptr || !pNetworkManager->isServer()) {
        return;
    }
    
    for(auto& [clientId, stats] : clientStats) {
        const Uint32 cyclesSinceLastUpdate = gameCycleCount - stats.lastUpdateCycle;
        
        // Clients send stats one cycle BEFORE the check interval
        // So we expect stats every kBudgetCheckInterval cycles, but they arrive at (interval - 1)
        // If stats are older than (kBudgetCheckInterval + a few grace cycles), they're stale
        if(cyclesSinceLastUpdate > kBudgetCheckInterval + 5) {
            stats.missedUpdates++;
            
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "[PathBudget] Client %d stats are stale (last update: %d cycles ago, missed: %d)",
                clientId, cyclesSinceLastUpdate, stats.missedUpdates);
            
            // After 3 consecutive missed updates (3 × 7.5s = 22.5 seconds)
            if(stats.missedUpdates >= 3) {
                // Assume worst-case: client is struggling
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                    "[PathBudget] Client %d has missed 3+ updates - assuming poor performance",
                    clientId);
                logPerformance("[PathBudget] Cycle %d: Client %d stale (missed %d) - forcing reduction",
                        gameCycleCount, clientId, stats.missedUpdates);
                
                // Force FPS to 0 to trigger reduction
                stats.avgFps = 0.0f;
                stats.queueDepth = 1000;  // Assume high queue
            }
            // After 2 missed updates: reuse last known values but log warning
            else {
                SDL_Log("[PathBudget] Client %d: Reusing last known values (FPS=%.1f, queue=%d)",
                        clientId, stats.avgFps, stats.queueDepth);
                logPerformance("[PathBudget] Cycle %d: Client %d stats reused (missed %d)",
                        gameCycleCount, clientId, stats.missedUpdates);
            }
        }
    }
}

void Game::makeHostBudgetDecision() {
    // HOST ONLY: Decide budget based on ALL client stats + own stats
    if(pNetworkManager == nullptr || !pNetworkManager->isServer()) {
        return;
    }
    
    // Calculate own stats
    const double hostFps = (frameTiming.frameCount * 1000.0 / frameTiming.totalMs);
    const size_t hostQueueDepth = pathRequestQueue.size();  // Instantaneous
    
    // If we have no client stats yet (first interval), only use host's own stats
    // This is safe because clients send stats one cycle early, so after the first interval
    // we'll always have client data. For the very first decision, host-only is acceptable.
    if(clientStats.empty()) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
            "[PathBudget HOST] First decision with no client stats yet - using host-only (FPS=%.1f, queue=%zu)",
            hostFps, hostQueueDepth);
        logPerformance("[HOST DECISION] Cycle %d: FIRST INTERVAL (no client stats yet - host-only decision)",
                gameCycleCount);
        // Fall through to make decision based on host stats only
    }
    
    // Handle missing client stats (timeout logic)
    handleMissingClientStats();
    
    // Find minimum FPS and maximum CPU load across all peers (slowest peer wins)
    float minFps = hostFps;
    size_t maxQueueDepth = hostQueueDepth;
    float maxSimMsAvg = frameTiming.simMsAvg;  // Track worst CPU load
    
    // Track desync status
    bool allClientsSynced = true;
    
    for(const auto& [clientId, stats] : clientStats) {
        // Validate budget synchronization using cycle-based comparison
        // See: .analysis/features/pathbudget-sync/design.md for protocol contract
        
        bool budgetMatches = (stats.currentBudget == negotiatedBudget);
        
        // Defense-in-depth: Allow previous budget ONLY if client's report is from BEFORE the change
        // This is a tight cycle-based check, not an arbitrary time window
        bool clientReportFromBeforeChange = (stats.lastUpdateCycle < lastBudgetChangeCycle);
        bool matchesPrevious = (stats.currentBudget == previousNegotiatedBudget);
        
        // Budget is valid if:
        // 1. It matches current budget (normal case), OR
        // 2. Client's report is from before the last change AND matches previous budget
        bool budgetValid = budgetMatches || (clientReportFromBeforeChange && matchesPrevious);
        
        if(!budgetValid) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                "[PathBudget] DESYNC DETECTED! Client %d budget=%d but host=%zu (prev=%zu, clientCycle=%d, changeCycle=%d)",
                clientId, stats.currentBudget, negotiatedBudget, previousNegotiatedBudget,
                stats.lastUpdateCycle, lastBudgetChangeCycle);
            logPerformance("[DESYNC CRITICAL] Client %d has budget=%d but host has %zu - re-syncing immediately",
                    clientId, stats.currentBudget, negotiatedBudget);
            
            // Immediately re-sync this client
            resyncClientBudget(clientId);
            allClientsSynced = false;
        }
        
        // Decision logic uses FPS, queue depth, and CPU load (simMsAvg)
        if(stats.avgFps < minFps) {
            minFps = stats.avgFps;  // Track slowest peer (lowest FPS)
        }
        if(stats.queueDepth > maxQueueDepth) {
            maxQueueDepth = stats.queueDepth;
        }
        if(stats.simMsAvg > maxSimMsAvg) {
            maxSimMsAvg = stats.simMsAvg;  // Track highest CPU load
        }
    }
    
    // If any clients are out of sync, don't make budget changes until they're synced
    if(!allClientsSynced) {
        SDL_Log("[PathBudget] Deferring budget decision until all clients re-synced");
        logPerformance("[PathBudget] Cycle %d: Deferring decision - waiting for client re-sync",
                gameCycleCount);
        return;  // Skip this decision cycle
    }
    
    // Decision logic: "Slowest peer wins" - based on FPS AND CPU load
    size_t newBudget = negotiatedBudget;
    const char* decisionReason = "STABLE";
    
    // VSync-compatible thresholds: 50/55/58 FPS for decrease, 59.5 FPS for increase
    const double fpsIncreaseThreshold = 59.5;
    const double fpsDecreaseThresholdModerate = 58.0;
    const double fpsDecreaseThresholdAggressive = 55.0;
    const double fpsDecreaseThresholdSevere = 50.0;
    
    if(minFps < fpsDecreaseThresholdSevere) {
        // AT LEAST ONE peer is struggling severely → REDUCE budget massively
        newBudget = negotiatedBudget >= 4000 + kMinBudget ? 
                    negotiatedBudget - 4000 : kMinBudget;
        decisionReason = "REDUCE (FPS<50, severe)";
        lastBudgetAction = BudgetAction::DECREASED;  // Track action for multiplayer sync
    }
    else if(minFps < fpsDecreaseThresholdAggressive) {
        // AT LEAST ONE peer is struggling aggressively → REDUCE budget aggressively
        newBudget = negotiatedBudget >= 2000 + kMinBudget ? 
                    negotiatedBudget - 2000 : kMinBudget;
        decisionReason = "REDUCE (FPS<55, aggressive)";
        lastBudgetAction = BudgetAction::DECREASED;  // Track action for multiplayer sync
    }
    else if(minFps < fpsDecreaseThresholdModerate) {
        // AT LEAST ONE peer is struggling moderately → REDUCE budget moderately
        newBudget = negotiatedBudget >= 1000 + kMinBudget ? 
                    negotiatedBudget - 1000 : kMinBudget;
        decisionReason = "REDUCE (FPS<58, moderate)";
        lastBudgetAction = BudgetAction::DECREASED;  // Track action for multiplayer sync
    }
    else if(maxSimMsAvg > 12.0f) {
        // AT LEAST ONE peer is CPU-bound (>12ms per 16ms tick) → REDUCE budget
        // This catches vsync-locked clients that still report 60 FPS but are struggling
        newBudget = negotiatedBudget >= 2000 + kMinBudget ? 
                    negotiatedBudget - 2000 : kMinBudget;
        decisionReason = "REDUCE (high CPU)";
        lastBudgetAction = BudgetAction::DECREASED;  // Track action for multiplayer sync
    }
    else if(minFps > fpsIncreaseThreshold && negotiatedBudget < kMaxBudget) {
        // ALL peers have good FPS → consider INCREASE
        
        // ANTI-OSCILLATION: Don't increase if we just increased last cycle
        if(lastBudgetAction == BudgetAction::INCREASED) {
            decisionReason = "SKIP (stabilizing after increase)";
            newBudget = negotiatedBudget;  // Keep current
            lastBudgetAction = BudgetAction::NONE;  // Reset for next cycle
        } else {
            // Check host's pathfinding time as a safety metric
            // Use frameTiming.pathfindingMs (cumulative) not pathfindingMsThisFrame (single frame)
            const double avgPathfindingMs = (frameTiming.frameCount > 0) 
                ? (frameTiming.pathfindingMs / frameTiming.frameCount) 
                : 0.0;
            
            if(avgPathfindingMs > 10.0) {
                // Pathfinding taking too much time - don't increase
                decisionReason = "BLOCKED (pathfinding>10ms)";
                newBudget = negotiatedBudget;  // Keep current
                lastBudgetAction = BudgetAction::NONE;
            } else {
                // KEY INSIGHT: High queue + good FPS = we have CPU headroom!
                // Use consistent 500 token increments with 12-second spacing to prevent oscillation
                size_t increaseAmount = 500;  // Always 500, anti-oscillation via lastBudgetAction
                decisionReason = (maxQueueDepth > 300) ? "INCREASE (queue>300)" : "INCREASE (queue<=300)";
                
                newBudget = std::min<size_t>(negotiatedBudget + increaseAmount, kMaxBudget);
                lastBudgetAction = BudgetAction::INCREASED;  // Track action for all clients
            }
        }
    }
    else {
        // Stable - no change needed
        decisionReason = "STABLE (FPS in range)";
        // NOTE: Don't reset lastBudgetAction! Preserve it for anti-oscillation.
    }
    
    // LOGGING: Only log on actual budget changes (reduce host overhead)
    if(newBudget != negotiatedBudget) {
        SDL_Log("[PathBudget HOST] ═══ BUDGET CHANGE CYCLE %d ═══", gameCycleCount);
        SDL_Log("[PathBudget HOST] Inputs: minFps=%.1f (host=%.1f), maxQueue=%zu (host=%zu)",
                minFps, hostFps, maxQueueDepth, hostQueueDepth);
        SDL_Log("[PathBudget HOST] Decision: %s → %zu → %zu",
                decisionReason, negotiatedBudget, newBudget);
        logPerformance("[HOST DECISION] Cycle %d: %s %zu → %zu (minFps=%.1f, maxQueue=%zu)",
                gameCycleCount, decisionReason, negotiatedBudget, newBudget, minFps, maxQueueDepth);
        
        broadcastBudgetChange(newBudget);
    }
    // Silent when stable (no logging overhead)
    
    // Don't clear clientStats! We need to keep them to detect missing updates
    // The stats will be updated when new packets arrive (missedUpdates reset to 0)
}

void Game::broadcastBudgetChange(size_t newBudget) {
    // HOST ONLY: Broadcast budget change to all clients
    if(pNetworkManager == nullptr || !pNetworkManager->isServer()) {
        return;
    }
    
    // Calculate apply cycle: NEXT interval boundary (e.g., cycle 750 if we're at cycle 375)
    // This gives a full interval (375 cycles) for the broadcast to reach all clients
    // and ensures budget changes always align with measurement windows
    const Uint32 nextInterval = ((gameCycleCount / kBudgetCheckInterval) + 1) * kBudgetCheckInterval;
    const Uint32 applyCycle = nextInterval;
    
    // LOGGING: Outbound budget broadcast (before sending)
    SDL_Log("[PathBudget HOST] → OUTBOUND to ALL clients: budget %zu → %zu (apply cycle %d)",
            negotiatedBudget, newBudget, applyCycle);
    logPerformance("[HOST OUTBOUND] Cycle %d: Broadcasting budget %zu → %zu (apply cycle %d)",
            gameCycleCount, negotiatedBudget, newBudget, applyCycle);
    
    // Send via NetworkManager broadcast to all clients
    pNetworkManager->broadcastPathBudget(newBudget, applyCycle);
    
    // Also queue locally (host applies the same change)
    handleSetPathBudget(newBudget, applyCycle);
    
    SDL_Log("[PathBudget HOST] ✓ Broadcast sent to all clients and queued locally");
    logPerformance("[HOST OUTBOUND] Cycle %d: Broadcast sent successfully",
            gameCycleCount);
}

void Game::resyncClientBudget(Uint32 clientId) {
    // HOST ONLY: Emergency re-sync for out-of-sync client
    if(pNetworkManager == nullptr || !pNetworkManager->isServer()) {
        return;
    }
    
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
        "[PathBudget] Re-syncing client %d with current budget %zu",
        clientId, negotiatedBudget);
    
    // Send immediate sync packet (apply at next interval boundary)
    // Even for desyncs, we apply at the next interval to maintain determinism
    const Uint32 nextInterval = ((gameCycleCount / kBudgetCheckInterval) + 1) * kBudgetCheckInterval;
    const Uint32 applyCycle = nextInterval;
    
    // NOTE: For now, we broadcast to all clients (since ENet doesn't have per-peer send in our current API)
    // This is safe - extra sync messages won't hurt synchronized clients
    pNetworkManager->broadcastPathBudget(negotiatedBudget, applyCycle);
    
    SDL_Log("[PathBudget HOST] ✓ Re-sync broadcast sent to all clients (including client %d)", clientId);
    logPerformance("[DESYNC RECOVERY] Cycle %d: Sent re-sync broadcast to all clients (budget=%zu, apply cycle %d)",
            gameCycleCount, negotiatedBudget, applyCycle);
}

void Game::handleSetPathBudget(size_t newBudget, Uint32 applyCycle) {
    // ALL CLIENTS: Queue the budget change for deterministic application

    // The host schedules budget changes on interval boundaries in the near future. Anything
    // else desynchronises the deterministic pathfinding schedule, so it is refused here even
    // though the sender already had to be the host connection.
    if(!PathBudgetSync::isAcceptableBudgetOrder(newBudget, applyCycle, gameCycleCount,
                                                static_cast<uint32_t>(kBudgetCheckInterval),
                                                kMinBudget, kMaxBudget)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[PathBudget] Refusing budget order %zu at cycle %u (current cycle %u)",
                    newBudget, applyCycle, gameCycleCount);
        return;
    }

    if(pendingBudgetChanges.size() >= PathBudgetSync::kMaxPendingBudgetChanges) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "[PathBudget] Refusing budget order: %zu changes already pending",
                    pendingBudgetChanges.size());
        return;
    }

    // LOGGING: Inbound budget order from host
    SDL_Log("[PathBudget CLIENT] ← INBOUND from host: budget %zu → %zu (apply cycle %d, current cycle %d, delta=%d cycles)",
            negotiatedBudget, newBudget, applyCycle, gameCycleCount, 
            (int)(applyCycle - gameCycleCount));
    logPerformance("[CLIENT INBOUND] Cycle %d: Received budget order %zu → %zu (apply cycle %d, carryOver=%zu)",
            gameCycleCount, negotiatedBudget, newBudget, applyCycle, carryOverTokens);
    
    // Store in pending commands queue
    PendingBudgetChange change;
    change.newBudget = newBudget;
    change.applyCycle = applyCycle;
    change.resetCarryOver = true;  // CRITICAL: Must clear carry-over tokens!
    pendingBudgetChanges.push_back(change);
    
    SDL_Log("[PathBudget CLIENT] ✓ Budget order queued (pending: %zu)",
            pendingBudgetChanges.size());
}

void Game::applyPendingBudgetChanges() {
    // Called every cycle to check for pending budget changes
    
    auto it = pendingBudgetChanges.begin();
    while(it != pendingBudgetChanges.end()) {
        if(gameCycleCount >= it->applyCycle) {
            // Apply budget change NOW
            size_t oldBudget = negotiatedBudget;
            
            // Track previous budget for DESYNC defense-in-depth:
            // allow the previous budget only when the client report cycle is before this change cycle.
            previousNegotiatedBudget = oldBudget;
            lastBudgetChangeCycle = gameCycleCount;
            
            negotiatedBudget = std::clamp(it->newBudget, kMinBudget, kMaxBudget);
            
            // CRITICAL FOR SYNC: Reset carry-over tokens on budget change
            // Without this, clients can drift due to accumulated token differences
            size_t oldCarryOver = carryOverTokens;
            if(it->resetCarryOver) {
                carryOverTokens = 0;
            }
            
            // LOGGING: Budget application
            SDL_Log("[PathBudget] ★ APPLIED budget change at cycle %d: %zu → %zu (carryOver %zu → 0)",
                    gameCycleCount, oldBudget, negotiatedBudget, oldCarryOver);
            logPerformance("[BUDGET APPLIED] Cycle %d: %zu → %zu tokens/cycle (carryOver %zu → 0, queue=%zu)",
                    gameCycleCount, oldBudget, negotiatedBudget, oldCarryOver, pathRequestQueue.size());
            
            // Log full performance report on budget change
            logFrameTiming();
            
            // Remove from pending queue
            it = pendingBudgetChanges.erase(it);
        } else {
            ++it;
        }
    }
}


void Game::drawScreen()
{
    AchievementEvents::pump(*this);
    // Default movement rule (continuous ground steps off): chained Dynasty steps are drawn where
    // the step puts them, not where checkPos holds them. A no-op with the rule on.
    UnitBase::DrawnStepScope drawnSteps;
    // Always use Classic zoom (1x presentation scale) across Classic, Mega Drive, and Dune 2R.
    constexpr int presentationScale = 1;
    screenborder->setPresentationScale(presentationScale);
    Dune2RWorldDrawingScope worldDrawing(presentationScale);
    // Zoom steps between the sprite levels draw the map onto an offscreen board,
    // scaled onto the map area before the interface is drawn over it.
    SDL_Texture* const screenTarget = SDL_GetRenderTarget(renderer);
    const bool offscreenBoard = screenborder->drawsOffscreen() && zoomBoardTexture;
    if(offscreenBoard) {
        SDL_SetRenderTarget(renderer, zoomBoardTexture.get());
        SDL_RenderSetScale(renderer, zoomBoardScaleX, zoomBoardScaleY);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
    }
    Coord TopLeftTile = screenborder->getTopLeftTile();
    Coord BottomRightTile = screenborder->getBottomRightTile();

    // Add margin to avoid pop-in during scrolling
    TopLeftTile.x = std::max(0, TopLeftTile.x - 2);
    TopLeftTile.y = std::max(0, TopLeftTile.y - 2);
    BottomRightTile.x = std::min(currentGameMap->getSizeX()-1, BottomRightTile.x + 2);
    BottomRightTile.y = std::min(currentGameMap->getSizeY()-1, BottomRightTile.y + 2);

    const auto x1 = TopLeftTile.x;
    const auto y1 = TopLeftTile.y;
    const auto x2 = BottomRightTile.x + 1;
    const auto y2 = BottomRightTile.y + 1;

    if(!groundRenderLists) {
        groundRenderLists = std::make_unique<GroundRenderLists>();
    }
    GroundRenderLists& drawLists = *groundRenderLists;
    drawLists.clear();

    const Uint8 dune2rBlend = pGFXManager->getDune2RVisualBlend();
    const bool observing = isObserving();
    const int localTeam = pLocalHouse ? pLocalHouse->getTeamID() : -1;
    const bool citySimActive = isCitySimEnabled();
    const int zoomedTileSize = world2zoomedWorld(TILESIZE);
    const int drawnTileSize = dune2rWorldExtent(zoomedTileSize);

    const bool animateTerrain = dune2rBlend != 0 && pGFXManager->isDune2RGraphicsActive();
    if(animateTerrain) pGFXManager->beginEnhancedTerrainFrame();

    /* draw base ground in one uninterrupted batch and record overlays + occupied tiles */
    currentGameMap->for_each(x1, y1, x2, y2,
        [&](Tile& t) {
            t.collectAndBlitBaseGround(
                screenborder->world2screenX(t.getLocation().x * TILESIZE),
                screenborder->world2screenY(t.getLocation().y * TILESIZE),
                dune2rBlend, observing, localTeam, citySimActive, gameCycleCount,
                zoomedTileSize, drawnTileSize, drawLists);
        });

    /* flush ground overlays grouped by texture/pipeline */
    Tile::flushGroundRenderLists(drawLists, observing, localTeam, gameCycleCount,
                                 zoomedTileSize, drawnTileSize);
    if(animateTerrain) pGFXManager->endEnhancedTerrainFrame();

    const bool highRes = GFXManager::isHighResStyle();
    if(highRes) {
        if(!highResTerrain) highResTerrain = std::make_unique<HighResTerrain>();
        if(!highResLighting) highResLighting = std::make_unique<HighResLighting>();
        if(!highResEffects) highResEffects = std::make_unique<HighResEffects>();
        highResTerrain->drawGroundDetailPass(renderer, currentGameMap, screenborder,
                                             x1, y1, x2, y2, drawnTileSize, observing, localTeam);
    }

    /* draw city overlay */
    if (currentCityOverlay_ != DuneCity::CityOverlayMode::None && citySimulation_) {
        drawCityOverlay(x1, y1, x2, y2);
    }

    /* draw placeholder road visuals */
    drawCityRoads(x1, y1, x2, y2);

    if(highRes) {
        highResLighting->drawStructureShadows(renderer, screenborder, drawLists.nonInfantryTiles,
                                              observing, localTeam, debug);
    }

    /* draw structures */
    for(Tile* pTile : drawLists.nonInfantryTiles) {
        pTile->blitStructures(0, 0);
    }

    // Mega Drive vehicle deaths include a wreck held for three seconds.
    // Draw these alongside corpses, beneath even the sandworm's jaws.
    const auto isWreck = [](const Explosion* effect) {
        return effect->getExplosionID() == Explosion_MegaDriveMediumUnit
            || effect->getExplosionID() == Explosion_MegaDriveHeavyUnit;
    };
    for(Tile* tile : drawLists.deadUnitTiles) tile->blitDeadUnits(0, 0);
    for(const Explosion* effect : explosionList) {
        if(isWreck(effect)) effect->blitToScreen();
    }

    /* draw underground units (batched sandworm shimmers, then worm jaws on top) */
    if(!drawLists.undergroundTiles.empty()) {
        beginShimmerBatch();
        for(Tile* pTile : drawLists.undergroundTiles) {
            pTile->blitUndergroundUnits(0, 0);
        }
        flushShimmerBatch();
        for(const Sandworm* worm : deferredSandwormJaws) {
            worm->blitJawsToScreen();
        }
        deferredSandwormJaws.clear();
    }

    if(highRes) {
        highResEffects->update(currentGameMap, screenborder, drawLists.nonInfantryTiles,
                               drawLists.deadUnitTiles, explosionList, gameCycleCount,
                               isGamePaused(), observing, localTeam, debug);
        highResEffects->drawGroundEffects(renderer, screenborder);
        highResLighting->drawGroundUnitShadows(renderer, screenborder, drawLists.infantryTiles,
                                               drawLists.nonInfantryTiles, observing, localTeam, debug);
    }

    /* draw infantry */
    for(Tile* pTile : drawLists.infantryTiles) {
        pTile->blitInfantry(0, 0);
    }

    /* draw non-infantry ground units */
    for(Tile* pTile : drawLists.nonInfantryTiles) {
        pTile->blitNonInfantryGroundUnits(0, 0);
    }

    /* draw bullets (batch sonic shimmers into a single render-target switch) */
    if(!bulletList.empty()) {
        beginShimmerBatch();
        for(const Bullet* pBullet : bulletList) {
            pBullet->blitToScreen();
        }
        flushShimmerBatch();
    }


    /* draw explosions */
    for(const Explosion* pExplosion : explosionList) {
        if(!isWreck(pExplosion)) pExplosion->blitToScreen();
    }

    /* draw air units */
    for(Tile* pTile : drawLists.airUnitTiles) {
        pTile->blitAirUnits(0, 0);
    }

    if(highRes) {
        highResEffects->drawAirEffects(renderer, screenborder);
        highResLighting->drawLightingPass(renderer, screenborder, currentGameMap,
                                          x1, y1, x2, y2, drawLists.nonInfantryTiles,
                                          bulletList, explosionList, citySimActive,
                                          gameCycleCount, observing, localTeam, debug);
    }

    if(settings.general.showWeaponRanges) WeaponRangeOverlay::draw(selectedList);
    if(settings.general.showMovementPaths)drawMovementPaths();
    drawQueuedOrders();

    // draw the gathering point line if a structure is selected
    if(selectedList.size() == 1) {
        StructureBase *pStructure = dynamic_cast<StructureBase*>(getObjectManager().getObject(*selectedList.begin()));
        if(pStructure != nullptr) {
            pStructure->drawGatheringPointLine();
        }
    }

    /* draw selection rectangles */
    if(!selectedList.empty()) {
        for(Tile* pTile : drawLists.occupiedTiles) {
            if (debug || observing || pTile->isExploredByTeam(localTeam)) {
                pTile->blitSelectionRects(0, 0);
            }
        }
    }


//////////////////////////////draw unexplored/shade

    // Observation draws the whole map by *skipping* the unexplored/fog pass. Nothing here
    // writes Tile explored/fog state, so the simulation's exploration and the AI's knowledge
    // are byte-identical to a game nobody is watching.
    if(!debug && !isObserving()) {
        SDL_Texture* hiddenTexZoomed = pGFXManager->getZoomedObjPic(ObjPic_Terrain_Hidden, currentZoomlevel);
        SDL_Texture* hiddenFogTexZoomed = pGFXManager->getZoomedObjPic(ObjPic_Terrain_HiddenFog, currentZoomlevel);
        const int hiddenCellW = std::max(1, getWidth(hiddenTexZoomed) / 16);
        const int hiddenCellH = std::max(1, getHeight(hiddenTexZoomed));
        const int fogCellW = std::max(1, getWidth(hiddenFogTexZoomed) / 16);
        const int fogCellH = std::max(1, getHeight(hiddenFogTexZoomed));
        const int hiddenInset = (hiddenCellW >= 96) ? 1 : 0;
        const int fogInset = (fogCellW >= 96) ? 1 : 0;
        const int zoomedTileSize = world2zoomedWorld(TILESIZE);
        const int drawnTileSize = dune2rWorldExtent(zoomedTileSize);
        const int localTeamID = pLocalHouse->getTeamID();
        const int minX = screenborder->getTopLeftTile().x - 1;
        const int maxX = screenborder->getBottomRightTile().x + 1;
        const int minY = screenborder->getTopLeftTile().y - 1;
        const int maxY = screenborder->getBottomRightTile().y + 1;
        const int mapW = currentGameMap->getSizeX();
        const int mapH = currentGameMap->getSizeY();
        const SDL_Rect fullHiddenSrc = { 15 * hiddenCellW + hiddenInset, hiddenInset,
                                         hiddenCellW - 2 * hiddenInset, hiddenCellH - 2 * hiddenInset };

        // Pass 1: all unexplored / shroud-edge tiles in one uninterrupted hiddenTexZoomed batch.
        for(int x = minX; x <= maxX; x++) {
            const int screenX = screenborder->world2screenX(x * TILESIZE);
            const bool xValid = (x >= 0) && (x < mapW);
            for(int y = minY; y <= maxY; y++) {
                if(xValid && (y >= 0) && (y < mapH)) {
                    const Tile* pTile = currentGameMap->getTile(x, y);
                    if(pTile->isExploredByTeam(localTeamID)) {
                        const int hideTile = pTile->getHideTile(localTeamID);
                        if(hideTile != 0) {
                            SDL_Rect source = { hideTile * hiddenCellW + hiddenInset, hiddenInset,
                                                hiddenCellW - 2 * hiddenInset, hiddenCellH - 2 * hiddenInset };
                            SDL_Rect drawLocation = { screenX, screenborder->world2screenY(y * TILESIZE),
                                                      drawnTileSize, drawnTileSize };
                            SDL_RenderCopy(renderer, hiddenTexZoomed, &source, &drawLocation);
                        }
                    } else {
                        SDL_Rect drawLocation = { screenX, screenborder->world2screenY(y * TILESIZE),
                                                  drawnTileSize, drawnTileSize };
                        SDL_RenderCopy(renderer, hiddenTexZoomed, &fullHiddenSrc, &drawLocation);
                    }
                } else {
                    // Outside the map => draw complete hidden
                    SDL_Rect drawLocation = { screenX, screenborder->world2screenY(y * TILESIZE),
                                              drawnTileSize, drawnTileSize };
                    SDL_RenderCopy(renderer, hiddenTexZoomed, &fullHiddenSrc, &drawLocation);
                }
            }
        }

        // Pass 2: all fog-of-war tiles in one uninterrupted hiddenFogTexZoomed batch.
        if(gameInitSettings.getGameOptions().fogOfWar) {
            const int clampedMinX = std::max(0, minX);
            const int clampedMaxX = std::min(mapW - 1, maxX);
            const int clampedMinY = std::max(0, minY);
            const int clampedMaxY = std::min(mapH - 1, maxY);
            for(int x = clampedMinX; x <= clampedMaxX; x++) {
                const int screenX = screenborder->world2screenX(x * TILESIZE);
                for(int y = clampedMinY; y <= clampedMaxY; y++) {
                    const Tile* pTile = currentGameMap->getTile(x, y);
                    if(!pTile->isExploredByTeam(localTeamID)) continue;
                    const int fogTile = pTile->isFoggedByTeam(localTeamID)
                        ? Terrain_HiddenFull : pTile->getFogTile(localTeamID);
                    if(fogTile != 0) {
                        SDL_Rect source = { fogTile * fogCellW + fogInset, fogInset,
                                            fogCellW - 2 * fogInset, fogCellH - 2 * fogInset };
                        SDL_Rect drawLocation = { screenX, screenborder->world2screenY(y * TILESIZE),
                                                  drawnTileSize, drawnTileSize };
                        SDL_RenderCopy(renderer, hiddenFogTexZoomed, &source, &drawLocation);
                    }
                }
            }
        }
    }

    drawReservationGhosts();

//////////////draw placement position

    if(currentCursorMode == CursorMode_Placing) {
        //if user has selected to place a structure

        if(screenborder->isScreenCoordInsideMap(drawnMouseX, drawnMouseY)) {
            //if mouse is not over game bar

            int xPos = screenborder->screen2MapX(drawnMouseX);
            int yPos = screenborder->screen2MapY(drawnMouseY);

            // Planning (pre-placement) previews an item that is not ordered yet, for the yard
            // it will be ordered from; ordinary placing previews the selected builder's item.
            const bool planning = isPlanningPlacement();
            BuilderBase* pPlacingBuilder = nullptr;
            if(planning) {
                pPlacingBuilder = dynamic_cast<ConstructionYard*>(objectManager.getObject(planningBuilderID));
            } else if(selectedList.size() == 1) {
                pPlacingBuilder = dynamic_cast<BuilderBase*>(objectManager.getObject(*selectedList.begin()));
            }
            {
                auto pBuilder = pPlacingBuilder;
                if(pBuilder) {
                    int placeItem = planning ? static_cast<int>(planningItemID) : pBuilder->getCurrentProducedItem();
                    Coord structuresize = getStructureSize(placeItem);
                    PlacementReservation::Verdict planVerdict = PlacementReservation::Verdict::Valid;
                    if(planning) {
                        planVerdict = static_cast<ConstructionYard*>(pBuilder)->checkReservationPlot(
                            placeItem, xPos, yPos, pendingReservationFootprints());
                    }
                    const bool footprintInsideMap =
                        structuresize.x > 0 && structuresize.y > 0
                        && xPos >= 0 && yPos >= 0
                        && xPos + structuresize.x <= currentGameMap->getSizeX()
                        && yPos + structuresize.y <= currentGameMap->getSizeY();
                    static int loggedPlacementStateCount = 0;
                    StructurePlacementPreview placementPreviewForLog;
                    if(loggedPlacementStateCount < 12 && getTornieStructurePlacementPreview(placeItem, placementPreviewForLog)) {
                        loggedPlacementStateCount++;
                        SDL_Log("TornieGFX: placing-state item=%d objectPic=%u house=%d zoom=%d selected=%u tile=(%d,%d) size=%dx%d",
                                placeItem,
                                placementPreviewForLog.objectPic,
                                pBuilder->getOwner()->getHouseID(),
                                currentZoomlevel,
                                static_cast<unsigned int>(selectedList.size()),
                                xPos,
                                yPos,
                                structuresize.x,
                                structuresize.y);
                    }

                    bool withinRange = false;
                    if(footprintInsideMap) {
                        for (int i = xPos; i < (xPos + structuresize.x); i++) {
                            for (int j = yPos; j < (yPos + structuresize.y); j++) {
                                if (currentGameMap->isWithinBuildRange(i, j, pBuilder->getOwner())) {
                                    withinRange = true;         //find out if the structure is close enough to other buildings
                                }
                            }
                        }
                    }
                    if(planning) {
                        // Earlier reservations extend the range; overlapping one is never valid.
                        withinRange = planVerdict != PlacementReservation::Verdict::OutOfRange
                                   && planVerdict != PlacementReservation::Verdict::Overlap;
                    }

                    SDL_Texture* validPlace = nullptr;
                    SDL_Texture* invalidPlace = nullptr;

                    switch(currentZoomlevel) {
                        case 0: {
                            validPlace = pGFXManager->getUIGraphic(UI_ValidPlace_Zoomlevel0);
                            invalidPlace = pGFXManager->getUIGraphic(UI_InvalidPlace_Zoomlevel0);
                        } break;

                        case 1: {
                            validPlace = pGFXManager->getUIGraphic(UI_ValidPlace_Zoomlevel1);
                            invalidPlace = pGFXManager->getUIGraphic(UI_InvalidPlace_Zoomlevel1);
                        } break;

                        case 2:
                        default: {
                            validPlace = pGFXManager->getUIGraphic(UI_ValidPlace_Zoomlevel2);
                            invalidPlace = pGFXManager->getUIGraphic(UI_InvalidPlace_Zoomlevel2);
                        } break;

                    }

                    // A zone may reach onto sand, but at least one tile must sit on rock or slab.
                    bool zoneFootprintAnchored = !isZoneStructure(placeItem);
                    if(!zoneFootprintAnchored && footprintInsideMap) {
                        for(int i = xPos; i < (xPos + structuresize.x) && !zoneFootprintAnchored; i++) {
                            for(int j = yPos; j < (yPos + structuresize.y); j++) {
                                if(currentGameMap->tileExists(i,j)
                                   && DuneCity::isCityBuildableTerrain(currentGameMap->getTile(i,j)->getType())) {
                                    zoneFootprintAnchored = true;
                                    break;
                                }
                            }
                        }
                    }

                    for(int i = xPos; i < (xPos + structuresize.x); i++) {
                        for(int j = yPos; j < (yPos + structuresize.y); j++) {
                            SDL_Texture* image;

                            bool tileValid = false;
                            if(footprintInsideMap && withinRange && currentGameMap->tileExists(i,j)) {
                                Tile* pTile = currentGameMap->getTile(i,j);
                                // Planning and concrete slabs ignore standing units; only structures block them.
                                const bool occupied = (planning || placeItem == Structure_Slab1 || placeItem == Structure_Slab4)
                                    ? pTile->hasAStructure() : pTile->hasAGroundObject();
                                if(isZoneStructure(placeItem)) {
                                    tileValid = zoneFootprintAnchored
                                        && DuneCity::isCityZoneTerrain(pTile->getType())
                                        && !pTile->hasCityZone()
                                        && !occupied;
                                } else {
                                    tileValid = currentGameMap->isBuildableRock(i, j) && !pTile->isMountain() && !occupied
                                        && !(((placeItem == Structure_Slab1) || (placeItem == Structure_Slab4)) && pTile->isConcrete());
                                }
                            }
                            image = tileValid ? validPlace : invalidPlace;

                            SDL_Rect drawLocation = calcDrawingRect(image, screenborder->world2screenX(i*TILESIZE), screenborder->world2screenY(j*TILESIZE));
                            SDL_RenderCopy(renderer, image, nullptr, &drawLocation);
                        }
                    }

                    StructurePlacementPreview preview;
                    if(footprintInsideMap && getTornieStructurePlacementPreview(placeItem, preview)) {
                        const int ownerHouse = pBuilder->getOwner()->getHouseID();
                        static int loggedPlacementPreviewCandidateCount = 0;
                        if(loggedPlacementPreviewCandidateCount < 12) {
                            loggedPlacementPreviewCandidateCount++;
                            SDL_Log("TornieGFX: placement-preview candidate item=%d objectPic=%u house=%d zoom=%d size=%dx%d tile=(%d,%d)",
                                    placeItem,
                                    preview.objectPic,
                                    ownerHouse,
                                    currentZoomlevel,
                                    structuresize.x,
                                    structuresize.y,
                                    xPos,
                                    yPos);
                        }
                        if(SDL_Texture* previewTexture = pGFXManager->getZoomedObjPic(preview.objectPic,
                                                                                       ownerHouse,
                                                                                       currentZoomlevel)) {
                            Uint8 previousAlpha = SDL_ALPHA_OPAQUE;
                            SDL_BlendMode previousBlendMode = SDL_BLENDMODE_NONE;
                            SDL_GetTextureAlphaMod(previewTexture, &previousAlpha);
                            SDL_GetTextureBlendMode(previewTexture, &previousBlendMode);
                            SDL_SetTextureBlendMode(previewTexture, SDL_BLENDMODE_BLEND);

                            const auto drawPreviewFrame = [&](int frame, Uint8 alpha) {
                                const int numFrames = preview.framesX * preview.framesY;
                                if((frame < 0) || (frame >= numFrames)) {
                                    return;
                                }

                                const int frameX = frame % preview.framesX;
                                const int frameY = frame / preview.framesX;
                                SDL_Rect source = calcSpriteSourceRect(previewTexture, frameX, preview.framesX, frameY, preview.framesY);
                                SDL_Rect dest = calcSpriteDrawingRect(previewTexture,
                                                                      screenborder->world2screenX(xPos * TILESIZE),
                                                                      screenborder->world2screenY(yPos * TILESIZE),
                                                                      preview.framesX,
                                                                      preview.framesY);

                                SDL_SetTextureAlphaMod(previewTexture, alpha);
                                SDL_RenderCopy(renderer, previewTexture, &source, &dest);

                                static int loggedPlacementPreviewCount = 0;
                                if(loggedPlacementPreviewCount < 12) {
                                    loggedPlacementPreviewCount++;
                                    SDL_Log("TornieGFX: placement-preview item=%d objectPic=%u house=%d zoom=%d frame=%d alpha=%u source=(%d,%d %dx%d) dest=(%d,%d %dx%d)",
                                            placeItem,
                                            preview.objectPic,
                                            ownerHouse,
                                            currentZoomlevel,
                                            frame,
                                            static_cast<unsigned int>(alpha),
                                            source.x,
                                            source.y,
                                            source.w,
                                            source.h,
                                            dest.x,
                                            dest.y,
                                            dest.w,
                                            dest.h);
                                }
                            };

                            drawPreviewFrame(preview.frame, 96);
                            drawPreviewFrame(preview.overlayFrame, 255);

                            SDL_SetTextureAlphaMod(previewTexture, previousAlpha);
                            SDL_SetTextureBlendMode(previewTexture, previousBlendMode);
                        } else {
                            static int loggedMissingPlacementPreviewCount = 0;
                            if(loggedMissingPlacementPreviewCount < 12) {
                                loggedMissingPlacementPreviewCount++;
                                SDL_Log("TornieGFX: placement-preview texture missing item=%d objectPic=%u house=%d zoom=%d",
                                        placeItem,
                                        preview.objectPic,
                                        ownerHouse,
                                        currentZoomlevel);
                            }
                        }
                    }
                }
            }
        }
    }

    if(currentCursorMode == CursorMode_CityRoad) {
        if(screenborder->isScreenCoordInsideMap(drawnMouseX, drawnMouseY)) {
            int xPos = screenborder->screen2MapX(drawnMouseX);
            int yPos = screenborder->screen2MapY(drawnMouseY);

            SDL_Texture* validPlace = nullptr;
            SDL_Texture* invalidPlace = nullptr;

            switch(currentZoomlevel) {
                case 0:
                    validPlace = pGFXManager->getUIGraphic(UI_ValidPlace_Zoomlevel0);
                    invalidPlace = pGFXManager->getUIGraphic(UI_InvalidPlace_Zoomlevel0);
                    break;
                case 1:
                    validPlace = pGFXManager->getUIGraphic(UI_ValidPlace_Zoomlevel1);
                    invalidPlace = pGFXManager->getUIGraphic(UI_InvalidPlace_Zoomlevel1);
                    break;
                case 2:
                default:
                    validPlace = pGFXManager->getUIGraphic(UI_ValidPlace_Zoomlevel2);
                    invalidPlace = pGFXManager->getUIGraphic(UI_InvalidPlace_Zoomlevel2);
                    break;
            }

            if(currentGameMap->tileExists(xPos, yPos)) {
                Tile* pTile = currentGameMap->getTile(xPos, yPos);
                const bool tileValid = DuneCity::canPlaceRoad(makeCityTilePlacementState(*pTile));
                SDL_Texture* image = tileValid ? validPlace : invalidPlace;
                SDL_Rect drawLocation = calcDrawingRect(image,
                    screenborder->world2screenX(xPos * TILESIZE),
                    screenborder->world2screenY(yPos * TILESIZE));
                SDL_RenderCopy(renderer, image, nullptr, &drawLocation);
            }
        }
    }

    if(currentCursorMode == CursorMode_Bulldoze) {
        drawBulldozePreview();
    }

///////////draw game selection rectangle
    if(selectionMode) {

        int finalMouseX = drawnMouseX;
        int finalMouseY = drawnMouseY;
        if(finalMouseX >= sideBarPos.x) {
            //this keeps the box on the map, and not over game bar
            finalMouseX = sideBarPos.x-1;
        }

        if(finalMouseY < topBarPos.y+topBarPos.h) {
            finalMouseY = topBarPos.x+topBarPos.h;
        }

        // draw the mouse selection rectangle
        finalMouseX = screenborder->screenToBoardX(finalMouseX);
        finalMouseY = screenborder->screenToBoardY(finalMouseY);
        renderDrawRect( renderer,
                        screenborder->world2screenX(selectionRect.x),
                        screenborder->world2screenY(selectionRect.y),
                        finalMouseX,
                        finalMouseY,
                        COLOR_WHITE);
    }



///////////draw action indicator

    auto* actionTarget=objectManager.getObject(actionIndicatorObject);
    const auto* actionTile=actionTarget && currentGameMap->tileExists(actionTarget->getLocation())
        ? currentGameMap->getTile(actionTarget->getLocation()) : nullptr;
    const bool showTarget=actionTarget && actionTile && !SDL_TICKS_PASSED(SDL_GetTicks(),actionIndicatorUntil)
        && (isObserving() || (pLocalHouse && actionTarget->isVisible(pLocalHouse->getTeamID())
            && actionTile->isExploredByTeam(pLocalHouse->getTeamID())
            && !actionTile->isFoggedByTeam(pLocalHouse->getTeamID())));
    if(showTarget && (SDL_GetTicks()/100)%2==0) actionTarget->drawSelectionBox();
    if(!showTarget && (indicatorFrame != NONE_ID) && (screenborder->isInsideScreen(indicatorPosition, Coord(TILESIZE,TILESIZE)) == true)) {
        SDL_Texture* pUIIndicator = pGFXManager->getUIGraphic(UI_Indicator);
        SDL_Rect source = calcSpriteSourceRect(pUIIndicator, indicatorFrame, 3);
        SDL_Rect drawLocation = calcSpriteDrawingRect(  pUIIndicator,
                                                        screenborder->world2screenX(indicatorPosition.x),
                                                        screenborder->world2screenY(indicatorPosition.y),
                                                        3, 1,
                                                        HAlign::Center, VAlign::Center);
        SDL_RenderCopy(renderer, pUIIndicator, &source, &drawLocation);
    }


///////////draw game bar
    if(offscreenBoard) {
        SDL_RenderSetScale(renderer, 1.0f, 1.0f);
        SDL_SetRenderTarget(renderer, screenTarget);
        if(!zoomBoardToWindow) SDL_RenderCopy(renderer, zoomBoardTexture.get(), nullptr, &screenborder->getScreenRect());
    }
    worldDrawing.reset(); // Sidebar, menus, text and cursor stay at their original UI scale.
    pInterface->draw(Point(0,0));
    drawCityPlacementHint();
    drawBulldozeHint();
    if(pNetworkManager && isSpectating() && pNetworkManager->observerCatchingUp()) {
        observerProgress.resize(std::min(580,sideBarPos.x-40),32);
        observerProgress.setProgress(pNetworkManager->lateJoinPercent());
        observerProgress.setText(pNetworkManager->lateJoinProgressText());
        observerProgress.draw(Point(20,80));
    }

    // draw chat message currently typed
    if(chatMode) {
        sdl2::texture_ptr pChatTexture = pFontManager->createTextureWithText(_("Chat: ") + typingChatMessage + (((SDL_GetTicks() / 150) % 2 == 0) ? "_" : ""), COLOR_WHITE, 14);
        SDL_Rect drawLocation = calcDrawingRect(pChatTexture.get(), 20, getRendererHeight() - 40);
        SDL_RenderCopy(renderer, pChatTexture.get(), nullptr, &drawLocation);
    }

    if(bShowFPS) {
        // F12: frame rate, achieved game speed and where each frame's time goes (smoothed).
        // "speed" below the target means the simulation cannot keep up with the chosen game speed.
        const float fps = 1000.0f/averageFrameTime;
        const auto& o = frameOverlay;
        const std::string lines[] = {
            fmt::sprintf("fps: %.1f  cycles/frame: %.1f  speed: %.0f of %d cycles/s",
                fps, o.cycles, fps*o.cycles, 1000/std::max(1, getGameSpeed())),
            fmt::sprintf("ms/frame: AI %.1f  city %.1f  units %.1f  structures %.1f  path %.1f  render %.1f  other %.1f",
                o.ai, o.city, o.units, o.structures, o.path, o.render, o.other)};
        int y = 60;
        for(const auto& line : lines) {
            sdl2::texture_ptr pLineTexture = pFontManager->createTextureWithText(line, COLOR_WHITE, 14);
            SDL_Rect drawLocation = calcDrawingRect(pLineTexture.get(), sideBarPos.x - 8, y, HAlign::Right, VAlign::Top);
            SDL_RenderCopy(renderer, pLineTexture.get(), nullptr, &drawLocation);
            y += drawLocation.h + 2;
        }
    }

    if(bShowTime) {
        int seconds = getGameTime() / 1000;
        std::string strTime = fmt::sprintf(" %.2d:%.2d:%.2d", seconds / 3600, (seconds % 3600)/60, (seconds % 60) );

        sdl2::texture_ptr pTimeTexture = pFontManager->createTextureWithText(strTime, COLOR_WHITE, 14);
        SDL_Rect drawLocation = calcAlignedDrawingRect(pTimeTexture.get(), HAlign::Left, VAlign::Bottom);
        drawLocation.y += settings.video.showWatermark ? -22 : 1;   // above the mod's name
        SDL_RenderCopy(renderer, pTimeTexture.get(), nullptr, &drawLocation);
    }

    drawObjectivesPanel();

    if(finished) {
        std::string message;

        if(watchedWinnerTeam >= 0) {
            // Nobody here had a side left: name the winner instead.
            message = watchedResultText();
        } else if(missionSkipped) {
            message = _("Mission Skipped.");
        } else if(won) {
            message = _("You Have Completed Your Mission.");
        } else {
            message = _("You Have Failed Your Mission.");
        }

        // A long team line ("Team 3 has won: Kleshmersh, Wildspade and Tharpique") is wider than
        // the map beside a 640/854-pixel sidebar at 28 pt: step down until it and its plate fit.
        const int finishFontSize = watchedResultFontSize(message, sideBarPos.x);
        sdl2::texture_ptr pFinishMessageTexture = pFontManager->createTextureWithText(message.c_str(), COLOR_WHITE, finishFontSize);
        SDL_Rect drawLocation = calcDrawingRect(pFinishMessageTexture.get(), sideBarPos.x/2, topBarPos.h + (getRendererHeight()-topBarPos.h)/2, HAlign::Center, VAlign::Center);
        if(watchedWinnerTeam > 0) {
            // On a plate framed in the winner's colour: some house colours (Rebels' greys)
            // are too dark to read as text on the map.
            SDL_Rect plate{drawLocation.x - 18, drawLocation.y - 10, drawLocation.w + 36, drawLocation.h + 20};
            renderFillRect(renderer, &plate, COLOR_RGBA(0, 0, 0, 176));
            const Uint32 frame = watchedResultColor(1);
            for(int i = 0; i < 3; ++i) {
                SDL_Rect border{plate.x + i, plate.y + i, plate.w - 2 * i, plate.h - 2 * i};
                renderDrawRect(renderer, &border, frame);
            }
        }
        SDL_RenderCopy(renderer, pFinishMessageTexture.get(), nullptr, &drawLocation);
    }

    if(isObserving()) {
        if(!spectatorLabel) spectatorLabel=pFontManager->createTextureWithText(_("Spectating"),COLOR_WHITE,18);
        SDL_Rect rect=calcDrawingRect(spectatorLabel.get(),sideBarPos.x/2,topBarPos.h+8,HAlign::Center,VAlign::Top);
        SDL_RenderCopy(renderer,spectatorLabel.get(),nullptr,&rect);
    }
    // The reworked campaign is marked in the map view's free bottom-right corner (the top-right
    // one holds the zoom buttons), under dialogs and menus.
    if(gameInitSettings.isReworkedCampaign()) {
        ReworkedCampaign::drawWatermark(sideBarPos.x - 8, getRendererHeight() - 8, true);
    }

    // Child windows belong above all map and HUD readouts. In the small
    // viewport, the sidebar bars and Spectating label otherwise cover them.
    pInterface->drawDialogs();
    pInterface->drawOverlay(Point(0,0));

    if(pWaitingForOtherPlayers != nullptr) {
        pWaitingForOtherPlayers->draw();
        pWaitingForOtherPlayers->drawOverlay();
    }

    if(pInGameMenu != nullptr) {
        pInGameMenu->draw();
        pInGameMenu->drawOverlay();
    } else if(pInGameMentat != nullptr) {
        pInGameMentat->draw();
        pInGameMentat->drawOverlay();
    }

    // Update cursor
    updateCursor();
}


void Game::doInput()
{
    SDL_Event event;
    for(;;) {
        const bool mapTouchEnabled = !pInGameMenu && !pInGameMentat
            && !pWaitingForOtherPlayers && !pInterface->hasChildWindow();
        MacTrackpad::setMapArea(mapTouchEnabled ? &screenborder->getScreenRect() : nullptr,
                               mapTouchEnabled ? &pInterface->getMapViewControlsRect() : nullptr);
        if(!SDL_PollEvent(&event)) break;
        updateCursorVisibilityForInput(event);
        if(TouchInput::translateTouchEvent(event,
                mapTouchEnabled ? &screenborder->getScreenRect() : nullptr,
                mapTouchEnabled ? &pInterface->getMapViewControlsRect() : nullptr)) {
            continue;
        }
        // check for a key press

        // first of all update mouse
        if(event.type == SDL_MOUSEMOTION) {
            SDL_MouseMotionEvent* mouse = &event.motion;
            drawnMouseX = std::max(0, std::min(mouse->x, settings.video.width-1));
            drawnMouseY = std::max(0, std::min(mouse->y, settings.video.height-1));

            static Uint32 lastCursorLog = 0;
            // Cursor debug logging disabled
            /*const Uint32 now = SDL_GetTicks();
            if(now - lastCursorLog >= 500) {
                bool insideMap = (screenborder != nullptr) && screenborder->isScreenCoordInsideMap(drawnMouseX, drawnMouseY);
                int mapX = insideMap ? screenborder->screen2MapX(drawnMouseX) : -1;
                int mapY = insideMap ? screenborder->screen2MapY(drawnMouseY) : -1;
                SDL_LogVerbose(SDL_LOG_CATEGORY_APPLICATION,
                               "CursorDebug: raw=(%d,%d) drawn=(%d,%d) mapInside=%s map=(%d,%d) cursorMode=%d hardware=%s",
                               mouse->x,
                               mouse->y,
                               drawnMouseX,
                               drawnMouseY,
                               insideMap ? "yes" : "no",
                               mapX,
                               mapY,
                               static_cast<int>(currentCursorMode),
                               cursorManager.isInitialized() ? "yes" : "no");
                lastCursorLog = now;
            }*/
        }

        if(screenborder->handleMiddlePan(event, mapTouchEnabled)) {
            selectionMode = false;
            bulldozeDragging = false;
            continue;
        }
        if(screenborder->handleRightDragPan(event, mapTouchEnabled && selectedList.empty()
                && currentCursorMode == CursorMode_Normal, settings.general.invertRightDragPan)) {
            selectionMode = false;
            bulldozeDragging = false;
            continue;
        }

        if(pNetworkManager && pNetworkManager->lateJoinPaused() && event.type!=SDL_QUIT && dynamic_cast<JoinProgressWindow*>(pInGameMenu.get())==nullptr) continue;
        if(pInGameMenu != nullptr) {
            pInGameMenu->handleInput(event);

            if(bMenu == false) {
                pInGameMenu.reset();
            }

        } else if(pInGameMentat != nullptr) {
            pInGameMentat->doInput(event);

            if(bMenu == false) {
                pInGameMentat.reset();
            }

        } else if(pWaitingForOtherPlayers != nullptr) {
            pWaitingForOtherPlayers->handleInput(event);

            if(bMenu == false) {
                pWaitingForOtherPlayers.reset();
            }

        } else {
            /* Look for a keypress */
            switch (event.type) {

                case SDL_KEYDOWN: {
                    if(chatMode) {
                        handleChatInput(event.key);
                    } else {
                        handleKeyInput(event.key);
                    }
                } break;

                case SDL_TEXTINPUT: {
                    if(chatMode) {
                        std::string newText = event.text.text;
                        if(utf8Length(typingChatMessage) + utf8Length(newText) <= 60) {
                            typingChatMessage += newText;
                        }
                    }
                } break;

                case SDL_MOUSEWHEEL: {
                    const bool wheelHandled = event.wheel.y != 0 && pInterface->handleMouseWheel(
                        drawnMouseX, drawnMouseY, event.wheel.y > 0);
                    if(!wheelHandled && mapTouchEnabled
                       && screenborder->isScreenCoordInsideMap(drawnMouseX, drawnMouseY)) {
                        const int step = screenborder->mouseWheelZoom(event.wheel);
                        if(step) setZoomStep(nextZoomStep(step), drawnMouseX, drawnMouseY, true);
                    } else {
                        screenborder->resetMouseWheelZoom();
                    }
                } break;

                case SDL_MOUSEBUTTONDOWN: {
                    SDL_MouseButtonEvent* mouse = &event.button;
                    const SDL_Point point{mouse->x, mouse->y};
                    if(mouse->button == SDL_BUTTON_LEFT && SDL_PointInRect(&point, &objectivePanelBounds)) {
                        objectivePanelPressed = true;
                        selectionMode = bulldozeDragging = false;
                        settings.general.showObjectives = !settings.general.showObjectives;
                        INIFile config(getConfigFilepath());
                        config.setBoolValue("General", "Show Objectives", settings.general.showObjectives);
                        config.saveChangesTo(getConfigFilepath());
                        WebRuntime::syncPersistentFiles();
                        break;
                    }

                    bool interfaceHandled = false;
                    switch(mouse->button) {
                        case SDL_BUTTON_LEFT: {
                            interfaceHandled = pInterface->handleMouseLeft(mouse->x, mouse->y, true);
                        } break;

                        case SDL_BUTTON_RIGHT: {
                            interfaceHandled = pInterface->handleMouseRight(mouse->x, mouse->y, true);
                        } break;
                    }

                    if(interfaceHandled) break; // A UI click must not also place or command units.

                    switch(mouse->button) {

                        case SDL_BUTTON_LEFT: {

                            switch(currentCursorMode) {

                                case CursorMode_Placing: {
                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handlePlacementClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }
                                } break;

                                case CursorMode_Attack: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleSelectedObjectsAttackClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

case CursorMode_Heal: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleSelectedObjectsHealClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_Move: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleSelectedObjectsMoveClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_Patrol: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleSelectedObjectsPatrolClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_CarryallDrop: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleSelectedObjectsRequestCarryallDropClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_SpiceBloom: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        Sandworm::handleSelectedSpiceBloomClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_Bulldoze: {
                                    // A press starts a sweep; the release sends it (finishBulldozeSweep).
                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        bulldozeDragging = true;
                                        bulldozeDragStart = Coord(screenborder->screen2worldX(mouse->x),
                                                                  screenborder->screen2worldY(mouse->y));
                                    }
                                } break;

                                case CursorMode_Capture: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleSelectedObjectsCaptureClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_CityZone: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleCityZonePlacementClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_CityRoad: {

                                    if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                        handleCityRoadPlacementClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y));
                                    }

                                } break;

                                case CursorMode_Normal:
                                default: {

                                    if (mouse->x < sideBarPos.x && mouse->y >= topBarPos.h) {
                                        // it isn't on the gamebar

                                        if(!selectionMode) {
                                            // if we have started the selection rectangle
                                            // the starting point of the selection rectangele
                                            selectionRect.x = screenborder->screen2worldX(mouse->x);
                                            selectionRect.y = screenborder->screen2worldY(mouse->y);
                                        }
                                        selectionMode = true;

                                    }
                                } break;
                            }
                        } break;    //end of SDL_BUTTON_LEFT

                        case SDL_BUTTON_RIGHT: {
                            //if the right mouse button is pressed
                            const bool mayPan = selectedList.empty() && currentCursorMode == CursorMode_Normal;

                            if(currentCursorMode != CursorMode_Normal) {
                                //cancel special cursor mode
                                setCursorMode(CursorMode_Normal);
                            } else if(!isObserving() && !hasRespondableOwnUnitSelected()
                                      && screenborder->isScreenCoordInsideMap(mouse->x, mouse->y)
                                      && handleReservationGhostRightClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y))) {
                                // Right-clicking a planned plot cancels it. Selected units keep
                                // their ordinary right-click order, so a ghost never eats a move.
                            } else if(settings.general.leftClickOrders || isObserving()) {
                                // An observer's right click only clears the inspection, never
                                // orders the view house's units about.
                                unselectAll(selectedList); selectedList.clear(); selectionMode=false;
                            } else if((!selectedList.empty()
                                            && canControlHouse(objectManager.getObject(*selectedList.begin())->getOwner())
                                            && (((objectManager.getObject(*selectedList.begin()))->isRespondable())) ) )
                            {
                                //if user has a controlable unit selected

                                if(screenborder->isScreenCoordInsideMap(mouse->x, mouse->y) == true) {
                                    if(handleSelectedObjectsActionClick(screenborder->screen2MapX(mouse->x), screenborder->screen2MapY(mouse->y))) {
                                        indicatorFrame = 0;
                                        indicatorPosition.x = screenborder->screen2worldX(mouse->x);
                                        indicatorPosition.y = screenborder->screen2worldY(mouse->y);
                                    }
                                }
                            }
                            // Existing click actions above remain immediate (including plot cancellation).
                            // Only an empty selection at the original press can start a map grab.
                            if(mayPan) screenborder->armRightDragPan(*mouse);
                        } break;    //end of SDL_BUTTON_RIGHT
                    }
                } break;

                case SDL_MOUSEMOTION: {
                    SDL_MouseMotionEvent* mouse = &event.motion;

                    pInterface->handleMouseMovement(mouse->x,mouse->y);
                } break;

                case SDL_MOUSEBUTTONUP: {
                    SDL_MouseButtonEvent* mouse = &event.button;
                    if(mouse->button == SDL_BUTTON_LEFT && objectivePanelPressed) {
                        objectivePanelPressed = false;
                        break;
                    }

                    bool interfaceHandled = false;
                    switch(mouse->button) {
                        case SDL_BUTTON_LEFT: {
                            interfaceHandled = pInterface->handleMouseLeft(mouse->x, mouse->y, false);
                        } break;

                        case SDL_BUTTON_RIGHT: {
                            interfaceHandled = pInterface->handleMouseRight(mouse->x, mouse->y, false);
                        } break;
                    }

                    if(interfaceHandled) {
                        selectionMode = false;
                        bulldozeDragging = false;   // Released on a sidebar control: the sweep is dropped.
                        break;
                    }

                    if(bulldozeDragging && mouse->button == SDL_BUTTON_LEFT) {
                        finishBulldozeSweep(mouse->x, mouse->y);
                    }

                    if(selectionMode && mouse->button==SDL_BUTTON_LEFT && settings.general.leftClickOrders
                        && !isObserving()
                        && currentCursorMode==CursorMode_Normal && !(SDL_GetModState() & KMOD_SHIFT)
                        && std::abs(screenborder->screenToBoardX(mouse->x)-screenborder->world2screenX(selectionRect.x))<=4
                        && std::abs(screenborder->screenToBoardY(mouse->y)-screenborder->world2screenY(selectionRect.y))<=4
                        && screenborder->isScreenCoordInsideMap(mouse->x,mouse->y)) {
                        const Coord target(screenborder->screen2MapX(mouse->x),screenborder->screen2MapY(mouse->y));
                        const auto* tile=currentGameMap->getTile(target);
                        const auto* object=tile ? tile->getObjectAt(screenborder->screen2worldX(mouse->x),screenborder->screen2worldY(mouse->y)) : nullptr;
                        if((!object || !canControlHouse(object->getOwner())) && handleSelectedObjectsActionClick(target.x,target.y)) {
                            indicatorFrame=0;
                            indicatorPosition=Coord(screenborder->screen2worldX(mouse->x),screenborder->screen2worldY(mouse->y));
                            selectionMode=false;
                        }
                    }
                    if(selectionMode && (mouse->button == SDL_BUTTON_LEFT)) {
                        //this keeps the box on the map, and not over game bar
                        int finalMouseX = mouse->x;
                        int finalMouseY = mouse->y;

                        if(finalMouseX >= sideBarPos.x) {
                            finalMouseX = sideBarPos.x-1;
                        }

                        if(finalMouseY < topBarPos.y+topBarPos.h) {
                            finalMouseY = topBarPos.x+topBarPos.h;
                        }

                        int rectFinishX = screenborder->screen2MapX(finalMouseX);
                        if(rectFinishX > (currentGameMap->getSizeX()-1)) {
                            rectFinishX = currentGameMap->getSizeX()-1;
                        }

                        int rectFinishY = screenborder->screen2MapY(finalMouseY);

                        // convert start also to map coordinates
                        int rectStartX = selectionRect.x/TILESIZE;
                        int rectStartY = selectionRect.y/TILESIZE;

                        currentGameMap->selectObjects(  pLocalHouse,
                                                        rectStartX, rectStartY, rectFinishX, rectFinishY,
                                                        screenborder->screen2worldX(finalMouseX),
                                                        screenborder->screen2worldY(finalMouseY),
                                                        SDL_GetModState() & KMOD_SHIFT);

                        // Double-click on an own unit: every own unit of that type on screen, or with
                        // Ctrl on the whole map - the same selection as T / Ctrl+T.
                        if(mouse->clicks >= 2 && !isObserving()
                           && std::abs(screenborder->screenToBoardX(mouse->x)-screenborder->world2screenX(selectionRect.x))<=4
                           && std::abs(screenborder->screenToBoardY(mouse->y)-screenborder->world2screenY(selectionRect.y))<=4) {
                            selectSameUnitTypes((SDL_GetModState() & KMOD_CTRL) != 0);
                        }

                        if(selectedList.size() == 1) {
                            ObjectBase* pObject = objectManager.getObject( *selectedList.begin());
                            if(pObject != nullptr && canControlHouse(pObject->getOwner()) && isHarvesterLikeObject(pObject)) {
                                GroundUnit* pHarvester = static_cast<GroundUnit*>(pObject);

                                std::string harvesterMessage = resolveItemName(pObject->getItemID());

                                int percent = lround(100 * harvesterGetAmountOfSpice(pObject) / harvesterGetSpiceCapacity(pObject));
                                if(percent > 0) {
                                    if(pHarvester->isAwaitingPickup()) {
                                        harvesterMessage += fmt::sprintf(_("@DUNE.ENG|124#full and awaiting pickup"), percent);
                                    } else if(harvesterIsReturning(pObject)) {
                                        harvesterMessage += fmt::sprintf(_("@DUNE.ENG|123#full and returning"), percent);
                                    } else if(harvesterIsHarvesting(pObject)) {
                                        harvesterMessage += fmt::sprintf(_("@DUNE.ENG|122#full and harvesting"), percent);
                                    } else {
                                        harvesterMessage += fmt::sprintf(_("@DUNE.ENG|121#full"), percent);
                                    }

                                } else {
                                    if(pHarvester->isAwaitingPickup()) {
                                        harvesterMessage += _("@DUNE.ENG|128#empty and awaiting pickup");
                                    } else if(harvesterIsReturning(pObject)) {
                                        harvesterMessage += _("@DUNE.ENG|127#empty and returning");
                                    } else if(harvesterIsHarvesting(pObject)) {
                                        harvesterMessage += _("@DUNE.ENG|126#empty and harvesting");
                                    } else {
                                        harvesterMessage += _("@DUNE.ENG|125#empty");
                                    }
                                }

                                if(!pInterface->newsTickerHasMessage()) {
                                    pInterface->addToNewsTicker(harvesterMessage);
                                }
                            }
                        }
                    }

                    selectionMode = false;

                } break;

                case (SDL_QUIT): {
                    if(StartLink::quitsItself() && !bQuitGame)
                        std::printf("Quit a match after %u game cycles\n", static_cast<unsigned>(gameCycleCount));
                    bQuitGame = true;
                } break;

                default: {
                    TouchInput::MapGesture gesture;
                    if(TouchInput::decodeMapGesture(event, gesture)) {
                        handleMapGesture(gesture);
                    }
                } break;
            }
        }
    }

    if((screenborder->isMousePanning() || screenborder->isRightDragArmed()) && (pInGameMenu || pInGameMentat
       || pWaitingForOtherPlayers || pInterface->hasChildWindow())) {
        screenborder->handleMiddlePan(SDL_Event{}, false);
        screenborder->handleRightDragPan(SDL_Event{}, false, settings.general.invertRightDragPan);
    }
    const bool touchPointer = pointerIsTouch();
    if((pInGameMenu == nullptr) && (pInGameMentat == nullptr) && (pWaitingForOtherPlayers == nullptr)
       && !pInterface->hasChildWindow()
       && !screenborder->isMousePanning()
       && (touchPointer || (SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_FOCUS))) {

        const Uint8 *keystate = SDL_GetKeyboardState(nullptr);
        const bool cameraKeys=!chatMode && !pInterface->hasChildWindow();
        const bool wasd=cameraKeys && Hotkeys::wasdScrolls(settings.general.wasdCamera, SDL_GetModState());
        const SDL_Point touchEdge = TouchInput::edgeScroll();
        scrollDownMode = (touchPointer ? touchEdge.y > 0 : drawnMouseY >= getRendererHeight()-1-SCROLLBORDER) || (cameraKeys && keystate[SDL_SCANCODE_DOWN]) || (wasd && keystate[SDL_SCANCODE_S]);
        scrollLeftMode = (touchPointer ? touchEdge.x < 0 : drawnMouseX <= SCROLLBORDER) || (cameraKeys && keystate[SDL_SCANCODE_LEFT]) || (wasd && keystate[SDL_SCANCODE_A]);
        scrollRightMode = (touchPointer ? touchEdge.x > 0 : drawnMouseX >= getRendererWidth()-1-SCROLLBORDER) || (cameraKeys && keystate[SDL_SCANCODE_RIGHT]) || (wasd && keystate[SDL_SCANCODE_D]);
        scrollUpMode = (touchPointer ? touchEdge.y < 0 : drawnMouseY <= SCROLLBORDER) || (cameraKeys && keystate[SDL_SCANCODE_UP]) || (wasd && keystate[SDL_SCANCODE_W]);

        if(scrollLeftMode && scrollRightMode) {
            // do nothing
        } else if(scrollLeftMode) {
            scrollLeftMode = screenborder->scrollLeft();
        } else if(scrollRightMode) {
            scrollRightMode = screenborder->scrollRight();
        }

        if(scrollDownMode && scrollUpMode) {
            // do nothing
        } else if(scrollDownMode) {
            scrollDownMode = screenborder->scrollDown();
        } else if(scrollUpMode) {
            scrollUpMode = screenborder->scrollUp();
        }
    } else {
        scrollDownMode = false;
        scrollLeftMode = false;
        scrollRightMode = false;
        scrollUpMode = false;
    }
}


void Game::updateCursor()
{
    if (cursorManager.isInitialized()) {
        cursorManager.setCursorMode(currentCursorMode);
    }
}

void Game::setCursorMode(int mode)
{
    // Any mode change ends pre-placement planning; beginPlacementPlanning() sets it again.
    planningBuilderID = NONE_ID;
    planningItemID = ItemID_Invalid;
    // ...and drops a Bulldoze sweep under way.
    bulldozeDragging = false;

    // Every non-normal cursor mode exists to issue an order (place, attack, move, heal,
    // capture, carryall drop, city zone, city road). An observer keeps only the normal
    // cursor, so none of those click handlers can be reached at all.
    if (isObserving() && mode != CursorMode_Normal) {
        return;
    }
    if (cursorManager.canSetCursorMode(mode, std::vector<Uint32>(selectedList.begin(), selectedList.end()))) {
        currentCursorMode = mode;
        cursorManager.setCursorMode(mode);
    }
}

bool Game::mayUseBulldozeTool() const
{
    return pLocalHouse != nullptr && pLocalPlayer != nullptr && currentGameMap != nullptr
        && !isObserving() && !bReplay;
}

void Game::toggleBulldozeTool()
{
    if(currentCursorMode == CursorMode_Bulldoze) {
        setCursorMode(CursorMode_Normal);
    } else if(mayUseBulldozeTool()) {
        setCursorMode(CursorMode_Bulldoze);
    }
}

bool Game::bulldozeSweepTiles(int screenX, int screenY, SDL_Rect& tiles) const
{
    if(currentGameMap == nullptr || (!bulldozeDragging && !screenborder->isScreenCoordInsideMap(screenX, screenY))) {
        return false;
    }
    // A drag's far corner stays on the map view, as the selection rectangle's does.
    screenX = std::min(screenX, sideBarPos.x - 1);
    screenY = std::max(screenY, topBarPos.y + topBarPos.h);
    const int endX = screenborder->screen2MapX(screenX);
    const int endY = screenborder->screen2MapY(screenY);
    const int startX = bulldozeDragging ? bulldozeDragStart.x / TILESIZE : endX;
    const int startY = bulldozeDragging ? bulldozeDragStart.y / TILESIZE : endY;
    tiles.x = std::max(0, std::min(startX, endX));
    tiles.y = std::max(0, std::min(startY, endY));
    tiles.w = std::min(currentGameMap->getSizeX() - 1, std::max(startX, endX)) - tiles.x + 1;
    tiles.h = std::min(currentGameMap->getSizeY() - 1, std::max(startY, endY)) - tiles.y + 1;
    return tiles.w > 0 && tiles.h > 0;
}

void Game::finishBulldozeSweep(int screenX, int screenY)
{
    SDL_Rect tiles{};
    const bool onMap = bulldozeSweepTiles(screenX, screenY, tiles);
    bulldozeDragging = false;
    if(!onMap || currentCursorMode != CursorMode_Bulldoze || !mayUseBulldozeTool()) {
        return;
    }
    // The release removes exactly what the preview shows, from the same storage.
    const BulldozeTool::Plan& plan = refreshBulldozePreview(tiles);
    if(plan.targets.empty()) {
        soundPlayer->playSound(Sound_InvalidAction);
        return;
    }
    // The cursor stays open for the next sweep until a right click, Esc or the button closes it.
    BulldozeTool::issue(plan, pLocalPlayer->getPlayerID(), cmdManager);
    if(plan.truncated) {
        addToNewsTicker(_("Bulldoze: sweep again for the rest of this area"));
    }
}

const BulldozeTool::Plan& Game::refreshBulldozePreview(const SDL_Rect& tiles)
{
    // Replanned only when the rectangle or the game (a new cycle) changed, into the same storage.
    if(!bulldozePreviewValid || bulldozePreviewCycle != gameCycleCount || !SDL_RectEquals(&tiles, &bulldozePreviewTiles)) {
        BulldozeTool::plan(*pLocalHouse, tiles.x, tiles.y, tiles.x + tiles.w - 1, tiles.y + tiles.h - 1, bulldozePreview);
        bulldozePreviewTiles = tiles;
        bulldozePreviewCycle = gameCycleCount;
        bulldozePreviewValid = true;
    }
    return bulldozePreview;
}

void Game::drawBulldozePreview()
{
    SDL_Rect tiles{};
    if(!mayUseBulldozeTool() || !bulldozeSweepTiles(drawnMouseX, drawnMouseY, tiles)) {
        bulldozePreview.clear();
        bulldozePreviewValid = false;
        return;
    }
    BulldozeTool::drawPreview(refreshBulldozePreview(tiles), tiles, bulldozeDragging);
}

void Game::drawBulldozeHint()
{
    if(currentCursorMode != CursorMode_Bulldoze) {
        return;
    }
    // The text and its texture are made again only when what they say changes.
    const auto key = bulldozeDragging
        ? std::make_tuple(true, bulldozePreview.buildings, bulldozePreview.zones, bulldozePreview.roads, bulldozePreview.truncated)
        : std::make_tuple(false, 0, 0, 0, false);
    if(!bulldozeHintTexture || key != bulldozeHintKey) {
        std::string hint = bulldozeDragging
            ? fmt::sprintf(_("Bulldoze - Buildings: %d · Zones: %d · Roads: %d"),
                           bulldozePreview.buildings, bulldozePreview.zones, bulldozePreview.roads)
            : _("Bulldoze: drag over your own buildings, zones and roads");
        if(ModManager::instance().isMegaDriveContentActive())
            hint = _("Sell: returns half the building's price, proportional to its remaining health.");
        if(bulldozeDragging && bulldozePreview.truncated) {
            hint += "\n" + _("The rest of this area takes another sweep");
        }
        hint += "\n" + _("Release to demolish · Right click or Esc cancels");
        bulldozeHintTexture = pFontManager->createTextureWithMultilineText(hint, COLOR_WHITE, 12, true);
        bulldozeHintKey = key;
    }
    if(!bulldozeHintTexture) {
        return;
    }
    int texW = 0;
    int texH = 0;
    SDL_QueryTexture(bulldozeHintTexture.get(), nullptr, nullptr, &texW, &texH);
    const int hintX = 20;
    const int hintY = std::max(90, topBarPos.h + 18);
    SDL_Rect bgRect = {hintX - 6, hintY - 6, texW + 12, texH + 12};
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 180);
    SDL_RenderFillRect(renderer, &bgRect);
    SDL_SetRenderDrawColor(renderer, 255, 120, 90, 220);
    SDL_RenderDrawRect(renderer, &bgRect);
    SDL_Rect textRect = {hintX, hintY, texW, texH};
    SDL_RenderCopy(renderer, bulldozeHintTexture.get(), nullptr, &textRect);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

void Game::beginPlacementPlanning(Uint32 builderID, Uint32 itemID)
{
    setCursorMode(CursorMode_Placing);
    if(currentCursorMode == CursorMode_Placing) {
        planningBuilderID = builderID;
        planningItemID = itemID;
    }
}

bool Game::isPlanningPlacement() const
{
    return currentCursorMode == CursorMode_Placing && planningBuilderID != NONE_ID && planningItemID != ItemID_Invalid;
}

std::vector<PlacementReservation::Footprint> Game::pendingReservationFootprints()
{
    // A reservation command executes networkCycleBuffer cycles after it was issued; from
    // then on the yard's queue (or its refusal) is the truth.
    const Uint32 executedBy = cmdManager.getNetworkCycleBuffer() + 1;
    pendingReservations.erase(std::remove_if(pendingReservations.begin(), pendingReservations.end(),
        [&](const PendingReservation& pending) { return gameCycleCount > pending.issuedCycle + executedBy; }),
        pendingReservations.end());

    std::vector<PlacementReservation::Footprint> footprints;
    for(const PendingReservation& pending : pendingReservations) {
        footprints.push_back(ConstructionYard::plannedPlot(pending.itemID, pending.x, pending.y));
    }
    return footprints;
}

void Game::drawReservationGhosts()
{
    // Planned construction belongs to the local participant, never an observer.
    if(pLocalHouse == nullptr) {
        return;
    }

    SDL_Texture* validPlace = pGFXManager->getUIGraphic(currentZoomlevel == 0 ? UI_ValidPlace_Zoomlevel0
        : (currentZoomlevel == 1 ? UI_ValidPlace_Zoomlevel1 : UI_ValidPlace_Zoomlevel2));
    SDL_Texture* invalidPlace = pGFXManager->getUIGraphic(currentZoomlevel == 0 ? UI_InvalidPlace_Zoomlevel0
        : (currentZoomlevel == 1 ? UI_InvalidPlace_Zoomlevel1 : UI_InvalidPlace_Zoomlevel2));

    // One house-wide list: with the Shared Yard Queue rule the numbers run through all yards.
    const std::vector<ConstructionYard::HouseGhost> ghosts = ConstructionYard::houseGhosts(pLocalHouse);
    std::vector<PlacementReservation::Footprint> plots;
    plots.reserve(ghosts.size());
    for(const ConstructionYard::HouseGhost& planned : ghosts) {
        plots.push_back(ConstructionYard::plannedPlot(planned.ghost.itemID, planned.ghost.x, planned.ghost.y));
    }
    // Concrete planned under a planned building (Concrete first) is the building's ground: an
    // outline under it without a number, and the building says when its concrete goes in.
    std::vector<bool> covered(ghosts.size(), false);
    for(std::size_t i = 0; i < ghosts.size(); ++i) {
        for(std::size_t j = 0; plots[i].foundation && !covered[i] && j < ghosts.size(); ++j) {
            covered[i] = !plots[j].foundation && PlacementReservation::overlaps(plots[i], plots[j]);
        }
    }
    // Hidden slabs drop out of the count of their queue: the house's one queue with the Shared
    // Yard Queue rule, else each yard's own.
    const bool sharedQueue = gameInitSettings.getGameOptions().sharedYardQueue;
    std::vector<int> numbers(ghosts.size(), 0);
    int hidden = 0;
    for(std::size_t i = 0; i < ghosts.size(); ++i) {
        if(i > 0 && !sharedQueue && ghosts[i].yard != ghosts[i - 1].yard) hidden = 0;
        if(covered[i]) ++hidden;
        numbers[i] = ghosts[i].ghost.number - hidden;
    }
    // Slabs first, so a building drawn over its concrete stays readable.
    std::vector<std::size_t> drawOrder;
    drawOrder.reserve(ghosts.size());
    for(const bool slabs : {true, false}) {
        for(std::size_t i = 0; i < ghosts.size(); ++i) {
            if(plots[i].foundation == slabs) drawOrder.push_back(i);
        }
    }

    for(const std::size_t i : drawOrder) {
        const ConstructionYard* yard = ghosts[i].yard;
        const PlacementReservation::Ghost& ghost = ghosts[i].ghost;
        const PlacementReservation::Footprint& plot = plots[i];
        SDL_Rect area = { screenborder->world2screenX(ghost.x*TILESIZE), screenborder->world2screenY(ghost.y*TILESIZE), 0, 0 };
        area.w = screenborder->world2screenX((ghost.x + plot.w)*TILESIZE) - area.x;
        area.h = screenborder->world2screenY((ghost.y + plot.h)*TILESIZE) - area.y;
        if(area.x + area.w < 0 || area.y + area.h < 0 || area.x > getRendererWidth() || area.y > getRendererHeight()) {
            continue;
        }
        // Finished but blocked by units: amber, "waiting" until the plot clears or the player
        // places the building elsewhere.
        const bool waiting = ghost.inProduction && !ghost.failed && yard->isReservedPlacementBlocked();
        if(covered[i]) {
            renderDrawRect(renderer, &area, ghost.failed ? COLOR_RGB(255,60,60) : (waiting ? COLOR_RGB(255,190,40) : COLOR_RGB(150,150,150)));
            continue;
        }

        SDL_Texture* tileTexture = ghost.failed ? invalidPlace : validPlace;
        Uint8 previousAlpha = SDL_ALPHA_OPAQUE;
        SDL_GetTextureAlphaMod(tileTexture, &previousAlpha);
        SDL_SetTextureAlphaMod(tileTexture, 110);
        for(int dy = 0; dy < plot.h; ++dy) {
            for(int dx = 0; dx < plot.w; ++dx) {
                SDL_Rect tile = calcDrawingRect(tileTexture, screenborder->world2screenX((ghost.x + dx)*TILESIZE),
                                                screenborder->world2screenY((ghost.y + dy)*TILESIZE));
                SDL_RenderCopy(renderer, tileTexture, nullptr, &tile);
            }
        }
        SDL_SetTextureAlphaMod(tileTexture, previousAlpha);
        renderDrawRect(renderer, &area, ghost.failed ? COLOR_RGB(255,60,60) : (waiting ? COLOR_RGB(255,190,40) : COLOR_WHITE));

        // Its concrete goes in: a slab under it is being built, or the finished building waits
        // for a slab another yard still lays.
        bool concrete = ghost.inProduction && !ghost.failed && yard->isAwaitingFoundation();
        for(std::size_t j = 0; !concrete && !plot.foundation && j < ghosts.size(); ++j) {
            concrete = covered[j] && ghosts[j].ghost.inProduction && !ghosts[j].ghost.failed
                && PlacementReservation::overlaps(plots[j], plot);
        }

        // Queue number on top; the plot under construction adds its progress below.
        std::vector<std::string> lines = { std::to_string(numbers[i]) + (ghost.failed ? " !" : "") };
        if(waiting) {
            lines.push_back(_("waiting"));
        } else if(concrete) {
            lines.push_back(_("concrete"));
        } else if(ghost.inProduction && !ghost.failed) {
            const BuildItem* buildItem = nullptr;
            for(const BuildItem& item : yard->getBuildList()) {
                if(item.itemID == ghost.itemID) buildItem = &item;
            }
            if(buildItem != nullptr && buildItem->price > 0) {
                const int percent = std::min(100, static_cast<int>(lround(yard->getProductionProgress() * 100 / static_cast<int>(buildItem->price))));
                lines.push_back(std::to_string(percent) + "%");
            }
        }
        std::vector<sdl2::texture_ptr> textures;
        int labelHeight = 0;
        for(const std::string& line : lines) {
            textures.push_back(pFontManager->createTextureWithText(line, COLOR_WHITE, 12));
            labelHeight += getHeight(textures.back().get());
        }
        int lineY = area.y + (area.h - labelHeight)/2;
        for(const sdl2::texture_ptr& texture : textures) {
            SDL_Rect labelArea = calcDrawingRect(texture.get(), area.x + area.w/2, lineY, HAlign::Center, VAlign::Top);
            SDL_Rect labelBack = { labelArea.x - 2, labelArea.y, labelArea.w + 4, labelArea.h };
            renderFillRect(renderer, &labelBack, COLOR_HALF_TRANSPARENT);
            SDL_RenderCopy(renderer, texture.get(), nullptr, &labelArea);
            lineY += labelArea.h;
        }
    }
}

bool Game::hasRespondableOwnUnitSelected() const
{
    for(Uint32 objectID : selectedList) {
        const ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject != nullptr && pObject->isAUnit() && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
            return true;
        }
    }
    return false;
}

bool Game::handleReservationGhostRightClick(int xPos, int yPos)
{
    if(pLocalHouse == nullptr || pLocalPlayer == nullptr || isObserving()) {
        return false;
    }
    // A building is hit before the concrete planned under it; cancelling it takes that along.
    for(const bool slabs : {false, true}) {
        for(StructureBase* structure : structureList) {
            if(!canControlHouse(structure->getOwner()) || structure->getItemID() != Structure_ConstructionYard) {
                continue;
            }
            auto* yard = static_cast<ConstructionYard*>(structure);
            for(const PlacementReservation::Ghost& ghost : PlacementReservation::ghostsInQueueOrder(yard->getProductionQueue())) {
                const PlacementReservation::Footprint plot = ConstructionYard::plannedPlot(ghost.itemID, ghost.x, ghost.y);
                if(plot.foundation == slabs && xPos >= plot.x && xPos < plot.x + plot.w && yPos >= plot.y && yPos < plot.y + plot.h) {
                    yard->handleCancelReservationClick(ghost.reservationID);
                    soundPlayer->playSound(Sound_ButtonClick);
                    return true;
                }
            }
        }
    }
    return false;
}

void Game::setupView()
{
    int i = 0;
    int j = 0;
    int count = 0;

    //setup start location/view
    i = j = count = 0;

    for(const UnitBase* pUnit : unitList) {
        if((pUnit->getOwner() == pLocalHouse) && (pUnit->getItemID() != Unit_Sandworm)) {
            i += pUnit->getX();
            j += pUnit->getY();
            count++;
        }
    }

    for(const StructureBase* pStructure : structureList) {
        if(pStructure->getOwner() == pLocalHouse) {
            i += pStructure->getX();
            j += pStructure->getY();
            count++;
        }
    }

    if(count == 0) {
        i = currentGameMap->getSizeX()*TILESIZE/2-1;
        j = currentGameMap->getSizeY()*TILESIZE/2-1;
    } else {
        i = i*TILESIZE/count;
        j = j*TILESIZE/count;
    }

    screenborder->setNewScreenCenter(Coord(i,j));
}


void Game::runMainLoop() {
    SDL_Log("Starting game...");
    // macOS: keep a covered/background game window at full speed for the whole match.
    const GameActivity::Scope matchActivity;
    initializeGameLoop();
    
    // Update Discord Rich Presence for in-game status
    std::string houseName = isObserving() ? "Spectating" : pLocalHouse ? getHouseNameByNumber(static_cast<HOUSETYPE>(pLocalHouse->getHouseID())) : "Unknown";
    std::string mapName = gameInitSettings.getFilename();
    // Extract just the map name from the path
    size_t lastSlash = mapName.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        mapName = mapName.substr(lastSlash + 1);
    }
    size_t lastDot = mapName.find_last_of('.');
    if (lastDot != std::string::npos) {
        mapName = mapName.substr(0, lastDot);
    }
    
    if (isNetworkGameType(gameInitSettings.getGameType()) ||
        gameInitSettings.getGameType() == GameType::LoadMultiplayer) {
        // Count human players from game init settings (not alive houses which can change during game)
        int humanPlayerCount = 0;
        int totalPlayerSlots = 0;
        for (const auto& houseInfo : gameInitSettings.getHouseInfoList()) {
            for (const auto& playerInfo : houseInfo.playerInfoList) {
                totalPlayerSlots++;
                if (playerInfo.playerClass == HUMANPLAYERCLASS) {
                    humanPlayerCount++;
                }
            }
        }
        // Use human count for current players, total slots for max party size
        DiscordManager::instance().setMultiplayerGame(houseName, mapName, humanPlayerCount, totalPlayerSlots);
    } else {
        bool isCampaign = (gameInitSettings.getGameType() == GameType::Campaign);
        DiscordManager::instance().setInGame(houseName, mapName, isCampaign);
    }

    int frameStart = SDL_GetTicks();
    int frameTime = 0;
    Uint64 previousFrameEndPerf=0;

    do {
        // Start timing this rendered frame
        const Uint64 frameStartPerf = SDL_GetPerformanceCounter();
        const Uint32 frameStartCycle=gameCycleCount;
        double inputMsThisFrame=0.0,commandsMsThisFrame=0.0;
        if (previousFrameEndPerf) {
            const auto gapUs=static_cast<int64_t>(getElapsedMs(previousFrameEndPerf,frameStartPerf)*1000);
            auto& perf=AITelemetry::log();
            perf.performance(gameCycleCount,-1,"frame.gap",gapUs);
            if (gapUs>=100000) perf.frameStall(gameCycleCount,gapUs,AITelemetry::Record()
                .set("kind","between_frames").set("paused",bPause)
                .set("input_focus",(SDL_GetWindowFlags(window)&SDL_WINDOW_INPUT_FOCUS)!=0));
        }
        frameTiming.gameCyclesThisFrame = 0;
        frameTiming.totalPathsProcessedThisFrame = 0;
        frameTiming.pathTokensThisFrame = 0;
        frameTiming.pathsFailedThisFrame = 0;
        
        // Reset per-frame accumulators
        frameTiming.aiMsThisFrame = 0.0;
        frameTiming.aiWorstHouseMsThisFrame = 0.0;
        frameTiming.aiWorstHouseIdxThisFrame = -1;
        frameTiming.citySimMsThisFrame = 0.0;
        frameTiming.unitsMsThisFrame = 0.0;
        frameTiming.structuresMsThisFrame = 0.0;
        frameTiming.pathfindingMsThisFrame = 0.0;
        frameTiming.renderingMsThisFrame = 0.0;
        frameTiming.networkWaitMsThisFrame = 0.0;
        frameTiming.turretScanMsThisFrame = 0.0;
        frameTiming.turretScansThisFrame = 0;
        frameTiming.unitTargetingMsThisFrame = 0.0;
        frameTiming.unitNavigateMsThisFrame = 0.0;
        frameTiming.unitMoveMsThisFrame = 0.0;
        frameTiming.unitTurnMsThisFrame = 0.0;
        frameTiming.unitVisibilityMsThisFrame = 0.0;
        
        // MULTIPLAYER FIX (Issue #1): Removed time-based pathfinding budget
        // Token budget is now the only gate (deterministic)
        
        // Update Discord Rich Presence callbacks (once per second to avoid overhead)
        static Uint32 lastDiscordUpdate = 0;
        Uint32 discordNow = SDL_GetTicks();
        if (discordNow - lastDiscordUpdate >= 1000) {
            DiscordManager::instance().update();
            lastDiscordUpdate = discordNow;
        }

        renderFrame();

        const int frameEnd = SDL_GetTicks();
        const int actualFrameTime = frameEnd - frameStart;  // Actual time for this frame
        frameTime += actualFrameTime;
        
        // Bound catch-up after stalls with a 24ms floor: 2ms/tick needs 8-9 cycles
        // per 60Hz frame. The independent ten-cycle guard below bounds render latency
        // while allowing the fastest setting's 500 cycles/s at that frame rate.
        const int maxFrameTime = std::max(getGameSpeed() * 3, 24);
        if (frameTime > maxFrameTime) {
            frameTime = maxFrameTime;
        }
        
        frameStart = frameEnd;  // Reset for next frame's game logic timing

        if(bShowFPS) {
            // FPS display uses actual frame time
            averageFrameTime = 0.99f * averageFrameTime + 0.01f * actualFrameTime;
        }

        // MULTIPLAYER FIX (Issue #9): Removed duplicate finished level check
        // This is already handled in updateGameState() with cycle-based timing

        if(takePeriodicalScreenshots && ((gameCycleCount % (MILLI2CYCLES(10*1000))) == 0)) {
            takeScreenshot();
        }

        if(bReplay && !bPause) {
            skipToGameCycle = gameCycleCount + (10*1000)/GAMESPEED_DEFAULT;
        }

        // DIAGNOSTIC: Track loop iterations
        int loopIterations = 0;
        int cyclesExecuted = 0;
        
        // PHASE 1.3: CYCLE GUARDRAIL - Prevent renderer starvation
        static constexpr int kMaxCyclesPerFrame = 10;
        // Frame pacing (include/FramePacing.h): a single-player frame also stops catching up
        // once its cycles have used FramePacing::kCatchUpBudgetMs; the time still owed carries
        // over to the next frame. Only the number of cycles per frame changes.
        const Uint64 catchUpStart = SDL_GetPerformanceCounter();
        const bool networkGame = pNetworkManager != nullptr;
        bool catchUpBudgetSpent = false;
        const auto mayRunAnotherCycle = [&] {
            catchUpBudgetSpent = !FramePacing::mayRunAnotherCycle(cyclesExecuted,
                getElapsedMs(catchUpStart, SDL_GetPerformanceCounter()), networkGame);
            return !catchUpBudgetSpent;
        };

        const auto cycleStepMs = [&] {
            return (isSpectating() && pNetworkManager)
                ? ObserverStreamPolicy::playbackStepMs(getGameSpeed(), pNetworkManager->observerBufferedCycles())
                : getGameSpeed();
        };

        // No cycle runs once the end message has run out (finishedLevel): every peer then leaves
        // on the same cycle, however many cycles its last frame would have caught up.
        while(((frameTime > cycleStepMs()) || (!finished && (gameCycleCount < skipToGameCycle)))
              && !finishedLevel && !bQuitGame
              && cyclesExecuted < kMaxCyclesPerFrame && mayRunAnotherCycle()) {
            loopIterations++;
            
            Uint64 networkWaitStart = SDL_GetPerformanceCounter();
            bool bWaitForNetwork = false;
            double networkUpdateMs = 0.0;
            if(pNetworkManager != nullptr) {
                bWaitForNetwork = handleNetworkUpdates();
                networkUpdateMs = getElapsedMs(networkWaitStart, SDL_GetPerformanceCounter());
            }

            const Uint64 inputStart=SDL_GetPerformanceCounter();
            processInput();
            inputMsThisFrame+=getElapsedMs(inputStart,SDL_GetPerformanceCounter());

            if(pInGameMentat != nullptr) {
                pInGameMentat->update();
            }

            if(pWaitingForOtherPlayers != nullptr) {
                pWaitingForOtherPlayers->update();
            }

            const Uint64 commandsStart=SDL_GetPerformanceCounter();
            if(!pNetworkManager || !pNetworkManager->lateJoinPaused()) cmdManager.update();
            commandsMsThisFrame+=getElapsedMs(commandsStart,SDL_GetPerformanceCounter());

            if(!bWaitForNetwork && !isGamePaused() && (!pNetworkManager || !pNetworkManager->lateJoinPaused())) {
                // Test probes only (tests/performance/game-perf.inc): the cycle's digest, untimed.
                if (beforeCycleHook != nullptr) beforeCycleHook(*this);
                // Time the core simulation step for CPU load detection
                const Uint64 simStart = SDL_GetPerformanceCounter();
                try {
                    updateGameState();
                } catch (const std::exception& e) {
                    // Record before stack unwinding closes this match's telemetry.
                    AITelemetry::log().write(gameCycleCount,-1,-1,"simulation_exception",
                        AITelemetry::Record().set("message",e.what()).set("stage","updateGameState"));
                    throw;
                }
                const Uint64 simEnd = SDL_GetPerformanceCounter();
                AgentSeat::afterCycle(*this);
                const double simMs = getElapsedMs(simStart, simEnd);
                
                // Update exponential moving average (0.9/0.1 split ≈ 10-tick average)
                frameTiming.simMsAvg = 0.9 * frameTiming.simMsAvg + 0.1 * simMs;
                
                // Update lagging flag with hysteresis
                static constexpr double kSimThresholdHigh = 12.0;  // ms
                static constexpr double kSimThresholdLow = 10.0;   // ms
                
                if (frameTiming.simMsAvg > kSimThresholdHigh) {
                    frameTiming.simulationLagging = true;
                } else if (frameTiming.simMsAvg < kSimThresholdLow) {
                    frameTiming.simulationLagging = false;
                }
                
                frameTiming.gameCyclesThisFrame++;
                cyclesExecuted++;
                
                // Only decrement frameTime when we actually processed a cycle
                if(gameCycleCount <= skipToGameCycle) {
                    frameTime = 0;
                } else {
                    frameTime -= cycleStepMs();
                }
            } else if(bWaitForNetwork || isGamePaused() || (pNetworkManager && pNetworkManager->lateJoinPaused())) {
                // When waiting for network or paused, measure only the network poll itself
                // (not processInput/Cocoa event pumping).
                if(bWaitForNetwork) {
                    frameTiming.networkWaitMs += networkUpdateMs;
                    frameTiming.networkWaitMsThisFrame += networkUpdateMs;
                    if(networkUpdateMs > frameTiming.maxNetworkWaitMs) frameTiming.maxNetworkWaitMs = networkUpdateMs;
                    
                    if(isSpectating() && pNetworkManager && !pNetworkManager->observerCatchingUp()) {
                        // After a live spectator underrun, play one cycle when the next burst
                        // lands so the rest of the burst immediately rebuilds the jitter cushion.
                        frameTime = std::min(frameTime, getGameSpeed());
                        skipToGameCycle = 0;
                    }
                    // Don't reset frameTime for lockstep players - let the game catch up naturally.
                    // The guardrail (10 cycles/frame max) prevents excessive catch-up.
                }
                else if (isGamePaused()){
                    // Pause in single player shouldn't jump after resuming
                    frameTime = 0;
                }
                // Break out of loop to avoid spinning - we'll try again next frame
                // Also add a small delay to avoid burning CPU. Not in the browser: see
                // handleNetworkUpdates(). This loop has just given up on the cycle, the frame
                // ends in yieldFrameToBrowser(), and an ASYNCIFY sleep here would only
                // add a second stack unwind to the same wait.
#ifndef __EMSCRIPTEN__
                SDL_Delay(1);
#endif
                break;
            }
        }
        
        AgentSeat::serviceFrame(*this);

        // PHASE 1.3: DETECT GUARDRAIL TRIPS & REQUEST LOWER BUDGET
        if(cyclesExecuted >= kMaxCyclesPerFrame) {
            cycleGuardrailTrips++;
            
            // Log guardrail trip to performance file only at key thresholds
            if(cycleGuardrailTrips % 100 == 0) {
                logPerformance("[GUARDRAIL] Cycle %d: Hit limit %d times (10 cycles/frame) - queue=%zu, budget=%zu",
                        gameCycleCount, cycleGuardrailTrips, pathRequestQueue.size(), negotiatedBudget);
            }
            
            // Log to console periodically
            if((gameCycleCount % MILLI2CYCLES(5000)) == 0) {
                SDL_Log("[Guardrail] Hit cycle limit (%d cycles/frame), queue=%zu, trips=%d",
                        kMaxCyclesPerFrame, pathRequestQueue.size(), cycleGuardrailTrips);
            }
            
            // CHANGED: Only reduce budget after SUSTAINED poor performance
            // 300 guardrail trips = ~300 frames = ~5 seconds at 60 FPS
            // This prevents reacting to temporary spikes
            if(cycleGuardrailTrips >= 300) {
                SDL_Log("[PathBudget] Sustained poor performance detected (%d guardrail trips over ~300 frames)", cycleGuardrailTrips);
                requestLowerBudget();
                cycleGuardrailTrips = 0;  // Reset counter
            }
        } else if(cyclesExecuted < 5) {
            // Running smoothly - aggressively reset counter
            // Decay faster to forgive temporary spikes
            if(cycleGuardrailTrips > 0) {
                cycleGuardrailTrips -= 3;  // Decrease by 3 per smooth frame
                if(cycleGuardrailTrips < 0) {
                    cycleGuardrailTrips = 0;
                }
            }
        }
        
        // DIAGNOSTIC: Only log severe issues (removed frequent logging)
        // Severe frame issues are now captured in the 30-second [PathInstrumentation] report
        if(loopIterations > 20 || cyclesExecuted > 15) {
            logPerformance("[DIAGNOSTIC] Severe frame issue: %d loop iterations, %d cycles executed, gameCycle=%d", 
                loopIterations, cyclesExecuted, gameCycleCount);
        }
        
        // PERIODIC STATUS SNAPSHOT: Every 60 seconds of game time (reduced from 15s)
        if((gameCycleCount % MILLI2CYCLES(60000)) == 0 && gameCycleCount > 0) {
            const double avgFps = frameTiming.frameCount > 0 ? 
                (frameTiming.frameCount * 1000.0 / frameTiming.totalMs) : 0.0;
            const double tokensPerCycle = frameTiming.totalGameCycles > 0 ?
                static_cast<double>(frameTiming.totalPathTokens) / frameTiming.totalGameCycles : 0.0;
            
            const int mapSize = (currentGameMap != nullptr) ? currentGameMap->getSizeX() : 0;
            logPerformance("[STATUS] Cycle %d (%.1f min) - Map: %dx%d | FPS: %.1f | Budget: %zu | Queue: %zu | Tokens/cycle: %.0f",
                    gameCycleCount,
                    gameCycleCount / (60.0 * MILLI2CYCLES(1000)),
                    mapSize, mapSize,
                    avgFps,
                    negotiatedBudget,
                    pathRequestQueue.size(),
                    tokensPerCycle);
        }

        musicPlayer->musicCheck();

        // End timing this rendered frame
        const Uint64 frameEndPerf = SDL_GetPerformanceCounter();
        previousFrameEndPerf=frameEndPerf;
        const double thisFrameMs = getElapsedMs(frameStartPerf, frameEndPerf);
        frameTiming.totalMs += thisFrameMs;
        frameTiming.totalGameCycles += frameTiming.gameCyclesThisFrame;
        frameTiming.totalTurretScans += frameTiming.turretScansThisFrame;
        frameTiming.turretScanMs += frameTiming.turretScanMsThisFrame;
        frameTiming.frameCount++;
        ++frameTiming.frameMsHistogram[std::min<size_t>(frameTiming.frameMsHistogram.size() - 1,
                                                        static_cast<size_t>(thisFrameMs))];
        if (catchUpBudgetSpent) ++frameTiming.catchUpLimitedFrames;

        if(bShowFPS) {
            const auto smooth = [](float& value, double sample) { value = 0.95f*value + 0.05f*static_cast<float>(sample); };
            const double measured = frameTiming.aiMsThisFrame + frameTiming.citySimMsThisFrame
                + frameTiming.unitsMsThisFrame + frameTiming.structuresMsThisFrame
                + frameTiming.pathfindingMsThisFrame + frameTiming.renderingMsThisFrame;
            smooth(frameOverlay.cycles, frameTiming.gameCyclesThisFrame);
            smooth(frameOverlay.ai, frameTiming.aiMsThisFrame);
            smooth(frameOverlay.city, frameTiming.citySimMsThisFrame);
            smooth(frameOverlay.units, frameTiming.unitsMsThisFrame);
            smooth(frameOverlay.structures, frameTiming.structuresMsThisFrame);
            smooth(frameOverlay.path, frameTiming.pathfindingMsThisFrame);
            smooth(frameOverlay.render, frameTiming.renderingMsThisFrame);
            smooth(frameOverlay.other, std::max(0.0, thisFrameMs - measured));
        }

        auto& perf = AITelemetry::log();
        if (perf.enabled()) {
            const auto us = [](double ms) { return static_cast<int64_t>(ms*1000); };
            const auto record = [&](const char* name, double ms) { perf.performance(gameCycleCount,-1,name,us(ms)); };
            record("frame",thisFrameMs);
            record("frame.ai",frameTiming.aiMsThisFrame);
            record("frame.city",frameTiming.citySimMsThisFrame);
            record("frame.path",frameTiming.pathfindingMsThisFrame);
            record("frame.units",frameTiming.unitsMsThisFrame);
            record("frame.structures",frameTiming.structuresMsThisFrame);
            record("frame.render",frameTiming.renderingMsThisFrame);
            record("frame.network",frameTiming.networkWaitMsThisFrame);
            record("frame.input",inputMsThisFrame);
            record("frame.commands",commandsMsThisFrame);
            perf.performance(gameCycleCount,-1,"frame.cycles",frameTiming.gameCyclesThisFrame,-1,false);
            perf.performance(gameCycleCount,-1,"frame.catchup_limited",catchUpBudgetSpent,-1,false);
            perf.performance(gameCycleCount,-1,"frame.units_count",unitList.size(),-1,false);
            perf.performance(gameCycleCount,-1,"frame.structures_count",structureList.size(),-1,false);
            perf.performance(gameCycleCount,-1,"frame.tick_ms",getGameSpeed(),-1,false);
            perf.performance(gameCycleCount,-1,"frame.paused",bPause,-1,false);
            if (perf.isWorstFrame(us(thisFrameMs)) || thisFrameMs>=100.0) {
                const auto context=AITelemetry::Record()
                .set("kind","game_frame").set("start_cycle",frameStartCycle)
                .set("input_us",us(inputMsThisFrame)).set("commands_us",us(commandsMsThisFrame))
                .set("menu_open",pInGameMenu!=nullptr || pInGameMentat!=nullptr || pWaitingForOtherPlayers!=nullptr)
                .set("input_focus",(SDL_GetWindowFlags(window)&SDL_WINDOW_INPUT_FOCUS)!=0)
                .set("ai_us",us(frameTiming.aiMsThisFrame)).set("city_us",us(frameTiming.citySimMsThisFrame))
                .set("path_us",us(frameTiming.pathfindingMsThisFrame)).set("render_us",us(frameTiming.renderingMsThisFrame))
                .set("units_us",us(frameTiming.unitsMsThisFrame)).set("structures_us",us(frameTiming.structuresMsThisFrame))
                .set("network_us",us(frameTiming.networkWaitMsThisFrame))
                .set("worst_house",frameTiming.aiWorstHouseIdxThisFrame).set("worst_house_us",us(frameTiming.aiWorstHouseMsThisFrame))
                .set("cycles",frameTiming.gameCyclesThisFrame).set("queue",pathRequestQueue.size())
                .set("path_nodes",frameTiming.pathTokensThisFrame).set("paths",frameTiming.totalPathsProcessedThisFrame)
                .set("units",unitList.size()).set("structures",structureList.size())
                .set("tick_ms",getGameSpeed()).set("paused",bPause);
                perf.slowFrame(gameCycleCount,us(thisFrameMs),context);
                perf.frameStall(gameCycleCount,us(thisFrameMs),context);
            }
            perf.flushPerformance(gameCycleCount);
        }

        // Frame-spike detection: any single frame slower than ~50 FPS is a
        // visible stutter even if the rolling average looks fine. Log a one-
        // line breakdown so we can correlate the spike with whatever phase
        // ate the time (AI build, structures, units, pathfinding, render).
        // Skip the first 60 frames to suppress warm-up noise.
        constexpr double kFrameSpikeThresholdMs = 20.0;
        constexpr Uint32 kSpikeWarmupFrames = 60;
        static Uint32 lastSpikeLogCycle = 0;
        if (thisFrameMs > kFrameSpikeThresholdMs
            && frameTiming.frameCount > kSpikeWarmupFrames
            // Rate-limit smaller spikes to one per 10 cycles; keep every
            // substantial stall even when adjacent frames are worse.
            && (thisFrameMs>=100.0 || gameCycleCount - lastSpikeLogCycle >= 10 || lastSpikeLogCycle == 0)) {
            lastSpikeLogCycle = gameCycleCount;
            logPerformance("[FRAME SPIKE] Cycle %u frame=%.1fms cycles=%d ai=%.1f(worst h%d=%.1f)"
                           " citySim=%.1f units=%.1f"
                           " (tgt=%.1f nav=%.1f move=%.1f turn=%.1f vis=%.1f)"
                           " struct=%.1f path=%.1f render=%.1f net=%.1f"
                           " turretScan=%.1f(%dx) sim_avg=%.1f units=%d queue=%zu",
                gameCycleCount, thisFrameMs, frameTiming.gameCyclesThisFrame,
                frameTiming.aiMsThisFrame,
                frameTiming.aiWorstHouseIdxThisFrame, frameTiming.aiWorstHouseMsThisFrame,
                frameTiming.citySimMsThisFrame,
                frameTiming.unitsMsThisFrame,
                frameTiming.unitTargetingMsThisFrame, frameTiming.unitNavigateMsThisFrame,
                frameTiming.unitMoveMsThisFrame, frameTiming.unitTurnMsThisFrame,
                frameTiming.unitVisibilityMsThisFrame,
                frameTiming.structuresMsThisFrame, frameTiming.pathfindingMsThisFrame,
                frameTiming.renderingMsThisFrame, frameTiming.networkWaitMsThisFrame,
                frameTiming.turretScanMsThisFrame, frameTiming.turretScansThisFrame,
                frameTiming.simMsAvg, frameTiming.unitCount,
                pathRequestQueue.size());
        }
        
        // Track max values
        if(thisFrameMs > frameTiming.maxTotalMs) frameTiming.maxTotalMs = thisFrameMs;
        if(frameTiming.gameCyclesThisFrame > frameTiming.maxGameCyclesPerFrame) {
            frameTiming.maxGameCyclesPerFrame = frameTiming.gameCyclesThisFrame;
        }
        if(frameTiming.totalPathsProcessedThisFrame > frameTiming.maxPathsPerFrame) {
            frameTiming.maxPathsPerFrame = frameTiming.totalPathsProcessedThisFrame;
        }
        
        // Track min values (per frame)
        if(frameTiming.gameCyclesThisFrame < frameTiming.minGameCyclesPerFrame) {
            frameTiming.minGameCyclesPerFrame = frameTiming.gameCyclesThisFrame;
        }
        if(frameTiming.aiMsThisFrame < frameTiming.minAiMs) frameTiming.minAiMs = frameTiming.aiMsThisFrame;
        if(frameTiming.unitsMsThisFrame < frameTiming.minUnitsMs) frameTiming.minUnitsMs = frameTiming.unitsMsThisFrame;
        if(frameTiming.structuresMsThisFrame < frameTiming.minStructuresMs) frameTiming.minStructuresMs = frameTiming.structuresMsThisFrame;
        if(frameTiming.pathfindingMsThisFrame < frameTiming.minPathfindingMs) frameTiming.minPathfindingMs = frameTiming.pathfindingMsThisFrame;
        if(frameTiming.renderingMsThisFrame < frameTiming.minRenderingMs) frameTiming.minRenderingMs = frameTiming.renderingMsThisFrame;
        if(frameTiming.networkWaitMsThisFrame < frameTiming.minNetworkWaitMs) frameTiming.minNetworkWaitMs = frameTiming.networkWaitMsThisFrame;
        
        // Track max values (per frame)
        if(frameTiming.aiMsThisFrame > frameTiming.maxAiMs) frameTiming.maxAiMs = frameTiming.aiMsThisFrame;
        if(frameTiming.unitsMsThisFrame > frameTiming.maxUnitsMs) frameTiming.maxUnitsMs = frameTiming.unitsMsThisFrame;
        if(frameTiming.structuresMsThisFrame > frameTiming.maxStructuresMs) frameTiming.maxStructuresMs = frameTiming.structuresMsThisFrame;
        if(frameTiming.pathfindingMsThisFrame > frameTiming.maxPathfindingMs) frameTiming.maxPathfindingMs = frameTiming.pathfindingMsThisFrame;
        if(frameTiming.renderingMsThisFrame > frameTiming.maxRenderingMs) frameTiming.maxRenderingMs = frameTiming.renderingMsThisFrame;
        if(frameTiming.networkWaitMsThisFrame > frameTiming.maxNetworkWaitMs) frameTiming.maxNetworkWaitMs = frameTiming.networkWaitMsThisFrame;
        if(frameTiming.turretScanMsThisFrame > frameTiming.maxTurretScanMs) frameTiming.maxTurretScanMs = frameTiming.turretScanMsThisFrame;
        if(frameTiming.turretScanMsThisFrame < frameTiming.minTurretScanMs && frameTiming.turretScansThisFrame > 0) frameTiming.minTurretScanMs = frameTiming.turretScanMsThisFrame;
        if(frameTiming.turretScansThisFrame > frameTiming.maxTurretScansPerFrame) frameTiming.maxTurretScansPerFrame = frameTiming.turretScansThisFrame;
        
        // Log every 2 minutes as backup (reduced from 30s; main logs happen on budget changes)
        const Uint32 now = SDL_GetTicks();
        if(now - lastTimingLogMs >= 120000) {
            logFrameTiming();
            lastTimingLogMs = now;
        }

        // Browser build: hand control back to the event loop once per frame so
        // lockstep commands and transport events keep arriving mid-game.
        yieldFrameToBrowser();

    } while (!bQuitGame && !finishedLevel);

    // Match log: what each house's unit and building types destroyed against what they cost.
    for(const auto& entry : house) if(entry) entry->logUnitEconomy("end");

    // The host's game has run its last cycle (won, lost, or quit). Spectators that are behind get
    // the rest of it now, past their replay window, and acknowledge the end; the host waits for
    // that, at most a few seconds, before anything can close the session. A spectator then plays
    // to the same last cycle after the host has gone. Not when a checkpoint replaces this Game.
    if(pNetworkManager && pNetworkManager->isServer() && !pNetworkManager->lateJoinReady()) {
        pNetworkManager->endObserverStreams(gameCycleCount);
        const Uint32 until = SDL_GetTicks() + 3000;
        while(!pNetworkManager->observerStreamsDelivered() && !SDL_TICKS_PASSED(SDL_GetTicks(), until)) {
            pNetworkManager->update();
            SDL_Delay(5);
        }
        if(!pNetworkManager->observerStreamsDelivered())
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Not every spectator confirmed the end of the game");
    }
}

void Game::initializeGameLoop() {
    AchievementEvents::begin(*this, achievementCheckpointKey, achievementResumed,
        !bReplay && !bCheatsEnabled && !isObserving()
        && (gameType == GameType::CustomMultiplayer
            || !gameInitSettings.getGameOptions().immortalHumanPlayer));
    if(pInterface == nullptr) {
        pInterface = std::make_unique<GameInterface>();
        // Observation always gets the minimap, without the activation animation or voice -
        // there is no radar installation here, only a view. RadarView::update() keeps it on.
        if(isObserving()) {
            pInterface->getRadarView().setRadarMode(true);
        } else if(gameState == GameState::Loading) {
            pInterface->getRadarView().setRadarMode(pLocalHouse->hasRadarOn());
        } else if(pLocalHouse->hasRadarOn()) {
            pInterface->getRadarView().switchRadarMode(true);
        }
    }

    // Configure hardware-accelerated rendering with pixel-perfect scaling
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");  // Use nearest-neighbor scaling for pixel-perfect look
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");       // Enable render batching for performance
    // Note: Renderer driver is set in setVideoMode(), no need to override here
    
    // Enable hardware acceleration
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    
    if(screenTexture != nullptr) {
        SDL_SetTextureScaleMode(screenTexture, SDL_ScaleModeNearest);
    }

    gameState = GameState::Running;
    for(auto& owner : house) if(owner) owner->enforceCreditCapacity();
    finishedLevel = false;
    bShowTime = winFlags & WINLOSEFLAGS_TIMEOUT;

    // Initialize DuneCity simulation
    if (citySimEnabled_ && currentGameMap != nullptr && !citySimulation_) {
        citySimulation_ = std::make_unique<DuneCity::CitySimulation>();
        citySimulation_->init(currentGameMap->getSizeX(), currentGameMap->getSizeY());
        // City Effects is implicitly on whenever the city sim itself is
        // on — the GameOptions.ini toggle is kept for explicit overrides
        // but should never silently leave a city-mode game with the
        // pollution/land-value/crime/growth pipeline disabled.
        citySimulation_->setCityEffectsEnabled(true);
    }

    // Check if a player has lost
    for(int j = 0; j < NUM_HOUSES; j++) {
        if(house[j] != nullptr && !house[j]->isAlive()) {
            house[j]->lose(true);
        }
    }

    initializeReplay();
    initializeNetwork();
    musicPlayer->changeMusic(MUSIC_PEACE);
    AgentSeat::startSeats(*this);
}

void Game::renderFrame() {
    const Uint64 renderStart = SDL_GetPerformanceCounter();

    refreshZoomBoard();
    // The interface picture is smaller than the window. A Mega Drive map goes on the window directly, where its
    // pixels can be whole ones, and the interface over it: transparent there, its colours already multiplied by alpha.
    static const SDL_BlendMode premultiplied = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    SDL_BlendMode usualBlendMode = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(screenTexture, &usualBlendMode);
    zoomBoardToWindow = (zoomWholePixels || zoomHighResRetina) && screenborder->drawsOffscreen() && zoomBoardTexture
        && SDL_SetTextureBlendMode(screenTexture, premultiplied) == 0;

    SDL_SetRenderTarget(renderer, screenTexture);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, zoomBoardToWindow ? 0 : 255);
    SDL_RenderClear(renderer);

    drawScreen();

    // Copy to main screen and present in one step
    SDL_SetRenderTarget(renderer, nullptr);
    if(zoomBoardToWindow) {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        const SDL_Rect& area = screenborder->getScreenRect();
        if(zoomWholePixels) {
            const SDL_Rect& board = screenborder->getDrawingRect();
            const double scale = ZoomSteps::WholePixels::ratio(zoomStep, zoomPixelScale) / zoomPixelScale;
            const SDL_FRect onWindow = { static_cast<float>(area.x), static_cast<float>(area.y),
                                         static_cast<float>(board.w * scale), static_cast<float>(board.h * scale) };
            SDL_RenderSetClipRect(renderer, &area);
            SDL_RenderCopyF(renderer, zoomBoardTexture.get(), nullptr, &onWindow);
            SDL_RenderSetClipRect(renderer, nullptr);
        } else {
            // High Res Retina board: rendered directly at native display pixels, copied 1:1 to window.
            SDL_RenderCopy(renderer, zoomBoardTexture.get(), nullptr, &area);
        }
    }
    SDL_RenderCopy(renderer, screenTexture, nullptr, nullptr);
    if(zoomBoardToWindow) SDL_SetTextureBlendMode(screenTexture, usualBlendMode);
    zoomBoardToWindow = false;      // drawScreen() has other callers, which want the whole picture
    // Menus use the arrow without discarding the pending gameplay command.
    const bool modalOpen = pInGameMenu || pInGameMentat || pWaitingForOtherPlayers;
    presentWithCursor(modalOpen ? CursorMode_Normal : currentCursorMode, !modalOpen);
    
    const Uint64 renderEnd = SDL_GetPerformanceCounter();
    const double renderMs = getElapsedMs(renderStart, renderEnd);
    frameTiming.renderingMs += renderMs;
    frameTiming.renderingMsThisFrame += renderMs;
}

void Game::processInput() {
    // Process all input through doInput() which handles both menu and game input
    doInput();
    
    // Handle menu state changes after input processing
    if(pInGameMenu != nullptr) {
        if(bMenu == false) {
            pInGameMenu.reset();
            resumeGame();
        }
        return;
    } else if(pInGameMentat != nullptr) {
        if(bMenu == false) {
            pInGameMentat.reset();
            resumeGame();
        }
        return;
    } else if(pWaitingForOtherPlayers != nullptr) {
        if(bMenu == false) {
            pWaitingForOtherPlayers.reset();
        }
        return;
    }

    // Only update interface and network if no menu is active
    pInterface->updateObjectInterface();

    if(pNetworkManager != nullptr && bSelectionChanged) {
        pNetworkManager->sendSelectedList(selectedList);
        bSelectionChanged = false;
    }
}

void Game::updateGameState() {
    if(isGamePaused()) {
        return;
    }

    if(isSpectating() && !observerCyclePrepared) return;
    if(pNetworkManager && pNetworkManager->isServer() && pNetworkManager->hasObserverStreams()) {
        OMemoryStream frame; frame.open(); frame.writeUint32(negotiatedBudget);
        std::string fingerprint;
        if(gameCycleCount%GameStateDigest::kDigestIntervalCycles==0) {
            Uint8 encoded[GameStateDigest::kEncodedSize]; GameStateDigest::encode(computeStateDigest(),encoded);
            fingerprint.assign(reinterpret_cast<const char*>(encoded),sizeof(encoded));
        }
        frame.writeString(fingerprint);
        const auto& commands=cmdManager.commandsAt(gameCycleCount);
        frame.writeUint32(commands.size()); for(const auto& command : commands) command.save(frame);
        pNetworkManager->publishObserverCycle(gameCycleCount,std::string(frame.getData(),frame.getDataLength()));
    }
    observerCyclePrepared=false;
    // Defeats during this cycle are decided at its end (checkWatchedGameDecided).
    inGameCycle = true;
    pInterface->getRadarView().update();
    cmdManager.executeCommands(gameCycleCount);

    // Time AI/house updates (this is where QuantBot and other AI runs).
    // Track per-house worst case so a frame-spike log can name the
    // offending player if one house ate most of the AI budget.
    Uint64 aiStart = SDL_GetPerformanceCounter();
    double worstHouseMs = 0.0;
    int worstHouseIdx = -1;
    for(int i = 0; i < NUM_HOUSES; i++) {
        if(house[i] != nullptr) {
            const Uint64 houseStart = SDL_GetPerformanceCounter();
            house[i]->update();
            const Uint64 houseEnd = SDL_GetPerformanceCounter();
            const double houseMs = getElapsedMs(houseStart, houseEnd);
            AITelemetry::log().performance(gameCycleCount,i,"house.update",static_cast<int64_t>(houseMs*1000));
            if(houseMs > worstHouseMs) {
                worstHouseMs = houseMs;
                worstHouseIdx = i;
            }
            // Log any single-house update that took > 10ms — that's already
            // half a 60fps frame budget gone to one AI.
            if(houseMs > 10.0) {
                logPerformance("[AI SPIKE] Cycle %u house=%d update=%.1fms",
                    gameCycleCount, i, houseMs);
            }
        }
    }
    Uint64 aiEnd = SDL_GetPerformanceCounter();
    const double aiMs = getElapsedMs(aiStart, aiEnd);
    frameTiming.aiMs += aiMs;
    frameTiming.aiMsThisFrame += aiMs;
    if (worstHouseMs > frameTiming.aiWorstHouseMsThisFrame) {
        frameTiming.aiWorstHouseMsThisFrame = worstHouseMs;
        frameTiming.aiWorstHouseIdxThisFrame = worstHouseIdx;
    }

    screenborder->update();
    triggerManager.trigger(gameCycleCount);

    // Units hidden inside nothing are put back on the map here, on a fixed cadence read only from
    // the cycle counter: a continuous match, a loaded save, a restored observer and a replay all
    // reconcile at the same cycles, whatever the worker count is.
    if(gameCycleCount > 0 && (gameCycleCount % transportContainmentIntervalCycles) == 0) {
        reconcileTransportContainment();
    }

    processObjects();

    // DuneCity: advance one phase of the city simulation
    if (citySimEnabled_ && citySimulation_) {
        try {
            const Uint64 citySimStart = SDL_GetPerformanceCounter();
            citySimulation_->advancePhase(gameCycleCount);
            const Uint64 citySimEnd = SDL_GetPerformanceCounter();
            const double citySimMs = getElapsedMs(citySimStart, citySimEnd);
            frameTiming.citySimMsThisFrame += citySimMs;
            if(citySimMs > 10.0) {
                logPerformance("[CITYSIM SPIKE] Cycle %u advancePhase=%.1fms",
                    gameCycleCount, citySimMs);
            }
        } catch(const std::exception& e) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                "Game::updateGameState: citySim advancePhase threw (%s) at cycle=%u",
                e.what(), gameCycleCount);
        } catch(...) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                "Game::updateGameState: citySim advancePhase threw unknown exception at cycle=%u",
                gameCycleCount);
        }

        // Power shortage warning: notify player when zones lose power
        if (citySimulation_->isPowerShortageJustStarted()) {
            int32_t unpowered = citySimulation_->getUnpoweredZoneCount();
            currentGame->addToNewsTicker(fmt::sprintf(_("WARNING: Power shortage! %d zones unpowered"), unpowered));
        }

        // City aircraft are launched by the Airport itself, in
        // Airport::updateCityAircraft() — the direct counterpart of Micropolis
        // simulate.cpp::doAirport(). Keeping a second map-wide spawn loop here
        // would give every airport two independent chances per pass.
    }

    // Authored mission goals read the city state the phase above just produced.
    missionObjectives.update(*this);
    RazorMissionRules::update(*this);

    if((indicatorFrame != NONE_ID) && (--indicatorTimer <= 0)) {
        indicatorTimer = indicatorTime;
        if(++indicatorFrame > 2) {
            indicatorFrame = NONE_ID;
        }
    }

    inGameCycle = false;
    if(watchedDecisionPending) {
        watchedDecisionPending = false;
        checkWatchedGameDecided();
    }

    gameCycleCount++;
    
    // Apply any pending budget changes (deterministic, cycle-based)
    applyPendingBudgetChanges();
    
    // PHASE 1: Cycle-based budget adjustment (deterministic, every 375 cycles ~7.5s at 50Hz)
    checkBudgetAdjustment();
    
    // MULTIPLAYER FIX (Issue #8): Cycle-based combat stats dump (deterministic)
    // Combat stats logging disabled (broken anti-air analysis)
    /*if(combatStats.lastDumpCycle == 0) {
        combatStats.lastDumpCycle = gameCycleCount;
    } else if((gameCycleCount - combatStats.lastDumpCycle) >= MILLI2CYCLES(30000)) {
        dumpCombatStats();
        combatStats.lastDumpCycle = gameCycleCount;
    }*/
    
    // MULTIPLAYER FIX (Issue #9): Cycle-based finished level timer (deterministic)
    if(finished && (gameCycleCount - finishedLevelCycle > MILLI2CYCLES(END_WAIT_TIME))) {
        finishedLevel = true;
    }
    
    if(takePeriodicalScreenshots && ((gameCycleCount % (MILLI2CYCLES(10*1000))) == 0)) {
        takeScreenshot();
    }

    // Taken here, at a precise point in the simulation: cycle gameCycleCount-1 is fully applied
    // and the counter has just become gameCycleCount. Every peer reaches this same point for
    // the same cycle, which is what makes two digests comparable at all.
    updateStateDigests();
    if(pNetworkManager && isSpectating()) pNetworkManager->observerAdvanced(gameCycleCount);

    musicPlayer->musicCheck();
}

void Game::initializeReplay() {
    if(bReplay) {
        cmdManager.setReadOnly(true);
    } else if(!AgentSeat::hostsAgents(*this)) {
        // A game with agent seats records no replay: their orders bypass the command list.
        char tmp[FILENAME_MAX];
        fnkdat("replay/auto.rpl", tmp, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT);
        const std::string replayname(tmp);
        
        auto pStream = std::make_unique<OFileStream>();
        if(pStream->open(replayname)) {
            pStream->writeString(getLocalPlayerName());
            gameInitSettings.save(*pStream);
            cmdManager.save(*pStream);
            pStream->flush();
            cmdManager.setStream(std::move(pStream));
        } else {
            quitGame();
        }
    }
}

void Game::initializeNetwork() {
    if(pNetworkManager != nullptr) {
        pNetworkManager->beginSimulation(gameInitSettings.getRandomSeed());
        pNetworkManager->setOnReceiveChatMessage(
            std::bind(&ChatManager::addChatMessage, &(pInterface->getChatManager()), 
            std::placeholders::_1, std::placeholders::_2));
        pNetworkManager->setOnReceiveCommandList(
            std::bind(&CommandManager::addCommandList, &cmdManager, 
            std::placeholders::_1, std::placeholders::_2));
        pNetworkManager->setOnReceiveSelectionList(
            std::bind(&Game::onReceiveSelectionList, this, 
            std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
        pNetworkManager->setOnPeerDisconnected(
            std::bind(&Game::onPeerDisconnected, this, 
            std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
        
        // Multiplayer budget negotiation callbacks
        pNetworkManager->setOnReceiveClientStats(
            std::bind(&Game::handleClientStats, this,
            std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, 
            std::placeholders::_4, std::placeholders::_5, std::placeholders::_6));
        pNetworkManager->setOnReceiveSetPathBudget(
            std::bind(&Game::handleSetPathBudget, this,
            std::placeholders::_1, std::placeholders::_2));

        pNetworkManager->setOnReceiveMatchControl([this](Uint32 revision, Uint32 speed, Uint32 pause, Uint32 resumed) {
            handleMatchControl(revision, speed, pause, resumed);
        });
        pNetworkManager->setOnReceiveMatchResumeRequest([this](const std::string& name, Uint32 pause) {
            handleMatchResumeRequest(name, pause);
        });
        if (pNetworkManager->isServer()) matchControl.revision = 1;

        // Deterministic state digests travel in the relay diagnostic envelope, not as a game
        // packet, so the ENet wire format and NETWORK_PROTOCOL_VERSION are untouched.
        pNetworkManager->setOnReceiveRelayDiagnostic(
            [this](const std::string& peerName, std::uint8_t kind, const std::uint8_t* payload,
                   std::size_t length) {
                if(kind != static_cast<std::uint8_t>(RoomRelay::DiagnosticKind::StateDigest)) {
                    return;
                }
                GameStateDigest::Digest digest;
                if(!GameStateDigest::decode(payload, length, digest)) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                                "Game: unusable state digest from '%s'", peerName.c_str());
                    return;
                }
                onRemoteStateDigest(peerName, digest);
            });

        localStateDigests.clear();
        pendingRemoteDigests.clear();
        stateDivergenceReported = false;
        lockstepStallReported = false;
        lastStateDigestCycle = 0;

        // Fix the relay allowance at match start. Moving it backwards later could put new
        // input into a cycle the other peer has already processed.
        Uint32 networkBuffer = 0;
        if(pNetworkManager->isRelayHttpPollingSession()) {
            const Uint32 relayRoundTripMs = pNetworkManager->getRelayServerRoundTripTimeMs();
            const int gameSpeedMs = getGameSpeed();
            networkBuffer = CommandBufferPolicy::relayCommandBufferCycles(relayRoundTripMs, gameSpeedMs);
            SDL_Log("Network buffer set to %u cycles (relay hop: %ums%s, allowance: %ums, %dms per cycle)",
                    static_cast<unsigned>(networkBuffer), static_cast<unsigned>(relayRoundTripMs),
                    relayRoundTripMs == 0 ? " - not sampled yet" : "",
                    static_cast<unsigned>(networkBuffer * gameSpeedMs), gameSpeedMs);
        } else {
            // Preserve the existing ENet and WebSocket RTT formula and Internet minimum.
            const int rttBuffer = MILLI2CYCLES(pNetworkManager->getMaxPeerRoundTripTime()) + 5;
            const bool isLAN = pNetworkManager->isLANServer();
            networkBuffer = isLAN ? rttBuffer : std::max(rttBuffer, 10);
            SDL_Log("Network buffer set to %u cycles (RTT: %dms, %s)",
                    static_cast<unsigned>(networkBuffer), pNetworkManager->getMaxPeerRoundTripTime(),
                    isLAN ? "LAN" : "Internet");
        }

        cmdManager.setNetworkCycleBuffer(networkBuffer);
        if(isSpectating()) {
            loadObserverRuntime(pNetworkManager->takeObserverRuntime());
            pNetworkManager->observerLoaded(gameCycleCount);
        }
    }
}


void Game::resumeGame()
{
    bMenu = false;
    // Only undo the pause this host menu requested. A pre-existing pause, or a
    // later manual pause from another player, keeps its explicit Resume action.
    if(pNetworkManager != nullptr) {
        if(pNetworkManager->isServer() && menuPause) {
            menuPause->closed = true;
            if(menuPause->pauseCycle != 0) {
                const auto cycle = menuPause->pauseCycle;
                menuPause.reset();
                if(matchControl.pauseCycle == cycle) handleMatchResumeRequest(localPlayerName, cycle);
            }
            // If the command is still in flight, executeMatchPause releases it.
        }
        return;
    }
    if(bPause && AITelemetry::log().enabled()) {
        AITelemetry::log().write(gameCycleCount,-1,-1,"pause_changed",
            AITelemetry::Record().set("paused",false).set("source","resume"));
    }
    bPause = false;
    

}

void Game::pauseGame(const char* source) {
    // Menus stay local in multiplayer. The explicit Pause button uses lockstep
    // to stop the match and a host control message to resume it.
    // A watched Dune Bench match is live and waits for nobody.
    if(pNetworkManager != nullptr || AgentSeat::matchWatched()) {
        return;
    }
    if(!bPause && AITelemetry::log().enabled()) {
        AITelemetry::log().write(gameCycleCount,-1,-1,"pause_changed",
            AITelemetry::Record().set("paused",true).set("source",source).set("menu_open",bMenu));
    }
    bPause = true;
    

}

void Game::logFrameTiming() {
    if(frameTiming.frameCount <= 0) {
        return;
    }
    if(bPause) {
        return;
    }

    const double avgAi = frameTiming.aiMs / frameTiming.frameCount;
    const double avgUnits = frameTiming.unitsMs / frameTiming.frameCount;
    const double avgStructures = frameTiming.structuresMs / frameTiming.frameCount;
    const double avgPathfinding = frameTiming.pathfindingMs / frameTiming.frameCount;
    const double avgNetworkWait = frameTiming.networkWaitMs / frameTiming.frameCount;
    const double avgRendering = frameTiming.renderingMs / frameTiming.frameCount;
    const double avgTotal = frameTiming.totalMs / frameTiming.frameCount;
    const double avgFps = avgTotal > 0.0 ? 1000.0 / avgTotal : 0.0;
    const double maxFps = frameTiming.maxTotalMs > 0.0 ? 1000.0 / frameTiming.maxTotalMs : 0.0;
    const double avgGameCycles = static_cast<double>(frameTiming.totalGameCycles) / frameTiming.frameCount;
    
    // Pathfinding detailed stats
    const double avgPathsPerFrame = static_cast<double>(frameTiming.totalPathsProcessed) / frameTiming.frameCount;
    const double avgPathsPerCycle = frameTiming.totalGameCycles > 0 ? 
        static_cast<double>(frameTiming.totalPathsProcessed) / frameTiming.totalGameCycles : 0.0;
    const double avgPathfindingPerCycle = frameTiming.totalGameCycles > 0 ? 
        avgPathfinding / avgGameCycles : 0.0;
    const double avgMsPerPath = frameTiming.totalPathsProcessed > 0 ? 
        avgPathfinding / avgPathsPerFrame : 0.0;

    const int mapSize = (currentGameMap != nullptr) ? currentGameMap->getSizeX() : 0;
    
    logPerformance("[Performance] === AVERAGES over %d frames ===", frameTiming.frameCount);
    logPerformance("[Performance] Map: %dx%d | Units: %d", mapSize, mapSize, frameTiming.unitCount);
    logPerformance("[Performance] FPS: %.1f | Frame: %.2fms",
        avgFps, avgTotal);
    logPerformance("[Performance] GameCycles/Frame: min=%d avg=%.1f max=%d",
        frameTiming.minGameCyclesPerFrame, avgGameCycles, frameTiming.maxGameCyclesPerFrame);
    logPerformance("[Performance] AI:         min=%.2fms avg=%.2fms max=%.2fms",
        frameTiming.minAiMs, avgAi, frameTiming.maxAiMs);
    logPerformance("[Performance] Units:      min=%.2fms avg=%.2fms max=%.2fms",
        frameTiming.minUnitsMs, avgUnits, frameTiming.maxUnitsMs);
    
    // Detailed unit breakdown
    const double avgTargeting = frameTiming.unitTargetingMs / frameTiming.frameCount;
    const double avgNavigate = frameTiming.unitNavigateMs / frameTiming.frameCount;
    const double avgMove = frameTiming.unitMoveMs / frameTiming.frameCount;
    const double avgTurn = frameTiming.unitTurnMs / frameTiming.frameCount;
    const double avgVisibility = frameTiming.unitVisibilityMs / frameTiming.frameCount;
    const double unitsTotal = avgTargeting + avgNavigate + avgMove + avgTurn + avgVisibility;
    logPerformance("[Performance]   ↳ Targeting:   %.2fms (%.1f%%)", avgTargeting, unitsTotal > 0 ? (avgTargeting/unitsTotal*100) : 0);
    logPerformance("[Performance]   ↳ Navigate:    %.2fms (%.1f%%)", avgNavigate, unitsTotal > 0 ? (avgNavigate/unitsTotal*100) : 0);
    logPerformance("[Performance]   ↳ Move:        %.2fms (%.1f%%)", avgMove, unitsTotal > 0 ? (avgMove/unitsTotal*100) : 0);
    logPerformance("[Performance]   ↳ Turn:        %.2fms (%.1f%%)", avgTurn, unitsTotal > 0 ? (avgTurn/unitsTotal*100) : 0);
    logPerformance("[Performance]   ↳ Visibility:  %.2fms (%.1f%%)", avgVisibility, unitsTotal > 0 ? (avgVisibility/unitsTotal*100) : 0);
    
    logPerformance("[Performance] Structures: min=%.2fms avg=%.2fms max=%.2fms",
        frameTiming.minStructuresMs, avgStructures, frameTiming.maxStructuresMs);
    logPerformance("[Performance] Pathfinding: min=%.2fms avg=%.2fms max=%.2fms",
        frameTiming.minPathfindingMs, avgPathfinding, frameTiming.maxPathfindingMs);
    logPerformance("[Performance] NetworkWait: min=%.2fms avg=%.2fms max=%.2fms",
        frameTiming.minNetworkWaitMs, avgNetworkWait, frameTiming.maxNetworkWaitMs);
    logPerformance("[Performance] Rendering:  min=%.2fms avg=%.2fms max=%.2fms",
        frameTiming.minRenderingMs, avgRendering, frameTiming.maxRenderingMs);
    logPerformance("[Performance] Pathfinding Detail: %.1f paths/frame | %.2f paths/cycle | %.2fms/cycle | %.2fms/path",
        avgPathsPerFrame, avgPathsPerCycle, avgPathfindingPerCycle, avgMsPerPath);
    
    // Turret scan detailed stats
    const double avgTurretScans = static_cast<double>(frameTiming.totalTurretScans) / frameTiming.frameCount;
    const double avgTurretScanMs = frameTiming.turretScanMs / frameTiming.frameCount;
    const double avgMsPerTurretScan = frameTiming.totalTurretScans > 0 ? 
        frameTiming.turretScanMs / frameTiming.totalTurretScans : 0.0;
    logPerformance("[Performance] Turret Scans: %.1f scans/frame | %.2fms total/frame | %.4fms/scan",
        avgTurretScans, avgTurretScanMs, avgMsPerTurretScan);
    logPerformance("[Performance] Turret Scan Range: min=%.2fms max=%.2fms | Peak: %d scans/frame",
        frameTiming.minTurretScanMs, frameTiming.maxTurretScanMs, frameTiming.maxTurretScansPerFrame);
    
    // Phase 1: Token/node statistics
    const double avgTokensPerFrame = frameTiming.frameCount > 0 ? 
        static_cast<double>(frameTiming.totalPathTokens) / frameTiming.frameCount : 0.0;
    logPerformance("[Performance] === TOKEN STATISTICS (Phase 1) ===");
    logPerformance("[Performance] Tokens/Frame: avg=%.1f max=%zu total=%zu",
        avgTokensPerFrame, frameTiming.maxPathTokensPerFrame, frameTiming.totalPathTokens);
    logPerformance("[Performance] Tokens/Cycle: avg=%.1f±%.1f max=%zu",
        frameTiming.pathTokensPerCycleStats.mean, 
        frameTiming.pathTokensPerCycleStats.ci95(),
        frameTiming.maxPathTokensPerCycle);
    logPerformance("[Performance] Paths/Cycle: avg=%.2f±%.2f",
        frameTiming.pathsPerCycleStats.mean,
        frameTiming.pathsPerCycleStats.ci95());
    
    // Token distribution per path
    if(frameTiming.tokensPerCompletedPathStats.sampleCount > 0) {
        logPerformance("[Performance] Tokens/CompletedPath: avg=%.1f±%.1f min=%zu max=%zu (n=%zu)",
            frameTiming.tokensPerCompletedPathStats.mean,
            frameTiming.tokensPerCompletedPathStats.ci95(),
            frameTiming.minTokensPerCompletedPath,
            frameTiming.maxTokensPerCompletedPath,
            frameTiming.tokensPerCompletedPathStats.sampleCount);
    }
    if(frameTiming.tokensPerFailedPathStats.sampleCount > 0) {
        logPerformance("[Performance] Tokens/FailedPath: avg=%.1f±%.1f min=%zu max=%zu (n=%zu)",
            frameTiming.tokensPerFailedPathStats.mean,
            frameTiming.tokensPerFailedPathStats.ci95(),
            frameTiming.minTokensPerFailedPath,
            frameTiming.maxTokensPerFailedPath,
            frameTiming.tokensPerFailedPathStats.sampleCount);
    }
    
    // Path completion rates
    const double pathCompletionRate = frameTiming.totalPathsProcessed > 0 ?
        (100.0 * (frameTiming.totalPathsProcessed - frameTiming.totalPathsFailed) / frameTiming.totalPathsProcessed) : 0.0;
    logPerformance("[Performance] Path Completion: %.1f%% (%d completed, %d failed)",
        pathCompletionRate,
        frameTiming.totalPathsProcessed - frameTiming.totalPathsFailed,
        frameTiming.totalPathsFailed);
    
    // Token histogram
    logPerformance("[Performance] Token Histogram: <512:%zu 512-1k:%zu 1k-2k:%zu 2k-4k:%zu 4k-8k:%zu 8k-16k:%zu 16k+:%zu",
        frameTiming.pathTokenHistogram[0],
        frameTiming.pathTokenHistogram[1],
        frameTiming.pathTokenHistogram[2],
        frameTiming.pathTokenHistogram[3],
        frameTiming.pathTokenHistogram[4],
        frameTiming.pathTokenHistogram[5],
        frameTiming.pathTokenHistogram[6]);
    
    // Queue and budget stats
    logPerformance("[Performance] Queue: maxDepth=%d | BudgetStarvedFrames=%d",
        frameTiming.maxPathQueueLength,
        frameTiming.pathBudgetStarvedFrames);
    
    // Phase 2: Token budget statistics
    const double tokensUsedPerCycle = frameTiming.totalGameCycles > 0 ?
        static_cast<double>(frameTiming.totalPathTokens) / frameTiming.totalGameCycles : 0.0;
    const double tokenBudgetUtilization = tokensUsedPerCycle / negotiatedBudget * 100.0;
    logPerformance("[Performance] === TOKEN BUDGET (Phase 1 - Negotiated) ===");
    logPerformance("[Performance] Budget: %zu tokens/cycle | Avg Used: %.0f (%.1f%% utilization) | Carry-Over: %zu",
        negotiatedBudget, tokensUsedPerCycle, tokenBudgetUtilization, carryOverTokens);
    logPerformance("[Performance] Token Budget Exhausted: %d times | Time Budget Exceeded: %d times (safety valve)",
        frameTiming.tokenBudgetExhaustedCount,
        frameTiming.timeBudgetExceededCount);
    
    // Token-to-time correlation
    const double tokensPerMs = avgPathfindingPerCycle > 0.0 ? 
        tokensUsedPerCycle / avgPathfindingPerCycle : 0.0;
    logPerformance("[Performance] Tokens/Ms: %.0f (measured correlation)", tokensPerMs);
    
    logPerformance("[Performance] === PEAKS (worst case) ===");
    logPerformance("[Performance] FPS: %.1f | Frame: %.2fms | AI: %.2fms | Units: %.2fms | Structures: %.2fms | Pathfinding: %.2fms | NetworkWait: %.2fms | Rendering: %.2fms",
        maxFps, frameTiming.maxTotalMs,
        frameTiming.maxAiMs, frameTiming.maxUnitsMs, frameTiming.maxStructuresMs, 
        frameTiming.maxPathfindingMs, frameTiming.maxNetworkWaitMs, frameTiming.maxRenderingMs);
    logPerformance("[Performance] Pathfinding Peaks: %d paths/frame | %d paths/cycle | %.2fms/cycle",
        frameTiming.maxPathsPerFrame, frameTiming.maxPathsPerCycle, frameTiming.maxPathfindingMsPerCycle);

    // Reset counters
    frameTiming.aiMs = 0.0;
    frameTiming.unitsMs = 0.0;
    frameTiming.structuresMs = 0.0;
    frameTiming.pathfindingMs = 0.0;
    frameTiming.networkWaitMs = 0.0;
    frameTiming.renderingMs = 0.0;
    frameTiming.totalMs = 0.0;
    frameTiming.totalGameCycles = 0;
    frameTiming.totalPathsProcessed = 0;
    frameTiming.totalTurretScans = 0;
    frameTiming.turretScanMs = 0.0;
    frameTiming.frameCount = 0;
    frameTiming.maxAiMs = 0.0;
    frameTiming.maxUnitsMs = 0.0;
    frameTiming.maxStructuresMs = 0.0;
    frameTiming.maxPathfindingMs = 0.0;
    frameTiming.maxPathfindingMsPerCycle = 0.0;
    frameTiming.maxNetworkWaitMs = 0.0;
    frameTiming.maxRenderingMs = 0.0;
    frameTiming.maxTotalMs = 0.0;
    frameTiming.maxTurretScanMs = 0.0;
    frameTiming.maxTurretScansPerFrame = 0;
    frameTiming.minTurretScanMs = 999999.0;
    frameTiming.maxGameCyclesPerFrame = 0;
    frameTiming.maxPathsPerCycle = 0;
    frameTiming.maxPathsPerFrame = 0;
    frameTiming.minGameCyclesPerFrame = 999999;
    frameTiming.minAiMs = 999999.0;
    frameTiming.minUnitsMs = 999999.0;
    frameTiming.minStructuresMs = 999999.0;
    frameTiming.minPathfindingMs = 999999.0;
    frameTiming.minNetworkWaitMs = 999999.0;
    frameTiming.minRenderingMs = 999999.0;
    
    // Reset unit breakdown
    frameTiming.unitTargetingMs = 0.0;
    frameTiming.unitNavigateMs = 0.0;
    frameTiming.unitMoveMs = 0.0;
    frameTiming.unitTurnMs = 0.0;
    frameTiming.unitVisibilityMs = 0.0;
    
    // Reset Phase 1 token stats
    frameTiming.totalPathTokens = 0;
    frameTiming.maxPathTokensPerCycle = 0;
    frameTiming.maxPathTokensPerFrame = 0;
    frameTiming.pathsPerCycleStats.reset();
    frameTiming.pathTokensPerCycleStats.reset();
    frameTiming.tokensPerCompletedPathStats.reset();
    frameTiming.tokensPerFailedPathStats.reset();
    frameTiming.minTokensPerCompletedPath = SIZE_MAX;
    frameTiming.maxTokensPerCompletedPath = 0;
    frameTiming.minTokensPerFailedPath = SIZE_MAX;
    frameTiming.maxTokensPerFailedPath = 0;
    
    // Reset Phase 2 token budget stats
    frameTiming.tokenBudgetExhaustedCount = 0;
    frameTiming.timeBudgetExceededCount = 0;
    frameTiming.pathTokenHistogram = {};
    frameTiming.maxPathQueueLength = 0;
    frameTiming.pathBudgetStarvedFrames = 0;
    frameTiming.totalPathsFailed = 0;
}

void Game::onOptions()
{
    if(bReplay == true) {
        // don't show menu
        quitGame();
    } else {
        // The host stepping into the menu stops the match for everyone; every other
        // player and spectator keeps the match running while their menu is open.
        // Only ever a pause request: an explicit shared pause is never lifted here.
        if(pNetworkManager && pNetworkManager->isServer() && !isGamePaused()
           && !pauseRequestPending && canToggleMatchPause()) {
            menuPause = MenuPause{gameCycleCount};
            toggleMatchPause();
        }
        if(menuPause) menuPause->closed = false;
        Uint32 color = getHouseColorRGB(getHouseVisualHouse(getInterfaceHouseID()), 3);
        pInGameMenu = std::make_unique<InGameMenu>((isNetworkGameType(gameType)), color);
        bMenu = true;
        pauseGame("options");
    }
}

void Game::onJoinRequests() {
    if(!pNetworkManager || !pNetworkManager->getDirectTransport()
       || pNetworkManager->lateJoinPaused() || pInGameMenu || pInGameMentat) return;
    if(pNetworkManager->isServer()) {
        pInGameMenu = std::make_unique<JoinRequestsWindow>();
        bMenu = true; // Choosing a controller does not pause an online game.
    } else if(isSpectating()) {
        onOptions();
    }
}

void Game::cycleDune2RZoom() {
    if(!dune2RContentActive()) {
        return;
    }

    // Each press pulls back from Action (3x) through Tactical (2x) and Strategic (1x),
    // then returns to Action; from an in-between step it goes to the next view out.
    const int views[] = {ZoomSteps::stepForLevel(2), ZoomSteps::stepForLevel(1), ZoomSteps::stepForLevel(0)};
    int next = views[0];
    for(const int view : views) {
        if(view < zoomStep) {
            next = view;
            break;
        }
    }
    const SDL_Rect& area = screenborder->getScreenRect();
    setZoomStep(next, area.x + area.w / 2, area.y + area.h / 2, true);
}

void Game::zoomIn() {
    const SDL_Rect& area = screenborder->getScreenRect();
    setZoomStep(nextZoomStep(1), area.x + area.w / 2, area.y + area.h / 2, true);
}

void Game::zoomOut() {
    const SDL_Rect& area = screenborder->getScreenRect();
    setZoomStep(nextZoomStep(-1), area.x + area.w / 2, area.y + area.h / 2, true);
}

void Game::toggleDune2RVisuals() {
    cycleGraphicsStyle();
}

void Game::cycleGraphicsStyle() {
    const int currentStyle = (pGFXManager && pGFXManager->isDune2RGraphicsActive())
        ? GRAPHICS_STYLE_DUNE2R
        : validatedGraphicsStyle(settings.video.graphicsStyle, settings.video.dune2rBeta);
    applyGraphicsStyle(nextGraphicsStyle(currentStyle, settings.video.dune2rBeta), true);
}

void Game::applyGraphicsStyle(int style, bool announce) {
    const int nextStyle = validatedGraphicsStyle(style, settings.video.dune2rBeta);
    settings.video.graphicsStyle = nextStyle;

    if(pGFXManager) {
        if(nextStyle == GRAPHICS_STYLE_MEGADRIVE) {
            pGFXManager->ensureMegaDriveSpritesLoaded();
            pGFXManager->setDune2RVisualsEnabled(false, true);
        } else if(nextStyle == GRAPHICS_STYLE_HIGHRES) {
            pGFXManager->ensureHighResSpritesLoaded();
            pGFXManager->setDune2RVisualsEnabled(false, true);
        } else if(nextStyle == GRAPHICS_STYLE_SEGA_HIGHRES) {
            pGFXManager->ensureHighResSpritesLoaded();
            pGFXManager->ensureMegaDriveSpritesLoaded();
            pGFXManager->setDune2RVisualsEnabled(false, true);
        } else if(nextStyle == GRAPHICS_STYLE_DUNE2R) {
            pGFXManager->setDune2RVisualsEnabled(true, false);
            pGFXManager->prepareMissionGraphics();
        } else {
            pGFXManager->setDune2RVisualsEnabled(false, true);
        }
    }

    if(screenborder) {
        screenborder->setPresentationScale(1);
    }

    if(highResLighting) highResLighting->reset();
    if(highResEffects) highResEffects->reset();

    refreshLiveGraphics();

    // A Sega campaign has a style of its own while it runs (startSinglePlayerGame); its replay does not.
    if(bReplay || !gameInitSettings.isRazorMissionsCampaign()) {
        try {
            const std::string configPath = getConfigFilepath();
            INIFile myINIFile(configPath);
            myINIFile.setIntValue("Video", "Graphics Style", settings.video.graphicsStyle);
            myINIFile.saveChangesTo(configPath);
        } catch(const std::exception& e) {
            SDL_Log("Game::applyGraphicsStyle(): Could not save Graphics Style: %s", e.what());
        }
    }

    if(announce) {
        addToNewsTicker(std::string(_("Graphics: ")) + _(graphicsStyleName(nextStyle)));
    }
}

void Game::refreshLiveGraphics() {
    if(currentGameMap != nullptr) {
        for(int y = 0; y < currentGameMap->getSizeY(); ++y) {
            for(int x = 0; x < currentGameMap->getSizeX(); ++x) {
                if(Tile* tile = currentGameMap->getTile(x, y)) {
                    tile->refreshTerrainSprite();
                }
            }
        }
    }
    for(StructureBase* structure : structureList) {
        if(structure != nullptr) {
            structure->refreshGraphics();
        }
    }
    for(UnitBase* unit : unitList) {
        if(unit != nullptr) {
            unit->refreshGraphics();
        }
    }
}

void Game::handleMapGesture(const TouchInput::MapGesture& gesture) {
    switch(gesture.kind) {
        case TouchInput::MapGestureKind::Pan: {
            // The map point that was under the fingers stays under them.
            const Coord before(screenborder->screen2worldX(gesture.x - gesture.dx), screenborder->screen2worldY(gesture.y - gesture.dy));
            const Coord after(screenborder->screen2worldX(gesture.x), screenborder->screen2worldY(gesture.y));
            screenborder->setNewScreenCenter(screenborder->getCurrentCenter() + before - after);
        } break;

        case TouchInput::MapGestureKind::ZoomIn: {
            setZoomStep(nextZoomStep(1), gesture.x, gesture.y, false);
        } break;

        case TouchInput::MapGestureKind::ZoomOut: {
            setZoomStep(nextZoomStep(-1), gesture.x, gesture.y, false);
        } break;
    }
}

double Game::windowPixelScale() const {
    int width = 0, height = 0, interfaceWidth = 0, interfaceHeight = 0;
    SDL_RenderGetLogicalSize(renderer, &interfaceWidth, &interfaceHeight);
    if(SDL_GetRenderTarget(renderer) != nullptr) return zoomPixelScale;     // only the window itself tells
    if(interfaceWidth <= 0 || interfaceHeight <= 0 || SDL_GetRendererOutputSize(renderer, &width, &height) != 0
       || width <= 0 || height <= 0) return 1.0;
    return std::min(static_cast<double>(width) / interfaceWidth, static_cast<double>(height) / interfaceHeight);
}

void Game::refreshZoomBoard() {
    const int style = GFXManager::activeGraphicsStyle();
    const bool whole = (style == GRAPHICS_STYLE_MEGADRIVE);
    const double curScale = windowPixelScale();
    const bool highResRetina = isHighResGraphicsStyle(style) && (curScale > 1.01);
    if(currentGameMap == nullptr
       || (whole == zoomWholePixels && highResRetina == zoomHighResRetina
           && ((!whole && !highResRetina) || curScale == zoomPixelScale))) {
        return;
    }
    // Another graphics style, or a window of another size.
    const Coord center = screenborder->getCurrentCenter();
    applyZoomStepView(zoomStep);
    screenborder->adjustScreenBorderToMapsize(currentGameMap->getSizeX(), currentGameMap->getSizeY());
    screenborder->setNewScreenCenter(center);
}

int Game::nextZoomStep(int direction) const {
    return zoomWholePixels ? ZoomSteps::WholePixels::next(zoomStep, direction, zoomPixelScale) : zoomStep + direction;
}

bool Game::applyZoomStepView(int step) {
    const SDL_Rect& area = screenborder->getScreenRect();
    int maxTextureSize = 8192;
    SDL_RendererInfo info;
    if(SDL_GetRendererInfo(renderer, &info) == 0) {
        if(info.max_texture_width > 0) maxTextureSize = std::min(maxTextureSize, info.max_texture_width);
        if(info.max_texture_height > 0) maxTextureSize = std::min(maxTextureSize, info.max_texture_height);
    }
    const int style = GFXManager::activeGraphicsStyle();
    zoomWholePixels = (style == GRAPHICS_STYLE_MEGADRIVE);
    zoomPixelScale = windowPixelScale();
    zoomHighResRetina = isHighResGraphicsStyle(style) && (zoomPixelScale > 1.01);
    std::optional<ZoomSteps::Render> render = ZoomSteps::renderFor(step, area.w, area.h, maxTextureSize);
    if(zoomWholePixels) {
        render = ZoomSteps::WholePixels::renderFor(step, area.w, area.h, zoomPixelScale);
        if(render->boardWidth > maxTextureSize || render->boardHeight > maxTextureSize) render.reset();
    }
    if(!render) {
        return false;
    }

    const bool offscreen = zoomHighResRetina || render->boardWidth != area.w || render->boardHeight != area.h;
    zoomBoardScaleX = 1.0f;
    zoomBoardScaleY = 1.0f;
    if(offscreen) {
        int texW = render->boardWidth;
        int texH = render->boardHeight;
        if(zoomHighResRetina) {
            // Allocate zoomBoardTexture at full native Retina resolution (capped to GPU limit)
            // so 144 px/tile sprites & terrain render directly at physical display pixels instead
            // of being bottlenecked by the logical UI screenTexture resolution.
            const double targetScale = std::min({
                zoomPixelScale,
                static_cast<double>(maxTextureSize) / std::max(1, render->boardWidth),
                static_cast<double>(maxTextureSize) / std::max(1, render->boardHeight)
            });
            texW = std::max(render->boardWidth, static_cast<int>(std::lround(render->boardWidth * targetScale)));
            texH = std::max(render->boardHeight, static_cast<int>(std::lround(render->boardHeight * targetScale)));
            zoomBoardScaleX = static_cast<float>(texW) / static_cast<float>(std::max(1, render->boardWidth));
            zoomBoardScaleY = static_cast<float>(texH) / static_cast<float>(std::max(1, render->boardHeight));
        }
        int width = 0;
        int height = 0;
        if(zoomBoardTexture) SDL_QueryTexture(zoomBoardTexture.get(), nullptr, nullptr, &width, &height);
        if(width != texW || height != texH) {
            sdl2::texture_ptr texture{SDL_CreateTexture(renderer, SCREEN_FORMAT, SDL_TEXTUREACCESS_TARGET,
                                                        texW, texH)};
            if(!texture) {
                SDL_Log("Game: zoom %d%% unavailable: %s", ZoomSteps::percent(step), SDL_GetError());
                return false;
            }
            SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_NONE);
            zoomBoardTexture = std::move(texture);
        }
        const bool whole = zoomWholePixels && ZoomSteps::WholePixels::ratio(step, zoomPixelScale) >= 1;
        SDL_SetTextureScaleMode(zoomBoardTexture.get(), whole ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    } else {
        zoomBoardTexture.reset();
    }

    zoomStep = step;
    currentZoomlevel = render->spriteLevel;
    screenborder->setDrawingBoardSize(render->boardWidth, render->boardHeight, zoomHighResRetina);
    return true;
}

bool Game::setZoomStep(int step, int screenX, int screenY, bool announce) {
    if(step < 0 || step >= ZoomSteps::kCount || step == zoomStep || currentGameMap == nullptr) {
        return false;
    }

    if(!screenborder->isScreenCoordInsideMap(screenX, screenY)) {
        const SDL_Rect& area = screenborder->getScreenRect();
        screenX = area.x + area.w / 2;
        screenY = area.y + area.h / 2;
    }
    const Coord anchor(screenborder->screen2worldX(screenX), screenborder->screen2worldY(screenY));
    const Coord oldCenterCoord = screenborder->getCurrentCenter();
    if(!applyZoomStepView(step)) {
        return false;
    }
    screenborder->adjustScreenBorderToMapsize(currentGameMap->getSizeX(), currentGameMap->getSizeY());
    screenborder->setNewScreenCenter(oldCenterCoord);
    const Coord moved(screenborder->screen2worldX(screenX), screenborder->screen2worldY(screenY));
    screenborder->setNewScreenCenter(screenborder->getCurrentCenter() + anchor - moved);

    if(announce) {
        addToNewsTicker(fmt::sprintf(_("Zoom %d%%"), zoomWholePixels
            ? ZoomSteps::WholePixels::percent(zoomStep, zoomPixelScale) : ZoomSteps::percent(zoomStep)));
    }
    return true;
}


void Game::onMentat()
{
    pInGameMentat = std::make_unique<MentatHelp>(getInterfaceHouseID(), techLevel, gameInitSettings.getMission());
    bMenu = true;
    pauseGame("mentat");
}

bool Game::canSkipMission() const {
    return !isObserving() && !bReplay && !finished && !bQuitGame && pLocalPlayer && pLocalHouse
        && CampaignControls::maySkip(gameInitSettings.getGameType(), gameInitSettings.getHouseID(),
                                     pLocalHouse->getHouseID(), true);
}

void Game::onSkipMission() {
    if(!canSkipMission())return;
    class Confirmation : public Window {
    public:
        Confirmation() : Window(0, 0, getRendererWidth(), getRendererHeight()) {
            setTransparentBackground(true);
            openWindow(QstBox::create(_("Skip this level and continue to the next one?\n(Skipped levels do not count as a victory.)"),
                                     _("Skip level"), _("Cancel"), QSTBOX_BUTTON2));
        }
        void onChildWindowClose(Window* child) override {
            const auto* question = dynamic_cast<QstBox*>(child);
            if(question && question->getPressedButtonID() == QSTBOX_BUTTON1)
                currentGame->confirmSkipMission();
            currentGame->resumeGame();
        }
        void handleInput(SDL_Event& event) override {
            if(event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE) {
                currentGame->resumeGame();
                return;
            }
            Window::handleInput(event);
        }
    };
    pInGameMenu=std::make_unique<Confirmation>(); bMenu=true; pauseGame("skip_mission");
}

void Game::confirmSkipMission() {
    if(canSkipMission()) cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_CAMPAIGN_SKIP));
}

void Game::onFeedback() {
    pInGameMenu = std::make_unique<FeedbackWindow>();
    bMenu = true;
    pauseGame("feedback");
}

void Game::onCityBudget()
{
    // The budget window writes tax and police funding through CMD_CITY_SET_TAX_RATE /
    // CMD_CITY_SET_BUDGET, and those city commands carry no acting object - so they are not
    // covered by an owner check. An observer therefore gets the window with every
    // adjustment and the Apply button withheld, and CityBudgetWindow::onConfirm()
    // refuses to generate a command even if the callback is invoked directly.
    if (!citySimulation_ || !citySimulation_->isInitialized()) {
        return;
    }
    pInterface->openWindow(CityBudgetWindow::create());
}

void Game::onHouseStats()
{
    // Read-only: no command path, no city-mode requirement, available to an
    // observer and to an ordinary player alike.
    if (pInterface == nullptr) {
        return;
    }
    pInterface->openWindow(HouseStatsWindow::create());
}


GameInitSettings Game::getNextGameInitSettings()
{
    if(nextGameInitSettings.getGameType() != GameType::Invalid) {
        // return the prepared game init settings (load game or restart mission)
        return nextGameInitSettings;
    }

    switch(gameInitSettings.getGameType()) {
        case GameType::CampaignCoop:
        case GameType::Campaign: {
            int currentMission = gameInitSettings.getMission();
            const bool advanceMission = won || missionSkipped;
            if(!advanceMission) {
                currentMission -= (currentMission >= 22) ? 1 : 3;
            }
            int nextMission = gameInitSettings.getMission();
            Uint32 alreadyPlayedRegions = gameInitSettings.getAlreadyPlayedRegions();
            if(const auto* campaign = gameInitSettings.cityCampaign()) {
                // A fixed mission list: the next one after a win or skip, the same one again after a loss.
                if(advanceMission) nextMission = std::min(nextMission + 1, campaign->count);
            } else if(gameInitSettings.isRazorMissionsCampaign()) {
                if(advanceMission) nextMission = std::min(nextMission + 1, RazorMissionsCampaign::kMissionCount);
            } else if(currentMission >= -1) {
                // do map choice
                SDL_Log("Map Choice...");
                MapChoice mapChoice(gameInitSettings.getHouseID(), currentMission, alreadyPlayedRegions);
                mapChoice.showMenu();
                nextMission = mapChoice.getSelectedMission();
                alreadyPlayedRegions = mapChoice.getAlreadyPlayedRegions();
            }

            Uint32 alreadyShownTutorialHints = advanceMission ? pLocalPlayer->getAlreadyShownTutorialHints() : gameInitSettings.getAlreadyShownTutorialHints();
            GameInitSettings next(gameInitSettings, nextMission, alreadyPlayedRegions, alreadyShownTutorialHints);
            if(next.getGameType() == GameType::CampaignCoop) {
                auto file = pFileManager->openCampaignFile(next.getFilename());
                const auto size = SDL_RWsize(file.get());
                if(size <= 0) THROW(std::runtime_error, "Cannot read next co-op mission.");
                std::string data(static_cast<size_t>(size), '\0');
                if(SDL_RWread(file.get(), data.data(), 1, data.size()) != data.size())
                    THROW(std::runtime_error, "Incomplete next co-op mission.");
                next.setScenarioData(data);
            }
            return next;
        } break;

        default: {
            SDL_Log("Game::getNextGameInitClass(): Wrong gameType for next Game.");
            return GameInitSettings();
        } break;
    }
}


int Game::whatNext()
{
    if(whatNextParam != GAME_NOTHING) {
        int tmp = whatNextParam;
        whatNextParam = GAME_NOTHING;
        return tmp;
    }

    if(nextGameInitSettings.getGameType() != GameType::Invalid) {
        return GAME_LOAD;
    }

    switch(gameType) {
        case GameType::CampaignCoop:
        case GameType::Campaign: {
            const auto* campaign = gameInitSettings.cityCampaign();
            const int totalMissions = campaign ? campaign->count
                : gameInitSettings.isRazorMissionsCampaign() ? RazorMissionsCampaign::kMissionCount
                : gameInitSettings.isLegacyRazorCampaign() ? 0 : 22;
            const bool last = gameInitSettings.getMission() >= totalMissions;
            if(bQuitGame == true) {
                return GAME_RETURN_TO_MENU;
            } else if(missionSkipped == true) {
                // Skipped missions advance to the next mission without victory debriefing or stats.
                if(last) {
                    return GAME_RETURN_TO_MENU;
                }
                return GAME_NEXTMISSION;
            } else if(won == true) {
                if(last) {
                    // there is no mission after this mission
                    whatNextParam = GAME_RETURN_TO_MENU;
                } else {
                    // there is a mission after this mission
                    whatNextParam = GAME_NEXTMISSION;
                }
                return GAME_DEBRIEFING_WIN;
            } else {
                // we need to play this mission again (an old Razor map no longer exists)
                whatNextParam = gameInitSettings.isLegacyRazorCampaign() ? GAME_RETURN_TO_MENU : GAME_NEXTMISSION;

                return GAME_DEBRIEFING_LOST;
            }
        } break;

        case GameType::SkirmishCoop:
        case GameType::Skirmish: {
            if(bQuitGame == true) {
                return GAME_RETURN_TO_MENU;
            } else if(missionSkipped == true) {
                return GAME_RETURN_TO_MENU;
            } else if(watchedWinnerTeam >= 0) {
                // Watched to the end: the winner's statistics, not this side's debriefing.
                whatNextParam = GAME_RETURN_TO_MENU;
                return GAME_CUSTOM_GAME_STATS;
            } else if(won == true) {
                whatNextParam = GAME_RETURN_TO_MENU;
                return GAME_DEBRIEFING_WIN;
            } else {
                whatNextParam = GAME_RETURN_TO_MENU;
                return GAME_DEBRIEFING_LOST;
            }
        } break;

        case GameType::CustomGame:
        case GameType::CustomMultiplayer: {
            if(bQuitGame == true) {
                return GAME_RETURN_TO_MENU;
            } else {
                whatNextParam = GAME_RETURN_TO_MENU;
                return GAME_CUSTOM_GAME_STATS;
            }
        } break;

        default: {
            return GAME_RETURN_TO_MENU;
        } break;
    }
}


namespace {

void saveStructureAnimations(OutputStream& stream) {
    stream.writeUint32(structureList.size());
    for(const auto* structure : structureList) {
        stream.writeUint32(structure->getObjectID());
        structure->saveAnimationRuntime(stream);
    }
}

void loadStructureAnimations(InputStream& stream, ObjectManager& objects) {
    const auto count=stream.readUint32();
    if(count!=structureList.size()) throw std::runtime_error("Invalid structure animation count");
    std::set<Uint32> seen;
    for(Uint32 i=0;i<count;++i) {
        const auto id=stream.readUint32();
        auto* structure=dynamic_cast<StructureBase*>(objects.getObject(id));
        if(!structure || !seen.insert(id).second) throw std::runtime_error("Invalid structure animation object");
        structure->loadAnimationRuntime(stream);
    }
}

} // namespace

bool Game::loadSaveGame(const std::string& filename) {
    IFileStream fs;

    if(fs.open(filename) == false) {
        return false;
    }

    bool ret = loadSaveGame(fs);

    fs.close();

    return ret;
}

bool Game::loadSaveGame(InputStream& stream) {
    gameState = GameState::Loading;

    targetRequestQueue.clear();
    pendingTargetRequestIds.clear();
    pathRequestQueue.clear();
    pendingPathRequestIds.clear();
    // Suspended searches hold scratch buffers and a unit id; neither may outlive
    // the match they belong to. Dropping them is a cancellation, and counting it
    // keeps the request-lifecycle conservation check honest across a load.
    pathRequestsCancelled += activePathJobs.size();
    activePathJobs.clear();
    invalidateCarryallCandidateIds();

    const char* loadStage = "header";
    auto logLoadStage = [&stream, &loadStage](const char* stage) {
        loadStage = stage;
        if(const auto* fileStream = dynamic_cast<const IFileStream*>(&stream)) {
            SDL_Log("[SaveLoad] stage=%s offset=%ld/%ld",
                    loadStage, fileStream->getPosition(), fileStream->getLength());
        } else {
            SDL_Log("[SaveLoad] stage=%s offset=unavailable", loadStage);
        }
    };

    try {
    logLoadStage("header");

    Uint32 magicNum = stream.readUint32();
    if (magicNum != SAVEMAGIC) {
        SDL_Log("Game::loadSaveGame(): No valid savegame! Expected magic number %.8X, but got %.8X!", SAVEMAGIC, magicNum);
        return false;
    }

    Uint32 savegameVersion = stream.readUint32();
    
    // Support backward compatibility with version 9705 (pre-Original AI)
    constexpr Uint32 MINIMUM_SUPPORTED_VERSION = 9705;
    if (savegameVersion < MINIMUM_SUPPORTED_VERSION || savegameVersion > SAVEGAMEVERSION) {
        SDL_Log("Game::loadSaveGame(): No valid savegame! Expected savegame version %d-%d, but got %d!", 
                MINIMUM_SUPPORTED_VERSION, SAVEGAMEVERSION, savegameVersion);
        return false;
    }
    
    // Store version for backward-compatible loading
    this->loadedSavegameVersion = savegameVersion;
    quantBotKnowledge.clear();

    std::string duneVersion = stream.readString();

    // Read mod info (version 9806+)
    logLoadStage("mod metadata");
    std::string savedModName = "vanilla";
    std::string savedModChecksum = "";
    if (savegameVersion >= 9806) {
        savedModName = stream.readString();
        savedModChecksum = stream.readString();

    }

    // if this is a multiplayer load we need to save some information before we overwrite gameInitSettings with the settings saved in the savegame
    const bool lateJoinLoad=pNetworkManager && pNetworkManager->lateJoinLoading();
    const std::string expectedModRevision = gameInitSettings.getModRevisionHash();
    const bool bCoopLoad = gameInitSettings.getGameType() == GameType::LoadCoop;
    const std::string coopServer = gameInitSettings.getServername();
    bool bMultiplayerLoad = (gameInitSettings.getGameType() == GameType::LoadMultiplayer || bCoopLoad);
    GameInitSettings::HouseInfoList oldHouseInfoList = gameInitSettings.getHouseInfoList();

    // read gameInitSettings
    logLoadStage("game settings");
    gameInitSettings = GameInitSettings(stream);
    gameInitSettings.setSavedGameVersion(savedGameVersionOf(duneVersion));
    if(lateJoinLoad && !expectedModRevision.empty() && gameInitSettings.getModRevisionHash() != expectedModRevision)
        THROW(std::runtime_error, "The checkpoint requires a different mod revision from the advertised game.");
    // MOD4 identifies the complete immutable package. Older saves retain their legacy
    // checksum contract, but a mismatch must never silently load different rules.
    if(gameInitSettings.getModRevisionHash().empty() && savegameVersion >= 9806)
        gameInitSettings.setModIdentity(savedModName, savedModChecksum);
    WorkshopGameContent::resolveMod(gameInitSettings, !lateJoinLoad);
    refreshQuantBotConfig(gameInitSettings.getModRevisionHash());
    citySimEnabled_ = ModManager::instance().isCityModeActive();
    if(savegameVersion <= 9820) {
        gameInitSettings.migrateLegacyHouseColorSlots();
    }

    const bool savedNetworkLayout = isNetworkGameType(gameInitSettings.getGameType());

    // read the actual house setup choosen at the beginning of the game
    logLoadStage("house setup");
    Uint32 numHouseInfo = stream.readUint32();
    for(Uint32 i=0;i<numHouseInfo;i++) {
        houseInfoListSetup.push_back(GameInitSettings::HouseInfo(stream));
    }

    if(savegameVersion >= 9814) {
        const Uint32 setupColorMarker = stream.readUint32();
        if(setupColorMarker != SAVE_SETUP_COLOR_MARKER) {
            SDL_Log("Game::loadSaveGame(): custom color marker missing");
            return false;
        }

        const Uint32 numHouseColors = stream.readUint32();
        for(Uint32 i=0; i<numHouseColors; i++) {
            int colorOfHouse = stream.readSint32();
            if(savegameVersion <= 9820) {
                colorOfHouse = migrateLegacyHouseColorSlot(colorOfHouse);
            }
            if(i < houseInfoListSetup.size()) {
                houseInfoListSetup[i].colorOfHouse = colorOfHouse;
            }
        }
    }

    // HouseInfo's legacy standalone save block intentionally keeps its old
    // byte layout. MOD3 stores skins in GameInitSettings, so restore them by
    // house identity into the setup copy used by load-game lobbies.
    for(GameInitSettings::HouseInfo& setupHouseInfo : houseInfoListSetup) {
        for(const GameInitSettings::HouseInfo& initHouseInfo : gameInitSettings.getHouseInfoList()) {
            if(initHouseInfo.houseID == setupHouseInfo.houseID) {
                setupHouseInfo.graphicsSkin = initHouseInfo.graphicsSkin;
                break;
            }
        }
    }

    // The resolved delivery income factors. Read positionally from SMUL and never from the
    // identity match above, which cannot speak for a row that was played as Random. The House
    // objects get their own copy from their own save block; this is the setup metadata the
    // load-game lobby displays.
    if(savegameVersion >= SpiceIncome::kFirstSavegameVersion) {
        if(stream.readUint32() != SpiceIncome::kSetupMarker) {
            SDL_Log("Game::loadSaveGame(): spice income marker missing");
            return false;
        }
        const Uint32 numSpiceFactors = stream.readUint32();
        if(numSpiceFactors != houseInfoListSetup.size()) {
            SDL_Log("Game::loadSaveGame(): spice income count disagrees with the setup rows");
            return false;
        }
        for(GameInitSettings::HouseInfo& setupHouseInfo : houseInfoListSetup) {
            const Uint32 factor = stream.readUint32();
            if(!SpiceIncome::isValid(factor)) {
                SDL_Log("Game::loadSaveGame(): invalid saved spice income factor %u", factor);
                return false;
            }
            setupHouseInfo.spiceIncomeMultiplier = factor;
        }
    }

    resetHouseVisualHouseMapping();
    for(const GameInitSettings::HouseInfo& setupHouseInfo : houseInfoListSetup) {
        int colorOfHouse = setupHouseInfo.colorOfHouse;
        if(!isValidHouseColorSlot(colorOfHouse)) {
            for(const GameInitSettings::HouseInfo& initHouseInfo : gameInitSettings.getHouseInfoList()) {
                if(initHouseInfo.houseID == setupHouseInfo.houseID
                   && isValidHouseColorSlot(initHouseInfo.colorOfHouse)) {
                    colorOfHouse = initHouseInfo.colorOfHouse;
                    break;
                }
            }
        }
        if(!isValidHouseColorSlot(colorOfHouse)) {
            colorOfHouse = getDefaultHouseColorSlot(setupHouseInfo.houseID);
        }
        setHouseVisualHouse(setupHouseInfo.houseID, colorOfHouse);
    }

    //read map size
    logLoadStage("map dimensions and game state");
    short mapSizeX = stream.readUint32();
    short mapSizeY = stream.readUint32();

    //create the new map
    currentGameMap = new Map(mapSizeX, mapSizeY);
    initializeSpatialGrid(mapSizeX, mapSizeY);

    //read GameCycleCount
    gameCycleCount = stream.readUint32();

    // read some settings
    gameType = static_cast<GameType>(stream.readSint8());
    techLevel = stream.readUint8();
    randomGen.setSeed(stream.readUint32());
    // Deviation control-interval numbering. Older saves restart at 1; their units carry no
    // episode, so no id can collide with one already in use.
    nextDeviationEpisodeID = savegameVersion >= 9849 ? stream.readUint32() : 1;

    // read in the unit/structure data
    logLoadStage("object data");
    // SAVEGAMEVERSION 9811+ stores an item count in the stream (pass 0 to auto-read).
    // Pre-9811 saves lack the count field; we infer it from duneVersion:
    //   "dunelegacy*"               → 41 items (original Dune Legacy 0.99.x)
    //   "dunecity1.0.0"–"1.0.7"    → 48 items
    //   "dunecity1.0.8"–"1.0.10"   → 52 items
    const int savedHouseCount = savegameVersion >= SAVEGAMEVERSION_NATIVES ? NUM_HOUSES
        : savegameVersion >= 9823 ? NUM_PLAYER_HOUSES
        : (savegameVersion >= 9821 ? NUM_CAMPAIGN_HOUSES : NUM_LEGACY_HOUSES);
    int savedItemCount = determineLegacySavedItemCount(savegameVersion, duneVersion);
    if(savedItemCount != 0) {
        SDL_Log("Game::loadSaveGame(): legacy save v%d (%s) — loading %d items (current: %d)",
                savegameVersion, duneVersion.c_str(), savedItemCount, Num_ItemID);
    }
    objectData.load(stream, savedItemCount, savedHouseCount);
    if(savedHouseCount <= HOUSE_NATIVES) {
        // A save from before the Natives house has no stats for it. Natives takes the plain
        // (unsuffixed) values of the active ObjectData.ini, exactly as a new game would; every
        // peer of a loaded multiplayer game runs the same mod, so they all read the same file.
        try {
            auto fresh = std::make_unique<ObjectData>();
            fresh->loadFromINIFile(ModManager::instance().getActiveObjectDataPath(), false);
            for(int item = 0; item < Num_ItemID; ++item) objectData.data[item][HOUSE_NATIVES] = fresh->data[item][HOUSE_NATIVES];
        } catch(const std::exception& e) {
            SDL_Log("Game::loadSaveGame(): no ObjectData.ini for the Natives house (%s); using Harkonnen's saved stats", e.what());
            for(int item = 0; item < Num_ItemID; ++item) objectData.data[item][HOUSE_NATIVES] = objectData.data[item][HOUSE_HARKONNEN];
        }
    }
    if(objectData.getLoadedItemCount() <= Structure_Park) {
        // A save from before the Park (9888) has no row for it. The Park takes the plain values of
        // the active ObjectData.ini, as a new game would; every peer of a loaded multiplayer game
        // runs the same mod, so they all read the same file. Without one it stays disabled. Older
        // missing rows keep their established behaviour (disabled).
        try {
            auto fresh = std::make_unique<ObjectData>();
            fresh->loadFromINIFile(ModManager::instance().getActiveObjectDataPath(), false);
            for(int item = std::max<int>(objectData.getLoadedItemCount(), Structure_Park); item < Num_ItemID; ++item)
                for(int house = 0; house < NUM_HOUSES; ++house) objectData.data[item][house] = fresh->data[item][house];
        } catch(const std::exception& e) {
            SDL_Log("Game::loadSaveGame(): no ObjectData.ini for items added after this save (%s); they stay disabled", e.what());
        }
    }
    if(savegameVersion < SAVEGAMEVERSION_RAZOR_MOVEMENT && ModManager::instance().isMegaDriveContentActive()) {
        // MaxSpeed stands for the hack's own movement since 9928 (units/RazorMovement.h). An older save brings the
        // mod's older numbers with it, and so does the mod revision it was made with.
        for(const auto& unit : RazorMovementRomData::kUnits) {
            for(int house = 0; house < NUM_HOUSES; ++house) {
                objectData.data[unit.item][house].maxspeed = RazorMovement::speed(RazorMovement::referenceFrames(unit.item));
            }
        }
    }
    if(savegameVersion >= SAVEGAMEVERSION_TORNIE546) {
        chaosMode.load(stream);
        if(chaosMode.isEnabled() != gameInitSettings.isChaosModeEnabled())
            throw std::runtime_error("Chaos Mode settings do not match the saved technology table");
    } else {
        chaosMode.reset();
    }

    //load the house(s) info
    logLoadStage("houses and players");
    for(int i=0; i<savedHouseCount; i++) {
        if (stream.readBool() == true) {
            //house in game
            house[i] = std::make_unique<House>(stream);
        }
    }

    // we have to set the local player
    logLoadStage("local player and flags");
    // Single-player saves contain a local-player byte even when hosted online.
    Uint8 savedLocalPlayerID = 0;
    if(!savedNetworkLayout) savedLocalPlayerID = stream.readUint8();
    // Passive observers retain the saved controllers exactly. Reconfiguring an
    // unchanged mixed human/AI house can alter its AI flag and unit rally logic.
    if(lateJoinLoad && !isSpectating()) {
        for(const auto& info : oldHouseInfoList) {
            auto* target=getHouse(info.houseID);
            if(!target) THROW(std::runtime_error,"The requested house no longer exists.");
            std::vector<std::pair<std::string,std::string>> desired;
            for(const auto& p : info.playerInfoList) desired.emplace_back(p.playerName,p.playerClass);
            target->configureNetworkPlayers(desired);
        }
    } else if(bMultiplayerLoad && isCoopCampaign() && !isSpectating()) {
        const auto& context = getCoopCampaignContext();
        // Names can swap houses on resume. Remove every old allied registration before
        // installing any new one so the name map cannot retain a previous controller.
        for(const int index : context->alliedSlots()) {
            const auto& slot = context->slots[index];
            if(!slot.active()) continue;
            auto* target = getHouse(slot.house);
            if(!target) THROW(std::runtime_error, "The saved allied house no longer exists.");
            for(const auto& player : target->getPlayerList()) unregisterPlayer(player.get());
        }
        for(const int index : context->alliedSlots()) {
            const auto& slot = context->slots[index];
            if(!slot.active()) continue;
            const auto requested = std::find_if(oldHouseInfoList.begin(), oldHouseInfoList.end(),
                [&](const GameInitSettings::HouseInfo& info) { return info.houseID == slot.house; });
            if(requested == oldHouseInfoList.end())
                THROW(std::runtime_error, "A saved allied house is missing its controller roster.");
            std::vector<std::pair<std::string, std::string>> desired;
            desired.reserve(requested->playerInfoList.size());
            for(const auto& player : requested->playerInfoList)
                desired.emplace_back(player.playerName, player.playerClass);
            getHouse(slot.house)->configureCampaignCoopPlayers(desired);
        }
    } else if(bCoopLoad) {
        for(const auto& info : oldHouseInfoList) {
            if(info.houseID != gameInitSettings.getHouseID()) continue;
            House* shared = getHouse(info.houseID);
            if(!shared) THROW(std::runtime_error, "The saved player house no longer exists.");
            std::vector<std::pair<std::string, std::string>> desired;
            for(const auto& player : info.playerInfoList) desired.emplace_back(player.playerName, player.playerClass);
            shared->configureCoopPlayers(desired);
        }
    }
    if(bMultiplayerLoad) {
        // get it from the gameInitSettings that started the game (not the one saved in the savegame)
        for(const GameInitSettings::HouseInfo& houseInfo : oldHouseInfoList) {

            // find the right house
            for(int i=0;i<NUM_HOUSES;i++) {
                if((house[i] != nullptr) && (house[i]->getHouseID() == houseInfo.houseID)) {
                    // iterate over all players
                    auto& players = house[i]->getPlayerList();
                    auto playerIter = players.cbegin();
                    for(const auto& playerInfo : houseInfo.playerInfoList) {
                        if(playerInfo.playerClass == HUMANPLAYERCLASS) {
                            while(playerIter != players.cend()) {

                                const auto pHumanPlayer = dynamic_cast<HumanPlayer*>(playerIter->get());
                                if(pHumanPlayer) {
                                    // we have actually found a human player and now assign the first unused name to it
                                    unregisterPlayer(pHumanPlayer);
                                    pHumanPlayer->setPlayername(playerInfo.playerName);
                                    registerPlayer(pHumanPlayer);

                                    if(playerInfo.playerName == getLocalPlayerName()) {
                                        pLocalHouse = house[i].get();
                                        pLocalPlayer = pHumanPlayer;
                                    }

                                    ++playerIter;
                                    break;
                                } else {
                                    ++playerIter;
                                }
                            }
                        }
                    }
                }
            }
        }
    } else if(savedNetworkLayout) {
        // Network saves have no local-player byte. When opened locally, restore the
        // named human controller, or the first human if this profile did not take part.
        pLocalPlayer = dynamic_cast<HumanPlayer*>(getPlayerByName(getLocalPlayerName()));
        if(!pLocalPlayer) {
            for(const auto& savedHouse : house) {
                if(!savedHouse) continue;
                for(const auto& player : savedHouse->getPlayerList()) {
                    pLocalPlayer = dynamic_cast<HumanPlayer*>(player.get());
                    if(pLocalPlayer) break;
                }
                if(pLocalPlayer) break;
            }
        }
        if(!pLocalPlayer || !pLocalPlayer->getHouse())
            THROW(std::runtime_error, "This multiplayer save has no human player to restore locally.");
        pLocalHouse = getHouse(pLocalPlayer->getHouse()->getHouseID());
    } else if(savedLocalPlayerID == Player::OBSERVER_PLAYER_ID) {
        // An offline observer's save carries the reserved controller id rather than a seat.
        // Recognise it before looking for a controller: there is no real local controller to
        // resolve, and setupSpectatorView() below rebuilds the detached view identity.
        localObserver = true;
        // Restart Game copies these local settings into a fresh Game. Reconstruct
        // the runtime-only choice too, without adding it to the serialized format.
        gameInitSettings.setLocalSpectator(true);
    } else {
        pLocalPlayer = dynamic_cast<HumanPlayer*>(getPlayerByID(savedLocalPlayerID));
        if(!pLocalPlayer || !pLocalPlayer->getHouse())
            THROW(std::runtime_error, "This savegame names local player %u, which is not a human player in it.",
                  static_cast<unsigned>(savedLocalPlayerID));
        pLocalHouse = getHouse(pLocalPlayer->getHouse()->getHouseID());
    }

    if(isObserving()) setupSpectatorView();
    else if(spectatorViewPlayer) {
        // A network observer that has been promoted to a real controller reloads into this same
        // Game. The seat search above has already attached the real human, so drop the detached
        // UI identity rather than leaving a second HumanPlayer after promotion.
        spectatorViewPlayer.reset();
    }
    if(!pLocalPlayer || (!isObserving() && !pLocalHouse)) THROW(std::runtime_error, "Cannot assign the local co-op player.");

    debug = stream.readBool();
    bCheatsEnabled = stream.readBool();

    winFlags = stream.readUint32();
    loseFlags = stream.readUint32();
    missionObjectives = MissionObjectives{};
    if(savegameVersion >= SAVEGAMEVERSION_MISSION_OBJECTIVES) missionObjectives.load(stream);

    logLoadStage("map tiles");
    currentGameMap->load(stream);
    // The raw Mega Drive terrain art is not in the save; the mission's map file has it. Presentation
    // only: without the file the game draws the normal Mega Drive terrain.
    if(ModManager::instance().isMegaDriveContentActive()) {
        try {
            const std::string& mapData = gameInitSettings.getFiledata();
            sdl2::RWops_ptr source;
            if(!mapData.empty()) source.reset(SDL_RWFromConstMem(mapData.data(), static_cast<int>(mapData.size())));
            else if(isScenarioGameType(gameType)) source = pFileManager->openCampaignFile(gameInitSettings.getFilename());
            if(source) currentGameMap->loadMegaDriveMetatiles(INIFile(source.get()));
        } catch(const std::exception& e) {
            SDL_Log("Game::loadSaveGame(): no Mega Drive terrain art for this save (%s)", e.what());
        }
    }

    //load the structures and units
    logLoadStage("objects");
    objectManager.load(stream);
    // Sandworms of a save from before the Natives house still belong to the houses its map
    // named; they become Natives' now. (Newer saves already store them as Natives'.)
    if(savegameVersion < SAVEGAMEVERSION_NATIVES) retagSandwormsToNatives();
    // City Plane Build Time is retired (protocol 202): a 9899-9912 save played under it may hold
    // planes paid for and still being built. They take off now, as a purchase does today.
    if(savegameVersion >= SAVEGAMEVERSION_CITY_PLANE_BUILD_TIME && savegameVersion < SAVEGAMEVERSION_CITY_PLANE_NO_BUILD_TIME
       && gameInitSettings.legacyCityPlaneBuildTime()) {
        std::vector<Airport*> airports;
        for(StructureBase* structure : structureList)
            if(structure->getItemID() == Structure_Airport) airports.push_back(static_cast<Airport*>(structure));
        for(Airport* airport : airports) airport->launchLegacyBuild();
    }

    // Reconstruct saved generation totals (including older constant-output windtraps)
    // from the loaded generators using current rules, without changing demand.
    std::array<int, NUM_HOUSES> loadedGeneration{};
    for (const auto* structure : structureList) {
        int output = 0;
        if (const auto* plant = dynamic_cast<const WindTrap*>(structure)) output = plant->getProducedPower();
        else if (const auto* plant = dynamic_cast<const AdvancedWindTrap*>(structure)) output = plant->getProducedPower();
        else if (const auto* plant = dynamic_cast<const NuclearPlant*>(structure)) output = plant->getProducedPower();
        else if (const auto* plant = dynamic_cast<const Scoutpost*>(structure)) output = plant->getProducedPower();
        loadedGeneration[structure->getOwner()->getHouseID()] += output;
    }
    for (int house = 0; house < NUM_HOUSES; ++house)
        if (getHouse(house)) getHouse(house)->setProducedPower(loadedGeneration[house]);


    // Zones from older saves can come back without owning their tiles, which
    // lets new lots be placed right on top of them. Re-attach every zone to
    // its footprint and report anything that was off.
    {
        int detachedTiles = 0;
        int overlappingTiles = 0;
        for(StructureBase* pStructure : structureList) {
            if(!isZoneStructure(pStructure->getItemID())) {
                continue;
            }
            for(int dy = 0; dy < pStructure->getStructureSizeY(); dy++) {
                for(int dx = 0; dx < pStructure->getStructureSizeX(); dx++) {
                    Tile* pTile = currentGameMap->getTile(pStructure->getX() + dx, pStructure->getY() + dy);
                    if(pTile == nullptr) {
                        continue;
                    }
                    const ObjectBase* pOccupant = pTile->getNonInfantryGroundObject();
                    if(pOccupant == pStructure) {
                        continue;
                    }
                    if(pOccupant == nullptr) {
                        pTile->assignNonInfantryGroundObject(pStructure->getObjectID());
                        detachedTiles++;
                    } else {
                        overlappingTiles++;
                        SDL_Log("Loaded game: zone %u at (%d,%d) overlaps object %u on tile (%d,%d)",
                                pStructure->getObjectID(), pStructure->getX(), pStructure->getY(),
                                pOccupant->getObjectID(), pStructure->getX() + dx, pStructure->getY() + dy);
                    }
                }
            }
        }
        if(detachedTiles > 0) {
            // Units loaded earlier may hold routes through a detached footprint.
            // Tile assignment no longer invalidates routes for ordinary traffic.
            currentGameMap->incrementPathingRevision();
        }
        if(detachedTiles > 0 || overlappingTiles > 0) {
            SDL_Log("Loaded game: re-attached %d zone tiles, %d zone tiles overlap another object",
                    detachedTiles, overlappingTiles);
        }
    }

    logLoadStage("bullets");
    int numBullets = stream.readUint32();
    for(int i = 0; i < numBullets; i++) {
        bulletList.push_back(new Bullet(stream));
    }

    logLoadStage("explosions");
    int numExplosions = stream.readUint32();
    for(int i = 0; i < numExplosions; i++) {
        explosionList.push_back(new Explosion(stream));
    }

    logLoadStage("selection and screen position");
    screenborder->adjustScreenBorderToMapsize(currentGameMap->getSizeX(), currentGameMap->getSizeY());
    if(!savedNetworkLayout) {
        selectedList = stream.readUint32Set();
        screenborder->load(stream);
    }
    if(bMultiplayerLoad) {
        unselectAll(selectedList);
        selectedList.clear();
        if(pLocalHouse) screenborder->setNewScreenCenter(pLocalHouse->getCenterOfMainBase()*TILESIZE);
        else setupView();
    }

    // load city simulation state (version 9807+)
    logLoadStage("city simulation");
    if (savegameVersion >= 9807) {
        bool hasCitySim = stream.readBool();
        if (hasCitySim) {
            citySimEnabled_ = true;
            citySimulation_ = std::make_unique<DuneCity::CitySimulation>();
            citySimulation_->init(currentGameMap->getSizeX(), currentGameMap->getSizeY());
            // cityEffects was never serialized by GameInitSettings, so its
            // load-time value is always the default false. The explicit
            // hasCitySim save marker is authoritative: a DuneCity save must
            // resume its scans, valves, budgets, and zone growth.
            citySimulation_->setCityEffectsEnabled(
                DuneCity::shouldEnableLoadedCityEffects(hasCitySim));
            citySimulation_->load(stream);
            // A passive viewer must not perform the extra effects/growth pass
            // used to repair ordinary disk saves. Its exact live caches follow
            // in the observer runtime supplement.
            if(!isSpectating()) citySimulation_->reconcileLoadedMapState(gameCycleCount);
        }
    }

    // Mirror the new-game gate: if the loaded save's ObjectData has city-only
    // structures enabled but city sim is off, force them off so vanilla saves
    // can't surface city build entries.
    if (!citySimEnabled_) {
        for (int h = 0; h < NUM_HOUSES; h++) {
            for (int item = ItemID_FirstID; item <= ItemID_LastID; ++item)
                if (DuneCity::isCityOnlyStructure(item)) objectData.data[item][h].enabled = false;
        }
    }

    // loadSaveGame replaces gameInitSettings and may switch the active mod.
    // Apply the serialized skin choices only after both facts are known.
    applyDuneCityGraphicsSkins();

    // load triggers
    logLoadStage("triggers");
    triggerManager.load(stream);
    if (savegameVersion >= SAVEGAMEVERSION_QUANTBOT_KNOWLEDGE) {
        quantBotKnowledge.load(stream, *this, *currentGameMap);
        loadStructureAnimations(stream, objectManager);
    }

    // CommandManager is at the very end of the file. DO NOT CHANGE THIS!
    logLoadStage("command history");
    cmdManager.load(stream);

    if(lateJoinLoad) {
        gameInitSettings.clearHouseInfo();
        for(const auto& info : oldHouseInfoList) gameInitSettings.addHouseInfo(info);
        for(auto& actual : houseInfoListSetup)
            for(const auto& requested : oldHouseInfoList)
                if(actual.houseID==requested.houseID) actual.playerInfoList=requested.playerInfoList;
        for(const auto& h : house) if(h) for(const auto& p : h->getPlayerList())
            if(auto* human=dynamic_cast<HumanPlayer*>(p.get())) human->nextExpectedCommandsCycle=gameCycleCount;
        cmdManager.discardCommandsFrom(gameCycleCount);
    }
    if(bCoopLoad) {
        const bool campaign = isCampaignGameType(gameInitSettings.getGameType());
        gameInitSettings.enableCoop(campaign, coopServer);
        gameInitSettings.clearHouseInfo();
        for(const auto& info : oldHouseInfoList) gameInitSettings.addHouseInfo(info);
        for(auto& actual : houseInfoListSetup)
            for(const auto& requested : oldHouseInfoList)
                if(actual.houseID == requested.houseID) actual.playerInfoList = requested.playerInfoList;
        gameType = gameInitSettings.getGameType();
    }
    logLoadStage("complete");
    finished = false;
    watchedWinnerTeam = -1;
    watchedTimeUp = false;

    return true;
    } catch(const InputStream::exception& e) {
        if(const auto* fileStream = dynamic_cast<const IFileStream*>(&stream)) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "[SaveLoad] FAILED stage=%s offset=%ld/%ld error=%s",
                         loadStage, fileStream->getPosition(), fileStream->getLength(), e.what());
            THROW(InputStream::error,
                  "Save load failed during '%s' at byte %ld of %ld: %s",
                  loadStage, fileStream->getPosition(), fileStream->getLength(), e.what());
        }

        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "[SaveLoad] FAILED stage=%s offset=unavailable error=%s",
                     loadStage, e.what());
        throw;
    }
}


bool Game::saveGame(const std::string& filename)
{
    OFileStream fs;

    if(fs.open(filename) == false) {
        SDL_Log("Game::saveGame(): %s", strerror(errno));
        currentGame->addToNewsTicker(_("Game NOT saved: Cannot open \"") + filename + "\".");
        return false;
    }

    saveGame(fs);
    fs.close();
    if(achievements::AchievementManager::instance().isActive())
        achievements::AchievementManager::instance().checkpoint(AchievementEvents::fileKey(filename));
    return true;
}

void Game::saveGame(OutputStream& fs) {
    fs.writeUint32(SAVEMAGIC);

    fs.writeUint32(SAVEGAMEVERSION);

    fs.writeString(VERSIONSTRING);

    // Write mod info for save compatibility (version 9806+)
    fs.writeString(ModManager::instance().getActiveModName());
    fs.writeString(ModManager::instance().getEffectiveChecksums().combined);

    // write gameInitSettings
    gameInitSettings.save(fs);

    fs.writeUint32(houseInfoListSetup.size());
    for(const GameInitSettings::HouseInfo& houseInfo : houseInfoListSetup) {
        houseInfo.save(fs);
    }

    fs.writeUint32(SAVE_SETUP_COLOR_MARKER);
    fs.writeUint32(houseInfoListSetup.size());
    for(const GameInitSettings::HouseInfo& houseInfo : houseInfoListSetup) {
        int visualHouse = getHouseVisualHouse(houseInfo.houseID);
        if(!isValidHouseColorSlot(visualHouse)) {
            visualHouse = houseInfo.colorOfHouse;
        }
        if(!isValidHouseColorSlot(visualHouse)) {
            visualHouse = houseInfo.houseID;
        }
        fs.writeSint32(visualHouse);
    }

    // The resolved per-row delivery income factors (SAVEGAMEVERSION 9851+).
    //
    // This cannot be recovered from gameInitSettings when the game is reloaded: a row the
    // player left on Random still reads HOUSE_INVALID there, so looking the factor up by house
    // identity would hand every Random row the default instead of what it played with. The
    // live House knows, because INIMapLoader seeded it from the resolved row, so that is what
    // is written here - one factor per saved setup row, in row order.
    fs.writeUint32(SpiceIncome::kSetupMarker);
    fs.writeUint32(houseInfoListSetup.size());
    for(const GameInitSettings::HouseInfo& houseInfo : houseInfoListSetup) {
        const House* pHouse = (houseInfo.houseID >= 0 && houseInfo.houseID < NUM_HOUSES)
            ? house[houseInfo.houseID].get() : nullptr;
        // A row whose house no longer exists (eliminated and cleaned up) keeps the factor the
        // setup row itself carries. Both are already validated, so neither needs clamping.
        fs.writeUint32(pHouse != nullptr ? pHouse->getSpiceIncomeMultiplier()
                                         : houseInfo.spiceIncomeMultiplier);
    }

    //write the map size
    fs.writeUint32(currentGameMap->getSizeX());
    fs.writeUint32(currentGameMap->getSizeY());

    // write GameCycleCount
    fs.writeUint32(gameCycleCount);

    // write some settings
    fs.writeSint8(static_cast<Sint8>(gameType));
    fs.writeUint8(techLevel);
    fs.writeUint32(randomGen.getSeed());
    fs.writeUint32(nextDeviationEpisodeID);

    // write out the unit/structure data
    objectData.save(fs);
    chaosMode.save(fs);

    //write the house(s) info
    for(int i=0; i<NUM_HOUSES; i++) {
        fs.writeBool(house[i] != nullptr);

        if(house[i] != nullptr) {
            house[i]->save(fs);
        }
    }

    if(!isNetworkGameType(gameInitSettings.getGameType())) {
        // Same byte, same format. An offline observer's pLocalPlayer is already the detached
        // identity holding OBSERVER_PLAYER_ID, so observation persists without a new field.
        fs.writeUint8(pLocalPlayer->getPlayerID());
    }

    fs.writeBool(debug);
    fs.writeBool(bCheatsEnabled);

    fs.writeUint32(winFlags);
    fs.writeUint32(loseFlags);
    missionObjectives.save(fs);

    currentGameMap->save(fs);

    // save the structures and units
    objectManager.save(fs);

    fs.writeUint32(bulletList.size());
    for(const Bullet* pBullet : bulletList) {
        pBullet->save(fs);
    }

    fs.writeUint32(explosionList.size());
    for(const Explosion* pExplosion : explosionList) {
        pExplosion->save(fs);
    }

    if(!isNetworkGameType(gameInitSettings.getGameType())) {
        // save selection lists

        // write out selected units list
        fs.writeUint32Set(selectedList);

        // write the screenborder info
        screenborder->save(fs);
    }

    // save city simulation state
    fs.writeBool(citySimEnabled_ && citySimulation_ != nullptr);
    if (citySimEnabled_ && citySimulation_) {
        citySimulation_->save(fs);
    }

    // save triggers
    triggerManager.save(fs);
    quantBotKnowledge.save(fs);
    saveStructureAnimations(fs);

    // CommandManager is at the very end of the file. DO NOT CHANGE THIS!
    cmdManager.save(fs);
}


void Game::saveObject(OutputStream& stream, ObjectBase* obj) const
{
    if(obj == nullptr)
        return;

    stream.writeUint32(obj->getItemID());
    obj->save(stream);
}


ObjectBase* Game::loadObject(InputStream& stream, Uint32 objectID)
{
    Uint32 itemID;

    itemID = stream.readUint32();

    ObjectBase* newObject = ObjectBase::loadObject(stream, itemID, objectID);
    if(newObject == nullptr) {
        THROW(std::runtime_error, "Error while loading an object!");
    }

    return newObject;
}


void Game::selectAll(const std::set<Uint32>& aList)
{
    for(Uint32 objectID : aList) {
        objectManager.getObject(objectID)->setSelected(true);
    }
}

void Game::selectAllOrnithopters()
{
    std::set<Uint32> ornithopterIDs;
    Coord summedPosition;

    for(UnitBase* pUnit : unitList) {
        if(canControlHouse(pUnit->getOwner()) &&
           (pUnit->getItemID() == Unit_Ornithopter || (ModManager::instance().usesExtendedUnits() && pUnit->getItemID() == Unit_EliteOrnithopter)) &&
           pUnit->isRespondable()) {
            ornithopterIDs.insert(pUnit->getObjectID());
            summedPosition += pUnit->getLocation();
        }
    }

    if(ornithopterIDs.empty()) {
        return;
    }

    unselectAll(selectedList);
    selectedList.clear();

    for(Uint32 objectID : ornithopterIDs) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject != nullptr) {
            pObject->setSelected(true);
            selectedList.insert(objectID);
        }
    }

    selectionChanged();
    currentCursorMode = CursorMode_Normal;

    Coord averagePosition = summedPosition / static_cast<int>(ornithopterIDs.size());
    screenborder->setNewScreenCenter(averagePosition * TILESIZE);
}

void Game::selectBuilderOfType(int itemID)
{
    // The sidebar shortcut opens the build menu of the local house's least busy builder of
    // this type (fewest queued orders, then the oldest). The view stays where it is.
    // The Airport is no builder: its shortcut selects the local house's first Airport that can
    // sell a city airplane now, else its first Airport, so the Buy button is one click away.
    const StructureBase* best = nullptr;
    if(itemID == Structure_Airport) {
        for(const StructureBase* pStructure : structureList) {
            if(pStructure->getOwner() != pLocalHouse || pStructure->getItemID() != itemID) continue;
            const bool sells = static_cast<const Airport*>(pStructure)->canBuyAirplane();
            if(best == nullptr || (sells && !static_cast<const Airport*>(best)->canBuyAirplane())) best = pStructure;
        }
    } else {
        const BuilderBase* builder = nullptr;
        for(const StructureBase* pStructure : structureList) {
            if(pStructure->getOwner() != pLocalHouse || pStructure->getItemID() != itemID) continue;
            const auto* pBuilder = dynamic_cast<const BuilderBase*>(pStructure);
            if(pBuilder != nullptr && (builder == nullptr || pBuilder->getProductionQueueSize() < builder->getProductionQueueSize())) {
                builder = pBuilder;
            }
        }
        best = builder;
    }
    if(best == nullptr) {
        return;
    }

    unselectAll(selectedList);
    selectedList.clear();
    ObjectBase* pObject = objectManager.getObject(best->getObjectID());
    pObject->setSelected(true);
    selectedList.insert(pObject->getObjectID());
    selectionChanged();
    setCursorMode(CursorMode_Normal);
}

void Game::selectAllChemicalCarryalls()
{
    std::set<Uint32> chemicalCarryallIDs;
    Coord summedPosition;

    for(UnitBase* pUnit : unitList) {
        if(canControlHouse(pUnit->getOwner()) &&
           (pUnit->getItemID() == Unit_ChemicalCarryall) &&
           pUnit->isRespondable()) {
            chemicalCarryallIDs.insert(pUnit->getObjectID());
            summedPosition += pUnit->getLocation();
        }
    }

    if(chemicalCarryallIDs.empty()) {
        return;
    }

    unselectAll(selectedList);
    selectedList.clear();

    for(Uint32 objectID : chemicalCarryallIDs) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject != nullptr) {
            pObject->setSelected(true);
            selectedList.insert(objectID);
        }
    }

    selectionChanged();
    currentCursorMode = CursorMode_Normal;

    Coord averagePosition = summedPosition / static_cast<int>(chemicalCarryallIDs.size());
    screenborder->setNewScreenCenter(averagePosition * TILESIZE);
}


void Game::unselectAll(const std::set<Uint32>& aList)
{
    for(Uint32 objectID : aList) {
        objectManager.getObject(objectID)->setSelected(false);
    }
}

void Game::onReceiveSelectionList(const std::string& name, const std::set<Uint32>& newSelectionList, int groupListIndex)
{
    HumanPlayer* pHumanPlayer = dynamic_cast<HumanPlayer*>(getPlayerByName(name));

    if(pHumanPlayer == nullptr) {
        return;
    }

    if(groupListIndex == -1) {
        // the other player controlling the same house has selected some units

        if(pHumanPlayer->getHouse() != pLocalHouse) {
            return;
        }

        for(Uint32 objectID : selectedByOtherPlayerList) {
            ObjectBase* pObject = objectManager.getObject(objectID);
            if(pObject != nullptr) {
                pObject->setSelectedByOtherPlayer(false);
            }
        }

        selectedByOtherPlayerList = newSelectionList;

        for(Uint32 objectID : selectedByOtherPlayerList) {
            ObjectBase* pObject = objectManager.getObject(objectID);
            if(pObject != nullptr) {
                pObject->setSelectedByOtherPlayer(true);
            }
        }
    } else if(groupListIndex >= 0 && groupListIndex < NUMSELECTEDLISTS) {
        // some other player has assigned a number to a list of units
        pHumanPlayer->setGroupList(groupListIndex, newSelectionList);
    } else {
        // setGroupList() indexes a fixed-size array; the network boundary rejects this too.
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Game: ignoring selection list from '%s' with group index %d",
                    name.c_str(), groupListIndex);
    }
}

void Game::onPeerDisconnected(const std::string& name, bool bHost, int cause) {
    pInterface->getChatManager().addInfoMessage(name + _(" disconnected!"));
    
    // If host disconnected, the game cannot continue - end it
    if(bHost) {
        // A spectator plays on through the cycles the host sent before it left - every one of
        // them when the host's game had ended (NetworkManager::endObserverStreams) - and ends
        // once they run out (endObservationWithoutHost): normally if the game was decided by then.
        if(isSpectating() && pNetworkManager && pNetworkManager->joinFailure().empty()) {
            if(!observerHostLeft) {
                observerHostLeft = true;
                SDL_Log("Host '%s' left at spectator cycle %u (host's game ended at %u) - playing the received cycles",
                        name.c_str(), gameCycleCount, pNetworkManager->observerFinalCycle());
            }
            return;
        }
        // The players leave once their match is decided; a player whose game has already ended
        // ends normally instead of reporting a lost connection.
        if(finished) {
            SDL_Log("Host '%s' left after the game was decided - ending normally", name.c_str());
            finishedLevel = true;
            return;
        }
        SDL_Log("Host '%s' disconnected - ending game", name.c_str());
        pInterface->getChatManager().addInfoMessage(_("Host disconnected! Game ending..."));
        
        // Set game as lost/quit so we return to menu
        bQuitGame = true;
        return;
    }
    
    // CRITICAL: Clear all client stats when ANY peer disconnects
    // Active clients will re-register at the next interval (< 375 cycles)
    // This is simpler and safer than trying to map player name → clientId
    if(pNetworkManager != nullptr && pNetworkManager->isServer()) {
        const size_t removedCount = clientStats.size();
        clientStats.clear();
        
        SDL_Log("[PathBudget HOST] Player '%s' disconnected - cleared all client stats (%zu entries)",
                name.c_str(), removedCount);
        SDL_Log("[PathBudget HOST] Active clients will re-register at next interval (< 375 cycles)");
        logPerformance("[PathBudget] Cycle %d: Cleared %zu client stats due to disconnect (%s) - active clients will re-register",
                gameCycleCount, removedCount, name.c_str());
    }
}

void Game::endObservationWithoutHost() {
    if(finished) {
        // Decided: the end plate runs out its usual time on the clock, since no cycles are left
        // to count it (the host may have quit at the decision), then the statistics follow.
        if(observerEndAtTicks == 0) {
            const Uint32 shown = gameCycleCount - finishedLevelCycle;
            const Uint32 total = MILLI2CYCLES(END_WAIT_TIME);
            observerEndAtTicks = SDL_GetTicks() + (shown < total ? (total - shown) * getGameSpeed() : 0);
            SDL_Log("Spectator played every received cycle (%u, decided at %u); the game ends normally",
                    gameCycleCount, finishedLevelCycle);
        }
        if(SDL_TICKS_PASSED(SDL_GetTicks(), observerEndAtTicks)) finishedLevel = true;
        return;
    }
    const Uint32 hostEnd = pNetworkManager->observerFinalCycle();
    SDL_Log("Spectator stopped at cycle %u after the host left (host's game ended at %u)", gameCycleCount, hostEnd);
    // All of the host's game was received and played, and nobody had won: the host quit.
    // Otherwise cycles are missing: the connection was lost.
    pNetworkManager->failObserver(hostEnd != 0 && gameCycleCount >= hostEnd
        ? _("The host left before the game was decided.")
        : _("The connection to the host was interrupted.\nPlease try joining again."));
    pInterface->getChatManager().addInfoMessage(_("Host disconnected! Game ending..."));
    bQuitGame = true;
}

void Game::setGameWon() {
    // Authored objectives are independent of who is watching. Network viewers
    // follow the host; local campaign/Single mission observers use native rules.
    const bool observing = isObserving();
    if(observing && !(localObserver
        && (gameType == GameType::Campaign || gameType == GameType::Skirmish))) return;
    if(!bQuitGame && !finished) {
        if(!observing) AchievementEvents::finish(true);
        won = true;
        finished = true;
        finishedLevelCycle = gameCycleCount;  // MULTIPLAYER FIX (Issue #9): Use cycle count
        if(observing) {
            const House* objective = getOutcomeHouse();
            watchedWinnerTeam = objective ? objective->getTeamID() : 0;
        } else {
            soundPlayer->playVoice(YourMissionIsComplete,pLocalHouse->getHouseID());
        }
    }
}


void Game::setGameLost() {
    const bool observing = isObserving();
    if(observing && !(localObserver
        && (gameType == GameType::Campaign || gameType == GameType::Skirmish))) return;
    if(!bQuitGame && !finished) {
        if(!observing) AchievementEvents::finish(false);
        won = false;
        finished = true;
        finishedLevelCycle = gameCycleCount;  // MULTIPLAYER FIX (Issue #9): Use cycle count
        if(observing) watchedWinnerTeam = 0;
        else soundPlayer->playVoice(YouHaveFailedYourMission,pLocalHouse->getHouseID());
    }
}

void Game::setGameSkipped() {
    const bool observing = isObserving();
    if(observing && !(localObserver
        && (gameType == GameType::Campaign || gameType == GameType::Skirmish))) return;
    if(!bQuitGame && !finished) {
        if(!observing) AchievementEvents::finish(false);
        won = false;
        missionSkipped = true;
        finished = true;
        finishedLevelCycle = gameCycleCount;
        if(observing) watchedWinnerTeam = 0;
    }
}

namespace {
/// Teams with a house still alive: the houses House::lose() counts (team 0 never dies). The
/// Natives house (worms, crime troopers, NATIVES_TEAM) is skipped by name, so its units never
/// keep a decided match running or count as the winner.
std::set<int> survivingTeams(const std::array<std::unique_ptr<House>, NUM_HOUSES>& houses) {
    std::set<int> teams;
    for(const auto& h : houses) if(h && h->getTeamID() != 0 && !h->isNatives() && h->isAlive()) teams.insert(h->getTeamID());
    return teams;
}
}

int Game::soleSurvivingTeam() const {
    const auto teams = survivingTeams(house);
    return teams.size() == 1 ? *teams.begin() : 0;
}

bool Game::watchesWithoutSide() const {
    // Authored missions end on their own rules; network co-op viewers follow
    // the host. Other network/custom/defeated-player observers remain side-free.
    if(gameType == GameType::Campaign || gameType == GameType::CampaignCoop
        || (localObserver && gameType == GameType::Skirmish)) return false;
    if(isObserving()) return true;
    // A player whose team is still in the game keeps the original rules.
    if(pLocalHouse == nullptr) return false;
    for(const auto& h : house)
        if(h && h->isAlive() && h->getTeamID() == pLocalHouse->getTeamID()) return false;
    return true;
}

void Game::checkWatchedGameDecided() {
    // One blast (a Death Hand, a shot-down plane's crash) can take the last buildings of several
    // houses in one cycle, each removed in its own update. Deciding at the first House::lose()
    // would name a house as winner whose last building already fell in the same cycle.
    if(inGameCycle) {
        watchedDecisionPending = true;
        return;
    }
    if(finished || bQuitGame || gameState != GameState::Running) return;
    if((winFlags & (WINLOSEFLAGS_AI_NO_BUILDINGS | WINLOSEFLAGS_HUMAN_HAS_BUILDINGS)) == 0) return;
    if(!watchesWithoutSide()) return;
    const auto teams = survivingTeams(house);
    if(teams.size() > 1) return;
    setWatchedGameOver(teams.empty() ? 0 : *teams.begin());
}

void Game::setWatchedGameOver(int winningTeam, bool timeUp) {
    if(bQuitGame || finished || !watchesWithoutSide()) return;
    won = false;
    finished = true;
    finishedLevelCycle = gameCycleCount;
    watchedWinnerTeam = std::max(0, winningTeam);
    watchedTimeUp = timeUp;
    SDL_Log("Game over for the local view at cycle %u: %s", gameCycleCount, watchedResultText().c_str());
}

std::string Game::watchedResultText() const {
    if(localObserver && (gameType == GameType::Campaign || gameType == GameType::Skirmish) && finished) {
        const std::string name = getLocalizedHouseName(gameInitSettings.getHouseID());
        return fmt::sprintf(missionSkipped ? _("House %s skipped its mission")
            : won ? _("House %s completed its mission") : _("House %s failed its mission"), name);
    }
    if(watchedWinnerTeam <= 0) return watchedTimeUp ? _("Time is up - no winner") : _("No house is left standing");
    // The houses that took part (a player each); a map's spare houses only as a fallback.
    std::vector<int> members;
    for(int pass = 0; pass < 2 && members.empty(); ++pass)
        for(int h = 0; h < NUM_HOUSES; ++h)
            if(house[h] && house[h]->getTeamID() == watchedWinnerTeam && (pass == 1 || !house[h]->getPlayerList().empty()))
                members.push_back(h);
    if(members.size() == 1)
        return fmt::sprintf(_("House %s has won"), getLocalizedHouseName(static_cast<HOUSETYPE>(members.front())));
    std::string names;
    for(size_t i = 0; i < members.size(); ++i) {
        if(i > 0) names += (i + 1 == members.size()) ? _(" and ") : std::string(", ");
        names += getLocalizedHouseName(static_cast<HOUSETYPE>(members[i]));
    }
    return fmt::sprintf(_("Team %d has won: %s"), watchedWinnerTeam, names);
}

Uint32 Game::watchedResultColor(int shade) const {
    // The first winning house's colour; shade 3 is how its row in the statistics draws it.
    for(int pass = 0; watchedWinnerTeam > 0 && pass < 2; ++pass)
        for(int h = 0; h < NUM_HOUSES; ++h)
            if(house[h] && house[h]->getTeamID() == watchedWinnerTeam && (pass == 1 || !house[h]->getPlayerList().empty()))
                return getHouseColorRGB(getHouseVisualHouse(h), shade);
    return COLOR_WHITE;
}


bool Game::onRadarClick(Coord worldPosition, bool bRightMouseButton, bool bDrag) {
    if(bRightMouseButton) {
        // The radar is a camera for an observer. Left click/drag below still recenters the view.
        if(isObserving()) return false;

        if(handleSelectedObjectsActionClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE)) {
            indicatorFrame = 0;
            indicatorPosition = worldPosition;
        }

        return false;
    } else {

        if(bDrag) {
            screenborder->setNewScreenCenter(worldPosition);
            return true;
        } else {

            switch(currentCursorMode) {
                case CursorMode_Attack: {
                    handleSelectedObjectsAttackClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

case CursorMode_Heal: {
                    handleSelectedObjectsHealClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

                case CursorMode_Move: {
                    handleSelectedObjectsMoveClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

                case CursorMode_Patrol: {
                    handleSelectedObjectsPatrolClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

                case CursorMode_Capture: {
                    handleSelectedObjectsCaptureClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

                case CursorMode_CarryallDrop: {
                    handleSelectedObjectsRequestCarryallDropClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

                case CursorMode_SpiceBloom: {
                    Sandworm::handleSelectedSpiceBloomClick(worldPosition.x / TILESIZE, worldPosition.y / TILESIZE);
                    return false;
                } break;

                case CursorMode_Normal:
                default: {
                    screenborder->setNewScreenCenter(worldPosition);
                    return true;
                } break;
            }
        }
    }
}


bool Game::isOnRadarView(int mouseX, int mouseY) const {
    return pInterface->getRadarView().isOnRadar(mouseX - (sideBarPos.x + SIDEBAR_COLUMN_WIDTH), mouseY - sideBarPos.y);
}


void Game::handleChatInput(SDL_KeyboardEvent& keyboardEvent) {
    if(keyboardEvent.keysym.sym == SDLK_ESCAPE) {
        chatMode = false;
    } else if(keyboardEvent.keysym.sym == SDLK_RETURN) {
        if(typingChatMessage.length() > 0) {
            unsigned char md5sum[16];

            md5((const unsigned char*) typingChatMessage.c_str(), typingChatMessage.size(), md5sum);

            std::stringstream md5stream;
            md5stream << std::setfill('0') << std::hex << std::uppercase << "0x";
            for(int i=0;i<16;i++) {
                md5stream << std::setw(2) << (int) md5sum[i];
            }

            // Chat stays usable while observing, but none of the cheat codes below go through
            // Command::executeCommand - the credits code calls House::returnCredits directly on
            // the view house, and the cheat-mode, debug, immortality and win codes write Game
            // state in place - so the reserved controller id does not stop any of them. Leaving
            // the digest empty while observing means no code can match and the message is sent
            // as ordinary chat text, whatever bCheatsEnabled says. Done once here rather than
            // per branch so a cheat added later is covered without being remembered.
            const std::string md5string = isObserving() ? std::string() : md5stream.str();

            if((bCheatsEnabled == false) && (md5string == "0xB8766C8EC7A61036B69893FC17AAF21E")) {
                bCheatsEnabled = true;
                achievements::AchievementManager::instance().suspend();
                pInterface->getChatManager().addInfoMessage(_("Cheat mode enabled"));
            } else if((bCheatsEnabled == true) && (md5string == "0xB8766C8EC7A61036B69893FC17AAF21E")) {
                pInterface->getChatManager().addInfoMessage(_("Cheat mode already enabled"));
            } else if((bCheatsEnabled == true) && (md5string == "0x57583291CB37F8167EDB0611D8D19E58")) {
                if (!isNetworkGameType(gameType)) {
                    pInterface->getChatManager().addInfoMessage(_("You win this game"));
                    setGameWon();
                }
            } else if((bCheatsEnabled == true) && (md5string == "0x1A12BE3DBE54C5A504CAA6EE9782C1C8")) {
                if(debug == true) {
                    pInterface->getChatManager().addInfoMessage(_("You are already in debug mode"));
                } else if (!isNetworkGameType(gameType)) {
                    pInterface->getChatManager().addInfoMessage(_("Debug mode enabled"));
                    debug = true;
                }
            } else if((bCheatsEnabled == true) && (md5string == "0x54F68155FC64A5BC66DCD50C1E925C0B")) {
                if(debug == false) {
                    pInterface->getChatManager().addInfoMessage(_("You are not in debug mode"));
                } else if (!isNetworkGameType(gameType)) {
                    pInterface->getChatManager().addInfoMessage(_("Debug mode disabled"));
                    debug = false;
                }
            } else if((bCheatsEnabled == true) && (md5string == "0xCEF1D26CE4B145DE985503CA35232ED8")) {
                if (!isNetworkGameType(gameType)) {
                    pInterface->getChatManager().addInfoMessage(_("You got some credits"));
                    pLocalHouse->returnCredits(10000);
                }
            } else if(md5string == "0x05362BF626E467A93FFE6FF0D8A899E3") {
                // Toggle immortality cheat (muaddib) - works in single-player only, no cheat mode required
                if (!isNetworkGameType(gameType) && gameType != GameType::LoadMultiplayer) {
                    bool currentState = gameInitSettings.getGameOptions().immortalHumanPlayer;
                    gameInitSettings.setImmortalHumanPlayer(!currentState);
                    if(!currentState) {
                        pInterface->getChatManager().addInfoMessage(_("God mode: Immortality enabled"));
                    } else {
                        pInterface->getChatManager().addInfoMessage(_("God mode: Immortality disabled"));
                    }
                }
            } else {
                if(pNetworkManager != nullptr) {
                    pNetworkManager->sendChatMessage(typingChatMessage);
                }
                pInterface->getChatManager().addChatMessage(getLocalPlayerName(), typingChatMessage);
            }
        }

        chatMode = false;
    } else if(keyboardEvent.keysym.sym == SDLK_BACKSPACE) {
        if(typingChatMessage.length() > 0) {
            typingChatMessage = utf8Substr(typingChatMessage, 0, utf8Length(typingChatMessage) - 1);
        }
    }
}


void Game::handleKeyInput(SDL_KeyboardEvent& keyboardEvent)
{
    if(isObserving()) {
        // Allow-list, so a new hotkey cannot silently become an observer's order. Camera and
        // menu keys pass; a local observer also keeps the view-only controls (zoom, overlays,
        // the stats/FPS toggles, map mode and game speed) that change nothing in the world.
        switch(keyboardEvent.keysym.sym) {
            case SDLK_ESCAPE: case SDLK_RETURN: case SDLK_LEFT: case SDLK_RIGHT:
            case SDLK_UP: case SDLK_DOWN: case SDLK_TAB: break;
            // Game speed, local pause, zoom, sound, FPS and screenshots. Each of these only
            // touches this machine's view or settings. SDLK_p is deliberately absent: it opens
            // the structure placement cursor.
            case SDLK_KP_MINUS: case SDLK_MINUS: case SDLK_KP_PLUS: case SDLK_PLUS:
            case SDLK_EQUALS: case SDLK_SPACE: case SDLK_F1: case SDLK_F2:
            case SDLK_F11: case SDLK_F12: case SDLK_PRINTSCREEN: case SDLK_SYSREQ:
                if(!isLocalObserver()) return;
                break;
            default: return;
        }
    }
    // Configurable command shortcuts (misc/Hotkeys.h): a named action, never a translated key,
    // so a rebound action does not also answer to its old key. Unbound or unavailable presses
    // continue to the fixed shortcuts below.
    if(const auto hotkey = settings.hotkeys.match(keyboardEvent.keysym.sym, keyboardEvent.keysym.mod,
                                                  settings.general.wasdCamera,
                                                  [this](Hotkeys::Action action) { return isHotkeyAvailable(action); })) {
        runHotkeyAction(hotkey->action, hotkey->extraShift);
        return;
    }
    switch(keyboardEvent.keysym.sym) {

        case SDLK_0: {
            // Removing selection also changes selectedList: traverse a snapshot.
            const auto previousSelection = selectedList;
            if(SDL_GetModState() & KMOD_CTRL) {
                for(Uint32 objectID : previousSelection) {
                    ObjectBase* pObject = objectManager.getObject(objectID);
                    if(pObject) {
                        pObject->setSelected(false);
                        selectedByOtherPlayerList.erase(objectID);
                    }
                    for(int i=0; i < NUMSELECTEDLISTS; i++) {
                        pLocalPlayer->getGroupList(i).erase(objectID);
                    }
                }
                selectedList.clear();
                currentGame->selectionChanged();
                currentCursorMode = CursorMode_Normal;
            } else {
                for(Uint32 objectID : previousSelection) {
                    if(auto* object = objectManager.getObject(objectID)) object->setSelected(false);
                }
                selectedList.clear();
                currentGame->selectionChanged();
                currentCursorMode = CursorMode_Normal;
            }
        } break;

        case SDLK_1:
        case SDLK_2:
        case SDLK_3:
        case SDLK_4:
        case SDLK_5:
        case SDLK_6:
        case SDLK_7:
        case SDLK_8:
        case SDLK_9: {
            // Command-number shortcuts belong to macOS (including screenshots).
            if (SDL_GetModState() & KMOD_GUI) break;
            int selectListIndex = keyboardEvent.keysym.sym - SDLK_1;

            if(citySimEnabled_ && (SDL_GetModState() & KMOD_SHIFT)) {
                switch(keyboardEvent.keysym.sym) {
                    case SDLK_1: currentCityOverlay_ = DuneCity::CityOverlayMode::None; break;
                    case SDLK_2: currentCityOverlay_ = DuneCity::CityOverlayMode::PowerGrid; break;
                    case SDLK_3: currentCityOverlay_ = DuneCity::CityOverlayMode::TrafficDensity; break;
                    case SDLK_4: currentCityOverlay_ = DuneCity::CityOverlayMode::Pollution; break;
                    case SDLK_5: currentCityOverlay_ = DuneCity::CityOverlayMode::LandValue; break;
                    case SDLK_6: currentCityOverlay_ = DuneCity::CityOverlayMode::CrimeRate; break;
                    case SDLK_7: currentCityOverlay_ = DuneCity::CityOverlayMode::Population; break;
                    case SDLK_8: currentCityOverlay_ = DuneCity::CityOverlayMode::WindTrapRadius; break;
                    default: break;
                }
            } else if (citySimEnabled_ && currentCursorMode == CursorMode_CityZone && selectListIndex < 3) {
                selectedZoneType_ = static_cast<DuneCity::ZoneType>(selectListIndex + 1);
            } else if(SDL_GetModState() & KMOD_CTRL) {
                pLocalPlayer->setGroupList(selectListIndex, selectedList);
                pInterface->updateObjectInterface();
            } else if(SDL_GetModState() & KMOD_ALT) {
                // Alt+number adds the selection to the group instead of replacing it.
                std::set<Uint32> merged = pLocalPlayer->getGroupList(selectListIndex);
                for(Uint32 objectID : selectedList) {
                    const ObjectBase* pObject = objectManager.getObject(objectID);
                    if(pObject != nullptr && canControlHouse(pObject->getOwner())) merged.insert(objectID);
                }
                pLocalPlayer->setGroupList(selectListIndex, merged);
                pInterface->updateObjectInterface();
            } else {
                std::set<Uint32>& groupList = pLocalPlayer->getGroupList(selectListIndex);

                // find out if we are choosing a group with all items already selected
                bool bEverythingWasSelected = (selectedList.size() == groupList.size());
                Coord averagePosition;
                for(Uint32 objectID : groupList) {
                    ObjectBase* pObject = objectManager.getObject(objectID);
                    bEverythingWasSelected = bEverythingWasSelected && pObject->isSelected();
                    averagePosition += pObject->getLocation();
                }

                if(groupList.empty() == false) {
                    averagePosition /= groupList.size();
                }


                if(SDL_GetModState() & KMOD_SHIFT) {
                    // we add the items from this list to the list of selected items
                } else {
                    // we replace the list of the selected items with the items from this list
                    unselectAll(selectedList);
                    selectedList.clear();
                    currentGame->selectionChanged();
                }

                // now we add the selected items
                for(Uint32 objectID : groupList) {
                    ObjectBase* pObject = objectManager.getObject(objectID);
                    if(canControlHouse(pObject->getOwner())) {
                        pObject->setSelected(true);
                        selectedList.insert(pObject->getObjectID());
                        currentGame->selectionChanged();
                    }
                }

                if(bEverythingWasSelected && (groupList.empty() == false)) {
                    // we center around the newly selected units/structures
                    screenborder->setNewScreenCenter(averagePosition*TILESIZE);
                }
            }
            currentCursorMode = CursorMode_Normal;
        } break;

        case SDLK_KP_MINUS:
        case SDLK_MINUS: {
            requestGameSpeed(std::min(getGameSpeed()+1, GAMESPEED_MAX));
        } break;

        case SDLK_KP_PLUS:
        case SDLK_PLUS:
        case SDLK_EQUALS: {
            requestGameSpeed(std::max(getGameSpeed()-1, GAMESPEED_MIN));
        } break;

        case SDLK_ESCAPE: {
            if (currentCursorMode == CursorMode_CityZone || currentCursorMode == CursorMode_CityRoad
                || currentCursorMode == CursorMode_Bulldoze || isPlanningPlacement()) {
                setCursorMode(CursorMode_Normal);
            } else {
                onOptions();
            }
        } break;

        case SDLK_F1:
        case SDLK_F2:
        case SDLK_F3: {
            const int level = keyboardEvent.keysym.sym == SDLK_F1 ? 0 : (keyboardEvent.keysym.sym == SDLK_F2 ? 1 : 2);
            const SDL_Rect& area = screenborder->getScreenRect();
            setZoomStep(ZoomSteps::stepForLevel(level), area.x + area.w / 2, area.y + area.h / 2, false);
        } break;

        case SDLK_F4: {
            // skip a 30 seconds
            if(!isNetworkGameType(gameType) || bReplay) {
                skipToGameCycle = gameCycleCount + (10*1000)/GAMESPEED_DEFAULT;
            }
        } break;

        case SDLK_F5: {
            // skip a 30 seconds
            if(!isNetworkGameType(gameType) || bReplay) {
                skipToGameCycle = gameCycleCount + (30*1000)/GAMESPEED_DEFAULT;
            }
        } break;

        case SDLK_F6: {
            // skip 2 minutes
            if(!isNetworkGameType(gameType) || bReplay) {
                skipToGameCycle = gameCycleCount + (120*1000)/GAMESPEED_DEFAULT;
            }
        } break;

        case SDLK_F7: {
            // Test: Fire disaster notification
            if (citySimEnabled_) {
                triggerFireDisaster();
            }
        } break;

        case SDLK_F8: {
            // Test: Sandstorm disaster notification
            if (citySimEnabled_) {
                triggerSandstormDisaster();
            }
        } break;

        case SDLK_F9: {
            // Test: Sandworm disaster notification
            if (citySimEnabled_) {
                triggerSandwormDisaster();
            }
        } break;

        case SDLK_F10: {
            soundPlayer->toggleSound();
        } break;

        case SDLK_F11: {
            musicPlayer->toggleSound();
        } break;

        case SDLK_F12: {
            bShowFPS = !bShowFPS;
        } break;

        case SDLK_h: {
            if(!(keyboardEvent.keysym.mod & KMOD_CTRL)) break;
            const bool show = !(settings.general.showObjectives || settings.general.showGraphicsButton);
            settings.general.showObjectives = show;
            settings.general.showGraphicsButton = show;
            INIFile config(getConfigFilepath());
            config.setBoolValue("General", "Show Objectives", settings.general.showObjectives);
            config.setBoolValue("General", "Show Graphics Button", settings.general.showGraphicsButton);
            config.saveChangesTo(getConfigFilepath());
            addToNewsTicker(show ? _("HUD overlays shown (Ctrl+H to hide)") : _("HUD overlays hidden (Ctrl+H to restore)"));
        } break;

        case SDLK_p: {
            // Ctrl+P is the fixed screenshot shortcut; plain P is the configurable Place structure.
            if(!(keyboardEvent.keysym.mod & KMOD_CTRL)) break;
        } // fall through

        case SDLK_PRINTSCREEN:
        case SDLK_SYSREQ: {
            if(SDL_GetModState() & KMOD_SHIFT) {
                takePeriodicalScreenshots = !takePeriodicalScreenshots;
            } else {
                takeScreenshot();
            }
        } break;

        case SDLK_RETURN: {
            if(SDL_GetModState() & KMOD_ALT) {
                toogleFullscreen();
            } else {
                typingChatMessage = "";
                chatMode = true;
            }
        } break;

        case SDLK_TAB: {
            if(SDL_GetModState() & KMOD_ALT) {
                SDL_MinimizeWindow(window);
            }
        } break;

        case SDLK_SPACE: {
            if (!keyboardEvent.repeat) toggleMatchPause();
        } break;

        default: {
        } break;
    }
}

bool Game::isHotkeyAvailable(Hotkeys::Action action) const {
    switch(action) {
        case Hotkeys::Action::CityZoneTool: case Hotkeys::Action::CityRoadTool:
        case Hotkeys::Action::CityBudget: case Hotkeys::Action::CityStatsOverlay:
            return citySimEnabled_;
        case Hotkeys::Action::Capture:
            return !citySimEnabled_ || ZoneStructure::garrisonsEnabled();
        // The Sabotage mode and the Heal order exist only with Tornie-family content, like
        // their panel buttons.
        case Hotkeys::Action::Sabotage: case Hotkeys::Action::Heal:
            return ModManager::instance().isTornieFamilyContentActive();
        default:
            return true;
    }
}

void Game::setSelectedUnitsAttackMode(ATTACKMODE mode) {
    // The same CMD_UNIT_SETMODE the unit panel buttons send, for every selected unit this
    // player may command.
    UnitBase* responder = nullptr;
    for(Uint32 id : selectedList) {
        auto* unit = dynamic_cast<UnitBase*>(objectManager.getObject(id));
        if(unit && canControlHouse(unit->getOwner()) && unit->isRespondable()
           && (mode != SABOTAGE || unit->canCaptureStructures())) {
            unit->handleSetAttackModeClick(mode);
            responder = unit;
        }
    }
    if(responder) responder->playConfirmSound();
}

void Game::runHotkeyAction(Hotkeys::Action action, bool extraShift) {
    using Hotkeys::Action;
    switch(action) {
        // Order cursors: Shift at the click queues (docs/rts-controls.md); Ctrl+ground fires.
        case Action::Move: setCursorMode(CursorMode_Move); break;
        case Action::AttackMove: setCursorMode(CursorMode_Attack); break;
        case Action::Patrol: setCursorMode(CursorMode_Patrol); break;
        case Action::Capture: setCursorMode(CursorMode_Capture); break;
        case Action::CarryallDrop: setCursorMode(CursorMode_CarryallDrop); break;

        case Action::Stop: setSelectedUnitsAttackMode(STOP); break;
        case Action::Guard: setSelectedUnitsAttackMode(GUARD); break;
        case Action::AreaGuard: setSelectedUnitsAttackMode(AREAGUARD); break;
        case Action::Ambush: setSelectedUnitsAttackMode(AMBUSH); break;
        case Action::Hunt: setSelectedUnitsAttackMode(HUNT); break;
        case Action::Retreat: setSelectedUnitsAttackMode(RETREAT); break;
        case Action::Sabotage: setSelectedUnitsAttackMode(SABOTAGE); break;

        // The same commands the Deploy and Self-destruct panel buttons send.
        case Action::DeployMCV:
        case Action::SelfDestruct: {
            for(Uint32 objectID : selectedList) {
                auto* pUnit = dynamic_cast<UnitBase*>(objectManager.getObject(objectID));
                if(pUnit == nullptr || !canControlHouse(pUnit->getOwner()) || !pUnit->isRespondable()) continue;
                if(action == Action::DeployMCV) {
                    if(auto* pMCV = dynamic_cast<MCV*>(pUnit)) pMCV->handleDeployClick();
                } else if(auto* pDevastator = dynamic_cast<Devastator*>(pUnit)) {
                    pDevastator->handleStartDevastateClick();
                }
            }
        } break;
        // CursorManager refuses the cursor unless a selected unit can heal.
        case Action::Heal: setCursorMode(CursorMode_Heal); break;

        case Action::Hold: {
            // Harvesters return (Shift on top of the key queues the return); every other
            // selected unit holds.
            UnitBase* holder = nullptr;
            for(Uint32 objectID : selectedList) {
                ObjectBase* pObject = objectManager.getObject(objectID);
                if(isHarvesterLikeObject(pObject)) {
                    if(extraShift && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
                        cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_QUEUEORDER, objectID,
                            static_cast<Uint32>(UnitOrderType::HarvesterReturn), 0, 0));
                    } else {
                        harvesterHandleReturnClick(pObject);
                    }
                } else if(auto* pUnit = dynamic_cast<UnitBase*>(pObject);
                          pUnit != nullptr && canControlHouse(pUnit->getOwner()) && pUnit->isRespondable()) {
                    pUnit->handleSetAttackModeClick(HOLD);
                    holder = pUnit;
                }
            }
            if(holder != nullptr) holder->playConfirmSound();
        } break;

        case Action::Repair: {
            for(Uint32 objectID : selectedList) {
                ObjectBase* pObject = objectManager.getObject(objectID);
                if(pObject == nullptr) continue;
                if(pObject->isAStructure()) {
                    static_cast<StructureBase*>(pObject)->handleRepairClick();
                } else if(pObject->isAGroundUnit() && pObject->getHealth() < pObject->getMaxHealth()) {
                    static_cast<GroundUnit*>(pObject)->handleSendToRepairClick();
                }
            }
        } break;

        case Action::Upgrade: {
            for(Uint32 objectID : selectedList) {
                ObjectBase* pObject = objectManager.getObject(objectID);
                if(pObject != nullptr && pObject->isABuilder()) {
                    BuilderBase* pBuilder = static_cast<BuilderBase*>(pObject);
                    if(pBuilder->getHealth() >= pBuilder->getMaxHealth() && pBuilder->isAllowedToUpgrade()) {
                        pBuilder->handleUpgradeClick();
                    }
                }
            }
        } break;

        case Action::PlaceStructure: {
            if(selectedList.size() == 1) {
                auto* pConstructionYard = dynamic_cast<ConstructionYard*>(objectManager.getObject(*selectedList.begin()));
                if(pConstructionYard != nullptr) {
                    if(currentCursorMode == CursorMode_Placing) {
                        setCursorMode(CursorMode_Normal);
                    } else if(pConstructionYard->mayPlaceByHand()) {
                        setCursorMode(CursorMode_Placing);
                    }
                }
            }
        } break;

        case Action::NextConstructionYard:
            selectNextStructureOfType({Structure_ConstructionYard});
            break;
        case Action::NextFactory:
            if(ModManager::instance().isMegaDriveContentActive() && megaDriveRules().ownFactoryLists) {
                selectNextStructureOfType({Structure_Barracks, Structure_WOR, Structure_LightFactory,
                                           Structure_HeavyFactory, Structure_HighTechFactory, Structure_IX, Structure_StarPort});
                break;
            }
            selectNextStructureOfType({Structure_Barracks, Structure_WOR, Structure_LightFactory,
                                       Structure_HeavyFactory, Structure_HighTechFactory, Structure_StarPort});
            break;
        case Action::SelectOrnithopters: selectAllOrnithopters(); break;
        case Action::SelectSameTypeOnScreen: selectSameUnitTypes(false); break;
        case Action::SelectSameTypeOnMap: selectSameUnitTypes(true); break;
        case Action::SelectAllCombatUnits: selectAllCombatUnits(); break;
        case Action::ToggleFormationMoves: toggleFormationMoves(); break;
        case Action::NextFormationShape: cycleFormationShape(); break;
        case Action::ToggleMovementPaths: toggleMovementPaths(); break;
        case Action::ToggleWeaponRanges: toggleWeaponRanges(); break;

        case Action::CityZoneTool: {
            if(currentCursorMode == CursorMode_CityZone) {
                setCursorMode(CursorMode_Normal);
            } else {
                setCursorMode(CursorMode_CityZone);
                selectedZoneType_ = DuneCity::ZoneType::Residential;
            }
        } break;
        case Action::CityRoadTool: {
            if(currentCursorMode == CursorMode_CityRoad) {
                setCursorMode(CursorMode_Normal);
            } else {
                setCursorMode(CursorMode_CityRoad);
                addToNewsTicker(_("Road tool selected: click rock or slab tiles to place roads."));
            }
        } break;
        case Action::CityBudget: onCityBudget(); break;
        case Action::CityStatsOverlay: pInterface->toggleCityStatsOverlay(); break;
        case Action::ToggleGameTime: bShowTime = !bShowTime; break;
        case Action::Count: break;
    }
}


bool Game::handlePlacementClick(int xPos, int yPos) {
    if(isPlanningPlacement()) {
        auto* pYard = dynamic_cast<ConstructionYard*>(objectManager.getObject(planningBuilderID));
        const Uint32 planItem = planningItemID;
        if(pYard == nullptr || !canControlHouse(pYard->getOwner()) || !pYard->mayReserveItem(planItem)) {
            setCursorMode(CursorMode_Normal);
            soundPlayer->playSound(Sound_InvalidAction);
            return false;
        }
        if(pYard->checkReservationPlot(planItem, xPos, yPos, pendingReservationFootprints())
           != PlacementReservation::Verdict::Valid) {
            currentGame->addToNewsTicker(fmt::sprintf(_("@DUNE.ENG|134#Cannot place %%s here."), resolveItemName(planItem)));
            soundPlayer->playSound(Sound_InvalidAction);
            return false;
        }
        // Build range and overlap are house-wide, so the plot is valid for every yard of the
        // house; the order goes to the yard with the least work left, so several Construction
        // Yards build in parallel.
        ConstructionYard* pBuilderYard = chooseReservationYard(planItem, pYard);
        pBuilderYard->handleReservePlacementClick(planItem, xPos, yPos);
        pendingReservations.push_back({pBuilderYard->getObjectID(), planItem, xPos, yPos, gameCycleCount});
        soundPlayer->playSound(Sound_PlaceStructure);
        // The planning cursor stays on this building so further copies need one click each;
        // Esc, right-click or clicking its sidebar icon again ends planning.
        return true;
    }

    BuilderBase* pBuilder = nullptr;

    if(selectedList.size() == 1) {
        pBuilder = dynamic_cast<BuilderBase*>(objectManager.getObject(*selectedList.begin()));
    }

    if(!pBuilder) {
        return false;
    }

    int placeItem = pBuilder->getCurrentProducedItem();
    if(!pBuilder->mayPlaceByHand() || placeItem == ItemID_Invalid || !isStructure(placeItem)) {
        setCursorMode(CursorMode_Normal);
        soundPlayer->playSound(Sound_InvalidAction);
        return false;
    }

    Coord structuresize = getStructureSize(placeItem);

    const bool footprintInsideMap =
        structuresize.x > 0 && structuresize.y > 0
        && xPos >= 0 && yPos >= 0
        && xPos + structuresize.x <= currentGameMap->getSizeX()
        && yPos + structuresize.y <= currentGameMap->getSizeY();
    if(!footprintInsideMap) {
        currentGame->addToNewsTicker(fmt::sprintf(_("@DUNE.ENG|134#Cannot place %%s here."), resolveItemName(placeItem)));
        soundPlayer->playSound(Sound_InvalidAction);
        return false;
    }

            if(placeItem == Structure_Slab1) {
            if((currentGameMap->isWithinBuildRange(xPos, yPos, pBuilder->getOwner()))
                && (currentGameMap->okayToPlaceStructure(xPos, yPos, 1, 1, false, pBuilder->getOwner(), true))
                && (currentGameMap->getTile(xPos, yPos)->isConcrete() == false)) {
                getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_PLACE_STRUCTURE,pBuilder->getObjectID(), xPos, yPos));
                //the user has tried to place and has been successful
                soundPlayer->playSound(Sound_PlaceStructure);
                setCursorMode(CursorMode_Normal);
                return true;
        } else {
            //the user has tried to place but clicked on impossible point
            currentGame->addToNewsTicker(_("@DUNE.ENG|135#Cannot place slab here."));
            soundPlayer->playSound(Sound_InvalidAction);    //can't place noise
            return false;
        }
    } else if(placeItem == Structure_Slab4) {
        if( (currentGameMap->isWithinBuildRange(xPos, yPos, pBuilder->getOwner()) || currentGameMap->isWithinBuildRange(xPos+1, yPos, pBuilder->getOwner())
                || currentGameMap->isWithinBuildRange(xPos+1, yPos+1, pBuilder->getOwner()) || currentGameMap->isWithinBuildRange(xPos, yPos+1, pBuilder->getOwner()))
            && ((currentGameMap->okayToPlaceStructure(xPos, yPos, 1, 1, false, pBuilder->getOwner(), true)
                || currentGameMap->okayToPlaceStructure(xPos+1, yPos, 1, 1, false, pBuilder->getOwner(), true)
                || currentGameMap->okayToPlaceStructure(xPos+1, yPos+1, 1, 1, false, pBuilder->getOwner(), true)
                || currentGameMap->okayToPlaceStructure(xPos, yPos+1, 1, 1, false, pBuilder->getOwner(), true)))
            && ((currentGameMap->getTile(xPos, yPos)->isConcrete() == false) || (currentGameMap->getTile(xPos+1, yPos)->isConcrete() == false)
                || (currentGameMap->getTile(xPos, yPos+1)->isConcrete() == false) || (currentGameMap->getTile(xPos+1, yPos+1)->isConcrete() == false)) ) {

            getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_PLACE_STRUCTURE,pBuilder->getObjectID(), xPos, yPos));
            //the user has tried to place and has been successful
            soundPlayer->playSound(Sound_PlaceStructure);
            setCursorMode(CursorMode_Normal);
            return true;
        } else {
            //the user has tried to place but clicked on impossible point
            currentGame->addToNewsTicker(_("@DUNE.ENG|135#Cannot place slab here."));
            soundPlayer->playSound(Sound_InvalidAction);    //can't place noise
            return false;
        }
    } else {
        if(currentGameMap->okayToPlaceStructure(xPos, yPos, structuresize.x, structuresize.y, false, pBuilder->getOwner(), false, placeItem)) {
            getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_PLACE_STRUCTURE,pBuilder->getObjectID(), xPos, yPos));
            //the user has tried to place and has been successful
            soundPlayer->playSound(Sound_PlaceStructure);
            setCursorMode(CursorMode_Normal);
            return true;
        } else {
            //the user has tried to place but clicked on impossible point
            currentGame->addToNewsTicker(fmt::sprintf(_("@DUNE.ENG|134#Cannot place %%s here."), resolveItemName(placeItem)));
            soundPlayer->playSound(Sound_InvalidAction);    //can't place noise

            // is this building area only blocked by units?
            if(currentGameMap->okayToPlaceStructure(xPos, yPos, structuresize.x, structuresize.y, false, pBuilder->getOwner(), true, placeItem)) {
                // then we try to move all units outside the building area

                // generate a independent temporal random number generator as we are in input handling code (and outside game logic code)
                Random tempRandomGen(getGameCycleCount());

                for(int y = yPos; y < yPos + structuresize.y; y++) {
                    for(int x = xPos; x < xPos + structuresize.x; x++) {
                        Tile* pTile = currentGameMap->getTile(x,y);
                        if(pTile->hasANonInfantryGroundObject()) {
                            ObjectBase* pObject = pTile->getNonInfantryGroundObject();
                            if(pObject->isAUnit() && pObject->getOwner() == pBuilder->getOwner()) {
                                UnitBase* pUnit = static_cast<UnitBase*>(pObject);
                                Coord newDestination = currentGameMap->findDeploySpot(pUnit, Coord(xPos, yPos), tempRandomGen, pUnit->getLocation(), structuresize);
                                pUnit->handleMoveClick(newDestination.x, newDestination.y);
                            }
                        } else if(pTile->hasInfantry()) {
                            for(Uint32 objectID : pTile->getInfantryList()) {
                                InfantryBase* pInfantry = dynamic_cast<InfantryBase*>(getObjectManager().getObject(objectID));
                                if((pInfantry != nullptr) && (pInfantry->getOwner() == pBuilder->getOwner())) {
                                    Coord newDestination = currentGameMap->findDeploySpot(pInfantry, Coord(xPos, yPos), tempRandomGen, pInfantry->getLocation(), structuresize);
                                    pInfantry->handleMoveClick(newDestination.x, newDestination.y);
                                }
                            }
                        }
                    }
                }
            }

            return false;
        }
    }
}

ConstructionYard* Game::chooseReservationYard(Uint32 itemID, ConstructionYard* pPreferred) {
    std::vector<PlacementReservation::YardLoad> candidates;
    for(StructureBase* pStructure : structureList) {
        auto* pYard = dynamic_cast<ConstructionYard*>(pStructure);
        if(pYard == nullptr || !canControlHouse(pYard->getOwner()) || !pYard->mayReserveItem(itemID)) continue;
        long long remaining = -pYard->getProductionProgress().lround();
        for(const ProductionQueueItem& entry : pYard->getProductionQueue()) remaining += entry.price;
        // Orders already sent but not yet executed count against their yard too.
        for(const PendingReservation& pending : pendingReservations) {
            if(pending.builderID != pYard->getObjectID()) continue;
            for(const BuildItem& item : pYard->getBuildList())
                if(item.itemID == pending.itemID) { remaining += item.price; break; }
        }
        candidates.push_back({pYard->getObjectID(), remaining});
    }
    const Uint32 chosenID = PlacementReservation::chooseYard(candidates, pPreferred->getObjectID());
    auto* pChosen = dynamic_cast<ConstructionYard*>(objectManager.getObject(chosenID));
    return pChosen != nullptr ? pChosen : pPreferred;
}


bool Game::handleSelectedObjectsHealClick(int xPos, int yPos) {
    UnitBase* pResponder = nullptr;
    for(Uint32 objectID : selectedList) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject != nullptr && pObject->isAUnit() && canControlHouse(pObject->getOwner())
                && pObject->isRespondable() && pObject->canHeal()) {
            pResponder = static_cast<UnitBase*>(pObject);
            pResponder->handleHealClick(xPos, yPos);
        }
    }

    setCursorMode(CursorMode_Normal);
    if(pResponder != nullptr) {
        pResponder->playConfirmSound();
        return true;
    }
    return false;
}

bool Game::handleSelectedObjectsAttackClick(int xPos, int yPos) {
    // Attack cursor (docs/rts-controls.md): an object is attacked, the ground is attack-moved
    // to, and Ctrl on the ground keeps the old forced fire at that position. Shift queues.
    // A spice bloom the player has seen is a target, not ground: as in Dune Legacy the units
    // fire at it from range to set it off. An attack-move would drive them onto it.
    const SDL_Keymod mod = SDL_GetModState();
    const bool queued = (mod & KMOD_SHIFT) != 0;
    const Tile* pTile = currentGameMap->tileExists(xPos, yPos) ? currentGameMap->getTile(xPos, yPos) : nullptr;
    const ObjectBase* pClicked = (pTile != nullptr && pTile->hasAnObject()) ? pTile->getObject() : nullptr;
    const bool bloom = pLocalHouse && pClicked == nullptr && pTile != nullptr && pTile->isSpiceBloom()
        && pTile->isExploredByTeam(pLocalHouse->getTeamID());
    const bool concreteSlab = pClicked == nullptr && pTile != nullptr && pTile->isConcrete();
    const bool fireAtGround = (mod & KMOD_CTRL) != 0 || bloom || concreteSlab
        || ModManager::instance().isMegaDriveContentActive();
    UnitBase* pResponder = nullptr;
    std::vector<UnitBase*> attackMovers;
    for(Uint32 objectID : selectedList) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        House* pOwner = pObject->getOwner();
        if(pObject->isAUnit() && canControlHouse(pOwner) && pObject->isRespondable()) {
            auto* pUnit = static_cast<UnitBase*>(pObject);
            if(bloom && !pUnit->fightsOnAttackMove()) {
                // Workers, transports and Saboteurs cannot shoot it; they would only walk onto it.
                continue;
            } else if(pClicked != nullptr && queued) {
                cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_QUEUEORDER, objectID,
                    static_cast<Uint32>(UnitOrderType::AttackObject), pClicked->getObjectID(), 0));
                pResponder = pUnit;
            } else if(pClicked != nullptr || fireAtGround) {
                pUnit->handleAttackClick(xPos,yPos);
                pResponder = pUnit;
            } else {
                attackMovers.push_back(pUnit);
            }
        } else if(auto* pTurret = dynamic_cast<TurretBase*>(pObject);
                  pTurret != nullptr && canControlHouse(pOwner) && pClicked != nullptr) {
            pTurret->handleActionCommand(xPos, yPos);
        } else if(pObject->getItemID() == Structure_Palace && canControlHouse(pOwner)) {
            Palace* pPalace = static_cast<Palace*>(pObject);
            if(pPalace->isSpecialWeaponReady() && pPalace->usesTargetedSpecialWeapon()) {
                pPalace->handleDeathhandClick(xPos, yPos);
            }
        }
    }
    if(UnitBase* pMover = issuePositionOrder(PositionOrder::AttackMove, attackMovers, Coord(xPos, yPos), queued)) {
        pResponder = pMover;
    }

    // Holding Shift keeps the cursor for the next queued point.
    if(!queued) setCursorMode(CursorMode_Normal);
    if(pResponder) {
        pResponder->playConfirmSound();
        return true;
    } else {
        return false;
    }
}

bool Game::handleSelectedObjectsMoveClick(int xPos, int yPos) {
    if(SDL_GetModState() & KMOD_SHIFT) {
        // Shift: queue a waypoint and keep the Move cursor for the next one.
        UnitBase* pQueued = issuePositionOrder(PositionOrder::Move, selectedOrderableUnits(), Coord(xPos, yPos), true);
        if(pQueued != nullptr) pQueued->playConfirmSound();
        return pQueued != nullptr;
    }

    UnitBase* pResponder = nullptr;

    // Two or more ground units move as one formation; the rest keep the plain move.
    const std::set<Uint32> inFormation = issueSelectedFormationMove(xPos, yPos, false);
    for(Uint32 objectID : selectedList) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject->isAUnit() && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
            pResponder = static_cast<UnitBase*>(pObject);
            if(!inFormation.count(objectID)) pResponder->handleMoveClick(xPos,yPos);
        }
    }

    setCursorMode(CursorMode_Normal);
    if(pResponder) {
        pResponder->playConfirmSound();
        return true;
    } else {
        return false;
    }
}

/**
    New method for transporting units quickly using carryalls
**/
bool Game::handleSelectedObjectsRequestCarryallDropClick(int xPos, int yPos) {

    UnitBase* pResponder = nullptr;

    /*
        If manual carryall mode isn't enabled then turn this off...
    */
    if(!getGameInitSettings().getGameOptions().manualCarryallDrops) {
        setCursorMode(CursorMode_Normal);
        return false;
    }

    for(Uint32 objectID : selectedList) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject->isAGroundUnit() && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
            pResponder = static_cast<UnitBase*>(pObject);
            pResponder->handleRequestCarryallDropClick(xPos,yPos);
        }
    }

    setCursorMode(CursorMode_Normal);
    if(pResponder) {
        pResponder->playConfirmSound();
        return true;
    } else {
        return false;
    }
}



bool Game::orderSabotage(const StructureBase* building) {
    if(building == nullptr || pLocalHouse == nullptr) return false;
    const bool queued = (SDL_GetModState() & KMOD_SHIFT) != 0;
    Saboteur* responder = nullptr;
    for(const Uint32 objectID : selectedList) {
        auto* saboteur = dynamic_cast<Saboteur*>(objectManager.getObject(objectID));
        if(saboteur == nullptr || !canControlHouse(saboteur->getOwner()) || !saboteur->isRespondable()
           || !saboteur->canAttack(building)) continue;
        responder = saboteur;
        if(queued) {
            cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_QUEUEORDER, objectID,
                static_cast<Uint32>(UnitOrderType::AttackObject), building->getObjectID(), 0));
        } else {
            saboteur->handleCaptureClick(building->getLocation().x, building->getLocation().y);
        }
    }
    if(responder == nullptr) return false;
    if(!queued) setCursorMode(CursorMode_Normal);
    responder->playConfirmSound();
    return true;
}

bool Game::handleSelectedObjectsCaptureClick(int xPos, int yPos) {
    Tile* pTile = currentGameMap->getTile(xPos, yPos);

    if(pTile == nullptr) {
        return false;
    }

    StructureBase* pStructure = dynamic_cast<StructureBase*>(pTile->getGroundObject());
    const bool sabotages = orderSabotage(pStructure);
    if(isCitySimEnabled() && !ZoneStructure::garrisonsEnabled()) return sabotages;
    // Zone Garrisons: the local house's own zones take the capture order too (to occupy them).
    const auto* pZone = dynamic_cast<const ZoneStructure*>(pStructure);
    const bool ownZone = pLocalHouse && pZone != nullptr && ZoneStructure::garrisonsEnabled()
        && pZone->getOwner() == pLocalHouse;
    if(pLocalHouse && (pStructure != nullptr) && (ownZone || ((pStructure->canBeCaptured()) && (pStructure->getOwner()->getTeamID() != pLocalHouse->getTeamID())))) {
        InfantryBase* pResponder = nullptr;
        const bool queued = (SDL_GetModState() & KMOD_SHIFT) != 0;
        bool blockedByGarrison = false;

        for(Uint32 objectID : selectedList) {
            ObjectBase* pObject = objectManager.getObject(objectID);
            if(pObject->isInfantry() && pObject->getItemID() != Unit_Saboteur && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
                if(pZone != nullptr && pZone->heldAgainst(static_cast<const UnitBase*>(pObject))) {
                    blockedByGarrison = true;
                    continue;
                }
                pResponder = static_cast<InfantryBase*>(pObject);
                if(queued && pResponder->canCaptureStructures()) {
                    cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_QUEUEORDER, objectID,
                        static_cast<Uint32>(UnitOrderType::Capture), pStructure->getObjectID(), 0));
                } else {
                    pResponder->handleCaptureClick(xPos,yPos);
                }
            }
        }

        if(pResponder) {
            if(!queued) setCursorMode(CursorMode_Normal);
            if(!sabotages) pResponder->playConfirmSound();
            return true;
        } else {
            if(blockedByGarrison) {
                addToNewsTicker(_("Attack the enemy garrison before capturing this zone."));
                soundPlayer->playSound(Sound_InvalidAction);
            }
            return sabotages;
        }
    }

    return sabotages;
}

CursorAppearance::Action Game::orderCursorAction(int mode, int x, int y) const {
    using Action = CursorAppearance::Action;
    const Action symbol = Action::Capture;
    if(pLocalHouse == nullptr || currentGameMap == nullptr || !currentGameMap->tileExists(x, y)) return Action::Pointer;
    const auto* structure = dynamic_cast<const StructureBase*>(currentGameMap->getTile(x, y)->getGroundObject());
    if(structure == nullptr) return Action::Pointer;
    if(mode == CursorMode_Capture && std::any_of(selectedList.begin(), selectedList.end(), [&](Uint32 objectID) {
           const auto* saboteur = dynamic_cast<const Saboteur*>(objectManager.getObject(objectID));
           return saboteur != nullptr && canControlHouse(saboteur->getOwner()) && saboteur->canAttack(structure);
       })) return symbol;
    if(mode == CursorMode_Capture && isCitySimEnabled() && !ZoneStructure::garrisonsEnabled()) return Action::Pointer;
    const bool enemy = structure->getOwner()->getTeamID() != pLocalHouse->getTeamID();
    const auto* zone = dynamic_cast<const ZoneStructure*>(structure);
    if(zone != nullptr && ZoneStructure::garrisonsEnabled()) {
        // Own friendly crews can be reinforced; a foreign-held takeover remains refused.
        if(zone->isGarrisoned()) {
            bool eligibleCapturer = false;
            for(Uint32 objectID : selectedList) {
                const auto* unit = dynamic_cast<const InfantryBase*>(objectManager.getObject(objectID));
                if(unit != nullptr && canControlHouse(unit->getOwner()) && unit->isRespondable()
                        && !zone->heldAgainst(unit)) {
                    eligibleCapturer = true;
                    break;
                }
            }
            if(!eligibleCapturer) return Action::Pointer;
        }
        if(zone->getOwner() == pLocalHouse || enemy) return symbol;
        return Action::Pointer;
    }
    if(mode == CursorMode_Capture && enemy && structure->canBeCaptured()) return symbol;
    return Action::Pointer;
}

CursorAppearance::Action Game::getOrderCursorAction() const {
    if(!screenborder || !screenborder->isScreenCoordInsideMap(drawnMouseX, drawnMouseY))
        return CursorAppearance::Action::Pointer;
    return orderCursorAction(currentCursorMode, screenborder->screen2MapX(drawnMouseX), screenborder->screen2MapY(drawnMouseY));
}

void Game::handleCityZonePlacementClick(int xPos, int yPos) {
    Tile* pTile = currentGameMap->getTile(xPos, yPos);

    if(pTile == nullptr) {
        return;
    }

    if (!pTile->isRock() && pTile->getType() != Terrain_Slab) {
        soundPlayer->playSound(Sound_InvalidAction);
        return;
    }

    if (pTile->hasANonInfantryGroundObject()) {
        soundPlayer->playSound(Sound_InvalidAction);
        return;
    }

    cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_CITY_PLACE_ZONE,
                                   static_cast<uint32_t>(xPos),
                                   static_cast<uint32_t>(yPos),
                                   static_cast<uint32_t>(selectedZoneType_)));

    soundPlayer->playSound(Sound_PlaceStructure);
}

void Game::handleCityRoadPlacementClick(int xPos, int yPos) {
    Tile* pTile = currentGameMap->getTile(xPos, yPos);

    if(pTile == nullptr) {
        return;
    }

    if(pTile->isMountain()) {
        addToNewsTicker(_("Cannot place road on mountain."));
        soundPlayer->playSound(Sound_InvalidAction);
        return;
    }

    if(pTile->hasAStructure()) {
        addToNewsTicker(_("Cannot place road on structure."));
        soundPlayer->playSound(Sound_InvalidAction);
        return;
    }

    if(pTile->isRoad()) {
        soundPlayer->playSound(Sound_InvalidAction);
        return;
    }

    cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_CITY_TOOL,
                                   static_cast<uint32_t>(xPos),
                                   static_cast<uint32_t>(yPos),
                                   static_cast<uint32_t>(DuneCity::CityTool_Road)));

    soundPlayer->playSound(Sound_PlaceStructure);
}

CursorAppearance::Action Game::getHoverCursorAction() const {
    using Action=CursorAppearance::Action;
    if(!pLocalHouse || !screenborder || !pInterface || pInterface->hasChildWindow()
        || chatMode || selectionMode || !screenborder->isScreenCoordInsideMap(drawnMouseX,drawnMouseY))
        return Action::Pointer;
    const int x=screenborder->screen2MapX(drawnMouseX),y=screenborder->screen2MapY(drawnMouseY);
    if(!currentGameMap->tileExists(x,y)) return Action::Pointer;
    for(Uint32 id:selectedList) {
        const auto* unit=dynamic_cast<const UnitBase*>(objectManager.getObject(id));
        if(!unit || !canControlHouse(unit->getOwner()) || !unit->isRespondable()) continue;
        const auto* target=unit->getActionClickTarget(x,y);
        if(settings.general.leftClickOrders && target && canControlHouse(target->getOwner())) continue;
        if(target && target->getOwner()->getTeamID()!=pLocalHouse->getTeamID()) {
            if(unit->canAttack(target)) return Action::Attack;
        } else {
            const auto* structure=dynamic_cast<const StructureBase*>(target);
            if(isHarvesterLikeUnit(unit->getItemID()) && structure && structure->getOwner() == unit->getOwner()
                && structure->acceptsHarvesterDropoff()) return Action::Return;
        }
    }
    // The move symbol is reserved for the explicit Move button / M mode.
    return Action::Pointer;
}

bool Game::handleSelectedObjectsActionClick(int xPos, int yPos) {
    // C&C-style Ctrl+click force-attacks anything under the cursor (friendly/enemy/wall/slab/ground).
    if((SDL_GetModState() & KMOD_CTRL) != 0) {
        for(Uint32 objectID : selectedList) {
            const ObjectBase* pObject = objectManager.getObject(objectID);
            if(pObject != nullptr && canControlHouse(pObject->getOwner()) && pObject->isRespondable()
               && pObject->isAUnit() && pObject->canAttack()) {
                return handleSelectedObjectsAttackClick(xPos, yPos);
            }
        }
    }
    //let unit handle right click on map or target
    // With Shift the click is queued behind each unit's current orders (docs/rts-controls.md).
    const bool queued = (SDL_GetModState() & KMOD_SHIFT) != 0;
    std::vector<UnitBase*> queuedMovers;
    ObjectBase  *pResponder = nullptr;
    // Ground units this click simply moves go as one formation; everything else (attack,
    // follow, aircraft, structures) keeps its own action. A Shift click queues instead, and
    // issuePositionOrder spreads the queued waypoints into formation slots.
    const std::set<Uint32> inFormation = queued ? std::set<Uint32>() : issueSelectedFormationMove(xPos, yPos, true);
    for(Uint32 objectID : selectedList) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
            if(queued && pObject->isAUnit()) {
                auto* pUnit = static_cast<UnitBase*>(pObject);
                if(const ObjectBase* pTarget = pUnit->getActionClickTarget(xPos, yPos)) {
                    const UnitOrderType type = pTarget->getOwner()->getTeamID() != pUnit->getOwner()->getTeamID()
                        ? UnitOrderType::AttackObject : UnitOrderType::MoveToObject;
                    cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_QUEUEORDER, objectID,
                        static_cast<Uint32>(type), pTarget->getObjectID(), 0));
                } else {
                    queuedMovers.push_back(pUnit);
                }
            } else if(!inFormation.count(objectID)) {
                pObject->handleActionClick(xPos, yPos);
            }

            //if this object obey the command
            if((pResponder == nullptr) && pObject->isRespondable())
                pResponder = pObject;
        }
    }
    issuePositionOrder(PositionOrder::Move, queuedMovers, Coord(xPos, yPos), true);

    actionIndicatorObject=NONE_ID;
    if(pResponder) {
        if(const auto* unit=dynamic_cast<const UnitBase*>(pResponder)) {
            if(const auto* target=unit->getActionClickTarget(xPos,yPos)) {
                actionIndicatorObject=target->getObjectID();
                actionIndicatorUntil=SDL_GetTicks()+600;
            }
        }
        pResponder->playConfirmSound();
        return true;
    } else {
        return false;
    }
}

std::vector<UnitBase*> Game::selectedOrderableUnits() const {
    std::vector<UnitBase*> units;
    for(Uint32 objectID : selectedList) {
        ObjectBase* pObject = objectManager.getObject(objectID);
        if(pObject != nullptr && pObject->isAUnit() && canControlHouse(pObject->getOwner()) && pObject->isRespondable()) {
            units.push_back(static_cast<UnitBase*>(pObject));
        }
    }
    return units;
}

bool Game::handleSelectedObjectsPatrolClick(int xPos, int yPos) {
    const bool queued = (SDL_GetModState() & KMOD_SHIFT) != 0;
    UnitBase* pResponder = issuePositionOrder(PositionOrder::Patrol, selectedOrderableUnits(), Coord(xPos, yPos), queued);
    // Holding Shift keeps the cursor so further patrol points can be added.
    if(!queued) setCursorMode(CursorMode_Normal);
    if(pResponder != nullptr) pResponder->playConfirmSound();
    return pResponder != nullptr;
}

UnitBase* Game::issuePositionOrder(PositionOrder kind, const std::vector<UnitBase*>& units, const Coord& target, bool queued) {
    if(pLocalPlayer == nullptr || currentGameMap == nullptr || !currentGameMap->tileExists(target)) {
        return nullptr;
    }
    // With "Move groups in formation" on, every eligible unit gets its own slot of a formation
    // in the chosen shape around the target (docs/formations.md). An attack-move or patrol
    // that replaces the orders hunts in formation: one CMD_UNIT_FORMATION_HUNT per slot with a
    // shared token, so the group keeps its pace until a member meets the enemy. Queued
    // waypoints keep their slots but carry no pace.
    FormationPlanner::Plan plan;
    if(settings.general.formationMoves && units.size() >= static_cast<size_t>(FormationOrders::kMinPlayerGroup)) {
        std::vector<const UnitBase*> members;
        for(const UnitBase* pUnit : units) {
            if(pUnit != nullptr && canControlHouse(pUnit->getOwner()) && pUnit->isRespondable()) members.push_back(pUnit);
        }
        plan = FormationOrders::planGroup(members, target, FormationPlanner::shapeFromId(settings.general.formationShape));
    }
    const bool hunt = plan.formation && !queued && kind != PositionOrder::Move
        && static_cast<int>(plan.slots.size()) >= FormationOrders::kMinPlayerGroup;
    const Uint32 huntParameter = !hunt ? 0 : FormationOrders::packParameter(
        kind == PositionOrder::AttackMove ? FormationOrders::OrderKind::AttackMove : FormationOrders::OrderKind::Patrol,
        FormationPlanner::facingCode(plan.forward), nextFormationToken());
    UnitBase* pResponder = nullptr;
    for(UnitBase* pUnit : units) {
        if(pUnit == nullptr || !canControlHouse(pUnit->getOwner()) || !pUnit->isRespondable()) {
            continue;
        }
        // Per-unit destination: its formation slot, or the clicked tile without one.
        const Coord slot = plan.formation ? plan.slotFor(pUnit->getObjectID()) : Coord::Invalid();
        const Coord destination = slot.isValid() ? slot : target;
        const Uint32 objectID = pUnit->getObjectID();
        const Uint32 x = static_cast<Uint32>(destination.x);
        const Uint32 y = static_cast<Uint32>(destination.y);
        if(hunt && slot.isValid()) {
            cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_FORMATION_HUNT, objectID, x, y, huntParameter));
            pResponder = pUnit;
            continue;
        }
        switch(kind) {
            case PositionOrder::Move: {
                cmdManager.addCommand(queued
                    ? Command(pLocalPlayer->getPlayerID(), CMD_UNIT_QUEUEORDER, objectID, static_cast<Uint32>(UnitOrderType::Move), x, y)
                    : Command(pLocalPlayer->getPlayerID(), CMD_UNIT_MOVE2POS, objectID, x, y, static_cast<Uint32>(true)));
            } break;
            case PositionOrder::AttackMove: {
                cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_ATTACKMOVE, objectID, x, y, static_cast<Uint32>(queued)));
            } break;
            case PositionOrder::Patrol: {
                cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_PATROL, objectID, x, y, static_cast<Uint32>(queued)));
            } break;
        }
        pResponder = pUnit;
    }
    return pResponder;
}

void Game::selectSameUnitTypes(bool wholeMap) {
    std::set<Uint32> types;
    for(Uint32 id:selectedList) {
        const auto* unit=dynamic_cast<const UnitBase*>(objectManager.getObject(id));
        if(unit && canControlHouse(unit->getOwner())) types.insert(unit->getItemID());
    }
    if(types.empty()) return;
    std::set<Uint32> matching;
    for(const auto* unit:unitList) {
        if(canControlHouse(unit->getOwner()) && unit->isRespondable() && unit->isActive()
            && types.count(unit->getItemID())
            && (wholeMap || screenborder->isTileInsideScreen(unit->getLocation())))
            matching.insert(unit->getObjectID());
    }
    unselectAll(selectedList);
    selectedList=std::move(matching);
    selectAll(selectedList);
    selectionChanged();
    currentCursorMode=CursorMode_Normal;
}

void Game::keepOnlyUnitType(int itemID) {
    std::set<Uint32> kept;
    for(Uint32 id:selectedList) {
        const auto* object=objectManager.getObject(id);
        if(object && object->getItemID()==itemID) kept.insert(id);
    }
    if(kept.empty()) return;
    unselectAll(selectedList);
    selectedList=std::move(kept);
    selectAll(selectedList);
    selectionChanged();
    currentCursorMode=CursorMode_Normal;
}

void Game::selectAllCombatUnits() {
    if(pLocalHouse == nullptr || isObserving()) return;
    std::set<Uint32> combat;
    for(const auto* unit:unitList) {
        if(!canControlHouse(unit->getOwner()) || !unit->isRespondable() || !unit->isActive() || !unit->canAttack()
           || isHarvesterLikeUnit(unit->getItemID())) continue;
        switch(unit->getItemID()) {
            case Unit_MCV: case Unit_Carryall: case Unit_ChemicalCarryall: case Unit_Frigate: case Unit_Sandworm:
                continue;
            default:
                combat.insert(unit->getObjectID());
        }
    }
    unselectAll(selectedList);
    selectedList=std::move(combat);
    selectAll(selectedList);
    selectionChanged();
    currentCursorMode=CursorMode_Normal;
}

void Game::drawQueuedOrders() {
    if(pLocalHouse == nullptr || screenborder == nullptr || selectedList.empty()) return;
    SDL_Rect previousClip{};
    const bool clipped=SDL_RenderIsClipEnabled(renderer);
    SDL_RenderGetClipRect(renderer,&previousClip);
    SDL_Rect field=screenborder->getDrawingRect();
    if(clipped)SDL_IntersectRect(&field,&previousClip,&field);
    SDL_RenderSetClipRect(renderer,&field);
    Uint8 r,g,b,a; SDL_GetRenderDrawColor(renderer,&r,&g,&b,&a);
    // Move green, attack and attack-move red, patrol blue.
    auto colorOf=[](UnitOrderType type) -> SDL_Color {
        switch(type) {
            case UnitOrderType::AttackObject: case UnitOrderType::AttackMove: case UnitOrderType::Capture:
                return SDL_Color{235,70,60,255};
            case UnitOrderType::Patrol:
                return SDL_Color{90,150,255,255};
            default:
                return SDL_Color{90,220,90,255};
        }
    };
    int count=0;
    for(Uint32 id:selectedList) {
        const auto* unit=dynamic_cast<const UnitBase*>(objectManager.getObject(id));
        // Only this house's orders and those of explicitly controllable allies.
        if(!unit || !unit->isActive() || (unit->getOwner() != pLocalHouse && !canControlHouse(unit->getOwner()))) continue;
        const UnitOrderQueue& queue=unit->getOrderQueue();
        // A single classic order is already shown by the movement path.
        if(queue.empty() || (queue.size()==1 && queue.front().type!=UnitOrderType::AttackMove
                             && queue.front().type!=UnitOrderType::Patrol)) continue;
        if(++count>64)break;
        Coord previous(screenborder->world2screenX(unit->getRealX().lround()),screenborder->world2screenY(unit->getRealY().lround()));
        Coord firstPatrol=Coord::Invalid(), lastPatrol=Coord::Invalid();
        for(const UnitOrder& order:queue) {
            Coord world=Coord::Invalid();
            if(order.usesPosition()) {
                world=order.pos*TILESIZE+Coord(TILESIZE/2,TILESIZE/2);
            } else if(order.usesTarget()) {
                const ObjectBase* pTarget=objectManager.getObject(order.targetID);
                if(pTarget!=nullptr && pTarget->isVisible(pLocalHouse->getTeamID())) world=pTarget->getCenterPoint();
            }
            if(world.isInvalid()) continue;
            const Coord next(screenborder->world2screenX(world.x),screenborder->world2screenY(world.y));
            const SDL_Color color=colorOf(order.type);
            SDL_SetRenderDrawColor(renderer,0,0,0,255);
            SDL_RenderDrawLine(renderer,previous.x,previous.y+1,next.x,next.y+1);
            SDL_SetRenderDrawColor(renderer,color.r,color.g,color.b,color.a);
            SDL_RenderDrawLine(renderer,previous.x,previous.y,next.x,next.y);
            const SDL_Rect marker{next.x-2,next.y-2,5,5};
            SDL_RenderFillRect(renderer,&marker);
            if(order.type==UnitOrderType::Patrol) {
                if(firstPatrol.isInvalid()) firstPatrol=next;
                lastPatrol=next;
            }
            previous=next;
        }
        if(firstPatrol.isValid() && lastPatrol!=firstPatrol) {
            // Close the patrol loop.
            SDL_SetRenderDrawColor(renderer,90,150,255,160);
            SDL_RenderDrawLine(renderer,lastPatrol.x,lastPatrol.y,firstPatrol.x,firstPatrol.y);
        }
    }
    SDL_SetRenderDrawColor(renderer,r,g,b,a);
    SDL_RenderSetClipRect(renderer,clipped ? &previousClip : nullptr);
}

namespace {
/// One CMD_UNIT_FORMATION_MOVE of order kind 'kind' per slot of 'plan', sharing 'token' and the plan's facing.
std::set<Uint32> sendFormationMoves(CommandManager& commands, Uint8 playerID, const FormationPlanner::Plan& plan,
                                    FormationOrders::OrderKind kind, Uint32 token) {
    std::set<Uint32> ordered;
    const Uint32 parameter = FormationOrders::packParameter(kind, FormationPlanner::facingCode(plan.forward), token);
    for(const FormationPlanner::Slot& slot : plan.slots) {
        commands.addCommand(Command(playerID, CMD_UNIT_FORMATION_MOVE, slot.objectID,
                                    static_cast<Uint32>(slot.tile.x), static_cast<Uint32>(slot.tile.y), parameter));
        ordered.insert(slot.objectID);
    }
    return ordered;
}

/// The unit step of a drawn angle (ANGLETYPE: RIGHT, RIGHTUP, UP, ... anticlockwise from east).
Coord stepOfAngle(int angle) {
    static const Coord steps[NUM_ANGLES] = {Coord(1, 0), Coord(1, -1), Coord(0, -1), Coord(-1, -1),
                                            Coord(-1, 0), Coord(-1, 1), Coord(0, 1), Coord(1, 1)};
    return steps[((angle % NUM_ANGLES) + NUM_ANGLES) % NUM_ANGLES];
}
} // namespace

std::set<Uint32> Game::issueSelectedFormationMove(int xPos, int yPos, bool actionClick) {
    std::set<Uint32> ordered;
    if(!settings.general.formationMoves || pLocalHouse == nullptr || pLocalPlayer == nullptr
       || currentGameMap == nullptr || !currentGameMap->tileExists(xPos, yPos)) {
        return ordered;
    }
    std::vector<const UnitBase*> movers;
    for(Uint32 objectID : selectedList) {
        const auto* unit = dynamic_cast<const UnitBase*>(objectManager.getObject(objectID));
        if(unit == nullptr || !canControlHouse(unit->getOwner()) || !unit->isRespondable()
           || !FormationOrders::eligible(unit)) continue;
        // A right click on something visible attacks or follows it instead of moving.
        if(actionClick && unit->getActionClickTarget(xPos, yPos) != nullptr) continue;
        movers.push_back(unit);
    }
    const FormationPlanner::Plan plan = FormationOrders::planGroup(movers, Coord(xPos, yPos),
        FormationPlanner::shapeFromId(settings.general.formationShape));
    if(!plan.formation || static_cast<int>(plan.slots.size()) < FormationOrders::kMinPlayerGroup) {
        return ordered;
    }
    return sendFormationMoves(cmdManager, pLocalPlayer->getPlayerID(), plan, FormationOrders::OrderKind::Move, nextFormationToken());
}

std::set<Uint32> Game::issueSelectedFormUp() {
    if(pLocalHouse == nullptr || pLocalPlayer == nullptr || currentGameMap == nullptr || isObserving()) return {};
    std::vector<const UnitBase*> members;
    for(Uint32 objectID : selectedList) {
        const auto* unit = dynamic_cast<const UnitBase*>(objectManager.getObject(objectID));
        if(unit != nullptr && canControlHouse(unit->getOwner()) && unit->isRespondable() && FormationOrders::eligible(unit))
            members.push_back(unit);
    }
    if(static_cast<int>(members.size()) < FormationOrders::kMinPlayerGroup) return {};
    const FormationPlanner::Plan plan = FormationOrders::planInPlace(members, formUpFacing(members),
        FormationPlanner::shapeFromId(settings.general.formationShape));
    if(!plan.formation || static_cast<int>(plan.slots.size()) < FormationOrders::kMinPlayerGroup) return {};
    // OrderKind::FormUp: the slots are the members' form-up tiles. A march would gridlock a
    // group re-arranging itself on the spot (members wait for each other's lanes and for
    // marching members that stand still); forming members route round each other instead.
    return sendFormationMoves(cmdManager, pLocalPlayer->getPlayerID(), plan, FormationOrders::OrderKind::FormUp,
                              nextFormationToken());
}

Coord Game::formUpFacing(const std::vector<const UnitBase*>& members) const {
    const Coord none(0, 0);
    // 1. The direction they were last ordered: the formation they march in, else this
    //    player's latest move-type order for each of them.
    Coord ordered = none;
    for(const UnitBase* unit : members) {
        Coord step = FormationPlanner::facingFromCode(unit->getFormationFacing());
        if(step == none) {
            const auto remembered = orderedHeadings.find(unit->getObjectID());
            if(remembered != orderedHeadings.end()) step = remembered->second;
        }
        ordered += step;
    }
    if(FormationPlanner::facing(none, ordered) != none) return FormationPlanner::facing(none, ordered);

    // 2. Towards the nearest enemy ground unit or structure this team can see.
    std::vector<FormationPlanner::Member> planned;
    for(const UnitBase* unit : members) planned.push_back(FormationOrders::memberOf(unit));
    const Coord centroid = FormationPlanner::centroidOf(planned);
    if(centroid.isValid() && pLocalHouse != nullptr) {
        const int team = pLocalHouse->getTeamID();
        const ObjectBase* nearest = nullptr;
        long long nearestDistance = 0;
        auto consider = [&](const ObjectBase* object) {
            if(!object->isActive() || object->getOwner() == nullptr || object->getOwner()->getTeamID() == team
               || !object->isVisible(team)) return;
            const Coord offset = object->getLocation() - centroid;
            const long long distance = static_cast<long long>(offset.x) * offset.x + static_cast<long long>(offset.y) * offset.y;
            if(distance == 0) return;
            if(nearest == nullptr || distance < nearestDistance
               || (distance == nearestDistance && object->getObjectID() < nearest->getObjectID())) {
                nearest = object;
                nearestDistance = distance;
            }
        };
        for(const UnitBase* unit : unitList)
            if(unit->isAGroundUnit() && unit->getItemID() != Unit_Sandworm) consider(unit);
        for(const StructureBase* structure : structureList) consider(structure);
        if(nearest != nullptr) return FormationPlanner::facing(centroid, nearest->getLocation());
    }

    // 3. The way they face on average; 4. north.
    Coord heading = none;
    for(const UnitBase* unit : members) heading += stepOfAngle(unit->getAngle());
    const Coord average = FormationPlanner::facing(none, heading);
    return average != none ? average : Coord(0, -1);
}

void Game::rememberOrderHeading(const Command& command) {
    if(pLocalPlayer == nullptr || pLocalHouse == nullptr || command.getPlayerID() != pLocalPlayer->getPlayerID()) return;
    const std::vector<Uint32> parameter = command.getParameter();
    if(parameter.empty()) return;
    Coord heading(0, 0);
    Coord target = Coord::Invalid();
    switch(command.getCommandID()) {
        case CMD_UNIT_MOVE2POS:
        case CMD_UNIT_ATTACKPOS: {
            if(parameter.size() >= 3) target = Coord(static_cast<int>(parameter[1]), static_cast<int>(parameter[2]));
        } break;
        case CMD_UNIT_ATTACKMOVE:
        case CMD_UNIT_PATROL: {
            // Shift-queued legs do not replace the order the unit is carrying out.
            if(parameter.size() >= 4 && parameter[3] == 0) target = Coord(static_cast<int>(parameter[1]), static_cast<int>(parameter[2]));
        } break;
        case CMD_UNIT_FORMATION_MOVE:
        case CMD_UNIT_FORMATION_HUNT: {
            if(parameter.size() < 4) return;
            // The formation's own facing; the unit's way to its slot for a facing-less one.
            heading = FormationPlanner::facingFromCode(FormationOrders::facingOf(parameter[3]));
            target = Coord(static_cast<int>(parameter[1]), static_cast<int>(parameter[2]));
        } break;
        case CMD_UNIT_MOVE2OBJECT:
        case CMD_UNIT_ATTACKOBJECT: {
            if(parameter.size() < 2) return;
            if(const ObjectBase* pTarget = objectManager.getObject(parameter[1])) target = pTarget->getLocation();
        } break;
        default:
            return;
    }
    const auto* unit = dynamic_cast<const UnitBase*>(objectManager.getObject(parameter[0]));
    if(unit == nullptr || !canControlHouse(unit->getOwner())) return;
    if(heading == Coord(0, 0) && target.isValid()) heading = FormationPlanner::facing(unit->getLocation(), target);
    if(heading == Coord(0, 0)) return;
    // Forget units that are gone once the memory grows: it lives for the whole match.
    if(orderedHeadings.size() >= 1024) {
        for(auto it = orderedHeadings.begin(); it != orderedHeadings.end();)
            it = objectManager.getObject(it->first) == nullptr ? orderedHeadings.erase(it) : std::next(it);
    }
    orderedHeadings[unit->getObjectID()] = heading;
}

Uint32 Game::nextFormationToken() {
    if(gameCycleCount != formationTokenCycle) {
        formationTokenCycle = gameCycleCount;
        formationTokensThisCycle = 0;
    }
    return FormationPlanner::makeToken(gameCycleCount, formationTokensThisCycle++);
}


void Game::drawCityOverlay(int x1, int y1, int x2, int y2) {
    if (!citySimulation_ || currentCityOverlay_ == DuneCity::CityOverlayMode::None) {
        return;
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    auto drawOverlayBlock = [&](int tileX, int tileY, int blockSize, uint8_t value, 
                                 uint8_t r1, uint8_t g1, uint8_t b1, 
                                 uint8_t r2, uint8_t g2, uint8_t b2) {
        float normalized = value / 255.0f;
        uint8_t r = static_cast<uint8_t>(r1 + (r2 - r1) * normalized);
        uint8_t g = static_cast<uint8_t>(g1 + (g2 - g1) * normalized);
        uint8_t b = static_cast<uint8_t>(b1 + (b2 - b1) * normalized);
        uint8_t a = 120;

        int zoomed_tilesize = world2zoomedWorld(TILESIZE);
        int blockPixels = blockSize * zoomed_tilesize;

        SDL_Rect overlayRect = {
            screenborder->world2screenX(tileX * TILESIZE),
            screenborder->world2screenY(tileY * TILESIZE),
            blockPixels,
            blockPixels
        };

        SDL_SetRenderDrawColor(renderer, r, g, b, a);
        SDL_RenderFillRect(renderer, &overlayRect);
    };


    switch (currentCityOverlay_) {
        case DuneCity::CityOverlayMode::PowerGrid: {
            // Zones use their owning house's live growth predicate. A neutral observer's
            // roads read the grid instead of borrowing another faction's power.
            const bool housePower = pLocalHouse && pLocalHouse->hasPower();
            constexpr uint8_t level = 200;
            int rOn = 0, gOn = 255, bOn = 0;     // green = powered
            int rOff = 255, gOff = 0, bOff = 0;  // red   = no power
            const auto& powerMap = citySimulation_->getPowerGridMap();
            int blockSize = powerMap.getBlockSize();
            for (int x = x1; x < x2; x += blockSize) {
                for (int y = y1; y < y2; y += blockSize) {
                    if (!currentGameMap->tileExists(x, y)) continue;
                    Tile* t = currentGameMap->getTile(x, y);
                    if (t->hasCityZone() || t->isRoad()) {
                        const auto* zone = dynamic_cast<const ZoneStructure*>(t->getNonInfantryGroundObject());
                        const bool powered = zone ? zone->hasCityPower()
                            : (pLocalHouse ? housePower : powerMap.worldGet(x, y) != 0);
                        if (powered)
                            drawOverlayBlock(x, y, blockSize, level, rOn, gOn, bOn, rOn, gOn, bOn);
                        else
                            drawOverlayBlock(x, y, blockSize, level, rOff, gOff, bOff, rOff, gOff, bOff);
                    }
                }
            }
        } break;

        case DuneCity::CityOverlayMode::TrafficDensity: {
            const auto& trafficMap = citySimulation_->getTrafficDensityMap();
            int blockSize = trafficMap.getBlockSize();
            for (int x = x1; x < x2; x += blockSize) {
                for (int y = y1; y < y2; y += blockSize) {
                    uint8_t traffic = trafficMap.worldGet(x, y);
                    if (traffic > 0) {
                        drawOverlayBlock(x, y, blockSize, traffic, 0, 255, 0, 255, 0, 0);
                    }
                }
            }
        } break;

        case DuneCity::CityOverlayMode::Pollution: {
            const auto& pollutionMap = citySimulation_->getPollutionDensityMap();
            int blockSize = pollutionMap.getBlockSize();
            for (int x = x1; x < x2; x += blockSize) {
                for (int y = y1; y < y2; y += blockSize) {
                    uint8_t pollution = pollutionMap.worldGet(x, y);
                    if (pollution > 0) {
                        drawOverlayBlock(x, y, blockSize, pollution, 0, 255, 0, 150, 0, 200);
                    }
                }
            }
        } break;

        case DuneCity::CityOverlayMode::LandValue: {
            const auto& landValueMap = citySimulation_->getLandValueMap();
            int blockSize = landValueMap.getBlockSize();
            for (int x = x1; x < x2; x += blockSize) {
                for (int y = y1; y < y2; y += blockSize) {
                    uint8_t landValue = landValueMap.worldGet(x, y);
                    if (landValue > 0) {
                        drawOverlayBlock(x, y, blockSize, landValue, 255, 0, 0, 0, 255, 0);
                    }
                }
            }
        } break;

        case DuneCity::CityOverlayMode::CrimeRate: {
            const auto& crimeMap = citySimulation_->getCrimeRateMap();
            int blockSize = crimeMap.getBlockSize();
            for (int x = x1; x < x2; x += blockSize) {
                for (int y = y1; y < y2; y += blockSize) {
                    const int crime = crimeMap.worldGet(x, y);
                    if (crime > 0) {
                        // Crime is warm-coloured throughout its range: orange
                        // at low levels and a deep red at high levels. Green
                        // reads as safe and made this overlay misleading.
                        drawOverlayBlock(x, y, blockSize, static_cast<uint8_t>(std::min(255, crime)),
                                         255, 160, 0, 128, 0, 0);
                    }
                }
            }
        } break;

        case DuneCity::CityOverlayMode::Population: {
            const auto& popMap = citySimulation_->getPopulationDensityMap();
            int blockSize = popMap.getBlockSize();
            for (int x = x1; x < x2; x += blockSize) {
                for (int y = y1; y < y2; y += blockSize) {
                    uint8_t pop = popMap.worldGet(x, y);
                    if (pop > 0) {
                        drawOverlayBlock(x, y, blockSize, pop, 50, 50, 50, 255, 255, 255);
                    }
                }
            }
        } break;

        case DuneCity::CityOverlayMode::WindTrapRadius: {
            // Draw circles around Wind Traps showing their power radius
            // Wind Trap power radius: typically 12-15 tiles (from Micropolis)
            constexpr int WINDTRAP_POWER_RADIUS = 12;

            for (const auto* pStructure : structureList) {
                if (pStructure->getItemID() == Structure_WindTrap) {
                    int wx = pStructure->getX();
                    int wy = pStructure->getY();

                    // Draw radius as a filled circle with transparency
                    for (int dx = -WINDTRAP_POWER_RADIUS; dx <= WINDTRAP_POWER_RADIUS; dx++) {
                        for (int dy = -WINDTRAP_POWER_RADIUS; dy <= WINDTRAP_POWER_RADIUS; dy++) {
                            int tx = wx + dx;
                            int ty = wy + dy;

                            if (!currentGameMap->tileExists(tx, ty)) continue;

                            // Check if within circular radius (center is 2x2, so adjust)
                            int distSq = dx*dx + dy*dy;
                            if (distSq <= WINDTRAP_POWER_RADIUS * WINDTRAP_POWER_RADIUS) {
                                // Draw at full opacity at edge, fading toward center
                                int alpha = 50 + (distSq * 150) / (WINDTRAP_POWER_RADIUS * WINDTRAP_POWER_RADIUS);
                                alpha = std::min(200, alpha);

                                // Draw as single tiles in the overlay
                                drawOverlayBlock(tx, ty, 1, 255, 0, 150, 255, 0, 255, alpha);
                            }
                        }
                    }
                }
            }
        } break;
        default:
            break;
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

void Game::drawCityRoads(int x1, int y1, int x2, int y2) {
    if (!citySimulation_) {
        return;
    }

    // The proper road atlas (ObjPic_CityRoad) is rendered in Tile::blitGround
    // with auto-tiled sprites and white center markings. This placeholder
    // brown-rectangle overlay is only needed when the atlas failed to load.
    SDL_Texture* roadAtlas = pGFXManager->getZoomedObjPic(ObjPic_CityRoad, currentZoomlevel);
    if (roadAtlas) {
        return;  // atlas handles rendering; skip brown overlay
    }

    const int zoomedTileSize = world2zoomedWorld(TILESIZE);
    const int centerInset = std::max(2, zoomedTileSize / 3);
    const int laneHalfWidth = std::max(1, zoomedTileSize / 10);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    auto drawRoadStub = [&](int tileX, int tileY, int dx, int dy) {
        SDL_Rect stubRect{};
        const int centerX = screenborder->world2screenX(tileX * TILESIZE) + zoomedTileSize / 2;
        const int centerY = screenborder->world2screenY(tileY * TILESIZE) + zoomedTileSize / 2;

        if (dx != 0) {
            stubRect.y = centerY - laneHalfWidth;
            stubRect.h = laneHalfWidth * 2;
            if (dx < 0) {
                stubRect.x = centerX - centerInset;
                stubRect.w = centerInset;
            } else {
                stubRect.x = centerX;
                stubRect.w = centerInset;
            }
        } else {
            stubRect.x = centerX - laneHalfWidth;
            stubRect.w = laneHalfWidth * 2;
            if (dy < 0) {
                stubRect.y = centerY - centerInset;
                stubRect.h = centerInset;
            } else {
                stubRect.y = centerY;
                stubRect.h = centerInset;
            }
        }

        SDL_RenderFillRect(renderer, &stubRect);
    };

    currentGameMap->for_each(x1, y1, x2, y2, [&](Tile& tile) {
        if (!tile.isRoad() || tile.hasCityZone()) {
            return;
        }

        if (!debug && !isObserving() && !tile.isExploredByTeam(pLocalHouse->getTeamID())) {
            return;
        }

        const int tileX = tile.getLocation().x;
        const int tileY = tile.getLocation().y;
        const int screenX = screenborder->world2screenX(tileX * TILESIZE);
        const int screenY = screenborder->world2screenY(tileY * TILESIZE);

        SDL_SetRenderDrawColor(renderer, 120, 92, 56, 210);
        SDL_Rect centerRect = {
            screenX + centerInset,
            screenY + centerInset,
            zoomedTileSize - 2 * centerInset,
            zoomedTileSize - 2 * centerInset
        };
        SDL_RenderFillRect(renderer, &centerRect);

        SDL_SetRenderDrawColor(renderer, 196, 168, 120, 210);
        if (currentGameMap->tileExists(tileX, tileY - 1) && currentGameMap->getTile(tileX, tileY - 1)->isRoad()) {
            drawRoadStub(tileX, tileY, 0, -1);
        }
        if (currentGameMap->tileExists(tileX + 1, tileY) && currentGameMap->getTile(tileX + 1, tileY)->isRoad()) {
            drawRoadStub(tileX, tileY, 1, 0);
        }
        if (currentGameMap->tileExists(tileX, tileY + 1) && currentGameMap->getTile(tileX, tileY + 1)->isRoad()) {
            drawRoadStub(tileX, tileY, 0, 1);
        }
        if (currentGameMap->tileExists(tileX - 1, tileY) && currentGameMap->getTile(tileX - 1, tileY)->isRoad()) {
            drawRoadStub(tileX, tileY, -1, 0);
        }

        if (!hasVisibleRoadNeighbor(tileX, tileY)) {
            SDL_SetRenderDrawColor(renderer, 196, 168, 120, 210);
            SDL_Rect fallbackRect = {
                screenX + zoomedTileSize / 2 - laneHalfWidth,
                screenY + centerInset,
                laneHalfWidth * 2,
                zoomedTileSize - 2 * centerInset
            };
            SDL_RenderFillRect(renderer, &fallbackRect);
        }
    });

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

void Game::drawCityPlacementHint() {
    if (currentCursorMode != CursorMode_CityRoad) {
        return;
    }

    const std::string roadKey = Hotkeys::displayName(settings.hotkeys.effective(Hotkeys::Action::CityRoadTool, settings.general.wasdCamera));
    const std::string hint = _(DuneCity::getRoadPlacementModeLabel())
        + (roadKey.empty() ? std::string("\n") : "\n" + roadKey + _(" toggle · ")) + _("Click to place · Esc cancels");
    sdl2::texture_ptr hintTexture = pFontManager->createTextureWithMultilineText(hint, COLOR_WHITE, 12, true);
    if (!hintTexture) {
        return;
    }

    int texW = 0;
    int texH = 0;
    SDL_QueryTexture(hintTexture.get(), nullptr, nullptr, &texW, &texH);

    const int hintX = 20;
    const int hintY = std::max(90, topBarPos.h + 18);
    SDL_Rect bgRect = {hintX - 6, hintY - 6, texW + 12, texH + 12};

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 180);
    SDL_RenderFillRect(renderer, &bgRect);
    SDL_SetRenderDrawColor(renderer, 196, 168, 120, 220);
    SDL_RenderDrawRect(renderer, &bgRect);

    SDL_Rect textRect = {hintX, hintY, texW, texH};
    SDL_RenderCopy(renderer, hintTexture.get(), nullptr, &textRect);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}


void Game::takeScreenshot() const {
    std::string filename;
    if(saveScreenshot(renderer,filename)) {
        currentGame->addToNewsTicker(_("Screenshot saved") + ": '" + filename + "'");
    } else {
        SDL_Log("Screenshot failed: %s",SDL_GetError());
        currentGame->addToNewsTicker(_("Could not save screenshot"));
    }
}

void Game::triggerFireDisaster() {
    if(pInterface != nullptr) {
        pInterface->addDisasterNotification(DisasterType::Fire, _("Fire! Extinguish immediately!"), 8, 3);
    }
}

void Game::triggerSandstormDisaster() {
    if(pInterface != nullptr) {
        pInterface->addDisasterNotification(DisasterType::Sandstorm, _("Sandstorm approaching!"), 12, 5);
    }
}

void Game::triggerSandwormDisaster() {
    if(pInterface != nullptr) {
        pInterface->addDisasterNotification(DisasterType::Sandworm, _("Sandworm spotted!"), 6, 2);
    }
}

void Game::selectNextStructureOfType(const std::set<Uint32>& itemIDs) {
    bool bSelectNext = true;

    if(selectedList.size() == 1) {
        ObjectBase* pObject = getObjectManager().getObject(*selectedList.begin());
        if((pObject != nullptr) && (itemIDs.count(pObject->getItemID()) == 1)) {
            bSelectNext = false;
        }
    }

    StructureBase* pStructure2Select = nullptr;

    for(StructureBase* pStructure : structureList) {
        if(bSelectNext) {
            if(itemIDs.count(pStructure->getItemID()) == 1 && canControlHouse(pStructure->getOwner())) {
                pStructure2Select = pStructure;
                break;
            }
        } else {
            if(selectedList.size() == 1 && pStructure->isSelected()) {
                bSelectNext = true;
            }
        }
    }

    if(pStructure2Select == nullptr) {
        // start over at the beginning
        for(StructureBase* pStructure : structureList) {
            if(itemIDs.count(pStructure->getItemID()) == 1 && canControlHouse(pStructure->getOwner()) && !pStructure->isSelected()) {
                pStructure2Select = pStructure;
                break;
            }
        }
    }

    if(pStructure2Select != nullptr) {
        unselectAll(selectedList);
        selectedList.clear();

        pStructure2Select->setSelected(true);
        selectedList.insert(pStructure2Select->getObjectID());
        currentGame->selectionChanged();

        // we center around the newly selected construction yard
        screenborder->setNewScreenCenter(pStructure2Select->getLocation()*TILESIZE);
    }
}

int Game::getGameSpeed() const {
    if(isNetworkGameType(gameType)) {
        return gameInitSettings.getGameOptions().gameSpeed;
    } else {
        return settings.gameOptions.gameSpeed;
    }
}

bool Game::canChangeGameSettings() const {
    return !bReplay && !isSpectating() && (!pNetworkManager || pNetworkManager->isServer());
}

bool Game::requestGameSpeed(int speed) {
    if (!canChangeGameSettings() || speed < GAMESPEED_MIN || speed > GAMESPEED_MAX) return false;
    if (isNetworkGameType(gameType)) {
        gameInitSettings.setGameSpeed(speed);
        ++matchControl.revision;
        publishMatchControl();
    }
    settings.gameOptions.gameSpeed = speed;
    INIFile config(getConfigFilepath());
    config.setIntValue("Game Options", "Game Speed", speed);
    config.saveChangesTo(getConfigFilepath());
    WebRuntime::syncPersistentFiles();
    addToNewsTicker(fmt::sprintf(_("Game speed") + ": %d", speed));
    return true;
}

bool Game::canToggleMatchPause() const {
    return !bReplay && !finished && !isSpectating() && pLocalPlayer
        && dynamic_cast<const HumanPlayer*>(pLocalPlayer)
        && (!pNetworkManager || !pNetworkManager->lateJoinPaused());
}

void Game::toggleMatchPause() {
    if (!canToggleMatchPause() || (pauseRequestPending && !isGamePaused())) return;
    if (!pNetworkManager) {
        if (bPause) resumeGame(); else pauseGame("pause_button");
        return;
    }
    if (matchControl.pausedAt(gameCycleCount)) {
        if (pNetworkManager->isServer()) handleMatchResumeRequest(localPlayerName, matchControl.pauseCycle);
        else pNetworkManager->requestMatchResume(matchControl.pauseCycle);
    } else {
        pauseRequestPending = true;
        cmdManager.addCommand(Command(pLocalPlayer->getPlayerID(), CMD_MATCH_PAUSE, gameCycleCount));
    }
}

void Game::executeMatchPause(Uint8 issuer, Uint32 requestCycle) {
    const auto* player = dynamic_cast<const HumanPlayer*>(getPlayerByID(issuer));
    // A replay preserves world commands, not the original players' waiting time.
    if (bReplay || !pNetworkManager || !player || !player->getHouse() || finished) return;
    if (player->getPlayername() == localPlayerName) pauseRequestPending = false;
    // Coalesce overlapping button presses, including ones still queued when the
    // first pause is resumed. A new press at the resumed boundary remains valid.
    const bool fromMenu = menuPause && player->getPlayername() == localPlayerName
        && requestCycle == menuPause->requestCycle;
    if (requestCycle > gameCycleCount || requestCycle < matchControl.pauseCycle) {
        if(fromMenu) menuPause.reset();
        return;
    }
    matchControl.pauseAfter(gameCycleCount + 1);
    if(fromMenu) menuPause->pauseCycle = matchControl.pauseCycle;
    if (pNetworkManager->isServer()) { ++matchControl.revision; publishMatchControl(); }
    addToNewsTicker(player->getPlayername() + _(" paused the game"));
    if(fromMenu && menuPause->closed) {
        const auto cycle = menuPause->pauseCycle;
        menuPause.reset();
        handleMatchResumeRequest(localPlayerName, cycle);
    }
}

void Game::handleMatchControl(Uint32 revision, Uint32 speed, Uint32 pause, Uint32 resumed) {
    if (!pNetworkManager || pNetworkManager->isServer() || speed < GAMESPEED_MIN || speed > GAMESPEED_MAX) return;
    const bool wasPaused = matchControl.pausedAt(gameCycleCount);
    const int previousSpeed = getGameSpeed();
    if (!matchControl.receive(revision, pause, resumed)) return;
    gameInitSettings.setGameSpeed(int(speed));
    if (previousSpeed != int(speed)) addToNewsTicker(fmt::sprintf(_("Game speed") + ": %d", speed));
    if (wasPaused && !matchControl.pausedAt(gameCycleCount)) addToNewsTicker(_("Game resumed"));
}

void Game::handleMatchResumeRequest(const std::string& name, Uint32 pause) {
    if (!pNetworkManager || !pNetworkManager->isServer() || finished) return;
    const auto* player = dynamic_cast<const HumanPlayer*>(getPlayerByName(name));
    if (!player || !player->getHouse() || pNetworkManager->isSpectator(name)) return;
    if (matchControl.resume(pause)) {
        ++matchControl.revision;
        addToNewsTicker(player->getPlayername() + _(" resumed the game"));
    }
    publishMatchControl();
}

void Game::publishMatchControl() {
    if (!pNetworkManager || !pNetworkManager->isServer()) return;
    pNetworkManager->sendMatchControl(matchControl.revision, getGameSpeed(),
        matchControl.pauseCycle, matchControl.resumedPauseCycle);
    lastMatchControlBroadcast = SDL_GetTicks();
}

bool Game::handleNetworkUpdates() {
    if(pNetworkManager == nullptr) {
        return false;
    }

    pNetworkManager->update();
    // Runs while paused as well: keep late joiners and slow peers up to date.
    if (pNetworkManager->isServer() && SDL_GetTicks()-lastMatchControlBroadcast >= 1000) publishMatchControl();
    if(auto* direct=pNetworkManager->getDirectTransport(); direct && pNetworkManager->isServer()) {
        for(const auto& request : direct->joinRequests()) {
            if(request.spectator) {
                if(!pNetworkManager->lateJoinPaused() && !direct->joinDecisionPending()
                   && !direct->manageJoin("approve_spectator",request.id)) direct->manageJoin("abort",request.id);
                continue;
            }
        }
    }
    if(auto* direct=pNetworkManager->getDirectTransport(); direct && isSpectating()) {
        const auto& state=direct->playRequestState();
        if(state!=lastPlayRequestState) {
            lastPlayRequestState=state;
            if(state == "pending") addToNewsTicker(_("Request sent. You can keep spectating while the host chooses."));
            else if(state == "declined") addToNewsTicker(_("The host declined your request. You can keep spectating."));
            else if(state == "cancelled") addToNewsTicker(_("Request to play cancelled. You are still spectating."));
            else if(state == "error") addToNewsTicker(_("Could not send the request to play. Please try again."));
        }
    }
    if(!pNetworkManager->lateJoinStatus().empty() && lastJoinStatus!=pNetworkManager->lateJoinStatus()) {
        lastJoinStatus=pNetworkManager->lateJoinStatus(); addToNewsTicker(lastJoinStatus);
    }
    if(pNetworkManager->lateJoinReady()) {
        // Close menus before the checkpoint replaces this Game, while callbacks can
        // still access the live game and its houses.
        if(pInGameMenu) { pInGameMenu.reset(); bMenu=false; }
        bQuitGame=true; return true;
    }
    if(pNetworkManager->lateJoinPaused()) {
        // A fresh checkpoint the host left in the middle of will never be complete.
        if(observerHostLeft) { endObservationWithoutHost(); return true; }
        startWaitingForOtherPlayersTime=0; pWaitingForOtherPlayers.reset();
        // During a checkpoint transfer, doInput() only accepts progress-window events.
        // Replace any open menu so the visible controls remain usable.
        if(!dynamic_cast<JoinProgressWindow*>(pInGameMenu.get())) {
            pInGameMenu.reset();
            pInGameMenu=std::make_unique<JoinProgressWindow>(); bMenu=true;
        }
        if(auto* progress=dynamic_cast<JoinProgressWindow*>(pInGameMenu.get())) progress->refresh();
        return true;
    }
    if(dynamic_cast<JoinProgressWindow*>(pInGameMenu.get())) { pInGameMenu.reset(); bMenu=false; }

    if(pNetworkManager->isServer()) prepareObserverStreams();
    if(isSpectating()) {
        if(pNetworkManager->observerResyncWaiting()) {
            if(observerHostLeft) endObservationWithoutHost();
            return true;
        }
        if(observerCyclePrepared) return false;
        std::string bytes;
        if(!pNetworkManager->takeObserverCycle(gameCycleCount,bytes)) {
            if(observerHostLeft) endObservationWithoutHost();
            return true;
        }
        try {
            IMemoryStream frame(bytes.data(),bytes.size());
            const auto budget=frame.readUint32(); const auto fingerprint=frame.readString();
            if(!fingerprint.empty()) {
                GameStateDigest::Digest expected;
                if(!GameStateDigest::decode(reinterpret_cast<const Uint8*>(fingerprint.data()),fingerprint.size(),expected))
                    throw std::runtime_error("Invalid spectator fingerprint");
                const auto actual=computeStateDigest();
                if(actual.divergesFrom(expected)) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Spectator fingerprint expected: %s; actual: %s",
                        GameStateDigest::describe(expected).c_str(),GameStateDigest::describe(actual).c_str());
                    throw std::runtime_error("Spectator state diverged");
                }
            }
            const auto count=frame.readUint32();
            if(budget<kMinBudget || budget>kMaxBudget || count>4096) throw std::runtime_error("Invalid spectator tick");
            std::vector<Command> commands; commands.reserve(count);
            for(Uint32 i=0;i<count;++i) {
                commands.emplace_back(frame);
                if(!CommandValidation::isWellFormedCommand(static_cast<Uint32>(commands.back().getCommandID()),commands.back().getParameter().size()))
                    throw std::runtime_error("Malformed spectator command");
            }
            if(frame.getRemainingLength()!=0) throw std::runtime_error("Extra spectator tick data");
            negotiatedBudget=budget;
            cmdManager.discardCommandsFrom(gameCycleCount);
            for(const auto& command : commands) cmdManager.addCommand(command,gameCycleCount);
            observerCyclePrepared=true;
            skipToGameCycle=ObserverStreamPolicy::spectatorSkipTarget(
                gameCycleCount, pNetworkManager->observerFrontier(),
                pNetworkManager->observerCatchingUp(), getGameSpeed());
            return false;
        } catch(const std::exception& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Spectator stream stopped at cycle %u: %s",gameCycleCount,error.what());
            for(const auto& h : house) if(h) SDL_Log("Spectator house state: house=%d credits=%d structures=%d units=%d",
                h->getHouseID(),h->getCredits(),h->getNumStructures(),h->getNumUnits());
            if(pNetworkManager->requestObserverResync(gameCycleCount)) return true;
            pNetworkManager->failObserver(_("Joining stopped because the game state did not match the host.\n"
                "The host's game can continue. Please try joining again."));
            quitGame(); return true;
        }
    }
    bool bWaitForNetwork = false;

    // Check for network delays
    for(const std::string& playername : pNetworkManager->getConnectedPeers()) {
        HumanPlayer* pPlayer = dynamic_cast<HumanPlayer*>(getPlayerByName(playername));
        if(pPlayer != nullptr && pPlayer->nextExpectedCommandsCycle <= gameCycleCount) {
            bWaitForNetwork = true;
            break;
        }
    }

    if(bWaitForNetwork) {
        if(startWaitingForOtherPlayersTime == 0) {
            startWaitingForOtherPlayersTime = SDL_GetTicks();
        } else {
            const Uint32 waitedMs = SDL_GetTicks() - startWaitingForOtherPlayersTime;
            if(waitedMs > 1000) {
                if(pWaitingForOtherPlayers == nullptr) {
                    pWaitingForOtherPlayers = std::make_unique<WaitingForOtherPlayers>();
                    bMenu = true;
                }
            }

            // Lockstep has to end somewhere. Without this the match waits forever for a player
            // whose tab was suspended or whose connection died quietly, with nothing on screen
            // but "waiting for other players". Ending it visibly is the honest outcome; a
            // player's commands are never skipped to keep the match moving, because that is a
            // silent desynchronisation.
            if(pNetworkManager->isRoomSession()
               && waitedMs > LOCKSTEP_STALL_TIMEOUT_MS && !lockstepStallReported) {
                lockstepStallReported = true;
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                             "Game: no commands from another player for %u ms at cycle %u - "
                             "ending the match", static_cast<unsigned>(waitedMs),
                             static_cast<unsigned>(gameCycleCount));
                addUrgentMessageToNewsTicker(
                    _("Another player stopped responding. The game has ended."));
                pNetworkManager->disconnect();
                quitGame();
            }
        }
#ifndef __EMSCRIPTEN__
        SDL_Delay(1);  // Reduced from 10ms to 1ms to improve host performance
#endif
        // Browser SDL_Delay suspends the Asyncify stack and resumes through a timer.
        // The frame-end yield already gives the browser an event-loop turn; additional
        // timers here and in the wait branch add overhead during every lockstep stall.
    } else {
        startWaitingForOtherPlayersTime = 0;
        if(pWaitingForOtherPlayers != nullptr) {
            pWaitingForOtherPlayers.reset();
            if(pInGameMenu == nullptr && pInGameMentat == nullptr) {
                bMenu = false;
            }
        }
    }

    return bWaitForNetwork;
}

GameStateDigest::Digest Game::computeStateDigest() const {
    GameStateDigest::Digest digest;
    digest.gameCycle  = gameCycleCount;
    digest.randomSeed = randomGen.getSeed();

    GameStateDigest::Hasher houses;
    for(int houseID = 0; houseID < NUM_HOUSES; houseID++) {
        const House* pHouse = house[houseID].get();
        houses.mixUint8(static_cast<Uint8>(houseID));
        houses.mixUint8(pHouse != nullptr ? 1 : 0);
        if(pHouse == nullptr) {
            continue;
        }
        houses.mixInt32(pHouse->getCredits());
        for (const auto& player : pHouse->getPlayerList())
            if (const auto* bot = dynamic_cast<const QuantBot*>(player.get())) {
                houses.mixUint8(bot->getPlayerID());
                houses.mixUint8(bot->isStorageOverflowRecovering() ? 1 : 0);
            }
        houses.mixInt32(pHouse->getNumStructures());
        houses.mixInt32(pHouse->getNumUnits());
        // Mixed in its own right, not just through the credits it produces: two peers that
        // disagree about a house's delivery rate must be told so at the next digest, rather
        // than at whatever later cycle the difference first reaches a refinery.
        houses.mixUint32(pHouse->getSpiceIncomeMultiplier());
        if(gameInitSettings.getGameOptions().researchLab || pHouse->isTechResearchActive()) {
            houses.mixInt32(pHouse->getTechLevel());
            houses.mixInt32(pHouse->getTechResearchTarget());
            houses.mixInt32(pHouse->getTechResearchRemaining());
            houses.mixUint32(pHouse->getTechResearchLabID());
            houses.mixUint8(pHouse->isTechResearchInstallment() ? 1 : 0);
            houses.mixInt32(pHouse->getTechResearchTotalCost());
            houses.mixInt32(pHouse->getTechResearchTotalCycles());
            houses.mixInt64(pHouse->getTechResearchPaid().getRawValue());
            houses.mixUint8(pHouse->isTechResearchPaused() ? 1 : 0);
        }
    }
    if (!quantBotKnowledge.empty()) houses.mixInt64(static_cast<std::int64_t>(quantBotKnowledge.stateHash()));
    digest.houseHash = houses.value();

    // An installment upgrade can pause on a sub-credit payment that changes no displayed
    // balance. Only that rule mixes the builders' exact upgrade state; legacy digests stay as they were.
    const bool installments = gameInitSettings.getGameOptions().technologyInstallments;
    GameStateDigest::Hasher objects;
    Uint32 objectCount = 0;
    objectManager.forEachObject([&](Uint32 objectID, const ObjectBase* pObject) {
        if(pObject == nullptr) {
            return;
        }
        objectCount++;
        objects.mixUint32(objectID);
        objects.mixInt32(pObject->getItemID());
        objects.mixInt32(pObject->getOriginalHouseID());
        const House* pOwner = pObject->getOwner();
        objects.mixInt32(pOwner != nullptr ? pOwner->getHouseID() : -1);
        objects.mixInt64(static_cast<std::int64_t>(pObject->getHealth().getRawValue()));
        objects.mixInt32(pObject->getLocation().x);
        objects.mixInt32(pObject->getLocation().y);
        const auto* zone = dynamic_cast<const ZoneStructure*>(pObject);
        if(zone && zone->isGarrisoned()) {
            objects.mixInt32(zone->getGarrisonSize());
            for(const Uint32 id : zone->getGarrison()) objects.mixUint32(id);
        }
        if(pObject->isAUnit())
            objects.mixUint32(static_cast<const UnitBase*>(pObject)->getGarrisonRelocationTarget());
        if(installments && pObject->isABuilder()) {
            const auto* pBuilder = static_cast<const BuilderBase*>(pObject);
            objects.mixUint8(pBuilder->isUpgrading() ? 1 : 0);
            objects.mixInt32(pBuilder->getCurrentUpgradeLevel());
            objects.mixInt64(pBuilder->getUpgradeProgress().getRawValue());
        }
    });
    digest.objectHash  = objects.value();
    digest.objectCount = objectCount;

    return digest;
}

void Game::updateStateDigests() {
    if(isSpectating()) return;
    if(pNetworkManager == nullptr || !pNetworkManager->isRoomSession()) {
        return;
    }
    if(gameCycleCount == 0 || (gameCycleCount % GameStateDigest::kDigestIntervalCycles) != 0) {
        return;
    }
    if(gameCycleCount == lastStateDigestCycle) {
        return;
    }
    lastStateDigestCycle = gameCycleCount;

    const GameStateDigest::Digest digest = computeStateDigest();

    localStateDigests.push_back(digest);
    while(localStateDigests.size() > GameStateDigest::kDigestHistory) {
        localStateDigests.pop_front();
    }

    Uint8 encoded[GameStateDigest::kEncodedSize];
    GameStateDigest::encode(digest, encoded);
    pNetworkManager->sendRelayDiagnostic(RoomRelay::DiagnosticKind::StateDigest, encoded,
                                         sizeof(encoded));

    // Anything a peer sent for this cycle before we reached it can be resolved now.
    for(auto iterator = pendingRemoteDigests.begin(); iterator != pendingRemoteDigests.end();) {
        if(iterator->second.gameCycle == digest.gameCycle) {
            if(digest.divergesFrom(iterator->second)) {
                reportStateDivergence(iterator->first, digest, iterator->second);
            }
            iterator = pendingRemoteDigests.erase(iterator);
        } else {
            ++iterator;
        }
    }
}

void Game::onRemoteStateDigest(const std::string& peerName,
                               const GameStateDigest::Digest& digest) {
    for(const GameStateDigest::Digest& ours : localStateDigests) {
        if(ours.gameCycle == digest.gameCycle) {
            if(ours.divergesFrom(digest)) {
                reportStateDivergence(peerName, ours, digest);
            }
            return;
        }
    }

    // Their cycle is one we have not produced yet: keep it, bounded, until we do.
    pendingRemoteDigests.emplace_back(peerName, digest);
    while(pendingRemoteDigests.size() > GameStateDigest::kDigestHistory) {
        pendingRemoteDigests.pop_front();
    }
}

void Game::reportStateDivergence(const std::string& peerName,
                                 const GameStateDigest::Digest& ours,
                                 const GameStateDigest::Digest& theirs) {
    if(stateDivergenceReported) {
        return;
    }
    stateDivergenceReported = true;
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Game: state digest mismatch with '%s' - local %s, remote %s",
                 peerName.c_str(), GameStateDigest::describe(ours).c_str(),
                 GameStateDigest::describe(theirs).c_str());

    addUrgentMessageToNewsTicker(
        _("This game is no longer identical for every player. Results may differ."));
}

void Game::dumpCombatStats() {
    SDL_Log("[Combat Stats] ==================== 30-SECOND ANTI-AIR ANALYSIS ====================");
    
    // ===== ROCKET TURRETS =====
    SDL_Log("[Combat Stats] ");
    SDL_Log("[Combat Stats] === ROCKET TURRETS vs ORNITHOPTERS ===");
    SDL_Log("[Combat Stats] TARGETING:");
    SDL_Log("[Combat Stats]   Ornithopters Acquired as Target:  %d", combatStats.rocketTurretTargetsOrni);
    SDL_Log("[Combat Stats]   Target Lost (out of range/dead):  %d", combatStats.rocketTurretLosesOrniTarget);
    
    SDL_Log("[Combat Stats] FIRING OPPORTUNITIES:");
    const int totalOpportunities = combatStats.orniInRangeCorrectAngle;
    SDL_Log("[Combat Stats]   Ornithopter in Range + Correct Angle: %d", combatStats.orniInRangeCorrectAngle);
    SDL_Log("[Combat Stats]   Ornithopter in Range BUT Wrong Angle: %d", combatStats.orniInRangeButWrongAngle);
    SDL_Log("[Combat Stats]   Actually Fired:                       %d", combatStats.rocketTurretFiresOnOrni);
    SDL_Log("[Combat Stats]   Blocked by Weapon Timer:              %d", combatStats.rocketTurretFireBlocked);
    
    if(totalOpportunities > 0) {
        const double fireRate = static_cast<double>(combatStats.rocketTurretFiresOnOrni) / totalOpportunities * 100.0;
        SDL_Log("[Combat Stats]   Fire Success Rate: %.1f%% (%d fired / %d opportunities)", 
                fireRate, combatStats.rocketTurretFiresOnOrni, totalOpportunities);
    }
    
    SDL_Log("[Combat Stats] ROCKET PERFORMANCE:");
    SDL_Log("[Combat Stats]   Rockets Spawned:          %d", combatStats.turretRocketsSpawned);
    SDL_Log("[Combat Stats]   Proximity Detonations:    %d", combatStats.turretRocketsProximityDetonated);
    SDL_Log("[Combat Stats]   Timer Expirations:        %d", combatStats.turretRocketsExpired);
    SDL_Log("[Combat Stats]   Rockets Hit Ornithopter:  %d", combatStats.turretRocketsHitOrni);
    SDL_Log("[Combat Stats]   Rockets Killed Ornithopter: %d", combatStats.turretRocketsKillOrni);
    
    if(combatStats.turretRocketsSpawned > 0) {
        const double hitRate = static_cast<double>(combatStats.turretRocketsHitOrni) / combatStats.turretRocketsSpawned * 100.0;
        const double killRate = static_cast<double>(combatStats.turretRocketsKillOrni) / combatStats.turretRocketsSpawned * 100.0;
        SDL_Log("[Combat Stats]   Hit Rate:  %.1f%% (%d hits / %d rockets)", 
                hitRate, combatStats.turretRocketsHitOrni, combatStats.turretRocketsSpawned);
        SDL_Log("[Combat Stats]   Kill Rate: %.1f%% (%d kills / %d rockets)", 
                killRate, combatStats.turretRocketsKillOrni, combatStats.turretRocketsSpawned);
    }
    
    // ===== LAUNCHER UNITS =====
    SDL_Log("[Combat Stats] ");
    SDL_Log("[Combat Stats] === LAUNCHER/DEVIATOR UNITS vs ORNITHOPTERS ===");
    SDL_Log("[Combat Stats] TARGETING:");
    SDL_Log("[Combat Stats]   Ornithopters Acquired as Target:  %d", combatStats.launcherTargetsOrni);
    SDL_Log("[Combat Stats]   Shots Fired at Ornithopters:      %d", combatStats.launcherFiresOnOrni);
    
    SDL_Log("[Combat Stats] ROCKET PERFORMANCE:");
    SDL_Log("[Combat Stats]   Rockets Spawned:          %d", combatStats.launcherRocketsSpawned);
    SDL_Log("[Combat Stats]   Timer Expirations:        %d", combatStats.launcherRocketsExpired);
    SDL_Log("[Combat Stats]   Rockets Hit Ornithopter:  %d", combatStats.launcherRocketsHitOrni);
    SDL_Log("[Combat Stats]   Rockets Killed Ornithopter: %d", combatStats.launcherRocketsKillOrni);
    
    if(combatStats.launcherRocketsSpawned > 0) {
        const double hitRate = static_cast<double>(combatStats.launcherRocketsHitOrni) / combatStats.launcherRocketsSpawned * 100.0;
        const double killRate = static_cast<double>(combatStats.launcherRocketsKillOrni) / combatStats.launcherRocketsSpawned * 100.0;
        SDL_Log("[Combat Stats]   Hit Rate:  %.1f%% (%d hits / %d rockets)", 
                hitRate, combatStats.launcherRocketsHitOrni, combatStats.launcherRocketsSpawned);
        SDL_Log("[Combat Stats]   Kill Rate: %.1f%% (%d kills / %d rockets)", 
                killRate, combatStats.launcherRocketsKillOrni, combatStats.launcherRocketsSpawned);
    }
    
    // Reset stats
    combatStats.rocketTurretTargetsOrni = 0;
    combatStats.rocketTurretLosesOrniTarget = 0;
    combatStats.orniInRangeButWrongAngle = 0;
    combatStats.orniInRangeCorrectAngle = 0;
    combatStats.rocketTurretFiresOnOrni = 0;
    combatStats.rocketTurretFireBlocked = 0;
    combatStats.turretRocketsSpawned = 0;
    combatStats.turretRocketsHitOrni = 0;
    combatStats.turretRocketsKillOrni = 0;
    combatStats.turretRocketsExpired = 0;
    combatStats.turretRocketsProximityDetonated = 0;
    combatStats.launcherTargetsOrni = 0;
    combatStats.launcherFiresOnOrni = 0;
    combatStats.launcherRocketsSpawned = 0;
    combatStats.launcherRocketsHitOrni = 0;
    combatStats.launcherRocketsKillOrni = 0;
    combatStats.launcherRocketsExpired = 0;
    SDL_Log("[Combat Stats] ================================================================================");
}

void Game::beginShimmerBatch() {
    queuedShimmers.clear();
    deferredSandwormJaws.clear();
    shimmerBatchActive = true;
    SDL_Texture* target = SDL_GetRenderTarget(renderer);
    if(target != nullptr) {
        SDL_QueryTexture(target, nullptr, nullptr, &shimmerTargetW, &shimmerTargetH);
    } else {
        shimmerTargetW = getRendererWidth();
        shimmerTargetH = getRendererHeight();
    }
}

void Game::queueShimmer(SDL_Texture* maskTex, const SDL_Rect& source, const SDL_Rect& dest) {
    if(maskTex == nullptr) return;
    if(dest.x + dest.w <= 0 || dest.y + dest.h <= 0
       || dest.x >= shimmerTargetW || dest.y >= shimmerTargetH) {
        return;
    }
    queuedShimmers.push_back({maskTex, source, dest});
}

void Game::queueDeferredSandwormJaws(const Sandworm* worm) {
    if(worm != nullptr) {
        deferredSandwormJaws.push_back(worm);
    }
}

void Game::flushShimmerBatch() {
    shimmerBatchActive = false;
    if(queuedShimmers.empty()) {
        return;
    }

    constexpr int kCols = 8;
    constexpr int kRows = 8;
    constexpr size_t kCapacity = static_cast<size_t>(kCols * kRows);

    SDL_Texture* oldRenderTarget = SDL_GetRenderTarget(renderer);
    SDL_Texture* const sceneTex = oldRenderTarget != nullptr ? oldRenderTarget : screenTexture;
    if(sceneTex == nullptr) {
        queuedShimmers.clear();
        return;
    }

    size_t idx = 0;
    while(idx < queuedShimmers.size()) {
        SDL_Texture* maskTex = queuedShimmers[idx].maskTex;
        int cellW = 0;
        int cellH = 0;
        if(SDL_QueryTexture(maskTex, nullptr, nullptr, &cellW, &cellH) != 0 || cellW <= 0 || cellH <= 0) {
            ++idx;
            continue;
        }

        size_t groupEnd = idx + 1;
        while(groupEnd < queuedShimmers.size()
              && queuedShimmers[groupEnd].maskTex == maskTex
              && (groupEnd - idx) < kCapacity) {
            ++groupEnd;
        }
        const size_t count = groupEnd - idx;

        if(!shimmerAtlasTexture || shimmerAtlasRenderer != renderer
           || shimmerAtlasCellW != cellW || shimmerAtlasCellH != cellH) {
            shimmerAtlasTexture.reset(SDL_CreateTexture(
                renderer, SCREEN_FORMAT, SDL_TEXTUREACCESS_TARGET, cellW * kCols, cellH * kRows));
            shimmerAtlasRenderer = renderer;
            shimmerAtlasCellW = cellW;
            shimmerAtlasCellH = cellH;
        }
        if(!shimmerAtlasTexture) {
            idx = groupEnd;
            continue;
        }

        float prevScaleX = 1.0f;
        float prevScaleY = 1.0f;
        SDL_RenderGetScale(renderer, &prevScaleX, &prevScaleY);

        SDL_SetRenderTarget(renderer, shimmerAtlasTexture.get());
        SDL_RenderSetScale(renderer, 1.0f, 1.0f);

        SDL_SetTextureBlendMode(maskTex, SDL_BLENDMODE_NONE);
        for(size_t k = 0; k < count; ++k) {
            SDL_Rect slot{ static_cast<int>(k % kCols) * cellW, static_cast<int>(k / kCols) * cellH, cellW, cellH };
            SDL_RenderCopy(renderer, maskTex, nullptr, &slot);
        }
        SDL_SetTextureBlendMode(maskTex, SDL_BLENDMODE_BLEND);

        SDL_SetTextureBlendMode(sceneTex, SDL_BLENDMODE_ADD);
        for(size_t k = 0; k < count; ++k) {
            SDL_Rect slot{ static_cast<int>(k % kCols) * cellW, static_cast<int>(k / kCols) * cellH, cellW, cellH };
            SDL_Rect srcScaled = queuedShimmers[idx + k].source;
            if(oldRenderTarget != nullptr && (prevScaleX != 1.0f || prevScaleY != 1.0f)) {
                srcScaled.x = static_cast<int>(std::lround(srcScaled.x * prevScaleX));
                srcScaled.y = static_cast<int>(std::lround(srcScaled.y * prevScaleY));
                srcScaled.w = std::max(1, static_cast<int>(std::lround(srcScaled.w * prevScaleX)));
                srcScaled.h = std::max(1, static_cast<int>(std::lround(srcScaled.h * prevScaleY)));
            }
            SDL_RenderCopy(renderer, sceneTex, &srcScaled, &slot);
        }
        SDL_SetTextureBlendMode(sceneTex, SDL_BLENDMODE_NONE);

        SDL_SetRenderTarget(renderer, oldRenderTarget);
        SDL_RenderSetScale(renderer, prevScaleX, prevScaleY);

        SDL_SetTextureBlendMode(shimmerAtlasTexture.get(), SDL_BLENDMODE_BLEND);
        for(size_t k = 0; k < count; ++k) {
            SDL_Rect slot{ static_cast<int>(k % kCols) * cellW, static_cast<int>(k / kCols) * cellH, cellW, cellH };
            SDL_RenderCopy(renderer, shimmerAtlasTexture.get(), &slot, &queuedShimmers[idx + k].dest);
        }

        idx = groupEnd;
    }

    queuedShimmers.clear();
}

void Game::drawMovementPaths() {
    if(selectedList.empty()) {
        return;
    }
    SDL_Rect previousClip{};
    const bool clipped=SDL_RenderIsClipEnabled(renderer);
    SDL_RenderGetClipRect(renderer,&previousClip);
    SDL_Rect field=screenborder->getDrawingRect();
    if(clipped)SDL_IntersectRect(&field,&previousClip,&field);
    SDL_RenderSetClipRect(renderer,&field);
    Uint8 r,g,b,a; SDL_GetRenderDrawColor(renderer,&r,&g,&b,&a);
    int count=0;
    for(Uint32 id:selectedList) {
        const auto* unit=dynamic_cast<const UnitBase*>(objectManager.getObject(id));
        if(!unit || !unit->isActive() || (unit->getOwner() != pLocalHouse && !canControlHouse(unit->getOwner())) || unit->getDestination().isInvalid()
            || unit->getDestination()==unit->getLocation())continue;
        if(++count>64)break;
        Coord previous(screenborder->world2screenX(unit->getRealX().lround()),screenborder->world2screenY(unit->getRealY().lround()));
        auto segment=[&](Coord tile,bool pending) {
            const Coord next(screenborder->world2screenX(tile.x*TILESIZE+TILESIZE/2),screenborder->world2screenY(tile.y*TILESIZE+TILESIZE/2));
            SDL_SetRenderDrawColor(renderer,0,0,0,255);
            SDL_RenderDrawLine(renderer,previous.x,previous.y+1,next.x,next.y+1);
            SDL_SetRenderDrawColor(renderer,pending?180:80,230,255,255);
            SDL_RenderDrawLine(renderer,previous.x,previous.y,next.x,next.y);
            previous=next;
        };
        const auto& route=unit->getPlannedPath();
        if(route.empty())segment(unit->getDestination(),true);
        else { int steps=0; for(Coord tile:route) { if(++steps>512)break; segment(tile,false); } }
        SDL_Rect marker{previous.x-2,previous.y-2,5,5};SDL_RenderDrawRect(renderer,&marker);
    }
    SDL_SetRenderDrawColor(renderer,r,g,b,a);
    SDL_RenderSetClipRect(renderer,clipped ? &previousClip : nullptr);
}

void Game::toggleFormationMoves() {
    chooseFormation(!settings.general.formationMoves, settings.general.formationShape);
}

void Game::cycleFormationShape() {
    // Off counts as the shape before the first: the cycle starts at the chosen shape.
    const int position = FormationPlanner::positionOf(FormationPlanner::shapeFromId(settings.general.formationShape));
    const int next = settings.general.formationMoves
        ? static_cast<int>(FormationPlanner::shapeAt((position + 1) % FormationPlanner::kShapeCount))
        : settings.general.formationShape;
    chooseFormation(true, next);
}

void Game::chooseFormation(bool on, int shapeId) {
    settings.general.formationMoves = on;
    settings.general.formationShape = static_cast<int>(FormationPlanner::shapeFromId(shapeId));
    INIFile config(getConfigFilepath());
    config.setBoolValue("General","Formation Moves",settings.general.formationMoves);
    config.setIntValue("General","Formation Shape",settings.general.formationShape);
    config.saveChangesTo(getConfigFilepath());
    WebRuntime::syncPersistentFiles();
    const std::string shape = _(FormationPlanner::shapeName(FormationPlanner::shapeFromId(settings.general.formationShape)));
    addToNewsTicker(on ? fmt::sprintf(_("Groups move in formation: %s"), shape) : _("Formation moves off"));
    if(!on) return;
    // Choosing a shape forms the selected ground units up in it where they stand.
    const std::set<Uint32> formed = issueSelectedFormUp();
    if(!formed.empty()) {
        if(auto* pUnit = dynamic_cast<UnitBase*>(objectManager.getObject(*formed.begin()))) pUnit->playConfirmSound();
    }
}

void Game::toggleMovementPaths() {
    settings.general.showMovementPaths = !settings.general.showMovementPaths;
    INIFile config(getConfigFilepath());
    config.setBoolValue("General","Movement Paths",settings.general.showMovementPaths);
    config.saveChangesTo(getConfigFilepath());
    WebRuntime::syncPersistentFiles();
}

void Game::toggleWeaponRanges() {
    settings.general.showWeaponRanges = !settings.general.showWeaponRanges;
    INIFile config(getConfigFilepath());
    config.setBoolValue("General","Weapon Ranges",settings.general.showWeaponRanges);
    config.saveChangesTo(getConfigFilepath());
    WebRuntime::syncPersistentFiles();
}

bool Game::isSpectating() const { return pNetworkManager && pNetworkManager->isSpectating(); }

int Game::getInterfaceHouseID() const {
    return pLocalHouse ? pLocalHouse->getHouseID() : HOUSE_NEUTRAL;
}

House* Game::getOutcomeHouse() const {
    if(pLocalHouse) return pLocalHouse;
    if(isObserving() && (gameType == GameType::Campaign || gameType == GameType::CampaignCoop
        || (localObserver && gameType == GameType::Skirmish)))
        return house[gameInitSettings.getHouseID()].get();
    return nullptr;
}

bool Game::localHumanImmortalityApplies() const {
    if(!gameInitSettings.getGameOptions().immortalHumanPlayer) return false;
    const GameType type = gameInitSettings.getGameType();
    if(isNetworkGameType(type) || type == GameType::LoadMultiplayer) return false;
    // Observation never supplies a human controller. A participant's house must actually
    // have a registered human before the option can protect it.
    if(isObserving() || pLocalHouse == nullptr) return false;
    for(const auto& player : pLocalHouse->getPlayerList()) {
        if(dynamic_cast<const HumanPlayer*>(player.get()) != nullptr
           && getPlayerByID(player->getPlayerID()) == player.get()) {
            return true;
        }
    }
    return false;
}

void Game::setupSpectatorView() {
    // Observation has no simulation player, controller slot or house. The detached identity
    // only stores local selection groups and chat identity; it owns no faction's objects.
    pLocalHouse=nullptr;
    spectatorViewPlayer=std::make_unique<HumanPlayer>(nullptr,getLocalPlayerName());
    // Keep the reserved id as a second boundary: a view callback must never enqueue an
    // authorized command, including city commands that do not carry an acting object.
    spectatorViewPlayer->playerID=Player::OBSERVER_PLAYER_ID;
    pLocalPlayer=spectatorViewPlayer.get();
}


std::vector<Game::JoinSlot> Game::availableJoinSlots() const {
    std::vector<JoinSlot> result;
    const bool coop=isCoopGameType(gameType);
    const bool shared=coop || gameInitSettings.isMultiplePlayersPerHouse();
    for(int h=0;h<NUM_HOUSES;++h) {
        const auto* target=house[h].get();
        if(!target || !target->isAlive() || (coop && h!=gameInitSettings.getHouseID())) continue;
        const auto& controllers=target->getPlayerList();
        if(controllers.empty()) continue;
        if(shared && controllers.size()<2)
            result.push_back({h,static_cast<int>(controllers.size()),_("Share with ")+controllers.front()->getPlayername()+_(" (keep existing player)")});
        int index=0;
        for(const auto& p : controllers) {
            if(dynamic_cast<HumanPlayer*>(p.get())==nullptr)
                result.push_back({h,index,_("Replace ")+p->getPlayername()+_(" (remove AI)")});
            ++index;
        }
    }
    return result;
}

bool Game::acceptJoinRequest(const std::string& request, const std::string& name, const JoinSlot& slot, bool spectator) {
    if(!pNetworkManager || !pNetworkManager->isServer() || pNetworkManager->lateJoinPaused()) return false;
    if(spectator) return pNetworkManager->getDirectTransport() && pNetworkManager->getDirectTransport()->manageJoin("approve_spectator",request);
    const auto choices=availableJoinSlots();
    if(!spectator && std::none_of(choices.begin(),choices.end(),[&](const auto& s){return s.house==slot.house && s.controller==slot.controller;})) return false;
    try {
        OMemoryStream stream; stream.open(); saveGame(stream);
        auto snapshot=gameInitSettings.networkSnapshot(std::string(stream.getData(),stream.getDataLength()));
        snapshot.setMultiplePlayersPerHouse(gameInitSettings.isMultiplePlayersPerHouse() || isCoopGameType(gameType));
        for(int h=0;h<NUM_HOUSES;++h) {
            const auto* target=house[h].get(); if(!target || target->getPlayerList().empty()) continue;
            GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h),target->getTeamID());
            info.colorOfHouse=getHouseVisualHouse(h);
            // Rebuilt from the live house, so the factor has to come from there too: these
            // rows are resolved houses, and the joining peer must see the rate this match is
            // actually being paid at.
            info.spiceIncomeMultiplier=target->getSpiceIncomeMultiplier();
            int index=0;
            for(const auto& p : target->getPlayerList()) {
                info.addPlayerInfo(GameInitSettings::PlayerInfo(!spectator && h==slot.house && index==slot.controller ? name : p->getPlayername(),
                    !spectator && h==slot.house && index==slot.controller ? HUMANPLAYERCLASS : p->getPlayerclass()));
                ++index;
            }
            if(!spectator && h==slot.house && slot.controller==index) info.addPlayerInfo(GameInitSettings::PlayerInfo(name,HUMANPLAYERCLASS));
            snapshot.addHouseInfo(info);
        }
        return pNetworkManager->beginLateJoin(request,name,snapshot,spectator);
    } catch(const std::exception& e) { addToNewsTicker(_("Could not prepare the join: ")+e.what()); return false; }
}

GameInitSettings Game::spectatorSnapshot() {
    OMemoryStream save; save.open(); saveGame(save);
    auto snapshot=gameInitSettings.networkSnapshot(std::string(save.getData(),save.getDataLength()));
    snapshot.setMultiplePlayersPerHouse(gameInitSettings.isMultiplePlayersPerHouse() || isCoopGameType(gameType));
    for(int h=0;h<NUM_HOUSES;++h) {
        const auto* target=house[h].get(); if(!target || target->getPlayerList().empty()) continue;
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h),target->getTeamID());
        info.colorOfHouse=getHouseVisualHouse(h);
        // As in acceptJoinRequest: a spectator reconstructs houses from this snapshot and has
        // to pay out at the same rate as the players it is watching.
        info.spiceIncomeMultiplier=target->getSpiceIncomeMultiplier();
        for(const auto& player : target->getPlayerList()) info.addPlayerInfo({player->getPlayername(),player->getPlayerclass()});
        snapshot.addHouseInfo(info);
    }
    return snapshot;
}

void Game::prepareObserverStreams() {
    const auto pending=pNetworkManager->observersNeedingSnapshot();
    if(pending.empty()) return;
    try {
        // One capture shared by viewers admitted together; no player is reloaded or paused.
        const auto snapshot=spectatorSnapshot(); const auto runtime=saveObserverRuntime();
        for(const auto peer : pending) if(!pNetworkManager->beginObserverSnapshot(peer,snapshot,runtime,gameCycleCount))
            pNetworkManager->getDirectTransport()->disconnectSpectator(peer,"This game is too large to spectate.");
    } catch(const std::exception& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Spectator checkpoint preparation failed: %s",error.what());
        for(const auto peer : pending) pNetworkManager->getDirectTransport()->disconnectSpectator(peer,"Could not prepare the spectator view.");
    }
}

std::string Game::saveObserverRuntime() const {
    OMemoryStream out; out.open();
    // Version 6 adds suspended pathfinding continuations. A spectator must resume
    // the searches the host has already partly paid for: flushing them on the host
    // instead would be a mutation no peer performs, so the stream carries the whole
    // continuation state rather than a restart hint.
    //
    // Version 7 adds each unit's long-stall rescue clock (UnitBase::saveObserverRuntime).
    // That clock is thirty seconds of simulation time long, so restarting it on the spectator
    // would hand every already-stalled unit a grace period the host is not giving it and the two
    // would then book transport on different cycles.
    // Version 8 preserves the lower-difficulty aircraft sortie permissions and
    // recent asset-attack contacts in QuantBot's supplemental runtime.
    // Version 9 preserves sustained repair-capacity pressure across observer joins.
    // Version 10 records whether a bot's restored danger caches came from honest observations.
    // Version 11 preserves structure animation phase and bounds, which update
    // the saved last-visible frame even when no render occurs.
    out.writeUint32(11); out.writeUint32(gameCycleCount);
    out.writeUint32(negotiatedBudget); out.writeUint32(cmdManager.getNetworkCycleBuffer());
    out.writeUint32(currentGameMap->getPathingRevision());
    out.writeUint32(carryOverTokens);
    out.writeUint32(targetRequestQueue.size());
    for(const auto& request : targetRequestQueue) out.writeUint32(request.objectId);
    out.writeUint32(pathRequestQueue.size());
    for(const auto& request : pathRequestQueue) out.writeUint32(request.objectId);
    // Scheduler order is part of the state: it is the batch, quota and
    // application order.
    out.writeUint32(activePathJobs.size());
    for(const auto& job : activePathJobs) {
        out.writeUint32(job.objectId);
        out.writeSint32(job.destinationCoord.x); out.writeSint32(job.destinationCoord.y);
        out.writeUint32(job.chargedNodes);
        out.writeUint32(job.restarts);
        // Every field the validation compares, or a restored job would see a
        // difference the live one does not and requeue a search that should have
        // continued.
        out.writeSint32(job.inputs.location.x); out.writeSint32(job.inputs.location.y);
        out.writeSint32(job.inputs.destination.x); out.writeSint32(job.inputs.destination.y);
        out.writeUint32(job.inputs.pathingRevision);
        out.writeUint32(job.inputs.targetObjectID);
        out.writeSint32(job.inputs.houseID); out.writeSint32(job.inputs.teamID);
        out.writeBools(job.inputs.targetFriendly, job.inputs.goingToRepairYard, job.inputs.repairYardFree);
        out.writeBools(job.inputs.targetPresent, job.inputs.targetIsStructure, job.inputs.targetVisibleToUs);
        out.writeSint32(job.inputs.targetOwnerTeamID);
        out.writeUint32(job.inputs.targetItemID);
        out.writeUint32(job.inputs.itemID);
        out.writeSint32(job.inputs.originalHouseID);
        out.writeBool(job.search != nullptr);
        if(job.search != nullptr) job.search->save(out);
    }
    out.writeUint32(unitList.size());
    for(const auto* unit : unitList) { out.writeUint32(unit->getObjectID()); unit->saveObserverRuntime(out); }
    saveStructureAnimations(out);
    std::vector<const QuantBot*> bots;
    for(const auto& h : house) if(h) for(const auto& p : h->getPlayerList())
        if(const auto* bot=dynamic_cast<const QuantBot*>(p.get())) bots.push_back(bot);
    out.writeUint32(bots.size());
    for(const auto* bot : bots) { out.writeUint8(bot->getPlayerID()); bot->saveObserverRuntime(out); }
    for(const auto& h : house) {
        out.writeBool(h != nullptr);
        if(h) out.writeBool(h->isAI());
    }
    out.writeBool(citySimulation_ != nullptr);
    if(citySimulation_) citySimulation_->saveObserverRuntime(out);
    out.writeUint32(matchControl.revision);
    out.writeUint32(matchControl.pauseCycle);
    out.writeUint32(matchControl.resumedPauseCycle);
    out.writeUint32(getGameSpeed());
    return std::string(out.getData(),out.getDataLength());
}

void Game::loadObserverRuntime(const std::string& bytes) {
    IMemoryStream in(bytes.data(),bytes.size());
    const auto runtimeVersion=in.readUint32();
    if((runtimeVersion<9 || runtimeVersion>11) || in.readUint32()!=gameCycleCount) throw std::runtime_error("Invalid spectator checkpoint cycle");
    // The checkpoint replaces this instance's unit set, so the derived carrier index describes
    // units that may no longer exist. Rebuilt on first use after this.
    invalidateCarryallCandidateIds();
    negotiatedBudget=in.readUint32(); const auto buffer=in.readUint32();
    if(negotiatedBudget<kMinBudget || negotiatedBudget>kMaxBudget || buffer>1000) throw std::runtime_error("Invalid spectator checkpoint budget");
    cmdManager.setNetworkCycleBuffer(buffer);
    currentGameMap->restoreObserverPathingRevision(in.readUint32());
    carryOverTokens=in.readUint32();
    if(carryOverTokens>kDebtCap) throw std::runtime_error("Invalid spectator checkpoint carry-over");
    targetRequestQueue.clear(); pendingTargetRequestIds.clear(); pathRequestQueue.clear(); pendingPathRequestIds.clear();
    // Whatever this instance was running is replaced by the checkpoint's schedule;
    // those requests end here, which the lifecycle conservation count must see.
    pathRequestsCancelled+=activePathJobs.size();
    activePathJobs.clear();
    const auto targets=in.readUint32(); if(targets>unitList.size()) throw std::runtime_error("Invalid spectator targets");
    for(Uint32 i=0;i<targets;++i) queueTargetRequest(in.readUint32());
    const auto paths=in.readUint32(); if(paths>unitList.size()) throw std::runtime_error("Invalid spectator paths");
    for(Uint32 i=0;i<paths;++i) queuePathRequest(in.readUint32());
    const auto suspended=in.readUint32();
    if(suspended>kPathBatchSize) throw std::runtime_error("Invalid spectator suspended search count");
    for(Uint32 i=0;i<suspended;++i) {
        PathJob job;
        job.objectId=in.readUint32();
        job.destinationCoord.x=in.readSint32(); job.destinationCoord.y=in.readSint32();
        job.chargedNodes=in.readUint32();
        job.restarts=in.readUint32();
        job.inputs.location.x=in.readSint32(); job.inputs.location.y=in.readSint32();
        job.inputs.destination.x=in.readSint32(); job.inputs.destination.y=in.readSint32();
        job.inputs.pathingRevision=in.readUint32();
        job.inputs.targetObjectID=in.readUint32();
        job.inputs.houseID=in.readSint32(); job.inputs.teamID=in.readSint32();
        in.readBools(&job.inputs.targetFriendly,&job.inputs.goingToRepairYard,&job.inputs.repairYardFree);
        in.readBools(&job.inputs.targetPresent,&job.inputs.targetIsStructure,&job.inputs.targetVisibleToUs);
        job.inputs.targetOwnerTeamID=in.readSint32();
        job.inputs.targetItemID=in.readUint32();
        job.inputs.itemID=in.readUint32();
        job.inputs.originalHouseID=in.readSint32();
        if(in.readBool()) job.search=AStarSearch::load(in);
        if(!pendingPathRequestIds.insert(job.objectId).second)
            throw std::runtime_error("Duplicate spectator pending path request");
        // A slot whose unit is absent is a legitimate checkpoint boundary, not bad
        // input: a unit can be destroyed later in the same cycle, after the path
        // phase, and its job survives until the next one. The slot, its frontier
        // and its pending id are preserved so that next phase cancels it in the
        // same fixed order, with the same stats and budget effect, as the
        // uninterrupted run would have. Skipping it only on restore would make the
        // spectator diverge. The unit flag is only set when there is a unit.
        auto* unit=dynamic_cast<UnitBase*>(objectManager.getObject(job.objectId));
        if(unit!=nullptr) unit->markPathRequestActive();
        // These requests were started by the simulation this checkpoint came from,
        // so they count as started here too; otherwise the lifecycle conservation
        // "started == applied + cancelled + requeued + active" would not hold in
        // the restoring instance.
        ++pathRequestsStarted;
        activePathJobs.push_back(std::move(job));
    }
    const auto units=in.readUint32(); if(units!=unitList.size()) throw std::runtime_error("Invalid spectator units");
    std::set<Uint32> seen;
    for(Uint32 i=0;i<units;++i) {
        const auto id=in.readUint32(); auto* unit=dynamic_cast<UnitBase*>(objectManager.getObject(id));
        if(!unit || !seen.insert(id).second) throw std::runtime_error("Invalid spectator unit");
        unit->loadObserverRuntime(in);
    }
    if(runtimeVersion>=11) loadStructureAnimations(in, objectManager);
    const auto bots=in.readUint32(); if(bots>NUM_HOUSES*2) throw std::runtime_error("Too many spectator controllers");
    std::set<Uint8> seenBots;
    for(Uint32 i=0;i<bots;++i) {
        const auto id=in.readUint8(); auto* bot=dynamic_cast<QuantBot*>(getPlayerByID(id));
        if(!bot || !seenBots.insert(id).second) throw std::runtime_error("Invalid spectator AI");
        bot->loadObserverRuntime(in, runtimeVersion>=10);
    }
    for(const auto& h : house) {
        if(in.readBool() != (h != nullptr)) throw std::runtime_error("Invalid spectator house state");
        if(h) h->restoreObserverAI(in.readBool());
    }
    if(in.readBool() != (citySimulation_ != nullptr)) throw std::runtime_error("Invalid spectator city state");
    if(citySimulation_) citySimulation_->loadObserverRuntime(in);
    if(runtimeVersion>=4) {
        matchControl.revision=in.readUint32(); matchControl.pauseCycle=in.readUint32();
        matchControl.resumedPauseCycle=in.readUint32(); const auto speed=in.readUint32();
        if(matchControl.resumedPauseCycle>matchControl.pauseCycle || speed<GAMESPEED_MIN || speed>GAMESPEED_MAX)
            throw std::runtime_error("Invalid spectator match controls");
        gameInitSettings.setGameSpeed(int(speed));
    }
    // Zone constructors restore occupancy but do not register its dynamic power
    // draw. Rebuild that derived house total without running city growth.
    for(auto* structure : structureList)
        if(auto* zone=dynamic_cast<ZoneStructure*>(structure)) zone->refreshZonePowerDraw();
    if(in.getRemainingLength()!=0) throw std::runtime_error("Extra spectator checkpoint data");
}


void Game::drawObjectivesPanel() {
    objectivePanelBounds = SDL_Rect{0, 0, 0, 0};
    if(finished || !settings.general.showObjectives) return;
    auto lines = missionObjectives.describe(*this);
    if(lines.empty()) lines = RazorMissionRules::describe(*this);
    if(lines.empty()) return;
    lines.insert(lines.begin(), {std::string(_("Objectives")), true});
    if(lines != objectivePanelLines || objectivePanelTextures.size() != lines.size()) {
        objectivePanelLines = lines;
        objectivePanelTextures.clear();
        for(size_t i = 0; i < lines.size(); ++i) {
            const Uint32 color = i == 0 ? COLOR_WHITE : (lines[i].second ? COLOR_RGB(120, 220, 120) : COLOR_RGB(235, 205, 120));
            objectivePanelTextures.push_back(pFontManager->createTextureWithText((i == 0 ? "" : "- ") + lines[i].first, color, 14));
        }
    }
    int width = 0, height = 0;
    for(const auto& texture : objectivePanelTextures) {
        int w = 0, h = 0;
        SDL_QueryTexture(texture.get(), nullptr, nullptr, &w, &h);
        width = std::max(width, w);
        height += h + 2;
    }
    // Top right of the map view, below the zoom / AI-role button row (GameInterface: at most 44
    // pixels tall, 6 below the top bar): the city placement hint owns the top left while a road or
    // zone is being placed.
    const int left = std::max(8, sideBarPos.x - 14 - width), top = topBarPos.h + 6 + 44 + 10;
    SDL_Rect plate{left - 6, top - 4, width + 12, height + 6};
    objectivePanelBounds = plate;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    renderFillRect(renderer, &plate, COLOR_RGBA(0, 0, 0, 150));
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    int y = top;
    for(const auto& texture : objectivePanelTextures) {
        SDL_Rect drawLocation = calcDrawingRect(texture.get(), left, y);
        SDL_RenderCopy(renderer, texture.get(), nullptr, &drawLocation);
        y += drawLocation.h + 2;
    }
}
