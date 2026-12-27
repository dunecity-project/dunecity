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

#ifndef HOUSECHOICEMENU_H
#define HOUSECHOICEMENU_H

#include "MenuBase.h"
#include <GUI/StaticContainer.h>
#include <GUI/VBox.h>
#include <GUI/Label.h>
#include <GUI/TextButton.h>
#include <GUI/DropDownBox.h>
#include <GUI/dune/AIPlayerSelector.h>
#include <GUI/PictureLabel.h>
#include <GUI/PictureButton.h>
#include <DataTypes.h>
#include <GUI/TextView.h>
#include <mod/ModInfo.h>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionsCampaign.h>
#include <Network/CustomGamePlayerPolicy.h>
#include <array>

class HouseChoiceMenu : public MenuBase {
public:
    enum class CampaignMode { Classic, RazorMissions, DuneCity };

    /// City and Sega campaigns are offline on their dedicated campaign maps.
    explicit HouseChoiceMenu(bool online = true, bool keepRules = false, bool showLobby = false,
                             CampaignMode mode = CampaignMode::Classic);
    HouseChoiceMenu(bool online, bool keepRules, bool showLobby, bool duneCity)
        : HouseChoiceMenu(online, keepRules, showLobby, duneCity ? CampaignMode::DuneCity : CampaignMode::Classic) {}
    virtual ~HouseChoiceMenu();

    void onChildWindowClose(Window* pChildWindow) override;

    // Static accessors for AI settings (so SinglePlayerMenu can read them)
    static bool isOnline() { return s_online; }
    static bool isSeparateFactionCoop() { return s_online && s_separateFactionCoop; }
    static bool isSingleMission() { return s_singleMission; }
    static bool isPublicGame() { return s_publicGame; }
    static int getStartLevel() { return s_startLevel; }
    /// The AI partner's player class sharing the human's house; empty for no partner.
    static const std::string& getPartnerClass() { return s_partnerClass; }
    /// The player class of every enemy house.
    static const std::string& getEnemyClass() {
        return s_campaignMode == CampaignMode::RazorMissions ? s_razorEnemyClass : s_enemyClass;
    }
    static int getCampaignSkin() { return s_campaignSkin; }
    /// Play the reworked RWRK_ maps (misc/ReworkedCampaign.h) instead of the original missions.
    static bool isReworkedMaps() { return s_reworkedMaps && s_campaignMode == CampaignMode::Classic; }
    static const DuneCityCampaign::Campaign& cityCampaign() { return DuneCityCampaign::campaigns[s_cityIndex]; }
    static bool isDuneCityCampaign() { return s_campaignMode == CampaignMode::DuneCity; }
    /// The place in RazorMissionsCampaign::kSets of the chosen Sega campaigns.
    static int getRazorSet() { return s_razorSet; }
    /// Opens the Sega Campaigns screen on this set (a one-click link).
    static void setRazorSet(int set) { s_razorSet = set; }
    static bool isRazorMissionsCampaign() { return s_campaignMode == CampaignMode::RazorMissions; }
    static const SettingsClass::GameOptionsClass& getGameOptions() { return s_currentGameOptions; }

private:
    void updateConnection();
    void populateConnections();
    void populatePartners();
    void populateLevels();
    void onHouseButton(int button);
    void onModSelectionChanged(bool interactive);
    void updateModDescription();
    void updateHouseChoice();
    void refreshHouseChoices();
    bool reworkedMapsAllowed() const;
    bool duneCityCampaignAllowed() const;
    bool razorMissionsCampaignAllowed() const;
    void selectSegaSet(int set);
    /// DuneCity and Sega Campaigns screens: the start mission's name and goals for the enemy AI chosen.
    void updateMissionDescription();
    bool showsRemasteredWatermark() const override { return s_reworkedMaps && campaignMode == CampaignMode::Classic; }

    void onHouseLeft();
    void onHouseRight();
    
    void onGameOptions();
    void onPartnerChanged(bool interactive);
    void onEnemyChanged(bool interactive);
    void populateEnemies();

    StaticContainer windowWidget;
    VBox            optionsVBox;

    PictureLabel    selectYourHouseLabel;
    Label titleLabel, selectedHouseLabel, onlineDescription;
    DropDownBox connectionDropDown, journeyDropDown, visibilityDropDown;
    TextButton loadButton;

    PictureButton   house1Button;
    PictureButton   house2Button;
    PictureButton   house3Button;
    std::array<PictureButton, NUM_PLAYER_HOUSES> houseCircleButtons;
    std::array<TextButton, RazorMissionsCampaign::kSets.size()> razorSetButtons;

    PictureButton   houseLeftButton;
    PictureButton   houseRightButton;

    DropDownBox     startLevelDropDown;
    DropDownBox     campaignSkinDropDown;
    DropDownBox     campaignMapsDropDown;
    DropDownBox     modDropDown;
    TextView        modDescription;
    Label           missionLabel;
    TextView        missionDescription;
    std::vector<ModInfo> availableMods;
    TextButton      backButton;
    Label          supportDescription;
    Label          enemyDescription;
    AIPlayerSelector partnerSelector;
    AIPlayerSelector enemySelector;
    TextButton hostCoopButton;
    TextButton      gameOptionsButton;

    bool showLobby;
    CampaignMode campaignMode;
    bool duneCityOnly; ///< the DuneCity Campaign screen
    bool razorOnly;    ///< the Sega Campaigns screen
    CustomGamePlayerPolicy::HouseRoster houseChoices;
    std::vector<int> reworkedHouses; ///< houses with all 22 reworked missions
    int currentHouseChoiceScrollPos;

    // Static storage for AI settings
    static int s_house;
    static bool s_online, s_singleMission, s_publicGame;
    static bool s_separateFactionCoop;
    static int s_startLevel;
    static std::string s_partnerClass;
    static std::string s_enemyClass;
    static std::string s_razorEnemyClass;
    static int s_campaignSkin;
    static bool s_reworkedMaps;
    static CampaignMode s_campaignMode;
    static int s_cityIndex;
    static int s_razorSet;
    static SettingsClass::GameOptionsClass s_currentGameOptions;
};

#endif // HOUSECHOICEMENU_H
