#include "app/Tray.hpp"
#include "platform/WindowsSetup.hpp"
#include "platform/windows/NativeEndpoints.hpp"
#include "platform/windows/VbCableInstaller.hpp"
#include "platform/windows/MicrophonePrivacy.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMediaDevices>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QTimer>
#include <QDesktopServices>
#include <QUrl>
#include <QTextEdit>
#include <QClipboard>
#include <QApplication>
#include <QPlainTextEdit>
#include <QCheckBox>

namespace srv {
namespace {
QAudioDevice findInput(const QByteArray& id) {
    for (const auto& device : QMediaDevices::audioInputs()) {
        if (device.id() == id && isExternalCaptureEndpoint(id)) {
            return device;
        }
    }
    return {};
}

constexpr auto missingDriverMessage =
    "The native SameRoomVoice audio endpoints could not be verified. "
    "Install or repair the signed SameRoomVoice driver, or choose VB-CABLE.";
constexpr auto missingCableMessage =
    "VB-CABLE is not installed. Click Audio configuration to set up.";
constexpr auto unavailableCableMessage =
    "VB-CABLE is installed or its installation state is uncertain, but a usable recording/playback pair was not found. Open Audio configuration for details.";
QString cableStatusMessage() {
    return vbCableInstallation() == CableInstallation::Missing ? missingCableMessage : unavailableCableMessage;
}

NativeEndpoints endpointsFor(bool vbCable) {
    return vbCable ? findVbCableEndpoints() : findNativeEndpoints();
}
}

void Tray::showMicrophonePermissionWarning() {
    notice_ = microphonePrivacyMessage();
    if (microphonePermissionPopupShown_) return;
    microphonePermissionPopupShown_ = true;
    // Avoid recursively opening a modal dialog from the periodic refresh timer.
    QTimer::singleShot(0, this, [this] {
        if (!microphonePrivacyDenied()) { microphonePermissionPopupShown_ = false; return; }
        QMessageBox warning(QMessageBox::Warning, "Microphone access not configured",
                            microphonePrivacyMessage(), QMessageBox::Close, &panel_);
        auto* settings = warning.addButton("Open microphone privacy settings", QMessageBox::ActionRole);
        warning.exec();
        if (warning.clickedButton() == settings && !openMicrophonePrivacySettings())
            QMessageBox::information(&panel_, "Microphone settings",
                "Open Windows Settings > Privacy & security > Microphone (Windows 10: Privacy > Microphone).");
    });
}

void Tray::restore() {
    if (diagnostics_) {
        startup_->setEnabled(false);
        notice_ = "Select a microphone to begin driverless diagnostics. Room connection and recording are opt-in.";
        return;
    }
    QString playbackDetail;
    if (!restorePlaybackAfterCableSetup(playbackDetail, true)) {
        QMessageBox recovery(QMessageBox::Warning, "Playback devices", playbackDetail,
                             QMessageBox::Ok, &panel_);
        auto* playback = recovery.addButton("Open Playback settings", QMessageBox::ActionRole);
        recovery.exec();
        if (recovery.clickedButton() == playback) openPlaybackSettings();
    }
    room_->setText(unprotectSecret(settings_.value("secret").toByteArray()));
    startup_->blockSignals(true);
    startup_->setChecked(settings_.value("startup", true).toBool());
    startup_->blockSignals(false);

    // Legacy cable endpoint settings are not trusted or reused.
    settings_.remove("cable");
    settings_.remove("virtualMic");
    physical_ = findInput(settings_.value("physical").toByteArray());
    vbCable_ = settings_.value("audioBackend", "vbcable").toString() != "internal" ||
               !findNativeEndpoints().available();
    const auto native = endpointsFor(vbCable_);
    missingCable_ = vbCable_ && !native.available() && vbCableInstallation() == CableInstallation::Missing;
    if (native.available()) {
        renderEndpoint_ = native.render;
        virtualMic_ = native.capture;
    } else {
        // The missing-cable instruction is displayed in audioStatus_, not twice.
        notice_ = vbCable_ ? (missingCable_ ? QString{} : cableStatusMessage()) : QString::fromLatin1(missingDriverMessage);
    }
    if (physical_.isNull() && native.available() && !settings_.contains("physical")) {
        const auto preferred = QMediaDevices::defaultAudioInput();
        if (isExternalCaptureEndpoint(preferred.id())) physical_ = preferred;
        else {
            QList<QAudioDevice> eligible;
            for (const auto& device : QMediaDevices::audioInputs())
                if (isExternalCaptureEndpoint(device.id())) eligible.append(device);
            if (eligible.size() == 1) physical_ = eligible.first();
        }
    }
    if (!physical_.isNull() && native.available()) {
        if (microphonePrivacyDenied()) {
            showMicrophonePermissionWarning();
            return;
        }
        if (vbCable_) {
            QString detail;
            if (!restoreDefaultCapture(detail, true)) {
                notice_ = detail;
                return;
            }
        }
        autoJoin_ = startup_->isChecked() && !room_->text().isEmpty();
        pendingAudioRequest_ = engine_.configureAudio(physical_, renderEndpoint_, false, vbCable_);
    } else {
        QString detail;
        if (!restoreDefaultCapture(detail)) notice_ += " " + detail;
    }
}

void Tray::applyAudio(const QAudioDevice& input, bool vbCable) {
    // A deliberate user retry may show the warning again; a timer never spams it.
    microphonePermissionPopupShown_ = false;
    if (microphonePrivacyDenied()) {
        showMicrophonePermissionWarning();
        refresh();
        return;
    }
    if (diagnostics_) {
        if (recording_ || comparisonPending_ || input.isNull() || !isExternalCaptureEndpoint(input.id())) return;
        physical_ = input;
        pendingAudioRequest_ = engine_.configureAudio(input, {}, true);
        notice_ = "Opening microphone for diagnostics...";
        refresh();
        return;
    }
    const auto native = endpointsFor(vbCable);
    if (!native.available()) {
        QMessageBox::warning(&panel_, "Audio setup", vbCable ? cableStatusMessage() : QString::fromLatin1(missingDriverMessage));
        return;
    }
    if (input.isNull() || !isExternalCaptureEndpoint(input.id())) {
        QMessageBox::warning(&panel_, "Audio setup", "Select a verified non-SRV input device.");
        return;
    }

    // VB-CABLE never takes ownership of system recording defaults.
    if (vbCable) {
        QString detail;
        if (!restoreDefaultCapture(detail, true)) {
            QMessageBox::warning(&panel_, "Recording defaults", detail);
            return;
        }
    }
    vbCable_ = vbCable;
    missingCable_ = false;
    physical_ = input;
    renderEndpoint_ = native.render;
    virtualMic_ = native.capture;
    changeDefaults_ = !vbCable_;
    autoJoin_ = startup_->isChecked() && !room_->text().isEmpty();
    pendingAudioRequest_ = engine_.configureAudio(physical_, renderEndpoint_, false, vbCable_);
    notice_ = vbCable_ ? "Opening VB-CABLE transport..." : "Opening native microphone transport...";
    refresh();
}

void Tray::handleAudioConfigured(quint64 request, bool success) {
    if (request != pendingAudioRequest_) return;
    pendingAudioRequest_ = 0;
    const bool change = changeDefaults_;
    const bool join = autoJoin_;
    changeDefaults_ = autoJoin_ = false;
    previouslyReady_ = success && engine_.audioReady();
    if (previouslyReady_) microphonePermissionPopupShown_ = false;
    if (!previouslyReady_ && microphonePrivacyDenied()) {
        if (!diagnostics_) { QString recovery; restoreDefaultCapture(recovery); }
        showMicrophonePermissionWarning();
        refresh();
        return;
    }
    if (diagnostics_) {
        notice_ = previouslyReady_ ? "Diagnostic audio ready. Connect to a room or record a local comparison." : "Diagnostic microphone could not be opened.";
        refresh();
        return;
    }
    if (!previouslyReady_) {
        QString recovery;
        restoreDefaultCapture(recovery);
        notice_ = "Virtual audio failed. " + recovery;
        refresh();
        return;
    }
    settings_.setValue("physical", physical_.id());
    settings_.setValue("audioBackend", vbCable_ ? "vbcable" : "internal");
    QString detail;
    const bool configured = vbCable_ ? true :
        (change ? configureDefaultCapture(virtualMic_.id(), detail)
                : resumeDefaultCapture(virtualMic_.id(), detail));
    if (vbCable_) detail = "VB-CABLE ready. Select " + virtualMic_.description() +
        " in Discord or your voice application. Windows defaults are unchanged.";
    if (join && !requested_ && startup_->isChecked()) toggle();
    notice_ = detail;
    if (!configured && change) {
        QMessageBox message(QMessageBox::Warning, "Recording defaults", detail, QMessageBox::Ok, &panel_);
        auto* manual = message.addButton("Open Sound settings", QMessageBox::ActionRole);
        message.exec();
        if (message.clickedButton() == manual) openSoundSettings();
    }
    refresh();
}

void Tray::checkAudioFailure() {
    if (pendingAudioRequest_) return;
    const bool ready = engine_.audioReady();
    if (previouslyReady_ && !ready) {
        if (microphonePrivacyDenied()) {
            previouslyReady_ = false;
            if (!diagnostics_) { QString recovery; restoreDefaultCapture(recovery); }
            showMicrophonePermissionWarning();
            return;
        }
        if (diagnostics_) {
            notice_ = "Diagnostic microphone stopped. Reconfigure audio.";
            previouslyReady_ = false;
            return;
        }
        QString recovery;
        restoreDefaultCapture(recovery);
        notice_ = "Audio stopped. " + recovery;
    }
    previouslyReady_ = ready;
}

void Tray::setupAudio(bool manual) {
    Q_UNUSED(manual);
    if (recording_ || comparisonPending_ || pendingAudioRequest_ || audioSetupOpen_) return;
    QScopedValueRollback<bool> setupGuard(audioSetupOpen_, true);
    QDialog dialog(&panel_);
    dialog.setWindowTitle("SameRoomVoice - Audio configuration");
    QFormLayout layout(&dialog);
    QComboBox backend;
    if (!diagnostics_) {
        backend.addItem("VB-CABLE", true);
        if (findNativeEndpoints().available()) backend.addItem("Internal (experimental)", false);
        backend.setCurrentIndex(!vbCable_ && backend.count() > 1 ? 1 : 0);
        layout.addRow("Output backend", &backend);
    }
    QComboBox microphones;
    QList<QAudioDevice> inputs;
    QMediaDevices devices(&dialog);
    auto refreshInputs = [&] {
        const auto preferredId = microphones.currentIndex() >= 0 &&
                microphones.currentIndex() < inputs.size()
            ? inputs.at(microphones.currentIndex()).id()
            : (physical_.isNull() ? QMediaDevices::defaultAudioInput().id() : physical_.id());
        const QSignalBlocker blocker(&microphones);
        microphones.clear();
        inputs.clear();
        for (const auto& device : QMediaDevices::audioInputs()) {
            if (!isExternalCaptureEndpoint(device.id())) continue;
            inputs.append(device);
            microphones.addItem(device.description());
            if (device.id() == preferredId) microphones.setCurrentIndex(static_cast<int>(inputs.size()) - 1);
        }
        microphones.setEnabled(!inputs.empty());
        if (inputs.empty()) microphones.setPlaceholderText("No verified recording device found");
    };
    refreshInputs();
    layout.addRow("Microphone", &microphones);
    QLabel hint;
    hint.setWordWrap(true);
    layout.addRow(&hint);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Ok)->setText("Select");
    auto updateAvailability = [&] {
        const bool cable = !diagnostics_ && backend.currentData().toBool();
        refreshInputs();
        const auto pair = diagnostics_ ? NativeEndpoints{} : endpointsFor(cable);
        const bool available = diagnostics_ || pair.available();
        if (cable && vbCable_) missingCable_ = !available && vbCableInstallation() == CableInstallation::Missing;
        QString message = diagnostics_ ? QString("Diagnostics does not open a playback device.") :
            cable ? (available ? "Playback: " + pair.render.description() +
                "\nVirtual microphone: " + pair.capture.description() : cableStatusMessage())
                  : (available ? QString("Internal audio endpoints detected.") : QString(missingDriverMessage));
        if (inputs.empty()) message += "\nNo eligible recording device found. View detected devices for details.";
        if (microphonePrivacyDenied()) message += "\n" + microphonePrivacyMessage();
        hint.setText(message);
        buttons.button(QDialogButtonBox::Ok)->setEnabled(!inputs.empty() && available);
    };
    QLabel support("<a href='https://vb-audio.com/Cable/'>Support the developer</a>");
    support.setOpenExternalLinks(true);
    support.setTextInteractionFlags(Qt::TextBrowserInteraction);
    layout.addRow(&support);
    QPushButton rescan("Refresh audio devices");
    QPushButton details("View detected devices");
    QPushButton soundSettings("Open Windows Recording settings");
    QPushButton playbackSettings("Open Windows Playback settings");
    QPushButton privacySettings("Open microphone privacy settings");
    for (auto* button : {&rescan, &details, &soundSettings, &playbackSettings, &privacySettings}) {
        button->setAutoDefault(false);
        button->setDefault(false);
    }
    layout.addRow(&rescan);
    layout.addRow(&details);
    layout.addRow(&soundSettings);
    layout.addRow(&playbackSettings);
    layout.addRow(&privacySettings);
    connect(&privacySettings, &QPushButton::clicked, &dialog, [&] {
        if (!openMicrophonePrivacySettings())
            QMessageBox::information(&dialog, "Microphone settings",
                "Open Windows Settings > Privacy & security > Microphone (Windows 10: Privacy > Microphone).");
    });
    connect(&soundSettings, &QPushButton::clicked, &dialog, [] { openSoundSettings(); });
    connect(&playbackSettings, &QPushButton::clicked, &dialog, [] { openPlaybackSettings(); });
    connect(&rescan, &QPushButton::clicked, &dialog, updateAvailability);
    connect(&devices, &QMediaDevices::audioInputsChanged, &dialog, updateAvailability);
    connect(&devices, &QMediaDevices::audioOutputsChanged, &dialog, updateAvailability);
    connect(&details, &QPushButton::clicked, &dialog, [&] {
        QDialog report(&dialog);
        report.setWindowTitle("Detected audio devices");
        report.resize(620, 420);
        QVBoxLayout reportLayout(&report);
        QLabel introduction("Windows audio devices and SameRoomVoice's detection results:");
        introduction.setWordWrap(true);
        reportLayout.addWidget(&introduction);
        QPlainTextEdit deviceList;
        deviceList.setReadOnly(true);
        deviceList.setPlainText("Reading Windows audio devices...");
        reportLayout.addWidget(&deviceList, 1);
        QDialogButtonBox reportButtons(QDialogButtonBox::Close);
        auto* copy = reportButtons.addButton("Copy device report", QDialogButtonBox::ActionRole);
        auto* reload = reportButtons.addButton("Refresh", QDialogButtonBox::ActionRole);
        reportLayout.addWidget(&reportButtons);
        auto load = [&] {
            deviceList.setPlainText(QString("Microphone privacy: %1\n\n")
                .arg(microphonePrivacyDenied() ? "Explicitly denied" : "No explicit denial detected") + audioEndpointReport());
        };
        connect(copy, &QPushButton::clicked, &report, [&] {
            QApplication::clipboard()->setText(deviceList.toPlainText());
        });
        connect(reload, &QPushButton::clicked, &report, load);
        connect(&reportButtons, &QDialogButtonBox::rejected, &report, &QDialog::reject);
        QTimer::singleShot(0, &report, load);
        report.exec();
    });
    auto updateBackend = [&] {
        updateAvailability();
        support.setVisible(!diagnostics_ && backend.currentData().toBool());
    };
    auto onBackendSelected = [&] {
        updateBackend();
        if (diagnostics_ || !backend.currentData().toBool() ||
            findVbCableEndpoints().available()) return;
        // A disabled or ambiguous endpoint is not evidence of a missing driver.
        if (vbCableInstallation() != CableInstallation::Missing) return;
        QMessageBox prompt(QMessageBox::Question, "Install VB-CABLE",
            "VB-CABLE isn't installed.<br><br>Would you like to download and install it?"
            "<br><br>You'll need to approve the installer and restart Windows."
            "<br><br><a href='https://vb-audio.com/Cable/'>Support the developer</a>",
            QMessageBox::Yes | QMessageBox::No, &dialog);
        prompt.setTextFormat(Qt::RichText);
        prompt.setTextInteractionFlags(Qt::TextBrowserInteraction);
        prompt.setDefaultButton(QMessageBox::No);
        auto* preserve = new QCheckBox("Keep my previous Windows speaker / playback defaults");
        preserve->setChecked(true);
        prompt.setCheckBox(preserve);
        if (prompt.exec() != QMessageBox::Yes) {
            const QSignalBlocker blocker(&backend);
            backend.setCurrentIndex(!vbCable_ && backend.count() > 1 ? 1 : 0);
            updateBackend();
            return;
        }
        QString detail;
        const bool keepPlayback = preserve->isChecked();
        if (keepPlayback && !rememberPlaybackBeforeCableSetup(detail)) {
            QMessageBox::warning(&dialog, "Playback devices", detail);
            return;
        }
        if (!keepPlayback) clearPlaybackSetupSnapshot();
        const bool finished = installVbCable(&dialog, detail);
        QString playbackDetail;
        const bool playbackOk = !keepPlayback || restorePlaybackAfterCableSetup(playbackDetail);
        if (!finished) clearPlaybackSetupSnapshot();
        if (finished) {
            if (keepPlayback && !playbackDetail.isEmpty()) detail += "\n\n" + playbackDetail;
            if (keepPlayback) detail += "\n\nPlayback preservation will be checked once again after restarting (within 24 hours).";
            QMessageBox complete(playbackOk ? QMessageBox::Information : QMessageBox::Warning,
                                 "VB-CABLE setup", detail, QMessageBox::NoButton, &dialog);
            complete.setTextFormat(Qt::PlainText);
            auto* restart = complete.addButton("Restart Windows", QMessageBox::ActionRole);
            auto* later = complete.addButton("Restart later", QMessageBox::RejectRole);
            auto* playback = complete.addButton("Open Playback settings", QMessageBox::ActionRole);
            complete.setDefaultButton(later);
            complete.exec();
            if (complete.clickedButton() == playback) openPlaybackSettings();
            if (complete.clickedButton() == restart &&
                QMessageBox::question(&dialog, "Restart Windows?",
                    "Save your work before restarting. Restart Windows now?",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                QString restartDetail;
                if (!restartWindows(restartDetail))
                    QMessageBox::warning(&dialog, "Restart Windows", restartDetail);
            }
        } else {
            if (!playbackOk) detail += "\n\n" + playbackDetail;
            QMessageBox failed(QMessageBox::Warning, "VB-CABLE", detail,
                QMessageBox::Ok, &dialog);
            failed.setTextFormat(Qt::PlainText);
            auto* manual = failed.addButton("Official download page", QMessageBox::ActionRole);
            failed.exec();
            if (failed.clickedButton() == manual)
                QDesktopServices::openUrl(QUrl("https://vb-audio.com/Cable/"));
            const QSignalBlocker blocker(&backend);
            backend.setCurrentIndex(!vbCable_ && backend.count() > 1 ? 1 : 0);
        }
        // Do not persist or activate an unverified endpoint. After reboot,
        // the user can reopen this dialog to select it normally.
        updateBackend();
    };
    connect(&backend, &QComboBox::currentIndexChanged, &dialog, [&](int) { onBackendSelected(); });
    updateBackend();
    layout.addRow(&buttons);
    if (!diagnostics_ && vbCable_) QTimer::singleShot(0, &dialog, onBackendSelected);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted && microphones.currentIndex() >= 0) {
        applyAudio(inputs.at(microphones.currentIndex()), !diagnostics_ && backend.currentData().toBool());
    }
}
} // namespace srv
