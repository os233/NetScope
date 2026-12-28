#include "Theme.hpp"
#include <QApplication>

namespace netscope::gui {

const ThemeTokens& tokens(bool dark) noexcept {
    static const ThemeTokens light{
        QColor("#F3F5F7"), QColor("#FFFFFF"), QColor("#F7F9FB"), QColor("#F1F4F7"), QColor("#F4F7FA"),
        QColor("#DDE3EA"), QColor("#E8EDF2"), QColor("#1B2430"), QColor("#566575"), QColor("#8493A3"),
        QColor("#246E8F"), QColor("#E6F1F6"), QColor("#2B7A5B"), QColor("#E7F4EE"),
        QColor("#A66A1F"), QColor("#FBF1E3"), QColor("#B84A45"), QColor("#FBECEB"),
        QColor("#E8EDF2"), QColor("#C9D3DE"), QColor("#B7791F"), QColor("#64748B"), QColor("#FFFFFF")
    };
    static const ThemeTokens night{
        QColor("#151A20"), QColor("#1D242C"), QColor("#232C35"), QColor("#27313C"), QColor("#25303A"),
        QColor("#303B47"), QColor("#2A343F"), QColor("#E9EFF5"), QColor("#A6B4C2"), QColor("#788899"),
        QColor("#59A9C9"), QColor("#1D3542"), QColor("#4EA883"), QColor("#1C352C"),
        QColor("#D29A4C"), QColor("#3A2D1E"), QColor("#E07972"), QColor("#3C2423"),
        QColor("#2A343F"), QColor("#425060"), QColor("#D29A4C"), QColor("#8FA3B8"), QColor("#FFFFFF")
    };
    return dark ? night : light;
}

QString color_hex(const QColor& c) { return c.name(QColor::HexRgb); }

QPalette palette(bool dark) noexcept {
    const auto& t = tokens(dark);
    QPalette p;
    p.setColor(QPalette::Window, t.bg);
    p.setColor(QPalette::WindowText, t.text);
    p.setColor(QPalette::Base, t.surface);
    p.setColor(QPalette::AlternateBase, t.subtle);
    p.setColor(QPalette::Text, t.text);
    p.setColor(QPalette::Button, t.surface);
    p.setColor(QPalette::ButtonText, t.text);
    p.setColor(QPalette::Highlight, t.accent);
    p.setColor(QPalette::HighlightedText, t.primaryFg);
    p.setColor(QPalette::ToolTipBase, t.surface);
    p.setColor(QPalette::ToolTipText, t.text);
    p.setColor(QPalette::Mid, t.border);
    p.setColor(QPalette::Light, t.borderSoft);
    p.setColor(QPalette::Dark, t.border);
    p.setColor(QPalette::Disabled, QPalette::WindowText, t.muted);
    p.setColor(QPalette::Disabled, QPalette::Text, t.muted);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, t.muted);
    return p;
}

