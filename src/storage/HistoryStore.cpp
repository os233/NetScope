#include "HistoryStore.hpp"
#include "Exporter.hpp"
#include "Json.hpp"
#include "Redaction.hpp"
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace netscope::storage {

std::filesystem::path default_data_dir() {
#ifdef _WIN32
    char* override_dir = nullptr;
    if (_dupenv_s(&override_dir, nullptr, "NETSCOPE_DATA_DIR") == 0 && override_dir != nullptr) {
        std::filesystem::path dir(override_dir);
        free(override_dir);
        if (!dir.empty()) return dir;
    } else if (override_dir) {
        free(override_dir);
    }
    char* local = nullptr;
    if (_dupenv_s(&local, nullptr, "LOCALAPPDATA") == 0 && local != nullptr) {
        std::filesystem::path dir(local);
        free(local);
        return dir / "NetScope";
    }
    if (local) free(local);
#endif
    return std::filesystem::current_path() / ".netscope-data";
}

HistoryStore::HistoryStore(std::filesystem::path data_dir)
    : data_dir_(std::move(data_dir)), file_(data_dir_ / "history.jsonl") {}

core::Result<void> HistoryStore::append(const core::ProbeResult& result) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir_, ec);
    if (ec) return core::make_error(core::ErrorCode::Internal, "history", "cannot create data directory");
    std::ofstream out(file_, std::ios::binary | std::ios::app);
    if (!out) return core::make_error(core::ErrorCode::Internal, "history", "cannot open local history file");
    out << result_to_json(result).dump() << "\n";
    if (!out) return core::make_error(core::ErrorCode::Internal, "history", "failed writing history");
    return {};
}

core::Result<void> HistoryStore::append_batch(const std::vector<core::ProbeResult>& results) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir_, ec);
    if (ec) return core::make_error(core::ErrorCode::Internal, "history", "cannot create data directory");
    std::ofstream out(file_, std::ios::binary | std::ios::app);
    if (!out) return core::make_error(core::ErrorCode::Internal, "history", "cannot open local history file");
    for (const auto& r : results) out << result_to_json(r).dump() << "\n";
    if (!out) return core::make_error(core::ErrorCode::Internal, "history", "failed writing history");
    return {};
}

std::vector<core::ProbeResult> HistoryStore::load(std::chrono::hours max_age) const {
    std::vector<core::ProbeResult> out;
    std::ifstream in(file_, std::ios::binary);
    if (!in) return out;
    const auto cutoff = core::Clock::now() - max_age;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        auto parsed = Json::parse(line);
        if (!parsed) continue;
        auto decoded = result_from_json(*parsed);
        if (!decoded.ok()) continue; // skip malformed history line
        if (decoded.value().timestamp < cutoff) continue;
        out.push_back(std::move(decoded.value()));
    }
    return out;
}

} // namespace netscope::storage
