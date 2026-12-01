#include <sstream>
// Included only by campaign-balance-probe.inc (run-campaign-balance.py --match-sides, driven by
// tests/ai/vanilla-match.py).
//
// Vanilla matches from a Construction Yard start (docs/formations.md, "Scenario tests"): a bundled
// map file as the lobby would start it (its own MCV/yard, units and credits, the lobby's default
// options), every house on its own team and controlled by a QuantBot with its test-only force
// flags (FormationDuel::parseSides labels) or by the classic AI Player (label "ai"). The match
// runs until one house is left or the time limit, alongside the wave measurement
// (formation-wave-measure.inc). Once a game minute every playing house is sampled
// (EliminationMatch::sample: credits, army, harvesters, structures, factories), each house's
// elimination is logged with its cycle, and the end reports every side (FormationDuel::report).
// Read-only apart from the overrides set before the first cycle.
#include <units/MCV.h>
#include <InfantryBalance.h>
#include <array>
#include <string_view>
#include <unordered_map>

namespace VanillaMatch {

struct State {
    std::vector<FormationDuel::Side> sides;
    std::map<int, Uint32> eliminated;   ///< house -> first cycle it was no longer alive
    FormationDuel::GenomePhases genome;
};

/// BALANCE_MATCH_SIDES ("house:label,...", slot order), empty when the variable is unset.
inline std::vector<FormationDuel::Side> sidesFromEnv() {
    const char* text = std::getenv("BALANCE_MATCH_SIDES");
    auto sides = text ? FormationDuel::parseSides(text, true) : std::vector<FormationDuel::Side>{};
    bool infantry = false;
    for(auto& side : sides)
        if(side.style.compare(0, 10, "infantry-v") == 0) {
            if(side.label.size() != 19 || side.label.compare(0, 18, "default@infantry-v") != 0
                || std::string_view("071236").find(side.label.back()) == std::string_view::npos)
                throw std::runtime_error("Infantry arms require default@infantry-v0/7/1/2/3/6");
            side.style.clear(); // Harness selector, never a QuantBot play-style key.
            infantry = true;
        }
    if(infantry)
        for(const auto& side : sides)
            if(side.label.compare(0, 18, "default@infantry-v") != 0)
                throw std::runtime_error("Every infantry arm seat must name its explicit variant");
    return sides;
}

inline bool infantrySides(const std::vector<FormationDuel::Side>& sides) {
    return !sides.empty() && sides.front().label.compare(0, 18, "default@infantry-v") == 0;
}

struct InfantryReference { int price = 0, view = 0, range = 0; FixPoint speed = 0; };
inline std::array<std::array<InfantryReference, 2>, NUM_HOUSES> infantryReference{};
void startInfantryAudit(const std::vector<FormationDuel::Side>& sides);

// Called only by generated probe Game.cpp immediately after its fresh table load.
void applyInfantryVariants(ObjectData& data) {
    const auto sides = sidesFromEnv();
    if(!infantrySides(sides)) return;
    if(!unitList.empty() || !structureList.empty())
        throw std::runtime_error("Infantry variants must precede every map object");
    auto& config = getQuantBotConfig();
    config.force.economyFirst = true;
    config.force.repairReturnCheck = true;
    config.force.squadOrders = true;
    config.force.infantryLanes = true;
    config.force.infantryInMix = true;
    config.force.garrisonHold = true;
    config.force.airliftColonists = true;
    for(const auto& side : sides) {
        const int variant = side.label.back() - '0';
        int index = 0;
        for(const int item : {Unit_Soldier, Unit_Trooper}) {
            const auto& row = data.data[item][side.house];
            infantryReference[side.house][index++] = {row.price, row.viewrange, row.weaponrange, row.maxspeed};
        }
        data.applyInfantryBalanceVariant(side.house, variant);
        SDL_Log("INFANTRY_BALANCE_APPLIED: house=%d variant=%d before_objects=1",
                side.house, data.getInfantryBalanceVariant(side.house));
    }
    startInfantryAudit(sides);
}

// Read-only census: native creation ledgers include men dying between samples;
// timer edges observe actual shots, including garrison fire, never merely orders.
struct InfantryAudit {
    struct Ledger { long long units = 0, value = 0, men = 0, menValue = 0; };
    struct Totals {
        Ledger before{}, initial{};
        Uint64 seen = 0, shots = 0, moving = 0, moveRaw = 0, contacts = 0, contactFired = 0, rangeShots = 0, rangeContacts = 0;
        Uint64 shotDeaths = 0, splashDeaths = 0, crushedDeaths = 0;
    };
    struct Known {
        Sint32 primary = 0, secondary = 0;
        FixPoint x = 0, y = 0;
        Uint32 target = NONE_ID, cycle = 0;
        bool moving = false, contact = false;
    };
    inline static InfantryAudit* current = nullptr;
    std::array<Totals, NUM_HOUSES> totals{};
    std::array<bool, NUM_HOUSES> entrant{};
    std::unordered_map<Uint32, Known> known;
    InfantryBalance::DeathObserver oldDeath = nullptr;
    bool enabled = false;

