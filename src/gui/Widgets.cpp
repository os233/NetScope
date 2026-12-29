#include "Widgets.hpp"
#include <QApplication>
#include <QDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace netscope::gui {
namespace {

class ShortLabel final : public QLabel {
public:
    ShortLabel(const QString& text, QWidget* parent) : QLabel(text, parent) {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setToolTip(text.toHtmlEscaped());
    }
protected:
    void paintEvent(QPaintEvent* event) override {
        const auto area = contentsRect();
        if (fontMetrics().horizontalAdvance(text()) <= area.width()) {
            QLabel::paintEvent(event);
            return;
        }
        QPainter p(this);
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(area, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(text(), Qt::ElideRight, area.width()));
    }
};

class OutcomeDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const auto& t = current_theme();
        QStyleOptionViewItem cell(option);
        initStyleOption(&cell, index);
        const QString full = cell.text;
        cell.text.clear();
        cell.widget->style()->drawControl(QStyle::CE_ItemViewItem, &cell, p, cell.widget);
        const QString kind = index.data(Qt::UserRole).toString();
        const bool ok = kind == "ok", cancelled = kind == "cancel";
        const QColor fg = ok ? t.ok : (cancelled ? t.warn : t.err);
        const auto area = cell.rect.adjusted(5, 0, -5, 0);
        const auto msg = cell.fontMetrics.elidedText(full, Qt::ElideRight, qMax(0, area.width() - 22));
        const QRectF tag(area.left(), area.center().y() - 10, cell.fontMetrics.horizontalAdvance(msg) + 22, 21);
        p->save();
        p->setClipRect(cell.rect);
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(Qt::NoPen);
        p->setBrush(ok ? t.okSoft : (cancelled ? t.warnSoft : t.errSoft));
        p->drawRoundedRect(tag, 7, 7);
        p->setBrush(fg);
        p->drawEllipse(QPointF(tag.left() + 8, tag.center().y()), 2.5, 2.5);
        p->setPen(fg);
        p->setFont(cell.font);
        p->drawText(tag.adjusted(14, 0, -3, 0), Qt::AlignVCenter | Qt::AlignLeft, msg);
        p->restore();
    }
};

void setup_dialog(QDialog* box, const QString& title, const QString& msg, bool destructive) {
    box->setWindowTitle(QStringLiteral("NetScope"));
    box->setProperty("reduceMotion", !motion_enabled(box->parentWidget()));
    box->setStyleSheet(stylesheet(current_theme().bg.lightness() < 128));
    box->setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    box->setWindowModality(Qt::WindowModal);
    box->setFixedWidth(445);
    auto* root = new QVBoxLayout(box);
    root->setContentsMargins(18, 18, 18, 18);
    root->setSpacing(16);
    auto* panel = card_frame(box, "notice");
    auto* row = new QHBoxLayout(panel);
    row->setContentsMargins(16, 16, 16, 18);
    row->setSpacing(13);
    row->addWidget(badge(panel, destructive ? Glyph::Trash : Glyph::Alert, 38,
                         destructive ? Ink::Danger : Ink::Warning), 0, Qt::AlignTop);
    auto* text = new QVBoxLayout;
    text->setSpacing(7);
    text->addWidget(label(title, "cardTitle", panel));
    auto* detail = paragraph(msg, "body", panel);
    detail->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    text->addWidget(detail);
    row->addLayout(text, 1);
    root->addWidget(panel);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    auto* back = new ActionButton(destructive ? QStringLiteral("取消") : QStringLiteral("知道了"), box,
                                  destructive ? "secondary" : "primary");
    back->setObjectName("dismiss");
    back->setDefault(true);
    back->setFocus();
    buttons->addWidget(back);
    QObject::connect(back, &QPushButton::clicked, box, &QDialog::reject);
    if (destructive) {
        auto* remove = new ActionButton(QStringLiteral("清空本地历史"), box, "stop");
        remove->setObjectName("confirmRemoval");
        buttons->addWidget(remove);
        QObject::connect(remove, &QPushButton::clicked, box, &QDialog::accept);
    }
    root->addLayout(buttons);
}

} // namespace

QLabel* label(const QString& text, const char* role, QWidget* parent) {
    auto* w = new QLabel(text, parent);
    w->setTextFormat(Qt::PlainText);
    w->setProperty("role", role);
    return w;
}

