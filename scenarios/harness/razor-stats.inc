// The Stats window and the in-game music switch in the Razor mod (Stefan's save m8, 27.12.2026: his 78 Rocket
// Troopers stood on page two behind rows of zeros, and Razor's own units had no share of their own).
#include <FileClasses/FileManager.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/LoadSavePNG.h>
#include <FileClasses/music/AlternativeMusicPlayer.h>
#include <GUI/dune/HouseStatsWindow.h>
#include <GUI/dune/InGameSettingsMenu.h>
#include <main.h>
#include <misc/draw_util.h>
#include <players/QuantBot.h>

namespace RazorStatsProbe {

using RazorCombatProbe::require;

inline void capture(Window& window, const std::string& name) {
    const char* out = std::getenv("SCENARIO_OUT");
    if(out == nullptr) return;
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    window.draw(Point(0, 0));
    window.drawOverlay(Point(0, 0));
    auto image = renderReadSurface(renderer);
    require(image && SavePNG(image.get(), (std::string(out) + "/" + name + ".png").c_str()) == 0, name + " capture failed");
}

/// Reads the window as a player does: every share under the name the mod uses, 100% in all, no empty rows.
inline void checkStats(const std::vector<int>& fielded, const std::string& picture) {
    HouseStatsWindow window;
    int total = 0;
    std::vector<std::string> shares, units;
    for(const auto& row : window.allocationRows) {
        if(row->name.getText().empty()) continue;
        shares.push_back(row->name.getText());
        SDL_Log("RAZOR_SHARE: unit=%s performance=%s goal=%s", row->name.getText().c_str(), row->performance.getText().c_str(), row->goal.getText().c_str());
        if(row->goal.getText() != "-") total += std::lround(std::stod(row->goal.getText())*100);
    }
    require(total == 10000, "The army shares add up to " + std::to_string(total) + " of 10000");
    for(const auto& row : window.rows) {
        if(row->name.getText().empty()) continue;
        units.push_back(row->name.getText());
        SDL_Log("RAZOR_UNIT_ROW: unit=%s active=%s kills=%s deaths=%s damage=%s", row->name.getText().c_str(), row->active.getText().c_str(),
                row->kills.getText().c_str(), row->deaths.getText().c_str(), row->damage.getText().c_str());
        require(row->active.getText() != "0" || row->kills.getText() != "0" || row->deaths.getText() != "0" || row->damage.getText() != "0",
                row->name.getText() + " is listed without anything to show");
    }
    const auto has = [](const std::vector<std::string>& names, int item) {
        return std::find(names.begin(), names.end(), resolveItemName(item)) != names.end();
    };
    for(const int item : fielded) {
        require(has(units, item), resolveItemName(item) + " is not on the first page of the unit table");
        require(has(shares, item), resolveItemName(item) + " has no share of its own in the army allocation");
    }
    capture(window, picture);
}

/// The music controls are heard at once, Next track advances, and Cancel takes everything back.
inline void checkMusic(const std::string& picture) {
    const bool playMusic = settings.audio.playMusic, cd = settings.audio.cdSoundtrack;
    const std::string savedSoundtrack = settings.audio.soundtrack;
    settings.audio.playMusic = settings.audio.cdSoundtrack = false;
    settings.audio.soundtrack.clear();
    updateMusicPlayerForActiveMod();
    musicPlayer->setMusic(false);
    {
        InGameSettingsMenu menu;
        auto pick = [&](const std::string& id) {
            for(std::size_t i = 0; i < menu.soundtrackChoices.size(); ++i) {
                if(menu.soundtrackChoices[i].id == id) {
                    menu.soundtrackDropDownBox.setSelectedItem(static_cast<int>(i), true);
                    return;
                }
            }
            require(false, "Soundtrack choice missing from in-game settings: " + id);
        };

        require(menu.musicButton.getText() == "Music off" && !menu.nextTrackButton.isEnabled(),
                "The menu does not show music off and next track disabled");
        menu.musicButton.pOnClick();
        require(musicPlayer->isMusicPlaying() && menu.musicButton.getText() == "Music on" && menu.nextTrackButton.isEnabled(),
                "The menu did not start the music");
        const std::string defaultSongs = musicPlayer->getModSoundtrack();

        pick("sega");
        auto* sega = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
        require(sega != nullptr && musicPlayer->isMusicPlaying() && sega->pack.trackCount(MUSIC_PEACE) == 5,
                "The menu did not switch to Sega Mega Drive music");

        const int beforeTrack = sega->thisMusicID;
        menu.nextTrackButton.pOnClick();
        require(musicPlayer->isMusicPlaying() && sega->thisMusicID != beforeTrack,
                "Next track did not advance to another song");

        pick("razor_cd");
        auto* razorCd = dynamic_cast<AlternativeMusicPlayer*>(musicPlayer.get());
        require(razorCd != nullptr && musicPlayer->isMusicPlaying()
                && musicPlayer->getModSoundtrack() == FileManager::getModDataDirectory("Razor", "music_cd")
                && razorCd->pack.trackCount(MUSIC_ATTACK) == 10,
                "The menu did not switch to the Razor CD soundtrack");

        capture(menu, picture);
        menu.soundtrackDropDownBox.bShowListBox = true;
        capture(menu, picture + "-open");
        menu.soundtrackDropDownBox.bShowListBox = false;

        pick("classic");
        require(musicPlayer->getModSoundtrack().empty() && musicPlayer->isMusicPlaying(),
                "The menu did not switch to Classic PC music");

        menu.onCancel();
        require(!musicPlayer->isMusicPlaying() && !settings.audio.playMusic && settings.audio.soundtrack.empty()
                && !settings.audio.cdSoundtrack && musicPlayer->getModSoundtrack() == defaultSongs,
                "Cancel did not take the music back");

        menu.musicButton.pOnClick();
        pick("sega");
        menu.onOK();
    }
    INIFile config(getConfigFilepath());
    require(config.getBoolValue("Audio", "Play Music", false) && config.getStringValue("Audio", "Soundtrack") == "sega",
            "The music selection made in the game is not remembered");
    settings.audio.playMusic = playMusic;
    settings.audio.cdSoundtrack = cd;
    settings.audio.soundtrack = savedSoundtrack;
    updateMusicPlayerForActiveMod();
    musicPlayer->setMusic(playMusic, MUSIC_MENU);
}

inline void check() {
    auto game = RazorCombatProbe::field("qBotHard");
    House* house = game->getHouse(HOUSE_ATREIDES);
    int x = 8;
    for(const int item : {Structure_ConstructionYard, Structure_Refinery, Structure_WindTrap, Structure_WindTrap, Structure_WindTrap,
                          Structure_Radar, Structure_HighTechFactory, Structure_LightFactory, Structure_HeavyFactory,
                          Structure_Barracks, Structure_WOR}) {
        require(house->placeStructure(NONE_ID, item, x % 32 + 4, 8 + x/32*5, true, true) != nullptr, "Could not place " + resolveItemName(item));
        x += 4;
    }
    const std::vector<int> fielded{Unit_Soldier, Unit_Trooper, Unit_FlameTank, Unit_RocketTrike, Unit_Tank};
    x = 8;
    for(const int item : fielded) RazorCombatProbe::place(*game, HOUSE_ATREIDES, item, Coord(x += 2, 30));
    const QuantBot* bot = nullptr;
    for(const auto& player : house->getPlayerList()) if(const auto* found = dynamic_cast<const QuantBot*>(player.get())) bot = found;
    require(bot != nullptr, "No QuantBot on the player's house");
    for(int cycle = 0; cycle < 6000 && !bot->getAllocationSnapshot().ready; ++cycle) game->updateGameState();
    require(bot->getAllocationSnapshot().ready, "QuantBot planned no army");
    checkStats(fielded, "stats-razor");

    // Simulate strong Rocket Troopers vs weak Raiders + moderate Tanks and visible enemy air:
    // Rocket Trooper and Raider must be scored and budgeted separately, infantry must ramp up with
    // evidence rather than snapping to 80% on low losses, and the Stats Anti-air floor note must
    // match the whole-army scale shown in the table.
    CombatReward::Totals trooperReward{}; trooperReward.damageMilli = 16000000; trooperReward.hpRemovedMilli = 16000000; trooperReward.kills = 20;
    CombatReward::Totals soldierReward{}; soldierReward.damageMilli = 2000000; soldierReward.hpRemovedMilli = 2000000; soldierReward.kills = 4;
    CombatReward::Totals tankReward{}; tankReward.damageMilli = 12000000; tankReward.hpRemovedMilli = 12000000; tankReward.kills = 15;
    house->addCombatReward(Unit_Trooper, trooperReward);
    house->addCombatReward(Unit_Soldier, soldierReward);
    house->addCombatReward(Unit_Tank, tankReward);
    for(int i = 0; i < 3; ++i) { house->incrementUnits(Unit_Trooper); house->decrementUnits(Unit_Trooper, true); }
    for(int i = 0; i < 20; ++i) { house->incrementUnits(Unit_Soldier); house->decrementUnits(Unit_Soldier, true); }
    for(int i = 0; i < 10; ++i) { house->incrementUnits(Unit_Tank); house->decrementUnits(Unit_Tank, true); }
    // Field enough army value so evidence confidence is partial (~40-55%), verifying the ramp-up.
    for(int i = 0; i < 20; ++i) RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(6 + (i % 10) * 2, 34 + (i / 10) * 2));
    auto* enemyAir = game->getHouse(HOUSE_HARKONNEN)->createUnit(Unit_EliteOrnithopter, true);
    require(enemyAir != nullptr, "Could not create enemy Orka");
    enemyAir->deploy(Coord(16, 20));
    const Uint32 beforeCycle = bot->getAllocationSnapshot().cycle;
    for(int cycle = 0; cycle < 6000 && (bot->getAllocationSnapshot().cycle == beforeCycle || !bot->getAllocationSnapshot().learning); ++cycle)
        game->updateGameState();
    const auto& snap = bot->getAllocationSnapshot();
    require(snap.learning, "QuantBot did not enter measured learning mode");
    require(snap.trooper.allocated && snap.soldier.allocated, "Both Rocket Trooper and Raider must be allocated");
    require(snap.trooper.score > snap.soldier.score * 4, "Rocket Trooper score must reflect its own performance, separate from Raider");
    require(snap.trooper.targetBps > snap.soldier.targetBps * 2, "Rocket Trooper share must exceed weak Raider share");
    require(snap.trooper.targetBps > 2000 && snap.trooper.targetBps < 7500,
            "Rocket Trooper share should ramp with evidence instead of snapping to 80%: got " + std::to_string(snap.trooper.targetBps));
    checkStats(fielded, "stats-razor-measured");
    if(snap.antiAirFloorBps > 0) {
        HouseStatsWindow window;
        const int vehicleBudget = std::max(0, 10000 - snap.trooper.targetBps - snap.soldier.targetBps);
        const int expectedFloor = static_cast<int>(int64_t(snap.antiAirFloorBps) * vehicleBudget / 10000);
        const std::string expectedText = fmt::sprintf("%d.%02d%%", expectedFloor / 100, expectedFloor % 100);
        require(window.allocationNoteLabel.getText().find(expectedText) != std::string::npos,
                "Anti-air floor note (" + window.allocationNoteLabel.getText() + ") did not match whole-army scale " + expectedText);
    }

    checkMusic("ingame-settings-razor");
    SDL_Log("RAZOR_STATS: passed");

    game.reset();
    currentGame = nullptr;
    pLocalHouse = nullptr;
    pLocalPlayer = nullptr;
    resetHouseVisualHouseMapping();
}

} // namespace RazorStatsProbe
