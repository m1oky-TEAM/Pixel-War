#include "enet_transport.h"

#include <enet/enet.h>
#ifdef ERROR
#undef ERROR
#endif

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace godot {

bool PixelWarNet::enet_global_init = false;

namespace {

inline void put_u16_le(uint8_t *dst, uint16_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void put_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void put_u64_le(uint8_t *dst, uint64_t v) {
    put_u32_le(dst, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    put_u32_le(dst + 4, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}

inline uint16_t get_u16_le(const uint8_t *src) {
    return static_cast<uint16_t>(src[0]) | (static_cast<uint16_t>(src[1]) << 8);
}

inline uint32_t get_u32_le(const uint8_t *src) {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
}

inline uint64_t get_u64_le(const uint8_t *src) {
    return static_cast<uint64_t>(get_u32_le(src)) |
           (static_cast<uint64_t>(get_u32_le(src + 4)) << 32);
}

static constexpr size_t CHUNK_HDR_BYTES = 32; // after 1B pkt_type: tid(4)+gen(4)+mid(4)+tick(8)+sz(4)+crc(4)+idx(2)+tot(2) = 32B

} // namespace

uint32_t PixelWarNet::compute_crc32(const uint8_t *data, size_t len) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int j = 0; j < 8; ++j) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        init = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

uint64_t PixelWarNet::now_msec() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

PixelWarNet::PixelWarNet() {
    if (!enet_global_init) {
        if (enet_initialize() == 0) {
            enet_global_init = true;
        }
    }
    bw_window_start_ms = now_msec();
}

PixelWarNet::~PixelWarNet() {
    disconnect_all();
}

void PixelWarNet::_bind_methods() {
    ClassDB::bind_method(D_METHOD("start_server", "bind_ip", "port", "max_clients"), &PixelWarNet::start_server);
    ClassDB::bind_method(D_METHOD("connect_to_host", "host_ip", "port"), &PixelWarNet::connect_to_host);
    ClassDB::bind_method(D_METHOD("disconnect_peer", "peer_id", "reason_code"), &PixelWarNet::disconnect_peer, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("force_disconnect_peer_now", "peer_id"), &PixelWarNet::force_disconnect_peer_now);
    ClassDB::bind_method(D_METHOD("disconnect_all"), &PixelWarNet::disconnect_all);
    ClassDB::bind_method(D_METHOD("poll_network"), &PixelWarNet::poll_network);
    ClassDB::bind_method(D_METHOD("flush_network"), &PixelWarNet::flush_network);

    ClassDB::bind_method(D_METHOD("send_command_to_server", "payload"), &PixelWarNet::send_command_to_server);
    ClassDB::bind_method(D_METHOD("send_lobby_packet_to_server", "pkt_type", "payload"),
                         &PixelWarNet::send_lobby_packet_to_server);
    ClassDB::bind_method(D_METHOD("broadcast_lobby_packet", "pkt_type", "payload"),
                         &PixelWarNet::broadcast_lobby_packet);
    ClassDB::bind_method(D_METHOD("send_lobby_packet_to_peer", "peer_id", "pkt_type", "payload"),
                         &PixelWarNet::send_lobby_packet_to_peer);
    ClassDB::bind_method(D_METHOD("send_reliable_to_ready_peers", "pkt_type", "payload"),
                         &PixelWarNet::send_reliable_to_ready_peers);
    ClassDB::bind_method(D_METHOD("send_reliable_state_to_peer", "peer_id", "pkt_type", "payload"),
                         &PixelWarNet::send_reliable_state_to_peer);

    ClassDB::bind_method(D_METHOD("start_snapshot_transfer_to_peer", "peer_id", "match_id", "snapshot_tick", "snapshot_bytes"),
                         &PixelWarNet::start_snapshot_transfer_to_peer);
    ClassDB::bind_method(D_METHOD("start_snapshot_transfer_to_peer_ex", "peer_id", "match_id", "snapshot_tick", "sync_gen", "snapshot_bytes"),
                         &PixelWarNet::start_snapshot_transfer_to_peer_ex);
    ClassDB::bind_method(D_METHOD("broadcast_snapshot_transfer", "match_id", "snapshot_tick", "snapshot_bytes"),
                         &PixelWarNet::broadcast_snapshot_transfer);
    ClassDB::bind_method(D_METHOD("cancel_peer_snapshot_transfer", "peer_id"),
                         &PixelWarNet::cancel_peer_snapshot_transfer);
    ClassDB::bind_method(D_METHOD("reset_client_snapshot_rx"), &PixelWarNet::reset_client_snapshot_rx);
    ClassDB::bind_method(D_METHOD("set_client_min_sync_gen", "min_gen"), &PixelWarNet::set_client_min_sync_gen);
    ClassDB::bind_method(D_METHOD("is_peer_syncing", "peer_id"), &PixelWarNet::is_peer_syncing);
    ClassDB::bind_method(D_METHOD("get_peer_snapshot_progress", "peer_id"), &PixelWarNet::get_peer_snapshot_progress);
    ClassDB::bind_method(D_METHOD("get_client_snapshot_progress"), &PixelWarNet::get_client_snapshot_progress);
    ClassDB::bind_method(D_METHOD("get_client_snapshot_info"), &PixelWarNet::get_client_snapshot_info);

    ClassDB::bind_method(D_METHOD("broadcast_state_delta", "delta_bytes"), &PixelWarNet::broadcast_state_delta);
    ClassDB::bind_method(D_METHOD("send_full_snapshot_to_peer", "peer_id", "snapshot_bytes"),
                         &PixelWarNet::send_full_snapshot_to_peer);
    ClassDB::bind_method(D_METHOD("broadcast_full_snapshot", "snapshot_bytes"), &PixelWarNet::broadcast_full_snapshot);
    ClassDB::bind_method(D_METHOD("request_full_snapshot"), &PixelWarNet::request_full_snapshot);

    ClassDB::bind_method(D_METHOD("set_peer_delta_ready", "peer_id", "ready"), &PixelWarNet::set_peer_delta_ready);
    ClassDB::bind_method(D_METHOD("is_peer_delta_ready", "peer_id"), &PixelWarNet::is_peer_delta_ready);
    ClassDB::bind_method(D_METHOD("can_send_delta_to_peer", "peer_id"), &PixelWarNet::can_send_delta_to_peer);
    ClassDB::bind_method(D_METHOD("get_delta_ready_peers"), &PixelWarNet::get_delta_ready_peers);
    ClassDB::bind_method(D_METHOD("begin_unreliable_delta_batch"), &PixelWarNet::begin_unreliable_delta_batch);
    ClassDB::bind_method(D_METHOD("send_unreliable_delta_slice_to_peer", "peer_id", "seq_id", "slice_bytes"),
                         &PixelWarNet::send_unreliable_delta_slice_to_peer);
    ClassDB::bind_method(D_METHOD("send_unreliable_delta_slices_to_peer", "peer_id", "slices"),
                         &PixelWarNet::send_unreliable_delta_slices_to_peer);
    ClassDB::bind_method(D_METHOD("broadcast_unreliable_delta_slices", "slices"),
                         &PixelWarNet::broadcast_unreliable_delta_slices);
    ClassDB::bind_method(D_METHOD("send_viewport_aoi_to_server", "min_x", "min_y", "max_x", "max_y", "zoom"),
                         &PixelWarNet::send_viewport_aoi_to_server);
    ClassDB::bind_method(D_METHOD("pop_updated_peer_viewports"), &PixelWarNet::pop_updated_peer_viewports);
    ClassDB::bind_method(D_METHOD("send_unreliable_to_server", "pkt_type", "payload"),
                         &PixelWarNet::send_unreliable_to_server);
    ClassDB::bind_method(D_METHOD("broadcast_unreliable", "pkt_type", "payload", "exclude_peer_id"),
                         &PixelWarNet::broadcast_unreliable, DEFVAL(-1));
    ClassDB::bind_method(D_METHOD("send_unreliable_to_peer", "peer_id", "pkt_type", "payload"),
                         &PixelWarNet::send_unreliable_to_peer);

    ClassDB::bind_method(D_METHOD("pop_received_packets"), &PixelWarNet::pop_received_packets);
    ClassDB::bind_method(D_METHOD("is_server_running"), &PixelWarNet::is_server_running);
    ClassDB::bind_method(D_METHOD("is_client_connected"), &PixelWarNet::is_client_connected);
    ClassDB::bind_method(D_METHOD("is_client_connecting"), &PixelWarNet::is_client_connecting);
    ClassDB::bind_method(D_METHOD("get_peer_count"), &PixelWarNet::get_peer_count);
    ClassDB::bind_method(D_METHOD("get_ping_ms"), &PixelWarNet::get_ping_ms);
    ClassDB::bind_method(D_METHOD("get_peer_ping_ms", "peer_id"), &PixelWarNet::get_peer_ping_ms);
    ClassDB::bind_method(D_METHOD("get_connected_peers"), &PixelWarNet::get_connected_peers);
    ClassDB::bind_method(D_METHOD("get_network_stats"), &PixelWarNet::get_network_stats);
    ClassDB::bind_method(D_METHOD("get_peer_network_stats", "peer_id"), &PixelWarNet::get_peer_network_stats);
    ClassDB::bind_method(D_METHOD("get_connection_status"), &PixelWarNet::get_connection_status);
}

void PixelWarNet::update_bandwidth_window() {
    uint64_t now = now_msec();
    if (bw_window_start_ms == 0) {
        bw_window_start_ms = now;
        return;
    }
    uint64_t elapsed = now - bw_window_start_ms;
    if (elapsed >= 1000ULL) {
        double secs = static_cast<double>(elapsed) / 1000.0;
        bw_tx_kbps = (static_cast<double>(bw_tx_bytes_cur) / 1024.0) / secs;
        bw_rx_kbps = (static_cast<double>(bw_rx_bytes_cur) / 1024.0) / secs;
        bw_tx_bytes_cur = 0;
        bw_rx_bytes_cur = 0;
        for (size_t c = 0; c < PW_ENET_CHANNELS; ++c) {
            bw_ch_tx_kbps[c] = (static_cast<double>(bw_ch_tx_bytes_cur[c]) / 1024.0) / secs;
            bw_ch_rx_kbps[c] = (static_cast<double>(bw_ch_rx_bytes_cur[c]) / 1024.0) / secs;
            bw_ch_tx_bytes_cur[c] = 0;
            bw_ch_rx_bytes_cur[c] = 0;
        }
        last_max_tx_pkts_frame = window_max_tx_pkts_frame;
        last_max_rx_pkts_frame = window_max_rx_pkts_frame;
        window_max_tx_pkts_frame = 0;
        window_max_rx_pkts_frame = 0;
        bw_window_start_ms = now;
    }
}

bool PixelWarNet::start_server(const String &bind_ip, int port, int max_clients) {
    disconnect_all();
    if (!enet_global_init) return false;

    ENetAddress address{};
    std::string ip_utf8 = bind_ip.utf8().get_data();
    if (ip_utf8.empty() || ip_utf8 == "0.0.0.0" || ip_utf8 == "*") {
        address.host = ENET_HOST_ANY;
    } else {
        if (enet_address_set_host(&address, ip_utf8.c_str()) != 0) {
            address.host = ENET_HOST_ANY;
        }
    }
    address.port = static_cast<enet_uint16>(port);

    host = enet_host_create(&address, static_cast<size_t>(max_clients > 0 ? max_clients : 16), PW_ENET_CHANNELS, 0, 0);
    if (!host) {
        status_text = "Failed to bind server port";
        return false;
    }
    // Enforce VPN-safe MTU on ENet host so NO UDP datagram ever exceeds ~1140B (eliminates VPN MTU blackholes!)
    // ZSTD already compresses all binary sync/snapshot packets -> disable ENet range coder to avoid double-compression CPU overhead!
    host->mtu = PW_VPN_MTU;
    enet_socket_set_option(host->socket, ENET_SOCKOPT_RCVBUF, 2 * 1024 * 1024);
    enet_socket_set_option(host->socket, ENET_SOCKOPT_SNDBUF, 2 * 1024 * 1024);

    hosting = true;
    connected = true;
    connecting = false;
    next_peer_id = 1;
    next_transfer_id = 1;
    next_delta_seq = 1;
    max_pkt_bytes_sent = 0;
    dropped_stale_deltas = 0;
    dropped_stale_snapshot_chunks = 0;
    total_tx_packets = 0;
    total_rx_packets = 0;
    total_tx_bytes = 0;
    total_rx_bytes = 0;
    for (size_t c = 0; c < PW_ENET_CHANNELS; ++c) {
        total_ch_tx_bytes[c] = 0;
        total_ch_rx_bytes[c] = 0;
    }
    bw_window_start_ms = now_msec();
    bw_tx_bytes_cur = 0;
    bw_rx_bytes_cur = 0;
    bw_tx_kbps = 0.0;
    bw_rx_kbps = 0.0;
    for (size_t c = 0; c < PW_ENET_CHANNELS; ++c) {
        bw_ch_tx_bytes_cur[c] = 0;
        bw_ch_rx_bytes_cur[c] = 0;
        bw_ch_tx_kbps[c] = 0.0;
        bw_ch_rx_kbps[c] = 0.0;
    }
    frame_tx_pkts_cur = 0;
    frame_rx_pkts_cur = 0;
    window_max_tx_pkts_frame = 0;
    window_max_rx_pkts_frame = 0;
    last_max_tx_pkts_frame = 0;
    last_max_rx_pkts_frame = 0;
    status_text = "Hosting";
    return true;
}

bool PixelWarNet::connect_to_host(const String &host_ip, int port) {
    disconnect_all();
    if (!enet_global_init) return false;

    host = enet_host_create(nullptr, 1, PW_ENET_CHANNELS, 0, 0);
    if (!host) {
        status_text = "Failed to create client";
        return false;
    }
    host->mtu = PW_VPN_MTU;
    enet_socket_set_option(host->socket, ENET_SOCKOPT_RCVBUF, 2 * 1024 * 1024);
    enet_socket_set_option(host->socket, ENET_SOCKOPT_SNDBUF, 2 * 1024 * 1024);

    ENetAddress address{};
    std::string ip_utf8 = host_ip.utf8().get_data();
    if (enet_address_set_host(&address, ip_utf8.c_str()) != 0) {
        enet_host_destroy(host);
        host = nullptr;
        status_text = "Invalid host IP";
        return false;
    }
    address.port = static_cast<enet_uint16>(port);

    server_peer = enet_host_connect(host, &address, PW_ENET_CHANNELS, 0);
    if (!server_peer) {
        enet_host_destroy(host);
        host = nullptr;
        status_text = "Failed to initiate connect";
        return false;
    }
    server_peer->mtu = PW_VPN_MTU;
    // VPN-tuned timeouts: tolerate 3+ player Radmin VPN relay spikes & multi-client snapshot bursts without premature disconnect!
    // Note: enet_peer_throttle_configure MUST only be called AFTER ENET_EVENT_TYPE_CONNECT (ENet verifies throttle params in VERIFY_CONNECT!)
    enet_peer_timeout(server_peer, 32, 8000, 28000);
    enet_peer_ping_interval(server_peer, 400);
    enet_host_flush(host); // Immediately transmit ENet SYN

    hosting = false;
    connected = false;
    connecting = true;
    client_link = PeerLinkState{};
    reset_client_snapshot_rx();
    max_pkt_bytes_sent = 0;
    dropped_stale_deltas = 0;
    dropped_stale_snapshot_chunks = 0;
    total_tx_packets = 0;
    total_rx_packets = 0;
    total_tx_bytes = 0;
    total_rx_bytes = 0;
    for (size_t c = 0; c < PW_ENET_CHANNELS; ++c) {
        total_ch_tx_bytes[c] = 0;
        total_ch_rx_bytes[c] = 0;
    }
    bw_window_start_ms = now_msec();
    bw_tx_bytes_cur = 0;
    bw_rx_bytes_cur = 0;
    bw_tx_kbps = 0.0;
    bw_rx_kbps = 0.0;
    for (size_t c = 0; c < PW_ENET_CHANNELS; ++c) {
        bw_ch_tx_bytes_cur[c] = 0;
        bw_ch_rx_bytes_cur[c] = 0;
        bw_ch_tx_kbps[c] = 0.0;
        bw_ch_rx_kbps[c] = 0.0;
    }
    frame_tx_pkts_cur = 0;
    frame_rx_pkts_cur = 0;
    window_max_tx_pkts_frame = 0;
    window_max_rx_pkts_frame = 0;
    last_max_tx_pkts_frame = 0;
    last_max_rx_pkts_frame = 0;
    status_text = "Connecting";
    return true;
}

void PixelWarNet::purge_peer_state(int peer_id) {
    snapshot_tx_by_peer.erase(peer_id);
    peer_links.erase(peer_id);
}

void PixelWarNet::disconnect_peer(int peer_id, int reason_code) {
    if (!hosting || !host) return;
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end() && it->second) {
        purge_peer_state(peer_id);
        enet_host_flush(host);
        enet_peer_disconnect_later(it->second, static_cast<enet_uint32>(reason_code));
        enet_host_flush(host);
    }
}

void PixelWarNet::force_disconnect_peer_now(int peer_id) {
    if (!hosting || !host) return;
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end() && it->second) {
        _ENetPeer *p = it->second;
        purge_peer_state(peer_id);
        ids_by_peer.erase(p);
        peers_by_id.erase(it);
        enet_peer_disconnect_now(p, 99);
        enet_peer_reset(p);
        enet_host_flush(host);
        status_text = "Hosting (" + std::to_string(peers_by_id.size()) + ")";
    }
}

void PixelWarNet::disconnect_all() {
    if (host) {
        if (server_peer) {
            enet_peer_disconnect_now(server_peer, 0);
            server_peer = nullptr;
        }
        for (auto &kv : peers_by_id) {
            if (kv.second) {
                enet_peer_disconnect_now(kv.second, 0);
            }
        }
        enet_host_flush(host);
        enet_host_destroy(host);
        host = nullptr;
    }
    peers_by_id.clear();
    ids_by_peer.clear();
    snapshot_tx_by_peer.clear();
    peer_links.clear();
    snapshot_rx = SnapshotRxState{};
    client_link = PeerLinkState{};
    incoming_queue.clear();
    hosting = false;
    connected = false;
    connecting = false;
    status_text = "Offline";
}

void PixelWarNet::flush_network() {
    if (host) {
        enet_host_flush(host);
    }
}

bool PixelWarNet::send_raw_to_peer(_ENetPeer *peer, const uint8_t *buf, size_t len, uint8_t channel, uint32_t enet_flags) {
    if (!host || !peer || !buf || len == 0) return false;
    ENetPacket *pkt = enet_packet_create(buf, len, enet_flags);
    if (pkt) {
        if (enet_peer_send(peer, channel, pkt) == 0) {
            bw_tx_bytes_cur += len;
            total_tx_bytes += len;
            if (channel < PW_ENET_CHANNELS) {
                bw_ch_tx_bytes_cur[channel] += len;
                total_ch_tx_bytes[channel] += len;
            }
            total_tx_packets++;
            frame_tx_pkts_cur++;
            if (frame_tx_pkts_cur > window_max_tx_pkts_frame) {
                window_max_tx_pkts_frame = frame_tx_pkts_cur;
            }
            if (len > max_pkt_bytes_sent) {
                max_pkt_bytes_sent = static_cast<uint32_t>(len);
            }
            return true;
        } else {
            enet_packet_destroy(pkt);
        }
    }
    return false;
}

void PixelWarNet::send_packet_to_peer(_ENetPeer *peer, uint8_t pkt_type, const PackedByteArray &payload,
                                      uint8_t channel, bool reliable) {
    if (!host || !peer) return;
    size_t sz = static_cast<size_t>(payload.size());
    std::vector<uint8_t> framed(sz + 1);
    framed[0] = pkt_type;
    if (sz > 0) {
        std::memcpy(framed.data() + 1, payload.ptr(), sz);
    }
    uint32_t flags = reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNSEQUENCED;
    send_raw_to_peer(peer, framed.data(), framed.size(), channel, flags);
}

// =========================================================================
// CHANNEL 0 (RELIABLE): CONTROL, COMMANDS, MANIFEST, RELIABLE SMALL DELTAS
// =========================================================================

void PixelWarNet::send_command_to_server(const PackedByteArray &payload) {
    if (!hosting && connected && server_peer) {
        send_packet_to_peer(server_peer, 1, payload, 0, true);
        enet_host_flush(host); // Immediate low-latency dispatch for player commands!
    }
}

void PixelWarNet::send_lobby_packet_to_server(int pkt_type, const PackedByteArray &payload) {
    if (!hosting && connected && server_peer) {
        send_packet_to_peer(server_peer, static_cast<uint8_t>(pkt_type), payload, 0, true);
        enet_host_flush(host);
    }
}

void PixelWarNet::broadcast_lobby_packet(int pkt_type, const PackedByteArray &payload) {
    if (!hosting || !host) return;
    for (auto &kv : peers_by_id) {
        send_packet_to_peer(kv.second, static_cast<uint8_t>(pkt_type), payload, 0, true);
    }
    enet_host_flush(host);
}

void PixelWarNet::send_lobby_packet_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload) {
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end()) {
        send_packet_to_peer(it->second, static_cast<uint8_t>(pkt_type), payload, 0, true);
        enet_host_flush(host);
    }
}

