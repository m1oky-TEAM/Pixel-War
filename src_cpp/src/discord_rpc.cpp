#include "discord_rpc.h"

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace godot {

namespace {

constexpr uint32_t kOpHandshake = 0u;
constexpr uint32_t kOpFrame     = 1u;
constexpr uint32_t kOpClose     = 2u;
constexpr uint32_t kOpPing      = 3u;
constexpr uint32_t kOpPong      = 4u;
constexpr uint32_t kMaxFrameLen = 65536u;

inline void encode_le32(uint8_t *dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline uint32_t decode_le32(const uint8_t *src) {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
}

inline std::string trim_ascii(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

} // namespace

DiscordRpcClient::DiscordRpcClient() {
#ifdef _WIN32
    stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#endif
}

DiscordRpcClient::~DiscordRpcClient() {
    shutdown();
#ifdef _WIN32
    if (stop_event_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(stop_event_));
        stop_event_ = nullptr;
    }
#endif
}

void DiscordRpcClient::_bind_methods() {
    ClassDB::bind_method(D_METHOD("configure", "app_id"), &DiscordRpcClient::configure);
    ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DiscordRpcClient::set_enabled);
    ClassDB::bind_method(D_METHOD("set_pipe_override", "pipe_path"), &DiscordRpcClient::set_pipe_override);
    ClassDB::bind_method(D_METHOD("set_retry_interval_ms", "retry_ms"), &DiscordRpcClient::set_retry_interval_ms);
    ClassDB::bind_method(
        D_METHOD("set_activity", "details", "state", "start_timestamp", "large_image_key", "large_image_text"),
        &DiscordRpcClient::set_activity);
    ClassDB::bind_method(D_METHOD("clear_activity"), &DiscordRpcClient::clear_activity);
    ClassDB::bind_method(D_METHOD("shutdown"), &DiscordRpcClient::shutdown);
    ClassDB::bind_method(D_METHOD("get_status"), &DiscordRpcClient::get_status);
}

uint32_t DiscordRpcClient::current_pid() {
#ifdef _WIN32
    return static_cast<uint32_t>(GetCurrentProcessId());
#else
    return static_cast<uint32_t>(getpid());
#endif
}

std::string DiscordRpcClient::json_escape(const std::string &in) {
    std::string out;
    out.reserve(in.size() + 16);
    for (unsigned char c : in) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

void DiscordRpcClient::signal_stop_event() {
#ifdef _WIN32
    if (stop_event_ != nullptr) {
        SetEvent(static_cast<HANDLE>(stop_event_));
    }
#endif
}

void DiscordRpcClient::ensure_worker_started_locked() {
    if (worker_started_) return;
    stop_requested_.store(false);
#ifdef _WIN32
    if (stop_event_ != nullptr) {
        ResetEvent(static_cast<HANDLE>(stop_event_));
    }
#endif
    worker_started_ = true;
    worker_ = std::thread(&DiscordRpcClient::worker_loop, this);
}

void DiscordRpcClient::configure(const String &app_id) {
    std::string cleaned = trim_ascii(std::string(app_id.utf8().get_data()));
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (cleaned != app_id_) {
            app_id_ = std::move(cleaned);
            reconnect_needed_ = true;
            if (!app_id_.empty() && enabled_) {
                ensure_worker_started_locked();
            }
        }
    }
    cv_.notify_one();
}

void DiscordRpcClient::set_enabled(bool enabled) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (!enabled_) {
            clear_requested_ = true;
        } else if (!app_id_.empty()) {
            ensure_worker_started_locked();
        }
    }
    cv_.notify_one();
}

void DiscordRpcClient::set_pipe_override(const String &pipe_path) {
    std::string cleaned = trim_ascii(std::string(pipe_path.utf8().get_data()));
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (cleaned != pipe_override_) {
            pipe_override_ = std::move(cleaned);
            reconnect_needed_ = true;
        }
    }
    cv_.notify_one();
}

