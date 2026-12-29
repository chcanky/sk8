#include <Geode/Geode.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>
#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <utility>
#include <vector>
#ifdef GEODE_IS_WINDOWS
#include <Windows.h>
#include <Xinput.h>
#endif
#include "Board.hpp"
#include "Tricks.hpp"
#include "TrickAnims.hpp"
#include "HUD.hpp"
#include "Sound.hpp"
#include "Sparks.hpp"
#include "TrickBook.hpp"
using namespace geode::prelude;

// ---------- keyboard ----------
static std::set<std::string> s_held, s_pressed;
$on_mod(Loaded) {
    std::vector<std::string> keys{"toggle", "grind", "manual", "special"};
    for (auto const& t : TRICKS) if (t.key) keys.push_back(t.key);
    for (auto const& k : keys) {
        listenForKeybindSettingPresses(k, [k](Keybind const&, bool down, bool repeat, double) {
            if (repeat) return;
            if (down) { s_held.insert(k); s_pressed.insert(k); }
            else s_held.erase(k);
        });
    }
}

// the D-pad in the air: left, right and up pose you, down stomps
enum Arrow { ARROW_LEFT = 1, ARROW_RIGHT = 2, ARROW_UP = 4, ARROW_DOWN = 8 };

struct Input {
    bool toggle = false, grind = false, manual = false, special = false;
    int trick = -1, arrows = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0, stickX = 0, stickY = 0;   // stick: the left stick alone
};

// ---------- easing ----------
using anim::clamp01;
using anim::smooth;
static float easeOut(float v) { v = 1 - clamp01(v); return 1 - v*v*v; }
static float backOut(float v) { v = clamp01(v) - 1; return 1 + v*v*(2.7f*v + 1.7f); }   // overshoots a little

// ---------- settings ----------
static float skateNumber(char const* key) { return static_cast<float>(Mod::get()->getSettingValue<double>(key)); }
static int skateWhole(char const* key) { return static_cast<int>(Mod::get()->getSettingValue<int64_t>(key)); }
static bool skateOn(char const* key) { return Mod::get()->getSettingValue<bool>(key); }
static bool classicSparks() { return Mod::get()->getSettingValue<std::string>("spark-style") == "Classic"; }

// ---------- the board on screen ----------
// The picture is rendered by Board.hpp and only redrawn when something about it changes.
class BoardSprite {
    CCSprite* m_sprite = nullptr;
    board::Image m_image;
    std::array<int, 12> m_key{};
public:
    void attach(CCNode* parent, int z) {
        m_sprite = CCSprite::create();
        m_sprite->setAnchorPoint({0, 0});
        m_sprite->setVisible(false);
        m_sprite->setID("skateboard"_spr);
        parent->addChild(m_sprite, z);
    }
    CCNode* parent() { return m_sprite->getParent(); }
    void hide() { m_sprite->setVisible(false); }

    void show(board::Pose const& pose, board::Colors const& col, float ppu, CCPoint pivot, float scale) {
        auto q = [](float v) { return static_cast<int>(std::lround(v * 200)); };
        auto pack = [](board::RGB c) { return c.r << 16 | c.g << 8 | c.b; };
        std::array<int, 12> key{q(pose.roll), q(pose.yaw), q(pose.pitch), q(pose.compress / 4), q(pose.angle),
                                pose.flipped, q(ppu), pack(col.primary), pack(col.secondary), pack(col.glow),
                                col.hasGlow, 1};
        if (key != m_key) {
            board::render(pose, col, ppu, m_image);
            auto tex = new CCTexture2D();
            if (tex->initWithData(m_image.rgba.data(), kCCTexture2DPixelFormat_RGBA8888, m_image.w, m_image.h,
                                  CCSize(static_cast<float>(m_image.w), static_cast<float>(m_image.h)))) {
                auto size = tex->getContentSize();
                m_sprite->setTexture(tex);
                m_sprite->setTextureRect({0, 0, size.width, size.height});
                m_sprite->setBlendFunc({GL_ONE, GL_ONE_MINUS_SRC_ALPHA});   // the image is premultiplied
                m_key = key;
            }
            tex->release();
        }
        float width = m_sprite->getContentSize().width;
        if (width <= 0) return;
        m_sprite->setScale(m_image.w / m_image.ppu * scale / width);
        m_sprite->setPosition(pivot + CCPoint{m_image.left * scale, m_image.bottom * scale});
        m_sprite->setVisible(scale > .01f);
    }
};

static board::Colors boardColors(PlayerObject* p) {
    auto rgb = [](ccColor3B c) { return board::RGB{c.r, c.g, c.b}; };
    ccColor3B first = p->m_playerColor1, second = p->m_playerColor2;
    if (skateOn("invert-colors")) std::swap(first, second);
    // whatever colour the icon's own glow is wearing
    ccColor3B glow = p->m_iconGlow ? p->m_iconGlow->getColor() : p->m_glowColor;
    return {rgb(first), rgb(second), rgb(glow), p->m_hasGlow};
}

// ---------- controller ----------
class Skate : public CCNode {
    enum State { Ride, Air, Grind, Manual, Bail };
    static inline Skate* s_instance = nullptr;
    // Set from getting on until the button is pressed again: deaths, restarts, portals and
    // other levels leave it alone. Closing the game forgets it.
    static inline bool s_wanted = false;
    static constexpr float MOUNT_TIME = .34f, TURN_TIME = .24f;    // getting off takes as long as getting on
    static constexpr float LIFT = 10;   // how high the icon stands on the board
    // arrow poses in the air
    static constexpr float AIR_TILT = .44f;         // left/right lean the board and you: 25 degrees
    static constexpr float UPSIDE_LEAN = .31f;      // head down, tipped back: 18 degrees
    static constexpr float UPSIDE_LIFT = 5;         // so the tipped corner clears the board
    // the stomp
    static constexpr float STOMP_V = 15;            // the game's own top falling speed for a cube
    static constexpr float STOMP_WINDUP = .09f;     // the beat you hang before dropping
    static constexpr float STOMP_HOP = 7;           // how far your feet leave the board in that beat

    // Jumping. The game's own numbers: cube jump speed 11.18 and gravity about 2794 units a
    // second squared, with speeds counted in 54ths of a second.
    static constexpr float UNITS = 54, JUMP_V = 11.18f, GRAVITY = 2794;
    static constexpr float HOP_TIME = .32f;     // the board's own ollie when you press jump

    PlayLayer* m_pl = nullptr;
    std::string m_bestKey;           // where this level's best score is saved
    SkateHUD* m_hud = nullptr;
    SkateSound m_sound;
    BoardSprite m_board;
    Sparks m_sparks;
    bool m_dropPresses = false, m_sparkBurst = false;
    // rumble: a short knock for landings and bails, a steady buzz on a rail
    int m_pad = -1;                  // the controller being read
    float m_knockLow = 0, m_knockHigh = 0, m_knockT = 0;
    std::pair<int, int> m_motors{0, 0};
    float m_speed = 0;               // how fast we are really moving, for the sparks

    bool m_active = false, m_stickOut = false, m_padY = false;
    State m_state = Ride;
    board::Pose m_pose;              // trick or stance, pitch > 0 = nose up
    CCPoint m_last;
    float m_vel = 0, m_time = 0, m_air = 0, m_bail = 0, m_balance = 0, m_balVel = 0;
    float m_trickT = 0, m_landed = 9, m_stuck = 0, m_timer = 0, m_grindYaw = 0, m_grindPitch = 0, m_grindRoll = 0;
    anim::Move m_move, m_left;       // the trick being done, and what is still easing out of the last one
    int m_next = -1;                 // flicked while another trick was still turning
    float m_trickTime = .4f, m_rate = 1;     // how long this one gets, and any hurry
    float m_popT = 9;                        // the jump-button ollie
    bool m_squeezed = false;                 // the last trick had to be hurried
    bool m_loose = false;                    // begun without knowing where the ground is: never a bail
    // the floaty jump
    bool m_hooked = false, m_floating = false, m_grounded = false, m_popped = false, m_rejumped = false;
    double m_floatV = 0;
    float m_slope = 0, m_slopeTarget = 0, m_sinceTrick = 9, m_takeoffY = 0, m_grindDist = 0;
    CCPoint m_anchor;
    int m_trick = -1, m_facing = 1, m_score = 0, m_points = 0;
    std::vector<std::string> m_combo;
    // The line, the way Skate 3 keeps it: whatever you have rolled away from is safe, what you are
    // still in the middle of is lost if you fall. m_timer is what's left on the line's meter.
    int m_risk = 0;                  // points not yet rolled away from
    size_t m_safe = 0;               // tricks that are
    std::string m_grindName;

