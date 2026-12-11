#include "EffectFactory.hpp"

#include <cmath>
#include <string>
#include <utility>

namespace CAM::DSP {

    namespace {
        using EffectResult = std::expected<std::unique_ptr<Effect>, std::string>;

        EffectResult build(const Agc::Settings& settings) {
            // Agc's constructor has no error path, and a NaN target would turn every frame into NaN
            if (std::isnan(settings.target_rms_)) {
                return std::unexpected("Agc: the target is NaN");
            }
            return std::make_unique<Agc>(settings.target_rms_);
        }

        EffectResult build(const AdaptiveAgc::Settings& settings) {
            return AdaptiveAgc::create(settings);
        }
    } // namespace

    EffectResult make_effect(const EffectSettings& settings) {
        return std::visit([](const auto& effect_settings) { return build(effect_settings); }, settings);
    }

    EffectResult make_effect(EffectType type) {
        switch (type) {
            case EffectType::kAgc: return make_effect(Agc::Settings{});
            case EffectType::kAdaptiveAgc: return make_effect(AdaptiveAgc::Settings{});
        }
        return std::unexpected("unknown effect type " + std::to_string(std::to_underlying(type)));
    }

} // namespace CAM::DSP
