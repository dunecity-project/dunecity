// Private, bounded combat experiment; included only by run-infantry-balance-probe.py.
// Matrix casualties and credits concern the prescribed starting object IDs, not vehicle crews
// or city buildings. Sight is exclusively deployment/movement/weapon revelation by the engine.
#include <Bullet.h>
#include <Definitions.h>
#include <FileClasses/INIFile.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <InfantryBalance.h>
#include <Map.h>
#include <ObjectData.h>
#include <Tile.h>
#include <globals.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>
#include <mod/ModManager.h>
#include <structures/BuilderBase.h>
#include <structures/ZoneStructure.h>
#include <units/InfantryBase.h>
#include <units/TrackedUnit.h>
#include <units/UnitBase.h>
#include <sand.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace InfantryBalanceProbe {
constexpr int kMapSize = 80;
constexpr int kOwn = HOUSE_ORDOS; // Both a Barracks and WOR are genuinely available here.
constexpr int kEnemy = HOUSE_HARKONNEN;
SettingsClass::GameOptionsClass modOptions;
std::ofstream checks;

void require(bool ok, const std::string& why) {
    if(!ok) {
        SDL_Log("INFANTRY_BALANCE_FAIL: %s", why.c_str());
        throw std::runtime_error(why);
    }
}

std::string environment(const char* key, const char* fallback = "") {
    const char* value = std::getenv(key);
    return value ? value : fallback;
}

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> result;
    std::istringstream input(text);
    for(std::string value; std::getline(input, value, ',');) if(!value.empty()) result.push_back(value);
    return result;
}

void check(const std::string& name, const std::string& detail) {
    checks << name << ',' << detail << '\n';
    checks.flush();
    SDL_Log("INFANTRY_BALANCE_CHECK: %s %s", name.c_str(), detail.c_str());
}

std::string fixtureMap() {
    std::string text = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n[MAP]\nSizeX=80\nSizeY=80\n";
    for(int row = 0; row < kMapSize; ++row) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", row);
        text += key + std::string(kMapSize, '%') + '\n';
    }
    // Non-combatant anchors keep a house alive after its prescribed army is eliminated.
    text += "[Player1]\nCredits=20000\nQuota=0\n[Player2]\nCredits=20000\nQuota=0\n"
            "[UNITS]\nID001=Player1,MCV,256,0,64,Stop\nID002=Player2,MCV,256,6399,64,Stop\n";
    return text;
}

struct World {
    std::unique_ptr<Game> game;
    std::vector<Uint32> zones;
    explicit World(int variant, int seed = 11) {
        auto options = modOptions;
        options.fogOfWar = true;
        options.startWithExploredMap = false;
        options.immortalHumanPlayer = false;
        options.concreteRequired = false;
        options.cityEffects = false; // No crime/disaster economy in an isolated army exchange.
        options.originalUnitDamage = true; // Stefan's captured Air options; heavy payloads are not halved.
        options.garrisoningAndCapturing = false;
        options.instantBuild = true; // Setup purchases still pay the complete real catalogue price.
        GameInitSettings init("infantry-balance.ini", fixtureMap(), "Infantry balance", true, options);
        init.randomSeed = seed;
        GameInitSettings::HouseInfo own(static_cast<HOUSETYPE>(kOwn), 1);
        own.addPlayerInfo({"Infantry tester", "HumanPlayer"});
        init.addHouseInfo(own);
        GameInitSettings::HouseInfo enemy(static_cast<HOUSETYPE>(kEnemy), 2);
        enemy.addPlayerInfo({"Enemy", "HumanPlayer"});
        init.addHouseInfo(enemy);
        game = std::make_unique<Game>();
        currentGame = game.get();
        game->bReplay = true; // Private experiment, never a public analytics match.
        game->initGame(init);
        game->bReplay = false;
        game->initializeGameLoop();
        for(int house = 0; house < NUM_HOUSES; ++house) {
            require(game->objectData.getInfantryBalanceVariant(house) == 0, "Base mod silently enabled an experiment");
            game->objectData.applyInfantryBalanceVariant(house, variant);
            require(game->objectData.getInfantryBalanceVariant(house) == variant, "Effective variant differs from requested arm");
        }
        require(game->objectData.data[Unit_Soldier][kOwn].price == (variant == 0 ? 30 : 60), "Wrong Soldier price");
    }
    ~World() { game.reset(); currentGame = nullptr; }
    House* house(int side) const { return game->getHouse(side == 0 ? kOwn : kEnemy); }
    UnitBase* unit(Uint32 id) const {
        return dynamic_cast<UnitBase*>(game->getObjectManager().getObject(id));
    }
    UnitBase* spawn(int side, int item, Coord at) {
        auto* result = house(side)->createUnit(item, true);
        require(result != nullptr, "Cannot create prescribed unit");
        result->deploy(at);
        result->doSetAttackMode(STOP);
        require(result->getLocation() == at && result->getHealth() == result->getMaxHealth(), "Deployment lost a unit or health");
        return result;
    }
    void city(bool mirror) {
        require(game->isCitySimEnabled(), "DuneCity fixture lost city mode");
        for(int x : {32, 35, 43, 46}) for(int y : {33, 37, 41, 45}) {
            const int side = (x < 40) != mirror ? 0 : 1;
            auto* zone = dynamic_cast<ZoneStructure*>(house(side)->placeStructure(
                NONE_ID, Structure_ZoneResidential, x, y, true, true));
            require(zone != nullptr, "City layout lacks a real ZoneStructure block");
            zones.push_back(zone->getObjectID());
            for(int dy = 0; dy < 2; ++dy) for(int dx = 0; dx < 2; ++dx)
                require(currentGameMap->getTile(x + dx, y + dy)->getNonInfantryGroundObject() == zone,
                        "City block is not a real 2x2 movement obstacle");
        }
        for(int y : {32, 36, 40, 44, 48}) for(int x = 12; x < 68; ++x)
            currentGameMap->getTile(x, y)->setRoad(true);
        for(int x : {39, 40}) for(int y = 30; y < 52; ++y)
            currentGameMap->getTile(x, y)->setRoad(true);
        require(zones.size() == 16 && currentGameMap->getTile(40, 40)->isRoad(), "City footprint or road lane changed");
    }
};

