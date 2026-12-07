#include "platform/windows/NativeEndpoints.hpp"

#include <QMediaDevices>
#include <QString>
#include <QStringList>
#include "platform/windows/VbCableInstaller.hpp"
#include "platform/windows/EndpointIdentity.hpp"

#ifdef _WIN32
#include <windows.h>
#include <cfgmgr32.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mftransform.h>
#include <mfapi.h>
#include <devicetopology.h>
#include <setupapi.h>
#include <vector>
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

std::wstring stringProperty(IPropertyStore* properties, REFPROPERTYKEY key) {
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring result;
    if (SUCCEEDED(properties->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
        result = value.pwszVal;
    PropVariantClear(&value);
    return result;
}

Ownership classifyNode(DEVINST node, QString* reason) {
    // Inspect the actual PnP hardware identifiers; missing hardware IDs are
    // normal for software endpoint devnodes and bus/root nodes.
    for (unsigned depth = 0; depth < 32; ++depth) {
        DEVINST root{};
        if (CM_Locate_DevNodeW(&root, nullptr, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS && node == root)
            return Ownership::External;
        std::array<wchar_t, 4096> ids{};
        ULONG bytes = sizeof(ids), type = 0;
        const auto status = CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_HARDWAREID,
            &type, ids.data(), &bytes, 0);
        if (status == CR_SUCCESS) {
            if (type != REG_MULTI_SZ || bytes > sizeof(ids) || bytes % sizeof(wchar_t))
                return Ownership::Unknown;
            const auto length = bytes / sizeof(wchar_t);
            for (size_t start = 0; start < length && ids[start];) {
                const auto end = std::find(ids.begin() + start, ids.begin() + length, L'\0');
                if (end == ids.begin() + length) return Ownership::Unknown;
                const auto hardwareId = QString::fromWCharArray(ids.data() + start);
                const auto kind = srv::classifyCableHardwareId(hardwareId);
                if (kind == srv::CableKind::Base) return Ownership::VbCable;
                if (kind == srv::CableKind::Other) return Ownership::OtherVbCable;
                if (hardwareId.compare("ROOT\\SAMEROOMVOICE", Qt::CaseInsensitive) == 0) {
                    std::array<wchar_t, 256> service{};
                    ULONG size = sizeof(service), serviceType = 0;
                    if (CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_SERVICE, &serviceType,
                        service.data(), &size, 0) != CR_SUCCESS || serviceType != REG_SZ ||
                        size > sizeof(service) || size < sizeof(wchar_t) || size % sizeof(wchar_t) ||
                        service[size / sizeof(wchar_t) - 1] != L'\0') return Ownership::Unknown;
                    return _wcsicmp(service.data(), L"SameRoomVoiceAudio") == 0
                        ? Ownership::SameRoomVoice : Ownership::Unknown;
                }
                start = static_cast<size_t>(end - ids.begin()) + 1;
            }
        } else if (status != CR_NO_SUCH_VALUE) {
            if (reason) *reason = QString("PnP hardware ID lookup failed (0x%1)").arg(status, 0, 16);
            return Ownership::Unknown;
        }
        DEVINST parent{};
        const auto parentResult = CM_Get_Parent(&parent, node, 0);
        if (parentResult == CR_NO_SUCH_DEVNODE) return Ownership::External;
        if (parentResult != CR_SUCCESS || parent == node) {
            if (reason) *reason = QString("PnP parent lookup failed (0x%1)").arg(parentResult, 0, 16);
            return Ownership::Unknown;
        }
        node = parent;
    }
    return Ownership::Unknown;
}

Ownership classifyInstance(std::wstring instanceId, QString* reason) {
    if (instanceId.empty()) return Ownership::Unknown;
    DEVINST node{};
    if (CM_Locate_DevNodeW(&node, instanceId.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return Ownership::Unknown;
    return classifyNode(node, reason);
}

Ownership classifyTopology(IMMDevice* device, QString* reason) {
    ComPtr<IDeviceTopology> topology;
    ComPtr<IConnector> connector;
    if (FAILED(device->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr,
            reinterpret_cast<void**>(topology.GetAddressOf()))) ||
        FAILED(topology->GetConnector(0, &connector))) return Ownership::Unknown;
    LPWSTR adapterId = nullptr;
    if (FAILED(connector->GetDeviceIdConnectedTo(&adapterId)) || !adapterId) {
        CoTaskMemFree(adapterId);
        return Ownership::Unknown;
    }
    std::wstring path(adapterId);
    CoTaskMemFree(adapterId);
    const auto devices = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (devices == INVALID_HANDLE_VALUE) return Ownership::Unknown;
    struct Cleanup {
        HDEVINFO set;
        ~Cleanup() { SetupDiDestroyDeviceInfoList(set); }
    } cleanup{devices};
    SP_DEVICE_INTERFACE_DATA interfaceData{};
    interfaceData.cbSize = sizeof(interfaceData);
    if (!SetupDiOpenDeviceInterfaceW(devices, path.c_str(), 0, &interfaceData))
        return Ownership::Unknown;
    DWORD size = 0;
    SetupDiGetDeviceInterfaceDetailW(devices, &interfaceData, nullptr, 0, &size, nullptr);
    if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || size > 65536)
        return Ownership::Unknown;
    std::vector<unsigned char> buffer(size);
    auto* data = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
    data->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    SP_DEVINFO_DATA node{};
    node.cbSize = sizeof(node);
    if (!SetupDiGetDeviceInterfaceDetailW(devices, &interfaceData, data, size, nullptr, &node))
        return Ownership::Unknown;
    return classifyNode(node.DevInst, reason);
}

Ownership classify(const QByteArray& endpointId, EDataFlow requiredFlow, QString* reason = nullptr) {
    if (endpointId.isEmpty() || endpointId.contains('\0')) return Ownership::Unknown;
    ComScope com;
    if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE) return Ownership::Unknown;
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
        if (reason) *reason = "Windows endpoint lookup failed";
        return Ownership::Unknown;
    }
    EDataFlow flow = eAll;
    DWORD state = 0;
    if (FAILED(endpoint->GetDataFlow(&flow)) ||
        (requiredFlow != eAll && flow != requiredFlow) ||
        FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) {
        if (reason) *reason = "Endpoint is not active or has the wrong direction";
        return Ownership::Unknown;
    }

    // Use the actual endpoint adapter link and PnP identities. The endpoint's
    // own instance property is not consistently populated on Windows.
    const auto topology = classifyTopology(device.Get(), reason);
    const auto property = classifyInstance(stringProperty(properties.Get(), PKEY_Device_InstanceId), reason);
    const auto softwareNode = classifyInstance(L"SWD\\MMDEVAPI\\" + id, reason);
    const auto adapter = QString::fromStdWString(stringProperty(properties.Get(), PKEY_DeviceInterface_FriendlyName));
    const auto friendly = QString::fromStdWString(stringProperty(properties.Get(), PKEY_Device_FriendlyName));
    // The adapter label is used only as a conservative exclusion or as a
    // corroborated base-cable fallback with installed PnP identity.
    const auto label = srv::classifyCableLabels(adapter, friendly, flow == eRender);
    for (const auto kind : {topology, property, softwareNode})
        if (kind == Ownership::OtherVbCable) return kind;
    for (const auto kind : {topology, property, softwareNode})
        if (kind == Ownership::SameRoomVoice) return kind;
    for (const auto kind : {topology, property, softwareNode})
        if (kind == Ownership::VbCable) return kind;
    if (label == srv::CableKind::Other) return Ownership::OtherVbCable;
    if (label == srv::CableKind::Base) {
        if (srv::vbCableInstallation() == srv::CableInstallation::Present)
            return Ownership::VbCable;
        if (reason) *reason = "Cable endpoint found, but the installed base driver could not be verified";
        return Ownership::Unknown;
    }
    if (adapter.contains("SameRoomVoice", Qt::CaseInsensitive) ||
        friendly.contains("SameRoomVoice", Qt::CaseInsensitive)) return Ownership::Unknown;
    for (const auto kind : {topology, property, softwareNode})
        if (kind == Ownership::External) return kind;
    if (reason && reason->isEmpty()) *reason = "No verifiable PnP adapter link";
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
    QList<QAudioDevice> renderCandidates;
    for (const auto& output : QMediaDevices::audioOutputs()) {
        if (isVbCableRenderEndpoint(output.id())) renderCandidates.append(output);
    }
    // Real Pack46 exposes TWO render devices. Prefer its standard stereo
    // endpoint, not the auxiliary multichannel endpoint. Identity was
    // checked above; display names alone never authorize playback.
    for (const auto& output : renderCandidates) {
        if (!standardCableEndpoint(output.description(), true)) continue;
        if (!result.render.isNull()) return {};
        result.render = output;
    }
    // A single renamed verified endpoint may still be usable, but do not
    // silently choose the known auxiliary multichannel endpoint.
    if (result.render.isNull() && renderCandidates.size() == 1 &&
        !renderCandidates.first().description().startsWith("CABLE In 16", Qt::CaseInsensitive))
        result.render = renderCandidates.first();
