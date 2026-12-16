#include "gen.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>

namespace lzf {
namespace {

// Player speeds in units per second (30 units = 1 block).
constexpr double SPD[5] = { 251.16, 311.58, 387.42, 468.0, 576.0 };
constexpr int SPD_ID[5] = { 200, 201, 202, 203, 1334 };
constexpr int MODE_ID[8] = { 12, 13, 47, 111, 660, 745, 1331, 1933 };
constexpr const char* DIFF_NAME[7] = { "Easy", "Normal", "Hard", "Harder", "Insane", "Demon", "Extreme Demon" };
constexpr const char* MODE_NAME[8] = { "cube", "ship", "ball", "ufo", "wave", "robot", "spider", "swing" };

// Per difficulty tuning (index = diff).
constexpr double TS[7] = { 0.075, 0.062, 0.05, 0.042, 0.034, 0.027, 0.02 };    // timing slack, seconds
constexpr double SHIP_SLACK[7] = { 48, 40, 33, 27, 22, 18, 14 };               // flying vertical slack, units
constexpr double SPIKE_P[7] = { 0.18, 0.24, 0.32, 0.4, 0.5, 0.6, 0.7 };
constexpr double RUN_T[7] = { 0.45, 0.35, 0.26, 0.2, 0.14, 0.08, 0.04 };       // cube run before a jump, s
constexpr double WAVE_T[7] = { 0.32, 0.26, 0.2, 0.16, 0.12, 0.09, 0.07 };      // shortest wave segment, s
constexpr double DWELL_T[7] = { 0.5, 0.42, 0.34, 0.27, 0.21, 0.16, 0.12 };     // ball/spider dwell, s
constexpr int AUTO_SPEED[7] = { 1, 1, 2, 2, 2, 3, 3 };

constexpr double G_CUBE = 0.958199 * 3600.0; // u/s^2
constexpr double V_JUMP = 11.180032 * 60.0;  // u/s
constexpr double TOP = 300.0;

constexpr int ID_BLOCK = 1, ID_SPIKE = 8, ID_SAW = 89, ID_ORB = 36;
constexpr int ID_MINI = 101, ID_NORMAL = 99, ID_COLOR = 899;
constexpr int BLOCK_CH = 1;

// Occupied space of every possible player position (with slack).
struct Env {
    static constexpr double W = 5.0;
    std::vector<std::vector<std::pair<float, float>>> cols;

    void add(double xa, double xb, double ya, double yb) {
        if (xb < xa) std::swap(xa, xb);
        if (yb < ya) std::swap(ya, yb);
        int a = std::max(0, int(std::floor(xa / W)));
        int b = std::max(0, int(std::floor(xb / W)));
        if (b >= int(cols.size())) cols.resize(b + 1);
        for (int i = a; i <= b; ++i) {
            auto& v = cols[i];
            bool done = false;
            for (auto& iv : v) {
                if (ya <= iv.second + 2 && yb >= iv.first - 2) {
                    iv.first = std::min<float>(iv.first, float(ya));
                    iv.second = std::max<float>(iv.second, float(yb));
                    done = true;
                    break;
                }
            }
            if (!done) v.push_back({ float(ya), float(yb) });
        }
    }
    bool hits(double xa, double xb, double ya, double yb) const {
        int a = std::max(0, int(std::floor(xa / W)));
        int b = int(std::floor(xb / W));
        for (int i = a; i <= b && i < int(cols.size()); ++i)
            for (auto& iv : cols[i])
                if (ya < iv.second && yb > iv.first) return true;
        return false;
    }
    bool span(double xa, double xb, double& lo, double& hi) const {
        int a = std::max(0, int(std::floor(xa / W)));
        int b = int(std::floor(xb / W));
        bool any = false;
        lo = 1e9; hi = -1e9;
        for (int i = a; i <= b && i < int(cols.size()); ++i)
            for (auto& iv : cols[i]) {
                lo = std::min<double>(lo, iv.first);
                hi = std::max<double>(hi, iv.second);
                any = true;
            }
        return any;
    }
};

using Pts = std::vector<std::pair<double, double>>;

struct Gen {
    Params p;
    std::mt19937 rng;
    Result res;
    Env env;
    std::vector<double> terr; // cube terrain tops per 30-unit column

