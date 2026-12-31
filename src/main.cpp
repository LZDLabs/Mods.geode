#include <Geode/Geode.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include "screens.hpp"

// ==================================================================== arrow in the Creator menu
class $modify(LGCreator, CreatorLayer) {
    bool init() {
        if (!CreatorLayer::init()) return false;
        auto win = CCDirector::sharedDirector()->getWinSize();
        auto n = CCNode::create();
        auto l = CCLabelBMFont::create("Level Grinder", "goldFont.fnt");
        l->setScale(.5f);
        float w = l->getScaledContentSize().width + 10;
        n->setContentSize({ w, 32.f });
        l->setPosition({ w / 2, 25.f });
        n->addChild(l);
        auto a = lz::sprite({ "GJ_arrow_01_001.png", "GJ_arrow_03_001.png" });
        a->setScale(.38f);
        a->setRotation(-90.f); // the texture points left
        a->setPosition({ w / 2, 9.f });
        a->runAction(CCRepeatForever::create(CCSequence::create(
            CCEaseSineInOut::create(CCMoveBy::create(.5f, { 0.f, -2.5f })), CCEaseSineInOut::create(CCMoveBy::create(.5f, { 0.f, 2.5f })), nullptr)));
        n->addChild(a);
        auto m = CCMenu::create();
        m->setID("level-grinder-menu"_spr);
        m->setPosition({ win.width / 2, 17.f });
        auto b = lz::iconButton(m, n, 0, 0, [] { lz::step("hub: open"); lz::openHub(); });
        b->setID("level-grinder-button"_spr);
        this->addChild(m, 10);
        return true;
    }
};

// ==================================================================== button on the level page
class $modify(LGInfo, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        if (!level || level->m_levelID.value() <= 0) return true;
        // LZ Utils was installed after this level got its StartPos here: hand them over.
        int id = level->m_levelID.value();
        if (auto u = lz::utils(); u && lz::savedSP(id).empty()) if (auto sp = lz::load(lz::spKey(id)); !sp.empty()) u->setSavedValue<std::string>(lz::spKey(id), sp);
        if (!Mod::get()->getSettingValue<bool>("level-button")) return true;
        auto icon = lz::star(26);
        auto spr = CircleButtonSprite::create(icon, CircleBaseColor::Pink, CircleBaseSize::Small);
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [this](CCMenuItemSpriteExtra*) { this->onGrinder(); });
        btn->setID("level-grinder-button"_spr);
        if (auto menu = typeinfo_cast<CCMenu*>(this->getChildByID("left-side-menu")); menu && menu->getLayout()) {
            menu->addChild(btn);
            menu->updateLayout();
        }
        else {
            auto m = CCMenu::create();
            m->setPosition({ 28.f, 94.f });
            m->addChild(btn);
            btn->setPosition({ 0.f, 0.f });
            this->addChild(m, 10);
        }
        return true;
    }

    void onGrinder() {
        if (!m_level) return;
        // The game is still downloading this level: the StartPos search would steal the answer.
        if (std::string(m_level->m_levelString).empty()) return lz::toast("Espera o level terminar de baixar", NotificationIcon::Info);
        int id = m_level->m_levelID.value();
        lz::loadPlayer();
        if (lz::loadCached()) {
            lz::readDone();
            if (auto d = lz::g_list.get(id)) {
                if (auto p = lz::make<lz::LevelPopup>(*d, "", nullptr, false)) p->show();
                return;
            }
        }
        if (auto p = lz::make<lz::SPPopup>(id, std::string(m_level->m_levelName))) p->show();
    }
};

// ==================================================================== StartPos inside the original
// All of this stays asleep when LZ Utils is installed: it already does the same job.
class $modify(LGPlay, PlayLayer) {
    struct Fields { bool injected = false, fromSP = false, ready = false; int from = 0; };

