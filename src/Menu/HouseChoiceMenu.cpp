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

#include <Menu/HouseChoiceMenu.h>
#include <sand.h>
#include <Menu/PlaySetup.h>
#include <Menu/CivWarsMenu.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Menu/SinglePlayerSkirmishMenu.h>
#include <mod/ModManager.h>
#include <Network/OnlineModPolicy.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <GUI/Spacer.h>
#include <GUI/MsgBox.h>
#include <GUI/dune/GameOptionsWindow.h>
#include <Menu/HouseChoiceInfoMenu.h>
#include <SoundPlayer.h>
#include <misc/ReworkedCampaign.h>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionsCampaign.h>
#include <players/AgentSeat.h>
#include <players/EnemyDifficultyPolicy.h>
#include <misc/format.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/INIFile.h>
#include <MissionObjectives.h>
#include <players/PlayerFactory.h>


namespace {

constexpr int kVisibleHouseButtons = 3;
constexpr int kCivilizationWars = -1;
}

// Static member definitions
int HouseChoiceMenu::s_house = HOUSE_ATREIDES;
bool HouseChoiceMenu::s_online = true;
bool HouseChoiceMenu::s_separateFactionCoop = false;
bool HouseChoiceMenu::s_singleMission = false;
bool HouseChoiceMenu::s_publicGame = true;
int HouseChoiceMenu::s_startLevel = 1;
std::string HouseChoiceMenu::s_partnerClass;
std::string HouseChoiceMenu::s_enemyClass = EnemyDifficultyPolicy::kDefaultEnemy;
std::string HouseChoiceMenu::s_razorEnemyClass = "razorNormal";
int HouseChoiceMenu::s_campaignSkin = 0;
bool HouseChoiceMenu::s_reworkedMaps = false;
HouseChoiceMenu::CampaignMode HouseChoiceMenu::s_campaignMode = HouseChoiceMenu::CampaignMode::Classic;
int HouseChoiceMenu::s_cityIndex = 0;
int HouseChoiceMenu::s_razorSet = 0;
SettingsClass::GameOptionsClass HouseChoiceMenu::s_currentGameOptions;