    // arrow poses. An arrow held on the ground is steering, one pressed in the air is a pose,
    // and each keeps that job until it is let go.
    int m_arrows = 0, m_carried = 0, m_posed = 0;
    float m_airTilt = 0, m_airTiltVel = 0, m_upside = 0, m_upsideVel = 0;
    bool m_mirrored = false;                        // the icon is head down because of us
    float m_mirrorY = 0;                            // ...at this scale
    bool m_stompWanted = false, m_slamming = false;
    float m_stompT = -1, m_stompSpeed = 0, m_stompHop = 0;  // m_stompT: seconds in, negative when not stomping

    // animation
    float m_mount = 9, m_dismount = -1, m_turn = 9;
    bool m_airMount = false;
    float m_squash = 0, m_squashVel = 0;      // spring: positive = squashed
    float m_lean = 0, m_prevVel = 0, m_height = 9.6f, m_push = 0, m_pushWait = 0;
    float m_fallSpeed = 0, m_lastY = 0;
    // wipeout: icon offset/spin and board offset
    float m_artX = 0, m_artY = 0, m_artSpin = 0, m_boardX = 0, m_boardY = 0, m_fallDir = 1, m_fallPower = 1;
    // the icon art as the game left it
    bool m_artTaken = false;
    CCPoint m_artHome;
    float m_artRot = 0, m_artScaleX = 1, m_artScaleY = 1;

    bool init(PlayLayer* pl) {
        if (!CCNode::init()) return false;
        m_pl = pl;
        m_bestKey = bestKey(pl->m_level);
        // Just behind the player, so the icon stands on the grip tape.
        auto p = pl->m_player1;
        auto parent = p ? p->getParent() : nullptr;
        if (parent && !typeinfo_cast<CCSpriteBatchNode*>(parent)) {
            m_board.attach(parent, p->getZOrder() - 1);
            m_sparks.attach(parent, p->getZOrder() + 1);      // sparks go over everything
        } else {
            m_board.attach(pl->m_objectLayer, 1000);
            m_sparks.attach(pl->m_objectLayer, 1001);
        }
        m_hud = SkateHUD::create();
        m_hud->setID("skate-hud"_spr);
        pl->addChild(m_hud, 1000);
        s_instance = this;
        return true;
    }

    Input readInput() {
        Input in;
        in.toggle = s_pressed.count("toggle");
        in.grind = s_held.count("grind");
        in.manual = s_held.count("manual");
        in.special = s_held.count("special");
        for (int i = 0; i < 8; i++) if (TRICKS[i].key && s_pressed.count(TRICKS[i].key)) in.trick = i;
#ifdef GEODE_IS_WINDOWS
        XINPUT_STATE st{};
        bool found = false;
        for (DWORD i = 0; i < XUSER_MAX_COUNT && !found; i++)
            if ((found = XInputGetState(i, &st) == ERROR_SUCCESS)) m_pad = static_cast<int>(i);
        if (!found) m_pad = -1;
        if (found) {
            auto b = st.Gamepad.wButtons;
            auto axis = [](SHORT v) { float f = v / 32767.f; return std::abs(f) < .24f ? 0.f : std::clamp(f, -1.f, 1.f); };
            in.lx = axis(st.Gamepad.sThumbLX);
            in.ly = axis(st.Gamepad.sThumbLY);
            in.stickX = in.lx;
            in.stickY = in.ly;
            if (b & XINPUT_GAMEPAD_DPAD_LEFT)  { in.lx = -1; in.arrows |= ARROW_LEFT; }
            if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { in.lx = 1;  in.arrows |= ARROW_RIGHT; }
            if (b & XINPUT_GAMEPAD_DPAD_UP)    { in.ly = 1;  in.arrows |= ARROW_UP; }
            if (b & XINPUT_GAMEPAD_DPAD_DOWN)  { in.ly = -1; in.arrows |= ARROW_DOWN; }
            bool y = b & XINPUT_GAMEPAD_Y;
            in.toggle |= y && !m_padY;
            m_padY = y;
            in.grind |= st.Gamepad.bRightTrigger > 60;   // R2 / RT
            in.manual |= (b & XINPUT_GAMEPAD_B) != 0;
            in.special |= st.Gamepad.bLeftTrigger > 60;  // L2 / LT
            float x = st.Gamepad.sThumbRX / 32767.f, ry = st.Gamepad.sThumbRY / 32767.f;
            in.rx = x;
            in.ry = ry;
            float mag = std::sqrt(x*x + ry*ry);
            float reach = skateWhole("flick-distance") / 100.f;
            if (mag > reach && !m_stickOut) {   // one flick = one trick
                m_stickOut = true;
                in.trick = (static_cast<int>(std::lround(std::atan2(x, ry) / (board::PI/4))) + 8) % 8;
            } else if (mag < reach * .56f) m_stickOut = false;
        }
#endif
        s_pressed.clear();
        if (in.trick >= 0 && in.special) in.trick += 8;
        return in;
    }

    // low is the heavy motor on the left, high the small one on the right, both 0..1 before the
    // Rumble setting. The small one is much weaker, so it gets twice the share.
    void motors(float low, float high) {
#ifdef GEODE_IS_WINDOWS
        if (m_pad < 0) return;
        float strength = skateWhole("rumble") / 100.f;
        auto speed = [&](float v) { return static_cast<int>(clamp01(v * strength) * 65535); };
        std::pair<int, int> want{speed(low), speed(high * 2)};
        if (want == m_motors) return;
        XINPUT_VIBRATION shake{static_cast<WORD>(want.first), static_cast<WORD>(want.second)};
        XInputSetState(static_cast<DWORD>(m_pad), &shake);
        m_motors = want;
#endif
    }
    void knock(float low, float high, float time) {
        if (m_knockT > 0 && low + high < m_knockLow + m_knockHigh) return;    // a harder one is still going
        m_knockLow = low; m_knockHigh = high; m_knockT = time;
    }
    void quiet() {
        m_knockT = 0;
        motors(0, 0);
    }
    void rumble(float dt) {
        m_knockT -= dt;
        float low = m_knockT > 0 ? m_knockLow : 0, high = m_knockT > 0 ? m_knockHigh : 0;
        if (m_state == Grind) { low = std::max(low, .2f); high = std::max(high, .4f); }
        motors(low, high);
    }

    static bool isCube(PlayerObject* p) {
        return !(p->m_isShip || p->m_isBall || p->m_isBird || p->m_isDart ||
                 p->m_isRobot || p->m_isSpider || p->m_isSwing || p->m_isSideways);
    }

