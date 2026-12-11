#ifndef DUNE2RTERRAINOPTIONS_H
#define DUNE2RTERRAINOPTIONS_H

#include <FileClasses/INIFile.h>
#include <main.h>

#include <string>

struct Dune2RTerrainOptions {
    bool byClass = true;
    int maxActive = 4;
    int intervalMs = 6000;
    int fps = 0; // Zero preserves each asset's native timing.
};

inline Dune2RTerrainOptions readDune2RTerrainOptions(const INIFile& config) {
    Dune2RTerrainOptions options;
    const std::string section = "Dune2R Terrain";
    options.byClass = config.getBoolValue(section, "ByClass", options.byClass);
    const int maxActive = config.getIntValue(section, "MaxActive", options.maxActive);
    const int intervalMs = config.getIntValue(section, "IntervalMs", options.intervalMs);
    const int fps = config.getIntValue(section, "FPS", options.fps);
    if(maxActive >= 0 && maxActive <= 64) options.maxActive = maxActive;
    if(intervalMs > 0 && intervalMs <= 3600000) options.intervalMs = intervalMs;
    if(fps >= 0 && fps <= 120) options.fps = fps;
    return options;
}

inline Dune2RTerrainOptions loadDune2RTerrainOptions() {
    return readDune2RTerrainOptions(INIFile(getConfigFilepath()));
}

inline bool writeDune2RTerrainOptions(INIFile& config, const Dune2RTerrainOptions& options,
                                    std::string& error) {
    if(options.maxActive < 0 || options.maxActive > 64 || options.intervalMs <= 0 || options.intervalMs > 3600000 || options.fps < 0 || options.fps > 120) {
        error = "Choose 0-64 tiles, 1-3600000 ms, and 0-120 FPS.";
        return false;
    }
    const std::string section = "Dune2R Terrain";
    config.setBoolValue(section, "ByClass", options.byClass);
    config.setIntValue(section, "MaxActive", options.maxActive);
    config.setIntValue(section, "IntervalMs", options.intervalMs);
    config.setIntValue(section, "FPS", options.fps);
    error.clear();
    return true;
}

inline bool saveDune2RTerrainOptions(const Dune2RTerrainOptions& options, std::string& error) {
    const std::string path = getConfigFilepath();
    INIFile config(path);
    if(!writeDune2RTerrainOptions(config, options, error)) return false;
    if(!config.saveChangesTo(path)) {
        error = "Could not save terrain options to the user profile.";
        return false;
    }
    return true;
}

#endif // DUNE2RTERRAINOPTIONS_H
