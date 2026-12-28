#pragma once
#include "Types.hpp"
#include <QString>
#include <QWidget>

namespace netscope::gui {

// Human-readable, IP/MAC/credential-masked cards built from a real read-only snapshot.
QWidget* build_snapshot_compact(const core::SystemSnapshot& snap, bool dark, QWidget* parent);
QWidget* build_snapshot_detail(const core::SystemSnapshot& snap, bool dark, QWidget* parent);
QString snapshot_plain_summary(const core::SystemSnapshot& snap);

} // namespace netscope::gui