HouseChoiceMenu::HouseChoiceMenu(bool online, bool keepRules, bool showLobby, CampaignMode mode)
 : MenuBase(), showLobby(showLobby), campaignMode(mode),
   duneCityOnly(mode == CampaignMode::DuneCity), razorOnly(mode == CampaignMode::RazorMissions)
{
    OnlineModPolicy::restoreApprovedSelection();
    houseChoices = CustomGamePlayerPolicy::selectableHouses(ModManager::instance().isTornieFamilyContentActive(),
        isHouseAvailable(HOUSE_CUSTOM), ModManager::instance().getPlayableHouses());
    for(const int house : {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_MERCENARY, HOUSE_FREMEN, HOUSE_SARDAUKAR}) {
        if(ReworkedCampaign::isAvailableForHouse(static_cast<HOUSETYPE>(house))) reworkedHouses.push_back(house);
    }
    // DuneCity and Sega campaigns are offline only for now.
    s_online = online && !duneCityOnly && !razorOnly;
    s_campaignMode = mode;
    currentHouseChoiceScrollPos = 0;
    if(!keepRules) {
        s_currentGameOptions = effectiveGameOptions;
        s_campaignSkin = settings.general.duneCityCampaignSkin == 1 ? 1 : 0;
    }

    // set up window
    int xpos = std::max(0,(getRendererWidth() - 640)/2);
    int ypos = std::max(0,(getRendererHeight() - 480)/2);

    setCurrentPosition(xpos,ypos,640,480);

    setTransparentBackground(true);

    setWindowWidget(&windowWidget);


    const int titleWidth = duneCityOnly ? 544 : razorOnly ? 260 : 174;
    titleLabel.setText(duneCityOnly ? _("Select Your Dune City Campaign")
                       : razorOnly ? _("Sega Campaigns") : _("Campaign"));
    titleLabel.setTextColor(COLOR_WHITE);
    int titleSize = 20;
    while(titleSize > 12 && GUIStyle::getInstance().getMinimumLabelSize(titleLabel.getText(), titleSize).x > titleWidth) --titleSize;
    titleLabel.setTextFontSize(titleSize);
    titleLabel.setAlignment(Alignment_HCenter);
    windowWidget.addWidget(&titleLabel, Point(48,0), Point(titleWidth,26));
    onlineDescription.setTextFontSize(duneCityOnly ? 12 : 10);
    onlineDescription.setTextColor(COLOR_WHITE);
    onlineDescription.setAlignment(Alignment_Left);
    if(duneCityOnly) windowWidget.addWidget(&onlineDescription, Point(416,30), Point(176,24));
    else if(razorOnly) windowWidget.addWidget(&onlineDescription, Point(316,0), Point(276,28));
    else windowWidget.addWidget(&onlineDescription, Point(232,0), Point(360,28));
    populateConnections();
    connectionDropDown.setOnSelectionChange([this](bool interactive) {
        const int connection = connectionDropDown.getSelectedEntryIntData();
        s_online = connection != 0;
        s_separateFactionCoop = connection == 2;
        // Remember the player's own choice; a programmatic online flow keeps its preference.
        if(interactive) rememberPlayMode(PlayModeScope::Campaign, s_online);
        updateConnection();
    });
    if(duneCityOnly) {
        // Keep the guide clear of the open dropdown, which covers the Atreides crest.
        auto addChoice = [this](const std::string& name, int id, const char* description) {
            const int y = 64 + 56 * campaignMapsDropDown.getNumEntries();
            campaignMapsDropDown.addEntry(name, id);
            auto* heading = Label::create(name, COLOR_RGB(255, 195, 92));
            heading->setAlignment(Alignment_Left);
            windowWidget.addWidget(heading, Point(232, y), Point(360, 20));
            auto* detail = Label::create(_(description), COLOR_WHITE);
            detail->setTextFontSize(12);
            detail->setAlignment(Alignment_Left);
            windowWidget.addWidget(detail, Point(232, y + 20), Point(360, 20));
        };
        int index = 0;
        for(const auto& campaign : DuneCityCampaign::campaigns)
            addChoice(campaign.name, index++, campaign.description);
        addChoice(_("Civilization Wars"), kCivilizationWars, N_("Research new weapons and fight across three lanes."));
        campaignMapsDropDown.setSelectedItem(s_cityIndex);
        campaignMapsDropDown.setOnSelectionChange([this](bool interactive) {
            if(!interactive) return;
            const int choice = campaignMapsDropDown.getSelectedEntryIntData();
            if(choice == kCivilizationWars) {
                // Generated games have their own setup, not a numbered mission list.
                campaignMapsDropDown.setSelectedItem(s_cityIndex);
                CivWarsMenu().showMenu();
                RandomSkirmish::activateMod(DuneCityCampaign::kMod);
                updateConnection();
                refreshHouseChoices();
                return;
            }
            s_cityIndex = choice;
            s_startLevel = 1;
            populateLevels();
            updateConnection();
            updateHouseChoice();
        });
        windowWidget.addWidget(&campaignMapsDropDown, Point(48,30), Point(174,24));
    } else if(razorOnly) {
        // Seven visible pack tabs across the top so all 17 Razor campaigns, 5 Full Version campaigns,
        // and the 3 unmodified 1993 Sega campaigns are one click away.
        s_razorSet = std::clamp(s_razorSet, 0, static_cast<int>(RazorMissionsCampaign::kSets.size()) - 1);
        constexpr std::array<int, 7> kTabWidths{100, 76, 58, 62, 52, 94, 84};
        int tabX = 48;
        for(size_t set = 0; set < RazorMissionsCampaign::kSets.size(); ++set) {
            auto& button = razorSetButtons[set];
            button.setText(_(RazorMissionsCampaign::kSets[set].menuName));
            button.setToggleButton(true);
            button.setToggleState(static_cast<int>(set) == s_razorSet);
            button.setOnClick([this, set]() { selectSegaSet(static_cast<int>(set)); });
            windowWidget.addWidget(&button, Point(tabX, 28), Point(kTabWidths[set], 22));
            tabX += kTabWidths[set] + 3;
        }
    } else {
        windowWidget.addWidget(&connectionDropDown, Point(48,30), Point(174,24));
    }
    journeyDropDown.addEntry(_("Full campaign"), 0);
    journeyDropDown.addEntry(_("Single mission"), 1);
    journeyDropDown.setSelectedItem(s_singleMission ? 1 : 0);
    journeyDropDown.setOnSelectionChange([this](bool interactive) { if(interactive) { s_singleMission = journeyDropDown.getSelectedIndex() == 1; populateLevels(); updateConnection(); } });
    if(!razorOnly) windowWidget.addWidget(&journeyDropDown, Point(232,30), Point(174,24));
    visibilityDropDown.addEntry(_("Private - invite code"), 0);
    visibilityDropDown.addEntry(_("Public - anyone"), 1);
    visibilityDropDown.setSelectedItem(s_publicGame ? 1 : 0);
    visibilityDropDown.setOnSelectionChange([this](bool) { s_publicGame = visibilityDropDown.getSelectedIndex() == 1; });
    if(!duneCityOnly && !razorOnly) windowWidget.addWidget(&visibilityDropDown, Point(416,30), Point(176,24));
    selectedHouseLabel.setTextColor(COLOR_WHITE);
    selectedHouseLabel.setTextFontSize(12);
    selectedHouseLabel.setAlignment(Alignment_HCenter);
    if(!duneCityOnly) windowWidget.addWidget(&selectedHouseLabel, Point(232, 154), Point(176, 36));
    else windowWidget.addWidget(&selectedHouseLabel, Point(48, 250), Point(176, 40));

    // set up house buttons: Classic and Razor arrange all houses in a circle with none hidden.
    if(!duneCityOnly) {
        for(size_t i = 0; i < houseCircleButtons.size(); ++i) {
            houseCircleButtons[i].setOnClick([this, i]() { onHouseButton(static_cast<int>(i)); });
            windowWidget.addWidget(&houseCircleButtons[i], Point(279, 56), Point(83, 91));
        }
        houseLeftButton.setVisible(false);
        houseRightButton.setVisible(false);
    } else {
        house1Button.setOnClick(std::bind(&HouseChoiceMenu::onHouseButton, this, 0));
        windowWidget.addWidget(&house1Button, Point(40,60),    Point(168,182));

        house2Button.setOnClick(std::bind(&HouseChoiceMenu::onHouseButton, this, 1));
        windowWidget.addWidget(&house2Button, Point(duneCityOnly ? 51 : 235,60), Point(168,182));

        house3Button.setOnClick(std::bind(&HouseChoiceMenu::onHouseButton, this, 2));
        windowWidget.addWidget(&house3Button, Point(430,60),   Point(168,182));

        SDL_Texture *pArrowLeft = pGFXManager->getUIGraphic(UI_Herald_ArrowLeftLarge);
        SDL_Texture *pArrowLeftHighlight = pGFXManager->getUIGraphic(UI_Herald_ArrowLeftHighlightLarge);
        houseLeftButton.setTextures(pArrowLeftHighlight, pArrowLeftHighlight, pArrowLeftHighlight);
        houseLeftButton.setOnClick(std::bind(&HouseChoiceMenu::onHouseLeft, this));
        houseLeftButton.setVisible(true);
        windowWidget.addWidget( &houseLeftButton, Point(320 - getWidth(pArrowLeft) - 85, 250), getTextureSize(pArrowLeft));

        SDL_Texture *pArrowRight = pGFXManager->getUIGraphic(UI_Herald_ArrowRightLarge);
        SDL_Texture *pArrowRightHighlight = pGFXManager->getUIGraphic(UI_Herald_ArrowRightHighlightLarge);
        houseRightButton.setTextures(pArrowRightHighlight, pArrowRightHighlight, pArrowRightHighlight);
        houseRightButton.setOnClick(std::bind(&HouseChoiceMenu::onHouseRight, this));
        houseRightButton.setVisible(true);
        windowWidget.addWidget( &houseRightButton, Point(320 + 85, 250), getTextureSize(pArrowRight));
    }

    auto label = [this](const char* text, int x, int y) {
        auto* item = Label::create(_(text));
        item->setTextFontSize(12);
        item->setTextColor(COLOR_WHITE);
        item->setAlignment(Alignment_Left);
        windowWidget.addWidget(item, Point(x, y), Point(256, 18));
    };
    label(N_("Start from"), 48, 294);
    populateLevels();
    startLevelDropDown.setOnSelectionChange([this](bool) {
        s_startLevel = startLevelDropDown.getSelectedEntryIntData();
        updateMissionDescription();
    });
    windowWidget.addWidget(&startLevelDropDown, Point(48, 315), Point(124, 22));
    if(razorOnly) {
        auto* modeLabel = Label::create(_("Campaign"));
        modeLabel->setTextFontSize(12);
        modeLabel->setTextColor(COLOR_WHITE);
        modeLabel->setAlignment(Alignment_Left);
        windowWidget.addWidget(modeLabel, Point(180, 294), Point(124, 18));
        windowWidget.addWidget(&journeyDropDown, Point(180, 315), Point(124, 22));
    }
    // Reworked maps: the RWRK_ missions, played like the campaign (same AI, briefings and map choice).
    if(!duneCityOnly && !razorOnly) {
        auto* mapsLabel = Label::create(_("Maps"));
        mapsLabel->setTextFontSize(12);
        mapsLabel->setTextColor(COLOR_WHITE);
        mapsLabel->setAlignment(Alignment_Left);
        windowWidget.addWidget(mapsLabel, Point(180, 294), Point(124, 18));
        campaignMapsDropDown.addEntry(_("Original"), 0);
        campaignMapsDropDown.addEntry(_("Reworked"), 1);
        if(!reworkedMapsAllowed()) s_reworkedMaps = false;
        campaignMapsDropDown.setSelectedItem(s_reworkedMaps ? 1 : 0);
        campaignMapsDropDown.setEnabled(reworkedMapsAllowed());
        campaignMapsDropDown.setOnSelectionChange([this](bool interactive) {
            if(!interactive) return;
            s_reworkedMaps = campaignMapsDropDown.getSelectedEntryIntData() == 1 && reworkedMapsAllowed();
            campaignMapsDropDown.setSelectedItem(s_reworkedMaps ? 1 : 0);
            populateLevels();
            refreshHouseChoices();
        });
        windowWidget.addWidget(&campaignMapsDropDown, Point(180, 315), Point(124, 22));
    }
    if(!razorOnly) {
        label(N_("DuneCity skin"), 48, 339);
        campaignSkinDropDown.addEntry(_("Classic"), 0);
        campaignSkinDropDown.addEntry(_("Dune2"), 1);
        campaignSkinDropDown.setSelectedItem(s_campaignSkin);
        campaignSkinDropDown.setOnSelectionChange([this](bool interactive) {
            if(interactive) s_campaignSkin = campaignSkinDropDown.getSelectedEntryIntData() == 1 ? 1 : 0;
        });
        campaignSkinDropDown.setEnabled(ModManager::instance().isCityModeActive());
        windowWidget.addWidget(&campaignSkinDropDown, Point(160, 337), Point(144, 24));
    }

    if(duneCityOnly || razorOnly) {
        // Dedicated campaign screens show the selected mission's title and goals in place of a mod picker.
        const int labelY = razorOnly ? 342 : 365;
        const int descY = razorOnly ? 360 : 385;
        const int descH = razorOnly ? 90 : 66;
        missionLabel.setTextFontSize(12);
        missionLabel.setTextColor(COLOR_WHITE);
        missionLabel.setAlignment(Alignment_Left);
        windowWidget.addWidget(&missionLabel, Point(48, labelY), Point(256, 18));
        missionDescription.setTextFontSize(razorOnly ? 10 : 11);
        missionDescription.setTextColor(COLOR_WHITE);
        windowWidget.addWidget(&missionDescription, Point(48, descY), Point(256, descH));
    } else {
        label(N_("Campaign mod"), 48, 365);
        availableMods = ModManager::instance().listModChoices();
        int activeIndex = 0;
        for(size_t i = 0; i < availableMods.size(); ++i) {
            const auto& mod = availableMods[i];
            modDropDown.addEntry(mod.selectionLabel(), static_cast<int>(i));
            if(mod.matchesSelectionName(ModManager::instance().getActiveModName())) activeIndex = static_cast<int>(i);
        }
        modDropDown.setSelectedItem(activeIndex);
        modDropDown.setOnSelectionChange(std::bind(&HouseChoiceMenu::onModSelectionChanged, this, std::placeholders::_1));
        windowWidget.addWidget(&modDropDown, Point(48, 386), Point(256, 22));
        modDescription.setTextFontSize(11);
        modDescription.setTextColor(COLOR_WHITE);
        windowWidget.addWidget(&modDescription, Point(48, 411), Point(256, 38));
        updateModDescription();
    }

    // AI partner: AI over full width, then Difficulty and Role side by side.
    label(N_("AI partner"), 336, 294);
    partnerSelector.addSpecial(_("None"), 0);
    partnerSelector.setShowRole(true);
    populatePartners();
    partnerSelector.setOnChange(std::bind(&HouseChoiceMenu::onPartnerChanged, this, std::placeholders::_1));
    windowWidget.addWidget(&partnerSelector.aiBox, Point(336, 313), Point(256, 22));
    windowWidget.addWidget(&partnerSelector.difficultyBox, Point(336, 337), Point(124, 22));
    windowWidget.addWidget(&partnerSelector.roleBox, Point(464, 337), Point(128, 22));
    supportDescription.setTextFontSize(10);
    supportDescription.setTextColor(COLOR_WHITE);
    supportDescription.setAlignment(Alignment_Left);
    // Two size-10 lines need 28 rows: 26 cut the descenders of the second line.
    windowWidget.addWidget(&supportDescription, Point(336, 361), Point(256, 28));
    onPartnerChanged(false);

    // Enemy AI: AI and Difficulty on one row; opponents always build and fight.
    label(N_("Enemy AI"), 336, 387);
    enemySelector.setShowRole(false);
    populateEnemies();
    enemySelector.setOnChange(std::bind(&HouseChoiceMenu::onEnemyChanged, this, std::placeholders::_1));
    windowWidget.addWidget(&enemySelector.aiBox, Point(336, 405), Point(124, 22));
    windowWidget.addWidget(&enemySelector.difficultyBox, Point(464, 405), Point(128, 22));
    enemyDescription.setTextFontSize(10);
    enemyDescription.setTextColor(COLOR_WHITE);
    enemyDescription.setAlignment(Alignment_Left);
    // Two rows higher so the taller label still ends above the button row at 455.
    windowWidget.addWidget(&enemyDescription, Point(336, 427), Point(256, 28));
    onEnemyChanged(false);

    gameOptionsButton.setText(_("Game Rules"));
    gameOptionsButton.setOnClick(std::bind(&HouseChoiceMenu::onGameOptions, this));
    windowWidget.addWidget(&gameOptionsButton, Point(184, 455), Point(128, 24));
    hostCoopButton.setOnClick([this]() {
        // Launch from the widgets, not only their last change notification.
        onPartnerChanged(false);
        onEnemyChanged(false);
        s_startLevel = startLevelDropDown.getSelectedEntryIntData();
        quit(s_house);
    });
    windowWidget.addWidget(&hostCoopButton, Point(448,455), Point(144,24));
    backButton.setText(_("Back"));
    backButton.setOnClick([this] { quit(); });
    windowWidget.addWidget(&backButton, Point(48,455), Point(128,24));
    loadButton.setText(_("Load Save"));
    loadButton.setOnClick([]() { showGameLibrary(); });
    windowWidget.addWidget(&loadButton, Point(320,455), Point(120,24));
    updateConnection();
    refreshHouseChoices();
    updateMissionDescription();
}

