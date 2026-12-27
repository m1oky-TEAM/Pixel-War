#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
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
#include <vector>

namespace pw_net {

namespace fs = std::filesystem;

inline std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty()) return {};
    int wlen = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring out(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), wlen);
    return out;
}

inline std::string wide_to_utf8(const std::wstring &w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::string to_lower_ascii(std::string s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// Windows CNG hardware-accelerated SHA-256 of any file (zero external OpenSSL dependency!)
inline bool sha256_file(
    const fs::path &path,
    std::string &out_hex,
    const std::atomic<bool> *cancel_flag = nullptr,
    const std::function<void(uint64_t done, uint64_t total)> &progress_cb = nullptr
) {
    out_hex.clear();
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    uint64_t total_sz = static_cast<uint64_t>(in.tellg());
    in.seekg(0, std::ios::beg);

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    DWORD obj_len = 0, cb_data = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb_data, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return false;
    }
    std::vector<uint8_t> hash_obj(obj_len);
    if (BCryptCreateHash(hAlg, &hHash, hash_obj.data(), obj_len, nullptr, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return false;
    }

    std::vector<uint8_t> buf(256 * 1024);
    uint64_t done = 0;
    bool ok = true;
    while (in) {
        if (cancel_flag && cancel_flag->load()) {
            ok = false;
            break;
        }
        in.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(buf.size()));
        std::streamsize got = in.gcount();
        if (got > 0) {
            if (BCryptHashData(hHash, buf.data(), static_cast<ULONG>(got), 0) != 0) {
                ok = false;
                break;
            }
            done += static_cast<uint64_t>(got);
            if (progress_cb) progress_cb(done, std::max<uint64_t>(1, total_sz));
        }
    }

    uint8_t digest[32] = {};
    if (ok && BCryptFinishHash(hHash, digest, 32, 0) == 0) {
        static constexpr char kHex[] = "0123456789abcdef";
        out_hex.resize(64);
        for (int i = 0; i < 32; ++i) {
            out_hex[static_cast<size_t>(i * 2)] = kHex[(digest[i] >> 4) & 0xFu];
            out_hex[static_cast<size_t>(i * 2 + 1)] = kHex[digest[i] & 0xFu];
        }
    } else {
        ok = false;
    }

    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

struct ParsedUrl {
    bool valid = false;
    bool is_https = false;
    std::wstring host;
    INTERNET_PORT port = 80;
    std::wstring path_and_query;
};

inline ParsedUrl parse_url(const std::string &url_utf8) {
    ParsedUrl out;
    std::wstring wurl = utf8_to_wide(url_utf8);
    if (wurl.empty()) return out;
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[512] = {};
    wchar_t path_buf[2048] = {};
    wchar_t extra_buf[1024] = {};
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host_buf));
    uc.lpszUrlPath = path_buf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path_buf));
    uc.lpszExtraInfo = extra_buf;
    uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extra_buf));

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return out;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        return out;
    }
    out.valid = true;
    out.is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.host = host_buf;
    out.port = uc.nPort;
    out.path_and_query = std::wstring(path_buf) + std::wstring(extra_buf);
    if (out.path_and_query.empty()) out.path_and_query = L"/";
    return out;
}

struct HttpFetchResult {
    bool ok = false;
    bool cancelled = false;
    bool paused = false;
    DWORD status_code = 0;
    uint64_t bytes_downloaded = 0;
    uint64_t total_bytes = 0;
    bool resumed_from_range = false;
    std::string body;
    std::string error;
};

