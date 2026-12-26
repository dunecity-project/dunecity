/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 */

#include <Menu/Dune2RLocalEditorMenu.h>
#include <mod/Dune2RLocalPack.h>
#include <Menu/Dune2REditorPolicy.h>
#include <Menu/Dune2RLocalFileMenu.h>

#include <Colors.h>
#include <Tile.h>
#include <misc/Dune2RPresentation.h>
#include <misc/StructureGraphic.h>
#include <mod/ModManager.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/LoadSavePNG.h>
#include <GUI/Checkbox.h>
#include <globals.h>
#include <mod/Dune2RLocalImport.h>
#include <mod/Dune2RTerrainOptions.h>
#include <sand.h>

#include <algorithm>
#include <array>
#include <charconv>

namespace {

constexpr std::array<const char*, static_cast<size_t>(GFXManager::EnhancedUnitState::Count)> kStateLabels = {
    N_("Idle"), N_("Movement"), N_("Combat"), N_("Smoking"), N_("Damaged"),
    N_("Exploded"), N_("Aftermath"), N_("Dissipation"), N_("Return to idle")
};
constexpr std::array<const char*, static_cast<size_t>(GFXManager::EnhancedUnitState::Count)> kStateNames = {
    "Idle", "Movement", "Combat", "DamageSmoking", "DamageDamaged",
    "DamageExploded", "DamageAftermath", "DamageDissipation", "CombatReturn"
};
constexpr std::array<const char*, 8> kDirectionLabels = {
    N_("East"), N_("Northeast"), N_("North"), N_("Northwest"),
    N_("West"), N_("Southwest"), N_("South"), N_("Southeast")
};

class Dune2RTerrainMenu final : public MenuBase {
public:
    Dune2RTerrainMenu() {
        auto* background = pGFXManager->getUIGraphic(UI_MenuBackground);
        setBackground(background);
        resize(getTextureSize(background));
        setWindowWidget(&container);
        const int width = std::min(580, getRendererWidth() - 20);
        const int x = (getRendererWidth() - width) / 2;
        const int y = (getRendererHeight() - 360) / 2;
        title.setText(_("Terrain animation options"));
        title.setTextFontSize(20);
        container.addWidget(&title, Point(x + 16, y + 12), Point(width - 32, 28));
        const auto options = loadDune2RTerrainOptions();
        byClass.setText(_("Group animations by terrain class"));
        byClass.setChecked(options.byClass);
        container.addWidget(&byClass, Point(x + 16, y + 58), Point(width - 32, 26));
        const std::array<const char*, 3> labels = {
            N_("Maximum active (0 = none)"), N_("Start interval (ms)"), N_("Playback FPS (0 = native)")
        };
        const std::array<int, 3> values = {options.maxActive, options.intervalMs, options.fps};
        for(size_t i = 0; i < fields.size(); ++i) {
            fieldLabels[i].setText(_(labels[i]));
            fields[i].setText(std::to_string(values[i]));
            fields[i].setAllowedChars("0123456789");
            fields[i].setMaximumTextLength(10);
            container.addWidget(&fieldLabels[i], Point(x + 16, y + 102 + 40 * i), Point(width - 180, 26));
            container.addWidget(&fields[i], Point(x + width - 148, y + 102 + 40 * i), Point(132, 26));
        }
        status.setTextFontSize(13);
        status.setText(_("Saved in your user profile, not in shared mod assets."));
        container.addWidget(&status, Point(x + 16, y + 230), Point(width - 32, 70));
        save.setText(_("SAVE"));
        save.setOnClick([this]() { saveOptions(); });
        back.setText(_("BACK"));
        back.setOnClick([this]() { quit(); });
        container.addWidget(&save, Point(x + 16, y + 316), Point(140, 28));
        container.addWidget(&back, Point(x + width - 156, y + 316), Point(140, 28));
    }

private:
    void saveOptions() {
        std::array<int, 3> values{};
        for(size_t i = 0; i < fields.size(); ++i) {
            const auto& text = fields[i].getText();
            const auto result = std::from_chars(text.data(), text.data() + text.size(), values[i]);
            if(result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
                status.setText(_("Enter whole nonnegative numbers; interval must be positive."));
                return;
            }
        }
        std::string error;
        if(!saveDune2RTerrainOptions({byClass.isChecked(), values[0], values[1], values[2]}, error)) {
            status.setText(error);
            return;
        }
        status.setText(_("Terrain animation options saved in your user profile."));
    }

