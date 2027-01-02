// The agent seat (include/players/AgentSeat.h): the scenario harness drives it headless, and the
// game hosts it for llmAgent players. It reads QuantBot's, the game's and the buildings' private
// state through AgentSeat::Access, which those classes befriend.
#include <players/AgentSeat.h>
#include <config.h>
#include <players/AgentJson.h>
#include <players/AgentSeatFleet.h>
#include <players/AgentSeatMatch.h>
#include <Game.h>
#include <GameInitSettings.h>
#include <House.h>
#include <MissionObjectives.h>
#include <Map.h>
#include <ScreenBorder.h>
#include <sand.h>
#include <globals.h>
#include <players/QuantBot.h>
#include <FileClasses/INIFile.h>
#include <misc/FileSystem.h>
#include <misc/RazorMissionRules.h>
#include <misc/fnkdat.h>
#include <misc/GameActivity.h>
#include <Network/GameStateDigest.h>
#include <mod/ModManager.h>
#include <Command.h>
#include <CommandAuthorization.h>
#include <structures/ZoneStructure.h>
#include <dunecity/CityEffects.h>
#include <dunecity/RefineryPlacement.h>
#include <structures/BuilderBase.h>
#include <structures/ConstructionYard.h>
#include <structures/Refinery.h>
#include <structures/ResearchLab.h>
#include <structures/StarPort.h>
#include <units/HarvesterHelpers.h>
#include <units/Carryall.h>
#include <units/GroundUnit.h>
#include <units/MCV.h>
#include <players/CombatPowerPolicy.h>
#include <players/CombatReward.h>
#include <players/QuantBotBuildPolicy.h>
#include <players/QuantBotBuildPass.h>
#include <players/CityPlacementPolicy.h>
#include <players/HumanPlayer.h>
#include <FileClasses/FontManager.h>
#include <FileClasses/GFXManager.h>
#include <FileClasses/HeadlessAssets.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/music/MusicPlayer.h>
#include <GameInterface.h>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <variant>
#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <filesystem>
#include <climits>
#include <ctime>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AgentSeat {
// Game, QuantBot, ObjectBase, Refinery, MCV and AITelemetry::DecisionLog befriend Access, so the seat reads
// their private state through its members: Session and these helpers.
class Access {
public:
    class Session;
    static void commandArmy(QuantBot* bot);
    static void planBuildingSites(Game& game) {
        auto options=game.gameInitSettings.getGameOptions(); options.planBuildingSites=true;
        game.gameInitSettings.setGameOptions(options);
    }
    static std::uint64_t worldDigest(Game& game);
    static std::unique_ptr<Game> startMatch(const GameInitSettings& init);
    static bool extractingSpice(const Refinery& refinery, int bay) { return refinery.extractingSpice[bay]; }
    static Uint32 bayHarvester(const Refinery& refinery, int bay) { return refinery.harvesters[bay].getObjectID(); }
};
using Session=Access::Session;
} // namespace AgentSeat

namespace DuneCityAudit {
FleetObservation fleet;

static void censorFleetTrip(FleetHarvesterObservation& unit, Uint32 cycle) {
    if (unit.owner<0) return;
    auto& house=fleet.houses[unit.owner];
    if (unit.unloadCycle>=0) {
        ++house.tripCensored;
        house.censoredTripCycles+=cycle-unit.unloadCycle;
    } else {
        ++house.unstartedCensored;
        house.unstartedCensoredCycles+=cycle-unit.firstCycle;
    }
    unit.unloadCycle=-1; unit.owner=-1;
}

void observeFleet(Game& game) {
    const Uint32 cycle=game.getGameCycleCount();
    if (!fleet.initialized || fleet.game!=&game || fleet.map!=currentGameMap || cycle<fleet.cycle) {
        fleet=FleetObservation{};
        fleet.game=&game; fleet.map=currentGameMap;
    } else if (cycle==fleet.cycle) return; // sample() can revisit the same tick.
    const bool contiguous=fleet.initialized && cycle==fleet.cycle+1;
    if (fleet.initialized) {
        const Uint32 elapsed=cycle-fleet.cycle;
        fleet.maxStep=std::max(fleet.maxStep,int64_t(elapsed));
        if (contiguous) {
            ++fleet.observedCycles;
            // Left-endpoint integration of every observed tick, including bays
            // waiting for a carryall after their cargo has become empty.
            for (auto& house:fleet.houses) {
                house.capitalCycles+=house.capital;
                house.harvesterCycles+=house.harvesters;
                house.bayCycles+=house.bays;
                house.occupiedCycles+=house.occupied;
                house.unloadingCycles+=house.unloading;
            }
        } else {
            ++fleet.gaps; fleet.gapCycles+=elapsed;
            for (auto& entry:fleet.harvesters) {
                censorFleetTrip(entry.second,fleet.cycle);
                entry.second.inBay=false;
            }
        }
    }
    for (auto& house:fleet.houses) {
        house.harvesters=house.carryalls=house.refineries=house.repairYards=0;
        house.bays=house.occupied=house.unloading=0;
        house.capital=0;
    }
    for (const auto* unit:unitList) {
        if (unit->getHealth()<=0) continue;
        const int owner=unit->getOwner()->getHouseID();
        const auto item=unit->getItemID();
        auto& house=fleet.houses[owner];
        if (isCarryallUnit(item)) {
            ++house.carryalls;
            house.capital+=game.objectData.data[item][owner].price;
        }
        if (!isHarvesterLikeUnit(item)) continue;
        ++house.harvesters;
        house.capital+=game.objectData.data[item][owner].price;
        const auto inserted=fleet.harvesters.try_emplace(unit->getObjectID());
        auto& seen=inserted.first->second;
        seen.previous=!inserted.second && contiguous && seen.cycle==fleet.cycle && seen.owner==owner;
        if (seen.owner!=owner) {
            censorFleetTrip(seen,contiguous ? cycle : fleet.cycle);
            seen.firstCycle=cycle;
            seen.inBay=false;
        }
        seen.owner=owner; seen.cycle=cycle; seen.nowInBay=false;
        seen.previousCargoRaw=seen.cargoRaw;
        seen.cargoRaw=harvesterGetAmountOfSpice(unit).getRawValue();
    }
    for (const auto* structure:structureList) {
        if (structure->getHealth()<=0) continue;
        const int owner=structure->getOwner()->getHouseID();
        auto& house=fleet.houses[owner];
        if (structure->getItemID()==Structure_RepairYard) {
            ++house.repairYards;
            house.capital+=game.objectData.data[Structure_RepairYard][owner].price;
        }
        const auto* refinery=dynamic_cast<const Refinery*>(structure);
        if (!refinery) continue;
        ++house.refineries;
        house.capital+=game.objectData.data[structure->getItemID()][owner].price;
        auto& seen=fleet.refineries[structure->getObjectID()];
        if (seen.owner!=owner) seen=FleetRefineryObservation{};
        if (contiguous && seen.owner==owner && seen.cycle==fleet.cycle) {
            seen.bayCycles+=seen.bays;
            seen.occupiedCycles+=seen.occupied;
            seen.unloadingCycles+=seen.unloading;
        }
        seen.owner=owner; seen.cycle=cycle; seen.bays=refinery->getNumBays();
        seen.occupied=seen.unloading=0;
        house.bays+=seen.bays;
        for (int bay=0;bay<seen.bays;++bay) {
            if (!AgentSeat::Access::extractingSpice(*refinery,bay)) continue;
            ++seen.occupied; ++house.occupied;
            // getContainedHarvester() resolves a lazy ObjectPointer; use its
            // stored ID and the object manager's read-only lookup instead.
            const auto* object=game.getObjectManager().getObject(AgentSeat::Access::bayHarvester(*refinery,bay));
            if (!object || object->getHealth()<=0 || !isHarvesterLikeObject(object)) continue;
            auto found=fleet.harvesters.find(object->getObjectID());
            if (found==fleet.harvesters.end()) continue;
            auto& unit=found->second;
            unit.nowInBay=true;
            if (unit.cargoRaw>0) { ++seen.unloading; ++house.unloading; }
            // A small delivery can be fully extracted on its entry tick.
            if (unit.cargoRaw<=0 && !(unit.previous && unit.previousCargoRaw>0)) continue;
            if (unit.inBay) continue;
            auto& ownerStats=fleet.houses[unit.owner];
            if (!unit.previous) {
                ++ownerStats.unloadCensored; // Already unloading at first sight or after a gap.
                continue;
            }
            ++ownerStats.unloadStarts;
            if (unit.unloadCycle>=0) {
                const int64_t duration=cycle-unit.unloadCycle;
                ++ownerStats.trips; ownerStats.tripCycles+=duration;
                if (ownerStats.tripMin<0 || duration<ownerStats.tripMin) ownerStats.tripMin=duration;
                ownerStats.tripMax=std::max(ownerStats.tripMax,duration);
            } else {
                ++ownerStats.tripLeftCensored; // No preceding observed unload start.
                ownerStats.leftCensoredCycles+=cycle-unit.firstCycle;
            }
            unit.unloadCycle=cycle;
        }
    }
    for (auto it=fleet.harvesters.begin();it!=fleet.harvesters.end();) {
        if (it->second.cycle!=cycle) {
            censorFleetTrip(it->second,contiguous ? cycle : fleet.cycle);
            it=fleet.harvesters.erase(it);
        } else {
            it->second.inBay=it->second.nowInBay;
            ++it;
        }
    }
    for (auto it=fleet.refineries.begin();it!=fleet.refineries.end();)
        if (it->second.cycle!=cycle) it=fleet.refineries.erase(it);
        else ++it;
    fleet.initialized=true; fleet.cycle=cycle; ++fleet.steps;
}
} // namespace DuneCityAudit

