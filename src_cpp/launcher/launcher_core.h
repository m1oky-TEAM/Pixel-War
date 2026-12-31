#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "launcher_json.h"
#include "launcher_net.h"
#include "launcher_zip.h"

namespace pw_core {

namespace fs = std::filesystem;

#define PW_STR_IMPL(x) #x
#define PW_STR(x) PW_STR_IMPL(x)

#ifdef PW_LAUNCHER_VERSION_RAW
constexpr const char *kLauncherVersion = PW_STR(PW_LAUNCHER_VERSION_RAW);
#elif defined(PW_LAUNCHER_VERSION)
constexpr const char *kLauncherVersion = PW_LAUNCHER_VERSION;
#else
constexpr const char *kLauncherVersion = "2.1.0";
#endif
constexpr const char *kDefaultStableManifestUrl =
    "https://github.com/m1oky-TEAM/Pixel-War/releases/latest/download/release_manifest.json";
constexpr const char *kDefaultDevManifestUrl =
    "https://github.com/m1oky-TEAM/Pixel-War/releases/download/dev-latest/release_manifest.json";
constexpr const char *kDefaultEngineVersion = "4.5.1-stable";
constexpr const char *kDefaultEngineUrl =
    "https://github.com/godotengine/godot/releases/download/4.5.1-stable/Godot_v4.5.1-stable_win64.exe.zip";
constexpr const char *kDefaultEngineExe = "Godot_v4.5.1-stable_win64.exe";

inline std::wstring utf8_w(const std::string &s) { return pw_net::utf8_to_wide(s); }
inline std::string wide_u8(const std::wstring &w) { return pw_net::wide_to_utf8(w); }

inline std::string to_lower_ascii(std::string s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

inline std::wstring to_lower_w(std::wstring s) {
    for (wchar_t &c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

inline bool is_safe_rel_path(const std::string &rel) {
    return pw_zip::is_safe_archive_relpath(rel);
}

inline bool file_exists_regular(const fs::path &p) {
    std::error_code ec;
    return fs::exists(p, ec) && fs::is_regular_file(p, ec);
}

inline std::string read_file_str(const fs::path &p) {
    std::ifstream f(p, std::ios::binary);
    if (!f.is_open()) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

inline std::vector<uint8_t> read_file_bytes(const fs::path &p, size_t max_bytes = 32u * 1024u * 1024u) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return {};
    std::streamoff sz = f.tellg();
    if (sz <= 0) return {};
    size_t n = std::min<size_t>(static_cast<size_t>(sz), max_bytes);
    std::vector<uint8_t> out(n);
    f.seekg(static_cast<std::streamoff>(sz) - static_cast<std::streamoff>(n));
    f.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(n));
    out.resize(static_cast<size_t>(f.gcount()));
    return out;
}

inline bool write_file_atomic(const fs::path &p, const std::string &data) {
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f.write(data.data(), static_cast<std::streamsize>(data.size()));
        f.flush();
        if (!f.good()) return false;
    }
    if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

inline int64_t file_mtime_epoch(const fs::path &p) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return 0;
    ULARGE_INTEGER ui{};
    ui.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    ui.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    return static_cast<int64_t>(ui.QuadPart / 10000000ull);
}

inline uint64_t file_size_safe(const fs::path &p) {
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return 0;
    return fs::file_size(p, ec);
}

inline std::string current_timestamp_iso() {
    std::time_t t = std::time(nullptr);
    std::tm tm_val{};
    localtime_s(&tm_val, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return buf;
}

inline std::string current_time_hm() {
    std::time_t t = std::time(nullptr);
    std::tm tm_val{};
    localtime_s(&tm_val, &t);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", tm_val.tm_hour, tm_val.tm_min);
    return buf;
}

inline std::string current_date_compact() {
    std::time_t t = std::time(nullptr);
    std::tm tm_val{};
    localtime_s(&tm_val, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return buf;
}

inline std::wstring format_bytes_w(uint64_t b) {
    wchar_t buf[64];
    if (b >= 1024ull * 1024ull * 1024ull) {
        std::swprintf(buf, 64, L"%.2f ГБ", static_cast<double>(b) / (1024.0 * 1024.0 * 1024.0));
    } else if (b >= 1024ull * 1024ull) {
        std::swprintf(buf, 64, L"%.1f МБ", static_cast<double>(b) / (1024.0 * 1024.0));
    } else if (b >= 1024ull) {
        std::swprintf(buf, 64, L"%.1f КБ", static_cast<double>(b) / 1024.0);
    } else {
        std::swprintf(buf, 64, L"%llu Б", static_cast<unsigned long long>(b));
    }
    return buf;
}

inline std::wstring format_speed_w(double bps) {
    wchar_t buf[64];
    if (bps >= 1024.0 * 1024.0) {
        std::swprintf(buf, 64, L"%.2f МБ/с", bps / (1024.0 * 1024.0));
    } else if (bps >= 1024.0) {
        std::swprintf(buf, 64, L"%.0f КБ/с", bps / 1024.0);
    } else {
        std::swprintf(buf, 64, L"%.0f Б/с", bps);
    }
    return buf;
}

inline std::wstring format_eta_w(double sec) {
    if (sec <= 0.0 || sec > 86400.0) return L"";
    int s = static_cast<int>(sec + 0.5);
    wchar_t buf[64];
    if (s >= 3600) {
        std::swprintf(buf, 64, L"~%dч %02dм", s / 3600, (s % 3600) / 60);
    } else if (s >= 60) {
        std::swprintf(buf, 64, L"~%dм %02dс", s / 60, s % 60);
    } else {
        std::swprintf(buf, 64, L"~%d сек", std::max(1, s));
    }
    return buf;
}

inline int semver_compare(const std::string &a, const std::string &b) {
    auto parse = [](const std::string &s) -> std::vector<int> {
        std::vector<int> out;
        int cur = 0;
        bool in_num = false;
        for (char c : s) {
            if (c >= '0' && c <= '9') {
                cur = cur * 10 + (c - '0');
                in_num = true;
            } else if (c == '.' || c == '-' || c == '_') {
                if (in_num) { out.push_back(cur); cur = 0; in_num = false; }
                if (c == '-') break; // ignore prerelease suffix for numeric core
            } else if (c == 'v' || c == 'V') {
                continue;
            }
        }
        if (in_num) out.push_back(cur);
        while (out.size() < 3) out.push_back(0);
        return out;
    };
    auto va = parse(a);
    auto vb = parse(b);
    size_t n = std::max(va.size(), vb.size());
    for (size_t i = 0; i < n; ++i) {
        int x = (i < va.size()) ? va[i] : 0;
        int y = (i < vb.size()) ? vb[i] : 0;
        if (x < y) return -1;
        if (x > y) return 1;
    }
    return 0;
}

// Validate Windows PE executable header ("MZ" + valid e_lfanew + "PE\0\0")
inline bool validate_pe_executable(const fs::path &p, std::string &out_err) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        out_err = "Не удалось открыть скачанный исполняемый файл лаунчера";
        return false;
    }
    std::streamoff sz = f.tellg();
    if (sz < 512) {
        out_err = "Скачанный файл лаунчера слишком мал или повреждён";
        return false;
    }
    uint8_t dos[64] = {};
    f.seekg(0);
    f.read(reinterpret_cast<char *>(dos), 64);
    if (dos[0] != 'M' || dos[1] != 'Z') {
        out_err = "Файл обновления лаунчера не является корректным Windows EXE (нет MZ)";
        return false;
    }
    uint32_t pe_off = static_cast<uint32_t>(dos[60]) |
                      (static_cast<uint32_t>(dos[61]) << 8) |
                      (static_cast<uint32_t>(dos[62]) << 16) |
                      (static_cast<uint32_t>(dos[63]) << 24);
    if (pe_off < 64 || static_cast<uint64_t>(pe_off) + 4 > static_cast<uint64_t>(sz)) {
        out_err = "Повреждённый PE-заголовок обновления лаунчера";
        return false;
    }
    uint8_t sig[4] = {};
    f.seekg(static_cast<std::streamoff>(pe_off));
    f.read(reinterpret_cast<char *>(sig), 4);
    if (sig[0] != 'P' || sig[1] != 'E' || sig[2] != 0 || sig[3] != 0) {
        out_err = "Неверная PE-сигнатура файла обновления лаунчера";
        return false;
    }
    return true;
}

inline bool is_placeholder_url(const std::string &u) {
    if (u.empty()) return true;
    std::string lu = to_lower_ascii(u);
    return (lu.find("your_release_url") != std::string::npos ||
            lu.find("example.com") != std::string::npos);
}

// ============================================================================
// Data Models: LauncherConfig, LauncherSettings, ManifestData, FileIndex
// ============================================================================
struct LauncherConfig {
    std::string game_name = "Pixel-War";
    std::string executable_name = "Pixel-War-Launcher.exe";
    std::string default_channel = "stable";
    std::string stable_manifest_url = kDefaultStableManifestUrl;
    std::string dev_manifest_url = kDefaultDevManifestUrl;
    std::vector<std::string> mirrors;
    std::string local_override_file = "launcher_override.json";
    std::string engine_version = kDefaultEngineVersion;
    std::string engine_url = kDefaultEngineUrl;
    std::string engine_sha256;
    uint64_t engine_size = 0;
    std::string engine_exe_relpath = kDefaultEngineExe;

    std::string manifest_url_for_channel(const std::string &ch) const {
        return (ch == "dev") ? dev_manifest_url : stable_manifest_url;
    }
};

struct LauncherSettings {
    std::wstring install_dir;
    std::string channel = "stable";            // "stable" | "dev"
    std::string renderer = "auto";             // "auto" | "vulkan" | "opengl3"
    std::string window_mode = "fullscreen";    // "fullscreen" | "borderless" | "windowed"
    std::string vsync = "adaptive";            // "off" | "on" | "adaptive"
    std::string resolution = "auto";           // "auto" | "1920x1080" | "2560x1440" | "1600x900" | "1280x720"
    bool auto_check_updates = true;
    bool auto_launch_after_update = false;
    bool minimize_to_tray_on_launch = false;
    bool close_on_launch = true;
    std::string last_installed_version;
    std::string last_installed_commit_sha;
    int64_t last_installed_build_number = 0;
    std::string last_update_date;
    std::string last_check_time;
};

struct ManifestFile {
    std::string path;       // install relative path (e.g. bin/libpixelwar_core....dll)
    std::string asset_name; // flat release asset name
    std::string url;
    std::string sha256;
    uint64_t size = 0;
    std::string category;   // "game_pck" | "native" | "file"
};

struct NewsEntry {
    std::string version;
    std::string date;
    std::string channel;
    std::string tag;
    std::string title;
    std::string summary;
    std::vector<std::string> changes;
};

struct ManifestData {
    int manifest_version = 2;
    std::string min_launcher_version;
    std::string version;
    std::string channel = "stable";
    std::string commit_sha;
    int64_t build_number = 0;
    std::string published_at;
    std::string release_base_url;

    std::string engine_version;
    std::string engine_archive_name;
    std::string engine_url;
    std::string engine_sha256;
    uint64_t engine_size = 0;
    std::string engine_exe_relpath;

    std::string core_build_hash;

    std::string launcher_version;
    std::string launcher_url;
    std::string launcher_sha256;
    uint64_t launcher_size = 0;

    std::string game_pck_relpath;
    std::vector<ManifestFile> all_files;
    std::vector<NewsEntry> news;

    bool valid() const { return !version.empty(); }
};

struct CachedFileEntry {
    uint64_t size = 0;
    int64_t mtime = 0;
    std::string sha256;
};

using FileIndexMap = std::map<std::string, CachedFileEntry>;

// ============================================================================
// Logging (thread-safe, with defensive secret scrubbing for log bundles)
// ============================================================================
inline std::mutex g_log_mtx;
inline fs::path g_log_path;

inline std::string scrub_secrets(std::string s) {
    // Defensively mask accidental token patterns before writing to diagnostic zips
    static const char *kPrefixes[] = {"ghp_", "github_pat_", "gho_", "ghs_", "Bearer "};
    for (const char *pref : kPrefixes) {
        std::string p(pref);
        size_t pos = 0;
        while ((pos = s.find(p, pos)) != std::string::npos) {
            size_t end = pos + p.size();
            while (end < s.size() && !std::isspace(static_cast<unsigned char>(s[end])) &&
                   s[end] != '"' && s[end] != '\'' && s[end] != '&') {
                ++end;
            }
            s.replace(pos, end - pos, p + "[REDACTED]");
            pos += p.size() + 10;
        }
    }
    return s;
}

inline void log_line(const std::string &msg) {
    std::lock_guard<std::mutex> lk(g_log_mtx);
    if (g_log_path.empty()) return;
    std::error_code ec;
    fs::create_directories(g_log_path.parent_path(), ec);
    std::ofstream f(g_log_path, std::ios::binary | std::ios::app);
    if (f.is_open()) {
        f << "[" << current_timestamp_iso() << "] " << scrub_secrets(msg) << "\r\n";
    }
}

// ============================================================================
// Config Loader (launcher_config.json + optional launcher_override.json)
// ============================================================================
inline void apply_config_json(const pw_json::Value &v, LauncherConfig &cfg) {
    if (!v.is_object()) return;
    if (auto s = v.get_string("game_name"); !s.empty()) cfg.game_name = s;
    if (auto s = v.get_string("executable_name"); !s.empty()) cfg.executable_name = s;
    if (auto s = v.get_string("default_channel"); s == "stable" || s == "dev") cfg.default_channel = s;
    if (auto s = v.get_string("local_override_file"); !s.empty()) cfg.local_override_file = s;

    // Legacy single manifest_url fallback
    if (auto s = v.get_string("manifest_url"); !s.empty()) {
        cfg.stable_manifest_url = s;
    }

    if (const auto *urls = v.find("releases_manifest_url"); urls && urls->is_object()) {
        if (auto s = urls->get_string("stable"); !s.empty()) cfg.stable_manifest_url = s;
        if (auto s = urls->get_string("dev"); !s.empty()) cfg.dev_manifest_url = s;
    }

    if (const auto *mir = v.find("mirrors"); mir && mir->is_array()) {
        cfg.mirrors.clear();
        for (const auto &it : mir->arr) {
            if (it.is_string() && !it.sval.empty()) cfg.mirrors.push_back(it.sval);
        }
    }

    if (const auto *eng = v.find("engine"); eng && eng->is_object()) {
        if (auto s = eng->get_string("version"); !s.empty()) cfg.engine_version = s;
        if (auto s = eng->get_string("url"); !s.empty()) cfg.engine_url = s;
        if (auto s = eng->get_string("sha256"); !s.empty()) cfg.engine_sha256 = to_lower_ascii(s);
        if (auto n = eng->get_int("size", 0); n > 0) cfg.engine_size = static_cast<uint64_t>(n);
        if (auto s = eng->get_string("exe_relpath"); !s.empty() && is_safe_rel_path(s)) cfg.engine_exe_relpath = s;
    }
}

inline LauncherConfig load_launcher_config(const fs::path &exe_dir,
                                           const fs::path &install_dir,
                                           const fs::path &explicit_cfg = {}) {
    LauncherConfig cfg;
    auto try_apply = [&](const fs::path &p) {
        if (!file_exists_regular(p)) return;
        pw_json::Value v;
        if (pw_json::parse(read_file_str(p), v)) {
            apply_config_json(v, cfg);
        }
    };

    // Priority order (later overrides earlier):
    // 1. legacy release_config.json
    try_apply(install_dir / L"release_config.json");
    try_apply(exe_dir / L"release_config.json");
    // 2. launcher_config.json (install_dir, then exe_dir, then explicit CLI)
    try_apply(install_dir / L"launcher_config.json");
    try_apply(exe_dir / L"launcher_config.json");
    if (!explicit_cfg.empty()) try_apply(explicit_cfg);
    // 3. local override file (without rebuilding exe!)
    if (!cfg.local_override_file.empty() && is_safe_rel_path(cfg.local_override_file)) {
        try_apply(install_dir / utf8_w(cfg.local_override_file));
        try_apply(exe_dir / utf8_w(cfg.local_override_file));
    }
    return cfg;
}

// ============================================================================
// Manifest Parser (v2 + backward-compatible v1)
// ============================================================================
inline bool parse_manifest_json(const std::string &json_text,
                                const LauncherConfig &cfg,
                                ManifestData &m,
                                std::string &out_err) {
    pw_json::Value root;
    if (!pw_json::parse(json_text, root) || !root.is_object()) {
        out_err = "Манифест обновления повреждён (некорректный JSON)";
        return false;
    }
    m = ManifestData{};
    m.manifest_version = static_cast<int>(root.get_int("manifest_version", root.get_int("schema_version", 1)));
    m.min_launcher_version = root.get_string("min_launcher_version", "");
    m.version = root.get_string("version", "");
    m.channel = root.get_string("channel", "stable");
    if (m.channel != "stable" && m.channel != "dev") m.channel = "stable";
    m.commit_sha = to_lower_ascii(root.get_string("commit_sha", ""));
    m.build_number = std::max<int64_t>(0, root.get_int("build_number", 0));
    m.published_at = root.get_string("published_at", "");
    m.release_base_url = root.get_string("release_base_url", "");

    if (m.version.empty()) {
        out_err = "В манифесте отсутствует версия релиза";
        return false;
    }

    auto resolve_url = [&](const std::string &raw_u, const std::string &asset_name, const std::string &rel_path) -> std::string {
        if (!raw_u.empty()) return raw_u;
        if (m.release_base_url.empty()) return {};
        std::string b = m.release_base_url;
        while (!b.empty() && b.back() == '/') b.pop_back();
        std::string tail = !asset_name.empty() ? asset_name : rel_path;
        return b + "/" + tail;
    };

    // Engine section
    if (const auto *eng = root.find("engine"); eng && eng->is_object()) {
        m.engine_version = eng->get_string("version", cfg.engine_version);
        m.engine_archive_name = eng->get_string("archive_name", "");
        m.engine_url = eng->get_string("url", cfg.engine_url);
        m.engine_sha256 = to_lower_ascii(eng->get_string("sha256", ""));
        m.engine_size = static_cast<uint64_t>(std::max<int64_t>(0, eng->get_int("size", 0)));
        m.engine_exe_relpath = eng->get_string("exe_relpath", cfg.engine_exe_relpath);
    } else {
        m.engine_version = cfg.engine_version;
        m.engine_url = cfg.engine_url;
        m.engine_exe_relpath = cfg.engine_exe_relpath;
    }
    if (!m.engine_exe_relpath.empty() && !is_safe_rel_path(m.engine_exe_relpath)) {
        out_err = "Опасный путь исполняемого файла движка в манифесте";
        return false;
    }

    auto add_file_obj = [&](const pw_json::Value &obj, const std::string &cat, bool is_pck = false) -> bool {
        if (!obj.is_object()) return true;
        ManifestFile mf;
        mf.path = obj.get_string("path", is_pck ? "game.pck" : "");
        mf.asset_name = obj.get_string("asset_name", "");
        mf.sha256 = to_lower_ascii(obj.get_string("sha256", ""));
        mf.size = static_cast<uint64_t>(std::max<int64_t>(0, obj.get_int("size", 0)));
        mf.url = resolve_url(obj.get_string("url", ""), mf.asset_name, mf.path);
        mf.category = cat;
        if (mf.path.empty()) return true;
        if (!is_safe_rel_path(mf.path)) {
            out_err = "Опасный путь файла в манифесте: " + mf.path;
            return false;
        }
        if (is_pck) m.game_pck_relpath = mf.path;
        m.all_files.push_back(std::move(mf));
        return true;
    };

    // game_pck
    if (const auto *gp = root.find("game_pck"); gp && gp->is_object() && !gp->obj.empty()) {
        if (!add_file_obj(*gp, "game_pck", true)) return false;
    }

    // native: supports v2 object { core_build_hash, platforms: { windows: [...] } } AND v1 array [...]
    if (const auto *nat = root.find("native"); nat) {
        if (nat->is_object()) {
            m.core_build_hash = nat->get_string("core_build_hash", "");
            if (const auto *plats = nat->find("platforms"); plats && plats->is_object()) {
                if (const auto *win = plats->find("windows"); win && win->is_array()) {
                    for (const auto &it : win->arr) {
                        if (!add_file_obj(it, "native")) return false;
                    }
                }
            }
        } else if (nat->is_array()) {
            for (const auto &it : nat->arr) {
                if (!add_file_obj(it, "native")) return false;
            }
        }
    }

    // Extra tracked files
    if (const auto *fl = root.find("files"); fl && fl->is_array()) {
        for (const auto &it : fl->arr) {
            if (!add_file_obj(it, "file")) return false;
        }
    }

    // Auto-derive core_build_hash from DLL sha256 if missing
    if (m.core_build_hash.empty()) {
        for (const auto &mf : m.all_files) {
            if (mf.category == "native" && mf.path.find(".dll") != std::string::npos && mf.sha256.size() >= 12) {
                m.core_build_hash = mf.sha256.substr(0, 12);
                break;
            }
        }
    }

    // Launcher self-update block
    if (const auto *lnc = root.find("launcher"); lnc && lnc->is_object() && !lnc->obj.empty()) {
        m.launcher_version = lnc->get_string("version", "");
        std::string aname = lnc->get_string("asset_name", cfg.executable_name);
        m.launcher_url = resolve_url(lnc->get_string("url", ""), aname, aname);
        m.launcher_sha256 = to_lower_ascii(lnc->get_string("sha256", ""));
        m.launcher_size = static_cast<uint64_t>(std::max<int64_t>(0, lnc->get_int("size", 0)));
    }

    // News / Changelog entries (prefer "changelog", fallback "news")
    const pw_json::Value *news_arr = root.find("changelog");
    if (!news_arr || !news_arr->is_array() || news_arr->arr.empty()) {
        news_arr = root.find("news");
    }
    if (news_arr && news_arr->is_array()) {
        for (const auto &it : news_arr->arr) {
            if (!it.is_object()) continue;
            NewsEntry ne;
            ne.version = it.get_string("version", "");
            ne.date = it.get_string("date", "");
            ne.channel = it.get_string("channel", "stable");
            ne.tag = it.get_string("tag", "РЕЛИЗ");
            ne.title = it.get_string("title", "");
            ne.summary = it.get_string("summary", "");
            if (const auto *ch = it.find("changes"); ch && ch->is_array()) {
                for (const auto &c : ch->arr) {
                    if (c.is_string() && !c.sval.empty()) ne.changes.push_back(c.sval);
                }
            }
            if (!ne.title.empty() || !ne.summary.empty()) {
                m.news.push_back(std::move(ne));
            }
        }
    }

    return true;
}

// ============================================================================
// Fast Startup File Index Cache (avoids full SHA-256 hashing on every start!)
// ============================================================================
inline FileIndexMap load_file_index(const fs::path &install_dir) {
    FileIndexMap idx;
    pw_json::Value root;
    if (!pw_json::parse(read_file_str(install_dir / L"user_data" / L"file_index.json"), root) || !root.is_object()) {
        return idx;
    }
    for (const auto &kv : root.obj) {
        if (!kv.second.is_object()) continue;
        CachedFileEntry ce;
        ce.size = static_cast<uint64_t>(std::max<int64_t>(0, kv.second.get_int("size", 0)));
        ce.mtime = kv.second.get_int("mtime", 0);
        ce.sha256 = to_lower_ascii(kv.second.get_string("sha256", ""));
        idx[kv.first] = std::move(ce);
    }
    return idx;
}

inline void save_file_index(const fs::path &install_dir, const FileIndexMap &idx) {
    pw_json::Value root = pw_json::Value::make_object();
    for (const auto &kv : idx) {
        pw_json::Value o = pw_json::Value::make_object();
        o.obj["size"] = pw_json::Value::make_int(static_cast<int64_t>(kv.second.size));
        o.obj["mtime"] = pw_json::Value::make_int(kv.second.mtime);
        o.obj["sha256"] = pw_json::Value::make_string(kv.second.sha256);
        root.obj[kv.first] = std::move(o);
    }
    write_file_atomic(install_dir / L"user_data" / L"file_index.json", pw_json::dump(root));
}

// Fast check (existence + size + cached mtime+sha256)
inline bool fast_file_matches(const fs::path &install_dir, const ManifestFile &mf, const FileIndexMap &idx) {
    fs::path p = install_dir / utf8_w(mf.path);
    if (!file_exists_regular(p)) return false;
    const uint64_t actual_sz = file_size_safe(p);
    if (mf.size > 0 && actual_sz != mf.size) return false;
    if (!mf.sha256.empty()) {
        auto it = idx.find(mf.path);
        if (it != idx.end()) {
            const int64_t mt = file_mtime_epoch(p);
            if (it->second.size == actual_sz && it->second.mtime == mt) {
                return (it->second.sha256 == mf.sha256);
            }
        }
        // Cache miss on first run after manual copy: if file is small (<= 4 MB), verify quick SHA;
        // otherwise if manifest version differs or file not in index, mark as needing check/update.
        if (actual_sz <= 4u * 1024u * 1024u) {
            std::string h, err;
            if (pw_net::sha256_file_w(p, h, err)) {
                return (h == mf.sha256);
            }
        }
        // If no index entry yet for large file, verify SHA once to populate cache accurately!
        std::string h, err;
        if (pw_net::sha256_file_w(p, h, err)) {
            return (h == mf.sha256);
        }
        return false;
    }
    return true;
}

// ============================================================================
// Settings Persistence
// ============================================================================
inline fs::path get_godot_userdata_dir() {
    PWSTR appdata = nullptr;
    fs::path res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata)) && appdata) {
        res = fs::path(appdata) / L"Godot" / L"app_userdata" / L"Pixel-War";
        CoTaskMemFree(appdata);
    }
    return res;
}

