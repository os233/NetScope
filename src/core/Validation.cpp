#include "Validation.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdint>
#include <string_view>
#include <vector>

namespace netscope::core {
namespace {

std::string trim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string unbracket(std::string host) {
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
        return host.substr(1, host.size() - 2);
    }
    return host;
}

bool parse_port(const std::string& text, uint16_t& port) {
    if (text.empty() || text.size() > 5) return false;
    int v = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    if (v < 1 || v > 65535) return false;
    port = static_cast<uint16_t>(v);
    return true;
}

// Strict dotted-quad IPv4: four decimal octets, no leading zeros, no integer/octal shorthand.
bool parse_ipv4(std::string_view host, uint32_t& addr) {
    if (host.empty() || host.size() > 15) return false;
    uint32_t value = 0;
    int parts = 0;
    std::size_t pos = 0;
    while (pos < host.size()) {
        auto dot = host.find('.', pos);
        auto token = host.substr(pos, dot == std::string_view::npos ? dot : dot - pos);
        if (token.empty() || token.size() > 3) return false;
        if (token.size() > 1 && token.front() == '0') return false;
        int octet = 0;
        for (char c : token) {
            if (c < '0' || c > '9') return false;
            octet = octet * 10 + (c - '0');
        }
        if (octet > 255) return false;
        value = (value << 8) | static_cast<uint32_t>(octet);
        ++parts;
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    if (parts != 4) return false;
    addr = value;
    return true;
}

bool is_private_ipv4(uint32_t addr) {
    const uint32_t a = (addr >> 24) & 0xffu;
    const uint32_t b = (addr >> 16) & 0xffu;
    return a == 0u || a == 10u || a == 127u ||
           (a == 169u && b == 254u) ||
           (a == 172u && b >= 16u && b <= 31u) ||
           (a == 192u && b == 168u);
}

bool parse_hex_group(std::string_view token, uint16_t& out) {
    if (token.empty() || token.size() > 4) return false;
    int v = 0;
    for (char c : token) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isxdigit(u)) return false;
        v = v * 16 + (std::isdigit(u) ? (c - '0') : (std::tolower(u) - 'a' + 10));
    }
    out = static_cast<uint16_t>(v);
    return true;
}

bool split_hex_groups(std::string_view part, std::vector<uint16_t>& out) {
    if (part.empty()) return true;
    std::size_t pos = 0;
    while (pos < part.size()) {
        auto colon = part.find(':', pos);
        auto token = part.substr(pos, colon == std::string_view::npos ? colon : colon - pos);
        uint16_t group = 0;
        if (!parse_hex_group(token, group)) return false;
        out.push_back(group);
        if (colon == std::string_view::npos) break;
        pos = colon + 1;
        if (pos == part.size()) return false; // trailing single colon
    }
    return true;
}

bool parse_ipv6(std::string_view input, std::array<uint16_t, 8>& words) {
    if (input.empty() || input.size() > 45) return false;
    std::string normalized(input);
    // Convert an optional dotted IPv4 tail into two 16-bit hex groups.
    const auto last_colon = normalized.rfind(':');
    if (last_colon != std::string::npos &&
        normalized.find('.', last_colon) != std::string::npos) {
        uint32_t v4 = 0;
        if (!parse_ipv4(std::string_view(normalized).substr(last_colon + 1), v4)) return false;
        char tail[16]{};
        std::snprintf(tail, sizeof(tail), "%x:%x",
                      static_cast<unsigned>((v4 >> 16) & 0xffffu),
                      static_cast<unsigned>(v4 & 0xffffu));
        normalized = normalized.substr(0, last_colon + 1) + tail;
    }
    const std::string_view s(normalized);
    const auto dc = s.find("::");
    words.fill(0);
    if (dc == std::string_view::npos) {
        std::vector<uint16_t> groups;
        if (!split_hex_groups(s, groups) || groups.size() != 8) return false;
        std::copy(groups.begin(), groups.end(), words.begin());
        return true;
    }
    if (s.find("::", dc + 1) != std::string_view::npos || s.find(":::") != std::string_view::npos) {
        return false;
    }
    std::vector<uint16_t> left, right;
    if (!split_hex_groups(s.substr(0, dc), left)) return false;
    if (!split_hex_groups(s.substr(dc + 2), right)) return false;
    if (left.size() + right.size() >= 8) return false; // "::" must expand to >=1 zero group
    std::copy(left.begin(), left.end(), words.begin());
    std::copy(right.begin(), right.end(), words.end() - static_cast<std::ptrdiff_t>(right.size()));
    return true;
}