    void takeArt() {
        if (m_artTaken) return;
        auto art = m_pl->m_player1->m_mainLayer;
        m_artHome = art->getPosition();
        m_artRot = art->getRotation();
        m_artScaleX = std::abs(art->getScaleX());
        m_artScaleY = std::abs(art->getScaleY());
        m_artTaken = true;
    }
    // Which way up the game has the icon, leaving out any mirroring of our own.
    float gameSignY(CCNode* art) const {
        float now = art->getScaleY();
        bool negative = now < 0;
        if (m_mirrored && now == m_mirrorY) negative = !negative;
        return negative ? -1.f : 1.f;
    }
    void giveArtBack() {
        if (!m_artTaken || !m_pl->m_player1) return;
        auto art = m_pl->m_player1->m_mainLayer;
        art->setPosition(m_artHome);
        art->setRotation(m_artRot);
        art->setScaleX(std::copysign(m_artScaleX, art->getScaleX()));
        art->setScaleY(std::copysign(m_artScaleY, gameSignY(art)));
        m_mirrored = false;
        m_artTaken = false;
    }

    void kick(float amount) { m_squashVel += amount; }

    // instantly: already riding, for coming back after a death, restart or portal
    void getOn(bool instantly = false) {
        auto p = m_pl->m_player1;
        takeArt();
        m_active = true;
        // pressed again halfway off: carry on from where the animation is
        bool halfway = m_dismount >= 0;
        m_mount = instantly ? MOUNT_TIME : halfway ? std::max(0.f, MOUNT_TIME - m_dismount) : 0;
        m_dismount = -1;
        m_anchor = m_last = p->getPosition();
        m_lastY = p->getPositionY();
        m_slope = m_slopeTarget = 0;
        m_vel = m_prevVel = static_cast<float>(p->m_platformerXVelocity);
        m_squash = m_squashVel = m_lean = m_push = m_fallSpeed = 0;
        m_turn = 9;
        clearCombo();
        endWipeout(); dropTricks();
        // Hopping on mid-jump: keep the speed and count as airborne.
        bool air = !p->m_isOnGround && !instantly;   // just respawned, the ground may not be found yet
        if (air) { m_state = Air; m_air = .2f; m_takeoffY = p->getPositionY(); }
        if (!halfway) m_airMount = air;
        m_takeoffY = p->getPositionY();
        // Modified physics: keep this attempt from counting as legit progress.
        m_pl->m_isTestMode = true;
        if (instantly) return;
        m_hud->activated();
        m_sound.play("set");
    }

    void getOff() {                  // plays getting on backwards; stop() is the instant version
        m_active = false;
        m_arrows = 0;                // any pose eases out while you hop off
        m_sound.stopLoops();
        endLine(true);
        endWipeout(); dropTricks();
        quiet();
        bool halfway = m_mount < MOUNT_TIME;
        m_dismount = halfway ? MOUNT_TIME - m_mount : 0;
        if (!halfway) {
            m_airMount = !m_pl->m_player1->m_isOnGround;
            kick(5);                 // the landing that ends getting on, mirrored
        }
        m_mount = 9;
        m_sound.play("set", .8f);
    }

    void stop() {
        m_active = false;
        m_sound.stopLoops();
        endLine(false);
        endWipeout(); dropTricks();
        quiet();
        m_mount = 9; m_dismount = -1;
        m_arrows = m_posed = 0;
        m_airTilt = m_airTiltVel = m_upside = m_upsideVel = 0;
        giveArtBack();
        m_board.hide();
    }

    static float lineTime() { return skateNumber("line-timer"); }   // seconds a line survives with nothing new

    static float multiplier(size_t tricks) {
        float step = tricks >= 12 ? 5.f : tricks >= 9 ? 4.f : tricks >= 6 ? 3.f : tricks >= 4 ? 2.f : tricks >= 2 ? 1.5f : 1.f;
        return std::min(step, skateNumber("max-multiplier"));
    }

    void clearCombo() { m_combo.clear(); m_points = m_risk = 0; m_safe = 0; m_timer = 0; }

    void add(std::string const& name, int pts) {
        // the same trick again in one line is worth less each time
        auto before = skateOn("repeat-penalty") ? std::count(m_combo.begin(), m_combo.end(), name) : 0;
        int worth = static_cast<int>(std::lround(pts * std::max(.25f, 1 - .25f * before)));
        m_combo.push_back(name);
        score(worth);
    }

    // points for the line, which also fills its meter back up
    void score(int pts) {
        m_points += pts;
        m_risk += pts;
        m_timer = lineTime();
    }

    // Every level has its own best. Online and official levels go by id; your own have no
    // lasting id, so they go by name and revision.
    static std::string bestKey(GJGameLevel* level) {
        if (!level) return "best";
        auto type = level->m_levelType;
        int id = level->m_levelID.value();
        if (type == GJLevelType::Editor || id <= 0)
            return fmt::format("best-own-{}-{}", std::string(level->m_levelName), level->m_levelRev);
        bool online = type == GJLevelType::Saved || type == GJLevelType::SearchResult;
        return fmt::format("best-{}-{}", online ? "online" : "official", id);
    }
    int best() const { return Mod::get()->getSavedValue<int>(m_bestKey, 0); }

    // Ends the line: the safe part is multiplied and goes to the score.
    void endLine(bool show, bool cheer = true) {
        int total = static_cast<int>(std::lround((m_points - m_risk) * multiplier(m_safe)));
        clearCombo();
        if (total <= 0) return;
        m_score += total;
        if (m_score > best()) Mod::get()->setSavedValue<int>(m_bestKey, m_score);
        if (!show) return;
        m_hud->banked(total);
        if (cheer) m_sound.play("tap");         // skaters tap their boards on the ground to clap
    }

    void dropTricks() {
        m_trick = m_next = -1;
        m_air = 0;
        m_move = m_left = {};
        m_popT = 9;
        m_floating = m_popped = m_rejumped = m_squeezed = false;
        m_stompWanted = m_slamming = false;
        m_stompT = -1;
        m_stompHop = 0;
    }

    // How fast we are going up (negative: falling), in units a second.
    float rising() const {
        auto p = m_pl->m_player1;
        return static_cast<float>(p->m_yVelocity) * p->flipMod() * UNITS;
    }

    static float airTime() { return static_cast<float>(Mod::get()->getSettingValue<double>("air-time")); }
    static float jumpHeight() { return skateNumber("jump-height") * 30 + 2; }       // blocks, and a little to clear the edge
    static float jumpScale() { return 4 * jumpHeight() / airTime() / (JUMP_V * UNITS); }        // of the game's jump speed
    static float floatGravity() { return 8 * jumpHeight() / (airTime() * airTime()) / GRAVITY; }   // of its gravity

    // True when the ground could be anywhere: we rolled off something, or are already below
    // where we left from.
    bool fallingBlind() const {
        auto p = m_pl->m_player1;
        float up = rising(), height = (p->getPositionY() - m_takeoffY) * p->flipMod();
        return (!m_popped && up <= 60) || (height < -6 && up < 0);
    }

    // Seconds until we are back down to the height we left from (a guess when falling blind).
    float airLeft() const {
        auto p = m_pl->m_player1;
        float up = rising();
        float height = (p->getPositionY() - m_takeoffY) * p->flipMod();
        if (fallingBlind()) return .3f;
        float g = GRAVITY * (m_floating ? floatGravity() : 1.f);
        return (up + std::sqrt(std::max(0.f, up*up + 2*g*height))) / g;
    }

    // Snap the tail: the same two-block jump the button gives.
    void popOff() {
        auto p = m_pl->m_player1;
        float mini = p->m_vehicleSize < 1 ? .8f : 1.f;
        float speed = m_hooked ? JUMP_V * mini * jumpScale() : 12.5f;
        p->setYVelocity(speed * p->flipMod(), 0);
        p->m_isOnGround = false;
        m_floating = m_hooked;
        m_floatV = p->m_yVelocity;
        m_popped = true;
        m_popT = 9;
        m_sound.play("pop");
        kick(-3.5f);
        m_takeoffY = p->getPositionY();
        m_state = Air;
        m_air = 0;
    }

