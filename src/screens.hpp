#pragma once
#include "popups.hpp"

namespace lz {
    class Screen : public CCLayer {
    protected:
        CCNode* m_body = nullptr;
        CCMenu* m_menu = nullptr;
        CCSize m_win;

        // Width of the content: never over the art of the corners.
        float wide() const { return m_win.width >= 520 ? std::min(m_win.width - 150.f, 530.f) : m_win.width - 50.f; }
        bool start(ccColor3B color = { 0, 102, 255 }) { // the blue of the game's own menus
            if (!CCLayer::init()) return false;
            m_win = CCDirector::sharedDirector()->getWinSize();
            auto bg = createLayerBG();
            bg->setColor(color);
            this->addChild(bg, -5);
            if (m_win.width >= 520) addSideArt(this, SideArt::Bottom); // the corners stay free of buttons
            auto back = sprite({ "GJ_arrow_01_001.png", "GJ_arrow_03_001.png" });
            iconButton(menu(this, 20), back, 25, m_win.height - 25, [this] { this->leave(); });
            this->setKeypadEnabled(true);
            return true;
        }
        virtual void build() = 0;
        virtual PopTransition way() { return PopTransition::kPopTransitionFade; }
        bool m_left = false;
        void leave() {
            if (m_left) return;
            m_left = true;
            this->setKeypadEnabled(false);
            CCDirector::sharedDirector()->popSceneWithTransition(.5f, this->way());
        }
        void keyBackClicked() override { this->leave(); }
        void fresh() {
            if (m_body) m_body->removeFromParent();
            m_body = CCNode::create();
            this->addChild(m_body, 3);
            m_menu = menu(m_body);
            this->build();
        }
        void onEnter() override {
            CCLayer::onEnter();
            g_owner = this;
            Ref<Screen> self = this;
            g_refresh = [this] { this->fresh(); };
            later([self] { if (self->isRunning()) { if (!g_list.empty()) readDone(); self->fresh(); } });
        }
        void onExit() override {
            if (g_owner == this) { g_owner = nullptr; g_refresh = nullptr; }
            CCLayer::onExit();
        }
        static inline Screen* g_owner = nullptr;
    };

    template <class T, class... A> void open(A&&... a) {
        auto l = make<T>(std::forward<A>(a)...);
        if (!l) return;
        auto s = CCScene::create();
        s->addChild(l);
        CCDirector::sharedDirector()->pushScene(CCTransitionFade::create(.5f, s));
    }

    // ---------------------------------------------------------------- one route
    class RouteScreen : public Screen {
        int m_slot = 0;
        std::set<int> m_refused;
        bool m_busy = false;
    public:
        bool init(int slot) {
            if (!this->start()) return false;
            m_slot = slot;
            return true;
        }
    protected:
        void build() override {
            if (!g_routes[m_slot]) return;
            auto& r = *g_routes[m_slot];
            float cx = m_win.width / 2, w = std::min(440.f, this->wide()), h = 214;
            text(m_body, r.name, GOLD, cx, m_win.height - 20, .85f, m_win.width - 160);
            size_t done = r.doneCount();
            bar(m_body, cx - 20, m_win.height - 43, 200, 100.f * float(done) / float(r.ids.size()));
            text(m_body, fmt::format("{}/{}", done, r.ids.size()), BIG, cx + 90, m_win.height - 43, .4f, 0, 0);

            float x = cx - w / 2, y = 34;
            panel(m_body, cx, y + h / 2, w + 12, h + 12);
            auto s = ScrollLayer::create(CCSize { w, h });
            s->ignoreAnchorPointForPosition(false);
            s->setAnchorPoint({ 0.f, 0.f });
            s->setPosition({ x, y });
            float rh = 38, top = std::max(h, rh * float(r.ids.size()));
            s->m_contentLayer->setContentSize({ w, top });
            m_body->addChild(s, 2);
            int next = r.next();
            float at = 0;
            for (size_t i = 0; i < r.ids.size(); i++) {
                auto d = g_list.get(r.ids[i]);
                if (!d) continue;
                RowLook k;
                k.left = fmt::format("{}", i + 1);
                k.done = isDone(d->id);
                k.now = d->id == next;
                if (k.now) at = rh * float(i) - rh;
                if (k.now) k.tex = CYAN;
                row(s->m_contentLayer, w, top - rh * float(i), rh, int(i), *d, k, [this, i, d = *d] { this->show(i, d); });
            }
            s->scrollToFromTop(std::clamp(at, 0.f, top - h));

            std::string kind;
            for (int i = 0; i < 3; i++) if ((r.filter.len >> i) & 1) kind += (kind.empty() ? "" : "/") + std::string(LEN[i + 2]);
            if (r.filter.style) kind += std::string("   ") + STYLE[r.filter.style];
            if (r.filter.age) kind += std::string("   ") + AGE[r.filter.age];
            text(m_body, m_busy ? "Procurando outro level..." : !next ? "Rota completa! GG" : fmt::format("Meta: {}     {}", goalText(r.goal), kind), next || m_busy ? CHAT : GOLD, cx, 15, .7f, w);

            auto trash = sprite({ "GJ_trashBtn_001.png", "GJ_deleteBtn_001.png" });
            trash->setScale(.8f);
            iconButton(m_menu, trash, m_win.width - 28, m_win.height - 28, [this] { this->erase(); });
        }