bool is_private_ipv6(const std::array<uint16_t, 8>& w) {
    bool prefix5_zero = true;
    for (int i = 0; i < 5; ++i) if (w[i] != 0) prefix5_zero = false;
    if (prefix5_zero) {
        if (w[5] == 0 && w[6] == 0 && w[7] == 0) return true; // ::
        if (w[5] == 0 && w[6] == 0 && w[7] == 1) return true; // ::1
        const uint32_t hi = static_cast<uint32_t>(w[6]);
        const uint32_t lo = static_cast<uint32_t>(w[7]);
        const uint32_t v4 = ((hi & 0xffffu) << 16) | (lo & 0xffffu);
        if (w[5] == 0xffff || w[5] == 0) {
            return is_private_ipv4(v4); // IPv4-mapped ::ffff:a.b.c.d / compatible ::a.b.c.d
        }
    }
    if ((w[0] & 0xfe00u) == 0xfc00u) return true; // fc00::/7 (ULA)
    if ((w[0] & 0xffc0u) == 0xfe80u) return true; // fe80::/10 (link-local)
    return false;
}

bool valid_host(std::string_view host) {
    if (host.empty() || host.size() > 253) return false;
    for (char c : host) {
        const unsigned char u = static_cast<unsigned char>(c);
        const bool ok = std::isalnum(u) || c == '.' || c == '-' || c == '_' || c == ':';
        if (!ok) return false;
    }
    if (host.find(':') != std::string_view::npos) {
        std::array<uint16_t, 8> words{};
        return parse_ipv6(host, words);
    }
    // Strict dotted numeric address: reject octal / shorthand / out-of-range forms.
    if (std::all_of(host.begin(), host.end(), [](char c) {
            return c == '.' || std::isdigit(static_cast<unsigned char>(c));
        })) {
        uint32_t addr = 0;
        return parse_ipv4(host, addr);
    }
    // DNS hostname: non-empty labels, no leading/trailing hyphen or trailing dot.
    std::size_t pos = 0;
    while (pos < host.size()) {
        auto dot = host.find('.', pos);
        auto label = host.substr(pos, dot == std::string_view::npos ? dot : dot - pos);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') return false;
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
        if (pos == host.size()) return false; // trailing dot
    }
    return true;
}

// Splits [ipv6]:port, host:port, or bare host / ipv6.
bool split_host_port(const std::string& authority, std::string& host, uint16_t& default_port,
                     std::string& error) {
    if (authority.empty()) { error = "地址为空"; return false; }
    if (authority.front() == '[') {
        auto close = authority.find(']');
        if (close == std::string::npos) { error = "IPv6 地址缺少右括号 []"; return false; }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size()) {
            if (authority[close + 1] != ':') { error = "IPv6 地址后只能跟 :端口"; return false; }
            uint16_t p = 0;
            if (!parse_port(authority.substr(close + 2), p)) { error = "端口无效（应为 1-65535）"; return false; }
            default_port = p;
        }
        if (host.empty() || host.find(':') == std::string::npos) { error = "IPv6 地址无效"; return false; }
        return true;
    }
    auto colon = authority.rfind(':');
    if (colon != std::string::npos && authority.find(':') == colon) {
        host = authority.substr(0, colon);
        uint16_t p = 0;
        if (!parse_port(authority.substr(colon + 1), p)) { error = "端口无效（应为 1-65535）"; return false; }
        default_port = p;
    } else {
        host = authority;
    }
    if (!valid_host(host)) { error = "主机名包含非法字符、IPv4/IPv6 地址或端口无效"; return false; }
    return true;
}

ProbeError invalid(const std::string& message) {
    return make_error(ErrorCode::InvalidArgument, "validation", message);
}

} // namespace

bool is_local_or_private_ip(const std::string& raw_ip) {
    const std::string s = lower(unbracket(trim(raw_ip)));
    uint32_t v4 = 0;
    if (parse_ipv4(s, v4)) return is_private_ipv4(v4);
    std::array<uint16_t, 8> w{};
    if (parse_ipv6(s, w)) return is_private_ipv6(w);
    return false;
}

