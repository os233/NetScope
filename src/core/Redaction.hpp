#pragma once
#include <string>
#include <string_view>

namespace netscope::core {

// Keeps only the 3-byte OUI, hides the rest: "AABBCC******" or "AA:BB:CC:**:**:**".
std::string mask_mac(std::string_view mac);

// Masks userinfo in http://user:pass@host:port or socks5://... strings.
std::string redact_proxy_url(std::string_view input);

// Masks "user:pass@" patterns anywhere in a free-form string (e.g. Windows proxy setting).
std::string redact_credentials(std::string_view input);

// Masks host part of an IPv4/IPv6 address (with optional /prefix), keeping OUI-like prefix only.
// Used by GUI snapshot cards so on-screen diagnostics never expose full internal addresses.
std::string mask_ip(std::string_view input);

} // namespace netscope::core