        void show(size_t i, Demon const& d) {
            auto& r = *g_routes[m_slot];
            bool goal = i + 1 == r.ids.size() && r.goal.id > 0;
            std::function<void()> swap;
            Ref<RouteScreen> self = this;
            if (!goal && !isDone(d.id)) swap = [self, i, id = d.id] { self->change(i, id); };
            if (auto p = make<LevelPopup>(d, "Trocar", swap)) p->show();
        }
        // Another level in the place of this one, about as hard and of the kind chosen for the route.
        void change(size_t i, int id) {
            auto& o = g_routes[m_slot];
            if (m_busy || !this->isRunning() || !o || i >= o->ids.size() || o->ids[i] != id) return;
            m_refused.insert(id);
            auto avoid = m_refused;
            avoid.insert(o->ids.begin(), o->ids.end());
            m_busy = true;
            refresh();
            Builder::run(this, { swapPlan(g_list, o->ids, i, o->goal) }, o->filter, avoid, nullptr, [this, i, id](std::vector<int> ids, bool) {
                m_busy = false;
                auto& o = g_routes[m_slot];
                auto d = ids.empty() ? nullptr : g_list.get(ids[0]);
                if (!d || !o || i >= o->ids.size() || o->ids[i] != id) toast("Nao achei outro level parecido", NotificationIcon::Error);
                else {
                    o->ids[i] = d->id;
                    orderRoute(g_list, o->ids);
                    saveRoute(m_slot);
                    toast("Agora e: " + d->name, NotificationIcon::Success);
                }
                refresh();
            });
        }

        void erase() {
            Ref<RouteScreen> self = this;
            createQuickPopup("Apagar rota", fmt::format("Apagar <cy>{}</c>?\nOs demons que voce passou continuam contando.", g_routes[m_slot]->name), "Nao", "Apagar", [self](auto*, bool yes) {
                if (!yes) return;
                g_routes[self->m_slot].reset();
                saveRoute(self->m_slot);
                self->leave();
            });
        }
    };

    // ---------------------------------------------------------------- hub
    class Hub : public Screen {
        bool m_loading = false, m_failed = false;
    public:
        bool init() {
            if (!this->start()) return false;
            loadRoutes();
            loadPlayer();
            auto l = logo();
            l->setPosition({ m_win.width / 2 + 8, m_win.height - 30 });
            this->addChild(l, 4);
            m_loading = true;
            Ref<Hub> self = this;
            withList([self](bool ok) {
                self->m_loading = false; self->m_failed = !ok;
                if (ok) readDone();
                if (self->isRunning()) refresh();
            });
            return true;
        }
    protected:
        PopTransition way() override { return PopTransition::kPopTransitionMoveInT; }