struct Man {
    Uint32 id;
    int side, item;
    double credit, maximum;
    bool died = false, acquired = false;
    int cause = -1, shots = 0, firstTarget = -1, firstShot = -1;
    int previousReload = 0;
    Coord previous;
    double travel = 0;
};

struct Observation {
    std::vector<Man> men;
    std::map<Uint32, size_t> byID;
    int tick = 0;
    void add(UnitBase* unit, int side, double credit) {
        const auto id = unit->getObjectID();
        require(byID.emplace(id, men.size()).second, "Prescribed unit ID was counted twice");
        men.push_back({id, side, int(unit->getItemID()), credit, double(unit->getMaxHealth()),
                       false, false, -1, 0, -1, -1, unit->primaryWeaponTimer,
                       unit->getCenterPoint(), 0});
    }
    int alive(const World& world, int side) const {
        int count = 0;
        for(const auto& man : men) if(man.side == side) {
            const auto* unit = world.unit(man.id);
            count += unit && unit->getHealth() > 0;
        }
        return count;
    }
    void sample(const World& world) {
        for(auto& man : men) {
            const auto* unit = world.unit(man.id);
            if(!unit || unit->getHealth() <= 0) continue;
            const auto point = unit->getCenterPoint();
            man.travel += std::hypot(double(point.x - man.previous.x), double(point.y - man.previous.y));
            man.previous = point;
            // An ID can still be set for the remainder of the cycle after its victim died.
            const auto* target = world.game->getObjectManager().getObject(unit->target.getObjectID());
            if(target && byID.count(target->getObjectID()) != 0) {
                man.acquired = true;
                if(man.firstTarget < 0) man.firstTarget = tick;
            }
            // Every tested weapon emits at most one projectile per cycle. A real primary shot,
            // or the launcher's second shot, restarts this timer; no timer is changed by the probe.
            if(unit->primaryWeaponTimer > man.previousReload) {
                ++man.shots;
                if(man.firstShot < 0) man.firstShot = tick;
            }
            man.previousReload = unit->primaryWeaponTimer;
        }
    }
    ~Observation();
};
Observation* active = nullptr;
Observation::~Observation() { if(active == this) active = nullptr; }

void death(Uint32 id, int house, int item, InfantryBalance::DeathCause cause) {
    if(!active) return;
    const auto found = active->byID.find(id);
    if(found == active->byID.end()) return; // Never count a destroyed vehicle's newly spawned crew.
    auto& man = active->men[found->second];
    require(!man.died, "Terminal death observer fired twice for one prescribed ID");
    require(man.item == item && house == (man.side == 0 ? kOwn : kEnemy), "Death observer identity mismatch");
    man.died = true;
    man.cause = static_cast<int>(cause);
}

struct Hooks {
    InfantryBalance::DeathObserver oldDeath = InfantryBalance::deathObserver;
    Hooks() { InfantryBalance::deathObserver = death; }
    ~Hooks() { InfantryBalance::deathObserver = oldDeath; }
};

std::vector<Uint8> bytes(const ObjectData& data) {
    OMemoryStream stream; stream.open(); data.save(stream);
    const auto* begin = reinterpret_cast<const Uint8*>(stream.getData());
    return {begin, begin + stream.getDataLength()};
}

