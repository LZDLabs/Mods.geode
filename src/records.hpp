#pragma once
// The player's records on a level. No game code here, so it can be tested outside the game.
#include <algorithm>
#include <vector>

namespace lz {
    struct Run { int id = 0, from = 0, to = 0, date = 0; }; // percent; date = 20261231

    inline int bestFromZero(std::vector<Run> const& v, int id) {
        int b = 0;
        for (auto& r : v) if (r.id == id && r.from == 0) b = std::max(b, r.to);
        return b;
    }
    // Longest run that did not start at 0%.
    inline Run bestPart(std::vector<Run> const& v, int id) {
        Run b;
        for (auto& r : v) if (r.id == id && r.from > 0 && r.to - r.from > b.to - b.from) b = r;
        return b;
    }
    // A run already covered by another one is not a record.
    inline bool isRecord(std::vector<Run> const& v, Run const& n) {
        if (n.from < 0 || n.to > 100 || n.to <= n.from) return false;
        for (auto& r : v) if (r.id == n.id && r.from <= n.from && r.to >= n.to) return false;
        return true;
    }
    // Keeps the history from 0% (it shows the progress); partial runs that got beaten leave.
    inline bool addRun(std::vector<Run>& v, Run const& n) {
        if (!isRecord(v, n)) return false;
        std::erase_if(v, [&](Run const& r) { return r.id == n.id && r.from > 0 && r.from >= n.from && r.to <= n.to; });
        v.push_back(n);
        return true;
    }
    // In how many runs the whole level was done (1 = beaten, 0 = there is still a hole).
    inline int partsToCover(std::vector<Run> const& v, int id, int zero) {
        int at = zero, n = zero > 0 ? 1 : 0;
        while (at < 100) {
            int far_ = at;
            for (auto& r : v) if (r.id == id && r.from <= at) far_ = std::max(far_, r.to);
            if (far_ <= at) return 0;
            at = far_; n++;
        }
        return n;
    }
    // What a level not beaten yet says about the player: from 50% on it counts, less than the full level.
    inline float progressTier(float tier, int best) { return best < 50 ? 0.f : std::max(0.f, tier - float(100 - best) * .06f); }
}
