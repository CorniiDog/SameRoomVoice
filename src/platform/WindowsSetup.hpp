#pragma once
#include <QString>
#include <QByteArray>
namespace srv {
QByteArray protectSecret(const QString& secret);
QString unprotectSecret(const QByteArray& secret);
bool setStartup(bool enabled);
bool configureDefaultCapture(const QByteArray& endpointId,QString& detail);
bool isDefaultCapture(const QByteArray& endpointId);
void openSoundSettings();
}
