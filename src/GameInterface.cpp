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

#include <GameInterface.h>
#include <cctype>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/FontManager.h>
#include <House.h>
#include <Command.h>
#include <players/Player.h>
#include <players/QuantBot.h>
#include <Game.h>
#include <Network/NetworkManager.h>
#include <units/UnitBase.h>

#include <ObjectBase.h>
#include <GUI/ObjectInterfaces/ObjectInterface.h>
#include <GUI/ObjectInterfaces/MultiUnitInterface.h>

#include <misc/CursorAppearance.h>
#include <misc/draw_util.h>
#include <misc/SDL2pp.h>
#include <misc/format.h>
#include <misc/MobilePlatform.h>

#include <dunecity/CitySimulation.h>
#include <dunecity/CityBudget.h>
#include <dunecity/CityEvaluation.h>

#include <mod/ModManager.h>
#include <mod/ModInfo.h>
#include <config.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <sand.h>
#include <structures/BuilderBase.h>

namespace {
// The stacked sidebar controls are laid out from one cursor rather than from
// hardcoded offsets. Adding the Stats item made an eight-row city stack, so
// the row pitch is tightened from 40 to 38 - the buttons keep their full
// 36-pixel click target and the whole stack still ends above the 480-line
// minimum supported interface height.
constexpr int kSidebarRowHeight = 36;
constexpr int kSidebarRowPitch = 38;
// The tool row's icon buttons: the 26-pixel action icons of the unit panels (UnitActionBar),
// on every platform, so the whole stack below still ends above the 480-line minimum.
constexpr int kToolIconSize = 26;
constexpr int kToolRowGap = 2;

/// Short sidebar labels: the full names ("Heavy Vehicle Factory (5)") only fit the row at an
/// unreadable font size. The tooltip keeps the full name.
std::string builderShortcutLabel(int itemID) {
    switch(itemID) {
        case Structure_ConstructionYard:  return _("Con. Yard");
        case Structure_LightFactory:      return _("Light Factory");
        case Structure_HeavyFactory:      return _("Heavy Factory");
        case Structure_HighTechFactory:   return _("Hi-Tech");
        case Structure_StarPort:          return _("Starport");
        case Structure_ChaosFactory:      return _("Chaos Factory");
        default:                          return resolveItemName(itemID);
    }
}

/// The QuantBot partner sharing the local human's house, if any (docs/ai-roles.md).
const QuantBot* localAiPartner() {
    if(!pLocalHouse || !pLocalPlayer || currentGame->isObserving() || currentGame->isReplay()) return nullptr;
    for(const auto& player : pLocalHouse->getPlayerList())
        if(const auto* bot = dynamic_cast<const QuantBot*>(player.get())) return bot;
    return nullptr;
}

std::string aiRoleLabel(AIRole role) {
    switch(role) {
        case AIRole::Off:     return _("AI: None");
        case AIRole::Builder: return _("AI: Build");
        case AIRole::Fighter: return _("AI: Fight");
        case AIRole::Both:
        default:              return _("AI: Both");
    }
}

/// The click order None, Build, Fight, Both, None...
AIRole nextAiRole(AIRole role) {
    switch(role) {
        case AIRole::Off:     return AIRole::Builder;
        case AIRole::Builder: return AIRole::Fighter;
        case AIRole::Fighter: return AIRole::Both;
        case AIRole::Both:
        default:              return AIRole::Off;
    }
}

/// The repair row's option switch: an up and a down arrow, the sign for "switch the option".
sdl2::surface_ptr createOptionSwitchSymbol() {
    constexpr int width = 11, arrowRows = 6, gap = 3, height = 2 * arrowRows + gap;
    sdl2::surface_ptr symbol{SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_RGBA32)};
    if(!symbol) return symbol;
    SDL_FillRect(symbol.get(), nullptr, SDL_MapRGBA(symbol->format, 0, 0, 0, 0));
    const Uint32 white = SDL_MapRGBA(symbol->format, 255, 255, 255, 255);
    for(int row = 0; row < arrowRows; ++row) {
        drawHLine(symbol.get(), width / 2 - row, row, width / 2 + row, white);
        drawHLine(symbol.get(), width / 2 - row, height - 1 - row, width / 2 + row, white);
    }
    return symbol;
}
}

void SkipMissionButton::updateTextures() {
    Button::updateTextures();
    if(pUnpressedTexture) return;
    auto surface = [&](bool pressed, bool active) {
        auto& style = GUIStyle::getInstance();
        auto result = sdl2::surface_ptr(SDL_CreateRGBSurfaceWithFormat(
            0, getSize().x, getSize().y, 32, SCREEN_FORMAT));
        if(!result) return result;
        SDL_FillRect(result.get(), nullptr, pressed ? COLOR_RGB(92, 34, 42) : COLOR_RGB(132, 46, 56));
        drawRect(result.get(), 0, 0, getSize().x - 1, getSize().y - 1,
                 active ? COLOR_RGB(255, 211, 116) : COLOR_RGB(205, 119, 116));
        int fontSize = 18;
        while(fontSize > 8 && (static_cast<int>(style.getTextWidth(getText(), fontSize)) + 12 > getSize().x
              || static_cast<int>(style.getTextHeight(fontSize)) + 4 > getSize().y)) --fontSize;
        auto label = pFontManager->createSurfaceWithText(getText(), COLOR_RGB(255, 244, 232), fontSize);
        auto rect = calcDrawingRect(label.get(), getSize().x / 2 + (pressed ? 1 : 0),
                                   getSize().y / 2 + (pressed ? 1 : 0), HAlign::Center, VAlign::Center);
        SDL_BlitSurface(label.get(), nullptr, result.get(), &rect);
        return result;
    };
    setSurfaces(surface(false, false), surface(true, true), surface(false, true));
}

