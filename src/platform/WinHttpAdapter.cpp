#include "ProbeOps.hpp"
#include "Validation.hpp"
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace netscope::platform {
namespace {

std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<std::size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

core::ProbeError winhttp_error(DWORD err, bool is_proxy) {
    switch (err) {
        case ERROR_WINHTTP_TIMEOUT:
            return core::make_error(core::ErrorCode::Timeout, "http", "WinHTTP timed out", static_cast<int>(err));
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            return core::make_error(core::ErrorCode::DnsFailure, "http", "WinHTTP host resolution failed", static_cast<int>(err));
        case ERROR_WINHTTP_SECURE_FAILURE:
            return core::make_error(core::ErrorCode::TlsVerificationFailed, "http",
                "TLS certificate/chain verification failed", static_cast<int>(err));
        case ERROR_WINHTTP_CANNOT_CONNECT:
        case ERROR_WINHTTP_CONNECTION_ERROR:
        case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
            return core::make_error(is_proxy ? core::ErrorCode::ProxyFailure : core::ErrorCode::Unreachable,
                "http", "WinHTTP connection failed", static_cast<int>(err));
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
            return core::make_error(is_proxy ? core::ErrorCode::ProxyFailure : core::ErrorCode::HttpError,
                "http", "invalid HTTP response", static_cast<int>(err));
        default:
            return core::make_error(is_proxy ? core::ErrorCode::ProxyFailure : core::ErrorCode::HttpError,
                "http", "WinHTTP error " + std::to_string(err), static_cast<int>(err));
    }
}

struct HttpState {
    std::mutex mu;
    std::condition_variable cv;
    DWORD event = 0;
    DWORD error = ERROR_SUCCESS;
    bool closed = false;
};

void CALLBACK http_callback(HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD len) {
    if (!context) return;
    auto& state = *reinterpret_cast<HttpState*>(context);
    std::lock_guard<std::mutex> lock(state.mu);
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        state.closed = true;
    } else if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) {
        if (info && len >= sizeof(WINHTTP_ASYNC_RESULT)) state.error =
            static_cast<const WINHTTP_ASYNC_RESULT*>(info)->dwError;
        else state.error = ERROR_WINHTTP_INTERNAL_ERROR;
        state.event = status;
    } else if (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE ||
               status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE) {
        state.event = status;
    }
    state.cv.notify_all();
}

// Request context outlives asynchronous callbacks, including cancellation notification.
struct RequestGuard {
    HINTERNET handle = nullptr;
    HttpState state;
    bool registered = false;
    ~RequestGuard() {
        if (!handle) return;
        WinHttpCloseHandle(handle);
        if (registered) {
            std::unique_lock<std::mutex> lock(state.mu);
            state.cv.wait(lock, [this] { return state.closed; });
        }
    }
};

} // namespace

core::Result<HttpOutcome> probe_winhttp(const std::string& url, int timeout_ms,
                                       const std::optional<core::ProxySpec>& http_proxy,
                                       const core::CancellationToken& token) {
    if (http_proxy) return core::make_error(core::ErrorCode::Unsupported, "http", "use explicit proxy adapter");
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "http", "cancelled");
    auto parsed = core::parse_http_url(url);
    if (!parsed.ok()) return parsed.error();
    const auto start = std::chrono::steady_clock::now();
    const auto deadline = start + std::chrono::milliseconds(timeout_ms);
    const auto& u = parsed.value();
    auto host = to_wide(u.host);
    auto path = to_wide(u.request_target);
    ScopedInternet session(WinHttpOpen(L"NetScope/0.1", WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
    if (!session.get()) return winhttp_error(GetLastError(), false);
    ScopedInternet connect(WinHttpConnect(session.get(), host.c_str(), u.port, 0));
    if (!connect.get()) return winhttp_error(GetLastError(), false);

    RequestGuard request;
    request.handle = WinHttpOpenRequest(connect.get(), L"GET", path.c_str(), L"HTTP/1.1",
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request.handle) return winhttp_error(GetLastError(), false);
    if (!WinHttpSetTimeouts(request.handle, timeout_ms, timeout_ms, timeout_ms, timeout_ms))
        return winhttp_error(GetLastError(), false);
    DWORD no_redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!WinHttpSetOption(request.handle, WINHTTP_OPTION_REDIRECT_POLICY, &no_redirect, sizeof(no_redirect)))
        return winhttp_error(GetLastError(), false);
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&request.state);
    if (!WinHttpSetOption(request.handle, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)))
        return winhttp_error(GetLastError(), false);
    if (WinHttpSetStatusCallback(request.handle, http_callback,
        WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0)
        == WINHTTP_INVALID_STATUS_CALLBACK) return winhttp_error(GetLastError(), false);
    request.registered = true;

    auto wait_for = [&](DWORD wanted) -> core::Result<void> {
        std::unique_lock<std::mutex> lock(request.state.mu);
        for (;;) {
            if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "http", "cancelled");
            if (request.state.event == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
                return winhttp_error(request.state.error, false);
            if (request.state.event == wanted) { request.state.event = 0; return {}; }
            if (std::chrono::steady_clock::now() >= deadline)
                return core::make_error(core::ErrorCode::Timeout, "http", "HTTP probe exceeded budget");
            request.state.cv.wait_for(lock, std::chrono::milliseconds(10));
        }
    };
    if (!WinHttpSendRequest(request.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        WINHTTP_NO_REQUEST_DATA, 0, 0, context)) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) return winhttp_error(err, false);
    }
    auto sent = wait_for(WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE);
    if (!sent.ok()) return sent.error();
    if (!WinHttpReceiveResponse(request.handle, nullptr)) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) return winhttp_error(err, false);
    }
    auto received = wait_for(WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE);
    if (!received.ok()) return received.error();
    const double head_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return winhttp_error(GetLastError(), false);
    return HttpOutcome{static_cast<int>(status), head_ms, static_cast<int64_t>(head_ms), false};
}

} // namespace netscope::platform
