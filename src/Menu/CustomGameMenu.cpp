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

#include <Menu/CustomGameMenu.h>
#include <Menu/CustomGamePlayers.h>
#include <Menu/Dune2RReadinessMenu.h>
#include <Menu/PlaySetup.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Menu/CivWarsMenu.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/INIFile.h>

#include <GUI/Spacer.h>
#include <GUI/GUIStyle.h>
#include <GUI/dune/GameOptionsWindow.h>
#include <GUI/dune/LoadSaveWindow.h>
#include <GUI/dune/DuneStyle.h>

#include <misc/fnkdat.h>
#include <misc/FileSystem.h>
#include <misc/draw_util.h>
#include <misc/FrameYield.h>
#include <misc/format.h>
#include <misc/string_util.h>
#include <misc/TextFit.h>
#include <misc/Translation.h>

#include <INIMap/INIMapPreviewCreator.h>
#include <GameInitSettings.h>
#include <Network/WorkshopGameContent.h>
#include <GUI/MsgBox.h>

#include <globals.h>
#include <main.h>
#include <mod/ModManager.h>

#include <algorithm>
#include <array>
#include <map>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace {

// Folders of the list that are not a collection; no directory can have these names.
constexpr const char* kAllMaps = "*";
constexpr const char* kAllSkirmish = "*skirmish";
constexpr const char* kAllMissions = "*missions";

enum SortOrder { SortMostPlayed, SortName, SortSmallest, SortLargest };

bool inFolder(const MapLibrary::Map& map, const std::string& folder) {
    return folder == kAllMaps || (folder == kAllSkirmish && !map.mission) || (folder == kAllMissions && map.mission)
        || map.collection == folder;
}

int sizeBand(const MapLibrary::Map& map) {
    const int extent = map.extent();
    return extent <= 64 ? 1 : extent <= 128 ? 2 : extent <= 192 ? 3 : extent <= 256 ? 4 : 5;
}

/// "Atreides 2" before "Atreides 10".
bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while(i < a.size() && j < b.size()) {
        if(std::isdigit(static_cast<unsigned char>(a[i])) && std::isdigit(static_cast<unsigned char>(b[j]))) {
            size_t endA = i, endB = j;
            while(endA < a.size() && std::isdigit(static_cast<unsigned char>(a[endA]))) ++endA;
            while(endB < b.size() && std::isdigit(static_cast<unsigned char>(b[endB]))) ++endB;
            while(i < endA - 1 && a[i] == '0') ++i;
            while(j < endB - 1 && b[j] == '0') ++j;
            const int order = endA - i != endB - j ? (endA - i < endB - j ? -1 : 1) : a.compare(i, endA - i, b, j, endB - j);
            if(order != 0) return order < 0;
            i = endA; j = endB;
        } else {
            if(a[i] != b[j]) return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]);
            ++i; ++j;
        }
    }
    return a.size() - i < b.size() - j;
}

/// Five stars, the first `stars` of them lit. The fonts have no star.
void drawStars(SDL_Surface* surface, int stars, const SDL_Rect& cell) {
    constexpr const char* kStar[] = {"....#....", "....#....", "...###...", "#########", ".#######.",
                                     "..#####..", "..#####..", ".###.###.", ".#.....#."};
    for(int star = 0; star < 5; ++star)
        for(int y = 0; y < 9; ++y)
            for(int x = 0; x < 9; ++x) {
                if(kStar[y][x] != '#') continue;
                const SDL_Rect dot{cell.x + 3 + star * 10 + x, cell.y + (cell.h - 9) / 2 + y, 1, 1};
                SDL_FillRect(surface, &dot, star < stars ? COLOR_RGB(255, 205, 96) : COLOR_RGB(122, 84, 54));
            }
}

} // namespace

