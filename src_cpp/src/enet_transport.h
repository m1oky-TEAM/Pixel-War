#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

struct _ENetHost;
struct _ENetPeer;

namespace godot {

// Strict 3-channel ENet layout (eliminates Head-of-Line blocking):
//   Ch 0 (RELIABLE):   Control, Lobby, MatchManifest, CLIENT_READY, cmd_*, SyncBeacon, critical reliable deltas
//   Ch 1 (RELIABLE):   Paced MTU-safe chunked snapshots (initial start, reconnect, forced resync, map deals)
//   Ch 2 (UNRELIABLE): Ephemeral state deltas (unit slices, battles, missiles, heartbeat, co-op cursors) with seq_id
static constexpr size_t PW_ENET_CHANNELS = 3;
static constexpr uint32_t PW_VPN_MTU = 1140;            // Safe under 1200-1280B VPN tunnel MTUs (zero IP fragmentation)
static constexpr uint32_t PW_MAX_CHUNK_PAYLOAD = 1024;  // +21B chunk hdr + ~40B ENet/UDP <= 1085B wire datagram
static constexpr uint32_t PW_MAX_UNRELIABLE_BODY = 1040;
static constexpr uint32_t PW_MAX_SNAPSHOT_BYTES = 64u * 1024u * 1024u;

// Reserved low-level transport packet IDs
static constexpr uint8_t PW_PKT_SNAPSHOT_CHUNK = 20;    // Ch 1: server -> client chunk
static constexpr uint8_t PW_PKT_SNAPSHOT_ACK = 21;      // Ch 0: client -> server progress/complete ACK
static constexpr uint8_t PW_PKT_SNAPSHOT_CORRUPT = 22;  // Internal event emitted to GDScript on CRC32 mismatch
static constexpr uint8_t PW_PKT_DELTA_UNRELIABLE = 24;  // Ch 2: server -> client sequenced unreliable delta slice
static constexpr uint8_t PW_PKT_DELTA_ACK = 25;         // Ch 2: client -> server unreliable last-received seq ACK
static constexpr uint8_t PW_PKT_CLIENT_VIEWPORT = 30;   // Ch 2: client -> server binary Viewport AoI (21B)

struct QueuedNetPacket {
    int peer_id = 0;
    uint8_t type = 0;
    uint32_t meta_u32 = 0;
    uint64_t meta_u64 = 0;
    uint32_t sync_gen = 0;
    uint32_t transfer_ms = 0;
    std::vector<uint8_t> data;
};

struct PeerSnapshotTx {
    uint32_t transfer_id = 0;
    uint32_t sync_gen = 0;
    uint32_t match_id = 0;
    uint64_t snapshot_tick = 0;
    uint64_t start_ms = 0;
    uint32_t crc32 = 0;
    uint16_t total_chunks = 0;
    uint16_t next_chunk = 0;
    uint16_t acked_chunks = 0;
    bool active = false;
    bool completed = false;
    std::vector<uint8_t> data;
};

struct SnapshotRxState {
    uint32_t transfer_id = 0;
    uint32_t sync_gen = 0;
    uint32_t min_valid_sync_gen = 0;
    uint32_t last_completed_transfer_id = 0;
    uint32_t last_completed_sync_gen = 0;
    uint32_t match_id = 0;
    uint64_t snapshot_tick = 0;
    uint64_t start_ms = 0;
    uint32_t total_size = 0;
    uint32_t received_bytes = 0;
    uint32_t expected_crc32 = 0;
    uint16_t total_chunks = 0;
    uint16_t received_chunks = 0;
    uint16_t chunks_since_ack = 0;
    bool active = false;
    std::vector<uint8_t> buffer;
    std::vector<uint8_t> received_mask;
};

struct PeerLinkState {
    bool delta_ready = false;           // True only after READY_BARRIER / RECONNECT_ACK
    uint32_t last_sent_delta_seq = 0;   // Monotonic unreliable batch seq sent to this peer
    uint32_t last_acked_delta_seq = 0;  // Last batch seq acknowledged by peer (backpressure)
    uint32_t last_rx_delta_seq = 0;     // Client-side: drop stale packets with seq <= last_rx_delta_seq
    uint64_t last_send_ms = 0;
    // Viewport AoI reported by client on Ch 2 (grid cell coordinates)
    float aoi_min_x = 0.0f;
    float aoi_min_y = 0.0f;
    float aoi_max_x = 0.0f;
    float aoi_max_y = 0.0f;
    float aoi_zoom = 1.0f;
    bool aoi_valid = false;
    bool aoi_dirty = false;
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
    uint32_t next_transfer_id = 1;
    uint32_t next_delta_seq = 1;
    std::string status_text = "Offline";

    std::unordered_map<int, _ENetPeer *> peers_by_id;
    std::unordered_map<_ENetPeer *, int> ids_by_peer;
    std::unordered_map<int, PeerSnapshotTx> snapshot_tx_by_peer;
    std::unordered_map<int, PeerLinkState> peer_links;
    SnapshotRxState snapshot_rx;
    PeerLinkState client_link;
    std::deque<QueuedNetPacket> incoming_queue;

