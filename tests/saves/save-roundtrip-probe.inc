// Included only by run-save-roundtrip-probe.py, never by the shipped game. Three cases:
//   make-save  (SAVE_PROBE_MAKER, linked against an earlier release's tree; only API that release
//              already had): plays a vanilla Gamma Sector FFA and a DuneCity Habbanya-Penny 1v1 for
//              SAVE_PROBE_MINUTES game minutes and saves both mid-game, worms on the map
//   load       (this release): SAVE_PROBE_SAVE loads, runs 600 cycles, is re-saved as the current
//              savegame version and loads again; every stage reports mod, pinned revision, saving
//              release, houses, units, structures and who owns the sandworms (the Natives)
//   coop-load  (this release): a campaign save hosted as co-op through the real lobby loads with
//              the partner seat left open (one human controller), with a QuantBot partner and with
//              a second human; a save that held a partner loads for the host alone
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
#ifndef SAVE_PROBE_MAKER
#include <Network/WorkshopGameContent.h>
#include <Menu/CustomGamePlayers.h>
#include <players/PlayerFactory.h>
#include <players/EnemyDifficultyPolicy.h>
#include <misc/fnkdat.h>
#endif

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
#ifdef SAVE_PROBE_MAKER
    const std::string savedBy = "-";
#else
    const std::string savedBy = init.getSavedGameVersion().empty() ? "-" : init.getSavedGameVersion();
#endif
    SDL_Log("SAVE_PROBE: %s: version %s, savegame %u, saved by %s, mod '%s' (save names '%s'), revision %s, cycle %u, "
            "%d houses, %zu units, %zu structures, worms:%s; houses:%s",
            label.c_str(), VERSION, game.getLoadedSavegameVersion(), savedBy.c_str(),
            ModManager::instance().getActiveModName().c_str(), init.getModName().c_str(),
            init.getModRevisionHash().empty() ? "-" : init.getModRevisionHash().substr(0, 16).c_str(),
            game.getGameCycleCount(), count, unitList.size(), structureList.size(),
            wormOwners.empty() ? " none" : wormOwners.c_str(), houses.c_str());
    return worms;
}

#ifdef SAVE_PROBE_MAKER

GameInitSettings sMatch(const std::string& mod, const std::string& map, const std::vector<int>& houses) {
    sRequire(RandomSkirmish::activateMod(mod), "Mod " + mod + " did not activate");
    const std::string path = sEnv("SAVE_PROBE_SOURCE_DIR") + "/data/maps/multiplayer/" + map + ".ini";
    GameInitSettings init(getBasename(path, true), readCompleteFile(path), false, effectiveGameOptions);
    int team = 1;
    for(const int house : houses) {
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(house), team++);
        const bool human = team == 2;
        info.addPlayerInfo(GameInitSettings::PlayerInfo(human ? settings.general.playerName : sHouse(house),
                                                        human ? HUMANPLAYERCLASS : "qBotMedium"));
        init.addHouseInfo(info);
    }
    init.randomSeed = 20261024;
    return init;
}

void makeSave(const std::string& mod, const std::string& map, const std::vector<int>& houses) {
    const int minutes = std::max(1, std::atoi(sEnv("SAVE_PROBE_MINUTES").c_str()));
    auto game = sStart(sMatch(mod, map, houses));
    sRun(*game, MILLI2CYCLES(minutes * 60000));
    sRequire(!game->finishedLevel, mod + ": the match ended before the save");
    const auto worms = sReport(*game, "made " + mod);
    sRequire(!worms.empty(), mod + ": no worm on the map at the save");
    const std::string path = sEnv("SAVE_PROBE_OUT") + "/" + sEnv("SAVE_PROBE_LABEL") + "-" + mod + ".dls";
    sRequire(game->saveGame(path), "Could not write " + path);
    SDL_Log("SAVE_PROBE: wrote %s", path.c_str());
    sEnd(game);
}

#else

/// Every worm belongs to the Natives house, which has no players.
void expectNativeWorms(Game& game, const std::map<int, int>& worms, const std::string& label) {
    for(const auto& [h, n] : worms) sRequire(h == HOUSE_NATIVES, label + ": " + std::to_string(n) + " worms owned by " + sHouse(h));
    if(!worms.empty()) sRequire(game.getHouse(HOUSE_NATIVES) && game.getHouse(HOUSE_NATIVES)->getPlayerList().empty(),
                                label + ": no player-less Natives house");
}