CustomGameMenu::CustomGameMenu(bool multiplayer, bool LANServer, CustomPlaySetup* newSetup)
 : MenuBase(), setup(newSetup), bMultiplayer(multiplayer), bLANServer(LANServer),
   currentGameOptions(newSetup ? newSetup->rules : effectiveGameOptions) {
    // set up window
    SDL_Texture *pBackground = pGFXManager->getUIGraphic(UI_MenuBackground);
    setBackground(pBackground);
    resize(getTextureSize(pBackground));

    setWindowWidget(&windowWidget);

    windowWidget.addWidget(&mainVBox, Point(24,23), Point(getRendererWidth() - 48, getRendererHeight() - 32));

    captionLabel.setText(setup ? _("Custom Game — Choose Map") : bMultiplayer ? (bLANServer ? _("LAN Game") : _("Internet Game")) : _("Custom Game"));
    captionLabel.setAlignment(Alignment_HCenter);
    mainVBox.addWidget(&captionLabel, 24);
    mainVBox.addWidget(VSpacer::create(6));
    if(setup) {
        connectionChoice.addEntry(_("Offline"));
        connectionChoice.addEntry(_("Online"));
        connectionChoice.setSelectedItem(setup->online ? 1 : 0);
        connectionChoice.setOnSelectionChange([this](bool interactive) {
            const bool online = connectionChoice.getSelectedIndex() == 1;
            // Remember the player's own choice; a programmatic online flow keeps its preference.
            if(interactive) rememberPlayMode(PlayModeScope::CustomGame, online);
            visibilityChoice.setVisible(online);
            visibilityChoice.setEnabled(online);
            allowJoinAfterStartCheckbox.setVisible(online);
            allowJoinAfterStartCheckbox.setEnabled(online && OnlineModPolicy::approved());
        });
        connectionRow.addWidget(&connectionChoice, 130);
        connectionRow.addWidget(HSpacer::create(8));
        visibilityChoice.addEntry(_("Private - invite code"));
        visibilityChoice.addEntry(_("Public - anyone"));
        visibilityChoice.setSelectedItem(setup->publicGame ? 1 : 0);
        visibilityChoice.setVisible(setup->online);
        visibilityChoice.setEnabled(setup->online);
        connectionRow.addWidget(&visibilityChoice, 180);
        connectionRow.addWidget(HSpacer::create(12));
        allowJoinAfterStartCheckbox.setText(_("Allow hot join"));
        allowJoinAfterStartCheckbox.setChecked(setup->allowJoinAfterStart && OnlineModPolicy::approved());
        allowJoinAfterStartCheckbox.setVisible(setup->online);
        allowJoinAfterStartCheckbox.setEnabled(setup->online && OnlineModPolicy::approved());
        connectionRow.addWidget(&allowJoinAfterStartCheckbox, 150);
        connectionRow.addWidget(Spacer::create());
        mainVBox.addWidget(&connectionRow, 24);
        mainVBox.addWidget(VSpacer::create(6));
    }

    searchLabel.setText(_("Search") + ":");
    searchRow.addWidget(&searchLabel, 60);
    searchBox.setMaximumTextLength(60);
    searchBox.setHint(_("Name, author, mod, campaign, house, 128x128, 2v2"));
    searchBox.setOnTextChange([this](bool interactive) { if(interactive) onSearchChange(); });
    searchBox.setOnReturn([this]() { mapList.setActive(); });
    searchRow.addWidget(&searchBox, 1.0);
    searchRow.addWidget(HSpacer::create(6));
    for(const char* label : {N_("Most played"), N_("Name"), N_("Smallest first"), N_("Largest first")}) sortChoice.addEntry(_(label));
    sortChoice.setSelectedItem(SortMostPlayed);
    sortChoice.setOnSelectionChange([this](bool interactive) { if(interactive) rebuildMapList(); });
    searchRow.addWidget(&sortChoice, 150);
    mainVBox.addWidget(&searchRow, 24);
    mainVBox.addWidget(VSpacer::create(4));

    for(auto* filter : {&playersFilter, &sizeFilter, &modFilter, &authorFilter}) {
        filter->setOnSelectionChange([this](bool interactive) { if(interactive) rebuildMapList(); });
        filterRow.addWidget(filter, 1.0);
        filterRow.addWidget(HSpacer::create(6));
    }
    clearButton.setText(_("Clear"));
    clearButton.setOnClick([this]() {
        clearFilters();
        rebuildMapList();
    });
    filterRow.addWidget(&clearButton, 70);
    mainVBox.addWidget(&filterRow, 24);
    mainVBox.addWidget(VSpacer::create(6));

    mainVBox.addWidget(&mainHBox, 1.0);

    // Folders | maps | the selected map
    const int width = getRendererWidth() - 48;
    const bool compact = width < 700;
    const int detailsWidth = compact ? 136 : 210;
    constexpr int folderWidth = 190;
    const bool roomy = width - folderWidth - detailsWidth >= 340;
    folderList.setAutohideScrollbar(false);
    folderList.setColumns({32});
    folderList.setOnSelectionChange([this](bool interactive) {
        const int row = folderList.getSelectedIndex();
        if(!interactive || row < 0 || row >= static_cast<int>(folders.size())) return;
        folder = folders[row];
        if(!folderBeforeSearch.empty()) folderBeforeSearch = folder;    // stay here, also when the search is cleared
        rebuildMapList();
    });
    mainHBox.addWidget(&folderList, folderWidth);
    mainHBox.addWidget(HSpacer::create(8));
    mainHBox.addWidget(&leftVBox, 1.0);
    const std::vector<int> columns = roomy ? std::vector<int>{62, 62, 56} : std::vector<int>{56, 54};
    const int scrollbarWidth = ScrollBar().getMinimumSize().x;
    mapListHeader.addWidget(Label::create(_("Map")), 1.0);
    mapListHeader.addWidget(Label::create(_("Players")), columns[0]);
    if(roomy) mapListHeader.addWidget(Label::create(_("Size")), columns[1]);
    mapListHeader.addWidget(Label::create(_("Played")), columns.back() + scrollbarWidth);
    leftVBox.addWidget(&mapListHeader, 16);
    mapList.setColumns(columns);
    mapList.setEntryPainter([this](SDL_Surface* surface, int row, const SDL_Rect& cell) {
        if(row >= static_cast<int>(visibleMaps.size())) return;
        if(const int stars = mapEntries[visibleMaps[row]].stars; stars > 0) drawStars(surface, stars, cell);
    });
    mapList.setAutohideScrollbar(false);
    mapList.setOnSelectionChange(std::bind(&CustomGameMenu::onMapListSelectionChange, this, std::placeholders::_1));
    mapList.setOnDoubleClick(std::bind(&CustomGameMenu::onNext, this));
    leftVBox.addWidget(&mapList, 1.0);

    multiplePlayersPerHouseCheckbox.setText(setup ? _("Shared house") : _("Multiple players per house"));
    multiplePlayersPerHouseCheckbox.setChecked(setup ? setup->sharedHouse : settings.general.multiplePlayersPerHouse);
    multiplePlayersPerHouseCheckbox.setOnClick(std::bind(&CustomGameMenu::onMultiplePlayersPerHouseChange, this));
    optionsHBox.addWidget(&multiplePlayersPerHouseCheckbox);
    optionsHBox.addWidget(Spacer::create());
    modLabel.setText(_("Mod:"));
    optionsHBox.addWidget(&modLabel, 40);
    optionsHBox.addWidget(&modDropDown, compact ? 150 : 200);
    optionsHBox.addWidget(HSpacer::create(8));
    gameOptionsButton.setText(setup ? _("Game Rules") : _("Game Options..."));
    gameOptionsButton.setOnClick(std::bind(&CustomGameMenu::onGameOptions, this));
    optionsHBox.addWidget(&gameOptionsButton, 140);

    mainHBox.addWidget(HSpacer::create(8));
    mainHBox.addWidget(&rightVBox, detailsWidth);
    minimap.setSurface( GUIStyle::getInstance().createButtonSurface(130,130,_("Choose map"), true, false) );
    rightVBox.addWidget(&minimap);

    const bool tall = getRendererHeight() >= 560;
    rightVBox.addWidget(VSpacer::create(compact ? 2 : 6));
    mapTitle.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_Top));
    rightVBox.addWidget(&mapTitle, 36);
    rightVBox.addWidget(&mapPropertiesHBox, 0.01);
    if(!compact) mapPropertiesHBox.addWidget(&mapPropertyNamesVBox, 68);
    mapPropertiesHBox.addWidget(&mapPropertyValuesVBox, 1.0);
    const auto property = [this, compact](const std::string& name, Label& value) {
        if(!compact) mapPropertyNamesVBox.addWidget(Label::create(name + ":"));
        mapPropertyValuesVBox.addWidget(&value);
    };
    property(_("Players"), mapPropertyPlayers);
    property(_("Size"), mapPropertySize);
    property(_("Author"), mapPropertyAuthors);
    property(_("Made for"), mapPropertyMod);
    if(tall) {
        property(_("Start"), mapPropertyStart);
        property(_("License"), mapPropertyLicense);
    }
    rightVBox.addWidget(VSpacer::create(compact ? 0 : 4));
    mapPopularity.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_Top));
    rightVBox.addWidget(&mapPopularity, compact ? 17 : 34);

    availableMods = ModManager::instance().listModChoices();
    std::string activeModName = setup && !setup->mods.empty() ? setup->mods[setup->mod].name : ModManager::instance().getActiveModName();
    int activeIndex = 0;
    for (size_t i = 0; i < availableMods.size(); i++) {
        modDropDown.addEntry(availableMods[i].selectionLabel());
        if (availableMods[i].matchesSelectionName(activeModName)) {
            activeIndex = static_cast<int>(i);
        }
    }
    if (!availableMods.empty()) {
        modDropDown.setSelectedItem(activeIndex);
    }
    playerMod = setup && !setup->playerMod.empty() ? setup->playerMod : activeModName;
    modDropDown.setOnSelectionChange([this](bool interactive) {
        const int choice = modDropDown.getSelectedIndex();
        if(!interactive || choice < 0 || choice >= static_cast<int>(availableMods.size())) return;
        const auto& chosen = availableMods[choice].name;
        if(!setup) { playerMod = chosen; return; }   // takes effect with Next
        if(!activateShownMod()) return;
        // The player's own mod choice is what the next custom game starts from.
        playerMod = chosen;
        rememberCustomGameMod(chosen);
        // Choosing the canonical remaster starts its artwork readiness here, so
        // nobody has to visit the Asset Editor first. Cancelling leaves the
        // chooser open; Next checks again before a game is set up.
        const auto gate = ensureDune2RArtworkReady(chosen);
        if(!gate.ready && !gate.message.empty()) openWindow(MsgBox::create(gate.message));
        const std::string selected = getSelectedMapPath();
        loadMaps();     // the new mod may bring its own campaign
        if(const int duel = firstDuelMap(setup->maps); duel >= 0) selectMap(setup->maps[duel], MapLibrary::kTournamentDuels);
        else if(!selectMap(selected, folder)) rebuildMapList();
        showMod(chosen);    // the player's word is final for the map that is open
    });

    rightVBox.addWidget(Spacer::create());

    mainVBox.addWidget(VSpacer::create(6));
    mainVBox.addWidget(&optionsHBox, 24);
    mainVBox.addWidget(VSpacer::create(6));
    mainVBox.addWidget(&buttonHBox, 24);
    mainVBox.addWidget(VSpacer::create(4), 0.0);

    buttonHBox.addWidget(HSpacer::create(70));
    cancelButton.setText(_("Back"));
    cancelButton.setOnClick(std::bind(&CustomGameMenu::onCancel, this));
    buttonHBox.addWidget(&cancelButton, 0.1);

    buttonHBox.addWidget(Spacer::create(), 0.0625);

    buttonHBox.addWidget(Spacer::create(), 0.25);
    loadButton.setText(_("Load"));
    loadButton.setVisible(bMultiplayer && !setup);
    loadButton.setEnabled(bMultiplayer && !setup);
    loadButton.setOnClick(std::bind(&CustomGameMenu::onLoad, this));
    buttonHBox.addWidget(&loadButton, 0.175);
    // A host can generate the map instead: Random Skirmish settings with open starts, saved to
    // My maps and chosen here, then players, houses and teams are set in the lobby.
    buttonHBox.addWidget(Spacer::create(), 0.05);
    randomMapButton.setText(_("Random map..."));
    randomMapButton.setVisible(bMultiplayer || setup);
    randomMapButton.setEnabled(bMultiplayer || setup);
    randomMapButton.setOnClick([this]() { onRandomMap(); });
    buttonHBox.addWidget(&randomMapButton, 0.175);
    buttonHBox.addWidget(Spacer::create(), 0.2);

    buttonHBox.addWidget(Spacer::create(), 0.0625);

    nextButton.setText(_("Next"));
    nextButton.setOnClick(std::bind(&CustomGameMenu::onNext, this));
    buttonHBox.addWidget(&nextButton, 0.1);
    buttonHBox.addWidget(HSpacer::create(90));

    for(const char* label : {N_("Any size"), N_("Up to 64"), "65 - 128", "129 - 192", "193 - 256", N_("Over 256")}) sizeFilter.addEntry(_(label));
    sizeFilter.setSelectedItem(0);
    playersFilter.addEntry(_("Any players"));
    for(int i = 1; i <= 12; ++i) playersFilter.addEntry(std::to_string(i) + _(" players"));
    playersFilter.setSelectedItem(0);

    folder = setup && !setup->mapFolder.empty() ? setup->mapFolder : std::string(kAllSkirmish);
    loadMaps();
    MapLibrary::refreshPopularity();
    // Coming back from the player setup shows the map chosen there. A first visit starts at the top of the list.
    const bool returning = setup && !setup->maps.empty() && !setup->mapFolder.empty();
    const std::string shownMod = setup && !setup->mods.empty() ? setup->mods[setup->mod].name : std::string();
    if(returning && !selectMap(setup->maps[setup->map], folder)) selectMap(setup->maps[setup->map], kAllMaps);
    if(!returning) rebuildMapList();
    else showMod(shownMod);
}