HouseChoiceMenu::~HouseChoiceMenu() = default;

void HouseChoiceMenu::updateMissionDescription() {
    if(!duneCityOnly && !razorOnly) return;
    const int count = duneCityOnly ? cityCampaign().count : RazorMissionsCampaign::kMissionCount;
    const int mission = std::clamp(s_startLevel, 1, count);
    std::string name;
    std::string goals;
    try {
        const std::string fileKey = duneCityOnly ? cityCampaign().filename(mission) : RazorMissionsCampaign::filename(static_cast<HOUSETYPE>(s_house), mission, s_razorSet);
        auto file = pFileManager->openCampaignFile(fileKey);
        INIFile ini(file.get());
        if(duneCityOnly) {
            DuneCityCampaign::applySettings(fileKey, ini);
            const auto& map = cityCampaign().maps[mission - 1];
            name = map.title ? map.title : ini.getStringValue("BRIEFING", "Name", "");
        } else {
            name = pTextManager->getMapText(ini, "BRIEFING", "Name");
            const std::string brief = pTextManager->getMapText(ini, "BRIEFING", "Text");
            if(!brief.empty()) goals = brief;
        }
        // The enemy AI's difficulty sets the enemy strength, and with it the first attack.
        const auto* enemy = PlayerFactory::getByPlayerClass(getEnemyClass());
        const std::string difficulty = enemy != nullptr ? enemy->getDifficulty() : std::string();
        for(const auto& line : MissionObjectivePolicy::briefingLines(MissionObjectivePolicy::briefingFromINI(ini, difficulty)))
            goals += (goals.empty() ? "" : "\n") + line;
    } catch(const std::exception& e) {
        goals = e.what();
    }
    missionLabel.setText(name.empty() ? fmt::sprintf(_("Mission %d"), mission) : fmt::sprintf(_("Mission %d: %s"), mission, name));
    missionDescription.setText(goals);
}