void loadSave() {
    const std::string path = sEnv("SAVE_PROBE_SAVE"), resaved = sEnv("SAVE_PROBE_OUT") + "/" + sEnv("SAVE_PROBE_LABEL") + "-resaved.dls";
    {
        // The load itself would open the Workshop download dialog for a revision this profile lacks.
        const auto data = readCompleteFile(path);
        IMemoryStream stream(data.data(), data.size());
        GameInitSettings::HouseInfoList houses;
        auto saved = GameInitSettings::readSaveSetup(stream, houses);
        SDL_Log("SAVE_PROBE: header: mod '%s', revision %s, saved by %s", saved.getModName().c_str(),
                saved.getModRevisionHash().c_str(), saved.getSavedGameVersion().c_str());
        try { WorkshopGameContent::resolveMod(saved, false); }
        catch(const std::exception& e) {
            sRequire(false, "mod revision " + saved.getModRevisionHash().substr(0, 16) + " of '" + saved.getModName()
                     + "' (saved by " + saved.getSavedGameVersion() + ") is unavailable here: " + e.what());
        }
    }
    auto game = sStart(GameInitSettings(path));
    const bool old = game->getLoadedSavegameVersion() < SAVEGAMEVERSION;
    std::array<int, NUM_HOUSES> infantrySelectors{};
    for(int h = 0; h < NUM_HOUSES; ++h) {
        infantrySelectors[h] = game->objectData.getInfantryBalanceVariant(h);
        if(game->getLoadedSavegameVersion() < SAVEGAMEVERSION_INFANTRY_BALANCE)
            sRequire(infantrySelectors[h] == 0, "an older save acquired an infantry balance selector");
    }
    const auto originalRules = game->getGameInitSettings().getGameOptions().getHash();
    expectNativeWorms(*game, sReport(*game, "loaded"), "loaded");
    // Tax rates are per house from save 9880; an older save held one rate, which every house keeps.
    auto* city = game->getCitySimulation();
    if(game->getLoadedSavegameVersion() < SAVEGAMEVERSION_HOUSE_TAX_RATE && city && city->isInitialized())
        for(int h = 1; h < DuneCity::kMaxCityHouses; ++h)
            sRequire(city->getCityTax(h) == city->getCityTax(0), "an older save's shared tax rate was not kept for every house");
    sRun(*game, 600);
    sRequire(!game->finishedLevel || sEnv("SAVE_PROBE_ALLOW_END") == "1", "the game ended within 600 cycles");
    const auto worms = sReport(*game, "after 600 cycles");
    expectNativeWorms(*game, worms, "after 600 cycles");
    const size_t units = unitList.size(), structures = structureList.size();
    const Uint32 cycle = game->getGameCycleCount();
    std::vector<int16_t> taxRates;
    if(city && city->isInitialized())
        for(int h = 0; h < DuneCity::kMaxCityHouses; ++h) {
            city->setCityTax(h, static_cast<int16_t>(3 + h % 15));
            taxRates.push_back(city->getCityTax(h));
        }
    const auto objectDataHash = game->objectData.getEffectiveHash();
    sRequire(game->saveGame(resaved), "Could not re-save");
    sEnd(game);
    game = sStart(GameInitSettings(resaved));
    sRequire(game->getLoadedSavegameVersion() == SAVEGAMEVERSION, "the re-save is not the current savegame version");
    expectNativeWorms(*game, sReport(*game, "re-saved and loaded"), "re-saved and loaded");
    sRequire(unitList.size() == units && structureList.size() == structures && game->getGameCycleCount() == cycle,
             "the re-saved game differs from the game that was saved");
    sRequire(game->objectData.getEffectiveHash() == objectDataHash
                 && game->getGameInitSettings().getGameOptions().getHash() == originalRules,
             "the re-save changed loaded blueprints or All Units/capture rules");
    for(int h = 0; h < NUM_HOUSES; ++h)
        sRequire(game->objectData.getInfantryBalanceVariant(h) == infantrySelectors[h],
                 "a house's infantry selector did not survive the current-format re-save");
    if(auto* reloaded = game->getCitySimulation(); !taxRates.empty())
        for(int h = 0; h < DuneCity::kMaxCityHouses; ++h)
            sRequire(reloaded && reloaded->getCityTax(h) == taxRates[h], "a house's tax rate did not survive the save");
    sRun(*game, 60);
    sEnd(game);
    SDL_Log("SAVE_PROBE: round trip of a %s save: ok", old ? "previous-version" : "current-version");
}


