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

#include <GUI/dune/InGameSettingsMenu.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/music/AlternativeMusicPlayer.h>
#include <Game.h>
#include <main.h>
#include <House.h>
#include <SoundPlayer.h>
#include <ScreenBorder.h>

#include <GUI/Spacer.h>
#include <misc/MenuPalette.h>
#include <misc/WebRuntime.h>


InGameSettingsMenu::InGameSettingsMenu() : Window(0,0,0,0) {
    const int width=440,height=480;
    setCurrentPosition((getRendererWidth()-width)/2,(getRendererHeight()-height)/2,width,height);
    setWindowWidget(&windowWidget);
    title.setText(_("Game settings"));title.setTextFontSize(24);title.setAlignment(Alignment_HCenter);
    title.setTextColor(MenuTheme::text,COLOR_TRANSPARENT);
    windowWidget.addWidget(&title,Point(20,12),Point(400,36));
    auto addRow=[&](Label& label,TextButton& minus,ProgressBar& bar,TextButton& plus,
                   const char* text,int y,auto decrease,auto increase) {
        label.setText(_(text));label.setTextFontSize(18);label.setAlignment(Alignment_Left);
        windowWidget.addWidget(&label,Point(24,y),Point(392,24));
        minus.setText("-");minus.setOnClick(decrease);
        windowWidget.addWidget(&minus,Point(24,y+28),Point(36,32));
        plus.setText("+");plus.setOnClick(increase);
        windowWidget.addWidget(&plus,Point(380,y+28),Point(36,32));
        bar.setColor(MenuTheme::accent);
        windowWidget.addWidget(&bar,Point(72,y+36),Point(296,16));
    };
    addRow(gameSpeedLabel,gameSpeedMinus,gameSpeedBar,gameSpeedPlus,N_("Game speed"),52,
        std::bind(&InGameSettingsMenu::onGameSpeedMinus,this),std::bind(&InGameSettingsMenu::onGameSpeedPlus,this));
    addRow(volumeLabel,volumeMinus,volumeBar,volumePlus,N_("Sound volume"),118,
        std::bind(&InGameSettingsMenu::onVolumeMinus,this),std::bind(&InGameSettingsMenu::onVolumePlus,this));
    addRow(scrollSpeedLabel,scrollSpeedMinus,scrollSpeedBar,scrollSpeedPlus,N_("Scroll speed"),184,
        std::bind(&InGameSettingsMenu::onScrollSpeedMinus,this),std::bind(&InGameSettingsMenu::onScrollSpeedPlus,this));

    musicLabel.setText(_("Music"));musicLabel.setTextFontSize(18);musicLabel.setAlignment(Alignment_Left);
    windowWidget.addWidget(&musicLabel,Point(24,252),Point(392,24));
    musicButton.setOnClick([this] { setMusic(!musicPlayer->isMusicOn(), selectedSoundtrackId(), settings.audio.cdSoundtrack); });
    windowWidget.addWidget(&musicButton,Point(24,280),Point(190,32));
    nextTrackButton.setText(_("Next track"));
    nextTrackButton.setOnClick([this] { onNextTrack(); });
    windowWidget.addWidget(&nextTrackButton,Point(226,280),Point(190,32));

    soundtrackLabel.setText(_("Soundtrack"));soundtrackLabel.setTextFontSize(16);
    soundtrackLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
    windowWidget.addWidget(&soundtrackLabel,Point(24,320),Point(116,26));
    soundtrackChoices = availableSoundtracks();
    for(std::size_t i = 0; i < soundtrackChoices.size(); ++i) {
        soundtrackDropDownBox.addEntry(soundtrackChoices[i].label, static_cast<int>(i));
    }
    soundtrackDropDownBox.setNumVisibleEntries(static_cast<int>(std::min<std::size_t>(soundtrackChoices.size(), 7)));
    soundtrackDropDownBox.setOnSelectionChange([this](bool bInteractive) {
        if(bInteractive) setMusic(musicPlayer->isMusicOn(), selectedSoundtrackId(), false);
    });
    windowWidget.addWidget(&soundtrackDropDownBox,Point(146,320),Point(270,26));

    playCreditsSFXCheckbox.setText(_("Credits sound"));
    playCreditsSFXCheckbox.setChecked(settings.audio.playCreditsSFX);
    windowWidget.addWidget(&playCreditsSFXCheckbox,Point(24,354),Point(392,26));
    showObjectives = settings.general.showObjectives;
    objectivesButton.setText(showObjectives ? _("Objectives: shown") : _("Objectives: hidden"));
    objectivesButton.setOnClick([this] {
        showObjectives = !showObjectives;
        objectivesButton.setText(showObjectives ? _("Objectives: shown") : _("Objectives: hidden"));
    });
    windowWidget.addWidget(&objectivesButton,Point(24,386),Point(190,32));
    showGraphicsButton = settings.general.showGraphicsButton;
    graphicsButtonToggle.setText(showGraphicsButton ? _("Graphics button: shown") : _("Graphics button: hidden"));
    graphicsButtonToggle.setOnClick([this] {
        showGraphicsButton = !showGraphicsButton;
        graphicsButtonToggle.setText(showGraphicsButton ? _("Graphics button: shown") : _("Graphics button: hidden"));
    });
    windowWidget.addWidget(&graphicsButtonToggle,Point(226,386),Point(190,32));
    okButton.setText(_("Apply"));okButton.setOnClick(std::bind(&InGameSettingsMenu::onOK,this));
    cancelButton.setText(_("Cancel"));cancelButton.setOnClick(std::bind(&InGameSettingsMenu::onCancel,this));
    windowWidget.addWidget(&okButton,Point(24,428),Point(190,36));
    windowWidget.addWidget(&cancelButton,Point(226,428),Point(190,36));

    init();
}

