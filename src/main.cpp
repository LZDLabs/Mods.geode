#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <algorithm>
#include <set>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <asp/fs/std.hpp>

using namespace geode::prelude;
namespace fs = std::filesystem;

namespace ls {
    bool g_capture = false;
    std::vector<std::string> g_paths;

    std::string pathStr(fs::path const& p) {
        auto u = p.u8string();
        return std::string(reinterpret_cast<char const*>(u.data()), u.size());
    }

    std::string safeName(std::string const& n) {
        std::string o;
        for (unsigned char c : n) {
            if (std::isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '(' || c == ')') o += char(c);
            else o += '_';
        }
        while (!o.empty() && o.back() == ' ') o.pop_back();
        if (o.empty()) o = "level";
        return o;
    }

    std::vector<fs::path> downloadDirs() {
        std::vector<fs::path> v;
#if defined(GEODE_IS_ANDROID)
        v.push_back("/storage/emulated/0/Download");
        v.push_back("/sdcard/Download");
#elif defined(GEODE_IS_WINDOWS)
        if (auto p = _wgetenv(L"USERPROFILE")) v.push_back(fs::path(p) / L"Downloads");
#endif
        if (auto sd = Mod::get()->getSaveDir().toStdPath()) v.push_back(sd.unwrap() / "exports");
        return v;
    }

