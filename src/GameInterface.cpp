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
/// How the empty sidebar's buttons are drawn, roomiest first: layoutSidebar takes the first that fits.
struct SidebarDensity {
    int iconColumns, iconRow;
    SidebarButton::Layout iconLayout;
    int pictureColumns, pictureRow;
    SidebarButton::Layout pictureLayout;
};
constexpr SidebarDensity kSidebarDensities[]{
    {2, SidebarGrid::kIconRow, SidebarButton::Layout::IconAbove,
     2, SidebarGrid::kPictureRow, SidebarButton::Layout::PictureAbove},
    {2, SidebarGrid::kIconRow, SidebarButton::Layout::IconAbove,
     2, SidebarGrid::kFlatPictureRow, SidebarButton::Layout::PictureOverlay},
    {SidebarGrid::kBareIconColumns, SidebarGrid::kBareIconRow, SidebarButton::Layout::IconOnly,
     2, SidebarGrid::kFlatPictureRow, SidebarButton::Layout::PictureOverlay},
    {SidebarGrid::kBareIconColumns, SidebarGrid::kBareIconRow, SidebarButton::Layout::IconOnly,
     3, SidebarGrid::kFlatPictureRow, SidebarButton::Layout::PictureOnly},
};
constexpr int kSidebarTop = 146;    // below the radar and the credits