#endif
    return result.available() ? result : NativeEndpoints{};
}
QString vbCableStreamDiagnostic(const QByteArray& endpointId, bool render) {
#ifdef _WIN32
    const auto flow = render ? eRender : eCapture;
    if (classify(endpointId, flow) != Ownership::VbCable)
        return "Refused WASAPI diagnostic: not a verified base cable endpoint.";
    ComScope com;
    const auto hrText = [](const char* stage, HRESULT hr) {
        return QString("%1: 0x%2").arg(QString::fromLatin1(stage),
            QString::number(static_cast<quint32>(hr),16).rightJustified(8,'0'));
    };
    QStringList lines;
    // Run dependency checks before the WASAPI open, so an early failure cannot
    // hide the state of Media Foundation or the calling COM apartment.
    APTTYPE apartment{};
    APTTYPEQUALIFIER qualifier{};
    auto apartmentHr = CoGetApartmentType(&apartment,&qualifier);
    lines << hrText("CoGetApartmentType",apartmentHr);
    if (SUCCEEDED(apartmentHr))
        lines << QString("COM apartment %1, qualifier %2").arg(static_cast<int>(apartment)).arg(static_cast<int>(qualifier));
    const auto mf = LoadLibraryExW(L"mfplat.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!mf) {
        lines << hrText("LoadLibrary mfplat.dll",HRESULT_FROM_WIN32(GetLastError()));
    } else {
        const auto startup = reinterpret_cast<decltype(&MFStartup)>(GetProcAddress(mf,"MFStartup"));
        const auto shutdown = reinterpret_cast<decltype(&MFShutdown)>(GetProcAddress(mf,"MFShutdown"));
        if (startup && shutdown) {
            const auto started = startup(MF_VERSION,MFSTARTUP_FULL);
            lines << hrText("MFStartup",started);
            if (SUCCEEDED(started)) lines << hrText("MFShutdown",shutdown());
        } else lines << "MFStartup or MFShutdown entry point missing";
        FreeLibrary(mf);
    }
    const CLSID resampler = {0xf447b69e,0x1884,0x4a7e,{0x80,0x55,0x34,0x6f,0x74,0xd6,0xed,0xb3}};
    ComPtr<IMFTransform> transform;
    auto resamplerHr = CoCreateInstance(resampler,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&transform));
    lines << hrText("Media Foundation audio resampler",resamplerHr);
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    const auto id = QString::fromUtf8(endpointId).toStdWString();
    auto hr = CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,
        CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&enumerator));
    lines << hrText("MMDeviceEnumerator",hr);
    if (FAILED(hr)) return lines.join('\n');
    hr = enumerator->GetDevice(id.c_str(),&device);
    lines << hrText("GetDevice",hr);
    if (FAILED(hr)) return lines.join('\n');
    hr = device->Activate(__uuidof(IAudioClient),CLSCTX_INPROC_SERVER,nullptr,
        reinterpret_cast<void**>(client.GetAddressOf()));
    lines << hrText("IAudioClient Activate",hr);
    if (FAILED(hr)) return lines.join('\n');
    WAVEFORMATEX* mix = nullptr;
    hr = client->GetMixFormat(&mix);
    lines << hrText("GetMixFormat",hr);
    struct MixCleanup { WAVEFORMATEX* ptr; ~MixCleanup(){CoTaskMemFree(ptr);} } cleanup{mix};
    if (FAILED(hr) || !mix) return lines.join('\n');
    lines << QString("Windows mix: %1 Hz, %2 channels, %3 bits, tag 0x%4")
        .arg(mix->nSamplesPerSec).arg(mix->nChannels).arg(mix->wBitsPerSample).arg(mix->wFormatTag,0,16);
    REFERENCE_TIME def=0, minimum=0;
    hr = client->GetDevicePeriod(&def,&minimum);
    lines << hrText("GetDevicePeriod",hr);
    // Match Qt's shared-mode use of the Windows mix format. No render
    // samples are written, and only this verified virtual device is opened.
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,0,1000000,0,mix,nullptr);
    lines << hrText("Initialize(shared, 100ms)",hr);
    if (FAILED(hr)) return lines.join('\n');
    UINT32 frames=0;
    hr = client->GetBufferSize(&frames);
    lines << hrText("GetBufferSize",hr);
    if (FAILED(hr) || frames == 0) return lines.join('\n');
    lines << QString("Buffer frames: %1").arg(frames);
    ComPtr<IAudioRenderClient> renderStream;
    ComPtr<IAudioCaptureClient> captureStream;
    if (render) hr = client->GetService(IID_PPV_ARGS(&renderStream));
    else hr = client->GetService(IID_PPV_ARGS(&captureStream));
    lines << hrText("GetService",hr);
    if (FAILED(hr)) return lines.join('\n');
    // Only the verified virtual cable is opened. For render, queue silence
    // before starting; for capture, count packets without retaining any audio.
    if (render) {
        BYTE* buffer=nullptr;
        hr=renderStream->GetBuffer(frames,&buffer);
        lines << hrText("Render GetBuffer(initial)",hr);
        if (FAILED(hr)) return lines.join('\n');
        hr=renderStream->ReleaseBuffer(frames,AUDCLNT_BUFFERFLAGS_SILENT);
        lines << hrText("Render ReleaseBuffer(initial silence)",hr);
        if (FAILED(hr)) return lines.join('\n');
    }
    hr = client->Start();
    lines << hrText("Start",hr);
    if (FAILED(hr)) return lines.join('\n');
    quint64 transferred=0, packets=0;
    const auto deadline=GetTickCount64()+600;
    while(GetTickCount64()<deadline) {
        if (render) {
            UINT32 padding=0;
            hr=client->GetCurrentPadding(&padding);
            if (FAILED(hr)) { lines << hrText("Render GetCurrentPadding",hr); break; }
            if (padding>frames) { lines << "Invalid render padding"; break; }
            const auto available=frames-padding;
            if (available) {
                BYTE* buffer=nullptr;
                hr=renderStream->GetBuffer(available,&buffer);
                if (FAILED(hr)) { lines << hrText("Render GetBuffer",hr); break; }
                hr=renderStream->ReleaseBuffer(available,AUDCLNT_BUFFERFLAGS_SILENT);
                if (FAILED(hr)) { lines << hrText("Render ReleaseBuffer",hr); break; }
                transferred+=available;
                ++packets;
            }
        } else {
            UINT32 available=0;
            hr=captureStream->GetNextPacketSize(&available);
            if (FAILED(hr)) { lines << hrText("Capture GetNextPacketSize",hr); break; }
            if (available) {
                BYTE* buffer=nullptr;
                UINT32 count=0;
                DWORD flags=0;
                hr=captureStream->GetBuffer(&buffer,&count,&flags,nullptr,nullptr);
                if (FAILED(hr)) { lines << hrText("Capture GetBuffer",hr); break; }
                hr=captureStream->ReleaseBuffer(count);
                if (FAILED(hr)) { lines << hrText("Capture ReleaseBuffer",hr); break; }
                transferred+=count;
                ++packets;
            }
        }
        Sleep(5);
    }
    lines << QString("Native WASAPI %1 frames transferred: %2, packets: %3")
        .arg(render?"render":"capture").arg(transferred).arg(packets);
    lines << hrText("Stop",client->Stop());
    return lines.join('\n');
