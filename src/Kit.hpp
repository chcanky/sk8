#pragma once
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
using namespace geode::prelude;

// Drawing bits shared by the stick readout, the trick book and the pause button.
// Round things are painted into a picture (the game draws CCDrawNode dots as squares),
// and buttons are the game's own controller art.
namespace kit {

inline ccColor4F col(int r, int g, int b, float a = 1.f) { return {r / 255.f, g / 255.f, b / 255.f, a}; }

// thin lines only (separators, sparks)
inline CCDrawNode* canvas(CCNode* parent, int z = 0) {
    auto d = CCDrawNode::create();
    d->setBlendFunc({GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA});
    parent->addChild(d, z);
    return d;
}

inline void line(CCDrawNode* d, CCPoint a, CCPoint b, float width, ccColor4F color) {
    if (std::hypot(b.x - a.x, b.y - a.y) < .05f) return;
    d->drawSegment(a, b, width / 2, color);
}

// Text in one of the game's fonts, shrunk if it is wider than maxWidth.
inline CCLabelBMFont* text(CCNode* parent, std::string const& s, char const* font, float scale, CCPoint pos,
                           CCPoint anchor = {.5f, .5f}, float maxWidth = 0) {
    auto l = CCLabelBMFont::create(s.c_str(), font);
    float width = l->getContentSize().width;
    if (maxWidth > 0 && width * scale > maxWidth) scale = maxWidth / width;
    l->setScale(scale);
    l->setAnchorPoint(anchor);
    l->setPosition(pos);
    parent->addChild(l, 1);
    return l;
}

// stick directions: 0 = up, then clockwise in eighths
inline CCPoint dir(int i) { float a = i * .78539816f; return {std::sin(a), std::cos(a)}; }

// ---------- smooth round shapes ----------
class Paint {
    int m_size = 0;
    float m_half = 0, m_ppu = 1;
    std::vector<std::uint8_t> m_pixels;     // premultiplied RGBA, top row first
    std::vector<float> m_mask;

    void blend(int i, ccColor4F c, float cover) {
        float a = c.a * cover;
        if (a <= .002f) return;
        std::uint8_t* d = &m_pixels[static_cast<size_t>(i) * 4];
        float src[4] = {c.r * a, c.g * a, c.b * a, a};
        for (int k = 0; k < 4; k++)
            d[k] = static_cast<std::uint8_t>(std::min(255.f, src[k] * 255 + d[k] * (1 - a) + .5f));
    }

    // every pixel near the box from lo to hi: f(index, position)
    template <class F>
    void area(CCPoint lo, CCPoint hi, F f) {
        int x0 = std::max(0, static_cast<int>((lo.x + m_half) * m_ppu) - 1);
        int x1 = std::min(m_size - 1, static_cast<int>((hi.x + m_half) * m_ppu) + 1);
        int y0 = std::max(0, static_cast<int>((m_half - hi.y) * m_ppu) - 1);
        int y1 = std::min(m_size - 1, static_cast<int>((m_half - lo.y) * m_ppu) + 1);
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                f(y * m_size + x, CCPoint{(x + .5f) / m_ppu - m_half, m_half - (y + .5f) / m_ppu});
    }

    float cover(float distance) const { return std::clamp(.5f - distance * m_ppu, 0.f, 1.f); }

public:
    struct Seg { CCPoint a, b; float width, alpha; };

    // a square picture reaching `half` units each way from its middle
    void begin(float half, float ppu) {
        m_half = half;
        m_ppu = ppu;
        m_size = static_cast<int>(std::ceil(half * 2 * ppu));
        m_pixels.assign(static_cast<size_t>(m_size) * m_size * 4, 0);
        m_mask.assign(static_cast<size_t>(m_size) * m_size, 0);
    }

    void disc(CCPoint c, float r, ccColor4F color) {
        area({c.x - r, c.y - r}, {c.x + r, c.y + r}, [&](int i, CCPoint p) {
            blend(i, color, cover(std::hypot(p.x - c.x, p.y - c.y) - r));
        });
    }

    void ring(CCPoint c, float r, float width, ccColor4F color) {
        float out = r + width / 2;
        area({c.x - out, c.y - out}, {c.x + out, c.y + out}, [&](int i, CCPoint p) {
            blend(i, color, cover(std::abs(std::hypot(p.x - c.x, p.y - c.y) - r) - width / 2));
        });
    }

    // round-capped lines that melt into each other instead of stacking up at the joints
    void stroke(std::vector<Seg> const& segs, ccColor4F color) {
        for (auto const& s : segs) {
            float h = s.width / 2;
            CCPoint ab{s.b.x - s.a.x, s.b.y - s.a.y};
            float len2 = ab.x * ab.x + ab.y * ab.y;
            area({std::min(s.a.x, s.b.x) - h, std::min(s.a.y, s.b.y) - h},
                 {std::max(s.a.x, s.b.x) + h, std::max(s.a.y, s.b.y) + h}, [&](int i, CCPoint p) {
                     float t = len2 > 0 ? std::clamp(((p.x - s.a.x) * ab.x + (p.y - s.a.y) * ab.y) / len2, 0.f, 1.f) : 0.f;
                     float d = std::hypot(p.x - s.a.x - ab.x * t, p.y - s.a.y - ab.y * t) - h;
                     m_mask[i] = std::max(m_mask[i], cover(d) * s.alpha);
                 });
        }
        for (size_t i = 0; i < m_mask.size(); i++) {
            if (m_mask[i] > 0) blend(static_cast<int>(i), color, m_mask[i]);
            m_mask[i] = 0;
        }
    }

