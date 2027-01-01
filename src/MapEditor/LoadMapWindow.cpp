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

#include <MapEditor/LoadMapWindow.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/INIFile.h>

#include <GUI/Spacer.h>
#include <GUI/GUIStyle.h>
#include <GUI/QstBox.h>
#include <GUI/dune/DuneStyle.h>

#include <misc/fnkdat.h>
#include <misc/FileSystem.h>
#include <misc/draw_util.h>
#include <misc/format.h>
#include <misc/string_util.h>

#include <INIMap/CampaignMapLibrary.h>
#include <INIMap/INIMapPreviewCreator.h>
#include <INIMap/MapCatalogue.h>
#include <INIMap/MapLibrary.h>
#include <INIMap/MapMetadata.h>

#include <globals.h>


LoadMapWindow::LoadMapWindow(Uint32 color) : Window(0,0,0,0), color(color), loadMapSingleplayer(false) {

    // set up window
    SDL_Texture *pBackground = pGFXManager->getUIGraphic(UI_NewMapWindow);
    setBackground(pBackground);

    setCurrentPosition(calcAlignedDrawingRect(pBackground, HAlign::Center, VAlign::Center));

    setWindowWidget(&mainHBox);

    mainHBox.addWidget(HSpacer::create(16));
    mainHBox.addWidget(&mainVBox);
    mainHBox.addWidget(HSpacer::create(16));

    titleLabel.setTextColor(COLOR_LIGHTYELLOW, COLOR_TRANSPARENT);
    titleLabel.setAlignment((Alignment_Enum) (Alignment_HCenter | Alignment_VCenter));
    titleLabel.setText(_("Load Map"));
    mainVBox.addWidget(&titleLabel);

    mainVBox.addWidget(VSpacer::create(22));

    mainVBox.addWidget(&centralHBox, 346);


    centralHBox.addWidget(&leftVBox, 0.8);

    leftVBox.addWidget(&mapTypeButtonsHBox, 24);

    singleplayerUserMapsButton.setText(_("SP User Maps"));
    singleplayerUserMapsButton.setTextColor(color);
    singleplayerUserMapsButton.setToggleButton(true);
    singleplayerUserMapsButton.setOnClick(std::bind(&LoadMapWindow::onMapTypeChange, this, 0));
    mapTypeButtonsHBox.addWidget(&singleplayerUserMapsButton);

    multiplayerUserMapsButton.setText(_("MP User Maps"));
    multiplayerUserMapsButton.setTextColor(color);
    multiplayerUserMapsButton.setToggleButton(true);
    multiplayerUserMapsButton.setOnClick(std::bind(&LoadMapWindow::onMapTypeChange, this, 1));
    mapTypeButtonsHBox.addWidget(&multiplayerUserMapsButton);

    campaignMapsButton.setText(_("Campaign"));
    campaignMapsButton.setTextColor(color);
    campaignMapsButton.setToggleButton(true);
    campaignMapsButton.setOnClick(std::bind(&LoadMapWindow::onMapTypeChange, this, 2));
    mapTypeButtonsHBox.addWidget(&campaignMapsButton);

    leftVBox.addWidget(&installedMapButtonsHBox, 24);
    singleplayerMapsButton.setText(_("Missions"));
    multiplayerMapsButton.setText(_("Skirmish"));
    communityMapsButton.setText(_("Community"));
    int category = 3;
    for(auto* button : {&singleplayerMapsButton, &multiplayerMapsButton, &communityMapsButton}) {
        button->setTextColor(color);
        button->setToggleButton(true);
        button->setOnClick(std::bind(&LoadMapWindow::onMapTypeChange, this, category++));
        installedMapButtonsHBox.addWidget(button);
    }
    mapList.setColor(color);
    mapList.setAutohideScrollbar(false);
    mapList.setOnSelectionChange(std::bind(&LoadMapWindow::onMapListSelectionChange, this, std::placeholders::_1));
    mapList.setOnDoubleClick(std::bind(&LoadMapWindow::onLoad, this));
    leftVBox.addWidget(&mapList, 0.95);

    leftVBox.addWidget(VSpacer::create(10));

    centralHBox.addWidget(HSpacer::create(8));
    centralHBox.addWidget(Spacer::create(), 0.05);

    centralHBox.addWidget(&rightVBox, 180);
    minimap.setSurface( GUIStyle::getInstance().createButtonSurface(130,130,_("Choose map"), true, false) );
    rightVBox.addWidget(&minimap);

    rightVBox.addWidget(VSpacer::create(10));
    rightVBox.addWidget(&mapPropertiesHBox, 0.01);
    mapPropertiesHBox.addWidget(&mapPropertyNamesVBox, 75);
    mapPropertiesHBox.addWidget(&mapPropertyValuesVBox, 105);
    mapPropertyNamesVBox.addWidget(Label::create(_("Size") + ":", color));
    mapPropertySize.setTextColor(color);
    mapPropertyValuesVBox.addWidget(&mapPropertySize);
    mapPropertyNamesVBox.addWidget(Label::create(_("Players") + ":", color));
    mapPropertyPlayers.setTextColor(color);
    mapPropertyValuesVBox.addWidget(&mapPropertyPlayers);
    mapPropertyNamesVBox.addWidget(Label::create(_("Author") + ":", color));
    mapPropertyAuthors.setTextColor(color);
    mapPropertyValuesVBox.addWidget(&mapPropertyAuthors);
    mapPropertyNamesVBox.addWidget(Label::create(_("License") + ":", color));
    mapPropertyLicense.setTextColor(color);
    mapPropertyValuesVBox.addWidget(&mapPropertyLicense);
    rightVBox.addWidget(Spacer::create());

    mainVBox.addWidget(VSpacer::create(5));

    mainVBox.addWidget(&buttonHBox);

    cancelButton.setText(_("Cancel"));
    cancelButton.setTextColor(color);
    cancelButton.setOnClick(std::bind(&LoadMapWindow::onCancel, this));

    buttonHBox.addWidget(&cancelButton);

    buttonHBox.addWidget(HSpacer::create(8));

    buttonHBox.addWidget(Spacer::create());

    buttonHBox.addWidget(HSpacer::create(8));

    loadButton.setText(_("Load"));
    loadButton.setTextColor(color);
    loadButton.setOnClick(std::bind(&LoadMapWindow::onLoad, this));

    buttonHBox.addWidget(&loadButton);

    mainVBox.addWidget(VSpacer::create(10));

    onMapTypeChange(0);
}

