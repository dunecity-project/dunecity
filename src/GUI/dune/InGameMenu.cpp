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

#include <GUI/dune/InGameMenu.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/FontManager.h>
#include <FileClasses/TextManager.h>
#include <misc/fnkdat.h>
#include <Game.h>
#include <main.h>
#include <GameInitSettings.h>
#include <Network/NetworkManager.h>

#include <GUI/MsgBox.h>
#include <GUI/QstBox.h>
#include <GUI/dune/JoinRequestsWindow.h>
#include <GUI/dune/InGameSettingsMenu.h>
#include <GUI/dune/LoadSaveWindow.h>
#include <GUI/dune/SaveMapWindow.h>
#include <INIMap/MatchMapExport.h>
#include <misc/MenuPalette.h>
#include <GUI/dune/RestartDifficultyWindow.h>
#include <players/AgentSeat.h>
#include <players/EnemyDifficultyPolicy.h>


Point InGameMenuButton::getMinimumSize() const {
    return Point(GUIStyle::getInstance().getTextWidth(getText(),20)+32,40);
}

static std::string quitQuestion() {
    return AgentSeat::matchWatched()
        ? _("Stop the test? This game starts from the beginning when you continue the test.")
        : _("Do you really want to quit this game?");
}

InGameMenu::InGameMenu(bool bMultiplayer, int color)
 : Window(0,0,0,0), bMultiplayer(bMultiplayer), color(color) {
    // A watched Dune Bench match is the AI's: the watcher may leave it, never save, load or restart it.
    const bool bench = AgentSeat::matchWatched();
    const bool canSkip = !bench && currentGame->canSkipMission();
    const bool canJoin=pNetworkManager && pNetworkManager->isServer() && pNetworkManager->getDirectTransport() && pNetworkManager->getDirectTransport()->allowsLateJoin();
    const bool canRequest=currentGame->isSpectating() && pNetworkManager && pNetworkManager->getDirectTransport();
    const bool canSaveMap=!bench && MatchMapExport::available(*currentGame);
    // Restart against enemies on a difficulty the player picks (EnemyDifficultyPolicy.h).
    const bool canDifficulty = !bench && !bMultiplayer && !EnemyDifficultyPolicy::current(
        currentGame->getGameInitSettings().getHouseInfoList(), isCampaignGameType(currentGame->gameType)).empty();
    const int buttons = bench ? 3 : 3 + (canJoin ? 1 : 0) + (canRequest ? 1 : 0) + (bMultiplayer ? 2 : 3)
        + (canSkip ? 1 : 0) + (canSaveMap ? 1 : 0) + (canDifficulty ? 1 : 0);
    const int width = std::min(440,getRendererWidth()-32);
    const int height = 92 + buttons*40 + (buttons-1)*6;
    auto background = GUIStyle::getInstance().createBackground(width, height);
    setBackground(std::move(background));
    setCurrentPosition((getRendererWidth()-width)/2,(getRendererHeight()-height)/2,width,height);
    setWindowWidget(&mainHBox);
    mainHBox.addWidget(HSpacer::create(24));
    mainHBox.addWidget(&mainVBox);
    mainHBox.addWidget(HSpacer::create(24));
    mainVBox.addWidget(VSpacer::create(12));
    title.setText("Dune City");
    title.setTextFontSize(24);
    title.setTextColor(MenuTheme::text,COLOR_TRANSPARENT);
    title.setAlignment(static_cast<Alignment_Enum>(Alignment_HCenter | Alignment_VCenter));
    mainVBox.addWidget(&title,32);
    onlineNotice.setTextColor(MenuTheme::muted,COLOR_TRANSPARENT);
    onlineNotice.setTextFontSize(14);
    onlineNotice.setAlignment(static_cast<Alignment_Enum>(Alignment_HCenter | Alignment_VCenter));
    mainVBox.addWidget(&onlineNotice,20);
    mainVBox.addWidget(VSpacer::create(12));

    auto addButton=[&](InGameMenuButton& button,const std::string& text,auto callback) {
        button.setText(text);
        button.setOnClick(callback);
        mainVBox.addWidget(&button,40);
    };
    auto gap=[&]() { mainVBox.addWidget(VSpacer::create(6)); };
    addButton(resumeButton,bMultiplayer ? _("Back to Game") : _("Resume Game"),std::bind(&InGameMenu::onResume,this));
    if(canJoin) {
        gap(); addButton(joinRequestsButton,_("Join requests (")+std::to_string(pNetworkManager->getDirectTransport()->joinRequests().size())+")",[this](){openWindow(JoinRequestsWindow::create());});
    }
    if(canRequest) {
        auto* direct=pNetworkManager->getDirectTransport();
        const bool pending=direct->playRequestState()=="pending";
        gap(); addButton(requestPlayButton,pending ? _("Cancel request to play") : _("Request to play"),[this,pending]() {
            auto* direct=pNetworkManager->getDirectTransport();
            if(direct->requestToPlay(pending)) currentGame->resumeGame();
        });
    }
    if(canSkip) {
        gap();addButton(skipMissionButton,_("Skip level..."),std::bind(&InGameMenu::onSkipMission,this));
    }
    if(!bench) {
        gap();addButton(saveGameButton,_("Save Game"),std::bind(&InGameMenu::onSave,this));
    }
    saveMapButton.setVisible(canSaveMap);saveMapButton.setEnabled(canSaveMap);
    if(canSaveMap) {
        gap();addButton(saveMapButton,_("Save as Map"),std::bind(&InGameMenu::onSaveMap,this));
    }
    const bool canLoad = !bench && !bMultiplayer;
    loadGameButton.setVisible(canLoad);loadGameButton.setEnabled(canLoad);

    restartGameButton.setVisible(canLoad);restartGameButton.setEnabled(canLoad);
    if(canLoad) {
        gap();addButton(loadGameButton,_("Load Game"),std::bind(&InGameMenu::onLoad,this));
        gap();addButton(restartGameButton,_("Restart Game"),std::bind(&InGameMenu::onRestart,this));
    }
    restartDifficultyButton.setVisible(canDifficulty);restartDifficultyButton.setEnabled(canDifficulty);
    if(canDifficulty) {
        gap();addButton(restartDifficultyButton,_("Restart on New Difficulty"),std::bind(&InGameMenu::onRestartDifficulty,this));
    }
    gap();addButton(gameSettingsButton,_("Game Settings"),std::bind(&InGameMenu::onSettings,this));
    if (bMultiplayer) {
        gap();addButton(pauseGameButton,_("Pause match"),[]() {
            currentGame->toggleMatchPause();
            currentGame->resumeGame(); // Close the menu after the explicit control action.
        });
    }
    gap();addButton(quitButton,bench ? _("Stop the test") : _("Quit to Menu"),std::bind(&InGameMenu::onQuit,this));
    mainVBox.addWidget(VSpacer::create(16));
    updateMatchControls();
}