/// Short captions: the full names ("Heavy Vehicle Factory") only fit a tile at an unreadable
/// font size. The tooltip keeps the full name.
std::string builderShortcutLabel(int itemID) {
    switch(itemID) {
        case Structure_ConstructionYard:  return _("Con. Yard");
        case Structure_LightFactory:      return _("Light");
        case Structure_Barracks:          return _("Barracks");
        case Structure_WOR:               return _("WOR");
        case Structure_HeavyFactory:      return _("Heavy");
        case Structure_HighTechFactory:   return _("Hi-Tech");
        case Structure_StarPort:          return _("Starport");
        case Structure_ChaosFactory:      return _("Chaos");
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

    // The top bar: the news ticker and the windows about the whole game (layoutTopBar).
    using SidebarIcons::Icon;
    windowWidget.addWidget(&newsticker, Point(5, 2), Point(newsticker.getMinimumSize().x, topBar.getSize().y - 4));
    const auto addBarButton = [this](SidebarButton& button, Icon icon, const std::string& caption,
                                     const std::string& tooltip, std::function<void()> action) {
        button.setIcon(icon);
        button.setCaption(caption);
        button.setTooltipText(tooltip);
        button.setOnClick(std::move(action));
        windowWidget.addWidget(&button, Point(0, 2), Point(32, topBar.getSize().y - 4));
    };
    addBarButton(pauseButton, Icon::Pause, _("Pause"),
                 _("Pause or resume the match (Space). Any active player can use this."),
                 std::bind(&Game::toggleMatchPause, currentGame));
    addBarButton(optionsButton, Icon::Options, _("Options"), _("Game menu: save, load, settings and leaving the match."),
                 std::bind(&Game::onOptions, currentGame));
    addBarButton(mentatButton, Icon::Mentat, _("Mentat"), _("Ask your Mentat about buildings, units and the mission."),
                 std::bind(&Game::onMentat, currentGame));
    // Read-only match statistics, in every mode and while observing.
    addBarButton(statsButton, Icon::Stats, _("Stats"), _("Match statistics: production, spice, kills, losses and damage."),
                 std::bind(&Game::onHouseStats, currentGame));
    // City sim only: draw() shows it once the city is running.
    addBarButton(budgetButton, Icon::Budget, _("Budget"),
                 _("Open city budget") + UnitCommandTooltips::hotkeySuffix(Hotkeys::Action::CityBudget),
                 std::bind(&Game::onCityBudget, currentGame));
    budgetButton.setVisible(false);
    addBarButton(feedbackButton, Icon::Feedback, _("Feedback"), _("Send a feature request or report an issue."),
                 std::bind(&Game::onFeedback, currentGame));
    addBarButton(zoomOutButton, Icon::ZoomOut, "", _("Zoom out"), std::bind(&Game::zoomOut, currentGame));
    addBarButton(zoomInButton, Icon::ZoomIn, "", _("Zoom in"), std::bind(&Game::zoomIn, currentGame));
    for(SidebarButton* zoom : {&zoomOutButton, &zoomInButton}) zoom->setLayout(SidebarButton::Layout::IconOnly);
    layoutTopBar();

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

    if(showViewControls)
        mapViewControlsRect = SDL_Rect{viewControlsRight - 2 * viewButtonWidth - viewButtonGap, viewControlsY,
                                       2 * viewButtonWidth + viewButtonGap, viewButtonHeight};
#ifdef DUNECITY_MOBILE
    // Zooming has no wheel here: the two buttons stay on the map, a fingertip in size, left of
    // the Dune2R view controls.
    {
        const int zoomSize = std::max(44, viewButtonHeight);
        const int right = showViewControls ? mapViewControlsRect.x - viewButtonGap : viewControlsRight;
        const int left = right - 2 * zoomSize - 6;
        windowWidget.setWidgetGeometry(&zoomOutButton, Point(left, viewControlsY), Point(zoomSize, zoomSize));
        windowWidget.setWidgetGeometry(&zoomInButton, Point(right - zoomSize, viewControlsY), Point(zoomSize, zoomSize));
        mapViewControlsRect = SDL_Rect{left, viewControlsY, viewControlsRight - left, zoomSize};
    }
#endif

    // A persistent map-screen notice, clear of the population and view controls.
    joinRequestButton.setText("Waiting for join requests");
    joinRequestButton.setTooltipText("Waiting for the host. Click for request options.");
    joinRequestButton.setTextColor(COLOR_RGB(255,255,255));
    joinRequestButton.setOnClick(std::bind(&Game::onJoinRequests, currentGame));
    joinRequestButton.setVisible(false);
    windowWidget.addWidget(&joinRequestButton,
        Point(std::max(8, viewControlsRight - 600), viewControlsY + (mapViewControlsRect.h > 0 ? mapViewControlsRect.h + 12 : 0)),
        Point(std::min(600, viewControlsRight - 8), 44));

    // add radar
    const Point radarOrigin(getRendererWidth() - sideBar.getSize().x + SIDEBAR_COLUMN_WIDTH, 0);
    const Point radarSize = radarView.getMinimumSize();
    windowWidget.addWidget(&radarView, radarOrigin, radarSize);
    radarView.setOnRadarClick(std::bind(&Game::onRadarClick, currentGame, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));

    // The empty sidebar, in groups (layoutSidebar): tools, map views, places.
    const auto addTile = [this](SidebarButton& button, Icon icon, const std::string& caption,
                                const std::string& tooltip, bool toggles, std::function<void()> action) {
        button.setIcon(icon);
        button.setCaption(caption);
        button.setTooltipText(tooltip);
        button.setToggleButton(toggles);
        button.setOnClick(std::move(action));
        button.setVisible(false);
        windowWidget.addWidget(&button, Point(getRendererWidth() - sideBar.getSize().x + 24, kSidebarTop),
                               Point(SidebarGrid::columnWidth(2), SidebarGrid::kIconRow));
    };
    addTile(bulldozeButton, Icon::Bulldoze, _("Bulldoze"),
            _("Bulldoze: drag over your own buildings, zones and roads to demolish them. Right click or Esc stops."),
            true, []() { currentGame->toggleBulldozeTool(); });
    addTile(repairAllButton, Icon::Repair, _("Repair"),
            _("Repair all: automatically start paid building repairs. Click to switch on or off."),
            true, []() {
                if(pLocalHouse && pLocalPlayer && !currentGame->isObserving())
                    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_HOUSE_AUTO_REPAIR,
                                                                        pLocalHouse->isAutoRepairEnabled() ? 0u : 1u));
            });
    addTile(upgradeAllButton, Icon::RepairAndUpgrade, _("Upgrade"),
            "", // updateUpgradeButton
            true, [this]() { repairAndUpgradeAll(); });
    // The house's AI partner's role; only a house with a QuantBot partner gets it (docs/ai-roles.md).
    addTile(aiRoleButton, Icon::AiPartner, aiRoleLabel(AIRole::Fighter),
            _("AI behaviour: what your AI partner does. Click to switch: None, Build (economy only), Fight (army only), Both."),
            false, []() {
                if(const auto* partner = localAiPartner())
                    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(),
                        CMD_AI_SUPPORT_ROLE, static_cast<Uint32>(nextAiRole(partner->getRole()))));
            });
    addTile(skipMissionButton, Icon::Skip, _("Skip level"),
            _("Skip this level and continue to the next one (asks first)."),
            false, std::bind(&Game::onSkipMission, currentGame));
    skipMissionButton.setLayout(SidebarButton::Layout::IconBeside);

    addTile(movementPathsButton, Icon::Paths, _("Paths"), UnitCommandTooltips::movementPaths(),
            true, []() { currentGame->toggleMovementPaths(); });
    // Local display controls: no simulation command or save-state change needed.
    const auto addOverlayTile = [&](SidebarButton& button, Icon icon, const std::string& caption,
                                    const std::string& tooltip, DuneCity::CityOverlayMode mode) {
        addTile(button, icon, caption, tooltip, true, [mode]() {
            currentGame->setCityOverlayMode(currentGame->getCityOverlayMode() == mode
                ? DuneCity::CityOverlayMode::None : mode);
        });
    };
    addOverlayTile(landValueOverlayButton, Icon::LandValue, _("Value"),
        _("Show land value: green is high, red is low. Click again to hide (Shift+5; Shift+1 off)."),
        DuneCity::CityOverlayMode::LandValue);
    addOverlayTile(crimeOverlayButton, Icon::Crime, _("Crime"),
        _("Show crime: red is high, green is low. Click again to hide (Shift+6; Shift+1 off)."),
        DuneCity::CityOverlayMode::CrimeRate);
    addOverlayTile(pollutionOverlayButton, Icon::Pollution, _("Pollution"),
        _("Show pollution: green is clean, purple is polluted. Click again to hide (Shift+4; Shift+1 off)."),
        DuneCity::CityOverlayMode::Pollution);

    // Builder shortcuts: one per builder type the house owns. Each opens the build menu of the
    // least busy builder.
    for(std::size_t i = 0; i < kBuilderShortcutTypes.size(); ++i) {
        const int itemID = kBuilderShortcutTypes[i];
        addTile(builderButtons[i], Icon::None, builderShortcutLabel(itemID), itemID == Structure_Airport
                    ? _("Select your Airport: buy city airplanes there")
                    : fmt::sprintf(_("Open the build menu of your least busy %s"), resolveItemName(itemID)),
                false, [itemID]() { currentGame->selectBuilderOfType(itemID); });
    }
    addTile(ornithopterSelectButton, Icon::None, _("Ornis"),
            _("Select all ornithopters") + UnitCommandTooltips::hotkeySuffix(Hotkeys::Action::SelectOrnithopters),
            false, std::bind(&Game::selectAllOrnithopters, currentGame));
    addTile(chemicalCarryallSelectButton, Icon::None, _("Chem."), _("Select all chemical carryalls"),
            false, std::bind(&Game::selectAllChemicalCarryalls, currentGame));

    toolTiles = {&bulldozeButton, &repairAllButton, &upgradeAllButton, &aiRoleButton,
                 &movementPathsButton, &landValueOverlayButton, &crimeOverlayButton, &pollutionOverlayButton};
    for(std::size_t i = 0; i < builderButtons.size(); ++i) placeTiles[i] = &builderButtons[i];
    placeTiles[builderButtons.size()] = &ornithopterSelectButton;
    placeTiles[builderButtons.size() + 1] = &chemicalCarryallSelectButton;
    const auto shareFontSize = [](const auto& tiles) {
        const int size = SidebarButton::commonFontSize(tiles, SidebarGrid::columnWidth(2));
        for(SidebarButton* tile : tiles) tile->setFontSize(size);
    };
    shareFontSize(toolTiles);
    shareFontSize(placeTiles);
    tornieFamilyPresentation = ModManager::instance().isTornieFamilyContentActive();

    // add chat manager; in city mode below the population and RCI readouts (added next),
    // which the first chat lines otherwise overwrite. All of it clears the bar's 12 px border.
    const int readoutTop = topBar.getSize().y + 12;
    const int chatTop = currentGame->isCitySimEnabled() ? readoutTop + 22 + 18 + 4 : 60;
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
                               Point(12, readoutTop),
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
                               Point(12, readoutTop + labelHeight),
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

