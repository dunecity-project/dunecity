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

#include <dunecity/CityAircraftPolicy.h>
#include <GUI/dune/HouseStatsWindow.h>
#include <GUI/dune/ObservedHouseSelector.h>

#include <globals.h>
#include <Game.h>
#include <House.h>
#include <sand.h>
#include <players/QuantBot.h>
#include <dunecity/CitySimulation.h>

#include <FileClasses/TextManager.h>
#include <misc/format.h>
#include <misc/MenuPalette.h>
#include <mod/ModManager.h>

#include <algorithm>

namespace {

constexpr int kStatsWindowWidth = 620;
constexpr int kStatsWindowHeight = 460;
/// Razor and the Tornie family have more unit types, so their window is taller where the screen allows it.
constexpr int kExtendedStatsWindowHeight = 492;
/// Allocation rows of the 460-line window; a taller one has more.
constexpr int kAllocationRows = 12;
constexpr int kRowHeight = 18;
/// The allocation table's header and its twelve rows are set in 11 point and take 16 lines each,
/// so that the two rows added below the ten slots fit the 460-line window at 640x480.
constexpr int kAllocationRowHeight = 16;
/// Three lines of 10 point under the allocation table.
constexpr int kAllocationNoteHeight = 40;
constexpr int kBodyFontSize = 12;
constexpr int kAllocationNameWidth = 100;
constexpr int kAllocationPerformanceWidth = 102;
constexpr int kAllocationGoalWidth = 62;
constexpr int kAllocationColumnsWidth =
    kAllocationNameWidth + kAllocationPerformanceWidth + kAllocationGoalWidth;
/// Gap kept between a column's widest content and its neighbour.
constexpr int kColumnPadding = 8;
/// The window's own left and right margins, and the gap between the allocation
/// column and the unit table. Named so the table can work out what is left.
constexpr int kSideMargin = 12;
constexpr int kColumnsGap = 10;
/// Narrowest the type column may become. Longer names keep their ellipsis.
constexpr int kMinNameColumnWidth = 76;
/// The traffic helicopter and the two upgraded variants the player asked to keep
/// out of the unit table. The city airplane is listed since it bombs (Stefan,
/// 2026-11-23: "include plane in the unit performance stats").
/// Squad purchases deploy ordinary Soldiers/Troopers, never squad objects.
/// Their combat and census belong to those real types, not empty purchase rows.
constexpr int kHiddenUnitTypes[] = {
    Unit_AmbientHelicopter, Unit_RocketTrike, Unit_EliteLauncher,
    Unit_Infantry, Unit_Troopers, Unit_Infantry5, Unit_Troopers5
};

/// True for a type the unit table never lists, whatever its counters say.
bool isHiddenFromUnitTable(int itemID) {
    // In Razor these two are the Pitbull and the Hurricane, which its houses build.
    if((itemID == Unit_RocketTrike || itemID == Unit_EliteLauncher) && ModManager::instance().isMegaDriveContentActive()) return false;
    if((itemID == Unit_Infantry || itemID == Unit_Troopers) && currentGame != nullptr && currentGame->fieldsSquads()) return false;
    return std::find(std::begin(kHiddenUnitTypes), std::end(kHiddenUnitTypes), itemID)
           != std::end(kHiddenUnitTypes);
}

int statsWindowHeight() {
    return ModManager::instance().usesExtendedUnits() ? kExtendedStatsWindowHeight : kStatsWindowHeight;
}

Uint32 centeredCoordinate(int available, int extent) {
    return static_cast<Uint32>(std::max(0, (available - extent) / 2));
}

void configureSectionHeading(Label& label, const std::string& text) {
    label.setText(text);
    label.setTextFontSize(14);
    label.setTextColor(MenuTheme::accent, COLOR_TRANSPARENT);
}

void configureValueLabel(Label& label, Alignment_Enum alignment = Alignment_Left,
                         int fontSize = kBodyFontSize) {
    label.setTextColor(COLOR_WHITE);
    label.setTextFontSize(fontSize);
    label.setAlignment(alignment);
}

/// The QuantBot running this house autonomously, if any. A house with no bot -
/// a human player's, or one run by another controller - simply has no snapshot.
const QuantBot* houseQuantBot(const House* house) {
    if(house == nullptr) return nullptr;
    for(const auto& player : house->getPlayerList())
        if(const auto* bot = dynamic_cast<const QuantBot*>(player.get())) return bot;
    return nullptr;
}

} // namespace

