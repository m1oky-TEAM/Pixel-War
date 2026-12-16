#include "radmin_network.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <shellapi.h>
#ifdef ERROR
#undef ERROR
#endif
#endif

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace godot {

static constexpr uint16_t PW_DISCOVERY_PORT = 26778;
static constexpr const char *PW_MULTICAST_GROUP = "239.26.77.8";
static constexpr const char *PW_MAGIC_BEACON = "PW_BEACON|";
static constexpr const char *PW_MAGIC_PROBE = "PW_PROBE|";

static std::string to_lower_ascii(std::string s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

static std::string trim_ascii(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

static std::string wstring_to_utf8(const wchar_t *ws) {
    if (!ws || !*ws) return {};
#ifdef _WIN32
    int len = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), len, nullptr, nullptr);
    return out;
#else
    return {};
#endif
}

RadminNetworkManager::RadminNetworkManager() {
    ensure_wsa();
}

RadminNetworkManager::~RadminNetworkManager() {
    stop_beacon_host();
    stop_discovery_listener();
    join_upnp_thread();
}

void RadminNetworkManager::ensure_wsa() {
#ifdef _WIN32
    if (!wsa_initialized) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
            wsa_initialized = true;
        }
    }
#endif
}

uint64_t RadminNetworkManager::now_ms() const {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void RadminNetworkManager::_bind_methods() {
    ClassDB::bind_method(D_METHOD("scan_network_adapters"), &RadminNetworkManager::scan_network_adapters);
    ClassDB::bind_method(D_METHOD("set_host_meta", "nickname", "has_password"), &RadminNetworkManager::set_host_meta);
    ClassDB::bind_method(D_METHOD("start_beacon_host", "lobby_name", "game_port", "map_mode",
                                  "players_cur", "players_max", "is_saved_game", "host_country"),
                         &RadminNetworkManager::start_beacon_host);
    ClassDB::bind_method(D_METHOD("update_beacon_state", "players_cur", "is_saved_game", "host_country"),
                         &RadminNetworkManager::update_beacon_state);
    ClassDB::bind_method(D_METHOD("update_beacon_info", "players_cur", "host_country"),
                         &RadminNetworkManager::update_beacon_info);
    ClassDB::bind_method(D_METHOD("stop_beacon_host"), &RadminNetworkManager::stop_beacon_host);
    ClassDB::bind_method(D_METHOD("start_discovery_listener"), &RadminNetworkManager::start_discovery_listener);
    ClassDB::bind_method(D_METHOD("stop_discovery_listener"), &RadminNetworkManager::stop_discovery_listener);
    ClassDB::bind_method(D_METHOD("send_discovery_probe"), &RadminNetworkManager::send_discovery_probe);
    ClassDB::bind_method(D_METHOD("ping_host_ip", "target_ip"), &RadminNetworkManager::ping_host_ip);
    ClassDB::bind_method(D_METHOD("poll_discovery"), &RadminNetworkManager::poll_discovery);
    ClassDB::bind_method(D_METHOD("get_discovered_servers"), &RadminNetworkManager::get_discovered_servers);

    ClassDB::bind_method(D_METHOD("upnp_request_port_mapping", "port", "description"),
                         &RadminNetworkManager::upnp_request_port_mapping);
    ClassDB::bind_method(D_METHOD("upnp_remove_port_mapping", "port"),
                         &RadminNetworkManager::upnp_remove_port_mapping);
    ClassDB::bind_method(D_METHOD("get_upnp_status"), &RadminNetworkManager::get_upnp_status);

    ClassDB::bind_method(D_METHOD("check_windows_firewall", "game_port", "discovery_port"),
                         &RadminNetworkManager::check_windows_firewall);
    ClassDB::bind_method(D_METHOD("setup_firewall_rules", "game_port", "discovery_port"),
                         &RadminNetworkManager::setup_firewall_rules);
    ClassDB::bind_method(D_METHOD("ensure_firewall_silent", "game_port", "discovery_port"),
                         &RadminNetworkManager::ensure_firewall_silent);
}

void RadminNetworkManager::set_host_meta(const String &nickname, bool has_password) {
    host_nickname = nickname.utf8().get_data();
    if (host_nickname.empty()) host_nickname = "Хост";
    host_has_password = has_password;
}

Dictionary RadminNetworkManager::scan_network_adapters() {
    ensure_wsa();
    Dictionary result;
    Array all_adapters;

    all_broadcast_addrs.clear();
    all_local_ips.clear();
    bool radmin_found = false;
    std::string radmin_ip;
    std::string radmin_bcast = "26.255.255.255";
    std::string radmin_name;
    std::string radmin_status = "Not Found";
    std::string lan_ip = "127.0.0.1";

#ifdef _WIN32
    ULONG buf_len = 64 * 1024;
    std::vector<uint8_t> buffer(buf_len);
    auto *adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
    ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr, adapters, &buf_len);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(buf_len);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr, adapters, &buf_len);
    }

    if (ret == NO_ERROR) {
        for (IP_ADAPTER_ADDRESSES *cur = adapters; cur != nullptr; cur = cur->Next) {
            std::string friendly = wstring_to_utf8(cur->FriendlyName);
            std::string desc = wstring_to_utf8(cur->Description);
            std::string low_f = to_lower_ascii(friendly);
            std::string low_d = to_lower_ascii(desc);
            bool is_up = (cur->OperStatus == IfOperStatusUp);

            for (IP_ADAPTER_UNICAST_ADDRESS *ua = cur->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
                if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
                auto *sin = reinterpret_cast<sockaddr_in *>(ua->Address.lpSockaddr);
                char ip_buf[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &sin->sin_addr, ip_buf, sizeof(ip_buf));
                std::string ip_str(ip_buf);

                uint32_t ip_host = ntohl(sin->sin_addr.s_addr);
                uint8_t prefix = ua->OnLinkPrefixLength;
                uint32_t mask_host = (prefix == 0) ? 0u : (prefix >= 32 ? 0xFFFFFFFFu : (~0u << (32 - prefix)));
                uint32_t bcast_host = ip_host | (~mask_host);
                in_addr bcast_addr{};
                bcast_addr.s_addr = htonl(bcast_host);
                char bcast_buf[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &bcast_addr, bcast_buf, sizeof(bcast_buf));
                std::string bcast_str(bcast_buf);

                bool is_radmin_subnet = ((ip_host >> 24) == 26);
                bool is_radmin_name = (low_f.find("radmin") != std::string::npos ||
                                       low_d.find("radmin") != std::string::npos ||
                                       low_d.find("famatech") != std::string::npos);
                bool is_radmin = is_radmin_subnet || is_radmin_name;

                Dictionary entry;
                entry["name"] = String::utf8(friendly.c_str());
                entry["description"] = String::utf8(desc.c_str());
                entry["ip"] = String::utf8(ip_str.c_str());
                entry["broadcast"] = String::utf8(bcast_str.c_str());
                entry["prefix_length"] = static_cast<int>(prefix);
                entry["up"] = is_up;
                entry["is_radmin"] = is_radmin;
                all_adapters.append(entry);

                if (is_up && ip_str != "127.0.0.1") {
                    all_local_ips.push_back(ip_str);
                    if (!bcast_str.empty()) {
                        all_broadcast_addrs.push_back(bcast_str);
                    }
                }

                if (is_radmin && is_up) {
                    radmin_found = true;
                    radmin_ip = ip_str;
                    radmin_bcast = bcast_str;
                    radmin_name = friendly + " (" + desc + ")";
                    radmin_status = "Connected";
                } else if (is_up && ip_str != "127.0.0.1" && lan_ip == "127.0.0.1" &&
                           low_d.find("tunnel") == std::string::npos &&
                           low_d.find("virtualbox") == std::string::npos &&
                           low_d.find("vmware") == std::string::npos &&
                           low_d.find("hyper-v") == std::string::npos) {
                    lan_ip = ip_str;
                }
            }
        }
    }
