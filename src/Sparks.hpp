#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "Kit.hpp"

// What comes off whatever is grinding, in one of two looks. Sparkle: a small twinkle at
// the trucks and a few bright specks. Classic: orange metal sparks. Both live in the
// level's space.
class Sparks {
    struct Spark { CCPoint pos, vel, ride, fall; float age, life, size; };      // classic
    struct Glint { CCPoint pos; float size; };                                  // classic
    struct Bit { CCPoint pos, vel, fall; float age, life, size; bool star; };   // sparkle

    static constexpr float TIP = 10;            // the pictures are painted this big, then scaled
    static constexpr float RING_TIME = .28f;

    CCDrawNode* m_draw = nullptr;
    std::vector<CCSprite*> m_stars, m_specks;   // made once, then reused
    float m_starScale = 1, m_speckScale = 1;
    std::vector<Spark> m_live;
    std::vector<Glint> m_glints;
    std::vector<Bit> m_bits;
    CCPoint m_rider, m_ringAt, m_ringAlong, m_ringUp;
    float m_ringAge = RING_TIME, m_ringSize = 1;
    std::uint32_t m_seed = 12345;
    float m_due = 0, m_starDue = 0, m_speckDue = 0;
    int m_side = 0;
    bool m_dirty = false, m_classic = false;

    float rnd() {       // 0..1
        m_seed = m_seed * 1664525u + 1013904223u;
        return (m_seed >> 8) / 16777216.f;
    }
    float rnd(float from, float to) { return from + (to - from) * rnd(); }

    // a four-pointed twinkle in a soft halo
    static void paintStar(kit::Paint& paint) {
        paint.begin(13.5f, 4.8f);
        for (int i = 16; i >= 1; i--)           // faint discs on top of each other fade out softly
            paint.disc(CCPoint{0, 0}, 13.f * i / 16, kit::col(255, 240, 170, .036f));
        float waist = .127f * TIP;              // half the width of a ray where it leaves the middle
        std::vector<kit::Paint::Seg> rays;
        for (int d = 0; d < 8; d += 2) {
            CCPoint way = kit::dir(d);
            for (int i = 0; i < 12; i++) {
                float a = TIP * i / 12, b = TIP * (i + 1) / 12, mid = (a + b) / 2;
                float half = mid < waist ? waist : waist * (TIP - mid) / (TIP - waist);
                rays.push_back({way * a, way * b, half * 2, 1});
            }
        }
        paint.stroke(rays, kit::col(255, 253, 240));
    }

    static void pool(std::vector<CCSprite*>& into, float& scale, kit::Paint& paint, int count,
                     CCNode* parent, int z) {
        into.clear();
        for (int i = 0; i < count; i++) {
            CCSprite* sprite;
            if (into.empty()) {                 // the rest share the first one's picture
                sprite = CCSprite::create();
                paint.show(sprite);
                scale = sprite->getScale();
            } else {
                sprite = CCSprite::createWithTexture(into[0]->getTexture());
                sprite->setBlendFunc({GL_ONE, GL_ONE_MINUS_SRC_ALPHA});
                sprite->setScale(scale);
            }
            sprite->setVisible(false);
            parent->addChild(sprite, z);
            into.push_back(sprite);
        }
    }

    void star(CCPoint at, CCPoint vel, float life, float size) {
        if (m_bits.size() < 24) m_bits.push_back({at, vel, CCPoint{0, 0}, 0, life, size, true});
    }

    void drawBits() {
        size_t stars = 0, specks = 0;
        for (auto const& b : m_bits) {
            auto& from = b.star ? m_stars : m_specks;
            auto& used = b.star ? stars : specks;
            if (used >= from.size()) continue;
            auto sprite = from[used++];
            float u = b.age / b.life;
            if (b.star) {                       // swells and shrinks away
                sprite->setScale(m_starScale * b.size * std::sin(u * 3.14159265f) / TIP);
            } else {                            // fades while it falls
                sprite->setScale(m_speckScale * b.size * (1 - u * .5f) / TIP);
                auto a = static_cast<GLubyte>(255 * std::clamp(1 - u, 0.f, 1.f));
                sprite->setColor({a, a, a});    // the picture is premultiplied: dim both together
                sprite->setOpacity(a);
            }
            sprite->setPosition(b.pos);
            sprite->setVisible(true);
        }
        for (size_t i = stars; i < m_stars.size(); i++) m_stars[i]->setVisible(false);
        for (size_t i = specks; i < m_specks.size(); i++) m_specks[i]->setVisible(false);
    }

