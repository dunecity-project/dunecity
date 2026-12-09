// Test executable only. The probe recompiles private gated and observed replacements;
// no hook, protocol, player layout or save-format change enters the shipped application.
#pragma once
#include <string>
class Player;
class ObjectBase;
class BuilderBase;
class House;
class QuantBot;
namespace AITelemetry { class Record; }
namespace CombatReward { struct Totals; }
namespace AgentSeat {
bool ownsBuild(const Player* player);
bool blockBuild(const Player* player);
void damage(const Player* player, const ObjectBase* object, int amount);
void productionPaid(const BuilderBase* builder, double credits);
void buildingPaid(const BuilderBase* builder, double credits);
void importPaid(const BuilderBase* builder, unsigned item, double credits);
void produced(const BuilderBase* builder, const ObjectBase* object, unsigned orderedItem);
void objectRemoved(const ObjectBase* object);
void repairReceipt(const ObjectBase* object, bool completed);
void commanderDecision(const Player* player, const std::string& event, const AITelemetry::Record& record);
void combatReward(const House* beneficiary, unsigned item, const CombatReward::Totals& reward, const ObjectBase* target);
void commandArmy(QuantBot* bot);
}
