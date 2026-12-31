#pragma once
// Picks the good StartPos of level copies. No game code here, so it can be tested outside the game.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "names.hpp"
#include "route.hpp"

namespace lz {
    struct SP { float x = 0, y = 0; int mode = 0, speed = 0; bool mini = false; std::string raw; };
    struct Change { float x; int value; };
    struct LevelMap {
        std::vector<uint64_t> objs;            // sorted signatures (id, x, y)
        std::vector<Change> mode, speed, mini; // portals, sorted by x
        std::vector<std::pair<float, float>> solid; // plain blocks and spikes, sorted by x
        std::vector<SP> sps;                   // sorted by x
        float end = 0;
        int startMode = 0, startSpeed = 0, startMini = 0;
    };

    inline uint64_t sig(int id, float x, float y) {
        auto q = [](float v) { return uint64_t(uint32_t(int32_t(std::lround(v * 2.f)))); };
        uint64_t h = uint64_t(uint32_t(id)) * 0x9E3779B97F4A7C15ull;
        h ^= q(x) * 0xC2B2AE3D27D4EB4Full; h = (h << 29) | (h >> 35);
        h ^= q(y) * 0x165667B19E3779F9ull; h ^= h >> 31;
        return h * 0x9E3779B97F4A7C15ull;
    }
    inline float num(std::string_view s) { return toFloat(std::string(s), 0); }

    // Calls f(key, value) for each pair of "k,v,k,v".
    template <class F> void pairs(std::string_view o, F&& f) {
        while (!o.empty()) {
            auto a = o.find(',');
            if (a == std::string_view::npos) return;
            auto k = o.substr(0, a);
            o.remove_prefix(a + 1);
            auto b = o.find(',');
            f(k, o.substr(0, b));
            if (b == std::string_view::npos) return;
            o.remove_prefix(b + 1);
        }
    }

    inline int modeOf(int id) {
        switch (id) { case 12: return 0; case 13: return 1; case 47: return 2; case 111: return 3; case 660: return 4; case 745: return 5; case 1331: return 6; case 1933: return 7; }
        return -1;
    }
    inline int speedOf(int id) { // values of kA4
        switch (id) { case 201: return 0; case 200: return 1; case 202: return 2; case 203: return 3; case 1334: return 4; }
        return -1;
    }

    inline LevelMap readLevel(std::string_view s) {
        LevelMap m;
        bool header = true;
        std::string spRaw;
        while (!s.empty()) {
            auto e = s.find(';');
            auto o = s.substr(0, e);
            s = e == std::string_view::npos ? std::string_view() : s.substr(e + 1);
            if (header) {
                header = false;
                pairs(o, [&](auto k, auto v) {
                    if (k == "kA2") m.startMode = toInt(v);
                    else if (k == "kA4") m.startSpeed = toInt(v);
                    else if (k == "kA3") m.startMini = toInt(v);
                });
                continue;
            }
            if (o.size() < 5) continue;
            int id = 0; float x = 0, y = 0; bool ghost = false, grouped = false;
            SP sp;
            pairs(o, [&](std::string_view k, std::string_view v) {
                if (k == "1") id = toInt(v);
                else if (k == "2") x = num(v);
                else if (k == "3") y = num(v);
                else if (k == "121") ghost = v == "1";
                else if (k == "57" || k == "33") grouped = true;
                else if (k == "kA2") sp.mode = toInt(v);
                else if (k == "kA3") sp.mini = v == "1";
                else if (k == "kA4") sp.speed = toInt(v);
            });
            if (id == 31) {
                // always enabled in our copy
                std::string r(o);
                for (size_t p; (p = r.find(",kA21,1")) != std::string::npos && (p + 7 == r.size() || r[p + 7] == ',');) r.erase(p, 7);
                sp.x = x; sp.y = y; sp.raw = std::move(r);
                m.sps.push_back(std::move(sp));
                continue;
            }
            if (id <= 0) continue;
            m.objs.push_back(sig(id, x, y));
            if (x > m.end) m.end = x;
            if (ghost) continue;
            if (int v = modeOf(id); v >= 0) m.mode.push_back({ x, v });
            else if (int v = speedOf(id); v >= 0) m.speed.push_back({ x, v });
            else if (id == 101 || id == 99) m.mini.push_back({ x, id == 101 });
            else if (!grouped && ((id >= 1 && id <= 8 && id != 5) || id == 39 || id == 83)) m.solid.push_back({ x, y });
        }
        std::sort(m.objs.begin(), m.objs.end());
        auto byX = [](auto& a, auto& b) { return a.x < b.x; };
        for (auto v : { &m.mode, &m.speed, &m.mini }) std::stable_sort(v->begin(), v->end(), byX);
        std::stable_sort(m.sps.begin(), m.sps.end(), byX);
        std::sort(m.solid.begin(), m.solid.end());
        return m;
    }