    static bool foot(int item) { return item == Unit_Soldier || item == Unit_Trooper; }
    static Ledger ledger(const Game& game, const House& house) {
        Ledger out;
        for(int item = 0; item < Num_ItemID; ++item) if(isUnit(item)) {
            const long long count = house.getNumBuiltItems(item), value = count * game.objectData.data[item][house.getHouseID()].price;
            out.units += count; out.value += value;
            if(foot(item)) { out.men += count; out.menValue += value; }
        }
        return out;
    }
    static void died(Uint32, int house, int item, InfantryBalance::DeathCause cause) {
        if(!current || house < 0 || house >= NUM_HOUSES || !current->entrant[house] || !foot(item)) return;
        auto& t = current->totals[house];
        if(cause == InfantryBalance::DeathCause::Shot) ++t.shotDeaths;
        else if(cause == InfantryBalance::DeathCause::Splash) ++t.splashDeaths;
        else ++t.crushedDeaths;
    }
    void start(const std::vector<FormationDuel::Side>& sides) {
        enabled = infantrySides(sides);
        if(!enabled) return;
        if(current) throw std::runtime_error("An infantry observer is already active");
        for(const auto& side : sides) entrant[side.house] = true;
        current = this;
        oldDeath = InfantryBalance::deathObserver;
        InfantryBalance::deathObserver = died;
    }
    void begin(Game& game, const std::vector<FormationDuel::Side>& sides) {
        if(!enabled) return;
        for(const auto& side : sides) {
            const House* house = game.getHouse(side.house);
            if(!house || game.objectData.getInfantryBalanceVariant(side.house) != side.label.back() - '0')
                throw std::runtime_error("Infantry arm did not reach its real initialized house");
            totals[side.house].before = ledger(game, *house);
        }
        for(const auto* unit : unitList) {
            const int h = unit->getOwner() ? unit->getOwner()->getHouseID() : -1;
            if(h < 0 || h >= NUM_HOUSES || !entrant[h] || unit->getHealth() <= 0) continue;
            auto& initial = totals[h].initial;
            ++initial.units; initial.value += game.objectData.data[unit->getItemID()][h].price;
            if(foot(unit->getItemID())) {
                ++initial.men; initial.menValue += game.objectData.data[unit->getItemID()][h].price;
            }
        }
        const auto& init = game.getGameInitSettings();
        GameStateDigest::Hasher mapHash;
        for(const unsigned char byte : init.getFiledata()) mapHash.mixUint8(byte);
        const auto content = ModManager::instance().getEffectiveChecksums();
        SDL_Log("INFANTRY_BALANCE_SETUP: config_hash=%s options_hash=%s map_hash=%016llx content_hash=%s "
                "data_hash=%s garrison=%d all_units=%d observing=%d seed=%u cycle=%u "
                "dev_switches=EconomyFirst,RepairReturnCheck,SquadOrders,InfantryLanes,InfantryInMix,GarrisonHold,AirliftColonists",
                getQuantBotConfig().getConfigHash().c_str(), init.getGameOptions().getHash().c_str(),
                static_cast<unsigned long long>(mapHash.value()), content.combined.c_str(),
                game.objectData.getEffectiveHash().c_str(), int(init.getGameOptions().garrisoningAndCapturing),
                int(init.getGameOptions().allUnitsForAllHouses), int(game.isObserving()), init.getRandomSeed(), game.getGameCycleCount());
        for(const auto& side : sides) {
            int index = 0;
            for(const int item : {Unit_Soldier, Unit_Trooper}) {
                const auto& row = game.objectData.data[item][side.house];
                const auto& base = infantryReference[side.house][index++];
                SDL_Log("INFANTRY_BALANCE_DATA: house=%d item=%d name=%s variant=%d price=%d view=%d speed_raw=%lld range=%d "
                        "base_price=%d base_view=%d base_speed_raw=%lld base_range=%d data_hash=%s",
                        side.house, item, item == Unit_Soldier ? "soldier" : "trooper",
                        game.objectData.getInfantryBalanceVariant(side.house), row.price, row.viewrange,
                        static_cast<long long>(row.maxspeed.getRawValue()), row.weaponrange, base.price, base.view,
                        static_cast<long long>(base.speed.getRawValue()), base.range, game.objectData.getEffectiveHash().c_str());
            }
        }
        observe(game);
    }
    ~InfantryAudit() {
        if(!enabled) return;
        InfantryBalance::deathObserver = oldDeath;
        current = nullptr;
    }
    void observe(Game& game) {
        if(!enabled) return;
        const Uint32 cycle = game.getGameCycleCount();
        for(const auto* unit : unitList) {
            const int h = unit->getOwner() ? unit->getOwner()->getHouseID() : -1;
            if(h < 0 || h >= NUM_HOUSES || !entrant[h] || !foot(unit->getItemID()) || unit->getHealth() <= 0) continue;
            auto [where, fresh] = known.try_emplace(unit->getObjectID());
            auto& previous = where->second;
            if(!fresh && previous.cycle == cycle) continue;
            auto& t = totals[h];
            if(fresh) ++t.seen;
            const auto& base = infantryReference[unit->getProductionHouseID()][unit->getItemID() == Unit_Soldier ? 0 : 1];
            const auto* target = game.getObjectManager().getObject(unit->target.getObjectID());
            const bool hostileTarget = target && target->getHealth() > 0 && target->getOwner()
                && target->getOwner()->getTeamID() != unit->getOwner()->getTeamID();
            const auto distance = hostileTarget
                ? blockDistance(unit->getLocation(), target->getClosestPoint(unit->getLocation())) : FixPoint(0);
            if(fresh || previous.target != unit->target.getObjectID()) previous.contact = false;
            if(hostileTarget && (fresh || previous.target != target->getObjectID())
                && unit->getViewRange() > base.view && distance > base.view && distance <= unit->getViewRange()) {
                ++t.contacts; previous.contact = true;
            }
            if(hostileTarget && unit->isActive() && unit->getItemID() == Unit_Soldier
                && game.objectData.data[Unit_Soldier][unit->getProductionHouseID()].weaponrange > base.range
                && distance > base.range && distance <= unit->getWeaponRange()) ++t.rangeContacts;
            const int shots = fresh ? 0 : int(unit->primaryWeaponTimer > previous.primary)
                                       + int(unit->secondaryWeaponTimer > previous.secondary);
            t.shots += shots;
            if(shots && previous.contact) { ++t.contactFired; previous.contact = false; }
            if(shots && unit->isActive() && unit->getItemID() == Unit_Soldier
                && game.objectData.data[Unit_Soldier][unit->getProductionHouseID()].weaponrange > base.range
                && unit->targetDistance > base.range) t.rangeShots += shots;
            if(!fresh && previous.moving && unit->isMoving() && unit->isActive()) {
                const auto dx = std::llabs(static_cast<long long>((unit->getRealX() - previous.x).getRawValue()));
                const auto dy = std::llabs(static_cast<long long>((unit->getRealY() - previous.y).getRawValue()));
                // Exclude carryall/placement jumps, retain real sub-tile travel.
                if(dx + dy > 0 && dx + dy <= FixPoint(TILESIZE).getRawValue()) {
                    ++t.moving; t.moveRaw += dx + dy;
                }
            }
            previous.primary = unit->primaryWeaponTimer; previous.secondary = unit->secondaryWeaponTimer;
            previous.x = unit->getRealX(); previous.y = unit->getRealY(); previous.target = unit->target.getObjectID();
            previous.moving = unit->isActive() && unit->isMoving(); previous.cycle = cycle;
        }
        for(auto it = known.begin(); it != known.end(); )
            if(it->second.cycle != cycle) it = known.erase(it); else ++it;
    }
    void report(Game& game) {
        if(!enabled) return;
        observe(game); // The terminal cycle may bypass VanillaMatch::tick.
        for(int h = 0; h < NUM_HOUSES; ++h) if(entrant[h]) {
            const House& house = *game.getHouse(h);
            const auto now = ledger(game, house);
            const auto& t = totals[h];
            Uint64 hits = 0, kills = 0;
            long long damage = 0;
            for(const int item : {Unit_Soldier, Unit_Trooper}) {
                hits += house.combatRewards[item].hits; kills += house.combatRewards[item].kills;
                damage += house.combatRewards[item].damageMilli / 1000;
            }
            SDL_Log("INFANTRY_BALANCE_HOUSE: house=%d variant=%d infantry_initial=%lld infantry_created=%lld "
                    "infantry_lost=%d infantry_value=%lld units_created=%lld unit_value=%lld observed_men=%llu shots=%llu hits=%llu "
                    "damage_value=%lld kills=%llu moving_cycles=%llu move_raw=%llu short_view_contacts=%llu "
                    "short_view_fired=%llu extended_range_shots=%llu extended_range_contacts=%llu "
                    "shot_deaths=%llu splash_deaths=%llu crushed_deaths=%llu cycle=%u",
                    h, game.objectData.getInfantryBalanceVariant(h), t.initial.men, t.initial.men + now.men - t.before.men,
                    house.getNumLostItems(Unit_Soldier) + house.getNumLostItems(Unit_Trooper),
                    t.initial.menValue + now.menValue - t.before.menValue,
                    t.initial.units + now.units - t.before.units, t.initial.value + now.value - t.before.value,
                    static_cast<unsigned long long>(t.seen), static_cast<unsigned long long>(t.shots),
                    static_cast<unsigned long long>(hits), damage, static_cast<unsigned long long>(kills),
                    static_cast<unsigned long long>(t.moving), static_cast<unsigned long long>(t.moveRaw),
                    static_cast<unsigned long long>(t.contacts), static_cast<unsigned long long>(t.contactFired),
                    static_cast<unsigned long long>(t.rangeShots), static_cast<unsigned long long>(t.rangeContacts),
                    static_cast<unsigned long long>(t.shotDeaths), static_cast<unsigned long long>(t.splashDeaths),
                    static_cast<unsigned long long>(t.crushedDeaths), game.getGameCycleCount());
        }
    }
};

// One match per process: callback storage outlives Game and its path-worker shutdown.
inline InfantryAudit& infantryAudit() { static InfantryAudit audit; return audit; }
void startInfantryAudit(const std::vector<FormationDuel::Side>& sides) { infantryAudit().start(sides); }

/// The controller class of a side: the QuantBot of the enemy difficulty, or the AI Player of it.
inline std::string playerClass(const FormationDuel::Side& side, const std::string& difficulty) {
    if (side.aiPlayer)
        return difficulty == "hard" ? "AIPlayerHard" : difficulty == "medium" ? "AIPlayerMedium" : "AIPlayerEasy";
    return difficulty == "hard" ? "qBotHard" : difficulty == "medium" ? "qBotMedium"
        : difficulty == "brutal" ? "qBotBrutal" : "qBotEasy";
}

/// A generated free-for-all (vanilla-match.py --skirmish, docs/formations.md "Free-for-all: the
/// army deploys"): a multiplayer Random Skirmish map of \a mapSize from \a mapSeed with one start
/// per side, each a Fortress with the 20,000-credit army and, in the DuneCity mod, the 40,000
/// city, Sand/Rock/Mountain 65/30/5 and Spice Medium, not mirrored - Stefan's 4P DuneCity FFA
/// ([Random Skirmish] Base 5, Army 5, City 4). Every side its own team; the engine assigns the
/// starts from the match seed as in any custom game.
inline GameInitSettings makeSkirmishInit(int mapSize, Uint32 mapSeed, const std::vector<FormationDuel::Side>& sides,
                                         const std::string& difficulty, const std::string& mod,
                                         const SettingsClass::GameOptionsClass& options) {
    using namespace SkirmishGenerator;
    const bool genome = std::getenv("BALANCE_GENOME_PHASE_DIR") != nullptr;
    const bool city = genome ? RandomSkirmish::modeForMod(mod) == Mode::DuneCity : mod == "dunecity";
    Params params;
    params.multiplayer = true;
    params.starts = static_cast<int>(sides.size());
    params.mapSize = mapSize;
    params.seed = mapSeed;
    params.symmetric = false;
    params.sandPercent = 65; params.rockPercent = 30; params.mountainPercent = 5;
    params.spice = Spice::Medium;
    params.mode = city ? Mode::DuneCity : Mode::Vanilla;
    params.mod = mod;
    params.techLevel = 9;
    params.startSide = SkirmishGenerator::Side{"", BaseSize::Fortress, 5, city ? 4 : 0};
    // Test-only start overrides (vanilla-match.py --env): BALANCE_SKIRMISH_BASE 0-5 (None = an MCV,
    // Outpost = a Construction Yard ... Fortress), BALANCE_SKIRMISH_ARMY 0-6, BALANCE_SKIRMISH_CITY 0-5.
    // Unset, the start is Stefan's Fortress with a 20,000-credit army and a 40,000 city.
    auto startLevel = [](const char* name, int low, int high, int fallback) {
        const char* text = std::getenv(name);
        if (!text) return fallback;
        const int value = std::atoi(text);
        if (value < low || value > high) throw std::runtime_error(std::string("Invalid ") + name);
        return value;
    };
    params.startSide.base = static_cast<BaseSize>(startLevel("BALANCE_SKIRMISH_BASE", 0, 5, int(BaseSize::Fortress)));
    params.startSide.army = startLevel("BALANCE_SKIRMISH_ARMY", 0, 6, params.startSide.army);
    params.startSide.city = startLevel("BALANCE_SKIRMISH_CITY", 0, city ? 5 : 0, params.startSide.city);
    if (genome) {
        const INIFile inputs(std::string(std::getenv("BALANCE_GENOME_PHASE_DIR")) + "/schedule.ini");
        const int base = inputs.getIntValue("Map", "base", 5);
        params.startSide.army = inputs.getIntValue("Map", "army", 5);
        params.startSide.city = inputs.getIntValue("Map", "city", city ? 4 : 0);
        params.techLevel = inputs.getIntValue("Map", "tech", 9);
        const int spice = inputs.getIntValue("Map", "spice", 2);
        if (spice < 0 || spice > 4) throw std::runtime_error("Invalid genome spice level");
        params.spice = static_cast<Spice>(spice);
        params.researchLab = options.researchLab;
        if (base < 0 || base > 5 || params.startSide.army < 0 || params.startSide.army > 6
            || params.startSide.city < 0 || params.startSide.city > 5
            || params.techLevel < 1 || params.techLevel > 9 || (!city && params.startSide.city))
            throw std::runtime_error("Invalid genome skirmish settings");
        params.startSide.base = static_cast<BaseSize>(base);
    }
    const Result result = generate(params, RandomSkirmish::loadCatalogue(params.mode));
    if (genome) {
        int skipped = 0;
        for (const auto& house : result.houses) skipped += house.skipped;
        SDL_Log("GENOME_MAP: mod=%s size=%d seed=%u map_seed=%u attempts=%d skipped=%d starts=%d",
            mod.c_str(), mapSize, mapSeed, result.mapSeed, result.attempts, skipped, params.starts);
    }
    SDL_Log("VANILLA_MATCH_SKIRMISH: name=%s size=%d map_seed=%u attempts=%d starts=%d mode=%s",
            result.name.c_str(), mapSize, result.mapSeed, result.attempts, params.starts, city ? "dunecity" : "vanilla");
    GameInitSettings init(result.name, result.ini, false, options);
    for (size_t i = 0; i < sides.size(); ++i) {
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(sides[i].house), static_cast<int>(i) + 1);
        info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(sides[i].house)), playerClass(sides[i], difficulty)});
        init.addHouseInfo(info);
    }
    return init;
}