void dataChecks() {
    World world(0);
    const auto base = bytes(world.game->objectData);
    const auto baseHash = world.game->objectData.getEffectiveHash();
    const auto optionsHash = world.game->getGameInitSettings().getGameOptions().getHash();
    require(world.game->getGameInitSettings().getGameOptions().allUnitsForAllHouses,
            "Native fixture lost the current DuneCity All Units default");
    world.game->objectData.applyInfantryBalanceVariant(kOwn, 0);
    require(bytes(world.game->objectData) == base && world.game->objectData.getEffectiveHash() == baseHash,
            "OFF changed loaded production data or hash");
    ObjectData custom = world.game->objectData;
    custom.data[Unit_Soldier][kOwn].price = 47;
    custom.data[Unit_Trooper][kOwn].viewrange = 8;
    const auto customBytes = bytes(custom);
    const auto customHash = custom.getEffectiveHash();
    custom.applyInfantryBalanceVariant(kOwn, 0);
    require(bytes(custom) == customBytes && custom.getEffectiveHash() == customHash,
            "OFF reset a loaded historical/custom blueprint");
    check("default_off", "loaded_bytes=unchanged;loaded_hash=unchanged;custom_price47=preserved;all_units=1");
    // The AI applies rules only to its four active seats, not to inactive stored rows.
    custom.data[Unit_Soldier][kOwn].price = world.game->objectData.data[Unit_Soldier][kOwn].price;
    custom.data[Unit_Trooper][kOwn].viewrange = world.game->objectData.data[Unit_Trooper][kOwn].viewrange;
    for(int house : {HOUSE_NEUTRAL, HOUSE_ATREIDES, HOUSE_ORDOS, HOUSE_MERCENARY})
        custom.applyInfantryBalanceVariant(house, 7);
    custom.logSettings();
    check("active_roster_logging", "four_active_seats=1;inactive_slots_ignored=1");
    {
        INIFile ini(ModManager::instance().getActiveObjectDataPath());
        ini.setIntValue("Map Settings", "InfantryBalanceVariant", 7);
        ini.setIntValue("Map Settings", "InfantryBalanceVariant(A)", 1);
        ini.setIntValue("Map Settings", "InfantryBalanceVariant(H)", 6);
        // Stefan: "infantry do not heal in buildings. remove that feature"; only collapse tuning remains.
        ini.setIntValue("Map Settings", "GarrisonCollapseDamagePercent", 37);
        const auto path = environment("IBP_OUT") + "/selected-rules.ini";
        require(ini.saveChangesTo(path), "Could not freeze the real data-switch input");
        ObjectData loaded;
        loaded.loadFromINIFile(path, false, false);
        for(int h = 0; h < NUM_HOUSES; ++h) {
            const int expected = h == HOUSE_ATREIDES ? 1 : h == HOUSE_HARKONNEN ? 6 : 7;
            require(loaded.getInfantryBalanceVariant(h) == expected && loaded.data[Unit_Soldier][h].price == 60,
                    "Real INI selector or house suffix did not reach the effective blueprint");
        }
        require(loaded.data[Unit_Soldier][HOUSE_ATREIDES].viewrange
                    == std::max(3, loaded.data[Unit_Soldier][HOUSE_ATREIDES].weaponrange)
            && loaded.data[Unit_Trooper][HOUSE_ATREIDES].viewrange == loaded.data[Unit_Trooper][HOUSE_ATREIDES].weaponrange
            && loaded.data[Unit_Soldier][HOUSE_HARKONNEN].weaponrange == 3
            && loaded.garrisonCollapseDamagePercent == 37
            && loaded.getEffectiveHash() != baseHash,
            "Real INI data-switch effect, collapse settings or capability hash was absent");
        check("ini_switch", "global7=1;atreides1=1;harkonnen6=1;effective_stats=1;collapse_preserved=1;hash_changed=1");
    }
    ObjectData candidate = world.game->objectData;
    for(int variant : {0, 7, 1, 2, 3, 6}) {
        candidate = world.game->objectData;
        ObjectData expected = world.game->objectData;
        candidate.applyInfantryBalanceVariant(kOwn, variant);
        auto& soldier = expected.data[Unit_Soldier][kOwn];
        auto& trooper = expected.data[Unit_Trooper][kOwn];
        if(variant != 0) soldier.price = 60;
        if(variant == 3 || variant == 6) soldier.weaponrange = std::max(3, soldier.weaponrange);
        if(variant == 1 || variant == 6) {
            soldier.viewrange = std::max(3, soldier.weaponrange);
            trooper.viewrange = trooper.weaponrange;
        }
        if(variant == 2 || variant == 6) { soldier.maxspeed *= 1.5_fix; trooper.maxspeed *= 1.5_fix; }
        const auto actual = bytes(candidate);
        const auto expectedBytes = bytes(expected);
        require(actual.size() == expectedBytes.size()
                    && std::equal(actual.begin(), actual.end() - NUM_HOUSES, expectedBytes.begin()),
                "Variant changed an unrequested blueprint, All Units permission or collapse field");
        for(int h = 0; h < NUM_HOUSES; ++h)
            require(actual[actual.size() - NUM_HOUSES + h] == (h == kOwn ? variant : 0),
                    "Selector suffix changed another house or is not at the complete ObjectData boundary");
        require(candidate.data[Unit_Infantry][kOwn].price == 50 && candidate.data[Unit_Troopers][kOwn].price == 200,
                "Single-unit experiment accidentally repriced squads");
        require(candidate.data[Unit_Soldier][kOwn].weapondamage == 3
            && candidate.data[Unit_Trooper][kOwn].weapondamage == 5, "Infantry weapon payload changed");
        require(world.game->getGameInitSettings().getGameOptions().getHash() == optionsHash,
                "Infantry selectors changed current All Units/capture game options");
        check("data_arm_" + std::to_string(variant), "effective=1;unrelated_fields_unchanged=1");
    }
    for(int invalid : {4, 5}) {
        bool rejected = false;
        try { candidate.applyInfantryBalanceVariant(kEnemy, invalid); } catch(const std::runtime_error&) { rejected = true; }
        require(rejected, "Removed/non-applicable infantry variant was admitted");
        INIFile ini(ModManager::instance().getActiveObjectDataPath());
        ini.setIntValue("Map Settings", "InfantryBalanceVariant", invalid);
        const auto path = environment("IBP_OUT") + "/invalid-rules.ini";
        require(ini.saveChangesTo(path), "Could not retain the rejected INI selector input");
        rejected = false;
        try { ObjectData loaded; loaded.loadFromINIFile(path, false, false); }
        catch(const std::runtime_error&) { rejected = true; }
        require(rejected, "Real INI load admitted a removed/non-applicable infantry variant");
    }
    check("rejected_arms", "api_reject4=1;api_reject5=1;ini_reject4=1;ini_reject5=1");

    candidate = world.game->objectData;
    candidate.garrisonCollapseDamagePercent = 37;
    constexpr std::array<int, 6> arms{0, 7, 1, 2, 3, 6};
    for(int h = 0; h < NUM_HOUSES; ++h) candidate.applyInfantryBalanceVariant(h, arms[h % arms.size()]);
    candidate.logSettings();
    const auto saved = bytes(candidate);
    const Uint32 previousVersion = world.game->loadedSavegameVersion;
    auto loadAndSentinel = [&](const std::vector<Uint8>& input, int houses, Uint32 version) {
        world.game->loadedSavegameVersion = version;
        for(bool sentinel : {false, true}) {
            std::vector<Uint8> record = input;
            if(sentinel) record.insert(record.end(), {0x91, 0x32, 0x7b, 0xe4});
            IMemoryStream stream(reinterpret_cast<const char*>(record.data()), static_cast<int>(record.size()));
            ObjectData loaded;
            loaded.load(stream, 0, houses);
            const bool legacy = version < SAVEGAMEVERSION_INFANTRY_BALANCE;
            for(int h = 0; h < NUM_HOUSES; ++h)
                require(loaded.getInfantryBalanceVariant(h) == (legacy ? 0 : arms[h % arms.size()]),
                        "Selector roundtrip lost a house or invented an old-save selector");
            require(loaded.garrisonCollapseDamagePercent == (version >= 9907 ? 37 : 50),
                    "ObjectData selector suffix displaced collapse tuning after retired healing was discarded");
            if(sentinel)
                for(Uint8 value : {0x91, 0x32, 0x7b, 0xe4})
                    require(stream.readUint8() == value, "ObjectData consumed following bytes or left its suffix unread");
            require(stream.getRemainingLength() == 0, "ObjectData did not consume its exact versioned record");
            if(!legacy && houses == NUM_HOUSES)
                require(bytes(loaded) == saved && loaded.getEffectiveHash() == candidate.getEffectiveHash(),
                        "ObjectData byte/hash roundtrip drifted");
            if(legacy) {
                const auto restored = bytes(loaded);
                const size_t retained = saved.size() - NUM_HOUSES - (version < 9907 ? sizeof(Sint32) : 0);
                require(restored.size() == saved.size()
                            && std::equal(restored.begin(), restored.begin() + retained, saved.begin()),
                        "Legacy load changed a saved blueprint or an existing map setting");
            }
        }
    };
    loadAndSentinel(saved, NUM_HOUSES, SAVEGAMEVERSION);
    // Stefan removed garrison healing: new9911 has eight limits THEN collapse, not a healing rate.
    constexpr size_t mapBytes = 9 * sizeof(Sint32);
    const size_t tableBytes = saved.size() - sizeof(Uint32) - mapBytes - NUM_HOUSES;
    require(tableBytes % (Num_ItemID * NUM_HOUSES) == 0, "Serialized blueprint row width changed");
    const size_t rowBytes = tableBytes / (Num_ItemID * NUM_HOUSES);
    std::vector<Uint8> twelve(saved.begin(), saved.begin() + sizeof(Uint32));
    for(int item = 0; item < Num_ItemID; ++item) {
        const auto begin = saved.begin() + sizeof(Uint32) + item * NUM_HOUSES * rowBytes;
        twelve.insert(twelve.end(), begin, begin + NUM_PLAYER_HOUSES * rowBytes);
    }
    twelve.insert(twelve.end(), saved.end() - mapBytes - NUM_HOUSES, saved.end());
    loadAndSentinel(twelve, NUM_PLAYER_HOUSES, SAVEGAMEVERSION);
    OMemoryStream retiredRate;
    retiredRate.open();
    retiredRate.writeSint32(31);
    auto withOldHealing = [&](std::vector<Uint8> record) {
        const auto* first = reinterpret_cast<const Uint8*>(retiredRate.getData());
        record.insert(record.end() - NUM_HOUSES - sizeof(Sint32), first, first + sizeof(Sint32));
        return record;
    };
    const auto old = withOldHealing(saved);
    for(const Uint32 legacyVersion : {Uint32{9909}, Uint32{9910}}) {
        loadAndSentinel(old, NUM_HOUSES, legacyVersion);
        loadAndSentinel(withOldHealing(twelve), NUM_PLAYER_HOUSES, legacyVersion);
    }
    std::vector<Uint8> legacy(old.begin(), old.end() - NUM_HOUSES);
    loadAndSentinel(legacy, NUM_HOUSES, 9907);
    legacy.resize(legacy.size() - sizeof(Sint32)); // 9906 has healing, but no collapse tuning.
    loadAndSentinel(legacy, NUM_HOUSES, 9906);
    world.game->loadedSavegameVersion = SAVEGAMEVERSION;
    for(int value : {4, 5}) {
        auto invalid = saved;
        invalid.back() = value;
        bool rejected = false;
        try { IMemoryStream stream(reinterpret_cast<const char*>(invalid.data()), static_cast<int>(invalid.size())); ObjectData loaded; loaded.load(stream); }
        catch(const std::runtime_error&) { rejected = true; }
        require(rejected, "Serialized removed/non-applicable infantry variant was accepted");
    }
    world.game->loadedSavegameVersion = previousVersion;
    check("serialization", "new9911=1;new_12_house_table=1;legacy9910=1;legacy9909=1;legacy9907=1;legacy9906=1;"
          "healing_bytes_discarded=4;collapse_before_selectors=1;exact_eof=1;sentinel=1;reject4=1;reject5=1");
}