InGameSettingsMenu::~InGameSettingsMenu() = default;

void InGameSettingsMenu::init() {
    newGamespeed = currentGame->getGameSpeed();
    const bool mayChangeSpeed=currentGame->canChangeGameSettings();
    gameSpeedMinus.setEnabled(mayChangeSpeed);gameSpeedPlus.setEnabled(mayChangeSpeed);
    gameSpeedLabel.setText(mayChangeSpeed || !pNetworkManager ? _("Game speed") : _("Game speed (host only)"));
    gameSpeedBar.setProgress(100.0 - ((newGamespeed-GAMESPEED_MIN)*100.0)/(GAMESPEED_MAX - GAMESPEED_MIN));

    previousVolume = volume = soundPlayer->getSfxVolume();
    volumeBar.setProgress((100.0*volume)/MIX_MAX_VOLUME);

    previousMusic = musicPlayer->isMusicOn(); // F11 switches it without changing the setting
    previousPlayMusic = settings.audio.playMusic;
    previousSoundtrack = settings.audio.soundtrack;
    previousCdSoundtrack = settings.audio.cdSoundtrack;

    std::string initialSelection = settings.audio.soundtrack;
    if(initialSelection.empty() && settings.audio.cdSoundtrack
       && !FileManager::getActiveModDataDirectory("music_cd").empty()) {
        initialSelection = "razor_cd";
    }
    int selectedIndex = 0;
    for(std::size_t i = 0; i < soundtrackChoices.size(); ++i) {
        if(soundtrackChoices[i].id == initialSelection) {
            selectedIndex = static_cast<int>(i);
            break;
        }
    }
    soundtrackDropDownBox.setSelectedItem(selectedIndex);
    updateMusicControls();

    scrollSpeed = settings.general.scrollSpeed;
    scrollSpeedBar.setProgress(scrollSpeed);
}

std::string InGameSettingsMenu::selectedSoundtrackId() const {
    const int index = soundtrackDropDownBox.getSelectedEntryIntData();
    if(index >= 0 && index < static_cast<int>(soundtrackChoices.size())) {
        return soundtrackChoices[index].id;
    }
    return "";
}

void InGameSettingsMenu::updateMusicControls() {
    const bool on = musicPlayer->isMusicOn();
    musicButton.setText(on ? _("Music on") : _("Music off"));
    nextTrackButton.setEnabled(on);
}

void InGameSettingsMenu::setMusic(bool on, const std::string& soundtrack, bool cdSoundtrack) {
    settings.audio.playMusic = on;
    settings.audio.soundtrack = soundtrack;
    settings.audio.cdSoundtrack = cdSoundtrack;
    updateMusicPlayerForActiveMod(); // switches player if the soundtrack changed, preserving volume and occasion
    musicPlayer->setMusicVolume(volume);
    if(musicPlayer->isMusicOn() != on) {
        musicPlayer->setMusic(on, MUSIC_PEACE);
    } else if(on && !musicPlayer->isMusicPlaying()) {
        musicPlayer->changeMusic(MUSIC_PEACE);
    }
    updateMusicControls();
}

void InGameSettingsMenu::onNextTrack() {
    if(musicPlayer->isMusicOn()) {
        musicPlayer->nextTrack();
    }
}

