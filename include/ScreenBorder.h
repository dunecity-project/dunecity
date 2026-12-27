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

#ifndef SCREENBORDER_H
#define SCREENBORDER_H

#include <DataTypes.h>

#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <fixmath/FixPoint.h>
#include <mmath.h>
#include <globals.h>

#include <algorithm>
#include <cmath>

#define SCROLLBORDER 3

/// This class manages everything that is related to the current view onto the map.
class ScreenBorder
{
public:
    /**
        Constructor
        \param gameBoardRect    this SDL_Rect specifies the rectangle on the screen where the map is shown
    */
    explicit ScreenBorder(const SDL_Rect& gameBoardRect)
     : mapSizeX(0), mapSizeY(0) {

        this->gameBoardRect = gameBoardRect;
        screenRect = gameBoardRect;

        bottomRightCorner.x = gameBoardRect.w;
        bottomRightCorner.y = gameBoardRect.h;
        topLeftCornerOnScreen.x = gameBoardRect.x;
        topLeftCornerOnScreen.y = gameBoardRect.y;
        bottomRightCornerOnScreen.x = gameBoardRect.x + gameBoardRect.w;
        bottomRightCornerOnScreen.y = gameBoardRect.y + gameBoardRect.h;

        numShakingCycles = 0;
    };

    /**
        Destructor
    */
    ~ScreenBorder();

    /**
        Loads the current position on the map from a stream
        \param stream the stream to load from
    */
    void load(InputStream& stream) {
        Coord center;
        center.x = stream.readSint16();
        center.y = stream.readSint16();

        setNewScreenCenter(center);
    }

    /**
        Saves the current map position to a stream
        \param stream the stream to save to
    */
    void save(OutputStream& stream) const
    {
        Coord center = getCurrentCenter();
        stream.writeSint16(center.x);
        stream.writeSint16(center.y);
    }

    /**
        Get the current center point of the view in world coordinates.
        \return current center point in world coordinates.
    */
    inline Coord getCurrentCenter() const
    {
        return topLeftCorner + shakingOffset + (bottomRightCorner - topLeftCorner)/2;
    }

    /**
        Returns the top left corner of the view in world coordinates.
        \return current top left corner in world coordinates.
    */
    inline Coord getTopLeftCorner() const
    {
        return topLeftCorner + shakingOffset;
    }

    /**
        Returns the bottom right corner of the view in world coordinates.
        \return current bottom right corner in world coordinates.
    */
    inline Coord getBottomRightCorner() const
    {
        return bottomRightCorner + shakingOffset;
    }

    /**
        Returns the position of the left edge of the view in world coordinates.
        \return current left edge in world coordinates.
    */
    inline short getLeft() const
    {
        return topLeftCorner.x + shakingOffset.x;
    }

    /**
        Returns the position of the top edge of the view in world coordinates.
        \return current top edge in world coordinates.
    */
    inline short getTop() const
    {
        return topLeftCorner.y + shakingOffset.y;
    }

    /**
        Returns the position of the right edge of the view in world coordinates.
        \return current right edge in world coordinates.
    */
    inline short getRight() const
    {
        return bottomRightCorner.x + shakingOffset.x;
    }

    /**
        Returns the position of the bottom edge of the view in world coordinates.
        \return current bottom edge in world coordinates.
    */
    inline short getBottom() const
    {
        return bottomRightCorner.y + shakingOffset.y;
    }

    /**
        Returns the map coordinate of the top left corner of the current view.
        \return map coordinate of the top left corner
    */
    inline Coord getTopLeftTile() const
    {
        return (topLeftCorner + shakingOffset) / TILESIZE;
    }

    /**
        Returns the map coordinate of the bottom right corner of the current view.
        \return map coordinate of the bottom right corner
    */
    inline Coord getBottomRightTile() const
    {
        return (bottomRightCorner + shakingOffset) / TILESIZE;
    }

    /**
        There may be a part of the tile at the top left corner that is outside the screen.
        This method returns how much is outside the screen (in world coordinates).
        \return the part of the tile that lies outside the screen.
    */
    inline Coord getCornerOffset() const
    {
        return ((topLeftCorner + shakingOffset) / TILESIZE) * TILESIZE - (topLeftCorner + shakingOffset);
    }

