// Test executable only. The probe recompiles QuantBot.cpp and Player.cpp with these gates;
// no hook, protocol, player layout or save-format change enters the shipped application.
#pragma once
class Player;
class ObjectBase;
class BuilderBase;
namespace AgentSeat {
bool ownsBuild(const Player* player);
bool blockBuild(const Player* player);
void damage(const Player* player, const ObjectBase* object, int amount);
void productionPaid(const BuilderBase* builder, double credits);
}
