#include "CommandRouter.hpp"
#include "CommandParser.hpp"

#include <algorithm>
#include <charconv>
#include <memory>

namespace CAM::Commands {

    namespace {
        // what follows the keyword, if the command starts with it
        std::optional<std::string_view> argument(std::string_view command, std::string_view keyword) {
            if (!command.starts_with(keyword)) {
                return std::nullopt;
            }
            return command.substr(keyword.size());
        }

        // digits only, written the way std::format writes them: no sign and no leading zeros
        std::optional<int> parse_number(std::string_view text) {
            const bool digits = !text.empty() && std::ranges::all_of(text, [](char letter) {
                return letter >= '0' && letter <= '9';
            });
            if (!digits || (text.size() > 1 && text.front() == '0')) {
                return std::nullopt;
            }

            // only digits are left, so the one way it can fail is a number too big for an int
            int value = 0;
            if (std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), value).ec != std::errc{}) {
                return std::nullopt;
            }
            return value;
        }

        std::optional<EffectCommand> route_agc(std::string_view level_text) {
            const auto level = parse_number(level_text);
            if (!level || *level > CommandParser::kMaxAgc) {
                return std::nullopt;
            }
            return SetAgc{.level_ = *level};
        }

        // "0", or a signed offset like "+3" and "-6"
        std::optional<EffectCommand> route_pitch(std::string_view offset_text) {
            if (offset_text == "0") {
                return SetPitch{.semitones_ = 0};
            }
            if (offset_text.empty() || (offset_text.front() != '+' && offset_text.front() != '-')) {
                return std::nullopt;
            }
            const auto offset = parse_number(offset_text.substr(1));
            if (!offset || *offset == 0 || *offset > CommandParser::kMaxPitch) {
                return std::nullopt;
            }
            return SetPitch{.semitones_ = offset_text.front() == '-' ? -*offset : *offset};
        }

        std::optional<EffectCommand> route_mixing(std::string_view object) {
            const auto* found = std::ranges::find(CommandParser::kMixingObjects, object);
            if (found == CommandParser::kMixingObjects.end()) {
                return std::nullopt;
            }
            return SetMixing{.object_ = *found};
        }
    }

    std::optional<EffectCommand> CommandRouter::route(std::string_view command) {
        if (command == "reset") {
            return ResetEffects{};
        }
        if (const auto level = argument(command, "agc ")) {
            return route_agc(*level);
        }
        if (const auto offset = argument(command, "pitch ")) {
            return route_pitch(*offset);
        }
        if (const auto object = argument(command, "mixing ")) {
            return route_mixing(*object);
        }
        return std::nullopt;
    }

}
