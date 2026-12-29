#include "Motion.hpp"
#include <QApplication>
#include <QKeyEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <numbers>

namespace netscope::gui {
namespace {

constexpr double max_fold_lip = .18;

double smooth(double t) {
    t = qBound(0.0, t, 1.0);
    return t * t * (3 - 2 * t);
}

void drop(QPainterPath& shape, double distance, double radius, double center_radius) {
    const double d = std::abs(distance);
    shape.addEllipse(QPointF(distance, 0), radius, radius);
    if (d <= center_radius || d >= center_radius + radius + 24.0) return;
    const double s = distance > 0 ? 1 : -1;
    const double neck = smooth((center_radius + radius + 24 - d) / 24.0);
    const double a = s * center_radius * .58;
    const double b = distance - s * radius * .32;
    const double m = (a + b) * .5;
    const double base = center_radius * .80, end = radius * .94;
    const double waist = radius * neck * .77;
    QPainterPath bridge;
    bridge.moveTo(a, -base);
    bridge.cubicTo(m, -waist, m, -waist, b, -end);
    bridge.lineTo(b, end);
    bridge.cubicTo(m, waist, m, waist, a, base);
    bridge.closeSubpath();
    shape = shape.united(bridge);
}

} // namespace

TransitionLayer::TransitionLayer(QWidget* parent) : QWidget(parent) {
    setObjectName("transition");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    hide();
    clock_.setStartValue(0.0);
    clock_.setEndValue(1.0);
    connect(&clock_, &QVariantAnimation::valueChanged, this, &TransitionLayer::request_frame);
    connect(&clock_, &QVariantAnimation::finished, this, &TransitionLayer::finish);
}

void TransitionLayer::play(Effect effect, QWidget* area, bool forward) {
    finish();
    if (!area->isVisible() || !motion_enabled(this) || area->size().isEmpty()) return;
    effect_ = effect;
    forward_ = forward;
    if (effect == Effect::Fold) {
        fold_position_ = 0;
        fold_elapsed_.start();
    }
    setGeometry(QRect(area->mapTo(parentWidget(), QPoint()), area->size()));
    if (effect == Effect::Dissolve) {
        collect_particles(area);
        if (particles_.empty()) return;
    }
    if (effect == Effect::Mirror || effect == Effect::Fold) {
        previous_ = area->grab();
        if (previous_.isNull()) return;
    }
    switch (effect) {
    case Effect::Intro: clock_.setDuration(790); break;
    case Effect::Fold: clock_.setDuration(270); break;
    case Effect::Mirror: clock_.setDuration(390); break;
    case Effect::Dissolve: clock_.setDuration(465); break;
    }
    qApp->installEventFilter(this);
    raise();
    show();
    clock_.start();
}

void TransitionLayer::finish() {
    clock_.stop();
    qApp->removeEventFilter(this);
    hide();
    previous_ = {};
    particles_.clear();
}

bool TransitionLayer::eventFilter(QObject* watched, QEvent* event) {
    const auto type = event->type();
    if (watched == parentWidget() && (type == QEvent::Resize || type == QEvent::Hide)) {
        finish();
    } else if (type == QEvent::MouseButtonPress || type == QEvent::KeyPress || type == QEvent::Wheel) {
        auto* target = qobject_cast<QWidget*>(watched);
        if (target && target->window() == window()) {
            const bool skip = effect_ == Effect::Intro &&
                (type == QEvent::MouseButtonPress ||
                 (type == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape));
            finish();
            return skip;
        }
    }
    return false;
}

double TransitionLayer::fold_progress() const {
    // Cubic easing with a gentle initial velocity to clear the page gutter, ending at rest.
    const double u = qMin(1.0, fold_elapsed_.nsecsElapsed() / (clock_.duration() * 1e6));
    return u * (0.5 + u * (2.0 - 1.5 * u));
}

void TransitionLayer::request_frame() {
    if (effect_ != Effect::Fold) {
        update();
        return;
    }
    // Repaint the sweep from the previous edge through the new hinge, including the rim.
    // This also lets Qt skip drawing the live page underneath the stationary flat panel.
    const double from = width() * fold_position_;
    fold_position_ = fold_progress();
    if (fold_position_ >= 1.0) {
        // The animation driver can start late. Reveal and repaint the full page now.
        finish();
        return;
    }
    if (fold_position_ >= .95) {
        // Resolve clipped chart antialiasing while the last sliver is still moving.
        // Hiding the layer should not cause a separate color correction.
        update();
        return;
    }
    const double to = width() * (fold_position_ + max_fold_lip);
    const double left = forward_ ? width() - to : from;
    update(QRectF(left - 3, 0, to - from + 6, height()).toAlignedRect());
}

void TransitionLayer::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double t = clock_.currentValue().toDouble();
    switch (effect_) {
    case Effect::Intro: intro(p, t); break;
    case Effect::Fold:
        // The stack can repaint twice before Qt delivers the first animation tick.
        // Keep partial repaints at the position used to compute their dirty region.
        if (event->rect() == rect() && event->region().rectCount() == 1)
            fold_position_ = fold_progress();
        fold(p, fold_position_);
        break;
    case Effect::Mirror: mirror(p, smooth(t)); break;
    case Effect::Dissolve: dissolve(p, t); break;
    }
}

