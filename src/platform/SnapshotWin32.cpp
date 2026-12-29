#include "SnapshotWin32.hpp"
#include "Redaction.hpp"
#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace netscope::platform {
namespace {

std::string sock_addr_to_string(const SOCKADDR* sa) {
    if (sa == nullptr) return {};
    char buf[INET6_ADDRSTRLEN + 1]{};
    if (sa->sa_family == AF_INET) {
        const auto* in = reinterpret_cast<const SOCKADDR_IN*>(sa);
        if (InetNtopA(AF_INET, &in->sin_addr, buf, sizeof(buf)) != nullptr) return buf;
    } else if (sa->sa_family == AF_INET6) {
        const auto* in6 = reinterpret_cast<const SOCKADDR_IN6*>(sa);
        if (InetNtopA(AF_INET6, &in6->sin6_addr, buf, sizeof(buf)) != nullptr) return buf;
    }
    return {};
}

std::string sock_addr_to_string(const SOCKET_ADDRESS& addr) {
    return sock_addr_to_string(addr.lpSockaddr);
}

std::string hex_bytes(const BYTE* data, ULONG len) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    out.reserve(static_cast<std::size_t>(len) * 2);
    for (ULONG i = 0; i < len; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 0x0F]);
    }
    return out;
}

std::string prefix_to_string(const IP_ADDRESS_PREFIX& prefix) {
    return sock_addr_to_string(reinterpret_cast<const SOCKADDR*>(&prefix.Prefix)) + "/" +
           std::to_string(prefix.PrefixLength);
}

std::wstring reg_string(HKEY key, const wchar_t* name) {
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || !size || size % sizeof(wchar_t)) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    DWORD out_size = size;
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(value.data()), &out_size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || out_size % sizeof(wchar_t)) {
        return {};
    }
    value.resize(out_size / sizeof(wchar_t));
    while (!value.empty() && value.back() == L'\0') value.pop_back();
    return value;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<std::size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

core::Result<core::SystemSnapshot> SnapshotWin32::collect(const core::CancellationToken& token) {
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "snapshot", "cancelled");
    WinsockInit wsa;
    core::SystemSnapshot snap;
    snap.timestamp = core::Clock::now();

    // 1) Adapters, addresses, DNS servers (read-only GetAdaptersAddresses).
    ULONG size = 0;
    DWORD rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, nullptr, &size);
    if (rc == ERROR_BUFFER_OVERFLOW && size > 0 && size < 4 * 1024 * 1024) {
        std::vector<BYTE> buffer(size);
        auto* addresses = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, addresses, &size);
        if (rc == NO_ERROR) {
            for (auto* a = addresses; a != nullptr; a = a->Next) {
                if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "snapshot", "cancelled");
                core::AdapterInfo info;
                info.name = wide_to_utf8(a->FriendlyName);
                info.description = wide_to_utf8(a->Description);
                info.mac_masked = core::mask_mac(hex_bytes(a->PhysicalAddress, a->PhysicalAddressLength));
                info.up = (a->OperStatus == IfOperStatusUp);

                std::set<std::string> ipv4, ipv6;
                for (auto* ua = a->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
                    std::string ip = sock_addr_to_string(ua->Address);
                    if (ip.empty()) continue;
                    if (ip.find(':') != std::string::npos) ipv6.insert(ip);
                    else ipv4.insert(ip);
                }
                info.ipv4.assign(ipv4.begin(), ipv4.end());
                info.ipv6.assign(ipv6.begin(), ipv6.end());

                core::DnsInfo dns;
                dns.suffix = wide_to_utf8(a->DnsSuffix);
                std::set<std::string> servers;
                for (auto* ds = a->FirstDnsServerAddress; ds != nullptr; ds = ds->Next) {
                    std::string ip = sock_addr_to_string(ds->Address);
                    if (!ip.empty()) servers.insert(ip);
                }
                dns.servers.assign(servers.begin(), servers.end());
                if (!dns.servers.empty()) snap.dns.push_back(std::move(dns));
                snap.adapters.push_back(std::move(info));
            }
        }
    }

    // 2) Default routes (read-only GetIpForwardTable2, RAII free).
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "snapshot", "cancelled");
    MIB_IPFORWARD_TABLE2* raw_table = nullptr;
    if (GetIpForwardTable2(AF_UNSPEC, &raw_table) == NO_ERROR && raw_table != nullptr) {
        std::unique_ptr<MIB_IPFORWARD_TABLE2, decltype(&FreeMibTable)> table(raw_table, &FreeMibTable);
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const auto& row = table->Table[i];
            if (row.DestinationPrefix.PrefixLength != 0) continue; // default routes only
            core::RouteInfo route;
            route.destination = prefix_to_string(row.DestinationPrefix);
            route.gateway = sock_addr_to_string(reinterpret_cast<const SOCKADDR*>(&row.NextHop));
            route.metric = static_cast<int>(row.Metric);
            wchar_t ifname[IF_MAX_STRING_SIZE + 1]{};
            if (ConvertInterfaceLuidToNameW(&row.InterfaceLuid, ifname, IF_MAX_STRING_SIZE) == NO_ERROR) {
                route.interface_name = wide_to_utf8(ifname);
            }
            snap.routes.push_back(std::move(route));
        }
    }

    // 3) System proxy (read-only registry query; credentials masked).
    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "snapshot", "cancelled");
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            0, KEY_READ, &key) == ERROR_SUCCESS) {
        std::unique_ptr<std::remove_pointer<HKEY>::type, decltype(&RegCloseKey)> reg(key, &RegCloseKey);
        DWORD enabled = 0, value_size = sizeof(enabled), type = 0;
        if (RegQueryValueExW(reg.get(), L"ProxyEnable", nullptr, &type, reinterpret_cast<LPBYTE>(&enabled), &value_size) == ERROR_SUCCESS) {
            snap.proxy.enabled = (enabled != 0);
        }
        snap.proxy.server_redacted = core::redact_proxy_url(wide_to_utf8(reg_string(reg.get(), L"ProxyServer")));
        snap.proxy.bypass = wide_to_utf8(reg_string(reg.get(), L"ProxyOverride"));
    }

    if (token.is_cancelled()) return core::make_error(core::ErrorCode::Cancelled, "snapshot", "cancelled");
    return snap;
}

} // namespace netscope::platform
