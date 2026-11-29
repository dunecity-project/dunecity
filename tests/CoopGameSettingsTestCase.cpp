#include <catch2/catch_all.hpp>
#include <GameInitSettings.h>
#include <FileClasses/FileManager.h>
#include <MapSeed.h>
#include <globals.h>
#include <SpiceIncome.h>
#include <TechResearch.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>
#include <mod/ModManager.h>
#include <mod/BundledGameOptions.h>
#include <misc/DuneCityCampaign.h>
#include <Network/GameInitSettingsPolicy.h>

#include <vector>
#include <sstream>
#include <limits>
#include <stdexcept>

namespace {
std::string activeTestMod = "vanilla";
constexpr std::size_t Mod12Bytes = 6;
constexpr std::size_t Mod13Bytes = 1;
constexpr std::size_t Mod14Bytes = 1;
constexpr std::size_t Mod15Bytes = 2;
constexpr std::size_t Mod16Bytes = 1;
constexpr std::size_t Mod18ResearchBytes = 6; // pace4 + damage1 + city-rule bits1
constexpr std::size_t Mod19Bytes = 1; // installments bit 0, all-house units bit 2; bit 1 retired
constexpr std::size_t Mod20Bytes = 1; // Custom Game starting tech level
constexpr std::size_t CurrentResearchBytes = Mod18ResearchBytes + Mod19Bytes + Mod20Bytes;
constexpr std::size_t PostMod11Bytes = Mod12Bytes + Mod13Bytes + Mod14Bytes + Mod15Bytes + Mod16Bytes + CurrentResearchBytes;
struct ActiveTestMod {
    explicit ActiveTestMod(const std::string& name) { ModManager::instance().setActiveMod(name); }
    ~ActiveTestMod() { ModManager::instance().setActiveMod("vanilla"); }
};

bool isInitialSpiceTile(TERRAINTYPE terrain) {
    return terrain == Terrain_Spice || terrain == Terrain_ThickSpice;
}

int countInitialSpiceTiles(const MapData& map) {
    int count = 0;
    for(int y = 0; y < map.getSizeY(); ++y) {
        for(int x = 0; x < map.getSizeX(); ++x) {
            if(isInitialSpiceTile(map(x, y))) ++count;
        }
    }
    return count;
}

std::string initialSeededScenario(Uint32 seed, int scale, const std::string& overlays = {}) {
    return "[BASIC]\nVersion=1\nMapScale=" + std::to_string(scale)
        + "\n[MAP]\nSeed=" + std::to_string(seed) + "\n" + overlays;
}

GameInitSettings initialSeededSettings(bool campaign, const std::string& scenario) {
    GameInitSettings init = campaign
        ? GameInitSettings(HOUSE_ATREIDES, SettingsClass::GameOptionsClass{})
        : GameInitSettings(HOUSE_ATREIDES, 8, SettingsClass::GameOptionsClass{});
    init.setScenarioData(scenario);
    return init;
}

std::string initialMapPositions(const std::vector<int>& positions) {
    std::ostringstream result;
    for(size_t i = 0; i < positions.size(); ++i) {
        if(i != 0) result << ',';
        result << positions[i];
    }
    return result.str();
}

void applyInitialFieldReference(MapData& map, int position, int offset) {
    const int centerX = position % 64 - offset;
    const int centerY = position / 64 - offset;
    // Independent full-map oracle: native fields include a Euclidean radius of five.
    for(int y = 0; y < map.getSizeY(); ++y) {
        for(int x = 0; x < map.getSizeX(); ++x) {
            const int dx = x - centerX;
            const int dy = y - centerY;
            if(map(x, y) == Terrain_Sand && dx * dx + dy * dy <= 25)
                map(x, y) = Terrain_Spice;
        }
    }
}

std::string initialSettingsBytes(const GameInitSettings& init) {
    OMemoryStream saved;
    saved.open();
    init.save(saved);
    return {saved.getData(), saved.getDataLength()};
}
}

// Standalone tests use mod identity and path naming without installing mods.
ModManager::ModManager() : checksumsDirty(false), initialized(false) {}
ModManager::~ModManager() = default;
ModManager& ModManager::instance() { static ModManager manager; return manager; }
bool ModManager::isInitialized() const { return activeTestMod != "vanilla"; }
std::string ModManager::getActiveModName() const { return activeTestMod; }
std::string ModManager::getModPath(const std::string& name) const {
    return name.empty() ? modsBasePath : modsBasePath + "/" + name;
}
std::string ModManager::getContentBase(const std::string& name) const {
    return name == "ws-test-tornie" ? "Tornie" : name;
}
bool ModManager::isTornieFamilyContent(const std::string& name) const {
    const auto base = getContentBase(name);
    return base == "Tornie" || base == "TornieLite" || base == "Jericho"
        || base == "JerichoLite" || base == "ArcaKev" || base == "ArcaKevLite";
}
bool ModManager::setActiveMod(const std::string& name) {
    activeTestMod = name;
    activeTornieFamily = isTornieFamilyContent(name);
    return true;
}
ModChecksums ModManager::getEffectiveChecksums() const { return {}; }
bool isHouseAvailable(HOUSETYPE house) { return house >= 0 && house < NUM_HOUSES; }
char getHouseScenarioLetter(HOUSETYPE house) {
    return house == HOUSE_ATREIDES ? 'A' : (house == HOUSE_ORDOS ? 'O' : 'H');
}

// This standalone target has no installed campaign assets and keeps pFileManager null.
// Use the real class layout, but never invent a canonical scenario for fixture tests.
FileManager::~FileManager() = default;
sdl2::RWops_ptr FileManager::openCampaignFile(const std::string&) {
    throw std::runtime_error("Canonical campaign assets are unavailable in standalone settings tests.");
}

static GameInitSettings makeCoop(bool campaign, bool bot, const std::string& botClass = "qBotSupportBrutal") {
    GameInitSettings init(HOUSE_ATREIDES, 8, SettingsClass::GameOptionsClass{});
    init.enableCoop(campaign, "Test co-op");
    init.setCampaignGraphicsSkin(GameInitSettings::GraphicsSkin::Dune2);
    init.setScenarioData("[Atreides]\nBrain=Human\n[Sardaukar]\nBrain=CPU\n");
    GameInitSettings::HouseInfo human(HOUSE_ATREIDES, 1);
    human.graphicsSkin = GameInitSettings::GraphicsSkin::Dune2;
    human.addPlayerInfo({"Host", HUMANPLAYERCLASS});
    human.addPlayerInfo({"Partner", bot ? botClass : std::string(HUMANPLAYERCLASS)});
    init.addHouseInfo(human);
    GameInitSettings::HouseInfo enemy(HOUSE_SARDAUKAR, 2);
    enemy.addPlayerInfo({"Sardaukar", "qBotHard"});
    init.addHouseInfo(enemy);
    return init;
}

TEST_CASE("Initial spice density is derived from immutable saved map tiles", "[city][settings][save][initial-spice]") {
    GameInitSettings init("density.ini",
        "[BASIC]\nVersion=2\n[MAP]\nSizeX=10\nSizeY=2\n"
        "000=~+gGrRlLwW\n001=-^%@OQbBix\n[RANDOMSKIRMISH]\nSpice=0\n",
        false, SettingsClass::GameOptionsClass{});
    REQUIRE(init.getInitialSpiceTilePermille() == 500);
    REQUIRE(init.getInitialSpiceTilePermille() == 500);
    OMemoryStream saved;
    saved.open();
    init.save(saved);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    const GameInitSettings restored(input);
    REQUIRE(restored.getInitialSpiceTilePermille() == 500);
    REQUIRE(init.networkSnapshot("not an INI: binary checkpoint").getInitialSpiceTilePermille() == -1);
    init.setScenarioData("[MAP]\nSizeX=10\nSizeY=1\n000=----------\n[RANDOMSKIRMISH]\nSpice=3\n");
    REQUIRE(init.getInitialSpiceTilePermille() == 0);
    init.setScenarioData("[MAP]\nSizeX=10\nSizeY=1\n000=~\n");
    REQUIRE(init.getInitialSpiceTilePermille() == -1);
    init.setScenarioData("[MAP]\nSeed=123\n");
    REQUIRE(init.getInitialSpiceTilePermille() == -1);
    init.setMapData("[MAP]\nSizeX=10\nSizeY=1\n000=~+--------\nField=0\n");
    REQUIRE(init.getInitialSpiceTilePermille() == 200); // Explicit-grid Field stays ignored.
}

TEST_CASE("Initial terrain counts come from the same immutable saved explicit grid",
          "[settings][save][initial-terrain]") {
    GameInitSettings init("terrain.ini",
        "[BASIC]\nVersion=2\n[MAP]\nSizeX=5\nSizeY=4\n000=%%%%~\n001=%%%%+\n002=%%%@-\n003=G~-@L\n",
        false, SettingsClass::GameOptionsClass{});
    const auto requireGrid = [](const InitialTerrain& terrain) {
        REQUIRE(terrain.known);
        REQUIRE(terrain.tiles == 20);
        REQUIRE(terrain.spice == 5);
        REQUIRE(terrain.thickSpice == 3);
        REQUIRE(terrain.mountain == 2);
        REQUIRE(terrain.rock == 11);
        REQUIRE(terrain.rockWindows == 1);
    };
    requireGrid(init.getInitialTerrain());
    requireGrid(init.getInitialTerrain());
    REQUIRE(init.getInitialSpiceTilePermille() == 250); // The same five spice tiles.
    OMemoryStream saved;
    saved.open();
    init.save(saved);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    const GameInitSettings restored(input);
    requireGrid(restored.getInitialTerrain());
    REQUIRE_FALSE(init.networkSnapshot("not an INI: binary checkpoint").getInitialTerrain().known);
    init.setScenarioData("[MAP]\nSizeX=10\nSizeY=1\n000=~\n");
    REQUIRE_FALSE(init.getInitialTerrain().known);
    init.setScenarioData("[MAP]\nSeed=123\nSizeX=1\nSizeY=1\n000=@\n");
    REQUIRE_FALSE(init.getInitialTerrain().known); // A generator-seeded custom map has no grid.
    init.setMapData("[MAP]\nSizeX=2\nSizeY=1\n000=@-\n");
    REQUIRE(init.getInitialTerrain().known);
    REQUIRE(init.getInitialTerrain().mountain == 1);
    REQUIRE(init.getInitialTerrain().spice == 0);
}

TEST_CASE("Original seeded spice density uses the native crop and saved seed",
          "[settings][campaign][initial-spice]") {
    const bool campaign = GENERATE(false, true);
    const int scale = GENERATE(0, 1, 2);
    const Uint32 seed = GENERATE(Uint32{0}, Uint32{12345}, std::numeric_limits<Uint32>::max());
    const auto native = createMapWithSeed(seed, scale);
    const int expectedSize = scale == 0 ? 62 : (scale == 1 ? 32 : 21);
    REQUIRE(native.getSizeX() == expectedSize);
    REQUIRE(native.getSizeY() == expectedSize);
    const int expected = countInitialSpiceTiles(native) * 1000 / (expectedSize * expectedSize);
    auto init = initialSeededSettings(campaign, initialSeededScenario(seed, scale));
    REQUIRE(init.getInitialSpiceTilePermille() == expected);
    init.setRandomSeed(seed ^ 0x5a5a5a5aU);
    init.setScenarioData(init.getFiledata()); // Invalidate the cache without changing the map.
    REQUIRE(init.getInitialSpiceTilePermille() == expected);
}

TEST_CASE("Seeded blooms remove spice and fields add only native sand",
          "[settings][campaign][initial-spice]") {
    const bool campaign = GENERATE(false, true);
    constexpr Uint32 seed = 12345;
    const auto native = createMapWithSeed(seed, 0);
    std::vector<int> blooms;
    std::vector<int> specials;
    std::vector<int> fields;
    for(int y = 0; y < native.getSizeY(); ++y) {
        for(int x = 0; x < native.getSizeX(); ++x) {
            const int position = (y + 1) * 64 + x + 1;
            if(isInitialSpiceTile(native(x, y))) {
                if((blooms.size() + specials.size()) % 2 == 0) blooms.push_back(position);
                else specials.push_back(position);
            } else if(native(x, y) == Terrain_Sand) {
                fields.push_back(position);
            }
        }
    }
    REQUIRE_FALSE(blooms.empty());
    REQUIRE_FALSE(specials.empty());
    REQUIRE_FALSE(fields.empty());
    const auto removals = "Bloom=" + initialMapPositions(blooms)
        + "\nSpecial=" + initialMapPositions(specials) + "\n";
    auto init = initialSeededSettings(campaign, initialSeededScenario(seed, 0, removals));
    REQUIRE(init.getInitialSpiceTilePermille() == 0);
    const int positive = static_cast<int>(fields.size()) * 1000 / (62 * 62);
    REQUIRE(positive > 0);
    init.setMapData(initialSeededScenario(seed, 0, removals
        + "Field=" + initialMapPositions(fields)
        + "\nSpiceVariantPercent=15\nSpiceVariantSeed=987\nSpiceVariantVersion=2\n"));
    REQUIRE(init.getInitialSpiceTilePermille() == positive);
}

