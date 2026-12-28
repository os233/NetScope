#include "ProbeOps.hpp"
#include "Validation.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace netscope::platform {
namespace {

struct DnsState {
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    int code = 0;
    std::string first_ip;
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

bool resolved_addresses_are_private(const std::string& host) {
    // Pure address judgement. When public net is disabled the backend pins every stage
    // to this validated IP literal, so no synchronous getaddrinfo (unbounded by
    // timeout/cancel) is needed and no hostname can be re-resolved into a public address.
    return core::is_local_or_private_ip(host);
}

core::Result<DnsOutcome> probe_dns(const std::string& host, int timeout_ms,
                                   const core::CancellationToken& token) {
    WinsockInit wsa;
    const auto start = std::chrono::steady_clock::now();
    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
    };

    std::string literal;
    if (is_ip_literal(host, literal)) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "dns", "cancelled");
        return DnsOutcome{literal, elapsed()};
    }

    // RFC 2606 reserved domains fail at DNS with zero network calls; this is the
    // network-free DNS failure simulation used by offline tests.
    if (is_rfc2606_reserved_name(host)) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "dns", "cancelled");
        return core::make_error(core::ErrorCode::DnsFailure, "dns",
            "RFC 2606 reserved name is not resolvable (offline DNS failure simulation)");
    }

    // getaddrinfo cannot be cancelled; run it on an owned detached worker and abandon
    // late results safely via shared_ptr.
    auto state = std::make_shared<DnsState>();
    std::thread([host, state]() {
        WinsockInit worker_wsa;
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* result = nullptr;
        int code = getaddrinfo(host.c_str(), nullptr, &hints, &result);
        std::string ip;
        if (code == 0 && result != nullptr) {
            char buf[INET6_ADDRSTRLEN + 1]{};
            if (result->ai_family == AF_INET) {
                const auto* in = reinterpret_cast<const SOCKADDR_IN*>(result->ai_addr);
                InetNtopA(AF_INET, &in->sin_addr, buf, sizeof(buf));
            } else if (result->ai_family == AF_INET6) {
                const auto* in6 = reinterpret_cast<const SOCKADDR_IN6*>(result->ai_addr);
                InetNtopA(AF_INET6, &in6->sin6_addr, buf, sizeof(buf));
            }
            ip = buf;
        }
        if (result != nullptr) freeaddrinfo(result);
        {
            std::lock_guard<std::mutex> lock(state->mu);
            state->code = code;
            state->first_ip = std::move(ip);
            state->done = true;
        }
        state->cv.notify_one();
    }).detach();

    std::unique_lock<std::mutex> lock(state->mu);
    while (!state->done) {
        if (token.is_cancelled()) {
            return core::make_error(core::ErrorCode::Cancelled, "dns", "cancelled");
        }
        if (elapsed() >= timeout_ms) {
            return core::make_error(core::ErrorCode::Timeout, "dns", "DNS resolution timed out", WSAETIMEDOUT);
        }
        state->cv.wait_for(lock, std::chrono::milliseconds(20));
    }
    if (state->code != 0) {
        return core::make_error(core::ErrorCode::DnsFailure, "dns",
            "getaddrinfo failed: " + std::string(gai_strerrorA(state->code)), state->code);
    }
    if (state->first_ip.empty()) {
        return core::make_error(core::ErrorCode::DnsFailure, "dns", "DNS returned no usable address");
    }
    return DnsOutcome{state->first_ip, elapsed()};
}

} // namespace netscope::platform
