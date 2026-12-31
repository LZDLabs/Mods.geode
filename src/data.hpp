#pragma once
#include <Geode/Geode.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/web.hpp>

#include <map>
#include <memory>
#include <optional>
#include <thread>

#include "startpos.hpp"

using namespace geode::prelude;

namespace lz {
    // Written to the Geode log right away: if the game closes, the last line says where.
    inline void step(std::string const& what) { log::info("{}", what); }
    inline void toast(std::string const& s, NotificationIcon i = NotificationIcon::Info) { Notification::create(s, i)->show(); }
    inline void later(std::function<void()> f) { Loader::get()->queueInMainThread([f = std::move(f)] { f(); }); }

    inline char const* DIFF[] = { "Easy", "Medium", "Hard", "Insane", "Extreme" };
    inline char const* BAND[] = { "Facil", "Medio", "Dificil" };
    inline char const* PACE[] = { "Lenta", "Normal", "Com jumps" };
    inline char const* RATE[] = { "Bem facil", "Facil", "Medio", "Dificil", "Bem dificil" };

    // ---------------------------------------------------------------- saved numbers, as "1,2,3"
    inline std::vector<int> ints(std::string const& s) {
        std::vector<int> v;
        for (auto& p : csvLine(s)) if (!p.empty()) v.push_back(toInt(p));
        return v;
    }
    inline std::string join(std::vector<int> const& v) {
        std::string s;
        for (int x : v) s += (s.empty() ? "" : ",") + fmt::format("{}", x);
        return s;
    }
    inline std::string load(std::string const& key) { return Mod::get()->getSavedValue<std::string>(key); }
    inline void save(std::string const& key, std::string const& v) { Mod::get()->setSavedValue<std::string>(key, v); }

    // ---------------------------------------------------------------- demon list (GDDL)
    inline DemonList g_list;
    inline constexpr char const* LIST_URL = "https://docs.google.com/spreadsheets/d/1qKlWKpDkOpU1ZF6V6xGfutDY2NvcA8MNPnsv6GBkKPQ/gviz/tq?tqx=out:csv&sheet=GDDL";
    inline int64_t now() { return int64_t(std::time(nullptr)); }

    inline bool loadCached() {
        if (!g_list.empty()) return true;
        auto r = file::readString(Mod::get()->getSaveDir() / "demons.csv");
        return r.isOk() && g_list.load(r.unwrap());
    }
    // Asks for the list at most once a week.
    inline void withList(std::function<void(bool)> cb) {
        bool have = loadCached();
        if (have && now() - Mod::get()->getSavedValue<int64_t>("list-time") < 7 * 86400) return cb(true);
        static auto& task = *new async::TaskHolder<web::WebResponse>();
        step("list: download");
        auto req = web::WebRequest();
        req.timeout(asp::Duration::fromSecs(40));
        task.spawn(req.get(LIST_URL), [cb](web::WebResponse res) {
            auto body = res.string().unwrapOr("");
            DemonList fresh;
            if (res.ok() && fresh.load(body) && fresh.all.size() > 1000) {
                g_list = std::move(fresh);
                if (file::writeStringSafe(Mod::get()->getSaveDir() / "demons.csv", body).isOk()) Mod::get()->setSavedValue<int64_t>("list-time", now());
                step(fmt::format("list: {} demons", g_list.all.size()));
            }
            else log::warn("list: failed, code {}, {} bytes", res.code(), body.size());
            cb(!g_list.empty());
        });
    }

    // ---------------------------------------------------------------- what the player has beaten
    inline std::set<int> g_done, g_marked;
    inline std::map<int, int> g_rates;

