#ifndef DUNECITY_UNIT_ORDERS_H
#define DUNECITY_UNIT_ORDERS_H

#include <FileClasses/TextManager.h>
#include <FormationOrders.h>
#include <Game.h>
#include <GUI/ObjectInterfaces/FormationBar.h>
#include <GUI/ObjectInterfaces/UnitCommandTooltips.h>
#include <GUI/SidebarButton.h>
#include <GUI/StaticContainer.h>
#include <dunecity/HospitalCare.h>
#include <globals.h>
#include <WeaponRangeOverlay.h>
#include <mod/ModManager.h>
#include <structures/ZoneStructure.h>
#include <units/Devastator.h>
#include <units/GroundUnit.h>
#include <units/HarvesterHelpers.h>
#include <units/MCV.h>
#include <units/SandWorm.h>
#include <units/UnitBase.h>

#include <array>
#include <vector>

/**
    What the selected units can be told, for one unit and for a group alike: the orders as icons
    with captions, the formation choice (two or more ground units), and the stances as captions.
    Orders the selection cannot carry out take no place. On a screen too short for the captions the
    orders become bare icons, so every stance stays in reach.
*/
class UnitOrders : public StaticContainer {
public:
    enum Order { Move, Attack, Patrol, Paths, Range, Drop, Capture, Sabotage, Return, Deploy, Destruct, Bloom, Heal, Repair, kOrders };
    static constexpr int kStances = 8;

    explicit UnitOrders(int availableHeight) : availableHeight(availableHeight) {
        using SidebarIcons::Icon;
        const auto cursorOrder = [this](Order order, Icon icon, const std::string& caption, const std::string& tip, int mode) {
            addOrder(order, icon, caption, tip, [mode]() { currentGame->setCursorMode(mode); });
            orders[order].setToggleButton(true);
        };
        cursorOrder(Move, Icon::Move, _("Move"), UnitCommandTooltips::move(), Game::CursorMode_Move);
        cursorOrder(Attack, Icon::Attack, _("Attack"), UnitCommandTooltips::attackMove(), Game::CursorMode_Attack);
        cursorOrder(Patrol, Icon::Patrol, _("Patrol"), UnitCommandTooltips::patrol(), Game::CursorMode_Patrol);
        addOrder(Paths, Icon::Paths, _("Paths"), UnitCommandTooltips::movementPaths(), []() { currentGame->toggleMovementPaths(); });
        orders[Paths].setToggleButton(true);
        addOrder(Range, Icon::Range, _("Range"), UnitCommandTooltips::weaponRanges(), []() { currentGame->toggleWeaponRanges(); });
        orders[Range].setToggleButton(true);
        cursorOrder(Drop, Icon::Drop, _("Airlift"), UnitCommandTooltips::carryallDrop(), Game::CursorMode_CarryallDrop);
        cursorOrder(Capture, Icon::Capture, _("Capture"), UnitCommandTooltips::capture(ZoneStructure::garrisonsEnabled()), Game::CursorMode_Capture);
        cursorOrder(Sabotage, Icon::Destruct, _("Sabotage"), UnitCommandTooltips::sabotageBuilding(), Game::CursorMode_Capture);
        addOrder(Return, Icon::Return, _("Return"), UnitCommandTooltips::returnHarvester(), []() {
            forEachSelected([](ObjectBase* object) { if(isHarvesterLikeObject(object)) harvesterHandleReturnClick(object); });
        });
        addOrder(Deploy, Icon::Deploy, _("Deploy"), UnitCommandTooltips::deploy(), []() {
            forEachSelected([](ObjectBase* object) { if(auto* mcv = dynamic_cast<MCV*>(object)) mcv->handleDeployClick(); });
        });
        addOrder(Destruct, Icon::Destruct, _("Destruct"), UnitCommandTooltips::destruct(), []() {
            forEachSelected([](ObjectBase* object) {
                if(auto* devastator = dynamic_cast<Devastator*>(object)) devastator->handleStartDevastateClick();
            });
        });
        orders[Destruct].setDanger(true);
        // The Fremen Palace worm's Spice Bloom (Sandworm::doSpiceBloom): pick a spot, it bursts there.
        cursorOrder(Bloom, Icon::Bloom, _("Bloom"),
                    _("Spice Bloom: the worm goes to a spot on the sand and bursts into a spice field"), Game::CursorMode_SpiceBloom);
        cursorOrder(Heal, Icon::Heal, _("Heal"), UnitCommandTooltips::heal(), Game::CursorMode_Heal);
        addOrder(Repair, Icon::Repair, _("Repair"), UnitCommandTooltips::repairUnit(), []() {
            forEachSelected([](ObjectBase* object) {
                auto* unit = dynamic_cast<GroundUnit*>(object);
                if(unit != nullptr && unit->getHealth() < unit->getMaxHealth()) unit->handleSendToRepairClick();
            });
        });

        addWidget(&formationBar, Point(0, 0), Point(FormationBar::kWidth, FormationBar::kButtonHeight));

        addStance(0, GUARD, _("Guard"), UnitCommandTooltips::guard());
        addStance(1, AREAGUARD, _("Area"), UnitCommandTooltips::areaGuard());
        addStance(2, HOLD, _("Hold"), UnitCommandTooltips::hold());
        addStance(3, AMBUSH, _("Ambush"), UnitCommandTooltips::ambush());
        addStance(4, HUNT, _("Hunt"), UnitCommandTooltips::hunt());
        addStance(5, RETREAT, _("Retreat"), UnitCommandTooltips::retreat());
        addStance(6, STOP, _("Stop"), UnitCommandTooltips::stop());
        addStance(7, SABOTAGE, _("Sabotage"), UnitCommandTooltips::sabotage(_("Infantry will hunt enemy buildings to capture them")));

        shareFontSize(orders);
        shareFontSize(stances);
        update();
    }