bool HouseChoiceMenu::duneCityCampaignAllowed() const {
    return ModManager::instance().getActiveModName() == DuneCityCampaign::kMod && cityCampaign().available();
}

bool HouseChoiceMenu::razorMissionsCampaignAllowed() const {
    return ModManager::instance().getActiveModName() == RazorMissionsCampaign::kSets[s_razorSet].mod && RazorMissionsCampaign::available(s_razorSet);
}

void HouseChoiceMenu::selectSegaSet(int set) {
    if(set < 0 || set >= static_cast<int>(RazorMissionsCampaign::kSets.size())) return;
    const std::string mod = RazorMissionsCampaign::kSets[set].mod;
    s_razorSet = set;
    for(size_t i = 0; i < razorSetButtons.size(); ++i)
        razorSetButtons[i].setToggleState(static_cast<int>(i) == s_razorSet);
    s_startLevel = 1;
    currentHouseChoiceScrollPos = 0;
    // Each hack has its own units and rules. A mod that is missing leaves the start button off.
    if(ModManager::instance().getActiveModName() != mod && RandomSkirmish::activateMod(mod))
        s_currentGameOptions = effectiveGameOptions;
    refreshHouseChoices();      // each set has its own houses
    populateLevels();
    populateEnemies();          // and its own computer player
    onEnemyChanged(false);
    updateConnection();
}