#endif

    cached_radmin_ip = radmin_ip;
    cached_radmin_broadcast = radmin_bcast;
    cached_lan_ip = lan_ip;

    result["radmin_found"] = radmin_found;
    result["radmin_ip"] = String::utf8(radmin_ip.c_str());
    result["radmin_broadcast"] = String::utf8(radmin_bcast.c_str());
    result["radmin_adapter_name"] = String::utf8(radmin_name.c_str());
    result["radmin_status"] = String::utf8(radmin_status.c_str());
    result["lan_ip"] = String::utf8(lan_ip.c_str());
    result["all_adapters"] = all_adapters;
    return result;
}

std::string RadminNetworkManager::build_beacon_payload(uint64_t echo_probe_ts) const {
    auto clean = [](const std::string &s) {
        std::string r = s;
        for (char &c : r) {
            if (c == '|' || c == '\n' || c == '\r') c = ' ';
        }
        return r;
    };
    std::string advertise_ip = !cached_radmin_ip.empty() ? cached_radmin_ip : cached_lan_ip;
    std::ostringstream oss;
    oss << PW_MAGIC_BEACON
        << clean(host_lobby_name) << "|"
        << advertise_ip << "|"
        << host_game_port << "|"
        << clean(host_map_mode) << "|"
        << host_players_cur << "|"
        << host_players_max << "|"
        << (host_is_saved ? 1 : 0) << "|"
        << (!cached_radmin_ip.empty() ? 1 : 0) << "|"
        << clean(host_country_name) << "|"
        << clean(host_version) << "|"
        << clean(host_nickname) << "|"
        << (host_has_password ? 1 : 0) << "|"
        << echo_probe_ts;
    return oss.str();
}

