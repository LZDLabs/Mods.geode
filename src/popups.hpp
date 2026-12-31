#pragma once
#include "ui.hpp"

namespace lz {
    // ---------------------------------------------------------------- opening a level
    inline void showLevel(GJGameLevel* l) {
        CCDirector::sharedDirector()->pushScene(CCTransitionFade::create(.5f, LevelInfoLayer::scene(l, false)));
    }
    inline void openDemon(Net* net, Demon const& d) {
        if (d.official) {
            CCDirector::sharedDirector()->pushScene(CCTransitionFade::create(.5f, LevelSelectLayer::scene(d.id == 1 ? 13 : d.id == 2 ? 17 : 19)));
            return;
        }
        toast("Abrindo " + d.name + "...", NotificationIcon::Loading);
        net->find(d.id, [](GJGameLevel* l) {
            if (l) showLevel(l);
            else toast("Nao achei esse level no servidor", NotificationIcon::Error);
        });
    }

    // ---------------------------------------------------------------- StartPos finder
    class SPPopup : public Pop {
        int m_id = 0;
        std::string m_name, m_status;
        int m_amount = 1;
        bool m_skip = true, m_busy = false;
        Net* m_net = nullptr;
        CCLabelBMFont* m_label = nullptr;

        Ref<GJGameLevel> m_orig;
        std::shared_ptr<LevelMap> m_map;
        std::vector<Ref<GJSearchObject>> m_queries;
        size_t m_query = 0, m_next = 0;
        std::vector<Ref<GJGameLevel>> m_cands;
        std::set<int> m_seen;
        std::map<int, std::string> m_names;
        std::vector<Copy> m_copies;
        Pack m_pack;

    public:
        bool init(int id, std::string const& name) {
            if (!this->start(370.f, 250.f, "StartPos")) return false;
            m_id = id; m_name = name;
            m_amount = std::clamp(int(Mod::get()->getSavedValue<int64_t>("sp-amount", 1)), 0, 2);
            m_net = Net::create(m_mainLayer);
            this->fresh();
            return true;
        }

    protected:
        void say(std::string const& s) {
            m_status = s;
            if (m_label) { m_label->setString(s.c_str()); m_label->setScale(.62f); m_label->limitLabelWidth(338.f, .62f, .1f); }
        }

        void build() override {
            float cx = m_size.width / 2;
            text(m_body, m_name, BIG, cx, 207, .45f, 320);
            char const* names[] = { "Poucos", "Medio", "Muitos" };
            for (int i = 0; i < 3; i++) button(m_menu, names[i], i == m_amount ? GREEN : GRAY, cx + 105.f * float(i - 1), 177, 110, .85f, [this, i] {
                if (m_busy) return;
                m_amount = i; Mod::get()->setSavedValue<int64_t>("sp-amount", i);
                m_pack = {};
                if (!m_copies.empty()) this->choose();
                this->rebuild();
            });
            auto t = CCMenuItemExt::createTogglerWithStandardSprites(.55f, [this](CCMenuItemToggler* b) {
                m_skip = !b->isToggled(); // the button only flips after this
                m_copies.clear(); m_pack = {}; m_status.clear();
                this->rebuild();
            });
            t->toggle(m_skip);
            t->setEnabled(!m_busy);
            t->setPosition({ cx - 92, 147 });
            m_menu->addChild(t);
            text(m_body, "Tirar StartPos bugado", BIG, cx - 76, 147, .38f, 0, 0);

            box(m_body, cx, 97, 346, 60);
            auto sp = savedSP(m_id);
            if (m_status.empty()) m_status = sp.empty() ? "Procuro copias deste level com StartPos\ne coloco os melhores no level original."
                : fmt::format("Este level ja tem {} StartPos guardados ({}).", countSP(sp), spOff(m_id) ? "desligados" : "ligados");
            m_label = text(m_body, "", CHAT, cx, 97, .62f);
            this->say(m_status);
            text(m_body, "Do 0% conta normal. Comecando no meio, e modo teste.", CHAT, cx, 56, .5f, 340, .5f, { 170, 220, 255 });

            if (m_busy) return;
            if (!m_pack.sps.empty()) {
                button(m_menu, "Usar no original", GREEN, cx - 62, 27, 190, .85f, [this] { this->apply(); });
                button(m_menu, "Procurar", CYAN, cx + 92, 27, 120, .85f, [this] { this->begin(); });
            }
            else if (!sp.empty()) {
                button(m_menu, "Procurar", CYAN, cx - 58, 27, 120, .85f, [this] { this->begin(); });
                button(m_menu, spOff(m_id) ? "Ligar" : "Desligar", spOff(m_id) ? GREEN : RED, cx + 58, 27, 120, .85f, [this] {
                    setSpOff(m_id, !spOff(m_id)); m_status.clear(); this->rebuild();
                });
            }
            else button(m_menu, "Procurar", GREEN, cx, 27, 150, .9f, [this] { this->begin(); });
        }

        void stop(std::string const& s) { m_busy = false; m_status = s; this->rebuild(); }

        void begin() {
            if (m_busy) return;
            m_busy = true; m_pack = {}; m_copies.clear(); m_cands.clear(); m_queries.clear(); m_seen.clear();
            m_query = m_next = 0;
            m_status = "Pegando o level original...";
            this->rebuild();
            step(fmt::format("sp: original {}", m_id));
            m_net->find(m_id, [this](GJGameLevel* l) {
                if (!l) return this->stop("Nao consegui achar o level original.");
                m_orig = l;
                if (!std::string(l->m_levelString).empty()) return this->readOriginal();
                m_net->download(m_id, [this](GJGameLevel* l) {
                    if (!l || std::string(l->m_levelString).empty()) return this->stop("Nao consegui baixar o level original.");
                    m_orig = l;
                    this->readOriginal();
                });
            });
        }

