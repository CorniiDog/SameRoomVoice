#include "platform/WindowsSetup.hpp"
#include "platform/windows/NativeEndpoints.hpp"
#include "platform/windows/DefaultRolePolicy.hpp"
#include <QSettings>
#include <QVariant>
#include <QDateTime>
#include <QStringList>
#include <cstdlib>
#include <array>
#ifdef _WIN32
#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <string>
using Microsoft::WRL::ComPtr;
namespace {
struct ComScope {HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);~ComScope(){if(SUCCEEDED(hr))CoUninitialize();}};
// Unofficial Windows PolicyConfig COM interface; may cease working on Windows updates.
// Slots preceding SetDefaultEndpoint are retained for binary layout only, never called.
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfigSRV: IUnknown {
 virtual HRESULT STDMETHODCALLTYPE GetMixFormat()=0;
 virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat()=0;
 virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat()=0;
 virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat()=0;
 virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod()=0;
 virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod()=0;
 virtual HRESULT STDMETHODCALLTYPE GetShareMode()=0;
 virtual HRESULT STDMETHODCALLTYPE SetShareMode()=0;
 virtual HRESULT STDMETHODCALLTYPE GetPropertyValue()=0;
 virtual HRESULT STDMETHODCALLTYPE SetPropertyValue()=0;
 virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR,ERole)=0;
 virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility()=0;
};
const CLSID policyClsid={0x870af99c,0x171d,0x4f9e,{0xaf,0x0d,0xe6,0x3d,0xf4,0x0c,0x2b,0xc9}};
std::wstring findCapture(IMMDeviceEnumerator* en, const QByteArray& endpointId) {
    if (!srv::isOwnedEndpoint(endpointId)) return {};
    const auto id = QString::fromUtf8(endpointId).toStdWString();
    ComPtr<IMMDevice> device;
    ComPtr<IMMEndpoint> endpoint;
    EDataFlow flow = eAll;
    if (FAILED(en->GetDevice(id.c_str(), &device)) ||
        FAILED(device.As(&endpoint)) ||
        FAILED(endpoint->GetDataFlow(&flow)) || flow != eCapture) return {};
    return id;
}
bool verify(IMMDeviceEnumerator* en,const std::wstring& id){for(ERole role:{eConsole,eMultimedia,eCommunications}){ComPtr<IMMDevice> d;LPWSTR current=nullptr;if(FAILED(en->GetDefaultAudioEndpoint(eCapture,role,&d))||FAILED(d->GetId(&current)))return false;bool same=id==current;CoTaskMemFree(current);if(!same)return false;}return true;}
}

namespace {
constexpr std::array<ERole, 3> captureRoles{eConsole, eMultimedia, eCommunications};
constexpr auto journalKey = "defaultCapture/journal";
constexpr auto resumeKey = "defaultCapture/resume";
constexpr auto playbackKey = "vbCablePlaybackSetup";
constexpr qint64 snapshotLifetime = 24LL * 60 * 60 * 1000;
qint64 bootEstimate() {
    return QDateTime::currentMSecsSinceEpoch() - static_cast<qint64>(GetTickCount64());
}
bool activeRender(IMMDeviceEnumerator* devices, const QByteArray& id) {
    if (id.isEmpty() || id.size() > 4096 || id.contains('\0')) return false;
    ComPtr<IMMDevice> device;
    ComPtr<IMMEndpoint> endpoint;
    DWORD state = 0;
    EDataFlow flow = eAll;
    const auto wide = QString::fromUtf8(id).toStdWString();
    return SUCCEEDED(devices->GetDevice(wide.c_str(), &device)) &&
        SUCCEEDED(device.As(&endpoint)) && SUCCEEDED(endpoint->GetDataFlow(&flow)) &&
        flow == eRender && SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE;
}
QString renderName(IMMDeviceEnumerator* devices, const QByteArray& id) {
    ComPtr<IMMDevice> device;
    ComPtr<IPropertyStore> properties;
    const auto wide = QString::fromUtf8(id).toStdWString();
    if (id.isEmpty() || FAILED(devices->GetDevice(wide.c_str(), &device)) ||
        FAILED(device->OpenPropertyStore(STGM_READ, &properties))) return "previous playback device";
    PROPVARIANT value;
    PropVariantInit(&value);
    QString name = "previous playback device";
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) &&
        value.vt == VT_LPWSTR && value.pwszVal) name = QString::fromWCharArray(value.pwszVal);
    PropVariantClear(&value);
    return name;
}

