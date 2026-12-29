#pragma once
// The skateboard: a small 3D model, cel shaded with a cartoon outline, rendered into an
// RGBA image with 3x3 supersampling. No GD or cocos code in here.
// Units are GD units. Origin = middle of the deck, +x along the board, +y up, +z towards you.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace board {

constexpr float PI = 3.14159265f;
constexpr float HALF_L = 23, HALF_W = 4.5f, THICK = 1.6f;          // deck
constexpr float FLAT = 12.8f, TIP = 21.4f, KICK = 2.7f;                         // where and how far the ends turn up
constexpr float WHEEL_X = 16, WHEEL_Z = 3.5f, WHEEL_R = 2.95f, WHEEL_W = 1.15f, AXLE_Y = -6.4f;
constexpr float OUTLINE = .9f, GLOW = .9f;      // Player Glow is a second, solid outline, as on the icon

struct RGB { uint8_t r, g, b; };
struct Colors { RGB primary{255, 230, 0}, secondary{0, 228, 255}, glow{255, 255, 255}; bool hasGlow = false; };

struct Pose {
    float roll = 0, yaw = 0, pitch = 0;   // radians; pitch > 0 lifts the +x end
    float compress = 0;                   // how far the deck sinks on its trucks
    float angle = 0;                      // tilt of the ground
    bool flipped = false;                 // reversed gravity
};

// Premultiplied RGBA, top row first. left/bottom: where its corner sits relative to the deck middle.
struct Image { int w = 0, h = 0; float left = 0, bottom = 0, ppu = 1; std::vector<uint8_t> rgba; };

// How far below the deck middle each part that can touch something reaches.
struct Contacts { float wheels, trucks, deck; };

