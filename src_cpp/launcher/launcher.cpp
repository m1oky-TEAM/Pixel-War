#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr wchar_t kSteamGodotExe[] = L"godot.windows.opt.tools.64.exe";
constexpr wchar_t kCustomGodotCfg[] = L"launcher_godot_path.cfg";
constexpr wchar_t kSplashClassName[] = L"PixelWarLauncherSplashWnd";
constexpr UINT_PTR kSplashTimerId = 1;

// ---------------------------------------------------------------------------
// Utility: UTF-8 <-> UTF-16 & Case-insensitive helpers
// ---------------------------------------------------------------------------
std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return {};
    int wlen = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring out(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), wlen);
    return out;
}

std::string wide_to_utf8(const std::wstring &w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring to_lower_ascii(std::wstring s) {
    for (wchar_t &c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::wstring trim_ws(const std::wstring &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n' || s[a] == L'"')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n' || s[b - 1] == L'"')) --b;
    return s.substr(a, b - a);
}

bool is_existing_file(const fs::path &p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(p, ec);
}

// ---------------------------------------------------------------------------
// Godot 4 Executable Discovery (Steam Registry, VDF, Drives, PATH, Standalone)
// ---------------------------------------------------------------------------
std::wstring find_godot_in_dir(const fs::path &dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return {};

    // Prefer standard names first
    const std::vector<std::wstring> preferred = {
        kSteamGodotExe,
        L"godot4.exe",
        L"godot.exe",
    };
    for (const auto &name : preferred) {
        fs::path cand = dir / name;
        if (is_existing_file(cand)) return cand.wstring();
    }

    // Fallback: standalone Godot_v4*.exe (prefer GUI over _console.exe)
    std::wstring best_gui;
    std::wstring best_console;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring fname = entry.path().filename().wstring();
        std::wstring low = to_lower_ascii(fname);
        if (low.size() < 8 || low.substr(low.size() - 4) != L".exe") continue;
        if (low.find(L"godot") == std::wstring::npos) continue;
        if (low.find(L"v3.") != std::wstring::npos || low.find(L"godot_v3") != std::wstring::npos) continue;
        if (low.find(L"console") != std::wstring::npos) {
            if (best_console.empty() || fname > best_console) best_console = entry.path().wstring();
        } else {
            if (best_gui.empty() || fname > best_gui) best_gui = entry.path().wstring();
        }
    }
    if (!best_gui.empty()) return best_gui;
    return best_console;
}

std::wstring check_steam_root(const fs::path &steam_root) {
    if (steam_root.empty()) return {};
    std::error_code ec;
    fs::path direct = steam_root / L"steamapps" / L"common" / L"Godot Engine" / kSteamGodotExe;
    if (is_existing_file(direct)) return direct.wstring();

    const std::vector<fs::path> vdf_candidates = {
        steam_root / L"steamapps" / L"libraryfolders.vdf",
        steam_root / L"config" / L"libraryfolders.vdf",
    };
    for (const auto &vdf_path : vdf_candidates) {
        if (!is_existing_file(vdf_path)) continue;
        std::ifstream in(vdf_path, std::ios::binary);
        if (!in) continue;
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        try {
            std::regex re("\"path\"\\s+\"([^\"]+)\"");
            for (auto it = std::sregex_iterator(content.begin(), content.end(), re);
                 it != std::sregex_iterator(); ++it) {
                std::string raw = (*it)[1].str();
                std::string normalized;
                normalized.reserve(raw.size());
                for (size_t i = 0; i < raw.size(); ++i) {
                    if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') {
                        normalized.push_back('\\');
                        ++i;
                    } else {
                        normalized.push_back(raw[i]);
                    }
                }
                std::wstring wlib = utf8_to_wide(normalized);
                if (!wlib.empty()) {
                    fs::path cand = fs::path(wlib) / L"steamapps" / L"common" / L"Godot Engine" / kSteamGodotExe;
                    if (is_existing_file(cand)) return cand.wstring();
                }
            }
        } catch (...) {
            // Ignore malformed VDF
        }
    }
    return {};
}

std::wstring read_reg_string(HKEY root, const wchar_t *subkey, const wchar_t *value_name) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) return {};
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD type = 0;
    DWORD bytes = sizeof(buf) - sizeof(wchar_t);
    std::wstring out;
    if (RegQueryValueExW(hkey, value_name, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes) == ERROR_SUCCESS) {
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            out = buf;
            for (wchar_t &c : out) {
                if (c == L'/') c = L'\\';
            }
        }
    }
    RegCloseKey(hkey);
    return out;
}