inline fs::path get_saves_dir(const fs::path &install_dir) {
    fs::path gd = get_godot_userdata_dir() / L"saves";
    std::error_code ec;
    if (!gd.empty() && fs::exists(gd, ec)) return gd;
    fs::path local = install_dir / L"saves";
    if (fs::exists(local, ec)) return local;
    return !gd.empty() ? gd : local;
}

// ============================================================================
// Windows Per-User Autostart Registry Helper (HKCU\...\Run, zero UAC needed!)
// Synchronized identically with installer/Pixel-War.iss
// ============================================================================
constexpr const wchar_t *kAutostartRegSubKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t *kAutostartRegValueName = L"Pixel-War Launcher";

inline bool is_windows_autostart_enabled() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAutostartRegSubKey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    LONG rc = RegQueryValueExW(hkey, kAutostartRegValueName, nullptr, &type, nullptr, &cb);
    RegCloseKey(hkey);
    return (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(wchar_t));
}

inline bool set_windows_autostart_enabled(bool enable, const fs::path &exe_path, std::string &out_err) {
    HKEY hkey = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, kAutostartRegSubKey, 0, nullptr, 0,
                              KEY_SET_VALUE, nullptr, &hkey, nullptr);
    if (rc != ERROR_SUCCESS) {
        out_err = "Не удалось открыть ветку реестра HKCU автозапуска (код " + std::to_string(rc) + ")";
        return false;
    }
    bool ok = false;
    if (enable) {
        std::wstring cmd = L"\"" + exe_path.wstring() + L"\" --tray";
        DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(hkey, kAutostartRegValueName, 0, REG_SZ,
                            reinterpret_cast<const BYTE *>(cmd.c_str()), bytes);
        if (rc == ERROR_SUCCESS) {
            ok = true;
        } else {
            out_err = "Не удалось записать автозапуск в реестр HKCU (код " + std::to_string(rc) + ")";
        }
    } else {
        rc = RegDeleteValueW(hkey, kAutostartRegValueName);
        if (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND) {
            ok = true;
        } else {
            out_err = "Не удалось удалить запись автозапуска из реестра HKCU (код " + std::to_string(rc) + ")";
        }
    }
    RegCloseKey(hkey);
    return ok;
}

