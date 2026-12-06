#include "app/Tray.hpp"
#include "platform/WindowsSetup.hpp"
#include "platform/windows/NativeEndpoints.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMediaDevices>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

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
    "Install or repair the signed SameRoomVoice driver. No other playback device will be used.";
}

void Tray::restore() {
    if (diagnostics_) {
        startup_->setEnabled(false);
        notice_ = "Select a microphone to begin driverless diagnostics. Room connection and recording are opt-in.";
        return;
    }
    room_->setText(unprotectSecret(settings_.value("secret").toByteArray()));
    startup_->blockSignals(true);
    startup_->setChecked(settings_.value("startup", false).toBool());
    startup_->blockSignals(false);

    // Legacy cable endpoint settings are not trusted or reused.
    settings_.remove("cable");
    settings_.remove("virtualMic");
    physical_ = findInput(settings_.value("physical").toByteArray());
    const auto native = findNativeEndpoints();
    if (native.available()) {
        renderEndpoint_ = native.render;
        virtualMic_ = native.capture;
    } else {
        notice_ = missingDriverMessage;
    }
    if (!physical_.isNull() && native.available()) {
        autoJoin_ = startup_->isChecked() && !room_->text().isEmpty();
        pendingAudioRequest_ = engine_.configureAudio(physical_, renderEndpoint_);
    } else {
        QString detail;
        if (!restoreDefaultCapture(detail)) notice_ += " " + detail;
    }
}

void Tray::applyAudio(const QAudioDevice& input) {
    if (diagnostics_) {
        if (recording_ || comparisonPending_ || input.isNull() || !isExternalCaptureEndpoint(input.id())) return;
        physical_ = input;
        pendingAudioRequest_ = engine_.configureAudio(input, {}, true);
        notice_ = "Opening microphone for diagnostics...";
        refresh();
        return;
    }
    const auto native = findNativeEndpoints();
    if (!native.available()) {
        QMessageBox::warning(&panel_, "Audio setup", missingDriverMessage);
        return;
    }
    if (input.isNull() || !isExternalCaptureEndpoint(input.id())) {
        QMessageBox::warning(&panel_, "Audio setup", "Select a verified non-SRV input device.");
        return;
    }

    physical_ = input;
    renderEndpoint_ = native.render;
    virtualMic_ = native.capture;
    changeDefaults_ = true;
    autoJoin_ = false;
    pendingAudioRequest_ = engine_.configureAudio(physical_, renderEndpoint_);
    notice_ = "Opening native microphone transport...";
    refresh();
}

void Tray::handleAudioConfigured(quint64 request, bool success) {
    if (request != pendingAudioRequest_) return;
    pendingAudioRequest_ = 0;
    const bool change = changeDefaults_;
    const bool join = autoJoin_;
    changeDefaults_ = autoJoin_ = false;
    previouslyReady_ = success && engine_.audioReady();
    if (diagnostics_) {
        notice_ = previouslyReady_ ? "Diagnostic audio ready. Connect to a room or record a local comparison." : "Diagnostic microphone could not be opened.";
        refresh();
        return;
    }
    if (!previouslyReady_) {
        QString recovery;
        restoreDefaultCapture(recovery);
        notice_ = "Native audio failed. " + recovery;
        refresh();
        return;
    }
    settings_.setValue("physical", physical_.id());
    QString detail;
    const bool configured = change ? configureDefaultCapture(virtualMic_.id(), detail)
                                   : resumeDefaultCapture(virtualMic_.id(), detail);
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
    if (recording_ || comparisonPending_) return;
    const auto native = diagnostics_ ? NativeEndpoints{} : findNativeEndpoints();
    if (!diagnostics_ && !native.available()) {
        QMessageBox::warning(&panel_, "Audio setup", missingDriverMessage);
        return;
    }
    if (!manual) {
        QDialog dialog(&panel_);
        dialog.setWindowTitle("SameRoomVoice - Audio setup");
        QVBoxLayout layout(&dialog);
        QLabel prompt("Use the current microphone or select one manually.");
        QPushButton automatic("Auto configure");
        QPushButton choose("Configure manually");
        layout.addWidget(&prompt);
        layout.addWidget(&automatic);
        layout.addWidget(&choose);
        connect(&automatic, &QPushButton::clicked, &dialog, [&] { dialog.done(1); });
        connect(&choose, &QPushButton::clicked, &dialog, [&] { dialog.done(2); });
        const int result = dialog.exec();
        if (result == 0) {
            return;
        }
        if (result == 1) {
            auto input = QMediaDevices::defaultAudioInput();
            if (!isExternalCaptureEndpoint(input.id())) {
                input = physical_;
            }
            if (!input.isNull() && isExternalCaptureEndpoint(input.id())) {
                applyAudio(input);
                return;
            }
        }
    }
    QDialog dialog(&panel_);
    dialog.setWindowTitle("SameRoomVoice - Select microphone");
    QFormLayout layout(&dialog);
    QComboBox microphones;
    QList<QAudioDevice> inputs;
    const auto preferred = physical_.isNull() ? QMediaDevices::defaultAudioInput() : physical_;
    for (const auto& device : QMediaDevices::audioInputs()) {
        if (!isExternalCaptureEndpoint(device.id())) {
            continue;
        }
        inputs.append(device);
        microphones.addItem(device.description());
        if (device.id() == preferred.id()) {
            microphones.setCurrentIndex(static_cast<int>(inputs.size()) - 1);
        }
    }
    layout.addRow("Microphone", &microphones);
    QLabel hint(diagnostics_ ? "No output device will be opened and recording defaults are unchanged." : "The native SameRoomVoice recording and playback endpoints are selected automatically.");
    hint.setWordWrap(true);
    layout.addRow(&hint);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Ok)->setText("Select");
    buttons.button(QDialogButtonBox::Ok)->setEnabled(!inputs.empty());
    layout.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted && microphones.currentIndex() >= 0) {
        applyAudio(inputs.at(microphones.currentIndex()));
    }
}
} // namespace srv
