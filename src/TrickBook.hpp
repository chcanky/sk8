#pragma once
#include <Geode/Geode.hpp>
#include <Geode/binding/CCMenuItemSpriteExtra.hpp>
#include <Geode/binding/GJDropDownLayer.hpp>
#include <Geode/binding/GJListLayer.hpp>
#include <string>
#include <vector>
#include "Kit.hpp"
#include "Tricks.hpp"

// The Trick Book, built on the same drop-down page the game uses for Achievements.
class TrickBook : public GJDropDownLayer {
    enum Press { RightStick, SpecialStick, GrindStick, GrindSpecial, YKey, AKey, BKey, LeftStick, PadLeft, PadRight, PadUp, PadDown, Nothing };
    struct Entry { Press press; int dir; std::string name, detail, key, points; };
    static constexpr int PAGES = 5;

    static inline TrickBook* s_open = nullptr;
    CCNode* m_rows = nullptr;
    CCLabelBMFont *m_title = nullptr, *m_how = nullptr;
    int m_index = 0;
    enumKeyCodes m_lastKey = KEY_None;
    unsigned int m_lastFrame = 0;
    bool m_closing = false;

    static std::string keyName(char const* setting) {
        auto binds = Mod::get()->getSettingValue<std::vector<Keybind>>(setting);
        return binds.empty() ? std::string() : std::string(binds[0].toString());
    }

    static std::vector<Entry> entries(int page) {
        std::vector<Entry> list;
        if (page < 2) {
            for (int i = 0; i < 8; i++) {
                auto const& t = TRICKS[i + page * 8];
                std::string key = keyName(TRICKS[i].key);
                if (page == 1) key = keyName("special") + " + " + key;
                list.push_back({page ? SpecialStick : RightStick, i, t.name, "", "Key " + key, std::to_string(t.points)});
            }
        } else if (page == 2) {
            std::string hold = "Key " + keyName("grind");
            list = {
                {GrindStick,   -1, "50-50 Grind", "leave the left stick alone",             hold, "200+"},
                {GrindStick,    0, "Nosegrind",   "left stick up",                          hold, "200+"},
                {GrindStick,    4, "5-0 Grind",   "left stick down",                        hold, "200+"},
                {GrindStick,    3, "Feeble",      "left stick down and to either side",     hold, "200+"},
                {GrindSpecial, -1, "Boardslide",  "hold LT as well",                        hold + " + " + keyName("special"), "200+"},
            };
        } else if (page == 3) {
            list = {
                {PadLeft,  -1, "Lean left",  "hold: you and the board tip left",   "", ""},
                {PadRight, -1, "Lean right", "hold: you and the board tip right",  "", ""},
                {PadUp,    -1, "Head down",  "hold: you flip upside down",         "", ""},
                {PadDown,  -1, "Stomp",      "tap: slam straight to the ground",   "", ""},
            };
        } else {
            list = {
                {YKey,      -1, "Get on / off",   "works mid-jump and keeps your speed", "Key " + keyName("toggle"), ""},
                {AKey,      -1, "Jump",           "high enough to flick a trick or two",      "", ""},
                {LeftStick, -1, "Push and brake", "push your way, pull back to stop",    "Arrows", ""},
                {BKey,      -1, "Manual",         "hold while rolling",                  "Key " + keyName("manual"), ""},
                {LeftStick, -1, "Balance",        "steer against the meter",             "Arrows", ""},
                {Nothing,   -1, "Combos",         "keep going before the meter runs out",     "", ""},
                {Nothing,   -1, "Landing",        "over half a flip still counts",       "", ""},
            };
        }
        return list;
    }

