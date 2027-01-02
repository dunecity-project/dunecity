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
#include <FileClasses/music/MusicPlayer.h>

#include <GUI/GUIStyle.h>
#include <GUI/MsgBox.h>
#include <GUI/QstBox.h>
#include <GUI/Window.h>

#include <globals.h>
#include <misc/MenuPalette.h>
#include <misc/format.h>
#include <misc/string_util.h>
#include <players/AgentJson.h>
#include <players/AgentSeatSystem.h>
#include <players/PlayerFactory.h>

#include <algorithm>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {

/// The longest name the harness saves.
constexpr int kNameLength = 32;
/// The setup guide, for players and the AI assistants that help them: docs/ai-models.md on the website.
constexpr char kGuidePage[] = "https://dunelegacy.com/ai-models.html";
constexpr char kBenchBoardPage[] = "https://dunelegacy.com/dune-bench.html#player-runs";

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

int optionalInt(const AgentSeat::Json& object, const std::string& key) {
    if(!object.has(key) || std::holds_alternative<std::nullptr_t>(object.at(key).value)) {
        return 0;
    }
    return object.at(key).integer();
}

bool optionalBool(const AgentSeat::Json& object, const std::string& key) {
    if(!object.has(key)) return false;
    const bool* value = std::get_if<bool>(&object.at(key).value);
    return value != nullptr && *value;
}

std::string joinProblems(const std::vector<std::string>& problems) {
    std::string text;
    for(const auto& problem : problems) text += (text.empty() ? "" : "; ") + problem;
    return text;
}

