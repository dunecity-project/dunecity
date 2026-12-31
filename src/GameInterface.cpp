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
#include <FileClasses/TextManager.h>
#include <House.h>
#include <Command.h>
#include <players/AgentSeat.h>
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
#include <misc/MegaDriveGraphics.h>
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

/// The Russian hacks write their names in capitals, which are too wide for a tile.
std::string capitalized(std::string text) {
    for(std::size_t i = 2; i + 1 < text.size(); ++i) {
        const auto lead = static_cast<unsigned char>(text[i]), next = static_cast<unsigned char>(text[i + 1]);
        if(lead != 0xD0 || next < 0x90 || next > 0xAF) continue;    // U+0410..U+042F
        const unsigned code = 0x410 + (next - 0x90) + 0x20;
        text[i] = static_cast<char>(0xC0 | (code >> 6));
        text[i + 1] = static_cast<char>(0x80 | (code & 0x3F));
        ++i;
    }
    return text;
}

/// Short captions: the full names ("Heavy Vehicle Factory") only fit a tile at an unreadable
/// font size. The tooltip keeps the full name.
std::string builderShortcutLabel(int itemID) {
    if(ModManager::instance().isMegaDriveContentActive()) {
        const char* name = megaDriveHackItemName(ModManager::instance().getMegaDriveHack(), itemID);
        if(!name) {
            switch(itemID) {
                case Structure_ConstructionYard: name = "Construction Yard"; break;
                case Structure_Barracks: name = "Barracks"; break;
                case Structure_WOR: name = "WOR"; break;
                case Structure_StarPort: name = "Starport"; break;
                default: return resolveItemName(itemID);
            }
        }
        const std::string& localized = pTextManager->getModLocalized(name);
        if(itemID == Structure_ConstructionYard && localized == name) return _("Con. Yard");    // "Construction" alone is too wide
        return capitalized(localized);
    }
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
    pauseButton.setVisible(!AgentSeat::matchWatched());    // A live Dune Bench match waits for nobody.
    addBarButton(optionsButton, Icon::Options, _("Options"),
                 AgentSeat::matchWatched() ? _("Game menu: settings and stopping the test.")
                                           : _("Game menu: save, load, settings and leaving the match."),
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

    const auto activeGraphicsStyle = []() {
        if(pGFXManager && pGFXManager->isDune2RGraphicsActive()) {
            return GRAPHICS_STYLE_DUNE2R;
        }
        return GFXManager::activeGraphicsStyle();
    };
    graphicsStyleButton.setText(_(graphicsStyleName(activeGraphicsStyle())));
    graphicsStyleButton.setTooltipText(settings.video.dune2rBeta
        ? _("Cycle graphics style: Classic, Mega Drive, High Res, Sega High Res, Dune 2R")
        : _("Cycle graphics style: Classic, Mega Drive, High Res, Sega High Res"));
    graphicsStyleButton.setOnClick(std::bind(&Game::cycleGraphicsStyle, currentGame));
    // Keep the graphics toggle clear of the top bar and reserve the widest
    // mode label ("Sega High Res") so cycling styles never resizes or shifts it.
    const Point classicButtonSize = GUIStyle::getInstance().getMinimumButtonSize(_("Classic"));
    const Point megaDriveButtonSize = GUIStyle::getInstance().getMinimumButtonSize(_("Mega Drive"));
    const Point highResButtonSize = GUIStyle::getInstance().getMinimumButtonSize(_("High Res"));
    const Point segaHighResButtonSize = GUIStyle::getInstance().getMinimumButtonSize(_("Sega High Res"));
    const Point dune2rButtonSize = GUIStyle::getInstance().getMinimumButtonSize(_("Dune 2R"));
    const int viewButtonWidth = std::max({104, classicButtonSize.x + 12,
        megaDriveButtonSize.x + 12, highResButtonSize.x + 12,
        segaHighResButtonSize.x + 12, dune2rButtonSize.x + 12});
    const int viewButtonHeight = std::max({32, classicButtonSize.y,
        megaDriveButtonSize.y, highResButtonSize.y,
        segaHighResButtonSize.y, dune2rButtonSize.y});
    const int viewControlsRight = getRendererWidth() - sideBar.getSize().x - 10;
    const int viewControlsY = getHeight(pTopBarTex) + 6;
    windowWidget.addWidget(&graphicsStyleButton,
        Point(viewControlsRight - viewButtonWidth, viewControlsY),
        Point(viewButtonWidth, viewButtonHeight));
    graphicsStyleButton.setVisible(settings.general.showGraphicsButton);
    mapViewControlsRect = SDL_Rect{viewControlsRight - viewButtonWidth, viewControlsY,
                                   viewButtonWidth, viewButtonHeight};
#ifdef DUNECITY_MOBILE
    // Zooming has no wheel here: the two buttons stay on the map, a fingertip in size, left of
    // the graphics style toggle.
    {
        const int viewButtonGap = 10;
        const int zoomSize = std::max(44, viewButtonHeight);
        const int right = mapViewControlsRect.x - viewButtonGap;
        const int left = right - 2 * zoomSize - 6;
        windowWidget.setWidgetGeometry(&zoomOutButton, Point(left, viewControlsY), Point(zoomSize, zoomSize));
        windowWidget.setWidgetGeometry(&zoomInButton, Point(right - zoomSize, viewControlsY), Point(zoomSize, zoomSize));
        mapViewControlsRect = SDL_Rect{left, viewControlsY, viewControlsRight - left, zoomSize};
    }
#endif

    // A persistent map-screen notice, clear of the population and view controls.
    joinRequestButton.setText(_("Waiting for join requests"));
    joinRequestButton.setTooltipText(_("Waiting for the host. Click for request options."));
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
    const bool megaDrive = ModManager::instance().isMegaDriveContentActive();
    upgradesAvailable = !megaDrive;
    if(megaDrive) {
        for(int item = ItemID_FirstID; item <= ItemID_LastID && !upgradesAvailable; ++item)
            for(int house = 0; house < NUM_HOUSES && !upgradesAvailable; ++house) {
                const auto& data = currentGame->objectData.data[item][house];
                upgradesAvailable = data.enabled && data.upgradeLevel > 0;
            }
    }
    addTile(bulldozeButton, Icon::Bulldoze, megaDrive ? _("Sell") : _("Bulldoze"),
            megaDrive ? _("Sell: returns half the building's price, proportional to its remaining health.")
                      : _("Bulldoze: drag over your own buildings, zones and roads to demolish them. Right click or Esc stops."),
            true, []() { currentGame->toggleBulldozeTool(); });
    // The house's two switches; updateSidebar puts their state in the caption.
    const auto switchHouse = [](CMDTYPE command, bool enable) {
        if(pLocalHouse && pLocalPlayer && !currentGame->isObserving())
            currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), command, enable ? 1u : 0u));
    };
    addTile(autoRepairButton, Icon::Repair, _("Auto repair off"),
            _("Repair every damaged building, on or off. For one: select it, click its wrench."),
            true, [switchHouse]() { switchHouse(CMD_HOUSE_AUTO_REPAIR, pLocalHouse && !pLocalHouse->isAutoRepairEnabled()); });
    addTile(autoUpgradeButton, Icon::Upgrade, _("Auto upgrade off"),
            _("Upgrade factories and yards when you can pay, cheapest first, on or off."),
            true, [switchHouse]() { switchHouse(CMD_HOUSE_AUTO_UPGRADE, pLocalHouse && !pLocalHouse->isAutoUpgradeEnabled()); });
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

    addTile(movementPathsButton, Icon::Paths, _("Paths"), UnitCommandTooltips::movementPaths(),
            true, []() { currentGame->toggleMovementPaths(); });
    addTile(weaponRangesButton, Icon::Range, _("Range"), UnitCommandTooltips::weaponRanges(),
            true, []() { currentGame->toggleWeaponRanges(); });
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

    toolTiles = {&bulldozeButton, &aiRoleButton,
                 &movementPathsButton, &weaponRangesButton, &landValueOverlayButton, &crimeOverlayButton, &pollutionOverlayButton};
    toolRows = {&autoRepairButton, &autoUpgradeButton, &skipMissionButton};
    for(std::size_t i = 0; i < builderButtons.size(); ++i) placeTiles[i] = &builderButtons[i];
    placeTiles[builderButtons.size()] = &ornithopterSelectButton;
    placeTiles[builderButtons.size() + 1] = &chemicalCarryallSelectButton;
    for(SidebarButton* row : toolRows) {
        row->setLayout(SidebarButton::Layout::IconRow);
        row->resize(SidebarGrid::kWidth, SidebarGrid::kStanceRow);
    }
    const int toolSize = std::min(SidebarButton::commonFontSize(toolTiles, SidebarGrid::columnWidth(2)),
                                  SidebarButton::commonFontSize(toolRows, SidebarGrid::kWidth));
    for(SidebarButton* tile : toolTiles) tile->setFontSize(toolSize);
    for(SidebarButton* row : toolRows) row->setFontSize(toolSize);
    const int placeSize = SidebarButton::commonFontSize(placeTiles, SidebarGrid::columnWidth(2));
    for(SidebarButton* tile : placeTiles) tile->setFontSize(placeSize);
    tornieFamilyPresentation = ModManager::instance().isTornieFamilyContentActive();

    // add chat manager; in city mode below the population and RCI readouts (added next),
    // which the first chat lines otherwise overwrite. All of it clears the bar's 12 px border.
    const int readoutTop = topBar.getSize().y + 12;
    // A watched Dune Bench match shows the AI's plans here, below its name and the graphics button.
    const int chatTop = AgentSeat::matchWatched() ? viewControlsY + viewButtonHeight + 8
                      : currentGame->isCitySimEnabled() ? readoutTop + 22 + 18 + 4 : 60;
    windowWidget.addWidget(&chatManager, Point(20, chatTop), Point(getRendererWidth() - sideBar.getSize().x, 360));

    // Always-visible population pill (city sim mode only). Sits just below
    // the top bar, left-aligned, so the player sees their city growing
    // without having to open the Shift+C stats overlay.
    {
        populationLabel.setText(_("Pop: 0"));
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
        modVersionLabel.setText(_("MOD: ") + modDisplayName);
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
    autoRepairButton.setVisible(commands);
    autoUpgradeButton.setVisible(commands && upgradesAvailable);
    aiRoleButton.setVisible(nothingSelected && partner);
    skipMissionButton.setVisible(nothingSelected && currentGame->canSkipMission());
    // Views only change what this machine draws.
    movementPathsButton.setVisible(nothingSelected);
    weaponRangesButton.setVisible(nothingSelected);
    for(SidebarButton* overlay : {&landValueOverlayButton, &crimeOverlayButton, &pollutionOverlayButton})
        overlay->setVisible(nothingSelected && currentGame->isCitySimEnabled());

    // Pressed states follow keyboard shortcuts and the network too.
    bulldozeButton.setToggleState(currentGame->currentCursorMode == Game::CursorMode_Bulldoze);
    const bool autoRepair = pLocalHouse && pLocalHouse->isAutoRepairEnabled();
    const bool autoUpgrade = pLocalHouse && pLocalHouse->isAutoUpgradeEnabled();
    autoRepairButton.setToggleState(autoRepair);
    autoRepairButton.setCaption(autoRepair ? _("Auto repair on") : _("Auto repair off"));
    autoUpgradeButton.setToggleState(autoUpgrade);
    autoUpgradeButton.setCaption(autoUpgrade ? _("Auto upgrade on") : _("Auto upgrade off"));
    // The partner's live role, which a command changes a few cycles after the click.
    if(partner) aiRoleButton.setCaption(aiRoleLabel(partner->getRole()));
    movementPathsButton.setToggleState(settings.general.showMovementPaths);
    weaponRangesButton.setToggleState(settings.general.showWeaponRanges);
    const auto overlay = currentGame->getCityOverlayMode();
    landValueOverlayButton.setToggleState(overlay == DuneCity::CityOverlayMode::LandValue);
    crimeOverlayButton.setToggleState(overlay == DuneCity::CityOverlayMode::CrimeRate);
    pollutionOverlayButton.setToggleState(overlay == DuneCity::CityOverlayMode::Pollution);

    if(nothingSelected) refreshSidebarCounts();
    autoUpgradeButton.setProgress(upgradeProgress);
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
    std::array<std::vector<SidebarButton*>, 4> groups;
    constexpr std::size_t kTools = 0, kRows = 1, kViews = 2, kPlaces = 3;
    int bit = 0;
    for(std::size_t i = 0; i < toolTiles.size(); ++i, ++bit) {
        if(!toolTiles[i]->isVisible()) continue;
        shown |= 1u << bit;
        groups[i < 2 ? kTools : kViews].push_back(toolTiles[i]);
    }
    // A tool without a neighbour is a row too, not half a row.
    if(groups[kTools].size() == 1) groups[kRows].swap(groups[kTools]);
    for(SidebarButton* row : toolRows) {
        if(row->isVisible()) {
            shown |= 1u << bit;
            groups[kRows].push_back(row);
        }
        ++bit;
    }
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
        if(group == kRows) return SidebarGrid::height(count, 1, SidebarGrid::kStanceRow);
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
        for(std::size_t i = 0; i < groups[group].size(); ++i) {
            const int index = static_cast<int>(i);
            // Rows keep their captions at every density.
            const SDL_Rect place = group == kPlaces ? SidebarGrid::cell(index, density->pictureColumns, density->pictureRow)
                                 : group == kRows   ? SidebarGrid::cell(index, 1, SidebarGrid::kStanceRow)
                                                    : SidebarGrid::cell(index, density->iconColumns, density->iconRow);
            groups[group][i]->setLayout(group == kPlaces ? density->pictureLayout
                                      : group == kRows   ? SidebarButton::Layout::IconRow : density->iconLayout);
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

    float paid = 0.0f, price = 0.0f;
    if(pLocalHouse) {
        for(const StructureBase* structure : structureList) {
            if(structure->getOwner() != pLocalHouse || !structure->isABuilder()) continue;
            const auto* builder = static_cast<const BuilderBase*>(structure);
            if(!builder->isUpgrading()) continue;
            paid += builder->getUpgradeProgress().toFloat();
            price += builder->getUpgradeCost();
        }
    }
    upgradeProgress = price > 0.0f ? paid / price : -1.0f;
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
    const int activeStyle = (pGFXManager && pGFXManager->isDune2RGraphicsActive())
        ? GRAPHICS_STYLE_DUNE2R
        : GFXManager::activeGraphicsStyle();
    const std::string visualLabel = _(graphicsStyleName(activeStyle));
    if(graphicsStyleButton.getText() != visualLabel) {
        graphicsStyleButton.setText(visualLabel);
    }
    if(graphicsStyleButton.isVisible() != settings.general.showGraphicsButton) {
        graphicsStyleButton.setVisible(settings.general.showGraphicsButton);
    }
    if(pGFXManager) {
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
                populationLabel.setText(fmt::sprintf(_("Pop: %d"), displayPop));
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
                text = first->name + _(" wants to play");
                if(count > 1) text += " (+" + std::to_string(count - 1) + ")";
                tooltip = _("Click to approve or reject:\n");
                for(const auto& request : requests) if(!request.spectator) tooltip += request.name + "\n";
                pending = true;
            }
        } else if(currentGame->isSpectating()) {
            const auto& state = direct->playRequestState();
            const auto& name = settings.general.playerName;
            if(state == "pending") { text = name + _(": waiting for host approval"); pending = true; }
            else if(state == "approved") text = name + _(": approved - joining");
            else if(state == "declined") text = _("Request declined - still spectating");
            else if(state == "error") text = _("Request failed - click to try again");
            tooltip = pending ? _("Waiting for the host. Click for request options.")
                              : _("Click for request-to-play options.");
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

    drawText(_("=== CITY STATS ==="), 12);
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

    drawText(fmt::sprintf(_("Population: %d"), totalPop), 12);
    drawText(fmt::sprintf("  R: %d%s  C: %d%s  I: %d%s", resPop, resArrow, comPop, comArrow, indPop, indArrow), 10);
    
    if (totalPop > 0) {
        drawBar(resPop, totalPop, 0, 200, 0);
        drawBar(comPop, totalPop, 0, 100, 255);
        drawBar(indPop, totalPop, 200, 200, 0);
    }

    auto& budget = citySim->getCityBudget();
    int32_t lastRevenue = budget.getLastTaxRevenue();
    
    drawText(fmt::sprintf(_("Treasury: %d"), citySim->getTotalFunds()), 12);
    drawText(fmt::sprintf(_("Tax Revenue: %d"), lastRevenue), 10);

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
    drawText(fmt::sprintf(_("Power: %d%% %s"), powerPercent, powerIcon), 12, powerColor);

    drawText(fmt::sprintf(_("Year: %d"), citySim->getCityYear()), 12);

    auto overlayMode = currentGame->getCityOverlayMode();
    if (overlayMode != DuneCity::CityOverlayMode::None) {
        const char* overlayName = N_("Unknown");
        switch (overlayMode) {
            case DuneCity::CityOverlayMode::PowerGrid:      overlayName = N_("Power Grid"); break;
            case DuneCity::CityOverlayMode::TrafficDensity: overlayName = N_("Traffic"); break;
            case DuneCity::CityOverlayMode::Pollution:      overlayName = N_("Pollution"); break;
            case DuneCity::CityOverlayMode::LandValue:      overlayName = N_("Land Value"); break;
            case DuneCity::CityOverlayMode::CrimeRate:      overlayName = N_("Crime"); break;
            case DuneCity::CityOverlayMode::Population:     overlayName = N_("Population"); break;
            default: break;
        }
        drawText(fmt::sprintf(_("Overlay: %s"), _(overlayName)), 10);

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
                lowLabel = N_("Unpowered"); highLabel = N_("Powered");
                break;
            case DuneCity::CityOverlayMode::TrafficDensity:
                r1 = 0;   g1 = 255; b1 = 0;   r2 = 255; g2 = 0;   b2 = 0;
                lowLabel = N_("Low"); highLabel = N_("High");
                break;
            case DuneCity::CityOverlayMode::Pollution:
                r1 = 0;   g1 = 255; b1 = 0;   r2 = 150; g2 = 0;   b2 = 200;
                lowLabel = N_("Clean"); highLabel = N_("Polluted");
                break;
            case DuneCity::CityOverlayMode::LandValue:
                r1 = 255; g1 = 0;   b1 = 0;   r2 = 0;   g2 = 255; b2 = 0;
                lowLabel = N_("Low"); highLabel = N_("High");
                break;
            case DuneCity::CityOverlayMode::CrimeRate:
                r1 = 0;   g1 = 255; b1 = 0;   r2 = 255; g2 = 0;   b2 = 0;
                lowLabel = N_("Safe"); highLabel = N_("Dangerous");
                break;
            case DuneCity::CityOverlayMode::Population:
                r1 = 50;  g1 = 50;  b1 = 50;  r2 = 255; g2 = 255; b2 = 255;
                lowLabel = N_("Sparse"); highLabel = N_("Dense");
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
        sdl2::texture_ptr lowTex = pFontManager->createTextureWithText(*lowLabel ? _(lowLabel) : std::string(), COLOR_WHITE, 9);
        if (lowTex) {
            SDL_Rect d = { textX, textY, 0, 0 };
            SDL_QueryTexture(lowTex.get(), nullptr, nullptr, &d.w, &d.h);
            SDL_RenderCopy(renderer, lowTex.get(), nullptr, &d);
        }
        sdl2::texture_ptr highTex = pFontManager->createTextureWithText(*highLabel ? _(highLabel) : std::string(), COLOR_WHITE, 9);
        if (highTex) {
            SDL_Rect d = { textX + legendBarWidth - 80, textY, 80, 0 };
            SDL_QueryTexture(highTex.get(), nullptr, nullptr, &d.w, &d.h);
            SDL_RenderCopy(renderer, highTex.get(), nullptr, &d);
        }
        textY += 14;
    }

    textY += 4;
    drawText(_("Press C to toggle"), 10);
}

void GameInterface::addDisasterNotification(DisasterType type, const std::string& message, int durationSeconds, int affectedCount) {
    auto notification = std::make_unique<DisasterNotification>();
    notification->setDisaster(type, message, durationSeconds, affectedCount);
    disasterNotifications_.push_back(std::move(notification));
}
