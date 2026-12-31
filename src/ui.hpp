#pragma once
#include <Geode/ui/General.hpp>
#include <Geode/ui/NineSlice.hpp>
#include <Geode/ui/ProgressBar.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/TextInput.hpp>

#include "data.hpp"

namespace lz {
    inline constexpr char const* BIG = "bigFont.fnt";
    inline constexpr char const* GOLD = "goldFont.fnt";
    inline constexpr char const* CHAT = "chatFont.fnt";
    inline constexpr char const* GREEN = "GJ_button_01.png";
    inline constexpr char const* CYAN = "GJ_button_02.png";
    inline constexpr char const* PINK = "GJ_button_03.png";
    inline constexpr char const* GRAY = "GJ_button_04.png";
    inline constexpr char const* RED = "GJ_button_06.png";
    inline ccColor3B const BANDCOL[] = { { 120, 255, 120 }, { 255, 220, 80 }, { 255, 115, 95 } };

    // The screen on top rebuilds itself when something changes.
    inline std::function<void()> g_refresh;
    inline void refresh() { later([] { if (g_refresh) g_refresh(); }); }

    // First of these textures the game has.
    inline CCSprite* sprite(std::initializer_list<char const*> names) {
        for (auto n : names) if (CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName(n)) return CCSprite::createWithSpriteFrameName(n);
        return CCSprite::create();
    }
    inline CCSprite* star(float height) {
        auto s = sprite({ "GJ_bigStar_noShadow_001.png", "GJ_bigStar_001.png", "GJ_starsIcon_001.png" });
        if (float h = s->getContentSize().height; h > 0) s->setScale(height / h);
        return s;
    }
    inline CCSprite* face(int diff, float scale) {
        static int const N[] = { 7, 8, 6, 9, 10 };
        CCSprite* s = GJDifficultySprite::create(N[std::clamp(diff, 0, 4)], GJDifficultyName::Short);
        if (!s) s = CCSprite::create();
        s->setScale(scale);
        return s;
    }
    inline CCLabelBMFont* text(CCNode* to, std::string const& s, char const* font, float x, float y, float scale, float maxW = 0, float ax = .5f, ccColor3B col = ccWHITE) {
        auto l = CCLabelBMFont::create(s.c_str(), font, -1.f, kCCTextAlignmentCenter);
        l->setAnchorPoint({ ax, .5f });
        l->setPosition({ x, y });
        l->setScale(scale);
        if (maxW > 0) l->limitLabelWidth(maxW, scale, .1f);
        l->setColor(col);
        to->addChild(l, 5);
        return l;
    }
    inline CCMenuItemSpriteExtra* button(CCMenu* m, std::string const& s, char const* tex, float x, float y, int w, float scale, std::function<void()> cb) {
        auto spr = ButtonSprite::create(s.c_str(), w, true, BIG, tex, 30.f, .6f);
        spr->setScale(scale);
        auto b = CCMenuItemExt::createSpriteExtra(spr, [cb = std::move(cb)](CCMenuItemSpriteExtra*) { cb(); });
        b->setPosition({ x, y });
        m->addChild(b);
        return b;
    }
    inline CCMenuItemSpriteExtra* iconButton(CCMenu* m, CCNode* icon, float x, float y, std::function<void()> cb) {
        icon->setAnchorPoint({ .5f, .5f });
        auto b = CCMenuItemExt::createSpriteExtra(icon, [cb = std::move(cb)](CCMenuItemSpriteExtra*) { cb(); });
        b->setPosition({ x, y });
        m->addChild(b);
        return b;
    }
    inline NineSlice* box(CCNode* to, float x, float y, float w, float h, char const* tex = "square02b_001.png", GLubyte op = 90, ccColor3B col = { 0, 0, 0 }) {
        auto b = NineSlice::create(tex);
        b->setContentSize({ w, h });
        b->setPosition({ x, y });
        b->setColor(col);
        b->setOpacity(op);
        to->addChild(b, 0);
        return b;
    }
    inline CCMenu* menu(CCNode* to, int z = 10) {
        auto m = CCMenu::create();
        m->setPosition({ 0.f, 0.f });
        to->addChild(m, z);
        return m;
    }
    inline void bar(CCNode* to, float x, float y, float w, float pct) {
        auto b = ProgressBar::create(pct, ProgressBar::Style::Level);
        b->setAnchorPoint({ .5f, .5f });
        b->setPosition({ x, y });
        if (float cw = b->getContentSize().width; cw > 0) b->setScale(w / cw);
        to->addChild(b, 4);
    }

