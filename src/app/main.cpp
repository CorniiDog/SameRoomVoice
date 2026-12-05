#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QSystemTrayIcon>

#include "app/Tray.hpp"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("SameRoomVoice");
    app.setApplicationName("SameRoomVoice");
    app.setQuitOnLastWindowClosed(false);

    QFile qss(":/styles/dark.qss");
    if (qss.open(QIODevice::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
    }
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        QMessageBox::critical(nullptr, "SameRoomVoice", "A system tray is required.");
        return 1;
    }

    const bool startInTray = app.arguments().contains("--startup");
    srv::Tray tray(startInTray);
    return app.exec();
}