    double x = 0, py = 15;
    int speed = 1, mode = CUBE;
    bool mini = false, first = true;
    double shipS = 0, cubeH = 0;

    double uni(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }
    int irand(int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); }
    bool chance(double q) { return uni(0, 1) < q; }
    double v() const { return SPD[speed]; }
    double slackX() const { return v() * TS[p.diff]; }
    double spikeP() const { return std::min(0.95, SPIKE_P[p.diff] * p.density); }

    void put(int id, double ox, double oy, double rot = 0, int color = 0, std::string extra = {}) {
        res.objs.push_back({ id, ox, oy, rot, color, std::move(extra) });
    }
    void block(double cx, double cy) { put(ID_BLOCK, cx, cy, 0, BLOCK_CH); }
    void spikeUp(double cx, double base) { put(ID_SPIKE, cx, base + 15); }
    void spikeDown(double cx, double top) { put(ID_SPIKE, cx, top - 15, 180); }
    bool fitsUp(double cx, double base) const { return !env.hits(cx - 7, cx + 7, base, base + 24); }
    bool fitsDown(double cx, double top) const { return !env.hits(cx - 7, cx + 7, top - 24, top); }

    void addPath(Pts const& pts, double hw, double hh, double sx, double sy, bool nominal) {
        for (auto& [px, y] : pts) env.add(px - hw - sx, px + hw + sx, y - hh - sy, y + hh + sy);
        if (nominal) res.path.insert(res.path.end(), pts.begin(), pts.end());
    }

    // Solid walls above and below whatever the player can occupy.
    void walls(double xa, double xb, double topLimit) {
        int c0 = int(std::ceil(xa / 30)), c1 = int(std::floor(xb / 30));
        double sawCool = 0;
        for (int c = c0; c < c1; ++c) {
            double L = c * 30.0, R = L + 30, cx = L + 15;
            double lo, hi;
            if (!env.span(L, R, lo, hi)) continue;
            double fTop = std::floor(lo / 7.5) * 7.5;
            double cBot = std::ceil(hi / 7.5) * 7.5;
            if (fTop >= 15)
                for (double t = fTop; t > 0; t -= 30) block(cx, t - 15);
            bool ceil = cBot <= topLimit - 15;
            if (ceil)
                for (double b = cBot; b < topLimit; b += 30) block(cx, b + 15);

            bool used = false;
            if (cx > sawCool && cBot - fTop >= 105 && chance(0.13 * p.density)) {
                bool onFloor = !ceil || chance(0.5);
                double cy = onFloor ? fTop : cBot, r = 27;
                if (!env.hits(cx - r, cx + r, cy - r, cy + r)) {
                    put(ID_SAW, cx, cy);
                    used = true;
                    sawCool = cx + 90;
                }
            }
            if (!used) {
                if (chance(spikeP()) && fitsUp(cx, std::max(0.0, fTop))) spikeUp(cx, std::max(0.0, fTop));
                if (ceil && chance(spikeP()) && fitsDown(cx, cBot)) spikeDown(cx, cBot);
            }
        }
    }

    // ---------------- flying: ship / ufo / swing ----------------
    void ship(int m, double len) {
        double vel = v();
        double hh = m == UFO ? 15 : 12, hw = 15;
        double mul = m == UFO ? 1.6 : m == SWING ? 1.35 : 1.0;
        double sy = SHIP_SLACK[p.diff] * mul, sx = slackX();
        double smax = m == UFO ? 0.35 : 0.6;
        double ypp = 1100.0 / (vel * vel);
        double lo = hh + 3, hi = TOP - hh - sy - 20;
        double xa = x, xb = x + len, y = py, s = shipS, target = y, segEnd = xa;
        Pts pts;
        for (double cx = xa; cx <= xb; cx += 3) {
            if (cx >= segEnd) {
                segEnd = cx + vel * uni(0.3, 0.9);
                if (cx > xb - vel * 1.1) target = 45;
                else target = chance(0.15) ? y : uni(lo + sy + 15, hi - 10);
            }
            double ts = std::clamp((target - y) / (vel * 0.35), -smax, smax);
            double d = ypp * 3;
            s += std::clamp(ts - s, -d, d);
            y += s * 3;
            if (y < lo) { y = lo; s = std::max(s, 0.0); }
            if (y > hi) { y = hi; s = std::min(s, 0.0); }
            pts.push_back({ cx, y });
        }
        addPath(pts, hw, hh, sx, sy, true);
        walls(xa + vel * 0.2, xb, TOP);
        shipS = s;
        x = xb;
        py = y;
    }

