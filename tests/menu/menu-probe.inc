#include <Network/NetworkManager.h>
#include <Network/WorkshopGameContent.h>
#include <Network/CustomGamePlayerPolicy.h>
#include <misc/OMemoryStream.h>
#include <fstream>
#include <set>
// Test-only entry point, linked against the real menu objects by run-menu-probe.py.
#include <Menu/HouseChoiceMenu.h>
#include <Menu/BriefingMenu.h>
#include <misc/ReworkedCampaign.h>
#include <misc/DuneCityCampaign.h>
#include <MapEditor/MapEditor.h>
#include <MapEditor/MapSettingsWindow.h>
#include <Menu/CustomGamePlayers.h>
#include <INIMap/INIMapLoader.h>
#include <Menu/CustomGameMenu.h>
#include <Menu/Dune2RReadinessMenu.h>
#include <mod/Dune2RAssetManager.h>
#include <Menu/CrossplayMenu.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Menu/CivWarsMenu.h>
#include <Menu/OptionsMenu.h>
#include <Menu/AboutMenu.h>
#include <Menu/HowToPlayMenu.h>
#include <Menu/ModMenu.h>
#include <Menu/Dune2REditorMenu.h>
#include <Menu/ModEditorMenu.h>
#include <mod/Workshop.h>
#include <Menu/DisplayMenu.h>
#include <GUI/dune/GameOptionsWindow.h>
#include <GUI/dune/JoinProgressWindow.h>
#include <GUI/MsgBox.h>
#include <GUI/QstBox.h>
#include <Menu/PlaySetup.h>
#include <mod/ModManager.h>
#include <misc/FileSystem.h>
#include <misc/OMemoryStream.h>
#include <misc/IMemoryStream.h>
#include <SpiceIncome.h>
#include <FileClasses/LoadSavePNG.h>
#include <players/PlayerFactory.h>
#include <misc/MenuPalette.h>
#include <misc/DisplayVersion.h>

std::unique_ptr<MenuBase> createExtrasMenu(bool workshop);

void menuRequire(bool value, const char* message) {
    if(!value) { SDL_Log("MENU_PROBE_FAIL: %s", message); throw std::runtime_error(message); }
}
void menuCapture(Window& menu, const std::string& name, bool overlay = false) {
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    menu.draw();
    if(overlay) menu.drawOverlay();
    int w, h;
    SDL_GetRendererOutputSize(renderer, &w, &h);
    auto surface = sdl2::surface_ptr(SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_ARGB8888));
    menuRequire(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_ARGB8888,surface->pixels,surface->pitch)==0,"Capture failed");
    const auto path = std::string(std::getenv("MENU_PROBE_OUT"))+"/"+std::getenv("MENU_PROBE_WIDTH")+"-"+name+".bmp";
    menuRequire(SDL_SaveBMP(surface.get(),path.c_str())==0,"Screenshot write failed");
}
/// Gold pixels of the REMASTERED badge (misc/ReworkedCampaign.h) in the screen's top-right corner,
/// read from the frame menuCapture() just drew.
int remasteredBadgePixels() {
    int w, h;
    SDL_GetRendererOutputSize(renderer, &w, &h);
    SDL_Rect area { w - w / 4, 0, w / 4, std::max(40, h / 10) };
    std::vector<Uint32> pixels(static_cast<size_t>(area.w) * area.h);
    menuRequire(SDL_RenderReadPixels(renderer, &area, SDL_PIXELFORMAT_ARGB8888, pixels.data(), area.w * 4) == 0,
                "Badge read failed");
    int gold = 0;
    for(const Uint32 p : pixels) {
        const int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        if(r > 200 && g > 150 && g < 225 && b < 140) ++gold;
    }
    return gold;
}
#include "user-map-list-probe.inc"
#include "tornie-family-menu-probe.inc"
#include "campaign-map-library-probe.inc"

SDL_Rect researchMenuBounds(Window& menu, Widget& control) {
    Point position = menu.getPosition();
    for(Widget* current = &control; current != &menu;) {
        auto* parent = current->getParent();
        menuRequire(parent != nullptr, "Research control has no menu parent");
        if(auto* box = dynamic_cast<StaticContainer*>(parent)) position = position + box->getWidgetPosition(current);
        else if(auto* box = dynamic_cast<HBox*>(parent)) position = position + box->getWidgetPosition(current);
        else if(auto* box = dynamic_cast<VBox*>(parent)) position = position + box->getWidgetPosition(current);
        else if(auto* view = dynamic_cast<ScrollView*>(parent))
            position = position + Point(0, -view->scrollbar.getCurrentValue());
        else menuRequire(parent == &menu, "Research control has an unknown container");
        current = parent;
    }
    return SDL_Rect{position.x, position.y, control.getSize().x, control.getSize().y};
}

void requireResearchMenuBounds(Window& menu, Widget& control) {
    for(Widget* ancestor = control.getParent(); ancestor != nullptr && ancestor != &menu;
        ancestor = ancestor->getParent()) {
        auto* view = dynamic_cast<ScrollView*>(ancestor);
        if(!view) continue;
        const auto viewport = researchMenuBounds(menu, *view);
        for(int attempt = 0; attempt < 100; ++attempt) {
            const auto rect = researchMenuBounds(menu, control);
            if(rect.y >= viewport.y && rect.y + rect.h <= viewport.y + viewport.h) break;
            const int before = view->scrollbar.getCurrentValue();
            menu.handleMouseWheel(viewport.x + 8, viewport.y + viewport.h / 2, rect.y < viewport.y);
            menuRequire(view->scrollbar.getCurrentValue() != before,
                        "Research control cannot be revealed through the menu's scroll viewport");
        }
        const auto rect = researchMenuBounds(menu, control);
        menuRequire(rect.x >= viewport.x && rect.x + rect.w <= viewport.x + view->getContentWidth()
                    && rect.y >= viewport.y && rect.y + rect.h <= viewport.y + viewport.h,
                    "Research control is clipped by its scroll viewport");
    }
    const auto bounds = researchMenuBounds(menu, control);
    menuRequire(control.isVisible() && bounds.w > 0 && bounds.h > 0
                && bounds.x >= 0 && bounds.y >= 0
                && bounds.x + bounds.w <= getRendererWidth()
                && bounds.y + bounds.h <= getRendererHeight(),
                "Research control is hidden, clipped or outside the viewport");
    const SDL_Rect crests[] = {{11, 11, 53, 54}, {getRendererWidth() - 64, 11, 53, 54},
        {11, getRendererHeight() - 65, 53, 54},
        {getRendererWidth() - 64, getRendererHeight() - 65, 53, 54}};
    for(const auto& crest : crests)
        menuRequire(!SDL_HasIntersection(&bounds, &crest), "Research control overlaps a corner crest");
}

void chooseResearchMenuPace(Window& menu, DropDownBox& box, TechResearch::Pace pace,
                            const std::string& capture) {
    const char* names[] = {"Fast", "Normal", "Slow", "Very slow"};
    const TechResearch::Pace paces[] = {TechResearch::Pace::Fast, TechResearch::Pace::Normal,
        TechResearch::Pace::Slow, TechResearch::Pace::VerySlow};
    menuRequire(box.getNumEntries() == 4, "Research Pace does not offer all four choices");
    int selected = -1;
    for(int i = 0; i < 4; ++i) {
        menuRequire(box.getEntry(i) == _(names[i]) && box.getEntryIntData(i) == static_cast<int>(paces[i]),
                    "Research Pace labels and enum data disagree");
        if(paces[i] == pace) selected = i;
    }
    menuRequire(selected >= 0 && !box.getTooltipText().empty(), "Research Pace choice or explanation is missing");
    requireResearchMenuBounds(menu, box);
    menuRequire(box.getSize().x >= static_cast<int>(pFontManager->getTextWidth(_("Very slow"), 14)) + 20,
                "Research Pace clips its longest choice");
    const auto control = researchMenuBounds(menu, box);
    menu.handleMouseLeft(control.x + 3, control.y + control.h / 2, true);
    menu.handleMouseLeft(control.x + 3, control.y + control.h / 2, false);
    menuRequire(box.bShowListBox, "Research Pace click did not open the dropdown");
    menuCapture(menu, capture, true);
    const auto bounds = researchMenuBounds(menu, box);
    const auto popupSize = box.listBox.getSize();
    const int popupY = box.bListBoxAbove ? bounds.y - popupSize.y : bounds.y + bounds.h;
    menuRequire(popupY >= 0 && popupY + popupSize.y <= getRendererHeight(),
                "Research Pace dropdown extends outside the viewport");
    const int entryHeight = GUIStyle::getInstance().getListBoxEntryHeight();
    menuRequire(popupSize.y >= 4 * entryHeight + 2, "Research Pace hides choices in its dropdown");
    const int rowY = 1 + selected * entryHeight + entryHeight / 2;
    menu.handleMouseLeft(bounds.x + 3, popupY + rowY, true);
    menu.handleMouseLeft(bounds.x + 3, popupY + rowY, false);
    menuRequire(box.getSelectedEntryIntData() == static_cast<int>(pace) && !box.bShowListBox,
                "Research Pace mouse selection did not reach the requested rule");
}

void requireResearchPaceStream(const GameInitSettings& init, TechResearch::Pace pace) {
    menuRequire(init.getGameOptions().researchPace == pace, "Match initialization lost Research Pace");
    OMemoryStream output;
    output.open();
    init.save(output);
    IMemoryStream input(output.getData(), output.getDataLength());
    GameInitSettings received(input);
    menuRequire(received.getGameOptions().researchPace == pace,
                "Saved/network initialization lost Research Pace");
}

struct OnlineRandomProbeState {
    bool cancel = false;
    bool civWars = false;
    bool publicGame = true;
    bool generated = false;
    bool playersShown = false;
    TechResearch::Pace pace = TechResearch::Pace::Slow;
    bool requireInitialPace = false;
    // Civ Wars plays the rules its menu was opened with (Dune City's, with the player's Dune City
    // Game Rules choices), adding only research; every Civ Wars flow sets this from those rules.
    bool sandwormsRespawn = false;
    std::string path;
};
OnlineRandomProbeState* onlineRandomProbe = nullptr;

// Called only by the diagnostic MenuBase object built by run-menu-probe.py.
// The real Play Online callback and playCustomGame own every menu transition.
bool driveOnlineRandomSkirmishProbe(MenuBase& menu) {
    if(!onlineRandomProbe) return false;
    auto& state = *onlineRandomProbe;
    if(auto* generator = dynamic_cast<CivWarsMenu*>(&menu)) {
        menuRequire(state.civWars && generator->multiplayer,
                    "CivWars online did not open its generic-start generator");
        if(state.requireInitialPace)
            menuRequire(generator->getMatchRules().researchPace == state.pace,
                        "Civilization Wars Host Online lost its selected Research Pace");
        chooseResearchMenuPace(*generator, generator->researchPaceBox, state.pace,
                              "online-civilization-wars-research-pace-" + std::to_string(static_cast<int>(state.pace)));
        generator->onGameRules();
        auto* options = dynamic_cast<GameOptionsWindow*>(generator->pChildWindow);
        menuRequire(options && options->researchPaceDropDownBox.getSelectedEntryIntData() == static_cast<int>(state.pace),
                    "Civilization Wars direct pace did not reach Game Rules");
        options->onOK();
        generator->processChildWindowOpenCloses();
        generator->seedBox.setText("20261102");
        generator->fixedSeedBox.setChecked(true);
        generator->onCreateMap();
        state.path = generator->getCreatedMap();
        menuRequire(generator->isQuiting() && !state.path.empty() && existsFile(state.path),
                    "CivWars online generator did not save a map");
        state.generated = true;
        return true;
    }
    if(auto* generator = dynamic_cast<RandomSkirmishMenu*>(&menu)) {
        menuRequire(generator->multiplayer && generator->hostMod == "vanilla",
                    "Online random skirmish did not open the active mod's multiplayer generator");
        if(state.cancel) {
            generator->backButton.handleMouseLeft(10,10,true);
            generator->backButton.handleMouseLeft(10,10,false);
            menuRequire(generator->isQuiting() && generator->getCreatedMap().empty(),
                        "Cancelling online random skirmish created a map");
            return true;
        }
        for(int i=0; i<generator->sizeBox.getNumEntries(); ++i)
            if(generator->sizeBox.getEntryIntData(i)==96) generator->sizeBox.setSelectedItem(i);
        for(int i=0; i<generator->startsBox.getNumEntries(); ++i)
            if(generator->startsBox.getEntryIntData(i)==2) generator->startsBox.setSelectedItem(i);
        if(state.requireInitialPace)
            menuRequire(generator->getMatchRules().researchPace == state.pace,
                        "Custom Game's generator lost the host's Research Pace");
        requireResearchMenuBounds(*generator, generator->rulesButton);
        generator->rulesButton.handleMouseLeft(3, 3, true);
        generator->rulesButton.handleMouseLeft(3, 3, false);
        auto* options = dynamic_cast<GameOptionsWindow*>(generator->pChildWindow);
        menuRequire(options != nullptr, "Online Random Skirmish cannot open Game Rules");
        chooseResearchMenuPace(*options, options->researchPaceDropDownBox, state.pace,
            "online-random-research-pace-" + std::to_string(static_cast<int>(state.pace))
            + (state.publicGame ? "-public" : "-private"));
        options->onOK();
        generator->processChildWindowOpenCloses();
        generator->seedBox.setText("20261101");
        generator->fixedSeedBox.setChecked(true);
        generator->nextButton.handleMouseLeft(10,10,true);
        generator->nextButton.handleMouseLeft(10,10,false);
        state.path = generator->getCreatedMap();
        menuRequire(generator->isQuiting() && !state.path.empty() && existsFile(state.path),
                    "Online random skirmish Next did not save its generated map");
        state.generated = true;
        return true;
    }
    if(auto* players = dynamic_cast<CustomGamePlayers*>(&menu)) {
        menuRequire(state.generated && players->setup && players->setup->online,
                    "Online random skirmish did not reach online player setup");
        const auto& setup = *players->setup;
        menuRequire(setup.map>=0 && setup.map<static_cast<int>(setup.maps.size())
                    && setup.maps[setup.map]==state.path
                    && players->gameInitSettings.getFilename()==getBasename(state.path,true),
                    "Online random skirmish player setup selected another map");
        menuRequire(setup.publicGame==state.publicGame
                    && players->setupVisibility.getSelectedIndex()==(state.publicGame ? 1 : 0),
                    "Online random skirmish lost Play Online's public/private choice");
        menuRequire(setup.rules.researchPace == state.pace, "Generated online player setup lost Research Pace");
        requireResearchPaceStream(players->gameInitSettings, state.pace);
        if(state.civWars) {
            SDL_Log("MENU_PROBE: civwars online setup mod=%s civ=%d lab=%d worms=%d expected-worms=%d",
                players->gameInitSettings.getModName().c_str(), players->gameInitSettings.isCivilizationWars() ? 1 : 0,
                setup.rules.researchLab ? 1 : 0, setup.rules.sandwormsRespawn ? 1 : 0, state.sandwormsRespawn ? 1 : 0);
            menuRequire(players->gameInitSettings.getModName() == "CivWars"
                && players->gameInitSettings.isCivilizationWars()
                && setup.rules.researchLab && setup.rules.sandwormsRespawn == state.sandwormsRespawn,
                "CivWars online lost the mode/mod/rules in player setup");
            for(int slot = 0; slot < players->numHouses; ++slot)
                menuRequire(players->houseInfo[slot].teamDropDown.getSelectedEntryIntData()
                    == (slot < players->numHouses / 2 ? 1 : 2),
                    "CivWars online lost its left/right teams");
        }
        state.playersShown = true;
        menuCapture(*players, std::string(state.civWars ? "online-civilization-wars-players"
            : state.publicGame ? "online-random-public-players" : "online-random-private-players")
            + "-pace-" + std::to_string(static_cast<int>(state.pace)));
        players->quit(MENU_QUIT_GAME_FINISHED);
        return true;
    }
    menuRequire(false,"Online random skirmish detoured through a map chooser or unexpected menu");
    return true;
}

void verifyResearchPaceMenus(const CustomPlaySetup& fixture) {
    const auto previousMod = ModManager::instance().getActiveModName();
    const auto previousOptions = effectiveGameOptions;
    const auto previousCustomMod = settings.general.customGameMod;
    const auto previousSkin = settings.general.duneCityCampaignSkin;
    INIFile previousConfig(getConfigFilepath());
    menuRequire(RandomSkirmish::activateMod("vanilla"), "Cannot activate Research Pace fixture");
    SettingsClass::GameOptionsClass defaults;
    menuRequire(defaults.researchPace == TechResearch::Pace::Normal, "Research Pace must default to Normal");
    {
        GameOptionsWindow initial(defaults);
        menuRequire(initial.researchPaceDropDownBox.getSelectedEntryIntData() == static_cast<int>(TechResearch::Pace::Normal),
                    "Game Rules does not initially show Normal Research Pace");
    }
    {
        // Turrets Can Fire On Buildings: off by default, on screen, and checking it changes that
        // rule alone.
        GameOptionsWindow rules(defaults);
        requireResearchMenuBounds(rules, rules.turretsFireOnBuildingsCheckbox);
        menuRequire(!rules.turretsFireOnBuildingsCheckbox.isChecked(),
                    "Game Rules show Turrets Can Fire On Buildings on by default");
        rules.turretsFireOnBuildingsCheckbox.setChecked(true);
        rules.rememberDefaults.setChecked(false);
        rules.onOK();
        auto expected = defaults;
        expected.turretsFireOnBuildings = true;
        menuRequire(rules.getGameOptions() == expected,
                    "Game Rules did not turn Turrets Can Fire On Buildings on, or changed another rule");
    }
    for(const auto pace : {TechResearch::Pace::Fast, TechResearch::Pace::Normal,
                           TechResearch::Pace::Slow, TechResearch::Pace::VerySlow}) {
        auto expected = defaults;
        expected.researchPace = pace;
        GameOptionsWindow options(defaults);
        requireResearchMenuBounds(options, options.researchPaceLabel);
        chooseResearchMenuPace(options, options.researchPaceDropDownBox, pace,
                              "game-rules-research-pace-" + std::to_string(static_cast<int>(pace)));
        options.onOK();
        menuRequire(options.getGameOptions() == expected, "Research Pace editing changed another game rule");
        auto chosen = options.getGameOptions();
        GameOptionsWindow reopened(chosen);
        menuRequire(reopened.researchPaceDropDownBox.getSelectedEntryIntData() == static_cast<int>(pace),
                    "Game Rules lost Research Pace on reopening");
        INIFile config(false, "Research Pace fixture");
        for(const auto* section : {"Game Options", "Game Options dunecity", "Game Options CivWars"}) {
            writeGameOptionsToConfig(config, section, chosen);
            SettingsClass::GameOptionsClass loaded;
            applyGameOptionsFromConfig(config, section, loaded);
            menuRequire(loaded.researchPace == pace, "Research Pace preference did not round-trip through INI");
        }
    }
    for(const bool online : {false, true}) {
        auto setup = fixture;
        setup.online = online;
        setup.rules = defaults;
        CustomGameMenu browser(false, false, &setup);
        browser.onGameOptions();
        auto* options = dynamic_cast<GameOptionsWindow*>(browser.pChildWindow);
        menuRequire(options != nullptr, "Custom Game cannot open Research Pace rules");
        const auto pace = online ? TechResearch::Pace::Slow : TechResearch::Pace::Fast;
        chooseResearchMenuPace(*options, options->researchPaceDropDownBox, pace,
                              online ? "custom-online-research-pace" : "custom-offline-research-pace");
        options->onOK();
        browser.processChildWindowOpenCloses();
        browser.onNext();
        menuRequire(browser.retVal == MENU_SETUP_PLAYERS && setup.rules.researchPace == pace,
                    "Custom Game Next lost Research Pace");
        GameInitSettings init(getBasename(setup.maps[setup.map], true),
                              readCompleteFile(setup.maps[setup.map]), false, setup.rules);
        requireResearchPaceStream(init, pace);
    }
    {
        RandomSkirmishMenu menu;
        for(size_t i = 0; i < menu.availableMods.size(); ++i)
            if(menu.availableMods[i].name == "vanilla") menu.modBox.setSelectedItem(static_cast<int>(i));
        menu.onModChanged();
        menu.seedBox.setText("20261103");
        menu.fixedSeedBox.setChecked(true);
        menu.onGameRules();
        auto* options = dynamic_cast<GameOptionsWindow*>(menu.pChildWindow);
        menuRequire(options != nullptr, "Random Skirmish cannot open Research Pace rules");
        chooseResearchMenuPace(*options, options->researchPaceDropDownBox, TechResearch::Pace::VerySlow,
                              "random-skirmish-research-pace");
        options->onOK();
        menu.processChildWindowOpenCloses();
        GameInitSettings init;
        menuRequire(menu.prepareStart(init), "Random Skirmish could not prepare its Research Pace match");
        requireResearchPaceStream(init, TechResearch::Pace::VerySlow);
    }
    {
        CivWarsMenu menu(false, &defaults);
        menuRequire(menu.researchPaceBox.getSelectedEntryIntData() == static_cast<int>(TechResearch::Pace::Normal),
                    "Civilization Wars does not initially show Normal Research Pace");
        chooseResearchMenuPace(menu, menu.researchPaceBox, TechResearch::Pace::Slow,
                              "civilization-wars-research-pace");
        menu.onGameRules();
        auto* options = dynamic_cast<GameOptionsWindow*>(menu.pChildWindow);
        menuRequire(options && options->researchPaceDropDownBox.getSelectedEntryIntData() == static_cast<int>(TechResearch::Pace::Slow),
                    "Civilization Wars direct pace and Game Rules disagree");
        chooseResearchMenuPace(*options, options->researchPaceDropDownBox, TechResearch::Pace::VerySlow,
                              "civilization-wars-rules-research-pace");
        options->onOK();
        menu.processChildWindowOpenCloses();
        menuRequire(menu.researchPaceBox.getSelectedEntryIntData() == static_cast<int>(TechResearch::Pace::VerySlow),
                    "Civilization Wars Game Rules did not update its direct pace");
        menu.seedBox.setText("20261104");
        menu.fixedSeedBox.setChecked(true);
        GameInitSettings init;
        menuRequire(menu.prepareStart(init), "Civilization Wars could not prepare its Research Pace match");
        requireResearchPaceStream(init, TechResearch::Pace::VerySlow);
        OnlineRandomProbeState state;
        state.civWars = true;
        state.sandwormsRespawn = defaults.sandwormsRespawn;
        state.pace = TechResearch::Pace::VerySlow;
        state.requireInitialPace = true;
        onlineRandomProbe = &state;
        menu.onHost();
        onlineRandomProbe = nullptr;
        menuRequire(state.generated && state.playersShown && !pNetworkManager,
                    "Civilization Wars Host Online did not retain pace through player setup");
        std::filesystem::remove(state.path);
    }
    for(const bool civWars : {false, true}) {
        const std::string mod = civWars ? "CivWars" : "vanilla";
        menuRequire(RandomSkirmish::activateMod(mod), "Cannot activate generated-map Research Pace fixture");
        auto setup = fixture;
        setup.online = true;
        setup.rules = effectiveGameOptions;
        setup.rules.researchPace = TechResearch::Pace::Fast;
        for(size_t i = 0; i < setup.mods.size(); ++i)
            if(setup.mods[i].name == mod) setup.mod = static_cast<int>(i);
        CustomGameMenu browser(false, false, &setup);
        OnlineRandomProbeState state;
        state.civWars = civWars;
        state.sandwormsRespawn = setup.rules.sandwormsRespawn;
        state.pace = TechResearch::Pace::Fast;
        state.requireInitialPace = true;
        onlineRandomProbe = &state;
        browser.onRandomMap();
        onlineRandomProbe = nullptr;
        menuRequire(state.generated && browser.retVal == MENU_SETUP_PLAYERS
                    && setup.rules.researchPace == state.pace && browser.currentGameOptions.researchPace == state.pace,
                    "Custom Game's generated-map handoff lost Research Pace");
        GameInitSettings init(getBasename(state.path, true), readCompleteFile(state.path), false, setup.rules);
        requireResearchPaceStream(init, state.pace);
        std::filesystem::remove(state.path);
    }
    {
        // Every Tornie-family edition uses the same taller Game Rules layout.
        menuRequire(RandomSkirmish::activateMod("Tornie"), "Cannot activate family Research Pace geometry fixture");
        GameOptionsWindow options(defaults);
        menuRequire(options.vbox.getMinimumSize().x <= options.getSize().x
                    && options.vbox.getMinimumSize().y <= options.getSize().y
                    && options.getSize().x <= getRendererWidth() && options.getSize().y <= getRendererHeight(),
                    "Family Game Rules no longer fit the viewport");
        requireResearchMenuBounds(options, options.damageLowersLandValueCheckbox);
        requireResearchMenuBounds(options, options.mountainSceneryCheckbox);
        requireResearchMenuBounds(options, options.unpoweredZonesVacateCheckbox);
        // Turrets Can Fire On Buildings (default off) fits the family layout too.
        requireResearchMenuBounds(options, options.turretsFireOnBuildingsCheckbox);
        menuRequire(!options.turretsFireOnBuildingsCheckbox.isChecked(),
                    "Game Rules show Turrets Can Fire On Buildings on by default");
        chooseResearchMenuPace(options, options.researchPaceDropDownBox, TechResearch::Pace::Normal,
                              "family-research-pace-Tornie");
    }
    menuRequire(previousConfig.saveChangesTo(getConfigFilepath()), "Cannot restore the Research Pace fixture profile");
    settings.general.customGameMod = previousCustomMod;
    settings.general.duneCityCampaignSkin = previousSkin;
    menuRequire(RandomSkirmish::activateMod(previousMod), "Cannot restore the Research Pace fixture mod");
    effectiveGameOptions = previousOptions;
    SDL_Log("RESEARCH_PACE_MENUS: all four choices, single/custom/generated-online propagation, streams and crest-safe geometry");
}