    // the buttons of one entry, around x = 8..66
    void icons(CCNode* row, Entry const& e, float y) {
        auto put = [&](kit::Btn which, float x, float height) {
            auto b = kit::button(which, height);
            b->setPosition({x, y});
            row->addChild(b, 1);
        };
        auto plus = [&] { kit::text(row, "+", "bigFont.fnt", .3f, {36, y}); };
        switch (e.press) {
            case RightStick:   kit::stickArrow(row, kit::Btn::RStick, {40, y}, 12.5f, e.dir); break;
            case SpecialStick: put(kit::Btn::LT, 21, 12.5f); plus(); kit::stickArrow(row, kit::Btn::RStick, {55, y}, 12.5f, e.dir); break;
            case GrindStick:   put(kit::Btn::RT, 21, 12.5f); plus(); kit::stickArrow(row, kit::Btn::LStick, {55, y}, 12.5f, e.dir); break;
            case GrindSpecial: put(kit::Btn::RT, 21, 12.5f); plus(); put(kit::Btn::LT, 55, 12.5f); break;
            case YKey:         put(kit::Btn::Y, 40, 18); break;
            case AKey:         put(kit::Btn::A, 40, 18); break;
            case BKey:         put(kit::Btn::B, 40, 18); break;
            case LeftStick:    put(kit::Btn::LStick, 40, 18); break;
            case PadLeft:      put(kit::Btn::DLeft, 40, 18); break;
            case PadRight:     put(kit::Btn::DRight, 40, 18); break;
            case PadUp:        put(kit::Btn::DUp, 40, 18); break;
            case PadDown:      put(kit::Btn::DDown, 40, 18); break;
            case Nothing:
                if (auto f = kit::frame("GJ_starsIcon_001.png")) {
                    auto star = CCSprite::createWithSpriteFrame(f);
                    star->setScale(14 / std::max(1.f, star->getContentSize().height));
                    star->setPosition({40, y});
                    row->addChild(star, 1);
                }
                break;
        }
    }

    void showPage(int index) {
        m_index = (index + PAGES) % PAGES;
        if (m_rows) m_rows->removeFromParent();
        m_rows = CCNode::create();
        m_listLayer->addChild(m_rows, -1);          // under the list's frame

        auto size = m_listLayer->getContentSize();
        auto list = entries(m_index);
        // the page's frame covers a strip of the list, mostly along the bottom: keep the rows clear of it
        constexpr float UNDER_TOP = 1.5f, UNDER_BOTTOM = 6.5f;
        float h = (size.height - UNDER_TOP - UNDER_BOTTOM) / list.size();
        for (size_t i = 0; i < list.size(); i++) {
            auto const& e = list[i];
            // the first and last backgrounds still run under the frame, so no gap can show
            float above = i == 0 ? UNDER_TOP : 0, below = i + 1 == list.size() ? UNDER_BOTTOM : 0;
            float bottom = size.height - UNDER_TOP - h * (i + 1), y = h / 2 + below;
            auto color = i % 2 ? ccColor4B{194, 114, 62, 255} : ccColor4B{161, 88, 44, 255};
            auto row = CCLayerColor::create(color, size.width, h + above + below);
            row->setPosition({0, bottom - below});
            m_rows->addChild(row);
            auto d = kit::canvas(row);
            if (!below) kit::line(d, {0, 0}, {size.width, 0}, .8f, kit::col(0, 0, 0, .3f));
            icons(row, e, y);

            if (e.detail.empty()) {
                kit::text(row, e.name, "bigFont.fnt", .45f, {78, y}, {0, .5f}, 160);
            } else {
                kit::text(row, e.name, "bigFont.fnt", .42f, {78, y + 6}, {0, .5f}, 160);
                kit::text(row, e.detail, "chatFont.fnt", .5f, {78, y - 7.5f}, {0, .5f}, 190);
            }
            if (!e.key.empty()) {
                float right = e.points.empty() ? size.width - 10 : size.width - 54;
                float keyY = e.points.empty() || e.detail.empty() ? y : y + 6;
                kit::text(row, e.key, "chatFont.fnt", .5f, {right, keyY}, {1, .5f}, 70)->setOpacity(180);
            }
            if (!e.points.empty()) kit::text(row, e.points, "goldFont.fnt", .55f, {size.width - 10, y}, {1, .5f}, 40);
        }

        static constexpr char const* TITLES[PAGES] = {"Flip Tricks", "Special Tricks", "Grinds", "Air Moves", "Basics"};
        static constexpr char const* HOW[PAGES] = {
            "Flick the right stick", "Hold LT, then flick the right stick",
            "Hold RT as you land, left stick picks the grind",
            "D-pad, while you are in the air", "How to get around",
        };
        m_title->setString(fmt::format("{}  {}/{}", TITLES[m_index], m_index + 1, PAGES).c_str());
        m_how->setString(fmt::format("{}      LB / RB: turn page", HOW[m_index]).c_str());
        m_how->setScale(std::min(.55f, (CCDirector::get()->getWinSize().width - 24) / m_how->getContentSize().width));
    }

