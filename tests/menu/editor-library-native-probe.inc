// Mini-only real-window acceptance path; native Cocoa input enters SDL and the
// production editor/menu event handlers. No logical SDL event injection.
#include <MapEditor/NewMapWindow.h>
#include <GUI/dune/LoadSaveWindow.h>

namespace EditorLibraryNativeProbe {

void frame(const std::string& name) {
    int width = 0, height = 0;
    SDL_GetRendererOutputSize(renderer, &width, &height);
    auto image = sdl2::surface_ptr(SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888));
    menuRequire(image && SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888,
                image->pixels, image->pitch) == 0, "Native editor frame capture failed");
    const auto path = std::string(std::getenv("MENU_PROBE_OUT")) + "/" + name + ".bmp";
    menuRequire(SDL_SaveBMP(image.get(), path.c_str()) == 0, "Native editor screenshot could not be written");
    presentWithCursor();
}

void draw(MapEditor& editor, const std::string& name) {
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    editor.drawMap(screenborder, false);
    editor.pInterface->draw(Point(0, 0));
    editor.pInterface->drawOverlay(Point(0, 0));
    frame(name);
}

SDL_Rect bounds(Widget& widget) {
    Widget* ancestor = widget.getParent();
    while(ancestor && !dynamic_cast<Window*>(ancestor)) ancestor = ancestor->getParent();
    auto* owner = dynamic_cast<Window*>(ancestor);
    menuRequire(owner != nullptr && widget.isVisible() && widget.isEnabled(), "Native editor control is unavailable");
    return researchMenuBounds(*owner, widget);
}

void clickPoint(int x, int y, const std::function<void()>& dispatch) {
    int ww = 0, wh = 0, ow = 0, oh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    SDL_GetRendererOutputSize(renderer, &ow, &oh);
    const double scale = std::min(double(ow) / getRendererWidth(), double(oh) / getRendererHeight());
    const int wx = int(std::lround(((ow - getRendererWidth() * scale) / 2 + x * scale) * ww / ow));
    const int wy = int(std::lround(((oh - getRendererHeight() * scale) / 2 + y * scale) * wh / oh));
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    const auto point = nativePointerProbePlace(window, wx, wy);
    menuRequire(std::abs(point.x - wx) <= 1 && std::abs(point.y - wy) <= 1,
                "Native editor target cannot be reached in the real window");
    nativePointerProbeEvent(window, point.x, point.y, -1);
    nativePointerProbeEvent(window, point.x, point.y, 1);
    nativePointerProbeEvent(window, point.x, point.y, 0);
    dispatch();
}

void click(Widget& widget, const std::function<void()>& dispatch) {
    const auto area = bounds(widget);
    clickPoint(area.x + area.w / 2, area.y + area.h / 2, dispatch);
}

void select(ListBox& list, int index, const std::function<void()>& dispatch) {
    const auto area = bounds(list);
    const int height = GUIStyle::getInstance().getListBoxEntryHeight();
    const int row = index - list.firstVisibleElement;
    menuRequire(row >= 0 && (row + 1) * height < area.h, "Native editor list target is outside the visible rows");
    if(list.getSelectedIndex() != index)
        clickPoint(area.x + 12, area.y + 1 + row * height + height / 2, dispatch);
    menuRequire(list.getSelectedIndex() == index, "Native pointer did not select the visible map row");
}

