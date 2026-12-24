// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RAZORMISSIONSCAMPAIGN_H
#define RAZORMISSIONSCAMPAIGN_H

#include <DataTypes.h>
#include <array>
#include <string>

namespace RazorMissionsCampaign {

inline constexpr const char* kMod = "vanilla";
inline constexpr const char* kMapDirectory = "maps/singleplayer";
inline constexpr const char* kName = "Razor Missions";
inline constexpr int kMissionCount = 10;

/// The five houses playable in the Razor Missions campaign.
inline constexpr std::array<HOUSETYPE, 5> kPlayableHouses = {
    HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_FREMEN, HOUSE_SARDAUKAR
};

/// Stable scenario filename key ("RAZOR_M01.INI" .. "RAZOR_M10.INI").
std::string filename(int mission);

/// True for "RAZOR_M01.INI" .. "RAZOR_M10.INI" (case-insensitive).
bool isCampaignFilename(const std::string& filename);

/// Returns 1..kMissionCount for a Razor Missions filename, or 0 otherwise.
int missionNumber(const std::string& filename);

/// True when all 10 campaign mission maps are present on disk.
bool available();

/// Reads [BRIEFING] Name for a Razor Missions scenario filename.
std::string missionName(const std::string& filename);

} // namespace RazorMissionsCampaign

#endif // RAZORMISSIONSCAMPAIGN_H