    StaticContainer container;
    Label title, status;
    Checkbox byClass;
    std::array<Label, 3> fieldLabels;
    std::array<TextBox, 3> fields;
    TextButton save, back;
};

} // namespace

class Dune2RLocalPreviewWidget final : public Widget {
public:
    explicit Dune2RLocalPreviewWidget(bool classic) : classic(classic) {
        enableResizing(true, true);
    }

    void setSelection(int newItemID, int newHouseID,
                      GFXManager::EnhancedUnitState newState, int newDirection) {
        world = false;
        itemID = newItemID;
        houseID = newHouseID;
        state = newState;
        direction = newDirection;
    }

    void setWorldSelection(bool terrain, int id, int house, int slot, bool interaction) {
        world = true;
        worldTerrain = terrain;
        worldInteraction = interaction;
        itemID = id;
        houseID = house;
        direction = slot;
    }

    void clearSelection() { itemID = -1; }

    void draw(Point position) override {
        if(!isVisible()) return;
        SDL_Rect panel{position.x, position.y, getSize().x, getSize().y};
        Uint8 oldR = 0, oldG = 0, oldB = 0, oldA = 0;
        SDL_GetRenderDrawColor(renderer, &oldR, &oldG, &oldB, &oldA);
        SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
        SDL_GetRenderDrawBlendMode(renderer, &oldBlend);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 8, 8, 8, 230);
        SDL_RenderFillRect(renderer, &panel);
        SDL_SetRenderDrawColor(renderer, 218, 166, 48, 255);
        SDL_RenderDrawRect(renderer, &panel);
        SDL_Rect oldClip{};
        const SDL_bool hadClip = SDL_RenderIsClipEnabled(renderer);
        SDL_RenderGetClipRect(renderer, &oldClip);
        SDL_Rect clip = panel;
        const bool intersects = hadClip != SDL_TRUE || SDL_IntersectRect(&oldClip, &panel, &clip);
        if(intersects && itemID >= 0 && direction >= 0) {
            SDL_RenderSetClipRect(renderer, &clip);
            const int house = houseID >= 0 ? houseID : HOUSE_HARKONNEN;
            const int x = panel.x + panel.w / 2;
            const int y = panel.y + panel.h / 2;
            bool drawn = false;
            if(world) {
                drawn = drawWorld(x, y, house);
            } else if(classic) {
                if(const auto* sprite = dune2RClassicSprite(itemID)) {
                    int row = 0;
                    if(state == GFXManager::EnhancedUnitState::Movement && sprite->rows > 1)
                        row = (SDL_GetTicks() / 120) % sprite->rows;
                    const int column = dune2RClassicDirection(sprite->columns, direction);
                    drawClassicLayer(sprite->base, house, column, sprite->columns, row, sprite->rows, x, y);
                    if(sprite->turret >= 0) drawClassicLayer(sprite->turret, house, direction, 8, 0, 1, x, y);
                    drawn = true;
                }
            } else {
                const Uint32 duration = pGFXManager->getEnhancedUnitAnimationDuration(itemID, house, state, direction);
                const Uint32 elapsed = duration > 0 ? SDL_GetTicks() % duration : 0;
                drawn = pGFXManager->drawEnhancedUnit(itemID, house, 0, state, direction, elapsed, x, y);
            }
            if(!drawn) {
                // Empty slots stay visibly empty; never substitute classic art on the imported side.
                SDL_SetRenderDrawColor(renderer, 120, 95, 60, 255);
                SDL_RenderDrawLine(renderer, x - 12, y - 12, x + 12, y + 12);
                SDL_RenderDrawLine(renderer, x + 12, y - 12, x - 12, y + 12);
            }
        }
        SDL_RenderSetClipRect(renderer, hadClip == SDL_TRUE ? &oldClip : nullptr);
        SDL_SetRenderDrawBlendMode(renderer, oldBlend);
        SDL_SetRenderDrawColor(renderer, oldR, oldG, oldB, oldA);
    }

