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

#include <CommandManager.h>

#include <CommandValidation.h>
#include <Network/NetworkManager.h>
#include <players/HumanPlayer.h>

#include <globals.h>

#include <Game.h>

#include <algorithm>
#include <limits>

namespace {
// An impossible accepted cycle tags the 9925 save/replay extension. Legacy records remain
// readable as Unknown; the shared Command/CommandList network serialization is unchanged.
constexpr Uint32 kOriginRecord = std::numeric_limits<Uint32>::max();
}


CommandManager::CommandManager() {
    pStream = nullptr;
    bReadOnly = false;
    networkCycleBuffer = 0;
    // A fresh manager belongs to a fresh match: never inherit a suppression state or an
    // emission timestamp from whatever ran before it.
    emissionSchedule.reset();
    directSchedule.reset();
    localCommandRevision = 0;
}

CommandManager::~CommandManager() = default;

void CommandManager::addCommand(const Command& cmd) {
    if(pNetworkManager && pNetworkManager->isSpectating()) return;
    Uint32 CycleNumber = currentGame->getGameCycleCount();

    if(pNetworkManager != nullptr) {
        CycleNumber += networkCycleBuffer;
    }
    addCommand(cmd, CycleNumber);
    // This client's own orders only (remote batches arrive through addCommandList): the
    // formation buttons form a group up facing the way it was last sent (docs/formations.md).
    if(!bReadOnly) currentGame->rememberOrderHeading(cmd);
}

void CommandManager::saveCommand(OutputStream& stream, const Command& command, Uint32 cycle, Command::InputOrigin origin) {
    stream.writeUint32(kOriginRecord);
    stream.writeUint8(static_cast<Uint8>(origin));
    stream.writeUint32(cycle);
    command.save(stream);
}

void CommandManager::save(OutputStream& stream) const {
    for(const auto& [cycle, commands] : timeslot) {
        for(const Command& command : commands) {
            saveCommand(stream, command, cycle, command.inputOrigin);
        }
    }
}

void CommandManager::load(InputStream& stream) {
    // A replay or savegame is a local file, but it is still untrusted input: it may have been
    // downloaded, and auto.rpl is routinely truncated by a crash. Records still run to EOF;
    // 9925 records additionally tag their accepted input origin before the legacy payload.
    // Bounding both cycle and count prevents pathological allocation. Never re-accept a
    // restored record through the current roster: legacy records have Unknown provenance.
    std::size_t loadedCommands = 0;
    bool bCleanEnd = false;

    try {
        while(true) {
            Uint32 cycle = 0;
            try {
                cycle = stream.readUint32();
            } catch (InputStream::exception&) {
                // End of file exactly at a record boundary: this is the normal termination.
                bCleanEnd = true;
                break;
            }

            auto origin = Command::InputOrigin::Unknown;
            if(cycle == kOriginRecord) {
                const Uint8 rawOrigin = stream.readUint8();
                if(rawOrigin > static_cast<Uint8>(Command::InputOrigin::QuantBot)) {
                    throw InputStream::error("CommandManager: invalid accepted input origin");
                }
                origin = static_cast<Command::InputOrigin>(rawOrigin);
                cycle = stream.readUint32();
            }

            if(cycle > CommandValidation::kMaxReplayCycle) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "CommandManager: replay refers to cycle %u, beyond the supported range",
                            cycle);
                break;
            }

            if(loadedCommands >= CommandValidation::kMaxReplayCommands) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "CommandManager: replay contains more than %zu commands, stopping",
                            static_cast<std::size_t>(CommandValidation::kMaxReplayCommands));
                break;
            }

            Command command(stream);
            if(!CommandValidation::isWellFormedCommand(static_cast<Uint32>(command.getCommandID()),
                                                       command.getParameter().size())) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "CommandManager: replay contains a malformed command %u at cycle %u",
                            static_cast<unsigned int>(command.getCommandID()), cycle);
                break;
            }

            insertCommand(command, cycle, origin);
            loadedCommands++;
        }
    } catch (InputStream::exception&) {
        // The stream ended in the middle of a record: the file is truncated or corrupt.
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "CommandManager: replay ended inside a command record after %zu commands",
                    loadedCommands);
    }

    if(!bCleanEnd) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "CommandManager: replay was not read to a clean end; %zu commands loaded",
                    loadedCommands);
    }

    // A replay, savegame or checkpoint rebuild has just replaced the command history. The
    // loaded commands were added before this game had a local player, so the revision above
    // cannot be relied on to describe them; start the direct schedule from nothing so the
    // first window after the rebuild always goes out.
    directSchedule.reset();
}