GameInterface::GameInterface() : Window(0,0,0,0) {
    pObjectContainer = nullptr;
    objectID = NONE_ID;
    showCityStatsOverlay = false;

    setTransparentBackground(true);

    setCurrentPosition(0,0,getRendererWidth(),getRendererHeight());

    setWindowWidget(&windowWidget);

    const int interfaceHouse = currentGame->getInterfaceHouseID();

    // top bar
    SDL_Texture* pTopBarTex = pGFXManager->getUIGraphic(UI_TopBar, interfaceHouse);
    topBar.setTexture(pTopBarTex);
    windowWidget.addWidget(&topBar,Point(0,0),Point(getWidth(pTopBarTex),getHeight(pTopBarTex) - 12));

    // side bar
    SDL_Texture* pSideBarTex = pGFXManager->getUIGraphic(UI_SideBar, interfaceHouse);
    sideBar.setTexture(pSideBarTex);
    SDL_Rect dest = calcAlignedDrawingRect(pSideBarTex, HAlign::Right, VAlign::Top);
    windowWidget.addWidget(&sideBar, dest);

    // add buttons
    windowWidget.addWidget(&topBarHBox,Point(5,2),
                            Point(getRendererWidth() - sideBar.getSize().x, topBar.getSize().y - 4));

    topBarHBox.addWidget(&newsticker, 3.0);

    topBarHBox.addWidget(Spacer::create());

    pauseButton.setText(_("Pause"));
    pauseButton.setTooltipText(_("Pause or resume the match (Space). Any active player can use this."));
    pauseButton.setOnClick(std::bind(&Game::toggleMatchPause, currentGame));
    topBarHBox.addWidget(&pauseButton);
    topBarHBox.addWidget(Spacer::create());

    optionsButton.setText(_("Options"));
    optionsButton.setOnClick(std::bind(&Game::onOptions, currentGame));
    topBarHBox.addWidget(&optionsButton);

    topBarHBox.addWidget(Spacer::create());

    mentatButton.setText(_("Mentat"));
    mentatButton.setOnClick(std::bind(&Game::onMentat, currentGame));
    topBarHBox.addWidget(&mentatButton);

    topBarHBox.addWidget(Spacer::create());

    feedbackButton.setText(_("Give feedback"));
    feedbackButton.setTooltipText(_("Send a feature request or report an issue."));
    feedbackButton.setOnClick(std::bind(&Game::onFeedback, currentGame));
    topBarHBox.addWidget(&feedbackButton);
    topBarHBox.addWidget(Spacer::create());

    // City sim only: a "Budget" text button next to Mentat. There's no
    // dedicated UI texture so we use a TextButton; it's hidden in
    // non-city games via setVisible() in draw().
    budgetButton.setText(_("Budget"));
    budgetButton.setTooltipText(_("Open city budget") + UnitCommandTooltips::hotkeySuffix(Hotkeys::Action::CityBudget));
    budgetButton.setOnClick(std::bind(&Game::onCityBudget, currentGame));
    topBarHBox.addWidget(&budgetButton);

    topBarHBox.addWidget(Spacer::create());

    dune2rZoomButton.setText(_("Zoom"));
    dune2rZoomButton.setTooltipText(_("Cycle Dune2R view: Action, Tactical, Strategic"));
    dune2rZoomButton.setOnClick(std::bind(&Game::cycleDune2RZoom, currentGame));

    dune2rVisualButton.setText(_("Dune2R"));
    dune2rVisualButton.setTooltipText(_("Crossfade between classic and Dune2R visuals"));
    dune2rVisualButton.setOnClick(std::bind(&Game::toggleDune2RVisuals, currentGame));
    // Keep presentation controls out of the crowded top bar. Reserve the
    // larger toggle label so switching visuals never moves either button.
    const Point classicButtonSize = GUIStyle::getInstance().getMinimumButtonSize(_("Classic"));
    const int viewButtonWidth = std::max({96, dune2rZoomButton.getMinimumSize().x,
        dune2rVisualButton.getMinimumSize().x, classicButtonSize.x});
    const int viewButtonHeight = std::max({32, dune2rZoomButton.getMinimumSize().y,
        dune2rVisualButton.getMinimumSize().y, classicButtonSize.y});
    const int viewButtonGap = 10;
    const int viewControlsRight = getRendererWidth() - sideBar.getSize().x - 10;
    const int viewControlsY = getHeight(pTopBarTex) + 6;
    windowWidget.addWidget(&dune2rZoomButton,
        Point(viewControlsRight - 2 * viewButtonWidth - viewButtonGap, viewControlsY),
        Point(viewButtonWidth, viewButtonHeight));
    windowWidget.addWidget(&dune2rVisualButton,
        Point(viewControlsRight - viewButtonWidth, viewControlsY),
        Point(viewButtonWidth, viewButtonHeight));
    const bool showViewControls = ModManager::instance().isInitialized()
        && ModManager::instance().getContentBase(ModManager::instance().getActiveModName()) == "Dune2R";
    dune2rZoomButton.setVisible(showViewControls);
    dune2rVisualButton.setVisible(showViewControls);

    // Zoom out and in (misc/ZoomSteps.h) in every mode, left of the Dune2R view controls.
    zoomOutButton.setText("-");
    zoomOutButton.setTooltipText(_("Zoom out"));
    zoomOutButton.setOnClick(std::bind(&Game::zoomOut, currentGame));
    zoomInButton.setText("+");
    zoomInButton.setTooltipText(_("Zoom in"));
    zoomInButton.setOnClick(std::bind(&Game::zoomIn, currentGame));
#ifdef DUNECITY_MOBILE
    const int zoomButtonSize = std::max(44, viewButtonHeight);   // a fingertip
#else
    const int zoomButtonSize = viewButtonHeight;
#endif
    const int zoomControlsRight = showViewControls
        ? viewControlsRight - 2 * viewButtonWidth - 2 * viewButtonGap
        : viewControlsRight;
    mapViewControlsRect = SDL_Rect{zoomControlsRight - 2 * zoomButtonSize - 6, viewControlsY,
        viewControlsRight - (zoomControlsRight - 2 * zoomButtonSize - 6), zoomButtonSize};
    windowWidget.addWidget(&zoomOutButton,
        Point(zoomControlsRight - 2 * zoomButtonSize - 6, viewControlsY),
        Point(zoomButtonSize, zoomButtonSize));
    windowWidget.addWidget(&zoomInButton,
        Point(zoomControlsRight - zoomButtonSize, viewControlsY),
        Point(zoomButtonSize, zoomButtonSize));

    // A persistent map-screen notice, clear of the population and view controls.
    joinRequestButton.setText("Waiting for join requests");
    joinRequestButton.setTooltipText("Waiting for the host. Click for request options.");
    joinRequestButton.setTextColor(COLOR_RGB(255,255,255));
    joinRequestButton.setOnClick(std::bind(&Game::onJoinRequests, currentGame));
    joinRequestButton.setVisible(false);
    windowWidget.addWidget(&joinRequestButton,
        Point(std::max(8, viewControlsRight - 600), viewControlsY + viewButtonHeight + 12),
        Point(std::min(600, viewControlsRight - 8), 44));

    // add radar
    const Point radarOrigin(getRendererWidth() - sideBar.getSize().x + SIDEBAR_COLUMN_WIDTH, 0);
    const Point radarSize = radarView.getMinimumSize();
    windowWidget.addWidget(&radarView, radarOrigin, radarSize);
    radarView.setOnRadarClick(std::bind(&Game::onRadarClick, currentGame, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));

    // Tool row: small icon buttons at the top of the empty-selection stack, with room for three
    // more beside Bulldoze. Stefan: "need a little set of icons at top of menu one for bulldoze.
    // for mass destroying buildings when renovating for human". Observers and replays have no
    // tools, so their stack keeps its place.
    int stackTop = 146;
    toolRowShown = currentGame->mayUseBulldozeTool();
    bulldozeButton.setSymbol(sdl2::surface_ptr{CursorAppearance::createIcon(CursorAppearance::Action::Bulldoze, 1.0f)});
    bulldozeButton.setToggleButton(true);
    bulldozeButton.setTooltipText(_("Bulldoze: drag over your own buildings, zones and roads to demolish them. "
                                    "Right click or Esc stops."));
    bulldozeButton.setOnClick([]() { currentGame->toggleBulldozeTool(); });
    bulldozeButton.setVisible(toolRowShown);
    windowWidget.addWidget(&bulldozeButton, Point(getRendererWidth() - sideBar.getSize().x + 24, stackTop),
                           Point(kToolIconSize, kToolIconSize));
    if(toolRowShown) stackTop += kToolIconSize + kToolRowGap;

    // add ornithopter selection shortcut button just below the radar
    ornithopterSelectButton.setText(_("Ornithopter"));
    tornieFamilyPresentation = ModManager::instance().isTornieFamilyContentActive();
    if(tornieFamilyPresentation) {
        ornithopterSelectButton.setCountedText(_("Ornithopter"), 0);
    }
    ornithopterSelectButton.setTooltipText(_("Select all ornithopters")
        + UnitCommandTooltips::hotkeySuffix(Hotkeys::Action::SelectOrnithopters));
    ornithopterSelectButton.setOnClick(std::bind(&Game::selectAllOrnithopters, currentGame));

    const int ornithopterButtonWidth = sideBar.getSize().x - 25;
    const int ornithopterButtonHeight = std::max(ornithopterSelectButton.getMinimumSize().y, 36);
    const Point ornithopterButtonSize(ornithopterButtonWidth, ornithopterButtonHeight);
    const Point ornithopterButtonPos(
        getRendererWidth() - sideBar.getSize().x + 24,
        stackTop
    );
    ornithopterSelectButton.resize(ornithopterButtonSize.x, ornithopterButtonSize.y);
    windowWidget.addWidget(&ornithopterSelectButton, ornithopterButtonPos, ornithopterButtonSize);
    chemicalCarryallSelectButton.setText(_("Chemical Carryall"));
    if(tornieFamilyPresentation) {
        chemicalCarryallSelectButton.setCountedText(_("Chemical Carryall"), 0);
        refreshAircraftButtons();
    }
    chemicalCarryallSelectButton.setTooltipText(_("Select all chemical carryalls"));
    chemicalCarryallSelectButton.setOnClick(std::bind(&Game::selectAllChemicalCarryalls, currentGame));
    const int chemicalCarryallButtonHeight = std::max(chemicalCarryallSelectButton.getMinimumSize().y, 36);
    const Point chemicalCarryallButtonSize(ornithopterButtonWidth, chemicalCarryallButtonHeight);
    const Point chemicalCarryallButtonPos(
        getRendererWidth() - sideBar.getSize().x + 24,
        stackTop + ornithopterButtonHeight + 4
    );
    chemicalCarryallSelectButton.resize(chemicalCarryallButtonSize.x, chemicalCarryallButtonSize.y);
    windowWidget.addWidget(&chemicalCarryallSelectButton, chemicalCarryallButtonPos, chemicalCarryallButtonSize);
    chemicalCarryallSelectButton.setVisible(tornieFamilyPresentation);

    // The repair row: the main button performs the chosen option; the narrow switch beside it
    // chooses between Repair all (the default) and Repair & upgrade all.
    autoRepairButton.setOnClick([this]() { onRepairButton(); });
    repairOptionButton.setSymbol(createOptionSwitchSymbol());
    repairOptionButton.setOnClick([this]() {
        repairUpgradeOption = !repairUpgradeOption;
        refreshRepairRow();
    });
    refreshRepairRow();
    const int autoRepairY = stackTop + ornithopterButtonHeight + 4
        + (ModManager::instance().isTornieContentActive() ? chemicalCarryallButtonHeight + 4 : 0);
    int sidebarRowY = autoRepairY;
    const auto nextSidebarRow = [&]() {
        const int y = sidebarRowY;
        sidebarRowY += kSidebarRowPitch;
        return y;
    };
    const int repairRowY = nextSidebarRow();
    constexpr int kRepairOptionWidth = 22;
    windowWidget.addWidget(&autoRepairButton,
        Point(getRendererWidth() - sideBar.getSize().x + 24, repairRowY),
        Point(ornithopterButtonWidth - kRepairOptionWidth - 2, kSidebarRowHeight));
    windowWidget.addWidget(&repairOptionButton,
        Point(getRendererWidth() - sideBar.getSize().x + 24 + ornithopterButtonWidth - kRepairOptionWidth, repairRowY),
        Point(kRepairOptionWidth, kSidebarRowHeight));

    // AI behaviour: switch the house's AI partner between None, Build, Fight and Both. Only a
    // house with a QuantBot partner gets it. It takes the row under Auto repair when the whole
    // stack below still ends above the 480-line minimum, as every stacked control must; when it
    // would not (city overlays with Skip mission, or the Tornie chemical row) it sits beside the
    // zoom controls instead, so no sidebar control is pushed down.
    aiRoleButton.setTooltipText(_("AI behaviour: what your AI partner does. Click to switch: "
                                  "None, Build (economy only), Fight (army only), Both."));
    aiRoleButton.setOnClick([]() {
        if(const auto* partner = localAiPartner())
            currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(),
                CMD_AI_SUPPORT_ROLE, static_cast<Uint32>(nextAiRole(partner->getRole()))));
    });
    if(const auto* partner = localAiPartner()) {
        aiRoleButton.setText(aiRoleLabel(partner->getRole()));
        const int rowsBelow = 1 + (currentGame->isCitySimEnabled() ? 3 : 0) + 1
            + (currentGame->canSkipMission() ? 1 : 0);
        aiRoleInSidebar = sidebarRowY + rowsBelow * kSidebarRowPitch + kSidebarRowHeight <= getRendererHeight() - 2;
        if(aiRoleInSidebar) {
            windowWidget.addWidget(&aiRoleButton,
                Point(getRendererWidth() - sideBar.getSize().x + 24, nextSidebarRow()),
                Point(ornithopterButtonWidth, kSidebarRowHeight));
        } else {
            const int x = mapViewControlsRect.x - viewButtonGap - viewButtonWidth;
            windowWidget.addWidget(&aiRoleButton, Point(x, viewControlsY), Point(viewButtonWidth, zoomButtonSize));
            mapViewControlsRect.w += mapViewControlsRect.x - x;
            mapViewControlsRect.x = x;
        }
    } else {
        aiRoleButton.setVisible(false);
    }

    movementPathsButton.setText(_("Movement paths"));
    movementPathsButton.setTooltipText(UnitCommandTooltips::movementPaths());
    movementPathsButton.setToggleButton(true);
    movementPathsButton.setOnClick([]() { currentGame->toggleMovementPaths(); });
    windowWidget.addWidget(&movementPathsButton,
        Point(getRendererWidth()-sideBar.getSize().x+24,nextSidebarRow()),
        Point(ornithopterButtonWidth,kSidebarRowHeight));

    // Local display controls: no simulation command or save-state change needed.
    auto addOverlayButton = [&](TextButton& button, const char* label,
                                const char* tooltip, DuneCity::CityOverlayMode mode) {
        button.setText(_(label));
        button.setTooltipText(_(tooltip));
        button.setToggleButton(true);
        button.setOnClick([mode]() {
            currentGame->setCityOverlayMode(currentGame->getCityOverlayMode() == mode
                ? DuneCity::CityOverlayMode::None : mode);
        });
        button.setVisible(currentGame->isCitySimEnabled());
        windowWidget.addWidget(&button,
            Point(getRendererWidth() - sideBar.getSize().x + 24, nextSidebarRow()),
            Point(ornithopterButtonWidth, kSidebarRowHeight));
    };
    if(currentGame->isCitySimEnabled()) {
        addOverlayButton(landValueOverlayButton, "Land Value",
            "Show land value: green is high, red is low. Click again to hide (Shift+5; Shift+1 off).",
            DuneCity::CityOverlayMode::LandValue);
        addOverlayButton(crimeOverlayButton, "Crime",
            "Show crime: red is high, green is low. Click again to hide (Shift+6; Shift+1 off).",
            DuneCity::CityOverlayMode::CrimeRate);
        addOverlayButton(pollutionOverlayButton, "Pollution",
            "Show pollution: green is clean, purple is polluted. Click again to hide (Shift+4; Shift+1 off).",
            DuneCity::CityOverlayMode::Pollution);
    } else {
        // Outside city mode these three were already hidden; keep them out of the
        // layout entirely so the rows below move up instead of leaving gaps.
        for(auto* overlay : {&landValueOverlayButton,&crimeOverlayButton,&pollutionOverlayButton})
            overlay->setVisible(false);
    }

    // Read-only match statistics. Available in every mode and while observing,
    // which is why it sits with the ordinary sidebar controls rather than with
    // the city overlays.
    statsButton.setText(_("Stats"));
    statsButton.setTooltipText(_("Match statistics: production, spice, kills, losses and damage."));
    statsButton.setOnClick(std::bind(&Game::onHouseStats, currentGame));
    windowWidget.addWidget(&statsButton,
        Point(getRendererWidth() - sideBar.getSize().x + 24, nextSidebarRow()),
        Point(ornithopterButtonWidth, kSidebarRowHeight));

    skipMissionButton.setText(_("Skip mission"));
    skipMissionButton.setTooltipText(_("Skip this mission and continue to the next level (confirmation required)."));
    skipMissionButton.setOnClick(std::bind(&Game::onSkipMission, currentGame));
    skipMissionButton.setVisible(currentGame->canSkipMission());
    builderRowsTop = nextSidebarRow();
    windowWidget.addWidget(&skipMissionButton,
        Point(getRendererWidth() - sideBar.getSize().x + 24, builderRowsTop),
        Point(ornithopterButtonWidth, kSidebarRowHeight));

    // Builder shortcuts: one per builder type the house owns, stacked below the controls
    // above by updateBuilderButtons(). Each opens the build menu of the least busy builder.
    builderRowWidth = ornithopterButtonWidth;
    for(std::size_t i = 0; i < kBuilderShortcutTypes.size(); ++i) {
        const int itemID = kBuilderShortcutTypes[i];
        TextButton& button = builderButtons[i];
        button.setText(builderShortcutLabel(itemID));
        button.setTooltipText(itemID == Structure_Airport
            ? _("Select your Airport: buy city airplanes there")
            : fmt::sprintf(_("Open the build menu of your least busy %s"), resolveItemName(itemID)));
        button.setOnClick([itemID]() { currentGame->selectBuilderOfType(itemID); });
        button.setVisible(false);
        windowWidget.addWidget(&button, Point(getRendererWidth() - sideBar.getSize().x + 24, builderRowsTop),
                               Point(builderRowWidth, kSidebarRowHeight));
    }

    // add chat manager; in city mode below the population and RCI readouts (added next, at
    // topBar - 4 .. topBar - 4 + 22 + 18), which the first chat lines otherwise overwrite.
    const int chatTop = currentGame->isCitySimEnabled() ? std::max(60, topBar.getSize().y - 4 + 22 + 18 + 4) : 60;
    windowWidget.addWidget(&chatManager, Point(20, chatTop), Point(getRendererWidth() - sideBar.getSize().x, 360));

    // Always-visible population pill (city sim mode only). Sits just below
    // the top bar, left-aligned, so the player sees their city growing
    // without having to open the Shift+C stats overlay.
    {
        populationLabel.setText("Pop: 0");
        populationLabel.setTextFontSize(14);
        populationLabel.setTextColor(COLOR_WHITE, COLOR_BLACK);
        populationLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));

        const int labelWidth  = 140;
        const int labelHeight = 22;
        windowWidget.addWidget(&populationLabel,
                               Point(12, topBar.getSize().y - 4),
                               Point(labelWidth, labelHeight));

        // RCI demand readout immediately below the population pill. Same
        // city-sim gating as populationLabel — only visible in city mode.
        rciDemandLabel.setText("R --  C --  I --");
        rciDemandLabel.setTextFontSize(12);
        rciDemandLabel.setTextColor(COLOR_WHITE, COLOR_BLACK);
        rciDemandLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));

        const int rciWidth  = 200;
        const int rciHeight = 18;
        windowWidget.addWidget(&rciDemandLabel,
                               Point(12, topBar.getSize().y - 4 + labelHeight),
                               Point(rciWidth, rciHeight));
    }

    // Compact active-match label in the lower-left corner.
    {
        std::string modDisplayName = "Vanilla";
        ModManager& modManager = ModManager::instance();
        if (modManager.isInitialized()) {
            ModInfo info = modManager.getModInfo(currentGame->getGameInitSettings().getModName());
            if (!info.displayName.empty()) {
                modDisplayName = info.displayName + (info.version.empty() ? "" : " " + info.version);
            } else if (!info.name.empty()) {
                modDisplayName = info.name;
            }
        }

        std::transform(modDisplayName.begin(), modDisplayName.end(), modDisplayName.begin(),
            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        modVersionLabel.setTextFontSize(10);
        modVersionLabel.setText("MOD: " + modDisplayName);
        modVersionLabel.setTextColor(COLOR_WHITE, COLOR_BLACK);
        modVersionLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));

        const int labelWidth  = modVersionLabel.getMinimumSize().x + 4;
        const int labelHeight = modVersionLabel.getMinimumSize().y + 2;
        const int marginX     = 8;
        const int marginY     = 6;
        windowWidget.addWidget(&modVersionLabel,
                               Point(marginX,
                                     getRendererHeight() - labelHeight - marginY),
                               Point(labelWidth, labelHeight));
        if(tornieFamilyPresentation) {
            harvesterCountLabel.setTextFontSize(10);
            harvesterCountLabel.setTextColor(COLOR_WHITE, COLOR_BLACK);
            harvesterCountLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
            windowWidget.addWidget(&harvesterCountLabel,
                                   Point(marginX + labelWidth + 8, getRendererHeight() - labelHeight - marginY),
                                   Point(180, labelHeight));
        }

        if (!settings.video.showWatermark) {
            modVersionLabel.setVisible(false);
        }
    }
}

