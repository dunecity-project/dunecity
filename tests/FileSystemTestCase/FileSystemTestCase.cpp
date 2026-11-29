/*
 *  FileSystemTestCase.cpp - getBasename and getDirname
 *
 *  Ported from the original Dune Legacy CppUnit suite, which only the retired
 *  autotools build listed and so never ran.
 */

#include <catch2/catch_test_macros.hpp>
#include <misc/FileSystem.h>
#include <chrono>
#include <filesystem>
#include <SDL_error.h>

namespace {
struct LogFixture {
    std::filesystem::path directory = std::filesystem::temp_directory_path()
        / ("dunecity-log-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::string path = (directory / "Dune City.log").u8string();
    LogFixture() { std::filesystem::create_directories(directory); }
    ~LogFixture() { std::error_code error; std::filesystem::remove_all(directory, error); }
    void put(const std::string& suffix, const std::string& bytes) { REQUIRE(writeCompleteFile(path + suffix, bytes)); }
    std::string get(const std::string& suffix) const { return readCompleteFile(path + suffix); }
};
}

TEST_CASE("getBasename drops directories and trailing slashes", "[filesystem][paths]") {
    CHECK(getBasename("test") == "test");
    CHECK(getBasename("/test") == "test");
    CHECK(getBasename("/test/") == "test");
    CHECK(getBasename("./test.txt") == "test.txt");
    CHECK(getBasename("/bla/test.txt") == "test.txt");
    CHECK(getBasename("/") == "/");
}

TEST_CASE("getBasename can also drop the last extension", "[filesystem][paths]") {
    CHECK(getBasename("test.txt", true) == "test");
    CHECK(getBasename("/test.txt", true) == "test");
    CHECK(getBasename("/test.txt/", true) == "test");
    CHECK(getBasename("./test.txt.txt", true) == "test.txt");
    CHECK(getBasename("/bla/test.txt.txt", true) == "test.txt");
}

TEST_CASE("getDirname drops the last path element", "[filesystem][paths]") {
    CHECK(getDirname("/test/test") == "/test");
    CHECK(getDirname("/test/test/") == "/test");
    CHECK(getDirname("test") == ".");
    CHECK(getDirname("/") == "/");
}

TEST_CASE("Log launch rotation retains exact bounded tails in two archives", "[filesystem][log-rotation]") {
    LogFixture log;
    const std::string first = std::string(100, 'a') + "first tail\n";
    const std::string second = std::string(100, 'b') + "second tail\n";
    const std::string third = std::string(100, 'c') + "third tail\n";
    log.put("", first);
    REQUIRE(rotateLogFileAtLaunch(log.path, 64));
    CHECK(log.get(".1") == first.substr(first.size() - 64));
    CHECK(log.get("") == first); // The caller, not rotation, opens/truncates the next session.
    log.put("", second);
    REQUIRE(rotateLogFileAtLaunch(log.path, 64));
    CHECK(log.get(".1") == second.substr(second.size() - 64));
    CHECK(log.get(".2") == first.substr(first.size() - 64));
    log.put("", third);
    REQUIRE(rotateLogFileAtLaunch(log.path, 64));
    CHECK(log.get(".1") == third.substr(third.size() - 64));
    CHECK(log.get(".2") == second.substr(second.size() - 64));
    CHECK_FALSE(std::filesystem::exists(log.path + ".rotate.tmp"));
}

TEST_CASE("Log rotation handles cap boundaries and multi-block binary tails", "[filesystem][log-rotation]") {
    for(const size_t size : {size_t{63}, size_t{64}, size_t{65}, size_t{32799}}) {
        LogFixture log;
        std::string bytes(size, '\0');
        for(size_t i = 0; i < size; ++i) bytes[i] = static_cast<char>(i % 256);
        const uint64_t cap = size > 64 ? 32771 : 64;
        log.put("", bytes);
        REQUIRE(rotateLogFileAtLaunch(log.path, cap));
        const size_t kept = std::min<uint64_t>(size, cap);
        CHECK(log.get(".1") == bytes.substr(size - kept));
        CHECK(std::filesystem::file_size(log.path + ".1") == kept);
    }
}

TEST_CASE("Empty log launches keep useful capped history", "[filesystem][log-rotation]") {
    LogFixture log;
    REQUIRE(rotateLogFileAtLaunch(log.path, 64));
    CHECK_FALSE(std::filesystem::exists(log.path + ".1"));
    log.put("", "");
    log.put(".1", std::string(80, 'a') + "recent");
    log.put(".2", std::string(80, 'b') + "older");
    REQUIRE(rotateLogFileAtLaunch(log.path, 64));
    CHECK(log.get("").empty());
    CHECK(log.get(".1") == std::string(58, 'a') + "recent");
    CHECK(log.get(".2") == std::string(59, 'b') + "older");
}

TEST_CASE("Legacy oversized archives are capped while rotating a short session", "[filesystem][log-rotation]") {
    LogFixture log;
    log.put("", "new session");
    log.put(".1", std::string(100, 'x') + "old tail");
    REQUIRE(rotateLogFileAtLaunch(log.path, 64));
    CHECK(log.get(".1") == "new session");
    CHECK(log.get(".2") == std::string(56, 'x') + "old tail");
}

TEST_CASE("Failed log archive admission never truncates current evidence", "[filesystem][log-rotation]") {
    LogFixture log;
    log.put("", "current evidence");
    REQUIRE_FALSE(rotateLogFileAtLaunch(log.path, 0));
    CHECK(log.get("") == "current evidence");
    std::filesystem::create_directory(log.path + ".1");
    REQUIRE_FALSE(rotateLogFileAtLaunch(log.path, 64));
    // Read the error before any other SDL call, as main.cpp does: sdl2-compat's
    // SDL_RWread (used by log.get) clears it, while vcpkg SDL2 keeps it.
    const std::string error = SDL_GetError();
    CHECK(log.get("") == "current evidence");
    CHECK_FALSE(error.empty());
}

#ifndef _WIN32
TEST_CASE("Log rotation refuses symlinks without touching their targets", "[filesystem][log-rotation]") {
    for(const char* suffix : {"", ".1", ".2", ".rotate.tmp"}) {
        LogFixture log;
        log.put("", "current evidence");
        const auto sentinel = log.directory / "not-a-log";
        REQUIRE(writeCompleteFile(sentinel.u8string(), "unrelated user data"));
        if(*suffix == '\0') std::filesystem::remove(log.path);
        std::filesystem::create_symlink(sentinel, log.path + suffix);
        REQUIRE_FALSE(rotateLogFileAtLaunch(log.path, 64));
        CHECK(readCompleteFile(sentinel.u8string()) == "unrelated user data");
        if(*suffix != '\0') CHECK(log.get("") == "current evidence");
    }
}
#endif
