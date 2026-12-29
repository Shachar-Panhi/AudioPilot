#include "call/PTTHandler.hpp"

#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <string>
#include <vector>

using CAM::Call::PTTHandler;
using CAM::STT::STTHandler;

TEST_CASE("A press with no audio gets an empty transcript, so the user isn't left waiting", "[PTTHandler]") {
    std::vector<std::expected<STTHandler::Transcript, std::string>> transcripts;
    // nothing is transcribed, so it needs no STT
    auto handler = PTTHandler::create("A", nullptr, [&](const std::string& session_id, auto transcript) {
        CHECK(session_id == "A");
        transcripts.push_back(std::move(transcript));
    });
    REQUIRE(handler.has_value());

    (*handler)->start();
    CHECK(transcripts.empty());
    (*handler)->stop();

    REQUIRE(transcripts.size() == 1);
    REQUIRE(transcripts.front().has_value());
    CHECK(transcripts.front()->text.empty());
    CHECK(transcripts.front()->confidence < STTHandler::kMinCommandConfidence);
}

TEST_CASE("A stop without a start isn't answered", "[PTTHandler]") {
    int answers = 0;
    auto handler = PTTHandler::create("A", nullptr, [&](const std::string&, auto) { ++answers; });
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