namespace AgentSeat {
struct CommanderReceipt {
    std::string reason;
    int required=-1;
    Uint32 cycle=0, thresholdCycle=0;
    unsigned launches=0;  // Every ground_hunt (wave launch) of this house, agent-ordered or QuantBot's own.
    bool observed=false;
};
// Informed benchmark only: the agent's whole-army directive. The seat never moves a unit
// itself; QuantBot applies the directive in its own army pass (commandArmy below). The
// informed-v2 seat has only the attack order; retreat and auto belong to informed-v1.
struct ArmyDirective {
    std::string mode="auto";
    bool attackPending=false, retreatHold=false, retreatStarted=false, capturing=false;
    Uint32 since=0;
    Json captured, lastResult;
    unsigned attacks=0, launched=0, retreats=0;
};
struct QuantBotSummary {
    std::map<std::string,uint64_t> counts;
    std::map<std::string,uint64_t> deferred;
    std::map<std::string,double> firstSeconds;
    std::map<int,std::map<std::string,uint64_t>> periods;
};
struct SeatAudit {
    bool agentBuild=false;
    const Player* fighter=nullptr;  // The seat's player while the model orders the attacks (AI role Fighter).
    bool realtimeSeat=false;  // A builder seat in real time: a player's agent or its harness stand-in.
    unsigned blockedBuildOrders=0, quantbotBuildOrders=0;
    Json damageAlerts=Json::array(), reportEvents=Json::array();
    double militaryPaid=0, buildingPayments=0, lostValue=0;
    std::set<Uint32> deliveryCarriers;
    std::map<int,int> removedLossCounters;
    std::map<Uint32,double> visibleKilledValue;
    std::map<Uint32,int> visibleBuildingKills;
    std::map<Uint32,bool> requestedRepairs;
    CommanderReceipt commanderReceipt;
    QuantBotSummary quantbotSummary;
    std::map<Uint32,CombatReward::Totals> visibleRewards;
    std::map<Uint32,CombatReward::Totals> damageTaken;  // Hostile hits on this house's own objects, by their type.
    std::map<Uint32,int> initialLosses;  // The house's loss counters when the seat started.
    Json waves=Json::array(), raids=Json::array();  // QuantBot's ground waves and airlift raids for this house.
    struct AirHit { Uint32 cycle=0, target=0, item=0; unsigned hits=0; double hp=0; };
    std::map<Uint32,AirHit> airHits;
    bool informed=false;
    int informedRevision=0;
    ArmyDirective directive;
};
static std::array<SeatAudit*,NUM_HOUSES> seatAudits{};
static int registeredSeats=0;  // While 0 the hooks return before touching their arguments' houses.
static SeatAudit* auditFor(const House* house) {
    return registeredSeats && house ? seatAudits[house->getHouseID()] : nullptr;
}
struct AuditRegistration {
    const House* house;
    AuditRegistration(const House* owner,SeatAudit* audit):house(owner) {
        if(seatAudits[house->getHouseID()]) throw std::runtime_error("house already has an agent seat");
        seatAudits[house->getHouseID()]=audit; ++registeredSeats;
    }
    ~AuditRegistration() { seatAudits[house->getHouseID()]=nullptr; --registeredSeats; }
};
void (*sampleProbe)(Game&)=nullptr;
// Houses that take part: a team and at least one player (sandworm/neutral owners excluded).
static std::vector<const House*> playingHouses(const Game& game) {
    std::vector<const House*> houses;
    for(int h=0;h<NUM_HOUSES;++h) {
        const House* house=game.getHouse(h);
        if(house && house->getTeamID()!=0 && !house->getPlayerList().empty()) houses.push_back(house);
    }
    return houses;
}
// The single team still alive, 0 while two or more teams remain, -1 if none is left.
static int survivingTeam(const Game& game) {
    std::set<int> teams;
    for(const House* house:playingHouses(game)) if(house->isAlive()) teams.insert(house->getTeamID());
    if(teams.empty()) return -1;
    return teams.size()==1 ? *teams.begin() : 0;
}
bool versusEnabled() {
    const char* value=std::getenv("AGENT_SEAT_VERSUS");
    return value && value[0]=='1' && value[1]=='\0';
}
bool observerMode() {
    const char* value=std::getenv("AGENT_SEAT_OBSERVER");
    return value && value[0]=='1' && value[1]=='\0';
}
// AGENT_SEAT_LOSS_ON_LAST_BUILDING=1: the single seat loses as soon as its last building other than
// walls and parks is destroyed, even with units left (Dune Bench 1.7.0 All against Atreides).
static bool lossOnLastBuildingMode() {
    const char* value=std::getenv("AGENT_SEAT_LOSS_ON_LAST_BUILDING");
    return value && value[0]=='1' && value[1]=='\0';
}
// AGENT_SEAT_CONCRETE_FIRST=1: the seat's house plans each building's concrete first (Dune Bench
// 1.8.0). Unset, a scenario seat plans with the switch off, as every seat before it did.
static bool concreteFirstMode() {
    const char* value=std::getenv("AGENT_SEAT_CONCRETE_FIRST");
    return value && value[0]=='1' && value[1]=='\0';
}
// AGENT_SEAT_INFORMED: 1 = informed-v1 seat (army attack, retreat, auto), 2 = informed-v2
// (army attack only, plus the cumulative wave count in partner.readiness); unset = not informed.
static int informedMode() {
    const char* value=std::getenv("AGENT_SEAT_INFORMED");
    if(!value || !*value) return 0;
    if((value[0]=='1' || value[0]=='2') && value[1]=='\0') return value[0]-'0';
    throw std::runtime_error("AGENT_SEAT_INFORMED must be 1 or 2");
}
// AGENT_SEAT_REALTIME=<speed>: the game runs on the wall clock at that multiple of normal speed
// (0.25..8) and never waits for the agent; unset or empty keeps the paused lockstep seat.
static double realtimeSpeed() {
    const char* value=std::getenv("AGENT_SEAT_REALTIME");
    if(!value || !*value) return 0;
    char* end=nullptr;
    const double speed=std::strtod(value,&end);
    if(*end || !(speed>=0.25 && speed<=8)) throw std::runtime_error("AGENT_SEAT_REALTIME must be 0.25..8");
    return speed;
}
// AGENT_SEAT_VIDEO_STRIDE: game cycles between recorded frames; default 16.
static Uint32 videoStrideSetting() {
    const char* value=std::getenv("AGENT_SEAT_VIDEO_STRIDE");
    if(!value || !*value) return 16;
    char* end=nullptr;
    const long stride=std::strtol(value,&end,10);
    if(*end || stride<1 || stride>1000) throw std::runtime_error("AGENT_SEAT_VIDEO_STRIDE must be 1..1000");
    return Uint32(stride);
}
// Structures share their sidebar picture index; units keep the same order from the Carryall.
static_assert(int(TinyPicture_WindTrap)==int(Structure_WindTrap) && int(TinyPicture_WOR)==int(Structure_WOR));
static_assert(int(Unit_Tank)-int(Unit_Carryall)==int(TinyPicture_Tank)-int(TinyPicture_Carryall)
              && int(Unit_Troopers)-int(Unit_Carryall)==int(TinyPicture_Troopers)-int(TinyPicture_Carryall));
inline unsigned tinyPictureFor(int item) {
    if(item>=Structure_Barracks && item<=Structure_WOR) return unsigned(item);
    if(item>=Unit_Carryall && item<=Unit_Troopers) return unsigned(item-Unit_Carryall+TinyPicture_Carryall);
    return TinyPicture_ConstructionYard;
}
std::string presetFromEnv(const char* key) {
    const std::string preset=std::getenv(key) ? std::getenv(key) : "none";
    if(preset!="builder" && preset!="none" && preset!="scripted-rusher")
        throw std::runtime_error(std::string(key)+" must be builder, none or scripted-rusher");
    return preset;
}
HOUSETYPE opponentHouse(int house) {
    if(house!=HOUSE_HARKONNEN && house!=HOUSE_ATREIDES)
        throw std::runtime_error("versus seats require Harkonnen and Atreides");
    return house==HOUSE_HARKONNEN ? HOUSE_ATREIDES : HOUSE_HARKONNEN;
}
Options Options::fromEnvironment() {
    Options o;
    o.versus=versusEnabled(); o.observer=observerMode(); o.lossOnLastBuilding=lossOnLastBuildingMode();
    o.concreteFirst=concreteFirstMode();
    o.informed=informedMode(); o.realtime=realtimeSpeed(); o.videoStride=videoStrideSetting();
    if(const char* path=std::getenv("AGENT_SEAT_VIDEO")) o.videoPath=path;
    o.preset=presetFromEnv("AGENT_SEAT_PRESET"); o.opponentPreset=presetFromEnv("AGENT_SEAT_OPPONENT_PRESET");
    if(const char* id=std::getenv("AGENT_SEAT_GAME_ID")) o.gameID=id;
    if(const char* floor=std::getenv("AGENT_SEAT_CREDIT_FLOOR")) o.creditFloor=std::max(0,std::stoi(floor));
    if(const char* configured=std::getenv("AGENT_SEAT_TEST_COHORT_UNITS")) {
        if(std::string(configured)!="6" && std::string(configured)!="10")
            throw std::runtime_error("fixed cohorts require the six/ten-unit research-only preset");
        o.cohortUnits=std::stoi(configured);
    }
    if(const char* fd=std::getenv("AGENT_SEAT_READ_FD")) o.readFD=std::stoi(fd);
    if(const char* fd=std::getenv("AGENT_SEAT_WRITE_FD")) o.writeFD=std::stoi(fd);
    if(const char* path=std::getenv("AGENT_SEAT_ENDPOINT")) o.endpoint=path;
    if(const char* path=std::getenv("AGENT_SEAT_LOG")) o.logPath=path;
    if(const char* name=std::getenv("AGENT_SEAT_WATCH"); name && *name) o.watch=o.label=name;
    return o;
}
static bool militaryItem(int item) {
    return isUnit(item) && !isHarvesterLikeUnit(item) && item!=Unit_Carryall && item!=Unit_MCV
        && item!=Unit_Sandworm && item!=Unit_Frigate;
}
// A house's army fighting record since the seat started. Both sides count combat units only
// (militaryItem): the kills, damage and losses of turrets, harvesters, carryalls and MCVs are
// left out. Kills and damage dealt are the credited hostile hits of combat_types.
static Json armyRecord(const House& house, const SeatAudit& audit) {
    double kills=0, killedValue=0, damageHp=0, damageValue=0, takenHp=0, takenValue=0, lostValue=0;
    int buildingsKilled=0, lost=0;
    for(const auto& [item,total]:audit.visibleRewards) if(militaryItem(item)) {
        kills+=double(total.kills); damageHp+=total.hpRemovedMilli/1000.0; damageValue+=total.damageMilli/1000.0;
    }
    for(const auto& [item,value]:audit.visibleKilledValue) if(militaryItem(item)) killedValue+=value;
    for(const auto& [item,count]:audit.visibleBuildingKills) if(militaryItem(item)) buildingsKilled+=count;
    for(const auto& [item,total]:audit.damageTaken) if(militaryItem(item)) {
        takenHp+=total.hpRemovedMilli/1000.0; takenValue+=total.damageMilli/1000.0;
    }
    for(int item=Unit_FirstID;item<=Unit_LastID;++item) if(militaryItem(item)) {
        const int count=house.getNumLostItems(item)-audit.initialLosses.at(item);
        lost+=count; lostValue+=double(count)*currentGame->objectData.data[item][house.getHouseID()].price;
    }
    Json record=Json::object();
    record["kills"]=kills; record["buildings_killed"]=buildingsKilled; record["killed_value"]=killedValue;
    record["damage_hp"]=damageHp; record["damage_value"]=damageValue; record["taken_hp"]=takenHp;
    record["taken_value"]=takenValue; record["lost"]=lost; record["lost_value"]=lostValue;
    return record;
}
static Json reportObject(const ObjectBase* object, const char* event) {
    Json row=Json::object(); const int item=object->getItemID();
    row["event"]=event; row["id"]=object->getObjectID(); row["item"]=item;
    row["name"]=getItemNameByID(item); row["cycle"]=currentGame->getGameCycleCount();
    row["at"]=Json::Array{object->getLocation().x,object->getLocation().y};
    row["price"]=currentGame->objectData.data[item][object->getOriginalHouseID()].price;
    row["military"]=militaryItem(item); row["structure"]=isStructure(item);
    row["harvester"]=isHarvesterLikeUnit(item);
    return row;
}
void repairReceipt(const ObjectBase* object, bool completed) {
    auto* audit=auditFor(object->getOwner());
    if(!audit) return;
    auto goal=audit->requestedRepairs.find(object->getObjectID());
    if(goal==audit->requestedRepairs.end() || (!completed && goal->second)) return;
    Json event=reportObject(object,completed ? "repair_completed" : "repair_stopped");
    if(completed) audit->requestedRepairs.erase(goal);
    else {
        event["reason"]="credits fell below native repair minimum (5)";
        goal->second=true;
    }
    audit->reportEvents.push(std::move(event));
}
void objectRemoved(const ObjectBase* object) {
    const House* owner=object->getOwner();
    auto* audit=auditFor(owner);
    if(!audit) return;
    audit->requestedRepairs.erase(object->getObjectID());
    const int item=object->getItemID(), count=owner->getNumLostItems(item);
    const bool departure=audit->deliveryCarriers.erase(object->getObjectID()) && object->getHealth()>0;
    const bool lost=!departure && count>audit->removedLossCounters[item];
    Json row=reportObject(object,departure ? "delivery_departed" : lost ? "lost" : "removed");
    if(lost) audit->lostValue+=currentGame->objectData.data[item][object->getOriginalHouseID()].price;
    audit->removedLossCounters[item]=count;
    audit->reportEvents.push(std::move(row));
}
void produced(const BuilderBase* builder, const ObjectBase* object, unsigned orderedItem) {
    auto* audit=auditFor(builder->getOwner());
    if(!audit) return;
    Json row=reportObject(object,"produced");
    row["builder"]=builder->getObjectID(); row["ordered_item"]=orderedItem;
    audit->reportEvents.push(std::move(row));
}
void buildingPaid(const BuilderBase* builder, double credits) {
    if(auto* audit=auditFor(builder->getOwner())) audit->buildingPayments+=credits;
}
static bool isQuantBotSummaryEvent(const std::string& event) {
    return event=="attack_schedule" || event=="attack_deferred" || event=="ground_hunt"
        || event=="launcher_wave_resumed" || event=="airlift_raid"
        || event=="defence_response" || event=="defence_declined" || event=="base_scramble"
        || event=="structure_lost" || event=="unit_lost";
}
void commanderDecision(const Player* player, const std::string& event, const AITelemetry::Record& record) {
    auto* audit=player ? auditFor(player->getHouse()) : nullptr;
    if(!audit) return;
    const bool summarized=isQuantBotSummaryEvent(event);
    const bool detailed=event=="attack_deferred" || event=="ground_hunt" || event=="airlift_raid";
    if(!summarized && !detailed) return;
    const Uint32 cycle=currentGame->getGameCycleCount();
    const double seconds=cycle*GAMESPEED_DEFAULT/1000.0;
    if(summarized) {
        auto& qs=audit->quantbotSummary;
        ++qs.counts[event];
        qs.firstSeconds.emplace(event,seconds);
        ++qs.periods[int(seconds/300.0)][event];
    }
    if(!detailed) return;
    const Json details=Json::parse(record.json());
    if(event=="attack_deferred") {
        const std::string reason=details.has("reason") ? details.at("reason").text() : "unknown";
        ++audit->quantbotSummary.deferred[reason];
    }
    if(event=="airlift_raid") {
        Json raid=Json::object(); raid["cycle"]=cycle; raid["seconds"]=seconds;
        raid["kind"]=details.at("kind"); raid["units"]=details.at("units");
        raid["target"]=getItemNameByID(details.at("target_item").integer());
        audit->raids.push(std::move(raid));
        return;
    }
    if(auto& directive=audit->directive; directive.capturing
       && (event=="ground_hunt" || std::holds_alternative<std::nullptr_t>(directive.captured.value))) {
        directive.captured=details; directive.captured["event"]=event;
    }
    auto& commanderReceipt=audit->commanderReceipt;
    commanderReceipt.observed=true; commanderReceipt.cycle=cycle;
    commanderReceipt.reason=event=="ground_hunt" ? "launched" : details.has("reason") ? details.at("reason").text() : "unspecified";
    if(event=="ground_hunt") {
        Json wave=Json::object(); wave["number"]=++commanderReceipt.launches; wave["cycle"]=cycle;
        wave["seconds"]=cycle*GAMESPEED_DEFAULT/1000.0; wave["members"]=details.at("members"); wave["value"]=details.at("value");
        const int front=details.has("front_house") ? details.at("front_house").integer() : -1;
        wave["front"]=front>=0 && front<NUM_HOUSES ? Json(getHouseNameByNumber(static_cast<HOUSETYPE>(front))) : Json();
        wave["ordered"]=audit->directive.capturing;  // launched by the agent's attack order
        if(audit->informedRevision>1) {  // informed-v2: every launch is an alert, so the window ends at it.
            Json alert=wave; alert["event"]="wave_launched"; audit->damageAlerts.push(std::move(alert));
        }
        // The army's record at the launch: each wave's result is measured from here to the next launch.
        wave["at_launch"]=armyRecord(*player->getHouse(),*audit); audit->waves.push(std::move(wave));
    }
    if(details.has("required_military")) {
        commanderReceipt.required=details.at("required_military").integer();
        commanderReceipt.thresholdCycle=commanderReceipt.cycle;
    }
}
void combatReward(const House* beneficiary, unsigned item, const CombatReward::Totals& reward, const ObjectBase* target) {
    if(!target) return;
    if(auto* victim=auditFor(target->getOwner()); victim && reward.hits) {  // hit() pays hostile hits on live targets only
        if(victim->informed && isOrnithopterUnit(item) && !currentGame->getGameInitSettings().getGameOptions().fogOfWar) {
            auto& air=victim->airHits[target->getObjectID()];
            air.cycle=currentGame->getGameCycleCount();
            air.target=target->getObjectID();
            air.item=target->getItemID();
            air.hits+=reward.hits;
            air.hp+=reward.hpRemovedMilli/1000.0;
        }
        auto& taken=victim->damageTaken[target->getItemID()];
        taken.damageMilli+=reward.damageMilli; taken.hits+=reward.hits; taken.kills+=reward.kills;
        taken.hpRemovedMilli+=reward.hpRemovedMilli;
    }
    auto* audit=auditFor(beneficiary);
    if(!audit) return;
    if(currentGame->getGameInitSettings().getGameOptions().fogOfWar && !target->isVisible(beneficiary->getTeamID())) return;
    auto& total=audit->visibleRewards[item];
    total.damageMilli+=reward.damageMilli; total.hits+=reward.hits; total.kills+=reward.kills;
    total.hpRemovedMilli+=reward.hpRemovedMilli;
    if(reward.hits && target->getHealth()<=0) {
        audit->visibleKilledValue[item]+=currentGame->objectData.data[target->getItemID()][target->getOriginalHouseID()].price;
        if(isStructure(target->getItemID())) ++audit->visibleBuildingKills[item];
    }
}
void damage(const Player*, const ObjectBase* object, int amount) {
    if(!object || !object->isAStructure() || amount<=0) return;
    auto* audit=auditFor(object->getOwner());
    if(!audit) return;
    Json a=Json::object(); a["event"]="base_attacked"; a["id"]=object->getObjectID();
    a["item"]=object->getItemID(); a["cycle"]=currentGame->getGameCycleCount(); audit->damageAlerts.push(std::move(a));
}
void productionPaid(const BuilderBase* builder, double credits) {
    auto* audit=auditFor(builder->getOwner());
    if(!audit) return;
    if(militaryItem(builder->getCurrentProducedItem())) audit->militaryPaid+=credits;
    else if(isStructure(builder->getCurrentProducedItem())) audit->buildingPayments+=credits;
}
void importPaid(const BuilderBase* builder, unsigned item, double credits) {
    if(auto* audit=auditFor(builder->getOwner()); audit && militaryItem(item)) audit->militaryPaid+=credits;
}
bool ownsBuild(const Player* player) {
    const auto* audit=player ? auditFor(player->getHouse()) : nullptr;
    return audit && audit->agentBuild && dynamic_cast<const QuantBot*>(player);
}
bool realtimeBuilder(const Player* player) {
    const auto* audit=player ? auditFor(player->getHouse()) : nullptr;
    return audit && audit->agentBuild && audit->realtimeSeat && dynamic_cast<const QuantBot*>(player);
}
bool blockBuild(const Player* player) {
    auto* audit=player ? auditFor(player->getHouse()) : nullptr;
    if(audit && dynamic_cast<const QuantBot*>(player)) {
        if(audit->agentBuild) { ++audit->blockedBuildOrders; return true; }
        ++audit->quantbotBuildOrders;
    }
    return false;
}
bool ordersAttacks(const Player* player) {
    const auto* audit=player ? auditFor(player->getHouse()) : nullptr;
    if(!audit || audit->fighter!=player) return false;
    // Once the enemy has no building left, QuantBot hunts down the rest.
    for(const auto* s:structureList)
        if(s->getOwner()->getTeamID()!=player->getHouse()->getTeamID() && s->getItemID()!=Structure_Wall) return true;
    return false;
}
// Called by the seat's own QuantBot right after its army posture pass and before attack(),
// so an agent directive runs through QuantBot's real launch and recall code under its issuer.
void commandArmy(QuantBot* bot) { Access::commandArmy(bot); }
void Access::commandArmy(QuantBot* bot) {
    auto* audit=bot ? auditFor(bot->getHouse()) : nullptr;
    if(!audit || !audit->informed) return;
    auto& directive=audit->directive;
    if(!directive.attackPending && !directive.retreatHold) return;
    const Uint32 now=currentGame->getGameCycleCount();
    Json result=Json::object(); result["seconds"]=now*GAMESPEED_DEFAULT/1000.0;
    const auto previous=bot->armyPosture;
    if(directive.retreatHold) {
        result["command"]="retreat";
        if(!bot->recoveryActive()) {
            directive.retreatHold=directive.retreatStarted=false; directive.mode="auto";
            result["status"]="released"; result["reason"]="QuantBot's army posture is inactive for this house";
            directive.lastResult=std::move(result); return;
        }
        if(directive.retreatStarted) {
            // Hold: Recovering only returns to Offensive after its stabilise time, so keep it fresh.
            if(previous==ArmyPosturePolicy::Posture::Offensive) bot->armyPosture=ArmyPosturePolicy::Posture::Recovering;
            if(bot->armyPosture==ArmyPosturePolicy::Posture::Recovering) bot->postureSince=now;
            return;
        }
        int adopted=0;
        for(const auto* unit:unitList) {
            if(!bot->orderableCombatUnit(unit) || !unit->isAGroundUnit() || unit->getAttackMode()!=HUNT) continue;
            if(bot->unitRole(unit,{QuantBot::UnitRole::Repair})!=QuantBot::UnitRole::Free) continue;
            adopted+=bot->customWave.members.insert(unit->getObjectID()).second;
        }
        bot->armyPosture=ArmyPosturePolicy::Posture::Withdrawing; bot->postureSince=now; bot->recallCursor=0;
        const int members=int(bot->customWave.members.size());
        bot->traceDecision("army_posture",AITelemetry::Record().set("from",ArmyPosturePolicy::postureName(previous))
            .set("to",ArmyPosturePolicy::postureName(bot->armyPosture)).set("reason","agent_retreat")
            .set("wave_members",members).set("adopted",adopted)
            .set("rally_x",bot->protectedRally.x).set("rally_y",bot->protectedRally.y));
        directive.retreatStarted=true;
        result["status"]="withdrawing"; result["recalled_units"]=members; result["adopted_hunters"]=adopted;
        result["rally"]=bot->protectedRally.isInvalid() ? Json() : Json(Json::Array{bot->protectedRally.x,bot->protectedRally.y});
        directive.lastResult=std::move(result);
        return;
    }
    directive.attackPending=false; directive.mode="auto";
    result["command"]="attack"; result["posture_before"]=ArmyPosturePolicy::postureName(previous);
    if(bot->recoveryActive() && previous!=ArmyPosturePolicy::Posture::Offensive) {
        // A held posture suppresses dispatch inside launchGroundHunt; the order releases it.
        bot->armyPosture=ArmyPosturePolicy::Posture::Offensive; bot->postureSince=now; bot->recallCursor=0;
        bot->traceDecision("army_posture",AITelemetry::Record().set("from",ArmyPosturePolicy::postureName(previous))
            .set("to",ArmyPosturePolicy::postureName(bot->armyPosture)).set("reason","agent_attack"));
    }
    QuantBot::DirectedWave wave; wave.bypass=true; wave.kind="agent_attack";
    bot->pendingDirected=wave; bot->pendingDirectedCycle=now;
    directive.captured=Json(); directive.capturing=true;
    try { bot->launchGroundHunt(); }
    catch(...) { directive.capturing=false; bot->pendingDirectedCycle=std::numeric_limits<Uint32>::max(); throw; }
    directive.capturing=false; bot->pendingDirectedCycle=std::numeric_limits<Uint32>::max();
    const Json& event=directive.captured;
    if(event.has("event") && event.at("event").text()=="ground_hunt") {
        ++directive.launched; result["status"]="launched";
        for(const char* key:{"members","value","front_house","front_object","army_value"})
            if(event.has(key)) result[key]=event.at(key);
    } else if(event.has("event")) {
        result["status"]="deferred"; result["reason"]=event.has("reason") ? event.at("reason") : Json("unspecified");
        result["details"]=event;
    } else {
        result["status"]="not_launched";
        result["reason"]="QuantBot found no wave it could send: no free combat units, no reachable objective, or dispatch suppressed";
    }
    directive.lastResult=std::move(result);
}

class Access::Session : private SeatAudit {
    Game& game;
    House& house;
    AuditRegistration auditRegistration;
    QuantBot* partner=nullptr;
    const Options seatOptions;
    bool versus=seatOptions.versus;
    bool observer=versus || seatOptions.observer;
    bool lossOnLastBuilding=seatOptions.lossOnLastBuilding;
    // In real time the wall clock only paces cycles; each order receipt carries the cycle it was
    // applied at, so the same orders at the same cycles replay the game in lockstep.
    const double realtime=seatOptions.realtime;
    const Uint32 videoStrideCycles=seatOptions.videoStride;
    std::unique_ptr<Session> opponent;
    Uint32 endCycle;
    std::string gameID, preset;
    unsigned turn=0, placed=0;
    bool ended=false;
    bool ownedBuilding=false; // latched by observe(): an MCV-only start has no building to lose yet
    bool scriptedRusher=false;
    Uint32 lastScriptedSample=UINT32_MAX;
    int scriptedCohortUnits=0;
    Coord scriptedCohortOrigin=Coord::Invalid();
    Json scriptedCohortGrants=Json::array();
    // Fighter partner (BALANCE_PARTNER_ROLE=fighter): QuantBot only fights and pulls harvesters out of
    // danger, so the agent moves its harvesters and MCVs. An MCV sent to a site deploys on arrival.
    bool fighterPartner=false;
    struct PendingDeploy { Coord at; Uint32 since=0, arrived=0; };
    std::map<Uint32,PendingDeploy> pendingDeploys;
    using File=std::unique_ptr<FILE,decltype(&std::fclose)>;
    File input{nullptr,&std::fclose}, output{nullptr,&std::fclose};
    std::ofstream log;
    // Disk trace compaction: turns.jsonl[.gz] stores delta management.events, deduplicated builder
    // option names, and coalesced alert-only advances (flushed before any orders or every 10s),
    // while keeping the live IPC state() contract unchanged.
    static constexpr Uint32 kTraceStateIntervalCycles=MILLI2CYCLES(10000);
    size_t loggedReportEvents=0;
    std::set<int> loggedOptionItems;
    Uint32 lastLoggedStateCycle=0;
    bool hasLoggedState=false;
    bool hasPendingTraceState=false;
    Json pendingTraceState;
    unsigned pendingTraceTurn=0;
    FILE* video=nullptr;
    int videoWidth=0, videoHeight=0;
    Uint32 videoNext=0, videoLast=UINT32_MAX;
    unsigned videoFrames=0;
    std::vector<Uint8> videoPixels;
    void recordVideo(bool final=false) {
        const Uint32 cycle=game.getGameCycleCount();
        if(!video || videoLast==cycle || (!final && cycle<videoNext)) return;
        game.drawScreen();
        if(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_RGBA32,
                                videoPixels.data(),videoWidth*4)!=0)
            throw std::runtime_error(std::string("video capture failed: ")+SDL_GetError());
        if(std::fwrite(videoPixels.data(),1,videoPixels.size(),video)!=videoPixels.size() || std::fflush(video)!=0)
            throw std::runtime_error("video encoder stream closed");
        SDL_RenderPresent(renderer);
        videoLast=cycle; videoNext=cycle+videoStrideCycles; ++videoFrames;
    }
    // A watched match (AGENT_SEAT_WATCH) is live: it runs in a window at normal speed and waits for nobody,
    // neither for the AI to answer nor for a menu the watcher opened. An observer's input moves only their
    // camera; it never reaches the world.
    struct WatchClosed {};              // they closed the window or stopped the test
    const bool watching=!seatOptions.watch.empty();
    std::string watchLine;
    std::chrono::steady_clock::time_point watchDrawn{}, watchDue{};
    void watchSay(const std::string& line) {
        if(line==watchLine) return;
        watchLine=line;
        game.spectatorLabel=pFontManager->createTextureWithText(line,COLOR_WHITE,18);
    }
    // One picture and the watcher's input, at most every 16 ms; false when it is not yet time.
    bool watchFrame() {
        if(std::chrono::steady_clock::now()-watchDrawn<std::chrono::milliseconds(16)) return false;
        game.renderFrame();
        game.processInput();
        musicPlayer->musicCheck();
        watchDrawn=std::chrono::steady_clock::now();
        if(game.bQuitGame) throw WatchClosed();
        return true;
    }
    // The next cycle when it is due, with pictures until then. A match that is late catches up with few
    // pictures; one that is over a second late, on a slow computer, runs slower.
    void liveCycle() {
        using std::chrono::milliseconds;
        const auto now=[] { return std::chrono::steady_clock::now(); };
        if(watchDue==decltype(watchDue){}) watchDue=now();
        while(true) {
            if(now()-watchDue<milliseconds(100) || now()-watchDrawn>milliseconds(200)) watchFrame();
            if(now()>=watchDue) break;
            SDL_Delay(1);
        }
        watchDue=std::max(watchDue,now()-milliseconds(1000))+milliseconds(GAMESPEED_DEFAULT);
        game.updateGameState(); observe();
    }
    void watchStart() {
        SDL_SetWindowTitle(window,("Dune Bench: "+seatOptions.watch).c_str());
        SDL_RaiseWindow(window);
        Coord base=Coord::Invalid();    // Its Construction Yard, else the MCV it starts with.
        for(const auto* unit:unitList) if(unit->getOwner()==&house) {
            base=unit->getLocation();
            if(unit->getItemID()==Unit_MCV) break;
        }
        for(const auto* building:structureList) if(building->getOwner()==&house) {
            base=building->getLocation();
            if(building->getItemID()==Structure_ConstructionYard) break;
        }
        if(base.isValid()) screenborder->setNewScreenCenter(base*TILESIZE);
        game.bShowTime=true;
        watchSay("Dune Bench: "+seatOptions.watch);
    }
    // The result stays up for a moment; closing the window then only ends that moment.
    void watchEnd() {
        const std::string result=outcome();
        watchSay(fmt::sprintf(result=="won" ? _("%s has won") : result=="lost" ? _("%s has lost") : _("%s: a draw"),seatOptions.watch));
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(8);
        try { while(std::chrono::steady_clock::now()<until) if(!watchFrame()) SDL_Delay(1); }
        catch(const WatchClosed&) {}
    }
    Json alerts=Json::array();
    std::map<unsigned,std::pair<std::string,Json>> submitted;
    std::map<unsigned,std::pair<std::string,Json>> advanced;
    std::map<std::pair<unsigned,unsigned>,std::pair<std::string,Json>> followups;
    // Only recent receipts are kept: each full state Json is large and the whole
    // per-turn history grew without bound on long games.
    unsigned submissions=0;
    void trimReceipts() {
        const unsigned keep=4;
        while(!submitted.empty() && submitted.begin()->first+keep<turn) submitted.erase(submitted.begin());
        while(!advanced.empty() && advanced.begin()->first+keep<turn) advanced.erase(advanced.begin());
        while(!followups.empty() && followups.begin()->first.first+keep<turn) followups.erase(followups.begin());
    }
    std::map<unsigned,Uint32> snapshotCycles;  // real time: snapshot turn -> its cycle
    std::map<Uint32,size_t> attackedRows;      // real time: building -> its merged base_attacked alert
    struct Seen { int item; Uint32 cycle; };
    std::map<Uint32,Seen> seen;
    std::map<Uint32,bool> idle;
    std::map<Uint32,bool> waiting;
    int previousCredits=0;
    bool previousFull=false, previousShort=false;
    int creditFloor=seatOptions.creditFloor;
    Uint32 metricCycle=0;
    double metricSpice=0, metricTax=0, metricSales=0;
    double metricMilitaryPaid=0;
    std::map<std::string,double> metricLedger;
    std::map<Uint32,double> refineryDeliveries;
    std::map<Uint32,double> harvesterCargo;
    std::map<Uint32,Uint32> harvesterRefinery;
    std::set<std::pair<Uint32,Uint32>> agentPlans;
    std::map<Uint32,int> builtBaseline;
    std::map<Uint32,int> lossBaseline;
    std::map<Uint32,int> metricBuilt, metricLost;
    struct ProducerTime { Uint32 cycle=0; uint64_t available=0,idle=0; bool live=false,wasIdle=true; };
    std::map<Uint32,ProducerTime> producerTimes;
    void producerTime(Uint32 id,bool idleNow,Uint32 cycle) {
        auto& observation=producerTimes[id];
        if(observation.live) {
            const Uint32 elapsed=cycle-observation.cycle;
            observation.available+=elapsed;
            if(observation.wasIdle) observation.idle+=elapsed;
        }
        observation.cycle=cycle; observation.live=true; observation.wasIdle=idleNow;
    }
    void syncProducerTimes() {
        for(const auto* structure:structureList) if(structure->getOwner()==&house)
            if(const auto* builder=dynamic_cast<const BuilderBase*>(structure))
                producerTime(builder->getObjectID(),builder->getProductionQueueSize()==0 && !builder->isUpgrading(),
                             game.getGameCycleCount());
    }
    Json producerTimeState() const {
        Json result=Json::object();
        for(const auto& [id,observation]:producerTimes) {
            Json row=Json::object(); row["available_seconds"]=observation.available*GAMESPEED_DEFAULT/1000.0;
            row["idle_seconds"]=observation.idle*GAMESPEED_DEFAULT/1000.0;
            result[std::to_string(id)]=std::move(row);
        }
        return result;
    }
    std::map<Uint32,CombatReward::Totals> metricRewards;
    std::map<std::pair<Uint32,Uint32>,Uint32> blockedSince;
    int64_t metricTrips=0, metricTripCycles=0;
    static Json point(Coord p) { return Json::Array{p.x,p.y}; }
    // Research-only army control. Unlike remembered buildings, an attack target
    // must have an actually visible, explored footprint at this native cycle.
    bool scriptVisible(const ObjectBase* object) const {
        if(!object->isActive() || !object->isVisible(house.getTeamID())) return false;
        const Coord origin=object->getLocation();
        const Coord size=object->isAStructure() ? getStructureSize(object->getItemID()) : Coord(1,1);
        for(int y=0;y<size.y;++y) for(int x=0;x<size.x;++x) {
            if(!currentGameMap->tileExists(origin.x+x,origin.y+y)) continue;
            const auto* tile=currentGameMap->getTile(origin.x+x,origin.y+y);
            if(tile->isExploredByHouse(house.getHouseID()) && !tile->isFoggedByHouse(house.getHouseID()))
                return true;
        }
        return false;
    }
    Json scriptedState() const {
        Json result=Json::object(), units=Json::array(), enemies=Json::array(), frontier=Json::array();
        for(const auto* unit:unitList) {
            if(unit->getOwner()==&house && unit->isActive()) {
                Json own=row(unit);
                own["military"]=militaryItem(unit->getItemID()) && unit->canAttack();
                own["value"]=game.objectData.data[unit->getItemID()][unit->getProductionHouseID()].price;
                own["moving"]=unit->isMoving();
                units.push(std::move(own));
            } else if(unit->getOwner() && unit->getOwner()->getTeamID()!=house.getTeamID() && scriptVisible(unit)) {
                enemies.push(row(unit));
            }
        }
        static constexpr std::array<std::pair<int,int>,4> steps{{{1,0},{-1,0},{0,1},{0,-1}}};
        for(int y=0;y<currentGameMap->getSizeY();++y) for(int x=0;x<currentGameMap->getSizeX();++x) {
            const auto* tile=currentGameMap->getTile(x,y);
            if(!tile->isExploredByHouse(house.getHouseID()) || tile->isFoggedByHouse(house.getHouseID()) || tile->isBlocked())
                continue;
            for(const auto& [dx,dy]:steps) {
                if(!currentGameMap->tileExists(x+dx,y+dy)) continue;
                const auto* adjacent=currentGameMap->getTile(x+dx,y+dy);
                if(!adjacent->isExploredByHouse(house.getHouseID()) || adjacent->isFoggedByHouse(house.getHouseID())) {
                    Json site=Json::object(); site["at"]=point(Coord(x,y)); site["rock"]=tile->isRock();
                    frontier.push(std::move(site)); break;
                }
            }
        }
        result["research_only"]=true;
        result["units"]=std::move(units); result["enemy_units"]=std::move(enemies);
        result["visible_frontier"]=std::move(frontier);
        if(scriptedCohortUnits) {
            unsigned controllers=0, livePlayers=0;
            for(const auto& info:game.getGameInitSettings().getHouseInfoList()) {
                controllers+=unsigned(info.playerInfoList.size());
                if(const auto* owner=game.getHouse(info.houseID)) livePlayers+=unsigned(owner->getPlayerList().size());
            }
            if(controllers!=2 || livePlayers!=2)
                throw std::runtime_error("fixed pressure needs exactly two real registered controllers");
            result["controller_count"]=controllers; result["live_player_count"]=livePlayers;
            result["non_cohort_army"]="ordinary native AI";
            Json spec=Json::object(); spec["units"]=scriptedCohortUnits;
            spec["source"]="test-fixture-grant; never canonical evidence";
            spec["seconds"]=scriptedCohortUnits==6 ? Json::Array{200} : Json::Array{330,390};
            result["fixture_cohort_spec"]=std::move(spec);
            result["fixture_grants"]=scriptedCohortGrants;
        }
        return result;
    }
    bool visible(const ObjectBase* object) const {
        if(scriptedRusher) return scriptVisible(object);
        return !game.getGameInitSettings().getGameOptions().fogOfWar || object->isVisible(house.getTeamID());
    }
    // The player can switch the AI role at any time.
    void syncRole() {
        if(!seatOptions.hosted) return;
        fighter=partner->fighterOnly() ? partner : nullptr; agentBuild=!fighter;
    }
    // What an object is worth in a fight: its price at its current health, twice that for a turret.
    int strength(const ObjectBase* object) const {
        const int price=game.objectData.data[object->getItemID()][object->getProductionHouseID()].price;
        return int(CombatPowerPolicy::unitValue(price,object->getHealth().lround(),object->getMaxHealth()))*(object->isAStructure() ? 2 : 1);
    }
    // The enemy's turrets at a place and all of his units that are close enough to join in.
    int defenders(Coord at, int unitReach=22, int turretReach=10) const {
        int sum=0;
        const auto add=[&](const ObjectBase* foe, int reach) {
            if(foe->getOwner() && foe->getOwner()->getTeamID()!=house.getTeamID() && !foe->getOwner()->isNatives() && foe->isActive()
               && foe->canAttack() && visible(foe) && blockDistance(foe->getLocation(),at)<=reach) sum+=strength(foe);
        };
        for(const auto* unit:unitList) if(militaryItem(unit->getItemID())) add(unit,unitReach);
        for(const auto* turret:structureList) if(turret->getItemID()!=Structure_Palace) add(turret,turretReach);
        return sum;
    }
    // Everybody who isn't following the player's own order, on the way to repair or busy with an attack. An attack is
    // over for a unit that stands still and has nothing to shoot at. It may take a few seconds to get going though.
    std::map<Uint32,Uint32> sent;  // the units on an attack, and since which cycle
    bool onAttack(const UnitBase* unit) const {
        const auto attack=sent.find(unit->getObjectID());
        const auto order=partner->manualUnitOrders.find(unit->getObjectID());
        return attack!=sent.end() && order!=partner->manualUnitOrders.end() && attack->second==order->second;
    }
    std::vector<const UnitBase*> freeArmy() const {
        std::vector<const UnitBase*> units;
        for(const auto* unit:unitList) {
            if(unit->getOwner()!=&house || !unit->isActive() || !unit->isRespondable() || !militaryItem(unit->getItemID()) || !unit->canAttack()
               || unit->getItemID()==Unit_Saboteur || partner->unitRole(unit,{QuantBot::UnitRole::Repair})!=QuantBot::UnitRole::Free) continue;
            const bool waits=std::any_of(gatherings.begin(),gatherings.end(),[&](const Gathering& g) { return g.units.count(unit->getObjectID()); });
            const bool done=onAttack(unit) && !waits && game.getGameCycleCount()-sent.at(unit->getObjectID())>=MILLI2CYCLES(10000)
                && !unit->isMoving() && !(unit->getTarget() && unit->isInWeaponRange(unit->getTarget()));
            if(done || !partner->humanControls(unit)) units.push_back(unit);
        }
        return units;
    }
    void send(const std::vector<const UnitBase*>& units, Coord at) {
        for(const auto* unit:units) {
            Command(issuerID(),CMD_UNIT_ATTACKMOVE,unit->getObjectID(),Uint32(at.x),Uint32(at.y),0u).executeCommand();
            partner->onHumanUnitOrder(unit->getObjectID());
            sent[unit->getObjectID()]=game.getGameCycleCount();
        }
    }
    // The units of an attack meet up first. Quads are twice as fast as tanks, they'd arrive alone and die alone.
    struct Gathering { Coord target, at; std::set<Uint32> units; Uint32 until; };
    std::vector<Gathering> gatherings;
    // The closest spot to the target on the way there that's out of the enemy's reach. That may be where they are now.
    Coord meetingPoint(const std::vector<const UnitBase*>& units, Coord target) const {
        Coord from(0,0); for(const auto* unit:units) from+=unit->getLocation();
        from=Coord(from.x/int(units.size()),from.y/int(units.size()));
        const int steps=blockDistance(from,target).lround();
        for(int i=8;i<=steps;++i) {
            const Coord at=target+Coord((from.x-target.x)*i/steps,(from.y-target.y)*i/steps);
            if(currentGameMap->tileExists(at) && !currentGameMap->getTile(at)->isMountain() && !currentGameMap->getTile(at)->hasAStructure()
               && defenders(at,13,13)==0) return at;
        }
        return Coord::Invalid();
    }
    // The attack starts when nearly all of them are there, or a game minute after a third has arrived.
    void manageAttacks() {
        const Uint32 now=game.getGameCycleCount();
        if(!fighter) gatherings.clear();
        if(!fighter || now%25!=0) return;
        for(auto g=gatherings.begin();g!=gatherings.end();) {
            std::vector<const UnitBase*> group; int here=0;
            for(const auto* unit:unitList) if(g->units.count(unit->getObjectID()) && unit->isActive() && onAttack(unit)) {
                group.push_back(unit);
                if(blockDistance(unit->getLocation(),g->at)<=7) here+=strength(unit);
            }
            const int all=strength(group);
            if(here*3>=all) g->until=std::min(g->until,now+Uint32(MILLI2CYCLES(60000)));
            if(here*10>=all*9 || now>=g->until) { send(group,g->target); g=gatherings.erase(g); continue; }
            for(const auto* unit:group) { partner->onHumanUnitOrder(unit->getObjectID()); sent[unit->getObjectID()]=now; }
            ++g;
        }
        // Once the army is clearly stronger than everything the enemy has left, nobody waits for orders anymore.
        std::vector<const UnitBase*> army;
        for(const auto* unit:unitList) if(unit->getOwner()==&house && unit->isActive() && militaryItem(unit->getItemID())) army.push_back(unit);
        if(sent.empty() || strength(army)*2<defenders(Coord(0,0),1000,1000)*3) return;
        for(const auto* unit:freeArmy()) {
            Command(issuerID(),CMD_UNIT_SETMODE,unit->getObjectID(),Uint32(HUNT)).executeCommand();
            partner->onHumanUnitOrder(unit->getObjectID()); sent[unit->getObjectID()]=now;
        }
    }
    int strength(const std::vector<const UnitBase*>& units) const {
        int sum=0; for(const auto* unit:units) sum+=strength(unit);
        return sum;
    }
    Json row(const ObjectBase* object) const {
        Json r=Json::object(); r["id"]=object->getObjectID(); r["item"]=object->getItemID();
        r["name"]=getItemNameByID(object->getItemID()); r["at"]=point(object->getLocation());
        r["hp"]=object->getHealth().lround(); r["max_hp"]=object->getMaxHealth();
        if(const auto* structure=dynamic_cast<const StructureBase*>(object)) r["repairing"]=structure->isRepairing();
        return r;
    }
    void alert(const char* event, Uint32 id=0, int item=0) {
        Json a=Json::object(); a["event"]=event; a["id"]=id; a["item"]=item;
        a["cycle"]=game.getGameCycleCount(); alerts.push(std::move(a));
    }
    Uint32 nearestRefinery(Coord p, int* distance=nullptr) const {
        Uint32 id=NONE_ID; int best=INT_MAX;
        for(const auto* s:structureList) if(s->getOwner()==&house && RefineryPlacement::refinery(s->getItemID())) {
            int d=blockDistance(p,s->getLocation()).lround(); if(d<best) { best=d; id=s->getObjectID(); }
        }
        if(distance) *distance=best==INT_MAX ? -1 : best; return id;
    }
    double ledger(const std::string& key) const {
        const auto h=AITelemetry::log().economy.find(house.getHouseID());
        if(h==AITelemetry::log().economy.end()) return 0;
        const auto v=h->second.find(key);
        return v==h->second.end() ? 0 : double(v->second)/4294967296.0;
    }
    void beginMetrics() {
        metricCycle=game.getGameCycleCount(); metricSpice=house.getHarvestedSpice().toDouble();
        metricTax=house.getCityTaxReceipts().toDouble(); metricSales=house.getSaleCredits(); metricMilitaryPaid=militaryPaid;
        for(const char* key:{"spent_total","storage_lost","city_net_applied","refunded"}) metricLedger[key]=ledger(key);
        for(int item=Unit_FirstID;item<=Unit_LastID;++item) {
            metricBuilt[item]=house.getNumBuiltItems(item); metricLost[item]=house.getNumLostItems(item);
        }
        metricRewards=visibleRewards;
        const auto& fleet=DuneCityAudit::fleet.houses[house.getHouseID()];
        metricTrips=fleet.trips; metricTripCycles=fleet.tripCycles;
    }
    // Why this item cannot be planned there, for the model to act on; null when it can.
    static const char* plotProblem(PlacementReservation::Verdict verdict, bool turretBan) {
        switch(verdict) {
            case PlacementReservation::Verdict::Blocked: return "invalid site: a building, the terrain or the map edge is in the way, "
                "or a Refinery there would have no free sand beside it";
            case PlacementReservation::Verdict::Overlap: return "invalid site: it overlaps one of your plans";
            case PlacementReservation::Verdict::OutOfRange: return "invalid site: too far from your buildings and plans";
            case PlacementReservation::Verdict::Valid: break;
        }
        return turretBan ? "invalid site: in range of an enemy Rocket Turret (your own Rocket Turret may stand in range of one)" : nullptr;
    }
    const char* siteProblem(const ConstructionYard* yard, Uint32 item, Coord p) const {
        if(!yard || !yard->mayReserveItem(item)) return "this yard cannot build that item now: see its options";
        return plotProblem(yard->checkReservationPlot(item,p.x,p.y), partner && partner->rocketTurretRangeBans(p,getStructureSize(item),item));
    }
    bool plotSite(const ConstructionYard* yard, Uint32 item, Coord p) const { return !siteProblem(yard,item,p); }
    // House::placeStructure refuses an AI house's Refinery without a city side while the city
    // simulation runs, and a planned one then waits finished at its yard for good. Real-time seats
    // plan by the same rule, ignoring units as a planner does; replacing is a plan being moved.
    bool cityFrontage(Uint32 item, Coord p, Coord replacing=Coord::Invalid()) const {
        return realtime<=0 || house.refineryKeepsCityFrontage(int(item),p.x,p.y,true,replacing);
    }
    static constexpr const char* noCitySide="a Refinery there would have no city side: the game places one only where "
        "a tile beside it, off its own and your planned Refineries' sand sides, is road or open rock";
    bool site(const ConstructionYard* yard, Uint32 item, Coord p) const {
        return plotSite(yard,item,p) && cityFrontage(item,p);
    }
    // informed-v2: Refinery sites face spice. Legal sites near spice are ranked the way QuantBot's
    // placement ranks its own refineries: -2 per tile to the nearest spice, +6 per spice tile touched,
    // -1 per tile from this yard. Other items and spice-less maps keep the nearest legal sites.
    mutable std::vector<int> spiceField;
    mutable Uint32 spiceFieldCycle=UINT32_MAX;
    const std::vector<int>& spiceDistances() const {
        const Uint32 cycle=game.getGameCycleCount();
        if(spiceFieldCycle==cycle) return spiceField;
        const int width=currentGameMap->getSizeX(), height=currentGameMap->getSizeY();
        spiceField.assign(size_t(width)*size_t(height),INT_MAX);
        std::vector<Coord> open;
        for(int y=0;y<height;++y) for(int x=0;x<width;++x) if(currentGameMap->getTile(x,y)->hasSpice()) {
            spiceField[size_t(y)*width+x]=0; open.push_back(Coord(x,y));
        }
        for(size_t next=0;next<open.size();++next) {  // breadth-first: Chebyshev tiles to the nearest spice
            const Coord c=open[next]; const int d=spiceField[size_t(c.y)*width+c.x]+1;
            for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
                const int x=c.x+dx, y=c.y+dy;
                if(x<0 || y<0 || x>=width || y>=height || spiceField[size_t(y)*width+x]<=d) continue;
                spiceField[size_t(y)*width+x]=d; open.push_back(Coord(x,y));
            }
        }
        spiceFieldCycle=cycle; return spiceField;
    }
    // QuantBot's city separation (CityPlacementPolicy::cityPlacementTier and pollutionSeparationScore):
    // a Residential or Commercial building more than kPollutionRadius tiles from every own polluter, and
    // a polluter that far from every own Residential or Commercial building. Planned plots count as
    // built. Real-time seats only, while the city simulation runs.
    const DuneCity::CitySimulation* citySim() const {
        const DuneCity::CitySimulation* sim=realtime>0 && game.isCitySimEnabled() ? game.getCitySimulation() : nullptr;
        return sim && sim->isInitialized() ? sim : nullptr;
    }
    struct Lot { Coord at, size; };
    std::vector<Lot> cityLots(bool polluters) const {
        const auto wanted=[polluters](int item) {
            if(polluters) return DuneCity::getPollutionEmission(item,DuneCity::getStructureMaxLevel(item))>0;
            const auto role=DuneCity::getStructureCityRole(item);
            return role==DuneCity::CityRole::Residential || role==DuneCity::CityRole::Commercial;
        };
        std::vector<Lot> lots;
        for(const auto* s:structureList) if(s->getOwner()==&house) {
            if(wanted(s->getItemID())) lots.push_back({s->getLocation(),getStructureSize(s->getItemID())});
            if(const auto* yard=dynamic_cast<const ConstructionYard*>(s))
                for(const auto& q:yard->getProductionQueue())
                    if(q.reservationID && wanted(q.itemID)) lots.push_back({Coord(q.plotX,q.plotY),getStructureSize(q.itemID)});
        }
        return lots;
    }
    static bool nearLot(const std::vector<Lot>& lots, Coord p, Coord size) {
        return std::any_of(lots.begin(),lots.end(),[&](const Lot& lot) {
            return CityPlacementPolicy::footprintDistance(p.x,p.y,size.x,size.y,lot.at.x,lot.at.y,lot.size.x,lot.size.y)
                <=DuneCity::kPollutionRadius; });
    }
    template<class Legal> Json refinerySites(Coord base, Uint32 item, Legal&& legal) const {
        constexpr int reach=32, nearSpice=16;
        const std::vector<int>& field=spiceDistances();
        const int width=currentGameMap->getSizeX(), height=currentGameMap->getSizeY();
        const Coord size=getStructureSize(item);
        struct Candidate { int score; Coord at; };
        std::vector<Candidate> candidates;
        for(int y=std::max(0,base.y-reach);y<=std::min(height-size.y,base.y+reach);++y)
            for(int x=std::max(0,base.x-reach);x<=std::min(width-size.x,base.x+reach);++x) {
                int spice=INT_MAX;
                for(int ty=y;ty<y+size.y;++ty) for(int tx=x;tx<x+size.x;++tx) spice=std::min(spice,field[size_t(ty)*width+tx]);
                if(spice>nearSpice || !legal(Coord(x,y))) continue;
                int touching=0;
                for(int ty=y-1;ty<=y+size.y;++ty) for(int tx=x-1;tx<=x+size.x;++tx)
                    if((ty<y || ty>=y+size.y || tx<x || tx>=x+size.x) && currentGameMap->tileExists(tx,ty)
                       && currentGameMap->getTile(tx,ty)->hasSpice()) ++touching;
                candidates.push_back({6*touching-2*spice-int(blockDistance(base,Coord(x,y)).lround()),Coord(x,y)});
            }
        std::stable_sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){ return a.score>b.score; });
        // A real-time seat keeps QuantBot's city separation: sites by its own Residential and Commercial
        // buildings follow every other site.
        if(citySim()) {
            const std::vector<Lot> homes=cityLots(false);
            std::stable_partition(candidates.begin(),candidates.end(),[&](const Candidate& c) { return !nearLot(homes,c.at,size); });
        }
        Json out=Json::array(); std::vector<Coord> taken;
        for(const auto& candidate:candidates) {
            const Coord p=candidate.at;
            if(std::any_of(taken.begin(),taken.end(),[&](const Coord& t){
                   return p.x<t.x+size.x && t.x<p.x+size.x && p.y<t.y+size.y && t.y<p.y+size.y; })) continue;
            taken.push_back(p); out.push(point(p));
            if(taken.size()==6) break;
        }
        return out;
    }
    // A bounded set of real legal sites, not a fabricated rectangular build area; a proposed
    // order may name any other site and is always revalidated at execution time. Informed-v2 and
    // real-time seats (a player's game and its harness stand-in) get Refinery sites ranked by spice.
    // A real-time seat plans several buildings in one turn, so its sites do not overlap, and it keeps
    // QuantBot's city separation: Residential and Commercial sites pass over ground polluted enough to
    // slow their growth or near an own polluter, and polluter sites pass over ground near an own
    // Residential or Commercial building, while other sites lie within cityReach rings; the sites
    // passed over fill the list after that.
    Json sites(const ConstructionYard* yard, Uint32 item) const {
        if((informedRevision>1 || realtime>0) && RefineryPlacement::refinery(item)) {
            Json ranked=refinerySites(yard->getLocation(),item,[&](Coord p){ return site(yard,item,p); });
            if(!ranked.items().empty()) return ranked;
        }
        Json out=Json::array(); const Coord size=getStructureSize(item);
        const Coord base=yard->getLocation();
        const bool distinct=realtime>0;
        const auto role=DuneCity::getStructureCityRole(item);
        const bool sensitive=role==DuneCity::CityRole::Residential || role==DuneCity::CityRole::Commercial;
        const bool polluter=DuneCity::getPollutionEmission(item,DuneCity::getStructureMaxLevel(item))>0;
        const DuneCity::CitySimulation* sim=sensitive || polluter ? citySim() : nullptr;
        const std::vector<Lot> apart=sim ? cityLots(sensitive) : std::vector<Lot>();
        constexpr int cityReach=16;
        std::vector<Coord> taken, crowded;
        const auto overlaps=[&](Coord p) { return std::any_of(taken.begin(),taken.end(),[&](const Coord& t) {
            return p.x<t.x+size.x && t.x<p.x+size.x && p.y<t.y+size.y && t.y<p.y+size.y; }); };
        for(int radius=0;radius<std::max(currentGameMap->getSizeX(),currentGameMap->getSizeY());++radius) {
            if(sim && radius>cityReach && !crowded.empty()) break;
            for(int dy=-radius;dy<=radius;++dy) for(int edge=0;edge<(std::abs(dy)==radius ? 2*radius+1 : 2);++edge) {
                int dx=std::abs(dy)==radius ? edge-radius : edge==0 ? -radius : radius;
                Coord p(base.x+dx,base.y+dy);
                if(p.x<0 || p.y<0 || p.x>currentGameMap->getSizeX()-size.x || p.y>currentGameMap->getSizeY()-size.y) continue;
                if((distinct && overlaps(p)) || !site(yard,item,p)) continue;
                if(sim && (nearLot(apart,p,size) || (sensitive
                        && sim->getPollutionDensityMap().worldGet(p.x,p.y)>=DuneCity::kPollutionGrowthThreshold))) {
                    if(crowded.size()<6) crowded.push_back(p);
                    continue;
                }
                out.push(point(p));
                if(distinct) taken.push_back(p);
                if(out.items().size()==6) return out;
            }
        }
        for(const Coord& p:crowded) {
            if(overlaps(p)) continue;
            out.push(point(p)); taken.push_back(p);
            if(out.items().size()==6) break;
        }
        return out;
    }
    static Coord coordinate(const Json& value) {
        const auto& xy=value.items();
        if(xy.size()!=2) throw std::runtime_error("at needs x,y");
        return Coord(xy[0].integer(),xy[1].integer());
    }
    // A Construction Yard footprint an MCV can deploy on. MCV::canDeploy(x,y) exempts the MCV's own
    // tile from the blocking check, so a mountain or building there is refused here.
    bool deploySite(const MCV* mcv, Coord at) const {
        if(!currentGameMap->tileExists(at.x,at.y) || !mcv->canDeploy(at.x,at.y)) return false;
        const auto* tile=currentGameMap->getTile(at.x,at.y);
        return tile->isExploredByHouse(house.getHouseID()) && !tile->isMountain() && !tile->hasAStructure();
    }
    // Advisory only. Treat the MCV's future yard as another reserved footprint and
    // bypass just the unlock check. The real order still goes through site() at execution.
    Json futureSites(Coord base, int techHouse, const ConstructionYard* yard=nullptr) const {
        Json rows=Json::array();
        auto plots=ConstructionYard::reservedFootprints(&house);
        if(!yard) plots.push_back(ConstructionYard::plannedPlot(Structure_ConstructionYard,base.x,base.y));
        for(const auto item:{Structure_WindTrap,Structure_Refinery,Structure_LightFactory,Structure_Radar,
                             Structure_Barracks,Structure_HeavyFactory,Structure_RepairYard}) {
            const auto& data=game.objectData.data[item][techHouse];
            if(!data.enabled || data.techLevel<0 || data.techLevel>house.getTechLevel()
               || data.builder!=Structure_ConstructionYard || (yard && yard->mayReserveItem(item))) continue;
            const Coord size=getStructureSize(item);
            const bool fog=game.getGameInitSettings().getGameOptions().fogOfWar;
            const auto legal=[&](Coord p) {
                if(fog) for(int y=p.y;y<p.y+size.y;++y) for(int x=p.x;x<p.x+size.x;++x) {
                    const auto* tile=currentGameMap->getTile(x,y);
                    if(!tile->isExploredByHouse(house.getHouseID()) || tile->isFoggedByHouse(house.getHouseID())) return false;
                }
                return PlacementReservation::validate(ConstructionYard::plannedPlot(item,p.x,p.y),
                    ConstructionYard::plotTilesUsable(item,p.x,p.y),
                    [&](int x,int y){ return currentGameMap->isWithinBuildRange(x,y,&house); },plots,BUILDRANGE)
                    ==PlacementReservation::Verdict::Valid && cityFrontage(item,p)
                    && (!partner || !partner->rocketTurretRangeBans(p,size,item));
            };
            Json row=Json::object(), choices=Json::array(), needs=Json::array();
            if(item==Structure_Refinery && !fog) choices=refinerySites(base,item,legal);
            if(choices.items().empty())
                for(const auto p:siteSearch(base,size,7,6,legal)) choices.push(point(p));
            if(choices.items().empty()) continue;
            for(size_t i=0;i<data.prerequisiteStructuresSet.size();++i)
                if(data.prerequisiteStructuresSet[i]) needs.push(int(i));
            row["item"]=int(item); row["name"]=getItemNameByID(item); row["size"]=point(size);
            row["cost"]=int(data.price); row["prerequisites"]=std::move(needs);
            row["upgrade_level"]=int(data.upgradeLevel); row["sites"]=std::move(choices);
            rows.push(std::move(row));
        }
        return rows;
    }
    // get_sites: legal sites in square rings around a point, none overlapping an earlier one.
    template<class Legal> std::vector<Coord> siteSearch(Coord near, Coord size, int radius, size_t limit, Legal&& legal) const {
        std::vector<Coord> found;
        const int width=currentGameMap->getSizeX(), height=currentGameMap->getSizeY();
        for(int ring=0;ring<=radius && found.size()<limit;++ring)
            for(int dy=-ring;dy<=ring && found.size()<limit;++dy)
                for(int edge=0;edge<(std::abs(dy)==ring ? 2*ring+1 : 2) && found.size()<limit;++edge) {
                    const int dx=std::abs(dy)==ring ? edge-ring : edge==0 ? -ring : ring;
                    const Coord p(near.x+dx,near.y+dy);
                    if(p.x<0 || p.y<0 || p.x>width-size.x || p.y>height-size.y) continue;
                    if(std::any_of(found.begin(),found.end(),[&](const Coord& t) {
                           return p.x<t.x+size.x && t.x<p.x+size.x && p.y<t.y+size.y && t.y<p.y+size.y; })) continue;
                    if(legal(p)) found.push_back(p);
                }
        return found;
    }
    // get_tiles: one character per tile, as the seat's house may see it.
    char tileGlyph(const Tile* tile) const {
        if(!tile->isExploredByHouse(house.getHouseID())) return '?';
        if(const ObjectBase* object=tile->getGroundObject(); object && object->getOwner()
           && (object->getOwner()==&house || visible(object))) {
            const bool own=object->getOwner()==&house, ally=!own && object->getOwner()->getTeamID()==house.getTeamID();
            if(object->isAStructure()) return own ? 'B' : ally ? 'A' : 'X';
            if(own) return isHarvesterLikeObject(object) ? 'h' : object->getItemID()==Unit_MCV ? 'm' : 'u';
            return ally ? 'a' : 'e';
        }
        if(tile->isMountain()) return 'M';
        if(tile->isConcrete()) return 'C';
        if(tile->isRock()) return 'R';
        if(tile->isSpiceBloom()) return '*';
        if(tile->isThickSpice()) return '$';
        if(tile->isSpice()) return 's';
        if(tile->isDunes()) return 'd';
        return '.';
    }
    void deployReport(Uint32 id, Coord at, const char* result) {
        Json row=Json::object(); row["event"]="mcv_deploy"; row["id"]=id; row["item"]=int(Unit_MCV);
        row["name"]=getItemNameByID(Unit_MCV); row["cycle"]=game.getGameCycleCount(); row["at"]=point(at);
        row["price"]=game.objectData.data[Unit_MCV][house.getHouseID()].price; row["military"]=militaryItem(Unit_MCV);
        row["structure"]=false; row["harvester"]=false; row["result"]=result;
        reportEvents.push(std::move(row));
        if(std::strcmp(result,"deployed")!=0) alert("deploy_failed",id,Unit_MCV);
    }
    // An MCV the agent sent to a site deploys once it stands there; any other ending is reported.
    void settlePendingDeploys(Uint32 cycle) {
        for(auto it=pendingDeploys.begin();it!=pendingDeploys.end();) {
            const Uint32 id=it->first; auto& pending=it->second;
            auto* mcv=dynamic_cast<MCV*>(game.getObjectManager().getObject(id));
            const char* result=nullptr;
            if(!mcv || mcv->getOwner()!=&house) result="mcv_gone";
            else if(!mcv->isActive()) {} // Carried: wait for the drop.
            else if(mcv->getLocation()==pending.at && !mcv->isMoving()) {
                const int before=house.getNumItems(Structure_ConstructionYard);
                if(mcv->canDeploy()) command(CMD_MCV_DEPLOY,id);
                // A unit passing over the footprint gets ten seconds to clear it.
                if(house.getNumItems(Structure_ConstructionYard)==before+1) result="deployed";
                else if(!pending.arrived) pending.arrived=cycle;
                else if(cycle-pending.arrived>MILLI2CYCLES(10000)) result="site_blocked";
            } else if(!mcv->isMoving() && mcv->getDestination()!=pending.at) result="stopped_short";
            if(!result && cycle-pending.since>MILLI2CYCLES(180000)) result="timed_out";
            if(!result) { ++it; continue; }
            deployReport(id,pending.at,result);
            it=pendingDeploys.erase(it);
        }
    }
    Json readiness() const {
        Json r=Json::object();
        r["current_military_value"]=partner->militaryUnitValue();
        r["next_check_seconds"]=std::max(0,int(partner->attackTimer))*GAMESPEED_DEFAULT/1000.0;
        r["last_check_cycle"]=commanderReceipt.observed ? Json(commanderReceipt.cycle) : Json();
        r["last_check_age_seconds"]=commanderReceipt.observed ? Json((game.getGameCycleCount()-commanderReceipt.cycle)*GAMESPEED_DEFAULT/1000.0) : Json();
        const bool fog=game.getGameInitSettings().getGameOptions().fogOfWar;
        r["required_military_value"]=!fog && commanderReceipt.required>=0 ? Json(commanderReceipt.required) : Json();
        r["threshold_cycle"]=!fog && commanderReceipt.required>=0 ? Json(commanderReceipt.thresholdCycle) : Json();
        r["last_hold_reason"]=!commanderReceipt.observed ? "not_checked"
            : fog && commanderReceipt.reason!="repair_prerequisite" && commanderReceipt.reason!="launched"
            ? "visibility_filtered" : commanderReceipt.reason;
        r["threshold_scope"]=fog ? "enemy_derived_gate_withheld" : "last_actual_controller_check";
        r["deployable_value"]=partner->lastSurveyCycle==std::numeric_limits<Uint32>::max()
            ? Json() : Json(double(partner->lastSurvey.deployableValue));
        r["deployable_observed_cycle"]=partner->lastSurveyCycle==std::numeric_limits<Uint32>::max()
            ? Json() : Json(partner->lastSurveyCycle);
        if(informedRevision>1 && !fog) {
            // Snapshot only. The actual launch checks its objective, reservations and safety
            // on the partner's next pass. Do not count aircraft or troops already on a mission.
            int count=0, value=0;
            using Role=QuantBot::UnitRole;
            for(const auto* unit:unitList) {
                if(unit->getOwner()!=&house || !unit->isActive() || !unit->isRespondable()
                   || !unit->isAGroundUnit() || !unit->canAttack() || unit->getHealth()<=0
                   || !militaryItem(unit->getItemID()) || unit->getItemID()==Unit_Saboteur
                   || unit->getAttackMode()==HUNT) continue;
                const auto id=unit->getObjectID();
                if(partner->unitRole(unit,{Role::Human,Role::Repair,Role::LiveDefence,Role::Escort})!=Role::Free
                   || partner->huntPartyOf(id) || partner->splitOf(id) || partner->musterOf(id)
                   || partner->duelOpeningRaider(unit)) continue;
                ++count;
                const int price=game.objectData.data[unit->getItemID()][unit->getProductionHouseID()].price;
                value+=std::max(100,price);
            }
            r["ground_candidates"]=count;
            r["ground_candidate_value"]=value;
            const bool exhausted=partner->exhaustedArmyEconomy();
            r["ground_min_units"]=exhausted ? 1 : partner->minWaveUnits();
            r["ground_min_value"]=exhausted || partner->mcvRushFirstWaveActive() ? 0
                : int(partner->rushFirstWaveReadiness(partner->minWaveValue()));
        }
        if(informedRevision>1) r["waves_launched"]=commanderReceipt.launches;
        return r;
    }
    Json productionLanes() const {
        struct Lane { int count=0,busy=0,idle=0,capped=0; double outstanding=0; };
        std::array<Lane,3> lanes{};
        for(const auto* structure:structureList) {
            if(structure->getOwner()!=&house) continue;
            const int item=structure->getItemID();
            const int lane=item==Structure_HeavyFactory ? 0 : item==Structure_LightFactory ? 1 : item==Structure_HighTechFactory ? 2 : -1;
            if(lane<0) continue;
            const auto* builder=static_cast<const BuilderBase*>(structure);
            auto& data=lanes[lane]; ++data.count;
            const bool busy=builder->getProductionQueueSize()>0 || builder->isUpgrading();
            if(busy) ++data.busy; else ++data.idle;
            int position=0;
            for(const auto& order:builder->getProductionQueue()) {
                data.outstanding+=std::max(0.0,order.price-(position++==0 ? builder->getProductionProgress().toDouble() : 0.0));
                if(builder->isUnitLimitReached(order.itemID)) ++data.capped;
            }
        }
        Json result=Json::object();
        constexpr const char* names[]={"heavy","light","air"};
        const double seconds=game.getGameCycleCount()*GAMESPEED_DEFAULT/1000.0;
        const int taxPerSecond=seconds>0 ? int(house.getCityTaxReceipts().toDouble()/seconds) : 0;
        for(size_t i=0;i<lanes.size();++i) {
            const auto& lane=lanes[i]; Json row=Json::object();
            row["producers"]=lane.count; row["busy"]=lane.busy; row["idle"]=lane.idle;
            row["queued_outstanding_credits"]=lane.outstanding;
            row["fundable_backlog_credits"]=std::min(lane.outstanding,double(house.getCredits()));
            row["unit_cap_blocked"]=lane.capped;
            row["bottleneck"]=lane.capped ? "unit_cap" : lane.outstanding>0 && house.getCredits()<=0 ? "cash"
                : lane.count==0 ? "no_producer" : lane.idle>0 ? "empty_queue" : "busy_capacity";
            if(i==0) {
                row["policy_factory_target"]=QuantBotBuildPolicy::desiredHeavyFactories(game.isCitySimEnabled(),taxPerSecond,
                    house.getCredits(),lane.count,lane.busy,partner->recentFactoryLossCount());
                row["target_basis"]="QuantBot policy, observed mean tax income; advisory, not an engine requirement";
            }
            result[names[i]]=std::move(row);
        }
        return result;
    }
    Json unitStats() const {
        Json result=Json::object(); result["since_cycle"]=metricCycle;
        result["combat_scope"]="own credited hits on targets visible at the hit; unit kills only";
        result["loss_counter_scope"]="own House lost counters; includes departing delivery Carryalls, not combat-only deaths or paid losses";
        Json types=Json::object();
        for(int item=Unit_FirstID;item<=Unit_LastID;++item) {
            const int built=house.getNumBuiltItems(item)-builtBaseline.at(item);
            const int lost=house.getNumLostItems(item)-initialLosses.at(item);
            auto found=visibleRewards.find(item); const CombatReward::Totals empty{};
            const auto& total=found==visibleRewards.end() ? empty : found->second;
            if(!built && !lost && !total.hits && !house.getNumItems(item)) continue;
            auto previous=metricRewards.find(item);
            const auto& before=previous==metricRewards.end() ? empty : previous->second;
            Json row=Json::object(), recent=Json::object();
            row["built"]=built; row["lost"]=lost; row["price"]=game.objectData.data[item][house.getHouseID()].price;
            row["name"]=getItemNameByID(item);
            row["damage_value"]=total.damageMilli/1000.0; row["kills"]=double(total.kills); row["hits"]=double(total.hits);
            recent["built"]=house.getNumBuiltItems(item)-metricBuilt.at(item);
            recent["lost"]=house.getNumLostItems(item)-metricLost.at(item);
            recent["damage_value"]=(total.damageMilli-before.damageMilli)/1000.0;
            recent["kills"]=double(total.kills-before.kills); recent["hits"]=double(total.hits-before.hits);
            row["recent"]=std::move(recent); types[std::to_string(item)]=std::move(row);
        }
        result["types"]=std::move(types); return result;
    }
    // informed-v2: each combat type's record since the seat started, as armyRecord totals it: built,
    // alive and lost with their value, and what its credited hits on visible targets destroyed.
    Json unitResults() const {
        Json types=Json::object();
        for(int item=Unit_FirstID;item<=Unit_LastID;++item) {
            if(!militaryItem(item)) continue;
            const int built=house.getNumBuiltItems(item)-builtBaseline.at(item);
            const int lost=house.getNumLostItems(item)-initialLosses.at(item), alive=house.getNumItems(item);
            const auto reward=visibleRewards.find(item);
            if(!built && !lost && !alive && reward==visibleRewards.end()) continue;
            const auto killed=visibleKilledValue.find(item); const auto buildings=visibleBuildingKills.find(item);
            const int price=game.objectData.data[item][house.getHouseID()].price;
            Json row=Json::object(); row["name"]=getItemNameByID(item); row["price"]=price;
            row["built"]=built; row["alive"]=alive; row["alive_value"]=alive*price;
            row["lost"]=lost; row["lost_value"]=lost*price;
            row["kills"]=reward==visibleRewards.end() ? 0.0 : double(reward->second.kills);
            row["buildings_killed"]=buildings==visibleBuildingKills.end() ? 0 : buildings->second;
            row["killed_value"]=killed==visibleKilledValue.end() ? 0.0 : killed->second;
            row["damage_value"]=reward==visibleRewards.end() ? 0.0 : reward->second.damageMilli/1000.0;
            types[std::to_string(item)]=std::move(row);
        }
        return types;
    }
    // informed-v2: QuantBot's unit mix, the share of army value its own production would give each
    // type now, learned from this house's combat results. A builder seat never runs QuantBot's build
    // pass, so the mix is planned here from the same inputs; planUnitMix only reads the house and
    // records the mix.
    Json unitMix() const {
        if(agentBuild) {
            QuantBot::BuildPass pass(partner->militaryUnitValue());
            pass.techSavings=partner->simpleTechPolicyActive();
            pass.citySimEnabled=game.isCitySimEnabled(); pass.powerRules=house.isPowerRequired();
            partner->planUnitMix(pass);
        }
        const auto& snapshot=partner->getAllocationSnapshot();
        Json mix=Json::object(); mix["ready"]=snapshot.ready;
        if(!snapshot.ready) return mix;
        mix["learning"]=snapshot.learning; mix["military_value"]=snapshot.militaryValue;
        mix["anti_air_floor_bps"]=snapshot.antiAirFloorBps;
        Json slots=Json::array();
        for(const auto& slot:snapshot.slots) {
            const int item=int(slot.itemID), price=game.objectData.data[item][house.getHouseID()].price;
            Json row=Json::object(); row["item"]=item; row["name"]=getItemNameByID(item);
            row["available"]=slot.allocated; row["target_bps"]=slot.targetBps; row["score"]=double(slot.score);
            row["reward_value"]=house.getCombatReward(item).total()/1000.0;
            row["lost_value"]=house.getNumLostItems(item)*price;
            slots.push(std::move(row));
        }
        mix["slots"]=std::move(slots); return mix;
    }
    // informed-v2: the army value QuantBot's build pass plans against now. It is military_budget unless
    // QuantBot is Brutal with an explicit unit-count override; then it rolls above the army it has.
    int planningBudget() const {
        int largest=0;
        if(partner->overridesMilitaryValueCap())
            for(int item=Unit_FirstID;item<=Unit_LastID;++item)
                if(militaryItem(item) && game.objectData.data[item][house.getHouseID()].enabled)
                    largest=std::max(largest,game.objectData.data[item][house.getHouseID()].price);
        return partner->planningMilitaryBudget(partner->militaryUnitValue(),house.getCredits(),largest);
    }
    Json transportState() const {
        int owned=0, busy=0, vehicles=0, harvestersWaiting=0, othersWaiting=0;
        for(const auto* unit:unitList) {
            if(unit->getOwner()!=&house || unit->getHealth()<=0) continue;
            if(isCarryallUnit(unit->getItemID())) {
                // Match GroundUnit::findFreeCarrier. Delivery flights leave after dropping cargo.
                const auto* carrier=static_cast<const Carryall*>(unit);
                if(!carrier->isActive() || !currentGameMap->tileExists(carrier->getLocation())
                   || carrier->isDropOfferer() || !carrier->isOwnedCarrier()) continue;
                ++owned;
                if(carrier->isBooked()) ++busy;
                continue;
            }
            if(!unit->isAGroundUnit() || unit->isInfantry() || unit->getItemID()==Unit_Saboteur) continue;
            if(unit->canAttack() && unit->getItemID()!=Unit_Sandworm) ++vehicles;
            const auto* ground=static_cast<const GroundUnit*>(unit);
            if(unit->isActive() && (unit->getAttackMode()==CARRYALLREQUESTED || ground->isAwaitingPickup())
               && !ground->hasBookedCarrier()) {
                if(isHarvesterLikeObject(unit)) ++harvestersWaiting;
                else ++othersWaiting;
            }
        }
        const int workers=house.getNumHarvesters();
        Json result=Json::object();
        result["owned"]=owned; result["busy"]=busy;
        result["waiting_harvesters"]=harvestersWaiting; result["waiting_other"]=othersWaiting;
        result["combat_vehicles"]=vehicles;
        result["harvest_baseline"]=QuantBotBuildPolicy::carryallTarget(workers,0,0);
        result["baseline"]=QuantBotBuildPolicy::carryallTarget(workers,vehicles,house.getNumItems(Structure_RepairYard));
        return result;
    }
    Json fleetState() const {
        const auto& observation=DuneCityAudit::fleet;
        const auto& fleet=observation.houses[house.getHouseID()];
        const double dt=GAMESPEED_DEFAULT/1000.0;
        Json r=Json::object(); r["observed_seconds"]=observation.observedCycles*dt;
        r["trip_definition"]="successive positive-cargo unload starts, same harvester and owner";
        r["completed_trips"]=double(fleet.trips);
        r["trip_mean_seconds"]=fleet.trips ? Json(fleet.tripCycles*dt/fleet.trips) : Json();
        r["trip_min_seconds"]=fleet.trips ? Json(fleet.tripMin*dt) : Json();
        r["trip_max_seconds"]=fleet.trips ? Json(fleet.tripMax*dt) : Json();
        r["recent_trips"]=double(fleet.trips-metricTrips);
        r["recent_trip_mean_seconds"]=fleet.trips>metricTrips ? Json((fleet.tripCycles-metricTripCycles)*dt/(fleet.trips-metricTrips)) : Json();
        r["left_censored_trips"]=double(fleet.tripLeftCensored); r["terminated_censored_trips"]=double(fleet.tripCensored);
        int open=0, unstarted=0; double exposure=0;
        for(const auto& entry:observation.harvesters) if(entry.second.owner==house.getHouseID()) {
            if(entry.second.unloadCycle>=0) { ++open; exposure+=(game.getGameCycleCount()-entry.second.unloadCycle)*dt; }
            else ++unstarted;
        }
        r["open_trips"]=open; r["open_trip_seconds"]=exposure; r["awaiting_first_unload"]=unstarted;
        r["bay_seconds"]=fleet.bayCycles*dt; r["occupied_bay_seconds"]=fleet.occupiedCycles*dt;
        r["unloading_bay_seconds"]=fleet.unloadingCycles*dt;
        if(informedRevision>1) r["transport"]=transportState();
        return r;
    }
    // Why the game has not placed a finished plan; a unit on the site is named in row as blocked_by.
    std::string blockedReason(const ConstructionYard* yard,const ProductionQueueItem& plan,Json& row) const {
        if(plan.reservationFailed) return "native_fallback_replan";
        if(!yard->isAvailableToBuild(plan.itemID)) return "item_unavailable";
        const auto plot=ConstructionYard::plannedPlot(plan.itemID,plan.plotX,plan.plotY);
        for(const auto* unit:unitList) if(visible(unit) && unit->getHealth()>0 && !unit->isAFlyingUnit()) {
            const Coord at=unit->getLocation();
            if(PlacementReservation::overlaps(plot,{at.x,at.y,1,1})) {
                row["blocked_by"]=Json::Array{unit->getObjectID(),unit->getItemID()};
                return unit->getOwner()==&house ? "own_unit_on_site" : "visible_unit_on_site";
            }
        }
        if(realtime>0 && !house.refineryKeepsCityFrontage(int(plan.itemID),plan.plotX,plan.plotY,true))
            return "refinery_without_city_side";
        if(game.getGameInitSettings().getGameOptions().fogOfWar) return "native_obstruction_visibility_limited";
        if(!ConstructionYard::plotTilesUsable(plan.itemID,plan.plotX,plan.plotY)) return "terrain_or_structure";
        // Other plans never refuse a finished one: concrete lies under its building on purpose.
        bool inRange=false;
        for(int x=plot.x;x<plot.x+plot.w;++x) for(int y=plot.y;y<plot.y+plot.h;++y)
            inRange|=currentGameMap->isWithinBuildRange(x,y,&house);
        if(!inRange) return "build_range_lost";
        if(realtime>0 && !house.refineryKeepsCityFrontage(int(plan.itemID),plan.plotX,plan.plotY))
            return "units_on_refinery_city_side";
        return "native_placement_wait";
    }
    void observe(bool initial=false) {
        syncRole();
        if(!initial) manageAttacks();
        DuneCityAudit::observeFleet(game);
        ownedBuilding=ownedBuilding || ownBuildings()>0;
        std::set<std::pair<Uint32,Uint32>> blockedPlans;
        for(const auto& a:damageAlerts.items()) {
            // Real time never stops on alerts, so a siege would add one row per hit; keep one per building.
            if(realtime<=0 || a.at("event").text()!="base_attacked") { alerts.push(a); continue; }
            auto& rows=std::get<Json::Array>(alerts.value);
            const Uint32 id=Uint32(a.at("id").integer());
            if(const auto row=attackedRows.find(id); row!=attackedRows.end()) {
                Json& merged=rows[row->second];
                merged["count"]=merged.at("count").integer()+1; merged["last_cycle"]=a.at("cycle");
            } else {
                attackedRows.emplace(id,rows.size());
                Json first=a; first["count"]=1; first["last_cycle"]=a.at("cycle");
                rows.push_back(std::move(first));
            }
        }
        damageAlerts=Json::array();
        const Uint32 cycle=game.getGameCycleCount();
        if(!initial && !pendingDeploys.empty()) settlePendingDeploys(cycle);
        // Read-only measurement of both sides, to run.log only. Hidden observer
        // counters are never included in the scripted player's JSON input.
        if(scriptedRusher && cycle%MILLI2CYCLES(60000)==0 && lastScriptedSample!=cycle) {
            lastScriptedSample=cycle;
            if(sampleProbe) sampleProbe(game);
        }
        for(const auto* s:structureList) if(s->getOwner()==&house) {
            Uint32 id=s->getObjectID();
            auto old=seen.find(id);
            if(!initial && old==seen.end()) {
                ++placed; alert("build_finished",id,s->getItemID());
                reportEvents.push(reportObject(s,"added"));
            }
            seen[id]={s->getItemID(),cycle};
            if(const auto* b=dynamic_cast<const BuilderBase*>(s)) {
                bool now=b->getProductionQueueSize()==0 && !b->isUpgrading();
                if(!initial && idle.count(id) && !idle[id] && now) alert("builder_idle",id,b->getItemID());
                idle[id]=now;
                producerTime(id,now,cycle);
                const auto* yard=dynamic_cast<const ConstructionYard*>(b);
                // A plan that waits for another one to bring it into build range is not stuck.
                const bool held=b->mayPlaceByHand() && !(yard && yard->isAwaitingRange());
                bool stuck=held;
                for(const auto& q:b->getProductionQueue()) stuck|=q.reservationFailed;
                if(!initial && !waiting[id] && stuck) alert("placement_blocked",id,b->getCurrentProducedItem());
                waiting[id]=stuck;
                if(yard) {
                    int position=0;
                    for(const auto& plan:yard->getProductionQueue()) {
                        const bool blocked=plan.reservationFailed || (position++==0 && held);
                        if(!blocked || !plan.reservationID) continue;
                        const auto key=std::make_pair(id,plan.reservationID);
                        blockedPlans.insert(key); blockedSince.emplace(key,cycle);
                    }
                }
            }
        }
        for(const auto* u:unitList) if(u->getOwner()==&house) {
            Uint32 id=u->getObjectID();
            if(const auto* carrier=dynamic_cast<const Carryall*>(u); carrier && carrier->isDropOfferer())
                deliveryCarriers.insert(id);
            if(!initial && !seen.count(id) && isHarvesterLikeObject(u))
                reportEvents.push(reportObject(u,"added"));
            seen[id]={u->getItemID(),cycle};
            if(isHarvesterLikeObject(u)) {
                double cargo=harvesterGetAmountOfSpice(u).toDouble();
                if(harvesterCargo.count(id) && cargo<harvesterCargo[id]) refineryDeliveries[harvesterRefinery[id]]+=harvesterCargo[id]-cargo;
                Uint32 dropoff=nearestRefinery(u->getLocation());
                const auto* target=game.getObjectManager().getObject(u->target.getObjectID());
                if(target && target->getOwner()==&house && RefineryPlacement::refinery(target->getItemID())) dropoff=target->getObjectID();
                harvesterCargo[id]=cargo; harvesterRefinery[id]=dropoff;
            }
        }
        for(auto it=seen.begin();it!=seen.end();) {
            if(it->second.cycle==cycle) { ++it; continue; }
            if(!initial) {
                if(isHarvesterLikeUnit(it->second.item)) alert("harvester_lost",it->first,it->second.item);
                else if(RefineryPlacement::refinery(it->second.item)) alert("refinery_lost",it->first,it->second.item);
                else alert("object_lost",it->first,it->second.item);
            }
            auto producer=producerTimes.find(it->first);
            if(producer!=producerTimes.end() && producer->second.live) {
                producerTime(it->first,producer->second.wasIdle,cycle);
                producer->second.live=false;
            }
            idle.erase(it->first); waiting.erase(it->first); harvesterCargo.erase(it->first); harvesterRefinery.erase(it->first); it=seen.erase(it);
        }
        bool full=house.getCapacity()>0 && house.getEarnedCredits()>=house.getCapacity();
        bool shortPower=house.getProducedPower()<house.getPowerRequirement();
        if(!initial && full && !previousFull) alert("storage_full");
        if(!initial && shortPower && !previousShort) alert("power_short");
        if(!initial && previousCredits>=creditFloor && house.getCredits()<creditFloor) alert("credits_low");
        previousFull=full; previousShort=shortPower; previousCredits=house.getCredits();
        for(auto it=blockedSince.begin();it!=blockedSince.end();)
            if(!blockedPlans.count(it->first)) it=blockedSince.erase(it); else ++it;
    }
    Json economy() const {
        Json e=Json::object(); e["credits"]=house.getCredits(); e["starting"]=house.getStartingCredits().lround();
        e["stored"]=house.getEarnedCredits().lround(); e["capacity"]=house.getCapacity(); e["storage_full"]=previousFull;
        e["overflow_headroom"]=std::max(0,house.getCapacity()-house.getEarnedCredits().lround());
        e["power"]=Json::Array{house.getProducedPower(),house.getPowerRequirement()};
        e["harvesters"]=house.getNumHarvesters(); e["refineries"]=house.getNumItems(Structure_Refinery)+house.getNumItems(Structure_Doublefinery)+house.getNumItems(Structure_Worfinery);
        e["spice_delivered"]=house.getHarvestedSpice().toDouble(); e["tax_received"]=house.getCityTaxReceipts().toDouble();
        double built=0, lost=0;
        for(int item=Unit_FirstID;item<=Unit_LastID;++item) if(militaryItem(item)) {
            const int price=game.objectData.data[item][house.getHouseID()].price;
            built+=(house.getNumBuiltItems(item)-builtBaseline.at(item))*price;
            lost+=(house.getNumLostItems(item)-initialLosses.at(item))*price;
        }
        e["sale_received"]=house.getSaleCredits(); e["army_value_built"]=built; e["army_value_lost"]=lost;
        const auto& observedFleet=DuneCityAudit::fleet.houses[house.getHouseID()];
        const double harvesterSeconds=observedFleet.harvesterCycles*GAMESPEED_DEFAULT/1000.0;
        const double gameSeconds=game.getGameCycleCount()*GAMESPEED_DEFAULT/1000.0;
        e["harvester_seconds"]=harvesterSeconds;
        e["spice_per_harvester_minute"]=harvesterSeconds>0 ? Json(house.getHarvestedSpice().toDouble()*60/harvesterSeconds) : Json();
        e["mean_income_per_minute"]=gameSeconds>0
            ? Json((house.getHarvestedSpice().toDouble()+house.getCityTaxReceipts().toDouble())*60/gameSeconds) : Json();
        double elapsed=(game.getGameCycleCount()-metricCycle)*GAMESPEED_DEFAULT/60000.0;
        double spice=house.getHarvestedSpice().toDouble()-metricSpice;
        double tax=house.getCityTaxReceipts().toDouble()-metricTax;
        double other=house.getSaleCredits()-metricSales;
        Json rates=Json::object(); rates["spice"]=elapsed>0 ? spice/elapsed : 0;
        rates["city_tax"]=elapsed>0 ? tax/elapsed : 0; rates["other_sales"]=elapsed>0 ? other/elapsed : 0;
        rates["spend"]=elapsed>0 ? (ledger("spent_total")-metricLedger.at("spent_total"))/elapsed : 0;
        rates["military_spend"]=elapsed>0 ? (militaryPaid-metricMilitaryPaid)/elapsed : 0;
        e["per_minute"]=rates;
        e["spent_total"]=ledger("spent_total"); e["military_spent"]=militaryPaid;
        e["storage_lost"]=ledger("storage_lost"); e["city_net_applied"]=ledger("city_net_applied");
        if(const auto* sim=game.getCitySimulation(); sim && sim->isInitialized()) {
            const auto& c=sim->getHouseState(house.getHouseID());
            const auto& env=sim->getEnvironmentStatus(house.getHouseID());
            Json city=Json::object(); city["population"]=c.getTotalPop()*20;
            city["population_rci"]=Json::Array{c.resPop*20,c.comPop*20,c.indPop*20};
            city["tax"]=int(c.taxRate); city["police_percent"]=c.policeFundingPercent;
            city["nominal_police_cost"]=int(c.nominalPoliceCost); city["last_police_expense"]=int(c.lastPoliceExpense);
            city["unemployment_rate"]=c.unemploymentRate;
            city["land_value"]=c.avgLandValue;
            city["zones"]=Json::Array{house.getNumItems(Structure_ZoneResidential),house.getNumItems(Structure_ZoneCommercial),house.getNumItems(Structure_ZoneIndustrial)};
            city["hospitals"]=c.hospitalCount; city["churches"]=c.churchCount;
            Json civic=Json::object(); civic["stadium"]=c.hasStadium; civic["palace"]=c.hasPalace; civic["airport"]=c.hasAirport; civic["starport"]=c.hasStarport;
            city["civic"]=std::move(civic);
            Json demand=Json::object(); demand["residential"]=int(c.resValve); demand["commercial"]=int(c.comValve); demand["industrial"]=int(c.indValve);
            city["demand"]=std::move(demand); city["civic_demand_blocked_mask"]=int(c.civicDemandBlocked);
            Json envJson=Json::object(); envJson["land_value"]=env.averageLandValue; envJson["pollution"]=env.averagePollution;
            envJson["crime"]=env.averageCrime; envJson["traffic"]=env.averageTraffic; envJson["sampled"]=env.sampledStructures;
            city["environment"]=std::move(envJson);
            int roadTiles=0; Json roadSample=Json::array();
            for(int y=0;y<currentGameMap->getSizeY();++y) for(int x=0;x<currentGameMap->getSizeX();++x) {
                const Tile* tile=currentGameMap->getTile(x,y);
                if(tile->isRoad() && tile->getOwner()==house.getHouseID()) {
                    ++roadTiles;
                    if(roadSample.items().size()<8) roadSample.push(Json::Array{x,y});
                }
            }
            city["road_tiles"]=roadTiles; city["road_sample"]=std::move(roadSample);
            e["city"]=city;
        }
        return e;
    }
    // House::isAlive's building test: walls and parks alone do not keep a house in the game.
    int ownBuildings() const {
        return house.getNumStructures()-house.getNumItems(Structure_Wall)-house.getNumItems(Structure_Park);
    }
    bool lostLastBuilding() const { return lossOnLastBuilding && ownedBuilding && ownBuildings()<=0; }
    // Campaign missions can go on after the last enemy is gone (quota, mission goals), only the game knows when they end.
    bool conquestEnds() const { return !isCampaignGameType(game.gameType); }
    std::string outcome() const {
        if(seatOptions.hosted) {
            // A game seat ends with its house, a team's victory or the game itself; never a deadline.
            if(!house.isAlive()) return "lost";
            const int survivor=conquestEnds() ? survivingTeam(game) : 0;
            if(survivor<0) return "draw";
            if(survivor>0) return survivor==house.getTeamID() ? "won" : "lost";
            if(game.finished) {
                const int localTeam=pLocalHouse ? pLocalHouse->getTeamID() : 0;
                if(localTeam!=0 && localTeam==house.getTeamID()) return game.won ? "won" : "lost";
                return "ended";
            }
            return ended ? "ended" : "running";
        }
        if(versus) {
            const bool own=house.isAlive(), other=game.getHouse(opponentHouse(house.getHouseID()))->isAlive();
            if(!own && !other) return "draw";
            if(!own || !other) return "elimination";
        } else if(observer && !game.getOutcomeHouse()) {
            const int survivor=survivingTeam(game);
            if(survivor<0) return "draw";
            if(survivor>0) return survivor==house.getTeamID() ? "won" : "lost";
        }
        if(lostLastBuilding()) return "lost";
        if(game.finished) return versus ? "ended" : game.won ? "won" : "lost";
        return game.getGameCycleCount()>=endCycle ? "time_limit" : ended ? "ended" : "running";
    }
    bool hasEnded() const {
        if(seatOptions.hosted) return ended || !house.isAlive() || game.finished || (conquestEnds() && survivingTeam(game)!=0);
        if(ended || game.finished || game.getGameCycleCount()>=endCycle || lostLastBuilding()) return true;
        if(versus) return !house.isAlive() || !game.getHouse(opponentHouse(house.getHouseID()))->isAlive();
        return observer && !game.getOutcomeHouse() && survivingTeam(game)!=0;
    }
    // Campaign missions can have their own goals or a spice quota.
    std::string objective() const {
        auto goals=game.getMissionObjectives().describe(game);
        if(goals.empty()) goals=RazorMissionRules::describe(game);
        if(!goals.empty()) {
            std::string text="Win the mission by its goals: ";
            for(const auto& goal:goals) text+=goal.first+"; ";
            return text+"the game never waits for you.";
        }
        const std::string pace="; there is no time limit and the game never waits for you.";
        const int quota=(game.winFlags & WINLOSEFLAGS_QUOTA) ? house.getQuota() : 0;
        if(quota==0) return "Defeat every opposing house"+pace;
        const int stored=(game.isCitySimEnabled() ? house.getEarnedCredits() : house.getStoredCredits()).floor();
        return "Win by having "+std::to_string(quota)+" credits of harvested spice in store at once (now "+std::to_string(stored)
            +"; the credits you started with do not count)"+((game.winFlags & WINLOSEFLAGS_AI_NO_BUILDINGS) ? ", or by defeating every opposing house" : "")+pace;
    }
    std::string seatID() const {
        return versus ? gameID+"-h"+std::to_string(house.getHouseID()) : gameID;
    }
    Json seatState(const std::string& digest, bool preview=false) const {
        Json s=Json::object(); s["schema"]=1; s["game_id"]=seatID(); s["turn_id"]=turn;
        s["cycle"]=game.getGameCycleCount(); s["seconds"]=game.getGameCycleCount()*GAMESPEED_DEFAULT/1000.0;
        const std::string result=outcome();
        s["done"]=result!="running";
        s["outcome"]=versus && result=="elimination" ? (house.isAlive() ? "won" : "lost") : result;
        Json match=Json::object();
        if(seatOptions.hosted) {
            match["deadline_seconds"]=Json(); match["remaining_seconds"]=Json(); match["hosted"]=true;
            match["realtime_speed"]=GAMESPEED_DEFAULT/double(game.getGameSpeed());
            match["map"]=getBasename(game.getGameInitSettings().getFilename(),true);
            match["objective"]=objective();
            Json opponents=Json::array(), allies=Json::array();
            for(const House* other:playingHouses(game)) if(other!=&house) {
                Json row=Json::object();
                row["house"]=getHouseNameByNumber(static_cast<HOUSETYPE>(other->getHouseID()));
                row["name"]=other->getPlayerList().front()->getPlayername(); row["team"]=other->getTeamID();
                (other->getTeamID()==house.getTeamID() ? allies : opponents).push(std::move(row));
            }
            match["opponents"]=std::move(opponents); match["allies"]=std::move(allies);
        } else {
            match["deadline_seconds"]=endCycle*GAMESPEED_DEFAULT/1000.0;
            match["remaining_seconds"]=std::max(0,int(endCycle)-int(game.getGameCycleCount()))*GAMESPEED_DEFAULT/1000.0;
            match["objective"]=std::string("Win the scenario by defeating its opponents before the simulation deadline; time_limit is not a win.")
                +(lossOnLastBuilding ? " You lose as soon as your last building other than walls and parks is destroyed, even with units left." : "");
            if(lossOnLastBuilding) match["loss_on_last_building"]=true;
        }
        if(house.isConcreteFirstEnabled()) match["concrete_first"]=true;
        s["match"]=std::move(match);
        s["digest"]=digest; s["house"]=int(house.getHouseID());
        s["map"]=Json::Array{currentGameMap->getSizeX(),currentGameMap->getSizeY()};
        s["fog"]=game.getGameInitSettings().getGameOptions().fogOfWar;
        s["tech_level"]=house.getTechLevel(); s["economy"]=economy(); s["alerts"]=alerts;
        Json research=Json::object(); research["target"]=house.getTechResearchTarget(); research["remaining_cycles"]=house.getTechResearchRemaining();
        research["total_cycles"]=house.getTechResearchTotalCycles(); research["paid"]=house.getTechResearchPaid().toDouble();
        research["total_cost"]=house.getTechResearchTotalCost(); research["next_cost"]=house.getTechResearchCost(); s["research"]=research;
        Json commander=Json::object(); commander["preset"]=preset;
        commander["player_id"]=int(partner->getPlayerID());
        if(seatOptions.hosted) commander["role"]=aiRoleName(partner->getRole());
        Json ownership=Json::object();
        for(const char* group:{"construction.items","construction.placement","production.queues","research"}) ownership[group]=agentBuild ? "agent" : "quantbot";
        for(const char* group:{"economy.harvester_movement","army.control","defence"}) ownership[group]="quantbot";
        if(scriptedRusher) ownership["army.control"]="test-script";
        if(informed) ownership["army.control"]=informedRevision>1 ? "quantbot; the agent may order an army attack"
                                                                   : "quantbot; the agent may order army attack, retreat or auto";
        if(fighterPartner) {
            ownership["economy.harvester_movement"]="agent; QuantBot only pulls harvesters out of danger";
            ownership["mcv_movement"]="agent"; ownership["repair"]="agent";
        }
        commander["ownership"]=ownership; commander["build_orders"]=quantbotBuildOrders; commander["blocked_build_orders"]=blockedBuildOrders;
        if(partner) {
            commander["posture"]=int(partner->armyPosture); commander["attack_timer_cycles"]=partner->attackTimer;
            commander["rally"]=point(partner->squadRallyLocation); commander["military_value"]=partner->militaryUnitValue();
            commander["military_budget"]=partner->militaryValueLimit;
            if(informed) {
                commander["posture_name"]=ArmyPosturePolicy::postureName(partner->armyPosture);
                commander["recovery_active"]=partner->recoveryActive();
                commander["wave_members"]=int(partner->customWave.members.size());
                Json army=Json::object();
                if(informedRevision<2) {
                    army["mode"]=directive.mode; army["since_seconds"]=directive.since*GAMESPEED_DEFAULT/1000.0;
                }
                army["pending"]=directive.attackPending ? "attack" : directive.retreatHold && !directive.retreatStarted ? "retreat" : "none";
                army["last_result"]=directive.lastResult; army["attacks_ordered"]=directive.attacks;
                army["attacks_launched"]=directive.launched;
                if(informedRevision<2) army["retreats_ordered"]=directive.retreats;
                commander["army_directive"]=std::move(army);
                if(informedRevision>1) { commander["unit_mix"]=unitMix(); commander["planning_budget"]=planningBudget(); }
            }
        }
            commander["readiness"]=readiness();
        s["partner"]=commander;
        if(scriptedRusher) s["scripted_rusher"]=scriptedState();
        Json buildings=Json::array(), builders=Json::array(), enemies=Json::array(), harvesters=Json::array(), refineries=Json::array();
        Json ownArmy=Json::object(), enemyArmy=Json::object(), losses=Json::object();
        Json mcvs=Json::array(), enemyMcvs=Json::array(), enemyUnits=Json::array();
        Json ownUnits=Json::array();
        const bool showPositions=informed && !game.getGameInitSettings().getGameOptions().fogOfWar;
        double committed=0;
        auto addArmy=[&](Json& summary,const UnitBase* u,bool own) {
            const std::string key=std::to_string(u->getItemID());
            Json& type=summary[key];
            if(!type.has("count")) {
                type=Json::object(); type["count"]=0; type["value"]=0; type["name"]=getItemNameByID(u->getItemID());
                if(own) {
                    int before=lossBaseline.count(u->getItemID()) ? lossBaseline.at(u->getItemID()) : 0;
                    type["lost"]=house.getNumLostItems(u->getItemID())-before;
                }
            }
            type["count"]=type.at("count").integer()+1;
            type["value"]=type.at("value").integer()+game.objectData.data[u->getItemID()][u->getProductionHouseID()].price;
        };
        for(const auto* b:structureList) {
            if(b->getOwner()!=&house) {
                if(b->getOwner() && b->getOwner()->getTeamID()!=house.getTeamID() && visible(b)) {
                    Json enemy=row(b);
                    if(informed) enemy["house"]=getHouseNameByNumber(static_cast<HOUSETYPE>(b->getOwner()->getHouseID()));
                    if(fighter) enemy["defenders"]=defenders(b->getLocation());
                    enemies.push(std::move(enemy));
                }
                continue;
            }
            buildings.push(row(b));
            if(RefineryPlacement::refinery(b->getItemID())) {
                Json r=row(b); int assigned=0; for(const auto& kv:harvesterRefinery) assigned+=kv.second==b->getObjectID();
                r["nearby_harvesters"]=assigned; auto d=refineryDeliveries.find(b->getObjectID());
                double delivered=d==refineryDeliveries.end() ? 0.0 : d->second;
                r["delivered_observed"]=delivered;
                double minutes=game.getGameCycleCount()*GAMESPEED_DEFAULT/60000.0;
                r["delivery_per_minute"]=minutes>0 ? delivered/minutes : 0;
                if(const auto* refinery=dynamic_cast<const Refinery*>(b)) r["booked_harvesters"]=refinery->getNumBookings();
                auto observed=DuneCityAudit::fleet.refineries.find(b->getObjectID());
                if(observed!=DuneCityAudit::fleet.refineries.end()) {
                    r["bays"]=observed->second.bays; r["occupied_bays"]=observed->second.occupied;
                    r["unloading_bays"]=observed->second.unloading;
                }
                refineries.push(std::move(r));
            }
            auto* builder=dynamic_cast<const BuilderBase*>(b); if(!builder) continue;
            Json r=row(b), queue=Json::array(), options=Json::array();
            r["idle"]=builder->getProductionQueueSize()==0 && !builder->isUpgrading(); r["current_item"]=builder->getCurrentProducedItem();
            r["progress_credits"]=builder->getProductionProgress().toDouble(); r["hold"]=builder->isOnHold();
            r["upgrade"]=builder->getCurrentUpgradeLevel(); r["upgrade_cost"]=builder->getUpgradeCost(); r["can_upgrade"]=builder->canStartUpgrade();
            r["upgrading"]=builder->isUpgrading(); r["upgrade_progress_credits"]=builder->getUpgradeProgress().toDouble();
            r["build_speed"]=std::min(builder->getHealth().toDouble()/builder->getMaxHealth(),builder->getBuildSpeedLimit().toDouble());
            r["repairing"]=builder->isRepairing();
            if(const auto* port=dynamic_cast<const StarPort*>(builder)) {
                r["starport_can_order"]=port->okToOrder();
                r["shipment_awaits_dispatch"]=port->okToOrder() && builder->getProductionQueueSize()>0;
                r["shipment_seconds"]=std::max(0,port->getArrivalTimer())*GAMESPEED_DEFAULT/1000.0;
            }
            const auto* yard=dynamic_cast<const ConstructionYard*>(builder);
            ConstructionYard::RangeSource range;
            const bool awaitingRange=yard && yard->isAwaitingRange(&range);
            const bool held=builder->mayPlaceByHand() && !awaitingRange;
            int position=0;
            for(const auto& q:builder->getProductionQueue()) {
                Json p=Json::object(); p["item"]=q.itemID; p["cost"]=q.price; p["plan_id"]=q.reservationID;
                p["sequence"]=++position; p["shared_sequence"]=q.planOrder;
                // Concrete first: the shared_sequence of the building this slab is planned under.
                if(q.foundationFor) p["concrete_for"]=q.foundationFor;
                p["funded_credits"]=dynamic_cast<const StarPort*>(builder) ? double(q.price)
                    : position==1 ? builder->getProductionProgress().toDouble() : 0.0;
                p["blocked"]=q.reservationFailed || (position==1 && held);
                if((q.reservationFailed || (position==1 && held)) && q.reservationID) {
                    p["blocked_reason"]=blockedReason(yard,q,p);
                    const auto since=blockedSince.find({builder->getObjectID(),q.reservationID});
                    if(since!=blockedSince.end()) {
                        p["blocked_since_cycle"]=since->second;
                        p["blocked_seconds"]=(game.getGameCycleCount()-since->second)*GAMESPEED_DEFAULT/1000.0;
                    }
                }
                // Finished, waiting for concrete another yard still lays under its plot.
                if(position==1 && yard && yard->isAwaitingFoundation()) p["awaiting_concrete"]=true;
                // Finished, waiting for the plan that brings its site into build range.
                if(position==1 && awaitingRange)
                    p["awaiting_range"]=Json::Object{{"builder",range.yard},{"plan_id",range.reservationID}};
                if(q.reservationID) p["at"]=Json::Array{q.plotX,q.plotY}; queue.push(std::move(p));
                committed+=q.price-(position==1 ? builder->getProductionProgress().toDouble() : 0.0);
            }
            r["queue"]=queue;
            for(const auto& item:builder->getBuildList()) {
                Json o=Json::object(); o["item"]=item.itemID; o["name"]=getItemNameByID(item.itemID); o["cost"]=item.price;
                const auto& data=game.objectData.data[item.itemID][builder->getTechnologyHouseID()];
                if(dynamic_cast<const StarPort*>(builder)) {
                    o["stock"]=std::max(0,house.getChoam().getNumAvailable(item.itemID));
                    const auto& normal=game.objectData.data[item.itemID][builder->getOriginalHouseID()];
                    o["factory_price"]=int(normal.price);
                    o["factory_producible"]=normal.builder>ItemID_Invalid && normal.builder<Num_ItemID;
                }
                int time=data.buildtime; if(game.getCitySimulation()) time=DuneCity::getCityBuildTime(item.itemID,time);
                o["base_seconds"]=game.productionCycles(time)*GAMESPEED_DEFAULT/1000.0; o["at_unit_cap"]=builder->isUnitLimitReached(item.itemID);
                o["supports_repeat"]=builder->supportsRepeat(item.itemID); o["repeating"]=builder->isRepeating(item.itemID);
                Json requires=Json::array(); for(size_t i=0;i<data.prerequisiteStructuresSet.size();++i) if(data.prerequisiteStructuresSet[i]) requires.push(int(i));
                o["prerequisites"]=requires;
                if(yard) {
                    o["sites"]=sites(yard,item.itemID);
                    if(scriptedRusher || informedRevision>1) o["size"]=point(getStructureSize(item.itemID));
                }
                options.push(std::move(o));
            }
            if(yard && preview) r["future_sites"]=futureSites(yard->getLocation(),yard->getTechnologyHouseID(),yard);
            r["options"]=options; builders.push(std::move(r));
        }
        for(const auto* u:unitList) {
            if(u->getItemID()==Unit_MCV && u->getOwner()
               && (u->getOwner()==&house || (u->getOwner()->getTeamID()!=house.getTeamID() && visible(u)))) {
                Json mobile=row(u);
                const bool deployable=u->isActive() && static_cast<const MCV*>(u)->canDeploy();
                mobile["can_deploy"]=deployable;
                if(preview && deployable && u->getOwner()==&house)
                    mobile["future_sites"]=futureSites(u->getLocation(),u->getProductionHouseID());
                if(fighterPartner && u->getOwner()==&house && !u->isActive()) mobile["inside"]=true;
                if(const auto pending=pendingDeploys.find(u->getObjectID()); pending!=pendingDeploys.end()) mobile["deploy_at"]=point(pending->second.at);
                (u->getOwner()==&house ? mcvs : enemyMcvs).push(std::move(mobile));
            }
            if(u->getOwner()==&house) {
                if(showPositions) {
                    Json own=Json::object();
                    own["item"]=u->getItemID();
                    own["at"]=point(u->getLocation());
                    ownUnits.push(std::move(own));
                }
                if(isHarvesterLikeObject(u)) {
                    Json r=row(u); r["cargo"]=harvesterGetAmountOfSpice(u).toDouble();
                    r["state"]=harvesterIsReturning(u) ? "returning" : harvesterIsHarvesting(u) ? "harvesting" : u->isMoving() ? "moving" : "idle";
                    if(fighterPartner && u->getDestination().isValid()) r["heading"]=point(u->getDestination());
                    // In a refinery or a carryall: it takes no unit orders until it is out.
                    if(fighterPartner && !u->isActive()) r["inside"]=true;
                    r["nearest_refinery"]=nearestRefinery(u->getLocation()); harvesters.push(std::move(r));
                } else {
                    addArmy(ownArmy,u,true);
                }
            } else if(u->getOwner() && u->getOwner()->getTeamID()!=house.getTeamID() && visible(u)) {
                addArmy(enemyArmy,u,false);
                if(informed) {
                    Json enemy=Json::object(); enemy["id"]=u->getObjectID(); enemy["item"]=u->getItemID();
                    enemy["house"]=getHouseNameByNumber(static_cast<HOUSETYPE>(u->getOwner()->getHouseID()));
                    enemy["at"]=point(u->getLocation()); enemy["hp"]=u->getHealth().lround(); enemy["max_hp"]=u->getMaxHealth();
                    // getAttackModeNameByMode() names saved-map modes only; live units can also be retreating or waiting for a carryall.
                    const ATTACKMODE mode=u->getAttackMode();
                    enemy["mode"]=mode==RETREAT ? std::string("Retreat") : mode==CARRYALLREQUESTED ? std::string("Carryall")
                        : getAttackModeNameByMode(mode);
                    enemyUnits.push(std::move(enemy));
                }
            }
        }
        for(int item=ItemID_FirstID;item<Num_ItemID;++item) {
            int before=lossBaseline.count(item) ? lossBaseline.at(item) : 0;
            if(house.getNumLostItems(item)>before) losses[std::to_string(item)]=house.getNumLostItems(item)-before;
        }
        if(!mcvs.items().empty()) s["mcvs"]=std::move(mcvs);
        if(!enemyMcvs.items().empty()) s["enemy_mcvs"]=std::move(enemyMcvs);
        s["buildings"]=buildings; s["builders"]=builders; s["enemy_buildings"]=enemies;
        if(showPositions) s["own_units"]=std::move(ownUnits);
        if(informed) s["enemy_units"]=std::move(enemyUnits);
        if(fighter) {
            const auto units=freeArmy(); Json free=Json::object();
            free["units"]=int(units.size()); free["strength"]=strength(units); s["free_army"]=std::move(free);
        }
        s["harvesters"]=harvesters; s["refineries"]=refineries; s["army"]=ownArmy; s["enemy_army"]=enemyArmy;
        s["production_lanes"]=productionLanes(); s["unit_stats"]=unitStats(); s["fleet"]=fleetState();
        if(informedRevision>1) s["unit_results"]=unitResults();
        s["production_time"]=producerTimeState();
        Json management=Json::object(), combat=Json::object();
        management["events"]=reportEvents; management["building_spent"]=buildingPayments;
        management["lost_value"]=lostValue;
        management["army_value"]=partner ? partner->militaryUnitValue() : 0;
        int hunting=0;
        for(const auto* unit:unitList) if(unit->getOwner()==&house && militaryItem(unit->getItemID()) && unit->getAttackMode()==HUNT) ++hunting;
        management["hunting_units"]=hunting;
        for(const auto& [item,total]:visibleRewards) {
            Json type=Json::object(); type["name"]=getItemNameByID(item);
            type["damage_value"]=total.damageMilli/1000.0; type["damage_hp"]=total.hpRemovedMilli/1000.0;
            type["kills"]=double(total.kills);
            auto value=visibleKilledValue.find(item); type["killed_value"]=value==visibleKilledValue.end() ? 0.0 : value->second;
            auto kills=visibleBuildingKills.find(item); type["buildings_killed"]=kills==visibleBuildingKills.end() ? 0 : kills->second;
            combat[std::to_string(item)]=std::move(type);
        }
        management["combat_types"]=std::move(combat);
        Json taken=Json::object();
        for(const auto& [item,total]:damageTaken) {
            Json type=Json::object(); type["name"]=getItemNameByID(item);
            type["damage_value"]=total.damageMilli/1000.0; type["damage_hp"]=total.hpRemovedMilli/1000.0;
            type["hits"]=double(total.hits); type["kills"]=double(total.kills);
            taken[std::to_string(item)]=std::move(type);
        }
        if(informed && !game.getGameInitSettings().getGameOptions().fogOfWar) {
            Json strikes=Json::array();
            for(const auto& [id,air]:airHits) {
                if(game.getGameCycleCount()-air.cycle>120*1000/GAMESPEED_DEFAULT) continue;
                Json hit=Json::object(); hit["target"]=id; hit["item"]=air.item; hit["cycle"]=air.cycle;
                hit["hits"]=air.hits; hit["damage_hp"]=air.hp;
                strikes.push(std::move(hit));
            }
            management["ornithopter_hits"]=std::move(strikes);
        }
        management["damage_taken"]=std::move(taken); management["army_record"]=armyRecord(house,*this);
        management["waves"]=waves; management["raids"]=raids;
        if(ended || hasEnded()) {
            Json qs=Json::object(), strat=Json::object(), counts=Json::object(),
                 def=Json::object(), first=Json::object(), periods=Json::object();
            if(partner && partner->strategyPicked) {
                strat["mix"]=QuantBotStrategy::name(partner->strategy.mix);
                strat["tempo"]=QuantBotStrategy::name(partner->strategy.tempo);
            }
            for(const auto& [k,v]:quantbotSummary.counts) counts[k]=double(v);
            for(const auto& [k,v]:quantbotSummary.deferred) def[k]=double(v);
            for(const auto& [k,v]:quantbotSummary.firstSeconds) first[k]=v;
            for(const auto& [bucket,entries]:quantbotSummary.periods) {
                Json row=Json::object();
                for(const auto& [k,v]:entries) row[k]=double(v);
                periods[std::to_string(bucket)]=std::move(row);
            }
            qs["strategy"]=std::move(strat); qs["counts"]=std::move(counts);
            qs["deferred"]=std::move(def); qs["first"]=std::move(first);
            qs["periods"]=std::move(periods);
            management["quantbot_summary"]=std::move(qs);
        }
        s["management"]=std::move(management);
        s["unit_cap"]=Json::Array{house.getNumUnits(),house.getMaxUnits()}; s["losses"]=losses; s["committed_credits"]=committed;
        // Coarse known spice patches, grouped into 8x8 cells. No hidden tile is disclosed.
        struct Patch { double amount=0; int x=0,y=0; };
        std::map<std::pair<int,int>,Patch> patches;
        for(int y=0;y<currentGameMap->getSizeY();++y) for(int x=0;x<currentGameMap->getSizeX();++x) {
            const Tile* tile=currentGameMap->getTile(x,y);
            if((game.getGameInitSettings().getGameOptions().fogOfWar && !tile->isExploredByHouse(house.getHouseID())) || tile->getSpiceRemaining()<=0) continue;
            auto& p=patches[{x/8,y/8}]; p.amount+=tile->getSpiceRemaining().toDouble(); p.x=x; p.y=y;
        }
        Json spice=Json::array(); int n=0;
        for(const auto& kv:patches) {
            if(++n>12) break; Json p=Json::object(); Coord at(kv.second.x,kv.second.y); int distance;
            p["at"]=point(at); p["remaining"]=kv.second.amount; p["nearest_refinery"]=nearestRefinery(at,&distance); p["distance"]=distance; spice.push(std::move(p));
        }
        s["spice_patches"]=spice; s["spice_patches_total"]=int(patches.size());
        if(informed) {
            // No-fog benchmark only: every 8x8 cell with spice, as [x, y, remaining].
            Json cells=Json::array();
            for(const auto& kv:patches) cells.push(Json::Array{kv.second.x,kv.second.y,int(kv.second.amount)});
            s["spice_cells"]=std::move(cells);
        }
        Json activation=Json::object(); activation["placed_buildings"]=placed; activation["agent_plans"]=int(agentPlans.size()); s["activation"]=activation;
        return s;
    }
    // Informed benchmark only: the engine's own item data, houses and coarse terrain, read once.
    Json catalog() const {
        Json result=Json::object(), houses=Json::array(), items=Json::array();
        std::vector<int> present;
        for(int id=0;id<NUM_HOUSES;++id) {
            const House* h=game.getHouse(id);
            if(!h) continue;
            present.push_back(id);
            Json row=Json::object(); row["id"]=id; row["name"]=getHouseNameByNumber(static_cast<HOUSETYPE>(id));
            row["team"]=h->getTeamID(); row["seat"]=h==&house; row["starting_credits"]=h->getStartingCredits().toDouble();
            row["credits"]=h->getCredits(); row["tech_level"]=h->getTechLevel();
            row["max_units"]=h->getMaxUnits(); row["max_harvesters"]=h->getMaxHarvesters();
            Json controllers=Json::array();
            for(const auto& p:h->getPlayerList())
                if(const auto* bot=dynamic_cast<const QuantBot*>(p.get())) controllers.push("QuantBot "+bot->getDifficultyName());
            row["controllers"]=std::move(controllers);
            Json yards=Json::array(), base;
            std::map<std::string,int> structures, units;
            for(const auto* b:structureList) if(b->getOwner()==h) {
                if(b->getItemID()==Structure_ConstructionYard) yards.push(point(b->getLocation()));
                if(std::holds_alternative<std::nullptr_t>(base.value)) base=point(b->getLocation());
                ++structures[getItemNameByID(b->getItemID())];
            }
            for(const auto* u:unitList) if(u->getOwner()==h) {
                if(u->getItemID()==Unit_MCV && std::holds_alternative<std::nullptr_t>(base.value)) base=point(u->getLocation());
                ++units[getItemNameByID(u->getItemID())];
            }
            if(!yards.items().empty()) base=yards.items().front();
            Json builtCount=Json::object(), unitCount=Json::object();
            for(const auto& [name,n]:structures) builtCount[name]=n;
            for(const auto& [name,n]:units) unitCount[name]=n;
            row["base"]=std::move(base); row["construction_yards"]=std::move(yards);
            row["structures"]=std::move(builtCount); row["units"]=std::move(unitCount);
            houses.push(std::move(row));
        }
        for(int item=ItemID_FirstID;item<Num_ItemID;++item) {
            Json perHouse=Json::object(); bool any=false;
            for(int id:present) {
                const auto& d=game.objectData.data[item][id];
                if(!d.enabled) continue;
                any=true;
                Json r=Json::object(); r["price"]=int(d.price); r["hp"]=int(d.hitpoints); r["power"]=int(d.power);
                r["view"]=int(d.viewrange); r["capacity"]=int(d.capacity);
                if(d.weapondamage>0) { r["damage"]=int(d.weapondamage); r["range"]=int(d.weaponrange); r["reload_cycles"]=int(d.weaponreloadtime); }
                if(!isStructure(item)) { r["speed"]=d.maxspeed.toDouble(); r["turn_speed"]=d.turnspeed.toDouble(); }
                int time=d.buildtime; if(game.getCitySimulation()) time=DuneCity::getCityBuildTime(item,time);
                r["build_seconds"]=game.productionCycles(time)*GAMESPEED_DEFAULT/1000.0;
                r["builder"]=d.builder>ItemID_Invalid && d.builder<Num_ItemID ? Json(getItemNameByID(d.builder)) : Json();
                Json requires=Json::array();
                for(size_t i=0;i<d.prerequisiteStructuresSet.size();++i) if(d.prerequisiteStructuresSet[i]) requires.push(getItemNameByID(int(i)));
                r["requires"]=std::move(requires); r["tech_level"]=int(d.techLevel); r["upgrade_level"]=int(d.upgradeLevel);
                perHouse[getHouseNameByNumber(static_cast<HOUSETYPE>(id))]=std::move(r);
            }
            if(!any) continue;
            Json row=Json::object(); row["id"]=item; row["name"]=getItemNameByID(item); row["structure"]=isStructure(item);
            if(isFlyingUnit(item)) row["air"]=true;
            if(isStructure(item)) row["size"]=point(getStructureSize(item));
            row["houses"]=std::move(perHouse); items.push(std::move(row));
        }
        // One character per 8x8 cell, judged on the real tiles (no fog in this benchmark).
        const int cell=8, width=currentGameMap->getSizeX(), height=currentGameMap->getSizeY();
        Json terrain=Json::array();
        for(int cy=0;cy*cell<height;++cy) {
            std::string line;
            for(int cx=0;cx*cell<width;++cx) {
                int rock=0, mountain=0, dunes=0, spice=0, total=0;
                for(int y=cy*cell;y<std::min(height,(cy+1)*cell);++y) for(int x=cx*cell;x<std::min(width,(cx+1)*cell);++x) {
                    const Tile* tile=currentGameMap->getTile(x,y); ++total;
                    if(tile->getSpiceRemaining()>0) ++spice;
                    if(tile->isMountain()) ++mountain; else if(tile->isRock()) ++rock; else if(tile->isDunes()) ++dunes;
                }
                line+=mountain*2>=total ? 'M' : rock*2>=total ? 'R' : spice*4>=total ? '$'
                    : (rock+mountain)*4>=total ? 'r' : dunes*2>=total ? 'd' : '.';
            }
            terrain.push(std::move(line));
        }
        const auto& options=game.getGameInitSettings().getGameOptions();
        Json rules=Json::object();
        rules["concrete_required"]=options.concreteRequired; rules["fog_of_war"]=options.fogOfWar;
        rules["instant_build"]=options.instantBuild; rules["only_one_palace"]=options.onlyOnePalace;
        rules["rocket_turrets_need_power"]=options.rocketTurretsNeedPower; rules["sandworms_respawn"]=options.sandwormsRespawn;
        rules["killed_sandworms_drop_spice"]=options.killedSandwormsDropSpice; rules["manual_carryall_drops"]=options.manualCarryallDrops;
        rules["max_units_override"]=options.maximumNumberOfUnitsOverride; rules["max_harvesters_override"]=options.maximumNumberOfHarvestersOverride;
        rules["max_construction_yards_override"]=options.maximumNumberOfConstructionYardsOverride;
        rules["original_unit_damage"]=options.originalUnitDamage; rules["garrisoning_and_capturing"]=options.garrisoningAndCapturing;
        rules["research_lab"]=options.researchLab; rules["turrets_fire_on_buildings"]=options.turretsFireOnBuildings;
        rules["shared_yard_queue"]=options.sharedYardQueue; rules["shared_factory_queue"]=options.sharedFactoryQueue;
        rules["plan_building_sites"]=options.planBuildingSites; rules["city_effects"]=options.cityEffects;
        result["game_id"]=gameID; result["turn_id"]=turn; result["seat_house"]=getHouseNameByNumber(static_cast<HOUSETYPE>(house.getHouseID()));
        result["map"]=Json::Array{width,height}; result["terrain_cell"]=cell; result["terrain"]=std::move(terrain);
        result["rules"]=std::move(rules); result["houses"]=std::move(houses); result["items"]=std::move(items);
        return result;
    }
    Json state(bool preview=false) const {
        const std::string digest=seatOptions.hosted ? std::string() : std::to_string(worldDigest(game));
        if(!versus) return seatState(digest,preview || (informedRevision>1 && realtime<=0));
        Json s=Json::object(); s["schema"]=1; s["mode"]="versus";
        s["game_id"]=gameID; s["turn_id"]=turn; s["cycle"]=game.getGameCycleCount();
        s["seconds"]=game.getGameCycleCount()*GAMESPEED_DEFAULT/1000.0;
        const std::string result=outcome();
        s["done"]=result!="running"; s["outcome"]=result; s["winner_house"]=Json();
        if(result=="elimination")
            s["winner_house"]=int(house.isAlive() ? house.getHouseID() : opponent->house.getHouseID());
        s["digest"]=digest;
        Json seats=Json::array(); seats.push(seatState(digest)); seats.push(opponent->seatState(digest));
        s["seats"]=std::move(seats);
        return s;
    }
    Uint8 issuerID() const {
        return observer || scriptedCohortUnits || seatOptions.hosted ? partner->getPlayerID() : pLocalPlayer->getPlayerID();
    }
    void command(CMDTYPE type, Uint32 id) { Command(issuerID(),type,id).executeCommand(); }
    // The concrete one reserve command planned before its building: the plans it added behind
    // the `before` entries the queue held, all but the last.
    static Json concretePlanIDs(const ConstructionYard* yard,size_t before) {
        Json ids=Json::array();
        const auto& queue=yard->getProductionQueue();
        auto it=queue.begin(); std::advance(it,std::ptrdiff_t(before));
        for(;it!=queue.end() && std::next(it)!=queue.end();++it) ids.push(it->reservationID);
        return ids;
    }
    Json editPlans(ConstructionYard* yard,const Json& o) {
        if(!yard) throw std::runtime_error("plan edits require a Construction Yard");
        std::vector<ProductionQueueItem> plans(yard->getProductionQueue().begin(),yard->getProductionQueue().end());
        if(plans.empty()) throw std::runtime_error("no plans to edit");
        for(const auto& p:plans) if(!p.reservationID) throw std::runtime_error("cannot edit a queue containing unplanned items");
        // With Concrete first on, the concrete planned for a building is planned again with it:
        // edits name the buildings and ordinary plans only.
        std::set<Uint32> concrete;
        if(house.isConcreteFirstEnabled()) {
            for(const auto& p:plans)
                if(p.foundationFor && (p.itemID==Structure_Slab1 || p.itemID==Structure_Slab4)) concrete.insert(p.reservationID);
            plans.erase(std::remove_if(plans.begin(),plans.end(),[&](const ProductionQueueItem& p) {
                return concrete.count(p.reservationID)>0;
            }),plans.end());
            if(plans.empty()) throw std::runtime_error("no plans to edit");
        }
        const auto op=o.at("op").text();
        Uint32 movedID=0; Coord movedFrom;
        if(op=="move_plan") {
            int id=o.at("plan_id").integer(); bool found=false;
            if(concrete.count(Uint32(id))) throw std::runtime_error("concrete planned for a building moves with that building");
            for(auto& p:plans) if(p.reservationID==Uint32(id)) {
                const auto& at=o.at("at").items(); if(at.size()!=2) throw std::runtime_error("at needs x,y");
                movedID=p.reservationID; movedFrom=Coord(p.plotX,p.plotY);
                p.plotX=at[0].integer(); p.plotY=at[1].integer(); found=true;
            }
            if(!found) throw std::runtime_error("unknown plan id");
        } else {
            const auto& ids=o.at("plan_ids").items();
            for(const auto& id:ids) if(concrete.count(Uint32(id.integer())))
                throw std::runtime_error("reorder names buildings and ordinary plans; their planned concrete follows them");
            if(ids.size()!=plans.size()) throw std::runtime_error("reorder must name every plan exactly once");
            std::vector<ProductionQueueItem> reordered; std::set<Uint32> used;
            for(const auto& id:ids) {
                auto it=std::find_if(plans.begin(),plans.end(),[&](const auto& p){return p.reservationID==Uint32(id.integer());});
                if(it==plans.end() || !used.insert(it->reservationID).second) throw std::runtime_error("unknown or duplicate plan id");
                reordered.push_back(*it);
            }
            plans=std::move(reordered);
        }
        std::vector<PlacementReservation::Footprint> reserved;
        for(const auto* s:structureList) if(s->getOwner()==&house && s!=yard) {
            if(const auto* other=dynamic_cast<const ConstructionYard*>(s))
                for(const auto& p:other->getProductionQueue()) if(p.reservationID)
                    reserved.push_back(ConstructionYard::plannedPlot(p.itemID,p.plotX,p.plotY));
        }
        for(const auto& p:plans) {
            Coord at(p.plotX,p.plotY), size=getStructureSize(p.itemID);
            const auto plot=ConstructionYard::plannedPlot(p.itemID,at.x,at.y);
            const std::string edited="plan "+std::to_string(p.reservationID)+": ";
            if(!yard->isAvailableToBuild(p.itemID)) throw std::runtime_error(edited+"this yard cannot build that item now");
            if(const char* problem=plotProblem(PlacementReservation::validate(plot,ConstructionYard::plotTilesUsable(p.itemID,at.x,at.y),
                   [&](int x,int y){return currentGameMap->isWithinBuildRange(x,y,&house);},reserved,BUILDRANGE),
                   partner && partner->rocketTurretRangeBans(at,size,p.itemID))) throw std::runtime_error(edited+problem);
            if(p.reservationID==movedID && !cityFrontage(p.itemID,at,movedFrom)) throw std::runtime_error(noCitySide);
            reserved.push_back(plot);
        }
        // There is no engine move/reorder wire command. Explicitly cancel/replan through the
        // same native commands, including refund and restart of any work already funded. Plans that stay first
        // in the queue, unmoved, are left alone with their concrete, and so is the work on the first of them.
        std::vector<Uint32> oldIDs; size_t kept=0;
        bool keeping=true;
        for(const auto& p:yard->getProductionQueue()) {
            oldIDs.push_back(p.reservationID);
            if(!keeping || concrete.count(p.reservationID)) continue;
            keeping=kept<plans.size() && plans[kept].reservationID==p.reservationID && p.reservationID!=movedID;
            if(keeping) { ++kept; oldIDs.clear(); }
        }
        for(Uint32 id:oldIDs) Command(issuerID(),CMD_BUILDER_CANCEL_RESERVATION,yard->getObjectID(),id).executeCommand();
        Json result=Json::array();
        for(const auto& p:plans) {
            if(kept>0) {
                --kept;
                Json same=Json::object(); same["old_plan_id"]=p.reservationID; same["plan_id"]=p.reservationID; result.push(std::move(same));
                continue;
            }
            size_t before=yard->getProductionQueue().size();
            Command(issuerID(),CMD_BUILDER_RESERVE_PLACEMENT,yard->getObjectID(),p.itemID,Uint32(p.plotX),Uint32(p.plotY)).executeCommand();
            if(yard->getProductionQueue().size()<before+1) throw std::runtime_error("engine refused replan after refund");
            Json replacement=Json::object(); replacement["old_plan_id"]=p.reservationID;
            replacement["plan_id"]=yard->getProductionQueue().back().reservationID;
            if(yard->getProductionQueue().size()>before+1) replacement["concrete_plan_ids"]=concretePlanIDs(yard,before);
            agentPlans.insert({yard->getObjectID(),yard->getProductionQueue().back().reservationID}); result.push(std::move(replacement));
        }
        return result;
    }
    void grantScriptedCohort(int wave) {
        if(!scriptedRusher || !scriptedCohortUnits)
            throw std::runtime_error("cohort grants require the explicitly configured research-only test-script fixture");
        const int limit=scriptedCohortUnits==6 ? 1 : 2;
        if(wave<0 || wave>=limit || wave!=int(scriptedCohortGrants.items().size()))
            throw std::runtime_error("cohort grant is out of sequence");
        const int seconds=scriptedCohortUnits==6 ? 200 : wave==0 ? 330 : 390;
        if(game.getGameCycleCount()<Uint32(MILLI2CYCLES(seconds*1000)))
            throw std::runtime_error("cohort is not due");
        const int item=house.getHouseID()==HOUSE_HARKONNEN ? Unit_Quad : Unit_Trike;
        std::array<Coord,10> positions;
        Json grant=Json::object(), ids=Json::array();
        int value=0;
        for(int i=0;i<scriptedCohortUnits;++i) {
            auto* unit=house.createUnit(item,true);
            Coord at=Coord::Invalid();
            // Research-only scenario setup beside the actor's original MCV.
            // No enemy position is consulted; prefer rock and never a bloom.
            for(int terrain=0;terrain<2 && at.isInvalid();++terrain)
              for(int radius=0;radius<=8 && at.isInvalid();++radius)
                for(int dy=-radius;dy<=radius && at.isInvalid();++dy)
                  for(int dx=-radius;dx<=radius;++dx) {
                    if(std::max(std::abs(dx),std::abs(dy))!=radius) continue;
                    const Coord p=scriptedCohortOrigin+Coord(dx,dy);
                    if(!currentGameMap->tileExists(p.x,p.y)
                        || std::find(positions.begin(),positions.begin()+i,p)!=positions.begin()+i) continue;
                    const auto* tile=currentGameMap->getTile(p.x,p.y);
                    if((terrain==0)!=tile->isRock() || tile->isSpiceBloom() || tile->isSpecialBloom()
                        || !unit->canPass(p.x,p.y)) continue;
                    at=p; break;
                  }
            if(at.isInvalid()) throw std::runtime_error("fixed cohort fixture has no legal deployment space");
            positions[i]=at; unit->deploy(at); ids.push(int(unit->getObjectID()));
            value+=game.objectData.data[item][unit->getProductionHouseID()].price;
        }
        grant["wave"]=wave; grant["cycle"]=int(game.getGameCycleCount());
        grant["units"]=std::move(ids); grant["value"]=value;
        grant["origin"]=point(scriptedCohortOrigin); scriptedCohortGrants.push(std::move(grant));
        SDL_Log("TEST_SCRIPT_COHORT: house=%d wave=%d count=%d value=%d cycle=%u origin=%d,%d",
            house.getHouseID(),wave,scriptedCohortUnits,value,game.getGameCycleCount(),
            scriptedCohortOrigin.x,scriptedCohortOrigin.y);
    }

    // A Fighter's only order: all free units attack a place. For QuantBot that's the same as an order from the player,
    // it leaves them alone until they're done.
    Json attackOrder(const Json& o) {
        if(o.at("op").text()!="attack_move") throw std::runtime_error("a Fighter only orders attack_move, the player builds");
        const Coord at=coordinate(o.at("at"));
        if(!currentGameMap->tileExists(at.x,at.y)) throw std::runtime_error("attack_move target is outside the map");
        const auto units=freeArmy(); const int ours=strength(units), theirs=defenders(at);
        if(units.empty()) throw std::runtime_error("no unit is free right now");
        if(ours<2*theirs) throw std::runtime_error("too weak: "+std::to_string(ours)+" against "+std::to_string(theirs)
            +", that attack needs "+std::to_string(2*theirs));
        const Coord meeting=units.size()<4 ? Coord::Invalid() : meetingPoint(units,at);
        send(units,meeting.isValid() ? meeting : at);
        if(meeting.isValid()) {
            gatherings.push_back({at,meeting,{},game.getGameCycleCount()+Uint32(MILLI2CYCLES(180000))});
            for(const auto* unit:units) gatherings.back().units.insert(unit->getObjectID());
        }
        Json r=Json::object(); r["ok"]=true; r["units"]=int(units.size());
        return r;
    }
    Json order(const Json& o) {
        Json r=Json::object(); r["ok"]=false;
        try {
            if(hasEnded()) throw std::runtime_error("game has ended");
            syncRole();
            if(fighter) return attackOrder(o);
            if(!agentBuild && !scriptedCohortUnits) throw std::runtime_error("build capabilities belong to QuantBot in none mode");
            // The player took over building with the AI button.
            if(seatOptions.hosted && partner->switchedOff()) throw std::runtime_error("the player builds for now: the AI role is Off");
            auto op=o.at("op").text();
            if(scriptedCohortUnits && op!="test_cohort" && op!="move" && op!="attack" && op!="hold")
                throw std::runtime_error("fixed pressure delegates all economic commands to its native controller");
            if(op=="army") {
                if(!informed) throw std::runtime_error("army directives belong to the informed benchmark seat");
                const std::string command=o.at("command").text();
                if(command=="attack") {
                    directive.attackPending=true; directive.retreatHold=directive.retreatStarted=false; ++directive.attacks;
                } else if(command=="retreat" && informedRevision<2) {
                    if(!partner->recoveryActive()) throw std::runtime_error("retreat unavailable: QuantBot's army posture is inactive for this house");
                    directive.attackPending=false;
                    if(!directive.retreatHold) { directive.retreatStarted=false; ++directive.retreats; }
                    directive.retreatHold=true;
                } else if(command=="auto" && informedRevision<2) {
                    directive.attackPending=directive.retreatHold=directive.retreatStarted=false;
                } else throw std::runtime_error(informedRevision<2 ? "army command must be attack, retreat or auto"
                                                : "army command must be attack (this seat has no retreat or auto order)");
                directive.mode=command; directive.since=game.getGameCycleCount();
                r["ok"]=true; r["status"]="queued";
                r["note"]="QuantBot applies it on its next army pass; see partner.army_directive.last_result";
                return r;
            }
            if(op=="test_cohort") {
                grantScriptedCohort(o.at("wave").integer());
                r["ok"]=true; return r;
            }
            if(op=="deploy") {
                const int id=o.at("unit").integer();
                auto* mcv=id<0 ? nullptr : dynamic_cast<MCV*>(game.getObjectManager().getObject(Uint32(id)));
                if(!mcv || mcv->getOwner()!=&house || !mcv->isActive())
                    throw std::runtime_error("not an active owned MCV");
                pendingDeploys.erase(mcv->getObjectID());
                if(o.has("at")) {
                    if(!fighterPartner) throw std::runtime_error("deploy at a site needs the fighter partner seat");
                    const Coord at=coordinate(o.at("at"));
                    if(!deploySite(mcv,at))
                        throw std::runtime_error("invalid deploy site: needs an explored 2x2 rock footprint with no mountain, building or unit on it, within the Construction Yard limit");
                    if(mcv->getLocation()!=at) {
                        Command(issuerID(),CMD_UNIT_MOVE2POS,mcv->getObjectID(),Uint32(at.x),Uint32(at.y),0u).executeCommand();
                        if(mcv->getDestination()!=at) throw std::runtime_error("engine refused the MCV move");
                        pendingDeploys[mcv->getObjectID()]={at,game.getGameCycleCount(),0};
                        r["ok"]=true; r["status"]="driving"; r["at"]=point(at); return r;
                    }
                }
                if(!mcv->canDeploy()) throw std::runtime_error("MCV cannot deploy at its current native position");
                const int before=house.getNumItems(Structure_ConstructionYard);
                const Coord deployedAt=mcv->getLocation();
                command(CMD_MCV_DEPLOY,mcv->getObjectID());
                if(house.getNumItems(Structure_ConstructionYard)!=before+1)
                    throw std::runtime_error("engine refused MCV deployment");
                if(informedRevision>1) {
                    for(const auto* building:structureList)
                        if(building->getOwner()==&house && building->getItemID()==Structure_ConstructionYard
                           && building->getLocation()==deployedAt) {
                            r["yard"]=building->getObjectID();
                            break;
                        }
                }
                ++placed; r["ok"]=true; return r;
            }
            if(op=="city_set_tax_rate") {
                auto* sim=game.getCitySimulation();
                if(!sim || !sim->isInitialized()) throw std::runtime_error("city simulation is not active");
                const int rate=o.at("rate").integer();
                if(rate<0 || !CommandAuthorization::isValidCityTaxRate(Uint32(rate)))
                    throw std::runtime_error("city tax rate must be 0..20");
                Command(issuerID(),CMD_CITY_SET_TAX_RATE,0u,Uint32(rate)).executeCommand();
                if(sim->getHouseState(house.getHouseID()).taxRate!=rate)
                    throw std::runtime_error("engine refused city tax rate");
                r["ok"]=true; r["tax_rate"]=rate; return r;
            }
            if(op=="city_set_budget") {
                auto* sim=game.getCitySimulation();
                if(!sim || !sim->isInitialized()) throw std::runtime_error("city simulation is not active");
                const int police=o.at("police_percent").integer();
                if(police<0 || !CommandAuthorization::isValidFundingPercent(Uint32(police)))
                    throw std::runtime_error("police_percent must be 0..100");
                Command(issuerID(),CMD_CITY_SET_BUDGET,Uint32(police),0u,0u).executeCommand();
                if(sim->getHouseState(house.getHouseID()).policeFundingPercent!=police)
                    throw std::runtime_error("engine refused city budget");
                r["ok"]=true; r["police_percent"]=police; return r;
            }
            if(op=="city_bulldoze") {
                auto* sim=game.getCitySimulation();
                if(!sim || !sim->isInitialized()) throw std::runtime_error("city simulation is not active");
                const auto& xy=o.at("at").items();
                if(xy.size()!=2) throw std::runtime_error("at needs x,y");
                const Coord at(xy[0].integer(),xy[1].integer());
                if(!currentGameMap->tileExists(at.x,at.y)) throw std::runtime_error("bulldoze target is outside the map");
                const Tile* tile=currentGameMap->getTile(at.x,at.y);
                std::string kind;
                Uint32 zoneID=NONE_ID;
                for(const Uint32 objID:tile->getNonInfantryGroundObjectList()) {
                    const ObjectBase* obj=game.getObjectManager().getObject(objID);
                    if(!obj || !isZoneStructure(obj->getItemID())) continue;
                    const auto* zone=static_cast<const ZoneStructure*>(obj);
                    if(zone->getOwner()!=&house || zone->isGarrisoned()
                       || !CommandAuthorization::mayRemoveStructure(house.getHouseID(),zone->getOwner()->getHouseID(),zone->getOriginalHouseID()))
                        throw std::runtime_error("zone cannot be bulldozed (not owned, captured, or garrisoned)");
                    kind="zone"; zoneID=objID; break;
                }
                if(kind.empty()) {
                    if(!tile->isRoad() || tile->getOwner()!=house.getHouseID())
                        throw std::runtime_error("tile has no removable owned zone or road");
                    kind="road";
                }
                Command(issuerID(),CMD_CITY_TOOL,Uint32(at.x),Uint32(at.y),Uint32(DuneCity::CityTool_Bulldoze)).executeCommand();
                if(kind=="road" ? tile->isRoad() : game.getObjectManager().getObject(zoneID)!=nullptr)
                    throw std::runtime_error("engine refused city bulldoze");
                r["ok"]=true; r["removed"]=kind; return r;
            }
            if(fighterPartner && (op=="move" || op=="return")) {
                const int id=o.at("unit").integer();
                auto* unit=id<0 ? nullptr : dynamic_cast<UnitBase*>(game.getObjectManager().getObject(Uint32(id)));
                if(!unit || unit->getOwner()!=&house || !(isHarvesterLikeObject(unit) || unit->getItemID()==Unit_MCV))
                    throw std::runtime_error("unit orders cover your harvesters and MCVs only; QuantBot commands the army");
                if(!unit->isActive())
                    throw std::runtime_error("the unit is in a refinery or a carryall; order it once it is out");
                pendingDeploys.erase(unit->getObjectID());
                if(op=="return") {
                    if(!isHarvesterLikeObject(unit)) throw std::runtime_error("return needs a harvester");
                    if(nearestRefinery(unit->getLocation())==NONE_ID) throw std::runtime_error("no refinery to return to");
                    command(CMD_HARVESTER_RETURN,unit->getObjectID());
                    if(!harvesterIsReturning(unit)) throw std::runtime_error("engine refused the return");
                    r["ok"]=true; r["status"]="returning"; return r;
                }
                const Coord at=coordinate(o.at("at"));
                if(!currentGameMap->tileExists(at.x,at.y)) throw std::runtime_error("move target is outside the map");
                const auto* tile=currentGameMap->getTile(at.x,at.y);
                Command(issuerID(),CMD_UNIT_MOVE2POS,unit->getObjectID(),Uint32(at.x),Uint32(at.y),0u).executeCommand();
                if(unit->getDestination()!=at) throw std::runtime_error("engine refused the move");
                // A player may send units into unexplored ground; what lies there stays hidden.
                r["ok"]=true; if(tile->isExploredByHouse(house.getHouseID())) r["spice_at_target"]=tile->hasSpice(); return r;
            }
            if(op=="move" || op=="attack" || op=="hold") {
                if(!scriptedRusher) throw std::runtime_error("unit control requires the distinct research-only scripted-rusher preset");
                const int id=o.at("unit").integer();
                auto* unit=id<0 ? nullptr : dynamic_cast<UnitBase*>(game.getObjectManager().getObject(Uint32(id)));
                if(!unit || unit->getOwner()!=&house || !unit->isActive())
                    throw std::runtime_error("not an active owned unit");
                if(op=="move") {
                    const auto& xy=o.at("at").items();
                    if(xy.size()!=2) throw std::runtime_error("at needs x,y");
                    const Coord at(xy[0].integer(),xy[1].integer());
                    if(!currentGameMap->tileExists(at.x,at.y))
                        throw std::runtime_error("move target is outside the native map");
                    const auto* tile=currentGameMap->getTile(at.x,at.y);
                    if(!tile->isExploredByHouse(house.getHouseID()) || tile->isFoggedByHouse(house.getHouseID()))
                        throw std::runtime_error("move target must be currently visible and explored");
                    Command(issuerID(),CMD_UNIT_MOVE2POS,unit->getObjectID(),Uint32(at.x),Uint32(at.y),1u).executeCommand();
                } else if(op=="attack") {
                    const int targetID=o.at("target").integer();
                    const auto* target=targetID<0 ? nullptr : game.getObjectManager().getObject(Uint32(targetID));
                    if(!target || !target->getOwner() || target->getOwner()->getTeamID()==house.getTeamID() || !scriptVisible(target))
                        throw std::runtime_error("attack needs a currently visible and explored enemy target");
                    if(!unit->canAttack(target)) throw std::runtime_error("unit cannot attack that target");
                    Command(issuerID(),CMD_UNIT_ATTACKOBJECT,unit->getObjectID(),target->getObjectID()).executeCommand();
                } else {
                    if(!unit->canAttack()) throw std::runtime_error("hold requires an armed unit");
                    Command(issuerID(),CMD_UNIT_SETMODE,unit->getObjectID(),Uint32(HOLD)).executeCommand();
                }
                r["ok"]=true; return r;
            }
            int objectID=o.at("builder").integer();
            if(objectID<0) throw std::runtime_error("invalid builder id");
            auto* b=dynamic_cast<StructureBase*>(game.getObjectManager().getObject(Uint32(objectID)));
            if(!b || b->getOwner()!=&house || !b->isActive()) throw std::runtime_error("not an active owned building");
            auto* builder=dynamic_cast<BuilderBase*>(b); auto* yard=dynamic_cast<ConstructionYard*>(b);
            if(op=="move_plan" || op=="reorder_plans") {
                r["replacement_plans"]=editPlans(yard,o);
            } else if(op=="repair") {
                if(b->getHealth()>=b->getMaxHealth() || b->isRepairing() || house.getCredits()<=0) throw std::runtime_error("repair needs a damaged, non-repairing building and credits");
                command(CMD_STRUCTURE_REPAIR,b->getObjectID());
                requestedRepairs[b->getObjectID()]=false;
            } else if(op=="sell") {
                if(!b->canSell()) throw std::runtime_error("selling is unavailable for this building/ruleset");
                command(CMD_STRUCTURE_SELL,b->getObjectID());
            } else if(op=="demolish") {
                // The building panel's Destroy: no refund. A demolished building is gone at once.
                command(CMD_STRUCTURE_DEMOLISH,b->getObjectID());
                if(game.getObjectManager().getObject(Uint32(objectID))) throw std::runtime_error("engine refused demolition");
            } else if(op=="research") {
                if(!dynamic_cast<ResearchLab*>(b) || !house.canStartTechResearch(b->getObjectID())) throw std::runtime_error("research prerequisites, funds or next tech level unavailable");
                command(CMD_RESEARCH_TECH_LEVEL,b->getObjectID());
                if(!house.isTechResearchActive()) throw std::runtime_error("engine refused research");
            } else {
                if(!builder) throw std::runtime_error("building is not a producer");
                if(op=="plan" || op=="build" || op=="place") {
                    if(!yard) throw std::runtime_error("plans require a Construction Yard");
                    int item=o.at("item").integer();
                    const auto& xy=o.at("at").items(); if(xy.size()!=2) throw std::runtime_error("at needs x,y");
                    Coord at(xy[0].integer(),xy[1].integer());
                    if(item<ItemID_FirstID || item>=Num_ItemID) throw std::runtime_error("unknown item");
                    if(const char* problem=siteProblem(yard,Uint32(item),at)) throw std::runtime_error(problem);
                    if(!cityFrontage(Uint32(item),at)) throw std::runtime_error(noCitySide);
                    size_t before=yard->getProductionQueue().size();
                    Command(issuerID(),CMD_BUILDER_RESERVE_PLACEMENT,b->getObjectID(),Uint32(item),Uint32(at.x),Uint32(at.y)).executeCommand();
                    if(yard->getProductionQueue().size()<before+1) throw std::runtime_error("engine refused planned build");
                    Uint32 id=yard->getProductionQueue().back().reservationID; agentPlans.insert({b->getObjectID(),id}); r["plan_id"]=id;
                    if(yard->getProductionQueue().size()>before+1) r["concrete_plan_ids"]=concretePlanIDs(yard,before);
                } else if(op=="queue") {
                    if(yard) throw std::runtime_error("Construction Yard items require plan with a site");
                    int item=o.at("item").integer();
                    if(item<ItemID_FirstID || item>=Num_ItemID || !builder->isAvailableToBuild(item)) throw std::runtime_error("item unavailable: wrong producer, tech, upgrade or prerequisites");
                    if(builder->isUnitLimitReached(item)) throw std::runtime_error("unit limit reached");
                    size_t before=builder->getProductionQueue().size();
                    Command(issuerID(),CMD_BUILDER_PRODUCEITEM,b->getObjectID(),Uint32(item),0u).executeCommand();
                    if(builder->getProductionQueue().size()!=before+1) {
                        if(const auto* port=dynamic_cast<const StarPort*>(builder)) {
                            if(!port->okToOrder()) throw std::runtime_error("Starport delivery in progress");
                            if(house.getChoam().getNumAvailable(item)<=0) throw std::runtime_error("Starport item sold out");
                            for(const auto& offer:builder->getBuildList()) {
                                if(int(offer.itemID)==item && house.getCredits()<int(offer.price))
                                    throw std::runtime_error("insufficient credits for upfront Starport payment");
                            }
                        }
                        throw std::runtime_error("engine refused queue: funds, capacity or shipment state");
                    }
                } else if(op=="repeat") {
                    const int item=o.at("item").integer();
                    const auto* enabled=std::get_if<bool>(&o.at("enabled").value);
                    if(!enabled || item<Unit_FirstID || item>Unit_LastID) throw std::runtime_error("repeat needs a unit item and boolean enabled");
                    if(*enabled && !builder->supportsRepeat(Uint32(item))) throw std::runtime_error("repeat unavailable for this producer/item");
                    Command(issuerID(),CMD_BUILDER_SETREPEAT,b->getObjectID(),Uint32(item),Uint32(*enabled)).executeCommand();
                    if(builder->isRepeating(Uint32(item))!=*enabled) throw std::runtime_error("engine refused repeat setting");
                    r["repeating"]=*enabled;
                } else if(op=="dispatch") {
                    auto* port=dynamic_cast<StarPort*>(b);
                    if(!port || !port->okToOrder() || !port->getProductionQueueSize()) throw std::runtime_error("no dispatchable Starport order");
                    command(CMD_STARPORT_PLACEORDER,b->getObjectID());
                } else if(op=="cancel") {
                    if(const auto* port=dynamic_cast<const StarPort*>(builder); port && !port->okToOrder())
                        throw std::runtime_error("shipment already dispatched; its items cannot be cancelled");
                    if(o.has("plan_id")) {
                        if(!yard) throw std::runtime_error("not a Construction Yard");
                        Uint32 id=o.at("plan_id").integer(); bool found=false;
                        for(const auto& q:yard->getProductionQueue()) found|=q.reservationID==id && id!=0;
                        if(!found) throw std::runtime_error("unknown plan id");
                        Command(issuerID(),CMD_BUILDER_CANCEL_RESERVATION,b->getObjectID(),id).executeCommand();
                    } else {
                        int item=o.at("item").integer(); bool found=false;
                        for(const auto& q:builder->getProductionQueue()) found|=q.itemID==Uint32(item);
                        if(!found) throw std::runtime_error("item is not queued");
                        Command(issuerID(),CMD_BUILDER_CANCELITEM,b->getObjectID(),Uint32(item),0u).executeCommand();
                    }
                } else if(op=="upgrade") {
                    if(!builder->canStartUpgrade()) throw std::runtime_error("producer upgrade unavailable or unfunded");
                    command(CMD_BUILDER_UPGRADE,b->getObjectID());
                } else throw std::runtime_error("unknown order op");
            }
            r["ok"]=true;
        } catch(const std::exception& error) { r["reason"]=error.what(); }
        return r;
    }
    // Envelope checks are atomic across the pair. Individual illegal orders use
    // order()'s rejection receipts, exactly as in single-seat mode; they are not
    // infrastructure failures that could void and replay an otherwise valid match.
    static void validateOrders(const Json::Array& orders) {
        if(orders.size()>64) throw std::runtime_error("maximum 64 orders per seat per turn");
    }
    Json applyOrders(const Json::Array& orders) {
        Json results=Json::array();
        for(const auto& o:orders) results.push(order(o));
        syncProducerTimes();
        return results;
    }
    void prepareAdvance(bool ordersSubmitted) {
        alerts=Json::array(); attackedRows.clear();
        if(!ordersSubmitted) beginMetrics();
        for(int i=ItemID_FirstID;i<Num_ItemID;++i) lossBaseline[i]=house.getNumLostItems(i);
    }
    Json compactTraceSeat(const Json& seat) {
        Json out=seat;
        if(!std::holds_alternative<Json::Object>(out.value)) return out;
        auto& obj=std::get<Json::Object>(out.value);
        // Live IPC sends enemy_units and spice_cells for informed/desk turns; trace consumers do not read them.
        obj.erase("own_units");
        obj.erase("enemy_units");
        obj.erase("spice_cells");
        if(auto it=obj.find("management"); it!=obj.end() && std::holds_alternative<Json::Object>(it->second.value)) {
            auto& mgmt=std::get<Json::Object>(it->second.value);
            if(auto evIt=mgmt.find("events"); evIt!=mgmt.end() && std::holds_alternative<Json::Array>(evIt->second.value)) {
                const auto& all=std::get<Json::Array>(evIt->second.value);
                Json::Array delta;
                if(loggedReportEvents<all.size()) {
                    delta.assign(all.begin()+std::ptrdiff_t(loggedReportEvents),all.end());
                    loggedReportEvents=all.size();
                }
                evIt->second=Json(std::move(delta));
            }
        }
        if(auto it=obj.find("builders"); it!=obj.end() && std::holds_alternative<Json::Array>(it->second.value)) {
            for(auto& builder:std::get<Json::Array>(it->second.value)) {
                if(!std::holds_alternative<Json::Object>(builder.value)) continue;
                auto& bObj=std::get<Json::Object>(builder.value);
                auto optIt=bObj.find("options");
                if(optIt==bObj.end() || !std::holds_alternative<Json::Array>(optIt->second.value)) continue;
                Json::Array unseen;
                for(const auto& option:std::get<Json::Array>(optIt->second.value)) {
                    if(!option.has("item") || !option.has("name")) continue;
                    const int item=option.at("item").integer();
                    if(loggedOptionItems.insert(item).second) {
                        Json entry=Json::object(); entry["item"]=item; entry["name"]=option.at("name");
                        unseen.push_back(std::move(entry));
                    }
                }
                if(unseen.empty()) bObj.erase(optIt);
                else optIt->second=Json(std::move(unseen));
            }
        }
        return out;
    }
    Json compactTraceState(const Json& value) {
        if(!versus) return compactTraceSeat(value);
        Json out=value;
        if(out.has("seats") && std::holds_alternative<Json::Array>(out["seats"].value)) {
            auto& seats=std::get<Json::Array>(out["seats"].value);
            if(seats.size()>=1) seats[0]=compactTraceSeat(seats[0]);
            if(seats.size()>=2 && opponent) seats[1]=opponent->compactTraceSeat(seats[1]);
        }
        return out;
    }
    void writeRecord(const char* kind,const Json& value,unsigned recordTurn) {
        const bool isState=std::strcmp(kind,"state")==0 || std::strcmp(kind,"end")==0 || std::strcmp(kind,"disconnect")==0;
        const Json payload=isState ? compactTraceState(value) : value;
        if(std::strcmp(kind,"state")==0 && payload.has("cycle")) {
            hasLoggedState=true;
            lastLoggedStateCycle=Uint32(payload.at("cycle").integer());
        }
        auto append=[&](const std::string& event,const std::string& id,const Json& data) {
            Json r=Json::object(); r["kind"]=event; r["game_id"]=id; r["turn_id"]=recordTurn; r["data"]=data;
            if(versus) r["match_id"]=gameID;
            log<<r.dump()<<'\n';
        };
        append(kind,gameID,payload);
        if(versus && payload.has("seats")) for(const auto& seat:payload.at("seats").items()) {
            const int id=seat.at("house").integer();
            append(std::string("seat_")+kind,gameID+"-h"+std::to_string(id),seat);
        }
        log.flush(); if(!log) throw std::runtime_error("turn log write failed");
    }
    void flushPendingTrace() {
        if(!hasPendingTraceState) return;
        hasPendingTraceState=false;
        Json pending=std::move(pendingTraceState);
        pendingTraceState=Json();
        writeRecord("state",pending,pendingTraceTurn);
    }
    void record(const char* kind,const Json& value) {
        writeRecord(kind,value,turn);
    }
    // A line in the spectator's chat panel with the item's sidebar picture; display only, never game state.
    Json announce(const Json& request) {
        std::string text;
        for(const unsigned char c:request.at("text").text()) if(c<128) text+=char(c<32 || c==127 ? ' ' : c);
        if(text.empty() || text.size()>480) throw std::runtime_error("announce text must be 1..480 ASCII characters");
        const int item=request.has("item") ? request.at("item").integer() : 0;
        Json row=Json::object(); row["text"]=text; row["item"]=item; row["cycle"]=game.getGameCycleCount();
        record("announce",row);
        bool shown=false;
        // A game seat speaks to the people watching it or playing on its team, never to its opponents.
        if(!HeadlessAssets::enabled() && pGFXManager
           && (!seatOptions.hosted || game.isObserving() || (pLocalHouse && pLocalHouse->getTeamID()==house.getTeamID()))) {
            auto& chat=game.getGameInterface().getChatManager();
            const std::string line=seatOptions.hosted ? seatOptions.label+": "+text : text;
            if(SDL_Texture* picture=pGFXManager->getTinyPicture(tinyPictureFor(item))) chat.addHintMessage(line,picture);
            else chat.addChatMessage(seatOptions.label,text);
            shown=true;
        }
        Json response=Json::object(); response["game_id"]=gameID; response["turn_id"]=turn;
        response["announced"]=true; response["shown"]=shown;
        return response;
    }
    // Real time: each snapshot gets its own turn id; orders name the snapshot they were planned on
    // and apply at the cycle they arrive. The receipt keeps both cycles for a lockstep replay.
    Json realtimeRequest(const std::string& method, const Json& request, unsigned requested, const std::string& fingerprint) {
        if(method=="advance") throw std::runtime_error("the game runs in real time; it does not advance on request");
        const Uint32 cycle=game.getGameCycleCount();
        if(method=="get_state") {
            if(requested!=turn) throw std::runtime_error("stale or future turn_id");
            bool peek=false;
            if(request.has("peek")) {
                const bool* flag=std::get_if<bool>(&request.at("peek").value);
                if(!flag) throw std::runtime_error("peek must be true or false");
                peek=*flag;
            }
            ++turn; snapshotCycles[turn]=cycle;
            Json response=state(informedRevision>1 && !peek);
            if(peek) {
                // A peek leaves the alert window open for the next full snapshot.
                Json row=Json::object(); row["cycle"]=cycle; row["seconds"]=response.at("seconds"); record("peek",row);
            } else {
                record("state",response); prepareAdvance(false);
            }
            return response;
        }
        const auto snapshot=snapshotCycles.find(requested);
        if(snapshot==snapshotCycles.end()) throw std::runtime_error("unknown snapshot turn_id");
        if(hasEnded()) throw std::runtime_error("game has ended");
        const auto& orders=request.at("orders").items();
        if(orders.size()>64) throw std::runtime_error("maximum 64 orders per turn");
        Json response=Json::object(); response["game_id"]=gameID; response["turn_id"]=requested;
        response["results"]=applyOrders(orders);
        response["snapshot_cycle"]=snapshot->second; response["applied_cycle"]=cycle;
        response["lag_cycles"]=cycle-snapshot->second;
        submitted[requested]={fingerprint,response}; record("orders",request); record("results",response); return response;
    }
    void disconnect() { ended=true; if(opponent) opponent->ended=true; hasPendingTraceState=false; record("disconnect",state()); }
    // Cycles run on the wall clock; requests are served between cycles. Nothing the clock
    // measures reaches the game: it only decides when the next cycle runs.
    template<class Serve> void runRealtime(int in, Serve&& serve) {
#ifdef _WIN32
        (void)in; (void)serve;
        throw std::runtime_error("the scenario agent transport needs macOS or Linux");
#else
        const int flags=fcntl(in,F_GETFL);
        if(flags<0 || fcntl(in,F_SETFL,flags|O_NONBLOCK)<0)
            throw std::runtime_error(std::string("agent transport: ")+std::strerror(errno));
        using Clock=std::chrono::steady_clock;
        const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double,std::milli>(GAMESPEED_DEFAULT/realtime));
        auto next=Clock::now()+period;
        std::string pending;
        std::vector<char> buffer(65536);
        bool open=true, finalFrame=false;
        while(!ended) {
            while(open) {
                const ssize_t got=::read(in,buffer.data(),buffer.size());
                if(got>0) { pending.append(buffer.data(),size_t(got)); continue; }
                if(got==0) open=false;
                else if(errno==EINTR) continue;
                else if(errno!=EAGAIN && errno!=EWOULDBLOCK)
                    throw std::runtime_error(std::string("agent transport read failed: ")+std::strerror(errno));
                break;
            }
            size_t start=0;
            for(size_t end;!ended && (end=pending.find('\n',start))!=std::string::npos;start=end+1) {
                if(end-start>65536) throw std::runtime_error("agent request exceeds 64 KiB");
                serve(pending.substr(start,end-start));
            }
            pending.erase(0,start);
            if(ended) break;
            if(pending.size()>65536) throw std::runtime_error("agent request exceeds 64 KiB");
            if(!open) {
                if(!pending.empty()) serve(pending);
                if(!ended) disconnect();
                break;
            }
            const auto now=Clock::now();
            if(!hasEnded()) {
                if(now-next>period*10) next=now;  // The machine cannot keep up: run slower, never burst.
                for(int step=0;step<10 && next<=now && !hasEnded();++step) {
                    game.updateGameState(); observe(); recordVideo(); next+=period;
                }
            } else if(!finalFrame) {
                recordVideo(true); finalFrame=true;
            }
            int wait=100;
            if(!hasEnded()) {
                const auto left=std::chrono::ceil<std::chrono::milliseconds>(next-Clock::now()).count();
                wait=int(std::min<long long>(100,std::max<long long>(0,left)));
            }
            pollfd ready{in,POLLIN,0};
            if(::poll(&ready,1,wait)<0 && errno!=EINTR)
                throw std::runtime_error(std::string("agent transport poll failed: ")+std::strerror(errno));
        }
