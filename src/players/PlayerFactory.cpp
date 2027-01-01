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

#include <players/PlayerFactory.h>

#include <players/HumanPlayer.h>
#include <players/AIPlayer.h>
#include <players/CampaignAIPlayer.h>
#include <players/RazorAIPlayer.h>
#include <players/SmartBot.h>
#include <players/QuantBot.h>
#include <mod/ModManager.h>

#include <cctype>
#include <tuple>
#include <utility>

std::vector<PlayerFactory::PlayerData> PlayerFactory::playerDataList;
std::vector<std::pair<std::string, PlayerFactory::PlayerData>> PlayerFactory::retiredPlayerDataList;

namespace {

const std::pair<const char*, QuantBot::Difficulty> kQuantBotDifficulties[] = {
    {"Easy", QuantBot::Difficulty::Easy},
    {"Medium", QuantBot::Difficulty::Medium},
    {"Hard", QuantBot::Difficulty::Hard},
    {"Brutal", QuantBot::Difficulty::Brutal},
    {"Defend", QuantBot::Difficulty::Defend},
};

} // namespace

void PlayerFactory::registerAllPlayers() {

    playerDataList.emplace_back(  HUMANPLAYERCLASS,
                                            "Human Player",
                                            [](House* house,const std::string& playername) { return std::make_unique<HumanPlayer>(house, playername); },
                                            [](InputStream& inputStream, House* house) { return std::make_unique<HumanPlayer>(inputStream, house); } );

    // The lobby sends a player as its index in this list (ChangeEventList), so a new entry is
    // appended and changes NETWORK_PROTOCOL_VERSION. The class strings are saved: never rename them.
    const auto addQuantBot = [](const std::string& prefix, AIRole role, const std::pair<const char*, QuantBot::Difficulty>& level) {
        const std::string difficulty = level.first;
        const QuantBot::Difficulty value = level.second;
        const std::string name = role == AIRole::Both ? "QuantBot " + difficulty
                                                       : "QuantBot " + difficulty + " (" + aiRoleName(role) + ")";
        playerDataList.emplace_back(prefix + difficulty, name,
            [value, role](House* house, const std::string& playername) { return std::make_unique<QuantBot>(house, playername, value, role); },
            [](InputStream& inputStream, House* house) { return std::make_unique<QuantBot>(inputStream, house); },
            "QuantBot", difficulty, role);
    };

    for(const auto& level : kQuantBotDifficulties) addQuantBot("qBot", AIRole::Both, level);
    // Builders keep the class names of the former "AI Support" players; Defend was registered first.
    addQuantBot("qBotSupport", AIRole::Builder, kQuantBotDifficulties[4]);
    for(int i = 0; i < 4; i++) addQuantBot("qBotSupport", AIRole::Builder, kQuantBotDifficulties[i]);

    // The Mentat AI was retired on 2026-10-31 (its build structure lives on in QuantBot). Saves,
    // replays and settings naming its classes resolve to the equivalent QuantBot; its stream is the
    // QuantBot prefix plus a support flag (QuantBot::RetiredMentatSave). Never listed.
    for(const auto& [prefix, retiredPrefix, role] : {std::make_tuple("qBot", "mentat", AIRole::Both),
                                                     std::make_tuple("qBotSupport", "mentatSupport", AIRole::Builder)}) {
        for(const auto& level : kQuantBotDifficulties) {
            const std::string difficulty = level.first;
            const QuantBot::Difficulty value = level.second;
            retiredPlayerDataList.emplace_back(retiredPrefix + difficulty, PlayerData(prefix + difficulty,
                role == AIRole::Both ? "QuantBot " + difficulty : "QuantBot " + difficulty + " (" + aiRoleName(role) + ")",
                [value, role = role](House* house, const std::string& playername) { return std::make_unique<QuantBot>(house, playername, value, role); },
                [](InputStream& inputStream, House* house) { return std::make_unique<QuantBot>(inputStream, house, QuantBot::RetiredMentatSave{}); },
                "QuantBot", difficulty, role));
        }
    }

    playerDataList.emplace_back(  "SmartBot",
                                            "SmartBot",
        [](House* house, const std::string& playername) { return std::make_unique<SmartBot>(house, playername, SmartBot::Difficulty::Normal); },
        [](InputStream& inputStream, House* house) { return std::make_unique<SmartBot>(inputStream, house); },
        "SmartBot");

    playerDataList.emplace_back(  "AIPlayerEasy",
                                            "AI Player (easy)",
        [](House* house, const std::string& playername) { return std::make_unique<AIPlayer>(house, playername, AIPlayer::Difficulty::Easy); },
        [](InputStream& inputStream, House* house) { return std::make_unique<AIPlayer>(inputStream, house); },
        "AI Player", "Easy");

    playerDataList.emplace_back(  "AIPlayerMedium",
                                            "AI Player (medium)",
        [](House* house, const std::string& playername) { return std::make_unique<AIPlayer>(house, playername, AIPlayer::Difficulty::Medium); },
        [](InputStream& inputStream, House* house) { return std::make_unique<AIPlayer>(inputStream, house); },
        "AI Player", "Medium");

    playerDataList.emplace_back(  "AIPlayerHard",
                                            "AI Player (hard)",
        [](House* house, const std::string& playername) { return std::make_unique<AIPlayer>(house, playername, AIPlayer::Difficulty::Hard); },
        [](InputStream& inputStream, House* house) { return std::make_unique<AIPlayer>(inputStream, house); },
        "AI Player", "Hard");

    playerDataList.emplace_back(  "CampaignAIPlayer",
                                            "CampaignAIPlayer",
        [](House* house, const std::string& playername) { return std::make_unique<CampaignAIPlayer>(house, playername); },
        [](InputStream& inputStream, House* house) { return std::make_unique<CampaignAIPlayer>(inputStream, house); },
        "Campaign AI");

    for(const auto& level : kQuantBotDifficulties) addQuantBot("qBotFighter", AIRole::Fighter, level);

    // QuantBot Easiest (protocol 132): QuantBot Easy plus the lower ceilings of EasiestPolicy.h.
    // Appended, so every earlier lobby index is unchanged. The mark is set here on create and on
    // load: the save stores the class string and an Easy QuantBot stream, nothing new.
    playerDataList.emplace_back("qBotEasiest", "QuantBot Easiest",
        [](House* house, const std::string& playername) {
            auto bot = std::make_unique<QuantBot>(house, playername, QuantBot::Difficulty::Easy, AIRole::Both);
            bot->setEasiest();
            return bot;
        },
        [](InputStream& inputStream, House* house) {
            auto bot = std::make_unique<QuantBot>(inputStream, house);
            bot->setEasiest();
            return bot;
        },
        "QuantBot", "Easiest", AIRole::Both);

    // Razor AI (protocol 266): port of the Mega Drive "Dune: Razor Missions" R82 V25 ROM AI.
    // Appended after qBotEasiest and before local-only agent profiles so every earlier lobby
    // index is unchanged and network lobbies can select Razor AI in Razor mod games.
    const std::pair<const char*, RazorAIPlayer::Difficulty> kRazorDifficulties[] = {
        {"Easy",   RazorAIPlayer::Difficulty::Easy},
        {"Normal", RazorAIPlayer::Difficulty::Normal},
        {"Hard",   RazorAIPlayer::Difficulty::Hard},
        {"Brutal", RazorAIPlayer::Difficulty::Brutal},
    };
    for(const auto& [label, diff] : kRazorDifficulties) {
        const std::string difficulty = label;
        playerDataList.emplace_back("razor" + difficulty, "Razor AI " + difficulty,
            [diff](House* house, const std::string& playername) { return std::make_unique<RazorAIPlayer>(house, playername, diff); },
            [](InputStream& inputStream, House* house) { return std::make_unique<RazorAIPlayer>(inputStream, house); },
            "Razor AI", difficulty, AIRole::Both);
    }

    // Local-only classes come after all network indices. The first choice follows the saved profile.
    // Reasoning affects the model only, never the QuantBot that handles the rest of the house.
    const auto addAgent = [](const AgentSeat::Profile& profile, AIRole role, const std::string& effort) {
        std::string level = effort;
        if(!level.empty()) level.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(level.front())));
        playerDataList.emplace_back(AgentSeat::playerClass(profile.id, role, effort),
            role == AIRole::Both ? profile.label : profile.label + " (" + aiRoleName(role) + ")",
            [role](House* house, const std::string& playername) { return std::make_unique<QuantBot>(house, playername, QuantBot::Difficulty::Hard, role); },
            [](InputStream& inputStream, House* house) { return std::make_unique<QuantBot>(inputStream, house); },
            profile.label, level, role, true);
    };
    for(const auto& profile : AgentSeat::profiles()) for(const AIRole role : {AIRole::Both, AIRole::Fighter}) {
        addAgent(profile, role, profile.effort);
        if(!profile.effort.empty()) {
            for(const auto* effort : {"auto", "low", "medium", "high"})
                if(profile.effort != effort) addAgent(profile, role, effort);
        }
    }
}

