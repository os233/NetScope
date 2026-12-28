#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#include "MockServer.hpp"
#include "ProbeOps.hpp"
#include "CancellationToken.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>
#include <schannel.h>
#include <security.h>
#include <wincrypt.h>

namespace netscope::mock {
namespace {

const platform::WinsockInit& winsock() {
    static const platform::WinsockInit init;
    return init;
}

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

bool send_all(SOCKET s, const void* data, std::size_t len) {
    const auto* p = static_cast<const BYTE*>(data);
    std::size_t off = 0;
    while (off < len) {
        int sent = ::send(s, reinterpret_cast<const char*>(p + off), static_cast<int>(len - off), 0);
        if (sent <= 0) return false;
        off += static_cast<std::size_t>(sent);
    }
    return true;
}

bool recv_some(SOCKET s, std::vector<BYTE>& buf, std::size_t max_total) {
    BYTE tmp[4096];
    int got = ::recv(s, reinterpret_cast<char*>(tmp), sizeof(tmp), 0);
    if (got <= 0) return false;
    buf.insert(buf.end(), tmp, tmp + got);
    return buf.size() < max_total;
}

bool sleep_stop(const std::atomic<bool>& stop, int ms) {
    const auto start = std::chrono::steady_clock::now();
    while (!stop.load()) {
        int elapsed = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        if (elapsed >= ms) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(25, ms - elapsed)));
    }
    return false;
}

} // namespace

