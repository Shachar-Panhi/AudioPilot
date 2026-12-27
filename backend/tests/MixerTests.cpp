#include "effects/Mixer.hpp"
#include "effects/MixingSampleLoader.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using CAM::Effects::Mixer;
using CAM::Effects::MixingSamples;

namespace {
    // values well under the knee, so soft clipping leaves them alone and sums can be compared exactly
    constexpr float kStep = Mixer::kSoftClipKnee / 8.0F;

    // any name works, the mixer only looks them up
    constexpr std::string_view kRain = "rain";
    constexpr std::string_view kWind = "wind";

    std::shared_ptr<const MixingSamples>
    make_sounds(std::initializer_list<std::pair<std::string_view, std::vector<float>>> sounds) {
        auto samples = std::make_shared<MixingSamples>();
        for (const auto& [name, sound] : sounds) {
            samples->sounds_.emplace(name, std::make_shared<const std::vector<float>>(sound));
        }
        return samples;
    }

    std::unique_ptr<Mixer> make_mixer(std::shared_ptr<const MixingSamples> sounds, float gain = Mixer::kDefaultGain) {
        auto mixer = Mixer::create({.sounds_ = std::move(sounds), .gain_ = gain});
        REQUIRE(mixer);
        return std::move(*mixer);
    }

    // a mixer that plays this one sound
    std::unique_ptr<Mixer> playing(std::vector<float> sound, float gain = Mixer::kDefaultGain) {
        auto mixer = make_mixer(make_sounds({{kRain, std::move(sound)}}), gain);
        REQUIRE(mixer->set_sound(kRain));
        return mixer;
    }

    // what the mixer adds to that many samples of silence
    std::vector<float> mixed(Mixer& mixer, size_t samples) {
        std::vector<float> frame(samples, 0.0F);
        mixer.process(frame);
        return frame;
    }
}

TEST_CASE("The sound is added to the frame at the gain", "[Mixer]") {
    constexpr float kGain = 0.5F;
    auto mixer = playing({kStep, -kStep, 2.0F * kStep}, kGain);

    std::vector<float> frame = {kStep, kStep, kStep};
    mixer->process(frame);
    const std::vector<float> expected = {kStep + (kGain * kStep), kStep - (kGain * kStep), kStep + (kGain * 2.0F * kStep)};
    for (size_t i = 0; i < frame.size(); ++i) {
        CHECK_THAT(frame[i], WithinAbs(expected[i], 1e-7));
    }
}

TEST_CASE("The sound loops back to its start", "[Mixer]") {
    const std::vector<float> sound = {kStep, 2.0F * kStep, 3.0F * kStep};

    SECTION("within a frame longer than the sound") {
        auto mixer = playing(sound);
        CHECK(mixed(*mixer, (sound.size() * 2) + 1) ==
              std::vector<float>{kStep, 2.0F * kStep, 3.0F * kStep, kStep, 2.0F * kStep, 3.0F * kStep, kStep});
    }

    SECTION("across frames, carrying on where the last one stopped") {
        auto mixer = playing(sound);
        CHECK(mixed(*mixer, 2) == std::vector<float>{kStep, 2.0F * kStep});
        CHECK(mixed(*mixer, 2) == std::vector<float>{3.0F * kStep, kStep});
    }

    SECTION("a single-sample sound") {
        auto mixer = playing({kStep});
        CHECK(mixed(*mixer, 3) == std::vector<float>(3, kStep));
    }
}

TEST_CASE("reset starts the sound over", "[Mixer]") {
    auto owner = playing({kStep, 2.0F * kStep, 3.0F * kStep});
    // through a reference: the unique_ptr has a reset() of its own
    Mixer& mixer = *owner;
    mixed(mixer, 2);

    mixer.reset();
    CHECK(mixed(mixer, 1).front() == kStep);
}

TEST_CASE("A gain of 0 leaves the frame as it was", "[Mixer]") {
    auto mixer = playing({kStep}, 0.0F);
    std::vector<float> frame = {kStep, -kStep};
    mixer->process(frame);
    CHECK(frame == std::vector<float>{kStep, -kStep});
}

