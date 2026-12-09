#include "platform/windows/VbCableInstaller.hpp"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QSet>
#include <QRegularExpression>
#include <memory>
#include <QProgressDialog>
#include <QString>
#include <QSettings>
#include <QMessageBox>
#include <QCheckBox>
#include <array>
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
#include <shellapi.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>
#include <zip.h>
#endif

namespace srv {
CableInstallation vbCableInstallation(QString* deviceIdentity, QString* diagnostic) {
    if (deviceIdentity) deviceIdentity->clear();
    if (diagnostic) diagnostic->clear();
    auto note = [diagnostic](const QString& message) {
        if (diagnostic) {
            if (!diagnostic->isEmpty()) *diagnostic += "; ";
            *diagnostic += message;
        }
    };
#ifdef _WIN32
    // GUID_DEVCLASS_MEDIA. Include non-present devices to avoid running the
    // vendor's setup in remove/repair mode on an existing installation.
    const GUID mediaClass{0x4d36e96c, 0xe325, 0x11ce,
                          {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
    const auto devices = SetupDiGetClassDevsW(&mediaClass, nullptr, nullptr, 0);
    if (devices == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        note(QString("SetupDiGetClassDevsW failed: %1").arg(static_cast<qulonglong>(error)));
        return CableInstallation::Unknown;
    }
    struct DeviceList {
        HDEVINFO handle;
        ~DeviceList() { SetupDiDestroyDeviceInfoList(handle); }
    } cleanup{devices};
    bool uncertain = false;
    QString foundIdentity;
    for (DWORD i = 0; ; ++i) {
        SP_DEVINFO_DATA data{};
        data.cbSize = sizeof(data);
        if (!SetupDiEnumDeviceInfo(devices, i, &data)) {
            const auto error = GetLastError();
            if (error != ERROR_NO_MORE_ITEMS) {
                uncertain = true;
                note(QString("SetupDiEnumDeviceInfo index %1 failed: %2").arg(static_cast<qulonglong>(i)).arg(static_cast<qulonglong>(error)));
            } else {
                note(QString("Enumerated %1 media devices").arg(static_cast<qulonglong>(i)));
            }
            break;
        }
        std::array<wchar_t, 4096> ids{};
        DWORD type = 0, bytes = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(devices, &data, SPDRP_HARDWAREID,
                &type, reinterpret_cast<PBYTE>(ids.data()),
                static_cast<DWORD>(sizeof(ids)), &bytes)) {
            const auto error = GetLastError();
            if (error != ERROR_INVALID_DATA) {
                uncertain = true;
                note(QString("Media device %1 hardware IDs failed: %2").arg(static_cast<qulonglong>(i)).arg(static_cast<qulonglong>(error)));
            }
            continue;
        }
        if (type != REG_MULTI_SZ || bytes > sizeof(ids) || bytes % sizeof(wchar_t)) {
            uncertain = true;
            note(QString("Media device %1 hardware ID type/size invalid").arg(static_cast<qulonglong>(i)));
            continue;
        }
        const auto length = bytes / sizeof(wchar_t);
        for (size_t start = 0; start < length && ids[start];) {
            auto end = std::find(ids.begin() + start, ids.begin() + length, L'\0');
            if (end == ids.begin() + length) {
                uncertain = true;
                note(QString("Media device %1 unterminated hardware ID").arg(static_cast<qulonglong>(i)));
                break;
            }
            if (_wcsicmp(ids.data() + start, L"VBAudioVACWDM") == 0 ||
                _wcsicmp(ids.data() + start, L"ROOT\\VBAudioVACWDM") == 0) {
                std::array<wchar_t, 4096> instance{};
                if (!SetupDiGetDeviceInstanceIdW(devices, &data, instance.data(),
                        static_cast<DWORD>(instance.size()), nullptr)) {
                    const auto error = GetLastError();
                    note(QString("Base cable instance ID failed: %1").arg(static_cast<qulonglong>(error)));
                    return CableInstallation::Unknown;
                }
                const auto identity = QString::fromWCharArray(instance.data());
                if (!foundIdentity.isEmpty() && foundIdentity != identity) {
                    note("Multiple base cable device instances");
                    return CableInstallation::Unknown;
                }
                foundIdentity = identity;
            }
            start = static_cast<size_t>(end - ids.begin()) + 1;
        }
    }
    if (uncertain) return CableInstallation::Unknown;
    if (!foundIdentity.isEmpty()) {
        if (deviceIdentity) *deviceIdentity = foundIdentity;
        return CableInstallation::Present;
    }
    return CableInstallation::Missing;
#else
    return CableInstallation::Unknown;
#endif
}

namespace {
constexpr auto ownershipKey = "vbCableOwnedDevice";
#ifdef _WIN32
constexpr qsizetype maxArchive = 8 * 1024 * 1024;
constexpr quint64 maxExpanded = 64 * 1024 * 1024;
constexpr auto vendorUrl = "https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip";
constexpr auto vendorHash = "bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90";

bool downloadPackage(QByteArray& bytes, QString& detail) {
    QNetworkAccessManager network;
    QNetworkRequest request{QUrl(QString::fromLatin1(vendorUrl))};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(30000);
    auto* reply = network.get(request);
    reply->setReadBufferSize(64 * 1024);
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    bool oversized = false;
    auto consume = [&] {
        const auto chunk = reply->readAll();
        if (chunk.size() > maxArchive - bytes.size()) {
            oversized = true;
            reply->abort();
            return;
        }
        bytes.append(chunk);
    };
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, consume);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    deadline.start(60000);
    if (!reply->isFinished()) loop.exec(QEventLoop::ExcludeUserInputEvents);
    consume();
    deadline.stop();
    if (oversized || reply->error() != QNetworkReply::NoError ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
        reply->url() != request.url()) {
        detail = "Could not download the official VB-CABLE package.";
        return false;
    }
    if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != vendorHash) {
        detail = "The VB-CABLE package did not match the expected checksum. Nothing was installed.";
        return false;
    }
    return true;
}

bool extractPackage(const QByteArray& bytes, const QDir& destination) {
    zip_error_t error;
    zip_error_init(&error);
    auto* source = zip_source_buffer_create(bytes.constData(),
        static_cast<zip_uint64_t>(bytes.size()), 0, &error);
    auto* raw = source ? zip_open_from_source(source, ZIP_RDONLY | ZIP_CHECKCONS, &error) : nullptr;
    if (!raw && source) zip_source_free(source);
    zip_error_fini(&error);
    if (!raw) return false;
    const std::unique_ptr<zip_t, decltype(&zip_discard)> archive(raw, zip_discard);
    const auto count = zip_get_num_entries(raw, 0);
    if (count <= 0 || count > 128) return false;
    QSet<QString> seen;
    quint64 total = 0;
    // Only plain ASCII path segments; create files ourselves, not links.
    // Reject traversal, alternate streams, Windows aliases and collisions.
    const QRegularExpression segmentPattern("^[A-Za-z0-9_ .()\\-]+$");
    const QRegularExpression reserved("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",
                                       QRegularExpression::CaseInsensitiveOption);
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t info;
        zip_stat_init(&info);
        if (zip_stat_index(raw, static_cast<zip_uint64_t>(i), 0, &info) != 0 ||
            !(info.valid & ZIP_STAT_NAME) || !(info.valid & ZIP_STAT_SIZE)) return false;
        QString path = QString::fromUtf8(info.name);
        const bool directory = path.endsWith('/');
        if (directory) path.chop(1);
        if (path.isEmpty() || path.size() > 240) return false;
        const auto segments = path.split('/');
        for (const auto& segment : segments) {
            if (!segmentPattern.match(segment).hasMatch() ||
                segment.endsWith('.') || segment.endsWith(' ') ||
                reserved.match(segment).hasMatch()) return false;
        }
        if (seen.contains(path.toCaseFolded())) return false;
        seen.insert(path.toCaseFolded());
        if (info.size > maxExpanded - total) return false;
        total += info.size;
        if (directory) {
            if (info.size != 0 || !destination.mkpath(path)) return false;
            continue;
        }
        if (!destination.mkpath(QFileInfo(destination.filePath(path)).absolutePath())) return false;
        QFile file(destination.filePath(path));
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
        auto* entry = zip_fopen_index(raw, static_cast<zip_uint64_t>(i), 0);
        if (!entry) return false;
        std::array<char, 32768> buffer{};
        quint64 written = 0;
        bool good = true;
        for (;;) {
            const auto n = zip_fread(entry, buffer.data(), buffer.size());
            if (n < 0) { good = false; break; }
            if (!n) break;
            if (static_cast<quint64>(n) > info.size - written ||
                file.write(buffer.data(), n) != n) { good = false; break; }
            written += static_cast<quint64>(n);
        }
        const auto closed = zip_fclose(entry);
        if (!good || closed != 0 || written != info.size || !file.flush()) return false;
    }
    return true;
}