TEST_CASE("Seeded field circles preserve blooms, dunes and rock at cropped edges",
          "[settings][campaign][initial-spice]") {
    const int scale = GENERATE(0, 1, 2);
    constexpr Uint32 seed = 12345;
    auto expected = createMapWithSeed(seed, scale);
    const int size = expected.getSizeX();
    const int offset = scale == 0 ? 1 : (scale == 1 ? 16 : 11);
    const int middle = size / 2;
    const int bloom = offset * 64 + offset;
    const int special = (offset + middle) * 64 + offset + middle;
    expected(0, 0) = Terrain_SpiceBloom;
    expected(middle, middle) = Terrain_SpecialBloom;
    const int beforeFields = countInitialSpiceTiles(expected);
    const std::vector<int> fields{
        (offset + middle) * 64 + offset - 2, // Outside the crop, still reaches edge sand.
        (offset + 2) * 64 + offset + 2,
        (offset + size - 3) * 64 + offset + size - 3,
        special, special // Bloom centres stay blooms, repeated fields do not add twice.
    };
    for(const int position : fields) applyInitialFieldReference(expected, position, offset);
    REQUIRE(countInitialSpiceTiles(expected) > beforeFields);
    auto init = initialSeededSettings(true, initialSeededScenario(seed, scale,
        "Bloom=" + std::to_string(bloom) + "\nSpecial=" + std::to_string(special)
        + "\nField=" + initialMapPositions(fields) + "\n"));
    REQUIRE(init.getInitialSpiceTilePermille() == countInitialSpiceTiles(expected) * 1000 / (size * size));
}

TEST_CASE("Malformed original seeded settings are unknown rather than zero spice",
          "[settings][campaign][initial-spice]") {
    const bool campaign = GENERATE(false, true);
    const std::vector<std::string> invalid{
        "", "[MAP]\nSeed=12345\n", "[BASIC]\nMapScale=0\n[MAP]\n",
        initialSeededScenario(12345, -1), initialSeededScenario(12345, 3),
        "[BASIC]\nMapScale=0oops\n[MAP]\nSeed=12345\n",
        "[BASIC]\nMapScale=0\n[MAP]\nSeed=garbage\n",
        "[BASIC]\nMapScale=0\n[MAP]\nSeed=-1\n",
        "[BASIC]\nMapScale=0\n[MAP]\nSeed=4294967296\n",
        "[BASIC]\nMapScale=0\n[MAP]\nSeed=12345suffix\n",
        "[BASIC]\nVersion=garbage\nMapScale=0\n[MAP]\nSeed=12345\n",
        initialSeededScenario(12345, 0, "Bloom=65oops\n"),
        initialSeededScenario(12345, 0, "Special=2147483648\n"),
        initialSeededScenario(12345, 0, "Field=65,,66\n"),
        initialSeededScenario(12345, 0, "Field=+\n"),
        initialSeededScenario(12345, 0) + std::string("\0checkpoint", 11)
    };
    for(const auto& scenario : invalid) {
        CAPTURE(scenario);
        const auto init = initialSeededSettings(campaign, scenario);
        REQUIRE(init.getInitialSpiceTilePermille() == -1);
    }
    const GameInitSettings custom("seeded.ini", initialSeededScenario(12345, 0),
                                  false, SettingsClass::GameOptionsClass{});
    REQUIRE(custom.getInitialSpiceTilePermille() == -1); // Existing custom-grid contract.
}

TEST_CASE("Saved original scenario density survives cache invalidation and save load",
          "[settings][campaign][save][initial-spice]") {
    const bool campaign = GENERATE(false, true);
    auto init = initialSeededSettings(campaign, initialSeededScenario(12345, 0, "Field=2080\n"));
    const auto beforeQuery = initialSettingsBytes(init);
    const int density = init.getInitialSpiceTilePermille();
    REQUIRE(density > 0);
    REQUIRE(init.getInitialSpiceTilePermille() == density);
    REQUIRE(initialSettingsBytes(init) == beforeQuery); // No cache bytes enter a save.
    IMemoryStream input(beforeQuery.data(), beforeQuery.size());
    const GameInitSettings restored(input);
    REQUIRE(restored.getInitialSpiceTilePermille() == density);
    REQUIRE(restored.getFiledata() == init.getFiledata());
    REQUIRE(init.networkSnapshot(beforeQuery).getInitialSpiceTilePermille() == -1);
    init.setScenarioData("[MAP]\nSeed=invalid\n");
    REQUIRE(init.getInitialSpiceTilePermille() == -1);
    init.setMapData(initialSeededScenario(12345, 0, "Field=2080\n"));
    REQUIRE(init.getInitialSpiceTilePermille() == density);
    REQUIRE(restored.getInitialSpiceTilePermille() == density);
    const GameInitSettings next(init, 2, 0, 0);
    REQUIRE(next.getFiledata().empty());
    REQUIRE(next.getInitialSpiceTilePermille() == -1); // New mission must not inherit the cache.
}

TEST_CASE("Original scenarios require saved map text or an available canonical asset",
          "[settings][campaign][initial-spice]") {
    REQUIRE_FALSE(pFileManager);
    const bool campaign = GENERATE(false, true);
    auto init = initialSeededSettings(campaign, {});
    REQUIRE(init.getInitialSpiceTilePermille() == -1);
    init.setScenarioData("[BASIC]\nVersion=2\n[MAP]\nSizeX=10\nSizeY=1\n000=~+gGrRlLwW\n");
    REQUIRE(init.getInitialSpiceTilePermille() == 1000);
    const auto bytes = initialSettingsBytes(init);
    IMemoryStream input(bytes.data(), bytes.size());
    const GameInitSettings restored(input);
    REQUIRE(restored.getInitialSpiceTilePermille() == 1000);
}

TEST_CASE("Original damage is a shared rule preserved by setup, saves and campaigns", "[damage][network][save]") {
    SettingsClass::GameOptionsClass balanced;
    balanced.originalUnitDamage = false;
    auto classic = balanced;
    classic.originalUnitDamage = true;
    REQUIRE(classic != balanced);
    REQUIRE(classic.getHash() != balanced.getHash());

    auto original = makeCoop(true, false);
    original.setGameOptions(classic);
    OMemoryStream out; out.open(); original.save(out);
    IMemoryStream input(out.getData(), out.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions().originalUnitDamage);
    REQUIRE(restored.getGameOptions().getHash() == classic.getHash());

    SECTION("MOD5 defaults the new rule off without consuming following save bytes") {
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = '5';
        // Everything MOD5 does not know about: the MOD6 rule byte, MOD7's count plus one
        // factor per house, MOD8's plan-sites byte, MOD9's ground-steps byte, MOD10's two
        // planned-construction bytes, MOD11's city-year byte and the MOD12..MOD14 bytes.
        // Removed so what follows is unmistakably not part of the block.
        bytes.resize(bytes.size() - (PostMod11Bytes + 1 + 4 + 4 * original.getHouseInfoList().size() + 1 + 1 + 2 + 1));
        bytes.append("tail");
        IMemoryStream oldInput(bytes.data(), bytes.size());
        GameInitSettings old(oldInput);
        REQUIRE_FALSE(old.getGameOptions().originalUnitDamage);
        REQUIRE(oldInput.readUint8() == static_cast<Uint8>('t'));
    }
}

TEST_CASE("Plan building sites participates in match identity and save compatibility",
          "[preplace][network][save]") {
    SettingsClass::GameOptionsClass planned;
    planned.planBuildingSites = true;
    auto buildFirst = planned;
    buildFirst.planBuildingSites = false;
    REQUIRE(buildFirst != planned);
    REQUIRE(buildFirst.getHash() != planned.getHash());

    auto original = makeCoop(true, false);
    original.setGameOptions(buildFirst);
    OMemoryStream out; out.open(); original.save(out);
    IMemoryStream input(out.getData(), out.getDataLength());
    GameInitSettings restored(input);
    REQUIRE_FALSE(restored.getGameOptions().planBuildingSites);
    REQUIRE(restored.getGameOptions().getHash() == buildFirst.getHash());

    SECTION("MOD7 and older default the rule on without consuming following bytes") {
        const char older = GENERATE('4', '5', '6', '7');
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = older;
        std::size_t trailing = PostMod11Bytes + 1 + 2 + 1 + 1;                // MOD14 through MOD8
        if(older < '7') trailing += 4 + 4 * original.getHouseInfoList().size(); // MOD7
        if(older < '6') trailing += 1;                                       // MOD6 rule byte
        if(older < '5') trailing += 4;                                       // MOD5 yard limit
        bytes.resize(bytes.size() - trailing);
        bytes.append("tail");
        IMemoryStream oldInput(bytes.data(), bytes.size());
        GameInitSettings old(oldInput);
        REQUIRE(old.getGameOptions().planBuildingSites);
        REQUIRE(oldInput.readUint8() == static_cast<Uint8>('t'));
    }

    SECTION("an announced MOD8 rule byte that is not there is a truncated stream") {
        std::string bytes(out.getData(), out.getDataLength());
        bytes.resize(bytes.size() - PostMod11Bytes - 5);   // MOD14 through the missing MOD8 byte
        IMemoryStream truncated(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(truncated); }());
    }
}

TEST_CASE("Continuous ground steps participates in match identity and save compatibility",
          "[movement][network][save]") {
    SettingsClass::GameOptionsClass legacy;
    legacy.continuousGroundSteps = false;
    auto continuous = legacy;
    continuous.continuousGroundSteps = true;
    REQUIRE(continuous != legacy);
    REQUIRE(continuous.getHash() != legacy.getHash());

    auto original = makeCoop(true, false);
    original.setGameOptions(continuous);
    OMemoryStream out; out.open(); original.save(out);
    IMemoryStream input(out.getData(), out.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions().continuousGroundSteps);
    REQUIRE(restored.getGameOptions().getHash() == continuous.getHash());

    SECTION("MOD8 streams keep the rule off without consuming following bytes") {
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = '8';
        bytes.resize(bytes.size() - PostMod11Bytes - 4);   // MOD14 through MOD9, which MOD8 does not own
        bytes.append("tail");
        IMemoryStream oldInput(bytes.data(), bytes.size());
        GameInitSettings old(oldInput);
        REQUIRE_FALSE(old.getGameOptions().continuousGroundSteps);
        REQUIRE(oldInput.readUint8() == static_cast<Uint8>('t'));
    }

    SECTION("an announced MOD9 rule byte that is not there is a truncated stream") {
        std::string bytes(out.getData(), out.getDataLength());
        bytes.resize(bytes.size() - PostMod11Bytes - 4);   // MOD14 through the missing MOD9 byte
        IMemoryStream truncated(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(truncated); }());
    }
}

TEST_CASE("The planned-construction rules participate in match identity and save compatibility",
          "[preplace][network][save]") {
    SettingsClass::GameOptionsClass current;
    REQUIRE(current.retryPlannedPlacement);
    REQUIRE(current.sharedYardQueue);
    auto noRetry = current;
    noRetry.retryPlannedPlacement = false;
    REQUIRE(noRetry.getHash() != current.getHash());
    auto ownQueues = current;
    ownQueues.sharedYardQueue = false;
    REQUIRE(ownQueues.getHash() != current.getHash());
    REQUIRE(ownQueues != current);

    auto original = makeCoop(true, false);
    original.setGameOptions(current);
    OMemoryStream out; out.open(); original.save(out);

    SECTION("both rules round-trip independently") {
        auto mixed = makeCoop(true, false);
        auto options = current;
        options.retryPlannedPlacement = false;
        mixed.setGameOptions(options);
        OMemoryStream mixedOut; mixedOut.open(); mixed.save(mixedOut);
        IMemoryStream in(mixedOut.getData(), mixedOut.getDataLength());
        GameInitSettings restored(in);
        REQUIRE_FALSE(restored.getGameOptions().retryPlannedPlacement);
        REQUIRE(restored.getGameOptions().sharedYardQueue);
    }

    SECTION("MOD9 and older streams read both rules off without consuming following bytes") {
        // A save or replay recorded before the rules existed must replay with the legacy behaviour.
        const char older = GENERATE('8', '9');
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = older;
        bytes.resize(bytes.size() - PostMod11Bytes - (older == '8' ? 4 : 3));
        bytes.append("tail");
        IMemoryStream oldInput(bytes.data(), bytes.size());
        GameInitSettings old(oldInput);
        REQUIRE_FALSE(old.getGameOptions().retryPlannedPlacement);
        REQUIRE_FALSE(old.getGameOptions().sharedYardQueue);
        REQUIRE(oldInput.readUint8() == static_cast<Uint8>('t'));
    }

    SECTION("an announced MOD10 rule byte that is not there is a truncated stream") {
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = 'A';
        bytes.resize(bytes.size() - PostMod11Bytes - 2);   // MOD14..MOD11 and the missing last MOD10 byte
        IMemoryStream truncated(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(truncated); }());
    }
}

TEST_CASE("Slow City Year participates in match identity and save compatibility",
          "[citybudget][network][save]") {
    SettingsClass::GameOptionsClass current;
    REQUIRE(current.slowCityYear);
    auto classic = current;
    classic.slowCityYear = false;
    REQUIRE(classic != current);
    REQUIRE(classic.getHash() != current.getHash());

    auto original = makeCoop(true, false);
    original.setGameOptions(classic);
    OMemoryStream out; out.open(); original.save(out);

    SECTION("the rule round-trips") {
        IMemoryStream in(out.getData(), out.getDataLength());
        GameInitSettings restored(in);
        REQUIRE_FALSE(restored.getGameOptions().slowCityYear);
        REQUIRE(restored.getGameOptions().getHash() == classic.getHash());
    }

    SECTION("MOD10 streams (1.0.860) keep the 60 s year and their planned-construction rules") {
        auto planned = current;
        planned.retryPlannedPlacement = false;
        auto mod10 = makeCoop(true, false);
        mod10.setGameOptions(planned);
        OMemoryStream mod10Out; mod10Out.open(); mod10.save(mod10Out);
        std::string bytes(mod10Out.getData(), mod10Out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = 'A';
        bytes.resize(bytes.size() - PostMod11Bytes);
        bytes.back() = 't';   // MOD10 does not own the MOD11 byte; it is the following data
        IMemoryStream oldInput(bytes.data(), bytes.size());
        GameInitSettings old(oldInput);
        REQUIRE_FALSE(old.getGameOptions().slowCityYear);
        REQUIRE_FALSE(old.getGameOptions().retryPlannedPlacement);
        REQUIRE(old.getGameOptions().sharedYardQueue);
        REQUIRE(oldInput.readUint8() == static_cast<Uint8>('t'));
    }

    SECTION("an announced MOD11 byte that is not there is a truncated stream") {
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = 'B';
        bytes.resize(bytes.size() - PostMod11Bytes - 1);
        IMemoryStream truncated(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(truncated); }());
    }
}

