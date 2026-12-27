#include "commands/CommandParser.hpp"
#include "commands/CommandRouter.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <format>
#include <string>
#include <string_view>
#include <variant>

using CAM::Commands::CommandParser;
using CAM::Commands::CommandRouter;
using CAM::Commands::EffectCommand;
using CAM::Commands::ResetEffects;
using CAM::Commands::SetAgc;
using CAM::Commands::SetMixing;
using CAM::Commands::SetPitch;

namespace {
    // what CommandParser makes of a spoken form, so these tests follow its output instead of a copy of it
    std::string canonical(const std::string& transcript) {
        const auto command = CommandParser::parse(transcript);
        REQUIRE(command.has_value());
        return command.value_or("");
    }
}

TEST_CASE("Every AGC level is routed", "[CommandRouter]") {
    for (int level = 0; level <= CommandParser::kMaxAgc; ++level) {
        CAPTURE(level);
        CHECK(CommandRouter::route(canonical(std::format(" AGC {}.", level))) == EffectCommand{SetAgc{.level_ = level}});
    }
}

TEST_CASE("Every pitch offset is routed", "[CommandRouter]") {
    CHECK(CommandRouter::route(canonical(" Pitch 0.")) == EffectCommand{SetPitch{.semitones_ = 0}});
    for (int offset = 1; offset <= CommandParser::kMaxPitch; ++offset) {
        CAPTURE(offset);
        CHECK(CommandRouter::route(canonical(std::format(" Pitch plus {}.", offset))) ==
              EffectCommand{SetPitch{.semitones_ = offset}});
        CHECK(CommandRouter::route(canonical(std::format(" Pitch minus {}.", offset))) ==
              EffectCommand{SetPitch{.semitones_ = -offset}});
    }
}

TEST_CASE("Every mixing object is routed", "[CommandRouter]") {
    for (const auto object : CommandParser::kMixingObjects) {
        CAPTURE(object);
        CHECK(CommandRouter::route(canonical(std::format(" Mixing {}.", object))) ==
              EffectCommand{SetMixing{.object_ = object}});
    }
}

TEST_CASE("Reset is routed", "[CommandRouter]") {
    CHECK(CommandRouter::route(canonical(" Effect reset.")) == EffectCommand{ResetEffects{}});
}

TEST_CASE("The mixing object outlives the command it came from", "[CommandRouter]") {
    std::string command = "mixing rain";
    const auto routed = CommandRouter::route(command);
    command.assign(command.size(), 'x');

    const auto* mixing = routed ? std::get_if<SetMixing>(&*routed) : nullptr;
    REQUIRE(mixing != nullptr);
    CHECK(mixing->object_ == "rain");
}

TEST_CASE("Anything that isn't a canonical command is rejected", "[CommandRouter]") {
    const auto command = GENERATE(as<std::string>{},
        "", " ", "reset now", " reset", "Reset", "resets",
        "agc", "agc ", "agc -1", std::format("agc {}", CommandParser::kMaxAgc + 1), "agc 05", "agc five", "agc 5 6",
        "agc 5.", "AGC 5", "agc  5", "agc 99999999999",
        "pitch", "pitch 3", "pitch +0", "pitch -0", "pitch 00", "pitch --3", "pitch +-3", "pitch + 3",
        std::format("pitch +{}", CommandParser::kMaxPitch + 1), std::format("pitch -{}", CommandParser::kMaxPitch + 1),
        "mixing", "mixing ", "mixing piano", "mixing Rain", "mixing rain ", "mixing rain wind", "mix rain",
        "volume 5");
    CAPTURE(command);
    CHECK_FALSE(CommandRouter::route(command).has_value());
}