bool HouseChoiceMenu::reworkedMapsAllowed() const {
    // The reworked missions are vanilla-house maps; family editions bring their own campaigns.
    return !reworkedHouses.empty() && !ModManager::instance().isTornieFamilyContentActive();
}

void HouseChoiceMenu::refreshHouseChoices() {
    auto& manager = ModManager::instance();
    houseChoices = CustomGamePlayerPolicy::selectableHouses(manager.isTornieFamilyContentActive(),
        isHouseAvailable(HOUSE_CUSTOM), manager.getPlayableHouses());
    if(duneCityOnly) {
        // The DuneCity campaign is an Atreides campaign.
        CustomGamePlayerPolicy::HouseRoster atreides;
        for(int i = 0; i < houseChoices.count; ++i)
            if(houseChoices[i] == DuneCityCampaign::kHouse) atreides.houses[atreides.count++] = houseChoices[i];
        houseChoices = atreides;
    } else if(razorOnly) {
        // Each set has campaigns for some of the five classic houses.
        CustomGamePlayerPolicy::HouseRoster razor;
        for(HOUSETYPE h : RazorMissionsCampaign::kSets[s_razorSet].houses) {
            if(h != HOUSE_INVALID && houseChoices.contains(h)) razor.houses[razor.count++] = h;
        }
        houseChoices = razor;
    } else if(s_reworkedMaps) {
        // Only houses whose whole campaign has been reworked can start a reworked campaign.
        CustomGamePlayerPolicy::HouseRoster reworked;
        for(int i = 0; i < houseChoices.count; ++i) {
            if(std::find(reworkedHouses.begin(), reworkedHouses.end(), houseChoices[i]) != reworkedHouses.end())
                reworked.houses[reworked.count++] = houseChoices[i];
        }
        houseChoices = reworked;
    }
    currentHouseChoiceScrollPos = std::clamp(currentHouseChoiceScrollPos, 0,
        std::max(0, houseChoices.count - kVisibleHouseButtons));
    updateHouseChoice();
}

void HouseChoiceMenu::onChildWindowClose(Window* pChildWindow) {
    GameOptionsWindow* pGameOptionsWindow = dynamic_cast<GameOptionsWindow*>(pChildWindow);
    if(pGameOptionsWindow != nullptr) {
        s_currentGameOptions = pGameOptionsWindow->getGameOptions();
        // Rules stay local unless Remember is selected in the rules dialog.
    }
}

void HouseChoiceMenu::onGameOptions() {
    openWindow(GameOptionsWindow::create(s_currentGameOptions));
}

void HouseChoiceMenu::onPartnerChanged(bool /*interactive*/) {
    s_partnerClass = partnerSelector.getPlayerClass();
    const auto* partner = PlayerFactory::getByPlayerClass(s_partnerClass);
    const char* description = N_("You control economy, building and combat.");
    if(partner != nullptr) {
        switch(partner->getRole()) {
            case AIRole::Builder: description = N_("AI builds and manages your economy.\nYou command combat units."); break;
            case AIRole::Fighter: description = N_("AI commands your army: attacks and defends.\nYou build."); break;
            case AIRole::Both:
            default:              description = partner->getDifficulty() == "Defend"
                                      ? N_("Builds your economy and defends your base.")
                                      : N_("AI builds and fights alongside you."); break;
        }
    }
    supportDescription.setText(_(description));
}