inline void load_settings(const fs::path &settings_path, LauncherSettings &s) {
    pw_json::Value v;
    if (!pw_json::parse(read_file_str(settings_path), v) || !v.is_object()) return;
    if (auto d = v.get_string("install_dir"); !d.empty()) s.install_dir = utf8_w(d);
    if (auto ch = v.get_string("channel"); ch == "stable" || ch == "dev") s.channel = ch;
    if (auto r = v.get_string("renderer"); r == "auto" || r == "vulkan" || r == "opengl3") s.renderer = r;
    if (auto wm = v.get_string("window_mode"); wm == "fullscreen" || wm == "borderless" || wm == "windowed") s.window_mode = wm;
    if (auto vs = v.get_string("vsync"); vs == "off" || vs == "on" || vs == "adaptive") s.vsync = vs;
    if (auto rs = v.get_string("resolution"); !rs.empty()) s.resolution = rs;
    s.auto_check_updates = v.get_bool("auto_check_updates", s.auto_check_updates);
    s.auto_launch_after_update = v.get_bool("auto_launch_after_update", s.auto_launch_after_update);
    s.minimize_to_tray_on_launch = v.get_bool("minimize_to_tray_on_launch", s.minimize_to_tray_on_launch);
    s.close_on_launch = v.get_bool("close_on_launch", s.close_on_launch);
    s.last_installed_version = v.get_string("last_installed_version", "");
    s.last_installed_commit_sha = to_lower_ascii(v.get_string("last_installed_commit_sha", ""));
    s.last_installed_build_number = std::max<int64_t>(0, v.get_int("last_installed_build_number", 0));
    s.last_update_date = v.get_string("last_update_date", "");
    s.last_check_time = v.get_string("last_check_time", "");
}

