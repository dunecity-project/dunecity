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

#include <Menu/AIModelsMenu.h>
#include <Menu/RandomSkirmishMenu.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>

#include <GUI/GUIStyle.h>
#include <GUI/MsgBox.h>
#include <GUI/QstBox.h>
#include <GUI/Window.h>

#include <globals.h>
#include <misc/FileSystem.h>
#include <misc/MenuPalette.h>
#include <misc/format.h>
#include <misc/string_util.h>
#include <players/AgentJson.h>
#include <players/PlayerFactory.h>

#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {

/// The longest name the harness saves.
constexpr int kNameLength = 32;
/// The setup guide, for players and the AI assistants that help them: docs/ai-models.md on the website.
constexpr char kGuidePage[] = "https://dunelegacy.com/ai-models.html";
constexpr char kBenchGuidePage[] = "https://dunelegacy.com/dune-bench-harness.html";
constexpr char kBenchBoardPage[] = "https://dunelegacy.com/dune-bench.html";
constexpr char kBenchAgentPrompt[] =
    "Read https://dunelegacy.com/dune-bench/AGENTS.md and run Dune Bench --tier lite with my signed-in account. "
    "Start with --tier smoke first to verify setup, then run --tier lite and report win/loss/draw per map.";

std::string shellQuote(const std::string& value) {
    if(value.find_first_of(" \t'\"\\$&|;()<>*?[]") == std::string::npos) return value;
    std::string quoted = "'";
    for(const char c : value) {
        if(c == '\'') quoted += "'\\''";
        else quoted += c;
    }
    quoted += "'";
    return quoted;
}

std::string duneBenchCommand(const std::string& agentId) {
#ifdef _WIN32
    (void)agentId;
    return "docker run --rm -it -e OPENAI_API_KEY -v \"%cd%\\results:/results\" "
           "ghcr.io/dunecity-project/dune-bench --tier lite --engine openai --model gpt-5 --results /results/run1";
#else
    std::string agentDir;
    if(const char* overrideDir = std::getenv("DUNECITY_AGENT_DIR"); overrideDir && *overrideDir) {
        agentDir = overrideDir;
    } else {
        std::string data = getDuneLegacyDataDir();
        if(!data.empty() && data.back() != '/' && data.back() != '\\') data += '/';
        agentDir = data + "agent";
    }
    std::string cmd = shellQuote(agentDir + "/dunecity-agent") + " bench --tier lite";
    if(!agentId.empty()) cmd += " --agent " + agentId;
    return cmd;
#endif
}

class DuneBenchDialog : public Window {
public:
    static DuneBenchDialog* create(const std::string& selectedLabel, const std::string& selectedId) {
        auto* dialog = new DuneBenchDialog(selectedLabel, selectedId);
        dialog->pAllocated = true;
        return dialog;
    }

    void resize(Point newSize) override { resize(newSize.x, newSize.y); }
    void resize(Uint32 width, Uint32 height) override {
        Window::resize(width, height);
        position.x = (getRendererWidth() - getSize().x) / 2;
        position.y = (getRendererHeight() - getSize().y) / 2;
    }