// ---- coop-load: "Load Campaign Save" hosted as co-op, started from the lobby ----

constexpr int kSeatHuman = 0, kSeatOpen = -1;   // PLAYER_HUMAN / PLAYER_OPEN of CustomGamePlayers.cpp

/// A crash leaves no message: the last stage in the log says where it happened.
void sStage(const std::string& label, const char* stage) { SDL_Log("SAVE_PROBE: %s: stage %s", label.c_str(), stage); }

std::string sUserDir(const char* folder) {
    char path[FILENAME_MAX];
    fnkdat(folder, path, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT);
    return path;
}

/// The settings the co-op menu hands the lobby for a chosen save: the statements of
/// SinglePlayerSkirmishMenu::onChildWindowClose and hostCoopGame, in their order.
GameInitSettings sCoopLobbySettings(const std::string& path) {
    const auto data = readCompleteFile(path);
    IMemoryStream stream(data.data(), data.size());
    GameInitSettings::HouseInfoList houses;
    auto saved = GameInitSettings::readSaveSetup(stream, houses);
    sRequire(isScenarioGameType(saved.getGameType()), path + ": the co-op menu would refuse this save");
    GameInitSettings init(path, data, settings.general.playerName + "'s Campaign Co-op");
    init.configureCoopSave(saved, houses);
    WorkshopGameContent::resolveMod(init);
    init.enableCoop(true, settings.general.playerName + "'s Campaign Co-op");
    sRequire(init.getGameType() == GameType::LoadCoop, path + ": the lobby did not get a co-op load");
    return init;
}

/// A new single-player campaign as the campaign menu starts it (SinglePlayerMenu): the player
/// alone in the chosen house, the default enemy in every other house.
GameInitSettings sCampaignSettings(HOUSETYPE player) {
    GameInitSettings init(player, effectiveGameOptions, 1);
    for(int h = 0; h < NUM_HOUSES; ++h) {
        if(!isHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), h == player ? 1 : 2);
        info.addPlayerInfo(h == player ? GameInitSettings::PlayerInfo(settings.general.playerName, HUMANPLAYERCLASS)
                                       : GameInitSettings::PlayerInfo(sHouse(h), EnemyDifficultyPolicy::kDefaultEnemy));
        init.addHouseInfo(info);
    }
    return init;
}

struct CoopSeat { std::string name, playerClass; };

std::string sRoster(const House& house) {
    std::string text;
    for(const auto& player : house.getPlayerList())
        text += (text.empty() ? "" : ", ") + player->getPlayername() + " (" + player->getPlayerclass() + ")";
    return text;
}

