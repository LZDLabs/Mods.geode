#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/TextInput.hpp>

#include <chrono>
#include <random>

#include "gen.hpp"

using namespace geode::prelude;

namespace lf {
    std::string g_last = "extreme demon, cube wave ship spider, 40s, purple";

    class ForgePopup : public geode::Popup {
        EditorUI* m_ui = nullptr;
        TextInput* m_input = nullptr;
        CCLabelBMFont* m_info = nullptr;

        void refresh(std::string const& text) {
            m_info->setString(lzf::describe(lzf::parsePrompt(text, 0)).c_str());
            m_info->limitLabelWidth(340.f, .5f, .1f);
        }

        void addChip(CCMenu* menu, const char* label, const char* prompt) {
            auto spr = ButtonSprite::create(label, "bigFont.fnt", "GJ_button_04.png", .6f);
            spr->setScale(.55f);
            std::string text = prompt;
            auto btn = CCMenuItemExt::createSpriteExtra(spr, [this, text](auto) {
                m_input->setString(text);
                refresh(text);
            });
            menu->addChild(btn);
        }

        bool init(EditorUI* ui) {
            if (!Popup::init(400.f, 260.f)) return false;
            m_ui = ui;
            setTitle("LZ Layout Forge");
            auto size = m_mainLayer->getContentSize();

            m_input = TextInput::createMultiline({ 360.f, 70.f }, "Describe your layout...", "chatFont.fnt");
            m_input->setCommonFilter(CommonFilter::Any);
            m_input->setMaxCharCount(240);
            m_input->setString(g_last);
            m_input->setPosition({ size.width / 2, size.height - 82.f });
            m_input->setCallback([this](std::string const& t) { refresh(t); });
            m_mainLayer->addChild(m_input);

            m_info = CCLabelBMFont::create("", "goldFont.fnt");
            m_info->setPosition({ size.width / 2, size.height - 132.f });
            m_mainLayer->addChild(m_info);
            refresh(g_last);

            auto hint = CCLabelBMFont::create(
                "Difficulty, modes (cube ship ball ufo wave spider swing), length (40s), speed (3x), mini, color",
                "chatFont.fnt");
            hint->limitLabelWidth(370.f, .55f, .1f);
            hint->setOpacity(170);
            hint->setPosition({ size.width / 2, size.height - 150.f });
            m_mainLayer->addChild(hint);

            auto chips = CCMenu::create();
            chips->setContentSize({ 370.f, 30.f });
            chips->setPosition({ size.width / 2, 88.f });
            chips->setLayout(RowLayout::create()->setGap(6.f));
            addChip(chips, "Extreme Wave", "extreme demon mini wave 25s 3x red");
            addChip(chips, "Ship Hell", "extreme demon ship wave 30s cyan");
            addChip(chips, "Cube Demon", "demon cube 30s orange");
            addChip(chips, "Full Mix", "extreme demon cube ship wave spider ball 60s purple");
            m_mainLayer->addChild(chips);
            chips->updateLayout();

            auto menu = CCMenu::create();
            menu->setPosition({ size.width / 2, 38.f });
            auto genBtn = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Generate", "goldFont.fnt", "GJ_button_01.png", .9f),
                [this](auto) { onGenerate(); });
            menu->addChild(genBtn);
            m_mainLayer->addChild(menu);
            return true;
        }

        void onGenerate() {
            std::string text = m_input->getString();
            g_last = text;
            auto seed = uint32_t(std::chrono::steady_clock::now().time_since_epoch().count() ^ std::random_device{}());
            auto params = lzf::parsePrompt(text, seed);
            auto res = lzf::generate(params);
            if (res.objs.empty()) {
                Notification::create("Nothing generated", NotificationIcon::Error)->show();
                return;
            }
            auto lel = m_ui->m_editorLayer;
            double last = lel ? lel->getLastObjectX() : 0.0;
            double off = last > 60 ? std::ceil((last + 300) / 30.0) * 30.0 : 0.0;
            auto str = lzf::toLevelString(res.objs, off);
            m_ui->pasteObjects(str, true, false);
            m_ui->deselectAll();
            m_ui->updateButtons();
            Notification::create(fmt::format("Forged {} objects ({})", res.objs.size(), lzf::describe(params)),
                NotificationIcon::Success)->show();
            onClose(nullptr);
        }

    public:
        static ForgePopup* create(EditorUI* ui) {
            auto p = new ForgePopup();
            if (p->init(ui)) { p->autorelease(); return p; }
            delete p;
            return nullptr;
        }
    };
}

class $modify(LFEditorUI, EditorUI) {
    bool init(LevelEditorLayer* lel) {
        if (!EditorUI::init(lel)) return false;

        auto icon = CCSprite::createWithSpriteFrameName("GJ_hammerIcon_001.png");
        if (!icon) icon = CCSprite::createWithSpriteFrameName("GJ_starsIcon_001.png");
        auto spr = CircleButtonSprite::create(icon, CircleBaseColor::Pink, CircleBaseSize::Small);
        spr->setScale(.8f);
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [this](auto) {
            if (auto p = lf::ForgePopup::create(this)) p->show();
        });
        btn->setID("lz-forge-button"_spr);

        auto menu = CCMenu::create();
        menu->setID("lz-forge-menu"_spr);
        menu->addChild(btn);
        auto win = CCDirector::get()->getWinSize();
        CCPoint pos = { 120.f, win.height - 24.f };
        if (m_trashBtn && m_trashBtn->getParent()) {
            auto world = m_trashBtn->getParent()->convertToWorldSpace(m_trashBtn->getPosition());
            pos = convertToNodeSpace(world) + CCPoint { 42.f, 0.f };
        }
        menu->setPosition(pos);
        addChild(menu, 10);
        return true;
    }
};