void PixelWarNet::send_reliable_to_ready_peers(int pkt_type, const PackedByteArray &payload) {
    if (!hosting || !host) return;
    for (auto &kv : peers_by_id) {
        int pid = kv.first;
        if (!is_peer_delta_ready(pid) || is_peer_syncing(pid)) continue;
        // Channel 1 isolates bulk structural deltas & SyncBeacon from Channel 0 low-latency command ACKs!
        send_packet_to_peer(kv.second, static_cast<uint8_t>(pkt_type), payload, 1, true);
    }
}

void PixelWarNet::send_reliable_state_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload) {
    if (!hosting || !host) return;
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end() && it->second) {
        send_packet_to_peer(it->second, static_cast<uint8_t>(pkt_type), payload, 1, true);
    }
}

// =========================================================================
// CHANNEL 1 (RELIABLE, PACED MTU CHUNKS <= 1024B): SNAPSHOTS & RESYNC
// =========================================================================

int PixelWarNet::start_snapshot_transfer_to_peer(int peer_id, int match_id, int64_t snapshot_tick,
                                                 const PackedByteArray &snapshot_bytes) {
    return start_snapshot_transfer_to_peer_ex(peer_id, match_id, snapshot_tick, static_cast<int>(next_transfer_id), snapshot_bytes);
}

