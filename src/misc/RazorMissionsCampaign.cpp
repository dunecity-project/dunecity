// SPDX-License-Identifier: GPL-2.0-or-later
#include <misc/RazorMissionsCampaign.h>

#include <FileClasses/FileManager.h>
#include <globals.h>
#include <misc/FileSystem.h>
#include <misc/format.h>
#include <sand.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <FileClasses/TextManager.h>

namespace RazorMissionsCampaign {

namespace {

struct Key {
    int set = 0;
    HOUSETYPE house = HOUSE_INVALID;
    int mission = 0;
};

/// The parts of "<prefix>_<letter>0<1-9>.INI"; no house for any other name.
Key parse(const std::string& name) {
    std::string upper = name;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return std::toupper(c); });
    for(size_t set = 0; set < kSets.size(); ++set) {
        const size_t digit = std::string(kSets[set].prefix).size() + 3;
        if(upper.size() != digit + 5 || upper[digit] < '1' || upper[digit] > '9') continue;
        const int mission = upper[digit] - '0';
        for(const HOUSETYPE house : kSets[set].houses) {
            if(house != HOUSE_INVALID && upper == filename(house, mission, static_cast<int>(set)))
                return {static_cast<int>(set), house, mission};
        }
    }
    return {};
}

} // namespace

bool hasHouse(int set, HOUSETYPE house) {
    const auto& houses = kSets.at(set).houses;
    return house != HOUSE_INVALID && std::find(houses.begin(), houses.end(), house) != houses.end();
}

std::string filename(HOUSETYPE house, int mission, int set) {
    if(mission < 1 || mission > kMissionCount || !hasHouse(set, house))
        throw std::invalid_argument("Invalid Razor Missions campaign mission");
    const char letter = house == HOUSE_HARKONNEN ? 'H' : house == HOUSE_ATREIDES ? 'A' : house == HOUSE_ORDOS ? 'O'
        : house == HOUSE_FREMEN ? 'F' : 'S';
    return std::string(kSets[set].prefix) + '_' + letter + '0' + std::to_string(mission) + ".INI";
}

bool isCampaignFilename(const std::string& name) {
    return parse(name).house != HOUSE_INVALID;
}

int setOf(const std::string& name) {
    return parse(name).set;
}

bool isLegacyFilename(const std::string& name) {
    std::string upper = name;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return std::toupper(c); });
    return upper.size() == 13 && upper.compare(0, 7, "RAZOR_M") == 0 && upper.compare(9, 4, ".INI") == 0;
}

int missionNumber(const std::string& name) {
    return parse(name).mission;
}

bool available(int set) {
    const auto paths = FileManager::getSearchPath();
    for(const HOUSETYPE house : kSets.at(set).houses) {
        if(house == HOUSE_INVALID) continue;
        for(int mission = 1; mission <= kMissionCount; ++mission) {
            const std::string file = filename(house, mission, set);
            if(std::none_of(paths.begin(), paths.end(), [&](const std::string& searchPath) {
                std::string path = searchPath + "/" + kSets[set].directory + "/" + file;
                return getCaseInsensitiveFilename(path);
            })) return false;
        }
    }
    return true;
}

std::string missionName(const std::string& name, bool localized) {
    const Key key = parse(name);
    if(key.house == HOUSE_INVALID) return {};
    const std::string mission = localized
        ? fmt::sprintf(_("House %s, mission %d"), getLocalizedHouseName(key.house), key.mission)
        : fmt::sprintf("House %s, mission %d", getHouseNameByNumber(key.house), key.mission);
    return key.set == 0 ? mission : (localized ? _(kSets[key.set].menuName) : std::string(kSets[key.set].menuName)) + ": " + mission;
}

} // namespace RazorMissionsCampaign
