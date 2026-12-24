// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RAZORMISSIONSCAMPAIGN_H
#define RAZORMISSIONSCAMPAIGN_H

#include <DataTypes.h>
#include <array>
#include <string>

/// The Mega Drive hack "Razor Missions" (Razor, Ti_, Zenon): nine missions for each of five
/// houses, converted from the hack by scripts/import-razor-missions.py and played with the
/// Razor mod's units.
namespace RazorMissionsCampaign {

inline constexpr const char* kMod = "Razor";
inline constexpr const char* kMapDirectory = "maps/singleplayer";
inline constexpr const char* kName = "Razor Missions";
inline constexpr int kMissionCount = 9;     ///< per house

/// The five houses, each with its own campaign.
inline constexpr std::array<HOUSETYPE, 5> kPlayableHouses = {
    HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_FREMEN, HOUSE_SARDAUKAR
};

/// Stable scenario filename key: "RAZOR_H01.INI" .. "RAZOR_S09.INI".
std::string filename(HOUSETYPE house, int mission);

/// True for the 45 mission files (case-insensitive).
bool isCampaignFilename(const std::string& filename);

/// "RAZOR_M01.INI" .. "RAZOR_M10.INI", the maps DuneCity 1.0.893 and earlier called Razor
/// Missions. They are gone; saved games on them still load and end in the menu.
bool isLegacyFilename(const std::string& filename);

/// Returns 1..kMissionCount for a campaign filename, or 0 otherwise.
int missionNumber(const std::string& filename);

/// True when all 45 mission maps are present on disk.
bool available();

/// "House Fremen, mission 2" for a campaign filename, or nothing. The hack's missions have no titles.
std::string missionName(const std::string& filename);

} // namespace RazorMissionsCampaign

#endif // RAZORMISSIONSCAMPAIGN_H