/// A two-row lobby with explicit factors. The first row's house can be left on Random, which
/// is exactly the case house-identity matching cannot serve.
static GameInitSettings makeSpiceLobby(Uint32 firstFactor, Uint32 secondFactor,
                                       bool firstIsRandom = false) {
    GameInitSettings init(HOUSE_ATREIDES, 8, SettingsClass::GameOptionsClass{});
    init.enableCoop(false, "Test spice");
    init.setScenarioData("[Atreides]\nBrain=Human\n[Sardaukar]\nBrain=CPU\n");
    GameInitSettings::HouseInfo first(firstIsRandom ? HOUSE_INVALID : HOUSE_ATREIDES, 1);
    first.graphicsSkin = GameInitSettings::GraphicsSkin::Dune2;
    first.spiceIncomeMultiplier = firstFactor;
    first.addPlayerInfo({"Host", HUMANPLAYERCLASS});
    first.addPlayerInfo({"Partner", HUMANPLAYERCLASS});
    init.addHouseInfo(first);
    GameInitSettings::HouseInfo second(HOUSE_SARDAUKAR, 2);
    second.spiceIncomeMultiplier = secondFactor;
    second.addPlayerInfo({"Sardaukar", "qBotHard"});
    init.addHouseInfo(second);
    return init;
}

TEST_CASE("Spice income factors survive the wire and default to 1x in every older format",
          "[spiceincome][network][save]") {
    // Row order, not house identity: these two rows are a shared house and an enemy, and a
    // custom lobby can leave either on Random.
    const auto host = makeSpiceLobby(4, 2);

    OMemoryStream out; out.open(); host.save(out);
    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings client(in);
    REQUIRE(client.getHouseInfoList().at(0).spiceIncomeMultiplier == 4);
    REQUIRE(client.getHouseInfoList().at(1).spiceIncomeMultiplier == 2);
    // The rest of the row is untouched by the new block.
    REQUIRE(client.getHouseInfoList().at(0).graphicsSkin == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(client.getHouseInfoList().at(0).team == 1);
    // A snapshot handed to a joining peer keeps the factors it was built with.
    GameInitSettings next(client, 11, 0, 0);
    REQUIRE(next.getHouseInfoList().at(0).spiceIncomeMultiplier == 4);

    SECTION("a row that is still Random carries its own factor") {
        const auto random = makeSpiceLobby(5, 1, true);
        OMemoryStream randomOut; randomOut.open(); random.save(randomOut);
        IMemoryStream randomIn(randomOut.getData(), randomOut.getDataLength());
        GameInitSettings parsed(randomIn);
        REQUIRE(parsed.getHouseInfoList().at(0).houseID == HOUSE_INVALID);
        REQUIRE(parsed.getHouseInfoList().at(0).spiceIncomeMultiplier == 5);
    }

    SECTION("every marker before MOD7 means 1x and leaves the following bytes alone") {
        const char older = GENERATE('!', '2', '3', '4', '5', '6');
        std::string bytes(out.getData(), out.getDataLength());
        const auto marker = bytes.rfind("KDOM");
        REQUIRE(marker != std::string::npos);
        bytes[marker] = older;
        // Strip what that older marker cannot account for, so the tail is unambiguous.
        std::size_t trailing = PostMod11Bytes + 1 + 2 + 1 + 1 + 4 + 4 * host.getHouseInfoList().size(); // MOD14 through MOD7
        if(older < '6') trailing += 1;                                   // MOD6 rule byte
        if(older < '5') trailing += 4;                                   // MOD5 yard limit
        bytes.resize(bytes.size() - trailing);
        bytes.append("tail");
        IMemoryStream oldInput(bytes.data(), bytes.size());
        if(older == '!' || older == '2' || older == '3') {
            // MOD1..MOD3 stop before the Workshop descriptors, so the strings that follow are
            // not theirs to read; this format is only reachable from a genuinely old stream.
            // What matters here is that nothing claims a factor.
            GameInitSettings old(oldInput);
            for(const auto& houseInfo : old.getHouseInfoList()) {
                REQUIRE(houseInfo.spiceIncomeMultiplier == SpiceIncome::kDefault);
            }
        } else {
            GameInitSettings old(oldInput);
            for(const auto& houseInfo : old.getHouseInfoList()) {
                REQUIRE(houseInfo.spiceIncomeMultiplier == SpiceIncome::kDefault);
            }
            REQUIRE(oldInput.readUint8() == static_cast<Uint8>('t'));
        }
    }

    SECTION("an announced MOD7 block that is not there is a truncated stream, not an old one") {
        std::string bytes(out.getData(), out.getDataLength());
        bytes.resize(bytes.size() - PostMod11Bytes - 4 - 5);   // MOD14 through MOD8 and the last factor
        IMemoryStream truncated(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(truncated); }());
    }

    SECTION("an explicitly encoded factor outside the range is refused, never clamped") {
        const Uint32 bad = GENERATE(0u, SpiceIncome::kMax + 1, 0xFFFFFFFFu);
        std::string bytes(out.getData(), out.getDataLength());
        REQUIRE(bytes.size() > PostMod11Bytes + 9);
        // The final row factor precedes the MOD8..MOD14 rule bytes.
        for(int shift = 0; shift < 4; ++shift) {
            bytes[bytes.size() - PostMod11Bytes - 9 + shift] = static_cast<char>((bad >> (8 * shift)) & 0xFF);
        }
        IMemoryStream hostile(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(hostile); }());
    }

    SECTION("a factor count beyond the lobby's rows is refused before anything is read") {
        std::string bytes(out.getData(), out.getDataLength());
        const std::size_t countAt = bytes.size() - (PostMod11Bytes + 1 + 2 + 1 + 1 + 4 + 4 * host.getHouseInfoList().size());
        // Shortened lists must not silently default the omitted rows; extra entries must not
        // be consumed as if they belonged to nonexistent rows either.
        const Uint32 absurd = GENERATE(0u, 1u, 3u, 9u, 0x7FFFFFFFu);
        for(int shift = 0; shift < 4; ++shift) {
            bytes[countAt + shift] = static_cast<char>((absurd >> (8 * shift)) & 0xFF);
        }
        IMemoryStream hostile(bytes.data(), bytes.size());
        REQUIRE_THROWS([&] { GameInitSettings parsed(hostile); }());
    }

    SECTION("the writer refuses to persist a factor it would not accept back") {
        const auto broken = makeSpiceLobby(1, SpiceIncome::kMax + 1);
        OMemoryStream brokenOut; brokenOut.open();
        REQUIRE_THROWS(broken.save(brokenOut));
    }
}