    void drawRing() {       // the flat shockwave of a stomp
        float u = m_ringAge / RING_TIME;
        constexpr int POINTS = 40;
        CCPoint verts[POINTS];
        for (int i = 0; i < POINTS; i++) {
            float a = i * 6.2831853f / POINTS;
            verts[i] = m_rider + m_ringAt + m_ringAlong * (std::cos(a) * (18 + 30 * u) * m_ringSize)
                                          + m_ringUp * (std::sin(a) * (2 + 4 * u) * m_ringSize);
        }
        float width = (1.1f * (1 - u) + .25f) * m_ringSize;     // the game takes half of it
        m_draw->drawPolygon(verts, POINTS, kit::col(255, 255, 255, 0), width / 2,
                            kit::col(255, 255, 255, .85f * (1 - u)));
    }

public:
    void attach(CCNode* parent, int z) {
        m_draw = kit::canvas(parent, z);
        m_draw->setID("grind-sparks"_spr);
        kit::Paint paint;
        paintStar(paint);
        pool(m_stars, m_starScale, paint, 8, parent, z);
        paint.begin(11, 2);
        paint.disc(CCPoint{0, 0}, TIP, kit::col(255, 246, 200));
        pool(m_specks, m_speckScale, paint, 8, parent, z);
    }

    void setClassic(bool classic) { m_classic = classic; }

    // where the board is this frame, so a shockwave can travel with it
    void follow(CCPoint board) { m_rider = board; }

    // at: contact point, along: way of travel, up: away from the rail, speed: units a second
    void spray(CCPoint at, CCPoint along, CCPoint up, float speed, float scale) {
        if (m_live.size() > 90) return;
        float back = speed * (.2f + .35f * rnd()) - (30 + 90 * rnd()) * scale;
        float lift = (20 + 130 * rnd()) * scale;
        Spark k;
        k.pos = at + along * ((rnd() - .5f) * 6 * scale);
        k.vel = along * back + up * lift;
        k.ride = along * speed;
        k.fall = up * (-430 * scale);
        k.age = 0;
        k.life = .16f + .24f * rnd();
        k.size = scale * (.65f + .7f * rnd());
        m_live.push_back(k);
    }

    // the moment a grind begins
    void start(std::vector<CCPoint> const& contacts, CCPoint along, CCPoint up, float speed, float scale) {
        if (contacts.empty()) return;
        if (m_classic) {
            for (int i = 0; i < 16; i++) spray(contacts[i % contacts.size()], along, up, speed, scale);
            return;
        }
        for (auto const& c : contacts) star(c + up * (1.5f * scale), along * speed, .3f, 6 * scale);
    }

    // call every frame of a grind; rate is classic sparks a second
    void grind(float dt, float rate, std::vector<CCPoint> const& contacts, CCPoint along, CCPoint up,
               float speed, float scale) {
        if (contacts.empty()) return;
        auto any = [&] { return std::min(contacts.size() - 1, static_cast<size_t>(rnd() * contacts.size())); };
        if (m_classic) {
            m_due += dt * rate;
            while (m_due >= 1) {
                m_due -= 1;
                spray(contacts[any()], along, up, speed, scale);
            }
            for (auto const& c : contacts) m_glints.push_back({c, scale * (1.8f + 2.2f * rnd())});
            return;
        }
        float busy = std::min(1.f, rate / 110);             // a slow grind twinkles less
        m_starDue += dt * 7 * std::max(.5f, busy);
        while (m_starDue >= 1) {                            // the trucks take turns
            m_starDue -= 1;
            m_side ^= 1;
            CCPoint at = contacts[m_side % contacts.size()] + along * (rnd(-2, 2) * scale) + up * (rnd(0, 1.5f) * scale);
            star(at, along * speed, .24f, rnd(3.8f, 5.4f) * scale);
        }
        m_speckDue += dt * 11 * busy;
        while (m_speckDue >= 1) {
            m_speckDue -= 1;
            if (m_bits.size() >= 24) continue;
            CCPoint at = contacts[any()] - along * (2 * scale) + up * scale;
            CCPoint vel = along * (speed - rnd(60, 120) * scale) + up * (rnd(6, 45) * scale);
            m_bits.push_back({at, vel, up * (-150 * scale), 0, rnd(.18f, .34f), rnd(.45f, .85f) * scale, false});
        }
    }