int PixelWarNet::start_snapshot_transfer_to_peer_ex(int peer_id, int match_id, int64_t snapshot_tick, int sync_gen,
                                                    const PackedByteArray &snapshot_bytes) {
    if (!hosting || !host) return 0;
    auto pit = peers_by_id.find(peer_id);
    if (pit == peers_by_id.end() || !pit->second) return 0;
    size_t sz = static_cast<size_t>(snapshot_bytes.size());
    if (sz == 0 || sz > PW_MAX_SNAPSHOT_BYTES) return 0;

    // Immediately cancel any older in-progress snapshot transfer and pause delta traffic on Channel 1!
    snapshot_tx_by_peer.erase(peer_id);
    peer_links[peer_id].delta_ready = false;

    PeerSnapshotTx tx;
    tx.transfer_id = next_transfer_id++;
    tx.sync_gen = (sync_gen > 0) ? static_cast<uint32_t>(sync_gen) : tx.transfer_id;
    tx.match_id = static_cast<uint32_t>(match_id);
    tx.snapshot_tick = static_cast<uint64_t>(std::max<int64_t>(0, snapshot_tick));
    tx.start_ms = now_msec();
    tx.data.assign(snapshot_bytes.ptr(), snapshot_bytes.ptr() + sz);
    tx.crc32 = compute_crc32(tx.data.data(), tx.data.size());
    size_t num_chunks = (sz + PW_MAX_CHUNK_PAYLOAD - 1) / PW_MAX_CHUNK_PAYLOAD;
    if (num_chunks == 0 || num_chunks > 65000) return 0;
    tx.total_chunks = static_cast<uint16_t>(num_chunks);
    tx.next_chunk = 0;
    tx.acked_chunks = 0;
    tx.active = true;
    tx.completed = false;

    uint32_t tid = tx.transfer_id;
    snapshot_tx_by_peer[peer_id] = std::move(tx);
    pump_snapshot_transfers();
    enet_host_flush(host);
    return static_cast<int>(tid);
}

