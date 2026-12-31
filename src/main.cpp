#include <Geode/Geode.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/LevelSearchLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <map>
#include <memory>

#include "logic.hpp"

using namespace geode::prelude;

namespace lz {
    // ---------------------------------------------------------------- saved data
    bool enabled(char const* key) { return Mod::get()->getSettingValue<bool>(key); }
    // Written to the Geode log right away: if the game closes, the last line says where.
    void step(char const* what) { log::info("{}", what); }
    bool exactOn() { return enabled("exact-search") && Mod::get()->getSavedValue<bool>("exact-name", false); }
    std::string spKey(int id) { return fmt::format("sp-{}", id); }
    std::string savedSP(int id) { return Mod::get()->getSavedValue<std::string>(spKey(id), ""); }
    bool spOn(int id) { return Mod::get()->getSavedValue<bool>(fmt::format("sp-on-{}", id), true); }
    void setSpOn(int id, bool on) { Mod::get()->setSavedValue(fmt::format("sp-on-{}", id), on); }
    int countSP(std::string const& s) { return int(std::count(s.begin(), s.end(), ';')); }

    std::map<int, Ref<GJGameLevel>> g_original; // copy id -> level it was searched from
    int g_goFrom = 0;                           // leaving this copy...
    Ref<GJGameLevel> g_goTo;                    // ...opens this level

    std::string plainLevel(GJGameLevel* level) {
        std::string s = level->m_levelString;
        if (s.empty() || s.find(';') != std::string::npos) return s;
        return ZipUtils::decompressString(s, false, 0);
    }

    CCSprite* spIcon(CircleBaseColor color) {
        auto l = CCLabelBMFont::create("SP", "bigFont.fnt");
        return CircleButtonSprite::create(l, color, CircleBaseSize::Small);
    }

    // ---------------------------------------------------------------- search job
    // One list on screen fed by several server pages, one request at a time.
    struct Query { Ref<GJSearchObject> obj; int pages; };
    struct Job {
        bool finder = false;
        std::string name;             // exact name wanted, or name of the original
        Ref<GJGameLevel> original;    // finder only
        std::vector<Query> queries;
    };
    std::map<std::string, std::shared_ptr<Job>> g_finder; // search key -> job

    GJSearchObject* makeSearch(std::string const& q, int song) {
        return GJSearchObject::create(SearchType::Search, q, "-", "-", 0, false, false, false, song, false, false,
            song > 0, song > 0, false, false, false, false, false, false, 0, 0, 0);
    }

    void openFinder(GJGameLevel* level) {
        auto job = std::make_shared<Job>();
        job->finder = true;
        job->name = std::string(level->m_levelName);
        job->original = level;
        // Same song + same start of the name is the strongest hint; the rest covers copies with another song.
        if (level->m_songID > 0) job->queries.push_back({ makeSearch(trim(cutQuery(job->name, "   ")), level->m_songID), 5 });
        job->queries.push_back({ makeSearch(cutQuery(job->name, " sp"), 0), 2 });
        job->queries.push_back({ makeSearch(cutQuery(job->name, " st"), 0), 2 });
        auto first = job->queries.front().obj;
        g_finder[std::string(first->getKey())] = job;
        CCDirector::sharedDirector()->pushScene(CCTransitionFade::create(.5f, LevelBrowserLayer::scene(first)));
    }
}

// ==================================================================== exact name + finder results
class $modify(LZBrowser, LevelBrowserLayer) {
    struct Fields {
        std::shared_ptr<lz::Job> job;
        size_t query = 0;
        int page = 0, batch = 0, scanned = 0;
        bool running = false, more = false, showing = false;
        std::string waiting;
        Ref<CCArray> found;
        std::set<int> ids;
        Ref<CCLabelBMFont> label;
    };