void TransitionLayer::intro(QPainter& p, double t) const {
    const auto& theme = current_theme();
    const double join = smooth(t / .54);
    const double reveal = smooth((t - .43) / .21);
    const double leave = smooth((t - .67) / .33);
    p.setOpacity(1 - leave);
    p.fillRect(rect(), theme.bg);
    p.translate(width() * .5, height() * .5 - 24 - 14 * leave);
    const double scale = 1 + .055 * std::sin(join * std::numbers::pi) - leave * .12;
    p.scale(scale, scale);
    p.setPen(Qt::NoPen);
    QRadialGradient aura(0, 0, 190);
    aura.setColorAt(0, translucent(theme.accent, 35));
    aura.setColorAt(1, translucent(theme.accent, 0));
    p.setBrush(aura);
    p.drawEllipse(QPointF(), 190, 190);
    if (reveal < 1) {
        const double radius = 14.0 + 18.0 * join;
        QPainterPath fluid;
        fluid.setFillRule(Qt::WindingFill);
        fluid.addEllipse(QPointF(), radius, radius);
        drop(fluid, -85 * (1 - join), 10 + 5 * join, radius);
        drop(fluid, 85 * (1 - join), 10 + 5 * join, radius);
        QLinearGradient water(-68, 0, 68, 0);
        water.setColorAt(0, QColor("#55DBD6"));
        water.setColorAt(.55, theme.action);
        water.setColorAt(1, QColor("#639CFF"));
        p.setOpacity(1 - reveal);
        p.fillPath(fluid, water);
    }
    if (reveal > 0) {
        p.setOpacity(reveal * (1 - leave));
        draw_symbol(p, QRectF(-34, -34, 68, 68), Glyph::Brand, theme.accent);
    }
    p.setOpacity(smooth(t * 5) * (1 - leave));
    QFont brand("Segoe UI");
    brand.setPixelSize(26);
    brand.setWeight(QFont::Bold);
    p.setFont(brand);
    p.setPen(theme.text);
    p.drawText(QRectF(-150, 44, 300, 42), Qt::AlignCenter, QStringLiteral("NetScope"));
}

// Preserve the flat portion at native resolution. Only the narrow hinged panel
// requires a perspective transform, keeping large high-DPI windows inexpensive.
void TransitionLayer::fold(QPainter& p, double t) const {
    const double w = width(), h = height();
    const double arc = std::sin(t * std::numbers::pi);
    const double lip = qMin(w * (1 - t), w * max_fold_lip * arc);
    const double flat = w * (1 - t) - lip;
    const double cut = h * .062 * arc;
    p.save();
    p.setClipRect(QRectF(forward_ ? 0 : w - flat, 0, flat, h));
    p.drawPixmap(0, 0, previous_);
    p.restore();
    if (lip < 1) return;
    const auto x = [this, w](double a) { return forward_ ? a : w - a; };
    const double hinge = x(flat);
    const double edge = x(flat + lip);
    const double source_edge = x(qMin(w, flat + lip * 1.6));
    const QPolygonF from{{hinge, 0}, {source_edge, 0}, {source_edge, h}, {hinge, h}};
    const QPolygonF to{{hinge, 0}, {edge, cut}, {edge, h - cut}, {hinge, h}};
    QTransform map;
    if (!QTransform::quadToQuad(from, to, map)) return;
    QPainterPath panel;
    panel.addPolygon(to);
    p.save();
    p.setClipPath(panel);
    p.setTransform(map);
    p.drawPixmap(0, 0, previous_);
    p.restore();
    QLinearGradient shade(hinge, 0, edge, 0);
    shade.setColorAt(0, QColor(11, 29, 66, 27));
    shade.setColorAt(.15, QColor(255, 255, 255, 34));
    shade.setColorAt(1, QColor(11, 29, 66, 65));
    p.fillPath(panel, shade);
    p.fillRect(QRectF(qMin(edge, edge + (forward_ ? 1.5 : -1.5)), cut, 1.5, h - cut * 2),
               QColor(255, 255, 255, 145));
}

