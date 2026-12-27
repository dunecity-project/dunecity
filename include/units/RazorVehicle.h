#ifndef RAZORVEHICLE_H
#define RAZORVEHICLE_H

#include <units/TankBase.h>
#include <units/TrackedUnit.h>

/// The Mega Drive mods' new tanks with a turret: Razor's Rhino, Wolverine and Eradicator, Full Version's Heavy MLRS.
/// They reuse the object IDs isRazorUnit() lists, and in Classic graphics Tornie's sprites; all numbers come from mods/<hack>/ObjectData.ini.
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

/// The Mega Drive mods' rocket vehicles without a turret: Razor's Hurricane, Stingray and Pitbull, Full Version's
/// Sandstorm and Annihilator.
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
    bool crossesMountains() const override;
    void destroy() override;
    bool canAttack(const ObjectBase* object) const override;
    void playAttackSound() override;

private:
    bool crushes() const;

    zoomable_texture turretGraphic{};   ///< the launcher, or in Mega Drive graphics the whole vehicle
    int gunGraphicID = -1;              ///< none on the Pitbull, which is one picture in every style
};

#endif // RAZORVEHICLE_H