HouseStatsWindow::HouseStatsWindow()
 : Window(centeredCoordinate(getRendererWidth(), std::min(kStatsWindowWidth, getRendererWidth() - 8)),
          centeredCoordinate(getRendererHeight(), std::min(statsWindowHeight(), getRendererHeight() - 8)),
          std::min(kStatsWindowWidth, getRendererWidth() - 8),
          std::min(statsWindowHeight(), getRendererHeight() - 8)) {

    // Non-modal like the budget window: a read-only readout must never take the
    // map away from the player or the observer.
    setModal(false);

    selectedHouseID = ObservedHouse::initialSelection();

    setWindowWidget(&rootHBox);
    rootHBox.addWidget(HSpacer::create(kSideMargin));
    rootHBox.addWidget(&mainVBox);
    rootHBox.addWidget(HSpacer::create(kSideMargin));

    mainVBox.addWidget(VSpacer::create(8));
    titleLabel.setText(_("Stats"));
    titleLabel.setAlignment(Alignment_HCenter);
    titleLabel.setTextColor(MenuTheme::text, COLOR_TRANSPARENT);
    titleLabel.setTextFontSize(20);
    mainVBox.addWidget(&titleLabel, 26);

    configureValueLabel(houseLabel, Alignment_Left, 14);
    houseHBox.addWidget(&houseLabel);
    nextHouseButton.setText(_("Next house"));
    nextHouseButton.setTooltipText(_("Show the next house in this match (observers only)."));
    nextHouseButton.setOnClick(std::bind(&HouseStatsWindow::onNextHouse, this));
    // A participant has exactly one house to look at, so the control is not
    // offered at all rather than offered and ignored.
    nextHouseButton.setVisible(ObservedHouse::mayBrowse());
    nextHouseButton.setEnabled(ObservedHouse::mayBrowse());
    houseHBox.addWidget(&nextHouseButton, 120);
    mainVBox.addWidget(&houseHBox, 24);
    mainVBox.addWidget(VSpacer::create(4));

    configureSectionHeading(summaryHeadingLabel, _("House summary"));
    leftVBox.addWidget(&summaryHeadingLabel, 18);
    for(auto* label : {&unitsBuiltLabel, &spiceHarvestedLabel, &taxCollectedLabel, &populationLabel}) {
        configureValueLabel(*label);
        leftVBox.addWidget(label, kRowHeight);
    }
    leftVBox.addWidget(VSpacer::create(6));

    configureSectionHeading(allocationHeadingLabel, _("Army allocation"));
    leftVBox.addWidget(&allocationHeadingLabel, 18);
    configureValueLabel(allocationStateLabel);
    leftVBox.addWidget(&allocationStateLabel, kRowHeight);
    configureValueLabel(allocationNameHeader, Alignment_Left, 11);
    configureValueLabel(allocationPerformanceHeader, Alignment_Right, 11);
    configureValueLabel(allocationGoalHeader, Alignment_Right, 11);
    allocationNameHeader.setText(_("Type"));
    allocationPerformanceHeader.setText(_("Performance"));
    allocationGoalHeader.setText(_("Goal %"));
    for(auto* label : {&allocationNameHeader, &allocationPerformanceHeader, &allocationGoalHeader})
        label->setTextColor(MenuTheme::accent, COLOR_TRANSPARENT);
    allocationHeader.addWidget(&allocationNameHeader, kAllocationNameWidth);
    allocationHeader.addWidget(&allocationPerformanceHeader, kAllocationPerformanceWidth);
    allocationHeader.addWidget(&allocationGoalHeader, kAllocationGoalWidth);
    leftVBox.addWidget(&allocationHeader, kAllocationRowHeight);
    const int extraRows = std::max(0, getSize().y - kStatsWindowHeight) / kAllocationRowHeight;
    for(int i = 0; i < kAllocationRows + extraRows; ++i) {
        auto& row = *allocationRows.emplace_back(std::make_unique<AllocationRow>());
        configureValueLabel(row.name, Alignment_Left, 11);
        configureValueLabel(row.performance, Alignment_Right, 11);
        configureValueLabel(row.goal, Alignment_Right, 11);
        row.box.addWidget(&row.name, kAllocationNameWidth);
        row.box.addWidget(&row.performance, kAllocationPerformanceWidth);
        row.box.addWidget(&row.goal, kAllocationGoalWidth);
        leftVBox.addWidget(&row.box, kAllocationRowHeight);
    }
    allocationNoteLabel.setTextColor(COLOR_LIGHTGREY);
    allocationNoteLabel.setTextFontSize(10);
    allocationNoteLabel.setAlignment(Alignment_Left);
    leftVBox.addWidget(&allocationNoteLabel, kAllocationNoteHeight);
    leftVBox.addWidget(Spacer::create());

    configureSectionHeading(tableHeadingLabel, _("Units"));
    tableVBox.addWidget(&tableHeadingLabel, 18);
    measureTableColumns();
    configureValueLabel(headerName);
    configureValueLabel(headerActive, Alignment_Right);
    configureValueLabel(headerKills, Alignment_Right);
    configureValueLabel(headerDeaths, Alignment_Right);
    configureValueLabel(headerDamage, Alignment_Right);
    headerName.setText(_("Type"));
    headerActive.setText(_("Active"));
    headerKills.setText(_("Kills"));
    headerDeaths.setText(_("Deaths"));
    headerDamage.setText(_("Damage"));
    for(auto* header : {&headerName, &headerActive, &headerKills, &headerDeaths, &headerDamage})
        header->setTextColor(MenuTheme::accent, COLOR_TRANSPARENT);
    tableHeaderHBox.addWidget(&headerName, nameColumnWidth);
    tableHeaderHBox.addWidget(&headerActive, activeColumnWidth);
    tableHeaderHBox.addWidget(&headerKills, killsColumnWidth);
    tableHeaderHBox.addWidget(&headerDeaths, deathsColumnWidth);
    tableHeaderHBox.addWidget(&headerDamage, damageColumnWidth);
    tableVBox.addWidget(&tableHeaderHBox, kRowHeight);

    // One page of rows, sized to the space this window actually has. A longer
    // list is paged rather than clipped, so every row stays fully readable at
    // the smallest supported display.
    const int tableHeight = std::max(kRowHeight * 3, getSize().y - 190);
    buildRows(std::max(3, tableHeight / kRowHeight));

    configureValueLabel(emptyStateLabel);
    emptyStateLabel.setText("");
    tableVBox.addWidget(&emptyStateLabel, kRowHeight);
    tableVBox.addWidget(Spacer::create());

    previousPageButton.setText("<");
    previousPageButton.setOnClick(std::bind(&HouseStatsWindow::onPreviousPage, this));
    nextPageButton.setText(">");
    nextPageButton.setOnClick(std::bind(&HouseStatsWindow::onNextPage, this));
    configureValueLabel(pageLabel, Alignment_HCenter);
    pagingHBox.addWidget(&previousPageButton, 32);
    pagingHBox.addWidget(&pageLabel);
    pagingHBox.addWidget(&nextPageButton, 32);
    tableVBox.addWidget(&pagingHBox, 24);

    columnsHBox.addWidget(&leftVBox);
    columnsHBox.addWidget(HSpacer::create(kColumnsGap));
    columnsHBox.addWidget(&tableVBox);
    mainVBox.addWidget(&columnsHBox);

    closeButton.setText(_("Close"));
    closeButton.setOnClick(std::bind(&HouseStatsWindow::onClose, this));
    buttonsHBox.addWidget(Spacer::create());
    buttonsHBox.addWidget(&closeButton, 120);
    buttonsHBox.addWidget(Spacer::create());
    mainVBox.addWidget(&buttonsHBox, 30);
    mainVBox.addWidget(VSpacer::create(8));

    refresh();
}

