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

#include <Menu/MainMenu.h>
#include <Menu/PlaySetup.h>
#include <GUI/MsgBox.h>
#include <Achievements/AchievementEvents.h>
#include <Achievements/AchievementManager.h>
#include <GUI/dune/AchievementsWindow.h>

#include <globals.h>
#include <main.h>
#include <misc/WebRuntime.h>
#include <FileClasses/INIFile.h>

#include <FileClasses/Cpsfile.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/FontManager.h>
#include <FileClasses/Palfile.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/music/MusicPlayer.h>

#include <MapEditor/MapEditor.h>

#include <Menu/SinglePlayerMenu.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Menu/CrossplayMenu.h>
#include <Menu/MultiPlayerMenu.h>
#include <Menu/OptionsMenu.h>
#include <Menu/DisplayMenu.h>
#include <misc/MenuLayout.h>
#include <misc/DisplayVersion.h>
#include <misc/MenuPalette.h>
#include <misc/MobilePlatform.h>
#include <Menu/ModMenu.h>
#include <Menu/Dune2REditorMenu.h>
#include <Menu/AboutMenu.h>
#include <Menu/HowToPlayMenu.h>
#ifdef DUNECITY_AGENT_SEAT
#include <Menu/AIModelsMenu.h>
#endif

#include <GUI/QstBox.h>
#include <GUI/dune/LanguageWindow.h>
#include <misc/DiscordManager.h>
#include <misc/StartLink.h>
#include <misc/fnkdat.h>
#include <mod/ModManager.h>
#include <mod/ModInfo.h>
#include <config.h>

#include <algorithm>
#include <initializer_list>
#include <cstdio>
#include <cctype>
#include <fstream>
#include <vector>

namespace {
// Marker file under the user config dir. Once written, the first-launch
// mod tip ("how to choose Dune City and other mods") is suppressed forever.
std::string firstLaunchMarkerPath() {
    char tmp[FILENAME_MAX];
    if (fnkdat("dunecity-first-launch.done", tmp, FILENAME_MAX,
               FNKDAT_USER | FNKDAT_CREAT) < 0) {
        return std::string();
    }
    return std::string(tmp);
}

bool firstLaunchMarkerExists() {
    const std::string p = firstLaunchMarkerPath();
    if (p.empty()) return true; // fail closed: don't pester
    FILE* f = std::fopen(p.c_str(), "rb");
    if (f == nullptr) return false;
    std::fclose(f);
    return true;
}

void writeFirstLaunchMarker() {
    const std::string p = firstLaunchMarkerPath();
    if (p.empty()) return;
    std::ofstream out(p);
    out << "Dune City " << VERSION << "\n";
}

class ModesMenu final : public MenuBase {
public:
    explicit ModesMenu(bool editors = false) {
        setBackground(pGFXManager->getUIGraphic(UI_MenuBackground));
        resize(getTextureSize(pGFXManager->getUIGraphic(UI_MenuBackground)));
        setWindowWidget(&content);
        title.setText(editors ? _("Editors") : _("Extras"));
        title.setTextFontSize(22);
        title.setAlignment(Alignment_HCenter);
        const int width = std::min(560, getSize().x - 48);
        const int x = (getSize().x - width) / 2;
        const bool showAchievements = !editors && ModManager::instance().isTornieFamilyContentActive();
        if(showAchievements) AchievementEvents::initializeProfile();
        const int top = std::max(20, (getSize().y - (editors ? 330 : showAchievements ? 328 : 280)) / 2);
        content.addWidget(&title, Point(x, top), Point(width, 36));
        const char* editorLabels[] = {N_("Map Editor"), N_("Mod Editor"), N_("Asset Editors"), N_("Back")};
        const char* extraLabels[] = {N_("Replays"), N_("How to Play"), N_("About & Credits"), N_("Achievements"), N_("Back")};
        const char* descriptions[] = {
            N_("Create and edit maps using your chosen mod."),
            N_("Create mods and change units, buildings, rules and AI."),
            N_("Preview Dune2R sprites and choose animation settings.")
        };
        const int count = showAchievements ? 5 : 4;
        for(int i = 0; i < count; ++i) {
            buttons[i].setText(_(editors ? editorLabels[i] : extraLabels[!showAchievements && i == 3 ? 4 : i]));
            const int y = top + 48 + i * (editors ? 69 : 48);
            content.addWidget(&buttons[i], Point(x, y), Point(width, 32));
            if(editors && i < count - 1) {
                descriptionsLabels[i].setText(_(descriptions[i]));
                descriptionsLabels[i].setTextFontSize(12);
                descriptionsLabels[i].setAlignment(Alignment_HCenter);
                content.addWidget(&descriptionsLabels[i], Point(x, y + 34), Point(width, 28));
            }
        }
        if(editors) {
            buttons[0].setOnClick([]() { ModMenu(ModMenu::Purpose::MapEditor).showMenu(); });
            buttons[1].setOnClick([]() { ModMenu().showMenu(); });
            buttons[2].setOnClick([]() { ModMenu(ModMenu::Purpose::AssetEditors).showMenu(); });
        } else {
            buttons[0].setOnClick([]() { showGameLibrary(true); });
            buttons[1].setOnClick([]() { HowToPlayMenu().showMenu(); });
            buttons[2].setOnClick([]() { AboutMenu().showMenu(); });
            if(showAchievements) {
                buttons[3].setText(achievements::AchievementManager::instance().completed()
                    ? _("Achievements — 100%") : _("Achievements"));
                buttons[3].setOnClick([this]() { openWindow(new AchievementsWindow()); });
            }
        }
        buttons[count - 1].setOnClick([this]() { quit(); });
        buttons[0].setActive();
    }
private:
    StaticContainer content;
    Label title;
    Label descriptionsLabels[3];
    TextButton buttons[5];
};
} // namespace

