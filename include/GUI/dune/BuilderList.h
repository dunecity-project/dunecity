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

#ifndef BUILDERLIST_H
#define BUILDERLIST_H

#include <GUI/StaticContainer.h>
#include <GUI/PictureButton.h>
#include <GUI/SidebarButton.h>
#include <GUI/dune/BuilderListLayout.h>
#include <misc/SDL2pp.h>
#include <array>

class BuilderList : public StaticContainer {
public:

    /**
        Handles a mouse movement.
        \param  x               x-coordinate (relative to the left top corner of the widget)
        \param  y               y-coordinate (relative to the left top corner of the widget)
        \param  insideOverlay   true, if (x,y) is inside an overlay and this widget may be behind it, false otherwise
    */
    void handleMouseMovement(Sint32 x, Sint32 y, bool insideOverlay) override;

    /**
        Handles a left mouse click.
        \param  x x-coordinate (relative to the left top corner of the widget)
        \param  y y-coordinate (relative to the left top corner of the widget)
        \param  pressed true = mouse button pressed, false = mouse button released
        \return true = click was processed by the widget, false = click was not processed by the widget
    */
    bool handleMouseLeft(Sint32 x, Sint32 y, bool pressed) override;

    /**
        Handles a right mouse click.
        \param  x x-coordinate (relative to the left top corner of the widget)
        \param  y y-coordinate (relative to the left top corner of the widget)
        \param  pressed true = mouse button pressed, false = mouse button released
        \return true = click was processed by the widget, false = click was not processed by the widget
    */
    bool handleMouseRight(Sint32 x, Sint32 y, bool pressed) override;

    /**
        Handles mouse wheel scrolling.
        \param  x x-coordinate (relative to the left top corner of the widget)
        \param  y y-coordinate (relative to the left top corner of the widget)
        \param  up  true = mouse wheel up, false = mouse wheel down
        \return true = the mouse wheel scrolling was processed by the widget, false = mouse wheel scrolling was not processed by the widget
    */
    bool handleMouseWheel(Sint32 x, Sint32 y, bool up) override;

    /**
        Handles a key stroke.
        \param  key the key that was pressed or released.
        \return true = key stroke was processed by the widget, false = key stroke was not processed by the widget
    */
    bool handleKeyPress(SDL_KeyboardEvent& key) override;

    /**
        Draws this widget to screen. This method is called before drawOverlay().
        \param  Position    Position to draw the widget to
    */
    void draw(Point position) override;

    /**
        This method draws the parts of this window that must be drawn after all the other
        widgets are drawn (e.g. tooltips). This method is called after draw().
        \param  Position    Position to draw the window to. The position of the window is added to this.
    */
    void drawOverlay(Point position) override;

    /**
        This method resizes the builder list. This method should only
        called if the new size is a valid size for this builder list (See getMinumumSize).
        \param  newSize the new size of this progress bar
    */
    void resize(Point newSize) override
    {
        resize(newSize.x,newSize.y);
    }

    /**
        This method resizes the builder list to width and height. This method should only be
        called if the new size is a valid size for this builder list (See resizingXAllowed,
        resizingYAllowed, getMinumumSize).
        \param  width   the new width of this widget
        \param  height  the new height of this widget
    */
    void resize(Uint32 width, Uint32 height) override;


    /**
        Returns the minimum size of this widget. The widget should not
        resized to a size smaller than this. If the widget is not resizeable
        in a direction this method returns the size in that direction.
        \return the minimum size of this widget
    */
    Point getMinimumSize() const override
    {
        return Point(BuilderListLayout::WidgetWidth, BuilderListLayout::MinimumHeight);
    };


    static BuilderList* create(Uint32 builderObjectID) {
        BuilderList* tmp = new BuilderList(builderObjectID);
        tmp->pAllocated = true;
        return tmp;
    }

    BuilderList(const BuilderList &) = delete;
    BuilderList(BuilderList &&) = delete;
    BuilderList& operator=(const BuilderList &) = delete;
    BuilderList& operator=(BuilderList &&) = delete;
private:
    explicit BuilderList(Uint32 builderObjectID);
    virtual ~BuilderList();

    /// Number of visible grid slots (rows * columns) at this widget height.
    int getNumButtons(int height);
    /// Top left corner of visible slot BtnNumber, relative to the widget.
    Point getButtonPosition(int BtnNumber);
    /// Build-list index of the item under (x,y), or -1 for gaps, margins and empty slots.
    int getButton(int x, int y);
    int getItemIDFromIndex(int i) const;
    SDL_Texture* getProductionPortrait(int itemID, int technologyHouse) const;

    void onUp();
    void onDown();
    void onOrder();
    void onCancel();
    void onConcreteFirst();

    int currentListPos;
    PictureButton   upButton;
    PictureButton   downButton;
    Uint32          builderObjectID;

    SidebarButton orderButton;
    SidebarButton concreteButton;  ///< Construction Yards: the house's Concrete first switch, where the Order button sits

    int mouseLeftButton;
    int mouseRightButton;

    bool            usesTornieProductionPortraits = false;
    sdl2::texture_ptr    pSoldOutTextTexture;
    sdl2::texture_ptr    pAlreadyBuiltTextTexture;
    sdl2::texture_ptr    pPlaceItTextTexture;
    sdl2::texture_ptr    pBlockedTextTexture;   ///< planned plot blocked by units
    sdl2::texture_ptr    pConcreteTextTexture;  ///< finished, waiting for concrete another yard lays under the plot
    sdl2::texture_ptr    pPlacingTextTexture;   ///< the finished building is on the placing cursor
    sdl2::texture_ptr    pPlanningTextTexture;  ///< the building is on the plan-placement cursor
    sdl2::texture_ptr    pOnHoldTextTexture;
    sdl2::texture_ptr    pUnitLimitReachedTextTexture;
    sdl2::texture_ptr    pHarvesterLimitReachedTextTexture;

    sdl2::texture_ptr    pLastTooltip;
    std::string     tooltipText;
    Uint32          lastMouseMovement;
    Point           lastMousePos;
};

#endif //BUILDERLIST_H