void contentIsolationChecks() {
    require(currentGame == nullptr, "Content isolation must run between game lifetimes");
    require(ModManager::instance().setActiveMod("Tornie"), "Missing real Tornie content for isolation check");
    ObjectData loaded;
    loaded.loadFromINIFile(environment("IBP_OUT") + "/selected-rules.ini", false, false);
    for(int h = 0; h < NUM_HOUSES; ++h)
        require(loaded.getInfantryBalanceVariant(h) == 0 && loaded.data[Unit_Soldier][h].price == 30,
                "Standard-content experiments leaked into Tornie neutral-blueprint loads");
    require(ModManager::instance().setActiveMod("dunecity"), "Could not restore the real DuneCity content");
    check("content_isolation", "tornie_real_mod=1;positive_selector_ignored=1;dunecity_restored=1");
}

struct ContactResult { bool acquired = false; int shots = 0; double damage = 0; };
ContactResult contact(int variant, int item, int distance, bool rangeSpotter) {
    World world(variant);
    auto* victim = world.spawn(1, Unit_Tank, Coord(30 + distance, 40));
    auto* shooter = world.spawn(0, item, Coord(30, 40));
    if(rangeSpotter) world.spawn(0, Unit_MCV, Coord(32, 41)); // A real, identical spotter in both range arms.
    Observation observation;
    observation.add(shooter, 0, 1); observation.add(victim, 1, 1); active = &observation;
    const auto victimID = victim->getObjectID();
    const double health = victim->getHealth().toDouble();
    shooter->doSetAttackMode(rangeSpotter ? HOLD : AREAGUARD);
    for(int tick = 0; tick < 900; ++tick) {
        observation.tick = tick;
        world.game->updateGameState(); observation.sample(world);
    }
    victim = world.unit(victimID);
    return {observation.men[0].acquired, observation.men[0].shots,
            health - (victim ? victim->getHealth().toDouble() : 0)};
}

int arrival(int variant, int item) {
    World world(variant);
    auto* walker = world.spawn(0, item, Coord(15, 40));
    // A short real route is sufficient to measure speed. Twenty tiles can exceed
    // this bound at the native Dynasty infantry terrain throttle.
    const Coord destination(23, 40);
    walker->doSetAttackMode(GUARD);
    walker->doMove2Pos(destination, true);
    int arrived = -1;
    for(int tick = 1; tick <= 5000; ++tick) {
        world.game->updateGameState();
        if(walker->getLocation() == destination && !walker->isMoving()) { arrived = tick; break; }
    }
    require(arrived > 0, "Speed fixture never completed its real eight-tile walk");
    return arrived;
}