inline void save_settings(const fs::path &settings_path, const LauncherSettings &s) {
    pw_json::Value v = pw_json::Value::make_object();
    v.obj["install_dir"] = pw_json::Value::make_string(wide_u8(s.install_dir));
    v.obj["channel"] = pw_json::Value::make_string(s.channel);
    v.obj["renderer"] = pw_json::Value::make_string(s.renderer);
    v.obj["window_mode"] = pw_json::Value::make_string(s.window_mode);
    v.obj["vsync"] = pw_json::Value::make_string(s.vsync);
    v.obj["resolution"] = pw_json::Value::make_string(s.resolution);
    v.obj["auto_check_updates"] = pw_json::Value::make_bool(s.auto_check_updates);
    v.obj["auto_launch_after_update"] = pw_json::Value::make_bool(s.auto_launch_after_update);
    v.obj["minimize_to_tray_on_launch"] = pw_json::Value::make_bool(s.minimize_to_tray_on_launch);
    v.obj["close_on_launch"] = pw_json::Value::make_bool(s.close_on_launch);
    v.obj["last_installed_version"] = pw_json::Value::make_string(s.last_installed_version);
    v.obj["last_installed_commit_sha"] = pw_json::Value::make_string(s.last_installed_commit_sha);
    v.obj["last_installed_build_number"] = pw_json::Value::make_int(s.last_installed_build_number);
    v.obj["last_update_date"] = pw_json::Value::make_string(s.last_update_date);
    v.obj["last_check_time"] = pw_json::Value::make_string(s.last_check_time);
    write_file_atomic(settings_path, pw_json::dump(v));
}