CustomGameMenu::~CustomGameMenu()
{
    ;
}


void CustomGameMenu::onChildWindowClose(Window* pChildWindow) {
    LoadSaveWindow* pLoadSaveWindow = dynamic_cast<LoadSaveWindow*>(pChildWindow);
    if(pLoadSaveWindow != nullptr) {
        std::string filename = pLoadSaveWindow->getFilename();

        if(filename != "") {
            std::string savegamedata = readCompleteFile(filename);

            std::string servername = settings.general.playerName + "'s Game";
            GameInitSettings gameInitSettings(getBasename(filename, true), savegamedata, servername);

            int ret;
            // Heap-owned: the lobby (~437 KB on MSVC) stays live for the whole match it starts.
            try { ret = std::make_unique<CustomGamePlayers>(gameInitSettings, true, bLANServer)->showMenu(); }
            catch(const std::exception& error) { openWindow(MsgBox::create(error.what())); return; }
            if(ret != MENU_QUIT_DEFAULT) {
                quit(ret);
            }
        }
    }

    GameOptionsWindow* pGameOptionsWindow = dynamic_cast<GameOptionsWindow*>(pChildWindow);
    if(pGameOptionsWindow != nullptr) {
        currentGameOptions = pGameOptionsWindow->getGameOptions();
        // Choices made here become the new defaults, the same as in Options.
        // Game Rules only persists defaults when the player requests it.
    }
}

