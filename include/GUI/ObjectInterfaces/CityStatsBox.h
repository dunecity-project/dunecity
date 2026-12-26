#include <globals.h>
#include <dunecity/CityStructurePopulation.h>
#ifndef CITYSTATSBOX_H
#define CITYSTATSBOX_H

#include <FileClasses/TextManager.h>

#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <structures/StructureBase.h>
#include <structures/ZoneStructure.h>

#include <dunecity/CitySimulation.h>
#include <dunecity/CityEffects.h>

#include <GUI/GUIStyle.h>
#include <GUI/Label.h>
#include <GUI/StaticContainer.h>
#include <GUI/VBox.h>
#include <GUI/ObjectInterfaces/CityStatText.h>

#include <Definitions.h>

#include <misc/string_util.h>

#include <string>

/**
 * CityStatsBox — composable widget cluster that shows city-sim
 * contributions/effects for a selected structure.
 *
 * Displays:
 *   - Role: which SimCity-Classic effect this building maps to
 *   - Pop: people/jobs the structure contributes at its current level
 *           (zones use tile density; non-zone city-role structures use
 *           StructureBase::cityOccupancy_)
 *   - Land value, Pollution, Crime: at the structure's tile
 *
 * Add to any object interface by:
 *   1) calling attachTo(textVBox, themeColor, isZone)
 *   2) calling update(pStructure) inside the interface's update()
 *
 * Every line is shortened to the column width passed to attachTo() (the
 * sidebar interior by default), so long values such as
 * "Pollution: Very Heavy (emits)" no longer run past the sidebar's right edge
 * or widen the column that holds them.
 *
 * Pure presentation; no game state mutation. Safe to instantiate
 * even when city sim isn't initialized — labels just stay blank.
 */
class CityStatsBox {
public:
    void attachTo(VBox& parent, Uint32 color, bool isZone = false, bool showEmissions = false,
                  int columnWidth = SIDEBARWIDTH - 25) {
        forceShowPop_ = isZone;
        columnWidth_  = columnWidth;
        // Vanilla has no city roles, population or municipal services.
        // Do not allocate empty rows or display invented city statistics.
        if (!currentGame || !currentGame->isCitySimEnabled()) return;

        for(auto* label : {&roleLabel_, &populationLabel_, &landValueLabel_,
                           &pollutionLabel_, &emissionsLabel_, &crimeLabel_}) {
            label->setTextFontSize(12);
            label->setTextColor(COLOR_WHITE, COLOR_TRANSPARENT);
        }
        emissionsLabel_.setVisible(false);

        // The zone name above already identifies its role.
        if(!isZone) rows_.add(roleLabel_, columnWidth);
        rows_.add(populationLabel_, columnWidth);
        rows_.add(landValueLabel_, columnWidth);
        if (showEmissions) rows_.add(emissionsLabel_, columnWidth);
        rows_.add(pollutionLabel_, columnWidth);
        rows_.add(crimeLabel_, columnWidth);
        parent.addWidget(&rows_, rows_.height());
    }