// ============================================================================
// Disk Size Calculator (install footprint, excluding saves)
// ============================================================================
inline uint64_t calculate_install_disk_bytes(const fs::path &install_dir) {
    uint64_t total = 0;
    std::error_code ec;
    const wchar_t *top_files[] = {
        L"game.pck", L"Pixel-War-Launcher.exe", L"pixelwar_core.gdextension",
        L"project.godot", L"launcher_config.json"
    };
    for (const wchar_t *fn : top_files) {
        total += file_size_safe(install_dir / fn);
    }
    const wchar_t *subdirs[] = {L"bin", L"runtime", L"data", L"assets"};
    for (const wchar_t *sd : subdirs) {
        fs::path dp = install_dir / sd;
        if (!fs::exists(dp, ec) || !fs::is_directory(dp, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(dp, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                total += it->file_size(ec);
            }
        }
    }
    return total;
}

// ============================================================================
// Diagnostic Log Bundle Builder ("Собрать логи (.zip)") — Zero Secrets
// ============================================================================
inline std::string build_system_summary(const fs::path &install_dir,
                                        const LauncherSettings &settings,
                                        const ManifestData &manifest) {
    std::ostringstream ss;
    ss << "Pixel-War Diagnostic Summary\r\n";
    ss << "Generated: " << current_timestamp_iso() << "\r\n";
    ss << "Launcher Version: " << kLauncherVersion << "\r\n";
    ss << "Channel: " << settings.channel << "\r\n";
    ss << "Installed Game Version: " << (settings.last_installed_version.empty() ? "unknown" : settings.last_installed_version) << "\r\n";
    ss << "Manifest Version: " << (manifest.version.empty() ? "none" : manifest.version) << "\r\n";
    ss << "Godot Engine Target: " << (manifest.engine_version.empty() ? kDefaultEngineVersion : manifest.engine_version) << "\r\n";
    ss << "Core Build Hash: " << (manifest.core_build_hash.empty() ? "n/a" : manifest.core_build_hash) << "\r\n";
    ss << "Renderer Setting: " << settings.renderer << "\r\n";
    ss << "Window Mode: " << settings.window_mode << " (Resolution: " << settings.resolution << ", VSync: " << settings.vsync << ")\r\n\r\n";

    // OS Version via RtlGetVersion (accurate on Windows 10/11)
    typedef LONG(WINAPI *RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            RTL_OSVERSIONINFOW vi{};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (fn(&vi) == 0) {
                ss << "OS: Windows " << vi.dwMajorVersion << "." << vi.dwMinorVersion
                   << " (Build " << vi.dwBuildNumber << ")\r\n";
            }
        }
    }

    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    ss << "CPU Logical Processors: " << si.dwNumberOfProcessors << "\r\n";

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        ss << "RAM Total: " << (ms.ullTotalPhys / (1024ull * 1024ull)) << " MB\r\n";
        ss << "RAM Available: " << (ms.ullAvailPhys / (1024ull * 1024ull)) << " MB\r\n";
    }

    // Active GPU display devices
    ss << "GPU Adapters:\r\n";
    std::vector<std::string> seen_gpus;
    for (DWORD i = 0; i < 16; ++i) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(nullptr, i, &dd, 0)) break;
        std::string gname = wide_u8(dd.DeviceString);
        if (!gname.empty() && std::find(seen_gpus.begin(), seen_gpus.end(), gname) == seen_gpus.end()) {
            seen_gpus.push_back(gname);
            ss << "  - " << gname << "\r\n";
        }
    }

    // Installed key files summary (no personal files)
    ss << "\r\nInstalled Key Files:\r\n";
    const char *keys[] = {
        "game.pck",
        "bin/libpixelwar_core.windows.template_release.x86_64.dll",
        "pixelwar_core.gdextension",
        "Pixel-War-Launcher.exe",
        "launcher_config.json"
    };
    for (const char *k : keys) {
        fs::path fp = install_dir / utf8_w(k);
        if (file_exists_regular(fp)) {
            ss << "  [OK] " << k << " (" << file_size_safe(fp) << " bytes)\r\n";
        } else {
            ss << "  [--] " << k << " (missing)\r\n";
        }
    }
    return ss.str();
}

