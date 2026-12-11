#include <SDL_log.h>
#include <mod/Dune2RLocalPack.h>
#include <mod/Workshop.h>
#include <FileClasses/lodepng.h>
#include <misc/fnkdat.h>
#include <data.h>
#include <zlib.h>

#include <DataTypes.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <cstdint>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __EMSCRIPTEN__
#include <misc/WebRuntime.h>
#endif

namespace {
namespace fs = std::filesystem;
void require(bool condition, const std::string& message) {
    if(!condition) throw std::runtime_error(message);
}
fs::path localPath(const fs::path& path) {
    const auto text = path.generic_string();
    require(!text.empty() && text.find('\0') == std::string::npos
            && text.rfind("//", 0) != 0 && text.rfind("\\\\", 0) != 0,
            "Only plain local paths are supported.");
    const auto absolute = fs::absolute(path).lexically_normal();
#ifdef _WIN32
    const auto drive = absolute.root_name().string();
    const auto driveType = GetDriveTypeW(absolute.root_path().c_str());
    require(drive.size() == 2 && drive[1] == ':'
            && (driveType == DRIVE_FIXED || driveType == DRIVE_REMOVABLE || driveType == DRIVE_RAMDISK),
            "Select a file on a local disk, not a network or device path.");
#endif
    fs::path current;
    for(const auto& component : absolute) {
        current /= component;
        if(component == absolute.root_name() || component == absolute.root_directory()) continue;
        require(component.string().find(':') == std::string::npos, "Alternate streams are forbidden.");
        std::error_code ec;
        const auto status = fs::symlink_status(current, ec);
        if(ec == std::errc::no_such_file_or_directory) continue;
        require(!ec && !fs::is_symlink(status), "Linked paths are forbidden.");
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(current.c_str());
        require(attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT),
                "Reparse points are forbidden.");
#endif
    }
    return absolute;
}
fs::path relativePNG(const std::string& name) {
    require(!name.empty() && name.size() <= 240
            && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-/.")
               == std::string::npos, "Invalid relative PNG path: " + name);
    const fs::path path(name);
    require(!path.is_absolute() && !path.has_root_path() && path.extension() == ".png",
            "Only relative .png image references are supported.");
    for(const auto& part : path)
        require(!part.empty() && part != "." && part != "..", "Image traversal is forbidden.");
    return path;
}
std::string readFile(const fs::path& path, size_t limit) {
    const auto safe = localPath(path);
    require(fs::is_regular_file(safe), "Missing plain file: " + path.string());
    const auto size = fs::file_size(safe);
    require(size > 0 && size <= limit, "File exceeds its size limit: " + path.string());
    std::string bytes(static_cast<size_t>(size), '\0');
    std::ifstream stream(safe, std::ios::binary);
    require(bool(stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
            && stream.peek() == std::char_traits<char>::eof(), "Cannot read file: " + path.string());
    return bytes;
}
void saveFile(const fs::path& path, const std::string& bytes) {
    localPath(path);
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    require(bool(stream), "Cannot stage import; check free disk space.");
}
std::string trim(const std::string& text) {
    const auto begin = text.find_first_not_of(" \t\r");
    if(begin == std::string::npos) return {};
    return text.substr(begin, text.find_last_not_of(" \t\r") - begin + 1);
}
struct Manifest {
    std::map<std::string, std::map<std::string, std::string>> sections;
    explicit Manifest(const std::string& bytes) {
        for(unsigned char ch : bytes)
            require(ch == '\n' || ch == '\r' || ch == '\t' || (ch >= 32 && ch < 127),
                    "Manifest must be plain ASCII INI text.");
        std::istringstream stream(bytes);
        std::string line, section;
        while(std::getline(stream, line)) {
            line = trim(line);
            if(line.empty() || line[0] == ';' || line[0] == '#') continue;
            if(line[0] == '[') {
                require(line.size() > 2 && line.back() == ']', "Malformed INI section.");
                section = line.substr(1, line.size() - 2);
                require(sections.emplace(section, std::map<std::string, std::string>{}).second,
                        "Duplicate INI section: " + section);
            } else {
                const auto equal = line.find('=');
                require(!section.empty() && equal != std::string::npos, "Malformed INI key.");
                const auto key = trim(line.substr(0, equal));
                const auto value = trim(line.substr(equal + 1));
                require(!key.empty() && !value.empty()
                        && sections.at(section).emplace(key, value).second, "Empty or duplicate INI key.");
            }
        }
    }
    bool has(const std::string& section) const { return sections.count(section) != 0; }
    std::string get(const std::string& section, const std::string& key, const std::string& fallback = {}) {
        auto found = sections.find(section);
        if(found == sections.end()) return fallback;
        auto value = found->second.find(key);
        if(value == found->second.end()) return fallback;
        auto result = value->second;
        found->second.erase(value);
        return result;
    }
    int number(const std::string& section, const std::string& key, int low, int high, int fallback) {
        const auto text = get(section, key, std::to_string(fallback));
        std::istringstream stream(text);
        stream.imbue(std::locale::classic());
        int result = 0;
        require(bool(stream >> result) && stream.peek() == std::char_traits<char>::eof()
                && result >= low && result <= high, "Invalid " + section + "." + key);
        return result;
    }
    void finish(const std::string& section) {
        auto found = sections.find(section);
        if(found == sections.end()) return;
        require(found->second.empty(), "Unknown key in " + section);
        sections.erase(found);
    }
};
unsigned boundedZlib(unsigned char** out, size_t* size, const unsigned char* input,
                     size_t inputSize, const LodePNGDecompressSettings* settings) {
    const auto bound = *static_cast<const size_t*>(settings->custom_context);
    auto* buffer = static_cast<unsigned char*>(std::malloc(bound));
    if(!buffer) return 83;
    uLongf length = static_cast<uLongf>(bound);
    if(uncompress(buffer, &length, input, static_cast<uLong>(inputSize)) != Z_OK) {
        std::free(buffer);
        return 110;
    }
    *out = buffer;
    *size = static_cast<size_t>(length);
    return 0;
}
struct Images {
    fs::path source, stage;
    size_t encoded = 0;
    uint64_t decoded = 0;
    std::map<std::string, std::pair<unsigned, unsigned>> dimensions;
    std::pair<unsigned, unsigned> image(const std::string& name) {
        const auto relative = relativePNG(name);
        const auto known = dimensions.find(name);
        if(known != dimensions.end()) return known->second;
        require(dimensions.size() < 512, "Too many package images.");
        const auto bytes = readFile(source / relative, 32 * 1024 * 1024);
        encoded += bytes.size();
        require(encoded <= 512ull * 1024 * 1024, "Package encoded size exceeds 512 MiB.");
        const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
        lodepng::State state;
        unsigned width = 0, height = 0;
        require(lodepng_inspect(&width, &height, &state, data, bytes.size()) == 0,
                "Invalid PNG: " + name);
        require(width > 0 && height > 0 && width <= 4096 && height <= 4096,
                "PNG dimensions exceed 4096 pixels: " + name);
        decoded += uint64_t(width) * height * 4;
        require(decoded <= 2ull * 1024 * 1024 * 1024, "Package decoded size exceeds 2 GiB.");
        bool ended = false;
        for(size_t offset = 8; offset < bytes.size();) {
            require(bytes.size() - offset >= 12, "Truncated PNG chunk.");
            const auto length = lodepng_chunk_length(data + offset);
            require(length <= bytes.size() - offset - 12, "Invalid PNG chunk size.");
            require(!lodepng_chunk_type_equals(data + offset, "acTL"), "APNG is not an atlas PNG.");
            require(lodepng_chunk_check_crc(data + offset) == 0, "PNG chunk checksum failed.");
            offset += size_t(length) + 12;
            if(lodepng_chunk_type_equals(data + offset - length - 12, "IEND")) {
                require(length == 0 && offset == bytes.size(), "PNG has trailing content.");
                ended = true;
            }
        }
        require(ended, "Missing PNG end chunk.");
        const size_t bound = size_t(width) * height * 8 + size_t(height) * 8 + 1024;
        state.decoder.zlibsettings.custom_zlib = boundedZlib;
        state.decoder.zlibsettings.custom_context = &bound;
        state.decoder.read_text_chunks = 0;
        state.decoder.remember_unknown_chunks = 0;
        std::vector<unsigned char> pixels;
        require(lodepng::decode(pixels, width, height, state, data, bytes.size()) == 0,
                "PNG decode failed: " + name);
        saveFile(stage / relative, bytes);
        dimensions.emplace(name, std::make_pair(width, height));
        return {width, height};
    }
    void exact(const std::string& name, int width, int height) {
        const auto size = image(name);
        require(size.first == unsigned(width) && size.second == unsigned(height),
                "PNG dimensions do not match slot geometry: " + name);
    }
};
void playback(Manifest& m, const std::string& section) {
    m.number(section, "FrameMs", 1, 60000, 100);
    const auto loop = m.get(section, "Loop", "true");
    require(loop == "true" || loop == "false", "Loop must be true or false.");
}
void anchors(Manifest& m, const std::string& s, int w, int h, const std::string& prefix = {}) {
    m.number(s, prefix + "AnchorX", -1, w, w / 2);
    m.number(s, prefix + "AnchorY", -1, h, h);
}
std::string validate(Manifest& m, const std::string& name, Images& images) {
    const bool terrain = name == "tile.ini", unit = name == "unit.ini";
    const std::string main = terrain ? "Tile" : unit ? "Unit" : "Building";
    require(m.has(main), "Missing " + main + " section.");
    const int id = m.number(main, terrain ? "TerrainType" : "ItemID", 0, ItemID_LastID, -1);
    const int house = terrain ? -1 : m.number(main, "HouseID", -1, NUM_HOUSES - 1, -1);
    require(terrain ? id <= Terrain_RedSpiceBloom : unit ? isUnit(id) : isStructure(id), "Invalid slot identity.");
    m.get(main, "SourceUnit");
    if(terrain) {
        m.number(main, "Variants", 16, 16, -1);
        const int tile = m.number("Render", "PixelsPerTile", 1, 2048, 192);
        for(int i = 0; i < 16; ++i) {
            const auto s = "Variant." + std::to_string(i);
            m.get(s, "Name");
            images.exact(m.get(s, "Image"), tile, tile);
            const auto compact = m.get(s, "Compact");
            if(!compact.empty()) {
                const auto size = images.image(compact);
                require(size.first == size.second && size.first <= unsigned(tile), "Invalid compact tile geometry.");
            }
            for(const std::string action : {"Ambient", "Interaction"}) {
                const auto atlas = m.get(s, action + "Atlas");
                if(atlas.empty()) continue;
                const int cols = m.number(s, action + "Columns", 1, 128, -1);
                const int frames = m.number(s, action + "Frames", 1, 4096, -1);
                m.number(s, action + "FrameMs", 1, 60000, 100);
                images.exact(atlas, cols * tile, ((frames + cols - 1) / cols) * tile);
            }
            m.finish(s);
        }
    } else if(unit) {
        m.number("Render", "BaseWidth", 1, 2048, -1);
        m.number("Render", "BaseHeight", 1, 2048, -1);
        std::istringstream scale(m.get("Render", "Scale", "1"));
        scale.imbue(std::locale::classic());
        double value = 0;
        require(bool(scale >> value) && scale.peek() == std::char_traits<char>::eof()
                && std::isfinite(value) && value >= 0.1 && value <= 8, "Invalid render scale.");
        for(const std::string state : {"Idle", "Movement", "Combat", "DamageSmoking", "DamageDamaged",
                                      "DamageExploded", "DamageAftermath", "DamageDissipation", "CombatReturn"})
            for(const std::string direction : {"east", "north_east", "north", "north_west", "west",
                                              "south_west", "south", "south_east"}) {
                const auto s = state + "." + direction;
                if(!m.has(s)) continue;
                const auto size = images.image(m.get(s, "Atlas"));
                const int cols = m.number(s, "Columns", 1, 128, 1);
                const int rows = m.number(s, "Rows", 1, 128, 1);
                m.number(s, "Frames", 1, cols * rows, 1);
                require(size.first % cols == 0 && size.second % rows == 0, "Atlas grid does not divide image.");
                anchors(m, s, size.first / cols, size.second / rows);
                playback(m, s);
                m.finish(s);
            }
    } else {
        m.number(main, "FootprintWidth", 1, 8, -1);
        m.number(main, "FootprintHeight", 1, 8, -1);
        m.number("Render", "PixelsPerTile", 1, 2048, 192);
        for(const std::string state : {"Placement", "Construction", "Idle", "Working", "Damaged", "Repair", "Destroyed"}) {
            const auto s = "State." + state;
            if(!m.has(s)) continue;
            const int frames = m.number(s, "Frames", 1, 4096, -1);
            const int count = m.number(s, "AtlasCount", 1, 64, -1);
            const int w = m.number(s, "FrameWidth", 1, 2048, -1);
            const int h = m.number(s, "FrameHeight", 1, 2048, -1);
            anchors(m, s, w, h);
            playback(m, s);
            const auto still = m.get(s, "Still");
            if(!still.empty()) {
                const int sw = m.number(s, "StillWidth", 1, 2048, w);
                const int sh = m.number(s, "StillHeight", 1, 2048, h);
                anchors(m, s, sw, sh, "Still");
                images.exact(still, sw, sh);
            }
            int covered = 0;
            for(int i = 0; i < count; ++i) {
                const auto suffix = "." + std::to_string(i);
                m.number(s, "FirstFrame" + suffix, covered, covered, -1);
                const int cols = m.number(s, "Columns" + suffix, 1, 128, -1);
                const int rows = m.number(s, "Rows" + suffix, 1, 128, -1);
                covered += m.number(s, "ChunkFrames" + suffix, 1, cols * rows, -1);
                require(covered <= frames, "Atlas chunks exceed declared frame count.");
                images.exact(m.get(s, "Atlas" + suffix), cols * w, rows * h);
            }
            require(covered == frames, "Atlas chunks must cover every frame in order.");
            m.finish(s);
        }
    }
    m.finish(main);
    m.finish("Render");
    require(m.sections.empty(), "Unknown manifest section.");
    require(!images.dimensions.empty(), "Package contains no image slots.");
    return (terrain ? "tile-" : unit ? "unit-" : "building-") + std::to_string(id)
        + (terrain ? "" : "-" + std::to_string(house));
}
}