        // Reading a big level takes a while, so it runs outside the main thread.
        void read(std::string packed, std::function<void(LevelMap&&)> cb) {
            Ref<SPPopup> self = this;
            auto keep = new Ref<SPPopup>(self); // released on the main thread
            std::thread([keep, packed = std::move(packed), cb = std::move(cb)]() mutable {
                auto map = std::make_shared<LevelMap>(readLevel(unpack(std::move(packed))));
                Loader::get()->queueInMainThread([keep, map, cb = std::move(cb)] {
                    if ((*keep)->getParent()) cb(std::move(*map));
                    delete keep;
                });
            }).detach();
        }

        void readOriginal() {
            this->read(m_orig->m_levelString, [this](LevelMap&& m) {
                if (m.objs.empty()) return this->stop("Nao consegui ler o level original.");
                m_map = std::make_shared<LevelMap>(std::move(m));
                std::string name = m_orig->m_levelName;
                auto add = [&](std::string const& q, int song, int pages) {
                    for (int p = 0; p < pages; p++) m_queries.push_back(GJSearchObject::create(SearchType::Search, q, "-", "-", p, false, false, false, song, false, false,
                        song > 0, song > 0, false, false, false, false, false, false, 0, 0, 0));
                };
                if (m_orig->m_songID > 0) add(trim(cutQuery(name, "   ")), m_orig->m_songID, 3);
                add(cutQuery(name, " sp"), 0, 1);
                add(cutQuery(name, " st"), 0, 2);
                this->ask();
            });
        }

        void ask() {
            if (m_query >= m_queries.size()) return this->rank();
            this->say(fmt::format("Procurando copias... {} achadas", m_cands.size()));
            m_net->list(m_queries[m_query++], [this](CCArray* a) {
                if (a) for (auto l : CCArrayExt<GJGameLevel*>(a)) {
                    if (!l || l->m_levelID.value() == m_id || !isStartPosCopy(l->m_levelName, m_orig->m_levelName)) continue;
                    if (m_seen.insert(l->m_levelID.value()).second) m_cands.push_back(l);
                }
                m_net->wait(.4f, [this] { this->ask(); });
            });
        }

        void rank() {
            step(fmt::format("sp: {} copies", m_cands.size()));
            auto value = [this](GJGameLevel* l) {
                int v = (l->m_songID == m_orig->m_songID && l->m_audioTrack == m_orig->m_audioTrack ? 4 : 0) + (l->m_levelLength == m_orig->m_levelLength ? 2 : 0);
                double a = l->m_objectCount.value(), b = m_orig->m_objectCount.value();
                if (a > 0 && b > 0 && std::abs(a - b) < b * .02) v += 1;
                return v;
            };
            std::stable_sort(m_cands.begin(), m_cands.end(), [&](auto& a, auto& b) {
                int x = value(a), y = value(b);
                return x != y ? x > y : a->m_downloads > b->m_downloads;
            });
            if (m_cands.empty()) return this->stop("Nao achei nenhuma copia com StartPos\ndeste level no servidor.");
            this->nextCopy();
        }

        bool enough() {
            auto p = bestPack(m_copies, m_amount, m_map->end);
            if (p.share < .95f) return false;
            return m_amount == 2 ? p.sps.size() >= 20 : int(p.sps.size()) >= wanted(m_amount);
        }

        void nextCopy() {
            size_t limit = std::min<size_t>(m_cands.size(), m_amount == 2 ? 8 : 6);
            if (m_next >= limit || this->enough()) return this->finish();
            auto glm = GameLevelManager::sharedState();
            Ref<GJGameLevel> l = m_cands[m_next++];
            int id = l->m_levelID.value();
            m_names[id] = l->m_levelName;
            this->say(fmt::format("Conferindo copia {} de {}\n{}", m_next, limit, std::string(l->m_levelName)));
            Ref<GJGameLevel> had = glm->getSavedLevel(id);
            if (had && !std::string(had->m_levelString).empty()) return this->test(id, had->m_levelString, .1f);
            bool mine = !had;
            m_net->download(id, [this, id, mine](GJGameLevel* l) {
                std::string s = l ? std::string(l->m_levelString) : "";
                // Downloading saves the level: take out the copies the player did not have.
                if (mine) later([id] {
                    auto glm = GameLevelManager::sharedState();
                    if (Ref<GJGameLevel> saved = glm->getSavedLevel(id)) glm->deleteLevel(saved);
                });
                if (s.empty()) return m_net->wait(1.f, [this] { this->nextCopy(); });
                this->test(id, s, 1.f);
            });
        }

        void test(int id, std::string const& data, float pause) {
            this->read(data, [this, id, pause](LevelMap&& m) {
                m_copies.push_back(judge(id, std::move(m), *m_map, m_skip));
                auto& c = m_copies.back();
                step(fmt::format("sp: copy {} same {:.2f} good {} bugged {}", id, c.share, c.good.size(), c.bugged));
                m_net->wait(pause, [this] { this->nextCopy(); });
            });
        }

