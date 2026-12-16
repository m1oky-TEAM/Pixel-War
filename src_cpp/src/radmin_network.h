#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace godot {

struct DiscoveredLobby {
    std::string lobby_name;
    std::string ip;
    int port = 26777;
    std::string map_mode;
    int players = 1;
    int max_players = 8;
    bool is_saved_game = false;
    bool is_radmin = false;
    std::string host_country;
    std::string version = "1.0";
    std::string host_nickname = "Хост";
    bool has_password = false;
    int ping_ms = 1;
    uint64_t last_seen_ms = 0;
};

class RadminNetworkManager : public Node {
    GDCLASS(RadminNetworkManager, Node)

private:
    bool wsa_initialized = false;
    uintptr_t beacon_sock = ~static_cast<uintptr_t>(0);
    uintptr_t default_beacon_sock = ~static_cast<uintptr_t>(0);
    uintptr_t listen_sock = ~static_cast<uintptr_t>(0);
    bool hosting_beacon = false;
    bool listening_discovery = false;

    std::string cached_radmin_ip;
    std::string cached_radmin_broadcast;
    std::string cached_lan_ip;
    std::vector<std::string> all_broadcast_addrs;
    std::vector<std::string> all_local_ips;

    std::string host_lobby_name = "Партия Pixel-War";
    int host_game_port = 26777;
    std::string host_map_mode = "Современный мир";
    int host_players_cur = 1;
    int host_players_max = 8;
    bool host_is_saved = false;
    std::string host_country_name = "Россия";
    std::string host_version = "1.0";
    std::string host_nickname = "Хост";
    bool host_has_password = false;

    uint64_t last_beacon_sent_ms = 0;
    std::unordered_map<std::string, DiscoveredLobby> discovered_lobbies;

    // Native C++20 UPnP IGD async worker state
    mutable std::mutex upnp_mtx;
    std::thread upnp_thread;
    std::atomic<bool> upnp_busy{false};
    std::string upnp_state = "idle"; // "idle", "probing", "mapped", "unavailable"
    std::string upnp_external_ip;
    std::string upnp_message = "UPnP не проверялся";
    std::string upnp_control_host;
    int upnp_control_port = 80;
    std::string upnp_control_path;
    std::string upnp_service_type;
    int upnp_mapped_port = 0;

    void ensure_wsa();
    uint64_t now_ms() const;
    std::string build_beacon_payload(uint64_t echo_probe_ts = 0) const;
    void broadcast_payload(const std::string &payload);
    void send_unicast_payload(const std::string &dst_ip, int dst_port, const std::string &payload);
    void parse_incoming_packet(const std::string &msg, const std::string &sender_ip);
    void join_upnp_thread();
    void upnp_worker_map(int port, std::string desc, std::string local_ip);

protected:
    static void _bind_methods();

public:
    RadminNetworkManager();
    ~RadminNetworkManager() override;

    Dictionary scan_network_adapters();
    void set_host_meta(const String &nickname, bool has_password);
    bool start_beacon_host(const String &lobby_name, int game_port, const String &map_mode,
                           int players_cur, int players_max, bool is_saved_game, const String &host_country);
    void update_beacon_state(int players_cur, bool is_saved_game, const String &host_country);
    void update_beacon_info(int players_cur, const String &host_country);
    void stop_beacon_host();
    bool start_discovery_listener();
    void stop_discovery_listener();
    void send_discovery_probe();
    void ping_host_ip(const String &target_ip);
    void poll_discovery();
    Array get_discovered_servers() const;

    // UPnP IGD Automatic Port Mapping (works without Radmin VPN)
    void upnp_request_port_mapping(int port, const String &description);
    void upnp_remove_port_mapping(int port);
    Dictionary get_upnp_status() const;

    // Windows Firewall helpers
    Dictionary check_windows_firewall(int game_port, int discovery_port) const;
    Dictionary setup_firewall_rules(int game_port, int discovery_port) const;
    bool ensure_firewall_silent(int game_port, int discovery_port) const;
};

} // namespace godot
