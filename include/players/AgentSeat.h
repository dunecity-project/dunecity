// The agent seat: a model plays one house's construction, production and research through a
// line-delimited JSON protocol while the house's QuantBot keeps its army, harvesters and defence.
// With "llmAgentFighter:<profile>" the player builds and the model decides when and where to attack.
// The game hosts a seat for each AI player whose class is "llmAgent:<profile>"; the profiles are
// the [Agent <id>] sections of "Dune City Agents.ini" in the user directory, written by the AI
// Models screen in Options or by the `dunecity-agent` command. The scenario harness drives a seat
// headless through scenarios/harness/campaign-balance-probe.inc. Desktop Windows, macOS and Linux
// only: elsewhere every hook is an inline no-op and no profile exists, so no agent entry is offered.
#pragma once
#include <DataTypes.h>
#include <players/AIRole.h>
#include <cstdint>
#include <string>
#include <vector>
#ifdef DUNECITY_AGENT_SEAT
#include <players/AgentSeatSystem.h>
#endif

class Game;
class Player;
class ObjectBase;
class BuilderBase;
class House;
class QuantBot;
namespace AITelemetry { class Record; }
namespace CombatReward { struct Totals; }

namespace AgentSeat {

/// Game, QuantBot, ObjectBase, Refinery, MCV and AITelemetry::DecisionLog befriend it: the seat reads their
/// private state through its members (AgentSeat.cpp).
class Access;

/// One [Agent <id>] section of Dune City Agents.ini: an AI player entry named `label`.
struct Profile {
    std::string id, label;
    std::string effort;  ///< Saved reasoning level, empty when the model controls its own reasoning.
};

/// A profile's Both and Fighter classes. An explicit effort follows a colon (not legal in an id).
/// Unsuffixed classes, including old saves, keep the profile's setting. Where the
/// profile is missing the house loads as QuantBot Hard with the same role (PlayerFactory::getByPlayerClass).
inline std::string playerClass(const std::string& id, AIRole role = AIRole::Both, const std::string& effort = {}) {
    return (role == AIRole::Fighter ? "llmAgentFighter:" : "llmAgent:") + id + (effort.empty() ? "" : ":" + effort);
}
inline bool isAgentFighter(const std::string& playerClass) { return playerClass.compare(0, 16, "llmAgentFighter:") == 0; }
inline bool isAgentClass(const std::string& playerClass) {
    return playerClass.compare(0, 9, "llmAgent:") == 0 || isAgentFighter(playerClass);
}

#ifdef DUNECITY_AGENT_SEAT
// Simulation hooks. Each returns at once while no seat is registered.
bool ownsBuild(const Player* player);
/// ownsBuild, and the seat plays in real time: a player's agent or its harness stand-in.
bool realtimeBuilder(const Player* player);
bool blockBuild(const Player* player);
/// As Fighter the model decides about the attacks, QuantBot does everything else with the army.
bool ordersAttacks(const Player* player);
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

/// The configured profiles, read on first use and again by reloadProfiles().
const std::vector<Profile>& profiles();
/// Reads Dune City Agents.ini again after the AI Models screen changed it; PlayerFactory::reload
/// then offers the new entries. Only from the menus: a running game keeps the profiles it started with.
void reloadProfiles();
/// True when replays cannot record the game: a seat's orders bypass the command list.
bool hostsAgents(const Game& game);
/// Game::initializeGameLoop: start a seat for each llmAgent player. Never in replays or network games.
void startSeats(Game& game);
/// Game::~Game: stop every seat and signal its bridge to exit.
void stopSeats();
/// After each game cycle: the seats observe it.
void afterCycle(Game& game);
/// Once per frame: serve the bridges' requests (not while paused) and stop finished seats.
void serviceFrame(Game& game);

/// One run of the harness for the AI Models screen: <python> -B <agent dir>/dunecity-agent.py
/// <command> --config <Dune City Agents.ini> <arguments...> in its own process group (Windows: job), `input` on
/// its stdin (then closed) and its stdout and stderr collected without blocking. Destroying an
/// unfinished call terminates its process group.
class HarnessCall {
public:
    HarnessCall(const std::string& command, const std::vector<std::string>& arguments, const std::string& input = {});
    ~HarnessCall();
    HarnessCall(const HarnessCall&) = delete;
    HarnessCall& operator=(const HarnessCall&) = delete;
    /// Reads what the harness printed so far, never blocking. True once it exited and both its
    /// outputs ended, at once when it could not start.
    bool poll();
    /// Its exit code once poll() returned true; -1 when it could not start or a signal ended it.
    int status() const { return exitStatus; }
    /// Its stdout: the start, up to 16 MiB.
    const std::string& output() const { return outputText; }
    /// Its stderr (the end, up to 64 KiB), or why it could not start.
    const std::string& errors() const { return errorsText; }
private:
    void closeOutput();
    System::Process process;
    int exitStatus = -1;
    bool exited = false, outputOpen = false, errorsOpen = false;
    std::uint32_t exitTime = 0;     // SDL_GetTicks() when it exited
    std::string outputText, errorsText;
};

// One seat's settings: startSeats fills them for a game seat, the scenario harness from its
// AGENT_SEAT_* environment.
struct Options {
    bool versus = false, observer = false, lossOnLastBuilding = false;
    bool concreteFirst = false;     // the house's Concrete first switch for a scenario seat (Dune Bench 1.8.0)
    bool hosted = false;            // a game seat: no deadline, no local human, display label
    int informed = 0;               // 1 = informed-v1, 2 = informed-v2 army directives
    double realtime = 0;            // > 0: the game runs at this multiple of normal speed
    Uint32 videoStride = 16;        // game cycles between recorded frames
    std::string videoPath;          // empty: no video
    std::string preset = "none", opponentPreset = "none";
    std::string gameID;             // empty: the game's random seed
    int creditFloor = 500;
    int cohortUnits = 0;            // scripted-rusher fixed cohort: 6 or 10
    int readFD = 0, writeFD = 1;
    std::string endpoint;           // play over a loopback connection; its port and token go to this file
    std::string logPath = "agent-turns.jsonl";
    std::string label = "Agent";    // chat speaker
    std::string watch;              // the AI's name: show the match in a window; empty: headless
    /// The AGENT_SEAT_* environment of the scenario harness.
    static Options fromEnvironment();
};
bool versusEnabled();
bool observerMode();
std::string presetFromEnv(const char* key);
HOUSETYPE opponentHouse(int house);
std::string run(Game& game, HOUSETYPE house, Uint32 end, const Options& options);
inline std::string run(Game& game, HOUSETYPE house, Uint32 end) { return run(game, house, end, Options::fromEnvironment()); }
/// Dune Bench: AGENT_SEAT_ENDPOINT asks the game for one match in place of the menu. It plays the map,
/// sides and rules of the AGENT_SEAT_* environment (scenarios/harness/agent_seat.py, InstalledGame) for
/// the client that connects: headless and paused, turn by turn.
bool matchRequested();
void playMatch();
/// AGENT_SEAT_WATCH=<the AI's name>: that match is live. It plays in a window for a person who watches it,
/// at normal speed, and does not wait for the client.
bool matchWatched();
/// Every object's and house's exact state: two games with equal digests play on alike.
std::uint64_t worldDigest(Game& game);
/// The scripted rusher's once-a-minute diagnostic sample; null in the game.
extern void (*sampleProbe)(Game& game);
#else
inline bool ownsBuild(const Player*) { return false; }
inline bool realtimeBuilder(const Player*) { return false; }
inline bool blockBuild(const Player*) { return false; }
inline bool ordersAttacks(const Player*) { return false; }
inline void damage(const Player*, const ObjectBase*, int) {}
inline void productionPaid(const BuilderBase*, double) {}
inline void buildingPaid(const BuilderBase*, double) {}
inline void importPaid(const BuilderBase*, unsigned, double) {}
inline void produced(const BuilderBase*, const ObjectBase*, unsigned) {}
inline void objectRemoved(const ObjectBase*) {}
inline void repairReceipt(const ObjectBase*, bool) {}
inline void commanderDecision(const Player*, const std::string&, const AITelemetry::Record&) {}
inline void combatReward(const House*, unsigned, const CombatReward::Totals&, const ObjectBase*) {}
inline void commandArmy(QuantBot*) {}
inline const std::vector<Profile>& profiles() { static const std::vector<Profile> none; return none; }
inline bool hostsAgents(const Game&) { return false; }
inline void startSeats(Game&) {}
inline void stopSeats() {}
inline void afterCycle(Game&) {}
inline void serviceFrame(Game&) {}
inline bool matchRequested() { return false; }
inline void playMatch() {}
inline bool matchWatched() { return false; }
#endif

} // namespace AgentSeat
