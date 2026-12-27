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

#ifndef SFXMANAGER_H
#define SFXMANAGER_H

#include <SDL_mixer.h>
#include <DataTypes.h>
#include <misc/sound_util.h>

#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

#define NUM_MAPCHOICEPIECES 28
#define NUM_MAPCHOICEARROWS 9

// Voice
typedef enum {
    HarvesterDeployed,
    UnitDeployed,
    UnitLaunched,
    ConstructionComplete,
    VehicleRepaired,
    FrigateHasArrived,
    YourMissionIsComplete,
    YouHaveFailedYourMission,
    RadarActivated,
    RadarDeactivated,
    BloomLocated,
    WarningWormSign,
    BaseIsUnderAttack,
    SaboteurApproaching,
    MissileApproaching,
    YesSir,
    Reporting,
    Acknowledged,
    Affirmative,
    MovingOut,
    InfantryOut,
    SomethingUnderTheSand,
    HouseHarkonnen,
    HouseAtreides,
    HouseOrdos,
    NUM_VOICE,

    // Only spoken when the active mod brings them (its data/SOUNDS.INI)
    EnemyUnitsDetected = NUM_VOICE,
    ReinforcementsArrived,
    HarvesterLost,
    HarvesterUnderAttack,
    StructureLost,
    StructureSold,
    StructureCaptured,
    OwnStructureCaptured,
    NUM_VOICE_WITH_MODS
} Voice_enum;

// Sound
typedef enum {
    Sound_PlaceStructure,
    Sound_ButtonClick,
    Sound_InvalidAction,
    Sound_CreditsTick,
    Sound_Tick,
    Sound_RadarNoise,
    Sound_ExplosionGas,
    Sound_ExplosionTiny,
    Sound_ExplosionSmall,
    Sound_ExplosionMedium,
    Sound_ExplosionLarge,
    Sound_ExplosionStructure,
    Sound_WormAttack,
    Sound_Gun,
    Sound_Rocket,
    Sound_Bloom,
    Sound_Scream1,
    Sound_Scream2,
    Sound_Scream3,
    Sound_Scream4,
    Sound_Scream5,
    Sound_Trumpet,
    Sound_Drop,
    Sound_Squashed,
    Sound_MachineGun,
    Sound_Sonic,
    Sound_RocketSmall,
    // City event sounds
    Sound_CityTaxCollected,
    Sound_CityBudgetLow,
    Sound_CityZoneBuilt,
    Sound_CityPowerShortage,
    Sound_CityDisasterWarning,
    Sound_CityMilestone,
    Sound_CreditsDown,
    NUM_SOUNDCHUNK
} Sound_enum;


class SFXManager {
public:
    SFXManager();
    ~SFXManager();

    Mix_Chunk*      getVoice(Voice_enum id, int house);
    Mix_Chunk*      getSound(Sound_enum id);
    void            reloadVoices();

    /// Whether the active mod keeps quiet at this event of this house, or nothing at all is spoken for it.
    bool            isVoiceSilent(Voice_enum id, int house) const;
    /// Whether the active mod has no sound where the engine has one; getSound() is nullptr then.
    bool            isSoundSilent(Sound_enum id) const;
    /// Whether this is an announcement of the active mod, of which only the latest is heard.
    bool            isModAnnouncement(Voice_enum id) const;
    /// How long the active mod waits before it gives this warning again, in milliseconds.
    Uint32          getVoiceRepeatTime(Voice_enum id) const;

    /// The active mod's own sounds of a weapon; the engine's usual ones apply where nothing is found.
    /// \param bulletID  what it fires: a Trooper's gun has its own sound, a Wolverine's rockets have the Trooper's
    /// \param chunk  receives the sound, nullptr if this weapon is silent
    /// \return false if the active mod says nothing about this unit or building
    bool            getAttackSound(Uint32 itemID, int bulletID, Mix_Chunk*& chunk) const;
    /// \param shooterItemID  what fired: a mod can give its projectiles another sound than others of their kind
    /// \param chunk  receives the sound, nullptr if this impact is silent
    /// \return false if the active mod says nothing about it
    bool            getImpactSound(Uint32 bulletID, Uint32 shooterItemID, Mix_Chunk*& chunk) const;

private:
    /// What data/SOUNDS.INI of the active mod replaces. A nullptr is a sound the mod keeps silent.
    struct ModSounds {
        std::map<std::string, sdl2::mix_chunk_ptr> files;
        std::map<int, Mix_Chunk*> sounds;
        std::map<int, Mix_Chunk*> voices;
        std::map<std::pair<int, int>, Mix_Chunk*> houseVoices; ///< by voice and house, where that one speaks differently
        std::map<Uint32, Mix_Chunk*> attack;
        std::map<Uint32, Mix_Chunk*> impact;
        std::map<Uint32, Mix_Chunk*> impactByShooter;
        std::map<int, Uint32> repeat;
        Mix_Chunk* trooperClose = nullptr;
    };
    void            loadModSounds();
    void            loadLanguageVoices();
    sdl2::mix_chunk_ptr loadMixFromADL(const std::string& adlFile, int index, int volume = MIX_MAX_VOLUME/2) const;

    void            loadSoundEffects();
    void            loadEnglishVoice();
    Mix_Chunk*      getEnglishVoice(Voice_enum id, int house) const;

    void            loadNonEnglishVoice(const std::string& languagePrefix);
    Mix_Chunk*      getNonEnglishVoice(Voice_enum id, int house) const;

    std::vector<sdl2::mix_chunk_ptr> lngVoice;
    std::array<sdl2::mix_chunk_ptr, NUM_SOUNDCHUNK> soundChunk;
    sdl2::mix_chunk_ptr kleshmershNameVoice;
    ModSounds modSounds;
    ModSounds languageVoices;   ///< recordings for the text language, used where the active mod has none
};

#endif // SFXMANAGER_H