    /**
        This method checks if some object is (partly) inside or completely outside the current view.
        \param objectPosition   object position in world coordinates
        \param objectSize       the size of the object (in world coordinates)
        \return true if (partly) inside, false if completly outside
    */
    inline bool isInsideScreen(const Coord& objectPosition, const Coord& objectSize) const
    {
        return (((objectPosition.x + objectSize.x/2) >= topLeftCorner.x + shakingOffset.x)
                && ((objectPosition.x - objectSize.x/2) <= bottomRightCorner.x + shakingOffset.x)
                && ((objectPosition.y + objectSize.y/2) >= topLeftCorner.y + shakingOffset.y)
                && ((objectPosition.y - objectSize.y/2) <= bottomRightCorner.y + shakingOffset.y) );
    }

    /**
        This method checks if a tile is (partly) inside the current view.
        \param tileLocation the location of the tile in map coordinates
        \return true if (partly) inside, false if completly outside
    */
    inline bool isTileInsideScreen(const Coord& tileLocation) const
    {
        return isInsideScreen(tileLocation*TILESIZE + Coord(TILESIZE/2, TILESIZE/2), Coord(TILESIZE,TILESIZE));
    }

    /**
        Sets the current view to a new position.
        \param newPosition  the center of the new view in world coordinates
    */
    void setNewScreenCenter(const Coord& newPosition);

    /// Local mouse camera controls, shared by games and the map editor.
    /// Consumed middle-button events never reach selection, commands or painting.
    bool handleMiddlePan(const SDL_Event& event, bool enabled);
    bool isMousePanning() const { return mousePanning || rightDrag == RightDrag::Panning; }

    /// Right-button map grab. Game::doInput arms it on a right press with nothing selected;
    /// the press becomes a drag only once the pointer has moved more than kRightDragThreshold
    /// pixels, so a right click that stays put is unchanged. The drag follows the pointer 1:1
    /// at the current zoom: by default the map moves with it (the view scrolls the opposite
    /// way); invert scrolls the view the way the mouse moves. Returns true for the events the
    /// drag consumed (its motion and its release).
    static constexpr int kRightDragThreshold = 4;
    void armRightDragPan(const SDL_MouseButtonEvent& press);
    bool handleRightDragPan(const SDL_Event& event, bool enabled, bool invert);
    bool isRightDragArmed() const { return rightDrag != RightDrag::Idle; }
    /// One zoom step per wheel notch; fractional trackpad input is accumulated/rate-limited.
    int mouseWheelZoom(const SDL_MouseWheelEvent& wheel);
    void resetMouseWheelZoom() { wheelRemainder = 0; wheelSmooth = false; }

    /**
        This method scrolls left
    */
    bool scrollLeft();

    /**
        This method scrolls right
    */
    bool scrollRight();

        /**
        This method scrolls up
    */
    bool scrollUp();

    /**
        This method scrolls down
    */
    bool scrollDown();

    /**
        This method converts from world to screen coordinates.
        \param x    the x position in world coordinates
        \return the x-coordinate on the screen
    */
    inline int world2screenX(int x) const
    {
        if(presentationScale != 1) return scaledWorldToScreen(x, topLeftCorner.x, shakingOffset.x, presentationRect.x);
        return world2zoomedWorld(x - topLeftCorner.x + shakingOffset.x + topLeftCornerOnScreen.x);
    }

    /**
        This method converts from world to screen coordinates.
        \param x    the x position in world coordinates
        \return the x-coordinate on the screen
    */
    inline int world2screenX(float x) const
    {
        if(presentationScale != 1) return scaledWorldToScreen(x, topLeftCorner.x, shakingOffset.x, presentationRect.x);
        return world2zoomedWorld(x - (float) topLeftCorner.x + (float) shakingOffset.x + (float) topLeftCornerOnScreen.x);
    }

    /**
        This method converts from world to screen coordinates.
        \param x    the x position in world coordinates
        \return the x-coordinate on the screen
    */
    inline int world2screenX(FixPoint x) const
    {
        if(presentationScale != 1) return world2screenX(x.toFloat());
        return world2zoomedWorld(x.toFloat() - (float) topLeftCorner.x + (float) shakingOffset.x + (float) topLeftCornerOnScreen.x);
    }