    // Percent where this run starts. From a StartPos it is the place of the StartPos.
    int startPercent() {
        if (!m_startPosObject) return 0;
        float p = this->getCurrentPercent();
        if (p < .5f && m_levelLength > 0) p = m_startPosObject->getPositionX() / m_levelLength * 100.f;
        return std::clamp(int(p), 0, 100);
    }
    // Keeps the run as a record, only for online demons and never in practice or platformer.
    void keepRun(int to) {
        if (!m_level || m_isPracticeMode || m_isPlatformer || m_level->m_levelID.value() <= 0 || !m_level->m_demon.value()) return;
        int id = m_level->m_levelID.value();
        if (m_level->m_levelType == GJLevelType::Main) id = id == 14 ? 1 : id == 18 ? 2 : id == 20 ? 3 : 0; // Clubstep, ToE 2, Deadlocked in the list
        if (!id) return;
        if (!Mod::get()->getSettingValue<bool>("auto-records")) return;
        int from = m_fields->from;
        if (m_isTestMode && !from) return;
        if (to - from >= 5) lz::newRun(id, from, to);
    }
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        bool before = m_player1 && m_player1->m_isDead;
        PlayLayer::destroyPlayer(player, object);
        // Still alive: it was only the invisible spike of the start, or a noclip mod.
        if (!before && m_player1 && m_player1->m_isDead) this->keepRun(int(this->getCurrentPercent()));
    }
    void levelComplete() {
        this->keepRun(100);
        PlayLayer::levelComplete();
    }

    void prepareCreateObjectsFromSetup(std::string& str) {
        int id = m_level ? m_level->m_levelID.value() : 0;
        std::string sp;
        if (id > 0 && m_level->m_levelType == GJLevelType::Saved && !lz::utils() && Mod::get()->getSettingValue<bool>("startpos") && !lz::spOff(id)) sp = lz::savedSP(id);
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
        if (m_fields->injected && m_fields->ready && m_isTestMode != before) this->updateTestModeLabel();
        m_fields->from = this->startPercent();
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
            auto f = static_cast<LGPlay*>(pl)->m_fields.self();
            if (f->injected && f->fromSP) return;
        }
        GJGameLevel::savePercentage(percent, practice, clicks, attempts, valid);
    }
};

class $modify(LGPause, PauseLayer) {
    struct Fields {
        std::vector<Ref<StartPosObject>> sps;
        int sel = 0; // 0 = start of the level
        Ref<CCLabelBMFont> label;
    };

    void customSetup() {
        PauseLayer::customSetup();
        auto pl = PlayLayer::get();
        if (!pl || !pl->m_startPosObjects || !static_cast<LGPlay*>(pl)->m_fields->injected) return;
        auto f = m_fields.self();
        for (auto o : CCArrayExt<StartPosObject*>(pl->m_startPosObjects)) if (o) f->sps.push_back(o);
        if (f->sps.empty()) return;
        std::stable_sort(f->sps.begin(), f->sps.end(), [](auto& a, auto& b) { return a->getPositionX() < b->getPositionX(); });
        for (size_t i = 0; i < f->sps.size(); i++) if (f->sps[i].data() == pl->m_startPosObject) f->sel = int(i) + 1;

        auto menu = CCMenu::create();
        menu->setID("startpos-menu"_spr);
        menu->setPosition({ 0.f, 0.f });
        this->addChild(menu, 20);
        for (bool right : { false, true }) {
            auto s = lz::sprite({ "GJ_arrow_03_001.png", "GJ_arrow_01_001.png" });
            s->setScale(.45f);
            s->setFlipX(right);
            lz::iconButton(menu, s, right ? 118.f : 20.f, 18.f, [this, right] { this->move(right ? 1 : -1); });
        }
        auto l = CCLabelBMFont::create("SP", "bigFont.fnt");
        l->setScale(.4f);
        lz::iconButton(menu, l, 69.f, 18.f, [this] { this->useSelected(); });
        f->label = l;
        this->move(0);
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
};
