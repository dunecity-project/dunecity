// SPDX-License-Identifier: GPL-2.0-or-later
#include <misc/ReworkedCampaign.h>
#include <misc/DuneCityCampaign.h>

#include <FileClasses/FileManager.h>
#include <FileClasses/FontManager.h>
#include <FileClasses/INIFile.h>
#include <globals.h>
#include <misc/FileSystem.h>
#include <misc/draw_util.h>
#include <cctype>
#include <iterator>
#include <stdexcept>

namespace ReworkedCampaign {

namespace {
bool watermarkVisible = false;

bool bundledMapExists(const std::string& name) {
    for(const auto& searchPath : FileManager::getSearchPath()) {
        std::string path = searchPath + "/" + kMapDirectory + "/" + name;
        if(getCaseInsensitiveFilename(path)) return true;
    }
    return false;
}
} // namespace

bool isAvailableForHouse(HOUSETYPE house) {
    return isCompleteSet(getHouseScenarioLetter(house), bundledMapExists);
}

void setWatermarkVisible(bool visible) { watermarkVisible = visible; }
bool isWatermarkVisible() { return watermarkVisible; }

void drawWatermark(int right, int y, bool fromBottom) {
    if(!pFontManager || !renderer) return;
    // A gold label on a dark plate: readable on the map, the planet and the menu art.
    const auto text = pFontManager->createTextureWithText(kWatermark, COLOR_RGB(236, 196, 96), 14);
    if(!text) return;
    SDL_SetTextureAlphaMod(text.get(), 230);
    int w = 0, h = 0;
    SDL_QueryTexture(text.get(), nullptr, nullptr, &w, &h);
    SDL_Rect plate { right - w - 16, fromBottom ? y - h - 6 : y, w + 16, h + 6 };
    renderFillRect(renderer, &plate, COLOR_RGBA(0, 0, 0, 150));
    renderDrawRect(renderer, &plate, COLOR_RGBA(236, 196, 96, 170));
    SDL_Rect dest { plate.x + 8, plate.y + 3, w, h };
    SDL_RenderCopy(renderer, text.get(), nullptr, &dest);
}

} // namespace ReworkedCampaign

