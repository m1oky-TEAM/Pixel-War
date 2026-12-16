#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

struct _ENetHost;
struct _ENetPeer;

namespace godot {

struct QueuedNetPacket {
    int peer_id = 0;
    uint8_t type = 0;
    std::vector<uint8_t> data;
};

class PixelWarNet : public Node {
    GDCLASS(PixelWarNet, Node)

private:
    static bool enet_global_init;
    _ENetHost *host = nullptr;
    _ENetPeer *server_peer = nullptr;
    bool hosting = false;
    bool connected = false;
    bool connecting = false;
    int next_peer_id = 1;
    std::string status_text = "Offline";

    std::unordered_map<int, _ENetPeer *> peers_by_id;
    std::unordered_map<_ENetPeer *, int> ids_by_peer;
    std::deque<QueuedNetPacket> incoming_queue;

    void send_packet_to_peer(_ENetPeer *peer, uint8_t pkt_type, const PackedByteArray &payload,
                             uint8_t channel, bool reliable);

protected:
    static void _bind_methods();

public:
    PixelWarNet();
    ~PixelWarNet() override;

    bool start_server(const String &bind_ip, int port, int max_clients);
    bool connect_to_host(const String &host_ip, int port);
    void disconnect_peer(int peer_id, int reason_code = 0);
    void disconnect_all();
    void poll_network();

    void send_command_to_server(const PackedByteArray &payload);
    void broadcast_state_delta(const PackedByteArray &delta_bytes);
    void send_full_snapshot_to_peer(int peer_id, const PackedByteArray &snapshot_bytes);
    void broadcast_full_snapshot(const PackedByteArray &snapshot_bytes);
    void request_full_snapshot();

    void send_lobby_packet_to_server(int pkt_type, const PackedByteArray &payload);
    void broadcast_lobby_packet(int pkt_type, const PackedByteArray &payload);
    void send_lobby_packet_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload);

    // Low-latency unreliable channel (Ch 3) for live co-op cursor & selection box sync
    void send_unreliable_to_server(int pkt_type, const PackedByteArray &payload);
    void broadcast_unreliable(int pkt_type, const PackedByteArray &payload, int exclude_peer_id = -1);
    void send_unreliable_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload);

    Array pop_received_packets();

    bool is_server_running() const { return hosting && host != nullptr; }
    bool is_client_connected() const { return !hosting && connected && server_peer != nullptr; }
    bool is_client_connecting() const { return !hosting && connecting && !connected && server_peer != nullptr; }
    int get_peer_count() const { return static_cast<int>(peers_by_id.size()); }
    int get_ping_ms() const;
    int get_peer_ping_ms(int peer_id) const;
    Array get_connected_peers() const;
    String get_connection_status() const { return String::utf8(status_text.c_str()); }
};

} // namespace godot
