#include "enet_transport.h"

#include <enet/enet.h>
#ifdef ERROR
#undef ERROR
#endif

#include <godot_cpp/core/class_db.hpp>

#include <cstring>

namespace godot {

static constexpr size_t PW_ENET_CHANNELS = 4; // Ch 0: reliable lobby/cmd, Ch 1: delta, Ch 2: snapshot, Ch 3: unreliable cursors

bool PixelWarNet::enet_global_init = false;

PixelWarNet::PixelWarNet() {
    if (!enet_global_init) {
        if (enet_initialize() == 0) {
            enet_global_init = true;
        }
    }
}

PixelWarNet::~PixelWarNet() {
    disconnect_all();
}

void PixelWarNet::_bind_methods() {
    ClassDB::bind_method(D_METHOD("start_server", "bind_ip", "port", "max_clients"), &PixelWarNet::start_server);
    ClassDB::bind_method(D_METHOD("connect_to_host", "host_ip", "port"), &PixelWarNet::connect_to_host);
    ClassDB::bind_method(D_METHOD("disconnect_peer", "peer_id", "reason_code"), &PixelWarNet::disconnect_peer, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("disconnect_all"), &PixelWarNet::disconnect_all);
    ClassDB::bind_method(D_METHOD("poll_network"), &PixelWarNet::poll_network);
    ClassDB::bind_method(D_METHOD("send_command_to_server", "payload"), &PixelWarNet::send_command_to_server);
    ClassDB::bind_method(D_METHOD("broadcast_state_delta", "delta_bytes"), &PixelWarNet::broadcast_state_delta);
    ClassDB::bind_method(D_METHOD("send_full_snapshot_to_peer", "peer_id", "snapshot_bytes"),
                         &PixelWarNet::send_full_snapshot_to_peer);
    ClassDB::bind_method(D_METHOD("broadcast_full_snapshot", "snapshot_bytes"), &PixelWarNet::broadcast_full_snapshot);
    ClassDB::bind_method(D_METHOD("request_full_snapshot"), &PixelWarNet::request_full_snapshot);
    ClassDB::bind_method(D_METHOD("send_lobby_packet_to_server", "pkt_type", "payload"),
                         &PixelWarNet::send_lobby_packet_to_server);
    ClassDB::bind_method(D_METHOD("broadcast_lobby_packet", "pkt_type", "payload"),
                         &PixelWarNet::broadcast_lobby_packet);
    ClassDB::bind_method(D_METHOD("send_lobby_packet_to_peer", "peer_id", "pkt_type", "payload"),
                         &PixelWarNet::send_lobby_packet_to_peer);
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
    ClassDB::bind_method(D_METHOD("get_connection_status"), &PixelWarNet::get_connection_status);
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
    enet_host_compress_with_range_coder(host);
    hosting = true;
    connected = true;
    connecting = false;
    next_peer_id = 1;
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
    enet_host_compress_with_range_coder(host);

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
    // Faster handshake detection while still tolerant of brief VPN jitter
    enet_peer_timeout(server_peer, 16, 4000, 12000);
    enet_peer_ping_interval(server_peer, 500);
    enet_host_flush(host); // Immediately transmit ENet SYN packet without waiting for next tick!

    hosting = false;
    connected = false;
    connecting = true;
    status_text = "Connecting";
    return true;
}

void PixelWarNet::disconnect_peer(int peer_id, int reason_code) {
    if (!hosting || !host) return;
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end() && it->second) {
        enet_host_flush(host); // Flush any pending reject/kick message first!
        enet_peer_disconnect_later(it->second, static_cast<enet_uint32>(reason_code));
        enet_host_flush(host);
    }
}

void PixelWarNet::disconnect_all() {
    if (host) {
        if (server_peer) {
            enet_peer_disconnect_now(server_peer, 0);
            server_peer = nullptr;
        }
        for (auto &kv : peers_by_id) {
            enet_peer_disconnect_now(kv.second, 0);
        }
        enet_host_flush(host);
        enet_host_destroy(host);
        host = nullptr;
    }
    peers_by_id.clear();
    ids_by_peer.clear();
    incoming_queue.clear();
    hosting = false;
    connected = false;
    connecting = false;
    status_text = "Offline";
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
    enet_uint32 flags = reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNSEQUENCED;
    ENetPacket *pkt = enet_packet_create(framed.data(), framed.size(), flags);
    if (pkt) {
        enet_peer_send(peer, channel, pkt);
        enet_host_flush(host);
    }
}

void PixelWarNet::send_command_to_server(const PackedByteArray &payload) {
    if (!hosting && connected && server_peer) {
        send_packet_to_peer(server_peer, 1, payload, 0, true);
    }
}

