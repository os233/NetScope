#pragma once
#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#include "ProbeOps.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <schannel.h>
#include <security.h>
#include <string>
#include <string_view>
#include <vector>

namespace netscope::platform::detail {

constexpr const wchar_t* kUnispName = UNISP_NAME_W;

inline bool wait_socket(SOCKET s, bool for_write, int timeout_ms, const core::CancellationToken& token) {
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        if (token.is_cancelled()) return false;
        int remaining = timeout_ms - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        if (remaining <= 0) return false;
        int slice = std::min(remaining, 25);
        fd_set fds{};
        FD_ZERO(&fds);
        FD_SET(s, &fds);
        timeval tv{slice / 1000, (slice % 1000) * 1000};
        int sel = for_write ? ::select(0, nullptr, &fds, nullptr, &tv)
                            : ::select(0, &fds, nullptr, nullptr, &tv);
        if (sel > 0) return true;
        if (sel < 0) return false;
    }
}

inline bool send_all(SOCKET s, const void* data, std::size_t len, int timeout_ms,
                     const core::CancellationToken& token) {
    const auto* p = static_cast<const BYTE*>(data);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    std::size_t offset = 0;
    while (offset < len) {
        const int remaining = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count());
        if (remaining <= 0 || !wait_socket(s, true, remaining, token)) return false;
        int sent = ::send(s, reinterpret_cast<const char*>(p + offset), static_cast<int>(len - offset), 0);
        if (sent <= 0) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) continue;
            return false;
        }
        offset += static_cast<std::size_t>(sent);
    }
    return true;
}

inline bool recv_exact(SOCKET s, std::vector<BYTE>& out, std::size_t count, int timeout_ms,
                       const core::CancellationToken& token) {
    const auto start = std::chrono::steady_clock::now();
    while (out.size() < count) {
        int remaining = timeout_ms - static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        if (remaining <= 0 || !wait_socket(s, false, remaining, token)) return false;
        BYTE tmp[4096];
        int got = ::recv(s, reinterpret_cast<char*>(tmp), static_cast<int>(std::min(sizeof(tmp), count - out.size())), 0);
        if (got <= 0) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) continue;
            return false;
        }
        out.insert(out.end(), tmp, tmp + got);
    }
    return true;
}

inline bool recv_chunk(SOCKET s, std::vector<BYTE>& out, int timeout_ms,
                       const core::CancellationToken& token) {
    if (!wait_socket(s, false, timeout_ms, token)) return false;
    BYTE tmp[8192];
    int got = ::recv(s, reinterpret_cast<char*>(tmp), sizeof(tmp), 0);
    if (got <= 0) return false;
    out.insert(out.end(), tmp, tmp + got);
    return true;
}

struct TlsGuard {
    CredHandle cred{};
    CtxtHandle ctx{};
    bool cred_ok = false;
    bool ctx_ok = false;
    ~TlsGuard() {
        if (ctx_ok) DeleteSecurityContext(&ctx);
        if (cred_ok) FreeCredentialsHandle(&cred);
    }
};

inline core::ProbeError tls_error(const std::string& stage, SECURITY_STATUS ss) {
    return core::make_error(core::ErrorCode::TlsVerificationFailed, stage,
        "Schannel certificate/TLS verification failed " + std::to_string(static_cast<long>(ss)),
        static_cast<int>(ss));
}

inline core::Result<SecPkgContext_StreamSizes> tls_handshake(SOCKET s, const std::string& host,
                                                             int timeout_ms, const core::CancellationToken& token,
                                                             TlsGuard& guard) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    auto remaining = [&] { return std::max(0, static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
        deadline - std::chrono::steady_clock::now()).count())); };
    SCHANNEL_CRED cred{};
    cred.dwVersion = SCHANNEL_CRED_VERSION;
    // No SCH_CRED_MANUAL_CRED_VALIDATION / SCH_CRED_NO_SERVERNAME_CHECK:
    // Schannel performs automatic chain and hostname verification.
    cred.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT | SP_PROT_TLS1_3_CLIENT;
    TimeStamp expiry{};
    SECURITY_STATUS ss = AcquireCredentialsHandleW(nullptr, const_cast<LPWSTR>(kUnispName),
        SECPKG_CRED_OUTBOUND, nullptr, &cred, nullptr, nullptr, &guard.cred, &expiry);
    if (ss != SEC_E_OK) return tls_error("tls", ss);
    guard.cred_ok = true;

    std::wstring whost;
    {
        int len = MultiByteToWideChar(CP_UTF8, 0, host.data(), static_cast<int>(host.size()), nullptr, 0);
        whost.resize(static_cast<std::size_t>(len > 0 ? len : 1), L'\0');
        if (len > 0) MultiByteToWideChar(CP_UTF8, 0, host.data(), static_cast<int>(host.size()), whost.data(), len);
    }
    const DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT |
                        ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM;
    std::vector<BYTE> in_data;
    bool first = true;
    for (int iter = 0; iter < 24; ++iter) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "tls", "cancelled");
        SecBuffer out_token{0, SECBUFFER_TOKEN, nullptr};
        SecBufferDesc out_desc{SECBUFFER_VERSION, 1, &out_token};
        SecBuffer in_token{static_cast<unsigned long>(in_data.empty() ? 0 : in_data.size()),
                           SECBUFFER_TOKEN, in_data.empty() ? nullptr : in_data.data()};
        SecBuffer in_empty{0, SECBUFFER_EMPTY, nullptr};
        SecBuffer in_bufs[2] = {in_token, in_empty};
        SecBufferDesc in_desc{SECBUFFER_VERSION, 2, in_bufs};
        DWORD ret_flags = 0;
        ss = InitializeSecurityContextW(&guard.cred, first ? nullptr : &guard.ctx,
            const_cast<SEC_WCHAR*>(whost.c_str()), flags, 0, 0, first ? nullptr : &in_desc, 0,
            &guard.ctx, &out_desc, &ret_flags, &expiry);
        first = false;
        guard.ctx_ok = true;
        if (out_token.cbBuffer > 0 && out_token.pvBuffer != nullptr) {
            bool sent = send_all(s, out_token.pvBuffer, out_token.cbBuffer, remaining(), token);
            FreeContextBuffer(out_token.pvBuffer);
            if (!sent) return core::make_error(core::ErrorCode::Timeout, "tls", "failed to send TLS handshake");
        }
        if (ss == SEC_E_OK) {
            SecPkgContext_StreamSizes sizes{};
            ss = QueryContextAttributesW(&guard.ctx, SECPKG_ATTR_STREAM_SIZES, &sizes);
            if (ss != SEC_E_OK) return tls_error("tls", ss);
            return sizes;
        }
        if (ss == SEC_E_INCOMPLETE_MESSAGE) {
            if (!recv_chunk(s, in_data, remaining(), token)) {
                return core::make_error(core::ErrorCode::Timeout, "tls", "TLS handshake timed out or peer closed");
            }
            continue;
        }
        if (ss != SEC_I_CONTINUE_NEEDED && ss != SEC_I_COMPLETE_NEEDED &&
            ss != SEC_I_COMPLETE_AND_CONTINUE) {
            return tls_error("tls", ss);
        }
        in_data.clear();
        if (!recv_chunk(s, in_data, remaining(), token)) {
            return core::make_error(core::ErrorCode::Timeout, "tls", "TLS handshake timed out or peer closed");
        }
    }
    return core::make_error(core::ErrorCode::Timeout, "tls", "TLS handshake exceeded iteration limit");
}