void effectChecks() {
    for(int item : {Unit_Soldier, Unit_Trooper}) {
        const int distance = item == Unit_Soldier ? 3 : 5;
        const auto off = contact(7, item, distance, false), on = contact(1, item, distance, false);
        require(!off.acquired && off.shots == 0 && off.damage == 0, "Sight control saw through unexplored ground");
        require(on.acquired && on.shots > 0 && on.damage > 0, "V1 did not acquire and damage a real ground target");
        const int slow = arrival(7, item), fast = arrival(2, item), baseline = arrival(0, item);
        require(slow == baseline && fast < slow && fast * 5 < slow * 4, "V2 did not shorten real travel; OFF drifted");
        check("sight_" + std::to_string(item), "off_acquire=0;on_acquire=1;on_shots=" + std::to_string(on.shots));
        check("speed_" + std::to_string(item), "off_ticks=" + std::to_string(slow) + ";on_ticks=" + std::to_string(fast));
    }
    // Stefan, 2026-11-29, after this study: "make range 3". The Dune City Soldier now has range 3 itself, so
    // the control fires at three tiles and V3 (max(3, range)) leaves it unchanged; neither reaches four.
    const auto control = contact(7, Unit_Soldier, 3, true), longRange = contact(3, Unit_Soldier, 3, true);
    const auto controlFar = contact(7, Unit_Soldier, 4, true), longRangeFar = contact(3, Unit_Soldier, 4, true);
    require(control.acquired && control.shots > 0 && control.damage > 0, "Range-3 Soldier did not fire at three tiles");
    require(longRange.acquired && longRange.shots > 0 && longRange.damage > 0, "V3 did not fire at three tiles from Hold");
    require(controlFar.shots == 0 && controlFar.damage == 0 && longRangeFar.shots == 0 && longRangeFar.damage == 0,
            "A Soldier fired beyond three tiles");
    check("range", "control_shots=" + std::to_string(control.shots) + ";on_shots=" + std::to_string(longRange.shots)
          + ";far_shots=0;real_spotter=1");
}

void weaponChecks() {
    struct Case { int item, distance, bullet, payload; const char* name; };
    for(const auto& probe : {Case{Unit_Soldier, 1, Bullet_ShellSmall, 3, "soldier"},
                            Case{Unit_Trooper, 1, Bullet_ShellSmall, 5, "trooper_close"},
                            Case{Unit_Trooper, 3, Bullet_SmallRocket, 4, "trooper_ranged"}}) {
        World world(0);
        auto* target = world.spawn(1, Unit_Tank, Coord(30 + probe.distance, 40));
        auto* shooter = world.spawn(0, probe.item, Coord(30, 40));
        world.spawn(0, Unit_MCV, Coord(32, 41));
        shooter->doSetAttackMode(HOLD);
        bool observed = false;
        for(int tick = 0; tick < 400 && !observed; ++tick) {
            world.game->updateGameState();
            for(const auto* bullet : bulletList) if(bullet->shooterID == shooter->getObjectID()) {
                require(bullet->getBulletID() == probe.bullet && bullet->getDamage() == probe.payload,
                        "Real infantry attack emitted the wrong weapon or numeric payload");
                observed = true;
            }
        }
        require(observed, "No real source projectile in weapon audit");
        const auto before = target->getHealth();
        // Isolate the centre hit after observing the real weapon. This is the production damage
        // path, not an invented victim-armour multiplier; no fight CSV uses injected damage.
        currentGameMap->damage(shooter->getObjectID(), shooter->getOwner(), target->getCenterPoint(),
            probe.bullet, probe.payload, TILESIZE, false, false);
        const int removed = lround(before - target->getHealth());
        require(removed == probe.payload, "Vehicle armour reduced a Soldier/Trooper centre hit");
        check(std::string("weapon_") + probe.name, "source_payload=" + std::to_string(probe.payload)
              + ";tank_centre_hp=" + std::to_string(removed));
    }
    World world(7);
    auto* target = world.spawn(1, Unit_Soldier, Coord(34, 40));
    auto* neighbour = world.spawn(1, Unit_Soldier, Coord(34, 40));
    auto* tank = world.spawn(0, Unit_Tank, Coord(30, 40));
    world.spawn(0, Unit_MCV, Coord(33, 41));
    target->setHealth(1); neighbour->setHealth(1);
    Observation observation;
    observation.add(target, 1, 1); observation.add(neighbour, 1, 1); observation.add(tank, 0, 1);
    active = &observation;
    tank->doSetAttackMode(HOLD);
    for(int tick = 0; tick < 600 && observation.alive(world, 1); ++tick) {
        world.game->updateGameState(); observation.tick = tick; observation.sample(world);
    }
    int shot = 0, splash = 0;
    for(const auto& man : observation.men) if(man.side == 1) {
        require(man.died, "Death source fixture lost a callback");
        shot += man.cause == static_cast<int>(InfantryBalance::DeathCause::Shot);
        splash += man.cause == static_cast<int>(InfantryBalance::DeathCause::Splash);
    }
    require(shot == 1 && splash == 1 && observation.men[2].shots > 0,
            "Lethal intended shot and bystander splash were not classified at their source");
    check("death_source", "lethal_shot=1;lethal_splash=1;duplicate_callbacks=0");
}

void sameTileStepCrushCheck() {
    // Study188 crash (BigCity seed 9452, SIGSEGV in Tile::squash): a Trooper's route step onto its
    // own tile (UnitBase::navigate -> InfantryBase::assignToMap) listed it there twice; a tank
    // then crushed the tile, and the Trooper's destroy() freed the node squash() read next.
    World world(0);
    auto* trooper = dynamic_cast<InfantryBase*>(world.spawn(0, Unit_Trooper, Coord(40, 40)));
    auto* soldier = dynamic_cast<InfantryBase*>(world.spawn(0, Unit_Soldier, Coord(40, 40)));
    auto* tank = dynamic_cast<TrackedUnit*>(world.spawn(1, Unit_Tank, Coord(38, 40)));
    require(trooper && soldier && tank, "Same-tile crush fixture lacks its real units");
    Tile* tile = currentGameMap->getTile(40, 40);
    const auto listed = [tile](Uint32 id) {
        return std::count(tile->getInfantryList().begin(), tile->getInfantryList().end(), id);
    };
    const Uint32 trooperID = trooper->getObjectID(), soldierID = soldier->getObjectID();
    const int before = trooper->getTilePosition();
    trooper->assignToMap(trooper->getLocation());
    require(trooper->getTilePosition() != before && trooper->getTilePosition() != soldier->getTilePosition(),
            "A same-tile step no longer moves the Trooper to a free sub-position");
    require(listed(trooperID) == 1 && listed(soldierID) == 1,
            "A same-tile step listed the Trooper on its own tile twice");
    // A save written before the fix can still hold the duplicate: squash must survive it.
    tile->assignedInfantryList.push_front(trooperID);
    require(listed(trooperID) == 2, "Legacy duplicate fixture was not installed");
    Observation observation; observation.add(trooper, 0, 1); observation.add(soldier, 0, 1); active = &observation;
    tile->squash(tank);
    active = nullptr;
    const auto* trooperAfter = world.unit(trooperID);
    const auto* soldierAfter = world.unit(soldierID);
    require((!trooperAfter || trooperAfter->getHealth() <= 0) && (!soldierAfter || soldierAfter->getHealth() <= 0),
            "Crushing a tile with a duplicated Trooper left an occupant alive");
    for(const auto& man : observation.men)
        require(man.died && man.cause == static_cast<int>(InfantryBalance::DeathCause::Crushed),
                "Same-tile crush death was missed or misclassified");
    require(!tile->hasInfantry(), "Crushed occupants are still listed on their tile");
    check("crush_same_tile_step", "listed_once=1;new_subposition=1;legacy_duplicate_crushed=1;crushed_deaths=2");
}

