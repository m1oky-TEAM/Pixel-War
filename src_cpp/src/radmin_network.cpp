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
static constexpr const char *PW_MAGIC_PROBE = "PW_PROBE|1";

static std::string to_lower_ascii(std::string s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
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
    ClassDB::bind_method(D_METHOD("start_beacon_host", "lobby_name", "game_port", "map_mode",
                                  "players_cur", "players_max", "is_saved_game", "host_country"),
                         &RadminNetworkManager::start_beacon_host);
    ClassDB::bind_method(D_METHOD("update_beacon_state", "players_cur", "is_saved_game", "host_country"),
                         &RadminNetworkManager::update_beacon_state);
    ClassDB::bind_method(D_METHOD("stop_beacon_host"), &RadminNetworkManager::stop_beacon_host);
    ClassDB::bind_method(D_METHOD("start_discovery_listener"), &RadminNetworkManager::start_discovery_listener);
    ClassDB::bind_method(D_METHOD("stop_discovery_listener"), &RadminNetworkManager::stop_discovery_listener);
    ClassDB::bind_method(D_METHOD("send_discovery_probe"), &RadminNetworkManager::send_discovery_probe);
    ClassDB::bind_method(D_METHOD("ping_host_ip", "target_ip"), &RadminNetworkManager::ping_host_ip);
    ClassDB::bind_method(D_METHOD("poll_discovery"), &RadminNetworkManager::poll_discovery);
    ClassDB::bind_method(D_METHOD("get_discovered_servers"), &RadminNetworkManager::get_discovered_servers);
    ClassDB::bind_method(D_METHOD("check_windows_firewall", "game_port", "discovery_port"),
                         &RadminNetworkManager::check_windows_firewall);
    ClassDB::bind_method(D_METHOD("setup_firewall_rules", "game_port", "discovery_port"),
                         &RadminNetworkManager::setup_firewall_rules);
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
                           low_d.find("virtualbox") == std::string::npos) {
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

std::string RadminNetworkManager::build_beacon_payload() const {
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
        << clean(host_version);
    return oss.str();
}

void RadminNetworkManager::send_unicast_payload(const std::string &dst_ip, int dst_port, const std::string &payload) {
#ifdef _WIN32
    if (dst_ip.empty()) return;
    SOCKET s = static_cast<SOCKET>(beacon_sock);
    if (s == INVALID_SOCKET) s = static_cast<SOCKET>(listen_sock);
    if (s == INVALID_SOCKET) return;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(static_cast<u_short>(dst_port));
    if (inet_pton(AF_INET, dst_ip.c_str(), &dst.sin_addr) == 1) {
        sendto(s, payload.c_str(), static_cast<int>(payload.size()), 0,
               reinterpret_cast<const sockaddr *>(&dst), sizeof(dst));
    }
#else
    (void)dst_ip; (void)dst_port; (void)payload;
#endif
}

void RadminNetworkManager::broadcast_payload(const std::string &payload) {
#ifdef _WIN32
    SOCKET s = static_cast<SOCKET>(beacon_sock);
    if (s == INVALID_SOCKET) {
        s = static_cast<SOCKET>(listen_sock);
    }
    if (s == INVALID_SOCKET) return;

    auto send_to_addr = [&](const std::string &dst_ip) {
        if (dst_ip.empty()) return;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(PW_DISCOVERY_PORT);
        if (inet_pton(AF_INET, dst_ip.c_str(), &dst.sin_addr) == 1) {
            sendto(s, payload.c_str(), static_cast<int>(payload.size()), 0,
                   reinterpret_cast<const sockaddr *>(&dst), sizeof(dst));
        }
    };

    if (!cached_radmin_broadcast.empty()) {
        send_to_addr(cached_radmin_broadcast);
    }
    for (const auto &baddr : all_broadcast_addrs) {
        if (baddr != cached_radmin_broadcast) send_to_addr(baddr);
    }
    send_to_addr("26.255.255.255");
    send_to_addr("255.255.255.255");
    send_to_addr(PW_MULTICAST_GROUP);
    send_to_addr("127.0.0.1");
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
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;

    BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&yes), sizeof(yes));
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    // Bind specifically to the Radmin VPN adapter if detected so multicast/broadcast egress uses Radmin
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(0);
    if (!cached_radmin_ip.empty()) {
        inet_pton(AF_INET, cached_radmin_ip.c_str(), &local.sin_addr);
        in_addr mc_if = local.sin_addr;
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char *>(&mc_if), sizeof(mc_if));
    } else {
        local.sin_addr.s_addr = INADDR_ANY;
    }
    bind(s, reinterpret_cast<const sockaddr *>(&local), sizeof(local));

    unsigned char ttl = 4;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char *>(&ttl), sizeof(ttl));

    beacon_sock = static_cast<uintptr_t>(s);
    hosting_beacon = true;
    last_beacon_sent_ms = 0;

    // Also open listener so host immediately replies to incoming discovery probes
    if (!listening_discovery) {
        start_discovery_listener();
    }
    broadcast_payload(build_beacon_payload());
    return true;