/// Opens the real co-op lobby for SAVE, seats PARTNER (or leaves "Open: human co-op"), checks the
/// host may press Start, and starts the game from the roster the lobby sends, as its countdown does.
/// Asserts the controllers the running game ends up with.
std::unique_ptr<Game> sHostCoopSave(const std::string& label, const std::string& save, const CoopSeat* partner,
                                    Uint32 expectedCycle) {
    sStage(label, "co-op menu settings");
    GameInitSettings init = sCoopLobbySettings(save);
    const HOUSETYPE houseID = init.getHouseID();
    {
        sStage(label, "lobby");
        CustomGamePlayers lobby(init, true, true);
        sRequire(lobby.getSeatPlayer(0) == kSeatHuman && lobby.getSeatName(0) == settings.general.playerName,
                 label + ": the host is not seated as Player 1");
        sRequire(lobby.getSeatPlayer(1) == kSeatOpen, label + ": Player 2 does not open as 'Open: human co-op'");
        if(partner && partner->playerClass == HUMANPLAYERCLASS) {
            lobby.setPlayer2Slot(partner->name, 1);
            sRequire(lobby.getSeatPlayer(1) == kSeatHuman, label + ": the second human was not seated");
        } else if(partner) {
            sRequire(lobby.selectSeatPlayer(1, PlayerFactory::getIndexByPlayerClass(partner->playerClass)),
                     label + ": Player 2 does not offer " + partner->playerClass);
        }
        sStage(label, "lobby start gate");
        lobby.update();
        sRequire(lobby.nextButton.isEnabled(), label + ": Start Campaign is disabled");
        lobby.addAllPlayersToGameInitSettings();
        init = lobby.gameInitSettings;
        sStage(label, "lobby closed");
    }
    size_t sent = 0;
    for(const auto& info : init.getHouseInfoList())
        if(info.houseID == houseID) sent = info.playerInfoList.size();
    sRequire(sent == (partner ? 2u : 1u), label + ": the lobby sent " + std::to_string(sent) + " controllers");

    sStage(label, "load");
    auto game = sStart(init);   // startMultiPlayerGame: new Game, initGame(lobby settings)
    House* house = game->getHouse(houseID);
    sRequire(house != nullptr, label + ": the saved player house is gone");
    SDL_Log("SAVE_PROBE: %s: cycle %u, %s controllers: %s", label.c_str(), game->getGameCycleCount(),
            sHouse(houseID).c_str(), sRoster(*house).c_str());
    const auto& players = house->getPlayerList();
    sRequire(players.size() == (partner ? 2u : 1u),
             label + ": " + std::to_string(players.size()) + " controllers in the loaded house");
    auto* host = dynamic_cast<HumanPlayer*>(players.front().get());
    sRequire(host && host->getPlayername() == settings.general.playerName, label + ": Player 1 is not the host");
    sRequire(pLocalPlayer == host && pLocalHouse == house, label + ": the host does not control the house");
    sRequire(game->getPlayerByName(settings.general.playerName) == host, label + ": the host is not registered by name");
    sRequire(!house->isAI(), label + ": the players' house is marked as an AI house");
    if(partner) {
        // A human keeps the name seated in the lobby; the lobby names an AI partner itself.
        const bool humanPartner = partner->playerClass == HUMANPLAYERCLASS;
        sRequire(players.back()->getPlayerclass() == partner->playerClass
                     && (!humanPartner || players.back()->getPlayername() == partner->name)
                     && (dynamic_cast<HumanPlayer*>(players.back().get()) != nullptr) == humanPartner,
                 label + ": Player 2 is " + players.back()->getPlayername() + " (" + players.back()->getPlayerclass() + ")");
        sRequire(game->getPlayerByName(players.back()->getPlayername()) == players.back().get(),
                 label + ": the partner is not registered by name");
    }
    sRequire(game->gameType == GameType::CampaignCoop && game->getGameInitSettings().isMultiplePlayersPerHouse(),
             label + ": the loaded game is not a co-op campaign a partner can join");
    sRequire(game->getGameCycleCount() == expectedCycle, label + ": the game did not resume at the saved cycle");
    return game;
}