void overfullTileCheck() {
    // A second three-man squad delivered to the same factory spot (BuilderBase::update) puts a sixth
    // man on a tile. Tile::assignInfantry gave him sub-position NUM_INFANTRY_PER_TILE, one past
    // InfantryBase's offsets, and his real position came from the pointer stored after them: on the
    // same seed and binary, vanilla Atreides mission 5 played differently in every process.
    World world(0);
    const Coord at(40, 40);
    std::vector<const InfantryBase*> men;
    for(int i = 0; i < 6; ++i) men.push_back(dynamic_cast<const InfantryBase*>(world.spawn(0, Unit_Trooper, at)));
    for(const InfantryBase* man : men) {
        require(man != nullptr, "Full-tile fixture lacks its real Troopers");
        require(man->getTilePosition() >= 0 && man->getTilePosition() < NUM_INFANTRY_PER_TILE,
                "A man on a full tile has no sub-position on it");
        const int x = man->getRealX().lround() - at.x * TILESIZE, y = man->getRealY().lround() - at.y * TILESIZE;
        require(x >= 0 && x < TILESIZE && y >= 0 && y < TILESIZE, "A man on a full tile stands off his tile");
    }
    check("full_tile_sub_positions", "men=6;sub_position_on_tile=6;real_position_on_tile=6");
}

void crushChecks() {
    sameTileStepCrushCheck();
    overfullTileCheck();
    // Diagnostics only: no crush-rule intervention remains in the experiment.
    for(int item : {Unit_Soldier, Unit_Trooper}) {
        {
            World world(7);
            auto* foot = world.spawn(0, item, Coord(40, 40));
            auto* tank = dynamic_cast<TrackedUnit*>(world.spawn(1, Unit_Tank, Coord(38, 40)));
            require(tank && tank->canPass(40, 40), "Baseline tracked unit cannot take its real crush path");
            Observation observation; observation.add(foot, 0, 1); active = &observation;
            const auto id = foot->getObjectID();
            currentGameMap->getTile(40, 40)->squash(tank);
            const auto* survivor = world.unit(id);
            require((!survivor || survivor->getHealth() <= 0) && observation.men[0].died
                        && observation.men[0].cause == static_cast<int>(InfantryBalance::DeathCause::Crushed),
                    "Baseline squash death was missed or misclassified");
        }
        World world(7);
        auto* foot = world.spawn(0, item, Coord(40, 40));
        auto* tank = world.spawn(1, Unit_Tank, Coord(36, 40));
        tank->primaryWeaponTimer = 1000;
        tank->secondaryWeaponTimer = 1000;
        Observation observation; observation.add(foot, 0, 1); observation.add(tank, 1, 1); active = &observation;
        tank->doAttackObject(foot, true);
        for(int tick = 0; tick < 2400 && observation.alive(world, 0); ++tick) {
            observation.tick = tick; world.game->updateGameState(); observation.sample(world);
        }
        require(observation.men[0].died
                    && observation.men[0].cause == static_cast<int>(InfantryBalance::DeathCause::Crushed),
                "Baseline forced tracked assault did not really crush its infantry victim");
        check("crush_" + std::to_string(item) + "_arm_7", "tile_squash=1;forced_assault=1;real_crushed_death=1");
    }
}

struct Pair { const char* name; int own, enemy; };
const Pair pairs[] = {
    {"soldier-trike", Unit_Soldier, Unit_Trike}, {"soldier-quad", Unit_Soldier, Unit_Quad},
    {"soldier-tank", Unit_Soldier, Unit_Tank}, {"soldier-launcher", Unit_Soldier, Unit_Launcher},
    {"soldier-soldier", Unit_Soldier, Unit_Soldier}, {"soldier-trooper", Unit_Soldier, Unit_Trooper},
    {"trooper-trike", Unit_Trooper, Unit_Trike}, {"trooper-quad", Unit_Trooper, Unit_Quad},
    {"trooper-tank", Unit_Trooper, Unit_Tank}, {"trooper-launcher", Unit_Trooper, Unit_Launcher},
    {"trooper-trooper", Unit_Trooper, Unit_Trooper}
}; // Soldier/Trooper is deliberately not duplicated as Trooper/Soldier.

Coord slot(int side, int index, bool infantry, bool mirror) {
    const int cell = infantry ? index / 5 : index;
    const int column = cell / 5, lane = cell % 5;
    const bool left = (side == 0) != mirror;
    return Coord(left ? 30 - column : 49 + column, 32 + lane * 4);
}