HouseStatsWindow::~HouseStatsWindow() = default;

void HouseStatsWindow::measureTableColumns() {
    auto& style = GUIStyle::getInstance();
    // A count column has to hold its own header and the widest number it can
    // carry, measured in the font actually in use, so that no translated header
    // overflows and no number ever has to be shortened.
    auto countColumn = [&](const std::string& header, const std::string& widestNumber) {
        return static_cast<int>(std::max(style.getTextWidth(header, kBodyFontSize),
                                         style.getTextWidth(widestNumber, kBodyFontSize)))
               + kColumnPadding;
    };
    activeColumnWidth = countColumn(_("Active"), "00000");
    killsColumnWidth = countColumn(_("Kills"), "000000");
    deathsColumnWidth = countColumn(_("Deaths"), "000000");
    damageColumnWidth = countColumn(_("Damage"), "00000000");

    // What the counts do not need is the type column's. The allocation column
    // on the left keeps its own width plus one padding of slack, so a fifth
    // count column can never squeeze it.
    const int available = getSize().x - 2 * kSideMargin - kColumnsGap
                          - kAllocationColumnsWidth - kColumnPadding;
    nameColumnWidth = std::max(kMinNameColumnWidth,
                               available - activeColumnWidth - killsColumnWidth
                                   - deathsColumnWidth - damageColumnWidth);
}