void GameInterface::showBudgetButton(bool show) {
    if(budgetButton.isVisible() == show) return;
    budgetButton.setVisible(show);
    layoutTopBar();
}

void GameInterface::layoutTopBar() {
    constexpr int left = 5, gap = 4, bareButton = 36, zoomButton = 30, readableTicker = 240;
    const int height = topBar.getSize().y - 4;
    int right = getRendererWidth() - sideBar.getSize().x - 4;
#ifndef DUNECITY_MOBILE
    for(SidebarButton* zoom : {&zoomInButton, &zoomOutButton}) {
        right -= zoomButton;
        windowWidget.setWidgetGeometry(zoom, Point(right, 2), Point(zoomButton, height));
        right -= gap;
    }
#endif
    std::vector<SidebarButton*> buttons;
    int captionWidth = SidebarButton::captionWidth(_("Resume"), SidebarButton::kFontSize);
    for(SidebarButton* button : {&pauseButton, &optionsButton, &mentatButton, &statsButton, &budgetButton, &feedbackButton}) {
        if(!button->isVisible()) continue;
        buttons.push_back(button);
        captionWidth = std::max(captionWidth, SidebarButton::captionWidth(button->getCaption(), SidebarButton::kFontSize));
    }
    // Captions beside the icons while the news ticker keeps a readable width.
    const int captioned = captionWidth + height + 8;
    const int count = static_cast<int>(buttons.size());
    const bool captions = right - left - count * (captioned + gap) >= readableTicker;
    const int width = captions ? captioned : bareButton;
    right -= count * (width + gap) - gap;
    windowWidget.setWidgetGeometry(&newsticker, Point(left, 2), Point(right - gap - left, height));
    for(SidebarButton* button : buttons) {
        button->setLayout(captions ? SidebarButton::Layout::IconBeside : SidebarButton::Layout::IconOnly);
        windowWidget.setWidgetGeometry(button, Point(right, 2), Point(width, height));
        right += width + gap;
    }
}

