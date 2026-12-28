// Test-only local isolated mock harness for real-machine GUI acceptance.
// All servers bind 127.0.0.1 only; no public network traffic is generated.
#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#include "MockServer.hpp"
#include "ProbeOps.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <vector>

using namespace netscope;

namespace {

bool wait_readable(SOCKET s, int timeout_ms, const std::atomic<bool>& stop) {
    const auto start = std::chrono::steady_clock::now();
    while (!stop.load()) {
        int elapsed = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        int remaining = timeout_ms - elapsed;
        if (remaining <= 0) return false;
        int slice = std::min(remaining, 50);
        fd_set fds{};
        FD_ZERO(&fds);
        FD_SET(s, &fds);
        timeval tv{slice / 1000, (slice % 1000) * 1000};
        int sel = ::select(0, &fds, nullptr, nullptr, &tv);
        if (sel > 0) return true;
        if (sel < 0) return false;
    }
    return false;
}

bool send_all(SOCKET s, const std::string& data) {
    std::size_t off = 0;
    while (off < data.size()) {
        int n = ::send(s, data.data() + off, static_cast<int>(data.size() - off), 0);
        if (n <= 0) return false;
        off += static_cast<std::size_t>(n);
    }
    return true;
}

void relay(SOCKET a, SOCKET b, const std::atomic<bool>& stop) {
    while (!stop.load()) {
        fd_set fds{};
        FD_ZERO(&fds);
        FD_SET(a, &fds);
        FD_SET(b, &fds);
        timeval tv{0, 25000};
        int sel = ::select(0, &fds, nullptr, nullptr, &tv);
        if (sel <= 0) continue;
        bool closed = false;
        if (FD_ISSET(a, &fds)) {
            char tmp[4096];
            int n = ::recv(a, tmp, sizeof(tmp), 0);
            if (n <= 0 || !send_all(b, std::string(tmp, static_cast<std::size_t>(n)))) closed = true;
        }
        if (FD_ISSET(b, &fds)) {
            char tmp[4096];
            int n = ::recv(b, tmp, sizeof(tmp), 0);
            if (n <= 0 || !send_all(a, std::string(tmp, static_cast<std::size_t>(n)))) closed = true;
        }
        if (closed) break;
    }
}

class HttpProxyMock final : public mock::MockServer {
public:
    explicit HttpProxyMock(uint16_t port) : MockServer(port) {
        run_accept_loop([this](platform::ScopedSocket client) { handle(std::move(client)); });
    }

private:
    void handle(platform::ScopedSocket client) {
        if (!wait_readable(client.get(), 3000, stop_)) return;
        std::string req;
        char buf[4096];
        while (req.find("\r\n\r\n") == std::string::npos && req.size() < 8192) {
            if (!wait_readable(client.get(), 2000, stop_)) return;
            int n = ::recv(client.get(), buf, sizeof(buf), 0);
            if (n <= 0) return;
            req.append(buf, static_cast<std::size_t>(n));
        }
        const auto line_end = req.find("\r\n");
        if (line_end == std::string::npos) return;
        const std::string request_line = req.substr(0, line_end);
        if (request_line.rfind("CONNECT ", 0) == 0) {
            auto target_end = request_line.find(" HTTP/", 8);
            if (target_end == std::string::npos) return;
            const std::string authority = request_line.substr(8, target_end - 8);
            const auto colon = authority.rfind(':');
            if (colon == std::string::npos) return;
            const std::string host = authority.substr(0, colon);
            uint16_t port = 0;
            try { port = static_cast<uint16_t>(std::stoi(authority.substr(colon + 1))); } catch (...) { return; }
            if (host != "127.0.0.1" && host != "localhost") {
                (void)send_all(client.get(), "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                return;
            }
            auto upstream = platform::connect_socket("127.0.0.1", port, 2000, core::CancellationToken{});
            if (!upstream.ok()) {
                (void)send_all(client.get(), "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                return;
            }
            if (!send_all(client.get(), "HTTP/1.1 200 Connection Established\r\n\r\n")) return;
            relay(client.get(), upstream->get(), stop_);
            return;
        }
        // Absolute-form GET http://127.0.0.1:PORT/path -> distinct 207 status proves traversal.
        const std::string body = "PROXY";
        (void)send_all(client.get(), "HTTP/1.1 207 Proxy Mock\r\nContent-Type: text/plain\r\nContent-Length: " +
            std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
        ::shutdown(client.get(), SD_SEND);
    }
};

} // namespace

int main() {
    platform::WinsockInit wsa;
    mock::HttpMock direct_ok(8080, 200, 0);
    mock::HttpMock direct_slow(8081, 207, 40);
    HttpProxyMock http_proxy(18080);
    HttpProxyMock http_proxy_secondary(18082); // same-protocol distinct local proxy endpoint
    mock::Socks5Mock socks5_proxy(11080, 0, 0, false);
    mock::TcpBlackholeMock blackhole(18081);
    mock::TlsSelfSignedMock tls_invalid(18443);

    std::cout << "MOCK_READY loopback=8080,8081,18080,18082,11080,18081,18443" << std::endl;
    std::string line;
    std::getline(std::cin, line); // exit when stdin closes
    return 0;
}
