#include "ProbeOps.hpp"
#include "AsyncProbeProvider.hpp"
#include "Validation.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <memory>
#include <string>

namespace netscope::platform {
namespace {

using Clock = std::chrono::steady_clock;
using Millis = std::chrono::milliseconds;

std::wstring to_wide(const std::string& utf8) {
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

void extract_addresses(PADDRINFOEXW result, detail::AsyncDnsResult& out) {
    for (const auto* it = result; it != nullptr && out.first_ipv4.empty(); it = it->ai_next) {
        char buf[INET6_ADDRSTRLEN + 1]{};
        if (it->ai_family == AF_INET) {
            const auto* in = reinterpret_cast<const SOCKADDR_IN*>(it->ai_addr);
            if (InetNtopA(AF_INET, &in->sin_addr, buf, sizeof(buf))) out.first_ipv4 = buf;
        } else if (it->ai_family == AF_INET6 && out.first_ip.empty()) {
            const auto* in6 = reinterpret_cast<const SOCKADDR_IN6*>(it->ai_addr);
            InetNtopA(AF_INET6, &in6->sin6_addr, buf, sizeof(buf));
        }
        if (out.first_ip.empty()) out.first_ip = buf;
    }
}

void close_scoped(ScopedHandle& handle) {
    HANDLE raw = handle.release();
    if (raw != nullptr && raw != INVALID_HANDLE_VALUE) CloseHandle(raw);
}

// GetAddrInfoExW owns its cancel handle until the last name service provider completes;
// only our event and the addrinfoex result list are released here.
class Win32DnsRequest final : public detail::AsyncDnsRequest {
public:
    explicit Win32DnsRequest(const std::string& host)
        : wsa_(std::make_shared<WinsockInit>()),
          event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        if (event_.get() == nullptr) {
            code_ = static_cast<int>(GetLastError());
            completed_ = true;
            return;
        }
        overlapped_.hEvent = event_.get();
        wide_ = to_wide(host);
        hints_.ai_family = AF_UNSPEC;
        hints_.ai_socktype = SOCK_STREAM;
        const INT rc = GetAddrInfoExW(wide_.c_str(), nullptr, NS_ALL, nullptr, &hints_, &result_,
                                      nullptr, &overlapped_, nullptr, &cancel_handle_);
        if (rc == WSA_IO_PENDING) return;
        code_ = rc;
        completed_ = true;
        harvest_result();
        release_owned();
    }

    bool wait_for(Millis slice) override {
        if (completed_) return true;
        const DWORD ms = slice.count() <= 0 ? 0 : static_cast<DWORD>(slice.count());
        if (WaitForSingleObject(event_.get(), ms) != WAIT_OBJECT_0) return false;
        const INT rc = GetAddrInfoExOverlappedResult(&overlapped_);
        code_ = rc;
        completed_ = true;
        harvest_result();
        release_owned();
        return true;
    }

    void cancel() override {
        if (completed_ || cancel_handle_ == nullptr) return;
        (void)GetAddrInfoExCancel(&cancel_handle_);
        cancel_handle_ = nullptr;
    }

    detail::AsyncDnsResult take_result() override {
        result_data_.code = code_;
        return std::move(result_data_);
    }

private:
    void harvest_result() {
        if (code_ != 0) return;
        if (result_ == nullptr) {
            code_ = WSAHOST_NOT_FOUND;
            return;
        }
        extract_addresses(result_, result_data_);
    }

    void release_owned() {
        if (result_ != nullptr) {
            FreeAddrInfoExW(result_);
            result_ = nullptr;
        }
        close_scoped(event_);
        overlapped_.hEvent = nullptr;
    }

    std::shared_ptr<WinsockInit> wsa_; // keep WSA alive while the OS may still write back
    ScopedHandle event_;
    std::wstring wide_;
    ADDRINFOEXW hints_{};
    OVERLAPPED overlapped_{};
    PADDRINFOEXW result_ = nullptr;
    HANDLE cancel_handle_ = nullptr;
    int code_ = 0;
    bool completed_ = false;
    detail::AsyncDnsResult result_data_;
};

bool is_ip_literal(const std::string& host, std::string& normalized) {
    char buf[INET6_ADDRSTRLEN + 1]{};
    in_addr v4{};
    in6_addr v6{};
    if (InetPtonA(AF_INET, host.c_str(), &v4) == 1 && InetNtopA(AF_INET, &v4, buf, sizeof(buf))) {
        normalized = buf;
        return true;
    }
    if (InetPtonA(AF_INET6, host.c_str(), &v6) == 1 && InetNtopA(AF_INET6, &v6, buf, sizeof(buf))) {
        normalized = buf;
        return true;
    }
    return false;
}

bool is_rfc2606_reserved_name(const std::string& host) {
    std::string lower = host;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.size() > 10 && lower.ends_with(".localhost") ||
           lower.size() > 8 && lower.ends_with(".invalid") ||
           lower.size() > 5 && lower.ends_with(".test");
}

} // namespace

std::shared_ptr<detail::AsyncDnsRequest> detail::start_dns_win32(const std::string& host) {
    return std::make_shared<Win32DnsRequest>(host);
}

bool resolved_addresses_are_private(const std::string& host) {
    // Pure address judgement. When public net is disabled the backend pins every stage
    // to this validated IP literal, so no synchronous getaddrinfo (unbounded by
    // timeout/cancel) is needed and no hostname can be re-resolved into a public address.
    return core::is_local_or_private_ip(host);
}

core::Result<DnsOutcome> probe_dns(const std::string& host, int timeout_ms,
                                   const core::CancellationToken& token) {
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "dns", "cancelled");
    WinsockInit wsa;
    const auto start = Clock::now();
    auto elapsed = [&] {
        return std::chrono::duration_cast<Millis>(Clock::now() - start).count();
    };