QLabel* paragraph(const QString& text, const char* role, QWidget* parent) {
    auto* w = label(text, role, parent);
    w->setWordWrap(true);
    w->setMinimumWidth(1);
    return w;
}

QLabel* elided(const QString& text, const char* role, QWidget* parent) {
    auto* w = new ShortLabel(text, parent);
    w->setProperty("role", role);
    return w;
}

QFrame* card_frame(QWidget* parent, const char* name) {
    auto* w = new QFrame(parent);
    w->setObjectName(name);
    return w;
}

ActionButton* action(QWidget* parent, const QString& text, Glyph glyph, const char* role, Ink ink) {
    auto* button = new ActionButton(text, parent, role);
    button->setIcon(symbol(glyph, ink));
    return button;
}

void set_style_property(QWidget* w, const char* key, const QVariant& value) {
    if (w->property(key) == value) return;
    w->setProperty(key, value);
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->updateGeometry();
    w->update();
}

QScrollArea* scroll_area(QWidget* parent, const QString& id) {
    auto* area = new QScrollArea(parent);
    area->setObjectName(id);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setMinimumSize(0, 0);
    area->viewport()->setAutoFillBackground(false);
    return area;
}

QHBoxLayout* heading(QWidget* parent, Glyph glyph, const QString& title) {
    auto* row = new QHBoxLayout;
    row->setSpacing(9);
    row->addWidget(badge(parent, glyph, 20));
    row->addWidget(label(title, "cardTitle", parent));
    return row;
}

QWidget* empty_panel(QWidget* parent, Glyph glyph, const QString& title, const QString& hint) {
    auto* box = new DeckCard(parent);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(20, 22, 20, 22);
    lay->setSpacing(7);
    lay->addStretch();
    lay->addWidget(badge(box, glyph, 42), 0, Qt::AlignHCenter);
    lay->addWidget(label(title, "strong", box), 0, Qt::AlignHCenter);
    auto* description = paragraph(hint, "muted", box);
    description->setAlignment(Qt::AlignCenter);
    lay->addWidget(description);
    lay->addStretch();
    return box;
}