bool verifyPublisher(const std::wstring& path, QString& detail) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &file;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    trust.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(nullptr, &policy, &trust);
    bool allowed = false;
    QString publisherName;
    if (status == ERROR_SUCCESS) {
        const auto* provider = WTHelperProvDataFromStateData(trust.hWVTStateData);
        auto* signer = provider ? WTHelperGetProvSignerFromChain(
            const_cast<CRYPT_PROVIDER_DATA*>(provider), 0, FALSE, 0) : nullptr;
        const auto* cert = signer ? WTHelperGetProvCertFromChain(signer, 0) : nullptr;
        if (cert && cert->pCert) {
            std::array<wchar_t, 512> name{};
            const DWORD count = CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE,
                0, nullptr, name.data(), static_cast<DWORD>(name.size()));
            if (count > 1 && count <= name.size()) {
                publisherName = QString::fromWCharArray(name.data()).left(160);
                // Verified against the pinned official Pack46 archive by the
                // Windows CI audit (run 47882738109). Keep exact-name matching
                // and successful WinVerifyTrust mandatory.
                for (const auto* publisher : {L"BUREL VINCENT Entrepreneur individuel",
                                             L"Vincent Burel", L"VB-Audio Software", L"VB-AUDIO"})
                    if (_wcsicmp(name.data(), publisher) == 0) allowed = true;
            }
        }
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &trust);
    if (status != ERROR_SUCCESS) {
        detail = QString("Windows could not verify the VB-CABLE installer signature (0x%1). "
                         "Automatic setup was stopped. Use the official download page for vendor guidance.")
                     .arg(static_cast<quint32>(status), 8, 16, QLatin1Char('0'));
    } else if (!allowed) {
        detail = "The installer has a valid Windows signature, but its publisher is not recognized: " +
                 (publisherName.isEmpty() ? QString("Unknown") : publisherName) +
                 ". Automatic setup was stopped.";
    }
    return allowed;
}
#endif