    /// Shows what the current selection can do and holds down the orders and the stance in effect.
    void update() {
        const int cursor = currentGame->currentCursorMode;
        orders[Move].setToggleState(cursor == Game::CursorMode_Move);
        orders[Attack].setToggleState(cursor == Game::CursorMode_Attack);
        orders[Patrol].setToggleState(cursor == Game::CursorMode_Patrol);
        orders[Drop].setToggleState(cursor == Game::CursorMode_CarryallDrop);
        orders[Capture].setToggleState(cursor == Game::CursorMode_Capture);
        orders[Sabotage].setToggleState(cursor == Game::CursorMode_Capture);
        orders[Bloom].setToggleState(cursor == Game::CursorMode_SpiceBloom);
        orders[Heal].setToggleState(cursor == Game::CursorMode_Heal);
        orders[Paths].setToggleState(settings.general.showMovementPaths);
        orders[Range].setToggleState(settings.general.showWeaponRanges);

        std::array<bool, kOrders> can{};
        can[Move] = can[Patrol] = can[Paths] = true;
        bool carryalls = false, captors = false;
        int units = 0, ownGroundUnits = 0;
        std::array<bool, kStances> shared;
        shared.fill(true);
        // Repairs: infantry under Hospital Care heal only at a Hospital (HospitalCare.h).
        using DuneCity::HospitalCare::RepairButton;
        bool canRepair = false, soldiers = false, vehicles = false, saboteurs = false;

        forEachSelected([&](ObjectBase* object) {
            const auto* unit = dynamic_cast<const UnitBase*>(object);
            if(unit == nullptr) return;
            ++units;
            const bool captor = unit->canCaptureStructures();
            captors |= captor;
            can[Sabotage] |= unit->getItemID() == Unit_Saboteur;
            for(int i = 0; i < kStances; ++i)
                if(kStanceModes[i] != SABOTAGE || captor) shared[i] = shared[i] && unit->getAttackMode() == kStanceModes[i];
            ownGroundUnits += unit->getOwner() == pLocalHouse && FormationOrders::eligible(unit);
            can[Attack] |= unit->canAttack();
            can[Range] |= WeaponRangeOverlay::shows(*unit);
            can[Heal] |= unit->canHeal();
            can[Return] |= isHarvesterLikeUnit(unit->getItemID());
            can[Deploy] |= unit->getItemID() == Unit_MCV;
            can[Destruct] |= unit->getItemID() == Unit_Devastator;
            carryalls |= unit->getOwner()->hasCarryalls();
            if(const auto* worm = dynamic_cast<const Sandworm*>(unit)) can[Bloom] = worm->isPalaceWorm();
            if(unit->getHealth() < unit->getMaxHealth()) {
                can[Repair] = true;
                const RepairButton repair = DuneCity::HospitalCare::repairButtonFor(unit);
                canRepair |= repair == RepairButton::RepairYard || repair == RepairButton::Hospital;
                (repair == RepairButton::RepairYard ? vehicles : soldiers) = true;
                saboteurs |= repair != RepairButton::RepairYard && repair != RepairButton::Hospital
                             && repair != RepairButton::NeedsHospital;
            }
        });
        // One worm bursts at one spot.
        can[Bloom] = can[Bloom] && units == 1;
        can[Capture] = captors && (!currentGame->isCitySimEnabled() || ZoneStructure::garrisonsEnabled());
        can[Drop] = carryalls && currentGame->getGameInitSettings().getGameOptions().manualCarryallDrops;

        orders[Repair].setEnabled(canRepair);
        const std::string tip = !soldiers || vehicles ? UnitCommandTooltips::repairUnit()
            : canRepair ? UnitCommandTooltips::healAtHospital()
            : saboteurs && units == 1 ? UnitCommandTooltips::saboteurCannotHeal() : UnitCommandTooltips::needsHospital();
        if(orders[Repair].getTooltipText() != tip) orders[Repair].setTooltipText(tip);

        for(int i = 0; i < kStances; ++i) stances[i].setToggleState(shared[i]);
        formationBar.refresh();
        arrange(can, ownGroundUnits >= FormationOrders::kMinPlayerGroup,
                captors && ModManager::instance().isTornieFamilyContentActive());
    }