inline bool collect_diagnostic_logs_zip(const fs::path &install_dir,
                                        const fs::path &exe_dir,
                                        const LauncherSettings &settings,
                                        const ManifestData &manifest,
                                        const fs::path &zip_out_path,
                                        std::string &out_err) {
    std::vector<pw_zip::ZipWriteEntry> entries;

    auto add_text_entry = [&](const std::string &name, const std::string &text) {
        std::string clean = scrub_secrets(text);
        pw_zip::ZipWriteEntry e;
        e.archive_name = name;
        e.data.assign(clean.begin(), clean.end());
        entries.push_back(std::move(e));
    };

    // 1. System & build summary
    add_text_entry("system_summary.txt", build_system_summary(install_dir, settings, manifest));

    // 2. Launcher log
    if (!g_log_path.empty() && file_exists_regular(g_log_path)) {
        std::lock_guard<std::mutex> lk(g_log_mtx);
        auto b = read_file_bytes(g_log_path, 2u * 1024u * 1024u);
        std::string txt(b.begin(), b.end());
        add_text_entry("launcher.log", txt);
    }

    // 3. Cached or local release_manifest.json + launcher_config.json
    fs::path cache_m = install_dir / L"user_data" / utf8_w("manifest_cache_" + settings.channel + ".json");
    if (file_exists_regular(cache_m)) {
        add_text_entry("release_manifest.json", read_file_str(cache_m));
    } else if (file_exists_regular(install_dir / L"release_manifest.json")) {
        add_text_entry("release_manifest.json", read_file_str(install_dir / L"release_manifest.json"));
    }

    if (file_exists_regular(exe_dir / L"launcher_config.json")) {
        add_text_entry("launcher_config.json", read_file_str(exe_dir / L"launcher_config.json"));
    } else if (file_exists_regular(install_dir / L"launcher_config.json")) {
        add_text_entry("launcher_config.json", read_file_str(install_dir / L"launcher_config.json"));
    }

    if (file_exists_regular(install_dir / L"user_data" / L"launcher_settings.json")) {
        add_text_entry("launcher_settings.json", read_file_str(install_dir / L"user_data" / L"launcher_settings.json"));
    }

    // 4. Recent Godot logs from user://logs/ (max 5 newest, max 2 MB each)
    fs::path gd_logs = get_godot_userdata_dir() / L"logs";
    std::error_code ec;
    if (!gd_logs.empty() && fs::exists(gd_logs, ec) && fs::is_directory(gd_logs, ec)) {
        std::vector<std::pair<int64_t, fs::path>> log_files;
        for (const auto &de : fs::directory_iterator(gd_logs, ec)) {
            if (!de.is_regular_file(ec)) continue;
            std::wstring ext = to_lower_w(de.path().extension().wstring());
            if (ext == L".log" || ext == L".txt") {
                log_files.emplace_back(file_mtime_epoch(de.path()), de.path());
            }
        }
        std::sort(log_files.begin(), log_files.end(),
                  [](const auto &a, const auto &b) { return a.first > b.first; });
        size_t take = std::min<size_t>(5, log_files.size());
        for (size_t i = 0; i < take; ++i) {
            auto b = read_file_bytes(log_files[i].second, 2u * 1024u * 1024u);
            std::string txt(b.begin(), b.end());
            add_text_entry("godot_logs/" + wide_u8(log_files[i].second.filename().wstring()), txt);
        }
    }

    return pw_zip::create_zip_from_entries(zip_out_path, entries, out_err);
}

