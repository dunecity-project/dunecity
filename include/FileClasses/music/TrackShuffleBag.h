#ifndef TRACKSHUFFLEBAG_H
#define TRACKSHUFFLEBAG_H

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

/// Presentation-only: the caller supplies its non-simulation random source.
class TrackShuffleBag {
public:
    template<class Random>
    std::size_t next(std::size_t count, Random random) {
        if(count == 0) return 0;
        if(trackCount != count) { remaining.clear(); trackCount = count; last = count; }
        if(remaining.empty()) {
            remaining.resize(count);
            std::iota(remaining.begin(), remaining.end(), 0);
            for(std::size_t i = count; i > 1; --i)
                std::swap(remaining[i - 1], remaining[random(i)]);
            if(count > 1 && remaining.back() == last)
                std::swap(remaining.front(), remaining.back());
        }
        last = remaining.back();
        remaining.pop_back();
        return last;
    }
private:
    std::vector<std::size_t> remaining;
    std::size_t trackCount = 0;
    std::size_t last = 0;
};

#endif
