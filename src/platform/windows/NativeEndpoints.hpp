#pragma once

#include <QAudioDevice>
#include <QByteArray>
#include <QString>

namespace srv {

// Exactly one active render and capture endpoint from the SRV root device.
// A missing, ambiguous or unverifiable device is never replaced by a speaker.
struct NativeEndpoints {
    QAudioDevice render;
    QAudioDevice capture;
    bool available() const { return !render.isNull() && !capture.isNull(); }
};

NativeEndpoints findNativeEndpoints();
// Optional independently installed base VB-CABLE. Never select arbitrary speakers.
NativeEndpoints findVbCableEndpoints();
bool isVbCableRenderEndpoint(const QByteArray& endpointId);
bool isOwnedEndpoint(const QByteArray& endpointId);
bool isExternalCaptureEndpoint(const QByteArray& endpointId);
bool isNativeRenderEndpoint(const QByteArray& endpointId);
QString audioEndpointReport();
// Explicit diagnostic of a verified cable endpoint; no arbitrary speaker/mic opens.
QString vbCableStreamDiagnostic(const QByteArray& endpointId, bool render);

} // namespace srv
