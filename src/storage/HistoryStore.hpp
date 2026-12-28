#pragma once
#include "Error.hpp"
#include "Types.hpp"
#include <chrono>
#include <filesystem>
#include <vector>

namespace netscope::storage {

class HistoryStore {
public:
    explicit HistoryStore(std::filesystem::path data_dir);

    core::Result<void> append(const core::ProbeResult& result);
    core::Result<void> append_batch(const std::vector<core::ProbeResult>& results);
    // Loads recent history from local NDJSON file (no network access).
    std::vector<core::ProbeResult> load(std::chrono::hours max_age = std::chrono::hours(72)) const;
    const std::filesystem::path& data_dir() const noexcept { return data_dir_; }

private:
    std::filesystem::path data_dir_;
    std::filesystem::path file_;
};

std::filesystem::path default_data_dir();

} // namespace netscope::storage
