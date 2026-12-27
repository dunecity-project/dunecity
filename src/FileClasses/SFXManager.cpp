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

#include <FileClasses/SFXManager.h>

#include <algorithm>

#include <globals.h>
#include <House.h>
#include <sand.h>

#include <FileClasses/FileManager.h>
#include <FileClasses/HeadlessAssets.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/Vocfile.h>

#include <FileClasses/adl/sound_adlib.h>

#include <audio/sounds.h>
#include <misc/sound_util.h>
#include <misc/exceptions.h>
#include <mod/ModManager.h>

// Not used:
// - EXCANNON.VOC (same as EXSMALL.VOC)
// - DROPEQ2P.VOC
// - POPPA.VOC

namespace {
struct SoundName { const char* name; int id; };

// The names mods use in the [Sounds] and [Voices] sections of data/SOUNDS.INI.
constexpr SoundName soundNames[] = {
    {"PlaceStructure", Sound_PlaceStructure}, {"ButtonClick", Sound_ButtonClick},
    {"InvalidAction", Sound_InvalidAction}, {"CreditsTick", Sound_CreditsTick}, {"CreditsDown", Sound_CreditsDown},
    {"Tick", Sound_Tick}, {"RadarNoise", Sound_RadarNoise}, {"ExplosionGas", Sound_ExplosionGas},
    {"ExplosionTiny", Sound_ExplosionTiny}, {"ExplosionSmall", Sound_ExplosionSmall},
    {"ExplosionMedium", Sound_ExplosionMedium}, {"ExplosionLarge", Sound_ExplosionLarge},
    {"ExplosionStructure", Sound_ExplosionStructure}, {"WormAttack", Sound_WormAttack}, {"Gun", Sound_Gun},
    {"Rocket", Sound_Rocket}, {"Bloom", Sound_Bloom}, {"Scream1", Sound_Scream1}, {"Scream2", Sound_Scream2},
    {"Scream3", Sound_Scream3}, {"Scream4", Sound_Scream4}, {"Scream5", Sound_Scream5}, {"Trumpet", Sound_Trumpet},
    {"Drop", Sound_Drop}, {"Squashed", Sound_Squashed}, {"MachineGun", Sound_MachineGun}, {"Sonic", Sound_Sonic},
    {"RocketSmall", Sound_RocketSmall}
};
constexpr SoundName voiceNames[] = {
    {"HarvesterDeployed", HarvesterDeployed}, {"UnitDeployed", UnitDeployed}, {"UnitLaunched", UnitLaunched},
    {"ConstructionComplete", ConstructionComplete}, {"VehicleRepaired", VehicleRepaired},
    {"FrigateHasArrived", FrigateHasArrived}, {"YourMissionIsComplete", YourMissionIsComplete},
    {"YouHaveFailedYourMission", YouHaveFailedYourMission}, {"RadarActivated", RadarActivated},
    {"RadarDeactivated", RadarDeactivated}, {"BloomLocated", BloomLocated}, {"WarningWormSign", WarningWormSign},
    {"BaseIsUnderAttack", BaseIsUnderAttack}, {"SaboteurApproaching", SaboteurApproaching},
    {"MissileApproaching", MissileApproaching}, {"YesSir", YesSir}, {"Reporting", Reporting},
    {"Acknowledged", Acknowledged}, {"Affirmative", Affirmative}, {"MovingOut", MovingOut},
    {"InfantryOut", InfantryOut}, {"SomethingUnderTheSand", SomethingUnderTheSand},
    {"HouseHarkonnen", HouseHarkonnen}, {"HouseAtreides", HouseAtreides}, {"HouseOrdos", HouseOrdos},
    {"EnemyUnitsDetected", EnemyUnitsDetected}, {"ReinforcementsArrived", ReinforcementsArrived},
    {"HarvesterLost", HarvesterLost}, {"HarvesterUnderAttack", HarvesterUnderAttack}, {"StructureLost", StructureLost},
    {"StructureSold", StructureSold}, {"StructureCaptured", StructureCaptured}, {"OwnStructureCaptured", OwnStructureCaptured}
};
constexpr SoundName bulletNames[] = {
    {"DRocket", Bullet_DRocket}, {"LargeRocket", Bullet_LargeRocket}, {"Rocket", Bullet_Rocket},
    {"TurretRocket", Bullet_TurretRocket}, {"SmallRocket", Bullet_SmallRocket}, {"ShellSmall", Bullet_ShellSmall},
    {"ShellMedium", Bullet_ShellMedium}, {"ShellLarge", Bullet_ShellLarge}, {"ShellTurret", Bullet_ShellTurret},
    {"Flame", Bullet_Flame}
};

template<typename Table>
int idOf(const Table& table, const std::string& name) {
    const auto found = std::find_if(std::begin(table), std::end(table),
                                    [&](const SoundName& entry) { return name == entry.name; });
    return found == std::end(table) ? -1 : found->id;
}
}