    bool handleKeyPress(SDL_KeyboardEvent& key) override {
        if(key.keysym.sym == SDLK_ESCAPE) {
            onClose();
            return true;
        }
        return Window::handleKeyPress(key);
    }

private:
    DuneBenchDialog(const std::string& selectedLabel, const std::string& selectedId)
        : Window(50, 50, 50, 50), benchCommand(duneBenchCommand(selectedId)) {
        const int width = std::min(std::max(getRendererWidth() - 60, 560), 760);
        const int height = std::min(std::max(getRendererHeight() - 60, 380), 470);
        setWindowWidget(&container);

        titleLabel.setText(_("DUNE BENCH"));
        titleLabel.setTextFontSize(20);
        titleLabel.setAlignment(Alignment_HCenter);

        std::string body;
        body += _("Dune Bench scores how well an AI model plans a Dune City base and production across real headless "
                  "games (paused while the model thinks; QuantBot commands the army and harvesters).\n\n");
        body += _("Recommended first run: Lite (8 popular community maps ramping from Medium to Hard, Brutal, and "
                  "All against Atreides 1v4, with cross-game learning between each map). Use --tier standard for the "
                  "40-game leaderboard tier or --tier smoke for a quick 2-game setup check.\n\n");
#ifdef _WIN32
        body += _("1. Run via Docker (Windows / zero local compiler setup):\n");
        body += benchCommand + "\n\n";
#else
        if(!selectedLabel.empty()) {
            body += fmt::sprintf(_("1. Run Lite with your selected model (%s) in Terminal:\n"), selectedLabel);
        } else {
            body += _("1. Run Lite with a saved model in Terminal (select a model first to pre-fill --agent):\n");
        }
        body += benchCommand + "\n";
        body += _("   (Auto-downloads the verified prebuilt headless runtime when available; pass --engine and --model "
                  "directly to test OpenAI, Anthropic, Gemini, OpenRouter, Claude, Codex, ChatGPT, or Ollama.)\n\n");
#endif
        body += _("2. Or paste this prompt into Claude Code, Codex, or Gemini CLI:\n");
        body += std::string(kBenchAgentPrompt) + "\n\n";
        body += _("3. Submit your validated result.json to the public leaderboard at dunelegacy.com/dune-bench.html.");

        bodyText.setTextFontSize(12);
        bodyText.setText(body);

        feedbackLabel.setTextFontSize(12);
        feedbackLabel.setAlignment(Alignment_HCenter);

        copyCmdButton.setText(_("Copy command"));
        copyCmdButton.setOnClick([this]() { copyToClipboard(benchCommand, _("Copied Dune Bench command to clipboard.")); });
        copyPromptButton.setText(_("Copy AI prompt"));
        copyPromptButton.setOnClick([this]() { copyToClipboard(kBenchAgentPrompt, _("Copied AI assistant prompt to clipboard.")); });
        guideButton.setText(_("Open guide"));
        guideButton.setOnClick([this]() { openUrl(kBenchGuidePage); });
        boardButton.setText(_("Leaderboard"));
        boardButton.setOnClick([this]() { openUrl(kBenchBoardPage); });
        closeButton.setText(_("Close"));
        closeButton.setOnClick([this]() { onClose(); });

        const int pad = 16;
        const int inner = width - 2 * pad;
        container.addWidget(&titleLabel, Point(pad, 12), Point(inner, 28));
        container.addWidget(&bodyText, Point(pad, 46), Point(inner, height - 156));
        container.addWidget(&feedbackLabel, Point(pad, height - 104), Point(inner, 20));

        const int gap = 8;
        const int btnW = (inner - 3 * gap) / 4;
        const int row1Y = height - 78;
        container.addWidget(&copyCmdButton, Point(pad, row1Y), Point(btnW, 28));
        container.addWidget(&copyPromptButton, Point(pad + btnW + gap, row1Y), Point(btnW, 28));
        container.addWidget(&guideButton, Point(pad + 2 * (btnW + gap), row1Y), Point(btnW, 28));
        container.addWidget(&boardButton, Point(pad + 3 * (btnW + gap), row1Y), Point(inner - 3 * (btnW + gap), 28));

        const int closeW = 110;
        container.addWidget(&closeButton, Point((width - closeW) / 2, height - 42), Point(closeW, 28));
        closeButton.setActive();
        resize(width, height);
    }

    void copyToClipboard(const std::string& text, const std::string& successMessage) {
        if(SDL_SetClipboardText(text.c_str()) == 0) {
            feedbackLabel.setTextColor(COLOR_DEFAULT);
            feedbackLabel.setText(successMessage);
        } else {
            feedbackLabel.setTextColor(COLOR_RED);
            feedbackLabel.setText(fmt::sprintf(_("Could not copy to clipboard: %s"), SDL_GetError()));
        }
    }

    void openUrl(const char* url) {
        if(SDL_OpenURL(url) == 0) {
            feedbackLabel.setTextColor(COLOR_DEFAULT);
            feedbackLabel.setText(fmt::sprintf(_("Opened %s"), url));
        } else {
            feedbackLabel.setTextColor(COLOR_RED);
            feedbackLabel.setText(fmt::sprintf(_("Could not open %s: %s"), url, SDL_GetError()));
        }
    }

    void onClose() {
        Window* pParentWindow = dynamic_cast<Window*>(getParent());
        if(pParentWindow != nullptr) pParentWindow->closeChildWindow();
    }

    std::string     benchCommand;
    StaticContainer container;
    Label           titleLabel;
    TextView        bodyText;
    Label           feedbackLabel;
    TextButton      copyCmdButton;
    TextButton      copyPromptButton;
    TextButton      guideButton;
    TextButton      boardButton;
    TextButton      closeButton;
};

bool usesServer(const std::string& kind) { return kind == "local" || kind == "server"; }
bool usesKey(const std::string& kind) { return kind == "api" || kind == "server"; }

/// Printable ASCII except '"': what a name in Dune City Agents.ini may hold.
std::string nameCharacters() {
    std::string characters;
    for(char c = ' '; c <= '~'; ++c) {
        if(c != '"') characters += c;
    }
    return characters;
}

/// A reply's optional text: "" when it is missing or null.
std::string optionalText(const AgentSeat::Json& object, const std::string& key) {
    if(!object.has(key) || std::holds_alternative<std::nullptr_t>(object.at(key).value)) {
        return {};
    }
    return object.at(key).text();
}

std::vector<std::string> optionalTexts(const AgentSeat::Json& object, const std::string& key) {
    std::vector<std::string> texts;
    if(object.has(key)) {
        for(const auto& item : object.at(key).items()) texts.push_back(item.text());
    }
    return texts;
}

bool flag(const AgentSeat::Json& object, const std::string& key) {
    const bool* value = std::get_if<bool>(&object.at(key).value);
    if(value == nullptr) throw std::runtime_error("expected true or false: " + key);
    return *value;
}

/// Why a harness run gave no usable answer: the last line it wrote to stderr (where Python and
/// the macOS python3 stub without the Command Line Tools explain), else how it ended, else `reason`.
std::string failure(const AgentSeat::HarnessCall& call, const std::string& reason) {
    std::istringstream errors(call.errors());
    std::string last;
    for(std::string line; std::getline(errors, line);) {
        if(!trim(line).empty()) last = trim(line);
    }
    if(!last.empty()) return last;
    if(call.status() > 0) return fmt::sprintf(_("it exited with status %d"), call.status());
    if(call.status() < 0) return _("it was stopped");
    return reason;
}

