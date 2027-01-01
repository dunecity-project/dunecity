#include <Menu/Dune2RLocalEditorMenu.h>
#include <Menu/Dune2REditorPolicy.h>
#include <Menu/Dune2RLocalFileMenu.h>
#include <mod/Dune2RLocalImport.h>
#include <mod/Dune2RLocalPack.h>
#include <mod/Workshop.h>
#include <mod/ModManager.h>
#include <FileClasses/LoadSavePNG.h>

static void requireLocalArt(bool ok, const char* message) {
    if(!ok) throw std::runtime_error(message);
}

#include <Game.h>
#include <House.h>
#include <Map.h>
#include <ScreenBorder.h>
#include <mod/Dune2RTerrainOptions.h>
#include <units/UnitBase.h>

// Real custom mission and movement command, using the disposable editor profile.
void runLocalTerrainMission() {
    auto& mods = ModManager::instance();
    requireLocalArt(mods.setActiveMod("Dune2R"), "Mission test cannot select Dune2R");
    pGFXManager->setDune2RVisualsEnabled(true);
    std::string error;
    requireLocalArt(saveDune2RTerrainOptions({false, 0, 100, 0}, error), "Cannot isolate interaction playback");
    settings.general.playerName = "Host";
    std::ifstream map(std::filesystem::path(__FILE__).parent_path().parent_path().parent_path()
        / "data/maps/skirmish/Arenas/2P - 51x31 - 1v1 - Habbanya-Autumn.ini");
    std::string bytes((std::istreambuf_iterator<char>(map)), std::istreambuf_iterator<char>());
    requireLocalArt(!bytes.empty(), "Missing mission fixture");
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    GameInitSettings init("local-art.ini", bytes, "Terrain test", true, settings.gameOptions);
    GameInitSettings::HouseInfo humans(HOUSE_ATREIDES, 1), enemies(HOUSE_HARKONNEN, 2);
    humans.addPlayerInfo({"Host", "HumanPlayer"});
    enemies.addPlayerInfo({"Enemy", "HumanPlayer"});
    init.addHouseInfo(humans);
    init.addHouseInfo(enemies);
    game->initGame(init);
    game->initializeGameLoop();
    Coord start = Coord::Invalid();
    for(int y = 4; y < currentGameMap->getSizeY() - 4 && !start.isValid(); ++y) {
        for(int x = 4; x < currentGameMap->getSizeX() - 6 && !start.isValid(); ++x) {
            bool empty = true;
            for(int j = y - 1; j <= y + 1; ++j) for(int i = x - 1; i <= x + 3; ++i)
                empty &= !currentGameMap->getTile(i, j)->hasAGroundObject();
            if(empty) start = Coord(x, y);
        }
    }
    requireLocalArt(start.isValid(), "Cannot place mission test tank");
    for(int y = start.y - 1; y <= start.y + 1; ++y)
        for(int x = start.x - 1; x <= start.x + 3; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Rock);
    auto* tank = pLocalHouse->createUnit(Unit_Tank, true);
    tank->deploy(start);
    // The first draw applies the remaster camera scale and changes the viewport.
    game->drawScreen();
    screenborder->setNewScreenCenter((start + Coord(1, 0)) * TILESIZE + Coord(TILESIZE / 2, TILESIZE / 2));
    currentGameMap->viewMap(HOUSE_ATREIDES, start, 6);
    SDL_Delay(400);
    game->drawScreen();
    requireLocalArt(screenborder->isTileInsideScreen(start + Coord(1, 0)), "Gravel crossing is outside the camera");
    tank->doMove2Pos(Coord(start.x + 2, start.y), true);
    for(int tick = 0; tick < 500 && tank->getLocation() == start; ++tick) game->updateGameState();
    const auto tile = tank->getLocation();
    requireLocalArt(tile != start, "Mission tank did not cross into gravel");
    const int mask = currentGameMap->getTile(tile)->getTerrainTile() - Tile::TerrainTile_Rock;
    const SDL_Rect sample{0, 0, 32, 32};
    const auto pixels = [&](bool playback) {
        std::array<Uint32, 32 * 32> result{};
        requireLocalArt(pGFXManager->drawEnhancedTerrain(Terrain_Rock, mask, sample, tile.x, tile.y, playback),
                    "Mission gravel failed to render");
        requireLocalArt(SDL_RenderReadPixels(renderer, &sample, SDL_PIXELFORMAT_RGBA32, result.data(), 128) == 0,
                    "Cannot inspect mission gravel");
        return result;
    };
    SDL_Delay(230);
    pGFXManager->beginEnhancedTerrainFrame();
    requireLocalArt(pixels(true) != pixels(false), "A real tank crossing did not move gravel");
    pGFXManager->endEnhancedTerrainFrame();
    screenborder->setNewScreenCenter(Coord(currentGameMap->getSizeX()-1, currentGameMap->getSizeY()-1) * TILESIZE);
    game->drawScreen();
    screenborder->setNewScreenCenter(tile * TILESIZE);
    pGFXManager->beginEnhancedTerrainFrame();
    requireLocalArt(pixels(true) == pixels(false), "Offscreen gravel resumed on camera return");
    pGFXManager->endEnhancedTerrainFrame();
    // A replacement at the default scale must be as wide as the classic tank it replaces in the mission.
    const auto art = std::filesystem::path(std::getenv("SCENARIO_OUT")) / "local-editor.png";
    requireLocalArt(importDune2RLocalSprite(art, Unit_Tank, -1, "Idle", 0, 1.0f, error), error.c_str());
    pGFXManager->reloadEnhancedUnitMounts();
    SDL_Rect classic{};
    {
        const Dune2RWorldDrawingScope missionScale(1);
        classic = calcSpriteDrawingRect(pGFXManager->getZoomedObjPic(ObjPic_Tank_Base, HOUSE_ATREIDES, currentZoomlevel),
                                        160, 160, 8, 1, HAlign::Center, VAlign::Center);
    }
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    requireLocalArt(pGFXManager->drawEnhancedUnit(Unit_Tank, HOUSE_ATREIDES, currentZoomlevel,
                    GFXManager::EnhancedUnitState::Idle, 0, 0, 160, 160), "Imported tank did not draw");
    std::array<Uint32, 320> row{};
    const SDL_Rect line{0, 160, 320, 1};
    requireLocalArt(SDL_RenderReadPixels(renderer, &line, SDL_PIXELFORMAT_RGBA32, row.data(), sizeof(row)) == 0,
                    "Cannot measure the imported tank");
    const auto drawn = std::count_if(row.begin(), row.end(), [](Uint32 pixel) { return (pixel & 0x00FFFFFF) != 0; });
    SDL_Log("LOCAL_ART_SIZE imported=%d classic=%d", static_cast<int>(drawn), classic.w);
    requireLocalArt(drawn == classic.w, "An imported sprite is not the size of the classic one in a mission");
    game.reset();
    currentGame = nullptr;
    pLocalPlayer = nullptr;
    pLocalHouse = nullptr;
    SDL_Log("LOCAL_ART_MISSION_PASS: tank crossing and camera return");
}

