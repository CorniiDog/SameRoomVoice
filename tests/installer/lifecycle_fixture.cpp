// Inert user-mode stand-in. Never touches SetupAPI, audio endpoints or real driver state.
#include <filesystem>
#include <fstream>
#include <string_view>

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--restore-defaults") return 0;
    if (argc != 4) return 2;
    const std::wstring_view operation(argv[1]);
    const std::filesystem::path journal(argv[3]);
    if (operation == L"install") {
        if (std::filesystem::exists(journal)) return 3;
        std::ofstream file(journal);
        file << "fixture-only";
        return file ? 0 : 4;
    }
    if (operation == L"repair") return std::filesystem::exists(journal) ? 0 : 5;
    if (operation == L"remove") return std::filesystem::remove(journal) ? 0 : 6;
    return 7;
}
