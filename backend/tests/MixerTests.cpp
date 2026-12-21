#include "dsp/Mixer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using CAM::DSP::Mixer;

namespace {
    // values well under the knee, so soft clipping leaves them alone and sums can be compared exactly
    constexpr float kStep = Mixer::kSoftClipKnee / 8.0F;

    std::shared_ptr<const std::vector<float>> sound(std::vector<float> samples) {
        return std::make_shared<const std::vector<float>>(std::move(samples));
    }

    Mixer make_mixer(std::vector<float> samples, float gain = Mixer::kDefaultGain) {
        auto mixer = Mixer::create({.samples_ = sound(std::move(samples)), .gain_ = gain});
        REQUIRE(mixer);
        return std::move(*mixer);
    }
}

TEST_CASE("The sound is added to the frame at the gain", "[Mixer]") {
    constexpr float kGain = 0.5F;
    auto mixer = make_mixer({kStep, -kStep, 2.0F * kStep}, kGain);

    std::vector<float> frame = {kStep, kStep, kStep};
    mixer.process(frame);
    const std::vector<float> expected = {kStep + (kGain * kStep), kStep - (kGain * kStep), kStep + (kGain * 2.0F * kStep)};
    for (size_t i = 0; i < frame.size(); ++i) {
        CHECK_THAT(frame[i], WithinAbs(expected[i], 1e-7));
    }
}

TEST_CASE("The sound loops back to its start", "[Mixer]") {
    const std::vector<float> sound = {kStep, 2.0F * kStep, 3.0F * kStep};

    SECTION("within a frame longer than the sound") {
        auto mixer = make_mixer(sound);
        std::vector<float> frame((sound.size() * 2) + 1, 0.0F);
        mixer.process(frame);
        CHECK(frame == std::vector<float>{kStep, 2.0F * kStep, 3.0F * kStep, kStep, 2.0F * kStep, 3.0F * kStep, kStep});
    }

    SECTION("across frames, carrying on where the last one stopped") {
        auto mixer = make_mixer(sound);
        std::vector<float> first(2, 0.0F);
        std::vector<float> second(2, 0.0F);
        mixer.process(first);
        mixer.process(second);
        CHECK(first == std::vector<float>{kStep, 2.0F * kStep});
        CHECK(second == std::vector<float>{3.0F * kStep, kStep});
    }

    SECTION("a single-sample sound") {
        auto mixer = make_mixer({kStep});
        std::vector<float> frame(3, 0.0F);
        mixer.process(frame);
        CHECK(frame == std::vector<float>(3, kStep));
    }
}

TEST_CASE("reset starts the sound over", "[Mixer]") {
    auto mixer = make_mixer({kStep, 2.0F * kStep, 3.0F * kStep});
    std::vector<float> frame(2, 0.0F);
    mixer.process(frame);

    mixer.reset();
    std::vector<float> after(1, 0.0F);
    mixer.process(after);
    CHECK(after.front() == kStep);
}

TEST_CASE("A gain of 0 leaves the frame as it was", "[Mixer]") {
    auto mixer = make_mixer({kStep}, 0.0F);
    std::vector<float> frame = {kStep, -kStep};
    mixer.process(frame);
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
    auto mixer = make_mixer({1.0F, -1.0F});
    std::vector<float> frame = {0.9F, -0.9F};
    mixer.process(frame);
    CHECK(frame == std::vector<float>{Mixer::soft_clip(1.9F), Mixer::soft_clip(-1.9F)});
    CHECK(std::abs(frame.front()) <= 1.0F);
    CHECK(std::abs(frame.back()) <= 1.0F);
}

TEST_CASE("Settings a mixer can't be built with are rejected", "[Mixer]") {
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();

    CHECK_FALSE(Mixer::create({}));
    CHECK_FALSE(Mixer::create({.samples_ = sound({})}));
    CHECK_FALSE(Mixer::create({.samples_ = sound({kStep, kNan})}));
    CHECK_FALSE(Mixer::create({.samples_ = sound({kInf})}));
    CHECK_FALSE(Mixer::create({.samples_ = sound({kStep}), .gain_ = -1.0F}));
    CHECK_FALSE(Mixer::create({.samples_ = sound({kStep}), .gain_ = kNan}));
    CHECK_FALSE(Mixer::create({.samples_ = sound({kStep}), .gain_ = kInf}));

    const auto mixer = Mixer::create({});
    REQUIRE_FALSE(mixer);
    CHECK_FALSE(mixer.error().empty());
}

TEST_CASE("Mixers share the sound they're built from instead of copying it", "[Mixer]") {
    const auto shared = sound({kStep, 2.0F * kStep});
    auto first = Mixer::create({.samples_ = shared});
    auto second = Mixer::create({.samples_ = shared});
    REQUIRE(first);
    REQUIRE(second);
    // the test's own pointer plus one in each mixer
    CHECK(shared.use_count() == 3);

    std::vector<float> frame(2, 0.0F);
    first->process(frame);
    CHECK(frame == *shared);
}
