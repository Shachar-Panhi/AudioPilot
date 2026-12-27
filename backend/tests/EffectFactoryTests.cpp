#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"
#include "effects/AdaptiveAgc.hpp"
#include "effects/Agc.hpp"
#include "effects/Effect.hpp"
#include "effects/EffectFactory.hpp"
#include "effects/Mixer.hpp"
#include "effects/MixingSampleLoader.hpp"
#include "effects/PitchShift.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using CAM::Audio::rms;
using CAM::Effects::AdaptiveAgc;
using CAM::Effects::Agc;
using CAM::Effects::Effect;
using CAM::Effects::EffectSettings;
using CAM::Effects::EffectType;
using CAM::Effects::make_effect;
using CAM::Effects::make_effect_as;
using CAM::Effects::Mixer;
using CAM::Effects::MixingSamples;
using CAM::Effects::PitchShift;

namespace {
    constexpr auto kFrameSize = static_cast<size_t>(CAM::Audio::OpusTranscoder::kFrameSize);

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

    // the sounds a mixer can play: just "rain"
    std::shared_ptr<const MixingSamples> rain(const std::vector<float>& sound) {
        auto samples = std::make_shared<MixingSamples>();
        samples->sounds_.emplace("rain", std::make_shared<const std::vector<float>>(sound));
        return samples;
    }
}

TEST_CASE("Each effect type builds that effect with its default settings", "[EffectFactory]") {
    auto agc = build(EffectType::kAgc);
    CHECK(as<Agc>(*agc).target_rms() == Agc::Settings{}.target_rms_);

    auto adaptive_agc = build(EffectType::kAdaptiveAgc);
    CHECK(as<AdaptiveAgc>(*adaptive_agc).target_rms() == AdaptiveAgc::Settings{}.target_rms_);

    auto pitch_shift = build(EffectType::kPitchShift);
    CHECK(as<PitchShift>(*pitch_shift).semitones() == PitchShift::Settings{}.semitones_);

    // with no sounds, so it has none to play
    auto mixer = build(EffectType::kMixer);
    CHECK(as<Mixer>(*mixer).gain() == Mixer::Settings{}.gain_);
    CHECK_FALSE(as<Mixer>(*mixer).set_sound("rain"));
}

TEST_CASE("Settings build the effect they belong to, with those settings", "[EffectFactory]") {
    auto agc = build(Agc::Settings{.target_rms_ = Agc::kDefaultTargetRms / 2.0F});
    CHECK(as<Agc>(*agc).target_rms() == Agc::kDefaultTargetRms / 2.0F);

    auto adaptive_agc = build(AdaptiveAgc::Settings{.target_rms_ = AdaptiveAgc::kMaxTargetRms});
    CHECK(as<AdaptiveAgc>(*adaptive_agc).target_rms() == AdaptiveAgc::kMaxTargetRms);

    // the sounds arrive too: picked and mixed into silence, one comes out as is
    const std::vector<float> sound = {0.1F, -0.1F};
    auto mixer = build(Mixer::Settings{.sounds_ = rain(sound), .gain_ = 1.0F});
    REQUIRE(as<Mixer>(*mixer).set_sound("rain"));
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

    // and Mixer::create's
    const auto mixer = make_effect(Mixer::Settings{.sounds_ = rain({0.1F}), .gain_ = kNan});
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

    // and set_sound(), which picks the sound while it runs
    auto mixer = make_effect_as<Mixer>({.sounds_ = rain({0.1F, -0.1F}), .gain_ = 0.5F});
    REQUIRE(mixer);
    CHECK((*mixer)->gain() == 0.5F);
    CHECK((*mixer)->set_sound("rain"));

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

    const auto mixer = make_effect_as<Mixer>({.gain_ = -1.0F});
    REQUIRE_FALSE(mixer);
    CHECK(mixer.error() == make_effect(Mixer::Settings{.gain_ = -1.0F}).error());

    const auto pitch_shift = make_effect_as<PitchShift>({.semitones_ = -PitchShift::kMaxSemitones - 1});
    REQUIRE_FALSE(pitch_shift);
    CHECK(pitch_shift.error() == make_effect(PitchShift::Settings{.semitones_ = -PitchShift::kMaxSemitones - 1}).error());
}