bool launchVbCableInstaller(QWidget* parent, QString& detail, bool removing) {
#ifdef _WIN32
    QTemporaryDir temp;
    if (!temp.isValid()) {
        detail = "Could not create a temporary directory for VB-CABLE.";
        return false;
    }
    QProgressDialog progress("Downloading and checking VB-CABLE.", QString(), 0, 0, parent);
    progress.setWindowTitle(removing ? "Removing VB-CABLE" : "Installing VB-CABLE");
    progress.setCancelButton(nullptr);
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    progress.show();
    QByteArray package;
    if (!downloadPackage(package, detail)) return false;
    if (!extractPackage(package, QDir(temp.path()))) {
        detail = "Could not safely extract the VB-CABLE package.";
        return false;
    }
    const auto setup = QDir(temp.path()).filePath("VBCABLE_Setup_x64.exe");
    const auto executable = QDir::toNativeSeparators(setup).toStdWString();
    if (!QFileInfo(setup).isFile()) {
        detail = "The expected VB-CABLE setup executable was not found.";
        return false;
    }
    if (!verifyPublisher(executable, detail)) return false;
    // Recheck the intended operation immediately before launching vendor setup.
    // Do not install over an existing driver or remove an uncertain device.
    const auto presence = vbCableInstallation();
    if (presence != (removing ? CableInstallation::Present : CableInstallation::Missing)) {
        detail = "VB-CABLE installation state changed. Nothing was launched.";
        return false;
    }
    progress.setLabelText("Follow the official VB-CABLE installer when it opens.");
    const auto workingDir = QDir::toNativeSeparators(temp.path()).toStdWString();
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    launch.lpVerb = L"runas";
    launch.lpFile = executable.c_str();
    launch.lpDirectory = workingDir.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch) || !launch.hProcess) {
        if (launch.hProcess) CloseHandle(launch.hProcess);
        detail = "The VB-CABLE installer could not be opened or approval was cancelled.";
        return false;
    }
    struct ProcessHandle {
        HANDLE handle;
        ~ProcessHandle() { CloseHandle(handle); }
    } process{launch.hProcess};
    QEventLoop loop;
    QTimer poll;
    DWORD wait = WAIT_TIMEOUT;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        wait = WaitForSingleObject(process.handle, 0);
        if (wait != WAIT_TIMEOUT) loop.quit();
    });
    poll.start(100);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    poll.stop();
    DWORD code = 0;
    if (wait != WAIT_OBJECT_0 || !GetExitCodeProcess(process.handle, &code) ||
        (code != 0 && code != 3010)) {
        detail = "VB-CABLE setup did not complete successfully.";
        return false;
    }
    detail = removing ? "VB-CABLE setup closed. Restart Windows to complete removal if requested." :
        "Setup finished. Restart Windows as recommended by VB-Audio, then select VB-CABLE.";
    return true;
