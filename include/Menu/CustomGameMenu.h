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

#ifndef CUSTOMGAMEMENU_H
#define CUSTOMGAMEMENU_H

#include <GUI/StaticContainer.h>
#include <GUI/VBox.h>
#include <GUI/HBox.h>
#include <GUI/Label.h>
#include <GUI/TextButton.h>
#include <GUI/ListBox.h>
#include <GUI/TextBox.h>
#include <GUI/DropDownBox.h>
#include <GUI/PictureLabel.h>
#include <GUI/Checkbox.h>

#include <mod/ModInfo.h>
#include <INIMap/MapLibrary.h>
#include <DataTypes.h>

#include <string>
#include <vector>

#include "MenuBase.h"

struct CustomPlaySetup;

class CustomGameMenu : public MenuBase
{
public:
    CustomGameMenu(bool multiplayer, bool LANServer = true, CustomPlaySetup* setup = nullptr);
    virtual ~CustomGameMenu();

    /**
        This method is called, when the child window is about to be closed.
        This child window will be closed after this method returns.
        \param  pChildWindow    The child window that will be closed
    */
    void onChildWindowClose(Window* pChildWindow) override;

private:
    /// Read the library again: on opening, and when another mod brings another campaign.
    void loadMaps();
    void fillFilters();
    /// Folders and maps for the current folder, search text, filters and order.
    void rebuildMapList();
    bool passesFilters(const MapLibrary::Map& map) const;
    void showMap(const MapLibrary::Map* map);
    void onNext();
    void onCancel();
    void onLoad();
    void onGameOptions();
    void onMultiplePlayersPerHouseChange();
    void onSearchChange();
    void clearFilters();
    void onMapListSelectionChange(bool bInteractive);
    /// Host: generate a Random Skirmish map with open starts, then continue with it as the chosen map.
    void onRandomMap();
    /// Show a folder with every filter cleared and select the map at @a path; false if not listed.
    bool selectMap(const std::string& path, const std::string& showFolder);
    const MapLibrary::Map* selectedMap() const;
    /// Show the mod the selected map needs, or else the one the player picked.
    void chooseModForMap();
    void showMod(const std::string& name);
    /// Make the mod shown in the list the active one and take over its rule defaults.
    bool activateShownMod();

    /// Full path of the selected local or downloaded map; empty until downloaded.
    std::string getSelectedMapPath() const;

    CustomPlaySetup* setup = nullptr;
    HBox connectionRow;
    DropDownBox connectionChoice, visibilityChoice;

    bool bMultiplayer;
    bool bLANServer;

    SettingsClass::GameOptionsClass currentGameOptions;

    StaticContainer windowWidget;
    VBox            mainVBox;

    Label           captionLabel;

    HBox            mainHBox;

    // left VBox with map list and map options
    VBox            leftVBox;
    HBox            searchRow;
    Label           searchLabel;
    TextBox         searchBox;          ///< words in a map's name, author, mod, folder, house, size, format or tags
    DropDownBox     sortChoice;
    HBox            filterRow;
    DropDownBox     playersFilter, sizeFilter, modFilter, authorFilter;
    TextButton      clearButton;
    std::vector<std::string> filterMods, filterAuthors;
    ListBox         folderList;
    HBox            mapListHeader;
    std::vector<MapLibrary::Map> mapEntries;
    std::vector<size_t> visibleMaps;
    std::vector<std::string> folders;   ///< the folder behind each row of folderList
    std::string     folder;             ///< the open one: kAllMaps, kAllSkirmish, kAllMissions or a collection
    std::string     folderBeforeSearch;
    std::string     playerMod;          ///< the mod the player picked, as opposed to one a map needs
    ListBox         mapList;
    HBox            optionsHBox;
    Checkbox        multiplePlayersPerHouseCheckbox;
    Checkbox        allowJoinAfterStartCheckbox;
    TextButton      gameOptionsButton;

    // right VBox with mini map
    VBox            rightVBox;
    PictureLabel    minimap;
    HBox            mapPropertiesHBox;
    VBox            mapPropertyNamesVBox;
    VBox            mapPropertyValuesVBox;
    Label           mapTitle;
    Label           mapPropertySize;
    Label           mapPropertyPlayers;
    Label           mapPropertyAuthors;
    Label           mapPropertyMod;
    Label           mapPropertyStart;
    Label           mapPropertyLicense;
    Label           mapPopularity;
    
    // Mod selection
    Label           modLabel;
    DropDownBox     modDropDown;
    std::vector<ModInfo> availableMods;

    // bottom row of buttons
    HBox            buttonHBox;
    TextButton      nextButton;
    TextButton      loadButton;
    TextButton      randomMapButton;
    TextButton      cancelButton;

};

#endif //CUSTOMGAMEMENU_H