    std::optional<fs::path> saveCopy(fs::path const& src, std::string const& base, std::string& err) {
        for (auto const& dir : downloadDirs()) {
            std::error_code ec;
            fs::create_directories(dir, ec);
            fs::path dst = dir / fs::path(base + ".gdlvl");
            for (int i = 2; fs::exists(dst, ec) && i < 200; i++)
                dst = dir / fs::path(fmt::format("{} ({}).gdlvl", base, i));
            ec.clear();
            if (fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec) && !ec) return dst;
            {
                std::ifstream in(src, std::ios::binary);
                std::ofstream out(dst, std::ios::binary | std::ios::trunc);
                if (in && out) {
                    out << in.rdbuf();
                    out.close();
                    std::error_code ec2;
                    if (out && fs::file_size(dst, ec2) > 0 && !ec2) return dst;
                }
            }
            err = ec ? ec.message() : "could not write the file";
            log::warn("Level Saver: writing to {} failed: {}", pathStr(dir), err);
        }
        return std::nullopt;
    }

    // Fallback when the game writes the export file without handing it to the share sheet:
    // look for a .gdlvl that was just created in the game's own folders.
    std::vector<fs::path> findRecent(fs::file_time_type since) {
        std::vector<fs::path> roots;
        fs::path w = fs::path(std::string(CCFileUtils::sharedFileUtils()->getWritablePath()));
        if (w.filename().empty()) w = w.parent_path();
        roots.push_back(w);
        roots.push_back(w.parent_path() / "cache");
        std::error_code ec;
        auto tmp = fs::temp_directory_path(ec);
        if (!ec) roots.push_back(tmp);

        std::vector<fs::path> found;
        for (auto const& root : roots) {
            std::error_code e;
            if (!fs::is_directory(root, e)) continue;
            fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, e), end;
            for (; !e && it != end; it.increment(e)) {
                if (it.depth() > 2) { it.disable_recursion_pending(); continue; }
                std::error_code fe;
                if (!it->is_regular_file(fe)) continue;
                if (it->path().extension() != ".gdlvl") continue;
                if (fs::last_write_time(it->path(), fe) < since) continue;
                found.push_back(it->path());
            }
        }
        return found;
    }

    void alert(char const* title, std::string const& text) {
        FLAlertLayer::create(title, text, "OK")->show();
    }

    void doSave(Ref<GJGameLevel> level) {
        if (std::string(level->m_levelString).empty()) {
            alert("Not loaded", "This level hasn't finished downloading yet. Wait for it to load and try again.");
            return;
        }
        auto since = fs::file_time_type::clock::now() - std::chrono::seconds(3);
        g_paths.clear();
        g_capture = true;
        auto arr = CCArray::create();
        arr->addObject(level);
        int r = LocalLevelManager::sharedState()->exportLevelsToFile(arr);
        g_capture = false;
        log::info("Level Saver: exportLevelsToFile returned {}, captured {} path(s)", r, g_paths.size());

        std::vector<fs::path> files;
        for (auto const& p : g_paths) files.push_back(fs::path(p));
        if (files.empty()) files = findRecent(since);
        if (files.empty()) {
#ifdef GEODE_IS_ANDROID
            alert("Error", fmt::format("The game didn't create the .gdlvl file (code {}).", r));
#endif
            // on PC the game opens its own save window instead
            return;
        }

        std::string err;
        auto out = saveCopy(files.front(), safeName(std::string(level->m_levelName)), err);
        if (out) alert("Saved", fmt::format("<cg>{}</c> was saved to:\n<cy>{}</c>",
            std::string(level->m_levelName), pathStr(*out)));
        else alert("Error", fmt::format("Couldn't save the file: {}", err));
    }

    void askSave(GJGameLevel* level) {
        Ref<GJGameLevel> ref = level;
        createQuickPopup("Save Level",
            fmt::format("Save <cy>{}</c> to your <cg>Downloads</c> folder as a <cl>.gdlvl</c> file?",
                std::string(level->m_levelName)),
            "Cancel", "Save",
            [ref](FLAlertLayer*, bool yes) {
                if (!yes) return;
                Loader::get()->queueInMainThread([ref] { doSave(ref); });
            });
    }

    CCNode* saveIcon() {
        auto box = CCNode::create();
        box->setContentSize({ 30.f, 30.f });
        box->setAnchorPoint({ .5f, .5f });
        auto dn = CCDrawNode::create();
        ccColor4F white = { 1.f, 1.f, 1.f, 1.f };
        auto poly = [&](std::vector<CCPoint> pts) {
            dn->drawPolygon(pts.data(), (unsigned)pts.size(), white, 0.f, white);
        };
        poly({ { 12.5f, 13.f }, { 17.5f, 13.f }, { 17.5f, 28.f }, { 12.5f, 28.f } });
        poly({ { 6.f, 15.f }, { 24.f, 15.f }, { 15.f, 5.f } });
        poly({ { 3.f, 0.f }, { 27.f, 0.f }, { 27.f, 3.5f }, { 3.f, 3.5f } });
        poly({ { 3.f, 0.f }, { 6.5f, 0.f }, { 6.5f, 9.f }, { 3.f, 9.f } });
        poly({ { 23.5f, 0.f }, { 27.f, 0.f }, { 27.f, 9.f }, { 23.5f, 9.f } });
        box->addChild(dn);
        return box;
    }

    CCMenuItemSpriteExtra* makeButton(GJGameLevel* level) {
        auto spr = CircleButtonSprite::create(saveIcon(), CircleBaseColor::Green, CircleBaseSize::Small);
        Ref<GJGameLevel> ref = level;
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [ref](CCMenuItemSpriteExtra*) { askSave(ref); });
        btn->setID("save-gdlvl-button"_spr);
        return btn;
    }

    // Put the button in the layer's side menu when it has one, otherwise in our own menu.
    void addButton(CCLayer* layer, GJGameLevel* level, char const* menuID) {
        auto btn = makeButton(level);
        if (auto menu = typeinfo_cast<CCMenu*>(layer->getChildByID(menuID)); menu && menu->getLayout()) {
            menu->addChild(btn);
            menu->updateLayout();
            return;
        }
        auto win = CCDirector::sharedDirector()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("save-gdlvl-menu"_spr);
        menu->setPosition({ 28.f, 28.f });
        menu->addChild(btn);
        btn->setPosition({ 0.f, 0.f });
        layer->addChild(menu, 10);
        (void)win;
    }
}

class $modify(LSLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        ls::addButton(this, level, "left-side-menu");
        return true;
    }
};

class $modify(LSEditLevelLayer, EditLevelLayer) {
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;
        ls::addButton(this, level, "level-actions-menu");
        return true;
    }
};

#ifdef GEODE_IS_ANDROID
// The game's own export hands the file to Android's share sheet, which opens another app
// (and on some phones closes GD). While we're saving, keep the file and skip the share sheet.
static void LS_shareFiles(std::vector<std::string> const& paths, PlatformFileDelegate* d) {
    if (!ls::g_capture) return PlatformToolbox::shareFiles(paths, d);
    ls::g_paths = paths;
}

$execute {
    auto r = Mod::get()->hook(
        reinterpret_cast<void*>(&PlatformToolbox::shareFiles), &LS_shareFiles, "PlatformToolbox::shareFiles");
    if (!r) log::error("Level Saver: couldn't hook shareFiles: {}", r.unwrapErr());
}
#endif