        void choose() {
            m_pack = bestPack(m_copies, m_amount, m_map->end);
            if (m_pack.sps.empty()) { m_status = "As copias que achei sao diferentes do original\nou so tem StartPos bugado."; return; }
            std::string where;
            for (size_t i = 0; i < m_pack.sps.size(); i++) where += fmt::format("{}%{}", int(m_pack.sps[i].x / m_map->end * 100), i % 14 == 13 ? "\n" : " ");
            m_status = fmt::format("{} StartPos bons, da copia \"{}\"{}\n{}", m_pack.sps.size(), m_names[m_pack.from],
                m_pack.bugged ? fmt::format(" ({} bugados fora)", m_pack.bugged) : "", where);
        }
        void finish() { this->choose(); this->stop(m_status); }

        void apply() {
            keepSP(m_id, packString(m_pack));
            step(fmt::format("sp: {} kept for {}", m_pack.sps.size(), m_id));
            toast(fmt::format("{} StartPos no original!", m_pack.sps.size()), NotificationIcon::Success);
            m_pack = {}; m_status.clear();
            this->rebuild();
        }
    };

    // ---------------------------------------------------------------- own rating
    class RatePopup : public Pop {
        Demon m_d;
        int m_rate = 0;
    public:
        bool init(Demon const& d) {
            if (!this->start(320.f, 180.f, "Avaliar")) return false;
            m_d = d; m_rate = rateOf(d.id);
            this->fresh();
            return true;
        }
    protected:
        void build() override {
            float cx = m_size.width / 2;
            text(m_body, m_d.name, BIG, cx, 138, .5f, 280);
            text(m_body, m_d.official ? "Pra um demon, ele foi:" : fmt::format("Pra um {} Demon, ele foi:", DIFF[m_d.diff]), CHAT, cx, 118, .7f);
            for (int i = 1; i <= 5; i++) {
                auto s = star(34);
                if (i > m_rate) s->setColor({ 80, 80, 80 });
                iconButton(m_menu, s, cx + 44.f * float(i - 3), 86, [this, i] { m_rate = i; this->rebuild(); });
            }
            text(m_body, m_rate ? RATE[m_rate - 1] : "Toque nas estrelas", GOLD, cx, 57, .6f);
            if (m_rate) button(m_menu, "Salvar", GREEN, cx, 26, 110, .85f, [this] {
                setRate(m_d.id, m_rate);
                toast("Nota salva. Ela ja vale pras proximas rotas", NotificationIcon::Success);
                refresh();
                this->close();
            });
        }
    };

    // ---------------------------------------------------------------- records of one level
    class RecordPopup : public Pop {
        Demon m_d;
        TextInput* m_from = nullptr;
        TextInput* m_to = nullptr;
        std::function<void()> m_closed;
        TextInput* field(float x, char const* hint) {
            auto in = TextInput::create(60.f, hint, CHAT);
            in->setCommonFilter(CommonFilter::Uint);
            in->setMaxCharCount(3);
            in->setPosition({ x, 30.f });
            m_mainLayer->addChild(in, 6);
            return in;
        }
    public:
        bool init(Demon const& d) {
            if (!this->start(370.f, 270.f, d.name)) return false;
            loadRuns();
            m_d = d;
            m_from = this->field(82, "0");
            m_to = this->field(186, "100");
            this->fresh();
            return true;
        }
        void onClosed(std::function<void()> f) { m_closed = std::move(f); }
    protected:
        void onExit() override { refresh(); if (m_closed) later(m_closed); Pop::onExit(); }

        void build() override {
            float cx = m_size.width / 2, w = 310, x0 = cx - w / 2;
            int best = bestOf(m_d.id), parts = partsToCover(g_runs, m_d.id, best);
            text(m_body, fmt::format("Do 0%: {}%", best), GOLD, x0, 222, .62f, 140, 0);
            text(m_body, best >= 100 ? "Passou!" : parts ? fmt::format("Voce ja faz ele em {} partes", parts) : best ? "Ainda tem parte que voce nao fez" : "", CHAT, x0 + w, 222, .6f, 165, 1.f, best >= 100 || parts ? ccc3(140, 255, 120) : ccc3(255, 235, 200));
            // The bar is the run from 0%; the yellow marks under it are the parts done from the middle.
            bar(m_body, cx, 202, w, float(best));
            std::vector<Run> mine;
            for (auto& r : g_runs) if (r.id == m_d.id) mine.push_back(r);
            for (auto& r : mine) if (r.from > 0) {
                auto l = CCLayerColor::create({ 255, 205, 60, 255 }, std::max(2.f, w * float(r.to - r.from) / 100.f), 3);
                l->setPosition({ x0 + w * float(r.from) / 100.f, 187 });
                m_body->addChild(l, 3);
            }
            std::reverse(mine.begin(), mine.end()); // newest first
            float rh = 24;
            auto s = this->scroll(x0, 60, w, 118, rh * float(mine.size()));
            float top = s->m_contentLayer->getContentSize().height;
            for (size_t i = 0; i < mine.size(); i++) {
                auto n = CCNode::create();
                n->setContentSize({ w, rh });
                n->setPosition({ 0.f, top - rh * float(i + 1) });
                s->m_contentLayer->addChild(n);
                n->addChild(CCLayerColor::create(i % 2 ? ccColor4B { 161, 88, 44, 255 } : ccColor4B { 194, 114, 62, 255 }, w, rh), -1);
                auto r = mine[i];
                text(n, r.from ? fmt::format("{}% ate {}%", r.from, r.to) : fmt::format("{}%", r.to), BIG, 10, rh / 2, .42f, 150, 0, r.from ? ccc3(255, 215, 90) : ccc3(160, 255, 130));
                text(n, dateText(r.date), CHAT, w - 40, rh / 2, .55f, 90, 1.f);
                auto t = sprite({ "GJ_deleteIcon_001.png", "GJ_resetBtn_001.png" });
                t->setScale(.6f);
                iconButton(menu(n), t, w - 18, rh / 2, [this, r] {
                    std::erase_if(g_runs, [&](Run const& a) { return a.id == r.id && a.from == r.from && a.to == r.to; });
                    saveRuns();
                    this->rebuild();
                });
            }
            s->scrollToTop();
            if (mine.empty()) text(m_body, "Nenhum recorde anotado.\nEscreve embaixo ou so joga: eu anoto sozinho.", CHAT, cx, 120, .7f, 280);
            text(m_body, "De", GOLD, 34, 30, .5f);
            text(m_body, "% ate", GOLD, 134, 30, .5f);
            text(m_body, "%", GOLD, 226, 30, .5f);
            button(m_menu, "Anotar", GREEN, 296, 30, 110, .85f, [this] { this->add(); });
        }
        void add() {
            auto a = std::string(m_from->getString()), b = std::string(m_to->getString());
            if (b.empty()) return toast("Escreve ate quantos % voce foi", NotificationIcon::Info);
            int from = toInt(a), to = toInt(b);
            if (to > 100 || from >= to) return toast("Essa porcentagem nao da", NotificationIcon::Error);
            if (!newRun(m_d.id, from, to)) return toast("Voce ja tem um recorde melhor que esse", NotificationIcon::Info);
            m_from->setString(""); m_to->setString("");
            toast("Recorde anotado!", NotificationIcon::Success);
            this->rebuild();
        }
    };