#endif
    }
public:
    Session(Game& g, HOUSETYPE id, Uint32 end, const Options& options, bool secondary=false)
        :game(g),house(*g.getHouse(id)),auditRegistration(&house,this),seatOptions(options),endCycle(end) {
        gameID=options.gameID.empty() ? std::to_string(g.getGameInitSettings().getRandomSeed()) : options.gameID;
        preset=secondary ? options.opponentPreset : options.preset;
        scriptedRusher=preset=="scripted-rusher";
        if(options.cohortUnits) {
            if(!scriptedRusher) throw std::runtime_error("fixed cohorts require the six/ten-unit research-only preset");
            scriptedCohortUnits=options.cohortUnits;
        }
        if(observer || scriptedCohortUnits) {
            if(!game.isObserving() || pLocalHouse || !pLocalPlayer || pLocalPlayer->getHouse())
                throw std::runtime_error("observer seats need the houseless local observer");
        } else if(!options.hosted && (!pLocalPlayer || pLocalPlayer->getHouse()!=&house)) {
            throw std::runtime_error("agent seat needs the local human house");
        }
        // A game seat's partner is its own llmAgent QuantBot.
        for(const auto& p:house.getPlayerList()) if(auto* bot=dynamic_cast<QuantBot*>(p.get()))
            if(!options.hosted || (!partner && isAgentClass(bot->getPlayerclass()))) partner=bot;
        if(!partner) throw std::runtime_error("agent seat needs its QuantBot partner");
        agentBuild=preset=="builder" || (scriptedRusher && !scriptedCohortUnits);
        informedRevision=options.informed; informed=informedRevision>0;
        fighterPartner=partner->fighterOnly() && observer && agentBuild && !scriptedRusher && !versus && !secondary && !options.hosted;
        if(informed && (versus || secondary || (!observer && !options.hosted) || scriptedRusher || !agentBuild))
            throw std::runtime_error("informed army directives need the single observer builder seat");
        if(lossOnLastBuilding && (versus || secondary)) throw std::runtime_error("the last-building loss rule needs a single seat");
        if(realtime>0 && (versus || informedRevision==1 || secondary))
            throw std::runtime_error("real time needs a single builder seat with plain or informed-v2 orders");
        realtimeSeat=agentBuild && realtime>0;
        if(scriptedRusher && (secondary || observer || (!scriptedCohortUnits && !dynamic_cast<HumanPlayer*>(pLocalPlayer))
                || creditFloor!=0 || !game.getGameInitSettings().getGameOptions().fogOfWar))
            throw std::runtime_error("scripted-rusher needs its explicit research controller, fog and zero credit floor");
        if(scriptedCohortUnits) {
            for(const auto* unit:unitList)
                if(unit->getItemID()==Unit_MCV && unit->getOwner()==&house)
                    scriptedCohortOrigin=unit->getLocation();
            if(scriptedCohortOrigin.isInvalid())
                throw std::runtime_error("fixed cohort fixture needs the actor's original MCV");
        }
        beginMetrics();
        for(int i=ItemID_FirstID;i<Num_ItemID;++i) {
            lossBaseline[i]=initialLosses[i]=house.getNumLostItems(i);
            builtBaseline[i]=house.getNumBuiltItems(i);
            removedLossCounters[i]=house.getNumLostItems(i);
        }
        // The house's Concrete first switch (on in the game) follows the seat's option, so a seat
        // without it plans exactly as seats did before. A game seat keeps its player's switch.
        if(!options.hosted) house.setConcreteFirstEnabled(options.concreteFirst);
        observe(true); alert("ready");
        if(versus && !secondary) opponent=std::make_unique<Session>(game,opponentHouse(id),end,options,true);
    }
    ~Session() {
        if(video) {
            std::fclose(video);
            SDL_Log("AGENT_SEAT_VIDEO: width=%d height=%d frames=%u stride_cycles=%u",
                    videoWidth,videoHeight,videoFrames,videoStrideCycles);
        }
        // AuditRegistration unregisters each house before the game is destroyed.
    }
    Json request(const Json& request) {
        if(request.at("schema").integer()!=1) throw std::runtime_error("unsupported schema");
        const std::string method=request.at("method").text();
        if(request.at("game_id").text()!=gameID) throw std::runtime_error("wrong game_id");
        int requested=request.at("turn_id").integer();
        if(requested<0) throw std::runtime_error("invalid turn_id");
        if(method=="announce") return announce(request);
        const std::string fingerprint=method=="advance" || method=="send_orders" ? request.dump() : std::string();
        if(method=="advance" && advanced.count(unsigned(requested))) {
            const auto& receipt=advanced.at(unsigned(requested));
            if(receipt.first!=fingerprint) throw std::runtime_error("turn already advanced with different arguments");
            return receipt.second;
        }
        if(method=="send_orders" && request.has("batch")) {
            // Informed seat only: corrected orders for the same paused turn, after the first batch.
            const int batch=request.at("batch").integer();
            if(!informed) throw std::runtime_error("follow-up order batches belong to the informed benchmark seat");
            if(batch<1 || batch>8) throw std::runtime_error("batch must be 1..8");
            const std::pair<unsigned,unsigned> key{unsigned(requested),unsigned(batch)};
            if(auto it=followups.find(key); it!=followups.end()) {
                if(it->second.first!=fingerprint) throw std::runtime_error("follow-up batch already submitted with different orders");
                return it->second.second;
            }
            if(unsigned(requested)!=turn) throw std::runtime_error("stale or future turn_id");
            if(!submitted.count(turn)) throw std::runtime_error("a follow-up batch needs this turn's first orders");
            if(batch>1 && !followups.count({turn,unsigned(batch-1)})) throw std::runtime_error("follow-up batches must be sequential");
            const auto& orders=request.at("orders").items();
            if(orders.size()>64) throw std::runtime_error("maximum 64 orders per turn");
            Json response=Json::object(); response["game_id"]=gameID; response["turn_id"]=turn; response["batch"]=batch;
            response["results"]=applyOrders(orders);
            followups[key]={fingerprint,response}; flushPendingTrace(); record("orders",request); record("results",response); trimReceipts(); return response;
        }
        if(method=="send_orders" && submitted.count(unsigned(requested))) {
            const auto& receipt=submitted.at(unsigned(requested));
            if(receipt.first!=fingerprint) throw std::runtime_error("orders already submitted for this turn");
            return receipt.second;
        }
        if(realtime>0 && (method=="get_state" || method=="send_orders" || method=="advance"))
            return realtimeRequest(method,request,unsigned(requested),fingerprint);
        if(unsigned(requested)!=turn) throw std::runtime_error("stale or future turn_id");
        if(method=="get_state") { Json response=state(); hasPendingTraceState=false; record("state",response); return response; }
        if(method=="get_sites") {
            if(!agentBuild) throw std::runtime_error("site search belongs to a builder seat");
            const int limit=request.has("limit") ? request.at("limit").integer() : 8;
            const int radius=request.has("radius") ? request.at("radius").integer() : 24;
            if(limit<1 || limit>24) throw std::runtime_error("limit must be 1..24");
            if(radius<0 || radius>64) throw std::runtime_error("radius must be 0..64");
            Json response=Json::object(), rows=Json::array();
            Coord near;
            const auto row=[&](Coord p) {
                Json r=Json::object(); r["at"]=point(p); r["distance"]=std::max(std::abs(p.x-near.x),std::abs(p.y-near.y));
                return r;
            };
            if(request.has("unit")) {
                const int id=request.at("unit").integer();
                const auto* mcv=id<0 ? nullptr : dynamic_cast<const MCV*>(game.getObjectManager().getObject(Uint32(id)));
                if(!mcv || mcv->getOwner()!=&house) throw std::runtime_error("unit is not an owned MCV");
                near=request.has("near") ? coordinate(request.at("near")) : mcv->getLocation();
                for(const Coord p:siteSearch(near,getStructureSize(Structure_ConstructionYard),radius,size_t(limit),
                                             [&](Coord p) { return deploySite(mcv,p); })) rows.push(row(p));
                response["unit"]=id; response["item"]=int(Structure_ConstructionYard);
            } else {
                const int id=request.at("builder").integer(), item=request.at("item").integer();
                const auto* yard=id<0 ? nullptr : dynamic_cast<const ConstructionYard*>(game.getObjectManager().getObject(Uint32(id)));
                if(!yard || yard->getOwner()!=&house || !yard->isActive()) throw std::runtime_error("builder is not an active owned Construction Yard");
                if(!isStructure(item)) throw std::runtime_error("item must be a building");
                near=request.has("near") ? coordinate(request.at("near")) : yard->getLocation();
                const Coord size=getStructureSize(item);
                const std::vector<int>* spice=RefineryPlacement::refinery(item) ? &spiceDistances() : nullptr;
                for(const Coord p:siteSearch(near,size,radius,size_t(limit),[&](Coord p) { return site(yard,Uint32(item),p); })) {
                    Json r=row(p);
                    if(spice) {
                        int nearest=INT_MAX;
                        for(int y=p.y;y<p.y+size.y;++y) for(int x=p.x;x<p.x+size.x;++x)
                            nearest=std::min(nearest,(*spice)[size_t(y)*currentGameMap->getSizeX()+x]);
                        r["spice_distance"]=nearest==INT_MAX ? Json() : Json(nearest);
                    }
                    rows.push(std::move(r));
                }
                response["builder"]=id; response["item"]=item;
            }
            response["near"]=point(near); response["sites"]=std::move(rows); return response;
        }
        if(method=="get_tiles") {
            const Coord centre=coordinate(request.at("at"));
            const int radius=request.has("radius") ? request.at("radius").integer() : 8;
            if(radius<1 || radius>16) throw std::runtime_error("radius must be 1..16");
            if(!currentGameMap->tileExists(centre.x,centre.y)) throw std::runtime_error("at is outside the map");
            const int x0=std::max(0,centre.x-radius), y0=std::max(0,centre.y-radius);
            const int x1=std::min(currentGameMap->getSizeX()-1,centre.x+radius), y1=std::min(currentGameMap->getSizeY()-1,centre.y+radius);
            Json rows=Json::array();
            for(int y=y0;y<=y1;++y) {
                std::string line;
                for(int x=x0;x<=x1;++x) line+=tileGlyph(currentGameMap->getTile(x,y));
                rows.push(std::move(line));
            }
            Json response=Json::object(); response["origin"]=point(Coord(x0,y0)); response["rows"]=std::move(rows);
            return response;
        }
        if(method=="get_capabilities") {
            Json response=Json::object(); response["advance_cycles_max"]=MILLI2CYCLES(300000);
            response["plan_building_sites"]=game.getGameInitSettings().getGameOptions().planBuildingSites;
            response["quantbot_ai_plan_building"]=getQuantBotConfig().force.aiPlanBuilding;
            if(agentBuild) response["site_search"]=true;
            response["tiles"]=true;
            if(fighterPartner) response["unit_orders"]=Json::Array{"move","return","deploy_at"};
            response["game_id"]=gameID; response["turn_id"]=turn;
            if(versus) { response["mode"]="versus"; response["orders_per_seat_max"]=64; }
            if(seatOptions.hosted) { response["hosted"]=true; response["game_speed_ms"]=game.getGameSpeed(); response["version"]=VERSION; }
            if(realtime>0) response["realtime_speed"]=seatOptions.hosted ? GAMESPEED_DEFAULT/double(game.getGameSpeed()) : realtime;
            return response;
        }
        if(method=="send_orders") {
            Json response=Json::object(); response["game_id"]=gameID; response["turn_id"]=turn;
            if(versus) {
                const auto& packets=request.at("seats").items();
                if(packets.size()!=2) throw std::runtime_error("send_orders must include exactly both seats");
                std::array<const Json::Array*,2> batches{};
                std::array<Session*,2> sessions{this,opponent.get()};
                // Validate the complete packet, including both order arrays, before any
                // metrics, command, refund or reservation can mutate either seat.
                for(const auto& packet:packets) {
                    const int id=packet.at("house").integer();
                    const int index=id==int(house.getHouseID()) ? 0 : id==int(opponent->house.getHouseID()) ? 1 : -1;
                    if(index<0 || batches[index]) throw std::runtime_error("unknown or duplicate seat house");
                    const auto& orders=packet.at("orders").items();
                    validateOrders(orders); batches[index]=&orders;
                }
                if(hasEnded()) throw std::runtime_error("game has ended");
                for(auto* session:sessions) session->beginMetrics();
                std::array<Json,2> results{Json::array(),Json::array()};
                Json applicationOrder=Json::array(), receipts=Json::array();
                for(unsigned n=0;n<2;++n) {
                    const unsigned index=(submissions+n)%2;
                    applicationOrder.push(int(sessions[index]->house.getHouseID()));
                    results[index]=sessions[index]->applyOrders(*batches[index]);
                }
                for(unsigned n=0;n<2;++n) {
                    Json receipt=Json::object(); receipt["house"]=int(sessions[n]->house.getHouseID());
                    receipt["results"]=std::move(results[n]); receipts.push(std::move(receipt));
                }
                response["application_order"]=std::move(applicationOrder); response["seats"]=std::move(receipts);
                response["application_round"]=submissions;
            } else {
                const auto& orders=request.at("orders").items();
                if(orders.size()>64) throw std::runtime_error("maximum 64 orders per turn");
                beginMetrics(); response["results"]=applyOrders(orders);
            }
            submitted[turn]={fingerprint,response}; ++submissions; flushPendingTrace(); record("orders",request); record("results",response); trimReceipts(); return response;
        }
        if(method=="advance") {
            if(hasEnded() && !watching) throw std::runtime_error("game has ended");
            int seconds=request.has("seconds") ? request.at("seconds").integer() : 30;
            if(seconds<1 || seconds>300) throw std::runtime_error("seconds must be 1..300");
            Uint32 span=MILLI2CYCLES(seconds*1000);
            if(request.has("cycles")) {
                if(request.has("seconds")) throw std::runtime_error("choose seconds or cycles, not both");
                int cycles=request.at("cycles").integer();
                if(cycles<1 || cycles>int(MILLI2CYCLES(300000))) throw std::runtime_error("cycles outside 1..five minutes");
                span=Uint32(cycles);
            }
            if(!watching) prepareAdvance(submitted.count(turn));
            if(opponent) opponent->prepareAdvance(submitted.count(turn));
            const Uint32 until=std::min(endCycle,game.getGameCycleCount()+span);
            if(watching) {
                const int thought=request.has("thinking") ? request.at("thinking").integer() : 0;
                watchSay(thought>0 ? fmt::sprintf(_("%s is thinking (%d s)"),seatOptions.watch,thought) : "Dune Bench: "+seatOptions.watch);
            }
            while(!hasEnded() && game.getGameCycleCount()<until) {
                if(watching) liveCycle();
                else { game.updateGameState(); observe(); }
                if(opponent) opponent->observe();
                recordVideo();
                if(!alerts.items().empty() || (opponent && !opponent->alerts.items().empty())) break;
            }
            ++turn; if(opponent) opponent->turn=turn;
            Json response=state(); advanced[unsigned(requested)]={fingerprint,response}; trimReceipts();
            if(watching) prepareAdvance(false);  // What happens before the next request belongs to its answer.
            const Uint32 nowCycle=game.getGameCycleCount();
            if(!hasLoggedState || turn==0 || hasEnded() || realtime>0
               || nowCycle-lastLoggedStateCycle>=kTraceStateIntervalCycles) {
                hasPendingTraceState=false;
                record("state",response);
            } else {
                hasPendingTraceState=true;
                pendingTraceState=response;
                pendingTraceTurn=turn;
            }
            return response;
        }
        if(method=="end_game") {
            recordVideo(true); ended=true; if(opponent) opponent->ended=true;
            hasPendingTraceState=false;
            Json response=state(); record("end",response); return response;
        }
        if(method=="get_catalog") {
            // The informed seat's brief and a hosted seat's game pages (rules, tech trees, weapons).
            if(!informed && !seatOptions.hosted) throw std::runtime_error("the catalog belongs to informed and hosted seats");
            return catalog();
        }
        throw std::runtime_error("unknown method");
    }
    // A paused match over a loopback connection: the port and token go to the endpoint file, the
    // client connects within a minute and then takes its turns for as long as it likes. When the
    // person watching closes the window, the file "closed" tells the client that nothing failed.
    void runConnected() {
        System::Channel channel;
        try { serveConnected(channel); }
        catch(const WatchClosed&) {
            std::ofstream("closed")<<game.getGameCycleCount()<<'\n';
            disconnect();
        }
    }
    void serveConnected(System::Channel& channel) {
        std::string inbox, outbox;
        const std::string partial=seatOptions.endpoint+".tmp";
        std::ofstream endpoint(partial,std::ios::trunc);
        endpoint<<channel.port()<<' '<<channel.token()<<'\n';
        endpoint.close();
        if(!endpoint) throw std::runtime_error("cannot write the agent endpoint");
        std::filesystem::rename(partial,seatOptions.endpoint);
        log.open(seatOptions.logPath,std::ios::trunc);
        if(!log) throw std::runtime_error("cannot create agent turn log");
        const Json initial=state(); record("state",initial); outbox=initial.dump()+"\n";
        if(watching) watchStart();
        const Uint32 opened=SDL_GetTicks();
        Uint32 active=opened;
        while(!ended || !outbox.empty()) {
            const size_t held=inbox.size();
            const bool open=channel.receive(inbox) && channel.send(outbox);
            if(inbox.size()!=held) active=SDL_GetTicks();
            const size_t end=inbox.find('\n');
            if(end!=std::string::npos && !ended) {
                const std::string line=inbox.substr(0,end);
                inbox.erase(0,end+1);
                outbox+=answer(line).dump()+"\n";
                active=SDL_GetTicks();
                continue;
            }
            if(!open) { disconnect(); break; }
            if(inbox.size()>65536) throw std::runtime_error("agent request exceeds 64 KiB");
            if(!channel.connected() && SDL_GetTicks()-opened>60000) throw std::runtime_error("no agent connected");
            if(watching) {
                if(channel.connected() && !hasEnded()) liveCycle();
                else if(!watchFrame()) SDL_Delay(1);
            } else {
                // Prompt while requests follow each other, almost idle while the model thinks.
                SDL_Delay(SDL_GetTicks()-active<1000 ? 1 : 20);
            }
        }
        if(watching && ended) watchEnd();
    }
    void run() {
        if(!seatOptions.endpoint.empty()) { runConnected(); return; }
        const int in=seatOptions.readFD, out=seatOptions.writeFD;
#ifdef _WIN32
        // Scenario probes read and write inherited descriptors: macOS and Linux only.
        (void)out;
        throw std::runtime_error("the scenario agent transport needs macOS or Linux");
#else
        input.reset(fdopen(in,"r")); output.reset(fdopen(out,"w"));
#endif
        if(!input || !output) throw std::runtime_error("cannot open agent transport");
        log.open(seatOptions.logPath,std::ios::trunc);
        if(!log) throw std::runtime_error("cannot create agent turn log");
        auto emit=[&](const Json& value) { auto text=value.dump(); std::fwrite(text.data(),1,text.size(),output.get()); std::fputc('\n',output.get()); if(std::fflush(output.get())!=0) throw std::runtime_error("agent transport closed"); };
        if(!seatOptions.videoPath.empty()) {
            const char* path=seatOptions.videoPath.c_str();
            SDL_GetRendererOutputSize(renderer,&videoWidth,&videoHeight);
            if(videoWidth!=960 || videoHeight!=640)
                throw std::runtime_error("video capture requires the 960x640 viewport");
            videoPixels.resize(size_t(videoWidth)*videoHeight*4);
            video=std::fopen(path,"wb");
            if(!video) throw std::runtime_error("cannot open video encoder stream");
            for(const auto* building:structureList)
                if(building->getOwner()==&house && building->getItemID()==Structure_ConstructionYard) {
                    screenborder->setNewScreenCenter(building->getLocation()*TILESIZE); break;
                }
            recordVideo();
        }
        Json initial=state(); record("state",initial); emit(initial);
        auto serve=[&](const std::string& line) { emit(answer(line)); };
        if(realtime>0) {
            snapshotCycles[0]=game.getGameCycleCount(); prepareAdvance(false);
            runRealtime(in,serve);
            return;
        }
        while(!ended) {
            std::string line; int c;
            while((c=std::fgetc(input.get()))!=EOF && c!='\n') { if(line.size()>=65536) throw std::runtime_error("agent request exceeds 64 KiB"); line+=char(c); }
            if(c==EOF && line.empty()) { disconnect(); break; }
            serve(line);
        }
    }
    std::string result() const { return outcome(); }
    // A game seat (startSeats): the first state, as run() opens a real-time seat.
    Json begin() {
        log.open(seatOptions.logPath,std::ios::trunc);
        if(!log) throw std::runtime_error("cannot create agent turn log");
        Json initial=state(); record("state",initial);
        snapshotCycles[0]=game.getGameCycleCount(); prepareAdvance(false);
        return initial;
    }
    // One request line: its response, or the error it was rejected with.
    Json answer(const std::string& line) {
        try { return request(Json::parse(line)); }
        catch(const std::exception& error) {
            Json r=Json::object(); r["error"]=error.what(); r["game_id"]=gameID; r["turn_id"]=turn;
            record("rejected_request",r); return r;
        }
    }
    void observeCycle() { observe(); }
    bool closed() const { return ended; }          // end_game, or the bridge went away
    bool decided() const { return hasEnded(); }    // nothing is left for the seat to play
    void lost() { if(!ended) disconnect(); }
};
std::string run(Game& game,HOUSETYPE house,Uint32 end,const Options& options) {
    Session session(game,house,end,options); session.run(); return session.result();
}