/// The height a TextView `width` wide needs to show `text` without scrolling: it wraps the text
/// as TextView::resize does.
int textViewHeight(const std::string& text, int width, int fontSize) {
    GUIStyle& style = GUIStyle::getInstance();
    const auto lines = greedyWordWrap(text, width - style.getMinimumScrollBarArrowButtonSize().x - 4,
                                      [&style, fontSize](const std::string& line) {
                                          return style.getMinimumLabelSize(line, fontSize).x - 4;
                                      });
    return static_cast<int>(lines.size() * (style.getTextHeight(fontSize) + 2)) + 4;
}

/// ListBox keeps its scroll position when its entries are replaced: selecting the first entry
/// scrolls back to the top. Neither change is interactive.
void scrollToTop(ListBox& list) {
    if(list.getNumEntries() > 0) {
        list.setSelectedItem(0);
        list.setSelectedItem(-1);
    }
}

} // namespace

AIModelsMenu::AIModelsMenu() : MenuBase() {
    setBackground(pGFXManager->getUIGraphic(UI_MenuBackground));
    resize(getTextureSize(pGFXManager->getUIGraphic(UI_MenuBackground)));
    setWindowWidget(&windowWidget);

    titleLabel.setText(_("CONNECT YOUR AI"));
    titleLabel.setTextFontSize(22);
    titleLabel.setAlignment(Alignment_HCenter);
    introText.setTextFontSize(12);
    introText.setText(_("A language model can play a house: it plans buildings, production and upgrades while QuantBot "
                        "moves its army. Every decision is a call on your own plan or key.\n"
                        "1. Connect: on the right, sign in with a Claude or ChatGPT plan, or choose a provider such as "
                        "Google Gemini, OpenAI, Anthropic or OpenRouter and paste its API key (Gemini plans cannot be "
                        "used here: get a free key from Google AI Studio). Pick a model, then Test and add.\n"
                        "2. Play: select your model and press Play to watch it or play against it, or choose it as a "
                        "player in Custom Game, Random Skirmish or Civilization Wars. Press Dune Bench to score your "
                        "model across 8 popular community maps (Lite) or 40 maps (Standard)."));

    agentsTitle.setText(_("Your models"));
    agentsTitle.setTextFontSize(16);
    agentList.setOnSelectionChange([this](bool) { refreshControls(); });
    noAgentsLabel.setText(_("No models yet: add one on the right."));
    noAgentsLabel.setTextFontSize(12);
    noAgentsLabel.setAlignment(Alignment_HCenter);
    testButton.setText(_("Test"));
    testButton.setOnClick([this]() { onTest(); });
    removeButton.setText(_("Remove"));
    removeButton.setOnClick([this]() { onRemove(); });
    playButton.setText(_("Play"));
    playButton.setOnClick([this]() { onPlay(); });

    addTitle.setText(_("Add a model"));
    addTitle.setTextFontSize(16);
    providerLabel.setText(_("Provider"));
    serverLabel.setText(_("Server"));
    keyLabel.setText(_("API key"));
    modelLabel.setText(_("Model"));
    nameLabel.setText(_("Name"));
    accountLabel.setText(_("Account"));
    for(Label* label : {&agentsTitle, &addTitle, &providerLabel, &accountLabel, &serverLabel, &keyLabel, &modelLabel, &nameLabel}) {
        label->setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
    }
    providerDropDown.setNumVisibleEntries(10);
    providerDropDown.setOnSelectionChange([this](bool interactive) { if(interactive) onProviderChange(); });
    hintText.setTextFontSize(12);
    for(std::size_t i = 0; i < accountButtons.size(); ++i) {
        accountButtons[i].setOnClick([this, i]() { onAccountButton(i); });
    }
    serverTextBox.setForbiddenChars("\"");
    serverTextBox.setOnReturn([this]() { onListModels(); });
    keyTextBox.setMasked(true);
    keyTextBox.setOnReturn([this]() { onListModels(); });
    keyPageButton.setText(_("Get key"));
    keyPageButton.setOnClick([this]() {
        const Provider* provider = selectedProvider();
        if(provider != nullptr && SDL_OpenURL(provider->keyPage.c_str()) != 0) {
            showStatus(fmt::sprintf(_("Could not open %s: %s"), provider->keyPage, SDL_GetError()), true);
        }
    });
    modelTextBox.setForbiddenChars("\"");
    modelTextBox.setOnTextChange([this](bool interactive) {
        if(interactive) {
            modelFilter = trim(modelTextBox.getText());
            showModels();
        }
        updateName();
    });
    listButton.setText(_("List"));
    listButton.setOnClick([this]() { onListModels(); });
    modelList.setOnSelectionChange([this](bool interactive) {
        if(interactive && modelList.getSelectedIndex() >= 0) modelTextBox.setText(modelList.getSelectedEntry());
    });
    nameTextBox.setMaximumTextLength(kNameLength);
    nameTextBox.setAllowedChars(nameCharacters());
    nameTextBox.setOnTextChange([this](bool interactive) {
        if(interactive) nameEdited = !trim(nameTextBox.getText()).empty();
    });
    nameTextBox.setOnReturn([this]() { onAdd(); });
    addButton.setText(_("Test and add"));
    addButton.setOnClick([this]() { onAdd(); });

    statusText.setTextFontSize(12);
    backButton.setText(_("Back"));
    backButton.setOnClick([this]() { quit(); });
    benchButton.setText(_("Dune Bench"));
    benchButton.setOnClick([this]() { onBench(); });
    guideButton.setText(_("Setup guide"));
    guideButton.setOnClick([this]() {
        if(SDL_OpenURL(kGuidePage) != 0) {
            showStatus(fmt::sprintf(_("Could not open %s: %s"), kGuidePage, SDL_GetError()), true);
        }
    });

    layoutControls();
    start(Step::Load, "list", {}, {}, _("Loading..."));
}