std::wstring search_in_path(const wchar_t *exe_name) {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD n = SearchPathW(nullptr, exe_name, nullptr, static_cast<DWORD>(std::size(buf)), buf, nullptr);
    if (n > 0 && n < std::size(buf) && is_existing_file(buf)) {
        return std::wstring(buf);
    }
    return {};
}

std::wstring load_saved_godot_path(const fs::path &project_dir) {
    fs::path cfg = project_dir / kCustomGodotCfg;
    if (!is_existing_file(cfg)) return {};
    std::ifstream in(cfg, std::ios::binary);
    if (!in) return {};
    std::string line;
    std::getline(in, line);
    std::wstring p = trim_ws(utf8_to_wide(line));
    if (is_existing_file(p)) return p;
    return {};
}

void save_custom_godot_path(const fs::path &project_dir, const std::wstring &godot_exe) {
    fs::path cfg = project_dir / kCustomGodotCfg;
    std::ofstream out(cfg, std::ios::binary | std::ios::trunc);
    if (out) {
        std::string utf8 = wide_to_utf8(godot_exe);
        out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    }
}

std::wstring find_godot_executable(const fs::path &project_dir) {
    // 1. GODOT_PATH environment variable (file or directory)
    wchar_t env_buf[MAX_PATH * 4] = {};
    if (GetEnvironmentVariableW(L"GODOT_PATH", env_buf, static_cast<DWORD>(std::size(env_buf))) > 0) {
        std::wstring env_val = trim_ws(env_buf);
        if (is_existing_file(env_val)) return env_val;
        std::wstring in_dir = find_godot_in_dir(env_val);
        if (!in_dir.empty()) return in_dir;
    }

    // 2. Saved user selection from launcher_godot_path.cfg
    {
        std::wstring saved = load_saved_godot_path(project_dir);
        if (!saved.empty()) return saved;
    }

    // 3. Bundled portable Godot next to launcher
    {
        std::wstring local = find_godot_in_dir(project_dir);
        if (!local.empty()) return local;
        local = find_godot_in_dir(project_dir / L"godot");
        if (!local.empty()) return local;
    }

    // 4. Steam install paths from Windows Registry + libraryfolders.vdf
    const std::vector<std::wstring> reg_steam_roots = {
        read_reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
        read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath"),
        read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath"),
    };
    for (const auto &root : reg_steam_roots) {
        std::wstring found = check_steam_root(root);
        if (!found.empty()) return found;
    }

    // 5. Common Steam roots & libraries across drives C:..H:
    const wchar_t drives[] = L"CDEFGH";
    for (size_t i = 0; drives[i] != L'\0'; ++i) {
        std::wstring drv(1, drives[i]);
        drv += L":\\";
        const std::vector<fs::path> roots = {
            fs::path(drv + L"Program Files (x86)\\Steam"),
            fs::path(drv + L"Program Files\\Steam"),
            fs::path(drv + L"Steam"),
            fs::path(drv + L"SteamLibrary"),
            fs::path(drv + L"Games\\Steam"),
            fs::path(drv + L"Games\\SteamLibrary"),
        };
        for (const auto &r : roots) {
            std::wstring found = check_steam_root(r);
            if (!found.empty()) return found;
        }
    }

    // 6. System PATH
    const std::vector<const wchar_t *> path_names = {
        kSteamGodotExe,
        L"godot4.exe",
        L"godot.exe",
    };
    for (const wchar_t *name : path_names) {
        std::wstring found = search_in_path(name);
        if (!found.empty()) return found;
    }

    // 7. Common standalone Godot 4 directories
    std::vector<fs::path> standalone_dirs;
    wchar_t local_app[MAX_PATH * 2] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, static_cast<DWORD>(std::size(local_app))) > 0) {
        standalone_dirs.push_back(fs::path(local_app) / L"Programs" / L"Godot");
        standalone_dirs.push_back(fs::path(local_app) / L"Godot");
    }
    wchar_t user_prof[MAX_PATH * 2] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", user_prof, static_cast<DWORD>(std::size(user_prof))) > 0) {
        standalone_dirs.push_back(fs::path(user_prof) / L"scoop" / L"apps" / L"godot" / L"current");
    }
    standalone_dirs.push_back(L"C:\\Program Files\\Godot");
    standalone_dirs.push_back(L"C:\\Godot");
    standalone_dirs.push_back(L"D:\\Godot");
    for (const auto &d : standalone_dirs) {
        std::wstring found = find_godot_in_dir(d);
        if (!found.empty()) return found;
    }

    return {};
}

