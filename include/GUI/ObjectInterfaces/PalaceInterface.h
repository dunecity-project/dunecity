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

#ifndef PALACEINTERFACE_H
#define PALACEINTERFACE_H

#include <globals.h>
#include "DefaultStructureInterface.h"
#include "CityStatsBox.h"

#include <FileClasses/FontManager.h>
#include <FileClasses/TextManager.h>

#include <GUI/PictureButton.h>
#include <GUI/Label.h>
#include <GUI/ProgressBar.h>
#include <GUI/VBox.h>

#include <House.h>
#include <Map.h>
#include <Tile.h>
#include <structures/Palace.h>
#include <dunecity/CityEffects.h>

class PalaceInterface : public DefaultStructureInterface {
public:
    static PalaceInterface* create(int objectID) {
        const auto tmp = new PalaceInterface(objectID);
        tmp->pAllocated = true;
        return tmp;
    }

protected:
    explicit PalaceInterface(int objectID) : DefaultStructureInterface(objectID) {
        mainHBox.addWidget(&palaceVBox);

        palaceVBox.addWidget(&weaponBox, (Sint32)65);

        SDL_Texture* pTexture = pGFXManager->getSmallDetailPic(Picture_DeathHand);
        weaponBox.addWidget(&weaponProgressBar, Point((SIDEBARWIDTH - 25 - getWidth(pTexture))/2,5), getTextureSize(pTexture));

        weaponBox.addWidget(&weaponSelectButton, Point((SIDEBARWIDTH - 25 - getWidth(pTexture))/2,5), getTextureSize(pTexture));

        // The charged weapon's label: READY when a click fires it, otherwise why it cannot
        // (Stefan, 2026-11-29: "the deploy button on freeman worms does not work"). A disabled
        // button draws its picture unchanged and Button::drawOverlay shows no tooltip for it, so
        // a dead READY looked exactly like a live one.
        readyLabel_ = createWeaponLabel(pTexture, _("READY"));
        wormOutLabel_ = createWeaponLabel(pTexture, _("WORM OUT"));
        spectatingLabel_ = createWeaponLabel(pTexture, _("SPECTATING"));
        weaponSelectButton.setTextures(readyLabel_.get());
        weaponSelectButton.setVisible(false);

        weaponSelectButton.setOnClick(std::bind(&PalaceInterface::onSpecial, this));

        Uint32 color = ownerAccentColor();

        levelLabel.setTextFontSize(12);
        levelLabel.setTextColor(color);
        palaceVBox.addWidget(&levelLabel, (Sint32)18);

        poweredLabel.setTextFontSize(12);
        poweredLabel.setTextColor(color);
        palaceVBox.addWidget(&poweredLabel, (Sint32)18);

        cityStats_.attachTo(palaceVBox, color, /*isZone=*/false);

        palaceVBox.addWidget(Spacer::create(), 0.99);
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

        Palace* pPalace = dynamic_cast<Palace*>(pObject);
        if(pPalace != nullptr) {
            int picID;
            const HOUSETYPE originalHouse = static_cast<HOUSETYPE>(pPalace->getTechnologyHouseID());

            if(pPalace->usesTornieMainRebelsRandomSpecial()) {
                if(!pPalace->isSpecialWeaponReady()) {
                    picID = Picture_PalaceRebelsCharging;
                } else switch(pPalace->getTornieMainRebelsSpecialWeapon()) {
                    case Palace::TornieRebelsSpecialWeapon::Missile:
                    case Palace::TornieRebelsSpecialWeapon::Napalm:
                        picID = Picture_DeathHand;
                        break;

                    case Palace::TornieRebelsSpecialWeapon::Fremen:
                        picID = Picture_Fremen;
                        break;

                    case Palace::TornieRebelsSpecialWeapon::Saboteur:
                        picID = Picture_Saboteur;
                        break;

                    case Palace::TornieRebelsSpecialWeapon::LightVehicles:
                        picID = Picture_PalaceLightVehicles;
                        break;

                    case Palace::TornieRebelsSpecialWeapon::Ornithopters:
                        picID = Picture_Ornithopter;
                        break;

                    case Palace::TornieRebelsSpecialWeapon::None:
                    default:
                        picID = Picture_PalaceRebelsCharging;
                        break;
                }
            } else if(pPalace->usesGuestWildspadeOrnithopterStrike()) {
                picID = Picture_Ornithopter;
            } else if(pPalace->usesKleshmershNapalm()) {
                picID = Picture_DeathHand;
            } else if(pPalace->usesLightVehicleCall()) {
                picID = Picture_PalaceLightVehicles;
            } else if(pPalace->usesPalaceWorm()) {
                picID = Picture_Sandworm;
            } else switch(getHouseFallbackHouse(originalHouse)) {
                case HOUSE_HARKONNEN:
                case HOUSE_SARDAUKAR: {
                    picID = Picture_DeathHand;
                } break;

                case HOUSE_ATREIDES:
                case HOUSE_FREMEN: {
                    picID = Picture_Fremen;
                } break;

                case HOUSE_ORDOS:
                case HOUSE_MERCENARY: {
                    picID = Picture_Saboteur;
                } break;

                case HOUSE_NEUTRAL:
                case HOUSE_REBELS: {
                    picID = Picture_PalaceLightVehicles;
                } break;

                default: {
                    picID = Picture_Fremen;
                } break;
            }

            weaponProgressBar.setTexture(pGFXManager->getSmallDetailPic(picID));
            weaponProgressBar.setProgress(pPalace->getPercentComplete());

            weaponSelectButton.setVisible(pPalace->isSpecialWeaponReady());
            // One Palace worm a house at a time (PalaceWormRules.h): while it is out, the charged
            // button stays shown but cannot be pressed. An observer's panel is read-only
            // (GameInterface::makeContainerReadOnlyWhileObserving). Either way the label says why
            // instead of READY; the label and the enabled state come from this one choice.
            // One worm a Palace (PalaceWormRules.h): blocked only while every Palace of the house has its worm out.
            const bool wormOut = pPalace->usesPalaceWorm() && Palace::palaceWormsAllOut(pPalace->getOwner());
            const WeaponLabel label = currentGame->isObserving() ? WeaponLabel::Spectating
                : wormOut ? WeaponLabel::WormOut : WeaponLabel::Ready;
            weaponSelectButton.setEnabled(label == WeaponLabel::Ready);
            showWeaponLabel(label);
            weaponSelectButton.setTooltipText(pPalace->usesKleshmershNapalm() ? _("Napalm missile")
                : wormOut ? _("The worm is still out")
                : pPalace->usesPalaceWorm() ? _("Call a sandworm: Hunt eats enemy units on sand, Spice Bloom bursts it into spice") : "");

            int level = static_cast<int>(pPalace->getCityOccupancy());
            if (level < 1) level = 1;
            int maxLevel = DuneCity::getStructureMaxLevel(Structure_Palace);
            levelLabel.setText(_(" Level: ") + std::to_string(level) + "/" + std::to_string(maxLevel));

            const bool powered = pPalace->getOwner()->hasPower();
            poweredLabel.setText(std::string(" ") + (powered ? _("Powered") : _("UNPOWERED")));

            cityStats_.update(pPalace);
        }

        return DefaultStructureInterface::update();
    }

private:
    enum class WeaponLabel { Ready, WormOut, Spectating };