std::vector<AIModelsMenu::Agent> parseAgents(const AgentSeat::Json& list) {
    std::vector<AIModelsMenu::Agent> saved;
    for(const auto& item : list.items()) {
        AIModelsMenu::Agent agent;
        agent.id = item.at("id").text();
        agent.label = item.at("label").text();
        agent.summary = optionalText(item, "summary");
        if(item.has("problems")) {
            for(const auto& problem : item.at("problems").items()) agent.problems.push_back(problem.text());
        }
        saved.push_back(std::move(agent));
    }
    return saved;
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

/// What Play offers for a model. Each choice is a button with its explanation beside it.
class PlayChoiceWindow : public Window {
public:
    enum class Choice { Cancel, Watch, Against, BenchHeadless, BenchWatch };
    Choice choice = Choice::Cancel;

    static PlayChoiceWindow* create(const std::string& label) {
        auto* window = new PlayChoiceWindow(label);
        window->pAllocated = true;
        return window;
    }

    bool handleKeyPress(SDL_KeyboardEvent& key) override {
        if(key.keysym.sym != SDLK_ESCAPE) return Window::handleKeyPress(key);
        finish(Choice::Cancel);
        return true;
    }

private:
    static constexpr int kWidth = 600, kMargin = 20, kGap = 12, kButtonHeight = 28;

    explicit PlayChoiceWindow(const std::string& label) : Window(0, 0, 0, 0) {
        const int width = std::min(kWidth, getRendererWidth() - 20);
        struct Row { TextButton* button; Label* text; std::string caption, explanation; Choice choice; };
        const std::array<Row, 4> rows{{
            {&buttons[0], &texts[0], _("Watch it"), _("The AI plays your house and you watch."), Choice::Watch},
            {&buttons[1], &texts[1], _("Play against it"), _("The AI is your opponent."), Choice::Against},
            {&buttons[2], &texts[2], _("Headless"),
             _("No window opens. The game waits while the AI thinks, and several games run at once."), Choice::BenchHeadless},
            {&buttons[3], &texts[3], _("Watch AI play"),
             _("You watch one game after another at normal speed. The game does not wait for the AI."), Choice::BenchWatch},
        }};
        // One width and so one lettering size for all: the Modern skin's wide capitals take twice the 12 px text.
        int buttonWidth = 150;
        for(const Row& row : rows) {
            row.button->setText(row.caption);
            row.button->setOnClick([this, choice = row.choice]() { finish(choice); });
            buttonWidth = std::max(buttonWidth, std::min(row.button->getMinimumSize().x * 2 + 10, width * 2 / 5));
        }
        const int textX = kMargin + buttonWidth + kGap, textWidth = width - kMargin - textX;

        int y = 12;
        const auto place = [&](Widget* widget, int x, int widgetWidth, int height) {
            container.addWidget(widget, Point(x, y), Point(widgetWidth, height));
        };
        title.setText(fmt::sprintf(_("Play with %s"), label));
        title.setTextFontSize(20);
        title.setAlignment(Alignment_HCenter);
        place(&title, kMargin, width - 2 * kMargin, 28);
        y += 36;
        const auto addGroup = [&](Label& heading, const std::string& name, std::initializer_list<const Row*> group) {
            heading.setText(name);
            heading.setTextFontSize(16);
            place(&heading, kMargin, width - 2 * kMargin, 22);
            y += 26;
            for(const Row* row : group) {
                row->text->setText(row->explanation);
                row->text->setTextFontSize(12);
                const int height = std::max(kButtonHeight, labelHeight(row->explanation, textWidth));
                place(row->button, kMargin, buttonWidth, kButtonHeight);
                place(row->text, textX, textWidth, height);
                y += height + 6;
            }
            y += 8;
        };
        addGroup(skirmishTitle, _("Random Skirmish"), {&rows[0], &rows[1]});
        addGroup(benchTitle, _("Dune Bench: test how well it plays"), {&rows[2], &rows[3]});
        const std::string next = _("In Dune Bench you next choose a test: Lite, Medium or one map. Finished games go on the "
                                   "public leaderboard. Every decision uses your plan or API credit.");
        note.setText(next);
        note.setTextFontSize(12);
        const int noteHeight = labelHeight(next, width - 2 * kMargin);
        place(&note, kMargin, width - 2 * kMargin, noteHeight);
        y += noteHeight + 12;
        cancelButton.setText(_("Cancel"));
        cancelButton.setOnClick([this]() { finish(Choice::Cancel); });
        place(&cancelButton, (width - 120) / 2, 120, kButtonHeight);
        y += kButtonHeight + 12;

        setWindowWidget(&container);
        setCurrentPosition((getRendererWidth() - width) / 2, (getRendererHeight() - y) / 2, width, y);
        buttons[0].setActive();
    }

    /// The height a Label `width` wide needs for `text` in the 12 px lettering: it wraps the text as Label does.
    static int labelHeight(const std::string& text, int width) {
        GUIStyle& style = GUIStyle::getInstance();
        const auto lines = greedyWordWrap(text, width, [&style](const std::string& line) {
            return style.getMinimumLabelSize(line, 12).x - 4;
        });
        return static_cast<int>(lines.size()) * style.getMinimumLabelSize("A", 12).y;
    }

    void finish(Choice chosen) {
        choice = chosen;
        if(auto* parent = dynamic_cast<Window*>(getParent())) parent->closeChildWindow();
    }

    StaticContainer container;
    Label title, skirmishTitle, benchTitle, note;
    std::array<TextButton, 4> buttons;
    std::array<Label, 4> texts;
    TextButton cancelButton;
};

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
                        "moves its army. Every decision uses your own plan or API key.\n"
                        "1. Connect: on the right, sign in with a Claude, ChatGPT or Google Antigravity plan, or choose "
                        "a provider and paste its API key. Pick a model, then Test and add.\n"
                        "2. Play: select your model on the left and press Play to watch it or play against it. Custom "
                        "Game, Random Skirmish and Civilization Wars offer it too. Difficulty sets its reasoning level.\n"
                        "3. Dune Bench tests how well it plays: press Play, then Headless (no window, and the game waits "
                        "while the AI thinks) or Watch AI play (in a window at normal speed). Finished games go on the "
                        "public leaderboard."));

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
    benchButton.setOnClick([this]() { onBench(false); });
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
    if(const auto* window = dynamic_cast<PlayChoiceWindow*>(pChildWindow)) {
        using Choice = PlayChoiceWindow::Choice;
        switch(window->choice) {
            case Choice::Watch:         play(playingID, playingLabel, true);    break;
            case Choice::Against:       play(playingID, playingLabel, false);   break;
            case Choice::BenchHeadless: onBench(false);                         break;
            case Choice::BenchWatch:    onBench(true);                          break;
            case Choice::Cancel:                                                break;
        }
    } else if(const auto* question = dynamic_cast<QstBox*>(pChildWindow)) {
        if(question->getPressedButtonID() == QSTBOX_BUTTON1) {
            start(Step::Remove, "remove", {removingID}, {}, fmt::sprintf(_("Removing %s..."), removingLabel));
        }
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
    const int rowY = height - 110;
    const int leftWidth = (w - 16) * 2 / 5, rightX = x + leftWidth + 16, rightWidth = x + w - rightX;

    // Only the rows the selected provider needs. In a small window the intro leaves them room, with two
    // entries of the model list, and scrolls.
    const Provider* provider = selectedProvider();
    const std::string kind = provider != nullptr ? provider->kind : std::string();
    const std::size_t shown = provider != nullptr ? std::min(provider->buttons.size(), maxAccountButtons) : 0;
    const int line = static_cast<int>(GUIStyle::getInstance().getTextHeight(12)) + 2;
    const int hintHeight = std::clamp(textViewHeight(hintText.getText(), rightWidth, 12), line + 4, 2 * line + 4);
    const int optionalRows = (shown > 0 ? 1 : 0) + (usesServer(kind) ? 1 : 0) + (usesKey(kind) ? 1 : 0);
    const int formHeight = 26 + 30 + hintHeight + 4 + 30 * optionalRows + 30 + 44 + 4;
    const int introHeight = std::min(textViewHeight(introText.getText(), introWidth, 12),
                                     std::max(rowY - formHeight - 52, 2 * line + 4));
    place(&titleLabel, x, 12, w, 30);
    place(&introText, introX, 46, introWidth, introHeight);

    // Two columns, the saved models on the left; the status line and Back below them.
    const int top = 46 + introHeight + 6;
    place(&agentsTitle, x, top, leftWidth, 22);
    place(&agentList, x, top + 26, leftWidth, rowY - 4 - (top + 26));
    place(&noAgentsLabel, x + 8, top + 34, leftWidth - 16, 40);
    const int buttonWidth = (leftWidth - 16) / 3;
    place(&testButton, x, rowY, buttonWidth, 28);
    place(&removeButton, x + buttonWidth + 8, rowY, buttonWidth, 28);
    place(&playButton, x + 2 * (buttonWidth + 8), rowY, leftWidth - 2 * (buttonWidth + 8), 28);

    const int fieldX = rightX + 74, fieldWidth = x + w - fieldX;
    int y = top;
    place(&addTitle, rightX, y, rightWidth, 22);
    y += 26;
    place(&providerLabel, rightX, y, 70, 26);
    place(&providerDropDown, fieldX, y, fieldWidth, 26);
    y += 30;
    place(&hintText, rightX, y, rightWidth, hintHeight);
    y += hintHeight + 4;
    // A subscription's sign-in buttons, each as wide as its text in the 16 px lettering of a 26 px button
    // (getMinimumSize() is the 12 px text plus 12). Without room beside the label they take its place; with
    // too little room they narrow by one share, so their lettering stays one size.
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
    benchButton.setEnabled(idle);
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
            // A subscription may have expired since the form loaded. Keep the error and the draft.
            const Provider* provider = selectedProvider();
            if((step == Step::Add || step == Step::Models) && provider && provider->kind == "subscription")
                start(Step::Refresh, "list", {}, {}, {});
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
            else {
                showStatus(fmt::sprintf(_("%s did not answer: %s"), label, detail), true);
                start(Step::Refresh, "list", {}, {}, {});
            }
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
            // A fixed model list is independent of the account. Keep the player's model and name.
            if(showProviders(std::move(offered)) && !selectedProvider()->listsModels) showProviderState();
            else onProviderChange();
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
    return parseAgents(list);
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
    openWindow(PlayChoiceWindow::create(agent->label));
}

