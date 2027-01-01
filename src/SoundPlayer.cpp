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

#include <SoundPlayer.h>
#include <FileClasses/HeadlessAssets.h>

#include <globals.h>

#include <ScreenBorder.h>
#include <Game.h>
#include <Map.h>
#include <House.h>

#include <array>

#include <misc/exceptions.h>


SoundPlayer::SoundPlayer() {
    sfxVolume = settings.audio.sfxVolume;
    if(HeadlessAssets::enabled()) {
        soundOn = false;
        return; // No mixer device/channel array exists in simulation-only mode.
    }

    Mix_Volume(-1, sfxVolume);

    Mix_ReserveChannels(24);  //Reserve a channel for voice over

    Mix_GroupChannels( 0,  1, static_cast<int>(ChannelGroup::Voice));
    Mix_GroupChannels( 2,  3, static_cast<int>(ChannelGroup::UI));
    Mix_GroupChannels( 4,  5, static_cast<int>(ChannelGroup::Credits));
    Mix_GroupChannels( 6,  8, static_cast<int>(ChannelGroup::Explosion));
    Mix_GroupChannel ( 9,     static_cast<int>(ChannelGroup::ExplosionStructure));    // one at a time, see playChunk()
    Mix_GroupChannels(11, 13, static_cast<int>(ChannelGroup::Gun));
    Mix_GroupChannels(14, 16, static_cast<int>(ChannelGroup::Rocket));
    Mix_GroupChannels(17, 18, static_cast<int>(ChannelGroup::Scream));
    Mix_GroupChannels(19, 21, static_cast<int>(ChannelGroup::Sonic));
    Mix_GroupChannels(22, 23, static_cast<int>(ChannelGroup::Other));

    soundOn = settings.audio.playSFX;
}

SoundPlayer::~SoundPlayer() = default;

void SoundPlayer::playVoice(Voice_enum id, int houseID) {
    if(soundOn) {
        if(pSFXManager->isVoiceSilent(id, houseID)) return;

        if(const Uint32 repeatTime = pSFXManager->getVoiceRepeatTime(id); repeatTime > 0 && currentGame != nullptr) {
            const Uint32 now = currentGame->getGameTime() + 1;
            if(lastSpoken[id] != 0 && now - lastSpoken[id] < repeatTime) return;
            lastSpoken[id] = now;
        }

        Mix_Chunk* tmp;

        if((tmp = pSFXManager->getVoice(id,houseID)) == nullptr) {
            THROW(std::invalid_argument, "There is no voice with ID %d!",id);
        }

        if(!pSFXManager->isModAnnouncement(id)) {
            playChunk(tmp, ChannelGroup::Voice, sfxVolume);
            return;
        }
        // The hack breaks off an announcement when the next one comes.
        if(announcementChannel != -1 && Mix_GetChunk(announcementChannel) == announcement) Mix_HaltChannel(announcementChannel);
        announcement = tmp;
        announcementChannel = playChunk(tmp, ChannelGroup::Voice, sfxVolume);
    }
}

int SoundPlayer::volumeAt(const Coord& location) const {
    if( !currentGameMap->tileExists(location)
        || (!currentGame->isObserving() && (!pLocalHouse
            || !currentGameMap->getTile(location)->isExploredByTeam(pLocalHouse->getTeamID()))) ) {
        return -1;
    }

    const Coord realCoord = location * TILESIZE + Coord(TILESIZE/2, TILESIZE/2);

    if(screenborder->isInsideScreen(realCoord, Coord(TILESIZE, TILESIZE)) ) {
        return sfxVolume;
    } else if(screenborder->isInsideScreen(realCoord, Coord(TILESIZE*16, TILESIZE*16)) ) {
        return (sfxVolume*3)/4;
    } else if(screenborder->isInsideScreen(realCoord, Coord(TILESIZE*24, TILESIZE*24)) ) {
        return sfxVolume/2;
    } else {
        return sfxVolume/4;
    }
}

void SoundPlayer::playSoundAt(Sound_enum soundID, const Coord& location)
{
    if(soundOn) {
        if(const int volume = volumeAt(location); volume >= 0) playSound(soundID, volume);
    }
}

bool SoundPlayer::playModAttackSoundAt(Uint32 itemID, const Coord& location, int bulletID) {
    if(!soundOn) return false;
    Mix_Chunk* chunk = nullptr;
    if(!pSFXManager->getAttackSound(itemID, bulletID, chunk)) return false;
    if(chunk == nullptr) return true;
    if(const int volume = volumeAt(location); volume >= 0) playChunk(chunk, ChannelGroup::Gun, volume);
    return true;
}

