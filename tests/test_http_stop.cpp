#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "core/fs.h"
#include "net/http.h"
#include "pal/services.h"
#include "test.h"

namespace {

class SilentServer {
public:
    SilentServer() {
        fd_ = socket(AF_INET, SOCK_STREAM, 0);
        int on = 1;
        setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        if (bind(fd_, (sockaddr*)&a, sizeof a) != 0 || listen(fd_, 16) != 0) return;
        socklen_t size = sizeof a;
        getsockname(fd_, (sockaddr*)&a, &size);
        port_ = ntohs(a.sin_port);
        thread_ = std::thread([this] {
            while (!done_) {
                pollfd p{fd_, POLLIN, 0};
                if (poll(&p, 1, 50) <= 0) continue;
                const int c = accept(fd_, nullptr, nullptr);
                if (c >= 0) clients_.push_back(c);
            }
        });
    }
    ~SilentServer() {
        done_ = true;
        if (thread_.joinable()) thread_.join();
        for (int c : clients_) close(c);
        if (fd_ >= 0) close(fd_);
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port_) + path; }
    bool up() const { return port_ != 0; }

private:
    int fd_ = -1, port_ = 0;
    std::atomic<bool> done_{false};
    std::thread thread_;
    std::vector<int> clients_;
};

uint64_t now_ms() { return pal::clock().now_ms(); }

std::thread set_later(std::atomic<bool>& flag, int ms) {
    return std::thread([&flag, ms] {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        flag = true;
    });
}

}

TEST(http_stop_ends_a_request_the_server_has_not_answered) {
    SilentServer server;
    CHECK(server.up());
    std::atomic<bool> stop{false};
    lib::HttpRequest request;
    request.url = server.url("/list.json");
    request.timeout_seconds = 20;
    request.retry.attempts = 3;
    request.stop = [&stop] { return stop.load(); };
    std::thread later = set_later(stop, 300);
    const uint64_t start = now_ms();
    const lib::HttpResponse r = lib::http_request(request);
    const uint64_t took = now_ms() - start;
    later.join();
    CHECK(!r.ok() && r.status == -1);
    CHECK(r.error == lib::kHttpStopped);
    CHECK(r.attempts == 1);
    CHECK(took >= 250 && took < 1500);
}

TEST(http_stop_already_set_sends_nothing) {
    SilentServer server;
    lib::HttpRequest request;
    request.url = server.url("/x");
    request.stop = [] { return true; };
    const uint64_t start = now_ms();
    const lib::HttpResponse r = lib::http_request(request);
    CHECK(r.error == lib::kHttpStopped && now_ms() - start < 200);
}

TEST(http_without_stop_still_times_out) {
    SilentServer server;
    lib::HttpRequest request;
    request.url = server.url("/slow");
    request.timeout_seconds = 1;
    const uint64_t start = now_ms();
    const lib::HttpResponse r = lib::http_request(request);
    const uint64_t took = now_ms() - start;
    CHECK(!r.ok() && r.error != lib::kHttpStopped);
    CHECK(took >= 900 && took < 3000);
}

TEST(http_stop_ends_a_download_at_zero_bytes) {
    SilentServer server;
    CHECK(server.up());
    const std::string dir = test::temp_dir() + "/http-stop";
    lib::make_dirs(dir);
    for (int connections : {1, 4}) {
        std::atomic<bool> stop{false};
        lib::HttpRequest request;
        request.url = server.url("/game.pkg");
        request.timeout_seconds = 20;
        request.stop = [&stop] { return stop.load(); };
        std::thread later = set_later(stop, 300);
        const uint64_t start = now_ms();
        const lib::HttpResponse r = lib::http_download_parallel(
            request, dir + "/game-" + std::to_string(connections) + ".pkg",
            [&stop](uint64_t, uint64_t) { return !stop.load(); }, connections);
        const uint64_t took = now_ms() - start;
        later.join();
        CHECK(!r.ok());
        CHECK(took < 1500);
    }
}