void CustomGameMenu::onMultiplePlayersPerHouseChange() {
    if(setup) return; // Local setup is committed with Players, not as a global preference.
    // Remember the choice across games and restarts.
    settings.general.multiplePlayersPerHouse = multiplePlayersPerHouseCheckbox.isChecked();
    INIFile config(getConfigFilepath());
    config.setBoolValue("General", "Multiple Players Per House", settings.general.multiplePlayersPerHouse);
    if(!config.saveChangesTo(getConfigFilepath())) {
        SDL_Log("Warning: could not save 'Multiple Players Per House' to the configuration file");
    }
}

void CustomGameMenu::onNext()
{
    if(mapList.getSelectedIndex() < 0) {
        return;
    }

    // The canonical Dune2R artwork has to be complete and verified before this game
    // captures a mod version, including when the mod was restored from the profile
    // and the dropdown was never touched. A cancelled or failed download keeps the
    // chooser open instead of starting with partial art.
    {
        const int modChoice = modDropDown.getSelectedIndex();
        if(modChoice >= 0 && modChoice < static_cast<int>(availableMods.size())) {
            const auto gate = ensureDune2RArtworkReady(availableMods[modChoice].name);
            if(!gate.ready) {
                if(!gate.message.empty()) openWindow(MsgBox::create(gate.message));
                return;
            }
        }
    }

    if(setup) {
        auto path = getSelectedMapPath();
        getCaseInsensitiveFilename(path);
        auto selected = std::find(setup->maps.begin(), setup->maps.end(), path);
        // The active mod's campaign missions are written out on demand, after the setup listed its maps.
        if(selected == setup->maps.end()) selected = setup->maps.insert(setup->maps.end(), path);
        const int mapIndex = static_cast<int>(selected - setup->maps.begin());
        int selectedMod = setup->mod;
        const int choice = modDropDown.getSelectedIndex();
        if(choice >= 0 && choice < static_cast<int>(availableMods.size())) {
            for(size_t i = 0; i < setup->mods.size(); ++i)
                if(setup->mods[i].name == availableMods[choice].name) selectedMod = static_cast<int>(i);
        }
        if(mapIndex != setup->map || selectedMod != setup->mod) setup->players = ChangeEventList{};
        setup->map = mapIndex;
        setup->mod = selectedMod;
        setup->mapFolder = folder;
        setup->playerMod = playerMod;
        setup->online = connectionChoice.getSelectedIndex() == 1;
        setup->publicGame = visibilityChoice.getSelectedIndex() == 1;
        setup->allowJoinAfterStart = allowJoinAfterStartCheckbox.isChecked() && OnlineModPolicy::approved();
        setup->sharedHouse = multiplePlayersPerHouseCheckbox.isChecked();
        setup->rules = currentGameOptions;
        quit(MENU_SETUP_PLAYERS);
        return;
    }

    // Activate selected mod
    int modIndex = modDropDown.getSelectedIndex();
    if (modIndex >= 0 && modIndex < static_cast<int>(availableMods.size())) {
        ModManager::instance().setActiveMod(availableMods[modIndex].name);
        rememberCustomGameMod(playerMod);
        // Reload effective game options with new mod
        effectiveGameOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    }

    std::string mapFilename = getSelectedMapPath();
    getCaseInsensitiveFilename(mapFilename);

    GameInitSettings gameInitSettings;
    if(bMultiplayer) {
        std::string servername = settings.general.playerName + "'s Game";
        gameInitSettings = GameInitSettings(getBasename(mapFilename, true), readCompleteFile(mapFilename), servername, multiplePlayersPerHouseCheckbox.isChecked(), currentGameOptions);
    } else {
        gameInitSettings = GameInitSettings(getBasename(mapFilename, true), readCompleteFile(mapFilename), multiplePlayersPerHouseCheckbox.isChecked(), currentGameOptions);
    }

    try {
        // A downloaded map keeps its authored revision when it belongs to the selected
        // mod; with another mod chosen, these bytes become a revision of that mod.
        WorkshopGameContent::applyMapRevisionForSelectedMod(mapFilename, gameInitSettings);
    } catch(const std::exception& error) { openWindow(MsgBox::create(error.what())); return; }
#ifdef __EMSCRIPTEN__
    // Browser build: the lobby-creation constructor below is a long
    // synchronous block (map parse + widget build + signaling room setup).
    // Let queued input and signaling callbacks run before it starts.
    yieldFrameToBrowser();
#endif

    // Heap-owned: the lobby (~437 KB on MSVC) stays live for the whole match it starts.
    int ret = std::make_unique<CustomGamePlayers>(gameInitSettings, true, bLANServer)->showMenu();
    if(ret != MENU_QUIT_DEFAULT) {
        quit(ret);
    }
}

