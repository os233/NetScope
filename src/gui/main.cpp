#include "MainWindow.hpp"
#include <QApplication>
#include <QFont>

int main(int argc, char** argv) {
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("NetScope"));
    QApplication::setOrganizationName(QStringLiteral("NetScope"));
    QFont ui_font(QStringLiteral("Microsoft YaHei UI"), 9);
    ui_font.setHintingPreference(QFont::PreferFullHinting);
    app.setFont(ui_font);
    netscope::gui::MainWindow window;
    window.show();
    return QApplication::exec();
}
