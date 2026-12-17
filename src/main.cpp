#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#ifdef GEODE_IS_ANDROID
#include <dlfcn.h>
#include <fstream>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#ifdef GEODE_IS_WINDOWS
#include <Windows.h>
#endif

using namespace geode::prelude;

namespace tb {
    using Clock = std::chrono::steady_clock;
    bool g_applied = false, g_shown = false;
    std::vector<std::string> g_status;

    bool setting(char const* key) { return Mod::get()->getSettingValue<bool>(key); }

#ifdef GEODE_IS_ANDROID
    struct Hint {
        void* (*getManager)() = nullptr;
        void* (*createSession)(void*, int32_t const*, size_t, int64_t) = nullptr;
        int (*updateTarget)(void*, int64_t) = nullptr;
        int (*report)(void*, int64_t) = nullptr;
        void* session = nullptr;
        int64_t target = 0;
        uint32_t frames = 0;
    } g_hint;

    struct SchedAttr {
        uint32_t size;
        uint32_t policy;
        uint64_t flags;
        int32_t nice;
        uint32_t priority;
        uint64_t runtime, deadline, period;
        uint32_t utilMin, utilMax;
    };

    int64_t targetNanos() {
        double iv = CCDirector::get()->getAnimationInterval();
        if (iv <= 0.001 || iv > 0.1) iv = 1.0 / 60.0;
        return int64_t(iv * 1e9);
    }

    int boostPriority(pid_t tid) {
        for (int n : { -10, -8, -6, -4, -2 })
            if (setpriority(PRIO_PROCESS, tid, n) == 0) return n;
        return 0;
    }

    bool utilClamp(pid_t tid) {
#ifdef __NR_sched_setattr
        SchedAttr a {};
        a.size = sizeof a;
        a.flags = 0x08 | 0x10 | 0x20; // keep policy, keep params, util clamp min
        a.utilMin = 384;
        a.utilMax = 1024;
        return syscall(__NR_sched_setattr, tid, &a, 0) == 0;
#else
        return false;
#endif
    }

    std::string pinFastCores(pid_t tid) {
        long n = sysconf(_SC_NPROCESSORS_CONF);
        if (n <= 1 || n > 64) return "";
        std::vector<long> freq(n, 0);
        long lo = 0, hi = 0;
        for (long i = 0; i < n; i++) {
            std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/cpuinfo_max_freq");
            long v = 0;
            if (f >> v) freq[i] = v;
            if (v > 0) { lo = lo ? std::min(lo, v) : v; hi = std::max(hi, v); }
        }
        if (hi <= 0 || lo == hi) return "";
        cpu_set_t set;
        CPU_ZERO(&set);
        std::string list;
        for (long i = 0; i < n; i++) {
            if (freq[i] > lo) {
                CPU_SET(i, &set);
                list += (list.empty() ? "" : ",") + std::to_string(i);
            }
        }
        if (list.empty() || sched_setaffinity(tid, sizeof set, &set) != 0) return "";
        return list;
    }

    bool setupHint(pid_t tid) {
        void* lib = dlopen("libandroid.so", RTLD_NOW);
        if (!lib) return false;
        g_hint.getManager = reinterpret_cast<decltype(g_hint.getManager)>(dlsym(lib, "APerformanceHint_getManager"));
        g_hint.createSession = reinterpret_cast<decltype(g_hint.createSession)>(dlsym(lib, "APerformanceHint_createSession"));
        g_hint.updateTarget = reinterpret_cast<decltype(g_hint.updateTarget)>(dlsym(lib, "APerformanceHint_updateTargetWorkDuration"));
        g_hint.report = reinterpret_cast<decltype(g_hint.report)>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
        if (!g_hint.getManager || !g_hint.createSession || !g_hint.updateTarget || !g_hint.report) return false;
        void* mgr = g_hint.getManager();
        if (!mgr) return false;
        int32_t t = tid;
        g_hint.target = targetNanos();
        g_hint.session = g_hint.createSession(mgr, &t, 1, g_hint.target);
        return g_hint.session != nullptr;
    }
#endif

    // Runs once, on the game thread (first frame).
    void apply() {
        g_applied = true;
#ifdef GEODE_IS_ANDROID
        pid_t tid = gettid();
        if (setting("boost-priority")) {
            int n = boostPriority(tid);
            g_status.push_back(n ? fmt::format("Prio {}", n) : "no prio");
            g_status.push_back(utilClamp(tid) ? "Boost" : "no boost");
        }
        if (setting("big-cores")) {
            auto cores = pinFastCores(tid);
            g_status.push_back(cores.empty() ? "all cores" : "Cores " + cores);
        }
        if (setting("perf-hint")) {
            g_status.push_back(setupHint(tid) ? "Hints" : "no hints");
        }
#elif defined(GEODE_IS_WINDOWS)
        if (setting("boost-priority")) {
            bool ok = SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
            SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
            g_status.push_back(ok ? "Prio high" : "no prio");
        }
#endif
        for (auto& s : g_status) log::info("LZ Turbo: {}", s);
    }
}

class $modify(TBDirector, CCDirector) {
    void drawScene() {
        if (!tb::g_applied) tb::apply();
#ifdef GEODE_IS_ANDROID
        if (tb::g_hint.session) {
            auto start = tb::Clock::now();
            CCDirector::drawScene();
            int64_t work = std::chrono::duration_cast<std::chrono::nanoseconds>(tb::Clock::now() - start).count();
            if (work > 0 && work < 1000000000LL) tb::g_hint.report(tb::g_hint.session, work);
            if (++tb::g_hint.frames % 300 == 0) {
                int64_t t = tb::targetNanos();
                if (t != tb::g_hint.target) {
                    tb::g_hint.target = t;
                    tb::g_hint.updateTarget(tb::g_hint.session, t);
                }
            }
            return;
        }
#endif
        CCDirector::drawScene();
    }
};

class $modify(TBPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        if (!tb::g_shown && tb::setting("show-status") && !tb::g_status.empty()) {
            tb::g_shown = true;
            std::string text = "LZ Turbo:";
            for (size_t i = 0; i < tb::g_status.size(); i++) text += (i ? " | " : " ") + tb::g_status[i];
            Notification::create(text, NotificationIcon::Success, 4.f)->show();
        }
        return true;
    }
};