TEST_CASE("Co-op settings preserve shared control, scenario identity and seed over the wire", "[coop][network]") {
    const bool campaign = GENERATE(false, true);
    const bool bot = GENERATE(false, true);
    // The partner travels as its class whatever its role: Builder, Fighter or Builder + Fighter.
    const std::string botClass = GENERATE(as<std::string>{}, "qBotSupportBrutal", "qBotFighterBrutal", "qBotHard");
    const auto host = makeCoop(campaign, bot, botClass);
    OMemoryStream out; out.open(); host.save(out);
    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings client(in);
    REQUIRE(client.getGameType() == host.getGameType());
    REQUIRE(isNetworkGameType(client.getGameType()));
    REQUIRE(client.isMultiplePlayersPerHouse());
    REQUIRE(client.getHouseID() == HOUSE_ATREIDES);
    REQUIRE(client.getMission() == 8);
    REQUIRE(client.getRandomSeed() == host.getRandomSeed());
    REQUIRE(client.getFiledata() == host.getFiledata());
    REQUIRE(client.getHouseInfoList().size() == 2);
    const auto& shared = client.getHouseInfoList().front();
    REQUIRE(shared.team == 1);
    REQUIRE(shared.graphicsSkin == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(client.getHouseInfoList().back().graphicsSkin == GameInitSettings::GraphicsSkin::SimCity);
    REQUIRE(client.getCampaignGraphicsSkin() == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(shared.playerInfoList.size() == 2);
    REQUIRE(shared.playerInfoList.back().playerClass == (bot ? botClass : std::string(HUMANPLAYERCLASS)));
    REQUIRE(client.getHouseInfoList().back().houseID == HOUSE_SARDAUKAR);
    REQUIRE(client.getHouseInfoList().back().team == 2);
}

TEST_CASE("Next co-op mission retains controllers and progress but discards old scenario bytes", "[coop][campaign]") {
    const bool bot = GENERATE(false, true);
    const auto previous = makeCoop(true, bot);
    GameInitSettings next(previous, 11, 0x123, 0x42);
    REQUIRE(next.getGameType() == GameType::CampaignCoop);
    REQUIRE(next.getCampaignGraphicsSkin() == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(next.getFilename() == "SCENA011.INI");
    REQUIRE(next.getFiledata().empty());
    REQUIRE(next.getAlreadyPlayedRegions() == 0x123);
    REQUIRE(next.getAlreadyShownTutorialHints() == 0x42);
    REQUIRE(next.getHouseInfoList().front().playerInfoList.size() == 2);
    REQUIRE(next.getHouseInfoList().front().playerInfoList.back().playerClass
        == previous.getHouseInfoList().front().playerInfoList.back().playerClass);
    REQUIRE(next.getHouseInfoList().front().playerInfoList.back().playerName
        == previous.getHouseInfoList().front().playerInfoList.back().playerName);
}

TEST_CASE("Campaign save lobby reads mod header and setup colors without consuming game state", "[coop][save]") {
    const unsigned version = GENERATE(9806u, 9814u, 9836u);
    GameInitSettings saved(HOUSE_ATREIDES, SettingsClass::GameOptionsClass{});
    const auto setup = makeCoop(true, false).getHouseInfoList();
    for(const auto& house : setup) saved.addHouseInfo(house);
    OMemoryStream out; out.open();
    out.writeUint32(SAVEMAGIC); out.writeUint32(version); out.writeString("DuneCity1.0.850");
    out.writeString("vanilla"); out.writeString("checksum");
    saved.save(out);
    out.writeUint32(setup.size());
    for(const auto& house : setup) house.save(out);
    if(version >= 9814) {
        out.writeUint32(0x53434F4C); out.writeUint32(setup.size());
        for(const auto& house : setup) out.writeSint32(house.houseID);
    }
    out.writeUint32(0xabcdef01);
    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings::HouseInfoList houses;
    const auto parsed = GameInitSettings::readSaveSetup(in, houses);
    REQUIRE(parsed.getGameType() == GameType::Campaign);
    REQUIRE(parsed.getHouseID() == HOUSE_ATREIDES);
    // The release that wrote the save, for its shipped mod's version stamp; never serialized.
    REQUIRE(parsed.getSavedGameVersion() == "1.0.850");
    REQUIRE(houses.size() == 2);
    REQUIRE(houses.front().graphicsSkin == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(houses.back().graphicsSkin == GameInitSettings::GraphicsSkin::SimCity);
    REQUIRE(houses.back().houseID == HOUSE_SARDAUKAR);
    REQUIRE(in.readUint32() == 0xabcdef01);
}

/**
    Writes the setup metadata of a savegame: the resolved rows, their colours and - from
    SAVEGAMEVERSION 9851 - their spice factors, followed by a sentinel so a test can prove the
    reader stopped where it should.
*/
static void writeSavedSetup(OMemoryStream& out, Uint32 version,
                            const GameInitSettings& init,
                            const GameInitSettings::HouseInfoList& resolved,
                            const std::vector<Uint32>& factors,
                            Uint32 setupMarker = SpiceIncome::kSetupMarker,
                            Uint32 announcedCount = 0xFFFFFFFFu) {
    out.open();
    out.writeUint32(SAVEMAGIC); out.writeUint32(version); out.writeString("test");
    out.writeString("vanilla"); out.writeString("checksum");
    init.save(out);
    out.writeUint32(resolved.size());
    for(const auto& house : resolved) house.save(out);
    out.writeUint32(0x53434F4C); out.writeUint32(resolved.size());
    for(const auto& house : resolved) out.writeSint32(house.houseID);
    if(version >= SpiceIncome::kFirstSavegameVersion) {
        out.writeUint32(setupMarker);
        out.writeUint32(announcedCount == 0xFFFFFFFFu
            ? static_cast<Uint32>(factors.size()) : announcedCount);
        for(const Uint32 factor : factors) out.writeUint32(factor);
    }
    out.writeUint32(0xabcdef01);
}

TEST_CASE("A saved lobby reads the resolved spice factor of a row that was played as Random",
          "[spiceincome][coop][save]") {
    // The match that was saved: the lobby row said Random, the engine bound it to Ordos, and
    // that row earned at 3x. The init data still says HOUSE_INVALID - which is exactly why
    // the factor cannot be recovered by matching houses, and why SMUL exists.
    const auto init = makeSpiceLobby(3, 2, true);
    GameInitSettings::HouseInfoList resolved;
    GameInitSettings::HouseInfo bound(HOUSE_ORDOS, 1);
    bound.addPlayerInfo({"Host", HUMANPLAYERCLASS});
    resolved.push_back(bound);
    GameInitSettings::HouseInfo enemy(HOUSE_SARDAUKAR, 2);
    enemy.addPlayerInfo({"Sardaukar", "qBotHard"});
    resolved.push_back(enemy);

    // 9850 is the format before the block existed. Its GameInitSettings is still written by
    // this build, so it does carry MOD7 - and the setup rows must *still* come out at 1x,
    // proving the reader never falls back to matching them against the init rows.
    const Uint32 version = GENERATE(9850u, SpiceIncome::kFirstSavegameVersion);
    OMemoryStream out;
    writeSavedSetup(out, version, init, resolved, {3, 2});

    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings::HouseInfoList houses;
    const auto parsed = GameInitSettings::readSaveSetup(in, houses);
    REQUIRE(houses.size() == 2);
    REQUIRE(houses.front().houseID == HOUSE_ORDOS);
    REQUIRE(parsed.getHouseInfoList().front().houseID == HOUSE_INVALID);
    if(version >= SpiceIncome::kFirstSavegameVersion) {
        REQUIRE(houses.front().spiceIncomeMultiplier == 3);
        REQUIRE(houses.back().spiceIncomeMultiplier == 2);
    } else {
        REQUIRE(houses.front().spiceIncomeMultiplier == SpiceIncome::kDefault);
        REQUIRE(houses.back().spiceIncomeMultiplier == SpiceIncome::kDefault);
    }
    REQUIRE(in.readUint32() == 0xabcdef01);
}

TEST_CASE("A saved lobby refuses malformed spice setup metadata", "[spiceincome][coop][save]") {
    const auto init = makeSpiceLobby(2, 2);
    GameInitSettings::HouseInfoList resolved;
    GameInitSettings::HouseInfo first(HOUSE_ATREIDES, 1);
    first.addPlayerInfo({"Host", HUMANPLAYERCLASS});
    resolved.push_back(first);
    GameInitSettings::HouseInfo second(HOUSE_SARDAUKAR, 2);
    second.addPlayerInfo({"Sardaukar", "qBotHard"});
    resolved.push_back(second);

    const auto refuses = [&](const OMemoryStream& bytes) {
        IMemoryStream in(bytes.getData(), bytes.getDataLength());
        GameInitSettings::HouseInfoList houses;
        REQUIRE_THROWS(GameInitSettings::readSaveSetup(in, houses));
    };

    SECTION("a missing marker") {
        OMemoryStream out;
        writeSavedSetup(out, SpiceIncome::kFirstSavegameVersion, init, resolved, {2, 2}, 0x4C554D53);
        refuses(out);
    }
    SECTION("a count that disagrees with the saved rows") {
        OMemoryStream out;
        writeSavedSetup(out, SpiceIncome::kFirstSavegameVersion, init, resolved, {2, 2},
                        SpiceIncome::kSetupMarker, 1);
        refuses(out);
    }
    SECTION("a factor outside the accepted range") {
        const Uint32 bad = GENERATE(0u, SpiceIncome::kMax + 1, 0xFFFFFFFFu);
        OMemoryStream out;
        writeSavedSetup(out, SpiceIncome::kFirstSavegameVersion, init, resolved, {2, bad});
        refuses(out);
    }
}

TEST_CASE("Hosting a saved co-op game keeps the rows it was handed", "[spiceincome][coop][save]") {
    // configureCoopSave takes the resolved rows as supplied, so whatever SMUL produced has to
    // reach the hosted lobby unchanged, and a planned future enemy keeps its own factor.
    const auto saved = makeSpiceLobby(4, 5);
    GameInitSettings::HouseInfoList actual{saved.getHouseInfoList().front()};
    OMemoryStream header; header.open();
    header.writeUint32(SAVEMAGIC); header.writeUint32(SAVEGAMEVERSION); header.writeString("test");
    const std::string bytes(reinterpret_cast<const char*>(header.getData()), header.getDataLength());
    GameInitSettings loaded("campaign.dls", bytes, "Host");
    loaded.configureCoopSave(saved, actual);
    REQUIRE(loaded.getHouseInfoList().size() == 2);
    REQUIRE(loaded.getHouseInfoList().front().spiceIncomeMultiplier == 4);
    REQUIRE(loaded.getHouseInfoList().back().spiceIncomeMultiplier == 5);
}

TEST_CASE("Malformed co-op save header is rejected", "[coop][save]") {
    OMemoryStream out; out.open(); out.writeUint32(0);
    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings::HouseInfoList houses;
    REQUIRE_THROWS(GameInitSettings::readSaveSetup(in, houses));
}

TEST_CASE("Hosting an existing campaign preserves progress and missing future enemy slots", "[coop][save]") {
    auto saved = makeCoop(true, false);
    GameInitSettings::HouseInfoList actual{saved.getHouseInfoList().front()};
    OMemoryStream header; header.open();
    header.writeUint32(SAVEMAGIC); header.writeUint32(SAVEGAMEVERSION); header.writeString("test");
    const std::string bytes(reinterpret_cast<const char*>(header.getData()), header.getDataLength());
    GameInitSettings loaded("campaign.dls", bytes, "Host");
    loaded.configureCoopSave(saved, actual);
    loaded.enableCoop(true, "Hosted campaign");
    REQUIRE(loaded.getGameType() == GameType::LoadCoop);
    REQUIRE(loaded.getCampaignGraphicsSkin() == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(loaded.getHouseInfoList().front().graphicsSkin == GameInitSettings::GraphicsSkin::Dune2);
    REQUIRE(loaded.getHouseID() == HOUSE_ATREIDES);
    REQUIRE(loaded.getMission() == saved.getMission());
    REQUIRE(loaded.getFiledata() == bytes);
    REQUIRE(loaded.getHouseInfoList().size() == 2);
    REQUIRE(loaded.getHouseInfoList().back().houseID == HOUSE_SARDAUKAR);
    REQUIRE_FALSE(loaded.getGameOptions().immortalHumanPlayer);
}

TEST_CASE("Campaign start levels choose the first scenario and retain campaign progression", "[campaign][save]") {
    const int level = GENERATE(1, 2, 3, 4, 5, 6, 7, 8, 9);
    const int first[] = {1, 2, 5, 8, 11, 14, 17, 20, 22};
    GameInitSettings init(HOUSE_ATREIDES, SettingsClass::GameOptionsClass{}, level);
    REQUIRE(init.getGameType() == GameType::Campaign);
    REQUIRE(init.getMission() == first[level - 1]);
    const std::string filename = "SCENA0" + std::string(first[level - 1] < 10 ? "0" : "") + std::to_string(first[level - 1]) + ".INI";
    REQUIRE(init.getFilename() == filename);
    REQUIRE(init.getModName() == "vanilla");
    OMemoryStream out; out.open(); init.save(out);
    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings loaded(in);
    REQUIRE(loaded.getGameType() == GameType::Campaign);
    REQUIRE(loaded.getMission() == first[level - 1]);
    GameInitSettings next(loaded, level < 9 ? first[level] : 22, 0x42, 0x10);
    REQUIRE(next.getGameType() == GameType::Campaign);
    REQUIRE(next.getModName() == init.getModName());
    REQUIRE(next.getAlreadyPlayedRegions() == 0x42);
}

TEST_CASE("Invalid campaign start levels fail before loading a scenario", "[campaign]") {
    const int level = GENERATE(-1, 0, 10, 22);
    REQUIRE_THROWS_AS(GameInitSettings(HOUSE_ATREIDES, SettingsClass::GameOptionsClass{}, level), std::invalid_argument);
}

// Stefan, 2026-11-26: the DuneCity Campaign started at Mission 10 as a full campaign crashed the game
// ("Campaign level must be between 1 and 9"): the menu mapped the mission through an original level.
TEST_CASE("Every DuneCity campaign mission starts as a campaign and as a single mission", "[campaign][dunecity]") {
    const int mission = GENERATE(range(1, DuneCityCampaign::kMissions + 1));
    for(const bool single : {false, true}) {
        CAPTURE(mission, single);
        const GameInitSettings init = GameInitSettings::duneCityCampaign(mission, single, SettingsClass::GameOptionsClass{});
        REQUIRE(init.isDuneCityCampaign());
        REQUIRE(init.getGameType() == (single ? GameType::Skirmish : GameType::Campaign));
        REQUIRE(init.getHouseID() == DuneCityCampaign::kHouse);
        REQUIRE(init.getMission() == mission);
        REQUIRE(init.getFilename() == DuneCityCampaign::scenarioFilename(mission));
    }
    REQUIRE_THROWS_AS(GameInitSettings::duneCityCampaign(DuneCityCampaign::kMissions + 1, false,
                                                         SettingsClass::GameOptionsClass{}), std::invalid_argument);
}

TEST_CASE("Workshop revisions survive game settings and checkpoint copies", "[workshop][network][save]") {
    auto original = makeCoop(true, false);
    original.setModRevision(std::string(64, 'a'), 7);
    original.setMapRevision(std::string(64, 'b'), 12, "map manifest");
    OMemoryStream out; out.open(); original.save(out);
    IMemoryStream in(out.getData(), out.getDataLength());
    GameInitSettings restored(in);
    REQUIRE(restored.getModRevisionHash() == original.getModRevisionHash());
    REQUIRE(restored.getModRevisionVersion() == 7);
    REQUIRE(restored.getMapRevisionHash() == original.getMapRevisionHash());
    REQUIRE(restored.getMapRevisionVersion() == 12);
    REQUIRE(restored.getMapRevisionManifest() == "map manifest");
    const auto checkpoint = restored.networkSnapshot("saved simulation bytes");
    REQUIRE(checkpoint.getGameType() == GameType::LoadMultiplayer);
    REQUIRE(checkpoint.getModRevisionHash() == original.getModRevisionHash());
    GameInitSettings next(original, 11, 0, 0);
    REQUIRE(next.getModRevisionHash() == original.getModRevisionHash());
}

TEST_CASE("Legacy MOD3 remains readable and truncated MOD14 fails closed", "[workshop][save]") {
    auto original = makeCoop(false, true);
    OMemoryStream out; out.open(); original.save(out);
    std::string bytes(reinterpret_cast<const char*>(out.getData()), out.getDataLength());
    const auto marker = bytes.find("KDOM");
    REQUIRE(marker != std::string::npos);
    SECTION("old graphics marker") {
        bytes[marker] = '3';
        // three strings, two revision integers, yard limit, original damage,
        // then MOD7's factor count/array and the MOD8..MOD14 rule bytes.
        bytes.resize(bytes.size() - 25 - (4 + 4 * original.getHouseInfoList().size()) - 1 - 1 - 2 - 1 - PostMod11Bytes);
        IMemoryStream in(bytes.data(), bytes.size());
        GameInitSettings restored(in);
        REQUIRE(restored.getModRevisionHash().empty());
        REQUIRE(restored.getCampaignGraphicsSkin() == original.getCampaignGraphicsSkin());
    }
    SECTION("new descriptor truncated") {
        bytes.pop_back();
        IMemoryStream in(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(in));
    }
    SECTION("invalid revision hash") {
        original.setModRevision("../../untrusted", 1);
        OMemoryStream invalid; invalid.open(); original.save(invalid);
        IMemoryStream in(invalid.getData(), invalid.getDataLength());
        REQUIRE_THROWS(GameInitSettings(in));
    }
}

static GameInitSettings makeSeparateFactionCoop(bool archon) {
    const std::vector<int> roster{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    auto session = coop::CoopCampaignSession::create("wire-test", "Tornie", roster,
        {HOUSE_ATREIDES, HOUSE_HARKONNEN}, {"Host", "Guest"}, 0x12345678u, true);
    if(archon) {
        session.enableExpandedAllies(true);
        session.configureAlly(0, HOUSE_ATREIDES, HUMANPLAYERCLASS, "Host", {"Host", "Second"});
        session.configureAlly(1, HOUSE_HARKONNEN, HUMANPLAYERCLASS, "Guest", {"Guest", "Fourth"});
        session.configureAlly(2, HOUSE_WILDSPADE, HUMANPLAYERCLASS, "Fifth", {"Fifth", "Sixth"});
        session.configureAlly(3, HOUSE_KLESHMERSH, HUMANPLAYERCLASS, "Seventh", {"Seventh", "Eighth"});
    }
    session.setAlliedControl(true);
    session.setAlliedBuilding(true);
    session.setEasyMode(true);
    session.setExtraEnemyForces(true);
    session.setExtraHardEnemyForces(true);
    session.skipIntroForEasyMode();
    const auto& context = session.context();
    std::ostringstream source;
    source << "[BASIC]\nTechLevel=" << context.stage << "\nCampaignRevision=2\nWinFlags="
        << WINLOSEFLAGS_QUOTA << "\n[COOP_TEMPLATE]\nSchema=1\nMod=Tornie\nStage=" << context.stage
        << "\nSourceFaction=" << context.sourceFaction << "\nOriginalMission="
        << coop::OriginalMissionNumbers[context.stage-1] + context.missionVariant
        << "\nParticipantCount=6\nEnemyFaction1=0\nEnemyFaction2=2\nEnemyFaction3=3\nEnemyFaction4=4\nSharedQuota=2000\n";
    for(int slot = 1; slot <= 6; ++slot) source << "[Player" << slot << "]\nCredits=1500\n";
    for(int ally = 3; ally <= 4; ++ally)
        source << "[COOP_EXTRA_PLAYER" << ally << "]\nCredits=1500\n[COOP_EXTRA_UNITS"
            << ally << "]\n[COOP_EXTRA_STRUCTURES" << ally << "]\n";
    const auto map = session.prepareMap(source.str());
    const auto prepared = coop::readContext(map);
    REQUIRE(prepared);
    SettingsClass::GameOptionsClass options;
    options.alliedControl = true;
    options.alliedBuilding = true;
    options.easyMode = true;
    options.chaosMode = true;
    options.sellingBuildings = false;
    GameInitSettings init("coop.ini", map, "Test separate-faction co-op", archon, options);
    init.setModIdentity("ws-test-tornie", "checksum");
    init.setRandomSeed(0x3456789au);
    for(const auto& slot : prepared->slots) {
        if(!slot.active()) continue;
        GameInitSettings::HouseInfo house(static_cast<HOUSETYPE>(slot.house), slot.team());
        if(slot.playerClass == HUMANPLAYERCLASS) {
            for(const auto& name : slot.humanNames()) house.addPlayerInfo({name, HUMANPLAYERCLASS});
        } else {
            house.addPlayerInfo({slot.playerName, slot.playerClass});
        }
        init.addHouseInfo(house);
    }
    return init;
}

TEST_CASE("MOD12 co-op settings retain faction roles, eight controllers and objectives over the wire",
          "[tornie][coop][network][save]") {
    const bool archon = GENERATE(false, true);
    auto original = makeSeparateFactionCoop(archon);
    OMemoryStream out; out.open(); original.save(out); out.writeUint32(0xabcdef01u);
    IMemoryStream input(out.getData(), out.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(input.readUint32() == 0xabcdef01u);
    REQUIRE(restored.getFiledata() == original.getFiledata());
    REQUIRE(restored.getRandomSeed() == original.getRandomSeed());
    REQUIRE(restored.getGameOptions().getHash() == original.getGameOptions().getHash());
    REQUIRE(restored.getGameOptions().alliedControl);
    REQUIRE(restored.getGameOptions().alliedBuilding);
    REQUIRE(restored.getGameOptions().easyMode);
    REQUIRE(restored.getGameOptions().chaosMode);
    REQUIRE_FALSE(restored.getGameOptions().sellingBuildings);
    const auto& context = restored.getCoopCampaignContext();
    REQUIRE(context);
    REQUIRE(context->stage == 2);
    REQUIRE(context->extraEnemyForces);
    REQUIRE(context->extraHardEnemyForces);
    REQUIRE(context->humanNames().size() == (archon ? 8 : 2));
    REQUIRE(context->slots[1].faction == context->slots[2].faction);
    REQUIRE(context->slots[1].house != context->slots[2].house);
    REQUIRE(restored.getCoopHarvestObjective().quota == (archon ? 4000 : 2000));
    for(const int row : context->alliedSlots()) {
        REQUIRE(restored.isEasyModeHouse(context->slots[row].house));
        REQUIRE(restored.campaignPurchasePrice(100, context->slots[row].house) == 75);
        REQUIRE(restored.campaignStartingCredits(1500, context->slots[row].house) == 2000);
    }
    REQUIRE_FALSE(restored.isEasyModeHouse(context->slots[2].house));
    REQUIRE(restored.campaignPurchasePrice(100, context->slots[2].house) == 100);
    REQUIRE(restored.campaignStartingCredits(1500, context->slots[2].house) == 1500);
    std::string reason;
    REQUIRE(GameInitSettingsPolicy::isAcceptableReceivedGameInitSettings(restored, reason));
    restored.setScenarioData("[BASIC]\n");
    REQUIRE_FALSE(restored.getCoopCampaignContext());
    REQUIRE(restored.getCoopHarvestObjective().quota == 0);
    REQUIRE_FALSE(restored.isEasyModeHouse(HOUSE_ATREIDES));
}

TEST_CASE("MOD12 is append-only and every announced rule byte is required",
          "[tornie][coop][save]") {
    const auto original = makeSeparateFactionCoop(false);
    OMemoryStream out; out.open(); original.save(out);
    std::string encoded(out.getData(), out.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    encoded[marker] = 'C';
    encoded.resize(encoded.size() - Mod13Bytes - Mod14Bytes - Mod15Bytes - Mod16Bytes - CurrentResearchBytes); // Released MOD12 layout.
    SECTION("a MOD11 stream consumes none of the six new fields") {
        auto bytes = encoded;
        REQUIRE(bytes[marker] == 'C');
        bytes[marker] = 'B';
        bytes.resize(bytes.size() - Mod12Bytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
        REQUIRE_FALSE(restored.getGameOptions().alliedControl);
        REQUIRE_FALSE(restored.getGameOptions().alliedBuilding);
        REQUIRE_FALSE(restored.getGameOptions().easyMode);
        REQUIRE_FALSE(restored.getGameOptions().chaosMode);
        REQUIRE(restored.getGameOptions().sellingBuildings);
    }
    SECTION("truncating any part of MOD12 is not mistaken for an old save") {
        const int missing = GENERATE(1, 2, 3, 4, 5, 6);
        auto bytes = encoded;
        bytes.resize(bytes.size() - missing);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("MOD13 shared factory queue is hashed, append-only and required when announced",
          "[factoryqueue][network][save]") {
    SettingsClass::GameOptionsClass current;
    REQUIRE(current.sharedFactoryQueue);
    auto ownQueues = current;
    ownQueues.sharedFactoryQueue = false;
    REQUIRE(ownQueues != current);
    REQUIRE(ownQueues.getHash() != current.getHash());

    auto original = makeSeparateFactionCoop(false);
    OMemoryStream out; out.open(); original.save(out);
    std::string encoded(out.getData(), out.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    encoded[marker] = 'D';
    encoded.resize(encoded.size() - Mod14Bytes - Mod15Bytes - Mod16Bytes - CurrentResearchBytes); // Released MOD13 layout.

    SECTION("both switch states round-trip without consuming following bytes") {
        const bool enabled = GENERATE(false, true);
        auto options = original.getGameOptions();
        options.sharedFactoryQueue = enabled;
        original.setGameOptions(options);
        OMemoryStream saved; saved.open(); original.save(saved); saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a released MOD12 stream keeps every old field and reads the new rule off") {
        auto bytes = encoded;
        bytes[marker] = 'C';
        bytes.resize(bytes.size() - Mod13Bytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        auto expected = original.getGameOptions();
        expected.sharedFactoryQueue = false;
        expected.micropolisLandValue = false;
        expected.trooperAntiAir = false;
        expected.starportPopulation = false;
        expected.mountainScenery = false;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE_FALSE(restored.getGameOptions().sharedFactoryQueue);
        REQUIRE(restored.isChaosCampaignEligible() == original.isChaosCampaignEligible());
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("truncating the MOD13 byte is an error, not a legacy save") {
        auto bytes = encoded;
        bytes.resize(bytes.size() - Mod13Bytes);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("MOD14 Micropolis land value is hashed, append-only and required when announced",
          "[citybudget][network][save]") {
    SettingsClass::GameOptionsClass current;
    REQUIRE(current.micropolisLandValue);
    auto classic = current;
    classic.micropolisLandValue = false;
    REQUIRE(classic != current);
    REQUIRE(classic.getHash() != current.getHash());

    auto original = makeSeparateFactionCoop(false);
    OMemoryStream out; out.open(); original.save(out);
    const std::string encoded(out.getData(), out.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);

    SECTION("both switch states round-trip without consuming following bytes") {
        const bool enabled = GENERATE(false, true);
        auto options = original.getGameOptions();
        options.micropolisLandValue = enabled;
        original.setGameOptions(options);
        OMemoryStream saved; saved.open(); original.save(saved); saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a released MOD13 stream keeps every old field and reads the new rule off") {
        auto bytes = encoded;
        bytes[marker] = 'D';
        bytes.resize(bytes.size() - Mod14Bytes - Mod15Bytes - Mod16Bytes - CurrentResearchBytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        auto expected = original.getGameOptions();
        expected.micropolisLandValue = false;
        expected.trooperAntiAir = false;
        expected.starportPopulation = false;
        expected.mountainScenery = false;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(restored.getGameOptions().getHash() == expected.getHash());
        REQUIRE_FALSE(restored.getGameOptions().micropolisLandValue);
        REQUIRE(restored.isChaosCampaignEligible() == original.isChaosCampaignEligible());
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("truncating the MOD14 byte is an error, not a legacy save") {
        auto bytes = encoded;
        bytes.resize(bytes.size() - Mod14Bytes - Mod15Bytes - Mod16Bytes - CurrentResearchBytes);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("MOD15 Research Lab and Trooper Anti-Air are independent shared saved rules",
          "[research][combat][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE_FALSE(defaults.researchLab);
    REQUIRE(defaults.trooperAntiAir);
    auto changed = defaults;
    changed.researchLab = true;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    changed = defaults;
    changed.trooperAntiAir = false;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    auto original = makeSeparateFactionCoop(false);
    auto options = original.getGameOptions();
    options.researchLab = GENERATE(false, true);
    options.trooperAntiAir = GENERATE(false, true);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    SECTION("all combinations round-trip without consuming the next record") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("released MOD14 streams retain their rules and default both mechanics off") {
        auto bytes = encoded;
        bytes[marker] = 'E';
        bytes.resize(bytes.size() - Mod15Bytes - Mod16Bytes - CurrentResearchBytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.researchLab = false;
        expected.trooperAntiAir = false;
        expected.starportPopulation = false;
        expected.mountainScenery = false;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("every announced MOD15 byte is required") {
        const int missing = GENERATE(1, 2);
        auto bytes = encoded;
        bytes[marker] = 'F';
        bytes.resize(bytes.size() - Mod16Bytes - CurrentResearchBytes - missing);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("The Trooper Ornithopter reach defaults on and its off state is hashed and carried in the MOD15 Trooper byte",
          "[combat][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.trooperOrnithopterReach);
    auto off = defaults;
    off.trooperOrnithopterReach = false;
    REQUIRE(off != defaults);
    REQUIRE(off.getHash() != defaults.getHash());

    auto original = makeSeparateFactionCoop(false);
    auto options = original.getGameOptions();
    options.trooperAntiAir = GENERATE(false, true);
    options.trooperOrnithopterReach = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    // The same setup playing the default rule: the stream every build since MOD15 has written.
    auto plainOptions = options;
    plainOptions.trooperOrnithopterReach = true;
    auto plainSetup = original;
    plainSetup.setGameOptions(plainOptions);
    OMemoryStream plainSaved; plainSaved.open(); plainSetup.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());
    REQUIRE(plain.size() == encoded.size());
    std::vector<std::size_t> changed;
    for(std::size_t i = 0; i < plain.size(); ++i) if(plain[i] != encoded[i]) changed.push_back(i);

    SECTION("only the off state changes the stream, and only bit 1 of the Trooper byte") {
        if(options.trooperOrnithopterReach) {
            REQUIRE(changed.empty());
        } else {
            REQUIRE(changed.size() == 1);
            REQUIRE(static_cast<Uint8>(plain[changed.front()]) == static_cast<Uint8>(options.trooperAntiAir ? 1 : 0));
            REQUIRE(static_cast<Uint8>(encoded[changed.front()]) == static_cast<Uint8>(plain[changed.front()] | 2));
        }
    }
    SECTION("all four states round-trip without consuming the next record") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a stream older than MOD15 plays the current rule") {
        auto bytes = encoded;
        bytes[encoded.rfind("KDOM")] = 'E';
        bytes.resize(bytes.size() - Mod15Bytes - Mod16Bytes - CurrentResearchBytes);
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions().trooperOrnithopterReach);
    }
    SECTION("every bit of the byte is a rule: bit 5 turns City Plane Carpet Bombing off") {
        if(!options.trooperOrnithopterReach) {
            auto bytes = encoded;
            bytes[changed.front()] = static_cast<char>(0x20 | 1);
            IMemoryStream input(bytes.data(), bytes.size());
            GameInitSettings restored(input);
            REQUIRE(restored.getGameOptions().trooperAntiAir);
            REQUIRE(restored.getGameOptions().trooperOrnithopterReach);
            REQUIRE_FALSE(restored.getGameOptions().cityPlaneCarpetBombing);
            REQUIRE(restored.getGameOptions().cityPlaneBombingRuns);
            REQUIRE(restored.getGameOptions().cityPlanePurchase);
        }
    }
}

TEST_CASE("The city plane rules keep their defaults out of the stream and round-trip in the MOD15 Trooper byte",
          "[combat][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.cityPlaneDefence);
    REQUIRE(defaults.cityPlaneBombing);
    REQUIRE_FALSE(defaults.airportOrnithopterPatrol);
    REQUIRE(defaults.cityPlaneCarpetBombing);
    REQUIRE(defaults.cityPlaneBombingRuns);
    REQUIRE(defaults.cityPlanePurchase);

    auto original = makeSeparateFactionCoop(false);
    const auto plainOptions = original.getGameOptions();
    REQUIRE(plainOptions.cityPlaneDefence);
    REQUIRE(plainOptions.cityPlaneBombing);
    REQUIRE_FALSE(plainOptions.airportOrnithopterPatrol);
    REQUIRE(plainOptions.cityPlaneCarpetBombing);
    REQUIRE(plainOptions.cityPlaneBombingRuns);
    REQUIRE(plainOptions.cityPlanePurchase);
    OMemoryStream plainSaved; plainSaved.open(); original.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());

    auto options = plainOptions;
    options.cityPlaneDefence = GENERATE(true, false);
    options.cityPlaneBombing = GENERATE(true, false);
    options.airportOrnithopterPatrol = GENERATE(false, true);
    options.cityPlaneCarpetBombing = GENERATE(true, false);
    options.cityPlaneBombingRuns = GENERATE(true, false);
    options.cityPlanePurchase = GENERATE(true, false);
    const Uint8 bits = static_cast<Uint8>((options.cityPlaneDefence ? 0 : 4) | (options.cityPlaneBombing ? 0 : 8)
                                          | (options.airportOrnithopterPatrol ? 16 : 0)
                                          | (options.cityPlaneCarpetBombing ? 0 : 32)
                                          | (options.cityPlaneBombingRuns ? 0 : 64)
                                          | (options.cityPlanePurchase ? 0 : 128));
    REQUIRE((options == plainOptions) == (bits == 0));
    REQUIRE((options.getHash() == plainOptions.getHash()) == (bits == 0));

    auto setup = original;
    setup.setGameOptions(options);
    OMemoryStream saved; saved.open(); setup.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    REQUIRE(plain.size() == encoded.size());
    std::vector<std::size_t> changed;
    for(std::size_t i = 0; i < plain.size(); ++i) if(plain[i] != encoded[i]) changed.push_back(i);
    if(bits == 0) {
        REQUIRE(changed.empty());
    } else {
        REQUIRE(changed.size() == 1);
        REQUIRE(static_cast<Uint8>(encoded[changed.front()]) == static_cast<Uint8>(plain[changed.front()] | bits));
    }

    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(restored.getGameOptions().getHash() == options.getHash());
    REQUIRE(input.readUint32() == 0xabcdef01u);
}

TEST_CASE("MOD16 Starport Population is a hashed saved rule that older streams read off",
          "[citybudget][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.starportPopulation);
    auto changed = defaults;
    changed.starportPopulation = false;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    auto original = makeSeparateFactionCoop(false);
    auto options = original.getGameOptions();
    options.starportPopulation = GENERATE(false, true);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    SECTION("both states round-trip without consuming the next record") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a MOD15 stream keeps its rules and has no Starport requirement") {
        auto bytes = encoded;
        bytes[marker] = 'F';
        bytes.resize(bytes.size() - Mod16Bytes - CurrentResearchBytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.starportPopulation = false;
        expected.mountainScenery = false;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("the announced MOD16 byte is required") {
        auto bytes = encoded;
        bytes[marker] = 'G';
        bytes.resize(bytes.size() - Mod16Bytes - CurrentResearchBytes);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("Research prices and durations depend only on target and selected pace",
          "[research][policy]") {
    using namespace TechResearch;
    const int target = GENERATE(2,3,4,5,6,7,8,9);
    const auto pace = GENERATE(Pace::Fast,Pace::Normal,Pace::Slow,Pace::VerySlow);
    const int units = 1 << static_cast<unsigned>(pace);
    REQUIRE(cost(target,pace) == 1000 * (target-1) * units / 2);
    REQUIRE(cycles(target,pace) == MILLI2CYCLES(target * 60000) * units / 2);
}

TEST_CASE("Normal research has fixed thousand-credit steps and minute durations",
          "[research][civwars][policy]") {
    using namespace TechResearch;
    int totalCost = 0, totalCycles = 0;
    for(int target=2;target<=9;++target) {
        REQUIRE(cost(target,Pace::Normal) == 1000 * (target-1));
        REQUIRE(cycles(target,Pace::Normal) == MILLI2CYCLES(target * 60000));
        totalCost += cost(target,Pace::Normal);
        totalCycles += cycles(target,Pace::Normal);
    }
    REQUIRE(cost(4,Pace::Normal) == 3000);
    REQUIRE(cycles(4,Pace::Normal) == 15000);
    REQUIRE(cost(9,Pace::Normal) == 8000);
    REQUIRE(cycles(9,Pace::Normal) == 33750);
    REQUIRE(totalCost == 36000);
    REQUIRE(totalCycles == 165000);
    for(int invalid : {-1,0,1,10,std::numeric_limits<int>::max()}) {
        REQUIRE(cost(invalid,Pace::Normal) == 0);
        REQUIRE(cycles(invalid,Pace::Normal) == 0);
    }
    REQUIRE(sanitize(-1) == Pace::Normal);
    REQUIRE(sanitize(4) == Pace::Normal);
    REQUIRE_FALSE(isValid(4));
}

TEST_CASE("MOD18 pace and land value rules preserve frozen MOD17 streams",
          "[research][citybudget][network][save]") {
    using namespace TechResearch;
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.researchPace == Pace::Normal);
    REQUIRE_FALSE(defaults.damageLowersLandValue);
    REQUIRE(defaults.mountainScenery);
    REQUIRE(defaults.unpoweredZonesVacate);
    auto changed = defaults;
    changed.researchPace = Pace::Fast;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    changed = defaults;
    changed.damageLowersLandValue = true;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    changed = defaults;
    changed.mountainScenery = false;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    changed = defaults;
    changed.unpoweredZonesVacate = false;
    REQUIRE(changed != defaults);
    REQUIRE(changed.getHash() != defaults.getHash());
    auto original = makeCoop(false,true);
    auto options = original.getGameOptions();
    options.researchPace = GENERATE(Pace::Fast,Pace::Normal,Pace::Slow,Pace::VerySlow);
    options.damageLowersLandValue = GENERATE(false,true);
    options.mountainScenery = GENERATE(false,true);
    options.unpoweredZonesVacate = GENERATE(false,true);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    std::string encoded(saved.getData(),saved.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    // All frozen-layout sections below start from the released MOD18 bytes.
    encoded[marker] = 'I';
    encoded.resize(encoded.size() - Mod19Bytes - Mod20Bytes);
    SECTION("released MOD18 preserves every old rule and reads installments off") {
        auto bytes = encoded;
        bytes.append("tail");
        IMemoryStream input(bytes.data(),bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(restored.getGameOptions().getHash() == expected.getHash());
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("every field round-trips without consuming the next record") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(),saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("MOD17 reads its exact nine-byte suffix and ignores its obsolete area") {
        const Uint32 area = GENERATE(0u,12384u,24704u,40800u);
        // Keep the complete old prefix and pace; replace MOD18's two rule bytes
        // with the released MOD17 area4 + damage1. There was no city-rules byte.
        auto bytes = encoded;
        bytes[marker] = 'H';
        bytes.resize(bytes.size()-2);
        for(int shift=0;shift<32;shift+=8) bytes.push_back(static_cast<char>(area >> shift));
        bytes.push_back(static_cast<char>(options.damageLowersLandValue));
        bytes.append("tail");
        IMemoryStream input(bytes.data(),bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.mountainScenery = false;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("MOD16 keeps its prefix and defaults to Normal and both terrain rules off") {
        auto bytes = encoded;
        bytes[marker] = 'G';
        bytes.resize(bytes.size()-Mod18ResearchBytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(),bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.researchPace = Pace::Normal;
        expected.damageLowersLandValue = false;
        expected.mountainScenery = false;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("every frozen MOD17 suffix byte remains required") {
        const int missing = GENERATE(1,2,3,4,5,6,7,8,9);
        auto bytes = encoded;
        bytes[marker] = 'H';
        bytes.resize(bytes.size()-2);
        bytes.append(4,'\0');
        bytes.push_back(static_cast<char>(options.damageLowersLandValue));
        bytes.resize(bytes.size()-missing);
        IMemoryStream input(bytes.data(),bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
    SECTION("every announced MOD18 byte is required") {
        const int missing = GENERATE(1,2,3,4,5,6);
        auto bytes = encoded;
        bytes.resize(bytes.size()-missing);
        IMemoryStream input(bytes.data(),bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
    SECTION("earlier MOD18 city-rule bytes keep vacancy off and the next record intact") {
        auto bytes = encoded;
        bytes.back() = static_cast<char>(options.mountainScenery);
        bytes.append("tail");
        IMemoryStream input(bytes.data(),bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.unpoweredZonesVacate = false;
        expected.technologyInstallments = false;
        expected.woundedInfantrySeekHospital = false;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("every MOD18 city-rule bit is a rule: bit 7 turns Fremen Palace Worm off") {
        // Bits 2-3 are the protocol 137 city plane rules, bit 4 City Plane Crash Bombs (139), bit 5
        // Garrisoning and Capturing (original permission bit, 144), bit 6 Parks Count As Roads (143), bit 7 Fremen Palace Worm (145).
        auto bytes = encoded;
        bytes.back() = static_cast<char>(static_cast<Uint8>(bytes.back()) | 128);
        IMemoryStream input(bytes.data(),bytes.size());
        GameInitSettings restored(input);
        REQUIRE_FALSE(restored.getGameOptions().fremenPalaceWorm);
    }
    SECTION("unknown wire pace is refused instead of normalized") {
        auto bytes = encoded;
        const auto offset = bytes.size()-Mod18ResearchBytes;
        for(std::size_t i=0;i<4;++i) bytes[offset+i] = static_cast<char>(0xff);
        IMemoryStream input(bytes.data(),bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
        options.researchPace = static_cast<Pace>(99);
        original.setGameOptions(options);
        OMemoryStream rejected; rejected.open();
        REQUIRE_THROWS(original.save(rejected));
    }
}

TEST_CASE("MOD19 technology installments default off and are hashed, saved and required on the wire",
          "[research][upgrade][installments][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE_FALSE(defaults.technologyInstallments);
    auto installments = defaults;
    installments.technologyInstallments = true;
    REQUIRE(installments != defaults);
    REQUIRE(installments.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.researchLab = GENERATE(false, true);
    options.technologyInstallments = GENERATE(false, true);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    REQUIRE(encoded[encoded.size() - Mod20Bytes - 1]
            == static_cast<char>((options.technologyInstallments ? 1 : 0) | (options.woundedInfantrySeekHospital ? 8 : 0)));

    SECTION("both payment modes round-trip without consuming the next record") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
        REQUIRE(input.getRemainingLength() == 0);
        OMemoryStream resaved; resaved.open(); restored.save(resaved);
        REQUIRE(std::string(resaved.getData(), resaved.getDataLength()) == encoded);
    }
    SECTION("an announced MOD19 stream requires its payment-mode byte") {
        auto bytes = encoded;
        bytes[marker] = 'J';
        bytes.resize(bytes.size() - Mod20Bytes - Mod19Bytes);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("All Units for All Houses is a city default only and changes match identity only when on",
          "[all-units][city][settings]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE_FALSE(defaults.allUnitsForAllHouses);
    REQUIRE(BundledGameOptions::vanilla().find("All Units for All Houses = false\n") != std::string::npos);
    REQUIRE(BundledGameOptions::city().find("All Units for All Houses = true\n") != std::string::npos);
    auto on = defaults;
    on.allUnitsForAllHouses = true;
    REQUIRE(on != defaults);
    REQUIRE(on.getHash() != defaults.getHash());
    auto off = on;
    off.allUnitsForAllHouses = false;
    REQUIRE(off == defaults);
    REQUIRE(off.getHash() == defaults.getHash());
}

TEST_CASE("All Units for All Houses round-trips independently of installments and adjacent rule bytes",
          "[all-units][network][save]") {
    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.allUnitsForAllHouses = GENERATE(false, true);
    options.technologyInstallments = GENERATE(false, true);
    options.garrisoningAndCapturing = GENERATE(false, true);
    options.researchLab = GENERATE(false, true);
    options.researchPace = TechResearch::Pace::Slow;
    options.startTechLevel = GENERATE(0, 9);
    options.originalUnitDamage = true;
    options.maximumNumberOfUnitsOverride = 321;
    options.saboteurHunt = false;
    options.saboteurSkipsCityZones = false;
    options.hospitalCare = false;
    options.turretsFireOnBuildings = true;
    original.setGameOptions(options);
    const auto encoded = initialSettingsBytes(original);
    const auto rulesOffset = encoded.size() - Mod20Bytes - Mod19Bytes;
    REQUIRE(static_cast<Uint8>(encoded[rulesOffset])
            == static_cast<Uint8>((options.technologyInstallments ? 1 : 0)
                | (options.allUnitsForAllHouses ? 4 : 0)
                | (options.woundedInfantrySeekHospital ? 8 : 0)));
    REQUIRE((static_cast<Uint8>(encoded[rulesOffset - 1]) & 32)
            == (options.garrisoningAndCapturing ? 0 : 32));
    REQUIRE(static_cast<Uint8>(encoded.back()) == static_cast<Uint8>(options.startTechLevel | 0xf0));

    // The retired bit is ignored even when both neighbouring live bits are set.
    const Uint8 retiredBit = GENERATE(0, 2);
    auto bytes = encoded;
    bytes[rulesOffset] = static_cast<char>(static_cast<Uint8>(bytes[rulesOffset]) | retiredBit);
    bytes.append("tail");
    IMemoryStream input(bytes.data(), bytes.size());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(restored.getGameOptions().getHash() == options.getHash());
    REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    REQUIRE(input.readUint8() == static_cast<Uint8>('a'));
    REQUIRE(input.readUint8() == static_cast<Uint8>('i'));
    REQUIRE(input.readUint8() == static_cast<Uint8>('l'));
    REQUIRE(input.getRemainingLength() == 0);
    REQUIRE(initialSettingsBytes(restored) == encoded);
}

TEST_CASE("Older MOD18 MOD19 and MOD20 streams keep house rosters and ignore retired bit 1",
          "[all-units][network][save][compatibility]") {
    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.allUnitsForAllHouses = true;
    options.technologyInstallments = true;
    options.garrisoningAndCapturing = GENERATE(false, true);
    options.researchLab = true;
    options.researchPace = TechResearch::Pace::Slow;
    options.startTechLevel = 9;
    options.saboteurHunt = false;
    options.saboteurSkipsCityZones = false;
    options.hospitalCare = false;
    options.turretsFireOnBuildings = true;
    original.setGameOptions(options);
    auto bytes = initialSettingsBytes(original);
    const auto marker = bytes.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    const char legacyMarker = GENERATE('I', 'J', 'K');
    const Uint8 legacyRules = GENERATE(0, 1, 2, 3);
    bytes[marker] = legacyMarker;
    bytes[bytes.size() - Mod20Bytes - Mod19Bytes] = static_cast<char>(legacyRules);
    auto expected = options;
    expected.allUnitsForAllHouses = false;
    expected.technologyInstallments = (legacyRules & 1) != 0;
    // Released MOD19 bytes (0-3) and streams without one never carry Wounded Infantry Seek Hospital.
    expected.woundedInfantrySeekHospital = false;
    if(legacyMarker != 'K') {
        bytes.resize(bytes.size() - Mod20Bytes);
        expected.startTechLevel = 0;
        expected.saboteurHunt = true;
        expected.saboteurSkipsCityZones = true;
        expected.hospitalCare = true;
        expected.turretsFireOnBuildings = false;
    }
    if(legacyMarker == 'I') {
        bytes.resize(bytes.size() - Mod19Bytes);
        expected.technologyInstallments = false;
    }
    bytes.append("tail");
    IMemoryStream input(bytes.data(), bytes.size());
    GameInitSettings restored(input);
    REQUIRE_FALSE(restored.getGameOptions().allUnitsForAllHouses);
    REQUIRE(restored.getGameOptions() == expected);
    REQUIRE(restored.getGameOptions().getHash() == expected.getHash());
    REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    REQUIRE(input.readUint8() == static_cast<Uint8>('a'));
    REQUIRE(input.readUint8() == static_cast<Uint8>('i'));
    REQUIRE(input.readUint8() == static_cast<Uint8>('l'));
    REQUIRE(input.getRemainingLength() == 0);
}

TEST_CASE("MOD20 Custom Game tech level defaults to the map's, and is hashed, saved and required on the wire",
          "[techlevel][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.startTechLevel == 0);
    auto chosen = defaults;
    chosen.startTechLevel = 5;
    REQUIRE(chosen != defaults);
    REQUIRE(chosen.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.technologyInstallments = GENERATE(false, true);
    options.startTechLevel = GENERATE(0, 1, 5, 9);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    const auto marker = encoded.rfind("KDOM");
    REQUIRE(marker != std::string::npos);
    REQUIRE(encoded.back() == static_cast<char>(options.startTechLevel));

    SECTION("every level round-trips without consuming the next record") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
        REQUIRE(input.getRemainingLength() == 0);
        OMemoryStream resaved; resaved.open(); restored.save(resaved);
        REQUIRE(std::string(resaved.getData(), resaved.getDataLength()) == encoded);
    }
    SECTION("released MOD19 keeps every old rule and plays the map's level") {
        auto bytes = encoded;
        bytes[marker] = 'J';
        bytes.resize(bytes.size() - Mod20Bytes);
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        auto expected = options;
        expected.startTechLevel = 0;
        REQUIRE(restored.getGameOptions() == expected);
        REQUIRE(restored.getGameOptions().getHash() == expected.getHash());
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
    }
    SECTION("an announced MOD20 stream requires its level byte") {
        auto bytes = encoded;
        bytes.pop_back();
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
    SECTION("a level above 9 is refused, not clamped") {
        auto bytes = encoded;
        bytes.back() = static_cast<char>(10);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("The Saboteur hunt defaults on and its off state is hashed and carried in the MOD20 byte",
          "[saboteur][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.saboteurHunt);
    auto off = defaults;
    off.saboteurHunt = false;
    REQUIRE(off != defaults);
    REQUIRE(off.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.startTechLevel = GENERATE(0, 5, 9);
    options.saboteurHunt = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    // Bit 7 is the off state; a setup that plays the default rule writes the byte MOD20 always wrote.
    REQUIRE(static_cast<Uint8>(encoded.back())
            == static_cast<Uint8>(options.startTechLevel | (options.saboteurHunt ? 0 : 0x80)));

    SECTION("both states round-trip with every tech level") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
        REQUIRE(input.getRemainingLength() == 0);
    }
    SECTION("a stream older than MOD20 plays the current rule") {
        auto bytes = encoded;
        bytes[encoded.rfind("KDOM")] = 'J';
        bytes.resize(bytes.size() - Mod20Bytes);
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions().saboteurHunt);
    }
    SECTION("the off bit does not admit a tech level above 9") {
        auto bytes = encoded;
        bytes.back() = static_cast<char>(0x80 | 10);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("Hospital Care defaults on and its off state is hashed and carried in bit 6 of the MOD20 byte",
          "[city][hospital][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.hospitalCare);
    auto off = defaults;
    off.hospitalCare = false;
    REQUIRE(off != defaults);
    REQUIRE(off.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.startTechLevel = GENERATE(0, 9);
    options.saboteurHunt = GENERATE(true, false);
    options.hospitalCare = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    // The default rule leaves the byte as protocol 145 wrote it.
    REQUIRE(static_cast<Uint8>(encoded.back())
            == static_cast<Uint8>(options.startTechLevel | (options.saboteurHunt ? 0 : 0x80)
                                  | (options.hospitalCare ? 0 : 0x40)));

    SECTION("every state round-trips") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a stream older than MOD20 plays Hospital Care") {
        auto bytes = encoded;
        bytes[encoded.rfind("KDOM")] = 'J';
        bytes.resize(bytes.size() - Mod20Bytes);
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions().hospitalCare);
    }
    SECTION("the off bit does not admit a tech level above 9") {
        auto bytes = encoded;
        bytes.back() = static_cast<char>(0x40 | 10);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("Wounded Infantry Seek Hospital defaults on for new setups, is hashed, carried in bit 3 of the MOD19 byte "
          "and plays off in older streams", "[city][hospital][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.woundedInfantrySeekHospital);
    auto off = defaults;
    off.woundedInfantrySeekHospital = false;
    REQUIRE(off != defaults);
    REQUIRE(off.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.technologyInstallments = GENERATE(false, true);
    options.allUnitsForAllHouses = GENERATE(false, true);
    options.woundedInfantrySeekHospital = GENERATE(true, false);
    original.setGameOptions(options);
    const auto encoded = initialSettingsBytes(original);
    const auto rulesOffset = encoded.size() - Mod20Bytes - Mod19Bytes;
    REQUIRE(static_cast<Uint8>(encoded[rulesOffset])
            == static_cast<Uint8>((options.technologyInstallments ? 1 : 0) | (options.allUnitsForAllHouses ? 4 : 0)
                                  | (options.woundedInfantrySeekHospital ? 8 : 0)));

    SECTION("every state round-trips without consuming the next record") {
        auto bytes = encoded;
        bytes.append("tail");
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint8() == static_cast<Uint8>('t'));
        REQUIRE(initialSettingsBytes(restored) == encoded);
    }
    SECTION("a released MOD19 byte (bit 3 clear) and a stream older than MOD19 play it off") {
        auto bytes = encoded;
        bytes[rulesOffset] = static_cast<char>(static_cast<Uint8>(bytes[rulesOffset]) & ~8);
        IMemoryStream released(bytes.data(), bytes.size());
        GameInitSettings fromReleased(released);
        REQUIRE_FALSE(fromReleased.getGameOptions().woundedInfantrySeekHospital);
        REQUIRE(fromReleased.getGameOptions().technologyInstallments == options.technologyInstallments);
        REQUIRE(fromReleased.getGameOptions().allUnitsForAllHouses == options.allUnitsForAllHouses);

        auto older = encoded;
        older[older.rfind("KDOM")] = 'I';
        older.resize(older.size() - Mod20Bytes - Mod19Bytes);
        IMemoryStream input(older.data(), older.size());
        GameInitSettings restored(input);
        REQUIRE_FALSE(restored.getGameOptions().woundedInfantrySeekHospital);
    }
}

TEST_CASE("Turrets Can Fire On Buildings defaults off in vanilla and its on state is hashed and carried in bit 5 of the MOD20 byte",
          "[turret][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE_FALSE(defaults.turretsFireOnBuildings);
    auto on = defaults;
    on.turretsFireOnBuildings = true;
    REQUIRE(on != defaults);
    REQUIRE(on.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.startTechLevel = GENERATE(0, 9);
    options.hospitalCare = GENERATE(true, false);
    options.turretsFireOnBuildings = GENERATE(false, true);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    // The default rule leaves the byte as protocol 146 wrote it; on is the bit the earlier
    // "Turrets Target Units Only" off state set, so the wire format is unchanged by the rename.
    REQUIRE(static_cast<Uint8>(encoded.back())
            == static_cast<Uint8>(options.startTechLevel | (options.hospitalCare ? 0 : 0x40)
                                  | (options.turretsFireOnBuildings ? 0x20 : 0)));

    SECTION("every state round-trips") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a stream older than MOD20 plays turrets on units only") {
        auto bytes = encoded;
        bytes[encoded.rfind("KDOM")] = 'J';
        bytes.resize(bytes.size() - Mod20Bytes);
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE_FALSE(restored.getGameOptions().turretsFireOnBuildings);
    }
    SECTION("the on bit does not admit a tech level above 9") {
        auto bytes = encoded;
        bytes.back() = static_cast<char>(0x20 | 10);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("Saboteurs Skip City Zones defaults on and its off state is hashed and carried in bit 4 of the MOD20 byte",
          "[saboteur][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.saboteurSkipsCityZones);
    auto off = defaults;
    off.saboteurSkipsCityZones = false;
    REQUIRE(off != defaults);
    REQUIRE(off.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.startTechLevel = GENERATE(0, 5, 9);
    options.saboteurHunt = GENERATE(true, false);
    options.saboteurSkipsCityZones = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    // The default rule leaves the byte as protocol 149 wrote it.
    REQUIRE(static_cast<Uint8>(encoded.back())
            == static_cast<Uint8>(options.startTechLevel | (options.saboteurHunt ? 0 : 0x80)
                                  | (options.saboteurSkipsCityZones ? 0 : 0x10)));

    SECTION("every state round-trips with every tech level") {
        saved.writeUint32(0xabcdef01u);
        IMemoryStream input(saved.getData(), saved.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions() == options);
        REQUIRE(restored.getGameOptions().getHash() == options.getHash());
        REQUIRE(input.readUint32() == 0xabcdef01u);
    }
    SECTION("a stream older than MOD20 plays the current rule") {
        auto bytes = encoded;
        bytes[encoded.rfind("KDOM")] = 'J';
        bytes.resize(bytes.size() - Mod20Bytes);
        IMemoryStream input(bytes.data(), bytes.size());
        GameInitSettings restored(input);
        REQUIRE(restored.getGameOptions().saboteurSkipsCityZones);
    }
    SECTION("the off bit does not admit a tech level above 9") {
        auto bytes = encoded;
        bytes.back() = static_cast<char>(0x10 | 10);
        IMemoryStream input(bytes.data(), bytes.size());
        REQUIRE_THROWS(GameInitSettings(input));
    }
}

TEST_CASE("Garrisoning and Capturing defaults on and round-trips independently of installments",
          "[garrison-capture][city][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.garrisoningAndCapturing);
    REQUIRE_FALSE(defaults.turretsFireOnBuildings);
    REQUIRE(BundledGameOptions::city().find("Turrets Can Fire On Buildings = true\n") != std::string::npos);
    REQUIRE(BundledGameOptions::vanilla().find("Turrets Can Fire On Buildings = true\n") == std::string::npos);
    auto off = defaults;
    off.garrisoningAndCapturing = false;
    REQUIRE(off != defaults);
    REQUIRE(off.getHash() != defaults.getHash());
    defaults.cityEffects = off.cityEffects = true;
    REQUIRE(off.getHash() != defaults.getHash());

    auto original = makeCoop(false, true);
    auto options = original.getGameOptions();
    options.cityEffects = GENERATE(false, true);
    options.garrisoningAndCapturing = GENERATE(false, true);
    options.technologyInstallments = GENERATE(false, true);
    options.startTechLevel = GENERATE(0, 5, 9);
    options.saboteurSkipsCityZones = GENERATE(false, true);
    options.turretsFireOnBuildings = GENERATE(false, true);
    original.setGameOptions(options);
    OMemoryStream saved;
    saved.open();
    original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    REQUIRE((static_cast<Uint8>(encoded[encoded.size() - Mod20Bytes - Mod19Bytes - 1]) & 32)
            == (options.garrisoningAndCapturing ? 0 : 32));
    REQUIRE(static_cast<Uint8>(encoded[encoded.size() - Mod20Bytes - 1])
            == static_cast<Uint8>((options.technologyInstallments ? 1 : 0) | (options.woundedInfantrySeekHospital ? 8 : 0)));
    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    auto serializedOptions = options;
    // City Effects is mod-derived, not serialized (same contract as degradation-probe.inc).
    serializedOptions.cityEffects = SettingsClass::GameOptionsClass{}.cityEffects;
    REQUIRE(restored.getGameOptions() == serializedOptions);
    REQUIRE(restored.getGameOptions().garrisoningAndCapturing == options.garrisoningAndCapturing);
    REQUIRE(restored.getGameOptions().getHash() == serializedOptions.getHash());
    REQUIRE(input.readUint32() == 0xabcdef01u);
    REQUIRE(input.getRemainingLength() == 0);

    SECTION("released MOD19 and MOD20 bytes ignore retired bit 1 without changing the city permission") {
        const int legacyByte = GENERATE(0, 1, 2, 3);
        const bool hasStartTechLevel = GENERATE(false, true);
        auto bytes = encoded;
        bytes[bytes.size() - Mod20Bytes - 1] = static_cast<char>(legacyByte);
        auto expected = serializedOptions;
        expected.technologyInstallments = (legacyByte & 1) != 0;
        expected.woundedInfantrySeekHospital = false;
        if(!hasStartTechLevel) {
            const auto marker = bytes.rfind("KDOM");
            REQUIRE(marker != std::string::npos);
            bytes[marker] = 'J';
            bytes.resize(bytes.size() - Mod20Bytes);
            expected.startTechLevel = 0;
            expected.saboteurSkipsCityZones = true;
            expected.turretsFireOnBuildings = false; // No MOD20 bit: never adopt the new city default.
        }
        bytes.append("tail");
        IMemoryStream legacy(bytes.data(), bytes.size());
        GameInitSettings previous(legacy);
        REQUIRE(previous.getGameOptions() == expected);
        REQUIRE(previous.getGameOptions().getHash() == expected.getHash());
        REQUIRE(previous.getGameOptions().garrisoningAndCapturing == options.garrisoningAndCapturing);
        REQUIRE(previous.getGameOptions().technologyInstallments == ((legacyByte & 1) != 0));
        REQUIRE(legacy.readUint8() == static_cast<Uint8>('t'));
        REQUIRE(legacy.readUint8() == static_cast<Uint8>('a'));
        REQUIRE(legacy.readUint8() == static_cast<Uint8>('i'));
        REQUIRE(legacy.readUint8() == static_cast<Uint8>('l'));
        REQUIRE(legacy.getRemainingLength() == 0);
    }
}

TEST_CASE("Turrets Can Fire On Buildings: the options hash names the rule only when it is on",
          "[turret][settings]") {
    // getHash() spells out only the non-default state, so the default hash (and every saved or
    // networked setup that plays it) is the same as before the rule existed. The INI round trip
    // and the earlier key's fallback are checked in turret_target_probe (globals.cpp is not linked
    // into this binary).
    SettingsClass::GameOptionsClass defaults;
    auto on = defaults;
    on.turretsFireOnBuildings = true;
    auto back = on;
    back.turretsFireOnBuildings = false;
    REQUIRE(on.getHash() != defaults.getHash());
    REQUIRE(back.getHash() == defaults.getHash());
}

TEST_CASE("Tornie-only player limits apply to writers and received direct lobby settings",
          "[tornie][network][playerlimit]") {
    GameInitSettings init("twelve.ini", "[BASIC]\n", "Twelve", false, SettingsClass::GameOptionsClass{});
    init.setModIdentity("ws-test-tornie", "checksum");
    for(int house = 0; house < NUM_PLAYER_HOUSES; ++house) {
        GameInitSettings::HouseInfo row(static_cast<HOUSETYPE>(house), house+1);
        row.addPlayerInfo({"Player " + std::to_string(house), house ? "qBotHard" : HUMANPLAYERCLASS});
        init.addHouseInfo(row);
    }
    std::string reason;
    REQUIRE(GameInitSettingsPolicy::isAcceptableReceivedGameInitSettings(init, reason));
    OMemoryStream out; out.open();
    REQUIRE_NOTHROW(init.save(out));
    IMemoryStream input(out.getData(), out.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getHouseInfoList().size() == NUM_PLAYER_HOUSES);
    restored.setModIdentity("vanilla", "");
    REQUIRE_FALSE(GameInitSettingsPolicy::isAcceptableReceivedGameInitSettings(restored, reason));
    OMemoryStream forbidden; forbidden.open();
    REQUIRE_THROWS(restored.save(forbidden));
    init.clearHouseInfo();
    GameInitSettings::HouseInfo natives(HOUSE_NATIVES, 1);
    natives.addPlayerInfo({"Forbidden", HUMANPLAYERCLASS});
    init.addHouseInfo(natives);
    REQUIRE_FALSE(GameInitSettingsPolicy::isAcceptableReceivedGameInitSettings(init, reason));
}

TEST_CASE("Tornie Easy campaign opening and Chaos eligibility survive saves without changing other mods",
          "[tornie][campaign][save]") {
    SettingsClass::GameOptionsClass options;
    options.easyMode = true;
    options.chaosMode = true;
    {
        ActiveTestMod active("Tornie");
        GameInitSettings original(HOUSE_ATREIDES, options);
        REQUIRE(original.getMission() == 2);
        REQUIRE(original.isChaosCampaignEligible());
        OMemoryStream out; out.open(); original.save(out);
        IMemoryStream input(out.getData(), out.getDataLength());
        GameInitSettings restored(input);
        REQUIRE(restored.isChaosCampaignEligible());
        GameInitSettings next(restored, 5, 3, 0);
        REQUIRE(next.isChaosCampaignEligible());
    }
    GameInitSettings vanilla(HOUSE_ATREIDES, options);
    REQUIRE(vanilla.getMission() == 1);
    REQUIRE_FALSE(vanilla.isEasyModeEnabled());
    REQUIRE_FALSE(vanilla.isChaosModeEnabled());
    REQUIRE(vanilla.campaignStartingCredits(1500, HOUSE_ATREIDES) == 1500);
}

TEST_CASE("Separate co-op saved setup retains every allied participant and controller",
          "[tornie][coop][save]") {
    const auto original = makeSeparateFactionCoop(true);
    const auto houses = original.getHouseInfoList();
    OMemoryStream saved;
    writeSavedSetup(saved, SAVEGAMEVERSION_TORNIE546, original, houses, std::vector<Uint32>(houses.size(), 1));
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings::HouseInfoList loadedHouses;
    const auto loaded = GameInitSettings::readSaveSetup(input, loadedHouses);
    REQUIRE(input.readUint32() == 0xabcdef01u);
    REQUIRE(loadedHouses.size() == houses.size());
    std::size_t humanControllers = 0;
    for(const auto& house : loadedHouses)
        for(const auto& player : house.playerInfoList) humanControllers += player.playerClass == HUMANPLAYERCLASS;
    REQUIRE(humanControllers == 8);
    REQUIRE(loaded.getCoopCampaignContext()->humanNames().size() == 8);
    const auto snapshot = loaded.networkSnapshot("not an INI: binary checkpoint");
    REQUIRE_FALSE(snapshot.getCoopCampaignContext());
}

TEST_CASE("Choosing an authored support faction never replaces a family campaign opponent",
          "[tornie][coop][campaign]") {
    const std::string edition = GENERATE(as<std::string>{}, "Jericho", "JerichoLite", "ArcaKev", "ArcaKevLite");
    const std::vector<int> roster{0, 1, 2, 3, 4, 5};
    const auto session = coop::CoopCampaignSession::create("support", edition, roster,
        {HOUSE_ATREIDES, HOUSE_HARKONNEN}, {"Host", "Guest"}, 7, false);
    const std::string source = "[BASIC]\nTechLevel=1\n[COOP_TEMPLATE]\nSchema=1\nMod=" + edition
        + "\nStage=1\nSourceFaction=1\nOriginalMission=1\nParticipantCount=5\nEnemyFaction1=0\nEnemyFaction2=2\nEnemyFaction3=3\n"
          "[Player1]\n[Player2]\n[Player3]\n[Player4]\n[Player5]\n";
    const auto context = coop::readContext(session.prepareMap(source));
    REQUIRE(context);
    REQUIRE(context->slots[1].faction == HOUSE_HARKONNEN);
    REQUIRE(context->slots[2].faction == HOUSE_HARKONNEN);
    REQUIRE(context->slots[1].house != context->slots[2].house);
}

// Stefan, 2026-11-29: "revert planes so that they take no build time so you can spam them when you have
// excess money". City Plane Build Time (bit 2, protocols 137-201) is retired: written clear, read only
// so a 9899-9912 save can launch the planes its Airports were building. Bit 3 is still City Plane Free
// Per Airport, set only when off.
TEST_CASE("Protocol 202 retires City Plane Build Time from bit 2 of the MOD18 city rules byte; bit 3 stays",
          "[combat][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.cityPlaneFreePerAirport);
    auto original = makeCoop(false, true);
    const auto plainOptions = original.getGameOptions();
    REQUIRE(plainOptions.cityPlaneFreePerAirport);
    OMemoryStream plainSaved; plainSaved.open(); original.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());

    auto options = plainOptions;
    options.cityPlaneFreePerAirport = false;
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    REQUIRE(encoded.size() == plain.size());
    REQUIRE(options != plainOptions);
    REQUIRE(options.getHash() != plainOptions.getHash());
    // City Plane Free Per Airport off changes only the city rules byte, by bit 3; bit 2 is clear.
    size_t rules = std::string::npos;
    for(size_t i = 0; i < plain.size(); ++i) {
        if(plain[i] == encoded[i]) continue;
        REQUIRE(rules == std::string::npos);
        rules = i;
    }
    REQUIRE(rules != std::string::npos);
    REQUIRE((Uint8(plain[rules]) ^ Uint8(encoded[rules])) == 8);
    REQUIRE((Uint8(plain[rules]) & 4) == 0);
    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(restored.getGameOptions().getHash() == options.getHash());
    REQUIRE(input.readUint32() == 0xabcdef01u);
    // Bit 2 clear is what protocols 137-201 wrote with City Plane Build Time on.
    REQUIRE(restored.legacyCityPlaneBuildTime());

    // A 137-201 stream with City Plane Build Time off set bit 2: the same options and hash today.
    std::string legacy = plain;
    legacy[rules] = char(Uint8(legacy[rules]) | 4);
    IMemoryStream legacyInput(legacy.data(), legacy.size());
    GameInitSettings legacyRestored(legacyInput);
    REQUIRE(legacyRestored.getGameOptions() == plainOptions);
    REQUIRE(legacyRestored.getGameOptions().getHash() == plainOptions.getHash());
    REQUIRE_FALSE(legacyRestored.legacyCityPlaneBuildTime());
    OMemoryStream rewritten; rewritten.open(); legacyRestored.save(rewritten);
    REQUIRE(std::string(rewritten.getData(), rewritten.getDataLength()) == plain);
}

TEST_CASE("Protocol 139 City Plane Crash Bombs rides bit 4 of the MOD18 city rules byte, set only when off",
          "[combat][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.cityPlaneCrashBombs);
    auto original = makeCoop(false, true);
    const auto plainOptions = original.getGameOptions();
    REQUIRE(plainOptions.cityPlaneCrashBombs);
    OMemoryStream plainSaved; plainSaved.open(); original.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());

    auto options = plainOptions;
    options.cityPlaneCrashBombs = GENERATE(true, false);
    options.cityPlaneFreePerAirport = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    if(options.cityPlaneCrashBombs && options.cityPlaneFreePerAirport) {
        // The default rule leaves the stream and the options hash as protocol 138 wrote them.
        REQUIRE(encoded == plain);
        REQUIRE(options.getHash() == plainOptions.getHash());
    } else {
        REQUIRE(encoded.size() == plain.size());
        REQUIRE(encoded != plain);
        REQUIRE(options.getHash() != plainOptions.getHash());
    }
    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(input.readUint32() == 0xabcdef01u);
}

TEST_CASE("Protocol 143 Parks Count As Roads rides bit 6 of the MOD18 city rules byte, set only when off",
          "[city][park][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.parksCountAsRoads);
    auto original = makeCoop(false, true);
    const auto plainOptions = original.getGameOptions();
    REQUIRE(plainOptions.parksCountAsRoads);
    OMemoryStream plainSaved; plainSaved.open(); original.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());

    auto options = plainOptions;
    options.parksCountAsRoads = GENERATE(true, false);
    options.cityPlaneCrashBombs = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    if(options.parksCountAsRoads && options.cityPlaneCrashBombs) {
        // The default rule leaves the stream and the options hash as protocol 142 wrote them.
        REQUIRE(encoded == plain);
        REQUIRE(options.getHash() == plainOptions.getHash());
    } else {
        REQUIRE(encoded.size() == plain.size());
        REQUIRE(encoded != plain);
        REQUIRE(options.getHash() != plainOptions.getHash());
    }
    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(input.readUint32() == 0xabcdef01u);
}

TEST_CASE("Protocol 145 Fremen Palace Worm rides bit 7 of the MOD18 city rules byte, set only when off",
          "[palace][worm][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.fremenPalaceWorm);
    auto original = makeCoop(false, true);
    const auto plainOptions = original.getGameOptions();
    REQUIRE(plainOptions.fremenPalaceWorm);
    OMemoryStream plainSaved; plainSaved.open(); original.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());

    auto options = plainOptions;
    options.fremenPalaceWorm = GENERATE(true, false);
    options.garrisoningAndCapturing = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    if(options.fremenPalaceWorm && options.garrisoningAndCapturing) {
        // The default rule leaves the stream and the options hash as protocol 144 wrote them.
        REQUIRE(encoded == plain);
        REQUIRE(options.getHash() == plainOptions.getHash());
    } else {
        REQUIRE(encoded.size() == plain.size());
        REQUIRE(encoded != plain);
        REQUIRE(options.getHash() != plainOptions.getHash());
    }
    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(input.readUint32() == 0xabcdef01u);
}

TEST_CASE("Garrisoning and Capturing reuses bit 5 of the MOD18 city rules byte, set only when off",
          "[garrison-capture][city][garrison][network][save]") {
    SettingsClass::GameOptionsClass defaults;
    REQUIRE(defaults.garrisoningAndCapturing);
    auto original = makeCoop(false, true);
    const auto plainOptions = original.getGameOptions();
    REQUIRE(plainOptions.garrisoningAndCapturing);
    OMemoryStream plainSaved; plainSaved.open(); original.save(plainSaved);
    const std::string plain(plainSaved.getData(), plainSaved.getDataLength());

    auto options = plainOptions;
    options.garrisoningAndCapturing = GENERATE(true, false);
    options.parksCountAsRoads = GENERATE(true, false);
    original.setGameOptions(options);
    OMemoryStream saved; saved.open(); original.save(saved);
    const std::string encoded(saved.getData(), saved.getDataLength());
    if(options.garrisoningAndCapturing && options.parksCountAsRoads) {
        // The default rule leaves the stream and the options hash as protocol 143 wrote them.
        REQUIRE(encoded == plain);
        REQUIRE(options.getHash() == plainOptions.getHash());
    } else {
        REQUIRE(encoded.size() == plain.size());
        REQUIRE(encoded != plain);
        REQUIRE(options.getHash() != plainOptions.getHash());
    }
    saved.writeUint32(0xabcdef01u);
    IMemoryStream input(saved.getData(), saved.getDataLength());
    GameInitSettings restored(input);
    REQUIRE(restored.getGameOptions() == options);
    REQUIRE(input.readUint32() == 0xabcdef01u);
}
