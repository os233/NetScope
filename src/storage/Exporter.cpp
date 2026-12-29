#include "Exporter.hpp"
#include "Redaction.hpp"
#include "Statistics.hpp"
#include <chrono>
#include <cmath>
#include <cwchar>
#include <fstream>
#include <limits>
#include <string_view>

namespace netscope::storage {
namespace {

std::string safe(std::string_view s) { return core::redact_credentials(s); }

struct InvalidField {
    const char* name;
};

// Only malformed input is converted into a JSON error. Allocation and other
// unexpected failures must not be counted as corrupt lines.
class Fields {
public:
    explicit Fields(const Json& object) : object_(object) {}

    std::string text(const char* key) const {
        const auto& v = required(key);
        if (!v.is_string()) throw InvalidField{key};
        return safe(std::get<std::string>(v.raw_value()));
    }
    bool flag(const char* key) const {
        const auto& v = required(key);
        if (!v.is_bool()) throw InvalidField{key};
        return v.as_bool();
    }
    int integer(const char* key, int min = std::numeric_limits<int>::min(),
                int max = std::numeric_limits<int>::max()) const {
        const auto& v = required(key);
        const double x = v.as_number();
        if (!v.is_number() || !(x >= min && x <= max) || std::trunc(x) != x) throw InvalidField{key};
        return static_cast<int>(x);
    }
    int64_t duration(const char* key) const {
        const auto& v = required(key);
        const double x = v.as_number();
        if (!v.is_number() || !(x >= -1 && x < 0x1p63) || std::trunc(x) != x) throw InvalidField{key};
        return static_cast<int64_t>(x);
    }
    const Json::Array& list(const char* key) const {
        const auto& v = required(key);
        if (!v.is_array() && !v.is_null()) throw InvalidField{key};
        return v.as_array(); // Legacy history stored empty stages and RTTs as null.
    }
    std::optional<double> latency(const char* key) const {
        const auto* v = object_.find(key);
        if (!v || v->is_null()) return std::nullopt;
        if (!v->is_number() || !std::isfinite(v->as_number()) || v->as_number() < 0) throw InvalidField{key};
        return v->as_number();
    }
    core::ProbeError error() const {
        auto name = text("error_code");
        auto code = core::ErrorCode::Internal;
        for (int i = 0; i <= static_cast<int>(core::ErrorCode::Internal); ++i) {
            if (name == core::error_code_name(static_cast<core::ErrorCode>(i))) {
                code = static_cast<core::ErrorCode>(i);
                break;
            }
        }
        return core::make_error(code, {}, text("error_message"), integer("raw_code"));
    }

private:
    const Json& required(const char* key) const {
        const auto* v = object_.find(key);
        if (!v) throw InvalidField{key};
        return *v;
    }
    const Json& object_;
};

std::string csv_cell(std::string_view value) {
    const auto s = safe(value);
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string opt_num(const std::optional<double>& v) {
    return v ? std::to_string(*v) : std::string();
}

} // namespace

Json result_to_json(const core::ProbeResult& r) {
    Json j;
    j["timestamp"] = core::format_time_iso(r.timestamp);
    j["target_id"] = safe(r.target_id);
    j["target_label"] = safe(r.target_label);
    j["host"] = safe(r.host);
    j["port"] = static_cast<int>(r.port);
    j["path"] = core::path_kind_name(r.path);
    j["actual_path"] = safe(r.actual_path);
    j["success"] = r.success;
    j["error_code"] = error_code_name(r.error.code);
    j["error_stage"] = safe(r.error.stage);
    j["error_message"] = safe(r.error.message);
    j["raw_code"] = r.error.raw_code;
    j["icmp_sent"] = r.icmp_sent;
    j["icmp_received"] = r.icmp_received;
    j["icmp_interpretation"] = safe(r.icmp_interpretation);
    Json rtts(Json::Array{});
    for (double v : r.icmp_rtt_ms) rtts.push_back(v);
    j["icmp_rtt_ms"] = std::move(rtts);
    j["tcp_connect_ms"] = r.tcp_connect_ms ? Json(*r.tcp_connect_ms) : Json(nullptr);
    j["http_status"] = r.http_status ? Json(*r.http_status) : Json(nullptr);
    j["http_ttfb_ms"] = r.http_ttfb_ms ? Json(*r.http_ttfb_ms) : Json(nullptr);
    j["total_duration_ms"] = static_cast<double>(r.total_duration_ms);
    Json stages(Json::Array{});
    for (const auto& st : r.stages) {
        Json sj;
        sj["name"] = safe(st.name);
        sj["ok"] = st.ok;
        sj["duration_ms"] = static_cast<double>(st.duration_ms);
        sj["http_status"] = st.http_status;
        sj["error_code"] = error_code_name(st.error.code);
        sj["error_message"] = safe(st.error.message);
        sj["raw_code"] = st.error.raw_code;
        stages.push_back(std::move(sj));
    }
    j["stages"] = std::move(stages);
    return j;
}

core::Result<core::ProbeResult> result_from_json(const Json& j) {
    try {
        const Fields row(j);
        core::ProbeResult r;
        const auto timestamp = core::try_parse_time_iso(row.text("timestamp"));
        if (!timestamp) throw InvalidField{"timestamp"};
        r.timestamp = *timestamp;
        r.target_id = row.text("target_id");
        r.target_label = row.text("target_label");
        r.host = row.text("host");
        r.port = static_cast<uint16_t>(row.integer("port", 0, 65535));
        const auto path = row.text("path");
        if (path == "direct") r.path = core::ProbePathKind::Direct;
        else if (path == "http_proxy") r.path = core::ProbePathKind::HttpProxy;
        else if (path == "socks5_proxy") r.path = core::ProbePathKind::Socks5Proxy;
        else throw InvalidField{"path"};
        r.actual_path = row.text("actual_path");
        r.success = row.flag("success");
        r.error = row.error();
        r.error.stage = row.text("error_stage");
        r.icmp_sent = row.integer("icmp_sent", 0);
        r.icmp_received = row.integer("icmp_received", 0, r.icmp_sent);
        r.icmp_interpretation = row.text("icmp_interpretation");
        const auto& rtts = row.list("icmp_rtt_ms");
        r.icmp_rtt_ms.reserve(rtts.size());
        for (const auto& v : rtts) {
            if (!v.is_number() || !std::isfinite(v.as_number()) || v.as_number() < 0) {
                throw InvalidField{"icmp_rtt_ms"};
            }
            r.icmp_rtt_ms.push_back(v.as_number());
        }
        r.tcp_connect_ms = row.latency("tcp_connect_ms");
        if (const auto* v = j.find("http_status"); v && !v->is_null()) {
            r.http_status = row.integer("http_status", 0, 999);
        }
        r.http_ttfb_ms = row.latency("http_ttfb_ms");
        r.total_duration_ms = row.duration("total_duration_ms");
        const auto& stages = row.list("stages");
        r.stages.reserve(stages.size());
        for (const auto& item : stages) {
            const Fields stage(item);
            core::ProbeStage st;
            st.name = stage.text("name");
            st.ok = stage.flag("ok");
            st.duration_ms = stage.duration("duration_ms");
            st.http_status = stage.integer("http_status", 0, 999);
            st.error = stage.error();
            r.stages.push_back(std::move(st));
        }
        return r;
    } catch (const InvalidField& bad) {
        return core::make_error(core::ErrorCode::Internal, "json", std::string("invalid field: ") + bad.name);
    }
}

Json snapshot_to_json(const core::SystemSnapshot& s) {
    Json j;
    j["timestamp"] = core::format_time_iso(s.timestamp);
    Json adapters(Json::Array{});
    for (const auto& a : s.adapters) {
        Json aj;
        aj["name"] = safe(a.name);
        aj["description"] = safe(a.description);
        aj["mac_masked"] = a.mac_masked;
        aj["up"] = a.up;
        Json v4(Json::Array{}), v6(Json::Array{});
        for (const auto& ip : a.ipv4) v4.push_back(safe(ip));
        for (const auto& ip : a.ipv6) v6.push_back(safe(ip));
        aj["ipv4"] = std::move(v4);
        aj["ipv6"] = std::move(v6);
        adapters.push_back(std::move(aj));
    }
    j["adapters"] = std::move(adapters);
    Json routes(Json::Array{});
    for (const auto& rt : s.routes) {
        Json rj;
        rj["destination"] = safe(rt.destination);
        rj["gateway"] = safe(rt.gateway);
        rj["interface"] = safe(rt.interface_name);
        rj["metric"] = rt.metric;
        routes.push_back(std::move(rj));
    }
    j["default_routes"] = std::move(routes);
    Json dns(Json::Array{});
    for (const auto& d : s.dns) {
        Json dj;
        dj["suffix"] = safe(d.suffix);
        Json arr(Json::Array{});
        for (const auto& ip : d.servers) arr.push_back(safe(ip));
        dj["servers"] = std::move(arr);
        dns.push_back(std::move(dj));
    }
    j["dns"] = std::move(dns);
    Json pj;
    pj["enabled"] = s.proxy.enabled;
    pj["server_redacted"] = safe(s.proxy.server_redacted);
    pj["bypass"] = safe(s.proxy.bypass);
    pj["source"] = safe(s.proxy.source);
    j["system_proxy"] = std::move(pj);
    j["note"] = "Read-only snapshot. Direct probes cannot bypass OS-level TUN/routing.";
    return j;
}

core::Result<void> validate_export_path(const std::filesystem::path& output,
                                        const std::filesystem::path& protected_file) {
    std::error_code ec;
    const auto invalid = [&]() {
        return core::make_error(core::ErrorCode::InvalidArgument, "export", "cannot verify export path", ec.value());
    };
    const auto absolute = std::filesystem::absolute(output, ec);
    if (ec) return invalid();
    const auto dest = std::filesystem::weakly_canonical(absolute, ec);
    if (ec) return invalid();
    const auto source = std::filesystem::absolute(protected_file, ec);
    if (ec) return invalid();
    const auto original = std::filesystem::weakly_canonical(source, ec);
    if (ec) return invalid();
#ifdef _WIN32
    bool same = _wcsicmp(dest.c_str(), original.c_str()) == 0;
#else
    bool same = dest == original;
#endif
    if (!same && std::filesystem::exists(dest, ec) && std::filesystem::exists(original, ec)) {
        same = std::filesystem::equivalent(dest, original, ec); // Includes hard links.
    }
    if (ec) return invalid();
    if (same) return core::make_error(core::ErrorCode::InvalidArgument, "export",
        "export destination overlaps history, input or another export");
    return {};
}

void write_results_array(std::ostream& out, const std::vector<core::ProbeResult>& results) {
    out << '[';
    bool first = true;
    for (const auto& r : results) {
        if (!out) return;
        if (!first) out << ',';
        first = false;
        out << result_to_json(r).dump();
    }
    out << ']';
}

namespace {

// Reserve a unique sibling directory with a single filesystem operation.
// Never open the destination for truncation. A failed write or replacement
// must leave the old report (including any other hard links) untouched.
struct PendingReport {
    std::filesystem::path directory;
    std::filesystem::path file;

