#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include "../src/records.hpp"
#include "../src/startpos.hpp"
using namespace lz;
static int bad = 0, n = 0;
#define OK(c) do { n++; if (!(c)) { bad++; printf("FALHOU linha %d: %s\n", __LINE__, #c); } } while (0)
static std::string slurp(char const* p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
int main(int, char** a) {
    // ---- list (format of the public sheet: everything quoted)
    DemonList t;
    OK(t.load("\"ID\",\"Level name\",\"Creator\",\"Song name\",\"Official Difficulty\",\"Tier\",\"Enjoyment\"\r\n"
        "\"1\",\"Clubstep\",\"RobTop\",\"Clubstep\",\"Official\",\"2.84\",\"6.55\"\n\"13519\",\"The \"\"Nightmare\"\", x\",\"Jax\",\"Polargeist\",\"Easy\",\"1.04\",\"\"\n"
        "\"9\",\"sem tier\",\"-\",\"-\",\"Easy\",\"\",\"\"\nlixo\n\"57\",\"Virgula\",\"a\",\"b\",\"Medium\",\"6,82\",\"6,60\""));
    OK(t.all.size() == 3); OK(t.get(13519)->name == "The \"Nightmare\", x"); OK(t.get(13519)->enjoy < 0);
    OK(std::abs(t.get(57)->tier - 6.82f) < .001f); OK(t.get(1)->official); OK(!t.get(9));
    OK(!t.load("")); OK(t.all.size() == 3);
    DemonList l;
    OK(l.load(slurp(a[1]))); printf("%zu demons\n", l.all.size());
    for (int d = 0; d < 5; d++) { OK(band(l.posOf(d, l.tierAt(d, .05f))) == 0); OK(band(l.posOf(d, l.tierAt(d, .5f))) == 1); OK(band(l.posOf(d, l.tierAt(d, .95f))) == 2); }
    OK(l.search("bloodbath", -1, 5)[0]->name == "Bloodbath"); OK(l.search("10565740", -1, 5)[0]->id == 10565740);
    OK(l.search("  BLOOD ", 4, 50).size() > 1); OK(l.search("zzzzqqq", -1, 5).empty()); OK(l.search("", 0, 30).size() == 30);
    // ---- routes
    OK(std::abs(skillOf({ 1, 5, 3, 4 }) - 4) < .001f); OK(skillOf({}) < 1);
    int bb = 10565740;
    // A made-up server: about half are XL, a third long, some medium, few platformers, two player and deleted levels.
    std::unordered_map<int, Meta> server;
    for (auto& d : l.all) { unsigned h = unsigned(d.id) * 2654435761u >> 16; Meta m; int k = int(h % 100); m.len = k < 45 ? 4 : k < 80 ? 3 : k < 92 ? 2 : k < 95 ? 1 : 5; m.two = h % 37 == 0; m.gone = h % 41 == 0; m.downloads = int(h * 7919u % 1000000u); server[d.id] = m; }
    auto known = [&](int id) -> Meta const* { auto i = server.find(id); return i == server.end() ? nullptr : &i->second; };
    auto build = [&](float from, Goal g, int pace, int count, Filter f, std::function<bool(int)> isDone, unsigned seed) {
        std::mt19937 rng(seed); std::vector<int> r; std::set<int> used { g.id };
        for (auto& s : planRoute(l, from, g, pace, count)) {
            if (s.fixed) { r.push_back(s.fixed); continue; }
            auto c = candidates(l, s, f, [&](int id) { return isDone(id) || id == g.id; }, rng, 40);
            auto u = [&](int id) { return used.count(id) > 0; };
            int id = choose(c, f, known, u, true); if (!id) id = choose(c, f, known, u, false);
            if (id) { r.push_back(id); used.insert(id); }
        }
        orderRoute(l, r); return r;
    };
    auto none = [](int) { return false; };
    int lenBad = 0, total = 0;
    for (int pace = 0; pace < 3; pace++) for (unsigned seed = 1; seed < 6; seed++) for (float from : { .5f, 3.f, 11.f, 23.5f, 30.f }) for (int len : { 7, 4, 6, 1 }) for (int style = 0; style < 4; style++) {
        std::set<int> done; for (auto& d : l.all) if (d.tier < from && d.id % 3 == 0) done.insert(d.id);
        auto isDone = [&](int id) { return done.count(id) > 0; };
        for (Goal g : { Goal { bb }, Goal { 0, 3, 0 }, Goal { 0, 4, 1 } }) {
            auto r = build(from, g, pace, 0, { len, style, 0 }, isDone, seed);
            if (r.empty()) { OK(!"rota vazia"); continue; }
            OK(int(r.size()) == routeSize(from, goalTier(l, g), pace));
            OK(std::set<int>(r.begin(), r.end()).size() == r.size());
            float last = -1; bool up = true, clean = true, play = true;
            for (size_t i = 0; i < r.size(); i++) { auto d = l.get(r[i]); if (i + 1 < r.size() && d->tier < last) up = false; last = d->tier; if (r[i] == bb) continue; if (isDone(d->id)) clean = false; if (!playable(server[r[i]])) play = false; total++; if (!metaFits(server[r[i]], { len, 0, 0 })) lenBad++; }
            OK(up); OK(clean); OK(play);
            if (g.id) OK(r.back() == bb); else { OK(l.get(r.back())->diff == g.diff); OK(band(l.get(r.back())->pos) == g.band); }
        }
    }
    printf("duracao fora do pedido: %d de %d\n", lenBad, total); OK(lenBad * 100 < total);
    // number of levels chosen by the player
    for (int c : { 1, 2, 3, 10, 25, 50, 100 }) for (float from : { .5f, 11.f, 23.8f, 30.f }) for (unsigned seed = 1; seed < 4; seed++) {
        auto r = build(from, { bb }, 1, c, { 6, 0, 0 }, none, seed);
        OK(int(r.size()) == c); OK(r.back() == bb); OK(std::set<int>(r.begin(), r.end()).size() == r.size());
    }
    OK(planRoute(l, 1, { bb }, 1, 5000).size() == 100);
    // styles really change the choice
    auto avg = [&](Filter f, auto get) { double a = 0; int n = 0; for (unsigned s = 1; s < 30; s++) for (int id : build(6, { bb }, 1, 0, f, none, s)) if (id != bb) { a += get(id); n++; } return a / n; };
    auto pos = [&](int id) { return double(l.get(id)->pos); }; auto enj = [&](int id) { return double(l.get(id)->enjoy); }; auto dls = [&](int id) { return double(server[id].downloads); };
    printf("posicao no tier: normal %.2f, faceis %.2f | diversao: normal %.1f, divertidos %.1f | downloads: normal %.0f, famosos %.0f\n", avg({ 7, 0, 0 }, pos), avg({ 7, Easy, 0 }, pos), avg({ 7, 0, 0 }, enj), avg({ 7, Fun, 0 }, enj), avg({ 7, 0, 0 }, dls), avg({ 7, Famous, 0 }, dls));
    OK(avg({ 7, Easy, 0 }, pos) < avg({ 7, 0, 0 }, pos) - .1); OK(avg({ 7, Fun, 0 }, enj) > avg({ 7, 0, 0 }, enj)); OK(avg({ 7, Famous, 0 }, dls) > 1.4 * avg({ 7, 0, 0 }, dls));
    OK(avg({ 7, 0, 1 }, [&](int id) { return double(id < ID_21); }) > .95); OK(avg({ 7, 0, 2 }, [&](int id) { return double(id >= ID_22); }) > .95);
    { auto r = build(6, { bb }, 0, 0, { 7, 0, 0 }, none, 3); for (size_t i = 0; i + 1 < r.size(); i++) { auto st = swapPlan(l, r, i, { bb }); OK(st.lo < st.t && st.t < st.hi); std::mt19937 rng(1); auto c = candidates(l, st, {}, [&](int id) { return std::find(r.begin(), r.end(), id) != r.end(); }, rng, 12); OK(!c.empty()); } }
    // ---- records
    { std::vector<Run> v; OK(addRun(v, { 1, 0, 40, 1 })); OK(!addRun(v, { 1, 0, 40, 2 })); OK(!addRun(v, { 1, 10, 30, 2 })); OK(addRun(v, { 1, 35, 80, 2 })); OK(addRun(v, { 1, 0, 63, 3 })); OK(bestFromZero(v, 1) == 63);
      OK(partsToCover(v, 1, 63) == 0); OK(addRun(v, { 1, 50, 100, 4 })); OK(partsToCover(v, 1, 63) == 2); OK(partsToCover(v, 1, 40) == 3 || partsToCover(v, 1, 40) == 2); OK(partsToCover(v, 1, 100) == 1); OK(partsToCover(v, 2, 0) == 0);
      OK(addRun(v, { 1, 30, 100, 5 })); OK(v.size() == 3); OK(bestPart(v, 1).from == 30); OK(progressTier(20, 49) == 0); OK(progressTier(20, 90) > 19); OK(progressTier(20, 50) < 18); OK(!addRun(v, { 1, 50, 50, 1 })); OK(!addRun(v, { 1, 0, 120, 1 })); OK(addRun(v, { 2, 5, 9, 1 })); }
    OK(routeSize(11, 24, 0) > routeSize(11, 24, 1)); OK(routeSize(11, 24, 1) > routeSize(11, 24, 2)); OK(routeSize(20, 5, 1) == 1);
    auto e = l.get(bb); OK(feltTier(l, *e, 5) > e->tier); OK(feltTier(l, *e, 1) < e->tier); OK(feltTier(l, *e, 0) == e->tier);
    // ---- StartPos, on a real level
    auto lv = slurp(a[2]);
    auto m = readLevel(lv);
    printf("level: %zu objetos, %zu StartPos, fim %.0f, modos %zu\n", m.objs.size(), m.sps.size(), m.end, m.mode.size());
    OK(m.sps.size() == 5);
    for (auto& s : m.sps) printf("  x %.0f modo %d vel %d -> bug %d\n", s.x, s.mode, s.speed, int(bugOf(s, m)));
    auto c = judge(5, readLevel(lv), m, true);
    OK(c.share > .999f); OK(c.good.size() + size_t(c.bugged) == 5);
    // made-up level: cube at start, ship at 1000, 3x at 1500, mini at 2000, wave at 3000
    std::string base = "kA2,0,kA3,0,kA4,0,kA8,0;1,13,2,1000,3,100;1,203,2,1500,3,100;1,101,2,2000,3,100;1,660,2,3000,3,100;";
    for (int i = 0; i < 200; i++) base += "1,1,2," + std::to_string(15 + 30 * i) + ",3,15;";
    auto sp = [](float x, float y, int mode, int speed, int mini) { return "1,31,2," + std::to_string(x) + ",3," + std::to_string(y) + ",kA2," + std::to_string(mode) + ",kA3," + std::to_string(mini) + ",kA8,0,kA4," + std::to_string(speed) + ",kA21,1,kA11,0;"; };
    auto o = readLevel(base);
    auto one = [&](std::string s) { return bugOf(readLevel(base + s).sps[0], o); };
    OK(one(sp(500, 45, 0, 0, 0)) == Bug::None); OK(one(sp(1200, 100, 1, 0, 0)) == Bug::None); OK(one(sp(1200, 100, 0, 0, 0)) == Bug::Mode);
    OK(one(sp(1700, 100, 1, 0, 0)) == Bug::Speed); OK(one(sp(1700, 100, 1, 3, 0)) == Bug::None); OK(one(sp(2500, 100, 1, 3, 0)) == Bug::Mini);
    OK(one(sp(990, 100, 1, 0, 0)) == Bug::None); OK(one(sp(1010, 100, 0, 0, 0)) == Bug::None); OK(one(sp(495, 15, 0, 0, 0)) == Bug::Inside);
    OK(one(sp(20, 45, 0, 0, 0)) == Bug::Outside); OK(one(sp(3500, 100, 4, 3, 1)) == Bug::None);
    std::string all; for (int i = 0; i < 30; i++) all += sp(3100 + 90 * i, 100, 4, 3, 1);
    auto big = judge(1, readLevel(base + all), o, true), few = judge(2, readLevel(base + sp(500, 45, 0, 0, 0) + sp(1200, 100, 0, 0, 0)), o, true);
    OK(big.good.size() == 30 - 0 || big.good.size() > 25); OK(few.good.size() == 1); OK(few.bugged == 1);
    OK(bestPack({ few, big }, 0, o.end).sps.size() == 4); OK(bestPack({ few, big }, 1, o.end).sps.size() == 9);
    auto many = bestPack({ few, big }, 2, o.end); OK(many.from == 1); OK(many.sps.size() == big.good.size() + 1); OK(many.sps[0].x == 500);
    auto str = packString(many); OK(std::count(str.begin(), str.end(), ';') == long(many.sps.size())); OK(str.find("kA21,1") == std::string::npos);
    // a different level never enters
    std::string other = "kA2,0;"; for (int i = 0; i < 200; i++) other += "1,1,2," + std::to_string(20 + 30 * i) + ",3,75;";
    auto wrong = judge(3, readLevel(other + sp(500, 45, 0, 0, 0)), o, true); OK(wrong.share < .1f); OK(bestPack({ wrong }, 2, o.end).sps.empty());
    // low detail copy
    std::string ldm = base.substr(0, base.size() / 2); ldm = ldm.substr(0, ldm.rfind(';') + 1); OK(judge(4, readLevel(ldm + sp(500, 45, 0, 0, 0)), o, true).share > .99f);
    // huge level
    std::string huge = base; huge.reserve(40 << 20); for (int i = 0; i < 400000; i++) huge += "1,1764,2," + std::to_string(i % 60000) + ".5,3," + std::to_string(i % 900) + ",21,1010,24,5,57,12.33,155,1;";
    auto t0 = std::chrono::steady_clock::now(); auto h = readLevel(huge); auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("400 mil objetos (%zu MB): %.0f ms\n", huge.size() >> 20, ms); OK(h.objs.size() == 400204);
    OK(readLevel("").sps.empty()); OK(readLevel(";;;1,31;1;,,,").sps.size() <= 1);
    printf("%d testes, %d falhas\n", n, bad);
    return bad != 0;
}
