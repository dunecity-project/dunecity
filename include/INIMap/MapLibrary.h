// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MAPLIBRARY_H
#define MAPLIBRARY_H

#include <string>
#include <vector>

/// Every map the player can choose, with the tags that say what it is.
///
/// Bundled maps lie in data/maps/skirmish/<collection>/ and data/maps/campaigns/<campaign>/. Their tags are in
/// data/maps/tags.ini (scripts/map-tags.py), not in the map files: Dune Bench and the community catalogue pin
/// those files' SHA-256. The player's own maps stay in their profile and are read from the map itself.
namespace MapLibrary {

inline constexpr const char* kMyMaps = "My maps";
inline constexpr const char* kTournamentDuels = "Tournament duels";

struct Map {
    std::string path;
    std::string stem;           ///< file name without extension: what the play statistics call the map
    std::string title;          ///< as shown, in the player's language
    std::string collection;     ///< folder name; kMyMaps for the player's own
    std::string author;
    std::string mod;            ///< the mod it was made for
    std::string modLabel;       ///< that mod's name as shown
    std::string format;         ///< "1v1", "2v2", "3v3", "FFA" or empty
    std::string house;          ///< a mission's house, in the player's language
    std::string start;          ///< "mcv", "yard", "base", "city" or empty when unknown
    bool mission = false;
    bool needsMod = false;      ///< plays wrong without `mod`, so choosing it chooses the mod too
    int players = 0, width = 0, height = 0;
    int plays = 0, people = 0;  ///< custom games and distinct players, offline and online
    int stars = 0;              ///< 1-5 among the skirmish maps, 0 without statistics
    std::string search;         ///< lower-case text the search box looks in

    int extent() const { return width > height ? width : height; }
};

/// The bundled map folders that exist, in menu order. Paths end in '/'.
struct Folder { std::string path, name; bool mission; };
std::vector<Folder> bundledFolders();

/// Bundled maps first, then the active mod's own campaign, then the player's maps without the copies of bundled ones.
std::vector<Map> load();

/// A folder's name in the player's language.
std::string folderLabel(const std::string& collection);

/// What a side begins with, in the player's language; empty when unknown.
std::string startLabel(const std::string& start);

/// All words of `query` (any case) occur in the map's name, author, mod, folder, house, size, format or tags.
bool matches(const Map& map, const std::string& query);

/// Lower case for ASCII and Cyrillic, so a search finds either case.
std::string fold(const std::string& text);

/// Fetch today's play statistics in the background; load() uses them from the next time on.
void refreshPopularity();

} // namespace MapLibrary

#endif // MAPLIBRARY_H