bool PlayerFactory::isRazorModName(const std::string& modName) {
    if(modName == "Razor") return true;
    auto& mods = ModManager::instance();
    if(mods.isInitialized()) {
        if(modName.empty()) return mods.isMegaDriveContentActive();
        return megaDriveHackOf(mods.getContentBase(modName)) != MegaDriveHack::None;
    }
    return false;
}

std::string PlayerFactory::campaignFamilyForMod(const std::string& modName) {
    auto& mods = ModManager::instance();
    const bool original = mods.isInitialized() && (modName.empty() ? mods.isSegaOriginalContentActive()
        : megaDriveHackOf(mods.getContentBase(modName)) == MegaDriveHack::Original);
    return isRazorModName(modName) && !original ? "Razor AI" : "Campaign AI";
}

bool PlayerFactory::isFamilyAllowedForMod(const std::string& family, const std::string& modName) {
    if(family.empty()) return false;
    if(isRazorModName(modName)) {
        return family == "QuantBot" || family == campaignFamilyForMod(modName);
    }
    return family != "Razor AI";
}

std::vector<std::string> PlayerFactory::getAIFamiliesForMod(const std::string& modName, bool includeLocalOnly) {
    std::vector<std::string> families;
    for(const auto& data : getList()) {
        if(!data.getFamily().empty() && (includeLocalOnly || !data.isLocalOnly())
           && isFamilyAllowedForMod(data.getFamily(), modName)
           && std::find(families.begin(), families.end(), data.getFamily()) == families.end()) {
            families.push_back(data.getFamily());
        }
    }
    return families;
}

std::vector<std::string> PlayerFactory::getAIFamilies(bool includeLocalOnly) {
    auto& mods = ModManager::instance();
    const std::string activeMod = mods.isInitialized() ? mods.getActiveModName() : std::string();
    return getAIFamiliesForMod(activeMod, includeLocalOnly);
}