void DiscordRpcClient::set_retry_interval_ms(int retry_ms) {
    std::lock_guard<std::mutex> lk(mtx_);
    retry_interval_ms_ = std::clamp(retry_ms, 200, 120000);
}

void DiscordRpcClient::set_activity(const String &details, const String &state, int64_t start_timestamp,
                                    const String &large_image_key, const String &large_image_text) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        desired_activity_.has_activity = true;
        desired_activity_.details = std::string(details.utf8().get_data());
        desired_activity_.state = std::string(state.utf8().get_data());
        desired_activity_.start_timestamp = std::max<int64_t>(0, start_timestamp);
        desired_activity_.large_image_key = std::string(large_image_key.utf8().get_data());
        desired_activity_.large_image_text = std::string(large_image_text.utf8().get_data());
        clear_requested_ = false;
        desired_rev_++;
        if (enabled_ && !app_id_.empty()) {
            ensure_worker_started_locked();
        }
    }
    cv_.notify_one();
}

void DiscordRpcClient::clear_activity() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        desired_activity_.has_activity = false;
        clear_requested_ = true;
        desired_rev_++;
    }
    cv_.notify_one();
}

void DiscordRpcClient::shutdown() {
    std::thread to_join;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!worker_started_) {
            close_pipe();
            return;
        }
        stop_requested_.store(true);
        clear_requested_ = true;
        enabled_ = false;
        to_join = std::move(worker_);
        worker_started_ = false;
    }
    signal_stop_event();
    cv_.notify_all();
    if (to_join.joinable()) {
        to_join.join();
    }
}

Dictionary DiscordRpcClient::get_status() const {
    Dictionary d;
    std::lock_guard<std::mutex> lk(mtx_);
    d["connected"] = connected_;
    d["handshake_ok"] = handshake_ok_;
    d["enabled"] = enabled_;
    d["app_id_configured"] = !app_id_.empty();
    d["active_pipe"] = String::utf8(active_pipe_.c_str());
    d["sent_frames"] = static_cast<int64_t>(sent_frames_);
    d["reconnect_attempts"] = static_cast<int64_t>(reconnect_attempts_);
    d["last_error"] = String::utf8(last_error_.c_str());
    return d;
}

// ============================================================================
// Platform Pipe / Unix Socket Transport (Strictly Non-Blocking / Cancellable)
// ============================================================================
void DiscordRpcClient::close_pipe() {
#ifdef _WIN32
    if (pipe_handle_ != nullptr) {
        CancelIoEx(static_cast<HANDLE>(pipe_handle_), nullptr);
        CloseHandle(static_cast<HANDLE>(pipe_handle_));
        pipe_handle_ = nullptr;
    }
#else
    if (sock_fd_ >= 0) {
        ::close(sock_fd_);
        sock_fd_ = -1;
    }
#endif
}

bool DiscordRpcClient::connect_single_pipe(const std::string &path) {
    close_pipe();
#ifdef _WIN32
    int wlen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (wlen <= 0) return false;
    std::wstring wpath(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wlen);

    HANDLE h = CreateFileW(
        wpath.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    pipe_handle_ = static_cast<void *>(h);
    return true;
#else
    if (path.size() >= sizeof(sockaddr_un::sun_path)) return false;
    int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        if (errno != EINPROGRESS) {
            ::close(fd);
            return false;
        }
        pollfd pfd{fd, POLLOUT, 0};
        if (::poll(&pfd, 1, 500) <= 0) {
            ::close(fd);
            return false;
        }
        int so_err = 0;
        socklen_t so_len = sizeof(so_err);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &so_len) != 0 || so_err != 0) {
            ::close(fd);
            return false;
        }
    }
    sock_fd_ = fd;
    return true;
#endif
}

