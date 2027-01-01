// SPDX-License-Identifier: GPL-2.0-or-later
#include <INIMap/UserMaps.h>
#include <INIMap/MapCatalogue.h>

#include <misc/WebRuntime.h>
#include <misc/fnkdat.h>

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace UserMaps {
namespace {

constexpr const char* kSidecar = ".workshop.ini";

std::string userPath(const char* name) {
    char path[FILENAME_MAX];
    return fnkdat(name, path, sizeof(path), FNKDAT_USER | FNKDAT_CREAT) >= 0 ? path : "";
}

/// The profile's own maps folder, so that looking for an old folder does not create it.
fs::path oldFolder(const char* name) {
    const std::string maps = userPath("maps/");
    return maps.empty() ? fs::path() : fs::u8path(maps) / name;
}

fs::path withSuffix(const fs::path& path, const char* suffix) {
    fs::path result = path;
    result += suffix;
    return result;
}

bool sameBytes(const fs::path& a, const fs::path& b) {
    if(fs::file_size(a) != fs::file_size(b)) return false;
    std::ifstream first(a, std::ios::binary), second(b, std::ios::binary);
    return first && second && std::equal(std::istreambuf_iterator<char>(first), std::istreambuf_iterator<char>(), std::istreambuf_iterator<char>(second));
}

/// A name in `to` that neither a file nor its revision details occupy.
fs::path freeName(const fs::path& file, const fs::path& to) {
    fs::path target = to / file.filename();
    for(int number = 2; fs::exists(target) || fs::exists(withSuffix(target, kSidecar)); ++number)
        target = to / fs::u8path(file.stem().u8string() + " (" + std::to_string(number) + ")" + file.extension().u8string());
    return target;
}

} // namespace

void moveAll(const fs::path& from, const fs::path& to) {
    if(from.empty() || !fs::is_directory(from)) return;
    std::vector<fs::path> maps, others;
    for(const auto& entry : fs::directory_iterator(from)) {
        if(!entry.is_regular_file()) continue;
        const std::string name = entry.path().filename().u8string();
        if(!MapCatalogue::isMapFile(name)) { if(!fs::exists(from / fs::u8path(name.substr(0, name.size() - 13)))) others.push_back(entry.path()); }
        else (entry.path().extension() == ".ini" || entry.path().extension() == ".INI" ? maps : others).push_back(entry.path());
    }
    for(const auto& map : maps) {
        const fs::path details = withSuffix(map, kSidecar), taken = to / map.filename(), takenDetails = withSuffix(taken, kSidecar);
        const bool hasDetails = fs::exists(details);
        if(fs::exists(taken) && sameBytes(map, taken) && (!hasDetails || !fs::exists(takenDetails) || sameBytes(details, takenDetails))) {
            if(hasDetails && !fs::exists(takenDetails)) fs::rename(details, takenDetails);
            else if(hasDetails) fs::remove(details);
            fs::remove(map);
            continue;
        }
        // Details first. Stopped in between, they wait beside the name their map then takes.
        const fs::path target = !hasDetails && !fs::exists(taken) ? taken : freeName(map, to);
        if(hasDetails) fs::rename(details, withSuffix(target, kSidecar));
        fs::rename(map, target);
    }
    for(const auto& file : others) fs::rename(file, freeName(file, to));
    std::error_code notEmpty;
    fs::remove(from, notEmpty);
}

std::string directory() {
    static bool moved = false;
    const std::string path = userPath("maps/My maps/");
    if(path.empty() || moved) return path;
    moved = true;
    try {
        fs::create_directories(fs::u8path(path));
        bool any = false;
        for(const char* old : {"multiplayer", "singleplayer"}) {
            const fs::path from = oldFolder(old);
            if(from.empty() || !fs::is_directory(from)) continue;
            any = true;
            moveAll(from, fs::u8path(path));
        }
        if(any) WebRuntime::syncPersistentFiles();
    } catch(const std::exception& error) { SDL_Log("My maps: not every map could be moved: %s", error.what()); }
    return path;
}

std::vector<std::string> directories() {
    std::vector<std::string> result;
    if(const std::string path = directory(); !path.empty()) result.push_back(path);
    for(const char* old : {"multiplayer", "singleplayer"}) {
        std::error_code error;
        const fs::path folder = oldFolder(old);
        if(!folder.empty() && fs::is_directory(folder, error)) result.push_back(folder.u8string() + "/");
    }
    return result;
}

} // namespace UserMaps
