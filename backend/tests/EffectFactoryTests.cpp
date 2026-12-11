#include "api/OpusTranscoder.hpp"
#include "dsp/AdaptiveAgc.hpp"
#include "dsp/Agc.hpp"
#include "dsp/AudioMetrics.hpp"
#include "dsp/Effect.hpp"
#include "dsp/EffectFactory.hpp"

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
}

TEST_CASE("Settings build the effect they belong to, with those settings", "[EffectFactory]") {
    auto agc = build(Agc::Settings{.target_rms_ = Agc::kDefaultTargetRms / 2.0F});
    CHECK(as<Agc>(*agc).target_rms() == Agc::kDefaultTargetRms / 2.0F);

    auto adaptive_agc = build(AdaptiveAgc::Settings{.target_rms_ = AdaptiveAgc::kMaxTargetRms});
    CHECK(as<AdaptiveAgc>(*adaptive_agc).target_rms() == AdaptiveAgc::kMaxTargetRms);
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
}