#else
    return false;
#endif
}

void RadminNetworkManager::update_beacon_state(int players_cur, bool is_saved_game, const String &host_country) {
    host_players_cur = players_cur;
    host_is_saved = is_saved_game;
    host_country_name = host_country.utf8().get_data();
}

void RadminNetworkManager::stop_beacon_host() {
#ifdef _WIN32
    if (beacon_sock != ~static_cast<uintptr_t>(0)) {
        closesocket(static_cast<SOCKET>(beacon_sock));
        beacon_sock = ~static_cast<uintptr_t>(0);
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

    // Join multicast group on both default and Radmin interface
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
    broadcast_payload(PW_MAGIC_PROBE);
}

void RadminNetworkManager::ping_host_ip(const String &target_ip) {
    if (!listening_discovery) {
        start_discovery_listener();
    }
    std::string ip_s = target_ip.utf8().get_data();
    if (!ip_s.empty()) {
        send_unicast_payload(ip_s, PW_DISCOVERY_PORT, PW_MAGIC_PROBE);
    }
}

void RadminNetworkManager::parse_incoming_packet(const std::string &msg, const std::string &sender_ip) {
    if (msg.rfind(PW_MAGIC_PROBE, 0) == 0) {
        if (hosting_beacon) {
            std::string reply = build_beacon_payload();
            // Direct unicast back to the probing friend (crucial over Radmin VPN) + broadcast!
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
    lobby.last_seen_ms = now_ms();

    std::string key = lobby.ip + ":" + std::to_string(lobby.port);
    discovered_lobbies[key] = lobby;
}

void RadminNetworkManager::poll_discovery() {
    uint64_t t = now_ms();
    if (hosting_beacon && (t - last_beacon_sent_ms >= 1200)) {
        broadcast_payload(build_beacon_payload());
        last_beacon_sent_ms = t;
    }

#ifdef _WIN32
    if (listening_discovery && listen_sock != ~static_cast<uintptr_t>(0)) {
        SOCKET s = static_cast<SOCKET>(listen_sock);
        char buf[1024];
        sockaddr_in from{};
        int from_len = sizeof(from);
        for (int i = 0; i < 16; ++i) {
            int n = recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr *>(&from), &from_len);
            if (n <= 0) break;
            buf[n] = '\0';
            char ip_buf[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &from.sin_addr, ip_buf, sizeof(ip_buf));
            parse_incoming_packet(std::string(buf, static_cast<size_t>(n)), std::string(ip_buf));
        }
    }
#endif

    // Expire lobbies silent for > 6 seconds
    for (auto it = discovered_lobbies.begin(); it != discovered_lobbies.end();) {
        if (t > it->second.last_seen_ms && (t - it->second.last_seen_ms) > 6000) {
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
        d["version"] = String::utf8(l.version.c_str());
        d["age_ms"] = static_cast<int64_t>(t >= l.last_seen_ms ? (t - l.last_seen_ms) : 0);
        arr.append(d);
    }
    return arr;
}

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
        details = "Брандмауэр Windows: правила UDP " + std::to_string(game_port) + "/" +
                  std::to_string(discovery_port) + " активны.";
    } else {
        details = "Правила брандмауэра Windows для Pixel-War (UDP " + std::to_string(game_port) + "/" +
                  std::to_string(discovery_port) + ") не найдены. Нажмите 'Настроить брандмауэр' для автодобавления.";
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
        "netsh advfirewall firewall add rule name=\"Pixel-War Game UDP\" dir=in action=allow protocol=UDP localport=" +
        std::to_string(game_port) +
        " & netsh advfirewall firewall add rule name=\"Pixel-War Discovery UDP\" dir=in action=allow protocol=UDP localport=" +
        std::to_string(discovery_port);

    // First try silently (works if already elevated); otherwise prompt UAC via ShellExecuteA("runas")
    int rc = std::system(("cmd.exe " + args).c_str());
    if (rc != 0) {
        HINSTANCE h = ShellExecuteA(nullptr, "runas", "cmd.exe", args.c_str(), nullptr, SW_HIDE);
        bool launched = reinterpret_cast<intptr_t>(h) > 32;
        out["ok"] = launched;
        out["message"] = String::utf8(launched
            ? "Запрошены права администратора для добавления правил брандмауэра Windows."
            : "Не удалось запустить настройку брандмауэра Windows.");
        return out;
    }
    out["ok"] = true;
    out["message"] = String::utf8("Правила брандмауэра Windows успешно добавлены!");
#else
    out["ok"] = false;
    out["message"] = String::utf8("Поддерживается только на Windows.");
#endif
    return out;
}

} // namespace godot