SFXManager::SFXManager() {
    const HeadlessAssets::StartupTimer startupTimer("sounds");
    if(HeadlessAssets::enabled()) return;
    reloadVoices();

    loadSoundEffects();

    for(int i = 0; i < NUM_SOUNDCHUNK; i++) {
        if(soundChunk[i] == nullptr) {
            THROW(std::runtime_error, "Not all sounds could be loaded: soundChunk[%d] == nullptr!", i);
        }
    }
}

SFXManager::~SFXManager() = default;

void SFXManager::reloadVoices() {
    const HeadlessAssets::StartupTimer startupTimer("voices");
    if(HeadlessAssets::enabled()) return;
    kleshmershNameVoice.reset();
    loadModSounds();
    loadLanguageVoices();
    // Reload language-specific voices after an active-mod switch so optional
    // mod assets cannot leak into another mod.
    const std::string voicePrefix = pTextManager->getLanguageProperty("X-Dune2-Voices");
    if(!voicePrefix.empty()) {
        loadNonEnglishVoice(voicePrefix);
    } else {
        loadEnglishVoice();
    }
}

void SFXManager::loadModSounds() {
    modSounds = ModSounds();
    if(!ModManager::instance().isInitialized() || !pFileManager->exists("SOUNDS.INI")) return;

    INIFile ini(pFileManager->openFile("SOUNDS.INI").get());
    // A sound that cannot be loaded is left to the engine's own; "-" is a deliberate silence.
    auto each = [&](const std::string& section, auto&& use) {
        if(!ini.hasSection(section)) return;
        for(const auto& key : ini.getSection(section)) {
            const std::string file = key.getStringValue();
            Mix_Chunk* chunk = nullptr;
            if(file != "-") {
                try {
                    auto& loaded = modSounds.files[file];
                    if(loaded == nullptr) loaded = getAudioChunkFromFile(file);
                    chunk = loaded.get();
                } catch(const std::exception& e) {
                    SDL_Log("SFXManager: no '%s' for %s: %s", file.c_str(), key.getKeyName().c_str(), e.what());
                    continue;
                }
            }
            if(!use(key.getKeyName(), chunk))
                SDL_Log("SFXManager: unknown name '%s' in [%s] of SOUNDS.INI", key.getKeyName().c_str(), section.c_str());
        }
    };
    auto into = [](auto& target, int id, Mix_Chunk* chunk) {
        if(id >= 0) target[id] = chunk;
        return id >= 0;
    };
    each("Sounds", [&](const std::string& name, Mix_Chunk* chunk) {
        return into(modSounds.sounds, idOf(soundNames, name), chunk);
    });
    each("Voices", [&](const std::string& name, Mix_Chunk* chunk) {
        return into(modSounds.voices, idOf(voiceNames, name), chunk);
    });
    // Another language names only what differs from [Voices], and then what differs for one house. A mod whose [Voices]
    // differ from house to house has sections for those too; they do not speak when the other language does.
    {
        std::string language = "Voices " + settings.audio.modVoices;
        if(!settings.audio.modVoices.empty() && ini.hasSection(language)) {
            each(language, [&](const std::string& name, Mix_Chunk* chunk) {
                return into(modSounds.voices, idOf(voiceNames, name), chunk);
            });
        } else {
            language = "Voices";
        }
        for(int house = 0; house < NUM_LEGACY_HOUSES; ++house) {
            each(language + " " + getHouseNameByNumber(static_cast<HOUSETYPE>(house)), [&](const std::string& name, Mix_Chunk* chunk) {
                const int id = idOf(voiceNames, name);
                if(id >= 0) modSounds.houseVoices[{id, house}] = chunk;
                return id >= 0;
            });
        }
    }
    each("Impact", [&](const std::string& name, Mix_Chunk* chunk) {
        const Uint32 shooterItemID = getItemIDByName(name);
        if(shooterItemID != ItemID_Invalid) modSounds.impactByShooter[shooterItemID] = chunk;
        return shooterItemID != ItemID_Invalid || into(modSounds.impact, idOf(bulletNames, name), chunk);
    });
    each("Attack", [&](const std::string& name, Mix_Chunk* chunk) {
        if(name == "Trooper Close") {
            modSounds.trooperClose = chunk;
            return true;
        }
        const Uint32 itemID = getItemIDByName(name);
        if(itemID != ItemID_Invalid) modSounds.attack[itemID] = chunk;
        return itemID != ItemID_Invalid;
    });
    if(ini.hasSection("Repeat")) {
        for(const auto& key : ini.getSection("Repeat")) {
            const int id = idOf(voiceNames, key.getKeyName());
            if(id >= 0) modSounds.repeat[id] = 1000 * std::max(0, key.getIntValue());
        }
    }
    SDL_Log("SFXManager: %d sound files of mod '%s'", static_cast<int>(modSounds.files.size()),
            ModManager::instance().getActiveModName().c_str());
}

