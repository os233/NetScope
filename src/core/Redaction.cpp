#include "Redaction.hpp"
#include <algorithm>
#include <cctype>

namespace netscope::core {

std::string mask_mac(std::string_view mac) {
    std::string digits;
    for (char c : mac) {
        if (std::isxdigit(static_cast<unsigned char>(c))) digits.push_back(c);
    }
    if (digits.size() < 6) return "**:**:**:**:**:**";
    std::string out;
    for (int i = 0; i < 3; ++i) {
        if (i) out.push_back(':');
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(digits[i * 2]))));
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(digits[i * 2 + 1]))));
    }
    out += ":**:**:**";
    return out;
}

std::string redact_credentials(std::string_view input) {
    std::string out(input);
    // Process all endpoints; semicolons and whitespace separate WinINet entries.
    std::size_t scan = 0;
    while ((scan = out.find('@', scan)) != std::string::npos) {
        std::size_t start = scan;
        while (start > 0 && out[start - 1] != ';' &&
               !std::isspace(static_cast<unsigned char>(out[start - 1]))) --start;
        const auto scheme = out.find("://", start);
        if (scheme != std::string::npos && scheme < scan) start = scheme + 3;
        const auto eq = out.find('=', start);
        if (eq != std::string::npos && eq < scan) {
            const auto prefix = out.substr(start, eq - start);
            if (prefix == "http" || prefix == "https" || prefix == "socks" || prefix == "socks5") start = eq + 1;
        }
        if (start < scan) {
            out.replace(start, scan - start, "***:***");
            scan = start + 7;
        }
        ++scan;
    }
    return out;
}

std::string mask_ip(std::string_view input) {
    std::string s(input);
    auto slash = s.find('/');
    std::string suffix = (slash == std::string::npos) ? std::string() : s.substr(slash);
    std::string addr = (slash == std::string::npos) ? s : s.substr(0, slash);
    if (addr.find(':') != std::string::npos) {
        auto first = addr.find(':');
        return addr.substr(0, first + 1) + "*:*:" + suffix;
    }
    auto first_dot = addr.find('.');
    if (first_dot == std::string::npos) return "*.*.*.*" + suffix;
    return addr.substr(0, first_dot) + ".*.*.*" + suffix;
}

std::string redact_proxy_url(std::string_view input) {
    return redact_credentials(input);
}

} // namespace netscope::core