    void pickJob(GJSearchObject* obj) {
        auto f = m_fields.self();
        f->job = nullptr;
        if (!obj) return;
        if (auto it = lz::g_finder.find(std::string(obj->getKey())); it != lz::g_finder.end()) { f->job = it->second; return; }
        std::string q = obj->m_searchQuery;
        if (obj->m_searchType != SearchType::Search || obj->m_searchMode != 0 || lz::trim(q).empty() || !lz::exactOn()) return;
        f->job = std::make_shared<lz::Job>();
        f->job->name = lz::trim(q);
        f->job->queries.push_back({ obj, 1 << 20 });
    }

    void loadPage(GJSearchObject* obj) {
        auto f = m_fields.self();
        this->pickJob(obj);
        if (f->job) {
            f->query = 0; f->batch = 0; f->scanned = 0;
            f->page = f->job->finder ? 0 : obj->m_page;
            f->running = true; f->more = false;
            f->waiting = std::string(obj->getKey());
            f->found = CCArray::create();
            f->ids.clear();
            this->status(f->job->finder ? "Procurando StartPos..." : "Procurando nome exato...");
        }
        if (f->job) lz::step("list: scan");
        LevelBrowserLayer::loadPage(obj);
        if (f->job) this->hideArrows();
    }

    void status(std::string const& text) {
        auto f = m_fields.self();
        if (!f->label) {
            auto l = CCLabelBMFont::create("", "bigFont.fnt");
            l->setID("scan-status"_spr);
            l->setZOrder(50);
            this->addChild(l);
            f->label = l;
        }
        auto win = CCDirector::sharedDirector()->getWinSize();
        f->label->setPosition({ win.width / 2, win.height / 2 - 40.f });
        f->label->setString(text.c_str());
        f->label->setScale(.45f);
        f->label->limitLabelWidth(320.f, .45f, .1f);
        f->label->setVisible(!text.empty());
    }

    void hideArrows() {
        auto f = m_fields.self();
        if (m_leftArrow) m_leftArrow->setVisible(false);
        if (m_lastBtn) m_lastBtn->setVisible(false);
        if (m_pageBtn) m_pageBtn->setVisible(false);
        if (m_rightArrow) m_rightArrow->setVisible(!f->running && f->more);
    }

    bool accept(GJGameLevel* l) {
        auto f = m_fields.self();
        std::string n = l->m_levelName;
        if (!f->job->finder) return lz::sameName(n, f->job->name) || fmt::format("{}", l->m_levelID.value()) == f->job->name;
        return l->m_levelID.value() != f->job->original->m_levelID.value() && lz::isStartPosCopy(n, f->job->name);
    }

    // Takes one server page and decides what to ask next.
    void feed(CCArray* levels) {
        auto f = m_fields.self();
        int got = levels ? int(levels->count()) : 0;
        if (levels) for (auto l : CCArrayExt<GJGameLevel*>(levels)) {
            if (!l || !typeinfo_cast<GJGameLevel*>(l) || !this->accept(l)) continue;
            if (!f->ids.insert(l->m_levelID.value()).second) continue;
            f->found->addObject(l);
            if (f->job->finder) lz::g_original[l->m_levelID.value()] = f->job->original;
        }
        f->scanned++; f->batch++; f->page++;
        auto& qs = f->job->queries;
        if (got < 10 || f->page >= qs[f->query].pages) { f->query++; f->page = 0; }
        f->more = f->query < qs.size();
        if (!f->more || f->batch >= 10 || (!f->job->finder && f->found->count() >= 20)) return this->finish();
        this->status(fmt::format("Procurando... pagina {} ({} {})", f->scanned + 1, f->found->count(), f->found->count() == 1 ? "achado" : "achados"));
        this->runAction(CCSequence::create(CCDelayTime::create(.35f), CCCallFunc::create(this, callfunc_selector(LZBrowser::askNext)), nullptr));
    }

