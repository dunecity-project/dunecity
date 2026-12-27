// SPDX-License-Identifier: GPL-2.0-or-later
#include <misc/StartLink.h>

#include <FileClasses/TextManager.h>
#include <Menu/CrossplayMenu.h>
#include <Menu/HouseChoiceMenu.h>
#include <Menu/PlaySetup.h>
#include <Menu/SinglePlayerMenu.h>
#include <globals.h>
#include <misc/RazorMissionsCampaign.h>
#include <misc/string_util.h>
#include <mod/ModManager.h>

#include <algorithm>
#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten/em_js.h>

EM_JS(void, dunecityReadStartParameter, (const char* name, char* out, int maxLength), {
    var value = '';
    try {
        value = new URLSearchParams(location.search).get(UTF8ToString(name)) || '';
    } catch (error) {
        value = '';
    }
    if (!/^[A-Za-z0-9_-]{1,32}$/.test(value)) {
        value = '';
    }
    stringToUTF8(value, out, maxLength);
});
#endif

namespace StartLink {

namespace {

void openSegaCampaigns(const char* mod) {
    const auto& sets = RazorMissionsCampaign::kSets;
    const auto set = std::find_if(sets.begin(), sets.end(), [&](const auto& s) { return std::string(s.mod) == mod; });
    if(set != sets.end()) HouseChoiceMenu::setRazorSet(static_cast<int>(set - sets.begin()));
    SinglePlayerMenu::playSegaCampaigns();
}

struct Destination {
    const char* name;
    void (*open)();
};

constexpr Destination kDestinations[] = {
    {"campaign", [] { SinglePlayerMenu::playCampaign(); }},
    {"dunecity", [] { SinglePlayerMenu::playDuneCityCampaign(); }},
    {"razor", [] { openSegaCampaigns("Razor"); }},
    {"fullversion", [] { openSegaCampaigns("FullVersion"); }},
    {"tournament", [] {
        // The mod counts as the player's own choice: a custom game starts from it, and the next one too.
        if(ModManager::instance().modExists("TournamentEdition")) rememberCustomGameMod("TournamentEdition");
        playCustomGame(settings.general.customGameOnline);
    }},
    {"custom", [] { playCustomGame(settings.general.customGameOnline); }},
    {"online", [] { CrossplayMenu().showMenu(); }},
};

const Destination* destination = nullptr;
std::string language;

const Destination* find(const std::string& name) {
    const auto found = std::find_if(std::begin(kDestinations), std::end(kDestinations),
                                    [&](const Destination& d) { return strToLower(name) == d.name; });
    return found == std::end(kDestinations) ? nullptr : found;
}

} // namespace

bool readParameter(const std::string& parameter) {
    if(parameter.compare(0, 7, "--Open=") == 0) {
        destination = find(parameter.substr(7));
        return destination != nullptr;
    }
    if(parameter.compare(0, 11, "--Language=") == 0) {
        language = strToLower(parameter.substr(11));
        return !language.empty();
    }
    return false;
}

void readPageAddress() {
#ifdef __EMSCRIPTEN__
    char value[33] = {0};
    dunecityReadStartParameter("open", value, sizeof(value));
    destination = find(value);
    dunecityReadStartParameter("lang", value, sizeof(value));
    language = strToLower(value);
#endif
}

std::string firstLanguage() {
    const auto languages = TextManager::getAvailableLanguages();
    return std::any_of(languages.begin(), languages.end(), [](const auto& l) { return l.code == language; }) ? language : "";
}

void open() {
    if(const Destination* chosen = std::exchange(destination, nullptr)) chosen->open();
}

} // namespace StartLink
