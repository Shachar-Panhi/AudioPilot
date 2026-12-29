#include "api/EffectEvents.hpp"
#include "commands/CommandParser.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

using CAM::API::effect_events;
using CAM::Call::CommandResult;
using CAM::Call::EffectState;
using CAM::Commands::CommandParser;
using CAM::Commands::EffectCommand;
using CAM::Commands::ResetEffects;
using CAM::Commands::SetAgc;
using CAM::Commands::SetMixing;
using CAM::Commands::SetPitch;
using CAM::Storage::EffectAction;
using CAM::Storage::EffectEvent;
using CAM::Storage::EffectParameters;
using CAM::Storage::EffectType;

namespace {
    constexpr auto kSound = CommandParser::kMixingObjects[0];
    constexpr auto kOtherSound = CommandParser::kMixingObjects[1];

    // one effect with two values it can have
    struct Example {
        EffectType type_;
        EffectCommand set_;
        EffectState on_;
        EffectParameters parameters_;
        EffectState on_before_; // with the other value
    };

    std::vector<Example> examples() {
        return {{.type_ = EffectType::kAgc,
                 .set_ = SetAgc{.level_ = 50},
                 .on_ = {.agc_ = 50},
                 .parameters_ = {{"level", 50}},
                 .on_before_ = {.agc_ = 10}},
                {.type_ = EffectType::kPitchShift,
                 .set_ = SetPitch{.semitones_ = -6},
                 .on_ = {.pitch_ = -6},
                 .parameters_ = {{"semitones", -6}},
                 .on_before_ = {.pitch_ = 3}},
                {.type_ = EffectType::kMixing,
                 .set_ = SetMixing{.object_ = kSound},
                 .on_ = {.mixing_ = kSound},
                 .parameters_ = {{"object", std::string(kSound)}},
                 .on_before_ = {.mixing_ = kOtherSound}}};
    }

    CommandResult applied(EffectState effects) {
        return {.effects_ = effects, .refusal_ = std::nullopt};
    }

    const EffectState kAllOn{.agc_ = 50, .pitch_ = -6, .mixing_ = kSound};
}

TEST_CASE("Turning on an effect that was off enables it", "[EffectEvents]") {
    const auto example = GENERATE(from_range(examples()));

    CHECK(effect_events(example.set_, {}, applied(example.on_)) ==
          std::vector<EffectEvent>{
              {.type_ = example.type_, .action_ = EffectAction::kEnable, .parameters_ = example.parameters_}});
}

TEST_CASE("Changing an effect that was on updates it, also to the same value", "[EffectEvents]") {
    const auto example = GENERATE(from_range(examples()));
    const auto before = GENERATE_COPY(example.on_before_, example.on_);

    CHECK(effect_events(example.set_, before, applied(example.on_)) ==
          std::vector<EffectEvent>{
              {.type_ = example.type_, .action_ = EffectAction::kUpdate, .parameters_ = example.parameters_}});
}

TEST_CASE("Setting an effect to 0 disables it, or does nothing if it was off", "[EffectEvents]") {
    const auto [type, turn_off, was_on] = GENERATE(table<EffectType, EffectCommand, EffectState>(
        {{EffectType::kAgc, SetAgc{.level_ = 0}, EffectState{.agc_ = 50}},
         {EffectType::kPitchShift, SetPitch{.semitones_ = 0}, EffectState{.pitch_ = -6}}}));

    CHECK(effect_events(turn_off, was_on, applied({})) ==
          std::vector<EffectEvent>{{.type_ = type, .action_ = EffectAction::kDisable, .parameters_ = {}}});
    CHECK(effect_events(turn_off, {}, applied({})).empty());
}

TEST_CASE("Reset disables each effect that was on", "[EffectEvents]") {
    SECTION("all of them") {
        const auto events = effect_events(ResetEffects{}, kAllOn, applied({}));
        CHECK(events == std::vector<EffectEvent>{
                            {.type_ = EffectType::kAgc, .action_ = EffectAction::kDisable, .parameters_ = {}},
                            {.type_ = EffectType::kPitchShift, .action_ = EffectAction::kDisable, .parameters_ = {}},
                            {.type_ = EffectType::kMixing, .action_ = EffectAction::kDisable, .parameters_ = {}}});
    }

    SECTION("only the one that was on") {
        const auto example = GENERATE(from_range(examples()));
        CHECK(effect_events(ResetEffects{}, example.on_, applied({})) ==
              std::vector<EffectEvent>{
                  {.type_ = example.type_, .action_ = EffectAction::kDisable, .parameters_ = {}}});
    }

    SECTION("none") {
        CHECK(effect_events(ResetEffects{}, {}, applied({})).empty());
    }
}

TEST_CASE("The effects a command isn't about have no event", "[EffectEvents]") {
    auto after = kAllOn;
    after.pitch_ = 3;

    const auto events = effect_events(SetPitch{.semitones_ = 3}, kAllOn, applied(after));

    REQUIRE(events.size() == 1);
    CHECK(events.front().type_ == EffectType::kPitchShift);
}

TEST_CASE("The event has the value that was applied, not the one that was asked for", "[EffectEvents]") {
    const auto events = effect_events(SetPitch{.semitones_ = 100}, {}, applied({.pitch_ = 12}));

    REQUIRE(events.size() == 1);
    CHECK(events.front().parameters_ == EffectParameters{{"semitones", 12}});
}

TEST_CASE("A refused command has no events", "[EffectEvents]") {
    const auto before = GENERATE(EffectState{}, EffectState{.mixing_ = kOtherSound});

    CHECK(effect_events(SetMixing{.object_ = kSound}, before, {.effects_ = before, .refusal_ = "not available"})
              .empty());
}