std::uint64_t Access::worldDigest(Game& game) {
    const GameStateDigest::Digest lockstep = game.computeStateDigest();
    GameStateDigest::Hasher hash;
    hash.mixUint32(lockstep.gameCycle);
    hash.mixUint32(lockstep.randomSeed);
    hash.mixUint32(lockstep.objectCount);
    hash.mixUint64(lockstep.objectHash);
    hash.mixUint64(lockstep.houseHash);
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(static_cast<HOUSETYPE>(h));
        hash.mixUint8(house != nullptr ? 1 : 0);
        if (house == nullptr) continue;
        hash.mixInt64(static_cast<std::int64_t>(house->getStoredCredits().getRawValue()));
        hash.mixInt64(static_cast<std::int64_t>(house->getStartingCredits().getRawValue()));
        hash.mixInt64(static_cast<std::int64_t>(house->getCityCredits().getRawValue()));
    }
    game.getObjectManager().forEachObject([&](Uint32 objectID, const ObjectBase* object) {
        if (object == nullptr) return;
        hash.mixUint32(objectID);
        hash.mixInt64(static_cast<std::int64_t>(object->getRealX().getRawValue()));
        hash.mixInt64(static_cast<std::int64_t>(object->getRealY().getRawValue()));
        hash.mixInt64(static_cast<std::int64_t>(object->angle.getRawValue()));
        hash.mixInt32(object->getDestination().x);
        hash.mixInt32(object->getDestination().y);
        hash.mixUint32(object->target.getObjectID());
    });
    return hash.value();
}
std::uint64_t worldDigest(Game& game) { return Access::worldDigest(game); }

