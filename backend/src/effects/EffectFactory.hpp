#pragma once

#include <concepts>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "effects/AdaptiveAgc.hpp"
#include "effects/Agc.hpp"
#include "effects/Effect.hpp"
#include "effects/Mixer.hpp"
#include "effects/PitchShift.hpp"

namespace CAM::Effects {

    // the effects make_effect can build
    enum class EffectType : std::uint8_t {
        kAgc,
        kAdaptiveAgc,
        kMixer,
        kPitchShift,
    };

    // one Settings struct per effect. which one it holds picks the effect
    using EffectSettings = std::variant<Agc::Settings, AdaptiveAgc::Settings, Mixer::Settings, PitchShift::Settings>;

    // the one place effects are built, so their owners don't depend on how each one is constructed.
    // it allocates, so call it off the RTP thread. fails if the effect can't be built with these settings
    [[nodiscard]] std::expected<std::unique_ptr<Effect>, std::string> make_effect(const EffectSettings& settings);

    // the effect with its default settings. fails on a value outside EffectType. kMixer has no sounds, so it plays
    // nothing
    [[nodiscard]] std::expected<std::unique_ptr<Effect>, std::string> make_effect(EffectType type);

    // make_effect for an owner that needs the effect's own controls, like AdaptiveAgc::set_level(): built the same
    // way, but handed back as that effect
    template <typename EffectT>
        requires std::derived_from<EffectT, Effect> && std::constructible_from<EffectSettings, typename EffectT::Settings>
    [[nodiscard]] std::expected<std::unique_ptr<EffectT>, std::string>
    make_effect_as(const typename EffectT::Settings& settings) {
        auto effect = make_effect(EffectSettings{settings});
        if (!effect) {
            return std::unexpected(std::move(effect.error()));
        }
        // the settings picked the effect, so this only fails if build() made a different one
        if (dynamic_cast<EffectT*>(effect->get()) == nullptr) {
            return std::unexpected("make_effect_as: the settings built a different effect");
        }
        return std::unique_ptr<EffectT>(dynamic_cast<EffectT*>(effect->release()));
    }

} // namespace CAM::Effects
