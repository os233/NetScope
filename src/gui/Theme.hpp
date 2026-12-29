#pragma once
#include <QColor>
#include <QString>
#include <QPalette>

namespace netscope::gui {

struct ThemeTokens {
    QColor bg, surface, subtle, seg, head;
    QColor border, borderSoft, text, text2, muted;
    QColor accent, accentSoft, ok, okSoft, warn, warnSoft, err, errSoft;
    QColor grid, axis, pathHttp, pathSocks, primaryFg, action, actionHover;
};

const ThemeTokens& tokens(bool dark) noexcept;
QPalette palette(bool dark) noexcept;
QString stylesheet(bool dark) noexcept;
QString color_hex(const QColor& c);

} // namespace netscope::gui