    // Returns true if the flick was taken: started now, or lined up behind the current trick.
    bool startTrick(int id) {
        if (m_stompWanted || m_stompT >= 0) return false;     // no flicks once you've called the stomp
        auto p = m_pl->m_player1;
        // the jump button may only just have been pressed
        bool airborne = m_state == Air || (m_state == Ride && !p->m_isOnGround && rising() > 60);
        bool justRolledOff = m_state == Air && !m_popped && m_air < .15f && rising() <= 60;
        if (!airborne || justRolledOff) popOff();         // a flick at the edge of a ledge ollies off it
        else if (m_state != Air) { m_state = Air; m_popped = true; }

        if (m_trick >= 0) {
            if (m_trick == 0 && id != 0) {           // an ollie makes way for the next trick at once
                if (m_trickT > .02f) add(TRICKS[0].name, TRICKS[0].points);
                easeOutMove();
                m_trick = -1;
            } else {
                if (airLeft() < .16f) return false;
                m_next = id;                          // finish this one quicker, then go again
                float left = std::max(.1f, airLeft() - .05f);
                float need = (m_trickTime - m_trickT) + trickTime(id);
                m_rate = std::clamp(need / left, 1.f, 2.2f);
                return true;
            }
        }
        return beginTrick(id);
    }

    static float trickTime(int id) { return TRICKS[id].time / skateNumber("trick-speed"); }

    // Gives a trick its full time if the jump allows, or hurries it so you still land it.
    bool beginTrick(int id) {
        float base = trickTime(id);
        float time = std::min(base, airLeft() - .04f);
        if (time < .14f) return false;               // too late, the ground is right there
        if (m_popT < HOP_TIME) m_left = m_left + hopMove().unwound();
        m_popT = 9;
        if (id != 0) m_sound.play("flick");          // the shoe dragging off the grip
        m_trick = id;
        m_trickT = 0;
        m_trickTime = time;
        m_rate = 1;
        m_squeezed = time < std::min(base, TRICKS[id].time) * .92f;   // a slow setting is no rush
        m_loose = fallingBlind();
        m_move = {};
        m_pose = {};
        return true;
    }

    // The ollie that goes with the jump button.
    anim::Move hopMove() const { return anim::trickMove(0, TRICKS[0], m_popT / HOP_TIME); }

    // Hands the current trick's picture over to be eased away (it was cut short).
    void easeOutMove() {
        m_left = m_left + m_move.unwound();
        m_move = {};
        m_pose = {};
    }

    // One trick, from the tail snap to the catch.
    void animateTrick(float dt) {
        auto const& t = TRICKS[m_trick];
        m_trickT += dt * m_rate;
        float u = std::min(1.f, m_trickT / m_trickTime);
        m_move = anim::trickMove(m_trick, t, u);
        m_pose.roll  = m_move.roll;
        m_pose.yaw   = m_move.yaw;
        m_pose.pitch = m_move.pitch + m_move.pop;
        if (u >= 1) {
            add(t.name, t.points);
            m_sinceTrick = 0;
            if (m_rate > 1.05f) m_squeezed = true;
            if (m_trick != 0) m_sound.play("catch");
            m_trick = -1;
            m_move = {};
            m_pose = {};
            kick(3);                               // the catch
            if (m_next >= 0) beginTrick(std::exchange(m_next, -1));
        }
    }

    // Down on the D-pad: hang for a beat, then straight down. Your speed comes back when you land.
    void stomp(float dt, bool ground) {
        auto p = m_pl->m_player1;
        if (m_stompT < 0) {
            if (!m_stompWanted || m_state != Air || ground) return;
            m_next = -1;
            if (m_trick >= 0) { m_rate = std::max(m_rate, 2.2f); return; }     // whip the trick round first
            m_stompWanted = false;
            m_stompT = 0;
            m_stompSpeed = m_vel;
            m_floating = false;
            if (m_popT < HOP_TIME) m_left = m_left + hopMove().unwound();      // level the board out
            m_popT = 9;
            p->setYVelocity(0, 0);
            m_vel = 0;
            return;
        }
        if (ground) return;                                  // down: the landing takes it from here
        if (rising() > 60) { endStomp(); return; }           // a pad or orb threw you back up
        m_stompT += dt;
        if (!m_slamming) {
            if (m_stompT < STOMP_WINDUP) p->setYVelocity(0, 0);
            else {
                m_slamming = true;
                p->setYVelocity(-STOMP_V * p->flipMod(), 0);
                kick(-5);                                    // stretched on the way down
            }
        }
        m_vel = 0;
    }

    void endStomp() {
        if (m_stompT >= 0) m_vel = m_prevVel = m_stompSpeed;
        m_stompT = -1;
        m_stompWanted = m_slamming = false;
    }

    // A stomp hitting the ground: shake, rumble, and sparks thrown out to both sides.
    void slam() {
        auto p = m_pl->m_player1;
        m_squash = m_squashVel = 0;
        kick(12);
        knock(1, 1, .3f);
        m_pl->shakeCamera(.22f, 4, 0);
        m_hud->grade("Stomp!", {255, 140, 60});
        if (!skateOn("sparks")) return;
        float s = std::abs(p->getScaleY()), flip = static_cast<float>(p->flipMod());
        auto parent = m_board.parent();
        CCPoint center = parent->convertToNodeSpace(p->getParent()->convertToWorldSpace(p->getPosition()));
        m_sparks.setClassic(classicSparks());
        m_sparks.follow(center);
        m_sparks.slam(center + turn({-board::WHEEL_X * s, flip * -15 * s}, m_slope),
                      center + turn({board::WHEEL_X * s, flip * -15 * s}, m_slope),
                      turn({1, 0}, m_slope), turn({0, flip}, m_slope), s);
    }

    // Runs after every step of the game's own jumping and gravity. A jump keeps its height
    // but stays up longer: less take-off speed and less gravity.
    void jumpPhysics(double before, bool wasOnGround) {
        auto p = m_pl->m_player1;
        m_hooked = true;
        if (!m_active) { m_floating = m_grounded = false; return; }
        double flip = p->flipMod(), was = before * flip, now = p->m_yVelocity * flip;
        double jump = JUMP_V * (p->m_vehicleSize < 1 ? .8 : 1);
        bool jumped = (now - was > 5 && now > 7)
                   || ((wasOnGround || m_grounded) && was > jump * .9 && was < jump * 1.1 && now > jump * .8);
        if (jumped) {
            // landed and jumped again in one go: the old jump still has to be judged
            if (wasOnGround && m_state == Air && m_air > .07f) m_rejumped = true;
            p->m_yVelocity = now * jumpScale() * flip;
            m_floating = m_popped = true;
            m_popT = 0;
            if (!p->m_isDead) m_sound.play("pop");
        } else if (m_floating) {
            if (std::abs(before - m_floatV) > .5) m_floating = false;    // a pad, orb or ceiling took over
            else {
                double change = now - was;
                if (change < 0 && change > -2) p->m_yVelocity = before + change * floatGravity() * flip;
                if (p->m_isOnGround && now <= .5) m_floating = false;
            }
        }
        m_floatV = p->m_yVelocity;
        m_grounded = p->m_isOnGround && !jumped;
    }

    void bail() {
        m_hud->bail();
        m_sound.play("bail");
        knock(1, .9f, .35f);
        if (skateOn("bail-loses-line")) clearCombo();
        else endLine(true, false);   // tricks already rolled away from still count
        m_fallDir = m_vel < -.4f ? -1.f : m_vel > .4f ? 1.f : static_cast<float>(m_facing);
        m_fallPower = std::clamp(std::abs(m_vel) / 5.8f, .5f, 1.3f);
        m_state = Bail; m_bail = 0; m_trick = m_next = -1; m_move = m_left = {}; m_popT = 9; m_vel *= .35f;
    }

