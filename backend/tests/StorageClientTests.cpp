#include "storage/StorageClient.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

using CAM::Storage::StorageClient;

namespace {
    using Result = std::expected<void, std::string>;

    // the path "fail" gets an error back
    constexpr auto kFail = "fail";

    // a storage service that records what it gets. each request waits until open() is called
    class FakeService {
    public:
        explicit FakeService(boost::asio::io_context& io_context) : opened_(io_context) {
            opened_.expires_at(boost::asio::steady_timer::time_point::max());
        }

        StorageClient::Sender sender() {
            return [this](StorageClient::Request request) { return receive(std::move(request)); };
        }

        void open() {
            is_open_ = true;
            opened_.cancel();
        }

        [[nodiscard]] const std::vector<std::string>& paths() const { return paths_; }
        [[nodiscard]] const std::vector<std::string>& bodies() const { return bodies_; }
        [[nodiscard]] int most_at_once() const { return most_at_once_; }

    private:
        boost::asio::awaitable<Result> receive(StorageClient::Request request) {
            paths_.push_back(request.path_);
            bodies_.push_back(request.body_);
            most_at_once_ = std::max(most_at_once_, ++running_);

            if (!is_open_) {
                boost::system::error_code errc;
                co_await opened_.async_wait(boost::asio::redirect_error(boost::asio::use_awaitable, errc));
            }

            --running_;
            if (request.path_ == kFail) {
                co_return std::unexpected("failed on purpose");
            }
            co_return Result{};
        }

        boost::asio::steady_timer opened_;
        bool is_open_ = false;
        int running_ = 0;
        int most_at_once_ = 0;
        std::vector<std::string> paths_;
        std::vector<std::string> bodies_;
    };

    struct Fixture {
        boost::asio::io_context io_context_;
        FakeService service_{io_context_};
        std::shared_ptr<StorageClient> client_ =
            std::make_shared<StorageClient>(io_context_.get_executor(), service_.sender());

        void send(const std::string& path) const { client_->send({.path_ = path, .body_ = "{}"}); }

        // runs everything that's ready, and stops when the client waits for the service
        void run() {
            io_context_.restart();
            io_context_.poll();
        }
    };
}

TEST_CASE("requests are sent one at a time, in order", "[StorageClient]") {
    Fixture fixture;
    fixture.send("first");
    fixture.send("second");
    fixture.send("third");

    fixture.run();
    CHECK(fixture.service_.paths() == std::vector<std::string>{"first"}); // the others wait for its answer

    fixture.service_.open();
    fixture.run();
    CHECK(fixture.service_.paths() == std::vector<std::string>{"first", "second", "third"});
    CHECK(fixture.service_.most_at_once() == 1);
}

TEST_CASE("the body is sent unchanged", "[StorageClient]") {
    Fixture fixture;
    fixture.service_.open();
    const std::string body = R"({"call_id":"1","ended_at":null})";

    fixture.client_->send({.path_ = "path", .body_ = body});
    fixture.run();

    CHECK(fixture.service_.bodies() == std::vector{body});
}

TEST_CASE("a failed request isn't sent again, and the next one still is", "[StorageClient]") {
    Fixture fixture;
    fixture.service_.open();
    fixture.send(kFail);
    fixture.send("next");

    fixture.run();

    CHECK(fixture.service_.paths() == std::vector<std::string>{kFail, "next"});
}

TEST_CASE("requests over the limit are dropped", "[StorageClient]") {
    Fixture fixture;
    std::vector<std::string> expected{"sending"};
    fixture.send("sending");
    fixture.run(); // now it's being sent, so it doesn't count as waiting

    for (std::size_t i = 0; i < StorageClient::kMaxWaiting; ++i) {
        expected.push_back(std::to_string(i));
        fixture.send(expected.back());
    }
    fixture.send("dropped");

    fixture.service_.open();
    fixture.run();
    CHECK(fixture.service_.paths() == expected);

    // there's room again
    fixture.send("later");
    fixture.run();
    CHECK(fixture.service_.paths().back() == "later");
}

TEST_CASE("the client works again after it ran out of requests", "[StorageClient]") {
    Fixture fixture;
    fixture.service_.open();

    fixture.send("first");
    fixture.run();
    fixture.send("second");
    fixture.run();

    CHECK(fixture.service_.paths() == std::vector<std::string>{"first", "second"});
}

TEST_CASE("waiting requests are sent even if nobody holds the client anymore", "[StorageClient]") {
    Fixture fixture;
    fixture.send("first");
    fixture.send("second");
    fixture.client_.reset();

    fixture.service_.open();
    fixture.run();

    CHECK(fixture.service_.paths() == std::vector<std::string>{"first", "second"});
}