void HouseChoiceMenu::onEnemyChanged(bool /*interactive*/) {
    std::string& activeEnemy = razorOnly ? s_razorEnemyClass : s_enemyClass;
    activeEnemy = enemySelector.getPlayerClass();
    const std::pair<const char*, const char*> descriptions[] = {
        {"qBotEasiest",      N_("Easy with smaller, later waves.\nEnemies only replace the army they start with.")},
        {"qBotEasy",         N_("Small waves and a limited economy.\nEnemy houses can attack at the same time.")},
        {"qBotMedium",       N_("Larger waves than Easy.\nEnemy houses can attack at the same time.")},
        {"qBotHard",         N_("Stronger economy and capped waves.\nEnemy houses can attack at the same time.")},
        {"qBotBrutal",       N_("Ground waves have no credit cap.\nEnemy houses can attack at the same time.")},
        {"qBotDefend",       N_("Builds and defends without main assaults.")},
        {"CampaignAIPlayer", N_("Uses the original campaign AI behaviour.")},
        {"razorEasy",        N_("Razor ROM AI on Easy (0.5x harvest, smaller waves).")},
        {"razorNormal",      N_("Razor ROM AI on Normal (1x harvest, standard waves).")},
        {"razorHard",        N_("Razor ROM AI on Hard (2x harvest, full waves).")},
        {"razorBrutal",      N_("Razor ROM AI on Brutal (3x harvest, full waves).")}
    };
    std::string description;
    for(const auto& [playerClass, text] : descriptions) {
        if(activeEnemy == playerClass) description = _(text);
    }
    enemyDescription.setText(description);
    updateMissionDescription();
}

void HouseChoiceMenu::onHouseButton(int button) {
    // A single house (the DuneCity campaign's Atreides) sits on the middle button.
    const int index = !duneCityOnly ? button : (currentHouseChoiceScrollPos + button - (houseChoices.count == 1 ? 1 : 0));
    if(index < 0 || index >= houseChoices.count) return;
    const int selectedHouse = houseChoices[index];

    const HOUSETYPE selectedIdentity =
        getHouseFactionIdentity(static_cast<HOUSETYPE>(selectedHouse));
    switch(selectedIdentity) {
        case HOUSE_HARKONNEN:   soundPlayer->playVoice(HouseHarkonnen, selectedHouse); break;
        case HOUSE_ATREIDES:    soundPlayer->playVoice(HouseAtreides, selectedHouse);  break;
        case HOUSE_ORDOS:       soundPlayer->playVoice(HouseOrdos, selectedHouse);     break;
        case HOUSE_FREMEN:      soundPlayer->playVoice(HouseAtreides, selectedHouse);  break;
        case HOUSE_SARDAUKAR:   soundPlayer->playVoice(HouseHarkonnen, selectedHouse); break;
        case HOUSE_MERCENARY:   soundPlayer->playVoice(HouseOrdos, selectedHouse);     break;
        case HOUSE_NEUTRAL:
        case HOUSE_WILDSPADE:
            soundPlayer->playVoice(HouseAtreides, selectedHouse);
            break;
        case HOUSE_REBELS:
        case HOUSE_KLESHMERSH:
            soundPlayer->playVoice(HouseHarkonnen, selectedHouse);
            break;
        case HOUSE_CUSTOM:
        case HOUSE_THARPIQUE: {
            const HOUSETYPE fallbackHouse =
                getHouseFallbackHouse(static_cast<HOUSETYPE>(selectedHouse));
            switch(fallbackHouse) {
                case HOUSE_ATREIDES:
                case HOUSE_FREMEN:
                case HOUSE_NEUTRAL:
                    soundPlayer->playVoice(HouseAtreides, selectedHouse);
                    break;
                case HOUSE_ORDOS:
                case HOUSE_MERCENARY:
                    soundPlayer->playVoice(HouseOrdos, selectedHouse);
                    break;
                default:
                    soundPlayer->playVoice(HouseHarkonnen, selectedHouse);
                    break;
            }
        } break;
        default:
            break;
    }

    s_house = selectedHouse;
    updateHouseChoice();
}


void HouseChoiceMenu::populateLevels() {
    startLevelDropDown.clearAllEntries();
    const int levels = duneCityOnly ? cityCampaign().count
        : razorOnly ? RazorMissionsCampaign::kMissionCount
        : s_singleMission ? 22 : 9;
    s_startLevel = std::clamp(s_startLevel, 1, levels);
    for(int i = 1; i <= levels; ++i)
        startLevelDropDown.addEntry((s_singleMission || duneCityOnly || razorOnly ? _("Mission ") : _("Level ")) + std::to_string(i), i);
    startLevelDropDown.setSelectedItem(s_startLevel - 1);
    updateMissionDescription();
}

void HouseChoiceMenu::populateConnections() {
    const bool online = s_online;
    const bool separate = s_separateFactionCoop && ModManager::instance().isTornieFamilyContentActive();
    connectionDropDown.clearAllEntries();
    connectionDropDown.addEntry(_("Offline"), 0);
    connectionDropDown.addEntry(_("Online co-op"), 1);
    if(ModManager::instance().isTornieFamilyContentActive())
        connectionDropDown.addEntry(_("Online faction co-op"), 2);
    s_online = online;
    s_separateFactionCoop = separate;
    connectionDropDown.setSelectedItem(online ? (separate ? 2 : 1) : 0);
}