namespace detail {

struct V3 { float x, y, z; };
struct P2 { float x, y; };

inline V3 rotX(V3 v, float a) { float c = std::cos(a), s = std::sin(a); return {v.x, v.y*c - v.z*s, v.y*s + v.z*c}; }
inline V3 rotY(V3 v, float a) { float c = std::cos(a), s = std::sin(a); return {v.x*c + v.z*s, v.y, -v.x*s + v.z*c}; }
inline V3 rotZ(V3 v, float a) { float c = std::cos(a), s = std::sin(a); return {v.x*c - v.y*s, v.x*s + v.y*c, v.z}; }

// A camera looking slightly down on the board.
struct View {
    V3 ex, ey, ez;
    float c, s;
    View(Pose const& p, float tilt) : c(std::cos(tilt)), s(std::sin(tilt)) {
        auto turn = [&](V3 v) { return rotZ(rotY(rotX(v, p.roll), p.yaw), p.pitch); };
        ex = turn({1, 0, 0}); ey = turn({0, 1, 0}); ez = turn({0, 0, 1});
    }
    // x,y on screen, z = how near
    V3 operator()(V3 v) const {
        float x = ex.x*v.x + ey.x*v.y + ez.x*v.z;
        float y = ex.y*v.x + ey.y*v.y + ez.y*v.z;
        float z = ex.z*v.x + ey.z*v.y + ez.z*v.z;
        // the long axis gets less of the downward look, so a boardslide stays compact
        return {x, c*y - s*(z - .7f*ex.z*v.x), s*y + c*z};
    }
};

// ---------- colours ----------
inline RGB mix(RGB a, RGB b, float t) {
    auto f = [&](int x, int y) { return static_cast<uint8_t>(std::lround(x + (y - x) * t)); };
    return {f(a.r, b.r), f(a.g, b.g), f(a.b, b.b)};
}
// Cartoon shadow: darker, and yellows lean to orange the way hand painted shading does.
inline RGB shade(RGB in, float amount) {
    float r = in.r / 255.f, g = in.g / 255.f, b = in.b / 255.f;
    float v = std::max({r, g, b}), d = v - std::min({r, g, b});
    float h = 0, s = v > 0 ? d / v : 0;
    if (d > 0) {
        if (v == r) h = 60 * (g - b) / d;
        else if (v == g) h = 60 * (b - r) / d + 120;
        else h = 60 * (r - g) / d + 240;
        if (h < 0) h += 360;
    }
    if (h > 20 && h < 75 && s > .2f) { h = std::max(8.f, h - 24 * amount); v *= 1 - .05f * amount; }
    else { if (h > 150 && h < 260) h += 8 * amount; v *= 1 - .21f * amount; }
    auto channel = [&](float n) {
        float k = std::fmod(n + h / 60, 6.f);
        return static_cast<uint8_t>(std::lround(255 * (v - v * s * std::clamp(std::min(k, 4 - k), 0.f, 1.f))));
    };
    return {channel(5), channel(3), channel(1)};
}
// Keeps near-black icon colours from vanishing into the outline.
inline RGB readable(RGB c) {
    if (std::max({c.r, c.g, c.b}) >= 56) return c;
    return {static_cast<uint8_t>(c.r + 52), static_cast<uint8_t>(c.g + 52), static_cast<uint8_t>(c.b + 56)};
}

struct Shape { std::vector<P2> p; uint8_t c; };
struct Face { Shape shape; std::vector<Shape> marks; };
// Faces drawn together, then the dark creases between them.
struct Group { std::vector<Face> faces; std::vector<Shape> creases; float depth; };
// One object with its own outline.
struct Layer { std::vector<Group> groups; float depth; int order; };

struct Palette {
    std::vector<RGB> colors{{0, 0, 0}};     // index 0 = see-through
    uint8_t add(RGB c) {
        for (size_t i = 1; i < colors.size(); i++)
            if (colors[i].r == c.r && colors[i].g == c.g && colors[i].b == c.b) return static_cast<uint8_t>(i);
        if (colors.size() < 255) colors.push_back(c);
        return static_cast<uint8_t>(colors.size() - 1);
    }
};

// one smooth S-curve from the flat middle up to the tip
inline float height(float x) {
    float k = std::clamp((std::abs(x) - FLAT) / (TIP - FLAT), 0.f, 1.f);
    return KICK * k * k * (3 - 2*k);
}
constexpr float ROUND = 19;     // where the rounded end starts
inline float halfWidth(float x) {
    float e = std::max(0.f, std::abs(x) - ROUND) / (HALF_L - ROUND);
    return HALF_W * std::max(.2f, std::sqrt(std::max(0.f, 1 - e*e)));
}

// Projects a face; false if it looks away from the camera. `out` is the side it faces.
inline bool project(View const& view, std::vector<V3> v, V3 out, std::vector<P2>& pts, float& depth) {
    V3 n{0, 0, 0};
    for (size_t i = 0; i < v.size(); i++) {
        V3 a = v[i], b = v[(i+1) % v.size()];
        n.x += (a.y-b.y)*(a.z+b.z); n.y += (a.z-b.z)*(a.x+b.x); n.z += (a.x-b.x)*(a.y+b.y);
    }
    if (n.x*out.x + n.y*out.y + n.z*out.z < 0) std::reverse(v.begin(), v.end());
    pts.clear();
    depth = 0;
    for (auto p : v) {
        V3 t = view(p);
        pts.push_back({t.x, t.y});
        depth += t.z / v.size();
    }
    float area = 0;
    for (size_t i = 0; i < pts.size(); i++) {
        P2 a = pts[i], b = pts[(i+1) % pts.size()];
        area += a.x*b.y - b.x*a.y;
    }
    return area > .02f;
}
inline std::vector<P2> flat(View const& view, std::vector<V3> const& v) {
    std::vector<P2> out;
    for (auto p : v) { V3 t = view(p); out.push_back({t.x, t.y}); }
    return out;
}

// ---------- deck ----------
inline Layer deck(View const& view, Pose const& pose, Colors const& col, Palette& pal) {
    const RGB P = readable(col.primary), S = readable(col.secondary), white{255, 255, 255};
    // slices along the board, closer together where it curves
    static const float ENDS[] = {12.8f, 14, 15.2f, 16.4f, 17.6f, 19, 20.05f, 21, 21.8f, 22.45f, 22.85f, 23};
    constexpr int COUNT = sizeof(ENDS) / sizeof(ENDS[0]);
    std::vector<float> xs;
    for (int i = COUNT - 1; i >= 0; i--) xs.push_back(-ENDS[i]);
    for (float x : ENDS) xs.push_back(x);

    Layer layer{{}, 0, 0};
    for (size_t i = 0; i + 1 < xs.size(); i++) {
        float x0 = xs[i], x1 = xs[i+1], w0 = halfWidth(x0), w1 = halfWidth(x1);
        float lo0 = height(x0) - THICK/2 - pose.compress, lo1 = height(x1) - THICK/2 - pose.compress;
        float hi0 = lo0 + THICK, hi1 = lo1 + THICK;
        float slope = (hi1 - hi0) / (x1 - x0);
        Group group{{}, {}, 0};
        std::vector<P2> pts;
        float depth = 0;

        // height of the top / underside at x inside this piece
        auto top = [&](float x) { return hi0 + (hi1 - hi0) * (x - x0) / (x1 - x0); };
        // cuts an (x, z) outline to this piece of the deck and lays it on the surface
        auto onSurface = [&](std::vector<P2> poly, float drop) {
            for (int side = 0; side < 2; side++) {
                float edge = side ? x1 : x0, sign = side ? -1.f : 1.f;
                std::vector<P2> cut;
                for (size_t k = 0; k < poly.size(); k++) {
                    P2 a = poly[k], b = poly[(k+1) % poly.size()];
                    float da = (a.x - edge) * sign, db = (b.x - edge) * sign;
                    if (da >= 0) cut.push_back(a);
                    if (da * db < 0) cut.push_back({a.x + (b.x - a.x) * da / (da - db), a.y + (b.y - a.y) * da / (da - db)});
                }
                poly = cut;
            }
            std::vector<V3> v;
            for (auto p : poly) v.push_back({p.x, top(p.x) - drop, p.y});
            return v;
        };
        auto mark = [&](Face& f, std::vector<P2> const& outline, float drop, RGB c) {
            auto v = onSurface(outline, drop);
            if (v.size() > 2) f.marks.push_back({flat(view, v), pal.add(c)});
        };

        bool topSeen = project(view, {{x0, hi0, -w0}, {x0, hi0, w0}, {x1, hi1, w1}, {x1, hi1, -w1}}, {-slope, 1, 0}, pts, depth);
        if (topSeen) {
            // light comes from the upper left
            // two clean tones on the kicks, not a gradient
            RGB c = slope < -.1f ? mix(P, white, .2f) : slope > .1f ? shade(P, .28f) : P;
            Face f{{pts, pal.add(c)}, {}};
            mark(f, {{x0, -w0}, {x1, -w1}, {x1, -w1 + 1.f}, {x0, -w0 + 1.f}}, 0, mix(c, white, .3f));
            mark(f, {{-18.9f, 3.9f}, {-15.6f, 3.9f}, {-13.9f, -1.1f}, {-17.2f, -1.1f}}, 0, mix(P, white, .46f));
            if (x0 < 0 && x1 > 0)     // grip tape
                mark(f, {{-12.5f, 2.4f}, {12.5f, 2.4f}, {12.7f, 2.0f}, {11.4f, -1.9f}, {11.f, -2.2f},
                         {-11.f, -2.2f}, {-11.4f, -1.9f}, {-12.7f, 2.0f}}, 0, {30, 30, 34});
            group.faces.push_back(f);
            group.depth += depth;
        }
        bool bottomSeen = project(view, {{x0, lo0, -w0}, {x0, lo0, w0}, {x1, lo1, w1}, {x1, lo1, -w1}}, {slope, -1, 0}, pts, depth);
        if (bottomSeen) {
            RGB c = shade(P, .3f);
            Face f{{pts, pal.add(c)}, {}};
            // underside graphic: a band in the second colour with a white pinstripe
            mark(f, {{-13.f, -2.7f}, {10.f, -2.7f}, {13.f, 2.7f}, {-10.f, 2.7f}}, THICK, {0, 0, 0});
            mark(f, {{-12.3f, -2.1f}, {9.6f, -2.1f}, {12.3f, 2.1f}, {-9.6f, 2.1f}}, THICK, S);
            mark(f, {{-9.f, -.45f}, {8.5f, -.45f}, {9.f, .45f}, {-8.5f, .45f}}, THICK, mix(S, white, .75f));
            group.faces.push_back(f);
            group.depth += depth;
        }
        for (float side : {-1.f, 1.f}) {
            float z0 = side * w0, z1 = side * w1;
            V3 out{0, 0, side};
            float mid0 = lo0 + THICK * .42f, mid1 = lo1 + THICK * .42f;
            bool seen = project(view, {{x0, lo0, z0}, {x1, lo1, z1}, {x1, hi1, z1}, {x0, hi0, z0}}, out, pts, depth);
            if (!seen) continue;
            Face f{{pts, pal.add(shade(P, .9f))}, {}};
            f.marks.push_back({flat(view, {{x0, lo0, z0}, {x1, lo1, z1}, {x1, mid1, z1}, {x0, mid0, z0}}), pal.add(shade(P, 1.4f))});
            group.faces.push_back(f);
            group.depth += depth;
            uint8_t black = pal.add({0, 0, 0});
            if (topSeen) group.creases.push_back({flat(view, {{x0, hi0, z0}, {x1, hi1, z1}}), black});
            if (bottomSeen) group.creases.push_back({flat(view, {{x0, lo0, z0}, {x1, lo1, z1}}), black});
        }
        for (int end = 0; end < 2; end++) {
            if (end == 0 ? i != 0 : i + 2 != xs.size()) continue;
            float x = end ? x1 : x0, w = end ? w1 : w0, lo = end ? lo1 : lo0, sign = end ? 1.f : -1.f;
            if (!project(view, {{x, lo, -w}, {x, lo, w}, {x, lo + THICK, w}, {x, lo + THICK, -w}}, {sign, 0, 0}, pts, depth))
                continue;
            Face cap{{pts, pal.add(shade(P, .9f))}, {}};
            float mid = lo + THICK * .42f;
            cap.marks.push_back({flat(view, {{x, lo, -w}, {x, lo, w}, {x, mid, w}, {x, mid, -w}}), pal.add(shade(P, 1.4f))});
            group.faces.push_back(cap);
            group.depth += depth;
            uint8_t black = pal.add({0, 0, 0});
            if (topSeen) group.creases.push_back({flat(view, {{x, lo + THICK, -w}, {x, lo + THICK, w}}), black});
            if (bottomSeen) group.creases.push_back({flat(view, {{x, lo, -w}, {x, lo, w}}), black});
        }
        if (group.faces.empty()) continue;
        group.depth /= group.faces.size();
        layer.groups.push_back(std::move(group));
    }
    std::stable_sort(layer.groups.begin(), layer.groups.end(),
                     [](Group const& a, Group const& b) { return a.depth < b.depth; });
    return layer;
}

// ---------- trucks ----------
inline Layer truck(View const& view, Pose const& pose, float side, Palette& pal) {
    const RGB metal{162, 165, 174}, light{203, 206, 214}, dark{108, 111, 122};
    float top = -THICK/2 - pose.compress + .1f, low = AXLE_Y + .15f;
    // side profile of the hanger, slanting in towards the middle of the board
    P2 profile[4] = {{side * 16.6f, top}, {side * 10.3f, top}, {side * 13.f, low}, {side * 16.6f, low}};
    const float Z = 2.5f;
    Group group{{}, {}, 0};
    std::vector<P2> pts;
    float depth = 0;
    auto add = [&](std::vector<V3> const& v, V3 out, RGB c) -> Face* {
        if (!project(view, v, out, pts, depth)) return nullptr;
        group.faces.push_back({{pts, pal.add(c)}, {}});
        return &group.faces.back();
    };
    for (int i = 0; i < 4; i++) {
        P2 a = profile[i], b = profile[(i+1) % 4];
        V3 out{0, 0, 0};
        if (i == 0) out.y = 1; else if (i == 2) out.y = -1; else out.x = i == 1 ? -side : side;
        if (i == 1) out.y = -.3f;
        add({{a.x, a.y, -Z}, {b.x, b.y, -Z}, {b.x, b.y, Z}, {a.x, a.y, Z}}, out, dark);
    }
    // axle
    float x = side * WHEEL_X, h = .7f, reach = WHEEL_Z - .2f;
    for (float s : {-1.f, 1.f}) {
        add({{x-h, AXLE_Y + s*h, -reach}, {x+h, AXLE_Y + s*h, -reach}, {x+h, AXLE_Y + s*h, reach}, {x-h, AXLE_Y + s*h, reach}}, {0, s, 0}, metal);
        add({{x + s*h, AXLE_Y - h, -reach}, {x + s*h, AXLE_Y + h, -reach}, {x + s*h, AXLE_Y + h, reach}, {x + s*h, AXLE_Y - h, reach}}, {s, 0, 0}, metal);
    }
    for (float s : {-1.f, 1.f}) {
        std::vector<V3> cap;
        for (auto p : profile) cap.push_back({p.x, p.y, s * Z});
        if (Face* f = add(cap, {0, 0, s}, metal)) {
            float y = top - 3.3f, inner = 10.3f + 2.7f * (top - y) / (top - low);
            f->marks.push_back({flat(view, {{side * 16.6f, top, s*Z}, {side * 10.3f, top, s*Z},
                                            {side * inner, y, s*Z}, {side * 16.6f, y, s*Z}}), pal.add(light)});
        }
    }
    V3 mid = view({side * 14.f, -3, 0});
    group.depth = mid.z;
    return {{group}, mid.z, 0};
}

// ---------- wheels ----------
inline Layer wheel(View const& view, float x, float z, Colors const& col, Palette& pal) {
    const RGB S = readable(col.secondary);
    const int N = 28;
    auto ring = [&](float r, float cz) {
        std::vector<V3> v;
        for (int i = 0; i < N; i++) {
            float a = 2 * PI * i / N;
            v.push_back({x + r * std::cos(a), AXLE_Y + r * std::sin(a), cz});
        }
        return v;
    };
    std::vector<P2> hull = flat(view, ring(WHEEL_R, z - WHEEL_W));
    for (auto p : flat(view, ring(WHEEL_R, z + WHEEL_W))) hull.push_back(p);
    Face body{{hull, pal.add(shade(S, .75f))}, {}};

    for (float s : {-1.f, 1.f}) {
        std::vector<P2> pts;
        float depth;
        float cz = z + s * WHEEL_W;
        if (!project(view, ring(WHEEL_R, cz), {0, 0, s}, pts, depth)) continue;
        V3 c = view({x, AXLE_Y, cz});
        body.marks.push_back({pts, pal.add(shade(S, .75f))});
        for (auto& p : pts) p = {c.x + (p.x - c.x) * .9f, c.y + (p.y - c.y) * .9f + WHEEL_R * .1f};   // lit face, shadow crescent below
        body.marks.push_back({pts, pal.add(S)});
        auto disc = [&](float r, RGB colour) { body.marks.push_back({flat(view, ring(r, cz)), pal.add(colour)}); };
        disc(2.05f, shade(S, 1.45f));
        disc(1.45f, {0, 0, 0});
        disc(.78f, {196, 200, 206});
    }
    float depth = view({x, AXLE_Y, z}).z;
    return {{Group{{body}, {}, depth}}, depth, 1};
}

// ---------- rasteriser ----------
struct Canvas {
    static constexpr int SS = 3;     // samples per pixel, each way
    int w, h;
    float left, topY, ppu;
    std::vector<uint8_t> px;