void PixelWarNet::broadcast_snapshot_transfer(int match_id, int64_t snapshot_tick, const PackedByteArray &snapshot_bytes) {
    if (!hosting || !host) return;
    for (auto &kv : peers_by_id) {
        start_snapshot_transfer_to_peer(kv.first, match_id, snapshot_tick, snapshot_bytes);
    }
}

void PixelWarNet::cancel_peer_snapshot_transfer(int peer_id) {
    snapshot_tx_by_peer.erase(peer_id);
}

void PixelWarNet::reset_client_snapshot_rx() {
    uint32_t last_done = snapshot_rx.last_completed_transfer_id;
    uint32_t last_gen = snapshot_rx.last_completed_sync_gen;
    uint32_t min_gen = snapshot_rx.min_valid_sync_gen;
    snapshot_rx = SnapshotRxState{};
    snapshot_rx.last_completed_transfer_id = last_done;
    snapshot_rx.last_completed_sync_gen = last_gen;
    snapshot_rx.min_valid_sync_gen = min_gen;
}

void PixelWarNet::set_client_min_sync_gen(int min_gen) {
    if (min_gen <= 0) return;
    uint32_t mg = static_cast<uint32_t>(min_gen);
    if (mg > snapshot_rx.min_valid_sync_gen) {
        snapshot_rx.min_valid_sync_gen = mg;
    }
    // If an older transfer is currently half-received, silently discard it so the newer generation takes over cleanly!
    if (snapshot_rx.active && snapshot_rx.sync_gen < snapshot_rx.min_valid_sync_gen) {
        reset_client_snapshot_rx();
    }
}

bool PixelWarNet::is_peer_syncing(int peer_id) const {
    auto it = snapshot_tx_by_peer.find(peer_id);
    return it != snapshot_tx_by_peer.end() && it->second.active && !it->second.completed;
}

double PixelWarNet::get_peer_snapshot_progress(int peer_id) const {
    auto it = snapshot_tx_by_peer.find(peer_id);
    if (it == snapshot_tx_by_peer.end() || it->second.total_chunks == 0) return 1.0;
    if (it->second.completed) return 1.0;
    uint16_t progressed = std::max(it->second.acked_chunks, static_cast<uint16_t>(it->second.next_chunk / 2));
    return std::clamp(static_cast<double>(progressed) / static_cast<double>(it->second.total_chunks), 0.0, 1.0);
}

double PixelWarNet::get_client_snapshot_progress() const {
    if (!snapshot_rx.active || snapshot_rx.total_chunks == 0) return 0.0;
    return std::clamp(static_cast<double>(snapshot_rx.received_chunks) / static_cast<double>(snapshot_rx.total_chunks), 0.0, 1.0);
}

Dictionary PixelWarNet::get_client_snapshot_info() const {
    Dictionary d;
    d["active"] = snapshot_rx.active;
    d["sync_gen"] = static_cast<int64_t>(snapshot_rx.sync_gen);
    d["min_valid_sync_gen"] = static_cast<int64_t>(snapshot_rx.min_valid_sync_gen);
    d["transfer_id"] = static_cast<int64_t>(snapshot_rx.transfer_id);
    d["progress_pct"] = get_client_snapshot_progress() * 100.0;
    d["received_bytes"] = static_cast<int64_t>(snapshot_rx.received_bytes);
    d["total_bytes"] = static_cast<int64_t>(snapshot_rx.total_size);
    uint64_t elapsed = (snapshot_rx.active && snapshot_rx.start_ms > 0) ? (now_msec() - snapshot_rx.start_ms) : 0ULL;
    d["elapsed_ms"] = static_cast<int64_t>(elapsed);
    double kbps = (elapsed >= 25ULL)
        ? ((static_cast<double>(snapshot_rx.received_bytes) / 1024.0) / (static_cast<double>(elapsed) / 1000.0))
        : 0.0;
    d["speed_kbps"] = kbps;
    d["dropped_stale_chunks"] = static_cast<int64_t>(dropped_stale_snapshot_chunks);
    return d;
}

void PixelWarNet::pump_snapshot_transfers() {
    if (!hosting || !host || snapshot_tx_by_peer.empty()) return;

    std::vector<uint8_t> pkt_buf;
    pkt_buf.reserve(1 + CHUNK_HDR_BYTES + PW_MAX_CHUNK_PAYLOAD);

    int active_sync_peers = 0;
    for (const auto &kv : snapshot_tx_by_peer) {
        if (kv.second.active && !kv.second.completed && kv.second.next_chunk < kv.second.total_chunks) {
            active_sync_peers++;
        }
    }
    if (active_sync_peers == 0) return;

    for (auto &kv : snapshot_tx_by_peer) {
        int pid = kv.first;
        PeerSnapshotTx &tx = kv.second;
        if (!tx.active || tx.completed || tx.next_chunk >= tx.total_chunks) continue;
        auto pit = peers_by_id.find(pid);
        if (pit == peers_by_id.end() || !pit->second) continue;
        _ENetPeer *peer = pit->second;
        if (peer->state != ENET_PEER_STATE_CONNECTED) continue;

        // Congestion-aware adaptive pacing on Ch 1:
        // - Fast on clean LAN/Radmin VPN (<1% loss, <=60ms RTT) so legitimate join/save-load finishes in sub-second!
        // - Gracefully backs off under high loss / high RTT so Ch 0 commands & heartbeats never starve!
        double loss_ratio = static_cast<double>(peer->packetLoss) / static_cast<double>(ENET_PEER_PACKET_LOSS_SCALE);
        uint32_t transit_cap = 0;
        int max_chunks_this_frame = 0;
        if (loss_ratio > 0.08 || peer->roundTripTime > 300) {
            transit_cap = 12288u;
            max_chunks_this_frame = 5;
        } else if (loss_ratio > 0.03 || peer->roundTripTime > 150) {
            transit_cap = 22528u;
            max_chunks_this_frame = 10;
        } else if (loss_ratio > 0.01 || peer->roundTripTime > 65) {
            transit_cap = (active_sync_peers >= 2 ? 40960u : 57344u);
            max_chunks_this_frame = (active_sync_peers >= 2 ? 18 : 26);
        } else {
            transit_cap = (active_sync_peers >= 2 ? 65536u : 98304u);
            max_chunks_this_frame = (active_sync_peers >= 2 ? 28 : 44);
        }
        int sent_now = 0;

        while (tx.next_chunk < tx.total_chunks && sent_now < max_chunks_this_frame) {
            if (peer->reliableDataInTransit >= transit_cap) break;

            uint16_t cidx = tx.next_chunk;
            size_t offset = static_cast<size_t>(cidx) * PW_MAX_CHUNK_PAYLOAD;
            size_t chunk_len = std::min<size_t>(PW_MAX_CHUNK_PAYLOAD, tx.data.size() - offset);

            pkt_buf.resize(1 + CHUNK_HDR_BYTES + chunk_len);
            pkt_buf[0] = PW_PKT_SNAPSHOT_CHUNK;
            put_u32_le(pkt_buf.data() + 1, tx.transfer_id);
            put_u32_le(pkt_buf.data() + 5, tx.sync_gen);
            put_u32_le(pkt_buf.data() + 9, tx.match_id);
            put_u64_le(pkt_buf.data() + 13, tx.snapshot_tick);
            put_u32_le(pkt_buf.data() + 21, static_cast<uint32_t>(tx.data.size()));
            put_u32_le(pkt_buf.data() + 25, tx.crc32);
            put_u16_le(pkt_buf.data() + 29, cidx);
            put_u16_le(pkt_buf.data() + 31, tx.total_chunks);
            std::memcpy(pkt_buf.data() + 1 + CHUNK_HDR_BYTES, tx.data.data() + offset, chunk_len);

            if (!send_raw_to_peer(peer, pkt_buf.data(), pkt_buf.size(), 1, ENET_PACKET_FLAG_RELIABLE)) {
                // Never advance next_chunk on failed send (prevents permanent 99% stall!)
                break;
            }
            tx.next_chunk++;
            sent_now++;
        }
    }
}