void GameInterface::updateSidebar() {
    const bool nothingSelected = currentGame->getSelectedList().empty();
    // Repairs, upgrades and demolition are orders about a house, so they are not an observer's to give.
    const bool commands = nothingSelected && pLocalHouse && pLocalPlayer && !currentGame->isObserving();
    const QuantBot* partner = localAiPartner();
    bulldozeButton.setVisible(nothingSelected && currentGame->mayUseBulldozeTool());
    repairAllButton.setVisible(commands);
    upgradeAllButton.setVisible(commands);
    aiRoleButton.setVisible(nothingSelected && partner);
    skipMissionButton.setVisible(nothingSelected && currentGame->canSkipMission());
    // Views only change what this machine draws.
    movementPathsButton.setVisible(nothingSelected);
    for(SidebarButton* overlay : {&landValueOverlayButton, &crimeOverlayButton, &pollutionOverlayButton})
        overlay->setVisible(nothingSelected && currentGame->isCitySimEnabled());

    // Pressed states follow keyboard shortcuts and the network too.
    bulldozeButton.setToggleState(currentGame->currentCursorMode == Game::CursorMode_Bulldoze);
    repairAllButton.setToggleState(pLocalHouse && pLocalHouse->isAutoRepairEnabled());
    // The partner's live role, which a command changes a few cycles after the click.
    if(partner) aiRoleButton.setCaption(aiRoleLabel(partner->getRole()));
    movementPathsButton.setToggleState(settings.general.showMovementPaths);
    const auto overlay = currentGame->getCityOverlayMode();
    landValueOverlayButton.setToggleState(overlay == DuneCity::CityOverlayMode::LandValue);
    crimeOverlayButton.setToggleState(overlay == DuneCity::CityOverlayMode::CrimeRate);
    pollutionOverlayButton.setToggleState(overlay == DuneCity::CityOverlayMode::Pollution);

    if(nothingSelected) refreshSidebarCounts();
    if(commands) updateUpgradeButton();
    const HOUSETYPE pictureHouse = pLocalHouse ? static_cast<HOUSETYPE>(pLocalHouse->getHouseID())
                                               : static_cast<HOUSETYPE>(currentGame->getInterfaceHouseID());
    const auto updatePlace = [&](SidebarButton& button, int itemID, int count) {
        button.setVisible(nothingSelected && count > 0);
        if(!button.isVisible()) return;
        button.setPicture(resolveItemPicture(itemID, pictureHouse));
        button.setBadge(count > 1 ? "x" + std::to_string(count) : "");
    };
    for(std::size_t i = 0; i < kBuilderShortcutTypes.size(); ++i)
        updatePlace(builderButtons[i], kBuilderShortcutTypes[i],
                    pLocalHouse ? pLocalHouse->getNumItems(kBuilderShortcutTypes[i]) : 0);
    updatePlace(ornithopterSelectButton, Unit_Ornithopter, ornithopterCount);
    updatePlace(chemicalCarryallSelectButton, Unit_ChemicalCarryall, chemicalCarryallCount);

    if(nothingSelected) layoutSidebar();
}

