/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <FileClasses/TextManager.h>
#include <mod/ModManager.h>

#include <sand.h>
#include <globals.h>

#include <misc/string_util.h>

#include <FileClasses/FileManager.h>
#include <FileClasses/POFile.h>

#include <misc/FileSystem.h>
#include <misc/exceptions.h>

#include <vector>
#include <utility>

#ifdef _
#undef _
#endif
#define _(msgid) getLocalized(msgid)

namespace {

/// The parts of a string that count as a letter when looking for whole words: ASCII letters and every UTF-8 byte.
bool isLetter(char c) {
    return isalpha(static_cast<unsigned char>(c)) || (static_cast<unsigned char>(c) & 0x80);
}

} // namespace

std::vector<TextManager::Language> TextManager::getAvailableLanguages() {
    std::vector<Language> languages;
    for(const std::string& localeDir : { getDuneLegacyDataDir() + "/locale", getDuneLegacyDataDir() + "/data/locale" }) {
        for(const std::string& filename : getFileNamesList(localeDir, "po", true, FileListOrder_Name_Asc)) {
            // <English name>.<code>.po
            const std::string base = filename.substr(0, filename.size() - 3);
            const size_t dot = base.rfind('.');
            if(dot == std::string::npos) continue;

            Language language;
            language.code = base.substr(dot + 1);
            language.filepath = localeDir + "/" + filename;
            auto rwops = sdl2::RWops_ptr{ SDL_RWFromFile(language.filepath.c_str(), "r") };
            const auto header = loadPOHeader(rwops.get(), filename);
            const auto name = header.find("X-Native-Name");
            const auto voices = header.find("X-Recorded-Voices");
            if(voices != header.end()) language.recordedVoices = voices->second;
            language.name = (name != header.end() && !name->second.empty()) ? name->second : base.substr(0, dot);
            languages.push_back(std::move(language));
        }
        if(!languages.empty()) break;
    }
    return languages;
}

TextManager::TextManager() {
    std::string filepath;
    for(const Language& language : getAvailableLanguages()) {
        if(language.code == settings.general.language) {
            filepath = language.filepath;
            break;
        } else if(language.code == "en") {
            filepath = language.filepath;
        }
    }

    SDL_Log("Loading localization from '%s'...", filepath.c_str());
    auto rwops = sdl2::RWops_ptr{ SDL_RWFromFile(filepath.c_str(), "r") };
    localizedString = loadPOFile(rwops.get(), filepath);
    languageProperties = parsePOHeader(localizedString[""]);
    localizedString.erase("");
    duneFileExtension = getLanguageProperty("X-Dune2-Files", "ENG");

    const std::string formsPrefix = "X-House-Forms-";
    for(const auto& [property, value] : languageProperties) {
        if(property.compare(0, formsPrefix.size(), formsPrefix) == 0 && !value.empty())
            houseForms[property.substr(formsPrefix.size())] = splitStringToStringVector(value, ",");
    }
}

std::string TextManager::getLanguageProperty(const std::string& name, const std::string& fallback) const {
    const auto found = languageProperties.find(name);
    return (found != languageProperties.end() && !found->second.empty()) ? found->second : fallback;
}

std::string TextManager::replaceHouseNames(const std::string& original, const std::array<std::string, 4>& houses) const {
    static const std::array<std::string, 4> sources = { "Harkonnen", "Atreides", "Ordos", "Sardaukar" };
    if(houseForms.empty()) {
        return campaign::replaceCampaignHouseNames(original, { getLocalized(houses[0]), getLocalized(houses[1]),
                                                             getLocalized(houses[2]), getLocalized(houses[3]) });
    }

    const auto formOf = [&](const std::string& house, size_t form) {
        const auto forms = houseForms.find(house);
        if(forms != houseForms.end() && form < forms->second.size()) return forms->second[form];
        return getLocalized(house);
    };

    std::string result;
    for(size_t i = 0; i < original.size();) {
        size_t bestLength = 0;
        std::string replacement;
        if(i == 0 || !isLetter(original[i-1])) {
            const auto tryForms = [&](const std::string& source, const std::string& house, const std::string& pattern) {
                const auto forms = houseForms.find(source);
                if(forms == houseForms.end()) return;
                for(size_t form = 0; form < forms->second.size(); ++form) {
                    const std::string& word = forms->second[form];
                    if(word.size() <= bestLength || original.compare(i, word.size(), word) != 0) continue;
                    if(i + word.size() < original.size() && isLetter(original[i + word.size()])) continue;
                    bestLength = word.size();
                    // "the Emperor" stays one person: the head (in this form) of the house (second form, genitive)
                    // Splitting an empty pattern gives one empty string, which would erase the first form.
                    const auto patterns = pattern.empty() ? std::vector<std::string>() : splitStringToStringVector(pattern, ",");
                    replacement = form < patterns.size()
                        ? replaceAll(patterns[form], { { "%s", formOf(house, 1) } })
                        : formOf(house, form);
                }
            };
            for(size_t role = 0; role < sources.size(); ++role) tryForms(sources[role], houses[role], "");
            if(houses[3] != "Sardaukar") tryForms("Emperor", houses[3], getLanguageProperty("X-House-Head-Forms"));
        }
        if(bestLength > 0) {
            result += replacement;
            i += bestLength;
        } else {
            result += original[i++];
        }
    }
    return result;
}

