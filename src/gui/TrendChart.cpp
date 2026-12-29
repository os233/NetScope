#include "TrendChart.hpp"
#include "Visuals.hpp"
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace netscope::gui {
namespace {

double tick_ceiling(double value) {
    const double power = std::pow(10., std::floor(std::log10(qMax(value, .1))));
    const double fraction = value / power;
    for (double step : {1., 1.5, 2., 2.5, 3., 4., 5., 6., 8., 10.})
        if (step >= fraction) return step * power;
    return power * 10;
}

QString path_label(core::ProbePathKind path) {
    switch (path) {
    case core::ProbePathKind::Direct: return QStringLiteral("直连");
    case core::ProbePathKind::HttpProxy: return QStringLiteral("HTTP 代理");
    case core::ProbePathKind::Socks5Proxy: return QStringLiteral("SOCKS5 代理");
    }
    return {};
}

QString series_name(const ChartSeries& series) {
    return series.label.empty() ? path_label(series.path) : QString::fromStdString(series.label);
}

struct Trace {
    QColor color;
    QString name;
    Qt::PenStyle style;
};

QColor series_color(const ThemeTokens& t, core::ProbePathKind path, int duplicate) {
    QColor color = path == core::ProbePathKind::Direct ? t.accent :
                   path == core::ProbePathKind::HttpProxy ? t.pathHttp : t.pathSocks;
    if (duplicate > 0) {
        const int hue = (color.hsvHue() + 322 * duplicate) % 360;
        color.setHsv(hue, color.hsvSaturation(), color.value());
    }
    return color;
}

void draw_empty(QPainter& p, const QRectF& bounds, const ThemeTokens& t, TrendChart::State state,
                const QString& message, bool compact) {
    const QPointF c = bounds.center();
    const QColor accent = state == TrendChart::State::Error ? t.err : t.accent;
    const bool waiting = state == TrendChart::State::Loading;
    const int size = compact ? 34 : 42;
    const double top = c.y() - size * .5 - 14;
    // Decorative pulse is contained in a badge so it cannot be mistaken for samples.
    p.setPen(Qt::NoPen);
    p.setBrush(t.surface);
    p.drawRoundedRect(QRectF(c.x() - 183, top - 6, 366, size + 43), 16, 16);
    p.setBrush(translucent(accent, 23));
    p.drawRoundedRect(QRectF(c.x() - size / 2, top, size, size), size * .34, size * .34);
    draw_symbol(p, QRectF(c.x() - 11, top + size / 2 - 11, 22, 22),
                waiting ? Glyph::Timer : state == TrendChart::State::Error ? Glyph::Alert : Glyph::Activity, accent);
    QFont f = p.font();
    f.setPixelSize(compact ? 12 : 13);
    p.setFont(f);
    p.setPen(t.text2);
    p.drawText(QRectF(bounds.left(), top + size + 7, bounds.width(), 23), Qt::AlignCenter, message);
}

} // namespace

TrendChart::TrendChart(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(174);
    reveal_.setDuration(245);
    reveal_.setEasingCurve(QEasingCurve::OutCubic);
    reveal_.setStartValue(0.);
    reveal_.setEndValue(1.);
    connect(&reveal_, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void TrendChart::set_theme(bool dark) {
    dark_ = dark;
    update();
}

void TrendChart::set_chart(const QString& title,
                           const QString& range_label,
                           const QStringList& x_labels,
                           std::vector<ChartSeries> series,
                           bool show_p95,
                           State state,
                           const QString& message) {
    if (series.empty()) reveal_.stop();
    else if ((series_.empty() || show_p95 != show_p95_) && isVisible() && motion_enabled(this)) {
        reveal_.stop();
        reveal_.start();
    }
    range_label_ = range_label;
    x_labels_ = x_labels;
    series_ = std::move(series);
    show_p95_ = show_p95;
    state_ = state;
    message_ = message;
    QStringList summary{title, range_label_};
    for (const auto& series_item : series_) summary << series_name(series_item);
    if (!message_.isEmpty()) summary << message_;
    setAccessibleDescription(summary.join(QStringLiteral("，")));
    setToolTip(series_.size() > 3 ? summary.join('\n').toHtmlEscaped() : QString());
    update();
}

void TrendChart::mouseMoveEvent(QMouseEvent* event) {
    cursor_ = event->position();
    update();
}

void TrendChart::leaveEvent(QEvent* event) {
    cursor_.reset();
    update();
    QWidget::leaveEvent(event);
}

void TrendChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const auto& t = tokens(dark_);
    p.fillRect(rect(), t.surface);
    QFont small = font();
    small.setPixelSize(11);
    p.setFont(small);
    const QFontMetrics fm(small);
    std::vector<Trace> traces;
    std::array<int, 3> occurrences{};
    const auto add_trace = [&](core::ProbePathKind kind, const QString& name) {
        const int repeats = occurrences[static_cast<std::size_t>(kind)]++;
        const auto style = kind == core::ProbePathKind::Socks5Proxy ? Qt::DashLine : Qt::SolidLine;
        traces.push_back({series_color(t, kind, repeats), name, style});
    };
    if (series_.empty()) {
        for (auto kind : {core::ProbePathKind::Direct, core::ProbePathKind::HttpProxy, core::ProbePathKind::Socks5Proxy})
            add_trace(kind, path_label(kind));
    } else {
        for (const auto& series : series_) add_trace(series.path, series_name(series));
    }
    const int right_info = qMin(fm.horizontalAdvance(range_label_), width() / 2 - 28);
    p.setPen(t.muted);
    p.drawText(QRect(width() - right_info - 5, 0, right_info + 4, 23), Qt::AlignVCenter | Qt::AlignRight,
               fm.elidedText(range_label_, Qt::ElideLeft, right_info));
    const int legend_limit = width() - right_info - 34;
    int x = 5;
    for (std::size_t i = 0; i < traces.size(); ++i) {
        const auto& tr = traces[i];
        const int available = legend_limit - x;
        if (available < 78) {
            p.setPen(t.muted);
            p.drawText(QRect(x - 6, 0, 39, 23), Qt::AlignVCenter, QStringLiteral("+%1").arg(traces.size() - i));
            break;
        }
        p.setPen(QPen(tr.color, 2.3, tr.style, Qt::RoundCap));
        p.drawLine(x, 11, x + 18, 11);
        const QString name = fm.elidedText(tr.name, Qt::ElideMiddle, qMin(available - 31, 154));
        const int len = fm.horizontalAdvance(name);
        p.setPen(t.text2);
        p.drawText(QRect(x + 25, 0, len + 3, 23), Qt::AlignVCenter, name);
        x += 25 + len + 23;
    }

    double max_value = 0;
    double first = std::numeric_limits<double>::max();
    double last = std::numeric_limits<double>::lowest();
    const auto value = [this](const ChartPoint& pt) { return show_p95_ ? pt.p95_ms : pt.p50_ms; };
    for (const auto& series : series_) {
        for (const auto& pt : series.points) {
            max_value = std::max(max_value, value(pt));
            first = std::min(first, pt.t_sec);
            last = std::max(last, pt.t_sec);
        }
    }
    max_value = series_.empty() ? 20. : tick_ceiling(max_value * 1.08);
    if (first > last) { first = 0; last = 1; }
    if (last - first < 1.0) {
        const double middle = (first + last) * .5;
        first = middle - .5;
        last = middle + .5;
    }
    const auto axis_number = [](double number) {
        const int decimals = number < 1 ? 3 : 1;
        auto number_text = QString::number(number, 'f', decimals);
        while (number_text.endsWith('0')) number_text.chop(1);
        if (number_text.endsWith('.')) number_text.chop(1);
        return number_text;
    };
    const int left = qMax(48, fm.horizontalAdvance(axis_number(max_value) + " ms") + 11);
    const int top = compact_ ? 32 : 37;
    const QRectF plot(left, top, qMax(10, width() - left - 14), qMax(10, height() - top - 26));
    const int steps = plot.height() < 120 ? 3 : 4;
    for (int i = 0; i <= steps; ++i) {
        const int y = qRound(plot.bottom() - plot.height() * i / steps);
        p.setPen(QPen(t.grid, 1, i ? Qt::DashLine : Qt::SolidLine));
        p.drawLine(left, y, qRound(plot.right()), y);
        p.setPen(t.muted);
        QString tick = axis_number(max_value * i / steps);
        if (i == steps) tick += " ms";
        p.drawText(QRect(0, y - 10, left - 10, 20), Qt::AlignRight | Qt::AlignVCenter, tick);
    }
    const int intervals = qMax(1, static_cast<int>(x_labels_.size()) - 1);
    for (int i = 0; i < x_labels_.size(); ++i) {
        const int center = qRound(plot.left() + plot.width() * i / intervals);
        const int text_width = fm.horizontalAdvance(x_labels_[i]) + 5;
        const int start = qBound(0, center - text_width / 2, qMax(0, width() - text_width));
        p.drawText(QRect(start, qRound(plot.bottom()) + 6, text_width, 19), Qt::AlignCenter, x_labels_[i]);
    }

    p.setRenderHint(QPainter::Antialiasing);
    if (series_.empty() || state_ == State::Error) {
        draw_empty(p, plot, t, state_, message_.isEmpty() ? QStringLiteral("暂无可用样本") : message_, compact_);
        return;
    }
    const auto point = [&](const ChartPoint& pt) {
        return QPointF(plot.left() + plot.width() * (pt.t_sec - first) / (last - first),
                       plot.bottom() - plot.height() * value(pt) / max_value);
    };
    const bool hovering = cursor_ && plot.contains(*cursor_);
    const ChartPoint* nearest = nullptr;
    std::size_t selected = 0;
    double distance = std::numeric_limits<double>::max();
    p.save();
    if (reveal_.state() == QAbstractAnimation::Running && motion_enabled(this)) {
        p.setClipRect(QRectF(0, 0, width() * reveal_.currentValue().toReal(), height()));
    }
    for (std::size_t i = 0; i < series_.size(); ++i) {
        const auto& series = series_[i];
        if (series.points.empty()) continue;
        const auto& tr = traces[i];
        QPainterPath line;
        line.moveTo(point(series.points.front()));
        for (const auto& pt : series.points) {
            const auto pos = point(pt);
            line.lineTo(pos);
            if (hovering) {
                const double score = QLineF(*cursor_, pos).length();
                if (score < distance) {
                    selected = i;
                    nearest = &pt;
                    distance = score;
                }
            }
        }
        if (series.points.size() > 1) {
            QPainterPath area = line;
            area.lineTo(point(series.points.back()).x(), plot.bottom());
            area.lineTo(point(series.points.front()).x(), plot.bottom());
            area.closeSubpath();
            QLinearGradient fill(plot.topLeft(), plot.bottomLeft());
            fill.setColorAt(0, translucent(tr.color, series_.size() == 1 ? 62 : 27));
            fill.setColorAt(1, translucent(tr.color, 0));
            p.fillPath(area, fill);
            p.setPen(QPen(tr.color, 2.35, tr.style, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(line);
        }
        const QPointF end = point(series.points.back());
        p.setPen(Qt::NoPen);
        p.setBrush(translucent(tr.color, 35));
        p.drawEllipse(end, 7., 7.);
        p.setBrush(tr.color);
        p.setPen(QPen(t.surface, 1.5));
        p.drawEllipse(end, 4.1, 4.1);
    }
    p.restore();
    if (!nearest) return;
    const auto& trace = traces[selected];
    const QPointF at = point(*nearest);
    p.setPen(QPen(t.axis, 1, Qt::DashLine));
    p.drawLine(QPointF(at.x(), plot.top()), QPointF(at.x(), plot.bottom()));
    p.setBrush(t.surface);
    p.setPen(QPen(trace.color, 2.6));
    p.drawEllipse(at, 4.5, 4.5);
    const double box_width = 192;
    const double box_left = at.x() + 16 + box_width < plot.right() ? at.x() + 16 : at.x() - box_width - 16;
    const double box_top = qBound(plot.top(), at.y() - 29, qMax(plot.top(), plot.bottom() - 58));
    const QRectF card(box_left, box_top, box_width, 58);
    p.setBrush(t.surface);
    p.setPen(QPen(t.border, 1));
    p.drawRoundedRect(card, 10, 10);
    p.setPen(trace.color);
    p.drawText(card.adjusted(11, 6, -11, -30), Qt::AlignVCenter, fm.elidedText(trace.name, Qt::ElideMiddle, 168));
    p.setPen(t.text);
    const QString ms = value(*nearest) < .1 ? QStringLiteral("<0.1") : QString::number(value(*nearest), 'f', 1);
    p.drawText(card.adjusted(11, 28, -11, -6), Qt::AlignVCenter,
               QStringLiteral("%1   %2 ms   ·   %3 个样本")
                   .arg(show_p95_ ? "p95" : "p50", ms).arg(nearest->successes));
}

} // namespace netscope::gui