    // ---------------- wave ----------------
    void wave(double len, bool mn) {
        double vel = v(), slope = mn ? 2.0 : 1.0, hw = mn ? 4.0 : 6.0;
        double sx = slackX(), sy = sx * slope + 2;
        double lo = 30 + hw, hi = TOP - 30 - hw;
        double tmin = WAVE_T[p.diff], tmax = tmin * 3.2;
        double xa = x, xb = x + len, cx = xa, y = py;
        int dir = y < 150 ? 1 : -1;
        Pts pts;
        int guard = 0;
        while (cx < xb && guard++ < 10000) {
            double L = vel * uni(tmin, tmax);
            if (cx > xb - vel * 0.8 && y > 90) { dir = -1; L = std::max(L, (y - 60) / slope); }
            double ny = y + dir * L * slope;
            if (ny > hi) L = (hi - y) / slope;
            else if (ny < lo && y >= lo) L = (y - lo) / slope;
            if (L < vel * tmin * 0.5) { dir = -dir; continue; }
            L = std::min(L, xb - cx);
            for (double t = 0; t < L; t += 2) pts.push_back({ cx + t, y + dir * t * slope });
            cx += L;
            y += dir * L * slope;
            dir = -dir;
        }
        pts.push_back({ cx, y });
        addPath(pts, hw, hw, sx, sy, true);
        walls(xa + 30, xb, TOP);
        shipS = 0;
        x = xb;
        py = y;
    }

    // ---------------- ball / spider ----------------
    void flip(int m, double len) {
        double vel = v(), sx = slackX();
        double H = 30.0 * (p.diff >= 5 ? irand(3, 4) : irand(3, 5));
        double F = 0, C = F + H;
        double xa = x, xb = x + len, cx = xa;
        double dmin = vel * DWELL_T[p.diff], dmax = dmin * 3;
        bool up = false;
        int guard = 0;
        while ((cx < xb - vel * 0.5 || up) && guard++ < 2000) {
            double sw = cx + uni(dmin, dmax);
            double yc = up ? C - 15 : F + 15;
            Pts seg;
            for (double t = cx; t <= sw; t += 4) seg.push_back({ t, yc });
            addPath(seg, 15, 15, sx, 3, true);
            double land = sw;
            if (m == SPIDER) {
                env.add(sw - sx - 15, sw + sx + 15, F, C);
                res.path.push_back({ sw, up ? F + 15 : C - 15 });
            } else {
                for (double g : { 1500.0, 2300.0, 3400.0 }) {
                    for (double sh : { -sx, 0.0, sx }) {
                        double bx = sw + sh, by = yc, vy = 0, dirY = up ? -1 : 1;
                        Pts bp;
                        for (int i = 0; i < 2000; ++i) {
                            vy = std::clamp(vy + dirY * g / 240.0, -1000.0, 1000.0);
                            by += vy / 240.0;
                            bx += vel / 240.0;
                            if (by >= C - 15) { by = C - 15; bp.push_back({ bx, by }); break; }
                            if (by <= F + 15) { by = F + 15; bp.push_back({ bx, by }); break; }
                            if (i % 2 == 0) bp.push_back({ bx, by });
                        }
                        addPath(bp, 15, 15, 0, 3, g == 2300.0 && sh == 0.0);
                        land = std::max(land, bx);
                    }
                }
            }
            cx = land + (m == SPIDER ? 0 : 4);
            up = !up;
        }
        Pts tail;
        for (double t = cx; t <= xb; t += 4) tail.push_back({ t, F + 15 });
        addPath(tail, 15, 15, sx, 3, true);
        xb = std::max(xb, cx + 10);

        // ceiling + hazards
        int c0 = int(std::floor(xa / 30)), c1 = int(std::floor(xb / 30));
        for (int c = c0; c < c1; ++c) {
            double mx = c * 30.0 + 15;
            block(mx, C + 15);
            block(mx, C + 45);
            bool bump = chance(0.22 * p.density) && !env.hits(mx - 16, mx + 16, F, F + 30 + 26);
            if (bump) {
                block(mx, F + 15);
                if (chance(0.7)) spikeUp(mx, F + 30);
            } else if (chance(spikeP() + 0.1) && fitsUp(mx, F)) {
                spikeUp(mx, F);
            }
            bool hang = chance(0.22 * p.density) && !env.hits(mx - 16, mx + 16, C - 30 - 26, C);
            if (hang) {
                block(mx, C - 15);
                if (chance(0.7)) spikeDown(mx, C - 30);
            } else if (chance(spikeP() + 0.1) && fitsDown(mx, C)) {
                spikeDown(mx, C);
            }
        }
        x = xb;
        py = F + 15;
    }