    void askNext() {
        auto f = m_fields.self();
        if (!f->running || !f->job || f->query >= f->job->queries.size()) return;
        auto base = f->job->queries[f->query].obj;
        auto obj = f->page == base->m_page ? base.data() : base->getPageObject(f->page);
        f->waiting = std::string(obj->getKey());
        auto glm = GameLevelManager::sharedState();
        if (auto stored = glm->getStoredOnlineLevels(f->waiting.c_str())) return this->feed(stored);
        glm->m_levelManagerDelegate = this;
        glm->getOnlineLevels(obj);
    }

    // Best copies first: same song and length, then closest object count, then downloads.
    void sortCopies() {
        auto f = m_fields.self();
        auto o = f->job->original;
        std::vector<Ref<GJGameLevel>> v;
        for (auto l : CCArrayExt<GJGameLevel*>(f->found)) v.push_back(l);
        auto tier = [&](GJGameLevel* l) {
            return (l->m_songID == o->m_songID && l->m_audioTrack == o->m_audioTrack ? 2 : 0) + (l->m_levelLength == o->m_levelLength ? 1 : 0);
        };
        auto gap = [&](GJGameLevel* l) {
            int a = l->m_objectCount.value(), b = o->m_objectCount.value();
            if (a <= 0 || b <= 0) return 2;
            double d = std::abs(a - b) / double(b);
            return d < .02 ? 0 : d < .15 ? 1 : 3;
        };
        std::stable_sort(v.begin(), v.end(), [&](auto& a, auto& b) {
            if (tier(a) != tier(b)) return tier(a) > tier(b);
            if (gap(a) != gap(b)) return gap(a) < gap(b);
            return a->m_downloads > b->m_downloads;
        });
        f->found = CCArray::create();
        for (auto& l : v) f->found->addObject(l);
    }

    void finish() {
        auto f = m_fields.self();
        f->running = false;
        f->waiting.clear();
        if (f->job->finder) this->sortCopies();
        f->showing = true;
        LevelBrowserLayer::setupLevelBrowser(f->found);
        f->showing = false;
        if (m_circle) m_circle->setVisible(false);
        this->hideArrows();
        if (m_countText) m_countText->setString(fmt::format("{} de {} paginas", f->found->count(), f->scanned).c_str());
        if (f->found->count()) return this->status("");
        if (f->job->finder) this->status("Nenhuma copia com StartPos achada");
        else this->status(f->more ? "Nenhum ainda. Use a seta para procurar mais" : "Nenhum level com esse nome exato");
    }

    void setupLevelBrowser(CCArray* levels) {
        auto f = m_fields.self();
        if (!f->job || f->showing || !f->running) return LevelBrowserLayer::setupLevelBrowser(levels);
        this->feed(levels);
    }

    void loadLevelsFinished(CCArray* levels, char const* key, int type) {
        auto f = m_fields.self();
        if (!f->job) return LevelBrowserLayer::loadLevelsFinished(levels, key, type);
        if (!f->running || !key || f->waiting != key) return;
        if (f->scanned == 0) return LevelBrowserLayer::loadLevelsFinished(levels, key, type); // first page: let the game close its loading state
        this->feed(levels);
    }

    void loadLevelsFailed(char const* key, int type) {
        auto f = m_fields.self();
        if (!f->job) return LevelBrowserLayer::loadLevelsFailed(key, type);
        if (!f->running || !key || f->waiting != key) return;
        this->feed(nullptr); // the server answers "-1" when a page is empty: go to the next search
    }

    void setupPageInfo(std::string info, char const* key) {
        auto f = m_fields.self();
        if (f->job && f->scanned > 0) return;
        LevelBrowserLayer::setupPageInfo(info, key);
        if (f->job) this->hideArrows();
    }

    void onNextPage(CCObject* sender) {
        auto f = m_fields.self();
        if (!f->job) return LevelBrowserLayer::onNextPage(sender);
        if (f->running || !f->more) return;
        f->running = true;
        f->batch = 0;
        this->hideArrows();
        this->status("Procurando mais...");
        this->askNext();
    }

    void onPrevPage(CCObject* sender) {
        if (!m_fields->job) LevelBrowserLayer::onPrevPage(sender);
    }

