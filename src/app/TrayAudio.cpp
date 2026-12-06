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
    "Install or repair the signed SameRoomVoice driver, or choose VB-CABLE.";
constexpr auto missingCableMessage =
    "A unique base VB-CABLE playback and recording pair could not be verified. "
    "Install VB-CABLE from VB-Audio separately, enable its endpoints, or choose Internal. "
    "No other playback device will be used.";

NativeEndpoints endpointsFor(bool vbCable) {
    return vbCable ? findVbCableEndpoints() : findNativeEndpoints();
}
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
    vbCable_ = settings_.value("audioBackend", "internal").toString() == "vbcable";
    const auto native = endpointsFor(vbCable_);
    if (native.available()) {
        renderEndpoint_ = native.render;
        virtualMic_ = native.capture;
    } else {
        notice_ = vbCable_ ? missingCableMessage : missingDriverMessage;
    }
    if (!physical_.isNull() && native.available()) {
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
        QMessageBox::warning(&panel_, "Audio setup", vbCable ? missingCableMessage : missingDriverMessage);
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
    physical_ = input;
    renderEndpoint_ = native.render;
    virtualMic_ = native.capture;
    changeDefaults_ = !vbCable_;
    autoJoin_ = false;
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
    if (recording_ || comparisonPending_ || pendingAudioRequest_) return;
    QDialog dialog(&panel_);
    dialog.setWindowTitle("SameRoomVoice - Audio configuration");
    QFormLayout layout(&dialog);
    QComboBox backend;
    if (!diagnostics_) {
        backend.addItem("Internal (SameRoomVoice virtual microphone)", false);
        backend.addItem("VB-CABLE (installed separately)", true);
        backend.setCurrentIndex(vbCable_ ? 1 : 0);
        layout.addRow("Output backend", &backend);
    }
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
    QLabel hint;
    hint.setWordWrap(true);
    layout.addRow(&hint);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Ok)->setText("Select");
    auto updateAvailability = [&] {
        const bool cable = !diagnostics_ && backend.currentData().toBool();
        const bool available = diagnostics_ || endpointsFor(cable).available();
        hint.setText(diagnostics_ ? "No output device will be opened and recording defaults are unchanged." :
            cable ? (available ? "Select CABLE Output in Discord. Windows recording defaults are unchanged."
                               : missingCableMessage)
                  : (available ? "Internal endpoints selected automatically; recording defaults are configured."
                               : missingDriverMessage));
        buttons.button(QDialogButtonBox::Ok)->setEnabled(!inputs.empty() && available);
    };
    connect(&backend, &QComboBox::currentIndexChanged, &dialog, [&](int) { updateAvailability(); });
    updateAvailability();
    layout.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted && microphones.currentIndex() >= 0) {
        applyAudio(inputs.at(microphones.currentIndex()), !diagnostics_ && backend.currentData().toBool());
    }
}
} // namespace srv