        void build() override {
            float cx = m_win.width / 2;
            if (g_list.empty()) {
                text(m_body, m_failed ? "Nao consegui baixar a lista de demons.\nConfere a internet e tenta de novo." : "Baixando a lista de demons...", BIG, cx, 170, .5f, m_win.width - 80);
                if (m_failed) button(m_menu, "Tentar de novo", GREEN, cx, 120, 170, 1.f, [this] {
                    m_failed = false; refresh();
                    Ref<Hub> self = this;
                    withList([self](bool ok) { self->m_failed = !ok; if (ok) readDone(); if (self->isRunning()) refresh(); });
                });
                return;
            }
            float all = this->wide(), x0 = cx - all / 2, gap = 8, pw = all > 430 ? 172 : 150, sw = all - pw - gap;
            this->profile(x0 + pw / 2, 165, pw, 184);
            for (int i = 0; i < SLOTS; i++) this->slot(i, x0 + all - sw / 2, 229 - 64.f * float(i), sw, 56);

            // Beaten levels of the routes that have no rating yet.
            std::set<int> ask;
            for (auto& r : g_routes) if (r) for (int id : r->ids) if (isDone(id) && !rateOf(id)) ask.insert(id);
            struct B { std::string s; char const* tex; std::function<void()> f; };
            B const b[] = {
                { "Sortear", PINK, [] { if (auto p = make<LuckPopup>()) p->show(); } },
                { "Buscar", CYAN, [] { if (auto p = make<ListPopup>(ListMode::Search)) p->show(); } },
                { "Recordes", CYAN, [] { if (auto p = make<RecordsPopup>()) p->show(); } },
                { "Demons", GREEN, [] { if (auto p = make<ListPopup>(ListMode::Done)) p->show(); } },
                { ask.empty() ? "Avaliar" : fmt::format("Avaliar ({})", ask.size()), GREEN, [] { if (auto p = make<ListPopup>(ListMode::Rate)) p->show(); } },
            };
            float bw = (all - gap * 4) / 5;
            for (int i = 0; i < 5; i++) fitButton(m_menu, b[i].s, b[i].tex, x0 + bw / 2 + (bw + gap) * float(i), 42, bw, .95f, b[i].f);
        }

        // Left box: where the player is now.
        void profile(float x, float y, float w, float h) {
            panel(m_body, x, y, w, h);
            float top = y + h / 2, left = x - w / 2;
            text(m_body, "Seu nivel", GOLD, x, top - 15, .6f, w - 50);
            auto info = sprite({ "GJ_infoIcon_001.png" });
            info->setScale(.7f);
            iconButton(m_menu, info, x + w / 2 - 14, top - 14, [] {
                createQuickPopup("Level Grinder",
                    "Leio os <cg>demons que voce passou</c> e os seus <cy>recordes</c>, comparo com os outros da mesma dificuldade e monto uma rota ate a sua meta.\n\n"
                    "Dificuldades: <cj>GDDL</c> (gdladder.com), feita pela comunidade.\nSua nota vale metade na hora de achar o seu nivel.", "OK", nullptr);
            });
            float s = skill();
            int d = 0;
            for (int i = 1; i < DIFFS; i++) if (s >= g_list.tierAt(i, 0)) d = i;
            auto f = face(d, 1.f);
            f->setPosition({ left + 30, top - 52 });
            m_body->addChild(f, 2);
            int b = band(g_list.posOf(d, s));
            text(m_body, fmt::format("{} Demon", DIFF[d]), BIG, left + 56, top - 44, .4f, w - 64, 0);
            text(m_body, BAND[b], BIG, left + 56, top - 60, .4f, w - 64, 0, BANDCOL[b]);
            float lo = g_list.tierAt(d, 0), hi = d + 1 < DIFFS ? g_list.tierAt(d + 1, 0) : g_list.all.back().tier;
            bar(m_body, x, top - 82, w - 20, hi > lo ? std::clamp(100.f * (s - lo) / (hi - lo), 0.f, 100.f) : 0.f);
            text(m_body, d + 1 < DIFFS ? fmt::format("Faltam {:.1f} tiers pro {}", std::max(.1f, hi - s), DIFF[d + 1]) : fmt::format("Tier {:.1f} de {:.0f}", s, hi), CHAT, x, top - 96, .58f, w - 16);

            std::array<int, DIFFS> n {};
            for (int id : g_done) if (auto k = g_list.get(id)) n[k->diff]++;
            box(m_body, x, top - 134, w - 14, 52, "square02b_001.png", 255, DEEP)->setScaleMultiplier(.5f);
            float step = (w - 22) / DIFFS;
            for (int i = 0; i < DIFFS; i++) {
                float xi = x + step * (float(i) - 2);
                auto k = face(i, .6f);
                if (!n[i]) k->setColor({ 110, 110, 110 });
                k->setPosition({ xi, top - 126 });
                m_body->addChild(k, 2);
                text(m_body, fmt::format("{}", n[i]), BIG, xi, top - 149, .34f, step - 3, .5f, n[i] ? ccWHITE : ccc3(150, 170, 210));
            }
            auto t = hardest();
            text(m_body, t ? "Mais dificil: " + t->name : "Nenhum demon ainda", CHAT, x, top - 172, .58f, w - 14, .5f, { 255, 225, 120 });
        }