void HouseStatsWindow::buildRows(int rowCount) {
    rowsPerPage = rowCount;
    rows.clear();
    rows.reserve(static_cast<size_t>(rowCount));
    for(int i = 0; i < rowCount; ++i) {
        auto row = std::make_unique<UnitRow>();
        configureValueLabel(row->name);
        for(auto* count : {&row->active, &row->kills, &row->deaths, &row->damage})
            configureValueLabel(*count, Alignment_Right);
        row->box.addWidget(&row->name, nameColumnWidth);
        row->box.addWidget(&row->active, activeColumnWidth);
        row->box.addWidget(&row->kills, killsColumnWidth);
        row->box.addWidget(&row->deaths, deathsColumnWidth);
        row->box.addWidget(&row->damage, damageColumnWidth);
        tableVBox.addWidget(&row->box, kRowHeight);
        rows.push_back(std::move(row));
    }
}

void HouseStatsWindow::onClose() {
    Window* pParentWindow = dynamic_cast<Window*>(getParent());
    if(pParentWindow != nullptr) {
        pParentWindow->closeChildWindow();
    }
}

void HouseStatsWindow::onNextHouse() {
    const int next = ObservedHouse::next(selectedHouseID);
    if(next == selectedHouseID) return;      // A participant stays on their own house.
    selectedHouseID = next;
    page = 0;
    ledgerSampled = false;
    refresh();
}

void HouseStatsWindow::onPreviousPage() {
    if(page > 0) {
        --page;
        refreshTable();
    }
}

void HouseStatsWindow::onNextPage() {
    const int pages = std::max(1, (static_cast<int>(ledger.size()) + rowsPerPage - 1) / rowsPerPage);
    if(page + 1 < pages) {
        ++page;
        refreshTable();
    }
}

std::string HouseStatsWindow::fitText(const std::string& text, int width, int fontSize) {
    if(GUIStyle::getInstance().getTextWidth(text, fontSize) <= width) return text;
    std::string shortened = text;
    while(!shortened.empty()
          && GUIStyle::getInstance().getTextWidth(shortened + "...", fontSize) > width) {
        shortened.pop_back();
    }
    return shortened + "...";
}

void HouseStatsWindow::draw(Point position) {
    refresh();
    Window::draw(position);
}

