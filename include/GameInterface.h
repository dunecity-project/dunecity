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

#ifndef GAMEINTERFACE_H
#define GAMEINTERFACE_H

#include <GUI/Window.h>
#include <GUI/StaticContainer.h>
#include <GUI/TextButton.h>
#include <GUI/SidebarButton.h>
#include <GUI/PictureLabel.h>
#include <GUI/Label.h>
#include <GUI/dune/ChatManager.h>
#include <GUI/dune/NewsTicker.h>
#include <GUI/dune/DisasterNotification.h>

#include <array>
#include <data.h>
#include <string>
#include <utility>
#include <vector>
#include <functional>
#include <climits>

#include <RadarView.h>

class ObjectInterface;
class House;

/// This class represents the in-game interface.
class GameInterface : public Window {
public:
    /// default constructor
    GameInterface();
    const SDL_Rect& getMapViewControlsRect() const { return mapViewControlsRect; }

    /// destructor
    virtual ~GameInterface();

    /**
        Draws this window to screen. This method should be called every frame.
        \param  position    Position to draw the window to. The position of the window is added to this.
    */
    void draw(Point position) override;
    /// Draw child dialogs after the HUD, so counters cannot cover their text.
    void drawDialogs();

    /**
        Checks whether the newticker currently shows a message
        \return true if a message is shown, false otherwise
    */
    virtual bool newsTickerHasMessage() {
        return newsticker.hasMessage();
    }

    /**
        This method adds a message to the news ticker
        \param  text    the message to add
    */
    virtual void addToNewsTicker(const std::string& text) {
        newsticker.addMessage(text);
    }

    /**
        This method adds a urgent message to the news ticker
        \param  text    the urgent message to add
    */
    virtual void addUrgentMessageToNewsTicker(const std::string& text) {
        newsticker.addUrgentMessage(text);
    }

    /**
        This method adds a disaster notification
        \param  type            the type of disaster
        \param  message         the notification message
        \param  durationSeconds duration in seconds
        \param  affectedCount   number of zones affected
    */
    virtual void addDisasterNotification(DisasterType type, const std::string& message, int durationSeconds, int affectedCount);

    /**
        Returns the radar view
        \return the radar view
    */
    RadarView& getRadarView() { return radarView; };

    /**
        Returns the chat manager
        \return the chat manager
    */
    ChatManager& getChatManager() { return chatManager; };


    /**
        This method updates the object interface
    */
    virtual void updateObjectInterface();

    /**
        Toggle the city stats HUD overlay
    */
    void toggleCityStatsOverlay() { showCityStatsOverlay = !showCityStatsOverlay; }

private:
    /// Counts what the empty sidebar shows, once per game cycle: aircraft and upgrades.
    void refreshSidebarCounts();
    void updateUpgradeButton();
    void removeOldContainer();
    /// Disables the freshly created object panel while observing, so every panel type is
    /// read-only from one place. See the definition for why disabling the container is enough.
    void makeContainerReadOnlyWhileObserving();
    void drawCityStatsOverlay();
    void updateJoinRequestButton();
    /// The news ticker and, right-aligned, the buttons that are shown: with captions when there is room.
    void layoutTopBar();
    void showBudgetButton(bool show);
    /// Shows the empty sidebar's buttons that apply now, with their pressed states and counts.
    void updateSidebar();
    /// Gives the shown buttons their places: the roomiest density that fits the screen.
    void layoutSidebar();
    /// Repair & upgrade all: automatic repair on, then CMD_BUILDER_UPGRADE for every own
    /// builder that can be upgraded now, cheapest first, while the credits cover the total.
    void repairAndUpgradeAll();


    ObjectInterface*    pObjectContainer;       ///< The container holding information about the currently selected unit/structure
    Uint32              objectID;               ///< The id of the currently selected object

    StaticContainer     windowWidget;           ///< The main widget of this interface

    // The top bar: the windows about the whole game.
    NewsTicker          newsticker;             ///< The newsticker showing news on the game (e.g. new starport prices, harvester fill level, etc.)
    SidebarButton       pauseButton;
    SidebarButton       optionsButton;          ///< Button for accessing the ingame menu
    SidebarButton       mentatButton;           ///< Button for accessing the mentat menu
    SidebarButton       statsButton;            ///< Opens the read-only match statistics window
    SidebarButton       budgetButton;           ///< City sim mode only: opens the budget mini-window
    SidebarButton       feedbackButton;
    SidebarButton       zoomOutButton;          ///< One zoom step out (Game::zoomOut)
    SidebarButton       zoomInButton;           ///< One zoom step in (Game::zoomIn)
    TextButton          dune2rZoomButton;       ///< Dune2R only: cycles local presentation zoom
    TextButton          dune2rVisualButton;     ///< Dune2R only: crossfades classic/enhanced visuals
    SDL_Rect            mapViewControlsRect{};  ///< The buttons on the map, excluded from touch edge scrolling.
    PictureLabel        topBar;                 ///< The background of the top bar