GameInterface::~GameInterface() {
    removeOldContainer();
}

void GameInterface::refreshAircraftButtons() {
    if(!tornieFamilyPresentation
       || (aircraftCountCycle == currentGame->getGameCycleCount() && aircraftCountHouse == pLocalHouse)) return;
    if(aircraftCountHouse != pLocalHouse && pLocalHouse != nullptr) {
        const auto color = getHouseColorRGB(getHouseVisualHouse(pLocalHouse->getHouseID()), 3);
        ornithopterSelectButton.setTextColor(color);
        chemicalCarryallSelectButton.setTextColor(color);
    }
    aircraftCountCycle = currentGame->getGameCycleCount();
    aircraftCountHouse = pLocalHouse;
    int ornithopters = 0;
    int chemicalCarryalls = 0;
    for(const auto* unit : unitList) {
        if(!currentGame->canControlHouse(unit->getOwner()) || !unit->isRespondable()) continue;
        if(isOrnithopterUnit(unit->getItemID())) ++ornithopters;
        else if(unit->getItemID() == Unit_ChemicalCarryall) ++chemicalCarryalls;
    }
    ornithopterSelectButton.setCount(ornithopters);
    chemicalCarryallSelectButton.setCount(chemicalCarryalls);
}

void GameInterface::updateBuilderButtons(bool nothingSelected) {
    // Below the skip-mission row when it shows. When one per row would run off the sidebar the
    // shortcuts pair up two per row; only a row that still does not fit is left out.
    const int top = builderRowsTop + (skipMissionButton.isVisible() ? kSidebarRowPitch : 0);
    const int x0 = getRendererWidth() - sideBar.getSize().x + 24;
    int owned = 0;
    for(const int type : kBuilderShortcutTypes)
        owned += nothingSelected && pLocalHouse != nullptr && pLocalHouse->getNumItems(type) > 0;
    const int rowsAvailable = std::max(0, (getRendererHeight() - 2 - top + kSidebarRowPitch - kSidebarRowHeight) / kSidebarRowPitch);
    const bool paired = owned > rowsAvailable;
    const int width = paired ? (builderRowWidth - 2) / 2 : builderRowWidth;
    int slot = 0;
    for(std::size_t i = 0; i < kBuilderShortcutTypes.size(); ++i) {
        TextButton& button = builderButtons[i];
        const int count = nothingSelected && pLocalHouse != nullptr ? pLocalHouse->getNumItems(kBuilderShortcutTypes[i]) : 0;
        const int y = top + (paired ? slot / 2 : slot) * kSidebarRowPitch;
        const int x = x0 + (paired && slot % 2 ? width + 2 : 0);
        const bool fits = y + kSidebarRowHeight <= getRendererHeight() - 2;
        button.setVisible(count > 0 && fits);
        if(!button.isVisible()) continue;
        ++slot;
        const std::string label = builderShortcutLabel(kBuilderShortcutTypes[i]);
        const std::string text = count > 1 ? fmt::sprintf("%s (%d)", label, count) : label;
        if(button.getText() != text) button.setText(text);
        const int geometry = y * 4 + (x != x0) * 2 + paired;
        if(builderButtonY[i] != geometry) {
            // Repositioning resizes, which rebuilds the textures: only when the slot moves.
            windowWidget.setWidgetGeometry(&button, Point(x, y), Point(width, kSidebarRowHeight));
            builderButtonY[i] = geometry;
        }
    }
}