void RadminNetworkManager::send_unicast_payload(const std::string &dst_ip, int dst_port, const std::string &payload) {
#ifdef _WIN32
    if (dst_ip.empty()) return;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(static_cast<u_short>(dst_port));
    if (inet_pton(AF_INET, dst_ip.c_str(), &dst.sin_addr) != 1) return;

    // Prefer Radmin-bound socket for 26.x.x.x targets, INADDR_ANY socket for LAN/localhost targets!
    bool is_radmin_dst = (dst_ip.rfind("26.", 0) == 0);
    SOCKET s = is_radmin_dst
        ? static_cast<SOCKET>(beacon_sock)
        : static_cast<SOCKET>(default_beacon_sock);
    if (s == INVALID_SOCKET) s = static_cast<SOCKET>(listen_sock);
    if (s == INVALID_SOCKET) s = static_cast<SOCKET>(beacon_sock);
    if (s == INVALID_SOCKET) return;

    sendto(s, payload.c_str(), static_cast<int>(payload.size()), 0,
           reinterpret_cast<const sockaddr *>(&dst), sizeof(dst));
#else
    (void)dst_ip; (void)dst_port; (void)payload;
#endif
}

void RadminNetworkManager::broadcast_payload(const std::string &payload) {
#ifdef _WIN32
    auto send_on = [&](SOCKET s, const std::string &dst_ip) {
        if (s == INVALID_SOCKET || dst_ip.empty()) return;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(PW_DISCOVERY_PORT);
        if (inet_pton(AF_INET, dst_ip.c_str(), &dst.sin_addr) == 1) {
            sendto(s, payload.c_str(), static_cast<int>(payload.size()), 0,
                   reinterpret_cast<const sockaddr *>(&dst), sizeof(dst));
        }
    };

    SOCKET s_rad = static_cast<SOCKET>(beacon_sock);
    SOCKET s_any = static_cast<SOCKET>(default_beacon_sock);
    if (s_any == INVALID_SOCKET) s_any = static_cast<SOCKET>(listen_sock);

    // Send on Radmin-bound socket for Radmin subnet + multicast
    if (s_rad != INVALID_SOCKET) {
        if (!cached_radmin_broadcast.empty()) send_on(s_rad, cached_radmin_broadcast);
        send_on(s_rad, "26.255.255.255");
        send_on(s_rad, PW_MULTICAST_GROUP);
        send_on(s_rad, "255.255.255.255");
    }
    // Send on INADDR_ANY socket for LAN + localhost (guarantees 2-window local tests always work!)
    if (s_any != INVALID_SOCKET) {
        for (const auto &baddr : all_broadcast_addrs) {
            send_on(s_any, baddr);
        }
        send_on(s_any, "26.255.255.255");
        send_on(s_any, "255.255.255.255");
        send_on(s_any, PW_MULTICAST_GROUP);
        send_on(s_any, "127.0.0.1");
    }
#endif
}

bool RadminNetworkManager::start_beacon_host(const String &lobby_name, int game_port, const String &map_mode,
                                             int players_cur, int players_max, bool is_saved_game,
                                             const String &host_country) {
    ensure_wsa();
    if (cached_radmin_ip.empty() && cached_lan_ip.empty()) {
        scan_network_adapters();
    }
    stop_beacon_host();

    host_lobby_name = lobby_name.utf8().get_data();
    host_game_port = game_port;
    host_map_mode = map_mode.utf8().get_data();
    host_players_cur = players_cur;
    host_players_max = players_max;
    host_is_saved = is_saved_game;
    host_country_name = host_country.utf8().get_data();

#ifdef _WIN32
    auto make_bcast_sock = [](const std::string &bind_ip) -> SOCKET {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        BOOL yes = TRUE;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&yes), sizeof(yes));
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_port = htons(0);
        if (!bind_ip.empty()) {
            inet_pton(AF_INET, bind_ip.c_str(), &local.sin_addr);
            in_addr mc_if = local.sin_addr;
            setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char *>(&mc_if), sizeof(mc_if));
        } else {
            local.sin_addr.s_addr = INADDR_ANY;
        }
        bind(s, reinterpret_cast<const sockaddr *>(&local), sizeof(local));
        unsigned char ttl = 4;
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char *>(&ttl), sizeof(ttl));
        return s;
    };

    if (!cached_radmin_ip.empty()) {
        SOCKET sr = make_bcast_sock(cached_radmin_ip);
        if (sr != INVALID_SOCKET) beacon_sock = static_cast<uintptr_t>(sr);
    }
    SOCKET sa = make_bcast_sock("");
    if (sa != INVALID_SOCKET) default_beacon_sock = static_cast<uintptr_t>(sa);
    if (beacon_sock == ~static_cast<uintptr_t>(0) && default_beacon_sock == ~static_cast<uintptr_t>(0)) {
        return false;
    }

    hosting_beacon = true;
    last_beacon_sent_ms = 0;

    if (!listening_discovery) {
        start_discovery_listener();
    }
    broadcast_payload(build_beacon_payload(0));
    return true;
#else
    return false;
#endif
}

void RadminNetworkManager::update_beacon_state(int players_cur, bool is_saved_game, const String &host_country) {
    host_players_cur = players_cur;
    host_is_saved = is_saved_game;
    host_country_name = host_country.utf8().get_data();
    if (hosting_beacon) {
        broadcast_payload(build_beacon_payload(0));
        last_beacon_sent_ms = now_ms();
    }
}

void RadminNetworkManager::update_beacon_info(int players_cur, const String &host_country) {
    update_beacon_state(players_cur, host_is_saved, host_country);
}

