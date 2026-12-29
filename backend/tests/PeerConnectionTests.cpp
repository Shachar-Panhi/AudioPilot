#include "api/types.hpp"
#include "utils/JsonUtils.hpp"
#include "webrtc/PeerConnection.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <vector>

using CAM::API::SdpOfferPacket;
using CAM::WebRTC::PeerConnection;

namespace {
    // only reached when a test fails, so a missing offer fails instead of hanging
    constexpr std::chrono::seconds kTimeout{10};
}

TEST_CASE("The first offer holds both the audio and the control channel", "[PeerConnection]") {
    std::promise<std::string> offer;
    auto offered = offer.get_future();

    const auto peer = std::make_shared<PeerConnection>(nullptr, nullptr, "test");
    peer->set_signaling_callback([&offer, sent = false](const std::string& message) mutable {
        const auto packet = CAM::Utils::parse_json<SdpOfferPacket>(message);
        if (packet && !sent) {
            sent = true;
            offer.set_value(packet->sdp);
        }
    });
    peer->initialize_webrtc();

    REQUIRE(offered.wait_for(kTimeout) == std::future_status::ready);
    const auto sdp = offered.get();
    peer->close();

    // the browser can't add either one in its answer
    CHECK(sdp.contains("m=audio"));
    CHECK(sdp.contains("m=application"));
}

TEST_CASE("PTT messages are read from the control channel", "[PeerConnection]") {
    CHECK(PeerConnection::parse_ptt(R"({"type":"ptt","active":true})") == true);
    CHECK(PeerConnection::parse_ptt(R"({"type":"ptt","active":false})") == false);
}

TEST_CASE("Other control messages aren't taken for PTT", "[PeerConnection]") {
    // a release by mistake would cut the user's recording
    const std::string message = GENERATE("", "not json", "{}", R"({"active":false})", R"({"type":"other"})",
                                         R"({"type":"other","active":false})", R"({"type":"ptt","active":"no"})");
    CAPTURE(message);
    CHECK_FALSE(PeerConnection::parse_ptt(message).has_value());
}

TEST_CASE("A control message without an open channel is dropped", "[PeerConnection]") {
    const auto peer = std::make_shared<PeerConnection>(nullptr, nullptr, "test");
    CHECK_NOTHROW(peer->send_control_message("before the call"));

    peer->initialize_webrtc();
    CHECK_NOTHROW(peer->send_control_message("before the channel opens"));

    peer->close();
    CHECK_NOTHROW(peer->send_control_message("after the call"));
}

TEST_CASE("Leaving tells whether the connection closed or failed", "[PeerConnection]") {
    using State = rtc::PeerConnection::State;

    std::vector<State> left;
    PeerConnection peer(nullptr, [&left](State state) { left.push_back(state); }, "test");

    SECTION("when it's over") {
        const auto state = GENERATE(State::Closed, State::Failed);
        peer.handle_state(state);
        CHECK(left == std::vector{state});
    }

    SECTION("not before") {
        peer.handle_state(GENERATE(State::New, State::Connecting, State::Connected, State::Disconnected));
        CHECK(left.empty());
    }
}