#else
    Q_UNUSED(parent);
    Q_UNUSED(removing);
    detail = "Automatic installation is available on Windows only.";
    return false;
#endif
}

} // namespace

bool installVbCable(QWidget* parent, QString& detail) {
    if (vbCableInstallation() != CableInstallation::Missing) {
        detail = "VB-CABLE is already installed or could not be verified. Nothing changed.";
        return false;
    }
    QSettings settings;
    settings.setFallbacksEnabled(false);
    // Never carry a stale ownership claim across a new install attempt.
    settings.remove(ownershipKey);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        detail = "Could not save installation state. Install VB-CABLE manually.";
        return false;
    }
    const bool finished = launchVbCableInstaller(parent, detail, false);
    QString identity;
    if (finished && vbCableInstallation(&identity) == CableInstallation::Present &&
        !identity.isEmpty()) {
        settings.setValue(ownershipKey, identity);
        settings.sync();
    }
    return finished;
}

bool prepareDesktopUninstall(QWidget* parent) {
    QString identity;
    const auto presence = vbCableInstallation(&identity);
    QSettings settings;
    settings.setFallbacksEnabled(false);
    const bool owned = presence == CableInstallation::Present && !identity.isEmpty() &&
        settings.value(ownershipKey).toString() == identity;
    QMessageBox prompt(QMessageBox::Question, "Uninstall SameRoomVoice",
        "Remove SameRoomVoice from this computer?", QMessageBox::Ok | QMessageBox::Cancel, parent);
    QCheckBox* removeCable = nullptr;
    if (presence == CableInstallation::Present) {
        prompt.setInformativeText("Other applications may use VB-CABLE.");
        removeCable = new QCheckBox("Also remove VB-CABLE");
        removeCable->setChecked(owned);
        prompt.setCheckBox(removeCable);
    }
    prompt.setDefaultButton(QMessageBox::Cancel);
    if (prompt.exec() != QMessageBox::Ok) return false;
    if (removeCable && removeCable->isChecked()) {
        QString current;
        if (vbCableInstallation(&current) != CableInstallation::Present || current != identity) {
            QMessageBox::warning(parent, "VB-CABLE", "The audio device changed. VB-CABLE was left installed.");
        } else {
            QMessageBox::information(parent, "VB-CABLE", "Choose Remove Driver in the VB-CABLE setup window.");
            QString detail;
            const bool finished = launchVbCableInstaller(parent, detail, true);
            if (!finished || vbCableInstallation() != CableInstallation::Missing) {
                QMessageBox::warning(parent, "VB-CABLE",
                    "VB-CABLE removal could not be confirmed. Restart Windows if requested, or remove it using VB-Audio's official setup. SameRoomVoice will still be removed.");
            }
        }
    }
    return true;
}
}
