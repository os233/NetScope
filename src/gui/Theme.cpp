#include "Theme.hpp"
#include <QApplication>

namespace netscope::gui {

const ThemeTokens& tokens(bool dark) noexcept {
    static const ThemeTokens light{
        QColor("#F3F6FB"), QColor("#FFFFFF"), QColor("#F7F9FD"), QColor("#ECF0F7"), QColor("#F4F7FC"),
        QColor("#D7DFEC"), QColor("#E2E8F2"), QColor("#12213C"), QColor("#40516C"), QColor("#61728C"),
        QColor("#2456DC"), QColor("#E9F0FF"), QColor("#087958"), QColor("#E0F7EF"),
        QColor("#9C560D"), QColor("#FFF0D8"), QColor("#BD3545"), QColor("#FFE8EC"),
        QColor("#E3EAF3"), QColor("#9BAAC1"), QColor("#D17A1B"), QColor("#078874"), QColor("#FFFFFF"),
        QColor("#285BE6"), QColor("#194BD1")
    };
    static const ThemeTokens night{
        QColor("#0C1321"), QColor("#151F31"), QColor("#1B283D"), QColor("#202E44"), QColor("#1C2A40"),
        QColor("#354560"), QColor("#273751"), QColor("#F0F5FF"), QColor("#CBD6E9"), QColor("#9EAEC6"),
        QColor("#92B5FF"), QColor("#213963"), QColor("#65E2B6"), QColor("#133F39"),
        QColor("#FFC17F"), QColor("#493421"), QColor("#FF97A5"), QColor("#4A2535"),
        QColor("#2A3951"), QColor("#607594"), QColor("#FFB462"), QColor("#46D8B9"), QColor("#FFFFFF"),
        QColor("#3566E5"), QColor("#4275F7")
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
    p.setColor(QPalette::Highlight, t.action);
    p.setColor(QPalette::PlaceholderText, t.muted);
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
QWidget { font-family: "Microsoft YaHei UI", "Segoe UI"; font-size: 13px; }
QMainWindow, QWidget#central, QDialog { background: %1; color: %2; }
QFrame#side { background: %3; border: 0; border-right: 1px solid %6; }
QFrame#card, QFrame#configBar, QFrame#metricPanel, QFrame#notice {
  background: %3; border: 1px solid %6; border-radius: 15px;
}
QFrame#subtleBox { background: %5; border: 1px solid %6; border-radius: 11px; }
QFrame#segmented { background: %18; border: none; border-radius: 10px; }
QFrame#divider { background: %6; border: none; }
QFrame#hint { background: %8; border: none; border-radius: 12px; }
QLabel { color: %2; background: transparent; }
QLabel[role="title"] { font-size: 23px; font-weight: 700; }
QLabel[role="brand"] { font-family: "Segoe UI"; font-size: 21px; font-weight: 700; }
QLabel[role="sub"], QLabel[role="cap"] { font-size: 12px; color: %7; }
QLabel[role="muted"] { font-size: 12px; color: %7; }
QLabel[role="overline"] { font-weight: 600; color: %7; font-size: 11px; }
QLabel[role="body"] { color: %17; }
QLabel[role="strong"] { font-size: 14px; font-weight: 600; }
QLabel[role="cardTitle"] { font-weight: 700; font-size: 15px; }
QLabel[role="accent"] { color: %15; font-weight: 600; }
QLabel[role="error"] { color: %14; font-size: 12px; }
QLabel[role="kpiLabel"] { font-size: 12px; color: %17; font-weight: 500; }
QLabel[role="kpiValue"] { font-family: "Segoe UI", "Microsoft YaHei UI"; font-weight: 700; font-size: 25px; }
QLabel[role="kpiValue"][compact="true"] { font-size: 20px; }
QLabel[role="kpiValue"][longValue="true"] { font-size: 20px; }
QLabel[role="kpiValue"][longValue="true"][compact="true"] { font-size: 16px; }
QLabel[role="kpiValue"][missing="true"] { color: %7; font-size: 19px; font-weight: 500; }
QLabel[role="kpiHint"] { font-size: 11px; color: %7; }
QLabel[role="statusHead"] { font-size: 20px; font-weight: 700; color: #FFFFFF; }
QLabel[role="statusLine"] { font-size: 12px; color: #E9F3FF; }
QLabel[role="statusMeta"] { font-size: 11px; color: #CAE3FF; }
QLabel[role="onBlue"] { font-size: 11px; font-weight: 600; color: #FFFFFF;
  background: rgba(255,255,255,36); border-radius: 9px; padding: 2px 8px; }
QLabel[role="pillOk"], QLabel[role="pillWarn"], QLabel[role="pillErr"], QLabel[role="pillInfo"],
QLabel[role="pillNeutral"] { border-radius: 8px; padding: 3px 8px; font-size: 12px; font-weight: 600; }
QLabel[role="pillOk"] { background: %9; color: %10; }
QLabel[role="pillWarn"] { background: %11; color: %12; }
QLabel[role="pillErr"] { background: %13; color: %14; }
QLabel[role="pillInfo"] { background: %8; color: %15; }
QLabel[role="pillNeutral"] { background: %18; color: %17; }
QPushButton { background: %3; color: %17; border: 1px solid %4; border-radius: 9px;
  font-weight: 500; min-height: 20px; padding: 6px 12px; }
QPushButton:hover { background: %5; border-color: %7; color: %2; }
QPushButton:pressed { background: %18; }
QPushButton:focus { border-color: %15; }
QPushButton[role="primary"], QPushButton[role="stop"] { color: %16; background: %20; border-color: %20;
  font-weight: 600; padding: 8px 15px; font-size: 14px; border-radius: 10px; }
QPushButton[role="primary"]:hover { background: %21; }
QPushButton[role="primary"]:focus, QPushButton[role="stop"]:focus { border-color: %2; }
QPushButton[role="stop"] { background: #C33B4C; border-color: #C33B4C; }
QPushButton[role="stop"]:hover { background: #B22739; }
QPushButton[role="danger"] { color: %14; background: %3; border-color: %4; }
QPushButton[role="danger"]:hover { background: %13; border-color: %14; }
QPushButton[role="nav"] { background: transparent; border: none; min-height: 46px; max-height: 46px; padding: 0; }
QPushButton[role="nav"][compact="true"] { min-height: 53px; max-height: 53px; }
QPushButton[role="chip"] { background: %5; color: %17; padding: 6px 11px; }
QPushButton[role="chip"]:checked { background: %8; color: %15; border-color: %15; font-weight: 600; }
QPushButton[role="seg"], QPushButton[role="ghost"] { background: transparent; color: %17;
  padding: 3px 10px; border-radius: 7px; border-color: transparent; font-size: 12px; }
QPushButton[role="seg"]:hover, QPushButton[role="ghost"]:hover { background: %5; color: %15; }
QPushButton[role="seg"]:checked { background: %3; border-color: %6; color: %15; font-weight: 600; }
QPushButton[role="ghost"] { color: %15; padding: 4px 7px; font-weight: 600; }
QPushButton[role="ghost"]:checked { background: %8; }
QPushButton[role="chip"]:focus, QPushButton[role="ghost"]:focus, QPushButton[role="seg"]:focus { border-color: %15; }
QPushButton:disabled, QPushButton[role="chip"]:disabled, QPushButton[role="danger"]:disabled,
QPushButton[role="ghost"]:disabled { color: %7; background: %5; border-color: %6; }
QPushButton[role="chip"]:checked:disabled { background: %8; color: %17; }
QPushButton::menu-indicator { width: 0; height: 0; }
QPushButton#export { padding-right: 28px; }
QLineEdit, QSpinBox, QComboBox { background: %5; color: %2; border: 1px solid %4;
  border-radius: 9px; padding: 6px 10px; min-height: 20px; selection-background-color: %20; selection-color: %16; }
QLineEdit:hover, QSpinBox:hover, QComboBox:hover { border-color: %7; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: %15; background: %3; }
QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled { background: %18; color: %7; border-color: %6; }
QComboBox { padding: 4px 9px; font-size: 12px; }
QComboBox::drop-down { border: none; width: 23px; }
QComboBox::down-arrow, QSpinBox::up-arrow, QSpinBox::down-arrow { image: none; width: 0; height: 0; }
QComboBox QAbstractItemView, QMenu { background: %3; color: %2; border: 1px solid %4;
  selection-background-color: %8; selection-color: %15; padding: 4px; }
QComboBox QAbstractItemView::item { min-height: 26px; padding: 3px 7px; }
QMenu::item { padding: 7px 24px 7px 14px; border-radius: 6px; }
QMenu::item:selected { background: %8; color: %15; }
QMenu::separator { height: 1px; background: %6; margin: 4px 8px; }
QSpinBox::up-button, QSpinBox::down-button { background: transparent; border: none; width: 24px; }
QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: %8; border-radius: 6px; }
QCheckBox { color: %17; spacing: 7px; }
QTableWidget { background: %3; alternate-background-color: %5; color: %17; font-size: 12px;
  border: none; gridline-color: %6; selection-background-color: %8; selection-color: %2; outline: 0; }
QHeaderView { background: %19; }
QHeaderView::section { background: %19; color: %17; border: 0; border-bottom: 1px solid %6;
  font-size: 12px; padding: 7px 6px; font-weight: 600; }
QTableWidget::item { padding: 1px 5px; border-bottom: 1px solid %6; }
QTableWidget::item:hover { background: %5; }
QTableWidget::item:selected { background: %8; color: %2; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: transparent; color: %17; border: none; border-bottom: 2px solid transparent; padding: 7px 12px; }
QTabBar::tab:selected { color: %15; border-bottom-color: %15; font-weight: 700; }
QScrollArea, QStackedWidget { background: transparent; border: none; }
QSplitter::handle { background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
QScrollBar::handle:vertical { background: %4; border-radius: 4px; min-height: 30px; }
QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background: %7; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
QScrollBar::handle:horizontal { background: %4; border-radius: 4px; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; width: 0; }
QToolTip { background: %2; color: %3; border: 1px solid %4; padding: 6px; }
)")
        .arg(c(t.bg), c(t.text), c(t.surface), c(t.border), c(t.subtle), c(t.borderSoft), c(t.muted),
             c(t.accentSoft), c(t.okSoft), c(t.ok), c(t.warnSoft), c(t.warn),
             c(t.errSoft), c(t.err), c(t.accent), c(t.primaryFg), c(t.text2), c(t.seg), c(t.head),
             c(t.action), c(t.actionHover));
}

} // namespace netscope::gui