void CustomGameMenu::onCancel()
{
    quit();
}

void CustomGameMenu::onLoad()
{
    char tmp[FILENAME_MAX];
    fnkdat("mpsave/", tmp, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT);
    std::string savepath(tmp);
    openWindow(LoadSaveWindow::create(false, _("Load Game"), savepath, "dls"));
}

void CustomGameMenu::onRandomMap()
{
    // The hosted game's mod is the one chosen here; the generator plans with its buildings.
    const int modChoice = modDropDown.getSelectedIndex();
    const std::string mod = modChoice >= 0 && modChoice < static_cast<int>(availableMods.size())
        ? availableMods[modChoice].name : ModManager::instance().getActiveModName();
    if(ModManager::instance().isTornieFamilyContent(mod) && !RandomSkirmish::activateMod(mod)) {
        openWindow(MsgBox::create(_("The chosen mod could not be activated.")));
        return;
    }
    std::string path;
    if(mod == "CivWars") {
        CivWarsMenu generator(true, &currentGameOptions);
        generator.showMenu();
        path = generator.getCreatedMap();
        if(!path.empty()) currentGameOptions = generator.getMatchRules();
    } else {
        RandomSkirmishMenu generator(mod, &currentGameOptions);
        generator.showMenu();
        path = generator.getCreatedMap();
        if(!path.empty()) currentGameOptions = generator.getMatchRules();
    }
    if(path.empty()) return;
    if(setup) setup->rules = currentGameOptions;
    if(!selectMap(path, MapLibrary::kMyMaps)) {
        openWindow(MsgBox::create(_("The generated map could not be found in My maps.")));
        return;
    }
    // Exactly as if the host had picked the map: on to the players.
    onNext();
}