void TransitionLayer::mirror(QPainter& p, double t) const {
    const double w = width(), h = height();
    const double edge = (forward_ ? t : 1 - t) * w;
    const double band = qMin(100.0, w * .085) * std::sin(t * std::numbers::pi);
    p.save();
    p.setClipRect(QRectF(forward_ ? edge : 0, 0, forward_ ? w - edge : edge, h));
    p.drawPixmap(0, 0, previous_);
    p.restore();
    if (band < .2) return;
    const QRectF rim(forward_ ? edge - band : edge, 0, band, h);
    p.save();
    p.setClipRect(rim);
    p.setOpacity(.42);
    p.translate(2.0 * edge, 0);
    p.scale(-1, 1);
    p.drawPixmap(0, 0, previous_);
    p.restore();
    QLinearGradient glass(edge, 0, forward_ ? rim.left() : rim.right(), 0);
    glass.setColorAt(0, QColor(255, 255, 255, 214));
    glass.setColorAt(.035, QColor(142, 215, 255, 133));
    glass.setColorAt(.34, QColor(126, 160, 255, 56));
    glass.setColorAt(1, QColor(160, 210, 255, 0));
    p.fillRect(rim, glass);
}

// Seed from visible ink rather than random screen positions. Keep only sparse
// points and theme colors, never a retained image of cleared table contents.
void TransitionLayer::collect_particles(QWidget* area) {
    const auto& theme = current_theme();
    const auto image = area->grab().toImage().scaled(qMax(1, width() / 3), qMax(1, height() / 3),
                                                    Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto value = image.pixelColor(x, y);
            if (std::abs(value.lightness() - theme.surface.lightness()) < 21) continue;
            const auto seed = (static_cast<unsigned>(x) * 73856093u) ^ (static_cast<unsigned>(y) * 19349663u);
            if (seed % 3 != 0) continue;
            const double drift = (seed & 255u) / 255.0;
            particles_.push_back({QPointF(x * 3.0, y * 3.0), drift > .72 ? theme.pathSocks : theme.accent, drift});
        }
    }
}

void TransitionLayer::dissolve(QPainter& p, double t) const {
    p.setPen(Qt::NoPen);
    for (const auto& speck : particles_) {
        const double v = speck.drift;
        const double age = qBound(0., (t - speck.pos.x() * .11 / width()) / .89, 1.);
        const double radius = (1.1 + v * 1.5) * (1 - age * age);
        p.setOpacity(.84 * (1 - age));
        p.setBrush(speck.color);
        const QPointF flight((v - .32) * 77.0 * age, -(20 + v * 90) * age * age);
        p.drawEllipse(speck.pos + flight, radius, radius);
    }
}

RevealPanel::RevealPanel(QWidget* parent) : QWidget(parent) {
    hide();
    slide_.setDuration(190);
    slide_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&slide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        setMaximumHeight(value.toInt());
    });
    connect(&slide_, &QVariantAnimation::finished, this, [this] {
        setVisible(open_);
        setMaximumHeight(QWIDGETSIZE_MAX);
    });
}

void RevealPanel::reveal(bool open) {
    if (open == open_) return;
    open_ = open;
    slide_.stop();
    if (!parentWidget()->isVisible() || !motion_enabled(this)) {
        setMaximumHeight(QWIDGETSIZE_MAX);
        setVisible(open);
        return;
    }
    const int from = isHidden() ? 0 : height();
    setMaximumHeight(from);
    if (open) show();
    slide_.setStartValue(from);
    slide_.setEndValue(open ? sizeHint().height() : 0);
    slide_.start();
}

ActivityIsland::ActivityIsland(QWidget* parent) : QWidget(parent) {
    setObjectName("activityIsland");
    setFixedHeight(44);
    setMinimumWidth(172);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(QStringLiteral("诊断状态"));
    size_.setDuration(330);
    size_.setEasingCurve(QEasingCurve::OutBack);
    connect(&size_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        span_ = v.toReal();
        update();
    });
    glow_.setStartValue(0.0);
    glow_.setEndValue(1.0);
    glow_.setDuration(1550);
    glow_.setLoopCount(-1);
    connect(&glow_, &QVariantAnimation::valueChanged, this, [this] { update(); });
    dismiss_.setSingleShot(true);
    connect(&dismiss_, &QTimer::timeout, this, [this] {
        notice_.clear();
        morph();
    });
}

void ActivityIsland::set_status(const QString& text, Ink tone, bool busy) {
    dismiss_.stop();
    notice_.clear();
    status_ = text;
    tone_ = tone;
    busy_ = busy;
    morph();
    sync_motion();
}