TextManager::~TextManager() = default;

void TextManager::loadData() {
    modLocalizedString.clear();
    const auto& mods = ModManager::instance();
    const std::string content = mods.getContentBase(mods.getActiveModName());
    if(!content.empty()) {
        const std::string path = mods.getModPath(content) + "/data/Text." + settings.general.language + ".po";
        auto file = sdl2::RWops_ptr{ SDL_RWFromFile(path.c_str(), "r") };
        if(file) {
            modLocalizedString = loadPOFile(file.get(), path);
            modLocalizedString.erase("");
        }
    }
    campaignTextPlans.clear();
    if(ModManager::instance().isTornieFamilyContentActive()) {
        INIFile ini(pFileManager->openCampaignFile("CampaignPlan.ini").get());
        for(const int house : ModManager::instance().getPlayableHouses()) {
            const auto name = getHouseNameByNumber(static_cast<HOUSETYPE>(house));
            if(auto plan = campaign::readCampaignPlan(ini, name))
                campaignTextPlans.emplace(house, std::move(*plan));
        }
    }
    origDuneText.clear();
    for(auto& mentatString : mentatStrings) {
        mentatString.reset();
    }

    addOrigDuneText("TEXTH." + getDuneFileExtension(), true);
    addOrigDuneText("TEXTA." + getDuneFileExtension(), true);
    addOrigDuneText("TEXTO." + getDuneFileExtension(), true);
    addOrigDuneText("DUNE." + getDuneFileExtension());
    addOrigDuneText("MESSAGE." + getDuneFileExtension());

    // load all mentat texts
    mentatStrings[HOUSE_HARKONNEN] = std::make_unique<MentatTextFile>(pFileManager->openFile("MENTATH." + getDuneFileExtension()).get());
    mentatStrings[HOUSE_ATREIDES] = std::make_unique<MentatTextFile>(pFileManager->openFile("MENTATA." + getDuneFileExtension()).get());
    mentatStrings[HOUSE_ORDOS] = std::make_unique<MentatTextFile>(pFileManager->openFile("MENTATO." + getDuneFileExtension()).get());
}

std::string TextManager::getMapText(const INIFile& ini, const std::string& section, const std::string& key) const {
    const std::string authored = ini.getStringValue(section + "." + settings.general.language, key, "");
    return authored.empty() ? getLocalized(ini.getStringValue(section, key, "")) : authored;
}