void SFXManager::loadLanguageVoices() {
    languageVoices = ModSounds();
    // The Razor mod has recordings in languages that the original game never spoke. A language that names
    // such a set uses them in every mod, for the lines that the engine speaks; the others stay as they are.
    const std::string voiceSet = pTextManager->getLanguageProperty("X-Recorded-Voices");
    if(voiceSet.empty() || voiceSet != settings.audio.modVoices) return;

    const std::string inifile = FileManager::getModDataFile("Razor", "SOUNDS.INI");
    if(inifile.empty()) return;

    INIFile ini(inifile);
    const auto load = [&](const std::string& section, auto&& use) {
        if(!ini.hasSection(section)) return;
        for(const auto& key : ini.getSection(section)) {
            const int id = idOf(voiceNames, key.getKeyName());
            if(id < 0 || id >= NUM_VOICE) continue;
            auto& loaded = languageVoices.files[key.getStringValue()];
            if(loaded == nullptr) {
                const std::string file = FileManager::getModDataFile("Razor", key.getStringValue());
                Mix_Init(MIX_INIT_OGG);
                loaded = sdl2::mix_chunk_ptr{ Mix_LoadWAV(file.c_str()) };
                if(loaded == nullptr) SDL_Log("SFXManager: cannot load '%s': %s", file.c_str(), Mix_GetError());
            }
            if(loaded != nullptr) use(id, loaded.get());
        }
    };
    const std::string section = "Voices " + voiceSet;
    load(section, [&](int id, Mix_Chunk* chunk) { languageVoices.voices[id] = chunk; });
    for(int house = 0; house < NUM_LEGACY_HOUSES; ++house) {
        load(section + " " + getHouseNameByNumber(static_cast<HOUSETYPE>(house)),
             [&](int id, Mix_Chunk* chunk) { languageVoices.houseVoices[{id, house}] = chunk; });
    }
}

bool SFXManager::isSoundSilent(Sound_enum id) const {
    const auto found = modSounds.sounds.find(id);
    return found != modSounds.sounds.end() && found->second == nullptr;
}

bool SFXManager::isVoiceSilent(Voice_enum id, int house) const {
    if(const auto own = modSounds.houseVoices.find({id, house}); own != modSounds.houseVoices.end()) return own->second == nullptr;
    const auto found = modSounds.voices.find(id);
    return found != modSounds.voices.end() ? found->second == nullptr : id >= NUM_VOICE;
}

bool SFXManager::isModAnnouncement(Voice_enum id) const {
    return modSounds.voices.count(id) > 0 && (id < YesSir || id > InfantryOut);
}

Uint32 SFXManager::getVoiceRepeatTime(Voice_enum id) const {
    const auto found = modSounds.repeat.find(id);
    return found != modSounds.repeat.end() ? found->second : 0;
}

bool SFXManager::getAttackSound(Uint32 itemID, int bulletID, Mix_Chunk*& chunk) const {
    const bool trooper = itemID == Unit_Trooper || (itemID == Unit_Troopers && modSounds.attack.count(Unit_Troopers) > 0);
    if(bulletID == Bullet_ShellSmall && trooper && modSounds.trooperClose != nullptr) {
        chunk = modSounds.trooperClose;
        return true;
    }
    if(bulletID == Bullet_SmallRocket && itemID == Unit_EliteSiegeTank && ModManager::instance().isMegaDriveContentActive()) itemID = Unit_Trooper;
    const auto found = modSounds.attack.find(itemID);
    if(found == modSounds.attack.end()) return false;
    chunk = found->second;
    return true;
}

bool SFXManager::getImpactSound(Uint32 bulletID, Uint32 shooterItemID, Mix_Chunk*& chunk) const {
    auto found = modSounds.impactByShooter.find(shooterItemID);
    if(found == modSounds.impactByShooter.end()) {
        found = modSounds.impact.find(bulletID);
        if(found == modSounds.impact.end()) return false;
    }
    chunk = found->second;
    return true;
}

Mix_Chunk* SFXManager::getVoice(Voice_enum id, int house) {
    if(const auto found = modSounds.houseVoices.find({id, house}); found != modSounds.houseVoices.end()) return found->second;
    if(const auto found = modSounds.voices.find(id); found != modSounds.voices.end()) return found->second;
    if(ModManager::instance().isTornieFamilyContentActive())
        house = House::factionForRuntimeHouse(house);
    if(const auto found = languageVoices.houseVoices.find({id, house}); found != languageVoices.houseVoices.end()) return found->second;
    if(const auto found = languageVoices.voices.find(id); found != languageVoices.voices.end()) return found->second;
    if(!pTextManager->getLanguageProperty("X-Dune2-Voices").empty()) {
        return getNonEnglishVoice(id,house);
    } else {
        return getEnglishVoice(id,house);
    }
}

Mix_Chunk* SFXManager::getSound(Sound_enum id) {
    if(id >= soundChunk.size())
        return nullptr;

    if(const auto found = modSounds.sounds.find(id); found != modSounds.sounds.end()) return found->second;
    return soundChunk[id].get();
}