private:
    bool drawWorld(int x, int y, int house) const {
        if(worldTerrain) {
            SDL_Rect dest{x - 32, y - 32, 64, 64};
            if(!classic) return pGFXManager->drawEnhancedTerrain(itemID, direction, dest, 0, 0,
                false, SDL_GetTicks(), worldInteraction);
            const std::array<int, Terrain_RedSpiceBloom + 1> tiles = {
                Tile::TerrainTile_Slab, Tile::TerrainTile_Sand, Tile::TerrainTile_Rock, Tile::TerrainTile_Dunes,
                Tile::TerrainTile_Mountain, Tile::TerrainTile_Spice, Tile::TerrainTile_ThickSpice,
                Tile::TerrainTile_SpiceBloom, Tile::TerrainTile_SpecialBloom, Tile::TerrainTile_Spice,
                Tile::TerrainTile_ThickSpice, Tile::TerrainTile_SpiceBloom, Tile::TerrainTile_Spice,
                Tile::TerrainTile_ThickSpice, Tile::TerrainTile_SpiceBloom};
            const int base = tiles.at(itemID);
            const int index = base >= Tile::TerrainTile_Rock && base < Tile::TerrainTile_SpiceBloom
                ? base + direction : base;
            const int graphic = itemID >= Terrain_RedSpice ? ObjPic_Terrain_RedSpice
                : itemID >= Terrain_GreenSpice ? ObjPic_Terrain_GreenSpice : ObjPic_Terrain;
            SDL_Rect source{(index % NUM_TERRAIN_TILES_X) * D2_TILESIZE,
                (index / NUM_TERRAIN_TILES_X) * D2_TILESIZE, D2_TILESIZE, D2_TILESIZE};
            return SDL_RenderCopy(renderer, pGFXManager->getObjPic(graphic)[0], &source, &dest) == 0;
        }
        const auto footprint = getStructureSize(itemID);
        const int w = footprint.x * D2_TILESIZE, h = footprint.y * D2_TILESIZE;
        if(!classic) {
            const auto action = static_cast<GFXManager::EnhancedBuildingState>(direction);
            return pGFXManager->drawEnhancedBuilding(itemID, house, 0, action, SDL_GetTicks(), x, y + h / 2);
        }
        const int graphic = structureGraphic(itemID);
        if(graphic < 0 || w < 1 || h < 1) return false;
        auto* texture = pGFXManager->getObjPic(graphic, house)[0];
        if(!texture) return false;
        const int reference = itemID == Structure_WindTrap ? 9 : 2;
        SDL_Rect source{std::clamp(reference, 0, std::max(0, getWidth(texture) / w - 1)) * w, 0, w, h};
        SDL_Rect dest{x - w / 2, y - h / 2, w, h};
        return SDL_RenderCopy(renderer, texture, &source, &dest) == 0;
    }

    bool world = false, worldTerrain = false, worldInteraction = false;
    static void drawClassicLayer(int graphic, int house, int column, int columns,
                                 int row, int rows, int x, int y) {
        // getObjPic is the classic sheet. drawHDObjPic would pick up replacement art.
        SDL_Texture* texture = pGFXManager->getObjPic(graphic, house)[0];
        if(!texture) return;
        // Same size as in a mission (Classic 1x zoom), so both previews compare like for like.
        const Dune2RWorldDrawingScope missionScale(1);
        SDL_Rect source = calcSpriteSourceRect(texture, column, columns, row, rows);
        SDL_Rect destination = calcSpriteDrawingRect(texture, x, y, columns, rows, HAlign::Center, VAlign::Center);
        SDL_RenderCopy(renderer, texture, &source, &destination);
    }

    bool classic;
    int itemID = -1;
    int houseID = -1;
    GFXManager::EnhancedUnitState state = GFXManager::EnhancedUnitState::Idle;
    int direction = -1;
};

