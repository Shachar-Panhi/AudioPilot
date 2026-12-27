#pragma once

#include <optional>
#include <string_view>
#include <variant>

namespace CAM::Commands {

    // what a voice command does. each one changes only how the speaker hears their partner
    struct SetAgc {
        int level_; // 0 turns it off
        bool operator==(const SetAgc&) const = default;
    };
    struct SetPitch {
        int semitones_; // 0 turns it off
        bool operator==(const SetPitch&) const = default;
    };
    struct SetMixing {
        std::string_view object_; // points into CommandParser::kMixingObjects, so it outlives the command
        bool operator==(const SetMixing&) const = default;
    };
    struct ResetEffects {
        bool operator==(const ResetEffects&) const = default;
    };

    using EffectCommand = std::variant<SetAgc, SetPitch, SetMixing, ResetEffects>;

    // turns a canonical command from CommandParser into what it does. every command goes to the speaker's incoming
    // pipeline, which Bridge::incoming_pipeline() picks
    class CommandRouter {
    public:
        // nullopt for anything that isn't exactly a form CommandParser::parse() returns
        static std::optional<EffectCommand> route(std::string_view command);
    };

}