void InGameMenu::updateMatchControls() {
    // The host's own menu requests a shared pause on the way in, and any peer can
    // pause or resume while this menu is open, so both the notice and the button
    // follow the live match state instead of the state at construction time.
    const bool paused = currentGame->isGamePaused();
    const bool pending = currentGame->isPauseRequestPending();
    const std::string notice = paused ? _("Game paused")
        : !pNetworkManager ? _("Game menu")
        : pending ? _("Pausing...") : _("Online game continues");
    if(onlineNotice.getText()!=notice) onlineNotice.setText(notice);
    if(!bMultiplayer) return;
    const std::string pauseText = paused ? _("Resume match")
        : pending ? _("Pausing...") : _("Pause match");
    if(pauseGameButton.getText()!=pauseText) pauseGameButton.setText(pauseText);
    pauseGameButton.setEnabled(currentGame->canToggleMatchPause() && (paused || !pending));
}

void InGameMenu::draw(Point position) {
    updateMatchControls();
    Window::draw(position);
}

InGameMenu::~InGameMenu()
{
    ;
}

bool InGameMenu::handleKeyPress(SDL_KeyboardEvent& key) {
    switch( key.keysym.sym ) {
        case SDLK_ESCAPE:
        {
            currentGame->resumeGame();
        } break;

        case SDLK_RETURN:
            if(SDL_GetModState() & KMOD_ALT) {
                toogleFullscreen();
            }
            break;

        case SDLK_TAB:
            if(SDL_GetModState() & KMOD_ALT) {
                SDL_MinimizeWindow(window);
            }
            break;

        default:
            break;
    }

    return Window::handleKeyPress(key);
}

