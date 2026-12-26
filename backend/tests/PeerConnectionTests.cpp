#include "api/PeerConnection.hpp"
#include "api/types.hpp"
#include "utils/JsonUtils.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <future>
#include <memory>
#include <string>

using CAM::API::PeerConnection;
using CAM::API::SdpOfferPacket;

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
