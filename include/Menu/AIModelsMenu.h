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

#ifndef AIMODELSMENU_H
#define AIMODELSMENU_H

/**
    Connect Your AI (the main menu; also Settings, General, AI Models): the language models that
    can play a house, and Play, which starts a Random Skirmish with the selected one.

    The bundled harness (players/AgentSeat.h) owns the provider catalog and Dune City Agents.ini.
    This screen shows what it returns and runs one of its commands at a time, between frames.
    Leaving the screen stops a command that is still running.
*/

#include <GUI/DropDownBox.h>
#include <GUI/Label.h>
#include <GUI/ListBox.h>
#include <GUI/StaticContainer.h>
#include <GUI/TextBox.h>
#include <GUI/TextButton.h>
#include <GUI/TextView.h>

#include <players/AgentSeat.h>

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "MenuBase.h"

namespace AgentSeat { struct Json; }

class AIModelsMenu : public MenuBase {
public:
    /// A saved model: an entry in the AI player lists.
    struct Agent {
        std::string id, label, summary;
        std::vector<std::string> problems;
    };

    AIModelsMenu();
    ~AIModelsMenu() override;

    void update() override;
    void onChildWindowClose(Window* pChildWindow) override;

private:
    /// A button that changes a subscription's sign-in: it opens a page or runs a harness command.
    struct AccountButton {
        std::string label, url;
        std::vector<std::string> run;       ///< the command and its arguments
        std::string progress;               ///< shown while the command runs
    };
    /// A provider the harness offers.
    struct Provider {
        std::string id, name;
        std::string kind;                   ///< subscription, api, local, server or program
        std::string key;                    ///< stored, environment or none
        std::string keyPage, baseURL, hint;
        std::string stem;                   ///< a suggested name's start, before the model
        std::vector<std::string> models;    ///< the model names of a provider that lists none
        bool listsModels = false;           ///< the harness asks the provider for its models
        bool ready = true;                  ///< false: a subscription needs a sign-in first
        std::vector<AccountButton> buttons; ///< a subscription's sign-in buttons
    };
    /// The harness command in flight. SignIn waits on the player's browser and can be cancelled;
    /// Account is any other sign-in command.
    enum class Step { None, Load, Refresh, Models, Add, Test, Remove, SignIn, Account };
    static constexpr std::size_t maxAccountButtons = 3;

    static std::vector<Provider> readProviders(const AgentSeat::Json& list);
    static std::vector<Agent> readAgents(const AgentSeat::Json& list);
    /// What to do before a subscription plays: its first button, else its hint.
    static std::string signInFirst(const Provider& provider);

    void layoutControls();
    void refreshControls();
    void showStatus(const std::string& text, bool error);
    void start(Step step, const std::string& command, std::vector<std::string> arguments,
               const std::string& input, const std::string& progress);
    void finish();
    void answered(Step step, const AgentSeat::Json& reply);
    /// Replaces the providers, keeping the selected one; false when it is gone or none was.
    bool showProviders(std::vector<Provider> offered);
    void showAgents(std::vector<Agent> saved, const std::string& select);
    void showModels();
    /// The selected provider's hint and sign-in buttons.
    void showProviderState();
    void updateName();
    void onProviderChange();
    void onListModels();
    void onAdd();
    void onTest();
    void onRemove();
    /// Asks whether to watch the selected model or play against it.
    void onPlay();
    /// Benchmarks the selected model with Dune Bench.
    void onBench();
    /// Opens Random Skirmish with the chosen model seated.
    void play(const std::string& id, const std::string& label, bool watch);
    void onAccountButton(std::size_t index);
    const Provider* selectedProvider() const;
    const Agent* selectedAgent() const;