int runDune2RLocalArtProbe() {
    auto& mods = ModManager::instance();
    const auto previousMod = mods.getActiveModName();
    requireLocalArt(mods.setActiveMod("Dune2R"), "Cannot select Dune2R for the local editor");
    pGFXManager->reloadEnhancedUnitMounts();
    SDL_Rect offSample{0, 0, 32, 32};
    const bool previousVisuals = pGFXManager->isDune2RVisualsEnabled();
    pGFXManager->setDune2RVisualsEnabled(false);
    SDL_Delay(400);
    requireLocalArt(!pGFXManager->drawEnhancedTerrain(Terrain_Rock, 15, offSample, 0, 0, true),
                    "Enhanced terrain drew with the visual toggle off");
    pGFXManager->setDune2RVisualsEnabled(true);
    SDL_Delay(400);
    pGFXManager->prepareMissionGraphics();
    const SDL_Rect target{0, 0, 32, 32};
    pGFXManager->beginEnhancedTerrainFrame();
    for(const int material : {Terrain_Sand, Terrain_Rock, Terrain_Spice}) {
        for(int variant = 0; variant < 16; ++variant) {
            requireLocalArt(pGFXManager->drawEnhancedTerrain(material, variant, target, variant, material, true),
                        "Bundled terrain variant did not render");
        }
    }
    requireLocalArt(!pGFXManager->drawEnhancedTerrain(Terrain_ThickSpice, 15, target, 0, 0, true),
                "Thick spice lost its classic fallback");
    pGFXManager->endEnhancedTerrainFrame();
    // Mount a complete pack, preload it, then move its immutable object out of
    // the way inside this disposable profile. Drawing must use resident pixels.
    const auto gravel = std::filesystem::path(mods.getModPath("Dune2R")) / "graphics_hd/terrain/gravel/tile.ini";
    std::filesystem::path installed;
    std::string error;
    const bool importedGravel = importDune2RLocalPack(gravel, error, &installed);
    requireLocalArt(importedGravel, error.c_str());
    pGFXManager->reloadEnhancedUnitMounts();
    pGFXManager->prepareMissionGraphics();
    const auto object = installed.parent_path();
    const auto hidden = object.parent_path() / (object.filename().string() + "-unavailable");
    std::filesystem::rename(object, hidden);
    using Pixels = std::array<Uint32, 32 * 32>;
    auto render = [&](Sint64 phase, bool interaction) {
        Pixels pixels{};
        requireLocalArt(pGFXManager->drawEnhancedTerrain(Terrain_Rock, 15, target, 0, 0, false, phase, interaction),
                    "Resident gravel draw failed");
        requireLocalArt(SDL_RenderReadPixels(renderer, &target, SDL_PIXELFORMAT_RGBA32, pixels.data(),
                    32 * sizeof(Uint32)) == 0, "Cannot inspect terrain frame");
        return pixels;
    };
    const auto still = render(-1, false);
    for(const bool interaction : {false, true}) {
        const int frameMs = interaction ? 70 : 415;
        const int frames = interaction ? 8 : 12;
        bool moved = false;
        for(int frame = 0; frame < frames; ++frame) {
            const auto pixels = render(frame * frameMs, interaction);
            moved |= pixels != still;
            for(int y = 0; y < 32; ++y) for(int x = 0; x < 32; ++x) {
                if(x < 2 || x >= 30 || y < 2 || y >= 30)
                    requireLocalArt(pixels[y * 32 + x] == still[y * 32 + x], "Rendered gravel seam moved");
            }
        }
        requireLocalArt(moved && render(frames * frameMs, interaction) == still,
                    "Rendered gravel clip lacks interior motion or fails its loop");
    }
    std::filesystem::rename(hidden, object);
    pGFXManager->setDune2RVisualsEnabled(previousVisuals);
    const auto revisions = Workshop::store().list("mod").size();
    {
        Dune2RLocalEditorMenu editor;
        // Export must work before any local sprite exists and must never overwrite a redraw.
        const auto out = std::filesystem::path(std::getenv("SCENARIO_OUT"));
        Dune2RLocalFileMenu folders(out, true);
        folders.chooseDirectory();
        requireLocalArt(folders.selectedFile() == out, "Export folder selection failed");
        requireLocalArt(editor.selectedUnit() && editor.selectedUnit()->itemID == Unit_Tank,
                        "Default classic unit unavailable");
        editor.exportClassic(out);
        editor.draw();
        const auto first = std::filesystem::u8path(editor.fileBox.getText());
        auto view = sdl2::surface_ptr{SDL_CreateRGBSurfaceWithFormat(
            0, getRendererWidth(), getRendererHeight(), 32, SDL_PIXELFORMAT_RGBA32)};
        const SDL_Rect bounds{0, 0, getRendererWidth(), getRendererHeight()};
        requireLocalArt(view && SDL_RenderReadPixels(renderer, &bounds, SDL_PIXELFORMAT_RGBA32,
                        view->pixels, view->pitch) == 0
                        && SavePNG(view.get(), (out / "editor-export.png").string().c_str()) == 0,
                        "Cannot capture local editor after export");
        requireLocalArt(first.parent_path().parent_path() == out, "Export escaped selected folder");
        std::vector<unsigned char> pixels;
        unsigned width = 0, height = 0;
        Dune2RLocalImport::decodePNG(first, pixels, width, height);
        bool clear = false, solid = false;
        for(size_t i = 3; i < pixels.size(); i += 4) {
            clear |= pixels[i] == 0;
            solid |= pixels[i] == 255;
        }
        requireLocalArt(clear && solid && width > 0 && height > 0, "Classic export lost transparency or art");
        editor.exportClassic(out);
        requireLocalArt(std::filesystem::u8path(editor.fileBox.getText()) != first
                        && std::filesystem::is_regular_file(first), "Second export overwrote a sprite");
        for(const auto& sprite : dune2RClassicSprites) {
            for(int direction = 0; direction < 8; ++direction) {
                const int column = dune2RClassicDirection(sprite.columns, direction);
                for(int row = 0; row < sprite.rows; ++row) {
                    auto frame = pGFXManager->copyClassicUnitFrame(sprite.base, HOUSE_ATREIDES, column,
                                                                  sprite.columns, row, sprite.rows);
                    requireLocalArt(frame && frame->w > 0 && frame->h > 0, "Missing native classic sprite frame");
                }
            }
        }
        int target = -1;
        for(int i = 0; i < editor.unitDropDown.getNumEntries(); ++i) {
            if(editor.units[editor.unitDropDown.getEntryIntData(i)].itemID == Unit_Sandworm) target = i;
        }
        requireLocalArt(target >= 0, "Editor hides units without packaged animations");
        editor.unitDropDown.setSelectedItem(target);
        for(int i = 0; i < editor.houseDropDown.getNumEntries(); ++i) {
            if(editor.houseDropDown.getEntryIntData(i) == HOUSE_ATREIDES) editor.houseDropDown.setSelectedItem(i);
        }
        requireLocalArt(editor.stateDropDown.getNumEntries() == static_cast<int>(GFXManager::EnhancedUnitState::Count),
                    "Editor hides missing states");
        editor.stateDropDown.setSelectedItem(static_cast<int>(GFXManager::EnhancedUnitState::Movement));
        editor.exportClassic(out);
        const auto movement = std::filesystem::u8path(editor.fileBox.getText()).parent_path();
        requireLocalArt(std::filesystem::is_regular_file(movement / "frame-8.png"),
                        "Sandworm movement export omitted classic rows");
        editor.stateDropDown.setSelectedItem(static_cast<int>(GFXManager::EnhancedUnitState::DamageDissipation));
        requireLocalArt(editor.directionDropDown.getNumEntries() == 8, "Editor hides missing directions");
        editor.directionDropDown.setSelectedItem(7);
        requireLocalArt(editor.selectedState() == GFXManager::EnhancedUnitState::DamageDissipation
                    && editor.selectedDirection() == 7, "Missing target slot cannot be selected");
        auto image = sdl2::surface_ptr{SDL_CreateRGBSurfaceWithFormat(0, 8, 8, 32, SDL_PIXELFORMAT_RGBA32)};
        requireLocalArt(bool(image), "Cannot create local import image");
        SDL_FillRect(image.get(), nullptr, SDL_MapRGBA(image->format, 255, 0, 255, 255));
        const auto file = std::filesystem::path(std::getenv("SCENARIO_OUT")) / "local-editor.png";
        requireLocalArt(SavePNG(image.get(), file.string().c_str()) == 0, "Cannot save local import fixture");
        {
            Dune2RLocalFileMenu browser(file.parent_path());
            browser.openPath(file);
            requireLocalArt(browser.selectedFile() == std::filesystem::absolute(file),
                        "Local browser returned the wrong source file");
        }
        editor.fileBox.setText(file.u8string());
        editor.scaleBox.setText("1.25");
        editor.onImport();
        requireLocalArt(pGFXManager->hasEnhancedUnitAnimation(Unit_Sandworm, HOUSE_ATREIDES,
                    GFXManager::EnhancedUnitState::DamageDissipation, 7), "Local import did not mount the selected slot");
        requireLocalArt(getDune2RLocalScale(Unit_Sandworm, HOUSE_ATREIDES, "DamageDissipation", 7) == 1.25f,
                    "Import did not persist its scale");
        requireLocalArt(editor.selectedUnit()->itemID == Unit_Sandworm && editor.selectedHouse() == HOUSE_ATREIDES
                    && editor.selectedState() == GFXManager::EnhancedUnitState::DamageDissipation
                    && editor.selectedDirection() == 7, "Import changed its target selection");
        SDL_Delay(400); // Finish the existing classic/enhanced visual crossfade.
        editor.draw();
        const Dune2REditorLayout layout(getRendererWidth(), getRendererHeight());
        const auto panel = layout.preview(true);
        const SDL_Rect pixel{(getRendererWidth() - layout.width) / 2 + panel.x + panel.w / 2,
                             (getRendererHeight() - layout.height) / 2 + panel.y + panel.h / 2, 1, 1};
        Uint32 color = 0;
        requireLocalArt(SDL_RenderReadPixels(renderer, &pixel, SDL_PIXELFORMAT_RGBA32, &color, sizeof(color)) == 0,
                    "Cannot read imported art preview");
        Uint8 r, g, b, a;
        SDL_GetRGBA(color, image->format, &r, &g, &b, &a);
        requireLocalArt(r == 255 && g == 0 && b == 255, "Imported preview does not show the selected local PNG");
        auto previewWidth = [&]() {
            editor.draw();
            SDL_Rect scan{pixel.x - 48, pixel.y, 96, 1};
            std::array<Uint32, 96> line{};
            requireLocalArt(SDL_RenderReadPixels(renderer, &scan, SDL_PIXELFORMAT_RGBA32, line.data(), sizeof(line)) == 0,
                        "Cannot measure imported sprite");
            return std::count(line.begin(), line.end(), color);
        };
        const auto importedWidth = previewWidth();
        editor.scaleBox.setText("2");
        editor.onSaveScale(false);
        requireLocalArt(getDune2RLocalScale(Unit_Sandworm, HOUSE_ATREIDES, "DamageDissipation", 7) == 2.0f,
                    "Save Scale did not persist the edited value");
        const auto enlargedWidth = previewWidth();
        requireLocalArt(enlargedWidth > importedWidth, "Runtime scale did not enlarge the sprite");
        editor.scaleBox.setText("invalid");
        editor.onSaveScale(true);
        requireLocalArt(getDune2RLocalScale(Unit_Sandworm, HOUSE_ATREIDES, "DamageDissipation", 7) == 1.0f,
                    "Reset Scale did not restore the asset default");
        requireLocalArt(previewWidth() < importedWidth, "Reset did not restore the rendered default width");
    }
    requireLocalArt(pGFXManager->isDune2RVisualsEnabled() == previousVisuals, "Editor changed the visual preference");
    requireLocalArt(Workshop::store().list("mod").size() == revisions, "Local import captured publishable Workshop content");
    runLocalTerrainMission();
    requireLocalArt(mods.setActiveMod(previousMod), "Cannot restore the editor probe's previous mod");
    pGFXManager->reloadEnhancedUnitMounts();
    for(const char* mod : {"vanilla", "dunecity"}) {
        requireLocalArt(mods.setActiveMod(mod), "Cannot activate comparison ruleset");
        pGFXManager->reloadEnhancedUnitMounts();
        pGFXManager->prepareMissionGraphics();
        requireLocalArt(!pGFXManager->drawEnhancedTerrain(Terrain_Rock, 15, target, 0, 0, true),
                        "Dune2R terrain leaked into another ruleset");
    }
    SDL_Log("SCENARIO_PASS: dune2r_local_art");
    return MENU_QUIT_DEFAULT;
}