    void startGrind(bool special, float lx, float ly) {
        m_state = Grind;
        m_grindYaw = m_grindRoll = 0; m_grindPitch = .06f;
        if (special)                       { m_grindName = "Boardslide"; m_grindYaw = .85f; m_grindRoll = .4f; m_grindPitch = .1f; }
        else if (ly < -.4f && std::abs(lx) > .4f) { m_grindName = "Feeble"; m_grindPitch = -.28f; m_grindYaw = .42f; }
        else if (ly > .5f)                  { m_grindName = "Nosegrind"; m_grindPitch = -.34f; }
        else if (ly < -.5f)                 { m_grindName = "5-0 Grind"; m_grindPitch = .34f; }
        else                                m_grindName = "50-50 Grind";
        add(m_grindName, 200);
        m_balance = 0; m_balVel = (m_points % 2 ? .25f : -.25f) * skateNumber("balance-difficulty");
        m_grindDist = 0;
        m_sparkBurst = true;
        kick(3.5f);
    }

    // Returns false when the player falls off.
    bool balance(float dt, float steer) {
        float tippy = skateNumber("balance-difficulty");
        float grip = 4.f * std::max(1.f, .5f + .5f * tippy);    // harder tips faster, but stays savable
        m_balVel += ((m_balance * 2.2f + std::sin(m_time * 4.3f) * .7f) * tippy - steer * grip) * dt;
        m_balVel *= 1 - dt;
        m_balance += m_balVel * dt;
        if (skateOn("no-bails") && std::abs(m_balance) > .96f) {     // rest against the end of the meter
            m_balance = std::copysign(.96f, m_balance);
            m_balVel = 0;
        }
        return std::abs(m_balance) < 1;
    }

    void physics(float dt, float steer, bool ground) {
        auto p = m_pl->m_player1;
        float push = static_cast<float>(Mod::get()->getSettingValue<double>("cruise-speed"));
        float incoming = std::abs(m_vel);   // never cut speed we already have
        if (m_state == Ride) {
            if (steer != 0 && steer * m_vel < 0) m_vel += steer * 16 * dt;          // brake
            else if (steer != 0) {                                                  // push
                if (std::abs(m_vel) < push * std::abs(steer)) m_vel += steer * 4.5f * dt;
            } else m_vel -= std::clamp(m_vel, -1.8f * dt, 1.8f * dt);               // coast
            if (ground) m_vel -= std::sin(m_slope) * 5 * dt * p->flipMod();   // hills
        } else if (m_state == Grind) m_vel -= std::clamp(m_vel, -.6f * dt, .6f * dt);
        else if (m_state == Manual)  m_vel -= std::clamp(m_vel, -1.2f * dt, 1.2f * dt);
        else if (m_state == Air) m_vel += steer * 2 * dt;
        else m_vel -= std::clamp(m_vel, -5 * dt, 5 * dt);
        float limit = std::max(push * 1.15f, incoming);
        m_vel = std::clamp(m_vel, -limit, limit);

        // Hit a wall: we are pushing but not moving.
        if (std::abs(m_vel) > 2 && std::abs(p->getPositionX() - m_last.x) < .05f) m_stuck += dt;
        else m_stuck = 0;
        if (m_stuck > .08f) { m_vel = 0; m_stuck = 0; }
    }

    void followSlope(float dt, bool ground) {
        auto pos = m_pl->m_player1->getPosition();
        if (m_air > .07f || m_state == Air) {
            m_anchor = pos;
            m_slopeTarget = 0;
        } else if (ground) {
            float dx = pos.x - m_anchor.x, dy = pos.y - m_anchor.y;
            if (std::abs(dx) >= 3) {
                float a = std::atan(dy / dx);
                if (std::abs(a) < 1.2f) m_slopeTarget = a;   // bigger jumps are teleports or steps
                m_anchor = pos;
            }
        }
        m_slope += (m_slopeTarget - m_slope) * std::min(1.f, 18 * dt);
    }

    static CCPoint turn(CCPoint v, float a) {
        return {v.x * std::cos(a) - v.y * std::sin(a), v.x * std::sin(a) + v.y * std::cos(a)};
    }

    void wipeout(float dt) {
        const float B1 = .5f, B2 = .82f, B3 = 1.04f, UP = 1.45f, END = 1.75f;
        float before = m_bail;
        m_bail += dt;
        float t = m_bail;
        float thud = 9;
        for (float hit : {B1, B2, B3}) {
            if (before < hit && t >= hit) { m_sound.play("body", thud / 9); kick(thud); }
            thud *= .6f;
        }

        auto arc = [](float u, float h) { return 4 * h * u * (1 - u); };
        float x, y, spin;
        if (t < B1)      { float u = t / B1;               x = 34*u;      y = LIFT*(1-u) + arc(u, 26); spin = 290*u; }
        else if (t < B2) { float u = (t - B1) / (B2 - B1); x = 34 + 15*u; y = arc(u, 11);              spin = 290 + 70*u; }
        else if (t < B3) { float u = (t - B2) / (B3 - B2); x = 49 + 6*u;  y = arc(u, 4);               spin = 360 + 12*std::sin(u * board::PI); }
        else             { x = 55; y = 0; spin = 360; }

        // board shoots out the other way, flipping once
        float u = std::min(1.f, t / .7f), e = 1 - (1 - u) * (1 - u);
        float bx = -38 * e, by = arc(u, 14);
        m_pose.roll = e * 2 * board::PI;
        m_pose.yaw = e * board::PI;
        m_pose.pitch = .5f * std::sin(u * board::PI);

        float back = std::clamp((t - UP) / (END - UP), 0.f, 1.f);   // hop back on
        x *= 1 - back; bx *= 1 - back;
        y = y * (1 - back) + LIFT * back + arc(back, 14);
        m_artX = x * m_fallDir * m_fallPower;
        m_artY = y - LIFT;
        m_artSpin = spin * m_fallDir;
        m_boardX = bx * m_fallDir * m_fallPower;
        m_boardY = by;
        if (t >= END) { endWipeout(); kick(5); }
    }

    void endWipeout() {
        m_state = Ride;
        m_pose = {};
        m_artX = m_artY = m_artSpin = m_boardX = m_boardY = 0;
        m_move = m_left = {};
    }

    // Sparks fly from whatever is scraping: one truck, both, or the middle of the deck.
    void grindSparks(float dt, CCPoint center, float s, float flip, float dir, float slope) {
        std::vector<float> spots;
        if (m_grindName == "Boardslide")   spots = {0};
        else if (m_pose.pitch > .12f)      spots = {-dir};        // nose up: the back truck
        else if (m_pose.pitch < -.12f)     spots = {dir};
        else                               spots = {-dir, dir};

        std::vector<CCPoint> contacts;
        float reach = board::WHEEL_X * std::cos(m_grindYaw);
        for (float spot : spots) contacts.push_back(center + turn({spot * reach * s, flip * -15 * s}, slope));

        CCPoint along = turn({m_vel < 0 ? -1.f : 1.f, 0}, slope), up = turn({0, flip}, slope);
        m_sparks.setClassic(classicSparks());
        if (m_sparkBurst) {
            m_sparkBurst = false;
            m_sparks.start(contacts, along, up, m_speed, s);
        }
        float rate = 35 + 75 * std::min(1.f, std::abs(m_vel) / 6);
        m_sparks.grind(dt, rate, contacts, along, up, m_speed, s);
    }

