#include "ProbeOps.hpp"
#include <icmpapi.h>
#include <iphlpapi.h>
#include <algorithm>
#include <chrono>

namespace netscope::platform {
namespace {

bool resolve_ipv4(const std::string& host, in_addr& out) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = 0; // address resolution only; ICMP uses IcmpSendEcho
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) return false;
    out = reinterpret_cast<const SOCKADDR_IN*>(result->ai_addr)->sin_addr;
    freeaddrinfo(result);
    return true;
}

bool sleep_slice(const core::CancellationToken& token, int ms) {
    int remaining = ms;
    while (remaining > 0) {
        int slice = std::min(remaining, 25);
        if (!token.wait_for(std::chrono::milliseconds(slice))) return false;
        remaining -= slice;
    }
    return true;
}

} // namespace

core::Result<IcmpOutcome> probe_icmp(const std::string& host, int samples, int interval_ms,
                                    int timeout_ms, const core::CancellationToken& token) {
    WinsockInit wsa;
    in_addr dest{};
    if (!resolve_ipv4(host, dest)) {
        return core::make_error(core::ErrorCode::DnsFailure, "icmp", "cannot resolve IPv4 target for ICMP");
    }

    std::unique_ptr<void, decltype(&IcmpCloseHandle)> icmp(IcmpCreateFile(), &IcmpCloseHandle);
    if (icmp.get() == nullptr || icmp.get() == INVALID_HANDLE_VALUE) {
        return core::make_error(core::ErrorCode::Internal, "icmp", "IcmpCreateFile failed", static_cast<int>(GetLastError()));
    }

    const int per_sample_timeout = std::min(timeout_ms, 1000);
    const auto total_budget_ms = timeout_ms + samples * (interval_ms + per_sample_timeout) + 500;
    const auto start = std::chrono::steady_clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
    };

    IcmpOutcome out;
    constexpr char payload[] = "NetScope";
    constexpr USHORT payload_len = sizeof(payload);

    for (int i = 0; i < samples; ++i) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
        if (i > 0 && interval_ms > 0 && !sleep_slice(token, interval_ms)) {
            return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
        }
        if (elapsed_ms() > total_budget_ms) break;
        ++out.sent;
        char reply_buf[sizeof(ICMP_ECHO_REPLY) + 64]{};
        DWORD count = IcmpSendEcho(icmp.get(), dest.S_un.S_addr,
            const_cast<LPVOID>(static_cast<const void*>(payload)), payload_len,
            nullptr, reply_buf, sizeof(reply_buf), static_cast<DWORD>(per_sample_timeout));
        if (count > 0) {
            auto* reply = reinterpret_cast<PICMP_ECHO_REPLY>(reply_buf);
            out.last_status_code = static_cast<int>(reply->Status);
            if (reply->Status == IP_SUCCESS) {
                ++out.received;
                out.rtt_ms.push_back(static_cast<double>(reply->RoundTripTime));
            }
        } else {
            out.last_status_code = static_cast<int>(GetLastError());
        }
    }
    out.duration_ms = elapsed_ms();
    return out;
}

} // namespace netscope::platform