std::unique_ptr<MenuBase> createExtrasMenu(bool editors) {
    return std::make_unique<ModesMenu>(editors);
}

// Dynasty's title menu is a list of shadowed text on a single bevel. Keep
// the full row as the hit target, including the space after shorter labels.
void MainMenu::MenuAction::updateTextures() {
    if(!MenuTheme::isClassic()) {
        TextButton::updateTextures();
        return;
    }
    if(pUnpressedTexture) return;

    const auto size = getSize();
    int font = std::min(26, size.y - 2);
    while(font > 8 && (pFontManager->getRetroTextWidth(getText(), font) > size.x - 8
                    || pFontManager->getRetroTextHeight(getText(), font) > size.y - 2))
        --font;
    const auto shadow = pFontManager->createRetroSurfaceWithText(getText(), COLOR_BLACK, font);
    const auto row = [&](Uint32 ink) {
        sdl2::surface_ptr image{SDL_CreateRGBSurfaceWithFormat(0, size.x, size.y, 32, SCREEN_FORMAT)};
        auto label = pFontManager->createRetroSurfaceWithText(getText(), ink, font);
        if(!image || !label || !shadow) THROW(sdl_error, "Cannot draw menu action: %s", SDL_GetError());
        SDL_FillRect(image.get(), nullptr, COLOR_TRANSPARENT);
        SDL_SetSurfaceBlendMode(image.get(), SDL_BLENDMODE_BLEND);
        const int y = (size.y - label->h)/2;
        const int offset = std::max(1, font/9);
        SDL_Rect back{offset, y + offset, label->w, label->h};
        SDL_Rect front{0, y, label->w, label->h};
        SDL_BlitSurface(shadow.get(), nullptr, image.get(), &back);
        SDL_BlitSurface(label.get(), nullptr, image.get(), &front);
        return image;
    };
    setSurfaces(row(COLOR_WHITE), row(COLOR_RGB(255,0,0)), row(COLOR_RGB(255,85,85)));
}

bool MainMenu::updatePromptOfferedThisLaunch = false;

