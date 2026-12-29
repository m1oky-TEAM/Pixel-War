#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace pw_net {

namespace fs = std::filesystem;

struct UrlParts {
    bool https = true;
    std::wstring host;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    std::wstring path;
};

struct DownloadProgress {
    uint64_t downloaded = 0;
    uint64_t total = 0;
    double speed_bps = 0.0;
    bool resumed_from_range = false;
};

struct HttpResult {
    bool ok = false;
    bool not_modified = false;
    bool network_error = false;
    bool paused = false;
    bool cancelled = false;
    bool resumed_from_range = false;
    DWORD http_status = 0;
    std::string etag;
    std::string final_url;
    std::string error;
};

inline std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

inline std::string wide_to_utf8(const std::wstring &w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring to_lower_ascii_w(std::wstring s) {
    for (wchar_t &c : s) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

inline bool is_loopback_host(const std::wstring &host) {
    std::wstring h = to_lower_ascii_w(host);
    return (h == L"127.0.0.1" || h == L"localhost" || h == L"::1" || h == L"[::1]");
}

inline bool parse_url(const std::string &url, UrlParts &out, bool allow_http_local, std::string &out_err) {
    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[512] = {};
    wchar_t path_buf[4096] = {};
    wchar_t extra_buf[2048] = {};
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host_buf));
    uc.lpszUrlPath = path_buf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path_buf));
    uc.lpszExtraInfo = extra_buf;
    uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extra_buf));

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        out_err = "Некорректный URL ресурса";
        return false;
    }
    if (uc.nScheme == INTERNET_SCHEME_HTTPS) {
        out.https = true;
    } else if (uc.nScheme == INTERNET_SCHEME_HTTP) {
        std::wstring h(uc.lpszHostName, uc.dwHostNameLength);
        if (!allow_http_local || !is_loopback_host(h)) {
            out_err = "Небезопасный протокол HTTP запрещён (требуется HTTPS)";
            return false;
        }
        out.https = false;
    } else {
        out_err = "Неподдерживаемая схема URL (требуется HTTPS)";
        return false;
    }

    out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out.port = uc.nPort;
    out.path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0) {
        out.path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (out.path.empty()) out.path = L"/";
    if (out.host.empty()) {
        out_err = "В URL отсутствует имя хоста";
        return false;
    }
    return true;
}

inline std::string resolve_redirect_url(const UrlParts &base, const std::string &location) {
    if (location.empty()) return {};
    if (location.rfind("https://", 0) == 0 || location.rfind("http://", 0) == 0) {
        return location;
    }
    std::string scheme = base.https ? "https://" : "http://";
    if (location.rfind("//", 0) == 0) {
        return scheme + location.substr(2);
    }
    std::string host = wide_to_utf8(base.host);
    bool def_port = (base.https && base.port == 443) || (!base.https && base.port == 80);
    std::string origin = scheme + host + (def_port ? "" : (":" + std::to_string(base.port)));
    if (location[0] == '/') {
        return origin + location;
    }
    std::string bp = wide_to_utf8(base.path);
    size_t sl = bp.rfind('/');
    std::string dir = (sl == std::string::npos) ? "/" : bp.substr(0, sl + 1);
    return origin + dir + location;
}

inline bool is_redirect_status(DWORD st) {
    return (st == 301 || st == 302 || st == 303 || st == 307 || st == 308);
}

class WinHttpHandle {
public:
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET h) : h_(h) {}
    ~WinHttpHandle() { reset(); }
    WinHttpHandle(const WinHttpHandle &) = delete;
    WinHttpHandle &operator=(const WinHttpHandle &) = delete;
    WinHttpHandle(WinHttpHandle &&o) noexcept : h_(o.h_) { o.h_ = nullptr; }
    WinHttpHandle &operator=(WinHttpHandle &&o) noexcept {
        if (this != &o) { reset(); h_ = o.h_; o.h_ = nullptr; }
        return *this;
    }
    void reset(HINTERNET h = nullptr) {
        if (h_) WinHttpCloseHandle(h_);
        h_ = h;
    }
    HINTERNET get() const { return h_; }
    explicit operator bool() const { return h_ != nullptr; }

private:
    HINTERNET h_ = nullptr;
};

