#include "storage/CallLog.hpp"
#include "storage/types.hpp"
#include "utils/JsonUtils.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

using CAM::Storage::CallEndPacket;
using CAM::Storage::CallLog;
using CAM::Storage::CallStartPacket;
using CAM::Storage::CommandStatus;
using CAM::Storage::EffectAction;
using CAM::Storage::EffectEvent;
using CAM::Storage::EffectEventPacket;
using CAM::Storage::EffectType;
using CAM::Storage::EndReason;
using CAM::Storage::StorageClient;
using CAM::Storage::VoiceCommandPacket;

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

        CallStartPacket last_call_start() { return last<CallStartPacket>("/api/save_call_start"); }
        CallEndPacket last_call_end() { return last<CallEndPacket>("/api/save_call_end"); }
        VoiceCommandPacket last_command() { return last<VoiceCommandPacket>("/api/save_voice_command"); }
        EffectEventPacket last_effect() { return last<EffectEventPacket>("/api/save_effect_event"); }

    private:
        template <typename Packet>
        Packet last(std::string_view path) {
            REQUIRE_FALSE(requests().empty());
            CHECK(requests_.back().path_ == path);
            const auto packet = CAM::Utils::parse_json<Packet>(requests_.back().body_);
            REQUIRE(packet);
            return *packet;
        }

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
    fixture.log().end_call("creator-session", EndReason::kHangup);

    REQUIRE(fixture.requests().size() == 2);
    for (const auto& request : fixture.requests()) {
        CHECK_FALSE(request.body_.contains("creator-session"));
        CHECK_FALSE(request.body_.contains("guest-session"));
    }
}

TEST_CASE("the same users get new IDs in their next call", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    const auto first = fixture.last_call_start();
    fixture.log().end_call("creator", EndReason::kHangup);
    fixture.log().start_call("creator", "guest");
    const auto second = fixture.last_call_start();

    CHECK(first.call_id != second.call_id);
    CHECK(first.participant_ids[0] != second.participant_ids[0]);
    CHECK(first.participant_ids[1] != second.participant_ids[1]);
}

TEST_CASE("ending a call saves the reason of the user who left, and partner_left for the other", "[CallLog]") {
    const auto [reason, text] = GENERATE(table<EndReason, std::string>({{EndReason::kHangup, "hangup"},
                                                                        {EndReason::kDisconnect, "disconnect"},
                                                                        {EndReason::kError, "error"}}));
    const auto [leaver, partner] = GENERATE(table<std::string, std::string>({{"creator", "guest"},
                                                                             {"guest", "creator"}}));
    CAPTURE(text, leaver);
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    const auto started = fixture.last_call_start();
    const auto leaver_id = fixture.log().participant_id(leaver);
    const auto partner_id = fixture.log().participant_id(partner);

    fixture.log().end_call(leaver, reason);

    const auto ended = fixture.last_call_end();
    CHECK(ended.call_id == started.call_id);
    CHECK(ended.ended_at >= started.started_at); // the format sorts by time
    CHECK(ended.participants[0].participant_id == leaver_id);
    CHECK(ended.participants[0].end_reason == text);
    CHECK(ended.participants[1].participant_id == partner_id);
    CHECK(ended.participants[1].end_reason == "partner_left");
}

TEST_CASE("the end of a call is saved once", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().end_call("creator", EndReason::kHangup);

    // closing the peer connections reports a disconnect for both users again
    fixture.log().end_call("creator", EndReason::kDisconnect);
    fixture.log().end_call("guest", EndReason::kDisconnect);

    CHECK(fixture.requests().size() == 2); // the start and the end
    CHECK(fixture.last_call_end().participants[0].end_reason == "hangup");
}

TEST_CASE("a user who isn't in a call can't end one", "[CallLog]") {
    Fixture fixture;
    fixture.log().end_call("stranger", EndReason::kDisconnect);
    CHECK(fixture.requests().empty());
}

TEST_CASE("ending a call forgets both participants, and nobody else", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().start_call("other creator", "other guest");

    fixture.log().end_call("guest", EndReason::kHangup);

    CHECK(fixture.log().participant_id("creator") == std::nullopt);
    CHECK(fixture.log().participant_id("guest") == std::nullopt);
    CHECK(fixture.log().participant_id("other creator").has_value());
    CHECK(fixture.log().participant_id("other guest").has_value());
}

TEST_CASE("a voice command is saved for the participant who said it", "[CallLog]") {
    using std::chrono::sys_days;
    using namespace std::chrono_literals;

    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().save_command("guest", {.released_at_ = sys_days{2026y / 1 / 2} + 3h + 4ms,
                                         .length_ = 2150ms,
                                         .noise_suppression_ = true,
                                         .latency_ = 420ms,
                                         .status_ = CommandStatus::kRecognized});

    const auto packet = fixture.last_command();
    CHECK(packet.participant_id == fixture.log().participant_id("guest"));
    CHECK(packet.requested_at == "2026-01-02T03:00:00.004Z");
    CHECK(packet.audio_ms == 2150);
    CHECK(packet.ns_enabled);
    CHECK(packet.stt_latency_ms == 420);
    CHECK(packet.status == "recognized");

    fixture.log().save_command("guest", {});
    CHECK(fixture.last_command().command_id != packet.command_id);
}

