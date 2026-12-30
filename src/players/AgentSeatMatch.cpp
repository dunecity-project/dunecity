#include <players/AgentSeatMatch.h>
#include <House.h>
#include <Menu/RandomSkirmishMenu.h>
#include <globals.h>
#include <mod/ModManager.h>
#include <players/PlayerFactory.h>
#include <units/MCV.h>

#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace AgentSeat::Match {

std::vector<Side> parseSides(const std::string& text) {
    std::vector<Side> sides;
    if (text.empty()) return sides;
    std::istringstream input(text);
    std::string entry;
    while (std::getline(input, entry, ',')) {
        const auto first = entry.find(':');
        const auto second = first == std::string::npos ? first : entry.find(':', first + 1);
        if (second == std::string::npos) throw std::runtime_error("Invalid scenario side: " + entry);
        Side side;
        side.house = std::stoi(entry.substr(0, first));
        side.team = std::stoi(entry.substr(first + 1, second - first - 1));
        side.playerClass = entry.substr(second + 1);
        if (side.house < 0 || side.house >= NUM_HOUSES || side.team < 1)
            throw std::runtime_error("Invalid scenario house or team: " + entry);
        if (!PlayerFactory::getByPlayerClass(side.playerClass))
            throw std::runtime_error("Unknown scenario player class: " + entry);
        for (const Side& other : sides)
            if (other.house == side.house) throw std::runtime_error("Two scenario sides share a house");
        sides.push_back(side);
    }
    std::set<int> teams;
    for (const Side& side : sides) teams.insert(side.team);
    if (teams.size() < 2) throw std::runtime_error("A scenario match needs at least two teams");
    return sides;
}

Skirmish parseSkirmish(const std::string& text, int starts) {
    using namespace SkirmishGenerator;
    Skirmish out;
    Params& p = out.params;
    p.multiplayer = true;
    p.starts = starts;
    p.mod = ModManager::instance().getActiveModName();
    p.mode = RandomSkirmish::modeForMod(p.mod);
    p.startSide = SkirmishGenerator::Side{"", BaseSize::Medium, 0, 0};
    std::istringstream input(text);
    std::string entry;
    while (std::getline(input, entry, ',')) {
        const auto eq = entry.find('=');
        if (eq == std::string::npos) throw std::runtime_error("Invalid skirmish option: " + entry);
        const std::string key = entry.substr(0, eq), value = entry.substr(eq + 1);
        if (key == "base") {
            static const std::map<std::string, BaseSize> bases{
                {"none", BaseSize::None}, {"cy", BaseSize::None}, {"outpost", BaseSize::Outpost},
                {"small", BaseSize::Small}, {"medium", BaseSize::Medium}, {"large", BaseSize::Large},
                {"fortress", BaseSize::Fortress}};
            const auto found = bases.find(value);
            if (found == bases.end()) throw std::runtime_error("Unknown skirmish base: " + value);
            p.startSide.base = found->second;
            out.constructionYardOnly = value == "cy";
        } else if (key == "size") p.mapSize = std::stoi(value);
        else if (key == "army") p.startSide.army = std::stoi(value);
        else if (key == "city") p.startSide.city = std::stoi(value);
        else if (key == "seed") p.seed = static_cast<uint32_t>(std::stoul(value));
        else if (key == "tech") p.techLevel = std::stoi(value);
        else if (key == "sand") p.sandPercent = std::stoi(value);
        else if (key == "rock") p.rockPercent = std::stoi(value);
        else if (key == "mountain") p.mountainPercent = std::stoi(value);
        else if (key == "spice") p.spice = static_cast<Spice>(std::stoi(value));
        else if (key == "credits") p.credits = std::stoi(value);
        else if (key == "symmetric") p.symmetric = value == "1";
        else throw std::runtime_error("Unknown skirmish option: " + key);
    }
    const Params requested = p;
    p.clamp(getNumCustomGameHouses(), ModManager::instance().isTornieFamilyContentActive());
    if (p.starts != requested.starts || p.mapSize != requested.mapSize || p.credits != requested.credits
        || p.techLevel != requested.techLevel || p.startSide.army != requested.startSide.army
        || p.startSide.city != requested.startSide.city || p.sandPercent != requested.sandPercent
        || p.rockPercent != requested.rockPercent || p.mountainPercent != requested.mountainPercent)
        throw std::runtime_error("Skirmish options out of range: " + text);
    return out;
}

GameInitSettings makeSkirmishInit(const Skirmish& skirmish, const SettingsClass::GameOptionsClass& options) {
    using namespace SkirmishGenerator;
    const Result result = generate(skirmish.params, RandomSkirmish::loadCatalogue(skirmish.params.mode));
    int skipped = 0;
    for (const HouseSetup& house : result.houses) skipped += house.skipped;
    SDL_Log("SCENARIO_MAP: name=%s mod=%s city_mode=%d size=%d starts=%d seed=%u map_seed=%u attempts=%d skipped=%d "
            "army=%d/%d cy_only=%d",
            result.name.c_str(), skirmish.params.mod.c_str(), int(skirmish.params.mode == Mode::DuneCity),
            skirmish.params.mapSize, skirmish.params.starts, skirmish.params.seed, result.mapSeed, result.attempts, skipped,
            result.houses.empty() ? 0 : result.houses[0].armySpent, result.houses.empty() ? 0 : result.houses[0].armyBudget,
            int(skirmish.constructionYardOnly));
    return GameInitSettings(result.name, result.ini, false, options);
}

void deployMcvs(Game&) {
    std::vector<MCV*> mcvs;
    for (auto* unit : unitList)
        if (auto* mcv = dynamic_cast<MCV*>(unit)) mcvs.push_back(mcv);
    int deployed = 0;
    for (MCV* mcv : mcvs) {
        const int house = mcv->getOwner()->getHouseID();
        if (mcv->doDeploy()) ++deployed;
        else SDL_Log("SCENARIO_MCV_NOT_DEPLOYED: house=%d", house);
    }
    SDL_Log("SCENARIO_CY_START: mcvs=%zu deployed=%d", mcvs.size(), deployed);
}

} // namespace AgentSeat::Match
