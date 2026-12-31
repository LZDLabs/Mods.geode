#pragma once
// Demon list, in-tier position and route building. No game code here, so it can be tested outside the game.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lz {
    inline constexpr int DIFFS = 5; // 0 easy, 1 medium, 2 hard, 3 insane, 4 extreme
    struct Demon {
        int id = 0;
        std::string name, creator;
        int diff = 0;
        float tier = 0;     // community difficulty, with decimals
        float enjoy = -1;   // 0..10, -1 = unknown
        bool official = false;
        float pos = 0;      // 0 = easiest of its difficulty, 1 = hardest
    };

    inline std::vector<std::string> csvLine(std::string_view l) {
        std::vector<std::string> v(1);
        bool q = false;
        for (size_t i = 0; i < l.size(); i++) {
            char c = l[i];
            if (c == '"') {
                if (q && i + 1 < l.size() && l[i + 1] == '"') { v.back() += '"'; i++; }
                else q = !q;
            }
            else if (c == ',' && !q) v.emplace_back();
            else if (c != '\r') v.back() += c;
        }
        return v;
    }
    inline int toInt(std::string_view s, int def = 0) {
        int x = def;
        auto r = std::from_chars(s.data(), s.data() + s.size(), x);
        return r.ec == std::errc() ? x : def;
    }
    // "2.84" and "2,84" (the sheet follows the locale of its owner)
    inline float toFloat(std::string s, float def) {
        for (auto& c : s) if (c == ',') c = '.';
        char* e = nullptr;
        float f = std::strtof(s.c_str(), &e);
        return e == s.c_str() ? def : f;
    }

    // band: 0 easy, 1 medium, 2 hard for its difficulty
    inline int band(float pos) { return pos < 1.f / 3 ? 0 : pos < 2.f / 3 ? 1 : 2; }

    struct DemonList {
        std::vector<Demon> all; // sorted by tier
        std::unordered_map<int, size_t> byId;
        std::array<std::vector<float>, DIFFS> tiers;

        bool empty() const { return all.empty(); }
        Demon const* get(int id) const { auto i = byId.find(id); return i == byId.end() ? nullptr : &all[i->second]; }

        float posOf(int diff, float tier) const {
            auto& t = tiers[diff];
            if (t.empty()) return .5f;
            auto a = std::lower_bound(t.begin(), t.end(), tier), b = std::upper_bound(t.begin(), t.end(), tier);
            return float((a - t.begin()) + (b - t.begin())) / 2.f / float(t.size());
        }
        float tierAt(int diff, float pos) const {
            auto& t = tiers[diff];
            if (t.empty()) return 0;
            return t[std::min(t.size() - 1, size_t(std::clamp(pos, 0.f, 1.f) * float(t.size())))];
        }

        // Columns: ID, name, creator, song, difficulty, tier, enjoyment. Bad lines are skipped.
        bool load(std::string_view csv) {
            std::vector<Demon> v;
            std::set<int> ids;
            while (!csv.empty()) {
                // a quoted name could hold a line break
                size_t e = 0; bool q = false;
                for (; e < csv.size() && (q || csv[e] != '\n'); e++) if (csv[e] == '"') q = !q;
                auto c = csvLine(csv.substr(0, e));
                csv = e >= csv.size() ? std::string_view() : csv.substr(e + 1);
                if (c.size() < 6) continue;
                Demon d;
                d.id = toInt(c[0]);
                d.tier = toFloat(c[5], -1);
                if (d.id <= 0 || !(d.tier > 0) || d.tier > 60 || c[1].empty()) continue;
                d.name = c[1]; d.creator = c[2];
                static constexpr std::string_view N[] = { "Easy", "Medium", "Hard", "Insane", "Extreme" };
                d.diff = -1;
                for (int i = 0; i < DIFFS; i++) if (c[4].starts_with(N[i])) d.diff = i;
                if (c[4].starts_with("Official")) { d.official = true; d.diff = 0; }
                if (d.diff < 0 || !ids.insert(d.id).second) continue;
                if (c.size() > 6) d.enjoy = toFloat(c[6], -1);
                v.push_back(std::move(d));
            }
            if (v.empty()) return false;
            std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.tier < b.tier; });
            all = std::move(v);
            byId.clear();
            for (auto& t : tiers) t.clear();
            for (size_t i = 0; i < all.size(); i++) { byId[all[i].id] = i; tiers[all[i].diff].push_back(all[i].tier); }
            for (auto& d : all) d.pos = posOf(d.diff, d.tier);
            return true;
        }

        std::vector<Demon const*> search(std::string const& text, int diff, size_t limit) const {
            auto low = [](std::string_view s) { std::string o(s); for (auto& c : o) c = char(std::tolower((unsigned char)c)); return o; };
            auto q = low(text);
            while (!q.empty() && q.back() == ' ') q.pop_back();
            while (!q.empty() && q.front() == ' ') q.erase(0, 1);
            int asId = !q.empty() && q.find_first_not_of("0123456789") == std::string::npos ? toInt(q) : 0;
            std::vector<std::pair<int, Demon const*>> r;
            for (auto& d : all) {
                if (diff >= 0 && d.diff != diff) continue;
                int s = 3;
                if (!q.empty()) {
                    auto n = low(d.name);
                    if (n == q || d.id == asId) s = 0;
                    else if (n.starts_with(q)) s = 1;
                    else if (n.find(q) != std::string::npos) s = 2;
                    else if (low(d.creator) == q) s = 3;
                    else continue;
                }
                r.push_back({ s, &d });
            }
            std::stable_sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.first < b.first; });
            std::vector<Demon const*> o;
            for (auto& [s, d] : r) { if (o.size() >= limit) break; o.push_back(d); }
            return o;
        }
    };

    // Own rating 1..5 (5 = heavy for its difficulty) pulls the level half way to what the player felt.
    inline float feltTier(DemonList const& l, Demon const& d, int rate) {
        if (rate < 1 || rate > 5) return d.tier;
        return (d.tier + l.tierAt(d.diff, .1f + .2f * float(rate - 1))) / 2;
    }

    // Average of the three hardest: one lucky jump alone does not move the start of the route.
    inline float skillOf(std::vector<float> felt) {
        if (felt.empty()) return .5f;
        std::sort(felt.rbegin(), felt.rend());
        size_t n = std::min<size_t>(3, felt.size());
        float s = 0;
        for (size_t i = 0; i < n; i++) s += felt[i];
        return s / float(n);
    }

    inline float stepOf(int pace) { return pace == 0 ? .75f : pace == 1 ? 1.5f : 2.6f; } // slow, normal, jumps
    // `count` > 0: the player said how many levels the route should have.
    inline constexpr int MAX_ROUTE = 100;
    inline int routeSize(float from, float to, int pace, int count = 0) {
        if (count > 0) return std::min(count, MAX_ROUTE);
        return to <= from ? 1 : std::clamp(int(std::ceil((to - from) / stepOf(pace) - .001f)), 1, 45);
    }

    // Best level near `tier` inside (lo, hi): close to it, well liked, with a bit of luck so routes differ.
    inline Demon const* pick(DemonList const& l, float tier, float lo, float hi, int diff, std::function<bool(int)> const& skip, std::mt19937& rng) {
        std::uniform_real_distribution<float> luck(0, .35f);
        Demon const* best = nullptr;
        float bs = 1e9f;
        for (auto& d : l.all) {
            if (d.tier <= lo || d.tier >= hi) continue;
            if (d.official || (diff >= 0 && d.diff != diff) || skip(d.id)) continue;
            float s = std::abs(d.tier - tier) * 1.6f + (d.enjoy < 0 ? .9f : (10.f - d.enjoy) * .16f) + luck(rng);
            if (s < bs) { bs = s; best = &d; }
        }
        return best;
    }

    struct Goal { int id = 0; int diff = 0; int band = 1; }; // id > 0: that level; otherwise a level of that difficulty

    inline float goalTier(DemonList const& l, Goal const& g) {
        if (g.id > 0) { auto d = l.get(g.id); return d ? d->tier : 0; }
        return l.tierAt(g.diff, (float(g.band) + .5f) / 3.f);
    }

    inline std::vector<int> makeRoute(DemonList const& l, float from, Goal const& g, int pace, int count, std::function<bool(int)> const& done, unsigned seed) {
        std::mt19937 rng(seed);
        std::set<int> used;
        auto skip = [&](int id) { return id == g.id || used.count(id) || done(id); };
        std::vector<int> r;
        float to = goalTier(l, g);
        if (to <= 0) return r;
        int n = routeSize(from, to, pace, count);
        // Asked for more levels than there is room for: warm up a little below the player's skill.
        if (count > 1 && to - from < .02f * float(n)) from = std::max(.5f, to - std::max(1.f, .05f * float(n)));
        float last = from - .001f, gap = to > from ? (to - from) / float(n) : 0;
        for (int i = 1; i < n; i++) {
            float t = from + gap * float(i);
            auto d = pick(l, t, last, std::min(to, t + std::max(gap * .5f, .02f)), -1, skip, rng);
            if (!d) continue;
            used.insert(d->id); r.push_back(d->id); last = d->tier;
        }
        if (g.id > 0) r.push_back(g.id);
        else if (auto d = pick(l, to, l.tierAt(g.diff, float(g.band) / 3.f) - .01f, 99, g.diff, skip, rng)) r.push_back(d->id);
        return r;
    }

    // Another level for one step of the route, still between its neighbours.
    inline int swapStep(DemonList const& l, std::vector<int> const& route, size_t i, std::set<int> const& refused, std::function<bool(int)> const& done, unsigned seed) {
        auto cur = i < route.size() ? l.get(route[i]) : nullptr;
        if (!cur) return 0;
        std::mt19937 rng(seed);
        auto a = i > 0 ? l.get(route[i - 1]) : nullptr;
        auto b = i + 1 < route.size() ? l.get(route[i + 1]) : nullptr;
        bool goal = i + 1 == route.size();
        auto skip = [&](int id) { return refused.count(id) || std::find(route.begin(), route.end(), id) != route.end() || done(id); };
        float lo = a ? std::min(a->tier, cur->tier) - .3f : cur->tier - .8f, hi = b ? std::max(b->tier, cur->tier) + .3f : cur->tier + .8f;
        auto d = pick(l, cur->tier, lo, hi, goal ? cur->diff : -1, skip, rng);
        return d ? d->id : 0;
    }
}
