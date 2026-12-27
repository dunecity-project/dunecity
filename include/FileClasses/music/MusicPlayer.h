#ifndef MUSICPLAYER_H
#define MUSICPLAYER_H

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


#include <Definitions.h>

#include <SDL_mixer.h>

#include <string>

//! \enum MUSICTYPE
/*! Types of music available in the game*/
typedef enum {  MUSIC_ATTACK = 0,   /*!< Played when at least one of player's units was hit. */
                MUSIC_PEACE,        /*!< Played most of the time when the enemy is not attacking. */
                MUSIC_INTRO,        /*!< Background music for intro. */
                MUSIC_MENU,         /*!< The menu background music. */
                MUSIC_BRIEFING_H,   /*!< Harkonnen briefing background music. */
                MUSIC_BRIEFING_A,   /*!< Atreides briefing background music. */
                MUSIC_BRIEFING_O,   /*!< Ordos briefing background music. */
                MUSIC_WIN_H,        /*!< Harkonnen victory screen background music.. */
                MUSIC_WIN_A,        /*!< Atreides victory screen background music.. */
                MUSIC_WIN_O,        /*!< Ordos victory screen background music.. */
                MUSIC_LOSE_H,       /*!< Harkonnen failure screen background music.. */
                MUSIC_LOSE_A,       /*!< Atreides failure screen background music.. */
                MUSIC_LOSE_O,       /*!< Ordos failure screen background music.. */
                MUSIC_GAMESTAT,     /*!< Game statistics background music. */
                MUSIC_MAPCHOICE,    /*!< The map choice background music. */
                MUSIC_MEANWHILE,    /*!< Meanwhile cutscene background music. */
                MUSIC_FINALE_H,     /*!< Harkonnen finale cutscene background music. */
                MUSIC_FINALE_A,     /*!< Atreides finale cutscene background music. */
                MUSIC_FINALE_O,     /*!< Ordos finale cutscene background music. */
                MUSIC_CREDITS,      /*!< About screen background music (menu music by default). */
                MUSIC_BRIEFING_F,   /*!< Fremen briefing; only a mod has these six (see hasMusic). */
                MUSIC_BRIEFING_S,   /*!< Sardaukar briefing background music. */
                MUSIC_WIN_F,        /*!< Fremen victory screen background music. */
                MUSIC_WIN_S,        /*!< Sardaukar victory screen background music. */
                MUSIC_LOSE_F,       /*!< Fremen failure screen background music. */
                MUSIC_LOSE_S,       /*!< Sardaukar failure screen background music. */
                MUSIC_NUM_MUSIC_TYPES,

                MUSIC_RANDOM = 0xFF /*!< Random music (attack music or peace music) */
             }  MUSICTYPE;

class MusicPlayer
{
public:
    MusicPlayer(bool bMusicOn, int newMusicVolume) : musicOn(bMusicOn), musicVolume(newMusicVolume), thisMusicID(INVALID), currentMusicType(MUSIC_RANDOM) {
        Mix_VolumeMusic(musicVolume);
    };

    virtual ~MusicPlayer() = default;

    /*!
        change type of current music
        @param musicType type of music to be played
    */
    virtual void changeMusic(MUSICTYPE musicType) = 0;

    /// Whether there is music made for exactly this occasion.
    virtual bool hasMusic(MUSICTYPE musicType) const { return musicType >= 0 && musicType < MUSIC_CREDITS; }

    /// Folder of the active mod's soundtrack that is being used, empty for the player's own choice.
    virtual std::string getModSoundtrack() const { return ""; }

    /// Unique identity of the active soundtrack, used to detect when settings or the active mod require a switch.
    virtual std::string getSoundtrackKey() const { return ""; }

    MUSICTYPE getCurrentMusicType() const { return currentMusicType; }

    /// Skips immediately to another in-game track in the active soundtrack.
    virtual void nextTrack() {
        if(!musicOn) return;
        const MUSICTYPE target = (currentMusicType == MUSIC_ATTACK && hasMusic(MUSIC_ATTACK))
            ? MUSIC_ATTACK : MUSIC_PEACE;
        const int previousID = thisMusicID;
        setMusic(false);
        currentMusicType = MUSIC_RANDOM;
        thisMusicID = previousID;
        setMusic(true, target);
    }

    /*!
        sets current music to MUSIC_PEACE if there's no
        other song being played
    */
    void musicCheck() {
        if(musicOn) {
            if(!isMusicPlaying()) {
                changeMusic(MUSIC_PEACE);
            }
        }
    }

    /*!
        Toggle the music on and off
    */
    virtual void toggleSound() = 0;

    /*!
        turns music playing on or off
        @param value when true the function turns music on
    */
    virtual void setMusic(bool value, MUSICTYPE musicType = MUSIC_RANDOM) = 0;

    /**
        Returns whether music is currently being played
        \return true = currently playing, false = not playing
    */
    virtual bool isMusicPlaying() = 0;

    /**
        Returns whether music is on or off
        \return true = on, false = off
    */
    bool isMusicOn() const { return musicOn; }

    /**
        Gets the current music volume.
        \return the current volume
    */
    inline int getMusicVolume() const { return musicVolume; };

    /**
        Sets the volume of the music channel
        \param  newVolume   the new volume [0;MIX_MAX_VOLUME]
    */
    virtual void setMusicVolume(int newVolume) {
        if(newVolume >= 0 && newVolume <= MIX_MAX_VOLUME) {
            musicVolume = newVolume;
        }
    }

protected:
    //! whether music should be played
    bool    musicOn;

    //! music volume
    int musicVolume;

    //! id of currently played music
    int thisMusicID;

    MUSICTYPE currentMusicType;
};

#endif // MUSICPLAYER_H