void coopLoad() {
    sRequire(RandomSkirmish::activateMod("vanilla"), "Mod vanilla did not activate");
    const std::string hostName = settings.general.playerName;
    const std::string soloSave = sUserDir("save/") + "coop-probe-campaign.dls";
    const std::string onlineSave = sUserDir("mpsave/") + "coop-probe-online-solo.dls";
    const std::string sharedSave = sUserDir("mpsave/") + "coop-probe-shared.dls";
    const CoopSeat bot{"", "qBotSupportHard"}, human{"Keyboard partner", HUMANPLAYERCLASS};

    // An ordinary single-player campaign game, saved where "Load Campaign Save" looks.
    sStage("campaign", "new game");
    auto game = sStart(sCampaignSettings(HOUSE_HARKONNEN));
    sRequire(pLocalHouse == game->getHouse(HOUSE_HARKONNEN) && pLocalPlayer, "the campaign did not seat the player");
    sStage("campaign", "run");
    sRun(*game, 300);
    sStage("campaign", "save");
    sRequire(!game->finishedLevel, "the campaign mission ended before the save");
    const Uint32 savedCycle = game->getGameCycleCount();
    const auto units = unitList.size(), structures = structureList.size();
    sRequire(game->getHouse(HOUSE_HARKONNEN) && game->getHouse(HOUSE_HARKONNEN)->getPlayerList().size() == 1,
             "the single-player campaign house does not have exactly one controller");
    sRequire(game->saveGame(soloSave), "Could not write " + soloSave);
    sStage("campaign", "end");
    sEnd(game);

    // 1. The reported case: Player 2 left on "Open: human co-op", Start Campaign.
    game = sHostCoopSave("solo", soloSave, nullptr, savedCycle);
    sRequire(unitList.size() == units && structureList.size() == structures, "solo: the loaded world differs from the save");
    sRun(*game, 300);
    sRequire(!game->finishedLevel && game->getGameCycleCount() == savedCycle + 300, "solo: the game did not keep running");
    // The online campaign played alone, saved from its in-game menu (where "Load Co-op Save" looks).
    const Uint32 onlineCycle = game->getGameCycleCount();
    sRequire(game->saveGame(onlineSave), "Could not write " + onlineSave);
    // Below the network: the roster a hot join asks the running house for. The partner is added
    // beside the host. (The join handshake itself is late_join_probe's subject, not this one's.)
    House* house = game->getHouse(HOUSE_HARKONNEN);
    house->configureNetworkPlayers({{hostName, HUMANPLAYERCLASS}, {human.name, HUMANPLAYERCLASS}});
    sRequire(house->getPlayerList().size() == 2 && dynamic_cast<HumanPlayer*>(house->getPlayerList().back().get())
                 && house->getPlayerList().back()->getPlayername() == human.name && !house->isAI()
                 && pLocalPlayer == house->getPlayerList().front().get(),
             "solo: a joining partner was not added beside the host");
    // The co-op game with both humans in it, saved where "Load Co-op Save" looks.
    const Uint32 sharedCycle = game->getGameCycleCount();
    sRequire(game->saveGame(sharedSave), "Could not write " + sharedSave);
    sEnd(game);

    // 2. The save of an online campaign played alone, hosted alone again.
    game = sHostCoopSave("solo from an online solo save", onlineSave, nullptr, onlineCycle);
    sRun(*game, 300);
    sRequire(!game->finishedLevel && game->getGameCycleCount() == onlineCycle + 300, "online solo: the game did not keep running");
    sEnd(game);

    // 3. A save that held a partner, hosted by one player alone: the partner does not come back.
    game = sHostCoopSave("alone from a two-player save", sharedSave, nullptr, sharedCycle);
    sRequire(game->getPlayerByName(human.name) == nullptr, "alone: the absent partner is still registered");
    sRun(*game, 300);
    sRequire(!game->finishedLevel && game->getGameCycleCount() == sharedCycle + 300, "alone: the game did not keep running");
    sEnd(game);

    // 4. A QuantBot partner chosen for Player 2 (the path that already worked).
    game = sHostCoopSave("QuantBot partner", soloSave, &bot, savedCycle);
    sRun(*game, 300);
    sRequire(!game->finishedLevel && game->getGameCycleCount() == savedCycle + 300, "QuantBot partner: the game did not keep running");
    sEnd(game);

    // 5. Both humans in the lobby, from the single-player save and from the two-player save.
    game = sHostCoopSave("second human", soloSave, &human, savedCycle);
    sEnd(game);
    game = sHostCoopSave("both humans return", sharedSave, &human, sharedCycle);
    sEnd(game);
    SDL_Log("SAVE_PROBE: co-op campaign saves load alone, with a QuantBot partner and with a second human: ok");
}
#endif

}

int runSaveRoundtripProbe() {
    settings.general.playerName = "Save tester";
    settings.network.metaServer = "http://127.0.0.1:1/";
    const std::string kind = sEnv("SAVE_PROBE_CASE");
    try {
#ifdef SAVE_PROBE_MAKER
        if(kind == "make-save") {
            makeSave("vanilla", "4P - 128x64 - Gamma Sector", {HOUSE_ATREIDES, HOUSE_HARKONNEN, HOUSE_ORDOS, HOUSE_SARDAUKAR});
            makeSave("dunecity", "2P - 128x128 - 1v1 - Habbanya-Penny", {HOUSE_ATREIDES, HOUSE_HARKONNEN});
        }
#else
        if(kind == "load") loadSave();
        else if(kind == "coop-load") coopLoad();
#endif
        else sRequire(false, "Unknown case " + kind);
    } catch(const std::exception& e) {
        SDL_Log("SAVE_PROBE_FAIL: %s", e.what());
        return MENU_QUIT_DEFAULT;
    }
    SDL_Log("SAVE_PROBE_PASS: %s", kind.c_str());
    return MENU_QUIT_DEFAULT;
}
