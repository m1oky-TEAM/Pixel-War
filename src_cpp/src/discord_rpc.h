#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace godot {

class DiscordRpcClient : public Node {
    GDCLASS(DiscordRpcClient, Node)

private:
    struct ActivityPayload {
        bool has_activity = false;
        std::string details;
        std::string state;
        int64_t start_timestamp = 0;
        std::string large_image_key;
        std::string large_image_text;
    };

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::thread worker_;
    std::atomic<bool> stop_requested_{false};
    bool worker_started_ = false;

    bool enabled_ = false;
    std::string app_id_;
    std::string pipe_override_;
    int retry_interval_ms_ = 20000;

    ActivityPayload desired_activity_;
    uint64_t desired_rev_ = 0;
    uint64_t sent_rev_ = 0;
    bool clear_requested_ = false;
    bool reconnect_needed_ = false;
    uint64_t nonce_counter_ = 1;

    // Telemetry snapshot (guarded by mtx_)
    bool connected_ = false;
    bool handshake_ok_ = false;
    std::string active_pipe_;
    uint64_t sent_frames_ = 0;
    uint64_t reconnect_attempts_ = 0;
    std::string last_error_;

#ifdef _WIN32
    void *pipe_handle_ = nullptr; // HANDLE
    void *stop_event_ = nullptr;  // HANDLE
#else
    int sock_fd_ = -1;
#endif

    void ensure_worker_started_locked();
    void signal_stop_event();
    void worker_loop();
    bool try_connect_any(const std::string &override_path, std::string &connected_name);
    bool connect_single_pipe(const std::string &path);
    void close_pipe();
    bool write_all_raw(const uint8_t *data, size_t len, uint32_t timeout_ms, bool ignore_stop = false);
    bool read_exact_raw(uint8_t *buf, size_t len, uint32_t timeout_ms);
    bool has_incoming_bytes(bool &broken);
    bool send_frame(uint32_t opcode, const std::string &json_payload, uint32_t timeout_ms = 2000, bool ignore_stop = false);
    bool read_frame(uint32_t &out_opcode, std::string &out_payload, uint32_t timeout_ms = 2000);
    bool perform_handshake(const std::string &client_id);
    void drain_incoming_frames();
    bool send_activity_frame(const ActivityPayload &act, bool clear_only, uint32_t timeout_ms = 1500, bool ignore_stop = false);

    static std::string json_escape(const std::string &in);
    static uint32_t current_pid();

protected:
    static void _bind_methods();

public:
    DiscordRpcClient();
    ~DiscordRpcClient() override;

    void configure(const String &app_id);
    void set_enabled(bool enabled);
    void set_pipe_override(const String &pipe_path);
    void set_retry_interval_ms(int retry_ms);
    void set_activity(const String &details, const String &state, int64_t start_timestamp,
                      const String &large_image_key, const String &large_image_text);
    void clear_activity();
    void shutdown();
    Dictionary get_status() const;
};

} // namespace godot
