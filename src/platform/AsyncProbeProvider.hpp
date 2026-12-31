#pragma once
#include "CancellationToken.hpp"
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace netscope::platform::detail {

struct AsyncDnsResult {
    int code = 0; // 0 on success, Winsock error code otherwise
    std::string first_ip;
    std::string first_ipv4;
};

struct AsyncIcmpReply {
    int status = 0; // IP_SUCCESS, IP_REQ_TIMED_OUT or Win32 error
    double rtt_ms = 0.0;
    int reply_count = 0;
    bool setup_failed = false;
};

// An in-flight OS request owns every buffer/handle the OS may still write to.
// wait_for() returns true only once the OS completion signal has been observed;
// take_result()/take_reply() and resource release are valid only after that.
class AsyncDnsRequest {
public:
    virtual ~AsyncDnsRequest() = default;
    virtual bool wait_for(std::chrono::milliseconds slice) = 0;
    virtual void cancel() = 0;
    virtual AsyncDnsResult take_result() = 0;
};

class AsyncIcmpRequest {
public:
    virtual ~AsyncIcmpRequest() = default;
    virtual bool wait_for(std::chrono::milliseconds slice) = 0;
    virtual void cancel() = 0;
    virtual AsyncIcmpReply take_reply() = 0;
};

struct AsyncProbeHooks {
    std::function<std::shared_ptr<AsyncDnsRequest>(const std::string& host)> start_dns;
    std::function<std::shared_ptr<AsyncIcmpRequest>(uint32_t dest_ipv4, const void* payload,
                                                    uint16_t payload_len, uint32_t timeout_ms)> start_icmp;
};

AsyncProbeHooks& probe_hooks();
// Keep ownership of OS write-back buffers after a best-effort cancel until completion.
void retain_dns(std::shared_ptr<AsyncDnsRequest> request);
void retain_icmp(std::shared_ptr<AsyncIcmpRequest> request);
// Explicit nonblocking reap; the owned worker also reclaims completed requests.
void reap_retained();

std::shared_ptr<AsyncDnsRequest> start_dns_win32(const std::string& host);
std::shared_ptr<AsyncIcmpRequest> start_icmp_win32(uint32_t dest_ipv4, const void* payload,
                                                   uint16_t payload_len, uint32_t timeout_ms);

class HookScope {
public:
    explicit HookScope(AsyncProbeHooks hooks) : saved_(probe_hooks()) {
        probe_hooks() = std::move(hooks);
    }
    ~HookScope() { probe_hooks() = std::move(saved_); }
    HookScope(const HookScope&) = delete;
    HookScope& operator=(const HookScope&) = delete;

private:
    AsyncProbeHooks saved_;
};

} // namespace netscope::platform::detail
