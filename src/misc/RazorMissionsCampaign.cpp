// SPDX-License-Identifier: GPL-2.0-or-later
#include <misc/RazorMissionsCampaign.h>

#include <FileClasses/FileManager.h>
#include <FileClasses/INIFile.h>
#include <globals.h>
#include <misc/FileSystem.h>

#include <cctype>
#include <stdexcept>

namespace RazorMissionsCampaign {

std::string filename(int mission) {
    if(mission < 1 || mission > kMissionCount) {
        throw std::invalid_argument("Invalid Razor Missions campaign mission");
    }
    std::string key = "RAZOR_M00.INI";
    key[7] = static_cast<char>('0' + mission / 10);
    key[8] = static_cast<char>('0' + mission % 10);
    return key;
}

int missionNumber(const std::string& name) {
    if(name.size() != 13) return 0;
    const auto upper = [&](size_t i) { return std::toupper(static_cast<unsigned char>(name[i])); };
    constexpr char pattern[] = "RAZOR_M00.INI";
    for(size_t i = 0; i < name.size(); ++i) {
        if((i < 7 || i > 8) && upper(i) != pattern[i]) return 0;
    }
    if(name[7] < '0' || name[7] > '9' || name[8] < '0' || name[8] > '9') return 0;
    const int num = (name[7] - '0') * 10 + (name[8] - '0');
    return (num >= 1 && num <= kMissionCount) ? num : 0;
}

bool isCampaignFilename(const std::string& name) {
    return missionNumber(name) != 0;
}

bool available() {
    const auto paths = FileManager::getSearchPath();
    for(int mission = 1; mission <= kMissionCount; ++mission) {
        const std::string file = filename(mission);
        bool found = false;
        for(const auto& searchPath : paths) {
            std::string path = searchPath + "/" + kMapDirectory + "/" + file;
            if(getCaseInsensitiveFilename(path)) {
                found = true;
                break;
            }
        }
        if(!found) return false;
    }
    return true;
}

std::string missionName(const std::string& name) {
    if(!isCampaignFilename(name)) return {};
    try {
        auto file = pFileManager->openCampaignFile(name);
        INIFile ini(file.get());
        return ini.getStringValue("BRIEFING", "Name", "");
    } catch(const std::exception&) {
        return {};
    }
}

} // namespace RazorMissionsCampaign
