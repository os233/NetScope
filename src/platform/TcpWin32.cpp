#include "ProbeOps.hpp"
#include <chrono>
#include <cstring>

namespace netscope::platform {
namespace {

bool resolve_first_address(const std::string& host, SOCKADDR_STORAGE& out, int& family, int& len) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) return false;
    family = result->ai_family;
    len = static_cast<int>(result->ai_addrlen);
    std::memcpy(&out, result->ai_addr, static_cast<std::size_t>(len));
    freeaddrinfo(result);
    return true;
}

void set_port(SOCKADDR_STORAGE& addr, int family, uint16_t port) {
    if (family == AF_INET) {
        reinterpret_cast<SOCKADDR_IN*>(&addr)->sin_port = htons(port);
    } else if (family == AF_INET6) {
        reinterpret_cast<SOCKADDR_IN6*>(&addr)->sin6_port = htons(port);
    }
}

} // namespace

bool set_socket_timeouts(SOCKET s, int timeout_ms) {
    DWORD ms = static_cast<DWORD>(timeout_ms);
    return setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms)) == 0 &&
           setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms)) == 0;
}

core::ErrorCode classify_wsa_error(int wsa_error) noexcept {
    switch (wsa_error) {
        case WSAECONNREFUSED: return core::ErrorCode::ConnectionRefused;
        case WSAETIMEDOUT: return core::ErrorCode::Timeout;
        case WSAENETUNREACH:
        case WSAEHOSTUNREACH:
        case WSAENETDOWN:
        case WSAEHOSTDOWN: return core::ErrorCode::Unreachable;
        case WSAEACCES:
        case WSAEPROCLIM: return core::ErrorCode::ProxyFailure;
        default: return core::ErrorCode::Unreachable;
    }
}

core::ProbeError socket_error(std::string stage, int wsa_error) {
    return core::make_error(classify_wsa_error(wsa_error), std::move(stage),
        "Winsock error " + std::to_string(wsa_error), wsa_error);
}

core::Result<ScopedSocket> connect_socket(const std::string& host, uint16_t port, int timeout_ms,
                                         const core::CancellationToken& token) {
    WinsockInit wsa;
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "connect", "cancelled");
    const auto start = std::chrono::steady_clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
    };

    SOCKADDR_STORAGE addr{};
    int family = AF_UNSPEC, len = 0;
    auto dns = probe_dns(host, timeout_ms, token);
    if (!dns.ok()) return dns.error();
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "connect", "cancelled");
    if (!resolve_first_address(dns.value().first_ip, addr, family, len)) {
        int err = WSAGetLastError();
        return core::make_error(core::ErrorCode::DnsFailure, "connect",
            "cannot resolve connect address", err);
    }
    set_port(addr, family, port);

    ScopedSocket s(::socket(family, SOCK_STREAM, IPPROTO_TCP));
    if (s.get() == INVALID_SOCKET) return socket_error("connect", WSAGetLastError());
    u_long nonblocking = 1;
    if (ioctlsocket(s.get(), FIONBIO, &nonblocking) != 0) return socket_error("connect", WSAGetLastError());

    int rc = ::connect(s.get(), reinterpret_cast<const SOCKADDR*>(&addr), len);
    if (rc != 0) {
        int connect_err = WSAGetLastError();
        if (connect_err != WSAEWOULDBLOCK && connect_err != WSAEINPROGRESS) return socket_error("connect", connect_err);
        for (;;) {
            if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "connect", "cancelled");
            int remaining = timeout_ms - static_cast<int>(elapsed_ms());
            if (remaining <= 0) {
                return core::make_error(core::ErrorCode::Timeout, "connect", "TCP connect timed out", WSAETIMEDOUT);
            }
            int slice = remaining < 50 ? remaining : 50;
            fd_set writefds{};
            FD_ZERO(&writefds);
            FD_SET(s.get(), &writefds);
            timeval tv{slice / 1000, (slice % 1000) * 1000};
            int sel = ::select(0, nullptr, &writefds, nullptr, &tv);
            if (sel < 0) return socket_error("connect", WSAGetLastError());
            if (sel == 0) continue;
            int so_err = 0;
            int optlen = sizeof(so_err);
            if (getsockopt(s.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &optlen) != 0) {
                return socket_error("connect", WSAGetLastError());
            }
            if (so_err != 0) return socket_error("connect", so_err);
            break;
        }
    }
    return std::move(s);
}

core::Result<TcpOutcome> probe_tcp(const std::string& host, uint16_t port, int timeout_ms,
                                   const core::CancellationToken& token) {
    const auto start = std::chrono::steady_clock::now();
    auto s = connect_socket(host, port, timeout_ms, token);
    if (!s.ok()) return s.error();
    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    return TcpOutcome{ms};
}

} // namespace netscope::platform
