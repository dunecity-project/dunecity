#include <FileClasses/music/AlternativeMusicPlayer.h>
#include <FileClasses/FileManager.h>
#include <FileClasses/HeadlessAssets.h>
#include <FileClasses/TextManager.h>

#include <FileClasses/music/ADLPlayer.h>
#include <FileClasses/music/DirectoryPlayer.h>
#include <FileClasses/music/XMIPlayer.h>
#include <globals.h>
#include <mmath.h>

#include <stdexcept>
#include <utility>

AlternativeMusicPlayer::AlternativeMusicPlayer(std::unique_ptr<MusicPlayer> player, SoundtrackPack soundtrack,
                                               std::string modFolder, std::string key)
    : MusicPlayer(player->isMusicOn(), player->getMusicVolume()),
      currentPlayer(std::move(player)), pack(std::move(soundtrack)),
      modSoundtrack(std::move(modFolder)),
      soundtrackKey(key.empty() ? (modSoundtrack.empty() ? "alternative" : "pack:" + modSoundtrack) : std::move(key)) {
    currentPlayer->setMusic(false);
    Mix_Init(MIX_INIT_OGG | MIX_INIT_MP3 | MIX_INIT_FLAC);
}

AlternativeMusicPlayer::~AlternativeMusicPlayer() {
    stop();
    Mix_Quit();
}

void AlternativeMusicPlayer::stop() {
    if(usingCurrentPlayer) {
        currentPlayer->setMusic(false);
        usingCurrentPlayer = false;
    }
    if(music != nullptr) {
        Mix_HaltMusic();
        Mix_FreeMusic(music);
        music = nullptr;
    }
}

void AlternativeMusicPlayer::playPackTrack(MUSICTYPE musicType, std::size_t index) {
    stop();
    currentMusicType = musicType;

    const auto count = pack.trackCount(musicType);
    const auto* filename = count == 0 ? nullptr : pack.trackFor(musicType, index);
    if(filename != nullptr) {
        const bool inGame = musicType == MUSIC_PEACE || musicType == MUSIC_ATTACK || musicType == MUSIC_RANDOM;
        const int loops = !modSoundtrack.empty() && !inGame && pack.playOnce != SoundtrackPack::slotName(musicType) ? -1 : 0;
        music = Mix_LoadMUS(filename->c_str());
        if(music != nullptr && Mix_PlayMusic(music, loops) == 0) {
            lastPackSlot = musicType;
            lastPackIndex = static_cast<int>(index % count);
            thisMusicID = lastPackIndex;
            if(musicType == MUSIC_ATTACK) {
                waitingForAmbientAfterAttack = true;
                ambientCooldownTrackActive = false;
            } else if(musicType == MUSIC_PEACE) {
                ambientCooldownTrackActive = waitingForAmbientAfterAttack;
                waitingForAmbientAfterAttack = false;
            } else {
                waitingForAmbientAfterAttack = false;
                ambientCooldownTrackActive = false;
            }
            Mix_VolumeMusic(musicVolume);
            SDL_Log("Alternative soundtrack: slot=%s file=%s", SoundtrackPack::slotName(musicType), filename->c_str());
            return;
        }
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Cannot play alternative soundtrack %s: %s; using current soundtrack",
                    filename->c_str(), Mix_GetError());
        stop();
    }

    SDL_Log("Alternative soundtrack fallback: slot=%s backend=%s",
            SoundtrackPack::slotName(musicType), settings.audio.musicType.c_str());
    usingCurrentPlayer = true;
    currentPlayer->setMusic(true, musicType == MUSIC_CREDITS ? MUSIC_MENU : musicType);
}