    // Puts the board and the icon where this frame's animation wants them.
    void draw(float dt) {
        auto p = m_pl->m_player1;
        float s = std::abs(p->getScaleY());
        float flip = static_cast<float>(p->flipMod());
        float dir = static_cast<float>(m_facing);

        // the landing spring
        m_squashVel += (-420 * m_squash - 20 * m_squashVel) * dt;
        m_squash = std::clamp(m_squash + m_squashVel * dt, -.22f, .3f);

        // the arrow poses ease in and out with a little overshoot
        float wantTilt = (m_arrows & ARROW_RIGHT ? 1.f : 0.f) - (m_arrows & ARROW_LEFT ? 1.f : 0.f);
        float wantUpside = m_arrows & ARROW_UP ? 1.f : 0.f;
        for (float left = dt; left > 0; left -= 1 / 120.f) {      // small steps: safe at any frame rate
            float step = std::min(left, 1 / 120.f);
            m_airTiltVel += (300 * (wantTilt - m_airTilt) - 26 * m_airTiltVel) * step;
            m_airTilt += m_airTiltVel * step;
            m_upsideVel += (420 * (wantUpside - m_upside) - 36 * m_upsideVel) * step;
            m_upside += m_upsideVel * step;
        }
        float slope = m_slope - flip * m_airTilt * AIR_TILT;    // board and icon turn together
        float upside = clamp01(m_upside);
        float feetUp = m_stompT >= 0 && !m_slamming ? STOMP_HOP : 0.f;
        m_stompHop += (feetUp - m_stompHop) * std::min(1.f, (feetUp > 0 ? 30.f : 45.f) * dt);

        // what the trick (or the ollie that goes with the jump button) asks for right now
        m_popT += dt;
        bool offGround = m_state == Air || (m_state == Ride && !p->m_isOnGround);
        bool hopping = m_popT < HOP_TIME && m_trick < 0 && offGround;
        m_left.fade(1 - std::min(1.f, 18 * dt));
        anim::Move now = m_trick >= 0 ? m_move : hopping ? hopMove() : anim::Move{};
        anim::Move move = now + m_left;

        board::Pose pose = m_pose;
        if (hopping) pose.pitch += now.pop;                  // a trick's own pose already has its pop
        pose.roll += m_left.roll;
        pose.yaw += m_left.yaw;
        pose.pitch += m_left.pitch + m_left.pop;
        pose.yaw *= dir;
        float boardX = m_boardX, boardY = m_boardY, boardScale = 1, onBoard = 1, hop = 0;

        m_turn += dt;
        if (m_turn < TURN_TIME) {                       // kickturn when changing direction
            float k = m_turn / TURN_TIME;
            pose.yaw += smooth(k) * board::PI;
            pose.pitch += .24f * std::sin(k * board::PI);
        }
        // Getting on, with k running from 0 to 1. Getting off is the same film run backwards.
        auto mounting = [&](float k) {
            float in = easeOut(k);
            onBoard = in;
            if (m_airMount) {                           // board flips up into the feet
                boardY -= 20 * (1 - in);
                pose.roll += (1 - in) * 2 * board::PI;
            } else {                                    // board pops out and the icon hops on
                boardScale = backOut(k / .7f);
                pose.yaw += (1 - in) * board::PI;
                hop = 9 * std::sin(k * board::PI);
            }
        };
        if (m_mount < MOUNT_TIME) {
            float before = m_mount;
            m_mount += dt;
            mounting(clamp01(m_mount / MOUNT_TIME));
            if (before < MOUNT_TIME && m_mount >= MOUNT_TIME) { kick(5); m_sound.play("land", .55f); }
        }
        if (m_dismount >= 0) {
            m_dismount += dt;
            float k = 1 - clamp01(m_dismount / MOUNT_TIME);
            mounting(k);
            if (m_airMount) boardScale = clamp01(k / .3f);     // gone at the end, not just dropped
        }
        pose.pitch *= dir;
        boardX += move.boardX * dir;
        boardY += move.boardY;
        if (m_state == Manual) pose.pitch += m_balance * .07f;
        // while the tail snaps down, the back wheels stay put and the rest goes up
        float snap = board::WHEEL_X * std::abs(std::sin(move.pop)) * .9f;
        boardY += snap;

        // Which part is touching: wheels, the trucks on a rail, or the deck in a boardslide.
        board::Pose rest;
        bool posed = m_state == Manual || m_state == Grind || (m_state == Ride && m_turn < TURN_TIME);
        auto touch = board::contacts(posed ? pose : rest);
        float contact = m_state != Grind ? touch.wheels : m_grindName == "Boardslide" ? touch.deck : touch.trucks;
        m_height += (.2f - contact - m_height) * std::min(1.f, 22 * dt);

        bool upright = std::abs(std::sin(pose.roll / 2)) < .12f;
        float dip = m_push > 0 ? std::max(0.f, std::sin(m_push)) : 0;
        pose.compress = upright ? std::clamp(m_squash * 4.5f, -.4f, 1.2f) + dip * .5f : 0;
        pose.angle = slope;
        pose.flipped = flip < 0;
        float buzz = m_state == Grind ? std::sin(m_time * 85) * .22f : 0;

        // board
        auto parent = m_board.parent();
        CCPoint center = parent->convertToNodeSpace(p->getParent()->convertToWorldSpace(p->getPosition()));
        CCPoint pivot = center + turn({boardX * s, flip * (-15 + m_height + boardY + buzz) * s}, slope);
        auto director = CCDirector::get();
        float pixels = director->getOpenGLView()->getFrameSize().height / director->getWinSize().height;
        float ppu = std::clamp(pixels * std::abs(m_pl->m_objectLayer->getScaleY()) * s, 2.f, 8.f);
        m_board.show(pose, boardColors(p), ppu, pivot, s * boardScale);
        m_sparks.follow(center);
        if (m_active && m_state == Grind && skateOn("sparks")) grindSparks(dt, center, s, flip, dir, slope);

        // Only the icon art moves (not the hitbox), so it stands on the grip tape.
        float tilt = m_lean + move.lean * dir;           // clockwise = towards +x
        if (m_state == Grind || m_state == Manual) tilt += m_balance * .32f;
        if (m_state != Bail && m_dismount < 0) {
            // the icon rocks with the nose; during a trick only with the pop, not the whole flip
            if (m_trick >= 0 || hopping) tilt -= move.pop * dir * .15f;
            else tilt -= std::remainder(pose.pitch, 2 * board::PI) * .45f;
        }
        float squash = m_squash + move.squash;
        float up = (m_height + .6f - pose.compress) * onBoard + hop + move.riderY + snap + m_artY + buzz
                   - squash * 15 - (1 - std::cos(tilt)) * 12 + UPSIDE_LIFT * upside + m_stompHop;
        float side = m_artX + move.riderX * dir + std::sin(tilt) * 12;

        float rot = CC_DEGREES_TO_RADIANS(p->getRotation());
        float sx = p->getScaleX() == 0 ? 1 : p->getScaleX();
        float sy = p->getScaleY() == 0 ? 1 : p->getScaleY();
        CCPoint art = turn(turn({side * s, up * flip * s}, slope), rot);
        auto layer = p->m_mainLayer;
        layer->setPosition(m_artHome + CCPoint{art.x / sx, art.y / sy});
        float mirror = sx * sy < 0 ? -1.f : 1.f;
        float back = -dir * UPSIDE_LEAN * upside;               // away from where you're facing
        layer->setRotation(mirror * (-CC_RADIANS_TO_DEGREES(slope)
                                     + flip * (CC_RADIANS_TO_DEGREES(tilt + back + move.spin * dir) + m_artSpin)
                                     - p->getRotation()));
        float facing = std::max(.34f, std::abs(std::cos(move.turn)));     // turning round: narrower side on
        layer->setScaleX(std::copysign(m_artScaleX * (1 + squash * .55f) * facing, layer->getScaleX()));
        // head down is a mirror flip through flat, not a spin
        float mirrorY = std::cos(upside * board::PI);
        if (std::abs(mirrorY) < .05f) mirrorY = std::copysign(.05f, mirrorY);
        layer->setScaleY(std::copysign(m_artScaleY * (1 - squash), gameSignY(layer)) * mirrorY);
        m_mirrored = mirrorY < 0;
        m_mirrorY = layer->getScaleY();
    }

public:
    static Skate* create(PlayLayer* pl) {
        auto ret = new Skate();
        if (ret->init(pl)) { ret->autorelease(); return ret; }
        delete ret; return nullptr;
    }
    ~Skate() override {
        quiet();
        if (s_instance == this) s_instance = nullptr;
    }