    std::vector<Provider> providers;    ///< in the dropdown's order
    std::vector<Agent> agents;          ///< in the list's order
    std::vector<std::string> models;    ///< the selected provider's models, unfiltered
    std::string modelFilter;            ///< what the player last typed as the model
    std::unique_ptr<AgentSeat::HarnessCall> call;
    Step running = Step::None;
    bool loaded = false;                ///< the first list arrived
    bool nameEdited = false;            ///< the player typed the name: no more suggestions
    bool relayout = false;              ///< layoutControls() at the next update()
    std::string removingID, removingLabel;
    std::string playingID, playingLabel;  ///< the model Play asks about
    std::size_t accountButton = 0;      ///< the sign-in button whose command runs

    StaticContainer windowWidget;
    Label           titleLabel;
    TextView        introText;

    Label           agentsTitle;
    ListBox         agentList;
    Label           noAgentsLabel;
    TextButton      testButton;
    TextButton      removeButton;
    TextButton      playButton;

    Label           addTitle;
    Label           providerLabel;
    DropDownBox     providerDropDown;
    TextView        hintText;
    Label           accountLabel;
    std::array<TextButton, maxAccountButtons> accountButtons;
    Label           serverLabel;
    TextBox         serverTextBox;
    Label           keyLabel;
    TextBox         keyTextBox;
    TextButton      keyPageButton;
    Label           modelLabel;
    TextBox         modelTextBox;
    TextButton      listButton;
    ListBox         modelList;
    Label           nameLabel;
    TextBox         nameTextBox;
    TextButton      addButton;

    TextView        statusText;
    TextButton      backButton;
    TextButton      benchButton;        ///< opens the Dune Bench screen
    TextButton      guideButton;        ///< opens the setup guide on dunelegacy.com
};

/**
    Dune Bench (opened from Connect Your AI): choose any configured AI model, see live progress
    for every model, start or stop its background benchmark, and set the leaderboard name.
*/
class DuneBenchMenu : public MenuBase {
public:
    explicit DuneBenchMenu(std::vector<AIModelsMenu::Agent> initialAgents = {},
                           std::string preselectId = {});
    ~DuneBenchMenu() override = default;

    void update() override;

    bool isBusy() const { return static_cast<bool>(call); }
    std::size_t agentCount() const { return agents.size(); }
    std::string selectedAgentId() const;
    bool selectAgent(const std::string& id);
    std::string statusMessage() const { return statusText.getText(); }
    std::string runButtonLabel() const { return runButton.getText(); }
    bool isRunButtonEnabled() const { return runButton.isEnabled(); }
    void triggerRunAction() { onRunOrStop(); }

private:
    struct BenchStatus {
        std::string state = "none";     ///< none, running, stopped, finished
        int played = 0;
        int total = 0;
        int wins = 0;
        int losses = 0;
        int draws = 0;
        bool submitted = false;
        std::string message;
    };
    enum class Action { None, StatusAll, Start, Stop };

    static BenchStatus readStatus(const AgentSeat::Json& object);

    void layoutControls();
    void pollAll();
    void onRunOrStop();
    void finish();
    void showAgents(std::vector<AIModelsMenu::Agent> saved, const std::string& preferred);
    void updateAgentRows();
    void refreshSelection();
    std::string formatAgentRow(const AIModelsMenu::Agent& agent) const;
    const AIModelsMenu::Agent* selectedAgent() const;

    std::vector<AIModelsMenu::Agent> agents;
    std::map<std::string, BenchStatus> statuses;
    std::map<std::string, std::string> actionErrors;
    std::string preferredId;
    bool userSelected = false;
    bool statusesLoaded = false;
    Action action = Action::None;
    std::string actionAgentId;
    Uint32 lastPoll = 0;
    std::unique_ptr<AgentSeat::HarnessCall> call;

    StaticContainer windowWidget;
    Label           titleLabel;
    TextView        introText;

    Label           agentsTitle;
    ListBox         agentList;
    Label           noAgentsLabel;

    Label           selectedTitle;
    TextView        detailsText;
    Label           nameLabel;
    TextBox         nameTextBox;
    TextView        nameHint;
    Label           statusTitle;
    TextView        statusText;
    TextButton      runButton;

    TextButton      backButton;
    TextButton      boardButton;
};

#endif // AIMODELSMENU_H