void HouseStatsWindow::refresh() {
    const House* house = ObservedHouse::resolve(selectedHouseID);
    if(house != nullptr) selectedHouseID = house->getHouseID();
    houseLabel.setText(fmt::sprintf("%s: %s", _("House"), ObservedHouse::name(house)));
    refreshSummary(house);
    refreshAllocation(house);

    // The ledger is an array walk over the unit types, not over the world, and
    // it is resampled on a low cadence rather than every frame.
    const Uint32 now = currentGame != nullptr ? currentGame->getGameCycleCount() : 0;
    if(!ledgerSampled || lastLedgerHouseID != selectedHouseID
       || now - lastLedgerCycle >= MILLI2CYCLES(1000)) {
        refreshLedger(house);
        lastLedgerCycle = now;
        lastLedgerHouseID = selectedHouseID;
        ledgerSampled = true;
    }
    refreshTable();
}

void HouseStatsWindow::refreshSummary(const House* house) {
    if(house == nullptr) {
        for(auto* label : {&unitsBuiltLabel, &spiceHarvestedLabel, &taxCollectedLabel, &populationLabel})
            label->setText("-");
        return;
    }

    // The refinery counter stores gross income after this house's fixed
    // multiplier. Undo it to show spice delivered rather than multiplied cash.
    unitsBuiltLabel.setText(fmt::sprintf("%s: %d", _("Units produced"), house->getNumBuiltUnits()));
    spiceHarvestedLabel.setText(fmt::sprintf("%s: %d", _("Spice harvested"),
        (house->getHarvestedSpice() / house->getSpiceIncomeMultiplier()).lround()));

    auto* citySim = currentGame != nullptr ? currentGame->getCitySimulation() : nullptr;
    const bool cityEconomy = citySim != nullptr && citySim->isInitialized();
    if(cityEconomy) {
        taxCollectedLabel.setText(fmt::sprintf("%s: %d", _("Tax collected"),
                                               house->getCityTaxReceipts().lround()));
        // This house's own live city population, never the map's and never the
        // viewer's: the per-house city state, at the same display scale the
        // sidebar pill uses.
        const auto& state = citySim->getHouseState(house->getHouseID());
        populationLabel.setText(fmt::sprintf("%s: %d", _("Population"),
            state.getTotalPop() * DuneCity::CitySimulation::kPopDisplayMultiplier));
    } else {
        // No city economy in this match: there is no tax and no population to
        // report, and inventing one would be worse than saying so.
        taxCollectedLabel.setText(fmt::sprintf("%s: %s", _("Tax collected"), _("N/A")));
        populationLabel.setText(fmt::sprintf("%s: %s", _("Population"), _("N/A")));
    }
}