void warning(QWidget* parent, const QString& title, const QString& message) {
    // Do not start a nested event loop while collecting worker results.
    auto* box = new QDialog(parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setObjectName("warning");
    setup_dialog(box, title, message, false);
    box->open();
}

bool confirm_history_removal(QWidget* parent) {
    QDialog box(parent);
    box.setObjectName("confirmHistory");
    setup_dialog(&box, QStringLiteral("清空本地历史记录？"),
                 QStringLiteral("将删除本机的 history.jsonl 文件。此操作无法撤销，当前会话的诊断结果会保留。"), true);
    return box.exec() == QDialog::Accepted;
}

ResultTable::ResultTable(QWidget* parent, bool history) : QTableWidget(parent), history_(history) {
    setObjectName(history ? "historyTable" : "resultsTable");
    const QStringList fields = history
        ? QStringList{"时间", "目标", "实际路径", "结果", "HTTP", "说明"}
        : QStringList{"时间", "目标", "实际路径", "DNS", "ICMP", "TCP", "HTTP", "响应头耗时", "结果", "说明"};
    const QList<int> widths = history
        ? QList<int>{150, 174, 246, 180, 66, 186}
        : QList<int>{80, 134, 165, 60, 90, 64, 60, 94, 130, 180};
    setColumnCount(static_cast<int>(fields.size()));
    setHorizontalHeaderLabels(fields);
    horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    horizontalHeader()->setStretchLastSection(true);
    horizontalHeader()->setMinimumSectionSize(48);
    for (int i = 0; i < widths.size(); ++i) setColumnWidth(i, widths.at(i));
    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(history ? 42 : 35);
    setItemDelegateForColumn(history ? 3 : 8, new OutcomeDelegate(this));
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setWordWrap(false);
    if (!history) horizontalHeader()->moveSection(8, 2);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setShowGrid(false);
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    setMinimumHeight(126);
    set_empty(true);
}

void ResultTable::set_empty(bool empty, bool filtered) {
    empty_ = empty;
    filtered_ = filtered;
    horizontalHeader()->setVisible(!empty);
    setHorizontalScrollBarPolicy(empty ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    viewport()->update();
}

void ResultTable::set_history_state(HistoryState state) {
    history_state_ = state;
    if (state == HistoryState::Loading) setAccessibleDescription(QStringLiteral("正在读取本地历史"));
    else if (state == HistoryState::Failed) setAccessibleDescription(QStringLiteral("本地历史读取失败"));
    else setAccessibleDescription({});
    viewport()->update();
}

void ResultTable::paintEvent(QPaintEvent* e) {
    QTableWidget::paintEvent(e);
    if (!empty_) return;
    QPainter p(viewport());
    const auto& t = current_theme();
    const auto bounds = viewport()->rect();
    const auto center = bounds.center();
    const int y = center.y();
    if (history_) {
        Glyph icon = filtered_ ? Glyph::Search : Glyph::History;
        auto title = filtered_ ? QStringLiteral("没有匹配的记录") : QStringLiteral("暂无本地历史");
        auto hint = filtered_ ? QStringLiteral("试试其他目标、路径或结果关键词")
                              : QStringLiteral("开启本地历史后，完成的诊断会出现在这里");
        if (history_state_ == HistoryState::Loading) {
            icon = Glyph::Refresh;
            title = accessibleDescription();
            hint = QStringLiteral("可先输入关键词，加载完成后将自动筛选");
        } else if (history_state_ == HistoryState::Failed) {
            icon = Glyph::Alert;
            title = accessibleDescription();
            hint = QStringLiteral("请检查历史目录和读取权限，然后点击刷新");
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(t.accentSoft);
        p.drawRoundedRect(QRect(center.x() - 28, y - 68, 56, 56), 17, 17);
        draw_symbol(p, QRect(center.x() - 14, y - 54, 28, 28), icon, t.accent);
        auto bold = font();
        bold.setPixelSize(16);
        bold.setBold(true);
        p.setFont(bold);
        p.setPen(t.text);
        p.drawText(QRect(0, y, bounds.width(), 24), Qt::AlignCenter, title);
        p.setFont(font());
        p.setPen(t.muted);
        p.drawText(QRect(0, y + 28, bounds.width(), 22), Qt::AlignCenter, hint);
    } else {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(t.subtle);
        p.drawRoundedRect(QRect(center.x() - 21, y - 36, 42, 42), 14, 14);
        draw_symbol(p, QRect(center.x() - 12, y - 27, 24, 24), Glyph::Empty, t.muted);
        p.setPen(t.muted);
        p.drawText(QRect(0, y + 13, bounds.width(), 22), Qt::AlignCenter, QStringLiteral("完成诊断后，在这里查看每条路径的结果"));
    }
}

ThemePreview::ThemePreview(bool dark, QWidget* parent)
    : QPushButton(dark ? QStringLiteral("深色") : QStringLiteral("浅色"), parent), dark_(dark) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(96);
    setMinimumWidth(128);
    setObjectName(dark ? "previewDark" : "previewLight");
}

void ThemePreview::paintEvent(QPaintEvent*) {
    const auto& t = current_theme();
    const auto& sample = tokens(dark_);
    const double w = width();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(isChecked() ? t.accentSoft : t.subtle);
    const bool active = isChecked() || hasFocus();
    p.setPen(QPen(active ? t.accent : underMouse() ? t.muted : t.border, active ? 1.7 : 1));
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 12, 12);
    auto block = [&](double x, double y, double dx, double dy, const QColor& color, int radius) {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(x, y, dx, dy), radius, radius);
    };
    block(9, 9, w - 18, 51, sample.bg, 7);
    block(11, 11, w * .20, 47, sample.surface, 6);
    block(16, 17, w * .2 - 10, 7, sample.accentSoft, 3);
    block(16, 30, w * .12, 3, sample.axis, 1);
    block(16, 38, w * .1, 3, sample.axis, 1);
    block(15 + w * .2, 11, w * .24, 18, sample.action, 4);
    block(19 + w * .44, 11, w * .56 - 30, 18, sample.surface, 4);
    block(15 + w * .2, 33, w * .8 - 26, 25, sample.surface, 4);
    QPainterPath wave;
    wave.moveTo(20 + w * .20, 51);
    wave.cubicTo(w * .52, 49, w * .55, 36, w * .65, 44);
    wave.cubicTo(w * .77, 54, w * .8, 42, w - 18, 41);
    p.setPen(QPen(sample.accent, 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawPath(wave);
    p.setPen(t.text);
    p.drawText(QRect(13, 63, width() - 26, 28), Qt::AlignVCenter, text());
    if (isChecked()) draw_symbol(p, QRect(width() - 31, 68, 18, 18), Glyph::Check, t.accent);
}

} // namespace netscope::gui