    // ---------------------------------------------------------------- one level
    class LevelPopup : public Pop {
        Demon m_d;
        std::string m_extra;            // extra button (another random level, swap in the route)
        std::function<void()> m_onExtra;
        bool m_canOpen = true;
        Net* m_net = nullptr;
    public:
        bool init(Demon const& d, std::string const& extra = "", std::function<void()> onExtra = nullptr, bool canOpen = true) {
            if (!this->start(370.f, 240.f, d.name)) return false;
            m_d = d; m_extra = extra; m_onExtra = std::move(onExtra); m_canOpen = canOpen;
            m_net = Net::create(m_mainLayer);
            this->fresh();
            return true;
        }
    protected:
        void build() override {
            float cx = m_size.width / 2;
            bool done = isDone(m_d.id);
            auto f = face(m_d.diff, 1.05f);
            f->setPosition({ 48, 168 });
            m_body->addChild(f, 2);
            text(m_body, "por " + (m_d.creator.empty() ? "-" : m_d.creator), GOLD, 88, 196, .5f, 200, 0);
            text(m_body, placeText(m_d), BIG, 88, 178, .45f, 250, 0, BANDCOL[band(m_d.pos)]);
            auto len = lenText(m_d.id);
            text(m_body, fmt::format("Tier {:.2f}{}{}", m_d.tier, len.empty() ? "" : "   " + len, m_d.enjoy >= 0 ? fmt::format("   Diversao {:.1f}/10", m_d.enjoy) : ""), CHAT, 88, 161, .65f, 260, 0);
            if (auto r = done ? std::string() : recordText(m_d.id); !r.empty()) text(m_body, "Recorde: " + r, CHAT, 88, 147, .62f, 260, 0, { 255, 225, 120 });
            if (done) {
                auto ok = sprite({ "GJ_completesIcon_001.png" });
                ok->setPosition({ 338, 187 });
                m_body->addChild(ok, 3);
            }
            // Where it sits among the levels of its difficulty.
            float w = 300, x0 = cx - w / 2, y = 128;
            box(m_body, cx, y, w + 8, 18, "square02b_001.png", 160);
            for (int i = 0; i < 3; i++) {
                auto c = BANDCOL[i];
                auto l = CCLayerColor::create({ c.r, c.g, c.b, 190 }, w / 3 - 2, 8);
                l->setPosition({ x0 + w / 3 * float(i) + 1, y - 4 });
                m_body->addChild(l, 1);
            }
            auto st = star(22);
            st->setPosition({ x0 + w * std::clamp(m_d.pos, .02f, .98f), y });
            m_body->addChild(st, 3);
            text(m_body, m_d.official ? "Comparado com os Easy Demons" : fmt::format("Mais dificil que {}% dos {} Demons", int(m_d.pos * 100), DIFF[m_d.diff]), CHAT, cx, 108, .62f, 320);

            if (m_canOpen) button(m_menu, "Abrir level", GREEN, m_d.official ? cx : cx - 84, 77, 165, .9f, [this] { openDemon(m_net, m_d); });
            if (!m_d.official) button(m_menu, savedSP(m_d.id).empty() ? "StartPos" : fmt::format("StartPos: {}", countSP(savedSP(m_d.id))), CYAN, m_canOpen ? cx + 84 : cx, 77, 165, .9f, [this] {
                if (auto p = make<SPPopup>(m_d.id, m_d.name)) p->show();
            });
            struct B { std::string s; char const* tex; std::function<void()> f; };
            std::vector<B> v;
            if (done) v.push_back({ rateOf(m_d.id) ? fmt::format("Nota: {}", RATE[rateOf(m_d.id) - 1]) : "Avaliar", GREEN, [this] { if (auto p = make<RatePopup>(m_d)) p->show(); } });
            if (!done) v.push_back({ "Ja passei", GRAY, [this] { setMarked(m_d.id, true); refresh(); this->rebuild(); } });
            else if (g_marked.count(m_d.id)) v.push_back({ "Desmarcar", GRAY, [this] { setMarked(m_d.id, false); refresh(); this->rebuild(); } });
            if (!done) v.push_back({ "Recordes", CYAN, [this] {
                Ref<LevelPopup> self = this;
                if (auto p = make<RecordPopup>(m_d)) { p->onClosed([self] { self->rebuild(); }); p->show(); }
            } });
            if (m_onExtra) v.push_back({ m_extra, PINK, [this] { auto f = m_onExtra; this->close(); later(f); } });
            for (size_t i = 0; i < v.size(); i++) button(m_menu, v[i].s, v[i].tex, cx + 112.f * (float(i) - float(v.size() - 1) / 2), 32, 135, .75f, v[i].f);
        }
    };

