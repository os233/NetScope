#include "TrendChart.hpp"
#include <QPainter>
#include <QPen>
#include <QFont>
#include <QFontMetrics>
#include <algorithm>
#include <cmath>

namespace netscope::gui {
namespace {

double nice_max(double v) {
    if (v <= 0) return 100.0;
    const double exp = std::pow(10.0, std::floor(std::log10(v)));
    const double frac = v / exp;
    const double step = (frac <= 1.0) ? 1.0 : (frac <= 2.0) ? 2.0 : (frac <= 5.0) ? 5.0 : 10.0;
    return step * exp;
}

QColor path_color(const ThemeTokens& t, core::ProbePathKind path) {
    switch (path) {
        case core::ProbePathKind::Direct: return t.accent;
        case core::ProbePathKind::HttpProxy: return t.pathHttp;
        case core::ProbePathKind::Socks5Proxy: return t.pathSocks;
    }
    return t.text2;
}

Qt::PenStyle path_style(core::ProbePathKind path) {
    switch (path) {
        case core::ProbePathKind::Direct: return Qt::SolidLine;
        case core::ProbePathKind::HttpProxy: return Qt::SolidLine;
        case core::ProbePathKind::Socks5Proxy: return Qt::DashLine;
    }
    return Qt::SolidLine;
}

QString path_label(core::ProbePathKind path) {
    switch (path) {
        case core::ProbePathKind::Direct: return QStringLiteral("直连");
        case core::ProbePathKind::HttpProxy: return QStringLiteral("HTTP 代理");
        case core::ProbePathKind::Socks5Proxy: return QStringLiteral("SOCKS5 代理");
    }
    return QStringLiteral("未知");
}

} // namespace

TrendChart::TrendChart(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(compact_ ? 150 : 190);
    setAutoFillBackground(true);
}

void TrendChart::set_theme(bool dark) {
    dark_ = dark;
    setPalette(netscope::gui::palette(dark));
    update();
}

void TrendChart::set_chart(const QString& title,
                           const QString& range_label,
                           const QStringList& x_labels,
                           std::vector<ChartSeries> series,
                           bool show_p95,
                           State state,
                           const QString& message) {
    title_ = title;
    range_label_ = range_label;
    x_labels_ = x_labels;
    series_ = std::move(series);
    show_p95_ = show_p95;
    state_ = state;
    message_ = message;
    update();
}

void TrendChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const auto& t = tokens(dark_);
    p.fillRect(rect(), t.surface);

    const int left = compact_ ? 38 : 52;
    const int right = 14;
    const int top = compact_ ? 46 : 56;
    const int bottom = compact_ ? 22 : 26;
    const QRect plot(left, top, qMax(10, width() - left - right), qMax(10, height() - top - bottom));

    QFont title_font = font();
    title_font.setPointSize(compact_ ? 9 : 10);
    title_font.setBold(true);
    p.setFont(title_font);
    p.setPen(t.text);
    p.drawText(QRect(10, 2, width() - 20, 18), Qt::AlignLeft | Qt::AlignVCenter, title_);

    QFont small = font();
    small.setPointSize(7);
    p.setFont(small);
    p.setPen(t.muted);
    p.drawText(QRect(10, compact_ ? 18 : 20, width() - 20, 13), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("纵轴 ms · 仅成功样本 · 失败不混入延迟"));
    p.drawText(QRect(10, 2, width() - 20, 18), Qt::AlignRight | Qt::AlignVCenter, range_label_);

    // Legend: one entry per distinct desensitized actual path in this series set.
    struct LegendEntry { core::ProbePathKind kind; QString text; };
    std::vector<LegendEntry> legend;
    if (series_.empty()) {
        for (auto kind : {core::ProbePathKind::Direct, core::ProbePathKind::HttpProxy,
                          core::ProbePathKind::Socks5Proxy}) {
            legend.push_back({kind, path_label(kind) + (show_p95_ ? QStringLiteral(" p95") : QStringLiteral(" p50"))});
        }
    } else {
        QStringList seen;
        for (const auto& s : series_) {
            const QString txt = (s.label.empty() ? path_label(s.path) : QString::fromStdString(s.label))
                + (show_p95_ ? QStringLiteral(" p95") : QStringLiteral(" p50"));
            if (seen.contains(txt)) continue;
            seen.append(txt);
            legend.push_back({s.path, txt});
        }
    }
    const int col_w = compact_ ? 104 : 128;
    const int max_cols = qMax(1, (width() - left - right) / col_w);
    int lx = left;
    const int legend_y = compact_ ? 31 : 36;
    QFontMetrics fm(small);
    for (std::size_t i = 0; i < legend.size() && static_cast<int>(i) < max_cols; ++i) {
        const auto& entry = legend[i];
        const QColor col = path_color(t, entry.kind);
        p.setPen(QPen(col, 2.2, path_style(entry.kind)));
        p.drawLine(lx, legend_y + 5, lx + 16, legend_y + 5);
        p.setPen(t.text2);
        const QString txt = fm.elidedText(entry.text, Qt::ElideRight, col_w - 22);
        p.drawText(lx + 20, legend_y, col_w - 22, 12, Qt::AlignLeft | Qt::AlignVCenter, txt);
        lx += col_w;
    }
    QStringList tips{title_, range_label_};
    for (const auto& e : legend) tips << e.text;
    setToolTip(tips.join(QStringLiteral("\n")));

