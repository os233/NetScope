#include "Visuals.hpp"
#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace netscope::gui {

const ThemeTokens& current_theme() {
    return tokens(QApplication::palette().color(QPalette::Window).lightness() < 128);
}

QColor ink_color(Ink ink) {
    const auto& t = current_theme();
    switch (ink) {
    case Ink::Accent: return t.accent;
    case Ink::Primary: return t.primaryFg;
    case Ink::Success: return t.ok;
    case Ink::Warning: return t.warn;
    case Ink::Danger: return t.err;
    case Ink::Subtle: return t.muted;
    default: return t.text2;
    }
}

QColor translucent(QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
}

bool system_motion_reduced() {
#ifdef Q_OS_WIN
    BOOL enabled = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled;
#else
    return false;
#endif
}

bool motion_enabled(const QWidget* widget) {
    return !widget->window()->property("reduceMotion").toBool();
}

void draw_symbol(QPainter& p, const QRectF& bounds, Glyph glyph, QColor color) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(bounds.topLeft());
    p.scale(bounds.width() / 24.0, bounds.height() / 24.0);
    p.setPen(QPen(color, 1.85, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto path = [&](std::initializer_list<QPointF> nodes) { p.drawPolyline(nodes.begin(), static_cast<int>(nodes.size())); };
    auto box = [&](double x, double y, double w, double h, double r) { p.drawRoundedRect(QRectF(x, y, w, h), r, r); };
    auto ring = [&](double x, double y, double r) { p.drawEllipse(QPointF(x, y), r, r); };
    auto dot = [&](double x, double y, double r = 1.1) {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        ring(x, y, r);
        p.restore();
    };
    switch (glyph) {
    case Glyph::Brand: {
        QLinearGradient wash(2, 1, 19, 24);
        wash.setColorAt(0, QColor("#5494FF"));
        wash.setColorAt(0.68, QColor("#2457EA"));
        wash.setColorAt(1, QColor("#183CC3"));
        p.setBrush(wash);
        p.setPen(Qt::NoPen);
        box(0, 0, 24, 24, 7);
        p.setPen(QPen(Qt::white, 2.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath mark;
        mark.moveTo(4.8, 16.7);
        mark.lineTo(8.2, 7.5);
        mark.cubicTo(8.8, 5.8, 9.7, 5.8, 10.5, 7.4);
        mark.lineTo(14.0, 16.2);
        mark.cubicTo(14.8, 18, 15.5, 18, 16.2, 16.3);
        mark.lineTo(18.1, 11.4);
        p.drawPath(mark);
        color = QColor("#79FFE4");
        dot(19.2, 7.0, 1.8);
        break;
    }
    case Glyph::Overview:
        box(3, 3, 7, 9, 1.6); box(14, 3, 7, 5, 1.6);
        box(3, 16, 7, 5, 1.6); box(14, 12, 7, 9, 1.6);
        break;
    case Glyph::Compare:
        path({{3, 7}, {21, 7}, {17, 3}}); path({{21, 17}, {3, 17}, {7, 21}});
        break;
    case Glyph::Snapshot:
        path({{2, 8}, {12, 3}, {22, 8}, {12, 13}, {2, 8}});
        path({{2, 12}, {12, 17}, {22, 12}}); path({{2, 16}, {12, 21}, {22, 16}});
        break;
    case Glyph::History:
        p.drawArc(QRectF(3, 3, 18, 18), 137 * 16, -317 * 16);
        path({{3, 3}, {3, 8}, {8, 8}}); path({{12, 7}, {12, 12}, {15, 14}});
        break;
    case Glyph::Settings: {
        QPainterPath gear;
        gear.arcMoveTo(QRectF(2, 2, 20, 20), -9);
        for (int i = 0; i < 8; ++i) {
            const double turn = i * 45.0;
            gear.arcTo(QRectF(2, 2, 20, 20), turn - 9, 18);
            gear.arcTo(QRectF(4, 4, 16, 16), turn + 14, 17);
        }
        gear.closeSubpath();
        p.drawPath(gear);
        ring(12, 12, 3);
        break;
    }
    case Glyph::Light:
        ring(12, 12, 4.2);
        p.translate(12, 12);
        for (int i = 0; i < 8; ++i) { p.drawLine(0, 8, 0, 10); p.rotate(45); }
        break;
    case Glyph::Dark: {
        QPainterPath moon;
        moon.moveTo(20.7, 14.2);
        moon.cubicTo(13.4, 16.2, 7.8, 10.1, 10.3, 3.2);
        moon.cubicTo(1.2, 5.2, 0.6, 17.7, 9.3, 20.5);
        moon.cubicTo(14.1, 22.0, 19.1, 19.3, 20.7, 14.2);
        p.drawPath(moon);
        break;
    }
    case Glyph::Play:
        p.setBrush(color); p.drawPolygon(QPolygonF{{7, 4.7}, {19, 12}, {7, 19.3}}); break;
    case Glyph::Stop: p.setBrush(color); box(5, 5, 14, 14, 2.5); break;
    case Glyph::Export:
        path({{4, 15}, {4, 20}, {20, 20}, {20, 15}}); p.drawLine(12, 3, 12, 15);
        path({{7, 10}, {12, 15}, {17, 10}}); break;
    case Glyph::Copy:
        box(8, 8, 13, 13, 2.5); path({{15, 5}, {15, 3}, {3, 3}, {3, 15}, {5, 15}}); break;
    case Glyph::Trash:
        path({{5, 6}, {6, 21}, {18, 21}, {19, 6}}); path({{9, 5}, {9, 3}, {15, 3}, {15, 5}});
        p.drawLine(3, 6, 21, 6); p.drawLine(10, 10, 10, 17); p.drawLine(14, 10, 14, 17); break;
    case Glyph::Refresh:
        p.drawArc(QRectF(4, 4, 16, 16), 28 * 16, 148 * 16);
        p.drawArc(QRectF(4, 4, 16, 16), 208 * 16, 148 * 16);
        path({{20, 3}, {20, 9}, {14, 9}}); path({{4, 21}, {4, 15}, {10, 15}}); break;
    case Glyph::Shield: {
        QPainterPath s;
        s.moveTo(12, 2);
        s.lineTo(20, 5);
        s.cubicTo(20, 14, 20, 17, 12, 22);
        s.cubicTo(4, 17, 4, 14, 4, 5);
        s.closeSubpath();
        p.drawPath(s);
        path({{8.4, 11.8}, {10.9, 14.4}, {15.7, 9.2}});
        break;
    }
    case Glyph::Network:
        box(3, 4, 18, 13, 2); p.drawLine(12, 17, 12, 21); p.drawLine(7, 21, 17, 21);
        path({{6, 11}, {9, 11}, {11, 7}, {13, 14}, {15, 10}, {18, 10}}); break;
    case Glyph::Globe:
        ring(12, 12, 9.4); p.drawEllipse(QRectF(8, 2.6, 8, 18.8)); p.drawLine(3, 12, 21, 12); break;
    case Glyph::Route: {
        ring(5, 18, 2.6); ring(19, 6, 2.6);
        QPainterPath s;
        s.moveTo(8, 18); s.lineTo(16, 18); s.cubicTo(20, 18, 20, 12, 16, 12);
        s.lineTo(8, 12); s.cubicTo(4, 12, 4, 6, 8, 6); s.lineTo(16, 6);
        p.drawPath(s); break;
    }
    case Glyph::Server:
        box(3, 3, 18, 7, 2); box(3, 14, 18, 7, 2); dot(7, 6.5); dot(7, 17.5); break;
    case Glyph::Activity: path({{2, 12}, {7, 12}, {10, 4}, {14, 20}, {17, 12}, {22, 12}}); break;
    case Glyph::Check: path({{4.5, 12}, {10, 17.5}, {20, 6.5}}); break;
    case Glyph::Time: ring(12, 12, 9); path({{12, 6.5}, {12, 12}, {16, 14.5}}); break;
    case Glyph::Timer:
        ring(12, 13.5, 8); p.drawLine(10, 2, 14, 2); p.drawLine(12, 13, 16, 9); p.drawLine(18, 6, 20, 4); break;
    case Glyph::Loss:
        p.drawLine(4, 19, 4, 15); p.drawLine(9, 19, 9, 11); p.drawLine(14, 19, 14, 8);
        path({{18, 4}, {22, 8}}); path({{22, 4}, {18, 8}}); break;
    case Glyph::Jitter:
        p.drawLine(3, 10, 3, 14); p.drawLine(7, 6, 7, 18); p.drawLine(12, 2, 12, 22);
        p.drawLine(17, 8, 17, 16); p.drawLine(21, 10, 21, 14); break;
    case Glyph::Sliders:
        p.drawLine(3, 7, 6, 7); p.drawLine(12, 7, 21, 7); ring(9, 7, 2.5);
        p.drawLine(3, 17, 12, 17); p.drawLine(18, 17, 21, 17); ring(15, 17, 2.5); break;
    case Glyph::Forward: path({{9, 5}, {16, 12}, {9, 19}}); break;
    case Glyph::Down: path({{5, 9}, {12, 16}, {19, 9}}); break;
    case Glyph::Search: ring(10.4, 10.4, 7.3); p.drawLine(16, 16, 21, 21); break;
    case Glyph::Empty:
        path({{3, 13}, {6, 5}, {18, 5}, {21, 13}, {21, 19}, {3, 19}, {3, 13},
              {8, 13}, {10, 15}, {14, 15}, {16, 13}, {21, 13}}); break;
    case Glyph::Alert: ring(12, 12, 9.5); dot(12, 16.5); p.drawLine(12, 7, 12, 13); break;
    case Glyph::Folder:
        path({{3, 5}, {10, 5}, {13, 8}, {21, 8}, {21, 19}, {3, 19}, {3, 5}}); break;
    }
    p.restore();
}

namespace {

class SymbolEngine final : public QIconEngine {
public:
    SymbolEngine(Glyph glyph, Ink ink) : glyph_(glyph), ink_(ink) {}
    SymbolEngine* clone() const override { return new SymbolEngine(glyph_, ink_); }
    void paint(QPainter* p, const QRect& r, QIcon::Mode mode, QIcon::State state) override {
        auto color = ink_color(ink_);
        if (mode == QIcon::Disabled) color = translucent(current_theme().muted, 145);
        else if (ink_ == Ink::Neutral && state == QIcon::On) color = current_theme().accent;
        draw_symbol(*p, r, glyph_, color);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap img(size);
        img.fill(Qt::transparent);
        QPainter p(&img);
        paint(&p, img.rect(), mode, state);
        return img;
    }
private:
    Glyph glyph_;
    Ink ink_;
};

class SymbolBadge final : public QWidget {
public:
    SymbolBadge(QWidget* parent, Glyph glyph, int size, Ink ink)
        : QWidget(parent), glyph_(glyph), ink_(ink) {
        setFixedSize(size, size);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        auto color = ink_color(ink_);
        const int inset = glyph_ == Glyph::Brand || width() < 25 ? 0 : width() / 5;
        if (inset) {
            p.setPen(Qt::NoPen);
            p.setBrush(translucent(color, 23));
            p.drawRoundedRect(rect(), width() * 0.3, width() * 0.3);
        }
        draw_symbol(p, rect().adjusted(inset, inset, -inset, -inset), glyph_, color);
    }
private:
    Glyph glyph_;
    Ink ink_;
};

} // namespace

QIcon symbol(Glyph glyph, Ink ink) { return QIcon(new SymbolEngine(glyph, ink)); }

QWidget* badge(QWidget* parent, Glyph glyph, int size, Ink ink) {
    return new SymbolBadge(parent, glyph, size, ink);
}

ActionButton::ActionButton(const QString& text, QWidget* parent, const char* role)
    : QPushButton(text, parent) {
    setProperty("role", role);
    setCursor(Qt::PointingHandCursor);
    setIconSize(QSize(17, 17));
    setAutoDefault(false);
    spring_.setDuration(260);
    spring_.setKeyValueAt(0, 0.0);
    spring_.setKeyValueAt(0.18, 1.0);
    spring_.setKeyValueAt(0.50, -0.35);
    spring_.setKeyValueAt(0.76, 0.13);
    spring_.setKeyValueAt(1.0, 0.0);
    connect(this, &QAbstractButton::pressed, this, [this] {
        if (motion_enabled(this)) {
            spring_.stop();
            spring_.start();
        }
    });
    connect(&spring_, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void ActionButton::paintEvent(QPaintEvent*) {
    QStylePainter p(this);
    QStyleOptionButton opt;
    initStyleOption(&opt);
    if (motion_enabled(this) && spring_.state() == QAbstractAnimation::Running) {
        const double v = spring_.currentValue().toDouble();
        p.translate(width() * .5, height() * .5);
        p.scale(1.0 - .026 * v, 1.0 - .093 * v);
        p.translate(width() * -.5, height() * -.5);
    }
    if (property("role") != "nav") {
        p.drawControl(QStyle::CE_PushButton, opt);
        if (menu()) {
            const auto& t = current_theme();
            draw_symbol(p, QRect(width() - 22, (height() - 13) / 2, 13, 13), Glyph::Down,
                        isEnabled() ? t.text2 : t.muted);
        }
        return;
    }
    const auto& t = current_theme();
    p.setRenderHint(QPainter::Antialiasing);
    const bool keyboard = hasFocus() && opt.state.testFlag(QStyle::State_KeyboardFocusChange);
    p.setPen(keyboard ? QPen(t.accent, 1.5) : QPen(Qt::NoPen));
    p.setBrush(isChecked() ? t.accentSoft : underMouse() ? t.subtle : QColor(Qt::transparent));
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 10, 10);
    const bool narrow = width() < 110;
    const int x = narrow ? (width() - 21) / 2 : 15;
    const int y = narrow ? 8 : (height() - 21) / 2;
    icon().paint(&p, QRect(x, y, 21, 21), Qt::AlignCenter, QIcon::Normal, isChecked() ? QIcon::On : QIcon::Off);
    p.setPen(isChecked() ? t.accent : t.text2);
    auto f = font();
    f.setPixelSize(narrow ? 11 : 14);
    f.setWeight(isChecked() ? QFont::DemiBold : QFont::Normal);
    p.setFont(f);
    if (narrow) p.drawText(rect().adjusted(2, 29, -2, -3), Qt::AlignCenter, text());
    else p.drawText(rect().adjusted(50, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
}

Switch::Switch(const QString& text, QWidget* parent) : QCheckBox(text, parent) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    slide_.setDuration(165);
    slide_.setEasingCurve(QEasingCurve::OutCubic);
    connect(this, &QAbstractButton::toggled, this, [this](bool on) {
        const qreal from = slide_.state() == QAbstractAnimation::Running
            ? slide_.currentValue().toReal() : (on ? 0.0 : 1.0);
        slide_.stop();
        if (!isVisible() || !motion_enabled(this)) return;
        slide_.setStartValue(from);
        slide_.setEndValue(on ? 1.0 : 0.0);
        slide_.start();
    });
    connect(&slide_, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

QSize Switch::sizeHint() const {
    return QSize(42 + (text().isEmpty() ? 0 : 9 + fontMetrics().horizontalAdvance(text())), 30);
}

void Switch::paintEvent(QPaintEvent*) {
    const auto& t = current_theme();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(.56);
    const int y = (height() - 20) / 2;
    if (hasFocus()) {
        p.setPen(QPen(t.accent, 1.2));
        p.drawRoundedRect(QRectF(1, y - 3, 40, 26), 13, 13);
    }
    const double position = motion_enabled(this) && slide_.state() == QAbstractAnimation::Running
        ? slide_.currentValue().toReal() : (isChecked() ? 1.0 : 0.0);
    p.setPen(Qt::NoPen);
    p.setBrush(isChecked() ? t.action : t.axis);
    p.drawRoundedRect(QRectF(4, y, 34, 20), 10, 10);
    p.setBrush(Qt::white);
    p.drawEllipse(QPointF(14.0 + position * 14.0, y + 10.0), 7.3, 7.3);
    p.setPen(t.text2);
    p.drawText(rect().adjusted(47, 0, -1, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
}

DeckCard::DeckCard(QWidget* parent) : QFrame(parent) {
    setObjectName("deck");
    setContentsMargins(0, 0, 0, 8);
    hover_.setEasingCurve(QEasingCurve::OutCubic);
    hover_.setDuration(180);
    connect(&hover_, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void DeckCard::lift(qreal end) {
    hover_.stop();
    if (!motion_enabled(this)) { update(); return; }
    hover_.setStartValue(hover_.currentValue().toReal());
    hover_.setEndValue(end);
    hover_.start();
}

void DeckCard::enterEvent(QEnterEvent* e) { QFrame::enterEvent(e); lift(1.0); }
void DeckCard::leaveEvent(QEvent* e) { QFrame::leaveEvent(e); lift(0.0); }

void DeckCard::paintEvent(QPaintEvent*) {
    const auto& t = current_theme();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal raised = motion_enabled(this) ? hover_.currentValue().toReal() : 0.0;
    for (int depth = 2; depth >= 0; --depth) {
        const qreal inset = 0.75 + depth * (12 + raised * 3);
        const qreal offset = (depth - 2) * (3 + raised * .8);
        p.setPen(QPen(depth ? t.border : (raised > .55 ? t.axis : t.borderSoft), 1));
        p.setBrush(depth == 2 ? t.seg : depth == 1 ? t.subtle : t.surface);
        const QRectF r = QRectF(rect()).adjusted(inset, depth * 8.0 + .75, -inset, offset - 1);
        p.drawRoundedRect(r, 15, 15);
    }
}

// A decorative field behind the run summary, deliberately separate from the data plot.
void SignalCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(QRectF(rect()), 15, 15);
    p.setClipPath(shape);
    QLinearGradient bg(0, 0, width(), height());
    bg.setColorAt(0, QColor("#122956"));
    bg.setColorAt(.55, QColor("#194695"));
    bg.setColorAt(1, QColor("#2467D7"));
    p.fillRect(rect(), bg);
    const qreal w = width(), h = height();
    for (int i = 0; i < 23; ++i) {
        const double u = i / 22.0;
        QPainterPath line;
        line.moveTo(w * .28, h * (1.14 + u * .06));
        line.cubicTo(w * .69, h * (.91 - .84 * u), w * .79, h * (.15 + 1.22 * u), w * 1.12, h * (-.05 + u * .67));
        p.setPen(QPen(translucent(QColor("#89F6FF"), 44 + i * 3), 0.85));
        p.drawPath(line);
    }
    for (int i = 0; i < 4; ++i) {
        const QPointF pos(w * (.76 + i * .06), h * (.49 + .12 * std::sin(i * 1.7)));
        p.setBrush(QColor("#A1ECFF"));
        p.setPen(QPen(QColor(166, 225, 255, 45), 5));
        p.drawEllipse(pos, 1.5, 1.5);
    }
}

} // namespace netscope::gui