// ---- Dune Bench matches ----------------------------------------------------------------------
std::unique_ptr<Game> Access::startMatch(const GameInitSettings& init) {
    auto game=std::make_unique<Game>();
    currentGame=game.get();
    game->bReplay=true;     // Set up without a recording, an autosave or a match report.
    game->initGame(init);
    game->bReplay=false;
    game->initializeGameLoop();
    game->frameTiming.unitPhases=false;
    return game;
}
static std::string matchSetting(const char* name) {
    const char* value=std::getenv(name);
    return value ? value : "";
}
bool matchRequested() { return !matchSetting("AGENT_SEAT_ENDPOINT").empty(); }
bool matchWatched() { return matchRequested() && !matchSetting("AGENT_SEAT_WATCH").empty(); }
void playMatch() {
    const Options options=Options::fromEnvironment();
    if(options.preset=="scripted-rusher" || !options.observer || options.versus)
        throw std::runtime_error("a headless match needs the observer seat");
    if(!ModManager::instance().setActiveMod("vanilla")) throw std::runtime_error("the vanilla rules did not load");
    auto& rules=settings.gameOptions;
    rules=ModManager::instance().loadEffectiveGameOptions(rules);
    rules.garrisoningAndCapturing=false;
    rules.fogOfWar=matchSetting("AGENT_SEAT_FOG")=="1";
    rules.immortalHumanPlayer=false;
    if(options.preset=="builder") rules.planBuildingSites=true;
    if(const std::string file=matchSetting("AGENT_SEAT_GAME_OPTIONS"); !file.empty()) {
        const INIFile frozen(file);
        if(!frozen.hasSection("Game Options")) throw std::runtime_error("no [Game Options] in "+file);
        applyGameOptionsFromConfig(frozen,"Game Options",rules);
    }
    const auto sides=Match::parseSides(matchSetting("AGENT_SEAT_SIDES"));
    if(sides.empty()) throw std::runtime_error("a headless match needs its sides");
    bool constructionYardOnly=false;
    const std::string skirmishText=matchSetting("AGENT_SEAT_SKIRMISH");
    GameInitSettings init=[&] {
        if(!skirmishText.empty()) {
            const Match::Skirmish skirmish=Match::parseSkirmish(skirmishText,int(sides.size()));
            constructionYardOnly=skirmish.constructionYardOnly;
            return Match::makeSkirmishInit(skirmish,rules);
        }
        const std::string name=matchSetting("AGENT_SEAT_MAP");
        std::ifstream file(name,std::ios::binary);
        if(!file) throw std::runtime_error("cannot read the map "+name);
        const std::string contents((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());
        return GameInitSettings(name,contents,true,rules);
    }();
    init.setRandomSeed(Uint32(std::stoul(matchSetting("AGENT_SEAT_SEED"))));
    init.setLocalSpectator(true);
    init.setMultiplePlayersPerHouse(false);
    for(const auto& side:sides) {
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(side.house),side.team);
        info.addPlayerInfo({getHouseNameByNumber(static_cast<HOUSETYPE>(side.house)),side.playerClass});
        init.addHouseInfo(info);
    }
    {
        const GameActivity::Scope activity;  // macOS: full speed while another window covers a watched match.
        auto game=Access::startMatch(init);
        if(!game->isObserving()) throw std::runtime_error("the headless match has no observer");
        const Uint32 end=game->getGameCycleCount()+MILLI2CYCLES(std::stoi(matchSetting("AGENT_SEAT_MINUTES"))*60000);
        if(constructionYardOnly) Match::deployMcvs(*game);
        SDL_Log("Headless match: %s",run(*game,static_cast<HOUSETYPE>(std::stoi(matchSetting("AGENT_SEAT_HOUSE"))),end,options).c_str());
    }
    currentGame=nullptr; pLocalPlayer=nullptr; pLocalHouse=nullptr;
}

