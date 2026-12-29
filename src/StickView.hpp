#pragma once
#include <algorithm>
#include <vector>
#include "Kit.hpp"
#include "Tricks.hpp"

// The right stick readout, like the Skate games: where the stick is now, the path it
// just took, and the trick that path gave you.
class StickView : public CCNode {
    static constexpr float R = 24;          // radius of the circle
    static constexpr float HALF = 34;       // the picture reaches this far from the middle
    struct Sample { CCPoint p; float age; };

    kit::Paint m_paint;
    CCSprite* m_picture = nullptr;          // circle, trail and flick
    CCNode *m_knob = nullptr, *m_trigger = nullptr;
    CCLabelBMFont* m_name = nullptr;
    std::vector<Sample> m_trail;            // the last moments of the stick, fading
    std::vector<CCPoint> m_gesture;         // since the stick last left the middle
    std::vector<CCPoint> m_flick;           // the movement that made the last trick
    CCPoint m_stick{0, 0};
    float m_hold = 0;                       // how long the last trick stays on screen
    int m_dir = -1;
    bool m_moving = false, m_special = false, m_usedSpecial = false, m_busy = true;

    static CCPoint at(CCPoint v) { return {v.x * (R - 4), v.y * (R - 4)}; }

    void paint() {
        bool flicked = m_hold > 0;
        float a = std::clamp(m_hold / .4f, 0.f, 1.f);
        CCPoint o{0, 0};

        m_paint.begin(HALF, std::clamp(kit::pixelsPerUnit(), 2.f, 4.f));
        m_paint.disc(o, R, kit::col(0, 0, 0, .28f));
        m_paint.ring(o, R, 3.4f, kit::col(0, 0, 0));
        m_paint.ring(o, R, 1.6f, kit::col(255, 255, 255));
        for (int i = 0; i < 8; i++) {
            bool lit = flicked && i == m_dir;
            CCPoint way = kit::dir(i);
            CCPoint notch{way.x * (R - 4), way.y * (R - 4)};
            if (lit) m_paint.disc(notch, 3.2f, kit::col(0, 0, 0, a));
            m_paint.disc(notch, lit ? 2.2f : 1.1f, lit ? kit::col(255, 215, 50, a) : kit::col(255, 255, 255, .45f));
        }

        std::vector<kit::Paint::Seg> trail;
        for (size_t i = 1; i < m_trail.size(); i++) {
            float fresh = std::clamp(1 - m_trail[i].age / .3f, 0.f, 1.f);
            trail.push_back({at(m_trail[i - 1].p), at(m_trail[i].p), 1 + 3.5f * fresh, .85f * fresh});
        }
        m_paint.stroke(trail, kit::col(110, 225, 255));

        if (flicked && m_flick.size() > 1) {
            auto path = [&](float width, ccColor4F color) {
                std::vector<kit::Paint::Seg> segs;
                for (size_t i = 1; i < m_flick.size(); i++) segs.push_back({at(m_flick[i - 1]), at(m_flick[i]), width, a});
                CCPoint tip = at(m_flick.back()), way = kit::dir(m_dir);
                for (float turn : {2.45f, -2.45f}) {       // arrow head
                    float c = std::cos(turn), s = std::sin(turn);
                    CCPoint barb{tip.x + (way.x * c - way.y * s) * 7, tip.y + (way.x * s + way.y * c) * 7};
                    segs.push_back({tip, barb, width, a});
                }
                m_paint.stroke(segs, color);
            };
            path(5.2f, kit::col(0, 0, 0, .85f));
            path(2.6f, kit::col(255, 210, 45));
        }
        m_paint.show(m_picture);
    }

    void redraw() {
        bool flicked = m_hold > 0;
        // the picture only changes while something is moving or fading
        bool busy = flicked || !m_trail.empty();
        if (busy || m_busy) paint();
        m_busy = busy;

        m_knob->setPosition(at(m_stick));
        m_trigger->setVisible(m_special || (flicked && m_usedSpecial));
        m_name->setVisible(flicked);
        if (flicked) m_name->setOpacity(static_cast<GLubyte>(255 * std::clamp(m_hold / .4f, 0.f, 1.f)));
    }

public:
    static StickView* create() {
        auto ret = new StickView();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret; return nullptr;
    }
    bool init() override {
        if (!CCNode::init()) return false;
        m_picture = CCSprite::create();
        this->addChild(m_picture, 0);
        m_knob = kit::button(kit::Btn::RStick, 17);
        this->addChild(m_knob, 1);
        m_trigger = kit::button(kit::Btn::LT, 13);
        m_trigger->setPosition({-R - 2, R - 3});
        this->addChild(m_trigger, 1);
        m_name = kit::text(this, " ", "bigFont.fnt", .32f, {0, R + 11});
        redraw();
        return true;
    }

    // stick: right stick, -1..1 on both axes, up is +y
    void feed(float dt, CCPoint stick, bool special) {
        float length = std::hypot(stick.x, stick.y);
        if (length > 1) stick = stick * (1 / length);
        m_stick = stick;
        m_special = special;
        m_hold -= dt;

        for (auto& s : m_trail) s.age += dt;
        std::erase_if(m_trail, [](Sample const& s) { return s.age > .3f; });

        if (length > .3f) {
            if (!m_moving) { m_moving = true; m_gesture.assign(1, CCPoint{0, 0}); }
            CCPoint last = m_gesture.back();
            if (std::hypot(stick.x - last.x, stick.y - last.y) > .04f) {
                m_gesture.push_back(stick);
                if (m_gesture.size() > 40) m_gesture.erase(m_gesture.begin() + 1);
            }
        } else m_moving = false;
        if (length > .15f || !m_trail.empty()) m_trail.push_back({stick, 0});
        // a resting stick leaves no trail
        if (length <= .15f && std::all_of(m_trail.begin(), m_trail.end(), [](Sample const& s) {
                return std::hypot(s.p.x, s.p.y) <= .15f; })) m_trail.clear();

        redraw();
    }

    // a trick started: keep the movement that did it on screen with its name
    void flicked(int trick) {
        m_dir = trick % 8;
        m_usedSpecial = trick >= 8;
        if (m_moving && m_gesture.size() > 1) m_flick = m_gesture;
        else m_flick = {CCPoint{0, 0}, kit::dir(m_dir)};     // keyboard: draw the flick for them
        m_hold = 1.6f;

        m_name->setString(TRICKS[trick].name);
        float scale = std::min(.34f, 84 / m_name->getContentSize().width);
        m_name->stopAllActions();
        m_name->setScale(scale * 1.5f);
        m_name->runAction(CCEaseElasticOut::create(CCScaleTo::create(.45f, scale), .6f));
        m_busy = true;
        redraw();
    }

    void reset() {
        m_trail.clear(); m_gesture.clear(); m_flick.clear();
        m_stick = CCPoint{0, 0};
        m_hold = 0;
        m_moving = m_special = false;
        m_busy = true;
        redraw();
    }
};