    std::array<SidebarButton, kOrders> orders;
    std::array<SidebarButton, kStances> stances;
    FormationBar formationBar;

private:
    static constexpr std::array<ATTACKMODE, kStances> kStanceModes{GUARD, AREAGUARD, HOLD, AMBUSH, HUNT, RETREAT, STOP, SABOTAGE};

    template<class Action>
    static void forEachSelected(Action action) {
        for(const Uint32 id : currentGame->getSelectedList())
            if(ObjectBase* object = currentGame->getObjectManager().getObject(id)) action(object);
    }

    void addOrder(Order order, SidebarIcons::Icon icon, const std::string& caption, const std::string& tip, std::function<void()> action) {
        SidebarButton& button = orders[order];
        button.setIcon(icon);
        button.setCaption(caption);
        button.setTooltipText(tip);
        button.setOnClick(std::move(action));
        addWidget(&button, Point(0, 0), Point(SidebarGrid::columnWidth(2), SidebarGrid::kIconRow));
    }

    void addStance(int index, ATTACKMODE mode, const std::string& caption, const std::string& tip) {
        SidebarButton& button = stances[index];
        button.setLayout(SidebarButton::Layout::CaptionOnly);
        button.setCaption(caption);
        button.setTooltipText(tip);
        button.setToggleButton(true);
        button.setOnClick([this, mode]() { setStance(mode); });
        addWidget(&button, Point(0, 0), Point(SidebarGrid::columnWidth(2), SidebarGrid::kStanceRow));
    }

    template<class Buttons>
    static void shareFontSize(Buttons& buttons) {
        std::vector<const SidebarButton*> group;
        for(const SidebarButton& button : buttons) group.push_back(&button);
        const int size = SidebarButton::commonFontSize(group, SidebarGrid::columnWidth(2));
        for(SidebarButton& button : buttons) button.setFontSize(size);
    }

    void setStance(ATTACKMODE mode) {
        UnitBase* last = nullptr;
        forEachSelected([&](ObjectBase* object) {
            auto* unit = dynamic_cast<UnitBase*>(object);
            if(unit == nullptr || (mode == SABOTAGE && !unit->canCaptureStructures())) return;
            unit->handleSetAttackModeClick(mode);
            last = unit;
        });
        if(last != nullptr) last->playConfirmSound();
        update();
    }

    /// Gives the shown controls their places; does nothing while the same ones are shown.
    void arrange(const std::array<bool, kOrders>& can, bool formation, bool sabotage) {
        if(arranged && can == shownOrders && formation == shownFormation && sabotage == shownSabotage) return;
        arranged = true;
        shownOrders = can;
        shownFormation = formation;
        shownSabotage = sabotage;
        using namespace SidebarGrid;
        const int count = static_cast<int>(std::count(can.begin(), can.end(), true));
        const int rest = kGroupGap + (formation ? FormationBar::kButtonHeight + kGroupGap : 0) + height(kStances, 2, kStanceRow);
        const bool captions = height(count, 2, kIconRow) + rest <= availableHeight;
        const int columns = captions ? 2 : kBareIconColumns;
        const int row = captions ? kIconRow : kBareIconRow;
        int slot = 0;
        for(int i = 0; i < kOrders; ++i) {
            orders[i].setVisible(can[i]);
            if(!can[i]) continue;
            orders[i].setLayout(captions ? SidebarButton::Layout::IconAbove : SidebarButton::Layout::IconOnly);
            const SDL_Rect place = cell(slot++, columns, row);
            setWidgetGeometry(&orders[i], Point(place.x, place.y), Point(place.w, place.h));
        }
        int top = height(count, columns, row) + kGroupGap;
        formationBar.setVisible(formation);
        if(formation) {
            setWidgetGeometry(&formationBar, Point(0, top), Point(FormationBar::kWidth, FormationBar::kButtonHeight));
            top += FormationBar::kButtonHeight + kGroupGap;
        }
        for(int i = 0; i < kStances; ++i) {
            const SDL_Rect place = cell(i, 2, kStanceRow);
            // Without Sabotage beside it Stop takes the whole last row.
            const bool wide = kStanceModes[i] == STOP && !sabotage;
            setWidgetGeometry(&stances[i], Point(place.x, top + place.y), Point(wide ? kWidth : place.w, place.h));
        }
        stances[kStances - 1].setVisible(sabotage);
    }

    int availableHeight;
    bool arranged = false;
    std::array<bool, kOrders> shownOrders{};
    bool shownFormation = false;
    bool shownSabotage = false;
};

#endif
