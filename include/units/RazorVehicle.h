#ifndef RAZORVEHICLE_H
#define RAZORVEHICLE_H

#include <units/TankBase.h>
#include <units/TrackedUnit.h>

/// The Razor mod's three new turreted tanks: Rhino, Wolverine and Eradicator.
/// They reuse the object IDs isRazorUnit() lists, and in Classic graphics Tornie's sprites; all numbers come from mods/Razor/ObjectData.ini.
class RazorTank final : public TankBase
{
public:
    RazorTank(House* newOwner, int unitType);
    RazorTank(InputStream& stream, int unitType);
    void init(int unitType);
    virtual ~RazorTank();

    void blitToScreen() override;
    void destroy() override;
    bool canAttack(const ObjectBase* object) const override;
    void playAttackSound() override;
};

/// The Razor mod's rocket vehicles without a turret: Hurricane, Stingray and Pitbull.
class RazorVehicle final : public TrackedUnit
{
public:
    RazorVehicle(House* newOwner, int unitType);
    RazorVehicle(InputStream& stream, int unitType);
    void init(int unitType);
    virtual ~RazorVehicle();

    void refreshGraphics() override;
    void blitToScreen() override;
    void checkPos() override;
    bool canPass(int xPos, int yPos) const override;
    void destroy() override;
    bool canAttack(const ObjectBase* object) const override;
    void playAttackSound() override;

private:
    zoomable_texture turretGraphic{};   ///< the launcher, or in Mega Drive graphics the whole vehicle
    int gunGraphicID = -1;              ///< none on the Pitbull, which is one picture in every style
};

#endif // RAZORVEHICLE_H