MainMenu::MainMenu()
{
    // Update Discord Rich Presence
    DiscordManager::instance().setMainMenu();
    
    // set up window
    const bool cinematic = MenuTheme::isCinematic();
    const bool classic = MenuTheme::isClassic();
    if(cinematic) {
        auto* scene = pGFXManager->getUIGraphicSurface(UI_MenuBackground);
        setBackground(scene);
        resize(scene->w, scene->h);
    } else {
        auto* background = pGFXManager->getUIGraphic(UI_MenuBackground);
        setBackground(background);
        resize(getTextureSize(background));
    }

    setWindowWidget(&windowWidget);
    const bool enlargedStartMenus = validatedStartMenuMode(settings.video.startMenuMode) == 1;

    customButton.setText(_("Custom Game"));
    customButton.setOnClick([]() { playCustomGame(settings.general.customGameOnline); });
    randomSkirmishButton.setText(_("Random Skirmish"));
    randomSkirmishButton.setOnClick([]() { RandomSkirmishMenu().showMenu(); });
    // Stefan, 2026-12-13: language models are offered from the main menu, not only in Settings.
    aiButton.setText(_("Connect Your AI"));
#ifdef DUNECITY_AGENT_SEAT
    aiButton.setOnClick([]() { AIModelsMenu().showMenu(); });
#endif
    onlineButton.setText(_("Play Online"));
    onlineButton.setOnClick([]() { CrossplayMenu().showMenu(); });
    loadButton.setText(_("Load Game"));
    loadButton.setOnClick([]() { showGameLibrary(); });
    campaignButton.setText(_("Classic Campaign"));
    campaignButton.setOnClick([]() { SinglePlayerMenu::playCampaign(); });
    segaCampaignsButton.setText(_("Sega Campaigns"));
    segaCampaignsButton.setOnClick([]() { SinglePlayerMenu::playSegaCampaigns(); });
    duneCityCampaignButton.setText(_("Dune City Campaign"));
    duneCityCampaignButton.setOnClick([]() { SinglePlayerMenu::playDuneCityCampaign(); });
    editorsButton.setText(_("Editors"));
    editorsButton.setOnClick([]() { createExtrasMenu(true)->showMenu(); });
    modesButton.setText(_("Extras"));
    modesButton.setOnClick(std::bind(&MainMenu::onModes, this));
    dune2rEditorButton.setText(_("DUNE2R ASSETS"));
    dune2rEditorButton.setOnClick(std::bind(&MainMenu::onDune2REditor, this));
    optionsButton.setText(_("Settings"));
    optionsButton.setOnClick(std::bind(&MainMenu::onOptions, this));
    displayButton.setText(_("DISPLAY"));
    displayButton.setOnClick(std::bind(&MainMenu::onDisplay, this));
    howToPlayButton.setText(_("HOW TO PLAY"));
    howToPlayButton.setOnClick(std::bind(&MainMenu::onHowToPlay, this));
    aboutButton.setText(_("ABOUT"));
    aboutButton.setOnClick(std::bind(&MainMenu::onAbout, this));
    quitButton.setText(_("QUIT"));
    quitButton.setOnClick(std::bind(&MainMenu::onQuit, this));

    // Only visible destinations participate in keyboard navigation, in screen order.
    TextButton* allButtons[] = {&onlineButton, &campaignButton, &segaCampaignsButton, &duneCityCampaignButton,
                                &customButton, &randomSkirmishButton,
#ifdef DUNECITY_AGENT_SEAT
                                &aiButton,
#endif
                                &loadButton, &optionsButton, &editorsButton, &modesButton, &quitButton};
    const int w = getSize().x, h = getSize().y;
    const int count = sizeof(allButtons) / sizeof(allButtons[0]);
    const int columns = cinematic ? 2 : 1;
    const int rows = (count + columns - 1) / columns;
    const int gap = cinematic ? std::clamp(h/100, 4, 10) : classic ? 0 : 5;
    const int width = cinematic ? std::min((w-60)/2, std::clamp(h/2, 232, enlargedStartMenus ? 384 : 316))
                                : enlargedStartMenus ? 320 : 280;
    const int top = cinematic ? h*51/100 : classic ? h*39/100 : std::max(132, (h-340)/2);
    const int height = std::min(cinematic ? (enlargedStartMenus ? 56 : 44) : 36,
                                (h-top-48)/rows-gap);
    const int left = (w - columns*width - (columns-1)*gap*2)/2;
    const auto centred = static_cast<Alignment_Enum>(Alignment_HCenter | Alignment_VCenter);
    titlePicture.setFitToSize(true);
    if(cinematic) {
        const int size = std::clamp(h/19, 24, 52);
        titlePicture.setSurface(pFontManager->createDisplaySurfaceWithText(
            "D U N E   L E G A C Y", MenuTheme::text, size));
        windowWidget.addWidget(&titlePicture, Point(20,top-38-size*3/2), Point(w-40,size*3/2));
    } else if(classic) {
        // Use the title already in the player's language pack. Leave its
        // subtitle strip free for the live mod name, as in Dynasty.
        const auto file = "TITLE." + pTextManager->getDuneFileExtension();
        auto title = LoadCPS_RW(pFileManager->openFile(pFileManager->exists(file) ? file : "TITLE.ENG").get());
        // The runtime Rebels ramp replaces the original title reds with grey.
        // Restore IBM.PAL only on this image, never on the shared palette.
        const auto titlePalette = LoadPalette_RW(pFileManager->openFile("IBM.PAL").get());
        titlePalette.applyToSurface(title.get());
        auto logo = getSubPicture(title.get(), 0, 20, 320, 84);
        SDL_SetColorKey(logo.get(), SDL_TRUE, 0);
        titlePicture.setSurface(std::move(logo));
        windowWidget.addWidget(&titlePicture, Point(0,4), Point(w,top-46));
        const int bevel = std::max(2, height/5);
        const int padding = 4*bevel;
        const int panelWidth = width + 2*padding;
        const int panelHeight = rows*height + 16;
        sdl2::surface_ptr panel{SDL_CreateRGBSurfaceWithFormat(0, panelWidth, panelHeight, 32, SCREEN_FORMAT)};
        if(!panel) THROW(sdl_error, "Cannot draw menu panel: %s", SDL_GetError());
        SDL_FillRect(panel.get(), nullptr, SDL2RGB(titlePalette[233]));
        const auto light = SDL2RGB(titlePalette[232]);
        const auto dark = SDL2RGB(titlePalette[235]);
        for(int i = 0; i < bevel; ++i) {
            const int right = panelWidth-1-i, bottom = panelHeight-1-i;
            drawHLine(panel.get(), i, i, right-1, light);
            drawVLine(panel.get(), i, i, bottom-1, light);
            drawHLine(panel.get(), i+1, bottom, right, dark);
            drawVLine(panel.get(), right, i+1, bottom, dark);
        }
        buttonBorder.setSurface(std::move(panel));
        windowWidget.addWidget(&buttonBorder, Point(left-padding,top-8), Point(panelWidth,panelHeight));
    } else {
        titlePicture.setTexture(pGFXManager->getUIGraphic(UI_PlanetBackground));
        windowWidget.addWidget(&titlePicture, Point((w-176)/2,top-122), Point(176,80));
    }
    for(int i = 0; i < count; ++i) {
        auto* button = allButtons[i];
        button->setKeyboardFocusVisible(false);
        const int x = i == count-1 && count%columns ? (w-width)/2 : left + (i%columns)*(width+gap*2);
        windowWidget.addWidget(button, Point(x,top+(i/columns)*(height+gap)), Point(width,height));
    }
    activeModLabel.setTextColor(MenuTheme::isDesertUISkin()
        ? buttonPalette(settings.video.menuPalette, settings.video.uiSkin).foreground : MenuTheme::text,
        cinematic ? COLOR_BLACK : COLOR_TRANSPARENT, COLOR_TRANSPARENT);
    activeModLabel.setAlignment(centred);
    windowWidget.addWidget(&activeModLabel, Point(24,top-40), Point(w-48,30));
    modVersionLabel.setTextFontSize(14);
    modVersionLabel.setTextColor(COLOR_WHITE, COLOR_BLACK);
    modVersionLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
    refreshModVersionLabel();
    // Leave the bottom-left house crest clear on Dune Legacy Classic.
    const int versionX = MenuTheme::isDesertUISkin() ? 70 : 12;
    const int versionWidth = modVersionLabel.getMinimumSize().x;
    windowWidget.addWidget(&modVersionLabel, Point(versionX,h-38), Point(versionWidth,28));

    const auto& nextSkin = uiSkins[(uiSkinIndex(settings.video.uiSkin) + 1) % uiSkins.size()];
    skinButton.setKeyboardFocusVisible(false);
    skinButton.setText(_(nextSkin.switchLabel));
    skinButton.setOnClick([this, id = nextSkin.id]() {
        const auto path = getConfigFilepath();
        INIFile config(path);
        config.setIntValue("Video", "UI Skin", id);
        if(!config.saveChangesTo(path)) {
            openWindow(MsgBox::create(_("Could not save the menu skin.")));
            return;
        }
        WebRuntime::syncPersistentFiles();
        quit(MENU_QUIT_REINITIALIZE);
    });

    const int footerLeft = versionX + versionWidth + 12;
    int footerRight = w - 12;
#if defined(DUNECITY_DESKTOP_UPDATER)
    const int updateWidth = std::min(220, w/4);
    footerRight -= updateWidth + 12;
#endif
    const int skinWidth = std::min(cinematic ? 360 : width, footerRight - footerLeft);
    const int skinX = std::clamp((w-skinWidth)/2, footerLeft, footerRight-skinWidth);
    windowWidget.addWidget(&skinButton, Point(skinX,h-38), Point(skinWidth,28));

    // In the corner of the first screen, so that a player finds it without reading the current language.
    languageButton.setKeyboardFocusVisible(false);
    languageButton.setText(fmt::sprintf(_("Language: %s"), pTextManager->getLanguageProperty("X-Native-Name", "English")));
    languageButton.setOnClick([this]() { openWindow(LanguageWindow::create([this]() { quit(MENU_QUIT_REINITIALIZE); })); });
    const int languageWidth = std::max(150, languageButton.getMinimumSize().x + 12);
    windowWidget.addWidget(&languageButton, Point(w-versionX-languageWidth,12), Point(languageWidth,28));
#if defined(DUNECITY_DESKTOP_UPDATER)
    updateButton.setKeyboardFocusVisible(false);
    updateButton.setText(_("Check for updates"));
    updateButton.setOnClick([this]() { onUpdate(); });
    windowWidget.addWidget(&updateButton, Point(w-12-updateWidth,h-38), Point(updateWidth,28));
#endif
    onlineButton.setActive();
}

