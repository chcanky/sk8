#pragma once
#include <Geode/Geode.hpp>
#include <algorithm>
#include <string>
#include <vector>
#include "StickView.hpp"
using namespace geode::prelude;

// Score, trick names and balance meter, using the game's own fonts and slider art.
class SkateHUD : public CCNode {
    static constexpr float LEFT = 12;       // trick names stack up from the bottom left corner
    static constexpr float METER_Y = 15;    // the balance meter hugs the bottom edge, out of the way
    static constexpr float METER_WIDTH = 150;
    CCLabelBMFont *m_score, *m_best, *m_tricks, *m_points, *m_grade, *m_info, *m_fly;
    CCNode* m_hint = nullptr;               // the controls, shown for a moment when you get on
    CCSprite *m_groove = nullptr, *m_thumb = nullptr;
    CCSprite *m_meter = nullptr, *m_fill = nullptr;     // the line running out
    // one holder for each part of the screen, so the HUD size setting scales towards it
    CCNode *m_topLeft = nullptr, *m_bottomLeft = nullptr, *m_bottom = nullptr;
    float m_multiplier = 1;
    StickView* m_sticks = nullptr;
    size_t m_count = 0;
    float m_shown = 0, m_counted = 0, m_bailed = 0, m_gradeTime = 0, m_infoTime = 0, m_hintTime = 0;

    CCNode* holder(CCPoint pos) {
        auto node = CCNode::create();
        node->setPosition(pos);
        this->addChild(node);
        return node;
    }
    static float hudScale() { return static_cast<float>(Mod::get()->getSettingValue<double>("hud-size")); }
    static bool shown(char const* key) { return Mod::get()->getSettingValue<bool>(key); }
    CCLabelBMFont* label(CCNode* parent, const char* font, float scale, CCPoint pos, CCPoint anchor = {.5f, .5f}) {
        auto l = CCLabelBMFont::create(" ", font);
        l->setScale(scale);
        l->setPosition(pos);
        l->setAnchorPoint(anchor);
        parent->addChild(l);
        return l;
    }
    // the controls in a row along the bottom, with the game's button pictures
    void buildHint() {
        struct Part { kit::Btn button; char const* text; };
        static constexpr Part PARTS[] = {
            {kit::Btn::RStick, "Tricks"}, {kit::Btn::RT, "Grind"}, {kit::Btn::B, "Manual"},
            {kit::Btn::Y, "Get off"}, {kit::Btn::Start, "Trick Book"},
        };
        m_hint = CCNode::create();
        m_bottom->addChild(m_hint);
        float x = 0;
        for (auto const& part : PARTS) {
            auto icon = kit::button(part.button, 13);
            float width = icon->getContentSize().width * icon->getScaleX();
            icon->setPosition({x + width / 2, 0});
            m_hint->addChild(icon);
            x += width + 3;
            auto name = kit::text(m_hint, part.text, "bigFont.fnt", .28f, {x, .5f}, {0, .5f});
            x += name->getContentSize().width * name->getScale() + 11;
        }
        m_hint->setPosition({-(x - 11) / 2, 11});
    }
    // the game's own level progress bar, small, under the line's points
    void buildMeter() {
        m_meter = CCSprite::create("GJ_progressBar_001.png");
        m_fill = CCSprite::create("GJ_progressBar_001.png");
        if (!m_meter || !m_fill) { m_meter = m_fill = nullptr; return; }
        auto size = m_meter->getContentSize();
        m_meter->setColor({0, 0, 0});
        m_meter->setOpacity(125);
        m_meter->setAnchorPoint({0, .5f});
        m_meter->setScaleX(METER_WIDTH / size.width);
        m_meter->setScaleY(7 / size.height);
        m_meter->setPosition({LEFT, 6});
        m_meter->setVisible(false);
        m_fill->setAnchorPoint({0, .5f});
        m_fill->setScaleX(.992f);
        m_fill->setScaleY(.8f);
        m_fill->setPosition({1.36f, size.height / 2});
        m_meter->addChild(m_fill);
        m_bottomLeft->addChild(m_meter);
    }
    // text no wider than maxWidth, popping in the way the game's own popups do
    static void say(CCLabelBMFont* l, std::string const& text, float scale, float maxWidth = 300) {
        l->setString(text.c_str());
        float width = l->getContentSize().width;
        if (width * scale > maxWidth) scale = maxWidth / width;
        l->stopAllActions();
        l->setScale(scale * 1.4f);
        l->runAction(CCEaseElasticOut::create(CCScaleTo::create(.5f, scale), .6f));
    }
public:
    static SkateHUD* create() {
        auto ret = new SkateHUD();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret; return nullptr;
    }
    bool init() override {
        if (!CCNode::init()) return false;
        auto win = CCDirector::get()->getWinSize();
        float mid = win.width / 2;
        m_topLeft = holder({0, win.height});
        m_bottomLeft = holder({0, 0});
        m_bottom = holder({mid, 0});
        m_score  = label(m_topLeft, "goldFont.fnt", .75f, {12, -16}, {0, .5f});
        m_best   = label(m_topLeft, "bigFont.fnt", .3f, {13, -33}, {0, .5f});
        m_points = label(m_bottomLeft, "goldFont.fnt", .65f, {LEFT, 20}, {0, .5f});
        m_tricks = label(m_bottomLeft, "bigFont.fnt", .45f, {LEFT, 37}, {0, .5f});     // clear of the meter's height
        m_grade  = label(m_bottomLeft, "bigFont.fnt", .5f, {LEFT, 56}, {0, .5f});
        m_info   = label(m_bottomLeft, "bigFont.fnt", .32f, {LEFT, 73}, {0, .5f});
        m_fly    = label(this, "goldFont.fnt", .9f, {LEFT, 20}, {0, .5f});     // crosses from one corner to another
        buildMeter();
        buildHint();
        m_fly->setVisible(false);
        m_groove = CCSprite::create("slidergroove.png");
        m_thumb = CCSprite::create("sliderthumb.png");
        for (auto s : {m_groove, m_thumb}) {
            if (!s) continue;
            s->setScale(.8f);
            s->setPosition({0, METER_Y});
            s->setVisible(false);
            m_bottom->addChild(s);
        }
        m_sticks = StickView::create();
        m_sticks->setID("stick-view"_spr);
        this->addChild(m_sticks);
        resize();
        return true;
    }
    // follows the HUD size setting, which can change from the pause menu
    void resize() {
        float s = hudScale();
        for (auto node : {m_topLeft, m_bottomLeft, m_bottom}) node->setScale(s);
        m_sticks->setScale(s);
        m_sticks->setPosition({CCDirector::get()->getWinSize().width - 46 * s, 52 * s});
    }
    StickView* sticks() { return m_sticks; }
    void activated() { m_hintTime = 6; }
    void info(std::string const& text) {
        if (m_infoTime <= 0) say(m_info, text, .32f);
        else m_info->setString(text.c_str());
        m_infoTime = 1.4f;
    }
    void grade(const char* text, ccColor3B color) {
        say(m_grade, text, .5f);
        m_grade->setColor(color);
        m_gradeTime = 1.3f;
    }
    void bail() {
        m_bailed = 1.3f;
        m_gradeTime = m_infoTime = 0;
        say(m_tricks, "Bail!", .7f);
        m_tricks->setColor({255, 75, 60});
    }
    // the line's points fly up into the score
    void banked(int total) {
        if (!shown("show-tricks")) return;
        auto win = CCDirector::get()->getWinSize();
        float s = hudScale();
        m_fly->setString(fmt::format("+{}", total).c_str());
        m_fly->stopAllActions();
        m_fly->setVisible(true);
        m_fly->setPosition({LEFT * s, 20 * s});
        m_fly->setScale(1.3f * s);
        m_fly->runAction(CCSequence::create(
            CCEaseElasticOut::create(CCScaleTo::create(.35f, .9f * s), .6f),
            CCDelayTime::create(.1f),
            CCEaseSineIn::create(CCMoveTo::create(.35f, {LEFT * s, win.height - 16 * s})),
            CCHide::create(), nullptr));
    }