sdl2::mix_chunk_ptr SFXManager::loadMixFromADL(const std::string& adlFile, int index, int volume) const {

    auto rwop = pFileManager->openFile(adlFile);
    auto pSoundAdlibPC = std::make_unique<SoundAdlibPC>(
        rwop.get(), AUDIO_FREQUENCY, settings.audio.adlHarmonicStereo);
    pSoundAdlibPC->setVolume(volume);
    sdl2::mix_chunk_ptr chunk{ pSoundAdlibPC->getSubsong(index) };

    return chunk;
}

void SFXManager::loadEnglishVoice() {
    lngVoice.clear();
    lngVoice.resize(NUM_VOICE*NUM_HOUSES);

    const bool tornieVoiceFx = ModManager::instance().isInitialized()
        && ModManager::instance().isTornieFamilyContentActive()
        && !ModManager::instance().isTornieFamilyLiteContentActive();

    // now we can load
    for(auto house = 0; house < NUM_HOUSES; house++) {
        sdl2::mix_chunk_ptr HouseNameChunk;

        std::string HouseString;
        const int VoiceNum = house;
        const HOUSETYPE factionIdentity = getHouseFactionIdentity(static_cast<HOUSETYPE>(house));
        const HOUSETYPE contentHouse = getHouseFallbackHouse(static_cast<HOUSETYPE>(house));
        const CustomHouseInfo& customHouse = ModManager::instance().getCustomHouseInfo(house);
        const bool customHouseActive = ModManager::instance().isCustomHouseRegistered(house);
        auto loadConfiguredCustomHouseName = [&]() -> sdl2::mix_chunk_ptr {
            if(!customHouseActive || customHouse.houseNameVoiceAsset.empty()) {
                return nullptr;
            }

            try {
                if(pFileManager->exists(customHouse.houseNameVoiceAsset)) {
                    return getChunkFromFile(customHouse.houseNameVoiceAsset);
                }
                SDL_Log("SFXManager: Custom-house name voice '%s' unavailable; using fallback",
                        customHouse.houseNameVoiceAsset.c_str());
            } catch(const std::exception& e) {
                SDL_Log("SFXManager: Custom-house name voice '%s' failed (%s); using fallback",
                        customHouse.houseNameVoiceAsset.c_str(), e.what());
            }
            return nullptr;
        };

        switch(contentHouse) {
            case HOUSE_HARKONNEN:
                HouseString = "H";
                HouseNameChunk = getChunkFromFile("HHARK.VOC", "HARK.VOC");
                break;
            case HOUSE_ATREIDES:
                HouseString = "A";
                HouseNameChunk = getChunkFromFile("AATRE.VOC", "MATRE.VOC");
                break;
            case HOUSE_ORDOS:
                HouseString = "O";
                HouseNameChunk = getChunkFromFile("OORDOS.VOC", "MORDOS.VOC");
                break;
            case HOUSE_FREMEN:
                HouseString = "A";
                HouseNameChunk = getChunkFromFile("AFREMEN.VOC", "AATRE.VOC");
                break;
            case HOUSE_SARDAUKAR:
                HouseString = "H";
                HouseNameChunk = getChunkFromFile("HSARD.VOC", "HHARK.VOC");
                break;
            case HOUSE_MERCENARY:
                HouseString = "O";
                HouseNameChunk = getChunkFromFile("OMERC.VOC", "OORDOS.VOC");
                break;
            case HOUSE_NEUTRAL:
                HouseString = "A";
                HouseNameChunk = getChunkFromFile("WILDSPADE.VOC", "ANEU.VOC");
                break;
            case HOUSE_REBELS:
                HouseString = "H";
                HouseNameChunk = getChunkFromFile("KLESHMERSH.VOC", "RREBELS.VOC");
                break;
            default:
                break;
        }

        switch(factionIdentity) {
            case HOUSE_NEUTRAL:
                HouseString = "A";
                HouseNameChunk = getChunkFromFile("ANEU.VOC", "AATRE.VOC");
                break;
            case HOUSE_REBELS:
                HouseString = "H";
                HouseNameChunk = getChunkFromFile("RREBELS.VOC", "HHARK.VOC");
                break;
            case HOUSE_WILDSPADE:
                HouseString = "A";
                HouseNameChunk = getChunkFromFile("WILDSPADE.VOC", "ANEU.VOC");
                break;
            case HOUSE_KLESHMERSH:
                HouseString = "H";
                HouseNameChunk = getChunkFromFile("KLESHMERSH.VOC", "RREBELS.VOC");
                break;
            default:
                break;
        }

        if(auto configuredName = loadConfiguredCustomHouseName()) {
            HouseNameChunk = std::move(configuredName);
        }

        { // Scope
        // "... Harvester deployed", "... Unit deployed" and "... Unit launched"
            auto Harvester = getChunkFromFile(HouseString + "HARVEST.VOC");
            auto Unit = getChunkFromFile(HouseString + "UNIT.VOC");
            auto Deployed = getChunkFromFile(HouseString + "DEPLOY.VOC");
            auto Launched = getChunkFromFile(HouseString + "LAUNCH.VOC");
            lngVoice[HarvesterDeployed*NUM_HOUSES + VoiceNum] = concat3Chunks(HouseNameChunk.get(), Harvester.get(), Deployed.get());
            lngVoice[UnitDeployed*NUM_HOUSES + VoiceNum] = concat3Chunks(HouseNameChunk.get(), Unit.get(), Deployed.get());
            lngVoice[UnitLaunched*NUM_HOUSES + VoiceNum] = concat3Chunks(HouseNameChunk.get(), Unit.get(), Launched.get());
        }

        // "Contruction complete"
        lngVoice[ConstructionComplete*NUM_HOUSES+VoiceNum] = getChunkFromFile(HouseString + "CONST.VOC");

        { // Scope
          // "Vehicle repaired"
            auto Vehicle = getChunkFromFile(HouseString + "VEHICLE.VOC");
            auto Repaired = getChunkFromFile(HouseString + "REPAIR.VOC");
            lngVoice[VehicleRepaired*NUM_HOUSES + VoiceNum] = concat2Chunks(Vehicle.get(), Repaired.get());
        }

        { // Scope
          // "Frigate has arrived"
            auto FrigateChunk = getChunkFromFile(HouseString + "FRIGATE.VOC");
            auto HasArrivedChunk = getChunkFromFile(HouseString + "ARRIVE.VOC");
            lngVoice[FrigateHasArrived*NUM_HOUSES + VoiceNum] = concat2Chunks(FrigateChunk.get(), HasArrivedChunk.get());
        }

        // "Your mission is complete"
        lngVoice[YourMissionIsComplete*NUM_HOUSES+VoiceNum] = getChunkFromFile(HouseString + "WIN.VOC");

        // "You have failed your mission"
        lngVoice[YouHaveFailedYourMission*NUM_HOUSES+VoiceNum] = getChunkFromFile(HouseString + "LOSE.VOC");

        { // Scope
          // "Radar activated"/"Radar deactivated"
            auto RadarChunk = getChunkFromFile(HouseString + "RADAR.VOC");
            auto RadarActivatedChunk = getChunkFromFile(HouseString + "ON.VOC");
            auto RadarDeactivatedChunk = getChunkFromFile(HouseString + "OFF.VOC");
            lngVoice[RadarActivated*NUM_HOUSES + VoiceNum] = concat2Chunks(RadarChunk.get(), RadarActivatedChunk.get());
            lngVoice[RadarDeactivated*NUM_HOUSES + VoiceNum] = concat2Chunks(RadarChunk.get(), RadarDeactivatedChunk.get());
        }

        { // Scope
          // "Bloom located"
            auto Bloom = getChunkFromFile(HouseString + "BLOOM.VOC");
            auto Located = getChunkFromFile(HouseString + "LOCATED.VOC");
            lngVoice[BloomLocated*NUM_HOUSES + VoiceNum] = concat2Chunks(Bloom.get(), Located.get());
        }

        { // Scope
          // "Warning Wormsign"
            auto WarningChunk = getChunkFromFile(HouseString + "WARNING.VOC");
            auto WormSignChunk = getChunkFromFile(HouseString + "WORMY.VOC");
            lngVoice[WarningWormSign*NUM_HOUSES + VoiceNum] = concat2Chunks(WarningChunk.get(), WormSignChunk.get());
        }

        // "Our base is under attack"
        lngVoice[BaseIsUnderAttack*NUM_HOUSES+VoiceNum] = getChunkFromFile(HouseString + "ATTACK.VOC");

        { // Scope
          // "Saboteur approaching" and "Missile approaching"
            auto SabotChunk = getChunkFromFile(HouseString + "SABOT.VOC");
            auto MissileChunk = getChunkFromFile(HouseString + "MISSILE.VOC");
            auto ApproachingChunk = getChunkFromFile(HouseString + "APPRCH.VOC");
            lngVoice[SaboteurApproaching*NUM_HOUSES + VoiceNum] = concat2Chunks(SabotChunk.get(), ApproachingChunk.get());
            lngVoice[MissileApproaching*NUM_HOUSES + VoiceNum] = concat2Chunks(MissileChunk.get(), ApproachingChunk.get());
        }

        HouseNameChunk.reset();

        // "Yes Sir"
        lngVoice[YesSir*NUM_HOUSES+VoiceNum] = getChunkFromFile("ZREPORT1.VOC", "REPORT1.VOC");

        // "Reporting"
        lngVoice[Reporting*NUM_HOUSES+VoiceNum] = getChunkFromFile("ZREPORT2.VOC", "REPORT2.VOC");

        // "Acknowledged"
        lngVoice[Acknowledged*NUM_HOUSES+VoiceNum] = getChunkFromFile("ZREPORT3.VOC", "REPORT3.VOC");

        // "Affirmative"
        lngVoice[Affirmative*NUM_HOUSES+VoiceNum] = getChunkFromFile("ZAFFIRM.VOC", "AFFIRM.VOC");

        // "Moving out"
        lngVoice[MovingOut*NUM_HOUSES+VoiceNum] = getChunkFromFile("ZMOVEOUT.VOC", "MOVEOUT.VOC");

        // "Infantry out"
        lngVoice[InfantryOut*NUM_HOUSES+VoiceNum] = getChunkFromFile("ZOVEROUT.VOC", "OVEROUT.VOC");

        // "Somthing's under the sand"
        lngVoice[SomethingUnderTheSand*NUM_HOUSES+VoiceNum] = getChunkFromFile("SANDBUG.VOC");

        // "House Harkonnen"
        lngVoice[HouseHarkonnen*NUM_HOUSES+VoiceNum] = getChunkFromFile("MHARK.VOC");

        // "House Atreides"
        lngVoice[HouseAtreides*NUM_HOUSES+VoiceNum] = getChunkFromFile("MATRE.VOC");

        // "House Ordos"
        lngVoice[HouseOrdos*NUM_HOUSES+VoiceNum] = getChunkFromFile("MORDOS.VOC");

        switch(factionIdentity) {
            case HOUSE_FREMEN:
                lngVoice[HouseAtreides*NUM_HOUSES+VoiceNum] = getChunkFromFile("AFREMEN.VOC", "MATRE.VOC");
                break;
            case HOUSE_SARDAUKAR:
                lngVoice[HouseHarkonnen*NUM_HOUSES+VoiceNum] = getChunkFromFile("HSARD.VOC", "MHARK.VOC");
                break;
            case HOUSE_MERCENARY:
                lngVoice[HouseOrdos*NUM_HOUSES+VoiceNum] = getChunkFromFile("OMERC.VOC", "MORDOS.VOC");
                break;
            case HOUSE_NEUTRAL:
                lngVoice[HouseAtreides*NUM_HOUSES+VoiceNum] = getChunkFromFile("ANEU.VOC", "MATRE.VOC");
                break;
            case HOUSE_REBELS:
                lngVoice[HouseHarkonnen*NUM_HOUSES+VoiceNum] = getChunkFromFile("RREBELS.VOC", "MHARK.VOC");
                break;
            case HOUSE_WILDSPADE:
                lngVoice[HouseAtreides*NUM_HOUSES+VoiceNum] = getChunkFromFile("WILDSPADE.VOC", "ANEU.VOC");
                break;
            case HOUSE_KLESHMERSH:
                lngVoice[HouseHarkonnen*NUM_HOUSES+VoiceNum] = getChunkFromFile("KLESHMERSH.VOC", "RREBELS.VOC");
                break;
            default:
                break;
        }

        if(auto configuredName = loadConfiguredCustomHouseName()) {
            Voice_enum houseNameVoice = HouseHarkonnen;
            switch(contentHouse) {
                case HOUSE_ATREIDES:
                case HOUSE_FREMEN:
                case HOUSE_NEUTRAL:
                    houseNameVoice = HouseAtreides;
                    break;
                case HOUSE_ORDOS:
                case HOUSE_MERCENARY:
                    houseNameVoice = HouseOrdos;
                    break;
                default:
                    houseNameVoice = HouseHarkonnen;
                    break;
            }
            lngVoice[houseNameVoice*NUM_HOUSES+VoiceNum] = std::move(configuredName);
        }

        double playbackRate = 1.0;
        double gain = 1.0;
        bool applyVoiceEffect = false;
        const bool sardaukarVoice = factionIdentity == HOUSE_SARDAUKAR;
        const bool harkonnenCustomVoice = factionIdentity == HOUSE_REBELS
                                       || factionIdentity == HOUSE_KLESHMERSH;
        const bool feminineCustomVoice = factionIdentity == HOUSE_NEUTRAL
                                      || factionIdentity == HOUSE_WILDSPADE;
        if(tornieVoiceFx && (sardaukarVoice || harkonnenCustomVoice || feminineCustomVoice)) {
            playbackRate = sardaukarVoice ? 0.86 : (harkonnenCustomVoice ? 0.90 : 1.07);
            gain = sardaukarVoice ? 1.08 : (harkonnenCustomVoice ? 1.05 : 0.98);
            applyVoiceEffect = true;
        }
        if(house == HOUSE_CUSTOM && customHouseActive) {
            playbackRate = customHouse.voicePlaybackRate;
            gain = customHouse.voiceGain;
            applyVoiceEffect = playbackRate != 1.0 || gain != 1.0;
        }

        if(applyVoiceEffect) {
            for(auto voice = 0; voice < NUM_VOICE; ++voice) {
                const int voiceIndex = voice*NUM_HOUSES + VoiceNum;
                if(lngVoice[voiceIndex] != nullptr) {
                    lngVoice[voiceIndex] = pitchShiftChunk(lngVoice[voiceIndex].get(), playbackRate, gain);
                }
            }
        }
    }

    const auto bad_voice = std::find(lngVoice.cbegin(), lngVoice.cend(), nullptr);

    if (bad_voice != lngVoice.cend()) {
        THROW(std::runtime_error, "Not all voice sounds could be loaded: lngVoice[%d] == nullptr!", static_cast<int>(bad_voice - lngVoice.cbegin()));
    }

}