    void silence() {                            // the game is pausing or ending
        m_sound.stopLoops();                    // loops restart on the next tick
        quiet();
        m_dropPresses = true;                   // keys pressed in menus are not tricks
    }

    // for the PlayerObject::updateJump hook
    static void jumpStep(PlayerObject* p, double before, bool wasOnGround) {
        auto s = s_instance;
        if (s && s->m_pl->m_player1 == p) s->jumpPhysics(before, wasOnGround);
    }

    // Speed override for PlayerObject::updateMove
    static void apply(PlayerObject* p) {
        auto s = s_instance;
        if (s && s->m_active && s->m_pl->m_player1 == p) p->m_platformerXVelocity = s->m_vel;
    }

    void reset() {
        stop();
        m_sparks.clear();
        m_hud->sticks()->reset();
        m_score = 0;
        s_pressed.clear();
    }

    void tick(float dt) {
        auto p = m_pl->m_player1;
        if (!p || dt <= 0) return;
        if (m_dropPresses) { m_dropPresses = false; s_pressed.clear(); }
        m_sparks.update(dt);
        auto in = readInput();
        bool allowed = p->m_isPlatformer && !p->m_isDead && isCube(p);
        if (!allowed && (m_active || m_dismount >= 0)) stop();
        if (in.toggle && p->m_isPlatformer) {
            if (s_wanted) {                 // also works mid death, or as a ship
                s_wanted = false;
                if (m_active) getOff();
            } else if (allowed) {
                s_wanted = true;
                getOn();
            }
        } else if (s_wanted && allowed && !m_active) getOn(true);

        if (!m_active) {
            m_sound.tick(dt);
            m_carried = in.arrows;          // held before you got on: not a pose
            m_posed = 0;
            if (m_dismount >= 0) {
                followSlope(dt, p->m_isOnGround);
                m_lean -= m_lean * std::min(1.f, 12 * dt);
                draw(dt);
                if (m_dismount >= MOUNT_TIME) stop();
            }
            m_hud->refresh(dt, false, m_score, best(), {}, 0, false, 0);
            return;
        }
        m_time += dt;
        m_speed = std::abs(p->getPositionX() - m_last.x) / dt;
        m_hud->sticks()->feed(dt, {in.rx, in.ry}, in.special);
        // Analog stick if it is moved, otherwise the game's own left/right (keyboard, touch).
        float steer = in.lx != 0 ? in.lx : (p->m_holdingRight ? 1.f : 0.f) - (p->m_holdingLeft ? 1.f : 0.f);
        bool ground = p->m_isOnGround;
        m_carried &= in.arrows;
        m_posed &= in.arrows;
        int posedBefore = m_posed;
        if (!ground) m_posed |= in.arrows & ~m_carried;
        else if (m_state != Air) m_carried = in.arrows & ~m_posed;
        if (m_posed & ~posedBefore & ARROW_DOWN) m_stompWanted = true;
        else if (ground && m_state != Air) m_stompWanted = false;
        // an arrow used in the air does nothing else until it is let go, even after you land
        if (m_posed & (ARROW_LEFT | ARROW_RIGHT)) steer = in.lx = in.stickX;
        if (m_posed & (ARROW_UP | ARROW_DOWN)) in.ly = in.stickY;
        bool rejumped = std::exchange(m_rejumped, false);
        int facing = m_vel > .4f ? 1 : m_vel < -.4f ? -1 : m_facing;
        if (facing != m_facing) {
            m_facing = facing;
            if (m_state == Ride && ground) m_turn = 0;
        }

        // how hard we are falling, for the landing
        float fall = (m_lastY - p->getPositionY()) * p->flipMod() / dt;
        m_lastY = p->getPositionY();
        if (m_state == Air && !ground) m_fallSpeed = std::max(m_fallSpeed, fall);

        if (m_state == Bail) {
            wipeout(dt);
        } else {
            if (!ground || m_state == Air) m_air += dt;
            // Left the ground without a trick (jump button or a ledge).
            if (m_state != Air && !ground && m_air > .07f) {
                m_state = Air;
                if (fall < 0) { kick(-2.5f); m_popped = true; }
            }
            if (in.trick >= 0 && startTrick(in.trick)) m_hud->sticks()->flicked(in.trick);
            if (m_trick >= 0) animateTrick(dt);
            stomp(dt, ground || rejumped);                   // landed, even if already jumping again

            if (m_state == Air && (ground || rejumped) && m_air > .07f) {       // touchdown
                bool halfway = m_trick >= 0 && m_trickT >= m_trickTime * .5f;
                bool stomped = m_stompT >= 0;
                endStomp();                                  // your speed is back before anything uses it
                m_anchor = p->getPosition();                 // measure the slope from the ground, not from the fall
                if (m_trick >= 0 && !halfway && !m_loose && !skateOn("no-bails")) bail();
                else {
                    float drop = (m_takeoffY - p->getPositionY()) * p->flipMod();
                    if (drop > 45) m_hud->info(fmt::format("Drop {:.1f} ft", drop / 10));
                    else if (m_air > .9f) m_hud->info(fmt::format("Air {:.1f}s", m_air));
                    if (m_trick >= 0) {
                        if (halfway) {                  // caught late: still counts
                            add(TRICKS[m_trick].name, TRICKS[m_trick].points);
                            if (m_trickT < m_trickTime * .85f) m_hud->grade("Sketchy", {255, 165, 50});
                            else m_hud->grade("Clean!", {90, 230, 255});
                        }                               // else the ground came from nowhere: ride it out
                        easeOutMove();
                        m_trick = -1;
                    } else if (m_sinceTrick < .15f && !m_squeezed) m_hud->grade("Perfect!", {255, 230, 60});
                    else if (m_sinceTrick < m_air) m_hud->grade("Clean!", {90, 230, 255});
                    float hit = std::clamp(m_fallSpeed / 380, .3f, 1.15f);
                    if (stomped) slam();
                    else {
                        kick(7 * hit);
                        knock(.55f * hit, .45f * hit, .11f);
                    }
                    m_pose = {};
                    m_fallSpeed = 0;
                    m_landed = 0;
                    m_next = -1;
                    m_squeezed = false;
                    m_popped = rejumped;
                    m_takeoffY = p->getPositionY();
                    if (rejumped) m_air = 0; else m_popT = 9;
                    bool toRail = in.grind && !rejumped;             // trucks hit first: a clank, not a landing
                    if (stomped) m_sound.play("stomp");
                    else if (!toRail) m_sound.play("land", .4f + .55f * hit, 1.05f - .1f * hit);
                    if (in.grind && !rejumped) startGrind(in.special, in.lx, in.ly); else m_state = Ride;
                }
            }
            if (ground && m_state != Air) { m_air = 0; m_popped = false; }

            m_landed += dt;
            m_sinceTrick += dt;
            if (ground && m_state != Air) m_takeoffY = p->getPositionY();
            if (m_state == Grind) {
                m_grindDist += std::abs(p->getPositionX() - m_last.x);
                m_hud->info(fmt::format("{}  {:.1f} m", m_grindName, m_grindDist / 30));
            }
            if (m_state == Ride && ground) {
                if (in.grind && m_landed < .3f && std::abs(m_vel) >= .5f) {   // pressed just after landing
                    m_landed = 9;
                    startGrind(in.special, in.lx, in.ly);
                } else if (in.manual && std::abs(m_vel) > 1.5f) {
                    m_state = Manual; m_balance = 0; m_balVel = .2f * skateNumber("balance-difficulty");
                    add("Manual", 80);
                }
            } else if (m_state == Manual) {
                score(static_cast<int>(std::ceil(60 * dt)));
                if (!in.manual) m_state = Ride;
                else if (!balance(dt, steer)) bail();
            } else if (m_state == Grind) {
                score(static_cast<int>(std::ceil(150 * dt)));
                if (!in.grind || std::abs(m_vel) < .5f) m_state = Ride;
                else if (!balance(dt, steer)) bail();
            }

            // Ease into grind / manual stance.
            if (m_trick < 0 && m_state != Bail) {
                float yaw = m_state == Grind ? m_grindYaw : 0;
                float pitch = m_state == Grind ? m_grindPitch : m_state == Manual ? .27f : 0;
                float k = std::min(1.f, 18 * dt);
                m_pose.roll  += ((m_state == Grind ? m_grindRoll : 0) - m_pose.roll) * k;
                m_pose.yaw   += (yaw - m_pose.yaw) * k;
                m_pose.pitch += (pitch - m_pose.pitch) * k;
            }
        }

        // Rolling on all four wheels, what you've done is safe and the line's meter runs down.
        // It holds still in the air and stays full through grinds and manuals.
        if (!m_combo.empty() && m_state == Ride && ground && m_trick < 0) {
            m_risk = 0;
            m_safe = m_combo.size();
            m_timer -= dt;
            if (m_timer <= 0) endLine(true);
        }

        m_arrows = m_state == Air && m_stompT < 0 ? in.arrows & m_posed : 0;     // a stomp levels you out
        if (m_stompT >= 0) steer = 0;                        // straight down
        followSlope(dt, ground);
        physics(dt, steer, ground);
        m_last = p->getPosition();

        // Lean into the push, back against the brakes.
        float accel = (m_vel - m_prevVel) / dt;
        m_prevVel = m_vel;
        float lean = m_state == Ride ? std::clamp(accel * .01f, -.12f, .12f) : 0;
        m_lean += (lean - m_lean) * std::min(1.f, 10 * dt);
        float cruise = static_cast<float>(Mod::get()->getSettingValue<double>("cruise-speed"));
        bool pushing = m_state == Ride && ground && steer != 0 && steer * m_vel >= 0 && std::abs(m_vel) < cruise * .9f;
        m_push = pushing ? m_push + dt * 13 : 0;
        m_pushWait -= dt;
        if (pushing && m_pushWait <= 0) { m_sound.play("push"); m_pushWait = .62f; }

        draw(dt);
        m_sound.update(dt, ground && (m_state == Ride || m_state == Manual), m_state == Manual,
                       m_state == Grind, m_grindName == "Boardslide", std::min(1.f, std::abs(m_vel) / 6.f));
        rumble(dt);
        m_hud->refresh(dt, true, m_score, best(), m_combo, m_points,
                       m_state == Grind || m_state == Manual, m_balance,
                       m_timer / lineTime(), multiplier(m_combo.size()));
    }
};

