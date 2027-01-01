// SPDX-License-Identifier: GPL-2.0-or-later
#include <INIMap/MapLibrary.h>

#include <FileClasses/INIFile.h>
#include <FileClasses/TextManager.h>
#include <INIMap/CampaignMapLibrary.h>
#include <INIMap/MapCatalogue.h>
#include <INIMap/UserMaps.h>
#include <INIMap/MapMetadata.h>
#include <Network/ENetHttp.h>
#include <globals.h>
#include <misc/FileSystem.h>
#include <misc/Translation.h>
#include <misc/fnkdat.h>
#include <misc/string_util.h>
#include <mod/ModManager.h>
#include <sand.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <regex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace MapLibrary {

namespace {

/// Known folders in menu order; a new folder on disk is listed after them.
constexpr const char* kFolderOrder[] = {
    N_("Classic"), N_("Arenas"), N_("City maps"), N_("Tournament duels"), N_("Community"),
    N_("Remastered"), "DuneCity", "Sega 1993", "Full Version", "Razor Missions", "Razor Missions 2",
    "Razor Origins", "Razor Dynasty", "Razor Remix"
};

std::string bundledRoot() {
    const std::string data = getDuneLegacyDataDir();
    return existsFile(data + "/maps/tags.ini") ? data + "/maps/" : data + "/data/maps/";
}

/// Names the mods by what the player sees; reading a mod's description costs a file, so once per load().
using ModLabels = std::map<std::string, std::string>;
const std::string& modLabel(ModLabels& labels, const std::string& mod) {
    const auto [entry, added] = labels.emplace(mod, mod);
    if(added && ModManager::instance().modExists(mod)) entry->second = ModManager::instance().getModInfo(mod).displayName;
    return entry->second;
}

void indexForSearch(Map& map, ModLabels& labels, const std::string& keywords = "") {
    map.modLabel = modLabel(labels, map.mod);
    std::string text = map.title;
    for(const std::string& part : {map.stem, map.collection, folderLabel(map.collection), map.author, map.mod, map.modLabel,
                                   map.format, map.house, startLabel(map.start), keywords,
                                   std::to_string(map.width) + "x" + std::to_string(map.height),
                                   std::to_string(map.players) + "p", std::to_string(map.players) + " players",
                                   std::string(map.mission ? "mission campaign" : "skirmish")})
        text += ' ' + part;
    map.search = fold(text);
}

/// A map without an entry in tags.ini: one of the player's own, or a mission written out from the game data.
/// `category` is what told two copies apart before tags existed: content type and the mod a revision belongs to.
bool readMap(const std::string& path, Map& map, MapCatalogue::Copy& copy) {
    if(std::filesystem::file_size(path) > 1024 * 1024) return false;
    const std::string bytes = readCompleteFile(path);
    if(bytes.find('\0') != std::string::npos) return false;
    const INIFile ini(path);
    map.path = path;
    map.stem = getBasename(path, true);
    auto metadata = MapMetadata::read(ini, map.stem);
    if(metadata.width <= 0 || metadata.height <= 0 || metadata.players <= 0) return false;
    if(existsFile(path + ".workshop.ini")) {
        const INIFile sidecar(path + ".workshop.ini");
        metadata.name = sidecar.getStringValue("Workshop", "Name", metadata.name);
        metadata.version = sidecar.getIntValue("Workshop", "Version", metadata.version);
        metadata.dependency = MapMetadata::canonicalMod(sidecar.getStringValue("Workshop", "Mod", metadata.dependency));
    }
    map.players = metadata.players;
    map.width = metadata.width;
    map.height = metadata.height;
    map.mod = metadata.dependency;
    map.author = ini.getStringValue("BASIC", "Author", "");
    map.title = metadata.name;
    static const std::regex prefix(R"(^\d+[pP]\s*-\s*(\d+x\d+\s*-?\s*)?)"), format(R"(^(1v1|2v2|3v3|FFA)\s*-?\s*)");
    map.title = std::regex_replace(map.title, prefix, "");
    std::smatch found;
    if(std::regex_search(map.title, found, format)) {
        map.format = found[1];
        map.title = found.suffix();
    }
    if(map.title.empty()) map.title = map.stem;
    if(metadata.version > 1) map.title += " v" + std::to_string(metadata.version);
    copy = {map.stem, MapCatalogue::contentKey(bytes), metadata.version, metadata.mod + ":" + metadata.dependency};
    return true;
}

std::string userPopularityFile() {
    char path[FILENAME_MAX];
    return fnkdat("maps/popularity.txt", path, sizeof(path), FNKDAT_USER | FNKDAT_CREAT) >= 0 ? path : "";
}

/// Lines of "<games>\t<players>\t<map file name without extension>".
std::unordered_map<std::string, std::pair<int, int>> readPopularity(const std::string& path) {
    std::unordered_map<std::string, std::pair<int, int>> result;
    if(path.empty() || !existsFile(path)) return result;
    std::istringstream lines(readCompleteFile(path));
    for(std::string line; std::getline(lines, line);) {
        std::istringstream fields(line);
        int plays = 0, people = 0;
        std::string name;
        if(!(fields >> plays >> people) || plays <= 0) continue;
        std::getline(fields >> std::ws, name);
        if(!name.empty() && name.back() == '\r') name.pop_back();
        result[strToLower(name)] = {plays, people};
    }
    return result;
}

void rate(std::vector<Map>& maps) {
    auto popularity = readPopularity(userPopularityFile());
    if(popularity.empty()) popularity = readPopularity(bundledRoot() + "popularity.txt");
    // One person replaying a map must not make it popular: count at most five games per player.
    const auto score = [](const Map& map) { return std::min(map.plays, 5 * map.people); };
    std::vector<Map*> ranked;
    for(Map& map : maps) {
        const auto found = popularity.find(strToLower(map.stem));
        if(map.mission || found == popularity.end()) continue;
        map.plays = found->second.first;
        map.people = found->second.second;
        ranked.push_back(&map);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [&](const Map* a, const Map* b) { return score(*a) > score(*b); });
    for(size_t i = 0; i < ranked.size(); ++i) {
        const size_t percent = 100 * i / ranked.size();
        ranked[i]->stars = percent < 10 ? 5 : percent < 30 ? 4 : percent < 60 ? 3 : percent < 85 ? 2 : 1;
    }
}

/// The value of a JSON string starting after its opening quote; `at` ends after the closing one.
std::string jsonString(const std::string& json, size_t& at) {
    std::string out;
    while(at < json.size() && json[at] != '"') {
        if(json[at] != '\\') { out += json[at++]; continue; }
        if(++at >= json.size()) break;
        const char escape = json[at++];
        if(escape == 'u' && at + 4 <= json.size()) {
            const auto code = static_cast<unsigned>(std::strtoul(json.substr(at, 4).c_str(), nullptr, 16));
            at += 4;
            if(code < 0x80) out += static_cast<char>(code);
            else if(code < 0x800) { out += static_cast<char>(0xC0 | code >> 6); out += static_cast<char>(0x80 | (code & 63)); }
            else { out += static_cast<char>(0xE0 | code >> 12); out += static_cast<char>(0x80 | (code >> 6 & 63)); out += static_cast<char>(0x80 | (code & 63)); }
        } else out += escape == 'n' || escape == 't' || escape == 'r' ? ' ' : escape;
    }
    ++at;
    return out;
}

/// popular-maps.php: its all-time list is the last "entries" array, one flat object per map.
std::string popularityFromReport(const std::string& json) {
    const size_t list = json.rfind("\"entries\":[");
    if(list == std::string::npos) return "";
    std::ostringstream out;
    int count = 0;
    for(size_t at = list; (at = json.find("{\"map\":\"", at)) != std::string::npos;) {
        at += 8;
        std::string name = jsonString(json, at);
        const size_t end = json.find('}', at);
        if(end == std::string::npos) break;
        const std::string entry = json.substr(at, end - at);
        const auto number = [&](const char* key) {
            const size_t found = entry.find(key);
            return found == std::string::npos ? 0 : std::atoi(entry.c_str() + found + std::string(key).size());
        };
        const int plays = number("\"plays\":"), people = number("\"players\":");
        std::replace_if(name.begin(), name.end(), [](unsigned char c) { return c < ' '; }, ' ');
        if(plays > 0) { out << plays << '\t' << people << '\t' << name << '\n'; ++count; }
        at = end;
    }
    return count >= 20 ? out.str() : "";    // anything shorter is not the real list
}

} // namespace