Mix_Chunk* SFXManager::getEnglishVoice(Voice_enum id, int house) const {
    if(id < 0 || id >= NUM_VOICE || house < 0 || house >= NUM_HOUSES)
        return nullptr;

    const size_t voiceIndex = static_cast<size_t>(id) * NUM_HOUSES + house;
    if(voiceIndex >= lngVoice.size())
        return nullptr;

    return lngVoice[voiceIndex].get();
}

void SFXManager::loadNonEnglishVoice(const std::string& languagePrefix) {
    if(ModManager::instance().isTornieFamilyContentActive() && pFileManager->exists("KLESHMERSH.VOC"))
        kleshmershNameVoice = getChunkFromFile("KLESHMERSH.VOC");
    lngVoice.clear();
    lngVoice.resize(NUM_VOICE);

    // "Harvester deployed"
    lngVoice[HarvesterDeployed] = getChunkFromFile(languagePrefix + "HARVEST.VOC");

    // "Unit deployed"
    lngVoice[UnitDeployed] = getChunkFromFile(languagePrefix + "DEPLOY.VOC");

    // "Unit launched"
    lngVoice[UnitLaunched] = getChunkFromFile(languagePrefix + "VEHICLE.VOC");

    // "Contruction complete"
    lngVoice[ConstructionComplete] = getChunkFromFile(languagePrefix + "CONST.VOC");

    // "Vehicle repaired"
    lngVoice[VehicleRepaired] = getChunkFromFile(languagePrefix + "REPAIR.VOC");

    // "Frigate has arrived"
    lngVoice[FrigateHasArrived] = getChunkFromFile(languagePrefix + "FRIGATE.VOC");

    // "Your mission is complete" (No non-english voc available)
    lngVoice[YourMissionIsComplete] = createEmptyChunk();

    // "You have failed your mission" (No non-english voc available)
    lngVoice[YouHaveFailedYourMission] = createEmptyChunk();

    // "Radar activated"/"Radar deactivated"
    lngVoice[RadarActivated] = getChunkFromFile(languagePrefix + "ON.VOC");
    lngVoice[RadarDeactivated] = getChunkFromFile(languagePrefix + "OFF.VOC");

    // "Bloom located"
    lngVoice[BloomLocated] = getChunkFromFile(languagePrefix + "BLOOM.VOC");

    // "Warning Wormsign": the "Wormsign" half is optional. FRENCH.PAK has no
    // FWORMY.VOC, so French says "Warning" alone; a missing or unreadable WORMY
    // file must never stop the game from starting (issue #129).
    lngVoice[WarningWormSign] = getChunkFromFile(languagePrefix + "WARNING.VOC");
    if(pFileManager->exists(languagePrefix + "WORMY.VOC")) {
        try {
            auto worm = getChunkFromFile(languagePrefix + "WORMY.VOC");
            lngVoice[WarningWormSign] = concat2Chunks(lngVoice[WarningWormSign].get(), worm.get());
        } catch(const std::runtime_error& e) {
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "Optional '%sWORMY.VOC' unavailable: %s",
                        languagePrefix.c_str(), e.what());
        }
    }

    // "Our base is under attack"
    lngVoice[BaseIsUnderAttack] = getChunkFromFile(languagePrefix + "ATTACK.VOC");

    // "Saboteur approaching"
    lngVoice[SaboteurApproaching] = getChunkFromFile(languagePrefix + "SABOT.VOC");

    // "Missile approaching"
    lngVoice[MissileApproaching] = getChunkFromFile(languagePrefix + "MISSILE.VOC");

        // "Yes Sir"
    lngVoice[YesSir] = getChunkFromFile(languagePrefix + "REPORT1.VOC");

    // "Reporting"
    lngVoice[Reporting] = getChunkFromFile(languagePrefix + "REPORT2.VOC");

    // "Acknowledged"
    lngVoice[Acknowledged] = getChunkFromFile(languagePrefix + "REPORT3.VOC");

    // "Affirmative"
    lngVoice[Affirmative] = getChunkFromFile(languagePrefix + "AFFIRM.VOC");

    // "Moving out"
    lngVoice[MovingOut] = getChunkFromFile(languagePrefix + "MOVEOUT.VOC");

    // "Infantry out"
    lngVoice[InfantryOut] = getChunkFromFile(languagePrefix + "OVEROUT.VOC");

    // "Somthing's under the sand"
    lngVoice[SomethingUnderTheSand] = getChunkFromFile("SANDBUG.VOC");

    // "House Atreides"
    lngVoice[HouseAtreides] = getChunkFromFile(languagePrefix + "ATRE.VOC");

    // "House Ordos"
    lngVoice[HouseOrdos] = getChunkFromFile(languagePrefix + "ORDOS.VOC");

    // "House Harkonnen"
    lngVoice[HouseHarkonnen] = getChunkFromFile(languagePrefix + "HARK.VOC");

    const auto bad_voice = std::find(lngVoice.cbegin(), lngVoice.cend(), nullptr);

    if (bad_voice != lngVoice.cend()) {
        THROW(std::runtime_error, "Not all voice sounds could be loaded: lngVoice[%d] == nullptr!", static_cast<int>(bad_voice - lngVoice.cbegin()));
    }

}

