// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef RAZORMISSIONSCAMPAIGN_H
#define RAZORMISSIONSCAMPAIGN_H

#include <misc/Translation.h>
#include <DataTypes.h>
#include <array>
#include <string>

/// The Sega campaigns: ROM hacks of the Mega Drive's Dune, converted by scripts/import-razor-missions.py. The five
/// sets of the "Dune Razor Missions" series (Razor, Ti_, Zenon) have 17 campaigns of nine missions, played with the
/// Razor mod's units; the Full Version (M3tro) has five, played with its own mod's.
namespace RazorMissionsCampaign {

inline constexpr int kMissionCount = 9;     ///< per house

/// One hack: a set of campaigns, one per house.
struct Set {
    const char* prefix;                 ///< of its mission files
    const char* directory;              ///< of its mission files, relative to each data search path
    const char* mod;                    ///< whose units and rules it is played with
    const char* name;
    const char* menuName;
    const char* description;
    std::array<HOUSETYPE, 5> houses;    ///< HOUSE_INVALID fills the unused places
};

/// The order is that of the tables in RazorAIRomData.h and of SETS in scripts/import-razor-missions.py.
inline constexpr std::array<Set, 7> kSets = {{
    {"RAZOR", "maps/campaigns/Razor Missions", "Razor", "Razor Missions", N_("Razor Missions"), N_("Five new campaigns, in the style of\nCommand & Conquer."),
        {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_FREMEN, HOUSE_SARDAUKAR}},
    {"RAZOR2", "maps/campaigns/Razor Missions 2", "Razor", "Razor Missions 2", N_("Missions 2"), N_("The sequel: hunt the Sardaukar conspiracy\nacross long and very large maps."),
        {HOUSE_ATREIDES, HOUSE_HARKONNEN, HOUSE_INVALID, HOUSE_INVALID, HOUSE_INVALID}},
    {"RAZORO", "maps/campaigns/Razor Origins", "Razor", "Razor Missions Origins", N_("Origins"), N_("The campaigns of the original game,\nagainst much stronger enemy bases."),
        {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_INVALID, HOUSE_INVALID}},
    {"RAZORD", "maps/campaigns/Razor Dynasty", "Razor", "Razor Missions Dynasty", N_("Dynasty"), N_("Maps from Dune II on DOS, with little\nrock to build on."),
        {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_INVALID, HOUSE_INVALID}},
    {"RAZORR", "maps/campaigns/Razor Remix", "Razor", "Razor Missions Remix", N_("Remix"), N_("Four more campaigns, against bases that\nare large from the first mission."),
        {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_FREMEN, HOUSE_INVALID}},
    {"FULLV", "maps/campaigns/Full Version", "FullVersion", "Dune Full Version", N_("Full Version"), N_("Five campaigns by M3tro, with new units\nsuch as the Annihilator and the SU-33."),
        {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_FREMEN, HOUSE_SARDAUKAR}},
    {"SEGA", "maps/campaigns/Sega 1993", "SegaOriginal", "Sega Original (1993)", N_("Sega 1993"), N_("The unmodified 1993 Sega Mega Drive\ncampaigns for Atreides, Ordos and Harkonnen."),
        {HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_HARKONNEN, HOUSE_INVALID, HOUSE_INVALID}},
}};

/// Whether a set has a campaign for this house.
bool hasHouse(int set, HOUSETYPE house);

/// Stable scenario filename key: "RAZOR_H01.INI" .. "RAZOR_S09.INI", "RAZOR2_A01.INI" and so on.
std::string filename(HOUSETYPE house, int mission, int set = 0);

/// True for the 198 mission files (case-insensitive).
bool isCampaignFilename(const std::string& filename);

/// The place in kSets of a mission file; 0 for any other name.
int setOf(const std::string& filename);

/// "RAZOR_M01.INI" .. "RAZOR_M10.INI", the maps DuneCity 1.0.893 and earlier called Razor
/// Missions. They are gone; saved games on them still load and end in the menu.
bool isLegacyFilename(const std::string& filename);

/// Returns 1..kMissionCount for a campaign filename, or 0 otherwise.
int missionNumber(const std::string& filename);

/// True when all mission maps of a set are present on disk.
bool available(int set = 0);

/// "House Fremen, mission 2", or "Origins: House Ordos, mission 2" outside the first set, for a campaign
/// filename, or nothing. The hack's missions have no titles. In the player's language unless localized is false.
std::string missionName(const std::string& filename, bool localized = true);

} // namespace RazorMissionsCampaign

#endif // RAZORMISSIONSCAMPAIGN_H
