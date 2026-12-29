#pragma once
#include "Visuals.hpp"
#include <QLabel>
#include <QTableWidget>

class QScrollArea;
class QHBoxLayout;

namespace netscope::gui {

QLabel* label(const QString& text, const char* role, QWidget* parent);
QLabel* paragraph(const QString& text, const char* role, QWidget* parent);
QLabel* elided(const QString& text, const char* role, QWidget* parent);
QFrame* card_frame(QWidget* parent, const char* name = "card");
ActionButton* action(QWidget* parent, const QString& text, Glyph glyph,
                     const char* role = "secondary", Ink ink = Ink::Neutral);
void set_style_property(QWidget* w, const char* key, const QVariant& value);
QScrollArea* scroll_area(QWidget* parent, const QString& id);
QHBoxLayout* heading(QWidget* parent, Glyph glyph, const QString& title);
QWidget* empty_panel(QWidget* parent, Glyph glyph, const QString& title, const QString& hint);
void warning(QWidget* parent, const QString& title, const QString& message);
bool confirm_history_removal(QWidget* parent);

class ResultTable final : public QTableWidget {
public:
    enum class HistoryState { Ready, Loading, Failed };
    ResultTable(QWidget* parent, bool history);
    void set_empty(bool empty, bool filtered = false);
    void set_history_state(HistoryState state);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    bool history_;
    bool empty_ = true;
    bool filtered_ = false;
    HistoryState history_state_ = HistoryState::Ready;
};

class ThemePreview final : public QPushButton {
public:
    ThemePreview(bool dark, QWidget* parent);
    QSize sizeHint() const override { return QSize(168, 96); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    bool dark_;
};

} // namespace netscope::gui
