/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef DUNE2RLOCALEDITORMENU_H
#define DUNE2RLOCALEDITORMENU_H

#include "MenuBase.h"

#include <FileClasses/GFXManager.h>
#include <GUI/DropDownBox.h>
#include <GUI/Label.h>
#include <GUI/StaticContainer.h>
#include <GUI/TextButton.h>
#include <GUI/TextBox.h>

#include <filesystem>
#include <memory>
#include <vector>

class Dune2RLocalPreviewWidget;

class Dune2RLocalEditorMenu final : public MenuBase {
public:
    Dune2RLocalEditorMenu();
    ~Dune2RLocalEditorMenu() override;

    Dune2RLocalEditorMenu(const Dune2RLocalEditorMenu&) = delete;
    Dune2RLocalEditorMenu(Dune2RLocalEditorMenu&&) = delete;
    Dune2RLocalEditorMenu& operator=(const Dune2RLocalEditorMenu&) = delete;
    Dune2RLocalEditorMenu& operator=(Dune2RLocalEditorMenu&&) = delete;

private:
    void onUnitChanged(bool interactive);
    void onStateChanged(bool interactive);
    void onDirectionChanged(bool interactive);
    void onModeChanged(bool interactive);
    void onApply();
    void onReloadMounts();
    void onBrowse();
    void onImport();
    void exportClassic(const std::filesystem::path& parent);
    void onSaveScale(bool reset);
    void onTerrainOptions();
    void onBack();
    void rebuildStateEntries();
    void rebuildDirectionEntries();
    void refreshSelection();
    void refreshStatus(const std::string& message = "");
    void rebuildUnitEntries();

    const GFXManager::EnhancedUnitEditorInfo* selectedUnit() const;
    GFXManager::EnhancedUnitState selectedState() const;
    int selectedDirection() const;
    GFXManager::EnhancedRenderMode selectedMode() const;
    int selectedHouse() const;
    void reloadSelection();

    StaticContainer windowWidget;
    Label titleLabel;
    Label introLabel;
    Label unitLabel;
    Label stateLabel;
    Label directionLabel;
    Label modeLabel;
    Label houseLabel;
    Label scaleLabel;
    Label classicLabel;
    Label importedLabel;
    Label statusLabel;
    DropDownBox unitDropDown;
    DropDownBox stateDropDown;
    DropDownBox directionDropDown;
    DropDownBox modeDropDown;
    DropDownBox houseDropDown;
    TextBox fileBox;
    TextBox scaleBox;
    TextButton applyButton;
    TextButton reloadButton;
    TextButton terrainButton;
    TextButton exportButton;
    TextButton browseButton;
    TextButton importButton;
    TextButton saveScaleButton;
    TextButton resetScaleButton;
    TextButton backButton;
    bool visualsWereEnabled = false;
    std::unique_ptr<Dune2RLocalPreviewWidget> previewWidget;
    std::unique_ptr<Dune2RLocalPreviewWidget> classicWidget;
    std::vector<GFXManager::EnhancedUnitEditorInfo> units;
};

#endif // DUNE2RLOCALEDITORMENU_H
