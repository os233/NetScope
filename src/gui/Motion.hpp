#pragma once
#include "Visuals.hpp"
#include <QElapsedTimer>
#include <QPixmap>
#include <QTimer>
#include <vector>

namespace netscope::gui {

// A single input-transparent layer, never written to disk. Only the outgoing view
// is captured. The destination remains live underneath, even when a probe finishes.
class TransitionLayer final : public QWidget {
public:
    enum class Effect { Intro, Fold, Mirror, Dissolve };
    explicit TransitionLayer(QWidget* parent);
    void play(Effect effect, QWidget* area, bool forward = true);
    void finish();
protected:
    void paintEvent(QPaintEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    void request_frame();
    double fold_progress() const;
    void intro(QPainter& p, double t) const;
    void fold(QPainter& p, double t) const;
    void mirror(QPainter& p, double t) const;
    void dissolve(QPainter& p, double t) const;
    void collect_particles(QWidget* area);
    struct Particle {
        QPointF pos;
        QColor color;
        double drift;
    };
    std::vector<Particle> particles_;
    QVariantAnimation clock_;
    QElapsedTimer fold_elapsed_;
    double fold_position_ = 0;
    Effect effect_ = Effect::Intro;
    QPixmap previous_;
    bool forward_ = true;
};

class RevealPanel final : public QWidget {
public:
    explicit RevealPanel(QWidget* parent);
    void reveal(bool open);
private:
    bool open_ = false;
    QVariantAnimation slide_;
};

class ActivityIsland final : public QWidget {
public:
    explicit ActivityIsland(QWidget* parent);
    void set_status(const QString& text, Ink tone, bool busy);
    void set_progress(int done, int total);
    void notify(const QString& text, Ink tone = Ink::Success);
    void sync_motion();
protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
private:
    void morph();
    QString caption() const;
    QString status_, notice_;
    Ink tone_ = Ink::Success, notice_tone_ = Ink::Success;
    bool busy_ = false;
    int done_ = 0, total_ = 0;
    double span_ = 100;
    QVariantAnimation size_, glow_;
    QTimer dismiss_;
};

} // namespace netscope::gui