    void refresh(float dt, bool active, int score, int best, std::vector<std::string> const& combo,
                 int points, bool balancing, float balance, float left = 0, float multiplier = 1) {
        if (active) m_shown = 1.5f; else m_shown -= dt;
        this->setVisible(m_shown > 0 && !Mod::get()->getSettingValue<bool>("hide-ui"));
        m_sticks->setVisible(active && Mod::get()->getSettingValue<bool>("show-stick"));
        m_bailed -= dt; m_gradeTime -= dt; m_infoTime -= dt; m_hintTime -= dt;

        // the score counts up instead of jumping
        if (score < m_counted) m_counted = static_cast<float>(score);
        m_counted += (score - m_counted) * std::min(1.f, 6 * dt);
        if (score - m_counted < 1) m_counted = static_cast<float>(score);
        resize();
        bool scores = shown("show-score"), names = shown("show-tricks");
        m_score->setVisible(scores);
        m_best->setVisible(scores);
        m_score->setString(fmt::format("{}", static_cast<int>(m_counted)).c_str());
        m_best->setString(fmt::format("Best: {}", best).c_str());

        bool line = !combo.empty();
        if (combo.size() != m_count) {
            if (combo.size() > m_count) {
                std::string text = combo.size() > 3 ? "... + " : "";
                for (size_t i = combo.size() > 3 ? combo.size() - 3 : 0; i < combo.size(); i++)
                    text += combo[i] + (i + 1 < combo.size() ? " + " : "");
                say(m_tricks, text, .45f);
                m_tricks->setColor({255, 255, 255});
                m_bailed = 0;
            }
            m_count = combo.size();
        }
        m_tricks->setVisible(names && (line || m_bailed > 0));
        m_points->setVisible(names && line);
        if (line) {
            auto text = fmt::format("{} x {}", points, multiplier);
            if (multiplier > m_multiplier) say(m_points, text, .65f);     // the multiplier went up
            else m_points->setString(text.c_str());
        }
        m_multiplier = line ? multiplier : 1;
        if (m_meter) {
            m_meter->setVisible(line && shown("show-meter"));
            float part = std::clamp(left, 0.f, 1.f);
            auto size = m_meter->getContentSize();
            m_fill->setTextureRect({0, 0, size.width * part, size.height});
            m_fill->setColor(part > .5f ? ccColor3B{125, 255, 0} : part > .25f ? ccColor3B{255, 200, 0} : ccColor3B{255, 75, 60});
        }
        m_grade->setVisible(names && m_gradeTime > 0);
        m_info->setVisible(names && m_infoTime > 0);

        if (m_groove && m_thumb) {
            m_groove->setVisible(balancing);
            m_thumb->setVisible(balancing);
            if (balancing) {
                float b = std::clamp(balance, -1.f, 1.f);
                float reach = m_groove->getContentSize().width * .8f / 2 - 8;
                m_thumb->setPosition({b * reach, METER_Y});
                m_thumb->setColor(std::abs(b) > .65f ? ccColor3B{255, 80, 60} : ccColor3B{255, 255, 255});
            }
        }
        // the controls share the bottom edge, so they make way once there is something to show
        m_hint->setVisible(shown("show-hint") && active && m_hintTime > 0 && !balancing && !line && m_bailed <= 0);
    }
};