bool InGameSettingsMenu::handleKeyPress(SDL_KeyboardEvent& key) {
    switch( key.keysym.sym ) {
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

void InGameSettingsMenu::onCancel() {
    if(musicPlayer->isMusicOn() != previousMusic
       || settings.audio.soundtrack != previousSoundtrack
       || settings.audio.cdSoundtrack != previousCdSoundtrack) {
        setMusic(previousMusic, previousSoundtrack, previousCdSoundtrack);
    }
    settings.audio.playMusic = previousPlayMusic;
    soundPlayer->setSfxVolume(previousVolume);
    musicPlayer->setMusicVolume(previousVolume);

    Window* pParentWindow = dynamic_cast<Window*>(getParent());
    if(pParentWindow != nullptr) {
        pParentWindow->closeChildWindow();
    }
}

void InGameSettingsMenu::onOK() {
    settings.general.scrollSpeed = scrollSpeed;
    settings.general.showObjectives = showObjectives;
    settings.general.showGraphicsButton = showGraphicsButton;
    settings.audio.sfxVolume = soundPlayer->getSfxVolume();
    settings.audio.musicVolume = musicPlayer->getMusicVolume();
    settings.audio.playCreditsSFX = playCreditsSFXCheckbox.isChecked();
    settings.audio.playMusic = musicPlayer->isMusicOn();
    if (currentGame->canChangeGameSettings() && newGamespeed != currentGame->getGameSpeed())
        currentGame->requestGameSpeed(newGamespeed);

    INIFile myINIFile(getConfigFilepath());
    myINIFile.setIntValue("General","Scroll Speed", settings.general.scrollSpeed);
    myINIFile.setBoolValue("General","Show Objectives", settings.general.showObjectives);
    myINIFile.setBoolValue("General","Show Graphics Button", settings.general.showGraphicsButton);
    myINIFile.setIntValue("Audio","Music Volume", settings.audio.musicVolume);
    myINIFile.setIntValue("Audio","SFX Volume", settings.audio.sfxVolume);
    myINIFile.setBoolValue("Audio","Play Credits SFX", settings.audio.playCreditsSFX);
    myINIFile.setBoolValue("Audio","Play Music", settings.audio.playMusic);
    myINIFile.setStringValue("Audio","Soundtrack", settings.audio.soundtrack);
    myINIFile.setBoolValue("Audio","CD Soundtrack", settings.audio.cdSoundtrack);
    myINIFile.saveChangesTo(getConfigFilepath());
    WebRuntime::syncPersistentFiles();

    Window* pParentWindow = dynamic_cast<Window*>(getParent());
    if(pParentWindow != nullptr) {
        pParentWindow->closeChildWindow();
    }
}

void InGameSettingsMenu::onGameSpeedPlus() {
    if (!currentGame->canChangeGameSettings()) return;
    if(newGamespeed > GAMESPEED_MIN)
        newGamespeed -= 1;

    gameSpeedBar.setProgress(100 - ((newGamespeed-GAMESPEED_MIN)*100)/(GAMESPEED_MAX - GAMESPEED_MIN));
}

void InGameSettingsMenu::onGameSpeedMinus() {
    if (!currentGame->canChangeGameSettings()) return;
    if(newGamespeed < GAMESPEED_MAX)
        newGamespeed += 1;

    gameSpeedBar.setProgress(100 - ((newGamespeed-GAMESPEED_MIN)*100)/(GAMESPEED_MAX - GAMESPEED_MIN));
}

void InGameSettingsMenu::onVolumePlus() {
    if(volume <= MIX_MAX_VOLUME - 4) {
        volume += 4;
        volumeBar.setProgress((100*volume)/MIX_MAX_VOLUME);
        soundPlayer->setSfxVolume(volume);
        musicPlayer->setMusicVolume(volume);
    }
}

void InGameSettingsMenu::onVolumeMinus() {
    if(volume >= 4) {
        volume -= 4;
        volumeBar.setProgress((100*volume)/MIX_MAX_VOLUME);
        soundPlayer->setSfxVolume(volume);
        musicPlayer->setMusicVolume(volume);
    }
}

void InGameSettingsMenu::onScrollSpeedPlus() {
    scrollSpeed = std::min(scrollSpeed+4, 100);
    scrollSpeedBar.setProgress(scrollSpeed);
}

void InGameSettingsMenu::onScrollSpeedMinus() {
    scrollSpeed = std::max(scrollSpeed-4, 1);
    scrollSpeedBar.setProgress(scrollSpeed);
}