inline HttpFetchResult http_get_string(const std::string &url_utf8, DWORD timeout_ms = 8000) {
    HttpFetchResult res;
    ParsedUrl pu = parse_url(url_utf8);
    if (!pu.valid) {
        res.error = "Некорректный URL: " + url_utf8;
        return res;
    }
    HINTERNET hSess = WinHttpOpen(L"PixelWarLauncher/2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) {
        res.error = "Ошибка инициализации WinHTTP.";
        return res;
    }
    WinHttpSetTimeouts(hSess, static_cast<int>(timeout_ms), static_cast<int>(timeout_ms),
                       static_cast<int>(timeout_ms), static_cast<int>(timeout_ms));

    HINTERNET hConn = WinHttpConnect(hSess, pu.host.c_str(), pu.port, 0);
    if (!hConn) {
        WinHttpCloseHandle(hSess);
        res.error = "Не удалось подключиться к серверу.";
        return res;
    }
    DWORD flags = pu.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", pu.path_and_query.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Не удалось создать HTTP-запрос.";
        return res;
    }
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    if (!WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Нет связи с сервером обновлений (код " + std::to_string(err) + ").";
        return res;
    }

    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    res.status_code = status;
    if (status < 200 || status >= 300) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "HTTP ошибка " + std::to_string(status);
        return res;
    }

    std::vector<char> chunk(32768);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail) || avail == 0) break;
        DWORD to_read = std::min<DWORD>(avail, static_cast<DWORD>(chunk.size()));
        DWORD got = 0;
        if (!WinHttpReadData(hReq, chunk.data(), to_read, &got) || got == 0) break;
        res.body.append(chunk.data(), got);
        if (res.body.size() > 8 * 1024 * 1024) break;
    }
    res.bytes_downloaded = res.body.size();
    res.total_bytes = res.body.size();
    res.ok = true;

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return res;
}