    std::vector<P2> local(std::vector<P2> const& in) const {
        std::vector<P2> out;
        out.reserve(in.size());
        for (auto p : in) out.push_back({(p.x - left) * ppu * SS, (topY - p.y) * ppu * SS});
        return out;
    }
    // fills a convex polygon given in sample coordinates
    void fill(std::vector<P2> const& p, uint8_t c) {
        if (p.size() < 3) return;
        float lo = p[0].y, hi = p[0].y;
        for (auto v : p) { lo = std::min(lo, v.y); hi = std::max(hi, v.y); }
        int rows = h * SS, cols = w * SS;
        int j0 = std::max(0, static_cast<int>(std::ceil(lo - .5f)));
        int j1 = std::min(rows - 1, static_cast<int>(std::floor(hi - .5f)));
        for (int j = j0; j <= j1; j++) {
            float y = j + .5f, a = 1e9f, b = -1e9f;
            for (size_t i = 0; i < p.size(); i++) {
                P2 u = p[i], v = p[(i+1) % p.size()];
                if ((u.y - y) * (v.y - y) > 0 || u.y == v.y) continue;
                float xx = u.x + (v.x - u.x) * (y - u.y) / (v.y - u.y);
                a = std::min(a, xx); b = std::max(b, xx);
            }
            int i0 = std::max(0, static_cast<int>(std::ceil(a - .5f)));
            int i1 = std::min(cols - 1, static_cast<int>(std::floor(b - .5f)));
            if (i1 >= i0) std::fill(px.begin() + j * cols + i0, px.begin() + j * cols + i1 + 1, c);
        }
    }
};

inline std::vector<P2> convexHull(std::vector<P2> p) {
    std::sort(p.begin(), p.end(), [](P2 a, P2 b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
    if (p.size() < 3) return p;
    auto cross = [](P2 o, P2 a, P2 b) { return (a.x-o.x)*(b.y-o.y) - (a.y-o.y)*(b.x-o.x); };
    std::vector<P2> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); i++) {
        while (k >= 2 && cross(h[k-2], h[k-1], p[i]) <= 0) k--;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; i--) {
        while (k >= t && cross(h[k-2], h[k-1], p[i-1]) <= 0) k--;
        h[k++] = p[i-1];
    }
    h.resize(k - 1);
    return h;
}
// A convex shape made fatter by r, with round corners. This is what draws the outlines.
inline std::vector<P2> grow(std::vector<P2> const& in, float r) {
    std::vector<P2> pts;
    pts.reserve(in.size() * 12);
    for (auto p : in)
        for (int i = 0; i < 12; i++) {
            float a = 2 * PI * i / 12;
            pts.push_back({p.x + r * std::cos(a), p.y + r * std::sin(a)});
        }
    return convexHull(std::move(pts));
}

} // namespace detail