bool CustomGameMenu::selectMap(const std::string& path, const std::string& showFolder)
{
    const auto isMap = [&](const MapLibrary::Map& map) { return strToLower(map.path) == strToLower(path); };
    if(path.empty()) return false;
    if(std::none_of(mapEntries.begin(), mapEntries.end(), isMap)) loadMaps();   // a map generated just now
    clearFilters();
    folder = showFolder;
    rebuildMapList();
    for(size_t i = 0; i < visibleMaps.size(); ++i) {
        if(!isMap(mapEntries[visibleMaps[i]])) continue;
        mapList.setSelectedItem(static_cast<int>(i));
        return true;
    }
    return false;
}

const MapLibrary::Map* CustomGameMenu::selectedMap() const {
    const int row = mapList.getSelectedIndex();
    return row >= 0 && row < static_cast<int>(visibleMaps.size()) ? &mapEntries[visibleMaps[row]] : nullptr;
}

void CustomGameMenu::showMod(const std::string& name) {
    for(size_t i = 0; i < availableMods.size(); ++i)
        if(availableMods[i].matchesSelectionName(name)) { modDropDown.setSelectedItem(static_cast<int>(i)); return; }
}

void CustomGameMenu::chooseModForMap() {
    const auto* map = selectedMap();
    showMod(map && map->needsMod ? map->mod : playerMod);
}

bool CustomGameMenu::activateShownMod() {
    const int choice = modDropDown.getSelectedIndex();
    if(choice < 0 || choice >= static_cast<int>(availableMods.size())) return false;
    auto& manager = ModManager::instance();
    const auto previous = manager.getActiveModName();
    if(availableMods[choice].matchesSelectionName(previous)) return true;
    if(!manager.setActiveMod(availableMods[choice].name)) { showMod(previous); return false; }
    // The new mod brings its own rule defaults; the tech level chosen for this match stays.
    const int chosenTechLevel = currentGameOptions.startTechLevel;
    currentGameOptions = effectiveGameOptions = manager.loadEffectiveGameOptions(settings.gameOptions);
    currentGameOptions.startTechLevel = chosenTechLevel;
    allowJoinAfterStartCheckbox.setEnabled(connectionChoice.getSelectedIndex() == 1 && OnlineModPolicy::approved());
    if(!OnlineModPolicy::approved()) allowJoinAfterStartCheckbox.setChecked(false);
    return true;
}

void CustomGameMenu::onGameOptions()
{
    if(setup) activateShownMod();   // a mission's mod has its own rules
    openWindow(GameOptionsWindow::create(currentGameOptions));
}

std::string CustomGameMenu::getSelectedMapPath() const {
    const auto* map = selectedMap();
    return map ? map->path : "";
}

