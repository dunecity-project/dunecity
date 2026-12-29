#include <misc/PortableMode.h>

#include <misc/fnkdat.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {

/// Beside the game. The path is in the platform's own encoding, as fs::path(std::string) takes it.
fs::path gameFolder() {
    return fs::path(fnkdatGameFolder());
}

fs::path userData() {
    return gameFolder() / "UserData";
}

/// portable.txt, or the name Windows gives it when it hides ".txt"; empty when there is neither.
fs::path marker() {
    std::error_code ignored;
    for(const char* name : {"portable.txt", "portable.txt.txt"}) {
        const fs::path path = gameFolder() / name;
        if(fs::exists(path, ignored)) return path;
    }
    return {};
}

std::string readRequest(const fs::path& path) {
    std::string word;
    std::ifstream(path) >> word;
    return word;
}

bool writeMarker(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::trunc);
    file << text;
    file.close();
    return !file.fail();
}

void removeMarkers() {
    std::error_code ignored;
    for(const char* name : {"portable.txt", "portable.txt.txt"}) fs::remove(gameFolder() / name, ignored);
}

fs::path profile() {
    char path[FILENAME_MAX];
    return fnkdatProfileDir(path, FILENAME_MAX) < 0 ? fs::path() : fs::u8path(path);
}

/// Logs describe one run on one place and can be large.
bool isLog(const fs::path& path) {
    return path.filename().string().find(".log") != std::string::npos;
}

/// Throws fs::filesystem_error.
void copyNewer(const fs::path& from, const fs::path& to) {
    if(!fs::exists(from)) return;
    fs::create_directories(to);
    for(const auto& entry : fs::recursive_directory_iterator(from)) {
        const fs::path target = to / fs::relative(entry.path(), from);
        if(entry.is_directory()) {
            fs::create_directories(target);
        } else if(entry.is_regular_file() && !isLog(entry.path())) {
            const auto time = entry.last_write_time();
            if(fs::exists(target) && fs::last_write_time(target) >= time) continue;
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing);
            // The copy is as old as its original, so switching back later compares real changes.
            fs::last_write_time(target, time);
        }
    }
}

}

bool PortableMode::available() {
    const char* userOverride = std::getenv("DUNECITY_USERDIR");
    return !(userOverride && userOverride[0]) && fnkdatGameFolder()[0] != '\0';
}

bool PortableMode::requested() {
    const fs::path path = marker();
    return !path.empty() && readRequest(path) != "export";
}

std::string PortableMode::folder() {
    return userData().u8string();
}

std::string PortableMode::request(bool on) {
    if(on == requested()) return "";
    const bool running = fnkdatPortableDir() != nullptr;
    if(on == running) {
        // The player changed their mind before a restart.
        if(!on) removeMarkers();
        else if(!writeMarker(marker(), "")) return folder();
        return "";
    }
    if(!on) return writeMarker(marker(), "export\n") ? "" : folder();

    // Prove that the folder takes files before promising anything: Program Files does not.
    std::error_code error;
    fs::create_directories(userData(), error);
    const fs::path probe = userData() / "write-test.tmp";
    const bool writable = !error && writeMarker(probe, "test");
    fs::remove(probe, error);
    if(writable && writeMarker(gameFolder() / "portable.txt", "import\n")) return "";
    removeMarkers();
    return folder();
}

std::string PortableMode::applyRequest() {
    if(!available()) return "";
    const fs::path path = marker();
    if(path.empty()) return "";
    const std::string word = readRequest(path);
    if(word != "import" && word != "export") return "";
    const bool on = word == "import";
    try {
        const fs::path home = profile();
        if(home.empty()) throw std::runtime_error("The user folder is unknown");
        copyNewer(on ? home : userData(), on ? userData() : home);
        if(on) {
            if(!writeMarker(path, "")) throw std::runtime_error("portable.txt cannot be written");
        } else {
            removeMarkers();
        }
        return "";
    } catch(const std::exception& error) {
        // Keep playing where the files are complete.
        if(on) removeMarkers();
        else writeMarker(path, "");
        return error.what();
    }
}
