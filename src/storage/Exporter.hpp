#pragma once
#include "Error.hpp"
#include "Json.hpp"
#include "Types.hpp"
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace netscope::storage {

Json result_to_json(const core::ProbeResult& r);
// Exact inverse of result_to_json (used by HistoryStore and Qt GUI to avoid partial parsing).
core::Result<core::ProbeResult> result_from_json(const Json& j);
Json snapshot_to_json(const core::SystemSnapshot& s);
void write_results_array(std::ostream& out, const std::vector<core::ProbeResult>& results);
core::Result<void> validate_export_path(const std::filesystem::path& output,
                                        const std::filesystem::path& protected_file);
core::Result<void> export_json(const std::vector<core::ProbeResult>& results,
                               const std::filesystem::path& file);
core::Result<void> export_csv(const std::vector<core::ProbeResult>& results,
                              const std::filesystem::path& file);

} // namespace netscope::storage
