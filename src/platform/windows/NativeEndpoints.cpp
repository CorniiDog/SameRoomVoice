#include "platform/windows/NativeEndpoints.hpp"

#include <QMediaDevices>
#include <QString>

#ifdef _WIN32
#include <windows.h>
#include <cfgmgr32.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <string>

namespace {
using Microsoft::WRL::ComPtr;

enum class Ownership { Unknown, External, SameRoomVoice, VbCable, OtherVbCable };

struct ComScope {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope() {
        if (SUCCEEDED(result)) {
            CoUninitialize();
        }
    }
};

Ownership classify(const QByteArray& endpointId, EDataFlow requiredFlow) {
    if (endpointId.isEmpty() || endpointId.contains('\0')) {
        return Ownership::Unknown;
    }

    ComScope com;
    if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE) {
        return Ownership::Unknown;
    }

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IMMEndpoint> endpoint;
    ComPtr<IPropertyStore> properties;
    const auto id = QString::fromUtf8(endpointId).toStdWString();
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->GetDevice(id.c_str(), &device)) ||
        FAILED(device.As(&endpoint)) ||
        FAILED(device->OpenPropertyStore(STGM_READ, &properties))) {
        return Ownership::Unknown;
    }

    EDataFlow flow = eAll;
    DWORD state = 0;
    if (FAILED(endpoint->GetDataFlow(&flow)) ||
        (requiredFlow != eAll && flow != requiredFlow) ||
        FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) {
        return Ownership::Unknown;
    }

    PROPVARIANT instance;
    PropVariantInit(&instance);
    const HRESULT result = properties->GetValue(PKEY_Device_InstanceId, &instance);
    std::wstring instanceId;
    if (SUCCEEDED(result) && instance.vt == VT_LPWSTR && instance.pwszVal) {
        instanceId = instance.pwszVal;
    }
    PropVariantClear(&instance);
    if (instanceId.empty()) {
        return Ownership::Unknown;
    }

    DEVINST node{};
    if (CM_Locate_DevNodeW(&node, instanceId.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) {
        return Ownership::Unknown;
    }

    // Walk the endpoint's PnP ancestry, not its user-editable friendly name.
    // The first native root hardware ID must also have our expected service.
    for (unsigned depth = 0; depth < 32; ++depth) {
        std::array<wchar_t, 4096> ids{};
        ULONG bytes = sizeof(ids);
        ULONG type = 0;
        const auto status = CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_HARDWAREID,
            &type, ids.data(), &bytes, 0);
        if (status == CR_SUCCESS) {
            if (type != REG_MULTI_SZ || bytes > sizeof(ids) || bytes % sizeof(wchar_t)) {
                return Ownership::Unknown;
            }
            const auto length = bytes / sizeof(wchar_t);
            for (size_t start = 0; start < length && ids[start];) {
                auto end = std::find(ids.begin() + start, ids.begin() + length, L'\0');
                if (end == ids.begin() + length) {
                    return Ownership::Unknown;
                }
                // VB-CABLE's media hardware ID is independent of user-editable endpoint names.
                const auto* hardwareId = ids.data() + start;
                if (_wcsicmp(hardwareId, L"VBAudioVACWDM") == 0 ||
                    _wcsicmp(hardwareId, L"ROOT\\VBAudioVACWDM") == 0) {
                    return Ownership::VbCable;
                }
                for (const auto* id : {L"VBAudioVACAWDM", L"VBAudioVACBWDM",
                                       L"VBAudioVACCWDM", L"VBAudioVACDWDM"}) {
                    if (_wcsicmp(hardwareId, id) == 0) return Ownership::OtherVbCable;
                    const auto rootId = std::wstring(L"ROOT\\") + id;
                    if (_wcsicmp(hardwareId, rootId.c_str()) == 0) return Ownership::OtherVbCable;
                }
                if (_wcsicmp(hardwareId, L"ROOT\\SAMEROOMVOICE") == 0) {
                    std::array<wchar_t, 256> service{};
                    ULONG serviceBytes = sizeof(service);
                    ULONG serviceType = 0;
                    if (CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_SERVICE,
                            &serviceType, service.data(), &serviceBytes, 0) != CR_SUCCESS ||
                        serviceType != REG_SZ || serviceBytes > sizeof(service) ||
                        serviceBytes < sizeof(wchar_t) || serviceBytes % sizeof(wchar_t) ||
                        service[serviceBytes / sizeof(wchar_t) - 1] != L'\0') {
                        return Ownership::Unknown;
                    }
                    return _wcsicmp(service.data(), L"SameRoomVoiceAudio") == 0
                        ? Ownership::SameRoomVoice : Ownership::Unknown;
                }
                start = static_cast<size_t>(end - ids.begin()) + 1;
            }
        } else if (status != CR_NO_SUCH_VALUE) {
            return Ownership::Unknown;
        }

        DEVINST parent{};
        const auto parentResult = CM_Get_Parent(&parent, node, 0);
        if (parentResult == CR_NO_SUCH_DEVNODE) {
            return Ownership::External;
        }
        if (parentResult != CR_SUCCESS || parent == node) {
            return Ownership::Unknown;
        }
        node = parent;
    }
    return Ownership::Unknown;
}
} // namespace
#endif

namespace srv {
bool isOwnedEndpoint(const QByteArray& endpointId) {
#ifdef _WIN32
    return classify(endpointId, eAll) == Ownership::SameRoomVoice;
#else
    Q_UNUSED(endpointId);
    return false;
#endif
}

bool isExternalCaptureEndpoint(const QByteArray& endpointId) {
#ifdef _WIN32
    return classify(endpointId, eCapture) == Ownership::External;
#else
    Q_UNUSED(endpointId);
    return false;
#endif
}

bool isNativeRenderEndpoint(const QByteArray& endpointId) {
#ifdef _WIN32
    return classify(endpointId, eRender) == Ownership::SameRoomVoice;
#else
    Q_UNUSED(endpointId);
    return false;
#endif
}

NativeEndpoints findNativeEndpoints() {
    NativeEndpoints result;
#ifdef _WIN32
    for (const auto& input : QMediaDevices::audioInputs()) {
        if (classify(input.id(), eCapture) == Ownership::SameRoomVoice) {
            if (!result.capture.isNull()) {
                return {};
            }
            result.capture = input;
        }
    }
    for (const auto& output : QMediaDevices::audioOutputs()) {
        if (isNativeRenderEndpoint(output.id())) {
            if (!result.render.isNull()) {
                return {};
            }
            result.render = output;
        }
    }
#endif
    return result.available() ? result : NativeEndpoints{};
}
bool isVbCableRenderEndpoint(const QByteArray& endpointId) {
#ifdef _WIN32
    return classify(endpointId, eRender) == Ownership::VbCable;
#else
    Q_UNUSED(endpointId);
    return false;
#endif
}

NativeEndpoints findVbCableEndpoints() {
    NativeEndpoints result;
#ifdef _WIN32
    for (const auto& input : QMediaDevices::audioInputs()) {
        if (classify(input.id(), eCapture) != Ownership::VbCable) continue;
        if (!result.capture.isNull()) return {};
        result.capture = input;
    }
    for (const auto& output : QMediaDevices::audioOutputs()) {
        if (!isVbCableRenderEndpoint(output.id())) continue;
        if (!result.render.isNull()) return {};
        result.render = output;
    }
#endif
    return result.available() ? result : NativeEndpoints{};
}
} // namespace srv