void MainMenu::handleInput(SDL_Event& event)
{
    if (DesktopUpdater::instance().busy()) return;
    if(!pChildWindow && (event.type == SDL_KEYDOWN || event.type == SDL_MOUSEMOTION
                       || event.type == SDL_MOUSEBUTTONDOWN)) {
        const bool keyboard = event.type == SDL_KEYDOWN;
        for(auto* button : std::initializer_list<TextButton*>{
                &onlineButton, &campaignButton, &segaCampaignsButton, &duneCityCampaignButton,
                &customButton, &randomSkirmishButton, &aiButton, &loadButton, &optionsButton,
                &editorsButton, &modesButton, &quitButton, &skinButton, &languageButton, &updateButton}) {
            button->setKeyboardFocusVisible(keyboard);
            if(keyboard) button->handleMouseMovement(-1,-1,false);
        }
    }
    MenuBase::handleInput(event);
}

void MainMenu::refreshModVersionLabel()
{
    std::string activeModName;
    std::string modDisplayName = "Vanilla";
    ModManager& modManager = ModManager::instance();
    if (modManager.isInitialized()) {
        activeModName = modManager.getActiveModName();
        // v1.0.510: defensive null guard. Tornie's ModInfo.displayName was
        // observed empty on some mod bundles (Tornie was registered but
        // the ModInfo was never populated past init). Reading an empty
        // string then concatenating with "\nv" was crashing in some
        // label rendering paths downstream. Fall back to the raw mod
        // name in that case.
        try {
            ModInfo info = modManager.getModInfo(activeModName);
            if (!info.displayName.empty()) {
                modDisplayName = info.displayName + (info.version.empty() ? "" : " " + info.version);
            } else if (!info.name.empty()) {
                modDisplayName = info.name;
            } else if (!activeModName.empty()) {
                modDisplayName = activeModName;
            }
        } catch (const std::exception& e) {
            SDL_Log("MainMenu: refreshModVersionLabel failed: %s — using raw mod name", e.what());
            modDisplayName = activeModName.empty() ? "Unknown" : activeModName;
        }
    }

    if (activeModName == lastShownModName && !modVersionLabel.getText().empty()) {
        return;
    }
    lastShownModName = activeModName;
    try {
        std::transform(modDisplayName.begin(), modDisplayName.end(), modDisplayName.begin(),
            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        const std::string bannerText = _("MOD: ") + modDisplayName;
        int bannerFontSize = 16;
        const int bannerWidth = getSize().x - 48;
        while (bannerFontSize > 12 && GUIStyle::getInstance().getMinimumLabelSize(bannerText, bannerFontSize).x > bannerWidth)
            --bannerFontSize;
        activeModLabel.setTextFontSize(bannerFontSize);
        activeModLabel.setText(bannerText);
        modVersionLabel.setText("App v" + getDisplayVersion());
    } catch (const std::exception& e) {
        SDL_Log("MainMenu: setText failed: %s", e.what());
    }
}

MainMenu::~MainMenu() = default;

int MainMenu::showMenu()
{
    int menuResult = -1;
    try {
        musicPlayer->changeMusic(MUSIC_MENU);

#if defined(DUNECITY_DESKTOP_UPDATER)
        auto& updater = DesktopUpdater::instance();
        if (updater.state() == DesktopUpdater::State::Idle) updater.check();
#endif

        StartLink::open();
        menuResult = MenuBase::showMenu();
    } catch(const std::exception& e) {
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION,
            "MainMenu::showMenu failed: %s — returning to caller with code -1", e.what());
    } catch(...) {
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION,
            "MainMenu::showMenu failed: unknown exception — returning to caller with code -1");
    }
    return menuResult;
}