namespace {
class PackComparison final : public MenuBase {
public:
    explicit PackComparison(const std::filesystem::path& path) {
        auto* background = pGFXManager->getUIGraphic(UI_MenuBackground);
        setBackground(background);
        resize(getTextureSize(background));
        setWindowWidget(&container);
        const int width = std::min(700, getRendererWidth() - 24);
        const int height = std::min(410, getRendererHeight() - 24);
        const int x = (getRendererWidth() - width) / 2, y = (getRendererHeight() - height) / 2;
        const INIFile manifest(path.string());
        const auto name = path.filename();
        terrain = name == "tile.ini";
        unit = name == "unit.ini";
        const auto section = terrain ? "Tile" : unit ? "Unit" : "Building";
        id = manifest.getIntValue(section, terrain ? "TerrainType" : "ItemID", -1);
        house = manifest.getIntValue(section, "HouseID", -1);
        title.setText(manifest.getStringValue(section, "SourceUnit", section));
        left.setText(_("Classic facing / terrain reference"));
        right.setText(_("Imported art at runtime scale"));
        const int half = width / 2;
        container.addWidget(&title, Point(x, y), Point(width, 30));
        container.addWidget(&choices, Point(x, y + 36), Point(width, 30));
        container.addWidget(&left, Point(x, y + 84), Point(half, 26));
        container.addWidget(&right, Point(x + half, y + 84), Point(half, 26));
        container.addWidget(&original, Point(x, y + 116), Point(half - 4, height - 180));
        container.addWidget(&imported, Point(x + half, y + 116), Point(half - 4, height - 180));
        back.setText(_("Back"));
        back.setOnClick([this]() { quit(); });
        container.addWidget(&back, Point(x + width - 100, y + height - 36), Point(100, 30));
        if(terrain) {
            for(int i = 0; i < 16; ++i) {
                const auto variant = "Variant." + std::to_string(i);
                auto label = manifest.getStringValue(variant, "Name", variant);
                choices.addEntry(label, i);
                if(!manifest.getStringValue(variant, "InteractionAtlas", "").empty())
                    choices.addEntry(label + _(" - vehicle"), 16 + i);
            }
        } else if(unit) {
            for(size_t i = 0; i < kStateNames.size(); ++i)
                for(int d = 0; d < 8; ++d) {
                    const std::array<const char*, 8> facing = {"east","north_east","north","north_west","west","south_west","south","south_east"};
                    if(!manifest.getStringValue(std::string(kStateNames[i]) + "." + facing[d], "Atlas", "").empty())
                        choices.addEntry(_(kStateLabels[i]) + " / " + _(kDirectionLabels[d]), static_cast<int>(i) * 8 + d);
                }
        } else {
            const std::array<const char*, 7> states = {"Placement", "Construction", "Idle", "Working", "Damaged", "Repair", "Destroyed"};
            for(size_t i = 0; i < states.size(); ++i)
                if(manifest.getIntValue(std::string("State.") + states[i], "Frames", 0))
                    choices.addEntry(states[i], static_cast<int>(i));
        }
        choices.setOnSelectionChange([this](bool) { select(); });
        choices.setSelectedItem(0);
        select();
    }
private:
    void select() {
        const int slot = choices.getSelectedEntryIntData();
        if(slot < 0) return;
        for(auto* view : {&original, &imported}) {
            if(unit) view->setSelection(id, house, static_cast<GFXManager::EnhancedUnitState>(slot / 8), slot % 8);
            else view->setWorldSelection(terrain, id, house, slot % 16, slot >= 16);
        }
    }
    StaticContainer container;
    Label title, left, right;
    DropDownBox choices;
    TextButton back;
    Dune2RLocalPreviewWidget original{true}, imported{false};
    int id = -1, house = -1;
    bool terrain = false, unit = false;
};
}