void AlternativeMusicPlayer::changeMusic(MUSICTYPE musicType) {
    if(!modSoundtrack.empty() && !hasMusic(musicType)
       && (musicType == MUSIC_ATTACK || musicType == MUSIC_GAMESTAT || musicType == MUSIC_MEANWHILE)) {
        if(isMusicPlaying()) return;
        musicType = MUSIC_PEACE;
    }
    if(!musicOn || (currentMusicType == musicType && isMusicPlaying())) return;

    // After a combat track ends, let at least one full ambient track play before combat music can restart.
    if(musicType == MUSIC_ATTACK) {
        if(currentMusicType == MUSIC_PEACE && ambientCooldownTrackActive && isMusicPlaying()) {
            return;
        }
        if(currentMusicType == MUSIC_PEACE && !isMusicPlaying()) {
            ambientCooldownTrackActive = false;
        }
    } else if(musicType != MUSIC_PEACE) {
        waitingForAmbientAfterAttack = false;
        ambientCooldownTrackActive = false;
    }

    const auto count = pack.trackCount(musicType);
    std::size_t selection = 0;
    if(musicType == MUSIC_PEACE && count > 0) {
        selection = ambientTracks.next(count, [](std::size_t limit) {
            return static_cast<std::size_t>(getRandomInt(0, static_cast<int>(limit) - 1));
        });
    } else if(count > 0) {
        selection = static_cast<std::size_t>(getRandomInt(0, static_cast<int>(count) - 1));
        if(count > 1 && lastPackSlot == musicType && static_cast<int>(selection) == lastPackIndex) {
            selection = (selection + 1) % count;
        }
    }
    playPackTrack(musicType, selection);
}

void AlternativeMusicPlayer::nextTrack() {
    if(!musicOn) return;
    waitingForAmbientAfterAttack = false;
    ambientCooldownTrackActive = false;
    if(usingCurrentPlayer) {
        currentPlayer->nextTrack();
        return;
    }

    MUSICTYPE target = currentMusicType;
    if(target != MUSIC_PEACE && target != MUSIC_ATTACK && target != MUSIC_RANDOM) {
        target = MUSIC_PEACE;
    }
    if(!modSoundtrack.empty() && !hasMusic(target)) {
        target = MUSIC_PEACE;
    }

    const auto count = pack.trackCount(target);
    if(count == 0) {
        currentPlayer->nextTrack();
        return;
    }

    const std::size_t nextIndex = target == MUSIC_PEACE
        ? ambientTracks.next(count, [](std::size_t limit) {
            return static_cast<std::size_t>(getRandomInt(0, static_cast<int>(limit) - 1));
        })
        : (lastPackSlot == target && lastPackIndex >= 0 && count > 1)
            ? (static_cast<std::size_t>(lastPackIndex) + 1) % count
            : static_cast<std::size_t>(getRandomInt(0, static_cast<int>(count) - 1));
    playPackTrack(target, nextIndex);
}

void AlternativeMusicPlayer::toggleSound() {
    setMusic(!musicOn, MUSIC_PEACE);
}

void AlternativeMusicPlayer::setMusic(bool value, MUSICTYPE musicType) {
    musicOn = value;
    if(value) changeMusic(musicType);
    else stop();
}

bool AlternativeMusicPlayer::isMusicPlaying() {
    return musicOn && (usingCurrentPlayer ? currentPlayer->isMusicPlaying()
                                        : music != nullptr && Mix_PlayingMusic() != 0);
}

void AlternativeMusicPlayer::setMusicVolume(int newVolume) {
    MusicPlayer::setMusicVolume(newVolume);
    currentPlayer->setMusicVolume(musicVolume);
    Mix_VolumeMusic(musicVolume);
}

namespace {
struct ResolvedSoundtrack {
    std::string key;
    std::string folder;
    std::string sharedFolder;
    bool wholeSoundtrack = false;
    bool useInstalledAlternative = false;
};

std::string tr(const char* text) {
    return pTextManager != nullptr ? _(text) : std::string(text);
}

ResolvedSoundtrack resolvePackById(const std::string& id) {
    if(id == "classic") {
        return {"classic:" + settings.audio.musicType, "", "", false, false};
    }
    if(id == "sega") {
        const std::string folder = FileManager::getModDataDirectory("TournamentEdition", "music");
        const std::string shared = FileManager::getModDataDirectory("Razor", "music");
        if(!folder.empty() && !shared.empty()) {
            return {"pack:" + folder, folder, shared, true, false};
        }
    }
    if(id == "razor") {
        const std::string folder = FileManager::getModDataDirectory("Razor", "music");
        if(!folder.empty()) {
            return {"pack:" + folder, folder, "", true, false};
        }
    }
    if(id == "razor_cd") {
        const std::string folder = FileManager::getModDataDirectory("Razor", "music_cd");
        if(!folder.empty()) {
            return {"pack:" + folder, folder, "", true, false};
        }
    }
    if(id == "full_version") {
        const std::string folder = FileManager::getModDataDirectory("FullVersion", "music");
        const std::string shared = FileManager::getModDataDirectory("Razor", "music");
        if(!folder.empty() && !shared.empty()) {
            return {"pack:" + folder, folder, shared, true, false};
        }
    }
    if(id == "alternative") {
        return {"alternative", "", "", false, true};
    }

    // Empty ("Mod default") or unavailable id: follow the active mod's own soundtrack, then fallback.
    const std::string cd = settings.audio.cdSoundtrack ? FileManager::getActiveModDataDirectory("music_cd") : "";
    const std::string modFolder = !cd.empty() ? cd : FileManager::getActiveModDataDirectory("music");
    if(!modFolder.empty()) {
        const std::string shared = FileManager::getSharedContentMod();
        const std::string sharedFolder = shared.empty() ? "" : FileManager::getModDataDirectory(shared, "music");
        return {"pack:" + modFolder, modFolder, sharedFolder, true, false};
    }
    if(settings.audio.alternativeSoundtrack) {
        return {"alternative", "", "", false, true};
    }
    return {"classic:" + settings.audio.musicType, "", "", false, false};
}
}