void CustomGameMenu::loadMaps() {
    visibleMaps.clear();
    mapEntries = MapLibrary::load();
    fillFilters();
}

void CustomGameMenu::fillFilters() {
    const auto fill = [](DropDownBox& box, std::vector<std::string>& values, const std::string& any,
                         const std::map<std::string, std::string>& found) {
        const int index = box.getSelectedIndex();
        const std::string previous = index > 0 && index < static_cast<int>(values.size()) ? values[index] : "";
        box.clearAllEntries();
        box.addEntry(any);
        values = {""};
        int selected = 0;
        for(const auto& [key, label] : found) {
            if(key == previous) selected = static_cast<int>(values.size());
            values.push_back(key);
            box.addEntry(label);
        }
        box.setSelectedItem(selected);
    };
    // Keys are folded, so one spelling stands for all of an author's or a mod's.
    std::map<std::string, std::string> mods, authors;
    for(const auto& map : mapEntries) {
        mods.emplace(MapLibrary::fold(map.modLabel), map.modLabel);
        if(!map.author.empty()) authors.emplace(MapLibrary::fold(map.author), map.author);
    }
    fill(modFilter, filterMods, _("Any mod"), mods);
    fill(authorFilter, filterAuthors, _("Any author"), authors);
}

bool CustomGameMenu::passesFilters(const MapLibrary::Map& map) const {
    const auto passes = [](const DropDownBox& box, const std::vector<std::string>& values, const std::string& value) {
        const int index = box.getSelectedIndex();
        return index <= 0 || index >= static_cast<int>(values.size()) || values[index] == MapLibrary::fold(value);
    };
    return (playersFilter.getSelectedIndex() <= 0 || map.players == playersFilter.getSelectedIndex())
        && (sizeFilter.getSelectedIndex() <= 0 || sizeBand(map) == sizeFilter.getSelectedIndex())
        && passes(modFilter, filterMods, map.modLabel) && passes(authorFilter, filterAuthors, map.author)
        && MapLibrary::matches(map, searchBox.getText());
}

void CustomGameMenu::clearFilters() {
    searchBox.setText("");
    if(!folderBeforeSearch.empty()) folder = std::exchange(folderBeforeSearch, {});
    for(auto* filter : {&playersFilter, &sizeFilter, &modFilter, &authorFilter}) filter->setSelectedItem(0);
}

void CustomGameMenu::onSearchChange() {
    // Typing looks everywhere; emptying the box returns to the folder that was open.
    if(!searchBox.getText().empty() && folderBeforeSearch.empty()) folderBeforeSearch = std::exchange(folder, kAllMaps);
    else if(searchBox.getText().empty() && !folderBeforeSearch.empty()) folder = std::exchange(folderBeforeSearch, {});
    rebuildMapList();
}

void CustomGameMenu::rebuildMapList() {
    const std::string previous = getSelectedMapPath();
    std::vector<size_t> passing;
    for(size_t i = 0; i < mapEntries.size(); ++i) if(passesFilters(mapEntries[i])) passing.push_back(i);

    // Every folder shows how many maps the search and filters leave in it.
    folders = {kAllMaps, kAllSkirmish};
    std::vector<std::string> skirmish, missions;
    for(const auto& map : mapEntries) {
        auto& names = map.mission ? missions : skirmish;
        if(std::find(names.begin(), names.end(), map.collection) == names.end()) names.push_back(map.collection);
    }
    if(std::find(skirmish.begin(), skirmish.end(), MapLibrary::kMyMaps) == skirmish.end()) skirmish.push_back(MapLibrary::kMyMaps);
    folders.insert(folders.end(), skirmish.begin(), skirmish.end());
    folders.push_back(kAllMissions);
    folders.insert(folders.end(), missions.begin(), missions.end());
    if(std::find(folders.begin(), folders.end(), folder) == folders.end()) folder = kAllSkirmish;
    folderList.clearAllEntries();
    for(const auto& name : folders) {
        const auto count = std::count_if(passing.begin(), passing.end(), [&](size_t i) { return inFolder(mapEntries[i], name); });
        folderList.addEntry((name == kAllMaps ? _("All maps") : name == kAllSkirmish ? _("Skirmish maps")
                             : name == kAllMissions ? _("Campaigns") : "  " + MapLibrary::folderLabel(name))
                            + "\t" + std::to_string(count));
    }
    folderList.setSelectedItem(static_cast<int>(std::find(folders.begin(), folders.end(), folder) - folders.begin()));

    visibleMaps.clear();
    for(const size_t i : passing) if(inFolder(mapEntries[i], folder)) visibleMaps.push_back(i);
    // mapEntries keeps the folders together, which is the order for missions.
    const int order = sortChoice.getSelectedIndex();
    std::stable_sort(visibleMaps.begin(), visibleMaps.end(), [&](size_t first, size_t second) {
        const auto& a = mapEntries[first];
        const auto& b = mapEntries[second];
        if(order == SortMostPlayed) {
            if(a.mission != b.mission) return b.mission;
            if(a.stars != b.stars) return a.stars > b.stars;
            const int playsA = std::min(a.plays, 5 * a.people), playsB = std::min(b.plays, 5 * b.people);
            if(playsA != playsB) return playsA > playsB;
        }
        if(order == SortSmallest || order == SortLargest) {
            const int areaA = a.width * a.height, areaB = b.width * b.height;
            if(areaA != areaB) return order == SortSmallest ? areaA < areaB : areaA > areaB;
        }
        if(order != SortName && a.mission && b.mission && a.collection != b.collection) return false;
        return naturalLess(MapLibrary::fold(a.title), MapLibrary::fold(b.title));
    });

    mapList.clearAllEntries();
    const bool sizeColumn = mapListHeader.getSize().x >= 340;
    int selected = 0;
    for(size_t i = 0; i < visibleMaps.size(); ++i) {
        const auto& map = mapEntries[visibleMaps[i]];
        // Mission names repeat between campaigns; say which one where several are listed together.
        std::string label = map.title;
        if(map.mission && map.collection != folder) label += " - " + MapLibrary::folderLabel(map.collection);
        label += "\t" + std::to_string(map.players) + (map.format.empty() || map.format == "1v1" ? "" : " " + map.format);
        if(sizeColumn) label += "\t" + std::to_string(map.width) + "x" + std::to_string(map.height);
        mapList.addEntry(label + "\t" + (map.stars ? "" : "-"));
        if(!previous.empty() && map.path == previous) selected = static_cast<int>(i);
    }
    nextButton.setEnabled(!visibleMaps.empty());
    if(!visibleMaps.empty()) mapList.setSelectedItem(selected);
    else showMap(nullptr);
}

