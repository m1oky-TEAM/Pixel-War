// ============================================================================
// Pixel-War Unified Launcher — "Цифровой штаб" (Native C++20 Win32 + GDI+)
// Zero runtime dependencies (no Godot, no Python, no .NET required on player PC)
// ============================================================================
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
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
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "launcher_core.h"

namespace {

namespace fs = std::filesystem;
using namespace pw_core;

constexpr int kBaseW = 1080;
constexpr int kBaseH = 660;
constexpr wchar_t kWndClassName[] = L"PixelWarDigitalHQLaucherWndV2";

constexpr UINT WM_APP_UPDATE_UI = WM_APP + 101;
constexpr UINT WM_APP_JOB_DONE  = WM_APP + 102;
constexpr UINT WM_APP_TRAY      = WM_APP + 103;
constexpr UINT_PTR kAnimTimerId = 1;
constexpr UINT kTrayIconId      = 1001;

constexpr UINT kTrayCmdOpen   = 4001;
constexpr UINT kTrayCmdPause  = 4002;
constexpr UINT kTrayCmdCancel = 4003;
constexpr UINT kTrayCmdExit   = 4004;

// Color Palette ("Цифровой штаб": Graphite + Amber, crisp 0-2px radii)
constexpr COLORREF COL_BG_DARK    = RGB(13, 16, 22);
constexpr COLORREF COL_BG_PANEL   = RGB(20, 25, 33);
constexpr COLORREF COL_BG_CARD    = RGB(26, 33, 44);
constexpr COLORREF COL_BG_HOVER   = RGB(36, 45, 60);
constexpr COLORREF COL_BORDER     = RGB(48, 58, 74);
constexpr COLORREF COL_BORDER_HI  = RGB(78, 92, 114);
constexpr COLORREF COL_AMBER      = RGB(245, 158, 11);
constexpr COLORREF COL_AMBER_HOV  = RGB(251, 191, 36);
constexpr COLORREF COL_AMBER_DARK = RGB(146, 92, 12);
constexpr COLORREF COL_AMBER_BG   = RGB(44, 34, 15);
constexpr COLORREF COL_TEXT_PRI   = RGB(241, 245, 249);
constexpr COLORREF COL_TEXT_SEC   = RGB(168, 180, 198);
constexpr COLORREF COL_TEXT_MUTED = RGB(112, 126, 148);
constexpr COLORREF COL_TEXT_DARK  = RGB(14, 17, 23);
constexpr COLORREF COL_GREEN      = RGB(52, 211, 153);
constexpr COLORREF COL_GREEN_BG   = RGB(18, 42, 34);
constexpr COLORREF COL_CYAN       = RGB(56, 189, 248);
constexpr COLORREF COL_CYAN_BG    = RGB(16, 38, 52);
constexpr COLORREF COL_RED        = RGB(239, 68, 68);
constexpr COLORREF COL_RED_BG     = RGB(58, 22, 24);

struct CliOptions {
    std::wstring install_dir_override;
    std::wstring config_override;
    std::string manifest_url_override;
    std::string channel_override;
    std::wstring capture_ui_path;
    std::string capture_view;         // "main" | "settings"
    std::wstring test_result_path;
    std::wstring export_logs_path;
    int test_dpi_percent = 0;         // 0 = system DPI; 100/125/150/200 for QA
    bool dev_allow_http = false;
    bool force_offline = false;
    bool check_updates_exit = false;
    bool auto_sync_exit = false;
    bool verify_files_on_start = false;
    bool after_self_update = false;
    bool launch_game_flag = false;
    bool no_launch = false;
    bool no_auto_retry = false;
    bool test_minimize_tray = false;
    bool start_minimized_tray = false;
    bool force_reimport = false;
    bool print_version = false;
};

enum class PipelineStage {
    Idle = 0,
    Analyze = 1,
    Download = 2,
    Verify = 3,
    Extract = 4,
    SelfUpdate = 5,
    Done = 6,
    Error = 7,
    Paused = 8
};

enum class CtaMode {
    Play,
    Update,
    Install,
    Retry,
    Busy
};

enum ButtonId : int {
    BTN_NONE = 0,
    // Top bar
    BTN_CHANNEL_BADGE = 1,
    BTN_CHECK_UPDATES = 2,
    BTN_SETTINGS = 3,
    BTN_TRAY = 4,
    BTN_MINIMIZE = 5,
    BTN_CLOSE = 6,
    // Main view
    BTN_CTA = 10,
    BTN_PAUSE = 11,
    BTN_CANCEL = 12,
    BTN_NEWS_UP = 13,
    BTN_NEWS_DOWN = 14,
    BTN_CARD_VERIFY = 15,
    BTN_CARD_LOGS = 16,
    BTN_TOAST_CLOSE = 17,
    // Settings modal (20..59)
    BTN_SET_CLOSE = 20,
    BTN_SET_CH_STABLE = 21,
    BTN_SET_CH_DEV = 22,
    BTN_SET_BROWSE_DIR = 23,
    BTN_SET_REN_AUTO = 24,
    BTN_SET_REN_VULKAN = 25,
    BTN_SET_REN_OPENGL = 26,
    BTN_SET_WIN_FULL = 27,
    BTN_SET_WIN_BORDERLESS = 28,
    BTN_SET_WIN_WINDOWED = 29,
    BTN_SET_VSYNC_OFF = 30,
    BTN_SET_VSYNC_ON = 31,
    BTN_SET_VSYNC_ADAPT = 32,
    BTN_SET_RES_CYCLE = 33,
    BTN_SET_CHK_AUTOCHECK = 34,
    BTN_SET_CHK_AUTOLAUNCH = 35,
    BTN_SET_CHK_MINTRAY = 36,
    BTN_SET_CHK_CLOSELAUNCH = 37,
    BTN_SET_CHK_AUTOSTART = 38,
    BTN_SET_VERIFY = 39,
    BTN_SET_SAFE_LAUNCH = 40,
    BTN_SET_OPEN_GAME = 41,
    BTN_SET_OPEN_SAVES = 42,
    BTN_SET_CLEAR_CACHE = 43,
    BTN_SET_COLLECT_LOGS = 44,
    // Close confirmation modal (60..69)
    BTN_CONFIRM_TRAY = 60,
    BTN_CONFIRM_EXIT = 61,
    BTN_CONFIRM_STAY = 62
};

struct UiButton {
    int id = BTN_NONE;
    RECT rc{0, 0, 0, 0};
    std::wstring text;
    std::wstring subtext;
    bool enabled = true;
    bool visible = true;
    bool active = false;      // selected segmented/toggle state
    bool checked = false;     // checkbox state
};

// GDI+ helper to load PNG from memory buffer (embedded RCDATA resource!)
inline Gdiplus::Bitmap *load_bitmap_from_memory(const void *data, size_t len) {
    if (!data || len == 0) return nullptr;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len);
    if (!hMem) return nullptr;
    void *ptr = GlobalLock(hMem);
    if (!ptr) {
        GlobalFree(hMem);
        return nullptr;
    }
    std::memcpy(ptr, data, len);
    GlobalUnlock(hMem);

    IStream *stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &stream)) || !stream) {
        GlobalFree(hMem);
        return nullptr;
    }
    Gdiplus::Bitmap *bmp = Gdiplus::Bitmap::FromStream(stream);
    stream->Release();
    if (bmp && bmp->GetLastStatus() != Gdiplus::Ok) {
        delete bmp;
        return nullptr;
    }
    return bmp;
}

inline void enable_per_monitor_dpi_v2() {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        using SetCtxFn = BOOL(WINAPI *)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetCtxFn>(GetProcAddress(u32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
    }
    SetProcessDPIAware();
}

inline UINT query_window_dpi(HWND hwnd) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        using GetDpiWndFn = UINT(WINAPI *)(HWND);
        auto fn = reinterpret_cast<GetDpiWndFn>(GetProcAddress(u32, "GetDpiForWindow"));
        if (fn && hwnd) {
            UINT d = fn(hwnd);
            if (d >= 96 && d <= 384) return d;
        }
    }
    HDC dc = GetDC(hwnd);
    UINT d = dc ? static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX)) : 96u;
    if (dc) ReleaseDC(hwnd, dc);
    return (d >= 96) ? d : 96u;
}

class LauncherApp {
public:
    LauncherApp(HINSTANCE hinst, fs::path exe_path, CliOptions cli)
        : hinst_(hinst), exe_path_(std::move(exe_path)), cli_(std::move(cli)) {
        exe_dir_ = exe_path_.parent_path();

        // Allow local HTTP ONLY via explicit CLI flag or env var
        if (!cli_.dev_allow_http) {
            wchar_t env_buf[32] = {};
            DWORD n = GetEnvironmentVariableW(L"PW_LAUNCHER_ALLOW_HTTP", env_buf, static_cast<DWORD>(std::size(env_buf)));
            if (n > 0 && std::wstring(env_buf, n) == L"1") {
                cli_.dev_allow_http = true;
            }
        }

        settings_.install_dir = exe_dir_.wstring();
        if (!cli_.install_dir_override.empty()) {
            settings_.install_dir = cli_.install_dir_override;
        }
        settings_path_ = fs::path(settings_.install_dir) / L"user_data" / L"launcher_settings.json";
        load_settings(settings_path_, settings_);
        if (!cli_.install_dir_override.empty()) {
            settings_.install_dir = cli_.install_dir_override;
        }
        if (cli_.channel_override == "stable" || cli_.channel_override == "dev") {
            settings_.channel = cli_.channel_override;
        }

        config_ = load_launcher_config(exe_dir_, fs::path(settings_.install_dir), fs::path(cli_.config_override));
        if (settings_.channel != "stable" && settings_.channel != "dev") {
            settings_.channel = config_.default_channel;
        }

        g_log_path = fs::path(settings_.install_dir) / L"user_data" / L"launcher.log";
        start_with_windows_ = is_windows_autostart_enabled();
        log_line(std::string("Launcher v") + kLauncherVersion + " started. install_dir=" +
                 wide_u8(settings_.install_dir) + " channel=" + settings_.channel +
                 " allow_http=" + (cli_.dev_allow_http ? "1" : "0") +
                 " start_tray=" + (cli_.start_minimized_tray ? "1" : "0"));

        // Clean up lingering .old binary after self-update or normal start
        if (cleanup_old_launcher_binary(exe_path_)) {
            after_self_update_cleaned_old_ = true;
        }
        if (cli_.after_self_update) {
            show_toast(L"Лаунчер обновлён до версии v" + utf8_w(kLauncherVersion), false);
        }

        Gdiplus::GdiplusStartupInput gsi;
        Gdiplus::GdiplusStartup(&gdip_token_, &gsi, nullptr);

        load_private_fonts();
        load_logo_and_bg_art();
        load_cached_news_and_status();
    }

    ~LauncherApp() {
        stop_worker_join();
        remove_tray_icon();
        if (taskbar_) { taskbar_->Release(); taskbar_ = nullptr; }
        if (bg_image_) { delete bg_image_; bg_image_ = nullptr; }
        if (logo_image_) { delete logo_image_; logo_image_ = nullptr; }
        destroy_fonts();
        if (hicon_big_) DestroyIcon(hicon_big_);
        if (hicon_small_) DestroyIcon(hicon_small_);
        for (const auto &fp : loaded_font_files_) {
            RemoveFontResourceExW(fp.c_str(), FR_PRIVATE, nullptr);
        }
        if (gdip_token_) Gdiplus::GdiplusShutdown(gdip_token_);
    }

    int run() {
        if (cli_.print_version) {
            write_test_result_json();
            return 0;
        }

        if (!cli_.export_logs_path.empty()) {
            std::string err;
            bool ok = collect_diagnostic_logs_zip(
                fs::path(settings_.install_dir), exe_dir_, settings_, manifest_,
                fs::path(cli_.export_logs_path), err);
            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.job_succeeded = ok;
                prog_.last_error = err;
            }
            write_test_result_json();
            return ok ? 0 : 2;
        }

        // Load crisp multi-size app icon from embedded RC resource (ID 1)
        hicon_big_ = static_cast<HICON>(LoadImageW(
            hinst_, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
        hicon_small_ = static_cast<HICON>(LoadImageW(
            hinst_, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = &LauncherApp::wnd_proc_static;
        wc.hInstance = hinst_;
        wc.hIcon = hicon_big_;
        wc.hIconSm = hicon_small_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWndClassName;
        RegisterClassExW(&wc);

        // Determine initial DPI
        HDC sdc = GetDC(nullptr);
        dpi_ = sdc ? static_cast<UINT>(GetDeviceCaps(sdc, LOGPIXELSX)) : 96u;
        if (sdc) ReleaseDC(nullptr, sdc);
        if (cli_.test_dpi_percent >= 100 && cli_.test_dpi_percent <= 200) {
            dpi_ = static_cast<UINT>(MulDiv(96, cli_.test_dpi_percent, 100));
        }
        recalc_scaled_metrics();

        int sx = GetSystemMetrics(SM_CXSCREEN);
        int sy = GetSystemMetrics(SM_CYSCREEN);
        int wx = std::max(10, (sx - win_w_) / 2);
        int wy = std::max(10, (sy - win_h_) / 2);

        // Non-topmost taskbar window with working Minimize & System Menu!
        hwnd_ = CreateWindowExW(
            WS_EX_APPWINDOW,
            kWndClassName,
            L"PIXEL-WAR — Центр запуска",
            WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
            wx, wy, win_w_, win_h_,
            nullptr, nullptr, hinst_, this
        );
        if (!hwnd_) return 1;
        msg_taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");

        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hicon_big_));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hicon_small_));

        if (cli_.test_dpi_percent == 0) {
            UINT wd = query_window_dpi(hwnd_);
            if (wd != dpi_) {
                dpi_ = wd;
                recalc_scaled_metrics();
                SetWindowPos(hwnd_, nullptr, wx, wy, win_w_, win_h_, SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        create_scaled_fonts();

        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            com_init_ = true;
            if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_ITaskbarList3, reinterpret_cast<void **>(&taskbar_)))) {
                taskbar_->HrInit();
            }
        }

        if (cli_.capture_view == "settings") {
            settings_open_ = true;
            start_with_windows_ = is_windows_autostart_enabled();
        }

        if (cli_.start_minimized_tray && cli_.capture_ui_path.empty()) {
            // Start strictly in the system tray without flashing a visible window!
            hide_to_tray();
        } else {
            ShowWindow(hwnd_, SW_SHOW);
            UpdateWindow(hwnd_);
        }
        SetTimer(hwnd_, kAnimTimerId, 50, nullptr);

        // Start initial background task
        if (cli_.verify_files_on_start) {
            start_worker_job(JobKind::VerifyAndRepair);
        } else if (cli_.after_self_update) {
            start_worker_job(JobKind::PostSelfUpdateResume);
        } else if (cli_.auto_sync_exit) {
            start_worker_job(JobKind::SyncAndUpdate);
        } else if (cli_.check_updates_exit) {
            start_worker_job(JobKind::CheckUpdatesManual);
        } else {
            start_worker_job(JobKind::StartupFastCheck);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        stop_worker_join();
        remove_tray_icon();
        if (taskbar_) { taskbar_->Release(); taskbar_ = nullptr; }
        if (com_init_) { CoUninitialize(); com_init_ = false; }
        return exit_code_;
    }

