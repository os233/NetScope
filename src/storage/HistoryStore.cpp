#include "HistoryStore.hpp"
#include "Exporter.hpp"
#include "Json.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <future>
#include <optional>
#include <span>

namespace netscope::storage {
namespace {

core::Result<void> append_rows(const std::filesystem::path& file, std::span<const core::ProbeResult> results) {
    if (results.empty()) return {};
    std::error_code ec;
    if (!file.parent_path().empty()) std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) return core::make_error(core::ErrorCode::Internal, "history", "cannot create data directory", ec.value());
    std::fstream out(file, std::ios::binary | std::ios::in | std::ios::app);
    if (!out) return core::make_error(core::ErrorCode::Internal, "history", "cannot open local history file");

    // Isolate a partial final line after an interrupted write. Never truncate or
    // rewrite the old file, even if its last record is malformed.
    out.seekg(0, std::ios::end);
    if (out.tellg() > 0) {
        out.seekg(-1, std::ios::end);
        const int last = out.get();
        out.seekp(0, std::ios::end);
        if (last != '\n') out.put('\n');
    }
    for (const auto& r : results) {
        if (!out) break;
        auto line = result_to_json(r).dump();
        line.push_back('\n');
        out.write(line.data(), static_cast<std::streamsize>(line.size()));
    }
    out.close();
    if (!out) return core::make_error(core::ErrorCode::Internal, "history", "failed writing history");
    return {};
}

core::Result<HistoryRead> read_rows(const std::filesystem::path& file, core::TimePoint cutoff,
                                    std::size_t tail, const core::CancellationToken& token) {
    HistoryRead out;
    const auto cancelled = [] {
        return core::make_error(core::ErrorCode::Cancelled, "history", "history read cancelled");
    };
    if (token.is_cancelled()) return cancelled();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return core::make_error(core::ErrorCode::Internal, "history", "expected a local history file", ec.value());
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) return core::make_error(core::ErrorCode::Internal, "history", "cannot open local history file");
    // One file reader, at most one extra decoder. Decode bounded batches in
    // parallel, then consume slots in file order to preserve identical timestamps.
    constexpr std::size_t batch_size = 1024;
    constexpr std::size_t batch_bytes = 2 * 1024 * 1024;
    std::vector<std::string> lines;
    std::vector<std::optional<core::ProbeResult>> decoded;
    bool first = true;
    const auto decode = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end && !token.is_cancelled(); ++i) {
            auto value = Json::parse(lines[i]);
            if (!value) continue;
            auto record = result_from_json(*value);
            if (record.ok()) decoded[i] = std::move(record.value());
        }
    };
    while (in) {
        std::size_t bytes = 0;
        lines.clear();
        std::string line;
        while (lines.size() < batch_size && bytes < batch_bytes && std::getline(in, line)) {
            if (token.is_cancelled()) return cancelled();
            if (first && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
            first = false;
            if (line.empty() || line == "\r") continue;
            bytes += line.size();
            lines.push_back(std::move(line));
        }
        decoded.clear();
        decoded.resize(lines.size());
        if (lines.size() >= 256) {
            const auto middle = lines.size() / 2;
            auto second = std::async(std::launch::async, decode, middle, lines.size());
            decode(0, middle);
            second.get();
        } else {
            decode(0, lines.size());
        }
        if (token.is_cancelled()) return cancelled();
        for (auto& row : decoded) {
            if (!row) { ++out.skipped; continue; }
            if (row->timestamp < cutoff) continue;
            // The history page needs the latest matching rows and the full count.
            if (tail && out.results.size() == tail) out.results[out.total % tail] = std::move(*row);
            else out.results.push_back(std::move(*row));
            ++out.total;
        }
    }
    if (in.bad() || !in.eof()) return core::make_error(core::ErrorCode::Internal, "history", "failed reading local history");
    if (tail && out.total > tail) {
        const auto offset = static_cast<std::ptrdiff_t>(out.total % tail);
        std::rotate(out.results.begin(), out.results.begin() + offset, out.results.end());
    }
    return out;
}

#ifdef _WIN32
std::filesystem::path environment_path(const wchar_t* key) {
    wchar_t* value = nullptr;
    if (_wdupenv_s(&value, nullptr, key) != 0 || !value) return {};
    std::filesystem::path path(value);
    std::free(value);
    return path;
}
#endif

} // namespace

std::filesystem::path default_data_dir() {
#ifdef _WIN32
    if (auto path = environment_path(L"NETSCOPE_DATA_DIR"); !path.empty()) return path;
    if (auto local = environment_path(L"LOCALAPPDATA"); !local.empty()) return local / "NetScope";
#endif
    return std::filesystem::current_path() / ".netscope-data";
}

HistoryStore::HistoryStore(std::filesystem::path data_dir)
    : data_dir_(std::move(data_dir)), file_(data_dir_ / "history.jsonl") {}

core::Result<void> HistoryStore::append(const core::ProbeResult& result) {
    return append_rows(file_, {&result, 1});
}

core::Result<void> HistoryStore::append_batch(const std::vector<core::ProbeResult>& results) {
    return append_rows(file_, results);
}

core::Result<HistoryRead> read_history_file(const std::filesystem::path& file,
                                            const core::CancellationToken& token) {
    return read_rows(file, core::TimePoint::min(), 0, token);
}

core::Result<HistoryRead> HistoryStore::load_checked(std::chrono::seconds max_age, std::size_t tail,
                                                    const core::CancellationToken& token) const {
    std::error_code ec;
    if (!std::filesystem::exists(file_, ec) && !ec) {
        if (!std::filesystem::exists(data_dir_, ec) && !ec) return HistoryRead{};
        if (std::filesystem::is_directory(data_dir_, ec)) return HistoryRead{};
        return core::make_error(core::ErrorCode::Internal, "history", "invalid local data directory", ec.value());
    }
    return read_rows(file_, core::Clock::now() - max_age, tail, token);
}

std::vector<core::ProbeResult> HistoryStore::load(std::chrono::hours max_age) const {
    auto read = load_checked(max_age);
    if (!read.ok()) return {}; // Compatibility for callers of the original vector-only API.
    return std::move(read->results);
}

} // namespace netscope::storage