Dune2RLocalEditorMenu::Dune2RLocalEditorMenu() {
    SDL_Texture* background = pGFXManager->getUIGraphic(UI_MenuBackground);
    setBackground(background);
    resize(getTextureSize(background));
    setWindowWidget(&windowWidget);
    const Dune2REditorLayout layout(getRendererWidth(), getRendererHeight());
    const int width = layout.width;
    const int height = layout.height;
    const int x = (getRendererWidth() - width) / 2;
    const int y = (getRendererHeight() - height) / 2;
    titleLabel.setText(_("Dune2R Local Asset Editor"));
    titleLabel.setTextFontSize(22);
    titleLabel.setAlignment(Alignment_HCenter);
    windowWidget.addWidget(&titleLabel, Point(x + 10, y + 6), Point(width - 20, 30));
    introLabel.setText(_("Export PNG for a classic reference. Import a redrawn PNG or a pack manifest."));
    introLabel.setTextFontSize(13);
    windowWidget.addWidget(&introLabel, Point(x + 14, y + 38), Point(width - 28, 22));
    unitLabel.setText(_("Unit"));
    houseLabel.setText(_("House"));
    stateLabel.setText(_("State"));
    directionLabel.setText(_("Facing"));
    modeLabel.setText(_("Renderer"));
    scaleLabel.setText(_("Scale"));
    windowWidget.addWidget(&unitLabel, Point(x + 14, y + 66), Point(44, 26));
    windowWidget.addWidget(&unitDropDown, Point(x + 62, y + 66), Point(230, 26));
    windowWidget.addWidget(&houseLabel, Point(x + 310, y + 66), Point(60, 26));
    windowWidget.addWidget(&houseDropDown, Point(x + 374, y + 66), Point(width - 388, 26));
    windowWidget.addWidget(&stateLabel, Point(x + 14, y + 100), Point(44, 26));
    windowWidget.addWidget(&stateDropDown, Point(x + 62, y + 100), Point(230, 26));
    windowWidget.addWidget(&directionLabel, Point(x + 310, y + 100), Point(60, 26));
    windowWidget.addWidget(&directionDropDown, Point(x + 374, y + 100), Point(width - 388, 26));
    windowWidget.addWidget(&modeLabel, Point(x + 14, y + 134), Point(66, 26));
    windowWidget.addWidget(&modeDropDown, Point(x + 84, y + 134), Point(150, 26));
    windowWidget.addWidget(&scaleLabel, Point(x + 246, y + 134), Point(46, 26));
    windowWidget.addWidget(&scaleBox, Point(x + 296, y + 134), Point(76, 26));
    scaleBox.setMaximumTextLength(24);
    modeDropDown.addEntry(_("Layered"), static_cast<int>(GFXManager::EnhancedRenderMode::Layered));
    modeDropDown.addEntry(_("Full Animation"), static_cast<int>(GFXManager::EnhancedRenderMode::FullAnimation));
    modeDropDown.addEntry(_("Random"), static_cast<int>(GFXManager::EnhancedRenderMode::Random));
    houseDropDown.addEntry(_("All houses"), -1);
    for(int house = 0; house < NUM_HOUSES; ++house) {
        const auto candidate = static_cast<HOUSETYPE>(house);
        if(isHouseAvailable(candidate)) houseDropDown.addEntry(getLocalizedHouseName(candidate), house);
    }
    houseDropDown.setSelectedItem(0);
    unitDropDown.setOnSelectionChange([this](bool interactive) { onUnitChanged(interactive); });
    houseDropDown.setOnSelectionChange([this](bool) { rebuildStateEntries(); });
    stateDropDown.setOnSelectionChange([this](bool interactive) { onStateChanged(interactive); });
    directionDropDown.setOnSelectionChange([this](bool interactive) { onDirectionChanged(interactive); });
    modeDropDown.setOnSelectionChange([this](bool interactive) { onModeChanged(interactive); });
    saveScaleButton.setText(_("Save Scale"));
    saveScaleButton.setOnClick([this]() { onSaveScale(false); });
    resetScaleButton.setText(_("Reset Scale"));
    resetScaleButton.setOnClick([this]() { onSaveScale(true); });
    windowWidget.addWidget(&saveScaleButton, Point(x + 384, y + 134), Point(104, 26));
    windowWidget.addWidget(&resetScaleButton, Point(x + 498, y + 134), Point(width - 512, 26));
    classicLabel.setText(_("Classic (facing reference)"));
    importedLabel.setText(_("Imported / mounted animation"));
    classicLabel.setTextFontSize(13);
    importedLabel.setTextFontSize(13);
    const auto left = layout.preview(false);
    const auto right = layout.preview(true);
    windowWidget.addWidget(&classicLabel, Point(x + left.x, y + 166), Point(left.w, 22));
    windowWidget.addWidget(&importedLabel, Point(x + right.x, y + 166), Point(right.w, 22));
    classicWidget = std::make_unique<Dune2RLocalPreviewWidget>(true);
    previewWidget = std::make_unique<Dune2RLocalPreviewWidget>(false);
    windowWidget.addWidget(classicWidget.get(), Point(x + left.x, y + left.y), Point(left.w, left.h));
    windowWidget.addWidget(previewWidget.get(), Point(x + right.x, y + right.y), Point(right.w, right.h));
    exportButton.setText(_("Export PNG"));
    exportButton.setOnClick([this]() {
        Dune2RLocalFileMenu browser(std::filesystem::u8path(fileBox.getText()), true);
        browser.showMenu();
        if(!browser.selectedFile().empty()) exportClassic(browser.selectedFile());
    });
    windowWidget.addWidget(&exportButton, Point(x + 14, y + height - 130), Point(122, 28));
    windowWidget.addWidget(&fileBox, Point(x + 148, y + height - 130), Point(width - 430, 28));
    browseButton.setText(_("Browse..."));
    browseButton.setOnClick([this]() { onBrowse(); });
    importButton.setText(_("Import Asset"));
    importButton.setOnClick([this]() { onImport(); });
    windowWidget.addWidget(&browseButton, Point(x + width - 270, y + height - 130), Point(110, 28));
    windowWidget.addWidget(&importButton, Point(x + width - 148, y + height - 130), Point(134, 28));
    statusLabel.setTextFontSize(13);
    statusLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_Left | Alignment_Top));
    windowWidget.addWidget(&statusLabel, Point(x + 14, y + height - 94), Point(width - 28, 50));
    terrainButton.setText(_("Terrain Options"));
    terrainButton.setOnClick([this]() { onTerrainOptions(); });
    reloadButton.setText(_("Reload Mounts"));
    reloadButton.setOnClick([this]() { onReloadMounts(); });
    applyButton.setText(_("Save Renderer"));
    applyButton.setOnClick([this]() { onApply(); });
    backButton.setText(_("BACK"));
    backButton.setOnClick([this]() { onBack(); });
    const int buttonWidth = (width - 64) / 4;
    const std::array<TextButton*, 4> buttons = {&terrainButton, &reloadButton, &applyButton, &backButton};
    for(size_t i = 0; i < buttons.size(); ++i)
        windowWidget.addWidget(buttons[i], Point(x + 14 + i * (buttonWidth + 12), y + height - 36), Point(buttonWidth, 28));
    visualsWereEnabled = pGFXManager->isDune2RVisualsEnabled();
    pGFXManager->setDune2RVisualsEnabled(true);
    rebuildUnitEntries();
}

