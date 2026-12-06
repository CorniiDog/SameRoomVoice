#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QSystemTrayIcon>
#include <QDir>
#include <QLockFile>
#include <QStandardPaths>
#include <memory>
#include "platform/WindowsSetup.hpp"

#include "app/Tray.hpp"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("SameRoomVoice");
    app.setApplicationName("SameRoomVoice");
    app.setQuitOnLastWindowClosed(false);

    const auto stateDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (stateDir.isEmpty() || !QDir().mkpath(stateDir)) return 1;
    QLockFile lock(stateDir + "/app.lock");
    if (!lock.tryLock(0)) return 1;
    if (app.arguments().contains("--restore-defaults")) {
        QString detail;
        return srv::restoreDefaultCapture(detail, true) ? 0 : 1;
    }

    QFile qss(":/styles/dark.qss");
    if (qss.open(QIODevice::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
    }
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        QMessageBox::critical(nullptr, "SameRoomVoice", "A system tray is required.");
        return 1;
    }

    const bool startInTray = app.arguments().contains("--startup");
    const bool diagnostics = app.arguments().contains("--diagnostics");
    // Engine owns large preallocated audio queues. Keep them off the Windows
    // executable thread stack, particularly with paired diagnostic frames.
    auto tray = std::make_unique<srv::Tray>(startInTray, diagnostics);
    return app.exec();
}