QByteArray currentId(IMMDeviceEnumerator* devices, ERole role, EDataFlow flow = eCapture) {
    ComPtr<IMMDevice> device;
    LPWSTR id = nullptr;
    if (FAILED(devices->GetDefaultAudioEndpoint(flow, role, &device)) ||
        FAILED(device->GetId(&id)) || !id) return {};
    const auto result = QString::fromWCharArray(id).toUtf8();
    CoTaskMemFree(id);
    return result;
}

bool setRole(IMMDeviceEnumerator* devices, IPolicyConfigSRV* policy,
             ERole role, const QByteArray& id, EDataFlow flow = eCapture) {
    return SUCCEEDED(policy->SetDefaultEndpoint(QString::fromUtf8(id).toStdWString().c_str(), role)) &&
        currentId(devices, role, flow) == id;
}

bool validJournal(const QVariantList& journal) {
    if (journal.size() != 4) return false;
    for (const auto& value : journal) {
        const auto id = value.toByteArray();
        if (id.isEmpty() || id.size() > 4096 || id.contains('\0')) return false;
    }
    return journal[0] != journal[1] && journal[0] != journal[2] && journal[0] != journal[3];
}

bool restoreRoles(IMMDeviceEnumerator* devices, IPolicyConfigSRV* policy,
                  QSettings& settings, const QVariantList& journal, QString& detail) {
    const auto target = journal[0].toByteArray();
    bool complete = true;
    for (size_t i = 0; i < captureRoles.size(); ++i) {
        const auto role = captureRoles[i];
        const auto current = currentId(devices, role);
        const auto previous = journal[i+1].toByteArray();
        const auto action = srv::planRoleRestore(!current.isEmpty(), current == target,
            !findCapture(devices, target).empty(), srv::isExternalCaptureEndpoint(previous));
        if (action == srv::RestoreAction::KeepCurrent) continue;
        if (action == srv::RestoreAction::ManualRecovery ||
            currentId(devices, role) != target || !setRole(devices, policy, role, previous)) {
            complete = false;
        }
    }
    if (complete) settings.remove(journalKey);
    settings.sync();
    complete = complete && settings.status() == QSettings::NoError;
    detail = complete ? "Previous recording defaults restored where applicable." :
        "Some recording defaults could not be restored. Select a microphone in Windows Sound settings.";
    return complete;
}

bool applyRoles(IMMDeviceEnumerator* devices, IPolicyConfigSRV* policy,
                QSettings& settings, const QVariantList& journal, QString& detail) {
    const auto target = journal[0].toByteArray();
    settings.setValue(journalKey, journal);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        detail = "Could not save previous recording defaults; no changes made.";
        return false;
    }
    bool success = true;
    for (size_t i = 0; i < captureRoles.size(); ++i) {
        const auto role = captureRoles[i];
        const auto current = currentId(devices, role);
        if (current == target) continue;
        if (current != journal[i+1].toByteArray() || !setRole(devices, policy, role, target)) {
            success = false;
            break;
        }
    }
    if (success) success = verify(devices, QString::fromUtf8(target).toStdWString());
    if (success) {
        settings.setValue(resumeKey, journal);
        settings.sync();
        success = settings.status() == QSettings::NoError;
    }
    if (!success) {
        QString recovery;
        restoreRoles(devices, policy, settings, journal, recovery);
        detail = "Could not confirm all recording defaults. " + recovery;
        return false;
    }
    detail = "SameRoomVoice set as default for all three recording roles.";
    return true;
}
}
#endif