void ActivityIsland::set_progress(int done, int total) {
    done_ = done;
    total_ = total;
    if (busy_) morph();
}

void ActivityIsland::notify(const QString& text, Ink tone) {
    notice_ = text;
    notice_tone_ = tone;
    dismiss_.start(2000);
    morph();
}

QString ActivityIsland::caption() const {
    if (!notice_.isEmpty()) return notice_;
    if (!busy_) return status_;
    return QStringLiteral("%1   %2 / %3").arg(status_).arg(done_).arg(total_);
}

void ActivityIsland::morph() {
    const QString msg = caption();
    setAccessibleDescription(msg);
    setToolTip(msg);
    const double end = qMax(busy_ ? 171 : 106, fontMetrics().horizontalAdvance(msg) + 60);
    size_.stop();
    if (isVisible() && motion_enabled(this) && std::abs(end - span_) > .5) {
        size_.setStartValue(span_);
        size_.setEndValue(end);
        size_.start();
    } else {
        span_ = end;
        update();
    }
}

void ActivityIsland::sync_motion() {
    const bool animate = isVisible() && motion_enabled(this);
    if (!animate) morph();
    if (busy_ && animate) {
        if (glow_.state() != QAbstractAnimation::Running) glow_.start();
    } else {
        glow_.stop();
    }
    update();
}

void ActivityIsland::showEvent(QShowEvent* event) { QWidget::showEvent(event); sync_motion(); }
void ActivityIsland::hideEvent(QHideEvent* event) {
    size_.stop();
    glow_.stop();
    QWidget::hideEvent(event);
}

void ActivityIsland::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool progress = busy_ && notice_.isEmpty();
    const Ink state = notice_.isEmpty() ? tone_ : notice_tone_;
    const double w = qMin(span_, width() - 4.0);
    const double h = 32 + qBound(0.0, (span_ - 106) / 65.0, 1.0) * 6;
    const QRectF body((width() - w) * .5, (height() - h) * .5, w, h);
    const double turn = motion_enabled(this) ? glow_.currentValue().toDouble() : 0.0;
    QPen rim(QColor("#344663"), 1);
    if (busy_) {
        QConicalGradient shine(body.center(), turn * -360);
        shine.setColorAt(0, QColor("#87FFE4"));
        shine.setColorAt(.15, QColor("#3171F5"));
        shine.setColorAt(.37, QColor("#233A60"));
        shine.setColorAt(.79, QColor("#2872EF"));
        shine.setColorAt(1, QColor("#87FFE4"));
        rim = QPen(shine, 2);
    }
    p.setBrush(QColor("#14233D"));
    p.setPen(rim);
    p.drawRoundedRect(body, h * .5, h * .5);
    const QColor accent = state == Ink::Danger ? QColor("#FF97A5") : state == Ink::Warning
        ? QColor("#FFCC82") : state == Ink::Accent ? QColor("#95C8FF") : QColor("#5EF1C8");
    const double y = body.center().y() - (progress ? 2 : 0);
    const double x = body.left() + 20;
    if (progress) {
        p.setPen(QPen(accent, 2, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 5; ++i) {
            const double a = 1.5 + 4.8 * std::abs(std::sin(turn * 4 * std::numbers::pi + i * .86));
            const double px = x + 3.4 * (i - 2);
            p.drawLine(QPointF(px, y - a), QPointF(px, y + a));
        }
        if (total_ > 0) {
            const double start = body.left() + 34;
            const double end = body.right() - 21;
            const double py = body.bottom() - 6.5;
            p.setPen(QPen(QColor("#3D5375"), 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(start, py), QPointF(end, py));
            p.setPen(QPen(accent, 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(start, py), QPointF(start + (end - start) * done_ / total_, py));
        }
    } else if (state == Ink::Accent) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(94, 241, 200, 41));
        p.drawEllipse(QPointF(x, y), 7, 7);
        p.setBrush(QColor("#65ECCB"));
        p.drawEllipse(QPointF(x, y), 3.6, 3.6);
    } else {
        draw_symbol(p, QRectF(x - 8, y - 8, 16, 16), state == Ink::Success ? Glyph::Check : Glyph::Alert, accent);
    }
    p.setPen(Qt::white);
    QFont f = font();
    f.setPixelSize(12);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    const QRectF slot(body.left() + 33, y - 11, w - 45, 22);
    p.drawText(slot, Qt::AlignLeft | Qt::AlignVCenter,
               p.fontMetrics().elidedText(caption(), Qt::ElideRight, qRound(slot.width())));
}

} // namespace netscope::gui