void RadminNetworkManager::stop_beacon_host() {
#ifdef _WIN32
    if (beacon_sock != ~static_cast<uintptr_t>(0)) {
        closesocket(static_cast<SOCKET>(beacon_sock));
        beacon_sock = ~static_cast<uintptr_t>(0);
    }
    if (default_beacon_sock != ~static_cast<uintptr_t>(0)) {
        closesocket(static_cast<SOCKET>(default_beacon_sock));
        default_beacon_sock = ~static_cast<uintptr_t>(0);
    }
#endif
    hosting_beacon = false;
}

bool RadminNetworkManager::start_discovery_listener() {
    ensure_wsa();
    if (cached_radmin_ip.empty() && cached_lan_ip.empty()) {
        scan_network_adapters();
    }
    if (listening_discovery) return true;

#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;

    BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&yes), sizeof(yes));

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PW_DISCOVERY_PORT);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(s, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return false;
    }

    ip_mreq mreq{};
    inet_pton(AF_INET, PW_MULTICAST_GROUP, &mreq.imr_multiaddr);
    mreq.imr_interface.s_addr = INADDR_ANY;
    setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char *>(&mreq), sizeof(mreq));
    if (!cached_radmin_ip.empty()) {
        ip_mreq rmreq{};
        inet_pton(AF_INET, PW_MULTICAST_GROUP, &rmreq.imr_multiaddr);
        inet_pton(AF_INET, cached_radmin_ip.c_str(), &rmreq.imr_interface);
        setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char *>(&rmreq), sizeof(rmreq));
    }

    listen_sock = static_cast<uintptr_t>(s);
    listening_discovery = true;
    return true;
#else
    return false;
#endif
}

void RadminNetworkManager::stop_discovery_listener() {
#ifdef _WIN32
    if (listen_sock != ~static_cast<uintptr_t>(0)) {
        closesocket(static_cast<SOCKET>(listen_sock));
        listen_sock = ~static_cast<uintptr_t>(0);
    }
#endif
    listening_discovery = false;
}

void RadminNetworkManager::send_discovery_probe() {
    if (!listening_discovery) {
        start_discovery_listener();
    }
    std::string probe = std::string(PW_MAGIC_PROBE) + std::to_string(now_ms());
    broadcast_payload(probe);
}

void RadminNetworkManager::ping_host_ip(const String &target_ip) {
    if (!listening_discovery) {
        start_discovery_listener();
    }
    std::string ip_s = target_ip.utf8().get_data();
    if (!ip_s.empty()) {
        std::string probe = std::string(PW_MAGIC_PROBE) + std::to_string(now_ms());
        send_unicast_payload(ip_s, PW_DISCOVERY_PORT, probe);
    }
}

void RadminNetworkManager::parse_incoming_packet(const std::string &msg, const std::string &sender_ip) {
    if (msg.rfind(PW_MAGIC_PROBE, 0) == 0) {
        if (hosting_beacon) {
            std::string ts_str = msg.substr(std::strlen(PW_MAGIC_PROBE));
            uint64_t echo_ts = static_cast<uint64_t>(std::strtoull(ts_str.c_str(), nullptr, 10));
            std::string reply = build_beacon_payload(echo_ts);
            if (!sender_ip.empty()) {
                send_unicast_payload(sender_ip, PW_DISCOVERY_PORT, reply);
            }
            broadcast_payload(reply);
        }
        return;
    }
    if (msg.rfind(PW_MAGIC_BEACON, 0) != 0) return;

    std::vector<std::string> parts;
    std::string body = msg.substr(std::strlen(PW_MAGIC_BEACON));
    std::stringstream ss(body);
    std::string tok;
    while (std::getline(ss, tok, '|')) {
        parts.push_back(tok);
    }
    if (parts.size() < 8) return;

    uint64_t t = now_ms();
    DiscoveredLobby lobby;
    lobby.lobby_name = parts[0];
    lobby.ip = parts[1].empty() ? sender_ip : parts[1];
    lobby.port = std::atoi(parts[2].c_str());
    lobby.map_mode = parts[3];
    lobby.players = std::atoi(parts[4].c_str());
    lobby.max_players = std::atoi(parts[5].c_str());
    lobby.is_saved_game = (std::atoi(parts[6].c_str()) != 0);
    lobby.is_radmin = (std::atoi(parts[7].c_str()) != 0) || (lobby.ip.rfind("26.", 0) == 0);
    lobby.host_country = parts.size() >= 9 ? parts[8] : "";
    lobby.version = parts.size() >= 10 ? parts[9] : "1.0";
    lobby.host_nickname = (parts.size() >= 11 && !parts[10].empty()) ? parts[10] : "Хост";
    lobby.has_password = (parts.size() >= 12) ? (std::atoi(parts[11].c_str()) != 0) : false;

    std::string key = lobby.ip + ":" + std::to_string(lobby.port);
    int prev_ping = discovered_lobbies.count(key) ? discovered_lobbies[key].ping_ms : 1;
    if (parts.size() >= 13) {
        uint64_t echoed = static_cast<uint64_t>(std::strtoull(parts[12].c_str(), nullptr, 10));
        if (echoed > 1000 && t >= echoed && (t - echoed) < 4000) {
            lobby.ping_ms = std::max(1, static_cast<int>(t - echoed));
        } else {
            lobby.ping_ms = prev_ping;
        }
    } else {
        lobby.ping_ms = prev_ping;
    }
    lobby.last_seen_ms = t;
    discovered_lobbies[key] = lobby;
}