// ============================================================== import
namespace ls {
    std::vector<std::pair<fs::path, std::string>> importDirs() {
        std::vector<std::pair<fs::path, std::string>> v;
#if defined(GEODE_IS_ANDROID)
        v.push_back({ "/storage/emulated/0/Download", "Download" });
#elif defined(GEODE_IS_WINDOWS)
        if (auto p = _wgetenv(L"USERPROFILE")) v.push_back({ fs::path(p) / L"Downloads", "Downloads" });
#endif
        if (auto p = Mod::get()->getConfigDir().toStdPath()) v.push_back({ p.unwrap(), "mod folder" });
        if (auto p = Mod::get()->getSaveDir().toStdPath()) v.push_back({ p.unwrap() / "exports", "exports" });
        return v;
    }

    struct Found { fs::path path; std::string name, where; uintmax_t size = 0; fs::file_time_type time; };

    std::vector<Found> findLevels() {
        std::vector<Found> out;
        std::set<std::string> seen;
        for (auto const& [dir, where] : importDirs()) {
            std::error_code ec;
            fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
            for (; !ec && it != end; it.increment(ec)) {
                std::error_code fe;
                if (!it->is_regular_file(fe)) continue;
                auto ext = pathStr(it->path().extension());
                for (auto& c : ext) c = char(std::tolower((unsigned char)c));
                if (ext != ".gdlvl") continue;
                if (!seen.insert(pathStr(it->path())).second) continue;
                Found f;
                f.path = it->path();
                f.name = pathStr(it->path().stem());
                f.where = where;
                f.size = it->file_size(fe);
                f.time = it->last_write_time(fe);
                out.push_back(std::move(f));
            }
        }
        std::sort(out.begin(), out.end(), [](Found const& a, Found const& b) { return a.time > b.time; });
        return out;
    }

    // Hands the files to the game's own importer, exactly like picking them in the file manager would.
    void importFiles(std::vector<fs::path> const& files, Ref<LevelBrowserLayer> browser) {
        std::vector<std::string> paths;
        for (auto const& f : files) paths.push_back(pathStr(f));
        if (paths.empty()) return;
        LocalLevelManager::sharedState()->filesPicked(paths);
        Notification::create(paths.size() == 1 ? "Importing level..." : fmt::format("Importing {} levels...", paths.size()),
            NotificationIcon::Success)->show();
        if (browser) {
            browser->runAction(CCSequence::create(CCDelayTime::create(1.f), CallFuncExt::create([browser] {
                if (browser->getParent()) browser->loadPage(browser->m_searchObject);
            }), nullptr));
        }
    }

    class ImportPopup : public geode::Popup {
        Ref<LevelBrowserLayer> m_browser;
        std::vector<Found> m_files;

        static std::string sizeText(uintmax_t b) {
            if (b < 1024 * 1024) return fmt::format("{:.1f} KB", b / 1024.0);
            return fmt::format("{:.1f} MB", b / (1024.0 * 1024.0));
        }