void PixelWarNet::handle_snapshot_chunk_rx(const uint8_t *data, size_t len) {
    if (hosting || len < CHUNK_HDR_BYTES) return;
    uint32_t transfer_id = get_u32_le(data + 0);
    uint32_t sync_gen = get_u32_le(data + 4);
    uint32_t match_id = get_u32_le(data + 8);
    uint64_t snap_tick = get_u64_le(data + 12);
    uint32_t total_size = get_u32_le(data + 20);
    uint32_t expected_crc = get_u32_le(data + 24);
    uint16_t chunk_idx = get_u16_le(data + 28);
    uint16_t total_chunks = get_u16_le(data + 30);

    // Strict validation against malformed / untrusted packets
    if (total_size == 0 || total_size > PW_MAX_SNAPSHOT_BYTES || total_chunks == 0 || chunk_idx >= total_chunks) {
        return;
    }
    size_t expected_chunks = (static_cast<size_t>(total_size) + PW_MAX_CHUNK_PAYLOAD - 1) / PW_MAX_CHUNK_PAYLOAD;
    if (static_cast<size_t>(total_chunks) != expected_chunks) return;

    size_t payload_len = len - CHUNK_HDR_BYTES;
    size_t offset = static_cast<size_t>(chunk_idx) * PW_MAX_CHUNK_PAYLOAD;
    if (offset >= total_size || payload_len == 0 || offset + payload_len > total_size) return;

    // Silently drop late/stale chunks belonging to an older cancelled or completed sync_generation!
    if (sync_gen < snapshot_rx.min_valid_sync_gen ||
        sync_gen < snapshot_rx.last_completed_sync_gen ||
        transfer_id <= snapshot_rx.last_completed_transfer_id ||
        (snapshot_rx.active && (sync_gen < snapshot_rx.sync_gen ||
                                (sync_gen == snapshot_rx.sync_gen && transfer_id < snapshot_rx.transfer_id)))) {
        dropped_stale_snapshot_chunks++;
        return;
    }

    // Start new transfer if sync_gen/transfer_id changed (newer generation strictly supersedes older one!)
    if (!snapshot_rx.active || snapshot_rx.transfer_id != transfer_id || snapshot_rx.sync_gen != sync_gen) {
        snapshot_rx.transfer_id = transfer_id;
        snapshot_rx.sync_gen = sync_gen;
        if (sync_gen > snapshot_rx.min_valid_sync_gen) {
            snapshot_rx.min_valid_sync_gen = sync_gen;
        }
        snapshot_rx.match_id = match_id;
        snapshot_rx.snapshot_tick = snap_tick;
        snapshot_rx.start_ms = now_msec();
        snapshot_rx.total_size = total_size;
        snapshot_rx.received_bytes = 0;
        snapshot_rx.expected_crc32 = expected_crc;
        snapshot_rx.total_chunks = total_chunks;
        snapshot_rx.received_chunks = 0;
        snapshot_rx.chunks_since_ack = 0;
        snapshot_rx.active = true;
        snapshot_rx.buffer.assign(total_size, 0);
        snapshot_rx.received_mask.assign(total_chunks, 0);
    }

    if (snapshot_rx.received_mask[chunk_idx] == 0) {
        std::memcpy(snapshot_rx.buffer.data() + offset, data + CHUNK_HDR_BYTES, payload_len);
        snapshot_rx.received_mask[chunk_idx] = 1;
        snapshot_rx.received_chunks++;
        snapshot_rx.received_bytes += static_cast<uint32_t>(payload_len);
        snapshot_rx.chunks_since_ack++;
    }

    bool complete = (snapshot_rx.received_chunks == snapshot_rx.total_chunks);
    if (complete || snapshot_rx.chunks_since_ack >= 8) {
        snapshot_rx.chunks_since_ack = 0;
        if (server_peer) {
            uint8_t ack[14];
            ack[0] = PW_PKT_SNAPSHOT_ACK;
            put_u32_le(ack + 1, snapshot_rx.transfer_id);
            put_u32_le(ack + 5, snapshot_rx.sync_gen);
            put_u16_le(ack + 9, snapshot_rx.received_chunks);
            put_u16_le(ack + 11, snapshot_rx.total_chunks);
            ack[13] = complete ? 1u : 0u;
            send_raw_to_peer(server_peer, ack, sizeof(ack), 0, ENET_PACKET_FLAG_RELIABLE);
        }
    }

    if (complete) {
        uint32_t elapsed_ms = (snapshot_rx.start_ms > 0)
            ? static_cast<uint32_t>(std::min<uint64_t>(now_msec() - snapshot_rx.start_ms, 0xFFFFFFFFULL))
            : 0u;
        uint32_t actual_crc = compute_crc32(snapshot_rx.buffer.data(), snapshot_rx.buffer.size());
        if (actual_crc != snapshot_rx.expected_crc32) {
            QueuedNetPacket err_pkt;
            err_pkt.peer_id = 0;
            err_pkt.type = PW_PKT_SNAPSHOT_CORRUPT;
            err_pkt.meta_u32 = snapshot_rx.transfer_id;
            err_pkt.meta_u64 = snapshot_rx.snapshot_tick;
            err_pkt.sync_gen = snapshot_rx.sync_gen;
            err_pkt.transfer_ms = elapsed_ms;
            incoming_queue.push_back(std::move(err_pkt));
            reset_client_snapshot_rx();
            return;
        }
        // Emit reassembled verified snapshot as type 3 (FULL_SNAPSHOT) to GameBridge!
        snapshot_rx.last_completed_transfer_id = snapshot_rx.transfer_id;
        snapshot_rx.last_completed_sync_gen = std::max(snapshot_rx.last_completed_sync_gen, snapshot_rx.sync_gen);
        QueuedNetPacket q;
        q.peer_id = 0;
        q.type = 3;
        q.meta_u32 = snapshot_rx.match_id;
        q.meta_u64 = snapshot_rx.snapshot_tick;
        q.sync_gen = snapshot_rx.sync_gen;
        q.transfer_ms = elapsed_ms;
        q.data = std::move(snapshot_rx.buffer);
        incoming_queue.push_back(std::move(q));
        reset_client_snapshot_rx();
    }
}

void PixelWarNet::handle_snapshot_ack_rx(int peer_id, const uint8_t *data, size_t len) {
    if (!hosting || len < 13) return;
    uint32_t tid = get_u32_le(data + 0);
    uint32_t gen = get_u32_le(data + 4);
    uint16_t recvd = get_u16_le(data + 8);
    uint8_t is_complete = data[12];

    auto it = snapshot_tx_by_peer.find(peer_id);
    if (it != snapshot_tx_by_peer.end() && it->second.transfer_id == tid && it->second.sync_gen == gen) {
        it->second.acked_chunks = std::max(it->second.acked_chunks, recvd);
        if (is_complete != 0u) {
            it->second.completed = true;
            it->second.active = false;
            it->second.data.clear();
            it->second.data.shrink_to_fit();
        }
    }
}

// =========================================================================
// LEGACY WRAPPERS (SAFELY ROUTED THROUGH MTU-SAFE CHUNKER / CH 2)
// =========================================================================

void PixelWarNet::broadcast_state_delta(const PackedByteArray &delta_bytes) {
    if (!hosting || !host || peers_by_id.empty()) return;
    // Route small deltas to ready peers over Ch 0 reliable (backward compatibility for tests/callers)
    for (auto &kv : peers_by_id) {
        if (is_peer_syncing(kv.first)) continue;
        send_packet_to_peer(kv.second, 2, delta_bytes, 0, true);
    }
    enet_host_flush(host);
}

void PixelWarNet::send_full_snapshot_to_peer(int peer_id, const PackedByteArray &snapshot_bytes) {
    start_snapshot_transfer_to_peer(peer_id, 0, 0, snapshot_bytes);
}

void PixelWarNet::broadcast_full_snapshot(const PackedByteArray &snapshot_bytes) {
    broadcast_snapshot_transfer(0, 0, snapshot_bytes);
}