/// Record each defeated playing house once, including a death on the game's final cycle.
inline void recordEliminations(Game& game, State& state) {
    const Uint32 now = game.getGameCycleCount();

    for (const auto& side : state.sides) {
        const House* house = game.getHouse(side.house);
        // An absent house is unknown, not an observed elimination. Natives are never entrants.
        if (!house || house->isNatives() || state.eliminated.count(side.house) || house->isAlive()) continue;
        state.eliminated[side.house] = now;
        SDL_Log("VANILLA_MATCH_ELIMINATED: house=%d label=%s cycle=%u end_s=%.1f", side.house, side.label.c_str(), now,
                FormationWaveMeasure::seconds(now));
        // Every building the house lost, to set beside the ones city airplanes destroyed
        // (CITY_PLANE_KILL, CITY_PLANE_CRASH_KILL): was a plane the main cause?
        int structuresLost = 0;
        for (int item = Structure_FirstID; item <= Structure_LastID; ++item) structuresLost += house->getNumLostItems(item);
        SDL_Log("CITY_HOUSE_OUT: house=%d structures_lost=%d cycle=%u", side.house, structuresLost, now);
    }
}

// Supplemental native stocks/ledgers, not detectors. These fields are also used
// by the canonical baseline scorecard; the ordinary no-genome match is unchanged.
inline void genomeSample(Game& game) {
    const Uint32 cycle = game.getGameCycleCount();
    std::array<std::array<int, ItemID_LastID + 1>, NUM_HOUSES> actual{};
    for (const auto* unit : unitList)
        if (unit->getOwner() && unit->getHealth() > 0)
            ++actual[unit->getOwner()->getHouseID()][unit->getItemID()];
    for (const House* house : EliminationMatch::playingHouses(game)) {
        const int h = house->getHouseID();
        SDL_Log("GENOME_STOCK: minute=%u cycle=%u house=%d refineries=%d zone_residential=%d zone_industrial=%d "
                "zone_commercial=%d tech_level=%d light=%d light_built=%d palace=%d palace_built=%d",
            cycle / MILLI2CYCLES(60000), cycle, h, house->getNumItems(Structure_Refinery),
            house->getNumItems(Structure_ZoneResidential), house->getNumItems(Structure_ZoneIndustrial),
            house->getNumItems(Structure_ZoneCommercial), house->getTechLevel(),
            house->getNumItems(Structure_LightFactory), house->getNumBuiltItems(Structure_LightFactory),
            house->getNumItems(Structure_Palace), house->getNumBuiltItems(Structure_Palace));
        for (int item = Unit_FirstID; item <= Unit_LastID; ++item)
            if (isUnit(item))
                SDL_Log("GENOME_UNIT: minute=%u cycle=%u house=%d item=%d built=%d lost=%d actual=%d live_value=%lld",
                    cycle / MILLI2CYCLES(60000), cycle, h, item, house->getNumBuiltItems(item),
                    house->getNumLostItems(item), actual[h][item],
                    static_cast<long long>(actual[h][item]) * game.objectData.data[item][h].price);
    }
}

