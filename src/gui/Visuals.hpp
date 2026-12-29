#pragma once
#include "Theme.hpp"
#include <QCheckBox>
#include <QFrame>
#include <QIcon>
#include <QPushButton>
#include <QVariantAnimation>

namespace netscope::gui {

enum class Glyph {
    Brand, Overview, Compare, Snapshot, History, Settings, Light, Dark, Play, Stop,
    Export, Copy, Trash, Refresh, Shield, Network, Globe, Route, Server, Activity,
    Check, Time, Timer, Loss, Jitter, Sliders, Forward, Down, Empty, Search, Alert, Folder
};

enum class Ink { Neutral, Accent, Primary, Success, Warning, Danger, Subtle };

const ThemeTokens& current_theme();
QColor ink_color(Ink ink);
QColor translucent(QColor color, int alpha);
void draw_symbol(QPainter& p, const QRectF& bounds, Glyph glyph, QColor color);
QIcon symbol(Glyph glyph, Ink ink = Ink::Neutral);
QWidget* badge(QWidget* parent, Glyph glyph, int size = 34, Ink ink = Ink::Accent);
bool system_motion_reduced();
bool motion_enabled(const QWidget* widget);

// Paint feedback inside the control. Its geometry, focus and native activation never move.
class ActionButton final : public QPushButton {
public:
    ActionButton(const QString& text, QWidget* parent, const char* role = "secondary");
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QVariantAnimation spring_;
};

class Switch final : public QCheckBox {
public:
    Switch(const QString& text, QWidget* parent);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }
protected:
    void paintEvent(QPaintEvent*) override;
    bool hitButton(const QPoint& pt) const override { return rect().contains(pt); }
private:
    QVariantAnimation slide_;
};

class DeckCard final : public QFrame {
public:
    explicit DeckCard(QWidget* parent);
protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
private:
    void lift(qreal end);
    QVariantAnimation hover_;
};

class SignalCard final : public QFrame {
public:
    explicit SignalCard(QWidget* parent) : QFrame(parent) {}
protected:
    void paintEvent(QPaintEvent*) override;
};

} // namespace netscope::gui
