#pragma once
#include "popups.hpp"

namespace lz {
    class Screen : public CCLayer {
    protected:
        CCNode* m_body = nullptr;
        CCMenu* m_menu = nullptr;
        CCSize m_win;

        bool start(ccColor3B color) {
            if (!CCLayer::init()) return false;
            m_win = CCDirector::sharedDirector()->getWinSize();
            auto bg = createLayerBG();
            bg->setColor(color);
            this->addChild(bg, -5);
            addSideArt(this, SideArt::Bottom);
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
        Net* m_net = nullptr;
        std::vector<int> m_queue;
        std::set<int> m_refused;
        int m_round = 0;
        bool m_checking = false;
        float m_scroll = -1;
    public:
        bool init(int slot) {
            if (!this->start({ 60, 90, 200 })) return false;
            m_slot = slot;
            m_net = Net::create(this);
            return true;
        }
    protected:
        void build() override {
            if (!g_routes[m_slot]) return;
            auto& r = *g_routes[m_slot];
            float cx = m_win.width / 2, w = std::min(440.f, m_win.width - 130.f), h = 214;
            text(m_body, r.name, GOLD, cx, m_win.height - 20, .85f, m_win.width - 160);
            size_t done = r.doneCount();
            bar(m_body, cx, m_win.height - 42, 200, 100.f * float(done) / float(r.ids.size()));
            text(m_body, fmt::format("{}/{}", done, r.ids.size()), GOLD, cx + 108, m_win.height - 42, .5f, 0, 0);

            float x = cx - w / 2, y = 34;
            box(m_body, cx, y + h / 2, w + 8, h + 8, "square02b_001.png", 120);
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

            if (m_checking) text(m_body, "Conferindo os levels no servidor...", CHAT, cx, 18, .65f);
            else if (!next) text(m_body, "Rota completa! GG", GOLD, cx, 17, .7f);
            else text(m_body, fmt::format("Meta: {}", goalText(r.goal)), CHAT, cx, 18, .7f, w);

            auto trash = sprite({ "GJ_trashBtn_001.png", "GJ_deleteBtn_001.png" });
            trash->setScale(.8f);
            iconButton(m_menu, trash, m_win.width - 30, 60, [this] { this->erase(); });
            if (!r.checked && !m_checking && m_round == 0) { m_round = 1; later([self = Ref<RouteScreen>(this)] { if (self->isRunning()) self->check(); }); }
        }

        void show(size_t i, Demon const& d) {
            auto& r = *g_routes[m_slot];
            bool goal = i + 1 == r.ids.size() && r.goal.id > 0;
            std::function<void()> swap;
            Ref<RouteScreen> self = this;
            if (!goal && !isDone(d.id)) swap = [self, i, id = d.id] {
                m_swap(self, i, id);
            };
            if (auto p = make<LevelPopup>(d, "Trocar", swap)) p->show();
        }
        static void m_swap(Ref<RouteScreen> const& self, size_t i, int id) {
            auto& o = g_routes[self->m_slot];
            if (!o || i >= o->ids.size() || o->ids[i] != id) return;
            self->m_refused.insert(id);
            int n = swapStep(g_list, o->ids, i, self->m_refused, isDone, seed());
            if (!n) return toast("Nao achei outro level parecido", NotificationIcon::Error);
            o->ids[i] = n;
            o->checked = false;
            self->m_round = 0;
            saveRoute(self->m_slot);
            refresh();
            toast("Agora e: " + g_list.get(n)->name, NotificationIcon::Success);
        }

        // Levels that left the server, platformers and two player levels are swapped for others.
        void check() {
            auto& o = g_routes[m_slot];
            if (!o || m_checking) return;
            m_queue.clear();
            auto glm = GameLevelManager::sharedState();
            for (size_t i = 0; i < o->ids.size(); i++) {
                int id = o->ids[i];
                auto d = g_list.get(id);
                if (!d || d->official || isDone(id) || (i + 1 == o->ids.size() && o->goal.id > 0) || glm->getSavedLevel(id)) continue;
                m_queue.push_back(id);
            }
            if (m_queue.empty()) return this->checked(true);
            step(fmt::format("route: check {} levels", m_queue.size()));
            m_checking = true;
            refresh();
            this->ask();
        }
        void checked(bool ok) {
            m_checking = false;
            if (auto& o = g_routes[m_slot]; o && ok) { o->checked = true; saveRoute(m_slot); }
            refresh();
        }
        void ask() {
            if (!g_routes[m_slot]) return;
            if (m_queue.empty()) return this->checked(true);
            std::vector<int> part(m_queue.begin(), m_queue.begin() + long(std::min<size_t>(10, m_queue.size())));
            m_queue.erase(m_queue.begin(), m_queue.begin() + long(part.size()));
            m_net->list(GJSearchObject::create(SearchType::MapPackOnClick, join(part)), [this, part](CCArray* a) {
                if (!a || !a->count()) return this->checked(false); // no internet or no answer: keep the route as it is
                if (size_t(a->count()) * 2 < part.size()) return m_net->wait(.5f, [this] { this->ask(); }); // odd answer: trust the route
                std::set<int> good;
                for (auto l : CCArrayExt<GJGameLevel*>(a)) if (l && !l->isPlatformer() && !l->m_twoPlayerMode) good.insert(l->m_levelID.value());
                auto& o = g_routes[m_slot];
                if (!o) return;
                bool changed = false;
                for (int id : part) {
                    if (good.count(id)) continue;
                    m_refused.insert(id);
                    auto it = std::find(o->ids.begin(), o->ids.end(), id);
                    if (it == o->ids.end() || m_round > 60) continue;
                    m_round++;
                    if (int n = swapStep(g_list, o->ids, size_t(it - o->ids.begin()), m_refused, isDone, seed())) { *it = n; m_queue.push_back(n); changed = true; }
                }
                if (changed) { saveRoute(m_slot); refresh(); }
                m_net->wait(.5f, [this] { this->ask(); });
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
            if (!this->start({ 95, 45, 190 })) return false;
            loadRoutes();
            loadPlayer();
            auto l = logo();
            l->setPosition({ m_win.width / 2 + 8, m_win.height - 32 });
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
            float all = std::min(m_win.width - 70.f, 560.f), gap = 10, w = (all - gap * 2) / 3;
            for (int i = 0; i < SLOTS; i++) this->slot(i, cx - all / 2 + w / 2 + (w + gap) * float(i), 182, w, 142);

            struct B { char const* s; char const* tex; std::function<void()> f; };
            B const b[] = {
                { "Sortear", PINK, [this] { this->luck(); } },
                { "Buscar", CYAN, [] { if (auto p = make<ListPopup>(ListMode::Search)) p->show(); } },
                { "Demons", GREEN, [] { if (auto p = make<ListPopup>(ListMode::Done)) p->show(); } },
                { "Avaliar", GREEN, [] { if (auto p = make<ListPopup>(ListMode::Rate)) p->show(); } },
            };
            float bw = (all - gap * 3) / 4;
            for (int i = 0; i < 4; i++) button(m_menu, b[i].s, b[i].tex, cx - all / 2 + bw / 2 + (bw + gap) * float(i), 82, int(bw), 1.f, b[i].f);

            // Levels of the routes that were beaten and have no rating yet.
            bool ask = false;
            for (auto& r : g_routes) if (r) for (int id : r->ids) if (isDone(id) && !rateOf(id)) ask = true;
            if (ask) {
                auto e = sprite({ "exMark_001.png" });
                e->setScale(.45f);
                e->setPosition({ cx + all / 2 - 4, 98 });
                m_body->addChild(e, 20);
            }

            int n = 0;
            for (int id : g_done) if (g_list.get(id)) n++;
            auto h = hardest();
            box(m_body, cx, 42, std::min(all, 420.f), 34, "square02b_001.png", 110);
            text(m_body, fmt::format("{} {} na lista", n, n == 1 ? "demon passado" : "demons passados"), BIG, cx, h ? 49 : 42, .4f, 390);
            if (h) text(m_body, fmt::format("Mais dificil: {} ({})", h->name, placeText(*h)), CHAT, cx, 34, .6f, 390, .5f, { 255, 225, 120 });
            auto info = sprite({ "GJ_infoIcon_001.png" });
            iconButton(m_menu, info, m_win.width - 24, m_win.height - 24, [] {
                createQuickPopup("Level Grinder",
                    "Leio os <cg>demons que voce passou</c>, comparo cada um com os outros da mesma dificuldade e monto uma <cy>rota</c> ate a sua meta.\n\n"
                    "Dificuldades: <cj>GDDL</c> (gdladder.com), feita pela comunidade.\nSua nota vale metade na hora de achar o seu nivel.", "OK", nullptr);
            });
        }

        void slot(int i, float x, float y, float w, float h) {
            auto n = CCNode::create();
            n->setContentSize({ w, h });
            float cx = w / 2;
            if (auto& r = g_routes[i]) {
                auto bg = NineSlice::create("GJ_square01.png");
                bg->setContentSize({ w, h });
                bg->setPosition({ cx, h / 2 });
                n->addChild(bg);
                auto last = g_list.get(r->ids.back());
                auto f = face(last ? last->diff : r->goal.diff, .8f);
                f->setPosition({ cx, h - 26 });
                n->addChild(f, 2);
                text(n, r->name, GOLD, cx, h - 55, .55f, w - 18);
                size_t done = r->doneCount();
                bar(n, cx, h - 74, w - 34, 100.f * float(done) / float(r->ids.size()));
                text(n, fmt::format("{} de {} levels", done, r->ids.size()), BIG, cx, h - 92, .34f, w - 18);
                int next = r->next();
                auto d = next ? g_list.get(next) : nullptr;
                text(n, d ? "Proximo: " + d->name : "Rota completa!", CHAT, cx, h - 108, .6f, w - 18, .5f, { 255, 235, 150 });
                if (d) text(n, placeText(*d), CHAT, cx, h - 122, .55f, w - 18, .5f, BANDCOL[band(d->pos)]);
            }
            else {
                auto bg = NineSlice::create("square02b_001.png");
                bg->setContentSize({ w, h });
                bg->setPosition({ cx, h / 2 });
                bg->setColor({ 0, 0, 0 });
                bg->setOpacity(110);
                n->addChild(bg);
                auto p = sprite({ "GJ_plusBtn_001.png", "GJ_plus2Btn_001.png" });
                if (float ph = p->getContentSize().height; ph > 0) p->setScale(46.f / ph);
                p->setPosition({ cx, h / 2 + 12 });
                n->addChild(p, 2);
                text(n, "Criar rota", GOLD, cx, h / 2 - 34, .65f, w - 18);
            }
            auto b = iconButton(m_menu, n, x, y, [this, i] {
                if (g_routes[i]) open<RouteScreen>(i);
                else if (auto p = make<CreatePopup>(i)) p->show();
            });
            b->m_scaleMultiplier = 1.05f;
        }

        void luck() {
            createQuickPopup("Sortear", "Quer um <cg>level</c> do seu nivel ou uma <cy>rota</c> inteira?", "Level", "Rota", [](auto*, bool route) {
                if (!route) return randomLevel();
                int s = freeSlot();
                if (s < 0) return toast("Os 3 slots de rota estao cheios", NotificationIcon::Error);
                std::mt19937 rng(seed());
                float from = skill(), top = g_list.all.back().tier;
                float to = std::min(top, from + std::uniform_real_distribution<float>(2.f, 6.f)(rng));
                auto goal = pick(g_list, to, from, 99, -1, isDone, rng);
                if (!goal || !newRoute(s, "", { goal->id }, int(rng() % 3), 0)) return toast("Nao deu pra sortear uma rota", NotificationIcon::Error);
                toast("Rota sorteada: " + goal->name, NotificationIcon::Success);
                refresh();
            });
        }
        static void randomLevel() {
            std::mt19937 rng(seed());
            float s = skill();
            auto d = pick(g_list, s + std::uniform_real_distribution<float>(-.8f, 1.5f)(rng), 0, 99, -1, isDone, rng);
            if (!d) return toast("Nao achei level pra sortear", NotificationIcon::Error);
            if (auto p = make<LevelPopup>(*d, "Outro", [] { randomLevel(); })) p->show();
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