bool LoadMapWindow::handleKeyPress(SDL_KeyboardEvent& key) {
    if(pChildWindow != nullptr) {
        bool ret = pChildWindow->handleKeyPress(key);
        return ret;
    }

    if(isEnabled() && (pWindowWidget != nullptr)) {
        if(key.keysym.sym == SDLK_RETURN) {
            onLoad();
            return true;
        } else if(key.keysym.sym == SDLK_DELETE) {
            int index = mapList.getSelectedIndex();
            if(index >= 0 && entries[index].userOwned) {
                QstBox* pQstBox = QstBox::create(   fmt::sprintf(_("Do you really want to delete '%s' ?"), mapList.getEntry(index).c_str()),
                                                    _("Yes"),
                                                    _("No"),
                                                    QSTBOX_BUTTON1);

                pQstBox->setTextColor(color);

                openWindow(pQstBox);
            }

            return true;
        } else {
            return pWindowWidget->handleKeyPress(key);
        }
    } else {
        return false;
    }
}


void LoadMapWindow::onChildWindowClose(Window* pChildWindow) {
    QstBox* pQstBox = dynamic_cast<QstBox*>(pChildWindow);
    if(pQstBox != nullptr) {
        if(pQstBox->getPressedButtonID() == QSTBOX_BUTTON1) {
            int index = mapList.getSelectedIndex();
            if(index >= 0 && entries[index].userOwned) {
                const std::string file2delete = entries[index].path;

                if(remove(file2delete.c_str()) == 0) {
                    // remove was successful => delete from list
                    mapList.removeEntry(index);
                    entries.erase(entries.begin() + index);
                    if(mapList.getNumEntries() > 0) {
                        if(index >= mapList.getNumEntries()) {
                            mapList.setSelectedItem(mapList.getNumEntries() - 1);
                        } else {
                            mapList.setSelectedItem(index);
                        }
                    }
                }
            }
        }
    }
}

void LoadMapWindow::onCancel() {
    Window* pParentWindow = dynamic_cast<Window*>(getParent());
    if(pParentWindow != nullptr) {
        pParentWindow->closeChildWindow();
    }
}

void LoadMapWindow::onLoad() {
    if(mapList.getSelectedIndex() < 0) {
        return;
    }

    loadMapname = mapList.getSelectedEntry();
    const auto& entry = entries[mapList.getSelectedIndex()];
    loadMapFilepath = entry.path;
    loadMapSingleplayer = entry.singleplayer;

    Window* pParentWindow = dynamic_cast<Window*>(getParent());
    if(pParentWindow != nullptr) {
        pParentWindow->closeChildWindow();
    }
}