    std::string getSearchTitle() {
        auto f = m_fields.self();
        if (!f->job) return LevelBrowserLayer::getSearchTitle();
        return f->job->finder ? "StartPos: " + f->job->name : "Nome exato: " + f->job->name;
    }

    void onBack(CCObject* sender) {
        auto f = m_fields.self();
        if (!f->job || !f->job->finder) return LevelBrowserLayer::onBack(sender);
        auto glm = GameLevelManager::sharedState();
        if (glm->m_levelManagerDelegate == this) glm->m_levelManagerDelegate = nullptr;
        this->setKeypadEnabled(false);
        CCDirector::sharedDirector()->popSceneWithTransition(.5f, PopTransition::kPopTransitionFade);
    }
};

// ==================================================================== "Nome exato" switch
class $modify(LZSearch, LevelSearchLayer) {
    bool init(int type) {
        if (!LevelSearchLayer::init(type)) return false;
        if (type != 0 || !lz::enabled("exact-search")) return true;
        lz::step("search: start");
        auto win = CCDirector::sharedDirector()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("exact-menu"_spr);
        menu->setPosition({ win.width / 2 - 165.f, win.height - 64.f });
        auto t = CCMenuItemExt::createTogglerWithStandardSprites(.5f, [](CCMenuItemToggler* b) {
            Mod::get()->setSavedValue("exact-name", !b->isToggled());
        });
        t->toggle(lz::exactOn());
        t->setID("exact-toggle"_spr);
        menu->addChild(t);
        t->setPosition({ 0.f, 0.f });
        auto l = CCLabelBMFont::create("Nome exato", "bigFont.fnt");
        l->setScale(.32f);
        l->setAnchorPoint({ 0.f, .5f });
        l->setPosition(menu->getPosition() + CCPoint { 13.f, 0.f });
        this->addChild(l, 20);
        this->addChild(menu, 20);
        lz::step("search: done");
        return true;
    }
};

// ==================================================================== SP button on the level page
class $modify(LZInfo, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        if (!level || !lz::enabled("startpos")) return true;
        lz::step("level page: start");
        int id = level->m_levelID.value();
        if (lz::g_goTo && lz::g_goFrom == id) {
            lz::g_goFrom = 0;
            this->runAction(CCSequence::create(CCDelayTime::create(.8f), CCCallFunc::create(this, callfunc_selector(LZInfo::goOriginal)), nullptr));
        }
        else { lz::g_goTo = nullptr; lz::g_goFrom = 0; }

        bool has = !lz::savedSP(id).empty() && lz::spOn(id);
        auto btn = CCMenuItemExt::createSpriteExtra(lz::spIcon(has ? CircleBaseColor::Cyan : CircleBaseColor::Green), [this](CCMenuItemSpriteExtra*) { this->onSP(); });
        btn->setID("startpos-button"_spr);
        if (auto menu = typeinfo_cast<CCMenu*>(this->getChildByID("left-side-menu")); menu && menu->getLayout()) {
            menu->addChild(btn);
            menu->updateLayout();
        }
        else {
            auto m = CCMenu::create();
            m->setPosition({ 28.f, 62.f });
            m->addChild(btn);
            btn->setPosition({ 0.f, 0.f });
            this->addChild(m, 10);
        }
        lz::step("level page: done");
        return true;
    }

    void goOriginal() {
        auto level = lz::g_goTo;
        lz::g_goTo = nullptr;
        if (!level) return;
        CCDirector::sharedDirector()->replaceScene(CCTransitionFade::create(.5f, LevelInfoLayer::scene(level, false)));
    }

    void onSP() {
        int id = m_level->m_levelID.value();
        auto sp = lz::savedSP(id);
        if (sp.empty()) return lz::openFinder(m_level);
        bool on = lz::spOn(id);
        Ref<LZInfo> self = this;
        createQuickPopup("StartPos",
            fmt::format("Este level tem <cy>{} StartPos</c> guardados.\nAgora: {}\n\nNo <cg>0%</c> conta normal. Comecando no meio, e modo teste.", lz::countSP(sp), on ? "<cg>ligado</c>" : "<cr>desligado</c>"),
            on ? "Desligar" : "Ligar", "Procurar", [self, id, on](auto*, bool second) {
                if (second) return lz::openFinder(self->m_level);
                lz::setSpOn(id, !on);
                Notification::create(on ? "StartPos desligado" : "StartPos ligado", NotificationIcon::Success)->show();
            });
    }
};

