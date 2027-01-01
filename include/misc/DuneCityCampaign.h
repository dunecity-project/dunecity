// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef DUNECITYCAMPAIGN_H
#define DUNECITYCAMPAIGN_H

#include <DataTypes.h>
#include <string>
#include <utility>

class INIFile;

namespace DuneCityCampaign {

inline constexpr HOUSETYPE kHouse = HOUSE_ATREIDES;
inline constexpr const char* kMod = "dunecity";
inline constexpr const char* kMapDirectory = "maps/campaigns/DuneCity";
/// Missions played on maps that are also offered as skirmish maps.
inline constexpr const char* kCityMapDirectory = "maps/skirmish/City maps";

// A map value the campaign replaces, leaving the same map unchanged in custom games.
struct Setting {
    const char* section = nullptr;
    const char* key = nullptr;
    const char* value = nullptr;
};

struct Mission {
    const char* file;
    // Standalone maps have no [BRIEFING]. Keep their campaign setup out of custom games.
    const char* title = nullptr;
    const char* briefing = nullptr;
    const char* playerSection = nullptr;
    const char* directory = kMapDirectory;
    const Setting* settings = nullptr; // Ends with an empty Setting.
};

// The saved scenario name is a stable campaign + mission key, not the map's display name.
// DCITY_M01..16 remain the original alternating sequence for existing saves and replays.
struct Campaign {
    char code;
    const char* name;
    const char* description;
    const Mission* maps;
    int count;

    std::string filename(int mission) const;
    bool available() const;
};

extern const Campaign campaigns[3];
extern const Campaign legacy;
const Campaign* find(const std::string& filename);
inline bool isCampaignFilename(const std::string& filename) { return find(filename) != nullptr; }
const Mission* mapFor(const std::string& filename);
void applySettings(const std::string& filename, INIFile& map);
std::string missionName(const std::string& filename);

/// The planet's regions taken by a win, as [first, last) indices in conquest order.
inline std::pair<int, int> conquestRange(int mission, int regions, int count) {
    return {regions * (mission - 1) / count, regions * mission / count};
}

} // namespace DuneCityCampaign

#endif // DUNECITYCAMPAIGN_H