void Dune2RLocalEditorMenu::rebuildUnitEntries() {
    const auto* current = selectedUnit();
    const int previousItem = current ? current->itemID : Unit_Tank;
    unitDropDown.clearAllEntries();
    units.clear();
    for(const auto& sprite : dune2RClassicSprites) {
        GFXManager::EnhancedUnitEditorInfo info;
        info.itemID = sprite.item;
        units.push_back(std::move(info));
    }
    for(auto& info : pGFXManager->getEnhancedUnitEditorInfo()) {
        if(std::none_of(units.begin(), units.end(), [&info](const auto& unit) { return unit.itemID == info.itemID; }))
            units.push_back(std::move(info));
    }
    int selected = 0;
    for(size_t i = 0; i < units.size(); ++i) {
        unitDropDown.addEntry(getItemNameByID(units[i].itemID), static_cast<int>(i));
        if(units[i].itemID == previousItem) selected = static_cast<int>(i);
    }
    unitDropDown.setSelectedItem(selected);
}

Dune2RLocalEditorMenu::~Dune2RLocalEditorMenu() {
    pGFXManager->setDune2RVisualsEnabled(visualsWereEnabled);
}

const GFXManager::EnhancedUnitEditorInfo* Dune2RLocalEditorMenu::selectedUnit() const {
    const int index = unitDropDown.getSelectedEntryIntData();
    return index >= 0 && index < static_cast<int>(units.size()) ? &units[index] : nullptr;
}

GFXManager::EnhancedUnitState Dune2RLocalEditorMenu::selectedState() const {
    return static_cast<GFXManager::EnhancedUnitState>(
        std::max(0, stateDropDown.getSelectedEntryIntData()));
}

int Dune2RLocalEditorMenu::selectedDirection() const {
    return directionDropDown.getSelectedEntryIntData();
}

int Dune2RLocalEditorMenu::selectedHouse() const {
    return houseDropDown.getSelectedEntryIntData();
}

GFXManager::EnhancedRenderMode Dune2RLocalEditorMenu::selectedMode() const {
    const int value = modeDropDown.getSelectedEntryIntData();
    return value >= 0 ? static_cast<GFXManager::EnhancedRenderMode>(value)
                      : GFXManager::EnhancedRenderMode::FullAnimation;
}

void Dune2RLocalEditorMenu::onUnitChanged(bool) {
    rebuildStateEntries();
}

void Dune2RLocalEditorMenu::onStateChanged(bool) {
    rebuildDirectionEntries();
}

void Dune2RLocalEditorMenu::onDirectionChanged(bool) {
    refreshSelection();
}

void Dune2RLocalEditorMenu::onModeChanged(bool) {
    refreshStatus();
}

void Dune2RLocalEditorMenu::rebuildStateEntries() {
    const int previous = std::max(0, stateDropDown.getSelectedEntryIntData());
    stateDropDown.clearAllEntries();
    const auto* unit = selectedUnit();
    if(!unit) return;
    const int house = selectedHouse() >= 0 ? selectedHouse() : HOUSE_HARKONNEN;
    for(int state = 0; state < static_cast<int>(GFXManager::EnhancedUnitState::Count); ++state) {
        bool available = false;
        for(int direction = 0; direction < 8; ++direction)
            available |= pGFXManager->hasEnhancedUnitAnimation(unit->itemID, house,
                static_cast<GFXManager::EnhancedUnitState>(state), direction);
        stateDropDown.addEntry(std::string(_(kStateLabels[state])) + (available ? "" : _(" (missing)")), state);
    }
    stateDropDown.setSelectedItem(previous);
}