/// Once per cycle: per-minute samples and newly eliminated houses. True once one house is left.
inline bool tick(Game& game, State& state, InfantryAudit& infantry) {
    const Uint32 now = game.getGameCycleCount();
    infantry.observe(game);
    EliminationMatch::crushCount.observe();
    if (state.genome.enabled) {
        FormationDuel::applyGenomePhase(game, state.genome);
        DuneCityAudit::observe(game);
    }
    if (now % MILLI2CYCLES(60000) == 0) {
        EliminationMatch::sample(game);
        if (state.genome.enabled) genomeSample(game);
    }
    recordEliminations(game, state);
    return FormationDuel::decided(game, state.sides);
}

/// BALANCE_EXTRA_CREDITS ("house:credits,..." or "all:credits"; tests only): a rich start, credits added
/// to the named houses' starting credits before the first cycle (Stefan, 2026-11-26: "if an ai has a lot
/// of money planes win games"; the city plane rules measured where plane spam matters).
inline void addExtraCredits(Game& game) {
    const char* text = std::getenv("BALANCE_EXTRA_CREDITS");
    if (!text) return;
    std::stringstream list(text);
    std::string item;
    while (std::getline(list, item, ',')) {
        const auto colon = item.find(':');
        if (colon == std::string::npos) throw std::runtime_error("BALANCE_EXTRA_CREDITS wants house:credits");
        const std::string who = item.substr(0, colon);
        const int credits = std::stoi(item.substr(colon + 1));
        for (int h = 0; h < NUM_HOUSES; ++h) {
            House* house = game.getHouse(h);
            if (!house || house->isNatives() || (who != "all" && std::stoi(who) != h)) continue;
            house->startingCredits += credits;
            SDL_Log("VANILLA_MATCH_EXTRA_CREDITS: house=%d credits=%d", h, credits);
        }
    }
}

