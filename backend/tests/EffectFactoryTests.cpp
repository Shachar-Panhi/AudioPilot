#include "api/OpusTranscoder.hpp"
#include "dsp/AdaptiveAgc.hpp"
#include "dsp/Agc.hpp"
#include "dsp/AudioMetrics.hpp"
#include "dsp/Effect.hpp"
#include "dsp/EffectFactory.hpp"
#include "dsp/Mixer.hpp"
#include "dsp/PitchShift.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using CAM::DSP::AdaptiveAgc;
using CAM::DSP::Agc;
using CAM::DSP::Effect;
using CAM::DSP::EffectSettings;
using CAM::DSP::EffectType;
using CAM::DSP::make_effect;
using CAM::DSP::make_effect_as;
using CAM::DSP::Mixer;
using CAM::DSP::PitchShift;
using CAM::DSP::rms;

namespace {
    constexpr auto kFrameSize = static_cast<size_t>(CAM::API::OpusTranscoder::kFrameSize);

    template <typename Settings>
    std::unique_ptr<Effect> build(const Settings& settings) {
        auto effect = make_effect(EffectSettings{settings});
        REQUIRE(effect);
        return std::move(*effect);
    }

    std::unique_ptr<Effect> build(EffectType type) {
        auto effect = make_effect(type);
        REQUIRE(effect);
        return std::move(*effect);
    }

    // the concrete effect behind the base pointer, or a failed test if it's another one
    template <typename Concrete>
    Concrete& as(Effect& effect) {
        auto* concrete = dynamic_cast<Concrete*>(&effect);
        REQUIRE(concrete != nullptr);
        return *concrete;
    }
}

TEST_CASE("Each effect type builds that effect with its default settings", "[EffectFactory]") {
    auto agc = build(EffectType::kAgc);
    CHECK(as<Agc>(*agc).target_rms() == Agc::Settings{}.target_rms_);

    auto adaptive_agc = build(EffectType::kAdaptiveAgc);
    CHECK(as<AdaptiveAgc>(*adaptive_agc).target_rms() == AdaptiveAgc::Settings{}.target_rms_);

    auto pitch_shift = build(EffectType::kPitchShift);
    CHECK(as<PitchShift>(*pitch_shift).semitones() == PitchShift::Settings{}.semitones_);
}

TEST_CASE("Settings build the effect they belong to, with those settings", "[EffectFactory]") {
    auto agc = build(Agc::Settings{.target_rms_ = Agc::kDefaultTargetRms / 2.0F});
    CHECK(as<Agc>(*agc).target_rms() == Agc::kDefaultTargetRms / 2.0F);

    auto adaptive_agc = build(AdaptiveAgc::Settings{.target_rms_ = AdaptiveAgc::kMaxTargetRms});
    CHECK(as<AdaptiveAgc>(*adaptive_agc).target_rms() == AdaptiveAgc::kMaxTargetRms);

    // the sound arrives too: mixed into silence, it comes out as is
    const std::vector<float> sound = {0.1F, -0.1F};
    auto mixer = build(Mixer::Settings{.samples_ = std::make_shared<const std::vector<float>>(sound), .gain_ = 1.0F});
    std::vector<float> frame(sound.size(), 0.0F);
    mixer->process(frame);
    CHECK(frame == sound);

    auto pitch_shift = build(PitchShift::Settings{.semitones_ = -PitchShift::kMaxSemitones});
    CHECK(as<PitchShift>(*pitch_shift).semitones() == -PitchShift::kMaxSemitones);
}

TEST_CASE("A built effect processes audio through the Effect interface", "[EffectFactory]") {
    // a target other than the default shows the settings reached the effect
    constexpr float kTarget = Agc::kDefaultTargetRms * 2.0F;
    constexpr float kLevel = kTarget / 4.0F;
    static_assert(kTarget / kLevel <= Agc::kMaxGain);

    auto effect = build(Agc::Settings{.target_rms_ = kTarget});
    std::vector<float> frame(kFrameSize, kLevel);
    effect->process(frame);
    CHECK_THAT(rms(frame), WithinRel(kTarget, 1e-5F));
}