// ---- Game seats -------------------------------------------------------------------------------
// A house whose AI player is "llmAgent:<profile>" is a QuantBot (army, harvesters, defence) whose
// construction, production and research the profile's model plays through its bridge,
// <agent dir>/dunecity-agent.py play. The game never waits for the bridge: requests are served
// between frames while the game runs, and orders apply at the cycle they arrive. Nothing here
// enters a save or the lockstep; replays and network games never host a seat.

struct Config {
    std::string file, python, path;
    std::vector<Profile> profiles;
};
static std::string lowered(std::string text) {
    for(auto& c:text) c=char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
static bool validProfile(const Profile& profile) {
    if(profile.id.empty() || profile.id.size()>40 || profile.label.empty() || profile.label.size()>32) return false;
    for(const unsigned char c:profile.id) if(!std::isalnum(c) && c!='.' && c!='_' && c!='-') return false;
    for(const unsigned char c:profile.label) if(c<32 || c>126) return false;
    const std::string label=lowered(profile.label);
    return label!="quantbot" && label!="smartbot" && label!="ai player" && label!="campaign ai";
}
// Match dunecity-agent.py's default_effort for older profiles without an explicit effort.
static std::string profileEffort(const INIFile& ini, const std::string& section) {
    const auto provider=ini.getStringValue(section,"provider");
    if(provider=="ollama" || (provider=="command" && ini.getStringValue(section,"command").find("{effort}")==std::string::npos))
        return {};
    if(provider=="antigravity") {
        // agy rejects --effort on model ids that already specify it.
        const auto model=lowered(ini.getStringValue(section,"model"));
        if(model.find("orchestrator")!=std::string::npos) return {};
        for(const std::string suffix:{"-none","-low","-medium","-high","-xhigh","-max"})
            if(model.size()>=suffix.size() && model.compare(model.size()-suffix.size(),suffix.size(),suffix)==0) return {};
    }
    const bool low=provider=="chatgpt" || provider=="claude" || provider=="codex" || provider=="omp" || provider=="command";
    return ini.getStringValue(section,"effort",low ? "low" : "auto");
}
// Dune City Agents.ini: [General] python and path, and one [Agent <id>] per profile.
static Config readConfig() {
    Config result;
    char tmp[FILENAME_MAX];
    fnkdat("Dune City Agents.ini",tmp,FILENAME_MAX,FNKDAT_USER|FNKDAT_CREAT);
    result.file=tmp;
    const INIFile ini(result.file);
    result.python=ini.getStringValue("General","python");
    result.path=ini.getStringValue("General","path");
    std::set<std::string> labels;
    for(auto section=ini.begin();section!=ini.end();++section) {
        const std::string name=section->getSectionName();
        if(name.size()<7 || lowered(name.substr(0,6))!="agent ") continue;
        Profile profile{name.substr(6),ini.getStringValue(name,"label"),profileEffort(ini,name)};
        if(!validProfile(profile) || !labels.insert(lowered(profile.label)).second) {
            SDL_Log("Agent seat: skipping [%s] in %s: it needs an id of letters, digits, '.', '_' or '-'"
                    " and its own label of 1..32 characters", name.c_str(), result.file.c_str());
            continue;
        }
        result.profiles.push_back(std::move(profile));
    }
    return result;
}
// Read on first use and again by reloadProfiles().
static Config& storedConfig() {
    static Config stored=readConfig();
    return stored;
}
static const Config& config() { return storedConfig(); }
const std::vector<Profile>& profiles() { return config().profiles; }
void reloadProfiles() { storedConfig()=readConfig(); }
static const Profile* profileOf(const Player& player, std::string* effort=nullptr) {
    const std::string playerclass=player.getPlayerclass();
    if(!isAgentClass(playerclass)) return nullptr;
    const auto start=playerclass.find(':')+1, end=playerclass.find(':',start);
    const auto id=playerclass.substr(start,end-start);
    for(const auto& profile:profiles()) if(profile.id==id) {
        if(effort) *effort=end==std::string::npos ? profile.effort : playerclass.substr(end+1);
        return &profile;
    }
    return nullptr;
}
bool hostsAgents(const Game& game) {
    if(game.isReplay() || pNetworkManager) return false;
    for(int h=0;h<NUM_HOUSES;++h) if(const House* house=game.getHouse(h))
        for(const auto& player:house->getPlayerList()) if(profileOf(*player)) return true;
    return false;
}

// Changes to the game's environment for the bridge and the harness: the configured PATH (an app
// opened from the Finder has only the system's), Python unbuffered, in UTF-8 and without bytecode
// files, and none of the game's own library or Python overrides.
static System::Environment bridgeEnvironment(const std::string& path) {
    System::Environment environment;
    if(!path.empty()) environment.set.emplace_back("PATH",path);
#ifndef _WIN32
    else if(!std::getenv("PATH")) environment.set.emplace_back("PATH","/usr/bin:/bin:/usr/sbin:/sbin");
#endif
    environment.set.insert(environment.set.end(),{{"PYTHONDONTWRITEBYTECODE","1"},{"PYTHONUNBUFFERED","1"},{"PYTHONUTF8","1"}});
    environment.remove={"PYTHONHOME","PYTHONPATH","LD_LIBRARY_PATH","LD_PRELOAD"};
    return environment;
}
// <user dir>/agent-games/<local time>-<house>-<profile>, new for each seat.
static std::string resultsDirectory(const std::string& houseName, const std::string& profile) {
    char tmp[FILENAME_MAX];
    fnkdat("agent-games",tmp,FILENAME_MAX,FNKDAT_USER|FNKDAT_CREAT);
    const std::string root=tmp;
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::u8path(root),error);
    if(error) throw std::runtime_error("cannot create "+root+": "+error.message());
    char stamp[32]; const std::time_t now=std::time(nullptr); std::tm local{};
#ifdef _WIN32
    localtime_s(&local,&now);
#else
    localtime_r(&now,&local);
#endif
    std::strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",&local);
    const std::string base=root+"/"+stamp+"-"+houseName+"-"+profile;
    for(int attempt=1;;++attempt) {
        const std::string directory=attempt==1 ? base : base+"-"+std::to_string(attempt);
        if(std::filesystem::create_directory(std::filesystem::u8path(directory),error)) return directory;
        if(error || attempt==100) throw std::runtime_error("cannot create "+directory+(error ? ": "+error.message() : std::string()));
    }
}
static std::string agentDirectory() {
    if(const char* directory=std::getenv("DUNECITY_AGENT_DIR"); directory && *directory) return directory;
    std::string data=getDuneLegacyDataDir();
    if(!data.empty() && data.back()!='/' && data.back()!='\\') data+='/';
    return data+"agent";
}
// <python> -B <agent dir>/dunecity-agent.py <command> --config <Dune City Agents.ini>: the
// configured python, else the system's (Windows: the one the game ships in <agent dir>/python).
static std::vector<std::string> harnessArguments(const std::string& command) {
    const Config& settings=config();
    const std::string agent=agentDirectory();
#ifdef _WIN32
    const std::string python=settings.python.empty() ? agent+"/python/python.exe" : settings.python;
#else
    const std::string python=settings.python.empty() ? "/usr/bin/python3" : settings.python;
#endif
    return {python,"-B","-u","-X","utf8",agent+"/dunecity-agent.py",command,"--config",settings.file};
}
static void tell(Game& game, const std::string& text) {
    SDL_Log("Agent seat: %s",text.c_str());
    if(!HeadlessAssets::enabled() && pGFXManager) game.getGameInterface().getChatManager().addInfoMessage(text);
}