bool DiscordRpcClient::try_connect_any(const std::string &override_path, std::string &connected_name) {
    if (!override_path.empty()) {
        if (connect_single_pipe(override_path)) {
            connected_name = override_path;
            return true;
        }
        return false;
    }
#ifdef _WIN32
    for (int i = 0; i < 10; ++i) {
        if (stop_requested_.load()) return false;
        std::string p = "\\\\.\\pipe\\discord-ipc-" + std::to_string(i);
        if (connect_single_pipe(p)) {
            connected_name = p;
            return true;
        }
    }
    return false;
#else
    std::vector<std::string> bases;
    auto push_env = [&](const char *k) {
        const char *v = std::getenv(k);
        if (v && v[0] != '\0') bases.emplace_back(v);
    };
    push_env("XDG_RUNTIME_DIR");
    push_env("TMPDIR");
    push_env("TMP");
    push_env("TEMP");
    bases.emplace_back("/tmp");

    for (const std::string &b : bases) {
        for (int i = 0; i < 10; ++i) {
            if (stop_requested_.load()) return false;
            std::string p = b + "/discord-ipc-" + std::to_string(i);
            if (connect_single_pipe(p)) {
                connected_name = p;
                return true;
            }
            std::string fp = b + "/app/com.discordapp.Discord/discord-ipc-" + std::to_string(i);
            if (connect_single_pipe(fp)) {
                connected_name = fp;
                return true;
            }
        }
    }
    return false;
#endif
}

bool DiscordRpcClient::write_all_raw(const uint8_t *data, size_t len, uint32_t timeout_ms, bool ignore_stop) {
#ifdef _WIN32
    if (pipe_handle_ == nullptr) return false;
    HANDLE h = static_cast<HANDLE>(pipe_handle_);
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;

    size_t off = 0;
    bool ok = true;
    while (off < len) {
        ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD written = 0;
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(len - off, 32768u));
        BOOL res = WriteFile(h, data + off, chunk, &written, &ov);
        if (!res) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                ok = false;
                break;
            }
            HANDLE waits[2] = {ev, static_cast<HANDLE>(stop_event_)};
            DWORD cnt = (!ignore_stop && stop_event_ != nullptr) ? 2u : 1u;
            DWORD wr = WaitForMultipleObjects(cnt, waits, FALSE, timeout_ms);
            if (wr != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                DWORD dummy = 0;
                GetOverlappedResult(h, &ov, &dummy, TRUE);
                ok = false;
                break;
            }
            if (!GetOverlappedResult(h, &ov, &written, FALSE)) {
                ok = false;
                break;
            }
        }
        if (written == 0) {
            ok = false;
            break;
        }
        off += static_cast<size_t>(written);
    }
    CloseHandle(ev);
    return ok;
#else
    if (sock_fd_ < 0) return false;
    size_t off = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (off < len) {
        if (!ignore_stop && stop_requested_.load()) return false;
        ssize_t n = ::send(sock_fd_, data + off, len - off, MSG_NOSIGNAL);
        if (n > 0) {
            off += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return false;
            int rem = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
            pollfd pfd{sock_fd_, POLLOUT, 0};
            if (::poll(&pfd, 1, std::min(rem, 100)) <= 0) continue;
            continue;
        }
        return false;
    }
    return true;
#endif
}

bool DiscordRpcClient::read_exact_raw(uint8_t *buf, size_t len, uint32_t timeout_ms) {
#ifdef _WIN32
    if (pipe_handle_ == nullptr) return false;
    HANDLE h = static_cast<HANDLE>(pipe_handle_);
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;

    size_t off = 0;
    bool ok = true;
    while (off < len) {
        ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD got = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(len - off, 32768u));
        BOOL res = ReadFile(h, buf + off, want, &got, &ov);
        if (!res) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                ok = false;
                break;
            }
            HANDLE waits[2] = {ev, static_cast<HANDLE>(stop_event_)};
            DWORD cnt = (stop_event_ != nullptr) ? 2u : 1u;
            DWORD wr = WaitForMultipleObjects(cnt, waits, FALSE, timeout_ms);
            if (wr != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                DWORD dummy = 0;
                GetOverlappedResult(h, &ov, &dummy, TRUE);
                ok = false;
                break;
            }
            if (!GetOverlappedResult(h, &ov, &got, FALSE)) {
                ok = false;
                break;
            }
        }
        if (got == 0) {
            ok = false;
            break;
        }
        off += static_cast<size_t>(got);
    }
    CloseHandle(ev);
    return ok;