inline bool is_winhttp_network_err(DWORD err) {
    switch (err) {
        case ERROR_WINHTTP_TIMEOUT:
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        case ERROR_WINHTTP_CANNOT_CONNECT:
        case ERROR_WINHTTP_CONNECTION_ERROR:
        case ERROR_WINHTTP_AUTO_PROXY_SERVICE_ERROR:
        case ERROR_WINHTTP_UNABLE_TO_DOWNLOAD_SCRIPT:
        case ERROR_WINHTTP_OPERATION_CANCELLED:
            return true;
        default:
            return false;
    }
}

inline std::string describe_http_status(DWORD st) {
    switch (st) {
        case 401:
        case 403:
            return "Доступ к файлу запрещён сервером (HTTP " + std::to_string(st) + ")";
        case 404:
            return "Файл или манифест не найден на сервере (HTTP 404)";
        case 429:
            return "Слишком много запросов к серверу релизов (HTTP 429). Попробуйте чуть позже";
        default:
            if (st >= 500 && st < 600) {
                return "Сервер временно недоступен (HTTP " + std::to_string(st) + ")";
            }
            return "Сервер вернул код HTTP " + std::to_string(st);
    }
}

inline std::string query_header_utf8(HINTERNET req, DWORD query_id) {
    DWORD len = 0;
    WinHttpQueryHeaders(req, query_id, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &len, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0 || len > 16384) return {};
    std::wstring buf(len / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(req, query_id, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &len, WINHTTP_NO_HEADER_INDEX)) {
        return {};
    }
    buf.resize(len / sizeof(wchar_t));
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return wide_to_utf8(buf);
}

inline bool sleep_interruptible(int ms, const std::atomic<bool> *cancel_flag) {
    int slept = 0;
    while (slept < ms) {
        if (cancel_flag && cancel_flag->load()) return false;
        int chunk = std::min(50, ms - slept);
        std::this_thread::sleep_for(std::chrono::milliseconds(chunk));
        slept += chunk;
    }
    return !(cancel_flag && cancel_flag->load());
}

inline bool sha256_file_w(const fs::path &path,
                          std::string &out_hex,
                          std::string &out_err,
                          const std::atomic<bool> *cancel_flag = nullptr,
                          const std::function<void(uint64_t, uint64_t)> &on_progress = nullptr) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        out_err = "Не удалось открыть файл для проверки SHA-256";
        return false;
    }
    std::error_code ec;
    const uint64_t total_size = fs::file_size(path, ec);

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    DWORD obj_len = 0, cb_data = 0, hash_len = 0;

    auto cleanup = [&]() {
        if (hHash) BCryptDestroyHash(hHash);
        if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    };

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        out_err = "Ошибка инициализации SHA-256 (CNG)";
        return false;
    }
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb_data, 0) != 0 ||
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(hash_len), &cb_data, 0) != 0) {
        cleanup();
        out_err = "Ошибка параметров SHA-256";
        return false;
    }

    std::vector<uint8_t> hash_obj(obj_len);
    std::vector<uint8_t> hash_val(hash_len);
    if (BCryptCreateHash(hAlg, &hHash, hash_obj.data(), obj_len, nullptr, 0, 0) != 0) {
        cleanup();
        out_err = "Не удалось создать контекст SHA-256";
        return false;
    }

    std::vector<char> buf(128 * 1024);
    uint64_t hashed = 0;
    while (f) {
        if (cancel_flag && cancel_flag->load()) {
            cleanup();
            out_err = "Отменено пользователем";
            return false;
        }
        f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::streamsize got = f.gcount();
        if (got > 0) {
            if (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(buf.data()), static_cast<ULONG>(got), 0) != 0) {
                cleanup();
                out_err = "Ошибка расчёта SHA-256";
                return false;
            }
            hashed += static_cast<uint64_t>(got);
            if (on_progress) on_progress(hashed, total_size);
        }
    }
    if (f.bad()) {
        cleanup();
        out_err = "Ошибка чтения файла при проверке SHA-256";
        return false;
    }
    if (BCryptFinishHash(hHash, hash_val.data(), hash_len, 0) != 0) {
        cleanup();
        out_err = "Ошибка финализации SHA-256";
        return false;
    }
    cleanup();

    static const char kHex[] = "0123456789abcdef";
    out_hex.clear();
    out_hex.reserve(hash_val.size() * 2);
    for (uint8_t b : hash_val) {
        out_hex.push_back(kHex[(b >> 4) & 0xFu]);
        out_hex.push_back(kHex[b & 0xFu]);
    }
    return true;
}