    // put the picture on a sprite, at its real size in units
    void show(CCSprite* sprite) {
        auto tex = new CCTexture2D();
        if (tex->initWithData(m_pixels.data(), kCCTexture2DPixelFormat_RGBA8888, m_size, m_size,
                              CCSize(static_cast<float>(m_size), static_cast<float>(m_size)))) {
            auto size = tex->getContentSize();
            sprite->setTexture(tex);
            sprite->setTextureRect({0, 0, size.width, size.height});
            sprite->setBlendFunc({GL_ONE, GL_ONE_MINUS_SRC_ALPHA});
            sprite->setScale(m_size / m_ppu / size.width);
        }
        tex->release();
    }
};

// screen pixels in one unit
inline float pixelsPerUnit() {
    auto director = CCDirector::get();
    return director->getOpenGLView()->getFrameSize().height / director->getWinSize().height;
}

// ---------- the game's button pictures ----------
inline CCSpriteFrame* frame(char const* name) {
    auto f = CCSpriteFrameCache::get()->spriteFrameByName(name);
    return f && f->getTag() != 105871529 ? f : nullptr;     // that tag is Geode's "missing picture"
}

enum class Btn { A, B, Y, LT, RT, LB, RB, Start, LStick, RStick, DLeft, DRight, DUp, DDown };

// A, B, Y, Start, the sticks and the D-pad come with the game, the triggers with Geode.
inline CCNode* button(Btn which, float height) {
    static constexpr char const* FRAMES[] = {
        "controllerBtn_A_001.png", "controllerBtn_B_001.png", "controllerBtn_Y_001.png",
        "geode.loader/controllerBtn_LT_001.png", "geode.loader/controllerBtn_RT_001.png",
        "geode.loader/controllerBtn_LB_001.png", "geode.loader/controllerBtn_RB_001.png",
        "controllerBtn_Start_001.png", "controllerBtn_LThumb_001.png", "controllerBtn_RThumb_001.png",
        "controllerBtn_DPad_Left_001.png", "controllerBtn_DPad_Right_001.png",
        "controllerBtn_DPad_Up_001.png", "controllerBtn_DPad_Down_001.png",
    };
    static constexpr char const* NAMES[] = {"A", "B", "Y", "LT", "RT", "LB", "RB", "Start", "L", "R",
                                            "Left", "Right", "Up", "Down"};
    CCNode* node = nullptr;
    if (auto f = frame(FRAMES[static_cast<int>(which)])) node = CCSprite::createWithSpriteFrame(f);
    if (!node) node = CCLabelBMFont::create(NAMES[static_cast<int>(which)], "bigFont.fnt");
    float h = node->getContentSize().height;
    if (h > 0) node->setScale(height / h);
    return node;
}

// a stick being pushed: the game's stick button with its arrow beside it
inline void stickArrow(CCNode* parent, Btn which, CCPoint c, float height, int d8) {
    auto base = button(which, height);
    base->setPosition(c);
    parent->addChild(base, 1);
    if (d8 < 0) return;

    CCPoint way = dir(d8);
    CCPoint at{c.x + way.x * height * .74f, c.y + way.y * height * .74f};
    if (auto f = frame("PBtn_Arrow_001.png")) {
        auto arrow = CCSprite::createWithSpriteFrame(f);
        arrow->setScale(height * .52f / std::max(1.f, arrow->getContentSize().height));
        arrow->setRotation(180.f + 45.f * d8);          // the picture points down
        arrow->setPosition(at);
        parent->addChild(arrow, 1);
        return;
    }
    // no arrow art: paint one
    Paint paint;
    float half = height * .4f;
    paint.begin(half, std::clamp(pixelsPerUnit(), 2.f, 6.f));
    float k = height * .17f;
    CCPoint side{way.y, -way.x};
    CCPoint tip{way.x * k, way.y * k};
    CCPoint left{-way.x * k + side.x * k * 1.3f, -way.y * k + side.y * k * 1.3f};
    CCPoint right{-way.x * k - side.x * k * 1.3f, -way.y * k - side.y * k * 1.3f};
    for (auto [width, color] : {std::pair{height * .28f, col(0, 0, 0)}, std::pair{height * .14f, col(255, 215, 50)}})
        paint.stroke({{left, tip, width, 1}, {tip, right, width, 1}}, color);
    auto arrow = CCSprite::create();
    paint.show(arrow);
    arrow->setPosition(at);
    parent->addChild(arrow, 1);
}

}