void RadminNetworkManager::poll_discovery() {
    uint64_t t = now_ms();
    if (hosting_beacon && (t - last_beacon_sent_ms >= 1000)) {
        broadcast_payload(build_beacon_payload(0));
        last_beacon_sent_ms = t;
    }

#ifdef _WIN32
    if (listening_discovery && listen_sock != ~static_cast<uintptr_t>(0)) {
        SOCKET s = static_cast<SOCKET>(listen_sock);
        char buf[1024];
        sockaddr_in from{};
        int from_len = sizeof(from);
        for (int i = 0; i < 24; ++i) {
            from_len = sizeof(from);
            int n = recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr *>(&from), &from_len);
            if (n <= 0) break;
            buf[n] = '\0';
            char ip_buf[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &from.sin_addr, ip_buf, sizeof(ip_buf));
            parse_incoming_packet(std::string(buf, static_cast<size_t>(n)), std::string(ip_buf));
        }
    }
#endif

    for (auto it = discovered_lobbies.begin(); it != discovered_lobbies.end();) {
        if (t > it->second.last_seen_ms && (t - it->second.last_seen_ms) > 6500) {
            it = discovered_lobbies.erase(it);
        } else {
            ++it;
        }
    }
}

Array RadminNetworkManager::get_discovered_servers() const {
    Array arr;
    uint64_t t = now_ms();
    for (const auto &kv : discovered_lobbies) {
        const auto &l = kv.second;
        Dictionary d;
        d["lobby_name"] = String::utf8(l.lobby_name.c_str());
        d["ip"] = String::utf8(l.ip.c_str());
        d["port"] = l.port;
        d["map_mode"] = String::utf8(l.map_mode.c_str());
        d["players"] = l.players;
        d["max_players"] = l.max_players;
        d["is_saved_game"] = l.is_saved_game;
        d["is_radmin"] = l.is_radmin;
        d["host_country"] = String::utf8(l.host_country.c_str());
        d["host_nickname"] = String::utf8(l.host_nickname.c_str());
        d["has_password"] = l.has_password;
        d["ping_ms"] = l.ping_ms;
        d["version"] = String::utf8(l.version.c_str());
        d["age_ms"] = static_cast<int64_t>(t >= l.last_seen_ms ? (t - l.last_seen_ms) : 0);
        arr.append(d);
    }
    return arr;
}

// ======================= NATIVE C++20 UPnP IGD PORT FORWARDING =======================

void RadminNetworkManager::join_upnp_thread() {
    if (upnp_thread.joinable()) {
        upnp_thread.join();
    }
}

#ifdef _WIN32
static std::string http_tcp_exchange(const std::string &host, int port, const std::string &req, int timeout_ms = 2200) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return {};
    DWORD tv = static_cast<DWORD>(timeout_ms);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&tv), sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&tv), sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        closesocket(s);
        return {};
    }
    if (connect(s, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return {};
    }
    int sent = 0;
    while (sent < static_cast<int>(req.size())) {
        int n = send(s, req.c_str() + sent, static_cast<int>(req.size()) - sent, 0);
        if (n <= 0) { closesocket(s); return {}; }
        sent += n;
    }
    std::string resp;
    char buf[2048];
    while (resp.size() < 65536) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
    closesocket(s);
    return resp;
}

static bool parse_http_url(const std::string &url, std::string &host, int &port, std::string &path) {
    std::string u = trim_ascii(url);
    size_t pos = u.find("://");
    if (pos == std::string::npos) return false;
    u = u.substr(pos + 3);
    size_t slash = u.find('/');
    std::string hostport = (slash == std::string::npos) ? u : u.substr(0, slash);
    path = (slash == std::string::npos) ? "/" : u.substr(slash);
    size_t colon = hostport.find(':');
    if (colon != std::string::npos) {
        host = hostport.substr(0, colon);
        port = std::atoi(hostport.substr(colon + 1).c_str());
        if (port <= 0) port = 80;
    } else {
        host = hostport;
        port = 80;
    }
    return !host.empty();
}

static std::string extract_xml_tag(const std::string &xml, const std::string &tag) {
    std::string open_t = "<" + tag + ">";
    std::string close_t = "</" + tag + ">";
    size_t a = xml.find(open_t);
    if (a == std::string::npos) return {};
    a += open_t.size();
    size_t b = xml.find(close_t, a);
    if (b == std::string::npos) return {};
    return trim_ascii(xml.substr(a, b - a));
}
#endif

