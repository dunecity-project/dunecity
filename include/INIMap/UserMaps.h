// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef USERMAPS_H
#define USERMAPS_H

#include <filesystem>
#include <string>
#include <vector>

/// The player's own maps: editor saves, exported and generated maps, and downloads.
///
/// They all go to "<user data>/maps/My maps/". They used to be divided over maps/singleplayer/ and
/// maps/multiplayer/; what is still there moves over the first time the folder is asked for.
namespace UserMaps {

/// The folder everything is saved to, ending in '/'; empty when it cannot be created.
std::string directory();

/// Every folder to list: directory(), and an old one that still holds maps because a move failed.
std::vector<std::string> directories();

/// Move everything in `from` to `to` and remove `from` once it is empty. Nothing is overwritten: a file whose name
/// is taken gets a number, unless it is the same map byte for byte.
void moveAll(const std::filesystem::path& from, const std::filesystem::path& to);

} // namespace UserMaps

#endif // USERMAPS_H