inline void run(Game& game, Uint32 end, const std::vector<FormationDuel::Side>& sides) {
    addExtraCredits(game);
    State state{sides, {}, {}};
    InfantryAudit& infantry = infantryAudit();
    infantry.begin(game, sides);
    FormationDuel::applyShapes(game, sides);
    state.genome = FormationDuel::loadGenomePhases(game, sides);
    if (state.genome.enabled) {
        const std::string directory(std::getenv("BALANCE_GENOME_PHASE_DIR"));
        const INIFile inputs(directory + "/schedule.ini");
        if (inputs.getBoolValue("Map", "deploy_mcvs", false)) {
            std::vector<MCV*> mcvs;
            for (auto* unit : unitList)
                if (auto* mcv = dynamic_cast<MCV*>(unit)) mcvs.push_back(mcv);
            for (auto* mcv : mcvs)
                if (!mcv->doDeploy()) throw std::runtime_error("Genome Construction Yard start cannot deploy");
        }
        const auto& init = game.getGameInitSettings();
        const auto checksums = ModManager::instance().getEffectiveChecksums();
        GameStateDigest::Hasher mapHash;
        for (const unsigned char byte : init.getFiledata()) mapHash.mixUint8(byte);
        SDL_Log("GENOME_SETUP: config_hash=%s options_hash=%s map_hash=%016llx content_hash=%s "
                "object_data_hash=%s city_sim=%d observing=%d",
            getQuantBotConfig().getConfigHash().c_str(), init.getGameOptions().getHash().c_str(),
            static_cast<unsigned long long>(mapHash.value()), checksums.combined.c_str(),
            checksums.objectData.c_str(), int(game.isCitySimEnabled()), int(game.isObserving()));
        std::ofstream(directory + "/map.ini", std::ios::binary) << init.getFiledata();
        INIFile options(true, "Complete effective genome-match options");
        writeGameOptionsToConfig(options, "Game Options", init.getGameOptions());
        if (!options.saveChangesTo(directory + "/effective-options.ini"))
            throw std::runtime_error("Cannot retain genome game options");
        FormationDuel::applyGenomePhase(game, state.genome);
    }
    FormationWaveMeasure::run(game, end, [&]() {
        ProbeDigest::periodic(game);
        return tick(game, state, infantry);
    });
    // House::lose may set game.finished in updateGameState. The wave loop then exits before
    // invoking tick again. Record the final defeat in raw elimination/placement rows too;
    // placings() already repairs this omission when producing the standard report.
    recordEliminations(game, state);
    EliminationMatch::sample(game, true);
    if (state.genome.enabled) genomeSample(game);
    infantry.report(game);
    for (int h = 0; h < NUM_HOUSES; ++h) if (const House* house = game.getHouse(h)) house->logUnitEconomy("match_end");
    FormationDuel::report(game, sides);
}

} // namespace VanillaMatch
