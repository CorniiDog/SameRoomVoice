#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QSystemTrayIcon>
#include <QDir>
#include <QLockFile>
#include <QStandardPaths>
#include <memory>
#include "platform/WindowsSetup.hpp"
#include "platform/windows/VbCableInstaller.hpp"
#include <QSettings>
#ifdef _WIN32
#include <windows.h>
#endif

#include "app/Tray.hpp"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("SameRoomVoice");
    app.setApplicationName("SameRoomVoice");
    app.setQuitOnLastWindowClosed(false);

#ifdef _WIN32
    // Per-session installer guard; the existing per-user lock also prevents
    // overlapping instances across sessions. Never terminate another process.
    struct AppMutex {
        HANDLE handle = CreateMutexW(nullptr, FALSE, L"SameRoomVoice.Desktop.Running");
        ~AppMutex() { if (handle) CloseHandle(handle); }
    } appMutex;
    if (!appMutex.handle) return 1;
#endif
    const auto stateDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (stateDir.isEmpty() || !QDir().mkpath(stateDir)) return 1;
    QLockFile lock(stateDir + "/app.lock");
    if (!lock.tryLock(0)) return 1;
    if (app.arguments().contains("--restore-defaults")) {
        QString detail;
        return srv::restoreDefaultCapture(detail, true) ? 0 : 1;
    }

    if (app.arguments().contains("--desktop-uninstall") ||
        app.arguments().contains("--desktop-uninstall-silent")) {
        const bool silent = app.arguments().contains("--desktop-uninstall-silent");
        QString detail;
        if (!srv::restoreDefaultCapture(detail, true)) {
            if (!silent) QMessageBox::warning(nullptr, "Recording defaults", detail);
            return 1;
        }
        if (!silent && !srv::prepareDesktopUninstall(nullptr)) return 2;
        // Only this account's SameRoomVoice settings. Never uninstall other
        // applications or change their audio preferences during silent removal.
        QSettings settings;
        settings.setFallbacksEnabled(false);
        settings.clear();
        settings.sync();
        return settings.status() == QSettings::NoError ? 0 : 1;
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
