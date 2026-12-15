#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static std::wstring find_godot_executable() {
    const std::wstring exe_name = L"godot.windows.opt.tools.64.exe";
    const std::vector<std::wstring> direct_paths = {
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Godot Engine\\" + exe_name,
        L"C:\\Program Files\\Steam\\steamapps\\common\\Godot Engine\\" + exe_name,
        L"D:\\SteamLibrary\\steamapps\\common\\Godot Engine\\" + exe_name,
        L"E:\\SteamLibrary\\steamapps\\common\\Godot Engine\\" + exe_name,
    };

    for (const auto &p : direct_paths) {
        std::error_code ec;
        if (fs::exists(p, ec)) {
            return p;
        }
    }

    // Parse Steam libraryfolders.vdf to discover Steam libraries on any drive
    const fs::path vdf_path = L"C:\\Program Files (x86)\\Steam\\steamapps\\libraryfolders.vdf";
    std::error_code ec;
    if (fs::exists(vdf_path, ec)) {
        std::ifstream in(vdf_path);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::regex re("\"path\"\\s+\"([^\"]+)\"");
        for (auto it = std::sregex_iterator(content.begin(), content.end(), re);
             it != std::sregex_iterator(); ++it) {
            std::string raw = (*it)[1].str();
            std::string normalized;
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') {
                    normalized.push_back('\\');
                    ++i;
                } else {
                    normalized.push_back(raw[i]);
                }
            }
            int wlen = MultiByteToWideChar(CP_UTF8, 0, normalized.c_str(), -1, nullptr, 0);
            if (wlen > 1) {
                std::wstring wlib(static_cast<size_t>(wlen - 1), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, normalized.c_str(), -1, wlib.data(), wlen);
                fs::path cand = fs::path(wlib) / L"steamapps" / L"common" / L"Godot Engine" / exe_name;
                if (fs::exists(cand, ec)) {
                    return cand.wstring();
                }
            }
        }
    }

    // Fallback: check GODOT_PATH environment variable
    wchar_t env_buf[MAX_PATH * 4] = {};
    if (GetEnvironmentVariableW(L"GODOT_PATH", env_buf, static_cast<DWORD>(std::size(env_buf))) > 0) {
        if (fs::exists(env_buf, ec)) {
            return std::wstring(env_buf);
        }
    }

    return {};
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    wchar_t self_path[MAX_PATH * 4] = {};
    DWORD len = GetModuleFileNameW(nullptr, self_path, static_cast<DWORD>(std::size(self_path)));
    if (len == 0) {
        return 1;
    }
    fs::path project_dir = fs::path(self_path).parent_path();

    std::wstring godot_exe = find_godot_executable();
    if (godot_exe.empty()) {
        MessageBoxW(
            nullptr,
            L"Godot 4 (godot.windows.opt.tools.64.exe) не найден.\n"
            L"Установите Godot Engine через Steam или задайте переменную среды GODOT_PATH.",
            L"Pixel-War Launcher",
            MB_OK | MB_ICONERROR
        );
        return 2;
    }

    std::wstring cmd_line = L"\"" + godot_exe + L"\" --path \"" + project_dir.wstring() + L"\"";
    if (lpCmdLine != nullptr && *lpCmdLine != L'\0') {
        cmd_line += L" ";
        cmd_line += lpCmdLine;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = static_cast<WORD>(nCmdShow);

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmd_line.begin(), cmd_line.end());
    mutable_cmd.push_back(L'\0');

    BOOL ok = CreateProcessW(
        godot_exe.c_str(),
        mutable_cmd.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        project_dir.c_str(),
        &si,
        &pi
    );

    if (!ok) {
        MessageBoxW(
            nullptr,
            L"Не удалось запустить процесс Godot 4 через CreateProcessW.",
            L"Pixel-War Launcher",
            MB_OK | MB_ICONERROR
        );
        return 3;
    }

    // If caller passed --headless or --quit, wait and propagate exit code for automated tests
    std::wstring extra_args = lpCmdLine ? std::wstring(lpCmdLine) : std::wstring();
    DWORD exit_code = 0;
    if (extra_args.find(L"--headless") != std::wstring::npos ||
        extra_args.find(L"--quit") != std::wstring::npos) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &exit_code);
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exit_code);
}