struct Bridge {
    std::string label, results;
    std::unique_ptr<Session> session;
    System::Process process;
    std::unique_ptr<System::Channel> channel;  // the bridge's requests in, the game's responses out
    std::string inbox, outbox, failure;
};
static std::vector<std::unique_ptr<Bridge>> bridges;

// Close the connection. The bridge writes its report and then asks its AI one last question, for its notes
// and its remarks about the interface (agent_seat_notes.py): up to twelve minutes when every answer takes as
// long as it may. Then its process group is asked to stop, and a minute later killed (Windows: its job).
static void release(Bridge& bridge) {
    bridge.session.reset();  // QuantBot builds for the house again.
    bridge.channel.reset();
    bridge.process.stopLater(13*60*1000,14*60*1000);
}

static void startSeat(Game& game, House& house, const Profile& profile, const std::string& effort) {
    const auto houseID=static_cast<HOUSETYPE>(house.getHouseID());
    const std::string houseName=getHouseNameByNumber(houseID);
    auto bridge=std::make_unique<Bridge>();
    bridge->label=profile.label;
    bridge->results=resultsDirectory(houseName,profile.id);
    Options options;
    options.hosted=true; options.preset="builder"; options.label=profile.label; options.informed=2;
    options.realtime=GAMESPEED_DEFAULT/double(game.getGameSpeed());
    options.gameID=std::to_string(game.getGameInitSettings().getRandomSeed())+"-h"+std::to_string(house.getHouseID());
    options.logPath=bridge->results+"/agent-turns.jsonl";
    bridge->session=std::make_unique<Session>(game,houseID,UINT32_MAX,options);
    bridge->outbox=bridge->session->begin().dump()+"\n";
    // The bridge connects to 127.0.0.1:<port> and sends the token from its environment first.
    bridge->channel=std::make_unique<System::Channel>();
    std::vector<std::string> argv=harnessArguments("play");
    argv.insert(argv.end(),{"--profile",profile.id,"--house",houseName,"--game-id",options.gameID,
        "--results",bridge->results,"--port",std::to_string(bridge->channel->port())});
    if(!effort.empty()) argv.insert(argv.end(),{"--effort",effort});
    auto environment=bridgeEnvironment(config().path);
    environment.set.emplace_back("DUNECITY_AGENT_TOKEN",bridge->channel->token());
    bridge->process=System::Process::start(argv,environment,bridge->results,{},bridge->results+"/bridge.log");
    SDL_Log("Agent seat: %s plays %s; results in %s",profile.label.c_str(),houseName.c_str(),bridge->results.c_str());
    bridges.push_back(std::move(bridge));
}