void AIModelsMenu::onBench(bool live) {
    if(call) return;
    const Agent* agent = selectedAgent();
    DuneBenchMenu bench(agents, agent != nullptr ? agent->id : std::string(), live);
    bench.showMenu();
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

// ---- DuneBenchMenu -----------------------------------------------------------------------------

namespace {

constexpr Uint32 kPollMs = 5000, kLivePollMs = 2000;
/// What one answer takes most models, orders and thinking together.
constexpr int kSecondsPerAnswer = 25;

std::string levelName(const std::string& level) {
    return level == "easiest" ? _("Easiest") : level == "easy" ? _("Easy") : level == "medium" ? _("Medium")
         : level == "hard" ? _("Hard") : _("Brutal");
}

std::string duration(int answersFrom, int answersTo) {
    const int from = answersFrom * kSecondsPerAnswer / 60, to = answersTo * kSecondsPerAnswer / 60;
    return to < 100 ? fmt::sprintf(_("%d to %d minutes"), (from + 2) / 5 * 5, (to + 2) / 5 * 5)
                    : fmt::sprintf(_("%d to %d hours"), std::max(1, (from + 30) / 60), (to + 30) / 60);
}

} // namespace

DuneBenchMenu::DuneBenchMenu(std::vector<AIModelsMenu::Agent> initialAgents, std::string preselectId, bool live)
    : MenuBase(), preferredId(std::move(preselectId)) {
    setBackground(pGFXManager->getUIGraphic(UI_MenuBackground));
    resize(getTextureSize(pGFXManager->getUIGraphic(UI_MenuBackground)));
    setWindowWidget(&windowWidget);

    titleLabel.setText(_("DUNE BENCH"));
    titleLabel.setTextFontSize(22);
    titleLabel.setAlignment(Alignment_HCenter);
    introText.setTextFontSize(12);
    introText.setText(_("Select an AI and a test, choose Headless or Watch AI play, then press Run. The AI builds the base, "
                        "QuantBot commands the army. A test uses your plan or API credit. It keeps running when you close "
                        "this screen or the game."));

    agentsTitle.setText(_("Select an AI"));
    agentsTitle.setTextFontSize(16);
    agentList.setOnSelectionChange([this](bool interactive) {
        if(interactive) {
            userSelected = true;
            const AIModelsMenu::Agent* agent = selectedAgent();
            if(const Run now = agent != nullptr ? running(agent->id) : Run{}) select(now);
        }
        refreshSelection();
    });
    noAgentsLabel.setText(_("No AI models yet. Press Back to add one."));
    noAgentsLabel.setTextFontSize(12);
    noAgentsLabel.setAlignment(Alignment_HCenter);

    testTitle.setText(_("Test"));
    testTitle.setTextFontSize(16);
    testDropDown.setOnSelectionChange([this](bool) { refreshSelection(); });
    waitsButton.setText(_("Headless"));
    liveButton.setText(_("Watch AI play"));
    paceButtons.registerRadioButtons(2, &waitsButton, &liveButton);
    (live ? liveButton : waitsButton).setChecked(true);
    for(RadioButton* button : {&waitsButton, &liveButton}) button->setOnClick([this]() { refreshSelection(); });
    testText.setTextFontSize(12);
    nameLabel.setText(_("Player name"));
    nameTextBox.setMaximumTextLength(kNameLength);
    nameTextBox.setAllowedChars(nameCharacters());
    nameTextBox.setText(trim(settings.general.playerName).substr(0, kNameLength));
    nameTextBox.setOnTextChange([this](bool) { refreshSelection(); });
    nameHint.setTextFontSize(12);
    nameHint.setText(_("Finished games go on the public leaderboard under this name. Empty: they are not sent."));
    shareCheckbox.setText(_("Also send what the AI says about the game"));
    shareCheckbox.setTooltipText(_("What the AI lacked or would improve. Only the makers of Dune City read it; it is not published."));
    shareCheckbox.setChecked(true);
    statusText.setTextFontSize(12);

    for(Label* label : {&agentsTitle, &testTitle, &nameLabel}) {
        label->setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter));
    }

    runButton.setOnClick([this]() { pressRun(); });

    backButton.setText(_("Back"));
    backButton.setOnClick([this]() { quit(); });
    boardButton.setText(_("Leaderboard"));
    boardButton.setOnClick([this]() {
        if(SDL_OpenURL(kBenchBoardPage) != 0) {
            showStatus(fmt::sprintf(_("Could not open %s: %s"), kBenchBoardPage, SDL_GetError()), true);
        }
    });

    layoutControls();
    showAgents(std::move(initialAgents), preferredId);
    refreshSelection();
    pollAll();
}