void SFXManager::loadSoundEffects() {
    soundChunk[Sound_PlaceStructure] = getChunkFromFile("EXDUD.VOC");
    soundChunk[Sound_ButtonClick] = getChunkFromFile("BUTTON.VOC");
    soundChunk[Sound_InvalidAction] = loadMixFromADL("DUNE1.ADL", 47);
    soundChunk[Sound_CreditsTick] = loadMixFromADL("DUNE1.ADL", 52, 4*MIX_MAX_VOLUME);
    soundChunk[Sound_CreditsDown] = loadMixFromADL("DUNE1.ADL", 52, 4*MIX_MAX_VOLUME);
    soundChunk[Sound_Tick] = loadMixFromADL("DUNE1.ADL", 38);
    soundChunk[Sound_RadarNoise] = getChunkFromFile("STATICP.VOC");
    soundChunk[Sound_ExplosionGas] = getChunkFromFile("EXGAS.VOC");
    soundChunk[Sound_ExplosionTiny] = getChunkFromFile("EXTINY.VOC");
    soundChunk[Sound_ExplosionSmall] = getChunkFromFile("EXSMALL.VOC");
    soundChunk[Sound_ExplosionMedium] = getChunkFromFile("EXMED.VOC");
    soundChunk[Sound_ExplosionLarge] = getChunkFromFile("EXLARGE.VOC");
    soundChunk[Sound_ExplosionStructure] = getChunkFromFile("CRUMBLE.VOC");
    soundChunk[Sound_WormAttack] = getChunkFromFile("WORMET3P.VOC");
    soundChunk[Sound_Gun] = getChunkFromFile("GUN.VOC");
    soundChunk[Sound_Rocket] = getChunkFromFile("ROCKET.VOC");
    soundChunk[Sound_Bloom] = getChunkFromFile("EXSAND.VOC");
    soundChunk[Sound_Scream1] = getChunkFromFile("VSCREAM1.VOC");
    soundChunk[Sound_Scream2] = getChunkFromFile("VSCREAM2.VOC");
    soundChunk[Sound_Scream3] = getChunkFromFile("VSCREAM3.VOC");
    soundChunk[Sound_Scream4] = getChunkFromFile("VSCREAM4.VOC");
    soundChunk[Sound_Scream5] = getChunkFromFile("VSCREAM5.VOC");
    soundChunk[Sound_Trumpet] = loadMixFromADL("DUNE1.ADL", 30);
    soundChunk[Sound_Drop] = loadMixFromADL("DUNE1.ADL", 24);
    soundChunk[Sound_Squashed] = getChunkFromFile("SQUISH2.VOC");
    soundChunk[Sound_MachineGun] = getChunkFromFile("GUNMULTI.VOC");
    soundChunk[Sound_Sonic] = loadMixFromADL("DUNE1.ADL", 43);
    soundChunk[Sound_RocketSmall] = getChunkFromFile("MISLTINP.VOC");

    soundChunk[Sound_CityTaxCollected] = DuneCitySounds::CreateTaxCollectedChunk();
    soundChunk[Sound_CityBudgetLow] = DuneCitySounds::CreateBudgetLowChunk();
    soundChunk[Sound_CityZoneBuilt] = DuneCitySounds::CreateZoneBuiltChunk();
    soundChunk[Sound_CityPowerShortage] = DuneCitySounds::CreatePowerOutageChunk();
    soundChunk[Sound_CityDisasterWarning] = DuneCitySounds::CreateDisasterWarningChunk();
    soundChunk[Sound_CityMilestone] = DuneCitySounds::CreateMilestoneChunk();
}

Mix_Chunk* SFXManager::getNonEnglishVoice(Voice_enum id, int house) const {
    if(id < 0 || id >= NUM_VOICE)
        return nullptr;

    if(id == HouseHarkonnen && kleshmershNameVoice
       && house >= 0 && house < NUM_HOUSES
       && getHouseFactionIdentity(static_cast<HOUSETYPE>(house)) == HOUSE_KLESHMERSH)
        return kleshmershNameVoice.get();
    return lngVoice[id].get();
}