AIModelsMenu::~AIModelsMenu() {
    // Leaving stops a running command. An add or a removal may have saved before it stopped, so
    // the AI player lists read the file again.
    if(call && (running == Step::Add || running == Step::Remove)) {
        call.reset();
        AgentSeat::reloadProfiles();
        PlayerFactory::reload();
    }
}

void AIModelsMenu::update() {
    if(call && call->poll()) finish();
    // Widget callbacks run while the container walks its children: the layout changes here.
    if(relayout) {
        relayout = false;
        layoutControls();
    }
}

void AIModelsMenu::onChildWindowClose(Window* pChildWindow) {
    auto* question = dynamic_cast<QstBox*>(pChildWindow);
    if(question == nullptr) return;
    const int pressed = question->getPressedButtonID();
    if(!removingID.empty()) {
        const std::string id = std::exchange(removingID, {});
        if(pressed == QSTBOX_BUTTON1) {
            start(Step::Remove, "remove", {id}, {}, fmt::sprintf(_("Removing %s..."), removingLabel));
        }
    } else if(!playingID.empty()) {
        // Escape closes the question without a choice.
        const std::string id = std::exchange(playingID, {});
        if(pressed == QSTBOX_BUTTON1 || pressed == QSTBOX_BUTTON2) play(id, playingLabel, pressed == QSTBOX_BUTTON1);
    }
}

void AIModelsMenu::layoutControls() {
    windowWidget.removeAllChildWidgets();
    const int width = getSize().x, height = getSize().y;
    const int w = std::min(width - 40, 960), x = (width - w) / 2;
    auto place = [this](Widget* widget, int x, int y, int width, int height) {
        windowWidget.addWidget(widget, Point(x,y), Point(width,height));
    };
    // Desert skins draw the original background's house crests (53x54, 11 px in) in the top
    // corners and the bottom-left one: the intro and the bottom rows stay beside them.
    const int crest = MenuTheme::isDesertUISkin() ? 11 + 53 + 6 : 0;
    const int introX = std::max(x, crest), introWidth = std::min(x + w, width - crest) - introX;
    const int introHeight = textViewHeight(introText.getText(), introWidth, 12);
    place(&titleLabel, x, 12, w, 30);
    place(&introText, introX, 46, introWidth, introHeight);

    // Two columns, the saved models on the left; the status line and Back below them.
    const int top = 46 + introHeight + 6, rowY = height - 110;
    const int leftWidth = (w - 16) * 2 / 5, rightX = x + leftWidth + 16, rightWidth = x + w - rightX;
    place(&agentsTitle, x, top, leftWidth, 22);
    place(&agentList, x, top + 26, leftWidth, rowY - 4 - (top + 26));
    place(&noAgentsLabel, x + 8, top + 34, leftWidth - 16, 40);
    const int buttonWidth = (leftWidth - 16) / 3;
    place(&testButton, x, rowY, buttonWidth, 28);
    place(&removeButton, x + buttonWidth + 8, rowY, buttonWidth, 28);
    place(&playButton, x + 2 * (buttonWidth + 8), rowY, leftWidth - 2 * (buttonWidth + 8), 28);

    // Only the rows the selected provider needs.
    const Provider* provider = selectedProvider();
    const std::string kind = provider != nullptr ? provider->kind : std::string();
    const int fieldX = rightX + 74, fieldWidth = x + w - fieldX;
    int y = top;
    place(&addTitle, rightX, y, rightWidth, 22);
    y += 26;
    place(&providerLabel, rightX, y, 70, 26);
    place(&providerDropDown, fieldX, y, fieldWidth, 26);
    y += 30;
    const int line = static_cast<int>(GUIStyle::getInstance().getTextHeight(12)) + 2;
    const int hintHeight = std::clamp(textViewHeight(hintText.getText(), rightWidth, 12), line + 4, 2 * line + 4);
    place(&hintText, rightX, y, rightWidth, hintHeight);
    y += hintHeight + 4;
    // A subscription's sign-in buttons, each as wide as its text in the 16 px lettering of a 26 px button
    // (getMinimumSize() is the 12 px text plus 12). Without room beside the label they take its place; with
    // too little room they narrow by one share, so their lettering stays one size.
    const std::size_t shown = provider != nullptr ? std::min(provider->buttons.size(), maxAccountButtons) : 0;
    if(shown > 0) {
        std::array<int, maxAccountButtons> widths{};
        const int gaps = 4 * static_cast<int>(shown - 1);
        int total = gaps;
        for(std::size_t i = 0; i < shown; ++i) {
            widths[i] = (accountButtons[i].getMinimumSize().x - 12) * 4 / 3 + 16;
            total += widths[i];
        }
        const bool labelled = total <= fieldWidth;
        if(labelled) place(&accountLabel, rightX, y, 70, 26);
        int buttonX = labelled ? fieldX : rightX;
        const int room = x + w - buttonX;
        for(std::size_t i = 0; i < shown; ++i) {
            const int span = total <= room ? widths[i] : widths[i] * (room - gaps) / (total - gaps);
            place(&accountButtons[i], buttonX, y, span, 26);
            buttonX += span + 4;
        }
        y += 30;
    }
    if(usesServer(kind)) {
        place(&serverLabel, rightX, y, 70, 26);
        place(&serverTextBox, fieldX, y, fieldWidth, 26);
        y += 30;
    }
    if(usesKey(kind)) {
        const bool keyPage = !provider->keyPage.empty();
        place(&keyLabel, rightX, y, 70, 26);
        place(&keyTextBox, fieldX, y, fieldWidth - (keyPage ? 76 : 0), 26);
        if(keyPage) place(&keyPageButton, x + w - 72, y, 72, 26);
        y += 30;
    }
    // A provider that lists no models names its own: there is nothing to ask for.
    const bool listed = provider == nullptr || provider->listsModels;
    place(&modelLabel, rightX, y, 70, 26);
    place(&modelTextBox, fieldX, y, fieldWidth - (listed ? 58 : 0), 26);
    if(listed) place(&listButton, x + w - 54, y, 54, 26);
    y += 30;
    place(&modelList, fieldX, y, fieldWidth, rowY - 4 - y);
    place(&nameLabel, rightX, rowY, 70, 28);
    place(&nameTextBox, fieldX, rowY, fieldWidth - 120, 28);
    place(&addButton, x + w - 116, rowY, 116, 28);

    const int bottomX = std::max(x, crest);
    place(&statusText, bottomX, height - 76, x + w - bottomX, 36);
    place(&backButton, bottomX, height - 34, 95, 28);
    place(&benchButton, x + w - 248, height - 34, 120, 28);
    place(&guideButton, x + w - 120, height - 34, 120, 28);
}