// ==================================================================== StartPos inside the original
class $modify(LZPlay, PlayLayer) {
    struct Fields { bool injected = false, fromSP = false, ready = false; };

    void prepareCreateObjectsFromSetup(std::string& str) {
        int id = m_level ? m_level->m_levelID.value() : 0;
        auto sp = id > 0 && m_level->m_levelType == GJLevelType::Saved && lz::enabled("startpos") && lz::spOn(id) ? lz::savedSP(id) : std::string();
        if (sp.empty()) return PlayLayer::prepareCreateObjectsFromSetup(str);
        // Only the copy in memory changes. The saved level is never touched.
        std::string s = str;
        bool packed = s.find(';') == std::string::npos;
        if (packed) s = ZipUtils::decompressString(s, false, 0);
        if (s.find(';') == std::string::npos) return PlayLayer::prepareCreateObjectsFromSetup(str);
        s = lz::withStartPos(s, sp);
        std::string out = packed ? std::string(ZipUtils::compressString(s, false, 1, 0)) : s;
        m_fields->injected = true;
        PlayLayer::prepareCreateObjectsFromSetup(out);
    }

    // From 0% the run is normal; from a StartPos it is always test mode and saves nothing.
    void applyMode() {
        auto f = m_fields.self();
        if (!f->injected) return;
        f->fromSP = m_startPosObject != nullptr;
        m_isTestMode = f->fromSP;
    }
    void resetLevel() {
        bool before = m_isTestMode;
        this->applyMode();
        PlayLayer::resetLevel();
        this->applyMode();
        // The label is only refreshed once the level is running.
        if (m_fields->injected && m_fields->ready && m_isTestMode != before) this->updateTestModeLabel();
    }
    void setupHasCompleted() {
        PlayLayer::setupHasCompleted();
        m_fields->ready = true;
    }
};

class $modify(GJGameLevel) {
    void savePercentage(int percent, bool practice, int clicks, int attempts, bool valid) {
        auto pl = PlayLayer::get();
        if (pl && pl->m_level == this) {
            auto f = static_cast<LZPlay*>(pl)->m_fields.self();
            if (f->injected && f->fromSP) return;
        }
        GJGameLevel::savePercentage(percent, practice, clicks, attempts, valid);
    }
};

// ==================================================================== pause menu
class $modify(LZPause, PauseLayer) {
    struct Fields {
        std::vector<Ref<StartPosObject>> sps;
        int sel = 0; // 0 = start of the level
        Ref<CCLabelBMFont> label;
    };

