#include "storage/CallLog.hpp"
#include "storage/types.hpp"
#include "utils/JsonUtils.hpp"

#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

using CAM::Storage::CallLog;
using CAM::Storage::CallStartPacket;
using CAM::Storage::StorageClient;

namespace {
    // a call log whose requests are kept instead of sent
    class Fixture {
    public:
        CallLog& log() { return log_; }

        // everything sent so far
        const std::vector<StorageClient::Request>& requests() {
            io_context_.restart();
            io_context_.poll();
            return requests_;
        }

        CallStartPacket last_call_start() {
            REQUIRE_FALSE(requests().empty());
            CHECK(requests_.back().path_ == "/api/save_call_start");
            const auto packet = CAM::Utils::parse_json<CallStartPacket>(requests_.back().body_);
            REQUIRE(packet);
            return *packet;
        }

    private:
        boost::asio::awaitable<std::expected<void, std::string>> keep(StorageClient::Request request) {
            requests_.push_back(std::move(request));
            co_return std::expected<void, std::string>{};
        }

        boost::asio::io_context io_context_;
        std::vector<StorageClient::Request> requests_;
        CallLog log_{std::make_shared<StorageClient>(
            io_context_.get_executor(),
            [this](StorageClient::Request request) { return keep(std::move(request)); })};
    };
}

TEST_CASE("starting a call saves it with an ID for each participant", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");

    const auto packet = fixture.last_call_start();
    CHECK(fixture.requests().size() == 1);
    CHECK_FALSE(packet.started_at.empty());
    CHECK(fixture.log().participant_id("creator") == packet.participant_ids[0]);
    CHECK(fixture.log().participant_id("guest") == packet.participant_ids[1]);
    CHECK(std::set{packet.call_id, packet.participant_ids[0], packet.participant_ids[1]}.size() == 3);
}

TEST_CASE("session IDs are never sent", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator-session", "guest-session");

    REQUIRE(fixture.requests().size() == 1);
    CHECK_FALSE(fixture.requests().front().body_.contains("creator-session"));
    CHECK_FALSE(fixture.requests().front().body_.contains("guest-session"));
}

TEST_CASE("the same users get new IDs in their next call", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    const auto first = fixture.last_call_start();
    fixture.log().end_call("creator");
    fixture.log().start_call("creator", "guest");
    const auto second = fixture.last_call_start();

    CHECK(first.call_id != second.call_id);
    CHECK(first.participant_ids[0] != second.participant_ids[0]);
    CHECK(first.participant_ids[1] != second.participant_ids[1]);
}

TEST_CASE("ending a call forgets both participants, and nobody else", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().start_call("other creator", "other guest");

    fixture.log().end_call("guest");
    fixture.log().end_call("guest"); // the second time does nothing

    CHECK(fixture.log().participant_id("creator") == std::nullopt);
    CHECK(fixture.log().participant_id("guest") == std::nullopt);
    CHECK(fixture.log().participant_id("other creator").has_value());
    CHECK(fixture.log().participant_id("other guest").has_value());
}
