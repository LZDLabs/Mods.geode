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

    // ---------------------------------------------------------------- what kind of level the player wants
    enum Style { Any = 0, Easy = 1, Fun = 2, Famous = 3 };
    struct Filter {
        int len = 7;   // bit 0 medium, 1 long, 2 XL
        int style = 0; // Style
        int age = 0;   // 0 any, 1 old (before 2.1), 2 new (2.2)
    };
    inline constexpr int ID_21 = 28000000, ID_22 = 97000000; // first ids of 2.1 and 2.2, roughly
    inline bool ageFits(int id, int age) { return age == 0 || (age == 1 ? id < ID_21 : id >= ID_22); }

    // What only the game server knows about a level.
    struct Meta { int len = -1; bool two = false, gone = false; int downloads = 0; };
    inline bool playable(Meta const& m) { return !m.gone && !m.two && m.len != 5; }
    inline bool metaFits(Meta const& m, Filter const& f) { return playable(m) && m.len >= 2 && m.len <= 4 && ((f.len >> (m.len - 2)) & 1); }

    struct Step { float t = 0, lo = 0, hi = 0; int diff = -1, band = -1, fixed = 0; };

    // The best `n` levels for a step, best first: close to the tier, in the wanted style, with a bit of luck so routes differ.
    inline std::vector<int> candidates(DemonList const& l, Step s, Filter const& f, std::function<bool(int)> const& skip, std::mt19937& rng, size_t n) {
        std::uniform_real_distribution<float> luck(0, .35f);
        std::vector<std::pair<float, int>> v;
        for (int grow = 0; grow < 4; grow++) {
            v.clear();
            for (auto& d : l.all) {
                if (d.tier <= s.lo || d.tier >= s.hi || d.official) continue;
                if ((s.diff >= 0 && d.diff != s.diff) || (s.band >= 0 && band(d.pos) != s.band) || skip(d.id)) continue;
                float x = std::abs(d.tier - s.t) * 1.6f + (d.enjoy < 0 ? 5.5f : 10.f - d.enjoy) * (f.style == Fun ? .55f : .16f) + luck(rng);
                if (f.style == Easy) x += d.pos * 2.4f;
                if (!ageFits(d.id, f.age)) x += 4.f;
                v.push_back({ x, d.id });
            }
            if (v.size() >= std::min<size_t>(n, 6)) break;
            s.lo -= .25f; s.hi += .25f; // too few levels around here
        }
        std::sort(v.begin(), v.end());
        std::vector<int> o;
        for (auto& [x, id] : v) { if (o.size() >= n) break; o.push_back(id); }
        return o;
    }

    // First candidate that fits. `known` returns nullptr for a level nobody asked the server about.
    // strict: only confirmed levels of the wanted length. Otherwise anything not known to be bad.
    inline int choose(std::vector<int> const& c, Filter const& f, std::function<Meta const*(int)> const& known, std::function<bool(int)> const& used, bool strict) {
        int best = 0, dl = -1, seen = 0;
        for (int id : c) {
            if (used(id)) continue;
            auto m = known(id);
            if (strict ? !(m && metaFits(*m, f)) : (m && !playable(*m))) continue;
            if (f.style != Famous) return id;
            if (int x = m ? m->downloads : 0; x > dl) { dl = x; best = id; }
            if (++seen >= 6) break;
        }
        return best;
    }

    struct Goal { int id = 0; int diff = 0; int band = 1; }; // id > 0: that level; otherwise a level of that difficulty

    inline float goalTier(DemonList const& l, Goal const& g) {
        if (g.id > 0) { auto d = l.get(g.id); return d ? d->tier : 0; }
        return l.tierAt(g.diff, (float(g.band) + .5f) / 3.f);
    }

    inline std::vector<Step> planRoute(DemonList const& l, float from, Goal const& g, int pace, int count) {
        std::vector<Step> r;
        float to = goalTier(l, g);
        if (to <= 0) return r;
        int n = routeSize(from, to, pace, count);
        // Asked for more levels than there is room for: warm up a little below the player's skill.
        if (count > 1 && to - from < .02f * float(n)) from = std::max(.5f, to - std::max(1.f, .05f * float(n)));
        float gap = to > from ? (to - from) / float(n) : 0, half = std::max(gap * .5f, .1f);
        for (int i = 1; i < n; i++) {
            float t = from + gap * float(i);
            r.push_back({ t, std::max(from - .3f, t - half), std::min(to, t + half) });
        }
        if (g.id > 0) r.push_back({ to, to, to, -1, -1, g.id });
        else r.push_back({ to, 0, 99, g.diff, g.band });
        return r;
    }

    // Easiest first; the goal stays at the end.
    inline void orderRoute(DemonList const& l, std::vector<int>& r) {
        if (r.size() > 2) std::stable_sort(r.begin(), r.end() - 1, [&](int a, int b) { auto x = l.get(a), y = l.get(b); return x && y && x->tier < y->tier; });
    }

    // Step for another level in the place of route[i], still between its neighbours.
    inline Step swapPlan(DemonList const& l, std::vector<int> const& route, size_t i, Goal const& g) {
        Step s;
        auto cur = i < route.size() ? l.get(route[i]) : nullptr;
        if (!cur) return s;
        auto a = i > 0 ? l.get(route[i - 1]) : nullptr;
        auto b = i + 1 < route.size() ? l.get(route[i + 1]) : nullptr;
        s.t = cur->tier;
        s.lo = a ? std::min(a->tier, cur->tier) - .1f : cur->tier - .6f;
        s.hi = b ? std::max(b->tier, cur->tier) + .1f : cur->tier + .6f;
        if (i + 1 == route.size() && g.id <= 0) { s.diff = g.diff; s.band = g.band; s.lo = 0; s.hi = 99; }
        return s;
    }
}
