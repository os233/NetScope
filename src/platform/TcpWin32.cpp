#include "ProbeOps.hpp"
#include <chrono>

namespace netscope::platform {
namespace {

int socket_address(const std::string& ip, uint16_t port, SOCKADDR_STORAGE& addr) {
    auto* v4 = reinterpret_cast<SOCKADDR_IN*>(&addr);
    if (InetPtonA(AF_INET, ip.c_str(), &v4->sin_addr) == 1) {
        v4->sin_family = AF_INET;
        v4->sin_port = htons(port);
        return sizeof(*v4);
    }
    auto* v6 = reinterpret_cast<SOCKADDR_IN6*>(&addr);
    if (InetPtonA(AF_INET6, ip.c_str(), &v6->sin6_addr) == 1) {
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(port);
        return sizeof(*v6);
    }
    return 0;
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
    int len = socket_address(host, port, addr);
    if (!len) {
        auto dns = probe_dns(host, timeout_ms, token);
        if (!dns.ok()) return dns.error();
        len = socket_address(dns->first_ip, port, addr);
        if (!len) return core::make_error(core::ErrorCode::DnsFailure, "connect", "invalid connect address");
    }
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "connect", "cancelled");

    ScopedSocket s(::socket(addr.ss_family, SOCK_STREAM, IPPROTO_TCP));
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
            // Winsock signals failed non-blocking connects in the exception set.
            fd_set exceptfds = writefds;
            timeval tv{slice / 1000, (slice % 1000) * 1000};
            int sel = ::select(0, nullptr, &writefds, &exceptfds, &tv);
            if (sel < 0) return socket_error("connect", WSAGetLastError());
            if (sel == 0) continue;
            int so_err = 0;
            int optlen = sizeof(so_err);
            if (getsockopt(s.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &optlen) != 0) {
                return socket_error("connect", WSAGetLastError());
            }
            if (so_err != 0) return socket_error("connect", so_err);
            if (FD_ISSET(s.get(), &exceptfds)) {
                return core::make_error(core::ErrorCode::Unreachable, "connect", "TCP connect failed");
            }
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