    void update(StructureBase* pStructure) {
        if (!pStructure || !currentGame || !currentGame->isCitySimEnabled()) return;

        const int itemID = pStructure->getItemID();
        const auto role = DuneCity::getStructureCityRole(itemID);
        const int maxLevel = DuneCity::getStructureMaxLevel(itemID);

        // Read the level the same way the sim does: tile density for
        // zones, occupancy field for non-zone city-role structures.
        int level = 0;
        ZoneStructure* pZone = dynamic_cast<ZoneStructure*>(pStructure);
        if (pZone && currentGameMap) {
            const Coord loc = pZone->getLocation();
            if (currentGameMap->tileExists(loc.x, loc.y)) {
                level = currentGameMap->getTile(loc.x, loc.y)->getCityZoneDensity();
            }
        } else if (role != DuneCity::CityRole::None) {
            const int occupancy = pStructure->getCityOccupancy();
            level = DuneCity::effectiveCityLevel(itemID, std::max(1, occupancy));
        }

        setFitted(roleLabel_, " " + roleStringFor(itemID));

        // Separate clean wind generation from pollution drifting in from nearby industry.
        const bool isWindtrap = itemID == Structure_WindTrap;
        emissionsLabel_.setVisible(isWindtrap);
        if (isWindtrap) {
            setFitted(emissionsLabel_, _(" Emissions: ")
                + std::to_string(DuneCity::getPollutionEmission(itemID, level)));
        }

        // Pop line: shown for any city-role structure (zones AND the
        // non-zone Refinery/Silo/Radar/etc.) — it's the way the player
        // knows that an "empty" factory has nobody working in it yet.
        const bool showPop = forceShowPop_ || (role != DuneCity::CityRole::None);
        const bool isTurret = itemID == Structure_RocketTurret || itemID == Structure_GunTurret;
        populationLabel_.setVisible(showPop || isTurret);
        if (isTurret) setFitted(populationLabel_, _(" Police: 15%"));
        if (showPop) {
            // A Palace is one residential zone since 2026-11-22 (no commercial half), so it
            // shows a plain population like any residential building.
            const int pop = DuneCity::getStructurePopulation(pStructure, level);
            std::string text = _(" Pop: ") + std::to_string(pop);
            if (maxLevel > 0 && !pZone) {
                text += _(" (lvl ") + std::to_string(level) + "/" + std::to_string(maxLevel) + ")";
            }
            setFitted(populationLabel_, text);
        }

        // Tile-local effects from the live city sim. We always show the
        // raw map values whenever the sim is initialized — even if effect
        // scans haven't run yet they'll be 0/0/0 rather than "—".
        auto* citySim = currentGame ? currentGame->getCitySimulation() : nullptr;
        if (citySim && citySim->isInitialized()) {
            const Coord loc = pStructure->getLocation();
            const auto& lvMap   = citySim->getLandValueMap();
            const auto& polMap  = citySim->getPollutionDensityMap();
            const auto& crMap   = citySim->getCrimeRateMap();

            const int bs = lvMap.getBlockSize();
            const int bx = (loc.x >= 0) ? loc.x / bs : 0;
            const int by = (loc.y >= 0) ? loc.y / bs : 0;

            const int landValue  = lvMap .get(bx, by);
            const int pollution  = polMap.get(bx, by);
            const int crimeRate  = crMap .get(bx, by);

            // Show this building's own emission alongside the tile total.
            const int ownEmission = DuneCity::getPollutionEmission(itemID, level);

            setFitted(landValueLabel_, _(" Value: ") + _(DuneCity::landValueCategory(landValue)));
            if (ownEmission > 0) {
                setFitted(pollutionLabel_, _(" Pollution: ")
                                        + _(DuneCity::pollutionCategory(pollution)) + _(" (emits)"));
            } else {
                setFitted(pollutionLabel_, std::string(isWindtrap ? _(" Local pollution: ") : _(" Pollution: "))
                                        + _(DuneCity::pollutionCategory(pollution)));
            }
            setFitted(crimeLabel_, _(" Crime: ") + _(DuneCity::crimeCategory(crimeRate)));
        } else {
            setFitted(landValueLabel_, _(" Value: \xE2\x80\x94"));
            setFitted(pollutionLabel_, std::string(isWindtrap ? _(" Local pollution: ") : _(" Pollution: "))
                                    + "\xE2\x80\x94");
            setFitted(crimeLabel_, _(" Crime: \xE2\x80\x94"));
        }
        rows_.pack();
    }

private:
    /// Show the longest form of this line that fits the sidebar column, so the
    /// label neither draws past the right edge nor widens its container.
    void setFitted(Label& label, const std::string& text) {
        const int fontSize = label.getTextFontSize();
        label.setText(CityStatText::fit(text, columnWidth_, [fontSize](const std::string& candidate) {
            return GUIStyle::getInstance().getMinimumLabelSize(candidate, fontSize).x;
        }));
    }

    /// Human-readable SC Classic mapping per the spec discussion.
    static std::string roleStringFor(int itemID) {
        switch (itemID) {
            case Structure_ZoneResidential:  return _("Role: Residential");
            case Structure_ZoneCommercial:   return _("Role: Commercial");
            case Structure_ZoneIndustrial:   return _("Role: Industrial");
            case Structure_Refinery:         return _("Role: I-medium");
            case Structure_Silo:             return _("Role: I-light");
            case Structure_Radar:            return _("Role: C-medium");
            case Structure_HighTechFactory:  return _("Role: I-medium");
            case Structure_IX:               return _("Role: C-high");
            case Structure_LightFactory:     return _("Role: I-light");
            case Structure_HeavyFactory:     return _("Role: I-medium");
            case Structure_RepairYard:       return _("Role: I-medium");
            case Structure_StarPort:         return _("Role: Seaport");
            case Structure_Palace:           return _("Role: R Palace");
            case Structure_PoliceStation:    return _("Role: Police");
            case Structure_Barracks:         return _("Role: Infantry");
            case Structure_WOR:              return _("Role: Infantry");
            case Structure_GunTurret:        return _("Park: 1 fountain");
            case Structure_RocketTurret:     return _("Park: 1 fountain");
            case Structure_Wall:             return _("Role: Park bonus");
            case Structure_Park:             return _("Role: Park");
            case Structure_WindTrap:         return _("Role: Wind Power");
            case Structure_NuclearPlant:     return _("Role: Nuclear Power");
            default:                         return _("Role: \xE2\x80\x94");
        }
    }

    /// Rows that close up when one of them hides, so no building's panel shows a hole.
    class PackedRows : public StaticContainer {
    public:
        static constexpr int kRow = 18;
        void add(Label& label, int width) {
            addWidget(&label, Point(0, height()), Point(width, kRow));
        }
        int height() const { return static_cast<int>(containedWidgets.size()) * kRow; }
        void pack() {
            int y = 0;
            for(auto& row : containedWidgets) {
                if(!row.pWidget->isVisible()) continue;
                row.position.y = y;
                y += kRow;
            }
        }
    } rows_;

    Label roleLabel_;
    Label populationLabel_;
    Label landValueLabel_;
    Label pollutionLabel_;
    Label emissionsLabel_;
    Label crimeLabel_;
    bool  forceShowPop_ = false;
    int   columnWidth_  = SIDEBARWIDTH - 25;  ///< drawable width of the column these rows sit in
};

#endif // CITYSTATSBOX_H