std::string startLabel(const std::string& start) {
    return start == "mcv" ? _("MCV") : start == "yard" ? _("Construction yard")
         : start == "base" ? _("Built base") : start == "city" ? _("Built city") : std::string();
}

std::string folderLabel(const std::string& collection) {
    if(collection == kMyMaps) return _("My maps");
    if(collection == "Original") return _("Original");
    return _(collection);
}

std::string fold(const std::string& text) {
    std::string out;
    for(size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        const auto next = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0;
        if(c < 0x80) out += static_cast<char>(std::tolower(c));
        else if(c == 0xD0 && next >= 0x90 && next <= 0x9F) { out += '\xD0'; out += static_cast<char>(next + 0x20); ++i; }
        else if(c == 0xD0 && next >= 0xA0 && next <= 0xAF) { out += '\xD1'; out += static_cast<char>(next - 0x20); ++i; }
        else out += text[i];
    }
    return out;
}

bool matches(const Map& map, const std::string& query) {
    std::istringstream words(fold(query));
    for(std::string word; words >> word;)
        if(map.search.find(word) == std::string::npos) return false;
    return true;
}

std::vector<Folder> bundledFolders() {
    std::vector<Folder> result;
    for(const bool mission : {false, true}) {
        const std::string parent = bundledRoot() + (mission ? "campaigns/" : "skirmish/");
        for(const auto& name : getDirectoryList(parent)) result.push_back({parent + name + "/", name, mission});
    }
    const auto place = [](const Folder& folder) {
        return std::find(std::begin(kFolderOrder), std::end(kFolderOrder), folder.name) - std::begin(kFolderOrder);
    };
    std::sort(result.begin(), result.end(), [&](const Folder& a, const Folder& b) {
        if(a.mission != b.mission) return b.mission;
        return place(a) != place(b) ? place(a) < place(b) : a.name < b.name;
    });
    return result;
}