void InGameMenu::onChildWindowClose(Window* pChildWindow) {
    if(auto* difficulty = dynamic_cast<RestartDifficultyWindow*>(pChildWindow)) {
        // Restart against the chosen enemies; later campaign missions keep them.
        if(!difficulty->getChosenClass().empty()) {
            currentGame->setNextGameInitSettings(EnemyDifficultyPolicy::withEnemies(
                currentGame->getGameInitSettings(), difficulty->getChosenClass(), isCampaignGameType(currentGame->gameType)));
            currentGame->resumeGame();
            currentGame->quitGame();
        }
        return;
    }
    LoadSaveWindow* pLoadSaveWindow = dynamic_cast<LoadSaveWindow*>(pChildWindow);
    if(pLoadSaveWindow != nullptr) {
        std::string FileName = pLoadSaveWindow->getFilename();
        bool bSave = pLoadSaveWindow->isSaveWindow();

        if(FileName != "") {
            if(bSave == false) {
                // load window
                try {
                    currentGame->setNextGameInitSettings(GameInitSettings(FileName));
                } catch (std::exception& e) {
                    // most probably the savegame file is not valid or from a different dune legacy version
                    openWindow(MsgBox::create(e.what()));
                }

                currentGame->resumeGame();
                currentGame->quitGame();

            } else {
                // save window
                currentGame->saveGame(FileName);

                currentGame->resumeGame();
            }
        }
    } else {
        QstBox* pQstBox = dynamic_cast<QstBox*>(pChildWindow);
        if(pQstBox != nullptr) {
            if(pQstBox->getPressedButtonID() == QSTBOX_BUTTON1) {
                if(pQstBox->getText() == quitQuestion()) {
                    // quit
                    currentGame->quitGame();
                } else if (pQstBox->getText()==_("Skip this level and continue to the next one?")) {
                    currentGame->confirmSkipMission();
                    currentGame->resumeGame();
                } else {
                    // restart
                    // set new current init settings as init info for next game
                    currentGame->setNextGameInitSettings(currentGame->getGameInitSettings());

                    // quit current game
                    currentGame->resumeGame();
                    currentGame->quitGame();
                }
            }
        }
    }
}

void InGameMenu::onResume()
{
    currentGame->resumeGame();
}

void InGameMenu::onSettings()
{
    openWindow(InGameSettingsMenu::create());
}

void InGameMenu::onSave()
{
    char tmp[FILENAME_MAX];
    fnkdat(bMultiplayer ? "mpsave/" : "save/", tmp, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT);
    std::string savepath(tmp);
    openWindow(LoadSaveWindow::create(true, _("Save Game"), savepath, "dls", "", color));
}

void InGameMenu::onSaveMap() {
    if(MatchMapExport::available(*currentGame))
        openWindow(SaveMapWindow::create(*currentGame, color));
}

void InGameMenu::onLoad()
{
    char tmp[FILENAME_MAX];
    fnkdat("save/", tmp, FILENAME_MAX, FNKDAT_USER | FNKDAT_CREAT);
    std::string savepath(tmp);
    openWindow(LoadSaveWindow::create(false, _("Load Game"), savepath, "dls", "", color));
}

void InGameMenu::onRestart()
{
    QstBox* pQstBox = QstBox::create(   _("Do you really want to restart this game?"),
                                        _("Yes"),
                                        _("No"),
                                        QSTBOX_BUTTON2);

    pQstBox->setTextColor(color);

    openWindow(pQstBox);
}

void InGameMenu::onRestartDifficulty()
{
    const bool campaign = isCampaignGameType(currentGame->gameType);
    const std::string current = EnemyDifficultyPolicy::current(currentGame->getGameInitSettings().getHouseInfoList(), campaign);
    if(current.empty()) return;
    openWindow(RestartDifficultyWindow::create(EnemyDifficultyPolicy::choices(campaign), current, color));
}

void InGameMenu::onQuit()
{
    QstBox* pQstBox = QstBox::create(   quitQuestion(),
                                        _("Yes"),
                                        _("No"),
                                        QSTBOX_BUTTON2);

    pQstBox->setTextColor(color);

    openWindow(pQstBox);
}

void InGameMenu::onSkipMission() {
    if(!currentGame->canSkipMission())return;
    auto* confirmation=QstBox::create(_("Skip this level and continue to the next one?"),
        _("Skip level"),_("Cancel"),QSTBOX_BUTTON2);
    confirmation->setTextColor(color);
    openWindow(confirmation);
}
