#ifndef LANGUAGEWINDOW_H
#define LANGUAGEWINDOW_H

#include <globals.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/TextManager.h>
#include <GUI/Label.h>
#include <GUI/StaticContainer.h>
#include <GUI/TextButton.h>
#include <GUI/Window.h>
#include <misc/WebRuntime.h>
#include <main.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

/// Lets the player pick one of the languages in data/locale, each under its own name.
class LanguageWindow final : public Window {
public:
    /// \param onChosen is called after another language has been saved; the caller restarts the menus.
    static LanguageWindow* create(std::function<void()> onChosen) {
        auto* window = new LanguageWindow(std::move(onChosen));
        window->pAllocated = true;
        return window;
    }

    /// Makes language the one to use, together with its recorded voices if it has any.
    static void select(const TextManager::Language& language) {
        settings.general.language = language.code;
        settings.audio.modVoices = language.recordedVoices;
    }

private:
    explicit LanguageWindow(std::function<void()> onChosen) : Window(0, 0, 50, 50), onChosen(std::move(onChosen)) {
        const auto languages = TextManager::getAvailableLanguages();
        constexpr int buttonHeight = 36, gap = 6, margin = 24, titleHeight = 40;
        const int maxRows = std::max(1, (getRendererHeight() - 2*margin - titleHeight - buttonHeight - 2*gap) / (buttonHeight + gap));
        const int count = static_cast<int>(languages.size());
        const int columns = std::max(1, (count + maxRows - 1) / maxRows);
        const int rows = (count + columns - 1) / columns;
        const int buttonWidth = columns == 1 ? 300 : 200;
        const int innerWidth = columns * buttonWidth + (columns - 1) * gap;
        const int width = innerWidth + 2*margin;
        const int height = 2*margin + titleHeight + rows * (buttonHeight + gap) + gap + buttonHeight;

        setWindowWidget(&content);
        setCurrentPosition((getRendererWidth() - width) / 2, (getRendererHeight() - height) / 2, width, height);
        title.setText(_("Language"));
        title.setTextFontSize(20);
        title.setAlignment(Alignment_HCenter);
        content.addWidget(&title, Point(margin, margin), Point(innerWidth, titleHeight - 8));
        for(int i = 0; i < count; ++i) {
            const auto& language = languages[i];
            auto button = std::make_unique<TextButton>();
            button->setText(language.name);
            button->setToggleButton(true);
            button->setToggleState(language.code == settings.general.language);
            button->setOnClick([this, language]() { choose(language); });
            content.addWidget(button.get(), Point(margin + (i / rows) * (buttonWidth + gap),
                                                  margin + titleHeight + (i % rows) * (buttonHeight + gap)),
                              Point(buttonWidth, buttonHeight));
            if(language.code == settings.general.language) button->setActive();
            buttons.push_back(std::move(button));
        }
        cancel.setText(_("Cancel"));
        cancel.setOnClick([this]() { close(); });
        content.addWidget(&cancel, Point(margin, height - margin - buttonHeight), Point(innerWidth, buttonHeight));
    }

    void choose(const TextManager::Language& language) {
        if(language.code == settings.general.language) {
            close();
            return;
        }
        select(language);
        const auto path = getConfigFilepath();
        INIFile config(path);
        config.setStringValue("General", "Language", settings.general.language);
        config.setStringValue("Audio", "Mod Voices", settings.audio.modVoices);
        if(!config.saveChangesTo(path)) SDL_Log("Warning: could not save the language");
        WebRuntime::syncPersistentFiles();
        const auto chosen = onChosen;
        close();
        chosen();
    }

    void close() {
        if(auto* parent = dynamic_cast<Window*>(getParent())) parent->closeChildWindow();
    }

    std::function<void()> onChosen;
    StaticContainer content;
    Label title;
    std::vector<std::unique_ptr<TextButton>> buttons;
    TextButton cancel;
};

#endif // LANGUAGEWINDOW_H