void CommandManager::update() {
    if(pNetworkManager == nullptr || pNetworkManager->isSpectating()) {
        return;
    }

    const Uint32 currentCycle = currentGame->getGameCycleCount();
    const Uint32 windowEnd = currentCycle + networkCycleBuffer;

    // A relay session pays for every emission with a frame in the relay's per-peer send queue,
    // and that queue is drained 64 frames per HTTP round trip. Emitting once per simulation loop
    // iteration makes the number of frames a function of this machine's frame rate, which is how
    // a 60 fps peer produces 62.5 frames a second against a drain of ~58 and walks the queue into
    // the relay's 1 MiB slow-consumer guard. Pace it by wall time instead; the emitted window,
    // and therefore everything CommandValidation.h checks about it, is unchanged.
    //
    // ENet emits once per iteration, and a direct peer emits on every change. Their command
    // lead is sized for the peer path, without the extra 100ms batch delay: applying relay
    // pacing to either can make the other peer exhaust that lead and slow the simulation.
    const Uint32 windowStart = CommandEmissionSchedule::historyStartCycle(currentCycle);
    if(pNetworkManager->usesBatchedCommands()) {
        const Uint32 nowMs = SDL_GetTicks();
        if(!emissionSchedule.shouldEmit(nowMs, currentCycle)) {
            return;
        }
        emissionSchedule.noteEmission(nowMs, windowEnd);
    } else if(pNetworkManager->isDirectSession()) {
        // The caller is the cycle loop, which keeps turning while the simulation is held
        // waiting for a peer's commands or paused. Every one of those turns would offer the
        // identical window again, which is what drives an ordered data channel into its
        // buffered and retained-job bounds until it refuses a send and the match ends.
        // Emit the moment anything that can change the payload changes, and otherwise fall
        // back to a bounded retransmission so a lost packet is still replaced.
        const Uint32 nowMs = SDL_GetTicks();
        if(!directSchedule.shouldEmit(nowMs, windowStart, windowEnd, localCommandRevision)) {
            return;
        }
        directSchedule.noteEmission(nowMs, windowStart, windowEnd, localCommandRevision);
    }

    CommandList commandList;
    for(Uint32 i = windowStart; i < windowEnd; i++) {
        std::vector<Command> commands;

        for(const Command& command : commandsAt(i)) {
            if(command.getPlayerID() == pLocalPlayer->getPlayerID()) {
                commands.push_back(command);
            }
        }

        commandList.commandList.emplace_back(i, commands);
    }

    pNetworkManager->sendCommandList(commandList);
}