void HouseChoiceMenu::populateEnemies() {
    // The Sega campaigns start against the computer player of the chosen game.
    const std::string mod = razorOnly ? RazorMissionsCampaign::kSets[s_razorSet].mod : ModManager::instance().getActiveModName();
    const std::string family = PlayerFactory::campaignFamilyForMod(mod);
    std::string& activeEnemy = razorOnly ? s_razorEnemyClass : s_enemyClass;
    enemySelector.setFamilies({"QuantBot", family});
    if(!enemySelector.selectPlayerClass(activeEnemy)) {
        const std::string fallback = family == "Razor AI" ? "razorNormal"
            : PlayerFactory::isRazorModName(mod) ? "CampaignAIPlayer" : EnemyDifficultyPolicy::kDefaultEnemy;
        if(!enemySelector.selectPlayerClass(fallback)) {
            enemySelector.selectPlayerClass(EnemyDifficultyPolicy::kDefaultEnemy);
        }
    }
    activeEnemy = enemySelector.getPlayerClass();
}

void HouseChoiceMenu::populatePartners() {
    const bool razor = razorOnly || ModManager::instance().isMegaDriveContentActive();
    // Agent profiles play only in local non-Razor games; Razor offers only QuantBot and Razor AI.
    std::vector<std::string> partners{"QuantBot"};
    if(!s_online && !razor) for(const auto& profile : AgentSeat::profiles()) partners.push_back(profile.label);
    partnerSelector.setFamilies(partners);
    if(s_partnerClass.empty() || !partnerSelector.selectPlayerClass(s_partnerClass)) partnerSelector.selectSpecial(0);
}

void HouseChoiceMenu::updateConnection() {
    populatePartners();
    const bool lobby = showLobby || !OnlineModPolicy::approved();
    const bool separate = isSeparateFactionCoop();
    hostCoopButton.setText(separate ? _("Choose faction co-op")
        : s_online && lobby ? _("Create Lobby") : s_singleMission ? _("Start Mission") : _("Start Campaign"));
    if(duneCityOnly)
        onlineDescription.setText(duneCityCampaignAllowed()
            ? fmt::sprintf(_("%d missions as Atreides"), cityCampaign().count)
            : _("Missing mod or maps"));
    else if(razorOnly)
        onlineDescription.setText(razorMissionsCampaignAllowed()
            ? std::string(_(RazorMissionsCampaign::kSets[s_razorSet].description))
            : _("Missing mod or maps"));
    else if(separate)
        onlineDescription.setText(_("Play separate allied factions.\nChoose your allies and controllers in the next screen."));
    else if(s_online && !OnlineModPolicy::approved())
        onlineDescription.setText(_("New mods use a pregame lobby.\nPlayers must join before the game starts."));
    else
        onlineDescription.setText(s_online
            ? _("Public: others can watch or ask to join.\nChoose Private for invite-only play.")
            : _("Play the campaign on this computer.\nStart directly with your chosen house and rules."));
    visibilityDropDown.setEnabled(s_online && !separate);
    visibilityDropDown.setVisible(s_online && !separate);
    journeyDropDown.setEnabled(!separate);
    startLevelDropDown.setEnabled(!separate);
    enemySelector.setEnabled(!separate);
    gameOptionsButton.setEnabled(!separate);
    partnerSelector.setEnabled(!separate && (!s_online || !lobby));
    if(separate) supportDescription.setText(_("Choose faction co-op settings in the next screen."));
    else if(s_online && lobby) supportDescription.setText(_("Choose your partner in the pregame lobby."));
    else onPartnerChanged(false);
}

