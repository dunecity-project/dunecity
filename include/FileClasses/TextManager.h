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

#ifndef TEXTMANAGER_H
#define TEXTMANAGER_H

#include <string>
#include <array>
#include <memory>
#include "FileClasses/IndexedTextFile.h"
#include "FileClasses/MentatTextFile.h"
#include <Campaign/CampaignPlan.h>

#include <vector>
#include <map>

#include <algorithm>

#define MISSION_DESCRIPTION     0
#define MISSION_WIN             1
#define MISSION_LOSE            2
#define MISSION_ADVICE          3


/**
    All texts of the selected language.

    A language is one file, data/locale/<English name>.<code>.po. It is found by its name, and its header says
    everything else about the language (see docs/translating.md):
        X-Native-Name           the name shown in the language menus
        X-Dune2-PAK-Files       the original Dune II archives this language needs, comma-separated
        X-Dune2-Files           extension of the original Dune II files to use (ENG, FRE, GER)
        X-Dune2-Voices          prefix of the original Dune II voices
        X-Dune2-Map-Caption     row of the caption in MAPMACH.CPS
        X-Intro-Voices          "yes" if the intro's narration is in this language
        X-Recorded-Voices       name of a voice set in SOUNDS.INI of the Razor mod
        X-Font                  font file for a script the game's own font lacks
        X-House-Forms-<House>   declined forms of a house name
        X-House-Head-Forms      declined forms of "the head of %s"
*/
class INIFile;

class TextManager {
public:
    struct Language {
        std::string code;       ///< e.g. "ru"; stored in the configuration file
        std::string name;       ///< the language's own name for itself
        std::string recordedVoices; ///< X-Recorded-Voices; empty if there are none
        std::string filepath;
    };

    /// All languages in data/locale, sorted by file name.
    static std::vector<Language> getAvailableLanguages();

    /**
        Default constructor
    */
    TextManager();

    /**
        Destructor
    */
    ~TextManager();

    /**
        Load data from Dune II data files
    */
    void loadData();

    /**
        This method returns a briefing text for the specified mission.
        \param  mission     the mission number (0 = house description, 1 - 9 missions)
        \param  texttype    one of MISSION_DESCRIPTION, MISSION_WIN, MISSION_LOSE, MISSION_ADVICE
        \param  house       the campaign faction (Tornie-family roles come from CampaignPlan.ini)
        \return the briefing text
    */
    std::string getBriefingText(unsigned int mission, unsigned int texttype, int house) const;

    /// Map-authored text in [section.<language>], falling back to the normal localized section.
    std::string getMapText(const INIFile& ini, const std::string& section, const std::string& key) const;

    /**
        This method returns all mentat entries for a specific house and up to the specified tech level.
        \param  house       the house to get the text from (only HOUSE_ATREIDES, HOUSE_ORDOS and HOUSE_HARKONNEN)
        \param  techLevel   the tech level (1 to 8)
        \return a vector of mentat texts
    */
    std::vector<MentatTextFile::MentatEntry> getAllMentatEntries(int house, unsigned int techLevel) const;

    /**
        This method returns a localized version of unlocalizedString
        \param  unlocalizedString   the string in English
        \return the localized version of unlocalizedString
    */
    const std::string& getLocalized(const std::string& unlocalizedString) const {
        const std::string& localizedStringRaw = getLocalizedRaw(unlocalizedString);

        if(!localizedStringRaw.empty() && localizedStringRaw[0] == '@') {
            // post-process
            return postProcessString(localizedStringRaw);
        } else {
            return localizedStringRaw;
        }
    }

    /// Translate a mod-authored name only when that mod supplies a catalogue in this language.
    const std::string& getModLocalized(const std::string& original) const {
        const auto found = modLocalizedString.find(original);
        return found != modLocalizedString.end() && !found->second.empty() ? found->second : original;
    }

    /// A field of the language file's header, or fallback if the language does not set it.
    std::string getLanguageProperty(const std::string& name, const std::string& fallback = "") const;

    /// Extension of the original Dune II files with text, artwork and videos in this language.
    const std::string& getDuneFileExtension() const { return duneFileExtension; }

    /// Puts other houses into a text about Harkonnen, Atreides, Ordos and Sardaukar/the Emperor.
    /**
        \param  original    the localized text
        \param  houses      the English names of the houses that take over these four roles
    */
    std::string replaceHouseNames(const std::string& original, const std::array<std::string, 4>& houses) const;

private:
    /**
        This method returns a localized version of unlocalizedString. No post-processing of the string is performed
        \param  unlocalizedString   the string in english
        \return the localized version of unlocalizedString
    */
    const std::string& getLocalizedRaw(const std::string& unlocalizedString) const {
        auto mod = modLocalizedString.find(unlocalizedString);
        if(mod == modLocalizedString.end() && !modLocalizedString.empty()
           && !unlocalizedString.empty() && unlocalizedString[0] == '@') {
            const size_t comment = unlocalizedString.find('#');
            if(comment != std::string::npos) mod = modLocalizedString.find(unlocalizedString.substr(0, comment));
        }
        if(mod != modLocalizedString.end() && !mod->second.empty()) return mod->second;
        auto iter = localizedString.find(unlocalizedString);
        if((iter != localizedString.end()) && !iter->second.empty()) {
            return iter->second;
        } else {
            return unlocalizedString;
        }
    }

    /**
        Post-process a string of the following form:
        "@FILENAME.EXT|INDEX"
        "@FILENAME.EXT|INDEX#comment"
        "@FILENAME.EXT|INDEX|orig1->replace1|orig2->replace2|orig3->replace3#comment"
        Filename and index must be specified in any case. Everything else is optional.
        \param  unprocessedString   the original string containing the @ at the start
        \return the processed string with data read from FILENAME.EXT
    */
    const std::string& postProcessString(const std::string& unprocessedString) const;

    /**
        Add a original Dune 2 text file
    */
    void addOrigDuneText(const std::string& filename, bool bDecode = false);


    std::array<std::unique_ptr<MentatTextFile>,3> mentatStrings;            ///< The MENTAT?.<EXTENSION> mentat menu texts

    std::map<std::string,std::unique_ptr<IndexedTextFile> > origDuneText;   ///< This map contains all the loaded original Dune II (indexed) text files
    std::map<int, campaign::CampaignPlan> campaignTextPlans;

    mutable std::map<std::string, std::string> localizedString;             ///< The mapping between English text and localized text
    std::map<std::string, std::string> modLocalizedString;                  ///< Optional active content-base catalogue
    std::map<std::string, std::string> languageProperties;                  ///< The header of the language file
    std::map<std::string, std::vector<std::string> > houseForms;            ///< X-House-Forms-*: English house name to its forms
    std::string duneFileExtension;
};

#endif //TEXTMANAGER_H
