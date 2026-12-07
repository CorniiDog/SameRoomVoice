#include "platform/windows/VbCableInstaller.hpp"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QProcess>
#include <QProgressDialog>
#include <QString>
#include <array>
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
#endif

namespace srv {
CableInstallation vbCableInstallation() {
#ifdef _WIN32
    // GUID_DEVCLASS_MEDIA. Include non-present devices to avoid running the
    // vendor's setup in remove/repair mode on an existing installation.
    const GUID mediaClass{0x4d36e96c, 0xe325, 0x11ce,
                          {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
    const auto devices = SetupDiGetClassDevsW(&mediaClass, nullptr, nullptr, 0);
    if (devices == INVALID_HANDLE_VALUE) return CableInstallation::Unknown;
    struct DeviceList {
        HDEVINFO handle;
        ~DeviceList() { SetupDiDestroyDeviceInfoList(handle); }
    } cleanup{devices};
    bool uncertain = false;
    for (DWORD i = 0; ; ++i) {
        SP_DEVINFO_DATA data{};
        data.cbSize = sizeof(data);
        if (!SetupDiEnumDeviceInfo(devices, i, &data)) {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) uncertain = true;
            break;
        }
        std::array<wchar_t, 4096> ids{};
        DWORD type = 0, bytes = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(devices, &data, SPDRP_HARDWAREID,
                &type, reinterpret_cast<PBYTE>(ids.data()),
                static_cast<DWORD>(sizeof(ids)), &bytes)) {
            if (GetLastError() != ERROR_INVALID_DATA) uncertain = true;
            continue;
        }
        if (type != REG_MULTI_SZ || bytes > sizeof(ids) || bytes % sizeof(wchar_t)) {
            uncertain = true;
            continue;
        }
        const auto length = bytes / sizeof(wchar_t);
        for (size_t start = 0; start < length && ids[start];) {
            auto end = std::find(ids.begin() + start, ids.begin() + length, L'\0');
            if (end == ids.begin() + length) { uncertain = true; break; }
            if (_wcsicmp(ids.data() + start, L"VBAudioVACWDM") == 0 ||
                _wcsicmp(ids.data() + start, L"ROOT\\VBAudioVACWDM") == 0)
                return CableInstallation::Present;
            start = static_cast<size_t>(end - ids.begin()) + 1;
        }
    }
    return uncertain ? CableInstallation::Unknown : CableInstallation::Missing;
#else
    return CableInstallation::Unknown;
#endif
}

bool launchVbCableInstaller(QWidget* parent, QString& detail) {
#ifdef _WIN32
    // The desktop build is x64. Use Windows PowerShell from the system
    // directory rather than PATH. Only the vendor installer is elevated.
    std::array<wchar_t, 32768> systemDirectory{};
    const auto length = GetSystemDirectoryW(systemDirectory.data(),
                                            static_cast<UINT>(systemDirectory.size()));
    if (!length || length >= systemDirectory.size()) {
        detail = "Windows PowerShell could not be located.";
        return false;
    }
    const auto powershell = QDir(QString::fromWCharArray(systemDirectory.data()))
        .filePath("WindowsPowerShell/v1.0/powershell.exe");
    QFile script(":/install/install-vbcable.ps1");
    if (!script.open(QIODevice::ReadOnly)) {
        detail = "The installation helper is missing.";
        return false;
    }
    const auto command = QString::fromUtf8(script.readAll());
    // PowerShell -EncodedCommand is UTF-16LE on Windows. This avoids quoting
    // ambiguities; no user input is interpolated into the fixed script.
    const QByteArray encoded(reinterpret_cast<const char*>(command.utf16()),
                             static_cast<qsizetype>(command.size() * 2));
    QProcess process;
    QProgressDialog progress("Downloading and checking VB-CABLE.\n"
                             "Follow the installer when it opens.", QString(), 0, 0, parent);
    progress.setWindowTitle("Installing VB-CABLE");
    progress.setCancelButton(nullptr);
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    QEventLoop loop;
    QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) loop.quit();
    });
    progress.show();
    process.start(powershell, {"-NoLogo", "-NoProfile", "-NonInteractive", "-EncodedCommand",
                               QString::fromLatin1(encoded.toBase64())});
    if (process.state() != QProcess::NotRunning) loop.exec();
    const bool success = process.exitStatus() == QProcess::NormalExit &&
                         process.error() != QProcess::FailedToStart &&
                         process.state() == QProcess::NotRunning &&
                         process.exitCode() == 0 &&
                         process.readAllStandardOutput().contains("SRV_VBCABLE_SETUP_FINISHED");
    progress.close();
    if (!success) {
        detail = "VB-CABLE setup did not finish. It may have been cancelled, or the download "
                 "or signature check failed. You can install it from vb-audio.com/Cable/.";
        return false;
    }
    detail = "Setup finished. Restart Windows as recommended by VB-Audio, then select VB-CABLE.";
    return true;
#else
    Q_UNUSED(parent);
    detail = "Automatic installation is available on Windows only.";
    return false;
#endif
}
}