namespace TerrainMixMenuProbe {

void requireButtonFit(const TextButton& button, const SDL_Rect& bounds) {
    auto text = button.getText();
    if(MenuTheme::isDesertUISkin())
        for(char& c : text) if(c >= 'a' && c <= 'z') c -= 'a' - 'A';
    const bool retro = MenuTheme::isClassicDesert();
    const bool display = MenuTheme::isLapisEnamel() && bounds.h >= 28;
    auto& style = GUIStyle::getInstance();
    const auto width = [&](int size) {
        return retro ? pFontManager->getRetroTextWidth(text, size)
            : display ? pFontManager->getDisplayTextWidth(text, size)
            : static_cast<int>(style.getTextWidth(text, size));
    };
    const auto height = [&](int size) {
        return retro ? pFontManager->getRetroTextHeight(text, size)
            : display ? pFontManager->getDisplayTextHeight(text, size)
            : static_cast<int>(style.getTextHeight(size));
    };
    int size = bounds.h >= 48 ? 22 : bounds.h >= 38 ? 20 : bounds.h >= 30 ? 18 : bounds.h >= 24 ? 16 : 14;
    if(display) size += 4;
    while(size > 8 && (width(size) + 12 > bounds.w || height(size) + 4 > bounds.h)) --size;
    menuRequire(size >= 10 && width(size) + 12 <= bounds.w && height(size) + 4 <= bounds.h,
                "Random Skirmish button caption does not fit");
}

void requireGeometry(RandomSkirmishMenu& menu) {
    menuRequire(menu.getSize() == Point(640, 480) && menu.rowHeight >= 18 && menu.rowHeight <= menu.rowPitch,
                "Terrain controls do not use the compact 640x480 layout");
    if(!menu.multiplayer) menuRequire(menu.rowPitch == 18, "Random Skirmish no longer fits twenty compact rows");
    const auto mapHeader = researchMenuBounds(menu, menu.captions[0]);
    const auto keepSeed = researchMenuBounds(menu, menu.fixedSeedBox);
    menuRequire(keepSeed.y == mapHeader.y && keepSeed.x >= mapHeader.x + mapHeader.w,
                "Keep this seed does not share the Map header's control slot");
    std::vector<SDL_Rect> leaves;
    leaves.reserve(menu.windowWidget.containedWidgets.size() + 8);
    auto& style = GUIStyle::getInstance();
    const auto collect = [&](auto&& self, Widget* widget) -> void {
        if(!widget->isVisible()) return;
        if(auto* row = dynamic_cast<HBox*>(widget)) {
            for(const auto& data : row->containedWidgets) self(self, data.pWidget);
            return;
        }
        const auto bounds = researchMenuBounds(menu, *widget);
        menuRequire(bounds.w > 0 && bounds.h > 0 && bounds.x >= 0 && bounds.y >= 0
                    && bounds.x + bounds.w <= 640 && bounds.y + bounds.h <= 480,
                    "Random Skirmish control or caption is clipped outside 640x480");
        SDL_Rect ink = bounds;
        if(auto* label = dynamic_cast<Label*>(widget)) {
            if(label->getText().empty()) ink.w = ink.h = 0;
            else {
                const int font = label->getTextFontSize();
                const auto lines = greedyWordWrap(label->getText(), bounds.w, [&](const std::string& text) {
                    return style.getMinimumLabelSize(text, font).x - 4;
                });
                int width = 0;
                for(const auto& line : lines) width = std::max(width, static_cast<int>(style.getTextWidth(line, font)));
                const int height = static_cast<int>(style.getTextHeight(font)) * static_cast<int>(lines.size())
                    + 2 * (static_cast<int>(lines.size()) - 1);
                // As in the existing UI gallery: font metrics include up to three empty descent pixels.
                menuRequire(width + 3 <= bounds.w + 1 && height <= bounds.h + 3,
                            "Random Skirmish caption wraps or clips within its row");
                ink.w = std::min(bounds.w, width + 6);
                ink.h = std::min(bounds.h, height + 4);
                const int alignment = label->getAlignment();
                if(alignment & Alignment_Right) ink.x += bounds.w - ink.w;
                else if(!(alignment & Alignment_Left)) ink.x += (bounds.w - ink.w) / 2;
                if(alignment & Alignment_Bottom) ink.y += bounds.h - ink.h;
                else if(!(alignment & Alignment_Top)) ink.y += (bounds.h - ink.h) / 2;
            }
        } else if(auto* checkbox = dynamic_cast<Checkbox*>(widget)) {
            menuRequire(style.getMinimumCheckboxSize(checkbox->getText()).x <= bounds.w
                        && static_cast<int>(style.getTextHeight(14)) <= bounds.h + 3,
                        "Random Skirmish checkbox caption does not fit");
        } else if(auto* dropdown = dynamic_cast<DropDownBox*>(widget)) {
            menuRequire(static_cast<int>(style.getTextWidth(dropdown->getSelectedEntry(), 14)) + 20 <= bounds.w
                        && static_cast<int>(style.getTextHeight(14)) <= bounds.h + 3,
                        "Random Skirmish AI or choice caption does not fit");
        } else if(auto* slider = dynamic_cast<Slider*>(widget)) {
            for(const auto& entry : slider->entries)
                menuRequire(static_cast<int>(style.getTextWidth(entry.first, 12)) + 3 <= slider->textWidth(),
                            "Random Skirmish slider cannot show one of its values");
            menuRequire(static_cast<int>(style.getTextHeight(12)) <= bounds.h + 3,
                        "Random Skirmish slider value is too tall");
        } else if(auto* text = dynamic_cast<TextBox*>(widget)) {
            menuRequire(static_cast<int>(style.getTextWidth(text->getText(), text->fontSize)) + 6 <= bounds.w
                        && static_cast<int>(style.getTextHeight(text->fontSize)) <= bounds.h + 3,
                        "Random Skirmish seed does not fit");
        } else if(auto* button = dynamic_cast<TextButton*>(widget)) {
            requireButtonFit(*button, bounds);
        }
        leaves.push_back(ink);
    };
    for(const auto& data : menu.windowWidget.containedWidgets) collect(collect, data.pWidget);
    const SDL_Rect crests[] = {{11, 11, 53, 54}, {640 - 11 - 53, 11, 53, 54},
        {11, 480 - 11 - 54, 53, 54}};
    for(size_t i = 0; i < leaves.size(); ++i) {
        if(MenuTheme::isDesertUISkin())
            for(const auto& crest : crests)
                menuRequire(!SDL_HasIntersection(&leaves[i], &crest),
                            "Random Skirmish control or caption covers an original 53x54 corner crest");
        for(size_t j = i + 1; j < leaves.size(); ++j)
            menuRequire(!SDL_HasIntersection(&leaves[i], &leaves[j]),
                        "Random Skirmish controls or captions overlap");
    }
    SDL_Log("TERRAIN_MIX_GEOMETRY: mod=%s multiplayer=%d visible=%zu rowPitch=%d rowHeight=%d crests=53x54 inset=11",
            menu.selectedMod().c_str(), menu.multiplayer, leaves.size(), menu.rowPitch, menu.rowHeight);
}

using Shares = std::array<int, 3>;

void requireShares(RandomSkirmishMenu& menu, const Shares& expected) {
    const Shares actual{menu.sandBox.getSelectedEntryIntData(), menu.rockBox.getSelectedEntryIntData(),
                        menu.mountainBox.getSelectedEntryIntData()};
    for(int share : actual)
        menuRequire(share >= 0 && share <= 100 && share % 5 == 0, "Terrain slider left the 0..100 step-five range");
    menuRequire(actual[0] + actual[1] + actual[2] == 100 && actual == expected,
                "Terrain slider rebalance is not deterministic or does not total 100");
    const auto params = menu.readParams();
    menuRequire(params.sandPercent == actual[0] && params.rockPercent == actual[1] && params.mountainPercent == actual[2],
                "Terrain controls do not reach the generated-map parameters");
}

void click(RandomSkirmishMenu& menu, Widget& widget, int localX = -1) {
    const auto bounds = researchMenuBounds(menu, widget);
    const int x = bounds.x + (localX >= 0 ? localX : bounds.w / 2), y = bounds.y + bounds.h / 2;
    menuRequire(menu.handleMouseLeft(x, y, true), "Terrain fixture click did not reach a real menu control");
    menu.handleMouseLeft(x, y, false);
}

void verify() {
    menuRequire(getRendererWidth() == 640 && getRendererHeight() == 480 && MenuTheme::isDesertUISkin(),
                "Terrain fixture requires the real 640x480 desert UI and its original crests");
    for(const std::string mod : {"vanilla", "dunecity"}) {
        menuRequire(RandomSkirmish::activateMod(mod), "Cannot activate the terrain menu fixture mod");
        SkirmishGenerator::Params params;
        params.mod = mod;
        params.mode = RandomSkirmish::modeForMod(mod);
        params.seed = 20261103;
        params.fixedSeed = true;
        params.techLevel = 8;
        params.researchLab = true;
        params.allies = 1;
        params.enemies = 2;
        params.spectate = true;
        params.playerSide.playerClass = "qBotMedium";
        params.playerSide.city = params.allySide.city = params.enemySide.city = params.startSide.city = 3;
        INIFile config(getConfigFilepath());
        params.save(config);
        menuRequire(config.saveChangesTo(getConfigFilepath()), "Cannot write isolated last-used terrain choices");
        const std::string name = mod == "vanilla" ? "desert" : "city";
        Shares expected{75, 20, 5};
        {
            RandomSkirmishMenu menu;
            Slider* sliders[] = {&menu.sandBox, &menu.rockBox, &menu.mountainBox};
            for(Slider* slider : sliders) {
                menuRequire(slider->getNumEntries() == 21 && !slider->getTooltipText().empty(),
                            "A terrain percentage slider or its explanation is missing");
                for(int i = 0; i < 21; ++i)
                    menuRequire(slider->getEntryIntData(i) == i * 5, "Terrain percentages do not advance by five");
            }
            requireShares(menu, expected);
            requireGeometry(menu);
            menuCapture(menu, "terrain-mix-" + name);
            const auto show = [&](const Shares& shares) {
                params.sandPercent = shares[0];
                params.rockPercent = shares[1];
                params.mountainPercent = shares[2];
                menu.showParams(params);
                expected = shares;
                requireShares(menu, expected);
            };
            // A full programmatic triplet must not be rebalanced while its widgets are selected.
            show({60, 25, 15});
            show({75, 20, 5});
            const int partners[3][2] = {{1, 2}, {0, 2}, {1, 0}};
            const auto expectMove = [&](int moved, int target) {
                int delta = target - expected[moved];
                expected[moved] = target;
                for(int other : partners[moved]) {
                    const int next = std::clamp(expected[other] - delta, 0, 100);
                    delta -= expected[other] - next;
                    expected[other] = next;
                }
                menuRequire(delta == 0, "Terrain fixture could not balance a legal percentage");
            };
            // Visit every step in a fixed, non-monotonic order, through the menu's real click
            // routing and wheel routing. This crosses both 0/100 boundaries for every share.
            for(int moved = 0; moved < 3; ++moved) {
                auto& slider = *sliders[moved];
                for(int step = 0; step < 21; ++step) {
                    const int target = (step * 8 % 21) * 5;
                    expectMove(moved, target);
                    click(menu, slider, slider.stepPosition(target / 5));
                    requireShares(menu, expected);
                    const auto bounds = researchMenuBounds(menu, slider);
                    for(bool up : {true, false}) {
                        expectMove(moved, std::clamp(expected[moved] + (up ? 5 : -5), 0, 100));
                        menuRequire(menu.handleMouseWheel(bounds.x + slider.trackStart(), bounds.y + bounds.h / 2, up),
                                    "Terrain fixture wheel did not reach the real percentage slider");
                        requireShares(menu, expected);
                    }
                }
            }
            show({65, 20, 15});
            click(menu, menu.fixedSeedBox);
            menuRequire(!menu.fixedSeedBox.isChecked(), "Keep this seed cannot be clicked in the Map header");
            click(menu, menu.fixedSeedBox);
            menuRequire(menu.fixedSeedBox.isChecked(), "Keep this seed did not toggle back on");
            click(menu, menu.backButton);
            menuRequire(menu.isQuiting(), "Terrain fixture Back did not remember the real menu choices");
        }
        INIFile saved(getConfigFilepath());
        menuRequire(saved.getIntValue("Random Skirmish", "Sand Percent", -1) == expected[0]
                    && saved.getIntValue("Random Skirmish", "Rock Percent", -1) == expected[1]
                    && saved.getIntValue("Random Skirmish", "Mountain Percent", -1) == expected[2]
                    && !saved.hasKey("Random Skirmish", "Rock"),
                    "Last-used terrain percentages were not saved under the explicit keys");
        {
            RandomSkirmishMenu reopened;
            requireShares(reopened, expected);
            menuRequire(reopened.fixedSeedBox.isChecked() && reopened.seedBox.getText() == "20261103",
                        "Reopening last-used terrain lost the fixed seed");
            requireGeometry(reopened);
            menuCapture(reopened, "terrain-mix-" + name + "-reopened");
        }
        {
            RandomSkirmishMenu multiplayer(mod);
            requireShares(multiplayer, expected);
            requireGeometry(multiplayer);
            menuRequire(multiplayer.rulesButton.isVisible() && multiplayer.rulesButton.getParent() == &multiplayer.windowWidget,
                        "Terrain controls displaced multiplayer Game Rules");
            menuCapture(multiplayer, "terrain-mix-" + name + "-multiplayer");
        }
    }
}

}

#include "save-as-map-probe.inc"

// Captured MBA metrics, substituted only in the diagnostic OptionsMenu object.
extern "C" int SDLCALL retinaProbeDisplayBounds(int, SDL_Rect* bounds) {
    *bounds = {0,0,1440,900};
    return 0;
}
extern "C" void SDLCALL retinaProbeWindowSize(SDL_Window*, int* width, int* height) {
    if(width) *width=1440;
    if(height) *height=900;
}
extern "C" int SDLCALL retinaProbeOutputSize(SDL_Renderer*, int* width, int* height) {
    if(width) *width=2880;
    if(height) *height=1800;
    return 0;
}

int runRetinaResolutionProbe() {
    static int stage=0;
    OptionsMenu options;
    options.showPage(1);
    int hd=-1;
    for(size_t i=0;i<options.availScreenRes.size();++i)
        if(options.availScreenRes[i]==Coord(1920,1080)) hd=static_cast<int>(i);
    menuRequire(hd>=0,"The Retina settings menu has no 1920x1080 choice");
    if(stage++==0) {
        options.resolutionDropDownBox.setSelectedItem(hd);
        options.interfaceSizeDropDownBox.setSelectedItem(4);
        menuRequire(options.interfaceSizeDropDownBox.getSelectedEntryIntData()==INTERFACE_HEIGHT_NATIVE,
                    "The Native interface choice is missing");
        menuCapture(options,"retina-hd-selected");
        options.onOptionsOK();
        menuRequire(options.retVal==MENU_QUIT_REINITIALIZE,"HD Apply did not request video reinitialization");
        return MENU_QUIT_REINITIALIZE;
    }
    menuRequire(settings.video.physicalWidth==1920 && settings.video.physicalHeight==1080,
                "Video reinitialization silently reduced the selected HD resolution");
    menuRequire(getRendererWidth()==1920 && getRendererHeight()==1080,
                "Native did not retain the 1920x1080 logical render surface");
    INIFile saved(getConfigFilepath());
    menuRequire(saved.getIntValue("Video","Physical Width",0)==1920
                && saved.getIntValue("Video","Physical Height",0)==1080
                && saved.getIntValue("Video","Interface Height",0)==INTERFACE_HEIGHT_NATIVE,
                "Apply did not persist HD and Native in the isolated profile");
    menuRequire(options.resolutionDropDownBox.getSelectedEntryIntData()==hd,
                "Reopening Settings lost the selected HD resolution");
    int width=0,height=0;
    SDL_GetWindowSize(window,&width,&height);
    SDL_Rect usable{};
    menuRequire(SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window),&usable)==0,
                "The fixture has no usable desktop bounds");
    menuRequire(width<=usable.w && height<=usable.h
                && std::abs(width*1080-height*1920)<=1920,
                "The HD presentation window is offscreen or stretched");
    float logicalX=0,logicalY=0;
    SDL_RenderWindowToLogical(renderer,width/2,height/2,&logicalX,&logicalY);
    menuRequire(std::abs(logicalX-960.0f)<=2 && std::abs(logicalY-540.0f)<=2,
                "HD mouse coordinates do not map to the logical render surface");
    menuCapture(options,"retina-hd-reopened");
    toogleFullscreen();
    menuRequire((SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN_DESKTOP)!=0,
                "The HD fullscreen transition failed");
    toogleFullscreen();
    menuRequire((SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN_DESKTOP)==0,
                "The HD return to windowed mode failed");
    SDL_GetWindowSize(window,&width,&height);
    menuRequire(width<=usable.w && height<=usable.h
                && settings.video.physicalWidth==1920 && settings.video.physicalHeight==1080,
                "Fullscreen return lost HD or created an offscreen window");
    SDL_Log("MENU_PROBE_PASS: captured Retina display metrics expose 1920x1080; real Settings Apply"
            " and video reinitialization retain HD/Native, saved settings and reopening; the fitted"
            " window preserves aspect and mouse mapping, and fullscreen returns without losing HD");
    return MENU_QUIT_DEFAULT;
}
#ifdef DUNECITY_NATIVE_POINTER_PROBE
#include "pointer-mapping-probe.inc"
#include "editor-library-native-probe.inc"
#endif