inline Contacts contacts(Pose const& pose) {
    using namespace detail;
    View chassis(pose, .05f), top(pose, .35f);
    Contacts c{1e9f, 1e9f, top({0, -THICK/2, 0}).y};
    for (float x : {-WHEEL_X, WHEEL_X}) {
        for (float z : {-WHEEL_Z, WHEEL_Z})
            for (int i = 0; i < 16; i++) {
                float a = 2 * PI * i / 16;
                c.wheels = std::min(c.wheels, chassis({x + WHEEL_R * std::cos(a), AXLE_Y + WHEEL_R * std::sin(a), z}).y);
            }
        c.trucks = std::min(c.trucks, chassis({x, AXLE_Y - .75f, 0}).y);   // underside of the hanger
    }
    return c;
}

inline void render(Pose const& pose, Colors const& col, float ppu, Image& out) {
    using namespace detail;
    Palette pal;
    View top(pose, .35f), chassis(pose, .05f);      // the chassis is seen flatter: far wheels stay hidden

    std::vector<Layer> under;
    for (float side : {-1.f, 1.f}) {
        under.push_back(truck(chassis, pose, side, pal));
        for (float z : {-WHEEL_Z, WHEEL_Z}) under.push_back(wheel(chassis, side * WHEEL_X, z, col, pal));
    }
    std::stable_sort(under.begin(), under.end(), [](Layer const& a, Layer const& b) {
        return std::abs(a.depth - b.depth) > .01f ? a.depth < b.depth : a.order < b.order;
    });
    // Looking at the grip tape the deck covers the trucks; looking underneath they cover the deck.
    bool gripSide = top({0, 1, 0}).z > 0;
    std::vector<Layer> layers;
    if (!gripSide) layers.push_back(deck(top, pose, col, pal));
    for (auto& l : under) layers.push_back(std::move(l));
    if (gripSide) layers.push_back(deck(top, pose, col, pal));

    // ground tilt and reversed gravity happen on the flat picture
    float c = std::cos(pose.angle), s = std::sin(pose.angle);
    auto place = [&](std::vector<P2>& p) {
        for (auto& v : p) {
            float y = pose.flipped ? -v.y : v.y;
            v = {v.x*c - y*s, v.x*s + y*c};
        }
    };
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (auto& l : layers) for (auto& g : l.groups) {
        for (auto& f : g.faces) {
            place(f.shape.p);
            for (auto& m : f.marks) place(m.p);
            for (auto p : f.shape.p) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
        }
        for (auto& cr : g.creases) place(cr.p);
    }
    float margin = OUTLINE + (col.hasGlow ? GLOW : 0) + .3f;
    int left = static_cast<int>(std::floor((x0 - margin) * ppu)), right = static_cast<int>(std::ceil((x1 + margin) * ppu));
    int bottom = static_cast<int>(std::floor((y0 - margin) * ppu)), upper = static_cast<int>(std::ceil((y1 + margin) * ppu));

    static std::vector<uint8_t> samples;
    Canvas canvas{right - left, upper - bottom, left / ppu, upper / ppu, ppu, std::move(samples)};
    canvas.px.assign(static_cast<size_t>(canvas.w) * canvas.h * Canvas::SS * Canvas::SS, 0);
    auto unit = ppu * Canvas::SS;

    if (col.hasGlow) {
        uint8_t glow = pal.add(col.glow);
        for (auto const& l : layers) for (auto const& g : l.groups) for (auto const& f : g.faces)
            canvas.fill(grow(canvas.local(f.shape.p), (OUTLINE + GLOW) * unit), glow);
    }
    uint8_t black = pal.add({0, 0, 0});
    for (auto const& l : layers) {
        for (auto const& g : l.groups)
            for (auto const& f : g.faces) canvas.fill(grow(canvas.local(f.shape.p), OUTLINE * unit), black);
        for (auto const& g : l.groups) {
            for (auto const& f : g.faces) {
                // marks may be any convex shape, so tidy their winding first
                canvas.fill(convexHull(canvas.local(f.shape.p)), f.shape.c);
                for (auto const& m : f.marks) canvas.fill(convexHull(canvas.local(m.p)), m.c);
            }
            for (auto const& cr : g.creases) canvas.fill(grow(canvas.local(cr.p), OUTLINE * .36f * unit), cr.c);
        }
    }

    out.w = canvas.w; out.h = canvas.h; out.ppu = ppu;
    out.left = left / ppu; out.bottom = bottom / ppu;
    out.rgba.assign(static_cast<size_t>(out.w) * out.h * 4, 0);
    const int SS = Canvas::SS, stride = out.w * SS;
    for (int y = 0; y < out.h; y++)
        for (int x = 0; x < out.w; x++) {
            int r = 0, g = 0, b = 0, n = 0;
            for (int j = 0; j < SS; j++)
                for (int i = 0; i < SS; i++)
                    if (uint8_t k = canvas.px[(y*SS + j) * stride + x*SS + i]) {
                        RGB q = pal.colors[k];
                        r += q.r; g += q.g; b += q.b; n++;
                    }
            if (!n) continue;
            uint8_t* d = &out.rgba[(static_cast<size_t>(y) * out.w + x) * 4];
            d[0] = static_cast<uint8_t>(r / (SS*SS)); d[1] = static_cast<uint8_t>(g / (SS*SS));
            d[2] = static_cast<uint8_t>(b / (SS*SS)); d[3] = static_cast<uint8_t>(255 * n / (SS*SS));
        }
    samples = std::move(canvas.px);
}

} // namespace board