    // ---------------- cube ----------------
    double topAt(int c) const { return (c >= 0 && c < int(terr.size())) ? terr[c] : 0.0; }
    void setTerr(int from, int to, double h) {
        if (to >= int(terr.size())) terr.resize(to + 1, 0.0);
        for (int c = std::max(0, from); c <= to; ++c) terr[c] = h;
    }
    double support(double px) const {
        int a = int(std::floor((px - 14) / 30)), b = int(std::floor((px + 14) / 30));
        double s = 0;
        for (int c = a; c <= b; ++c) s = std::max(s, topAt(c));
        return s;
    }
    bool inWall(double px, double bottom) const {
        int a = int(std::floor((px - 12) / 30)), b = int(std::floor((px + 12) / 30));
        for (int c = a; c <= b; ++c)
            if (topAt(c) > bottom + 2) return true;
        return false;
    }

    struct Var { double jdx, odx, vmul, gmul; };

    // Simulates one try: run from (x0, grounded at h), click at jumpX, optional orb.
    bool sim(double x0, double h, double jumpX, double orbX, double orbY, Var const& vr, Pts& pts, double& landX, double& landY) {
        double px = x0, y = h + 15, vy = 0, vel = v(), dt = 1.0 / 240.0, G = G_CUBE * vr.gmul;
        bool gr = true, jumped = false, orbDone = orbX < 0, landed = false;
        for (int i = 0; i < 240 * 6; ++i) {
            if (!jumped && px >= jumpX + vr.jdx) {
                if (!gr) return false;
                vy = V_JUMP * vr.vmul;
                gr = false;
                jumped = true;
            }
            if (!orbDone && jumped && px >= orbX + vr.odx) {
                if (gr || std::abs(y - orbY) > 30) return false;
                vy = V_JUMP * vr.vmul;
                orbDone = true;
            }
            double prevBottom = y - 15;
            if (!gr) {
                vy = std::max(vy - G * dt, -900.0);
                y += vy * dt;
            }
            px += vel * dt;
            double sup = support(px);
            if (!gr) {
                if (vy <= 0 && y - 15 <= sup && prevBottom >= sup - 1) {
                    y = sup + 15;
                    vy = 0;
                    gr = true;
                    if (jumped && orbDone && !landed) { landed = true; landX = px; landY = sup; }
                }
            } else if (sup < y - 15 - 0.5) {
                gr = false;
                vy = 0;
            } else if (sup > y - 15 + 0.5) {
                return false;
            }
            if (inWall(px, y - 15)) return false;
            if (i % 2 == 0) pts.push_back({ px, y });
            if (landed) return true;
            if (y < -200) return false;
        }
        return false;
    }