MockServer::MockServer(uint16_t requested_port) {
    winsock();
    listener_.reset(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    SOCKADDR_IN addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.S_un.S_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(requested_port);
    if (::bind(listener_.get(), reinterpret_cast<SOCKADDR*>(&addr), sizeof(addr)) != 0) return;
    int len = sizeof(addr);
    if (::getsockname(listener_.get(), reinterpret_cast<SOCKADDR*>(&addr), &len) == 0) {
        port_ = ntohs(addr.sin_port);
    }
    u_long nonblocking = 1;
    ioctlsocket(listener_.get(), FIONBIO, &nonblocking);
    ::listen(listener_.get(), SOMAXCONN);
}

MockServer::~MockServer() {
    stop_.store(true);
    if (accept_thread_.joinable()) accept_thread_.join();
    std::lock_guard<std::mutex> lock(threads_mu_);
    for (auto& t : handlers_) {
        if (t.joinable()) t.join();
    }
}

void MockServer::run_accept_loop(const std::function<void(ScopedSocket)>& handler) {
    accept_thread_ = std::thread([this, handler]() {
        while (!stop_.load()) {
            fd_set fds{};
            FD_ZERO(&fds);
            FD_SET(listener_.get(), &fds);
            timeval tv{0, 50000};
            int sel = ::select(0, &fds, nullptr, nullptr, &tv);
            if (sel <= 0) continue;
            SOCKET client = ::accept(listener_.get(), nullptr, nullptr);
            if (client == INVALID_SOCKET) continue;
            std::lock_guard<std::mutex> lock(threads_mu_);
            handlers_.emplace_back([this, handler, client]() {
                ++active_;
                ScopedSocket s(client);
                handler(std::move(s));
                --active_;
            });
        }
    });
}

HttpMock::HttpMock(uint16_t port, int status, int delay_ms, int body_delay_ms) : MockServer(port) {
    run_accept_loop([this, status, delay_ms, body_delay_ms](ScopedSocket s) {
        if (!wait_readable(s.get(), 3000, stop_)) return;
        char buf[4096];
        (void)::recv(s.get(), buf, sizeof(buf), 0);
        if (delay_ms > 0 && !sleep_stop(stop_, delay_ms)) return;
        std::string body = "OK";
        std::string resp = "HTTP/1.1 " + std::to_string(status) + " Mock\r\n"
            "Content-Type: text/plain\r\nContent-Length: " + std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n";
        if (!send_all(s.get(), resp.data(), resp.size())) return;
        if (body_delay_ms > 0 && !sleep_stop(stop_, body_delay_ms)) return;
        (void)send_all(s.get(), body.data(), body.size());
        ::shutdown(s.get(), SD_SEND);
    });
}

TcpBlackholeMock::TcpBlackholeMock(uint16_t port) : MockServer(port) {
    run_accept_loop([this](ScopedSocket s) {
        while (!stop_.load()) {
            if (!wait_readable(s.get(), 25, stop_)) continue;
            char buf[4096];
            if (::recv(s.get(), buf, sizeof(buf), 0) <= 0) return;
        }
    });
}

Socks5Mock::Socks5Mock(uint16_t port, int reply_code, int delay_ms, bool require_auth, int bound_type)
    : MockServer(port) {
    run_accept_loop([this, reply_code, delay_ms, require_auth, bound_type](ScopedSocket client) {
        if (!wait_readable(client.get(), 3000, stop_)) return;
        std::vector<BYTE> buf;
        if (!recv_some(client.get(), buf, 512) || buf.size() < 2 || buf[0] != 0x05) return;
        std::size_t need = 2 + static_cast<std::size_t>(buf[1]);
        while (buf.size() < need && wait_readable(client.get(), 2000, stop_)) {
            if (!recv_some(client.get(), buf, 512)) break;
        }
        if (buf.size() < need) return;
        bool has_auth = std::find(buf.begin() + 2, buf.begin() + static_cast<long>(need), 0x02) != buf.begin() + static_cast<long>(need);
        if (require_auth && !has_auth) {
            const BYTE deny[2] = {0x05, 0xFF};
            (void)send_all(client.get(), deny, sizeof(deny));
            return;
        }
        const BYTE method = require_auth ? static_cast<BYTE>(0x02) : static_cast<BYTE>(0x00);
        const BYTE method_reply[2] = {0x05, method};
        if (!send_all(client.get(), method_reply, sizeof(method_reply))) return;
        if (require_auth) {
            buf.clear();
            if (!wait_readable(client.get(), 3000, stop_)) return;
            if (!recv_some(client.get(), buf, 512) || buf.empty() || buf[0] != 0x01) return;
            std::size_t auth_need = 2 + static_cast<std::size_t>(buf[1]);
            while (buf.size() < auth_need && wait_readable(client.get(), 2000, stop_)) {
                if (!recv_some(client.get(), buf, 512)) break;
            }
            if (buf.size() < auth_need) return;
            std::size_t pass_len = static_cast<std::size_t>(buf[2 + buf[1]]);
            if (buf.size() < auth_need + pass_len) return;
            const BYTE ok[2] = {0x01, 0x00};
            if (!send_all(client.get(), ok, sizeof(ok))) return;
        }

        buf.clear();
        if (!wait_readable(client.get(), 3000, stop_)) return;
        if (!recv_some(client.get(), buf, 1024) || buf.size() < 4) return;
        std::size_t addr_len = 0;
        switch (buf[3]) {
            case 0x01: addr_len = 4; break;
            case 0x04: addr_len = 16; break;
            case 0x03: addr_len = 1 + static_cast<std::size_t>(buf[4]); break;
            default: return;
        }
        std::size_t req_need = 4 + addr_len + 2;
        while (buf.size() < req_need && wait_readable(client.get(), 2000, stop_)) {
            if (!recv_some(client.get(), buf, 1024)) break;
        }
        if (buf.size() < req_need) return;
        if (delay_ms > 0 && !sleep_stop(stop_, delay_ms)) return;

        if (reply_code != 0) {
            const BYTE fail[10] = {0x05, static_cast<BYTE>(reply_code), 0x00, 0x01, 0, 0, 0, 0, 0, 0};
            (void)send_all(client.get(), fail, sizeof(fail));
            return;
        }

        std::string target_host;
        if (buf[3] == 0x03) target_host.assign(reinterpret_cast<const char*>(buf.data() + 5), addr_len - 1);
        else if (buf[3] == 0x01) target_host = std::to_string(buf[4]) + "." + std::to_string(buf[5]) + "." +
                                                 std::to_string(buf[6]) + "." + std::to_string(buf[7]);
        else target_host = "::1";
        const uint16_t target_port = static_cast<uint16_t>((buf[req_need - 2] << 8) | buf[req_need - 1]);
        auto upstream = platform::connect_socket(target_host, target_port, 2000, core::CancellationToken{});
        if (!upstream.ok()) {
            const BYTE fail[10] = {0x05, 0x05, 0x00, 0x01, 0, 0, 0, 0, 0, 0};
            (void)send_all(client.get(), fail, sizeof(fail));
            return;
        }
        std::vector<BYTE> success{5, 0, 0, static_cast<BYTE>(bound_type)};
        if (bound_type == 1) success.insert(success.end(), {127, 0, 0, 1});
        else if (bound_type == 4) { success.insert(success.end(), 15, 0); success.push_back(1); }
        else { success.insert(success.end(), {4, 'm', 'o', 'c', 'k'}); }
        success.insert(success.end(), {0, 0});
        if (!send_all(client.get(), success.data(), success.size())) return;

        while (!stop_.load()) {
            fd_set readfds{};
            FD_ZERO(&readfds);
            FD_SET(client.get(), &readfds);
            FD_SET(upstream->get(), &readfds);
            timeval tv{0, 25000};
            int sel = ::select(0, &readfds, nullptr, nullptr, &tv);
            if (sel <= 0) continue;
            bool closed = false;
            if (FD_ISSET(client.get(), &readfds)) {
                char tmp[4096];
                int n = ::recv(client.get(), tmp, sizeof(tmp), 0);
                if (n <= 0) closed = true;
                else if (!send_all(upstream->get(), tmp, static_cast<std::size_t>(n))) closed = true;
            }
            if (FD_ISSET(upstream->get(), &readfds)) {
                char tmp[4096];
                int n = ::recv(upstream->get(), tmp, sizeof(tmp), 0);
                if (n <= 0) closed = true;
                else if (!send_all(client.get(), tmp, static_cast<std::size_t>(n))) closed = true;
            }
            if (closed) break;
        }
    });
}

namespace {

struct CertDeleter {
    PCCERT_CONTEXT ctx = nullptr;
    std::wstring container;
    ~CertDeleter() {
        if (ctx) CertFreeCertificateContext(ctx);
        if (!container.empty()) {
            HCRYPTPROV prov = 0;
            if (CryptAcquireContextW(&prov, container.c_str(), nullptr, PROV_RSA_FULL, CRYPT_DELETEKEYSET)) {
                CryptReleaseContext(prov, 0);
            }
        }
    }
};

bool create_self_signed(CertDeleter& holder) {
    static std::atomic<unsigned long long> seq{0};
    holder.container = L"NetScopeMockTLS_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                       std::to_wstring(GetTickCount64()) + L"_" + std::to_wstring(++seq);
    CRYPT_KEY_PROV_INFO key_info{};
    key_info.pwszContainerName = const_cast<wchar_t*>(holder.container.c_str());
    key_info.dwProvType = PROV_RSA_AES;
    key_info.dwKeySpec = AT_KEYEXCHANGE;
    key_info.dwFlags = 0;
    const char* name = "CN=netscope-local-mock.invalid";
    DWORD cb = 0;
    if (!CertStrToNameA(X509_ASN_ENCODING, name, CERT_X500_NAME_STR, nullptr, nullptr, &cb, nullptr)) return false;
    std::vector<BYTE> encoded(cb);
    if (!CertStrToNameA(X509_ASN_ENCODING, name, CERT_X500_NAME_STR, nullptr, encoded.data(), &cb, nullptr)) return false;
    CERT_NAME_BLOB subject{};
    subject.cbData = cb;
    subject.pbData = encoded.data();
    holder.ctx = CertCreateSelfSignCertificate(0, &subject, 0, &key_info, nullptr, nullptr, nullptr, nullptr);
    return holder.ctx != nullptr;
}

} // namespace

TlsSelfSignedMock::TlsSelfSignedMock(uint16_t port) : MockServer(port) {
    run_accept_loop([this](ScopedSocket s) {
        CertDeleter cert;
        if (!create_self_signed(cert)) return;
        SCHANNEL_CRED cred{};
        cred.dwVersion = SCHANNEL_CRED_VERSION;
        cred.dwFlags = SCH_CRED_NO_DEFAULT_CREDS;
        cred.grbitEnabledProtocols = SP_PROT_TLS1_2_SERVER | SP_PROT_TLS1_3_SERVER;
        cred.cCreds = 1;
        PCCERT_CONTEXT certs[1] = {cert.ctx};
        cred.paCred = certs;
        CredHandle cred_handle{};
        TimeStamp expiry{};
        if (AcquireCredentialsHandleA(nullptr, const_cast<LPSTR>(UNISP_NAME_A), SECPKG_CRED_INBOUND,
                nullptr, &cred, nullptr, nullptr, &cred_handle, &expiry) != SEC_E_OK) {
            return;
        }
        struct CredGuard {
            CredHandle h;
            ~CredGuard() { FreeCredentialsHandle(&h); }
        } cred_guard{cred_handle};

        CtxtHandle ctx{};
        bool ctx_ok = false;
        struct CtxGuard {
            CtxtHandle h;
            bool& ok;
            ~CtxGuard() { if (ok) DeleteSecurityContext(&h); }
        } ctx_guard{ctx, ctx_ok};

        std::vector<BYTE> in_data;
        const DWORD flags = ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT |
                            ASC_REQ_CONFIDENTIALITY | ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM;
        for (int iter = 0; iter < 24 && !stop_.load(); ++iter) {
            if (!wait_readable(s.get(), 3000, stop_)) return;
            if (!recv_some(s.get(), in_data, 32768)) return;
            SecBuffer in_bufs[2]{};
            in_bufs[0] = {static_cast<unsigned long>(in_data.size()), SECBUFFER_TOKEN, in_data.data()};
            SecBufferDesc in_desc{SECBUFFER_VERSION, 2, in_bufs};
            SecBuffer out_buf{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc out_desc{SECBUFFER_VERSION, 1, &out_buf};
            DWORD ret_flags = 0;
            SECURITY_STATUS ss =             AcceptSecurityContext(&cred_handle, ctx_ok ? &ctx : nullptr,
                &in_desc, flags, 0, &ctx, &out_desc, &ret_flags, &expiry);
            ctx_ok = true;
            if (out_buf.cbBuffer > 0 && out_buf.pvBuffer) {
                bool ok = send_all(s.get(), out_buf.pvBuffer, out_buf.cbBuffer);
                FreeContextBuffer(out_buf.pvBuffer);
                if (!ok) return;
            }
            if (ss == SEC_E_INCOMPLETE_MESSAGE) continue; // keep buffered bytes for next read
            in_data.clear();
            if (ss == SEC_E_OK) break;
            if (ss != SEC_I_CONTINUE_NEEDED) return;
        }
        // Handshake complete; WinHTTP will reject the self-signed certificate before any HTTP response.
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    });
}

} // namespace netscope::mock
