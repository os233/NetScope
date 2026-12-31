#include "ProbeOps.hpp"
#include "AsyncProbeProvider.hpp"
#include <icmpapi.h>
#include <iphlpapi.h>
#include <algorithm>
#include <chrono>
#include <memory>
#include <vector>

namespace netscope::platform {
namespace {

using Clock = std::chrono::steady_clock;
using Millis = std::chrono::milliseconds;
#ifdef _WIN64
using ReplyRecord = ICMP_ECHO_REPLY32;
#else
using ReplyRecord = ICMP_ECHO_REPLY;
#endif

struct IcmpCloser {
    void operator()(HANDLE h) const noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) IcmpCloseHandle(h);
    }
};

void close_scoped(ScopedHandle& handle) {
    HANDLE raw = handle.release();
    if (raw != nullptr && raw != INVALID_HANDLE_VALUE) CloseHandle(raw);
}

// IcmpSendEcho2 writes reply data and an IO_STATUS_BLOCK into ReplyBuffer
// asynchronously; keep the buffer, event and ICMP handle alive until the event signals.
class Win32IcmpRequest final : public detail::AsyncIcmpRequest {
public:
    Win32IcmpRequest(uint32_t dest_ipv4, const void* payload, uint16_t payload_len, uint32_t timeout_ms)
        : payload_(static_cast<const char*>(payload), static_cast<const char*>(payload) + payload_len),
          icmp_(IcmpCreateFile()),
          event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          reply_size_(sizeof(ICMP_ECHO_REPLY) + payload_len + 8 + 64) {
        if (icmp_.get() == nullptr || icmp_.get() == INVALID_HANDLE_VALUE || event_.get() == nullptr) {
            error_ = static_cast<int>(GetLastError());
            reply_.status = error_;
            reply_.setup_failed = true;
            completed_ = true;
            release_owned();
            return;
        }
        reply_buffer_.reset(new char[reply_size_]);
        const DWORD sent = IcmpSendEcho2(icmp_.get(), event_.get(), nullptr, nullptr,
            dest_ipv4, payload_.data(), payload_len, nullptr,
            reply_buffer_.get(), reply_size_, timeout_ms);
        if (sent != 0) {
            parse(IcmpParseReplies(reply_buffer_.get(), reply_size_));
            completed_ = true;
            release_owned();
        } else {
            const DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING && err != NO_ERROR) {
                error_ = static_cast<int>(err);
                reply_.status = error_;
                completed_ = true;
                release_owned();
            }
        }
    }

    bool wait_for(Millis slice) override {
        if (completed_) return true;
        const DWORD ms = slice.count() <= 0 ? 0 : static_cast<DWORD>(slice.count());
        if (WaitForSingleObject(event_.get(), ms) != WAIT_OBJECT_0) return false;
        parse(IcmpParseReplies(reply_buffer_.get(), reply_size_));
        completed_ = true;
        release_owned();
        return true;
    }

    void cancel() override {
        if (completed_ || icmp_.get() == nullptr || icmp_.get() == INVALID_HANDLE_VALUE) return;
        (void)CancelIoEx(icmp_.get(), nullptr);
    }

    detail::AsyncIcmpReply take_reply() override { return reply_; }

private:
    void parse(DWORD count) {
        if (error_ != 0) {
            reply_.status = error_;
            return;
        }
        if (count > 0) {
            auto* answer = reinterpret_cast<ReplyRecord*>(reply_buffer_.get());
            reply_.status = static_cast<int>(answer->Status);
            reply_.rtt_ms = static_cast<double>(answer->RoundTripTime);
            reply_.reply_count = static_cast<int>(count);
        } else {
            const DWORD err = GetLastError();
            reply_.status = static_cast<int>(err != 0 && err != ERROR_IO_PENDING ? err : IP_REQ_TIMED_OUT);
        }
    }

    void release_owned() {
        icmp_.reset();
        close_scoped(event_);
        reply_buffer_.reset();
    }

    std::vector<char> payload_;
    std::unique_ptr<void, IcmpCloser> icmp_;
    ScopedHandle event_;
    std::unique_ptr<char[]> reply_buffer_;
    DWORD reply_size_ = 0;
    int error_ = 0;
    bool completed_ = false;
    detail::AsyncIcmpReply reply_;
};

} // namespace

std::shared_ptr<detail::AsyncIcmpRequest> detail::start_icmp_win32(uint32_t dest_ipv4, const void* payload,
                                                           uint16_t payload_len, uint32_t timeout_ms) {
    return std::make_shared<Win32IcmpRequest>(dest_ipv4, payload, payload_len, timeout_ms);
}

core::Result<IcmpOutcome> probe_icmp(const std::string& host, int samples, int interval_ms,
                                    int timeout_ms, const core::CancellationToken& token) {
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
    WinsockInit wsa;
    in_addr dest{};
    if (InetPtonA(AF_INET, host.c_str(), &dest) != 1) {
        auto dns = probe_dns(host, timeout_ms, token);
        if (!dns.ok()) return dns.error();
        if (InetPtonA(AF_INET, dns->first_ipv4.c_str(), &dest) != 1) {
            return core::make_error(core::ErrorCode::Unsupported, "icmp", "ICMP requires an IPv4 target");
        }
    }

    detail::reap_retained();
    const int per_sample_timeout = std::min(timeout_ms, 1000);
    const auto total_budget_ms = timeout_ms + samples * (interval_ms + per_sample_timeout) + 500;
    const auto start = Clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration_cast<Millis>(Clock::now() - start).count();
    };

    IcmpOutcome out;
    constexpr char payload[] = "NetScope";
    constexpr USHORT payload_len = sizeof(payload);

    for (int i = 0; i < samples; ++i) {
        if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
        if (i > 0 && interval_ms > 0 && !token.wait_for(Millis(interval_ms))) {
            return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
        }
        if (elapsed_ms() > total_budget_ms) break;
        ++out.sent;
        auto request = detail::probe_hooks().start_icmp(dest.S_un.S_addr, payload, payload_len,
                                                        static_cast<uint32_t>(per_sample_timeout));
        const auto sample_deadline = Clock::now() + Millis(per_sample_timeout);
        bool completed = false;
        for (;;) {
            if (request->wait_for(Millis(0))) { completed = true; break; }
            if (token.is_cancelled() || Clock::now() >= sample_deadline) break;
            if (request->wait_for(Millis(20))) { completed = true; break; }
        }
        const bool cancelled = token.is_cancelled();
        const bool timed_out = !cancelled && Clock::now() >= sample_deadline;
        if (!completed) {
            request->cancel();
            if (!request->wait_for(Millis(0))) {
                // OS may still write into the reply buffer; keep ownership until completion.
                detail::retain_icmp(std::move(request));
            }
            if (cancelled) return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
            out.last_status_code = static_cast<int>(IP_REQ_TIMED_OUT);
            continue;
        }
        if (cancelled) return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
        if (timed_out) {
            out.last_status_code = static_cast<int>(IP_REQ_TIMED_OUT);
            continue;
        }
        const detail::AsyncIcmpReply reply = request->take_reply();
        if (reply.setup_failed) {
            return core::make_error(core::ErrorCode::Internal, "icmp", "IcmpCreateFile or CreateEventW failed", reply.status);
        }
        out.last_status_code = reply.status;
        if (reply.reply_count > 0 && reply.status == IP_SUCCESS) {
            ++out.received;
            out.rtt_ms.push_back(reply.rtt_ms);
        }
    }
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "icmp", "cancelled");
    out.duration_ms = elapsed_ms();
    return out;
}

} // namespace netscope::platform