std::vector<Map> load() {
    std::vector<Map> maps;
    ModLabels labels;
    std::map<std::string, std::map<std::string, std::string>> tags;
    const std::string tagFile = bundledRoot() + "tags.ini";
    if(existsFile(tagFile)) {
        const INIFile ini(tagFile);
        for(const auto& section : ini)
            for(const auto& key : section) tags[section.getSectionName()][key.getKeyName()] = key.getStringValue();
    }

    for(const auto& folder : bundledFolders()) {
        for(const auto& file : getFileNamesList(folder.path, "ini", true, FileListOrder_Name_CaseInsensitive_Asc)) {
            if(!MapCatalogue::isMapFile(file)) continue;
            Map map;
            const auto found = tags.find(getBasename(file, true));
            if(found == tags.end()) {
                SDL_Log("Map library: '%s' has no tags; run scripts/map-tags.py", file.c_str());
                MapCatalogue::Copy unused;
                try { if(!readMap(folder.path + file, map, unused)) continue; }
                catch(const std::exception& e) { SDL_Log("Map library: %s", e.what()); continue; }
            } else {
                const auto text = [&](const char* key) {
                    const auto value = found->second.find(key);
                    return value == found->second.end() ? std::string() : value->second;
                };
                const auto number = [&](const char* key) { return std::atoi(text(key).c_str()); };
                map.path = folder.path + file;
                map.stem = found->first;
                map.author = text("Author");
                map.mod = text("Mod");
                map.format = text("Format");
                map.start = text("Start");
                map.players = number("Players");
                map.width = number("Width");
                map.height = number("Height");
                const std::string house = text("House"), mission = text("Mission");
                if(!house.empty()) map.house = getLocalizedHouseName(getHouseByName(house));
                map.title = text("Title");
                if(!map.title.empty()) { if(folder.mission) map.title = mission + ". " + _(map.title); }
                else map.title = map.house + " " + mission;
                // Three remastered Atreides missions come a second time, with the bases laid out from templates.
                if(folder.mission && text("Tags") == "template bases") map.title += " (" + std::string(_("template bases")) + ")";
            }
            map.collection = folder.name;
            map.mission = folder.mission;
            map.needsMod = (map.mission && map.mod != MapMetadata::ModVanilla) || map.mod == "TournamentEdition";
            indexForSearch(map, labels, found == tags.end() ? "" : found->second["Tags"]);
            maps.push_back(std::move(map));
        }
    }

    // The active mod's own campaign, written out as map files.
    auto& mods = ModManager::instance();
    const std::string activeMod = mods.getActiveModName();
    const bool family = mods.isTornieFamilyContent(activeMod);
    const std::string campaignFolder = family ? mods.getModInfo(activeMod).displayName : "Original";
    const std::string exported = CampaignMapLibrary::exportMaps();
    if(!exported.empty()) for(const auto& file : getFileNamesList(exported, "ini", true, FileListOrder_Name_CaseInsensitive_Asc)) {
        if(!MapCatalogue::isMapFile(file)) continue;
        try {
            Map map;
            MapCatalogue::Copy unused;
            if(!readMap(exported + file, map, unused)) continue;
            // "Harkonnen Mission 2 (A)" reads "Harkonnen 2A".
            static const std::regex name(R"(^(\w+) Mission (\d+)(?: \((\w)\))?$)");
            std::smatch found;
            map.title = map.stem;
            if(std::regex_match(map.stem, found, name)) {
                const int house = getHouseByName(found[1]);
                map.house = house == HOUSE_INVALID ? found[1].str() : getLocalizedHouseName(static_cast<HOUSETYPE>(house));
                map.title = map.house + " " + found[2].str() + found[3].str();
            }
            map.author = "Westwood Studios";
            if(family) map.author = mods.getModInfo(activeMod).author;
            map.mod = family ? activeMod : MapMetadata::ModVanilla;
            map.collection = campaignFolder;
            map.mission = true;
            map.needsMod = family;
            indexForSearch(map, labels);
            maps.push_back(std::move(map));
        } catch(const std::exception& e) { SDL_Log("Map library: %s", e.what()); }
    }

    // The player's own maps. A download or an unchanged save of a bundled map is that map, not another one.
    std::vector<Map> own;
    std::vector<MapCatalogue::Copy> copies;
    for(const auto& directory : UserMaps::directories()) {
        if(directory.empty()) continue;
        for(const auto& file : getFileNamesList(directory, "ini", true, FileListOrder_Name_CaseInsensitive_Asc)) {
            if(!MapCatalogue::isMapFile(file)) continue;
            try {
                Map map;
                MapCatalogue::Copy copy;
                if(!readMap(directory + file, map, copy)) continue;
                map.collection = kMyMaps;
                indexForSearch(map, labels);
                own.push_back(std::move(map));
                copies.push_back(std::move(copy));
            } catch(const std::exception& e) { SDL_Log("Map library: %s", e.what()); }
        }
    }
    std::unordered_set<std::string> ownNames;
    for(const auto& map : own) ownNames.insert(strToLower(map.stem));
    std::vector<MapCatalogue::Copy> candidates;
    for(const auto& map : maps) {
        if(!ownNames.count(strToLower(map.stem))) continue;
        try {
            Map unused;
            MapCatalogue::Copy copy;
            if(readMap(map.path, unused, copy)) candidates.push_back(std::move(copy));
        } catch(const std::exception& e) { SDL_Log("Map library: %s", e.what()); }
    }
    const size_t bundled = candidates.size();
    candidates.insert(candidates.end(), copies.begin(), copies.end());
    for(const auto& kept : MapCatalogue::keptCopies(candidates))
        if(kept.index >= bundled) maps.push_back(std::move(own[kept.index - bundled]));

    rate(maps);
    return maps;
}

