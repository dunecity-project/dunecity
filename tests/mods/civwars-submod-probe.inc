// Civilization Wars as Dune City's submod. Only compiled by run-civwars-submod-probe.py, never by
// the shipped game.
//
// Stefan, 2026-11-29: "civ wars. we want to make this a submod. it should have all changes we make
// for dunecity and then its own specific ones" ... "civwars is really just dune city mod with a
// different map seeding to start and research at beginning" ... "plus research on".
//
// One profile is started by two "builds" that differ only in what they ship:
//
//   old       the CivWars bundle from before it was a submod (its own Game Rules, no Parent Mod) and
//             QuantBot defaults with GarrisonGrowRelease=0. It starts a Civ Wars match through the
//             screen's Start handler, which copies the vanilla rule files into the CivWars folder as
//             earlier releases did, and saves it.
//   current   the submod bundle and QuantBot defaults with GarrisonGrowRelease=1, as the Air's
//             DEV_SWITCHES edit the shipped defaults. Civ Wars must play Dune City's current files
//             and the player's Dune City choices with its own Research Lab; the old save keeps the
//             revision and QuantBot settings it was saved with.
//
// Each stage prints CIVWARS_SUBMOD_PROBE_PASS or throws after CIVWARS_SUBMOD_PROBE_FAIL.
#include <Game.h>
#include <GameInitSettings.h>
#include <FileClasses/INIFile.h>
#include <Menu/CivWarsMenu.h>
#include <Menu/RandomSkirmishMenu.h>
#include <Network/OnlineModPolicy.h>
#include <mod/ModManager.h>
#include <players/QuantBotConfig.h>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace CivWarsSubmodProbe {

void require(bool ok, const std::string& why) {
    if(ok) return;
    SDL_Log("CIVWARS_SUBMOD_PROBE_FAIL: %s", why.c_str());
    throw std::runtime_error(why);
}

