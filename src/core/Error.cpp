#include "Error.hpp"

namespace netscope::core {

const char* error_code_name(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return "Ok";
        case ErrorCode::Timeout: return "Timeout";
        case ErrorCode::DnsFailure: return "DnsFailure";
        case ErrorCode::ConnectionRefused: return "ConnectionRefused";
        case ErrorCode::Unreachable: return "Unreachable";
        case ErrorCode::ProxyFailure: return "ProxyFailure";
        case ErrorCode::TlsVerificationFailed: return "TlsVerificationFailed";
        case ErrorCode::HttpError: return "HttpError";
        case ErrorCode::Cancelled: return "Cancelled";
        case ErrorCode::Unsupported: return "Unsupported";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::Internal: return "Internal";
    }
    return "Unknown";
}

} // namespace netscope::core