std::vector<UnitBase*> buySquads(World& world, int item, int orders, bool mirror) {
    auto* owner = world.house(0);
    auto place = [&](int type, int x, int y) {
        auto* building = owner->placeStructure(NONE_ID, type, x, y, true, true);
        require(building != nullptr, "Cannot place real squad producer prerequisites");
        return building;
    };
    for(int x : {2, 5, 8, 11}) place(Structure_WindTrap, x, 3);
    place(Structure_Radar, 2, 7);
    auto* barracks = place(Structure_Barracks, 6, 7);
    auto* producer = dynamic_cast<BuilderBase*>(item == Unit_Soldier ? barracks : place(Structure_WOR, 10, 7));
    require(producer != nullptr, "Squad purchase did not use a real builder");
    producer->updateBuildList();
    const int squad = item == Unit_Soldier ? Unit_Infantry : Unit_Troopers;
    const int price = world.game->objectData.data[squad][kOwn].price;
    require(producer->isAvailableToBuild(squad) && producer->getBuildItem(squad)->price == price,
            "Squad is unavailable or catalogue price differs from table");
    std::vector<UnitBase*> purchased;
    std::set<Uint32> known;
    for(const auto* unit : unitList) known.insert(unit->getObjectID());
    const auto before = owner->getStartingCredits() + owner->getEarnedCredits();
    // Production infrastructure is not part of either army's budget. Defer its independent
    // 15-second power bill during setup, without changing real squad price/payment/production.
    const int powerUsageTimer = owner->powerUsageTimer;
    owner->powerUsageTimer = (orders + 1) * 200;
    for(int order = 0; order < orders; ++order) {
        const size_t previous = purchased.size();
        producer->doProduceItem(squad);
        require(producer->getCurrentProducedItem() == squad, "Real squad order was rejected");
        for(int tick = 0; tick < 200 && (purchased.size() < previous + 3 || producer->getProductionQueueSize()); ++tick) {
            world.game->updateGameState();
            for(auto* unit : unitList) if(unit->getOwner() == owner && known.insert(unit->getObjectID()).second) {
                require(unit->getItemID() == item, "Squad emitted an unexpected unit type");
                unit->doSetAttackMode(STOP);
                unit->setGuardPoint(slot(0, static_cast<int>(purchased.size()), true, mirror));
                unit->deploy(unit->getGuardPoint());
                purchased.push_back(unit);
            }
        }
        require(purchased.size() == previous + 3 && producer->getProductionQueueSize() == 0,
                "A paid order did not actually emit exactly three men");
    }
    const auto paid = before - owner->getStartingCredits() - owner->getEarnedCredits();
    owner->powerUsageTimer = powerUsageTimer;
    require(paid == orders * price, "Squad army did not pay its exact purchase budget");
    return purchased;
}

void forceOrders(World& world, Observation& observation, int& orders) {
    for(const auto& vehicle : observation.men) if(vehicle.side == 1) {
        auto* unit = world.unit(vehicle.id);
        if(!unit || unit->getHealth() <= 0 || unit->hasATarget()) continue;
        const UnitBase* nearest = nullptr;
        auto distance = FixPt_MAX;
        for(const auto& foot : observation.men) if(foot.side == 0) {
            const auto* candidate = world.unit(foot.id);
            if(!candidate || candidate->getHealth() <= 0) continue;
            const auto nextDistance = blockDistance(unit->getLocation(), candidate->getLocation());
            if(nextDistance < distance) { distance = nextDistance; nearest = candidate; }
        }
        if(nearest) { unit->doAttackObject(nearest, true); ++orders; }
    }
}

void fight(std::ostream& csv, int variant, int seed, const Pair& pair, const std::string& terrain,
           const std::string& order, const std::string& purchase, int budget, bool mirror, int tickCap) {
    World world(variant, seed);
    const bool squad = purchase == "squad";
    const int ownOrderItem = squad ? (pair.own == Unit_Soldier ? Unit_Infantry : Unit_Troopers) : pair.own;
    const int ownPrice = world.game->objectData.data[ownOrderItem][kOwn].price;
    const int enemyPrice = world.game->objectData.data[pair.enemy][kEnemy].price;
    require(ownPrice > 0 && enemyPrice > 0 && budget % ownPrice == 0 && budget % enemyPrice == 0,
            "Budget is not exactly divisible by both actual purchase prices (Launcher is 450)");
    const int ownOrders = budget / ownPrice, enemyOrders = budget / enemyPrice;
    const int ownCount = ownOrders * (squad ? 3 : 1);
    require(ownCount <= 220 && enemyOrders <= 220, "Army exceeds the bounded fixture footprint");
    Observation observation;
    if(squad) {
        for(auto* unit : buySquads(world, pair.own, ownOrders, mirror)) observation.add(unit, 0, ownPrice / 3.0);
    } else for(int i = 0; i < ownCount; ++i)
        observation.add(world.spawn(0, pair.own, slot(0, i, true, mirror)), 0, ownPrice);
    const bool enemyInfantry = pair.enemy == Unit_Soldier || pair.enemy == Unit_Trooper;
    for(int i = 0; i < enemyOrders; ++i)
        observation.add(world.spawn(1, pair.enemy, slot(1, i, enemyInfantry, mirror)), 1, enemyPrice);
    if(terrain == "city") world.city(mirror);
    require(observation.alive(world, 0) == ownCount && observation.alive(world, 1) == enemyOrders,
            "Prescribed starting counts are not the paid counts");
    require(ownOrders * ownPrice == budget && enemyOrders * enemyPrice == budget, "Unequal starting credits");
    active = &observation;
    for(const auto& man : observation.men) {
        auto* unit = world.unit(man.id);
        unit->setAngle(((man.side == 0) != mirror) ? RIGHT : LEFT);
        if(order == "guard" && man.side == 0) unit->doSetAttackMode(AREAGUARD);
        else if(order != "forced_crush" || man.side == 0)
            unit->doHuntToward(((man.side == 0) != mirror) ? 57 : 22, unit->getLocation().y);
    }
    int forcedOrders = 0, ticks = 0;
    for(; ticks < tickCap; ++ticks) {
        observation.tick = ticks;
        if(order == "forced_crush" && ticks % 50 == 0) forceOrders(world, observation, forcedOrders);
        world.game->updateGameState(); observation.sample(world);
        if(observation.alive(world, 0) == 0 || observation.alive(world, 1) == 0) { ++ticks; break; }
    }
    // Stop all surviving units, including ejected crews, before draining in-flight projectiles.
    if(ticks < tickCap) {
        for(auto* unit : unitList) unit->doSetAttackMode(STOP);
        for(int tail = 0; tail < 200 && !bulletList.empty(); ++tail) {
            observation.tick = ticks++; world.game->updateGameState(); observation.sample(world);
        }
    }
    int lost[2] = {}, shots[2] = {}, acquired[2] = {}, causes[2][3] = {}, firstContact[2] = {-1, -1};
    double credits[2] = {}, partial[2] = {}, travel[2] = {};
    for(const auto& man : observation.men) {
        const auto* unit = world.unit(man.id);
        const bool gone = !unit || unit->getHealth() <= 0;
        require(gone == man.died, "A prescribed casualty lacks exactly one terminal source callback");
        if(gone) { ++lost[man.side]; credits[man.side] += man.credit; ++causes[man.side][man.cause]; }
        else partial[man.side] += man.credit * (1 - unit->getHealth().toDouble() / man.maximum);
        shots[man.side] += man.shots; acquired[man.side] += man.acquired; travel[man.side] += man.travel;
        if(man.firstTarget >= 0 && (firstContact[man.side] < 0 || man.firstTarget < firstContact[man.side])) firstContact[man.side] = man.firstTarget;
    }
    require(shots[0] + shots[1] > 0 && acquired[0] + acquired[1] > 0, "Fight never acquired or fired at prescribed opponents");
    require(lost[0] + lost[1] > 0, "Fight produced no real prescribed deaths within its bound");
    const int ownAlive = ownCount - lost[0], enemyAlive = enemyOrders - lost[1];
    const int result = enemyAlive == 0 && ownAlive > 0 ? 1 : ownAlive == 0 && enemyAlive > 0 ? -1 : 0;
    int zonesLost = 0;
    for(Uint32 id : world.zones) {
        const auto* zone = world.game->getObjectManager().getObject(id);
        zonesLost += !zone || zone->getHealth() <= 0;
    }
    csv << environment("IBP_SHA") << ',' << environment("IBP_PROBE_HASH") << ',' << variant << ',' << seed << ',' << pair.name << ',' << pair.own << ',' << pair.enemy
        << ',' << terrain << ',' << order << ',' << purchase << ',' << budget << ',' << mirror
        << ',' << ownPrice << ',' << enemyPrice << ',' << ownOrders << ',' << enemyOrders << ',' << ownCount << ',' << enemyOrders
        << ',' << result << ',' << (result == 1 ? "win" : result == -1 ? "loss" : "draw")
        << ',' << budget << ',' << budget << ',' << credits[0] << ',' << credits[1]
        << ',' << budget - credits[0] << ',' << budget - credits[1] << ',' << partial[0] << ',' << partial[1]
        << ',' << ownAlive << ',' << enemyAlive << ',' << lost[1] << ',' << lost[0]
        << ',' << causes[0][0] << ',' << causes[0][1] << ',' << causes[0][2]
        << ',' << causes[1][0] << ',' << causes[1][1] << ',' << causes[1][2]
        << ',' << ticks << ',' << tickCap << ',' << shots[0] << ',' << shots[1] << ',' << acquired[0] << ',' << acquired[1]
        << ',' << firstContact[0] << ',' << firstContact[1] << ',' << travel[0] << ',' << travel[1]
        << ',' << forcedOrders << ',' << world.zones.size() << ',' << zonesLost << ",1"
        << ',' << (ownAlive && enemyAlive ? "tick_cap" : "elimination") << '\n';
    csv.flush();
}

} // namespace InfantryBalanceProbe