    // 1-second rolling bandwidth, per-channel & per-frame burst telemetry
    uint64_t bw_window_start_ms = 0;
    uint64_t bw_tx_bytes_cur = 0;
    uint64_t bw_rx_bytes_cur = 0;
    uint64_t bw_ch_tx_bytes_cur[PW_ENET_CHANNELS] = {0, 0, 0};
    uint64_t bw_ch_rx_bytes_cur[PW_ENET_CHANNELS] = {0, 0, 0};
    double bw_tx_kbps = 0.0;
    double bw_rx_kbps = 0.0;
    double bw_ch_tx_kbps[PW_ENET_CHANNELS] = {0.0, 0.0, 0.0};
    double bw_ch_rx_kbps[PW_ENET_CHANNELS] = {0.0, 0.0, 0.0};
    uint32_t frame_tx_pkts_cur = 0;
    uint32_t frame_rx_pkts_cur = 0;
    uint32_t window_max_tx_pkts_frame = 0;
    uint32_t window_max_rx_pkts_frame = 0;
    uint32_t last_max_tx_pkts_frame = 0;
    uint32_t last_max_rx_pkts_frame = 0;
    uint32_t max_pkt_bytes_sent = 0;
    uint64_t dropped_stale_deltas = 0;
    uint64_t dropped_stale_snapshot_chunks = 0;
    uint64_t total_tx_packets = 0;
    uint64_t total_rx_packets = 0;
    uint64_t total_tx_bytes = 0;
    uint64_t total_rx_bytes = 0;
    uint64_t total_ch_tx_bytes[PW_ENET_CHANNELS] = {0, 0, 0};
    uint64_t total_ch_rx_bytes[PW_ENET_CHANNELS] = {0, 0, 0};

    static uint32_t compute_crc32(const uint8_t *data, size_t len);
    static uint64_t now_msec();
    void update_bandwidth_window();
    bool send_raw_to_peer(_ENetPeer *peer, const uint8_t *buf, size_t len, uint8_t channel, uint32_t enet_flags);
    void send_packet_to_peer(_ENetPeer *peer, uint8_t pkt_type, const PackedByteArray &payload,
                             uint8_t channel, bool reliable);
    void pump_snapshot_transfers();
    void handle_snapshot_chunk_rx(const uint8_t *data, size_t len);
    void handle_snapshot_ack_rx(int peer_id, const uint8_t *data, size_t len);
    void handle_unreliable_delta_rx(const uint8_t *data, size_t len);
    void handle_delta_ack_rx(int peer_id, const uint8_t *data, size_t len);
    void handle_viewport_aoi_rx(int peer_id, const uint8_t *data, size_t len);
    void purge_peer_state(int peer_id);

protected:
    static void _bind_methods();

public:
    PixelWarNet();
    ~PixelWarNet() override;

    bool start_server(const String &bind_ip, int port, int max_clients);
    bool connect_to_host(const String &host_ip, int port);
    void disconnect_peer(int peer_id, int reason_code = 0);
    void force_disconnect_peer_now(int peer_id);
    void disconnect_all();
    void poll_network();
    void flush_network();

    // Channel 0 (RELIABLE): ultra-low-latency control, commands, manifests, lobby, co-op
    void send_command_to_server(const PackedByteArray &payload);
    void send_lobby_packet_to_server(int pkt_type, const PackedByteArray &payload);
    void broadcast_lobby_packet(int pkt_type, const PackedByteArray &payload);
    void send_lobby_packet_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload);

    // Channel 1 (RELIABLE): paced MTU snapshot chunks + ordered structural state deltas & SyncBeacon
    void send_reliable_to_ready_peers(int pkt_type, const PackedByteArray &payload);
    void send_reliable_state_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload);
    int start_snapshot_transfer_to_peer(int peer_id, int match_id, int64_t snapshot_tick, const PackedByteArray &snapshot_bytes);
    int start_snapshot_transfer_to_peer_ex(int peer_id, int match_id, int64_t snapshot_tick, int sync_gen, const PackedByteArray &snapshot_bytes);
    void broadcast_snapshot_transfer(int match_id, int64_t snapshot_tick, const PackedByteArray &snapshot_bytes);
    void cancel_peer_snapshot_transfer(int peer_id);
    void reset_client_snapshot_rx();
    void set_client_min_sync_gen(int min_gen);
    bool is_peer_syncing(int peer_id) const;
    double get_peer_snapshot_progress(int peer_id) const;
    double get_client_snapshot_progress() const;
    Dictionary get_client_snapshot_info() const;

    // Legacy compatibility wrappers (routed safely through Channel 1 chunker / Channel 2)
    void broadcast_state_delta(const PackedByteArray &delta_bytes);
    void send_full_snapshot_to_peer(int peer_id, const PackedByteArray &snapshot_bytes);
    void broadcast_full_snapshot(const PackedByteArray &snapshot_bytes);
    void request_full_snapshot();

    // Channel 2 (UNRELIABLE with seq_id + backpressure): ephemeral unit slices, viewport AoI, co-op cursors
    void set_peer_delta_ready(int peer_id, bool ready);
    bool is_peer_delta_ready(int peer_id) const;
    bool can_send_delta_to_peer(int peer_id) const;
    PackedInt32Array get_delta_ready_peers() const;
    int begin_unreliable_delta_batch();
    bool send_unreliable_delta_slice_to_peer(int peer_id, int seq_id, const PackedByteArray &slice_bytes);
    bool send_unreliable_delta_slices_to_peer(int peer_id, const Array &slices);
    void broadcast_unreliable_delta_slices(const Array &slices);
    void send_viewport_aoi_to_server(float min_x, float min_y, float max_x, float max_y, float zoom);
    Array pop_updated_peer_viewports();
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
    Dictionary get_network_stats() const;
    Dictionary get_peer_network_stats(int peer_id) const;
    String get_connection_status() const { return String::utf8(status_text.c_str()); }
};

} // namespace godot