std::wstring prompt_user_for_godot_exe(const fs::path &project_dir) {
    int ans = MessageBoxW(
        nullptr,
        L"Godot 4 не найден автоматически.\n\n"
        L"Нажмите «Да», чтобы вручную выбрать исполняемый файл Godot 4 (.exe), "
        L"или «Нет» для отмены (установите Godot Engine через Steam или задайте переменную среды GODOT_PATH).",
        L"Pixel-War Launcher",
        MB_YESNO | MB_ICONQUESTION
    );
    if (ans != IDYES) return {};

    wchar_t file_buf[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Godot 4 Executable (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file_buf));
    ofn.lpstrTitle = L"Выберите Godot 4 (godot.windows.opt.tools.64.exe или Godot_v4*.exe)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn) && is_existing_file(file_buf)) {
        std::wstring chosen(file_buf);
        save_custom_godot_path(project_dir, chosen);
        return chosen;
    }
    return {};
}

// ---------------------------------------------------------------------------
// Fast Deterministic Project & Engine Fingerprint (FNV-1a 64-bit, < 5 ms)
// ---------------------------------------------------------------------------
uint64_t fnv1a_bytes(uint64_t h, const void *data, size_t len) {
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

uint64_t fnv1a_u64(uint64_t h, uint64_t v) {
    return fnv1a_bytes(h, &v, sizeof(v));
}

uint64_t fnv1a_wstr(uint64_t h, const std::wstring &s) {
    return fnv1a_bytes(h, s.data(), s.size() * sizeof(wchar_t));
}

bool get_file_stat_u64(const fs::path &p, uint64_t &out_size, uint64_t &out_mtime) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
        out_size = 0;
        out_mtime = 0;
        return false;
    }
    out_size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
    out_mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime;
    return true;
}

uint64_t hash_file_meta(uint64_t h, const std::wstring &tag, const fs::path &p) {
    uint64_t sz = 0, mt = 0;
    get_file_stat_u64(p, sz, mt);
    h = fnv1a_wstr(h, tag);
    h = fnv1a_u64(h, sz);
    h = fnv1a_u64(h, mt);
    return h;
}

