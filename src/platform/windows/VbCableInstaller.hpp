#pragma once

class QWidget;
class QString;

namespace srv {
enum class CableInstallation { Missing, Present, Unknown };

// Check the base cable's media device, including disabled/non-present devices.
// Never offer to reinstall a cable simply because an endpoint is unavailable.
CableInstallation vbCableInstallation(QString* deviceIdentity = nullptr, QString* diagnostic = nullptr);
bool installVbCable(QWidget* parent, QString& detail);
// User-confirmed removal during ordinary desktop uninstallation.
// False means the user cancelled the entire app uninstall.
bool prepareDesktopUninstall(QWidget* parent);
}