std::string TextManager::getBriefingText(unsigned int mission, unsigned int texttype, int house) const {
    if(mission == 0 && texttype == MISSION_DESCRIPTION) {
        const auto description = modLocalizedString.find("HouseDescription." + getHouseNameByNumber(static_cast<HOUSETYPE>(house)));
        if(description != modLocalizedString.end()) return description->second;
    }
    if(ModManager::instance().isTornieFamilyContentActive()) {
        const std::string houseName = getHouseNameByNumber(static_cast<HOUSETYPE>(house));
        const std::string& name = _(houseName);
        const auto entry = campaignTextPlans.find(house);
        if(mission > 0 && mission <= 9 && entry != campaignTextPlans.end()) {
            const auto& plan = entry->second;
            const auto quota = [&]() {
                return plan.openingQuota > 0 ? fmt::sprintf(_("Objective: %d credits."), plan.openingQuota) + " " : std::string();
            };
            if(mission == 1 && texttype == MISSION_DESCRIPTION) {
                const std::string introduction = fmt::sprintf(_("House %s."), name) + " ";
                if(plan.revision != 2) {
                    return introduction + _("Establish your spice economy and protect your harvesters.") + " " + quota()
                        + fmt::sprintf(_("First opponent: %s."), _(plan.opponents[0]));
                }
                const char letter = getHouseScenarioLetter(static_cast<HOUSETYPE>(house));
                return introduction
                    + (letter == 'R'
                        ? _("Your starport and small spice operation replace the initial construction yard. Buy an MCV from CHOAM to begin construction.")
                       : letter == 'W'
                        ? _("Scout with your loaned aircraft, use the Carryall for logistics and keep your aircraft clear of missiles.")
                        : _("Establish your spice economy and protect your harvesters."))
                    + " " + quota()
                    + fmt::sprintf(_("Main opponent: %s, supported by %s."), _(plan.stageOpponents[0][0]), _(plan.stageOpponents[0][1]))
                    + " " + _("Two small enemy bases and staggered reinforcements threaten your operation. You start with 1,500 credits; the quota counts refined spice.");
            }
            const auto filename = std::string("TEXT") + plan.templateLetter + "." + getDuneFileExtension();
            const auto source = origDuneText.find(filename);
            const unsigned offset = texttype == MISSION_WIN ? 1 : texttype == MISSION_LOSE ? 2
                : texttype == MISSION_ADVICE ? 3 : 0;
            const unsigned index = mission * 4 + offset;
            if(source != origDuneText.end() && index < source->second->getNumStrings()) {
                const bool harkonnen = plan.templateLetter == 'H', atreides = plan.templateLetter == 'A';
                const std::array<std::string, 4> names = {
                    harkonnen ? houseName : atreides ? plan.opponents[1] : plan.opponents[0],
                    harkonnen ? plan.opponents[0] : atreides ? houseName : plan.opponents[1],
                    harkonnen ? plan.opponents[1] : atreides ? plan.opponents[0] : houseName,
                    plan.opponents[2]
                };
                auto result = replaceHouseNames(_(source->second->getString(index)), names);
                if(plan.revision == 2 && texttype == MISSION_DESCRIPTION) {
                    const auto& enemies = plan.stageOpponents[mission - 1];
                    std::string roster = fmt::sprintf(_("Main opponent: %s. Persistent support: %s."), _(enemies[0]), _(enemies[1])) + " ";
                    for(int role = 2; role < 4; ++role) {
                        if(!enemies[role].empty())
                            roster += fmt::sprintf(_("Additional opponent: %s."), _(enemies[role])) + " ";
                    }
                    result.insert(0, roster);
                }
                return result;
            }
            // Some original archives omit the final advice entry; do not reuse a legacy faction's index.
            if(texttype == MISSION_WIN) return fmt::sprintf(_("%s has won this battle."), name);
            if(texttype == MISSION_LOSE) return fmt::sprintf(_("%s must rebuild its forces and try again."), name);
            return fmt::sprintf(_("%s: protect your harvesters and develop your base."), name);
        }
        if(house == HOUSE_CUSTOM || (house >= HOUSE_WILDSPADE && house < NUM_PLAYER_HOUSES)) {
            if(mission == 0) {
                const std::string& description = house == HOUSE_WILDSPADE
                    ? _("Wildspade takes to the skies to strike its opponents on Arrakis.")
                    : house == HOUSE_KLESHMERSH
                    ? _("Kleshmersh follows its own path on Arrakis through military strength and the spice trade.")
                    : house == HOUSE_THARPIQUE
                    ? _("Tharpique combines mobility and specialized technologies to conquer Arrakis.")
                    : _("Corruptique deploys a heavy arsenal to take control of the spice.");
                return fmt::sprintf(_("House %s"), name) + "\n" + description;
            }
            if(texttype == MISSION_WIN) return fmt::sprintf(_("%s has won this operation on Arrakis."), name);
            if(texttype == MISSION_LOSE) return fmt::sprintf(_("%s has lost this battle. Rebuild your forces and try again."), name);
            return fmt::sprintf(_("Command House %s."), name) + " "
                + _("Develop your base, protect your harvesters and complete the mission objectives.");
        }
    }
    switch(house) {
        case HOUSE_HARKONNEN: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("@TEXTH.ENG|0#Description of House Harkonnen");       break;
                        case 1: return _("@TEXTH.ENG|4#Description of Harkonnen mission 1");   break;
                        case 2: return _("@TEXTH.ENG|8#Description of Harkonnen mission 2");   break;
                        case 3: return _("@TEXTH.ENG|12#Description of Harkonnen mission 3");  break;
                        case 4: return _("@TEXTH.ENG|16#Description of Harkonnen mission 4");  break;
                        case 5: return _("@TEXTH.ENG|20#Description of Harkonnen mission 5");  break;
                        case 6: return _("@TEXTH.ENG|24#Description of Harkonnen mission 6");  break;
                        case 7: return _("@TEXTH.ENG|28#Description of Harkonnen mission 7");  break;
                        case 8: return _("@TEXTH.ENG|32#Description of Harkonnen mission 8");  break;
                        case 9: return _("@TEXTH.ENG|36#Description of Harkonnen mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                case MISSION_WIN: {
                    switch(mission) {
                        case 1: return _("@TEXTH.ENG|5#Winning text of Harkonnen mission 1");   break;
                        case 2: return _("@TEXTH.ENG|9#Winning text of Harkonnen mission 2");   break;
                        case 3: return _("@TEXTH.ENG|13#Winning text of Harkonnen mission 3");  break;
                        case 4: return _("@TEXTH.ENG|17#Winning text of Harkonnen mission 4");  break;
                        case 5: return _("@TEXTH.ENG|21#Winning text of Harkonnen mission 5");  break;
                        case 6: return _("@TEXTH.ENG|25#Winning text of Harkonnen mission 6");  break;
                        case 7: return _("@TEXTH.ENG|29#Winning text of Harkonnen mission 7");  break;
                        case 8: return _("@TEXTH.ENG|33#Winning text of Harkonnen mission 8");  break;
                        case 9: return _("@TEXTH.ENG|37#Winning text of Harkonnen mission 9");  break;
                        default: return "";                                                     break;
                    }
                } break;

                case MISSION_LOSE: {
                    switch(mission) {
                        case 1: return _("@TEXTH.ENG|6#Losing text of Harkonnen mission 1");   break;
                        case 2: return _("@TEXTH.ENG|10#Losing text of Harkonnen mission 2");  break;
                        case 3: return _("@TEXTH.ENG|14#Losing text of Harkonnen mission 3");  break;
                        case 4: return _("@TEXTH.ENG|18#Losing text of Harkonnen mission 4");  break;
                        case 5: return _("@TEXTH.ENG|22#Losing text of Harkonnen mission 5");  break;
                        case 6: return _("@TEXTH.ENG|26#Losing text of Harkonnen mission 6");  break;
                        case 7: return _("@TEXTH.ENG|30#Losing text of Harkonnen mission 7");  break;
                        case 8: return _("@TEXTH.ENG|34#Losing text of Harkonnen mission 8");  break;
                        case 9: return _("@TEXTH.ENG|38#Losing text of Harkonnen mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                case MISSION_ADVICE: {
                    switch(mission) {
                        case 1: return _("@TEXTH.ENG|7#Advice text for Harkonnen mission 1");   break;
                        case 2: return _("@TEXTH.ENG|11#Advice text for Harkonnen mission 2");  break;
                        case 3: return _("@TEXTH.ENG|15#Advice text for Harkonnen mission 3");  break;
                        case 4: return _("@TEXTH.ENG|19#Advice text for Harkonnen mission 4");  break;
                        case 5: return _("@TEXTH.ENG|23#Advice text for Harkonnen mission 5");  break;
                        case 6: return _("@TEXTH.ENG|27#Advice text for Harkonnen mission 6");  break;
                        case 7: return _("@TEXTH.ENG|31#Advice text for Harkonnen mission 7");  break;
                        case 8: return _("@TEXTH.ENG|35#Advice text for Harkonnen mission 8");  break;
                        case 9: return _("@TEXTH.ENG|39#Advice text for Harkonnen mission 9");  break;
                        default: return "";                                                     break;
                    }
                } break;

                default: {
                    return "";
                } break;
            }
        } break;

        case HOUSE_ATREIDES: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("@TEXTA.ENG|0#Description of House Atreides");       break;
                        case 1: return _("@TEXTA.ENG|4#Description of Atreides mission 1");   break;
                        case 2: return _("@TEXTA.ENG|8#Description of Atreides mission 2");   break;
                        case 3: return _("@TEXTA.ENG|12#Description of Atreides mission 3");  break;
                        case 4: return _("@TEXTA.ENG|16#Description of Atreides mission 4");  break;
                        case 5: return _("@TEXTA.ENG|20#Description of Atreides mission 5");  break;
                        case 6: return _("@TEXTA.ENG|24#Description of Atreides mission 6");  break;
                        case 7: return _("@TEXTA.ENG|28#Description of Atreides mission 7");  break;
                        case 8: return _("@TEXTA.ENG|32#Description of Atreides mission 8");  break;
                        case 9: return _("@TEXTA.ENG|36#Description of Atreides mission 9");  break;
                        default: return "";                                                   break;
                    }
                } break;

                case MISSION_WIN: {
                    switch(mission) {
                        case 1: return _("@TEXTA.ENG|5#Winning text of Atreides mission 1");   break;
                        case 2: return _("@TEXTA.ENG|9#Winning text of Atreides mission 2");   break;
                        case 3: return _("@TEXTA.ENG|13#Winning text of Atreides mission 3");  break;
                        case 4: return _("@TEXTA.ENG|17#Winning text of Atreides mission 4");  break;
                        case 5: return _("@TEXTA.ENG|21#Winning text of Atreides mission 5");  break;
                        case 6: return _("@TEXTA.ENG|25#Winning text of Atreides mission 6");  break;
                        case 7: return _("@TEXTA.ENG|29#Winning text of Atreides mission 7");  break;
                        case 8: return _("@TEXTA.ENG|33#Winning text of Atreides mission 8");  break;
                        case 9: return _("@TEXTA.ENG|37#Winning text of Atreides mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                case MISSION_LOSE: {
                    switch(mission) {
                        case 1: return _("@TEXTA.ENG|6#Losing text of Atreides mission 1");   break;
                        case 2: return _("@TEXTA.ENG|10#Losing text of Atreides mission 2");  break;
                        case 3: return _("@TEXTA.ENG|14#Losing text of Atreides mission 3");  break;
                        case 4: return _("@TEXTA.ENG|18#Losing text of Atreides mission 4");  break;
                        case 5: return _("@TEXTA.ENG|22#Losing text of Atreides mission 5");  break;
                        case 6: return _("@TEXTA.ENG|26#Losing text of Atreides mission 6");  break;
                        case 7: return _("@TEXTA.ENG|30#Losing text of Atreides mission 7");  break;
                        case 8: return _("@TEXTA.ENG|34#Losing text of Atreides mission 8");  break;
                        case 9: return _("@TEXTA.ENG|38#Losing text of Atreides mission 9");  break;
                        default: return "";                                                   break;
                    }
                } break;

                case MISSION_ADVICE: {
                    switch(mission) {
                        case 1: return _("@TEXTA.ENG|7#Advice text for Atreides mission 1");   break;
                        case 2: return _("@TEXTA.ENG|11#Advice text for Atreides mission 2");  break;
                        case 3: return _("@TEXTA.ENG|15#Advice text for Atreides mission 3");  break;
                        case 4: return _("@TEXTA.ENG|19#Advice text for Atreides mission 4");  break;
                        case 5: return _("@TEXTA.ENG|23#Advice text for Atreides mission 5");  break;
                        case 6: return _("@TEXTA.ENG|27#Advice text for Atreides mission 6");  break;
                        case 7: return _("@TEXTA.ENG|31#Advice text for Atreides mission 7");  break;
                        case 8: return _("@TEXTA.ENG|35#Advice text for Atreides mission 8");  break;
                        case 9: return _("@TEXTA.ENG|39#Advice text for Atreides mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                default: {
                    return "";
                } break;
            }
        } break;

        case HOUSE_ORDOS: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("@TEXTO.ENG|0#Description of House Ordos");       break;
                        case 1: return _("@TEXTO.ENG|4#Description of Ordos mission 1");   break;
                        case 2: return _("@TEXTO.ENG|8#Description of Ordos mission 2");   break;
                        case 3: return _("@TEXTO.ENG|12#Description of Ordos mission 3");  break;
                        case 4: return _("@TEXTO.ENG|16#Description of Ordos mission 4");  break;
                        case 5: return _("@TEXTO.ENG|20#Description of Ordos mission 5");  break;
                        case 6: return _("@TEXTO.ENG|24#Description of Ordos mission 6");  break;
                        case 7: return _("@TEXTO.ENG|28#Description of Ordos mission 7");  break;
                        case 8: return _("@TEXTO.ENG|32#Description of Ordos mission 8");  break;
                        case 9: return _("@TEXTO.ENG|36#Description of Ordos mission 9");  break;
                        default: return "";                                                break;
                    }
                } break;

                case MISSION_WIN: {
                    switch(mission) {
                        case 1: return _("@TEXTO.ENG|5#Winning text of Ordos mission 1");   break;
                        case 2: return _("@TEXTO.ENG|9#Winning text of Ordos mission 2");   break;
                        case 3: return _("@TEXTO.ENG|13#Winning text of Ordos mission 3");  break;
                        case 4: return _("@TEXTO.ENG|17#Winning text of Ordos mission 4");  break;
                        case 5: return _("@TEXTO.ENG|21#Winning text of Ordos mission 5");  break;
                        case 6: return _("@TEXTO.ENG|25#Winning text of Ordos mission 6");  break;
                        case 7: return _("@TEXTO.ENG|29#Winning text of Ordos mission 7");  break;
                        case 8: return _("@TEXTO.ENG|33#Winning text of Ordos mission 8");  break;
                        case 9: return _("@TEXTO.ENG|37#Winning text of Ordos mission 9");  break;
                        default: return "";                                                 break;
                    }
                } break;

                case MISSION_LOSE: {
                    switch(mission) {
                        case 1: return _("@TEXTO.ENG|6#Losing text of Ordos mission 1");   break;
                        case 2: return _("@TEXTO.ENG|10#Losing text of Ordos mission 2");  break;
                        case 3: return _("@TEXTO.ENG|14#Losing text of Ordos mission 3");  break;
                        case 4: return _("@TEXTO.ENG|18#Losing text of Ordos mission 4");  break;
                        case 5: return _("@TEXTO.ENG|22#Losing text of Ordos mission 5");  break;
                        case 6: return _("@TEXTO.ENG|26#Losing text of Ordos mission 6");  break;
                        case 7: return _("@TEXTO.ENG|30#Losing text of Ordos mission 7");  break;
                        case 8: return _("@TEXTO.ENG|34#Losing text of Ordos mission 8");  break;
                        case 9: return _("@TEXTO.ENG|38#Losing text of Ordos mission 9");  break;
                        default: return "";                                                break;
                    }
                } break;

                case MISSION_ADVICE: {
                    switch(mission) {
                        case 1: return _("@TEXTO.ENG|7#Advice text for Ordos mission 1");   break;
                        case 2: return _("@TEXTO.ENG|11#Advice text for Ordos mission 2");  break;
                        case 3: return _("@TEXTO.ENG|15#Advice text for Ordos mission 3");  break;
                        case 4: return _("@TEXTO.ENG|19#Advice text for Ordos mission 4");  break;
                        case 5: return _("@TEXTO.ENG|23#Advice text for Ordos mission 5");  break;
                        case 6: return _("@TEXTO.ENG|27#Advice text for Ordos mission 6");  break;
                        case 7: return _("@TEXTO.ENG|31#Advice text for Ordos mission 7");  break;
                        case 8: return _("@TEXTO.ENG|35#Advice text for Ordos mission 8");  break;
                        case 9: return _("@TEXTO.ENG|39#Advice text for Ordos mission 9");  break;
                        default: return "";                                                 break;
                    }
                } break;

                default: {
                    return "";
                } break;
            }
        } break;

        case HOUSE_FREMEN: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("House Fremen\nArrakis, the home planet of House Fremen, is one giant sand desert. Perfectly adapted to the warm, dry climate, the Fremen have huge advantage in defending their planet.");       break;
                        case 1: return _("@TEXTA.ENG|4|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 1");   break;
                        case 2: return _("@TEXTA.ENG|8|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 2");   break;
                        case 3: return _("@TEXTA.ENG|12|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 3");  break;
                        case 4: return _("@TEXTA.ENG|16|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 4");  break;
                        case 5: return _("@TEXTA.ENG|20|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 5");  break;
                        case 6: return _("@TEXTA.ENG|24|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 6");  break;
                        case 7: return _("@TEXTA.ENG|28|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 7");  break;
                        case 8: return _("@TEXTA.ENG|32|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Description of Fremen mission 8");  break;
                        case 9: return _("@TEXTA.ENG|36|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary|remaining Ordos and Harkonnen troops->remaining Ordos, Mercenary and Harkonnen troops#Description of Fremen mission 9");  break;
                        default: return "";                                                   break;
                    }
                } break;

                case MISSION_WIN: {
                    switch(mission) {
                        case 1: return _("@TEXTA.ENG|5|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 1");   break;
                        case 2: return _("@TEXTA.ENG|9|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 2");   break;
                        case 3: return _("@TEXTA.ENG|13|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 3");  break;
                        case 4: return _("@TEXTA.ENG|17|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 4");  break;
                        case 5: return _("@TEXTA.ENG|21|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 5");  break;
                        case 6: return _("@TEXTA.ENG|25|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 6");  break;
                        case 7: return _("@TEXTA.ENG|29|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 7");  break;
                        case 8: return _("@TEXTA.ENG|33|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 8");  break;
                        case 9: return _("@TEXTA.ENG|37|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Winning text of Fremen mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                case MISSION_LOSE: {
                    switch(mission) {
                        case 1: return _("@TEXTA.ENG|6|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 1");   break;
                        case 2: return _("@TEXTA.ENG|10|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 2");  break;
                        case 3: return _("@TEXTA.ENG|14|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 3");  break;
                        case 4: return _("@TEXTA.ENG|18|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 4");  break;
                        case 5: return _("@TEXTA.ENG|22|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 5");  break;
                        case 6: return _("@TEXTA.ENG|26|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 6");  break;
                        case 7: return _("@TEXTA.ENG|30|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 7");  break;
                        case 8: return _("@TEXTA.ENG|34|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 8");  break;
                        case 9: return _("@TEXTA.ENG|38|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Losing text of Fremen mission 9");  break;
                        default: return "";                                                   break;
                    }
                } break;

                case MISSION_ADVICE: {
                    switch(mission) {
                        case 1: return _("@TEXTA.ENG|7|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 1");   break;
                        case 2: return _("@TEXTA.ENG|11|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 2");  break;
                        case 3: return _("@TEXTA.ENG|15|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 3");  break;
                        case 4: return _("@TEXTA.ENG|19|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 4");  break;
                        case 5: return _("@TEXTA.ENG|23|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 5");  break;
                        case 6: return _("@TEXTA.ENG|27|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 6");  break;
                        case 7: return _("@TEXTA.ENG|31|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 7");  break;
                        case 8: return _("@TEXTA.ENG|35|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 8");  break;
                        case 9: return _("@TEXTA.ENG|39|Atreides->Fremen|Ordos->Sardaukar|Harkonnen->Mercenary#Advice text for Fremen mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                default: {
                    return "";
                } break;
            }
        } break;

        case HOUSE_SARDAUKAR: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("House Sardaukar\nOriginating from an forgotten planet, House Sardaukar has moved from planet to planet since then. Conquering foreign planets has specialized their combat skills which got them a reputation of being cruel.");  break;
                        case 1: return _("@TEXTH.ENG|4|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 1");   break;
                        case 2: return _("@TEXTH.ENG|8|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 2");   break;
                        case 3: return _("@TEXTH.ENG|12|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 3");  break;
                        case 4: return _("@TEXTH.ENG|16|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 4");  break;
                        case 5: return _("@TEXTH.ENG|20|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar|the Emperor was->the Atreides were#Description of Sardaukar mission 5");  break;
                        case 6: return _("@TEXTH.ENG|24|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 6");  break;
                        case 7: return _("@TEXTH.ENG|28|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 7");  break;
                        case 8: return _("@TEXTH.ENG|32|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Description of Sardaukar mission 8");  break;
                        case 9: return _("@TEXTH.ENG|36|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar|the Emperor's->their leader's#Description of Sardaukar mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                case MISSION_WIN: {
                    switch(mission) {
                        case 1: return _("@TEXTH.ENG|5|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 1");   break;
                        case 2: return _("@TEXTH.ENG|9|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 2");   break;
                        case 3: return _("@TEXTH.ENG|13|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 3");  break;
                        case 4: return _("@TEXTH.ENG|17|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 4");  break;
                        case 5: return _("@TEXTH.ENG|21|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 5");  break;
                        case 6: return _("@TEXTH.ENG|25|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 6");  break;
                        case 7: return _("@TEXTH.ENG|29|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 7");  break;
                        case 8: return _("@TEXTH.ENG|33|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Winning text of Sardaukar mission 8");  break;
                        case 9: return _("@TEXTH.ENG|37|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar|the Emperor->the leader#Winning text of Sardaukar mission 9");  break;
                        default: return "";                                                     break;
                    }
                } break;

                case MISSION_LOSE: {
                    switch(mission) {
                        case 1: return _("@TEXTH.ENG|6|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 1");   break;
                        case 2: return _("@TEXTH.ENG|10|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 2");  break;
                        case 3: return _("@TEXTH.ENG|14|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 3");  break;
                        case 4: return _("@TEXTH.ENG|18|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 4");  break;
                        case 5: return _("@TEXTH.ENG|22|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 5");  break;
                        case 6: return _("@TEXTH.ENG|26|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 6");  break;
                        case 7: return _("@TEXTH.ENG|30|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 7");  break;
                        case 8: return _("@TEXTH.ENG|34|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 8");  break;
                        case 9: return _("@TEXTH.ENG|38|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Losing text of Sardaukar mission 9");  break;
                        default: return "";                                                    break;
                    }
                } break;

                case MISSION_ADVICE: {
                    switch(mission) {
                        case 1: return _("@TEXTH.ENG|7|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 1");   break;
                        case 2: return _("@TEXTH.ENG|11|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 2");  break;
                        case 3: return _("@TEXTH.ENG|15|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 3");  break;
                        case 4: return _("@TEXTH.ENG|19|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 4");  break;
                        case 5: return _("@TEXTH.ENG|23|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 5");  break;
                        case 6: return _("@TEXTH.ENG|27|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 6");  break;
                        case 7: return _("@TEXTH.ENG|31|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 7");  break;
                        case 8: return _("@TEXTH.ENG|35|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 8");  break;
                        case 9: return _("@TEXTH.ENG|39|Atreides->Mercenary|Ordos->Fremen|Harkonnen->Sardaukar#Advice text for Sardaukar mission 9");  break;
                        default: return "";                                                     break;
                    }
                } break;

                default: {
                    return "";
                } break;
            }
        } break;

        case HOUSE_NEUTRAL: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("House Neutral\nThe Neutral forces operate between the great powers of Arrakis, holding ground through caution, trade, and opportunism."); break;
                        default: return getBriefingText(mission, texttype, HOUSE_MERCENARY); break;
                    }
                } break;

                default: {
                    return getBriefingText(mission, texttype, HOUSE_MERCENARY);
                } break;
            }
        } break;

        case HOUSE_REBELS: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("House Rebels\nThe Rebels fight from hidden strongholds and stolen supply lines, striking the old powers wherever Arrakis gives them an opening."); break;
                        default: return getBriefingText(mission, texttype, HOUSE_FREMEN); break;
                    }
                } break;

                default: {
                    return getBriefingText(mission, texttype, HOUSE_FREMEN);
                } break;
            }
        } break;

        case HOUSE_MERCENARY:
        default: {
            switch(texttype) {
                case MISSION_DESCRIPTION: {
                    switch(mission) {
                        case 0: return _("House Mercenary\nThe home planet of the Mercenary consists of huge oceans and large deserts. House Mercenary is one of the oldest and most influencial intergalactical trading organization. To strengthen their power they don't hesitate to use military force.");       break;
                        case 1: return _("@TEXTO.ENG|4|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 1");   break;
                        case 2: return _("@TEXTO.ENG|8|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 2");   break;
                        case 3: return _("@TEXTO.ENG|12|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 3");  break;
                        case 4: return _("@TEXTO.ENG|16|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 4");  break;
                        case 5: return _("@TEXTO.ENG|20|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 5");  break;
                        case 6: return _("@TEXTO.ENG|24|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 6");  break;
                        case 7: return _("@TEXTO.ENG|28|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 7");  break;
                        case 8: return _("@TEXTO.ENG|32|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 8");  break;
                        case 9: return _("@TEXTO.ENG|36|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Description of Mercenary mission 9");  break;
                        default: return "";                                                break;
                    }
                } break;

                case MISSION_WIN: {
                    switch(mission) {
                        case 1: return _("@TEXTO.ENG|5|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 1");   break;
                        case 2: return _("@TEXTO.ENG|9|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 2");   break;
                        case 3: return _("@TEXTO.ENG|13|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 3");  break;
                        case 4: return _("@TEXTO.ENG|17|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 4");  break;
                        case 5: return _("@TEXTO.ENG|21|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 5");  break;
                        case 6: return _("@TEXTO.ENG|25|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 6");  break;
                        case 7: return _("@TEXTO.ENG|29|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 7");  break;
                        case 8: return _("@TEXTO.ENG|33|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 8");  break;
                        case 9: return _("@TEXTO.ENG|37|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Winning text of Mercenary mission 9");  break;
                        default: return "";                                                 break;
                    }
                } break;

                case MISSION_LOSE: {
                    switch(mission) {
                        case 1: return _("@TEXTO.ENG|6|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 1");   break;
                        case 2: return _("@TEXTO.ENG|10|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 2");  break;
                        case 3: return _("@TEXTO.ENG|14|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 3");  break;
                        case 4: return _("@TEXTO.ENG|18|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 4");  break;
                        case 5: return _("@TEXTO.ENG|22|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 5");  break;
                        case 6: return _("@TEXTO.ENG|26|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 6");  break;
                        case 7: return _("@TEXTO.ENG|30|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 7");  break;
                        case 8: return _("@TEXTO.ENG|34|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 8");  break;
                        case 9: return _("@TEXTO.ENG|38|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Losing text of Mercenary mission 9");  break;
                        default: return "";                                                break;
                    }
                } break;

                case MISSION_ADVICE: {
                    switch(mission) {
                        case 1: return _("@TEXTO.ENG|7|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 1");   break;
                        case 2: return _("@TEXTO.ENG|11|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 2");  break;
                        case 3: return _("@TEXTO.ENG|15|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 3");  break;
                        case 4: return _("@TEXTO.ENG|19|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 4");  break;
                        case 5: return _("@TEXTO.ENG|23|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 5");  break;
                        case 6: return _("@TEXTO.ENG|27|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 6");  break;
                        case 7: return _("@TEXTO.ENG|31|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 7");  break;
                        case 8: return _("@TEXTO.ENG|35|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 8");  break;
                        case 9: return _("@TEXTO.ENG|39|Atreides->Sardaukar|Ordos->Mercenary|Harkonnen->Fremen#Advice text for Mercenary mission 9");  break;
                        default: return "";                                                 break;
                    }
                } break;

                default: {
                    return "";
                } break;
            }

        } break;

    }
}