    PictureLabel        sideBar;                ///< The background of the side bar

    RadarView           radarView;              ///< This is the minimap/radar in the side bar

    ChatManager         chatManager;            ///< Manages chat manages shown overlayed with the main map
    TextButton          joinRequestButton;
    bool                joinRequestFlash = false;
    // The sidebar while nothing is selected. Tools first.
    SidebarButton       bulldozeButton;         ///< Opens and closes the Bulldoze cursor (BulldozeTool.h)
    SidebarButton       repairAllButton;        ///< The house's automatic repair
    SidebarButton       upgradeAllButton;       ///< Automatic repair on, and every affordable upgrade; lit while upgrades run
    SidebarButton       aiRoleButton;           ///< The house's AI partner's role
    SidebarButton       skipMissionButton;      ///< On a row of its own below the tools
    // Map views.
    SidebarButton       movementPathsButton;
    SidebarButton       landValueOverlayButton;
    SidebarButton       crimeOverlayButton;
    SidebarButton       pollutionOverlayButton;
    // Places and units to jump to: builderButtons, then the aircraft.
    SidebarButton       ornithopterSelectButton;///< Select all controllable, responding ornithopters
    SidebarButton       chemicalCarryallSelectButton;///< Select all controllable, responding chemical carryalls
    int                 ornithopterCount = 0;
    int                 chemicalCarryallCount = 0;
    bool                tornieFamilyPresentation = false;
    /// The house's builders that can start an upgrade, cheapest first: cost, builder.
    std::vector<std::pair<int, Uint32>> pendingUpgrades;
    int                 runningUpgrades = 0;
    float               upgradeProgress = 0.0f; ///< Of the running upgrades together, 0 to 1
    std::string         upgradeTooltip;
    Uint32              sidebarCountCycle = static_cast<Uint32>(-1);
    const House*        sidebarCountHouse = nullptr;
    /// Builder types with a shortcut on the empty-selection sidebar, in build order. The
    /// Airport is no builder but sells city airplanes from its panel, and one Airport among
    /// thousands of city buildings is hard to find on the map (Stefan, 2026-11-23: "make airport
    /// available on the side menu so you can find it"); it comes second so it is easy to spot.
    static constexpr std::array<int, 10> kBuilderShortcutTypes{
        Structure_ConstructionYard, Structure_Airport, Structure_Barracks, Structure_WOR, Structure_Worfinery,
        Structure_LightFactory, Structure_HeavyFactory, Structure_HighTechFactory,
        Structure_StarPort, Structure_ChaosFactory};
    std::array<SidebarButton, kBuilderShortcutTypes.size()> builderButtons; ///< Opens a builder's build menu
    std::array<SidebarButton*, 8> toolTiles{};  ///< The four tools, then the four views
    std::array<SidebarButton*, kBuilderShortcutTypes.size() + 2> placeTiles{};
    Uint32              shownSidebarTiles = 0;  ///< One bit per tile layoutSidebar placed

    bool                showCityStatsOverlay;   ///< Whether to show the city stats overlay

    Label               modVersionLabel;        ///< High-contrast active match mod/version badge.
    Label               harvesterCountLabel;    ///< Local-house count, independent of watermark visibility
    int                 displayedHarvesterCount = -1;
    Label               populationLabel;        ///< Always-visible "Pop: N" pill (city sim mode only). Refreshed in update().
    Label               rciDemandLabel;         ///< RCI demand readout (city sim mode only), sits just below populationLabel.
    int                 lastShownPopulation = -1; ///< Tracks last value pushed to populationLabel; avoids redundant setText.
    int                 lastShownResValve = INT_MIN; ///< Tracks last RCI snapshot pushed to rciDemandLabel.
    int                 lastShownComValve = INT_MIN;
    int                 lastShownIndValve = INT_MIN;

    std::vector<std::unique_ptr<DisasterNotification>> disasterNotifications_;
};
    #endif // GAMEINTERFACE_H
