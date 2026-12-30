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

#ifndef DEFAULTSTRUCTUREINTERFACE_H
#define DEFAULTSTRUCTUREINTERFACE_H

#include "DefaultObjectInterface.h"

#include <globals.h>
#include <Command.h>
#include <misc/MenuPalette.h>
#include <GUI/SidebarButton.h>
#include <mod/ModManager.h>
#include <GUI/ObjectInterfaces/UnitCommandTooltips.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/TextManager.h>

#include <structures/StructureBase.h>

#include <array>
#include <WeaponRangeOverlay.h>

class DefaultStructureInterface : public DefaultObjectInterface {
public:
    static DefaultStructureInterface* create(int objectID) {
        DefaultStructureInterface* tmp = new DefaultStructureInterface(objectID);
        tmp->pAllocated = true;
        return tmp;
    }

protected:
    explicit DefaultStructureInterface(int objectID) : DefaultObjectInterface(objectID) {
        // The strip above the portrait: repairing at its left end, removing the building at its
        // right end, small and red (a slip there costs a building).
        repairButton.setIcon(SidebarIcons::Icon::Repair);
        repairButton.setLayout(SidebarButton::Layout::IconOnly);
        repairButton.setToggleButton(true);
        repairButton.setVisible(false);
        repairButton.setTooltipText(_("Repair this structure") + UnitCommandTooltips::hotkeySuffix(Hotkeys::Action::Repair));
        repairButton.setOnClick(std::bind(&DefaultStructureInterface::OnRepair, this));
        topBox.addWidget(&repairButton, Point(0, 1), Point(kHeaderButtonWidth, kHeaderButtonHeight));

        destroyButton.setIcon(SidebarIcons::Icon::Destruct);
        destroyButton.setLayout(SidebarButton::Layout::IconOnly);
        destroyButton.setDanger(true);
        destroyButton.setTooltipText(_("Destroy this building. No building refund. Nuclear plants explode."));
        destroyButton.setOnClick([this]() {
            if (pLocalPlayer) currentGame->getCommandManager().addCommand(
                Command(pLocalPlayer->getPlayerID(), CMD_STRUCTURE_DEMOLISH, this->objectID));
        });
        destroyButton.setVisible(false);
        topBox.addWidget(&destroyButton, Point(kRemoveButtonLeft, 1), Point(kHeaderButtonWidth, kHeaderButtonHeight));
        sellButton.setIcon(SidebarIcons::Icon::Sell);
        sellButton.setLayout(SidebarButton::Layout::IconOnly);
        sellButton.setVisible(false);
        sellButton.setOnClick([this]() {
            auto* structure = dynamic_cast<StructureBase*>(
                currentGame->getObjectManager().getObject(this->objectID));
            if(structure) structure->handleSellClick();
        });
        topBox.addWidget(&sellButton, Point(kRemoveButtonLeft, 1), Point(kHeaderButtonWidth, kHeaderButtonHeight));

        // A tower's reach on the map, between the two.
        const ObjectBase* tower = currentGame->getObjectManager().getObject(objectID);
        if(tower != nullptr && WeaponRangeOverlay::shows(*tower)) {
            rangeButton.setIcon(SidebarIcons::Icon::Range);
            rangeButton.setLayout(SidebarButton::Layout::IconBeside);
            rangeButton.setCaption(_("Range"));
            rangeButton.setToggleButton(true);
            rangeButton.setToggleState(settings.general.showWeaponRanges);
            rangeButton.setTooltipText(UnitCommandTooltips::weaponRanges());
            rangeButton.setOnClick([]() { currentGame->toggleWeaponRanges(); });
            constexpr int left = kHeaderButtonWidth + SidebarGrid::kGap;
            topBox.addWidget(&rangeButton, Point(left, 1), Point(kRemoveButtonLeft - SidebarGrid::kGap - left, kHeaderButtonHeight));
            rangeButton.setFontSize(SidebarButton::commonFontSize(std::array<const SidebarButton*, 1>{&rangeButton},
                                                                  rangeButton.getSize().x));
        }
    }

    void draw(Point position) override {
        if(!isVisible()) return;
        SDL_Rect panel{position.x, position.y, getSize().x, getSize().y};
        // The classic sidebar already supplies the original sand texture.
        // Do not cover it with a solid rectangle behind building properties.
        if(!MenuTheme::isDesertUISkin())
            renderFillRect(renderer, &panel, MenuTheme::background);
        DefaultObjectInterface::draw(position);
    }

    void OnRepair() {
        ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        StructureBase* pStructure = dynamic_cast<StructureBase*>(pObject);
        if(pStructure != nullptr) {
            pStructure->handleRepairClick();
        }
    }

    void updateSellButton(StructureBase* structure) {
        const bool megaDrive = ModManager::instance().isMegaDriveContentActive();
        const bool enabled = megaDrive || (ModManager::instance().isTornieFamilyContentActive()
            && currentGame->getGameInitSettings().getGameOptions().sellingBuildings);
        sellButton.setVisible(enabled && !currentGame->isObserving() && pLocalPlayer
                              && structure->mayBeRemovedBy(pLocalPlayer->getHouse()));
        sellButton.setEnabled(structure->canSell());
        if(enabled) {
            destroyButton.setVisible(false);
            const std::string amount = _("Sell") + ": " + std::to_string(structure->getSaleRefund())
                + " " + _("credits");
            sellButton.setTooltipText(megaDrive
                ? amount + ". " + _("Sell: returns half the building's price, proportional to its remaining health.")
                : amount + " (" + std::to_string(currentGame->getGameInitSettings().isEasyModeHouse(
                    structure->getOwner()->getHouseID()) ? 75 : 50) + "%)");
        }
    }

    /**
        This method updates the object interface.
        If the object doesn't exists anymore then update returns false.
        \return true = everything ok, false = the object container should be removed
    */
    bool update() override
    {
        ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        if(pObject == nullptr) {
            return false;
        }

        StructureBase* pStructure = dynamic_cast<StructureBase*>(pObject);
        if(pStructure != nullptr) {
            // While observing, pLocalPlayer is the detached view identity and its house is
            // whichever house the view is anchored to - so without this the Destroy button
            // would appear on that house's buildings. Repair is hidden for the same reason:
            // neither is an observer's to press. Both are also refused downstream, but an
            // observer should not be shown controls at all. Destroy is also only for the house
            // that built the building (StructureBase::mayBeRemovedBy): a captured one names
            // the house it was captured from instead (updateCapturedLabel).
            const bool observing = currentGame->isObserving();
            destroyButton.setVisible(!observing && pLocalPlayer
                                     && pStructure->mayBeRemovedBy(pLocalPlayer->getHouse()));
            if(observing || pStructure->getHealth() >= pStructure->getMaxHealth()) {
                repairButton.setVisible(false);
            } else {
                repairButton.setVisible(true);
                repairButton.setToggleState(pStructure->isRepairing());
            }
            rangeButton.setToggleState(settings.general.showWeaponRanges);
            updateSellButton(pStructure);
            updateCapturedLabel(pStructure);
        }

        return true;
    }

    static constexpr int kHeaderButtonWidth = 28;
    static constexpr int kHeaderButtonHeight = 20;
    static constexpr int kRemoveButtonLeft = SidebarGrid::kWidth - kHeaderButtonWidth;

    SidebarButton repairButton;
    SidebarButton rangeButton;  ///< Towers only
    SidebarButton destroyButton;
    SidebarButton sellButton;   ///< In the Destroy button's place where buildings can be sold
};

#endif // DEFAULTSTRUCTUREINTERFACE_H