void GameInterface::refreshRepairRow() {
    const bool on = pLocalHouse && pLocalHouse->isAutoRepairEnabled();
    const std::string text = repairUpgradeOption ? _("Repair & upgrade")
                                                 : on ? _("Repair all: on") : _("Repair all: off");
    if(autoRepairButton.getText() == text) return;
    autoRepairButton.setText(text);
    autoRepairButton.setTooltipText(repairUpgradeOption
        ? _("Repair & upgrade all: switch automatic repair on and start every upgrade your credits "
            "cover, cheapest first.")
        : _("Repair all: automatically start paid building repairs. Click to switch on or off."));
    repairOptionButton.setTooltipText(repairUpgradeOption ? _("Options: switch back to Repair all")
                                                          : _("Options: switch to Repair & upgrade all"));
}

void GameInterface::onRepairButton() {
    if(!pLocalHouse || !pLocalPlayer || currentGame->isObserving()) return;
    if(repairUpgradeOption) {
        repairAndUpgradeAll();
        return;
    }
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_HOUSE_AUTO_REPAIR,
                                                        pLocalHouse->isAutoRepairEnabled() ? 0u : 1u));
}

void GameInterface::repairAndUpgradeAll() {
    auto& commands = currentGame->getCommandManager();
    const Uint8 player = pLocalPlayer->getPlayerID();
    if(!pLocalHouse->isAutoRepairEnabled()) commands.addCommand(Command(player, CMD_HOUSE_AUTO_REPAIR, 1u));
    // Every own builder the house's technology lets upgrade that is not upgrading already
    // (BuilderBase::canStartUpgrade, which the command checks again when it runs).
    std::vector<std::pair<int, Uint32>> upgrades;   // cost, builder
    for(const StructureBase* structure : structureList) {
        if(structure->getOwner() != pLocalHouse || !structure->isABuilder()) continue;
        const auto* builder = static_cast<const BuilderBase*>(structure);
        if(!builder->isUpgrading() && builder->isAllowedToUpgrade())
            upgrades.emplace_back(builder->getUpgradeCost(), builder->getObjectID());
    }
    std::sort(upgrades.begin(), upgrades.end());
    // Cheapest first, while the balance covers every upgrade started so far: an upgrade is
    // paid over time, so starting more than the credits cover only leaves them paused.
    int credits = pLocalHouse->getCredits();
    int started = 0;
    for(const auto& [cost, builderID] : upgrades) {
        if(cost > credits) break;
        credits -= cost;
        commands.addCommand(Command(player, CMD_BUILDER_UPGRADE, builderID));
        ++started;
    }
    const int eligible = static_cast<int>(upgrades.size());
    repairUpgradeStatus = eligible == 0 ? _("Repair all on. Nothing to upgrade")
        : fmt::sprintf(_("Repair all on. Upgrading %d of %d"), started, eligible)
          + (started < eligible ? _(" (credits)") : "");
    currentGame->addUrgentMessageToNewsTicker(repairUpgradeStatus);
}