bool is_local_or_private(const std::string& raw_host) {
    // Pure, network-free scope check: strict loopback/private IP literals only.
    // Hostnames (including localhost and RFC 2606 reserved names) are never trusted
    // because hosts/local resolver overrides or a later re-resolution could point
    // to a public address.
    return is_local_or_private_ip(raw_host);
}

Result<void> validate_network_scope(const std::string& host,
                                    uint16_t port,
                                    bool allow_public_net,
                                    const std::string& endpoint_role) {
    if (port == 0) return invalid(endpoint_role + " 端口无效（应为 1-65535）");
    if (allow_public_net) return {};
    if (!is_local_or_private(host)) {
        return invalid(endpoint_role + " " + host + ":" + std::to_string(port) +
                       " 非本机/私网；请勾选「允许公网（低频）」或使用 --allow-public-net");
    }
    return {};
}

std::string HttpUrl::authority() const {
    return (host.find(':') == std::string::npos ? host : "[" + host + "]") +
        ":" + std::to_string(port);
}

std::string HttpUrl::absolute() const {
    return (secure ? "https://" : "http://") + authority() + request_target;
}

Result<HttpUrl> parse_http_url(const std::string& raw_url, const std::string& expected_host) {
    const std::string url = trim(raw_url);
    const auto scheme_end = url.find("://");
    if (scheme_end == std::string::npos) return invalid("URL 必须包含 http:// 或 https://");
    const std::string scheme = lower(url.substr(0, scheme_end));
    if (scheme != "http" && scheme != "https") return invalid("URL 协议仅支持 http 或 https");
    const std::string rest = url.substr(scheme_end + 3);
    if (rest.empty()) return invalid("URL 缺少主机名");
    if (std::any_of(rest.begin(), rest.end(), [](unsigned char c) { return c <= 32 || c == 127 || c == '\\'; })) {
        return invalid("URL 不允许空格、控制字符或反斜杠");
    }
    auto end = rest.find_first_of("/?#");
    const auto authority = rest.substr(0, end);
    if (authority.find('@') != std::string::npos) return invalid("URL 不允许内嵌凭据（@）");
    HttpUrl out;
    out.secure = scheme == "https";
    out.port = out.secure ? 443 : 80;
    std::string err;
    if (!split_host_port(authority, out.host, out.port, err)) return invalid("URL " + err);
    if (!expected_host.empty() && lower(out.host) != lower(trim(expected_host))) {
        return invalid("URL 主机与诊断目标不一致");
    }
    if (end != std::string::npos) {
        auto fragment = rest.find('#', end);
        out.request_target = rest.substr(end, fragment == std::string::npos ? fragment : fragment - end);
    }
    if (out.request_target.empty() || out.request_target.front() != '/') out.request_target.insert(0, "/");
    return out;
}

Result<void> validate_url(const std::string& raw_url, const std::string& expected_host) {
    auto parsed = parse_http_url(raw_url, expected_host);
    if (!parsed.ok()) return parsed.error();
    return {};
}

Result<ProbeTarget> parse_target_spec(const std::string& raw_spec,
                                      const std::string& raw_url,
                                      const std::string& raw_label) {
    const std::string spec = trim(raw_spec);
    ProbeTarget t;
    std::string err;
    uint16_t port = 443;
    if (!split_host_port(spec, t.host, port, err)) return invalid("目标 " + err);
    t.port = port;
    t.id = spec;
    t.label = trim(raw_label).empty() ? spec : trim(raw_label);
    const std::string url = trim(raw_url);
    if (!url.empty()) {
        auto checked = parse_http_url(url, t.host);
        if (!checked.ok()) return checked.error();
        t.url = checked.value().absolute();
    }
    return t;
}

Result<ProxySpec> parse_proxy_spec(const std::string& raw_spec,
                                   ProbePathKind expected_kind,
                                   bool allow_credentials) {
    std::string spec = trim(raw_spec);
    if (spec.empty()) return invalid("代理地址为空");
    if (spec.find("://") == std::string::npos && spec.find('=') == std::string::npos) {
        spec = (expected_kind == ProbePathKind::Socks5Proxy ? "socks5://" : "http://") + spec;
    }
    auto parsed = parse_proxy(spec, allow_credentials);
    if (!parsed.ok()) return parsed.error();
    if (parsed.value().kind != expected_kind) {
        return invalid("代理协议与所选路径不一致，请使用 " +
                       std::string(expected_kind == ProbePathKind::Socks5Proxy ? "socks5://" : "http://"));
    }
    return parsed;
}

} // namespace netscope::core