void PixelWarNet::broadcast_state_delta(const PackedByteArray &delta_bytes) {
    if (!hosting || !host || peers_by_id.empty()) return;
    size_t sz = static_cast<size_t>(delta_bytes.size());
    std::vector<uint8_t> framed(sz + 1);
    framed[0] = 2;
    if (sz > 0) {
        std::memcpy(framed.data() + 1, delta_bytes.ptr(), sz);
    }
    ENetPacket *pkt = enet_packet_create(framed.data(), framed.size(), ENET_PACKET_FLAG_RELIABLE);
    if (pkt) {
        enet_host_broadcast(host, 1, pkt);
        enet_host_flush(host);
    }
}

void PixelWarNet::send_full_snapshot_to_peer(int peer_id, const PackedByteArray &snapshot_bytes) {
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end()) {
        send_packet_to_peer(it->second, 3, snapshot_bytes, 2, true);
    }
}

void PixelWarNet::broadcast_full_snapshot(const PackedByteArray &snapshot_bytes) {
    if (!hosting || !host) return;
    for (auto &kv : peers_by_id) {
        send_packet_to_peer(kv.second, 3, snapshot_bytes, 2, true);
    }
}

void PixelWarNet::request_full_snapshot() {
    if (!hosting && connected && server_peer) {
        PackedByteArray empty;
        send_packet_to_peer(server_peer, 4, empty, 0, true);
    }
}

void PixelWarNet::send_lobby_packet_to_server(int pkt_type, const PackedByteArray &payload) {
    if (!hosting && connected && server_peer) {
        send_packet_to_peer(server_peer, static_cast<uint8_t>(pkt_type), payload, 0, true);
    }
}

void PixelWarNet::broadcast_lobby_packet(int pkt_type, const PackedByteArray &payload) {
    if (!hosting || !host) return;
    for (auto &kv : peers_by_id) {
        send_packet_to_peer(kv.second, static_cast<uint8_t>(pkt_type), payload, 0, true);
    }
}

void PixelWarNet::send_lobby_packet_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload) {
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end()) {
        send_packet_to_peer(it->second, static_cast<uint8_t>(pkt_type), payload, 0, true);
    }
}

void PixelWarNet::send_unreliable_to_server(int pkt_type, const PackedByteArray &payload) {
    if (!hosting && connected && server_peer) {
        send_packet_to_peer(server_peer, static_cast<uint8_t>(pkt_type), payload, 3, false);
    }
}

void PixelWarNet::broadcast_unreliable(int pkt_type, const PackedByteArray &payload, int exclude_peer_id) {
    if (!hosting || !host) return;
    for (auto &kv : peers_by_id) {
        if (kv.first == exclude_peer_id) continue;
        send_packet_to_peer(kv.second, static_cast<uint8_t>(pkt_type), payload, 3, false);
    }
}

void PixelWarNet::send_unreliable_to_peer(int peer_id, int pkt_type, const PackedByteArray &payload) {
    auto it = peers_by_id.find(peer_id);
    if (it != peers_by_id.end()) {
        send_packet_to_peer(it->second, static_cast<uint8_t>(pkt_type), payload, 3, false);
    }
}

void PixelWarNet::poll_network() {
    if (!host) return;
    ENetEvent event{};
    int budget = 128;
    while (budget-- > 0 && enet_host_service(host, &event, 0) > 0) {
        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT: {
                if (hosting) {
                    int pid = next_peer_id++;
                    peers_by_id[pid] = event.peer;
                    ids_by_peer[event.peer] = pid;
                    enet_peer_timeout(event.peer, 24, 6000, 20000);
                    enet_peer_ping_interval(event.peer, 500);
                    QueuedNetPacket q_conn;
                    q_conn.peer_id = pid;
                    q_conn.type = 10; // PEER_CONNECTED
                    incoming_queue.push_back(std::move(q_conn));
                    status_text = "Hosting (" + std::to_string(peers_by_id.size()) + ")";
                } else {
                    connected = true;
                    connecting = false;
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
                    QueuedNetPacket q;
                    q.peer_id = ids_by_peer.count(event.peer) ? ids_by_peer[event.peer] : 0;
                    q.type = event.packet->data[0];
                    if (event.packet->dataLength > 1) {
                        q.data.assign(event.packet->data + 1, event.packet->data + event.packet->dataLength);
                    }
                    incoming_queue.push_back(std::move(q));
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
}

Array PixelWarNet::pop_received_packets() {
    Array arr;
    while (!incoming_queue.empty()) {
        QueuedNetPacket q = std::move(incoming_queue.front());
        incoming_queue.pop_front();
        Dictionary d;
        d["peer_id"] = q.peer_id;
        d["type"] = static_cast<int>(q.type);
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

} // namespace godot
