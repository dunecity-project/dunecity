#ifndef ALTERNATIVEMUSICPLAYER_H
#define ALTERNATIVEMUSICPLAYER_H

#include <FileClasses/music/SoundtrackPack.h>

#include <memory>

class AlternativeMusicPlayer final : public MusicPlayer {
public:
    /// \param modSoundtrack   folder of the pack if it is the active mod's. Such a pack is the whole soundtrack:
    ///                        songs outside the game repeat, and what it has no song for lets the current one play on.
    AlternativeMusicPlayer(std::unique_ptr<MusicPlayer> currentPlayer, SoundtrackPack pack, std::string modSoundtrack = "");
    ~AlternativeMusicPlayer() override;

    void changeMusic(MUSICTYPE musicType) override;
    void toggleSound() override;
    void setMusic(bool value, MUSICTYPE musicType = MUSIC_RANDOM) override;
    bool isMusicPlaying() override;
    void setMusicVolume(int newVolume) override;
    bool hasMusic(MUSICTYPE musicType) const override { return pack.trackCount(musicType) > 0; }
    std::string getModSoundtrack() const override { return modSoundtrack; }

private:
    void stop();

    std::unique_ptr<MusicPlayer> currentPlayer;
    SoundtrackPack pack;
    std::string modSoundtrack;
    Mix_Music* music = nullptr;
    bool usingCurrentPlayer = false;
};

// Also used when applying the on/off option: the original backend remains the fallback.
std::unique_ptr<MusicPlayer> createMusicPlayer();

// Changes to the soundtrack of the mod that has just been activated, or back, and goes on with the same occasion.
void updateMusicPlayerForActiveMod();

#endif // ALTERNATIVEMUSICPLAYER_H
