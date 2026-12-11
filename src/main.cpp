#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/CCEGLView.hpp>
#include <asp/fs/std.hpp>
#include <fmod.hpp>
#include "encoder.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>

using namespace geode::prelude;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace sc {
    constexpr int TPS = 240;          // GD physics steps per second
    constexpr int CP_EVERY = 60;      // checkpoint spacing in steps
    constexpr int TAP = 6;            // length of a short tap in steps

    enum class Phase { Waiting, Search, Verify, Render, Done };

    struct Cand { std::vector<int> toggles; int from; };

    struct Session {
        Ref<GJGameLevel> level;
        PlayLayer* pl = nullptr;
        Clock::time_point created = Clock::now(), started;
        Phase phase = Phase::Waiting;
        int fps = 60;

        // search state
        std::vector<int> path;
        int best = -1;                // furthest death step of the accepted path
        float bestPercent = 0.f;
        std::map<int, Ref<CheckpointObject>> cps;
        std::vector<Cand> cands;
        size_t candIdx = 0;
        int stage = 0;
        std::set<uint64_t> tried;
        int tries = 0, verifyFails = 0, endStep = 0;

        // current run
        bool running = false, dead = false;
        std::vector<int> runToggles;
        int runFrom = 0, lastCp = 0;
        size_t nextToggle = 0;
        bool holding = false;
        std::map<int, Ref<CheckpointObject>> runCps;

        // render
        std::unique_ptr<VideoEncoder> enc;
        fs::path outPath;
        int64_t frames = 0, maxFrames = 0;
        int extraFrames = -1;
        bool frameReady = false;
        std::vector<uint8_t> pixels;

        // ui / control
        Ref<CCNode> overlay;
        CCLayerColor* shade = nullptr;
        CCLabelBMFont* title = nullptr;
        CCLabelBMFont* status = nullptr;
        CCLabelBMFont* info = nullptr;
        CCLayerColor* barBg = nullptr;
        CCLayerColor* barFill = nullptr;
        bool paused = false, askOpen = false;

        // restored at the end so the bot doesn't touch your stats
        int savedAttempts = 0, savedJumps = 0, statJumps = 0, statAttempts = 0;
        bool savedMute = false;
    };

    Session* g = nullptr;
    bool g_inner = false;
    bool g_botInput = false;

    void press(GJBaseGameLayer* gl, bool down) {
        g_botInput = true;
        gl->handleButton(down, 1, true);
        g_botInput = false;
    }

    bool active(PlayLayer* pl) { return g && g->pl == pl; }
    float dt() { return 1.f / float(g->fps); }

    std::string pathStr(fs::path const& p) {
        auto u = p.u8string();
        return std::string(reinterpret_cast<char const*>(u.data()), u.size());
    }

    std::string safeName(std::string const& n) {
        std::string o;
        for (unsigned char c : n) o += (std::isalnum(c) || c == ' ' || c == '-' || c == '_') ? char(c) : '_';
        while (!o.empty() && o.back() == ' ') o.pop_back();
        return o.empty() ? "level" : o;
    }

    bool parity(std::vector<int> const& t, int before) {
        return (std::lower_bound(t.begin(), t.end(), before) - t.begin()) & 1;
    }

    uint64_t hashOf(std::vector<int> const& t) {
        uint64_t h = 1469598103934665603ull;
        for (int v : t) { h ^= uint64_t(uint32_t(v)); h *= 1099511628211ull; }
        return h ^ t.size();
    }

    // ---------------------------------------------------------------- audio
    std::vector<int16_t> decodeSong(GJGameLevel* level, float offset, float seconds) {
        std::string p = std::string(level->getAudioFileName());
        std::error_code ec;
        if (!fs::exists(p, ec)) p = std::string(CCFileUtils::sharedFileUtils()->fullPathForFilename(p.c_str(), false));
        if (p.rfind("assets/", 0) == 0) p = "file:///android_asset/" + p.substr(7);

        auto sys = FMODAudioEngine::sharedEngine()->m_system;
        FMOD::Sound* snd = nullptr;
        if (!sys || sys->createSound(p.c_str(), FMOD_OPENONLY | FMOD_ACCURATETIME, nullptr, &snd) != FMOD_OK || !snd) {
            log::warn("LZ Showcase: couldn't open the song {}", p);
            return {};
        }
        FMOD_SOUND_FORMAT fmtv; int ch = 0, bits = 0; float freq = 44100.f;
        snd->getFormat(nullptr, &fmtv, &ch, &bits);
        snd->getDefaults(&freq, nullptr);
        if (ch < 1 || (fmtv != FMOD_SOUND_FORMAT_PCM16 && fmtv != FMOD_SOUND_FORMAT_PCMFLOAT)) {
            snd->release();
            log::warn("LZ Showcase: unsupported song format");
            return {};
        }
        if (offset > 0.f) snd->seekData(unsigned(offset * freq));
        size_t frameBytes = size_t(ch) * (fmtv == FMOD_SOUND_FORMAT_PCM16 ? 2 : 4);
        size_t want = size_t(seconds * freq) + 1;
        std::vector<float> src; // stereo float
        src.reserve(want * 2);
        std::vector<uint8_t> buf(16384 * frameBytes);
        while (src.size() / 2 < want) {
            unsigned got = 0;
            auto r = snd->readData(buf.data(), unsigned(buf.size()), &got);
            size_t n = got / frameBytes;
            for (size_t i = 0; i < n; i++) {
                float l, rr;
                if (fmtv == FMOD_SOUND_FORMAT_PCM16) {
                    auto s = reinterpret_cast<int16_t const*>(buf.data() + i * frameBytes);
                    l = s[0] / 32768.f; rr = (ch > 1 ? s[1] : s[0]) / 32768.f;
                } else {
                    auto s = reinterpret_cast<float const*>(buf.data() + i * frameBytes);
                    l = s[0]; rr = ch > 1 ? s[1] : s[0];
                }
                src.push_back(l); src.push_back(rr);
            }
            if (r != FMOD_OK || n == 0) break;
        }
        snd->release();

        size_t outFrames = size_t(seconds * AUDIO_RATE);
        std::vector<int16_t> out(outFrames * 2, 0);
        size_t srcFrames = src.size() / 2;
        double step = double(freq) / AUDIO_RATE;
        for (size_t i = 0; i < outFrames; i++) {
            double pos = i * step;
            size_t a = size_t(pos);
            if (a + 1 >= srcFrames) break;
            float f = float(pos - a);
            for (int c = 0; c < 2; c++) {
                float v = src[a * 2 + c] * (1.f - f) + src[(a + 1) * 2 + c] * f;
                out[i * 2 + c] = int16_t(std::clamp(v, -1.f, 1.f) * 32767.f);
            }
        }
        return out;
    }

    // ---------------------------------------------------------------- ui
    void setStatus(std::string const& s, std::string const& sub, float progress) {
        if (!g || !g->status) return;
        g->status->setString(s.c_str());
        g->info->setString(sub.c_str());
        g->barFill->setScaleX(std::clamp(progress, 0.f, 1.f));
    }

    void buildOverlay() {
        auto win = CCDirector::sharedDirector()->getWinSize();
        auto root = CCNode::create();
        root->setContentSize(win);
        g->shade = CCLayerColor::create({ 0, 0, 0, 255 }, win.width, win.height);
        root->addChild(g->shade);
        g->title = CCLabelBMFont::create("LZ Showcase", "goldFont.fnt");
        g->title->setPosition({ win.width / 2, win.height / 2 + 60 });
        g->title->setScale(.9f);
        root->addChild(g->title);
        g->status = CCLabelBMFont::create("Starting...", "bigFont.fnt");
        g->status->setPosition({ win.width / 2, win.height / 2 + 18 });
        g->status->setScale(.5f);
        root->addChild(g->status);
        float bw = std::min(300.f, win.width - 60.f);
        g->barBg = CCLayerColor::create({ 40, 40, 40, 255 }, bw, 10);
        g->barBg->setPosition({ win.width / 2 - bw / 2, win.height / 2 - 12 });
        root->addChild(g->barBg);
        g->barFill = CCLayerColor::create({ 90, 230, 255, 255 }, bw, 10);
        g->barFill->setPosition(g->barBg->getPosition());
        g->barFill->ignoreAnchorPointForPosition(false);
        g->barFill->setAnchorPoint({ 0.f, 0.f });
        g->barFill->setScaleX(0.f);
        root->addChild(g->barFill);
        g->info = CCLabelBMFont::create("", "chatFont.fnt");
        g->info->setPosition({ win.width / 2, win.height / 2 - 34 });
        g->info->setScale(.8f);
        root->addChild(g->info);
        auto hint = CCLabelBMFont::create("Press Back / Esc to stop", "chatFont.fnt");
        hint->setPosition({ win.width / 2, 22 });
        hint->setScale(.6f);
        hint->setOpacity(160);
        root->addChild(hint);
        g->overlay = root;
    }

    // During recording only a small bar is shown on top of the game (it is never in the video).
    void overlayForRender() {
        auto win = CCDirector::sharedDirector()->getWinSize();
        g->shade->setOpacity(150);
        g->shade->setContentSize({ win.width, 46 });
        g->shade->setPosition({ 0, win.height - 46 });
        g->title->setVisible(false);
        g->status->setPosition({ win.width / 2, win.height - 14 });
        g->status->setScale(.4f);
        float bw = g->barBg->getContentSize().width;
        g->barBg->setPosition({ win.width / 2 - bw / 2, win.height - 34 });
        g->barFill->setPosition(g->barBg->getPosition());
        g->info->setVisible(false);
    }

    std::string elapsed() {
        auto s = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - g->started).count();
        return fmt::format("{}:{:02}", s / 60, s % 60);
    }

    // ---------------------------------------------------------------- run control
    void restoreTo(int cpStep) {
        auto pl = g->pl;
        pl->removeAllCheckpoints();
        if (cpStep >= 0) pl->storeCheckpoint(g->cps[cpStep]);
        g->dead = false;
        pl->resetLevel();
    }

    void startRun(std::vector<int> toggles, int from) {
        auto pl = g->pl;
        g->runToggles = std::move(toggles);
        g->runFrom = from;
        g->runCps.clear();
        int c = -1;
        auto it = g->cps.upper_bound(from);
        if (it != g->cps.begin()) { --it; c = it->first; }
        restoreTo(c);
        int now = int(pl->m_gameState.m_currentProgress);
        g->nextToggle = size_t(std::lower_bound(g->runToggles.begin(), g->runToggles.end(), now) - g->runToggles.begin());
        g->holding = parity(g->runToggles, now);
        press(pl, false);
        if (g->holding) press(pl, true);
        g->lastCp = now;
        g->dead = false;
        g->running = true;
    }

    void pruneCps(std::map<int, Ref<CheckpointObject>>& m, int frontier) {
        int keepDense = frontier - 8 * TPS;
        int last = -1000000;
        for (auto it = m.begin(); it != m.end();) {
            if (it->first >= keepDense || it->first - last >= 2 * TPS) { last = it->first; ++it; }
            else it = m.erase(it);
        }
    }

    void addCand(std::vector<int> t, int from) {
        if (g->tried.insert(hashOf(t)).second) g->cands.push_back({ std::move(t), from });
    }

    void buildCandidates() {
        g->cands.clear();
        g->candIdx = 0;
        int d = g->best;
        auto prefix = [&](int t) {
            return std::vector<int>(g->path.begin(), std::lower_bound(g->path.begin(), g->path.end(), t));
        };
        auto single = [&](int window, int stride) {
            for (int t = d - 1; t >= std::max(0, d - window); t -= stride) {
                auto base = prefix(t);
                bool laterToggles = base.size() < g->path.size();
                // a short tap (press then let go) is tried first: it keeps the bot from holding for no reason
                auto tap = base; tap.push_back(t); tap.push_back(t + TAP);
                addCand(tap, t);
                auto flip = base; flip.push_back(t);
                addCand(flip, t);
                if (laterToggles) addCand(base, t);
            }
        };
        switch (g->stage) {
            case 0: single(2 * TPS, 4); break;
            case 1: single(TPS, 1); break;
            case 2: single(5 * TPS, 4); break;
            case 3:
                for (int t1 = d - 1; t1 >= std::max(0, d - TPS * 3 / 2); t1 -= 8) {
                    for (int t2 = d - 1; t2 > t1 + 3; t2 -= 8) {
                        auto c = prefix(t1); c.push_back(t1); c.push_back(t2);
                        addCand(c, t1);
                    }
                }
                break;
            default: break;
        }
    }

    void startRender();
    void finishRender();
    void failSession(std::string const& why);

    void startVerify() {
        g->phase = Phase::Verify;
        g->cps.clear();
        startRun(g->path, 0);
    }

    // a run stopped: dead at `step`, or reached the end (`ended`)
    void finishRun(int step, bool ended) {
        g->running = false;
        int prog = ended ? INT_MAX : step;
        if (g->phase == Phase::Search) {
            if (prog > g->best) {
                g->path = g->runToggles;
                g->cps.erase(g->cps.upper_bound(g->runFrom), g->cps.end());
                for (auto& [k, v] : g->runCps) g->cps[k] = v;
                g->runCps.clear();
                g->best = prog;
                g->bestPercent = std::max(g->bestPercent, g->pl->getCurrentPercent());
                if (ended) { startVerify(); return; }
                pruneCps(g->cps, g->best);
                g->stage = 0;
                g->tried.clear();
                buildCandidates();
            } else {
                g->runCps.clear();
            }
        } else if (g->phase == Phase::Verify) {
            if (ended) { g->endStep = step; startRender(); return; }
            // the full run from the start went differently: keep searching from where it died
            g->verifyFails++;
            if (g->verifyFails > 60) { failSession("The level doesn't play the same way twice (random triggers?)."); return; }
            g->cps = std::move(g->runCps);
            g->runCps.clear();
            g->best = step;
            g->phase = Phase::Search;
            g->stage = 0;
            g->tried.clear();
            buildCandidates();
        }
    }

    bool scheduleNext() {
        if (g->phase == Phase::Search) {
            if (g->best < 0) { startRun({}, 0); return true; }
            while (g->candIdx >= g->cands.size()) {
                g->stage++;
                if (g->stage > 3) {
                    failSession(fmt::format("The bot couldn't find a way past {:.0f}%.", g->bestPercent));
                    return false;
                }
                buildCandidates();
            }
            auto& c = g->cands[g->candIdx++];
            g->tries++;
            startRun(c.toggles, c.from);
            return true;
        }
        return false;
    }

    void runWork() {
        if (g->paused) return;
        auto pl = g->pl;
        auto start = Clock::now();
        while (g && Clock::now() - start < std::chrono::milliseconds(22)) {
            if (g->phase != Phase::Search && g->phase != Phase::Verify) return;
            if (!g->running) { if (!scheduleNext()) return; continue; }
            g_inner = true;
            pl->update(dt());
            g_inner = false;
            int s = int(pl->m_gameState.m_currentProgress);
            if (pl->m_levelEndAnimationStarted) { finishRun(s, true); continue; }
            if (g->dead) { finishRun(s, false); continue; }
            if (s > g->runFrom && s - g->lastCp >= CP_EVERY) {
                g->runCps[s] = pl->createCheckpoint();
                g->lastCp = s;
                if (g->runCps.size() % 16 == 0) pruneCps(g->runCps, s);
            }
        }
        if (!g) return;
        if (g->phase == Phase::Search)
            setStatus(fmt::format("Finding a path... {:.0f}%", g->bestPercent),
                fmt::format("Attempts: {}   Time: {}", g->tries, elapsed()), g->bestPercent / 100.f);
        else if (g->phase == Phase::Verify)
            setStatus("Checking the full run...", fmt::format("Time: {}", elapsed()), pl->getCurrentPercent() / 100.f);
    }

    // ---------------------------------------------------------------- session lifetime
    void restoreStats() {
        if (!g || !g->level) return;
        g->level->m_attempts = g->savedAttempts;
        g->level->m_jumps = g->savedJumps;
        auto gsm = GameStatsManager::sharedState();
        gsm->setStat("1", g->statJumps);
        gsm->setStat("2", g->statAttempts);
    }

    void setMute(bool m) {
        auto e = FMODAudioEngine::sharedEngine();
        if (!e || !e->m_system) return;
        FMOD::ChannelGroup* master = nullptr;
        if (e->m_system->getMasterChannelGroup(&master) == FMOD_OK && master) master->setMute(m);
    }

    void endSession() {
        if (!g) return;
        if (g->enc) {
            // still recording = the video wasn't finished, so don't leave a broken file behind
            std::string err;
            g->enc->finish(err);
            g->enc.reset();
            std::error_code ec;
            fs::remove(g->outPath, ec);
        }
        setMute(g->savedMute);
        restoreStats();
        if (g->pl && g->pl->m_uiLayer) g->pl->m_uiLayer->setVisible(true);
        delete g;
        g = nullptr;
    }

    void quitLevel() {
        if (!g || !g->pl) return;
        auto pl = g->pl;
        Loader::get()->queueInMainThread([pl] { pl->onQuit(); });
    }

    void failSession(std::string const& why) {
        if (!g) return;
        g->phase = Phase::Done;
        g->running = false;
        setStatus("Showcase stopped", why, 0.f);
        createQuickPopup("LZ Showcase", why, "OK", nullptr, [](auto, bool) { quitLevel(); });
    }

    std::vector<fs::path> outputDirs() {
        std::vector<fs::path> v;
        auto custom = Mod::get()->getSettingValue<asp::fs::Path>("output-folder");
        if (!custom.empty()) if (auto p = custom.toStdPath()) v.push_back(p.unwrap());
#if defined(GEODE_IS_ANDROID)
        v.push_back("/storage/emulated/0/Download");
        v.push_back("/sdcard/Download");
#elif defined(GEODE_IS_WINDOWS)
        if (auto p = _wgetenv(L"USERPROFILE")) v.push_back(fs::path(p) / L"Downloads");
#endif
        if (auto p = Mod::get()->getSaveDir().toStdPath()) v.push_back(p.unwrap() / "videos");
        return v;
    }

    void startRender() {
        auto pl = g->pl;
        GLint vp[4] = { 0, 0, 0, 0 };
        glGetIntegerv(GL_VIEWPORT, vp);
        int sw = std::max(16, int(vp[2])), sh = std::max(16, int(vp[3]));
        auto res = Mod::get()->getSettingValue<std::string>("resolution");
        int th = sh;
        if (res == "1440p") th = 1440; else if (res == "1080p") th = 1080; else if (res == "720p") th = 720;
        th = std::min(th, sh);
        int tw = int(std::lround(double(sw) * th / sh));

        float seconds = float(g->endStep) / TPS + 3.f;
        g->maxFrames = int64_t((seconds + 2.f) * g->fps);
        EncoderConfig cfg;
        cfg.width = tw & ~1;
        cfg.height = th & ~1;
        cfg.fps = g->fps;
        cfg.bitrate = int(std::clamp<int64_t>(Mod::get()->getSettingValue<int64_t>("bitrate"), 4, 80)) * 1'000'000;
        if (Mod::get()->getSettingValue<bool>("audio")) {
            float offset = pl->m_levelSettings ? pl->m_levelSettings->m_songOffset : 0.f;
            cfg.pcm = decodeSong(g->level, offset, seconds);
        }

        std::string name = safeName(std::string(g->level->m_levelName)) + " - Showcase";
        std::string err;
        for (auto const& dir : outputDirs()) {
            std::error_code ec;
            fs::create_directories(dir, ec);
            fs::path p = dir / fs::path(name + ".mp4");
            for (int i = 2; fs::exists(p, ec) && i < 500; i++) p = dir / fs::path(fmt::format("{} ({}).mp4", name, i));
            auto enc = VideoEncoder::create();
            if (enc && enc->open(p, cfg, err)) { g->enc = std::move(enc); g->outPath = p; break; }
            log::warn("LZ Showcase: can't record to {}: {}", pathStr(dir), err);
            fs::remove(p, ec);
        }
        if (!g->enc) { failSession(fmt::format("Couldn't start recording: {}", err)); return; }

        g->phase = Phase::Render;
        g->cps.clear();
        g->frames = 0;
        g->extraFrames = -1;
        if (pl->m_uiLayer) pl->m_uiLayer->setVisible(false);
        overlayForRender();
        startRun(g->path, 0);
        if (pl->m_attemptLabel) pl->m_attemptLabel->setVisible(false);
    }

    void finishRender() {
        if (!g || !g->enc) return;
        g->phase = Phase::Done;
        g->running = false;
        std::string err;
        bool ok = g->enc->finish(err);
        g->enc.reset();
        auto path = pathStr(g->outPath);
        setStatus(ok ? "Video saved!" : "Recording failed", "", 1.f);
        if (ok) createQuickPopup("LZ Showcase", fmt::format("Your video is ready:\n<cy>{}</c>", path), "OK", nullptr,
            [](auto, bool) { quitLevel(); });
        else createQuickPopup("LZ Showcase", fmt::format("The video couldn't be finished: {}", err), "OK", nullptr,
            [](auto, bool) { quitLevel(); });
    }

    void captureFrame() {
        GLint vp[4] = { 0, 0, 0, 0 };
        glGetIntegerv(GL_VIEWPORT, vp);
        int w = vp[2], h = vp[3];
        if (w <= 0 || h <= 0) return;
        g->pixels.resize(size_t(w) * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(vp[0], vp[1], w, h, GL_RGBA, GL_UNSIGNED_BYTE, g->pixels.data());
        std::string err;
        if (!g->enc->addFrame(g->pixels.data(), w, h, err)) { failSession(fmt::format("Recording failed: {}", err)); return; }
        g->frames++;
        setStatus(fmt::format("Recording... {}%", int(100 * g->frames / std::max<int64_t>(1, g->maxFrames - 2 * g->fps))),
            "", float(g->frames) / float(std::max<int64_t>(1, g->maxFrames - 2 * g->fps)));
        if (g->extraFrames > 0 && --g->extraFrames == 0) { finishRender(); return; }
        if (g->frames >= g->maxFrames) finishRender();
    }

    void beginSearch() {
        auto pl = g->pl;
        if (pl->m_isPlatformer) { failSession("Platformer levels aren't supported."); return; }
        if (pl->m_levelSettings && pl->m_levelSettings->m_twoPlayerMode) { failSession("2-player levels aren't supported."); return; }
        g->started = Clock::now();
        setMute(true);
        if (pl->m_uiLayer) pl->m_uiLayer->setVisible(false);
        if (!pl->m_isPracticeMode) pl->togglePracticeMode(true);
        if (pl->m_uiLayer) pl->m_uiLayer->setVisible(false);
        g->phase = Phase::Search;
    }

    void askStop() {
        if (!g || g->askOpen || g->phase == Phase::Done) return;
        g->askOpen = true;
        g->paused = true;
        createQuickPopup("LZ Showcase", "Stop the showcase? Nothing will be saved.", "Keep going", "Stop",
            [](auto, bool stop) {
                if (!g) return;
                g->askOpen = false;
                if (stop) { g->phase = Phase::Done; g->running = false; quitLevel(); }
                else g->paused = false;
            });
    }

    // ---------------------------------------------------------------- entry point
    void startShowcase(GJGameLevel* level, std::function<void()> play) {
        if (std::string(level->m_levelString).empty()) {
            FLAlertLayer::create("LZ Showcase", "This level hasn't finished downloading yet.", "OK")->show();
            return;
        }
        if (level->isPlatformer()) {
            FLAlertLayer::create("LZ Showcase", "Platformer levels aren't supported.", "OK")->show();
            return;
        }
        int fps = int(std::clamp<int64_t>(Mod::get()->getSettingValue<int64_t>("fps"), 30, 120));
        auto res = Mod::get()->getSettingValue<std::string>("resolution");
        Ref<GJGameLevel> ref = level;
        createQuickPopup("LZ Showcase",
            fmt::format("The bot will play <cy>{}</c> with your icon and record a <cg>{} {} FPS</c> video.\n"
                "Finding the path can take a while on hard levels. Keep the game open.",
                std::string(level->m_levelName), res, fps),
            "Cancel", "Start",
            [ref, fps, play](auto, bool yes) {
                if (!yes) return;
                if (g) { delete g; g = nullptr; }
                g = new Session();
                g->level = ref;
                g->fps = fps;
                g->savedAttempts = ref->m_attempts;
                g->savedJumps = ref->m_jumps;
                auto gsm = GameStatsManager::sharedState();
                g->statJumps = gsm->getStat("1");
                g->statAttempts = gsm->getStat("2");
                play();
            });
    }

    CCNode* cameraIcon() {
        auto box = CCNode::create();
        box->setContentSize({ 30.f, 30.f });
        box->setAnchorPoint({ .5f, .5f });
        auto dn = CCDrawNode::create();
        ccColor4F white = { 1.f, 1.f, 1.f, 1.f };
        auto poly = [&](std::vector<CCPoint> pts) { dn->drawPolygon(pts.data(), unsigned(pts.size()), white, 0.f, white); };
        poly({ { 1.f, 7.f }, { 20.f, 7.f }, { 20.f, 23.f }, { 1.f, 23.f } });
        poly({ { 20.f, 15.f }, { 29.f, 8.f }, { 29.f, 22.f } });
        dn->drawDot({ 10.5f, 15.f }, 4.f, { .2f, .6f, .9f, 1.f });
        box->addChild(dn);
        return box;
    }

    void addButton(CCLayer* layer, char const* menuID, std::function<void(CCMenuItemSpriteExtra*)> onClick) {
        auto spr = CircleButtonSprite::create(cameraIcon(), CircleBaseColor::Cyan, CircleBaseSize::Small);
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [onClick](CCMenuItemSpriteExtra* b) { onClick(b); });
        btn->setID("showcase-button"_spr);
        if (auto menu = typeinfo_cast<CCMenu*>(layer->getChildByID(menuID)); menu && menu->getLayout()) {
            menu->addChild(btn);
            menu->updateLayout();
            return;
        }
        auto menu = CCMenu::create();
        menu->setID("showcase-menu"_spr);
        menu->setPosition({ 28.f, 72.f });
        menu->addChild(btn);
        btn->setPosition({ 0.f, 0.f });
        layer->addChild(menu, 10);
    }
}