// Download file with HTTP Range resume (.part file), live speed/ETA, Pause & Cancel!
inline HttpFetchResult http_download_file_resumable(
    const std::string &url_utf8,
    const fs::path &part_path,
    uint64_t expected_size,
    const std::atomic<bool> &pause_flag,
    const std::atomic<bool> &cancel_flag,
    const std::function<void(uint64_t done, uint64_t total, double mbps, double eta_sec)> &progress_cb
) {
    HttpFetchResult res;
    ParsedUrl pu = parse_url(url_utf8);
    if (!pu.valid) {
        res.error = "Некорректный URL загрузки: " + url_utf8;
        return res;
    }

    std::error_code ec;
    fs::create_directories(part_path.parent_path(), ec);

    uint64_t existing_bytes = 0;
    if (fs::is_regular_file(part_path, ec)) {
        existing_bytes = fs::file_size(part_path, ec);
        if (ec) existing_bytes = 0;
        if (expected_size > 0 && existing_bytes > expected_size) {
            fs::remove(part_path, ec);
            existing_bytes = 0;
        }
        if (expected_size > 0 && existing_bytes == expected_size) {
            res.ok = true;
            res.bytes_downloaded = existing_bytes;
            res.total_bytes = expected_size;
            res.resumed_from_range = true;
            if (progress_cb) progress_cb(existing_bytes, expected_size, 0.0, 0.0);
            return res;
        }
    }

    HINTERNET hSess = WinHttpOpen(L"PixelWarLauncher/2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) {
        res.error = "Ошибка инициализации WinHTTP.";
        return res;
    }
    WinHttpSetTimeouts(hSess, 10000, 12000, 15000, 30000);

    HINTERNET hConn = WinHttpConnect(hSess, pu.host.c_str(), pu.port, 0);
    if (!hConn) {
        WinHttpCloseHandle(hSess);
        res.error = "Не удалось подключиться к серверу загрузки.";
        return res;
    }
    DWORD flags = pu.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", pu.path_and_query.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Ошибка создания запроса загрузки.";
        return res;
    }
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    std::wstring extra_headers;
    if (existing_bytes > 0) {
        extra_headers = L"Range: bytes=" + std::to_wstring(existing_bytes) + L"-\r\n";
    }
    BOOL sent = WinHttpSendRequest(
        hReq,
        extra_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra_headers.c_str(),
        extra_headers.empty() ? 0 : static_cast<DWORD>(extra_headers.size()),
        WINHTTP_NO_REQUEST_DATA, 0, 0, 0
    );
    if (!sent || !WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Обрыв соединения с сервером (код " + std::to_string(err) + "). Нажмите «Повторить» для докачки.";
        return res;
    }

    DWORD status = 0, ssz = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
    res.status_code = status;

    if (status == 416 && existing_bytes > 0) {
        // Range not satisfiable -> clean partial and let caller retry from 0
        fs::remove(part_path, ec);
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Сброс устаревшего фрагмента докачки — повторите попытку.";
        return res;
    }
    if (status != 200 && status != 206) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Сервер вернул HTTP " + std::to_string(status);
        return res;
    }

    uint64_t content_len = 0;
    wchar_t cl_buf[64] = {};
    DWORD cl_bytes = sizeof(cl_buf);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                            cl_buf, &cl_bytes, WINHTTP_NO_HEADER_INDEX)) {
        content_len = std::wcstoull(cl_buf, nullptr, 10);
    }

    bool append_mode = (status == 206 && existing_bytes > 0);
    res.resumed_from_range = append_mode;
    uint64_t done = append_mode ? existing_bytes : 0;
    uint64_t total = (content_len > 0) ? (done + content_len) : expected_size;
    if (total < done) total = done;

    std::ofstream out_f;
    if (append_mode) {
        out_f.open(part_path, std::ios::binary | std::ios::app);
    } else {
        out_f.open(part_path, std::ios::binary | std::ios::trunc);
    }
    if (!out_f) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        res.error = "Не удалось открыть временный файл загрузки для записи.";
        return res;
    }

    std::vector<uint8_t> chunk(64 * 1024);
    using Clock = std::chrono::steady_clock;
    auto t_last = Clock::now();
    uint64_t bytes_since = 0;
    double ewma_mbps = 0.0;

    if (progress_cb) progress_cb(done, total, 0.0, 0.0);

    bool read_failed = false;
    for (;;) {
        if (cancel_flag.load()) {
            res.cancelled = true;
            res.error = "Загрузка отменена пользователем.";
            break;
        }
        if (pause_flag.load()) {
            // Cleanly flush and preserve .part file for HTTP Range resume!
            out_f.flush();
            res.paused = true;
            res.bytes_downloaded = done;
            res.total_bytes = total;
            break;
        }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail)) {
            read_failed = true;
            break;
        }
        if (avail == 0) break;

        DWORD to_read = std::min<DWORD>(avail, static_cast<DWORD>(chunk.size()));
        DWORD got = 0;
        if (!WinHttpReadData(hReq, chunk.data(), to_read, &got)) {
            read_failed = true;
            break;
        }
        if (got == 0) break;

        out_f.write(reinterpret_cast<const char *>(chunk.data()), static_cast<std::streamsize>(got));
        if (!out_f.good()) {
            res.error = "Ошибка записи на диск (возможно, не хватает места).";
            read_failed = true;
            break;
        }
        done += got;
        bytes_since += got;

        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - t_last).count();
        if (dt >= 0.12 || done >= total) {
            double inst_mbps = (dt > 0.001) ? (static_cast<double>(bytes_since) / (1024.0 * 1024.0) / dt) : 0.0;
            ewma_mbps = (ewma_mbps <= 0.001) ? inst_mbps : (ewma_mbps * 0.65 + inst_mbps * 0.35);
            double rem_mb = (total > done) ? (static_cast<double>(total - done) / (1024.0 * 1024.0)) : 0.0;
            double eta = (ewma_mbps > 0.01) ? (rem_mb / ewma_mbps) : 0.0;
            if (progress_cb) progress_cb(done, total, ewma_mbps, eta);
            t_last = now;
            bytes_since = 0;
        }
    }

    out_f.flush();
    out_f.close();
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);

    res.bytes_downloaded = done;
    res.total_bytes = total;

    if (res.cancelled || res.paused) {
        return res;
    }
    if (read_failed) {
        if (res.error.empty()) {
            res.error = "Обрыв загрузки (получено " + std::to_string(done / 1024) + " КБ). Нажмите «Повторить» для докачки.";
        }
        return res;
    }
    if (expected_size > 0 && done != expected_size) {
        res.error = "Файл скачан не полностью (" + std::to_string(done) + " из " + std::to_string(expected_size) + " байт). Нажмите «Повторить».";
        return res;
    }

    res.ok = true;
    if (progress_cb) progress_cb(done, std::max(total, done), ewma_mbps, 0.0);
    return res;
}

} // namespace pw_net
