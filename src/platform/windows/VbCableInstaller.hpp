#pragma once

class QWidget;
class QString;

namespace srv {
enum class CableInstallation { Missing, Present, Unknown };

// Check the base cable's media device, including disabled/non-present devices.
// Never offer to reinstall a cable simply because an endpoint is unavailable.
CableInstallation vbCableInstallation();
bool launchVbCableInstaller(QWidget* parent, QString& detail);
}
