#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <newdev.h>
#include <tlhelp32.h>
#include <winternl.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;

constexpr wchar_t hardwareId[] = L"ROOT\\SAMEROOMVOICE";
constexpr wchar_t hardwareIds[] = L"ROOT\\SAMEROOMVOICE\0";
constexpr wchar_t infName[] = L"SameRoomVoiceAudio.inf";
constexpr wchar_t applicationName[] = L"SameRoomVoice.exe";
// GUID_DEVCLASS_MEDIA, explicitly scoped to the product's expected setup class.
constexpr GUID mediaClass{0x4d36e96c, 0xe325, 0x11ce,
    {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};

[[noreturn]] void fail(const char* operation, DWORD error = GetLastError()) {
    throw std::runtime_error(std::string(operation) + ": Windows error " + std::to_string(error));
}

struct DeviceSet {
    HDEVINFO handle;
    explicit DeviceSet(HDEVINFO value) : handle(value) {
        if (handle == INVALID_HANDLE_VALUE) {
            fail("Open device information set");
        }
    }
    ~DeviceSet() { SetupDiDestroyDeviceInfoList(handle); }
    DeviceSet(const DeviceSet&) = delete;
    DeviceSet& operator=(const DeviceSet&) = delete;
};

bool testSigningEnabled() {
    using Query = NTSTATUS (NTAPI*)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);
    const auto module = GetModuleHandleW(L"ntdll.dll");
    if (!module) return false;
    const auto query = reinterpret_cast<Query>(GetProcAddress(module, "NtQuerySystemInformation"));
    if (!query) return false;
    struct CodeIntegrityInfo { ULONG length; ULONG options; } info{sizeof(CodeIntegrityInfo), 0};
    constexpr auto codeIntegrityClass = static_cast<SYSTEM_INFORMATION_CLASS>(103);
    constexpr ULONG testSigningFlag = 0x02;
    return query(codeIntegrityClass, &info, sizeof(info), nullptr) >= 0 &&
        (info.options & testSigningFlag) != 0;
}

bool applicationRunning() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        fail("Enumerate processes");
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    BOOL more = Process32FirstW(snapshot, &entry);
    if (!more) {
        const auto error = GetLastError();
        CloseHandle(snapshot);
        fail("Read process list", error);
    }
    bool running = false;
    do {
        if (_wcsicmp(entry.szExeFile, applicationName) == 0) {
            running = true;
            break;
        }
        more = Process32NextW(snapshot, &entry);
    } while (more);
    const auto error = GetLastError();
    CloseHandle(snapshot);
    if (!running && error != ERROR_NO_MORE_FILES) {
        fail("Read process list", error);
    }
    return running;
}

bool hasOwnedHardwareId(HDEVINFO devices, SP_DEVINFO_DATA& device) {
    std::array<wchar_t, 4096> buffer{};
    DWORD type = 0;
    DWORD bytes = 0;
    if (!SetupDiGetDeviceRegistryPropertyW(devices, &device, SPDRP_HARDWAREID,
            &type, reinterpret_cast<PBYTE>(buffer.data()),
            static_cast<DWORD>(sizeof(buffer)), &bytes)) {
        if (GetLastError() == ERROR_INVALID_DATA) {
            return false;
        }
        fail("Read hardware IDs");
    }
    if (type != REG_MULTI_SZ || bytes % sizeof(wchar_t) != 0 || bytes > sizeof(buffer)) {
        throw std::runtime_error("Invalid hardware ID property");
    }
    const auto length = bytes / sizeof(wchar_t);
    for (size_t start = 0; start < length && buffer[start] != L'\0';) {
        const auto end = std::find(buffer.begin() + start, buffer.begin() + length, L'\0');
        if (end == buffer.begin() + length) {
            throw std::runtime_error("Unterminated hardware ID property");
        }
        const std::wstring_view id(buffer.data() + start, end - (buffer.begin() + start));
        if (_wcsicmp(std::wstring(id).c_str(), hardwareId) == 0) {
            return true;
        }
        start = static_cast<size_t>(end - buffer.begin()) + 1;
    }
    return false;
}