// Execute GET with explicit 301/302/303/307/308 redirect chain (preserving Range/ETag and HTTPS policy!)
inline bool open_get_following_redirects(HINTERNET sess,
                                         const std::string &initial_url,
                                         bool allow_http_local,
                                         const std::wstring &extra_headers,
                                         const std::atomic<bool> *cancel_flag,
                                         WinHttpHandle &out_conn,
                                         WinHttpHandle &out_req,
                                         DWORD &out_status,
                                         std::string &out_final_url,
                                         bool &out_network_err,
                                         std::string &out_err) {
    out_status = 0;
    out_network_err = false;
    std::string cur_url = initial_url;
    bool ever_https = false;

    for (int hop = 0; hop < 10; ++hop) {
        if (cancel_flag && cancel_flag->load()) {
            out_err = "Отменено";
            return false;
        }

        UrlParts u;
        if (!parse_url(cur_url, u, allow_http_local, out_err)) {
            return false;
        }
        if (ever_https && !u.https && !allow_http_local) {
            out_err = "Заблокирован редирект с HTTPS на небезопасный HTTP";
            return false;
        }
        if (u.https) ever_https = true;

        WinHttpHandle conn(WinHttpConnect(sess, u.host.c_str(), u.port, 0));
        if (!conn) {
            out_network_err = true;
            out_err = "Нет подключения к серверу обновлений";
            return false;
        }

        DWORD flags = u.https ? WINHTTP_FLAG_SECURE : 0;
        WinHttpHandle req(WinHttpOpenRequest(conn.get(), L"GET", u.path.c_str(),
                                             nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
        if (!req) {
            out_network_err = true;
            out_err = "Не удалось создать HTTP-запрос";
            return false;
        }

        DWORD redir_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir_policy, sizeof(redir_policy));

        if (!extra_headers.empty()) {
            WinHttpAddRequestHeaders(req.get(), extra_headers.c_str(),
                                     static_cast<DWORD>(extra_headers.size()), WINHTTP_ADDREQ_FLAG_ADD);
        }

        if (!WinHttpSendRequest(req.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(req.get(), nullptr)) {
            DWORD gle = GetLastError();
            out_network_err = is_winhttp_network_err(gle) || true;
            out_err = "Нет подключения к сети или сервер недоступен (код " + std::to_string(gle) + ")";
            return false;
        }

        DWORD status = 0, st_len = sizeof(status);
        WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);

        if (is_redirect_status(status)) {
            std::string loc = query_header_utf8(req.get(), WINHTTP_QUERY_LOCATION);
            if (loc.empty()) {
                out_status = status;
                out_err = "Сервер вернул редирект без заголовка Location (HTTP " + std::to_string(status) + ")";
                return false;
            }
            cur_url = resolve_redirect_url(u, loc);
            continue;
        }

        out_status = status;
        out_final_url = cur_url;
        out_conn = std::move(conn);
        out_req = std::move(req);
        return true;
    }

    out_err = "Слишком много HTTP-редиректов (более 10)";
    return false;
}

inline HttpResult http_get_string(const std::string &url,
                                  std::string &out_body,
                                  bool allow_http_local,
                                  const std::string &if_none_match = "",
                                  const std::atomic<bool> *cancel_flag = nullptr,
                                  int timeout_ms = 10000,
                                  int max_retries = 2) {
    HttpResult res;
    UrlParts check_u;
    if (!parse_url(url, check_u, allow_http_local, res.error)) {
        return res;
    }

    const int backoffs_ms[3] = {500, 1500, 3000};
    for (int attempt = 0; attempt <= max_retries; ++attempt) {
        res = HttpResult{};
        if (cancel_flag && cancel_flag->load()) {
            res.cancelled = true;
            res.error = "Отменено";
            return res;
        }

        WinHttpHandle sess(WinHttpOpen(L"PixelWarLauncher/2.1",
                                       WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0));
        if (!sess) {
            res.network_error = true;
            res.error = "Не удалось инициализировать сетевую подсистему Windows";
            return res;
        }
        WinHttpSetTimeouts(sess.get(), timeout_ms, timeout_ms, timeout_ms, timeout_ms);

        std::wstring hdrs = L"Cache-Control: no-cache\r\n";
        if (!if_none_match.empty()) {
            hdrs += L"If-None-Match: " + utf8_to_wide(if_none_match) + L"\r\n";
        }

        WinHttpHandle conn, req;
        DWORD status = 0;
        bool net_err = false;
        if (!open_get_following_redirects(sess.get(), url, allow_http_local, hdrs, cancel_flag,
                                          conn, req, status, res.final_url, net_err, res.error)) {
            res.http_status = status;
            res.network_error = net_err;
            if (net_err && attempt < max_retries && sleep_interruptible(backoffs_ms[std::min(attempt, 2)], cancel_flag)) {
                continue;
            }
            return res;
        }

        res.http_status = status;
        res.etag = query_header_utf8(req.get(), WINHTTP_QUERY_ETAG);

        if (status == 304) {
            res.ok = true;
            res.not_modified = true;
            return res;
        }
        if (status < 200 || status >= 300) {
            res.error = describe_http_status(status);
            if (status >= 500 && status < 600 && attempt < max_retries &&
                sleep_interruptible(backoffs_ms[std::min(attempt, 2)], cancel_flag)) {
                continue;
            }
            return res;
        }

        out_body.clear();
        std::vector<char> buf(64 * 1024);
        bool read_ok = true;
        for (;;) {
            if (cancel_flag && cancel_flag->load()) {
                res.cancelled = true;
                res.error = "Отменено";
                return res;
            }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req.get(), &avail)) { read_ok = false; break; }
            if (avail == 0) break;
            DWORD to_read = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
            DWORD got = 0;
            if (!WinHttpReadData(req.get(), buf.data(), to_read, &got)) { read_ok = false; break; }
            if (got == 0) break;
            out_body.append(buf.data(), got);
            if (out_body.size() > 8 * 1024 * 1024) {
                res.error = "Размер манифеста превышает допустимый предел (8 МБ)";
                return res;
            }
        }
        if (!read_ok) {
            res.network_error = true;
            res.error = "Обрыв соединения при получении манифеста";
            if (attempt < max_retries && sleep_interruptible(backoffs_ms[std::min(attempt, 2)], cancel_flag)) continue;
            return res;
        }
        res.ok = true;
        return res;
    }
    return res;
}