std::filesystem::path dune2RLocalPacksRoot() {
    char path[FILENAME_MAX];
    require(fnkdat("dune2r-local-packs", path, sizeof(path), FNKDAT_USER) >= 0,
            "Cannot locate profile pack storage.");
    return localPath(path);
}
Dune2RLocalPack::Store::Store(std::filesystem::path directory) : root(std::move(directory)) {}
bool Dune2RLocalPack::Store::importPack(const std::filesystem::path& selectedManifest, std::string& error, fs::path* installed) const {
    fs::path stage, object, pointerTemp;
    bool committed = false;
    try {
        const auto source = localPath(selectedManifest);
        const auto name = source.filename().string();
        require(name == "tile.ini" || name == "unit.ini" || name == "building.ini",
                "Select tile.ini, unit.ini or building.ini.");
        const auto bytes = readFile(source, 128 * 1024);
        Manifest manifest(bytes);
        const auto storage = localPath(root);
        fs::create_directories(storage);
        const auto generation = Workshop::newID();
        stage = storage / (".stage-" + generation);
        require(fs::create_directory(stage), "Cannot create import staging directory.");
        Images images{source.parent_path(), stage};
        const auto identity = validate(manifest, name, images);
        saveFile(stage / name, bytes);
        object = localPath(storage / "objects" / generation);
        fs::create_directories(object.parent_path());
        fs::rename(stage, object);
        const auto active = localPath(storage / "active" / (identity + ".pack"));
        pointerTemp = fs::path(active.string() + ".tmp-" + generation);
        saveFile(pointerTemp, "objects/" + generation + "/" + name + "\n");
        localPath(active);
        Workshop::replaceFile(pointerTemp, active);
        committed = true;
        if(installed) *installed = object / name;
#ifdef __EMSCRIPTEN__
        WebRuntime::syncPersistentFiles();
#endif
        error.clear();
        return true;
    } catch(const std::exception& exception) {
        error = exception.what();
        std::error_code ignored;
        if(!stage.empty()) fs::remove_all(stage, ignored);
        if(!pointerTemp.empty()) fs::remove(pointerTemp, ignored);
        if(!committed && !object.empty()) fs::remove_all(object, ignored);
        return false;
    }
}
bool importDune2RLocalPack(const std::filesystem::path& manifest, std::string& error, fs::path* installed) {
    try {
        return Dune2RLocalPack::Store(dune2RLocalPacksRoot()).importPack(manifest, error, installed);
    } catch(const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

std::vector<std::filesystem::directory_entry> dune2RLocalPackDirectories() {
    std::vector<fs::directory_entry> result;
    try {
        const auto root = dune2RLocalPacksRoot();
        const auto active = localPath(root / "active");
        if(!fs::is_directory(active)) return result;
        for(const auto& entry : fs::directory_iterator(active)) {
            if(entry.path().extension() != ".pack") continue;
            try {
                auto pointer = readFile(entry.path(), 256);
                if(pointer.back() != '\n') continue;
                pointer.pop_back();
                const fs::path target(pointer);
                const auto generation = target.parent_path().filename().string();
                const auto name = target.filename().string();
                if(generation.empty() || generation.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos
                   || (name != "tile.ini" && name != "unit.ini" && name != "building.ini")
                   || pointer != "objects/" + generation + "/" + name) continue;
                const auto manifest = localPath(root / target);
                if(fs::is_regular_file(manifest)) result.emplace_back(manifest.parent_path());
            } catch(const std::exception& error) {
                SDL_Log("Skipping local sprite pack: %s", error.what());
            }
        }
    } catch(const std::exception& error) {
        SDL_Log("Cannot enumerate local sprite packs: %s", error.what());
    }
    return result;
}