void GameInterface::draw(Point position) {
    if(tornieFamilyPresentation) {
        if(currentGame->getSelectedList().empty()) refreshAircraftButtons();
        const bool showCount = settings.video.showHarvesterCount && pLocalHouse != nullptr;
        harvesterCountLabel.setVisible(showCount);
        if(showCount) {
            const int count = pLocalHouse->getNumHarvesters();
            if(count != displayedHarvesterCount) {
                displayedHarvesterCount = count;
                harvesterCountLabel.setText(_("Harvesters:") + " " + std::to_string(count));
            }
        }
    }
    const std::string pauseText=currentGame->isGamePaused() ? _("Resume")
        : (currentGame->isPauseRequestPending() ? _("Pausing...") : _("Pause"));
    if(pauseButton.getText()!=pauseText) pauseButton.setText(pauseText);
    pauseButton.setEnabled(currentGame->canToggleMatchPause() && (currentGame->isGamePaused() || !currentGame->isPauseRequestPending()));
    updateJoinRequestButton();
    const bool dune2rActive = ModManager::instance().isInitialized()
        && ModManager::instance().getContentBase(ModManager::instance().getActiveModName()) == "Dune2R";
    dune2rZoomButton.setVisible(dune2rActive);
    dune2rVisualButton.setVisible(dune2rActive);
    if(dune2rActive) {
        const std::string visualLabel = pGFXManager->isDune2RVisualsEnabled() ? _("Dune2R") : _("Classic");
        if(dune2rVisualButton.getText() != visualLabel) {
            dune2rVisualButton.setText(visualLabel);
        }
        pGFXManager->getDune2RVisualBlend();
    }

    // Refresh the population pill from the live city sim. We only show the
    // label when city sim is active; outside city mode it would just be
    // visual noise reading "Pop: 0".
    {
        auto* citySim = currentGame ? currentGame->getCitySimulation() : nullptr;
        if (citySim && citySim->isInitialized()) {
            const int displayPop = citySim->getDisplayTotalPop();
            if (displayPop != lastShownPopulation) {
                populationLabel.setText(fmt::sprintf("Pop: %d", displayPop));
                lastShownPopulation = displayPop;
            }
            populationLabel.setVisible(true);

            // RCI demand line. Valves are signed: positive means demand
            // (zones want to grow), negative means oversupply (zones may
            // decline). Show with arrows so the player can read the
            // direction at a glance without parsing magnitudes.
            const int r = citySim->getResValve();
            const int c = citySim->getComValve();
            const int i = citySim->getIndValve();
            if (r != lastShownResValve || c != lastShownComValve || i != lastShownIndValve) {
                auto fmtValve = [](int v) {
                    const char* arrow = (v > 0) ? "+" : ((v < 0) ? "-" : "=");
                    return std::string(arrow) + std::to_string(std::abs(v));
                };
                rciDemandLabel.setText("R " + fmtValve(r) +
                                       "  C " + fmtValve(c) +
                                       "  I " + fmtValve(i));
                lastShownResValve = r;
                lastShownComValve = c;
                lastShownIndValve = i;
            }
            rciDemandLabel.setVisible(true);
            budgetButton.setVisible(true);
        } else {
            populationLabel.setVisible(false);
            rciDemandLabel.setVisible(false);
            budgetButton.setVisible(false);
        }
    }

    Window::drawContents(position);

    // Update and draw disaster notifications (top center, stacked vertically)
    {
        const int notificationWidth = 320;
        const int notificationHeight = 44;
        const int notificationSpacing = 4;
        const int stackX = (getRendererWidth() - notificationWidth) / 2;
        int stackY = 4;

        // Remove dismissed notifications
        disasterNotifications_.erase(
            std::remove_if(disasterNotifications_.begin(), disasterNotifications_.end(),
                [](const std::unique_ptr<DisasterNotification>& n) { return n->isDismissed(); }),
            disasterNotifications_.end()
        );

        for (auto& notification : disasterNotifications_) {
            notification->update();
            notification->draw(Point(stackX, stackY));
            stackY += notificationHeight + notificationSpacing;
        }
    }

    // draw Power Indicator and Spice indicator

    SDL_Rect powerIndicatorPos = {  getRendererWidth() - sideBar.getSize().x + 14, 146, 4, getRendererHeight() - 146 - 2 };
    renderFillRect(renderer, &powerIndicatorPos, COLOR_BLACK);

    SDL_Rect spiceIndicatorPos = {  getRendererWidth() - sideBar.getSize().x + 20, 146, 4, getRendererHeight() - 146 - 2 };
    renderFillRect(renderer, &spiceIndicatorPos, COLOR_BLACK);

    int xCount = 0, yCount = 0;
    int yCount2 = 0;

    //draw power level indicator
    if (pLocalHouse == nullptr) {
        yCount2 = 0;
    } else if (!pLocalHouse->isPowerRequired()) {
        yCount2 = powerIndicatorPos.h + 1;
    } else if (pLocalHouse->getPowerRequirement() == 0)    {
        if (pLocalHouse->getProducedPower() > 0) {
            yCount2 = powerIndicatorPos.h + 1;
        } else {
            yCount2 = powerIndicatorPos.h/2;
        }
    } else {
        yCount2 = lround((double)pLocalHouse->getProducedPower()/(double)pLocalHouse->getPowerRequirement()*(double)(powerIndicatorPos.h/2));
    }

    if (yCount2 > powerIndicatorPos.h + 1) {
        yCount2 = powerIndicatorPos.h + 1;
    }

    setRenderDrawColor(renderer, COLOR_GREEN);
    for (yCount = 0; yCount < yCount2; yCount++) {
        for (xCount = 1; xCount < powerIndicatorPos.w - 1; xCount++) {
            if(((yCount/2) % 3) != 0) {
                SDL_RenderDrawPoint(renderer, xCount + powerIndicatorPos.x, powerIndicatorPos.y + powerIndicatorPos.h - yCount);
            }
        }
    }

    //draw spice level indicator
    if (pLocalHouse == nullptr || pLocalHouse->getCapacity() == 0) {
        yCount2 = 0;
    } else {
        yCount2 = lround((pLocalHouse->getEarnedCredits()/pLocalHouse->getCapacity())*spiceIndicatorPos.h);
    }

    if (yCount2 > spiceIndicatorPos.h + 1) {
        yCount2 = spiceIndicatorPos.h + 1;
    }

    setRenderDrawColor(renderer, COLOR_ORANGE);
    for (yCount = 0; yCount < yCount2; yCount++) {
        for (xCount = 1; xCount < spiceIndicatorPos.w - 1; xCount++) {
            if(((yCount/2) % 3) != 0) {
                SDL_RenderDrawPoint(renderer, xCount + spiceIndicatorPos.x, spiceIndicatorPos.y + spiceIndicatorPos.h - yCount);
            }
        }
    }

    //draw credits
    const auto credits = pLocalHouse ? pLocalHouse->getCredits() : 0;
    const auto CreditsBuffer = std::to_string((credits < 0) ? 0 : credits);
    const auto NumDigits = CreditsBuffer.length();
    SDL_Texture* digitsTex = pGFXManager->getUIGraphic(UI_CreditsDigits);

    // NumDigits is unsigned: with more than 6 digits `6 - NumDigits` wraps
    // around and every digit lands far off-screen. Keep the arithmetic signed.
    const int numDigits = static_cast<int>(NumDigits);
    for(int i = numDigits - 1; i >= 0; i--) {
        SDL_Rect source = calcSpriteSourceRect(digitsTex, CreditsBuffer[i] - '0', 10);
        SDL_Rect dest = calcSpriteDrawingRect(digitsTex, getRendererWidth() - sideBar.getSize().x + 49 + (6 - numDigits + i)*10, 135, 10);
        SDL_RenderCopy(renderer, digitsTex, &source, &dest);
    }

    if(showCityStatsOverlay) {
        drawCityStatsOverlay();
    }
}

