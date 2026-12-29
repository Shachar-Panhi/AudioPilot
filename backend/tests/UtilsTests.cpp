#include "utils/Utils.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>
#include <string>

using CAM::Utils::generate_session_id;
using CAM::Utils::to_utc_string;

TEST_CASE("Session IDs are UUID strings", "[Utils]") {
    const std::string session_id = generate_session_id();

    // 8-4-4-4-12 hex digits
    REQUIRE(session_id.size() == 36);
    for (const size_t dash : {8, 13, 18, 23}) {
        CHECK(session_id[dash] == '-');
    }
    std::string digits = session_id;
    std::erase(digits, '-');
    CHECK(std::ranges::all_of(digits, [](unsigned char digit) { return std::isxdigit(digit) != 0; }));
}

TEST_CASE("Session IDs are unique", "[Utils]") {
    std::set<std::string> ids;
    for (int index = 0; index < 1000; ++index) {
        ids.insert(generate_session_id());
    }
    CHECK(ids.size() == 1000);
}

TEST_CASE("Times are written in UTC with milliseconds", "[Utils]") {
    using std::chrono::sys_days;
    using namespace std::chrono_literals;

    CHECK(to_utc_string(sys_days{2026y / 1 / 2} + 3h + 4min + 5s + 67ms) == "2026-01-02T03:04:05.067Z");
    // anything smaller is cut off, not rounded
    CHECK(to_utc_string(sys_days{2026y / 12 / 31} + 23h + 59min + 59s + 999999us) == "2026-12-31T23:59:59.999Z");
}
