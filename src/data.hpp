#pragma once
#include <Geode/Geode.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/web.hpp>

#include <map>
#include <memory>
#include <optional>
#include <thread>

#include "records.hpp"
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
    inline char const* STYLE[] = { "Normal", "Faceis", "Divertidos", "Famosos" };
    inline char const* AGE[] = { "Qualquer", "Antigos", "Novos" };
    inline char const* LEN[] = { "Tiny", "Short", "Medium", "Long", "XL", "Plat." };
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
    inline Demon const* hardest() {
        Demon const* b = nullptr;
        for (int id : g_done) if (auto d = g_list.get(id); d && (!b || d->tier > b->tier)) b = d;
        return b;
    }

    // ---------------------------------------------------------------- length, downloads... learned from the server
    inline std::unordered_map<int, Meta> g_meta;
    inline Meta const* metaOf(int id) { auto i = g_meta.find(id); return i == g_meta.end() ? nullptr : &i->second; }
    inline void note(GJGameLevel* l) {
        if (!l || l->m_levelID.value() <= 0) return;
        g_meta[l->m_levelID.value()] = { l->isPlatformer() ? 5 : l->m_levelLength, l->m_twoPlayerMode, false, l->m_downloads };
    }
    inline void loadMeta() {
        static bool once = false;
        if (once) return;
        once = true;
        if (auto r = file::readString(Mod::get()->getSaveDir() / "levels.txt"); r.isOk()) {
            auto v = ints(r.unwrap());
            for (size_t i = 0; i + 2 < v.size(); i += 3) g_meta[v[i]] = { v[i + 1] % 10, v[i + 1] / 10 % 10 == 1, v[i + 1] >= 100, v[i + 2] };
        }
    }
    inline void saveMeta() {
        std::string s;
        s.reserve(g_meta.size() * 22);
        for (auto& [id, m] : g_meta) if (g_list.get(id)) s += fmt::format("{},{},{},", id, std::max(m.len, 0) + (m.two ? 10 : 0) + (m.gone ? 100 : 0), m.downloads);
        (void)file::writeStringSafe(Mod::get()->getSaveDir() / "levels.txt", s);
    }
    inline std::string lenText(int id) { auto m = metaOf(id); return m && m->len >= 0 && m->len <= 5 && !m->gone ? LEN[m->len] : ""; }

    inline Filter toFilter(std::vector<int> const& v) {
        Filter f;
        if (v.size() == 3) f = { v[0] & 7 ? v[0] & 7 : 7, std::clamp(v[1], 0, 3), std::clamp(v[2], 0, 2) };
        return f;
    }
    inline std::string fromFilter(Filter const& f) { return join({ f.len, f.style, f.age }); }

    // ---------------------------------------------------------------- records
    inline std::vector<Run> g_runs;
    inline void loadRuns() {
        static bool once = false;
        if (once) return;
        once = true;
        auto v = ints(load("runs"));
        for (size_t i = 0; i + 3 < v.size(); i += 4) g_runs.push_back({ v[i], v[i + 1], v[i + 2], v[i + 3] });
    }
    inline void saveRuns() {
        if (g_runs.size() > 1500) g_runs.erase(g_runs.begin(), g_runs.end() - 1500);
        std::vector<int> v;
        for (auto& r : g_runs) v.insert(v.end(), { r.id, r.from, r.to, r.date });
        save("runs", join(v));
    }
    inline int today() {
        auto t = std::time(nullptr);
        auto d = std::localtime(&t);
        return d ? (d->tm_year + 1900) * 10000 + (d->tm_mon + 1) * 100 + d->tm_mday : 0;
    }
    inline std::string dateText(int d) { return d > 0 ? fmt::format("{:02}/{:02}/{}", d % 100, d / 100 % 100, d / 10000) : ""; }
    inline bool newRun(int id, int from, int to) {
        loadRuns();
        if (!addRun(g_runs, { id, from, to, today() })) return false;
        saveRuns();
        return true;
    }
    // Best from 0%: what the game saved or what the player wrote down.
    inline int bestOf(int id) {
        loadRuns();
        int b = bestFromZero(g_runs, id);
        if (auto l = GameLevelManager::sharedState()->getSavedLevel(id)) b = std::max(b, int(l->m_normalPercent.value()));
        return isDone(id) ? 100 : b;
    }
    inline std::string recordText(int id) {
        int b = bestOf(id);
        auto p = bestPart(g_runs, id);
        std::string s = b > 0 ? fmt::format("{}%", b) : "";
        if (p.to) s += fmt::format("{}{}-{}%", s.empty() ? "" : "  |  ", p.from, p.to);
        return s;
    }

    // Tier the player handles: the hardest beaten levels, plus the ones already past half.
    inline float skill() {
        loadRuns();
        std::vector<float> v;
        for (int id : g_done) if (auto d = g_list.get(id)) v.push_back(feltTier(g_list, *d, rateOf(id)));
        std::set<int> ids;
        for (auto& r : g_runs) if (r.from == 0 && !isDone(r.id)) ids.insert(r.id);
        for (int id : ids) if (auto d = g_list.get(id)) if (float t = progressTier(d->tier, bestOf(id)); t > 0) v.push_back(t);
        return skillOf(v);
    }

    // ---------------------------------------------------------------- routes
    struct Route {
        std::string name;
        Goal goal;
        int pace = 1, count = 0;
        Filter filter;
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
        std::vector<int> v { r->goal.id, r->goal.diff, r->goal.band, r->pace, r->count, 1 };
        v.insert(v.end(), r->ids.begin(), r->ids.end());
        save(fmt::format("route-{}", i), join(v));
        save(fmt::format("route-{}-filter", i), fromFilter(r->filter));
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
            r.pace = std::clamp(v[3], 0, 2); r.count = v[4];
            r.filter = toFilter(ints(load(fmt::format("route-{}-filter", i))));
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
    // ---------------------------------------------------------------- choosing levels
    // Picks one level per step, asking the server for length, platformer, two player and deleted ones.
    class Builder : public CCNode {
        Net* m_net = nullptr;
        std::vector<Step> m_steps;
        std::vector<std::vector<int>> m_cands;
        std::vector<int> m_got, m_queue;
        Filter m_filter;
        std::set<int> m_avoid;
        std::mt19937 m_rng;
        int m_round = 0;
        bool m_retried = false;
        size_t m_asked = 0;
        std::function<void(std::string const&)> m_say;
        std::function<void(std::vector<int>, bool)> m_end; // levels, checked on the server

        void fill() {
            std::set<int> used = m_avoid;
            for (int id : m_got) if (id) used.insert(id);
            auto taken = [&](int id) { return used.count(id) > 0; };
            for (size_t i = 0; i < m_steps.size(); i++) if (!m_got[i]) if (int id = choose(m_cands[i], m_filter, metaOf, taken, true)) { m_got[i] = id; used.insert(id); }
        }
        void round() {
            this->fill();
            std::set<int> want;
            size_t per = m_steps.size() > 15 ? 1 : m_filter.style == Famous ? 6 : 3; // long routes ask little at a time
            if (m_round < 8) for (size_t i = 0; i < m_steps.size(); i++) {
                if (m_got[i]) continue;
                size_t n = 0;
                for (int id : m_cands[i]) if (!metaOf(id) && !want.count(id)) { want.insert(id); if (++n >= per) break; }
            }
            if (want.empty()) return this->finish(true);
            m_round++;
            m_queue.assign(want.begin(), want.end());
            this->ask();
        }
        void ask() {
            if (m_queue.empty()) return this->round();
            std::vector<int> part(m_queue.begin(), m_queue.begin() + long(std::min<size_t>(10, m_queue.size())));
            m_queue.erase(m_queue.begin(), m_queue.begin() + long(part.size()));
            m_asked += part.size();
            if (m_say) m_say(fmt::format("Conferindo os levels... {}", m_asked));
            m_net->list(GJSearchObject::create(SearchType::MapPackOnClick, join(part)), [this, part](CCArray* a) {
                if (!a || !a->count()) { // no internet, or asked too fast: one more try
                    if (m_retried) return this->finish(false);
                    m_retried = true;
                    m_asked -= part.size();
                    m_queue.insert(m_queue.begin(), part.begin(), part.end());
                    return m_net->wait(2.f, [this] { this->ask(); });
                }
                for (auto l : CCArrayExt<GJGameLevel*>(a)) note(l);
                // An answer with less than half of them proves nothing about the missing ones.
                if (size_t(a->count()) * 2 >= part.size()) for (int id : part) if (!metaOf(id)) g_meta[id] = { -1, false, true, 0 };
                m_net->wait(.35f, [this] { this->ask(); });
            });
        }
        void finish(bool checked) {
            std::set<int> used = m_avoid;
            for (int id : m_got) if (id) used.insert(id);
            auto taken = [&](int id) { return used.count(id) > 0; };
            for (size_t i = 0; i < m_steps.size(); i++) if (!m_got[i]) {
                // Nothing of that length here: any level that can be played.
                auto c = candidates(g_list, m_steps[i], m_filter, [&](int id) { auto m = metaOf(id); return taken(id) || isDone(id) || (m && !playable(*m)); }, m_rng, 20);
                m_got[i] = choose(c, m_filter, metaOf, taken, false);
                if (m_got[i]) used.insert(m_got[i]);
            }
            std::vector<int> ids;
            for (int id : m_got) if (id) ids.push_back(id);
            saveMeta();
            step(fmt::format("builder: {} levels, asked {}, checked {}", ids.size(), m_asked, checked));
            auto f = std::move(m_end); m_end = nullptr;
            Ref<Builder> self = this;
            later([self, f = std::move(f), ids = std::move(ids), checked] { if (f && self->getParent()) f(ids, checked); self->removeFromParent(); });
        }

    public:
        // Works as a child of `parent`: closing it stops the search.
        static void run(CCNode* parent, std::vector<Step> steps, Filter const& f, std::set<int> avoid, std::function<void(std::string const&)> say, std::function<void(std::vector<int>, bool)> end) {
            loadMeta();
            auto b = new Builder();
            b->init(); b->autorelease();
            parent->addChild(b);
            b->m_net = Net::create(b);
            b->m_steps = std::move(steps); b->m_filter = f; b->m_avoid = std::move(avoid); b->m_say = std::move(say); b->m_end = std::move(end);
            b->m_rng.seed(seed());
            b->m_got.assign(b->m_steps.size(), 0);
            for (size_t i = 0; i < b->m_steps.size(); i++) {
                auto& s = b->m_steps[i];
                if (s.fixed) { b->m_got[i] = s.fixed; b->m_avoid.insert(s.fixed); }
            }
            for (auto& s : b->m_steps) b->m_cands.push_back(s.fixed ? std::vector<int>() : candidates(g_list, s, f, [b](int id) {
                auto m = metaOf(id);
                return b->m_avoid.count(id) || isDone(id) || (m && !metaFits(*m, b->m_filter));
            }, b->m_rng, 40));
            b->round();
        }
    };
}