std::string env(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

struct Started {
    std::unique_ptr<Game> game;
    Started() = default;
    Started(Started&&) = default;
    ~Started() {
        if(!game) return;   // moved from
        game.reset();
        currentGame = nullptr;
        pLocalPlayer = nullptr;
    }
};

Started start(const GameInitSettings& init) {
    Started started;
    started.game = std::make_unique<Game>();
    currentGame = started.game.get();
    started.game->initGame(init);
    return started;
}

/// The Civilization Wars screen's Start handler up to the game itself.
Started startCivWars() {
    GameInitSettings init;
    {
        CivWarsMenu menu;
        menu.seedBox.setText("4242");
        menu.fixedSeedBox.setChecked(true);
        require(menu.prepareStart(init), "Civilization Wars Start did not produce a game");
    }
    require(init.getModName() == "CivWars" && init.isCivilizationWars(), "the Start handler lost Civ Wars");
    return start(init);
}

/// Rule files in the CivWars folder itself; a submod's folder holds only its own files.
bool hasRuleCopies() {
    const std::filesystem::path own = ModManager::instance().getModPath("CivWars");
    for(const char* file : {"ObjectData.ini", "QuantBot Config.ini"})
        if(std::filesystem::exists(own / file)) return true;
    return false;
}

std::string describe(Game& game) {
    const auto& init = game.getGameInitSettings();
    return "mod=" + init.getModName() + " active=" + ModManager::instance().getActiveModName()
        + " revision=" + init.getModRevisionHash() + " config_hash=" + getQuantBotConfig().getConfigHash()
        + " grow=" + std::to_string(int(getQuantBotConfig().force.garrisonGrowRelease))
        + " researchLab=" + std::to_string(int(init.getGameOptions().researchLab));
}

void old() {
    auto started = startCivWars();
    auto& game = *started.game;
    require(!getQuantBotConfig().force.garrisonGrowRelease, "the old Civ Wars game has GrowRelease: " + describe(game));
    require(hasRuleCopies(), "the old Civ Wars start copied no rule files into its folder; not the old layout");
    require(game.saveGame(env("CIVWARS_SUBMOD_PROBE_SAVE")), "the old Civ Wars game was not saved");
    SDL_Log("CIVWARS_SUBMOD_PROBE_OLD: revision=%s config_hash=%s",
            game.getGameInitSettings().getModRevisionHash().c_str(), getQuantBotConfig().getConfigHash().c_str());
}

void current() {
    auto& mods = ModManager::instance();
    const std::string oldRevision = env("CIVWARS_SUBMOD_PROBE_OLD_REVISION");
    const std::string oldHash = env("CIVWARS_SUBMOD_PROBE_OLD_CONFIG_HASH");

    // 1. The update refreshed the CivWars folder: the copied rule files are gone.
    require(!hasRuleCopies(), "the copied ObjectData/QuantBot files in the CivWars folder survived the update");
    require(mods.getRuleChain("CivWars") == std::vector<std::string>{"CivWars", "dunecity"},
            "CivWars is not Dune City's submod");
    require(OnlineModPolicy::approved("CivWars"), "the installed CivWars submod is not approved");

    // 2. The player's Dune City choices apply to Civ Wars, except Civ Wars' own Research Lab.
    {
        INIFile config(getConfigFilepath());
        config.setBoolValue(kDuneCityGameOptionsSection, "Hospital Care", false);
        config.setBoolValue(kDuneCityGameOptionsSection, "Research Lab", false);
        require(config.saveChangesTo(getConfigFilepath()), "cannot write the player's Dune City choices");
    }
    require(RandomSkirmish::activateMod("dunecity"), "cannot activate Dune City");
    const auto city = effectiveGameOptions;
    const std::string cityObjects = mods.getActiveObjectDataPath();
    const std::string cityQuantBot = mods.getActiveQuantBotConfigPath();
    require(!city.hospitalCare && !city.researchLab && city.allUnitsForAllHouses,
            "Dune City's effective rules do not hold the player's choices");
    require(RandomSkirmish::activateMod("CivWars"), "cannot activate Civ Wars");
    auto civ = effectiveGameOptions;
    require(civ.researchLab, "Civ Wars lost its own Research Lab to Dune City's choice");
    civ.researchLab = city.researchLab;
    require(civ == city, "Civ Wars' rules differ from Dune City's beyond Research Lab");
    require(mods.getActiveObjectDataPath() == cityObjects && mods.getActiveQuantBotConfigPath() == cityQuantBot,
            "Civ Wars does not read Dune City's ObjectData.ini and QuantBot Config.ini: "
            + mods.getActiveObjectDataPath() + ", " + mods.getActiveQuantBotConfigPath());

    // 3. A new Civ Wars match plays them, with the shipped DEV-style switch.
    {
        auto started = startCivWars();
        auto& game = *started.game;
        const auto& init = game.getGameInitSettings();
        require(getQuantBotConfig().force.garrisonGrowRelease,
                "the shipped QuantBot switch did not reach Civ Wars: " + describe(game));
        require(init.getGameOptions().researchLab && !init.getGameOptions().hospitalCare
                && init.getGameOptions().allUnitsForAllHouses, "the Civ Wars match lost Dune City's rules: " + describe(game));
        require(game.isCitySimEnabled() && game.objectData.data[Unit_Soldier][HOUSE_ATREIDES].weaponrange == 3,
                "the Civ Wars match lost Dune City's city rules");
        require(mods.getActiveModName() == "CivWars" && !hasRuleCopies(),
                "the Civ Wars start ran a snapshot or copied rule files: " + describe(game));
        require(!init.getModRevisionHash().empty() && init.getModRevisionHash() != oldRevision,
                "the new Civ Wars match pins the old revision: " + describe(game));
    }

    // 4. Game Rules saved from Civ Wars are Dune City's choices, never Civ Wars' own Research Lab.
    {
        auto chosen = effectiveGameOptions;
        chosen.hospitalCare = true;
        saveGameOptionsAsDefaults(chosen);
        INIFile config(getConfigFilepath());
        require(config.getBoolValue(kDuneCityGameOptionsSection, "Hospital Care", false),
                "Game Rules saved from Civ Wars did not reach Dune City's choices");
        require(!config.getBoolValue(kDuneCityGameOptionsSection, "Research Lab", true),
                "Civ Wars' Research Lab leaked into Dune City's choices");
        require(!config.hasSection("Game Options CivWars"), "Game Rules wrote a separate Civ Wars section");
    }

    // 5. The old Civ Wars save keeps the revision and QuantBot settings it was saved with.
    {
        auto started = start(GameInitSettings(env("CIVWARS_SUBMOD_PROBE_SAVE")));
        auto& game = *started.game;
        require(game.getGameInitSettings().getModRevisionHash() == oldRevision
                && mods.getActiveModName() == "ws-" + oldRevision,
                "the old save did not load its pinned revision: " + describe(game));
        require(!getQuantBotConfig().force.garrisonGrowRelease && getQuantBotConfig().getConfigHash() == oldHash,
                "the old save inherited the current QuantBot settings: " + describe(game));
    }
}

}

int runCivWarsSubmodProbe() {
    using namespace CivWarsSubmodProbe;
    settings.general.playerName = "Civ Wars submod tester";
    const std::string stage = env("CIVWARS_SUBMOD_PROBE_STAGE");
    SDL_Log("CIVWARS_SUBMOD_PROBE_START: stage=%s active=%s", stage.c_str(),
            ModManager::instance().getActiveModName().c_str());
    if(stage == "old") old();
    else if(stage == "current") current();
    else require(false, "unknown stage " + stage);
    SDL_Log("CIVWARS_SUBMOD_PROBE_PASS: stage=%s", stage.c_str());
    return MENU_QUIT_DEFAULT;
}