void GameInterface::layoutSidebar() {
    // Moving a button rebuilds its textures: only when another set of them shows.
    Uint32 shown = 0;
    std::array<std::vector<SidebarButton*>, 4> groups;  // tools, skip level, views, places
    constexpr std::size_t kSkip = 1, kPlaces = 3;
    int bit = 0;
    for(std::size_t i = 0; i < toolTiles.size(); ++i, ++bit) {
        if(!toolTiles[i]->isVisible()) continue;
        shown |= 1u << bit;
        groups[i < 4 ? 0 : 2].push_back(toolTiles[i]);
    }
    if(skipMissionButton.isVisible()) {
        shown |= 1u << bit;
        groups[kSkip].push_back(&skipMissionButton);
    }
    ++bit;
    for(SidebarButton* tile : placeTiles) {
        if(tile->isVisible()) {
            shown |= 1u << bit;
            groups[kPlaces].push_back(tile);
        }
        ++bit;
    }
    if(shown == shownSidebarTiles) return;
    shownSidebarTiles = shown;

    const auto groupHeight = [&](std::size_t group, const SidebarDensity& density) {
        const int count = static_cast<int>(groups[group].size());
        if(group == kSkip) return SidebarGrid::kStanceRow;
        return group == kPlaces ? SidebarGrid::height(count, density.pictureColumns, density.pictureRow)
                                : SidebarGrid::height(count, density.iconColumns, density.iconRow);
    };
    const int available = getRendererHeight() - 2 - kSidebarTop;
    const SidebarDensity* density = std::begin(kSidebarDensities);
    for(; density != std::end(kSidebarDensities) - 1; ++density) {
        int total = -SidebarGrid::kGroupGap;
        for(std::size_t group = 0; group < groups.size(); ++group)
            if(!groups[group].empty()) total += groupHeight(group, *density) + SidebarGrid::kGroupGap;
        if(total <= available) break;
    }
    const int left = getRendererWidth() - sideBar.getSize().x + 24;
    int top = kSidebarTop;
    for(std::size_t group = 0; group < groups.size(); ++group) {
        const bool places = group == kPlaces;
        if(group == kSkip && !groups[group].empty())   // one full-width row: its caption never gives way
            windowWidget.setWidgetGeometry(&skipMissionButton, Point(left, top), Point(SidebarGrid::kWidth, SidebarGrid::kStanceRow));
        else for(std::size_t i = 0; i < groups[group].size(); ++i) {
            const SDL_Rect place = places ? SidebarGrid::cell(static_cast<int>(i), density->pictureColumns, density->pictureRow)
                                          : SidebarGrid::cell(static_cast<int>(i), density->iconColumns, density->iconRow);
            groups[group][i]->setLayout(places ? density->pictureLayout : density->iconLayout);
            windowWidget.setWidgetGeometry(groups[group][i], Point(left + place.x, top + place.y), Point(place.w, place.h));
        }
        if(!groups[group].empty()) top += groupHeight(group, *density) + SidebarGrid::kGroupGap;
    }
}

void GameInterface::refreshSidebarCounts() {
    if(sidebarCountCycle == currentGame->getGameCycleCount() && sidebarCountHouse == pLocalHouse) return;
    sidebarCountCycle = currentGame->getGameCycleCount();
    sidebarCountHouse = pLocalHouse;
    ornithopterCount = chemicalCarryallCount = 0;
    for(const auto* unit : unitList) {
        if(!currentGame->canControlHouse(unit->getOwner()) || !unit->isRespondable()) continue;
        if(isOrnithopterUnit(unit->getItemID())) ++ornithopterCount;
        else if(unit->getItemID() == Unit_ChemicalCarryall) ++chemicalCarryallCount;
    }

    // Every own builder the house's technology lets upgrade that is not upgrading already
    // (BuilderBase::canStartUpgrade, which the command checks again when it runs).
    pendingUpgrades.clear();
    runningUpgrades = 0;
    float paid = 0.0f, price = 0.0f;
    if(pLocalHouse) {
        for(const StructureBase* structure : structureList) {
            if(structure->getOwner() != pLocalHouse || !structure->isABuilder()) continue;
            const auto* builder = static_cast<const BuilderBase*>(structure);
            if(builder->isUpgrading()) {
                ++runningUpgrades;
                paid += builder->getUpgradeProgress().toFloat();
                price += builder->getUpgradeCost();
            } else if(builder->isAllowedToUpgrade()) {
                pendingUpgrades.emplace_back(builder->getUpgradeCost(), builder->getObjectID());
            }
        }
    }
    std::sort(pendingUpgrades.begin(), pendingUpgrades.end());
    upgradeProgress = price > 0.0f ? paid / price : 0.0f;
}