void HouseStatsWindow::refreshAllocation(const House* house) {
    auto clearRows = [&]() {
        for(auto& row : allocationRows) {
            row->name.setText(""); row->performance.setText(""); row->goal.setText("");
        }
        for(auto* label : {&allocationNameHeader, &allocationPerformanceHeader, &allocationGoalHeader})
            label->setVisible(false);
    };
    const QuantBot* bot = houseQuantBot(house);
    if(bot == nullptr) {
        allocationStateLabel.setText(_("No QuantBot on this house"));
        clearRows();
        allocationNoteLabel.setText("");
        return;
    }

    const auto& snapshot = bot->getAllocationSnapshot();
    if(!snapshot.ready) {
        // A normal save does not carry this observational snapshot, so after a
        // load it is honestly reported as pending until the next build pass.
        allocationStateLabel.setText(bot->getDifficultyName() + " - "
                                     + _("awaiting production pass"));
        clearRows();
        allocationNoteLabel.setText(_("Performance and Goal appear at the next\nproduction pass of this house."));
        return;
    }

    allocationStateLabel.setText(bot->getDifficultyName()
        + fmt::sprintf(" | %s %d | ", _("cycle"), static_cast<int>(snapshot.cycle))
        + (snapshot.learning ? _("measured") : _("opening")));

    const int houseID = house->getHouseID();
    const auto& trooper = currentGame->objectData.data[Unit_Trooper][houseID];
    const auto& soldier = currentGame->objectData.data[Unit_Soldier][houseID];
    const bool hasInfantrySnapshot = snapshot.trooper.itemID != 0 || snapshot.soldier.itemID != 0;
    const bool trooperAllocated = hasInfantrySnapshot
        ? snapshot.trooper.allocated : (trooper.enabled && trooper.price > 0);
    const bool soldierAllocated = hasInfantrySnapshot && snapshot.soldier.allocated;
    const int trooperQuotaBps = hasInfantrySnapshot ? snapshot.trooper.targetBps : snapshot.infantryQuotaBps;
    const int soldierQuotaBps = hasInfantrySnapshot ? snapshot.soldier.targetBps : 0;
    UnitMixPolicy::Mix rawVehicleBps{};
    UnitMixPolicy::Slots allocatedSlots{};
    for(size_t slot = 0; slot < snapshot.slots.size(); ++slot) {
        rawVehicleBps[slot] = snapshot.slots[slot].targetBps;
        allocatedSlots[slot] = snapshot.slots[slot].allocated;
    }
    const auto displayShares = UnitMixPolicy::displayArmyShares(
        rawVehicleBps, allocatedSlots, trooperQuotaBps, trooperAllocated, soldierQuotaBps, soldierAllocated);

    for(auto* label : {&allocationNameHeader, &allocationPerformanceHeader, &allocationGoalHeader})
        label->setVisible(true);
    // One line for each unit type, also where a mod's types share a slot of the mix. What the house can
    // neither build nor ever had is left out.
    struct Line { std::string name; int64_t score; int goalBps; bool allocated; };
    std::vector<Line> lines;
    auto types = snapshot.types;
    if(types.empty()) // Not saved: the slots alone until the next production pass.
        for(size_t slot = 0; slot < snapshot.slots.size(); ++slot)
            types.push_back({snapshot.slots[slot].itemID, slot, snapshot.slots[slot].score, 10000, snapshot.slots[slot].allocated});
    for(size_t first = 0; first < types.size();) {
        const size_t slot = types[first].slot;
        const size_t linesBefore = lines.size();
        int left = displayShares.slots[slot];
        for(; first < types.size() && types[first].slot == slot; ++first) {
            const auto& type = types[first];
            const int item = static_cast<int>(type.itemID);
            const bool had = house->getNumItems(item) > 0 || house->getNumLostItems(item) > 0 || house->getCombatReward(item).total() > 0;
            if(!type.allocated && !had) continue;
            const int goalBps = type.allocated ? displayShares.slots[slot] * type.shareBps / 10000 : 0;
            left -= goalBps;
            lines.push_back({unitName(item), type.score, goalBps, type.allocated});
        }
        // The rounding goes to the slot's largest type, so that the column still adds up to 100%.
        Line* largest = nullptr;
        for(size_t i = linesBefore; i < lines.size(); ++i)
            if(lines[i].allocated && (largest == nullptr || lines[i].goalBps > largest->goalBps)) largest = &lines[i];
        if(largest != nullptr) largest->goalBps += left;
    }
    // Soldiers/Raiders (Barracks) and Troopers/Rocket Troopers (WOR) each carry their own
    // explored snapshot score and whole-army share, alongside vehicles, adding up to 100%.
    const bool hadSoldier = house->getNumItems(Unit_Soldier) > 0 || house->getNumLostItems(Unit_Soldier) > 0
        || house->getCombatReward(Unit_Soldier).total() > 0;
    const bool barracksAllowed = currentGame->objectData.data[Structure_Barracks][houseID].builder != ItemID_Invalid;
    if(soldierAllocated || (hadSoldier && barracksAllowed && soldier.enabled && soldier.price > 0)) {
        const int64_t score = hasInfantrySnapshot ? snapshot.soldier.score
            : UnitMixPolicy::performanceScore(
                house->getCombatReward(Unit_Soldier).total(),
                int64_t(house->getNumLostItems(Unit_Soldier)) * soldier.price * 1000, soldier.price * 1000);
        lines.push_back({unitName(Unit_Soldier), score, displayShares.soldierBps, soldierAllocated});
    }
    const bool hadTrooper = house->getNumItems(Unit_Trooper) > 0 || house->getNumLostItems(Unit_Trooper) > 0
        || house->getCombatReward(Unit_Trooper).total() > 0;
    if(trooperAllocated || (hadTrooper && trooper.enabled && trooper.price > 0)) {
        const int64_t score = hasInfantrySnapshot ? snapshot.trooper.score
            : UnitMixPolicy::performanceScore(
                house->getCombatReward(Unit_Trooper).total(),
                int64_t(house->getNumLostItems(Unit_Trooper)) * trooper.price * 1000, trooper.price * 1000);
        lines.push_back({unitName(Unit_Trooper), score, displayShares.trooperBps, trooperAllocated});
    }
    const int flights = house->getNumLostItems(Unit_AmbientAirplane);
    const bool planes = currentGame->isCitySimEnabled()
        && (flights > 0 || house->getNumItems(Structure_Airport) > 0 || house->getNumItems(Unit_AmbientAirplane) > 0);
    // On a low screen the smallest shares go first; the note says so. Reserve the bottom row
    // for City Airplane only when planes are actually shown.
    const size_t room = planes ? allocationRows.size() - 1 : allocationRows.size();
    size_t leftOut = 0;
    for(; lines.size() > room; ++leftOut)
        lines.erase(std::min_element(lines.begin(), lines.end(),
            [](const Line& a, const Line& b) { return a.goalBps < b.goalBps; }));
    for(size_t i = 0; i < allocationRows.size(); ++i) {
        auto& row = *allocationRows[i];
        if(i >= lines.size()) {
            row.name.setText(""); row.performance.setText(""); row.goal.setText("");
            continue;
        }
        const auto& line = lines[i];
        row.name.setText(fitText(line.name, kAllocationNameWidth - 4, 11));
        // Not producible in that pass: the house has no intended share for it.
        row.performance.setText(line.allocated ? fmt::sprintf("x%.1f", static_cast<double>(line.score) / 1000000.0) : "-");
        row.goal.setText(line.allocated ? fmt::sprintf("%d.%02d", line.goalBps / 100, line.goalBps % 100) : "-");
    }
    // The city airplane is scored the same way (the value its bombs and crashes destroyed per
    // credit of planes flown; "include planes in the performance scores so we know how cost
    // effective it is compared to other units"). It is bought when that score reaches the house's
    // buy score, so its per cent is the score as a share of the buy score: 100 or more and the
    // house buys. Shown once the house has an Airport or has flown a plane.
    const int64_t buyScore = bot->getCityPlaneBuyScore();
    {
        if(planes) {
            auto& row = *allocationRows[lines.size()];
            const int64_t score = DuneCity::CityAircraft::planePerformanceScore(
                house->getCombatReward(Unit_AmbientAirplane).total(), flights, DuneCity::CityAircraft::planePrice());
            row.name.setText(fitText(unitName(Unit_AmbientAirplane), kAllocationNameWidth - 4, 11));
            row.performance.setText(fmt::sprintf("x%.1f", static_cast<double>(score) / 1000000.0));
            if(buyScore <= 0) {
                row.goal.setText("-");   // no build pass has set the buy score yet
            } else {
                const int64_t bps = std::min<int64_t>(99999, score * 10000 / buyScore);
                row.goal.setText(fmt::sprintf("%d.%02d", static_cast<int>(bps / 100), static_cast<int>(bps % 100)));
            }
        }
    }

    // Short legend matching the table above.
    std::string note = std::string(_("Performance x: score. Goal %: share of army value.")) + "\n";
    if(snapshot.antiAirFloorBps > 0) {
        const int vehicleBudget = std::max(0, 10000 - displayShares.trooperBps - displayShares.soldierBps);
        const int displayFloorBps = static_cast<int>(int64_t(snapshot.antiAirFloorBps) * vehicleBudget / 10000);
        note += fmt::sprintf("%s %d.%02d%%", _("Anti-air floor:"),
                             displayFloorBps / 100, displayFloorBps % 100);
    } else note += _("- = can't be built now.");
    if(leftOut > 0) note += " " + fmt::sprintf(_("%d smaller ones not shown."), static_cast<int>(leftOut));
    if(planes && buyScore > 0)
        note += "\n" + fmt::sprintf(_("City Airplane %%: of its buy score x%.1f; buys at 100."),
                                    static_cast<double>(buyScore) / 1000000.0);
    else if(planes)
        note += "\n" + std::string(_("City Airplane %: of its buy score; buys at 100."));
    allocationNoteLabel.setText(note);
}