    inline void loadPlayer() {
        static bool once = false;
        if (once) return;
        once = true;
        for (int id : ints(load("marked"))) g_marked.insert(id);
        auto r = ints(load("rates"));
        for (size_t i = 0; i + 1 < r.size(); i += 2) g_rates[r[i]] = r[i + 1];
    }
    inline void readDone() {
        loadPlayer();
        g_done = g_marked;
        auto gsm = GameStatsManager::sharedState();
        // Also finds demons that were deleted from the saved levels.
        for (auto& d : g_list.all) {
            if (d.official) {
                if (gsm->hasCompletedMainLevel(d.id == 1 ? 14 : d.id == 2 ? 18 : 20)) g_done.insert(d.id);
            }
            else if (gsm->hasCompletedOnlineLevel(d.id) || (gsm->m_completedLevels && gsm->m_completedLevels->objectForKey(fmt::format("demon_{}", d.id)))) g_done.insert(d.id);
        }
        // Daily, weekly and gauntlet copies are kept under other names, but the level itself says 100%.
        if (auto all = GameLevelManager::sharedState()->getCompletedLevels(false))
            for (auto l : CCArrayExt<GJGameLevel*>(all)) if (l && l->m_levelID.value() > 200) g_done.insert(l->m_levelID.value());
    }
    inline bool isDone(int id) { return g_done.count(id) > 0; }
    inline int rateOf(int id) { auto i = g_rates.find(id); return i == g_rates.end() ? 0 : i->second; }
    inline void setRate(int id, int r) {
        g_rates[id] = r;
        std::vector<int> v;
        for (auto& [a, b] : g_rates) { v.push_back(a); v.push_back(b); }
        save("rates", join(v));
    }
    inline void setMarked(int id, bool on) {
        if (on) g_marked.insert(id); else g_marked.erase(id);
        save("marked", join({ g_marked.begin(), g_marked.end() }));
        readDone();
    }
    inline float skill() {
        std::vector<float> v;
        for (int id : g_done) if (auto d = g_list.get(id)) v.push_back(feltTier(g_list, *d, rateOf(id)));
        return skillOf(v);
    }
    inline Demon const* hardest() {
        Demon const* b = nullptr;
        for (int id : g_done) if (auto d = g_list.get(id); d && (!b || d->tier > b->tier)) b = d;
        return b;
    }

    // ---------------------------------------------------------------- routes
    struct Route {
        std::string name;
        Goal goal;
        int pace = 1, count = 0;
        bool checked = false; // the levels were looked up on the server
        std::vector<int> ids;
        size_t doneCount() const { return size_t(std::count_if(ids.begin(), ids.end(), isDone)); }
        int next() const { for (int id : ids) if (!isDone(id)) return id; return 0; }
    };
    inline constexpr int SLOTS = 3;
    inline std::array<std::optional<Route>, SLOTS> g_routes;

    inline void saveRoute(int i) {
        auto& r = g_routes[i];
        save(fmt::format("route-{}-name", i), r ? r->name : "");
        if (!r) return save(fmt::format("route-{}", i), "");
        std::vector<int> v { r->goal.id, r->goal.diff, r->goal.band, r->pace, r->count, r->checked };
        v.insert(v.end(), r->ids.begin(), r->ids.end());
        save(fmt::format("route-{}", i), join(v));
    }
    inline void loadRoutes() {
        static bool once = false;
        if (once) return;
        once = true;
        for (int i = 0; i < SLOTS; i++) {
            auto v = ints(load(fmt::format("route-{}", i)));
            if (v.size() < 7) continue;
            Route r;
            r.name = load(fmt::format("route-{}-name", i));
            r.goal = { v[0], std::clamp(v[1], 0, DIFFS - 1), std::clamp(v[2], 0, 2) };
            r.pace = std::clamp(v[3], 0, 2); r.count = v[4]; r.checked = v[5] != 0;
            r.ids.assign(v.begin() + 6, v.end());
            g_routes[i] = std::move(r);
        }
    }
    inline int freeSlot() { for (int i = 0; i < SLOTS; i++) if (!g_routes[i]) return i; return -1; }
    inline std::string goalText(Goal const& g) {
        if (g.id > 0) { auto d = g_list.get(g.id); return d ? d->name : "um level"; }
        return fmt::format("{} Demon {}", DIFF[g.diff], BAND[g.band]);
    }
    inline unsigned seed() { static std::random_device rd; return rd(); }
    inline bool newRoute(int slot, std::string name, Goal const& g, int pace, int count) {
        Route r;
        r.goal = g; r.pace = pace; r.count = count;
        r.ids = makeRoute(g_list, skill(), g, pace, count, isDone, seed());
        if (r.ids.empty()) return false;
        r.name = trim(name).empty() ? "Rumo a " + goalText(g) : trim(name);
        g_routes[slot] = std::move(r);
        saveRoute(slot);
        return true;
    }

    // ---------------------------------------------------------------- StartPos kept for a level
    // With LZ Utils installed it is the one that puts them in the level, so nothing is done twice.
    inline Mod* utils() {
        auto l = Loader::get();
        if (!l->isModLoaded("lz.utils")) return nullptr;
        auto m = l->getLoadedMod("lz.utils");
        return m && m->hasSetting("startpos") && m->getSettingValue<bool>("startpos") ? m : nullptr;
    }
    inline std::string spKey(int id) { return fmt::format("sp-{}", id); }
    inline std::string savedSP(int id) { auto u = utils(); return (u ? u : Mod::get())->getSavedValue<std::string>(spKey(id)); }
    inline bool spOff(int id) {
        if (auto u = utils()) return !u->getSavedValue<bool>(fmt::format("sp-on-{}", id), true);
        return Mod::get()->getSavedValue<bool>(fmt::format("sp-off-{}", id));
    }
    inline void setSpOff(int id, bool off) {
        if (auto u = utils()) u->setSavedValue<bool>(fmt::format("sp-on-{}", id), !off);
        Mod::get()->setSavedValue<bool>(fmt::format("sp-off-{}", id), off);
    }
    inline void keepSP(int id, std::string const& sp) {
        if (auto u = utils()) u->setSavedValue<std::string>(spKey(id), sp);
        save(spKey(id), sp);
        setSpOff(id, false);
    }
    inline int countSP(std::string const& s) { return int(std::count(s.begin(), s.end(), ';')); }