void PixelWarNet::request_full_snapshot() {
    if (!hosting && connected && server_peer) {
        PackedByteArray empty;
        send_packet_to_peer(server_peer, 4, empty, 0, true);
        enet_host_flush(host);
    }
}

// =========================================================================
// CHANNEL 2 (UNRELIABLE WITH SEQ_ID + BACKPRESSURE): EPHEMERAL STATE DELTAS
// =========================================================================

void PixelWarNet::set_peer_delta_ready(int peer_id, bool ready) {
    auto &lk = peer_links[peer_id];
    lk.delta_ready = ready;
    if (ready) {
        lk.last_sent_delta_seq = next_delta_seq;
        lk.last_acked_delta_seq = next_delta_seq;
        lk.last_send_ms = 0;
    }
}

bool PixelWarNet::is_peer_delta_ready(int peer_id) const {
    auto it = peer_links.find(peer_id);
    return it != peer_links.end() && it->second.delta_ready;
}

bool PixelWarNet::can_send_delta_to_peer(int peer_id) const {
    if (!hosting || !host) return false;
    auto pit = peers_by_id.find(peer_id);
    if (pit == peers_by_id.end() || !pit->second) return false;
    if (!is_peer_delta_ready(peer_id) || is_peer_syncing(peer_id)) return false;

    const _ENetPeer *peer = pit->second;
    if (peer->reliableDataInTransit > 32768u) return false;

    auto lit = peer_links.find(peer_id);
    if (lit != peer_links.end()) {
        const PeerLinkState &lk = lit->second;
        uint32_t in_flight = (lk.last_sent_delta_seq >= lk.last_acked_delta_seq)
            ? (lk.last_sent_delta_seq - lk.last_acked_delta_seq) : 0u;
        // Scale allowed in-flight batches by RTT so high-RTT VPN links (180ms+) never starve below 15-20 Hz!
        uint32_t max_in_flight = std::clamp<uint32_t>(static_cast<uint32_t>(peer->roundTripTime / 35u) + 4u, 5u, 14u);
        if (in_flight > max_in_flight) {
            uint64_t age = now_msec() - lk.last_send_ms;
            uint64_t rtt_release = std::clamp<uint64_t>(static_cast<uint64_t>(peer->roundTripTime) + 60ULL, 120ULL, 320ULL);
            if (age < rtt_release) return false;
        }
    }
    return true;
}

PackedInt32Array PixelWarNet::get_delta_ready_peers() const {
    PackedInt32Array out;
    if (!hosting || !host) return out;
    for (const auto &kv : peers_by_id) {
        int pid = kv.first;
        if (is_peer_delta_ready(pid) && !is_peer_syncing(pid)) {
            out.append(pid);
        }
    }
    return out;
}

int PixelWarNet::begin_unreliable_delta_batch() {
    uint32_t s = next_delta_seq++;
    if (next_delta_seq == 0) next_delta_seq = 1;
    return static_cast<int>(s);
}

bool PixelWarNet::send_unreliable_delta_slice_to_peer(int peer_id, int seq_id, const PackedByteArray &slice_bytes) {
    if (!hosting || !host) return false;
    auto pit = peers_by_id.find(peer_id);
    if (pit == peers_by_id.end() || !pit->second) return false;
    size_t sz = static_cast<size_t>(slice_bytes.size());
    // Hard MTU safety cap: never let an unreliable slice exceed VPN MTU or upgrade to reliable!
    if (sz == 0 || sz > PW_MAX_UNRELIABLE_BODY) return false;

    std::vector<uint8_t> framed(1 + 4 + sz);
    framed[0] = PW_PKT_DELTA_UNRELIABLE;
    put_u32_le(framed.data() + 1, static_cast<uint32_t>(seq_id));
    std::memcpy(framed.data() + 5, slice_bytes.ptr(), sz);

    send_raw_to_peer(pit->second, framed.data(), framed.size(), 2, ENET_PACKET_FLAG_UNSEQUENCED);
    auto &lk = peer_links[peer_id];
    lk.last_sent_delta_seq = static_cast<uint32_t>(seq_id);
    lk.last_send_ms = now_msec();
    return true;
}

bool PixelWarNet::send_unreliable_delta_slices_to_peer(int peer_id, const Array &slices) {
    if (!hosting || !host || slices.is_empty()) return false;
    if (!can_send_delta_to_peer(peer_id)) return false;
    int seq_id = begin_unreliable_delta_batch();
    bool any = false;
    for (int i = 0; i < slices.size(); ++i) {
        PackedByteArray sb = slices[i];
        if (sb.size() > 0 && static_cast<size_t>(sb.size()) <= PW_MAX_UNRELIABLE_BODY) {
            if (send_unreliable_delta_slice_to_peer(peer_id, seq_id, sb)) {
                any = true;
            }
        }
    }
    return any;
}

void PixelWarNet::broadcast_unreliable_delta_slices(const Array &slices) {
    if (!hosting || !host || peers_by_id.empty() || slices.is_empty()) return;
    int seq_id = begin_unreliable_delta_batch();
    for (auto &kv : peers_by_id) {
        int pid = kv.first;
        if (!can_send_delta_to_peer(pid)) continue;
        for (int i = 0; i < slices.size(); ++i) {
            PackedByteArray sb = slices[i];
            if (sb.size() > 0 && static_cast<size_t>(sb.size()) <= PW_MAX_UNRELIABLE_BODY) {
                send_unreliable_delta_slice_to_peer(pid, seq_id, sb);
            }
        }
    }
}

void PixelWarNet::send_viewport_aoi_to_server(float min_x, float min_y, float max_x, float max_y, float zoom) {
    if (hosting || !connected || !server_peer || !host) return;
    uint8_t pkt[21];
    pkt[0] = PW_PKT_CLIENT_VIEWPORT;
    std::memcpy(pkt + 1, &min_x, 4);
    std::memcpy(pkt + 5, &min_y, 4);
    std::memcpy(pkt + 9, &max_x, 4);
    std::memcpy(pkt + 13, &max_y, 4);
    std::memcpy(pkt + 17, &zoom, 4);
    send_raw_to_peer(server_peer, pkt, sizeof(pkt), 2, ENET_PACKET_FLAG_UNSEQUENCED);
}

void PixelWarNet::handle_viewport_aoi_rx(int peer_id, const uint8_t *data, size_t len) {
    if (!hosting || len < 20 || peer_id <= 0) return;
    float vals[5];
    std::memcpy(vals, data, 20);
    // Reject NaN/Inf from untrusted network packets
    for (int i = 0; i < 5; ++i) {
        if (!(vals[i] == vals[i]) || vals[i] > 1e7f || vals[i] < -1e7f) return;
    }
    auto &lk = peer_links[peer_id];
    lk.aoi_min_x = std::min(vals[0], vals[2]);
    lk.aoi_min_y = std::min(vals[1], vals[3]);
    lk.aoi_max_x = std::max(vals[0], vals[2]);
    lk.aoi_max_y = std::max(vals[1], vals[3]);
    lk.aoi_zoom = std::clamp(vals[4], 0.1f, 20.0f);
    lk.aoi_valid = true;
    lk.aoi_dirty = true;
}

Array PixelWarNet::pop_updated_peer_viewports() {
    Array out;
    if (!hosting) return out;
    for (auto &kv : peer_links) {
        PeerLinkState &lk = kv.second;
        if (lk.aoi_valid && lk.aoi_dirty) {
            lk.aoi_dirty = false;
            Dictionary d;
            d["peer_id"] = kv.first;
            d["min_x"] = lk.aoi_min_x;
            d["min_y"] = lk.aoi_min_y;
            d["max_x"] = lk.aoi_max_x;
            d["max_y"] = lk.aoi_max_y;
            d["zoom"] = lk.aoi_zoom;
            out.append(d);
        }
    }
    return out;
}

