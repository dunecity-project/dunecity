#ifndef MULTIUNITINTERFACE_H
#define MULTIUNITINTERFACE_H

#include <globals.h>
#include <FileClasses/TextManager.h>
#include "ObjectInterface.h"

#include <GUI/ObjectInterfaces/UnitOrders.h>
#include <sand.h>

#include <algorithm>
#include <array>
#include <map>
#include <utility>
#include <vector>

/// The panel of a selected group: which units it holds, and the orders they can be given.
class MultiUnitInterface : public ObjectInterface {
public:
    static MultiUnitInterface* create() {
        MultiUnitInterface* tmp = new MultiUnitInterface();
        tmp->pAllocated = true;
        return tmp;
    }

    /// The unit type the player clicked in the group since the last call, or ItemID_Invalid. The
    /// interface narrows the selection to it outside the click: that can delete this panel.
    int takeChosenType() { return std::exchange(chosenType, static_cast<int>(ItemID_Invalid)); }

protected:
    static constexpr int kOrdersTop = 84;
    static constexpr int kMaxTypes = 9;

    MultiUnitInterface() : ObjectInterface(), orders(getRendererHeight() - 148 - kOrdersTop) {
        for(SidebarButton& tile : typeTiles) {
            tile.setLayout(SidebarButton::Layout::PictureOnly);
            tile.setVisible(false);
            addWidget(&tile, Point(0, 0), Point(SidebarGrid::columnWidth(3), 24));
        }
        addWidget(&orders, Point(0, kOrdersTop), Point(SIDEBARWIDTH - 25, getRendererHeight() - 148 - kOrdersTop));
        updateTypes();
    }

    /**
        This method updates the object interface.
        If the object doesn't exists anymore then update returns false.
        \return true = everything ok, false = the object container should be removed
    */
    bool update() override {
        if(currentGame->getSelectedList().empty()) return false;
        updateTypes();
        orders.update();
        return true;
    }

private:
    /// One picture per selected unit type, the most numerous first.
    void updateTypes() {
        std::map<int, std::pair<int, int>> counts;      // item: number, house whose picture it wears
        for(const Uint32 id : currentGame->getSelectedList()) {
            const auto* unit = dynamic_cast<const UnitBase*>(currentGame->getObjectManager().getObject(id));
            if(unit == nullptr) continue;
            auto& entry = counts.try_emplace(unit->getItemID(), 0, unit->getProductionHouseID()).first->second;
            ++entry.first;
        }
        std::vector<Type> types;
        for(const auto& [item, entry] : counts) types.push_back({item, entry.first, entry.second});
        std::stable_sort(types.begin(), types.end(), [](const Type& a, const Type& b) { return a.count > b.count; });
        if(types.size() > kMaxTypes) types.resize(kMaxTypes);
        // Pictures belong to the graphics manager, which may have rebuilt them.
        for(size_t i = 0; i < types.size(); ++i)
            typeTiles[i].setPicture(resolveItemPicture(types[i].item, static_cast<HOUSETYPE>(types[i].house)));
        if(types == shownTypes) return;
        shownTypes = types;

        // The fewer types, the larger their pictures: one fills the place of a single unit's.
        const int count = static_cast<int>(types.size());
        const int columns = count <= 1 ? 1 : count <= 4 ? 2 : 3;
        const int row = count <= 2 ? 56 : count <= 4 ? 37 : 24;
        for(int i = 0; i < kMaxTypes; ++i) {
            SidebarButton& tile = typeTiles[i];
            tile.setVisible(i < count);
            if(i >= count) continue;
            const Type& type = types[i];
            tile.setBadge("x" + std::to_string(type.count));
            tile.setTooltipText(resolveItemName(type.item) + (count > 1 ? ": " + _("click to keep only these selected") : std::string()));
            tile.setOnClick([this, item = type.item, count]() { if(count > 1) chosenType = item; });
            SDL_Rect place = SidebarGrid::cell(i, columns, row);
            if(count == 1) place = SDL_Rect{(SIDEBARWIDTH - 25 - 88) / 2, 0, 88, row};
            setWidgetGeometry(&tile, Point(place.x, place.y + (count <= 2 ? 12 : 0)), Point(place.w, place.h));
        }
    }

    struct Type {
        int item, count, house;
        bool operator==(const Type& other) const { return item == other.item && count == other.count && house == other.house; }
    };

    std::array<SidebarButton, kMaxTypes> typeTiles;
    std::vector<Type> shownTypes;
    int chosenType = ItemID_Invalid;
    UnitOrders orders;
};

#endif