void MainMenu::update()
{
    // Mod can be switched from any sub-menu (ModMenu, CustomGameMenu,
    // CustomGamePlayers); refresh the watermark on every tick so it
    // tracks the live ModManager state when control returns here.
    refreshModVersionLabel();

#if defined(DUNECITY_DESKTOP_UPDATER)
    auto& updater = DesktopUpdater::instance();
    updater.poll();
    using State = DesktopUpdater::State;
    const auto state = updater.state();
    const char* label = state == State::Checking ? N_("Checking for updates...") :
                        state == State::Installing ? N_("Installing update...") :
                        state == State::Available ? N_("Update available") : N_("Check for updates");
    if (updateButton.getText() != _(label)) updateButton.setText(_(label));
    updateButton.setEnabled(state != State::Checking && state != State::Installing);
    // Native updater dialogs run their own event loop. Keep all game-entry
    // actions disabled for that entire session, including keyboard activation.
    for (auto* button : std::initializer_list<TextButton*>{
            &onlineButton, &campaignButton, &segaCampaignsButton, &duneCityCampaignButton,
            &customButton, &randomSkirmishButton, &aiButton, &loadButton, &optionsButton,
            &editorsButton, &modesButton, &skinButton}) {
        button->setEnabled(!updater.busy());
    }
    if (state == State::Restart) { quit(); return; }
    if (installationRequested && state != State::Installing && !pChildWindow) {
        installationRequested = false;
        if (state == State::Failed) openWindow(MsgBox::create(updater.message()));
    }
    if (manualUpdateCheck && state != State::Checking && state != State::Installing && !pChildWindow) {
        manualUpdateCheck = false;
        if (state == State::Current) openWindow(MsgBox::create(_("Dune City is up to date.")));
        else if (state == State::Failed) openWindow(MsgBox::create(updater.message()));
        else if (state == State::Available) onUpdate();
    }
    showUpdatePromptIfAvailable();
#endif

    // First-launch mod tip. Runs after the update dialog so we don't stack
    // two dialogs on top of each other.
    showFirstLaunchCityPromptIfNeeded();
}