int runMenuProbe() {
#ifdef DUNECITY_NATIVE_POINTER_PROBE
    if(std::getenv("MENU_POINTER_MAPPING"))return runPointerMappingProbe();
    if(std::getenv("MENU_EDITOR_LIBRARY"))return EditorLibraryNativeProbe::run();
#endif
    if(std::getenv("MENU_RETINA_RESOLUTION"))return runRetinaResolutionProbe();
    menuRequire(getRendererWidth()==std::atoi(std::getenv("MENU_PROBE_WIDTH"))
                && getRendererHeight()==std::atoi(std::getenv("MENU_PROBE_HEIGHT")),
                "Probe did not render at the requested dimensions");
    settings.general.playerName = "Menu tester";
    if(std::getenv("MENU_TERRAIN_MIX")) {
        TerrainMixMenuProbe::verify();
        SDL_Log("MENU_PROBE_PASS: 640x480 Sand/Rock/Mountain real clicks and wheels, deterministic totals,"
                " last-used reopening, desert/city screenshots and non-overlapping crest-safe controls");
        return MENU_QUIT_DEFAULT;
    }
    if(std::getenv("MENU_TORNIE_FAMILY")) {
        settings.network.directDevelopmentEndpoint = "";
        verifyTornieFamilyMenus();
        SDL_Log("MENU_PROBE_PASS: all six Tornie-family campaign, custom lobby and editor menus");
        return MENU_QUIT_DEFAULT;
    }
    verifySavedUserMapLists();
    verifyCampaignMapLibrary();
    verifySaveAsMap();
    settings.network.relayUseDevelopmentEndpoint = true;
    // Disable online discovery in this fixture; admission and transport have separate tests.
    settings.network.directDevelopmentEndpoint = "";
    const auto installedSkin = std::filesystem::path(ModManager::instance().getModPath("dunecity"))
        / "graphics_skins" / "Dune2" / "zones" / "dunecity_atreides_residential_zone" / "zone.ini";
    menuRequire(std::filesystem::is_regular_file(installedSkin),
                "Bundled DuneCity skin was not installed into the fresh profile");
    ModManager::instance().setActiveMod("vanilla");
    effectiveGameOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    {
        auto& mods = ModManager::instance();
        // Upgrading a Dune2R profile previously captured by Workshop must not
        // retain its materialized copy of older Vanilla flight rules.
        {
            INIFile oldRules(mods.getActiveObjectDataPath());
            oldRules.setStringValue("Carryall", "MaxSpeed", "19.2");
            oldRules.setStringValue("Carryall", "TurnSpeed", "0.099");
            menuRequire(oldRules.saveChangesTo(mods.getModPath("Dune2R")+"/ObjectData.ini"),
                        "Cannot seed stale inherited Dune2R fixture");
            menuRequire(mods.dune2rNeedsReseed(), "Stale Dune2R flight rules were not detected");
            mods.initialize();
            menuRequire(!mods.dune2rNeedsReseed(), "Dune2R inherited rules did not refresh");
        }
        for(const auto& name : OnlineModPolicy::approvedMods()) {
            menuRequire(mods.setActiveMod(name), "Approved mod is not installed");
            const bool family = mods.isTornieFamilyContentActive();
            menuRequire(family == (name != "vanilla" && name != "dunecity" && name != "Dune2R" && name != "CivWars"),
                        "Family capability leaked across mod activation");
            if(name == "CivWars") {
                const auto choices = mods.listModChoices();
                menuRequire(std::any_of(choices.begin(), choices.end(), [](const auto& choice) {
                    return choice.name == "CivWars" && choice.displayName == "Civilization Wars";
                }), "Civilization Wars is missing from the mod selector");
                const auto options = mods.loadEffectiveGameOptions(settings.gameOptions);
                menuRequire(mods.getContentBase(name) == "dunecity" && mods.isCityModeActive()
                    && mods.isDuneCityContentActive() && options.cityEffects
                    && options.researchLab && options.trooperAntiAir && options.sandwormsRespawn,
                    "CivWars did not inherit the DuneCity economy and required rules");
                GameInitSettings own("Own scenario", "[BASIC]\nTechLevel=5\n[Atreides]\nCredits=123\n", false, options);
                menuRequire(!own.isCivilizationWars() && own.getFiledata().find("TechLevel=5") != std::string::npos,
                    "Rules-only CivWars changed an authored scenario or enabled generated lane respawns");
            }
            if(family) {
                const bool lite = name.size() >= 4 && name.compare(name.size() - 4, 4, "Lite") == 0;
                const auto& roster = mods.getPlayableHouses();
                menuRequire(roster.size() == (lite ? 6u : 12u)
                            && mods.isTornieFamilyLiteContentActive() == lite,
                            "Edition roster or Lite capability was not loaded from metadata");
                menuRequire(!mods.isCityModeActive(), "Family mod enabled DuneCity city simulation");
                ObjectData units;
                units.loadFromINIFile(mods.getActiveObjectDataPath(), false);
                for(int house : roster) {
                    menuRequire(isPlayerHouseID(house), "Edition roster exposed the Natives house");
                    menuRequire(pGFXManager->createFactionFrameBackground(UI_MapChoiceScreen, house) != nullptr,
                                "Shared faction region frame cannot load");
                }
                if(!lite) {
                    const auto& cat = mods.getActiveMentatInfo(HOUSE_WILDSPADE);
                    const auto& husky = mods.getActiveMentatInfo(HOUSE_KLESHMERSH);
                    menuRequire(cat.enabled && cat.restFromBackground && cat.eyesPatches.size() == 2
                                && cat.eyesWidth == 98 && cat.foregroundPolygon.size() == 10,
                                "Guest cat identity lost fitted patch/polygon metadata");
                    menuRequire(husky.enabled && husky.backgroundAsset == "MentatHusky_Kleshmersh.png",
                                "Guest husky identity was remapped to a legacy mentat");
                    menuRequire(mods.getCustomHouseInfo(HOUSE_CUSTOM).scenarioLetter == 'C'
                                && mods.getCustomHouseInfo(HOUSE_THARPIQUE).scenarioLetter == 'T',
                                "Edition metadata changed canonical DuneCity faction identities");
                }
            }
            if(name == "vanilla" || name == "dunecity" || name == "Dune2R" || name == "CivWars") {
                // Exercise the installed mod path and real fixed-point loader:
                // Dune2R inherits Vanilla, while Dune City has a seeded copy.
                ObjectData units;
                units.loadFromINIFile(mods.getActiveObjectDataPath(), false);
                for(int house = 0; house < NUM_HOUSES; ++house) {
                    const double tilesPerSecond = units.data[Unit_Carryall][house].maxspeed.toDouble()
                        * (1000.0 / GAMESPEED_DEFAULT) / TILESIZE;
                    menuRequire(std::abs(tilesPerSecond - 15.0) < 0.0001,
                                "Bundled carryall cruise speed differs from Dynasty normal speed");
                    const double degreesPerSecond = units.data[Unit_Carryall][house].turnspeed.toDouble()
                        * 45 * (1000.0 / GAMESPEED_DEFAULT);
                    menuRequire(std::abs(degreesPerSecond - 253.125) < 0.0001,
                                "Bundled carryall turn rate differs from Dynasty normal speed");
                }
                SDL_Log("CARRYALL_SPEED_PROBE_PASS: %s = 15 tiles/s", name.c_str());
            }
            const auto revisions = Workshop::store().list("mod").size();
            const auto token = OnlineModPolicy::fingerprint();
            menuRequire(OnlineModPolicy::approvedName(token) == name, "Approved mod token cannot identify its installed mod");
            if(name == "dunecity") {
                // Cache stamps are runtime bookkeeping, never presentation or
                // gameplay content. Android and desktop must approve the same art.
                const auto marker = std::filesystem::path(mods.getModPath(name))
                    / "graphics_skins" / ".dune2r_graphics_skins_probe";
                { std::ofstream out(marker); out << "local extraction marker"; }
                menuRequire(OnlineModPolicy::fingerprint() == token,
                            "Android skin cache marker changed approved content identity");
                std::filesystem::remove(marker);
            }
            if(name == "Dune2R") {
                // The optional remastered artwork is downloaded into the canonical
                // mod and is deliberately absent from every shipped package, so a
                // verified download arrives as files the installer payload does not
                // have. That must not change this mod's approved identity: when it
                // did, an actual running online game refused the join with "New mods
                // cannot be joined after the game starts".
                namespace fs = std::filesystem;
                const fs::path root = mods.getModPath(name);
                const fs::path units = root / "graphics_hd" / "units";
                const fs::path unit = units / "approvalprobe";
                const fs::path staging = units / "approvalprobe.download";
                const fs::path compact = root / "graphics_compact" / "objpics";
                const fs::path catalog = root / "asset-catalog.ini";
                const auto shipped = readCompleteFile(catalog.string());
                menuRequire(!token.empty() && !shipped.empty(),
                            "Canonical Dune2R has no approved identity or no bundled catalog");
                SDL_Log("DUNE2R_APPROVAL_TOKEN: %s", token.c_str());

                // A completed pack, the downloader's mount marker, an interrupted
                // pack's staging, optional compact media, and the online catalog
                // bookkeeping Dune2RAssetManager writes around its atomic swap.
                fs::create_directories(unit / "atlases" / "idle");
                { std::ofstream art(unit / "atlases" / "idle" / "east.png", std::ios::binary);
                  art << "downloaded remastered pose"; }
                { std::ofstream manifest(unit / "unit.ini"); manifest << "[Unit]\n; approved probe\n"; }
                { std::ofstream mounted(units / ".mount-revision"); mounted << "approval-probe\n"; }
                fs::create_directories(staging);
                { std::ofstream partial(staging / "east.png.part", std::ios::binary); partial << "half"; }
                fs::create_directories(compact);
                { std::ofstream objpic(compact / "approvalprobe.png", std::ios::binary); objpic << "compact"; }
                { std::ofstream refreshed(root / "asset-catalog-online.ini", std::ios::binary);
                  refreshed << shipped; }
                { std::ofstream previous(root / ".asset-catalog.previous", std::ios::binary);
                  previous << shipped; }
                menuRequire(OnlineModPolicy::approved(),
                            "Verified optional Dune2R artwork lost the canonical mod's online approval");
                menuRequire(OnlineModPolicy::fingerprint() == token,
                            "Downloaded Dune2R artwork changed the approved content identity");

                // The required bundled catalog stays part of that identity: it is
                // where the asset manager reads the pack floor it enforces.
                { std::ofstream edited(catalog, std::ios::app); edited << "\n; local edit\n"; }
                menuRequire(!OnlineModPolicy::approved(),
                            "Edited required Dune2R catalog retained online approval");
                { std::ofstream restored(catalog, std::ios::binary); restored << shipped; }
                menuRequire(OnlineModPolicy::fingerprint() == token,
                            "Restoring the bundled Dune2R catalog did not restore its identity");

                // So do its rules: optional media is excluded, gameplay content is not.
                const fs::path rules = root / "GameOptions.ini";
                const auto options = readCompleteFile(rules.string());
                menuRequire(!options.empty(), "Missing bundled Dune2R rules fixture");
                { std::ofstream changed(rules, std::ios::app); changed << "\nModified = true\n"; }
                menuRequire(!OnlineModPolicy::approved(),
                            "Edited Dune2R rules retained online approval");
                { std::ofstream restored(rules, std::ios::binary); restored << options; }
                menuRequire(OnlineModPolicy::fingerprint() == token,
                            "Restoring the bundled Dune2R rules did not restore its identity");

                // Approval is granted to the canonical installed name only. Authored
                // copies and Workshop snapshot aliases keep using a pregame lobby.
                menuRequire(!OnlineModPolicy::approved("Dune2R Remaster Draft")
                            && !OnlineModPolicy::approved("ws-" + std::string(64, 'a')),
                            "A derived or snapshot Dune2R name gained canonical approval");

                fs::remove_all(unit);
                fs::remove_all(staging);
                fs::remove(units / ".mount-revision");
                fs::remove(compact / "approvalprobe.png");
                fs::remove(root / "asset-catalog-online.ini");
                fs::remove(root / ".asset-catalog.previous");
                menuRequire(OnlineModPolicy::fingerprint() == token,
                            "Removing the optional artwork changed the approved identity");
                {
                    // Save Version owns the whole row the retired metaserver button shared.
                    Dune2REditorMenu editor;
                    const auto pos = editor.windowWidget.getWidgetPosition(&editor.saveVersionButton);
                    menuRequire(pos.x >= 0 && pos.x + editor.saveVersionButton.getSize().x <= editor.getSize().x,
                                "Dune2R Save Version leaves the screen");
                    menuCapture(editor, "dune2r-editor");
                }
            }

            GameInitSettings campaign(HOUSE_ATREIDES, effectiveGameOptions, 1);
            campaign.enableCoop(true, "Approved campaign");
            // The community endpoint is disabled. Even a publishing host must start
            // approved campaigns without capturing or uploading a mod.
            WorkshopGameContent::pin(campaign, true);
            menuRequire(campaign.getModRevisionHash().empty() && campaign.getModName() == name,
                        "Approved campaign created a Workshop dependency");
            menuRequire(Workshop::store().list("mod").size() == revisions,
                        "Approved campaign copied its assets into Workshop");
            // A lobby may pin the bytes of a bundled mod while retaining its
            // installer name, rather than activating a ws-<hash> alias.
            const auto bundled = Workshop::saveMod(name);
            GameInitSettings pinned = campaign;
            pinned.setModRevision(bundled.hash, bundled.version);
            menuRequire(WorkshopGameContent::announcesRevision(name, pinned),
                        "Bundled lobby mod rejected under its installer name");
            menuRequire(WorkshopGameContent::announcesRevision("ws-"+bundled.hash, pinned),
                        "Exact workshop alias rejected");
            pinned.setModRevision(std::string(64,'0'), bundled.version);
            menuRequire(!WorkshopGameContent::announcesRevision(name, pinned),
                        "Installer name bypassed pinned content verification");
            menuRequire(!WorkshopGameContent::announcesRevision("unapproved-mod", pinned),
                        "Unapproved name bypassed pinned content verification");
            CrossplayMenu direct(campaign, true, {}, true, true);
            menuRequire(direct.startImmediately && direct.allowLateJoin, "Approved campaign lost direct start or hot joining");
            menuRequire(direct.activateGameContent(token, true), "Approved hot join requires the community service");
            auto mismatch = token;
            mismatch.back() = token.back() == '0' ? '1' : '0';
            menuRequire(!direct.activateGameContent(mismatch, true), "Approved join accepted changed rules");
        }
        menuRequire(mods.setActiveMod("dunecity"), "Cannot select Dune City");
        menuRequire(mods.getModInfo("dunecity").version == DUNECITY_MOD_VERSION
                    && mods.getModInfo("dunecity").author == "Stefan", "Mod identity is not independent");
        for(const auto* filename : {"QuantBot Config.ini", "GameOptions.ini", "mod.ini"}) {
            const auto path = std::filesystem::path(mods.getModPath("dunecity")) / filename;
            const auto bytes = readCompleteFile(path.string());
            {
                std::ofstream changed(path, std::ios::app);
                changed << (std::string(filename) == "mod.ini" ? "\n[Unapproved]\nEnabled = true\n" : "\nModified = true\n");
            }
            menuRequire(!OnlineModPolicy::approved(), "Modified official-name mod retained hot join approval");
            { std::ofstream restore(path, std::ios::binary); restore << bytes; }
            menuRequire(OnlineModPolicy::approved(), "Restored bundled mod was not approved");
        }
        {
            const auto bytes = readCompleteFile(installedSkin.string());
            menuRequire(!bytes.empty(), "Missing skin fixture");
            auto changed = bytes; changed[0] = changed[0] == '#' ? ';' : '#';
            { std::ofstream file(installedSkin, std::ios::binary); file << changed; }
            menuRequire(!OnlineModPolicy::approved(), "Same-size changed asset retained hot join approval");
            { std::ofstream file(installedSkin, std::ios::binary); file << bytes; }
            menuRequire(OnlineModPolicy::approved(), "Restored skin was not approved");
        }
        const auto extra = std::filesystem::path(mods.getModPath("dunecity")) / "extra-payload.ini";
        { std::ofstream file(extra); file << "changed"; }
        menuRequire(!OnlineModPolicy::approved(), "Extra mod content retained hot join approval");
        std::filesystem::remove(extra);
        menuRequire(OnlineModPolicy::approved(), "Removing extra content did not restore approval");
        const auto original = Workshop::saveMod("dunecity");
        menuRequire(Workshop::activateModRevision(original.hash), "Cannot simulate the previous build's mod selection");
        const auto cachedName = mods.getActiveModName();
        const auto choices = mods.listModChoices();
        menuRequire(std::none_of(choices.begin(), choices.end(), [&](const auto& mod) { return mod.name == cachedName; }),
                    "Official mod appears twice in the picker");
        const auto official = std::find_if(choices.begin(), choices.end(), [](const auto& mod) { return mod.name == "dunecity"; });
        menuRequire(official != choices.end() && official->matchesSelectionName(cachedName)
                    && official->selectionLabel() == "Dune City " + std::string(DUNECITY_MOD_VERSION),
                    "Official mod lost its independent version or cached selection alias");
        const auto registry = mods.listMods();
        menuRequire(std::any_of(registry.begin(), registry.end(), [&](const auto& mod) { return mod.name == cachedName; }),
                    "Picker filtering removed a pinned save dependency");
        {
            CustomGameMenu menu(false, false);
            const auto index = menu.modDropDown.getSelectedIndex();
            menuRequire(index >= 0 && menu.availableMods[index].name == "dunecity",
                        "Active cached Dune City copy fell back to a different mod");
        }
        OnlineModPolicy::restoreApprovedSelection();
        menuRequire(mods.getActiveModName() == "dunecity", "Upgrade left an approved mod on the sharing path");
        const std::string draft = "New campaign probe";
        // Probe profiles are reused; reset only this test-owned full asset copy.
        std::filesystem::remove_all(mods.getModPath(draft));
        menuRequire(mods.createMod(draft, "dunecity") && mods.setActiveMod(draft), "Cannot create new mod fixture");
        const auto authored = Workshop::saveMod(draft);
        menuRequire(Workshop::activateModRevision(authored.hash), "Cannot activate authored snapshot");
        OnlineModPolicy::restoreApprovedSelection();
        menuRequire(!OnlineModPolicy::approved(), "Authored mod inherited approval from its base");
        {
            HouseChoiceMenu menu(true);
            menuRequire(menu.hostCoopButton.getText() == _("Create Lobby"), "New campaign mod bypasses the pregame lobby");
            GameInitSettings campaign(HOUSE_ATREIDES, effectiveGameOptions, 1);
            campaign.enableCoop(true, "New campaign");
            CrossplayMenu direct(campaign, true, {}, true, true);
            menuRequire(!direct.startImmediately && !direct.allowLateJoin, "New mod permits direct start or hot joining");
            menuRequire(!direct.activateGameContent(authored.hash, true), "New mod accepts a running-game join");
            menuRequire(direct.activateGameContent(authored.hash, false), "New mod cannot join its pregame lobby");
            menuCapture(menu, "campaign-new-mod-lobby");
        }
        menuRequire(mods.setActiveMod("vanilla"), "Cannot restore vanilla fixture");
        effectiveGameOptions = mods.loadEffectiveGameOptions(settings.gameOptions);
    }
    {
        HouseChoiceMenu menu(false);
        // A partner AI enables the Difficulty and Role boxes, so every list can open.
        menuRequire(menu.partnerSelector.selectPlayerClass("qBotHard"), "Campaign partner cannot select QuantBot Hard");
        for(auto* dropdown : {&menu.modDropDown, &menu.enemySelector.aiBox, &menu.enemySelector.difficultyBox,
                              &menu.partnerSelector.aiBox, &menu.partnerSelector.difficultyBox,
                              &menu.partnerSelector.roleBox, &menu.startLevelDropDown}) {
            dropdown->onOpenListBoxButton();
            menuCapture(menu, dropdown == &menu.modDropDown ? "campaign-mod-open" : "campaign-options-open");
            const auto* geometry = menu.windowWidget.getWidgetDataFromWidget(dropdown);
            const int top = geometry->position.y + (dropdown->bListBoxAbove
                ? -dropdown->listBox.getSize().y : dropdown->getSize().y);
            menuRequire(top >= 0 && top + dropdown->listBox.getSize().y <= menu.getSize().y,
                        "Campaign dropdown extends outside the menu clip rectangle");
            dropdown->onOpenListBoxButton();
        }
        // A long list must shrink to whole rows, expose its scrollbar, and
        // still accept a click on the last item after wheel scrolling.
        auto& dropdown = menu.partnerSelector.aiBox;
        dropdown.setNumVisibleEntries(40);
        for(int i = dropdown.getNumEntries(); i < 40; ++i)
            dropdown.addEntry("Extra partner " + std::to_string(i), i);
        dropdown.onOpenListBoxButton();
        menuCapture(menu, "campaign-scrolling-options");
        auto& list = dropdown.listBox;
        menuRequire(list.isScrollbarVisible(), "Constrained dropdown has no scrollbar");
        const auto* geometry = menu.windowWidget.getWidgetDataFromWidget(&dropdown);
        const int top = geometry->position.y + (dropdown.bListBoxAbove
            ? -list.getSize().y : dropdown.getSize().y);
        menuRequire(top >= 0 && top + list.getSize().y <= menu.getSize().y,
                    "Long campaign dropdown extends outside the menu");
        const int entryHeight = GUIStyle::getInstance().getListBoxEntryHeight();
        menuRequire((list.getSize().y - 2) % entryHeight == 0, "Dropdown clips a partial row");
        const int x = menu.getPosition().x + geometry->position.x + 10;
        const int y = menu.getPosition().y + top + 3;
        for(int i = 0; i < 40; ++i) menu.handleMouseWheel(x, y, false);
        const int lastRow = 39 - list.firstVisibleElement;
        menuRequire(lastRow >= 0 && (lastRow + 1) * entryHeight <= list.getSize().y - 2,
                    "Wheel scrolling cannot reach the last dropdown entry");
        menu.handleMouseLeft(x, y + lastRow * entryHeight, true);
        menuRequire(dropdown.getSelectedIndex() == 39 && !dropdown.bShowListBox,
                    "Last visible dropdown entry cannot be selected through the menu");
        dropdown.setSelectedItem(0);
    }
    {
        HouseChoiceMenu menu(false);
        menuRequire(HouseChoiceMenu::isPublicGame(),"Campaign should default to public");
        menuRequire(HouseChoiceMenu::getPartnerClass().empty() && menu.partnerSelector.isSpecialSelected(),
                    "Campaign partner should default to None");
        menuRequire(!menu.partnerSelector.difficultyBox.isEnabled() && !menu.partnerSelector.roleBox.isEnabled(),
                    "No partner left Difficulty or Role enabled");
        menu.partnerSelector.aiBox.setSelectedItem(1);
        menuRequire(HouseChoiceMenu::getPartnerClass()=="qBotEasy","Partner setup fixture failed");
        auto& difficulty=menu.partnerSelector.difficultyBox;
        auto& list=difficulty.listBox;
        // A rapid second selection must notify the campaign setup even when
        // it falls within the list widget's double-click interval.
        difficulty.onOpenListBoxButton();
        menuCapture(menu,"ai-partner-selection");
        list.lastClickTime=SDL_GetTicks();
        const int row=3-list.firstVisibleElement;
        const int rowY=1+row*GUIStyle::getInstance().getListBoxEntryHeight()+2;
        const int overlayY=rowY+(difficulty.bListBoxAbove
            ? -list.getSize().y : difficulty.getSize().y);
        difficulty.handleMouseLeftOverlay(10,overlayY,true);
        menuRequire(difficulty.getSelectedIndex()==3,"Brutal selection fixture missed its row");
        menuRequire(HouseChoiceMenu::getPartnerClass()=="qBotBrutal","Brutal selection left campaign launch on another AI");
        menuRequire(!difficulty.bShowListBox,"Difficulty dropdown did not close after selection");
        // Every QuantBot difficulty and role reaches the launch: Builder keeps the former AI Support classes.
        const char* const difficulties[] = {"Easy","Medium","Hard","Brutal","Defend"};
        const char* const rolePrefixes[] = {"qBot","qBotSupport","qBotFighter"};
        for(int d=0;d<5;++d) {
            difficulty.setSelectedItem(d);
            for(int r=0;r<3;++r) {
                menu.partnerSelector.roleBox.setSelectedItem(r);
                menuRequire(HouseChoiceMenu::getPartnerClass()==std::string(rolePrefixes[r])+difficulties[d],
                            "AI partner choice mapping changed");
            }
        }
        menu.partnerSelector.aiBox.setSelectedItem(0);
        menuRequire(HouseChoiceMenu::getPartnerClass().empty(),"None partner still launches an AI");
        // Enemies offer QuantBot difficulties or the Campaign AI, never a role.
        menuRequire(!menu.enemySelector.roleBox.isVisible(),"Enemy AI offers a role");
        menu.enemySelector.aiBox.setSelectedItem(1);
        menuRequire(HouseChoiceMenu::getEnemyClass()=="CampaignAIPlayer" && !menu.enemySelector.difficultyBox.isEnabled(),
                    "Enemy Campaign AI choice mapping changed");
        menu.enemySelector.aiBox.setSelectedItem(0);
        for(int d=0;d<5;++d) {
            menu.enemySelector.difficultyBox.setSelectedItem(d);
            menuRequire(HouseChoiceMenu::getEnemyClass()==std::string("qBot")+difficulties[d],"Enemy AI choice mapping changed");
        }
        // QuantBot Easiest is the sixth and last difficulty, with its own description.
        menuRequire(menu.enemySelector.difficultyBox.getNumEntries()==6,"Enemy AI does not offer six QuantBot difficulties");
        menu.enemySelector.difficultyBox.setSelectedItem(5);
        menuRequire(HouseChoiceMenu::getEnemyClass()=="qBotEasiest","Enemy AI does not offer QuantBot Easiest last");
        menuRequire(menu.enemySelector.selectPlayerClass("qBotEasiest") && HouseChoiceMenu::getEnemyClass()=="qBotEasiest",
                    "Enemy cannot select QuantBot Easiest by class");
        menuRequire(menu.partnerSelector.selectPlayerClass("qBotSupportHard"),"Partner cannot select Builder Hard");
        menuRequire(menu.enemySelector.selectPlayerClass("qBotHard"),"Enemy cannot select QuantBot Hard");
        menu.startLevelDropDown.setSelectedItem(6);
        // A stale cached callback result must never override the live widgets
        // when the player presses Start.
        HouseChoiceMenu::s_partnerClass="qBotBrutal";
        HouseChoiceMenu::s_enemyClass="qBotEasy";
        HouseChoiceMenu::s_startLevel=1;
        menu.hostCoopButton.handleMouseLeft(10,10,true);
        menu.hostCoopButton.handleMouseLeft(10,10,false);
        menuRequire(menu.isQuiting() && HouseChoiceMenu::getPartnerClass()=="qBotSupportHard"
            && HouseChoiceMenu::getEnemyClass()=="qBotHard" && HouseChoiceMenu::getStartLevel()==7,
            "Start launched stale AI or mission choices");
    }
    {
        // Reworked campaign (docs/reworked-campaign.md): Maps offers Original and Reworked (the DuneCity
        // campaign has its own main-menu screen); Reworked offers only houses with all 22 reworked missions
        // (Atreides, Harkonnen and Ordos), shows the REMASTERED badge and reaches the launch; Original
        // restores every house and drops the badge.
        HouseChoiceMenu::s_reworkedMaps=false;
        HouseChoiceMenu menu(false);
        auto& maps=menu.campaignMapsDropDown;
        menuRequire(maps.getNumEntries()==2 && maps.getEntry(0)==_("Original") && maps.getEntry(1)==_("Reworked")
                    && maps.getSelectedIndex()==0 && maps.isEnabled() && !HouseChoiceMenu::isDuneCityCampaign(),
                    "Campaign Maps should offer Original (selected) and Reworked");
        menuRequire(menu.houseChoices.count>1 && !menu.showsRemasteredWatermark(),
                    "Original maps should offer every house without the badge");
        menuCapture(menu,"campaign-original-maps");
        const int originalGold=remasteredBadgePixels();
        maps.setSelectedItem(1,true);
        menuRequire(HouseChoiceMenu::isReworkedMaps() && menu.showsRemasteredWatermark(),
                    "Reworked maps choice did not reach the campaign launch");
        {
            std::set<int> offered;
            for(int i = 0; i < menu.houseChoices.count; ++i) offered.insert(menu.houseChoices[i]);
            const std::set<int> complete{HOUSE_ATREIDES, HOUSE_HARKONNEN, HOUSE_ORDOS};
            menuRequire(menu.houseChoices.count==3 && offered==complete && complete.count(HouseChoiceMenu::s_house)==1,
                        "Reworked maps should offer only Atreides, Harkonnen and Ordos, the complete reworked campaigns");
        }
        menuCapture(menu,"campaign-reworked-maps");
        const int reworkedGold=remasteredBadgePixels();
        menuRequire(reworkedGold>=20 && reworkedGold>originalGold*4+10,
                    "The Campaign screen does not show the REMASTERED badge for reworked maps");
        maps.setSelectedItem(0,true);
        menuRequire(!HouseChoiceMenu::isReworkedMaps() && menu.houseChoices.count>1,
                    "Original maps did not restore every house");
    }
    {
        // DuneCity Campaign (docs/city-campaign.md): its own screen, without the connection, maps and mod
        // choices. Without the DuneCity mod it offers no start; with it, Atreides alone and the ten
        // missions, the start mission's name and goals, and a launch that keeps the choices.
        auto& mods=ModManager::instance();
        const std::string previousMod=mods.getActiveModName();
        HouseChoiceMenu::s_reworkedMaps=true;
        menuRequire(mods.setActiveMod("vanilla"), "Cannot select vanilla for the city campaign check");
        {
            HouseChoiceMenu menu(false,false,false,true);
            menuRequire(!menu.hostCoopButton.isEnabled(), "Without the DuneCity mod the DuneCity Campaign offers a start");
        }
        menuRequire(mods.setActiveMod(DuneCityCampaign::kMod), "Cannot select Dune City for the city campaign");
        HouseChoiceMenu::s_startLevel=1;
        {
            HouseChoiceMenu menu(true,false,false,true);
            menuRequire(HouseChoiceMenu::isDuneCityCampaign() && !HouseChoiceMenu::isReworkedMaps()
                        && !HouseChoiceMenu::isOnline() && !menu.showsRemasteredWatermark(),
                        "The DuneCity Campaign screen does not launch the offline city campaign");
            menuRequire(menu.campaignMapsDropDown.getNumEntries()==0 && menu.availableMods.empty()
                        && menu.modDropDown.getNumEntries()==0,
                        "The DuneCity Campaign screen should offer no maps or mod choice");
            menuRequire(menu.houseChoices.count==1 && menu.houseChoices[0]==DuneCityCampaign::kHouse
                        && menu.house2Button.isVisible() && !menu.house1Button.isVisible() && !menu.house3Button.isVisible(),
                        "The DuneCity campaign should offer only Atreides, centred");
            menuRequire(menu.startLevelDropDown.getNumEntries()==DuneCityCampaign::kMissions
                        && menu.startLevelDropDown.getEntry(DuneCityCampaign::kMissions-1)
                               ==_("Mission ")+std::to_string(DuneCityCampaign::kMissions),
                        "The DuneCity campaign should list its ten missions");
            menuRequire(menu.missionLabel.getText()=="Mission 1: Sihaya Basin"
                        && menu.missionDescription.getText().rfind("Goal: 20,000 people", 0)==0,
                        "The DuneCity Campaign screen does not show the start mission's goals");
            menu.startLevelDropDown.setSelectedItem(6,true);
            menuRequire(menu.missionLabel.getText()=="Mission 7: Shield Wall Breach",
                        "The mission panel does not follow the start mission");
            menuCapture(menu,"campaign-dunecity");
            menu.hostCoopButton.handleMouseLeft(10,10,true);
            menu.hostCoopButton.handleMouseLeft(10,10,false);
            menuRequire(menu.isQuiting() && HouseChoiceMenu::getStartLevel()==7
                        && HouseChoiceMenu::s_house==DuneCityCampaign::kHouse,
                        "Start did not launch the chosen DuneCity mission");
        }
        {
            // The regular Campaign screen leaves the city campaign.
            HouseChoiceMenu menu(false);
            menuRequire(!HouseChoiceMenu::isDuneCityCampaign() && menu.houseChoices.count>1,
                        "The Campaign screen kept the DuneCity campaign");
        }
        HouseChoiceMenu::s_reworkedMaps=false;
        menuRequire(mods.setActiveMod(previousMod), "Cannot restore the mod after the city campaign check");
    }
    {
        // Between reworked missions the briefing carries the badge; an original briefing does not.
        int gold[2]={0,0};
        for(const bool reworked : {false,true}) {
            ReworkedCampaign::WatermarkScope remastered(reworked);
            BriefingMenu briefing(HOUSE_ATREIDES,12,BRIEFING);
            menuCapture(briefing,reworked ? "briefing-reworked" : "briefing-original");
            gold[reworked]=remasteredBadgePixels();
        }
        menuRequire(!ReworkedCampaign::isWatermarkVisible(),"The badge scope did not restore the menus");
        menuRequire(gold[1]>=20 && gold[1]>gold[0]*4+10,"The reworked briefing does not show the REMASTERED badge");
    }
    {
        ListBox list;
        list.addEntry("First");list.addEntry("Second");
        list.resize(200,100);
        int selections=0,doubleClicks=0;
        list.setOnSelectionChange([&](bool){++selections;});
        list.setOnDoubleClick([&](){++doubleClicks;});
        list.lastClickTime=SDL_GetTicks();
        list.handleMouseLeft(10,3,true);
        menuRequire(selections==1 && doubleClicks==0,"First row click incorrectly counted as a double click");
        list.lastClickTime=SDL_GetTicks();
        list.handleMouseLeft(10,GUIStyle::getInstance().getListBoxEntryHeight()+3,true);
        menuRequire(selections==2 && doubleClicks==0,"Rapid different-row selection triggered double click");
        list.lastClickTime=SDL_GetTicks();
        list.handleMouseLeft(10,GUIStyle::getInstance().getListBoxEntryHeight()+3,true);
        menuRequire(selections==2 && doubleClicks==1,"Same-row double click stopped activating the row");
    }
    {
        // First launch on a non-city mod shows an OK-only tip, once per install. Stefan,
        // 2026-11-22: no Enable button; say how to choose Dune City and other mods such as
        // Tornie and Dune2R. Closing it records it as seen and never switches the mod.
        auto& mods = ModManager::instance();
        const std::string previousMod = mods.getActiveModName();
        char markerPath[FILENAME_MAX];
        menuRequire(fnkdat("dunecity-first-launch.done", markerPath, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT) >= 0,
                    "Cannot locate the first-launch marker");
        const std::filesystem::path marker(markerPath);
        std::error_code ignored;
        const bool hadMarker = std::filesystem::exists(marker, ignored);
        std::filesystem::remove(marker, ignored);
        if(previousMod != "vanilla") menuRequire(mods.setActiveMod("vanilla"), "Cannot select Vanilla for the first-launch tip");
        {
            MainMenu first;
            first.showFirstLaunchCityPromptIfNeeded();
            auto* tip = dynamic_cast<MsgBox*>(first.pChildWindow);
            menuRequire(tip && !dynamic_cast<QstBox*>(first.pChildWindow) && first.bFirstLaunchPromptOpen,
                        "First launch did not show the OK-only mod tip");
            const std::string text = tip->getText();
            for(const char* bundled : {"dunecity", "Tornie", "Dune2R"}) {
                menuRequire(mods.modExists(bundled), "A mod named in the first-launch tip is not bundled");
                menuRequire(text.find(mods.getModInfo(bundled).displayName) != std::string::npos,
                            "First-launch tip does not name a bundled mod as the Mod list shows it");
            }
            for(const char* place : {"Campaign", "Custom Game", "Random Skirmish", "Mod list"})
                menuRequire(text.find(place) != std::string::npos, "First-launch tip lost where mods are chosen");
            menuRequire(text.find("Enable") == std::string::npos && text.find("MODS") == std::string::npos,
                        "First-launch tip still offers to enable a mod or names the removed MODS screen");
            menuCapture(first,"first-launch-mod-tip");
            tip->onOK();
            first.processChildWindowOpenCloses();
            menuRequire(!first.pChildWindow && !first.bFirstLaunchPromptOpen, "OK did not close the first-launch tip");
            menuRequire(std::filesystem::is_regular_file(marker), "Closing the first-launch tip did not record it as seen");
            menuRequire(mods.getActiveModName() == "vanilla", "Closing the first-launch tip changed the active mod");
            MainMenu again;
            again.showFirstLaunchCityPromptIfNeeded();
            menuRequire(!again.pChildWindow && !again.bFirstLaunchPromptOpen, "First-launch tip appeared a second time");
        }
        if(!hadMarker) std::filesystem::remove(marker, ignored);
        if(previousMod != "vanilla") {
            menuRequire(mods.setActiveMod(previousMod), "Cannot restore the mod after the first-launch tip");
            effectiveGameOptions = mods.loadEffectiveGameOptions(settings.gameOptions);
        }
        SDL_Log("MENU_FIRST_LAUNCH_TIP_PASS: OK-only, names Dune City, Tornie and Dune2R, shown once");
    }
    {
        MainMenu menu;
        menuRequire(menu.modVersionLabel.getText() == "App v" + getDisplayVersion(),
                    "Home does not display the cached application version");
        menuRequire(menu.modVersionLabel.isVisible()
                    && menu.modVersionLabel.getMinimumSize().x <= menu.modVersionLabel.getSize().x
                    && menu.modVersionLabel.getMinimumSize().y <= menu.modVersionLabel.getSize().y,
                    "Home clips the full application version");
        menuRequire(std::string(SDL_GetWindowTitle(window)) == "DuneCity " + getDisplayVersion(),
                    "SDL window title and Home application versions disagree");
        SDL_Log("MENU_VERSION_PASS: %s", menu.modVersionLabel.getText().c_str());
        menuRequire(menu.campaignButton.isVisible() && menu.customButton.isVisible() && menu.randomSkirmishButton.isVisible()
            && menu.civWarsButton.isVisible() && menu.onlineButton.isVisible(), "Home play actions missing");
        // DuneCity Campaign took Continue's place (Stefan, 2026-11-21), directly below Campaign.
        menuRequire(menu.duneCityCampaignButton.isVisible() && menu.duneCityCampaignButton.getText()=="DuneCity Campaign"
            && menu.windowWidget.getWidgetPosition(&menu.duneCityCampaignButton).y
               > menu.windowWidget.getWidgetPosition(&menu.campaignButton).y
            && menu.windowWidget.getWidgetPosition(&menu.duneCityCampaignButton).y
               < menu.windowWidget.getWidgetPosition(&menu.customButton).y,
            "DuneCity Campaign is not between Campaign and Custom Game");
        menuRequire(menu.windowWidget.getWidgetPosition(&menu.civWarsButton).y
            > menu.windowWidget.getWidgetPosition(&menu.randomSkirmishButton).y,
            "Civilization Wars is not below Random Skirmish");
        menuRequire(!menu.displayButton.isVisible(),"Duplicate Display entry remains");
        menuRequire(menu.editorsButton.isVisible() && menu.editorsButton.getText()=="Editors"
            && menu.modesButton.getText()=="Extras", "Workshop and Extras destinations are not distinct");
        menuRequire(!menu.campaignButton.keyboardFocusVisible,"Home shows unsolicited keyboard focus");
        menuCapture(menu,"home");
        SDL_Event tab{}; tab.type=SDL_KEYDOWN; tab.key.keysym.sym=SDLK_TAB;
        std::vector<TextButton*> tabOrder{&menu.campaignButton,&menu.duneCityCampaignButton,&menu.customButton,&menu.randomSkirmishButton,&menu.civWarsButton,&menu.loadButton,&menu.optionsButton,&menu.editorsButton,&menu.modesButton,&menu.quitButton};
#if defined(DUNECITY_DESKTOP_UPDATER)
        tabOrder.push_back(&menu.updateButton);
#endif
        tabOrder.push_back(&menu.onlineButton);
        for(auto* expected : tabOrder) {
            menu.handleInput(tab);
            menuRequire(menu.windowWidget.pActiveChildWidget==expected,"Home Tab order reaches a hidden destination or disagrees with screen order");
            menuRequire(expected->keyboardFocusVisible,"Keyboard navigation lost its visible focus");
        }
        menuCapture(menu,"home-keyboard");
        SDL_Event motion{}; motion.type=SDL_MOUSEMOTION; motion.motion.x=2; motion.motion.y=2;
        menu.handleInput(motion);
        menuRequire(!menu.campaignButton.keyboardFocusVisible,"Pointer movement left Campaign highlighted");
        menuRequire(!menu.campaignButton.bHover,"Pointer outside menu left Campaign hovered");
        menu.campaignButton.handleMouseMovement(5,5,false);
        menuRequire(menu.campaignButton.bHover,"Campaign no longer responds to hover");
        menu.campaignButton.handleMouseMovement(-1,-1,false);
        menuRequire(!menu.campaignButton.bHover,"Campaign hover stuck after pointer left");
        menuCapture(menu,"home-pointer");
#if defined(DUNECITY_DESKTOP_UPDATER)
        auto& updater = DesktopUpdater::instance();
        menu.bFirstLaunchPromptChecked = true;
        updater.manifest_.version = "9.0.0";
#if defined(__linux__)
        // Linux installs updates in-game only into a user-owned AppImage
        // ($APPIMAGE), and this build tree is not one. First check it as a
        // DEB/RPM install sees it, then stand in for an AppImage.
        struct AppImageStandIn {
            const char* old = getenv("APPIMAGE");
            const bool had = old != nullptr;
            const std::string previous = old ? old : "";
            const std::filesystem::path image = std::filesystem::absolute(
                std::filesystem::path(getConfigFilepath()).parent_path() / "menu-probe-update.AppImage");
            ~AppImageStandIn() {
                if (had) setenv("APPIMAGE", previous.c_str(), 1); else unsetenv("APPIMAGE");
                std::error_code ignored; std::filesystem::remove(image, ignored);
            }
        } appImage;
        unsetenv("APPIMAGE");
        MainMenu::updatePromptOfferedThisLaunch = false;
        updater.state_ = DesktopUpdater::State::Available;
        menu.update(); menu.update();
        menuRequire(!updater.supported() && menu.updateButton.getText()=="Update available",
            "A non-AppImage Linux install lost its update notice");
        menuRequire(!menu.pChildWindow && !menu.updatePromptOpen,
            "A non-AppImage Linux install opened an unsolicited update dialog");
        menu.onUpdate();
        menuRequire(dynamic_cast<MsgBox*>(menu.pChildWindow) && !menu.updatePromptOpen,
            "The update button no longer explains manual updates outside an AppImage");
        menu.closeChildWindow();
        menu.processChildWindowOpenCloses();
        std::ofstream(appImage.image) << "menu probe AppImage stand-in\n";
        setenv("APPIMAGE", appImage.image.c_str(), 1);
        menuRequire(updater.supported(), "A user-owned AppImage cannot install updates");
#endif
        MainMenu::updatePromptOfferedThisLaunch = false;
        updater.state_ = DesktopUpdater::State::Current;
        menu.update();
        menuRequire(!menu.pChildWindow && !menu.updatePromptOpen, "Up-to-date launch opened an update dialog");
        // An available update introduces itself; no visit to the update button.
        updater.state_ = DesktopUpdater::State::Available;
        menu.update();
        menuRequire(menu.updateButton.getText()=="Update available", "Update notice missing");
        auto* question = dynamic_cast<QstBox*>(menu.pChildWindow);
        menuRequire(question && menu.updatePromptOpen, "Update confirmation did not appear on its own");
        menuCapture(menu,"update-confirmation");
        question->onButton(QSTBOX_BUTTON2);
        menu.processChildWindowOpenCloses();
        menuRequire(!menu.updatePromptOpen && !updater.busy()
            && updater.state()==DesktopUpdater::State::Available, "Later started an installation");
        menu.update(); menu.update();
        menuRequire(!menu.pChildWindow, "Automatic update prompt returned after Later");
        {
            // A mod reinitialize builds a new main menu; "Later" still holds,
            // and the update button must still reach the confirmation.
            MainMenu recreated;
            recreated.bFirstLaunchPromptChecked = true;
            recreated.update(); recreated.update();
            menuRequire(!recreated.pChildWindow && !recreated.updatePromptOpen,
                "Later did not survive a recreated main menu");
            recreated.onUpdate();
            auto* manual = dynamic_cast<QstBox*>(recreated.pChildWindow);
            menuRequire(manual && recreated.updatePromptOpen, "Update button no longer reopens the confirmation");
            manual->onButton(QSTBOX_BUTTON2);
            recreated.processChildWindowOpenCloses();
            menuRequire(!recreated.updatePromptOpen && !updater.busy()
                && updater.state()==DesktopUpdater::State::Available, "Manual Later started an installation");
        }
        {
            // Availability arriving while another dialog is open waits for it
            // instead of closing it.
            MainMenu deferred;
            deferred.bFirstLaunchPromptChecked = true;
            MainMenu::updatePromptOfferedThisLaunch = false;
            updater.state_ = DesktopUpdater::State::Checking;
            deferred.openWindow(MsgBox::create("Busy"));
            deferred.update();
            updater.state_ = DesktopUpdater::State::Available;
            deferred.update();
            menuRequire(dynamic_cast<MsgBox*>(deferred.pChildWindow) && !deferred.updatePromptOpen
                && deferred.queuedChildWindows.empty(), "Update prompt displaced an open dialog");
            deferred.closeChildWindow();
            deferred.processChildWindowOpenCloses();
            deferred.update();
            auto* deferredPrompt = dynamic_cast<QstBox*>(deferred.pChildWindow);
            menuRequire(deferredPrompt && deferred.updatePromptOpen, "Deferred update prompt never appeared");
            deferredPrompt->onButton(QSTBOX_BUTTON2);
            deferred.processChildWindowOpenCloses();
            menuRequire(!updater.busy() && updater.state()==DesktopUpdater::State::Available,
                "Deferred prompt installed without confirmation");
        }
        updater.state_ = DesktopUpdater::State::Installing;
        auto* active = menu.windowWidget.pActiveChildWidget;
        menu.handleInput(tab);
        menuRequire(menu.windowWidget.pActiveChildWidget == active, "Installation allowed game-entry navigation");
        updater.state_ = DesktopUpdater::State::Current;
#endif

    }
    {
        HouseChoiceMenu menu;
        menuRequire(HouseChoiceMenu::isOnline(), "Campaign entry must default to online");
        menuRequire(menu.hostCoopButton.getText() == _("Start Campaign"), "Campaign offers a lobby instead of direct launch");
        menuRequire(HouseChoiceMenu::isPublicGame(), "Campaign should default to public");
        menuRequire(menu.visibilityDropDown.isVisible() && menu.partnerSelector.aiBox.isEnabled(),
                    "Direct online campaign lost visibility or AI partner selection");
        menuCapture(menu,"campaign-default");
        menu.connectionDropDown.setSelectedItem(0);
        menuRequire(!HouseChoiceMenu::isOnline(), "Campaign cannot be switched offline");
        menuRequire(!menu.visibilityDropDown.isEnabled() && !menu.visibilityDropDown.isVisible() && menu.partnerSelector.aiBox.isEnabled(),
                    "Offline campaign controls did not update");
        menu.onHouseButton(1);
        menuRequire(!menu.isQuiting(),"Selecting a house starts the game");
        HouseChoiceMenu::s_startLevel = 7;
        HouseChoiceMenu::s_singleMission = false;
        menu.populateLevels();
        menuRequire(menu.startLevelDropDown.getNumEntries()==9,"Campaign level range wrong");
        menuCapture(menu,"campaign-offline");
        HouseChoiceMenu::s_currentGameOptions.fogOfWar = !effectiveGameOptions.fogOfWar;
    }
    {
        HouseChoiceMenu menu(true,true,true);
        menuRequire(HouseChoiceMenu::getStartLevel()==7,"Retry lost campaign level");
        menuRequire(HouseChoiceMenu::getGameOptions().fogOfWar != effectiveGameOptions.fogOfWar,"Retry lost game rules");
        menuRequire(HouseChoiceMenu::isOnline() && menu.hostCoopButton.getText() == _("Create Lobby"),
                    "Explicit online campaign entry must retain its lobby");
        menuRequire(!menu.partnerSelector.aiBox.isEnabled() && !menu.partnerSelector.difficultyBox.isEnabled()
                    && !menu.partnerSelector.roleBox.isEnabled(),"Online campaign AI selector should defer to lobby");
        menuCapture(menu,"campaign-online");
        HouseChoiceMenu::s_singleMission = true;
        menu.populateLevels();
        menuRequire(menu.startLevelDropDown.getNumEntries()==22,"Single mission range wrong");
    }
    // Nightly runs this self-contained matrix in its own viewport shards.
    // With no selector, retain the original complete serial navigation path.
    if(!std::getenv("MENU_NAVIGATION_ONLY")) verifyTornieFamilyMenus();
    CustomPlaySetup setup;
    auto files = getFileNamesList(getDuneLegacyDataDir()+"/maps/multiplayer/","ini",true);
    auto dir = getDuneLegacyDataDir()+"/maps/multiplayer/";
    if(files.empty()) { dir = getDuneLegacyDataDir()+"/data/maps/multiplayer/"; files=getFileNamesList(dir,"ini",true); }
    menuRequire(!files.empty(),"No bundled custom maps");
    for(const auto& file : files) setup.maps.push_back(dir+file);
    setup.mods = ModManager::instance().listModChoices();
    for(size_t i=0;i<setup.mods.size();++i) if(setup.mods[i].name=="vanilla") setup.mod=i;
    setup.rules = effectiveGameOptions;
    for(bool online : {false, true}) {
        auto mapSetup = setup;
        mapSetup.online = online;
        CustomGameMenu browser(false, false, &mapSetup);
        menuRequire(browser.nextButton.getText() == _("Next"), "Map chooser still labels Next as Players");
        menuRequire(browser.mapList.getNumEntries() > 10, "Original scrolling map browser is missing");
        menuRequire(browser.getSelectedMapPath() == setup.maps[setup.map], "Map browser lost selected map");
        menuRequire(browser.mainVBox.getMinimumSize().x <= browser.mainVBox.getSize().x, "Map browser controls exceed menu width");
        menuRequire(browser.mainVBox.getMinimumSize().y <= browser.mainVBox.getSize().y, "Map browser controls exceed menu height");
        menuRequire(browser.allowJoinAfterStartCheckbox.isChecked(),"Late join must be enabled by default");
        menuRequire(browser.allowJoinAfterStartCheckbox.isVisible()==online,"Late join setting is shown for an offline game");
        menuCapture(browser, online ? "map-browser-online" : "map-browser-offline");
        browser.allowJoinAfterStartCheckbox.setChecked(false);
        browser.onNext();
        menuRequire(browser.retVal == MENU_SETUP_PLAYERS, "Map selection did not proceed to players");
        menuRequire(!mapSetup.allowJoinAfterStart,"Late join opt-out was lost");
        menuRequire(mapSetup.online == online && mapSetup.map == setup.map, "Map browser changed mode or map");
    }
    {
        CustomGameMenu browser(false,false,&setup);
        menuRequire(browser.mapModFilter.getNumEntries()==4 && browser.mapModFilter.getEntry(1)=="Vanilla","Map type choices retain legacy labels");
        browser.mapModFilter.setSelectedItem(1);browser.mapSizeFilter.setSelectedItem(4);browser.rebuildMapList();
        menuRequire(browser.mapList.getNumEntries()>0,"Old untagged large maps disappeared from Vanilla filter");
        menuCapture(browser,"vanilla-large-maps");
        browser.mapModFilter.setSelectedItem(0);browser.mapSizeFilter.setSelectedItem(0);
        // Revision suffixes and combined filters on rows the chooser did not scan itself.
        browser.mapEntries.clear();browser.visibleMaps.clear();
        CustomGameMenu::MapEntry city;city.path=setup.maps.front();city.metadata.name="Alkozeltser 4 Cities";
        city.metadata.mod="dunecity";city.metadata.width=city.metadata.height=256;city.metadata.players=6;city.metadata.version=3;
        CustomGameMenu::MapEntry legacy;legacy.path=setup.maps.back();legacy.metadata.name="Small dunes";
        legacy.metadata.mod="vanilla";legacy.metadata.width=legacy.metadata.height=64;legacy.metadata.players=2;legacy.metadata.version=1;
        browser.mapEntries={city,legacy};browser.rebuildMapList();
        menuRequire(browser.mapList.getNumEntries()==2,"Map rows were not listed");
        menuRequire(browser.mapList.getEntry(0)=="Alkozeltser 4 Cities v3","Map name is missing its revision suffix");
        menuRequire(browser.mapList.getEntry(1)=="Small dunes v1","Map name is missing revision one");
        menuRequire(browser.mapPropertyVersion.getText()=="3","Map revision metadata missing");
        browser.mapModFilter.setSelectedItem(3);browser.mapSizeFilter.setSelectedItem(4);browser.mapPlayersFilter.setSelectedItem(6);browser.rebuildMapList();
        menuRequire(browser.mapList.getNumEntries()==1,"Combined map filters dropped a matching map");
        menuCapture(browser,"map-filters");
        browser.mapPlayersFilter.setSelectedItem(2);browser.rebuildMapList();
        menuRequire(browser.mapList.getNumEntries()==0&&!browser.nextButton.isEnabled(),"Empty filter result can start a stale map");
    }
    {
        // "All Maps" reads four directories, so one map can arrive from several
        // of them: a multiplayer map received and installed into the user profile, an
        // editor save of a bundled map, or a metadata-annotated copy left
        // beside its original. Those copies shared one display name and were
        // listed once each. Real files, real chooser, real INI parsing.
        namespace fs = std::filesystem;
        menuRequire(std::getenv("DUNECITY_USERDIR") != nullptr,"Duplicate map test needs an isolated profile");
        const auto userMaps = fs::path(std::getenv("DUNECITY_USERDIR"))/"maps/multiplayer";
        fs::create_directories(userMaps);
        const std::string original = readCompleteFile(dir + "6P - 256x256 - Alkozeltser 4.ini");
        const auto basicEnd = original.find('\n', original.find("[BASIC]"));
        menuRequire(basicEnd != std::string::npos,"Duplicate map fixture lost its [BASIC] section");
        auto named=[&](const std::string& keys) {
            return original.substr(0,basicEnd+1) + "Name=Menu probe duplicate\n" + keys + original.substr(basicEnd+1);
        };
        std::string distinct = named("");
        const auto row = distinct.find("\n000=");
        menuRequire(row != std::string::npos,"Duplicate map fixture lost its terrain rows");
        distinct[row+5] = distinct[row+5]=='~' ? '%' : '~';   // one changed tile: a different map
        const std::vector<std::pair<std::string,std::string>> fixtures = {
            {"menu-probe-a-copy.ini", named("")},                     // plain copy, scanned first
            {"menu-probe-b-annotated.ini", named("MapVersion=4\n")},  // same map, annotated beside it
            {"menu-probe-c-distinct.ini", distinct},                  // same name, other content
            {"6P - 256x256 - Alkozeltser 4.ini", original},           // user copy of an installed map
        };
        struct Cleanup {
            fs::path directory; std::vector<std::string> files;
            ~Cleanup(){ std::error_code e; for(const auto& f:files) fs::remove(directory/f,e); }
        } cleanup{userMaps,{}};
        for(const auto& fixture : fixtures) {
            std::ofstream out((userMaps/fixture.first).string(), std::ios::binary);
            out.write(fixture.second.data(), static_cast<std::streamsize>(fixture.second.size()));
            out.close();
            cleanup.files.push_back(fixture.first);
        }
        CustomGameMenu browser(false,false,&setup);
        browser.onMapTypeChange(4);
        int copies=0, mergedVersion=-1; std::string keptPath; bool distinctListed=false;
        for(size_t index : browser.visibleMaps) {
            const auto& entry=browser.mapEntries[index];
            if(entry.metadata.name!="Menu probe duplicate") continue;
            ++copies;
            if(fs::path(entry.path).filename()=="menu-probe-c-distinct.ini") distinctListed=true;
            else { keptPath=entry.path; mergedVersion=entry.metadata.version; }
        }
        menuRequire(copies==2,"Equivalent map copies are still listed once per file");
        menuRequire(fs::path(keptPath).filename()=="menu-probe-a-copy.ini",
                    "Deduplication did not keep the copy the catalogue scanned first");
        menuRequire(mergedVersion==4,"The surviving copy lost the newest revision of its group");
        menuRequire(distinctListed,"A different map sharing a name was hidden as a duplicate");
        int installedCopies=0; std::string installedPath;
        for(size_t index : browser.visibleMaps)
            if(browser.mapEntries[index].metadata.name=="6P - 256x256 - Alkozeltser 4")
                { ++installedCopies; installedPath=browser.mapEntries[index].path; }
        menuRequire(installedCopies==1,"A user-profile copy of an installed map is listed twice");
        menuRequire(installedPath==dir+"6P - 256x256 - Alkozeltser 4.ini",
                    "Deduplication moved an installed map to its user-profile copy");
        menuCapture(browser,"duplicate-map-copies");
    }
    {
        const auto file=setup.maps.front();
        ModManager::instance().setActiveMod("vanilla");
        GameInitSettings hosted(getBasename(file,true),readCompleteFile(file),"Hosted map test",false,setup.rules);
        // An approved-mod online host pins its map for the game setup and uploads nothing.
        WorkshopGameContent::pin(hosted,true);
        menuRequire(!hosted.getMapRevisionHash().empty(),"Approved hosted map was not captured");
        menuRequire(!std::filesystem::exists(Workshop::store().root()/"outbox"),"Hosting recreated the retired sharing queue");
        auto r=Workshop::store().get(hosted.getMapRevisionHash());
        auto installed=Workshop::installMap(r);
        menuRequire(std::filesystem::path(installed).stem().string()==r.name,"Downloaded map name gained a version suffix");
        INIFile pointer(installed+".workshop.ini");
        menuRequire(pointer.getIntValue("Workshop","Version",0)==static_cast<int>(r.version),"Downloaded map revision is not metadata");
        menuRequire(pointer.getStringValue("Workshop","Mod","")=="vanilla","Downloaded map has no mod flag");
    }
    {
        // The mod the player picks is what the game starts with. Choosing a map - a local
        // one or a downloaded one authored with another mod - never changes that choice,
        // and the choice survives Next, reopening the setup and the next launch.
        auto& mods = ModManager::instance();
        const auto rememberedBefore = settings.general.customGameMod;
        menuRequire(mods.setActiveMod("vanilla"),"Cannot start the mod choice fixture on vanilla");
        auto modSetup = setup;
        modSetup.players = ChangeEventList{};
        {
            CustomGameMenu browser(false,false,&modSetup);
            int city=-1;
            for(size_t i=0;i<browser.availableMods.size();++i)
                if(browser.availableMods[i].name=="dunecity") city=static_cast<int>(i);
            menuRequire(city>=0,"Dune City is not offered in the custom game mod picker");
            browser.modDropDown.setSelectedItem(city,true);
            menuRequire(mods.getActiveModName()=="dunecity" && mods.isCityModeActive(),
                        "Picking Dune City did not activate the city content");
            menuRequire(settings.general.customGameMod=="dunecity","Mod choice was not remembered");
            browser.onMapListSelectionChange(true);
            menuRequire(mods.getActiveModName()=="dunecity","Selecting a Vanilla map reset the chosen mod");
            // Using the already selected mod also records it, even without a dropdown change.
            settings.general.customGameMod.clear();
            browser.onNext();
            menuRequire(settings.general.customGameMod=="dunecity","Next did not remember the mod being used");
            menuRequire(browser.retVal==MENU_SETUP_PLAYERS,"Mod choice fixture did not reach player setup");
            menuRequire(modSetup.mods[modSetup.mod].name=="dunecity","Player setup received a different mod than the one chosen");
            menuRequire(mods.getActiveModName()=="dunecity" && mods.isCityModeActive(),"Next left the chosen mod");
        }
        // The received fixture: the same map bytes, authored and pinned under Vanilla.
        Workshop::Revision authored;
        std::string downloaded;
        {
            menuRequire(mods.setActiveMod("vanilla"),"Cannot author the Vanilla map fixture");
            GameInitSettings hosted(getBasename(setup.maps.front(),true),readCompleteFile(setup.maps.front()),
                                    "Mod choice fixture",false,setup.rules);
            WorkshopGameContent::pin(hosted);
            authored = Workshop::store().get(hosted.getMapRevisionHash());
            downloaded = Workshop::installMap(authored);
            menuRequire(existsFile(downloaded+".workshop.ini") && !authored.modHash.empty(),
                        "Downloaded map fixture has no pinned mod");
            menuRequire(mods.setActiveMod("dunecity"),"Cannot reselect Dune City");
        }
        for(const auto& file : {setup.maps.front(), downloaded}) {
            GameInitSettings started(getBasename(file,true),readCompleteFile(file),false,setup.rules);
            menuRequire(!WorkshopGameContent::applyMapRevisionForSelectedMod(file,started),
                        "A map authored with Vanilla overruled the chosen mod");
            menuRequire(mods.getActiveModName()=="dunecity","Preparing the map switched the active mod");
            WorkshopGameContent::pin(started);
            menuRequire(started.getModName()=="dunecity","The started game did not keep the chosen mod");
            menuRequire(!started.getMapRevisionHash().empty() && started.getMapRevisionHash()!=authored.hash,
                        "The same map bytes under another mod did not become a new revision");
            menuRequire(Workshop::store().get(started.getMapRevisionHash()).modHash==Workshop::saveMod("dunecity").hash,
                        "The captured map revision is not tied to the chosen mod");
            menuRequire(Workshop::store().get(authored.hash).modHash==authored.modHash,
                        "Capturing a variant changed the authored revision");
            WorkshopGameContent::resolveMod(started);
            menuRequire(mods.getActiveModName()=="dunecity","Resolving the started game's content left Dune City");
        }
        {
            // Back and a reopened setup keep the choice; so does the saved configuration.
            auto reopened = setup;
            reopened.mods = mods.listModChoices();
            for(size_t i=0;i<reopened.mods.size();++i)
                if(reopened.mods[i].matchesSelectionName(settings.general.customGameMod)) reopened.mod=static_cast<int>(i);
            CustomGameMenu browser(false,false,&reopened);
            const auto index=browser.modDropDown.getSelectedIndex();
            menuRequire(index>=0 && browser.availableMods[index].name=="dunecity","Reopening custom setup lost the chosen mod");
            INIFile config(getConfigFilepath());
            menuRequire(config.getStringValue("General","Custom Game Mod","")=="dunecity",
                        "The custom game mod choice was not saved for the next launch");
        }
        // A mod activated automatically - by a save, a join or a campaign - is not a choice.
        menuRequire(mods.setActiveMod("vanilla"),"Cannot restore the vanilla fixture");
        menuRequire(settings.general.customGameMod=="dunecity","Automatic mod activation overwrote the remembered choice");
        // Reproduce the live Vanilla game carrying cached DuneCity turret rules.
        settings.general.customGameMod="vanilla";
        effectiveGameOptions.rocketTurretsNeedPower=true;
        const auto vanillaRules=initialCustomGameRules();
        menuRequire(!vanillaRules.rocketTurretsNeedPower && !effectiveGameOptions.rocketTurretsNeedPower,
                    "A new Vanilla game inherited stale powered-turret rules");
        auto rulesSetup=setup;
        rulesSetup.rules=vanillaRules;
        for(size_t i=0;i<rulesSetup.mods.size();++i)
            if(rulesSetup.mods[i].name=="vanilla")rulesSetup.mod=static_cast<int>(i);
        {
            CustomGameMenu browser(false,false,&rulesSetup);
            browser.onNext();
            menuRequire(!rulesSetup.rules.rocketTurretsNeedPower,"Next restored stale turret rules");
        }
        // An explicit override belongs to this setup and survives Back/Next.
        rulesSetup.rules.rocketTurretsNeedPower=true;
        {
            CustomGameMenu browser(false,false,&rulesSetup);
            browser.onNext();
            menuRequire(rulesSetup.rules.rocketTurretsNeedPower,"Back/Next erased an explicit turret-rule override");
        }
        settings.general.customGameMod = rememberedBefore;
    }
    {
        // Carryall drops are a Dune City default, and only a Dune City default. Everything here
        // reads the real resolution chain: the mod's own GameOptions.ini, the player's per-mod
        // overrides in the configuration file, and the global section vanilla uses.
        ModManager& mods = ModManager::instance();
        const auto savedBase = settings.gameOptions;
        const auto savedEffective = effectiveGameOptions;
        const auto savedRules = setup.rules;
        const std::string activeBefore = mods.getActiveModName();

        auto rulesFor = [&](const char* mod) {
            menuRequire(mods.setActiveMod(mod), "Cannot activate the carryall-default fixture mod");
            effectiveGameOptions = mods.loadEffectiveGameOptions(settings.gameOptions);
            return effectiveGameOptions;
        };

        // A fresh profile has no per-mod overrides, so each mod's own file decides.
        menuRequire(rulesFor("dunecity").manualCarryallDrops,
                    "A fresh Dune City game does not enable carryall drops");
        menuRequire(!rulesFor("vanilla").manualCarryallDrops,
                    "Vanilla inherited the Dune City carryall default");
        if(mods.getModInfo("Dune2R").name == "Dune2R") {
            menuRequire(!rulesFor("Dune2R").manualCarryallDrops,
                        "Dune2R inherited the Dune City carryall default");
        }
        menuRequire(!settings.gameOptions.manualCarryallDrops,
                    "Reading the effective rules changed the global defaults");

        // An explicit choice for this mod sits on top of the mod's file and is never reseeded away.
        {
            menuRequire(mods.setActiveMod("dunecity"), "Cannot activate Dune City");
            INIFile config(getConfigFilepath());
            config.setBoolValue(userGameOptionsSection(), "Manual Carryall Drops", false);
            menuRequire(config.saveChangesTo(getConfigFilepath()), "Could not store an explicit choice");
            effectiveGameOptions = mods.loadEffectiveGameOptions(settings.gameOptions);
            menuRequire(!effectiveGameOptions.manualCarryallDrops,
                        "An explicit Dune City 'off' was overridden by the mod default");
        }

        // Saving defaults while a mod is active must not export that mod's rules to vanilla.
        {
            menuRequire(mods.setActiveMod("dunecity"), "Cannot activate Dune City");
            effectiveGameOptions = mods.loadEffectiveGameOptions(settings.gameOptions);
            auto chosen = effectiveGameOptions;
            chosen.manualCarryallDrops = true;
            chosen.sandwormsRespawn = !chosen.sandwormsRespawn;  // A second, unrelated change.
            saveGameOptionsAsDefaults(chosen);
            menuRequire(effectiveGameOptions.manualCarryallDrops
                        && effectiveGameOptions.sandwormsRespawn == chosen.sandwormsRespawn,
                        "Saving Dune City defaults did not take effect for Dune City");
            menuRequire(!settings.gameOptions.manualCarryallDrops,
                        "Saving Dune City defaults rewrote the global game options in memory");
            INIFile config(getConfigFilepath());
            menuRequire(!config.getBoolValue("Game Options", "Manual Carryall Drops", false),
                        "Saving Dune City defaults wrote the carryall default into the global section");
            menuRequire(config.getBoolValue(userGameOptionsSection(), "Manual Carryall Drops", false),
                        "The Dune City choice was not stored in its own section");
            menuRequire(!rulesFor("vanilla").manualCarryallDrops,
                        "A Dune City options save leaked into Vanilla play");
        }

        // Vanilla still owns the global section.
        {
            menuRequire(mods.setActiveMod("vanilla"), "Cannot activate vanilla");
            menuRequire(userGameOptionsSection().empty(), "Vanilla gained a per-mod section");
            auto chosen = mods.loadEffectiveGameOptions(settings.gameOptions);
            chosen.manualCarryallDrops = true;
            saveGameOptionsAsDefaults(chosen);
            menuRequire(settings.gameOptions.manualCarryallDrops,
                        "A Vanilla options save no longer updates the global defaults");
            INIFile config(getConfigFilepath());
            menuRequire(config.getBoolValue("Game Options", "Manual Carryall Drops", false),
                        "A Vanilla options save no longer writes the global section");
        }

        // Nothing above touched an existing setup's match rules.
        menuRequire(setup.rules == savedRules, "Option default checks rewrote the saved match rules");
        SDL_Log("MENU_PROBE_CARRYALL_DEFAULTS: dunecity=1 vanilla=0 explicit_off=1 no_leak=1");

        // Put the profile back the way the rest of the probe expects it: the global section and
        // the in-memory defaults restored, and the Dune City section left agreeing with the mod.
        menuRequire(mods.setActiveMod("vanilla"), "Cannot activate vanilla");
        saveGameOptionsAsDefaults(savedBase);
        {
            INIFile config(getConfigFilepath());
            config.setBoolValue("Game Options dunecity", "Manual Carryall Drops", true);
            menuRequire(config.saveChangesTo(getConfigFilepath()), "Could not restore the profile");
        }
        settings.gameOptions = savedBase;
        menuRequire(mods.setActiveMod(activeBefore), "Cannot restore the probe's active mod");
        effectiveGameOptions = savedEffective;
        setup.rules = savedRules;
    }
    const auto map = setup.maps.front();
    GameInitSettings init(getBasename(map,true),readCompleteFile(map),false,setup.rules);
    {
        // This shipped map has Player1, Player2, Player3 and Player5. The
        // fourth visible row still needs a real team before a match starts.
        const auto sparse = dir + "4P - 128x128 - Ergsun-Odenkirk.ini";
        auto sparseSetup = setup;
        sparseSetup.online = true;
        sparseSetup.sharedHouse = true;
        sparseSetup.players = ChangeEventList{};
        GameInitSettings sparseInit(getBasename(sparse,true),readCompleteFile(sparse),true,setup.rules);
        CustomGamePlayers menu(sparseInit,true,false,&sparseSetup);
        menuRequire(menu.numHouses == 4,"Sparse four-player map fixture changed");
        for(int slot=0;slot<menu.numHouses;++slot)
            menuRequire(menu.houseInfo[slot].teamDropDown.getSelectedEntryIntData()==slot+1,
                "Sparse PlayerN sections left an unassigned team that becomes 255 in a checkpoint");
        menuCapture(menu,"custom-sparse-teams");
    }
    {
        GameInitSettings coop(HOUSE_ATREIDES, setup.rules, 1);
        coop.enableCoop(true, "Keyboard co-op");
        auto scenario = pFileManager->openCampaignFile(coop.getFilename());
        std::string scenarioData(static_cast<size_t>(SDL_RWsize(scenario.get())), '\0');
        SDL_RWread(scenario.get(), scenarioData.data(), 1, scenarioData.size());
        coop.setScenarioData(scenarioData);
        {
            CrossplayMenu direct(coop, true, {}, true, true);
            menuRequire(direct.startImmediately && direct.allowLateJoin, "Direct campaign lost autostart or late joining");
            CrossplayMenu online(coop, true);
            menuRequire(!online.startImmediately, "Online Create Game bypasses the pregame lobby");
        }
        {
            GameInitSettings withPartner = coop;
            GameInitSettings::HouseInfo house(HOUSE_ATREIDES, 1);
            house.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
            house.addPlayerInfo({"AI partner", "qBotSupportHard"});
            withPartner.addHouseInfo(house);
            CustomGamePlayers direct(withPartner, true, false, nullptr, nullptr, true);
            menuRequire(direct.automaticStartPending && direct.startImmediately,
                        "Direct campaign waits for a second Start click");
            menuRequire(direct.launchTitle.getParent() == &direct.launchWidget,
                        "Direct campaign displays the editable lobby");
            direct.addAllPlayersToGameInitSettings();
            bool partnerKept = false;
            for(const auto& h : direct.gameInitSettings.getHouseInfoList())
                for(const auto& p : h.playerInfoList) partnerKept |= p.playerClass == "qBotSupportHard";
            menuRequire(partnerKept, "Direct online campaign discarded the chosen AI partner");
            menuCapture(direct, "campaign-auto-start");
        }
        CustomGamePlayers menu(coop,true);
        menuRequire(!menu.automaticStartPending, "Pregame lobby starts without the host clicking Start");
        SDL_Event tab{}; tab.type=SDL_KEYDOWN; tab.key.keysym.sym=SDLK_TAB;
        // The host can start alone, with the second controller still open for a later join.
        menu.update();
        menuRequire(menu.nextButton.isEnabled(), "Campaign requires a partner before starting");
        menu.addAllPlayersToGameInitSettings();
        for(const auto& house : menu.gameInitSettings.getHouseInfoList()) {
            if(house.houseID == HOUSE_ATREIDES)
                menuRequire(house.playerInfoList.size() == 1, "Solo campaign added a phantom partner");
        }
        menuCapture(menu,"campaign-solo-lobby");
        menu.setPlayer2Slot("Keyboard partner",1);
        menu.update();
        bool reachedStart=false;
        for(int i=0;i<40;++i) { menu.handleInput(tab); if(menu.nextButton.isActive()) { SDL_Log("MENU_PROBE: campaign Start reached after %d Tabs",i+1); reachedStart=true; break; } }
        menuRequire(reachedStart,"Campaign lobby keyboard focus cannot reach Start after a partner joins");
        menuCapture(menu,"campaign-lobby");
    }
    ChangeEventList original;
    {
        CustomGamePlayers menu(init,true,false,&setup);
        original=menu.getChangeEventList();
        menuRequire(menu.numHouses>=2,"Fixture needs two houses");
        menu.update();
        menuRequire(menu.mainVBox.getMinimumSize().x<=menu.mainVBox.getSize().x,"Custom controls exceed menu width");
        menuCapture(menu,"custom-offline");
        menu.onCancel();
        menuRequire(menu.retVal == MENU_SETUP_MAP,"Back did not return to map browser");
        menuRequire(!setup.players.changeEventList.empty(),"Custom setup lost roster");
    }
    {
        // Tech level: the setup offers the map's own level and 1-9; a pick becomes a match rule
        // that the rebuilt screen, the started game's settings and a joined client all show.
        auto techSetup = setup;
        menuRequire(techSetup.rules.startTechLevel == 0, "A new custom game does not start at the map's tech level");
        int mapLevel = 0;
        {
            CustomGamePlayers menu(init,true,false,&techSetup);
            mapLevel = menu.mapTechLevel;
            menuRequire(mapLevel == INIMapLoader::authoredTechLevel(INIFile(map)), "Custom setup read another tech level than the map's");
            menuRequire(menu.setupTechLevel.getNumEntries() == 10 && menu.setupTechLevel.getSelectedEntryIntData() == 0
                        && menu.setupTechLevel.getEntry(0) == _("Map") + " (" + std::to_string(mapLevel) + ")",
                        "Custom setup does not offer the map's tech level and 1-9");
            const int other = mapLevel == 5 ? 4 : 5;
            menu.setupTechLevel.setSelectedItem(other, true);
            menuRequire(techSetup.rules.startTechLevel == other && menu.retVal == MENU_SETUP_CHANGED,
                        "Picking a tech level did not rebuild the custom setup with it");
        }
        const int chosen = techSetup.rules.startTechLevel;
        GameInitSettings techInit(getBasename(map,true),readCompleteFile(map),false,techSetup.rules);
        {
            CustomGamePlayers menu(techInit,true,false,&techSetup);
            menu.update();
            menuRequire(menu.setupTechLevel.getSelectedEntryIntData() == chosen, "The rebuilt custom setup lost the chosen tech level");
            menuRequire(menu.mainVBox.getMinimumSize().x<=menu.mainVBox.getSize().x
                        && menu.mainVBox.getMinimumSize().y<=menu.mainVBox.getSize().y, "The tech level selector does not fit the custom setup");
            menuCapture(menu,"custom-tech-level");
        }
        {
            auto clientSetup = techSetup;
            clientSetup.players = ChangeEventList{};
            CustomGamePlayers menu(techInit,false,false,&clientSetup);
            menuRequire(menu.setupTechLevel.getNumEntries() == 0 && menu.mapPropertyTech.getText() == std::to_string(chosen),
                        "A client cannot see, or can change, the host's tech level");
        }
        OMemoryStream wire; wire.open(); techInit.save(wire);
        IMemoryStream received(wire.getData(), wire.getDataLength());
        menuRequire(GameInitSettings(received).getGameOptions().startTechLevel == chosen, "The chosen tech level is not sent with the match settings");
        // Remembering rules as defaults never keeps one match's tech level.
        const auto before = settings.gameOptions;
        auto remembered = effectiveGameOptions;
        remembered.startTechLevel = chosen;
        saveGameOptionsAsDefaults(remembered);
        menuRequire(settings.gameOptions.startTechLevel == 0
                    && ModManager::instance().loadEffectiveGameOptions(settings.gameOptions).startTechLevel == 0,
                    "A custom game's tech level became a saved default");
        settings.gameOptions = before;
    }
    {
        auto roundTrip = setup;
        CustomGameMenu browser(false, false, &roundTrip);
        browser.onNext();
        menuRequire(roundTrip.players.changeEventList.size() == original.changeEventList.size(), "Returning through map browser lost the roster");
        menuRequire(roundTrip.map == setup.map, "Returning through map browser changed map");
    }
    setup.online=true;
    {
        CustomGamePlayers menu(init,true,false,&setup);
        auto restored=menu.getChangeEventList();
        menuRequire(restored.changeEventList.size()==original.changeEventList.size(),"Roster shape changed across online toggle");
        auto restoredEvent=restored.changeEventList.begin();
        for(const auto& a : original.changeEventList) {
            const auto& b=*restoredEvent++;
            menuRequire(a.eventType==b.eventType && a.slot==b.slot && a.newValue==b.newValue && a.newStringValue==b.newStringValue,"Online toggle changed player choices");
        }
        menu.update();
        menuCapture(menu,"custom-online");
        menu.onNext();
        menuRequire(menu.retVal==MENU_SETUP_HOST,"Create Lobby did not return prepared setup");
    }
    {
        setup.sharedHouse=true;
        setup.players=ChangeEventList{};
        GameInitSettings sharedInit(getBasename(map,true),readCompleteFile(map),true,setup.rules);
        CustomGamePlayers menu(sharedInit,true,false,&setup);
        menuRequire(menu.mainVBox.getMinimumSize().x<=menu.mainVBox.getSize().x,"Shared house controls exceed menu width");
        menu.update(); menuCapture(menu,"custom-shared");
    }
    {
        // AI support: one checkbox seats a Builder QuantBot in the player's house; off empties it.
        auto supportSetup=setup;
        supportSetup.online=false;
        supportSetup.sharedHouse=false;
        supportSetup.aiSupport=true;
        supportSetup.players=ChangeEventList{};
        GameInitSettings supportInit(getBasename(map,true),readCompleteFile(map),supportSetup.multiplePlayersPerHouse(),supportSetup.rules);
        CustomGamePlayers menu(supportInit,true,false,&supportSetup);
        const int partner=menu.localPartnerSlot();
        menuRequire(partner>=0 && menu.getSeatPlayer(partner)==PlayerFactory::getIndexByPlayerClass("qBotSupportMedium"),
                    "AI support did not seat a Builder QuantBot beside the player");
        menuRequire(menu.setupAISupport.isChecked() && menu.mainVBox.getMinimumSize().x<=menu.mainVBox.getSize().x,
                    "AI support control missing or too wide");
        menu.update(); menuCapture(menu,"custom-ai-support");
        menu.setupAISupport.handleMouseLeft(1,1,true);
        menu.setupAISupport.handleMouseLeft(1,1,false);
        menuRequire(!supportSetup.aiSupport && menu.isQuiting(), "Turning AI support off did not rebuild the setup");
        bool partnerLeft=false;
        for(const auto& e : supportSetup.players.changeEventList)
            partnerLeft |= e.eventType==ChangeEventList::ChangeEvent::EventType::ChangePlayer && static_cast<int>(e.slot)==partner
                && static_cast<int>(e.newValue)==PlayerFactory::getIndexByPlayerClass("qBotSupportMedium");
        menuRequire(!partnerLeft, "Turning AI support off kept the supporting AI");
        SDL_Log("MENU_PROBE: AI support seats qBotSupportMedium in slot %d and removes it when turned off", partner);
    }
    for(const auto& candidate : setup.maps) {
        if(getBasename(candidate).find("6P - 64x64") == std::string::npos) continue;
        for(bool shared : {false, true}) {
            auto sixSetup=setup;
            sixSetup.online=shared;
            sixSetup.sharedHouse=shared;
            sixSetup.map=static_cast<int>(std::distance(setup.maps.begin(), std::find(setup.maps.begin(), setup.maps.end(), candidate)));
            sixSetup.players=ChangeEventList{};
            GameInitSettings sixInit(getBasename(candidate,true),readCompleteFile(candidate),shared,setup.rules);
            CustomGamePlayers menu(sixInit,true,false,&sixSetup);
            menuRequire(menu.numHouses==6,"Six-house fixture not loaded");
            menuRequire(menu.mainVBox.getMinimumSize().y<=menu.mainVBox.getSize().y,"Six-house controls exceed menu height");
            menu.update();
            menuCapture(menu,shared ? "custom-six-houses" : "custom-six-offline");
        }
        break;
    }
    {
        menuRequire(ModManager::instance().setActiveMod("Tornie"),"Bonus-color fixture mod unavailable");
        GameInitSettings modInit(getBasename(map,true),readCompleteFile(map),false,setup.rules);
        CustomGamePlayers menu(modInit,true);
        menuRequire(menu.mainVBox.getMinimumSize().x<=menu.mainVBox.getSize().x,"Tornie controls exceed menu width");
        auto& row=menu.houseInfo[0];
        menuRequire(!row.bonusColorCheckbox.isVisible() && !row.colorDropDown.isVisible(),
            "Removed colour controls are still visible in Tornie");
        menuRequire(row.colorDropDown.getSelectedEntryIntData()==HOUSE_INVALID,
            "Fresh games do not default to house colours");
        menuCapture(menu,"custom-house-colours");
        ModManager::instance().setActiveMod("vanilla");
    }
    for(const auto& mod : {std::string("vanilla"),std::string("dunecity")}) {
        menuRequire(ModManager::instance().setActiveMod(mod), "City status fixture unavailable");
        GameInitSettings skinInit(getBasename(map,true),readCompleteFile(map),false,setup.rules);
        CustomGamePlayers menu(skinInit,true);
        menuRequire(menu.mainVBox.getMinimumSize().x<=menu.mainVBox.getSize().x,"Skin controls exceed menu width");
        if(mod=="dunecity") {
            menuRequire(menu.duneCitySkinControls,"Dune City lobby skin selector missing");
            menu.houseInfo[0].graphicsSkinDropDown.setSelectedItem(1);
            menu.addAllPlayersToGameInitSettings();
            menuRequire(menu.gameInitSettings.getHouseInfoList().front().graphicsSkin==GameInitSettings::GraphicsSkin::Dune2,
                "Lobby skin selection is not retained in game settings");
        }
        menuRequire(menu.mapPropertyCity.getText()==(mod=="dunecity" ? _("On") : _("Off")), "Lobby city status disagrees with mod");
        menuCapture(menu,"city-status-"+mod);
    }
    ModManager::instance().setActiveMod("vanilla");
    // ---- Per-house spice income selector -------------------------------------------------
    //
    // Geometry first, because this is the row that decides whether the feature can ship at
    // 640x480 at all: every control is a fixed-width column of one HBox, the map preview and
    // its gap claim 188px of the window, and the window itself is 48px narrower than the
    // renderer. DuneCity also includes a graphics skin selector. Colour overrides have no
    // menu column, although their saved setup data is retained.
    {
        const int rowBudget = getRendererWidth() - 48 - 8 - 180;
        // Whether the lobby's rows fit vertically is decided by how many rows the map has, not
        // by this column: the selector lives in the existing house row and is no taller than
        // the drop-down beside it, which the "adds no height" check below holds it to. Nine
        // rows of two lines each do not fit 480px of window and did not before either, so the
        // vertical fit is asserted for the row counts shipped maps actually produce.
        const auto checkRows = [&](CustomGamePlayers& menu, const std::string& what,
                                   bool expectVerticalFit = true) {
            menuRequire(menu.mainVBox.getMinimumSize().x <= menu.mainVBox.getSize().x,
                ("Spice income controls exceed the menu width: " + what).c_str());
            SDL_Log("MENU_PROBE: spice row fit %s rows=%d rowMin=%d budget=%d minY=%d sizeY=%d",
                    what.c_str(), menu.numHouses, menu.houseInfo[0].houseHBox.getMinimumSize().x,
                    rowBudget, menu.mainVBox.getMinimumSize().y, menu.mainVBox.getSize().y);
            if(expectVerticalFit) {
                menuRequire(menu.mainVBox.getMinimumSize().y <= menu.mainVBox.getSize().y,
                    ("Spice income controls exceed the menu height: " + what).c_str());
            }
            menuRequire(menu.mainHBox.getMinimumSize().x <= menu.mainHBox.getSize().x,
                ("The house rows crowd out the map preview: " + what).c_str());
            menuRequire(menu.buttonHBox.getMinimumSize().x <= menu.buttonHBox.getSize().x,
                ("The bottom button row does not fit: " + what).c_str());
            menuRequire(menu.rightVBox.getSize().x >= 180,
                ("The map preview column was squeezed: " + what).c_str());
            for(int slot = 0; slot < menu.numHouses; ++slot) {
                auto& row = menu.houseInfo[slot];
                menuRequire(!row.colorDropDown.isVisible() && !row.bonusColorCheckbox.isVisible(),
                    ("Removed colour controls are still visible: " + what).c_str());
                menuRequire(row.colorDropDown.getParent() == nullptr
                            && row.bonusColorCheckbox.getParent() == nullptr,
                    ("Removed colour controls still occupy a row column: " + what).c_str());
                menuRequire(row.houseHBox.getMinimumSize().x <= rowBudget,
                    ("A house row is wider than the space beside the map preview: " + what).c_str());
                menuRequire(row.playerHBox.getMinimumSize().x <= rowBudget,
                    ("A player row is wider than the space beside the map preview: " + what).c_str());
                // The selector is never hidden to make room, whatever had to give way.
                menuRequire(row.spiceIncomeDropDown.isVisible(),
                    ("The spice income selector is not visible: " + what).c_str());
                menuRequire(row.spiceIncomeDropDown.getParent() == &row.houseHBox,
                    ("The spice income selector is not in the house row: " + what).c_str());
                menuRequire(row.spiceIncomeDropDown.getNumEntries()
                                == static_cast<int>(SpiceIncome::kChoiceCount),
                    ("The spice income selector does not offer every factor: " + what).c_str());
                menuRequire(!row.spiceIncomeDropDown.getTooltipText().empty(),
                    ("The spice income selector does not say what it multiplies: " + what).c_str());
                menuRequire(row.spiceIncomeDropDown.getSelectedEntryIntData()
                                == static_cast<int>(SpiceIncome::kDefault),
                    ("A fresh lobby row does not default to 1x: " + what).c_str());
                // The column costs no vertical space: it is no taller than the drop-down it
                // sits next to, so the number of rows that fit on screen is unchanged.
                menuRequire(row.spiceIncomeDropDown.getMinimumSize().y
                                <= row.teamDropDown.getMinimumSize().y,
                    ("The spice income selector is taller than the team selector: " + what).c_str());
            }
        };

        // A nine-row lobby: the widest shipped map has six house sections, so three numbered
        // Player sections are appended to it to reach the legacy nine-row limit.
        const auto nineRowMap = std::string(std::getenv("MENU_PROBE_OUT")) + "/nine-row-map.ini";
        {
            const auto sixRowMap = dir + "6P - 128x128 - Enclaves.ini";
            std::string text = readCompleteFile(sixRowMap);
            text += "\n[Player1]\nBrain=Team7\n[Player2]\nBrain=Team8\n[Player3]\nBrain=Team9\n";
            auto out = sdl2::RWops_ptr{SDL_RWFromFile(nineRowMap.c_str(), "wb")};
            menuRequire(out != nullptr, "Cannot write the nine-row fixture map");
            SDL_RWwrite(out.get(), text.data(), 1, text.size());
        }

        for(const auto& mod : {std::string("vanilla"), std::string("dunecity"), std::string("Tornie")}) {
            menuRequire(ModManager::instance().setActiveMod(mod), "Spice income fixture mod unavailable");
            for(const bool shared : {false, true}) {
                auto spiceSetup = setup;
                spiceSetup.sharedHouse = shared;
                spiceSetup.players = ChangeEventList{};
                GameInitSettings spiceInit(getBasename(map,true),readCompleteFile(map),shared,setup.rules);
                CustomGamePlayers menu(spiceInit,true,false,&spiceSetup);
                checkRows(menu, mod + (shared ? " shared controllers" : " single controller"));
                menu.update();
                if(!shared) menuCapture(menu,"custom-spice-income-"+mod);
            }
            // Nine rows: the legacy limit, and a partial twelve-row family lobby.
            {
                auto nineSetup = setup;
                nineSetup.players = ChangeEventList{};
                GameInitSettings nineInit(getBasename(nineRowMap,true),
                                          readCompleteFile(nineRowMap),false,setup.rules);
                CustomGamePlayers menu(nineInit,true,false,&nineSetup);
                menuRequire(menu.numHouses == CustomGamePlayerPolicy::maxPlayers(false),
                    "The nine-row fixture map did not produce nine rows");
                checkRows(menu, mod + " nine rows", getRendererHeight() > 480);
                menu.update();
                if(mod=="dunecity") menuCapture(menu,"custom-spice-income-nine-rows");
            }
        }
        ModManager::instance().setActiveMod("vanilla");

        // The host picks a factor per row; what Start carries is what was picked, per row.
        ChangeEventList picked;
        {
            auto spiceSetup = setup;
            // An offline fixture: the lobby fills its open seats with bots, so every row is
            // actually played and Start keeps it. An online lobby would leave them open and
            // drop them, which says nothing about the factor.
            spiceSetup.online = false;
            spiceSetup.players = ChangeEventList{};
            GameInitSettings spiceInit(getBasename(map,true),readCompleteFile(map),false,setup.rules);
            CustomGamePlayers menu(spiceInit,true,false,&spiceSetup);
            menuRequire(menu.numHouses >= 2, "The spice fixture needs two rows");
            for(int slot = 0; slot < menu.numHouses; ++slot) {
                menuRequire(menu.houseInfo[slot].spiceIncomeDropDown.isEnabled(),
                    "The host cannot choose a spice income factor");
            }
            menu.houseInfo[0].spiceIncomeDropDown.setSelectedItem(2);   // 3x
            menu.onChangeSpiceIncomeDropDownBoxes(true, 0);
            menu.houseInfo[1].spiceIncomeDropDown.setSelectedItem(static_cast<int>(SpiceIncome::kChoiceCount) - 1);
            menu.onChangeSpiceIncomeDropDownBoxes(true, 1);
            menuCapture(menu,"custom-spice-income-chosen");
            menu.houseInfo[0].spiceIncomeDropDown.setActive(true);
            menuCapture(menu,"custom-spice-income-open",true);
            menu.houseInfo[0].spiceIncomeDropDown.setActive(false);

            menu.addAllPlayersToGameInitSettings();
            const auto& rows = menu.gameInitSettings.getHouseInfoList();
            menuRequire(rows.size() >= 2, "Start dropped the configured rows");
            menuRequire(rows[0].spiceIncomeMultiplier == 3,
                "The first row's spice income choice did not reach the game settings");
            menuRequire(rows[1].spiceIncomeMultiplier == SpiceIncome::kMax,
                "The second row's spice income choice did not reach the game settings");
            // Rows that were not touched keep 1x rather than inheriting a neighbour's rate.
            for(std::size_t row = 2; row < rows.size(); ++row) {
                menuRequire(rows[row].spiceIncomeMultiplier == SpiceIncome::kDefault,
                    "An untouched row picked up another row's spice income factor");
            }
            picked = menu.getChangeEventList();
            int spiceEvents = 0;
            for(const auto& event : picked.changeEventList) {
                if(event.eventType == ChangeEventList::ChangeEvent::EventType::ChangeSpiceIncome) {
                    spiceEvents++;
                    menuRequire(SpiceIncome::isValid(event.newValue),
                        "The lobby broadcast a factor it would not accept back");
                }
            }
            menuRequire(spiceEvents == menu.numHouses,
                "The lobby refresh does not carry one spice income factor per row");
            menu.onCancel();
            menuRequire(spiceSetup.players.changeEventList.size() == picked.changeEventList.size(),
                "Back through the map browser lost the roster");
        }

        // Back and Next rebuild the lobby from that list, so the factors have to come back.
        {
            auto restoredSetup = setup;
            restoredSetup.players = picked;
            GameInitSettings spiceInit(getBasename(map,true),readCompleteFile(map),false,setup.rules);
            CustomGamePlayers menu(spiceInit,true,false,&restoredSetup);
            menuRequire(menu.houseInfo[0].spiceIncomeDropDown.getSelectedEntryIntData() == 3,
                "A restored lobby lost the first row's spice income factor");
            menuRequire(menu.houseInfo[1].spiceIncomeDropDown.getSelectedEntryIntData()
                            == static_cast<int>(SpiceIncome::kMax),
                "A restored lobby lost the second row's spice income factor");
            menu.addAllPlayersToGameInitSettings();
            menuRequire(menu.gameInitSettings.getHouseInfoList()[0].spiceIncomeMultiplier == 3,
                "A restored lobby does not start at the restored factor");
            // A round trip out through the map browser and back keeps it too.
            auto roundTrip = restoredSetup;
            CustomGameMenu browser(false, false, &roundTrip);
            browser.onNext();
            menuRequire(roundTrip.players.changeEventList.size() == picked.changeEventList.size(),
                "The map browser dropped the spice income events");
        }

        // A client sees the host's choice but cannot change it, not even for its own row.
        {
            auto clientSetup = setup;
            clientSetup.players = ChangeEventList{};
            GameInitSettings clientInit(getBasename(map,true),readCompleteFile(map),false,setup.rules);
            CustomGamePlayers menu(clientInit,false,false,&clientSetup);
            ChangeEventList fromHost;
            fromHost.changeEventList.emplace_back(
                ChangeEventList::ChangeEvent::EventType::ChangeSpiceIncome, 0u, 4u);
            menu.onReceiveChangeEventList(fromHost);
            menuRequire(menu.houseInfo[0].spiceIncomeDropDown.getSelectedEntryIntData() == 4,
                "A client does not follow the host's spice income choice");
            menuRequire(!menu.houseInfo[0].spiceIncomeDropDown.isEnabled(),
                "A client can edit the spice income factor");
            // An unusable factor from a modified host is dropped, not rounded into range.
            ChangeEventList hostile;
            hostile.changeEventList.emplace_back(
                ChangeEventList::ChangeEvent::EventType::ChangeSpiceIncome, 0u, 99u);
            menu.onReceiveChangeEventList(hostile);
            menuRequire(menu.houseInfo[0].spiceIncomeDropDown.getSelectedEntryIntData() == 4,
                "A client accepted a spice income factor outside the accepted range");
            menuCapture(menu,"custom-spice-income-client");
        }

        // A load-game lobby shows what the saved match was played at, read-only. The payload is
        // the setup metadata of a savegame, which is where a resolved row's factor lives.
        for(const auto& mod : {std::string("vanilla"), std::string("dunecity"), std::string("Tornie")}) {
            menuRequire(ModManager::instance().setActiveMod(mod), "Saved spice fixture mod unavailable");
            GameInitSettings saved(getBasename(map,true),readCompleteFile(map),false,setup.rules);
            GameInitSettings::HouseInfoList rows;
            GameInitSettings::HouseInfo first(HOUSE_ATREIDES, 1);
            first.spiceIncomeMultiplier = 5;
            first.colorOfHouse = getDefaultHouseColorSlot(HOUSE_ORDOS);
            first.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
            rows.push_back(first);
            GameInitSettings::HouseInfo second(HOUSE_HARKONNEN, 2);
            second.spiceIncomeMultiplier = 2;
            second.addPlayerInfo({"Opponent", HUMANPLAYERCLASS});
            rows.push_back(second);
            for(const auto& row : rows) saved.addHouseInfo(row);

            OMemoryStream out; out.open();
            out.writeUint32(SAVEMAGIC); out.writeUint32(SAVEGAMEVERSION); out.writeString("probe");
            out.writeString(mod); out.writeString(saved.getModChecksum());
            saved.save(out);
            out.writeUint32(rows.size());
            for(const auto& row : rows) row.save(out);
            out.writeUint32(0x53434F4C); out.writeUint32(rows.size());
            for(const auto& row : rows) out.writeSint32(row.colorOfHouse);
            out.writeUint32(SpiceIncome::kSetupMarker); out.writeUint32(rows.size());
            for(const auto& row : rows) out.writeUint32(row.spiceIncomeMultiplier);

            GameInitSettings loadLobby("probe.dls",
                std::string(reinterpret_cast<const char*>(out.getData()), out.getDataLength()),
                "Saved match");
            CustomGamePlayers menu(loadLobby,true,false,nullptr);
            menuRequire(menu.numHouses == 2, "The load-game fixture did not produce two rows");
            // Not checkRows(): a saved row deliberately does not read 1x.
            menuRequire(menu.mainVBox.getMinimumSize().x <= menu.mainVBox.getSize().x,
                "A load-game lobby's spice income column exceeds the menu width");
            menuRequire(menu.houseInfo[0].spiceIncomeDropDown.getSelectedEntryIntData() == 5,
                "A load-game lobby does not show the saved spice income factor");
            menuRequire(menu.houseInfo[1].spiceIncomeDropDown.getSelectedEntryIntData() == 2,
                "A load-game lobby lost the second row's saved factor");
            menuRequire(!menu.houseInfo[0].spiceIncomeDropDown.isEnabled(),
                "A load-game lobby lets the saved spice income factor be changed");
            for(int slot = 0; slot < menu.numHouses; ++slot) {
                menuRequire(!menu.houseInfo[slot].colorDropDown.isVisible()
                            && !menu.houseInfo[slot].bonusColorCheckbox.isVisible(),
                    "A load-game lobby shows removed colour controls");
            }
            menuRequire(menu.houseInfo[0].colorDropDown.getSelectedEntryIntData()
                            == getDefaultHouseColorSlot(HOUSE_ORDOS),
                "Removing the colour selector changed a saved match's colour override");
            if(mod == "dunecity") {
                menuRequire(menu.duneCitySkinControls
                    && menu.houseInfo[0].graphicsSkinDropDown.isVisible()
                    && !menu.houseInfo[0].colorDropDown.isVisible()
                    && !menu.houseInfo[0].bonusColorCheckbox.isVisible(),
                    "Loaded city fixture lost the skin selector or shows removed colour controls");
            }
            menu.update();
            menuCapture(menu,"custom-spice-income-loaded-"+mod);
            menu.addAllPlayersToGameInitSettings();
            menuRequire(menu.gameInitSettings.getHouseInfoList().front().colorOfHouse
                            == getDefaultHouseColorSlot(HOUSE_ORDOS),
                "Rebuilding a saved lobby lost its hidden colour override");
        }
        {
            GameInitSettings saved(HOUSE_ATREIDES, setup.rules, 1);
            GameInitSettings::HouseInfo shared(HOUSE_ATREIDES, 1);
            shared.spiceIncomeMultiplier = 4;
            shared.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
            shared.addPlayerInfo({"Partner", HUMANPLAYERCLASS});
            GameInitSettings::HouseInfo enemy(HOUSE_HARKONNEN, 2);
            enemy.spiceIncomeMultiplier = 2;
            enemy.addPlayerInfo({"Enemy", "qBotHard"});
            const GameInitSettings::HouseInfoList rows{shared, enemy};
            for(const auto& row : rows) saved.addHouseInfo(row);
            OMemoryStream header; header.open();
            header.writeUint32(SAVEMAGIC); header.writeUint32(SAVEGAMEVERSION);
            header.writeString("probe");
            header.writeString(saved.getModName()); header.writeString(saved.getModChecksum());
            saved.save(header);
            header.writeUint32(rows.size());
            for(const auto& row : rows) row.save(header);
            header.writeUint32(0x53434F4C); header.writeUint32(rows.size());
            for(const auto& row : rows) header.writeSint32(row.houseID);
            header.writeUint32(SpiceIncome::kSetupMarker); header.writeUint32(rows.size());
            for(const auto& row : rows) header.writeUint32(row.spiceIncomeMultiplier);
            GameInitSettings load("coop.dls",
                std::string(header.getData(), header.getDataLength()), "Saved co-op");
            load.configureCoopSave(saved, rows);
            load.enableCoop(true, "Saved co-op");
            CustomGamePlayers menu(load, true, true);
            menuRequire(menu.houseInfo[0].spiceIncomeDropDown.getSelectedEntryIntData() == 4,
                "Loaded co-op does not show the shared house's saved spice rate");
            menuRequire(!menu.houseInfo[0].spiceIncomeDropDown.isEnabled(),
                "Loaded co-op lets the saved spice rate change");
            menu.addAllPlayersToGameInitSettings();
            for(const auto& row : menu.gameInitSettings.getHouseInfoList())
                menuRequire(row.spiceIncomeMultiplier == (row.houseID == HOUSE_ATREIDES ? 4u : 2u),
                    "Rebuilding loaded co-op controllers changed a saved spice rate");
            menuCapture(menu, "custom-spice-income-loaded-coop");
        }
        ModManager::instance().setActiveMod("vanilla");
    }
    setup.players=original;
    {
        CrossplayMenu menu;
        menu.stage = CrossplayMenu::Stage::Choosing;
        menu.refreshControls();
        menuRequire(menu.hostRandomSkirmishButton.getParent()==&menu.windowWidget
                    && menu.hostRandomSkirmishButton.getText()==_("Create Random Skirmish")
                    && menu.hostRandomSkirmishButton.isEnabled(),
                    "Play Online is missing its random skirmish button");
        menuRequire(menu.visibilityChoice.getParent()==&menu.windowWidget
                    && menu.hostRandomSkirmishButton.getSize().x>=190,
                    "Online random skirmish or visibility does not fit the small-window layout");
        const auto settingsName = settings.general.playerName;
        settings.general.playerName = "";
        menu.hostRandomSkirmishButton.handleMouseLeft(10,10,true);
        menu.hostRandomSkirmishButton.handleMouseLeft(10,10,false);
        menuRequire(menu.hasChildWindow(),"Random hosting bypasses the settings player name");
        menu.closeChildWindow(); menu.processChildWindowOpenCloses();
        settings.general.playerName = settingsName;
        const auto preferredMod = settings.general.customGameMod;
        settings.general.customGameMod = "dunecity";
        for(int scenario=0; scenario<3; ++scenario) {
            OnlineRandomProbeState state;
            state.cancel = scenario==0;
            state.publicGame = scenario!=2;
            menu.visibilityChoice.setSelectedItem(state.publicGame ? 1 : 0);
            onlineRandomProbe = &state;
            menu.hostRandomSkirmishButton.handleMouseLeft(10,10,true);
            menu.hostRandomSkirmishButton.handleMouseLeft(10,10,false);
            onlineRandomProbe = nullptr;
            menuRequire(state.cancel ? !state.generated && !state.playersShown : state.generated && state.playersShown,
                        "Online random skirmish did not finish its expected generator/player flow");
            menuRequire(!menu.isQuiting() && !pNetworkManager,
                        "Online random skirmish cancel/setup opened a connection or left Play Online");
            if(!state.path.empty()) std::filesystem::remove(state.path);
        }
        {
            OnlineRandomProbeState state;
            state.civWars = true;
            state.publicGame = false;
            onlineRandomProbe = &state;
            menuRequire(RandomSkirmish::activateMod("CivWars"), "Cannot activate CivWars for online hosting");
            // Play Online starts from Civ Wars' effective rules: Dune City's, as this profile chose them.
            state.sandwormsRespawn = effectiveGameOptions.sandwormsRespawn;
            menu.visibilityChoice.setSelectedItem(0);
            menu.hostRandomSkirmishButton.handleMouseLeft(10,10,true);
            menu.hostRandomSkirmishButton.handleMouseLeft(10,10,false);
            onlineRandomProbe = nullptr;
            menuRequire(state.generated && state.playersShown && !pNetworkManager,
                        "CivWars online flow did not reach preconnection player setup");
            std::filesystem::remove(state.path);
            RandomSkirmish::activateMod("vanilla");
        }
        settings.general.customGameMod = preferredMod;
        menu.stage = CrossplayMenu::Stage::Requesting; menu.refreshControls();
        menuRequire(!menu.hostRandomSkirmishButton.isEnabled(),"Random hosting stays enabled while joining");
        menu.stage = CrossplayMenu::Stage::HostReady; menu.refreshControls();
        menuRequire(menu.hostRandomSkirmishButton.getText()==_("Generate a Random Map"),
                    "Random hosting lost its in-room alternate label");
        menu.hostingCoop = true; menu.refreshControls();
        menuRequire(!menu.hostRandomSkirmishButton.isEnabled(),"A campaign host can generate a custom random map");
    }
    {
        CrossplayMenu menu;
        const auto settingsName = settings.general.playerName;
        settings.general.playerName = "";
        menu.onHostCustomGame();
        menuRequire(menu.hasChildWindow(),"Custom hosting bypasses the settings player name");
        menu.closeChildWindow(); menu.processChildWindowOpenCloses();
        menu.onHostCampaignCoop();
        menuRequire(menu.hasChildWindow(),"Campaign hosting bypasses the settings player name");
        menu.closeChildWindow(); menu.processChildWindowOpenCloses();
        settings.general.playerName = settingsName;
        menuRequire(menu.playerNameValue.getText()==settingsName,"Play Online does not display the settings name");
        menuRequire(CustomPlaySetup().publicGame && menu.visibilityChoice.getSelectedIndex()==1,"New games should default to public");
        menuRequire(menu.chatHistory.getParent()==&menu.windowWidget && menu.publicGameList.getParent()==&menu.windowWidget,
            "Chat and game list must share the first screen");
        menuRequire(menu.chatHistory.getSize().x>=220 && menu.publicGameList.getSize().x>=350,
            "Side-by-side lobby panes are too narrow");
        menu.stage=CrossplayMenu::Stage::Choosing;
        PublicRelayGame coop, custom;
        coop.mode="coop"; coop.hostName="Campaign host"; coop.roomCode="AAAA-BBBB-CCCC"; coop.players=1; coop.maxPeers=2;
        custom.mode="custom"; custom.hostName="Custom host"; custom.roomCode="DDDD-EEEE-FFFF"; custom.players=2; custom.maxPeers=4;
        coop.modName="vanilla"; custom.modName="dunecity";
        coop.mapName="Atreides mission 4"; custom.mapName="SCENA001.INI";
        custom.running=true; custom.allowLateJoin=true; custom.elapsedSeconds=46*60;
        menuRequire(menu.modFilter.getSelectedEntryIntData()==-1,"All mods must be the default");
        menu.allPublicGames={coop,custom}; menu.refreshDirectory();
        menuRequire(menu.publicGames.size()==2,"All mods hides another mod");
        menuRequire(menu.publicGameList.getEntry(1).find("In progress, 46 min")!=std::string::npos,
            "Running game row does not identify a game in progress");
        const auto runningRow = menu.publicGameList.getEntry(1);
        const auto stateEnd = runningRow.find("In progress, 46 min") + std::string("In progress, 46 min").size();
        menuRequire(static_cast<int>(GUIStyle::getInstance().getTextWidth(runningRow.substr(0,stateEnd),14))
            <= menu.publicGameList.getSize().x-24, "Running game state is clipped off the row");
        menu.publicGameList.setSelectedItem(1); menu.refreshControls();
        menuRequire(menu.selectedGameDetails.getText().find("In progress, 46 minutes played")!=std::string::npos
            && menu.joinPublicButton.getText()==_("Spectate"),
            "Running game details or action hide spectator entry");
        menuCapture(menu,"online-game-in-progress");
        menu.publicGameList.setSelectedItem(0); menu.refreshControls();
        menuRequire(menu.selectedGameDetails.getText().find("Waiting to start")!=std::string::npos
            && menu.joinPublicButton.getText()==_("Join Game"),
            "Waiting game retains the running game's spectator action");
        for(int i=0;i<static_cast<int>(menu.availableMods.size());++i) {
            if(menu.availableMods[i].name!="dunecity") continue;
            menu.modFilter.setSelectedItem(i+1); menu.refreshDirectory();
            menuRequire(menu.publicGames.size()==1 && menu.publicGames[0].modName=="dunecity",
                "Specific mod filter includes other mods");
            menuRequire(ModManager::instance().getActiveModName()=="vanilla","Filtering changes active mod");
        }
        menu.modFilter.setSelectedItem(0); menu.refreshDirectory();
        menu.modeFilter.setSelectedItem(1); menu.refreshDirectory();
        menuRequire(menu.publicGames.size()==1 && menu.publicGames[0].mode=="coop","Campaign filter includes custom games");
        menu.modeFilter.setSelectedItem(2); menu.refreshDirectory();
        menuRequire(menu.publicGames.size()==1 && menu.publicGames[0].mode=="custom","Custom filter includes campaign games");
        menu.modeFilter.setSelectedItem(0); menu.refreshDirectory();
        menuCapture(menu,"join");
        menu.directory.cancel(); menu.directoryPending=false;
        // Use the installed current mod; these are local, deterministic UI checks.
        menu.publicGames[1].modName="vanilla";
        menu.publicGameList.setSelectedItem(1);
        menu.publicGames[1].contentHash=std::string(32, 'a');
        menu.joinPublicGame();
        menuRequire(menu.stage==CrossplayMenu::Stage::Choosing
            && menu.statusText.find("New mods cannot be joined")!=std::string::npos,
            "Public join accepted an obsolete partial-content fingerprint");
        menu.publicGames[1].contentHash=OnlineModPolicy::fingerprint();
        settings.network.directDevelopmentEndpoint="http://127.0.0.1:1";
        menu.directoryPending=true;
        menu.refreshControls();
        menuRequire(menu.joinPublicButton.isEnabled(),"A background refresh disables cached public joining");
        menu.joinPublicGame();
        menu.processChildWindowOpenCloses();
        menuRequire(menu.pChildWindow==nullptr && menu.stage==CrossplayMenu::Stage::Requesting,
            "Running join should request admission without a mode prompt");
        menuRequire(menu.joiningRunning && menu.joiningAsSpectator,
            "Running join must enter as a passive spectator");
        menuRequire(!menu.directoryPending,"Public admission did not cancel the background directory refresh");
        menu.admission.cancel();
        menu.stage=CrossplayMenu::Stage::Choosing;
        settings.network.directDevelopmentEndpoint="";

        menu.joiningRunning=true;
        menu.onReceiveGameInfo(init,ChangeEventList());
        menuRequire(!menu.pendingGameInfo,"Original lobby setup hijacks checkpoint admission");
        menu.joiningRunning=false;
        menu.onReceiveGameInfo(init,ChangeEventList());
        menuRequire(menu.pendingGameInfo!=nullptr,"Waiting-game setup no longer opens its lobby");
        menu.pendingGameInfo.reset();

        for(bool hotJoin : {false,true}) {
            menu.stage=CrossplayMenu::Stage::Requesting;
            menu.joiningRunning=hotJoin;
            menu.admission.status_=RoomAdmissionClient::Status::Failed;
            menu.admission.response_.errorCode="version_mismatch";
            menu.admission.errorMessage_="Version mismatch. Host: 1.0.726. Yours: 1.0.727. Both players must use the same game version. Update or switch versions, then try again.";
            menu.update();
            menuRequire(menu.hasChildWindow(),"Version mismatch did not open an acknowledged prompt");
            menuRequire(menu.pChildWindow->getSize().x<=getRendererWidth() && menu.pChildWindow->getSize().y<=getRendererHeight(),
                "Version prompt exceeds screen bounds");
            auto* prompt=dynamic_cast<MsgBox*>(menu.pChildWindow);
            menuRequire(prompt!=nullptr && prompt->getText().find("1.0.726")!=std::string::npos
                && prompt->getText().find("1.0.727")!=std::string::npos,"Version prompt omits one of the versions");
            menuRequire(menu.stage==CrossplayMenu::Stage::Choosing && menu.joinTicket.empty(),
                "Version mismatch left an active join request");
            menuCapture(menu,hotJoin ? "hot-join-version-mismatch" : "join-version-mismatch");
            menu.closeChildWindow(); menu.processChildWindowOpenCloses();
            menu.update();
            menuRequire(!menu.hasChildWindow(),"Version prompt reopened without another join attempt");
        }
        menu.joiningRunning=true;
        menu.stage=CrossplayMenu::Stage::ClientWaiting;
        pNetworkManager=std::make_unique<NetworkManager>(NetworkManager::Transport::DirectP2P);
        auto& progressNetwork=*pNetworkManager;
        progressNetwork.playerName=settingsName;
        progressNetwork.spectators.insert(settingsName);
        progressNetwork.joinStage=NetworkManager::JoinStage::Receiving;
        progressNetwork.observerTotal=128*1024;
        progressNetwork.observerBytes.assign(64*1024,'x');
        menu.update();
        menuRequire(menu.joinProgress.isVisible() && !menu.statusLabel.isVisible(),"Join progress is not visible");
        menuRequire(menu.joinProgress.getProgress()==50 && menu.joinProgress.getText().find("64 / 128 KiB")!=std::string::npos,
            "Join progress does not describe received bytes");
        menuCapture(menu,"hot-join-download-progress");
        progressNetwork.spectators.clear();
        progressNetwork.joinName="Codex Web Guest";
        progressNetwork.joinTotal=128*1024;
        progressNetwork.joinBytes.assign(64*1024,'x');
        {
            JoinProgressWindow progress;
            menuCapture(progress,"named-player-joining");
            progressNetwork.joinName=std::string(64,'W');
            progress.refresh();
            menuCapture(progress,"named-player-joining-long-name");
        }
        // The name must survive checkpoint handoff, but a completion notice
        // must wait until the replacement simulation has actually started.
        progressNetwork.joinName="Codex Web Guest";
        progressNetwork.joinStage=NetworkManager::JoinStage::Ready;
        progressNetwork.joinSnapshot=std::make_unique<GameInitSettings>();
        progressNetwork.joinSpectators.clear();
        menuRequire(progressNetwork.takeLateJoin()!=nullptr,"Checkpoint handoff failed");
        menuRequire(progressNetwork.lateJoinPlayerName()=="Codex Web Guest"
            && progressNetwork.recentJoinNotice().empty(),"Join announced before the new simulation started");
        progressNetwork.beginSimulation(1);
        menuRequire(progressNetwork.recentJoinNotice()=="Codex Web Guest joined to play"
            && progressNetwork.lateJoinPlayerName().empty(),"Completed join lost its player name");
        progressNetwork.joinNoticeTime=SDL_GetTicks()-12000;
        menuRequire(progressNetwork.recentJoinNotice().empty(),"Completed join banner did not expire");
        menu.teardownSession("Test transfer ended. Please try joining again.");
        menuRequire(!menu.joinProgress.isVisible() && menu.statusLabel.isVisible() && !menu.joiningRunning,
            "Join failure did not restore usable lobby controls");
        menuRequire(menu.statusLabel.getText().find("Please try")!=std::string::npos,"Join failure reason disappeared");
        menu.joiningRunning=false;
        menu.chat.cancel(); menu.chatSession.clear(); menu.chatPending=false;
        menu.nextChatPoll=0;
        menu.update();
        menuRequire(menu.chatAction==AdmissionOperation::ChatEnter,
            "Chat does not enter automatically from the first screen");
        menuRequire(!menu.hasChildWindow(),"Automatic chat entry opened a name confirmation");
        menu.chat.cancel();
        menu.chatPending=true;
        menu.chatAction=AdmissionOperation::ChatPoll;
        menu.chatSession="expired-session";
        menu.chat.status_=RoomAdmissionClient::Status::Failed;
        menu.chat.response_.errorCode="session_expired";
        menu.updateLobbyChat();
        menuRequire(menu.chatSession.empty() && !menu.chatPending,
            "Expired chat session was not released");
        menu.nextChatPoll=0;
        menu.update();
        menuRequire(menu.chatAction==AdmissionOperation::ChatEnter,
            "Expired chat requires manual name confirmation");
        menu.chat.cancel(); menu.chatPending=true; menu.chatAction=AdmissionOperation::ChatPoll;
        menu.chat.status_=RoomAdmissionClient::Status::Succeeded;
        menu.chat.response_=AdmissionResponse(); menu.chat.response_.ok=true;
        menu.chat.response_.hasPresence=true; menu.chat.response_.onlineCount=2;
        menu.chat.response_.waitingNames={"Alice","Bob"};
        menu.updateLobbyChat();
        menuRequire(menu.waitingLabel.getText()=="Players waiting: 2", "Waiting count not shown");
        menuRequire(menu.waitingNames.getText()=="Alice, Bob", "Waiting names not shown");
        menu.chatHistory.setText("Alice: Looking for a campaign partner.\nBob: I can join after this match.");
        menu.chatLabel.setText("Chatting as " + settingsName);
        menuCapture(menu,"public-chat");
        menu.chatPending=true; menu.chatAction=AdmissionOperation::ChatPoll;
        menu.chat.status_=RoomAdmissionClient::Status::Failed;
        menu.updateLobbyChat();
        menuRequire(menu.waitingLabel.getText()=="Players waiting"
            && menu.waitingNames.getText()=="Unable to refresh online players", "Failed poll leaves a stale count");
    }
    {
        GameInitSettings networkInit(getBasename(map,true),readCompleteFile(map),"Prepared custom",false,setup.rules);
        CrossplayMenu menu(networkInit,false,setup.players);
        menuRequire(menu.preparedGame->getFiledata()==init.getFiledata(),"Prepared hosting changed the selected map");
        menuRequire(menu.preparedPlayers.changeEventList.size()==original.changeEventList.size(),"Prepared hosting lost the roster");
        menuRequire(menu.visibilityChoice.getSelectedIndex()==0,"Explicit private room choice was not preserved");
    }
    {
        OptionsMenu menu;
        for(int page=0;page<6;++page) { menu.showPage(page); menuCapture(menu,"settings-"+std::to_string(page)); }
        menuRequire(menu.interfaceSizeDropDownBox.getParent()==&menu.interfaceHBox,"Interface size missing from Settings");
        menuRequire(menu.pages[1].getMinimumSize().y <= menu.pages[1].getSize().y,"Graphics controls overflow");
        menuRequire(menu.pages[4].getMinimumSize().y <= menu.pages[4].getSize().y,"Advanced controls overflow");
        menuRequire(menu.pages[3].getMinimumSize().y <= menu.pages[3].getSize().y,"Controls overflow");
        menuRequire(menu.invertRightDragPanCheckbox.isChecked()==settings.general.invertRightDragPan,"Right-drag preference not reflected in Settings");
        menuRequire(menu.diagnosticLogsCheckbox.isChecked()==settings.general.diagnosticLogs,"Diagnostic preference not reflected in Settings");
        menu.diagnosticLogsCheckbox.setChecked(!settings.general.diagnosticLogs);
        menu.onChangeOption(true);
        menuRequire(menu.acceptButton.isEnabled(),"Diagnostic preference change cannot be applied");
        const bool diagnostics=menu.diagnosticLogsCheckbox.isChecked();
        // The fixture profile has no "AI Decision Log" key: the separate decision log starts off,
        // whatever the diagnostic preference, and is applied/persisted on its own.
        menuRequire(!settings.general.aiDecisionLog && !menu.aiDecisionLogCheckbox.isChecked(),"AI decision log not off by default");
        menuRequire(menu.aiDecisionLogCheckbox.getParent()==&menu.diagnosticLogsHBox,"AI decision log missing from Settings");
        menu.aiDecisionLogCheckbox.setChecked(true);
        menu.onChangeOption(true);
        menu.showPage(2);
        settings.network.metaServer=""; menu.metaServerTextBox.setText("");
        menu.playSFXCheckbox.setChecked(!settings.audio.playSFX);
        menu.wasdCameraCheckbox.setChecked(true);
        menu.leftClickOrdersCheckbox.setChecked(true);
        menu.invertRightDragPanCheckbox.setChecked(true);
        menu.movementPathsCheckbox.setChecked(false);
        menu.onOptionsOK();
        menuRequire(settings.general.wasdCamera && settings.general.leftClickOrders && !settings.general.showMovementPaths,"Input options not applied");
        menuRequire(settings.general.invertRightDragPan,"Right-drag preference not applied");
        INIFile savedOptions(getConfigFilepath());
        menuRequire(settings.general.diagnosticLogs==diagnostics
            && savedOptions.getBoolValue("General","Diagnostic Logs",!diagnostics)==diagnostics,"Diagnostic preference not applied/persisted");
        menuRequire(settings.general.aiDecisionLog && savedOptions.getBoolValue("General","AI Decision Log",false),
            "AI decision log preference not applied/persisted");
        menuRequire(savedOptions.getBoolValue("General","WASD Camera",false)
            && savedOptions.getBoolValue("General","Left Click Orders",false)
            && !savedOptions.getBoolValue("General","Movement Paths",true),"Input options not persisted");
        menuRequire(savedOptions.getBoolValue("General","Invert Right-Drag Pan",false),"Right-drag preference not persisted");
        menuRequire(menu.isQuiting(),"Unchanged legacy network field blocked audio apply");
    }
    {
        // Hotkeys tab at this size: every tab and control on screen, real key capture through the
        // menu's input path (Escape cancels the capture, not Settings), Back discards, Apply persists.
        using Hotkeys::Action;
        const auto original = settings.hotkeys;
        auto keyDown = [](OptionsMenu& menu, SDL_Keycode sym, Uint16 mod) {
            SDL_Event event{}; event.type=SDL_KEYDOWN; event.key.keysym.sym=sym; event.key.keysym.mod=mod;
            menu.doInput(event);
        };
        auto rowOf = [](Action action) { return static_cast<int>(action); };
        {
            OptionsMenu menu;
            menu.showPage(OptionsMenu::hotkeysPage);
            auto& page = menu.pages[OptionsMenu::hotkeysPage];
            menuRequire(page.getMinimumSize().y <= page.getSize().y, "Hotkeys controls overflow Settings");
            const Point pagePos = menu.windowWidget.getWidgetPosition(&page);
            menuRequire(pagePos.y + page.getSize().y <= menu.windowWidget.getWidgetPosition(&menu.backButton).y,
                        "Hotkeys page overlaps Back/Apply");
            int lastRight = 0;
            for(int i=0;i<6;++i) {
                const Point tab = menu.windowWidget.getWidgetPosition(&menu.pageButtons[i]);
                const Point size = menu.pageButtons[i].getSize();
                menuRequire(tab.x >= lastRight && tab.x + size.x <= menu.getSize().x && size.x >= menu.pageButtons[i].getMinimumSize().x,
                            "Settings tabs overlap, leave the screen or clip their names");
                lastRight = tab.x + size.x;
            }
            menuRequire(menu.hotkeyListBox.getSize().y >= 80, "Hotkeys list too short to use");
            menuRequire(page.getWidgetPosition(&menu.hotkeyFixedLabel).y + menu.hotkeyFixedLabel.getSize().y <= page.getSize().y,
                        "Fixed shortcut summary is cut off");
            menuRequire(menu.hotkeyListBox.getNumEntries()==Hotkeys::actionCount, "Hotkeys list misses commands");
            menuRequire(menu.hotkeyListBox.getEntry(rowOf(Action::AreaGuard))=="Area Guard:  X"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Guard))=="Guard:  E"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::NextConstructionYard))=="Select next Construction Yard:  G"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Move))=="Move:  M",
                        "Hotkey rows do not show Guard E, Area Guard X, Construction Yard G and Move M");
            // The rows show the keys in effect for the WASD choice ticked on Controls: off, A, S
            // and D are plain command keys; on, they scroll and their commands need Shift.
            const bool tickedWasd = menu.wasdCameraCheckbox.isChecked();
            menu.wasdCameraCheckbox.setChecked(false);
            menu.onChangeOption(true);
            menuRequire(menu.hotkeyListBox.getEntry(rowOf(Action::AttackMove))=="Attack Move:  A"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Stop))=="Stop:  S"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::CarryallDrop))=="Request Carryall drop:  D",
                        "Without the WASD camera the rows do not show Attack Move A, Stop S and Carryall drop D");
            menu.wasdCameraCheckbox.setChecked(true);
            menu.onChangeOption(true);
            menuRequire(menu.hotkeyListBox.getEntry(rowOf(Action::AttackMove))=="Attack Move:  Shift+A"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Stop))=="Stop:  Shift+S"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::CarryallDrop))=="Request Carryall drop:  Shift+D"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Patrol))=="Patrol:  Q"
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Guard))=="Guard:  E",
                        "With the WASD camera the rows do not show Shift+A, Shift+S and Shift+D, or changed another key");
            menu.wasdCameraCheckbox.setChecked(tickedWasd);
            menu.onChangeOption(true);

            menu.hotkeyListBox.setSelectedItem(rowOf(Action::Guard));
            menu.onHotkeyChange();
            keyDown(menu, SDLK_ESCAPE, KMOD_NONE);
            menuRequire(!menu.isQuiting() && menu.capturingHotkey<0 && menu.pendingHotkeys==settings.hotkeys,
                        "Escape during hotkey capture left Settings or changed a key");
            menu.onHotkeyChange();
            keyDown(menu, SDLK_1, KMOD_NONE);
            keyDown(menu, SDLK_LSHIFT, KMOD_LSHIFT);
            menuRequire(menu.capturingHotkey==rowOf(Action::Guard) && menu.pendingHotkeys==settings.hotkeys,
                        "A control-group digit or lone Shift was taken as a hotkey");
            keyDown(menu, SDLK_y, KMOD_NONE);
            menuRequire(menu.capturingHotkey<0 && menu.pendingHotkeys.get(Action::Guard)==Hotkeys::Binding{SDLK_y,0}
                        && !menu.pendingHotkeys.get(Action::DeployMCV).bound(),
                        "Capturing Y did not move it from Deploy MCV to Guard");
            menuRequire(menu.hotkeyListBox.getEntry(rowOf(Action::Guard)).find(": ")!=std::string::npos
                        && menu.hotkeyListBox.getEntry(rowOf(Action::Guard)).substr(menu.hotkeyListBox.getEntry(rowOf(Action::Guard)).size()-1)=="Y",
                        "Hotkeys list not refreshed after a capture");
            menuRequire(menu.acceptButton.isEnabled() && settings.hotkeys==original, "Hotkey edit not pending until Apply");
            menuCapture(menu,"settings-hotkeys-edited");
            menu.onOptionsCancel();
            menuRequire(settings.hotkeys==original, "Back kept an edited hotkey");
        }
        {
            OptionsMenu menu;
            menu.hotkeyListBox.setSelectedItem(rowOf(Action::Stop));
            menu.onHotkeyClear();
            menu.hotkeyListBox.setSelectedItem(rowOf(Action::Guard));
            menu.onHotkeyChange();
            keyDown(menu, SDLK_y, KMOD_NONE);
            menu.onOptionsOK();
            INIFile saved(getConfigFilepath());
            menuRequire(menu.isQuiting() && settings.hotkeys.get(Action::Guard)==Hotkeys::Binding{SDLK_y,0}
                        && !settings.hotkeys.get(Action::Stop).bound()
                        && saved.getStringValue("Hotkeys","Guard")=="Y" && saved.getStringValue("Hotkeys","Stop")=="None"
                        && saved.getStringValue("Hotkeys","Deploy MCV")=="None"
                        && saved.getStringValue("Hotkeys","Next Construction Yard")=="G",
                        "Edited hotkeys not applied or persisted");
        }
        {
            OptionsMenu menu;
            menu.onHotkeyDefaults();
            menu.onOptionsOK();
            INIFile saved(getConfigFilepath());
            menuRequire(settings.hotkeys==Hotkeys::Bindings::defaults() && saved.getStringValue("Hotkeys","Guard")=="E"
                        && saved.getStringValue("Hotkeys","Area Guard")=="X" && saved.getStringValue("Hotkeys","Stop")=="S"
                        && saved.getStringValue("Hotkeys","Attack Move")=="A" && saved.getStringValue("Hotkeys","Move")=="M"
                        && saved.getStringValue("Hotkeys","Deploy MCV")=="Y"
                        && saved.getStringValue("Hotkeys","Next Construction Yard")=="G",
                        "Default hotkeys not restored or persisted");
        }
    }
    {
        menuRequire(ModManager::instance().setActiveMod("dunecity"),"Skin options fixture mod unavailable");
        OptionsMenu menu;
        menu.showPage(0);
        menuRequire(menu.pages[0].getMinimumSize().y<=menu.pages[0].getSize().y,"Campaign skin controls overflow Settings");
        menu.duneCityCampaignSkinDropDownBox.setSelectedItem(1);
        menu.onOptionsOK();
        menuRequire(settings.general.duneCityCampaignSkin==1,"Campaign skin preference not applied");
        INIFile savedOptions(getConfigFilepath());
        menuRequire(savedOptions.getIntValue("General","DuneCity Campaign Skin",0)==1,"Campaign skin preference not persisted");
        menuCapture(menu,"settings-dunecity-skin");
        ModManager::instance().setActiveMod("vanilla");
    }
    for(const bool workshop : {true,false}) {
        auto menu = createExtrasMenu(workshop);
        auto* layout = dynamic_cast<StaticContainer*>(menu->getWindowWidget());
        menuRequire(layout != nullptr, "Workshop/Extras has no menu layout");
        std::vector<std::string> buttons, descriptions;
        for(const auto& data : layout->containedWidgets) {
            menuRequire(data.position.x>=0 && data.position.y>=0 && data.position.x+data.size.x<=menu->getSize().x
                && data.position.y+data.size.y<=menu->getSize().y, "Editors/Extras control extends outside the screen");
            if(auto* button = dynamic_cast<TextButton*>(data.pWidget)) buttons.push_back(button->getText());
            if(auto* label = dynamic_cast<Label*>(data.pWidget)) {
                menuRequire(label->isVisible(), "Editors supporting text is hidden");
                if(label->getText() != "Editors" && label->getText() != "Extras") descriptions.push_back(label->getText());
            }
        }
        if(workshop) {
            menuRequire(buttons==std::vector<std::string>{"Map Editor","Mod Editor","Asset Editors","Back"},
                        "Editor destinations changed or a mod activation destination remains");
            menuRequire(descriptions.size()==3,
                        "Editors supporting descriptions are missing");
        } else menuRequire(buttons==std::vector<std::string>{"Replays","How to Play","About & Credits","Back"},
                           "Extras contains editor or mod activation destinations");
        menuCapture(*menu,workshop ? "editors" : "extras");
    }
    {
        AboutMenu menu;
        menuRequire(menu.credits.isVisible()
                    && menu.credits.getText().find("DuneCity " + getDisplayVersion() + "\n\n") == 0,
                    "About does not show the application version at the top of its credits");
        menuCapture(menu,"about");
    }
    { HowToPlayMenu menu;menuCapture(menu,"help"); }
    {
        ModMenu menu;
        menuRequire(menu.titleLabel.getText()=="Mod Editor", "Legacy mod activation screen remains");
        for(size_t i = 0; i < menu.mods.size(); ++i)
            if(menu.mods[i].name == "vanilla") menu.modListBox.setSelectedItem(static_cast<int>(i));
        menuRequire(!menu.editButton.isEnabled(), "Bundled mod can be edited without making a copy");
        menuCapture(menu,"mod-projects");
    }
    {
        auto& manager=ModManager::instance();manager.setActiveMod("dunecity");
        MapEditor editor;
        while(editor.pInterface->hasChildWindow()){editor.pInterface->closeChildWindow();editor.pInterface->processChildWindowOpenCloses();}
        editor.setMap(MapData(64,64,Terrain_Rock),MapInfo());
        editor.getMap()(0,0)=Terrain_Spice;
        auto& structures=editor.getStructureList(); auto& units=editor.getUnitList();
        structures.emplace_back(1,HOUSE_HARKONNEN,Structure_ZoneResidential,256,Coord(4,4));
        structures.emplace_back(2,HOUSE_HARKONNEN,Structure_Road,256,Coord(6,4));
        structures.emplace_back(3,HOUSE_HARKONNEN,Structure_TechCenter,256,Coord(8,4));
        structures.emplace_back(4,HOUSE_HARKONNEN,Structure_Refinery,256,Coord(12,4));
        structures.emplace_back(5,HOUSE_HARKONNEN,Structure_Wall,256,Coord(15,4));
        units.emplace_back(1,HOUSE_HARKONNEN,Unit_RocketTrike,256,Coord(4,12),0,GUARD);
        units.emplace_back(2,HOUSE_HARKONNEN,Unit_AmbientHelicopter,256,Coord(5,12),0,GUARD);
        units.emplace_back(3,HOUSE_HARKONNEN,Unit_Harvester,256,Coord(6,12),0,GUARD);
        const auto players=editor.getPlayers().size();
        auto plan=editor.planMapTypeConversion("vanilla");
        menuRequire(plan.removedStructureIDs.size()==3 && plan.removedUnitIDs.size()==2,"Vanilla conversion plan retains incompatible objects");
        menuRequire(structures.size()==5 && units.size()==3,"Planning conversion changed the map");
        auto cityPlan=editor.planMapTypeConversion("dunecity");
        menuRequire(cityPlan.removedStructureIDs.size()==1 && cityPlan.removedUnitIDs.size()==1,"City conversion retains Tornie-only objects");
        MapSettingsWindow options(&editor,HOUSE_HARKONNEN);
        options.mapTypeDropDownBox.setSelectedItem(0);options.updateMapTypeNote();
        options.centralScroll.scrollbar.setCurrentValue(180);
        menuRequire(options.getSize().x<=getRendererWidth() && options.getSize().y<=getRendererHeight(),"Map settings exceeds screen");
        menuCapture(options,"map-conversion-settings");
        options.onConvert();options.processChildWindowOpenCloses();
        auto* question=dynamic_cast<QstBox*>(options.pChildWindow);
        menuRequire(question!=nullptr,"Destructive conversion did not ask first");
        menuCapture(options,"map-conversion-confirmation");
        question->onButton(QSTBOX_BUTTON2);options.processChildWindowOpenCloses();
        menuRequire(structures.size()==5 && units.size()==3 && manager.getActiveModName()=="dunecity","Cancelled conversion changed the map or mod");
        options.onConvert();options.processChildWindowOpenCloses();
        question=dynamic_cast<QstBox*>(options.pChildWindow);menuRequire(question!=nullptr,"Conversion retry lost confirmation");
        question->onButton(QSTBOX_BUTTON1);options.processChildWindowOpenCloses();
        editor.refreshInterfaceIfNeeded();
        menuRequire(structures.size()==2 && units.size()==1 && editor.getMap()(0,0)==Terrain_Spice && editor.getPlayers().size()==players,"Conversion lost compatible content");
        menuRequire(manager.getActiveModName()=="vanilla" && !editor.pInterface->cityStructsVisible_ && editor.hasChangeSinceLastSave(),"Conversion did not switch palette or mark unsaved");
        const std::string path=MapCatalogue::directories()[1]+"converted-plain-"+std::getenv("MENU_PROBE_WIDTH")+".ini";
        editor.saveMap(path);INIFile saved(path);
        menuRequire(saved.getStringValue("BASIC","Mod")=="vanilla" && saved.getIntValue("BASIC","Version",0)==2,"Saving conversion lost category or format version");
        editor.undoLastOperation();editor.refreshInterfaceIfNeeded();
        menuRequire(structures.size()==5 && units.size()==3 && manager.getActiveModName()=="dunecity" && editor.pInterface->cityStructsVisible_,"Undo did not restore converted objects and mod");
        editor.redoLastOperation();editor.refreshInterfaceIfNeeded();
        menuRequire(structures.size()==2 && units.size()==1 && manager.getActiveModName()=="vanilla","Redo failed to reapply conversion");
        editor.undoLastOperation();editor.refreshInterfaceIfNeeded();
        editor.applyMapTypeConversion(editor.planMapTypeConversion("tornie"));editor.refreshInterfaceIfNeeded();
        menuRequire(manager.isTornieContentActive() && structures.size()==3 && units.size()==2,"Tornie conversion lost its own content or kept city objects");
        editor.applyMapTypeConversion(editor.planMapTypeConversion("dunecity"));editor.refreshInterfaceIfNeeded();
        menuRequire(manager.isCityModeActive() && structures.size()==2 && units.size()==1 && editor.pInterface->cityStructsVisible_,"Conversion to city did not switch palette");
        const std::string suffix=std::getenv("MENU_PROBE_WIDTH");
        const std::string cityName="City starter "+suffix;
        const std::string desertName="Desert starter "+suffix;
        const std::string cityPath=MapCatalogue::directories()[1]+cityName+".ini";
        editor.saveMap(cityPath);INIFile citySaved(cityPath);
        menuRequire(citySaved.getStringValue("BASIC","Name")==cityName && citySaved.getStringValue("BASIC","Mod")=="dunecity","Sparse city Save As lost its name or category");
        const std::string desertPath=MapCatalogue::directories()[1]+desertName+".ini";
        editor.saveMap(desertPath);INIFile desertSaved(desertPath);
        menuRequire(desertSaved.getStringValue("BASIC","Name")==desertName && desertSaved.getStringValue("BASIC","Mod")=="vanilla","Save As retained the old city name or inferred category from the active mod");
        const auto cityID=citySaved.getStringValue("Workshop","ID");
        const auto desertID=desertSaved.getStringValue("Workshop","ID");
        menuRequire(!cityID.empty() && cityID!=desertID && desertSaved.getIntValue("BASIC","MapVersion",0)==1,
                    "Save As did not fork map identity and revision history");
        editor.saveMap(desertPath);INIFile resaved(desertPath);
        menuRequire(resaved.getStringValue("Workshop","ID")==desertID && resaved.getIntValue("BASIC","MapVersion",0)==2,
                    "Ordinary save forked identity or lost revision history");
        INIFile immutableMeta(desertPath+".workshop.ini");
        immutableMeta.setBoolValue("Workshop","Immutable",true);immutableMeta.saveChangesTo(desertPath+".workshop.ini");
        bool refusedImmutable = false;
        try { editor.saveMap(desertPath); }
        catch(const std::runtime_error&) { refusedImmutable = true; }
        menuRequire(refusedImmutable, "Editor overwrote an immutable community map");
        const std::string forkPath=MapCatalogue::directories()[1]+desertName+" - copy.ini";
        editor.saveMap(forkPath);INIFile forked(forkPath);
        menuRequire(forked.getStringValue("Workshop","ID")!=desertID && forked.getIntValue("BASIC","MapVersion",0)==1,
                    "Saving a shared map as a user copy did not fork its identity");
    }
    // Exercise the real editor palette, scrolling, placement and map round trip.
    for(const std::string mod : {"vanilla", "dunecity"}) {
        menuRequire(ModManager::instance().setActiveMod(mod), "Editor mod unavailable");
        MapEditor editor;
        auto& ui = *editor.pInterface;
        while(ui.hasChildWindow()) { ui.closeChildWindow(); ui.processChildWindowOpenCloses(); }
        editor.setMap(MapData(64,64,Terrain_Rock), MapInfo());
        {
            // Without the retired online buttons the object pickers start right below
            // the house choice, with no empty sidebar row between them.
            const auto house=ui.windowWidget.getWidgetPosition(&ui.houseDropDownBox);
            ui.onModeButton(3);
            const auto picker=ui.windowWidget.getWidgetPosition(&ui.editorModeUnits_MainVBox);
            menuRequire(picker.y==house.y+ui.houseDropDownBox.getSize().y+1,"Editor sidebar leaves a gap above the pickers");
        }
        ui.onModeButton(3);
        ui.editorModeUnits_ScrollView.scrollbar.setCurrentValue(10000);
        menuRequire(ui.editorModeUnits_ScrollView.getSize().y>0,"Unit palette lost its scroll viewport");
        menuCapture(ui,"editor-units-"+mod);
        ui.onModeButton(2);
        menuRequire(ui.cityStructsVisible_ == (mod == "dunecity"), "City palette has wrong mod gating");
        menuRequire((ui.editorModeStructs_HBoxCityCivic.getParent() != nullptr) == (mod == "dunecity"),
                    "Civic buildings must appear only for city-capable mods");
        if(mod != "dunecity") continue;
        struct PaletteEntry { SymbolButton* button; HBox* row; int item; };
        const PaletteEntry entries[] = {
            {&ui.editorModeStructs_ZoneResidential, &ui.editorModeStructs_HBoxCityZones, Structure_ZoneResidential},
            {&ui.editorModeStructs_ZoneCommercial, &ui.editorModeStructs_HBoxCityZones, Structure_ZoneCommercial},
            {&ui.editorModeStructs_ZoneIndustrial, &ui.editorModeStructs_HBoxCityZones, Structure_ZoneIndustrial},
            {&ui.editorModeStructs_Road, &ui.editorModeStructs_HBoxCityInfra, Structure_Road},
            {&ui.editorModeStructs_NuclearPlant, &ui.editorModeStructs_HBoxCityInfra, Structure_NuclearPlant},
            {&ui.editorModeStructs_PoliceStation, &ui.editorModeStructs_HBoxCityCivic, Structure_PoliceStation},
            {&ui.editorModeStructs_Stadium, &ui.editorModeStructs_HBoxCityCivic, Structure_Stadium},
            {&ui.editorModeStructs_Airport, &ui.editorModeStructs_HBoxCityAirport, Structure_Airport},
        };
        auto& scroll = ui.editorModeStructs_ScrollView;
        int index = 0;
        for(const auto& entry : entries) {
            menuRequire(entry.button->pSymbolSurface.get() != nullptr, "Editor structure icon missing");
            const auto position = ui.editorModeStructs_VBox.getWidgetPosition(entry.row) + entry.row->getWidgetPosition(entry.button);
            menuRequire(position.x >= 0 && position.x + entry.button->getSize().x <= scroll.getContentWidth(),
                        "Editor building clipped horizontally");
            scroll.scrollbar.setCurrentValue(position.y);
            const int x = position.x + entry.button->getSize().x/2;
            const int y = position.y - scroll.scrollbar.getCurrentValue() + entry.button->getSize().y/2;
            menuRequire(y >= 0 && y < scroll.getSize().y, "Cannot scroll to city building");
            scroll.handleMouseLeft(x,y,true);
            scroll.handleMouseLeft(x,y,false);
            menuRequire(editor.currentEditorMode.itemID == entry.item && entry.button->getToggleState(),
                        "Editor building click selects wrong structure");
            editor.performMapEdit(2 + index*6, 4, false);
            menuRequire(editor.getStructureList().size() == static_cast<size_t>(++index), "City building cannot be placed");
        }
        menuCapture(ui, "editor-city-buildings");
        editor.undoLastOperation();
        menuRequire(editor.getStructureList().size() == 7, "City building undo failed");
        editor.redoLastOperation();
        menuRequire(editor.getStructureList().size() == 8, "City building redo failed");
        const std::string path = MapCatalogue::directories()[1] + "city-buildings-" + std::getenv("MENU_PROBE_WIDTH") + ".ini";
        editor.saveMap(path);
        editor.loadMap(path);
        menuRequire(editor.getStructureList().size() == 8, "City buildings lost in map round trip");
        for(size_t i=0; i<8; ++i)
            menuRequire(editor.getStructureList()[i].itemID == entries[i].item, "Saved city building changed identity");
        SDL_ClearError();
        editor.drawMap(screenborder, false);
        menuRequire(SDL_GetError()[0] == '\0', "Editor city map rendering failed");
    }
    ModManager::instance().setActiveMod("vanilla");
    {
        // The map editor only activates the chosen mod, so a bundled mod has
        // always been a legal selection here. Pin that it stayed that way.
        ModMenu menu(ModMenu::Purpose::MapEditor);
        int bundled = -1;
        for(size_t i = 0; i < menu.mods.size(); ++i)
            if(menu.mods[i].name == "vanilla") bundled = static_cast<int>(i);
        menuRequire(bundled >= 0, "Map editor mod list lost the bundled vanilla rules");
        menu.modListBox.setSelectedItem(bundled);
        menuRequire(menu.editButton.isEnabled(), "Map editor refuses a bundled working mod");
        menuRequire(menu.statusLabel.getText() == "The selected mod is used only for this editor session.",
                    "Map editor working-mod status copy changed");
        menuCapture(menu,"map-working-mod");
    }
    {
        // The asset editors inspect packaged sprites and keep render
        // preferences outside the mod payload, so the built-in Dune2R and
        // shared snapshots must open. Download/catalog writes stay refused by
        // Dune2RAssetManager itself, not by hiding the editor.
        ModMenu menu(ModMenu::Purpose::AssetEditors);
        menuRequire(menu.titleLabel.getText() == "Asset Editors - Choose Mod",
                    "Asset editor mod chooser changed identity");
        int dune2r = -1;
        for(size_t i = 0; i < menu.mods.size(); ++i) {
            menuRequire(ModManager::instance().getContentBase(menu.mods[i].name) == "Dune2R",
                        "Asset editors offered a mod that is not Dune2R content");
            if(menu.mods[i].name == "Dune2R") dune2r = static_cast<int>(i);
        }
        menuRequire(dune2r >= 0, "Asset editors cannot reach the built-in Dune2R mod");
        menu.modListBox.setSelectedItem(dune2r);
        menuRequire(menu.editButton.isEnabled(),
                    "Built-in Dune2R cannot open the asset editor, so its packs are unreachable");
        menuRequire(menu.statusLabel.getText()
                    == "Preview sprites, set render preferences and download asset packs into this mod.",
                    "Asset editor status copy does not describe asset inspection");
        menuCapture(menu,"asset-working-mod");

        // Same selection as a shared immutable version: still inspectable, and
        // the copy now has to say that downloads are disabled.
        const auto marker = std::filesystem::path(ModManager::instance().getModPath("Dune2R"))
                            / "workshop-revision.ini";
        struct Marker {
            std::filesystem::path path;
            ~Marker() { std::error_code code; std::filesystem::remove(path, code); }
        } immutableMarker{marker};
        { std::ofstream sidecar(marker); sidecar << "[Workshop]\nImmutable = true\n"; }
        menuRequire(std::filesystem::is_regular_file(marker), "Cannot write the shared-version fixture");
        menu.updateModDetails();
        menuRequire(menu.editButton.isEnabled(),
                    "A shared Dune2R version cannot be inspected in the asset editor");
        menuRequire(menu.statusLabel.getText()
                    == "Shared version: inspect sprites and set render preferences. Downloads stay disabled.",
                    "Shared asset-editor copy does not explain the download guard");
        { ModMenu source(ModMenu::Purpose::ModEditor);
          int shared = -1;
          for(size_t i = 0; i < source.mods.size(); ++i)
              if(source.mods[i].name == "Dune2R") shared = static_cast<int>(i);
          menuRequire(shared >= 0, "Mod editor list lost Dune2R");
          source.modListBox.setSelectedItem(shared);
          menuRequire(!source.editButton.isEnabled(),
                      "Bundled or shared Dune2R became editable mod source"); }
    }
    {
        // Automatic artwork readiness. Choosing the canonical Dune2R mod, or starting
        // with it restored from the profile, completes and verifies its published
        // artwork before a game is set up - no Asset Editor visit. This isolated
        // profile replaces the 384 MB shipped target with a small fixture catalog that
        // carries a newer monotonic version, so the real selection and start boundary
        // runs without downloading the published packs, and the older five-pack catalog
        // that production still serves online cannot replace the fixture either.
        namespace fs = std::filesystem;
        auto& mods = ModManager::instance();
        const fs::path dune2r = mods.getModPath("Dune2R");
        const fs::path bundledCatalog = dune2r / "asset-catalog.ini";
        const fs::path onlineCatalog = dune2r / "asset-catalog-online.ini";
        const fs::path probeUnit = dune2r / "graphics_hd" / "units" / "probeunit";
        const std::string shipped = readCompleteFile(bundledCatalog.string());
        menuRequire(shipped.find("\nVersion=") != std::string::npos,
                    "The shipped Dune2R catalog carries no monotonic version");

        const std::string fixtureVersion = "1891310979";
        // Two catalogued files with the same bytes: the missing one is completed from
        // the verified local copy, so the whole selection-to-start path runs with no
        // network request and no shipped pack download.
        const std::string artwork = "[Unit]\n; probe remastered artwork\n";
        const std::string digest = Dune2RAssetManager::sha256Bytes(artwork);
        const std::string length = std::to_string(artwork.size());
        auto writeFixtureCatalog = [&](const std::string& revision, const std::string& eastDigest,
                                       const std::string& eastLength) {
            std::ofstream catalog(onlineCatalog, std::ios::trunc);
            catalog << "[Catalog]\nSchema=1\nRevision=" << revision << "\nVersion=" << fixtureVersion
                    << "\nBaseURL=https://raw.githubusercontent.com/dunecity-project/dunecity/"
                    << revision << "/mods/Dune2R/graphics_hd/units\nPackCount=1\n"
                    << "[Pack.0]\nID=probe\nDisplayName=Probe artwork\nVariant=remastered\n"
                    << "Unit=probeunit\nFileCount=2\n"
                    << "File.0=unit.ini|" << length << "|" << digest << "\n"
                    << "File.1=atlases/idle/east.png|" << eastLength << "|" << eastDigest << "\n";
            catalog.close();
            menuRequire(static_cast<bool>(catalog), "Cannot write the readiness fixture catalog");
            // The modern bundle defines a required pack floor. Replace it too in
            // this isolated fixture; restore the shipping bundle at the end.
            fs::copy_file(onlineCatalog, bundledCatalog, fs::copy_options::overwrite_existing);
        };
        auto installFixtureArtwork = [&]() {
            fs::create_directories(probeUnit / "atlases" / "idle");
            fs::remove(probeUnit / "atlases" / "idle" / "east.png");
            std::ofstream payload(probeUnit / "unit.ini", std::ios::binary | std::ios::trunc);
            payload << artwork;
        };
        const fs::path mountMarker = dune2r / "graphics_hd" / "units" / ".mount-revision";
        const fs::path eastFile = probeUnit / "atlases" / "idle" / "east.png";

        {
            // Choosing the canonical remaster completes its artwork there and then.
            installFixtureArtwork();
            writeFixtureCatalog(std::string(40, '1'), digest, length);
            fs::remove(mountMarker);
            forgetDune2RArtworkReadiness();
            menuRequire(mods.setActiveMod("vanilla"), "Cannot start the artwork fixture on vanilla");
            auto readySetup = setup;
            readySetup.players = ChangeEventList{};
            CustomGameMenu browser(false, false, &readySetup);
            int choice = -1;
            for(size_t i = 0; i < browser.availableMods.size(); ++i)
                if(browser.availableMods[i].name == "Dune2R") choice = static_cast<int>(i);
            menuRequire(choice >= 0, "Dune2R is not offered in the custom game mod picker");
            menuRequire(!fs::exists(eastFile), "The incomplete artwork fixture was not set up");
            browser.modDropDown.setSelectedItem(choice, true);
            menuRequire(mods.getActiveModName() == "Dune2R", "Picking Dune2R did not activate it");
            menuRequire(!browser.hasChildWindow(), "Completing Dune2R artwork reported a problem");
            menuRequire(fs::exists(eastFile) && readCompleteFile(eastFile.string()) == artwork,
                        "Choosing Dune2R did not complete its missing artwork");
            menuRequire(fs::exists(mountMarker), "A completed install did not stamp the mount revision");
            menuCapture(browser, "dune2r-artwork-ready");
            browser.onNext();
            menuRequire(browser.retVal == MENU_SETUP_PLAYERS,
                        "A verified Dune2R artwork target did not reach player setup");
            menuRequire(readySetup.mods[readySetup.mod].name == "Dune2R",
                        "Player setup captured a different mod than the chosen remaster");
            Dune2RAssetManager started(dune2r.string());
            // The published catalog check ran once here. Online it still serves
            // production's older five packs, offline it fails; neither may replace this
            // newer target or remove a pack from it.
            menuRequire(started.getRevision() == std::string(40, '1')
                        && started.getCatalogVersion() == 1891310979ull
                        && started.getPacks().size() == 1,
                        "An older published catalog replaced the newer local artwork target");
            menuRequire(started.checkReadiness().complete,
                        "The game started against something other than a verified complete target");
        }

        // An unchanged target costs no further catalog request and no re-verification,
        // and no other mod is gated at all.
        const Uint32 cachedStart = SDL_GetTicks();
        menuRequire(ensureDune2RArtworkReady("Dune2R").ready, "Cached Dune2R readiness was lost");
        menuRequire(SDL_GetTicks() - cachedStart < 250,
                    "Readiness repeated its catalog check for an unchanged target");
        for(const char* other : {"vanilla", "dunecity", "Tornie"})
            menuRequire(ensureDune2RArtworkReady(other).ready
                        && ensureDune2RArtworkReady(other).message.empty(),
                        "A mod other than the canonical remaster was gated");

        {
            // The browser uses deferred work on one SDL thread. Exercise that exact
            // path natively, including cancellation with ALREADY COMPLETE artwork.
            for(const bool cooperative : {false, true}) {
                Dune2RReadinessMenu cancelled(std::make_unique<Dune2RAssetManager>(dune2r.string()),
                                             false, cooperative);
                cancelled.requestCancel();
                const auto deadline = SDL_GetTicks() + 30000;
                while(!cancelled.isSettled() && static_cast<Sint32>(deadline - SDL_GetTicks()) > 0) {
                    cancelled.update(); SDL_Delay(5);
                }
                menuRequire(cancelled.isFinished() && cancelled.wasCancelled() && !cancelled.isReady(),
                            "Cancelling a complete target still allowed a start");
            }
            fs::remove(eastFile);
            Dune2RReadinessMenu browserWork(std::make_unique<Dune2RAssetManager>(dune2r.string()),
                                           false, true);
            const auto deadline = SDL_GetTicks() + 30000;
            while(!browserWork.isSettled() && static_cast<Sint32>(deadline - SDL_GetTicks()) > 0) {
                browserWork.update(); SDL_Delay(5);
            }
            menuRequire(browserWork.isReady() && fs::exists(eastFile),
                        "Cooperative artwork download did not verify and finish");
            // The single-thread path also has to report between the files it
            // checksums; otherwise the browser tab stops drawing and stops taking
            // Cancel for the whole verification of the published target.
            menuRequire(browserWork.completedBytes.load() > 0
                        && browserWork.completedBytes.load() == browserWork.totalBytes.load(),
                        "Cooperative verification never reported its checked bytes");
        }

        {
            // Published artwork that changed but cannot be fetched is a retryable
            // failure, never a silent partial start, and the installed pack survives.
            const std::string published = "[Unit]\n; republished pose\n";
            writeFixtureCatalog(std::string(40, '2'), Dune2RAssetManager::sha256Bytes(published),
                                std::to_string(published.size()));
            forgetDune2RArtworkReadiness();
            Dune2RReadinessMenu menu(std::make_unique<Dune2RAssetManager>(dune2r.string()), false);
            menuRequire(!menu.isSettled(), "The readiness menu finished before it checked anything");
            const auto deadline = SDL_GetTicks() + 60000;
            while(!menu.isSettled() && static_cast<Sint32>(deadline - SDL_GetTicks()) > 0) {
                menu.update();
                SDL_Delay(5);
            }
            menuRequire(menu.isSettled() && !menu.isReady() && !menu.isFinished(),
                        "An unreachable artwork publisher did not stop at a retryable failure");
            SDL_Log("DUNE2R_ARTWORK_FAILURE: %s", menu.getMessage().c_str());
            for(const Widget* widget : {static_cast<const Widget*>(&menu.titleLabel),
                                        static_cast<const Widget*>(&menu.introLabel),
                                        static_cast<const Widget*>(&menu.statusLabel),
                                        static_cast<const Widget*>(&menu.progressBar),
                                        static_cast<const Widget*>(&menu.retryButton),
                                        static_cast<const Widget*>(&menu.cancelButton)}) {
                const auto* geometry = menu.windowWidget.getWidgetDataFromWidget(widget);
                menuRequire(geometry != nullptr
                            && geometry->position.x >= 0 && geometry->position.y >= 0
                            && geometry->position.x + geometry->size.x <= getRendererWidth()
                            && geometry->position.y + geometry->size.y <= getRendererHeight()
                            && geometry->size.y >= widget->getMinimumSize().y,
                            "The artwork readiness panel is clipped at this window size");
            }
            menuRequire(menu.retryButton.isEnabled() && menu.retryButton.isVisible(),
                        "A failed artwork step offered no retry");
            menuCapture(menu, "dune2r-artwork-failure");
            menuRequire(readCompleteFile((probeUnit / "unit.ini").string()) == artwork
                        && readCompleteFile(eastFile.string()) == artwork,
                        "A failed artwork replacement lost or changed the installed pack");
            menu.requestCancel();
            menuRequire(menu.isFinished() && menu.wasCancelled() && !menu.isReady(),
                        "Cancelling a failed artwork step did not return to the chooser");
        }

        {
            // Cancelling keeps the installed artwork and never reports a startable target.
            forgetDune2RArtworkReadiness();
            Dune2RReadinessMenu menu(std::make_unique<Dune2RAssetManager>(dune2r.string()), false);
            menu.requestCancel();
            const auto deadline = SDL_GetTicks() + 30000;
            while(!menu.isSettled() && static_cast<Sint32>(deadline - SDL_GetTicks()) > 0) {
                menu.update();
                SDL_Delay(5);
            }
            menuRequire(menu.isFinished() && menu.wasCancelled() && !menu.isReady(),
                        "A cancelled artwork check reported a ready target");
            menuRequire(readCompleteFile((probeUnit / "unit.ini").string()) == artwork
                        && readCompleteFile(eastFile.string()) == artwork,
                        "A cancelled artwork check changed the installed pack");
        }

        {
            // A pinned shared version is immutable: its exact revision arrives with the
            // shared revision, so readiness must neither write into it nor block it.
            const auto sidecar = dune2r / "workshop-revision.ini";
            { std::ofstream marker(sidecar); marker << "[Workshop]\nImmutable = true\n"; }
            forgetDune2RArtworkReadiness();
            const auto catalogWritten = fs::last_write_time(onlineCatalog);
            const auto artworkWritten = fs::last_write_time(eastFile);
            menuRequire(ensureDune2RArtworkReady("Dune2R").ready,
                        "A pinned shared version must not block its own game");
            menuRequire(fs::last_write_time(onlineCatalog) == catalogWritten
                        && fs::last_write_time(eastFile) == artworkWritten
                        && readCompleteFile(eastFile.string()) == artwork,
                        "Readiness wrote into an immutable shared version");
            fs::remove(sidecar);
        }

        {
            // Dune2R restored from the profile is gated at the start boundary too, with
            // the chooser never touched. Artwork that cannot even be checked shows a
            // retryable error instead of starting.
            forgetDune2RArtworkReadiness();
            for(const auto& damagedCatalog : {onlineCatalog, bundledCatalog}) {
                std::ofstream damaged(damagedCatalog, std::ios::trunc);
                damaged << "not a catalog";
            }
            menuRequire(mods.setActiveMod("Dune2R"), "Cannot restore Dune2R as the persisted choice");
            auto blockedSetup = setup;
            blockedSetup.players = ChangeEventList{};
            for(size_t i = 0; i < blockedSetup.mods.size(); ++i)
                if(blockedSetup.mods[i].name == "Dune2R") blockedSetup.mod = static_cast<int>(i);
            CustomGameMenu browser(false, false, &blockedSetup);
            menuRequire(browser.modDropDown.getSelectedIndex() >= 0
                        && browser.availableMods[browser.modDropDown.getSelectedIndex()].name == "Dune2R",
                        "The persisted Dune2R choice was not restored in the chooser");
            menuRequire(!browser.hasChildWindow(), "Opening the chooser already reported an artwork problem");
            browser.onNext();
            menuRequire(browser.retVal != MENU_SETUP_PLAYERS,
                        "A game started although the Dune2R artwork could not be checked");
            menuRequire(browser.hasChildWindow(), "Unreadable Dune2R artwork was refused silently");
            menuCapture(browser, "dune2r-artwork-blocked", true);
        }

        // Restore the profile: the shipped catalog, no fixture artwork, no online cache.
        { std::ofstream restored(bundledCatalog, std::ios::binary | std::ios::trunc); restored << shipped; }
        fs::remove(onlineCatalog);
        fs::remove_all(probeUnit);
        fs::remove_all(dune2r / "graphics_hd" / "units" / "probeunit.download");
        fs::remove(dune2r / "graphics_hd" / "units" / ".mount-revision");
        menuRequire(readCompleteFile(bundledCatalog.string()) == shipped,
                    "The shipped Dune2R catalog was not restored");
        forgetDune2RArtworkReadiness();
        menuRequire(mods.setActiveMod("vanilla"), "Cannot restore vanilla after the artwork fixture");
    }
    {
        const std::string draft = "Workshop UI Probe";
        auto& manager = ModManager::instance();
        std::filesystem::remove_all(manager.getModPath(draft));
        menuRequire(manager.createMod(draft, "vanilla"), "Cannot create editor working copy");
        const auto path = manager.getModPath(draft);
        INIFile metadata(path + "/mod.ini");
        metadata.setStringValue("Test Metadata", "Preserved", "yes");
        menuRequire(metadata.saveChangesTo(path + "/mod.ini"), "Cannot write preservation fixture");
        ModEditorMenu menu(draft);
        menuRequire(menu.saveButton.isEnabled(), "Real mod editor did not load configuration");
        const auto* titleGeometry = menu.windowWidget.getWidgetDataFromWidget(&menu.titleLabel);
        const auto* nameGeometry = menu.windowWidget.getWidgetDataFromWidget(&menu.nameText);
        menuRequire(titleGeometry && nameGeometry && titleGeometry->position.y >= 16
            && titleGeometry->position.y+titleGeometry->size.y <= nameGeometry->position.y
            && menu.titleLabel.getSize().y >= menu.titleLabel.getMinimumSize().y,
            "Mod editor title is clipped or overlaps the first field");
        menuCapture(menu,"mod-editor");
        bool foundNumeric = false;
        for(size_t section = 0; section < menu.sections.size() && !foundNumeric; ++section) {
            menu.sectionChoice.setSelectedItem(static_cast<int>(section));
            for(size_t key = 0; key < menu.keys.size(); ++key) {
                menu.keyChoice.setSelectedItem(static_cast<int>(key));
                if(menu.valueType != ModEditorMenu::ValueType::Integer) continue;
                const std::string original = menu.valueText.getText();
                menu.valueText.setText("nan");
                menuRequire(!menu.applyValue(), "Mod editor accepted a non-finite numeric setting");
                menu.closeChildWindow(); menu.processChildWindowOpenCloses();
                menu.valueText.setText("1");
                menuRequire(menu.applyValue(), "Mod editor rejected a valid integer");
                INIFile disk(path + "/ObjectData.ini");
                menuRequire(disk.getStringValue(menu.sections[section], menu.keys[key]) == original,
                    "Editing a property wrote to disk before Save");
                foundNumeric = true; break;
            }
        }
        menuRequire(foundNumeric, "Mod editor exposes no editable numeric unit stats");
        menu.nameText.setText("Workshop UI Edited");
        menu.save();
        menuRequire(!menu.modified, "Save did not persist the mod draft");
        INIFile savedMetadata(path + "/mod.ini");
        menuRequire(savedMetadata.getStringValue("Test Metadata", "Preserved") == "yes",
                    "Mod metadata save discarded unrelated sections");
        const auto revision = Workshop::saveMod(draft);
        menu.save();
        menuRequire(Workshop::saveMod(draft).version == revision.version,
                    "Unchanged editor Save allocated another version");
        menuCapture(menu,"mod-editor-saved");
        // Copies and cached installs must carry full nested assets, not just
        // configuration files. This also exercises the Android-compatible
        // file-by-file staging path used by Workshop installation.
        const std::string nested = "graphics_skins/Probe/nested/sprite.bin";
        std::filesystem::create_directories(std::filesystem::path(path)/"graphics_skins/Probe/nested");
        { std::ofstream asset(std::filesystem::path(path)/nested,std::ios::binary); asset << "nested authored sprite bytes"; }
        const auto withAssets = Workshop::saveMod(draft);
        const auto installed = Workshop::installMod(withAssets);
        Workshop::store().verifyDirectory(withAssets,manager.getModPath(installed));
        auto hasChoice = [&](const std::string& name) {
            const auto choices = manager.listModChoices();
            return std::any_of(choices.begin(), choices.end(), [&](const auto& mod) { return mod.name == name; });
        };
        menuRequire(!hasChoice(installed) && hasChoice(draft), "Identical draft and snapshot are duplicated");
        { std::ofstream asset(std::filesystem::path(path)/nested,std::ios::binary); asset << "changed authored sprite bytes"; }
        menuRequire(hasChoice(installed) && hasChoice(draft), "Changed draft hid a distinct saved revision");
        { std::ofstream asset(std::filesystem::path(path)/nested,std::ios::binary); asset << "nested authored sprite bytes"; }
        const std::string copiedDraft = "Workshop Nested Copy Probe";
        std::filesystem::remove_all(manager.getModPath(copiedDraft));
        menuRequire(manager.createMod(copiedDraft,installed), "Cannot make editable copy of a cached revision");
        const auto copiedPath = std::filesystem::path(manager.getModPath(copiedDraft));
        std::ifstream copiedAsset(copiedPath/nested,std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(copiedAsset)),std::istreambuf_iterator<char>());
        menuRequire(bytes=="nested authored sprite bytes", "Workshop copy lost nested authored assets");
        const auto copied = Workshop::saveMod(copiedDraft);
        menuRequire(copied.id!=withAssets.id && copied.base==withAssets.base,
                    "Editable copy reused the immutable original's identity or lost its content base");
        menuRequire(!INIFile((copiedPath/"workshop-revision.ini").string()).getBoolValue("Workshop","Immutable",false),
                    "Editable copy inherited immutable download metadata");
    }
    {
        // Exercise the actual LAN unpacker with a receiver that has neither the
        // installed alias nor its cached revision. No public server is involved.
        namespace fs = std::filesystem;
        auto& manager = ModManager::instance();
        const std::string draft = "Workshop LAN Probe";
        const auto draftPath = fs::path(manager.getModPath(draft));
        const auto previousMod = manager.getActiveModName();
        menuRequire(std::getenv("DUNECITY_USERDIR") != nullptr,
                    "LAN import probe requires the isolated user profile");
        const auto profile = fs::weakly_canonical(std::getenv("DUNECITY_USERDIR"));
        menuRequire(fs::weakly_canonical(draftPath.parent_path()).parent_path() == profile,
                    "LAN import fixture escaped the isolated profile");
        fs::remove_all(draftPath);
        menuRequire(manager.createMod(draft, "vanilla"), "Cannot create LAN revision fixture");
        const std::string assetPath = "graphics/probe-asset.bin";
        const std::string assetBytes = "unpublished custom sprite bytes";
        fs::create_directories(draftPath / "graphics");
        { std::ofstream file(draftPath / assetPath, std::ios::binary); file << assetBytes; }
        const auto revision = Workshop::saveMod(draft);
        const auto alias = Workshop::installMod(revision);
        const auto installed = fs::path(manager.getModPath(alias));
        const auto cached = Workshop::store().root() / "revisions" / revision.hash;
        const auto backup = Workshop::store().root() / (".probe-backup-" + revision.hash);
        struct Cleanup {
            std::function<void()> run;
            ~Cleanup() { try { run(); } catch(const std::exception& error) { SDL_Log("LAN fixture cleanup: %s", error.what()); } }
        } cleanup{[&] {
            manager.setActiveMod(previousMod);
            fs::remove_all(installed);
            fs::remove_all(backup);
            fs::remove_all(draftPath);
            for(const auto& item : Workshop::store().list("mod"))
                if(item.id == revision.id) fs::remove_all(Workshop::store().root() / "revisions" / item.hash);
        }};
        menuRequire(Workshop::activateModRevision(revision.hash), "Cannot activate LAN source snapshot");
        const auto* activeSurface = pGFXManager->objPic[ObjPic_Tank_Base][HOUSE_HARKONNEN][0].get();
        menuRequire(activeSurface != nullptr, "Immutable activation fixture has no resident tank surface");
        menuRequire(Workshop::activateModRevision(revision.hash)
                    && pGFXManager->objPic[ObjPic_Tank_Base][HOUSE_HARKONNEN][0].get() == activeSurface,
                    "Reactivating the same verified immutable revision rebuilt its object graphics");
        { std::ofstream file(installed / assetPath, std::ios::binary); file << "altered installed asset"; }
        const bool rejectedActiveTamper = !Workshop::activateModRevision(revision.hash);
        { std::ofstream file(installed / assetPath, std::ios::binary); file << assetBytes; }
        menuRequire(rejectedActiveTamper && manager.getActiveModName() == alias,
                    "An already-active immutable revision bypassed installed-byte verification");
        menuRequire(Workshop::activateModRevision(revision.hash)
                    && pGFXManager->objPic[ObjPic_Tank_Base][HOUSE_HARKONNEN][0].get() == activeSurface,
                    "Verified reactivation after tamper restoration rebuilt object graphics");
        SDL_Log("MENU_PROBE_IMMUTABLE_REACTIVATION_PASS: resident graphics retained and active tampering rejected");
        const auto legacyChecksum = manager.getEffectiveChecksums().combined;
        INIFile pointer((installed / "workshop-revision.ini").string());
        menuRequire(Workshop::unhex(pointer.getStringValue("Workshop", "Manifest", "")) == revision.manifest,
                    "LAN source sidecar omitted the complete manifest");
        std::vector<std::pair<std::string, std::string>> files;
        for(const auto& entry : fs::recursive_directory_iterator(installed)) if(entry.is_regular_file()) {
            const auto name = fs::relative(entry.path(), installed).generic_string();
            if(name != ".dunecity-managed") files.emplace_back(name, readCompleteFile(entry.path().string()));
        }
        std::sort(files.begin(), files.end());
        const auto package = [&](bool tamperAsset) {
            std::string bytes;
            const auto integer = [&](uint32_t value) { bytes.append(reinterpret_cast<const char*>(&value), sizeof(value)); };
            integer(static_cast<uint32_t>(files.size()));
            for(const auto& [name, original] : files) {
                auto contents = original;
                if(tamperAsset && name == assetPath) contents[0] ^= 1;
                integer(static_cast<uint32_t>(name.size())); bytes += name;
                integer(static_cast<uint32_t>(contents.size())); bytes += contents;
            }
            return bytes;
        };
        const auto valid = package(false), altered = package(true);
        menuRequire(valid.size() < MAX_MOD_TRANSFER_SIZE, "LAN test fixture exceeds the bounded peer transfer");
        menuRequire(manager.setActiveMod("vanilla"), "Cannot release the LAN source alias");
        fs::remove_all(installed);
        fs::rename(cached, backup);
        menuRequire(!fs::exists(installed) && !fs::exists(cached), "LAN receiver was not empty");
        menuRequire(!manager.saveReceivedMod(alias, altered, legacyChecksum),
                    "LAN accepted altered sprite bytes with matching legacy INI checksums");
        menuRequire(!fs::exists(installed) && !fs::exists(cached),
                    "Rejected LAN data became an installed or cached revision");
        menuRequire(manager.saveReceivedMod(alias, valid, legacyChecksum),
                    "LAN could not import an unpublished complete revision offline");
        const auto received = Workshop::store().get(revision.hash);
        menuRequire(received.hash == revision.hash && received.version == revision.version
                    && received.base == revision.base && received.manifest == revision.manifest,
                    "LAN import changed the pinned identity, version or engine base");
        menuRequire(Workshop::activateModRevision(revision.hash), "LAN imported revision could not activate");
        menuRequire(manager.getContentBase(alias) == "vanilla"
                    && manager.getEffectiveChecksums().combined == legacyChecksum
                    && readCompleteFile((installed / assetPath).string()) == assetBytes,
                    "LAN imported revision lost its engine identity, rules or sprite asset");
        // A second poisoned transfer cannot replace a previously verified revision.
        menuRequire(!manager.saveReceivedMod(alias, altered, legacyChecksum),
                    "LAN overwrote an installed revision with altered full-package content");
        menuRequire(Workshop::saveMod(alias).hash == revision.hash
                    && readCompleteFile((installed / assetPath).string()) == assetBytes,
                    "Rejected LAN replacement damaged the verified local revision");
        SDL_Log("MENU_PROBE_LAN_REVISION_PASS: offline full-package import and asset tamper rejection");
    }
    {
        // The mod chooser no longer offers a catalogue download; its status line
        // takes the whole row and every control stays on screen.
        ModMenu menu;
        const auto* layout=&menu.windowWidget;
        for(const auto& data:layout->containedWidgets) {
            menuRequire(data.position.x>=0 && data.position.y>=0 && data.position.x+data.size.x<=menu.getSize().x
                && data.position.y+data.size.y<=menu.getSize().y,"Mod chooser control outside screen");
            if(auto* button=dynamic_cast<TextButton*>(data.pWidget))
                menuRequire(button->getText().find("metaserver")==std::string::npos,"Mod chooser still offers the metaserver");
        }
        menuCapture(menu,"mod-chooser");
    }
    {
        // Receiving the first map must work before any editor or map browser has
        // created the destination directory (including a fresh browser profile).
        namespace fs = std::filesystem;
        menuRequire(std::getenv("DUNECITY_USERDIR") != nullptr, "Fresh map test needs an isolated profile");
        const auto directory = fs::path(std::getenv("DUNECITY_USERDIR"))/"maps/multiplayer";
        const auto backup = fs::path(directory.string()+".probe-backup");
        const bool existed = fs::exists(directory);
        if(existed) fs::rename(directory,backup);
        struct Restore {
            fs::path directory, backup; bool existed;
            ~Restore() { std::error_code e; fs::remove_all(directory,e); if(existed) fs::rename(backup,directory,e); }
        } restore{directory,backup,existed};
        const std::string data="[BASIC]\nName=First shared map\n";
        const auto mod=Workshop::saveMod("vanilla");
        const auto source=Workshop::saveMapData("First shared map.ini",data,mod.hash);
        const auto received=Workshop::receiveMap("First shared map.ini",data,source.hash,source.manifest,source.version);
        const auto installed=Workshop::installMap(received);
        menuRequire(fs::is_directory(directory) && readCompleteFile(installed)==data,
                    "First received map did not create its destination or preserve bytes");
        menuRequire(fs::exists(installed+".workshop.ini"), "First received map lost revision metadata");
        menuRequire(Workshop::installMap(received)==installed,
                    "Downloading the same map again changed its destination");
        fs::remove(installed+".workshop.ini");
        const auto separate=Workshop::installMap(received);
        menuRequire(separate!=installed && readCompleteFile(installed)==data
                    && readCompleteFile(separate)==data,
                    "A same-name local map without metadata was overwritten");
    }
    {
        // A guest that has never played the host's mod receives the map first: the join
        // resolves - and if necessary downloads - that mod only after the lobby opens, and
        // the packet handler must not wait for it. This drives the real SENDGAMEINFO path
        // with the dependency genuinely absent from the local store.
        namespace fs = std::filesystem;
        auto& manager = ModManager::instance();
        menuRequire(std::getenv("DUNECITY_USERDIR") != nullptr,
                    "Fresh guest probe requires the isolated user profile");
        const std::string draft = "Workshop Guest Probe";
        const auto draftPath = fs::path(manager.getModPath(draft));
        const auto previousMod = manager.getActiveModName();
        fs::remove_all(draftPath);
        menuRequire(manager.createMod(draft,"vanilla"),"Cannot create the host's mod fixture");
        const auto mod = Workshop::saveMod(draft);
        const std::string data = "[BASIC]\nName=Fresh guest map\n";
        const auto source = Workshop::saveMapData("Fresh guest map.ini",data,mod.hash);
        const auto root = Workshop::store().root();
        const auto cachedMod = root/"revisions"/mod.hash;
        const auto held = root/(".probe-guest-"+mod.hash);
        const auto installed = (fs::path(std::getenv("DUNECITY_USERDIR"))/"maps/multiplayer"
                                /"Fresh guest map.ini").string();
        struct Cleanup {
            std::function<void()> run;
            ~Cleanup() { try { run(); } catch(const std::exception& error) { SDL_Log("Fresh guest cleanup: %s", error.what()); } }
        } cleanup{[&] {
            manager.setActiveMod(previousMod);
            std::error_code code;
            fs::remove_all(manager.getModPath("ws-"+mod.hash),code);
            fs::remove_all(held,code); fs::remove_all(draftPath,code);
            fs::remove(installed,code); fs::remove(installed+".workshop.ini",code);
            for(const auto& item : Workshop::store().list("mod"))
                if(item.id==mod.id) fs::remove_all(root/"revisions"/item.hash,code);
            for(const auto& item : Workshop::store().list("map"))
                if(item.id==source.id) fs::remove_all(root/"revisions"/item.hash,code);
        }};
        // Become that guest: the map arrives inside the packet, the mod does not exist here.
        fs::rename(cachedMod,held);
        fs::remove_all(root/"revisions"/source.hash);
        { std::error_code code; fs::remove(installed,code); fs::remove(installed+".workshop.ini",code); }
        menuRequire(!fs::exists(cachedMod),"The guest fixture still holds the host's mod revision");

        struct Peer final : GamePayloadPeer {
            int refusals=0; std::string reason, value="host";
            Uint32 clientId() const override {return 1;}
            const std::string& name() const override {return value;}
            bool nameAssigned() const override {return true;}
            bool bindName(const std::string&) override {return false;}
            bool isHostPeer() const override {return true;}
            void refuse(const char* text) override {++refusals; reason = text?text:"";}
            void replyConfigHash() override {}
            std::string& gameVersion() override {return value;}
            std::string& quantBotConfigHash() override {return value;}
            std::string& objectDataHash() override {return value;}
            std::string& modRevisionHash() override {return value;}
            void disconnectWithCause(int) override {++refusals;}
        } peer;
        int accepted=0;
        std::unique_ptr<GameInitSettings> joined;
        const std::function<void(const GameInitSettings&,const ChangeEventList&)> receive=
            [&](const GameInitSettings& init,const ChangeEventList&) {
                joined=std::make_unique<GameInitSettings>(init); ++accepted;
            };
        GamePayloadContext context; context.isHost=false; context.allowMapWrite=true;
        NetworkSessionCallbacks callbacks; callbacks.onReceiveGameInfo=&receive;
        const auto host=[&](const std::string& bytes,const std::string& modHash,const std::string& manifest) {
            GameInitSettings hosted("Fresh guest map.ini",bytes,"Fresh guest probe",false,settings.gameOptions);
            // The host announces its own mod, which this guest has neither installed nor cached.
            hosted.setModIdentity(draft,"");
            hosted.setModRevision(modHash,mod.version);
            hosted.setMapRevision(source.hash,source.version,manifest);
            OMemoryStream out; out.open(); hosted.save(out); ChangeEventList().save(out);
            IMemoryStream in(out.getData(),static_cast<int>(out.getDataLength()));
            GamePayloadRouter::handle(NETWORKPACKET_SENDGAMEINFO,in,peer,context,callbacks);
        };

        host(data,mod.hash,source.manifest);
        const std::string refusal = "A guest without the host's mod refused the shared map: "+peer.reason;
        menuRequire(peer.refusals==0 && accepted==1,refusal.c_str());
        menuRequire(joined && joined->getMapRevisionHash()==source.hash,
                    "The accepted setup lost the host's map revision");
        menuRequire(readCompleteFile(installed)==data,"The received map was not installed for the guest");
        menuRequire(fs::exists(installed+".workshop.ini"),"The received map lost its revision metadata");
        {
            INIFile metadata(installed+".workshop.ini");
            menuRequire(metadata.getStringValue("Workshop","Hash","")==source.hash,
                        "Guest metadata does not pin the received map revision");
            menuRequire(metadata.getStringValue("Workshop","Mod","").empty(),
                        "Guest recorded a dependency name it never received");
        }
        menuRequire(!fs::exists(cachedMod),"Receiving a map invented the missing mod revision");
        // Exact content and dependency checks are unchanged: altered bytes and a map pinned
        // to another mod revision are still refused, and neither touches the verified copy.
        host(data+"Altered=1\n",mod.hash,source.manifest);
        menuRequire(peer.refusals==1 && accepted==1,"Altered map bytes reached the lobby");
        host(data,std::string(64,'a'),source.manifest);
        menuRequire(peer.refusals==2 && accepted==1,"A map pinned to another mod revision was accepted");
        menuRequire(readCompleteFile(installed)==data && fs::exists(installed+".workshop.ini"),
                    "A refused payload damaged the verified received map");

        // The mod arrives afterwards, as the lobby's own resolution does it.
        fs::rename(held,cachedMod);
        menuRequire(Workshop::saveMod(draft).hash==mod.hash,
                    "The mod that arrived later is not the revision the map was pinned to");
        auto resolved=*joined;
        WorkshopGameContent::resolveMod(resolved,false);
        menuRequire(manager.getActiveModName()=="ws-"+mod.hash,
                    "The guest did not activate the host's mod revision once it was available");
        menuRequire(Workshop::installMap(Workshop::store().get(source.hash))==installed,
                    "Reinstalling the received map moved it");
        INIFile refreshed(installed+".workshop.ini");
        menuRequire(refreshed.getStringValue("Workshop","Mod","")==mod.base,
                    "The resolved dependency was not recorded for the catalogue");
        menuRequire(readCompleteFile(installed)==data,"Recording the dependency changed the map");
        SDL_Log("MENU_PROBE_FRESH_GUEST_PASS: received map installs without its mod, keeps exact "
                "content checks and records the dependency once the mod resolves");
    }
    { DisplayMenu menu;menuCapture(menu,"display"); }
    {
        auto rules=settings.gameOptions;
        GameOptionsWindow menu(rules);
        menuRequire(!menu.originalUnitDamageCheckbox.isChecked(), "Original damage must default off");
        menuRequire(!menu.damageLowersLandValueCheckbox.isChecked(), "Damage Lowers Land Value must default off");
        menuRequire(menu.mountainSceneryCheckbox.isChecked(), "Mountain Scenery must default on");
        menuRequire(menu.unpoweredZonesVacateCheckbox.isChecked(), "Unpowered Zones Vacate must default on");
        menuRequire(menu.planBuildingSitesCheckbox.isChecked(), "Plan building sites must default on");
        menuRequire(menu.vbox.getMinimumSize().x <= menu.getSize().x && menu.vbox.getMinimumSize().y <= menu.getSize().y
                    && menu.getSize().x <= getRendererWidth() && menu.getSize().y <= getRendererHeight(),
                    "Game Rules window content does not fit the window or the screen");
        menu.concreteRequiredCheckbox.setChecked(false);
        menu.maxConstructionYardsOverrideCheckbox.setChecked(true);
        menu.maxConstructionYardsOverrideTextBox.setVisible(true);
        menu.maxConstructionYardsOverrideTextBox.setValue(2);
        menuCapture(menu,"game-rules");
        menu.originalUnitDamageCheckbox.setChecked(true);
        menu.damageLowersLandValueCheckbox.setChecked(true);
        menu.mountainSceneryCheckbox.setChecked(false);
        menu.unpoweredZonesVacateCheckbox.setChecked(false);
        menu.planBuildingSitesCheckbox.setChecked(false);
        menu.originalUnitDamageCheckbox.bHover = true;
        menu.originalUnitDamageCheckbox.tooltipLastMouseMotion = SDL_GetTicks() - 1000;
        drawnMouseX = getRendererWidth() - 12;
        drawnMouseY = getRendererHeight() - 12;
        menuCapture(menu, "game-rules-damage-tooltip", true);
        const auto tooltipBounds = menu.originalUnitDamageCheckbox.explanationBounds;
        menuRequire(tooltipBounds.w > 0 && tooltipBounds.h > 0
                    && tooltipBounds.x >= 0 && tooltipBounds.y >= 0
                    && tooltipBounds.x + tooltipBounds.w <= getRendererWidth()
                    && tooltipBounds.y + tooltipBounds.h <= getRendererHeight(),
                    "Damage explanation overlay extends outside the viewport");
        menu.onOK();
        menuRequire(menu.getGameOptions().originalUnitDamage, "Original damage checkbox did not save selection");
        menuRequire(menu.getGameOptions().damageLowersLandValue, "Damage Lowers Land Value checkbox did not save selection");
        menuRequire(!menu.getGameOptions().mountainScenery, "Mountain Scenery checkbox did not save selection");
        menuRequire(!menu.getGameOptions().unpoweredZonesVacate, "Unpowered Zones Vacate checkbox did not save selection");
        menuRequire(!menu.getGameOptions().planBuildingSites, "Plan building sites checkbox did not save selection");
        auto savedRules = menu.getGameOptions();
        GameOptionsWindow reopened(savedRules);
        menuRequire(reopened.originalUnitDamageCheckbox.isChecked(), "Original damage selection lost on reopening");
        menuRequire(reopened.damageLowersLandValueCheckbox.isChecked(), "Damage Lowers Land Value selection lost on reopening");
        menuRequire(!reopened.mountainSceneryCheckbox.isChecked(), "Mountain Scenery selection lost on reopening");
        menuRequire(!reopened.unpoweredZonesVacateCheckbox.isChecked(), "Unpowered Zones Vacate selection lost on reopening");
        menuRequire(!reopened.planBuildingSitesCheckbox.isChecked(), "Plan building sites selection lost on reopening");
        INIFile config(false, "Damage rule fixture");
        for(const auto* section : {"Game Options", "Game Options dunecity", "Game Options dune2r"}) {
            writeGameOptionsToConfig(config, section, savedRules);
            SettingsClass::GameOptionsClass loaded;
            applyGameOptionsFromConfig(config, section, loaded);
            menuRequire(loaded.originalUnitDamage, "Original damage preference did not round-trip through INI");
            menuRequire(loaded.damageLowersLandValue, "Damage Lowers Land Value preference did not round-trip through INI");
            menuRequire(!loaded.mountainScenery, "Mountain Scenery preference did not round-trip through INI");
            menuRequire(!loaded.unpoweredZonesVacate, "Vacancy preference did not round-trip through INI");
            menuRequire(!loaded.planBuildingSites, "Plan building sites preference did not round-trip through INI");
            loaded.originalUnitDamage = false;
            loaded.damageLowersLandValue = false;
            loaded.mountainScenery = true;
            loaded.unpoweredZonesVacate = true;
            loaded.planBuildingSites = true;
            writeGameOptionsToConfig(config, section, loaded);
            applyGameOptionsFromConfig(config, section, savedRules);
            menuRequire(!savedRules.originalUnitDamage, "Original damage preference could not be cleared");
            menuRequire(!savedRules.damageLowersLandValue, "Damage Lowers Land Value preference could not be cleared");
            menuRequire(savedRules.mountainScenery, "Mountain Scenery preference could not be restored");
            menuRequire(savedRules.unpoweredZonesVacate, "Vacancy preference could not be restored");
            menuRequire(savedRules.planBuildingSites, "Plan building sites preference could not be restored");
            savedRules.originalUnitDamage = true;
            savedRules.damageLowersLandValue = true;
            savedRules.mountainScenery = false;
            savedRules.unpoweredZonesVacate = false;
            savedRules.planBuildingSites = false;
        }
        menuRequire(!menu.getGameOptions().concreteRequired,"Concrete checkbox did not disable requirements");
        menuRequire(menu.getGameOptions().maximumNumberOfConstructionYardsOverride == 2, "Yard limit UI did not save selection");
    }
    verifyResearchPaceMenus(setup);
    {
        auto& mods = ModManager::instance();
        const auto previousActive = mods.getActiveModName();
        CustomGameMenu browser(false, false, &setup);
        const int previousChoice = browser.modDropDown.getSelectedIndex();
        const std::pair<const char*, const char*> community[] = {
            {"community-93d3ab43ccc64ade", "93d3ab43ccc64ade50a3f8a75e934949611e5f36cf0979b5f4a96c43dcf22e57"},
            {"community-c8baed9d35d53315", "c8baed9d35d533150d088e304e674a372579c8c6efbaf95850d529fbc51e6a28"},
            {"new", "4a2905f3b397951725fc937185d3ad6cbcc0018f60c02db81aefd44031385bf7"}
        };
        for(const auto& [name, revision] : community) {
            int choice = -1;
            for(size_t i = 0; i < browser.availableMods.size(); ++i)
                if(browser.availableMods[i].name == name) choice = static_cast<int>(i);
            menuRequire(choice >= 0, "Bundled community mod is missing from the game mod chooser");
            browser.modDropDown.setSelectedItem(choice, true);
            menuRequire(mods.getActiveModName() == name, "Community mod choice did not activate its rules/assets");
            menuRequire(!OnlineModPolicy::approved(name), "Community upload acquired built-in approval");
            menuRequire(OnlineModPolicy::fingerprint() == revision, "Community mod lost its exact catalogue identity");
            menuCapture(browser, "community-mod-" + std::string(name));
            SDL_Log("COMMUNITY_MOD_MENU_PASS: %s revision=%s", name, revision);
        }
        if(previousChoice >= 0) browser.modDropDown.setSelectedItem(previousChoice, true);
        menuRequire(mods.setActiveMod(previousActive), "Community chooser could not restore the previous active mod");
    }
    SDL_Log("MENU_PROBE_PASS: home, campaign retry, mission ranges, custom roster, online transition, settings validation and rendering");
    return MENU_QUIT_DEFAULT;
}