void RadminNetworkManager::upnp_worker_map(int port, std::string desc, std::string local_ip) {
#ifdef _WIN32
    auto set_fail = [&](const std::string &msg) {
        std::lock_guard<std::mutex> lk(upnp_mtx);
        upnp_state = "unavailable";
        upnp_message = msg;
        upnp_busy.store(false);
    };

    if (local_ip.empty() || local_ip == "127.0.0.1") {
        set_fail("Локальный роутер не найден (UPnP недоступен)");
        return;
    }

    // 1. SSDP M-SEARCH multicast discovery for InternetGatewayDevice / WANIPConnection
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        set_fail("Не удалось открыть сокет UPnP");
        return;
    }
    DWORD tv = 1500;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&tv), sizeof(tv));

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &dst.sin_addr);

    static const char *kTargets[2] = {
        "urn:schemas-upnp-org:service:WANIPConnection:1",
        "urn:schemas-upnp-org:device:InternetGatewayDevice:1"
    };
    for (int t = 0; t < 2; ++t) {
        std::ostringstream req;
        req << "M-SEARCH * HTTP/1.1\r\n"
            << "HOST: 239.255.255.250:1900\r\n"
            << "MAN: \"ssdp:discover\"\r\n"
            << "MX: 2\r\n"
            << "ST: " << kTargets[t] << "\r\n\r\n";
        std::string rstr = req.str();
        sendto(s, rstr.c_str(), static_cast<int>(rstr.size()), 0,
               reinterpret_cast<const sockaddr *>(&dst), sizeof(dst));
    }

    std::string location_url;
    char buf[2048];
    for (int attempt = 0; attempt < 4 && location_url.empty(); ++attempt) {
        sockaddr_in from{};
        int flen = sizeof(from);
        int n = recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr *>(&from), &flen);
        if (n <= 0) break;
        buf[n] = '\0';
        std::string resp(buf, static_cast<size_t>(n));
        std::istringstream iss(resp);
        std::string line;
        while (std::getline(iss, line)) {
            std::string low = to_lower_ascii(line);
            if (low.rfind("location:", 0) == 0) {
                location_url = trim_ascii(line.substr(9));
                break;
            }
        }
    }
    closesocket(s);

    if (location_url.empty()) {
        set_fail("Роутер не ответил на UPnP (используйте Radmin VPN)");
        return;
    }

    // 2. Fetch IGD XML description to locate WANIPConnection / WANPPPConnection controlURL
    std::string gw_host, gw_path;
    int gw_port = 80;
    if (!parse_http_url(location_url, gw_host, gw_port, gw_path)) {
        set_fail("Некорректный адрес UPnP-шлюза");
        return;
    }

    std::ostringstream get_req;
    get_req << "GET " << gw_path << " HTTP/1.1\r\n"
            << "Host: " << gw_host << ":" << gw_port << "\r\n"
            << "Connection: close\r\n\r\n";
    std::string xml = http_tcp_exchange(gw_host, gw_port, get_req.str());
    if (xml.empty()) {
        set_fail("Роутер не вернул описание UPnP");
        return;
    }

    std::string svc_type;
    size_t svc_pos = xml.find("WANIPConnection:1");
    if (svc_pos != std::string::npos) {
        svc_type = "urn:schemas-upnp-org:service:WANIPConnection:1";
    } else {
        svc_pos = xml.find("WANIPConnection:2");
        if (svc_pos != std::string::npos) {
            svc_type = "urn:schemas-upnp-org:service:WANIPConnection:2";
        } else {
            svc_pos = xml.find("WANPPPConnection:1");
            if (svc_pos != std::string::npos) {
                svc_type = "urn:schemas-upnp-org:service:WANPPPConnection:1";
            }
        }
    }
    if (svc_type.empty() || svc_pos == std::string::npos) {
        set_fail("Роутер не поддерживает автоматический проброс портов UPnP");
        return;
    }

    size_t ctrl_start = xml.find("<controlURL>", svc_pos);
    size_t ctrl_end = (ctrl_start != std::string::npos) ? xml.find("</controlURL>", ctrl_start) : std::string::npos;
    if (ctrl_start == std::string::npos || ctrl_end == std::string::npos) {
        set_fail("Не найден URL управления UPnP на роутере");
        return;
    }
    std::string ctrl_url = trim_ascii(xml.substr(ctrl_start + 12, ctrl_end - (ctrl_start + 12)));
    std::string ctrl_host = gw_host;
    int ctrl_port = gw_port;
    std::string ctrl_path = ctrl_url;
    if (ctrl_url.find("://") != std::string::npos) {
        parse_http_url(ctrl_url, ctrl_host, ctrl_port, ctrl_path);
    } else if (ctrl_path.empty() || ctrl_path[0] != '/') {
        ctrl_path = "/" + ctrl_path;
    }

    // 3. SOAP AddPortMapping for UDP game port
    std::ostringstream soap;
    soap << "<?xml version=\"1.0\"?>"
         << "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         << "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
         << "<s:Body><u:AddPortMapping xmlns:u=\"" << svc_type << "\">"
         << "<NewRemoteHost></NewRemoteHost>"
         << "<NewExternalPort>" << port << "</NewExternalPort>"
         << "<NewProtocol>UDP</NewProtocol>"
         << "<NewInternalPort>" << port << "</NewInternalPort>"
         << "<NewInternalClient>" << local_ip << "</NewInternalClient>"
         << "<NewEnabled>1</NewEnabled>"
         << "<NewPortMappingDescription>" << desc << "</NewPortMappingDescription>"
         << "<NewLeaseDuration>3600</NewLeaseDuration>"
         << "</u:AddPortMapping></s:Body></s:Envelope>";
    std::string body = soap.str();

    std::ostringstream post_req;
    post_req << "POST " << ctrl_path << " HTTP/1.1\r\n"
             << "Host: " << ctrl_host << ":" << ctrl_port << "\r\n"
             << "Content-Type: text/xml; charset=\"utf-8\"\r\n"
             << "Content-Length: " << body.size() << "\r\n"
             << "SOAPACTION: \"" << svc_type << "#AddPortMapping\"\r\n"
             << "Connection: close\r\n\r\n"
             << body;
    std::string map_resp = http_tcp_exchange(ctrl_host, ctrl_port, post_req.str());
    bool mapped_ok = (map_resp.find("200 OK") != std::string::npos ||
                      map_resp.find("AddPortMappingResponse") != std::string::npos);

    if (!mapped_ok) {
        set_fail("Роутер отклонил UPnP-проброс (используйте Radmin VPN)");
        return;
    }

    // 4. SOAP GetExternalIPAddress
    std::ostringstream ip_soap;
    ip_soap << "<?xml version=\"1.0\"?>"
            << "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            << "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
            << "<s:Body><u:GetExternalIPAddress xmlns:u=\"" << svc_type << "\">"
            << "</u:GetExternalIPAddress></s:Body></s:Envelope>";
    std::string ip_body = ip_soap.str();
    std::ostringstream ip_req;
    ip_req << "POST " << ctrl_path << " HTTP/1.1\r\n"
           << "Host: " << ctrl_host << ":" << ctrl_port << "\r\n"
           << "Content-Type: text/xml; charset=\"utf-8\"\r\n"
           << "Content-Length: " << ip_body.size() << "\r\n"
           << "SOAPACTION: \"" << svc_type << "#GetExternalIPAddress\"\r\n"
           << "Connection: close\r\n\r\n"
           << ip_body;
    std::string ip_resp = http_tcp_exchange(ctrl_host, ctrl_port, ip_req.str());
    std::string ext_ip = extract_xml_tag(ip_resp, "NewExternalIPAddress");

    std::lock_guard<std::mutex> lk(upnp_mtx);
    upnp_control_host = ctrl_host;
    upnp_control_port = ctrl_port;
    upnp_control_path = ctrl_path;
    upnp_service_type = svc_type;
    upnp_mapped_port = port;
    upnp_external_ip = ext_ip;
    upnp_state = "mapped";
    upnp_message = ext_ip.empty()
        ? "Прямое подключение через роутер (UPnP) активно"
        : ("Прямое подключение активно (внешний IP: " + ext_ip + ")");
    upnp_busy.store(false);
