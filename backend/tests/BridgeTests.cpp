#include "api/Bridge.hpp"
#include "api/CommandRouter.hpp"

#include <catch2/catch_test_macros.hpp>

#include <memory>

using CAM::API::Bridge;
using CAM::API::PeerConnection;
using CAM::API::ResetEffects;
using CAM::API::SetAgc;

namespace {
    // commands never touch the network, so the bridge needs no peers and no STT
    std::shared_ptr<Bridge> make_bridge() {
        return std::make_shared<Bridge>(std::weak_ptr<PeerConnection>{}, std::weak_ptr<PeerConnection>{}, "A", "B",
                                        nullptr, CAM::API::PTTHandler::TranscriptCallback{});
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
    const auto applied = bridge->apply_command("C", ResetEffects{});
    REQUIRE_FALSE(applied.has_value());
    CHECK(applied.error() == "there's no call audio to change");
}

TEST_CASE("A command reaches the speaker's pipeline and returns its answer", "[Bridge]") {
    const auto bridge = make_bridge();

    // the pipeline's own answer, not the bridge's "no call audio"
    const auto applied = bridge->apply_command("A", SetAgc{.level_ = 50});
    const auto expected = bridge->incoming_pipeline("A")->apply_command(SetAgc{.level_ = 50});
    REQUIRE_FALSE(applied.has_value());
    REQUIRE_FALSE(expected.has_value());
    CHECK(applied.error() == expected.error());
}