        bool init(LevelBrowserLayer* browser) {
            if (!Popup::init(380.f, 262.f)) return false;
            m_browser = browser;
            setTitle("Import Levels");
            auto size = m_mainLayer->getContentSize();
            CCSize listSize = { 340.f, 150.f };
            CCPoint listPos = { size.width / 2 - listSize.width / 2, 68.f };

            auto frame = CCScale9Sprite::create("square02_001.png", { 0, 0, 80, 80 });
            frame->setOpacity(90);
            frame->setContentSize(listSize);
            frame->setAnchorPoint({ 0.f, 0.f });
            frame->setPosition(listPos);
            m_mainLayer->addChild(frame);

            m_files = findLevels();
            auto list = ScrollLayer::create(listSize);
            list->ignoreAnchorPointForPosition(false);
            list->setAnchorPoint({ 0.f, 0.f });
            list->setPosition(listPos);
            m_mainLayer->addChild(list);

            float rowH = 36.f;
            float h = std::max(listSize.height, rowH * float(m_files.size()));
            list->m_contentLayer->setContentSize({ listSize.width, h });
            for (size_t i = 0; i < m_files.size(); i++) {
                auto const& f = m_files[i];
                float y = h - rowH * (float(i) + .5f);
                auto name = CCLabelBMFont::create(f.name.c_str(), "bigFont.fnt");
                name->setAnchorPoint({ 0.f, .5f });
                name->setPosition({ 10.f, y + 6.f });
                name->limitLabelWidth(230.f, .45f, .1f);
                list->m_contentLayer->addChild(name);
                auto sub = CCLabelBMFont::create(fmt::format("{}  -  {}", sizeText(f.size), f.where).c_str(), "chatFont.fnt");
                sub->setAnchorPoint({ 0.f, .5f });
                sub->setPosition({ 10.f, y - 9.f });
                sub->setScale(.55f);
                sub->setColor({ 190, 190, 190 });
                list->m_contentLayer->addChild(sub);

                auto menu = CCMenu::create();
                menu->setPosition({ listSize.width - 42.f, y });
                auto spr = ButtonSprite::create("Import", "goldFont.fnt", "GJ_button_01.png", .7f);
                spr->setScale(.75f);
                fs::path p = f.path;
                Ref<ImportPopup> self = this;
                auto btn = CCMenuItemExt::createSpriteExtra(spr, [self, p](CCMenuItemSpriteExtra*) {
                    importFiles({ p }, self->m_browser);
                    self->onClose(nullptr);
                });
                menu->addChild(btn);
                list->m_contentLayer->addChild(menu);
            }
            list->moveToTop();

            if (m_files.empty()) {
                auto empty = CCLabelBMFont::create("No .gdlvl files found", "bigFont.fnt");
                empty->setScale(.5f);
                empty->setPosition({ size.width / 2, listPos.y + listSize.height / 2 });
                empty->setOpacity(150);
                m_mainLayer->addChild(empty);
            }

            std::string cfg;
            if (auto p = Mod::get()->getConfigDir().toStdPath()) cfg = pathStr(p.unwrap());
            auto hint = CCLabelBMFont::create("Put .gdlvl files in your Downloads folder or in:", "chatFont.fnt");
            hint->setScale(.6f);
            hint->setPosition({ size.width / 2, 56.f });
            m_mainLayer->addChild(hint);
            auto where = CCLabelBMFont::create(cfg.c_str(), "chatFont.fnt");
            where->limitLabelWidth(size.width - 30.f, .5f, .2f);
            where->setColor({ 120, 220, 255 });
            where->setPosition({ size.width / 2, 43.f });
            m_mainLayer->addChild(where);

            if (m_files.size() > 1) {
                auto allSpr = ButtonSprite::create("Import All", "goldFont.fnt", "GJ_button_02.png", .7f);
                allSpr->setScale(.8f);
                Ref<ImportPopup> self = this;
                auto all = CCMenuItemExt::createSpriteExtra(allSpr, [self](CCMenuItemSpriteExtra*) {
                    std::vector<fs::path> v;
                    for (auto const& f : self->m_files) v.push_back(f.path);
                    importFiles(v, self->m_browser);
                    self->onClose(nullptr);
                });
                all->setPosition({ size.width / 2, 20.f });
                m_buttonMenu->addChild(all);
            }
            return true;
        }

    public:
        static ImportPopup* create(LevelBrowserLayer* browser) {
            auto p = new ImportPopup();
            if (p->init(browser)) { p->autorelease(); return p; }
            delete p;
            return nullptr;
        }
    };
}

class $modify(LSLevelBrowserLayer, LevelBrowserLayer) {
    bool init(GJSearchObject* object) {
        if (!LevelBrowserLayer::init(object)) return false;
        if (object && object->m_searchType == SearchType::MyLevels) {
            auto win = CCDirector::sharedDirector()->getWinSize();
            auto spr = CircleButtonSprite::create(ls::saveIcon(), CircleBaseColor::Blue, CircleBaseSize::Small);
            Ref<LevelBrowserLayer> self = this;
            auto btn = CCMenuItemExt::createSpriteExtra(spr, [self](CCMenuItemSpriteExtra*) {
                if (auto p = ls::ImportPopup::create(self)) p->show();
            });
            btn->setID("import-gdlvl-button"_spr);
            auto label = CCLabelBMFont::create("Import", "bigFont.fnt");
            label->setScale(.3f);
            label->setPosition({ spr->getContentSize().width / 2, -6.f });
            spr->addChild(label);
            auto menu = CCMenu::create();
            menu->setID("import-gdlvl-menu"_spr);
            menu->setPosition({ 26.f, win.height - 72.f });
            menu->addChild(btn);
            btn->setPosition({ 0.f, 0.f });
            this->addChild(menu, 10);
        }
        return true;
    }
};