namespace srv {
void clearPlaybackSetupSnapshot() {
#ifdef _WIN32
    QSettings settings;
    settings.setFallbacksEnabled(false);
    settings.remove(playbackKey);
    settings.sync();
#endif
}
bool rememberPlaybackBeforeCableSetup(QString& detail) {
#ifdef _WIN32
    QSettings settings;
    settings.setFallbacksEnabled(false);
    ComScope com;
    ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_ALL, IID_PPV_ARGS(&devices)))) {
        detail = "Could not read your current Windows playback defaults. No installation was started.";
        return false;
    }
    QVariantList snapshot{QDateTime::currentMSecsSinceEpoch(), bootEstimate()};
    for (auto role : captureRoles) {
        const auto id = currentId(devices.Get(), role, eRender);
        if (!activeRender(devices.Get(), id) || isVbCableRenderEndpoint(id)) {
            detail = "Could not save a valid previous playback device for every Windows role. "
                     "Choose your playback device in Windows or uncheck playback preservation.";
            return false;
        }
        snapshot.append(id);
    }
    settings.setValue(playbackKey, snapshot);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        detail = "Could not save your playback defaults. No installation was started.";
        return false;
    }
    return true;
#else
    detail = "Playback preservation is Windows-only.";
    return false;
#endif
}
bool restorePlaybackAfterCableSetup(QString& detail, bool afterReboot) {
    detail.clear();
#ifdef _WIN32
    QSettings settings;
    settings.setFallbacksEnabled(false);
    if (!settings.contains(playbackKey)) return true;
    const auto snapshot = settings.value(playbackKey).toList();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (snapshot.size() != 5 || now < snapshot[0].toLongLong() ||
        now - snapshot[0].toLongLong() > snapshotLifetime) {
        clearPlaybackSetupSnapshot();
        return true;
    }
    if (afterReboot && std::llabs(bootEstimate() - snapshot[1].toLongLong()) < 120000)
        return true;
    ComScope com;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IPolicyConfigSRV> policy;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_ALL, IID_PPV_ARGS(&devices)))) {
        detail = "Could not read Windows playback defaults. Open Playback settings to choose your speakers.";
        if (afterReboot) clearPlaybackSetupSnapshot();
        return false;
    }
    QStringList failed;
    std::array<QByteArray, 3> expected{};
    for (size_t i = 0; i < captureRoles.size(); ++i) {
        const auto role = captureRoles[i];
        const auto previous = snapshot[i+2].toByteArray();
        const auto current = currentId(devices.Get(), role, eRender);
        const auto action = planPlaybackRestore(!current.isEmpty(), current == previous,
            isVbCableRenderEndpoint(current), activeRender(devices.Get(), previous) &&
            !isVbCableRenderEndpoint(previous));
        if (action == RestoreAction::KeepCurrent) continue;
        if (action == RestoreAction::ManualRecovery) {
            failed << renderName(devices.Get(), previous);
            continue;
        }
        if (!policy && FAILED(CoCreateInstance(policyClsid, nullptr,
                CLSCTX_ALL, IID_PPV_ARGS(&policy)))) {
            failed << renderName(devices.Get(), previous);
            continue;
        }
        if (currentId(devices.Get(), role, eRender) != current) continue;
        if (!setRole(devices.Get(), policy.Get(), role, previous, eRender))
            failed << renderName(devices.Get(), previous);
        else expected[i] = previous;
    }
    for (size_t i = 0; i < expected.size(); ++i)
        if (!expected[i].isEmpty() && currentId(devices.Get(), captureRoles[i], eRender) != expected[i])
            failed << renderName(devices.Get(), expected[i]);
    if (afterReboot) clearPlaybackSetupSnapshot();
    if (!failed.isEmpty()) {
        failed.removeDuplicates();
        detail = "Could not restore all previous playback defaults. Select " + failed.join(", ") +
                 " in Windows Playback settings.";
        return false;
    }
    detail = "Previous playback defaults kept or restored where VB-CABLE replaced them.";
    return true;
#else
    Q_UNUSED(afterReboot);
    return true;
#endif
}
bool isDefaultCapture(const QByteArray& endpointId){
#ifdef _WIN32
 ComScope com;ComPtr<IMMDeviceEnumerator> en;if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&en))))return false;auto id=findCapture(en.Get(),endpointId);return !id.empty()&&verify(en.Get(),id);