void startSeats(Game& game) {
    if(!hostsAgents(game)) return;
    std::array<bool,NUM_HOUSES> seated{};
    bool planned=game.getGameInitSettings().getGameOptions().planBuildingSites;
    for(int h=0;h<NUM_HOUSES;++h) {
        House* house=game.getHouse(h);
        if(!house) continue;
        for(const auto& player:house->getPlayerList()) {
            if(!isAgentClass(player->getPlayerclass())) continue;
            std::string effort;
            const Profile* profile=profileOf(*player,&effort);
            if(!profile) {
                tell(game,player->getPlayername()+" has no profile in Dune City Agents.ini; QuantBot plays it");
                continue;
            }
            if(seated[h]) {
                tell(game,profile->label+" cannot share a house with another agent; QuantBot plays it");
                continue;
            }
            seated[h]=true;
            if(!planned) {
                // The agents place every building through planned sites.
                Access::planBuildingSites(game); planned=true;
                tell(game,"Plan Building Sites is on for this game: the agents need it");
            }
            try { startSeat(game,*house,*profile,effort); }
            catch(const std::exception& error) {
                tell(game,profile->label+" did not start ("+error.what()+"); QuantBot plays it");
            }
        }
    }
}

void stopSeats() {
    for(auto& bridge:bridges) release(*bridge);
    bridges.clear();
}

void afterCycle(Game&) {
    for(auto& bridge:bridges) {
        if(!bridge->session || bridge->session->closed() || !bridge->failure.empty()) continue;
        try { bridge->session->observeCycle(); }
        catch(const std::exception& error) { bridge->failure=error.what(); }
    }
}

// One frame of one bridge: read what it sent, answer complete requests while the game runs,
// write what the connection takes. True when the seat stops, with the reason when it failed.
static bool pump(const Game& game, Bridge& bridge, std::string& reason) {
    if(!bridge.failure.empty()) { reason=bridge.failure; return true; }
    bool open=bridge.channel->receive(bridge.inbox);
    if(bridge.inbox.size()>(1u<<20)) throw std::runtime_error("the bridge sent too much");
    if(!game.isGamePaused()) {
        size_t start=0;
        for(size_t end;!bridge.session->closed() && (end=bridge.inbox.find('\n',start))!=std::string::npos;start=end+1) {
            if(end-start>65536) throw std::runtime_error("agent request exceeds 64 KiB");
            bridge.outbox+=bridge.session->answer(bridge.inbox.substr(start,end-start)).dump(); bridge.outbox+='\n';
        }
        bridge.inbox.erase(0,start);
    }
    const size_t partial=bridge.inbox.size()-(bridge.inbox.rfind('\n')==std::string::npos ? 0 : bridge.inbox.rfind('\n')+1);
    if(partial>65536) throw std::runtime_error("agent request exceeds 64 KiB");
    if(!bridge.channel->send(bridge.outbox)) { open=false; bridge.outbox.clear(); }  // the bridge has gone
    const bool exited=bridge.process.exited();
    if(bridge.session->closed()) return bridge.outbox.empty();  // end_game answered
    if(!open || exited) {
        bridge.session->lost();
        reason=exited && bridge.process.exitCode()!=0 ? "its bridge "+bridge.process.ending() : "its bridge closed the connection";
        return true;
    }
    return false;
}

void serviceFrame(Game& game) {
    for(auto it=bridges.begin();it!=bridges.end();) {
        Bridge& bridge=**it;
        std::string reason;
        bool stop;
        try { stop=pump(game,bridge,reason); }
        catch(const std::exception& error) { stop=true; reason=error.what(); }
        if(!stop) { ++it; continue; }
        const bool decided=bridge.session && bridge.session->decided();
        SDL_Log("Agent seat: %s stopped%s%s; results in %s",bridge.label.c_str(),reason.empty() ? "" : ": ",
                reason.c_str(),bridge.results.c_str());
        release(bridge);
        if(!decided) tell(game,bridge.label+" stopped"+(reason.empty() ? std::string() : " ("+reason+")")+"; QuantBot plays on");
        it=bridges.erase(it);
    }
}

// ---- Harness calls ----------------------------------------------------------------------------
// The AI Models screen's commands (list, models, add, test and remove, each --json): one run of the
// harness per call, read between frames so the menu never waits for it.

HarnessCall::HarnessCall(const std::string& command, const std::vector<std::string>& arguments, const std::string& input) {
    try {
        std::vector<std::string> argv=harnessArguments(command);
        argv.insert(argv.end(),arguments.begin(),arguments.end());
        // The input (a typed API key) goes in before the harness starts: nothing is left to write
        // while it runs.
        process=System::Process::start(argv,bridgeEnvironment(config().path),{},input,{});
        outputOpen=errorsOpen=true;
    } catch(const std::exception& error) {
        errorsText=error.what(); exited=true;
    }
}
// Unfinished (the screen closed): terminate its process group, killed off the frame loop when it
// still runs after five seconds.
HarnessCall::~HarnessCall() { process.stopLater(0,5000); }
bool HarnessCall::poll() {
    if(outputOpen) {
        outputOpen=process.read(1,outputText);
        if(outputText.size()>(16u<<20)) outputText.resize(16u<<20);
    }
    if(errorsOpen) {
        errorsOpen=process.read(2,errorsText);
        if(errorsText.size()>(64u<<10)) errorsText.erase(0,errorsText.size()-(64u<<10));
    }
    if(!exited && process.exited()) { exited=true; exitTime=SDL_GetTicks(); exitStatus=process.exitCode(); }
    // A process the harness started and left running may hold its outputs open: two seconds
    // after the harness exited, what it printed is all there is.
    if(exited && SDL_GetTicks()-exitTime>=2000) closeOutput();
    return exited && !outputOpen && !errorsOpen;
}
void HarnessCall::closeOutput() {
    process.closeOutputs();
    outputOpen=errorsOpen=false;
}
} // namespace AgentSeat
