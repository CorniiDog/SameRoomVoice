#pragma once
#include <QSettings>
#include <QString>
#include <QVariant>

namespace srv {
// Explicit consent values are evidence of a disabled microphone setting,
// not proof that an otherwise allowed endpoint can be opened. Missing
// values are unknown. Never write to Windows privacy settings from the app.
inline bool microphonePrivacyDenied() {
#ifdef _WIN32
    for (const auto* hive : {"HKEY_LOCAL_MACHINE", "HKEY_CURRENT_USER"}) {
        const QString path = QString::fromLatin1(hive) +
            "\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\microphone";
        QSettings consent(path, QSettings::NativeFormat);
        if (consent.value("Value").toString().compare("Deny", Qt::CaseInsensitive) == 0 ||
            consent.value("NonPackaged/Value").toString().compare("Deny", Qt::CaseInsensitive) == 0)
            return true;
    }
#endif
    return false;
}
inline QString microphonePrivacyMessage() {
    return "Windows microphone access is disabled. SameRoomVoice cannot capture audio. "
           "In Windows Settings, enable Microphone access and Let desktop apps access your microphone, "
           "then return to Audio configuration and select your microphone again. "
           "SameRoomVoice will not change your privacy settings.";
}
} // namespace srv