    void cube(double len, bool cont) {
        double vel = v(), sx = slackX();
        double xa = x, xb = x + len;
        double h = cont ? cubeH : 0;
        int cA = int(std::floor(xa / 30)), cB = int(std::ceil((xb + 600) / 30));
        setTerr(cA, cB, h);
        double cx = xa;
        int maxSp = p.diff <= 0 ? 1 : p.diff <= 2 ? 2 : 3;

        while (cx < xb - vel * 0.9) {
            bool ok = false;
            for (int attempt = 0; attempt < 10 && !ok; ++attempt) {
                int roll = irand(0, 9);
                int act = 0; // 0 spikes, 1 up, 2 down, 3 orb
                if (roll >= 5 && roll <= 6 && h <= 90) act = 1;
                else if (roll == 7 && h >= 30) act = 2;
                else if (roll >= 8 && p.diff >= 2) act = 3;
                double tx = cx + vel * uni(RUN_T[p.diff], RUN_T[p.diff] * 2.5 + 0.08) + sx + 6;
                auto saved = terr;
                double orbX = -1, orbY = 0;
                double nh = h;
                if (act == 1) {
                    double need = 40.0;
                    double tr = (V_JUMP - std::sqrt(V_JUMP * V_JUMP - 2 * G_CUBE * need)) / G_CUBE;
                    double xr = tx + vel * tr + 15 + sx;
                    int c = int(std::ceil(xr / 30));
                    nh = h + 30;
                    setTerr(c, cB, nh);
                } else if (act == 2) {
                    int k = irand(1, std::min(3, int(h / 30)));
                    int c = int(std::ceil((tx + 20) / 30));
                    nh = h - 30 * k;
                    setTerr(c, cB, nh);
                } else if (act == 3) {
                    double to = (V_JUMP / G_CUBE) * uni(1.15, 1.5);
                    orbX = tx + vel * to;
                    orbY = h + 15 + V_JUMP * to - 0.5 * G_CUBE * to * to;
                }
                Var vars[7] = {
                    { 0, 0, 1, 1 }, { -sx, -sx, 1, 1 }, { sx, sx, 1, 1 },
                    { -sx, sx, 1, 1 }, { sx, -sx, 1, 1 },
                    { 0, 0, 1.03, 0.95 }, { 0, 0, 0.97, 1.06 },
                };
                int nv = orbX >= 0 ? 7 : 5;
                if (orbX < 0) { vars[3] = vars[5]; vars[4] = vars[6]; }
                std::vector<Pts> paths(nv);
                double maxLand = 0, minLand = 1e9;
                bool good = true;
                for (int i = 0; i < nv && good; ++i) {
                    double lx, ly;
                    if (!sim(cx, h, tx, orbX, orbY, vars[i], paths[i], lx, ly) || std::abs(ly - nh) > 1) good = false;
                    else { maxLand = std::max(maxLand, lx); minLand = std::min(minLand, lx); }
                }
                if (!good || maxLand > xb + vel * 0.5) { terr = saved; continue; }

                for (int i = 0; i < nv; ++i) addPath(paths[i], 15, 15, 2, 3, i == 0);
                double endX = maxLand + 8;
                env.add(minLand - 15, endX + 15, nh, nh + 33);
                if (orbX >= 0) put(ID_ORB, orbX, orbY);

                // hazards under the jump
                int c0 = int(std::floor(tx / 30)), c1 = int(std::floor(maxLand / 30));
                if (act == 3) {
                    for (int c = c0; c <= c1; ++c)
                        if (fitsUp(c * 30 + 15, topAt(c))) spikeUp(c * 30 + 15, topAt(c));
                } else {
                    int want = irand(std::max(1, maxSp - 1), maxSp);
                    std::vector<int> fit;
                    for (int c = c0; c <= c1; ++c)
                        if (fitsUp(c * 30 + 15, topAt(c))) fit.push_back(c);
                    if (!fit.empty()) {
                        int mid = fit[fit.size() / 2];
                        int placed = 0;
                        for (int c : fit)
                            if (std::abs(c - mid) <= want / 2 + (want % 2 == 0 ? 0 : 0) && placed < want) {
                                spikeUp(c * 30 + 15, topAt(c));
                                placed++;
                            }
                    }
                }
                h = nh;
                cx = endX;
                ok = true;
            }
            if (!ok) {
                env.add(cx - 15, cx + vel * 0.3 + 15, h, h + 33);
                cx += vel * 0.3;
            }
        }
        xb = std::max(xb, cx + 10);
        env.add(cx - 15, xb + 15, h, h + 33);
        res.path.push_back({ xb, h + 15 });

        int c0 = int(std::floor(xa / 30)), c1 = int(std::ceil(xb / 30));
        for (int c = c0; c < c1; ++c) {
            double mx = c * 30.0 + 15;
            for (double t = topAt(c); t > 0; t -= 30) block(mx, t - 15);
            // overhead dressing: hanging blocks well above every possible jump
            double lo, hi;
            if (p.diff >= 3 && c * 30.0 > xa + 60 && c * 30.0 + 30 < xb - vel * 0.7 && env.span(c * 30.0, c * 30.0 + 30, lo, hi) && chance(0.3 * p.density)) {
                double b = std::ceil((hi + 40) / 30) * 30;
                if (b + 30 <= 270 && !env.hits(mx - 16, mx + 16, b - 40, b + 30)) {
                    block(mx, b + 15);
                    if (chance(0.5) && fitsDown(mx, b)) spikeDown(mx, b);
                }
            }
        }
        setTerr(c1, cB, 0);
        cubeH = h;
        x = xb;
        py = h + 15;
    }