#else
 Q_UNUSED(endpointId);return false;
#endif
}

bool restoreDefaultCapture(QString& detail, bool forgetPreference) {
#ifdef _WIN32
    QSettings settings;
    settings.setFallbacksEnabled(false);
    if (settings.contains(journalKey)) {
        const auto journal = settings.value(journalKey).toList();
        ComScope com;
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IPolicyConfigSRV> policy;
        if (!validJournal(journal) ||
            FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
            FAILED(CoCreateInstance(policyClsid, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy)))) {
            detail = "Could not verify saved recording defaults. Use Windows Sound settings.";
            return false;
        }
        if (!restoreRoles(devices.Get(), policy.Get(), settings, journal, detail)) return false;
    } else {
        detail = "No recorded default changes for this Windows account.";
    }
    if (forgetPreference) settings.remove(resumeKey);
    settings.sync();
    return settings.status() == QSettings::NoError;
#else
    Q_UNUSED(forgetPreference);
    detail = "Recording default restoration is Windows-only.";
    return false;
#endif
}

bool configureDefaultCapture(const QByteArray& endpointId, QString& detail) {
#ifdef _WIN32
    QSettings settings;
    settings.setFallbacksEnabled(false);
    ComScope com;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IPolicyConfigSRV> policy;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
        findCapture(devices.Get(), endpointId).empty() ||
        FAILED(CoCreateInstance(policyClsid, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy)))) {
        detail = "Native recording endpoint or Windows audio policy unavailable. Use Sound settings.";
        return false;
    }
    const bool active = settings.contains(journalKey);
    const auto old = settings.value(journalKey).toList();
    if (active && (!validJournal(old) ||
        (old[0].toByteArray() != endpointId && !restoreRoles(devices.Get(), policy.Get(), settings, old, detail)))) {
        detail = "Previous recording defaults require recovery before reconfiguration.";
        return false;
    }
    QVariantList journal{endpointId};
    for (size_t i = 0; i < captureRoles.size(); ++i) {
        auto id = currentId(devices.Get(), captureRoles[i]);
        if (id == endpointId && active && old[0].toByteArray() == endpointId) id = old[i+1].toByteArray();
        if (!isExternalCaptureEndpoint(id)) {
            detail = "Cannot save a valid previous microphone for every role. Choose physical defaults first.";
            return false;
        }
        journal.append(id);
    }
    return applyRoles(devices.Get(), policy.Get(), settings, journal, detail);
#else
    Q_UNUSED(endpointId);
    detail = "Recording default configuration is Windows-only.";
    return false;
#endif
}

bool resumeDefaultCapture(const QByteArray& endpointId, QString& detail) {
#ifdef _WIN32
    QSettings settings;
    settings.setFallbacksEnabled(false);
    if (!settings.contains(resumeKey)) return true;
    const auto journal = settings.value(resumeKey).toList();
    const bool active = settings.contains(journalKey);
    ComScope com;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IPolicyConfigSRV> policy;
    if (!validJournal(journal) || journal[0].toByteArray() != endpointId ||
        (active && settings.value(journalKey).toList() != journal) ||
        FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
        findCapture(devices.Get(), endpointId).empty() ||
        FAILED(CoCreateInstance(policyClsid, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy)))) {
        detail = "Saved microphone preference could not be verified. No defaults changed.";
        return false;
    }
    for (size_t i = 0; i < captureRoles.size(); ++i) {
        const auto current = currentId(devices.Get(), captureRoles[i]);
        const auto prior = journal[i+1].toByteArray();
        if (!isExternalCaptureEndpoint(prior) ||
            !mayResumeRole(!current.isEmpty(), current == prior, current == endpointId, active)) {
            detail = "Recording defaults changed. Select your microphone again to reconfigure.";
            return false;
        }
    }
    return applyRoles(devices.Get(), policy.Get(), settings, journal, detail);
#else
    Q_UNUSED(endpointId);
    detail = "Recording default configuration is Windows-only.";
    return false;
#endif
}
} // namespace srv
