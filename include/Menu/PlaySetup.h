#ifndef PLAYSETUP_H
#define PLAYSETUP_H

#include <GameInitSettings.h>
#include <Network/ChangeEventList.h>
#include <mod/ModInfo.h>
#include <string>
#include <vector>

// Local setup only: no connection is opened until the player chooses Create Lobby.
struct CustomPlaySetup {
    std::vector<std::string> maps;
    std::vector<ModInfo> mods;
    int map = 0;
    std::string mapFolder;      ///< folder open in the map chooser; empty = all skirmish maps
    std::string playerMod;      ///< the mod the player picked, when the chosen map brought its own
    int mod = 0;
    bool online = false;
    bool publicGame = true;
    bool allowJoinAfterStart = true;
    bool sharedHouse = false;
    // A Builder QuantBot shares the local player's house (its Player 2 seat). Needs two
    // controllers per house, so the match is created as a shared-house match while it is on.
    bool aiSupport = false;
    bool multiplePlayersPerHouse() const { return sharedHouse || aiSupport; }
    // Offline only: leave every faction to an AI and watch. Survives the map/mod/rules
    // rebuilds because it lives here rather than in the rebuilt GameInitSettings, and is
    // cleared whenever `online` is chosen so a host can never become a local observer.
    bool spectate = false;
    SettingsClass::GameOptionsClass rules;
    ChangeEventList players;
};

constexpr int MENU_SETUP_CHANGED = -20;
constexpr int MENU_SETUP_HOST = -21;
constexpr int MENU_SETUP_MAP = -22;
constexpr int MENU_SETUP_PLAYERS = -23;
// The Offline/Online choice is remembered separately for the campaign and for custom
// games; the two menus are entered for different reasons and share no other state.
enum class PlayModeScope { Campaign, CustomGame };
void rememberPlayMode(PlayModeScope scope, bool online);
// The mod a player picks for a custom game is remembered across maps, menus and
// restarts. Mods activated automatically (a save, a join, a campaign) do not change it.
void rememberCustomGameMod(const std::string& modName);
SettingsClass::GameOptionsClass initialCustomGameRules();
/// The Tournament Edition is played on its own duel maps ("2P - 64x64 - TE - <name>.ini"): the first of them while
/// that mod is active, or -1. The player can still choose any other map.
int firstDuelMap(const std::vector<std::string>& maps);
// A generated-map start skips the map browser. Civilization Wars uses its fixed three-lane
// generator and CivWars mod; randomMap otherwise uses Random Skirmish for the active mod.
// Cancelling either generator leaves without opening a connection.
// initialRules carries a generator's selected rules into its online setup without changing defaults.
void playCustomGame(bool online, bool publicGame = true, bool randomMap = false, bool civilizationWars = false,
                    const SettingsClass::GameOptionsClass* initialRules = nullptr);
void showGameLibrary(bool replays = false);

#endif
