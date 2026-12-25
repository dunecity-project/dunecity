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

#ifndef SOUNDPLAYER_H
#define SOUNDPLAYER_H

#include <FileClasses/SFXManager.h>

#include <SDL_mixer.h>

#include <array>

// forward declaration
class Coord;

/*!
    Class that handles sounds and music.
*/
class SoundPlayer
{
public:
    //! @name Constructor & Destructor
    //@{
    SoundPlayer();
    ~SoundPlayer();
    //@}

    /*!
        plays a certain sound at certain coordinates.
        the volume of sound depends on the difference between
        location of the sound and if location is explored.
        @param soundID id of the sound to be played
        @param location coordinates where the sound is to be played
    */
    void playSoundAt(Sound_enum soundID, const Coord& location);

    /**
        Plays the active mod's own sound for a unit or building that fires.
        \param  closeRange  a Trooper that uses its gun instead of its rocket
        \return false if the mod has none: then the usual sound is to be played
    */
    bool playModAttackSoundAt(Uint32 itemID, const Coord& location, bool closeRange = false);

    /**
        Plays the active mod's own sound for a projectile that lands.
        \return false if the mod says nothing about it: then the usual sound, if any, is to be played
    */
    bool playModImpactSoundAt(Uint32 bulletID, Uint32 shooterItemID, const Coord& location);

    /// A new game has started: every warning may be given again.
    void onNewGame() { lastSpoken.fill(0); }

    /*!
        Toggle the sound on and off
    */
    void toggleSound() { soundOn = !soundOn; }

    /*!
        turns sound playing on or off
        @param value when true the function turns sfx on
    */
    void setSound(bool value) { soundOn = value; }

    void playVoice(Voice_enum id, int houseID);

    void playSound(Mix_Chunk* sound);

    void playSound(Sound_enum id);

    /**
        Gets the current sfx volume.
        \return the current volume
    */
    inline int getSfxVolume() const { return sfxVolume; };

    /**
        Sets the volume of all channels
        \param  newVolume   the new volume [0;MIX_MAX_VOLUME]
    */
    void setSfxVolume(int newVolume) {
        if(newVolume >= 0 && newVolume <= MIX_MAX_VOLUME) {
            sfxVolume = newVolume;
        }
    }

private:
    enum class ChannelGroup {
        Voice,
        UI,
        Credits,
        Explosion,
        ExplosionStructure,
        Gun,
        Rocket,
        Scream,
        Sonic,
        Other
    };

    /*!
        the function plays a sound with a given volume
        @param soundID id of a sound to be played
        @param volume sound will be played with this volume
    */
    void playSound(Sound_enum soundID, int volume);

    /// \return the channel it plays on, or -1
    int playChunk(Mix_Chunk* chunk, ChannelGroup group, int volume);

    /// How loud something at this tile is, or -1 if the player cannot hear it.
    int volumeAt(const Coord& location) const;

    //! whether sound should be played
    bool    soundOn;

    //! volume of sound effects
    int sfxVolume;

    //! game time after which a voice was last heard, for the warnings a mod does not repeat at once
    std::array<Uint32, NUM_VOICE_WITH_MODS> lastSpoken{};

    //! the last announcement of a mod, and the channel it was given
    Mix_Chunk* announcement = nullptr;
    int announcementChannel = -1;

};

#endif //SOUNDPLAYER_H