std::vector<SoundtrackChoice> availableSoundtracks() {
    std::vector<SoundtrackChoice> choices;
    choices.push_back({"", tr("Mod default")});
    choices.push_back({"classic", tr("Classic PC")});
    const std::string razorMusic = FileManager::getModDataDirectory("Razor", "music");
    if(!FileManager::getModDataDirectory("TournamentEdition", "music").empty() && !razorMusic.empty()) {
        choices.push_back({"sega", tr("Sega Mega Drive")});
    }
    if(!razorMusic.empty()) {
        choices.push_back({"razor", tr("Razor Mega Drive")});
    }
    if(!FileManager::getModDataDirectory("Razor", "music_cd").empty()) {
        choices.push_back({"razor_cd", tr("Razor CD")});
    }
    if(!FileManager::getModDataDirectory("FullVersion", "music").empty() && !razorMusic.empty()) {
        choices.push_back({"full_version", tr("Full Version")});
    }
    if(auto alt = SoundtrackPack::loadInstalled()) {
        choices.push_back({"alternative", alt->name});
    }
    return choices;
}

std::unique_ptr<MusicPlayer> createMusicPlayer() {
    if(HeadlessAssets::enabled()) return std::make_unique<ADLPlayer>();
    std::unique_ptr<MusicPlayer> player;
    if(settings.audio.musicType == "directory") player = std::make_unique<DirectoryPlayer>();
    else if(settings.audio.musicType == "adl") player = std::make_unique<ADLPlayer>();
    else if(settings.audio.musicType == "xmi") player = std::make_unique<XMIPlayer>();
    else throw std::runtime_error("Invalid music type: " + settings.audio.musicType);
    SDL_Log("Starting %s music player...", settings.audio.musicType.c_str());

    const ResolvedSoundtrack resolved = resolvePackById(settings.audio.soundtrack);
    if(!resolved.folder.empty()) {
        if(auto pack = SoundtrackPack::load(std::filesystem::u8path(resolved.folder),
                                            std::filesystem::u8path(resolved.sharedFolder))) {
            SDL_Log("Using soundtrack pack: %s (%s)", pack->name.c_str(), resolved.folder.c_str());
            return std::make_unique<AlternativeMusicPlayer>(std::move(player), std::move(*pack),
                                                            resolved.wholeSoundtrack ? resolved.folder : "",
                                                            resolved.key);
        }
    }

    if(resolved.useInstalledAlternative) {
        if(auto pack = SoundtrackPack::loadInstalled()) {
            SDL_Log("Using alternative soundtrack: %s by %s", pack->name.c_str(), pack->author.c_str());
            return std::make_unique<AlternativeMusicPlayer>(std::move(player), std::move(*pack), "", "alternative");
        }
        SDL_Log("Alternative soundtrack is not installed; using current soundtrack");
    }
    return player;
}

void updateMusicPlayerForActiveMod() {
    if(musicPlayer == nullptr || HeadlessAssets::enabled()) return;
    const ResolvedSoundtrack resolved = resolvePackById(settings.audio.soundtrack);
    if(musicPlayer->getSoundtrackKey() == resolved.key) return;

    const MUSICTYPE occasion = musicPlayer->getCurrentMusicType();
    const int currentVolume = musicPlayer->getMusicVolume();
    musicPlayer.reset();
    musicPlayer = createMusicPlayer();
    musicPlayer->setMusicVolume(currentVolume);
    musicPlayer->changeMusic(occasion);
}