std::vector<MentatTextFile::MentatEntry> TextManager::getAllMentatEntries(int house, unsigned int techLevel) const {
    std::vector<MentatTextFile::MentatEntry> mentatEntries;

    const int identity = ModManager::instance().isInitialized()
        ? ModManager::instance().getEffectiveMentatIdentity(house) : house;
    switch(identity) {
        case HOUSE_HARKONNEN:
        case HOUSE_SARDAUKAR:
        default: {
            for(unsigned int i = 0; i <  mentatStrings[HOUSE_HARKONNEN]->getNumEntries(); i++) {
                if(mentatStrings[HOUSE_HARKONNEN]->getMentatEntry(i).techLevel <= techLevel) {
                    mentatEntries.push_back(mentatStrings[HOUSE_HARKONNEN]->getMentatEntry(i));
                }
            }
        } break;

        case HOUSE_ATREIDES:
        case HOUSE_FREMEN: {
            for(unsigned int i = 0; i <  mentatStrings[HOUSE_ATREIDES]->getNumEntries(); i++) {
                if(mentatStrings[HOUSE_ATREIDES]->getMentatEntry(i).techLevel <= techLevel) {
                    mentatEntries.push_back(mentatStrings[HOUSE_ATREIDES]->getMentatEntry(i));
                }
            }
        } break;

        case HOUSE_ORDOS:
        case HOUSE_MERCENARY: {
            for(unsigned int i = 0; i <  mentatStrings[HOUSE_ORDOS]->getNumEntries(); i++) {
                if(mentatStrings[HOUSE_ORDOS]->getMentatEntry(i).techLevel <= techLevel) {
                    mentatEntries.push_back(mentatStrings[HOUSE_ORDOS]->getMentatEntry(i));
                }
            }
        } break;
    }

    for(auto& entry : mentatEntries) {
        entry.title = getLocalized(entry.title);
        entry.name = getLocalized(entry.name);
        entry.content = getLocalized(entry.content);
        const std::string filename = strToLower(entry.filename);
        const auto name = modLocalizedString.find("MentatName." + filename);
        if(name != modLocalizedString.end()) entry.title = entry.name = name->second;
        const auto topic = modLocalizedString.find("MentatHouse." + filename);
        if(topic != modLocalizedString.end()) {
            entry.content = getBriefingText(0, MISSION_DESCRIPTION, getHouseByName(topic->second));
            entry.title = entry.name = getLocalized(topic->second);
        }
    }

    return mentatEntries;
}


