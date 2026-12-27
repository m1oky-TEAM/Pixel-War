#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "launcher_json.h"
#include "launcher_net.h"
#include "launcher_zip.h"

namespace fs = std::filesystem;

namespace {

constexpr wchar_t kWndClassName[] = L"PixelWarDigitalHQLaucherWnd";
constexpr wchar_t kSteamGodotExe[] = L"godot.windows.opt.tools.64.exe";
constexpr wchar_t kLauncherVersion[] = L"2.0.0";
constexpr char kLauncherVersionUtf8[] = "2.0.0";

constexpr UINT WM_APP_TRAY = WM_APP + 10;
constexpr UINT WM_APP_UI_SYNC = WM_APP + 11;
constexpr UINT WM_APP_JOB_DONE = WM_APP + 12;
constexpr UINT_PTR kAnimTimerId = 1;
constexpr UINT kTrayIconId = 1001;

// Tray menu command IDs
constexpr UINT kTrayCmdOpen = 2001;
constexpr UINT kTrayCmdStatus = 2002;
constexpr UINT kTrayCmdCancel = 2003;
constexpr UINT kTrayCmdExit = 2004;

// ---------------------------------------------------------------------------
// Palette: Digital HQ ("Цифровой штаб") — Graphite + Amber, 0-2px radii
// ---------------------------------------------------------------------------
constexpr COLORREF COL_BG_DARK      = RGB(14, 17, 23);   // #0E1117
constexpr COLORREF COL_BG_PANEL     = RGB(22, 27, 34);   // #161B22
constexpr COLORREF COL_BG_CARD      = RGB(28, 34, 44);   // #1C222C
constexpr COLORREF COL_BG_HOVER     = RGB(38, 46, 58);   // #262E3A
constexpr COLORREF COL_BORDER       = RGB(48, 56, 70);   // #303846
constexpr COLORREF COL_BORDER_HI    = RGB(74, 86, 106);
constexpr COLORREF COL_AMBER        = RGB(245, 158, 11); // #F59E0B
constexpr COLORREF COL_AMBER_HOVER  = RGB(251, 182, 46);
constexpr COLORREF COL_AMBER_DARK   = RGB(180, 106, 6);
constexpr COLORREF COL_GREEN        = RGB(34, 197, 94);  // #22C55E
constexpr COLORREF COL_RED          = RGB(239, 68, 68);  // #EF4444
constexpr COLORREF COL_BLUE         = RGB(56, 189, 248); // #38BDF8
constexpr COLORREF COL_TEXT_PRI     = RGB(236, 242, 248);
constexpr COLORREF COL_TEXT_SEC     = RGB(148, 163, 184);
constexpr COLORREF COL_TEXT_MUTED   = RGB(100, 116, 139);
constexpr COLORREF COL_TEXT_DARK    = RGB(14, 17, 23);

enum class PipelineStage {
    Idle = 0,
    Analyze = 1,
    Download = 2,
    Verify = 3,
    Extract = 4,
    Done = 5,
    Error = 6,
};

enum class CtaMode {
    Play,
    Update,
    Retry,
    Busy,
    Launching,
};

struct NewsItem {
    std::wstring date;
    std::wstring tag;
    std::wstring title;
    std::wstring summary;
};

struct ManifestFileEntry {
    std::string rel_path;
    std::string url;
    std::string sha256;
    uint64_t size = 0;
    std::string component; // "native", "game_pck", "files"
};

struct ManifestData {
    bool loaded = false;
    bool from_network = false;
    std::string version = "1.0.0";
    std::string build_label = "Цифровой штаб";
    std::string news_url;

    // Split components
    std::string engine_version;
    std::string engine_url;
    std::string engine_sha256;
    uint64_t engine_size = 0;
    std::string engine_exe_relpath = "godot.windows.opt.tools.64.exe";

    std::string game_pck_relpath;
    std::string game_pck_url;
    std::string game_pck_sha256;
    uint64_t game_pck_size = 0;

    std::string launcher_version;
    std::string launcher_url;
    std::string launcher_sha256;
    uint64_t launcher_size = 0;

    std::vector<ManifestFileEntry> files;
    std::vector<NewsItem> news;
};

struct LauncherSettings {
    std::wstring install_dir;
    std::string renderer = "vulkan";    // "vulkan", "opengl3", "compatibility"
    std::string window_mode = "windowed"; // "windowed", "fullscreen", "borderless"
    std::string language = "ru";
    bool auto_check_updates = true;
    std::string custom_manifest_url;
};

struct CliOptions {
    std::wstring install_dir_override;
    std::string manifest_url_override;
    std::wstring capture_ui_path;
    bool force_offline = false;
    bool auto_sync_exit = false;
    bool verify_files_on_start = false;
    bool test_minimize_tray = false;
    bool no_launch = false;
    bool force_reimport = false;
};

// ---------------------------------------------------------------------------
// String, Path & Logging Helpers
// ---------------------------------------------------------------------------
std::wstring utf8_w(const std::string &s) { return pw_net::utf8_to_wide(s); }
std::string wide_u8(const std::wstring &w) { return pw_net::wide_to_utf8(w); }

std::wstring to_lower_w(std::wstring s) {
    for (wchar_t &c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::wstring trim_w(const std::wstring &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n' || s[a] == L'"')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n' || s[b - 1] == L'"')) --b;
    return s.substr(a, b - a);
}

bool file_exists_regular(const fs::path &p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(p, ec);
}

uint64_t get_file_size_u64(const fs::path &p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return 0;
    uint64_t sz = fs::file_size(p, ec);
    return ec ? 0 : sz;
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

std::string read_file_str(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool write_file_atomic(const fs::path &target, const std::string &data) {
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    fs::path tmp = target;
    tmp += L".tmp_" + std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out.good()) return false;
    }
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool is_placeholder_url(const std::string &url) {
    if (url.empty()) return true;
    if (url.find("YOUR_RELEASE_URL") != std::string::npos ||
        url.find("<YOUR_") != std::string::npos ||
        url.find("example.invalid") != std::string::npos) {
        return true;
    }
    return url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0;
}

bool is_safe_manifest_relpath(const std::string &rel, fs::path &out_rel) {
    return pw_zip::sanitize_relative_path(rel, out_rel);
}

std::wstring format_mb(uint64_t bytes) {
    wchar_t buf[64];
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb < 0.1 && bytes > 0) {
        std::swprintf(buf, std::size(buf), L"%.1f КБ", static_cast<double>(bytes) / 1024.0);
    } else {
        std::swprintf(buf, std::size(buf), L"%.1f МБ", mb);
    }
    return buf;
}

std::wstring format_eta(double sec) {
    if (sec <= 0.5 || sec > 360000.0) return L"--:--";
    int s = static_cast<int>(std::round(sec));
    int m = s / 60;
    int r = s % 60;
    wchar_t buf[32];
    if (m >= 60) {
        std::swprintf(buf, std::size(buf), L"%dч %02dм", m / 60, m % 60);
    } else {
        std::swprintf(buf, std::size(buf), L"%02d:%02d", m, r);
    }
    return buf;
}

std::mutex g_log_mtx;
fs::path g_log_path;

void log_line(const std::string &msg) {
    std::lock_guard<std::mutex> lk(g_log_mtx);
    if (g_log_path.empty()) return;
    std::error_code ec;
    fs::create_directories(g_log_path.parent_path(), ec);
    std::ofstream out(g_log_path, std::ios::binary | std::ios::app);
    if (!out) return;
    std::time_t now = std::time(nullptr);
    std::tm tmv{};
    localtime_s(&tmv, &now);
    char ts[32];
    std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tmv);
    out << "[" << ts << "] " << msg << "\n";
}

// ---------------------------------------------------------------------------
// Godot Discovery & Cache Fingerprint Helpers (offline / Steam / local runtime)
// ---------------------------------------------------------------------------
std::wstring find_godot_in_dir(const fs::path &dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return {};
    const std::vector<std::wstring> preferred = {
        kSteamGodotExe,
        L"godot4.exe",
        L"godot.exe",
    };
    for (const auto &name : preferred) {
        fs::path cand = dir / name;
        if (file_exists_regular(cand)) return cand.wstring();
    }
    std::wstring best_gui, best_con;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring fname = entry.path().filename().wstring();
        std::wstring low = to_lower_w(fname);
        if (low.size() < 8 || low.substr(low.size() - 4) != L".exe") continue;
        if (low.find(L"godot") == std::wstring::npos) continue;
        if (low.find(L"v3.") != std::wstring::npos) continue;
        if (low.find(L"console") != std::wstring::npos) {
            if (best_con.empty() || fname > best_con) best_con = entry.path().wstring();
        } else {
            if (best_gui.empty() || fname > best_gui) best_gui = entry.path().wstring();
        }
    }
    return !best_gui.empty() ? best_gui : best_con;
}

std::wstring read_reg_string(HKEY root, const wchar_t *subkey, const wchar_t *val) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) return {};
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD type = 0, bytes = sizeof(buf) - sizeof(wchar_t);
    std::wstring out;
    if (RegQueryValueExW(hkey, val, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes) == ERROR_SUCCESS) {
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            out = buf;
            for (wchar_t &c : out) if (c == L'/') c = L'\\';
        }
    }
    RegCloseKey(hkey);
    return out;
}

std::wstring check_steam_root(const fs::path &steam_root) {
    if (steam_root.empty()) return {};
    fs::path direct = steam_root / L"steamapps" / L"common" / L"Godot Engine" / kSteamGodotExe;
    if (file_exists_regular(direct)) return direct.wstring();
    const std::vector<fs::path> vdfs = {
        steam_root / L"steamapps" / L"libraryfolders.vdf",
        steam_root / L"config" / L"libraryfolders.vdf",
    };
    for (const auto &vdf : vdfs) {
        if (!file_exists_regular(vdf)) continue;
        std::string content = read_file_str(vdf);
        try {
            std::regex re("\"path\"\\s+\"([^\"]+)\"");
            for (auto it = std::sregex_iterator(content.begin(), content.end(), re);
                 it != std::sregex_iterator(); ++it) {
                std::string raw = (*it)[1].str();
                std::string norm;
                for (size_t i = 0; i < raw.size(); ++i) {
                    if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') { norm.push_back('\\'); ++i; }
                    else norm.push_back(raw[i]);
                }
                fs::path cand = fs::path(utf8_w(norm)) / L"steamapps" / L"common" / L"Godot Engine" / kSteamGodotExe;
                if (file_exists_regular(cand)) return cand.wstring();
            }
        } catch (...) {}
    }
    return {};
}

std::wstring find_local_runtime_godot(const fs::path &install_dir, const std::string &exe_relpath) {
    fs::path rt_dir = install_dir / L"runtime" / L"godot";
    if (!exe_relpath.empty()) {
        fs::path rel;
        if (is_safe_manifest_relpath(exe_relpath, rel)) {
            fs::path exact = rt_dir / rel;
            if (file_exists_regular(exact)) return exact.wstring();
        }
    }
    std::wstring in_rt = find_godot_in_dir(rt_dir);
    if (!in_rt.empty()) return in_rt;
    // Also check one nested folder level (some Godot zips extract a top subfolder)
    std::error_code ec;
    if (fs::is_directory(rt_dir, ec)) {
        for (const auto &ent : fs::directory_iterator(rt_dir, ec)) {
            if (ent.is_directory(ec)) {
                std::wstring sub = find_godot_in_dir(ent.path());
                if (!sub.empty()) return sub;
            }
        }
    }
    return {};
}

std::wstring find_system_godot_fallback(const fs::path &install_dir) {
    // 1. GODOT_PATH env var
    wchar_t env_buf[MAX_PATH * 4] = {};
    if (GetEnvironmentVariableW(L"GODOT_PATH", env_buf, static_cast<DWORD>(std::size(env_buf))) > 0) {
        std::wstring ev = trim_w(env_buf);
        if (file_exists_regular(ev)) return ev;
        std::wstring d = find_godot_in_dir(ev);
        if (!d.empty()) return d;
    }
    // 2. Local folders next to install_dir
    for (const fs::path &cand_dir : {install_dir / L"godot", install_dir}) {
        std::wstring d = find_godot_in_dir(cand_dir);
        if (!d.empty()) return d;
    }
    // 3. Steam registry & common library paths
    for (const auto &root : {
        read_reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
        read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath"),
        read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath"),
    }) {
        std::wstring found = check_steam_root(root);
        if (!found.empty()) return found;
    }
    const wchar_t drives[] = L"CDEFGH";
    for (size_t i = 0; drives[i] != L'\0'; ++i) {
        std::wstring drv(1, drives[i]);
        drv += L":\\";
        for (const auto &sub : {L"Program Files (x86)\\Steam", L"Program Files\\Steam", L"Steam", L"SteamLibrary", L"Games\\Steam"}) {
            std::wstring found = check_steam_root(fs::path(drv + sub));
            if (!found.empty()) return found;
        }
    }
    // 4. PATH
    for (const wchar_t *nm : {kSteamGodotExe, L"godot4.exe", L"godot.exe"}) {
        wchar_t buf[MAX_PATH * 4] = {};
        DWORD n = SearchPathW(nullptr, nm, nullptr, static_cast<DWORD>(std::size(buf)), buf, nullptr);
        if (n > 0 && n < std::size(buf) && file_exists_regular(buf)) return buf;
    }
    return {};
}