DuneBenchMenu::~DuneBenchMenu() {
    if(musicStopped) musicPlayer->setMusic(true, MUSIC_MENU);
}

void DuneBenchMenu::layoutControls() {
    windowWidget.removeAllChildWidgets();
    const int width = getSize().x, height = getSize().y;
    const int w = std::min(width - 40, 960), x = (width - w) / 2;
    auto place = [this](Widget* widget, int px, int py, int pw, int ph) {
        windowWidget.addWidget(widget, Point(px, py), Point(pw, ph));
    };
    const int crest = MenuTheme::isDesertUISkin() ? 11 + 53 + 6 : 0;
    const int introX = std::max(x, crest), introWidth = std::min(x + w, width - crest) - introX;
    const int introHeight = textViewHeight(introText.getText(), introWidth, 12);
    place(&titleLabel, x, 12, w, 30);
    place(&introText, introX, 46, introWidth, introHeight);

    const int top = 46 + introHeight + 10;
    const int bottomY = height - 34;
    const int actionY = bottomY - 38;
    const int leftWidth = (w - 16) * 11 / 24;
    const int rightX = x + leftWidth + 16;
    const int rightWidth = x + w - rightX;

    place(&agentsTitle, x, top, leftWidth, 26);
    place(&agentList, x, top + 30, leftWidth, bottomY - 10 - (top + 30));
    place(&noAgentsLabel, x + 8, top + 44, leftWidth - 16, 44);

    const int line = static_cast<int>(GUIStyle::getInstance().getTextHeight(12)) + 2;
    constexpr int testWidth = 60, labelWidth = 104;
    int y = top;
    place(&testTitle, rightX, y, testWidth, 26);
    place(&testDropDown, rightX + testWidth + 4, y, rightWidth - testWidth - 4, 26);
    y += 30;
    const int paceWidth = std::max(waitsButton.getMinimumSize().x, liveButton.getMinimumSize().x);
    place(&waitsButton, rightX, y, paceWidth, 22);
    place(&liveButton, rightX + std::max(rightWidth / 2, paceWidth + 4), y, paceWidth, 22);
    y += 26;
    // The longest description needs five lines in the narrowest window.
    const int testHeight = (rightWidth < 400 ? 5 : 3) * line + 6;
    place(&testText, rightX, y, rightWidth, testHeight);
    y += testHeight + 6;
    place(&nameLabel, rightX, y, labelWidth, 26);
    place(&nameTextBox, rightX + labelWidth + 4, y, rightWidth - labelWidth - 4, 26);
    y += 30;
    const int hintHeight = std::clamp(textViewHeight(nameHint.getText(), rightWidth, 12), line + 4, 3 * line + 6);
    place(&nameHint, rightX, y, rightWidth, hintHeight);
    y += hintHeight + 2;
    place(&shareCheckbox, rightX, y, std::min(rightWidth, shareCheckbox.getMinimumSize().x), 22);
    y += 26;
    place(&statusText, rightX, y, rightWidth, std::max(34, actionY - 8 - y));
    place(&runButton, rightX, actionY, rightWidth, 28);

    const int bottomX = std::max(x, crest);
    place(&backButton, bottomX, bottomY, 95, 28);
    place(&boardButton, x + w - 140, bottomY, 140, 28);
}