    // ---------------------------------------------------------------- lists: search, beaten demons, rate, pick a goal
    enum class ListMode { Search, Done, Rate, Pick };
    class ListPopup : public Pop {
        ListMode m_mode = ListMode::Search;
        std::function<void(Demon const&)> m_pick;
        std::string m_query;
        int m_diff = -1, m_page = 0;
        static constexpr int PER = 25;
    public:
        bool init(ListMode mode, std::function<void(Demon const&)> pick = nullptr) {
            if (!this->start(430.f, 290.f, mode == ListMode::Search ? "Buscar demon" : mode == ListMode::Done ? "Meus demons" : mode == ListMode::Rate ? "Avaliar" : "Escolher level")) return false;
            m_mode = mode; m_pick = std::move(pick);
            if (this->typing()) {
                auto in = TextInput::create(230.f, "Nome ou ID", CHAT);
                in->setCommonFilter(CommonFilter::Any);
                in->setMaxCharCount(24);
                in->setPosition({ 137.f, 240.f });
                in->setScale(.9f);
                in->setCallback([this](std::string const& s) { m_query = s; m_page = 0; this->rebuild(); });
                m_mainLayer->addChild(in, 6);
            }
            this->fresh();
            return true;
        }
    protected:
        bool typing() const { return m_mode == ListMode::Search || m_mode == ListMode::Pick; }

        std::vector<Demon const*> levels() {
            if (this->typing()) return g_list.search(m_query, m_diff, 200);
            std::vector<Demon const*> v;
            for (int id : g_done) if (auto d = g_list.get(id)) {
                if (m_diff >= 0 && d->diff != m_diff) continue;
                if (m_mode == ListMode::Rate && rateOf(id)) continue;
                v.push_back(d);
            }
            std::sort(v.begin(), v.end(), [](auto a, auto b) { return a->tier > b->tier; });
            return v;
        }

        void build() override {
            float right = 290;
            if (!this->typing()) {
                std::array<int, DIFFS> n {};
                for (int id : g_done) if (auto d = g_list.get(id)) n[d->diff]++;
                std::string s;
                for (int i = 0; i < DIFFS; i++) if (n[i]) s += fmt::format("{} {}   ", n[i], DIFF[i]);
                text(m_body, m_mode == ListMode::Rate ? "Passou e ainda nao deu nota:" : s.empty() ? "Nenhum demon ainda" : s, CHAT, 24, 240, .65f, 235, 0);
            }
            for (int i = 0; i < DIFFS; i++) {
                auto f = face(i, .62f);
                if (m_diff != i) f->setColor(m_diff < 0 ? ccc3(200, 200, 200) : ccc3(90, 90, 90));
                iconButton(m_menu, f, right + 27.f * float(i), 240, [this, i] { m_diff = m_diff == i ? -1 : i; m_page = 0; this->rebuild(); });
            }
            auto v = this->levels();
            int pages = std::max(1, int(v.size() + PER - 1) / PER);
            m_page = std::clamp(m_page, 0, pages - 1);
            size_t a = size_t(m_page * PER), b = std::min(v.size(), a + PER);
            float w = 390, h = 178, rh = 34;
            auto s = this->scroll(20, 36, w, h, rh * float(b - a));
            float top = s->m_contentLayer->getContentSize().height;
            for (size_t i = a; i < b; i++) {
                Demon d = *v[i];
                RowLook k;
                k.done = this->typing() && isDone(d.id);
                k.btn = m_mode == ListMode::Pick ? "Esse" : m_mode == ListMode::Rate ? "Nota" : "Ver";
                row(s->m_contentLayer, w, top - rh * float(i - a), rh, int(i), d, k, [this, d] {
                    if (m_mode == ListMode::Pick) { auto f = m_pick; this->close(); if (f) later([f, d] { f(d); }); }
                    else if (m_mode == ListMode::Rate) { if (auto p = make<RatePopup>(d)) p->show(); this->close(); }
                    else if (auto p = make<LevelPopup>(d)) p->show();
                });
            }
            s->scrollToTop();
            if (v.empty()) text(m_body, m_mode == ListMode::Rate ? "Tudo avaliado!" : "Nada aqui", BIG, m_size.width / 2, 125, .55f);
            text(m_body, fmt::format("{} de {}", m_page + 1, pages), GOLD, m_size.width / 2, 18, .5f);
            for (int dir : { -1, 1 }) {
                if (m_page + dir < 0 || m_page + dir >= pages) continue;
                auto ar = sprite({ "GJ_arrow_03_001.png", "GJ_arrow_01_001.png" });
                ar->setScale(.5f);
                ar->setFlipX(dir > 0);
                iconButton(m_menu, ar, m_size.width / 2 + 60.f * float(dir), 18, [this, dir] { m_page += dir; this->rebuild(); });
            }
        }
    };