    /**
        This method converts from world to screen coordinates.
        \param y    the y position in world coordinates
        \return the y-coordinate on the screen
    */
    inline int world2screenY(int y) const
    {
        if(presentationScale != 1) return scaledWorldToScreen(y, topLeftCorner.y, shakingOffset.y, presentationRect.y);
        return world2zoomedWorld(y - topLeftCorner.y + shakingOffset.y + topLeftCornerOnScreen.y);
    }

    /**
        This method converts from world to screen coordinates.
        \param y    the y position in world coordinates
        \return the y-coordinate on the screen
    */
    inline int world2screenY(float y) const
    {
        if(presentationScale != 1) return scaledWorldToScreen(y, topLeftCorner.y, shakingOffset.y, presentationRect.y);
        return world2zoomedWorld(y - (float) topLeftCorner.y + (float) shakingOffset.y + (float) topLeftCornerOnScreen.y);
    }

    /**
        This method converts from world to screen coordinates.
        \param y    the y position in world coordinates
        \return the y-coordinate on the screen
    */
    inline int world2screenY(FixPoint y) const
    {
        if(presentationScale != 1) return world2screenY(y.toFloat());
        return world2zoomedWorld(y.toFloat() - (float) topLeftCorner.y + (float) shakingOffset.y + (float) topLeftCornerOnScreen.y);
    }

    /**
        This method converts from screen to world coordinates.
        \param x    the x coordinate on the screen
        \return the x-position in world coordinates
    */
    inline int screen2worldX(int x) const
    {
        x = screenToBoardX(x);
        if(presentationScale != 1) return scaledScreenToWorld(x, topLeftCorner.x, shakingOffset.x, presentationRect.x);
        return zoomedWorld2world(x) - topLeftCornerOnScreen.x + topLeftCorner.x + shakingOffset.x;
    }

    /**
        This method converts from screen to world coordinates.
        \param y    the y coordinate on the screen
        \return the y-position in world coordinates
    */
    inline int screen2worldY(int y) const
    {
        y = screenToBoardY(y);
        if(presentationScale != 1) return scaledScreenToWorld(y, topLeftCorner.y, shakingOffset.y, presentationRect.y);
        return zoomedWorld2world(y) - topLeftCornerOnScreen.y + topLeftCorner.y + shakingOffset.y;
    }

    /**
        This method converts from screen to map coordinates.
        \param x    the x coordinate on the screen
        \return the x-coordinate of the tile at position x in map coordinates
    */
    inline int screen2MapX(int x) const
    {
        return screen2worldX(x)/TILESIZE;
    };

    /**
        This method converts from screen to map coordinates.
        \param y    the y coordinate on the screen
        \return the y-coordinate of the tile at position y in map coordinates
    */
    inline int screen2MapY(int y) const
    {
        return screen2worldY(y)/TILESIZE;
    };

    /**
        This method checks if the specified x,y coordinate is within the map
        \param  x the x coordinate in screen coordinates
        \param  y the y coordinate in screen coordinates
        \return true, if inside, false otherwise
    */
    inline bool isScreenCoordInsideMap(int x, int y) const {
        x = screenToBoardX(x);
        y = screenToBoardY(y);
        if(presentationScale != 1) return x >= presentationRect.x && x < presentationRect.x + presentationRect.w
            && y >= presentationRect.y && y < presentationRect.y + presentationRect.h;
        return (zoomedWorld2world(x) >= topLeftCornerOnScreen.x  && zoomedWorld2world(x) < bottomRightCornerOnScreen.x
                && zoomedWorld2world(y) >= topLeftCornerOnScreen.y  && zoomedWorld2world(y) < bottomRightCornerOnScreen.y);
    }

    /**
        Zoom steps between the sprite levels (misc/ZoomSteps.h) draw the map onto an
        offscreen board of this size, which Game::drawScreen scales onto the map area.
        While it differs from the map area, world2screen* return board pixels (origin
        0,0) and screen2world*, isScreenCoordInsideMap take real screen pixels.
        Call adjustScreenBorderToMapsize afterwards.
    */
    void setDrawingBoardSize(int width, int height, bool forceOffscreen = false) {
        offscreenForced = forceOffscreen;
        gameBoardRect = (!forceOffscreen && width == screenRect.w && height == screenRect.h)
            ? screenRect : SDL_Rect{0, 0, width, height};
    }
    bool drawsOffscreen() const { return offscreenForced || gameBoardRect.w != screenRect.w || gameBoardRect.h != screenRect.h; }
    /// The map area on the screen.
    const SDL_Rect& getScreenRect() const { return screenRect; }
    /// Where map drawing goes: the map area, or the offscreen board while drawsOffscreen().
    const SDL_Rect& getDrawingRect() const { return gameBoardRect; }

