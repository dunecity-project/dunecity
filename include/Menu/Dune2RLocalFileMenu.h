#ifndef DUNE2RLOCALFILEMENU_H
#define DUNE2RLOCALFILEMENU_H

#include <Menu/MenuBase.h>
#include <GUI/Label.h>
#include <GUI/ListBox.h>
#include <GUI/StaticContainer.h>
#include <GUI/TextBox.h>
#include <GUI/TextButton.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>
#include <globals.h>

#ifdef __ANDROID__
#include <SDL_system.h>
#endif

#include <algorithm>
#include <filesystem>
#include <vector>

// In-game local browser: no shell commands, native-dialog dependencies or uploads.
class Dune2RLocalFileMenu final : public MenuBase {
public:
    explicit Dune2RLocalFileMenu(const std::filesystem::path& initial, bool foldersOnly = false)
        : folderMode(foldersOnly) {
        auto* background = pGFXManager->getUIGraphic(UI_MenuBackground);
        setBackground(background);
        resize(getTextureSize(background));
        setWindowWidget(&container);
        const int width = std::min(600, getRendererWidth() - 20);
        const int height = std::min(440, getRendererHeight() - 20);
        const int x = (getRendererWidth() - width) / 2;
        const int y = (getRendererHeight() - height) / 2;
        title.setText(folderMode ? _("Export Classic PNG - choose folder") : _("Import Asset - local files"));
        title.setTextFontSize(20);
        container.addWidget(&title, Point(x + 12, y + 8), Point(width - 24, 28));
        container.addWidget(&pathBox, Point(x + 12, y + 44), Point(width - 108, 26));
        go.setText(_("OPEN"));
        go.setOnClick([this]() { openPath(std::filesystem::u8path(pathBox.getText())); });
        pathBox.setOnReturn([this]() { openPath(std::filesystem::u8path(pathBox.getText())); });
        container.addWidget(&go, Point(x + width - 88, y + 44), Point(76, 26));
        container.addWidget(&files, Point(x + 12, y + 80), Point(width - 24, height - 166));
        files.setOnSelectionChange([this](bool) {
            const int index = files.getSelectedEntryIntData();
            if(index >= 0 && index < static_cast<int>(entries.size()))
                pathBox.setText(entries[index].path.u8string());
        });
        files.setOnDoubleClick([this]() { openSelected(); });
        message.setTextFontSize(12);
        container.addWidget(&message, Point(x + 12, y + height - 80), Point(width - 24, 32));
        up.setText(_("UP"));
        up.setOnClick([this]() { openPath(directory.parent_path()); });
        choose.setText(folderMode ? _("SAVE HERE") : _("SELECT FILE"));
        choose.setOnClick([this]() { if(folderMode) chooseDirectory(); else openSelected(); });
        cancel.setText(_("CANCEL"));
        cancel.setOnClick([this]() { quit(); });
        container.addWidget(&up, Point(x + 12, y + height - 38), Point(100, 28));
        container.addWidget(&choose, Point(x + 124, y + height - 38), Point(160, 28));
        container.addWidget(&cancel, Point(x + width - 124, y + height - 38), Point(112, 28));
        std::error_code error;
        auto start = initial;
#ifdef __ANDROID__
        // Android's process working directory may be unreadable. Match the
        // app storage used by the payload and user configuration.
        if(start.empty()) {
            const char* storage = SDL_AndroidGetExternalStoragePath();
            if(!storage || !*storage) storage = SDL_AndroidGetInternalStoragePath();
            if(storage && *storage) start = std::filesystem::u8path(storage);
        }
#endif
        if(start.empty()) start = std::filesystem::current_path(error);
        if(!std::filesystem::is_directory(start, error)) start = start.parent_path();
        openPath(start);
    }

    const std::filesystem::path& selectedFile() const { return selected; }

private:
    struct Entry { std::filesystem::path path; bool directory; };

    void chooseDirectory() {
        std::error_code error;
        const auto path = std::filesystem::absolute(std::filesystem::u8path(pathBox.getText()), error);
        if(error || !std::filesystem::is_directory(path, error)) {
            message.setText(_("Select an existing folder."));
            return;
        }
        selected = path;
        quit();
    }

    void openSelected() {
        // Also permits a full filename pasted into the path field.
        openPath(std::filesystem::u8path(pathBox.getText()));
    }

    void openPath(const std::filesystem::path& path) {
        std::error_code error;
        const auto absolute = std::filesystem::absolute(path, error);
        if(error) { message.setText(error.message()); return; }
        if(!folderMode && std::filesystem::is_regular_file(absolute, error)) {
            selected = absolute;
            quit();
            return;
        }
        std::filesystem::directory_iterator it(absolute, error), end;
        if(error) { message.setText(error.message()); return; }
        std::vector<Entry> next;
        for(; it != end; it.increment(error)) {
            if(error) break;
            const bool isDirectory = it->is_directory(error);
            if(error) break;
            if(isDirectory || (!folderMode && it->is_regular_file(error))) next.push_back({it->path(), isDirectory});
            if(error) break;
        }
        if(error) { message.setText(error.message()); return; }
        std::sort(next.begin(), next.end(), [](const Entry& a, const Entry& b) {
            if(a.directory != b.directory) return a.directory;
            return a.path.filename() < b.path.filename();
        });
        directory = absolute.lexically_normal();
        entries = std::move(next);
        files.clearAllEntries();
        for(size_t i = 0; i < entries.size(); ++i) {
            files.addEntry((entries[i].directory ? "[DIR] " : "")
                           + entries[i].path.filename().u8string(), static_cast<int>(i));
        }
        pathBox.setText(directory.u8string());
        message.setText(folderMode ? _("Select a folder or paste its path. A new sprite folder will be created.")
                                   : _("Choose a PNG, tile.ini, unit.ini or building.ini. You can also paste a full path."));
    }

    bool folderMode;
    StaticContainer container;
    Label title, message;
    TextBox pathBox;
    ListBox files;
    TextButton go, up, choose, cancel;
    std::filesystem::path directory, selected;
    std::vector<Entry> entries;
};

#endif // DUNE2RLOCALFILEMENU_H