    // ---------------------------------------------------------------- records of every level
    class RecordsPopup : public Pop {
        bool m_almost = false; // closest to 100% first
        void show1(Demon const& d) {
            Ref<RecordsPopup> self = this;
            if (auto p = make<RecordPopup>(d)) { p->onClosed([self] { self->rebuild(); }); p->show(); }
        }
    public:
        bool init() {
            if (!this->start(430.f, 290.f, "Recordes")) return false;
            loadRuns();
            this->fresh();
            return true;
        }
    protected:
        void build() override {
            std::vector<std::pair<Demon const*, int>> v; // newest first
            std::set<int> seen;
            for (size_t i = g_runs.size(); i-- > 0;) {
                auto d = g_list.get(g_runs[i].id);
                if (d && seen.insert(d->id).second) v.push_back({ d, bestOf(d->id) });
            }
            if (m_almost) std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return (a.second >= 100 ? -1 : a.second) > (b.second >= 100 ? -1 : b.second); });
            button(m_menu, "Recentes", m_almost ? GRAY : GREEN, 75, 240, 125, .72f, [this] { m_almost = false; this->rebuild(); });
            button(m_menu, "Quase la", m_almost ? GREEN : GRAY, 178, 240, 125, .72f, [this] { m_almost = true; this->rebuild(); });
            button(m_menu, "Anotar recorde", CYAN, 327, 240, 200, .72f, [this] {
                Ref<RecordsPopup> self = this;
                if (auto p = make<ListPopup>(ListMode::Pick, [self](Demon const& d) { self->show1(d); })) p->show();
            });
            float w = 390, h = 196, rh = 40;
            auto s = this->scroll(20, 22, w, h, rh * float(v.size()));
            float top = s->m_contentLayer->getContentSize().height;
            for (size_t i = 0; i < v.size(); i++) {
                auto n = CCNode::create();
                n->setContentSize({ w, rh });
                n->setPosition({ 0.f, top - rh * float(i + 1) });
                s->m_contentLayer->addChild(n);
                n->addChild(CCLayerColor::create(i % 2 ? ccColor4B { 161, 88, 44, 255 } : ccColor4B { 194, 114, 62, 255 }, w, rh), -1);
                Demon d = *v[i].first;
                int best = v[i].second;
                auto f = face(d.diff, .66f);
                f->setPosition({ 22, rh / 2 });
                n->addChild(f);
                text(n, d.name, BIG, 44, rh / 2 + 8, .42f, 170, 0);
                bar(n, 129, rh / 2 - 10, 170, float(best));
                text(n, fmt::format("{}%", best), GOLD, 246, rh / 2, .6f, 58);
                if (auto p = bestPart(g_runs, d.id); p.to) text(n, fmt::format("{}-{}%", p.from, p.to), CHAT, 302, rh / 2, .62f, 56, .5f, { 255, 225, 120 });
                button(menu(n), "Ver", GREEN, w - 32, rh / 2, 60, .66f, [this, d] { this->show1(d); });
            }
            s->scrollToTop();
            if (v.empty()) text(m_body, "Nenhum recorde ainda.\nEu anoto sozinho quando voce joga um demon,\nou toca em Anotar recorde.", CHAT, m_size.width / 2, 120, .75f, 360);
        }
    };

    // ---------------------------------------------------------------- random level or route
    class LuckPopup : public Pop {
        Filter m_filter;
        int m_force = 1;
        bool m_busy = false;
        CCLabelBMFont* m_label = nullptr;
        static inline std::set<int> s_seen; // not twice in the same session
        static constexpr char const* FORCE[] = { "Moleza", "Facil", "Meu nivel", "Desafio" };
    public:
        bool init() {
            if (!this->start(430.f, 270.f, "Sortear")) return false;
            m_filter = toFilter(ints(load("luck-filter")));
            m_force = std::clamp(int(Mod::get()->getSavedValue<int64_t>("luck-force", 1)), 0, 3);
            this->fresh();
            return true;
        }
    protected:
        void changed() {
            save("luck-filter", fromFilter(m_filter));
            Mod::get()->setSavedValue<int64_t>("luck-force", m_force);
            this->rebuild();
        }
        void build() override {
            float cx = m_size.width / 2;
            box(m_body, cx, 148, 402, 148);
            options(m_body, m_menu, "Nivel", { FORCE[0], FORCE[1], FORCE[2], FORCE[3] }, 202, 118, 404, [this](int i) { return m_force == i; }, [this](int i) { m_force = i; this->changed(); });
            filterRows(m_body, m_menu, m_filter, 166, 36, 404, [this] { this->changed(); });
            m_label = text(m_body, m_busy ? "Procurando..." : fmt::format("Seu nivel: tier {:.1f}", skill()), CHAT, cx, 62, .7f, 390);
            if (m_busy) return;
            button(m_menu, "Um level", PINK, cx - 88, 32, 170, .95f, [this] { this->level(); });
            button(m_menu, "Uma rota", CYAN, cx + 88, 32, 170, .95f, [this] { this->route(); });
        }
        void busy(bool on) { m_busy = on; m_label = nullptr; this->rebuild(); }
        std::function<void(std::string const&)> say() { return [this](std::string const& s) { if (m_label && m_busy) m_label->setString(s.c_str()); }; }

        void level() {
            if (m_busy) return;
            std::mt19937 rng(seed());
            static constexpr float UP[] = { -3.5f, -1.4f, .1f, 1.8f };
            float t = std::max(.8f, skill() + UP[m_force] + std::uniform_real_distribution<float>(-.6f, .6f)(rng));
            t = std::min(t, g_list.all.back().tier - .5f);
            this->busy(true);
            Builder::run(m_mainLayer, { Step { t, t - .7f, t + .7f } }, m_filter, s_seen, this->say(), [this](std::vector<int> ids, bool ok) {
                this->busy(false);
                auto d = ids.empty() ? nullptr : g_list.get(ids[0]);
                if (!d) return toast("Nao achei level pra sortear", NotificationIcon::Error);
                s_seen.insert(d->id);
                if (!ok) toast("O servidor nao respondeu: a duracao pode nao bater", NotificationIcon::Warning);
                Ref<LuckPopup> self = this;
                if (auto p = make<LevelPopup>(*d, "Outro", [self] { if (self->getParent()) self->level(); })) p->show();
            });
        }
        void route() {
            if (m_busy) return;
            int s = freeSlot();
            if (s < 0) return toast("Os 3 slots de rota estao cheios", NotificationIcon::Error);
            std::mt19937 rng(seed());
            static constexpr float UP[] = { 1.f, 2.f, 3.5f, 6.f };
            float from = skill(), top = g_list.all.back().tier;
            float t = std::min(top - .3f, from + UP[m_force] + std::uniform_real_distribution<float>(-.5f, 1.f)(rng));
            Route r;
            r.pace = m_force == 3 ? 2 : m_force == 0 ? 0 : 1;
            r.filter = m_filter;
            // The goal is drawn first, then the way up to it.
            auto c = candidates(g_list, { t, t - .5f, t + .5f }, r.filter, isDone, rng, 12);
            if (c.empty()) return toast("Nao deu pra sortear uma rota", NotificationIcon::Error);
            r.goal.id = c[rng() % std::min<size_t>(4, c.size())];
            this->busy(true);
            Builder::run(m_mainLayer, planRoute(g_list, from, r.goal, r.pace, 0), r.filter, {}, this->say(), [this, s, r](std::vector<int> ids, bool) mutable {
                this->busy(false);
                if (ids.empty() || g_routes[s]) return toast("Nao deu pra sortear uma rota", NotificationIcon::Error);
                orderRoute(g_list, ids);
                r.ids = std::move(ids);
                r.name = goalText(r.goal);
                toast(fmt::format("Rota sorteada: {} ({} levels)", r.name, r.ids.size()), NotificationIcon::Success);
                g_routes[s] = std::move(r);
                saveRoute(s);
                refresh();
                this->close();
            });
        }
    };

    // ---------------------------------------------------------------- new route
    class CreatePopup : public Pop {
        int m_slot = 0, m_pace = 1, m_count = 0;
        bool m_byLevel = false, m_second = false, m_busy = false; // second page: which levels
        Filter m_filter;
        CCLabelBMFont* m_label = nullptr;
        Goal m_goal;
        int m_level = 0;
        TextInput* m_name = nullptr;
        TextInput* m_num = nullptr;
    public:
        bool init(int slot) {
            if (!this->start(420.f, 290.f, "Criar rota")) return false;
            m_slot = slot;
            m_filter = toFilter(ints(load("filter")));
            // Starts pointing at the next difficulty.
            float s = skill();
            m_goal.diff = 4; m_goal.band = 1;
            for (int i = 0; i < DIFFS; i++) if (g_list.tierAt(i, .17f) > s + .5f) { m_goal.diff = i; m_goal.band = 0; break; }
            m_name = TextInput::create(265.f, "se quiser", CHAT);
            m_name->setCommonFilter(CommonFilter::Any);
            m_name->setMaxCharCount(24);
            m_name->setPosition({ 252.f, 240.f });
            m_name->setScale(.9f);
            m_mainLayer->addChild(m_name, 6);
            m_num = TextInput::create(75.f, "auto", CHAT);
            m_num->setCommonFilter(CommonFilter::Uint);
            m_num->setMaxCharCount(3);
            m_num->setPosition({ 218.f, 89.f });
            m_num->setScale(.9f);
            m_num->setCallback([this](std::string const& t) { m_count = std::clamp(toInt(t), 0, MAX_ROUTE); this->rebuild(); });
            m_mainLayer->addChild(m_num, 6);
            this->fresh();
            return true;
        }
    protected:
        Goal goal() const { return m_byLevel ? Goal { m_level, 0, 0 } : m_goal; }

        static void place(TextInput* in, float x, bool on) { in->setVisible(on); in->setPositionX(on ? x : -5000.f); }

        void build() override {
            float cx = m_size.width / 2;
            m_label = nullptr;
            place(m_name, 252, !m_second);
            place(m_num, 218, !m_second);
            if (m_second) return this->levelsPage();
            text(m_body, "Nome", GOLD, 24, 240, .6f, 0, 0);
            text(m_body, "Chegar em", GOLD, 24, 207, .6f, 0, 0);
            button(m_menu, "Dificuldade", m_byLevel ? GRAY : GREEN, 196, 207, 135, .75f, [this] { m_byLevel = false; this->rebuild(); });
            button(m_menu, "Um level", m_byLevel ? GREEN : GRAY, 312, 207, 135, .75f, [this] { m_byLevel = true; this->rebuild(); if (!m_level) this->pickLevel(); });
            box(m_body, cx, 168, 384, 42);
            if (m_byLevel) {
                auto d = m_level ? g_list.get(m_level) : nullptr;
                if (d) {
                    auto f = face(d->diff, .7f);
                    f->setPosition({ 44, 168 });
                    m_body->addChild(f, 2);
                    text(m_body, d->name, BIG, 66, 175, .45f, 220, 0);
                    text(m_body, fmt::format("{}   tier {:.1f}", placeText(*d), d->tier), CHAT, 66, 159, .6f, 220, 0, BANDCOL[band(d->pos)]);
                }
                else text(m_body, "Escolha o level final", BIG, 34, 168, .42f, 240, 0);
                button(m_menu, d ? "Trocar" : "Escolher", CYAN, 348, 168, 100, .75f, [this] { this->pickLevel(); });
            }
            else {
                for (int i = 0; i < DIFFS; i++) {
                    auto f = face(i, m_goal.diff == i ? .82f : .66f);
                    if (m_goal.diff != i) f->setColor({ 100, 100, 100 });
                    iconButton(m_menu, f, 42.f + 33.f * float(i), 168, [this, i] { m_goal.diff = i; this->rebuild(); });
                }
                for (int i = 0; i < 3; i++) button(m_menu, BAND[i], m_goal.band == i ? GREEN : GRAY, 235.f + 61.f * float(i), 168, 82, .68f, [this, i] { m_goal.band = i; this->rebuild(); });
            }
            text(m_body, "Ritmo", GOLD, 24, 127, .6f, 0, 0);
            for (int i = 0; i < 3; i++) button(m_menu, PACE[i], m_count ? GRAY : m_pace == i ? GREEN : GRAY, 148.f + 105.f * float(i), 127, 128, .75f, [this, i] {
                m_pace = i; m_count = 0; m_num->setString(""); this->rebuild();
            });
            text(m_body, "Quantos levels", GOLD, 24, 89, .6f, 0, 0);
            text(m_body, m_count ? "voce escolheu o tamanho" : "vazio = o ritmo decide", CHAT, 258, 89, .58f, 140, 0, { 255, 235, 200 });

            bool ready = goalTier(g_list, this->goal()) > 0;
            text(m_body, this->summary(), CHAT, cx, 60, .68f, 380);
            if (ready) button(m_menu, "Continuar", GREEN, cx, 28, 160, .95f, [this] { m_second = true; this->rebuild(); });
        }
        std::string summary() const {
            float from = skill(), to = goalTier(g_list, this->goal());
            std::string s = "Falta escolher o level";
            if (to > 0) {
                int n = routeSize(from, to, m_pace, m_count);
                float up = (to - from) / float(n);
                s = to <= from ? fmt::format("Voce ja joga nesse nivel. Rota de {} {}", n, n == 1 ? "level" : "levels")
                    : fmt::format("{} {}, do tier {:.1f} ao {:.1f}. Sobe {:.1f} por level{}", n, n == 1 ? "level" : "levels", from, to, up, up > 2.2f ? " (jumps!)" : "");
            }
            return s;
        }
        void levelsPage() {
            float cx = m_size.width / 2;
            text(m_body, "Que tipo de level voce quer na rota?", BIG, cx, 236, .42f, 380);
            box(m_body, cx, 164, 392, 116);
            filterRows(m_body, m_menu, m_filter, 200, 36, 398, [this] { save("filter", fromFilter(m_filter)); this->rebuild(); });
            static constexpr char const* ABOUT[] = { "Mistura equilibrada", "Os mais faceis de cada dificuldade", "Os que a galera mais gostou de jogar", "Os mais baixados" };
            text(m_body, ABOUT[m_filter.style], CHAT, cx, 92, .65f, 380, .5f, { 255, 225, 120 });
            m_label = text(m_body, m_busy ? "Procurando os levels..." : this->summary(), CHAT, cx, 66, .68f, 380);
            if (m_busy) return;
            button(m_menu, "Voltar", GRAY, cx - 84, 32, 140, .95f, [this] { m_second = false; this->rebuild(); });
            button(m_menu, "Criar!", GREEN, cx + 84, 32, 140, .95f, [this] { this->create(); });
        }

        void pickLevel() {
            Ref<CreatePopup> self = this;
            later([self] {
                if (!self->getParent()) return;
                if (auto p = make<ListPopup>(ListMode::Pick, [self](Demon const& d) { self->m_level = d.id; self->rebuild(); })) p->show();
            });
        }

        void create() {
            if (g_routes[m_slot] || m_busy) return;
            Route r;
            r.goal = this->goal(); r.pace = m_pace; r.count = m_count; r.filter = m_filter;
            r.name = trim(std::string(m_name->getString()));
            if (r.name.empty()) r.name = goalText(r.goal);
            m_busy = true; m_label = nullptr;
            this->rebuild();
            Builder::run(m_mainLayer, planRoute(g_list, skill(), r.goal, r.pace, r.count), r.filter, {}, [this](std::string const& t) { if (m_label && m_busy) m_label->setString(t.c_str()); }, [this, r](std::vector<int> ids, bool ok) mutable {
                m_busy = false; m_label = nullptr;
                if (ids.empty() || g_routes[m_slot]) { this->rebuild(); return toast("Nao deu pra montar essa rota", NotificationIcon::Error); }
                orderRoute(g_list, ids);
                r.ids = std::move(ids);
                if (ok) toast(fmt::format("Rota criada: {} levels", r.ids.size()), NotificationIcon::Success);
                else toast("Rota criada, mas o servidor nao respondeu: a duracao pode nao bater", NotificationIcon::Warning);
                g_routes[m_slot] = std::move(r);
                saveRoute(m_slot);
                refresh();
                this->close();
            });
        }
    };
}