void refreshPopularity() {
#ifndef __EMSCRIPTEN__   // The browser version is rebuilt with every release, and its requests would block the menu.
    // Scenarios and agents run on an isolated profile; they neither report games nor fetch statistics.
    if(const char* isolated = std::getenv("DUNECITY_USERDIR"); isolated && *isolated) return;
    static struct Worker {
        std::thread thread;
        ~Worker() { if(thread.joinable()) thread.join(); }
    } worker;
    static bool started = false;
    const std::string target = userPopularityFile();
    if(started || target.empty()) return;
    std::error_code error;
    const auto written = std::filesystem::last_write_time(target, error);
    if(!error && std::filesystem::file_time_type::clock::now() - written < std::chrono::hours(20)) return;
    started = true;
    const std::string server = settings.network.metaServer;
    worker.thread = std::thread([target, url = server.substr(0, server.rfind('/') + 1) + "popular-maps.php"] {
        try {
            const std::string list = popularityFromReport(loadFromHttp(url, std::map<std::string, std::string>(), 10));
            if(list.empty() || !writeCompleteFile(target + ".new", list)) return;
            std::error_code renameError;
            std::filesystem::rename(target + ".new", target, renameError);
        } catch(const std::exception&) {}   // Offline: the ratings that came with the game stay in use.
    });
#endif
}

} // namespace MapLibrary