TEST_CASE("every status of a voice command has its own text", "[CallLog]") {
    const auto [status, text] =
        GENERATE(table<CommandStatus, std::string>({{CommandStatus::kRecognized, "recognized"},
                                                    {CommandStatus::kUnrecognized, "unrecognized"},
                                                    {CommandStatus::kError, "error"}}));
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().save_command("creator", {.status_ = status});

    CHECK(fixture.last_command().status == text);
}

TEST_CASE("the latency of a clip that was never transcribed is sent as null", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().save_command("creator", {.latency_ = std::nullopt});

    // null rather than left out, which the storage service would refuse
    REQUIRE_FALSE(fixture.requests().empty());
    CHECK(fixture.requests().back().body_.contains(R"("stt_latency_ms":null)"));
}

TEST_CASE("a voice command isn't saved without a call", "[CallLog]") {
    Fixture fixture;
    fixture.log().save_command("creator", {});
    CHECK(fixture.requests().empty());

    fixture.log().start_call("creator", "guest");
    fixture.log().end_call("creator", EndReason::kHangup);
    fixture.log().save_command("creator", {});
    CHECK(fixture.requests().size() == 2); // only the start and the end
}

TEST_CASE("an effect change is saved after its command, for the same participant", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    const auto command_id = fixture.log().save_command("guest", {});
    CHECK(command_id == fixture.last_command().command_id);

    fixture.log().save_effects("guest", command_id,
                               {{.type_ = EffectType::kPitchShift,
                                 .action_ = EffectAction::kEnable,
                                 .parameters_ = {{"semitones", -6}}}});

    const auto packet = fixture.last_effect();
    CHECK(packet.participant_id == fixture.log().participant_id("guest"));
    CHECK(packet.command_id == command_id);
    CHECK(packet.effect_type == "pitch_shift");
    CHECK(packet.action == "enable");
    CHECK_FALSE(packet.occurred_at.empty());
}

TEST_CASE("the parameters of an effect are sent as a plain object", "[CallLog]") {
    const auto [event, json] = GENERATE(table<EffectEvent, std::string>(
        {{{.type_ = EffectType::kAgc, .action_ = EffectAction::kUpdate, .parameters_ = {{"level", 50}}},
          R"("effect_type":"agc","action":"update","parameters":{"level":50})"},
         {{.type_ = EffectType::kMixing, .action_ = EffectAction::kEnable, .parameters_ = {{"object", "rain"}}},
          R"("effect_type":"mixing","action":"enable","parameters":{"object":"rain"})"},
         {{.type_ = EffectType::kPitchShift, .action_ = EffectAction::kDisable, .parameters_ = {}},
          R"("effect_type":"pitch_shift","action":"disable","parameters":{})"}}));
    CAPTURE(json);
    Fixture fixture;
    fixture.log().start_call("creator", "guest");
    fixture.log().save_effects("creator", std::nullopt, {event});

    REQUIRE_FALSE(fixture.requests().empty());
    const auto& body = fixture.requests().back().body_;
    CHECK(body.contains(json));
    CHECK(body.contains(R"("command_id":null)")); // no command, e.g. from a control panel
}

TEST_CASE("each effect a command changed gets its own event", "[CallLog]") {
    Fixture fixture;
    fixture.log().start_call("creator", "guest");

    fixture.log().save_effects("creator", std::nullopt, {});
    CHECK(fixture.requests().size() == 1); // only the start of the call

    fixture.log().save_effects("creator", std::nullopt,
                               {{.type_ = EffectType::kAgc, .action_ = EffectAction::kDisable, .parameters_ = {}},
                                {.type_ = EffectType::kMixing, .action_ = EffectAction::kDisable, .parameters_ = {}}});
    REQUIRE(fixture.requests().size() == 3);
    const auto first = CAM::Utils::parse_json<EffectEventPacket>(fixture.requests()[1].body_);
    REQUIRE(first);
    const auto second = fixture.last_effect();
    CHECK(first->effect_type == "agc");
    CHECK(second.effect_type == "mixing");
    CHECK(first->event_id != second.event_id);
}

TEST_CASE("effects aren't saved without a call", "[CallLog]") {
    Fixture fixture;
    CHECK(fixture.log().save_command("creator", {}) == std::nullopt);
    fixture.log().save_effects("creator", std::nullopt,
                               {{.type_ = EffectType::kAgc, .action_ = EffectAction::kDisable, .parameters_ = {}}});
    CHECK(fixture.requests().empty());
}