TEST_CASE("Settings an effect can't be built with are rejected", "[EffectFactory]") {
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();

    const auto agc = make_effect(Agc::Settings{.target_rms_ = kNan});
    REQUIRE_FALSE(agc);
    CHECK_FALSE(agc.error().empty());

    // AdaptiveAgc::create's own error comes back
    const auto adaptive_agc = make_effect(AdaptiveAgc::Settings{.attack_ms_ = -1.0F});
    REQUIRE_FALSE(adaptive_agc);
    CHECK_FALSE(adaptive_agc.error().empty());

    // and Mixer::create's, including for EffectType::kMixer, whose default settings have no sound
    CHECK_FALSE(make_effect(Mixer::Settings{.samples_ = std::make_shared<const std::vector<float>>(1, 0.1F), .gain_ = kNan}));
    const auto mixer = make_effect(EffectType::kMixer);
    REQUIRE_FALSE(mixer);
    CHECK_FALSE(mixer.error().empty());

    // and PitchShift::create's, for a shift beyond the command's range
    const auto pitch_shift = make_effect(PitchShift::Settings{.semitones_ = PitchShift::kMaxSemitones + 1});
    REQUIRE_FALSE(pitch_shift);
    CHECK_FALSE(pitch_shift.error().empty());
}

TEST_CASE("make_effect_as hands the effect back as itself, with its settings and its own controls", "[EffectFactory]") {
    auto adaptive_agc = make_effect_as<AdaptiveAgc>({.target_rms_ = AdaptiveAgc::kMaxTargetRms});
    REQUIRE(adaptive_agc);
    std::unique_ptr<AdaptiveAgc>& agc = *adaptive_agc;
    CHECK(agc->target_rms() == AdaptiveAgc::kMaxTargetRms);
    // set_level() isn't part of Effect, which is why the owner needs the AGC itself
    agc->set_level(0);
    CHECK(agc->strength() == 0.0F);

    auto simple_agc = make_effect_as<Agc>({.target_rms_ = Agc::kDefaultTargetRms / 2.0F});
    REQUIRE(simple_agc);
    CHECK((*simple_agc)->target_rms() == Agc::kDefaultTargetRms / 2.0F);

    const std::vector<float> sound = {0.1F, -0.1F};
    auto mixer = make_effect_as<Mixer>({.samples_ = std::make_shared<const std::vector<float>>(sound), .gain_ = 0.5F});
    REQUIRE(mixer);
    CHECK((*mixer)->gain() == 0.5F);

    // set_semitones() isn't part of Effect either: the owner changes the shift while it runs
    auto pitch_shift = make_effect_as<PitchShift>({.semitones_ = 3});
    REQUIRE(pitch_shift);
    std::unique_ptr<PitchShift>& shift = *pitch_shift;
    CHECK(shift->semitones() == 3);
    shift->set_semitones(-3);
    CHECK(shift->semitones() == -3);
}

TEST_CASE("make_effect_as passes on why an effect can't be built", "[EffectFactory]") {
    const auto adaptive_agc = make_effect_as<AdaptiveAgc>({.target_rms_ = std::numeric_limits<float>::quiet_NaN()});
    REQUIRE_FALSE(adaptive_agc);
    CHECK(adaptive_agc.error() == make_effect(AdaptiveAgc::Settings{.target_rms_ = std::numeric_limits<float>::quiet_NaN()}).error());

    const auto mixer = make_effect_as<Mixer>({});
    REQUIRE_FALSE(mixer);
    CHECK_FALSE(mixer.error().empty());

    const auto pitch_shift = make_effect_as<PitchShift>({.semitones_ = -PitchShift::kMaxSemitones - 1});
    REQUIRE_FALSE(pitch_shift);
    CHECK(pitch_shift.error() == make_effect(PitchShift::Settings{.semitones_ = -PitchShift::kMaxSemitones - 1}).error());
}