void LoadMapWindow::onMapTypeChange(int buttonID)
{
    singleplayerUserMapsButton.setToggleState(buttonID == 0);
    multiplayerUserMapsButton.setToggleState(buttonID == 1);
    campaignMapsButton.setToggleState(buttonID == 2);
    singleplayerMapsButton.setToggleState(buttonID == 3);
    multiplayerMapsButton.setToggleState(buttonID == 4);
    communityMapsButton.setToggleState(buttonID == 5);
    const auto dirs = MapCatalogue::userDirectories();
    mapList.clearAllEntries();
    entries.clear();
    const auto append = [&](const std::string& directory, bool singleplayer, bool userDirectory) {
        if(directory.empty()) return;
        for(const auto& filename : getFileNamesList(directory, "ini", true, FileListOrder_Name_CaseInsensitive_Asc)) {
            if(!MapCatalogue::isMapFile(filename)) continue;
            const std::string path = directory + filename;
            const bool community = userDirectory && MapCatalogue::isCommunityMap(path);
            if(userDirectory && (buttonID == 5) != community) continue;
            entries.push_back({path, singleplayer, userDirectory && !community});
            mapList.addEntry(filename.substr(0, filename.size() - 4));
        }
    };
    switch(buttonID) {
        case 0: append(dirs[0], true, true); break;
        case 1: append(dirs[1], false, true); break;
        case 2: append(CampaignMapLibrary::exportMaps(), true, false); break;
        case 3:
        case 4:
            for(const auto& folder : MapLibrary::bundledFolders())
                if(folder.mission == (buttonID == 3)) append(folder.path, folder.mission, false);
            break;
        case 5:
            append(dirs[0], true, true);
            append(dirs[1], false, true);
            break;
    }
    loadButton.setEnabled(!entries.empty());

    if(mapList.getNumEntries() > 0) {
        mapList.setSelectedItem(0);
    } else {
        minimap.setSurface( GUIStyle::getInstance().createButtonSurface(130,130,_("No map available"), true, false) );
        mapPropertySize.setText("");
        mapPropertyPlayers.setText("");
        mapPropertyAuthors.setText("");
        mapPropertyLicense.setText("");
    }
}

void LoadMapWindow::onMapListSelectionChange(bool bInteractive)
{
    loadButton.setEnabled(mapList.getSelectedIndex() >= 0);

    if(mapList.getSelectedIndex() < 0) {
        return;
    }

    const std::string& mapFilename = entries[mapList.getSelectedIndex()].path;
    const bool userOwned = entries[mapList.getSelectedIndex()].userOwned;
    loadButton.setText(userOwned ? _("Load") : _("Load copy"));
    loadButton.setTooltipText(userOwned ? "" : _("The original is protected. Save writes a copy to your user maps."));

    INIFile inimap(mapFilename);

    int sizeX = 0;
    int sizeY = 0;

    if(inimap.hasKey("MAP","Seed")) {
        // old map format with seed value
        int mapscale = inimap.getIntValue("BASIC", "MapScale", -1);

        switch(mapscale) {
            case 0: {
                sizeX = 62;
                sizeY = 62;
            } break;

            case 1: {
                sizeX = 32;
                sizeY = 32;
            } break;

            case 2: {
                sizeX = 21;
                sizeY = 21;
            } break;

            default: {
                sizeX = 64;
                sizeY = 64;
            }
        }
    } else {
        // new map format with saved map
        sizeX = inimap.getIntValue("MAP","SizeX", 0);
        sizeY = inimap.getIntValue("MAP","SizeY", 0);
    }

    mapPropertySize.setText(std::to_string(sizeX) + " x " + std::to_string(sizeY));

    sdl2::surface_ptr pMapSurface;
    try {
        INIMapPreviewCreator mapPreviewCreator(&inimap);
        pMapSurface = mapPreviewCreator.createMinimapImageOfMap(1, DuneStyle::buttonBorderColor);
    } catch(...) {
        pMapSurface = sdl2::surface_ptr { GUIStyle::getInstance().createButtonSurface(130, 130, _("Error"), true, false) };
        loadButton.setEnabled(false);
    }
    minimap.setSurface(std::move(pMapSurface));

    const int numPlayers = MapMetadata::read(inimap, mapList.getSelectedEntry()).players;

    mapPropertyPlayers.setText(std::to_string(numPlayers));



    std::string authors = inimap.getStringValue("BASIC","Author", "-");
    if(utf8Length(authors) > 11) {
        authors = utf8Substr(authors,0,9) + "...";
    }
    mapPropertyAuthors.setText(authors);


    mapPropertyLicense.setText(inimap.getStringValue("BASIC","License", "-"));

}