TEST_CASE("soft_clip leaves samples up to the knee alone and bends louder ones toward ±1", "[Mixer]") {
    constexpr float kKnee = Mixer::kSoftClipKnee;

    SECTION("up to the knee nothing changes") {
        for (const float sample : {0.0F, kStep, kKnee, -kStep, -kKnee}) {
            CHECK(Mixer::soft_clip(sample) == sample);
        }
    }

    SECTION("past the knee it's lower, still rising, and never past 1") {
        float previous = kKnee;
        for (const float sample : {kKnee + 0.01F, 0.9F, 1.0F, 1.5F, 4.0F, 100.0F}) {
            CAPTURE(sample);
            const float clipped = Mixer::soft_clip(sample);
            CHECK(clipped < sample);
            CHECK(clipped >= previous);
            CHECK(clipped <= 1.0F);
            previous = clipped;
        }
        CHECK(Mixer::soft_clip(std::numeric_limits<float>::infinity()) == 1.0F);
    }

    SECTION("no corner at the knee: just past it, it still follows the input") {
        constexpr float kJustPast = kKnee + 0.001F;
        CHECK_THAT(Mixer::soft_clip(kJustPast), WithinAbs(kJustPast, 1e-5));
    }

    SECTION("negative samples are bent the same way") {
        for (const float sample : {0.9F, 1.5F, 100.0F}) {
            CHECK(Mixer::soft_clip(-sample) == -Mixer::soft_clip(sample));
        }
    }
}

TEST_CASE("Voice and sound that add up past full scale are soft clipped", "[Mixer]") {
    auto mixer = playing({1.0F, -1.0F});
    std::vector<float> frame = {0.9F, -0.9F};
    mixer->process(frame);
    CHECK(frame == std::vector<float>{Mixer::soft_clip(1.9F), Mixer::soft_clip(-1.9F)});
    CHECK(std::abs(frame.front()) <= 1.0F);
    CHECK(std::abs(frame.back()) <= 1.0F);
}

TEST_CASE("A gain a mixer can't be built with is rejected", "[Mixer]") {
    const auto sounds = make_sounds({{kRain, {kStep}}});
    CHECK_FALSE(Mixer::create({.sounds_ = sounds, .gain_ = -1.0F}));
    CHECK_FALSE(Mixer::create({.sounds_ = sounds, .gain_ = std::numeric_limits<float>::quiet_NaN()}));
    CHECK_FALSE(Mixer::create({.sounds_ = sounds, .gain_ = std::numeric_limits<float>::infinity()}));

    const auto mixer = Mixer::create({.sounds_ = sounds, .gain_ = -1.0F});
    REQUIRE_FALSE(mixer);
    CHECK_FALSE(mixer.error().empty());
}

TEST_CASE("A new mixer plays nothing until a sound is picked", "[Mixer]") {
    auto mixer = make_mixer(make_sounds({{kRain, {kStep}}}));
    std::vector<float> frame = {kStep, -kStep};
    mixer->process(frame);
    CHECK(frame == std::vector<float>{kStep, -kStep});
}

TEST_CASE("A mixer with no sounds plays nothing and refuses every sound", "[Mixer]") {
    for (const auto& sounds : {std::shared_ptr<const MixingSamples>{}, std::make_shared<const MixingSamples>()}) {
        auto mixer = make_mixer(sounds);
        const auto refused = mixer->set_sound(kRain);
        REQUIRE_FALSE(refused);
        CHECK_FALSE(refused.error().empty());
        CHECK(mixed(*mixer, 2) == std::vector<float>(2, 0.0F));
    }
}

TEST_CASE("set_sound plays the sound from its start, even the one already playing", "[Mixer]") {
    auto mixer = playing({kStep, 2.0F * kStep, 3.0F * kStep});
    mixed(*mixer, 2);

    REQUIRE(mixer->set_sound(kRain));
    CHECK(mixed(*mixer, 2) == std::vector<float>{kStep, 2.0F * kStep});
}

TEST_CASE("set_sound switches to the other sound at the next frame, from its start", "[Mixer]") {
    // further into the longer sound than the shorter one is long, so carrying on from there would read past its end
    auto mixer = make_mixer(make_sounds({{kRain, {kStep, kStep, kStep, kStep}}, {kWind, {2.0F * kStep, 3.0F * kStep}}}));
    REQUIRE(mixer->set_sound(kRain));
    mixed(*mixer, 3);

    REQUIRE(mixer->set_sound(kWind));
    CHECK(mixed(*mixer, 3) == std::vector<float>{2.0F * kStep, 3.0F * kStep, 2.0F * kStep});
}