bool SoundPlayer::playModImpactSoundAt(Uint32 bulletID, Uint32 shooterItemID, const Coord& location) {
    if(!soundOn) return false;
    Mix_Chunk* chunk = nullptr;
    if(!pSFXManager->getImpactSound(bulletID, shooterItemID, chunk)) return false;
    if(chunk == nullptr) return true;
    if(const int volume = volumeAt(location); volume >= 0) playChunk(chunk, ChannelGroup::Explosion, volume);
    return true;
}

int SoundPlayer::playChunk(Mix_Chunk* chunk, ChannelGroup group, int volume) {
    int free = Mix_GroupAvailable(static_cast<int>(group));
    if(free == -1 && group == ChannelGroup::ExplosionStructure) {
        // On -1 the mixer takes any spare channel, and a base going down piled up six crashes. The latest one
        // takes over instead, unless the one playing is nearer and so louder.
        free = Mix_GroupOldest(static_cast<int>(group));
        if(free != -1 && Mix_Volume(free, -1) > volume) return -1;
    }
    const int channel = Mix_PlayChannel(free, chunk, 0);
    if(channel != -1) {
        Mix_Volume(channel, volume);
    }
    return channel;
}

void SoundPlayer::playSound(Mix_Chunk* sound) {
    if(soundOn) {
        int channel = Mix_PlayChannel(-1, sound, 0);
        if(channel != -1) {
            Mix_Volume(channel, sfxVolume);
        }
    }
}

void SoundPlayer::playSound(Sound_enum id) {
    playSound(id, sfxVolume);
}

void SoundPlayer::playSound(Sound_enum soundID, int volume)
{
    static constexpr std::array<ChannelGroup, NUM_SOUNDCHUNK> soundID2ChannelGroup = {
        ChannelGroup::UI,                   // Sound_PlaceStructure
        ChannelGroup::UI,                   // Sound_ButtonClick
        ChannelGroup::UI,                   // Sound_InvalidAction
        ChannelGroup::Credits,              // Sound_CreditsTick
        ChannelGroup::Credits,              // Sound_Tick
        ChannelGroup::UI,                   // Sound_RadarNoise
        ChannelGroup::Explosion,            // Sound_ExplosionGas
        ChannelGroup::Explosion,            // Sound_ExplosionTiny
        ChannelGroup::Explosion,            // Sound_ExplosionSmall
        ChannelGroup::Explosion,            // Sound_ExplosionMedium
        ChannelGroup::Explosion,            // Sound_ExplosionLarge
        ChannelGroup::ExplosionStructure,   // Sound_ExplosionStructure
        ChannelGroup::Other,                // Sound_WormAttack
        ChannelGroup::Gun,                  // Sound_Gun
        ChannelGroup::Rocket,               // Sound_Rocket
        ChannelGroup::Explosion,            // Sound_Bloom
        ChannelGroup::Scream,               // Sound_Scream1
        ChannelGroup::Scream,               // Sound_Scream2
        ChannelGroup::Scream,               // Sound_Scream3
        ChannelGroup::Scream,               // Sound_Scream4
        ChannelGroup::Scream,               // Sound_Scream5
        ChannelGroup::Scream,               // Sound_Trumpet
        ChannelGroup::Other,                // Sound_Drop
        ChannelGroup::Scream,               // Sound_Squashed
        ChannelGroup::Gun,                  // Sound_MachineGun
        ChannelGroup::Sonic,                // Sound_Sonic
        ChannelGroup::Rocket,               // Sound_RocketSmall
        ChannelGroup::Credits,              // Sound_CityTaxCollected
        ChannelGroup::UI,                   // Sound_CityBudgetLow
        ChannelGroup::UI,                   // Sound_CityZoneBuilt
        ChannelGroup::UI,                   // Sound_CityPowerShortage
        ChannelGroup::Other,                // Sound_CityDisasterWarning
        ChannelGroup::Credits,              // Sound_CityMilestone
        ChannelGroup::Credits,              // Sound_CreditsDown
    };

    if(soundOn) {
        Mix_Chunk* sound;

        if((sound = pSFXManager->getSound(soundID)) == nullptr) {
            if(pSFXManager->isSoundSilent(soundID)) return;
            THROW(std::invalid_argument, "There is no sound with ID %d!", soundID);
        }

        playChunk(sound, soundID2ChannelGroup[soundID], volume);
    }
}