#else
    if (sock_fd_ < 0) return false;
    size_t off = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (off < len) {
        if (stop_requested_.load()) return false;
        ssize_t n = ::recv(sock_fd_, buf + off, len - off, 0);
        if (n > 0) {
            off += static_cast<size_t>(n);
            continue;
        }
        if (n == 0) return false;
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return false;
            int rem = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
            pollfd pfd{sock_fd_, POLLIN, 0};
            if (::poll(&pfd, 1, std::min(rem, 100)) <= 0) continue;
            continue;
        }
        return false;
    }
    return true;
#endif
}

bool DiscordRpcClient::has_incoming_bytes(bool &broken) {
    broken = false;
#ifdef _WIN32
    if (pipe_handle_ == nullptr) {
        broken = true;
        return false;
    }
    DWORD avail = 0;
    if (!PeekNamedPipe(static_cast<HANDLE>(pipe_handle_), nullptr, 0, nullptr, &avail, nullptr)) {
        broken = true;
        return false;
    }
    return avail >= 8u;
#else
    if (sock_fd_ < 0) {
        broken = true;
        return false;
    }
    pollfd pfd{sock_fd_, POLLIN, 0};
    int pr = ::poll(&pfd, 1, 0);
    if (pr < 0) {
        broken = true;
        return false;
    }
    if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
        if ((pfd.revents & POLLIN) == 0) {
            broken = true;
            return false;
        }
    }
    return (pfd.revents & POLLIN) != 0;
#endif
}