    // Y axis nice ticks (5 intervals).
    double max_val = 10.0;
    for (const auto& s : series_) {
        for (const auto& pt : s.points) {
            max_val = qMax(max_val, show_p95_ ? pt.p95_ms : pt.p50_ms);
        }
    }
    max_val = nice_max(max_val * 1.15);
    const int steps = 4;
    for (int i = 0; i <= steps; ++i) {
        const double val = max_val * static_cast<double>(i) / static_cast<double>(steps);
        const int y = plot.bottom() - plot.height() * i / steps;
        p.setPen(QPen(i == 0 ? t.axis : t.grid, 1));
        p.drawLine(plot.left(), y, plot.right(), y);
        p.setPen(t.muted);
        p.drawText(QRect(0, y - 8, left - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(val, 'f', val >= 100 ? 0 : 1));
    }
    p.setPen(t.axis);
    p.drawLine(plot.left(), plot.top(), plot.left(), plot.bottom());

    // X axis: fit the actual data span so short diagnostic runs remain readable.
    double min_t = 1e18;
    double max_t = -1e18;
    for (const auto& s : series_) {
        for (const auto& pt : s.points) {
            min_t = qMin(min_t, pt.t_sec);
            max_t = qMax(max_t, pt.t_sec);
        }
    }
    if (max_t < min_t) { min_t = 0.0; max_t = 1.0; }
    if (max_t - min_t < 1.0) { const double mid = (min_t + max_t) / 2.0; min_t = mid - 0.5; max_t = mid + 0.5; }
    const auto map_x = [&](double t) {
        return plot.left() + plot.width() * ((t - min_t) / (max_t - min_t));
    };

    const int x_count = qMax(1, x_labels_.size() - 1);
    for (int i = 0; i <= x_count; ++i) {
        const int x = plot.left() + plot.width() * i / x_count;
        if (i > 0 && i < x_count) {
            p.setPen(QPen(t.grid, 1, Qt::DotLine));
            p.drawLine(x, plot.top(), x, plot.bottom());
        }
        p.setPen(t.muted);
        const QString lbl = (i < x_labels_.size()) ? x_labels_[i] : QString();
        const int label_w = 68;
        const int tx = qBound(2, x - label_w / 2, qMax(2, width() - label_w - 2));
        p.drawText(QRect(tx, plot.bottom() + 3, label_w, 16), Qt::AlignHCenter | Qt::AlignTop,
                   fm.elidedText(lbl, Qt::ElideRight, label_w));
    }

    if (state_ != State::Normal) {
        p.setPen(state_ == State::Error ? t.err : t.muted);
        QFont msg_font = font();
        msg_font.setPointSize(compact_ ? 8 : 9);
        p.setFont(msg_font);
        p.drawText(plot.adjusted(8, 8, -8, -8), Qt::AlignCenter,
                   message_.isEmpty() ? QStringLiteral("暂无样本") : message_);
        return;
    }
    if (series_.empty()) {
        p.setPen(t.muted);
        p.drawText(plot.adjusted(8, 8, -8, -8), Qt::AlignCenter,
                   QStringLiteral("暂无可用分组曲线（需同一目标 × 路径至少 3 条成功样本）"));
        return;
    }

    for (const auto& s : series_) {
        if (s.points.empty()) continue;
        const QColor col = path_color(t, s.path);
        p.setPen(QPen(col, 2.0, path_style(s.path)));
        p.setRenderHint(QPainter::Antialiasing, true);
        for (std::size_t i = 1; i < s.points.size(); ++i) {
            const auto& a = s.points[i - 1];
            const auto& b = s.points[i];
            const double x1 = map_x(a.t_sec);
            const double x2 = map_x(b.t_sec);
            const double y1 = plot.bottom() - plot.height() * ((show_p95_ ? a.p95_ms : a.p50_ms) / max_val);
            const double y2 = plot.bottom() - plot.height() * ((show_p95_ ? b.p95_ms : b.p50_ms) / max_val);
            p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
        }
        const auto& last = s.points.back();
        const double lx2 = map_x(last.t_sec);
        const double ly2 = plot.bottom() - plot.height() * ((show_p95_ ? last.p95_ms : last.p50_ms) / max_val);
        p.setBrush(col);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(lx2, ly2), 3.2, 3.2);
        p.setBrush(Qt::NoBrush);
    }
}

} // namespace netscope::gui