// Isolate record preparation so the plaintext bytes can be verified offline.
inline std::vector<BYTE> prepare_tls_record(std::string_view plaintext,
                                             std::size_t header, std::size_t trailer) {
    std::vector<BYTE> packet(header + plaintext.size() + trailer);
    if (!plaintext.empty()) {
        std::memcpy(packet.data() + header, plaintext.data(), plaintext.size());
    }
    return packet;
}

inline bool tls_send(SOCKET s, TlsGuard& guard, const SecPkgContext_StreamSizes& sizes,
                     const std::string& text, int timeout_ms, const core::CancellationToken& token) {
    std::size_t offset = 0;
    while (offset < text.size()) {
        std::size_t chunk = std::min(text.size() - offset, static_cast<std::size_t>(sizes.cbMaximumMessage));
        auto packet = prepare_tls_record(std::string_view(text).substr(offset, chunk), sizes.cbHeader, sizes.cbTrailer);
        SecBuffer bufs[4]{};
        bufs[0] = {static_cast<unsigned long>(sizes.cbHeader), SECBUFFER_STREAM_HEADER, packet.data()};
        bufs[1] = {static_cast<unsigned long>(chunk), SECBUFFER_DATA, packet.data() + sizes.cbHeader};
        bufs[2] = {static_cast<unsigned long>(sizes.cbTrailer), SECBUFFER_STREAM_TRAILER,
                   packet.data() + sizes.cbHeader + chunk};
        bufs[3] = {0, SECBUFFER_EMPTY, nullptr};
        SecBufferDesc desc{SECBUFFER_VERSION, 4, bufs};
        if (EncryptMessage(&guard.ctx, 0, &desc, 0) != SEC_E_OK) return false;
        // Schannel may shrink header/trailer lengths. Transmit only returned bytes,
        // using the actual returned pointers rather than unused buffer capacity.
        std::vector<BYTE> encrypted;
        encrypted.reserve(static_cast<std::size_t>(bufs[0].cbBuffer) +
                          bufs[1].cbBuffer + bufs[2].cbBuffer);
        for (int i = 0; i < 3; ++i) {
            if (bufs[i].cbBuffer == 0) continue;
            if (!bufs[i].pvBuffer) return false;
            const auto* bytes = static_cast<const BYTE*>(bufs[i].pvBuffer);
            encrypted.insert(encrypted.end(), bytes, bytes + bufs[i].cbBuffer);
        }
        if (!send_all(s, encrypted.data(), encrypted.size(), timeout_ms, token)) return false;
        offset += chunk;
    }
    return true;
}

inline bool parse_http_status(const std::string& plain, int& status) {
    auto pos = plain.find("HTTP/");
    if (pos == std::string::npos) return false;
    auto line_end = plain.find("\r\n", pos);
    if (line_end == std::string::npos) line_end = plain.find('\n', pos);
    std::string line = plain.substr(pos, (line_end == std::string::npos ? plain.size() : line_end) - pos);
    auto first_space = line.find(' ');
    if (first_space == std::string::npos) return false;
    auto second_space = line.find(' ', first_space + 1);
    std::string code = (second_space == std::string::npos)
        ? line.substr(first_space + 1) : line.substr(first_space + 1, second_space - first_space - 1);
    try {
        status = std::stoi(code);
        return status >= 100 && status <= 599;
    } catch (...) {
        return false;
    }
}

inline std::string build_request(const std::string& host, const std::string& path,
                                 const std::string& extra_headers = {}) {
    return "GET " + path + " HTTP/1.1\r\nHost: " + host +
           "\r\nUser-Agent: NetScope/0.1\r\nConnection: close\r\n" + extra_headers + "\r\n";
}

} // namespace netscope::platform::detail