void DuneBenchMenu::update() {
    if(call && call->poll()) finish();
    if(!call && SDL_GetTicks() - lastPoll >= (liveStarted ? kLivePollMs : kPollMs)) pollAll();
}

DuneBenchMenu::BenchStatus DuneBenchMenu::readStatus(const AgentSeat::Json& object) {
    BenchStatus status;
    status.state = optionalText(object, "state");
    if(status.state.empty()) status.state = "none";
    if(status.state == "none") return status;
    status.played = optionalInt(object, "played");
    status.total = optionalInt(object, "total");
    status.wins = optionalInt(object, "wins");
    status.losses = optionalInt(object, "losses");
    status.draws = optionalInt(object, "draws");
    status.submitted = optionalBool(object, "submitted");
    status.window = optionalInt(object, "window");
    status.message = optionalText(object, "message");
    for(const char* list : {"games", "playing"}) {
        if(!object.has(list)) continue;
        for(const auto& item : object.at(list).items()) {
            const bool counted = item.has("minutes") && !std::holds_alternative<std::nullptr_t>(item.at("minutes").value);
            status.games.push_back({item.at("id").text(), optionalText(item, "outcome"), counted ? item.at("minutes").integer() : -1,
                                    optionalInt(item, "place"), optionalInt(item, "houses")});
        }
    }
    return status;
}

std::vector<DuneBenchMenu::Test> DuneBenchMenu::readTests(const AgentSeat::Json& list) {
    std::vector<Test> offered;
    for(const auto& item : list.items()) {
        Test test;
        test.id = item.at("id").text();
        test.name = item.at("name").text();
        test.level = optionalText(item, "level");
        test.enemies = optionalInt(item, "enemies");
        test.opponent = optionalText(item, "opponent");
        test.allied = optionalBool(item, "allied");
        test.games = optionalTexts(item, "games");
        const auto& answers = item.at("answers").items();
        test.answersFrom = answers.at(0).integer();
        test.answersTo = answers.at(1).integer();
        test.minutes = item.at("minutes").integer();
        offered.push_back(std::move(test));
    }
    return offered;
}

void DuneBenchMenu::pollAll() {
    if(call) return;
    lastPoll = SDL_GetTicks();
    action = Action::StatusAll;
    actionAgentId.clear();
    call = std::make_unique<AgentSeat::HarnessCall>("bench", std::vector<std::string>{"--json", "--status"});
}

/// The button runs, submits or stops.
void DuneBenchMenu::pressRun() {
    const AIModelsMenu::Agent* agent = selectedAgent();
    const Run run = selectedRun();
    if(agent == nullptr || !run || !statusesLoaded) return;
    if(action == Action::Start || action == Action::Stop) return;
    const Run now = running(agent->id);
    if(!now && !agent->problems.empty()) return;
    // A status poll in flight only reads: the button answers at once.
    call.reset();
    lastPoll = SDL_GetTicks();
    action = now ? Action::Stop : Action::Start;
    actionAgentId = agent->id;
    actionErrors.erase(agent->id);
    std::vector<std::string> arguments{"--json", "--agent=" + agent->id, "--tier=" + (now ? now : run).test->id};
    if((now ? now : run).live) arguments.push_back("--live");
    if(now) {
        arguments.push_back("--stop");
    } else {
        const std::string playerName = trim(nameTextBox.getText());
        const BenchStatus status = statusOf(agent->id, run);
        const bool submit = status.state == "finished" && !status.submitted && !playerName.empty();
        arguments.insert(arguments.end(), {"--name=" + playerName, "--background",
                                           shareCheckbox.isChecked() ? "--share-feedback" : "--no-share-feedback"});
        if(status.state == "finished" && !submit) arguments.push_back("--again");
        liveStarted = liveStarted || run.live;
    }
    call = std::make_unique<AgentSeat::HarnessCall>("bench", arguments);
    refreshSelection();
}