using namespace sc;

class $modify(SCLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        Ref<LevelInfoLayer> self = this;
        addButton(this, "left-side-menu", [self](CCMenuItemSpriteExtra* b) {
            Ref<CCMenuItemSpriteExtra> btn = b;
            startShowcase(self->m_level, [self, btn] { self->onPlay(btn); });
        });
        return true;
    }
};

class $modify(SCEditLevelLayer, EditLevelLayer) {
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;
        Ref<EditLevelLayer> self = this;
        addButton(this, "level-actions-menu", [self](CCMenuItemSpriteExtra* b) {
            Ref<CCMenuItemSpriteExtra> btn = b;
            startShowcase(self->m_level, [self, btn] { self->onPlay(btn); });
        });
        return true;
    }
};

class $modify(SCPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        if (g && !g->pl) {
            // only pick up a showcase that was started a moment ago for this level
            if (g->level.data() == level && Clock::now() - g->created < std::chrono::seconds(30)) {
                g->pl = this;
                buildOverlay();
            } else {
                delete g;
                g = nullptr;
            }
        }
        return true;
    }

    void destroyPlayer(PlayerObject* p, GameObject* o) {
        if (active(this) && o != m_anticheatSpike) { g->dead = true; return; }
        PlayLayer::destroyPlayer(p, o);
    }

    void levelComplete() {
        if (active(this)) {
            if (g->phase == Phase::Render && g->extraFrames < 0) g->extraFrames = std::max(1, g->fps / 2);
            return;
        }
        PlayLayer::levelComplete();
    }

    void pauseGame(bool unfocused) {
        if (active(this)) {
            if (!unfocused) askStop();
            return;
        }
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        if (active(this)) endSession();
        PlayLayer::onQuit();
    }
};