void AIModelsMenu::refreshControls() {
    // One command at a time: while one runs, nothing starts another.
    const bool idle = loaded && !call;
    const bool chosen = selectedAgent() != nullptr;
    testButton.setEnabled(idle && chosen);
    removeButton.setEnabled(idle && chosen);
    playButton.setEnabled(idle && chosen);
    providerDropDown.setEnabled(idle && !providers.empty());
    listButton.setEnabled(idle);
    for(std::size_t i = 0; i < accountButtons.size(); ++i) {
        // While a sign-in waits on the browser, its button cancels it.
        accountButtons[i].setEnabled(idle || (running == Step::SignIn && i == accountButton));
    }
    addButton.setEnabled(idle && selectedProvider() != nullptr);
    for(Widget* widget : std::initializer_list<Widget*>{&serverTextBox, &keyTextBox, &keyPageButton, &modelTextBox, &modelList, &nameTextBox}) {
        widget->setEnabled(loaded);
    }
    noAgentsLabel.setVisible(loaded && agents.empty());
}

void AIModelsMenu::showStatus(const std::string& text, bool error) {
    statusText.setTextColor(error ? COLOR_RED : COLOR_DEFAULT);
    statusText.setText(text);
}

void AIModelsMenu::start(Step step, const std::string& command, std::vector<std::string> arguments,
                         const std::string& input, const std::string& progress) {
    arguments.push_back("--json");
    call = std::make_unique<AgentSeat::HarnessCall>(command, arguments, input);
    running = step;
    if(!progress.empty()) showStatus(progress, false);
    refreshControls();
}

void AIModelsMenu::finish() {
    const std::unique_ptr<AgentSeat::HarnessCall> finished = std::move(call);
    const Step step = std::exchange(running, Step::None);
    std::string problem;    // why the run gave no usable answer
    try {
        const AgentSeat::Json reply = AgentSeat::Json::parse(finished->output());
        if(reply.has("error")) {
            showStatus(reply.at("error").text(), true);
        } else if(finished->status() != 0 && step != Step::Test) {
            problem = failure(*finished, {});
        } else {
            // `test` exits with 1 when the model did not answer; its results say so.
            answered(step, reply);
        }
    } catch(const std::exception& error) {
        problem = failure(*finished, error.what());
    }
    if(!problem.empty()) showStatus(_("Could not run the AI setup: ") + problem, true);
    // A sign-in's button stops being Cancel; after an error the provider shows as it was.
    if(step == Step::SignIn || step == Step::Account) showProviderState();
    refreshControls();
}