    ~PendingReport() {
        std::error_code ec;
        std::filesystem::remove(file, ec);
        std::filesystem::remove(directory, ec);
    }
};

template<class Writer>
core::Result<void> write_report(const std::filesystem::path& destination, Writer write) {
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = destination.parent_path() / (".netscope-export-" + std::to_string(unique));
    std::error_code ec;
    if (!std::filesystem::create_directory(dir, ec)) {
        return core::make_error(core::ErrorCode::Internal, "export", "cannot create temporary output", ec.value());
    }
    const PendingReport pending{dir, dir / "report.tmp"};
    std::ofstream out(pending.file, std::ios::binary);
    if (!out) return core::make_error(core::ErrorCode::Internal, "export", "cannot open temporary output");
    write(out);
    out.close();
    if (!out) return core::make_error(core::ErrorCode::Internal, "export", "failed writing report");
    std::filesystem::rename(pending.file, destination, ec);
    if (ec) return core::make_error(core::ErrorCode::Internal, "export", "cannot replace output file", ec.value());
    return {};
}

void write_csv(std::ostream& out, const std::vector<core::ProbeResult>& results) {
    out << "\xEF\xBB\xBF"; // UTF-8 BOM for Excel Chinese compatibility
    out << "timestamp,target_id,target_label,host,port,actual_path,success,error_code,error_stage,"
           "error_message,raw_code,dns_ms,icmp_sent,icmp_received,loss_pct,jitter_ms,tcp_connect_ms,"
           "http_status,http_ttfb_ms,total_duration_ms,icmp_interpretation\n";
    for (const auto& r : results) {
        if (!out) break;
        int64_t dns_ms = -1;
        for (const auto& st : r.stages) {
            if (st.name == "dns" || st.name == "dns_proxy") { dns_ms = st.duration_ms; break; }
        }
        double loss = r.icmp_sent > 0
            ? 100.0 * static_cast<double>(r.icmp_sent - r.icmp_received) / static_cast<double>(r.icmp_sent)
            : -1.0;
        const auto jitter = opt_num(core::mean_jitter(r.icmp_rtt_ms));
        out << csv_cell(core::format_time_iso(r.timestamp)) << ','
            << csv_cell(r.target_id) << ',' << csv_cell(r.target_label) << ','
            << csv_cell(r.host) << ',' << r.port << ','
            << csv_cell(r.actual_path) << ',' << (r.success ? "true" : "false") << ','
            << csv_cell(error_code_name(r.error.code)) << ',' << csv_cell(r.error.stage) << ','
            << csv_cell(r.error.message) << ',' << r.error.raw_code << ',' << dns_ms << ','
            << r.icmp_sent << ',' << r.icmp_received << ','
            << (loss < 0 ? std::string() : std::to_string(loss)) << ','
            << jitter << ',' << opt_num(r.tcp_connect_ms) << ','
            << (r.http_status ? std::to_string(*r.http_status) : std::string()) << ','
            << opt_num(r.http_ttfb_ms) << ',' << r.total_duration_ms << ','
            << csv_cell(r.icmp_interpretation) << '\n';
    }
}

} // namespace

core::Result<void> export_json(const std::vector<core::ProbeResult>& results,
                               const std::filesystem::path& file) {
    return write_report(file, [&](std::ostream& out) {
        out << "{\"count\":" << results.size() << ",\"generated_at\":\""
            << core::format_time_iso(core::Clock::now()) << "\",\"results\":";
        write_results_array(out, results);
        out << "}\n";
    });
}

core::Result<void> export_csv(const std::vector<core::ProbeResult>& results,
                              const std::filesystem::path& file) {
    return write_report(file, [&](std::ostream& out) { write_csv(out, results); });
}

} // namespace netscope::storage
