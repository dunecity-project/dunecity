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

#include <Menu/OptionsMenu.h>
#ifdef DUNECITY_AGENT_SEAT
#include <Menu/AIModelsMenu.h>
#endif
#include <misc/WebRuntime.h>

#include <globals.h>

#include <GUI/Label.h>
#include <GUI/Spacer.h>
#include <GUI/dune/GameOptionsWindow.h>
#include <GUI/dune/DuneStyle.h>
#include <GUI/MsgBox.h>

#include <main.h>

#include <FileClasses/FileManager.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/SFXManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/INIFile.h>
#include <mod/ModManager.h>
#include <FileClasses/music/MusicPlayer.h>
#include <FileClasses/music/AlternativeMusicPlayer.h>

#include <SoundPlayer.h>

#include <players/PlayerFactory.h>

#include <misc/Scaler.h>
#include <misc/FileSystem.h>
#include <misc/PortableMode.h>
#include <misc/fnkdat.h>
#include <misc/format.h>
#include <misc/MenuPalette.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/MenuLayout.h>
#include <GUI/ObjectInterfaces/UnitCommandTooltips.h>
#include <misc/MobilePlatform.h>

#include <algorithm>

int OptionsMenu::lastPage = 1;

OptionsMenu::OptionsMenu() : MenuBase()
{
    determineAvailableScreenResolutions();

    availLanguages = TextManager::getAvailableLanguages();

    currentGameOptions = effectiveGameOptions;  // Use mod-aware effective options

    // set up window
    SDL_Texture *pBackground = pGFXManager->getUIGraphic(UI_MenuBackground);
    setBackground(pBackground);
    resize(getTextureSize(pBackground));

    setWindowWidget(&windowWidget);

    const int left = (getSize().x - 540) / 2;
    title.setText(_("SETTINGS"));
    title.setTextFontSize(22);
    title.setAlignment(Alignment_HCenter);
    windowWidget.addWidget(&title, Point(left, 18), Point(540, 30));
    const char* tabNames[] = {N_("General"), N_("Graphics"), N_("Audio"), N_("Controls"), N_("Advanced"), N_("Hotkeys")};
    constexpr int tabCount = 6;
    // Desert skins draw the original background's house crests (53x54, 11 px in) in the top
    // corners: on a narrow screen the tab row narrows to stay between them.
    const int crestClear = MenuTheme::isDesertUISkin() ? 11 + 53 + 6 : 0;
    const int tabPitch = std::min(540 / tabCount, (getSize().x - 2 * crestClear) / tabCount);
    const int tabLeft = tabPitch == 540 / tabCount ? left : (getSize().x - tabCount * tabPitch + 4) / 2;
    for(int page = 0; page < tabCount; ++page) {
        pageButtons[page].setText(_(tabNames[page]));
        pageButtons[page].setToggleButton(true);
        pageButtons[page].setOnClick([this, page] { showPage(page); });
        windowWidget.addWidget(&pageButtons[page], Point(tabLeft + page * tabPitch, 58), Point(tabPitch - 4, 36));
        windowWidget.addWidget(&pages[page], Point(left, 110), Point(540, getSize().y - 192));
    }
    auto optionLabel = [](const std::string& text) {
        auto* label = Label::create(text);
        label->setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
        return label;
    };

    NameHBox.addWidget(Spacer::create(), 0.5);
    NameHBox.addWidget(optionLabel(_("Player Name")), 190);
    nameTextBox.setMaximumTextLength(MAX_PLAYERNAMELENGHT);
    nameTextBox.setOnTextChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    NameHBox.addWidget(&nameTextBox, 290);
    NameHBox.addWidget(Spacer::create(), 0.5);
    nameTextBox.setText(settings.general.playerName);

    pages[0].addWidget(&NameHBox, 32);
    pages[0].addWidget(VSpacer::create(6));

    gameOptionsHBox.addWidget(Spacer::create(), 0.5);

    gameOptionsHBox.addWidget(optionLabel(_("Default Game Rules")), 190);
    gameOptionsButton.setText(_("Change..."));
    gameOptionsButton.setOnClick(std::bind(&OptionsMenu::onGameOptions, this));
    gameOptionsHBox.addWidget(&gameOptionsButton, 130);

    gameOptionsHBox.addWidget(Spacer::create(), 160);

    gameOptionsHBox.addWidget(Spacer::create(), 0.5);

    pages[4].addWidget(&gameOptionsHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    languageHBox.addWidget(Spacer::create(), 0.5);
    languageHBox.addWidget(optionLabel(_("Language")), 190);

    for(size_t i = 0; i < availLanguages.size(); i++) {
        languageDropDownBox.addEntry(availLanguages[i].name, i);
        if(availLanguages[i].code == settings.general.language) {
            languageDropDownBox.setSelectedItem(i);
        }
    }

    languageDropDownBox.setOnSelectionChange([this](bool bInteractive) {
        const int index = languageDropDownBox.getSelectedEntryIntData();
        // The recorded voices follow the language; they can still be chosen on the Audio page.
        if(bInteractive && index >= 0) selectVoices(availLanguages[index].recordedVoices);
        onChangeOption(bInteractive);
    });
    languageHBox.addWidget(&languageDropDownBox, 160);
    languageHBox.addWidget(Spacer::create(), 130);
    languageHBox.addWidget(Spacer::create(), 0.5);

    pages[0].addWidget(&languageHBox, 32);
    pages[0].addWidget(VSpacer::create(6));

    generalHBox.addWidget(Spacer::create(), 0.5);
    generalHBox.addWidget(optionLabel(_("Campaign AI")), 190);
    int visibleIndex = 0;
    int selectedVisibleIndex = -1;
    for(unsigned int i=1; i<PlayerFactory::getList().size(); i++) {
        const PlayerFactory::PlayerData* playerData = PlayerFactory::getByIndex(i);
        if(playerData == nullptr) {
            continue;
        }
        // The campaign AI owns its house: Builders and Fighters only help another player. Agent
        // profiles are chosen per game, never as every mission's opponent. Also respect mod AI filters.
        if(playerData->getRole() != AIRole::Both || playerData->isLocalOnly()
           || !PlayerFactory::isFamilyAllowedForMod(playerData->getFamily(), ModManager::instance().getActiveModName())) {
            continue;
        }
        const std::string& playerClass = playerData->getPlayerClass();
        aiDropDownBox.addEntry(_(playerData->getName()), i);
        if(playerClass == settings.ai.campaignAI) {
            selectedVisibleIndex = visibleIndex;
        }
        visibleIndex++;
    }
    if(selectedVisibleIndex >= 0) {
        aiDropDownBox.setSelectedItem(selectedVisibleIndex);
    } else if(visibleIndex > 0) {
        aiDropDownBox.setSelectedItem(0);
    }
    aiDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    generalHBox.addWidget(&aiDropDownBox, 290);
    introCheckbox.setText(_("Play Intro"));
    introCheckbox.setChecked(settings.general.playIntro);
    introCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    introHBox.addWidget(Spacer::create(), 0.5);
    introHBox.addWidget(&introCheckbox, 480);
    introHBox.addWidget(Spacer::create(), 0.5);
    pages[0].addWidget(&introHBox, 32);
    pages[0].addWidget(VSpacer::create(6));

    const bool duneCityActive = ModManager::instance().isDuneCityContentActive();
    duneCitySkinHBox.addWidget(Spacer::create(), 0.5);
    duneCitySkinHBox.addWidget(optionLabel(_("Campaign Graphics Skin")), 190);
    duneCityCampaignSkinDropDownBox.addEntry(_("Classic"), 0);
    duneCityCampaignSkinDropDownBox.addEntry(_("Dune2"), 1);
    duneCityCampaignSkinDropDownBox.setSelectedItem(
        settings.general.duneCityCampaignSkin == 1 ? 1 : 0);
    duneCityCampaignSkinDropDownBox.setOnSelectionChange(
        std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    duneCitySkinHBox.addWidget(&duneCityCampaignSkinDropDownBox, 130);
    duneCitySkinHBox.addWidget(Spacer::create(), 160);
    duneCitySkinHBox.addWidget(Spacer::create(), 0.5);
    duneCitySkinHBox.setVisible(duneCityActive);
    duneCitySkinHBox.setEnabled(duneCityActive);
    if(duneCityActive) {
        pages[0].addWidget(&duneCitySkinHBox, 32);
        pages[0].addWidget(VSpacer::create(6));
    }
    generalHBox.addWidget(Spacer::create(), 0.5);

    pages[4].addWidget(&generalHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    resolutionHBox.addWidget(Spacer::create(), 0.5);
#ifdef DUNECITY_MOBILE
    resolutionHBox.addWidget(optionLabel(_("Interface Resolution")), 190);
#else
    resolutionHBox.addWidget(optionLabel(_("Video Resolution")), 190);
#endif

    int i = 0;
    for(const Coord& coord : availScreenRes) {
        // Interface Size controls enlargement independently of resolution.
        resolutionDropDownBox.addEntry(fmt::sprintf("%d x %d", coord.x, coord.y), i);
        if(
#ifdef DUNECITY_MOBILE
            coord.x == settings.video.width && coord.y == settings.video.interfaceHeight
#else
            coord.x == settings.video.physicalWidth && coord.y == settings.video.physicalHeight
#endif
        ) {
            resolutionDropDownBox.setSelectedItem(i);
        }
        i++;
    }
    resolutionDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    resolutionHBox.addWidget(&resolutionDropDownBox, 130);
    resolutionHBox.addWidget(Spacer::create(), 5);
    zoomlevelDropDownBox.addEntry(_("Zoom 1x"), 0);
    zoomlevelDropDownBox.addEntry(_("Zoom 2x"), 1);
    zoomlevelDropDownBox.addEntry(_("Zoom 3x"), 2);
    zoomlevelDropDownBox.setSelectedItem(settings.video.preferredZoomLevel);
    zoomlevelDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    resolutionHBox.addWidget(&zoomlevelDropDownBox, 72);
    resolutionHBox.addWidget(Spacer::create(), 5);
    for(int i = 0; i < Scaler::NumScaler; i++) {
        scalerDropDownBox.addEntry(Scaler::getScalerName((Scaler::ScalerType) i));
    }
    Scaler::ScalerType currentScaler = Scaler::getScalerByName(settings.video.scaler);
    scalerDropDownBox.setSelectedItem(currentScaler >= 0 ? currentScaler : Scaler::ScaleHD);
    scalerDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    resolutionHBox.addWidget(&scalerDropDownBox, 78);

    resolutionHBox.addWidget(Spacer::create(), 0.5);

    pages[1].addWidget(&resolutionHBox, 28);
    pages[1].addWidget(VSpacer::create(4));

    videoHBox.addWidget(Spacer::create(), 0.5);
    fullScreenCheckbox.setText(_("Full Screen"));
    fullScreenCheckbox.setChecked(settings.video.fullscreen);
    fullScreenCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    videoHBox.addWidget(&fullScreenCheckbox, 240);
    frameLimitCheckbox.setText(_("Enable VSync"));
    frameLimitCheckbox.setChecked(settings.video.frameLimit);
    frameLimitCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    videoHBox.addWidget(&frameLimitCheckbox, 240);
    showTutorialHintsCheckbox.setText(_("Show Tutorial Hints"));
    showTutorialHintsCheckbox.setChecked(settings.general.showTutorialHints);
    showTutorialHintsCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    flagsHBox.addWidget(Spacer::create(), 0.5);
    flagsHBox.addWidget(&showTutorialHintsCheckbox, 240);
    videoHBox.addWidget(Spacer::create(), 0.5);

    pages[1].addWidget(&videoHBox, 28);
    pages[1].addWidget(VSpacer::create(4));

    videoHBox2.addWidget(Spacer::create(), 0.5);
    showWatermarkCheckbox.setText(_("Show Watermark"));
    showWatermarkCheckbox.setChecked(settings.video.showWatermark);
    showWatermarkCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    flagsHBox.addWidget(&showWatermarkCheckbox, 240);
    flagsHBox.addWidget(Spacer::create(), 0.5);
    pages[0].addWidget(&flagsHBox, 32);
    pages[0].addWidget(VSpacer::create(6));
#ifdef DUNECITY_AGENT_SEAT
    // Language models that can play a house (players/AgentSeat.h): their own screen.
    aiModelsHBox.addWidget(Spacer::create(), 0.5);
    aiModelsHBox.addWidget(optionLabel(_("AI Models")), 190);
    aiModelsButton.setText(_("Set up..."));
    aiModelsButton.setOnClick([] { AIModelsMenu().showMenu(); });
    aiModelsHBox.addWidget(&aiModelsButton, 130);
    aiModelsHBox.addWidget(Spacer::create(), 160);
    aiModelsHBox.addWidget(Spacer::create(), 0.5);
    pages[0].addWidget(&aiModelsHBox, 32);
    pages[0].addWidget(VSpacer::create(6));
#endif
    if(PortableMode::available()) {
        portableModeCheckbox.setText(_("Portable mode (keep everything with the game)"));
        portableModeCheckbox.setChecked(PortableMode::requested());
        portableModeCheckbox.setTooltipText(_("Settings, saves, maps, mods and logs stay in a UserData folder beside the game instead of your user profile, so you can move the game to another drive or a USB stick. Changes at the next start."));
        portableModeCheckbox.setOnClick(std::bind(&OptionsMenu::onPortableMode, this));
        portableModeHBox.addWidget(Spacer::create(), 0.5);
        portableModeHBox.addWidget(&portableModeCheckbox, 480);
        portableModeHBox.addWidget(Spacer::create(), 0.5);
        pages[0].addWidget(&portableModeHBox, 32);
    }
    showHarvesterCountCheckbox.setText(_("Show Harvester Count"));
    showHarvesterCountCheckbox.setChecked(settings.video.showHarvesterCount);
    showHarvesterCountCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    if(ModManager::instance().isTornieFamilyContentActive()) {
        harvesterCountHBox.addWidget(Spacer::create(), 0.5);
        harvesterCountHBox.addWidget(&showHarvesterCountCheckbox, 480);
        harvesterCountHBox.addWidget(Spacer::create(), 0.5);
        pages[1].addWidget(&harvesterCountHBox, 28);
        pages[1].addWidget(VSpacer::create(4));
    }
    videoHBox2.addWidget(optionLabel(_("Cursor")), 110);
    cursorVisibilityDropDownBox.addEntry(_("Auto"), 0);
    cursorVisibilityDropDownBox.addEntry(_("Hidden"), 1);
    cursorVisibilityDropDownBox.addEntry(_("Visible"), 2);
    int cursorVisibilityIndex = settings.video.cursorVisibility >= 0 && settings.video.cursorVisibility <= 2
        ? settings.video.cursorVisibility : 0;
    cursorVisibilityDropDownBox.setSelectedItem(cursorVisibilityIndex);
    cursorVisibilityDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    videoHBox2.addWidget(&cursorVisibilityDropDownBox, 130);
    videoHBox2.addWidget(optionLabel(_("Scale")), 70);
    cursorScaleDropDownBox.addEntry(_("Default (1.5x)"), 0);
    cursorScaleDropDownBox.addEntry("1x", 1);
    cursorScaleDropDownBox.addEntry("2x", 2);
    cursorScaleDropDownBox.addEntry("3x", 3);
    cursorScaleDropDownBox.addEntry("4x", 4);
    int cursorScaleIndex = settings.video.cursorScale >= 0 && settings.video.cursorScale <= 4 ? settings.video.cursorScale : 0;
    cursorScaleDropDownBox.setSelectedItem(cursorScaleIndex);
    cursorScaleDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    videoHBox2.addWidget(&cursorScaleDropDownBox, 170);
    videoHBox2.addWidget(Spacer::create(), 0.5);

    pages[1].addWidget(&videoHBox2, 28);
    pages[1].addWidget(VSpacer::create(4));

    paletteHBox.addWidget(Spacer::create(), 0.5);
    paletteHBox.addWidget(optionLabel(_("Menu Layout")), 110);
    startMenuModeDropDownBox.addEntry(_("Classic"), 0);
    startMenuModeDropDownBox.addEntry(_("Enlarged"), 1);
    startMenuModeDropDownBox.setSelectedItem(validatedStartMenuMode(settings.video.startMenuMode));
    startMenuModeDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    paletteHBox.addWidget(&startMenuModeDropDownBox, 120);
    paletteHBox.addWidget(optionLabel(_("Colors")), 70);
    paletteDropDownBox.addEntry(_("Standard"), 0);
    paletteDropDownBox.addEntry(_("High Contrast"), 1);
    paletteDropDownBox.setSelectedItem(validatedMenuPalette(settings.video.menuPalette));
    paletteDropDownBox.setOnSelectionChange([this](bool interactive) {
        updatePalettePreview();
        onChangeOption(interactive);
    });
    paletteHBox.addWidget(&paletteDropDownBox, 180);
    paletteHBox.addWidget(Spacer::create(), 0.5);
    pages[1].addWidget(&paletteHBox, 28);
    pages[1].addWidget(VSpacer::create(4));
    uiSkinHBox.addWidget(Spacer::create(), 0.5);
    uiSkinHBox.addWidget(optionLabel(_("UI Skin")), 140);
    for(const auto& skin : uiSkins)
        uiSkinDropDownBox.addEntry(_(skin.name), skin.id);
    uiSkinDropDownBox.setSelectedItem(uiSkinIndex(settings.video.uiSkin));
    uiSkinDropDownBox.setOnSelectionChange([this](bool interactive) {
        updatePalettePreview();
        onChangeOption(interactive);
    });
    uiSkinHBox.addWidget(&uiSkinDropDownBox, 220);
    uiSkinHBox.addWidget(Spacer::create(), 10);
    palettePreview.setFitToSize(true);
    uiSkinHBox.addWidget(&palettePreview, 110);
    uiSkinHBox.addWidget(Spacer::create(), 0.5);
    updatePalettePreview();
    pages[1].addWidget(&uiSkinHBox, 28);
    pages[1].addWidget(VSpacer::create(4));

    dune2rBetaCheckbox.setText(_("Enable Dune 2R graphics (Beta)"));
    dune2rBetaCheckbox.setChecked(settings.video.dune2rBeta);
    dune2rBetaCheckbox.setTooltipText(_("Show Dune 2R HD graphics in the Graphics Style picker and in-game Graphics toggle."));
    dune2rBetaCheckbox.setOnClick([this]() {
        rebuildGraphicsStyleChoices(graphicsStyleDropDownBox.getSelectedEntryIntData());
        updateGraphicsStylePreview();
        onChangeOption(true);
    });

    graphicsStyleHBox.addWidget(Spacer::create(), 0.5);
    graphicsStyleHBox.addWidget(optionLabel(_("Graphics Style")), 140);
    rebuildGraphicsStyleChoices(validatedGraphicsStyle(settings.video.graphicsStyle, settings.video.dune2rBeta));
    graphicsStyleDropDownBox.setTooltipText(_("Classic: PC Dune II. Mega Drive: 1993 Sega Mega Drive graphics. High Res: 3D-rendered sprites, lighting, shadows, effects, and blended terrain. Sega High Res: High Res terrain, lighting, and effects with Sega Mega Drive units and buildings."));
    graphicsStyleDropDownBox.setOnSelectionChange([this](bool interactive) {
        updateGraphicsStylePreview();
        onChangeOption(interactive);
    });
    graphicsStyleHBox.addWidget(&graphicsStyleDropDownBox, 220);
    graphicsStyleHBox.addWidget(Spacer::create(), 10);
    graphicsStylePreview.setFitToSize(true);
    graphicsStyleHBox.addWidget(&graphicsStylePreview, 110);
    graphicsStyleHBox.addWidget(Spacer::create(), 0.5);
    updateGraphicsStylePreview();
    pages[1].addWidget(&graphicsStyleHBox, 28);
    pages[1].addWidget(VSpacer::create(4));

    dune2rBetaHBox.addWidget(Spacer::create(), 0.5);
    dune2rBetaHBox.addWidget(&dune2rBetaCheckbox, 480);
    dune2rBetaHBox.addWidget(Spacer::create(), 0.5);
    pages[1].addWidget(&dune2rBetaHBox, 28);
    pages[1].addWidget(VSpacer::create(4));

#ifndef DUNECITY_MOBILE
    interfaceHBox.addWidget(Spacer::create(), 0.5);
    interfaceHBox.addWidget(optionLabel(_("Interface Size")), 190);
    const char* sizes[] = {N_("Large"), N_("Medium"), N_("Small"), N_("Automatic"), N_("Native (1:1)")};
    const int heights[] = {480, 600, 768, 0, INTERFACE_HEIGHT_NATIVE};
    for(int size = 0; size < 5; ++size) {
        interfaceSizeDropDownBox.addEntry(_(sizes[size]), heights[size]);
        if(heights[size] == settings.video.interfaceHeight) interfaceSizeDropDownBox.setSelectedItem(size);
    }
    interfaceSizeDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    interfaceHBox.addWidget(&interfaceSizeDropDownBox, 130);
    aspectDropDownBox.addEntry("4:3", 0);
    aspectDropDownBox.addEntry("16:9", 1);
#ifdef __EMSCRIPTEN__
    aspectDropDownBox.setSelectedItem(settings.video.physicalWidth * 3 > settings.video.physicalHeight * 4 ? 1 : 0);
#else
    aspectDropDownBox.setSelectedItem(settings.video.width * 3 > settings.video.height * 4 ? 1 : 0);
#endif
    aspectDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
#ifdef __EMSCRIPTEN__
    interfaceHBox.addWidget(optionLabel(_("Shape")), 80);
    interfaceHBox.addWidget(&aspectDropDownBox, 80);
#else
    interfaceHBox.addWidget(Spacer::create(), 160);
#endif
    interfaceHBox.addWidget(Spacer::create(), 0.5);
    pages[1].addWidget(&interfaceHBox, 28);
    pages[1].addWidget(VSpacer::create(4));
#endif

    scrollHBox.addWidget(Spacer::create(), 0.5);
    scrollHBox.addWidget(optionLabel(_("Scroll Speed")), 190);
    for(int speed : {1, 2, 3, 4, 5, 6, 8, 10, 12, 16, 20}) {
        scrollSpeedDropDownBox.addEntry(std::to_string(speed), speed);
        if(speed == settings.general.scrollSpeed) scrollSpeedDropDownBox.setSelectedItem(scrollSpeedDropDownBox.getNumEntries()-1);
    }
    if(scrollSpeedDropDownBox.getSelectedEntryIntData() != settings.general.scrollSpeed) {
        scrollSpeedDropDownBox.addEntry(std::to_string(settings.general.scrollSpeed), settings.general.scrollSpeed);
        scrollSpeedDropDownBox.setSelectedItem(scrollSpeedDropDownBox.getNumEntries()-1);
    }
    scrollSpeedDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    scrollHBox.addWidget(&scrollSpeedDropDownBox, 130);
    scrollHBox.addWidget(Spacer::create(), 160);
    scrollHBox.addWidget(Spacer::create(), 0.5);
    pages[3].addWidget(&scrollHBox, 32);
    auto addControl = [&](HBox& row, Checkbox& box, const char* label, bool checked) {
        row.addWidget(Spacer::create(),0.5);
        box.setText(_(label)); box.setChecked(checked);
        box.setOnClick(std::bind(&OptionsMenu::onChangeOption,this,true));
        row.addWidget(&box,480); row.addWidget(Spacer::create(),0.5);
        pages[3].addWidget(VSpacer::create(6)); pages[3].addWidget(&row,32);
    };
    addControl(cameraKeysHBox,wasdCameraCheckbox,N_("WASD camera (W/A/S/D hotkeys then need Shift)"),settings.general.wasdCamera);
    wasdCameraCheckbox.setTooltipText(_("Off: W, A, S and D are command keys (A Attack Move, S Stop, D Carryall drop). On: they scroll the map and a command on one of them needs Shift; the Hotkeys tab and the tooltips show the keys in effect."));
    addControl(mouseOrdersHBox,leftClickOrdersCheckbox,N_("Left-click orders (drag to select, right-click cancels)"),settings.general.leftClickOrders);
    addControl(rightDragPanHBox,invertRightDragPanCheckbox,N_("Invert right-drag pan"),settings.general.invertRightDragPan);
    invertRightDragPanCheckbox.setTooltipText(_("With nothing selected, hold right mouse and drag the map. Off: grab the map, moving it with the cursor. On: scroll the view in the cursor's direction."));
    addControl(movementPathsHBox,movementPathsCheckbox,N_("Show movement paths for selected units"),settings.general.showMovementPaths);
    addControl(weaponRangesHBox,weaponRangesCheckbox,N_("Show weapon ranges for selected towers and units"),settings.general.showWeaponRanges);
    weaponRangesCheckbox.setTooltipText(_("A ring shows how far a selected tower or unit can shoot; red for an enemy's. A dashed ring is its longer reach against ornithopters."));
    addControl(formationMovesHBox,formationMovesCheckbox,N_("Move groups in formation"),settings.general.formationMoves);
    formationMovesCheckbox.setTooltipText(fmt::sprintf(_("Two or more ground units ordered to one spot spread out in the chosen shape (Box, Combined arms, Line or Column) and keep the slowest one's pace; attack-move and patrol hunt in formation until they meet the enemy. %s switches it in game, %s picks the shape, and the unit panel shows both; picking a shape forms the selected units up in it where they stand."),
        UnitCommandTooltips::hotkeyText(Hotkeys::Action::ToggleFormationMoves),
        UnitCommandTooltips::hotkeyText(Hotkeys::Action::NextFormationShape)));

    // Hotkeys: every configurable command shortcut, edited on a copy until Apply.
    pendingHotkeys = settings.hotkeys;
    hotkeyListBox.setOnDoubleClick(std::bind(&OptionsMenu::onHotkeyChange, this));
    pages[hotkeysPage].addWidget(&hotkeyListBox, 1.0);
    pages[hotkeysPage].addWidget(VSpacer::create(4));
    hotkeyChangeButton.setText(_("Change..."));
    hotkeyChangeButton.setTooltipText(_("Press the new key for the selected command (Esc cancels). A key used by another command moves here."));
    hotkeyChangeButton.setOnClick(std::bind(&OptionsMenu::onHotkeyChange, this));
    hotkeyClearButton.setText(_("Clear"));
    hotkeyClearButton.setTooltipText(_("Remove the selected command's hotkey"));
    hotkeyClearButton.setOnClick(std::bind(&OptionsMenu::onHotkeyClear, this));
    hotkeyDefaultsButton.setText(_("Defaults"));
    hotkeyDefaultsButton.setTooltipText(_("Restore every default hotkey (Apply keeps them)"));
    hotkeyDefaultsButton.setOnClick(std::bind(&OptionsMenu::onHotkeyDefaults, this));
    hotkeyButtonsHBox.addWidget(Spacer::create(), 0.5);
    hotkeyButtonsHBox.addWidget(&hotkeyChangeButton, 160);
    hotkeyButtonsHBox.addWidget(Spacer::create(), 10);
    hotkeyButtonsHBox.addWidget(&hotkeyClearButton, 120);
    hotkeyButtonsHBox.addWidget(Spacer::create(), 10);
    hotkeyButtonsHBox.addWidget(&hotkeyDefaultsButton, 160);
    hotkeyButtonsHBox.addWidget(Spacer::create(), 0.5);
    pages[hotkeysPage].addWidget(&hotkeyButtonsHBox, 28);
    pages[hotkeysPage].addWidget(VSpacer::create(2));
    hotkeyStatusLabel.setTextFontSize(12);
    hotkeyStatusLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
    hotkeyStatusLabel.setText(_("Select a command, then Change (or double-click) and press the new key."));
    pages[hotkeysPage].addWidget(&hotkeyStatusLabel, 36);
    hotkeyFixedLabel.setTextFontSize(10);
    hotkeyFixedLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_Top));
    hotkeyFixedLabel.setText(_(Hotkeys::fixedShortcutsSummary()));
    pages[hotkeysPage].addWidget(&hotkeyFixedLabel, 50);
    refreshHotkeyList();
    hotkeyListBox.setSelectedItem(0);


    audioHBox.addWidget(Spacer::create(), 0.5);
    playSFXCheckbox.setText(_("Play SFX"));
    playSFXCheckbox.setChecked(settings.audio.playSFX);
    playSFXCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    audioHBox.addWidget(&playSFXCheckbox, 240);
    playMusicCheckbox.setText(_("Play Music"));
    playMusicCheckbox.setChecked(settings.audio.playMusic);
    playMusicCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    audioHBox.addWidget(&playMusicCheckbox, 240);
    audioHBox.addWidget(Spacer::create(), 0.5);

    pages[2].addWidget(&audioHBox, 32);
    pages[2].addWidget(VSpacer::create(6));

    audioHBox2.addWidget(Spacer::create(), 0.5);
    playCreditsSFXCheckbox.setText(_("Play Credits SFX"));
    playCreditsSFXCheckbox.setChecked(settings.audio.playCreditsSFX);
    playCreditsSFXCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    audioHBox2.addWidget(&playCreditsSFXCheckbox, 240);
    audioHBox2.addWidget(Spacer::create(), 240);
    audioHBox2.addWidget(Spacer::create(), 0.5);

    pages[2].addWidget(&audioHBox2, 32);
    pages[2].addWidget(VSpacer::create(6));
    soundtrackHBox.addWidget(Spacer::create(), 0.5);
    alternativeSoundtrackCheckbox.setText(_("Alternative soundtrack"));
    alternativeSoundtrackCheckbox.setChecked(settings.audio.alternativeSoundtrack);
    const auto soundtrack = SoundtrackPack::loadInstalled();
    alternativeSoundtrackCheckbox.setEnabled(soundtrack.has_value() || settings.audio.alternativeSoundtrack);
    alternativeSoundtrackCheckbox.setTooltipText(soundtrack
        ? (soundtrack->author.empty() ? _("Author not supplied") : soundtrack->author)
            + " - " + (soundtrack->youtube.empty() ? _("YouTube link not supplied") : soundtrack->youtube)
        : _("Install music/dune2-remake/manifest.ini in user data."));
    alternativeSoundtrackCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    // Only players who installed a pack (or left the option on) see it; the pack is not shipped.
    if(soundtrack || settings.audio.alternativeSoundtrack) {
        soundtrackHBox.addWidget(&alternativeSoundtrackCheckbox, 480);
        soundtrackHBox.addWidget(Spacer::create(), 0.5);
        pages[2].addWidget(&soundtrackHBox, 32);
    }
    // Razor brings its hack's English and Russian voices, and its Mega Drive and CD soundtracks. The
    // browser version leaves the CD out, so there is nothing to choose.
    razorVoicesHBox.addWidget(Spacer::create(), 0.5);
    razorVoicesHBox.addWidget(optionLabel(pTextManager->getLanguageProperty("X-Recorded-Voices").empty()
                                          ? _("Razor voices") : _("Voices")), 190);
    // One entry for each [Voices ...] set that a language names; the first is Razor's English.
    for(const auto& language : availLanguages) {
        if(language.code == "en") {
            razorVoicesDropDownBox.addEntry(language.name, voiceSets.size());
            voiceSets.push_back("");
        }
    }
    for(const auto& language : availLanguages) {
        if(!language.recordedVoices.empty()) {
            razorVoicesDropDownBox.addEntry(language.name, voiceSets.size());
            voiceSets.push_back(language.recordedVoices);
        }
    }
    selectVoices(settings.audio.modVoices);
    razorVoicesDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    razorVoicesHBox.addWidget(&razorVoicesDropDownBox, 290);
    razorVoicesHBox.addWidget(Spacer::create(), 0.5);
    pages[2].addWidget(VSpacer::create(6));
    pages[2].addWidget(&razorVoicesHBox, 32);

    soundtrackSelectHBox.addWidget(Spacer::create(), 0.5);
    soundtrackSelectHBox.addWidget(optionLabel(_("Soundtrack")), 190);
    soundtrackChoices = availableSoundtracks();
    initialSoundtrack = settings.audio.soundtrack;
    if(initialSoundtrack.empty() && settings.audio.cdSoundtrack
       && !FileManager::getModDataDirectory("Razor", "music_cd").empty()) {
        initialSoundtrack = "razor_cd";
    }
    int selectedSoundtrackIndex = 0;
    for(std::size_t idx = 0; idx < soundtrackChoices.size(); ++idx) {
        soundtrackDropDownBox.addEntry(soundtrackChoices[idx].label, static_cast<int>(idx));
        if(soundtrackChoices[idx].id == initialSoundtrack) selectedSoundtrackIndex = static_cast<int>(idx);
    }
    soundtrackDropDownBox.setSelectedItem(selectedSoundtrackIndex);
    soundtrackDropDownBox.setOnSelectionChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    soundtrackSelectHBox.addWidget(&soundtrackDropDownBox, 290);
    soundtrackSelectHBox.addWidget(Spacer::create(), 0.5);
    if(soundtrackChoices.size() > 1) {
        pages[2].addWidget(VSpacer::create(6));
        pages[2].addWidget(&soundtrackSelectHBox, 32);
    }
    const char* audioDriver = SDL_GetCurrentAudioDriver();
    if(audioDriver && std::string(audioDriver) == "dummy") {
        pages[2].addWidget(Label::create(_("Audio unavailable. Restart the game to retry.")), 32);
    }
    pages[2].addWidget(VSpacer::create(6));

    networkPortHBox.addWidget(Spacer::create(), 0.5);
    networkPortHBox.addWidget(optionLabel(_("Port")), 190);
    portTextBox.setMaximumTextLength(5);
    portTextBox.setAllowedChars("0123456789");
    portTextBox.setOnTextChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    networkPortHBox.addWidget(&portTextBox, 100);
    portTextBox.setText(std::to_string(settings.network.serverPort));
    networkPortHBox.addWidget(Spacer::create(), 190);
    networkPortHBox.addWidget(Spacer::create(), 0.5);
    pages[4].addWidget(&networkPortHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    networkMetaServerHBox.addWidget(Spacer::create(), 0.5);
    networkMetaServerHBox.addWidget(optionLabel(_("MetaServer")), 190);
    metaServerTextBox.setOnTextChange(std::bind(&OptionsMenu::onChangeOption, this, std::placeholders::_1));
    networkMetaServerHBox.addWidget(&metaServerTextBox, 290);
    metaServerTextBox.setText(settings.network.metaServer);
    networkMetaServerHBox.addWidget(Spacer::create(), 0.5);
    pages[4].addWidget(&networkMetaServerHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    // Two development captures in one row (the page has no room for another): the diagnostic
    // logs, and the separate, much larger AI decision log (up to 256 MB a game; the newest
    // 20 games / 2 GB are kept), which diagnostic logs alone no longer write.
    diagnosticLogsCheckbox.setText(_("Diagnostic logs"));
    diagnosticLogsCheckbox.setChecked(settings.general.diagnosticLogs);
    diagnosticLogsCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    aiDecisionLogCheckbox.setText(_("AI decision log"));
    aiDecisionLogCheckbox.setChecked(settings.general.aiDecisionLog);
    aiDecisionLogCheckbox.setOnClick(std::bind(&OptionsMenu::onChangeOption, this, true));
    diagnosticLogsHBox.addWidget(Spacer::create(), 0.5);
    diagnosticLogsHBox.addWidget(&diagnosticLogsCheckbox, 240);
    diagnosticLogsHBox.addWidget(&aiDecisionLogCheckbox, 240);
    diagnosticLogsHBox.addWidget(Spacer::create(), 0.5);
    pages[4].addWidget(&diagnosticLogsHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    restoreDefaultsHBox.addWidget(Spacer::create(), 0.5);
    restoreDefaultsButton.setText(_("Restore Config Defaults"));
    restoreDefaultsButton.setOnClick(std::bind(&OptionsMenu::onRestoreDefaults, this));
    restoreDefaultsHBox.addWidget(&restoreDefaultsButton, 320);
    restoreDefaultsHBox.addWidget(Spacer::create(), 0.5);
    pages[4].addWidget(&restoreDefaultsHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    clearDuneCityAssetsHBox.addWidget(Spacer::create(), 0.5);
    clearDuneCityAssetsButton.setText(_("Clear DuneCity Asset Cache"));
    clearDuneCityAssetsButton.setOnClick(
        std::bind(&OptionsMenu::onClearDuneCityAssets, this));
    clearDuneCityAssetsHBox.addWidget(&clearDuneCityAssetsButton, 320);
    clearDuneCityAssetsHBox.addWidget(Spacer::create(), 0.5);
    pages[4].addWidget(&clearDuneCityAssetsHBox, 32);
    pages[4].addWidget(VSpacer::create(6));

    backButton.setText(_("BACK"));
    backButton.setOnClick(std::bind(&OptionsMenu::onOptionsCancel, this));


    acceptButton.setText(_("APPLY"));
    acceptButton.setEnabled(false);
    acceptButton.setOnClick(std::bind(&OptionsMenu::onOptionsOK, this));


    windowWidget.addWidget(&backButton, Point(left + 30, getSize().y - 64), Point(220, 40));
    windowWidget.addWidget(&acceptButton, Point(left + 290, getSize().y - 64), Point(220, 40));
#ifdef DUNECITY_MOBILE
    fullScreenCheckbox.setEnabled(false);
#endif
    showPage(lastPage);
}

OptionsMenu::~OptionsMenu()
{
    ;
}

void OptionsMenu::showPage(int page) {
    lastPage = page;
    if(page != hotkeysPage) capturingHotkey = -1;
    for(int i = 0; i < 6; ++i) {
        pages[i].setVisible(i == page);
        pages[i].setEnabled(i == page);
        pageButtons[i].setToggleState(i == page);
    }
}

void OptionsMenu::updatePalettePreview() {
    // Render a sample without touching the active global theme or cached UI.
    // Back leaves the game exactly as it was; Apply rebuilds it through the
    // existing main-menu reinitialization path after saving the selection.
    DuneStyle previewStyle(paletteDropDownBox.getSelectedEntryIntData(),
                           uiSkinDropDownBox.getSelectedEntryIntData());
    palettePreview.setSurface(previewStyle.createButtonSurface(110, 28,
        _("Dune City"), false, false));
}

void OptionsMenu::rebuildGraphicsStyleChoices(int preferredStyle) {
    const bool allowDune2R = dune2rBetaCheckbox.isChecked();
    const int targetStyle = validatedGraphicsStyle(preferredStyle, allowDune2R);
    graphicsStyleDropDownBox.clearAllEntries();
    graphicsStyleDropDownBox.addEntry(_("Classic"), GRAPHICS_STYLE_CLASSIC);
    graphicsStyleDropDownBox.addEntry(_("Mega Drive"), GRAPHICS_STYLE_MEGADRIVE);
    graphicsStyleDropDownBox.addEntry(_("High Res"), GRAPHICS_STYLE_HIGHRES);
    graphicsStyleDropDownBox.addEntry(_("Sega High Res"), GRAPHICS_STYLE_SEGA_HIGHRES);
    if(allowDune2R) {
        graphicsStyleDropDownBox.addEntry(_("Dune 2R"), GRAPHICS_STYLE_DUNE2R);
    }
    int selectedIndex = 0;
    for(int i = 0; i < graphicsStyleDropDownBox.getNumEntries(); ++i) {
        if(graphicsStyleDropDownBox.getEntryIntData(i) == targetStyle) {
            selectedIndex = i;
            break;
        }
    }
    graphicsStyleDropDownBox.setSelectedItem(selectedIndex);
}

void OptionsMenu::updateGraphicsStylePreview() {
    graphicsStylePreview.setSurface(MegaDriveGraphics::createPreviewSwatchSurface(
        110, 28, graphicsStyleDropDownBox.getSelectedEntryIntData()));
}

void OptionsMenu::selectVoices(const std::string& voiceSet) {
    const auto found = std::find(voiceSets.begin(), voiceSets.end(), voiceSet);
    razorVoicesDropDownBox.setSelectedItem(found != voiceSets.end() ? static_cast<int>(found - voiceSets.begin()) : 0);
}

std::string OptionsMenu::getSelectedVoices() const {
    const int index = razorVoicesDropDownBox.getSelectedEntryIntData();
    return (index >= 0 && index < static_cast<int>(voiceSets.size())) ? voiceSets[index] : "";
}

std::string OptionsMenu::getSelectedSoundtrack() const {
    const int index = soundtrackDropDownBox.getSelectedEntryIntData();
    return (index >= 0 && index < static_cast<int>(soundtrackChoices.size())) ? soundtrackChoices[index].id : "";
}

void OptionsMenu::onChangeOption(bool bInteractive) {
    bool bChanged = false;

    bChanged |= (settings.general.playerName != nameTextBox.getText());
    int languageIndex = languageDropDownBox.getSelectedEntryIntData();
    if(languageIndex >= 0) {
        bChanged |= (settings.general.language != availLanguages[languageIndex].code);
    }
    const PlayerFactory::PlayerData* pPlayerData = PlayerFactory::getByIndex(aiDropDownBox.getSelectedEntryIntData());
    bChanged |= ((pPlayerData == nullptr) || (settings.ai.campaignAI != pPlayerData->getPlayerClass()));
    bChanged |= settings.general.scrollSpeed != scrollSpeedDropDownBox.getSelectedEntryIntData();
    bChanged |= settings.general.wasdCamera != wasdCameraCheckbox.isChecked();
    bChanged |= settings.general.leftClickOrders != leftClickOrdersCheckbox.isChecked();
    bChanged |= settings.general.invertRightDragPan != invertRightDragPanCheckbox.isChecked();
    bChanged |= settings.general.showMovementPaths != movementPathsCheckbox.isChecked();
    bChanged |= settings.general.showWeaponRanges != weaponRangesCheckbox.isChecked();
    bChanged |= settings.general.formationMoves != formationMovesCheckbox.isChecked();
    bChanged |= settings.general.diagnosticLogs != diagnosticLogsCheckbox.isChecked();
    bChanged |= settings.general.aiDecisionLog != aiDecisionLogCheckbox.isChecked();
#ifndef DUNECITY_MOBILE
    bChanged |= settings.video.interfaceHeight != interfaceSizeDropDownBox.getSelectedEntryIntData();
#endif
#ifdef __EMSCRIPTEN__
    bChanged |= (settings.video.width * 3 > settings.video.height * 4) != (aspectDropDownBox.getSelectedEntryIntData() == 1);
#endif
    bChanged |= (settings.general.playIntro != introCheckbox.isChecked());
    bChanged |= (settings.general.showTutorialHints != showTutorialHintsCheckbox.isChecked());
    bChanged |= (settings.general.duneCityCampaignSkin
                 != duneCityCampaignSkinDropDownBox.getSelectedEntryIntData());

    int selectedResolution = resolutionDropDownBox.getSelectedEntryIntData();
    if(selectedResolution >= 0) {
#ifdef DUNECITY_MOBILE
        bChanged |= settings.video.width != availScreenRes[selectedResolution].x;
        bChanged |= settings.video.interfaceHeight != availScreenRes[selectedResolution].y;
#else
        bChanged |= (settings.video.physicalWidth != availScreenRes[selectedResolution].x);
        bChanged |= (settings.video.physicalHeight != availScreenRes[selectedResolution].y);
#endif
    }
    bChanged |= (settings.video.preferredZoomLevel != zoomlevelDropDownBox.getSelectedEntryIntData());
    bChanged |= (settings.video.fullscreen != fullScreenCheckbox.isChecked());
    bChanged |= (settings.video.frameLimit != frameLimitCheckbox.isChecked());
    bChanged |= (settings.video.scaler != scalerDropDownBox.getSelectedEntry());
    bChanged |= (settings.video.showWatermark != showWatermarkCheckbox.isChecked());
    bChanged |= (settings.video.showHarvesterCount != showHarvesterCountCheckbox.isChecked());
    bChanged |= (settings.video.cursorVisibility != cursorVisibilityDropDownBox.getSelectedEntryIntData());
    bChanged |= (settings.video.cursorScale != cursorScaleDropDownBox.getSelectedEntryIntData());
    bChanged |= (settings.video.menuPalette != paletteDropDownBox.getSelectedEntryIntData());
    bChanged |= (settings.video.uiSkin != uiSkinDropDownBox.getSelectedEntryIntData());
    bChanged |= (settings.video.graphicsStyle != graphicsStyleDropDownBox.getSelectedEntryIntData());
    bChanged |= (settings.video.dune2rBeta != dune2rBetaCheckbox.isChecked());
    bChanged |= (settings.video.startMenuMode != startMenuModeDropDownBox.getSelectedEntryIntData());

    bChanged |= (settings.audio.playSFX != playSFXCheckbox.isChecked());
    bChanged |= (settings.audio.playMusic != playMusicCheckbox.isChecked());
    bChanged |= (settings.audio.playCreditsSFX != playCreditsSFXCheckbox.isChecked());
    bChanged |= (settings.audio.alternativeSoundtrack != alternativeSoundtrackCheckbox.isChecked());
    bChanged |= (settings.audio.modVoices != getSelectedVoices());
    bChanged |= (initialSoundtrack != getSelectedSoundtrack());

    bChanged |= (settings.gameOptions != currentGameOptions);

    bChanged |= (settings.network.serverPort != atoi(portTextBox.getText().c_str()));
    bChanged |= (settings.network.metaServer != metaServerTextBox.getText());
    bChanged |= (settings.hotkeys != pendingHotkeys);
    if(hotkeyListBox.getNumEntries() > 0 && displayedHotkeyWasd != wasdCameraCheckbox.isChecked()) refreshHotkeyList();

    acceptButton.setEnabled(bChanged);
}

void OptionsMenu::onOptionsOK() {
    std::string playername = nameTextBox.getText();
    if(playername.empty() && playername != settings.general.playerName) {
        showPage(0);
        openWindow(MsgBox::create(_("Please enter a Player Name.")));
        return;
    }

    int serverport = settings.network.serverPort;
    if(portTextBox.getText() != std::to_string(settings.network.serverPort)
       && (!parseString(portTextBox.getText(), serverport) || serverport <= 0 || serverport > 65535)) {
        showPage(4);
        openWindow(MsgBox::create(fmt::sprintf(_("Server Port must be between 1 and 65535!\nDefault Server Port is %d!"), DEFAULT_PORT)));
        return;
    }

    std::string metaserver = metaServerTextBox.getText();
    if(metaserver.empty() && metaserver != settings.network.metaServer) {
        showPage(4);
        openWindow(MsgBox::create(_("Please enter a MetaServer.")));
        return;
    }

    capturingHotkey = -1;

    settings.general.scrollSpeed = scrollSpeedDropDownBox.getSelectedEntryIntData();
    settings.general.wasdCamera=wasdCameraCheckbox.isChecked();
    settings.general.leftClickOrders=leftClickOrdersCheckbox.isChecked();
    settings.general.invertRightDragPan=invertRightDragPanCheckbox.isChecked();
    settings.general.showMovementPaths=movementPathsCheckbox.isChecked();
    settings.general.showWeaponRanges=weaponRangesCheckbox.isChecked();
    settings.general.formationMoves=formationMovesCheckbox.isChecked();
    settings.general.diagnosticLogs=diagnosticLogsCheckbox.isChecked();
    settings.general.aiDecisionLog=aiDecisionLogCheckbox.isChecked();
    settings.hotkeys = pendingHotkeys;
    settings.general.playerName = playername;
    const int languageIndex = languageDropDownBox.getSelectedEntryIntData();
    settings.general.language = (languageIndex < 0) ? "en" : availLanguages[languageIndex].code;
    settings.general.playIntro = introCheckbox.isChecked();
    settings.general.showTutorialHints = showTutorialHintsCheckbox.isChecked();
    settings.general.duneCityCampaignSkin =
        duneCityCampaignSkinDropDownBox.getSelectedEntryIntData() == 1 ? 1 : 0;

    const PlayerFactory::PlayerData* pPlayerData = PlayerFactory::getByIndex(aiDropDownBox.getSelectedEntryIntData());
    settings.ai.campaignAI = ((pPlayerData != nullptr) ? pPlayerData->getPlayerClass() : DEFAULTAIPLAYERCLASS);

    int selectedResolution = resolutionDropDownBox.getSelectedEntryIntData();
#ifdef DUNECITY_MOBILE
    if(selectedResolution >= 0) {
        settings.video.width = availScreenRes[selectedResolution].x;
        settings.video.height = availScreenRes[selectedResolution].y;
        settings.video.interfaceHeight = availScreenRes[selectedResolution].y;
    }
#else
    settings.video.physicalWidth = (selectedResolution >= 0) ? availScreenRes[selectedResolution].x : 0;
    settings.video.physicalHeight = (selectedResolution >= 0) ? availScreenRes[selectedResolution].y : 0;
#endif
    
    // Validate resolution settings
    if(settings.video.physicalWidth < SCREEN_MIN_WIDTH || settings.video.physicalHeight < SCREEN_MIN_HEIGHT) {
        openWindow(MsgBox::create(_("Invalid resolution selected. Please choose a valid resolution.")));
        return;
    }
    
#ifndef DUNECITY_MOBILE
    settings.video.interfaceHeight = interfaceSizeDropDownBox.getSelectedEntryIntData();

#ifdef __EMSCRIPTEN__
    const bool widescreen = aspectDropDownBox.getSelectedEntryIntData() == 1;
    // The backing surface takes the chosen shape before the interface size is
    // derived from it.
    settings.video.physicalWidth = interfaceWidthForHeight(settings.video.physicalHeight, widescreen);
#endif
    // The interface size decides how much the chosen resolution is enlarged:
    // Native keeps it 1:1, Automatic applies the enlargement factor, a preset
    // takes the shape of the window. setVideoMode() derives the same size from
    // what actually ends up on screen.
    {
        const SDL_Point logical = interfaceLogicalSize(settings.video.interfaceHeight,
                                                       settings.video.physicalWidth,
                                                       settings.video.physicalHeight);
        settings.video.width = logical.x;
        settings.video.height = logical.y;
    }
#endif

#ifdef __EMSCRIPTEN__
    // A fixed preset keeps its exact 4:3 or 16:9 width in the browser, where
    // the player chooses the screen shape.
    if(settings.video.interfaceHeight > 0) {
        settings.video.width = interfaceWidthForHeight(settings.video.interfaceHeight, widescreen);
        settings.video.height = settings.video.interfaceHeight;
    }
#endif
    settings.video.preferredZoomLevel = zoomlevelDropDownBox.getSelectedEntryIntData();
    settings.video.scaler = scalerDropDownBox.getSelectedEntry();
    settings.video.fullscreen = fullScreenCheckbox.isChecked();
    settings.video.frameLimit = frameLimitCheckbox.isChecked();
    settings.video.showWatermark = showWatermarkCheckbox.isChecked();
    settings.video.showHarvesterCount = showHarvesterCountCheckbox.isChecked();
    settings.video.cursorVisibility = cursorVisibilityDropDownBox.getSelectedEntryIntData();
    settings.video.cursorScale = cursorScaleDropDownBox.getSelectedEntryIntData();
    settings.video.menuPalette = validatedMenuPalette(paletteDropDownBox.getSelectedEntryIntData());
    settings.video.uiSkin = validatedUISkin(uiSkinDropDownBox.getSelectedEntryIntData());
    settings.video.dune2rBeta = dune2rBetaCheckbox.isChecked();
    settings.video.graphicsStyle = validatedGraphicsStyle(
        graphicsStyleDropDownBox.getSelectedEntryIntData(), settings.video.dune2rBeta);
    if(!settings.video.dune2rBeta && pGFXManager != nullptr) {
        pGFXManager->setDune2RVisualsEnabled(false, true);
    }
    settings.video.startMenuMode = validatedStartMenuMode(startMenuModeDropDownBox.getSelectedEntryIntData());

    const std::string modVoices = getSelectedVoices();
    const bool voicesChanged = settings.audio.modVoices != modVoices;
    settings.audio.modVoices = modVoices;
    const std::string selectedSoundtrack = getSelectedSoundtrack();
    const bool soundtrackChoiceChanged = (initialSoundtrack != selectedSoundtrack);
    const bool soundtrackChanged = settings.audio.alternativeSoundtrack != alternativeSoundtrackCheckbox.isChecked()
        || soundtrackChoiceChanged;
    if(soundtrackChoiceChanged) {
        settings.audio.soundtrack = selectedSoundtrack;
        settings.audio.cdSoundtrack = false;
    }
    settings.audio.alternativeSoundtrack = alternativeSoundtrackCheckbox.isChecked();
    settings.audio.playSFX = playSFXCheckbox.isChecked();
    settings.audio.playMusic = playMusicCheckbox.isChecked();
    settings.audio.playCreditsSFX = playCreditsSFXCheckbox.isChecked();

    if(currentGameOptions != effectiveGameOptions) saveGameOptionsAsDefaults(currentGameOptions);

    settings.network.serverPort = serverport;
    settings.network.metaServer = metaserver;

    saveConfiguration2File();
    WebRuntime::syncPersistentFiles();

    // sound is not reinitialized when restarting
    // => music and sound player do not reload settings
    soundPlayer->setSound(settings.audio.playSFX);
    if(voicesChanged && pSFXManager != nullptr) pSFXManager->reloadVoices();
    if(soundtrackChanged) {
        musicPlayer.reset();
        musicPlayer = createMusicPlayer();
        musicPlayer->changeMusic(MUSIC_MENU);
    } else if(musicPlayer->isMusicOn() != settings.audio.playMusic) {
        musicPlayer->setMusic(settings.audio.playMusic);
        musicPlayer->changeMusic(MUSIC_INTRO);
    }

    quit(MENU_QUIT_REINITIALIZE);
}

void OptionsMenu::onOptionsCancel() {
    quit();
}

void OptionsMenu::onGameOptions() {
    openWindow(GameOptionsWindow::create(currentGameOptions));
}

// A path on lines short enough for a message box.
static std::string wrapPath(const std::string& path) {
    constexpr std::size_t kLine = 60;
    std::string text, line, part;
    for(std::size_t i = 0; i < path.size(); ++i) {
        part += path[i];
        if(path[i] != '/' && path[i] != '\\' && i + 1 < path.size()) continue;
        if(!line.empty() && line.size() + part.size() > kLine) {
            text += line + "\n";
            line.clear();
        }
        line += part;
        part.clear();
    }
    return text + line;
}

// Takes effect at once, without Apply: it is a request for the next start, not a setting in the
// file that the switch is about to move.
void OptionsMenu::onPortableMode() {
    const bool on = portableModeCheckbox.isChecked();
    const std::string blocked = PortableMode::request(on);
    if(!blocked.empty()) {
        portableModeCheckbox.setChecked(PortableMode::requested());
        openWindow(MsgBox::create(fmt::sprintf(
            _("DuneCity cannot write to this folder:\n%s\n\nMove the game to a folder you can write to first.\nOn Windows, use the ZIP download."), wrapPath(blocked))));
        return;
    }
    if(on == (fnkdatPortableDir() != nullptr)) return;  // Back to how the game is running.
    openWindow(MsgBox::create(on
        ? fmt::sprintf(_("Portable mode starts the next time you open the game.\n\nYour settings, saves, maps and mods are then copied to:\n%s\n\nThe old files stay where they are."), wrapPath(PortableMode::folder()))
        : _("Portable mode ends the next time you open the game.\n\nYour settings, saves, maps and mods are then copied back\nto your user profile. The UserData folder stays where it is.")));
}

void OptionsMenu::onRestoreDefaults() {
    // Restore config files
    if (restoreDefaultConfigs()) {
        // Forget the player's game option choices for this mod too, so the
        // mod's own defaults come back.
        const std::string section = userGameOptionsSection();
        if(!section.empty()) {
            INIFile config(getConfigFilepath());
            if(config.hasSection(section)) {
                config.removeSection(section);
                config.saveChangesTo(getConfigFilepath());
            }
        }
        effectiveGameOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        currentGameOptions = effectiveGameOptions;

        std::string successMessage = _(
            "Config files restored successfully!\n\n"
            "ObjectData.ini, QuantBot Config.ini and the game\n"
            "option defaults have been reset.\n\n"
            "IMPORTANT: Changes will take effect on next game start.\n"
            "Please restart the game.");
        MsgBox* pMsgBox = MsgBox::create(successMessage);
        openWindow(pMsgBox);
    } else {
        std::string errorMessage = _(
            "ERROR: Failed to restore config files!\n\n"
            "Check the log file for details.");
        MsgBox* pMsgBox = MsgBox::create(errorMessage);
        pMsgBox->setTextColor(COLOR_RED);
        openWindow(pMsgBox);
    }
}

void OptionsMenu::onClearDuneCityAssets() {
    // Presentation-only recovery: this removes the managed graphics_skins cache
    // and nothing else. ModManager restores the bundled payload on next start.
    if(ModManager::instance().clearDunecityGraphicsCache()) {
        openWindow(MsgBox::create(
            _("DuneCity graphics cache cleared.\n\n"
              "Your saves, settings and mods were not changed.\n"
              "Restart the game to restore the bundled assets.")));
    } else {
        MsgBox* pMsgBox = MsgBox::create(
            _("ERROR: The DuneCity graphics cache could not be cleared.\n\n"
              "Check the log file for details."));
        pMsgBox->setTextColor(COLOR_RED);
        openWindow(pMsgBox);
    }
}

void OptionsMenu::saveConfiguration2File() {
    INIFile myINIFile(getConfigFilepath());

    myINIFile.setIntValue("General","Scroll Speed",settings.general.scrollSpeed);
    myINIFile.setBoolValue("General","WASD Camera",settings.general.wasdCamera);
    myINIFile.setBoolValue("General","Left Click Orders",settings.general.leftClickOrders);
    myINIFile.setBoolValue("General","Invert Right-Drag Pan",settings.general.invertRightDragPan);
    myINIFile.setBoolValue("General","Movement Paths",settings.general.showMovementPaths);
    myINIFile.setBoolValue("General","Show Objectives",settings.general.showObjectives);
    myINIFile.setBoolValue("General","Show Graphics Button",settings.general.showGraphicsButton);
    myINIFile.setBoolValue("General","Weapon Ranges",settings.general.showWeaponRanges);
    myINIFile.setBoolValue("General","Formation Moves",settings.general.formationMoves);
    myINIFile.setIntValue("General","Formation Shape",settings.general.formationShape);
    myINIFile.setBoolValue("General","Diagnostic Logs",settings.general.diagnosticLogs);
    myINIFile.setBoolValue("General","AI Decision Log",settings.general.aiDecisionLog);
    myINIFile.setBoolValue("General","Play Intro",settings.general.playIntro);
    myINIFile.setBoolValue("General","Show Tutorial Hints",settings.general.showTutorialHints);
    myINIFile.setIntValue("General","DuneCity Campaign Skin",settings.general.duneCityCampaignSkin);
    myINIFile.setBoolValue("General","Multiple Players Per House",settings.general.multiplePlayersPerHouse);
    myINIFile.setBoolValue("General","Campaign Online",settings.general.campaignOnline);
    myINIFile.setBoolValue("General","Custom Game Online",settings.general.customGameOnline);
    myINIFile.setStringValue("General","Custom Game Mod",settings.general.customGameMod);

    myINIFile.setIntValue("Video","Physical Width",settings.video.physicalWidth);
    myINIFile.setIntValue("Video","Physical Height",settings.video.physicalHeight);
    myINIFile.setIntValue("Video","Width",settings.video.width);
    myINIFile.setIntValue("Video","Height",settings.video.height);
    myINIFile.setIntValue("Video","Interface Height",settings.video.interfaceHeight);
    myINIFile.setBoolValue("Video","Fullscreen",settings.video.fullscreen);
    myINIFile.setBoolValue("Video","FrameLimit",settings.video.frameLimit);
    myINIFile.setIntValue("Video","Preferred Zoom Level",settings.video.preferredZoomLevel);
    myINIFile.setStringValue("Video","Scaler",settings.video.scaler);
    myINIFile.setBoolValue("Video","RotateUnitGraphics",settings.video.rotateUnitGraphics);
    myINIFile.setBoolValue("Video","Show Watermark",settings.video.showWatermark);
    myINIFile.setBoolValue("Video","Show Harvester Count",settings.video.showHarvesterCount);
    myINIFile.setIntValue("Video","Cursor Visibility",settings.video.cursorVisibility);
    myINIFile.setIntValue("Video","Cursor Scale",settings.video.cursorScale);
    myINIFile.setIntValue("Video","Menu Palette",settings.video.menuPalette);
    myINIFile.setIntValue("Video","UI Skin",settings.video.uiSkin);
    myINIFile.setIntValue("Video","Graphics Style",settings.video.graphicsStyle);
    myINIFile.setBoolValue("Video","Dune 2R Beta",settings.video.dune2rBeta);
    myINIFile.setIntValue("Video","Start Menu Mode",settings.video.startMenuMode);

    myINIFile.setStringValue("General","Player Name",settings.general.playerName);
    myINIFile.setStringValue("General","Language",settings.general.language);

    myINIFile.setStringValue("AI","Campaign AI",settings.ai.campaignAI);

    myINIFile.setBoolValue("Audio","Play SFX",settings.audio.playSFX);
    myINIFile.setBoolValue("Audio","Play Music",settings.audio.playMusic);
    myINIFile.setStringValue("Audio", "Soundtrack", settings.audio.soundtrack);
    myINIFile.setBoolValue("Audio", "Alternative Soundtrack", settings.audio.alternativeSoundtrack);
    myINIFile.setBoolValue("Audio", "CD Soundtrack", settings.audio.cdSoundtrack);
    myINIFile.setStringValue("Audio", "Mod Voices", settings.audio.modVoices);
    myINIFile.setBoolValue("Audio","Play Credits SFX",settings.audio.playCreditsSFX);

    myINIFile.setIntValue("Game Options","Game Speed",settings.gameOptions.gameSpeed);
    myINIFile.removeKey("Game Options","Structures Degrade On Concrete");
    myINIFile.setBoolValue("Game Options","Concrete Required",settings.gameOptions.concreteRequired);
    myINIFile.setBoolValue("Game Options","Fog of War",settings.gameOptions.fogOfWar);
    myINIFile.setBoolValue("Game Options","Start with Explored Map",settings.gameOptions.startWithExploredMap);
    myINIFile.setBoolValue("Game Options","Instant Build",settings.gameOptions.instantBuild);
    myINIFile.setBoolValue("Game Options","Only One Palace",settings.gameOptions.onlyOnePalace);
    myINIFile.setBoolValue("Game Options","Rocket-Turrets Need Power",settings.gameOptions.rocketTurretsNeedPower);
    myINIFile.setBoolValue("Game Options","Sandworms Respawn",settings.gameOptions.sandwormsRespawn);
    myINIFile.setBoolValue("Game Options","Killed Sandworms Drop Spice",settings.gameOptions.killedSandwormsDropSpice);
    myINIFile.setBoolValue("Game Options","Manual Carryall Drops",settings.gameOptions.manualCarryallDrops);
    myINIFile.setIntValue("Game Options","Maximum Number of Units Override",settings.gameOptions.maximumNumberOfUnitsOverride);
    myINIFile.setIntValue("Game Options","Maximum Number of Harvesters Override",settings.gameOptions.maximumNumberOfHarvestersOverride);
    myINIFile.setIntValue("Game Options","Maximum Number of Construction Yards Override",settings.gameOptions.maximumNumberOfConstructionYardsOverride);
    myINIFile.setBoolValue("Game Options", "Original Unit Damage", settings.gameOptions.originalUnitDamage);
    myINIFile.setBoolValue("Game Options", "Plan Building Sites", settings.gameOptions.planBuildingSites);
    myINIFile.setBoolValue("Game Options", "Continuous Ground Steps", settings.gameOptions.continuousGroundSteps);
    myINIFile.setBoolValue("Game Options", "Retry Planned Placement", settings.gameOptions.retryPlannedPlacement);
    myINIFile.setBoolValue("Game Options", "Shared Yard Queue", settings.gameOptions.sharedYardQueue);
    myINIFile.setBoolValue("Game Options", "Shared Factory Queue", settings.gameOptions.sharedFactoryQueue);
    myINIFile.setBoolValue("Game Options", "Slow City Year", settings.gameOptions.slowCityYear);
    myINIFile.setBoolValue("Game Options", "Micropolis Land Value", settings.gameOptions.micropolisLandValue);
    myINIFile.setBoolValue("Game Options", "Research Lab", settings.gameOptions.researchLab);
    myINIFile.setIntValue("Game Options", "Research Pace", static_cast<int>(settings.gameOptions.researchPace));
    myINIFile.setBoolValue("Game Options", "Trooper Anti-Air", settings.gameOptions.trooperAntiAir);
    myINIFile.setBoolValue("Game Options", "Trooper Ornithopter Reach", settings.gameOptions.trooperOrnithopterReach);
    myINIFile.setBoolValue("Game Options", "City Plane Defence", settings.gameOptions.cityPlaneDefence);
    myINIFile.setBoolValue("Game Options", "City Plane Bombing", settings.gameOptions.cityPlaneBombing);
    myINIFile.setBoolValue("Game Options", "Airport Ornithopter Patrol", settings.gameOptions.airportOrnithopterPatrol);
    myINIFile.setBoolValue("Game Options", "City Plane Carpet Bombing", settings.gameOptions.cityPlaneCarpetBombing);
    myINIFile.setBoolValue("Game Options", "City Plane Bombing Runs", settings.gameOptions.cityPlaneBombingRuns);
    myINIFile.setBoolValue("Game Options", "City Plane Purchase", settings.gameOptions.cityPlanePurchase);
    myINIFile.removeKey("Game Options", "City Plane Build Time");   // retired at protocol 202
    myINIFile.setBoolValue("Game Options", "City Plane Free Per Airport", settings.gameOptions.cityPlaneFreePerAirport);
    myINIFile.setBoolValue("Game Options", "City Plane Crash Bombs", settings.gameOptions.cityPlaneCrashBombs);
    myINIFile.removeKey("Game Options", "Zone Garrisons");
    myINIFile.removeKey("Game Options", "AI Infantry Tactics");
    myINIFile.setBoolValue("Game Options", "Garrisoning and Capturing", settings.gameOptions.garrisoningAndCapturing);
    myINIFile.setBoolValue("Game Options", "All Units for All Houses", settings.gameOptions.allUnitsForAllHouses);
    myINIFile.setBoolValue("Game Options", "Fremen Palace Worm", settings.gameOptions.fremenPalaceWorm);
    myINIFile.setBoolValue("Game Options", "Parks Count As Roads", settings.gameOptions.parksCountAsRoads);
    myINIFile.setBoolValue("Game Options", "Saboteur Hunt", settings.gameOptions.saboteurHunt);
    myINIFile.setBoolValue("Game Options", "Saboteurs Skip City Zones", settings.gameOptions.saboteurSkipsCityZones);
    myINIFile.setBoolValue("Game Options", "Hospital Care", settings.gameOptions.hospitalCare);
    myINIFile.setBoolValue("Game Options", "Wounded Infantry Seek Hospital", settings.gameOptions.woundedInfantrySeekHospital);
    myINIFile.setBoolValue("Game Options", "Turrets Can Fire On Buildings", settings.gameOptions.turretsFireOnBuildings);
    myINIFile.setBoolValue("Game Options", "Starport Population", settings.gameOptions.starportPopulation);
    myINIFile.setBoolValue("Game Options","Immortal Human Player",settings.gameOptions.immortalHumanPlayer);

    myINIFile.setIntValue("Network","ServerPort",settings.network.serverPort);
    myINIFile.setStringValue("Network","MetaServer",settings.network.metaServer);
    for(const auto& [key, value] : settings.hotkeys.toEntries()) myINIFile.setStringValue("Hotkeys", key, value);

    myINIFile.saveChangesTo(getConfigFilepath());
}

void OptionsMenu::determineAvailableScreenResolutions() {
    availScreenRes.clear();
#ifdef __EMSCRIPTEN__
    // Browser backing buffers are independent of OS display modes and may be
    // larger than the viewport. The shell scales them to fit.
    for(const Coord size : {Coord(640, 480), Coord(854, 480), Coord(800, 600),
            Coord(960, 540), Coord(1024, 768), Coord(1280, 720), Coord(1280, 800),
            Coord(1280, 960), Coord(1366, 768), Coord(1440, 900), Coord(1600, 900),
            Coord(1600, 1200), Coord(1680, 1050), Coord(1920, 1080), Coord(1920, 1200),
            Coord(2560, 1440), Coord(2560, 1600), Coord(3440, 1440), Coord(3840, 2160)}) {
        availScreenRes.push_back(size);
    }
    const Coord current(settings.video.physicalWidth, settings.video.physicalHeight);
    if(std::find(availScreenRes.begin(), availScreenRes.end(), current) == availScreenRes.end()) {
        availScreenRes.insert(availScreenRes.begin(), current);
    }
    return;
#endif
#ifdef DUNECITY_MOBILE
    availScreenRes.emplace_back(640, 480);
    availScreenRes.emplace_back(854, 480);
    availScreenRes.emplace_back(800, 600);
    availScreenRes.emplace_back(1067, 600);
    availScreenRes.emplace_back(1024, 768);
    availScreenRes.emplace_back(1366, 768);
    return;
#endif

    // Safety check: ensure window exists before trying to get display index
    if(window == nullptr) {
        SDL_Log("Warning: Window not available, using fallback resolutions");
        // Use fallback resolutions
        availScreenRes.emplace_back(640, 480 );    // VGA (4:3)
        availScreenRes.emplace_back(800, 600 );    // SVGA (4:3)
        availScreenRes.emplace_back(1024, 768 );   // XGA (4:3)
        availScreenRes.emplace_back(1280, 720 );   // WXGA (16:9)
        availScreenRes.emplace_back(1280, 1024 );  // SXGA (5:4)
        availScreenRes.emplace_back(1920, 1080 );  // 1080p (16:9)
        return;
    }

    SDL_DisplayMode displayMode;
    int displayIndex = SDL_GetWindowDisplayIndex(window);
    
    // Safety check: ensure display index is valid
    if(displayIndex < 0) {
        SDL_Log("Warning: Invalid display index, using fallback resolutions");
        displayIndex = 0; // Use primary display
    }
    
    int numDisplayModes = SDL_GetNumDisplayModes(displayIndex);
    
    // Safety check: ensure we have display modes
    if(numDisplayModes <= 0) {
        SDL_Log("Warning: No display modes available, using fallback resolutions");
        availScreenRes.emplace_back(640, 480 );    // VGA (4:3)
        availScreenRes.emplace_back(800, 600 );    // SVGA (4:3)
        availScreenRes.emplace_back(1024, 768 );   // XGA (4:3)
        availScreenRes.emplace_back(1280, 720 );   // WXGA (16:9)
        availScreenRes.emplace_back(1280, 1024 );  // SXGA (5:4)
        availScreenRes.emplace_back(1920, 1080 );  // 1080p (16:9)
        return;
    }
    
    // Screen coordinates differ from backing pixels on Retina displays. A
    // fitted window can render 1080p even on a 1440x900-point desktop.
    SDL_Rect displayBounds = {0, 0, 0, 0};
    const bool haveDisplayBounds = (SDL_GetDisplayBounds(displayIndex, &displayBounds) == 0
                                    && displayBounds.w > 0 && displayBounds.h > 0);
    SDL_Point windowSize = {0, 0}, outputSize = {0, 0};
    SDL_GetWindowSize(window, &windowSize.x, &windowSize.y);
    if(renderer) SDL_GetRendererOutputSize(renderer, &outputSize.x, &outputSize.y);
    const SDL_Point renderLimit = displayVideoResolutionLimit(
        {displayBounds.w, displayBounds.h}, windowSize, outputSize);

    for(int i = numDisplayModes-1; i >=0; i--) {
        if(SDL_GetDisplayMode(displayIndex, i, &displayMode) == 0) {
            Coord screenRes(displayMode.w, displayMode.h);
            const bool fitsDisplay = !haveDisplayBounds
                                     || (screenRes.x <= renderLimit.x && screenRes.y <= renderLimit.y);
            if(fitsDisplay && screenRes.x >= SCREEN_MIN_WIDTH && screenRes.y >= SCREEN_MIN_HEIGHT) {
                if(std::find(availScreenRes.begin(), availScreenRes.end(), screenRes) == availScreenRes.end()) {
                    // not yet in the list (might happen if e.g. multiple refresh rates are reported)
                    availScreenRes.push_back(screenRes);
                }
            }
        }
    }

    // Display drivers need not enumerate every useful render size. Include
    // common choices supported by the backing pixels, independently of OS modes.
    if(haveDisplayBounds) {
        for(const Coord size : {Coord(1280, 720), Coord(1600, 900), Coord(1920, 1080),
                                Coord(2560, 1440)}) {
            if(size.x <= renderLimit.x && size.y <= renderLimit.y
               && std::find(availScreenRes.begin(), availScreenRes.end(), size) == availScreenRes.end())
                availScreenRes.push_back(size);
        }
        std::sort(availScreenRes.begin(), availScreenRes.end(), [](const Coord& a, const Coord& b) {
            return a.x < b.x || (a.x == b.x && a.y < b.y);
        });
    }

    if(availScreenRes.empty()) {
        // Not possible or not available
        // try some standard resolutions

        availScreenRes.emplace_back(640, 480 );    // VGA (4:3)
        availScreenRes.emplace_back(800, 480 );    // WVGA (5:3)
        availScreenRes.emplace_back(800, 600 );    // SVGA (4:3)
        availScreenRes.emplace_back(960, 540 );    // Quarter HD (16:9)
        availScreenRes.emplace_back(960, 720 );    // ? (4:3)
        availScreenRes.emplace_back(1024, 576 );   // WSVGA (16:9)
        availScreenRes.emplace_back(1024, 640 );   // ? (16:10)
        availScreenRes.emplace_back(1024, 768 );   // XGA (4:3)
        availScreenRes.emplace_back(1152, 864 );   // XGA+ (4:3)
        availScreenRes.emplace_back(1280, 720 );  // WXGA (16:9)
        availScreenRes.emplace_back(1280, 768 );   // WXGA (5:3)
        availScreenRes.emplace_back(1280, 800 );   // WXGA (16:10)
        availScreenRes.emplace_back(1280, 960 );   // SXGA- (4:3)
        availScreenRes.emplace_back(1280, 1024 );  // SXGA (5:4)
        availScreenRes.emplace_back(1366, 768 );   // HDTV 720p (~16:9)
        availScreenRes.emplace_back(1400, 1050 );  // SXGA+ (4:3)
        availScreenRes.emplace_back(1440, 900 );   // WXGA+ (16:10)
        availScreenRes.emplace_back(1440, 1080 );  // ? (4:3)
        availScreenRes.emplace_back(1600, 900 );   // WSXGA (16:9)
        availScreenRes.emplace_back(1600, 1200 );  // UXGA (4:3)
        availScreenRes.emplace_back(1680, 1050 );  // WSXGA+ (16:10)
        availScreenRes.emplace_back(1920, 1080 );  // 1080p (16:9)
        availScreenRes.emplace_back(1920, 1200 );  // WUXGA (16:10)
        availScreenRes.emplace_back(2560, 1440 );  // WQHD (16:9)
        availScreenRes.emplace_back(2560, 1600 );  // WQXGA (16:10)
        availScreenRes.emplace_back(3840, 2160 );  // 2160p (16:9)
    }

    Coord currentRes(settings.video.physicalWidth, settings.video.physicalHeight);

    if(std::find(availScreenRes.begin(), availScreenRes.end(), currentRes) == availScreenRes.end()) {
        // not yet in the list
        availScreenRes.insert(availScreenRes.begin(), currentRes);
    }
}

void OptionsMenu::onChildWindowClose(Window* pChildWindow) {
    GameOptionsWindow* pGameOptionsWindow = dynamic_cast<GameOptionsWindow*>(pChildWindow);
    if(pGameOptionsWindow != nullptr) {
        currentGameOptions = pGameOptionsWindow->getGameOptions();

        onChangeOption(true);
    }
}

std::string OptionsMenu::hotkeyEntryText(Hotkeys::Action action) const {
    // The effective key for the WASD choice currently ticked on the Controls tab.
    const std::string key = Hotkeys::displayName(pendingHotkeys.effective(action, wasdCameraCheckbox.isChecked()));
    return _(Hotkeys::info(action).label) + ":  " + (key.empty() ? _("unbound") : key);
}

void OptionsMenu::refreshHotkeyList() {
    displayedHotkeyWasd = wasdCameraCheckbox.isChecked();
    for(const Hotkeys::ActionInfo& action : Hotkeys::actions()) {
        const int index = static_cast<int>(action.action);
        const std::string text = hotkeyEntryText(action.action);
        if(index < hotkeyListBox.getNumEntries()) {
            if(hotkeyListBox.getEntry(index) != text) hotkeyListBox.setEntry(index, text);
        } else {
            hotkeyListBox.addEntry(text, index);
        }
    }
}

void OptionsMenu::onHotkeyChange() {
    const int index = hotkeyListBox.getSelectedEntryIntData();
    if(index < 0 || index >= Hotkeys::actionCount) {
        hotkeyStatusLabel.setText(_("Select a command first."));
        return;
    }
    capturingHotkey = index;
    hotkeyStatusLabel.setText(fmt::sprintf(_("Press the new key for %s (Esc cancels)."),
                                           _(Hotkeys::info(static_cast<Hotkeys::Action>(index)).label)));
}

void OptionsMenu::onHotkeyClear() {
    capturingHotkey = -1;
    const int index = hotkeyListBox.getSelectedEntryIntData();
    if(index < 0 || index >= Hotkeys::actionCount) {
        hotkeyStatusLabel.setText(_("Select a command first."));
        return;
    }
    assignHotkey(static_cast<Hotkeys::Action>(index), Hotkeys::Binding{});
}

void OptionsMenu::onHotkeyDefaults() {
    capturingHotkey = -1;
    pendingHotkeys = Hotkeys::Bindings::defaults();
    refreshHotkeyList();
    hotkeyStatusLabel.setText(_("Default hotkeys restored. Apply keeps them, Back discards them."));
    onChangeOption(true);
}

bool OptionsMenu::assignHotkey(Hotkeys::Action action, const Hotkeys::Binding& binding) {
    const std::string label = _(Hotkeys::info(action).label);
    const Hotkeys::AssignResult result = Hotkeys::assign(pendingHotkeys, action, binding);
    switch(result.outcome) {
        case Hotkeys::AssignOutcome::Rejected:
            hotkeyStatusLabel.setText(fmt::sprintf(_("%s: %s."), Hotkeys::displayName(binding), _(result.reason)));
            return false;
        case Hotkeys::AssignOutcome::Unchanged:
            hotkeyStatusLabel.setText(fmt::sprintf(_("%s is unchanged."), label));
            return true;
        case Hotkeys::AssignOutcome::Assigned:
            break;
    }
    if(!binding.bound()) {
        hotkeyStatusLabel.setText(fmt::sprintf(_("%s is now unbound."), label));
    } else if(result.displaced) {
        hotkeyStatusLabel.setText(fmt::sprintf(_("%s now uses %s; %s is unbound."), label, Hotkeys::displayName(binding),
                                               _(Hotkeys::info(*result.displaced).label)));
    } else {
        hotkeyStatusLabel.setText(fmt::sprintf(_("%s now uses %s."), label, Hotkeys::displayName(binding)));
    }
    refreshHotkeyList();
    onChangeOption(true);
    return true;
}

void OptionsMenu::handleHotkeyCapture(const SDL_KeyboardEvent& key) {
    const auto action = static_cast<Hotkeys::Action>(capturingHotkey);
    const Hotkeys::Capture captured = Hotkeys::capture(key.keysym.sym, key.keysym.mod);
    switch(captured.kind) {
        case Hotkeys::CaptureKind::Waiting:
            return;
        case Hotkeys::CaptureKind::Cancel:
            capturingHotkey = -1;
            hotkeyStatusLabel.setText(_("Change cancelled."));
            return;
        case Hotkeys::CaptureKind::Rejected:
            // Keep waiting so the player can press another key.
            hotkeyStatusLabel.setText(fmt::sprintf(_("%s. Press another key (Esc cancels)."), _(captured.reason)));
            return;
        case Hotkeys::CaptureKind::Captured:
            if(assignHotkey(action, captured.binding)) {
                capturingHotkey = -1;
            } else {
                hotkeyStatusLabel.setText(hotkeyStatusLabel.getText() + " " + _("Press another key (Esc cancels)."));
            }
            return;
    }
}

bool OptionsMenu::doInput(SDL_Event& event) {
    // While a hotkey is being captured the key press belongs to the capture: Escape cancels it
    // instead of leaving Settings, and no text reaches a text box.
    if(capturingHotkey >= 0 && !hasChildWindow()) {
        if(event.type == SDL_KEYDOWN) {
            handleHotkeyCapture(event.key);
            return !isQuiting();
        }
        if(event.type == SDL_TEXTINPUT) return !isQuiting();
        if(event.type == SDL_MOUSEBUTTONDOWN) {
            capturingHotkey = -1;
            hotkeyStatusLabel.setText(_("Change cancelled."));
        }
    }
    return MenuBase::doInput(event);
}