void MainMenu::onChildWindowClose(Window* pChildWindow)
{
    if (bFirstLaunchPromptOpen && dynamic_cast<MsgBox*>(pChildWindow) != nullptr) {
        // The first-launch mod tip was closed: it only informs, so there is
        // no choice to act on. Record that it was seen so it shows once.
        bFirstLaunchPromptOpen = false;
        writeFirstLaunchMarker();
        return;
    }

    QstBox* pQstBox = dynamic_cast<QstBox*>(pChildWindow);
    if (pQstBox == nullptr) return;

    if (updatePromptOpen) {
        updatePromptOpen = false;
        if (pQstBox->getPressedButtonID() == QSTBOX_BUTTON1) {
            DesktopUpdater::instance().install();
            installationRequested = true;
            manualUpdateCheck = false;
        }
    }
}

void MainMenu::onUpdate() {
    auto& updater = DesktopUpdater::instance();
    if (!updater.supported()) {
#if defined(_WIN32)
        openWindow(MsgBox::create(_("Install the Windows EXE edition once to enable in-game updates. Your saves and settings will be kept.")));
#else
        openWindow(MsgBox::create(_("Use the AppImage edition for in-game updates. For DEB/RPM or other installations, install the new package using your usual method.")));
#endif
        return;
    }
    if (updater.state() == DesktopUpdater::State::Available) {
        updatePromptOpen = true;
        updatePromptOfferedThisLaunch = true;
#if defined(DUNECITY_IOS)
        openWindow(QstBox::create(fmt::sprintf(_("Dune City %s is out.\n\nTestFlight installs it and keeps your saves and settings.\nIf it is not there yet, Apple is still checking it."), updater.version()),
            _("Open TestFlight"), _("Later"), QSTBOX_BUTTON1));
#else
        openWindow(QstBox::create(_("Install Dune City ") + updater.version() +
            _(" and restart?\n\nYour saves, settings and user mods will be kept."),
            _("Install update"), _("Later"), QSTBOX_BUTTON2));
#endif
    } else if (!updater.busy()) {
        updater.check(); manualUpdateCheck = true;
    }
}