    // ---------------- orchestration ----------------
    void colors() {
        int r = p.r, g = p.g, b = p.b;
        if (r < 0) {
            static const int pal[7][3] = {
                { 130, 50, 255 }, { 255, 45, 70 }, { 40, 130, 255 }, { 40, 220, 120 },
                { 255, 140, 30 }, { 0, 220, 255 }, { 255, 60, 180 },
            };
            auto& c = pal[irand(0, 6)];
            r = c[0]; g = c[1]; b = c[2];
        }
        auto trig = [&](double tx, int ch, int cr, int cg, int cb) {
            char buf[96];
            std::snprintf(buf, sizeof buf, "23,%d,7,%d,8,%d,9,%d,10,0,36,1", ch, cr, cg, cb);
            put(ID_COLOR, tx, 360, 0, 0, buf);
        };
        trig(5, 1000, int(r * 0.1), int(g * 0.1), int(b * 0.1));
        trig(10, 1001, int(r * 0.18), int(g * 0.18), int(b * 0.18));
        trig(15, 1002, std::min(255, r + 90), std::min(255, g + 90), std::min(255, b + 90));
        trig(20, BLOCK_CH, r, g, b);
    }

    void portals(int m, int spd, bool mn) {
        double yP = std::clamp(py, 45.0, 150.0);
        if (spd != speed || first) put(SPD_ID[spd], x - 20, yP);
        if (mn != mini) put(mn ? ID_MINI : ID_NORMAL, x - 10, yP);
        int mid = m == ROBOT ? CUBE : m;
        if (mid != mode || first) put(MODE_ID[mid], x, yP);
    }