void PixelWarNet::handle_unreliable_delta_rx(const uint8_t *data, size_t len) {
    if (hosting || len < 5) return;
    uint32_t seq_id = get_u32_le(data);
    // Drop strictly stale batches immediately (multiple slices within same batch share seq_id!)
    if (seq_id < client_link.last_rx_delta_seq) {
        dropped_stale_deltas++;
        return;
    }
    bool new_batch = (seq_id > client_link.last_rx_delta_seq);
    if (new_batch) {
        client_link.last_rx_delta_seq = seq_id;
        // Send compact 5-byte unreliable ACK back on Ch 2 so host tracks in-flight window
        if (server_peer) {
            uint8_t ack[5];
            ack[0] = PW_PKT_DELTA_ACK;
            put_u32_le(ack + 1, seq_id);
            send_raw_to_peer(server_peer, ack, sizeof(ack), 2, ENET_PACKET_FLAG_UNSEQUENCED);
        }
    }

    QueuedNetPacket q;
    q.peer_id = 0;
    q.type = PW_PKT_DELTA_UNRELIABLE;
    q.meta_u32 = seq_id;
    q.data.assign(data + 4, data + len);
    incoming_queue.push_back(std::move(q));
}

void PixelWarNet::handle_delta_ack_rx(int peer_id, const uint8_t *data, size_t len) {
    if (!hosting || len < 4) return;
    uint32_t ack_seq = get_u32_le(data);
    auto it = peer_links.find(peer_id);
    if (it != peer_links.end() && ack_seq > it->second.last_acked_delta_seq) {
        it->second.last_acked_delta_seq = ack_seq;
    }
}

void PixelWarNet::send_unreliable_to_server(int pkt_type, const PackedByteArray &payload) {
    if (!hosting && connected && server_peer) {
        if (static_cast<size_t>(payload.size()) <= PW_MAX_UNRELIABLE_BODY) {
            send_packet_to_peer(server_peer, static_cast<uint8_t>(pkt_type), payload, 2, false);
        }
    }
}

void PixelWarNet::broadcast_unreliable(int pkt_type, const PackedByteArray &payload, int exclude_peer_id) {
    if (!hosting || !host) return;
    if (static_cast<size_t>(payload.size()) > PW_MAX_UNRELIABLE_BODY) return;
    for (auto &kv : peers_by_id) {
        if (kv.first == exclude_peer_id) continue;
        send_packet_to_peer(kv.second, static_cast<uint8_t>(pkt_type), payload, 2, false);
    }
}

void PixelWarNet::send_unreliable_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload) {
    if (static_cast<size_t>(payload.size()) > PW_MAX_UNRELIABLE_BODY) return;
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end()) {
        send_packet_to_peer(it->second, static_cast<uint8_t>(pkt_type), payload, 2, false);
    }
}

// =========================================================================
// MAIN POLL LOOP
// =========================================================================

void PixelWarNet::poll_network() {
    if (!host) return;
    update_bandwidth_window();
    // Reset per-frame TX/RX packet burst counters at start of each engine frame
    frame_tx_pkts_cur = 0;
    frame_rx_pkts_cur = 0;
    if (hosting) {
        pump_snapshot_transfers();
    }

    ENetEvent event{};
    int budget = 512;
    while (budget-- > 0 && enet_host_service(host, &event, 0) > 0) {
        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT: {
                if (event.peer) {
                    event.peer->mtu = PW_VPN_MTU;
                    enet_peer_timeout(event.peer, 32, 8000, 28000);
                    enet_peer_ping_interval(event.peer, 400);
                    // Disable ENet random unreliable packet drops (deceleration=0) — we run explicit C++20 AoI + RTT-adaptive pacing!
                    enet_peer_throttle_configure(event.peer, 5000, 2, 0);
                }
                if (hosting) {
                    int pid = next_peer_id++;
                    peers_by_id[pid] = event.peer;
                    ids_by_peer[event.peer] = pid;
                    peer_links[pid] = PeerLinkState{};
                    QueuedNetPacket q_conn;
                    q_conn.peer_id = pid;
                    q_conn.type = 10; // PEER_CONNECTED
                    incoming_queue.push_back(std::move(q_conn));
                    status_text = "Hosting (" + std::to_string(peers_by_id.size()) + ")";
                } else {
                    connected = true;
                    connecting = false;
                    client_link = PeerLinkState{};
                    snapshot_rx = SnapshotRxState{}; // Fresh connection -> reset last_completed_transfer_id too!
                    status_text = "Connected";
                    QueuedNetPacket q_conn;
                    q_conn.peer_id = 0;
                    q_conn.type = 10; // CONNECTED_TO_HOST
                    incoming_queue.push_back(std::move(q_conn));
                }
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE: {
                if (event.packet && event.packet->dataLength >= 1) {
                    bw_rx_bytes_cur += event.packet->dataLength;
                    total_rx_bytes += event.packet->dataLength;
                    if (event.channelID < PW_ENET_CHANNELS) {
                        bw_ch_rx_bytes_cur[event.channelID] += event.packet->dataLength;
                        total_ch_rx_bytes[event.channelID] += event.packet->dataLength;
                    }
                    total_rx_packets++;
                    frame_rx_pkts_cur++;
                    if (frame_rx_pkts_cur > window_max_rx_pkts_frame) {
                        window_max_rx_pkts_frame = frame_rx_pkts_cur;
                    }
                    int pid = ids_by_peer.count(event.peer) ? ids_by_peer[event.peer] : 0;
                    uint8_t ptype = event.packet->data[0];
                    const uint8_t *body = event.packet->data + 1;
                    size_t body_len = event.packet->dataLength - 1;

                    if (ptype == PW_PKT_SNAPSHOT_CHUNK && !hosting) {
                        handle_snapshot_chunk_rx(body, body_len);
                    } else if (ptype == PW_PKT_SNAPSHOT_ACK && hosting) {
                        handle_snapshot_ack_rx(pid, body, body_len);
                    } else if (ptype == PW_PKT_DELTA_UNRELIABLE && !hosting) {
                        handle_unreliable_delta_rx(body, body_len);
                    } else if (ptype == PW_PKT_DELTA_ACK && hosting) {
                        handle_delta_ack_rx(pid, body, body_len);
                    } else if (ptype == PW_PKT_CLIENT_VIEWPORT && hosting) {
                        handle_viewport_aoi_rx(pid, body, body_len);
                    } else {
                        QueuedNetPacket q;
                        q.peer_id = pid;
                        q.type = ptype;
                        if (body_len > 0) {
                            q.data.assign(body, body + body_len);
                        }
                        incoming_queue.push_back(std::move(q));
                    }
                }
                if (event.packet) {
                    enet_packet_destroy(event.packet);
                }
                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT: {
                if (hosting) {
                    auto it = ids_by_peer.find(event.peer);
                    if (it != ids_by_peer.end()) {
                        int dpid = it->second;
                        purge_peer_state(dpid);
                        peers_by_id.erase(dpid);
                        ids_by_peer.erase(it);
                        QueuedNetPacket q_disc;
                        q_disc.peer_id = dpid;
                        q_disc.type = 11; // PEER_DISCONNECTED
                        incoming_queue.push_back(std::move(q_disc));
                    }
                    status_text = "Hosting (" + std::to_string(peers_by_id.size()) + ")";
                } else {
                    connected = false;
                    connecting = false;
                    server_peer = nullptr;
                    reset_client_snapshot_rx();
                    client_link = PeerLinkState{};
                    QueuedNetPacket q_disc;
                    q_disc.peer_id = 0;
                    q_disc.type = 11; // DISCONNECTED_FROM_HOST
                    incoming_queue.push_back(std::move(q_disc));
                    status_text = "Disconnected";
                }
                break;
            }
            default:
                break;
        }
    }
    if (hosting) {
        pump_snapshot_transfers();
    }
    enet_host_flush(host);
}

Array PixelWarNet::pop_received_packets() {
    Array arr;
    while (!incoming_queue.empty()) {
        QueuedNetPacket q = std::move(incoming_queue.front());
        incoming_queue.pop_front();
        Dictionary d;
        d["peer_id"] = q.peer_id;
        d["type"] = static_cast<int>(q.type);
        if (q.meta_u32 != 0) d["meta_u32"] = static_cast<int64_t>(q.meta_u32);
        if (q.meta_u64 != 0) d["meta_u64"] = static_cast<int64_t>(q.meta_u64);
        if (q.sync_gen != 0) d["sync_gen"] = static_cast<int64_t>(q.sync_gen);
        if (q.transfer_ms != 0) d["transfer_ms"] = static_cast<int64_t>(q.transfer_ms);
        PackedByteArray bytes;
        if (!q.data.empty()) {
            bytes.resize(static_cast<int64_t>(q.data.size()));
            std::memcpy(bytes.ptrw(), q.data.data(), q.data.size());
        }
        d["data"] = bytes;
        arr.append(d);
    }
    return arr;
}

// =========================================================================
// TELEMETRY & DIAGNOSTICS
// =========================================================================

int PixelWarNet::get_ping_ms() const {
    if (!hosting && connected && server_peer) {
        return static_cast<int>(server_peer->roundTripTime);
    }
    if (hosting && !peers_by_id.empty()) {
        int sum = 0;
        for (const auto &kv : peers_by_id) sum += static_cast<int>(kv.second->roundTripTime);
        return sum / static_cast<int>(peers_by_id.size());
    }
    return 0;
}

int PixelWarNet::get_peer_ping_ms(int peer_id) const {
    if (peer_id == 0) return 0;
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end() && it->second) {
        return static_cast<int>(it->second->roundTripTime);
    }
    return 0;
}