    /// TEXT centred on a transparent picture the size of the weapon picture PICTURE.
    static sdl2::texture_ptr createWeaponLabel(SDL_Texture* picture, const std::string& text) {
        sdl2::surface_ptr pText{ pFontManager->createSurfaceWithText(text, COLOR_WHITE, 12) };
        sdl2::surface_ptr pLabel{ SDL_CreateRGBSurface(0, getWidth(picture), getHeight(picture), SCREEN_BPP, RMASK, GMASK, BMASK, AMASK) };
        SDL_FillRect(pLabel.get(), nullptr, COLOR_TRANSPARENT);
        SDL_Rect dest = calcAlignedDrawingRect(pText.get(), pLabel.get());
        SDL_BlitSurface(pText.get(), nullptr, pLabel.get(), &dest);
        return convertSurfaceToTexture(pLabel.get());
    }

    SDL_Texture* weaponLabelTexture(WeaponLabel label) const {
        switch(label) {
            case WeaponLabel::WormOut:    return wormOutLabel_.get();
            case WeaponLabel::Spectating: return spectatingLabel_.get();
            case WeaponLabel::Ready:
            default:                      return readyLabel_.get();
        }
    }

    void showWeaponLabel(WeaponLabel label) {
        if(label == shownLabel_) return;
        shownLabel_ = label;
        weaponSelectButton.setTextures(weaponLabelTexture(label));
    }

    void onSpecial() {
        ObjectBase* pObject = currentGame->getObjectManager().getObject(objectID);
        if(pObject == nullptr) {
            return;
        }

        Palace* pPalace = dynamic_cast<Palace*>(pObject);
        if(pPalace != nullptr) {
            if(pPalace->usesTargetedSpecialWeapon()) {
                currentGame->setCursorMode(Game::CursorMode_Attack);
            } else {
                pPalace->handleSpecialClick();
            }
        }
    };

    sdl2::texture_ptr   readyLabel_;        ///< Declared before the button, which holds them non-owning
    sdl2::texture_ptr   wormOutLabel_;
    sdl2::texture_ptr   spectatingLabel_;
    WeaponLabel         shownLabel_ = WeaponLabel::Ready;
    VBox                palaceVBox;
    StaticContainer     weaponBox;
    PictureProgressBar  weaponProgressBar;
    PictureButton       weaponSelectButton;
    Label               levelLabel;
    Label               poweredLabel;
    CityStatsBox        cityStats_;
};

#endif // PALACEINTERFACE_H
