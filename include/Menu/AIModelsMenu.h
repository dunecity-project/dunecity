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
    The AI Models screen (Options): the language models that can play a house.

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

#include <memory>
#include <string>
#include <vector>

#include "MenuBase.h"

namespace AgentSeat { struct Json; }

class AIModelsMenu : public MenuBase {
public:
    AIModelsMenu();
    ~AIModelsMenu() override;

    void update() override;
    void onChildWindowClose(Window* pChildWindow) override;

private:
    /// A provider the harness offers.
    struct Provider {
        std::string id, name;
        std::string kind;                   ///< api, local, server or program
        std::string key;                    ///< stored, environment or none
        std::string keyPage, baseURL, hint;
        std::vector<std::string> models;    ///< a program's own model names
    };
    /// A saved model: an entry in the AI player lists.
    struct Agent {
        std::string id, label, summary;
        std::vector<std::string> problems;
    };
    /// The harness command in flight.
    enum class Step { None, Load, Refresh, Models, Add, Test, Remove };

    static std::vector<Provider> readProviders(const AgentSeat::Json& list);
    static std::vector<Agent> readAgents(const AgentSeat::Json& list);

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
    void updateName();
    void onProviderChange();
    void onListModels();
    void onAdd();
    void onTest();
    void onRemove();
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

    StaticContainer windowWidget;
    Label           titleLabel;
    TextView        introText;

    Label           agentsTitle;
    ListBox         agentList;
    Label           noAgentsLabel;
    TextButton      testButton;
    TextButton      removeButton;

    Label           addTitle;
    Label           providerLabel;
    DropDownBox     providerDropDown;
    TextView        hintText;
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
};

#endif // AIMODELSMENU_H