    // Share of the copy's objects that sit in the same place in the original (0..1).
    // Low detail copies only remove things, so they still score high.
    inline float sameShare(LevelMap const& copy, LevelMap const& orig) {
        if (copy.objs.empty() || orig.objs.empty()) return 0;
        size_t i = 0, j = 0, n = 0;
        while (i < copy.objs.size() && j < orig.objs.size()) {
            if (copy.objs[i] == orig.objs[j]) { n++; i++; j++; }
            else if (copy.objs[i] < orig.objs[j]) i++; else j++;
        }
        // A copy with a handful of objects left proves nothing.
        if (copy.objs.size() * 20 < orig.objs.size()) return 0;
        return float(n) / float(copy.objs.size());
    }

    // Could the level have `value` here? Portals right around the StartPos count both ways.
    inline bool stateFits(std::vector<Change> const& v, int start, float x, int value) {
        int cur = start;
        for (auto& c : v) {
            if (c.x > x + 100) break;
            if (c.x >= x - 100 && (cur == value || c.value == value)) return true;
            cur = c.value;
        }
        return cur == value;
    }

    enum class Bug { None, Mode, Speed, Mini, Inside, Outside };
    inline Bug bugOf(SP const& s, LevelMap const& o) {
        if (s.x < 60 || s.x > o.end - 60) return Bug::Outside;
        if (!stateFits(o.mode, o.startMode, s.x, s.mode)) return Bug::Mode;
        if (!stateFits(o.speed, o.startSpeed, s.x, s.speed)) return Bug::Speed;
        if (!stateFits(o.mini, o.startMini, s.x, s.mini)) return Bug::Mini;
        for (auto i = std::lower_bound(o.solid.begin(), o.solid.end(), std::pair { s.x - 12.f, -1e9f }); i != o.solid.end() && i->first <= s.x + 12; ++i)
            if (std::abs(i->second - s.y) <= 12) return Bug::Inside;
        return Bug::None;
    }

    struct Copy { int id = 0; float share = 0; std::vector<SP> good; int bugged = 0; };
    inline Copy judge(int id, LevelMap&& copy, LevelMap const& orig, bool skipBugged) {
        Copy c;
        c.id = id;
        c.share = sameShare(copy, orig);
        for (auto& s : copy.sps) {
            if (s.x > orig.end) { c.bugged++; continue; }
            if (bugOf(s, orig) != Bug::None) { c.bugged++; if (skipBugged) continue; }
            if (!c.good.empty() && s.x - c.good.back().x < 45) continue; // two on the same spot
            c.good.push_back(std::move(s));
        }
        return c;
    }

    inline int wanted(int amount) { return amount == 0 ? 4 : amount == 1 ? 9 : 40; } // few, medium, many
    inline constexpr float SAME = .8f;

    struct Pack { std::vector<SP> sps; int from = 0; float share = 0; int bugged = 0; };
    // Best copy first; with "many", the holes it leaves are filled from the other copies.
    inline Pack bestPack(std::vector<Copy> const& copies, int amount, float end) {
        Pack p;
        size_t want = size_t(wanted(amount));
        Copy const* best = nullptr;
        auto score = [&](Copy const& c) { return float(std::min(c.good.size(), want)) * c.share * c.share - .15f * float(std::min(c.bugged, 10)); };
        for (auto& c : copies) if (c.share >= SAME && !c.good.empty() && (!best || score(c) > score(*best))) best = &c;
        if (!best) return p;
        p.from = best->id; p.share = best->share; p.bugged = best->bugged; p.sps = best->good;
        if (p.sps.size() < want) for (auto& c : copies) {
            if (&c == best || c.share < SAME) continue;
            for (auto& s : c.good) {
                bool close = false;
                for (auto& o : p.sps) if (std::abs(o.x - s.x) < end * .04f) close = true;
                if (!close && p.sps.size() < want) p.sps.push_back(s);
            }
        }
        std::stable_sort(p.sps.begin(), p.sps.end(), [](auto& a, auto& b) { return a.x < b.x; });
        if (p.sps.size() > want) { // spread evenly
            std::vector<SP> o;
            std::vector<bool> used(p.sps.size());
            for (size_t i = 0; i < want; i++) {
                float t = end * float(i + 1) / float(want + 1);
                size_t b = p.sps.size();
                for (size_t k = 0; k < p.sps.size(); k++) if (!used[k] && (b == p.sps.size() || std::abs(p.sps[k].x - t) < std::abs(p.sps[b].x - t))) b = k;
                used[b] = true;
            }
            for (size_t k = 0; k < p.sps.size(); k++) if (used[k]) o.push_back(p.sps[k]);
            p.sps = std::move(o);
        }
        return p;
    }
    inline std::string packString(Pack const& p) {
        std::string s;
        for (auto& x : p.sps) s += x.raw + ";";
        return s;
    }
}
