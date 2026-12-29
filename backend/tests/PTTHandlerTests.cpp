#include "call/PTTHandler.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <expected>
#include <string>
#include <vector>

using CAM::Call::PTTHandler;
using CAM::STT::STTHandler;

TEST_CASE("A press with no audio gets an empty transcript, so the user isn't left waiting", "[PTTHandler]") {
    std::vector<std::expected<STTHandler::Transcript, std::string>> transcripts;
    std::vector<PTTHandler::Clip> clips;
    // nothing is transcribed, so it needs no STT
    auto handler = PTTHandler::create("A", nullptr, [&](const std::string& session_id, const auto& clip, auto transcript) {
        CHECK(session_id == "A");
        clips.push_back(clip);
        transcripts.push_back(std::move(transcript));
    });
    REQUIRE(handler.has_value());

    (*handler)->start();
    CHECK(transcripts.empty());
    const auto before = std::chrono::system_clock::now();
    (*handler)->stop();
    const auto after = std::chrono::system_clock::now();

    REQUIRE(transcripts.size() == 1);
    REQUIRE(transcripts.front().has_value());
    CHECK(transcripts.front()->text.empty());
    CHECK(transcripts.front()->confidence < STTHandler::kMinCommandConfidence);

    CHECK(clips.front().released_at_ >= before);
    CHECK(clips.front().released_at_ <= after);
    CHECK(clips.front().length_ == std::chrono::milliseconds{0});
    CHECK_FALSE(clips.front().latency_.has_value()); // it was never transcribed
}

TEST_CASE("A stop without a start isn't answered", "[PTTHandler]") {
    int answers = 0;
    auto handler = PTTHandler::create("A", nullptr, [&](const std::string&, const auto&, auto) { ++answers; });
    REQUIRE(handler.has_value());

    (*handler)->stop();

    CHECK(answers == 0);
}

TEST_CASE("A press with no audio works without a callback", "[PTTHandler]") {
    auto handler = PTTHandler::create("A", nullptr, {});
    REQUIRE(handler.has_value());

    (*handler)->start();
    CHECK_NOTHROW((*handler)->stop());
}