namespace DuneCityCampaign {

namespace {
// Keep the original map IDs independent of the order on the campaign screen.
constexpr Mission original[] = {
    {"DCITY_M01.INI"}, {"DCITY_M02.INI"}, {"DCITY_M03.INI"}, {"DCITY_M04.INI"},
    {"DCITY_M05.INI"}, {"DCITY_M06.INI"}, {"DCITY_M07.INI"}, {"DCITY_M08.INI"},
    {"DCITY_M09.INI"}, {"DCITY_M10.INI"}, {"DCITY_M11.INI"}, {"DCITY_M12.INI"},
    {"DCITY_M13.INI"}, {"DCITY_M14.INI"}, {"DCITY_M15.INI"}, {"DCITY_M16.INI"}
};

// On these 384x384 maps the last enemies outlasted any lead, so matches never ended.
constexpr Setting bigCityMap[] = {
    {"Player2", "Credits", "12000"}, {"Player3", "Credits", "12000"}, {"Player4", "Credits", "12000"},
    {"EVENTS", "FirstEnemyAttack", "10"}, {}
};
constexpr Setting newBeginning[] = {
    {"BASIC", "WinFlags", "11"}, {"BASIC", "TimeOut", "120"}, {}
};

// Fix the weakest opening on each imported map, rather than rolling a lobby slot.
// For equal treasuries and forces, prefer less room to build around the yard or MCV.
// Enemies per mission: 1, 1, 2, 3, 3, 4, 5, 7, 7. They are rivals, except for two pairs in mission 6 and one pair in mission 9.
constexpr Mission duneCity[] = {
    original[0], {"DCITY_M17.INI"}, original[2], original[6],
    {"4P - 384x384 - BigCityMap.ini", N_("BigCityMap v2"),
     N_("Your northern yard has four missile turrets and no power. Get them online before the other three houses cross the dunes."), "player1",
     kCityMapDirectory, bigCityMap},
    original[8],
    {"Alkozeltser 4 Cities.ini", N_("Alkozeltser 4 Cities"),
     N_("You inherit the smallest treasury. Defend your northern yards and build up while the five richer houses fight each other."), "rebels", kCityMapDirectory},
    {"8P - 256x256 - Colonists.ini", N_("Colonists v2"),
     N_("Your western shelf has little room for a city. Claim a second site before the other seven colonies close the gap."), "neutral", kCityMapDirectory},
    {"4P - 384x384 - new beginning.ini", N_("New Beginning v3"),
     N_("Deploy your MCV on the eastern rim. Establish a tax base before you push inland. Two of the rival colonies have joined forces. After two hours the side with the largest city wins."),
     "player7", kCityMapDirectory, newBeginning}
};

// An equal or richer enemy wins these openings, so the campaign gives the player a head start.
constexpr Setting city[] = {
    {"Player2", "Credits", "40000"}, {"Player1", "Credits", "5000"}, {"EVENTS", "FirstEnemyAttack", "10"}, {}
};
constexpr Setting metropolis[] = {
    {"Player1", "Brain", "Team2"}, {"Player3", "Brain", "Team3"}, {"Player4", "Brain", "Team4"}, {}
};
constexpr Setting sihayaBasin[] = {
    {"Harkonnen", "Credits", "5000"}, {"EVENTS", "FirstEnemyAttack", "12"}, {}
};
constexpr Setting habbanyaNarrows[] = {
    {"Atreides", "Credits", "30000"}, {"Harkonnen", "Credits", "2000"}, {"Ordos", "Credits", "2000"},
    {"EVENTS", "FirstEnemyAttack", "30"}, {}
};

// Enemies per mission: 1, 1, 2, 3, 3, 3, 5, 6, 6. Their largest alliance grows: rivals to mission 5, then 2, 3, 3, 4.
constexpr Mission urban[] = {
    original[1],
    {"2P - 192x192 - City.ini", N_("City"),
     N_("You hold the southern city and the larger treasury. Keep the factories running and break the northern defences before the enemy can rebuild its funds."),
     "player2", kCityMapDirectory, city},
    original[3], original[5],
    {"4P - 192x192 - Metropolis.ini", N_("Metropolis"),
     N_("The spice is gone. You hold the northeastern district, the largest of four, and the other three are at war with each other. Cut power to the enemy turret belts and open a road into their cities."),
     "player2", kCityMapDirectory, metropolis},
    original[7], original[11], original[13], original[15]
};

constexpr Setting fourCorners[] = {
    {"Player2", "Credits", "10000"}, {"Player3", "Credits", "10000"}, {"Player4", "Credits", "10000"},
    {"EVENTS", "FirstEnemyAttack", "10"}, {}
};

// Enemies per mission: 1, 1, 2, 3, 3, 4, 5, 6, 7. Their largest alliance grows: rivals to mission 5, then 3, 3, 4, 6.
constexpr Mission sprawl[] = {
    {"2P - 128x128 - Sihaya Basin.ini", N_("Sihaya Basin"),
     N_("Your shelf is full. Send your two MCVs to the islands of open rock and build a second town to challenge the Harkonnen."),
     nullptr, kCityMapDirectory, sihayaBasin},
    {"2P - 256x256 - Twin Cities.ini", N_("Twin Cities"),
     N_("Two cities stand at opposite ends of the desert. Expand beyond your walls and take the far corner."), "player1", kCityMapDirectory},
    {"3P - 128x128 - Habbanya Narrows.ini", N_("Habbanya Narrows"),
     N_("Unpack your convoy at the Narrows and spend your treasury on a yard and defences. The Harkonnen and Ordos hold both approaches, but they are also at war with each other."),
     nullptr, kCityMapDirectory, habbanyaNarrows},
    {"4P - 128x128 - 4 corners.ini", N_("Four Corners"),
     N_("Your two yards control the northwest. Defend the inner yard while you expand into the centre against three rivals."), "player1",
     kCityMapDirectory, fourCorners},
    {"4P - 192x192 - BigCityLife.ini", N_("BigCityLife"),
     N_("Three rival cities lie beyond your southwestern district. Grow the tax base behind your turrets before sending armour across the desert."), "player2", kCityMapDirectory},
    original[9], original[10], original[12], original[14]
};
static_assert(std::size(duneCity) == 9 && std::size(urban) == 9 && std::size(sprawl) == 9);

int number(const std::string& filename) {
    return (filename[7] - '0') * 10 + filename[8] - '0';
}
} // namespace

const Campaign campaigns[] = {
    {'D', N_("DuneCity"), N_("Build a city from your first construction yard."), duneCity, std::size(duneCity)},
    {'U', N_("Urban Terror"), N_("Fight street by street through established cities."), urban, std::size(urban)},
    {'S', N_("City Sprawl"), N_("Expand across rock shelves and link distant towns."), sprawl, std::size(sprawl)}
};
const Campaign legacy{'M', "DuneCity", "", original, std::size(original)};

std::string Campaign::filename(int mission) const {
    if(mission < 1 || mission > count) throw std::invalid_argument("Invalid city campaign mission");
    std::string key = "DCITY_M00.INI";
    key[6] = code;
    key[7] = static_cast<char>('0' + mission / 10);
    key[8] = static_cast<char>('0' + mission % 10);
    return key;
}

const Campaign* find(const std::string& filename) {
    if(filename.size() != 13) return nullptr;
    const auto upper = [&](size_t i) { return std::toupper(static_cast<unsigned char>(filename[i])); };
    constexpr char pattern[] = "DCITY_M00.INI";
    for(size_t i = 0; i < filename.size(); ++i)
        if((i < 6 || i > 8) && upper(i) != pattern[i]) return nullptr;
    if(filename[7] < '0' || filename[7] > '9' || filename[8] < '0' || filename[8] > '9') return nullptr;
    const int mission = number(filename);
    if(mission == 0) return nullptr;
    if(upper(6) == legacy.code && mission <= legacy.count) return &legacy;
    for(const auto& campaign : campaigns)
        if(upper(6) == campaign.code && mission <= campaign.count) return &campaign;
    return nullptr;
}

const Mission* mapFor(const std::string& filename) {
    const auto* campaign = find(filename);
    return campaign ? &campaign->maps[number(filename) - 1] : nullptr;
}

void applySettings(const std::string& filename, INIFile& map) {
    const auto* mission = mapFor(filename);
    if(!mission || !mission->settings) return;
    for(const Setting* s = mission->settings; s->section; ++s) map.setStringValue(s->section, s->key, s->value);
}

bool Campaign::available() const {
    const auto paths = FileManager::getSearchPath();
    for(int i = 0; i < count; ++i) {
        bool found = false;
        for(const auto& searchPath : paths) {
            std::string path = searchPath + "/" + maps[i].directory + "/" + maps[i].file;
            if(getCaseInsensitiveFilename(path)) {
                found = true;
                break;
            }
        }
        if(!found) return false;
    }
    return true;
}

std::string missionName(const std::string& filename) {
    const auto* map = mapFor(filename);
    if(!map) return {};
    if(map->title) return map->title;
    try {
        auto file = pFileManager->openCampaignFile(filename);
        INIFile ini(file.get());
        return ini.getStringValue("BRIEFING", "Name", "");
    } catch(const std::exception&) {
        return {};
    }
}

} // namespace DuneCityCampaign