void GameInterface::drawDialogs() {
    if(pChildWindow != nullptr) pChildWindow->draw();
}

void GameInterface::updateJoinRequestButton() {
    std::string text, tooltip;
    bool pending = false;
    auto* direct = pNetworkManager ? pNetworkManager->getDirectTransport() : nullptr;
    if(direct && !pNetworkManager->lateJoinPaused()) {
        if(pNetworkManager->isServer()) {
            const auto& requests = direct->joinRequests();
            const auto count = std::count_if(requests.begin(), requests.end(),
                [](const auto& request) { return !request.spectator; });
            if(count) {
                const auto first = std::find_if(requests.begin(), requests.end(),
                    [](const auto& request) { return !request.spectator; });
                text = first->name + " wants to play";
                if(count > 1) text += " (+" + std::to_string(count - 1) + ")";
                tooltip = "Click to approve or reject:\n";
                for(const auto& request : requests) if(!request.spectator) tooltip += request.name + "\n";
                pending = true;
            }
        } else if(currentGame->isSpectating()) {
            const auto& state = direct->playRequestState();
            const auto& name = settings.general.playerName;
            if(state == "pending") { text = name + ": waiting for host approval"; pending = true; }
            else if(state == "approved") text = name + ": approved - joining";
            else if(state == "declined") text = "Request declined - still spectating";
            else if(state == "error") text = "Request failed - click to try again";
            tooltip = pending ? "Waiting for the host. Click for request options."
                              : "Click for request-to-play options.";
        }
        if(text.empty()) {
            text = pNetworkManager->recentJoinNotice();
            tooltip = text;
        }
    }
    joinRequestButton.setVisible(!text.empty());
    if(text.empty()) return;
    if(joinRequestButton.getText() != text) {
        joinRequestButton.setText(text);
        joinRequestButton.setTooltipText(tooltip);
    }
    // Flash the colour, never the hit target or readable label. Wall time keeps
    // the notice pulsing even when the simulation is waiting for network data.
    const bool flash = pending && (SDL_GetTicks() / 750) % 2 == 0;
    if(flash != joinRequestFlash) {
        joinRequestFlash = flash;
        joinRequestButton.setTextColor(flash ? COLOR_RGB(255,210,64) : COLOR_RGB(255,255,255));
    }
}