QString stylesheet(bool dark) noexcept {
    const auto& t = tokens(dark);
    auto c = [](const QColor& v) { return v.name(QColor::HexRgb); };
    return QStringLiteral(R"(
QWidget { font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI", sans-serif; font-size: 9pt; }
QMainWindow, QWidget#central { background: %1; color: %2; }
QFrame#card, QFrame#side, QFrame#header, QFrame#configBar, QFrame#statusCard, QFrame#metricPanel {
  background: %3; border: 1px solid %4; border-radius: 8px;
}
QFrame#subtleBox { background: %5; border: 1px solid %6; border-radius: 6px; }
QFrame#sideFoot { background: %5; border: 1px solid %6; border-radius: 8px; }
QLabel { color: %2; background: transparent; }
QLabel[role="title"] { font-size: 14pt; font-weight: 700; color: %2; }
QLabel[role="sub"] { font-size: 8pt; color: %7; }
QLabel[role="cap"] { font-size: 8pt; color: %7; }
QLabel[role="muted"] { font-size: 8pt; color: %7; }
QLabel[role="kpiLabel"] { font-size: 8pt; color: %7; }
QLabel[role="kpiValue"] { font-size: 21pt; font-weight: 700; color: %2; }
QLabel[role="kpiValue"][compact="true"] { font-size: 14pt; }
QLabel[role="kpiUnit"] { font-size: 9pt; color: %7; }
QLabel[role="statusHead"] { font-size: 13pt; font-weight: 700; color: %2; }
QLabel[role="cardTitle"] { font-size: 10pt; font-weight: 700; color: %2; }
QLabel[role="pillOk"] { background: %9; color: %10; border-radius: 4px; padding: 2px 7px; font-size: 8pt; font-weight: 600; }
QLabel[role="pillWarn"] { background: %11; color: %12; border-radius: 4px; padding: 2px 7px; font-size: 8pt; font-weight: 600; }
QLabel[role="pillErr"] { background: %13; color: %14; border-radius: 4px; padding: 2px 7px; font-size: 8pt; font-weight: 600; }
QLabel[role="pillInfo"] { background: %8; color: %15; border-radius: 4px; padding: 2px 7px; font-size: 8pt; font-weight: 600; }
QPushButton { background: %3; color: %2; border: 1px solid %4; border-radius: 6px; padding: 6px 12px; }
QPushButton:hover { background: %5; }
QPushButton:disabled { color: %7; background: %5; border-color: %6; }
QPushButton[role="primary"] { background: %15; color: %16; border: 0; font-weight: 700; padding: 7px 16px; }
QPushButton[role="primary"]:hover { background: %15; }
QPushButton[role="danger"] { background: %3; color: %14; border: 1px solid %14; font-weight: 700; }
QPushButton[role="nav"] { background: transparent; border: 0; text-align: left; padding: 9px 8px; border-radius: 7px; color: %17; }
QPushButton[role="nav"]:hover { background: %5; }
QPushButton[role="nav"][active="true"] { background: %8; color: %15; font-weight: 700; }
QPushButton[role="chip"] { background: %18; border: 1px solid %6; border-radius: 5px; padding: 5px 9px; color: %17; }
QPushButton[role="chip"][checked="true"] { background: %3; color: %15; border-color: %4; font-weight: 700; }
QPushButton[role="seg"] { background: transparent; border: 0; border-radius: 4px; padding: 4px 8px; color: %17; }
QPushButton[role="seg"][checked="true"] { background: %3; color: %15; font-weight: 700; }
QPushButton[role="ghost"] { background: transparent; border: 0; color: %15; font-weight: 600; }
QLineEdit, QSpinBox, QComboBox { background: %5; color: %2; border: 1px solid %4;
  border-radius: 6px; padding: 5px 8px; selection-background-color: %15; selection-color: %16; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: %15; }
QSpinBox::up-button, QSpinBox::down-button { width: 14px; }
QCheckBox { color: %17; spacing: 6px; }
QCheckBox::indicator { width: 14px; height: 14px; border-radius: 3px; border: 1px solid %4; background: %5; }
QCheckBox::indicator:checked { background: %15; border-color: %15; }
QTableWidget { background: %3; alternate-background-color: %5; color: %17;
  border: 1px solid %6; border-radius: 6px; gridline-color: %6; outline: 0; }
QHeaderView::section { background: %19; color: %17; border: 0; border-bottom: 1px solid %6;
  padding: 5px 7px; font-weight: 700; }
QTableWidget::item { padding: 3px 6px; }
QTableWidget::item:selected { background: %8; color: %2; }
QTabWidget::pane { background: %3; border: 1px solid %4; border-radius: 8px; }
QTabBar::tab { background: %5; color: %17; border: 0; border-bottom: 2px solid transparent; padding: 7px 14px; }
QTabBar::tab:selected { color: %15; background: %3; border-bottom-color: %15; font-weight: 700; }
QScrollArea { background: transparent; border: 0; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
QScrollBar::handle:vertical { background: %4; border-radius: 4px; min-height: 24px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
QScrollBar::handle:horizontal { background: %4; border-radius: 4px; min-width: 24px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QProgressBar { background: %18; border: 0; border-radius: 4px; height: 6px; text-align: center; color: %7; }
QProgressBar::chunk { background: %15; border-radius: 4px; }
QToolTip { background: %2; color: %3; border: 1px solid %4; padding: 4px; }
)")
        .arg(c(t.bg), c(t.text), c(t.surface), c(t.border), c(t.subtle), c(t.borderSoft), c(t.muted),
             c(t.accentSoft), c(t.okSoft), c(t.ok), c(t.warnSoft), c(t.warn),
             c(t.errSoft), c(t.err), c(t.accent), c(t.primaryFg), c(t.text2), c(t.seg), c(t.head));
}

} // namespace netscope::gui
