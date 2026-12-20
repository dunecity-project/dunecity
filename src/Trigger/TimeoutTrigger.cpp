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

#include <Trigger/TimeoutTrigger.h>

#include <globals.h>
#include <Game.h>
#include <House.h>
#include <SoundPlayer.h>
#include <dunecity/CitySimulation.h>

TimeoutTrigger::TimeoutTrigger(Uint32 triggerCycleNumber) : Trigger(triggerCycleNumber)
{
}

TimeoutTrigger::TimeoutTrigger(InputStream& stream) : Trigger(stream)
{
}

TimeoutTrigger::~TimeoutTrigger() = default;

void TimeoutTrigger::save(OutputStream& stream) const
{
    Trigger::save(stream);
}

void TimeoutTrigger::trigger()
{
    if(currentGame->watchesWithoutSide()) {
        // Nothing here has a side the time limit could favour: the match ends, won only by a
        // team that is already alone on the map (a time-out is otherwise a draw).
        currentGame->setWatchedGameOver(currentGame->soleSurvivingTeam(), true);
        return;
    }
    if(currentGame->getGameInitSettings().isDuneCityCampaign() && pLocalHouse) {
        // DuneCity campaign: at the time limit the team of the most populous surviving house wins.
        const auto* city = currentGame->getCitySimulation();
        int bestPop = -1, bestTeam = 0;
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const House* house = currentGame->getHouse(h);
            if(!house || !house->isAlive() || house->getTeamID() == 0) continue;
            const int pop = city && city->isInitialized() ? city->getHouseState(h).getTotalPop() : 0;
            if(pop > bestPop || (pop == bestPop && house->getTeamID() == pLocalHouse->getTeamID())) {
                bestPop = pop;
                bestTeam = house->getTeamID();
            }
        }
        SDL_Log("DUNECITY_TIMEOUT: winning_team=%d population=%d", bestTeam, bestPop);
        if(bestTeam == pLocalHouse->getTeamID()) {
            currentGame->setGameWon();
            soundPlayer->playVoice(YourMissionIsComplete, pLocalHouse->getHouseID());
        } else {
            currentGame->setGameLost();
            soundPlayer->playVoice(YouHaveFailedYourMission, pLocalHouse->getHouseID());
        }
        return;
    }
    if((currentGame->loseFlags & WINLOSEFLAGS_TIMEOUT) != 0) {
        // player has won
        currentGame->setGameWon();
        if(pLocalHouse) soundPlayer->playVoice(YourMissionIsComplete, pLocalHouse->getHouseID());
    } else {
        // ai has won
        currentGame->setGameLost();
        if(pLocalHouse) soundPlayer->playVoice(YouHaveFailedYourMission, pLocalHouse->getHouseID());
    }
}
