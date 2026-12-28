#pragma once
#include "WinHandle.hpp"
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace netscope::mock {

using netscope::platform::ScopedSocket;

class MockServer {
public:
    virtual ~MockServer();
    MockServer(const MockServer&) = delete;
    MockServer& operator=(const MockServer&) = delete;
    uint16_t port() const noexcept { return port_; }
    int active_handlers() const noexcept { return active_.load(); }

protected:
    explicit MockServer(uint16_t requested_port);
    void run_accept_loop(const std::function<void(ScopedSocket)>& handler);

protected:
    uint16_t port_ = 0;
    ScopedSocket listener_;
    std::atomic<bool> stop_{false};

private:
    std::mutex threads_mu_;
    std::vector<std::thread> handlers_;
    std::thread accept_thread_;
    std::atomic<int> active_{0};
};

// Minimal HTTP/1.1 server on loopback.
class HttpMock : public MockServer {
public:
    explicit HttpMock(uint16_t port = 0, int status = 200, int delay_ms = 0, int body_delay_ms = 0);
};

// Accepts TCP connections and never replies (used for timeout / blackhole tests).
class TcpBlackholeMock : public MockServer {
public:
    explicit TcpBlackholeMock(uint16_t port = 0);
};

// RFC1928 SOCKS5 CONNECT server that forwards to an upstream loopback target.
class Socks5Mock : public MockServer {
public:
    explicit Socks5Mock(uint16_t port = 0, int reply_code = 0, int delay_ms = 0, bool require_auth = false, int bound_type = 1);
};

// Schannel HTTPS server using a generated self-signed certificate (for TLS verification tests).
class TlsSelfSignedMock : public MockServer {
public:
    explicit TlsSelfSignedMock(uint16_t port = 0);
};

} // namespace netscope::mock
