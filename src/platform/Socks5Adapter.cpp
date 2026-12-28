#include "ProbeOps.hpp"
#include "SocketTls.hpp"
#include "Validation.hpp"
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace netscope::platform {
using namespace detail;

namespace {

core::ProbeError socks5_error(const std::string& message, int code = 0) {
    return core::make_error(core::ErrorCode::ProxyFailure, "socks5", message, code);
}

core::Result<HttpOutcome> socks5_connect_and_request(const std::string& host, uint16_t port,
                                                     const std::string& url,
                                                     int timeout_ms, const core::ProxySpec& proxy,
                                                     const core::CancellationToken& token) {
    const auto start = std::chrono::steady_clock::now();
    auto remaining = [&] {
        return std::max(0, timeout_ms - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count()));
    };
    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
    };
    auto s = connect_socket(proxy.host, proxy.port, remaining(), token);
    if (!s.ok()) {
        return core::make_error(core::ErrorCode::ProxyFailure, "socks5",
            "cannot connect to SOCKS5 proxy " + proxy.display(), s.error().raw_code);
    }

    if (proxy.username.size() > 255 || proxy.password.size() > 255) return socks5_error("SOCKS5 credentials too long");
    const bool auth = (!proxy.username.empty() || !proxy.password.empty());
    std::vector<BYTE> greeting = auth
        ? std::vector<BYTE>{0x05, 0x02, 0x00, 0x02}
        : std::vector<BYTE>{0x05, 0x01, 0x00};
    if (!send_all(s.value().get(), greeting.data(), greeting.size(), remaining(), token)) {
        return socks5_error("SOCKS5 greeting send failed");
    }
    std::vector<BYTE> reply;
    if (!recv_exact(s.value().get(), reply, 2, remaining(), token)) return socks5_error("SOCKS5 greeting reply failed");
    if (reply[0] != 5) return socks5_error("invalid SOCKS5 greeting version");
    BYTE method = reply[1];
    if (method == 0xFF) return socks5_error("SOCKS5 proxy rejected all auth methods", 0xFF);
    if (auth) {
        if (method != 0x02) return socks5_error("SOCKS5 proxy did not select username/password auth", method);
        std::vector<BYTE> auth_msg{0x01, static_cast<BYTE>(proxy.username.size())};
        auth_msg.insert(auth_msg.end(), proxy.username.begin(), proxy.username.end());
        auth_msg.push_back(static_cast<BYTE>(proxy.password.size()));
        auth_msg.insert(auth_msg.end(), proxy.password.begin(), proxy.password.end());
        if (!send_all(s.value().get(), auth_msg.data(), auth_msg.size(), remaining(), token)) {
            return socks5_error("SOCKS5 auth send failed");
        }
        reply.clear();
        if (!recv_exact(s.value().get(), reply, 2, remaining(), token)) return socks5_error("SOCKS5 auth reply failed");
        if (reply[0] != 1 || reply[1] != 0x00) return socks5_error("SOCKS5 authentication failed", reply[1]);
    } else if (method != 0x00) {
        return socks5_error("SOCKS5 proxy selected unsupported auth method", method);
    }

    // CONNECT with domain name (socks5h semantics: proxy performs remote DNS).
    std::vector<BYTE> req{0x05, 0x01, 0x00};
    in_addr ipv4{};
    if (InetPtonA(AF_INET, host.c_str(), &ipv4) == 1) {
        req.push_back(0x01);
        const auto* bytes = reinterpret_cast<const BYTE*>(&ipv4);
        req.insert(req.end(), bytes, bytes + 4);
    } else if (host.find(':') != std::string::npos) {
        in6_addr ipv6{};
        if (InetPtonA(AF_INET6, host.c_str(), &ipv6) == 1) {
            req.push_back(0x04);
            const auto* bytes = reinterpret_cast<const BYTE*>(&ipv6);
            req.insert(req.end(), bytes, bytes + 16);
        } else {
            return socks5_error("invalid IPv6 target host");
        }
    } else {
        if (host.size() > 255) return socks5_error("target hostname too long for SOCKS5");
        req.push_back(0x03);
        req.push_back(static_cast<BYTE>(host.size()));
        req.insert(req.end(), host.begin(), host.end());
    }
    req.push_back(static_cast<BYTE>((port >> 8) & 0xFF));
    req.push_back(static_cast<BYTE>(port & 0xFF));
    if (!send_all(s.value().get(), req.data(), req.size(), remaining(), token)) {
        return socks5_error("SOCKS5 CONNECT send failed");
    }
    reply.clear();
    if (!recv_exact(s.value().get(), reply, 4, remaining(), token)) return socks5_error("SOCKS5 CONNECT reply failed");
    if (reply[0] != 0x05) return socks5_error("invalid SOCKS5 reply version", reply[0]);
    if (reply[1] != 0x00) return socks5_error("SOCKS5 CONNECT rejected with reply code", reply[1]);
    std::size_t addr_len = 0;
    switch (reply[3]) {
        case 0x01: addr_len = 4; break;
        case 0x04: addr_len = 16; break;
        case 0x03:
            reply.clear();
            if (!recv_exact(s.value().get(), reply, 1, remaining(), token)) return socks5_error("SOCKS5 bound address length failed");
            addr_len = static_cast<std::size_t>(reply[0]);
            break;
        default: return socks5_error("invalid SOCKS5 bound address type", reply[3]);
    }
    reply.clear();
    if (!recv_exact(s.value().get(), reply, addr_len + 2, remaining(), token)) {
        return socks5_error("SOCKS5 bound address reply failed");
    }

    auto parsed = core::parse_http_url(url, host);
    if (!parsed.ok() || parsed.value().port != port) return socks5_error("invalid target URL");
    const bool secure = parsed.value().secure;
    const std::string request = build_request(parsed.value().authority(), parsed.value().request_target);
    int status = 0;

    if (!secure) {
        if (!send_all(s.value().get(), request.data(), request.size(), remaining(), token)) {
            return socks5_error("HTTP over SOCKS5 send failed");
        }
        std::vector<BYTE> plain;
        static const std::string header_end = "\r\n\r\n";
        while (plain.size() < 16384) {
            if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "socks5", "cancelled");
            if (remaining() <= 0 || !recv_chunk(s.value().get(), plain, remaining(), token)) break;
            if (std::search(plain.begin(), plain.end(), header_end.begin(), header_end.end()) != plain.end()) break;
        }
        const double ttfb = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (std::search(plain.begin(), plain.end(), header_end.begin(), header_end.end()) == plain.end() ||
            !parse_http_status(std::string(plain.begin(), plain.end()), status)) {
            return socks5_error("incomplete or invalid HTTP response over SOCKS5");
        }
        return HttpOutcome{status, ttfb, elapsed()};
    }

    TlsGuard guard;
    auto sizes = tls_handshake(s.value().get(), host, remaining(), token, guard);
    if (!sizes.ok()) return sizes.error();
    if (!tls_send(s.value().get(), guard, sizes.value(), request, remaining(), token)) {
        return core::make_error(core::ErrorCode::Timeout, "tls", "TLS request send failed");
    }
    std::string plain;
    std::vector<BYTE> encrypted;
    double ttfb = 0.0;
    bool need_read = true;
    for (int iter = 0; iter < 64 && remaining() > 0; ++iter) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "tls", "cancelled");
        if (need_read && !recv_chunk(s.value().get(), encrypted, remaining(), token)) break;
        SecBuffer bufs[4]{};
        bufs[0] = {static_cast<unsigned long>(encrypted.size()), SECBUFFER_DATA, encrypted.data()};
        SecBufferDesc desc{SECBUFFER_VERSION, 4, bufs};
        SECURITY_STATUS ss = DecryptMessage(&guard.ctx, &desc, 0, nullptr);
        if (ss == SEC_E_INCOMPLETE_MESSAGE) { need_read = true; continue; }
        if (ss != SEC_E_OK && ss != SEC_I_CONTEXT_EXPIRED) return tls_error("tls", ss);
        std::size_t extra = 0;
        for (int i = 1; i < 4; ++i) {
            if (bufs[i].BufferType == SECBUFFER_DATA && bufs[i].pvBuffer && bufs[i].cbBuffer > 0) {
                plain.append(static_cast<const char*>(bufs[i].pvBuffer), bufs[i].cbBuffer);
            } else if (bufs[i].BufferType == SECBUFFER_EXTRA) {
                extra = bufs[i].cbBuffer;
            }
        }
        encrypted.erase(encrypted.begin(), encrypted.end() - static_cast<std::ptrdiff_t>(extra));
        need_read = encrypted.empty();
        if (plain.find("\r\n\r\n") != std::string::npos || ss == SEC_I_CONTEXT_EXPIRED) break;
    }
    if (plain.find("\r\n\r\n") == std::string::npos || !parse_http_status(plain, status)) {
        return core::make_error(core::ErrorCode::ProxyFailure, "socks5",
            "invalid HTTPS response over SOCKS5 (TLS verified, proxy/remote closed or timed out)");
    }
    ttfb = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return HttpOutcome{status, ttfb, elapsed()};
}

} // namespace

core::Result<HttpOutcome> probe_socks5(const std::string& host, uint16_t port, const std::string& url,
                                      int timeout_ms, const core::ProxySpec& proxy,
                                      const core::CancellationToken& token) {
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "socks5", "cancelled");
    return socks5_connect_and_request(host, port, url, timeout_ms, proxy, token);
}

} // namespace netscope::platform