#else
    (void)port; (void)desc; (void)local_ip;
    upnp_busy.store(false);
#endif
}

void RadminNetworkManager::upnp_request_port_mapping(int port, const String &description) {
    ensure_wsa();
    if (cached_lan_ip.empty()) {
        scan_network_adapters();
    }
    if (upnp_busy.load()) return;
    join_upnp_thread();
    {
        std::lock_guard<std::mutex> lk(upnp_mtx);
        upnp_state = "probing";
        upnp_message = "Настройка прямого подключения через роутер (UPnP)...";
    }
    upnp_busy.store(true);
    std::string desc_s = description.utf8().get_data();
    if (desc_s.empty()) desc_s = "Pixel-War";
    std::string lip = cached_lan_ip;
    upnp_thread = std::thread(&RadminNetworkManager::upnp_worker_map, this, port, desc_s, lip);
}

void RadminNetworkManager::upnp_remove_port_mapping(int port) {
#ifdef _WIN32
    std::string ch, cp, st;
    int cport = 80;
    {
        std::lock_guard<std::mutex> lk(upnp_mtx);
        if (upnp_state != "mapped" || upnp_control_host.empty()) return;
        ch = upnp_control_host;
        cport = upnp_control_port;
        cp = upnp_control_path;
        st = upnp_service_type;
        upnp_state = "idle";
        upnp_mapped_port = 0;
    }
    std::ostringstream soap;
    soap << "<?xml version=\"1.0\"?>"
         << "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         << "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
         << "<s:Body><u:DeletePortMapping xmlns:u=\"" << st << "\">"
         << "<NewRemoteHost></NewRemoteHost>"
         << "<NewExternalPort>" << port << "</NewExternalPort>"
         << "<NewProtocol>UDP</NewProtocol>"
         << "</u:DeletePortMapping></s:Body></s:Envelope>";
    std::string body = soap.str();
    std::ostringstream post_req;
    post_req << "POST " << cp << " HTTP/1.1\r\n"
             << "Host: " << ch << ":" << cport << "\r\n"
             << "Content-Type: text/xml; charset=\"utf-8\"\r\n"
             << "Content-Length: " << body.size() << "\r\n"
             << "SOAPACTION: \"" << st << "#DeletePortMapping\"\r\n"
             << "Connection: close\r\n\r\n"
             << body;
    (void)http_tcp_exchange(ch, cport, post_req.str(), 800);
#else
    (void)port;
#endif
}

