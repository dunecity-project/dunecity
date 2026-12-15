#ifndef TERRAINANIMATIONSCHEDULER_H
#define TERRAINANIMATIONSCHEDULER_H

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

namespace TerrainAnimationTiming {
// Validated manifest values: positive frames/frameMs, nonnegative fps.
inline uint32_t duration(int frames, int frameMs, int fps) {
    return fps == 0 ? static_cast<uint32_t>(frames) * static_cast<uint32_t>(frameMs)
        : static_cast<uint32_t>((uint64_t(frames) * 1000 + fps - 1) / fps);
}

inline int frame(uint32_t elapsedMs, int frames, int frameMs, int fps) {
    const uint64_t index = fps == 0 ? elapsedMs / frameMs : uint64_t(elapsedMs) * fps / 1000;
    return static_cast<int>(std::min(uint64_t(frames - 1), index));
}
}

// Presentation only: wall-clock time and a private PRNG, never game/save state.
class TerrainAnimationScheduler {
public:
    using Key = std::pair<int, int>;
    struct Candidate {
        Key key;
        int terrainClass = -1;
        int variant = 0;
        uint32_t ambientMs = 0;
        uint32_t interactionMs = 0;
    };
    struct Playback {
        bool active = false;
        bool interaction = false;
        uint32_t elapsedMs = 0;
    };

    void reset(uint32_t now, uint32_t seed = 1) {
        slots.clear();
        lastAttempt = now;
        randomState = seed ? seed : 1;
    }

    // One admission per interval, no catch-up burst after a stalled frame.
    // byClass chooses a class uniformly, then a tile within it. Mixed mode
    // chooses uniformly among all eligible tiles. maxActive is a GLOBAL cap.
    void update(const std::vector<Candidate>& visible, uint32_t now,
                int maxActive, uint32_t intervalMs, bool byClass) {
        intervalMs = std::max(uint32_t{1}, intervalMs);
        maxActive = std::max(maxActive, 0);
        for(auto& entry : slots) entry.second.visible = false;
        for(const auto& candidate : visible) {
            auto& slot = slots[candidate.key];
            if(slot.candidate.terrainClass != candidate.terrainClass
               || slot.candidate.variant != candidate.variant) {
                if(slot.active) stop(slot, now);
            }
            slot.candidate = candidate;
            slot.visible = true;
        }

        int ambientCount = 0;
        for(auto it = slots.begin(); it != slots.end();) {
            auto& slot = it->second;
            if(slot.active && (!slot.visible || now - slot.started >= slot.duration
               || (!slot.interaction && ambientCount >= maxActive))) {
                stop(slot, now);
            }
            if(slot.active && !slot.interaction) ++ambientCount;
            if(!slot.visible && !slot.active && !cooling(slot, now, intervalMs)) {
                it = slots.erase(it);
            } else {
                ++it;
            }
        }
        if(now - lastAttempt < intervalMs) return;
        lastAttempt = now;
        if(ambientCount >= maxActive) return;

        // Only built at scheduling time, not for every rendered tile/frame.
        std::map<int, uint32_t> classes;
        uint32_t count = 0;
        for(const auto& entry : slots) {
            if(eligible(entry.second, now, intervalMs)) {
                ++count;
                if(byClass) ++classes[entry.second.candidate.terrainClass];
            }
        }
        if(count == 0) return;
        int chosenClass = -1;
        if(byClass) {
            auto chosen = classes.begin();
            std::advance(chosen, nextRandom() % classes.size());
            chosenClass = chosen->first;
            count = chosen->second;
        }
        auto index = nextRandom() % count;
        for(auto& entry : slots) {
            auto& slot = entry.second;
            if(!eligible(slot, now, intervalMs)
               || (byClass && slot.candidate.terrainClass != chosenClass)) continue;
            if(index-- == 0) {
                start(slot, now, false, slot.candidate.ambientMs);
                break;
            }
        }
    }

    Playback playback(Key key, int terrainClass, int variant, uint32_t now) const {
        const auto found = slots.find(key);
        if(found == slots.end()) return {};
        const auto& slot = found->second;
        if(!slot.active || !slot.visible || now - slot.started >= slot.duration
           || slot.candidate.terrainClass != terrainClass
           || slot.candidate.variant != variant) return {};
        return {true, slot.interaction, now - slot.started};
    }

    // Visible last frame AND checked for current visibility by the caller.
    // Interactions supersede ambient, but never restart an interaction. They
    // have their own small global cap, independent of the ambient setting.
    bool interact(Key key, int terrainClass, int variant, uint32_t now, uint32_t intervalMs) {
        const auto found = slots.find(key);
        if(found == slots.end()) return false;
        auto& slot = found->second;
        if(!slot.visible || slot.candidate.terrainClass != terrainClass
           || slot.candidate.variant != variant || slot.candidate.interactionMs == 0) return false;
        if(slot.active && now - slot.started >= slot.duration) stop(slot, now);
        if((slot.active && slot.interaction) || cooling(slot, now, std::max(uint32_t{1}, intervalMs))) return false;
        int count = 0;
        for(const auto& entry : slots) {
            if(entry.second.active && entry.second.interaction
               && now - entry.second.started < entry.second.duration) ++count;
        }
        if(count >= 16) return false;
        start(slot, now, true, slot.candidate.interactionMs);
        return true;
    }

private:
    struct Slot {
        Candidate candidate;
        bool visible = false;
        bool active = false;
        bool interaction = false;
        bool hasCooldown = false;
        uint32_t started = 0;
        uint32_t duration = 0;
        uint32_t stopped = 0;
    };
    static bool cooling(const Slot& slot, uint32_t now, uint32_t intervalMs) {
        return slot.hasCooldown && now - slot.stopped < intervalMs;
    }
    static bool eligible(const Slot& slot, uint32_t now, uint32_t intervalMs) {
        return slot.visible && !slot.active && slot.candidate.ambientMs != 0
            && !cooling(slot, now, intervalMs);
    }
    static void stop(Slot& slot, uint32_t now) {
        slot.active = false;
        slot.hasCooldown = true;
        slot.stopped = now;
    }
    static void start(Slot& slot, uint32_t now, bool interaction, uint32_t duration) {
        slot.active = true;
        slot.interaction = interaction;
        slot.hasCooldown = false;
        slot.started = now;
        slot.duration = duration;
    }
    uint32_t nextRandom() {
        randomState ^= randomState << 13;
        randomState ^= randomState >> 17;
        randomState ^= randomState << 5;
        return randomState;
    }
    std::map<Key, Slot> slots;
    uint32_t lastAttempt = 0;
    uint32_t randomState = 1;
};

#endif