bool DiscordRpcClient::send_frame(uint32_t opcode, const std::string &json_payload, uint32_t timeout_ms, bool ignore_stop) {
    if (json_payload.size() > kMaxFrameLen) return false;
    std::vector<uint8_t> pkt(8u + json_payload.size());
    encode_le32(pkt.data(), opcode);
    encode_le32(pkt.data() + 4, static_cast<uint32_t>(json_payload.size()));
    if (!json_payload.empty()) {
        std::memcpy(pkt.data() + 8, json_payload.data(), json_payload.size());
    }
    if (!write_all_raw(pkt.data(), pkt.size(), timeout_ms, ignore_stop)) {
        return false;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    sent_frames_++;
    return true;
}

bool DiscordRpcClient::read_frame(uint32_t &out_opcode, std::string &out_payload, uint32_t timeout_ms) {
    uint8_t hdr[8] = {};
    if (!read_exact_raw(hdr, 8u, timeout_ms)) return false;
    out_opcode = decode_le32(hdr);
    uint32_t len = decode_le32(hdr + 4);
    if (len > kMaxFrameLen) return false;
    out_payload.resize(len);
    if (len > 0) {
        if (!read_exact_raw(reinterpret_cast<uint8_t *>(out_payload.data()), len, timeout_ms)) {
            return false;
        }
    }
    return true;
}

bool DiscordRpcClient::perform_handshake(const std::string &client_id) {
    std::string hs = "{\"v\":1,\"client_id\":\"" + json_escape(client_id) + "\"}";
    if (!send_frame(kOpHandshake, hs, 1500)) {
        return false;
    }
    uint32_t op = 0;
    std::string resp;
    if (!read_frame(op, resp, 2000)) {
        return false;
    }
    if (op == kOpClose) {
        return false;
    }
    if (op == kOpPing) {
        send_frame(kOpPong, resp, 1000);
        if (!read_frame(op, resp, 2000)) return false;
    }
    return (op == kOpFrame);
}

void DiscordRpcClient::drain_incoming_frames() {
    for (int iter = 0; iter < 8; ++iter) {
        bool broken = false;
        if (!has_incoming_bytes(broken)) {
            if (broken) {
                close_pipe();
                std::lock_guard<std::mutex> lk(mtx_);
                connected_ = false;
                handshake_ok_ = false;
                active_pipe_.clear();
            }
            return;
        }
        uint32_t op = 0;
        std::string payload;
        if (!read_frame(op, payload, 500)) {
            close_pipe();
            std::lock_guard<std::mutex> lk(mtx_);
            connected_ = false;
            handshake_ok_ = false;
            active_pipe_.clear();
            return;
        }
        if (op == kOpPing) {
            if (!send_frame(kOpPong, payload, 500)) {
                close_pipe();
                std::lock_guard<std::mutex> lk(mtx_);
                connected_ = false;
                handshake_ok_ = false;
                active_pipe_.clear();
                return;
            }
        } else if (op == kOpClose) {
            close_pipe();
            std::lock_guard<std::mutex> lk(mtx_);
            connected_ = false;
            handshake_ok_ = false;
            active_pipe_.clear();
            return;
        }
    }
}

bool DiscordRpcClient::send_activity_frame(const ActivityPayload &act, bool clear_only, uint32_t timeout_ms, bool ignore_stop) {
    uint64_t nonce = nonce_counter_++;
    std::string json = "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(current_pid());
    if (clear_only || !act.has_activity) {
        json += ",\"activity\":null";
    } else {
        json += ",\"activity\":{";
        bool need_comma = false;
        if (!act.details.empty()) {
            json += "\"details\":\"" + json_escape(act.details) + "\"";
            need_comma = true;
        }
        if (!act.state.empty()) {
            if (need_comma) json += ",";
            json += "\"state\":\"" + json_escape(act.state) + "\"";
            need_comma = true;
        }
        if (act.start_timestamp > 0) {
            if (need_comma) json += ",";
            json += "\"timestamps\":{\"start\":" + std::to_string(act.start_timestamp) + "}";
            need_comma = true;
        }
        if (!act.large_image_key.empty()) {
            if (need_comma) json += ",";
            json += "\"assets\":{\"large_image\":\"" + json_escape(act.large_image_key) + "\"";
            if (!act.large_image_text.empty()) {
                json += ",\"large_text\":\"" + json_escape(act.large_image_text) + "\"";
            }
            json += "}";
        }
        json += "}";
    }
    json += "},\"nonce\":\"pw-" + std::to_string(nonce) + "\"}";
    return send_frame(kOpFrame, json, timeout_ms, ignore_stop);
}

void DiscordRpcClient::worker_loop() {
    auto next_connect_at = std::chrono::steady_clock::now();

    while (!stop_requested_.load()) {
        bool enabled = false;
        std::string app_id;
        std::string pipe_override;
        int retry_ms = 20000;
        bool need_reconnect = false;
        bool need_clear = false;
        bool has_pending_update = false;
        ActivityPayload act_copy;
        uint64_t rev_copy = 0;

        {
            std::unique_lock<std::mutex> lk(mtx_);
            enabled = enabled_;
            app_id = app_id_;
            pipe_override = pipe_override_;
            retry_ms = retry_interval_ms_;
            need_reconnect = reconnect_needed_;
            need_clear = clear_requested_;
            has_pending_update = (desired_rev_ != sent_rev_);
            act_copy = desired_activity_;
            rev_copy = desired_rev_;
        }

        const bool should_be_active = enabled && !app_id.empty();

        // 1. Handle disable / empty app_id / explicit reconnect
        if (!should_be_active || need_reconnect) {
            bool was_connected = false;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                was_connected = connected_ && handshake_ok_;
                reconnect_needed_ = false;
            }
            if (was_connected) {
                send_activity_frame(ActivityPayload{}, true);
                close_pipe();
                std::lock_guard<std::mutex> lk(mtx_);
                connected_ = false;
                handshake_ok_ = false;
                active_pipe_.clear();
                clear_requested_ = false;
                sent_rev_ = 0;
            } else {
                std::lock_guard<std::mutex> lk(mtx_);
                clear_requested_ = false;
            }

            if (!should_be_active) {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_.wait_for(lk, std::chrono::milliseconds(250), [&]() {
                    return stop_requested_.load() || (enabled_ && !app_id_.empty());
                });
                continue;
            }
        }

        // 2. Connect + Handshake if disconnected
        bool is_ready = false;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            is_ready = connected_ && handshake_ok_;
        }
        if (!is_ready) {
            auto now = std::chrono::steady_clock::now();
            if (now < next_connect_at) {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_.wait_until(lk, next_connect_at, [&]() {
                    return stop_requested_.load() || !enabled_ || app_id_.empty() || reconnect_needed_;
                });
                continue;
            }

            {
                std::lock_guard<std::mutex> lk(mtx_);
                reconnect_attempts_++;
            }
            std::string found_pipe;
            if (try_connect_any(pipe_override, found_pipe)) {
                if (perform_handshake(app_id)) {
                    std::lock_guard<std::mutex> lk(mtx_);
                    connected_ = true;
                    handshake_ok_ = true;
                    active_pipe_ = found_pipe;
                    last_error_.clear();
                    sent_rev_ = 0; // Force pushing latest activity immediately after handshake!
                } else {
                    close_pipe();
                    std::lock_guard<std::mutex> lk(mtx_);
                    connected_ = false;
                    handshake_ok_ = false;
                    active_pipe_.clear();
                    last_error_ = "handshake_failed";
                    next_connect_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(retry_ms);
                }
            } else {
                std::lock_guard<std::mutex> lk(mtx_);
                connected_ = false;
                handshake_ok_ = false;
                active_pipe_.clear();
                last_error_ = "discord_not_running";
                next_connect_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(retry_ms);
            }
            continue;
        }

        // 3. Connected: drain incoming PING/CLOSE frames first
        drain_incoming_frames();
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!connected_) {
                next_connect_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(retry_ms);
                continue;
            }
            need_clear = clear_requested_;
            has_pending_update = (desired_rev_ != sent_rev_);
            act_copy = desired_activity_;
            rev_copy = desired_rev_;
        }

        // 4. Send clear or updated activity
        if (need_clear || has_pending_update) {
            bool ok = send_activity_frame(act_copy, need_clear || !act_copy.has_activity);
            if (!ok) {
                close_pipe();
                std::lock_guard<std::mutex> lk(mtx_);
                connected_ = false;
                handshake_ok_ = false;
                active_pipe_.clear();
                last_error_ = "write_failed";
                next_connect_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(retry_ms);
                continue;
            }
            std::lock_guard<std::mutex> lk(mtx_);
            sent_rev_ = rev_copy;
            clear_requested_ = false;
            // Read optional ACK/response non-blockingly on next loop
        }

        // 5. Idle wait (100ms responsiveness for PING/CLOSE, immediate wakeup on new activity/shutdown)
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait_for(lk, std::chrono::milliseconds(100), [&]() {
                return stop_requested_.load() || !enabled_ || app_id_.empty() ||
                       reconnect_needed_ || clear_requested_ || (desired_rev_ != sent_rev_);
            });
        }
    }

    // Final cleanup on shutdown: clear presence cleanly before closing pipe!
    bool was_open = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        was_open = connected_ && handshake_ok_;
    }
    if (was_open) {
        send_activity_frame(ActivityPayload{}, true, 250, true);
    }
    close_pipe();
    std::lock_guard<std::mutex> lk(mtx_);
    connected_ = false;
    handshake_ok_ = false;
    active_pipe_.clear();
}

} // namespace godot