void AIModelsMenu::answered(Step step, const AgentSeat::Json& reply) {
    switch(step) {
        case Step::Load:
        case Step::Refresh: {
            std::vector<Provider> offered = readProviders(reply.at("providers"));
            std::vector<Agent> saved = readAgents(reply.at("agents"));
            const Agent* agent = selectedAgent();
            const std::string selected = agent != nullptr ? agent->id : std::string();
            showAgents(std::move(saved), selected);
            loaded = true;
            if(step == Step::Load) showStatus({}, false);
            if(showProviders(std::move(offered))) {
                // The form stays as the player left it; the provider's key state, sign-in and hint may not.
                showProviderState();
            } else {
                onProviderChange();
            }
            break;
        }
        case Step::Models: {
            std::vector<std::string> offered;
            for(const auto& model : reply.at("models").items()) offered.push_back(model.text());
            models = std::move(offered);
            showModels();
            showStatus(models.empty() ? _("No models listed: type the model's name.")
                                      : fmt::sprintf(_("%d models: pick one or type its name."), static_cast<int>(models.size())), false);
            break;
        }
        case Step::Add: {
            const AgentSeat::Json& agent = reply.at("agent");
            const std::string id = agent.at("id").text(), label = agent.at("label").text();
            const std::string detail = optionalText(reply, "detail");
            std::vector<Agent> saved = readAgents(reply.at("agents"));
            showAgents(std::move(saved), id);
            AgentSeat::reloadProfiles();
            PlayerFactory::reload();
            // Ready for the next model. A typed key is saved now: it leaves the screen.
            keyTextBox.setText("");
            nameEdited = false;
            modelFilter.clear();
            modelTextBox.setText("");
            showModels();
            updateName();
            showStatus(detail.empty() ? fmt::sprintf(_("Added %s. Choose it in a house's player list."), label)
                                      : fmt::sprintf(_("Added %s: %s. Choose it in a house's player list."), label, detail), false);
            // List again without a word: the provider's key state and hint follow what was saved.
            start(Step::Refresh, "list", {}, {}, {});
            break;
        }
        case Step::Test: {
            const auto& results = reply.at("results").items();
            if(results.empty()) throw std::runtime_error("no test result");
            const AgentSeat::Json& result = results.front();
            const std::string label = result.at("label").text(), detail = optionalText(result, "detail");
            if(flag(result, "ok")) showStatus(fmt::sprintf(_("%s works: %s."), label, detail), false);
            else showStatus(fmt::sprintf(_("%s did not answer: %s"), label, detail), true);
            break;
        }
        case Step::Remove: {
            std::vector<Agent> saved = readAgents(reply.at("agents"));
            showAgents(std::move(saved), {});
            AgentSeat::reloadProfiles();
            PlayerFactory::reload();
            showStatus(fmt::sprintf(_("Removed %s."), removingLabel), false);
            break;
        }
        case Step::SignIn:
        case Step::Account: {
            // A sign-in changes the subscription's buttons and whether its models may play.
            std::vector<Provider> offered = readProviders(reply.at("providers"));
            std::vector<Agent> saved = readAgents(reply.at("agents"));
            const Agent* agent = selectedAgent();
            const std::string selected = agent != nullptr ? agent->id : std::string();
            showAgents(std::move(saved), selected);
            showProviders(std::move(offered));
            onProviderChange();
            // Listing the models shows its own progress.
            if(!call) showStatus(optionalText(reply, "detail"), false);
            const std::string welcome = optionalText(reply, "welcome");
            if(!welcome.empty()) openWindow(MsgBox::create(welcome));
            break;
        }
        case Step::None:
            break;
    }
}

std::vector<AIModelsMenu::Provider> AIModelsMenu::readProviders(const AgentSeat::Json& list) {
    std::vector<Provider> offered;
    for(const auto& item : list.items()) {
        Provider provider;
        provider.kind = item.at("kind").text();
        // `command` providers are for scripts; a program is offered once it is installed.
        const bool known = provider.kind == "subscription" || provider.kind == "api" || usesServer(provider.kind)
                           || provider.kind == "program";
        if(!known || (provider.kind == "program" && item.has("available") && !flag(item, "available"))) continue;
        provider.id = item.at("id").text();
        provider.name = item.at("name").text();
        provider.key = optionalText(item, "key");
        provider.keyPage = optionalText(item, "key_page");
        provider.baseURL = optionalText(item, "base_url");
        provider.hint = optionalText(item, "hint");
        provider.stem = optionalText(item, "stem");
        provider.models = optionalTexts(item, "models");
        provider.listsModels = item.has("lists_models") && flag(item, "lists_models");
        if(item.has("account")) {
            const AgentSeat::Json& account = item.at("account");
            provider.ready = flag(account, "ready");
            for(const auto& entry : account.at("buttons").items()) {
                if(provider.buttons.size() == maxAccountButtons) break;
                AccountButton button;
                button.label = entry.at("label").text();
                button.url = optionalText(entry, "url");
                button.run = optionalTexts(entry, "run");
                button.progress = optionalText(entry, "progress");
                provider.buttons.push_back(std::move(button));
            }
        }
        offered.push_back(std::move(provider));
    }
    return offered;
}

std::vector<AIModelsMenu::Agent> AIModelsMenu::readAgents(const AgentSeat::Json& list) {
    std::vector<Agent> saved;
    for(const auto& item : list.items()) {
        Agent agent;
        agent.id = item.at("id").text();
        agent.label = item.at("label").text();
        agent.summary = optionalText(item, "summary");
        agent.problems = optionalTexts(item, "problems");
        saved.push_back(std::move(agent));
    }
    return saved;
}