int runInfantryBalanceProbe() {
    using namespace InfantryBalanceProbe;
    const std::string out = environment("IBP_OUT");
    require(!out.empty(), "Missing probe output directory");
    require(ModManager::instance().setActiveMod("dunecity"), "Missing shipped DuneCity content");
    settings.general.playerName = "Infantry tester";
    modOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    Hooks hooks; // Installed before init, restored only after every World has drained/destructed.
    checks.open(out + "/checks.csv"); checks << "check,detail\n";
    if(environment("IBP_ASSERTIONS") == "1") {
        dataChecks(); contentIsolationChecks(); effectChecks(); weaponChecks(); crushChecks();
    }
    if(environment("IBP_MATRIX", "1") == "1") {
        std::ofstream csv(out + "/fights.csv");
        csv << "source_sha,probe_hash,variant,seed,pair,troop,opponent,terrain,order,purchase_mode,budget,mirror,own_order_price,enemy_order_price,own_orders,enemy_orders,own_start_count,enemy_start_count,result,outcome,own_start_credits,enemy_start_credits,own_lost_credits,enemy_lost_credits,own_surviving_credits,enemy_surviving_credits,own_partial_hp_credits,enemy_partial_hp_credits,own_survivors,enemy_survivors,own_killed,enemy_killed,own_shot_deaths,own_splash_deaths,own_crushed_deaths,enemy_shot_deaths,enemy_splash_deaths,enemy_crushed_deaths,ticks,tick_cap,own_shots,enemy_shots,own_acquired,enemy_acquired,own_first_contact,enemy_first_contact,own_travel_pixels,enemy_travel_pixels,forced_orders,city_blocks,city_blocks_lost,original_damage,termination\n";
        const auto selectedPairs = split(environment("IBP_PAIRS"));
        const int variant = std::stoi(environment("IBP_VARIANT", "0"));
        const auto terrain = environment("IBP_TERRAIN", "open"), purchase = environment("IBP_PURCHASE", "single");
        int fights = 0;
        for(const auto& pair : pairs) {
            if(std::find(selectedPairs.begin(), selectedPairs.end(), pair.name) == selectedPairs.end()) continue;
            for(const auto& seed : split(environment("IBP_SEEDS")))
            for(const auto& budget : split(environment("IBP_BUDGETS")))
            for(const auto& order : split(environment("IBP_ORDERS"))) {
                if(order == "forced_crush" && pair.enemy != Unit_Tank && pair.enemy != Unit_Launcher) continue;
                for(bool mirror : {false, true}) {
                    fight(csv, variant, std::stoi(seed), pair, terrain, order, purchase, std::stoi(budget), mirror,
                          std::stoi(environment("IBP_TICKS", "10000")));
                    ++fights;
                }
            }
        }
        require(fights > 0, "Empty selected combat matrix");
        SDL_Log("INFANTRY_BALANCE_MATRIX: arm=%d terrain=%s fights=%d", variant, terrain.c_str(), fights);
    }
    checks.close();
    SDL_Log("INFANTRY_BALANCE_PASS");
    return -1;
}