int run() {
    menuRequire(SDL_GetCurrentVideoDriver() && std::string(SDL_GetCurrentVideoDriver()) == "cocoa"
                && !(SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN), "Editor acceptance requires a visible Cocoa window");
    nativePointerProbeBegin(window);
    menuRequire(ModManager::instance().setActiveMod("vanilla"), "Native editor fixture needs Vanilla");
    const auto dirs = MapCatalogue::directories();
    const std::string source = dirs[0] + "2P - 32x128 - Canyon.ini";
    menuRequire(existsFile(source), "Native editor shipped fixture is missing");
    const auto original = readCompleteFile(source);
    const std::string community = dirs[1] + "Native community map.ini";
    writeCompleteFile(community, original);
    INIFile metadata(false, "");
    metadata.setBoolValue("Workshop", "Immutable", true);
    metadata.saveChangesTo(community + ".workshop.ini");
    std::string copy;
    {
        MapEditor editor;
        auto& ui = *editor.pInterface;
        const auto dispatch = [&]() { editor.processInput(); ui.processChildWindowOpenCloses(); };
        draw(editor, "native-editor-new");
        auto* create = dynamic_cast<NewMapWindow*>(ui.pChildWindow);
        menuRequire(create != nullptr, "Native editor did not offer its New Map dialog");
        click(create->loadButton, dispatch);
        auto* load = dynamic_cast<LoadMapWindow*>(create->pChildWindow);
        menuRequire(load != nullptr, "Native Load Map button did not open the load dialog");
        for(auto* button : {&load->singleplayerMapsButton, &load->multiplayerMapsButton, &load->communityMapsButton}) {
            click(*button, dispatch);
            menuRequire(button->getToggleState() && load->mapList.getNumEntries() > 0,
                        "Native pointer could not open an installed/community source group");
            draw(editor, button == &load->singleplayerMapsButton ? "native-editor-sp-maps"
                : button == &load->multiplayerMapsButton ? "native-editor-mp-maps" : "native-editor-community");
        }
        click(load->singleplayerMapsButton, dispatch);
        int index = -1;
        for(size_t i = 0; i < load->entries.size(); ++i) if(load->entries[i].path == source) index = int(i);
        menuRequire(index >= 0, "Native SP Maps group omitted the shipped fixture");
        select(load->mapList, index, dispatch);
        click(load->loadButton, dispatch);
        menuRequire(!ui.hasChildWindow() && editor.sourceMapPath == source && editor.loadedAsCopy,
                    "Native Load did not open the shipped map as a protected copy");
        copy = editor.getLastSaveName();
        draw(editor, "native-editor-shipped-open");
        click(ui.terrainButton, dispatch);
        click(ui.editorModeTerrain_Rock, dispatch);
        menuRequire(editor.currentEditorMode.mode == MapEditor::EditorMode::EditorMode_Terrain
                    && editor.currentEditorMode.terrainType == Terrain_Rock, "Native terrain palette did not select Rock");
        const auto area = screenborder->getScreenRect();
        Coord changed = Coord::Invalid();
        Point target;
        for(int y = area.y + 24; y < area.y + area.h - 24 && !changed.isValid(); y += 16)
            for(int x = area.x + 24; x < area.x + area.w - 24 && !changed.isValid(); x += 16) {
                const Coord tile(screenborder->screen2MapX(x), screenborder->screen2MapY(y));
                if(editor.getMap().isInsideMap(tile.x, tile.y) && editor.getMap()(tile.x, tile.y) != Terrain_Rock
                   && !editor.isTileBlocked(tile.x, tile.y, true, true)) { changed = tile; target = Point(x, y); }
            }
        menuRequire(changed.isValid(), "Native editor map has no visible terrain target");
        clickPoint(target.x, target.y, dispatch);
        menuRequire(editor.getMap()(changed.x, changed.y) == Terrain_Rock && editor.hasChangeSinceLastSave(),
                    "Native map click did not edit terrain");
        draw(editor, "native-editor-shipped-edited");
        click(ui.saveButton, dispatch);
        auto* save = dynamic_cast<LoadSaveWindow*>(ui.pChildWindow);
        menuRequire(save != nullptr && save->saveName.getText() == getBasename(copy, true),
                    "Native Save did not offer the user-copy name");
        for(int i = 0; i < save->fileList.getNumEntries(); ++i)
            menuRequire(save->fileList.getEntry(i).find(".workshop") == std::string::npos,
                        "Native map Save dialog lists revision metadata as a map");
        draw(editor, "native-editor-save-copy");
        click(save->okButton, dispatch);
        auto* result = dynamic_cast<MsgBox*>(ui.pChildWindow);
        menuRequire(result && result->getText().find("Saved map version") == 0 && existsFile(copy),
                    "Native Save did not actually write the user copy");
        draw(editor, "native-editor-copy-saved");
        click(result->okbutton, dispatch);
        const INIFile saved(copy), authored(source);
        const auto row = fmt::sprintf("%.3d", changed.y);
        menuRequire(saved.getStringValue("MAP", row).at(changed.x) == '%', "Native edit is absent from the saved file");
        menuRequire(saved.getStringValue("BASIC", "Author") == authored.getStringValue("BASIC", "Author")
                    && saved.getStringValue("BASIC", "License") == authored.getStringValue("BASIC", "License"),
                    "Native user copy lost the original author or licence");
        menuRequire(readCompleteFile(source) == original, "Native editor changed the shipped original");
    }
    {
        CustomPlaySetup setup; setup.mods = ModManager::instance().listModChoices(); setup.rules = effectiveGameOptions;
        CustomGameMenu chooser(false, false, &setup);
        const auto dispatch = [&]() { SDL_Event event{}; while(SDL_PollEvent(&event)) chooser.doInput(event); };
        menuCapture(chooser, "native-editor-skirmish-start"); presentWithCursor();
        click(chooser.singleplayerUserMapsButton, dispatch);
        int index = -1;
        for(size_t i = 0; i < chooser.visibleMaps.size(); ++i)
            if(chooser.mapEntries[chooser.visibleMaps[i]].path == copy) index = int(i);
        menuRequire(index >= 0, "Native skirmish picker omitted the saved user copy");
        select(chooser.mapList, index, dispatch);
        menuRequire(chooser.getSelectedMapPath() == copy, "Native pointer did not select the saved user copy");
        menuCapture(chooser, "native-editor-user-copy-in-skirmish"); presentWithCursor();
    }
    for(const auto& path : {community, copy}) {
        std::filesystem::remove(path); std::filesystem::remove(path + ".workshop.ini");
    }
    SDL_Log("MENU_PROBE_PASS: visible Cocoa/SDL editor tabs, shipped map opened, native terrain edit, Save as user copy, attribution preserved, original bytes unchanged, copy selected in skirmish picker");
    return MENU_QUIT_DEFAULT;
}
} // namespace EditorLibraryNativeProbe