    /// Screen pixel to drawing-board pixel.
    int screenToBoardX(int x) const {
        if(!drawsOffscreen()) return x;
        return static_cast<int>(std::floor((x - screenRect.x) * static_cast<double>(gameBoardRect.w) / screenRect.w));
    }
    int screenToBoardY(int y) const {
        if(!drawsOffscreen()) return y;
        return static_cast<int>(std::floor((y - screenRect.y) * static_cast<double>(gameBoardRect.h) / screenRect.h));
    }

    /**
        This method adjusts the screen border to the current map size.
        \param newMapSizeX         the number of map tiles in x direction
        \param newMapSizeY         the number of map tiles in y direction
    */
    void adjustScreenBorderToMapsize(int newMapSizeX, int newMapSizeY);

    // Local graphics mode changes preserve the same world-space camera centre.
    void setPresentationScale(int scale);
    int getPresentationScale() const { return presentationScale; }


    void shakeScreen(int numShakingCycles) {
        this->numShakingCycles += numShakingCycles;
        if(this->numShakingCycles > 2*numShakingCycles) {
            this->numShakingCycles = 2*numShakingCycles;
        }
    }

    void update() {
        if(numShakingCycles > 0) {
            int offsetMax = std::min(TILESIZE-1,numShakingCycles);

            shakingOffset.x = getRandomInt(-offsetMax/2, offsetMax/2);
            shakingOffset.y = getRandomInt(-offsetMax/2, offsetMax/2);

            numShakingCycles--;
        }
    }

private:
    int scaledWorldToScreen(double value, int origin, int shake, int pixelOrigin) const {
        return pixelOrigin + static_cast<int>(std::lround(
            (value - origin + shake) * (currentZoomlevel + 1) * presentationScale / 4.0));
    }
    int scaledScreenToWorld(int value, int origin, int shake, int pixelOrigin) const {
        return origin - shake + static_cast<int>(std::lround(
            (value - pixelOrigin) * 4.0 / ((currentZoomlevel + 1) * presentationScale)));
    }
    int presentationScale = 1;
    SDL_Rect presentationRect{};
    bool mousePanning = false;
    int cursorBeforePan = SDL_ENABLE;
    Coord panAnchor;
    enum class RightDrag { Idle, Pending, Panning };
    RightDrag rightDrag = RightDrag::Idle;
    Coord rightDragPointer, rightDragCenter;
    void endRightDragPan();
    /// View centre in world coordinates without the shaking offset, as setNewScreenCenter takes it.
    Coord viewCenter() const { return topLeftCorner + (bottomRightCorner - topLeftCorner)/2; }
    float wheelRemainder = 0;
    Uint32 wheelLastEvent = 0;
    Uint32 wheelLastStep = 0;
    bool wheelSmooth = false;
    SDL_Rect gameBoardRect;         ///< where the map is drawn: screenRect, or the offscreen board (see setDrawingBoardSize)
    bool offscreenForced = false;   ///< true when a HiDPI Retina offscreen board is active even at 1:1 logical size
    SDL_Rect screenRect;            ///< the map area on the screen

    int mapSizeX;                   ///< The number of tiles in x direction
    int mapSizeY;                   ///< The number of tiles in y direction

    Coord topLeftCorner;            ///< the position of the top left corner in world coordinates
    Coord bottomRightCorner;        ///< the position of the bottom right corner in world coordinates

    Coord shakingOffset;            ///< this offset is added while shaking the screen (e.g. when a death hand explodes)

    Coord topLeftCornerOnScreen;    ///< the position of the top left corner in screen coordinates
    Coord bottomRightCornerOnScreen;///< the position of the bottom right corner in screen coordinates

    int numShakingCycles;           ///< the number of cycles the screen will shake
};

#endif //SCREENBORDER
