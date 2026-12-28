#pragma once
#include <string>
#include <utility>
#include <variant>

namespace netscope::core {

enum class ErrorCode {
    Ok = 0,
    Timeout,
    DnsFailure,
    ConnectionRefused,
    Unreachable,
    ProxyFailure,
    TlsVerificationFailed,
    HttpError,
    Cancelled,
    Unsupported,
    InvalidArgument,
    Internal
};

const char* error_code_name(ErrorCode code) noexcept;

struct ProbeError {
    ErrorCode code = ErrorCode::Ok;
    std::string stage;
    std::string message;
    int raw_code = 0;

    bool ok() const noexcept { return code == ErrorCode::Ok; }
};

inline ProbeError make_error(ErrorCode code, std::string stage, std::string message, int raw = 0) {
    return ProbeError{code, std::move(stage), std::move(message), raw};
}

template <typename T>
class Result {
public:
    Result() : data_(ProbeError{}) {}
    Result(T value) : data_(std::move(value)) {}
    Result(ProbeError error) : data_(std::move(error)) {}

    bool ok() const noexcept { return std::holds_alternative<T>(data_); }
    explicit operator bool() const noexcept { return ok(); }

    T& value() { return std::get<T>(data_); }
    T* operator->() noexcept { return &std::get<T>(data_); }
    const T* operator->() const noexcept { return &std::get<T>(data_); }
    const T& value() const { return std::get<T>(data_); }
    const ProbeError& error() const { return std::get<ProbeError>(data_); }

    T value_or(T fallback) const { return ok() ? value() : std::move(fallback); }

private:
    std::variant<T, ProbeError> data_;
};

template <>
class Result<void> {
public:
    Result() : error_{} {}
    Result(ProbeError error) : error_(std::move(error)) {}

    bool ok() const noexcept { return error_.ok(); }
    explicit operator bool() const noexcept { return ok(); }
    const ProbeError& error() const noexcept { return error_; }

private:
    ProbeError error_;
};

} // namespace netscope::core
