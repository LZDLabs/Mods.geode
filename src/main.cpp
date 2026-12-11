#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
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