        void slot(int i, float x, float y, float w, float h) {
            auto n = CCNode::create();
            n->setContentSize({ w, h });
            float cy = h / 2;
            if (auto& r = g_routes[i]) {
                panel(n, w / 2, cy, w, h);
                auto last = g_list.get(r->ids.back());
                auto f = face(last ? last->diff : r->goal.diff, .85f);
                f->setPosition({ 27, cy + 1 });
                n->addChild(f, 2);
                float x0 = 52, tw = w - x0 - 52;
                size_t done = r->doneCount();
                auto num = text(n, fmt::format("{}/{}", done, r->ids.size()), BIG, x0 + tw, cy + 16, .36f, 60, 1.f);
                text(n, r->name, GOLD, x0, cy + 16, .55f, tw - num->getScaledContentSize().width - 8, 0);
                bar(n, x0 + tw / 2, cy, tw, 100.f * float(done) / float(r->ids.size()));
                int next = r->next();
                auto d = next ? g_list.get(next) : nullptr;
                text(n, d ? "Proximo: " + d->name : next ? "Proximo: level fora da lista" : "Rota completa! GG", CHAT, x0, cy - 16, .6f, tw, 0, { 255, 235, 150 });
                auto p = sprite({ "GJ_playBtn2_001.png", "GJ_playBtn_001.png" });
                if (float ph = p->getContentSize().height; ph > 0) p->setScale(38.f / ph);
                p->setPosition({ w - 27, cy });
                n->addChild(p, 2);
            }
            else {
                panel(n, w / 2, cy, w, h, DEEP);
                auto p = sprite({ "GJ_plusBtn_001.png", "GJ_plus2Btn_001.png" });
                if (float ph = p->getContentSize().height; ph > 0) p->setScale(32.f / ph);
                auto t = text(n, "Criar rota", BIG, w / 2 + 20, cy, .5f, w - 80);
                p->setPosition({ w / 2 + 20 - t->getScaledContentSize().width / 2 - 24, cy });
                n->addChild(p, 2);
            }
            auto b = iconButton(m_menu, n, x, y, [this, i] {
                if (g_routes[i]) open<RouteScreen>(i);
                else if (auto p = make<CreatePopup>(i)) p->show();
            });
            b->m_scaleMultiplier = 1.03f;
        }
    };

    inline void openHub() {
        auto l = make<Hub>();
        if (!l) return;
        auto s = CCScene::create();
        s->addChild(l);
        CCDirector::sharedDirector()->pushScene(CCTransitionMoveInB::create(.4f, s));
    }
}