bool AIModelsMenu::showProviders(std::vector<Provider> offered) {
    const Provider* provider = selectedProvider();
    const std::string chosen = provider != nullptr ? provider->id : std::string();
    providers = std::move(offered);
    providerDropDown.clearAllEntries();
    int kept = -1;
    for(std::size_t i = 0; i < providers.size(); ++i) {
        providerDropDown.addEntry(providers[i].name, static_cast<int>(i));
        if(provider != nullptr && providers[i].id == chosen) kept = static_cast<int>(i);
    }
    providerDropDown.setSelectedItem(kept >= 0 ? kept : (providers.empty() ? -1 : 0));
    return kept >= 0;
}

void AIModelsMenu::showAgents(std::vector<Agent> saved, const std::string& select) {
    agents = std::move(saved);
    agentList.clearAllEntries();
    int selected = -1;
    for(std::size_t i = 0; i < agents.size(); ++i) {
        const Agent& agent = agents[i];
        std::string row = agent.label;
        if(!agent.problems.empty()) {
            std::string problems;
            for(const auto& problem : agent.problems) problems += (problems.empty() ? "" : "; ") + problem;
            row = fmt::sprintf(_("%s (problem: %s)"), agent.label, problems);
        } else if(!agent.summary.empty()) {
            row += " - " + agent.summary;
        }
        agentList.addEntry(row);
        if(agent.id == select) selected = static_cast<int>(i);
    }
    scrollToTop(agentList);
    if(selected >= 0) agentList.setSelectedItem(selected);
}

void AIModelsMenu::showModels() {
    modelList.clearAllEntries();
    const std::string filter = strToLower(modelFilter);
    for(const auto& model : models) {
        if(filter.empty() || strToLower(model).find(filter) != std::string::npos) modelList.addEntry(model);
    }
    scrollToTop(modelList);
}

void AIModelsMenu::showProviderState() {
    const Provider* provider = selectedProvider();
    hintText.setText(provider != nullptr ? provider->hint : std::string());
    const std::size_t shown = provider != nullptr ? std::min(provider->buttons.size(), maxAccountButtons) : 0;
    for(std::size_t i = 0; i < shown; ++i) {
        accountButtons[i].setText(running == Step::SignIn && i == accountButton ? _("Cancel") : provider->buttons[i].label);
    }
    relayout = true;
}

std::string AIModelsMenu::signInFirst(const Provider& provider) {
    return provider.buttons.empty() ? provider.hint : fmt::sprintf(_("%s first."), provider.buttons.front().label);
}

void AIModelsMenu::updateName() {
    const Provider* provider = selectedProvider();
    if(nameEdited || provider == nullptr) return;
    // The provider's stem, with the model once one is chosen; otherwise the model's last part.
    const std::string model = trim(modelTextBox.getText());
    std::string name;
    if(!provider->stem.empty()) name = model.empty() ? provider->stem : provider->stem + " " + model;
    else if(!model.empty() && model.back() != '/') name = model.substr(model.rfind('/') + 1);
    std::string allowed;
    for(const char c : name) {
        if(c >= ' ' && c <= '~' && c != '"') allowed += c;
    }
    nameTextBox.setText(trim(trim(allowed).substr(0, kNameLength)));
}

void AIModelsMenu::onProviderChange() {
    const Provider* provider = selectedProvider();
    const std::string kind = provider != nullptr ? provider->kind : std::string();
    // A typed key belongs to the provider it was typed for.
    keyTextBox.setText("");
    serverTextBox.setText(usesServer(kind) ? provider->baseURL : std::string());
    modelFilter.clear();
    modelTextBox.setText("");
    // A provider that lists no models names its own.
    models = provider != nullptr && !provider->listsModels ? provider->models : std::vector<std::string>();
    showModels();
    updateName();
    showProviderState();
    // What the last provider answered does not apply to this one.
    showStatus({}, false);
    // Ask for the models at once when nothing more is needed to reach the provider.
    const bool ready = (usesServer(kind) && !trim(serverTextBox.getText()).empty())
                       || (kind == "api" && (provider->key == "stored" || provider->key == "environment"))
                       || (kind == "subscription" && provider->listsModels && provider->ready);
    if(ready) onListModels();
}

void AIModelsMenu::onListModels() {
    const Provider* provider = selectedProvider();
    if(call || provider == nullptr || !provider->listsModels) return;
    if(!provider->ready) {
        showStatus(signInFirst(*provider), true);
        return;
    }
    const std::string server = usesServer(provider->kind) ? trim(serverTextBox.getText()) : std::string();
    const std::string key = usesKey(provider->kind) ? trim(keyTextBox.getText()) : std::string();
    if(provider->kind == "server" && server.empty()) {
        showStatus(_("Type the server's address first."), true);
        return;
    }
    if(provider->kind == "api" && provider->key == "none" && key.empty()) {
        showStatus(fmt::sprintf(_("Paste your %s API key first."), provider->name), true);
        return;
    }
    std::vector<std::string> arguments{provider->id};
    if(!server.empty()) arguments.push_back("--base-url=" + server);
    if(!key.empty()) arguments.push_back("--api-key-stdin");
    models.clear();
    showModels();
    start(Step::Models, "models", std::move(arguments), key.empty() ? std::string() : key + "\n",
          fmt::sprintf(_("Asking %s for its models..."), provider->name));
}