const std::string& TextManager::postProcessString(const std::string& unprocessedString) const {
    size_t commentStart = unprocessedString.find_first_of('#');
    if(commentStart == std::string::npos) {
        commentStart = unprocessedString.size();
    }


    std::string commandString = unprocessedString.substr(1, commentStart-1);

    std::vector<std::string> commands = splitStringToStringVector(commandString, "\\|");

    int index = -1;
    if(commands.size() < 2 || !parseString(commands[1], index)) {
        return unprocessedString;
    } else {
        auto iter = origDuneText.find(commands[0]);
        if(iter != origDuneText.end()) {
            IndexedTextFile* pIndexedTextFile = iter->second.get();

            if(commands[0].compare(0,5,"DUNE.") && (index >= 281) && pIndexedTextFile->getNumStrings() == 335) {
                // Dune II 1.0 has 2 titles less
                index = std::max((int) 281, index - 2);
            }


            std::map<std::string, std::string> mapping;
            for(unsigned int i=2;i<commands.size();i++) {
                std::vector<std::string> parts = splitStringToStringVector(commands[i], "->");
                if(parts.size() >= 2) {
                    mapping[parts[0]] = parts[1];
                }
            }

            // A language without its own version of the original texts translates their English content.
            std::string content = getLocalizedRaw(pIndexedTextFile->getString(index));
            if(!houseForms.empty() && mapping.count("Harkonnen") && mapping.count("Atreides") && mapping.count("Ordos")) {
                std::array<std::string, 4> houses = {
                    mapping["Harkonnen"],
                    mapping["Atreides"],
                    mapping["Ordos"],
                    mapping.count("Sardaukar") ? mapping["Sardaukar"] : "Sardaukar"
                };
                if(mapping.count("the Emperor was") || mapping.count("the Emperor's") || mapping.count("the Emperor")) {
                    houses[3] = "Atreides";
                }
                content = replaceHouseNames(content, houses);
            } else {
                content = replaceAll(content, mapping);
            }
            localizedString[unprocessedString] = content;

            return localizedString[unprocessedString];
        } else {
            return unprocessedString;
        }

        return unprocessedString;
    }
}

void TextManager::addOrigDuneText(const std::string& filename, bool bDecode) {
    origDuneText[filename] = std::make_unique<IndexedTextFile>(pFileManager->openFile(filename).get(), bDecode);
}
