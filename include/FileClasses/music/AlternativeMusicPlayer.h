#ifndef ALTERNATIVEMUSICPLAYER_H
#define ALTERNATIVEMUSICPLAYER_H

#include <FileClasses/music/SoundtrackPack.h>
#include <FileClasses/music/TrackShuffleBag.h>

#include <memory>
#include <string>
#include <vector>

struct SoundtrackChoice {
    std::string id;    ///< Persisted in Dune City.ini [Audio] Soundtrack (empty = active mod default).
    std::string label; ///< Display label for menus.
};

class AlternativeMusicPlayer final : public MusicPlayer {
public:
    /// \param modSoundtrack   folder of a full soundtrack pack (mod default or bundled Sega/Razor pack).
    ///                        Such a pack is the whole soundtrack: songs outside the game repeat, and
    ///                        occasions without a song let the current one play on.
    /// \param soundtrackKey   unique key returned by getSoundtrackKey() for change detection.
    AlternativeMusicPlayer(std::unique_ptr<MusicPlayer> currentPlayer, SoundtrackPack pack,
                           std::string modSoundtrack = "", std::string soundtrackKey = "");
    ~AlternativeMusicPlayer() override;

    void changeMusic(MUSICTYPE musicType) override;
    void nextTrack() override;
    void toggleSound() override;
    void setMusic(bool value, MUSICTYPE musicType = MUSIC_RANDOM) override;
    bool isMusicPlaying() override;
    void setMusicVolume(int newVolume) override;
    bool hasMusic(MUSICTYPE musicType) const override { return pack.trackCount(musicType) > 0; }
    std::string getModSoundtrack() const override { return modSoundtrack; }
    std::string getSoundtrackKey() const override { return soundtrackKey; }

private:
    void stop();
    void playPackTrack(MUSICTYPE musicType, std::size_t index);

    std::unique_ptr<MusicPlayer> currentPlayer;
    SoundtrackPack pack;
    std::string modSoundtrack;
    std::string soundtrackKey;
    Mix_Music* music = nullptr;
    bool usingCurrentPlayer = false;
    MUSICTYPE lastPackSlot = MUSIC_RANDOM;
    int lastPackIndex = -1;
    TrackShuffleBag ambientTracks;
    bool waitingForAmbientAfterAttack = false;
    bool ambientCooldownTrackActive = false;
};

/// Returns every soundtrack available in this installation, starting with Mod default ("") and Classic PC ("classic").
std::vector<SoundtrackChoice> availableSoundtracks();

// Also used when applying the on/off option: the original backend remains the fallback.
std::unique_ptr<MusicPlayer> createMusicPlayer();

// Changes to the soundtrack selected by settings or the active mod, and goes on with the same occasion.
void updateMusicPlayerForActiveMod();

#endif // ALTERNATIVEMUSICPLAYER_H
