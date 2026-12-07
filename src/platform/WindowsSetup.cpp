#include "platform/WindowsSetup.hpp"
#include <QCoreApplication>
#include <QSettings>
#include <QDir>
#include <QProcess>
#include <QDesktopServices>
#include <QUrl>
#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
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
bool restartWindows(QString& detail) {
#ifdef _WIN32
 HANDLE token = nullptr;
 if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
     detail = "Windows did not allow SameRoomVoice to request a restart.";
     return false;
 }
 TOKEN_PRIVILEGES privileges{};
 privileges.PrivilegeCount = 1;
 privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
 TOKEN_PRIVILEGES previous{};
 DWORD previousSize = sizeof(previous);
 bool success = false;
 if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &privileges.Privileges[0].Luid)) {
     SetLastError(ERROR_SUCCESS);
     if (AdjustTokenPrivileges(token, FALSE, &privileges, sizeof(previous), &previous, &previousSize) &&
         GetLastError() == ERROR_SUCCESS) {
         success = ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_APPLICATION |
             SHTDN_REASON_MINOR_INSTALLATION | SHTDN_REASON_FLAG_PLANNED) != FALSE;
         AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr);
     }
 }
 CloseHandle(token);
 if (!success) detail = "Windows could not start a restart. Save your work and restart from the Start menu.";
 return success;
#else
 detail = "Restart Windows from the Start menu.";
 return false;
#endif
}
void openPlaybackSettings(){
#ifdef _WIN32
 QProcess::startDetached("control.exe",{"mmsys.cpl",",,0"});
#endif
}
bool openMicrophonePrivacySettings() {
#ifdef _WIN32
 return QDesktopServices::openUrl(QUrl("ms-settings:privacy-microphone"));
#else
 return false;
#endif
}
void openSoundSettings(){
#ifdef _WIN32
 QProcess::startDetached("control.exe",{"mmsys.cpl",",,1"});
#endif
}
}