void CustomGameMenu::onMapListSelectionChange(bool bInteractive)
{
    const auto* map = selectedMap();
    if(map == nullptr) return;
    nextButton.setEnabled(true);
    chooseModForMap();
    showMap(map);
}

void CustomGameMenu::showMap(const MapLibrary::Map* map)
{
    if(map == nullptr) {
        minimap.setSurface(GUIStyle::getInstance().createButtonSurface(130, 130, _("No matching maps"), true, false));
        for(auto* label : {&mapTitle, &mapPropertySize, &mapPropertyPlayers, &mapPropertyAuthors, &mapPropertyMod,
                           &mapPropertyStart, &mapPropertyLicense, &mapPopularity}) label->setText("");
        return;
    }
    std::string mapFilename = map->path;
    getCaseInsensitiveFilename(mapFilename);
    INIFile inimap(mapFilename);

#ifdef __EMSCRIPTEN__
    // Browser build: the INI parse above is a long synchronous block inside
    // the selection-change handler; hand the browser a slice before the
    // (also yielding) minimap render so clicks and signaling aren't queued
    // behind the whole parse+render.
    yieldFrameToBrowser();
#endif

    sdl2::surface_ptr pMapSurface = nullptr;
    try {
        INIMapPreviewCreator mapPreviewCreator(&inimap);
        pMapSurface = mapPreviewCreator.createMinimapImageOfMap(1, DuneStyle::buttonBorderColor);
    } catch(...) {
        pMapSurface = sdl2::surface_ptr{ GUIStyle::getInstance().createButtonSurface(130, 130, _("Error"), true, false) };
        loadButton.setEnabled(false);
    }
    minimap.setSurface(std::move(pMapSurface));

    mapTitle.setText(map->mission ? MapLibrary::folderLabel(map->collection) + ": " + map->title : map->title);
    // Without room for a column of names, the name goes in front of the value.
    const bool compact = getRendererWidth() - 48 < 700;
    const auto show = [compact](Label& label, const std::string& name, const std::string& value) {
        const std::string text = value.empty() ? "-" : value;
        label.setText(fitText(compact ? name + ": " + text : text, label.getSize().x - 14));
    };
    show(mapPropertyPlayers, _("Players"), std::to_string(map->players) + (map->format.empty() ? "" : " (" + map->format + ")"));
    show(mapPropertySize, _("Size"), std::to_string(map->width) + " x " + std::to_string(map->height));
    show(mapPropertyAuthors, _("Author"), map->author);
    show(mapPropertyMod, _("Made for"), map->modLabel);
    show(mapPropertyStart, _("Start"), MapLibrary::startLabel(map->start));
    show(mapPropertyLicense, _("License"), inimap.getStringValue("BASIC", "License", "-"));
    mapPopularity.setText(map->plays == 0 ? "" : compact ? fmt::sprintf(_("Played %d times"), map->plays)
                          : fmt::sprintf(_("Played %d times by %d players"), map->plays, map->people));
}