uint64_t fnv1a_bytes(uint64_t h, const void *data, size_t len) {
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < len; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}
uint64_t fnv1a_u64(uint64_t h, uint64_t v) { return fnv1a_bytes(h, &v, sizeof(v)); }
uint64_t fnv1a_wstr(uint64_t h, const std::wstring &s) { return fnv1a_bytes(h, s.data(), s.size() * sizeof(wchar_t)); }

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
    uint64_t cnt = 0, ax = 0, as = 0;
    for (auto it = fs::recursive_directory_iterator(root_dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = to_lower_w(it->path().extension().wstring());
        if (std::find(exts.begin(), exts.end(), ext) == exts.end()) continue;
        uint64_t sz = 0, mt = 0;
        get_file_stat_u64(it->path(), sz, mt);
        uint64_t fh = 14695981039346656037ULL;
        fh = fnv1a_wstr(fh, to_lower_w(it->path().filename().wstring()));
        fh = fnv1a_u64(fh, sz);
        fh = fnv1a_u64(fh, mt);
        ax ^= fh; as += fh; ++cnt;
    }
    return fnv1a_u64(fnv1a_u64(fnv1a_u64(h, cnt), ax), as);
}

std::string compute_project_cache_stamp(const fs::path &project_dir, const std::wstring &godot_exe) {
    uint64_t h = 14695981039346656037ULL;
    const char ver[] = "PW_CACHE_V3";
    h = fnv1a_bytes(h, ver, sizeof(ver) - 1);
    h = fnv1a_wstr(h, to_lower_w(godot_exe));
    h = hash_file_meta(h, L"godot", godot_exe);
    h = hash_file_meta(h, L"project", project_dir / L"project.godot");
    h = hash_file_meta(h, L"gdext", project_dir / L"pixelwar_core.gdextension");
    h = hash_file_meta(h, L"dll_rel", project_dir / L"bin" / L"libpixelwar_core.windows.template_release.x86_64.dll");
    h = hash_tree_meta(h, project_dir / L"scripts", {L".gd"});
    h = hash_tree_meta(h, project_dir / L"scenes", {L".tscn", L".tres"});
    h = hash_tree_meta(h, project_dir / L"assets", {L".import", L".tres", L".gdshader"});
    h = hash_tree_meta(h, project_dir / L"data", {L".import"});
    char buf[48];
    std::snprintf(buf, sizeof(buf), "V3|%016llx", static_cast<unsigned long long>(h));
    return buf;
}

bool is_godot_cache_valid(const fs::path &project_dir) {
    std::error_code ec;
    fs::path dot_godot = project_dir / L".godot";
    if (!fs::is_directory(dot_godot, ec)) return false;
    std::string ext = read_file_str(dot_godot / L"extension_list.cfg");
    if (ext.find("pixelwar_core.gdextension") == std::string::npos) return false;
    std::string cls = read_file_str(dot_godot / L"global_script_class_cache.cfg");
    if (cls.size() < 128 || cls.find("MainMenuLobby") == std::string::npos) return false;
    fs::path imp = dot_godot / L"imported";
    if (!fs::is_directory(imp, ec)) return false;
    auto it = fs::directory_iterator(imp, ec);
    return !ec && it != fs::directory_iterator();
}

// ---------------------------------------------------------------------------
// Manifest & Settings Parsing
// ---------------------------------------------------------------------------
std::vector<NewsItem> default_offline_news() {
    return {
        {L"2026-12-27", L"ЛАУНЧЕР", L"Новый центр обновлений Цифровой штаб",
         L"Автозагрузка движка Godot 4, проверка целостности SHA-256, сворачивание в трей и быстрый старт без зависаний."},
        {L"2026-12-27", L"ГЕЙМПЛЕЙ", L"Умный геополитический ИИ и случайный seed",
         L"Каждая партия генерирует уникальную дипломатическую расстановку, доктрины держав и честный расчёт сил блоков."},
        {L"2026-12-27", L"МУЛЬТИПЛЕЕР", L"Загрузка сохранений и своих карт в лобби",
         L"Хост может выбрать любой .pwsave прямо в комнате: игроки видят реальные границы, даты и свои страны из сейва."},
        {L"2026-12-27", L"БАЛАНС", L"Реалистичная оценка территориальных сделок",
         L"Учёт ВВП, заводов, недр, портов и прогрессивной защиты национальной территории в переговорах."},
    };
}

bool parse_manifest_json(const std::string &raw, ManifestData &out, bool from_net) {
    pw_json::Value root;
    if (!pw_json::parse(raw, root) || !root.is_object()) return false;

    ManifestData m;
    m.loaded = true;
    m.from_network = from_net;
    m.version = root.get_string("version", "1.0.0");
    m.build_label = root.get_string("build_label", "Цифровой штаб");
    m.news_url = root.get_string("news_url", "");

    if (const auto *eng = root.find("engine"); eng && eng->is_object()) {
        m.engine_version = eng->get_string("version", "");
        m.engine_url = eng->get_string("url", "");
        m.engine_sha256 = pw_net::to_lower_ascii(eng->get_string("sha256", ""));
        m.engine_size = static_cast<uint64_t>(std::max<int64_t>(0, eng->get_int("size", 0)));
        m.engine_exe_relpath = eng->get_string("exe_relpath", "godot.windows.opt.tools.64.exe");
    }
    if (const auto *pck = root.find("game_pck"); pck && pck->is_object()) {
        m.game_pck_relpath = pck->get_string("path", "");
        m.game_pck_url = pck->get_string("url", "");
        m.game_pck_sha256 = pw_net::to_lower_ascii(pck->get_string("sha256", ""));
        m.game_pck_size = static_cast<uint64_t>(std::max<int64_t>(0, pck->get_int("size", 0)));
    }
    if (const auto *lch = root.find("launcher"); lch && lch->is_object()) {
        m.launcher_version = lch->get_string("version", "");
        m.launcher_url = lch->get_string("url", "");
        m.launcher_sha256 = pw_net::to_lower_ascii(lch->get_string("sha256", ""));
        m.launcher_size = static_cast<uint64_t>(std::max<int64_t>(0, lch->get_int("size", 0)));
    }

    auto read_file_list = [&](const char *key, const char *comp_tag) {
        const auto *arr = root.find(key);
        if (!arr || !arr->is_array()) return;
        for (const auto &it : arr->arr) {
            if (!it.is_object()) continue;
            ManifestFileEntry e;
            e.rel_path = it.get_string("path", "");
            e.url = it.get_string("url", "");
            e.sha256 = pw_net::to_lower_ascii(it.get_string("sha256", ""));
            e.size = static_cast<uint64_t>(std::max<int64_t>(0, it.get_int("size", 0)));
            e.component = comp_tag;
            if (!e.rel_path.empty()) m.files.push_back(std::move(e));
        }
    };
    read_file_list("native", "native");
    read_file_list("files", "files");

    if (const auto *narr = root.find("news"); narr && narr->is_array()) {
        for (const auto &ni : narr->arr) {
            if (!ni.is_object()) continue;
            NewsItem item;
            item.date = utf8_w(ni.get_string("date", ""));
            item.tag = utf8_w(ni.get_string("tag", "НОВОСТИ"));
            item.title = utf8_w(ni.get_string("title", ""));
            item.summary = utf8_w(ni.get_string("summary", ""));
            if (!item.title.empty()) m.news.push_back(std::move(item));
        }
    }
    if (m.news.empty()) m.news = default_offline_news();
    out = std::move(m);
    return true;
}

std::string resolve_manifest_url(const fs::path &install_dir, const LauncherSettings &cfg, const CliOptions &cli) {
    if (!cli.manifest_url_override.empty()) return cli.manifest_url_override;
    if (!cfg.custom_manifest_url.empty()) return cfg.custom_manifest_url;

    // Read single editable release_config.json next to launcher/install_dir
    for (const fs::path &cand : {install_dir / L"release_config.json"}) {
        if (!file_exists_regular(cand)) continue;
        pw_json::Value root;
        if (pw_json::parse(read_file_str(cand), root) && root.is_object()) {
            std::string murl = root.get_string("manifest_url", "");
            if (!murl.empty()) return murl;
            std::string base = root.get_string("release_base_url", "");
            if (!base.empty()) {
                while (!base.empty() && base.back() == '/') base.pop_back();
                return base + "/release_manifest.json";
            }
        }
    }
    return "";
}

LauncherSettings load_settings(const fs::path &exe_dir, const CliOptions &cli) {
    LauncherSettings s;
    s.install_dir = exe_dir.wstring();
    fs::path cfg_path = exe_dir / L"user_data" / L"launcher_settings.json";
    if (file_exists_regular(cfg_path)) {
        pw_json::Value root;
        if (pw_json::parse(read_file_str(cfg_path), root) && root.is_object()) {
            std::wstring idir = utf8_w(root.get_string("install_dir", ""));
            if (!idir.empty()) {
                std::error_code ec;
                if (fs::is_directory(idir, ec)) s.install_dir = idir;
            }
            s.renderer = root.get_string("renderer", "vulkan");
            s.window_mode = root.get_string("window_mode", "windowed");
            s.language = root.get_string("language", "ru");
            s.auto_check_updates = root.get_bool("auto_check_updates", true);
            s.custom_manifest_url = root.get_string("manifest_url", "");
        }
    }
    if (!cli.install_dir_override.empty()) {
        s.install_dir = cli.install_dir_override;
    }
    return s;
}

void save_settings(const fs::path &exe_dir, const LauncherSettings &s) {
    pw_json::Value root = pw_json::Value::make_object();
    root.obj["install_dir"] = pw_json::Value::make_string(wide_u8(s.install_dir));
    root.obj["renderer"] = pw_json::Value::make_string(s.renderer);
    root.obj["window_mode"] = pw_json::Value::make_string(s.window_mode);
    root.obj["language"] = pw_json::Value::make_string(s.language);
    root.obj["auto_check_updates"] = pw_json::Value::make_bool(s.auto_check_updates);
    if (!s.custom_manifest_url.empty()) {
        root.obj["manifest_url"] = pw_json::Value::make_string(s.custom_manifest_url);
    }
    write_file_atomic(exe_dir / L"user_data" / L"launcher_settings.json", pw_json::dump(root));
}

// ---------------------------------------------------------------------------
// Button / Hitbox Model for Custom-Drawn Crisp Digital HQ UI
// ---------------------------------------------------------------------------
struct UiButton {
    int id = 0;
    RECT rc{};
    std::wstring text;
    bool visible = true;
    bool enabled = true;
};

enum ButtonId {
    BTN_NONE = 0,
    BTN_LANG = 1,
    BTN_SETTINGS = 2,
    BTN_TRAY = 3,
    BTN_MINIMIZE = 4,
    BTN_CLOSE = 5,
    BTN_CTA = 6,
    BTN_PAUSE = 7,
    BTN_CANCEL = 8,
    // Settings Modal buttons
    BTN_SET_VERIFY = 20,
    BTN_SET_BROWSE_DIR = 21,
    BTN_SET_RENDERER = 22,
    BTN_SET_WINMODE = 23,
    BTN_SET_AUTOCHECK = 24,
    BTN_SET_OPEN_GAME = 25,
    BTN_SET_OPEN_SAVES = 26,
    BTN_SET_OPEN_LOGS = 27,
    BTN_SET_CLOSE = 28,
};

// ---------------------------------------------------------------------------
// Launcher Application Controller (UI Thread + Background Worker Thread)
// ---------------------------------------------------------------------------
class LauncherApp {
public:
    static constexpr int kWinW = 980;
    static constexpr int kWinH = 620;

    LauncherApp(HINSTANCE hinst, const fs::path &exe_path, const CliOptions &cli)
        : hinst_(hinst), exe_path_(exe_path), exe_dir_(exe_path.parent_path()), cli_(cli) {
        settings_ = load_settings(exe_dir_, cli_);
        std::error_code ec;
        fs::create_directories(fs::path(settings_.install_dir) / L"user_data", ec);
        g_log_path = fs::path(settings_.install_dir) / L"user_data" / L"launcher.log";
        log_line("Launcher v" + std::string(kLauncherVersionUtf8) + " started. install_dir=" + wide_u8(settings_.install_dir));
    }

    ~LauncherApp() {
        stop_worker_join();
        remove_tray_icon();
        if (taskbar_) { taskbar_->Release(); taskbar_ = nullptr; }
        delete bg_image_;
        bg_image_ = nullptr;
        release_fonts();
        if (gdip_token_) { Gdiplus::GdiplusShutdown(gdip_token_); gdip_token_ = 0; }
    }

    int run() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        Gdiplus::GdiplusStartupInput gdip_in;
        Gdiplus::GdiplusStartup(&gdip_token_, &gdip_in, nullptr);

        load_private_fonts();
        load_background_art();
        load_cached_news();

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &LauncherApp::wnd_proc_static;
        wc.hInstance = hinst_;
        wc.hIcon = LoadIconW(hinst_, MAKEINTRESOURCEW(1));
        wc.hIconSm = wc.hIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWndClassName;
        RegisterClassExW(&wc);

        int sx = GetSystemMetrics(SM_CXSCREEN);
        int sy = GetSystemMetrics(SM_CYSCREEN);
        int wx = std::max(20, (sx - kWinW) / 2);
        int wy = std::max(20, (sy - kWinH) / 2);

        // Standard non-topmost taskbar window with working Minimize & System Menu!
        hwnd_ = CreateWindowExW(
            WS_EX_APPWINDOW,
            kWndClassName,
            L"PIXEL-WAR — Центр запуска",
            WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
            wx, wy, kWinW, kWinH,
            nullptr, nullptr, hinst_, this
        );
        if (!hwnd_) {
            CoUninitialize();
            return 1;
        }

        // Acquire Windows Taskbar progress interface (ITaskbarList3)
        if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_ITaskbarList3, reinterpret_cast<void **>(&taskbar_)))) {
            taskbar_->HrInit();
        }

        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
        SetTimer(hwnd_, kAnimTimerId, 50, nullptr);

        // Kick off initial fast startup analysis / manifest check on background thread
        if (cli_.verify_files_on_start) {
            start_worker_job(JobKind::VerifyAndRepair);
        } else if (cli_.auto_sync_exit) {
            start_worker_job(JobKind::SyncAndUpdate);
        } else {
            start_worker_job(JobKind::StartupFastCheck);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        stop_worker_join();
        CoUninitialize();
        return exit_code_;
    }

