#include "platform/WindowsSetup.hpp"
#include <QCoreApplication>
#include <QSettings>
#include <QDir>
#include <QProcess>
#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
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
std::wstring findCapture(IMMDeviceEnumerator* en,const QString& name){ComPtr<IMMDeviceCollection> coll;if(FAILED(en->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE,&coll)))return {};UINT count=0;coll->GetCount(&count);std::wstring result;unsigned matches=0;for(UINT i=0;i<count;i++){ComPtr<IMMDevice> d;ComPtr<IPropertyStore> p;if(FAILED(coll->Item(i,&d))||FAILED(d->OpenPropertyStore(STGM_READ,&p)))continue;PROPVARIANT v;PropVariantInit(&v);if(SUCCEEDED(p->GetValue(PKEY_Device_FriendlyName,&v))&&v.vt==VT_LPWSTR&&QString::fromWCharArray(v.pwszVal)==name){LPWSTR id=nullptr;if(SUCCEEDED(d->GetId(&id))){result=id;CoTaskMemFree(id);++matches;}}PropVariantClear(&v);}return matches==1?result:std::wstring{};}
bool verify(IMMDeviceEnumerator* en,const std::wstring& id){for(ERole role:{eConsole,eMultimedia,eCommunications}){ComPtr<IMMDevice> d;LPWSTR current=nullptr;if(FAILED(en->GetDefaultAudioEndpoint(eCapture,role,&d))||FAILED(d->GetId(&current)))return false;bool same=id==current;CoTaskMemFree(current);if(!same)return false;}return true;}
}
#endif
namespace srv {
QByteArray protectSecret(const QString& secret){
#ifdef _WIN32
 QByteArray b=secret.toUtf8();DATA_BLOB in{static_cast<DWORD>(b.size()),reinterpret_cast<BYTE*>(b.data())},out{};QByteArray result;if(CryptProtectData(&in,L"SameRoomVoice room",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){result=QByteArray(reinterpret_cast<char*>(out.pbData),out.cbData);LocalFree(out.pbData);}SecureZeroMemory(b.data(),b.size());return result;
#else
 Q_UNUSED(secret);return {};
#endif
}
QString unprotectSecret(const QByteArray& secret){
#ifdef _WIN32
 if(secret.isEmpty())return {};DATA_BLOB in{static_cast<DWORD>(secret.size()),reinterpret_cast<BYTE*>(const_cast<char*>(secret.constData()))},out{};if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return {};QString result=QString::fromUtf8(reinterpret_cast<char*>(out.pbData),out.cbData);SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);return result;
#else
 Q_UNUSED(secret);return {};
#endif
}
bool setStartup(bool enabled){
#ifdef _WIN32
 QSettings run("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",QSettings::NativeFormat);if(enabled)run.setValue("SameRoomVoice","\""+QDir::toNativeSeparators(QCoreApplication::applicationFilePath())+"\"");else run.remove("SameRoomVoice");run.sync();return run.status()==QSettings::NoError;
#else
 Q_UNUSED(enabled);return false;
#endif
}
bool isDefaultCapture(const QString& endpointName){
#ifdef _WIN32
 ComScope com;ComPtr<IMMDeviceEnumerator> en;if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&en))))return false;auto id=findCapture(en.Get(),endpointName);return !id.empty()&&verify(en.Get(),id);
#else
 Q_UNUSED(endpointName);return false;
#endif
}
bool configureDefaultCapture(const QString& endpointName,QString& detail){
#ifdef _WIN32
 ComScope com;ComPtr<IMMDeviceEnumerator> en;ComPtr<IPolicyConfigSRV> pc;if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&en)))){detail="Could not enumerate Windows endpoints.";return false;}auto id=findCapture(en.Get(),endpointName);if(id.empty()){detail="Select a unique virtual cable recording endpoint.";return false;}if(FAILED(CoCreateInstance(policyClsid,nullptr,CLSCTX_ALL,IID_PPV_ARGS(&pc)))){detail="Automatic endpoint configuration unavailable; use Windows Sound settings.";return false;}for(ERole role:{eConsole,eMultimedia,eCommunications})if(FAILED(pc->SetDefaultEndpoint(id.c_str(),role))){detail="Could not set every Windows role. Verify in Sound settings.";return false;}if(!verify(en.Get(),id)){detail="Windows did not confirm all default roles.";return false;}detail="Virtual recording endpoint set for all three Windows roles.";return true;
#else
 Q_UNUSED(endpointName);detail="Default-device configuration is only implemented on Windows.";return false;
#endif
}
void openSoundSettings(){
#ifdef _WIN32
 QProcess::startDetached("control.exe",{"mmsys.cpl",",,1"});
#endif
}
}