void MainMenu::showUpdatePromptIfAvailable()
{
// On iPhone the button says "Update available"; TestFlight sends its own notice.
#if defined(DUNECITY_DESKTOP_UPDATER) && !defined(DUNECITY_IOS)
    // Offered once per launch: after a "Later" the user is not asked again,
    // not even by a main menu recreated through a mod reinitialize. The
    // update button still reopens the confirmation on demand.
    if (updatePromptOfferedThisLaunch || updatePromptOpen) return;

    auto& updater = DesktopUpdater::instance();
    if (updater.state() != DesktopUpdater::State::Available) return;
    // Packagings we cannot install into (DEB/RPM, portable ZIP) get the
    // explanatory message from the button, never an unsolicited dialog.
    if (!updater.supported()) return;

    // Another dialog owns the screen — openWindow() would close it. Leave the
    // flag clear so the offer simply arrives on a later tick.
    if (pChildWindow != nullptr || !queuedChildWindows.empty()) return;

    onUpdate();
#endif
}

void MainMenu::onModes() const
{
    createExtrasMenu(false)->showMenu();
}

void MainMenu::onDune2REditor() const
{
    ModMenu(ModMenu::Purpose::AssetEditors).showMenu();
}

void MainMenu::onOptions() {
    OptionsMenu  optionsMenu;
    int ret = optionsMenu.showMenu();

    if(ret == MENU_QUIT_REINITIALIZE) {
        quit(MENU_QUIT_REINITIALIZE);
    }
}

void MainMenu::onDisplay() {
    if(DisplayMenu().showMenu() == MENU_QUIT_REINITIALIZE) quit(MENU_QUIT_REINITIALIZE);
}

void MainMenu::onAbout() const
{
    AboutMenu myAbout;
    myAbout.showMenu();
}

void MainMenu::onHowToPlay() const
{
    HowToPlayMenu menu;
    menu.showMenu();
}

void MainMenu::onQuit() {
    quit();
}

void MainMenu::showFirstLaunchCityPromptIfNeeded()
{
    if (bFirstLaunchPromptChecked || StartLink::quitsItself()) return;
    bFirstLaunchPromptChecked = true;

    // Don't compete with the version-update dialog.
    if (updatePromptOpen || DesktopUpdater::instance().busy() || pChildWindow != nullptr) {
        // Reschedule on next tick by un-flagging.
        bFirstLaunchPromptChecked = false;
        return;
    }

    ModManager& mm = ModManager::instance();
    if (!mm.isInitialized()) return;

    // Already on a city-sim mod -> nothing to prompt.
    if (mm.isCityModeActive()) {
        writeFirstLaunchMarker();
        return;
    }

    // Already shown previously -> respect the user's choice.
    if (firstLaunchMarkerExists()) return;

    // Need the dunecity mod to exist before we can offer to activate it.
    if (!mm.modExists("dunecity")) return;

    bFirstLaunchPromptOpen = true;

    // Stefan, 2026-11-22: no Enable button. Say where mods are chosen instead:
    // Campaign, Custom Game and Random Skirmish all list every installed mod.
    std::string message = _("Welcome to Dune City!");
    message += "\n\n";
    message += _("The Dune City mod adds cities to Arrakis:\ndistricts, roads, power and public services.");
    message += "\n\n";
    message += _("To play it, start a Campaign, Custom Game or\nRandom Skirmish and choose Dune City in the Mod list.");
    message += "\n\n";
    message += _("Other mods, such as Tornie,\nare chosen the same way.");

    openWindow(MsgBox::create(message));
}