// Enumerate non-present instances as well; never install a duplicate root device.
std::vector<std::wstring> ownedDevices() {
    DeviceSet devices(SetupDiGetClassDevsW(&mediaClass, nullptr, nullptr, 0));
    std::vector<std::wstring> result;
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof(device);
        if (!SetupDiEnumDeviceInfo(devices.handle, index, &device)) {
            if (GetLastError() == ERROR_NO_MORE_ITEMS) {
                break;
            }
            fail("Enumerate media devices");
        }
        if (!hasOwnedHardwareId(devices.handle, device)) {
            continue;
        }
        std::array<wchar_t, MAX_DEVICE_ID_LEN> instance{};
        if (!SetupDiGetDeviceInstanceIdW(devices.handle, &device, instance.data(),
                static_cast<DWORD>(instance.size()), nullptr)) {
            fail("Read owned device instance ID");
        }
        if (_wcsnicmp(instance.data(), L"ROOT\\", 5) != 0) {
            throw std::runtime_error("Unexpected non-root SRV device; refusing modification");
        }
        result.emplace_back(instance.data());
    }
    return result;
}

bool removeOwnedDevices() {
    bool reboot = false;
    for (const auto& instance : ownedDevices()) {
        DeviceSet devices(SetupDiCreateDeviceInfoList(&mediaClass, nullptr));
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof(device);
        if (!SetupDiOpenDeviceInfoW(devices.handle, instance.c_str(), nullptr, 0, &device) ||
                !hasOwnedHardwareId(devices.handle, device)) {
            fail("Revalidate owned device");
        }
        BOOL needReboot = FALSE;
        if (!DiUninstallDevice(nullptr, devices.handle, &device, 0, &needReboot)) {
            fail("Remove owned device");
        }
        reboot = reboot || needReboot;
    }
    return reboot;
}

bool validPublishedName(const std::wstring& name) {
    if (!name.starts_with(L"oem") || !name.ends_with(L".inf") || name.size() <= 7) {
        return false;
    }
    return std::all_of(name.begin() + 3, name.end() - 4,
        [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; });
}

fs::path windowsInf(const std::wstring& published) {
    std::array<wchar_t, MAX_PATH> windows{};
    const auto n = GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
    if (!n || n >= windows.size()) {
        fail("Find Windows directory");
    }
    return fs::path(windows.data()) / L"INF" / published;
}

bool identicalInf(const fs::path& a, const fs::path& b) {
    std::ifstream first(a, std::ios::binary);
    std::ifstream second(b, std::ios::binary);
    if (!first || !second || fs::file_size(a) == 0 || fs::file_size(a) != fs::file_size(b)) {
        return false;
    }
    return std::equal(std::istreambuf_iterator<char>(first), std::istreambuf_iterator<char>(),
        std::istreambuf_iterator<char>(second), std::istreambuf_iterator<char>());
}

void writeJournal(const fs::path& journal, const std::wstring& published) {
    std::ofstream out(journal, std::ios::binary | std::ios::trunc);
    for (const auto ch : published) {
        out.put(static_cast<char>(ch));
    }
    out.close();
    if (!out) {
        throw std::runtime_error("Could not save owned INF journal");
    }
}