std::string HouseStatsWindow::unitName(int itemID) {
    if(itemID == Unit_AmbientAirplane) return _("City Airplane");
    if(ModManager::instance().isMegaDriveContentActive())
        if(const char* name = megaDriveHackItemName(ModManager::instance().getMegaDriveHack(), itemID)) return name;
    return getItemNameByID(itemID);
}

void HouseStatsWindow::refreshLedger(const House* house) {
    ledger.clear();
    if(house == nullptr || currentGame == nullptr) return;
    for(int item = 0; item < Num_ItemID; ++item) {
        if(!isUnit(item)) continue;
        // Excluded before any counter is read: these types stay out of the table
        // even when they are enabled, owned, or carry ledger history.
        if(isHiddenFromUnitTable(item)) continue;
        const auto& reward = house->getCombatReward(item);
        const int deaths = house->getNumLostItems(item);
        // Registered units of this type from the existing house census.
        // Constant time per type and no world scan, so the
        // column costs the same whatever the army size.
        const int active = house->getNumItems(item);
        // Kills credited to this type as the attacker, the real hit points it
        // removed, and the units of this type this house lost. getNumKilledItems()
        // counts victims of that type and is deliberately not used here.
        const int64_t damageHp = reward.hpRemovedMilli / 1000;
        // Only what the house has or had: rows of zeros pushed the Troopers of a Razor house to page two.
        if(active <= 0 && reward.kills == 0 && deaths <= 0 && damageHp <= 0) continue;
        ledger.push_back({static_cast<Uint32>(item), unitName(item),
                          active, reward.kills, deaths, damageHp});
    }
}