Dictionary RadminNetworkManager::get_upnp_status() const {
    std::lock_guard<std::mutex> lk(upnp_mtx);
    Dictionary out;
    out["state"] = String::utf8(upnp_state.c_str());
    out["mapped"] = (upnp_state == "mapped");
    out["external_ip"] = String::utf8(upnp_external_ip.c_str());
    out["port"] = upnp_mapped_port;
    out["message"] = String::utf8(upnp_message.c_str());
    return out;
}

// ======================= WINDOWS FIREWALL HELPERS =======================

Dictionary RadminNetworkManager::check_windows_firewall(int game_port, int discovery_port) const {
    Dictionary out;
    std::string fix_cmd =
        "netsh advfirewall firewall add rule name=\"Pixel-War Game UDP\" dir=in action=allow protocol=UDP localport=" +
        std::to_string(game_port) +
        " & netsh advfirewall firewall add rule name=\"Pixel-War Discovery UDP\" dir=in action=allow protocol=UDP localport=" +
        std::to_string(discovery_port);

    bool game_rule_ok = false;
    bool disc_rule_ok = false;
    std::string details;

#ifdef _WIN32
    auto check_rule = [](const char *cmd) -> bool {
        FILE *fp = _popen(cmd, "r");
        if (!fp) return false;
        char buf[256];
        std::string all;
        while (fgets(buf, sizeof(buf), fp)) all += buf;
        int rc = _pclose(fp);
        return (rc == 0) && (all.find("Pixel-War") != std::string::npos);
    };
    game_rule_ok = check_rule("netsh advfirewall firewall show rule name=\"Pixel-War Game UDP\" 2>nul");
    disc_rule_ok = check_rule("netsh advfirewall firewall show rule name=\"Pixel-War Discovery UDP\" 2>nul");
#endif

    if (game_rule_ok && disc_rule_ok) {
        details = "Доступ игры в брандмауэре Windows разрешён.";
    } else {
        details = "Если друг не может подключиться к вашей комнате, нажмите кнопку ниже для настройки брандмауэра.";
    }

    out["ok"] = (game_rule_ok && disc_rule_ok);
    out["game_rule_ok"] = game_rule_ok;
    out["discovery_rule_ok"] = disc_rule_ok;
    out["details"] = String::utf8(details.c_str());
    out["fix_command"] = String::utf8(fix_cmd.c_str());
    return out;
}

Dictionary RadminNetworkManager::setup_firewall_rules(int game_port, int discovery_port) const {
    Dictionary out;
#ifdef _WIN32
    std::string args =
        "/c netsh advfirewall firewall delete rule name=\"Pixel-War Game UDP\" >nul 2>&1 & "
        "netsh advfirewall firewall delete rule name=\"Pixel-War Discovery UDP\" >nul 2>&1 & "
        "netsh advfirewall firewall add rule name=\"Pixel-War Game UDP\" dir=in action=allow protocol=UDP profile=any localport=" +
        std::to_string(game_port) +
        " & netsh advfirewall firewall add rule name=\"Pixel-War Discovery UDP\" dir=in action=allow protocol=UDP profile=any localport=" +
        std::to_string(discovery_port);

    // Try silently first without spawning any visible window
    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    std::string cmdline = "cmd.exe " + args;
    DWORD exit_code = 1;
    if (CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 4000);
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    if (exit_code != 0) {
        HINSTANCE h = ShellExecuteA(nullptr, "runas", "cmd.exe", args.c_str(), nullptr, SW_HIDE);
        bool launched = reinterpret_cast<intptr_t>(h) > 32;
        out["ok"] = launched;
        out["message"] = String::utf8(launched
            ? "Запрошены права администратора для добавления правил брандмауэра Windows."
            : "Не удалось запустить настройку брандмауэра Windows.");
        return out;
    }
    out["ok"] = true;
    out["message"] = String::utf8("Правила брандмауэра Windows успешно добавлены.");
#else
    out["ok"] = false;
    out["message"] = String::utf8("Поддерживается только на Windows.");
#endif
    return out;
}

bool RadminNetworkManager::ensure_firewall_silent(int game_port, int discovery_port) const {
#ifdef _WIN32
    Dictionary chk = check_windows_firewall(game_port, discovery_port);
    if (bool(chk.get("ok", false))) return true;
    // Try silently without UAC popup (succeeds automatically if elevated; never interrupts player!)
    std::string cmdline =
        "cmd.exe /c netsh advfirewall firewall add rule name=\"Pixel-War Game UDP\" dir=in action=allow protocol=UDP profile=any localport=" +
        std::to_string(game_port) +
        " >nul 2>&1 & netsh advfirewall firewall add rule name=\"Pixel-War Discovery UDP\" dir=in action=allow protocol=UDP profile=any localport=" +
        std::to_string(discovery_port) + " >nul 2>&1";
    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    DWORD exit_code = 1;
    if (CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 2500);
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return exit_code == 0;
#else
    (void)game_port; (void)discovery_port;
    return false;
#endif
}

} // namespace godot
