#pragma once
#include <QString>
#include <QStringView>

namespace srv {
enum class CableKind { None, Base, Other };

inline CableKind classifyCableHardwareId(QString id) {
    if (id.startsWith("ROOT\\", Qt::CaseInsensitive)) id.remove(0, 5);
    if (id.compare("VBAudioVACWDM", Qt::CaseInsensitive) == 0) return CableKind::Base;
    for (const auto* other : {"VBAudioVACAWDM", "VBAudioVACBWDM", "VBAudioVACCWDM", "VBAudioVACDWDM"})
        if (id.compare(other, Qt::CaseInsensitive) == 0) return CableKind::Other;
    return CableKind::None;
}

// Do not use endpoint names alone for routing. Exact adapter name plus the
// expected direction/name is corroboration only with installed base PnP ID.
inline CableKind classifyCableLabels(const QString& adapter, const QString& friendly, bool render) {
    const auto expected = render ? QString("CABLE Input") : QString("CABLE Output");
    const bool baseAdapter = adapter.compare("VB-Audio Virtual Cable", Qt::CaseInsensitive) == 0;
    const bool baseEndpoint = friendly.compare(expected, Qt::CaseInsensitive) == 0 ||
        friendly.compare(expected + " (VB-Audio Virtual Cable)", Qt::CaseInsensitive) == 0;
    if (baseAdapter && baseEndpoint) return CableKind::Base;
    if (adapter.contains("VB-Audio", Qt::CaseInsensitive) ||
        friendly.contains("VB-Audio", Qt::CaseInsensitive) ||
        friendly.startsWith("CABLE Input", Qt::CaseInsensitive) ||
        friendly.startsWith("CABLE Output", Qt::CaseInsensitive))
        return CableKind::Other;
    return CableKind::None;
}
}