// ---------- hooks ----------
class $modify(SkatePlayLayer, PlayLayer) {
    struct Fields { Skate* skate = nullptr; };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        m_fields->skate = Skate::create(this);
        this->addChild(m_fields->skate);
        return true;
    }
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (m_fields->skate) m_fields->skate->tick(std::min(CCDirector::get()->getDeltaTime(), .05f));
    }
    void pauseGame(bool unfocused) {
        if (m_fields->skate) m_fields->skate->silence();
        PlayLayer::pauseGame(unfocused);
    }
    void levelComplete() {
        if (m_fields->skate) m_fields->skate->silence();
        PlayLayer::levelComplete();
    }
    void resetLevel() {
        if (m_fields->skate) m_fields->skate->reset();
        PlayLayer::resetLevel();
    }
};

// the board in your colours, for the pause menu button
static CCNode* boardIcon(PlayerObject* player) {
    auto holder = CCNode::create();
    holder->setContentSize({48, 40});
    holder->setAnchorPoint({.5f, .5f});
    BoardSprite picture;
    picture.attach(holder, 0);
    board::Pose pose;
    pose.angle = .5f;
    auto director = CCDirector::get();
    float pixels = director->getOpenGLView()->getFrameSize().height / director->getWinSize().height;
    picture.show(pose, boardColors(player), std::clamp(pixels, 2.f, 8.f), {25, 22}, 1);
    return holder;
}

// The round buttons down the top right of the pause menu (options and friends).
static std::vector<std::pair<CCNode*, CCPoint>> cornerButtons(CCNode* pause) {
    auto win = CCDirector::get()->getWinSize();
    std::vector<std::pair<CCNode*, CCPoint>> found;
    std::vector<CCNode*> open{pause};
    while (!open.empty()) {
        auto node = open.back();
        open.pop_back();
        if (!node->getChildren()) continue;
        for (auto child : CCArrayExt<CCNode*>(node->getChildren())) {
            if (!child->isVisible()) continue;
            if (!typeinfo_cast<CCMenuItem*>(child)) { open.push_back(child); continue; }
            auto at = node->convertToWorldSpace(child->getPosition());
            float width = child->getContentSize().width * child->getScaleX();
            if (at.x > win.width - 70 && at.y > win.height * .4f && width < 50) found.push_back({child, at});
        }
    }
    std::sort(found.begin(), found.end(), [](auto const& a, auto const& b) { return a.second.y < b.second.y; });
    return found;     // lowest first
}

class $modify(SkatePauseLayer, PauseLayer) {
    struct Fields { bool hasBook = false; };

    void customSetup() {
        PauseLayer::customSetup();
        auto pl = PlayLayer::get();
        if (!pl || !pl->m_player1 || !pl->m_player1->m_isPlatformer) return;

        auto spr = CircleButtonSprite::create(boardIcon(pl->m_player1), CircleBaseColor::Green, CircleBaseSize::Medium);
        if (!spr) return;
        // the controller button for it, shown the way the game shows its own
        auto badge = kit::button(kit::Btn::Y, spr->getContentSize().height * .46f);
        badge->setPosition({spr->getContentSize().width / 2, 2});
        spr->addChild(badge, 5);

        // one more button under the game's column, the same size
        auto column = cornerButtons(this);
        auto win = CCDirector::get()->getWinSize();
        float size = 28, gap = 34;
        CCPoint at{win.width - 36, win.height - 136};
        if (!column.empty()) {
            auto lowest = column.front().first;
            size = std::clamp(lowest->getContentSize().width * std::abs(lowest->getScaleX()), 20.f, 40.f);
            gap = size * 1.3f;
            if (column.size() > 1) {
                float spacing = column[1].second.y - column[0].second.y;
                if (spacing > size * .8f && spacing < size * 2) gap = spacing;
            }
            at = CCPoint{column.front().second.x, column.front().second.y - gap};
        }
        spr->setScale(size / spr->getContentSize().width);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(SkatePauseLayer::onTrickBook));
        btn->setID("trick-book-button"_spr);

        CCNode* menu = column.empty() ? nullptr : column.front().first->getParent();
        if (!menu) {
            auto own = CCMenu::create();
            own->setPosition({0, 0});
            this->addChild(own, 10);
            menu = own;
        }
        menu->addChild(btn);
        if (menu->getLayout()) menu->updateLayout();
        else btn->setPosition(menu->convertToNodeSpace(at));
        m_fields->hasBook = true;
    }
    void onTrickBook(CCObject*) { TrickBook::open(this); }
    void keyDown(enumKeyCodes key, double timestamp) {
        if (TrickBook::take(key)) return;
        if (key == CONTROLLER_Y && m_fields->hasBook) { TrickBook::open(this); return; }
        PauseLayer::keyDown(key, timestamp);
    }
    void keyBackClicked() {
        if (TrickBook::take(KEY_Escape)) return;
        PauseLayer::keyBackClicked();
    }
};

class $modify(SkatePlayer, PlayerObject) {
    void updateJump(float dt) {
        double before = m_yVelocity;
        bool ground = m_isOnGround;
        PlayerObject::updateJump(dt);
        Skate::jumpStep(this, before, ground);
    }
    void updateMove(float dt) {
        PlayerObject::updateMove(dt);
        Skate::apply(this);
    }
};
