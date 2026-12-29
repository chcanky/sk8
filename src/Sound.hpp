#pragma once
#include <Geode/Geode.hpp>
#include <Geode/fmod/fmod.hpp>
#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <vector>
using namespace geode::prelude;

// Every sound is cut from recordings of real skateboards (see sound-credits.txt).
// Sounds follow GD's SFX volume slider and the mod's own volume setting.
class SkateSound {
    struct Loop {
        const char* name;
        float level = 0;                 // eases towards what update() asks for
        FMOD::Channel* channel = nullptr;
    };
    struct Set {
        std::vector<FMOD::Sound*> takes; // the same sound recorded several times
        int last = -1;
        float quiet = 9;                 // seconds since it last played
    };
    std::map<std::string, Set> m_sets;
    std::map<std::string, FMOD::Sound*> m_loopSounds;
    Loop m_slow{"roll_slow"}, m_fast{"roll_fast"}, m_grind{"grind"}, m_slide{"slide"};
    std::mt19937 m_random{std::random_device{}()};
    bool m_wasGrinding = false, m_wasSliding = false;

    static FMOD::System* system() { return FMODAudioEngine::sharedEngine()->m_system; }
    static float volume() {
        return FMODAudioEngine::sharedEngine()->m_sfxVolume *
               static_cast<float>(Mod::get()->getSettingValue<double>("sound-volume"));
    }
    float between(float a, float b) { return std::uniform_real_distribution<float>(a, b)(m_random); }

    static FMOD::Sound* load(std::string const& name, bool loop) {
        auto path = (Mod::get()->getResourcesDir() / (name + ".wav")).string();
        FMOD::Sound* sound = nullptr;
        if (system()->createSound(path.c_str(), loop ? FMOD_LOOP_NORMAL : FMOD_DEFAULT, nullptr, &sound) != FMOD_OK) {
            log::warn("Could not load sound {}", path);
            return nullptr;
        }
        return sound;
    }

    static void stop(Loop& loop) {
        if (loop.channel) loop.channel->stop();
        loop.channel = nullptr;
        loop.level = 0;
    }

    void run(Loop& loop, float target, float pitch, float dt) {
        // quick to start, quick to let go, never a click
        float rate = target > loop.level ? 30.f : 26.f;
        loop.level += (target - loop.level) * std::min(1.f, rate * dt);
        if (target <= 0 && loop.level < .004f) { stop(loop); return; }
        bool playing = false;
        if (!loop.channel || loop.channel->isPlaying(&playing) != FMOD_OK || !playing) {
            auto sound = m_loopSounds[loop.name];
            if (!sound || system()->playSound(sound, nullptr, true, &loop.channel) != FMOD_OK) {
                loop.channel = nullptr;
                return;
            }
            // start somewhere else each time, so no two landings roll away the same
            unsigned int length = 0;
            if (sound->getLength(&length, FMOD_TIMEUNIT_MS) == FMOD_OK && length > 100)
                loop.channel->setPosition(static_cast<unsigned int>(between(0, length - 50.f)), FMOD_TIMEUNIT_MS);
        }
        loop.channel->setVolume(loop.level * volume());
        loop.channel->setPitch(pitch);
        loop.channel->setPaused(false);
    }

public:
    SkateSound() {
        static const std::pair<const char*, int> SETS[] = {
            {"pop", 4}, {"land", 4}, {"clank", 3}, {"drop", 2}, {"flick", 4}, {"catch", 3}, {"push", 4},
            {"slidein", 1}, {"stomp", 1}, {"set", 1}, {"bail", 1}, {"body", 1}, {"tap", 1},
        };
        for (auto const& [name, takes] : SETS)
            for (int i = 1; i <= takes; ++i)
                if (auto s = load(takes > 1 ? fmt::format("{}_{}", name, i) : std::string(name), false))
                    m_sets[name].takes.push_back(s);
        for (auto name : {"roll_slow", "roll_fast", "grind", "slide"}) m_loopSounds[name] = load(name, true);
    }

    // Never the same take twice in a row, each with its own slight pitch and strength.
    void play(const char* name, float strength = 1, float pitch = 1) {
        auto it = m_sets.find(name);
        if (it == m_sets.end() || strength <= 0) return;
        auto& set = it->second;
        if (set.quiet < .06f) return;              // one event, one sound
        int n = static_cast<int>(set.takes.size()), take = 0;
        if (n > 1) {
            take = static_cast<int>(m_random() % (set.last < 0 ? n : n - 1));
            if (set.last >= 0 && take >= set.last) ++take;
        }
        set.last = take;
        set.quiet = 0;
        FMOD::Channel* ch = nullptr;
        if (system()->playSound(set.takes[take], nullptr, true, &ch) != FMOD_OK || !ch) return;
        ch->setVolume(std::min(1.f, strength * between(.9f, 1.f)) * volume());
        ch->setPitch(pitch * between(.96f, 1.04f));
        ch->setPaused(false);
    }

    void tick(float dt) { for (auto& [name, set] : m_sets) set.quiet += dt; }

    // speed is 0..1. Slow rolling is smooth park concrete, speed brings in the rougher street.
    void update(float dt, bool rolling, bool manual, bool grinding, bool sliding, float speed) {
        tick(dt);
        speed = std::clamp(speed, 0.f, 1.f);
        float roll = rolling && speed > .03f ? (.14f + .6f * std::pow(speed, .8f)) * (manual ? .6f : 1.f) : 0;
        float blend = std::clamp((speed - .25f) / .55f, 0.f, 1.f) * 1.5707963f;
        float pitch = (.88f + .2f * speed) * (manual ? 1.06f : 1.f);
        run(m_slow, roll * std::cos(blend), pitch, dt);
        run(m_fast, roll > 0 ? roll * std::sin(blend) : 0, pitch, dt);

        if (grinding && !m_wasGrinding) play(sliding ? "slidein" : "clank", .7f + .3f * speed);
        else if (!grinding && m_wasGrinding && !m_wasSliding) play("drop", .8f);
        m_wasGrinding = grinding;
        m_wasSliding = sliding;
        float scrape = grinding ? .62f + .38f * speed : 0;
        run(m_grind, sliding ? 0 : scrape, .93f + .12f * speed, dt);
        run(m_slide, sliding ? scrape : 0, .93f + .12f * speed, dt);
    }
    void stopLoops() {
        for (auto loop : {&m_slow, &m_fast, &m_grind, &m_slide}) stop(*loop);
        m_wasGrinding = false;
    }
    SkateSound(SkateSound const&) = delete;
    SkateSound& operator=(SkateSound const&) = delete;
    ~SkateSound() {
        stopLoops();
        for (auto& [name, set] : m_sets) for (auto sound : set.takes) sound->release();
        for (auto& [name, sound] : m_loopSounds) if (sound) sound->release();
    }
};