    inline std::string unpack(std::string s) {
        if (s.empty() || s.find(';') != std::string::npos) return s;
        return ZipUtils::decompressString(s, false, 0);
    }

    // ---------------------------------------------------------------- talking to the game server
    // One request at a time. It is a child of whoever asks, so it dies with it.
    class Net : public CCNode, public LevelManagerDelegate, public LevelDownloadDelegate {
        std::string m_key;
        int m_id = 0;
        std::function<void(CCArray*)> m_onList;
        std::function<void(GJGameLevel*)> m_onLevel;

        void arm() {
            this->stopAllActions();
            this->runAction(CCSequence::create(CCDelayTime::create(20.f), CCCallFunc::create(this, callfunc_selector(Net::onTimeout)), nullptr));
        }
        void onTimeout() { step("net: no answer"); this->endList(nullptr); this->endLevel(nullptr); }
        void endList(CCArray* a) {
            if (!m_onList) return;
            this->stopAllActions();
            Ref<Net> self = this; Ref<CCArray> keep = a;
            auto f = std::move(m_onList); m_onList = nullptr; m_key.clear();
            this->release1();
            f(a);
        }
        void endLevel(GJGameLevel* l) {
            if (!m_onLevel) return;
            this->stopAllActions();
            Ref<Net> self = this; Ref<GJGameLevel> keep = l;
            auto f = std::move(m_onLevel); m_onLevel = nullptr; m_id = 0;
            this->release1();
            f(l);
        }
        void release1() {
            auto glm = GameLevelManager::sharedState();
            if (glm->m_levelManagerDelegate == this) glm->m_levelManagerDelegate = nullptr;
            if (glm->m_levelDownloadDelegate == this) glm->m_levelDownloadDelegate = nullptr;
        }

    public:
        static Net* create(CCNode* parent) {
            auto n = new Net();
            n->init(); n->autorelease();
            parent->addChild(n);
            return n;
        }
        ~Net() override { this->release1(); }
        void onExit() override { this->release1(); CCNode::onExit(); }

        void wait(float s, std::function<void()> f) {
            this->stopAllActions();
            this->runAction(CCSequence::create(CCDelayTime::create(s), CallFuncExt::create([f = std::move(f)] { f(); }), nullptr));
        }
        // cb(nullptr) = nothing found or no answer
        void list(GJSearchObject* o, std::function<void(CCArray*)> cb) {
            auto glm = GameLevelManager::sharedState();
            m_key = std::string(o->getKey());
            m_onList = std::move(cb);
            if (Ref<CCArray> stored = glm->getStoredOnlineLevels(m_key.c_str())) return this->endList(stored);
            this->arm();
            glm->m_levelManagerDelegate = this;
            glm->getOnlineLevels(o);
        }
        void download(int id, std::function<void(GJGameLevel*)> cb) {
            auto glm = GameLevelManager::sharedState();
            m_id = id;
            m_onLevel = std::move(cb);
            this->arm();
            glm->m_levelDownloadDelegate = this;
            glm->downloadLevel(id, false, 0);
        }
        // The level as the game knows it (saved, or from the server).
        void find(int id, std::function<void(GJGameLevel*)> cb) {
            if (auto l = GameLevelManager::sharedState()->getSavedLevel(id)) return cb(l);
            this->list(GJSearchObject::create(SearchType::Search, fmt::format("{}", id)), [id, cb](CCArray* a) {
                if (a) for (auto l : CCArrayExt<GJGameLevel*>(a)) if (l && l->m_levelID.value() == id) return cb(l);
                cb(nullptr);
            });
        }

        void loadLevelsFinished(CCArray* a, char const* key, int) override { if (key && m_key == key) this->endList(a); }
        void loadLevelsFailed(char const* key, int) override { if (key && m_key == key) this->endList(nullptr); }
        void levelDownloadFinished(GJGameLevel* l) override { if (l && l->m_levelID.value() == m_id) this->endLevel(l); }
        void levelDownloadFailed(int) override { this->endLevel(nullptr); }
    };
}
