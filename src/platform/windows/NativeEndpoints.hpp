#pragma once

#include <QAudioDevice>
#include <QByteArray>

namespace srv {

// Exactly one active render and capture endpoint from the SRV root device.
// A missing, ambiguous or unverifiable device is never replaced by a speaker.
struct NativeEndpoints {
    QAudioDevice render;
    QAudioDevice capture;
    bool available() const { return !render.isNull() && !capture.isNull(); }
};

NativeEndpoints findNativeEndpoints();
bool isOwnedEndpoint(const QByteArray& endpointId);
bool isExternalCaptureEndpoint(const QByteArray& endpointId);
bool isNativeRenderEndpoint(const QByteArray& endpointId);

} // namespace srv
