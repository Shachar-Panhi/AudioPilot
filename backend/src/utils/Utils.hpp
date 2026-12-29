#pragma once

#include <boost/uuid.hpp>

#include <chrono>
#include <format>
#include <string>

namespace CAM::Utils {

    constexpr std::string generate_session_id() {
        boost::uuids::uuid uuid = boost::uuids::random_generator()();
        return boost::uuids::to_string(uuid);
    }

    // ISO 8601 with milliseconds, e.g. "2026-01-01T12:00:00.123Z"
    inline std::string to_utc_string(std::chrono::system_clock::time_point time) {
        return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::milliseconds>(time));
    }

} // namespace CAM::Utils
