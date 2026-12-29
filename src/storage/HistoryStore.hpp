#pragma once
#include "CancellationToken.hpp"
#include "Error.hpp"
#include "Types.hpp"
#include <chrono>
#include <filesystem>
#include <vector>

namespace netscope::storage {

struct HistoryRead {
    std::vector<core::ProbeResult> results;
    std::size_t total = 0;   // Matching rows, including those outside the retained tail.
    std::size_t skipped = 0; // Corrupt rows, not entries excluded by age.
};

// An explicit input file must exist. The default store may be empty on first use.
core::Result<HistoryRead> read_history_file(const std::filesystem::path& file,
                                            const core::CancellationToken& token = {});

class HistoryStore {
public:
    explicit HistoryStore(std::filesystem::path data_dir);

    core::Result<void> append(const core::ProbeResult& result);
    core::Result<void> append_batch(const std::vector<core::ProbeResult>& results);
    // Loads recent history from local NDJSON file (no network access).
    std::vector<core::ProbeResult> load(std::chrono::hours max_age = std::chrono::hours(72)) const;
    core::Result<HistoryRead> load_checked(std::chrono::seconds max_age, std::size_t tail = 0,
                                           const core::CancellationToken& token = {}) const;
    const std::filesystem::path& data_dir() const noexcept { return data_dir_; }
    const std::filesystem::path& file() const noexcept { return file_; }

private:
    std::filesystem::path data_dir_;
    std::filesystem::path file_;
};

std::filesystem::path default_data_dir();

} // namespace netscope::storage