void DuneBenchMenu::finish() {
    const std::unique_ptr<AgentSeat::HarnessCall> finished = std::move(call);
    const Action completed = std::exchange(action, Action::None);
    const std::string targetId = std::exchange(actionAgentId, {});
    lastPoll = SDL_GetTicks();

    try {
        const AgentSeat::Json reply = AgentSeat::Json::parse(finished->output());
        if(reply.has("error")) throw std::runtime_error(reply.at("error").text());
        if(completed == Action::StatusAll) {
            std::vector<AIModelsMenu::Agent> saved = parseAgents(reply.at("agents"));
            std::map<std::string, Statuses> fresh;
            for(const auto& [agentId, byTest] : std::get<AgentSeat::Json::Object>(reply.at("statuses").value)) {
                for(const auto& [testId, status] : std::get<AgentSeat::Json::Object>(byTest.value)) {
                    fresh[agentId][testId] = readStatus(status);
                }
            }
            const bool firstLoad = !std::exchange(statusesLoaded, true);
            if(firstLoad) shareCheckbox.setChecked(optionalBool(reply, "share_feedback"));
            statuses = std::move(fresh);
            showTests(readTests(reply.at("tests")));
            const AIModelsMenu::Agent* current = selectedAgent();
            std::string keep = current != nullptr ? current->id : preferredId;
            if(firstLoad && !userSelected && preferredId.empty()) {
                for(const auto& agent : saved) {
                    if(!running(agent.id)) continue;
                    keep = agent.id;
                    break;
                }
            }
            showAgents(std::move(saved), keep);
            current = selectedAgent();
            if(const Run now = firstLoad && current != nullptr ? running(current->id) : Run{}) select(now);
            followLiveMatch();
        } else {
            lastPoll = 0;   // The reply is about one test: read them all right away.
        }
    } catch(const std::exception& error) {
        const std::string reason = failure(*finished, error.what());
        const AIModelsMenu::Agent* agent = selectedAgent();
        if(completed != Action::StatusAll) actionErrors[targetId] = reason;
        else if(agent != nullptr) actionErrors[agent->id] = reason;
        else noAgentsLabel.setText(reason);
        if(completed == Action::StatusAll) statusesLoaded = true;
    }
    refreshSelection();
}

/// A live match started here opened its window: bring that to the front once, and only while the player is
/// still in this game. The menu's music waits until the last window has closed.
void DuneBenchMenu::followLiveMatch() {
    int window = 0;
    for(const auto& [agentId, byTest] : statuses) {
        for(const auto& [run, status] : byTest) window = std::max(window, status.window);
    }
    if(window != 0 && window != shownWindow && liveStarted && AgentSeat::System::bringToFront(window)) shownWindow = window;
    if(window != 0 && musicPlayer->isMusicOn()) {
        musicPlayer->setMusic(false);
        musicStopped = true;
    } else if(window == 0 && std::exchange(musicStopped, false)) {
        musicPlayer->setMusic(true, MUSIC_MENU);
    }
}

void DuneBenchMenu::showAgents(std::vector<AIModelsMenu::Agent> saved, const std::string& preferred) {
    bool sameOrder = saved.size() == agents.size();
    for(std::size_t i = 0; sameOrder && i < saved.size(); ++i) {
        if(saved[i].id != agents[i].id) sameOrder = false;
    }
    agents = std::move(saved);
    if(sameOrder && agentList.getNumEntries() == static_cast<int>(agents.size())) {
        updateAgentRows();
        const AIModelsMenu::Agent* current = selectedAgent();
        for(std::size_t i = 0; i < agents.size(); ++i) {
            if(agents[i].id == preferred && current != &agents[i]) agentList.setSelectedItem(static_cast<int>(i));
        }
        return;
    }

    agentList.clearAllEntries();
    int selected = -1;
    int firstUsable = -1;
    for(std::size_t i = 0; i < agents.size(); ++i) {
        const auto& agent = agents[i];
        agentList.addEntry(formatAgentRow(agent));
        if(!preferred.empty() && agent.id == preferred) selected = static_cast<int>(i);
        if(firstUsable < 0 && agent.problems.empty()) firstUsable = static_cast<int>(i);
    }
    scrollToTop(agentList);
    const int pick = selected >= 0 ? selected : firstUsable >= 0 ? firstUsable : agents.empty() ? -1 : 0;
    if(pick >= 0) agentList.setSelectedItem(pick);
}

void DuneBenchMenu::showTests(std::vector<Test> offered) {
    const bool same = std::equal(tests.begin(), tests.end(), offered.begin(), offered.end(),
                                 [](const Test& a, const Test& b) { return a.id == b.id; });
    tests = std::move(offered);
    if(same || tests.empty()) return;
    testDropDown.clearAllEntries();
    for(const auto& test : tests) testDropDown.addEntry(title(test));
    testDropDown.setNumVisibleEntries(static_cast<int>(std::min<std::size_t>(tests.size(), 12)));
    testDropDown.setSelectedItem(0);
}

void DuneBenchMenu::updateAgentRows() {
    for(std::size_t i = 0; i < agents.size() && static_cast<int>(i) < agentList.getNumEntries(); ++i) {
        const std::string row = formatAgentRow(agents[i]);
        if(agentList.getEntry(static_cast<unsigned int>(i)) != row) {
            agentList.setEntry(static_cast<unsigned int>(i), row);
        }
    }
}