    void run() {
        rng.seed(p.seed);
        std::vector<int> modes = p.modes;
        if (modes.empty()) {
            if (p.diff >= 5) modes = { CUBE, WAVE, SHIP, SPIDER, WAVE, BALL };
            else if (p.diff >= 3) modes = { CUBE, SHIP, BALL, WAVE };
            else modes = { CUBE, SHIP, CUBE };
            if (p.seconds < 20) modes.resize(std::max<size_t>(1, size_t(p.seconds / 6)));
        }
        for (auto& m : modes) if (m == ROBOT) m = CUBE;

        if (p.color) colors();
        env.add(0, 150, 0, TOP);
        x = 150;
        py = 15;

        double per = p.seconds / modes.size();
        int lastMode = -1;
        for (size_t i = 0; i < modes.size(); ++i) {
            int m = modes[i];
            int chunks = std::max(1, int(std::ceil(per / 9.0)));
            for (int k = 0; k < chunks; ++k) {
                int base = p.speed >= 0 ? p.speed : AUTO_SPEED[p.diff];
                if (p.speed < 0) {
                    if ((m == SHIP || m == UFO || m == SWING) && base > 2 && chance(0.5)) base = 2;
                    if (m == WAVE && p.diff == 6 && chance(0.2)) base = 4;
                    if (p.diff >= 4 && chance(0.25)) base = std::clamp(base + (chance(0.5) ? 1 : -1), 1, 4);
                }
                bool mn = m == WAVE && (p.mini ? chance(0.7) : (p.diff >= 5 && chance(0.35)));
                bool cont = m == lastMode;
                portals(m, base, mn);
                bool floorMode = m == CUBE || m == BALL || m == SPIDER;
                speed = base;
                mini = mn;
                if (floorMode && !cont) {
                    double runw = std::max(150.0, v() * 0.4);
                    env.add(x - 25, x + runw, 0, TOP);
                    x += runw;
                    py = 15;
                } else {
                    env.add(x - 25, x + 25, py - 30, py + 30);
                }
                if (!floorMode && lastMode != m) shipS = 0;
                mode = m;
                first = false;
                double len = per / chunks * v();
                switch (m) {
                    case CUBE: cube(len, cont); break;
                    case SHIP: case UFO: case SWING: ship(m, len); break;
                    case WAVE: wave(len, mn); break;
                    case BALL: case SPIDER: flip(m, len); break;
                }
                lastMode = m;
            }
        }
        // finish: back to normal size, a short runway
        if (mini) put(ID_NORMAL, x, std::clamp(py, 45.0, 150.0));
        res.length = x + 150;
    }
};

std::string lowerAscii(std::string const& in) {
    static const std::pair<const char*, char> acc[] = {
        { "\xC3\xA1", 'a' }, { "\xC3\xA0", 'a' }, { "\xC3\xA2", 'a' }, { "\xC3\xA3", 'a' },
        { "\xC3\xA9", 'e' }, { "\xC3\xAA", 'e' }, { "\xC3\xAD", 'i' }, { "\xC3\xB3", 'o' },
        { "\xC3\xB4", 'o' }, { "\xC3\xB5", 'o' }, { "\xC3\xBA", 'u' }, { "\xC3\xA7", 'c' },
        { "\xC3\x81", 'a' }, { "\xC3\x89", 'e' }, { "\xC3\x8D", 'i' }, { "\xC3\x93", 'o' },
        { "\xC3\x9A", 'u' }, { "\xC3\x87", 'c' }, { "\xC3\x83", 'a' }, { "\xC3\x95", 'o' },
    };
    std::string s;
    for (size_t i = 0; i < in.size();) {
        bool rep = false;
        for (auto& [k, c] : acc) {
            if (in.compare(i, 2, k) == 0) { s += c; i += 2; rep = true; break; }
        }
        if (!rep) { s += char(std::tolower(static_cast<unsigned char>(in[i]))); ++i; }
    }
    return " " + s + " ";
}

} // namespace

