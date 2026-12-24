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

/// The house of "RAZOR_<letter>0<1-9>.INI", or HOUSE_INVALID.
HOUSETYPE houseOf(const std::string& name) {
    if(name.size() != 13) return HOUSE_INVALID;
    for(const HOUSETYPE house : kPlayableHouses) {
        const std::string pattern = filename(house, 1);
        bool same = name[8] >= '1' && name[8] <= '9';
        for(size_t i = 0; same && i < name.size(); ++i)
            same = i == 8 || std::toupper(static_cast<unsigned char>(name[i])) == pattern[i];
        if(same) return house;
    }
    return HOUSE_INVALID;
}

} // namespace

std::string filename(HOUSETYPE house, int mission) {
    if(mission < 1 || mission > kMissionCount
       || std::find(kPlayableHouses.begin(), kPlayableHouses.end(), house) == kPlayableHouses.end()) {
        throw std::invalid_argument("Invalid Razor Missions campaign mission");
    }
    std::string key = "RAZOR_x00.INI";
    key[6] = house == HOUSE_HARKONNEN ? 'H' : house == HOUSE_ATREIDES ? 'A' : house == HOUSE_ORDOS ? 'O'
        : house == HOUSE_FREMEN ? 'F' : 'S';
    key[8] = static_cast<char>('0' + mission);
    return key;
}

bool isCampaignFilename(const std::string& name) {
    return houseOf(name) != HOUSE_INVALID;
}

bool isLegacyFilename(const std::string& name) {
    std::string upper = name;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return std::toupper(c); });
    return upper.size() == 13 && upper.compare(0, 7, "RAZOR_M") == 0 && upper.compare(9, 4, ".INI") == 0;
}

int missionNumber(const std::string& name) {
    return isCampaignFilename(name) ? name[8] - '0' : 0;
}

bool available() {
    const auto paths = FileManager::getSearchPath();
    for(const HOUSETYPE house : kPlayableHouses) {
        for(int mission = 1; mission <= kMissionCount; ++mission) {
            const std::string file = filename(house, mission);
            if(std::none_of(paths.begin(), paths.end(), [&](const std::string& searchPath) {
                std::string path = searchPath + "/" + kMapDirectory + "/" + file;
                return getCaseInsensitiveFilename(path);
            })) return false;
        }
    }
    return true;
}

std::string missionName(const std::string& name) {
    const HOUSETYPE house = houseOf(name);
    return house == HOUSE_INVALID ? std::string()
        : fmt::sprintf(_("House %s, mission %d"), getHouseNameByNumber(house), missionNumber(name));
}

} // namespace RazorMissionsCampaign
