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

#ifndef DEFAULTOBJECTINTERFACE_H
#define DEFAULTOBJECTINTERFACE_H

#include "ObjectInterface.h"

#include <GUI/HBox.h>
#include <GUI/Label.h>
#include <GUI/PictureLabel.h>
#include <GUI/Spacer.h>

#include <globals.h>

#include <Game.h>
#include <dunecity/CityConstants.h>

#include <sand.h>

#include <misc/exceptions.h>

#include <FileClasses/TextManager.h>

#include <ObjectBase.h>
#include <House.h>
#include <structures/StructureBase.h>
#include <units/UnitBase.h>


class DefaultObjectInterface : public ObjectInterface {
public:
    static DefaultObjectInterface* create(int objectID) {
        DefaultObjectInterface* tmp = new DefaultObjectInterface(objectID);
        tmp->pAllocated = true;
        tmp->showOwnerName();
        return tmp;
    }

    /// The owner line of the plain inspect panel (another house's object): its house name,
    /// e.g. "Natives" for a sandworm or a crime trooper. Empty until showOwnerName().
    const std::string& getOwnerName() const { return ownerLabel.getText(); }

    /// The panel's "Captured from <house>" line (updateCapturedLabel); empty unless the panel's
    /// structure is captured.
    const std::string& getCapturedText() const { return capturedLabel.getText(); }

protected:
    explicit DefaultObjectInterface(int objectID) : ObjectInterface() {
        ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        if(pObject == nullptr) {
            THROW(std::invalid_argument, "Failed to resolve ObjectID %d!", objectID);
        }

        this->objectID = objectID;
        itemID = pObject->getItemID();

        addWidget(&topBox,Point(0,0),Point(SIDEBARWIDTH - 25,80));

        addWidget(&mainHBox,Point(0,80),Point(SIDEBARWIDTH - 25,getRendererHeight() - 80 - 148));

        topBox.addWidget(&topBoxHBox,Point(0,22),Point(SIDEBARWIDTH - 25,58));

        topBoxHBox.addWidget(Spacer::create());
        topBoxHBox.addWidget(&objPicture);

        const HOUSETYPE pictureHouse = static_cast<HOUSETYPE>(
            DuneCity::isCityOnlyStructure(itemID) && pObject->getOwner()
                ? pObject->getOwner()->getHouseID()
                : pObject->getProductionHouseID());
        objPicture.setTexture(resolveItemPicture(itemID, pictureHouse));

        topBoxHBox.addWidget(Spacer::create());

        // A captured structure's builder house (updateCapturedLabel), stamped across the top of the
        // portrait. The zone panel, whose portrait place holds its garrison roster, moves it into
        // the Destroy button's place, which stays empty while the zone is captured.
        capturedLabel.setTextFontSize(10);
        capturedLabel.setAlignment(static_cast<Alignment_Enum>(Alignment_HCenter | Alignment_VCenter));
        capturedLabel.setVisible(false);
        topBox.addWidget(&capturedLabel, Point(0, 22), Point(SIDEBARWIDTH - 25, 24));
        updateCapturedLabel(pObject);
    };

    virtual ~DefaultObjectInterface() { ; };

    /**
        Accent colour for this panel: the colour of the *inspected object's* owner, not of the
        local view house. Identical for one's own buildings. While observing (or in debug) the
        panel can belong to any house, and every figure in it is already read from
        pObject->getOwner() - so the colour has to agree about whose building this is instead of
        tinting another house's numbers with the view house's colour.
    */
    Uint32 ownerAccentColor() const {
        const ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        const House* pOwner = pObject ? pObject->getOwner() : nullptr;
        const int houseID = pOwner ? pOwner->getHouseID()
                                   : (pLocalHouse ? pLocalHouse->getHouseID() : HOUSE_HARKONNEN);
        return getHouseColorRGB(getHouseVisualHouse(houseID), 3);
    }

    /**
        Names the inspected object's owner in the panel's top strip, in the owner's colour. Only
        the plain inspect panel (create()) calls this: the owner panels of derived interfaces put
        their own buttons in that strip.
    */
    void showOwnerName() {
        const ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        const House* pOwner = pObject ? pObject->getOwner() : nullptr;
        if(pOwner == nullptr) return;
        std::string name;
        try {
            name = getLocalizedHouseName(static_cast<HOUSETYPE>(pOwner->getHouseID()));
        } catch(const std::exception&) {
            return;     // a house slot without a name in this mod: no owner line
        }
        ownerLabel.setText(name);
        ownerLabel.setTextColor(ownerAccentColor());
        ownerLabel.setTextFontSize(12);
        ownerLabel.setAlignment(Alignment_HCenter);
        topBox.addWidget(&ownerLabel, Point(0, 2), Point(SIDEBARWIDTH - 25, 18));
    }

    /**
        A captured structure (StructureBase::isCaptured) keeps both of its houses, as a deviated unit
        does: it wears its controller's colour on the map and radar, and its panel names the house that
        built it, in that house's colour - "Captured from <house>". Hidden and empty otherwise.
    */
    void updateCapturedLabel(const ObjectBase* pObject) {
        const auto* structure = pObject != nullptr && pObject->isAStructure()
            ? static_cast<const StructureBase*>(pObject) : nullptr;
        const bool captured = structure != nullptr && structure->isCaptured();
        std::string text;
        if(captured) {
            const int builtBy = structure->getOriginalHouseID();
            try {
                text = _("Captured from") + " " + getLocalizedHouseName(static_cast<HOUSETYPE>(builtBy));
            } catch(const std::exception&) {
                text = _("Captured");   // a house slot without a name in this mod
            }
            if(text != capturedLabel.getText()) {
                capturedLabel.setTextColor(getHouseColorRGB(getHouseVisualHouse(builtBy), 3), COLOR_DEFAULT,
                                           COLOR_RGBA(0, 0, 0, 176));
            }
        }
        capturedLabel.setText(text);
        capturedLabel.setVisible(captured);
    }

    /**
        This method updates the object interface.
        If the object doesn't exists anymore then update returns false.
        \return true = everything ok, false = the object container should be removed
    */
    bool update() override
    {
        ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        updateCapturedLabel(pObject);
        return (pObject != nullptr);
    }

    int             objectID;
    int             itemID;

    StaticContainer topBox;
    HBox            topBoxHBox;
    HBox            mainHBox;
    PictureLabel    objPicture;
    Label           ownerLabel;
    Label           capturedLabel;
};

#endif // DEFAULTOBJECTINTERFACE_H