void GameInterface::updateUpgradeButton() {
    // Lit with a progress bar while upgrades run, dimmed while a click could not start one.
    const bool affordable = !pendingUpgrades.empty() && pLocalHouse && pendingUpgrades.front().first <= pLocalHouse->getCredits();
    upgradeAllButton.setToggleState(runningUpgrades > 0);
    upgradeAllButton.setProgress(runningUpgrades > 0 ? upgradeProgress : -1.0f);
    upgradeAllButton.setDimmed(runningUpgrades == 0 && !affordable);

    std::string tooltip;
    if(runningUpgrades > 0) tooltip = fmt::sprintf(_("Upgrades running: %d. Ready to start: %d."), runningUpgrades, static_cast<int>(pendingUpgrades.size()));
    else if(pendingUpgrades.empty()) tooltip = _("Upgrade all: none of your buildings has an upgrade available.");
    else if(!affordable) tooltip = fmt::sprintf(_("Upgrade all: not enough credits, the cheapest upgrade costs %d."), pendingUpgrades.front().first);
    else tooltip = _("Repair & upgrade all: switch automatic repair on and start every upgrade your credits cover, cheapest first.");
    if(tooltip == upgradeTooltip) return;   // setting one renders it
    upgradeTooltip = tooltip;
    upgradeAllButton.setTooltipText(tooltip);
}

void GameInterface::repairAndUpgradeAll() {
    if(!pLocalHouse || !pLocalPlayer || currentGame->isObserving()) return;
    refreshSidebarCounts();
    int credits = pLocalHouse->getCredits();
    if(pendingUpgrades.empty() || pendingUpgrades.front().first > credits) {
        currentGame->addUrgentMessageToNewsTicker(!pendingUpgrades.empty()
            ? fmt::sprintf(_("Not enough credits: upgrade costs %d"), pendingUpgrades.front().first)
            : runningUpgrades > 0 ? _("Already upgrading") : _("Nothing to upgrade"));
        return;
    }
    auto& commands = currentGame->getCommandManager();
    const Uint8 player = pLocalPlayer->getPlayerID();
    if(!pLocalHouse->isAutoRepairEnabled()) commands.addCommand(Command(player, CMD_HOUSE_AUTO_REPAIR, 1u));
    // Cheapest first, while the balance covers every upgrade started so far: an upgrade is
    // paid over time, so starting more than the credits cover only leaves them paused.
    int started = 0;
    for(const auto& [cost, builderID] : pendingUpgrades) {
        if(cost > credits) break;
        credits -= cost;
        commands.addCommand(Command(player, CMD_BUILDER_UPGRADE, builderID));
        ++started;
    }
    const int eligible = static_cast<int>(pendingUpgrades.size());
    currentGame->addUrgentMessageToNewsTicker(fmt::sprintf(_("Repair all on. Upgrading %d of %d"), started, eligible)
        + (started < eligible ? _(" (credits)") : ""));
}

void GameInterface::draw(Point position) {
    if(tornieFamilyPresentation) {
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
    pauseButton.setCaption(currentGame->isGamePaused() ? _("Resume")
        : (currentGame->isPauseRequestPending() ? _("Pausing") : _("Pause")));
    pauseButton.setIcon(currentGame->isGamePaused() ? SidebarIcons::Icon::Play : SidebarIcons::Icon::Pause);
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
            showBudgetButton(true);
        } else {
            populationLabel.setVisible(false);
            rciDemandLabel.setVisible(false);
            showBudgetButton(false);
        }
    }

    Window::drawContents(position);

    // Update and draw disaster notifications (top center, stacked vertically)
    {
        const int notificationWidth = 320;
        const int notificationHeight = 44;
        const int notificationSpacing = 4;
        const int stackX = (getRendererWidth() - notificationWidth) / 2;
        int stackY = topBar.getSize().y + 16;  // Below the bar: its buttons stay in reach.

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

    // A type picked from the selected group's pictures: narrowing the selection replaces the
    // panel, so it happens here rather than inside the panel's own click.
    if(auto* group = dynamic_cast<MultiUnitInterface*>(pObjectContainer)) {
        const int itemID = group->takeChosenType();
        if(itemID != ItemID_Invalid) {
            currentGame->keepOnlyUnitType(itemID);
            return;
        }
    }

    // The empty sidebar yields its place to a selection's panel.
    updateSidebar();
    if(selection.empty()) {
        removeOldContainer();
        return;
    }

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