Params parsePrompt(std::string const& prompt, uint32_t seed) {
    Params p;
    p.seed = seed;
    std::string s = lowerAscii(prompt);
    auto has = [&](const char* w) { return s.find(w) != std::string::npos; };

    bool demon = has("demon");
    if (has("extrem") || has("impossi") || has("top 1") || ((has("insan") || has("hard") || has("dificil")) && demon)) p.diff = 6;
    else if (demon) p.diff = 5;
    else if (has("insan")) p.diff = 4;
    else if (has("harder")) p.diff = 3;
    else if (has("hard") || has("dificil")) p.diff = 2;
    else if (has("normal") || has("medio")) p.diff = 1;
    else if (has("easy") || has("facil") || has(" auto ")) p.diff = 0;

    static const std::pair<const char*, int> words[] = {
        { "cube", CUBE }, { "cubo", CUBE }, { "ship", SHIP }, { "nave", SHIP }, { "ball", BALL },
        { "bola", BALL }, { "ufo", UFO }, { "ovni", UFO }, { "wave", WAVE }, { "onda", WAVE },
        { "robot", ROBOT }, { "robo", ROBOT }, { "spider", SPIDER }, { "aranha", SPIDER }, { "swing", SWING },
    };
    std::vector<std::pair<size_t, int>> found;
    for (auto& [w, m] : words) {
        size_t pos = 0;
        while ((pos = s.find(w, pos)) != std::string::npos) { found.push_back({ pos, m }); pos += 1; }
    }
    std::sort(found.begin(), found.end());
    for (auto& f : found) p.modes.push_back(f.second);
    p.modes.erase(std::unique(p.modes.begin(), p.modes.end()), p.modes.end());

    // numbers: "40s", "40 seg", "1 min", "3x", "0.5x"
    for (size_t i = 0; i < s.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i])) || (i && (std::isdigit(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '.' || s[i - 1] == ','))) continue;
        size_t j = i;
        while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '.' || s[j] == ',')) ++j;
        std::string num = s.substr(i, j - i);
        std::replace(num.begin(), num.end(), ',', '.');
        double val = std::atof(num.c_str());
        size_t k = j;
        while (k < s.size() && s[k] == ' ') ++k;
        std::string rest = s.substr(k, 8);
        std::string before = s.substr(i >= 8 ? i - 8 : 0, i >= 8 ? 8 : i);
        if (before.find("seed") != std::string::npos || before.find("semente") != std::string::npos) p.seed = uint32_t(val);
        else if (rest[0] == 'x' && k == j) {
            if (val <= 0.6) p.speed = 0;
            else if (val <= 1.4) p.speed = 1;
            else if (val <= 2.4) p.speed = 2;
            else if (val <= 3.4) p.speed = 3;
            else p.speed = 4;
        } else if (rest.rfind("min", 0) == 0) p.seconds = val * 60;
        else if (rest[0] == 's') p.seconds = val;
        i = j;
    }
    if (has("curto") || has("short")) p.seconds = 20;
    if (has("longo") || has(" long ")) p.seconds = 60;
    p.seconds = std::clamp(p.seconds, 5.0, 180.0);
    if (p.speed < 0) {
        if (has("muito rapido") || has("very fast")) p.speed = 4;
        else if (has("rapido") || has("fast")) p.speed = 3;
        else if (has("lento") || has("slow")) p.speed = 0;
    }
    if (has("mini")) p.mini = true;
    if (has("sem cor") || has("no color") || has("sem deco") || has("no deco")) p.color = false;
    if (has("denso") || has("dense") || has("cheio") || has("spam")) p.density = 1.35;
    if (has("limpo") || has("clean") || has("simples") || has("simple")) p.density = 0.6;

    static const struct { const char* w; int r, g, b; } themes[] = {
        { "roxo", 130, 50, 255 }, { "purple", 130, 50, 255 }, { "vermelh", 255, 45, 70 }, { "red", 255, 45, 70 },
        { "azul", 40, 130, 255 }, { "blue", 40, 130, 255 }, { "verde", 40, 220, 120 }, { "green", 40, 220, 120 },
        { "laranja", 255, 140, 30 }, { "orange", 255, 140, 30 }, { "rosa", 255, 60, 180 }, { "pink", 255, 60, 180 },
        { "ciano", 0, 220, 255 }, { "cyan", 0, 220, 255 }, { "amarel", 255, 220, 40 }, { "yellow", 255, 220, 40 },
        { "branco", 230, 230, 230 }, { "white", 230, 230, 230 }, { "preto", 70, 70, 80 }, { "dark", 70, 70, 80 },
    };
    for (auto& t : themes) if (has(t.w)) { p.r = t.r; p.g = t.g; p.b = t.b; break; }
    return p;
}

std::string describe(Params const& p) {
    std::string m;
    if (p.modes.empty()) m = "mixed";
    for (size_t i = 0; i < p.modes.size(); ++i) {
        if (i) m += " > ";
        m += MODE_NAME[p.modes[i]];
    }
    static const char* sp[5] = { "0.5x", "1x", "2x", "3x", "4x" };
    char buf[256];
    std::snprintf(buf, sizeof buf, "%s | %s | %ds | %s%s", DIFF_NAME[p.diff], m.c_str(), int(p.seconds),
        p.speed >= 0 ? sp[p.speed] : "auto speed", p.mini ? " | mini" : "");
    return buf;
}

Result generate(Params const& p) {
    Gen g;
    g.p = p;
    g.run();
    return std::move(g.res);
}

std::string toLevelString(std::vector<Obj> const& objs, double offsetX) {
    std::string out;
    out.reserve(objs.size() * 40);
    char buf[160];
    for (auto& o : objs) {
        int n = std::snprintf(buf, sizeof buf, "1,%d,2,%.2f,3,%.2f", o.id, o.x + offsetX, o.y);
        out.append(buf, n);
        if (o.rot != 0) { n = std::snprintf(buf, sizeof buf, ",6,%g", o.rot); out.append(buf, n); }
        if (o.color) { n = std::snprintf(buf, sizeof buf, ",21,%d", o.color); out.append(buf, n); }
        if (!o.extra.empty()) { out += ','; out += o.extra; }
        out += ';';
    }
    return out;
}

} // namespace lzf