// ============================================================================
// Self-Update Atomic Swap (.exe -> .old, .new -> .exe) + Auto-Restart + Rollback
// ============================================================================
inline bool cleanup_old_launcher_binary(const fs::path &exe_path) {
    fs::path old_path = exe_path;
    old_path += L".old";
    std::error_code ec;
    if (!fs::exists(old_path, ec)) return false;
    for (int i = 0; i < 15; ++i) {
        if (DeleteFileW(old_path.c_str()) || !fs::exists(old_path, ec)) {
            log_line("Cleaned up previous launcher binary: " + wide_u8(old_path.wstring()));
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
}

inline bool perform_self_update_swap_and_restart(const fs::path &exe_path,
                                                 const fs::path &new_exe_path,
                                                 const std::wstring &relaunch_args,
                                                 std::string &out_err) {
    std::string pe_err;
    if (!validate_pe_executable(new_exe_path, pe_err)) {
        out_err = pe_err;
        return false;
    }

    fs::path old_path = exe_path;
    old_path += L".old";
    std::error_code ec;
    DeleteFileW(old_path.c_str());

    // Step 1: Rename running exe -> .old (supported atomically on Windows NTFS/FAT!)
    if (!MoveFileExW(exe_path.c_str(), old_path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DWORD gle = GetLastError();
        log_line("Direct rename to .old blocked (err=" + std::to_string(gle) + "), using fallback swap helper");

        // Fallback helper script only if antivirus/EDR locks the rename
        fs::path helper = exe_path.parent_path() / L"pw_self_update_helper.cmd";
        std::ostringstream bat;
        bat << "@echo off\r\n"
            << "setlocal\r\n"
            << "set \"CUR=" << wide_u8(exe_path.wstring()) << "\"\r\n"
            << "set \"NEW=" << wide_u8(new_exe_path.wstring()) << "\"\r\n"
            << "set \"OLD=" << wide_u8(old_path.wstring()) << "\"\r\n"
            << "for /L %%i in (1,1,15) do (\r\n"
            << "  ping 127.0.0.1 -n 2 >nul\r\n"
            << "  move /Y \"%CUR%\" \"%OLD%\" >nul 2>&1 && goto :swap\r\n"
            << ")\r\n"
            << "exit /b 1\r\n"
            << ":swap\r\n"
            << "move /Y \"%NEW%\" \"%CUR%\" >nul 2>&1\r\n"
            << "if errorlevel 1 (\r\n"
            << "  move /Y \"%OLD%\" \"%CUR%\" >nul 2>&1\r\n"
            << "  exit /b 1\r\n"
            << ")\r\n"
            << "start \"\" \"%CUR%\" " << wide_u8(relaunch_args) << "\r\n"
            << "del /F /Q \"%~f0\" >nul 2>&1\r\n";
        if (!write_file_atomic(helper, bat.str())) {
            out_err = "Не удалось подготовить резервный перенос обновления лаунчера";
            return false;
        }
        std::wstring cmd = L"cmd.exe /C \"" + helper.wstring() + L"\"";
        std::vector<wchar_t> mcmd(cmd.begin(), cmd.end());
        mcmd.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, mcmd.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, exe_path.parent_path().c_str(), &si, &pi)) {
            out_err = "Не удалось запустить помощник самообновления";
            return false;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    // Step 2: Move validated .new -> .exe
    if (!MoveFileExW(new_exe_path.c_str(), exe_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD gle = GetLastError();
        // Immediate rollback!
        MoveFileExW(old_path.c_str(), exe_path.c_str(), MOVEFILE_REPLACE_EXISTING);
        out_err = "Ошибка подмены файла лаунчера (код " + std::to_string(gle) + "), выполнен откат";
        return false;
    }

    // Step 3: Spawn updated launcher with --after-self-update (+ optional --launch-game)
    std::wstring cmd = L"\"" + exe_path.wstring() + L"\" " + relaunch_args;
    std::vector<wchar_t> mcmd(cmd.begin(), cmd.end());
    mcmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe_path.c_str(), mcmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, exe_path.parent_path().c_str(), &si, &pi)) {
        DWORD gle = GetLastError();
        // Rollback to working .old binary!
        DeleteFileW(exe_path.c_str());
        MoveFileExW(old_path.c_str(), exe_path.c_str(), MOVEFILE_REPLACE_EXISTING);
        out_err = "Не удалось запустить обновлённый лаунчер (код " + std::to_string(gle) + "), выполнен откат";
        return false;
    }

    log_line("Self-update succeeded: spawned new PID=" + std::to_string(pi.dwProcessId));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace pw_core
