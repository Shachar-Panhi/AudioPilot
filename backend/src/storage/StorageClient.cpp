#include "StorageClient.hpp"

#include <format>
#include <utility>

#include <boost/beast.hpp>
#include <spdlog/spdlog.h>

namespace CAM::Storage {
    namespace HTTP = boost::beast::http;

    namespace {
        constexpr unsigned kHttpVersion = 11; // how Beast writes HTTP/1.1
    }

    StorageClient::StorageClient(boost::asio::any_io_executor executor, Sender sender)
        : executor_(std::move(executor)), sender_(std::move(sender)) {}

    void StorageClient::send(Request request) {
        if (waiting_.size() >= kMaxWaiting) {
            spdlog::warn("Storage: dropped {}, too many requests are waiting", request.path_);
            return;
        }

        waiting_.push_back(std::move(request));
        if (!is_sending_) {
            is_sending_ = true;
            // the lambda keeps the client alive until everything is sent
            boost::asio::co_spawn(executor_, [self = shared_from_this()] { return self->send_waiting(); },
                                  boost::asio::detached);
        }
    }

    boost::asio::awaitable<void> StorageClient::send_waiting() {
        while (!waiting_.empty()) {
            Request request = std::move(waiting_.front());
            waiting_.pop_front();

            const std::string path = request.path_;
            const auto sent = co_await sender_(std::move(request));
            if (!sent) {
                spdlog::warn("Storage: {} wasn't saved: {}", path, sent.error());
            }
        }
        is_sending_ = false;
    }

    boost::asio::awaitable<std::expected<void, std::string>> StorageClient::send_http(Request request) {
        // a new connection each time. requests are rare, and one kept open could be closed by the service at any time
        boost::beast::tcp_stream stream(co_await boost::asio::this_coro::executor);
        stream.expires_after(kTimeout);

        boost::system::error_code errc;
        const auto token = boost::asio::redirect_error(boost::asio::use_awaitable, errc);

        const auto address = boost::asio::ip::address_v4::loopback();
        co_await stream.async_connect(boost::asio::ip::tcp::endpoint(address, kPort), token);
        if (errc) {
            co_return std::unexpected("can't connect: " + errc.message());
        }

        HTTP::request<HTTP::string_body> req{HTTP::verb::post, request.path_, kHttpVersion};
        req.set(HTTP::field::host, address.to_string());
        req.set(HTTP::field::content_type, "application/json");
        req.keep_alive(false);
        req.body() = std::move(request.body_);
        req.prepare_payload();

        co_await HTTP::async_write(stream, req, token);
        if (errc) {
            co_return std::unexpected("can't send: " + errc.message());
        }

        boost::beast::flat_buffer buffer;
        HTTP::response<HTTP::string_body> res;
        co_await HTTP::async_read(stream, buffer, res, token);
        if (errc) {
            co_return std::unexpected("no answer: " + errc.message());
        }

        if (HTTP::to_status_class(res.result()) != HTTP::status_class::successful) {
            co_return std::unexpected(std::format("HTTP {} {}", res.result_int(), res.body()));
        }
        co_return std::expected<void, std::string>{};
    }

}