std::wstring readJournal(const fs::path& journal) {
    if (!fs::is_regular_file(journal) || fs::file_size(journal) > 64) {
        throw std::runtime_error("Missing or invalid INF ownership journal");
    }
    std::ifstream in(journal, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::wstring name(bytes.begin(), bytes.end());
    if (!validPublishedName(name)) {
        throw std::runtime_error("Invalid published INF name in journal");
    }
    return name;
}

bool uninstall(const fs::path& inf, const fs::path& journal) {
    const auto published = readJournal(journal);
    const auto staged = windowsInf(published);
    if (!fs::exists(staged)) {
        if (!ownedDevices().empty()) {
            throw std::runtime_error("Owned device exists without its journaled INF; manual recovery required");
        }
        fs::remove(journal);
        return false;
    }
    if (!identicalInf(inf, staged)) {
        throw std::runtime_error("Journaled INF does not match packaged INF; refusing deletion");
    }
    const bool reboot = removeOwnedDevices();
    if (!SetupUninstallOEMInfW(published.c_str(), 0, nullptr)) {
        fail("Remove owned driver package (not forced)");
    }
    fs::remove(journal);
    return reboot;
}

void registerRootDevice(const wchar_t* className) {
    DeviceSet devices(SetupDiCreateDeviceInfoList(&mediaClass, nullptr));
    SP_DEVINFO_DATA device{};
    device.cbSize = sizeof(device);
    if (!SetupDiCreateDeviceInfoW(devices.handle, className, &mediaClass,
            L"SameRoomVoice virtual audio", nullptr, DICD_GENERATE_ID, &device)) {
        fail("Create native audio device");
    }
    if (!SetupDiSetDeviceRegistryPropertyW(devices.handle, &device, SPDRP_HARDWAREID,
            reinterpret_cast<const BYTE*>(hardwareIds), sizeof(hardwareIds)) ||
            !SetupDiCallClassInstaller(DIF_REGISTERDEVICE, devices.handle, &device)) {
        fail("Register native audio device");
    }
}

bool repair(const fs::path& inf, const fs::path& journal) {
    const auto published = readJournal(journal);
    if (!identicalInf(inf, windowsInf(published))) {
        throw std::runtime_error("Repair requires the exact installed driver package");
    }
    const auto devices = ownedDevices();
    if (devices.size() > 1) {
        throw std::runtime_error("Multiple owned device instances; manual recovery required");
    }
    if (devices.empty()) {
        GUID guid{};
        std::array<wchar_t, MAX_CLASS_NAME_LEN> name{};
        if (!SetupDiGetINFClassW(inf.c_str(), &guid, name.data(),
                static_cast<DWORD>(name.size()), nullptr) || !IsEqualGUID(guid, mediaClass)) {
            throw std::runtime_error("Expected MEDIA-class native INF");
        }
        registerRootDevice(name.data());
    }
    BOOL reboot = FALSE;
    // FORCE applies only to driver selection for the exact SRV hardware ID.
    // It is never used to remove a package or bypass signature enforcement.
    if (!UpdateDriverForPlugAndPlayDevicesW(nullptr, hardwareId, inf.c_str(),
            INSTALLFLAG_FORCE | INSTALLFLAG_NONINTERACTIVE, &reboot)) {
        fail("Repair owned native driver");
    }
    if (ownedDevices().size() != 1) {
        throw std::runtime_error("Unexpected native device count after repair");
    }
    return reboot != FALSE;
}

bool install(const fs::path& inf, const fs::path& journal) {
    if (fs::exists(journal) || !ownedDevices().empty()) {
        throw std::runtime_error("An SRV device or installation journal already exists; uninstall first");
    }

    GUID guid{};
    std::array<wchar_t, MAX_CLASS_NAME_LEN> name{};
    if (!SetupDiGetINFClassW(inf.c_str(), &guid, name.data(),
            static_cast<DWORD>(name.size()), nullptr)) {
        fail("Read driver INF class");
    }
    if (!IsEqualGUID(guid, mediaClass)) {
        throw std::runtime_error("Expected MEDIA-class native audio driver");
    }

    std::array<wchar_t, MAX_PATH * 2> destination{};
    wchar_t* filename = nullptr;
    // Do not reuse or take ownership of a package already in the Driver Store.
    if (!SetupCopyOEMInfW(inf.c_str(), nullptr, SPOST_PATH, SP_COPY_NOOVERWRITE,
            destination.data(), static_cast<DWORD>(destination.size()), nullptr, &filename)) {
        fail("Stage signed driver package");
    }
    const std::wstring published = fs::path(destination.data()).filename().wstring();
    if (!validPublishedName(published)) {
        throw std::runtime_error("Unexpected published INF name; manual recovery required");
    }

    try {
        writeJournal(journal, published);
        registerRootDevice(name.data());
        BOOL reboot = FALSE;
        if (!UpdateDriverForPlugAndPlayDevicesW(nullptr, hardwareId, inf.c_str(),
                INSTALLFLAG_NONINTERACTIVE, &reboot)) {
            fail("Install native audio device driver");
        }
        if (ownedDevices().size() != 1) {
            throw std::runtime_error("Unexpected number of native audio devices");
        }
        return reboot != FALSE;
    } catch (...) {
        try {
            if (fs::exists(journal)) {
                uninstall(inf, journal);
            } else if (!SetupUninstallOEMInfW(published.c_str(), 0, nullptr)) {
                fail("Roll back staged package");
            }
        } catch (const std::exception& error) {
            std::cerr << "Rollback failed: " << error.what() << '\n';
        }
        throw;
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"check-test-mode") {
            return testSigningEnabled() ? 0 : 1;
        }
        if (argc != 4) {
            std::cerr << "Usage: srv_driver_setup install|repair|remove <INF> <journal>\n";
            return 2;
        }
        const auto inf = fs::absolute(argv[2]);
        const auto journal = fs::absolute(argv[3]);
        if (inf.filename() != infName || !fs::is_regular_file(inf)) {
            throw std::runtime_error("Expected the bundled SameRoomVoiceAudio.inf");
        }
        if (applicationRunning()) {
            throw std::runtime_error("Exit SameRoomVoice in every signed-in session before servicing");
        }
        const std::wstring_view command(argv[1]);
        bool reboot = false;
        if (command == L"install") {
            reboot = install(inf, journal);
        } else if (command == L"repair") {
            reboot = repair(inf, journal);
        } else if (command == L"remove") {
            reboot = uninstall(inf, journal);
        } else {
            return 2;
        }
        return reboot ? 3010 : 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