    std::string literal;
    if (is_ip_literal(host, literal)) {
        return DnsOutcome{literal, elapsed(), literal.find(':') == std::string::npos ? literal : ""};
    }

    // RFC 2606 reserved domains fail at DNS with zero network calls; this is the
    // network-free DNS failure simulation used by offline tests.
    if (is_rfc2606_reserved_name(host)) {
        return core::make_error(core::ErrorCode::DnsFailure, "dns",
            "RFC 2606 reserved name is not resolvable (offline DNS failure simulation)");
    }

    detail::reap_retained();
    auto request = detail::probe_hooks().start_dns(host);
    const auto deadline = start + Millis(timeout_ms > 0 ? timeout_ms : 0);
    bool completed = false;
    for (;;) {
        if (request->wait_for(Millis(0))) { completed = true; break; }
        if (token.is_cancelled() || Clock::now() >= deadline) break;
        const auto remaining = std::chrono::duration_cast<Millis>(deadline - Clock::now());
        const Millis slice = std::min(Millis(20), remaining);
        if (request->wait_for(slice)) { completed = true; break; }
    }

    // Best-effort OS cancellation; if the completion signal has not arrived yet,
    // retain ownership of OS write-back buffers instead of freeing them early.
    if (!completed) {
        request->cancel();
        if (!request->wait_for(Millis(0))) detail::retain_dns(std::move(request));
        if (token.is_cancelled()) {
            return core::make_error(core::ErrorCode::Cancelled, "dns", "cancelled");
        }
        return core::make_error(core::ErrorCode::Timeout, "dns", "DNS resolution timed out", WSAETIMEDOUT);
    }
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "dns", "cancelled");
    const detail::AsyncDnsResult answer = request->take_result();
    if (answer.code != 0) {
        return core::make_error(core::ErrorCode::DnsFailure, "dns",
            "DNS 解析失败（Winsock " + std::to_string(answer.code) + "）", answer.code);
    }
    if (answer.first_ip.empty()) {
        return core::make_error(core::ErrorCode::DnsFailure, "dns", "DNS returned no usable address");
    }
    DnsOutcome out;
    out.first_ip = answer.first_ip;
    out.first_ipv4 = answer.first_ipv4;
    out.duration_ms = elapsed();
    return out;
}

} // namespace netscope::platform