void Dune2RLocalEditorMenu::rebuildDirectionEntries() {
    const int previous = std::max(0, selectedDirection());
    directionDropDown.clearAllEntries();
    const auto* unit = selectedUnit();
    if(!unit) return;
    const int house = selectedHouse() >= 0 ? selectedHouse() : HOUSE_HARKONNEN;
    for(int direction = 0; direction < 8; ++direction) {
        const bool available = pGFXManager->hasEnhancedUnitAnimation(unit->itemID, house, selectedState(), direction);
        directionDropDown.addEntry(std::string(_(kDirectionLabels[direction])) + (available ? "" : _(" (missing)")), direction);
    }
    directionDropDown.setSelectedItem(previous);
}

void Dune2RLocalEditorMenu::refreshSelection() {
    const auto* unit = selectedUnit();
    const int direction = selectedDirection();
    const bool valid = unit && direction >= 0;
    exportButton.setEnabled(valid && dune2RClassicSprite(unit->itemID));
    importButton.setEnabled(valid);
    saveScaleButton.setEnabled(valid);
    resetScaleButton.setEnabled(valid);
    modeDropDown.setEnabled(valid);
    applyButton.setEnabled(valid);
    if(!valid) {
        previewWidget->clearSelection();
        classicWidget->clearSelection();
        return;
    }
    const int house = selectedHouse();
    const int lookupHouse = house >= 0 ? house : HOUSE_HARKONNEN;
    const auto mode = pGFXManager->getEnhancedUnitRenderMode(unit->itemID, lookupHouse, selectedState(), direction);
    for(int i = 0; i < modeDropDown.getNumEntries(); ++i) {
        if(modeDropDown.getEntryIntData(i) == static_cast<int>(mode)) {
            modeDropDown.setSelectedItem(i);
            break;
        }
    }
    const float scale = getDune2RLocalScale(unit->itemID, house, kStateNames[static_cast<int>(selectedState())], direction);
    scaleBox.setText(formatDune2RLocalScale(scale > 0.0f ? scale : 1.0f));
    previewWidget->setSelection(unit->itemID, house, selectedState(), direction);
    classicWidget->setSelection(unit->itemID, house, selectedState(), direction);
    refreshStatus();
}

void Dune2RLocalEditorMenu::refreshStatus(const std::string& message) {
    if(!message.empty()) {
        statusLabel.setText(message);
        return;
    }
    const auto* unit = selectedUnit();
    if(!unit || selectedDirection() < 0) return;
    const int house = selectedHouse() >= 0 ? selectedHouse() : HOUSE_HARKONNEN;
    const bool available = pGFXManager->hasEnhancedUnitAnimation(unit->itemID, house, selectedState(), selectedDirection());
    statusLabel.setText(getItemNameByID(unit->itemID) + " / " + houseDropDown.getSelectedEntry()
        + " / " + _(kStateLabels[static_cast<int>(selectedState())]) + " / " + _(kDirectionLabels[selectedDirection()])
        + (available ? _("\nMounted art shown at right. Save Scale updates the preview.")
                     : _("\nMissing slot: import a local asset here. Cross = no mounted art.")));
}

void Dune2RLocalEditorMenu::onApply() {
    const auto* unit = selectedUnit();
    const int direction = selectedDirection();
    if(unit == nullptr || direction < 0) {
        return;
    }
    if(!pGFXManager->setEnhancedUnitRenderMode(unit->itemID, selectedHouse(),
                                           selectedState(), direction, selectedMode())) {
        refreshStatus(_("Could not save this animation setting."));
        return;
    }
    refreshStatus(_("Renderer saved locally."));
}


void Dune2RLocalEditorMenu::reloadSelection() {
    pGFXManager->reloadEnhancedUnitMounts();
    rebuildStateEntries();
}

void Dune2RLocalEditorMenu::onReloadMounts() {
    reloadSelection();
    refreshStatus(_("Mounted Dune2R assets reloaded; target selection preserved."));
}

