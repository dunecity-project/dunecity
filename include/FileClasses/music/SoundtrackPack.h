#ifndef SOUNDTRACKPACK_H
#define SOUNDTRACKPACK_H

#include <FileClasses/music/MusicPlayer.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Music from files: either the player's own (music/dune2-remake) or the active mod's (its data/music).
class SoundtrackPack {
public:
    /// \param shared  another folder for the tracks that are not in this one, or empty
    static std::optional<SoundtrackPack> load(const std::filesystem::path& directory, const std::filesystem::path& shared = {});
    static std::optional<SoundtrackPack> loadInstalled();
    static const char* slotName(MUSICTYPE slot);

    std::size_t trackCount(MUSICTYPE slot) const;
    // nullptr means the caller must use the current soundtrack for this slot.
    const std::string* trackFor(MUSICTYPE slot, std::size_t selection) const;
    std::string creditText() const;

    std::string name;
    std::string author;
    std::string youtube;
    std::string playOnce; ///< The one slot outside the game whose music is not repeated.

private:
    std::array<std::vector<std::string>, MUSIC_NUM_MUSIC_TYPES> tracks;
};

#endif // SOUNDTRACKPACK_H