uint64_t hash_tree_meta(uint64_t h, const fs::path &root_dir, const std::vector<std::wstring> &exts) {
    std::error_code ec;
    if (!fs::is_directory(root_dir, ec)) return h;
    uint64_t count = 0;
    uint64_t acc_xor = 0;
    uint64_t acc_sum = 0;
    for (auto it = fs::recursive_directory_iterator(root_dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = to_lower_ascii(it->path().extension().wstring());
        bool match = false;
        for (const auto &e : exts) {
            if (ext == e) {
                match = true;
                break;
            }
        }
        if (!match) continue;
        uint64_t sz = 0, mt = 0;
        get_file_stat_u64(it->path(), sz, mt);
        uint64_t fh = 14695981039346656037ULL;
        fh = fnv1a_wstr(fh, to_lower_ascii(it->path().filename().wstring()));
        fh = fnv1a_u64(fh, sz);
        fh = fnv1a_u64(fh, mt);
        acc_xor ^= fh;
        acc_sum += fh;
        ++count;
    }
    h = fnv1a_u64(h, count);
    h = fnv1a_u64(h, acc_xor);
    h = fnv1a_u64(h, acc_sum);
    return h;
}

std::string compute_engine_stamp(const std::wstring &godot_exe) {
    uint64_t h = 14695981039346656037ULL;
    h = fnv1a_wstr(h, to_lower_ascii(godot_exe));
    h = hash_file_meta(h, L"godot_exe", godot_exe);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string compute_project_cache_stamp(const fs::path &project_dir, const std::wstring &godot_exe) {
    uint64_t h = 14695981039346656037ULL;
    const char ver[] = "PW_CACHE_V2";
    h = fnv1a_bytes(h, ver, sizeof(ver) - 1);
    h = fnv1a_wstr(h, to_lower_ascii(godot_exe));
    h = hash_file_meta(h, L"godot", godot_exe);
    h = hash_file_meta(h, L"project", project_dir / L"project.godot");
    h = hash_file_meta(h, L"gdext", project_dir / L"pixelwar_core.gdextension");
    h = hash_file_meta(h, L"dll_rel", project_dir / L"bin" / L"libpixelwar_core.windows.template_release.x86_64.dll");
    h = hash_tree_meta(h, project_dir / L"scripts", {L".gd"});
    h = hash_tree_meta(h, project_dir / L"scenes", {L".tscn", L".tres"});
    h = hash_tree_meta(h, project_dir / L"assets", {L".import", L".tres", L".gdshader"});
    h = hash_tree_meta(h, project_dir / L"data", {L".import"});

    char buf[64];
    std::snprintf(buf, sizeof(buf), "V2|%s|%016llx",
                  compute_engine_stamp(godot_exe).c_str(),
                  static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string read_text_file(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool write_text_file(const fs::path &p, const std::string &content) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

bool is_godot_cache_structurally_valid(const fs::path &project_dir) {
    std::error_code ec;
    fs::path dot_godot = project_dir / L".godot";
    if (!fs::is_directory(dot_godot, ec)) return false;

    // 1. GDExtension list must register pixelwar_core.gdextension
    std::string ext_list = read_text_file(dot_godot / L"extension_list.cfg");
    if (ext_list.find("pixelwar_core.gdextension") == std::string::npos) return false;

    // 2. Global script class_name cache must exist and contain core UI classes
    std::string class_cache = read_text_file(dot_godot / L"global_script_class_cache.cfg");
    if (class_cache.size() < 128) return false;
    if (class_cache.find("MainMenuLobby") == std::string::npos ||
        class_cache.find("WorldMapController") == std::string::npos ||
        class_cache.find("DesignTokens") == std::string::npos) {
        return false;
    }

    // 3. Imported resource directory must exist and be non-empty
    fs::path imported_dir = dot_godot / L"imported";
    if (!fs::is_directory(imported_dir, ec)) return false;
    auto it = fs::directory_iterator(imported_dir, ec);
    if (ec || it == fs::directory_iterator()) return false;

    return true;
}

bool is_cache_up_to_date(const fs::path &project_dir, const std::string &expected_stamp) {
    if (!is_godot_cache_structurally_valid(project_dir)) return false;
    std::string stored = read_text_file(project_dir / L".godot" / L".pw_launcher_stamp");
    return stored == expected_stamp;
}

bool engine_changed_since_last_stamp(const fs::path &project_dir, const std::wstring &godot_exe) {
    std::string stored = read_text_file(project_dir / L".godot" / L".pw_launcher_stamp");
    if (stored.empty()) return false;
    std::string prefix = "V2|" + compute_engine_stamp(godot_exe) + "|";
    return stored.rfind(prefix, 0) != 0;
}

// ---------------------------------------------------------------------------
// Clean Dark Digital HQ Native Win32 Splash Window (shown ONLY during --import)
// ---------------------------------------------------------------------------
struct SplashState {
    std::wstring status_text = L"Подготовка кэша и модулей Godot 4...";
    std::wstring detail_text = L"Первый запуск или обновление файлов — обычно занимает 5-15 секунд";
    int anim_phase = 0;
    HFONT title_font = nullptr;
    HFONT body_font = nullptr;
    HFONT sub_font = nullptr;
};

LRESULT CALLBACK splash_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto *st = reinterpret_cast<SplashState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_TIMER:
            if (st) {
                st->anim_phase = (st->anim_phase + 6) % 420;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);

            // Double-buffer to eliminate flicker
            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

            // Dark tactical background (#0E1117)
            HBRUSH bg = CreateSolidBrush(RGB(14, 17, 23));
            FillRect(mem_dc, &rc, bg);
            DeleteObject(bg);

            // Subtle 1px slate frame (#283242)
            HBRUSH border = CreateSolidBrush(RGB(40, 50, 66));
            FrameRect(mem_dc, &rc, border);
            DeleteObject(border);

            // Top accent strip (#38BDF8)
            RECT accent_rc{1, 1, rc.right - 1, 4};
            HBRUSH acc = CreateSolidBrush(RGB(56, 189, 248));
            FillRect(mem_dc, &accent_rc, acc);
            DeleteObject(acc);

            SetBkMode(mem_dc, TRANSPARENT);

            // Title: PIXEL-WAR
            if (st && st->title_font) SelectObject(mem_dc, st->title_font);
            SetTextColor(mem_dc, RGB(236, 242, 248));
            RECT title_rc{22, 18, rc.right - 22, 46};
            DrawTextW(mem_dc, L"PIXEL-WAR", -1, &title_rc, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

            // Status line
            if (st && st->body_font) SelectObject(mem_dc, st->body_font);
            SetTextColor(mem_dc, RGB(147, 197, 253));
            RECT status_rc{22, 50, rc.right - 22, 72};
            if (st) {
                DrawTextW(mem_dc, st->status_text.c_str(), -1, &status_rc, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            }

            // Detail line
            if (st && st->sub_font) SelectObject(mem_dc, st->sub_font);
            SetTextColor(mem_dc, RGB(139, 152, 170));
            RECT detail_rc{22, 74, rc.right - 22, 94};
            if (st) {
                DrawTextW(mem_dc, st->detail_text.c_str(), -1, &detail_rc, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            }

            // Animated tactical progress bar track
            RECT track_rc{22, 106, rc.right - 22, 114};
            HBRUSH track_br = CreateSolidBrush(RGB(26, 33, 45));
            FillRect(mem_dc, &track_rc, track_br);
            DeleteObject(track_br);

            int track_w = track_rc.right - track_rc.left;
            int bar_w = 110;
            int phase = st ? st->anim_phase : 0;
            int pos = (phase * (track_w + bar_w)) / 420 - bar_w;
            RECT bar_rc{
                std::max(track_rc.left, track_rc.left + pos),
                track_rc.top,
                std::min(track_rc.right, track_rc.left + pos + bar_w),
                track_rc.bottom
            };
            if (bar_rc.right > bar_rc.left) {
                HBRUSH bar_br = CreateSolidBrush(RGB(56, 189, 248));
                FillRect(mem_dc, &bar_rc, bar_br);
                DeleteObject(bar_br);
            }

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

class SplashWindow {
public:
    SplashWindow() = default;
    ~SplashWindow() { close(); }

    void open(HINSTANCE hinst, const std::wstring &status, const std::wstring &detail) {
        state_.status_text = status;
        state_.detail_text = detail;

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = splash_wnd_proc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
        wc.lpszClassName = kSplashClassName;
        RegisterClassExW(&wc);

        const int w = 468;
        const int h = 136;
        int sx = GetSystemMetrics(SM_CXSCREEN);
        int sy = GetSystemMetrics(SM_CYSCREEN);
        int x = (sx - w) / 2;
        int y = (sy - h) / 2;

        state_.title_font = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        state_.body_font = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        state_.sub_font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        hwnd_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            kSplashClassName,
            L"Pixel-War",
            WS_POPUP | WS_VISIBLE,
            x, y, w, h,
            nullptr, nullptr, hinst, nullptr
        );
        if (hwnd_) {
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state_));
            SetTimer(hwnd_, kSplashTimerId, 33, nullptr);
            ShowWindow(hwnd_, SW_SHOW);
            UpdateWindow(hwnd_);
        }
    }

    void set_status(const std::wstring &status, const std::wstring &detail) {
        state_.status_text = status;
        state_.detail_text = detail;
        if (hwnd_) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            UpdateWindow(hwnd_);
        }
    }

    void pump_messages() {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void close() {
        if (hwnd_) {
            KillTimer(hwnd_, kSplashTimerId);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        if (state_.title_font) { DeleteObject(state_.title_font); state_.title_font = nullptr; }
        if (state_.body_font) { DeleteObject(state_.body_font); state_.body_font = nullptr; }
        if (state_.sub_font) { DeleteObject(state_.sub_font); state_.sub_font = nullptr; }
    }

private:
    HWND hwnd_ = nullptr;
    SplashState state_;
};

// ---------------------------------------------------------------------------
// Headless --import runner (pumps Splash UI while Godot imports assets & GDExt)
// ---------------------------------------------------------------------------
bool run_godot_import(
    const std::wstring &godot_exe,
    const fs::path &project_dir,
    SplashWindow *splash,
    DWORD &out_exit_code
) {
    out_exit_code = 0;
    std::wstring cmd = L"\"" + godot_exe + L"\" --headless --path \"" + project_dir.wstring() + L"\" --import";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(
        godot_exe.c_str(),
        mutable_cmd.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        project_dir.c_str(),
        &si,
        &pi
    );
    if (!ok) {
        out_exit_code = GetLastError();
        return false;
    }

    constexpr DWORD kMaxImportWaitMs = 180000; // 3 min generous ceiling for slow HDDs
    DWORD start_tick = GetTickCount();
    bool timed_out = false;
    for (;;) {
        DWORD wait_res = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 40, QS_ALLINPUT);
        if (wait_res == WAIT_OBJECT_0) {
            break;
        }
        if (splash) {
            splash->pump_messages();
        }
        if (GetTickCount() - start_tick > kMaxImportWaitMs) {
            TerminateProcess(pi.hProcess, 124);
            timed_out = true;
            break;
        }
    }

    GetExitCodeProcess(pi.hProcess, &out_exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return !timed_out;
}

void remove_stale_cache_metadata(const fs::path &dot_godot) {
    std::error_code ec;
    fs::remove(dot_godot / L"extension_list.cfg", ec);
    fs::remove(dot_godot / L"global_script_class_cache.cfg", ec);
    fs::remove(dot_godot / L"uid_cache.bin", ec);
    fs::remove_all(dot_godot / L"shader_cache", ec);
}

bool ensure_project_cache_ready(
    HINSTANCE hinst,
    const std::wstring &godot_exe,
    const fs::path &project_dir,
    bool silent_mode,
    bool force_clean
) {
    const std::string expected_stamp = compute_project_cache_stamp(project_dir, godot_exe);
    if (!force_clean && is_cache_up_to_date(project_dir, expected_stamp)) {
        return true;
    }

    // Per-project mutex prevents concurrent double-clicks from corrupting .godot/
    uint64_t dir_hash = fnv1a_wstr(14695981039346656037ULL, to_lower_ascii(project_dir.wstring()));
    wchar_t mutex_name[96];
    std::swprintf(mutex_name, std::size(mutex_name), L"Local\\PixelWarCacheSync_%016llx",
                  static_cast<unsigned long long>(dir_hash));
    HANDLE hmutex = CreateMutexW(nullptr, FALSE, mutex_name);
    if (hmutex) {
        WaitForSingleObject(hmutex, 180000);
    }

    auto release_mutex = [&]() {
        if (hmutex) {
            ReleaseMutex(hmutex);
            CloseHandle(hmutex);
            hmutex = nullptr;
        }
    };

    // Re-check in case a parallel launcher invocation just finished importing
    if (!force_clean && is_cache_up_to_date(project_dir, expected_stamp)) {
        release_mutex();
        return true;
    }

    std::error_code ec;
    fs::path dot_godot = project_dir / L".godot";
    bool had_dot_godot = fs::exists(dot_godot, ec);
    bool engine_changed = engine_changed_since_last_stamp(project_dir, godot_exe);

    SplashWindow splash;
    if (!silent_mode) {
        if (!had_dot_godot) {
            splash.open(
                hinst,
                L"Первичная подготовка кэша и ресурсов Godot 4...",
                L"Выполняется один раз после скачивания (обычно 5-15 секунд)"
            );
        } else {
            splash.open(
                hinst,
                L"Синхронизация кэша после обновления игры...",
                L"Обновляются классы, ресурсы и нативный модуль C++20"
            );
        }
    }

    // Full clean wipe when forced or when Godot executable/version changed
    if (force_clean || engine_changed) {
        fs::remove_all(dot_godot, ec);
    } else if (had_dot_godot) {
        // Clear volatile metadata caches so Godot regenerates extension_list.cfg & class_name cache cleanly
        remove_stale_cache_metadata(dot_godot);
    }

    DWORD import_exit = 0;
    run_godot_import(godot_exe, project_dir, silent_mode ? nullptr : &splash, import_exit);

    // Self-heal retry: if .godot/ is still incomplete (e.g. corrupted cache), wipe .godot/ completely and retry once
    if (!is_godot_cache_structurally_valid(project_dir)) {
        if (!silent_mode) {
            splash.set_status(
                L"Пересборка кэша Godot 4 с нуля...",
                L"Обнаружен неполный кэш — выполняется автоматическое восстановление"
            );
        }
        fs::remove_all(dot_godot, ec);
        run_godot_import(godot_exe, project_dir, silent_mode ? nullptr : &splash, import_exit);
    }

    bool ok = is_godot_cache_structurally_valid(project_dir);
    if (ok) {
        // Recompute stamp AFTER --import because Godot may update .import timestamps during import
        const std::string post_import_stamp = compute_project_cache_stamp(project_dir, godot_exe);
        write_text_file(dot_godot / L".pw_launcher_stamp", post_import_stamp);
    }

    splash.close();
    release_mutex();

    if (!ok && !silent_mode) {
        std::wstring msg =
            L"Не удалось подготовить кэш Godot 4 (--import завершился с кодом " +
            std::to_wstring(import_exit) + L").\n\n"
            L"Используемый Godot:\n" + godot_exe + L"\n\n"
            L"Убедитесь, что установлен Godot 4.5+ (64-bit) и папка проекта доступна для записи.";
        MessageBoxW(nullptr, msg.c_str(), L"Pixel-War Launcher", MB_OK | MB_ICONERROR);
    }
    return ok;
}

std::wstring strip_launcher_flags(const std::wstring &raw, bool &out_force_clean) {
    out_force_clean = false;
    std::wstring out;
    std::wistringstream iss(raw);
    std::wstring tok;
    while (iss >> tok) {
        std::wstring low = to_lower_ascii(tok);
        if (low == L"--clean-cache" || low == L"--force-reimport") {
            out_force_clean = true;
            continue;
        }
        if (!out.empty()) out += L" ";
        out += tok;
    }
    return out;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    wchar_t self_path[MAX_PATH * 4] = {};
    DWORD len = GetModuleFileNameW(nullptr, self_path, static_cast<DWORD>(std::size(self_path)));
    if (len == 0) {
        return 1;
    }
    fs::path project_dir = fs::path(self_path).parent_path();

    std::wstring raw_args = lpCmdLine ? std::wstring(lpCmdLine) : std::wstring();
    bool force_clean = false;
    std::wstring extra_args = strip_launcher_flags(raw_args, force_clean);
    const bool is_automated =
        extra_args.find(L"--headless") != std::wstring::npos ||
        extra_args.find(L"--quit") != std::wstring::npos ||
        extra_args.find(L"--script") != std::wstring::npos;

    // 1. Pre-flight check: verify core files & native C++20 DLL exist
    const fs::path proj_file = project_dir / L"project.godot";
    const fs::path gdext_file = project_dir / L"pixelwar_core.gdextension";
    const fs::path dll_file = project_dir / L"bin" / L"libpixelwar_core.windows.template_release.x86_64.dll";
    if (!is_existing_file(proj_file) || !is_existing_file(gdext_file) || !is_existing_file(dll_file)) {
        if (!is_automated) {
            std::wstring missing = L"Не найдены обязательные файлы игры в папке:\n" + project_dir.wstring() + L"\n\n";
            if (!is_existing_file(proj_file)) missing += L"- project.godot\n";
            if (!is_existing_file(gdext_file)) missing += L"- pixelwar_core.gdextension\n";
            if (!is_existing_file(dll_file)) {
                missing += L"- bin\\libpixelwar_core.windows.template_release.x86_64.dll (возможно, файл был заблокирован антивирусом)\n";
            }
            missing += L"\nСкачайте проект целиком или восстановите файлы через git pull.";
            MessageBoxW(nullptr, missing.c_str(), L"Pixel-War Launcher", MB_OK | MB_ICONERROR);
        }
        return 4;
    }

    // 2. Locate Godot 4 executable
    std::wstring godot_exe = find_godot_executable(project_dir);
    if (godot_exe.empty() && !is_automated) {
        godot_exe = prompt_user_for_godot_exe(project_dir);
    }
    if (godot_exe.empty()) {
        if (!is_automated) {
            MessageBoxW(
                nullptr,
                L"Godot 4 (godot.windows.opt.tools.64.exe) не найден.\n"
                L"Установите Godot Engine через Steam или задайте переменную среды GODOT_PATH.",
                L"Pixel-War Launcher",
                MB_OK | MB_ICONERROR
            );
        }
        return 2;
    }

    // 3. Guarantee .godot/ cache (extension_list.cfg, global_script_class_cache.cfg, imported/)
    //    is present and up to date BEFORE launching the game (eliminates black screen on clean clones & updates!)
    if (!ensure_project_cache_ready(hInstance, godot_exe, project_dir, is_automated, force_clean)) {
        return 5;
    }

    // 4. Launch Pixel-War in Godot 4
    std::wstring cmd_line = L"\"" + godot_exe + L"\" --path \"" + project_dir.wstring() + L"\"";
    if (!extra_args.empty()) {
        cmd_line += L" ";
        cmd_line += extra_args;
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
        if (!is_automated) {
            MessageBoxW(
                nullptr,
                L"Не удалось запустить процесс Godot 4 через CreateProcessW.",
                L"Pixel-War Launcher",
                MB_OK | MB_ICONERROR
            );
        }
        return 3;
    }

    DWORD exit_code = 0;
    if (is_automated) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &exit_code);
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exit_code);
}
