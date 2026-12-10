#pragma once
#include <QString>
#include <QByteArray>
namespace srv {
QByteArray protectSecret(const QString& secret);
QString unprotectSecret(const QByteArray& secret);
bool setStartup(bool enabled);
bool configureDefaultCapture(const QByteArray& endpointId,QString& detail);
bool isDefaultCapture(const QByteArray& endpointId);
bool restoreDefaultCapture(QString& detail, bool forgetPreference = false);
bool resumeDefaultCapture(const QByteArray& endpointId, QString& detail);
void openSoundSettings();
bool openMicrophonePrivacySettings();
void openPlaybackSettings();
bool rememberPlaybackBeforeCableSetup(QString& detail);
bool restorePlaybackAfterCableSetup(QString& detail, bool afterReboot = false);
void clearPlaybackSetupSnapshot();
bool restartWindows(QString& detail);
}
