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

#include <Menu/BriefingMenu.h>
#include <misc/DuneCityCampaign.h>
#include <misc/RazorMissionsCampaign.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/INIFile.h>

#include <globals.h>

#include <mmath.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/music/MusicPlayer.h>
#include <misc/draw_util.h>
#include <misc/format.h>
#include <mod/ModManager.h>


BriefingMenu::BriefingMenu(int newHouse,int mission,int type,const std::string& scenarioFilename) : MentatMenu(newHouse) {
    this->mission = mission;
    this->type = type;

    Animation* anim = nullptr;

    SDL_Texture* pMentatProcceed = pGFXManager->getUIGraphic(UI_MentatProcced);
    SDL_Texture* pMentatProcceedPressed = pGFXManager->getUIGraphic(UI_MentatProcced_Pressed);
    proccedButton.setTextures(pMentatProcceed, pMentatProcceedPressed);
    proccedButton.setEnabled(false);
    proccedButton.setVisible(false);
    proccedButton.setOnClick(std::bind(&BriefingMenu::onProcced, this));
    windowWidget.addWidget(&proccedButton, Point(350,340), getTextureSize(pMentatProcceed));

    SDL_Texture* pMentatRepeat = pGFXManager->getUIGraphic(UI_MentatRepeat);
    SDL_Texture* pMentatRepeatPressed = pGFXManager->getUIGraphic(UI_MentatRepeat_Pressed);
    repeatButton.setTextures(pMentatRepeat, pMentatRepeatPressed);
    repeatButton.setEnabled(false);
    repeatButton.setVisible(false);
    repeatButton.setOnClick(std::bind(&BriefingMenu::onRepeat, this));
    windowWidget.addWidget(&repeatButton,Point(500,340), getTextureSize(pMentatRepeat));

    int missionnumber;
    if(mission != 22) {
        missionnumber = ((mission+1)/3)+1;
    } else {
        missionnumber = 9;
    }

    switch(type) {
        case DEBRIEFING_WIN: {
            anim = pGFXManager->getAnimation(getRandomBool() ? Anim_Win1 : Anim_Win2);
            text = pTextManager->getBriefingText(missionnumber,MISSION_WIN,house);
        } break;
        case DEBRIEFING_LOST: {
            anim = pGFXManager->getAnimation(getRandomBool() ? Anim_Lose1 : Anim_Lose2);
            text = pTextManager->getBriefingText(missionnumber,MISSION_LOSE,house);
        } break;
        default:
        case BRIEFING: {
            anim = pGFXManager->getAnimation(getMissionSpecificAnim(missionnumber));
            text = pTextManager->getBriefingText(missionnumber,MISSION_DESCRIPTION,house);
        } break;
    }


    const auto* map = DuneCityCampaign::mapFor(scenarioFilename);
    const bool isRazor = !map && RazorMissionsCampaign::isCampaignFilename(scenarioFilename);
    if(map && map->title) {
        missionName = map->title;
        if(type == DEBRIEFING_WIN) text = fmt::sprintf(_("%s is under Atreides control."), missionName);
        else if(type == DEBRIEFING_LOST) text = fmt::sprintf(_("House Atreides has lost %s."), missionName);
        else text = _(map->briefing);
    } else if(map || isRazor) {
        try {
            auto file = pFileManager->openCampaignFile(scenarioFilename);
            INIFile ini(file.get());
            const char* key = type == DEBRIEFING_WIN ? "Win" : type == DEBRIEFING_LOST ? "Lose" : "Text";
            const std::string authored = pTextManager->getMapText(ini, "BRIEFING", key);
            if(!authored.empty()) text = authored;
            missionName = pTextManager->getMapText(ini, "BRIEFING", "Name");
            if(isRazor) briefingGoals = MissionObjectivePolicy::briefingFromINI(ini, {});
        } catch(const std::exception& e) {
            SDL_Log("BriefingMenu: no briefing for '%s': %s", scenarioFilename.c_str(), e.what());
        }
    }

    setText(text);
    animation.setAnimation(anim);
    windowWidget.addWidget(&animation,Point(256,96),animation.getMinimumSize());
}

BriefingMenu::~BriefingMenu() = default;

void BriefingMenu::setObjectives(const MissionObjectivePolicy::Briefing& briefing) {
    if(type != BRIEFING) return;
    const auto& goals = briefingGoals.authored.empty() ? briefing : briefingGoals;
    std::string overview = missionName.empty() ? fmt::sprintf(_("Mission %d"), mission)
                                               : fmt::sprintf(_("Mission %d: %s"), mission, missionName);
    for(const std::string& line : MissionObjectivePolicy::briefingLines(goals)) overview += "\n" + line;
    setFinalText(overview);
}

void BriefingMenu::onMentatTextFinished() {
    proccedButton.setEnabled(true);
    proccedButton.setVisible(true);
    repeatButton.setEnabled(true);
    repeatButton.setVisible(true);
}

int BriefingMenu::showMenu()
{
    // One column for each house that has music of its own: Harkonnen, Atreides, Ordos, Fremen, Sardaukar.
    static constexpr MUSICTYPE briefing[] = { MUSIC_BRIEFING_H, MUSIC_BRIEFING_A, MUSIC_BRIEFING_O, MUSIC_BRIEFING_F, MUSIC_BRIEFING_S };
    static constexpr MUSICTYPE win[] = { MUSIC_WIN_H, MUSIC_WIN_A, MUSIC_WIN_O, MUSIC_WIN_F, MUSIC_WIN_S };
    static constexpr MUSICTYPE lose[] = { MUSIC_LOSE_H, MUSIC_LOSE_A, MUSIC_LOSE_O, MUSIC_LOSE_F, MUSIC_LOSE_S };
    const MUSICTYPE* songs = type == DEBRIEFING_WIN ? win : type == DEBRIEFING_LOST ? lose : briefing;

    const auto contentHouse = getHouseFallbackHouse(static_cast<HOUSETYPE>(house));
    if(contentHouse == HOUSE_FREMEN && musicPlayer->hasMusic(songs[3])) {
        musicPlayer->changeMusic(songs[3]);
    } else if(contentHouse == HOUSE_SARDAUKAR && musicPlayer->hasMusic(songs[4])) {
        musicPlayer->changeMusic(songs[4]);
    } else {
        switch(contentHouse) {
            case HOUSE_HARKONNEN:
            case HOUSE_SARDAUKAR:
            case HOUSE_NEUTRAL: {
                musicPlayer->changeMusic(songs[0]);
            } break;

            case HOUSE_ATREIDES:
            case HOUSE_FREMEN:
            case HOUSE_REBELS: {
                musicPlayer->changeMusic(songs[1]);
            } break;

            case HOUSE_ORDOS:
            case HOUSE_MERCENARY: {
                musicPlayer->changeMusic(songs[2]);
            } break;

            default: {
            } break;
        }
    }

    return MentatMenu::showMenu();
}

void BriefingMenu::onRepeat() {
    setText(text);

    proccedButton.setEnabled(false);
    proccedButton.setVisible(false);
    repeatButton.setEnabled(false);
    repeatButton.setVisible(false);
}

void BriefingMenu::onProcced() {
    quit();
}
