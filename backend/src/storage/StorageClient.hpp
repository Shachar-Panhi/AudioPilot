#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <string>

#include <boost/asio.hpp>

namespace CAM::Storage {

    // Sends call data to the storage service (storage-service/ in the repo), one request at a time and in order,
    // since a participant must be saved before their commands. Calls never depend on it: a request that fails is
    // logged and dropped.
    // Not thread-safe: use it on the io executor only
    class StorageClient : public std::enable_shared_from_this<StorageClient> {
    public:
        struct Request {
            std::string path_;
            std::string body_; // JSON
        };

        // sends one request. it must return its errors, not throw them
        using Sender = std::function<boost::asio::awaitable<std::expected<void, std::string>>(Request)>;

        // must match PORT in storage-service/src/index.ts
        static constexpr std::uint16_t kPort = 8081;

        // for a whole request. longer than TIMEOUT_MS in storage-service/src/db/client.ts, so if Postgres hangs, the
        // service can still answer with its error
        static constexpr std::chrono::seconds kTimeout{5};

        // requests waiting, not counting the one being sent. it only fills up if the service hangs, since requests
        // take milliseconds and fail at once when it's off
        static constexpr std::size_t kMaxWaiting = 100;

        StorageClient(boost::asio::any_io_executor executor, Sender sender);

        // returns right away. dropped if kMaxWaiting are already waiting
        void send(Request request);

        // the real Sender: a POST to the storage service on this computer
        static boost::asio::awaitable<std::expected<void, std::string>> send_http(Request request);

    private:
        boost::asio::awaitable<void> send_waiting();

        boost::asio::any_io_executor executor_;
        Sender sender_;
        std::deque<Request> waiting_;
        bool is_sending_ = false;
    };

}