void HouseChoiceMenu::updateHouseChoice() {
    if(!houseChoices.contains(s_house) && houseChoices.count > 0) s_house = houseChoices[0];
    if(razorOnly) updateMissionDescription();       // every house has its own missions
    selectedHouseLabel.setText(_("Selected:") + std::string("\n") + getLocalizedHouseName(static_cast<HOUSETYPE>(s_house)));

    if(!duneCityOnly) {
        // Place every playable house in a circle/oval around the centre label, with none hidden.
        const int n = std::min(houseChoices.count, static_cast<int>(houseCircleButtons.size()));
        std::array<Point, NUM_PLAYER_HOUSES> positions{};
        switch(n) {
            case 12:
                positions = {Point(16, 66), Point(121, 60), Point(226, 56), Point(331, 56), Point(436, 60), Point(541, 66),
                             Point(541, 188), Point(436, 194), Point(331, 198), Point(226, 198), Point(121, 194), Point(16, 188)};
                break;
            case 11:
                positions = {Point(279, 56), Point(384, 58), Point(489, 64), Point(541, 188), Point(436, 194), Point(331, 198),
                             Point(226, 198), Point(121, 194), Point(16, 188), Point(68, 64), Point(173, 58), Point(0, 0)};
                break;
            case 10:
                positions = {Point(226, 56), Point(331, 56), Point(436, 62), Point(541, 127), Point(436, 192), Point(331, 198),
                             Point(226, 198), Point(121, 192), Point(16, 127), Point(121, 62), Point(0, 0), Point(0, 0)};
                break;
            case 9:
                positions = {Point(226, 56), Point(331, 56), Point(436, 62), Point(541, 127), Point(414, 192), Point(279, 198),
                             Point(143, 192), Point(16, 127), Point(121, 62), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 8:
                positions = {Point(279, 56), Point(414, 66), Point(525, 127), Point(414, 188), Point(279, 198), Point(143, 188),
                             Point(32, 127), Point(143, 66), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 7:
                positions = {Point(279, 56), Point(430, 66), Point(515, 162), Point(366, 196), Point(191, 196), Point(42, 162),
                             Point(127, 66), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 6:
                positions = {Point(279, 56), Point(452, 74), Point(452, 180), Point(279, 198), Point(106, 180), Point(106, 74),
                             Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 5:
                positions = {Point(279, 56), Point(484, 96), Point(396, 195), Point(161, 195), Point(73, 96),
                             Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 4:
                positions = {Point(148, 68), Point(409, 68), Point(409, 184), Point(148, 184),
                             Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 3:
                positions = {Point(279, 60), Point(430, 168), Point(127, 168),
                             Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            case 2:
                positions = {Point(144, 126), Point(413, 126),
                             Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
            default:
                positions = {Point(279, 56),
                             Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0), Point(0, 0)};
                break;
        }
        for(size_t i = 0; i < houseCircleButtons.size(); ++i) {
            const bool shown = static_cast<int>(i) < n;
            houseCircleButtons[i].setVisible(shown);
            if(!shown) continue;
            const int house = houseChoices[static_cast<int>(i)];
            const bool selected = (house == s_house);
            SDL_Texture* colored = pGFXManager->getUIGraphic(UI_Herald_Colored, house);
            SDL_Texture* grey = pGFXManager->getUIGraphic(UI_Herald_Grey, house);
            houseCircleButtons[i].setTextures(selected ? colored : grey, colored, colored);
            windowWidget.setWidgetGeometry(&houseCircleButtons[i], positions[i], Point(83, 91));
        }
        houseLeftButton.setVisible(false);
        houseRightButton.setVisible(false);
    } else {
        PictureButton* buttons[] = {&house1Button, &house2Button, &house3Button};
        const int offset = houseChoices.count == 1 ? 1 : 0;
        for(int i = 0; i < kVisibleHouseButtons; ++i) {
            const int index = currentHouseChoiceScrollPos + i - offset;
            const bool shown = index >= 0 && index < houseChoices.count;
            buttons[i]->setVisible(shown);
            if(shown) buttons[i]->setTextures(pGFXManager->getUIGraphic(UI_Herald_ColoredLarge, houseChoices[index]));
        }
        houseLeftButton.setVisible(currentHouseChoiceScrollPos > 0);
        houseRightButton.setVisible(currentHouseChoiceScrollPos + kVisibleHouseButtons < houseChoices.count);
    }
    hostCoopButton.setEnabled(houseChoices.count > 0
        && (!duneCityOnly || duneCityCampaignAllowed())
        && (!razorOnly || razorMissionsCampaignAllowed()));
}

void HouseChoiceMenu::onHouseLeft()
{
    if(currentHouseChoiceScrollPos > 0) {
        currentHouseChoiceScrollPos--;
        updateHouseChoice();
    }
}

void HouseChoiceMenu::onHouseRight()
{
    if(currentHouseChoiceScrollPos + kVisibleHouseButtons < houseChoices.count) {
        currentHouseChoiceScrollPos++;
        updateHouseChoice();
    }
}

void HouseChoiceMenu::updateModDescription() {
    const int index = modDropDown.getSelectedEntryIntData();
    if(index < 0 || index >= static_cast<int>(availableMods.size())) return;
    const auto& mod = availableMods[index];
    const std::string description = mod.description.empty()
        ? _("Use this mod's campaign content and rules.") : _(mod.description);
    modDescription.setText(description);
}

void HouseChoiceMenu::onModSelectionChanged(bool interactive) {
    if(!interactive) return;
    const int index = modDropDown.getSelectedEntryIntData();
    if(index < 0 || index >= static_cast<int>(availableMods.size())) return;
    auto& manager = ModManager::instance();
    if(availableMods[index].name != manager.getActiveModName()) {
        if(!manager.setActiveMod(availableMods[index].name)) {
            for(size_t i = 0; i < availableMods.size(); ++i)
                if(availableMods[i].name == manager.getActiveModName())
                    modDropDown.setSelectedItem(static_cast<int>(i));
            openWindow(MsgBox::create(_("Could not load that mod. The previous mod is still selected.")));
        } else {
            effectiveGameOptions = manager.loadEffectiveGameOptions(settings.gameOptions);
            s_currentGameOptions = effectiveGameOptions;
        }
    }
    if(!reworkedMapsAllowed()) s_reworkedMaps = false;
    campaignMapsDropDown.setSelectedItem(s_reworkedMaps ? 1 : 0);
    campaignMapsDropDown.setEnabled(reworkedMapsAllowed());
    populateLevels();
    refreshHouseChoices();
    updateModDescription();
    campaignSkinDropDown.setEnabled(manager.isCityModeActive());
    populateConnections();
    populateEnemies();
    onEnemyChanged(false);
    updateConnection();
}