void GameInterface::updateObjectInterface() {
    const auto& selection = currentGame->getSelectedList();

    // The tool row yields the sidebar to a selection like the stack below it; the pressed
    // Bulldoze button shows its cursor is open.
    bulldozeButton.setVisible(toolRowShown && selection.empty() && currentGame->mayUseBulldozeTool());
    bulldozeButton.setToggleState(currentGame->currentCursorMode == Game::CursorMode_Bulldoze);

    refreshRepairRow();
    // Repairs and upgrades are orders about a house's credits, so they are not an observer's to give.
    const bool showRepairRow = selection.empty() && pLocalHouse && pLocalPlayer && !currentGame->isObserving();
    autoRepairButton.setVisible(showRepairRow);
    repairOptionButton.setVisible(showRepairRow);
    // The partner's live role, which a command changes a few cycles after the click.
    const QuantBot* partner = localAiPartner();
    if(partner) {
        const std::string roleText = aiRoleLabel(partner->getRole());
        if(aiRoleButton.getText() != roleText) aiRoleButton.setText(roleText);
    }
    aiRoleButton.setVisible(partner && (!aiRoleInSidebar || selection.empty()));
    // Movement paths and the city overlays only change what this machine draws.
    movementPathsButton.setVisible(selection.empty());
    movementPathsButton.setToggleState(settings.general.showMovementPaths);
    const std::string pathsText=settings.general.showMovementPaths ? _("Paths on") : _("Paths off");
    if(movementPathsButton.getText()!=pathsText) movementPathsButton.setText(pathsText);
    const bool showOverlayButtons = selection.empty() && currentGame->isCitySimEnabled();
    landValueOverlayButton.setVisible(showOverlayButtons);
    crimeOverlayButton.setVisible(showOverlayButtons);
    pollutionOverlayButton.setVisible(showOverlayButtons);
    // Statistics are a readout, so an observer gets the button as well; it only
    // yields the sidebar while something is selected, like the controls above.
    statsButton.setVisible(selection.empty());
    skipMissionButton.setVisible(selection.empty() && currentGame->canSkipMission());
    updateBuilderButtons(selection.empty());
    // Keep pressed states in sync with keyboard shortcuts and other overlays.
    landValueOverlayButton.setToggleState(currentGame->getCityOverlayMode() == DuneCity::CityOverlayMode::LandValue);
    crimeOverlayButton.setToggleState(currentGame->getCityOverlayMode() == DuneCity::CityOverlayMode::CrimeRate);
    pollutionOverlayButton.setToggleState(currentGame->getCityOverlayMode() == DuneCity::CityOverlayMode::Pollution);
    if(selection.empty()) {
        refreshAircraftButtons();
        ornithopterSelectButton.setVisible(true);
        chemicalCarryallSelectButton.setVisible(tornieFamilyPresentation);
        removeOldContainer();
        return;
    }

    ornithopterSelectButton.setVisible(false);
    chemicalCarryallSelectButton.setVisible(false);

    if(selection.size() == 1) {
        ObjectBase* pObject = currentGame->getObjectManager().getObject(*selection.begin());
        Uint32 newObjectID = pObject->getObjectID();

        if(newObjectID != objectID) {
            removeOldContainer();

            pObjectContainer = pObject->getInterfaceContainer();

            if(pObjectContainer != nullptr) {
                objectID = newObjectID;
                makeContainerReadOnlyWhileObserving();

                windowWidget.addWidget(pObjectContainer,
                                        Point(getRendererWidth() - sideBar.getSize().x + 24, 146),
                                        Point(sideBar.getSize().x - 25,getRendererHeight() - 148));

            }

        } else {
            if(pObjectContainer->update() == false) {
                removeOldContainer();
            }
        }
    } else {

        if((pObjectContainer == nullptr) || (objectID != NONE_ID)) {
            // either there was nothing selected before or exactly one unit

            if(pObjectContainer != nullptr) {
                removeOldContainer();
            }

            pObjectContainer = MultiUnitInterface::create();
            makeContainerReadOnlyWhileObserving();

            windowWidget.addWidget(pObjectContainer,
                                    Point(getRendererWidth() - sideBar.getSize().x + 24, 146),
                                    Point(sideBar.getSize().x - 25,getRendererHeight() - 148));
        } else {
            if(pObjectContainer->update() == false) {
                removeOldContainer();
            }
        }
    }
}

void GameInterface::makeContainerReadOnlyWhileObserving() {
    if(pObjectContainer == nullptr || !currentGame->isObserving()) {
        return;
    }
    // One switch for every panel type, including the build list and the multi-unit action bar.
    // Container::handleMouseLeft/Right return false for a disabled container without
    // descending into it, so no child button, progress bar or build item can be clicked -
    // while draw() still renders the owner's real figures, because that only tests
    // isVisible(). Doing this here rather than in sixteen panel classes means a panel added
    // later is read-only by construction instead of by remembering to gate it.
    pObjectContainer->setEnabled(false);
}

void GameInterface::removeOldContainer() {
    if(pObjectContainer != nullptr) {
        delete pObjectContainer;
        pObjectContainer = nullptr;
        objectID = NONE_ID;
    }
}