void HouseStatsWindow::refreshTable() {
    const int pages = std::max(1, (static_cast<int>(ledger.size()) + rowsPerPage - 1) / rowsPerPage);
    page = std::clamp(page, 0, pages - 1);
    const size_t first = static_cast<size_t>(page) * static_cast<size_t>(rowsPerPage);
    for(size_t i = 0; i < rows.size(); ++i) {
        const size_t index = first + i;
        auto& row = *rows[i];
        if(index >= ledger.size()) {
            for(auto* label : {&row.name, &row.active, &row.kills, &row.deaths, &row.damage})
                label->setText("");
            continue;
        }
        const auto& entry = ledger[index];
        row.name.setText(fitText(entry.name, nameColumnWidth - 4, kBodyFontSize));
        row.active.setText(std::to_string(entry.active));
        row.kills.setText(std::to_string(entry.kills));
        row.deaths.setText(std::to_string(entry.deaths));
        row.damage.setText(std::to_string(entry.damageHp));
    }
    emptyStateLabel.setText(ledger.empty() ? _("No unit records yet") : "");
    pageLabel.setText(pages > 1 ? fmt::sprintf("%d / %d", page + 1, pages) : "");
    previousPageButton.setEnabled(page > 0);
    nextPageButton.setEnabled(page + 1 < pages);
    previousPageButton.setVisible(pages > 1);
    nextPageButton.setVisible(pages > 1);
}