    void customSetup() {
        PauseLayer::customSetup();
        auto pl = PlayLayer::get();
        if (!lz::enabled("startpos") || !pl || !pl->m_level || !pl->m_startPosObjects) return;
        auto f = m_fields.self();
        for (auto o : CCArrayExt<StartPosObject*>(pl->m_startPosObjects)) if (o) f->sps.push_back(o);
        if (f->sps.empty()) return;
        lz::step("pause: start");
        std::stable_sort(f->sps.begin(), f->sps.end(), [](auto& a, auto& b) { return a->getPositionX() < b->getPositionX(); });
        for (size_t i = 0; i < f->sps.size(); i++) if (f->sps[i].data() == pl->m_startPosObject) f->sel = int(i) + 1;

        auto menu = CCMenu::create();
        menu->setID("startpos-menu"_spr);
        menu->setPosition({ 0.f, 0.f });
        this->addChild(menu, 20);
        auto arrow = [&](bool right, float x) {
            auto s = CCSprite::createWithSpriteFrameName("GJ_arrow_03_001.png");
            s->setScale(.45f);
            s->setFlipX(right);
            auto b = CCMenuItemExt::createSpriteExtra(s, [this, right](CCMenuItemSpriteExtra*) { this->move(right ? 1 : -1); });
            b->setPosition({ x, 18.f });
            menu->addChild(b);
        };
        arrow(false, 20.f);
        arrow(true, 118.f);
        auto l = CCLabelBMFont::create("SP", "bigFont.fnt");
        l->setScale(.4f);
        auto go = CCMenuItemExt::createSpriteExtra(l, [this](CCMenuItemSpriteExtra*) { this->useSelected(); });
        go->setPosition({ 69.f, 18.f });
        menu->addChild(go);
        f->label = l;
        this->move(0);

        // Copy of a level we know: offer to take its StartPos to the original.
        if (static_cast<LZPlay*>(static_cast<PlayLayer*>(pl))->m_fields->injected || !this->original()) return;
        auto s = ButtonSprite::create("Usar no original", "goldFont.fnt", "GJ_button_01.png", .8f);
        s->setScale(.5f);
        auto b = CCMenuItemExt::createSpriteExtra(s, [this](CCMenuItemSpriteExtra*) { this->takeToOriginal(); });
        b->setID("use-on-original"_spr);
        b->setPosition({ 69.f, 42.f });
        menu->addChild(b);
    }

    GJGameLevel* original() {
        auto level = PlayLayer::get()->m_level;
        int id = level->m_levelID.value();
        if (id <= 0) return nullptr;
        if (auto it = lz::g_original.find(id); it != lz::g_original.end()) return it->second;
        int from = level->m_originalLevel.value();
        return from > 0 && from != id ? GameLevelManager::sharedState()->getSavedLevel(from) : nullptr;
    }

    void move(int d) {
        auto f = m_fields.self();
        int n = int(f->sps.size()) + 1;
        f->sel = (f->sel + d + n) % n;
        f->label->setString(f->sel ? fmt::format("SP {}/{}", f->sel, n - 1).c_str() : "0%");
    }

    void useSelected() {
        auto f = m_fields.self();
        auto pl = PlayLayer::get();
        if (!pl) return;
        pl->setActiveStartPosObject(f->sel ? f->sps[f->sel - 1].data() : nullptr);
        this->onRestartFull(nullptr);
    }

    void takeToOriginal() {
        Ref<GJGameLevel> copy = PlayLayer::get()->m_level, orig = this->original();
        if (!orig) return;
        int n = 0;
        auto sp = lz::startPosObjects(lz::plainLevel(copy), &n);
        if (!n) return Notification::create("Nao achei StartPos nesta copia", NotificationIcon::Error)->show();
        bool same = copy->m_songID == orig->m_songID && copy->m_audioTrack == orig->m_audioTrack && copy->m_levelLength == orig->m_levelLength;
        Ref<LZPause> self = this;
        createQuickPopup("Usar no original",
            fmt::format("Levar <cy>{} StartPos</c> para <cg>{}</c>?{}", n, std::string(orig->m_levelName),
                same ? "" : "\n\n<cr>Cuidado:</c> a musica ou a duracao desta copia e diferente. Os StartPos podem cair no lugar errado."),
            "Cancelar", "Levar", [self, copy, orig, sp](auto*, bool ok) {
                if (!ok) return;
                int id = orig->m_levelID.value();
                Mod::get()->setSavedValue(lz::spKey(id), sp);
                lz::setSpOn(id, true);
                lz::g_goFrom = copy->m_levelID.value();
                lz::g_goTo = orig;
                Notification::create("StartPos guardados no original", NotificationIcon::Success)->show();
                self->onQuit(nullptr);
            });
    }
};