void GameInterface::drawCityStatsOverlay() {
    auto* citySim = currentGame->getCitySimulation();
    if(!citySim || !citySim->isInitialized()) {
        return;
    }

    const int overlayWidth = 250;
    const int overlayHeight = 260;
    const int overlayX = getRendererWidth() - overlayWidth - 10;
    const int overlayY = 10;
    const int padding = 8;
    const int lineHeight = 16;
    const int barHeight = 12;

    SDL_Rect bgRect = { overlayX, overlayY, overlayWidth, overlayHeight };
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 200);
    SDL_RenderFillRect(renderer, &bgRect);

    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_RenderDrawRect(renderer, &bgRect);

    int textX = overlayX + padding;
    int textY = overlayY + padding;

    auto drawText = [&](const std::string& text, unsigned int fontSize, Uint32 color = COLOR_WHITE) {
        sdl2::texture_ptr textTexture = pFontManager->createTextureWithText(text, color, fontSize);
        if(textTexture) {
            SDL_Rect destRect = { textX, textY, 0, 0 };
            SDL_QueryTexture(textTexture.get(), nullptr, nullptr, &destRect.w, &destRect.h);
            SDL_RenderCopy(renderer, textTexture.get(), nullptr, &destRect);
        }
        textY += lineHeight;
    };

    auto drawBar = [&](int value, int maxValue, uint8_t r, uint8_t g, uint8_t b) {
        int barWidth = overlayWidth - 2 * padding;
        int fillWidth = maxValue > 0 ? (value * barWidth) / maxValue : 0;
        
        SDL_Rect barBg = { textX, textY, barWidth, barHeight };
        SDL_SetRenderDrawColor(renderer, 50, 50, 50, 255);
        SDL_RenderFillRect(renderer, &barBg);
        
        if (fillWidth > 0) {
            SDL_Rect barFill = { textX, textY, fillWidth, barHeight };
            SDL_SetRenderDrawColor(renderer, r, g, b, 255);
            SDL_RenderFillRect(renderer, &barFill);
        }
        
        SDL_SetRenderDrawColor(renderer, 150, 150, 150, 255);
        SDL_RenderDrawRect(renderer, &barBg);
        
        textY += barHeight + 4;
    };

    drawText("=== CITY STATS ===", 12);
    textY += 4;

    int resPop = citySim->getDisplayResPop();
    int comPop = citySim->getDisplayComPop();
    int indPop = citySim->getDisplayIndPop();
    int totalPop = citySim->getDisplayTotalPop();

    int16_t resValve = citySim->getResValve();
    int16_t comValve = citySim->getComValve();
    int16_t indValve = citySim->getIndValve();

    const char* resArrow = resValve > 100 ? " ↑" : (resValve < -100 ? " ↓" : "");
    const char* comArrow = comValve > 100 ? " ↑" : (comValve < -100 ? " ↓" : "");
    const char* indArrow = indValve > 100 ? " ↑" : (indValve < -100 ? " ↓" : "");

    drawText(fmt::sprintf("Population: %d", totalPop), 12);
    drawText(fmt::sprintf("  R: %d%s  C: %d%s  I: %d%s", resPop, resArrow, comPop, comArrow, indPop, indArrow), 10);
    
    if (totalPop > 0) {
        drawBar(resPop, totalPop, 0, 200, 0);
        drawBar(comPop, totalPop, 0, 100, 255);
        drawBar(indPop, totalPop, 200, 200, 0);
    }

    auto& budget = citySim->getCityBudget();
    int32_t lastRevenue = budget.getLastTaxRevenue();
    
    drawText(fmt::sprintf("Treasury: %d", citySim->getTotalFunds()), 12);
    drawText(fmt::sprintf("Tax Revenue: %d", lastRevenue), 10);

    int totalTiles = citySim->getMapWidth() * citySim->getMapHeight();
    int poweredTiles = 0;
    const auto& powerMap = citySim->getPowerGridMap();
    for(int y = 0; y < citySim->getMapHeight(); y++) {
        for(int x = 0; x < citySim->getMapWidth(); x++) {
            if(powerMap.get(x, y) > 0) {
                poweredTiles++;
            }
        }
    }
    int powerPercent = totalTiles > 0 ? (poweredTiles * 100) / totalTiles : 0;
    const char* powerIcon = powerPercent >= 80 ? "✓" : (powerPercent >= 50 ? "!" : "✗");
    Uint32 powerColor = powerPercent >= 80 ? COLOR_GREEN : (powerPercent >= 50 ? COLOR_YELLOW : COLOR_RED);
    drawText(fmt::sprintf("Power: %d%% %s", powerPercent, powerIcon), 12, powerColor);

    drawText(fmt::sprintf("Year: %d", citySim->getCityYear()), 12);

    auto overlayMode = currentGame->getCityOverlayMode();
    if (overlayMode != DuneCity::CityOverlayMode::None) {
        const char* overlayName = "Unknown";
        switch (overlayMode) {
            case DuneCity::CityOverlayMode::PowerGrid:      overlayName = "Power Grid"; break;
            case DuneCity::CityOverlayMode::TrafficDensity: overlayName = "Traffic"; break;
            case DuneCity::CityOverlayMode::Pollution:      overlayName = "Pollution"; break;
            case DuneCity::CityOverlayMode::LandValue:      overlayName = "Land Value"; break;
            case DuneCity::CityOverlayMode::CrimeRate:      overlayName = "Crime"; break;
            case DuneCity::CityOverlayMode::Population:     overlayName = "Population"; break;
            default: break;
        }
        drawText(fmt::sprintf("Overlay: %s", overlayName), 10);

        // Draw color legend bar for the active overlay
        const int legendBarWidth = overlayWidth - 2 * padding;
        const int legendBarHeight = 12;
        const int numStops = 10;

        // Select gradient endpoints based on overlay type
        uint8_t r1 = 0, g1 = 0, b1 = 0, r2 = 0, g2 = 0, b2 = 0;
        const char* lowLabel = "";
        const char* highLabel = "";
        switch (overlayMode) {
            case DuneCity::CityOverlayMode::PowerGrid:
                r1 = 200; g1 = 0;   b1 = 0;   r2 = 0;   g2 = 255; b2 = 0;
                lowLabel = "Unpowered"; highLabel = "Powered";
                break;
            case DuneCity::CityOverlayMode::TrafficDensity:
                r1 = 0;   g1 = 255; b1 = 0;   r2 = 255; g2 = 0;   b2 = 0;
                lowLabel = "Low"; highLabel = "High";
                break;
            case DuneCity::CityOverlayMode::Pollution:
                r1 = 0;   g1 = 255; b1 = 0;   r2 = 150; g2 = 0;   b2 = 200;
                lowLabel = "Clean"; highLabel = "Polluted";
                break;
            case DuneCity::CityOverlayMode::LandValue:
                r1 = 255; g1 = 0;   b1 = 0;   r2 = 0;   g2 = 255; b2 = 0;
                lowLabel = "Low"; highLabel = "High";
                break;
            case DuneCity::CityOverlayMode::CrimeRate:
                r1 = 0;   g1 = 255; b1 = 0;   r2 = 255; g2 = 0;   b2 = 0;
                lowLabel = "Safe"; highLabel = "Dangerous";
                break;
            case DuneCity::CityOverlayMode::Population:
                r1 = 50;  g1 = 50;  b1 = 50;  r2 = 255; g2 = 255; b2 = 255;
                lowLabel = "Sparse"; highLabel = "Dense";
                break;
            default:
                break;
        }

        // Draw gradient bar as a series of colored vertical stripes
        int stripWidth = legendBarWidth / numStops;
        for (int i = 0; i < numStops; i++) {
            float t = static_cast<float>(i) / (numStops - 1);
            uint8_t sr = static_cast<uint8_t>(r1 + (r2 - r1) * t);
            uint8_t sg = static_cast<uint8_t>(g1 + (g2 - g1) * t);
            uint8_t sb = static_cast<uint8_t>(b1 + (b2 - b1) * t);
            SDL_Rect strip = { textX + i * stripWidth, textY, stripWidth, legendBarHeight };
            SDL_SetRenderDrawColor(renderer, sr, sg, sb, 255);
            SDL_RenderFillRect(renderer, &strip);
        }
        // Border around bar
        SDL_Rect barBorder = { textX, textY, legendBarWidth, legendBarHeight };
        SDL_SetRenderDrawColor(renderer, 150, 150, 150, 255);
        SDL_RenderDrawRect(renderer, &barBorder);

        textY += legendBarHeight + 2;

        // Draw low/high labels below the bar
        sdl2::texture_ptr lowTex = pFontManager->createTextureWithText(lowLabel, COLOR_WHITE, 9);
        if (lowTex) {
            SDL_Rect d = { textX, textY, 0, 0 };
            SDL_QueryTexture(lowTex.get(), nullptr, nullptr, &d.w, &d.h);
            SDL_RenderCopy(renderer, lowTex.get(), nullptr, &d);
        }
        sdl2::texture_ptr highTex = pFontManager->createTextureWithText(highLabel, COLOR_WHITE, 9);
        if (highTex) {
            SDL_Rect d = { textX + legendBarWidth - 80, textY, 80, 0 };
            SDL_QueryTexture(highTex.get(), nullptr, nullptr, &d.w, &d.h);
            SDL_RenderCopy(renderer, highTex.get(), nullptr, &d);
        }
        textY += 14;
    }

    textY += 4;
    drawText("Press C to toggle", 10);
}

void GameInterface::addDisasterNotification(DisasterType type, const std::string& message, int durationSeconds, int affectedCount) {
    auto notification = std::make_unique<DisasterNotification>();
    notification->setDisaster(type, message, durationSeconds, affectedCount);
    disasterNotifications_.push_back(std::move(notification));
}
