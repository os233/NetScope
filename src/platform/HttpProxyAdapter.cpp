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

std::string base64(const std::string& in) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    for (std::size_t i = 0; i < in.size(); i += 3) {
        unsigned int v = static_cast<unsigned char>(in[i]) << 16;
        if (i + 1 < in.size()) v |= static_cast<unsigned char>(in[i + 1]) << 8;
        if (i + 2 < in.size()) v |= static_cast<unsigned char>(in[i + 2]);
        out.push_back(table[(v >> 18) & 0x3F]);
        out.push_back(table[(v >> 12) & 0x3F]);
        out.push_back(i + 1 < in.size() ? table[(v >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < in.size() ? table[v & 0x3F] : '=');
    }
    return out;
}

std::string proxy_auth_header(const core::ProxySpec& proxy) {
    if (proxy.username.empty() && proxy.password.empty()) return {};
    return "Proxy-Authorization: Basic " + base64(proxy.username + ":" + proxy.password) + "\r\n";
}

bool read_headers_plain(SOCKET s, std::string& out, int timeout_ms,
                        const core::CancellationToken& token) {
    static const std::string end = "\r\n\r\n";
    const auto start = std::chrono::steady_clock::now();
    std::vector<BYTE> buf;
    while (buf.size() < 16384) {
        if (token.is_cancelled()) return false;
        int remaining = timeout_ms - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        if (remaining <= 0 || !recv_chunk(s, buf, remaining, token)) return false;
        if (std::search(buf.begin(), buf.end(), end.begin(), end.end()) != buf.end()) {
            out.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
            return true;
        }
    }
    return false;
}

core::ProbeError proxy_error(const std::string& msg, int raw = 0) {
    return core::make_error(core::ErrorCode::ProxyFailure, "http_proxy", msg, raw);
}

} // namespace

core::Result<HttpOutcome> probe_http_proxy(const std::string& url, int timeout_ms,
                                           const core::ProxySpec& proxy,
                                           const core::CancellationToken& token) {
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "http_proxy", "cancelled");

    const auto start = std::chrono::steady_clock::now();
    auto remaining = [&] {
        return std::max(0, timeout_ms - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count()));
    };
    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
    };

    auto parsed = core::parse_http_url(url);
    if (!parsed.ok()) return parsed.error();
    const bool secure = parsed.value().secure;
    const auto& host = parsed.value().host;
    const auto& path = parsed.value().request_target;
    const auto authority = parsed.value().authority();
    const std::string auth = proxy_auth_header(proxy);

    // Never inherit system proxy and never fall back to direct: connect only to the explicit proxy.
    auto s = connect_socket(proxy.host, proxy.port, remaining(), token);
    if (!s.ok()) {
        return proxy_error("cannot connect to explicit HTTP proxy " + proxy.display(), s.error().raw_code);
    }
    SOCKET sock = s.value().get();

    int status = 0;
    double ttfb = 0.0;
    if (!secure) {
        // RFC 7230 absolute-form request target tells the proxy the origin server.
        const std::string req = "GET " + parsed.value().absolute() + " HTTP/1.1\r\nHost: " + authority +
            "\r\nUser-Agent: NetScope/0.1\r\nConnection: close\r\n" + auth + "\r\n";
        if (!send_all(sock, req.data(), req.size(), remaining(), token)) {
            return proxy_error("failed to send HTTP request to explicit proxy");
        }
        std::string headers;
        if (!read_headers_plain(sock, headers, remaining(), token)) {
            return proxy_error("no HTTP response from explicit proxy");
        }
        if (!parse_http_status(headers, status)) {
            return proxy_error("invalid HTTP response from explicit proxy");
        }
        ttfb = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return HttpOutcome{status, ttfb, elapsed(), status == 407};
    }

    // HTTPS: explicit CONNECT tunnel, then Schannel TLS with full certificate/hostname validation.
    const std::string connect_req = "CONNECT " + authority + " HTTP/1.1\r\nHost: " + authority +
        "\r\nUser-Agent: NetScope/0.1\r\n" + auth + "\r\n";
    if (!send_all(sock, connect_req.data(), connect_req.size(), remaining(), token)) {
        return proxy_error("failed to send CONNECT to explicit HTTP proxy");
    }
    std::string headers;
    if (!read_headers_plain(sock, headers, remaining(), token)) {
        return proxy_error("no CONNECT response from explicit HTTP proxy");
    }
    if (!parse_http_status(headers, status)) {
        return proxy_error("invalid CONNECT response from explicit HTTP proxy");
    }
    if (status != 200) {
        return proxy_error("explicit HTTP proxy rejected CONNECT with status " + std::to_string(status), status);
    }

    TlsGuard guard;
    auto sizes = tls_handshake(sock, host, remaining(), token, guard);
    if (!sizes.ok()) return sizes.error();
    const std::string req = build_request(authority, path);
    if (!tls_send(sock, guard, sizes.value(), req, remaining(), token)) {
        return proxy_error("failed to send TLS request over CONNECT tunnel");
    }

    std::string plain;
    std::vector<BYTE> encrypted;
    bool need_read = true;
    for (int iter = 0; iter < 64 && remaining() > 0; ++iter) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "tls", "cancelled");
        if (need_read && !recv_chunk(sock, encrypted, remaining(), token)) break;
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
        return proxy_error("invalid HTTPS response over HTTP CONNECT (TLS verified, remote closed or timed out)");
    }
    ttfb = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return HttpOutcome{status, ttfb, elapsed()};
}

} // namespace netscope::platform
