#include "call/Bridge.hpp"
#include "commands/CommandRouter.hpp"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <vector>

using CAM::Call::Bridge;
using CAM::Call::CommandResult;
using CAM::Commands::ResetEffects;
using CAM::Commands::SetAgc;
using CAM::Commands::SetPitch;
using CAM::WebRTC::PeerConnection;

namespace {
    // commands never touch the network, so the bridge needs no peers and no STT
    std::shared_ptr<Bridge>
    make_bridge(const std::shared_ptr<const CAM::Effects::MixingSamples>& mixing_samples = nullptr) {
        return std::make_shared<Bridge>(std::weak_ptr<PeerConnection>{}, std::weak_ptr<PeerConnection>{}, "A", "B",
                                        nullptr, CAM::Call::PTTHandler::TranscriptCallback{}, mixing_samples);
    }
}

TEST_CASE("A user's commands change the pipeline carrying their partner's voice", "[Bridge]") {
    const auto bridge = make_bridge();

    const auto* incoming_a = bridge->incoming_pipeline("A");
    const auto* incoming_b = bridge->incoming_pipeline("B");
    REQUIRE(incoming_a != nullptr);
    REQUIRE(incoming_b != nullptr);
    CHECK(incoming_a->session_id() == "B");
    CHECK(incoming_b->session_id() == "A");
}

TEST_CASE("Someone outside the call has no pipeline to change", "[Bridge]") {
    const auto bridge = make_bridge();

    CHECK(bridge->incoming_pipeline("C") == nullptr);
    CHECK_FALSE(bridge->effects("C").has_value());
    const auto applied = bridge->apply_command("C", ResetEffects{});
    REQUIRE_FALSE(applied.has_value());
    CHECK(applied.error() == "there's no call audio to change");
}

TEST_CASE("A command returns the speaker's pipeline's answer and their effects", "[Bridge]") {
    const auto bridge = make_bridge();

    // refused, since the bridge has no sounds to mix
    const auto result = bridge->apply_command("A", CAM::Commands::SetMixing{.object_ = "rain"});
    const auto expected = bridge->incoming_pipeline("A")->apply_command(CAM::Commands::SetMixing{.object_ = "rain"});
    REQUIRE(result.has_value());
    REQUIRE_FALSE(expected.has_value());
    // a refusal is the pipeline's answer for the speaker, not a failure to reach it
    CHECK(result.value_or(CommandResult{}).refusal_ == expected.error());
    CHECK(result.value_or(CommandResult{}).effects_ == bridge->incoming_pipeline("A")->effect_state());
}

TEST_CASE("A user's effects are the ones in their incoming pipeline", "[Bridge]") {
    const auto bridge = make_bridge();

    for (const auto* session : {"A", "B"}) {
        CAPTURE(session);
        const auto effects = bridge->effects(session);
        REQUIRE(effects.has_value());
        CHECK(effects == bridge->incoming_pipeline(session)->effect_state());
    }
}

TEST_CASE("A user's agc changes only how they hear their partner", "[Bridge]") {
    const auto bridge = make_bridge();

    const auto result = bridge->apply_command("A", SetAgc{.level_ = 50});
    REQUIRE(result.has_value());
    const auto applied = result.value_or(CommandResult{});
    CHECK_FALSE(applied.refusal_.has_value());
    CHECK(applied.effects_.agc_ == 50);

    const auto effects_a = bridge->effects("A");
    const auto effects_b = bridge->effects("B");
    REQUIRE(effects_a.has_value());
    REQUIRE(effects_b.has_value());
    CHECK(effects_a.value_or(CAM::Call::EffectState{}).agc_ == 50);
    CHECK_FALSE(effects_b.value_or(CAM::Call::EffectState{}).agc_.has_value());
}

TEST_CASE("A user's pitch changes only how they hear their partner", "[Bridge]") {
    const auto bridge = make_bridge();

    const auto result = bridge->apply_command("A", SetPitch{.semitones_ = -6});
    REQUIRE(result.has_value());
    const auto applied = result.value_or(CommandResult{});
    CHECK_FALSE(applied.refusal_.has_value());
    CHECK(applied.effects_.pitch_ == -6);

    CHECK(bridge->effects("A").value_or(CAM::Call::EffectState{}).pitch_ == -6);
    CHECK_FALSE(bridge->effects("B").value_or(CAM::Call::EffectState{}).pitch_.has_value());
}

TEST_CASE("A user's mixing changes only how they hear their partner", "[Bridge]") {
    auto samples = std::make_shared<CAM::Effects::MixingSamples>();
    samples->sounds_.emplace("rain", std::make_shared<const std::vector<float>>(1, 0.1F));
    const auto bridge = make_bridge(samples);

    const auto result = bridge->apply_command("A", CAM::Commands::SetMixing{.object_ = "rain"});
    REQUIRE(result.has_value());
    const auto applied = result.value_or(CommandResult{});
    CHECK_FALSE(applied.refusal_.has_value());
    CHECK(applied.effects_.mixing_ == "rain");

    CHECK(bridge->effects("A").value_or(CAM::Call::EffectState{}).mixing_ == "rain");
    CHECK_FALSE(bridge->effects("B").value_or(CAM::Call::EffectState{}).mixing_.has_value());
}

TEST_CASE("A user's reset clears only their own effects", "[Bridge]") {
    auto samples = std::make_shared<CAM::Effects::MixingSamples>();
    samples->sounds_.emplace("rain", std::make_shared<const std::vector<float>>(1, 0.1F));
    const auto bridge = make_bridge(samples);
    REQUIRE(bridge->apply_command("A", SetAgc{.level_ = 50}).has_value());
    REQUIRE(bridge->apply_command("A", CAM::Commands::SetMixing{.object_ = "rain"}).has_value());
    REQUIRE(bridge->apply_command("A", SetPitch{.semitones_ = 3}).has_value());
    REQUIRE(bridge->apply_command("B", SetAgc{.level_ = 30}).has_value());

    const auto result = bridge->apply_command("A", ResetEffects{});
    REQUIRE(result.has_value());
    const auto applied = result.value_or(CommandResult{});
    CHECK_FALSE(applied.refusal_.has_value());
    CHECK(applied.effects_ == CAM::Call::EffectState{});

    CHECK(bridge->effects("A") == CAM::Call::EffectState{});
    CHECK(bridge->effects("B").value_or(CAM::Call::EffectState{}).agc_ == 30);
}