void Dune2RLocalEditorMenu::exportClassic(const std::filesystem::path& parent) {
    const auto* unit = selectedUnit();
    const auto* sprite = unit ? dune2RClassicSprite(unit->itemID) : nullptr;
    const int direction = selectedDirection();
    if(!sprite || direction < 0 || direction >= 8) return;
    const int house = selectedHouse() < 0 ? HOUSE_HARKONNEN : selectedHouse();
    const int column = dune2RClassicDirection(sprite->columns, direction);
    const int count = selectedState() == GFXManager::EnhancedUnitState::Movement ? sprite->rows : 1;
    try {
        const auto folder = Dune2RLocalImport::newExportFolder(parent, unit->itemID, direction);
        for(int row = 0; row < count; ++row) {
            auto image = pGFXManager->copyClassicUnitFrame(sprite->base, house, column, sprite->columns,
                                                          row, sprite->rows);
            if(!image) throw std::runtime_error("Cannot read this classic facing.");
            if(sprite->turret >= 0) {
                auto turret = pGFXManager->copyClassicUnitFrame(sprite->turret, house, direction, 8, 0, 1);
                if(!turret) throw std::runtime_error("Cannot read the classic turret.");
                const int w = std::max(image->w, turret->w), h = std::max(image->h, turret->h);
                sdl2::surface_ptr composite{SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32)};
                SDL_Rect basePos{(w - image->w) / 2, (h - image->h) / 2, 0, 0};
                SDL_Rect topPos{(w - turret->w) / 2, (h - turret->h) / 2, 0, 0};
                if(!composite || SDL_FillRect(composite.get(), nullptr, 0)
                   || SDL_BlitSurface(image.get(), nullptr, composite.get(), &basePos)
                   || SDL_BlitSurface(turret.get(), nullptr, composite.get(), &topPos))
                    throw std::runtime_error("Cannot assemble the classic tank.");
                image = std::move(composite);
            }
            const auto path = folder / ("frame-" + std::to_string(row) + ".png");
            if(SavePNG(image.get(), path.u8string().c_str()) != 0)
                throw std::runtime_error("Cannot write PNG. Choose a writable folder.");
        }
        fileBox.setText((folder / "frame-0.png").u8string());
        refreshStatus(_("Classic PNGs saved in ") + folder.filename().string()
                      + _(".\nEdit externally, then use Import Asset for one frame or Browse for a pack."));
    } catch(const std::exception& e) {
        refreshStatus(e.what());
    }
}

void Dune2RLocalEditorMenu::onBrowse() {
    Dune2RLocalFileMenu browser(std::filesystem::u8path(fileBox.getText()));
    browser.showMenu();
    if(!browser.selectedFile().empty()) fileBox.setText(browser.selectedFile().u8string());
}

void Dune2RLocalEditorMenu::onImport() {
    const auto selected = std::filesystem::u8path(fileBox.getText());
    const auto name = selected.filename();
    if(name == "unit.ini" || name == "tile.ini" || name == "building.ini") {
        std::string error;
        std::filesystem::path installed;
        if(!importDune2RLocalPack(selected, error, &installed)) { refreshStatus(error); return; }
        reloadSelection();
        PackComparison comparison(installed);
        comparison.showMenu();
        refreshStatus(_("Local sprite pack installed."));
        return;
    }
    const auto* unit = selectedUnit();
    if(!unit || selectedDirection() < 0) return;
    float scale = 0.0f;
    if(!parseDune2RLocalScale(scaleBox.getText(), scale)) {
        refreshStatus(_("Scale must be a number from 0.1 to 8 (for example 1.0)."));
        return;
    }
    if(fileBox.getText().empty()) {
        refreshStatus(_("Browse to a local asset first."));
        return;
    }
    std::string error;
    if(!importDune2RLocalSprite(std::filesystem::u8path(fileBox.getText()), unit->itemID,
                               selectedHouse(), kStateNames[static_cast<int>(selectedState())],
                               selectedDirection(), scale, error)) {
        refreshStatus(error);
        return;
    }
    reloadSelection();
    refreshStatus(_("Asset imported locally into the selected slot. No upload performed."));
}

void Dune2RLocalEditorMenu::onSaveScale(bool reset) {
    const auto* unit = selectedUnit();
    if(!unit || selectedDirection() < 0) return;
    float scale = 0.0f; // Backend contract: zero removes the scale override.
    if(!reset && !parseDune2RLocalScale(scaleBox.getText(), scale)) {
        refreshStatus(_("Scale must be a number from 0.1 to 8 (for example 1.0)."));
        return;
    }
    std::string error;
    if(!setDune2RLocalScale(unit->itemID, selectedHouse(), kStateNames[static_cast<int>(selectedState())],
                           selectedDirection(), scale, error)) {
        refreshStatus(error);
        return;
    }
    reloadSelection();
    refreshStatus(reset ? _("Scale override reset; asset default restored.") : _("Scale saved locally."));
}

void Dune2RLocalEditorMenu::onTerrainOptions() {
    Dune2RTerrainMenu menu;
    menu.showMenu();
}

void Dune2RLocalEditorMenu::onBack() {
    quit();
}