    void onPrev(CCObject*) { showPage(m_index - 1); }
    void onNext(CCObject*) { showPage(m_index + 1); }

    void press(enumKeyCodes key) {
        // the pause menu and the page can both be told about the same press
        auto frame = CCDirector::get()->getTotalFrames();
        if (key == m_lastKey && frame == m_lastFrame) return;
        m_lastKey = key;
        m_lastFrame = frame;
        if (m_closing) return;
        switch (key) {
            case KEY_Left: case CONTROLLER_LB: case CONTROLLER_Left: case CONTROLLER_LTHUMBSTICK_LEFT:
                showPage(m_index - 1); break;
            case KEY_Right: case CONTROLLER_RB: case CONTROLLER_Right: case CONTROLLER_LTHUMBSTICK_RIGHT:
                showPage(m_index + 1); break;
            case KEY_Escape: case CONTROLLER_B: case CONTROLLER_Y: case CONTROLLER_Back: case CONTROLLER_Start:
                this->exitLayer(nullptr); break;
            default: break;
        }
    }

    static TrickBook* create() {
        auto ret = new TrickBook();
        if (ret->init("Skate Tricks", 220.f, false)) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }

    void customSetup() override {
        if (!m_listLayer || !m_buttonMenu) return;
        m_listLayer->setOpacity(0);             // the rows are the background

        auto size = m_listLayer->getContentSize();
        auto win = CCDirector::get()->getWinSize();
        float reach = std::min(size.width / 2 + 44, win.width / 2 - 20);
        // The page is still above the screen while it is being built, so screen positions are no
        // use yet. Place the arrows by the list itself, which drops in together with them.
        auto inPage = [this](CCNode* n) {
            CCPoint at{0, 0};
            for (; n && n != m_mainLayer && n != this; n = n->getParent()) at = at + n->getPosition();
            return at;
        };
        CCPoint middle = inPage(m_listLayer) + CCPoint{size.width / 2, size.height / 2};
        CCPoint menuAt = inPage(m_buttonMenu);
        for (int side : {-1, 1}) {
            auto spr = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            if (!spr) continue;
            spr->setFlipX(side > 0);
            auto btn = CCMenuItemSpriteExtra::create(spr, this,
                side < 0 ? menu_selector(TrickBook::onPrev) : menu_selector(TrickBook::onNext));
            m_buttonMenu->addChild(btn);
            CCPoint at = middle + CCPoint{side * reach, 0};
            btn->setPosition(at - menuAt);
            // which shoulder button does the same
            auto hint = kit::button(side < 0 ? kit::Btn::LB : kit::Btn::RB, 13);
            hint->setPosition(at - CCPoint{0, 30});
            m_mainLayer->addChild(hint, 5);
        }
        // top right, like the page counter on Achievements; the hint along the bottom
        m_title = kit::text(m_mainLayer, " ", "goldFont.fnt", .5f, {win.width - 8, win.height - 12}, {1, .5f});
        m_how = kit::text(m_mainLayer, " ", "chatFont.fnt", .55f, {win.width / 2, 9});
        showPage(0);
    }

    void exitLayer(CCObject* sender) override {
        if (m_closing) return;
        m_closing = true;
        GJDropDownLayer::exitLayer(sender);
    }
    void layerHidden() override {
        this->retain();
        this->autorelease();                    // stay alive until the end of the frame
        GJDropDownLayer::layerHidden();
        if (this->getParent()) this->removeFromParentAndCleanup(true);
    }
    void keyDown(enumKeyCodes key, double) override { press(key); }
    void keyBackClicked() override { press(KEY_Escape); }

public:
    ~TrickBook() override { if (s_open == this) s_open = nullptr; }

    static bool isOpen() { return s_open && s_open->getParent(); }

    static void open(CCNode* over) {
        if (isOpen()) return;
        auto book = create();
        if (!book) return;
        s_open = book;
        book->m_lastKey = CONTROLLER_Y;         // the press that opened it must not close it
        book->m_lastFrame = CCDirector::get()->getTotalFrames();
        over->addChild(book, 100);
        book->setKeyboardEnabled(true);
        book->showLayer(false);
    }

    // returns true if the book is up and took the key
    static bool take(enumKeyCodes key) {
        if (!isOpen()) return false;
        s_open->press(key);
        return true;
    }
};