    // The logo: the title with stars that grow, one step at a time.
    inline CCNode* logo() {
        auto n = CCNode::create();
        auto t = CCLabelBMFont::create("Level Grinder", GOLD);
        t->setScale(1.1f);
        n->addChild(t, 2);
        float half = t->getScaledContentSize().width / 2;
        struct S { float x, y, h; };
        S const s[] = { { -half - 62, -13, 13 }, { -half - 42, -6, 19 }, { -half - 16, 3, 28 }, { half + 24, 1, 38 } };
        for (int i = 0; i < 4; i++) {
            auto st = star(s[i].h);
            float k = st->getScale();
            st->setPosition({ s[i].x, s[i].y });
            n->addChild(st, 1);
            st->runAction(CCRepeatForever::create(CCSequence::create(
                CCDelayTime::create(.18f * float(i)),
                CCEaseSineOut::create(CCScaleTo::create(.16f, k * 1.25f)), CCEaseSineIn::create(CCScaleTo::create(.22f, k)),
                CCDelayTime::create(1.8f - .18f * float(i)), nullptr)));
        }
        return n;
    }

    inline std::string placeText(Demon const& d) {
        if (d.official) return "Demon oficial";
        return fmt::format("{} Demon {}", DIFF[d.diff], BAND[band(d.pos)]);
    }

    // One level per line.
    struct RowLook { std::string left, btn = "Ver"; char const* tex = GREEN; bool done = false, now = false; };
    inline void row(CCNode* list, float w, float top, float h, int i, Demon const& d, RowLook const& k, std::function<void()> cb) {
        auto n = CCNode::create();
        n->setContentSize({ w, h });
        n->setPosition({ 0.f, top - h });
        list->addChild(n);
        ccColor4B c = k.now ? ccColor4B { 90, 150, 60, 255 } : i % 2 ? ccColor4B { 161, 88, 44, 255 } : ccColor4B { 194, 114, 62, 255 };
        n->addChild(CCLayerColor::create(c, w, h), -1);
        float x = 8, y = h / 2;
        if (!k.left.empty()) { text(n, k.left, GOLD, x + 11, y, .45f, 24); x += 26; }
        auto f = face(d.diff, .62f);
        f->setPosition({ x + 14, y });
        n->addChild(f);
        x += 32;
        float tw = w - x - (k.done ? 88.f : 64.f);
        text(n, d.name, BIG, x, y + 7, .42f, tw, 0);
        auto a = text(n, placeText(d), CHAT, x, y - 9, .6f, tw * .62f, 0, BANDCOL[band(d.pos)]);
        text(n, fmt::format("tier {:.1f}   por {}", d.tier, d.creator.empty() ? "-" : d.creator), CHAT, x + a->getScaledContentSize().width + 8, y - 9, .5f, tw - a->getScaledContentSize().width - 8, 0, { 255, 235, 200 });
        if (k.done) {
            auto ok = sprite({ "GJ_completesIcon_001.png" });
            ok->setScale(.6f);
            ok->setPosition({ w - 70, y });
            n->addChild(ok);
        }
        if (cb) button(menu(n), k.btn, k.tex, w - 32, y, 60, .62f, std::move(cb));
    }

    // Popup whose contents can be rebuilt.
    class Pop : public Popup {
    protected:
        CCNode* m_body = nullptr;
        CCMenu* m_menu = nullptr;
        bool start(float w, float h, std::string const& title) {
            if (!Popup::init(w, h)) return false;
            this->setTitle(title);
            return true;
        }
        virtual void build() = 0;
        void fresh() {
            if (m_body) m_body->removeFromParent();
            m_body = CCNode::create();
            m_mainLayer->addChild(m_body, 3);
            m_menu = menu(m_body);
            this->build();
        }
        void rebuild() { Ref<Pop> self = this; later([self] { if (self->getParent()) self->fresh(); }); }
        void close() { Ref<Pop> self = this; later([self] { if (self->getParent()) self->onClose(nullptr); }); }
        ScrollLayer* scroll(float x, float y, float w, float h, float inner) {
            box(m_body, x + w / 2, y + h / 2, w + 6, h + 6, "square02b_001.png", 110);
            auto s = ScrollLayer::create(CCSize { w, h });
            s->ignoreAnchorPointForPosition(false);
            s->setAnchorPoint({ 0.f, 0.f });
            s->setPosition({ x, y });
            s->m_contentLayer->setContentSize({ w, std::max(h, inner) });
            m_body->addChild(s, 2);
            return s;
        }
    };
    template <class T, class... A> T* make(A&&... a) {
        auto p = new T();
        if (p->init(std::forward<A>(a)...)) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
}