void AIModelsMenu::onAccountButton(std::size_t index) {
    if(running == Step::SignIn) {
        if(index != accountButton) return;
        // Stops the sign-in waiting on the browser, then reads what is saved: a sign-in finished there
        // just before may have been kept.
        call.reset();
        running = Step::None;
        showStatus(_("Sign-in cancelled."), false);
        start(Step::Refresh, "list", {}, {}, {});
        showProviderState();
        return;
    }
    const Provider* provider = selectedProvider();
    if(call || provider == nullptr || index >= provider->buttons.size()) return;
    const AccountButton& button = provider->buttons[index];
    if(!button.url.empty()) {
        if(SDL_OpenURL(button.url.c_str()) != 0) {
            showStatus(fmt::sprintf(_("Could not open %s: %s"), button.url, SDL_GetError()), true);
        }
    } else if(!button.run.empty()) {
        accountButton = index;
        start(button.run.front() == "login" ? Step::SignIn : Step::Account, button.run.front(),
              std::vector<std::string>(button.run.begin() + 1, button.run.end()), {}, button.progress);
        showProviderState();
    }
}

void AIModelsMenu::onAdd() {
    const Provider* provider = selectedProvider();
    if(call || provider == nullptr) return;
    const std::string model = trim(modelTextBox.getText()), label = trim(nameTextBox.getText());
    const std::string server = usesServer(provider->kind) ? trim(serverTextBox.getText()) : std::string();
    const std::string key = usesKey(provider->kind) ? trim(keyTextBox.getText()) : std::string();
    std::string problem;
    if(!provider->ready) problem = signInFirst(*provider);
    else if(model.empty() && provider->listsModels) problem = _("Choose a model: type its name or pick one from the list.");
    else if(provider->kind == "server" && server.empty()) problem = _("Type the server's address first.");
    else if(provider->kind == "api" && provider->key == "none" && key.empty()) problem = fmt::sprintf(_("Paste your %s API key first."), provider->name);
    else if(label.empty()) problem = _("Give the model a name.");
    if(!problem.empty()) {
        showStatus(problem, true);
        return;
    }
    // Values typed by the player follow '=': one starting with '-' is not taken for an option.
    std::vector<std::string> arguments{"--provider=" + provider->id, "--label=" + label};
    if(!model.empty()) arguments.push_back("--model=" + model);
    if(!server.empty()) arguments.push_back("--base-url=" + server);
    if(!key.empty()) arguments.push_back("--api-key-stdin");
    start(Step::Add, "add", std::move(arguments), key.empty() ? std::string() : key + "\n",
          fmt::sprintf(_("Asking %s for a test answer (up to a minute)..."), provider->name));
}

void AIModelsMenu::onTest() {
    const Agent* agent = selectedAgent();
    if(agent == nullptr) return;
    start(Step::Test, "test", {agent->id}, {}, fmt::sprintf(_("Asking %s for a test answer (up to a minute)..."), agent->label));
}

void AIModelsMenu::onRemove() {
    const Agent* agent = selectedAgent();
    if(agent == nullptr) return;
    removingID = agent->id;
    removingLabel = agent->label;
    openWindow(QstBox::create(fmt::sprintf(_("Remove %s? It is no longer offered as an AI player."), agent->label),
                              _("Remove"), _("Cancel"), QSTBOX_BUTTON2));
}

void AIModelsMenu::onPlay() {
    const Agent* agent = selectedAgent();
    if(agent == nullptr) return;
    if(!agent->problems.empty()) {
        std::string problems;
        for(const auto& problem : agent->problems) problems += (problems.empty() ? "" : "; ") + problem;
        showStatus(fmt::sprintf(_("%s cannot play yet: %s"), agent->label, problems), true);
        return;
    }
    playingID = agent->id;
    playingLabel = agent->label;
    openWindow(QstBox::create(fmt::sprintf(_("Play a Random Skirmish with %s: watch it play your house, or play against it yourself?"),
                                           agent->label),
                              _("Watch it"), _("Play against it"), QSTBOX_BUTTON1));
}

void AIModelsMenu::onBench() {
    const Agent* agent = selectedAgent();
    openWindow(DuneBenchDialog::create(agent != nullptr ? agent->label : std::string(),
                                       agent != nullptr ? agent->id : std::string()));
}

void AIModelsMenu::play(const std::string& id, const std::string& label, bool watch) {
    RandomSkirmishMenu skirmish;
    if(!skirmish.seatAI(AgentSeat::playerClass(id), watch)) {
        showStatus(fmt::sprintf(_("%s is not offered as an AI player: press Test, or add it again."), label), true);
        return;
    }
    showStatus({}, false);
    skirmish.showMenu();
}

const AIModelsMenu::Provider* AIModelsMenu::selectedProvider() const {
    const int index = providerDropDown.getSelectedIndex();
    return index >= 0 && index < static_cast<int>(providers.size()) ? &providers[index] : nullptr;
}

const AIModelsMenu::Agent* AIModelsMenu::selectedAgent() const {
    const int index = agentList.getSelectedIndex();
    return index >= 0 && index < static_cast<int>(agents.size()) ? &agents[index] : nullptr;
}