TEST_CASE("stop plays nothing, and set_sound plays the sound again from its start", "[Mixer]") {
    auto mixer = playing({kStep, 2.0F * kStep, 3.0F * kStep});
    mixed(*mixer, 2);

    mixer->stop();
    CHECK(mixed(*mixer, 2) == std::vector<float>(2, 0.0F));

    REQUIRE(mixer->set_sound(kRain));
    CHECK(mixed(*mixer, 1).front() == kStep);
}

TEST_CASE("A sound that can't be played is refused, and the current one plays on", "[Mixer]") {
    auto samples = std::make_shared<MixingSamples>();
    samples->sounds_.emplace(kRain, std::make_shared<const std::vector<float>>(std::vector{kStep, 2.0F * kStep, 3.0F * kStep}));
    samples->sounds_.emplace("empty", std::make_shared<const std::vector<float>>());
    samples->sounds_.emplace("nan", std::make_shared<const std::vector<float>>(
                                        std::vector{kStep, std::numeric_limits<float>::quiet_NaN()}));
    samples->sounds_.emplace("infinite", std::make_shared<const std::vector<float>>(
                                             std::vector{std::numeric_limits<float>::infinity()}));
    samples->sounds_.emplace("null", nullptr);

    auto mixer = make_mixer(samples);
    REQUIRE(mixer->set_sound(kRain));
    REQUIRE(mixed(*mixer, 1).front() == kStep);

    for (const std::string_view name : {"empty", "nan", "infinite", "null", "missing"}) {
        CAPTURE(name);
        const auto refused = mixer->set_sound(name);
        REQUIRE_FALSE(refused);
        CHECK_FALSE(refused.error().empty());
    }
    CHECK(mixed(*mixer, 2) == std::vector<float>{2.0F * kStep, 3.0F * kStep});
}

TEST_CASE("While paused the frame is left alone and the sound waits where it was", "[Mixer]") {
    auto mixer = playing({kStep, 2.0F * kStep, 3.0F * kStep});
    mixed(*mixer, 1);

    mixer->set_paused(true);
    std::vector<float> frame = {kStep, -kStep};
    mixer->process(frame);
    CHECK(frame == std::vector<float>{kStep, -kStep});

    SECTION("it carries on from the same spot") {
        mixer->set_paused(false);
        CHECK(mixed(*mixer, 1).front() == 2.0F * kStep);
    }

    SECTION("a sound picked while paused starts from its beginning") {
        REQUIRE(mixer->set_sound(kRain));
        mixed(*mixer, 1);
        mixer->set_paused(false);
        CHECK(mixed(*mixer, 1).front() == kStep);
    }
}

TEST_CASE("Mixers share the sounds they're built from instead of copying them", "[Mixer]") {
    const auto sounds = make_sounds({{kRain, {kStep, 2.0F * kStep}}});
    auto first = make_mixer(sounds);
    auto second = make_mixer(sounds);
    // the test's own pointer plus one in each mixer, and the sound itself is still only held by the sounds
    CHECK(sounds.use_count() == 3);
    CHECK(sounds->sounds_.at(kRain).use_count() == 1);

    REQUIRE(first->set_sound(kRain));
    CHECK(mixed(*first, 2) == *sounds->sounds_.at(kRain));
}

TEST_CASE("The sound can change from another thread while frames are processed", "[Mixer]") {
    // run under the TSan preset to check for data races, and the ASan one for a sound read past its end. here it
    // checks every frame still comes out valid
    auto owner = make_mixer(make_sounds({{kRain, std::vector<float>(7, kStep)}, {kWind, std::vector<float>(3, -kStep)}}));
    Mixer& mixer = *owner;
    bool valid = true;
    int refused = 0; // read only after the controller is joined
    {
        const std::jthread controller([&mixer, &refused](const std::stop_token& stop) {
            for (size_t step = 0; !stop.stop_requested(); ++step) {
                switch (step % 4) {
                    case 0: refused += mixer.set_sound(kRain) ? 0 : 1; break;
                    case 1: refused += mixer.set_sound(kWind) ? 0 : 1; break;
                    case 2: mixer.reset(); break;
                    default: mixer.stop(); break;
                }
            }
        });
        for (int frame = 0; frame < 10'000; ++frame) {
            const auto heard = mixed(mixer, 5);
            valid = valid && std::ranges::all_of(heard, [](float sample) {
                        return sample == 0.0F || std::abs(sample) == kStep;
                    });
        }
    }
    CHECK(refused == 0);
    CHECK(valid);
}