inline HttpResult http_download_file(const std::string &url,
                                     const fs::path &part_path,
                                     uint64_t expected_size,
                                     bool allow_http_local,
                                     std::atomic<bool> &cancel_flag,
                                     std::atomic<bool> &pause_flag,
                                     const std::function<void(const DownloadProgress &)> &on_progress,
                                     int timeout_ms = 20000,
                                     int max_retries = 2) {
    HttpResult res;
    UrlParts check_u;
    if (!parse_url(url, check_u, allow_http_local, res.error)) {
        return res;
    }

    std::error_code ec;
    fs::create_directories(part_path.parent_path(), ec);

    const int backoffs_ms[3] = {600, 1800, 3500};

    for (int attempt = 0; attempt <= max_retries; ++attempt) {
        res = HttpResult{};
        if (cancel_flag.load()) {
            res.cancelled = true;
            res.error = "Отменено";
            return res;
        }
        if (pause_flag.load()) {
            res.paused = true;
            res.error = "PAUSED";
            return res;
        }

        uint64_t existing = 0;
        if (fs::exists(part_path, ec) && fs::is_regular_file(part_path, ec)) {
            existing = fs::file_size(part_path, ec);
            if (expected_size > 0 && existing > expected_size) {
                fs::remove(part_path, ec);
                existing = 0;
            }
        }

        WinHttpHandle sess(WinHttpOpen(L"PixelWarLauncher/2.1",
                                       WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0));
        if (!sess) {
            res.network_error = true;
            res.error = "Ошибка инициализации WinHTTP";
            return res;
        }
        WinHttpSetTimeouts(sess.get(), timeout_ms, timeout_ms, timeout_ms, timeout_ms);

        std::wstring hdrs;
        if (existing > 0) {
            hdrs = L"Range: bytes=" + std::to_wstring(existing) + L"-\r\n";
        }

        WinHttpHandle conn, req;
        DWORD status = 0;
        bool net_err = false;
        if (!open_get_following_redirects(sess.get(), url, allow_http_local, hdrs, &cancel_flag,
                                          conn, req, status, res.final_url, net_err, res.error)) {
            res.http_status = status;
            res.network_error = net_err;
            if (net_err && attempt < max_retries && sleep_interruptible(backoffs_ms[std::min(attempt, 2)], &cancel_flag)) {
                continue;
            }
            return res;
        }

        res.http_status = status;

        if (status == 416 && existing > 0) {
            if (expected_size > 0 && existing == expected_size) {
                if (on_progress) on_progress(DownloadProgress{existing, expected_size, 0.0, true});
                res.ok = true;
                res.resumed_from_range = true;
                return res;
            }
            fs::remove(part_path, ec);
            if (attempt < max_retries) continue;
            res.error = "Некорректный диапазон докачки (HTTP 416)";
            return res;
        }
        if (status != 200 && status != 206) {
            res.error = describe_http_status(status);
            if (status >= 500 && status < 600 && attempt < max_retries &&
                sleep_interruptible(backoffs_ms[std::min(attempt, 2)], &cancel_flag)) {
                continue;
            }
            return res;
        }

        uint64_t content_len = 0;
        {
            wchar_t cl_buf[64] = {};
            DWORD cl_bytes = sizeof(cl_buf);
            if (WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_CONTENT_LENGTH,
                                    WINHTTP_HEADER_NAME_BY_INDEX, cl_buf, &cl_bytes, WINHTTP_NO_HEADER_INDEX)) {
                content_len = std::wcstoull(cl_buf, nullptr, 10);
            }
        }

        bool append_mode = (status == 206 && existing > 0);
        uint64_t downloaded = append_mode ? existing : 0;
        uint64_t total = expected_size;
        if (content_len > 0) {
            total = append_mode ? (existing + content_len) : content_len;
        }
        res.resumed_from_range = append_mode;

        std::ofstream out;
        if (append_mode) {
            out.open(part_path, std::ios::binary | std::ios::app);
        } else {
            out.open(part_path, std::ios::binary | std::ios::trunc);
        }
        if (!out.is_open()) {
            res.error = "Не удалось открыть временный файл загрузки для записи";
            return res;
        }

        std::vector<char> buf(128 * 1024);
        auto t_start = std::chrono::steady_clock::now();
        auto t_last_cb = t_start;
        uint64_t bytes_this_run = 0;
        bool stream_broken = false;

        if (on_progress) on_progress(DownloadProgress{downloaded, total, 0.0, append_mode});

        for (;;) {
            if (cancel_flag.load()) {
                out.close();
                res.cancelled = true;
                res.error = "Отменено пользователем";
                return res;
            }
            if (pause_flag.load()) {
                out.flush();
                out.close();
                res.paused = true;
                res.error = "PAUSED";
                return res;
            }

            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req.get(), &avail)) {
                stream_broken = true;
                res.network_error = true;
                res.error = "Потеряно соединение во время загрузки (код " + std::to_string(GetLastError()) + ")";
                break;
            }
            if (avail == 0) break;

            DWORD to_read = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
            DWORD got = 0;
            if (!WinHttpReadData(req.get(), buf.data(), to_read, &got)) {
                stream_broken = true;
                res.network_error = true;
                res.error = "Обрыв потока данных при загрузке (код " + std::to_string(GetLastError()) + ")";
                break;
            }
            if (got == 0) break;

            out.write(buf.data(), static_cast<std::streamsize>(got));
            if (!out.good()) {
                out.close();
                res.error = "Ошибка записи на диск (проверьте свободное место)";
                return res;
            }

            downloaded += got;
            bytes_this_run += got;

            auto now = std::chrono::steady_clock::now();
            double dt_cb = std::chrono::duration<double>(now - t_last_cb).count();
            if (dt_cb >= 0.08 || (total > 0 && downloaded >= total)) {
                double elapsed = std::max(0.001, std::chrono::duration<double>(now - t_start).count());
                double spd = static_cast<double>(bytes_this_run) / elapsed;
                if (on_progress) on_progress(DownloadProgress{downloaded, total, spd, append_mode});
                t_last_cb = now;
            }
        }

        out.flush();
        out.close();

        if (!stream_broken && total > 0 && downloaded < total) {
            stream_broken = true;
            res.network_error = true;
            res.error = "Соединение прервано сервером (получено " +
                        std::to_string(downloaded) + " из " + std::to_string(total) + " байт)";
        }

        if (stream_broken) {
            if (attempt < max_retries && sleep_interruptible(backoffs_ms[std::min(attempt, 2)], &cancel_flag)) {
                continue;
            }
            return res;
        }

        if (on_progress) {
            double elapsed = std::max(0.001, std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count());
            on_progress(DownloadProgress{downloaded, total > 0 ? total : downloaded,
                                         static_cast<double>(bytes_this_run) / elapsed, append_mode});
        }
        res.ok = true;
        return res;
    }

    return res;
}

} // namespace pw_net
