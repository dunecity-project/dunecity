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

#ifndef ORNITHOPTER_H
#define ORNITHOPTER_H

#include <units/AirUnit.h>

class QuantBot;

class Ornithopter final : public AirUnit
{
public:
    explicit Ornithopter(House* newOwner, int unitType = Unit_Ornithopter);
    explicit Ornithopter(InputStream& stream, int unitType = Unit_Ornithopter);
    void init(int unitType);
    virtual ~Ornithopter();

    void save(OutputStream& stream) const override;

    void checkPos() override;
    bool canAttack(const ObjectBase* object) const override;
    void doAttackPos(int xPos, int yPos, bool forced) override;
    using AirUnit::doAttackObject;
    void doAttackObject(const ObjectBase* object, bool forced) override;

    bool canPass(int xPos, int yPos) const override;

    void destroy() override;

    void playAttackSound() override;

    const ObjectBase* findTarget() const override;
    const ObjectBase* findTargetForTeam(int team) const override;

    /// Whether this hull must never hold \a candidate as an autonomous target.
    /// Explicit human orders are unaffected, including in shared houses.
    bool isVetoedAutonomousPrey(const ObjectBase* candidate) const;

protected:
    virtual FixPoint getDestinationAngle() const override;

    virtual bool attack() override;

private:
    /// Releases a retained target the autonomous veto forbids. No saved state.
    void dropVetoedAutonomousPrey();
    /// The bot flying this hull autonomously, if any. Resolved per call site,
    /// never per candidate.
    const QuantBot* autonomousController() const;

    Uint32 timeLastShot;
};

#endif //ORNITHOPTER_H
