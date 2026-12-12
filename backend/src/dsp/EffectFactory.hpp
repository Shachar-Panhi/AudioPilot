#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <variant>

#include "dsp/AdaptiveAgc.hpp"
#include "dsp/Agc.hpp"
#include "dsp/Effect.hpp"
#include "dsp/Mixer.hpp"

namespace CAM::DSP {

    // the effects make_effect can build
    enum class EffectType : std::uint8_t {
        kAgc,
        kAdaptiveAgc,
        kMixer,
    };

    // one Settings struct per effect. which one it holds picks the effect
    using EffectSettings = std::variant<Agc::Settings, AdaptiveAgc::Settings, Mixer::Settings>;

    // the one place effects are built, so their owners don't depend on how each one is constructed.
    // it allocates, so call it off the RTP thread. fails if the effect can't be built with these settings
    [[nodiscard]] std::expected<std::unique_ptr<Effect>, std::string> make_effect(const EffectSettings& settings);

    // the effect with its default settings. fails on a value outside EffectType, and for kMixer, which has no
    // default sound
    [[nodiscard]] std::expected<std::unique_ptr<Effect>, std::string> make_effect(EffectType type);

} // namespace CAM::DSP
