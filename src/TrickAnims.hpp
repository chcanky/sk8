#pragma once
#include <algorithm>
#include <cmath>
#include "Board.hpp"
#include "Tricks.hpp"

// How every trick looks. Tricks.hpp says how far the board turns; this says when it turns,
// where it travels and what the rider does meanwhile.
namespace anim {

// Everything an animation moves, relative to just rolling along. Forward means the way you ride.
struct Move {
    float roll = 0, yaw = 0, pitch = 0;     // board turns, radians
    float pop = 0;                          // nose up from snapping the tail, radians
    float boardX = 0, boardY = 0;           // board travel, units
    float riderX = 0, riderY = 0;           // icon travel, units
    float lean = 0;                         // icon tipping forward, radians
    float spin = 0;                         // icon flipping right round, radians
    float turn = 0;                         // icon turning on the spot, radians
    float squash = 0;                       // icon crouching (negative: stretching)

    Move operator+(Move const& o) const;
    void fade(float keep);                   // ease whatever is left over back to nothing
    Move unwound() const;                    // the same picture with every turn counted the short way round
};

// every number in a Move, for doing the same thing to all of them
inline constexpr float Move::* FIELDS[] = {
    &Move::roll, &Move::yaw, &Move::pitch, &Move::pop, &Move::boardX, &Move::boardY,
    &Move::riderX, &Move::riderY, &Move::lean, &Move::spin, &Move::turn, &Move::squash,
};

inline Move Move::operator+(Move const& o) const {
    Move r = *this;
    for (auto f : FIELDS) r.*f += o.*f;
    return r;
}
inline void Move::fade(float keep) {
    for (auto f : FIELDS) this->*f *= keep;
}
inline Move Move::unwound() const {
    Move r = *this;
    r.roll = std::remainder(roll, 2 * board::PI);
    r.pitch = std::remainder(pitch, 2 * board::PI);
    r.spin = std::remainder(spin, 2 * board::PI);
    r.yaw = std::remainder(yaw, board::PI);          // the board looks the same end for end
    r.turn = std::remainder(turn, board::PI);
    return r;
}

inline float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
inline float smooth(float v) { v = clamp01(v); return v * v * (3 - 2*v); }
// 0 to 1 between a and b
inline float ramp(float u, float a, float b) { return smooth((u - a) / (b - a)); }
// up and back down between a and b
inline float hump(float u, float a, float b) { return std::sin(clamp01((u - a) / (b - a)) * board::PI); }
// how far the nose is up through a pop: snap, level out, dip a little before the catch
inline float popCurve(float u, float nose) {
    u = clamp01(u);
    return u < .16f ? nose * std::sin(u / .16f * board::PI / 2)
         : u < .6f  ? nose * (1 - smooth((u - .16f) / .44f))
                    : -nose * .22f * std::sin((u - .6f) / .4f * board::PI);
}

// u runs from 0 (tail snap) to 1 (caught)
inline Move trickMove(int id, Trick const& t, float u) {
    u = clamp01(u);
    constexpr float TURN = 2 * board::PI;
    Move m;
    // by default everything turns together, a hair past level, then settles into the feet
    float go = smooth((u - .06f) / .86f) + .03f * hump(u, .84f, 1);
    float roll = go, yaw = go, pitch = go;
    float nose = .3f;

    switch (id) {
    case 0:     // Ollie: crouch, snap, float with the knees up, level it out
        nose = .6f;
        m.squash = .16f * hump(u, 0, .2f) - .1f * hump(u, .18f, .62f) + .1f * hump(u, .82f, 1);
        m.riderY = 3.5f * hump(u, .12f, .92f);
        m.lean = -.16f * hump(u, 0, .42f) + .13f * hump(u, .4f, .95f);
        m.boardX = 2.5f * hump(u, .25f, 1);
        break;
    case 1:     // Kickflip: flicked off the toes, the board rolls just below
        roll = ramp(u, .1f, .84f) + .03f * hump(u, .84f, 1);
        m.boardX = -2.5f * hump(u, .08f, .9f);
        m.boardY = -3 * hump(u, .08f, .9f);
        m.riderY = 9 * hump(u, .04f, .96f);
        m.lean = .24f * hump(u, .04f, .6f);
        m.squash = .1f * hump(u, .84f, 1);
        break;
    case 2:     // 360 Flip: scooped back under the rider, then whips round to the front
        nose = .38f;
        m.boardX = -8 * hump(u, 0, .55f) + 5 * hump(u, .45f, 1);
        m.boardY = -4 * hump(u, .1f, .9f);
        m.riderY = 13 * hump(u, .04f, .96f);
        m.lean = -.22f * hump(u, .02f, .62f);
        m.squash = .18f * hump(u, .84f, 1);
        break;
    case 3:     // Pop Shove-it: low and flat, pushed back under the back foot
        nose = .2f;
        yaw = ramp(u, .08f, .76f) + .06f * hump(u, .72f, 1);
        m.boardX = -8 * hump(u, .05f, .95f);
        m.riderY = 3 * hump(u, .1f, .9f);
        m.riderX = 2.5f * hump(u, .1f, .9f);
        m.lean = .12f * hump(u, 0, .55f);
        m.squash = .14f * hump(u, 0, .3f);
        break;
    case 4: {   // Impossible: the board wraps right around the back foot
        nose = .15f;
        pitch = ramp(u, .08f, .9f);
        float a = pitch * t.tumble * TURN;
        constexpr float FOOT = 9.5f;
        m.boardX = FOOT * (std::cos(a) - 1);                 // swings about a point near the tail
        m.boardY = FOOT * std::sin(a) + 9 * hump(u, .04f, .96f);
        m.riderY = 14 * hump(u, .04f, .96f);
        m.riderX = -3.5f * hump(u, .05f, .95f);
        m.lean = -.3f * hump(u, .05f, .85f);
        break;
    }
    case 5:     // 360 Shove-it: thrown out in front and reeled back, knees tucked
        nose = .18f;
        yaw = ramp(u, .06f, .9f);
        m.boardX = 11 * hump(u, .08f, .92f);
        m.boardY = -3 * hump(u, .1f, .9f);
        m.riderY = 8 * hump(u, .05f, .95f);
        m.lean = -.13f * hump(u, .1f, .8f);
        m.squash = .17f * hump(u, .15f, .85f);
        break;
    case 6:     // Laser Flip: heel out, the board slicing through at a steep angle
        yaw = ramp(u, .12f, .9f);
        roll = ramp(u, .06f, .8f);
        m.pitch = .85f * hump(u, .12f, .9f);
        m.boardX = 9 * hump(u, .1f, .95f);
        m.boardY = 3 * hump(u, .1f, .9f);
        m.riderY = 12 * hump(u, .04f, .96f);
        m.riderX = -3.5f * hump(u, .05f, .95f);
        m.lean = .2f * hump(u, 0, .45f) - .2f * hump(u, .45f, 1);
        break;
    case 7:     // Heelflip: kicked out ahead off the heel, rider sits back
        roll = ramp(u, .1f, .84f) + .03f * hump(u, .84f, 1);
        m.boardX = 6.5f * hump(u, .08f, .92f);
        m.boardY = -2 * hump(u, .08f, .9f);
        m.riderY = 8 * hump(u, .04f, .96f);
        m.riderX = -2.5f * hump(u, .05f, .95f);
        m.lean = -.28f * hump(u, .04f, .65f);
        m.squash = .1f * hump(u, .84f, 1);
        break;
    case 8:     // Nightmare Flip: board drops away spinning while the rider does a full flip
        roll = ramp(u, .08f, .88f);
        m.spin = TURN * ramp(u, .1f, .9f);
        m.boardX = -7 * hump(u, .05f, .95f);
        m.boardY = -10 * hump(u, .08f, .92f);
        m.riderY = 15 * hump(u, .04f, .96f);
        m.squash = .2f * hump(u, 0, .16f) + .22f * hump(u, .86f, 1);
        break;
    case 9:     // Double Kickflip: two separate flicks with a tap between
        roll = .5f * (ramp(u, .06f, .42f) + ramp(u, .54f, .9f));
        m.boardY = -4 * (hump(u, .06f, .46f) + hump(u, .52f, .94f));
        m.boardX = -2 * (hump(u, .06f, .46f) + hump(u, .52f, .94f));
        m.riderY = 8 * hump(u, .03f, .97f) + 4 * hump(u, .38f, .62f);
        m.lean = .26f * (hump(u, .02f, .3f) + hump(u, .48f, .76f));
        m.squash = .13f * hump(u, .42f, .56f);
        break;
    case 10:    // Hardflip: up on its nose between the legs
        nose = .2f;
        m.pitch = 1.45f * hump(u, .06f, .94f);
        m.boardY = 8 * hump(u, .08f, .92f);
        m.boardX = -2 * hump(u, .1f, .9f);
        m.riderY = 19 * hump(u, .03f, .97f);
        m.squash = -.13f * hump(u, .15f, .75f) + .14f * hump(u, .85f, 1);
        break;
    case 11:    // Varial Flip: sweeps low and back while the rider drifts forward
        roll = ramp(u, .08f, .86f);
        yaw = ramp(u, .04f, .7f);
        m.boardX = -12 * hump(u, .05f, .95f);
        m.boardY = -5 * hump(u, .1f, .9f);
        m.riderY = 6 * hump(u, .05f, .95f);
        m.riderX = 4.5f * hump(u, .1f, .9f);
        m.lean = .2f * hump(u, .1f, .9f);
        break;
    case 12:    // Dolphin Flip: nose dives first and the board leaps over like a dolphin
        nose = .12f;
        pitch = -ramp(u, .08f, .9f);
        roll = ramp(u, .2f, .9f);
        m.boardX = 11 * hump(u, .04f, .96f);
        m.boardY = -7 * hump(u, 0, .46f) + 9 * hump(u, .46f, 1);
        m.riderY = 14 * hump(u, .04f, .96f);
        m.riderX = 3 * hump(u, .05f, .95f);
        m.lean = .42f * hump(u, .04f, .62f) - .12f * hump(u, .62f, 1);
        break;
    case 13:    // Big Spin Flip: rider turns all the way round with the board
        m.turn = TURN * ramp(u, .1f, .9f);
        m.boardX = 6 * std::sin(u * TURN) * hump(u, 0, 1);
        m.boardY = -5 * hump(u, .08f, .92f);
        m.riderY = 12 * hump(u, .04f, .96f);
        m.squash = .12f * hump(u, .86f, 1);
        break;
    case 14:    // 540 Shove-it: a fast flat helicopter while the rider jumps high over it
        nose = .18f;
        yaw = u < .5f ? .5f * std::pow(2 * u, 1.7f) : 1 - .5f * std::pow(2 - 2 * u, 1.7f);
        m.boardX = 10 * std::sin(u * TURN);
        m.boardY = -6 * hump(u, .05f, .95f);
        m.riderY = 17 * hump(u, .03f, .97f);
        m.lean = .16f * std::sin(u * TURN);
        m.squash = .24f * hump(u, .12f, .88f);
        break;
    case 15:    // Double Heelflip: two heel kicks, each sending it further out
        roll = .5f * (ramp(u, .06f, .46f) + ramp(u, .52f, .92f));
        m.boardX = 5 * hump(u, .04f, .5f) + 11 * hump(u, .48f, .98f);
        m.boardY = -2.5f * (hump(u, .06f, .46f) + hump(u, .52f, .92f));
        m.riderY = 10 * hump(u, .03f, .97f);
        m.riderX = -5 * hump(u, .35f, 1);
        m.lean = -.24f * (hump(u, .02f, .38f) + hump(u, .48f, .86f));
        break;
    default:
        break;
    }

    m.roll += roll * t.flip * TURN;
    m.yaw += yaw * t.spin * TURN;
    m.pitch += pitch * t.tumble * TURN;
    m.pop = popCurve(u, nose);
    return m;
}

}