void CommandManager::addCommandList(const std::string& playername, const CommandList& commandList) {
    HumanPlayer* pPlayer = dynamic_cast<HumanPlayer*>(currentGame->getPlayerByName(playername));
    if(pPlayer == nullptr) {
        return;
    }

    const Uint32 currentCycle = currentGame->getGameCycleCount();
    const Uint32 firstExpectedCycle = pPlayer->nextExpectedCommandsCycle;

    // Pass 1 - validate everything this batch would add, before anything is queued. A content
    // fault (a command for another player, a malformed command, a cycle outside the window,
    // too many commands) means the sender is not the game, so the whole batch is dropped and
    // the watermark does not move.
    std::size_t newCommandCount = 0;
    const char* rejectionReason = nullptr;

    for(const CommandList::CommandListEntry& commandListEntry : commandList.commandList) {
        if(commandListEntry.cycle < firstExpectedCycle) {
            // Already processed: this is one of the retransmissions in the rolling history.
            continue;
        }

        // Sparse storage does not change the agreed command window: a peer
        // still cannot schedule commands arbitrarily far into the future.
        if(!CommandValidation::isAcceptableCommandCycle(commandListEntry.cycle, currentCycle,
                                                        networkCycleBuffer)) {
            rejectionReason = "cycle outside the acceptable window";
            break;
        }

        if(!CommandValidation::isAcceptableCommandCountPerEntry(
               static_cast<Uint32>(commandListEntry.commands.size()))) {
            rejectionReason = "too many commands in one cycle";
            break;
        }

        newCommandCount += commandListEntry.commands.size();
        if(!CommandValidation::isAcceptableCommandTotal(newCommandCount)) {
            rejectionReason = "too many commands in one packet";
            break;
        }

        for(const Command& command : commandListEntry.commands) {
            // A peer may only ever issue commands for its own player. Players that share a
            // house each have their own player id, so this still allows co-op control.
            if(command.getPlayerID() != pPlayer->getPlayerID()) {
                rejectionReason = "command issued for another player";
                break;
            }
            if(command.inputOrigin != Command::InputOrigin::Unaccepted
               && command.inputOrigin != Command::InputOrigin::Human) {
                rejectionReason = "peer supplied non-human input origin";
                break;
            }

            // An unknown command id or a wrong parameter count makes executeCommand() throw
            // out of the simulation loop, which takes down every peer that accepted it.
            if(!CommandValidation::isWellFormedCommand(static_cast<Uint32>(command.getCommandID()),
                                                       command.getParameter().size())) {
                rejectionReason = "malformed command";
                break;
            }
        }

        if(rejectionReason != nullptr) {
            break;
        }
    }

    if(rejectionReason != nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "CommandManager: dropping the whole command batch from '%s': %s",
                    playername.c_str(), rejectionReason);
        return;
    }

    // Pass 2 - apply the contiguous run that starts at the cycle we are waiting for, and stop
    // at the first gap, so the watermark never moves past a cycle we did not receive. An
    // unsorted, gapped or duplicated list therefore cannot advance it, while an ordinary packet
    // loss (the command channel is unsequenced) still recovers from the overlapping history in
    // the next packet instead of losing a whole batch.
    Uint32 expectedCycle = firstExpectedCycle;

    for(const CommandList::CommandListEntry& commandListEntry : commandList.commandList) {
        if(commandListEntry.cycle < expectedCycle) {
            continue;
        }
        if(commandListEntry.cycle != expectedCycle) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "CommandManager: '%s' skipped cycle %u (offered %u); ignoring the rest",
                        playername.c_str(), expectedCycle, commandListEntry.cycle);
            break;
        }

        for(const Command& command : commandListEntry.commands) {
            insertCommand(command, commandListEntry.cycle, Command::InputOrigin::Human);
        }

        expectedCycle = CommandValidation::nextCycleAfter(commandListEntry.cycle);
    }

    pPlayer->nextExpectedCommandsCycle = expectedCycle;
}

void CommandManager::addCommand(const Command& cmd, Uint32 CycleNumber) {
    insertCommand(cmd, CycleNumber, cmd.resolvedInputOrigin());
}

void CommandManager::insertCommand(const Command& cmd, Uint32 CycleNumber, Command::InputOrigin origin) {
    if(bReadOnly == false) {

        if(CycleNumber == std::numeric_limits<Uint32>::max()) {
            // Preserve the existing maximum-cycle rejection for every caller.
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "CommandManager: refusing a command scheduled for the maximum cycle");
            return;
        }

        auto& commands = timeslot[CycleNumber];
        commands.push_back(cmd);
        commands.back().inputOrigin = origin;
        std::stable_sort(commands.begin(), commands.end(),
                         [](const Command& cmd1, const Command& cmd2) {
                             return cmd1.getPlayerID() < cmd2.getPlayerID();
                         });
        lastCommandCycle = std::max(lastCommandCycle, CycleNumber);

        // Only our own commands appear in what update() emits, so only they can change an
        // otherwise unchanged direct window. This is the same predicate update() selects
        // with, and it is checked here rather than in the caller because remote batches and
        // the spectator stream reach this method too and must not force a send of ours.
        if(pLocalPlayer != nullptr && cmd.getPlayerID() == pLocalPlayer->getPlayerID()) {
            ++localCommandRevision;
        }

        if(pStream != nullptr) {
            saveCommand(*pStream, cmd, CycleNumber, origin);
        }
    }
}

void CommandManager::executeCommands(Uint32 CycleNumber) const {
    for(const Command& command : commandsAt(CycleNumber)) {
        command.executeCommand();
    }
}

