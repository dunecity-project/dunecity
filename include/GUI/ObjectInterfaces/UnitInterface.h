#ifndef DEFAULTUNITINTERFACE_H
#define DEFAULTUNITINTERFACE_H

#include "DefaultObjectInterface.h"

#include <GUI/ObjectInterfaces/UnitOrders.h>

/// The panel of one selected unit: its name and picture, and its orders.
class UnitInterface : public DefaultObjectInterface {
public:
    static UnitInterface* create(int objectID) {
        UnitInterface* tmp = new UnitInterface(objectID);
        tmp->pAllocated = true;
        return tmp;
    }

protected:
    static constexpr int kOrdersTop = 84;

    explicit UnitInterface(int objectID)
     : DefaultObjectInterface(objectID), orders(getRendererHeight() - 148 - kOrdersTop) {
        nameLabel.setText(resolveItemName(itemID));
        nameLabel.setTextColor(ownerAccentColor());
        nameLabel.setTextFontSize(12);
        nameLabel.setAlignment(Alignment_HCenter);
        topBox.addWidget(&nameLabel, Point(0, 2), Point(SIDEBARWIDTH - 25, 18));
        addWidget(&orders, Point(0, kOrdersTop), Point(SIDEBARWIDTH - 25, getRendererHeight() - 148 - kOrdersTop));
    }

    /**
        This method updates the object interface.
        If the object doesn't exists anymore then update returns false.
        \return true = everything ok, false = the object container should be removed
    */
    bool update() override {
        if(currentGame->getObjectManager().getObject(objectID) == nullptr) return false;
        orders.update();
        return true;
    }

    Label       nameLabel;
    UnitOrders  orders;
};

#endif //DEFAULTUNITINTERFACE_H
