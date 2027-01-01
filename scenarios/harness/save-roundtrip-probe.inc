#include <Menu/RandomSkirmishMenu.h>
#include <players/HumanPlayer.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <structures/StructureBase.h>
#include <units/UnitBase.h>
#include <mod/ModManager.h>
#include <misc/FileSystem.h>
#include <misc/string_util.h>
#include <sand.h>
#include <Network/WorkshopGameContent.h>
#include <Menu/CustomGamePlayers.h>
#include <players/PlayerFactory.h>
#include <players/EnemyDifficultyPolicy.h>
#include <misc/fnkdat.h>

#include <cstdlib>
#include <array>
#include <map>

namespace {

void sRequire(bool ok, const std::string& what) {
    if(!ok) throw std::runtime_error(what);
}

std::string sEnv(const char* name) { const char* value = std::getenv(name); return value ? value : ""; }

std::unique_ptr<Game> sStart(const GameInitSettings& init) {
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true;   // no briefing / analytics at setup
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();
    game->bPause = false;
    return game;
}

void sEnd(std::unique_ptr<Game>& game) {
    game.reset();
    currentGame = nullptr;
    pLocalPlayer = nullptr;
    pLocalHouse = nullptr;
}

void sRun(Game& game, Uint32 cycles) {
    const Uint32 end = game.getGameCycleCount() + cycles;
    while(game.getGameCycleCount() < end && !game.finishedLevel) game.updateGameState();
}

std::string sHouse(int h) { return getHouseNameByNumber(static_cast<HOUSETYPE>(h)); }

/// Houses (name: units/structures, players), worm owners. Returns the worm owners.
std::map<int, int> sReport(Game& game, const std::string& label) {
    std::map<int, int> units, structures, worms;
    for(const UnitBase* unit : unitList) {
        ++units[unit->getOwner()->getHouseID()];
        if(unit->getItemID() == Unit_Sandworm) ++worms[unit->getOwner()->getHouseID()];
    }
    for(const StructureBase* structure : structureList) ++structures[structure->getOwner()->getHouseID()];
    std::string houses, wormOwners;
    int count = 0;
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if(!house) continue;
        ++count;
        houses += " " + sHouse(h) + "(team " + std::to_string(house->getTeamID()) + ", players "
                  + std::to_string(house->getPlayerList().size()) + ", " + std::to_string(units[h]) + "u/"
                  + std::to_string(structures[h]) + "s)";
    }
    for(const auto& [h, n] : worms) wormOwners += " " + sHouse(h) + "=" + std::to_string(n);
    const auto& init = game.getGameInitSettings();
    const std::string savedBy = init.getSavedGameVersion().empty() ? "-" : init.getSavedGameVersion();
    SDL_Log("SAVE_PROBE: %s: version %s, savegame %u, saved by %s, mod '%s' (save names '%s'), revision %s, cycle %u, "
            "%d houses, %zu units, %zu structures, worms:%s; houses:%s",
            label.c_str(), VERSION, game.getLoadedSavegameVersion(), savedBy.c_str(),
            ModManager::instance().getActiveModName().c_str(), init.getModName().c_str(),
            init.getModRevisionHash().empty() ? "-" : init.getModRevisionHash().substr(0, 16).c_str(),
            game.getGameCycleCount(), count, unitList.size(), structureList.size(),
            wormOwners.empty() ? " none" : wormOwners.c_str(), houses.c_str());
    return worms;
}

/// A stored copy of older vanilla rules runs under a "ws-" name and still is vanilla: nobody needs power.
void sVanillaRules(Game& game) {
    sRequire(ModManager::instance().isVanillaContentActive(), "A vanilla save did not load vanilla rules");
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        sRequire(!house || !house->isPowerRequired(), "A vanilla save came back with power rules");
    }
}

void loadSave() {
    const std::string path=sEnv("SAVE_PROBE_SAVE");
    const std::string resaved=sEnv("SAVE_PROBE_OUT")+"/"+sEnv("SAVE_PROBE_LABEL")+"-resaved.dls";
    const auto data=readCompleteFile(path);
    IMemoryStream input(data.data(),data.size());
    GameInitSettings::HouseInfoList houses;
    auto saved=GameInitSettings::readSaveSetup(input,houses);
    const bool vanilla=saved.getModName()=="vanilla";
    WorkshopGameContent::resolveMod(saved,false);
    auto game=sStart(GameInitSettings(path));
    sReport(*game,"loaded");
    if(vanilla) sVanillaRules(*game);
    const Uint32 start=game->getGameCycleCount();
    sRun(*game,600);
    sRequire(!game->finishedLevel && game->getGameCycleCount()==start+600,"Historical save did not play on");
    const auto units=unitList.size(), structures=structureList.size();
    const auto cycle=game->getGameCycleCount();
    const auto rules=game->getGameInitSettings().getGameOptions().getHash();
    const auto objects=game->objectData.getEffectiveHash();
    sRequire(game->saveGame(resaved),"Could not write current-format save");
    sEnd(game);
    game=sStart(GameInitSettings(resaved));
    sRequire(game->getGameCycleCount()==cycle && unitList.size()==units && structureList.size()==structures
        && game->getGameInitSettings().getGameOptions().getHash()==rules
        && game->objectData.getEffectiveHash()==objects,"Reload changed the saved world or its rules");
    sReport(*game,"reloaded");
    if(vanilla) sVanillaRules(*game);
    sRun(*game,60);sEnd(game);
}
} // namespace
int runSaveRoundtripProbe() {
    settings.general.playerName="Save tester";
    loadSave();
    SDL_Log("SCENARIO_PASS: save_roundtrip");
    return MENU_QUIT_DEFAULT;
}