    // A stomp landing. left and right are the two ends touching down.
    void slam(CCPoint left, CCPoint right, CCPoint along, CCPoint up, float scale) {
        if (m_classic) {                        // sparks fly backwards, so these go outwards
            for (int i = 0; i < 14; i++) spray(left, along, up, 0, scale * 1.3f);
            for (int i = 0; i < 14; i++) spray(right, along * -1.f, up, 0, scale * 1.3f);
            return;
        }
        star(left - along * (7 * scale) + up * (3 * scale), up * (14 * scale), .34f, 6 * scale);
        star(right + along * (7 * scale) + up * (3 * scale), up * (14 * scale), .34f, 6 * scale);
        m_ringAt = (left + right) * .5f + up * (.5f * scale) - m_rider;
        m_ringAlong = along;
        m_ringUp = up;
        m_ringSize = scale;
        m_ringAge = 0;
    }

    void update(float dt) {
        for (auto& k : m_live) {
            k.age += dt;
            k.vel = k.vel + k.fall * dt;
            k.pos = k.pos + k.vel * dt;
        }
        std::erase_if(m_live, [](Spark const& k) { return k.age >= k.life; });
        for (auto& b : m_bits) {
            b.age += dt;
            b.vel = b.vel + b.fall * dt;
            b.pos = b.pos + b.vel * dt;
        }
        std::erase_if(m_bits, [](Bit const& b) { return b.age >= b.life; });
        m_ringAge = std::min(RING_TIME, m_ringAge + dt);
        drawBits();

        bool any = !m_live.empty() || !m_glints.empty() || m_ringAge < RING_TIME;
        if (!any && !m_dirty) return;
        m_draw->clear();
        m_dirty = any;

        if (m_ringAge < RING_TIME) drawRing();
        for (auto const& k : m_live) {
            float u = k.age / k.life;
            CCPoint rel = k.vel - k.ride;       // as seen from the board: that is the streak
            float length = std::hypot(rel.x, rel.y);
            CCPoint tail = length > 1 ? k.pos - rel * (std::min(length * .032f, 10 * k.size) / length) : k.pos;
            kit::line(m_draw, tail, k.pos, (2.4f - 1.3f * u) * k.size, kit::col(255, 160 - static_cast<int>(80 * u), 20, 1 - u * u));
            kit::line(m_draw, tail + (k.pos - tail) * .45f, k.pos, (1.05f - .45f * u) * k.size, kit::col(255, 248, 200, 1 - u));
        }
        for (auto const& g : m_glints) {        // the hot spot flickering under the truck
            float r = g.size;      // a little four-point star with shorter rays between
            for (float k : {-1.f, 1.f})
                kit::line(m_draw, g.pos - CCPoint{r * .75f, r * .75f * k}, g.pos + CCPoint{r * .75f, r * .75f * k},
                          r * .22f, kit::col(255, 190, 40, .8f));
            kit::line(m_draw, g.pos - CCPoint{r * 1.5f, 0}, g.pos + CCPoint{r * 1.5f, 0}, r * .25f, kit::col(255, 250, 215));
            kit::line(m_draw, g.pos - CCPoint{0, r}, g.pos + CCPoint{0, r}, r * .25f, kit::col(255, 250, 215));
        }
        m_glints.clear();
    }

    void clear() {
        m_live.clear();
        m_glints.clear();
        m_bits.clear();
        m_due = m_starDue = m_speckDue = 0;
        m_side = 0;
        m_ringAge = RING_TIME;
        m_dirty = false;
        if (m_draw) m_draw->clear();
        drawBits();         // hides the sprites
    }
};
