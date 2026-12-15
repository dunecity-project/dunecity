#include <mod/Dune2RLocalImport.h>
#include <mod/Dune2RAssetManager.h>
#include <mod/Workshop.h>
#include <FileClasses/lodepng.h>
#include <misc/fnkdat.h>
#include <data.h>
#include <DataTypes.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <locale>
#include <stdexcept>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __EMSCRIPTEN__
#include <misc/WebRuntime.h>
#endif

namespace Dune2RLocalImport {
namespace fs = std::filesystem;
namespace {
constexpr size_t maxInput = 16 * 1024 * 1024;
constexpr std::array<const char*, 9> states = {{
    "Idle", "Movement", "Combat", "DamageSmoking", "DamageDamaged",
    "DamageExploded", "DamageAftermath", "DamageDissipation", "CombatReturn"
}};
void require(bool condition, const char* message) {
    if(!condition) throw std::runtime_error(message);
}
void validate(const Slot& slot) {
    require(isUnit(slot.itemId) && slot.houseId >= -1 && slot.houseId < int(NUM_HOUSES)
            && slot.direction >= 0 && slot.direction < 8
            && std::find(states.begin(), states.end(), slot.state) != states.end(),
            "Invalid unit, house, state or direction.");
    require(std::isfinite(slot.scale)
            && (slot.scale == 0 || (slot.scale >= 0.1f && slot.scale <= 8.0f)),
            "Scale must be zero (reset) or between 0.1 and 8.");
}
bool hash(const std::string& value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
}
// Reject network shares, devices, alternate streams, links and Windows junctions.
// These are local profile assets, never paths supplied by a pack or a peer.
fs::path localPath(const fs::path& path) {
    require(!path.empty(), "Empty local path.");
    const auto text = path.generic_string();
    require(text.find('\0') == std::string::npos && text.rfind("//", 0) != 0
            && text.rfind("\\\\", 0) != 0, "Network and device paths are not supported.");
    const auto absolute = fs::absolute(path).lexically_normal();
#ifdef _WIN32
    const auto drive = absolute.root_name().string();
    require(drive.size() == 2 && drive[1] == ':', "Network and device paths are not supported.");
    require(GetDriveTypeW(absolute.root_path().c_str()) != DRIVE_REMOTE,
            "Network drives are not supported.");
#endif
    fs::path current;
    for(const auto& component : absolute) {
        current /= component;
        if(component == absolute.root_name() || component == absolute.root_directory()) continue;
        require(component.string().find(':') == std::string::npos, "Invalid local path component.");
        std::error_code error;
        const auto status = fs::symlink_status(current, error);
        if(error == std::errc::no_such_file_or_directory) continue;
        require(!error && !fs::is_symlink(status), "Linked local paths are not supported.");
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(current.c_str());
        require(attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT),
                "Reparse points are not supported for local sprites.");
#endif
    }
    return absolute;
}
std::string read(const fs::path& path, size_t limit) {
    const auto safe = localPath(path);
    require(fs::is_regular_file(safe), "Local sprite file is missing.");
    const auto size = fs::file_size(safe);
    require(size > 0 && size <= limit, "Local sprite file is empty or exceeds its size limit.");
    std::string bytes(static_cast<size_t>(size), '\0');
    std::ifstream input(safe, std::ios::binary);
    require(bool(input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
            && input.peek() == std::char_traits<char>::eof(), "Cannot read local sprite file.");
    return bytes;
}
void atomicWrite(const fs::path& path, const std::string& bytes) {
    localPath(path);
    fs::create_directories(path.parent_path());
    const auto temporary = fs::path(path.string() + ".tmp-" + Workshop::newID());
    try {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        require(bool(output), "Cannot save local sprite. Check free disk space.");
        localPath(path);
        Workshop::replaceFile(temporary, path);
    } catch(...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
#ifdef __EMSCRIPTEN__
    WebRuntime::syncPersistentFiles();
#endif
}
Slot parse(const fs::path& path) {
    std::istringstream input(read(path, 512));
    input.imbue(std::locale::classic());
    std::string schema;
    Slot slot;
    require(bool(input >> schema >> slot.itemId >> slot.houseId >> slot.state >> slot.direction
                 >> slot.scale >> slot.image >> slot.width >> slot.height)
            && schema == "Dune2RLocal1", "Invalid local sprite metadata.");
    input >> std::ws;
    require(input.eof(), "Invalid local sprite metadata suffix.");
    validate(slot);
    if(slot.image == "-") slot.image.clear();
    require((slot.image.empty() && slot.width == 0 && slot.height == 0)
            || (hash(slot.image) && slot.width > 0 && slot.width <= 2048
                && slot.height > 0 && slot.height <= 2048), "Invalid local sprite image metadata.");
    return slot;
}
// LodePNG's bundled inflater has no output limit. Use zlib with a fixed bound,
// including 16-bit samples and Adam7 scanline/filter overhead.
unsigned boundedZlib(unsigned char** out, size_t* size, const unsigned char* input,
                     size_t inputSize, const LodePNGDecompressSettings* settings) {
    const auto bound = *static_cast<const size_t*>(settings->custom_context);
    auto* buffer = static_cast<unsigned char*>(std::malloc(bound));
    if(!buffer) return 83;
    uLongf length = static_cast<uLongf>(bound);
    const auto result = uncompress(buffer, &length, input, static_cast<uLong>(inputSize));
    if(result != Z_OK) { std::free(buffer); return 110; }
    *out = buffer;
    *size = static_cast<size_t>(length);
    return 0;
}
}

fs::path newExportFolder(const fs::path& parent, int unit, int direction) {
    const auto root = localPath(parent);
    require(fs::is_directory(root), "Select an existing local folder.");
    const auto prefix = "Dune2R-unit-" + std::to_string(unit) + "-facing-" + std::to_string(direction) + "-";
    for(int n = 1; n <= 10000; ++n) {
        const auto folder = root / (prefix + std::to_string(n));
        if(fs::create_directory(folder)) return folder;
    }
    throw std::runtime_error("Choose a different export folder.");
}

fs::path userRoot() {
    char path[FILENAME_MAX];
    require(fnkdat("dune2r-local", path, sizeof(path), FNKDAT_USER) >= 0,
            "Cannot locate local user sprite storage.");
    return localPath(path);
}

void decodePNG(const fs::path& file, std::vector<unsigned char>& pixels,
               unsigned& width, unsigned& height) {
    const auto bytes = read(file, maxInput);
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    lodepng::State state;
    unsigned w = 0, h = 0;
    require(lodepng_inspect(&w, &h, &state, data, bytes.size()) == 0,
            "Unsupported media: select a still PNG image.");
    require(w > 0 && h > 0 && w <= 2048 && h <= 2048, "PNG dimensions exceed 2048x2048.");
    for(size_t offset = 8; offset < bytes.size();) {
        require(bytes.size() - offset >= 12, "Truncated PNG chunk.");
        const auto length = lodepng_chunk_length(data + offset);
        require(length <= bytes.size() - offset - 12, "Invalid PNG chunk length.");
        require(!lodepng_chunk_type_equals(data + offset, "acTL"),
                "Animated PNG is not supported; select a still PNG.");
        offset += size_t(length) + 12;
    }
    const size_t bound = size_t(w) * h * 8 + size_t(h) * 8 + 1024;
    state.decoder.zlibsettings.custom_zlib = boundedZlib;
    state.decoder.zlibsettings.custom_context = &bound;
    state.decoder.read_text_chunks = 0;
    state.decoder.remember_unknown_chunks = 0;
    pixels.clear();
    require(lodepng::decode(pixels, width, height, state, data, bytes.size()) == 0,
            "PNG decoding failed.");
}

Store::Store(fs::path directory) : root(localPath(directory)) {}
fs::path Store::slotPath(const Slot& slot) const {
    validate(slot);
    return root / (std::to_string(slot.itemId) + "-" + std::to_string(slot.houseId) + "-"
                   + slot.state + "-" + std::to_string(slot.direction) + ".slot");
}
fs::path Store::imagePath(const Slot& slot) const {
    require(hash(slot.image), "Invalid local image identifier.");
    return localPath(root / (slot.image + ".png"));
}
Slot Store::get(Slot slot) const {
    const auto path = localPath(slotPath(slot));
    if(!fs::exists(path)) return slot;
    const auto stored = parse(path);
    require(slotPath(stored) == path, "Local sprite slot does not match its filename.");
    return stored;
}
void Store::save(const Slot& slot) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "Dune2RLocal1 " << slot.itemId << ' ' << slot.houseId << ' ' << slot.state << ' '
           << slot.direction << ' ' << std::setprecision(9) << slot.scale << ' '
           << (slot.image.empty() ? "-" : slot.image) << ' ' << slot.width << ' ' << slot.height << '\n';
    atomicWrite(slotPath(slot), output.str());
}
void Store::importSprite(const fs::path& file, Slot slot) {
    validate(slot);
    std::vector<unsigned char> pixels;
    decodePNG(file, pixels, slot.width, slot.height);
    std::vector<unsigned char> encoded;
    require(lodepng::encode(encoded, pixels, slot.width, slot.height) == 0,
            "Cannot normalize local sprite PNG.");
    require(encoded.size() <= maxInput, "Normalized PNG exceeds the local sprite size limit.");
    const std::string bytes(reinterpret_cast<const char*>(encoded.data()), encoded.size());
    slot.image = Dune2RAssetManager::sha256Bytes(bytes);
    atomicWrite(imagePath(slot), bytes);
    save(slot);
}
void Store::setScale(Slot slot) {
    validate(slot);
    const float scale = slot.scale;
    slot = get(slot);
    slot.scale = scale;
    if(scale == 0 && slot.image.empty()) {
        fs::remove(localPath(slotPath(slot)));
#ifdef __EMSCRIPTEN__
        WebRuntime::syncPersistentFiles();
#endif
    } else {
        save(slot);
    }
}
std::vector<Slot> Store::load() const {
    localPath(root);
    std::vector<Slot> slots;
    if(!fs::is_directory(root)) return slots;
    size_t count = 0;
    for(const auto& entry : fs::directory_iterator(root)) {
        require(++count <= 65536, "Too many local sprite files.");
        if(entry.path().extension() != ".slot") continue;
        try {
            auto slot = parse(entry.path());
            require(slotPath(slot) == entry.path(), "Local sprite slot filename mismatch.");
            if(!slot.image.empty()) require(fs::is_regular_file(imagePath(slot)), "Local image is missing.");
            slots.push_back(std::move(slot));
        } catch(const std::exception&) {
            // An invalid slot must not disable other independently imported slots.
        }
    }
    return slots;
}
}

bool importDune2RLocalSprite(const std::filesystem::path& file, int itemId, int houseId,
                            const std::string& state, int direction, float scale, std::string& error) {
    error.clear();
    try {
        Dune2RLocalImport::Store(Dune2RLocalImport::userRoot()).importSprite(
            file, {itemId, houseId, state, direction, scale});
        return true;
    } catch(const std::exception& e) { error = e.what(); return false; }
}
bool setDune2RLocalScale(int itemId, int houseId, const std::string& state,
                        int direction, float scale, std::string& error) {
    error.clear();
    try {
        Dune2RLocalImport::Store(Dune2RLocalImport::userRoot()).setScale(
            {itemId, houseId, state, direction, scale});
        return true;
    } catch(const std::exception& e) { error = e.what(); return false; }
}
float getDune2RLocalScale(int itemId, int houseId, const std::string& state, int direction) {
    try {
        const auto slot = Dune2RLocalImport::Store(Dune2RLocalImport::userRoot()).get(
            {itemId, houseId, state, direction});
        return slot.scale == 0 ? 1.0f : slot.scale;
    } catch(const std::exception&) { return 1.0f; }
}