private:
    enum class JobKind {
        None,
        StartupFastCheck,
        CheckUpdatesManual,
        SyncAndUpdate,
        VerifyAndRepair,
        PrepareAndLaunch,
        SafeLaunch,
        PostSelfUpdateResume
    };

    struct SharedProgress {
        PipelineStage stage = PipelineStage::Idle;
        CtaMode cta = CtaMode::Play;
        double progress = 0.0;
        uint64_t downloaded_bytes = 0;
        uint64_t total_bytes = 0;
        uint64_t session_downloaded_bytes = 0;
        double speed_bps = 0.0;
        double eta_sec = 0.0;
        int files_checked = 0;
        int files_repaired = 0;
        int files_errors = 0;
        bool offline_mode = false;
        bool job_active = false;
        bool job_succeeded = false;
        bool has_pending_update = false;
        bool need_install = false;
        bool self_update_done = false;
        bool resumed_from_range = false;
        bool not_modified_304 = false;
        bool engine_installed = false;
        DWORD last_http_status = 0;
        uint64_t pending_download_bytes = 0;
        uint64_t disk_bytes = 0;

        std::wstring status_text = L"Проверка установки...";
        std::wstring detail_text = L"";
        std::wstring verify_report = L"";
        std::wstring version_badge = L"v0.5.0";
        std::wstring installed_ver_text = L"—";
        std::wstring engine_ver_text = L"4.5.1-stable";
        std::wstring core_hash_text = L"—";
        std::wstring last_update_text = L"—";
        std::wstring last_check_text = L"—";
        std::wstring update_banner_text = L"";
        std::string last_error;
        std::string launched_cmd;
        std::vector<NewsEntry> news;
    };

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    ITaskbarList3 *taskbar_ = nullptr;
    bool com_init_ = false;
    ULONG_PTR gdip_token_ = 0;

    fs::path exe_path_;
    fs::path exe_dir_;
    fs::path settings_path_;
    CliOptions cli_;
    LauncherConfig config_;
    LauncherSettings settings_;
    ManifestData manifest_;
    bool has_manifest_ = false;

    UINT dpi_ = 96;
    int win_w_ = kBaseW;
    int win_h_ = kBaseH;

    HICON hicon_big_ = nullptr;
    HICON hicon_small_ = nullptr;
    Gdiplus::Bitmap *bg_image_ = nullptr;
    Gdiplus::Bitmap *logo_image_ = nullptr;

    std::vector<std::wstring> loaded_font_files_;
    bool has_tektur_ = false;
    bool has_plex_ = false;
    bool has_mono_ = false;
    HFONT f_logo_ = nullptr;
    HFONT f_hero_ = nullptr;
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
    JobKind last_retryable_job_ = JobKind::SyncAndUpdate;

    bool settings_open_ = false;
    bool start_with_windows_ = false;
    bool close_confirm_open_ = false;
    bool tray_added_ = false;
    bool tray_err_logged_ = false;
    UINT msg_taskbar_created_ = 0;
    bool hidden_to_tray_ = false;
    bool toast_visible_ = false;
    bool toast_is_error_ = false;
    std::wstring toast_text_;
    std::wstring settings_feedback_;
    int news_scroll_ = 0;
    int hover_btn_ = BTN_NONE;
    int anim_tick_ = 0;
    bool capture_done_ = false;
    bool test_min_triggered_ = false;
    bool test_min_passed_ = false;
    bool test_pause_triggered_ = false;
    bool test_pause_resumed_ = false;
    bool after_self_update_cleaned_old_ = false;
    int exit_code_ = 0;

    std::vector<UiButton> buttons_;

    int S(int logical_px) const {
        return MulDiv(logical_px, static_cast<int>(dpi_), 96);
    }

    RECT SR(int l, int t, int r, int b) const {
        return RECT{S(l), S(t), S(r), S(b)};
    }

    void recalc_scaled_metrics() {
        win_w_ = S(kBaseW);
        win_h_ = S(kBaseH);
    }

    void show_toast(const std::wstring &text, bool is_error) {
        toast_text_ = text;
        toast_is_error_ = is_error;
        toast_visible_ = !text.empty();
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    }

    // -----------------------------------------------------------------------
    // Fonts & Art Assets
    // -----------------------------------------------------------------------
    void load_private_fonts() {
        fs::path fdir = fs::path(settings_.install_dir) / L"assets" / L"fonts";
        std::error_code ec;
        if (!fs::exists(fdir, ec)) fdir = exe_dir_ / L"assets" / L"fonts";

        const wchar_t *files[] = {
            L"Tektur-Variable.ttf",
            L"IBMPlexSans-Regular.ttf",
            L"IBMPlexSans-Medium.ttf",
            L"IBMPlexSans-SemiBold.ttf",
            L"IBMPlexSans-Bold.ttf",
            L"JetBrainsMono-Regular.ttf",
            L"JetBrainsMono-SemiBold.ttf"
        };
        for (const wchar_t *fn : files) {
            fs::path p = fdir / fn;
            if (file_exists_regular(p) && AddFontResourceExW(p.c_str(), FR_PRIVATE, nullptr) > 0) {
                loaded_font_files_.push_back(p.wstring());
                std::wstring n(fn);
                if (n.find(L"Tektur") != std::wstring::npos) has_tektur_ = true;
                if (n.find(L"IBMPlexSans") != std::wstring::npos) has_plex_ = true;
                if (n.find(L"JetBrainsMono") != std::wstring::npos) has_mono_ = true;
            }
        }
    }

    void destroy_fonts() {
        auto del = [](HFONT &f) { if (f) { DeleteObject(f); f = nullptr; } };
        del(f_logo_); del(f_hero_); del(f_head_); del(f_body_);
        del(f_body_b_); del(f_small_); del(f_mono_); del(f_mono_b_); del(f_cta_);
    }

    void create_scaled_fonts() {
        destroy_fonts();
        const wchar_t *disp_face = has_tektur_ ? L"Tektur" : L"Segoe UI";
        const wchar_t *body_face = has_plex_   ? L"IBM Plex Sans" : L"Segoe UI";
        const wchar_t *mono_face = has_mono_   ? L"JetBrains Mono" : L"Consolas";

        auto mk = [&](const wchar_t *face, int px, int weight) -> HFONT {
            return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
        };
        f_logo_   = mk(disp_face, 20, FW_BOLD);
        f_hero_   = mk(disp_face, 26, FW_BOLD);
        f_head_   = mk(body_face, 13, FW_BOLD);
        f_body_   = mk(body_face, 13, FW_NORMAL);
        f_body_b_ = mk(body_face, 13, FW_SEMIBOLD);
        f_small_  = mk(body_face, 11, FW_NORMAL);
        f_mono_   = mk(mono_face, 12, FW_NORMAL);
        f_mono_b_ = mk(mono_face, 12, FW_SEMIBOLD);
        f_cta_    = mk(disp_face, 20, FW_BOLD);
    }

    void load_logo_and_bg_art() {
        // 1. Load green Pixel-War avatar PNG: try embedded RCDATA 101 first, then disk fallback
        if (!logo_image_) {
            HRSRC hres = FindResourceW(hinst_, MAKEINTRESOURCEW(101), RT_RCDATA);
            if (hres) {
                HGLOBAL hglob = LoadResource(hinst_, hres);
                DWORD sz = SizeofResource(hinst_, hres);
                if (hglob && sz > 0) {
                    const void *ptr = LockResource(hglob);
                    logo_image_ = load_bitmap_from_memory(ptr, sz);
                }
            }
            if (!logo_image_) {
                fs::path cands[] = {
                    fs::path(settings_.install_dir) / L"assets" / L"branding" / L"pixel-war_logo_256.png",
                    fs::path(settings_.install_dir) / L"assets" / L"branding" / L"pixel-war_logo.png",
                    exe_dir_ / L"assets" / L"branding" / L"pixel-war_logo_256.png",
                    exe_dir_ / L"assets" / L"branding" / L"pixel-war_logo.png"
                };
                for (const auto &p : cands) {
                    if (file_exists_regular(p)) {
                        auto *b = Gdiplus::Bitmap::FromFile(p.c_str());
                        if (b && b->GetLastStatus() == Gdiplus::Ok) { logo_image_ = b; break; }
                        delete b;
                    }
                }
            }
        }

        // 2. Load tactical world map art for hero banner background
        if (bg_image_) { delete bg_image_; bg_image_ = nullptr; }
        fs::path cands[] = {
            fs::path(settings_.install_dir) / L"data" / L"world_map" / L"preview_political.png",
            exe_dir_ / L"data" / L"world_map" / L"preview_political.png"
        };
        for (const auto &p : cands) {
            if (file_exists_regular(p)) {
                auto *b = Gdiplus::Bitmap::FromFile(p.c_str());
                if (b && b->GetLastStatus() == Gdiplus::Ok) { bg_image_ = b; break; }
                delete b;
            }
        }
    }

    void load_cached_news_and_status() {
        fs::path idir(settings_.install_dir);
        ManifestData m;
        std::string err;

        // Try cached channel manifest first, then local release_manifest.json
        fs::path ch_cache = idir / L"user_data" / utf8_w("manifest_cache_" + settings_.channel + ".json");
        std::string raw = read_file_str(ch_cache);
        if (raw.empty()) raw = read_file_str(idir / L"release_manifest.json");
        if (raw.empty()) raw = read_file_str(exe_dir_ / L"release_manifest.json");
        if (!raw.empty() && parse_manifest_json(raw, config_, m, err)) {
            manifest_ = m;
            has_manifest_ = true;
            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.version_badge = L"v" + utf8_w(m.version);
                prog_.engine_ver_text = utf8_w(m.engine_version);
                if (!m.core_build_hash.empty()) prog_.core_hash_text = utf8_w(m.core_build_hash);
                if (!m.news.empty()) prog_.news = m.news;
                prog_.engine_installed = is_engine_version_installed(idir, m) || !find_system_godot_fallback().empty();
            }
            update_ui_async();
        }

        std::lock_guard<std::mutex> lk(prog_mtx_);
        if (has_manifest_ && !manifest_.news.empty()) {
            prog_.news = manifest_.news;
        } else {
            prog_.news = {
                NewsEntry{"0.5.0", "2026-12-29", "stable", "ЛАУНЧЕР",
                          "Единый центр запуска Pixel-War",
                          "Автозагрузка движка Godot, проверка файлов SHA-256, каналы обновлений и работа в трее.", {}},
                NewsEntry{"0.4.9", "2026-12-28", "stable", "СЕТЬ",
                          "Мгновенная синхронизация дипломатии",
                          "Аннексии, мирные договоры и территориальные сделки применяются без полной перезагрузки карты.", {}}
            };
        }
        prog_.version_badge = has_manifest_ ? (L"v" + utf8_w(manifest_.version)) :
                              (!settings_.last_installed_version.empty() ? (L"v" + utf8_w(settings_.last_installed_version)) : L"v0.5.0");
        prog_.installed_ver_text = !settings_.last_installed_version.empty()
                                   ? (L"v" + utf8_w(settings_.last_installed_version))
                                   : (is_game_present_locally(idir) ? prog_.version_badge : L"Не установлена");
        prog_.engine_ver_text = utf8_w(has_manifest_ && !manifest_.engine_version.empty() ? manifest_.engine_version : config_.engine_version);
        prog_.core_hash_text = (has_manifest_ && !manifest_.core_build_hash.empty()) ? utf8_w(manifest_.core_build_hash) : L"—";
        prog_.last_update_text = !settings_.last_update_date.empty() ? utf8_w(settings_.last_update_date) : L"—";
        prog_.last_check_text = !settings_.last_check_time.empty() ? utf8_w(settings_.last_check_time) : L"—";
        prog_.disk_bytes = calculate_install_disk_bytes(idir);
    }

    // -----------------------------------------------------------------------
    // System Tray & Taskbar Integration
    // -----------------------------------------------------------------------
    void ensure_tray_icon(const std::wstring &tip) {
        if (!hwnd_) return;
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = hicon_small_ ? hicon_small_ : LoadIconW(nullptr, IDI_APPLICATION);
        wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
        if (!tray_added_) {
            if (Shell_NotifyIconW(NIM_ADD, &nid)) {
                tray_added_ = true;
                tray_err_logged_ = false;
            } else if (!tray_err_logged_) {
                tray_err_logged_ = true;
                DWORD err = GetLastError();
                log_line("Shell_NotifyIconW(NIM_ADD) returned FALSE (err=" + std::to_string(err) + ")");
            }
        } else {
            Shell_NotifyIconW(NIM_MODIFY, &nid);
        }
    }

    void show_tray_balloon(const std::wstring &title, const std::wstring &body) {
        if (!tray_added_ || !hwnd_) return;
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_INFO;
        nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
        wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
        wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    void remove_tray_icon() {
        if (!tray_added_ || !hwnd_) return;
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        tray_added_ = false;
    }

    void hide_to_tray() {
        if (!hwnd_) return;
        std::wstring tip = L"Pixel-War — Центр запуска";
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            if (prog_.job_active) {
                wchar_t buf[128];
                std::swprintf(buf, 128, L"Pixel-War — %d%% (%ls)",
                              static_cast<int>(prog_.progress * 100.0 + 0.5),
                              prog_.status_text.c_str());
                tip = buf;
            }
        }
        ensure_tray_icon(tip);
        ShowWindow(hwnd_, SW_HIDE);
        hidden_to_tray_ = true;
        close_confirm_open_ = false;
    }

    void restore_from_tray() {
        if (!hwnd_) return;
        ShowWindow(hwnd_, SW_SHOW);
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        hidden_to_tray_ = false;
        remove_tray_icon();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void show_tray_context_menu() {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        bool active = false;
        bool paused = false;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            active = prog_.job_active;
            paused = (prog_.stage == PipelineStage::Paused);
        }
        AppendMenuW(menu, MF_STRING, kTrayCmdOpen, L"Открыть лаунчер");
        if (active || paused) {
            AppendMenuW(menu, MF_STRING, kTrayCmdPause, paused ? L"Продолжить загрузку" : L"Пауза");
            AppendMenuW(menu, MF_STRING, kTrayCmdCancel, L"Отменить загрузку");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Выход");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd_);
        TrackPopupMenu(menu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
        PostMessageW(hwnd_, WM_NULL, 0, 0);
        DestroyMenu(menu);
    }

    void sync_taskbar_and_title() {
        if (!hwnd_) return;
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }
        if (snap.job_active) {
            int pct = std::clamp(static_cast<int>(snap.progress * 100.0 + 0.5), 0, 100);
            wchar_t title[160];
            if (snap.speed_bps > 100.0) {
                std::swprintf(title, 160, L"[%d%% | %ls] PIXEL-WAR — Центр запуска",
                              pct, format_speed_w(snap.speed_bps).c_str());
            } else {
                std::swprintf(title, 160, L"[%d%%] PIXEL-WAR — Центр запуска", pct);
            }
            SetWindowTextW(hwnd_, title);
            if (taskbar_) {
                taskbar_->SetProgressState(hwnd_, TBPF_NORMAL);
                taskbar_->SetProgressValue(hwnd_, static_cast<ULONGLONG>(pct), 100);
            }
            if (hidden_to_tray_) {
                ensure_tray_icon(title);
            }
        } else if (snap.stage == PipelineStage::Paused) {
            SetWindowTextW(hwnd_, L"[ПАУЗА] PIXEL-WAR — Центр запуска");
            if (taskbar_) taskbar_->SetProgressState(hwnd_, TBPF_PAUSED);
            if (hidden_to_tray_) ensure_tray_icon(L"Pixel-War — Загрузка на паузе");
        } else if (snap.stage == PipelineStage::Error) {
            SetWindowTextW(hwnd_, L"PIXEL-WAR — Требуется внимание");
            if (taskbar_) taskbar_->SetProgressState(hwnd_, TBPF_ERROR);
        } else {
            SetWindowTextW(hwnd_, L"PIXEL-WAR — Центр запуска");
            if (taskbar_) taskbar_->SetProgressState(hwnd_, TBPF_NOPROGRESS);
            if (hidden_to_tray_) ensure_tray_icon(L"Pixel-War — Готово к запуску");
        }
    }

    // -----------------------------------------------------------------------
    // Runtime & Game Helpers
    // -----------------------------------------------------------------------
    std::wstring find_local_runtime_godot(const fs::path &idir, const std::string &exe_rel) const {
        fs::path rdir = idir / L"runtime" / L"godot";
        if (!exe_rel.empty() && is_safe_rel_path(exe_rel)) {
            fs::path p = rdir / utf8_w(exe_rel);
            if (file_exists_regular(p)) return p.wstring();
        }
        std::error_code ec;
        if (fs::exists(rdir, ec) && fs::is_directory(rdir, ec)) {
            for (const auto &de : fs::recursive_directory_iterator(rdir, ec)) {
                if (!de.is_regular_file(ec)) continue;
                std::wstring fn = to_lower_w(de.path().filename().wstring());
                if (fn.ends_with(L".exe") && fn.find(L"console") == std::wstring::npos &&
                    fn.find(L"godot") != std::wstring::npos) {
                    return de.path().wstring();
                }
            }
        }
        return {};
    }

    std::wstring find_system_godot_fallback() const {
        wchar_t env_buf[1024] = {};
        DWORD n = GetEnvironmentVariableW(L"GODOT_PATH", env_buf, static_cast<DWORD>(std::size(env_buf)));
        if (n > 0 && n < std::size(env_buf)) {
            fs::path p(std::wstring(env_buf, n));
            if (file_exists_regular(p)) return p.wstring();
        }
        const wchar_t *known[] = {
            L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Godot Engine\\godot.windows.opt.tools.64.exe",
            L"C:\\Program Files\\Godot\\Godot.exe"
        };
        for (const wchar_t *k : known) {
            if (file_exists_regular(k)) return k;
        }
        return {};
    }

    bool is_engine_version_installed(const fs::path &idir, const ManifestData &m) const {
        std::wstring gexe = find_local_runtime_godot(idir, m.engine_exe_relpath);
        if (gexe.empty()) return false;
        if (!m.engine_version.empty()) {
            std::string inst_v = read_file_str(idir / L"runtime" / L"godot" / L".engine_version");
            while (!inst_v.empty() && (inst_v.back() == '\r' || inst_v.back() == '\n')) inst_v.pop_back();
            if (!inst_v.empty() && inst_v != m.engine_version) return false;
        }
        return true;
    }

    bool is_game_present_locally(const fs::path &idir) const {
        if (file_exists_regular(idir / L"game.pck")) return true;
        if (file_exists_regular(idir / L"project.godot") &&
            file_exists_regular(idir / L"bin" / L"libpixelwar_core.windows.template_release.x86_64.dll")) {
            return true;
        }
        return false;
    }

    std::string active_manifest_url() const {
        if (!cli_.manifest_url_override.empty()) return cli_.manifest_url_override;
        return config_.manifest_url_for_channel(settings_.channel);
    }

    // -----------------------------------------------------------------------
    // Mirror-aware HTTP helpers
    // -----------------------------------------------------------------------
    std::vector<std::string> build_mirror_candidates(const std::string &primary_url,
                                                     const std::string &asset_tail) const {
        std::vector<std::string> urls;
        if (!primary_url.empty()) urls.push_back(primary_url);
        if (!asset_tail.empty()) {
            for (const auto &mir : config_.mirrors) {
                if (mir.empty()) continue;
                std::string b = mir;
                while (!b.empty() && b.back() == '/') b.pop_back();
                urls.push_back(b + "/" + asset_tail);
            }
        }
        return urls;
    }

    // Fetch remote manifest with ETag / If-None-Match caching & mirror support
    bool fetch_manifest_for_channel(const fs::path &idir,
                                    bool force_refresh,
                                    ManifestData &out_m,
                                    bool &out_offline,
                                    bool &out_not_modified,
                                    DWORD &out_status,
                                    std::string &out_err) {
        out_offline = false;
        out_not_modified = false;
        out_status = 0;

        fs::path cache_json = idir / L"user_data" / utf8_w("manifest_cache_" + settings_.channel + ".json");
        fs::path cache_etag = idir / L"user_data" / utf8_w("manifest_etag_" + settings_.channel + ".txt");

        auto try_load_cached = [&](ManifestData &m_out) -> bool {
            std::string body = read_file_str(cache_json);
            if (body.empty()) body = read_file_str(idir / L"release_manifest.json");
            if (body.empty()) body = read_file_str(exe_dir_ / L"release_manifest.json");
            std::string perr;
            return !body.empty() && parse_manifest_json(body, config_, m_out, perr);
        };

        if (cli_.force_offline) {
            out_offline = true;
            if (try_load_cached(out_m)) return true;
            out_err = "Офлайн-режим: локальный манифест отсутствует";
            return false;
        }

        std::string url = active_manifest_url();
        if (is_placeholder_url(url)) {
            out_offline = true;
            if (try_load_cached(out_m)) return true;
            out_err = "URL манифеста обновлений не настроен в launcher_config.json";
            return false;
        }

        std::string saved_etag;
        if (!force_refresh || file_exists_regular(cache_json)) {
            saved_etag = read_file_str(cache_etag);
            while (!saved_etag.empty() && (saved_etag.back() == '\r' || saved_etag.back() == '\n')) {
                saved_etag.pop_back();
            }
        }

        std::vector<std::string> urls = build_mirror_candidates(url, "release_manifest.json");
        pw_net::HttpResult last_hr;
        std::string body;
        int retries = cli_.no_auto_retry ? 0 : 2;

        for (const auto &u : urls) {
            last_hr = pw_net::http_get_string(u, body, cli_.dev_allow_http, saved_etag, &cancel_flag_, 10000, retries);
            out_status = last_hr.http_status;
            if (last_hr.ok) break;
            if (last_hr.cancelled) {
                out_err = "Отменено";
                return false;
            }
        }

        if (last_hr.ok) {
            if (last_hr.not_modified) {
                out_not_modified = true;
                if (try_load_cached(out_m)) {
                    log_line("Manifest 304 Not Modified (ETag cache hit) channel=" + settings_.channel);
                    return true;
                }
                // Cache file missing despite 304 -> refetch unconditionally
                last_hr = pw_net::http_get_string(url, body, cli_.dev_allow_http, "", &cancel_flag_, 10000, retries);
                out_status = last_hr.http_status;
                if (!last_hr.ok) {
                    out_err = last_hr.error;
                    return false;
                }
            }
            std::string perr;
            if (!parse_manifest_json(body, config_, out_m, perr)) {
                out_err = perr;
                return false;
            }
            write_file_atomic(cache_json, body);
            if (!last_hr.etag.empty()) {
                write_file_atomic(cache_etag, last_hr.etag);
            }
            log_line("Fetched manifest v" + out_m.version + " channel=" + out_m.channel +
                     " files=" + std::to_string(out_m.all_files.size()));
            return true;
        }

        // Network failure -> graceful offline fallback if cached manifest or local game exists
        if (last_hr.network_error) {
            out_offline = true;
            out_err = last_hr.error;
            if (try_load_cached(out_m)) {
                log_line("Offline fallback using cached manifest (" + last_hr.error + ")");
                return true;
            }
            return false;
        }

        // Hard HTTP / HTTPS-policy error (404, 429, HTTP rejected, etc.)
        out_err = last_hr.error;
        return false;
    }

    // -----------------------------------------------------------------------
    // Worker Thread Management
    // -----------------------------------------------------------------------
    void stop_worker_join() {
        cancel_flag_.store(true);
        pause_flag_.store(false);
        if (worker_.joinable()) worker_.join();
        worker_running_.store(false);
    }

    void update_ui_async() {
        if (hwnd_) PostMessageW(hwnd_, WM_APP_UPDATE_UI, 0, 0);
    }

    void set_progress(PipelineStage st, double prog, const std::wstring &status, const std::wstring &detail = L"") {
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.stage = st;
            prog_.progress = std::clamp(prog, 0.0, 1.0);
            prog_.status_text = status;
            if (!detail.empty()) prog_.detail_text = detail;
            if (st == PipelineStage::Analyze || st == PipelineStage::Download ||
                st == PipelineStage::Verify || st == PipelineStage::Extract ||
                st == PipelineStage::SelfUpdate) {
                prog_.cta = CtaMode::Busy;
            }
        }
        update_ui_async();
    }

    void set_job_error(const std::wstring &msg, JobKind retry_job) {
        last_retryable_job_ = retry_job;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.stage = PipelineStage::Error;
            prog_.progress = 0.0;
            prog_.cta = CtaMode::Retry;
            prog_.job_active = false;
            prog_.job_succeeded = false;
            prog_.speed_bps = 0.0;
            prog_.eta_sec = 0.0;
            prog_.status_text = L"Ошибка операции";
            prog_.detail_text = msg;
            prog_.last_error = wide_u8(msg);
        }
        log_line("ERROR: " + wide_u8(msg));
        update_ui_async();
    }

    void set_job_paused(JobKind resume_job) {
        last_retryable_job_ = resume_job;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.stage = PipelineStage::Paused;
            prog_.cta = CtaMode::Retry;
            prog_.job_active = false;
            prog_.job_succeeded = false;
            prog_.speed_bps = 0.0;
            prog_.eta_sec = 0.0;
            prog_.status_text = L"Загрузка приостановлена";
            prog_.detail_text = L"Нажмите «Продолжить» — докачка возобновится с текущего места";
        }
        update_ui_async();
    }

    void set_job_cancelled() {
        fs::path idir(settings_.install_dir);
        bool ready = is_game_present_locally(idir);
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.stage = PipelineStage::Idle;
            prog_.cta = ready ? CtaMode::Play : CtaMode::Install;
            prog_.job_active = false;
            prog_.job_succeeded = false;
            prog_.speed_bps = 0.0;
            prog_.eta_sec = 0.0;
            prog_.status_text = L"Операция отменена";
            prog_.detail_text = L"";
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
            prog_.job_succeeded = false;
            prog_.last_error.clear();
            prog_.speed_bps = 0.0;
            prog_.eta_sec = 0.0;
            prog_.downloaded_bytes = 0;
            prog_.total_bytes = 0;
        }
        update_ui_async();

        worker_ = std::thread([this, kind]() {
            run_worker_job(kind);
            worker_running_.store(false);
            if (hwnd_) PostMessageW(hwnd_, WM_APP_JOB_DONE, static_cast<WPARAM>(kind), 0);
        });
    }

    // -----------------------------------------------------------------------
    // Component Installers (Engine ZIP, Individual Verified Files, Self-Update)
    // -----------------------------------------------------------------------
    bool download_and_install_engine(const fs::path &idir, const ManifestData &m, std::string &out_err) {
        if (is_placeholder_url(m.engine_url)) {
            out_err = "Ссылка на архив движка Godot не настроена в манифесте";
            return false;
        }
        fs::path part = idir / L"cache" / L"godot_runtime.zip.part";
        std::vector<std::string> urls = build_mirror_candidates(m.engine_url, m.engine_archive_name);

        set_progress(PipelineStage::Download, 0.05,
                     L"Загрузка движка Godot " + utf8_w(m.engine_version) + L"...",
                     L"Можно свернуть окно или скрыть его в трей");

        int retries = cli_.no_auto_retry ? 0 : 2;
        pw_net::HttpResult hr;
        for (const auto &u : urls) {
            hr = pw_net::http_download_file(
                u, part, m.engine_size, cli_.dev_allow_http,
                cancel_flag_, pause_flag_,
                [&](const pw_net::DownloadProgress &dp) {
                    double frac = (dp.total > 0) ? (static_cast<double>(dp.downloaded) / static_cast<double>(dp.total)) : 0.5;
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    prog_.stage = PipelineStage::Download;
                    prog_.progress = 0.05 + 0.50 * std::clamp(frac, 0.0, 1.0);
                    prog_.downloaded_bytes = dp.downloaded;
                    prog_.total_bytes = dp.total;
                    prog_.speed_bps = dp.speed_bps;
                    prog_.resumed_from_range = prog_.resumed_from_range || dp.resumed_from_range;
                    prog_.eta_sec = (dp.speed_bps > 100.0 && dp.total > dp.downloaded)
                                    ? (static_cast<double>(dp.total - dp.downloaded) / dp.speed_bps) : 0.0;
                    update_ui_async();
                },
                25000, retries);
            if (hr.ok || hr.paused || hr.cancelled) break;
        }
        if (hr.paused) { out_err = "PAUSED"; return false; }
        if (hr.cancelled) { out_err = "Отменено"; return false; }
        if (!hr.ok) { out_err = hr.error; return false; }

        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.session_downloaded_bytes += file_size_safe(part);
            if (hr.resumed_from_range) prog_.resumed_from_range = true;
        }

        // Strict SHA-256 verification before extracting!
        if (!m.engine_sha256.empty()) {
            set_progress(PipelineStage::Verify, 0.58, L"Проверка SHA-256 архива Godot...", L"");
            std::string actual_sha, herr;
            if (!pw_net::sha256_file_w(part, actual_sha, herr, &cancel_flag_)) {
                out_err = herr;
                return false;
            }
            if (actual_sha != m.engine_sha256) {
                std::error_code ec;
                fs::remove(part, ec);
                out_err = "Несовпадение SHA-256 архива Godot! Файл отклонён.";
                return false;
            }
        }

        // Safe zip-slip-checked unpack into temporary folder -> atomic swap!
        fs::path tmp_dir = idir / L"runtime" / L"godot.tmp";
        fs::path final_dir = idir / L"runtime" / L"godot";
        fs::path bak_dir = idir / L"runtime" / L"godot.bak";
        std::error_code ec;
        fs::remove_all(tmp_dir, ec);

        set_progress(PipelineStage::Extract, 0.65, L"Распаковка движка Godot...", L"");
        std::string zerr;
        bool ok_zip = pw_zip::extract_zip_safe(
            part, tmp_dir, cancel_flag_,
            [&](size_t cur, size_t tot, const std::string &ename) {
                double f = static_cast<double>(cur) / std::max<double>(1.0, static_cast<double>(tot));
                set_progress(PipelineStage::Extract, 0.65 + 0.25 * f,
                             L"Распаковка движка Godot...", utf8_w(ename));
            },
            zerr);
        if (!ok_zip) {
            fs::remove_all(tmp_dir, ec);
            fs::remove(part, ec);
            out_err = zerr;
            return false;
        }

        write_file_atomic(tmp_dir / L".engine_version", m.engine_version);

        // Atomic swap with rollback protection
        fs::remove_all(bak_dir, ec);
        bool had_old = fs::exists(final_dir, ec);
        if (had_old) {
            fs::rename(final_dir, bak_dir, ec);
            if (ec) {
                fs::remove_all(tmp_dir, ec);
                out_err = "Не удалось заменить папку движка Godot (возможно, игра запущена)";
                return false;
            }
        }
        fs::rename(tmp_dir, final_dir, ec);
        if (ec) {
            if (had_old) fs::rename(bak_dir, final_dir, ec);
            fs::remove_all(tmp_dir, ec);
            out_err = "Ошибка перемещения распакованного движка Godot";
            return false;
        }
        fs::remove_all(bak_dir, ec);
        fs::remove(part, ec); // Cleanup temp archive!

        log_line("Installed Godot runtime v" + m.engine_version);
        return true;
    }

    bool download_verified_file(const fs::path &idir,
                                const ManifestFile &mf,
                                double base_prog,
                                double span_prog,
                                FileIndexMap &file_idx,
                                std::string &out_err) {
        if (!is_safe_rel_path(mf.path)) {
            out_err = "Небезопасный путь файла в манифесте: " + mf.path;
            return false;
        }
        if (is_placeholder_url(mf.url)) {
            out_err = "URL файла не задан: " + mf.path;
            return false;
        }

        fs::path target = idir / utf8_w(mf.path);
        std::string safe_cache_name = mf.path;
        for (char &c : safe_cache_name) {
            if (c == '/' || c == '\\' || c == ':') c = '_';
        }
        fs::path part = idir / L"cache" / utf8_w(safe_cache_name + ".part");
        std::wstring short_name = utf8_w(fs::path(mf.path).filename().string());

        set_progress(PipelineStage::Download, base_prog,
                     L"Скачивание " + short_name + L"...",
                     L"Можно свернуть окно или скрыть в трей");

        std::vector<std::string> urls = build_mirror_candidates(mf.url, !mf.asset_name.empty() ? mf.asset_name : fs::path(mf.path).filename().string());
        int retries = cli_.no_auto_retry ? 0 : 2;
        pw_net::HttpResult hr;
        uint64_t prev_part_sz = file_size_safe(part);

        for (const auto &u : urls) {
            hr = pw_net::http_download_file(
                u, part, mf.size, cli_.dev_allow_http,
                cancel_flag_, pause_flag_,
                [&](const pw_net::DownloadProgress &dp) {
                    double frac = (dp.total > 0) ? (static_cast<double>(dp.downloaded) / static_cast<double>(dp.total)) : 0.5;
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    prog_.stage = PipelineStage::Download;
                    prog_.progress = base_prog + span_prog * 0.85 * std::clamp(frac, 0.0, 1.0);
                    prog_.downloaded_bytes = dp.downloaded;
                    prog_.total_bytes = dp.total;
                    prog_.speed_bps = dp.speed_bps;
                    prog_.resumed_from_range = prog_.resumed_from_range || dp.resumed_from_range;
                    prog_.eta_sec = (dp.speed_bps > 100.0 && dp.total > dp.downloaded)
                                    ? (static_cast<double>(dp.total - dp.downloaded) / dp.speed_bps) : 0.0;
                    update_ui_async();
                },
                20000, retries);
            if (hr.ok || hr.paused || hr.cancelled) break;
        }
        if (hr.paused) { out_err = "PAUSED"; return false; }
        if (hr.cancelled) { out_err = "Отменено"; return false; }
        if (!hr.ok) { out_err = hr.error; return false; }

        uint64_t final_sz = file_size_safe(part);
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            uint64_t delta = (hr.resumed_from_range && final_sz >= prev_part_sz) ? (final_sz - prev_part_sz) : final_sz;
            prog_.session_downloaded_bytes += delta;
            if (hr.resumed_from_range) {
                prog_.resumed_from_range = true;
                log_line("HTTP Range resume verified for " + mf.path + " (prev=" + std::to_string(prev_part_sz) +
                         " final=" + std::to_string(final_sz) + ")");
            }
        }

        // Strict SHA-256 verification BEFORE replacing existing file!
        set_progress(PipelineStage::Verify, base_prog + span_prog * 0.90,
                     L"Проверка SHA-256: " + short_name, L"");
        std::string actual_sha, herr;
        if (!pw_net::sha256_file_w(part, actual_sha, herr, &cancel_flag_)) {
            out_err = herr;
            return false;
        }
        if (!mf.sha256.empty() && actual_sha != mf.sha256) {
            std::error_code ec;
            fs::remove(part, ec);
            out_err = "Несовпадение SHA-256 файла " + mf.path + "! Прежняя рабочая версия сохранена.";
            return false;
        }

        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);
        if (!MoveFileExW(part.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            out_err = "Не удалось заменить файл " + mf.path + " (возможно, игра сейчас запущена)";
            return false;
        }

        CachedFileEntry ce;
        ce.size = file_size_safe(target);
        ce.mtime = file_mtime_epoch(target);
        ce.sha256 = actual_sha;
        file_idx[mf.path] = ce;
        return true;
    }

    bool is_launcher_update_available(const ManifestData &m) const {
        if (m.launcher_version.empty() || is_placeholder_url(m.launcher_url)) return false;
        int cmp = semver_compare(m.launcher_version, kLauncherVersion);
        if (cmp > 0) return true;
        // Same base version but commit_sha/build_number changed AND launcher SHA-256 differs from running exe
        if (cmp == 0 && !m.launcher_sha256.empty()) {
            bool build_changed = (!m.commit_sha.empty() && !settings_.last_installed_commit_sha.empty() &&
                                  m.commit_sha != settings_.last_installed_commit_sha) ||
                                 (m.build_number > 0 && settings_.last_installed_build_number > 0 &&
                                  m.build_number > settings_.last_installed_build_number);
            if (build_changed) {
                std::string cur_sha, herr;
                if (pw_net::sha256_file_w(exe_path_, cur_sha, herr) && cur_sha != m.launcher_sha256) {
                    return true;
                }
            }
        }
        return false;
    }

    bool try_launcher_self_update(const ManifestData &m, std::string &out_err) {
        if (!is_launcher_update_available(m)) return false;

        log_line("Self-update available: v" + std::string(kLauncherVersion) + " -> v" + m.launcher_version);
        set_progress(PipelineStage::SelfUpdate, 0.15,
                     L"Самообновление лаунчера до v" + utf8_w(m.launcher_version) + L"...",
                     L"Загрузка нового исполняемого файла");

        fs::path new_exe = exe_path_;
        new_exe += L".new";
        std::error_code ec;
        fs::remove(new_exe, ec);

        int retries = cli_.no_auto_retry ? 0 : 2;
        pw_net::HttpResult hr = pw_net::http_download_file(
            m.launcher_url, new_exe, m.launcher_size, cli_.dev_allow_http,
            cancel_flag_, pause_flag_,
            [&](const pw_net::DownloadProgress &dp) {
                double frac = (dp.total > 0) ? (static_cast<double>(dp.downloaded) / static_cast<double>(dp.total)) : 0.5;
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.stage = PipelineStage::SelfUpdate;
                prog_.progress = 0.15 + 0.65 * std::clamp(frac, 0.0, 1.0);
                prog_.downloaded_bytes = dp.downloaded;
                prog_.total_bytes = dp.total;
                prog_.speed_bps = dp.speed_bps;
                update_ui_async();
            },
            20000, retries);

        if (hr.paused) { out_err = "PAUSED"; return false; }
        if (hr.cancelled) { fs::remove(new_exe, ec); out_err = "Отменено"; return false; }
        if (!hr.ok) { fs::remove(new_exe, ec); out_err = hr.error; return false; }

        set_progress(PipelineStage::Verify, 0.85, L"Проверка подлинности и SHA-256 нового лаунчера...", L"");
        if (!m.launcher_sha256.empty()) {
            std::string actual_sha, herr;
            if (!pw_net::sha256_file_w(new_exe, actual_sha, herr, &cancel_flag_)) {
                fs::remove(new_exe, ec);
                out_err = herr;
                return false;
            }
            if (actual_sha != m.launcher_sha256) {
                fs::remove(new_exe, ec);
                out_err = "SHA-256 обновления лаунчера не совпадает! Обновление отменено.";
                return false;
            }
        }

        // Compose relaunch arguments preserving active flags & settings
        std::wstring relaunch = L"--after-self-update";
        if (settings_.auto_launch_after_update || cli_.launch_game_flag) {
            relaunch += L" --launch-game";
        }
        if (!cli_.install_dir_override.empty()) {
            relaunch += L" --install-dir \"" + cli_.install_dir_override + L"\"";
        }
        if (!cli_.manifest_url_override.empty()) {
            relaunch += L" --manifest-url \"" + utf8_w(cli_.manifest_url_override) + L"\"";
        }
        if (!cli_.config_override.empty()) {
            relaunch += L" --config \"" + cli_.config_override + L"\"";
        }
        if (cli_.dev_allow_http) relaunch += L" --dev-allow-http";
        if (cli_.no_launch) relaunch += L" --no-launch";
        if (cli_.auto_sync_exit) relaunch += L" --auto-sync-exit";
        if (cli_.start_minimized_tray || hidden_to_tray_) relaunch += L" --tray";
        if (!cli_.test_result_path.empty()) {
            relaunch += L" --test-result \"" + cli_.test_result_path + L"\"";
        }

        set_progress(PipelineStage::SelfUpdate, 0.95, L"Перезапуск обновлённого лаунчера...", L"");
        if (!perform_self_update_swap_and_restart(exe_path_, new_exe, relaunch, out_err)) {
            fs::remove(new_exe, ec);
            return false;
        }

        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.self_update_done = true;
            prog_.job_succeeded = true;
            prog_.job_active = false;
            prog_.stage = PipelineStage::Done;
        }
        return true;
    }

    // Build Godot 4 launch command line using verified supported CLI flags
    std::wstring build_godot_launch_cmdline(const fs::path &idir,
                                            const std::wstring &godot_exe,
                                            const ManifestData &m,
                                            bool safe_mode) const {
        bool use_pck = false;
        fs::path pck_path;
        if (!m.game_pck_relpath.empty() && file_exists_regular(idir / utf8_w(m.game_pck_relpath))) {
            use_pck = true;
            pck_path = idir / utf8_w(m.game_pck_relpath);
        } else if (file_exists_regular(idir / L"game.pck")) {
            use_pck = true;
            pck_path = idir / L"game.pck";
        }

        std::wstring args = L"\"" + godot_exe + L"\"";
        if (use_pck) {
            args += L" --main-pack \"" + pck_path.wstring() + L"\"";
        } else {
            args += L" --path \"" + idir.wstring() + L"\"";
        }

        if (safe_mode) {
            args += L" --rendering-driver opengl3 --rendering-method gl_compatibility --windowed --resolution 1280x720 --disable-vsync";
            return args;
        }

        // Verified Godot 4 rendering flags
        if (settings_.renderer == "vulkan") {
            args += L" --rendering-driver vulkan --rendering-method forward_plus";
        } else if (settings_.renderer == "opengl3") {
            args += L" --rendering-driver opengl3 --rendering-method gl_compatibility";
        }
        // "auto": omit driver override so project.godot decides cleanly

        // Verified Godot 4 window mode flags
        if (settings_.window_mode == "fullscreen") {
            args += L" --fullscreen";
        } else if (settings_.window_mode == "borderless") {
            args += L" --maximized";
        } else {
            args += L" --windowed";
        }

        if (settings_.resolution != "auto" && settings_.resolution.find('x') != std::string::npos) {
            args += L" --resolution " + utf8_w(settings_.resolution);
        }

        if (settings_.vsync == "off") {
            args += L" --disable-vsync";
        }

        return args;
    }

    // -----------------------------------------------------------------------
    // Main Background Worker Pipeline
    // -----------------------------------------------------------------------
    void run_worker_job(JobKind kind) {
        fs::path idir(settings_.install_dir);
        std::error_code ec;
        fs::create_directories(idir / L"user_data", ec);
        config_ = load_launcher_config(exe_dir_, idir, fs::path(cli_.config_override));

        // -------------------------------------------------------------------
        // JOB A: STARTUP FAST CHECK / EXPLICIT CHECK FOR UPDATES
        // -------------------------------------------------------------------
        if (kind == JobKind::StartupFastCheck || kind == JobKind::CheckUpdatesManual) {
            const bool manual = (kind == JobKind::CheckUpdatesManual);
            if (!manual && !settings_.auto_check_updates && !cli_.force_offline) {
                // Skip network check when auto-check disabled
                bool local_ok = is_game_present_locally(idir) &&
                                (!find_local_runtime_godot(idir, config_.engine_exe_relpath).empty() ||
                                 !find_system_godot_fallback().empty());
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.stage = PipelineStage::Done;
                prog_.progress = 1.0;
                prog_.job_active = false;
                prog_.job_succeeded = true;
                prog_.cta = local_ok ? CtaMode::Play : CtaMode::Install;
                prog_.status_text = local_ok ? L"Готово к запуску" : L"Требуется установка игры";
                prog_.detail_text = L"Автопроверка обновлений отключена в настройках";
                prog_.disk_bytes = calculate_install_disk_bytes(idir);
                update_ui_async();
                return;
            }

            set_progress(PipelineStage::Analyze, 0.25,
                         manual ? L"Проверка обновлений на сервере..." : L"Быстрая проверка версии...",
                         L"Канал: " + utf8_w(settings_.channel == "dev" ? "Dev" : "Stable"));

            ManifestData m;
            bool offline = false;
            bool not_mod = false;
            DWORD http_st = 0;
            std::string ferr;
            bool got_m = fetch_manifest_for_channel(idir, manual, m, offline, not_mod, http_st, ferr);

            if (got_m) {
                manifest_ = m;
                has_manifest_ = true;
            }

            settings_.last_check_time = current_time_hm();
            save_settings(settings_path_, settings_);

            const bool local_game = is_game_present_locally(idir);
            const bool eng_ok = has_manifest_
                                ? (is_engine_version_installed(idir, manifest_) || !find_system_godot_fallback().empty())
                                : (!find_local_runtime_godot(idir, config_.engine_exe_relpath).empty() || !find_system_godot_fallback().empty());

            // Non-network hard error on manual check -> show exact Russian reason clearly (0% bar, no fake progress!)
            if (!got_m && !offline) {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.last_http_status = http_st;
                prog_.last_error = ferr;
                prog_.last_check_text = utf8_w(settings_.last_check_time);
                prog_.job_active = false;
                prog_.job_succeeded = false;
                prog_.stage = PipelineStage::Error;
                prog_.progress = 0.0;
                prog_.cta = local_game ? CtaMode::Play : CtaMode::Retry;
                prog_.status_text = L"Не удалось проверить обновления";
                prog_.detail_text = utf8_w(ferr);
                update_ui_async();
                return;
            }

            // Fast delta analysis: checks semver, commit_sha, build_number, AND per-file SHA-256!
            FileIndexMap fidx = load_file_index(idir);
            bool need_launcher_upd = false;
            bool need_eng = false;
            bool commit_or_build_advanced = false;
            int missing_or_changed = 0;
            uint64_t delta_bytes = 0;

            if (has_manifest_ && !offline) {
                if (!manifest_.commit_sha.empty() && !settings_.last_installed_commit_sha.empty() &&
                    manifest_.commit_sha != settings_.last_installed_commit_sha) {
                    commit_or_build_advanced = true;
                }
                if (manifest_.build_number > 0 && settings_.last_installed_build_number > 0 &&
                    manifest_.build_number > settings_.last_installed_build_number) {
                    commit_or_build_advanced = true;
                }
                if (is_launcher_update_available(manifest_)) {
                    need_launcher_upd = true;
                    delta_bytes += manifest_.launcher_size;
                }
                if (!is_engine_version_installed(idir, manifest_) && !is_placeholder_url(manifest_.engine_url)) {
                    need_eng = true;
                    delta_bytes += manifest_.engine_size;
                }
                for (const auto &mf : manifest_.all_files) {
                    bool ok_file = false;
                    if (commit_or_build_advanced) {
                        // Force direct SHA-256 check when commit_sha/build_number changed
                        fs::path fp = idir / utf8_w(mf.path);
                        if (file_exists_regular(fp) && !mf.sha256.empty()) {
                            std::string h, herr;
                            ok_file = (pw_net::sha256_file_w(fp, h, herr) && h == mf.sha256);
                        }
                    } else {
                        ok_file = fast_file_matches(idir, mf, fidx);
                    }
                    if (!ok_file) {
                        missing_or_changed++;
                        delta_bytes += mf.size;
                    }
                }
            }

            bool has_upd = (!offline && (need_launcher_upd || need_eng || missing_or_changed > 0 || commit_or_build_advanced));
            bool need_inst = (!local_game || !eng_ok);

            std::wstring status_w, detail_w, banner_w;
            CtaMode cta = CtaMode::Play;
            if (offline) {
                if (local_game && eng_ok) {
                    cta = CtaMode::Play;
                    status_w = L"Офлайн-режим — готово к запуску";
                    detail_w = L"Нет подключения к серверу обновлений. Доступна локальная установка.";
                } else {
                    cta = CtaMode::Retry;
                    status_w = L"Офлайн-режим — игра не установлена";
                    detail_w = utf8_w(ferr.empty() ? "Подключитесь к сети для первой установки" : ferr);
                }
            } else if (has_upd) {
                cta = need_inst ? CtaMode::Install : CtaMode::Update;
                std::wstring from_v = !settings_.last_installed_version.empty()
                                      ? (L"v" + utf8_w(settings_.last_installed_version))
                                      : L"текущая";
                std::wstring to_v = L"v" + utf8_w(manifest_.version);
                std::wstring sz_txt = delta_bytes > 0 ? (L" (" + format_bytes_w(delta_bytes) + L")") : L"";
                if (need_inst) {
                    status_w = L"Требуется установка " + to_v + sz_txt;
                    detail_w = need_eng ? L"Будет автоматически загружен движок Godot и файлы игры"
                                        : L"Будут загружены недостающие файлы игры";
                    banner_w = L"УСТАНОВКА " + to_v + sz_txt;
                } else if (need_launcher_upd && missing_or_changed == 0 && !need_eng) {
                    status_w = L"Доступно обновление лаунчера до v" + utf8_w(manifest_.launcher_version) + sz_txt;
                    detail_w = L"Лаунчер обновится и перезапустится автоматически";
                    banner_w = L"ЛАУНЧЕР v" + utf8_w(manifest_.launcher_version);
                } else {
                    status_w = L"Доступно обновление " + from_v + L" -> " + to_v + sz_txt;
                    detail_w = L"Изменилось компонентов: " + std::to_wstring(missing_or_changed + (need_eng ? 1 : 0) + (need_launcher_upd ? 1 : 0));
                    banner_w = L"ОБНОВЛЕНИЕ " + from_v + L" -> " + to_v + sz_txt;
                }
            } else {
                cta = CtaMode::Play;
                std::wstring cur_v = has_manifest_ ? (L"v" + utf8_w(manifest_.version)) : L"v0.5.0";
                status_w = L"Установлена последняя версия " + cur_v;
                detail_w = L"Проверка выполнена в " + utf8_w(settings_.last_check_time) +
                           (not_mod ? L" (без изменений)" : L"");
            }

            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.offline_mode = offline;
                prog_.not_modified_304 = not_mod;
                prog_.last_http_status = http_st;
                prog_.has_pending_update = has_upd;
                prog_.need_install = need_inst;
                prog_.pending_download_bytes = delta_bytes;
                prog_.engine_installed = eng_ok;
                prog_.stage = PipelineStage::Done;
                prog_.progress = 1.0;
                prog_.job_active = false;
                prog_.job_succeeded = true;
                prog_.cta = cta;
                prog_.status_text = status_w;
                prog_.detail_text = detail_w;
                prog_.update_banner_text = banner_w;
                prog_.last_check_text = utf8_w(settings_.last_check_time);
                prog_.disk_bytes = calculate_install_disk_bytes(idir);
                if (has_manifest_) {
                    prog_.version_badge = L"v" + utf8_w(manifest_.version);
                    if (!manifest_.news.empty()) prog_.news = manifest_.news;
                    prog_.engine_ver_text = utf8_w(manifest_.engine_version);
                    if (!manifest_.core_build_hash.empty()) prog_.core_hash_text = utf8_w(manifest_.core_build_hash);
                }
                if (local_game && settings_.last_installed_version.empty() && has_manifest_ && !has_upd) {
                    settings_.last_installed_version = manifest_.version;
                }
                prog_.installed_ver_text = !settings_.last_installed_version.empty()
                                           ? (L"v" + utf8_w(settings_.last_installed_version))
                                           : (local_game ? prog_.version_badge : L"Не установлена");
            }
            update_ui_async();
            return;
        }

        // -------------------------------------------------------------------
        // JOB B: INSTALL / UPDATE / FULL SHA-256 VERIFY & REPAIR / POST-SELF-UPDATE
        // -------------------------------------------------------------------
        if (kind == JobKind::SyncAndUpdate || kind == JobKind::VerifyAndRepair || kind == JobKind::PostSelfUpdateResume) {
            const bool full_hash_mode = (kind == JobKind::VerifyAndRepair);
            set_progress(PipelineStage::Analyze, 0.05,
                         full_hash_mode ? L"Полная проверка файлов по SHA-256..." : L"Подготовка к обновлению...",
                         L"Получение актуального манифеста");

            ManifestData m;
            bool offline = false;
            bool not_mod = false;
            DWORD http_st = 0;
            std::string ferr;
            if (!fetch_manifest_for_channel(idir, true, m, offline, not_mod, http_st, ferr)) {
                set_job_error(utf8_w(ferr.empty() ? "Не удалось получить манифест обновлений" : ferr), kind);
                return;
            }
            manifest_ = m;
            has_manifest_ = true;
            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.version_badge = L"v" + utf8_w(m.version);
                prog_.engine_ver_text = utf8_w(m.engine_version);
                if (!m.core_build_hash.empty()) prog_.core_hash_text = utf8_w(m.core_build_hash);
                if (!m.news.empty()) prog_.news = m.news;
                prog_.engine_installed = is_engine_version_installed(idir, m) || !find_system_godot_fallback().empty();
            }
            update_ui_async();

            if (offline && !full_hash_mode) {
                set_job_error(L"Нет подключения к сети. Обновление невозможно в офлайн-режиме.", kind);
                return;
            }

            // 1. Launcher self-update first (if online & newer version or changed build SHA exists in manifest)
            if (!full_hash_mode && !offline && is_launcher_update_available(m)) {
                std::string serr;
                if (try_launcher_self_update(m, serr)) {
                    // Self-update spawned new process -> exit cleanly on WM_APP_JOB_DONE!
                    return;
                }
                if (serr == "PAUSED") { set_job_paused(kind); return; }
                if (cancel_flag_.load()) { set_job_cancelled(); return; }
                if (!serr.empty()) {
                    set_job_error(utf8_w(serr), kind);
                    return;
                }
            }

            // 2. Scan all files (full SHA-256 for VerifyAndRepair; smart delta check for SyncAndUpdate)
            FileIndexMap fidx = load_file_index(idir);
            std::vector<ManifestFile> to_download;
            int checked = 0;
            int repaired = 0;
            int errors = 0;

            bool need_eng = !is_engine_version_installed(idir, m);
            checked++; // count engine check

            const size_t n_files = m.all_files.size();
            for (size_t i = 0; i < n_files; ++i) {
                if (cancel_flag_.load()) { set_job_cancelled(); return; }
                const auto &mf = m.all_files[i];
                checked++;

                double frac = 0.08 + 0.27 * (static_cast<double>(i + 1) / std::max<double>(1.0, static_cast<double>(n_files)));
                if (full_hash_mode) {
                    set_progress(PipelineStage::Verify, frac,
                                 L"Проверка SHA-256 (" + std::to_wstring(i + 1) + L" / " + std::to_wstring(n_files) + L")",
                                 utf8_w(mf.path));
                }

                fs::path target = idir / utf8_w(mf.path);
                bool valid = false;
                if (file_exists_regular(target)) {
                    if (full_hash_mode) {
                        if (!mf.sha256.empty()) {
                            std::string h, herr;
                            if (pw_net::sha256_file_w(target, h, herr, &cancel_flag_) && h == mf.sha256) {
                                valid = true;
                                fidx[mf.path] = CachedFileEntry{file_size_safe(target), file_mtime_epoch(target), h};
                            }
                        } else if (mf.size == 0 || file_size_safe(target) == mf.size) {
                            valid = true;
                        }
                    } else {
                        valid = fast_file_matches(idir, mf, fidx);
                    }
                }
                if (!valid) {
                    to_download.push_back(mf);
                }
            }

            // 3. Download Godot runtime if missing or version mismatch
            if (need_eng && !is_placeholder_url(m.engine_url)) {
                if (offline) {
                    errors++;
                } else {
                    std::string eerr;
                    if (!download_and_install_engine(idir, m, eerr)) {
                        if (eerr == "PAUSED") { set_job_paused(kind); return; }
                        if (cancel_flag_.load()) { set_job_cancelled(); return; }
                        set_job_error(utf8_w(eerr), kind);
                        return;
                    }
                    repaired++;
                }
            }

            // 4. Download ONLY missing or changed files (delta!)
            const size_t dl_n = to_download.size();
            for (size_t i = 0; i < dl_n; ++i) {
                if (cancel_flag_.load()) { set_job_cancelled(); return; }
                if (offline) {
                    errors++;
                    continue;
                }
                double base_f = 0.35 + 0.62 * (static_cast<double>(i) / std::max<double>(1.0, static_cast<double>(dl_n)));
                double span_f = 0.62 / std::max<double>(1.0, static_cast<double>(dl_n));
                std::string derr;
                if (!download_verified_file(idir, to_download[i], base_f, span_f, fidx, derr)) {
                    if (derr == "PAUSED") { set_job_paused(kind); return; }
                    if (cancel_flag_.load()) { set_job_cancelled(); return; }
                    set_job_error(utf8_w(derr), kind);
                    return;
                }
                repaired++;
            }

            save_file_index(idir, fidx);

            if (errors == 0) {
                settings_.last_installed_version = m.version;
                if (!m.commit_sha.empty()) settings_.last_installed_commit_sha = m.commit_sha;
                if (m.build_number > 0) settings_.last_installed_build_number = m.build_number;
                std::string ts = current_timestamp_iso();
                settings_.last_update_date = ts.substr(0, 10);
                settings_.last_check_time = current_time_hm();
                save_settings(settings_path_, settings_);
            }

            std::wstring rep = L"Проверено " + std::to_wstring(checked) +
                               L" / Восстановлено " + std::to_wstring(repaired) +
                               L" / Ошибок " + std::to_wstring(errors);

            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.files_checked = checked;
                prog_.files_repaired = repaired;
                prog_.files_errors = errors;
                prog_.verify_report = rep;
                prog_.has_pending_update = (errors > 0);
                prog_.need_install = false;
                prog_.engine_installed = is_engine_version_installed(idir, m) || !find_system_godot_fallback().empty();
                prog_.stage = (errors == 0) ? PipelineStage::Done : PipelineStage::Error;
                prog_.progress = 1.0;
                prog_.job_active = false;
                prog_.job_succeeded = (errors == 0);
                prog_.cta = (errors == 0) ? CtaMode::Play : CtaMode::Retry;
                prog_.status_text = (errors == 0) ? (L"Установлена последняя версия v" + utf8_w(m.version))
                                                  : L"Проверка завершена с ошибками";
                prog_.detail_text = full_hash_mode ? rep
                                                   : (repaired > 0 ? (L"Обновление установлено (" + rep + L")")
                                                                   : L"Все файлы уже актуальны");
                prog_.update_banner_text.clear();
                prog_.version_badge = L"v" + utf8_w(m.version);
                prog_.installed_ver_text = L"v" + utf8_w(m.version);
                prog_.engine_ver_text = utf8_w(m.engine_version);
                if (!m.core_build_hash.empty()) prog_.core_hash_text = utf8_w(m.core_build_hash);
                prog_.last_update_text = utf8_w(settings_.last_update_date);
                prog_.last_check_text = utf8_w(settings_.last_check_time);
                prog_.disk_bytes = calculate_install_disk_bytes(idir);
                if (!m.news.empty()) prog_.news = m.news;
            }
            load_logo_and_bg_art();
            log_line("Job finished: " + wide_u8(rep));
            update_ui_async();

            // Notify user quietly if finished while minimized or hidden in tray
            if (errors == 0 && (hidden_to_tray_ || (hwnd_ && IsIconic(hwnd_)))) {
                show_tray_balloon(L"PIXEL-WAR", L"Готово к запуску");
            }
            return;
        }

        // -------------------------------------------------------------------
        // JOB C: PREPARE & LAUNCH GAME (Normal or Safe Launch)
        // -------------------------------------------------------------------
        if (kind == JobKind::PrepareAndLaunch || kind == JobKind::SafeLaunch) {
            const bool safe_mode = (kind == JobKind::SafeLaunch);
            set_progress(PipelineStage::Analyze, 0.20,
                         safe_mode ? L"Безопасный запуск (OpenGL 3 / 1280x720)..." : L"Запуск Pixel-War...",
                         L"Проверка рантайма Godot");

            std::wstring godot_exe = find_local_runtime_godot(idir, has_manifest_ ? manifest_.engine_exe_relpath : config_.engine_exe_relpath);
            if (godot_exe.empty()) godot_exe = find_system_godot_fallback();

            if (godot_exe.empty() && has_manifest_ && !cli_.force_offline && !is_placeholder_url(manifest_.engine_url)) {
                std::string eerr;
                if (!download_and_install_engine(idir, manifest_, eerr)) {
                    if (eerr == "PAUSED") { set_job_paused(kind); return; }
                    set_job_error(utf8_w(eerr), kind);
                    return;
                }
                godot_exe = find_local_runtime_godot(idir, manifest_.engine_exe_relpath);
            }

            if (godot_exe.empty()) {
                set_job_error(L"Движок Godot не найден. Подключитесь к сети и нажмите «Установить».", kind);
                return;
            }

            std::wstring cmdline = build_godot_launch_cmdline(idir, godot_exe, manifest_, safe_mode);
            log_line("Launch cmd: " + wide_u8(cmdline));

            {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.launched_cmd = wide_u8(cmdline);
            }

            if (cli_.no_launch) {
                std::lock_guard<std::mutex> lk(prog_mtx_);
                prog_.stage = PipelineStage::Done;
                prog_.progress = 1.0;
                prog_.job_active = false;
                prog_.job_succeeded = true;
                prog_.cta = CtaMode::Play;
                prog_.status_text = L"Готово к запуску";
                prog_.detail_text = L"Запуск проверен (--no-launch)";
                update_ui_async();
                return;
            }

            std::vector<wchar_t> margs(cmdline.begin(), cmdline.end());
            margs.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(godot_exe.c_str(), margs.data(), nullptr, nullptr, FALSE,
                                0, nullptr, idir.c_str(), &si, &pi)) {
                set_job_error(L"Не удалось запустить процесс Godot (код " + std::to_wstring(GetLastError()) + L")", kind);
                return;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);

            std::lock_guard<std::mutex> lk(prog_mtx_);
            prog_.stage = PipelineStage::Done;
            prog_.progress = 1.0;
            prog_.job_active = false;
            prog_.job_succeeded = true;
            prog_.cta = CtaMode::Play;
            prog_.status_text = L"Игра запущена";
            prog_.detail_text = L"";
            update_ui_async();
        }
    }

    // -----------------------------------------------------------------------
    // Button Geometry Layout (All DPI-scaled via SR())
    // -----------------------------------------------------------------------
    void rebuild_buttons() {
        buttons_.clear();
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }

        // Top bar interactive controls
        buttons_.push_back({BTN_CHANNEL_BADGE, SR(286, 16, 356, 40),
                            settings_.channel == "dev" ? L"DEV" : L"STABLE", L"", !snap.job_active, true, false, false});
        buttons_.push_back({BTN_CHECK_UPDATES, SR(672, 13, 896, 43),
                            L"Проверить обновления", L"", !snap.job_active, true, false, false});
        buttons_.push_back({BTN_SETTINGS, SR(904, 13, 940, 43), L"", L"", true, true, settings_open_, false});
        buttons_.push_back({BTN_TRAY,     SR(946, 13, 982, 43), L"", L"", true, true, false, false});
        buttons_.push_back({BTN_MINIMIZE, SR(988, 13, 1024, 43), L"", L"", true, true, false, false});
        buttons_.push_back({BTN_CLOSE,    SR(1030, 13, 1066, 43), L"", L"", true, true, false, false});

        if (toast_visible_) {
            buttons_.push_back({BTN_TOAST_CLOSE, SR(1036, 59, 1062, 81), L"×", L"", true, true, false, false});
        }

        // News scroll arrows
        const int top_y = toast_visible_ ? 92 : 66;
        const int news_top = top_y + 184;
        buttons_.push_back({BTN_NEWS_UP,   SR(632, news_top + 4, 658, news_top + 28), L"▲", L"", news_scroll_ > 0, true, false, false});
        buttons_.push_back({BTN_NEWS_DOWN, SR(662, news_top + 4, 688, news_top + 28), L"▼", L"", news_scroll_ + 2 < static_cast<int>(snap.news.size()), true, false, false});

        // Right Status Card quick utilities
        buttons_.push_back({BTN_CARD_VERIFY, SR(716, 470, 882, 506), L"Проверить файлы", L"", !snap.job_active, true, false, false});
        buttons_.push_back({BTN_CARD_LOGS,   SR(890, 470, 1052, 506), L"Собрать логи (.zip)", L"", true, true, false, false});

        // Bottom dock buttons
        bool show_dl_ctrls = snap.job_active || snap.stage == PipelineStage::Paused;
        buttons_.push_back({BTN_PAUSE,  SR(596, 622, 696, 648),
                            (snap.stage == PipelineStage::Paused || pause_flag_.load()) ? L"Продолжить" : L"Пауза",
                            L"", show_dl_ctrls, show_dl_ctrls, false, false});
        buttons_.push_back({BTN_CANCEL, SR(704, 622, 796, 648), L"Отмена", L"", show_dl_ctrls, show_dl_ctrls, false, false});

        std::wstring cta_lbl = L"ИГРАТЬ";
        std::wstring cta_sub = snap.offline_mode ? L"ОФЛАЙН-РЕЖИМ" : (snap.version_badge + (settings_.channel == "dev" ? L"  •  DEV" : L"  •  STABLE"));
        bool cta_en = true;
        if (snap.job_active) {
            if (current_job_ == JobKind::PrepareAndLaunch || current_job_ == JobKind::SafeLaunch) cta_lbl = L"ЗАПУСК...";
            else if (current_job_ == JobKind::VerifyAndRepair) cta_lbl = L"ПРОВЕРКА...";
            else cta_lbl = L"ОБНОВЛЕНИЕ...";
            cta_en = false;
        } else if (snap.stage == PipelineStage::Paused) {
            cta_lbl = L"ПРОДОЛЖИТЬ";
            cta_sub = L"ДОКАЧКА С ПАУЗЫ";
        } else {
            switch (snap.cta) {
                case CtaMode::Play:    cta_lbl = L"ИГРАТЬ"; break;
                case CtaMode::Update:  cta_lbl = L"ОБНОВИТЬ"; break;
                case CtaMode::Install: cta_lbl = L"УСТАНОВИТЬ"; break;
                case CtaMode::Retry:   cta_lbl = L"ПОВТОРИТЬ"; break;
                case CtaMode::Busy:    cta_lbl = L"ЗАГРУЗКА..."; cta_en = false; break;
            }
        }
        buttons_.push_back({BTN_CTA, SR(812, 546, 1064, 644), cta_lbl, cta_sub, cta_en, true, false, false});

        // Settings Modal Controls (logical rect: x 84..996, y 66..594)
        if (settings_open_) {
            buttons_.push_back({BTN_SET_CLOSE, SR(954, 74, 986, 102), L"×", L"", true, true, false, false});

            // Left Column: x 108..518
            buttons_.push_back({BTN_SET_CH_STABLE, SR(108, 152, 308, 184), L"Stable", L"", !snap.job_active, true, settings_.channel == "stable", false});
            buttons_.push_back({BTN_SET_CH_DEV,    SR(314, 152, 518, 184), L"Dev (Pre-release)", L"", !snap.job_active, true, settings_.channel == "dev", false});

            buttons_.push_back({BTN_SET_BROWSE_DIR, SR(422, 214, 518, 246), L"Обзор...", L"", !snap.job_active, true, false, false});

            buttons_.push_back({BTN_SET_REN_AUTO,   SR(108, 276, 240, 308), L"Авто", L"", true, true, settings_.renderer == "auto", false});
            buttons_.push_back({BTN_SET_REN_VULKAN, SR(246, 276, 378, 308), L"Vulkan", L"", true, true, settings_.renderer == "vulkan", false});
            buttons_.push_back({BTN_SET_REN_OPENGL, SR(384, 276, 518, 308), L"OpenGL 3", L"", true, true, settings_.renderer == "opengl3", false});

            buttons_.push_back({BTN_SET_WIN_FULL,       SR(108, 338, 240, 370), L"Полный экран", L"", true, true, settings_.window_mode == "fullscreen", false});
            buttons_.push_back({BTN_SET_WIN_BORDERLESS, SR(246, 338, 378, 370), L"Без рамок", L"", true, true, settings_.window_mode == "borderless", false});
            buttons_.push_back({BTN_SET_WIN_WINDOWED,   SR(384, 338, 518, 370), L"Оконный", L"", true, true, settings_.window_mode == "windowed", false});

            buttons_.push_back({BTN_SET_VSYNC_OFF,   SR(108, 400, 240, 432), L"Выкл", L"", true, true, settings_.vsync == "off", false});
            buttons_.push_back({BTN_SET_VSYNC_ON,    SR(246, 400, 378, 432), L"Вкл", L"", true, true, settings_.vsync == "on", false});
            buttons_.push_back({BTN_SET_VSYNC_ADAPT, SR(384, 400, 518, 432), L"Адаптивный", L"", true, true, settings_.vsync == "adaptive", false});

            std::wstring res_lbl = (settings_.resolution == "auto") ? L"Разрешение: Авто" : (L"Разрешение: " + utf8_w(settings_.resolution));
            buttons_.push_back({BTN_SET_RES_CYCLE, SR(108, 462, 518, 494), res_lbl, L"", true, true, false, false});

            // Right Column: x 548..972 (5 behavior toggles cleanly spaced above maintenance grid)
            buttons_.push_back({BTN_SET_CHK_AUTOCHECK,   SR(548, 152, 972, 178), L"Автопроверка обновлений при старте", L"", true, true, false, settings_.auto_check_updates});
            buttons_.push_back({BTN_SET_CHK_AUTOLAUNCH,  SR(548, 184, 972, 210), L"Автозапуск игры после обновления", L"", true, true, false, settings_.auto_launch_after_update});
            buttons_.push_back({BTN_SET_CHK_MINTRAY,     SR(548, 216, 972, 242), L"Сворачивать в трей при запуске игры", L"", true, true, false, settings_.minimize_to_tray_on_launch});
            buttons_.push_back({BTN_SET_CHK_CLOSELAUNCH, SR(548, 248, 972, 274), L"Закрывать лаунчер после запуска игры", L"", true, true, false, settings_.close_on_launch});
            buttons_.push_back({BTN_SET_CHK_AUTOSTART,   SR(548, 280, 972, 306), L"Запускать при старте Windows (в трее)", L"", true, true, false, start_with_windows_});

            // Maintenance 2x3 Grid (y: 348..466)
            buttons_.push_back({BTN_SET_VERIFY,       SR(548, 348, 754, 382), L"Проверить файлы", L"", !snap.job_active, true, false, false});
            buttons_.push_back({BTN_SET_SAFE_LAUNCH,  SR(766, 348, 972, 382), L"Безопасный запуск", L"", !snap.job_active, true, false, false});
            buttons_.push_back({BTN_SET_OPEN_GAME,    SR(548, 390, 754, 424), L"Открыть папку игры", L"", true, true, false, false});
            buttons_.push_back({BTN_SET_OPEN_SAVES,   SR(766, 390, 972, 424), L"Папка сохранений", L"", true, true, false, false});
            buttons_.push_back({BTN_SET_CLEAR_CACHE,  SR(548, 432, 754, 466), L"Очистить кэш загрузок", L"", !snap.job_active, true, false, false});
            buttons_.push_back({BTN_SET_COLLECT_LOGS, SR(766, 432, 972, 466), L"Собрать логи (.zip)", L"", true, true, false, false});
        }

        // Non-blocking Close Confirmation Modal during active download
        if (close_confirm_open_) {
            buttons_.push_back({BTN_CONFIRM_TRAY, SR(314, 358, 466, 394), L"Свернуть в трей", L"", true, true, true, false});
            buttons_.push_back({BTN_CONFIRM_EXIT, SR(476, 358, 628, 394), L"Отменить и выйти", L"", true, true, false, false});
            buttons_.push_back({BTN_CONFIRM_STAY, SR(638, 358, 766, 394), L"Продолжить", L"", true, true, false, false});
        }
    }

    // -----------------------------------------------------------------------
    // GDI / GDI+ Vector Drawing Helpers
    // -----------------------------------------------------------------------
    static void fill_rect(HDC dc, const RECT &r, COLORREF c) {
        HBRUSH br = CreateSolidBrush(c);
        FillRect(dc, &r, br);
        DeleteObject(br);
    }

    static void frame_rect(HDC dc, const RECT &r, COLORREF c) {
        HBRUSH br = CreateSolidBrush(c);
        FrameRect(dc, &r, br);
        DeleteObject(br);
    }

    void draw_vector_icon(Gdiplus::Graphics &g, int btn_id, const RECT &r, COLORREF col) const {
        Gdiplus::Color gc(255, GetRValue(col), GetGValue(col), GetBValue(col));
        float pen_w = std::max(1.4f, static_cast<float>(S(2)) * 0.85f);
        Gdiplus::Pen pen(gc, pen_w);
        pen.SetStartCap(Gdiplus::LineCapSquare);
        pen.SetEndCap(Gdiplus::LineCapSquare);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

        float cx = 0.5f * static_cast<float>(r.left + r.right);
        float cy = 0.5f * static_cast<float>(r.top + r.bottom);
        float u = static_cast<float>(S(6));

        if (btn_id == BTN_CLOSE) {
            g.DrawLine(&pen, cx - u, cy - u, cx + u, cy + u);
            g.DrawLine(&pen, cx + u, cy - u, cx - u, cy + u);
        } else if (btn_id == BTN_MINIMIZE) {
            g.DrawLine(&pen, cx - u, cy + u * 0.5f, cx + u, cy + u * 0.5f);
        } else if (btn_id == BTN_TRAY) {
            // Down-into-tray icon
            g.DrawLine(&pen, cx, cy - u, cx, cy + u * 0.35f);
            g.DrawLine(&pen, cx - u * 0.55f, cy - u * 0.1f, cx, cy + u * 0.45f);
            g.DrawLine(&pen, cx + u * 0.55f, cy - u * 0.1f, cx, cy + u * 0.45f);
            g.DrawLine(&pen, cx - u, cy + u * 0.6f, cx - u, cy + u);
            g.DrawLine(&pen, cx - u, cy + u, cx + u, cy + u);
            g.DrawLine(&pen, cx + u, cy + u, cx + u, cy + u * 0.6f);
        } else if (btn_id == BTN_SETTINGS) {
            // Crisp tactical gear icon (ring + 8 teeth)
            float rad = u * 0.72f;
            g.DrawEllipse(&pen, cx - rad, cy - rad, rad * 2.0f, rad * 2.0f);
            for (int k = 0; k < 8; ++k) {
                float a = static_cast<float>(k) * 0.78539816f;
                float x1 = cx + std::cos(a) * (rad + 0.5f);
                float y1 = cy + std::sin(a) * (rad + 0.5f);
                float x2 = cx + std::cos(a) * (rad + u * 0.42f);
                float y2 = cy + std::sin(a) * (rad + u * 0.42f);
                g.DrawLine(&pen, x1, y1, x2, y2);
            }
        } else if (btn_id == BTN_CHECK_UPDATES) {
            // Refresh circular arrow on left side of button
            float rx = static_cast<float>(r.left + S(16));
            float rr = static_cast<float>(S(6));
            g.DrawArc(&pen, rx - rr, cy - rr, rr * 2.0f, rr * 2.0f, 35.0f, 290.0f);
            // Arrowhead at ~325 deg
            g.DrawLine(&pen, rx + rr * 0.85f, cy - rr * 0.75f, rx + rr * 0.85f, cy - rr * 0.1f);
            g.DrawLine(&pen, rx + rr * 0.25f, cy - rr * 0.15f, rx + rr * 0.85f, cy - rr * 0.1f);
        }
    }

    void draw_button(HDC dc, Gdiplus::Graphics &g, const UiButton &b) const {
        if (!b.visible) return;
        const bool hov = (hover_btn_ == b.id && b.enabled);
        const bool is_cta = (b.id == BTN_CTA);
        const bool is_danger = (b.id == BTN_CLOSE || b.id == BTN_CONFIRM_EXIT);
        const bool is_chk = (b.id >= BTN_SET_CHK_AUTOCHECK && b.id <= BTN_SET_CHK_AUTOSTART);

        if (is_chk) {
            if (hov) fill_rect(dc, b.rc, RGB(28, 36, 48));
            int sz = S(16);
            int cy = (b.rc.top + b.rc.bottom) / 2;
            RECT cb{b.rc.left + S(6), cy - sz / 2, b.rc.left + S(6) + sz, cy + sz / 2};
            fill_rect(dc, cb, b.checked ? COL_AMBER : COL_BG_DARK);
            frame_rect(dc, cb, b.checked ? COL_AMBER : COL_BORDER_HI);
            if (b.checked) {
                int pad = std::max(2, S(3));
                RECT inner{cb.left + pad, cb.top + pad, cb.right - pad, cb.bottom - pad};
                fill_rect(dc, inner, COL_TEXT_DARK);
            }
            SelectObject(dc, f_body_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT tr{cb.right + S(10), b.rc.top, b.rc.right - S(4), b.rc.bottom};
            DrawTextW(dc, b.text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            return;
        }

        COLORREF bg = COL_BG_CARD;
        COLORREF bd = COL_BORDER;
        COLORREF fg = b.enabled ? COL_TEXT_PRI : COL_TEXT_MUTED;

        if (is_cta) {
            if (!b.enabled) {
                bg = RGB(84, 62, 24);
                bd = COL_AMBER_DARK;
                fg = RGB(196, 182, 152);
            } else {
                bg = hov ? COL_AMBER_HOV : COL_AMBER;
                bd = RGB(255, 214, 110);
                fg = COL_TEXT_DARK;
            }
        } else if (is_danger && hov) {
            bg = RGB(165, 36, 36);
            bd = COL_RED;
            fg = COL_TEXT_PRI;
        } else if (b.id == BTN_CONFIRM_EXIT) {
            bg = COL_RED_BG;
            bd = COL_RED;
            fg = RGB(252, 165, 165);
        } else if (b.id == BTN_CHANNEL_BADGE) {
            bool is_dev = (settings_.channel == "dev");
            bg = is_dev ? COL_CYAN_BG : COL_AMBER_BG;
            bd = hov ? (is_dev ? COL_CYAN : COL_AMBER_HOV) : (is_dev ? COL_CYAN : COL_AMBER_DARK);
            fg = is_dev ? COL_CYAN : COL_AMBER;
        } else if (b.id == BTN_SET_VERIFY || b.id == BTN_CARD_VERIFY || b.id == BTN_CONFIRM_TRAY) {
            bg = hov ? RGB(64, 48, 20) : COL_AMBER_BG;
            bd = COL_AMBER;
            fg = COL_AMBER_HOV;
        } else if (b.active) {
            bg = COL_AMBER_BG;
            bd = COL_AMBER;
            fg = COL_AMBER_HOV;
        } else if (hov) {
            bg = COL_BG_HOVER;
            bd = COL_AMBER;
        }

        fill_rect(dc, b.rc, bg);
        frame_rect(dc, b.rc, bd);

        // Vector-icon-only chrome buttons
        if (b.id == BTN_SETTINGS || b.id == BTN_TRAY || b.id == BTN_MINIMIZE || b.id == BTN_CLOSE) {
            draw_vector_icon(g, b.id, b.rc, fg);
            return;
        }

        if (b.id == BTN_CHECK_UPDATES) {
            draw_vector_icon(g, b.id, b.rc, b.enabled ? COL_AMBER : COL_TEXT_MUTED);
            SelectObject(dc, f_body_b_);
            SetTextColor(dc, fg);
            RECT tr{b.rc.left + S(28), b.rc.top, b.rc.right - S(8), b.rc.bottom};
            DrawTextW(dc, b.text.c_str(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return;
        }

        if (is_cta) {
            RECT top_r{b.rc.left + S(4), b.rc.top + S(14), b.rc.right - S(4), b.rc.top + S(56)};
            SelectObject(dc, f_cta_);
            SetTextColor(dc, fg);
            DrawTextW(dc, b.text.c_str(), -1, &top_r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (!b.subtext.empty()) {
                RECT sub_r{b.rc.left + S(4), b.rc.top + S(58), b.rc.right - S(4), b.rc.bottom - S(10)};
                SelectObject(dc, f_mono_b_);
                SetTextColor(dc, b.enabled ? RGB(48, 32, 8) : RGB(165, 152, 128));
                DrawTextW(dc, b.subtext.c_str(), -1, &sub_r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            return;
        }

        SelectObject(dc, (b.id == BTN_CHANNEL_BADGE) ? f_mono_b_ : f_body_b_);
        SetTextColor(dc, fg);
        DrawTextW(dc, b.text.c_str(), -1, const_cast<RECT *>(&b.rc), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // -----------------------------------------------------------------------
    // Complete UI Renderer (DPI-scaled "Цифровой штаб")
    // -----------------------------------------------------------------------
    void paint_to_dc(HDC dc) {
        rebuild_buttons();
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }

        Gdiplus::Graphics g(dc);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

        RECT full{0, 0, win_w_, win_h_};
        fill_rect(dc, full, COL_BG_DARK);
        SetBkMode(dc, TRANSPARENT);

        // 1. TOP HEADER BAR (56 logical px)
        fill_rect(dc, SR(0, 0, kBaseW, 56), COL_BG_PANEL);
        fill_rect(dc, SR(0, 0, kBaseW, 2), COL_AMBER);
        fill_rect(dc, SR(0, 55, kBaseW, 56), COL_BORDER);

        // Green Pixel-War Tank Avatar (ORIGINAL GREEN preserved, zero amber recoloring!)
        RECT av_rc = SR(16, 11, 50, 45);
        fill_rect(dc, av_rc, RGB(12, 20, 14));
        if (logo_image_) {
            g.DrawImage(logo_image_,
                        static_cast<INT>(av_rc.left + 1), static_cast<INT>(av_rc.top + 1),
                        static_cast<INT>((av_rc.right - av_rc.left) - 2),
                        static_cast<INT>((av_rc.bottom - av_rc.top) - 2));
        }
        frame_rect(dc, av_rc, COL_BORDER_HI);

        // Brand title PIXEL-WAR
        SelectObject(dc, f_logo_);
        SetTextColor(dc, COL_TEXT_PRI);
        RECT brand_rc = SR(60, 10, 200, 46);
        DrawTextW(dc, L"PIXEL-WAR", -1, &brand_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Version pill
        RECT ver_rc = SR(206, 16, 278, 40);
        fill_rect(dc, ver_rc, COL_BG_CARD);
        frame_rect(dc, ver_rc, COL_BORDER);
        SelectObject(dc, f_mono_b_);
        SetTextColor(dc, COL_AMBER);
        DrawTextW(dc, snap.version_badge.c_str(), -1, &ver_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Network status pill (Online / Offline)
        RECT net_rc = SR(364, 16, 464, 40);
        fill_rect(dc, net_rc, snap.offline_mode ? COL_AMBER_BG : COL_GREEN_BG);
        frame_rect(dc, net_rc, snap.offline_mode ? COL_AMBER_DARK : RGB(32, 110, 82));
        // Status dot
        int dot_sz = std::max(5, S(7));
        int dot_y = (net_rc.top + net_rc.bottom - dot_sz) / 2;
        RECT dot_rc{net_rc.left + S(10), dot_y, net_rc.left + S(10) + dot_sz, dot_y + dot_sz};
        fill_rect(dc, dot_rc, snap.offline_mode ? COL_AMBER : COL_GREEN);
        SelectObject(dc, f_mono_b_);
        SetTextColor(dc, snap.offline_mode ? COL_AMBER_HOV : COL_GREEN);
        RECT net_txt{dot_rc.right + S(7), net_rc.top, net_rc.right - S(4), net_rc.bottom};
        DrawTextW(dc, snap.offline_mode ? L"Офлайн" : L"Онлайн", -1, &net_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Optional notification toast strip
        if (toast_visible_) {
            RECT trc = SR(16, 58, kBaseW - 16, 82);
            fill_rect(dc, trc, toast_is_error_ ? COL_RED_BG : COL_GREEN_BG);
            frame_rect(dc, trc, toast_is_error_ ? COL_RED : COL_GREEN);
            SelectObject(dc, f_body_b_);
            SetTextColor(dc, toast_is_error_ ? RGB(252, 165, 165) : COL_GREEN);
            RECT ttxt = SR(28, 58, 1028, 82);
            DrawTextW(dc, toast_text_.c_str(), -1, &ttxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        // 2. CENTER LEFT COLUMN: ATMOSPHERIC HERO BANNER + NEWS/CHANGELOG FEED
        const int top_y = toast_visible_ ? 92 : 66;
        RECT hero_rc = SR(16, top_y, 692, top_y + 174);
        fill_rect(dc, hero_rc, RGB(11, 15, 22));
        {
            Gdiplus::GraphicsState st = g.Save();
            g.SetClip(Gdiplus::Rect(static_cast<INT>(hero_rc.left), static_cast<INT>(hero_rc.top),
                                    static_cast<INT>(hero_rc.right - hero_rc.left),
                                    static_cast<INT>(hero_rc.bottom - hero_rc.top)));
            if (bg_image_) {
                int bw = static_cast<int>(bg_image_->GetWidth());
                int bh = static_cast<int>(bg_image_->GetHeight());
                int rw = hero_rc.right - hero_rc.left;
                int rh = hero_rc.bottom - hero_rc.top;
                double sc = std::max(static_cast<double>(rw) / std::max(1, bw),
                                     static_cast<double>(rh) / std::max(1, bh));
                int dw = static_cast<int>(bw * sc);
                int dh = static_cast<int>(bh * sc);
                g.DrawImage(bg_image_, hero_rc.left + (rw - dw) / 2, hero_rc.top + (rh - dh) / 2, dw, dh);
            }
            Gdiplus::LinearGradientBrush grad(
                Gdiplus::Point(hero_rc.left, hero_rc.top),
                Gdiplus::Point(hero_rc.left, hero_rc.bottom),
                Gdiplus::Color(165, 13, 16, 22),
                Gdiplus::Color(242, 13, 16, 22));
            g.FillRectangle(&grad, static_cast<INT>(hero_rc.left), static_cast<INT>(hero_rc.top),
                            static_cast<INT>(hero_rc.right - hero_rc.left),
                            static_cast<INT>(hero_rc.bottom - hero_rc.top));

            // Subtle tactical coordinate grid
            Gdiplus::Pen grid_pen(Gdiplus::Color(26, 245, 158, 11), 1.0f);
            int step = std::max(24, S(56));
            for (int gx = hero_rc.left + step; gx < hero_rc.right; gx += step) {
                g.DrawLine(&grid_pen, gx, static_cast<INT>(hero_rc.top), gx, static_cast<INT>(hero_rc.bottom));
            }
            for (int gy = hero_rc.top + step; gy < hero_rc.bottom; gy += step) {
                g.DrawLine(&grid_pen, static_cast<INT>(hero_rc.left), gy, static_cast<INT>(hero_rc.right), gy);
            }
            g.Restore(st);
        }
        frame_rect(dc, hero_rc, COL_BORDER);

        // Hero badge
        bool upd_hl = !snap.update_banner_text.empty();
        RECT tag_rc = SR(32, top_y + 16, upd_hl ? 330 : 214, top_y + 38);
        fill_rect(dc, tag_rc, COL_AMBER_BG);
        frame_rect(dc, tag_rc, COL_AMBER);
        SelectObject(dc, f_mono_b_);
        SetTextColor(dc, COL_AMBER_HOV);
        std::wstring hero_tag = upd_hl ? snap.update_banner_text : L"ЦЕНТР ЗАПУСКА";
        DrawTextW(dc, hero_tag.c_str(), -1, &tag_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Hero title & clean player-facing description (no internal tech buzzwords)
        SelectObject(dc, f_hero_);
        SetTextColor(dc, COL_TEXT_PRI);
        RECT ht_rc = SR(32, top_y + 48, 668, top_y + 84);
        DrawTextW(dc, L"PIXEL-WAR", -1, &ht_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(dc, f_body_);
        SetTextColor(dc, COL_TEXT_SEC);
        RECT hd_rc = SR(32, top_y + 88, 672, top_y + 124);
        DrawTextW(dc, L"Глобальная стратегия в реальном времени: дипломатия, альянсы, экономика, снабжение и флот.",
                  -1, &hd_rc, DT_LEFT | DT_WORDBREAK);

        // Hero compact launch profile chips
        std::wstring chip_ren = (settings_.renderer == "vulkan") ? L"Vulkan" : (settings_.renderer == "opengl3" ? L"OpenGL 3" : L"Авто");
        std::wstring chip_win = (settings_.window_mode == "fullscreen") ? L"Полный экран" : (settings_.window_mode == "borderless" ? L"Без рамок" : L"Оконный");
        std::wstring chip_vs  = (settings_.vsync == "off") ? L"VSync Выкл" : (settings_.vsync == "on" ? L"VSync Вкл" : L"VSync Адапт.");
        const std::pair<const wchar_t *, std::wstring> chips[3] = {
            {L"РЕНДЕРЕР", chip_ren},
            {L"ОКНО", chip_win},
            {L"СИНХРОНИЗАЦИЯ", chip_vs}
        };
        int cx_l = 32;
        for (int i = 0; i < 3; ++i) {
            RECT cr = SR(cx_l, top_y + 132, cx_l + 198, top_y + 162);
            fill_rect(dc, cr, RGB(17, 22, 30));
            frame_rect(dc, cr, COL_BORDER);
            SelectObject(dc, f_small_);
            SetTextColor(dc, COL_TEXT_MUTED);
            RECT cl = SR(cx_l + 8, top_y + 133, cx_l + 190, top_y + 146);
            DrawTextW(dc, chips[i].first, -1, &cl, DT_LEFT | DT_SINGLELINE);
            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT cv = SR(cx_l + 8, top_y + 145, cx_l + 190, top_y + 160);
            DrawTextW(dc, chips[i].second.c_str(), -1, &cv, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            cx_l += 208;
        }

        // News & Changelog Panel
        const int news_top = top_y + 184;
        RECT news_rc = SR(16, news_top, 692, 518);
        fill_rect(dc, news_rc, COL_BG_PANEL);
        frame_rect(dc, news_rc, COL_BORDER);
        fill_rect(dc, SR(16, news_top, 692, news_top + 32), COL_BG_CARD);
        fill_rect(dc, SR(16, news_top + 31, 692, news_top + 32), COL_BORDER);

        SelectObject(dc, f_head_);
        SetTextColor(dc, COL_AMBER);
        RECT nh_rc = SR(28, news_top, 560, news_top + 32);
        DrawTextW(dc, L"НОВОСТИ И СПИСОК ИЗМЕНЕНИЙ", -1, &nh_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int max_scroll = std::max(0, static_cast<int>(snap.news.size()) - 2);
        news_scroll_ = std::clamp(news_scroll_, 0, max_scroll);
        int ny = news_top + 40;
        const int card_h = (518 - ny - 12) / 2 - 4;
        for (int i = news_scroll_; i < static_cast<int>(snap.news.size()) && ny + card_h <= 514; ++i) {
            const auto &ni = snap.news[static_cast<size_t>(i)];
            RECT card = SR(26, ny, 682, ny + card_h);
            fill_rect(dc, card, COL_BG_CARD);
            frame_rect(dc, card, COL_BORDER);
            fill_rect(dc, SR(26, ny, 29, ny + card_h), (i == 0) ? COL_AMBER : COL_BORDER_HI);

            // Tag + version + date
            RECT tagr = SR(38, ny + 8, 126, ny + 26);
            bool is_dev_n = (ni.channel == "dev" || ni.tag == "DEV");
            fill_rect(dc, tagr, is_dev_n ? COL_CYAN_BG : COL_AMBER_BG);
            frame_rect(dc, tagr, is_dev_n ? COL_CYAN : COL_AMBER_DARK);
            SelectObject(dc, f_mono_b_);
            SetTextColor(dc, is_dev_n ? COL_CYAN : COL_AMBER);
            DrawTextW(dc, utf8_w(ni.tag.empty() ? "РЕЛИЗ" : ni.tag).c_str(), -1, &tagr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_TEXT_MUTED);
            std::wstring meta_w = utf8_w((!ni.version.empty() ? ("v" + ni.version + "  |  ") : "") + ni.date);
            RECT md_rc = SR(134, ny + 8, 670, ny + 26);
            DrawTextW(dc, meta_w.c_str(), -1, &md_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(dc, f_body_b_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT nt_rc = SR(38, ny + 29, 672, ny + 49);
            DrawTextW(dc, utf8_w(ni.title).c_str(), -1, &nt_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            SelectObject(dc, f_small_);
            SetTextColor(dc, COL_TEXT_SEC);
            std::string body_s = ni.summary;
            if (body_s.empty() && !ni.changes.empty()) {
                for (size_t k = 0; k < ni.changes.size() && k < 2; ++k) {
                    if (k > 0) body_s += "  •  ";
                    body_s += ni.changes[k];
                }
            }
            RECT ns_rc = SR(38, ny + 51, 672, ny + card_h - 6);
            DrawTextW(dc, utf8_w(body_s).c_str(), -1, &ns_rc, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);

            ny += card_h + 8;
        }

        // 3. CENTER RIGHT COLUMN: INSTALLATION & BUILD STATUS CARD
        RECT st_rc = SR(704, top_y, 1064, 518);
        fill_rect(dc, st_rc, COL_BG_PANEL);
        frame_rect(dc, st_rc, COL_BORDER);
        fill_rect(dc, SR(704, top_y, 1064, top_y + 32), COL_BG_CARD);
        fill_rect(dc, SR(704, top_y + 31, 1064, top_y + 32), COL_BORDER);

        SelectObject(dc, f_head_);
        SetTextColor(dc, COL_AMBER);
        RECT sh_rc = SR(718, top_y, 1050, top_y + 32);
        DrawTextW(dc, L"СТАТУС УСТАНОВКИ И СБОРКИ", -1, &sh_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        struct KvRow { const wchar_t *k; std::wstring v; COLORREF vc; };
        const KvRow rows[] = {
            {L"Версия игры",    snap.installed_ver_text, COL_TEXT_PRI},
            {L"Канал",          settings_.channel == "dev" ? L"Dev (Pre-release)" : L"Stable", settings_.channel == "dev" ? COL_CYAN : COL_AMBER},
            {L"Движок Godot",   snap.engine_ver_text + (snap.engine_installed ? L" (ОК)" : L" (нет)"), snap.engine_installed ? COL_GREEN : COL_AMBER},
            {L"Сборка ядра",    snap.core_hash_text, COL_TEXT_PRI},
            {L"Размер на диске", snap.disk_bytes > 0 ? format_bytes_w(snap.disk_bytes) : L"—", COL_TEXT_PRI},
            {L"Обновлено",      snap.last_update_text, COL_TEXT_SEC},
            {L"Проверка",       snap.last_check_text, COL_TEXT_SEC},
            {L"Лаунчер",        L"v" + utf8_w(kLauncherVersion), COL_TEXT_MUTED}
        };

        int ry = top_y + 42;
        const int row_h = (412 - ry) / 8;
        for (const auto &r : rows) {
            SelectObject(dc, f_body_);
            SetTextColor(dc, COL_TEXT_MUTED);
            RECT kr = SR(718, ry, 860, ry + row_h);
            DrawTextW(dc, r.k, -1, &kr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(dc, f_mono_);
            SetTextColor(dc, r.vc);
            RECT vr = SR(862, ry, 1052, ry + row_h);
            DrawTextW(dc, r.v.c_str(), -1, &vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            fill_rect(dc, SR(718, ry + row_h - 1, 1052, ry + row_h), RGB(30, 37, 49));
            ry += row_h;
        }

        // Verification summary strip inside status card
        RECT vr_box = SR(716, 422, 1052, 460);
        fill_rect(dc, vr_box, COL_BG_CARD);
        frame_rect(dc, vr_box, COL_BORDER);
        SelectObject(dc, f_small_);
        SetTextColor(dc, COL_TEXT_MUTED);
        RECT vr_lbl = SR(724, 424, 1044, 439);
        DrawTextW(dc, L"ЦЕЛОСТНОСТЬ ФАЙЛОВ", -1, &vr_lbl, DT_LEFT | DT_SINGLELINE);
        SelectObject(dc, f_mono_);
        SetTextColor(dc, snap.files_errors > 0 ? COL_RED : COL_GREEN);
        RECT vr_val = SR(724, 439, 1044, 457);
        std::wstring vrep = snap.verify_report.empty() ? L"Быстрая проверка ОК" : snap.verify_report;
        DrawTextW(dc, vrep.c_str(), -1, &vr_val, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        // 4. BOTTOM PROGRESS & LAUNCH DOCK (y: 530..660)
        fill_rect(dc, SR(0, 530, kBaseW, kBaseH), COL_BG_PANEL);
        fill_rect(dc, SR(0, 530, kBaseW, 531), COL_BORDER);

        // 6-phase Pipeline Stepper
        const std::pair<PipelineStage, const wchar_t *> phases[6] = {
            {PipelineStage::Analyze,    L"АНАЛИЗ"},
            {PipelineStage::Download,   L"СКАЧИВАНИЕ"},
            {PipelineStage::Verify,     L"SHA-256"},
            {PipelineStage::Extract,    L"РАСПАКОВКА"},
            {PipelineStage::SelfUpdate, L"САМООБНОВЛ."},
            {PipelineStage::Done,       L"ГОТОВО"}
        };
        int sx_p = 16;
        const int pw = 124;
        for (int i = 0; i < 6; ++i) {
            bool cur = (snap.stage == phases[i].first);
            bool passed = (static_cast<int>(snap.stage) > static_cast<int>(phases[i].first) &&
                           snap.stage != PipelineStage::Error && snap.stage != PipelineStage::Paused);
            RECT pr = SR(sx_p, 542, sx_p + pw, 564);
            fill_rect(dc, pr, cur ? COL_AMBER_BG : (passed ? COL_GREEN_BG : COL_BG_CARD));
            frame_rect(dc, pr, cur ? COL_AMBER : (passed ? RGB(36, 118, 86) : COL_BORDER));
            SelectObject(dc, f_mono_b_);
            SetTextColor(dc, cur ? COL_AMBER_HOV : (passed ? COL_GREEN : COL_TEXT_MUTED));
            DrawTextW(dc, phases[i].second, -1, &pr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            sx_p += pw + 7;
        }

        // Status text + live numeric telemetry (%, MB/s, downloaded/total, ETA)
        SelectObject(dc, f_body_b_);
        SetTextColor(dc, snap.stage == PipelineStage::Error ? COL_RED : COL_TEXT_PRI);
        RECT st_txt = SR(16, 574, 308, 596);
        DrawTextW(dc, snap.status_text.c_str(), -1, &st_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        std::wstring tele;
        if (snap.job_active || snap.stage == PipelineStage::Paused) {
            wchar_t pbuf[32];
            std::swprintf(pbuf, 32, L"%.1f%%", std::clamp(snap.progress * 100.0, 0.0, 100.0));
            tele = pbuf;
            if (snap.speed_bps > 10.0) {
                tele += L"  |  " + format_speed_w(snap.speed_bps);
            }
            if (snap.total_bytes > 0) {
                tele += L"  |  " + format_bytes_w(snap.downloaded_bytes) + L" / " + format_bytes_w(snap.total_bytes);
            }
            if (snap.eta_sec > 0.5) {
                tele += L"  |  " + format_eta_w(snap.eta_sec);
            }
        }
        if (!tele.empty()) {
            SelectObject(dc, f_mono_b_);
            SetTextColor(dc, COL_AMBER);
            RECT tr = SR(312, 574, 796, 596);
            DrawTextW(dc, tele.c_str(), -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }

        // Crisp 12px Progress Bar
        RECT pb = SR(16, 602, 796, 614);
        fill_rect(dc, pb, COL_BG_DARK);
        frame_rect(dc, pb, COL_BORDER_HI);
        int inner_w = (pb.right - pb.left) - 2;
        int fill_w = static_cast<int>(inner_w * std::clamp(snap.progress, 0.0, 1.0));
        if (fill_w > 0) {
            COLORREF pcol = COL_AMBER;
            if (snap.stage == PipelineStage::Error) pcol = COL_RED;
            else if (snap.stage == PipelineStage::Done && !snap.has_pending_update) pcol = COL_GREEN;
            RECT pf{pb.left + 1, pb.top + 1, pb.left + 1 + fill_w, pb.bottom - 1};
            fill_rect(dc, pf, pcol);
        }

        // Detail line
        SelectObject(dc, f_small_);
        SetTextColor(dc, snap.stage == PipelineStage::Error ? RGB(252, 165, 165) : COL_TEXT_SEC);
        bool show_dl_ctrls = snap.job_active || snap.stage == PipelineStage::Paused;
        RECT det_rc = SR(16, 622, show_dl_ctrls ? 588 : 796, 648);
        DrawTextW(dc, snap.detail_text.c_str(), -1, &det_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Draw non-modal buttons
        for (const auto &b : buttons_) {
            if (b.id < 20) draw_button(dc, g, b);
        }

        // 5. SETTINGS OVERLAY MODAL (War Thunder style)
        if (settings_open_) {
            Gdiplus::SolidBrush dim(Gdiplus::Color(185, 8, 10, 15));
            g.FillRectangle(&dim, 0, S(56), win_w_, win_h_ - S(56));

            RECT mr = SR(84, 66, 996, 594);
            fill_rect(dc, mr, COL_BG_PANEL);
            frame_rect(dc, mr, COL_AMBER_DARK);
            fill_rect(dc, SR(84, 66, 996, 110), COL_BG_CARD);
            fill_rect(dc, SR(84, 109, 996, 110), COL_BORDER);

            SelectObject(dc, f_logo_);
            SetTextColor(dc, COL_AMBER);
            RECT mh = SR(108, 70, 760, 106);
            DrawTextW(dc, L"НАСТРОЙКИ И ОБСЛУЖИВАНИЕ", -1, &mh, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Column section labels (left)
            auto draw_lbl = [&](int x, int y, const wchar_t *txt) {
                SelectObject(dc, f_small_);
                SetTextColor(dc, COL_TEXT_MUTED);
                RECT lr = SR(x, y, x + 410, y + 18);
                DrawTextW(dc, txt, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            };
            draw_lbl(108, 130, L"КАНАЛ ОБНОВЛЕНИЙ");
            draw_lbl(108, 194, L"ПАПКА УСТАНОВКИ ИГРЫ");
            draw_lbl(108, 256, L"ГРАФИЧЕСКИЙ РЕНДЕРЕР");
            draw_lbl(108, 318, L"РЕЖИМ ОКНА");
            draw_lbl(108, 380, L"ВЕРТИКАЛЬНАЯ СИНХРОНИЗАЦИЯ (VSYNC)");
            draw_lbl(108, 442, L"ПРЕСЕТ РАЗРЕШЕНИЯ");

            // Install path box
            RECT dir_box = SR(108, 214, 416, 246);
            fill_rect(dc, dir_box, COL_BG_DARK);
            frame_rect(dc, dir_box, COL_BORDER);
            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT dir_txt = SR(116, 214, 410, 246);
            DrawTextW(dc, settings_.install_dir.c_str(), -1, &dir_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

            // Vertical divider between columns
            fill_rect(dc, SR(533, 128, 534, 524), COL_BORDER);

            // Right column headings
            draw_lbl(548, 130, L"ПОВЕДЕНИЕ ЛАУНЧЕРА");
            draw_lbl(548, 326, L"ОБСЛУЖИВАНИЕ И ДИАГНОСТИКА");

            // Settings feedback line
            if (!settings_feedback_.empty()) {
                RECT fb = SR(548, 478, 972, 514);
                fill_rect(dc, fb, COL_BG_CARD);
                frame_rect(dc, fb, COL_BORDER_HI);
                SelectObject(dc, f_mono_);
                SetTextColor(dc, COL_GREEN);
                RECT fbt = SR(558, 480, 964, 512);
                DrawTextW(dc, settings_feedback_.c_str(), -1, &fbt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }

            // Modal Footer
            fill_rect(dc, SR(84, 540, 996, 541), COL_BORDER);
            SelectObject(dc, f_mono_);
            SetTextColor(dc, COL_TEXT_MUTED);
            std::wstring foot = L"Pixel-War Launcher v" + utf8_w(kLauncherVersion) + L"   |   Esc — закрыть";
            RECT fr = SR(108, 548, 972, 584);
            DrawTextW(dc, foot.c_str(), -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            for (const auto &b : buttons_) {
                if (b.id >= 20 && b.id < 60) draw_button(dc, g, b);
            }
        }

        // 6. NON-BLOCKING CLOSE CONFIRMATION MODAL (during active download)
        if (close_confirm_open_) {
            Gdiplus::SolidBrush dim(Gdiplus::Color(200, 8, 10, 15));
            g.FillRectangle(&dim, 0, 0, win_w_, win_h_);

            RECT cr = SR(290, 232, 790, 418);
            fill_rect(dc, cr, COL_BG_PANEL);
            frame_rect(dc, cr, COL_AMBER);
            fill_rect(dc, SR(290, 232, 790, 272), COL_BG_CARD);
            fill_rect(dc, SR(290, 271, 790, 272), COL_BORDER);

            SelectObject(dc, f_head_);
            SetTextColor(dc, COL_AMBER);
            RECT ch = SR(310, 232, 770, 272);
            DrawTextW(dc, L"АКТИВНАЯ ЗАГРУЗКА", -1, &ch, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(dc, f_body_);
            SetTextColor(dc, COL_TEXT_PRI);
            RECT cm = SR(314, 286, 766, 346);
            DrawTextW(dc, L"Идёт загрузка или проверка файлов игры.\nВы можете скрыть лаунчер в трей — загрузка продолжится в фоне.",
                      -1, &cm, DT_LEFT | DT_WORDBREAK);

            for (const auto &b : buttons_) {
                if (b.id >= 60) draw_button(dc, g, b);
            }
        }

        // Outer crisp 1px window border
        frame_rect(dc, full, COL_BORDER_HI);
    }

    // -----------------------------------------------------------------------
    // Button Action Dispatcher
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
                if (settings_open_) {
                    start_with_windows_ = is_windows_autostart_enabled();
                }
                settings_feedback_.clear();
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_CHECK_UPDATES:
                start_worker_job(JobKind::CheckUpdatesManual);
                break;
            case BTN_CHANNEL_BADGE:
                settings_.channel = (settings_.channel == "stable") ? "dev" : "stable";
                save_settings(settings_path_, settings_);
                start_worker_job(JobKind::CheckUpdatesManual);
                break;
            case BTN_TOAST_CLOSE:
                toast_visible_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_NEWS_UP:
                if (news_scroll_ > 0) { news_scroll_--; InvalidateRect(hwnd_, nullptr, FALSE); }
                break;
            case BTN_NEWS_DOWN:
                news_scroll_++;
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_CARD_VERIFY:
                start_worker_job(JobKind::VerifyAndRepair);
                break;
            case BTN_CARD_LOGS:
            case BTN_SET_COLLECT_LOGS:
                handle_collect_logs();
                break;
            case BTN_CTA: {
                SharedProgress snap;
                {
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    snap = prog_;
                }
                if (snap.job_active) break;
                if (snap.stage == PipelineStage::Paused) {
                    pause_flag_.store(false);
                    start_worker_job(last_retryable_job_);
                } else if (snap.cta == CtaMode::Play) {
                    start_worker_job(JobKind::PrepareAndLaunch);
                } else if (snap.cta == CtaMode::Update || snap.cta == CtaMode::Install) {
                    start_worker_job(JobKind::SyncAndUpdate);
                } else if (snap.cta == CtaMode::Retry) {
                    start_worker_job(last_retryable_job_);
                }
                break;
            }
            case BTN_PAUSE: {
                SharedProgress snap;
                {
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    snap = prog_;
                }
                if (snap.stage == PipelineStage::Paused) {
                    pause_flag_.store(false);
                    start_worker_job(last_retryable_job_);
                } else if (snap.job_active) {
                    pause_flag_.store(true);
                }
                break;
            }
            case BTN_CANCEL:
                cancel_flag_.store(true);
                pause_flag_.store(false);
                if (!worker_running_.load()) set_job_cancelled();
                break;

            // Settings modal
            case BTN_SET_CLOSE:
                settings_open_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_CH_STABLE:
                if (settings_.channel != "stable") {
                    settings_.channel = "stable";
                    save_settings(settings_path_, settings_);
                    settings_feedback_ = L"Выбран канал Stable — проверяем обновления...";
                    start_worker_job(JobKind::CheckUpdatesManual);
                }
                break;
            case BTN_SET_CH_DEV:
                if (settings_.channel != "dev") {
                    settings_.channel = "dev";
                    save_settings(settings_path_, settings_);
                    settings_feedback_ = L"Выбран канал Dev (Pre-release) — проверяем обновления...";
                    start_worker_job(JobKind::CheckUpdatesManual);
                }
                break;
            case BTN_SET_BROWSE_DIR: {
                BROWSEINFOW bi{};
                bi.hwndOwner = hwnd_;
                bi.lpszTitle = L"Выберите папку установки Pixel-War";
                bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
                PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
                if (pidl) {
                    wchar_t path[MAX_PATH * 2] = {};
                    if (SHGetPathFromIDListW(pidl, path)) {
                        settings_.install_dir = path;
                        settings_path_ = fs::path(settings_.install_dir) / L"user_data" / L"launcher_settings.json";
                        save_settings(settings_path_, settings_);
                        settings_feedback_ = L"Папка установки обновлена";
                        start_worker_job(JobKind::StartupFastCheck);
                    }
                    CoTaskMemFree(pidl);
                }
                break;
            }
            case BTN_SET_REN_AUTO:   settings_.renderer = "auto"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;
            case BTN_SET_REN_VULKAN: settings_.renderer = "vulkan"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;
            case BTN_SET_REN_OPENGL: settings_.renderer = "opengl3"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;

            case BTN_SET_WIN_FULL:       settings_.window_mode = "fullscreen"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;
            case BTN_SET_WIN_BORDERLESS: settings_.window_mode = "borderless"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;
            case BTN_SET_WIN_WINDOWED:   settings_.window_mode = "windowed"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;

            case BTN_SET_VSYNC_OFF:   settings_.vsync = "off"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;
            case BTN_SET_VSYNC_ON:    settings_.vsync = "on"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;
            case BTN_SET_VSYNC_ADAPT: settings_.vsync = "adaptive"; save_settings(settings_path_, settings_); InvalidateRect(hwnd_, nullptr, FALSE); break;

            case BTN_SET_RES_CYCLE: {
                static const char *kRes[] = {"auto", "1920x1080", "2560x1440", "1600x900", "1280x720"};
                size_t idx = 0;
                for (size_t i = 0; i < std::size(kRes); ++i) {
                    if (settings_.resolution == kRes[i]) { idx = (i + 1) % std::size(kRes); break; }
                }
                settings_.resolution = kRes[idx];
                save_settings(settings_path_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            }
            case BTN_SET_CHK_AUTOCHECK:
                settings_.auto_check_updates = !settings_.auto_check_updates;
                save_settings(settings_path_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_CHK_AUTOLAUNCH:
                settings_.auto_launch_after_update = !settings_.auto_launch_after_update;
                save_settings(settings_path_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_CHK_MINTRAY:
                settings_.minimize_to_tray_on_launch = !settings_.minimize_to_tray_on_launch;
                if (settings_.minimize_to_tray_on_launch) settings_.close_on_launch = false;
                save_settings(settings_path_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_CHK_CLOSELAUNCH:
                settings_.close_on_launch = !settings_.close_on_launch;
                if (settings_.close_on_launch) settings_.minimize_to_tray_on_launch = false;
                save_settings(settings_path_, settings_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            case BTN_SET_CHK_AUTOSTART: {
                bool want = !start_with_windows_;
                std::string rerr;
                if (set_windows_autostart_enabled(want, exe_path_, rerr)) {
                    start_with_windows_ = is_windows_autostart_enabled();
                    settings_feedback_ = start_with_windows_
                                         ? L"Автозапуск при входе в Windows включён (в трее)"
                                         : L"Автозапуск при входе в Windows отключён";
                    log_line(std::string("Windows HKCU autostart set to ") + (start_with_windows_ ? "1" : "0"));
                } else {
                    settings_feedback_ = utf8_w(rerr);
                    show_toast(settings_feedback_, true);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            }

            case BTN_SET_VERIFY:
                settings_open_ = false;
                start_worker_job(JobKind::VerifyAndRepair);
                break;
            case BTN_SET_SAFE_LAUNCH:
                settings_open_ = false;
                start_worker_job(JobKind::SafeLaunch);
                break;
            case BTN_SET_OPEN_GAME:
                ShellExecuteW(hwnd_, L"open", settings_.install_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                break;
            case BTN_SET_OPEN_SAVES: {
                fs::path sv = get_saves_dir(fs::path(settings_.install_dir));
                std::error_code ec;
                fs::create_directories(sv, ec);
                ShellExecuteW(hwnd_, L"open", sv.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                break;
            }
            case BTN_SET_CLEAR_CACHE: {
                fs::path cdir = fs::path(settings_.install_dir) / L"cache";
                std::error_code ec;
                uint64_t freed = 0;
                if (fs::exists(cdir, ec)) {
                    for (const auto &de : fs::recursive_directory_iterator(cdir, ec)) {
                        if (de.is_regular_file(ec)) freed += de.file_size(ec);
                    }
                    fs::remove_all(cdir, ec);
                }
                settings_feedback_ = L"Кэш загрузок очищен (" + format_bytes_w(freed) + L")";
                show_toast(settings_feedback_, false);
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;
            }

            // Close confirmation modal
            case BTN_CONFIRM_TRAY:
                hide_to_tray();
                break;
            case BTN_CONFIRM_EXIT:
                close_confirm_open_ = false;
                cancel_flag_.store(true);
                pause_flag_.store(false);
                DestroyWindow(hwnd_);
                break;
            case BTN_CONFIRM_STAY:
                close_confirm_open_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                break;

            default:
                break;
        }
    }

    void handle_collect_logs() {
        fs::path idir(settings_.install_dir);
        fs::path out_zip = idir / L"user_data" / utf8_w("pixelwar_logs_" + current_date_compact() + ".zip");
        std::string err;
        if (collect_diagnostic_logs_zip(idir, exe_dir_, settings_, manifest_, out_zip, err)) {
            std::wstring msg = L"Логи собраны: " + out_zip.filename().wstring();
            settings_feedback_ = msg;
            show_toast(msg, false);
            std::wstring arg = L"/select,\"" + out_zip.wstring() + L"\"";
            ShellExecuteW(hwnd_, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
        } else {
            settings_feedback_ = L"Ошибка сбора логов: " + utf8_w(err);
            show_toast(settings_feedback_, true);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void request_close() {
        bool active = false;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            active = prog_.job_active;
        }
        if (active && !cli_.auto_sync_exit && !cli_.verify_files_on_start && !cli_.check_updates_exit) {
            if (hidden_to_tray_) restore_from_tray();
            close_confirm_open_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        cancel_flag_.store(true);
        pause_flag_.store(false);
        DestroyWindow(hwnd_);
    }

    int hit_test_button(int x, int y) const {
        POINT pt{x, y};
        if (close_confirm_open_) {
            for (const auto &b : buttons_) {
                if (b.id >= 60 && b.visible && PtInRect(&b.rc, pt)) return b.id;
            }
            return BTN_NONE;
        }
        if (settings_open_) {
            for (const auto &b : buttons_) {
                if (b.id >= 20 && b.id < 60 && b.visible && PtInRect(&b.rc, pt)) return b.id;
            }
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
    // Automated Testing & Screenshot Capture Helpers
    // -----------------------------------------------------------------------
    void capture_window_to_png(const fs::path &out_path) {
        HDC sdc = GetDC(hwnd_);
        if (!sdc) return;
        HDC mdc = CreateCompatibleDC(sdc);
        HBITMAP bmp = CreateCompatibleBitmap(sdc, win_w_, win_h_);
        HGDIOBJ old = SelectObject(mdc, bmp);
        paint_to_dc(mdc);

        Gdiplus::Bitmap gbmp(bmp, nullptr);
        CLSID png_clsid{};
        UINT num = 0, sz = 0;
        Gdiplus::GetImageEncodersSize(&num, &sz);
        if (sz > 0) {
            std::vector<uint8_t> buf(sz);
            auto *encs = reinterpret_cast<Gdiplus::ImageCodecInfo *>(buf.data());
            Gdiplus::GetImageEncoders(num, sz, encs);
            for (UINT i = 0; i < num; ++i) {
                if (wcscmp(encs[i].MimeType, L"image/png") == 0) {
                    png_clsid = encs[i].Clsid;
                    break;
                }
            }
            std::error_code ec;
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path(), ec);
            gbmp.Save(out_path.c_str(), &png_clsid, nullptr);
        }

        SelectObject(mdc, old);
        DeleteObject(bmp);
        DeleteDC(mdc);
        ReleaseDC(hwnd_, sdc);
    }

    void write_test_result_json() {
        fs::path out_p = !cli_.test_result_path.empty()
                         ? fs::path(cli_.test_result_path)
                         : (fs::path(settings_.install_dir) / L"user_data" / L"test_result.json");
        SharedProgress snap;
        {
            std::lock_guard<std::mutex> lk(prog_mtx_);
            snap = prog_;
        }
        pw_json::Value v = pw_json::Value::make_object();
        v.obj["launcher_version"] = pw_json::Value::make_string(kLauncherVersion);
        v.obj["channel"] = pw_json::Value::make_string(settings_.channel);
        v.obj["manifest_version"] = pw_json::Value::make_string(has_manifest_ ? manifest_.version : "");
        v.obj["succeeded"] = pw_json::Value::make_bool(snap.job_succeeded);
        v.obj["offline"] = pw_json::Value::make_bool(snap.offline_mode);
        v.obj["not_modified_304"] = pw_json::Value::make_bool(snap.not_modified_304);
        v.obj["http_status"] = pw_json::Value::make_int(static_cast<int64_t>(snap.last_http_status));
        v.obj["has_pending_update"] = pw_json::Value::make_bool(snap.has_pending_update);
        v.obj["files_checked"] = pw_json::Value::make_int(snap.files_checked);
        v.obj["files_repaired"] = pw_json::Value::make_int(snap.files_repaired);
        v.obj["files_errors"] = pw_json::Value::make_int(snap.files_errors);
        v.obj["bytes_downloaded"] = pw_json::Value::make_int(static_cast<int64_t>(snap.session_downloaded_bytes));
        v.obj["resumed_from_range"] = pw_json::Value::make_bool(snap.resumed_from_range);
        v.obj["self_update_done"] = pw_json::Value::make_bool(snap.self_update_done);
        v.obj["after_self_update_cleaned_old"] = pw_json::Value::make_bool(after_self_update_cleaned_old_);
        v.obj["test_min_passed"] = pw_json::Value::make_bool(test_min_passed_);
        v.obj["test_pause_resumed"] = pw_json::Value::make_bool(test_pause_resumed_);
        v.obj["started_in_tray"] = pw_json::Value::make_bool(hidden_to_tray_);
        v.obj["tray_icon_active"] = pw_json::Value::make_bool(tray_added_);
        v.obj["window_visible"] = pw_json::Value::make_bool(hwnd_ ? (IsWindowVisible(hwnd_) != FALSE) : false);
        v.obj["autostart_enabled"] = pw_json::Value::make_bool(is_windows_autostart_enabled());
        v.obj["news_count"] = pw_json::Value::make_int(static_cast<int64_t>(snap.news.size()));
        v.obj["status_text"] = pw_json::Value::make_string(wide_u8(snap.status_text));
        v.obj["detail_text"] = pw_json::Value::make_string(wide_u8(snap.detail_text));
        v.obj["verify_report"] = pw_json::Value::make_string(wide_u8(snap.verify_report));
        v.obj["error"] = pw_json::Value::make_string(snap.last_error);
        v.obj["launched_cmd"] = pw_json::Value::make_string(snap.launched_cmd);
        v.obj["dpi"] = pw_json::Value::make_int(static_cast<int64_t>(dpi_));
        v.obj["win_w"] = pw_json::Value::make_int(win_w_);
        v.obj["win_h"] = pw_json::Value::make_int(win_h_);
        write_file_atomic(out_p, pw_json::dump(v));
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
            case WM_DPICHANGED: {
                if (cli_.test_dpi_percent == 0) {
                    dpi_ = HIWORD(wp);
                    recalc_scaled_metrics();
                    create_scaled_fonts();
                    const auto *suggested = reinterpret_cast<const RECT *>(lp);
                    SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                                 win_w_, win_h_, SWP_NOZORDER | SWP_NOACTIVATE);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            case WM_SYSCOMMAND: {
                UINT cmd = static_cast<UINT>(wp & 0xFFF0u);
                if (cmd == SC_MINIMIZE) {
                    ShowWindow(hwnd, SW_MINIMIZE);
                    return 0;
                }
                if (cmd == SC_RESTORE) {
                    if (hidden_to_tray_) restore_from_tray();
                    else ShowWindow(hwnd, SW_RESTORE);
                    return 0;
                }
                if (cmd == SC_CLOSE) {
                    request_close();
                    return 0;
                }
                return DefWindowProcW(hwnd, msg, wp, lp);
            }

            case WM_TIMER:
                if (wp == kAnimTimerId) {
                    anim_tick_++;

                    // Automated screenshot capture during active download if requested
                    if (!cli_.capture_ui_path.empty() && !capture_done_) {
                        bool is_dl_stage = false;
                        {
                            std::lock_guard<std::mutex> lk(prog_mtx_);
                            is_dl_stage = (prog_.stage == PipelineStage::Download && prog_.downloaded_bytes >= 65536 && prog_.speed_bps > 10.0);
                        }
                        if (cli_.capture_view == "downloading" && is_dl_stage) {
                            capture_done_ = true;
                            capture_window_to_png(cli_.capture_ui_path);
                        } else if (cli_.capture_view != "downloading" && anim_tick_ >= 6 && !worker_running_.load()) {
                            capture_done_ = true;
                            capture_window_to_png(cli_.capture_ui_path);
                            if (!cli_.auto_sync_exit && !cli_.verify_files_on_start && !cli_.check_updates_exit) {
                                write_test_result_json();
                                DestroyWindow(hwnd);
                                return 0;
                            }
                        }
                    }

                    // Automated minimize + tray + pause/resume verification during active download
                    if (cli_.test_minimize_tray && !test_min_triggered_ && worker_running_.load() && anim_tick_ >= 4) {
                        bool downloading = false;
                        {
                            std::lock_guard<std::mutex> lk(prog_mtx_);
                            downloading = (prog_.stage == PipelineStage::Download && prog_.downloaded_bytes > 0);
                        }
                        if (downloading) {
                            test_min_triggered_ = true;
                            ShowWindow(hwnd, SW_MINIMIZE);
                            bool is_iconic = (IsIconic(hwnd) != FALSE);
                            hide_to_tray();
                            bool is_hidden = (IsWindowVisible(hwnd) == FALSE);
                            bool alive_in_tray = worker_running_.load();
                            restore_from_tray();
                            test_min_passed_ = (is_iconic && is_hidden && alive_in_tray);
                            log_line(std::string("Minimize/Tray test: iconic=") + (is_iconic ? "1" : "0") +
                                     " hidden=" + (is_hidden ? "1" : "0") +
                                     " worker_alive=" + (alive_in_tray ? "1" : "0"));
                            // Immediately trigger Pause to verify clean pause -> resume with HTTP Range
                            test_pause_triggered_ = true;
                            handle_button_click(BTN_PAUSE);
                        }
                    }
                    if (cli_.test_minimize_tray && test_pause_triggered_ && !test_pause_resumed_ && !worker_running_.load()) {
                        bool is_paused = false;
                        {
                            std::lock_guard<std::mutex> lk(prog_mtx_);
                            is_paused = (prog_.stage == PipelineStage::Paused);
                        }
                        if (is_paused) {
                            test_pause_resumed_ = true;
                            log_line("Minimize/Tray test: clean PAUSED state reached -> resuming via BTN_PAUSE");
                            handle_button_click(BTN_PAUSE);
                        }
                    }

                    sync_taskbar_and_title();
                }
                return 0;

            case WM_APP_UPDATE_UI:
                sync_taskbar_and_title();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;

            case WM_APP_JOB_DONE: {
                JobKind finished = static_cast<JobKind>(wp);
                SharedProgress snap;
                {
                    std::lock_guard<std::mutex> lk(prog_mtx_);
                    snap = prog_;
                }
                sync_taskbar_and_title();
                InvalidateRect(hwnd, nullptr, FALSE);

                // If launcher self-update spawned the new exe, close this old instance immediately!
                if (snap.self_update_done) {
                    if (!cli_.test_result_path.empty()) {
                        std::wstring orig = cli_.test_result_path;
                        cli_.test_result_path += L".stage1";
                        write_test_result_json();
                        cli_.test_result_path = orig;
                    }
                    exit_code_ = 0;
                    DestroyWindow(hwnd);
                    return 0;
                }

                // Pause during --test-minimize-tray must NOT exit the app before resume runs!
                if (cli_.test_minimize_tray && snap.stage == PipelineStage::Paused && !test_pause_resumed_) {
                    return 0;
                }

                // After self-update (or update when auto-launch enabled) finished verifying files -> launch game!
                if ((finished == JobKind::PostSelfUpdateResume || finished == JobKind::SyncAndUpdate) &&
                    snap.job_succeeded && (cli_.launch_game_flag || (settings_.auto_launch_after_update && !cli_.auto_sync_exit))) {
                    start_worker_job(JobKind::PrepareAndLaunch);
                    return 0;
                }

                // After game launched cleanly -> obey close / tray preferences
                if ((finished == JobKind::PrepareAndLaunch || finished == JobKind::SafeLaunch) && snap.job_succeeded) {
                    if (!cli_.test_result_path.empty() || cli_.auto_sync_exit || cli_.after_self_update) {
                        write_test_result_json();
                    }
                    if (cli_.no_launch || cli_.auto_sync_exit || cli_.after_self_update) {
                        exit_code_ = 0;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    if (settings_.close_on_launch) {
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    if (settings_.minimize_to_tray_on_launch) {
                        hide_to_tray();
                        return 0;
                    }
                }

                // Automated batch exit modes
                if (cli_.auto_sync_exit || cli_.verify_files_on_start || cli_.check_updates_exit ||
                    (cli_.after_self_update && finished == JobKind::PostSelfUpdateResume)) {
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
                    case kTrayCmdPause: handle_button_click(BTN_PAUSE); break;
                    case kTrayCmdCancel: handle_button_click(BTN_CANCEL); break;
                    case kTrayCmdExit: request_close(); break;
                    default: break;
                }
                return 0;

            case WM_MOUSEWHEEL: {
                if (!settings_open_ && !close_confirm_open_) {
                    int delta = GET_WHEEL_DELTA_WPARAM(wp);
                    if (delta < 0) news_scroll_++;
                    else if (delta > 0 && news_scroll_ > 0) news_scroll_--;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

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
                if (y <= S(56) && !close_confirm_open_) {
                    ReleaseCapture();
                    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    return 0;
                }
                return 0;
            }

            case WM_KEYDOWN:
                if (wp == VK_ESCAPE) {
                    if (close_confirm_open_) {
                        close_confirm_open_ = false;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (settings_open_) {
                        settings_open_ = false;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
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
                HBITMAP bmp = CreateCompatibleBitmap(hdc, win_w_, win_h_);
                HGDIOBJ old = SelectObject(mdc, bmp);
                paint_to_dc(mdc);
                BitBlt(hdc, 0, 0, win_w_, win_h_, mdc, 0, 0, SRCCOPY);
                SelectObject(mdc, old);
                DeleteObject(bmp);
                DeleteDC(mdc);
                EndPaint(hwnd, &ps);
                return 0;
            }

            default:
                if (msg_taskbar_created_ != 0 && msg == msg_taskbar_created_ && hidden_to_tray_) {
                    tray_added_ = false;
                    tray_err_logged_ = false;
                    ensure_tray_icon(L"Pixel-War — Центр запуска");
                    return 0;
                }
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
        else if (a == L"--config") o.config_override = next_val();
        else if (a == L"--manifest-url") o.manifest_url_override = wide_u8(next_val());
        else if (a == L"--channel") o.channel_override = to_lower_ascii(wide_u8(next_val()));
        else if (a == L"--capture-ui") o.capture_ui_path = next_val();
        else if (a == L"--capture-view") o.capture_view = to_lower_ascii(wide_u8(next_val()));
        else if (a == L"--test-dpi") o.test_dpi_percent = std::wcstol(next_val().c_str(), nullptr, 10);
        else if (a == L"--test-result") o.test_result_path = next_val();
        else if (a == L"--export-logs") o.export_logs_path = next_val();
        else if (a == L"--dev-allow-http") o.dev_allow_http = true;
        else if (a == L"--offline") o.force_offline = true;
        else if (a == L"--check-updates-exit") o.check_updates_exit = true;
        else if (a == L"--auto-sync-exit") o.auto_sync_exit = true;
        else if (a == L"--verify-files") o.verify_files_on_start = true;
        else if (a == L"--after-self-update") o.after_self_update = true;
        else if (a == L"--launch-game") o.launch_game_flag = true;
        else if (a == L"--no-launch") o.no_launch = true;
        else if (a == L"--no-auto-retry") o.no_auto_retry = true;
        else if (a == L"--test-minimize-tray") o.test_minimize_tray = true;
        else if (a == L"--start-minimized" || a == L"--tray") o.start_minimized_tray = true;
        else if (a == L"--reimport" || a == L"--clean-cache") o.force_reimport = true;
        else if (a == L"--version") o.print_version = true;
    }
    return o;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, LPWSTR, int) {
    enable_per_monitor_dpi_v2();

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
