#pragma once
#include "SessionModel.hpp"
#include "Theme.hpp"
#include <QWidget>
#include <QString>
#include <QStringList>
#include <QVariantAnimation>
#include <optional>
#include <vector>

namespace netscope::gui {

// Native Qt6 Widgets trend chart: axes with units, time window, legend, grouped
// target x path series, and explicit empty/loading/error states.
class TrendChart : public QWidget {
    Q_OBJECT
public:
    enum class State { Normal, Empty, Loading, Error };

    explicit TrendChart(QWidget* parent = nullptr);
    void set_chart(const QString& title,
                   const QString& range_label,
                   const QStringList& x_labels,
                   std::vector<ChartSeries> series,
                   bool show_p95 = false,
                   State state = State::Normal,
                   const QString& message = {});
    void set_theme(bool dark);
    void set_compact(bool compact) { compact_ = compact; update(); }

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QVariantAnimation reveal_;
    std::optional<QPointF> cursor_;
    QString range_label_;
    QStringList x_labels_;
    std::vector<ChartSeries> series_;
    QString message_;
    State state_ = State::Empty;
    bool show_p95_ = false;
    bool compact_ = false;
    bool dark_ = false;
};

} // namespace netscope::gui
