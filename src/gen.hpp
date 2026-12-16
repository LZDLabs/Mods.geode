#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace lzf {
    enum Mode { CUBE = 0, SHIP, BALL, UFO, WAVE, ROBOT, SPIDER, SWING };

    struct Obj {
        int id;
        double x, y;
        double rot = 0;
        int color = 0;
        std::string extra;
    };

    struct Params {
        int diff = 6;              // 0 easy .. 6 extreme demon
        std::vector<int> modes;    // empty = auto mix
        double seconds = 30;
        int speed = -1;            // 0..4 = 0.5x..4x, -1 auto
        bool mini = false;
        bool color = true;
        int r = -1, g = -1, b = -1;
        uint32_t seed = 0;
        double density = 1.0;
    };

    struct Result {
        std::vector<Obj> objs;
        std::vector<std::pair<double, double>> path; // nominal player path (debug/preview)
        double length = 0;
    };

    Params parsePrompt(std::string const& prompt, uint32_t seed);
    std::string describe(Params const& p);
    Result generate(Params const& p);
    std::string toLevelString(std::vector<Obj> const& objs, double offsetX);
}