Array PixelWarNet::get_connected_peers() const {
    Array arr;
    for (const auto &kv : peers_by_id) {
        Dictionary d;
        d["peer_id"] = kv.first;
        char ip_buf[64] = {};
        enet_address_get_host_ip(&kv.second->address, ip_buf, sizeof(ip_buf));
        d["ip"] = String::utf8(ip_buf);
        d["ping_ms"] = static_cast<int>(kv.second->roundTripTime);
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarNet::get_peer_network_stats(int peer_id) const {
    Dictionary d;
    auto it = peers_by_id.find(peer_id);
    if (it == peers_by_id.end() || !it->second) return d;
    const _ENetPeer *p = it->second;
    d["peer_id"] = peer_id;
    d["rtt_ms"] = static_cast<int>(p->roundTripTime);
    d["jitter_ms"] = static_cast<int>(p->roundTripTimeVariance);
    d["packet_loss_pct"] = 100.0 * static_cast<double>(p->packetLoss) / static_cast<double>(ENET_PEER_PACKET_LOSS_SCALE);
    d["reliable_in_transit"] = static_cast<int>(p->reliableDataInTransit);
    d["mtu"] = static_cast<int>(p->mtu);
    d["syncing"] = is_peer_syncing(peer_id);
    d["delta_ready"] = is_peer_delta_ready(peer_id);
    d["snapshot_progress_pct"] = get_peer_snapshot_progress(peer_id) * 100.0;
    auto txit = snapshot_tx_by_peer.find(peer_id);
    int chunks_rem = 0;
    if (txit != snapshot_tx_by_peer.end() && txit->second.active) {
        chunks_rem = static_cast<int>(txit->second.total_chunks - txit->second.next_chunk);
    }
    d["chunks_pending"] = chunks_rem;
    return d;
}

Dictionary PixelWarNet::get_network_stats() const {
    Dictionary d;
    d["hosting"] = hosting;
    d["connected"] = connected;
    d["peer_count"] = static_cast<int>(peers_by_id.size());
    d["tx_kbps"] = bw_tx_kbps;
    d["rx_kbps"] = bw_rx_kbps;
    d["ch0_tx_kbps"] = bw_ch_tx_kbps[0];
    d["ch1_tx_kbps"] = bw_ch_tx_kbps[1];
    d["ch2_tx_kbps"] = bw_ch_tx_kbps[2];
    d["ch0_rx_kbps"] = bw_ch_rx_kbps[0];
    d["ch1_rx_kbps"] = bw_ch_rx_kbps[1];
    d["ch2_rx_kbps"] = bw_ch_rx_kbps[2];
    d["max_tx_pkts_per_frame"] = static_cast<int>(std::max(last_max_tx_pkts_frame, window_max_tx_pkts_frame));
    d["max_rx_pkts_per_frame"] = static_cast<int>(std::max(last_max_rx_pkts_frame, window_max_rx_pkts_frame));
    d["max_pkt_bytes"] = static_cast<int>(max_pkt_bytes_sent);
    d["mtu"] = static_cast<int>(host ? host->mtu : PW_VPN_MTU);
    d["dropped_stale_deltas"] = static_cast<int64_t>(dropped_stale_deltas);
    d["dropped_stale_snapshot_chunks"] = static_cast<int64_t>(dropped_stale_snapshot_chunks);
    d["total_tx_packets"] = static_cast<int64_t>(total_tx_packets);
    d["total_rx_packets"] = static_cast<int64_t>(total_rx_packets);
    d["total_tx_bytes"] = static_cast<int64_t>(total_tx_bytes);
    d["total_rx_bytes"] = static_cast<int64_t>(total_rx_bytes);
    d["total_ch0_tx_bytes"] = static_cast<int64_t>(total_ch_tx_bytes[0]);
    d["total_ch1_tx_bytes"] = static_cast<int64_t>(total_ch_tx_bytes[1]);
    d["total_ch2_tx_bytes"] = static_cast<int64_t>(total_ch_tx_bytes[2]);
    d["total_ch0_rx_bytes"] = static_cast<int64_t>(total_ch_rx_bytes[0]);
    d["total_ch1_rx_bytes"] = static_cast<int64_t>(total_ch_rx_bytes[1]);
    d["total_ch2_rx_bytes"] = static_cast<int64_t>(total_ch_rx_bytes[2]);

    if (!hosting && server_peer) {
        d["rtt_ms"] = static_cast<int>(server_peer->roundTripTime);
        d["jitter_ms"] = static_cast<int>(server_peer->roundTripTimeVariance);
        d["packet_loss_pct"] = 100.0 * static_cast<double>(server_peer->packetLoss) / static_cast<double>(ENET_PEER_PACKET_LOSS_SCALE);
        d["reliable_in_transit"] = static_cast<int>(server_peer->reliableDataInTransit);
        d["chunks_pending"] = snapshot_rx.active ? static_cast<int>(snapshot_rx.total_chunks - snapshot_rx.received_chunks) : 0;
        d["snapshot_rx_active"] = snapshot_rx.active;
        d["snapshot_progress_pct"] = snapshot_rx.active ? (get_client_snapshot_progress() * 100.0) : 100.0;
        d["delta_seq_rx"] = static_cast<int64_t>(client_link.last_rx_delta_seq);
    } else if (hosting) {
        int max_rtt = 0, max_jit = 0, total_transit = 0, total_chunks_pend = 0;
        double max_loss = 0.0;
        double min_prog = 1.0;
        bool any_sync = false;
        for (const auto &kv : peers_by_id) {
            const _ENetPeer *p = kv.second;
            if (!p) continue;
            max_rtt = std::max(max_rtt, static_cast<int>(p->roundTripTime));
            max_jit = std::max(max_jit, static_cast<int>(p->roundTripTimeVariance));
            max_loss = std::max(max_loss, 100.0 * static_cast<double>(p->packetLoss) / static_cast<double>(ENET_PEER_PACKET_LOSS_SCALE));
            total_transit += static_cast<int>(p->reliableDataInTransit);
            if (is_peer_syncing(kv.first)) {
                any_sync = true;
                min_prog = std::min(min_prog, get_peer_snapshot_progress(kv.first));
                auto txit = snapshot_tx_by_peer.find(kv.first);
                if (txit != snapshot_tx_by_peer.end()) {
                    total_chunks_pend += static_cast<int>(txit->second.total_chunks - txit->second.next_chunk);
                }
            }
        }
        d["rtt_ms"] = max_rtt;
        d["jitter_ms"] = max_jit;
        d["packet_loss_pct"] = max_loss;
        d["reliable_in_transit"] = total_transit;
        d["chunks_pending"] = total_chunks_pend;
        d["snapshot_rx_active"] = any_sync;
        d["snapshot_progress_pct"] = min_prog * 100.0;
        d["delta_seq_tx"] = static_cast<int64_t>(next_delta_seq);
    } else {
        d["rtt_ms"] = 0;
        d["jitter_ms"] = 0;
        d["packet_loss_pct"] = 0.0;
        d["reliable_in_transit"] = 0;
        d["chunks_pending"] = 0;
        d["snapshot_rx_active"] = false;
        d["snapshot_progress_pct"] = 0.0;
    }
    return d;
}

} // namespace godot