std::string DuneBenchMenu::formatAgentRow(const AIModelsMenu::Agent& agent) const {
    const Run run = selectedRun(), now = running(agent.id);
    if(now && !(now == run)) {
        const std::string named = fmt::sprintf(now.live ? _("%s [Running %s live]") : _("%s [Running %s]"), agent.label, now.test->name);
        // The smallest window has no room for a long map name.
        const int width = static_cast<int>(GUIStyle::getInstance().getTextWidth(named, 14)) + 8;
        return width <= agentList.getSize().x ? named : fmt::sprintf(_("%s [Running]"), agent.label);
    }
    const BenchStatus s = run ? statusOf(agent.id, run) : BenchStatus{};
    if(s.state == "running") {
        return s.total > 0 ? fmt::sprintf(_("%s [Running %d/%d]"), agent.label, s.played, s.total)
                           : fmt::sprintf(_("%s [Starting]"), agent.label);
    }
    if(s.state == "finished") {
        return fmt::sprintf(s.submitted ? _("%s [Submitted %dW-%dL-%dD]") : _("%s [Done %dW-%dL-%dD]"),
                            agent.label, s.wins, s.losses, s.draws);
    }
    if(s.state == "stopped" && s.played > 0) return fmt::sprintf(_("%s [Stopped %d/%d]"), agent.label, s.played, s.total);
    if(!agent.problems.empty()) return fmt::sprintf(_("%s (not ready)"), agent.label);
    return agent.label;
}

std::string DuneBenchMenu::title(const Test& test) const {
    return test.level.empty() ? fmt::sprintf(_("%s (%d games)"), test.name, static_cast<int>(test.games.size()))
                              : fmt::sprintf(_("%s (%d x %s)"), test.name, test.enemies, levelName(test.level));
}

std::string DuneBenchMenu::title(const Run& run) const {
    return run.live ? fmt::sprintf(_("%s, live"), title(*run.test)) : title(*run.test);
}

std::string DuneBenchMenu::describe(const Run& run) const {
    const Test& test = *run.test;
    const auto* kind = PlayerFactory::getByPlayerClass(test.opponent);
    const std::string opponent = kind != nullptr ? _(kind->getName()) : levelName(test.level);
    const std::string games = test.level.empty()
        ? fmt::sprintf(_("%d games against easy to brutal opponents."), static_cast<int>(test.games.size()))
        : test.enemies == 1 ? fmt::sprintf(_("One game against one opponent: %s."), opponent)
        : test.allied ? fmt::sprintf(_("One game against %d allied opponents: %s."), test.enemies, opponent)
                      : fmt::sprintf(_("One game against %d opponents: %s."), test.enemies, opponent);
    if(run.live) {
        return games + " " + fmt::sprintf(_("You watch each game in a window at normal speed, for %d minutes at most. It does not "
                                            "wait for the AI. Live games have their own leaderboard."), test.minutes);
    }
    if(test.level.empty()) {    // The longest game keeps three at once from taking a third of the time.
        return games + " " + fmt::sprintf(_("No window opens, and the game waits while the AI thinks. It is asked for orders about "
                                            "%d to %d times, which often takes %s with three games at once."),
                                          test.answersFrom, test.answersTo, duration(test.answersFrom / 2, test.answersTo / 2));
    }
    return games + " " + fmt::sprintf(_("No window opens, and the game waits while the AI thinks. It is asked for orders about "
                                        "%d to %d times, which often takes %s."),
                                      test.answersFrom, test.answersTo, duration(test.answersFrom, test.answersTo));
}

std::string DuneBenchMenu::gameLines(const BenchStatus& status) const {
    std::string lines;
    for(const auto& game : status.games) {
        const Test* test = findTest(game.id);
        const std::string name = test != nullptr ? title(*test) : game.id;
        lines += "\n" + (game.outcome == "won" ? fmt::sprintf(_("%s: won after %d min"), name, game.minutes)
                       : game.outcome == "lost" ? fmt::sprintf(_("%s: lost after %d min"), name, game.minutes)
                       : game.houses > 0 ? fmt::sprintf(_("%s: draw after %d min, place %d of %d"), name, game.minutes, game.place, game.houses)
                       : game.outcome == "time_limit" ? fmt::sprintf(_("%s: draw after %d min"), name, game.minutes)
                       : !game.outcome.empty() ? fmt::sprintf(_("%s: lost, no usable orders"), name)
                       : game.minutes >= 0 ? fmt::sprintf(_("%s: playing, %d min"), name, game.minutes)
                       : fmt::sprintf(_("%s: QuantBot plays it first, for comparison"), name));
    }
    return lines;
}

void DuneBenchMenu::showStatus(const std::string& text, bool error) {
    statusText.setTextColor(error ? COLOR_RED : COLOR_DEFAULT);
    if(statusText.getText() != text) statusText.setText(text);
}

