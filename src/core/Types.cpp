#include "Types.hpp"
#include "Redaction.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string_view>

namespace netscope::core {

const char* path_kind_name(ProbePathKind kind) noexcept {
    switch (kind) {
        case ProbePathKind::Direct: return "direct";
        case ProbePathKind::HttpProxy: return "http_proxy";
        case ProbePathKind::Socks5Proxy: return "socks5_proxy";
    }
    return "unknown";
}

std::string ProxySpec::display() const {
    const std::string scheme = (kind == ProbePathKind::Socks5Proxy) ? "socks5" : "http";
    std::string out = scheme + "://";
    if (!username.empty() || !password.empty()) out += "***:***@";
    if (host.find(':') != std::string::npos) out += "[" + host + "]";
    else out += host;
    out += ":" + std::to_string(port);
    return out;
}

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Parses scheme://[user[:pass]@]host:port and scheme=host:port
bool split_authority(const std::string& input, std::string& scheme_out, std::string& authority_out) {
    auto pos = input.find("://");
    if (pos != std::string::npos) {
        scheme_out = to_lower(input.substr(0, pos));
        authority_out = input.substr(pos + 3);
        return true;
    }
    pos = input.find('=');
    if (pos != std::string::npos) {
        scheme_out = to_lower(input.substr(0, pos));
        authority_out = input.substr(pos + 1);
        return true;
    }
    return false;
}

bool parse_port(const std::string& text, uint16_t& port) {
    if (text.empty() || text.size() > 5) return false;
    int value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    if (value < 1 || value > 65535) return false;
    port = static_cast<uint16_t>(value);
    return true;
}

} // namespace

Result<ProxySpec> parse_proxy(const std::string& scheme_host_port, bool allow_credentials) {
    std::string scheme, authority;
    if (!split_authority(scheme_host_port, scheme, authority)) {
        return make_error(ErrorCode::InvalidArgument, "proxy", "expected http://host:port or socks5://host:port");
    }
    if (scheme != "http" && scheme != "socks5") {
        return make_error(ErrorCode::InvalidArgument, "proxy", "unsupported proxy scheme: " + scheme);
    }
    if (authority.empty()) {
        return make_error(ErrorCode::InvalidArgument, "proxy", "empty proxy authority");
    }

    std::string userinfo;
    auto at = authority.rfind('@');
    if (at != std::string::npos) {
        userinfo = authority.substr(0, at);
        authority = authority.substr(at + 1);
    }
    if (!userinfo.empty() && !allow_credentials) {
        return make_error(ErrorCode::InvalidArgument, "proxy",
            "proxy credentials in URL are forbidden; use --proxy-user/--proxy-pass (not persisted)");
    }

    std::string host;
    std::string port_text;
    if (!authority.empty() && authority.front() == '[') {
        auto close = authority.find(']');
        if (close == std::string::npos) {
            return make_error(ErrorCode::InvalidArgument, "proxy", "malformed IPv6 proxy literal");
        }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':') {
            port_text = authority.substr(close + 2);
        }
    } else {
        auto colon = authority.rfind(':');
        if (colon == std::string::npos) {
            return make_error(ErrorCode::InvalidArgument, "proxy", "missing proxy port");
        }
        host = authority.substr(0, colon);
        port_text = authority.substr(colon + 1);
    }
    uint16_t port = 0;
    if (!parse_port(port_text, port)) {
        return make_error(ErrorCode::InvalidArgument, "proxy", "invalid proxy port: " + port_text);
    }
    if (host.empty()) {
        return make_error(ErrorCode::InvalidArgument, "proxy", "empty proxy host");
    }
    if (host.find_first_of(" \t\r\n/") != std::string::npos) {
        return make_error(ErrorCode::InvalidArgument, "proxy", "invalid character in proxy host");
    }

    ProxySpec spec;
    spec.kind = (scheme == "socks5") ? ProbePathKind::Socks5Proxy : ProbePathKind::HttpProxy;
    spec.host = host;
    spec.port = port;
    if (!userinfo.empty()) {
        auto colon = userinfo.find(':');
        if (colon == std::string::npos) {
            spec.username = userinfo;
        } else {
            spec.username = userinfo.substr(0, colon);
            spec.password = userinfo.substr(colon + 1);
        }
    }
    return spec;
}

std::string format_time_iso(TimePoint tp) {
    auto ms_since_epoch = std::chrono::duration_cast<Milliseconds>(tp.time_since_epoch()).count();
    std::time_t secs = static_cast<std::time_t>(ms_since_epoch / 1000);
    int millis = static_cast<int>(ms_since_epoch % 1000);
    if (millis < 0) { millis += 1000; secs -= 1; }
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &secs);
#else
    gmtime_r(&secs, &utc);
#endif
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
        utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
        utc.tm_hour, utc.tm_min, utc.tm_sec, millis);
    return buf;
}

namespace {

bool parse_int_field(const std::string& s, std::size_t pos, std::size_t len, int& out) {
    if (pos + len > s.size()) return false;
    int v = 0;
    for (std::size_t i = pos; i < pos + len; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    out = v;
    return true;
}

} // namespace

TimePoint parse_time_iso(const std::string& s) {
    if (s.size() < 20) return TimePoint{};
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0, ms = 0;
    if (!parse_int_field(s, 0, 4, y) || s[4] != '-' ||
        !parse_int_field(s, 5, 2, mo) || s[7] != '-' ||
        !parse_int_field(s, 8, 2, d) || s[10] != 'T' ||
        !parse_int_field(s, 11, 2, h) || s[13] != ':' ||
        !parse_int_field(s, 14, 2, mi) || s[16] != ':' ||
        !parse_int_field(s, 17, 2, se)) {
        return TimePoint{};
    }
    if (s.size() >= 24 && s[19] == '.') parse_int_field(s, 20, 3, ms);
    std::tm utc{};
    utc.tm_year = y - 1900;
    utc.tm_mon = mo - 1;
    utc.tm_mday = d;
    utc.tm_hour = h;
    utc.tm_min = mi;
    utc.tm_sec = se;
#ifdef _WIN32
    std::time_t t = _mkgmtime(&utc);
#else
    std::time_t t = timegm(&utc);
#endif
    return TimePoint(Milliseconds(static_cast<long long>(t) * 1000 + ms));
}

} // namespace netscope::core
