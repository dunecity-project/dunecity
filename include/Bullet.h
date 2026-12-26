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

#ifndef BULLET_H
#define BULLET_H

#include <globals.h>

#include <ObjectPointer.h>
#include <DataTypes.h>
#include <players/DeviationReward.h>
#include <players/QuantBotMissionAuthority.h>
#include <ScreenBorder.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <fixmath/FixPoint.h>

#include <vector>

// forward declarations
class House;


class Bullet
{
public:
    Bullet(Uint32 shooterID, Coord* newRealLocation, Coord* newRealDestination, Uint32 bulletID, int damage, bool air, const ObjectBase* pTarget);
    explicit Bullet(InputStream& stream);
    void init();
    ~Bullet();

    Bullet(const Bullet &) = delete;
    Bullet(Bullet &&) = delete;
    Bullet& operator=(const Bullet &) = delete;
    Bullet& operator=(Bullet &&) = delete;

    void save(OutputStream& stream) const;

    void blitToScreen() const;

    void update();
    void destroy(Uint32 interceptedAirUnit = NONE_ID);

    /// Damage radius around each of the Death Hand's blast centres.
    static constexpr int deathHandBlastRadius = 2*TILESIZE;
    /**
        The Death Hand impact at `impact` (world coordinates): Dynasty's seventeen
        blast centres (DynastyProjectile::deathHandBlast*), each damaging
        deathHandBlastRadius around it on behalf of `shooterID`/`owner`, with the large
        explosions and screen shake; its sound is the caller's. The Palace's missile lands through here
        (Bullet_LargeRocket), and so does a city airplane that is shot down
        (AmbientAirplane::crash), so the two cannot drift apart. `shake` is presentation
        only: the Palace missile shakes every screen, a crashed airplane only one that shows it.
    */
    static void detonateDeathHand(Uint32 shooterID, House* owner, const Coord& impact, int damage, bool air,
                                  const DeviationReward::Provenance& provenance, bool shake = true);

    /// Match log only (tests/ai/city_plane_economics.py): a living ground unit of any team noted
    /// before a city airplane's bomb or crash goes off, to see afterwards whether it was destroyed.
    struct WatchedUnit { Uint32 id; int house; int team; int item; int price; };
    /// The living ground units whose centre lies within `reach` world units (on each axis) of `at`.
    static std::vector<WatchedUnit> watchGroundUnits(const Coord& at, int reach);
    /// One CITY_PLANE_UNIT_KILL line per watched unit the blast destroyed: the plane (`planeID`,
    /// also when it is already gone), the unit's owner, type and price, own=1 for the plane's own
    /// team, and `source` ("bomb" or "crash"). Reads only; never changes the game.
    static void logCityPlaneUnitKills(const std::vector<WatchedUnit>& watched, Uint32 planeID, int planeHouse,
                                      int planeTeam, const char* source);

    inline int getBulletID() const { return bulletID; }
    /// The object this shot was fired at, if it still exists.
    inline const ObjectBase* getTarget() const { return target.getObjPointer(); }
    inline int getDamage() const { return damage; }
    inline FixPoint getRealX() const { return realX; }
    inline FixPoint getRealY() const { return realY; }

private:
    friend class QuantBotMissionAuthority;
    void updateDynastyProjectile();
    bool razorWave() const;                     ///< A sonic wave of the Mega Drive hack in the Razor mod
    void updateRazorWave();
    static constexpr int kRazorWaveSteps = 10;
    // A 3000Hz rational clock: 16ms=48, Dynasty movement=150, rotation=200.
    Uint16 projectileClock = 0;
    Uint8 projectileHeading = 0; // Dynasty: north=0, clockwise positive
    Uint8 projectileAim = 0;
    Sint8 projectileTurn = 0;
    Coord projectileTargetPosition{0, 0}; // Last movement sample, in 256/tile coordinates.
    static constexpr Sint32 kNotLaunched = 32767;
    Sint32 projectileDistance = kNotLaunched; // Previous movement's distance, not this frame's.

    // constants for each bullet type
    int      damageRadius;               ///< The radius of the bullet
    bool     explodesAtGroundObjects;    ///< false = bullet goes through objects, true = bullet explodes at ground objects
    FixPoint speed;                      ///< The speed of this bullet
    Sint16   detonationTimer;            ///< Dynasty missiles: remaining 20Hz arming/steering updates; other types: cycles

    // bullet state
    Uint32   bulletID;                   ///< The ID of the bullet

    Sint32   damage;                     ///< the damage this bullet causes

    Uint32   shooterID;                  ///< the ItemId of the shooter
    House*   owner;                      ///< the owner of this bullet
    /// Who this shot pays, decided when it was fired. Survives the shooter's death,
    /// its reversion to its original house and its recapture by a third house.
    DeviationReward::Provenance provenance;
    /// Controller authority is independent of payout attribution, and only gas can transfer it.
    QuantBotMissionAuthority::Origin captureOrigin;
    Uint32 captureOriginID = 0;

    Coord    source;                     ///< the source location (in world coordinates) of this bullet
    Coord    destination;                ///< the destination (in world coordinates) of this bullet
    Coord    location;                   ///< the current location of this bullet (in map coordinates)
    FixPoint realX;                      ///< the x-coordinate of the current position (in world coordinates)
    FixPoint realY;                      ///< the y-coordinate of the current position (in world coordinates)

    FixPoint xSpeed;                     ///< Speed in x direction
    FixPoint ySpeed;                     ///< Speed in x direction

    FixPoint angle;                      ///< the angle of the bullet
    Sint8    drawnAngle;                 ///< the drawn angle of the bullet

    bool     airAttack;                  ///< Is this an air attack?
    ObjectPointer target;                ///< The target to hit

    // drawing information
    zoomable_texture graphic{};          ///< The graphic of the bullet
    int              numFrames = 0;      ///< Number of frames of the bullet
};

#endif // BULLET_H
