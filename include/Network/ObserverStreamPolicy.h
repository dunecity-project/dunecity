#ifndef OBSERVERSTREAMPOLICY_H
#define OBSERVERSTREAMPOLICY_H

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace ObserverStreamPolicy {
constexpr std::uint32_t chunkBytes=48u*1024;
// Bound unacknowledged data without paying a full round trip per chunk. The
// existing global per-update send allowance still limits spectator bandwidth.
constexpr std::uint32_t windowBytes=4*chunkBytes;
// Default in-flight cycle limit for spectators that have not advertised a larger
// receive window (op=21), preserving compatibility with older protocol-271 clients.
constexpr std::uint32_t legacyReplayWindow=64;
// Expanded in-flight cycle window so high-RTT spectators (e.g. ~1 s RTT) do not
// stall on bandwidth-delay product while host history and channel backpressure bound
// memory and uplink use.
constexpr std::uint32_t replayWindow=512;
// Coalesce cumulative cycle acknowledgements (op=14) every 4 cycles.
constexpr std::uint32_t ackInterval=4;
// Per-spectator outbound data-channel backlog ceiling on the host. Pausing sends
// above this limit keeps a congested or high-latency viewer from saturating the
// host's uplink and delaying active players' lockstep traffic.
constexpr std::size_t maxChannelBufferedBytes=256u*1024;
constexpr unsigned maxRestarts=2;

inline std::uint32_t negotiatedReplayWindow(std::uint32_t advertised) {
    return std::clamp(advertised, legacyReplayWindow, replayWindow);
}

inline std::uint32_t targetBufferCycles(int gameSpeedMs) {
    const int speed = gameSpeedMs > 0 ? gameSpeedMs : 16;
    const std::uint32_t target = static_cast<std::uint32_t>(160 / speed);
    return std::clamp<std::uint32_t>(target, 6u, 48u);
}

/// Fast-forward target for a live spectator. Initial catch-up drains straight to the
/// frontier; once synchronized, steady-state playback paces smoothly from a small jitter
/// buffer instead of draining to zero on every packet burst.
inline std::uint32_t spectatorSkipTarget(std::uint32_t cycle, std::uint32_t frontier,
                                         bool catchingUp, int gameSpeedMs) {
    if(catchingUp) return frontier;
    const std::uint32_t queued = frontier > cycle + 1 ? frontier - (cycle + 1) : 0;
    const std::uint32_t target = targetBufferCycles(gameSpeedMs);
    if(queued > target * 6) return frontier > target ? frontier - target : 0;
    return 0;
}

/// Cycle interval for steady-state spectator playback: exact host speed inside the normal
/// jitter cushion, gently faster when a burst leaves extra cycles queued so the buffer
/// glides back to target without visible teleports or stalls.
inline int playbackStepMs(int gameSpeedMs, std::uint32_t queued) {
    const int speed = gameSpeedMs > 0 ? gameSpeedMs : 16;
    const std::uint32_t target = targetBufferCycles(speed);
    if(queued > target * 2) return std::max(1, (speed * 3) / 4);
    return speed;
}

inline bool canSendChunk(std::uint32_t acknowledged, std::uint32_t sent, std::uint32_t total) {
    return acknowledged<=sent && sent<total && sent-acknowledged<windowBytes;
}

inline bool validChunkAck(std::uint32_t acknowledged, std::uint32_t sent,
                          std::uint32_t total, std::uint32_t next) {
    return sent<=total && next>acknowledged && next<=sent
        && (next==total || next%chunkBytes==0);
}
}

#endif