private:
    enum class JobKind {
        None,
        StartupFastCheck,
        SyncAndUpdate,
        VerifyAndRepair,
        PrepareAndLaunch,
    };

    struct SharedProgress {
        PipelineStage stage = PipelineStage::Idle;
        CtaMode cta = CtaMode::Play;
        double progress = 0.0; // 0.0 .. 1.0
        double speed_mbps = 0.0;
        double eta_sec = 0.0;
        uint64_t done_bytes = 0;
        uint64_t total_bytes = 0;
        std::wstring status_text = L"Готово к запуску";
        std::wstring detail_text = L"Быстрая проверка завершена";
        std::wstring engine_badge = L"Godot 4";
        std::wstring version_badge = L"v1.0.0";
        std::wstring verify_report;
        bool offline_mode = false;
        bool has_pending_update = false;
        bool job_active = false;
        bool job_succeeded = false;
        bool job_paused = false;
        bool used_range_resume = false;
        int files_checked = 0;
        int files_repaired = 0;
        int files_downloaded = 0;
        bool engine_downloaded = false;
        bool engine_extracted = false;
        bool self_update_pending = false;
        std::wstring last_error;
        std::vector<NewsItem> news;
        bool news_updated = false;
    };

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    ITaskbarList3 *taskbar_ = nullptr;
    ULONG_PTR gdip_token_ = 0;
    Gdiplus::Bitmap *bg_image_ = nullptr;

    fs::path exe_path_;
    fs::path exe_dir_;
    CliOptions cli_;
    LauncherSettings settings_;
    ManifestData manifest_;

    std::vector<std::wstring> loaded_font_files_;
    HFONT f_logo_ = nullptr;
    HFONT f_head_ = nullptr;
    HFONT f_body_ = nullptr;
    HFONT f_body_b_ = nullptr;
    HFONT f_small_ = nullptr;
    HFONT f_mono_ = nullptr;
    HFONT f_mono_b_ = nullptr;
    HFONT f_cta_ = nullptr;

    std::mutex prog_mtx_;
    SharedProgress prog_;
    std::thread worker_;
    std::atomic<bool> cancel_flag_{false};
    std::atomic<bool> pause_flag_{false};
    std::atomic<bool> worker_running_{false};
    JobKind current_job_ = JobKind::None;
    JobKind last_failed_job_ = JobKind::SyncAndUpdate;

    bool settings_open_ = false;
    bool in_tray_ = false;
    bool tray_added_ = false;
    bool test_min_triggered_ = false;
    bool test_min_passed_ = false;
    bool capture_done_ = false;
    int hover_btn_ = BTN_NONE;
    int anim_tick_ = 0;
    int exit_code_ = 0;
    std::vector<UiButton> buttons_;

    // -----------------------------------------------------------------------
    // Private Font & Art Loading
    // -----------------------------------------------------------------------
    void load_private_fonts() {
        fs::path fdir = fs::path(settings_.install_dir) / L"assets" / L"fonts";
        const std::vector<std::wstring> files = {
            L"Tektur-Bold.ttf",
            L"IBMPlexSans-Regular.ttf",
            L"IBMPlexSans-SemiBold.ttf",
            L"JetBrainsMono-Regular.ttf",
            L"JetBrainsMono-Bold.ttf",
        };
        bool has_tektur = false, has_plex = false, has_mono = false;
        for (const auto &fn : files) {
            fs::path fp = fdir / fn;
            if (file_exists_regular(fp)) {
                if (AddFontResourceExW(fp.c_str(), FR_PRIVATE, nullptr) > 0) {
                    loaded_font_files_.push_back(fp.wstring());
                    if (fn.find(L"Tektur") != std::wstring::npos) has_tektur = true;
                    if (fn.find(L"IBMPlex") != std::wstring::npos) has_plex = true;
                    if (fn.find(L"JetBrains") != std::wstring::npos) has_mono = true;
                }
            }
        }
        const wchar_t *disp_face = has_tektur ? L"Tektur" : L"Segoe UI";
        const wchar_t *ui_face   = has_plex   ? L"IBM Plex Sans" : L"Segoe UI";
        const wchar_t *mono_face = has_mono   ? L"JetBrains Mono" : L"Consolas";

        auto mk = [](int h, int w, const wchar_t *face) {
            return CreateFontW(-h, 0, 0, 0, w, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
        };
        f_logo_   = mk(22, FW_BOLD, disp_face);
        f_head_   = mk(14, FW_BOLD, disp_face);
        f_body_   = mk(13, FW_NORMAL, ui_face);
        f_body_b_ = mk(13, FW_SEMIBOLD, ui_face);
        f_small_  = mk(11, FW_NORMAL, ui_face);
        f_mono_   = mk(12, FW_NORMAL, mono_face);
        f_mono_b_ = mk(12, FW_BOLD, mono_face);
        f_cta_    = mk(18, FW_BOLD, disp_face);
    }

    void release_fonts() {
        for (HFONT *fp : {&f_logo_, &f_head_, &f_body_, &f_body_b_, &f_small_, &f_mono_, &f_mono_b_, &f_cta_}) {
            if (*fp) { DeleteObject(*fp); *fp = nullptr; }
        }
        for (const auto &fp : loaded_font_files_) {
            RemoveFontResourceExW(fp.c_str(), FR_PRIVATE, nullptr);
        }
        loaded_font_files_.clear();
    }

    void load_background_art() {
        if (bg_image_) { delete bg_image_; bg_image_ = nullptr; }
        const std::vector<fs::path> cands = {
            fs::path(settings_.install_dir) / L"data" / L"world_map" / L"preview_political.png",
            exe_dir_ / L"data" / L"world_map" / L"preview_political.png",
        };
        for (const auto &p : cands) {
            if (file_exists_regular(p)) {
                auto *bmp = Gdiplus::Bitmap::FromFile(p.c_str(), FALSE);
                if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) {
                    bg_image_ = bmp;
                    return;
                }
                delete bmp;
            }
        }
    }

    void load_cached_news() {
        std::vector<NewsItem> items = default_offline_news();
        fs::path cache_p = fs::path(settings_.install_dir) / L"user_data" / L"news_cache.json";
        if (file_exists_regular(cache_p)) {
            pw_json::Value root;
            if (pw_json::parse(read_file_str(cache_p), root) && root.is_array()) {
                std::vector<NewsItem> parsed;
                for (const auto &v : root.arr) {
                    if (!v.is_object()) continue;
                    NewsItem n;
                    n.date = utf8_w(v.get_string("date", ""));
                    n.tag = utf8_w(v.get_string("tag", "НОВОСТИ"));
                    n.title = utf8_w(v.get_string("title", ""));
                    n.summary = utf8_w(v.get_string("summary", ""));
                    if (!n.title.empty()) parsed.push_back(std::move(n));
                }
                if (!parsed.empty()) items = std::move(parsed);
            }
        }
        std::lock_guard<std::mutex> lk(prog_mtx_);
        prog_.news = std::move(items);
    }

    void save_cached_news(const std::vector<NewsItem> &items) {
        pw_json::Value arr = pw_json::Value::make_array();
        for (const auto &it : items) {
            pw_json::Value o = pw_json::Value::make_object();
            o.obj["date"] = pw_json::Value::make_string(wide_u8(it.date));
            o.obj["tag"] = pw_json::Value::make_string(wide_u8(it.tag));
            o.obj["title"] = pw_json::Value::make_string(wide_u8(it.title));
            o.obj["summary"] = pw_json::Value::make_string(wide_u8(it.summary));
            arr.arr.push_back(std::move(o));
        }
        write_file_atomic(fs::path(settings_.install_dir) / L"user_data" / L"news_cache.json", pw_json::dump(arr));
    }

    // -----------------------------------------------------------------------
    // System Tray & Taskbar Progress
    // -----------------------------------------------------------------------
    void add_or_update_tray_icon(const std::wstring &tip, bool balloon = false, const std::wstring &balloon_msg = L"") {
        if (!hwnd_) return;
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = LoadIconW(hinst_, MAKEINTRESOURCEW(1));
        if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        std::wcsncpy(nid.szTip, tip.c_str(), std::size(nid.szTip) - 1);
        if (balloon && !balloon_msg.empty()) {
            nid.uFlags |= NIF_INFO;
            std::wcsncpy(nid.szInfoTitle, L"PIXEL-WAR", std::size(nid.szInfoTitle) - 1);
            std::wcsncpy(nid.szInfo, balloon_msg.c_str(), std::size(nid.szInfo) - 1);
            nid.dwInfoFlags = NIIF_INFO;
        }
        if (!tray_added_) {
            if (Shell_NotifyIconW(NIM_ADD, &nid)) tray_added_ = true;
        } else {
            Shell_NotifyIconW(NIM_MODIFY, &nid);
        }
    }

    void remove_tray_icon() {
        if (tray_added_ && hwnd_) {
            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof(nid);
            nid.hWnd = hwnd_;
            nid.uID = kTrayIconId;
            Shell_NotifyIconW(NIM_DELETE, &nid);
            tray_added_ = false;
        }
    }

    void hide_to_tray() {
        in_tray_ = true;
        std::wstring tip;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            tip = L"PIXEL-WAR — " + prog_.status_text;
        }
        add_or_update_tray_icon(tip, true, L"Загрузка продолжается в фоновом режиме. Дважды кликните по значку, чтобы открыть окно.");
        ShowWindow(hwnd_, SW_HIDE);
    }

    void restore_from_tray() {
        in_tray_ = false;
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void show_tray_context_menu() {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        std::wstring st_line;
        bool active = false;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            int pct = static_cast<int>(std::round(prog_.progress * 100.0));
            st_line = L"Прогресс: " + std::to_wstring(pct) + L"% — " + prog_.status_text;
            active = prog_.job_active;
        }
        AppendMenuW(menu, MF_STRING, kTrayCmdOpen, L"Открыть PIXEL-WAR");
        AppendMenuW(menu, MF_STRING | MF_GRAYED, kTrayCmdStatus, st_line.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (active ? 0 : MF_GRAYED), kTrayCmdCancel, L"Отменить загрузку");
        AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Выход");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd_);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
        DestroyMenu(menu);
    }

    void sync_taskbar_and_title() {
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }
        int pct = std::clamp(static_cast<int>(std::round(snap.progress * 100.0)), 0, 100);
        std::wstring title = L"PIXEL-WAR — Центр запуска";
        if (snap.job_active) {
            title = L"PIXEL-WAR — " + std::to_wstring(pct) + L"% (" + snap.status_text + L")";
        } else if (snap.stage == PipelineStage::Done) {
            title = L"PIXEL-WAR — Готово к запуску";
        }
        SetWindowTextW(hwnd_, title.c_str());

        if (taskbar_) {
            if (snap.job_active) {
                if (snap.job_paused) {
                    taskbar_->SetProgressState(hwnd_, TBPF_PAUSED);
                    taskbar_->SetProgressValue(hwnd_, static_cast<ULONGLONG>(pct), 100);
                } else if (snap.stage == PipelineStage::Analyze) {
                    taskbar_->SetProgressState(hwnd_, TBPF_INDETERMINATE);
                } else {
                    taskbar_->SetProgressState(hwnd_, TBPF_NORMAL);
                    taskbar_->SetProgressValue(hwnd_, static_cast<ULONGLONG>(pct), 100);
                }
            } else if (snap.stage == PipelineStage::Error) {
                taskbar_->SetProgressState(hwnd_, TBPF_ERROR);
                taskbar_->SetProgressValue(hwnd_, 100, 100);
            } else {
                taskbar_->SetProgressState(hwnd_, TBPF_NOPROGRESS);
            }
        }
        if (in_tray_ && tray_added_) {
            add_or_update_tray_icon(title);
        }
    }

    // -----------------------------------------------------------------------
    // Worker Thread Lifecycle & Helpers
    // -----------------------------------------------------------------------
    void stop_worker_join() {
        cancel_flag_.store(true);
        pause_flag_.store(false);
        if (worker_.joinable()) {
            worker_.join();
        }
        worker_running_.store(false);
    }

    void update_ui_async() {
        if (hwnd_) PostMessageW(hwnd_, WM_APP_UI_SYNC, 0, 0);
    }

    void set_progress(PipelineStage st, double frac, const std::wstring &status, const std::wstring &detail,
                      double mbps = 0.0, double eta = 0.0, uint64_t done_b = 0, uint64_t tot_b = 0) {
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.stage = st;
            prog_.progress = std::clamp(frac, 0.0, 1.0);
            prog_.status_text = status;
            prog_.detail_text = detail;
            prog_.speed_mbps = mbps;
            prog_.eta_sec = eta;
            prog_.done_bytes = done_b;
            prog_.total_bytes = tot_b;
        }
        update_ui_async();
    }

    void start_worker_job(JobKind kind) {
        if (worker_running_.load()) return;
        if (worker_.joinable()) worker_.join();
        cancel_flag_.store(false);
        pause_flag_.store(false);
        current_job_ = kind;
        worker_running_.store(true);
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_active = true;
            prog_.job_paused = false;
            prog_.job_succeeded = false;
            prog_.last_error.clear();
            prog_.cta = (kind == JobKind::PrepareAndLaunch) ? CtaMode::Launching : CtaMode::Busy;
            prog_.stage = PipelineStage::Analyze;
            prog_.progress = 0.0;
        }
        update_ui_async();
        worker_ = std::thread([this, kind]() {
            run_worker_job(kind);
            worker_running_.store(false);
            if (hwnd_) PostMessageW(hwnd_, WM_APP_JOB_DONE, static_cast<WPARAM>(kind), 0);
        });
    }

    bool fetch_manifest_for_worker(ManifestData &out_m, bool &out_offline) {
        out_offline = false;
        fs::path idir(settings_.install_dir);
        fs::path local_m = idir / L"release_manifest.json";
        fs::path cached_m = idir / L"user_data" / L"manifest_cache.json";

        std::string url = resolve_manifest_url(idir, settings_, cli_);
        if (!cli_.force_offline && !is_placeholder_url(url)) {
            log_line("Fetching manifest from: " + url);
            auto r = pw_net::http_get_string(url, 6000);
            if (r.ok && parse_manifest_json(r.body, out_m, true)) {
                write_file_atomic(cached_m, r.body);
                // Fetch optional remote news_url
                if (!is_placeholder_url(out_m.news_url)) {
                    auto nr = pw_net::http_get_string(out_m.news_url, 4000);
                    if (nr.ok) {
                        pw_json::Value nv;
                        if (pw_json::parse(nr.body, nv) && nv.is_array()) {
                            std::vector<NewsItem> news;
                            for (const auto &it : nv.arr) {
                                if (!it.is_object()) continue;
                                NewsItem ni;
                                ni.date = utf8_w(it.get_string("date", ""));
                                ni.tag = utf8_w(it.get_string("tag", "НОВОСТИ"));
                                ni.title = utf8_w(it.get_string("title", ""));
                                ni.summary = utf8_w(it.get_string("summary", ""));
                                if (!ni.title.empty()) news.push_back(std::move(ni));
                            }
                            if (!news.empty()) {
                                out_m.news = std::move(news);
                                save_cached_news(out_m.news);
                            }
                        }
                    }
                } else {
                    save_cached_news(out_m.news);
                }
                return true;
            }
            log_line("Manifest network fetch unavailable: " + r.error);
            out_offline = true;
        } else if (cli_.force_offline) {
            out_offline = true;
        }

        // Fallback to local release_manifest.json or cached manifest
        for (const fs::path &p : {local_m, cached_m}) {
            if (file_exists_regular(p)) {
                if (parse_manifest_json(read_file_str(p), out_m, false)) {
                    return true;
                }
            }
        }
        return false;
    }

    bool engine_needs_download(const fs::path &idir, const ManifestData &m, bool full_verify) {
        if (m.engine_version.empty() || is_placeholder_url(m.engine_url)) return false;
        std::wstring rt_exe = find_local_runtime_godot(idir, m.engine_exe_relpath);
        if (rt_exe.empty()) return true;
        std::string installed_ver = read_file_str(idir / L"runtime" / L"godot" / L".engine_version");
        while (!installed_ver.empty() && (installed_ver.back() == '\n' || installed_ver.back() == '\r')) installed_ver.pop_back();
        if (installed_ver != m.engine_version) return true;
        if (full_verify) {
            // Confirm runtime executable is non-empty and readable
            if (get_file_size_u64(rt_exe) < 16) return true;
        }
        return false;
    }

    bool download_and_install_engine(const fs::path &idir, const ManifestData &m, std::string &err_out) {
        fs::path dl_dir = idir / L"user_data" / L"downloads";
        fs::path part_path = dl_dir / L"godot_runtime.zip.part";
        fs::path zip_path = dl_dir / L"godot_runtime.zip";

        set_progress(PipelineStage::Download, 0.02,
                     L"Скачивание движка Godot " + utf8_w(m.engine_version) + L"...",
                     L"Подключение к серверу (поддерживается докачка)...", 0.0, 0.0, 0, m.engine_size);

        auto dl = pw_net::http_download_file_resumable(
            m.engine_url, part_path, m.engine_size, pause_flag_, cancel_flag_,
            [&](uint64_t done, uint64_t total, double mbps, double eta) {
                double f = (total > 0) ? (static_cast<double>(done) / static_cast<double>(total)) : 0.0;
                uint64_t rem = (total > done) ? (total - done) : 0;
                std::wstring det = format_mb(done) + L" / " + format_mb(total) +
                                   L"  |  Осталось: " + format_mb(rem) + L" (" + format_eta(eta) + L")";
                set_progress(PipelineStage::Download, f * 0.60,
                             L"Скачивание движка Godot " + utf8_w(m.engine_version) + L"...",
                             det, mbps, eta, done, total);
            }
        );
        if (dl.resumed_from_range) {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.used_range_resume = true;
        }
        if (dl.paused) {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_paused = true;
            err_out = "PAUSED";
            return false;
        }
        if (!dl.ok) {
            err_out = dl.error;
            return false;
        }

        // Verify SHA-256 of downloaded runtime archive
        set_progress(PipelineStage::Verify, 0.65,
                     L"Проверка SHA-256 архива Godot...",
                     L"Контроль целостности скачанного движка...");
        if (!m.engine_sha256.empty()) {
            std::string actual_sha;
            if (!pw_net::sha256_file(part_path, actual_sha, &cancel_flag_, nullptr)) {
                err_out = "Ошибка вычисления SHA-256 архива движка.";
                return false;
            }
            if (actual_sha != m.engine_sha256) {
                std::error_code ec;
                fs::remove(part_path, ec);
                err_out = "Контрольная сумма SHA-256 движка Godot не совпала! Повторите загрузку.";
                return false;
            }
        }

        std::error_code ec;
        MoveFileExW(part_path.c_str(), zip_path.c_str(), MOVEFILE_REPLACE_EXISTING);

        // Safe unpack into *.tmp -> atomic swap to runtime/godot
        fs::path rt_parent = idir / L"runtime";
        fs::path rt_tmp = rt_parent / (L"godot.tmp_" + std::to_wstring(GetCurrentProcessId()));
        fs::path rt_final = rt_parent / L"godot";
        fs::path rt_old = rt_parent / L"godot.old";
        fs::remove_all(rt_tmp, ec);
        fs::create_directories(rt_tmp, ec);

        set_progress(PipelineStage::Extract, 0.72,
                     L"Распаковка движка Godot...",
                     L"Безопасная распаковка во временную папку...");

        auto ex = pw_zip::extract_zip_safe(
            zip_path, rt_tmp, cancel_flag_,
            [&](uint64_t done, uint64_t total, const std::string &name) {
                double f = (total > 0) ? (static_cast<double>(done) / static_cast<double>(total)) : 1.0;
                set_progress(PipelineStage::Extract, 0.72 + f * 0.24,
                             L"Распаковка движка Godot...",
                             utf8_w(name));
            }
        );
        if (!ex.ok) {
            fs::remove_all(rt_tmp, ec);
            err_out = ex.error;
            return false;
        }

        // Write version stamp inside temp before atomic swap
        write_file_atomic(rt_tmp / L".engine_version", m.engine_version + "\n");

        // Atomic swap runtime/godot.tmp -> runtime/godot
        fs::remove_all(rt_old, ec);
        if (fs::exists(rt_final, ec)) {
            fs::rename(rt_final, rt_old, ec);
        }
        fs::rename(rt_tmp, rt_final, ec);
        if (ec) {
            if (fs::exists(rt_old, ec)) fs::rename(rt_old, rt_final, ec);
            fs::remove_all(rt_tmp, ec);
            err_out = "Не удалось переместить распакованный движок Godot в runtime/godot.";
            return false;
        }
        fs::remove_all(rt_old, ec);
        fs::remove(zip_path, ec);

        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.engine_downloaded = true;
            prog_.engine_extracted = true;
        }
        log_line("Godot runtime " + m.engine_version + " installed cleanly into runtime/godot");
        return true;
    }

    bool download_verified_file(const fs::path &idir, const ManifestFileEntry &fe,
                                double base_frac, double span_frac, std::string &err_out) {
        fs::path safe_rel;
        if (!is_safe_manifest_relpath(fe.rel_path, safe_rel)) {
            err_out = "Заблокирован небезопасный путь файла в манифесте: " + fe.rel_path;
            return false;
        }
        fs::path dst = idir / safe_rel;
        fs::path part = idir / L"user_data" / L"downloads" / (safe_rel.filename().wstring() + L".part");

        auto dl = pw_net::http_download_file_resumable(
            fe.url, part, fe.size, pause_flag_, cancel_flag_,
            [&](uint64_t done, uint64_t total, double mbps, double eta) {
                double f = (total > 0) ? (static_cast<double>(done) / static_cast<double>(total)) : 1.0;
                uint64_t rem = (total > done) ? (total - done) : 0;
                std::wstring det = utf8_w(fe.rel_path) + L"  |  " + format_mb(done) + L" / " + format_mb(total) +
                                   L"  |  Осталось: " + format_mb(rem);
                set_progress(PipelineStage::Download, base_frac + f * span_frac,
                             L"Скачивание: " + safe_rel.filename().wstring(),
                             det, mbps, eta, done, total);
            }
        );
        if (dl.resumed_from_range) {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.used_range_resume = true;
        }
        if (dl.paused) {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_paused = true;
            err_out = "PAUSED";
            return false;
        }
        if (!dl.ok) {
            err_out = dl.error;
            return false;
        }
        if (!fe.sha256.empty()) {
            set_progress(PipelineStage::Verify, base_frac + span_frac,
                         L"Проверка SHA-256: " + safe_rel.filename().wstring(),
                         utf8_w(fe.rel_path));
            std::string got_sha;
            if (!pw_net::sha256_file(part, got_sha, &cancel_flag_, nullptr) || got_sha != fe.sha256) {
                std::error_code ec;
                fs::remove(part, ec);
                err_out = "Ошибка SHA-256 файла " + fe.rel_path + " после загрузки.";
                return false;
            }
        }
        std::error_code ec;
        fs::create_directories(dst.parent_path(), ec);
        if (!MoveFileExW(part.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            err_out = "Не удалось заменить файл: " + fe.rel_path;
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.files_downloaded++;
        }
        return true;
    }

    bool check_launcher_self_update(const fs::path &idir, const ManifestData &m) {
        if (m.launcher_version.empty() || is_placeholder_url(m.launcher_url)) return false;
        if (m.launcher_version == kLauncherVersionUtf8) return false;
        if (!m.launcher_sha256.empty()) {
            std::string cur_sha;
            if (pw_net::sha256_file(exe_path_, cur_sha) && cur_sha == m.launcher_sha256) return false;
        }
        fs::path new_exe = exe_path_;
        new_exe += L".new";
        auto dl = pw_net::http_download_file_resumable(m.launcher_url, new_exe, m.launcher_size, pause_flag_, cancel_flag_, nullptr);
        if (!dl.ok) return false;
        if (!m.launcher_sha256.empty()) {
            std::string got_sha;
            if (!pw_net::sha256_file(new_exe, got_sha) || got_sha != m.launcher_sha256) {
                std::error_code ec;
                fs::remove(new_exe, ec);
                return false;
            }
        }
        // Create clean post-exit swapper batch in user_data/ and spawn hidden
        fs::path swap_cmd = idir / L"user_data" / L"swap_launcher.cmd";
        std::string bat = "@echo off\r\n"
                          "ping 127.0.0.1 -n 2 >nul\r\n"
                          "move /Y \"" + wide_u8(new_exe.wstring()) + "\" \"" + wide_u8(exe_path_.wstring()) + "\" >nul\r\n"
                          "start \"\" \"" + wide_u8(exe_path_.wstring()) + "\"\r\n"
                          "del \"%~f0\" >nul 2>&1\r\n";
        if (write_file_atomic(swap_cmd, bat)) {
            ShellExecuteW(nullptr, L"open", L"cmd.exe", (L"/C \"" + swap_cmd.wstring() + L"\"").c_str(),
                          idir.c_str(), SW_HIDE);
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.self_update_pending = true;
            return true;
        }
        return false;
    }

    bool run_godot_import_headless(const std::wstring &godot_exe, const fs::path &idir) {
        std::wstring cmd = L"\"" + godot_exe + L"\" --headless --path \"" + idir.wstring() + L"\" --import";
        std::vector<wchar_t> mcmd(cmd.begin(), cmd.end());
        mcmd.push_back(L'\0');

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(godot_exe.c_str(), mcmd.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, idir.c_str(), &si, &pi)) {
            return false;
        }
        DWORD start_ms = GetTickCount();
        bool cancelled = false;
        while (WaitForSingleObject(pi.hProcess, 80) == WAIT_TIMEOUT) {
            if (cancel_flag_.load()) {
                TerminateProcess(pi.hProcess, 1);
                cancelled = true;
                break;
            }
            if (GetTickCount() - start_ms > 180000) {
                TerminateProcess(pi.hProcess, 124);
                break;
            }
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return !cancelled;
    }

    void run_worker_job(JobKind kind) {
        fs::path idir(settings_.install_dir);
        std::error_code ec;
        fs::create_directories(idir / L"user_data", ec);

        // Step A: Load / fetch manifest
        set_progress(PipelineStage::Analyze, 0.05, L"Анализ версии и файлов...", L"Проверка манифеста обновлений...");
        ManifestData m;
        bool offline = false;
        bool has_manifest = fetch_manifest_for_worker(m, offline);
        if (has_manifest) {
            manifest_ = m;
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.version_badge = L"v" + utf8_w(m.version);
            prog_.offline_mode = offline;
            prog_.news = m.news;
            prog_.news_updated = true;
        } else {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.offline_mode = offline;
        }

        // Collect all manifest file entries (game_pck + native + files)
        std::vector<ManifestFileEntry> all_entries = m.files;
        if (!m.game_pck_relpath.empty()) {
            ManifestFileEntry pck_e;
            pck_e.rel_path = m.game_pck_relpath;
            pck_e.url = m.game_pck_url;
            pck_e.sha256 = m.game_pck_sha256;
            pck_e.size = m.game_pck_size;
            pck_e.component = "game_pck";
            all_entries.push_back(std::move(pck_e));
        }

        // Update engine badge
        std::wstring local_rt = find_local_runtime_godot(idir, m.engine_exe_relpath);
        std::wstring fallback_godot = local_rt.empty() ? find_system_godot_fallback(idir) : local_rt;
        auto refresh_engine_badge = [&]() {
            std::wstring rt = find_local_runtime_godot(idir, m.engine_exe_relpath);
            std::wstring fb = rt.empty() ? find_system_godot_fallback(idir) : rt;
            std::lock_guard<std::mutex> lk(prog_mtx_);
            if (!rt.empty()) {
                std::string v = m.engine_version.empty() ? "4.8" : m.engine_version;
                prog_.engine_badge = L"Runtime Godot " + utf8_w(v);
            } else if (!fb.empty()) {
                prog_.engine_badge = L"Локальный Godot 4";
            } else {
                prog_.engine_badge = L"Движок не установлен";
            }
        };
        refresh_engine_badge();

        // -------------------------------------------------------------------
        // JOB 1: FAST STARTUP CHECK (version + size only, ZERO endless hash loop!)
        // -------------------------------------------------------------------
        if (kind == JobKind::StartupFastCheck) {
            bool need_engine = has_manifest && !offline && engine_needs_download(idir, m, false);
            int missing_or_diff = 0;
            if (has_manifest && settings_.auto_check_updates && !offline) {
                for (const auto &fe : all_entries) {
                    if (is_placeholder_url(fe.url)) continue;
                    fs::path safe_rel;
                    if (!is_safe_manifest_relpath(fe.rel_path, safe_rel)) continue;
                    fs::path fp = idir / safe_rel;
                    if (!file_exists_regular(fp) || (fe.size > 0 && get_file_size_u64(fp) != fe.size)) {
                        missing_or_diff++;
                    }
                }
            }
            bool can_play_locally = (!fallback_godot.empty() &&
                                     (file_exists_regular(idir / L"project.godot") || !m.game_pck_relpath.empty()));

            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_active = false;
            prog_.job_succeeded = true;
            if (need_engine || missing_or_diff > 0) {
                prog_.has_pending_update = true;
                prog_.stage = PipelineStage::Idle;
                prog_.progress = 0.0;
                prog_.cta = CtaMode::Update;
                prog_.status_text = need_engine ? L"Требуется загрузка движка Godot 4" : L"Доступно обновление файлов";
                prog_.detail_text = L"Нажмите «ОБНОВИТЬ» для автоматической установки (" +
                                    std::to_wstring((need_engine ? 1 : 0) + missing_or_diff) + L" комп.)";
            } else if (can_play_locally) {
                prog_.has_pending_update = false;
                prog_.stage = PipelineStage::Done;
                prog_.progress = 1.0;
                prog_.cta = CtaMode::Play;
                prog_.status_text = offline ? L"Офлайн-режим: готово к запуску" : L"Готово к запуску";
                prog_.detail_text = offline ? L"Нет связи с сервером обновлений — локальные файлы в порядке"
                                            : L"Все компоненты актуальны (" + prog_.version_badge + L")";
            } else {
                prog_.stage = PipelineStage::Error;
                prog_.progress = 0.0;
                prog_.cta = CtaMode::Retry;
                prog_.status_text = offline ? L"Офлайн: движок Godot не найден" : L"Требуется установка файлов игры";
                prog_.detail_text = L"Укажите источник обновлений в release_config.json или установите Godot 4";
            }
            return;
        }

        // -------------------------------------------------------------------
        // JOB 2 & 3: SYNC / UPDATE OR FULL SHA-256 VERIFY & REPAIR
        // -------------------------------------------------------------------
        if (kind == JobKind::SyncAndUpdate || kind == JobKind::VerifyAndRepair) {
            const bool full_hash_mode = (kind == JobKind::VerifyAndRepair);
            int checked = 0;
            int repaired = 0;
            std::vector<ManifestFileEntry> to_download;

            // Optional launcher self-update on SyncAndUpdate
            if (!full_hash_mode && has_manifest && !offline) {
                if (check_launcher_self_update(idir, m)) {
                    set_progress(PipelineStage::Done, 1.0, L"Обновление лаунчера...", L"Перезапуск обновлённой версии...");
                    return;
                }
            }

            // 1) Engine check
            bool need_eng = has_manifest && engine_needs_download(idir, m, full_hash_mode);
            if (!m.engine_version.empty() && !is_placeholder_url(m.engine_url)) checked++;

            // 2) File scan (fast size check vs full CNG SHA-256 verification!)
            const size_t nfiles = all_entries.size();
            for (size_t i = 0; i < nfiles; ++i) {
                if (cancel_flag_.load()) {
                    set_job_cancelled();
                    return;
                }
                const auto &fe = all_entries[i];
                fs::path safe_rel;
                if (!is_safe_manifest_relpath(fe.rel_path, safe_rel)) continue;
                fs::path fp = idir / safe_rel;
                checked++;

                double frac = 0.05 + 0.25 * (static_cast<double>(i + 1) / std::max<double>(1.0, static_cast<double>(nfiles)));
                set_progress(full_hash_mode ? PipelineStage::Verify : PipelineStage::Analyze, frac,
                             full_hash_mode ? L"Проверка SHA-256 файлов..." : L"Анализ файлов...",
                             utf8_w(fe.rel_path));

                bool broken = false;
                if (!file_exists_regular(fp)) {
                    broken = true;
                } else if (fe.size > 0 && get_file_size_u64(fp) != fe.size) {
                    broken = true;
                } else if (full_hash_mode && !fe.sha256.empty()) {
                    std::string got;
                    if (!pw_net::sha256_file(fp, got, &cancel_flag_, nullptr) || got != fe.sha256) {
                        broken = true;
                    }
                }
                if (broken && !is_placeholder_url(fe.url)) {
                    to_download.push_back(fe);
                }
            }

            // Fail cleanly if offline and missing/corrupt files need remote download
            if (offline && (need_eng || !to_download.empty())) {
                std::wstring err = L"Нет подключения к серверу обновлений. Повреждено/отсутствует файлов: " +
                                   std::to_wstring((need_eng ? 1 : 0) + to_download.size());
                set_job_error(err, kind);
                return;
            }

            // 3) Auto-download & unpack pinned Godot runtime if needed
            if (need_eng) {
                std::string err;
                if (!download_and_install_engine(idir, m, err)) {
                    if (err == "PAUSED") { set_job_paused(kind); return; }
                    if (cancel_flag_.load()) { set_job_cancelled(); return; }
                    set_job_error(utf8_w(err), kind);
                    return;
                }
                repaired++;
                refresh_engine_badge();
            }

            // 4) Download ONLY missing or corrupt files
            const size_t dl_n = to_download.size();
            for (size_t i = 0; i < dl_n; ++i) {
                if (cancel_flag_.load()) { set_job_cancelled(); return; }
                double base_f = 0.35 + 0.60 * (static_cast<double>(i) / std::max<double>(1.0, static_cast<double>(dl_n)));
                double span_f = 0.60 / std::max<double>(1.0, static_cast<double>(dl_n));
                std::string err;
                if (!download_verified_file(idir, to_download[i], base_f, span_f, err)) {
                    if (err == "PAUSED") { set_job_paused(kind); return; }
                    if (cancel_flag_.load()) { set_job_cancelled(); return; }
                    set_job_error(utf8_w(err), kind);
                    return;
                }
                repaired++;
            }

            std::wstring rep_txt = L"Проверено " + std::to_wstring(checked) + L" / Восстановлено " + std::to_wstring(repaired);
            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.files_checked = checked;
                prog_.files_repaired = repaired;
                prog_.verify_report = rep_txt;
                prog_.has_pending_update = false;
                prog_.job_active = false;
                prog_.job_succeeded = true;
                prog_.stage = PipelineStage::Done;
                prog_.progress = 1.0;
                prog_.cta = CtaMode::Play;
                prog_.status_text = L"Готово к запуску";
                prog_.detail_text = full_hash_mode ? (L"Проверка целостности: " + rep_txt)
                                                   : (repaired > 0 ? (L"Обновление установлено (" + rep_txt + L")")
                                                                   : L"Все файлы актуальны и проверены");
            }
            load_background_art();
            log_line("Job finished OK: " + wide_u8(rep_txt));
            update_ui_async();
            return;
        }

        // -------------------------------------------------------------------
        // JOB 4: PREPARE CACHE (--import in background) & LAUNCH GODOT
        // -------------------------------------------------------------------
        if (kind == JobKind::PrepareAndLaunch) {
            std::wstring godot_exe = find_local_runtime_godot(idir, m.engine_exe_relpath);
            if (godot_exe.empty()) godot_exe = find_system_godot_fallback(idir);

            // If Godot still missing and manifest has valid engine_url, download it now automatically!
            if (godot_exe.empty() && has_manifest && !offline && !is_placeholder_url(m.engine_url)) {
                std::string err;
                if (!download_and_install_engine(idir, m, err)) {
                    if (err == "PAUSED") { set_job_paused(kind); return; }
                    set_job_error(utf8_w(err), kind);
                    return;
                }
                godot_exe = find_local_runtime_godot(idir, m.engine_exe_relpath);
                refresh_engine_badge();
            }

            if (godot_exe.empty()) {
                set_job_error(L"Движок Godot 4 не найден. Подключитесь к сети для автозагрузки или укажите GODOT_PATH.", kind);
                return;
            }

            bool use_pck = (!m.game_pck_relpath.empty() && file_exists_regular(idir / utf8_w(m.game_pck_relpath)));
            if (!use_pck && file_exists_regular(idir / L"project.godot")) {
                std::string stamp = compute_project_cache_stamp(idir, godot_exe);
                std::string stored = read_file_str(idir / L".godot" / L".pw_launcher_stamp");
                bool need_import = cli_.force_reimport || !is_godot_cache_valid(idir) || (stored != stamp);
                if (need_import) {
                    set_progress(PipelineStage::Extract, 0.50,
                                 L"Подготовка кэша и нативного модуля Godot 4...",
                                 L"Можно свернуть окно — игра запустится автоматически после завершения");
                    fs::path dot_g = idir / L".godot";
                    if (cli_.force_reimport) {
                        fs::remove_all(dot_g, ec);
                    } else if (fs::exists(dot_g, ec)) {
                        fs::remove(dot_g / L"extension_list.cfg", ec);
                        fs::remove(dot_g / L"global_script_class_cache.cfg", ec);
                        fs::remove(dot_g / L"uid_cache.bin", ec);
                    }
                    if (!run_godot_import_headless(godot_exe, idir)) {
                        set_job_cancelled();
                        return;
                    }
                    if (!is_godot_cache_valid(idir)) {
                        fs::remove_all(dot_g, ec);
                        run_godot_import_headless(godot_exe, idir);
                    }
                    if (is_godot_cache_valid(idir)) {
                        write_file_atomic(dot_g / L".pw_launcher_stamp", stamp);
                    }
                }
            }

            // Build launch command with renderer & window mode settings
            std::wstring args = L"\"" + godot_exe + L"\"";
            if (use_pck) {
                args += L" --main-pack \"" + (idir / utf8_w(m.game_pck_relpath)).wstring() + L"\"";
            } else {
                args += L" --path \"" + idir.wstring() + L"\"";
            }
            if (settings_.renderer == "opengl3" || settings_.renderer == "compatibility") {
                args += L" --rendering-driver opengl3 --rendering-method gl_compatibility";
            } else {
                args += L" --rendering-driver vulkan --rendering-method forward_plus";
            }
            if (settings_.window_mode == "fullscreen") {
                args += L" --fullscreen";
            } else if (settings_.window_mode == "borderless") {
                args += L" --windowed --borderless";
            } else {
                args += L" --windowed";
            }

            if (cli_.no_launch) {
                set_progress(PipelineStage::Done, 1.0, L"Готово к запуску", L"Тестовый режим (--no-launch)");
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.job_active = false;
                prog_.job_succeeded = true;
                prog_.cta = CtaMode::Play;
                return;
            }

            log_line("Launching game: " + wide_u8(args));
            std::vector<wchar_t> margs(args.begin(), args.end());
            margs.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(godot_exe.c_str(), margs.data(), nullptr, nullptr, FALSE,
                                0, nullptr, idir.c_str(), &si, &pi)) {
                set_job_error(L"Не удалось запустить процесс Godot 4 (код " + std::to_wstring(GetLastError()) + L").", kind);
                return;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);

            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.job_active = false;
                prog_.job_succeeded = true;
                prog_.stage = PipelineStage::Done;
                prog_.progress = 1.0;
                prog_.cta = CtaMode::Play;
                prog_.status_text = L"Игра запущена";
                prog_.detail_text = L"Лаунчер можно закрыть или свернуть";
            }
            update_ui_async();
        }
    }

    void set_job_error(const std::wstring &msg, JobKind kind) {
        log_line("ERROR: " + wide_u8(msg));
        last_failed_job_ = kind;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_active = false;
            prog_.job_succeeded = false;
            prog_.job_paused = false;
            prog_.stage = PipelineStage::Error;
            prog_.cta = CtaMode::Retry;
            prog_.last_error = msg;
            prog_.status_text = L"Ошибка операции";
            prog_.detail_text = msg;
        }
        update_ui_async();
    }

    void set_job_cancelled() {
        log_line("Job cancelled by user.");
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_active = false;
            prog_.job_paused = false;
            prog_.stage = PipelineStage::Idle;
            prog_.cta = prog_.has_pending_update ? CtaMode::Update : CtaMode::Play;
            prog_.status_text = L"Загрузка отменена";
            prog_.detail_text = L"Частичные файлы сохранены для быстрой докачки";
        }
        update_ui_async();
    }

    void set_job_paused(JobKind kind) {
        log_line("Job paused by user (partial preserved for HTTP Range resume).");
        last_failed_job_ = kind;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.job_active = false;
            prog_.job_paused = true;
            prog_.cta = CtaMode::Update;
            prog_.status_text = L"Пауза (готово к докачке)";
            prog_.detail_text = L"Нажмите «Продолжить» или «ОБНОВИТЬ» для возобновления с места остановки";
        }
        update_ui_async();
    }

    void write_test_result_json() {
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }
        pw_json::Value root = pw_json::Value::make_object();
        root.obj["ok"] = pw_json::Value::make_bool(snap.job_succeeded);
        root.obj["offline_mode"] = pw_json::Value::make_bool(snap.offline_mode);
        root.obj["files_checked"] = pw_json::Value::make_int(snap.files_checked);
        root.obj["files_repaired"] = pw_json::Value::make_int(snap.files_repaired);
        root.obj["files_downloaded"] = pw_json::Value::make_int(snap.files_downloaded);
        root.obj["engine_downloaded"] = pw_json::Value::make_bool(snap.engine_downloaded);
        root.obj["engine_extracted"] = pw_json::Value::make_bool(snap.engine_extracted);
        root.obj["used_range_resume"] = pw_json::Value::make_bool(snap.used_range_resume);
        root.obj["minimize_tray_tested"] = pw_json::Value::make_bool(test_min_passed_);
        root.obj["status_text"] = pw_json::Value::make_string(wide_u8(snap.status_text));
        root.obj["detail_text"] = pw_json::Value::make_string(wide_u8(snap.detail_text));
        root.obj["verify_report"] = pw_json::Value::make_string(wide_u8(snap.verify_report));
        root.obj["last_error"] = pw_json::Value::make_string(wide_u8(snap.last_error));
        write_file_atomic(fs::path(settings_.install_dir) / L"user_data" / L"launcher_test_result.json", pw_json::dump(root));
    }

    // -----------------------------------------------------------------------
    // Capture Rendered Client Area to PNG (for visual UI QA!)
    // -----------------------------------------------------------------------
    bool capture_window_to_png(const fs::path &out_png) {
        if (!hwnd_) return false;
        HDC wdc = GetDC(hwnd_);
        HDC mdc = CreateCompatibleDC(wdc);
        HBITMAP bmp = CreateCompatibleBitmap(wdc, kWinW, kWinH);
        HGDIOBJ old = SelectObject(mdc, bmp);
        paint_to_dc(mdc);
        SelectObject(mdc, old);
        ReleaseDC(hwnd_, wdc);

        bool ok = false;
        Gdiplus::Bitmap gbmp(bmp, nullptr);
        UINT num = 0, sz = 0;
        Gdiplus::GetImageEncodersSize(&num, &sz);
        if (sz > 0) {
            std::vector<uint8_t> buf(sz);
            auto *encoders = reinterpret_cast<Gdiplus::ImageCodecInfo *>(buf.data());
            if (Gdiplus::GetImageEncoders(num, sz, encoders) == Gdiplus::Ok) {
                for (UINT i = 0; i < num; ++i) {
                    if (std::wcscmp(encoders[i].MimeType, L"image/png") == 0) {
                        std::error_code ec;
                        fs::create_directories(out_png.parent_path(), ec);
                        ok = (gbmp.Save(out_png.c_str(), &encoders[i].Clsid, nullptr) == Gdiplus::Ok);
                        break;
                    }
                }
            }
        }
        DeleteObject(bmp);
        DeleteDC(mdc);
        return ok;
    }

    // -----------------------------------------------------------------------
    // Layout & Custom GDI / GDI+ War Thunder Digital HQ Rendering
    // -----------------------------------------------------------------------
    void rebuild_buttons() {
        buttons_.clear();
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }

        // Top Bar Controls
        buttons_.push_back({BTN_CLOSE,    {kWinW - 44, 10, kWinW - 12, 40}, L"X", true, true});
        buttons_.push_back({BTN_MINIMIZE, {kWinW - 80, 10, kWinW - 48, 40}, L"_", true, true});
        buttons_.push_back({BTN_TRAY,     {kWinW - 148, 10, kWinW - 84, 40}, L"В ТРЕЙ", true, true});
        buttons_.push_back({BTN_SETTINGS, {kWinW - 252, 10, kWinW - 154, 40}, L"НАСТРОЙКИ", true, true});
        buttons_.push_back({BTN_LANG,     {kWinW - 300, 10, kWinW - 258, 40}, L"RU", true, true});

        // Bottom Download & Launch Bar Controls
        std::wstring cta_lbl = L"ИГРАТЬ";
        bool cta_en = true;
        switch (snap.cta) {
            case CtaMode::Play:      cta_lbl = L"ИГРАТЬ"; break;
            case CtaMode::Update:    cta_lbl = snap.job_paused ? L"ПРОДОЛЖИТЬ" : L"ОБНОВИТЬ"; break;
            case CtaMode::Retry:     cta_lbl = L"ПОВТОРИТЬ"; break;
            case CtaMode::Busy:      cta_lbl = L"ЗАГРУЗКА..."; cta_en = false; break;
            case CtaMode::Launching: cta_lbl = L"ЗАПУСК..."; cta_en = false; break;
        }
        buttons_.push_back({BTN_CTA, {kWinW - 224, kWinH - 86, kWinW - 20, kWinH - 22}, cta_lbl, !settings_open_, cta_en});

        bool show_job_ctl = (snap.job_active || snap.job_paused);
        buttons_.push_back({BTN_PAUSE,  {kWinW - 344, kWinH - 54, kWinW - 242, kWinH - 24},
                            snap.job_paused ? L"Продолжить" : L"Пауза", !settings_open_ && show_job_ctl, true});
        buttons_.push_back({BTN_CANCEL, {kWinW - 444, kWinH - 54, kWinW - 352, kWinH - 24},
                            L"Отмена", !settings_open_ && show_job_ctl, true});

        // Settings Modal Overlay Buttons
        if (settings_open_) {
            const int mx = 170, my = 86, mw = 640, mh = 446;
            buttons_.push_back({BTN_SET_CLOSE,     {mx + mw - 110, my + mh - 50, mx + mw - 20, my + mh - 18}, L"Закрыть", true, true});
            buttons_.push_back({BTN_SET_VERIFY,    {mx + 22, my + 72, mx + 250, my + 108}, L"ПРОВЕРИТЬ ФАЙЛЫ (SHA-256)", true, !snap.job_active});
            buttons_.push_back({BTN_SET_BROWSE_DIR,{mx + mw - 120, my + 144, mx + mw - 22, my + 174}, L"Обзор...", true, !snap.job_active});
            buttons_.push_back({BTN_SET_RENDERER,  {mx + 210, my + 194, mx + 450, my + 224}, renderer_label(), true, true});
            buttons_.push_back({BTN_SET_WINMODE,   {mx + 210, my + 236, mx + 450, my + 266}, winmode_label(), true, true});
            buttons_.push_back({BTN_SET_AUTOCHECK, {mx + 22, my + 286, mx + 480, my + 314}, L"Автопроверка обновлений при старте (быстрая)", true, true});
            buttons_.push_back({BTN_SET_OPEN_GAME, {mx + 22, my + 340, mx + 192, my + 372}, L"Папка игры", true, true});
            buttons_.push_back({BTN_SET_OPEN_SAVES,{mx + 204, my + 340, mx + 384, my + 372}, L"Папка сохранений", true, true});
            buttons_.push_back({BTN_SET_OPEN_LOGS, {mx + 396, my + 340, mx + 520, my + 372}, L"Логи", true, true});
        }
    }

    std::wstring renderer_label() const {
        if (settings_.renderer == "opengl3") return L"OpenGL 3";
        if (settings_.renderer == "compatibility") return L"Compatibility (OpenGL)";
        return L"Vulkan (Forward+)";
    }

    std::wstring winmode_label() const {
        if (settings_.window_mode == "fullscreen") return L"На весь экран";
        if (settings_.window_mode == "borderless") return L"Без рамок";
        return L"Оконный";
    }

    static void fill_rect_col(HDC dc, RECT rc, COLORREF col) {
        HBRUSH br = CreateSolidBrush(col);
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }

    static void frame_rect_col(HDC dc, RECT rc, COLORREF col) {
        HBRUSH br = CreateSolidBrush(col);
        FrameRect(dc, &rc, br);
        DeleteObject(br);
    }

    void draw_button(HDC dc, const UiButton &b, bool is_cta = false, bool accent_danger = false) {
        if (!b.visible) return;
        bool hov = (hover_btn_ == b.id && b.enabled);
        COLORREF bg = COL_BG_CARD;
        COLORREF bd = COL_BORDER;
        COLORREF fg = b.enabled ? COL_TEXT_PRI : COL_TEXT_MUTED;
        if (is_cta) {
            if (!b.enabled) {
                bg = RGB(82, 62, 24);
                bd = COL_AMBER_DARK;
                fg = RGB(190, 175, 145);
            } else {
                bg = hov ? COL_AMBER_HOVER : COL_AMBER;
                bd = RGB(255, 210, 100);
                fg = COL_TEXT_DARK;
            }
        } else if (accent_danger && hov) {
            bg = RGB(165, 36, 36);
            bd = COL_RED;
        } else if (b.id == BTN_SET_VERIFY) {
            bg = hov ? RGB(54, 42, 18) : RGB(38, 30, 14);
            bd = COL_AMBER;
            fg = COL_AMBER;
        } else if (hov) {
            bg = COL_BG_HOVER;
            bd = COL_AMBER;
        }

        fill_rect_col(dc, b.rc, bg);
        frame_rect_col(dc, b.rc, bd);

        if (b.id == BTN_SET_AUTOCHECK) {
            // Draw custom checkbox square on left
            RECT cb{b.rc.left + 8, b.rc.top + 6, b.rc.left + 24, b.rc.top + 22};
            fill_rect_col(dc, cb, settings_.auto_check_updates ? COL_AMBER : COL_BG_DARK);
            frame_rect_col(dc, cb, settings_.auto_check_updates ? COL_AMBER : COL_BORDER_HI);
            if (settings_.auto_check_updates) {
                RECT inner{cb.left + 4, cb.top + 4, cb.right - 4, cb.bottom - 4};
                fill_rect_col(dc, inner, COL_TEXT_DARK);
            }
            SelectObject(dc, f_body_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT tr{b.rc.left + 34, b.rc.top, b.rc.right - 6, b.rc.bottom};
            DrawTextW(dc, b.text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            return;
        }

        SelectObject(dc, is_cta ? f_cta_ : (b.id == BTN_SETTINGS || b.id == BTN_TRAY || b.id == BTN_LANG ? f_mono_b_ : f_body_b_));
        SetTextColor(dc, fg);
        DrawTextW(dc, b.text.c_str(), -1, const_cast<RECT *>(&b.rc), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    void paint_to_dc(HDC dc) {
        rebuild_buttons();
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }

        RECT full{0, 0, kWinW, kWinH};
        fill_rect_col(dc, full, COL_BG_DARK);
        SetBkMode(dc, TRANSPARENT);

        // 1. TOP BAR (52px)
        RECT top_bar{0, 0, kWinW, 52};
        fill_rect_col(dc, top_bar, COL_BG_PANEL);
        RECT top_strip{0, 0, kWinW, 2};
        fill_rect_col(dc, top_strip, COL_AMBER);
        RECT top_div{0, 51, kWinW, 52};
        fill_rect_col(dc, top_div, COL_BORDER);

        // Logo amber diamond bar + PIXEL-WAR
        RECT logo_bar{18, 14, 24, 38};
        fill_rect_col(dc, logo_bar, COL_AMBER);
        SelectObject(dc, f_logo_);
        SetTextColor(dc, COL_TEXT_PRI);
        RECT logo_rc{34, 10, 210, 42};
        DrawTextW(dc, L"PIXEL-WAR", -1, &logo_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Version badge
        RECT ver_rc{188, 15, 266, 37};
        fill_rect_col(dc, ver_rc, COL_BG_CARD);
        frame_rect_col(dc, ver_rc, COL_BORDER);
        SelectObject(dc, f_mono_b_);
        SetTextColor(dc, COL_AMBER);
        DrawTextW(dc, snap.version_badge.c_str(), -1, &ver_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Engine / Network status badge
        RECT eng_rc{276, 15, 480, 37};
        fill_rect_col(dc, eng_rc, COL_BG_CARD);
        frame_rect_col(dc, eng_rc, snap.offline_mode ? COL_AMBER_DARK : COL_BORDER);
        SelectObject(dc, f_mono_);
        SetTextColor(dc, snap.offline_mode ? COL_AMBER : COL_GREEN);
        std::wstring e_lbl = snap.engine_badge + (snap.offline_mode ? L" [ОФЛАЙН]" : L"");
        DrawTextW(dc, e_lbl.c_str(), -1, &eng_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // 2. MAIN BODY SPLIT: LEFT TACTICAL ART BANNER (x: 16..636, y: 64..478)
        RECT art_rc{16, 64, 638, 478};
        fill_rect_col(dc, art_rc, RGB(11, 15, 22));
        {
            Gdiplus::Graphics g(dc);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.SetClip(Gdiplus::Rect(static_cast<INT>(art_rc.left), static_cast<INT>(art_rc.top),
                                    static_cast<INT>(art_rc.right - art_rc.left), static_cast<INT>(art_rc.bottom - art_rc.top)));
            if (bg_image_) {
                int bw = static_cast<int>(bg_image_->GetWidth());
                int bh = static_cast<int>(bg_image_->GetHeight());
                int rw = art_rc.right - art_rc.left;
                int rh = art_rc.bottom - art_rc.top;
                double scale = std::max(static_cast<double>(rw) / std::max(1, bw),
                                        static_cast<double>(rh) / std::max(1, bh));
                int dw = static_cast<int>(bw * scale);
                int dh = static_cast<int>(bh * scale);
                int dx = art_rc.left + (rw - dw) / 2;
                int dy = art_rc.top + (rh - dh) / 2;
                g.DrawImage(bg_image_, dx, dy, dw, dh);
            }
            // Tactical dark vignette + radar grid overlay (War Thunder / Digital HQ aesthetic)
            Gdiplus::LinearGradientBrush grad(
                Gdiplus::Point(art_rc.left, art_rc.top),
                Gdiplus::Point(art_rc.left, art_rc.bottom),
                Gdiplus::Color(150, 14, 17, 23),
                Gdiplus::Color(235, 12, 15, 21)
            );
            g.FillRectangle(&grad, static_cast<INT>(art_rc.left), static_cast<INT>(art_rc.top),
                            static_cast<INT>(art_rc.right - art_rc.left), static_cast<INT>(art_rc.bottom - art_rc.top));

            Gdiplus::Pen grid_pen(Gdiplus::Color(32, 245, 158, 11), 1.0f);
            for (int gx = static_cast<int>(art_rc.left) + 40; gx < static_cast<int>(art_rc.right); gx += 64) {
                g.DrawLine(&grid_pen, static_cast<INT>(gx), static_cast<INT>(art_rc.top), static_cast<INT>(gx), static_cast<INT>(art_rc.bottom));
            }
            for (int gy = static_cast<int>(art_rc.top) + 40; gy < static_cast<int>(art_rc.bottom); gy += 64) {
                g.DrawLine(&grid_pen, static_cast<INT>(art_rc.left), static_cast<INT>(gy), static_cast<INT>(art_rc.right), static_cast<INT>(gy));
            }
            // Tactical reticle ring
            Gdiplus::Pen ring_pen(Gdiplus::Color(48, 245, 158, 11), 1.2f);
            g.DrawEllipse(&ring_pen, static_cast<INT>(art_rc.left + 350), static_cast<INT>(art_rc.top + 70), 210, 210);
            g.DrawEllipse(&ring_pen, static_cast<INT>(art_rc.left + 395), static_cast<INT>(art_rc.top + 115), 120, 120);
        }
        frame_rect_col(dc, art_rc, COL_BORDER);

        // Overlay tactical banner text inside Art panel
        RECT op_tag{art_rc.left + 20, art_rc.top + 20, art_rc.left + 250, art_rc.top + 42};
        fill_rect_col(dc, op_tag, RGB(34, 26, 12));
        frame_rect_col(dc, op_tag, COL_AMBER);
        SelectObject(dc, f_mono_b_);
        SetTextColor(dc, COL_AMBER);
        DrawTextW(dc, L"ОПЕРАЦИЯ: ЦИФРОВОЙ ШТАБ", -1, &op_tag, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        SelectObject(dc, f_logo_);
        SetTextColor(dc, COL_TEXT_PRI);
        RECT hero_t{art_rc.left + 20, art_rc.bottom - 148, art_rc.right - 20, art_rc.bottom - 114};
        DrawTextW(dc, L"ГЛОБАЛЬНАЯ ТАКТИЧЕСКАЯ СТРАТЕГИЯ", -1, &hero_t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(dc, f_body_);
        SetTextColor(dc, COL_TEXT_SEC);
        RECT hero_d{art_rc.left + 20, art_rc.bottom - 110, art_rc.right - 40, art_rc.bottom - 58};
        DrawTextW(dc, L"Ядро C++20 GDExtension, синхронный мультиплеер ENet + Radmin VPN, мировая торговля, дипломатия, авиация и флот.",
                  -1, &hero_d, DT_LEFT | DT_WORDBREAK);

        // Quick telemetry strip inside bottom of Art panel
        const wchar_t *pills[3][2] = {
            {L"РЕНДЕРЕР", renderer_label().c_str()},
            {L"РЕЖИМ ОКНА", winmode_label().c_str()},
            {L"ЦЕЛОСТНОСТЬ", snap.verify_report.empty() ? L"Быстрая проверка ОК" : snap.verify_report.c_str()},
        };
        int px = art_rc.left + 20;
        for (int i = 0; i < 3; ++i) {
            int pw = (i == 2) ? 240 : 164;
            RECT prc{px, art_rc.bottom - 48, px + pw, art_rc.bottom - 12};
            fill_rect_col(dc, prc, RGB(18, 23, 31));
            frame_rect_col(dc, prc, COL_BORDER);
            SelectObject(dc, f_small_);
            SetTextColor(dc, COL_TEXT_MUTED);
            RECT pt{prc.left + 8, prc.top + 3, prc.right - 6, prc.top + 16};
            DrawTextW(dc, pills[i][0], -1, &pt, DT_LEFT | DT_SINGLELINE);
            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT pv{prc.left + 8, prc.top + 17, prc.right - 6, prc.bottom - 2};
            DrawTextW(dc, pills[i][1], -1, &pv, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            px += pw + 10;
        }

        // 3. RIGHT NEWS / PATCHNOTES PANEL (x: 650..964, y: 64..478)
        RECT news_rc{650, 64, kWinW - 16, 478};
        fill_rect_col(dc, news_rc, COL_BG_PANEL);
        frame_rect_col(dc, news_rc, COL_BORDER);
        RECT news_hdr{news_rc.left, news_rc.top, news_rc.right, news_rc.top + 34};
        fill_rect_col(dc, news_hdr, COL_BG_CARD);
        RECT news_hl{news_rc.left, news_hdr.bottom - 1, news_rc.right, news_hdr.bottom};
        fill_rect_col(dc, news_hl, COL_BORDER);
        SelectObject(dc, f_head_);
        SetTextColor(dc, COL_AMBER);
        RECT nh_txt{news_hdr.left + 12, news_hdr.top, news_hdr.right - 12, news_hdr.bottom};
        DrawTextW(dc, L"НОВОСТИ И ПАТЧНОУТЫ", -1, &nh_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int ny = news_hdr.bottom + 10;
        for (size_t i = 0; i < snap.news.size() && ny + 86 <= news_rc.bottom - 6; ++i) {
            const auto &ni = snap.news[i];
            RECT card{news_rc.left + 10, ny, news_rc.right - 10, ny + 86};
            fill_rect_col(dc, card, COL_BG_CARD);
            frame_rect_col(dc, card, COL_BORDER);
            RECT accent_l{card.left, card.top, card.left + 3, card.bottom};
            fill_rect_col(dc, accent_l, i == 0 ? COL_AMBER : COL_BORDER_HI);

            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_AMBER);
            RECT meta_rc{card.left + 10, card.top + 6, card.right - 8, card.top + 20};
            std::wstring meta = ni.tag + (ni.date.empty() ? L"" : (L"  |  " + ni.date));
            DrawTextW(dc, meta.c_str(), -1, &meta_rc, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

            SelectObject(dc, f_body_b_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT nt_rc{card.left + 10, card.top + 22, card.right - 8, card.top + 40};
            DrawTextW(dc, ni.title.c_str(), -1, &nt_rc, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

            SelectObject(dc, f_small_);
            SetTextColor(dc, COL_TEXT_SEC);
            RECT ns_rc{card.left + 10, card.top + 42, card.right - 8, card.bottom - 4};
            DrawTextW(dc, ni.summary.c_str(), -1, &ns_rc, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
            ny += 94;
        }

        // 4. BOTTOM DOWNLOAD & PLAY BAR (y: 490..620)
        RECT bot_rc{0, 490, kWinW, kWinH};
        fill_rect_col(dc, bot_rc, COL_BG_PANEL);
        RECT bot_top{0, 490, kWinW, 491};
        fill_rect_col(dc, bot_top, COL_BORDER);

        // 5-Stage Stepper: Анализ -> Скачивание -> Проверка -> Распаковка -> Готово
        const wchar_t *stages[5] = {L"АНАЛИЗ", L"СКАЧИВАНИЕ", L"ПРОВЕРКА", L"РАСПАКОВКА", L"ГОТОВО"};
        int cur_st = static_cast<int>(snap.stage);
        int sx_pos = 20;
        for (int i = 0; i < 5; ++i) {
            int st_id = i + 1;
            bool is_cur = (cur_st == st_id);
            bool is_done = (cur_st > st_id && cur_st <= 5) || (cur_st == 5 && st_id == 5);
            RECT sbox{sx_pos, 502, sx_pos + 110, 522};
            fill_rect_col(dc, sbox, is_cur ? RGB(48, 36, 12) : (is_done ? RGB(16, 40, 26) : COL_BG_DARK));
            frame_rect_col(dc, sbox, is_cur ? COL_AMBER : (is_done ? COL_GREEN : COL_BORDER));
            SelectObject(dc, f_mono_b_);
            SetTextColor(dc, is_cur ? COL_AMBER : (is_done ? COL_GREEN : COL_TEXT_MUTED));
            DrawTextW(dc, stages[i], -1, &sbox, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            sx_pos += 118;
        }

        // Progress Bar Track (x: 20..734, y: 532..546)
        RECT track{20, 532, kWinW - 246, 546};
        fill_rect_col(dc, track, COL_BG_DARK);
        frame_rect_col(dc, track, COL_BORDER);
        int tw = track.right - track.left - 2;
        if (snap.stage == PipelineStage::Analyze && snap.job_active) {
            int seg_w = 140;
            int offset = ((anim_tick_ * 14) % (tw + seg_w)) - seg_w;
            RECT fill_r{std::max(track.left + 1, track.left + 1 + offset), track.top + 1,
                        std::min(track.right - 1, track.left + 1 + offset + seg_w), track.bottom - 1};
            if (fill_r.right > fill_r.left) fill_rect_col(dc, fill_r, COL_AMBER);
        } else {
            int fw = static_cast<int>(std::round(std::clamp(snap.progress, 0.0, 1.0) * tw));
            if (fw > 0) {
                RECT fill_r{track.left + 1, track.top + 1, track.left + 1 + fw, track.bottom - 1};
                COLORREF bcol = (snap.stage == PipelineStage::Error) ? COL_RED
                              : (snap.stage == PipelineStage::Done ? COL_GREEN : COL_AMBER);
                fill_rect_col(dc, fill_r, bcol);
            }
        }

        // Status, Speed & Remaining telemetry lines
        SelectObject(dc, f_body_b_);
        SetTextColor(dc, snap.stage == PipelineStage::Error ? COL_RED : COL_TEXT_PRI);
        RECT st_rc{20, 554, kWinW - 460, 574};
        int pct = std::clamp(static_cast<int>(std::round(snap.progress * 100.0)), 0, 100);
        std::wstring st_full = snap.status_text;
        if (snap.job_active && snap.stage != PipelineStage::Analyze) {
            st_full += L" (" + std::to_wstring(pct) + L"%)";
        }
        DrawTextW(dc, st_full.c_str(), -1, &st_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        SelectObject(dc, f_mono_);
        SetTextColor(dc, COL_TEXT_SEC);
        RECT det_rc{20, 578, kWinW - 460, 600};
        std::wstring det_full = snap.detail_text;
        if (snap.job_active && snap.speed_mbps > 0.01) {
            wchar_t sp_buf[64];
            std::swprintf(sp_buf, std::size(sp_buf), L"%.2f МБ/с  |  ", snap.speed_mbps);
            det_full = std::wstring(sp_buf) + det_full;
        }
        DrawTextW(dc, det_full.c_str(), -1, &det_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Draw top & bottom buttons (before settings modal backdrop)
        for (const auto &b : buttons_) {
            if (b.id >= 20) continue;
            draw_button(dc, b, b.id == BTN_CTA, b.id == BTN_CLOSE);
        }

        // 5. SETTINGS MODAL OVERLAY (when open)
        if (settings_open_) {
            {
                Gdiplus::Graphics g(dc);
                Gdiplus::SolidBrush scrim(Gdiplus::Color(185, 8, 10, 14));
                g.FillRectangle(&scrim, 0, 52, kWinW, kWinH - 52);
            }
            RECT mod{170, 86, 810, 532};
            fill_rect_col(dc, mod, COL_BG_PANEL);
            frame_rect_col(dc, mod, COL_AMBER);
            RECT mhdr{mod.left, mod.top, mod.right, mod.top + 44};
            fill_rect_col(dc, mhdr, COL_BG_CARD);
            RECT mhl{mod.left, mhdr.bottom - 1, mod.right, mhdr.bottom};
            fill_rect_col(dc, mhl, COL_BORDER);

            SelectObject(dc, f_head_);
            SetTextColor(dc, COL_AMBER);
            RECT mt{mhdr.left + 20, mhdr.top, mhdr.right - 20, mhdr.bottom};
            DrawTextW(dc, L"НАСТРОЙКИ ЛАУНЧЕРА И ПРОВЕРКА ФАЙЛОВ", -1, &mt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Verify report beside button
            SelectObject(dc, f_mono_);
            SetTextColor(dc, snap.verify_report.empty() ? COL_TEXT_SEC : COL_GREEN);
            RECT vr{mod.left + 266, mod.top + 74, mod.right - 20, mod.top + 108};
            std::wstring vtxt = snap.verify_report.empty()
                ? L"Проверяет SHA-256 всех файлов, .pck, .dll и runtime Godot"
                : snap.verify_report;
            DrawTextW(dc, vtxt.c_str(), -1, &vr, DT_LEFT | DT_WORDBREAK);

            // Install folder field
            SelectObject(dc, f_small_);
            SetTextColor(dc, COL_TEXT_SEC);
            RECT dlbl{mod.left + 22, mod.top + 124, mod.right - 22, mod.top + 142};
            DrawTextW(dc, L"ПАПКА УСТАНОВКИ ИГРЫ:", -1, &dlbl, DT_LEFT | DT_SINGLELINE);

            RECT dbox{mod.left + 22, mod.top + 144, mod.right - 128, mod.top + 174};
            fill_rect_col(dc, dbox, COL_BG_DARK);
            frame_rect_col(dc, dbox, COL_BORDER);
            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT dtxt{dbox.left + 8, dbox.top, dbox.right - 8, dbox.bottom};
            DrawTextW(dc, settings_.install_dir.c_str(), -1, &dtxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

            // Renderer & Window mode labels
            SelectObject(dc, f_body_);
            SetTextColor(dc, COL_TEXT_SEC);
            RECT rlbl{mod.left + 22, mod.top + 196, mod.left + 204, mod.top + 224};
            DrawTextW(dc, L"Графический рендерер:", -1, &rlbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            RECT wlbl{mod.left + 22, mod.top + 238, mod.left + 204, mod.top + 266};
            DrawTextW(dc, L"Режим окна игры:", -1, &wlbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Draw modal buttons
            for (const auto &b : buttons_) {
                if (b.id < 20) continue;
                draw_button(dc, b, false, false);
            }
        }

        // Crisp 1px outer frame
        frame_rect_col(dc, full, COL_BORDER);
    }

    // -----------------------------------------------------------------------
    // Button Actions
    // -----------------------------------------------------------------------
    void handle_button_click(int id) {
        switch (id) {
            case BTN_CLOSE:
                request_close();
                break;
            case BTN_MINIMIZE:
                ShowWindow(hwnd_, SW_MINIMIZE);
                break;
            case BTN_TRAY:
                hide_to_tray();
                break;
            case BTN_SETTINGS:
                settings_open_ = !settings_open_;
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_LANG:
                // Toggle display note (Russian primary tactical edition)
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_CTA: {
                CtaMode mode;
                bool paused = false;
                {
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    mode = prog_.cta;
                    paused = prog_.job_paused;
                }
                if (mode == CtaMode::Play) {
                    start_worker_job(JobKind::PrepareAndLaunch);
                } else if (mode == CtaMode::Update) {
                    start_worker_job(paused ? last_failed_job_ : JobKind::SyncAndUpdate);
                } else if (mode == CtaMode::Retry) {
                    start_worker_job(last_failed_job_);
                }
                break;
            }
            case BTN_PAUSE: {
                bool active = false, paused = false;
                {
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    active = prog_.job_active;
                    paused = prog_.job_paused;
                }
                if (active) {
                    pause_flag_.store(true);
                } else if (paused) {
                    start_worker_job(last_failed_job_);
                }
                break;
            }
            case BTN_CANCEL:
                cancel_flag_.store(true);
                pause_flag_.store(false);
                break;
            case BTN_SET_CLOSE:
                settings_open_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_VERIFY:
                settings_open_ = false;
                start_worker_job(JobKind::VerifyAndRepair);
                break;
            case BTN_SET_BROWSE_DIR: {
                BROWSEINFOW bi{};
                bi.hwndOwner = hwnd_;
                bi.lpszTitle = L"Выберите папку установки Pixel-War";
                bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
                PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
                if (pidl) {
                    wchar_t path_buf[MAX_PATH * 2] = {};
                    if (SHGetPathFromIDListW(pidl, path_buf) && path_buf[0] != L'\0') {
                        settings_.install_dir = path_buf;
                        save_settings(exe_dir_, settings_);
                        load_background_art();
                    }
                    CoTaskMemFree(pidl);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            }
            case BTN_SET_RENDERER:
                if (settings_.renderer == "vulkan") settings_.renderer = "opengl3";
                else if (settings_.renderer == "opengl3") settings_.renderer = "compatibility";
                else settings_.renderer = "vulkan";
                save_settings(exe_dir_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_WINMODE:
                if (settings_.window_mode == "windowed") settings_.window_mode = "fullscreen";
                else if (settings_.window_mode == "fullscreen") settings_.window_mode = "borderless";
                else settings_.window_mode = "windowed";
                save_settings(exe_dir_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_AUTOCHECK:
                settings_.auto_check_updates = !settings_.auto_check_updates;
                save_settings(exe_dir_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_OPEN_GAME:
                ShellExecuteW(hwnd_, L"open", settings_.install_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                break;
            case BTN_SET_OPEN_SAVES: {
                wchar_t appdata[MAX_PATH * 2] = {};
                fs::path saves_dir;
                if (GetEnvironmentVariableW(L"APPDATA", appdata, static_cast<DWORD>(std::size(appdata))) > 0) {
                    saves_dir = fs::path(appdata) / L"Godot" / L"app_userdata" / L"Pixel-War" / L"saves";
                } else {
                    saves_dir = fs::path(settings_.install_dir) / L"saves";
                }
                std::error_code ec;
                fs::create_directories(saves_dir, ec);
                ShellExecuteW(hwnd_, L"open", saves_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                break;
            }
            case BTN_SET_OPEN_LOGS: {
                std::error_code ec;
                fs::create_directories(g_log_path.parent_path(), ec);
                if (!file_exists_regular(g_log_path)) write_file_atomic(g_log_path, "Pixel-War Launcher log\n");
                ShellExecuteW(hwnd_, L"open", g_log_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                break;
            }
            default:
                break;
        }
    }

    void request_close() {
        bool active = false;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            active = prog_.job_active;
        }
        if (active && !cli_.auto_sync_exit) {
            int ans = MessageBoxW(
                hwnd_,
                L"Идёт загрузка или проверка файлов игры.\n"
                L"Вы можете свернуть окно или скрыть его в трей.\n\n"
                L"Прервать операцию и закрыть лаунчер?",
                L"PIXEL-WAR — Подтверждение выхода",
                MB_YESNO | MB_ICONQUESTION
            );
            if (ans != IDYES) return;
        }
        cancel_flag_.store(true);
        pause_flag_.store(false);
        DestroyWindow(hwnd_);
    }

    int hit_test_button(int x, int y) const {
        POINT pt{x, y};
        // Check modal buttons first when modal is open
        if (settings_open_) {
            for (const auto &b : buttons_) {
                if (b.id >= 20 && b.visible && PtInRect(&b.rc, pt)) return b.id;
            }
            // Allow top-bar window chrome buttons even when modal is open
            for (const auto &b : buttons_) {
                if (b.id <= BTN_CLOSE && b.visible && PtInRect(&b.rc, pt)) return b.id;
            }
            return BTN_NONE;
        }
        for (const auto &b : buttons_) {
            if (b.id < 20 && b.visible && PtInRect(&b.rc, pt)) return b.id;
        }
        return BTN_NONE;
    }

    // -----------------------------------------------------------------------
    // Win32 Window Procedure
    // -----------------------------------------------------------------------
    static LRESULT CALLBACK wnd_proc_static(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        LauncherApp *self = nullptr;
        if (msg == WM_NCCREATE) {
            auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
            self = static_cast<LauncherApp *>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->hwnd_ = hwnd;
        } else {
            self = reinterpret_cast<LauncherApp *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        return self ? self->wnd_proc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_TIMER:
                if (wp == kAnimTimerId) {
                    anim_tick_++;
                    // Automated UI screenshot capture once rendered
                    if (!cli_.capture_ui_path.empty() && !capture_done_ && anim_tick_ >= 4) {
                        capture_done_ = true;
                        capture_window_to_png(cli_.capture_ui_path);
                        if (!cli_.auto_sync_exit && !cli_.verify_files_on_start) {
                            DestroyWindow(hwnd);
                            return 0;
                        }
                    }
                    // Automated minimize & tray stress test while download is active
                    if (cli_.test_minimize_tray && !test_min_triggered_ && worker_running_.load() && anim_tick_ >= 3) {
                        test_min_triggered_ = true;
                        ShowWindow(hwnd, SW_MINIMIZE);
                        bool is_iconic = (IsIconic(hwnd) != FALSE);
                        hide_to_tray();
                        bool is_hidden = (IsWindowVisible(hwnd) == FALSE);
                        restore_from_tray();
                        test_min_passed_ = (is_iconic && is_hidden && worker_running_.load());
                        log_line(std::string("Minimize/Tray test: iconic=") + (is_iconic ? "1" : "0") +
                                 " hidden=" + (is_hidden ? "1" : "0") +
                                 " worker_alive=" + (worker_running_.load() ? "1" : "0"));
                    }
                    if (worker_running_.load()) {
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                return 0;

            case WM_APP_UI_SYNC:
                sync_taskbar_and_title();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;

            case WM_APP_JOB_DONE: {
                auto finished_kind = static_cast<JobKind>(wp);
                sync_taskbar_and_title();
                InvalidateRect(hwnd, nullptr, FALSE);

                SharedProgress snap;
                {
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    snap = prog_;
                }
                if (snap.self_update_pending) {
                    DestroyWindow(hwnd);
                    return 0;
                }
                // Notify user if completed while minimized or hidden to tray!
                if (snap.job_succeeded && (finished_kind == JobKind::SyncAndUpdate || finished_kind == JobKind::VerifyAndRepair)) {
                    if (in_tray_) {
                        add_or_update_tray_icon(L"PIXEL-WAR — Готово к запуску", true, L"Готово к запуску! " + snap.detail_text);
                    } else if (IsIconic(hwnd)) {
                        FLASHWINFO fwi{sizeof(fwi), hwnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
                        FlashWindowEx(&fwi);
                    }
                }
                if (finished_kind == JobKind::PrepareAndLaunch && snap.job_succeeded && !cli_.no_launch) {
                    // Game launched cleanly -> exit launcher
                    DestroyWindow(hwnd);
                    return 0;
                }
                if (cli_.auto_sync_exit || cli_.verify_files_on_start) {
                    if (!cli_.capture_ui_path.empty() && !capture_done_) {
                        capture_done_ = true;
                        capture_window_to_png(cli_.capture_ui_path);
                    }
                    write_test_result_json();
                    exit_code_ = snap.job_succeeded ? 0 : 2;
                    DestroyWindow(hwnd);
                }
                return 0;
            }

            case WM_APP_TRAY:
                if (lp == WM_LBUTTONDBLCLK || lp == WM_LBUTTONUP) {
                    restore_from_tray();
                } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                    show_tray_context_menu();
                }
                return 0;

            case WM_COMMAND:
                switch (LOWORD(wp)) {
                    case kTrayCmdOpen: restore_from_tray(); break;
                    case kTrayCmdCancel: cancel_flag_.store(true); pause_flag_.store(false); break;
                    case kTrayCmdExit: request_close(); break;
                    default: break;
                }
                return 0;

            case WM_MOUSEMOVE: {
                int x = GET_X_LPARAM(lp);
                int y = GET_Y_LPARAM(lp);
                int nh = hit_test_button(x, y);
                if (nh != hover_btn_) {
                    hover_btn_ = nh;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            case WM_LBUTTONDOWN: {
                int x = GET_X_LPARAM(lp);
                int y = GET_Y_LPARAM(lp);
                int hit = hit_test_button(x, y);
                if (hit != BTN_NONE) {
                    handle_button_click(hit);
                    return 0;
                }
                // Drag window from top bar empty area
                if (y <= 52) {
                    ReleaseCapture();
                    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    return 0;
                }
                return 0;
            }

            case WM_KEYDOWN:
                if (wp == VK_ESCAPE && settings_open_) {
                    settings_open_ = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;

            case WM_CLOSE:
                request_close();
                return 0;

            case WM_DESTROY:
                KillTimer(hwnd, kAnimTimerId);
                remove_tray_icon();
                PostQuitMessage(exit_code_);
                return 0;

            case WM_ERASEBKGND:
                return 1;

            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                HDC mdc = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, kWinW, kWinH);
                HGDIOBJ old = SelectObject(mdc, bmp);
                paint_to_dc(mdc);
                BitBlt(hdc, 0, 0, kWinW, kWinH, mdc, 0, 0, SRCCOPY);
                SelectObject(mdc, old);
                DeleteObject(bmp);
                DeleteDC(mdc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            default:
                return DefWindowProcW(hwnd, msg, wp, lp);
        }
    }
};

CliOptions parse_cli(int argc, wchar_t **argv) {
    CliOptions o;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = to_lower_w(argv[i]);
        auto next_val = [&]() -> std::wstring {
            return (i + 1 < argc) ? std::wstring(argv[++i]) : std::wstring();
        };
        if (a == L"--install-dir") o.install_dir_override = next_val();
        else if (a == L"--manifest-url") o.manifest_url_override = wide_u8(next_val());
        else if (a == L"--capture-ui") o.capture_ui_path = next_val();
        else if (a == L"--offline") o.force_offline = true;
        else if (a == L"--auto-sync-exit") o.auto_sync_exit = true;
        else if (a == L"--verify-files") o.verify_files_on_start = true;
        else if (a == L"--test-minimize-tray") o.test_minimize_tray = true;
        else if (a == L"--no-launch") o.no_launch = true;
        else if (a == L"--reimport" || a == L"--clean-cache") o.force_reimport = true;
    }
    return o;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, LPWSTR, int) {
    // Enable Crisp Per-Monitor DPI awareness when available
    SetProcessDPIAware();

    wchar_t exe_buf[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, exe_buf, static_cast<DWORD>(std::size(exe_buf)));
    fs::path exe_path(exe_buf);

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    CliOptions cli = parse_cli(argc, argv);
    if (argv) LocalFree(argv);

    LauncherApp app(hinst, exe_path, cli);
    return app.run();
}
