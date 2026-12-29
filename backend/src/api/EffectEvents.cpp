#include "EffectEvents.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace CAM::API {
    namespace {
        // was_set is whether the command was about this effect. parameter is the name its value is saved under
        template <typename Value>
        void add_event(std::vector<Storage::EffectEvent>& events, Storage::EffectType type, const char* parameter,
                       bool was_set, const std::optional<Value>& before, const std::optional<Value>& after) {
            if (after && was_set) {
                events.push_back({.type_ = type,
                                  .action_ = before ? Storage::EffectAction::kUpdate : Storage::EffectAction::kEnable,
                                  .parameters_ = {{parameter, *after}}});
            } else if (before && !after) {
                events.push_back({.type_ = type, .action_ = Storage::EffectAction::kDisable, .parameters_ = {}});
            }
        }
    }

    std::vector<Storage::EffectEvent> effect_events(const Commands::EffectCommand& command,
                                                    const Call::EffectState& before,
                                                    const Call::CommandResult& result) {
        std::vector<Storage::EffectEvent> events;
        if (result.refusal_) {
            return events;
        }

        const auto& after = result.effects_;
        const auto to_string = [](std::string_view object) { return std::string(object); };
        add_event(events, Storage::EffectType::kAgc, "level", std::holds_alternative<Commands::SetAgc>(command),
                  before.agc_, after.agc_);
        add_event(events, Storage::EffectType::kPitchShift, "semitones",
                  std::holds_alternative<Commands::SetPitch>(command), before.pitch_, after.pitch_);
        add_event(events, Storage::EffectType::kMixing, "object", std::holds_alternative<Commands::SetMixing>(command),
                  before.mixing_.transform(to_string), after.mixing_.transform(to_string));
        return events;
    }

}