#else
    Q_UNUSED(endpointId);
    Q_UNUSED(render);
    return "WASAPI diagnostics are Windows-only.";
#endif
}
QString audioEndpointReport() {
    QStringList lines;
#ifdef _WIN32
    const auto describe = [&](const QAudioDevice& device, EDataFlow flow) {
        QString reason;
        const auto kind = classify(device.id(), flow, &reason);
        QString type;
        switch (kind) {
            case Ownership::External: type = "available"; break;
            case Ownership::VbCable: type = "base VB-CABLE"; break;
            case Ownership::OtherVbCable: type = "other VB-CABLE"; break;
            case Ownership::SameRoomVoice: type = "internal virtual device"; break;
            default: type = reason.isEmpty() ? "identity unverified" : reason;
        }
        lines << QString("%1: %2 — %3").arg(flow == eCapture ? "Recording" : "Playback",
                                          device.description(), type);
    };
    for (const auto& d : QMediaDevices::audioInputs()) describe(d, eCapture);
    for (const auto& d : QMediaDevices::audioOutputs()) describe(d, eRender);
    // Qt only lists active endpoints. Enumerate inactive Windows endpoints
    // separately to distinguish genuinely disabled devices from lookup errors.
    ComScope com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator)))) {
        ComPtr<IMMDeviceCollection> collection;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eAll,
                DEVICE_STATE_DISABLED | DEVICE_STATE_UNPLUGGED | DEVICE_STATE_NOTPRESENT, &collection))) {
            UINT count = 0;
            if (SUCCEEDED(collection->GetCount(&count))) {
                for (UINT i = 0; i < count; ++i) {
                    ComPtr<IMMDevice> device;
                    ComPtr<IPropertyStore> properties;
                    DWORD state = 0;
                    if (FAILED(collection->Item(i, &device)) ||
                        FAILED(device->GetState(&state)) ||
                        FAILED(device->OpenPropertyStore(STGM_READ, &properties))) continue;
                    const auto name = QString::fromStdWString(stringProperty(properties.Get(), PKEY_Device_FriendlyName));
                    const auto adapter = QString::fromStdWString(stringProperty(properties.Get(), PKEY_DeviceInterface_FriendlyName));
                    if (!name.contains("VB-Audio", Qt::CaseInsensitive) &&
                        !adapter.contains("VB-Audio", Qt::CaseInsensitive)) continue;
                    lines << QString("%1 — %2").arg(name, state == DEVICE_STATE_DISABLED ? "disabled in Windows" :
                        state == DEVICE_STATE_UNPLUGGED ? "unplugged" : "not present");
                }
            }
        }
    }
#endif
    return lines.isEmpty() ? QString("Windows reported no active audio endpoints.") : lines.join('\n');
}
} // namespace srv