class $modify(SCBaseGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        // the bot is driving: ignore taps and key presses from the player
        if (g && !g_botInput && static_cast<GJBaseGameLayer*>(g->pl) == this) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (g && g->running && static_cast<GJBaseGameLayer*>(g->pl) == this) {
            int s = int(m_gameState.m_currentProgress);
            while (g->nextToggle < g->runToggles.size() && g->runToggles[g->nextToggle] <= s) {
                g->holding = !g->holding;
                press(this, g->holding);
                g->nextToggle++;
            }
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void update(float delta) {
        if (!g || g_inner || static_cast<GJBaseGameLayer*>(g->pl) != this) return GJBaseGameLayer::update(delta);
        switch (g->phase) {
            case Phase::Waiting:
                GJBaseGameLayer::update(delta);
                if (g && m_started) beginSearch();
                return;
            case Phase::Search:
            case Phase::Verify:
                runWork();
                return;
            case Phase::Render:
                if (g->paused) return;
                GJBaseGameLayer::update(delta);
                if (g) g->frameReady = true;
                return;
            case Phase::Done:
                return;
        }
    }
};

class $modify(SCScheduler, CCScheduler) {
    void update(float dt) {
        // while recording, the game advances exactly one video frame per drawn frame
        if (g && g->phase == Phase::Render) dt = g->paused ? 0.f : 1.f / float(g->fps);
        CCScheduler::update(dt);
    }
};

class $modify(SCEGLView, CCEGLView) {
    void swapBuffers() {
        if (g && g->pl && g->overlay && g->pl->getParent() == CCDirector::sharedDirector()->getRunningScene()) {
            if (g->phase == Phase::Render && g->frameReady && !g->paused && g->enc) {
                g->frameReady = false;
                captureFrame();
            }
            if (g && g->overlay && !g->askOpen && g->phase != Phase::Done) g->overlay->visit();
        }
        CCEGLView::swapBuffers();
    }
};