void DuneBenchMenu::refreshSelection() {
    noAgentsLabel.setVisible(statusesLoaded && agents.empty());
    updateAgentRows();
    const AIModelsMenu::Agent* agent = selectedAgent();
    const Run run = selectedRun();
    const std::string description = run ? describe(run) : "";
    if(testText.getText() != description) testText.setText(description);

    const auto button = [this](const std::string& label, bool enabled) {
        runButton.setText(label);
        runButton.setEnabled(enabled);
    };
    if(!statusesLoaded) {
        showStatus(_("Loading AI models..."));
        return button(_("Run"), false);
    }
    if(agent == nullptr || !run) {
        showStatus(_("Add an AI model on the Connect Your AI screen first."));
        return button(_("Run"), false);
    }
    const Run now = running(agent->id);
    if((action == Action::Start || action == Action::Stop) && actionAgentId == agent->id) {
        const bool stopping = action == Action::Stop;
        showStatus(stopping ? _("Stopping Dune Bench...") : _("Starting Dune Bench..."));
        return button(stopping ? _("Stop") : _("Run"), false);
    }

    const BenchStatus status = statusOf(agent->id, now ? now : run);
    const std::string score = fmt::sprintf(_("%d won, %d lost, %d drawn"), status.wins, status.losses, status.draws);
    const bool submit = status.state == "finished" && !status.submitted && !trim(nameTextBox.getText()).empty();
    const auto problem = actionErrors.find(agent->id);
    if(problem != actionErrors.end()) {
        showStatus(problem->second, true);
    } else if(now) {
        std::string text = status.total == 0 ? std::string(_("Checking that your AI answers..."))
                                             : fmt::sprintf(_("%d of %d games done: %s."), status.played, status.total, score);
        if(!(now == run)) {
            text = fmt::sprintf(_("This AI is playing %s now. Stop it to start another test."), title(now)) + "\n" + text;
        }
        text += gameLines(status);
        if(now.live && status.window == 0 && status.total > 0) text += std::string("\n") + _("The game opens in its own window.");
        showStatus(text);
    } else if(!agent->problems.empty()) {
        showStatus(fmt::sprintf(_("Cannot benchmark this AI yet: %s"), joinProblems(agent->problems)), true);
    } else if(status.state == "none") {
        showStatus(_("Not played yet."));
    } else if(status.state == "finished") {
        const std::string text = status.submitted ? fmt::sprintf(_("Done and on the leaderboard: %s."), score)
                                                  : fmt::sprintf(_("Done, not on the leaderboard yet: %s."), score);
        showStatus(text + (status.message.empty() ? "" : "\n" + status.message) + gameLines(status), !status.message.empty());
    } else if(status.played == 0) {
        showStatus(status.message.empty() ? std::string(_("Stopped before the first game ended. It starts again when you run the test."))
                                          : std::string(_("Could not start:\n")) + status.message, !status.message.empty());
    } else {
        const std::string text = fmt::sprintf(_("Stopped after %d of %d games (%s). Run it again to play the others."),
                                              status.played, status.total, score);
        showStatus(text + (status.message.empty() ? "" : "\n" + status.message) + gameLines(status), !status.message.empty());
    }
    if(now) return button(_("Stop"), true);
    button(submit ? _("Submit") : _("Run"), agent->problems.empty());
}

const AIModelsMenu::Agent* DuneBenchMenu::selectedAgent() const {
    const int index = agentList.getSelectedIndex();
    return index >= 0 && index < static_cast<int>(agents.size()) ? &agents[index] : nullptr;
}

DuneBenchMenu::Run DuneBenchMenu::selectedRun() const {
    const int index = testDropDown.getSelectedIndex();
    return {index >= 0 && index < static_cast<int>(tests.size()) ? &tests[index] : nullptr, liveButton.isChecked()};
}

void DuneBenchMenu::select(const Run& run) {
    testDropDown.setSelectedItem(static_cast<int>(run.test - tests.data()));
    (run.live ? liveButton : waitsButton).setChecked(true);
}

const DuneBenchMenu::Test* DuneBenchMenu::findTest(const std::string& id) const {
    const auto found = std::find_if(tests.begin(), tests.end(), [&](const Test& test) { return test.id == id; });
    return found != tests.end() ? &*found : nullptr;
}

DuneBenchMenu::BenchStatus DuneBenchMenu::statusOf(const std::string& agentId, const Run& run) const {
    const auto agent = statuses.find(agentId);
    if(agent == statuses.end()) return {};
    const auto status = agent->second.find(run.key());
    return status != agent->second.end() ? status->second : BenchStatus{};
}

/// What this AI is playing now: one test at a time.
DuneBenchMenu::Run DuneBenchMenu::running(const std::string& agentId) const {
    for(const Test& test : tests) {
        for(const bool live : {false, true}) {
            if(const Run run{&test, live}; statusOf(agentId, run).state == "running") return run;
        }
    }
    return {};
}
