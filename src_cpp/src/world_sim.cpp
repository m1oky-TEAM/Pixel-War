#include "world_sim.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <queue>
#include <random>
#include <sstream>

namespace godot {

namespace {

constexpr uint32_t PWSV_MAGIC = 0x56535750u; // "PWSV"
constexpr uint32_t PWSV_VERSION = 10u;

std::string format_date_ru(int32_t day, int32_t month, int32_t year) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d.%02d.%04d", day, month, year);
    return std::string(buf);
}

std::string building_type_to_ru(const std::string &bt) {
    if (bt == "housing") return "Жилой квартал";
    if (bt == "civ_factory") return "Гражданский завод";
    if (bt == "mil_factory") return "Военный завод";
    if (bt == "dockyard") return "Военная верфь";
    if (bt == "power_plant") return "Электростанция";
    if (bt == "infrastructure") return "Инфраструктура";
    if (bt == "bunker") return "Укрепрайон / Бункер";
    if (bt == "aa_battery") return "Комплекс ПВО/ПРО";
    if (bt == "shelter") return "Гражданское убежище";
    if (bt == "nuclear_silo") return "Ядерная шахта";
    if (bt == "oil_well") return "Нефтяная скважина";
    if (bt == "steel_mine") return "Сталелитейный комбинат";
    if (bt == "tungsten_mine") return "Вольфрамовый рудник";
    if (bt == "uranium_mine") return "Урановый рудник";
    if (bt == "farm") return "Агрокомплекс";
    return bt;
}

struct BinWriter {
    std::vector<uint8_t> buf;

    template <typename T>
    void write_pod(const T &v) {
        size_t pos = buf.size();
        buf.resize(pos + sizeof(T));
        std::memcpy(buf.data() + pos, &v, sizeof(T));
    }

    void write_bytes(const void *p, size_t n) {
        if (n == 0) return;
        size_t pos = buf.size();
        buf.resize(pos + n);
        std::memcpy(buf.data() + pos, p, n);
    }

    void write_str(const std::string &s) {
        uint32_t len = static_cast<uint32_t>(s.size());
        write_pod(len);
        write_bytes(s.data(), len);
    }

    void write_str_vec(const std::vector<std::string> &v) {
        uint32_t n = static_cast<uint32_t>(v.size());
        write_pod(n);
        for (const auto &s : v) write_str(s);
    }

    void write_i32_vec(const std::vector<int32_t> &v) {
        uint32_t n = static_cast<uint32_t>(v.size());
        write_pod(n);
        if (n > 0) write_bytes(v.data(), n * sizeof(int32_t));
    }

    void write_u32_vec(const std::vector<uint32_t> &v) {
        uint32_t n = static_cast<uint32_t>(v.size());
        write_pod(n);
        if (n > 0) write_bytes(v.data(), n * sizeof(uint32_t));
    }

    void write_f32_vec(const std::vector<float> &v) {
        uint32_t n = static_cast<uint32_t>(v.size());
        write_pod(n);
        if (n > 0) write_bytes(v.data(), n * sizeof(float));
    }
};

struct BinReader {
    const uint8_t *data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    bool ok = true;

    template <typename T>
    T read_pod() {
        T v{};
        if (pos + sizeof(T) > size) {
            ok = false;
            return v;
        }
        std::memcpy(&v, data + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }

    void read_bytes(void *dst, size_t n) {
        if (pos + n > size) {
            ok = false;
            return;
        }
        if (n > 0) std::memcpy(dst, data + pos, n);
        pos += n;
    }

    std::string read_str() {
        uint32_t len = read_pod<uint32_t>();
        if (!ok || pos + len > size || len > (1u << 22)) {
            ok = false;
            return {};
        }
        std::string s(reinterpret_cast<const char *>(data + pos), len);
        pos += len;
        return s;
    }

    std::vector<std::string> read_str_vec() {
        uint32_t n = read_pod<uint32_t>();
        std::vector<std::string> out;
        if (!ok || n > 100000) { ok = false; return out; }
        out.reserve(n);
        for (uint32_t i = 0; i < n; ++i) out.push_back(read_str());
        return out;
    }

    std::vector<int32_t> read_i32_vec() {
        uint32_t n = read_pod<uint32_t>();
        std::vector<int32_t> out;
        if (!ok || n > 1000000 || pos + n * sizeof(int32_t) > size) { ok = false; return out; }
        out.resize(n);
        if (n > 0) read_bytes(out.data(), n * sizeof(int32_t));
        return out;
    }

    std::vector<uint32_t> read_u32_vec() {
        uint32_t n = read_pod<uint32_t>();
        std::vector<uint32_t> out;
        if (!ok || n > 2000000 || pos + n * sizeof(uint32_t) > size) { ok = false; return out; }
        out.resize(n);
        if (n > 0) read_bytes(out.data(), n * sizeof(uint32_t));
        return out;
    }

    std::vector<float> read_f32_vec() {
        uint32_t n = read_pod<uint32_t>();
        std::vector<float> out;
        if (!ok || n > 1000000 || pos + n * sizeof(float) > size) { ok = false; return out; }
        out.resize(n);
        if (n > 0) read_bytes(out.data(), n * sizeof(float));
        return out;
    }
};

PackedByteArray zstd_compress_framed(const uint8_t *raw_ptr, size_t raw_size) {
    PackedByteArray raw;
    raw.resize(static_cast<int64_t>(raw_size));
    if (raw_size > 0) std::memcpy(raw.ptrw(), raw_ptr, raw_size);
    PackedByteArray comp = raw.compress(FileAccess::COMPRESSION_ZSTD);
    PackedByteArray out;
    out.resize(4 + comp.size());
    uint32_t orig_sz = static_cast<uint32_t>(raw_size);
    std::memcpy(out.ptrw(), &orig_sz, 4);
    if (comp.size() > 0) std::memcpy(out.ptrw() + 4, comp.ptr(), static_cast<size_t>(comp.size()));
    return out;
}

PackedByteArray zstd_decompress_framed(const PackedByteArray &framed) {
    if (framed.size() <= 4) return PackedByteArray();
    uint32_t orig_sz = 0;
    std::memcpy(&orig_sz, framed.ptr(), 4);
    if (orig_sz == 0 || orig_sz > (256u * 1024u * 1024u)) return PackedByteArray();
    PackedByteArray body = framed.slice(4);
    return body.decompress(static_cast<int64_t>(orig_sz), FileAccess::COMPRESSION_ZSTD);
}

Ref<Image> load_png_clean(const String &path) {
    if (!FileAccess::file_exists(path)) return Ref<Image>();
    Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
    if (!f.is_valid()) return Ref<Image>();
    PackedByteArray buf = f->get_buffer(f->get_length());
    Ref<Image> img;
    img.instantiate();
    if (img->load_png_from_buffer(buf) != OK) return Ref<Image>();
    return img;
}

uint32_t parse_hex_color(const std::string &hex, uint32_t fallback = 0x4A90E2) {
    if (hex.empty()) return fallback;
    std::string s = (hex[0] == '#') ? hex.substr(1) : hex;
    if (s.size() < 6) return fallback;
    try {
        return static_cast<uint32_t>(std::stoul(s.substr(0, 6), nullptr, 16));
    } catch (...) {
        return fallback;
    }
}

std::string color_to_hex(uint32_t rgb) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X", rgb & 0xFFFFFFu);
    return std::string(buf);
}

std::string war_goal_to_ru(const std::string &goal) {
    if (goal == "regime_change") return "Смена режима";
    if (goal == "colony") return "Превращение в колонию";
    return "Захват территорий";
}

std::string gov_to_ru(const std::string &gov) {
    if (gov == "democracy") return "Демократия";
    if (gov == "authoritarian") return "Авторитаризм";
    if (gov == "communism") return "Коммунизм";
    if (gov == "monarchy") return "Монархия";
    if (gov == "technocracy") return "Технократия";
    if (gov == "theocracy") return "Теократия";
    return "Авторитаризм";
}

bool point_in_polygon(float px, float py, const std::vector<float> &vx, const std::vector<float> &vy) {
    size_t n = vx.size();
    if (n < 3) return false;
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        if ((vy[i] > py) != (vy[j] > py)) {
            float dy = vy[j] - vy[i];
            float x_int = vx[i] + (vx[j] - vx[i]) * (py - vy[i]) / dy;
            if (px < x_int) inside = !inside;
        }
    }
    return inside;
}

float dist_point_to_segment_sq(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax;
    float dy = by - ay;
    float len_sq = dx * dx + dy * dy;
    float t = (len_sq > 1e-6f) ? std::clamp(((px - ax) * dx + (py - ay) * dy) / len_sq, 0.0f, 1.0f) : 0.0f;
    float qx = ax + t * dx;
    float qy = ay + t * dy;
    float ex = px - qx;
    float ey = py - qy;
    return ex * ex + ey * ey;
}

float hash2d(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x * 374761393 + y * 668265263 + seed * 1442695041);
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

float value_noise(float x, float y, int seed) {
    int xi = static_cast<int>(std::floor(x));
    int yi = static_cast<int>(std::floor(y));
    float xf = x - static_cast<float>(xi);
    float yf = y - static_cast<float>(yi);
    float u = xf * xf * (3.0f - 2.0f * xf);
    float v = yf * yf * (3.0f - 2.0f * yf);
    float a = hash2d(xi, yi, seed);
    float b = hash2d(xi + 1, yi, seed);
    float c = hash2d(xi, yi + 1, seed);
    float d = hash2d(xi + 1, yi + 1, seed);
    return (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + d * u) * v;
}

float fbm(float x, float y, int seed) {
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    for (int i = 0; i < 5; ++i) {
        sum += amp * value_noise(x * freq, y * freq, seed + i * 97);
        freq *= 2.05f;
        amp *= 0.5f;
    }
    return sum;
}

} // namespace

PixelWarSim::PixelWarSim() = default;

void PixelWarSim::_bind_methods() {
    ClassDB::bind_method(D_METHOD("is_initialized"), &PixelWarSim::is_initialized);
    ClassDB::bind_method(D_METHOD("set_human_country", "cid"), &PixelWarSim::set_human_country);
    ClassDB::bind_method(D_METHOD("set_human_countries", "cids"), &PixelWarSim::set_human_countries);
    ClassDB::bind_method(D_METHOD("set_country_co_op_members", "country_id", "owner_peer", "member_peers"),
                         &PixelWarSim::set_country_co_op_members);
    ClassDB::bind_method(D_METHOD("is_peer_authorized_for_country", "country_id", "peer_id"),
                         &PixelWarSim::is_peer_authorized_for_country);
    ClassDB::bind_method(D_METHOD("set_random_seed", "seed"), &PixelWarSim::set_random_seed);
    ClassDB::bind_method(D_METHOD("generate_entropy_seed"), &PixelWarSim::generate_entropy_seed);
    ClassDB::bind_method(D_METHOD("set_dynamic_world_mode", "enabled"), &PixelWarSim::set_dynamic_world_mode);
    ClassDB::bind_method(D_METHOD("is_dynamic_world_mode"), &PixelWarSim::is_dynamic_world_mode);
    ClassDB::bind_method(D_METHOD("get_ai_doctrine_info", "country_id"), &PixelWarSim::get_ai_doctrine_info);
    ClassDB::bind_method(D_METHOD("sanitize_land_units_off_water"), &PixelWarSim::sanitize_land_units_off_water);
    ClassDB::bind_method(D_METHOD("count_land_units_on_water"), &PixelWarSim::count_land_units_on_water);
    ClassDB::bind_method(D_METHOD("get_terrain_at_cell", "x", "y"), &PixelWarSim::get_terrain_at_cell);
    ClassDB::bind_method(D_METHOD("get_human_country"), &PixelWarSim::get_human_country);
    ClassDB::bind_method(D_METHOD("set_difficulty", "diff"), &PixelWarSim::set_difficulty);

    ClassDB::bind_method(D_METHOD("load_baked_world", "ownership_png_path", "regions_png_path",
                                  "terrain_png_path", "metadata_json_path", "tech_json_path",
                                  "units_json_path", "diff"),
                         &PixelWarSim::load_baked_world);
    ClassDB::bind_method(D_METHOD("generate_procedural_world", "seed", "width", "height",
                                  "num_countries", "tech_json_path", "units_json_path", "diff"),
                         &PixelWarSim::generate_procedural_world);

    ClassDB::bind_method(D_METHOD("create_custom_country", "passport_dict"), &PixelWarSim::create_custom_country);
    ClassDB::bind_method(D_METHOD("create_custom_region", "country_id", "region_name", "city_name",
                                  "cx", "cy", "is_capital"),
                         &PixelWarSim::create_custom_region);
    ClassDB::bind_method(D_METHOD("editor_paint_territory", "country_id", "region_id", "cx", "cy",
                                  "radius", "terrain_override"),
                         &PixelWarSim::editor_paint_territory);
    ClassDB::bind_method(D_METHOD("editor_carve_lasso_country", "country_id", "region_id", "polygon"),
                         &PixelWarSim::editor_carve_lasso_country);
    ClassDB::bind_method(D_METHOD("editor_rename_region_and_city", "region_id", "region_name",
                                  "city_name", "set_capital", "cap_x", "cap_y"),
                         &PixelWarSim::editor_rename_region_and_city);
    ClassDB::bind_method(D_METHOD("cmd_update_country_passport", "country_id", "passport"),
                         &PixelWarSim::cmd_update_country_passport);

    ClassDB::bind_method(D_METHOD("step_tick"), &PixelWarSim::step_tick);
    ClassDB::bind_method(D_METHOD("get_sim_tick"), &PixelWarSim::get_sim_tick);
    ClassDB::bind_method(D_METHOD("set_perf_profiling", "enabled"), &PixelWarSim::set_perf_profiling);
    ClassDB::bind_method(D_METHOD("get_perf_breakdown"), &PixelWarSim::get_perf_breakdown);
    ClassDB::bind_method(D_METHOD("cmd_build_in_region", "country_id", "region_id", "building_type", "count"),
                         &PixelWarSim::cmd_build_in_region);
    ClassDB::bind_method(D_METHOD("cmd_build_in_region_by", "country_id", "region_id", "building_type", "count", "by_nick"),
                         &PixelWarSim::cmd_build_in_region_by);
    ClassDB::bind_method(D_METHOD("get_construction_queue", "country_id"),
                         &PixelWarSim::get_construction_queue);
    ClassDB::bind_method(D_METHOD("get_unit_production_queue", "country_id"),
                         &PixelWarSim::get_unit_production_queue);
    ClassDB::bind_method(D_METHOD("cmd_start_research", "country_id", "tech_id"), &PixelWarSim::cmd_start_research);
    ClassDB::bind_method(D_METHOD("cmd_start_research_by", "country_id", "tech_id", "by_nick"), &PixelWarSim::cmd_start_research_by);
    ClassDB::bind_method(D_METHOD("cmd_queue_research", "country_id", "tech_id", "by_nick"), &PixelWarSim::cmd_queue_research, DEFVAL(String("")));
    ClassDB::bind_method(D_METHOD("cmd_dequeue_research", "country_id", "tech_id"), &PixelWarSim::cmd_dequeue_research);
    ClassDB::bind_method(D_METHOD("cmd_cancel_research", "country_id"), &PixelWarSim::cmd_cancel_research);
    ClassDB::bind_method(D_METHOD("cmd_train_unit", "country_id", "unit_type", "region_id", "variant_name"),
                         &PixelWarSim::cmd_train_unit);
    ClassDB::bind_method(D_METHOD("cmd_train_unit_ex", "country_id", "unit_type", "region_id", "variant_name"),
                         &PixelWarSim::cmd_train_unit_ex);
    ClassDB::bind_method(D_METHOD("cmd_train_unit_batch", "country_id", "unit_type", "region_id", "variant_name", "count"),
                         &PixelWarSim::cmd_train_unit_batch);
    ClassDB::bind_method(D_METHOD("find_nearest_transport_for_units", "country_id", "unit_ids"),
                         &PixelWarSim::find_nearest_transport_for_units);
    ClassDB::bind_method(D_METHOD("find_nearby_land_units_for_ship", "country_id", "ship_id", "max_count"),
                         &PixelWarSim::find_nearby_land_units_for_ship, DEFVAL(5));
    ClassDB::bind_method(D_METHOD("get_last_train_error"), &PixelWarSim::get_last_train_error);
    ClassDB::bind_method(D_METHOD("cmd_submit_lasso_order", "country_id", "polygon", "arrow_mode"),
                         &PixelWarSim::cmd_submit_lasso_order);
    ClassDB::bind_method(D_METHOD("cmd_submit_lasso_for_units", "country_id", "polygon", "arrow_mode", "unit_ids"),
                         &PixelWarSim::cmd_submit_lasso_for_units);
    ClassDB::bind_method(D_METHOD("get_lasso_preview_info", "country_id", "polygon", "arrow_mode"),
                         &PixelWarSim::get_lasso_preview_info);
    ClassDB::bind_method(D_METHOD("cmd_clear_lasso_orders", "country_id"), &PixelWarSim::cmd_clear_lasso_orders);
    ClassDB::bind_method(D_METHOD("can_land_unit_enter_country", "unit_cid", "territory_cid"),
                         &PixelWarSim::can_land_unit_enter_country);
    ClassDB::bind_method(D_METHOD("cmd_move_unit", "country_id", "unit_id", "tx", "ty"), &PixelWarSim::cmd_move_unit);
    ClassDB::bind_method(D_METHOD("cmd_move_units_group", "country_id", "unit_ids", "tx", "ty"),
                         &PixelWarSim::cmd_move_units_group);
    ClassDB::bind_method(D_METHOD("cmd_stop_units", "country_id", "unit_ids"),
                         &PixelWarSim::cmd_stop_units);
    ClassDB::bind_method(D_METHOD("cmd_launch_nuke", "country_id", "tx", "ty", "strategic"),
                         &PixelWarSim::cmd_launch_nuke);
    ClassDB::bind_method(D_METHOD("get_nuke_launch_preview", "country_id", "tx", "ty", "strategic"),
                         &PixelWarSim::get_nuke_launch_preview);
    ClassDB::bind_method(D_METHOD("get_active_missiles_snapshot"), &PixelWarSim::get_active_missiles_snapshot);
    ClassDB::bind_method(D_METHOD("get_fallout_zones_snapshot"), &PixelWarSim::get_fallout_zones_snapshot);
    ClassDB::bind_method(D_METHOD("get_cell_fallout_level", "x", "y"), &PixelWarSim::get_cell_fallout_level);
    ClassDB::bind_method(D_METHOD("cmd_set_air_mission", "country_id", "unit_ids", "mission", "tx", "ty"),
                         &PixelWarSim::cmd_set_air_mission);
    ClassDB::bind_method(D_METHOD("cmd_embark_units", "country_id", "unit_ids", "ship_id"),
                         &PixelWarSim::cmd_embark_units);
    ClassDB::bind_method(D_METHOD("cmd_disembark_ship", "country_id", "ship_id", "tx", "ty"),
                         &PixelWarSim::cmd_disembark_ship);
    ClassDB::bind_method(D_METHOD("cmd_naval_escort", "country_id", "ship_ids", "target_ship_id"),
                         &PixelWarSim::cmd_naval_escort);
    ClassDB::bind_method(D_METHOD("cmd_naval_blockade", "country_id", "ship_ids", "tx", "ty"),
                         &PixelWarSim::cmd_naval_blockade);
    ClassDB::bind_method(D_METHOD("cmd_create_trade_route", "country_id", "ship_id", "port_a_rid", "port_b_rid"),
                         &PixelWarSim::cmd_create_trade_route);
    ClassDB::bind_method(D_METHOD("cmd_cancel_trade_route", "country_id", "route_id"),
                         &PixelWarSim::cmd_cancel_trade_route);
    ClassDB::bind_method(D_METHOD("get_maritime_trade_routes", "country_id"),
                         &PixelWarSim::get_maritime_trade_routes, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("get_relations", "a", "b"), &PixelWarSim::get_relations);
    ClassDB::bind_method(D_METHOD("evaluate_diplomacy_proposal", "actor_id", "target_id", "proposal_type"),
                         &PixelWarSim::evaluate_diplomacy_proposal);
    ClassDB::bind_method(D_METHOD("cmd_diplomacy_action", "actor_id", "target_id", "action_type", "extra"),
                         &PixelWarSim::cmd_diplomacy_action);
    ClassDB::bind_method(D_METHOD("cmd_diplomacy_action_ex", "actor_id", "target_id", "action_type", "extra"),
                         &PixelWarSim::cmd_diplomacy_action_ex);
    ClassDB::bind_method(D_METHOD("cmd_join_ally_war", "actor_id", "ally_id", "enemy_id"), &PixelWarSim::cmd_join_ally_war, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("cmd_kick_alliance_member", "actor_id", "alliance_id", "target_cid"), &PixelWarSim::cmd_kick_alliance_member);
    ClassDB::bind_method(D_METHOD("cmd_leave_alliance", "actor_id", "alliance_id"), &PixelWarSim::cmd_leave_alliance, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("cmd_respond_diplo_proposal", "responder_id", "prop_id", "accept"), &PixelWarSim::cmd_respond_diplo_proposal);
    ClassDB::bind_method(D_METHOD("get_pending_diplo_proposals", "country_id"), &PixelWarSim::get_pending_diplo_proposals);
    ClassDB::bind_method(D_METHOD("cmd_send_expeditionary_corps", "sender_id", "ally_id", "unit_ids", "count"),
                         &PixelWarSim::cmd_send_expeditionary_corps);
    ClassDB::bind_method(D_METHOD("cmd_send_ally_subsidy", "sender_id", "ally_id", "money_cents", "steel_units", "fuel_units", "equip_unit_type"),
                         &PixelWarSim::cmd_send_ally_subsidy);
    ClassDB::bind_method(D_METHOD("count_expeditionary_units", "owner_id", "host_id"), &PixelWarSim::count_expeditionary_units);
    ClassDB::bind_method(D_METHOD("is_country_human_controlled", "cid"), &PixelWarSim::is_country_human_controlled);
    ClassDB::bind_method(D_METHOD("cmd_create_alliance", "leader_id", "name", "emblem", "color_hex"),
                         &PixelWarSim::cmd_create_alliance);
    ClassDB::bind_method(D_METHOD("cmd_set_government_and_laws", "country_id", "gov",
                                  "conscription_law", "tax_law"),
                         &PixelWarSim::cmd_set_government_and_laws);
    ClassDB::bind_method(D_METHOD("cmd_create_unit_variant", "country_id", "base_type", "name",
                                  "atk_mult", "def_mult", "spd_mult"),
                         &PixelWarSim::cmd_create_unit_variant);
    ClassDB::bind_method(D_METHOD("cmd_suppress_colony", "overlord_id", "colony_id"),
                         &PixelWarSim::cmd_suppress_colony);

    // Selective Population Mobilization
    ClassDB::bind_method(D_METHOD("get_mobilization_preview", "country_id", "delta_count"),
                         &PixelWarSim::get_mobilization_preview);
    ClassDB::bind_method(D_METHOD("cmd_mobilize_citizens", "country_id", "count"),
                         &PixelWarSim::cmd_mobilize_citizens);
    ClassDB::bind_method(D_METHOD("cmd_demobilize_citizens", "country_id", "count"),
                         &PixelWarSim::cmd_demobilize_citizens);

    // Chunked & Full GPU Texture Exports
    ClassDB::bind_method(D_METHOD("get_grid_size"), &PixelWarSim::get_grid_size);
    ClassDB::bind_method(D_METHOD("get_chunk_grid"), &PixelWarSim::get_chunk_grid);
    ClassDB::bind_method(D_METHOD("get_chunk_rect", "cx", "cy"), &PixelWarSim::get_chunk_rect);
    ClassDB::bind_method(D_METHOD("pop_dirty_chunks"), &PixelWarSim::pop_dirty_chunks);
    ClassDB::bind_method(D_METHOD("pop_dirty_region_chunks"), &PixelWarSim::pop_dirty_region_chunks);
    ClassDB::bind_method(D_METHOD("get_ownership_chunk_rgba8", "cx", "cy"), &PixelWarSim::get_ownership_chunk_rgba8);
    ClassDB::bind_method(D_METHOD("get_regions_chunk_rg8", "cx", "cy"), &PixelWarSim::get_regions_chunk_rg8);

    ClassDB::bind_method(D_METHOD("get_ownership_rgba8"), &PixelWarSim::get_ownership_rgba8);
    ClassDB::bind_method(D_METHOD("get_regions_rgba8"), &PixelWarSim::get_regions_rgba8);
    ClassDB::bind_method(D_METHOD("get_regions_rg8"), &PixelWarSim::get_regions_rg8);
    ClassDB::bind_method(D_METHOD("get_country_palette_rgba8"), &PixelWarSim::get_country_palette_rgba8);
    ClassDB::bind_method(D_METHOD("consume_map_dirty"), &PixelWarSim::consume_map_dirty);
    ClassDB::bind_method(D_METHOD("consume_regions_dirty"), &PixelWarSim::consume_regions_dirty);
    ClassDB::bind_method(D_METHOD("consume_palette_dirty"), &PixelWarSim::consume_palette_dirty);

    ClassDB::bind_method(D_METHOD("get_country_at_cell", "x", "y"), &PixelWarSim::get_country_at_cell);
    ClassDB::bind_method(D_METHOD("get_region_at_cell", "x", "y"), &PixelWarSim::get_region_at_cell);
    ClassDB::bind_method(D_METHOD("get_world_summary"), &PixelWarSim::get_world_summary);
    ClassDB::bind_method(D_METHOD("get_country_info", "country_id"), &PixelWarSim::get_country_info);
    ClassDB::bind_method(D_METHOD("get_all_countries_summary"), &PixelWarSim::get_all_countries_summary);
    ClassDB::bind_method(D_METHOD("get_country_regions", "country_id"), &PixelWarSim::get_country_regions);
    ClassDB::bind_method(D_METHOD("get_all_regions_map_markers"), &PixelWarSim::get_all_regions_map_markers);
    ClassDB::bind_method(D_METHOD("get_region_info", "region_id"), &PixelWarSim::get_region_info);
    ClassDB::bind_method(D_METHOD("get_tech_tree_for_country", "country_id"), &PixelWarSim::get_tech_tree_for_country);
    ClassDB::bind_method(D_METHOD("get_unit_catalog_for_country", "country_id"), &PixelWarSim::get_unit_catalog_for_country);
    ClassDB::bind_method(D_METHOD("get_alliances_list"), &PixelWarSim::get_alliances_list);
    ClassDB::bind_method(D_METHOD("get_units_snapshot"), &PixelWarSim::get_units_snapshot);
    ClassDB::bind_method(D_METHOD("get_active_battles"), &PixelWarSim::get_active_battles);
    ClassDB::bind_method(D_METHOD("get_active_lasso_orders"), &PixelWarSim::get_active_lasso_orders);
    ClassDB::bind_method(D_METHOD("pop_recent_events"), &PixelWarSim::pop_recent_events);
    ClassDB::bind_method(D_METHOD("pop_recent_events_for_player", "player_cid"), &PixelWarSim::pop_recent_events_for_player);
    ClassDB::bind_method(D_METHOD("pop_combat_vfx_events"), &PixelWarSim::pop_combat_vfx_events);
    ClassDB::bind_method(D_METHOD("get_spawn_queue_badges", "country_id"), &PixelWarSim::get_spawn_queue_badges, DEFVAL(0));

    ClassDB::bind_method(D_METHOD("get_hud_fast_snapshot", "country_id"), &PixelWarSim::get_hud_fast_snapshot);
    ClassDB::bind_method(D_METHOD("get_country_hover_info", "cid", "rid"), &PixelWarSim::get_country_hover_info);
    ClassDB::bind_method(D_METHOD("is_country_ally_with_player", "cid"), &PixelWarSim::is_country_ally_with_player);
    ClassDB::bind_method(D_METHOD("get_region_coords_by_ids", "region_ids"), &PixelWarSim::get_region_coords_by_ids);
    ClassDB::bind_method(D_METHOD("get_regions_and_bases_version"), &PixelWarSim::get_regions_and_bases_version);
    ClassDB::bind_method(D_METHOD("get_closest_battle_to", "world_pos", "map_scale"), &PixelWarSim::get_closest_battle_to);
    ClassDB::bind_method(D_METHOD("get_player_lasso_orders", "country_id"), &PixelWarSim::get_player_lasso_orders);
    ClassDB::bind_method(D_METHOD("filter_alive_open_units", "unit_ids"), &PixelWarSim::filter_alive_open_units);
    ClassDB::bind_method(D_METHOD("get_units_by_ids", "unit_ids"), &PixelWarSim::get_units_by_ids);
    ClassDB::bind_method(D_METHOD("select_units_in_rect", "player_cid", "world_rect", "map_scale"), &PixelWarSim::select_units_in_rect);
    ClassDB::bind_method(D_METHOD("pick_tactical_entity_at", "world_pos", "zoom", "player_cid", "rmb_base_only"), &PixelWarSim::pick_tactical_entity_at);
    ClassDB::bind_method(D_METHOD("render_init_atlases", "sprite_atlas_rid", "sprite_uv_min", "sprite_uv_max",
                                  "flag_atlas_rid", "flag_cids", "flag_uv_min", "flag_uv_max", "font"),
                         &PixelWarSim::render_init_atlases);
    ClassDB::bind_method(D_METHOD("render_reset_visuals"), &PixelWarSim::render_reset_visuals);
    ClassDB::bind_method(D_METHOD("render_step_and_draw_tactical", "canvas_item", "delta", "time_sec",
                                  "cam_rect", "zoom", "map_scale", "player_cid", "mouse_world",
                                  "selected_unit_ids", "force_redraw"),
                         &PixelWarSim::render_step_and_draw_tactical);

    ClassDB::bind_method(D_METHOD("get_wars_analyzer_data"), &PixelWarSim::get_wars_analyzer_data);
    ClassDB::bind_method(D_METHOD("get_pending_peace_conferences", "country_id"), &PixelWarSim::get_pending_peace_conferences);
    ClassDB::bind_method(D_METHOD("get_peace_conference_preview", "winner_id", "loser_id"), &PixelWarSim::get_peace_conference_preview);
    ClassDB::bind_method(D_METHOD("cmd_sign_peace_treaty", "actor_id", "target_id", "treaty_type"), &PixelWarSim::cmd_sign_peace_treaty);
    ClassDB::bind_method(D_METHOD("get_territory_deal_assets", "country_id", "partner_id"), &PixelWarSim::get_territory_deal_assets);
    ClassDB::bind_method(D_METHOD("preview_deal_lasso_polygon", "proposer_cid", "partner_cid", "polygon", "mode"),
                         &PixelWarSim::preview_deal_lasso_polygon);
    ClassDB::bind_method(D_METHOD("evaluate_territory_deal", "deal"), &PixelWarSim::evaluate_territory_deal);
    ClassDB::bind_method(D_METHOD("cmd_execute_territory_deal", "deal", "force_accept"), &PixelWarSim::cmd_execute_territory_deal, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("get_un_and_charters_info", "country_id"), &PixelWarSim::get_un_and_charters_info);
    ClassDB::bind_method(D_METHOD("cmd_un_propose_resolution", "actor_id", "res_type", "target_cid", "secondary_cid"),
                         &PixelWarSim::cmd_un_propose_resolution);
    ClassDB::bind_method(D_METHOD("cmd_alliance_charter_action", "actor_id", "action_type"),
                         &PixelWarSim::cmd_alliance_charter_action);

    ClassDB::bind_method(D_METHOD("cmd_build_military_base", "country_id", "x", "y"),
                         &PixelWarSim::cmd_build_military_base);
    ClassDB::bind_method(D_METHOD("cmd_build_military_base_by", "country_id", "x", "y", "by_nick"),
                         &PixelWarSim::cmd_build_military_base_by);
    ClassDB::bind_method(D_METHOD("cmd_upgrade_military_base", "country_id", "base_id"),
                         &PixelWarSim::cmd_upgrade_military_base);
    ClassDB::bind_method(D_METHOD("cmd_garrison_units_to_base", "country_id", "unit_ids", "base_id"),
                         &PixelWarSim::cmd_garrison_units_to_base);
    ClassDB::bind_method(D_METHOD("cmd_deploy_units_from_base", "country_id", "base_id", "unit_ids", "deploy_tx", "deploy_ty"),
                         &PixelWarSim::cmd_deploy_units_from_base);
    ClassDB::bind_method(D_METHOD("get_military_bases_snapshot"), &PixelWarSim::get_military_bases_snapshot);
    ClassDB::bind_method(D_METHOD("get_military_base_info", "base_id"), &PixelWarSim::get_military_base_info);

    ClassDB::bind_method(D_METHOD("pop_network_delta"), &PixelWarSim::pop_network_delta);
    ClassDB::bind_method(D_METHOD("apply_network_delta", "bytes"), &PixelWarSim::apply_network_delta);
    ClassDB::bind_method(D_METHOD("serialize_world_bytes"), &PixelWarSim::serialize_world_bytes);
    ClassDB::bind_method(D_METHOD("deserialize_world_bytes", "compressed"), &PixelWarSim::deserialize_world_bytes);
    ClassDB::bind_method(D_METHOD("save_world_to_file", "path"), &PixelWarSim::save_world_to_file);
    ClassDB::bind_method(D_METHOD("save_world_to_file_ex", "path", "meta_dict"), &PixelWarSim::save_world_to_file_ex);
    ClassDB::bind_method(D_METHOD("load_world_from_file", "path"), &PixelWarSim::load_world_from_file);
    ClassDB::bind_method(D_METHOD("inspect_save_file", "path", "verify_crc"), &PixelWarSim::inspect_save_file, DEFVAL(true));
    ClassDB::bind_method(D_METHOD("sanitize_save_slot_name", "raw"), &PixelWarSim::sanitize_save_slot_name);
    ClassDB::bind_method(D_METHOD("is_custom_map"), &PixelWarSim::is_custom_map);
    ClassDB::bind_method(D_METHOD("set_is_custom_map", "v"), &PixelWarSim::set_is_custom_map);
    ClassDB::bind_method(D_METHOD("set_save_meta_players_json", "j"), &PixelWarSim::set_save_meta_players_json);
    ClassDB::bind_method(D_METHOD("get_save_meta_players_json"), &PixelWarSim::get_save_meta_players_json);

    // Geo-economy, Periodic Table (118 + alloys), Trade, Loans, Funds, Sanctions, RelationAnalyzer, AidRequest
    ClassDB::bind_method(D_METHOD("get_periodic_table_catalog"), &PixelWarSim::get_periodic_table_catalog);
    ClassDB::bind_method(D_METHOD("get_resource_strip_snapshot", "country_id"), &PixelWarSim::get_resource_strip_snapshot);
    ClassDB::bind_method(D_METHOD("get_country_economy_snapshot", "country_id"), &PixelWarSim::get_country_economy_snapshot);
    ClassDB::bind_method(D_METHOD("get_world_market_snapshot", "viewer_cid"), &PixelWarSim::get_world_market_snapshot);
    ClassDB::bind_method(D_METHOD("get_trade_offers_and_contracts", "country_id"), &PixelWarSim::get_trade_offers_and_contracts);
    ClassDB::bind_method(D_METHOD("get_trade_corridors_for_map", "viewer_cid"), &PixelWarSim::get_trade_corridors_for_map);
    ClassDB::bind_method(D_METHOD("get_finance_and_funds_snapshot", "country_id"), &PixelWarSim::get_finance_and_funds_snapshot);
    ClassDB::bind_method(D_METHOD("get_sanctions_and_freezes_snapshot", "country_id"), &PixelWarSim::get_sanctions_and_freezes_snapshot);
    ClassDB::bind_method(D_METHOD("get_relation_dossier", "viewer_cid", "target_cid"), &PixelWarSim::get_relation_dossier);
    ClassDB::bind_method(D_METHOD("preview_diplomatic_action", "actor_id", "target_id", "action_type", "magnitude"),
                         &PixelWarSim::preview_diplomatic_action);
    ClassDB::bind_method(D_METHOD("get_aid_requests_snapshot", "country_id"), &PixelWarSim::get_aid_requests_snapshot);

    ClassDB::bind_method(D_METHOD("cmd_set_fiscal_policy", "country_id", "tax_pct", "mil_pct", "social_pct",
                                  "infra_pct", "subsidy_pct", "auto_import"),
                         &PixelWarSim::cmd_set_fiscal_policy);
    ClassDB::bind_method(D_METHOD("cmd_issue_currency_emission", "country_id", "amount_cents"),
                         &PixelWarSim::cmd_issue_currency_emission);
    ClassDB::bind_method(D_METHOD("cmd_set_trade_policy", "country_id", "base_tariff_bps", "transit_fee_bps",
                                  "partner_id", "partner_tariff_bps", "export_ban_cid", "ban_val",
                                  "close_transit_cid", "close_val"),
                         &PixelWarSim::cmd_set_trade_policy);
    ClassDB::bind_method(D_METHOD("cmd_upgrade_pipeline", "country_id"), &PixelWarSim::cmd_upgrade_pipeline);
    ClassDB::bind_method(D_METHOD("cmd_create_or_join_customs_union", "country_id", "name", "join_union_id", "ext_tariff_bps"),
                         &PixelWarSim::cmd_create_or_join_customs_union);
    ClassDB::bind_method(D_METHOD("cmd_spot_trade", "country_id", "commodity_id", "qty_units", "is_buy"),
                         &PixelWarSim::cmd_spot_trade);

    ClassDB::bind_method(D_METHOD("cmd_propose_trade_offer", "actor_id", "offer_dict"), &PixelWarSim::cmd_propose_trade_offer);
    ClassDB::bind_method(D_METHOD("cmd_counter_trade_offer", "actor_id", "offer_id", "counter_dict"), &PixelWarSim::cmd_counter_trade_offer);
    ClassDB::bind_method(D_METHOD("cmd_respond_trade_offer", "actor_id", "offer_id", "accept"), &PixelWarSim::cmd_respond_trade_offer);
    ClassDB::bind_method(D_METHOD("cmd_cancel_trade_contract", "actor_id", "contract_id"), &PixelWarSim::cmd_cancel_trade_contract);

    ClassDB::bind_method(D_METHOD("cmd_take_domestic_loan", "country_id", "amount_cents", "term_days", "monetize_cb"),
                         &PixelWarSim::cmd_take_domestic_loan);
    ClassDB::bind_method(D_METHOD("cmd_repay_loan_early", "country_id", "loan_id", "pay_cents"),
                         &PixelWarSim::cmd_repay_loan_early);
    ClassDB::bind_method(D_METHOD("cmd_propose_external_loan", "actor_id", "loan_dict"), &PixelWarSim::cmd_propose_external_loan);
    ClassDB::bind_method(D_METHOD("cmd_counter_external_loan", "actor_id", "loan_id", "counter_dict"), &PixelWarSim::cmd_counter_external_loan);
    ClassDB::bind_method(D_METHOD("cmd_respond_external_loan", "actor_id", "loan_id", "accept"), &PixelWarSim::cmd_respond_external_loan);
    ClassDB::bind_method(D_METHOD("cmd_restructure_loan", "actor_id", "loan_id", "extra_days", "new_rate_bps", "haircut_pct"),
                         &PixelWarSim::cmd_restructure_loan);
    ClassDB::bind_method(D_METHOD("cmd_default_loan", "borrower_id", "loan_id"), &PixelWarSim::cmd_default_loan);

    ClassDB::bind_method(D_METHOD("cmd_deposit_foreign_reserve", "owner_id", "custodian_id", "is_gold", "amount"),
                         &PixelWarSim::cmd_deposit_foreign_reserve);
    ClassDB::bind_method(D_METHOD("cmd_withdraw_foreign_reserve", "owner_id", "deposit_id", "amount"),
                         &PixelWarSim::cmd_withdraw_foreign_reserve);
    ClassDB::bind_method(D_METHOD("cmd_switch_clearing_network", "country_id", "network_id"),
                         &PixelWarSim::cmd_switch_clearing_network);

    ClassDB::bind_method(D_METHOD("cmd_create_fund", "owner_id", "name", "kind", "strategy",
                                  "custodian_hub_id", "auto_bps", "voting_mode"),
                         &PixelWarSim::cmd_create_fund);
    ClassDB::bind_method(D_METHOD("cmd_fund_transfer", "country_id", "fund_id", "is_deposit", "is_gold", "amount"),
                         &PixelWarSim::cmd_fund_transfer);
    ClassDB::bind_method(D_METHOD("cmd_fund_propose_tranche", "proposer_id", "fund_id", "recipient_id", "tranche_kind", "amount_cents"),
                         &PixelWarSim::cmd_fund_propose_tranche);
    ClassDB::bind_method(D_METHOD("cmd_fund_vote_tranche", "voter_id", "fund_id", "prop_id", "vote_yes"),
                         &PixelWarSim::cmd_fund_vote_tranche);

    ClassDB::bind_method(D_METHOD("cmd_impose_sanctions", "issuer_id", "target_id", "flags", "is_counter", "require_gold"),
                         &PixelWarSim::cmd_impose_sanctions);
    ClassDB::bind_method(D_METHOD("cmd_lift_sanctions", "issuer_id", "target_id"), &PixelWarSim::cmd_lift_sanctions);
    ClassDB::bind_method(D_METHOD("cmd_manage_frozen_asset", "custodian_id", "frozen_id", "action", "beneficiary_cid", "target_fund_id"),
                         &PixelWarSim::cmd_manage_frozen_asset);

    ClassDB::bind_method(D_METHOD("cmd_substantive_diplomacy", "actor_id", "target_id", "action_kind", "params"),
                         &PixelWarSim::cmd_substantive_diplomacy);
    ClassDB::bind_method(D_METHOD("cmd_create_aid_request", "requester_id", "recipient_id", "wanted_flags",
                                  "comm_id", "comm_qty", "money_cents", "divisions"),
                         &PixelWarSim::cmd_create_aid_request);
    ClassDB::bind_method(D_METHOD("cmd_respond_aid_request", "responder_id", "req_id", "response"),
                         &PixelWarSim::cmd_respond_aid_request);
    ClassDB::bind_method(D_METHOD("cmd_recall_expeditionary", "owner_id", "host_id"),
                         &PixelWarSim::cmd_recall_expeditionary);
    ClassDB::bind_method(D_METHOD("cmd_sign_peace_treaty_ex", "actor_id", "target_id", "treaty_type", "clauses"),
                         &PixelWarSim::cmd_sign_peace_treaty_ex);
    ClassDB::bind_method(D_METHOD("get_country_fear_profile", "viewer_cid", "target_cid"),
                         &PixelWarSim::get_country_fear_profile);
    ClassDB::bind_method(D_METHOD("evaluate_ultimatum", "actor_id", "target_id", "demand"),
                         &PixelWarSim::evaluate_ultimatum);
    ClassDB::bind_method(D_METHOD("cmd_issue_ultimatum", "actor_id", "target_id", "demand"),
                         &PixelWarSim::cmd_issue_ultimatum);
    ClassDB::bind_method(D_METHOD("cmd_respond_ultimatum", "responder_id", "ultimatum_id", "accept"),
                         &PixelWarSim::cmd_respond_ultimatum);
    ClassDB::bind_method(D_METHOD("get_ultimatums_snapshot", "country_id"),
                         &PixelWarSim::get_ultimatums_snapshot);
    ClassDB::bind_method(D_METHOD("preview_transfer_offer", "sender_id", "offer_dict"),
                         &PixelWarSim::preview_transfer_offer);
    ClassDB::bind_method(D_METHOD("cmd_send_transfer_offer", "sender_id", "offer_dict"),
                         &PixelWarSim::cmd_send_transfer_offer);
    ClassDB::bind_method(D_METHOD("cmd_respond_transfer_offer", "responder_id", "offer_id", "accept", "override_qty", "override_money_cents"),
                         &PixelWarSim::cmd_respond_transfer_offer, DEFVAL(-1), DEFVAL(-1));
    ClassDB::bind_method(D_METHOD("get_transfer_offers_snapshot", "country_id"),
                         &PixelWarSim::get_transfer_offers_snapshot);

    ClassDB::bind_method(D_METHOD("set_show_trade_routes_layer", "enabled"), &PixelWarSim::set_show_trade_routes_layer);
    ClassDB::bind_method(D_METHOD("get_show_trade_routes_layer"), &PixelWarSim::get_show_trade_routes_layer);
    ClassDB::bind_method(D_METHOD("verify_ledger_conservation"), &PixelWarSim::verify_ledger_conservation);
    ClassDB::bind_method(D_METHOD("compute_state_hash"), &PixelWarSim::compute_state_hash);

    ClassDB::bind_method(D_METHOD("get_protocol_version"), &PixelWarSim::get_protocol_version);
    ClassDB::bind_method(D_METHOD("get_core_build_hash"), &PixelWarSim::get_core_build_hash);
    ClassDB::bind_method(D_METHOD("set_debug_build_hash_override", "override_hash"), &PixelWarSim::set_debug_build_hash_override);
    ClassDB::bind_method(D_METHOD("get_map_checksum"), &PixelWarSim::get_map_checksum);
    ClassDB::bind_method(D_METHOD("compute_baked_map_checksum", "regions_png_path", "terrain_png_path"), &PixelWarSim::compute_baked_map_checksum);
    ClassDB::bind_method(D_METHOD("get_random_seed"), &PixelWarSim::get_random_seed);
    ClassDB::bind_method(D_METHOD("reset_network_delta_trackers"), &PixelWarSim::reset_network_delta_trackers);
    ClassDB::bind_method(D_METHOD("set_peer_viewport", "peer_id", "min_x", "min_y", "max_x", "max_y", "zoom"),
                         &PixelWarSim::set_peer_viewport);
    ClassDB::bind_method(D_METHOD("clear_peer_sync_state", "peer_id"), &PixelWarSim::clear_peer_sync_state);
    ClassDB::bind_method(D_METHOD("clear_net_ephemeral_events"), &PixelWarSim::clear_net_ephemeral_events);
    ClassDB::bind_method(D_METHOD("pop_reliable_sync_packets", "force_geo_if_dirty"), &PixelWarSim::pop_reliable_sync_packets, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("pop_reliable_sync_packets_ex", "force_geo_if_dirty", "allow_cells_drain", "allow_human_fiscal"),
                         &PixelWarSim::pop_reliable_sync_packets_ex, DEFVAL(false), DEFVAL(true), DEFVAL(true));
    ClassDB::bind_method(D_METHOD("apply_reliable_sync_packet", "bytes"), &PixelWarSim::apply_reliable_sync_packet);
    ClassDB::bind_method(D_METHOD("build_unreliable_unit_slices", "max_slice_bytes"), &PixelWarSim::build_unreliable_unit_slices, DEFVAL(960));
    ClassDB::bind_method(D_METHOD("build_unreliable_unit_slices_for_peer", "peer_id", "max_slice_bytes", "max_slices", "include_meta"),
                         &PixelWarSim::build_unreliable_unit_slices_for_peer, DEFVAL(940), DEFVAL(2), DEFVAL(true));
    ClassDB::bind_method(D_METHOD("apply_unreliable_unit_slice", "bytes"), &PixelWarSim::apply_unreliable_unit_slice);
    ClassDB::bind_method(D_METHOD("predict_local_unit_move", "country_id", "unit_ids", "tx", "ty"),
                         &PixelWarSim::predict_local_unit_move);
    ClassDB::bind_method(D_METHOD("set_client_game_speed", "spd"), &PixelWarSim::set_client_game_speed);
    ClassDB::bind_method(D_METHOD("get_render_unit_positions", "unit_ids"), &PixelWarSim::get_render_unit_positions);
    ClassDB::bind_method(D_METHOD("get_mp_smoothness_telemetry"), &PixelWarSim::get_mp_smoothness_telemetry);
    ClassDB::bind_method(D_METHOD("compute_subsystem_hashes"), &PixelWarSim::compute_subsystem_hashes);

    // Configurable Sandbox+ Mode (SP & MP Authoritative)
    ClassDB::bind_method(D_METHOD("get_sandbox_settings"), &PixelWarSim::get_sandbox_settings);
    ClassDB::bind_method(D_METHOD("cmd_sandbox_set_config", "actor_is_host", "cfg"), &PixelWarSim::cmd_sandbox_set_config);
    ClassDB::bind_method(D_METHOD("cmd_sandbox_spawn_unit", "actor_cid", "target_cid", "unit_type", "wx", "wy", "count", "actor_is_host"),
                         &PixelWarSim::cmd_sandbox_spawn_unit);
    ClassDB::bind_method(D_METHOD("cmd_sandbox_grant_resources", "actor_cid", "target_cid", "op", "amount", "actor_is_host"),
                         &PixelWarSim::cmd_sandbox_grant_resources);
    ClassDB::bind_method(D_METHOD("cmd_sandbox_diplomacy", "actor_cid", "cid_a", "cid_b", "op", "extra_id", "actor_is_host"),
                         &PixelWarSim::cmd_sandbox_diplomacy, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("cmd_sandbox_paint_region", "actor_cid", "target_cid", "wx", "wy", "radius_px", "whole_region", "actor_is_host"),
                         &PixelWarSim::cmd_sandbox_paint_region);
    ClassDB::bind_method(D_METHOD("cmd_sandbox_test_nuke", "actor_cid", "attacker_cid", "wx", "wy", "strategic", "actor_is_host"),
                         &PixelWarSim::cmd_sandbox_test_nuke);
}

void PixelWarSim::set_human_country(int32_t cid) {
    human_country_id = cid;
    if (countries.count(cid)) {
        countries[cid].is_ai = false;
    }
    palette_dirty = true;
}

void PixelWarSim::set_human_countries(const PackedInt32Array &cids) {
    std::unordered_set<int32_t> hum_set;
    for (int i = 0; i < cids.size(); ++i) {
        if (cids[i] > 0) hum_set.insert(cids[i]);
    }
    if (human_country_id > 0) hum_set.insert(human_country_id);
    for (auto &ckv : countries) {
        ckv.second.is_ai = (hum_set.find(ckv.first) == hum_set.end());
    }
    palette_dirty = true;
}

void PixelWarSim::set_country_co_op_members(int32_t country_id, int32_t owner_peer, const PackedInt32Array &member_peers) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return;
    CountryData &c = cit->second;
    c.owner_peer_id = owner_peer;
    c.co_op_peers.clear();
    for (int i = 0; i < member_peers.size(); ++i) {
        int32_t p = member_peers[i];
        if (p >= 0 && std::find(c.co_op_peers.begin(), c.co_op_peers.end(), p) == c.co_op_peers.end()) {
            c.co_op_peers.push_back(p);
        }
    }
    if (owner_peer >= 0 || !c.co_op_peers.empty()) {
        c.is_ai = false;
    }
}

bool PixelWarSim::is_peer_authorized_for_country(int32_t country_id, int32_t peer_id) const {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    return cit->second.has_co_op_member(peer_id);
}

void PixelWarSim::set_random_seed(int32_t seed) {
    int32_t norm = (seed == 0) ? 1 : (seed < 0 ? (seed == INT32_MIN ? 1 : -seed) : seed);
    active_random_seed = norm;
    rng.seed(static_cast<uint32_t>(norm));
    seed_explicitly_set = true;
}

int32_t PixelWarSim::generate_entropy_seed() const {
    static std::atomic<uint64_t> seq{1};
    uint64_t x = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    try {
        std::random_device rd;
        x ^= (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    } catch (...) {}
    x ^= seq.fetch_add(0x9E3779B97F4A7C15ULL);
    // SplitMix64 avalanche
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31);
    int32_t s = static_cast<int32_t>(x & 0x7FFFFFFFu);
    return (s <= 1) ? 7919 : s;
}

void PixelWarSim::set_dynamic_world_mode(bool enabled) {
    dynamic_world_mode = enabled;
}

Dictionary PixelWarSim::get_ai_doctrine_info(int32_t country_id) const {
    Dictionary out;
    out["country_id"] = country_id;
    out["doctrine_id"] = 0;
    out["doctrine_name"] = String::utf8("Оборонительная");
    out["ambition"] = 50;
    out["caution"] = 55;
    out["trade"] = 50;
    out["diplomacy"] = 50;
    out["rival_cid"] = 0;
    if (country_id > 0 && static_cast<size_t>(country_id) < ai_country_states.size()) {
        const CountryAiState &st = ai_country_states[static_cast<size_t>(country_id)];
        static const char *kDocNames[6] = {
            "Оборонительная", "Экономическая", "Торгово-морская",
            "Технологическая", "Дипломатическая", "Оппортунистическая"
        };
        out["doctrine_id"] = static_cast<int32_t>(st.doctrine);
        out["doctrine_name"] = String::utf8(kDocNames[st.doctrine % 6]);
        out["ambition"] = static_cast<int32_t>(st.trait_ambition);
        out["caution"] = static_cast<int32_t>(st.trait_caution);
        out["trade"] = static_cast<int32_t>(st.trait_trade);
        out["diplomacy"] = static_cast<int32_t>(st.trait_diplomacy);
        out["rival_cid"] = st.rival_cid;
    }
    return out;
}

void PixelWarSim::set_difficulty(int32_t diff) {
    difficulty = std::clamp(diff, 0, 4);
}

double PixelWarSim::get_difficulty_ai_mult() const {
    static constexpr double kMult[5] = {0.65, 1.0, 1.30, 1.65, 2.25};
    return kMult[std::clamp(difficulty, 0, 4)];
}

double PixelWarSim::get_difficulty_player_mult() const {
    static constexpr double kMult[5] = {1.35, 1.0, 0.90, 0.80, 0.68};
    return kMult[std::clamp(difficulty, 0, 4)];
}

void PixelWarSim::mark_all_chunks_dirty(bool include_regions) {
    map_dirty = true;
    const size_t words = static_cast<size_t>((std::max(1, chunk_count) + 63) / 64);
    if (dirty_chunk_mask.size() != words) dirty_chunk_mask.assign(words, ~0ULL);
    else std::fill(dirty_chunk_mask.begin(), dirty_chunk_mask.end(), ~0ULL);
    if (include_regions) {
        regions_dirty = true;
        if (dirty_region_chunk_mask.size() != words) dirty_region_chunk_mask.assign(words, ~0ULL);
        else std::fill(dirty_region_chunk_mask.begin(), dirty_region_chunk_mask.end(), ~0ULL);
    }
    nav_full_rebuild = true;
    nav_version++;
}

void PixelWarSim::mark_cell_dirty(uint32_t idx, bool region_changed) {
    map_dirty = true;
    if (grid_w > 0 && grid_h > 0 && chunk_cols > 0 && chunk_rows > 0) {
        int32_t x = static_cast<int32_t>(idx % static_cast<uint32_t>(grid_w));
        int32_t y = static_cast<int32_t>(idx / static_cast<uint32_t>(grid_w));
        int32_t cx = std::min(chunk_cols - 1, (x * chunk_cols) / grid_w);
        int32_t cy = std::min(chunk_rows - 1, (y * chunk_rows) / grid_h);

        auto flag_chunk = [&](int32_t c_x, int32_t c_y) {
            if (c_y < 0 || c_y >= chunk_rows) return;
            c_x = ((c_x % chunk_cols) + chunk_cols) % chunk_cols;
            uint32_t cidx = static_cast<uint32_t>(c_y * chunk_cols + c_x);
            uint32_t word = cidx >> 6;
            uint64_t bit = 1ULL << (cidx & 63u);
            if (word < dirty_chunk_mask.size()) dirty_chunk_mask[word] |= bit;
            if (region_changed && word < dirty_region_chunk_mask.size()) dirty_region_chunk_mask[word] |= bit;
        };

        flag_chunk(cx, cy);
        // Flag adjacent chunk if pixel lies on the 1px shared apron edge (wrapping seamlessly across x=0 / grid_w-1!)
        if (x == chunk_x0(cx)) flag_chunk(cx - 1, cy);
        if (x == chunk_x1(cx) - 1) flag_chunk(cx + 1, cy);
        if (y == chunk_y0(cy) && cy > 0) flag_chunk(cx, cy - 1);
        if (y == chunk_y1(cy) - 1 && cy + 1 < chunk_rows) flag_chunk(cx, cy + 1);

        if (!nav_full_rebuild && nav_w > 0 && nav_h > 0) {
            mark_nav_cell_dirty_pixel(x, y);
        }
    }
    if (region_changed) regions_dirty = true;
    if (net_dirty_set.insert(idx).second) {
        net_dirty_cells.push_back(idx);
    }
}

uint8_t PixelWarSim::unit_type_to_code(const std::string &tid) {
    if (tid == "infantry") return 0;
    if (tid == "motorized") return 1;
    if (tid == "artillery") return 2;
    if (tid == "mlrs") return 3;
    if (tid == "ifv") return 4;
    if (tid == "light_tank") return 5;
    if (tid == "medium_tank") return 6;
    if (tid == "mbt") return 7;
    if (tid == "attack_heli") return 8;
    if (tid == "transport_heli") return 9;
    if (tid == "uav") return 10;
    if (tid == "fighter") return 11;
    if (tid == "bomber") return 12;
    if (tid == "submarine") return 13;
    if (tid == "destroyer") return 14;
    if (tid == "cruiser") return 15;
    if (tid == "carrier") return 16;
    if (tid == "transport_ship") return 21;
    if (tid == "trade_ship") return 22;
    return 0;
}

void PixelWarSim::rebuild_fast_indices() {
    int32_t max_cid = 0;
    for (const auto &kv : countries) {
        if (kv.first > max_cid) max_cid = kv.first;
    }
    country_by_id.assign(static_cast<size_t>(max_cid + 1), nullptr);
    countries_dense.clear();
    countries_dense.reserve(countries.size());
    for (auto &kv : countries) {
        if (kv.first > 0) {
            country_by_id[static_cast<size_t>(kv.first)] = &kv.second;
            countries_dense.push_back(&kv.second);
        }
    }

    int32_t max_rid = 0;
    for (const auto &kv : regions) {
        if (kv.first > max_rid) max_rid = kv.first;
    }
    region_by_id.assign(static_cast<size_t>(max_rid + 1), nullptr);
    regions_dense.clear();
    regions_dense.reserve(regions.size());
    for (auto &kv : regions) {
        if (kv.first > 0) {
            region_by_id[static_cast<size_t>(kv.first)] = &kv.second;
            regions_dense.push_back(&kv.second);
        }
    }
    cap_regions_dirty = true;
    bases_cache_dirty = true;
    regions_version++;
    bases_version++;
    rebuild_diplo_matrix();
}

void PixelWarSim::rebuild_diplo_matrix() {
    int32_t max_cid = static_cast<int32_t>(country_by_id.size()) - 1;
    for (const auto &kv : countries) {
        if (kv.first > max_cid) max_cid = kv.first;
    }
    if (max_cid < 0) max_cid = 0;
    diplo_stride = max_cid + 1;
    diplo_matrix.assign(static_cast<size_t>(diplo_stride) * static_cast<size_t>(diplo_stride), 0u);

    auto set_flag = [&](int32_t a, int32_t b, uint8_t bit) {
        if (a <= 0 || b <= 0 || a >= diplo_stride || b >= diplo_stride) return;
        diplo_matrix[static_cast<size_t>(a) * static_cast<size_t>(diplo_stride) + static_cast<size_t>(b)] |= bit;
    };

    for (const auto &kv : countries) {
        const int32_t a = kv.first;
        const CountryData &ca = kv.second;
        if (a <= 0 || a >= diplo_stride) continue;
        set_flag(a, a, DIPLO_ALLY | DIPLO_ACCESS | DIPLO_ENTER);

        for (int32_t w : ca.wars_with) {
            set_flag(a, w, DIPLO_WAR | DIPLO_ENTER);
        }
        for (int32_t ma : ca.mil_access_with) {
            set_flag(a, ma, DIPLO_ACCESS | DIPLO_ENTER);
        }
        if (ca.overlord_id > 0) {
            set_flag(a, ca.overlord_id, DIPLO_ALLY | DIPLO_ENTER);
            set_flag(ca.overlord_id, a, DIPLO_ALLY | DIPLO_ENTER);
        }
        auto nit = country_neighbors.find(a);
        if (nit != country_neighbors.end()) {
            for (int32_t nb : nit->second) {
                set_flag(a, nb, DIPLO_NEIGHBOR);
            }
        }
    }

    // Populate symmetric alliance bits cleanly via alliances (or pairwise alliance_id)
    for (const auto &kv_a : countries) {
        const int32_t a = kv_a.first;
        const int32_t aid = kv_a.second.alliance_id;
        if (aid <= 0 || a <= 0 || a >= diplo_stride) continue;
        for (const auto &kv_b : countries) {
            if (kv_b.second.alliance_id == aid && kv_b.first != a) {
                set_flag(a, kv_b.first, DIPLO_ALLY | DIPLO_ENTER);
            }
        }
    }
    rebuild_active_wars_dense();
}

void PixelWarSim::rebuild_active_bases_cache() {
    active_base_obstacles.clear();
    active_base_obstacles.reserve(military_bases.size());
    for (const auto &bkv : military_bases) {
        const MilitaryBaseData &mb = bkv.second;
        if (mb.build_days_left <= 0) {
            active_base_obstacles.push_back({mb.id, mb.owner_id, mb.x, mb.y});
        }
    }
    bases_cache_dirty = false;
}

void PixelWarSim::rebuild_active_wars_dense() {
    active_wars_dense.clear();
    active_wars_dense.reserve(active_wars.size());
    for (auto &wkv : active_wars) {
        if (wkv.second.active) active_wars_dense.push_back(&wkv.second);
    }
}

void PixelWarSim::refresh_capitulation_region_counts() {
    for (CountryData *c : countries_dense) {
        c->cached_core_regions = 0;
        c->cached_lost_core_regions = 0;
        c->cached_capital_core_lost = false;
    }
    for (const RegionData *r : regions_dense) {
        CountryData *core_c = get_country_ptr(r->core_owner_id);
        if (!core_c) continue;
        core_c->cached_core_regions++;
        if (r->owner_id != r->core_owner_id) {
            core_c->cached_lost_core_regions++;
            if (r->is_capital) core_c->cached_capital_core_lost = true;
        }
    }
    cap_regions_dirty = false;
}

static bool utf8_ends_with(const std::string &s, const std::string &suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

static std::string format_ru_int(int64_t val) {
    bool neg = val < 0;
    std::string raw = std::to_string(neg ? -val : val);
    std::string out;
    int len = static_cast<int>(raw.size());
    for (int i = 0; i < len; ++i) {
        if (i > 0 && (len - i) % 3 == 0) out.push_back(' ');
        out.push_back(raw[i]);
    }
    return neg ? ("-" + out) : out;
}

static int ru_country_gender(const std::string &name) {
    // 0 = masculine, 1 = feminine, 2 = plural, 3 = neuter
    if (name == "США" || name == "ОАЭ" || name == "Нидерланды" || name == "Филиппины" ||
        name == "Багамы" || name == "Мальдивы" || name == "Коморы" || name == "Сейшелы" ||
        name == "Бермуды") {
        return 2;
    }
    if (name.find("Острова") != std::string::npos || name.find("острова") != std::string::npos ||
        name.find("Штаты") != std::string::npos || name.find("Эмираты") != std::string::npos ||
        name.find(" и ") != std::string::npos) {
        return 2;
    }
    if (name == "Беларусь" || name == "Русь" ||
        name.find("Республика") != std::string::npos ||
        name.find("Федерация") != std::string::npos ||
        name.find("Империя") != std::string::npos) {
        return 1;
    }
    if (name.find("Королевство") != std::string::npos ||
        name.find("Государство") != std::string::npos ||
        name.find("Княжество") != std::string::npos) {
        return 3;
    }
    if (utf8_ends_with(name, "ы")) return 2;
    if (utf8_ends_with(name, "а") || utf8_ends_with(name, "я")) return 1;
    if (utf8_ends_with(name, "о") || utf8_ends_with(name, "е") ||
        utf8_ends_with(name, "у") || utf8_ends_with(name, "и")) {
        return 3;
    }
    return 0;
}

static std::string ru_verb(const std::string &country_name,
                           const char *masc, const char *fem, const char *neut, const char *plur) {
    switch (ru_country_gender(country_name)) {
        case 1: return fem;
        case 2: return plur;
        case 3: return neut;
        default: return masc;
    }
}

void PixelWarSim::push_event(const std::string &cat, const std::string &msg, float x, float y,
                             int32_t actor, int32_t target, float fx, float fy, bool flag) {
    if (recent_events.size() > 64) {
        recent_events.erase(recent_events.begin());
    }
    SimEvent ev;
    ev.category = cat;
    ev.message = msg;
    char dbuf[16];
    std::snprintf(dbuf, sizeof(dbuf), "%02d.%02d.%04d", game_day, game_month, game_year);
    ev.date_str = dbuf;
    ev.x = x;
    ev.y = y;
    ev.from_x = fx;
    ev.from_y = fy;
    ev.actor_id = actor;
    ev.target_id = target;
    ev.extra_flag = flag;
    recent_events.push_back(std::move(ev));
}

bool PixelWarSim::are_at_war(int32_t a, int32_t b) const {
    return (get_diplo_flags(a, b) & DIPLO_WAR) != 0u;
}

bool PixelWarSim::are_allies(int32_t a, int32_t b) const {
    if (a == b) return true;
    return (get_diplo_flags(a, b) & DIPLO_ALLY) != 0u;
}

bool PixelWarSim::has_military_access(int32_t a, int32_t b) const {
    if (a == b) return true;
    return (get_diplo_flags(a, b) & DIPLO_ACCESS) != 0u;
}

NavClass PixelWarSim::get_unit_nav_class(const std::string &type_id) {
    if (type_id == "infantry" || type_id == "motorized") {
        return NavClass::INFANTRY;
    }
    return NavClass::ARMOR;
}

void PixelWarSim::invalidate_nav_diplomacy() {
    nav_version++;
    rebuild_diplo_matrix();
}

void PixelWarSim::mark_nav_cell_dirty_pixel(int32_t px, int32_t py) {
    if (nav_full_rebuild || nav_w <= 0 || nav_h <= 0 || nav_stride <= 0) return;
    px = wrap_ix(px);
    int32_t nx = std::clamp(px / nav_stride, 0, nav_w - 1);
    int32_t ny = std::clamp(py / nav_stride, 0, nav_h - 1);
    auto enqueue_nc = [&](int32_t gx, int32_t gy) {
        if (gy < 0 || gy >= nav_h) return;
        gx = ((gx % nav_w) + nav_w) % nav_w;
        int32_t nid = gy * nav_w + gx;
        if (!nav_dirty_flag[static_cast<size_t>(nid)]) {
            nav_dirty_flag[static_cast<size_t>(nid)] = 1u;
            nav_dirty_list.push_back(nid);
        }
    };
    enqueue_nc(nx, ny);
    int32_t lx = px - nx * nav_stride;
    int32_t ly = py - ny * nav_stride;
    if (lx == 0) enqueue_nc(nx - 1, ny);
    if (lx == nav_stride - 1) enqueue_nc(nx + 1, ny);
    if (ly == 0 && ny > 0) enqueue_nc(nx, ny - 1);
    if (ly == nav_stride - 1 && ny + 1 < nav_h) enqueue_nc(nx, ny + 1);
}

void PixelWarSim::mark_nav_rect_dirty_pixels(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (nav_full_rebuild || nav_w <= 0 || nav_h <= 0 || nav_stride <= 0) return;
    int32_t gx0 = std::clamp(x0 / nav_stride - 1, 0, nav_w - 1);
    int32_t gx1 = std::clamp(x1 / nav_stride + 1, 0, nav_w - 1);
    int32_t gy0 = std::clamp(y0 / nav_stride - 1, 0, nav_h - 1);
    int32_t gy1 = std::clamp(y1 / nav_stride + 1, 0, nav_h - 1);
    for (int32_t gy = gy0; gy <= gy1; ++gy) {
        for (int32_t gx = gx0; gx <= gx1; ++gx) {
            int32_t nid = gy * nav_w + gx;
            if (!nav_dirty_flag[static_cast<size_t>(nid)]) {
                nav_dirty_flag[static_cast<size_t>(nid)] = 1u;
                nav_dirty_list.push_back(nid);
            }
        }
    }
}

void PixelWarSim::update_nav_cell(int32_t nx, int32_t ny) {
    if (nx < 0 || nx >= nav_w || ny < 0 || ny >= nav_h) return;
    const int32_t x0 = nx * nav_stride;
    const int32_t y0 = ny * nav_stride;
    const int32_t x1 = std::min(grid_w, x0 + nav_stride);
    const int32_t y1 = std::min(grid_h, y0 + nav_stride);

    uint8_t flags = 0;
    uint16_t primary_own = 0;
    bool has_land = false;
    bool has_water = false;
    bool mixed_own = false;
    int32_t best_ox = 0, best_oy = 0;
    int32_t best_score = -100000;
    int32_t best_wox = 0, best_woy = 0;
    int32_t best_wscore = -100000;
    int32_t mtn_cnt = 0, for_cnt = 0, land_cnt = 0;
    uint8_t max_bunk = 0;

    const int32_t cx_mid = (x0 + x1) / 2;
    const int32_t cy_mid = (y0 + y1) / 2;

    for (int32_t y = y0; y < y1; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int32_t x = x0; x < x1; ++x) {
            const size_t idx = row + static_cast<size_t>(x);
            const uint8_t ter = cell_terrain[idx];
            if (ter == 0) {
                has_water = true;
                int32_t wn = 0;
                if (x > 0 && cell_terrain[idx - 1] == 0) wn++;
                if (x + 1 < grid_w && cell_terrain[idx + 1] == 0) wn++;
                if (y > 0 && cell_terrain[idx - static_cast<size_t>(grid_w)] == 0) wn++;
                if (y + 1 < grid_h && cell_terrain[idx + static_cast<size_t>(grid_w)] == 0) wn++;
                int32_t wd_mid = std::abs(x - cx_mid) + std::abs(y - cy_mid);
                int32_t wsc = wn * 16 - wd_mid * 3;
                if (wsc > best_wscore) {
                    best_wscore = wsc;
                    best_wox = x - x0;
                    best_woy = y - y0;
                }
                continue;
            }
            has_land = true;
            land_cnt++;
            const uint16_t own = cell_owner[idx];
            if (primary_own == 0) primary_own = own;
            else if (own != primary_own) mixed_own = true;

            if (ter == 3) mtn_cnt++;
            else if (ter == 2 || ter == 6) for_cnt++;
            uint8_t bk = get_cell_bunker(idx);
            if (bk > max_bunk) max_bunk = bk;
            if (has_cell_fallout(idx)) flags |= NAV_HAS_FALLOUT;

            // Centerline anchor scoring: prefer land pixels surrounded by land & near block center
            int32_t ln = 0;
            if (x > 0 && cell_terrain[idx - 1] > 0) ln++;
            if (x + 1 < grid_w && cell_terrain[idx + 1] > 0) ln++;
            if (y > 0 && cell_terrain[idx - static_cast<size_t>(grid_w)] > 0) ln++;
            if (y + 1 < grid_h && cell_terrain[idx + static_cast<size_t>(grid_w)] > 0) ln++;
            int32_t d_mid = std::abs(x - cx_mid) + std::abs(y - cy_mid);
            int32_t sc_pt = ln * 16 - d_mid * 3;
            if (sc_pt > best_score) {
                best_score = sc_pt;
                best_ox = x - x0;
                best_oy = y - y0;
            }
        }
    }

    if (has_water) flags |= NAV_ANY_WATER;
    if (!has_land) flags |= NAV_ALL_WATER;
    if (mixed_own) flags |= NAV_MIXED_OWNER;
    if (mtn_cnt > 0 && mtn_cnt * 2 >= land_cnt) flags |= NAV_HAS_MTN;
    if (for_cnt > 0 && for_cnt * 2 >= land_cnt) flags |= NAV_HAS_FOREST;
    if (max_bunk > 0) flags |= NAV_HAS_BUNKER;

    const float base_r = 2.4f * grid_scale_factor() + static_cast<float>(nav_stride);
    const float bx_mid = static_cast<float>(x0 + x1) * 0.5f;
    const float by_mid = static_cast<float>(y0 + y1) * 0.5f;
    for (const auto &bkv : military_bases) {
        const MilitaryBaseData &mb = bkv.second;
        if (mb.build_days_left > 0) continue;
        if (std::fabs(mb.x - bx_mid) <= base_r && std::fabs(mb.y - by_mid) <= base_r) {
            flags |= NAV_HAS_BASE;
            break;
        }
    }

    const size_t ni = static_cast<size_t>(ny) * static_cast<size_t>(nav_w) + static_cast<size_t>(nx);
    nav_flags[ni] = flags;
    nav_primary_owner[ni] = primary_own;
    nav_anchor_xy[ni] = static_cast<uint8_t>((best_ox & 0x0F) | ((best_oy & 0x0F) << 4));
    if (ni < nav_water_anchor_xy.size()) {
        nav_water_anchor_xy[ni] = static_cast<uint8_t>((best_wox & 0x0F) | ((best_woy & 0x0F) << 4));
    }

    if (!has_land) {
        nav_base_cost_inf[ni] = 255u;
        nav_base_cost_arm[ni] = 255u;
    } else {
        int32_t ci = 10;
        int32_t ca = 10;
        if (flags & NAV_HAS_FOREST) { ci += 2; ca += 7; }
        if (flags & NAV_HAS_MTN)    { ci += 10; ca += 35; }
        if (flags & NAV_HAS_FALLOUT){ ci += 115; ca += 115; }
        nav_base_cost_inf[ni] = static_cast<uint8_t>(std::clamp(ci, 10, 240));
        nav_base_cost_arm[ni] = static_cast<uint8_t>(std::clamp(ca, 10, 240));
    }
}

void PixelWarSim::rebuild_nav_grid_full() {
    if (grid_w <= 0 || grid_h <= 0 || cell_terrain.empty()) return;
    nav_stride = (grid_w >= 4800) ? std::max(4, grid_w / 960) : ((grid_w >= 2048) ? 4 : 2);
    nav_w = std::max(1, (grid_w + nav_stride - 1) / nav_stride);
    nav_h = std::max(1, (grid_h + nav_stride - 1) / nav_stride);
    const size_t ntotal = static_cast<size_t>(nav_w) * static_cast<size_t>(nav_h);

    nav_flags.assign(ntotal, 0u);
    nav_primary_owner.assign(ntotal, 0u);
    nav_anchor_xy.assign(ntotal, 0u);
    nav_water_anchor_xy.assign(ntotal, 0u);
    nav_base_cost_inf.assign(ntotal, 255u);
    nav_base_cost_arm.assign(ntotal, 255u);
    nav_dirty_flag.assign(ntotal, 0u);
    nav_dirty_list.clear();
    nav_scratch.ensure_size(static_cast<int32_t>(ntotal));

    for (int32_t ny = 0; ny < nav_h; ++ny) {
        const int32_t y0 = ny * nav_stride;
        const int32_t y1 = std::min(grid_h, y0 + nav_stride);
        const int32_t cy_mid = (y0 + y1) / 2;
        for (int32_t nx = 0; nx < nav_w; ++nx) {
            const int32_t x0 = nx * nav_stride;
            const int32_t x1 = std::min(grid_w, x0 + nav_stride);
            const int32_t cx_mid = (x0 + x1) / 2;

            uint8_t flags = 0;
            uint16_t primary_own = 0;
            bool has_land = false;
            bool has_water = false;
            bool mixed_own = false;
            int32_t best_ox = 0, best_oy = 0;
            int32_t best_score = -100000;
            int32_t best_wox = 0, best_woy = 0;
            int32_t best_wscore = -100000;
            int32_t mtn_cnt = 0, for_cnt = 0, land_cnt = 0;
            uint8_t max_bunk = 0;

            for (int32_t y = y0; y < y1; ++y) {
                const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
                for (int32_t x = x0; x < x1; ++x) {
                    const size_t idx = row + static_cast<size_t>(x);
                    const uint8_t ter = cell_terrain[idx];
                    if (ter == 0) {
                        has_water = true;
                        int32_t wn = 0;
                        if (x > 0 && cell_terrain[idx - 1] == 0) wn++;
                        if (x + 1 < grid_w && cell_terrain[idx + 1] == 0) wn++;
                        if (y > 0 && cell_terrain[idx - static_cast<size_t>(grid_w)] == 0) wn++;
                        if (y + 1 < grid_h && cell_terrain[idx + static_cast<size_t>(grid_w)] == 0) wn++;
                        int32_t wd_mid = std::abs(x - cx_mid) + std::abs(y - cy_mid);
                        int32_t wsc = wn * 16 - wd_mid * 3;
                        if (wsc > best_wscore) {
                            best_wscore = wsc;
                            best_wox = x - x0;
                            best_woy = y - y0;
                        }
                        continue;
                    }
                    has_land = true;
                    land_cnt++;
                    const uint16_t own = cell_owner[idx];
                    if (primary_own == 0) primary_own = own;
                    else if (own != primary_own) mixed_own = true;
                    if (ter == 3) mtn_cnt++;
                    else if (ter == 2 || ter == 6) for_cnt++;
                    uint8_t bk = get_cell_bunker(idx);
                    if (bk > max_bunk) max_bunk = bk;
                    if (has_cell_fallout(idx)) flags |= NAV_HAS_FALLOUT;

                    int32_t ln = 0;
                    if (x > 0 && cell_terrain[idx - 1] > 0) ln++;
                    if (x + 1 < grid_w && cell_terrain[idx + 1] > 0) ln++;
                    if (y > 0 && cell_terrain[idx - static_cast<size_t>(grid_w)] > 0) ln++;
                    if (y + 1 < grid_h && cell_terrain[idx + static_cast<size_t>(grid_w)] > 0) ln++;
                    int32_t d_mid = std::abs(x - cx_mid) + std::abs(y - cy_mid);
                    int32_t sc_pt = ln * 16 - d_mid * 3;
                    if (sc_pt > best_score) {
                        best_score = sc_pt;
                        best_ox = x - x0;
                        best_oy = y - y0;
                    }
                }
            }
            if (has_water) flags |= NAV_ANY_WATER;
            if (!has_land) flags |= NAV_ALL_WATER;
            if (mixed_own) flags |= NAV_MIXED_OWNER;
            if (mtn_cnt > 0 && mtn_cnt * 2 >= land_cnt) flags |= NAV_HAS_MTN;
            if (for_cnt > 0 && for_cnt * 2 >= land_cnt) flags |= NAV_HAS_FOREST;
            if (max_bunk > 0) flags |= NAV_HAS_BUNKER;

            const size_t ni = static_cast<size_t>(ny) * static_cast<size_t>(nav_w) + static_cast<size_t>(nx);
            nav_flags[ni] = flags;
            nav_primary_owner[ni] = primary_own;
            nav_anchor_xy[ni] = static_cast<uint8_t>((best_ox & 0x0F) | ((best_oy & 0x0F) << 4));
            nav_water_anchor_xy[ni] = static_cast<uint8_t>((best_wox & 0x0F) | ((best_woy & 0x0F) << 4));
            if (!has_land) {
                nav_base_cost_inf[ni] = 255u;
                nav_base_cost_arm[ni] = 255u;
            } else {
                int32_t ci = 10, ca = 10;
                if (flags & NAV_HAS_FOREST) { ci += 2; ca += 7; }
                if (flags & NAV_HAS_MTN)    { ci += 10; ca += 35; }
                if (flags & NAV_HAS_FALLOUT){ ci += 115; ca += 115; }
                nav_base_cost_inf[ni] = static_cast<uint8_t>(std::clamp(ci, 10, 240));
                nav_base_cost_arm[ni] = static_cast<uint8_t>(std::clamp(ca, 10, 240));
            }
        }
    }

    // Stamp operational military bases in O(bases)
    const int32_t pad = std::max(1, static_cast<int32_t>(std::ceil((2.4f * grid_scale_factor()) / static_cast<float>(nav_stride))) + 1);
    for (const auto &bkv : military_bases) {
        const MilitaryBaseData &mb = bkv.second;
        if (mb.build_days_left > 0) continue;
        int32_t bx = std::clamp(static_cast<int32_t>(mb.x) / nav_stride, 0, nav_w - 1);
        int32_t by = std::clamp(static_cast<int32_t>(mb.y) / nav_stride, 0, nav_h - 1);
        for (int32_t gy = std::max(0, by - pad); gy <= std::min(nav_h - 1, by + pad); ++gy) {
            for (int32_t gx = std::max(0, bx - pad); gx <= std::min(nav_w - 1, bx + pad); ++gx) {
                nav_flags[static_cast<size_t>(gy) * static_cast<size_t>(nav_w) + static_cast<size_t>(gx)] |= NAV_HAS_BASE;
            }
        }
    }

    nav_full_rebuild = false;
    nav_version++;
}

void PixelWarSim::flush_nav_grid_updates() {
    if (nav_full_rebuild || nav_w <= 0 || nav_h <= 0) {
        rebuild_nav_grid_full();
        return;
    }
    if (nav_dirty_list.empty()) return;
    if (nav_dirty_list.size() > static_cast<size_t>(nav_w * nav_h) / 4) {
        rebuild_nav_grid_full();
        return;
    }
    for (int32_t nid : nav_dirty_list) {
        if (nid < 0 || nid >= nav_w * nav_h) continue;
        nav_dirty_flag[static_cast<size_t>(nid)] = 0u;
        update_nav_cell(nid % nav_w, nid / nav_w);
    }
    nav_dirty_list.clear();
}

bool PixelWarSim::can_land_unit_enter_country(int32_t unit_cid, int32_t territory_cid) const {
    if (territory_cid <= 0 || territory_cid == unit_cid) return true;
    return (get_diplo_flags(unit_cid, territory_cid) & DIPLO_ENTER) != 0u;
}

bool PixelWarSim::is_land_cell_steppable(int32_t country_id, int32_t x, int32_t y) const {
    if (y < 0 || y >= grid_h || grid_w <= 0) return false;
    x = wrap_ix(x);
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
    if (cell_terrain[idx] == 0) return false;
    const uint16_t own = cell_owner[idx];
    if (own == 0 || own == static_cast<uint16_t>(country_id)) return true;
    const uint8_t df = get_diplo_flags(country_id, static_cast<int32_t>(own));
    if ((df & DIPLO_ENTER) == 0u) return false;
    if ((df & DIPLO_WAR) != 0u && (df & DIPLO_ALLY) == 0u) {
        if (!is_border_cell_adjacent_to(static_cast<uint32_t>(idx), country_id)) {
            return false;
        }
    }
    return true;
}

bool PixelWarSim::is_land_cell_steppable_for_unit(const UnitData &u, int32_t x, int32_t y) const {
    if (is_land_cell_steppable_ex(u.country_id, u.cached_nav_class, x, y, u.heading_to_base_id)) {
        return true;
    }
    if (u.expeditionary_host_id > 0 && grid_w > 0 && y >= 0 && y < grid_h) {
        x = wrap_ix(x);
        const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
        if (cell_terrain[idx] == 0) return false;
        const int32_t own = static_cast<int32_t>(cell_owner[idx]);
        if (own == u.expeditionary_host_id || are_allies(u.expeditionary_host_id, own)) return true;
        if (own > 0 && are_at_war(u.expeditionary_host_id, own)) {
            // Allow expeditionary troops to step onto border cells held by the ally's enemy to liberate ally land!
            return is_border_cell_adjacent_to(static_cast<uint32_t>(idx), u.expeditionary_host_id) ||
                   is_border_cell_adjacent_to(static_cast<uint32_t>(idx), u.country_id);
        }
    }
    return false;
}

bool PixelWarSim::is_land_cell_steppable_ex(int32_t country_id, NavClass cls, int32_t x, int32_t y, int32_t allow_base_id) const {
    (void)cls;
    if (!is_land_cell_steppable(country_id, x, y)) return false;
    if (!active_base_obstacles.empty()) {
        const float core_r = 1.6f * grid_scale_factor();
        const float core_r2 = core_r * core_r;
        const float fx = static_cast<float>(wrap_ix(x));
        const float fy = static_cast<float>(y);
        for (const BaseObstacle &mb : active_base_obstacles) {
            if (mb.id == allow_base_id) continue;
            if (mb.owner_id == country_id || are_allies(country_id, mb.owner_id)) continue;
            float dx = wrap_dx(mb.x, fx);
            float dy = fy - mb.y;
            if (dx * dx + dy * dy <= core_r2) return false;
        }
    }
    return true;
}

bool PixelWarSim::has_clear_land_los(int32_t country_id, NavClass cls, float x0, float y0, float x1, float y1,
                                     bool avoid_high_cost, int32_t allow_base_id) const {
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return false;
    const float dx = wrap_dx(x0, x1);
    const float dy = y1 - y0;
    const float max_d = std::max(std::fabs(dx), std::fabs(dy));
    const int32_t steps = static_cast<int32_t>(std::ceil(max_d));
    if (steps <= 0) {
        return is_land_cell_steppable_ex(country_id, cls, wrap_ix(static_cast<int32_t>(std::round(x1))),
                                         clamp_iy(static_cast<int32_t>(std::round(y1))), allow_base_id);
    }
    if (steps > 2400) return false;

    int32_t prev_x = wrap_ix(static_cast<int32_t>(std::round(x0)));
    int32_t prev_y = clamp_iy(static_cast<int32_t>(std::round(y0)));
    const float inv_s = 1.0f / static_cast<float>(steps);

    for (int32_t s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) * inv_s;
        const int32_t px = wrap_ix(static_cast<int32_t>(std::round(x0 + dx * t)));
        const int32_t py = clamp_iy(static_cast<int32_t>(std::round(y0 + dy * t)));
        if (!is_land_cell_steppable_ex(country_id, cls, px, py, allow_base_id)) return false;

        // Supercover corner guard: diagonal 1px step cannot jump diagonally over a 1px water/border corner
        if (px != prev_x && py != prev_y) {
            if (!is_land_cell_steppable_ex(country_id, cls, px, prev_y, allow_base_id) &&
                !is_land_cell_steppable_ex(country_id, cls, prev_x, py, allow_base_id)) {
                return false;
            }
        }

        if (avoid_high_cost && s < steps) {
            const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(grid_w) + static_cast<size_t>(px);
            if (has_cell_fallout(idx)) return false;
            const uint8_t ter = cell_terrain[idx];
            if (cls == NavClass::ARMOR && ter == 3) return false;
            const uint8_t bk = get_cell_bunker(idx);
            if (bk > 0) {
                uint16_t own = cell_owner[idx];
                if (own > 0 && own != static_cast<uint16_t>(country_id) && !are_allies(country_id, own)) {
                    if (cls == NavClass::ARMOR || bk >= 2) return false;
                }
            }
        }
        prev_x = px;
        prev_y = py;
    }
    return true;
}

bool PixelWarSim::nav_cell_eval(int32_t country_id, NavClass cls, int32_t nx, int32_t ny,
                                float &out_cost, Vector2 &out_anchor, int32_t allow_base_id) const {
    if (nx < 0 || nx >= nav_w || ny < 0 || ny >= nav_h) return false;
    const size_t ni = static_cast<size_t>(ny) * static_cast<size_t>(nav_w) + static_cast<size_t>(nx);
    const uint8_t flags = nav_flags[ni];
    if (flags & NAV_ALL_WATER) return false;

    // Fast path for 95%+ interior homogeneous cells: O(1) array lookups!
    if ((flags & (NAV_ANY_WATER | NAV_MIXED_OWNER | NAV_HAS_BASE)) == 0u) {
        const uint16_t own = nav_primary_owner[ni];
        if (own > 0 && own != static_cast<uint16_t>(country_id)) {
            if (!can_land_unit_enter_country(country_id, static_cast<int32_t>(own))) return false;
            if (!are_allies(country_id, own) && are_at_war(country_id, own)) {
                // Deep enemy cell not adjacent to friendly border
                const uint8_t oxy = nav_anchor_xy[ni];
                int32_t ax = nx * nav_stride + static_cast<int32_t>(oxy & 0x0Fu);
                int32_t ay = ny * nav_stride + static_cast<int32_t>(oxy >> 4);
                if (!is_land_cell_steppable(country_id, ax, ay)) return false;
            }
        }
        const uint8_t oxy = nav_anchor_xy[ni];
        out_anchor = Vector2(static_cast<float>(nx * nav_stride + static_cast<int32_t>(oxy & 0x0Fu)),
                             static_cast<float>(ny * nav_stride + static_cast<int32_t>(oxy >> 4)));
        float base_c = 0.1f * static_cast<float>((cls == NavClass::ARMOR) ? nav_base_cost_arm[ni] : nav_base_cost_inf[ni]);
        if ((flags & NAV_HAS_BUNKER) && own > 0 && own != static_cast<uint16_t>(country_id) && !are_allies(country_id, own)) {
            const size_t aidx = static_cast<size_t>(static_cast<int32_t>(out_anchor.y)) * static_cast<size_t>(grid_w) +
                                static_cast<size_t>(static_cast<int32_t>(out_anchor.x));
            uint8_t bk = get_cell_bunker(aidx);
            base_c += static_cast<float>(bk) * ((cls == NavClass::ARMOR) ? 2.4f : 1.0f);
        }
        out_cost = base_c;
        return true;
    }

    // Boundary / coastal / border / base cell: inspect exact fine pixels (<= 16 pixels)
    const int32_t x0 = nx * nav_stride;
    const int32_t y0 = ny * nav_stride;
    const int32_t x1 = std::min(grid_w, x0 + nav_stride);
    const int32_t y1 = std::min(grid_h, y0 + nav_stride);
    const int32_t cx_mid = (x0 + x1) / 2;
    const int32_t cy_mid = (y0 + y1) / 2;

    int32_t best_x = -1, best_y = -1;
    int32_t best_score = -100000;
    for (int32_t y = y0; y < y1; ++y) {
        for (int32_t x = x0; x < x1; ++x) {
            if (!is_land_cell_steppable_ex(country_id, cls, x, y, allow_base_id)) continue;
            int32_t sn = 0;
            if (is_land_cell_steppable_ex(country_id, cls, x - 1, y, allow_base_id)) sn++;
            if (is_land_cell_steppable_ex(country_id, cls, x + 1, y, allow_base_id)) sn++;
            if (is_land_cell_steppable_ex(country_id, cls, x, y - 1, allow_base_id)) sn++;
            if (is_land_cell_steppable_ex(country_id, cls, x, y + 1, allow_base_id)) sn++;
            int32_t sc_pt = sn * 16 - (std::abs(x - cx_mid) + std::abs(y - cy_mid)) * 3;
            if (sc_pt > best_score) {
                best_score = sc_pt;
                best_x = x;
                best_y = y;
            }
        }
    }
    if (best_x < 0) return false;

    out_anchor = Vector2(static_cast<float>(best_x), static_cast<float>(best_y));
    const size_t bidx = static_cast<size_t>(best_y) * static_cast<size_t>(grid_w) + static_cast<size_t>(best_x);
    const uint8_t ter = cell_terrain[bidx];
    float c = 1.0f;
    if (ter == 2 || ter == 6) c += (cls == NavClass::ARMOR) ? 0.70f : 0.20f;
    else if (ter == 3)        c += (cls == NavClass::ARMOR) ? 3.50f : 1.00f;
    if (has_cell_fallout(bidx)) c += 11.5f;
    // Slight preference to stay 1 step clear of shoreline/wall edges when open inland is equally fast
    if (flags & NAV_ANY_WATER) c += 0.08f;

    const uint16_t own = cell_owner[bidx];
    if (own > 0 && own != static_cast<uint16_t>(country_id) && !are_allies(country_id, own)) {
        uint8_t bk = get_cell_bunker(bidx);
        c += static_cast<float>(bk) * ((cls == NavClass::ARMOR) ? 2.4f : 1.0f);
    }
    if (flags & NAV_HAS_BASE) {
        const float fx = static_cast<float>(best_x);
        const float fy = static_cast<float>(best_y);
        const float base_r2 = (3.2f * grid_scale_factor()) * (3.2f * grid_scale_factor());
        for (const auto &bkv : military_bases) {
            const MilitaryBaseData &mb = bkv.second;
            if (mb.build_days_left > 0 || mb.id == allow_base_id) continue;
            float dx = fx - mb.x, dy = fy - mb.y;
            if (dx * dx + dy * dy <= base_r2) {
                if (mb.owner_id != country_id && !are_allies(country_id, mb.owner_id)) {
                    c += (cls == NavClass::ARMOR) ? 5.0f : 2.2f;
                } else {
                    c += 0.35f; // Gently flow around friendly base icon unless docking into it
                }
            }
        }
    }
    out_cost = c;
    return true;
}

bool PixelWarSim::nav_edge_passable(int32_t country_id, NavClass cls, int32_t ax, int32_t ay, const Vector2 &wa,
                                    int32_t bx, int32_t by, const Vector2 &wb, int32_t allow_base_id) const {
    const size_t ia = static_cast<size_t>(ay) * static_cast<size_t>(nav_w) + static_cast<size_t>(ax);
    const size_t ib = static_cast<size_t>(by) * static_cast<size_t>(nav_w) + static_cast<size_t>(bx);
    const uint8_t mask = NAV_ANY_WATER | NAV_MIXED_OWNER | NAV_HAS_BASE;
    if (((nav_flags[ia] | nav_flags[ib]) & mask) == 0u) {
        return true;
    }
    // Exact fine-pixel connectivity check prevents tunneling through even 1px water canals or neutral borders!
    if (has_clear_land_los(country_id, cls, wa.x, wa.y, wb.x, wb.y, false, allow_base_id)) {
        return true;
    }
    // For cardinal neighbor edges in tight corridors, allow a clean 1-bend elbow inside the 2 adjacent cells
    if (ax == bx || ay == by) {
        if (has_clear_land_los(country_id, cls, wa.x, wa.y, wb.x, wa.y, false, allow_base_id) &&
            has_clear_land_los(country_id, cls, wb.x, wa.y, wb.x, wb.y, false, allow_base_id)) {
            return true;
        }
        if (has_clear_land_los(country_id, cls, wa.x, wa.y, wa.x, wb.y, false, allow_base_id) &&
            has_clear_land_los(country_id, cls, wa.x, wb.y, wb.x, wb.y, false, allow_base_id)) {
            return true;
        }
    }
    return false;
}

void PixelWarSim::smooth_waypoints_los(int32_t country_id, NavClass cls, float sx, float sy,
                                       const std::vector<Vector2> &raw, std::vector<Vector2> &out,
                                       int32_t allow_base_id) const {
    out.clear();
    if (raw.empty()) return;
    if (raw.size() == 1) {
        out.push_back(raw[0]);
        return;
    }

    Vector2 cur(sx, sy);
    size_t idx = 0;
    const size_t n = raw.size();
    while (idx < n) {
        // Fast shortcut: test direct LOS to final point once within reasonable distance
        if (idx + 1 < n && cur.distance_to(raw[n - 1]) <= 360.0f &&
            has_clear_land_los(country_id, cls, cur.x, cur.y, raw[n - 1].x, raw[n - 1].y, true, allow_base_id)) {
            out.push_back(raw[n - 1]);
            break;
        }
        // Exponential doubling + binary search: O(log K) LOS checks instead of O(K) backward probes!
        size_t lo = idx;
        size_t step = 1;
        size_t hi = std::min(n - 1, idx + 48);
        while (lo + step <= hi) {
            size_t probe = lo + step;
            if (has_clear_land_los(country_id, cls, cur.x, cur.y, raw[probe].x, raw[probe].y, true, allow_base_id)) {
                lo = probe;
                step <<= 1;
            } else {
                hi = probe - 1;
                break;
            }
        }
        // Binary search in (lo, hi] for exact corner-hugging farthest visible waypoint
        size_t l = lo + 1;
        size_t r = hi;
        size_t best = lo;
        while (l <= r) {
            size_t mid = l + ((r - l) >> 1);
            if (has_clear_land_los(country_id, cls, cur.x, cur.y, raw[mid].x, raw[mid].y, true, allow_base_id)) {
                best = mid;
                l = mid + 1;
            } else {
                if (mid == 0) break;
                r = mid - 1;
            }
        }
        out.push_back(raw[best]);
        cur = raw[best];
        idx = best + 1;
    }
}

bool PixelWarSim::is_water_cell(int32_t x, int32_t y) const {
    if (grid_w <= 0 || y < 1 || y >= grid_h - 1) return false;
    x = wrap_ix(x);
    return cell_terrain[static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x)] == 0;
}

bool PixelWarSim::is_strict_land_cell(int32_t x, int32_t y) const {
    if (grid_w <= 0 || y < 1 || y >= grid_h - 1) return false;
    x = wrap_ix(x);
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
    return idx < cell_terrain.size() && cell_terrain[idx] > 0;
}

int32_t PixelWarSim::get_terrain_at_cell(int32_t x, int32_t y) const {
    if (grid_w <= 0 || y < 0 || y >= grid_h) return 0;
    x = wrap_ix(x);
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
    return (idx < cell_terrain.size()) ? static_cast<int32_t>(cell_terrain[idx]) : 0;
}

bool PixelWarSim::has_wide_water_between(float x0, float y0, float x1, float y1, int32_t min_water_px) const {
    if (cell_terrain.empty() || grid_w <= 2 || grid_h <= 2 || min_water_px <= 0) return false;
    const float dx = wrap_dx(x0, x1);
    const float dy = y1 - y0;
    const float dist = std::hypot(dx, dy);
    if (dist < static_cast<float>(min_water_px)) return false;
    const int32_t steps = std::clamp(static_cast<int32_t>(std::ceil(dist)), 2, 256);
    int32_t consec_water = 0;
    int32_t total_water = 0;
    for (int32_t s = 1; s < steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const int32_t ix = wrap_ix(static_cast<int32_t>(std::round(x0 + dx * t)));
        const int32_t iy = std::clamp(static_cast<int32_t>(std::round(y0 + dy * t)), 1, grid_h - 2);
        if (cell_terrain[static_cast<size_t>(iy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ix)] == 0u) {
            consec_water++;
            total_water++;
            if (consec_water >= min_water_px || total_water >= min_water_px + 2) return true;
        } else {
            consec_water = 0;
        }
    }
    return false;
}

int32_t PixelWarSim::count_local_land_cells(int32_t cx, int32_t cy, int32_t radius) const {
    if (cell_terrain.empty() || grid_w <= 2 || grid_h <= 2) return 0;
    const int32_t r = std::clamp(radius, 1, 16);
    const int32_t sx = wrap_ix(cx);
    const int32_t sy = std::clamp(cy, 1, grid_h - 2);
    if (!is_strict_land_cell(sx, sy)) return 0;

    const int32_t side = r * 2 + 1;
    uint8_t vis[33 * 33] = {};
    int16_t qx[33 * 33];
    int16_t qy[33 * 33];
    int32_t head = 0, tail = 0;

    auto mark_push = [&](int32_t ox, int32_t oy) {
        const int32_t lx = ox + r;
        const int32_t ly = oy + r;
        const int32_t vi = ly * side + lx;
        if (vis[vi]) return;
        const int32_t gx = wrap_ix(sx + ox);
        const int32_t gy = sy + oy;
        if (gy < 1 || gy >= grid_h - 1) return;
        if (!is_strict_land_cell(gx, gy)) return;
        vis[vi] = 1u;
        qx[tail] = static_cast<int16_t>(ox);
        qy[tail] = static_cast<int16_t>(oy);
        tail++;
    };

    mark_push(0, 0);
    static constexpr int32_t kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int32_t cnt = 0;
    while (head < tail && cnt < 400) {
        const int32_t ox = qx[head];
        const int32_t oy = qy[head];
        head++;
        cnt++;
        for (int k = 0; k < 4; ++k) {
            const int32_t nx = ox + kDirs[k][0];
            const int32_t ny = oy + kDirs[k][1];
            if (nx < -r || nx > r || ny < -r || ny > r) continue;
            mark_push(nx, ny);
        }
    }
    return cnt;
}

Vector2 PixelWarSim::find_strict_country_land_cell(int32_t country_id, float prefer_x, float prefer_y,
                                                   bool allow_friendly, bool allow_any_land_fallback) const {
    if (grid_w <= 2 || grid_h <= 2 || cell_terrain.empty()) return Vector2(1.0f, 1.0f);
    const int32_t cx = std::clamp(static_cast<int32_t>(std::round(std::isfinite(prefer_x) ? prefer_x : grid_w * 0.5f)), 1, grid_w - 2);
    const int32_t cy = std::clamp(static_cast<int32_t>(std::round(std::isfinite(prefer_y) ? prefer_y : grid_h * 0.5f)), 1, grid_h - 2);

    auto matches_owner = [&](int32_t x, int32_t y, int mode) -> bool {
        if (!is_strict_land_cell(x, y)) return false;
        const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
        const int32_t own = static_cast<int32_t>(cell_owner[idx]);
        if (mode == 0) return own == country_id;
        if (mode == 1) return own == country_id || (own > 0 && can_land_unit_enter_country(country_id, own));
        return true;
    };

    if (matches_owner(cx, cy, 0)) return Vector2(static_cast<float>(cx), static_cast<float>(cy));

    // 1. Expanding ring around preferred coordinate for own land (<= 64 px)
    for (int32_t r = 1; r <= 64; ++r) {
        const int32_t step = (r <= 20) ? 1 : 2;
        float best_d2 = 1e30f;
        int32_t bx = -1, by = -1;
        for (int32_t dx = -r; dx <= r; dx += step) {
            const int32_t pts[2][2] = {{cx + dx, cy - r}, {cx + dx, cy + r}};
            for (int k = 0; k < 2; ++k) {
                if (matches_owner(pts[k][0], pts[k][1], 0)) {
                    float d2 = static_cast<float>(dx * dx + r * r);
                    if (d2 < best_d2) { best_d2 = d2; bx = pts[k][0]; by = pts[k][1]; }
                }
            }
        }
        for (int32_t dy = -r + step; dy <= r - step; dy += step) {
            const int32_t pts[2][2] = {{cx - r, cy + dy}, {cx + r, cy + dy}};
            for (int k = 0; k < 2; ++k) {
                if (matches_owner(pts[k][0], pts[k][1], 0)) {
                    float d2 = static_cast<float>(r * r + dy * dy);
                    if (d2 < best_d2) { best_d2 = d2; bx = pts[k][0]; by = pts[k][1]; }
                }
            }
        }
        if (bx >= 0) return Vector2(static_cast<float>(bx), static_cast<float>(by));
    }

    // 2. Scan all owned region centers & bounding boxes (rescues island / archipelago / narrow peninsula countries!)
    float best_reg_d2 = 1e30f;
    int32_t best_rx = -1, best_ry = -1;
    for (const RegionData *rp : regions_dense) {
        if (!rp || rp->owner_id != country_id) continue;
        int32_t rx = std::clamp(static_cast<int32_t>(std::round(rp->cx)), 1, grid_w - 2);
        int32_t ry = std::clamp(static_cast<int32_t>(std::round(rp->cy)), 1, grid_h - 2);
        if (matches_owner(rx, ry, 0)) {
            float d2 = static_cast<float>((rx - cx) * (rx - cx) + (ry - cy) * (ry - cy));
            if (d2 < best_reg_d2) { best_reg_d2 = d2; best_rx = rx; best_ry = ry; }
            continue;
        }
        int32_t x0 = std::clamp(rp->min_x, 1, grid_w - 2);
        int32_t x1 = std::clamp(rp->max_x, 1, grid_w - 2);
        int32_t y0 = std::clamp(rp->min_y, 1, grid_h - 2);
        int32_t y1 = std::clamp(rp->max_y, 1, grid_h - 2);
        if (x1 >= x0 && y1 >= y0) {
            int32_t st = std::max(1, std::max(x1 - x0, y1 - y0) / 40);
            for (int32_t y = y0; y <= y1; y += st) {
                for (int32_t x = x0; x <= x1; x += st) {
                    if (matches_owner(x, y, 0)) {
                        float d2 = static_cast<float>((x - cx) * (x - cx) + (y - cy) * (y - cy));
                        if (d2 < best_reg_d2) { best_reg_d2 = d2; best_rx = x; best_ry = y; }
                    }
                }
            }
            if (best_rx < 0 && st > 1) {
                // Fine 1px scan for micro-islands (Malta, Aruba, Maldives, Pitcairn, etc.)
                for (int32_t y = y0; y <= y1 && best_rx < 0; ++y) {
                    for (int32_t x = x0; x <= x1; ++x) {
                        if (matches_owner(x, y, 0)) { best_rx = x; best_ry = y; break; }
                    }
                }
            }
        }
    }
    if (best_rx >= 0) return Vector2(static_cast<float>(best_rx), static_cast<float>(best_ry));

    // 3. Full-map exact search for ANY pixel owned by country_id (guarantees microstate rescue!)
    const uint16_t ucid = static_cast<uint16_t>(std::max(0, country_id));
    if (ucid > 0) {
        for (int32_t y = 1; y < grid_h - 1; ++y) {
            const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
            for (int32_t x = 1; x < grid_w - 1; ++x) {
                const size_t idx = row + static_cast<size_t>(x);
                if (cell_owner[idx] == ucid && cell_terrain[idx] > 0) {
                    return Vector2(static_cast<float>(x), static_cast<float>(y));
                }
            }
        }
    }

    // 4. Friendly/allowed land fallback (if country was annexed or has 0 land pixels)
    if (allow_friendly) {
        for (int32_t r = 1; r <= 128; r += (r < 24 ? 1 : 3)) {
            for (int32_t dx = -r; dx <= r; dx += (r < 24 ? 1 : 3)) {
                if (matches_owner(cx + dx, cy - r, 1)) return Vector2(static_cast<float>(cx + dx), static_cast<float>(cy - r));
                if (matches_owner(cx + dx, cy + r, 1)) return Vector2(static_cast<float>(cx + dx), static_cast<float>(cy + r));
            }
            for (int32_t dy = -r + 1; dy <= r - 1; dy += (r < 24 ? 1 : 3)) {
                if (matches_owner(cx - r, cy + dy, 1)) return Vector2(static_cast<float>(cx - r), static_cast<float>(cy + dy));
                if (matches_owner(cx + r, cy + dy, 1)) return Vector2(static_cast<float>(cx + r), static_cast<float>(cy + dy));
            }
        }
    }

    // 5. Absolute last resort: nearest strict land cell anywhere on the map (NEVER return water!)
    if (allow_any_land_fallback) {
        for (int32_t r = 1; r <= std::max(grid_w, grid_h); r += (r < 32 ? 1 : 6)) {
            for (int32_t dx = -r; dx <= r; dx += (r < 32 ? 1 : 6)) {
                if (matches_owner(cx + dx, cy - r, 2)) return Vector2(static_cast<float>(cx + dx), static_cast<float>(cy - r));
                if (matches_owner(cx + dx, cy + r, 2)) return Vector2(static_cast<float>(cx + dx), static_cast<float>(cy + r));
            }
            for (int32_t dy = -r + 1; dy <= r - 1; dy += (r < 32 ? 1 : 6)) {
                if (matches_owner(cx - r, cy + dy, 2)) return Vector2(static_cast<float>(cx - r), static_cast<float>(cy + dy));
                if (matches_owner(cx + r, cy + dy, 2)) return Vector2(static_cast<float>(cx + r), static_cast<float>(cy + dy));
            }
        }
    }
    return Vector2(static_cast<float>(cx), static_cast<float>(cy));
}

int32_t PixelWarSim::count_land_units_on_water() const {
    int32_t bad = 0;
    for (const UnitData &u : units.dense()) {
        if (u.hp <= 0.0f || u.domain != 0 || u.embarked_ship_id > 0 || u.garrison_base_id > 0) continue;
        int32_t ix = std::clamp(static_cast<int32_t>(std::round(u.x)), 0, grid_w - 1);
        int32_t iy = std::clamp(static_cast<int32_t>(std::round(u.y)), 0, grid_h - 1);
        if (!is_strict_land_cell(ix, iy)) bad++;
    }
    return bad;
}

int32_t PixelWarSim::sanitize_land_units_off_water() {
    int32_t repaired = 0;
    for (UnitData &u : units.dense()) {
        if (u.hp <= 0.0f || u.domain != 0 || u.embarked_ship_id > 0 || u.garrison_base_id > 0) continue;
        int32_t ix = std::clamp(static_cast<int32_t>(std::round(u.x)), 0, grid_w - 1);
        int32_t iy = std::clamp(static_cast<int32_t>(std::round(u.y)), 0, grid_h - 1);
        if (!is_strict_land_cell(ix, iy)) {
            Vector2 safe = find_strict_country_land_cell(u.country_id, u.x, u.y, true, true);
            u.x = safe.x;
            u.y = safe.y;
            u.target_x = safe.x;
            u.target_y = safe.y;
            u.group_goal_x = safe.x;
            u.group_goal_y = safe.y;
            u.path_waypoints.clear();
            u.path_wp_idx = 0;
            u.stuck_ticks = 0;
            u.no_progress_ticks = 0;
            repaired++;
        }
    }
    if (repaired > 0) {
        UtilityFunctions::print("[PixelWarSim] Sanitizer relocated ", repaired, " land unit(s) off water onto valid land.");
    }
    return repaired;
}

bool PixelWarSim::has_clear_water_los(float x0, float y0, float x1, float y1) const {
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return false;
    const float dx = wrap_dx(x0, x1);
    const float dy = y1 - y0;
    const float max_d = std::max(std::fabs(dx), std::fabs(dy));
    const int32_t steps = static_cast<int32_t>(std::ceil(max_d));
    if (steps <= 0) {
        return is_water_cell(wrap_ix(static_cast<int32_t>(std::round(x1))), clamp_iy(static_cast<int32_t>(std::round(y1))));
    }
    if (steps > 2600) return false;

    int32_t prev_x = wrap_ix(static_cast<int32_t>(std::round(x0)));
    int32_t prev_y = clamp_iy(static_cast<int32_t>(std::round(y0)));
    const float inv_s = 1.0f / static_cast<float>(steps);
    for (int32_t s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) * inv_s;
        const int32_t px = wrap_ix(static_cast<int32_t>(std::round(x0 + dx * t)));
        const int32_t py = clamp_iy(static_cast<int32_t>(std::round(y0 + dy * t)));
        if (!is_water_cell(px, py)) return false;
        if (px != prev_x && py != prev_y) {
            if (!is_water_cell(px, prev_y) && !is_water_cell(prev_x, py)) return false;
        }
        prev_x = px;
        prev_y = py;
    }
    return true;
}

Vector2 PixelWarSim::find_nearest_water_cell(float tx, float ty, float max_radius) const {
    if (!std::isfinite(tx) || !std::isfinite(ty)) return Vector2(-1.0f, -1.0f);
    int cx = wrap_ix(static_cast<int>(std::round(tx)));
    int cy = std::clamp(static_cast<int>(std::round(ty)), 1, grid_h - 2);
    if (is_water_cell(cx, cy)) return Vector2(static_cast<float>(cx), static_cast<float>(cy));
    int max_r = std::clamp(static_cast<int>(std::round(max_radius)), 4, 320);
    for (int r = 1; r <= max_r; r += (r < 24 ? 1 : (r < 96 ? 2 : 4))) {
        int step = (r < 24) ? 1 : 2;
        float best_d2 = 1e18f;
        int best_x = -1, best_y = -1;
        for (int dx = -r; dx <= r; dx += step) {
            for (int side = 0; side < 2; ++side) {
                int x = wrap_ix(cx + dx);
                int y = cy + (side == 0 ? -r : r);
                if (!is_water_cell(x, y)) continue;
                float d2 = static_cast<float>(dx * dx + r * r);
                if (d2 < best_d2) { best_d2 = d2; best_x = x; best_y = y; }
            }
        }
        for (int dy = -r + step; dy <= r - step; dy += step) {
            for (int side = 0; side < 2; ++side) {
                int x = wrap_ix(cx + (side == 0 ? -r : r));
                int y = cy + dy;
                if (!is_water_cell(x, y)) continue;
                float d2 = static_cast<float>(r * r + dy * dy);
                if (d2 < best_d2) { best_d2 = d2; best_x = x; best_y = y; }
            }
        }
        if (best_x >= 0) return Vector2(static_cast<float>(best_x), static_cast<float>(best_y));
    }
    return Vector2(-1.0f, -1.0f);
}

Vector2 PixelWarSim::find_nearest_coastal_land_cell(int32_t country_id, float tx, float ty, float max_radius, bool allow_enemy_war) const {
    if (!std::isfinite(tx) || !std::isfinite(ty)) return Vector2(-1.0f, -1.0f);
    int cx = std::clamp(static_cast<int>(std::round(tx)), 1, grid_w - 2);
    int cy = std::clamp(static_cast<int>(std::round(ty)), 1, grid_h - 2);
    auto is_ok_beach = [&](int x, int y) -> bool {
        if (x < 1 || x >= grid_w - 1 || y < 1 || y >= grid_h - 1) return false;
        size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
        if (cell_terrain[idx] == 0) return false;
        uint16_t own = cell_owner[idx];
        bool ok_own = (own == 0) || (own == static_cast<uint16_t>(country_id)) ||
                      are_allies(country_id, own) || has_military_access(country_id, own) ||
                      (allow_enemy_war && are_at_war(country_id, own));
        if (!ok_own) return false;
        return is_water_cell(x - 1, y) || is_water_cell(x + 1, y) || is_water_cell(x, y - 1) || is_water_cell(x, y + 1) ||
               is_water_cell(x - 2, y) || is_water_cell(x + 2, y) || is_water_cell(x, y - 2) || is_water_cell(x, y + 2);
    };
    if (is_ok_beach(cx, cy)) return Vector2(static_cast<float>(cx), static_cast<float>(cy));
    int max_r = std::clamp(static_cast<int>(std::round(max_radius)), 4, 240);
    for (int r = 1; r <= max_r; r += (r < 20 ? 1 : 2)) {
        int step = (r < 20) ? 1 : 2;
        float best_d2 = 1e18f;
        int best_x = -1, best_y = -1;
        for (int dx = -r; dx <= r; dx += step) {
            for (int side = 0; side < 2; ++side) {
                int x = cx + dx;
                int y = cy + (side == 0 ? -r : r);
                if (!is_ok_beach(x, y)) continue;
                float d2 = static_cast<float>(dx * dx + r * r);
                if (d2 < best_d2) { best_d2 = d2; best_x = x; best_y = y; }
            }
        }
        for (int dy = -r + step; dy <= r - step; dy += step) {
            for (int side = 0; side < 2; ++side) {
                int x = cx + (side == 0 ? -r : r);
                int y = cy + dy;
                if (!is_ok_beach(x, y)) continue;
                float d2 = static_cast<float>(r * r + dy * dy);
                if (d2 < best_d2) { best_d2 = d2; best_x = x; best_y = y; }
            }
        }
        if (best_x >= 0) return Vector2(static_cast<float>(best_x), static_cast<float>(best_y));
    }
    return Vector2(-1.0f, -1.0f);
}

void PixelWarSim::smooth_naval_waypoints_los(float sx, float sy, const std::vector<Vector2> &raw, std::vector<Vector2> &out) const {
    out.clear();
    if (raw.empty()) return;
    if (raw.size() <= 2) {
        out = raw;
        return;
    }
    out.reserve(std::min<size_t>(raw.size(), 48));
    Vector2 cur(sx, sy);
    size_t idx = 0;
    const size_t n = raw.size();
    while (idx < n) {
        if (has_clear_water_los(cur.x, cur.y, raw[n - 1].x, raw[n - 1].y)) {
            out.push_back(raw[n - 1]);
            break;
        }
        size_t lo = idx;
        size_t step = 1;
        size_t hi = std::min(n - 1, idx + 48);
        while (lo + step <= hi) {
            size_t probe = lo + step;
            if (has_clear_water_los(cur.x, cur.y, raw[probe].x, raw[probe].y)) {
                lo = probe;
                step <<= 1;
            } else {
                hi = probe - 1;
                break;
            }
        }
        size_t l = lo + 1;
        size_t r = hi;
        size_t best = lo;
        while (l <= r) {
            size_t mid = l + ((r - l) >> 1);
            if (has_clear_water_los(cur.x, cur.y, raw[mid].x, raw[mid].y)) {
                best = mid;
                l = mid + 1;
            } else {
                if (mid == 0) break;
                r = mid - 1;
            }
        }
        out.push_back(raw[best]);
        cur = raw[best];
        idx = best + 1;
    }
}

PixelWarSim::LandPathResult PixelWarSim::compute_naval_path_ex(float sx, float sy, float tx, float ty, int32_t max_expansions) const {
    LandPathResult res;
    res.resolved_goal = Vector2(wrap_x(sx), clamp_y(sy));
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(tx) || !std::isfinite(ty)) return res;

    sx = wrap_x(sx);
    sy = clamp_y(sy);
    tx = wrap_x(tx);
    ty = clamp_y(ty);

    Vector2 start_w = is_water_cell(static_cast<int32_t>(std::round(sx)), static_cast<int32_t>(std::round(sy)))
        ? Vector2(sx, sy) : find_nearest_water_cell(sx, sy, 32.0f);
    Vector2 goal_w = is_water_cell(static_cast<int32_t>(std::round(tx)), static_cast<int32_t>(std::round(ty)))
        ? Vector2(tx, ty) : find_nearest_water_cell(tx, ty, 120.0f);
    if (start_w.x < 0.0f || goal_w.x < 0.0f) return res;

    res.resolved_goal = goal_w;
    if (wrap_dist(start_w.x, start_w.y, goal_w.x, goal_w.y) <= 1.5f) {
        res.waypoints.push_back(goal_w);
        res.reached_goal = true;
        return res;
    }
    if (wrap_dist(start_w.x, start_w.y, goal_w.x, goal_w.y) <= 500.0f && has_clear_water_los(start_w.x, start_w.y, goal_w.x, goal_w.y)) {
        res.waypoints.push_back(goal_w);
        res.reached_goal = true;
        return res;
    }
    if (nav_w <= 0 || nav_h <= 0 || nav_flags.empty() || nav_water_anchor_xy.size() != nav_flags.size()) {
        return res;
    }

    const int32_t ntotal = nav_w * nav_h;
    nav_scratch.ensure_size(ntotal);
    const uint32_t st = nav_scratch.next_stamp();

    const int32_t s_gx = std::clamp(static_cast<int32_t>(start_w.x) / nav_stride, 0, nav_w - 1);
    const int32_t s_gy = std::clamp(static_cast<int32_t>(start_w.y) / nav_stride, 0, nav_h - 1);
    const int32_t g_gx = std::clamp(static_cast<int32_t>(goal_w.x) / nav_stride, 0, nav_w - 1);
    const int32_t g_gy = std::clamp(static_cast<int32_t>(goal_w.y) / nav_stride, 0, nav_h - 1);

    auto get_water_anchor = [&](int32_t gx, int32_t gy, Vector2 &wpt, float &cost) -> bool {
        if (gy < 0 || gy >= nav_h) return false;
        gx = ((gx % nav_w) + nav_w) % nav_w;
        const size_t ni = static_cast<size_t>(gy) * static_cast<size_t>(nav_w) + static_cast<size_t>(gx);
        const uint8_t fl = nav_flags[ni];
        if ((fl & NAV_ANY_WATER) == 0u) return false;
        const uint8_t oxy = nav_water_anchor_xy[ni];
        const int32_t wx = wrap_ix(gx * nav_stride + static_cast<int32_t>(oxy & 0x0Fu));
        const int32_t wy = std::clamp(gy * nav_stride + static_cast<int32_t>(oxy >> 4), 1, grid_h - 2);
        if (!is_water_cell(wx, wy)) return false;
        wpt = Vector2(static_cast<float>(wx), static_cast<float>(wy));
        cost = (fl & NAV_ALL_WATER) ? 1.0f : 1.35f;
        return true;
    };

    const int32_t start_id = s_gy * nav_w + s_gx;
    const int32_t goal_id = g_gy * nav_w + g_gx;
    const float inv_stride = 1.0f / static_cast<float>(nav_stride);
    auto heur = [&](int32_t gx, int32_t gy) -> float {
        int32_t raw_dx = std::abs(gx - g_gx);
        const float dx = static_cast<float>(std::min(raw_dx, nav_w - raw_dx));
        const float dy = static_cast<float>(std::abs(gy - g_gy));
        return (std::max(dx, dy) + 0.41421356f * std::min(dx, dy)) * 1.04f;
    };

    nav_scratch.visit_stamp[static_cast<size_t>(start_id)] = st;
    nav_scratch.g_score[static_cast<size_t>(start_id)] = 0.0f;
    nav_scratch.came_from[static_cast<size_t>(start_id)] = -1;
    nav_scratch.eval_stamp[static_cast<size_t>(start_id)] = st;
    nav_scratch.eval_ok[static_cast<size_t>(start_id)] = 1u;
    nav_scratch.eval_cost[static_cast<size_t>(start_id)] = 1.0f;
    nav_scratch.eval_wpt[static_cast<size_t>(start_id)] = start_w;
    nav_scratch.heap_push(heur(s_gx, s_gy), start_id);

    int32_t best_id = start_id;
    float best_d2 = wrap_dist_sq(start_w.x, start_w.y, goal_w.x, goal_w.y);
    bool found = false;

    static constexpr int32_t kDx[8] = {-1, 1, 0, 0, -1, 1, -1, 1};
    static constexpr int32_t kDy[8] = {0, 0, -1, 1, -1, -1, 1, 1};
    static constexpr float kStep[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

    while (!nav_scratch.heap.empty() && res.nodes_expanded < max_expansions) {
        NavHeapNode cur = nav_scratch.heap_pop();
        const size_t cu = static_cast<size_t>(cur.id);
        if (nav_scratch.closed_stamp[cu] == st) continue;
        nav_scratch.closed_stamp[cu] = st;
        res.nodes_expanded++;

        const int32_t cx = cur.id % nav_w;
        const int32_t cy = cur.id / nav_w;
        const Vector2 &cwpt = nav_scratch.eval_wpt[cu];

        if (cur.id == goal_id) {
            best_id = cur.id;
            found = true;
            break;
        }
        const float cd2 = wrap_dist_sq(cwpt.x, cwpt.y, goal_w.x, goal_w.y);
        if (cd2 < best_d2) {
            best_d2 = cd2;
            best_id = cur.id;
        }
        const float cur_g = nav_scratch.g_score[cu];
        const bool cur_all_water = (nav_flags[cu] & NAV_ALL_WATER) != 0u;

        for (int d = 0; d < 8; ++d) {
            const int32_t ny = cy + kDy[d];
            if (ny < 0 || ny >= nav_h) continue;
            const int32_t nx = (cx + kDx[d] + nav_w) % nav_w;
            const int32_t nid = ny * nav_w + nx;
            const size_t nu = static_cast<size_t>(nid);
            if (nav_scratch.closed_stamp[nu] == st) continue;

            if (nav_scratch.eval_stamp[nu] != st) {
                nav_scratch.eval_stamp[nu] = st;
                Vector2 nwpt;
                float ncost = 1.0f;
                bool ok = get_water_anchor(nx, ny, nwpt, ncost);
                nav_scratch.eval_ok[nu] = ok ? 1u : 0u;
                nav_scratch.eval_wpt[nu] = nwpt;
                nav_scratch.eval_cost[nu] = ncost;
            }
            if (!nav_scratch.eval_ok[nu]) continue;

            const bool nb_all_water = (nav_flags[nu] & NAV_ALL_WATER) != 0u;
            if (!cur_all_water || !nb_all_water) {
                // Verify exact 1px water connectivity across mixed coastal blocks (NEVER jumps peninsulas!)
                if (!has_clear_water_los(cwpt.x, cwpt.y, nav_scratch.eval_wpt[nu].x, nav_scratch.eval_wpt[nu].y)) {
                    continue;
                }
            } else if (d >= 4) {
                // Diagonal open-water corner guard
                const size_t i1 = static_cast<size_t>(cy) * static_cast<size_t>(nav_w) + static_cast<size_t>(nx);
                const size_t i2 = static_cast<size_t>(ny) * static_cast<size_t>(nav_w) + static_cast<size_t>(cx);
                if ((nav_flags[i1] & NAV_ANY_WATER) == 0u || (nav_flags[i2] & NAV_ANY_WATER) == 0u) continue;
            }

            const float ng = cur_g + kStep[d] * nav_scratch.eval_cost[nu];
            if (nav_scratch.visit_stamp[nu] != st || ng < nav_scratch.g_score[nu]) {
                nav_scratch.visit_stamp[nu] = st;
                nav_scratch.g_score[nu] = ng;
                nav_scratch.came_from[nu] = cur.id;
                nav_scratch.heap_push(ng + heur(nx, ny), nid);
            }
        }
    }

    int32_t trace = found ? goal_id : best_id;
    nav_scratch.raw_cells.clear();
    while (trace >= 0 && trace != start_id) {
        nav_scratch.raw_cells.push_back(trace);
        trace = nav_scratch.came_from[static_cast<size_t>(trace)];
        if (nav_scratch.raw_cells.size() > static_cast<size_t>(ntotal)) break;
    }
    std::reverse(nav_scratch.raw_cells.begin(), nav_scratch.raw_cells.end());

    nav_scratch.tmp_pts.clear();
    nav_scratch.tmp_pts.reserve(nav_scratch.raw_cells.size() + 1);
    for (int32_t cid_n : nav_scratch.raw_cells) {
        nav_scratch.tmp_pts.push_back(nav_scratch.eval_wpt[static_cast<size_t>(cid_n)]);
    }
    if (found && (nav_scratch.tmp_pts.empty() || has_clear_water_los(nav_scratch.tmp_pts.back().x, nav_scratch.tmp_pts.back().y, goal_w.x, goal_w.y))) {
        nav_scratch.tmp_pts.push_back(goal_w);
    }
    if (!nav_scratch.tmp_pts.empty()) {
        smooth_naval_waypoints_los(start_w.x, start_w.y, nav_scratch.tmp_pts, res.waypoints);
        res.resolved_goal = res.waypoints.back();
        res.reached_goal = found;
        res.unreachable_clamped = !found;
    } else {
        res.resolved_goal = start_w;
        res.unreachable_clamped = true;
    }
    (void)inv_stride;
    return res;
}

Vector2 PixelWarSim::find_nearest_allowed_land_cell(int32_t country_id, float tx, float ty, float max_radius) const {
    if (!std::isfinite(tx) || !std::isfinite(ty)) return Vector2(-1.0f, -1.0f);
    int cx = std::clamp(static_cast<int>(std::round(tx)), 1, grid_w - 2);
    int cy = std::clamp(static_cast<int>(std::round(ty)), 1, grid_h - 2);
    if (is_land_cell_steppable(country_id, cx, cy)) {
        return Vector2(static_cast<float>(cx), static_cast<float>(cy));
    }
    int max_r = std::clamp(static_cast<int>(std::round(max_radius)), 6, 480);
    for (int r = 2; r <= max_r; r += (r < 32 ? 2 : (r < 120 ? 3 : 5))) {
        int step = (r < 32) ? 2 : 3;
        float best_d2 = 1e18f;
        int best_x = -1, best_y = -1;
        for (int dx = -r; dx <= r; dx += step) {
            int xs[2] = {cx + dx, cx + dx};
            int ys[2] = {cy - r, cy + r};
            for (int k = 0; k < 2; ++k) {
                if (is_land_cell_steppable(country_id, xs[k], ys[k])) {
                    float d2 = static_cast<float>((xs[k] - cx) * (xs[k] - cx) + (ys[k] - cy) * (ys[k] - cy));
                    if (d2 < best_d2) { best_d2 = d2; best_x = xs[k]; best_y = ys[k]; }
                }
            }
        }
        for (int dy = -r + step; dy <= r - step; dy += step) {
            int xs[2] = {cx - r, cx + r};
            int ys[2] = {cy + dy, cy + dy};
            for (int k = 0; k < 2; ++k) {
                if (is_land_cell_steppable(country_id, xs[k], ys[k])) {
                    float d2 = static_cast<float>((xs[k] - cx) * (xs[k] - cx) + (ys[k] - cy) * (ys[k] - cy));
                    if (d2 < best_d2) { best_d2 = d2; best_x = xs[k]; best_y = ys[k]; }
                }
            }
        }
        if (best_x >= 0) return Vector2(static_cast<float>(best_x), static_cast<float>(best_y));
    }
    return Vector2(-1.0f, -1.0f);
}

PixelWarSim::LandPathResult PixelWarSim::compute_land_path_ex(int32_t country_id, NavClass cls,
                                                              float sx, float sy, float tx, float ty,
                                                              int32_t max_expansions, int32_t allow_base_id) const {
    LandPathResult res;
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(tx) || !std::isfinite(ty) ||
        nav_w <= 0 || nav_h <= 0) {
        res.resolved_goal = Vector2(sx, sy);
        return res;
    }

    const float csx = wrap_x(sx);
    const float csy = clamp_y(sy);
    float ctx = wrap_x(tx);
    float cty = clamp_y(ty);
    res.resolved_goal = Vector2(ctx, cty);

    bool target_steppable = is_land_cell_steppable_ex(country_id, cls,
                                                      wrap_ix(static_cast<int32_t>(std::round(ctx))),
                                                      clamp_iy(static_cast<int32_t>(std::round(cty))), allow_base_id);

    // Frontline deep-enemy snap: when targeting an enemy unit/tile slightly behind enemy frontline (not water/neutral!),
    // clamp to the nearest steppable frontline tile within 14 px so A* terminates immediately instead of burning 10k nodes!
    if (!target_steppable) {
        const int32_t gix = wrap_ix(static_cast<int32_t>(std::round(ctx)));
        const int32_t giy = clamp_iy(static_cast<int32_t>(std::round(cty)));
        const uint16_t gown = cell_owner[static_cast<size_t>(giy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gix)];
        if (gown > 0 && are_at_war(country_id, static_cast<int32_t>(gown))) {
            Vector2 near_front = find_nearest_allowed_land_cell(country_id, ctx, cty, 14.0f);
            if (near_front.x >= 0.0f &&
                is_land_cell_steppable_ex(country_id, cls,
                                          wrap_ix(static_cast<int32_t>(std::round(near_front.x))),
                                          clamp_iy(static_cast<int32_t>(std::round(near_front.y))), allow_base_id)) {
                ctx = wrap_x(near_front.x);
                cty = clamp_y(near_front.y);
                res.resolved_goal = Vector2(ctx, cty);
                target_steppable = true;
            }
        }
    }

    const float total_d = wrap_dist(csx, csy, ctx, cty);
    if (total_d < 2.5f && target_steppable) {
        res.waypoints.push_back(Vector2(ctx, cty));
        res.reached_goal = true;
        return res;
    }

    // Exact 1px straight-line LOS fast path (respects armor terrain/fallout avoidance!)
    if (target_steppable && total_d <= 360.0f &&
        has_clear_land_los(country_id, cls, csx, csy, ctx, cty, true, allow_base_id)) {
        res.waypoints.push_back(Vector2(ctx, cty));
        res.reached_goal = true;
        return res;
    }

    const int32_t ntotal = nav_w * nav_h;
    nav_scratch.ensure_size(ntotal);
    const uint32_t st = nav_scratch.next_stamp();

    const int32_t sgx = std::clamp(static_cast<int32_t>(csx) / nav_stride, 0, nav_w - 1);
    const int32_t sgy = std::clamp(static_cast<int32_t>(csy) / nav_stride, 0, nav_h - 1);
    const int32_t tgx = std::clamp(static_cast<int32_t>(ctx) / nav_stride, 0, nav_w - 1);
    const int32_t tgy = std::clamp(static_cast<int32_t>(cty) / nav_stride, 0, nav_h - 1);
    const int32_t start_id = sgy * nav_w + sgx;
    const int32_t goal_id = tgy * nav_w + tgx;

    auto octile_h = [&](int32_t gx, int32_t gy) -> float {
        int32_t raw_dx = std::abs(gx - tgx);
        float adx = static_cast<float>(std::min(raw_dx, nav_w - raw_dx));
        float ady = static_cast<float>(std::abs(gy - tgy));
        float mn = std::min(adx, ady);
        float mx = std::max(adx, ady);
        return (mx + 0.41421356f * mn);
    };

    // Per-search O(1) cell evaluation cache: evaluates every nav cell AT MOST ONCE instead of 9x!
    auto eval_cached = [&](int32_t gx, int32_t gy, float &cost, Vector2 &wpt) -> bool {
        const int32_t nid = gy * nav_w + gx;
        const size_t u_nid = static_cast<size_t>(nid);
        if (nav_scratch.eval_stamp[u_nid] == st) {
            if (!nav_scratch.eval_ok[u_nid]) return false;
            cost = nav_scratch.eval_cost[u_nid];
            wpt = nav_scratch.eval_wpt[u_nid];
            return true;
        }
        nav_scratch.eval_stamp[u_nid] = st;
        bool ok = nav_cell_eval(country_id, cls, gx, gy, cost, wpt, allow_base_id);
        nav_scratch.eval_ok[u_nid] = ok ? 1u : 0u;
        if (ok) {
            nav_scratch.eval_cost[u_nid] = cost;
            nav_scratch.eval_wpt[u_nid] = wpt;
        }
        return ok;
    };

    // Seed start cell and any directly visible immediate neighbor (handles sub-cell wall straddling cleanly!)
    int32_t best_id = -1;
    float best_euclid2 = 1e30f;
    Vector2 best_world(csx, csy);

    auto seed_cell = [&](int32_t gx, int32_t gy, bool force_seed) {
        if (gy < 0 || gy >= nav_h) return;
        gx = ((gx % nav_w) + nav_w) % nav_w;
        float c_dummy = 1.0f;
        Vector2 wpt;
        if (!eval_cached(gx, gy, c_dummy, wpt)) return;
        if (!force_seed && !has_clear_land_los(country_id, cls, csx, csy, wpt.x, wpt.y, false, allow_base_id)) return;
        int32_t nid = gy * nav_w + gx;
        float g0 = wrap_dist(csx, csy, wpt.x, wpt.y) / static_cast<float>(nav_stride);
        if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st || g0 < nav_scratch.g_score[static_cast<size_t>(nid)]) {
            nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
            nav_scratch.g_score[static_cast<size_t>(nid)] = g0;
            nav_scratch.came_from[static_cast<size_t>(nid)] = -1;
            nav_scratch.heap_push(g0 + octile_h(gx, gy) * 1.08f, nid);
            float ed2 = wrap_dist_sq(wpt.x, wpt.y, ctx, cty);
            if (ed2 < best_euclid2) {
                best_euclid2 = ed2;
                best_id = nid;
                best_world = wpt;
            }
        }
    };

    seed_cell(sgx, sgy, false);
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            seed_cell(sgx + dx, sgy + dy, false);
        }
    }
    if (nav_scratch.heap.empty()) {
        seed_cell(sgx, sgy, true);
    }
    if (nav_scratch.heap.empty()) {
        res.resolved_goal = Vector2(csx, csy);
        res.unreachable_clamped = true;
        return res;
    }

    static constexpr int32_t kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
    static constexpr int32_t kDy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
    static constexpr float kStep[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

    int32_t expanded = 0;
    bool found_goal = false;
    while (!nav_scratch.heap.empty() && expanded < max_expansions) {
        NavHeapNode top = nav_scratch.heap_pop();
        const int32_t cur = top.id;
        if (nav_scratch.closed_stamp[static_cast<size_t>(cur)] == st) continue;
        nav_scratch.closed_stamp[static_cast<size_t>(cur)] = st;
        expanded++;

        const int32_t cx = cur % nav_w;
        const int32_t cy = cur / nav_w;
        float cur_cost_dummy = 1.0f;
        Vector2 cur_wpt;
        if (!eval_cached(cx, cy, cur_cost_dummy, cur_wpt)) continue;

        if (cur == goal_id && target_steppable &&
            has_clear_land_los(country_id, cls, cur_wpt.x, cur_wpt.y, ctx, cty, false, allow_base_id)) {
            best_id = cur;
            best_world = Vector2(ctx, cty);
            found_goal = true;
            break;
        }

        const float ed2 = wrap_dist_sq(cur_wpt.x, cur_wpt.y, ctx, cty);
        if (ed2 < best_euclid2) {
            best_euclid2 = ed2;
            best_id = cur;
            best_world = cur_wpt;
        }

        // Check if we can step directly to exact target from an adjacent nav cell (handles thin-wall goal cell)
        int32_t raw_gx_d = std::abs(cx - tgx);
        if (target_steppable && std::min(raw_gx_d, nav_w - raw_gx_d) <= 1 && std::abs(cy - tgy) <= 1 &&
            has_clear_land_los(country_id, cls, cur_wpt.x, cur_wpt.y, ctx, cty, false, allow_base_id)) {
            best_id = cur;
            best_world = Vector2(ctx, cty);
            found_goal = true;
            break;
        }

        const float cur_g = nav_scratch.g_score[static_cast<size_t>(cur)];
        bool ortho_ok[4] = {false, false, false, false};

        for (int d = 0; d < 8; ++d) {
            const int32_t ny = cy + kDy[d];
            if (ny < 0 || ny >= nav_h) continue;
            const int32_t nx = (cx + kDx[d] + nav_w) % nav_w;

            // Strict diagonal corner-cutting guard: BOTH adjacent orthogonal cells must be passable!
            if (d == 4 && (!ortho_ok[0] || !ortho_ok[2])) continue;
            if (d == 5 && (!ortho_ok[1] || !ortho_ok[2])) continue;
            if (d == 6 && (!ortho_ok[0] || !ortho_ok[3])) continue;
            if (d == 7 && (!ortho_ok[1] || !ortho_ok[3])) continue;

            const int32_t nid = ny * nav_w + nx;
            if (nav_scratch.closed_stamp[static_cast<size_t>(nid)] == st) {
                if (d < 4) ortho_ok[d] = true;
                continue;
            }

            float nb_cost = 1.0f;
            Vector2 nb_wpt;
            if (!eval_cached(nx, ny, nb_cost, nb_wpt)) continue;
            if (!nav_edge_passable(country_id, cls, cx, cy, cur_wpt, nx, ny, nb_wpt, allow_base_id)) continue;

            if (d < 4) ortho_ok[d] = true;

            const float ng = cur_g + kStep[d] * nb_cost;
            if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st || ng < nav_scratch.g_score[static_cast<size_t>(nid)]) {
                nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
                nav_scratch.g_score[static_cast<size_t>(nid)] = ng;
                nav_scratch.came_from[static_cast<size_t>(nid)] = cur;
                nav_scratch.heap_push(ng + octile_h(nx, ny) * 1.08f, nid);
            }
        }
    }
    res.nodes_expanded = expanded;

    const bool exhausted_component = nav_scratch.heap.empty();
    if (best_id < 0) {
        res.resolved_goal = Vector2(csx, csy);
        res.unreachable_clamped = true;
        return res;
    }

    // Reconstruct raw nav-cell chain
    nav_scratch.raw_cells.clear();
    int32_t walk = best_id;
    int32_t guard = 0;
    while (walk >= 0 && guard++ < 8192) {
        nav_scratch.raw_cells.push_back(walk);
        walk = nav_scratch.came_from[static_cast<size_t>(walk)];
    }
    std::reverse(nav_scratch.raw_cells.begin(), nav_scratch.raw_cells.end());

    nav_scratch.tmp_pts.clear();
    for (int32_t cid_n : nav_scratch.raw_cells) {
        float cdummy = 1.0f;
        Vector2 wpt;
        if (eval_cached(cid_n % nav_w, cid_n / nav_w, cdummy, wpt)) {
            nav_scratch.tmp_pts.push_back(wpt);
        }
    }

    Vector2 final_pt = best_world;
    if (found_goal) {
        final_pt = Vector2(ctx, cty);
        if (nav_scratch.tmp_pts.empty() || nav_scratch.tmp_pts.back().distance_to(final_pt) > 0.5f) {
            nav_scratch.tmp_pts.push_back(final_pt);
        }
        res.reached_goal = true;
        res.unreachable_clamped = false;
    } else {
        // Refine shoreline / border contact pixel up to nav_stride+2 fine pixels toward clicked target
        if (!nav_scratch.tmp_pts.empty()) {
            Vector2 edge_pt = nav_scratch.tmp_pts.back();
            float rdx = ctx - edge_pt.x;
            float rdy = cty - edge_pt.y;
            float rlen = std::hypot(rdx, rdy);
            if (rlen > 1.0f) {
                float ux = rdx / rlen, uy = rdy / rlen;
                for (int s = 1; s <= nav_stride + 2; ++s) {
                    int32_t px = std::clamp(static_cast<int32_t>(std::round(edge_pt.x + ux * static_cast<float>(s))), 1, grid_w - 2);
                    int32_t py = std::clamp(static_cast<int32_t>(std::round(edge_pt.y + uy * static_cast<float>(s))), 1, grid_h - 2);
                    if (is_land_cell_steppable_ex(country_id, cls, px, py, allow_base_id)) {
                        final_pt = Vector2(static_cast<float>(px), static_cast<float>(py));
                    } else {
                        break;
                    }
                }
                if (nav_scratch.tmp_pts.back().distance_to(final_pt) > 0.5f) {
                    nav_scratch.tmp_pts.push_back(final_pt);
                }
            }
        }
        res.reached_goal = false;
        res.unreachable_clamped = (exhausted_component || !target_steppable);
    }

    res.resolved_goal = final_pt;
    smooth_waypoints_los(country_id, cls, csx, csy, nav_scratch.tmp_pts, res.waypoints, allow_base_id);
    if (res.waypoints.empty()) {
        res.waypoints.push_back(final_pt);
    }
    return res;
}

std::vector<Vector2> PixelWarSim::compute_land_path(int32_t country_id, float sx, float sy, float tx, float ty) const {
    return compute_land_path_ex(country_id, NavClass::INFANTRY, sx, sy, tx, ty, 20000, 0).waypoints;
}

std::vector<Vector2> PixelWarSim::generate_compact_arrival_slots(int32_t country_id, NavClass cls,
                                                                 float anchor_x, float anchor_y, size_t count) const {
    std::vector<Vector2> slots;
    if (count == 0) return slots;
    slots.reserve(count);

    float ax = std::clamp(anchor_x, 1.0f, static_cast<float>(grid_w - 2));
    float ay = std::clamp(anchor_y, 1.0f, static_cast<float>(grid_h - 2));
    if (!is_strict_land_cell(static_cast<int32_t>(std::round(ax)), static_cast<int32_t>(std::round(ay)))) {
        Vector2 safe = find_nearest_allowed_land_cell(country_id, ax, ay, 48.0f);
        if (safe.x < 0.0f || !is_strict_land_cell(static_cast<int32_t>(std::round(safe.x)), static_cast<int32_t>(std::round(safe.y)))) {
            safe = find_strict_country_land_cell(country_id, ax, ay, true, true);
        }
        ax = safe.x;
        ay = safe.y;
    }
    slots.emplace_back(ax, ay);
    if (count == 1) return slots;

    const float sc = grid_scale_factor();
    const int32_t step_px = std::clamp(static_cast<int32_t>(std::round(1.30f * sc)), 2, 5); // ~3px on 3840x1920 -> tight compact formation!
    static constexpr int32_t kRad = 32;
    static constexpr int32_t kDim = kRad * 2 + 1; // 65x65 = 4225 cells
    static constexpr int32_t kTotal = kDim * kDim;

    if (static_cast<int32_t>(slot_bfs_stamp.size()) != kTotal) {
        slot_bfs_stamp.assign(static_cast<size_t>(kTotal), 0u);
        slot_bfs_gen = 1u;
    }
    if (slot_bfs_gen >= 0xFFFFFFFCu) {
        std::fill(slot_bfs_stamp.begin(), slot_bfs_stamp.end(), 0u);
        slot_bfs_gen = 1u;
    }
    const uint32_t gen = ++slot_bfs_gen;
    slot_bfs_queue.clear();

    const int32_t center_idx = kRad * kDim + kRad;
    slot_bfs_stamp[static_cast<size_t>(center_idx)] = gen;
    slot_bfs_queue.push_back(center_idx);

    static constexpr int32_t kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
    static constexpr int32_t kDy[8] = {0, 0, 1, -1, 1, 1, -1, -1};

    size_t head = 0;
    while (head < slot_bfs_queue.size() && slots.size() < count) {
        const int32_t cur = slot_bfs_queue[head++];
        const int32_t gx = (cur % kDim) - kRad;
        const int32_t gy = (cur / kDim) - kRad;
        const float cur_x = ax + static_cast<float>(gx * step_px);
        const float cur_y = ay + static_cast<float>(gy * step_px);

        for (int d = 0; d < 8 && slots.size() < count; ++d) {
            const int32_t ngx = gx + kDx[d];
            const int32_t ngy = gy + kDy[d];
            if (ngx < -kRad || ngx > kRad || ngy < -kRad || ngy > kRad) continue;
            const int32_t nidx = (ngy + kRad) * kDim + (ngx + kRad);
            if (slot_bfs_stamp[static_cast<size_t>(nidx)] == gen) continue;
            slot_bfs_stamp[static_cast<size_t>(nidx)] = gen;

            const float nx = ax + static_cast<float>(ngx * step_px);
            const float ny = ay + static_cast<float>(ngy * step_px);
            if (nx < 1.0f || nx > static_cast<float>(grid_w - 2) ||
                ny < 1.0f || ny > static_cast<float>(grid_h - 2)) {
                continue;
            }
            if (!is_land_cell_steppable_ex(country_id, cls, static_cast<int32_t>(std::round(nx)),
                                           static_cast<int32_t>(std::round(ny)), 0)) {
                continue;
            }
            // Guarantee strict land connectivity from parent slot (NEVER jumps across water/border!)
            if (!has_clear_land_los(country_id, cls, cur_x, cur_y, nx, ny, false, 0)) {
                continue;
            }
            slots.emplace_back(nx, ny);
            slot_bfs_queue.push_back(nidx);
        }
    }

    // Tiny island / peninsula fallback: stack cleanly onto already verified connected passable slots
    const size_t valid_n = slots.size();
    while (slots.size() < count) {
        slots.push_back(slots[slots.size() % valid_n]);
    }
    return slots;
}

void PixelWarSim::assign_unit_nav_path(UnitData &u, const std::vector<Vector2> &wps, float tx, float ty,
                                       float gx, float gy) {
    u.target_x = wrap_x(tx);
    u.target_y = clamp_y(ty);
    u.group_goal_x = wrap_x(gx);
    u.group_goal_y = clamp_y(gy);
    u.path_waypoints = wps;
    u.path_wp_idx = 0;
    u.path_nav_ver = nav_version;
    u.stuck_ticks = 0;
    u.no_progress_ticks = 0;
    u.reroute_cooldown = 0;
    u.slide_dir = 0;
    u.needs_repath = false;

    const float first_x = (!u.path_waypoints.empty()) ? u.path_waypoints[0].x : u.target_x;
    const float first_y = (!u.path_waypoints.empty()) ? u.path_waypoints[0].y : u.target_y;
    const float fdx = wrap_dx(u.x, first_x);
    const float fdy = first_y - u.y;
    const float flen = std::hypot(fdx, fdy);
    u.last_wp_dist = flen;
    if (flen > 1e-3f) {
        u.facing_angle = std::atan2(fdy, fdx);
    }
}

Vector2 PixelWarSim::clamp_move_to_allowed_border(int32_t country_id, float sx, float sy,
                                                  float tx, float ty, int32_t *out_blocked_cid) const {
    if (out_blocked_cid) *out_blocked_cid = 0;
    if (!std::isfinite(tx) || !std::isfinite(ty)) return Vector2(sx, sy);
    float cx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    float cy = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));
    size_t dest_idx = static_cast<size_t>(static_cast<int>(cy)) * static_cast<size_t>(grid_w) + static_cast<size_t>(static_cast<int>(cx));
    uint16_t dest_own = cell_owner[dest_idx];

    if (dest_own > 0 && !can_land_unit_enter_country(country_id, static_cast<int32_t>(dest_own))) {
        if (out_blocked_cid) *out_blocked_cid = static_cast<int32_t>(dest_own);
    }

    if (!is_land_cell_steppable(country_id, static_cast<int>(cx), static_cast<int>(cy))) {
        Vector2 near_ok = find_nearest_allowed_land_cell(country_id, cx, cy, 420.0f);
        if (near_ok.x >= 0.0f) return near_ok;
    }
    return Vector2(cx, cy);
}

void PixelWarSim::prune_abandoned_human_lassos(int32_t country_id) {
    if (country_id != human_country_id) return;
    for (auto lit = lasso_orders.begin(); lit != lasso_orders.end();) {
        if (lit->second.country_id == country_id) {
            bool any_left = false;
            for (const UnitData &u : units.dense()) {
                if (u.country_id == country_id && u.lasso_order_id == lit->first) {
                    any_left = true;
                    break;
                }
            }
            if (!any_left) {
                lit = lasso_orders.erase(lit);
                continue;
            }
        }
        ++lit;
    }
}

bool PixelWarSim::are_neighbors(int32_t a, int32_t b) const {
    return (get_diplo_flags(a, b) & DIPLO_NEIGHBOR) != 0u;
}

bool PixelWarSim::is_great_power(const CountryData &c) const {
    static const std::unordered_set<std::string> kMajorIsos = {
        "USA", "RUS", "CHN", "IND", "DEU", "FRA", "GBR", "JPN", "BRA", "ITA",
        "CAN", "KOR", "ESP", "TUR", "AUS", "MEX", "IDN", "SAU", "IRN", "POL"
    };
    if (kMajorIsos.count(c.iso_code) > 0) return true;
    if (c.gdp_billions > 200.0) return true;
    if (count_country_units(c.id) > 15) return true;
    return false;
}

double PixelWarSim::get_relations_internal(int32_t a, int32_t b) const {
    if (a == b) return 100.0;
    auto ia = countries.find(a);
    auto ib = countries.find(b);
    if (ia == countries.end() || ib == countries.end()) return 0.0;
    double analyzer_bonus = static_cast<double>(compute_analyzer_relation_bonus_tenths(a, b)) / 10.0;
    auto rit = ia->second.relations.find(b);
    if (rit != ia->second.relations.end()) {
        return std::clamp(rit->second + analyzer_bonus, -100.0, 100.0);
    }
    if (are_at_war(a, b)) return std::clamp(-90.0 + analyzer_bonus, -100.0, 100.0);
    double base = 5.0;
    if (ia->second.alliance_id > 0 && ia->second.alliance_id == ib->second.alliance_id) base += 55.0;
    else if (ia->second.overlord_id == b || ib->second.overlord_id == a) base += 45.0;
    else if (ia->second.government == ib->second.government) base += 12.0;
    else if ((ia->second.government == "democracy" && (ib->second.government == "communism" || ib->second.government == "authoritarian")) ||
             (ib->second.government == "democracy" && (ia->second.government == "communism" || ia->second.government == "authoritarian"))) {
        base -= 12.0;
    }
    if (ib->second.ai_archetype == "friendly_ally" && a == human_country_id) base += 40.0;
    if (ia->second.ai_archetype == "friendly_ally" && b == human_country_id) base += 40.0;
    if (is_great_power(ia->second) && is_great_power(ib->second) &&
        !(ia->second.alliance_id > 0 && ia->second.alliance_id == ib->second.alliance_id)) {
        base -= 18.0;
    }
    return std::clamp(base + analyzer_bonus, -100.0, 100.0);
}

void PixelWarSim::adjust_relations_internal(int32_t a, int32_t b, double delta) {
    if (a == b || !countries.count(a) || !countries.count(b)) return;
    const CountryData &ca = countries.at(a);
    const CountryData &cb = countries.at(b);
    double base = 5.0;
    auto rit = ca.relations.find(b);
    if (rit != ca.relations.end()) {
        base = rit->second;
    } else if (are_at_war(a, b)) {
        base = -90.0;
    } else {
        if (ca.alliance_id > 0 && ca.alliance_id == cb.alliance_id) base += 55.0;
        else if (ca.overlord_id == b || cb.overlord_id == a) base += 45.0;
        else if (ca.government == cb.government) base += 12.0;
        else if ((ca.government == "democracy" && (cb.government == "communism" || cb.government == "authoritarian")) ||
                 (cb.government == "democracy" && (ca.government == "communism" || ca.government == "authoritarian"))) {
            base -= 12.0;
        }
        if (cb.ai_archetype == "friendly_ally" && a == human_country_id) base += 40.0;
        if (ca.ai_archetype == "friendly_ally" && b == human_country_id) base += 40.0;
        if (is_great_power(ca) && is_great_power(cb) && !(ca.alliance_id > 0 && ca.alliance_id == cb.alliance_id)) {
            base -= 18.0;
        }
    }
    double nxt = std::clamp(base + delta, -100.0, 100.0);
    countries[a].relations[b] = nxt;
    countries[b].relations[a] = nxt;
}

double PixelWarSim::get_relations(int32_t a, int32_t b) const {
    return get_relations_internal(a, b);
}

void PixelWarSim::init_country_cell_counts() {
    for (auto &ckv : countries) {
        ckv.second.current_cells = 0;
    }
    for (uint16_t own : cell_owner) {
        if (own == 0) continue;
        auto it = countries.find(static_cast<int32_t>(own));
        if (it != countries.end()) it->second.current_cells++;
    }
    for (auto &ckv : countries) {
        if (ckv.second.starting_cells == 0) {
            ckv.second.starting_cells = std::max<uint32_t>(1u, ckv.second.current_cells);
        }
    }
}

bool PixelWarSim::has_tech(const CountryData &c, const std::string &tech_id) const {
    if (tech_id.empty()) return true;
    return std::find(c.completed_techs.begin(), c.completed_techs.end(), tech_id) != c.completed_techs.end();
}

double PixelWarSim::get_tech_bonus(const CountryData &c, const std::string &effect_key) const {
    double total = 0.0;
    for (const auto &tid : c.completed_techs) {
        auto it = tech_index.find(tid);
        if (it != tech_index.end() && tech_catalog[it->second].effect_key == effect_key) {
            total += tech_catalog[it->second].effect_val;
        }
    }
    return total;
}

int64_t PixelWarSim::compute_active_army_personnel(int32_t country_id) const {
    int64_t total = 0;
    for (const UnitData &u : units.dense()) {
        if (u.country_id != country_id) continue;
        double hp_frac = std::clamp(static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)), 0.1, 1.0);
        total += static_cast<int64_t>(std::llround(static_cast<double>(u.cached_manpower_cost) * hp_frac));
    }
    return total;
}

int32_t PixelWarSim::count_country_units(int32_t country_id) const {
    int32_t cnt = 0;
    for (const UnitData &u : units.dense()) {
        if (u.country_id == country_id) cnt++;
    }
    return cnt;
}

int32_t PixelWarSim::compute_country_mil_factories(int32_t country_id) const {
    const CountryData *cp = get_country_ptr(country_id);
    if (cp) return cp->cached_mil_factories;
    return 0;
}

int32_t PixelWarSim::compute_country_supply_limit(int32_t country_id) const {
    if (sandbox.enabled && sandbox.unlimited_supply_cap) return 9999;
    const CountryData *cp = get_country_ptr(country_id);
    if (cp) return std::clamp(cp->cached_supply_limit, 5, 65);
    return 5;
}

double PixelWarSim::compute_country_army_upkeep(int32_t country_id, double *out_oil_need) const {
    if (sandbox.enabled && sandbox.free_army_upkeep) {
        if (out_oil_need) *out_oil_need = 0.0;
        return 0.0;
    }
    double base_upkeep = 0.0;
    double oil_need = 0.0;
    int32_t ucnt = 0;
    for (const UnitData &u : units.dense()) {
        if (u.country_id != country_id) continue;
        ucnt++;
        const double gar_upk_m = (u.garrison_base_id > 0) ? 0.55 : 1.0;
        const double gar_oil_m = (u.garrison_base_id > 0) ? 0.30 : 1.0;
        base_upkeep += u.cached_daily_upkeep * gar_upk_m;
        oil_need += u.cached_daily_oil * gar_oil_m;
    }
    int32_t cap = compute_country_supply_limit(country_id);
    if (ucnt > cap) {
        double excess = static_cast<double>(ucnt - cap) / static_cast<double>(std::max(1, cap));
        base_upkeep *= (1.0 + excess * 2.5);
    }
    if (out_oil_need) *out_oil_need = oil_need;
    return base_upkeep;
}

double PixelWarSim::compute_country_military_power(int32_t country_id) const {
    double power = 0.0;
    for (const UnitData &u : units.dense()) {
        if (u.country_id == country_id) {
            power += static_cast<double>(u.attack + u.defense + u.breakthrough) *
                     (static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)));
        }
    }
    const CountryData *cp = get_country_ptr(country_id);
    if (cp) {
        power += std::sqrt(std::max(1.0, cp->gdp_billions)) * 2.5;
    }
    return power;
}

void PixelWarSim::rebuild_country_neighbors() {
    country_neighbors.clear();
    const int32_t strait_reach = std::max(12, static_cast<int32_t>(std::round(18.0f * grid_scale_factor())));

    for (int32_t y = 0; y < grid_h; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int32_t x = 0; x < grid_w; ++x) {
            uint16_t c1 = cell_owner[row + x];
            if (c1 == 0) continue;

            {
                int32_t x_next = (x + 1 < grid_w) ? (x + 1) : 0;
                uint16_t c2 = cell_owner[row + static_cast<size_t>(x_next)];
                if (c2 > 0 && c2 != c1) {
                    country_neighbors[c1].insert(c2);
                    country_neighbors[c2].insert(c1);
                }
            }
            if (y + 1 < grid_h) {
                uint16_t c2 = cell_owner[row + grid_w + x];
                if (c2 > 0 && c2 != c1) {
                    country_neighbors[c1].insert(c2);
                    country_neighbors[c2].insert(c1);
                }
            }

            // Sample short maritime straits every 4th coastal pixel (wrapping across 180 deg Pacific -> Chukotka <-> Alaska!)
            if (((x & 3) == 0) && ((y & 3) == 0)) {
                static constexpr int kDx[4] = {1, -1, 0, 0};
                static constexpr int kDy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int ny = y + kDy[d];
                    if (ny < 0 || ny >= grid_h) continue;
                    int nx = wrap_ix(x + kDx[d]);
                    if (cell_owner[static_cast<size_t>(ny) * grid_w + static_cast<size_t>(nx)] != 0) continue;
                    for (int step = 2; step <= strait_reach; step += 2) {
                        int sy = y + kDy[d] * step;
                        if (sy < 0 || sy >= grid_h) break;
                        int sx = wrap_ix(x + kDx[d] * step);
                        uint16_t hit = cell_owner[static_cast<size_t>(sy) * grid_w + static_cast<size_t>(sx)];
                        if (hit > 0) {
                            if (hit != c1) {
                                country_neighbors[c1].insert(hit);
                                country_neighbors[hit].insert(c1);
                            }
                            break;
                        }
                    }
                }
            }
        }
    }
    neighbors_dirty = false;
    rebuild_diplo_matrix();
}

void PixelWarSim::load_tech_and_unit_catalogs(const String &tech_json_path, const String &units_json_path) {
    tech_catalog.clear();
    tech_index.clear();
    unit_catalog.clear();
    unit_index.clear();

    if (FileAccess::file_exists(tech_json_path)) {
        Ref<FileAccess> f = FileAccess::open(tech_json_path, FileAccess::READ);
        if (f.is_valid()) {
            Variant parsed = JSON::parse_string(f->get_as_text());
            if (parsed.get_type() == Variant::DICTIONARY) {
                Dictionary root = parsed;
                Array arr = root.get("technologies", Array());
                for (int i = 0; i < arr.size(); ++i) {
                    Dictionary td = arr[i];
                    TechDef t;
                    t.id = String(td.get("id", "")).utf8().get_data();
                    t.name = String(td.get("name", "")).utf8().get_data();
                    t.branch = String(td.get("branch", "industry")).utf8().get_data();
                    t.tier = static_cast<int>(td.get("tier", 1));
                    t.cost = static_cast<double>(td.get("cost", 100.0));
                    t.effect_key = String(td.get("effect_key", "")).utf8().get_data();
                    t.effect_val = static_cast<double>(td.get("effect_val", 0.0));
                    t.desc = String(td.get("desc", "")).utf8().get_data();
                    Array prs = td.get("prereqs", Array());
                    for (int j = 0; j < prs.size(); ++j) {
                        t.prereqs.push_back(String(prs[j]).utf8().get_data());
                    }
                    tech_index[t.id] = tech_catalog.size();
                    tech_catalog.push_back(std::move(t));
                }
            }
        }
    }

    if (FileAccess::file_exists(units_json_path)) {
        Ref<FileAccess> f = FileAccess::open(units_json_path, FileAccess::READ);
        if (f.is_valid()) {
            Variant parsed = JSON::parse_string(f->get_as_text());
            if (parsed.get_type() == Variant::DICTIONARY) {
                Dictionary root = parsed;
                Array arr = root.get("units", Array());
                for (int i = 0; i < arr.size(); ++i) {
                    Dictionary ud = arr[i];
                    UnitTypeDef u;
                    u.id = String(ud.get("id", "")).utf8().get_data();
                    u.name = String(ud.get("name", "")).utf8().get_data();
                    u.category = String(ud.get("category", "ground")).utf8().get_data();
                    u.domain = static_cast<int>(ud.get("domain", 0));
                    u.max_hp = static_cast<double>(ud.get("max_hp", 100.0));
                    u.attack = static_cast<double>(ud.get("attack", 15.0));
                    u.defense = static_cast<double>(ud.get("defense", 12.0));
                    u.breakthrough = static_cast<double>(ud.get("breakthrough", 10.0));
                    u.speed = static_cast<double>(ud.get("speed", 1.0));
                    u.cost_treasury = static_cast<double>(ud.get("cost_treasury", 120.0));
                    u.cost_steel = static_cast<double>(ud.get("cost_steel", 20.0));
                    u.cost_oil = static_cast<double>(ud.get("cost_oil", 5.0));
                    u.cost_tungsten = static_cast<double>(ud.get("cost_tungsten", 0.0));
                    u.cost_manpower = static_cast<int64_t>(ud.get("cost_manpower", 12000));
                    u.req_mil_factories = static_cast<int32_t>(ud.get("req_mil_factories", 0));
                    u.build_days = static_cast<int32_t>(ud.get("build_days", 0));
                    u.daily_upkeep = static_cast<double>(ud.get("daily_upkeep", 2.6));
                    u.daily_oil = static_cast<double>(ud.get("daily_oil", 0.15));
                    u.req_tech = String(ud.get("req_tech", "")).utf8().get_data();
                    Dictionary models = ud.get("national_models", Dictionary());
                    Array mkeys = models.keys();
                    for (int k = 0; k < mkeys.size(); ++k) {
                        std::string iso = String(mkeys[k]).utf8().get_data();
                        std::string mname = String(models[mkeys[k]]).utf8().get_data();
                        u.national_models[iso] = mname;
                    }
                    unit_index[u.id] = unit_catalog.size();
                    unit_catalog.push_back(std::move(u));
                }
            }
        }
    }
}

void PixelWarSim::rebuild_region_cell_counts() {
    for (auto &kv : regions) {
        kv.second.cell_count = 0;
        kv.second.is_coastal = false;
        kv.second.min_x = grid_w;
        kv.second.max_x = -1;
        kv.second.min_y = grid_h;
        kv.second.max_y = -1;
    }
    for (int y = 0; y < grid_h; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int x = 0; x < grid_w; ++x) {
            size_t idx = row + x;
            uint16_t rid = cell_region[idx];
            if (rid == 0) continue;
            auto it = regions.find(rid);
            if (it == regions.end()) continue;
            RegionData &r = it->second;
            r.cell_count++;
            if (x < r.min_x) r.min_x = x;
            if (x > r.max_x) r.max_x = x;
            if (y < r.min_y) r.min_y = y;
            if (y > r.max_y) r.max_y = y;
            if (!r.is_coastal) {
                if ((x > 0 && cell_terrain[idx - 1] == 0) ||
                    (x + 1 < grid_w && cell_terrain[idx + 1] == 0) ||
                    (y > 0 && cell_terrain[idx - grid_w] == 0) ||
                    (y + 1 < grid_h && cell_terrain[idx + grid_w] == 0)) {
                    r.is_coastal = true;
                }
            }
        }
    }
}

int32_t PixelWarSim::compute_country_econ_supply_cap(const CountryData &c, int64_t core_pop) const {
    double gdp = std::max(1.0, c.gdp_billions);
    double pop_term = std::min(7.0, static_cast<double>(std::max<int64_t>(0, core_pop)) / 28000000.0);
    return std::clamp(static_cast<int32_t>(std::lround(3.0 + std::sqrt(gdp) * 0.95 + pop_term)), 5, 65);
}

void PixelWarSim::recompute_country_aggregates() {
    std::unordered_map<int32_t, int32_t> infra_acc;
    std::unordered_map<int32_t, int64_t> core_pop_acc;
    infra_acc.reserve(countries.size());
    core_pop_acc.reserve(countries.size());
    for (auto &kv : countries) {
        kv.second.total_population = 0;
        kv.second.housing_capacity = 0;
        kv.second.cached_mil_factories = 0;
        kv.second.cached_supply_limit = 5;
        kv.second.alive = false;
    }
    for (const auto &rkv : regions) {
        const auto &r = rkv.second;
        auto it = countries.find(r.owner_id);
        if (it != countries.end()) {
            const bool is_occ = (r.core_owner_id > 0 && r.owner_id != r.core_owner_id);
            const double occ_eco_m = is_occ ? 0.22 : 1.0;
            const double occ_pop_m = is_occ ? 0.15 : 1.0;
            it->second.total_population += r.population;
            it->second.housing_capacity += r.housing_capacity;
            it->second.cached_mil_factories += static_cast<int32_t>(std::lround(static_cast<double>(r.mil_factories) * occ_eco_m));
            infra_acc[r.owner_id] += static_cast<int32_t>(std::lround(static_cast<double>(r.infrastructure) * occ_eco_m));
            core_pop_acc[r.owner_id] += is_occ
                ? static_cast<int64_t>(std::llround(static_cast<double>(r.population) * occ_pop_m))
                : r.population;
            it->second.alive = true;
            if (r.is_capital) {
                it->second.cap_x = r.cx;
                it->second.cap_y = r.cy;
            }
        }
    }
    for (auto &kv : countries) {
        auto &c = kv.second;
        int32_t inf_v = infra_acc.count(c.id) ? infra_acc[c.id] : 0;
        int64_t cpop_v = core_pop_acc.count(c.id) ? core_pop_acc[c.id] : 0;
        int32_t ind_cap = 4 + static_cast<int32_t>(std::lround(static_cast<double>(c.cached_mil_factories) * 0.65)) + (inf_v / 16);
        int32_t econ_cap = compute_country_econ_supply_cap(c, cpop_v);
        c.cached_supply_limit = std::clamp(std::min(ind_cap, econ_cap), 5, 65);
        if (c.total_population > 0 && c.manpower <= 0 && sim_tick == 0) {
            static constexpr double kConscRate[5] = {0.015, 0.030, 0.055, 0.095, 0.160};
            double rate = kConscRate[std::clamp(c.conscription_law, 0, 4)];
            int64_t init_mp = static_cast<int64_t>(static_cast<double>(c.total_population) * rate);
            c.manpower = std::min(c.total_population / 4, std::max<int64_t>(120, init_mp));
        }
    }
    // Rebuild flat fast indices & refresh O(1) capitulation region counters!
    rebuild_fast_indices();
    refresh_capitulation_region_counts();
}

bool PixelWarSim::load_baked_world(const String &ownership_png_path, const String &regions_png_path,
                                   const String &terrain_png_path, const String &metadata_json_path,
                                   const String &tech_json_path, const String &units_json_path, int32_t diff) {
    difficulty = std::clamp(diff, 0, 4);
    load_tech_and_unit_catalogs(tech_json_path, units_json_path);

    Ref<Image> own_img = load_png_clean(ownership_png_path);
    Ref<Image> reg_img = load_png_clean(regions_png_path);
    Ref<Image> ter_img = load_png_clean(terrain_png_path);
    if (!own_img.is_valid() || !reg_img.is_valid() || !ter_img.is_valid()) {
        UtilityFunctions::printerr("PixelWarSim: Failed to load baked map PNGs.");
        return false;
    }

    grid_w = own_img->get_width();
    grid_h = own_img->get_height();
    configure_chunk_grid();
    sandbox = SandboxSettings{};
    sandbox_start_mult_applied = false;
    net_last_sandbox_hash = 0;
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);

    cell_owner.assign(total, 0);
    cell_region.assign(total, 0);
    cell_terrain.assign(total, 0);
    cell_flags.assign(total, 0x40u); // supplied=1, bunker=0, aa=0, fallout=0
    cell_capture_prog.assign(total, 0u);
    cell_fallout_lvl.assign(total, 0u);
    active_captures.clear();
    active_fallout.clear();
    active_missiles.clear();
    fallout_zones.clear();
    pending_nuke_detonations.clear();
    net_nuke_detonations.clear();
    maritime_trade_routes.clear();
    next_missile_id = 1;
    next_fallout_zone_id = 1;
    next_trade_route_id = 1;

    own_img->convert(Image::FORMAT_RGBA8);
    reg_img->convert(Image::FORMAT_RGBA8);
    ter_img->convert(Image::FORMAT_RGBA8);

    PackedByteArray own_bytes = own_img->get_data();
    PackedByteArray reg_bytes = reg_img->get_data();
    PackedByteArray ter_bytes = ter_img->get_data();
    const uint8_t *op = own_bytes.ptr();
    const uint8_t *rp = reg_bytes.ptr();
    const uint8_t *tp = ter_bytes.ptr();

    for (size_t i = 0; i < total; ++i) {
        size_t o = i * 4;
        uint16_t cid = static_cast<uint16_t>(op[o]) | (static_cast<uint16_t>(op[o + 1]) << 8);
        uint16_t rid = static_cast<uint16_t>(rp[o]) | (static_cast<uint16_t>(rp[o + 1]) << 8);
        uint8_t ter = tp[o + 3];
        if (cid == 0) {
            ter = 0;
        } else if (ter == 0 || ter > 7) {
            ter = 1;
        }
        cell_owner[i] = cid;
        cell_region[i] = rid;
        cell_terrain[i] = ter;
    }

    countries.clear();
    regions.clear();
    units.clear();
    lasso_orders.clear();
    ai_country_states.clear();
    alliances.clear();
    active_wars.clear();
    pending_peace_conferences.clear();
    pending_diplo_proposals.clear();
    next_diplo_prop_id = 1;
    un_resolutions.clear();
    military_bases.clear();
    active_battles.clear();
    construction_queue.clear();
    unit_production_queue.clear();
    spawn_release_queue.clear();
    spawn_source_cooldown.clear();
    synced_spawn_badges.clear();
    pending_fire_events.clear();
    net_fire_events.clear();
    pending_destroy_events.clear();
    net_destroy_events.clear();
    next_unit_prod_id = 1;
    next_spawn_release_id = 1;
    next_war_id = 1;
    next_un_res_id = 1;
    next_base_id = 1;
    next_peace_conf_id = 1;
    recent_events.clear();
    net_dirty_cells.clear();
    net_dirty_set.clear();
    net_dirty_regions.clear();
    sim_tick = 0;
    game_year = 2026;
    game_month = 1;
    game_day = 1;
    next_unit_id = 1;
    next_lasso_id = 1;
    next_alliance_id = 1;
    next_region_id = 1;
    next_country_id = 1;
    next_battle_id = 1;
    next_construction_id = 1;

    if (!FileAccess::file_exists(metadata_json_path)) {
        UtilityFunctions::printerr("PixelWarSim: Missing metadata JSON: ", metadata_json_path);
        return false;
    }
    Ref<FileAccess> mf = FileAccess::open(metadata_json_path, FileAccess::READ);
    Variant parsed = JSON::parse_string(mf->get_as_text());
    if (parsed.get_type() != Variant::DICTIONARY) return false;
    Dictionary root = parsed;

    Array c_arr = root.get("countries", Array());
    for (int i = 0; i < c_arr.size(); ++i) {
        Dictionary cd = c_arr[i];
        CountryData c;
        c.id = static_cast<int32_t>(cd.get("id", i + 1));
        c.iso_code = String(cd.get("iso", "UNK")).utf8().get_data();
        c.name = String(cd.get("name", "Country")).utf8().get_data();
        c.capital_name = String(cd.get("capital", "Capital")).utf8().get_data();
        c.leader_name = String(cd.get("leader", String::utf8("Глава государства"))).utf8().get_data();
        c.currency_name = String(cd.get("currency_name", String::utf8("Кредит"))).utf8().get_data();
        c.currency_code = String(cd.get("currency_code", "CRD")).utf8().get_data();
        c.bonus_text = String(cd.get("bonus", String::utf8("Промышленная мощь +10%"))).utf8().get_data();
        c.continent = String(cd.get("continent", "other")).utf8().get_data();
        c.color_rgb = parse_hex_color(String(cd.get("color", "#4A90E2")).utf8().get_data());
        c.flag_layout = String(cd.get("flag_layout", "h_tri")).utf8().get_data();
        c.flag_c1 = parse_hex_color(String(cd.get("flag_c1", "#FFFFFF")).utf8().get_data(), 0xFFFFFF);
        c.flag_c2 = parse_hex_color(String(cd.get("flag_c2", "#0039A6")).utf8().get_data(), 0x0039A6);
        c.flag_c3 = parse_hex_color(String(cd.get("flag_c3", "#D52B1E")).utf8().get_data(), 0xD52B1E);
        c.flag_emblem = String(cd.get("flag_emblem", "none")).utf8().get_data();
        c.government = String(cd.get("government", "democracy")).utf8().get_data();
        c.ai_archetype = String(cd.get("ai_archetype", "defender")).utf8().get_data();
        c.gdp_billions = static_cast<double>(cd.get("gdp", 300.0));
        c.treasury = std::max(500.0, c.gdp_billions * 1.4);
        c.stability = static_cast<double>(cd.get("stability", 74.0));
        c.happiness = static_cast<double>(cd.get("happiness", 72.0));
        c.res_oil = static_cast<double>(cd.get("oil", 180.0));
        c.res_steel = static_cast<double>(cd.get("steel", 260.0));
        c.res_tungsten = static_cast<double>(cd.get("tungsten", 90.0));
        c.res_uranium = static_cast<double>(cd.get("uranium", 40.0));
        c.res_food = static_cast<double>(cd.get("food", 320.0));
        c.cap_x = static_cast<float>(cd.get("cap_x", grid_w * 0.5f));
        c.cap_y = static_cast<float>(cd.get("cap_y", grid_h * 0.5f));
        c.label_x = static_cast<float>(cd.get("label_x", c.cap_x));
        c.label_y = static_cast<float>(cd.get("label_y", c.cap_y));
        c.label_span = static_cast<float>(cd.get("label_span", 80.0f));
        c.area_px = static_cast<uint32_t>(std::max<int64_t>(1, static_cast<int64_t>(cd.get("area_px", 100))));
        c.alliance_id = static_cast<int32_t>(cd.get("alliance_id", 0));

        Array st = cd.get("starting_techs", Array());
        for (int j = 0; j < st.size(); ++j) {
            std::string tid = String(st[j]).utf8().get_data();
            if (tid.rfind("nuc_", 0) != 0) {
                c.completed_techs.push_back(tid);
            }
        }
        next_country_id = std::max(next_country_id, c.id + 1);
        countries[c.id] = std::move(c);
    }

    Array r_arr = root.get("regions", Array());
    for (int i = 0; i < r_arr.size(); ++i) {
        Dictionary rd = r_arr[i];
        RegionData r;
        r.id = static_cast<int32_t>(rd.get("id", i + 1));
        r.name = String(rd.get("name", String::utf8("Область"))).utf8().get_data();
        r.city_name = String(rd.get("city", String::utf8("Город"))).utf8().get_data();
        r.owner_id = static_cast<int32_t>(rd.get("country_id", 1));
        r.core_owner_id = r.owner_id;
        r.is_capital = static_cast<bool>(rd.get("is_capital", false));
        r.cx = static_cast<float>(rd.get("x", grid_w * 0.5f));
        r.cy = static_cast<float>(rd.get("y", grid_h * 0.5f));
        r.population = std::max<int64_t>(500, static_cast<int64_t>(rd.get("population", 1500000)));
        r.housing_districts = std::max(1, static_cast<int32_t>(std::ceil(static_cast<double>(r.population) / 350000.0)));
        r.housing_capacity = std::max<int64_t>(r.population + 500, static_cast<int64_t>(r.housing_districts) * 420000LL);
        r.civ_factories = static_cast<int32_t>(rd.get("civ_factories", r.is_capital ? 5 : 2));
        r.mil_factories = static_cast<int32_t>(rd.get("mil_factories", r.is_capital ? 4 : 1));
        r.dockyards = static_cast<int32_t>(rd.get("dockyards", 0));
        r.power_plants = static_cast<int32_t>(rd.get("power_plants", r.is_capital ? 4 : 2));
        r.infrastructure = static_cast<int32_t>(rd.get("infrastructure", r.is_capital ? 6 : 3));
        r.bunkers = static_cast<int32_t>(rd.get("bunkers", r.is_capital ? 1 : 0));
        r.aa_batteries = static_cast<int32_t>(rd.get("aa_batteries", r.is_capital ? 1 : 0));
        r.shelters = static_cast<int32_t>(rd.get("shelters", r.is_capital ? 2 : 1));
        r.oil_wells = static_cast<int32_t>(rd.get("oil_wells", 1));
        r.steel_mines = static_cast<int32_t>(rd.get("steel_mines", 1));
        r.tungsten_mines = static_cast<int32_t>(rd.get("tungsten_mines", 0));
        r.uranium_mines = static_cast<int32_t>(rd.get("uranium_mines", 0));
        r.farms = static_cast<int32_t>(rd.get("farms", 2));
        next_region_id = std::max(next_region_id, r.id + 1);
        regions[r.id] = std::move(r);
    }

    Array a_arr = root.get("alliances", Array());
    for (int i = 0; i < a_arr.size(); ++i) {
        Dictionary ad = a_arr[i];
        AllianceData al;
        al.id = static_cast<int32_t>(ad.get("id", i + 1));
        al.name = String(ad.get("name", String::utf8("Союз"))).utf8().get_data();
        al.emblem = String(ad.get("emblem", "shield")).utf8().get_data();
        al.color_hex = String(ad.get("color", "#3B82F6")).utf8().get_data();
        al.charter_type = detect_charter_type(al.name);
        al.leader_id = static_cast<int32_t>(ad.get("leader_id", 1));
        Array mem = ad.get("members", Array());
        for (int j = 0; j < mem.size(); ++j) {
            int32_t m = static_cast<int32_t>(mem[j]);
            al.members.push_back(m);
            if (countries.count(m)) countries[m].alliance_id = al.id;
        }
        next_alliance_id = std::max(next_alliance_id, al.id + 1);
        alliances[al.id] = std::move(al);
    }

    rebuild_region_cell_counts();
    for (size_t i = 0; i < total; ++i) {
        uint16_t rid = cell_region[i];
        if (rid == 0) continue;
        auto it = regions.find(rid);
        if (it != regions.end()) {
            if (it->second.bunkers > 0) set_cell_bunker(i, static_cast<uint8_t>(std::min(5, it->second.bunkers)));
            if (it->second.aa_batteries > 0) set_cell_aa(i, static_cast<uint8_t>(std::min(5, it->second.aa_batteries)));
        }
    }
    rebuild_country_neighbors();
    init_country_cell_counts();
    recompute_country_aggregates();
    init_geo_economy_for_world(false);
    spawn_starting_forces();
    sanitize_land_units_off_water();
    recompute_supply_encirclements();

    // Fresh entropy world_seed on every new SP/MP match unless explicitly pinned by caller/lobby!
    if (!seed_explicitly_set) {
        active_random_seed = generate_entropy_seed();
    }
    rng.seed(static_cast<uint32_t>(active_random_seed));
    seed_explicitly_set = false;
    last_global_ai_war_tick = 0;
    is_custom_map_world = false;
    save_meta_players_json.clear();
    init_ai_doctrines_from_seed();

    initialized = true;
    recompute_map_checksum();
    reset_network_delta_trackers();
    mark_all_chunks_dirty(true);
    rebuild_nav_grid_full();
    palette_dirty = true;
    return true;
}

bool PixelWarSim::generate_procedural_world(int32_t seed, int32_t width, int32_t height, int32_t num_countries,
                                            const String &tech_json_path, const String &units_json_path, int32_t diff) {
    difficulty = std::clamp(diff, 0, 4);
    load_tech_and_unit_catalogs(tech_json_path, units_json_path);

    grid_w = std::clamp(width, 256, 2048);
    grid_h = std::clamp(height, 128, 1024);
    configure_chunk_grid();
    sandbox = SandboxSettings{};
    sandbox_start_mult_applied = false;
    net_last_sandbox_hash = 0;
    num_countries = std::clamp(num_countries, 4, 24);
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);

    cell_owner.assign(total, 0);
    cell_region.assign(total, 0);
    cell_terrain.assign(total, 0);
    cell_flags.assign(total, 0x40u);
    cell_capture_prog.assign(total, 0u);
    cell_fallout_lvl.assign(total, 0u);
    active_captures.clear();
    active_fallout.clear();
    active_missiles.clear();
    fallout_zones.clear();
    pending_nuke_detonations.clear();
    net_nuke_detonations.clear();
    maritime_trade_routes.clear();
    next_missile_id = 1;
    next_fallout_zone_id = 1;
    next_trade_route_id = 1;

    countries.clear();
    regions.clear();
    units.clear();
    lasso_orders.clear();
    ai_country_states.clear();
    alliances.clear();
    active_wars.clear();
    pending_peace_conferences.clear();
    pending_diplo_proposals.clear();
    next_diplo_prop_id = 1;
    un_resolutions.clear();
    military_bases.clear();
    active_battles.clear();
    construction_queue.clear();
    unit_production_queue.clear();
    spawn_release_queue.clear();
    spawn_source_cooldown.clear();
    synced_spawn_badges.clear();
    pending_fire_events.clear();
    net_fire_events.clear();
    pending_destroy_events.clear();
    net_destroy_events.clear();
    next_unit_prod_id = 1;
    next_spawn_release_id = 1;
    next_war_id = 1;
    next_un_res_id = 1;
    next_base_id = 1;
    next_peace_conf_id = 1;
    recent_events.clear();
    net_dirty_cells.clear();
    net_dirty_set.clear();
    net_dirty_regions.clear();
    sim_tick = 0;
    game_year = 2026;
    game_month = 1;
    game_day = 1;
    next_unit_id = 1;
    next_lasso_id = 1;
    next_alliance_id = 1;
    next_region_id = 1;
    next_country_id = 1;
    next_battle_id = 1;
    next_construction_id = 1;

    std::mt19937 gen(static_cast<uint32_t>(seed));

    std::vector<std::pair<int, int>> land_cells;
    land_cells.reserve(total / 2);
    for (int y = 0; y < grid_h; ++y) {
        float ny = static_cast<float>(y) / static_cast<float>(grid_h);
        float lat_edge = std::sin(ny * 3.14159265f);
        for (int x = 0; x < grid_w; ++x) {
            float nx = static_cast<float>(x) / static_cast<float>(grid_w);
            float n = fbm(nx * 5.2f, ny * 3.4f, seed) * 0.85f + lat_edge * 0.28f;
            size_t idx = static_cast<size_t>(y) * grid_w + x;
            if (n > 0.54f && y > 8 && y < grid_h - 8) {
                float elev = fbm(nx * 12.0f, ny * 9.0f, seed + 511);
                uint8_t ter = 1;
                if (ny < 0.14f || ny > 0.86f) ter = 5;
                else if (elev > 0.68f) ter = 3;
                else if (ny > 0.36f && ny < 0.64f && elev < 0.42f) ter = 4;
                else if (elev > 0.48f) ter = 2;
                cell_terrain[idx] = ter;
                if ((x % 4 == 0) && (y % 4 == 0)) land_cells.emplace_back(x, y);
            }
        }
    }

    static const uint32_t kPalette[] = {
        0x2E8B57, 0x3B7DDD, 0xD9534F, 0xE6A117, 0x8E5CD6, 0x2AA198, 0xD96B27, 0x62A832,
        0xC74375, 0x4E73DF, 0xB8860B, 0x5B9AA0, 0x9B59B6, 0xE74C3C, 0x1ABC9C, 0xF39C12,
        0x27AE60, 0x2980B9, 0xD35400, 0x7F8C8D, 0xC0392B, 0x16A085, 0x8E44AD, 0x2C3E50
    };
    static const char *kNames[] = {
        "Северная Республика", "Империя Запада", "Восточный Союз", "Южная Федерация",
        "Валгария", "Нордланд", "Солярис", "Карпатия", "Тайгария", "Океания",
        "Аркадия", "Великая Степь", "Атлантида", "Кронштадтия", "Аурелия", "Вестмарк",
        "Дальнеземье", "Сарматия", "Эльдорадо", "Борея", "Гиперборея", "Фронтир", "Зенит", "Омега"
    };
    static const char *kArch[] = {"friendly_ally", "expansionist", "defender", "tech_rusher", "bloc_builder"};
    static const char *kGovs[] = {"democracy", "authoritarian", "communism", "monarchy", "technocracy"};

    struct SeedPt { float x, y; int32_t cid; int32_t rid; };
    std::vector<SeedPt> seeds;
    for (int i = 0; i < num_countries && !land_cells.empty(); ++i) {
        std::pair<int, int> best = land_cells[gen() % land_cells.size()];
        float best_d = -1.0f;
        for (int tries = 0; tries < 24; ++tries) {
            auto cand = land_cells[gen() % land_cells.size()];
            float md = 1e9f;
            for (const auto &s : seeds) {
                float dx = static_cast<float>(cand.first) - s.x;
                float dy = static_cast<float>(cand.second) - s.y;
                md = std::min(md, dx * dx + dy * dy);
            }
            if (md > best_d) { best_d = md; best = cand; }
        }
        int32_t cid = next_country_id++;
        CountryData c;
        c.id = cid;
        c.iso_code = "C" + std::to_string(cid);
        c.name = kNames[i % 24];
        c.capital_name = std::string("Град-") + std::to_string(cid);
        c.leader_name = "Верховный Главнокомандующий";
        c.currency_name = "Кредит";
        c.currency_code = "CR" + std::to_string(cid);
        c.continent = "custom";
        c.color_rgb = kPalette[i % 24];
        c.flag_c1 = c.color_rgb;
        c.flag_c2 = 0xF1F5F9;
        c.flag_c3 = kPalette[(i + 7) % 24];
        c.flag_emblem = (i % 2 == 0) ? "shield" : "star";
        c.government = kGovs[i % 5];
        c.ai_archetype = kArch[i % 5];
        c.is_ai = (cid != 1);
        c.cap_x = static_cast<float>(best.first);
        c.cap_y = static_cast<float>(best.second);
        c.label_x = c.cap_x;
        c.label_y = c.cap_y;
        c.label_span = 110.0f;
        c.area_px = 5000;
        c.treasury = 2200.0;
        c.gdp_billions = 420.0;
        countries[cid] = c;

        for (int sub = 0; sub < 3; ++sub) {
            int32_t rid = next_region_id++;
            float ox = (sub == 0) ? 0.0f : static_cast<float>(static_cast<int>(gen() % 44) - 22);
            float oy = (sub == 0) ? 0.0f : static_cast<float>(static_cast<int>(gen() % 32) - 16);
            float rx = std::clamp(c.cap_x + ox, 4.0f, static_cast<float>(grid_w - 5));
            float ry = std::clamp(c.cap_y + oy, 4.0f, static_cast<float>(grid_h - 5));
            RegionData r;
            r.id = rid;
            r.owner_id = cid;
            r.core_owner_id = cid;
            r.is_capital = (sub == 0);
            r.name = (sub == 0) ? (c.name + " (Центр)") : ("Область " + std::to_string(rid));
            r.city_name = (sub == 0) ? c.capital_name : ("Город-" + std::to_string(rid));
            r.cx = rx;
            r.cy = ry;
            r.population = (sub == 0) ? 8500000LL : 3200000LL;
            r.housing_districts = (sub == 0) ? 24 : 10;
            r.housing_capacity = static_cast<int64_t>(r.housing_districts) * 420000LL;
            r.civ_factories = (sub == 0) ? 5 : 2;
            r.mil_factories = (sub == 0) ? 4 : 2;
            r.power_plants = (sub == 0) ? 4 : 2;
            regions[rid] = r;
            seeds.push_back({rx, ry, cid, rid});
        }
    }

    for (int y = 0; y < grid_h; ++y) {
        for (int x = 0; x < grid_w; ++x) {
            size_t idx = static_cast<size_t>(y) * grid_w + x;
            if (cell_terrain[idx] == 0) continue;
            float best_d = 1e12f;
            int32_t best_cid = 0;
            int32_t best_rid = 0;
            for (const auto &s : seeds) {
                float dx = static_cast<float>(x) - s.x;
                float dy = static_cast<float>(y) - s.y;
                float d = dx * dx + dy * dy;
                if (d < best_d) {
                    best_d = d;
                    best_cid = s.cid;
                    best_rid = s.rid;
                }
            }
            cell_owner[idx] = static_cast<uint16_t>(best_cid);
            cell_region[idx] = static_cast<uint16_t>(best_rid);
        }
    }

    rebuild_region_cell_counts();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    init_country_cell_counts();
    recompute_country_aggregates();
    init_geo_economy_for_world(false);
    spawn_starting_forces();
    sanitize_land_units_off_water();
    recompute_supply_encirclements();
    initialized = true;
    active_random_seed = (seed > 0) ? seed : generate_entropy_seed();
    rng.seed(static_cast<uint32_t>(active_random_seed));
    seed_explicitly_set = false;
    last_global_ai_war_tick = 0;
    is_custom_map_world = true;
    save_meta_players_json.clear();
    init_ai_doctrines_from_seed();
    recompute_map_checksum();
    reset_network_delta_trackers();
    mark_all_chunks_dirty(true);
    rebuild_nav_grid_full();
    palette_dirty = true;
    return true;
}

void PixelWarSim::spawn_starting_forces() {
    std::unordered_map<int32_t, std::vector<const RegionData *>> regs_by_country;
    for (const auto &rkv : regions) {
        if (rkv.second.cell_count > 4 || rkv.second.is_capital) {
            regs_by_country[rkv.second.owner_id].push_back(&rkv.second);
        }
    }
    const float sc = grid_scale_factor();
    for (const auto &ckv : countries) {
        const auto &c = ckv.second;
        if (!c.alive) continue;
        auto rit = regs_by_country.find(c.id);
        if (rit == regs_by_country.end() || rit->second.empty()) continue;
        auto &my_regs = rit->second;
        std::sort(my_regs.begin(), my_regs.end(), [](const RegionData *a, const RegionData *b) {
            if (a->is_capital != b->is_capital) return a->is_capital > b->is_capital;
            // Prefer substantial mainland provinces over tiny detached islands (e.g. Jeju 30px vs mainland Korea!)
            const bool a_tiny = (a->cell_count < 55);
            const bool b_tiny = (b->cell_count < 55);
            if (a_tiny != b_tiny) return !a_tiny;
            return a->population > b->population;
        });

        int force_scale = (c.gdp_billions > 4000.0) ? 7
                        : (c.gdp_billions > 1500.0 ? 6
                        : (c.gdp_billions > 550.0 ? 5
                        : (c.gdp_billions > 220.0 ? 3
                        : (c.gdp_billions > 70.0 ? 2 : 1))));
        static const char *kStartTypes[] = {"infantry", "mbt", "artillery", "ifv", "fighter", "attack_heli", "infantry"};
        size_t spread = std::min<size_t>(my_regs.size(), 6);
        for (int i = 0; i < force_scale; ++i) {
            const RegionData *r = my_regs[static_cast<size_t>(i) % spread];
            std::string utype = kStartTypes[i % 7];
            auto uit = unit_index.find(utype);
            int32_t dom = (uit != unit_index.end()) ? unit_catalog[uit->second].domain : 0;
            float pref_x = std::clamp(r->cx + static_cast<float>((i % 3) - 1) * 2.5f * sc, 1.0f, static_cast<float>(grid_w - 2));
            float pref_y = std::clamp(r->cy + static_cast<float>((i / 3) - 1) * 2.5f * sc, 1.0f, static_cast<float>(grid_h - 2));
            Vector2 pos(pref_x, pref_y);
            if (dom == 0) {
                pos = find_free_spawn_cell_in_region(c.id, 0, r->id, pref_x, pref_y, 1.8f);
                int32_t px = std::clamp(static_cast<int32_t>(std::round(pos.x)), 0, grid_w - 1);
                int32_t py = std::clamp(static_cast<int32_t>(std::round(pos.y)), 0, grid_h - 1);
                if (pos.x < 0.0f || !is_strict_land_cell(px, py)) {
                    pos = find_strict_country_land_cell(c.id, r->cx, r->cy, false, true);
                }
            }
            UnitData u;
            u.id = next_unit_id++;
            u.country_id = c.id;
            u.type_id = utype;
            u.x = pos.x;
            u.y = pos.y;
            u.target_x = u.x;
            u.target_y = u.y;
            u.group_goal_x = u.x;
            u.group_goal_y = u.y;
            if (uit != unit_index.end()) {
                const auto &def = unit_catalog[uit->second];
                u.domain = def.domain;
                u.max_hp = static_cast<float>(def.max_hp);
                u.hp = u.max_hp;
                u.attack = static_cast<float>(def.attack);
                u.defense = static_cast<float>(def.defense);
                u.breakthrough = static_cast<float>(def.breakthrough);
                u.speed = static_cast<float>(def.speed);
                auto mit = def.national_models.find(c.iso_code);
                u.model_name = (mit != def.national_models.end()) ? mit->second : def.name;
            } else {
                u.model_name = utype;
            }
            init_unit_combat_stats(u);
            units.insert_or_assign(std::move(u));
        }

        // Coastal major powers begin with an initial amphibious БДК & escort destroyer in coastal waters
        if (c.gdp_billions > 1000.0) {
            const RegionData *port_r = nullptr;
            for (const RegionData *mr : my_regs) {
                if (mr->is_coastal) { port_r = mr; break; }
            }
            if (port_r) {
                static const char *kStartNavy[2] = {"transport_ship", "destroyer"};
                for (int ni = 0; ni < 2; ++ni) {
                    auto uit_n = unit_index.find(kStartNavy[ni]);
                    if (uit_n == unit_index.end()) continue;
                    const auto &def_n = unit_catalog[uit_n->second];
                    Vector2 wpt = find_free_spawn_cell_spiral(c.id, 2, port_r->cx, port_r->cy, 2.5f);
                    if (is_water_cell(static_cast<int>(wpt.x), static_cast<int>(wpt.y))) {
                        spawn_unit_at_point(c.id, def_n, wpt.x, wpt.y, "", 0);
                    }
                }
            }
        }
    }
}

int32_t PixelWarSim::create_custom_country(const Dictionary &passport_dict) {
    int32_t cid = next_country_id++;
    CountryData c;
    c.id = cid;
    c.iso_code = String(passport_dict.get("iso", "CST")).utf8().get_data();
    c.name = String(passport_dict.get("name", String::utf8("Новое Государство"))).utf8().get_data();
    c.capital_name = String(passport_dict.get("capital", String::utf8("Новая Столица"))).utf8().get_data();
    c.leader_name = String(passport_dict.get("leader", String::utf8("Основатель"))).utf8().get_data();
    c.currency_name = String(passport_dict.get("currency_name", String::utf8("Рубль"))).utf8().get_data();
    c.currency_code = String(passport_dict.get("currency_code", "CST")).utf8().get_data();
    c.bonus_text = String(passport_dict.get("bonus", String::utf8("Дух нации: +15% к захвату и экономике"))).utf8().get_data();
    c.continent = "custom";
    c.color_rgb = parse_hex_color(String(passport_dict.get("color", "#22C55E")).utf8().get_data(), 0x22C55E);
    c.flag_layout = String(passport_dict.get("flag_layout", "h_tri")).utf8().get_data();
    c.flag_c1 = parse_hex_color(String(passport_dict.get("flag_c1", "#FFFFFF")).utf8().get_data(), 0xFFFFFF);
    c.flag_c2 = parse_hex_color(String(passport_dict.get("flag_c2", "#2563EB")).utf8().get_data(), 0x2563EB);
    c.flag_c3 = parse_hex_color(String(passport_dict.get("flag_c3", "#DC2626")).utf8().get_data(), 0xDC2626);
    c.flag_emblem = String(passport_dict.get("flag_emblem", "eagle")).utf8().get_data();
    c.government = String(passport_dict.get("government", "democracy")).utf8().get_data();
    c.is_ai = false;
    c.alive = true;
    c.treasury = 3500.0;
    c.gdp_billions = 650.0;
    c.stability = 85.0;
    c.happiness = 82.0;
    c.res_oil = 400.0;
    c.res_steel = 500.0;
    c.res_tungsten = 150.0;
    c.res_uranium = 80.0;
    c.res_food = 500.0;
    countries[cid] = std::move(c);
    rebuild_fast_indices();
    init_eco_for_custom_country(cid);
    rebuild_diplo_matrix();
    palette_dirty = true;
    mark_all_chunks_dirty(false);
    return cid;
}

int32_t PixelWarSim::create_custom_region(int32_t country_id, const String &region_name,
                                          const String &city_name, float cx, float cy, bool is_capital) {
    int32_t rid = next_region_id++;
    RegionData r;
    r.id = rid;
    r.owner_id = country_id;
    r.core_owner_id = country_id;
    r.name = region_name.utf8().get_data();
    r.city_name = city_name.utf8().get_data();
    r.cx = std::clamp(cx, 1.0f, static_cast<float>(grid_w - 2));
    r.cy = std::clamp(cy, 1.0f, static_cast<float>(grid_h - 2));
    r.is_capital = is_capital;
    r.population = is_capital ? 5500000LL : 1800000LL;
    r.housing_districts = is_capital ? 16 : 6;
    r.housing_capacity = static_cast<int64_t>(r.housing_districts) * 420000LL;
    r.civ_factories = is_capital ? 5 : 2;
    r.mil_factories = is_capital ? 4 : 1;
    r.power_plants = 3;
    r.infrastructure = 5;
    regions[rid] = r;
    if (is_capital && countries.count(country_id)) {
        countries[country_id].cap_x = r.cx;
        countries[country_id].cap_y = r.cy;
        countries[country_id].label_x = r.cx;
        countries[country_id].label_y = r.cy;
        countries[country_id].capital_name = r.city_name;
    }
    recompute_country_aggregates();
    mark_all_chunks_dirty(false);
    return rid;
}

void PixelWarSim::editor_paint_territory(int32_t country_id, int32_t region_id, float cx, float cy,
                                         float radius, int32_t terrain_override) {
    int r_i = std::max(1, static_cast<int>(std::ceil(radius)));
    int min_x = std::max(0, static_cast<int>(cx) - r_i);
    int max_x = std::min(grid_w - 1, static_cast<int>(cx) + r_i);
    int min_y = std::max(0, static_cast<int>(cy) - r_i);
    int max_y = std::min(grid_h - 1, static_cast<int>(cy) + r_i);
    float r2 = radius * radius;

    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            float dx = static_cast<float>(x) - cx;
            float dy = static_cast<float>(y) - cy;
            if (dx * dx + dy * dy > r2) continue;
            uint32_t idx = static_cast<uint32_t>(y * grid_w + x);
            if (terrain_override >= 0 && terrain_override <= 7) {
                cell_terrain[idx] = static_cast<uint8_t>(terrain_override);
                if (terrain_override == 0) {
                    cell_owner[idx] = 0;
                    cell_region[idx] = 0;
                    active_captures.erase(idx);
                    if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
                    mark_cell_dirty(idx, true);
                    continue;
                }
            }
            if (cell_terrain[idx] == 0 && terrain_override < 0) continue;
            if (country_id >= 0) cell_owner[idx] = static_cast<uint16_t>(country_id);
            if (region_id >= 0) cell_region[idx] = static_cast<uint16_t>(region_id);
            active_captures.erase(idx);
            if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
            mark_cell_dirty(idx, true);
        }
    }
    if (regions.count(region_id) && country_id > 0) {
        regions[region_id].owner_id = country_id;
    }
    rebuild_region_cell_counts();
    recompute_country_aggregates();
    neighbors_dirty = true;
    invalidate_nav_diplomacy();
}

void PixelWarSim::editor_carve_lasso_country(int32_t country_id, int32_t region_id,
                                             const PackedVector2Array &polygon) {
    if (polygon.size() < 3) return;
    std::vector<float> vx, vy;
    float min_x = static_cast<float>(grid_w), max_x = 0.0f;
    float min_y = static_cast<float>(grid_h), max_y = 0.0f;
    for (int i = 0; i < polygon.size(); ++i) {
        float px = polygon[i].x;
        float py = polygon[i].y;
        vx.push_back(px);
        vy.push_back(py);
        min_x = std::min(min_x, px);
        max_x = std::max(max_x, px);
        min_y = std::min(min_y, py);
        max_y = std::max(max_y, py);
    }
    int x0 = std::clamp(static_cast<int>(min_x), 0, grid_w - 1);
    int x1 = std::clamp(static_cast<int>(max_x), 0, grid_w - 1);
    int y0 = std::clamp(static_cast<int>(min_y), 0, grid_h - 1);
    int y1 = std::clamp(static_cast<int>(max_y), 0, grid_h - 1);

    float sum_x = 0.0f, sum_y = 0.0f;
    int count = 0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            uint32_t idx = static_cast<uint32_t>(y * grid_w + x);
            if (cell_terrain[idx] == 0) continue;
            if (point_in_polygon(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, vx, vy)) {
                cell_owner[idx] = static_cast<uint16_t>(country_id);
                cell_region[idx] = static_cast<uint16_t>(region_id);
                active_captures.erase(idx);
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
                mark_cell_dirty(idx, true);
                sum_x += static_cast<float>(x);
                sum_y += static_cast<float>(y);
                count++;
            }
        }
    }
    if (count > 0 && regions.count(region_id)) {
        regions[region_id].owner_id = country_id;
        regions[region_id].cx = sum_x / static_cast<float>(count);
        regions[region_id].cy = sum_y / static_cast<float>(count);
        if (regions[region_id].is_capital && countries.count(country_id)) {
            countries[country_id].cap_x = regions[region_id].cx;
            countries[country_id].cap_y = regions[region_id].cy;
            countries[country_id].label_x = regions[region_id].cx;
            countries[country_id].label_y = regions[region_id].cy;
            countries[country_id].area_px = static_cast<uint32_t>(count);
        }
    }
    rebuild_region_cell_counts();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    recompute_country_aggregates();
    recompute_supply_encirclements();
    invalidate_nav_diplomacy();
}

void PixelWarSim::editor_rename_region_and_city(int32_t region_id, const String &region_name,
                                                const String &city_name, bool set_capital,
                                                float cap_x, float cap_y) {
    auto it = regions.find(region_id);
    if (it == regions.end()) return;
    if (!region_name.is_empty()) it->second.name = region_name.utf8().get_data();
    if (!city_name.is_empty()) it->second.city_name = city_name.utf8().get_data();
    if (cap_x > 0.0f && cap_y > 0.0f) {
        it->second.cx = std::clamp(cap_x, 1.0f, static_cast<float>(grid_w - 2));
        it->second.cy = std::clamp(cap_y, 1.0f, static_cast<float>(grid_h - 2));
    }
    if (set_capital) {
        int32_t owner = it->second.owner_id;
        for (auto &rkv : regions) {
            if (rkv.second.owner_id == owner) rkv.second.is_capital = false;
        }
        it->second.is_capital = true;
        if (countries.count(owner)) {
            countries[owner].capital_name = it->second.city_name;
            countries[owner].cap_x = it->second.cx;
            countries[owner].cap_y = it->second.cy;
        }
    }
    palette_dirty = true;
}

void PixelWarSim::cmd_update_country_passport(int32_t country_id, const Dictionary &passport) {
    auto it = countries.find(country_id);
    if (it == countries.end()) return;
    CountryData &c = it->second;
    if (passport.has("name")) c.name = String(passport["name"]).utf8().get_data();
    if (passport.has("capital")) c.capital_name = String(passport["capital"]).utf8().get_data();
    if (passport.has("leader")) c.leader_name = String(passport["leader"]).utf8().get_data();
    if (passport.has("currency_name")) c.currency_name = String(passport["currency_name"]).utf8().get_data();
    if (passport.has("currency_code")) c.currency_code = String(passport["currency_code"]).utf8().get_data();
    if (passport.has("bonus")) c.bonus_text = String(passport["bonus"]).utf8().get_data();
    if (passport.has("government")) c.government = String(passport["government"]).utf8().get_data();
    if (passport.has("color")) c.color_rgb = parse_hex_color(String(passport["color"]).utf8().get_data(), c.color_rgb);
    if (passport.has("flag_layout")) c.flag_layout = String(passport["flag_layout"]).utf8().get_data();
    if (passport.has("flag_c1")) c.flag_c1 = parse_hex_color(String(passport["flag_c1"]).utf8().get_data(), c.flag_c1);
    if (passport.has("flag_c2")) c.flag_c2 = parse_hex_color(String(passport["flag_c2"]).utf8().get_data(), c.flag_c2);
    if (passport.has("flag_c3")) c.flag_c3 = parse_hex_color(String(passport["flag_c3"]).utf8().get_data(), c.flag_c3);
    if (passport.has("flag_emblem")) c.flag_emblem = String(passport["flag_emblem"]).utf8().get_data();
    for (auto &rkv : regions) {
        if (rkv.second.owner_id == country_id && rkv.second.is_capital) {
            rkv.second.city_name = c.capital_name;
        }
    }
    palette_dirty = true;
}

void PixelWarSim::paint_bunker_or_aa_in_region(int32_t region_id, bool is_aa, uint8_t new_level) {
    uint8_t clamped = std::min<uint8_t>(new_level, 5);
    const RegionData *rp = get_region_ptr(region_id);
    if (!rp || rp->max_x < rp->min_x || rp->max_y < rp->min_y) return;
    const int x0 = std::clamp(rp->min_x, 0, grid_w - 1);
    const int x1 = std::clamp(rp->max_x, 0, grid_w - 1);
    const int y0 = std::clamp(rp->min_y, 0, grid_h - 1);
    const int y1 = std::clamp(rp->max_y, 0, grid_h - 1);
    const uint16_t rid_u16 = static_cast<uint16_t>(region_id);
    for (int y = y0; y <= y1; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int x = x0; x <= x1; ++x) {
            const size_t i = row + static_cast<size_t>(x);
            if (cell_region[i] == rid_u16) {
                if (is_aa) set_cell_aa(i, clamped);
                else set_cell_bunker(i, clamped);
                mark_cell_dirty(static_cast<uint32_t>(i));
            }
        }
    }
}

void PixelWarSim::apply_finished_building(CountryData &c, RegionData &r, const std::string &bt, int32_t count) {
    if (bt == "housing") {
        r.housing_districts += count;
        r.housing_capacity += static_cast<int64_t>(count) * 420000LL;
        c.happiness = std::min(100.0, c.happiness + 1.5 * count);
        c.stability = std::min(100.0, c.stability + 0.8 * count);
        c.gdp_billions += 0.12 * count;
    } else if (bt == "civ_factory") {
        r.civ_factories += count;
        c.gdp_billions += 0.35 * count;
    } else if (bt == "mil_factory") {
        r.mil_factories += count;
        c.gdp_billions += 0.15 * count;
    } else if (bt == "dockyard") r.dockyards += count;
    else if (bt == "power_plant") r.power_plants += count;
    else if (bt == "infrastructure") {
        r.infrastructure = std::min(10, r.infrastructure + count);
        c.gdp_billions += 0.15 * count;
    } else if (bt == "bunker") {
        int max_b = 3 + static_cast<int>(get_tech_bonus(c, "bunker_cap"));
        r.bunkers = std::min(std::min(5, max_b), r.bunkers + count);
        paint_bunker_or_aa_in_region(r.id, false, static_cast<uint8_t>(r.bunkers));
    } else if (bt == "aa_battery") {
        r.aa_batteries = std::min(5, r.aa_batteries + count);
        paint_bunker_or_aa_in_region(r.id, true, static_cast<uint8_t>(r.aa_batteries));
    } else if (bt == "shelter") {
        r.shelters = std::min(10, r.shelters + count);
    } else if (bt == "nuclear_silo") {
        r.nuclear_silos += count;
        if (has_tech(c, "nuc_icbm")) {
            c.nukes_strategic += count; // Newly commissioned ICBM silo comes armed with 1 strategic missile!
        }
    } else if (bt == "oil_well") r.oil_wells += count;
    else if (bt == "steel_mine") r.steel_mines += count;
    else if (bt == "tungsten_mine") r.tungsten_mines += count;
    else if (bt == "uranium_mine") r.uranium_mines += count;
    else if (bt == "farm") r.farms += count;
    net_dirty_regions.insert(r.id);
    refresh_country_daily_income_preview(c.id);
    geo_net_version++;
    geo_net_dirty = true;
}

bool PixelWarSim::cmd_build_in_region(int32_t country_id, int32_t region_id,
                                      const String &building_type, int32_t count) {
    return cmd_build_in_region_by(country_id, region_id, building_type, count, String(""));
}

bool PixelWarSim::cmd_build_in_region_by(int32_t country_id, int32_t region_id,
                                         const String &building_type, int32_t count, const String &by_nick) {
    if (count <= 0) return false;
    auto cit = countries.find(country_id);
    auto rit = regions.find(region_id);
    if (cit == countries.end() || rit == regions.end()) return false;
    if (rit->second.owner_id != country_id) return false;

    CountryData &c = cit->second;
    RegionData &r = rit->second;
    std::string bt = building_type.utf8().get_data();

    double cost_t = 120.0;
    double cost_steel = 15.0;
    double cost_tung = 0.0;
    int32_t base_days = 7;
    if (bt == "housing") { cost_t = 90.0; cost_steel = 10.0; base_days = 4; }
    else if (bt == "civ_factory") { cost_t = 220.0; cost_steel = 30.0; base_days = 10; }
    else if (bt == "mil_factory") { cost_t = 240.0; cost_steel = 35.0; base_days = 11; }
    else if (bt == "dockyard") { cost_t = 260.0; cost_steel = 40.0; base_days = 12; if (!r.is_coastal) return false; }
    else if (bt == "power_plant") { cost_t = 180.0; cost_steel = 20.0; base_days = 8; }
    else if (bt == "infrastructure") { cost_t = 140.0; cost_steel = 20.0; base_days = 6; }
    else if (bt == "bunker") { cost_t = 170.0; cost_steel = 35.0; base_days = 8; }
    else if (bt == "aa_battery") { cost_t = 340.0; cost_steel = 40.0; cost_tung = 14.0; base_days = 10; }
    else if (bt == "shelter") { cost_t = 150.0; cost_steel = 20.0; base_days = 6; }
    else if (bt == "nuclear_silo") {
        if (!(sandbox.enabled && sandbox.bypass_nuke_reqs) && !has_tech(c, "nuc_icbm") && !has_tech(c, "nuc_warheads")) return false;
        cost_t = 850.0; cost_steel = 120.0; base_days = 18;
    }
    else if (bt == "oil_well" || bt == "steel_mine" || bt == "tungsten_mine" ||
             bt == "uranium_mine" || bt == "farm") {
        cost_t = 160.0; cost_steel = 18.0; base_days = 6;
    } else {
        return false;
    }

    double ind_disc = std::max(0.55, 1.0 - get_tech_bonus(c, "build_cost_discount"));
    double inf_mult = 1.0;
    if (const CountryEcoProfile *ep = get_eco_ptr(country_id)) {
        inf_mult = 1.0 + std::max(0.0, static_cast<double>(ep->inflation_bps - 250) / 10000.0);
    }
    const bool free_cash = (sandbox.enabled && sandbox.infinite_treasury);
    const bool free_res = (sandbox.enabled && sandbox.infinite_resources);
    int64_t total_t_c = free_cash ? 0LL : std::max<int64_t>(0, double_to_cents(cost_t * count * ind_disc * inf_mult));
    int64_t total_s_q = free_res ? 0LL : std::max<int64_t>(0, double_to_qty(cost_steel * count * ind_disc));
    int64_t total_w_q = free_res ? 0LL : std::max<int64_t>(0, double_to_qty(cost_tung * count * ind_disc));
    const CountryEcoProfile *ep_chk = get_eco_ptr(country_id);
    if (!ep_chk || ep_chk->treasury_cents < total_t_c ||
        ep_chk->stock[static_cast<size_t>(CommodityId::STEEL)] < total_s_q ||
        ep_chk->stock[static_cast<size_t>(CommodityId::TUNGSTEN)] < total_w_q) return false;

    if (total_t_c > 0) ledger_consume_money(country_id, total_t_c);
    if (total_s_q > 0) ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::STEEL), total_s_q);
    if (total_w_q > 0) ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::TUNGSTEN), total_w_q);

    if (sandbox.enabled && sandbox.instant_build) {
        apply_finished_building(c, r, bt, count);
        recompute_country_aggregates();
        if (!c.is_ai || is_human_controlled(c.id)) {
            push_event("build_complete",
                       "Построен объект (Песочница): " + building_type_to_ru(bt) + " (г. " + r.city_name + ")",
                       r.cx, r.cy, c.id);
        }
        return true;
    }

    double speed_mult = 1.0 + get_tech_bonus(c, "industry_output") * 0.5;
    int32_t total_days = std::clamp(static_cast<int32_t>(std::lround((static_cast<double>(base_days * count)) / speed_mult)), 2, 45);

    ConstructionOrder ord;
    ord.id = next_construction_id++;
    ord.country_id = country_id;
    ord.region_id = region_id;
    ord.building_type = bt;
    ord.started_by = by_nick.utf8().get_data();
    ord.count = count;
    ord.days_left = total_days;
    ord.total_days = total_days;
    construction_queue.push_back(std::move(ord));
    return true;
}

void PixelWarSim::step_construction_queue() {
    if (construction_queue.empty()) return;
    bool any_completed = false;
    for (auto it = construction_queue.begin(); it != construction_queue.end();) {
        auto cit = countries.find(it->country_id);
        auto rit = regions.find(it->region_id);
        if (cit == countries.end() || rit == regions.end() || !cit->second.alive || rit->second.owner_id != it->country_id) {
            it = construction_queue.erase(it);
            continue;
        }
        it->days_left--;
        if (it->days_left <= 0) {
            const double old_inc = cit->second.daily_income;
            const double old_gdp = cit->second.gdp_billions;
            apply_finished_building(cit->second, rit->second, it->building_type, it->count);
            any_completed = true;
            if (!cit->second.is_ai || is_human_controlled(cit->second.id)) {
                const double d_inc = cit->second.daily_income - old_inc;
                const double d_gdp = cit->second.gdp_billions - old_gdp;
                std::string eff;
                char buf[96];
                if (std::fabs(d_inc) >= 0.05) {
                    std::snprintf(buf, sizeof(buf), "доход %+.1f/д", d_inc);
                    eff += buf;
                }
                if (d_gdp >= 0.05) {
                    if (!eff.empty()) eff += ", ";
                    std::snprintf(buf, sizeof(buf), "ВВП +%.2f млрд", d_gdp);
                    eff += buf;
                }
                if (it->building_type == "farm") {
                    if (!eff.empty()) eff += ", ";
                    eff += "+" + std::to_string(12 * it->count) + " еды/д";
                } else if (it->building_type == "oil_well") {
                    if (!eff.empty()) eff += ", ";
                    eff += "+" + std::to_string(10 * it->count) + " нефти/д";
                } else if (it->building_type == "steel_mine") {
                    if (!eff.empty()) eff += ", ";
                    eff += "+" + std::to_string(8 * it->count) + " стали/д";
                } else if (it->building_type == "power_plant") {
                    if (!eff.empty()) eff += ", ";
                    std::snprintf(buf, sizeof(buf), "+%.1f энергии", 6.5 * it->count);
                    eff += buf;
                } else if (it->building_type == "mil_factory") {
                    if (!eff.empty()) eff += ", ";
                    eff += "+лимит снабж. и ВПК";
                }
                std::string ev_txt = "Построен объект: " + building_type_to_ru(it->building_type) +
                                     " (г. " + rit->second.city_name + ")" +
                                     (eff.empty() ? "" : (": " + eff));
                push_event("build_complete", ev_txt, rit->second.cx, rit->second.cy, cit->second.id);
            }
            it = construction_queue.erase(it);
        } else {
            ++it;
        }
    }
    if (any_completed) {
        recompute_country_aggregates();
    }
}

Array PixelWarSim::get_construction_queue(int32_t country_id) const {
    Array arr;
    for (const auto &ord : construction_queue) {
        if (ord.country_id != country_id) continue;
        Dictionary d;
        d["id"] = ord.id;
        d["region_id"] = ord.region_id;
        auto rit = regions.find(ord.region_id);
        d["region_name"] = (rit != regions.end()) ? String::utf8(rit->second.name.c_str()) : String("");
        d["city_name"] = (rit != regions.end()) ? String::utf8(rit->second.city_name.c_str()) : String("");
        d["building_type"] = String::utf8(ord.building_type.c_str());
        d["building_name"] = String::utf8(building_type_to_ru(ord.building_type).c_str());
        d["started_by"] = String::utf8(ord.started_by.c_str());
        d["count"] = ord.count;
        d["days_left"] = ord.days_left;
        d["total_days"] = ord.total_days;
        double prog = (ord.total_days > 0)
                          ? (static_cast<double>(ord.total_days - ord.days_left) / static_cast<double>(ord.total_days)) * 100.0
                          : 100.0;
        d["progress_pct"] = std::clamp(prog, 0.0, 100.0);
        arr.append(d);
    }
    return arr;
}

double PixelWarSim::compute_country_research_speed(const CountryData &c) const {
    double speed = 1.6 + get_tech_bonus(c, "research_speed");
    if (c.government == "technocracy") speed *= 1.32;
    if (c.government == "democracy") speed *= 1.12;
    if (c.alliance_id > 0 && alliances.count(c.alliance_id) && alliances.at(c.alliance_id).members.size() > 1) {
        speed *= 1.15;
    }
    if (const CountryEcoProfile *ep = get_eco_ptr(c.id)) {
        speed *= (0.85 + static_cast<double>(ep->infra_rd_budget_pct) * 0.012);
    }
    speed *= (c.is_ai ? get_difficulty_ai_mult() : get_difficulty_player_mult());
    if (sandbox.enabled && sandbox.research_speed_mult > 1.0f) {
        speed *= static_cast<double>(std::clamp(sandbox.research_speed_mult, 1.0f, 20.0f));
    }
    return std::max(0.25, speed);
}

bool PixelWarSim::cmd_start_research(int32_t country_id, const String &tech_id) {
    return cmd_start_research_by(country_id, tech_id, String(""));
}

bool PixelWarSim::cmd_start_research_by(int32_t country_id, const String &tech_id, const String &by_nick) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    std::string tid = tech_id.utf8().get_data();
    auto tit = tech_index.find(tid);
    if (tit == tech_index.end()) return false;
    CountryData &c = cit->second;
    if (has_tech(c, tid)) return false;
    const TechDef &td = tech_catalog[tit->second];
    for (const auto &pre : td.prereqs) {
        if (!has_tech(c, pre)) return false;
    }
    // Remove from queue if already queued
    c.research_queue.erase(std::remove(c.research_queue.begin(), c.research_queue.end(), tid), c.research_queue.end());
    if (c.active_research_id != tid) {
        c.active_research_id = tid;
        c.active_research_by = by_nick.utf8().get_data();
        c.research_progress = 0.0;
    }
    return true;
}

bool PixelWarSim::cmd_queue_research(int32_t country_id, const String &tech_id, const String &by_nick) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    std::string tid = tech_id.utf8().get_data();
    auto tit = tech_index.find(tid);
    if (tit == tech_index.end()) return false;
    CountryData &c = cit->second;
    if (has_tech(c, tid) || c.active_research_id == tid) return false;
    if (std::find(c.research_queue.begin(), c.research_queue.end(), tid) != c.research_queue.end()) return false;

    const TechDef &td = tech_catalog[tit->second];
    bool all_done = true;
    for (const auto &pre : td.prereqs) {
        bool in_done = has_tech(c, pre);
        if (!in_done) {
            all_done = false;
            bool in_active = (c.active_research_id == pre);
            bool in_q = (std::find(c.research_queue.begin(), c.research_queue.end(), pre) != c.research_queue.end());
            if (!in_active && !in_q) return false;
        }
    }
    if (c.active_research_id.empty() && all_done) {
        c.active_research_id = tid;
        c.active_research_by = by_nick.utf8().get_data();
        c.research_progress = 0.0;
        return true;
    }
    if (c.research_queue.size() >= 4) return false;
    c.research_queue.push_back(tid);
    return true;
}

bool PixelWarSim::cmd_dequeue_research(int32_t country_id, const String &tech_id) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    CountryData &c = cit->second;
    std::string tid = tech_id.utf8().get_data();
    if (tid.empty() || c.active_research_id == tid) {
        return cmd_cancel_research(country_id);
    }
    auto it = std::find(c.research_queue.begin(), c.research_queue.end(), tid);
    if (it == c.research_queue.end()) return false;
    c.research_queue.erase(it);
    // Prune any queued tech whose prerequisite was removed from active+queue
    bool pruned = true;
    while (pruned) {
        pruned = false;
        for (size_t i = 0; i < c.research_queue.size(); ++i) {
            auto tit = tech_index.find(c.research_queue[i]);
            if (tit == tech_index.end()) { c.research_queue.erase(c.research_queue.begin() + static_cast<ptrdiff_t>(i)); pruned = true; break; }
            bool ok = true;
            for (const auto &pre : tech_catalog[tit->second].prereqs) {
                if (has_tech(c, pre) || c.active_research_id == pre) continue;
                bool earlier = false;
                for (size_t j = 0; j < i; ++j) {
                    if (c.research_queue[j] == pre) { earlier = true; break; }
                }
                if (!earlier) { ok = false; break; }
            }
            if (!ok) {
                c.research_queue.erase(c.research_queue.begin() + static_cast<ptrdiff_t>(i));
                pruned = true;
                break;
            }
        }
    }
    return true;
}

bool PixelWarSim::cmd_cancel_research(int32_t country_id) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    CountryData &c = cit->second;
    c.active_research_id.clear();
    c.active_research_by.clear();
    c.research_progress = 0.0;
    // Promote first eligible queued research automatically if available
    for (auto it = c.research_queue.begin(); it != c.research_queue.end(); ++it) {
        auto tit = tech_index.find(*it);
        if (tit == tech_index.end() || has_tech(c, *it)) continue;
        bool ok = true;
        for (const auto &pre : tech_catalog[tit->second].prereqs) {
            if (!has_tech(c, pre)) { ok = false; break; }
        }
        if (ok) {
            c.active_research_id = *it;
            c.research_queue.erase(it);
            break;
        }
    }
    return true;
}

void PixelWarSim::init_unit_combat_stats(UnitData &u) const {
    const std::string &tid = u.type_id;
    float atk = std::max(4.0f, u.attack);
    if (tid == "infantry") {
        u.soft_attack = atk * 1.05f;
        u.hard_attack = atk * 0.40f;
        u.armor = 0.0f;
        u.piercing = 9.0f;
        u.fire_range = 6.8f;
        u.reload_time = 2.0f;
        u.weapon_type = 0;
    } else if (tid == "motorized") {
        u.soft_attack = atk * 1.05f;
        u.hard_attack = atk * 0.50f;
        u.armor = 5.0f;
        u.piercing = 13.0f;
        u.fire_range = 7.4f;
        u.reload_time = 2.0f;
        u.weapon_type = 0;
    } else if (tid == "ifv") {
        u.soft_attack = atk * 0.95f;
        u.hard_attack = atk * 0.85f;
        u.armor = 18.0f;
        u.piercing = 22.0f;
        u.fire_range = 9.2f;
        u.reload_time = 3.0f;
        u.weapon_type = 1;
    } else if (tid == "light_tank") {
        u.soft_attack = atk * 0.85f;
        u.hard_attack = atk * 1.10f;
        u.armor = 24.0f;
        u.piercing = 28.0f;
        u.fire_range = 10.6f;
        u.reload_time = 3.5f;
        u.weapon_type = 2;
    } else if (tid == "medium_tank") {
        u.soft_attack = atk * 0.90f;
        u.hard_attack = atk * 1.25f;
        u.armor = 34.0f;
        u.piercing = 36.0f;
        u.fire_range = 11.6f;
        u.reload_time = 4.0f;
        u.weapon_type = 2;
    } else if (tid == "mbt") {
        u.soft_attack = atk * 0.95f;
        u.hard_attack = atk * 1.38f;
        u.armor = 46.0f;
        u.piercing = 48.0f;
        u.fire_range = 12.8f;
        u.reload_time = 4.5f;
        u.weapon_type = 2;
    } else if (tid == "artillery") {
        u.soft_attack = atk * 1.25f;
        u.hard_attack = atk * 0.78f;
        u.armor = 6.0f;
        u.piercing = 22.0f;
        u.fire_range = 20.5f;
        u.reload_time = 6.0f;
        u.weapon_type = 3;
    } else if (tid == "mlrs") {
        u.soft_attack = atk * 1.38f;
        u.hard_attack = atk * 0.88f;
        u.armor = 4.0f;
        u.piercing = 24.0f;
        u.fire_range = 24.5f;
        u.reload_time = 7.0f;
        u.weapon_type = 4;
    } else if (u.domain == 1) {
        if (tid == "fighter") {
            u.soft_attack = atk * 1.05f;
            u.hard_attack = atk * 1.15f;
            u.armor = 14.0f;
            u.piercing = 40.0f;
            u.fire_range = 24.0f;
            u.reload_time = 2.5f;
            u.weapon_type = 5;
        } else if (tid == "bomber") {
            u.soft_attack = atk * 1.35f;
            u.hard_attack = atk * 1.25f;
            u.armor = 16.0f;
            u.piercing = 44.0f;
            u.fire_range = 26.0f;
            u.reload_time = 4.0f;
            u.weapon_type = 7;
        } else if (tid == "uav") {
            u.soft_attack = atk * 1.10f;
            u.hard_attack = atk * 1.15f;
            u.armor = 6.0f;
            u.piercing = 34.0f;
            u.fire_range = 21.0f;
            u.reload_time = 3.0f;
            u.weapon_type = 7;
        } else if (tid == "attack_heli") {
            u.soft_attack = atk * 1.18f;
            u.hard_attack = atk * 1.28f;
            u.armor = 15.0f;
            u.piercing = 38.0f;
            u.fire_range = 17.5f;
            u.reload_time = 2.6f;
            u.weapon_type = 7;
        } else {
            u.soft_attack = atk * 0.90f;
            u.hard_attack = atk * 0.70f;
            u.armor = 10.0f;
            u.piercing = 22.0f;
            u.fire_range = 15.0f;
            u.reload_time = 3.5f;
            u.weapon_type = 7;
        }
    } else if (u.domain == 2) {
        if (tid == "transport_ship") {
            u.soft_attack = atk * 0.65f;
            u.hard_attack = atk * 0.45f;
            u.armor = 18.0f;
            u.piercing = 14.0f;
            u.fire_range = 10.5f;
            u.reload_time = 5.0f;
            u.weapon_type = 6;
        } else if (tid == "trade_ship") {
            u.soft_attack = 1.5f;
            u.hard_attack = 0.5f;
            u.armor = 8.0f;
            u.piercing = 4.0f;
            u.fire_range = 0.0f;
            u.reload_time = 10.0f;
            u.weapon_type = 6;
        } else if (tid == "submarine") {
            u.soft_attack = atk * 0.85f;
            u.hard_attack = atk * 1.45f;
            u.armor = 24.0f;
            u.piercing = 52.0f;
            u.fire_range = 15.5f;
            u.reload_time = 4.5f;
            u.weapon_type = 6;
        } else if (tid == "destroyer") {
            u.soft_attack = atk * 1.05f;
            u.hard_attack = atk * 1.15f;
            u.armor = 28.0f;
            u.piercing = 40.0f;
            u.fire_range = 17.5f;
            u.reload_time = 3.4f;
            u.weapon_type = 6;
        } else if (tid == "cruiser") {
            u.soft_attack = atk * 1.25f;
            u.hard_attack = atk * 1.32f;
            u.armor = 40.0f;
            u.piercing = 48.0f;
            u.fire_range = 22.0f;
            u.reload_time = 4.0f;
            u.weapon_type = 6;
        } else if (tid == "carrier") {
            u.soft_attack = atk * 1.35f;
            u.hard_attack = atk * 1.30f;
            u.armor = 46.0f;
            u.piercing = 50.0f;
            u.fire_range = 26.0f;
            u.reload_time = 4.2f;
            u.weapon_type = 5;
        } else {
            u.soft_attack = atk * 0.95f;
            u.hard_attack = atk * 1.15f;
            u.armor = 32.0f;
            u.piercing = 38.0f;
            u.fire_range = 16.5f;
            u.reload_time = 4.5f;
            u.weapon_type = 6;
        }
    } else {
        u.soft_attack = atk;
        u.hard_attack = atk * 0.65f;
        u.armor = 8.0f;
        u.piercing = 16.0f;
        u.fire_range = 8.0f;
        u.reload_time = 3.0f;
        u.weapon_type = 0;
    }

    // Cache hot POD metadata directly on UnitData (zero string hashing/comparisons in tick loops!)
    u.cached_type_code = unit_type_to_code(tid);
    u.cached_nav_class = get_unit_nav_class(tid);
    u.cached_is_artillery = (tid == "artillery" || tid == "mlrs");
    u.cached_is_armor = (tid == "ifv" || tid == "light_tank" || tid == "medium_tank" || tid == "mbt");
    u.cached_is_rot_air = (tid == "fighter" || tid == "bomber" || tid == "uav");
    u.cached_is_transport = (tid == "transport_ship");
    u.cached_is_trade = (tid == "trade_ship");
    if (u.flank_side == 0) {
        u.flank_side = ((u.id & 1ULL) != 0ULL) ? 1 : -1;
    }
    if (tid == "mbt") u.cached_hardness = 0.94f;
    else if (tid == "medium_tank") u.cached_hardness = 0.84f;
    else if (tid == "light_tank") u.cached_hardness = 0.68f;
    else if (tid == "ifv") u.cached_hardness = 0.58f;
    else if (tid == "artillery" || tid == "mlrs" || tid == "motorized") u.cached_hardness = 0.25f;
    else u.cached_hardness = 0.05f;

    auto uit = unit_index.find(tid);
    if (uit != unit_index.end()) {
        const UnitTypeDef &def = unit_catalog[uit->second];
        u.cached_manpower_cost = def.cost_manpower;
        u.cached_daily_upkeep = def.daily_upkeep;
        u.cached_daily_oil = def.daily_oil;
    } else {
        u.cached_manpower_cost = 10000;
        u.cached_daily_upkeep = 3.0;
        u.cached_daily_oil = 0.2;
    }
}

Vector2 PixelWarSim::find_free_spawn_cell_in_region(int32_t country_id, int32_t domain, int32_t region_id,
                                                    float gate_x, float gate_y, float min_sep_cells,
                                                    bool *out_used_fallback, int32_t *out_fallback_rid) const {
    if (out_used_fallback) *out_used_fallback = false;
    if (out_fallback_rid) *out_fallback_rid = region_id;

    const float sc = grid_scale_factor();
    const float sep_r = std::max(1.4f, min_sep_cells * sc);
    const float sep_r2 = sep_r * sep_r;
    float gx = std::clamp(gate_x, 2.0f, static_cast<float>(grid_w - 3));
    float gy = std::clamp(gate_y, 2.0f, static_cast<float>(grid_h - 3));

    if (domain == 1) {
        return Vector2(gx, gy);
    }
    if (domain == 2) {
        Vector2 wp = find_country_naval_water_spawn(country_id, gx, gy);
        if (wp.x < 0.0f || wp.y < 0.0f) {
            return Vector2(-1.0f, -1.0f);
        }
        return find_free_spawn_cell_spiral(country_id, 2, wp.x, wp.y, min_sep_cells);
    }

    auto count_crowding = [&](float px, float py) -> int {
        int c = 0;
        for (const UnitData &u : units.dense()) {
            if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.domain != 0) continue;
            float dx = u.x - px;
            float dy = u.y - py;
            if (dx * dx + dy * dy <= sep_r2) c++;
        }
        return c;
    };

    auto is_own_land_in_region = [&](int ix, int iy, bool strict_reg) -> bool {
        if (ix < 1 || ix >= grid_w - 1 || iy < 1 || iy >= grid_h - 1) return false;
        const size_t idx = static_cast<size_t>(iy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ix);
        if (cell_terrain[idx] == 0) return false;
        if (static_cast<int32_t>(cell_owner[idx]) != country_id) return false;
        if (strict_reg && region_id > 0 && static_cast<int32_t>(cell_region[idx]) != region_id) return false;
        return true;
    };

    // 1. Coastal city anchor rescue (e.g. Vladivostok centroid lies in bay water -> snap to nearest land pixel INSIDE region_id!)
    float anchor_x = gx;
    float anchor_y = gy;
    bool have_strict_anchor = is_own_land_in_region(static_cast<int>(std::round(gx)), static_cast<int>(std::round(gy)), true);
    if (!have_strict_anchor && region_id > 0) {
        int32_t cx0 = static_cast<int32_t>(std::round(gx));
        int32_t cy0 = static_cast<int32_t>(std::round(gy));
        int32_t max_r = 28;
        if (const RegionData *rp = get_region_ptr(region_id)) {
            int32_t bbox_r = std::max(std::abs(rp->max_x - rp->min_x), std::abs(rp->max_y - rp->min_y));
            max_r = std::clamp(bbox_r, 24, 96);
        }
        float best_d2 = 1e30f;
        for (int32_t r = 1; r <= max_r && !have_strict_anchor; ++r) {
            for (int32_t dx = -r; dx <= r; ++dx) {
                const int32_t pts[2][2] = {{cx0 + dx, cy0 - r}, {cx0 + dx, cy0 + r}};
                for (int k = 0; k < 2; ++k) {
                    if (is_own_land_in_region(pts[k][0], pts[k][1], true)) {
                        float d2 = static_cast<float>((pts[k][0] - cx0) * (pts[k][0] - cx0) + (pts[k][1] - cy0) * (pts[k][1] - cy0));
                        if (d2 < best_d2) { best_d2 = d2; anchor_x = static_cast<float>(pts[k][0]); anchor_y = static_cast<float>(pts[k][1]); have_strict_anchor = true; }
                    }
                }
            }
            for (int32_t dy = -r + 1; dy <= r - 1; ++dy) {
                const int32_t pts[2][2] = {{cx0 - r, cy0 + dy}, {cx0 + r, cy0 + dy}};
                for (int k = 0; k < 2; ++k) {
                    if (is_own_land_in_region(pts[k][0], pts[k][1], true)) {
                        float d2 = static_cast<float>((pts[k][0] - cx0) * (pts[k][0] - cx0) + (pts[k][1] - cy0) * (pts[k][1] - cy0));
                        if (d2 < best_d2) { best_d2 = d2; anchor_x = static_cast<float>(pts[k][0]); anchor_y = static_cast<float>(pts[k][1]); have_strict_anchor = true; }
                    }
                }
            }
        }
    }

    // 2. Pass 1: Strict spiral strictly inside selected region_id on own land (NEVER spills into neighbors or ocean!)
    auto run_spiral = [&](float ax, float ay, bool strict_reg, float max_rad_px, Vector2 &out_best, int &out_crowd) -> bool {
        out_crowd = 999999;
        bool found_any = false;
        for (int ring = 0; ring <= 14; ++ring) {
            float rad = (ring == 0) ? 0.0f : std::min(max_rad_px, 1.5f + static_cast<float>(ring - 1) * (sep_r * 0.65f));
            if (ring > 0 && rad > max_rad_px + 0.01f) break;
            int slots = (ring == 0) ? 1 : std::clamp(8 + ring * 6, 8, 48);
            float angle_off = static_cast<float>(ring) * 0.618034f * 6.2831853f;
            for (int s = 0; s < slots; ++s) {
                float ang = angle_off + (static_cast<float>(s) / static_cast<float>(slots)) * 6.2831853f;
                int ix = std::clamp(static_cast<int>(std::round(ax + std::cos(ang) * rad)), 1, grid_w - 2);
                int iy = std::clamp(static_cast<int>(std::round(ay + std::sin(ang) * rad)), 1, grid_h - 2);
                if (!is_own_land_in_region(ix, iy, strict_reg)) continue;
                float fx = static_cast<float>(ix);
                float fy = static_cast<float>(iy);
                int cr = count_crowding(fx, fy);
                if (cr == 0) {
                    out_best = Vector2(fx, fy);
                    out_crowd = 0;
                    return true;
                }
                if (!found_any || cr < out_crowd) {
                    out_crowd = cr;
                    out_best = Vector2(fx, fy);
                    found_any = true;
                }
            }
        }
        return found_any;
    };

    Vector2 best_pt(anchor_x, anchor_y);
    int best_crowd = 999999;
    if (have_strict_anchor) {
        if (run_spiral(anchor_x, anchor_y, true, std::min(32.0f, 16.0f * sc), best_pt, best_crowd)) {
            return best_pt;
        }
        // Controlled stacking right at the city's own land anchor (NEVER leaves the chosen region!)
        return Vector2(anchor_x, anchor_y);
    }

    // 3. Pass 2 (narrow enclave / 0 strict pixels): search small radius (<= 38 px) for own land in adjacent friendly region
    if (run_spiral(gx, gy, false, 38.0f, best_pt, best_crowd)) {
        int ix = std::clamp(static_cast<int>(std::round(best_pt.x)), 1, grid_w - 2);
        int iy = std::clamp(static_cast<int>(std::round(best_pt.y)), 1, grid_h - 2);
        int32_t fb_rid = static_cast<int32_t>(cell_region[static_cast<size_t>(iy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ix)]);
        if (out_used_fallback && fb_rid != region_id) *out_used_fallback = true;
        if (out_fallback_rid && fb_rid > 0) *out_fallback_rid = fb_rid;
        return best_pt;
    }

    // 4. Final guaranteed own-land rescue (NEVER return water or fail for micro-islands!)
    Vector2 rescue = find_strict_country_land_cell(country_id, gx, gy, false, false);
    if (is_strict_land_cell(static_cast<int32_t>(std::round(rescue.x)), static_cast<int32_t>(std::round(rescue.y))) &&
        static_cast<int32_t>(cell_owner[static_cast<size_t>(std::round(rescue.y)) * static_cast<size_t>(grid_w) +
                                        static_cast<size_t>(std::round(rescue.x))]) == country_id) {
        if (out_used_fallback) *out_used_fallback = true;
        return rescue;
    }
    return Vector2(-1.0f, -1.0f);
}

Vector2 PixelWarSim::find_country_naval_water_spawn(int32_t country_id, float prefer_x, float prefer_y) const {
    float px = std::clamp(prefer_x, 2.0f, static_cast<float>(grid_w - 3));
    float py = std::clamp(prefer_y, 2.0f, static_cast<float>(grid_h - 3));

    // 1. If preferred point is already water, keep it directly
    if (is_water_cell(static_cast<int>(std::round(px)), static_cast<int>(std::round(py)))) {
        return Vector2(px, py);
    }

    // 2. If preferred point is right next to a coastline/port (within 48 px), use that local water (< 0.1 ms!)
    Vector2 near_w = find_nearest_water_cell(px, py, 48.0f);
    if (near_w.x >= 0.0f && near_w.y >= 0.0f) {
        return near_w;
    }

    // 3. Search owned coastal regions of country_id (preferring regions with dockyards, within 48 px of region center!)
    Vector2 best_dock_w(-1.0f, -1.0f);
    float best_dock_d2 = 1e30f;
    Vector2 best_any_w(-1.0f, -1.0f);
    float best_any_d2 = 1e30f;

    for (const RegionData *rp : regions_dense) {
        if (!rp || rp->owner_id != country_id) continue;
        Vector2 rw = find_nearest_water_cell(rp->cx, rp->cy, 48.0f);
        if (rw.x < 0.0f || rw.y < 0.0f) continue;
        float dx = rw.x - px;
        float dy = rw.y - py;
        float d2 = dx * dx + dy * dy;
        if (rp->dockyards > 0 && d2 < best_dock_d2) {
            best_dock_d2 = d2;
            best_dock_w = rw;
        }
        if (d2 < best_any_d2) {
            best_any_d2 = d2;
            best_any_w = rw;
        }
    }
    if (best_dock_w.x >= 0.0f) return best_dock_w;
    if (best_any_w.x >= 0.0f) return best_any_w;

    // 4. Fast coastline sweep over actual owned land cells touching water (< 0.5 ms on 3840x1920!)
    const int step = std::max(4, grid_w / 480);
    float best_coast_d2 = 1e30f;
    Vector2 best_coast_w(-1.0f, -1.0f);
    static constexpr int kDx[4] = {-1, 1, 0, 0};
    static constexpr int kDy[4] = {0, 0, -1, 1};
    for (int y = 2; y < grid_h - 2; y += step) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int x = 2; x < grid_w - 2; x += step) {
            const size_t idx = row + static_cast<size_t>(x);
            if (cell_owner[idx] != static_cast<uint16_t>(country_id) || cell_terrain[idx] == 0) continue;
            for (int d = 0; d < 4; ++d) {
                int nx = x + kDx[d] * step;
                int ny = y + kDy[d] * step;
                if (nx < 1 || nx >= grid_w - 1 || ny < 1 || ny >= grid_h - 1) continue;
                size_t nidx = static_cast<size_t>(ny) * static_cast<size_t>(grid_w) + static_cast<size_t>(nx);
                if (cell_terrain[nidx] == 0) {
                    float dx = static_cast<float>(nx) - px;
                    float dy = static_cast<float>(ny) - py;
                    float d2 = dx * dx + dy * dy;
                    if (d2 < best_coast_d2) {
                        best_coast_d2 = d2;
                        best_coast_w = Vector2(static_cast<float>(nx), static_cast<float>(ny));
                    }
                    break;
                }
            }
        }
    }
    return best_coast_w;
}

Vector2 PixelWarSim::find_free_spawn_cell_spiral(int32_t country_id, int32_t domain, float gate_x, float gate_y, float min_sep_cells) const {
    const float sc = grid_scale_factor();
    const float sep_r = std::max(1.5f, min_sep_cells * sc);
    const float sep_r2 = sep_r * sep_r;
    float gx = std::clamp(gate_x, 2.0f, static_cast<float>(grid_w - 3));
    float gy = std::clamp(gate_y, 2.0f, static_cast<float>(grid_h - 3));
    if (domain == 2 && !is_water_cell(static_cast<int>(gx), static_cast<int>(gy))) {
        Vector2 wp = find_country_naval_water_spawn(country_id, gx, gy);
        if (wp.x >= 0.0f && wp.y >= 0.0f) {
            gx = wp.x;
            gy = wp.y;
        } else {
            Vector2 fb = find_nearest_water_cell(gx, gy, static_cast<float>(std::max(grid_w, grid_h)) * 0.25f);
            if (fb.x >= 0.0f && fb.y >= 0.0f) {
                gx = fb.x;
                gy = fb.y;
            }
        }
    }

    auto is_cell_valid_for_domain = [&](int ix, int iy) -> bool {
        if (ix < 1 || ix >= grid_w - 1 || iy < 1 || iy >= grid_h - 1) return false;
        size_t idx = static_cast<size_t>(iy) * grid_w + ix;
        if (domain == 1) return true;
        if (domain == 2) return cell_terrain[idx] == 0;
        int32_t own = static_cast<int32_t>(cell_owner[idx]);
        return cell_terrain[idx] > 0 && (own == country_id || are_allies(country_id, own));
    };

    auto count_crowding = [&](float px, float py) -> int {
        int c = 0;
        for (const UnitData &u : units.dense()) {
            if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.domain != domain) continue;
            float dx = u.x - px;
            float dy = u.y - py;
            if (dx * dx + dy * dy <= sep_r2) c++;
        }
        return c;
    };

    float best_x = gx;
    float best_y = gy;
    int best_crowd = 999999;
    bool found_valid = false;
    const float max_rad = 22.0f * sc;
    const int ring_steps = 12;
    for (int ring = 0; ring <= ring_steps; ++ring) {
        float rad = (ring == 0) ? 0.0f : (sep_r * (0.95f + static_cast<float>(ring - 1) * 0.85f));
        if (rad > max_rad) break;
        int slots = (ring == 0) ? 1 : std::clamp(6 + ring * 4, 8, 36);
        float angle_off = static_cast<float>(ring) * 0.618034f * 6.2831853f;
        for (int s = 0; s < slots; ++s) {
            float ang = angle_off + (static_cast<float>(s) / static_cast<float>(slots)) * 6.2831853f;
            float cx = std::clamp(gx + std::cos(ang) * rad, 1.0f, static_cast<float>(grid_w - 2));
            float cy = std::clamp(gy + std::sin(ang) * rad, 1.0f, static_cast<float>(grid_h - 2));
            int ix = static_cast<int>(std::round(cx));
            int iy = static_cast<int>(std::round(cy));
            if (!is_cell_valid_for_domain(ix, iy)) continue;
            float fx = static_cast<float>(ix);
            float fy = static_cast<float>(iy);
            int cr = count_crowding(fx, fy);
            if (cr == 0) {
                return Vector2(fx, fy);
            }
            if (!found_valid || cr < best_crowd) {
                found_valid = true;
                best_crowd = cr;
                best_x = fx;
                best_y = fy;
            }
        }
    }
    if (domain == 0 && (!found_valid || !is_strict_land_cell(static_cast<int32_t>(std::round(best_x)), static_cast<int32_t>(std::round(best_y))))) {
        return find_strict_country_land_cell(country_id, gx, gy, true, true);
    }
    return Vector2(best_x, best_y);
}

uint64_t PixelWarSim::enqueue_spawn_release(int32_t country_id, int32_t spawn_source_id, const std::string &unit_type,
                                            const std::string &variant_name, bool into_garrison, bool surrogate) {
    SpawnReleaseOrder ord;
    ord.id = next_spawn_release_id++;
    ord.country_id = country_id;
    ord.spawn_source_id = spawn_source_id;
    ord.unit_type = unit_type;
    ord.variant_name = variant_name;
    ord.into_garrison = into_garrison;
    ord.surrogate_built = surrogate;
    uint64_t oid = ord.id;
    spawn_release_queue.push_back(std::move(ord));
    return oid;
}

void PixelWarSim::step_spawn_release_queue() {
    for (auto it = spawn_source_cooldown.begin(); it != spawn_source_cooldown.end();) {
        if (it->second <= 1) it = spawn_source_cooldown.erase(it);
        else { it->second--; ++it; }
    }
    if (spawn_release_queue.empty()) return;

    // Release at most 1 waiting unit per city/base source per cooldown interval (3 ticks = ~0.25s at 1x)
    // Ensures ordered x45 tanks roll out cleanly one-by-one onto spiral free tiles around the gate
    // and NEVER attach to or pop out of an already-moving tank on the road!
    std::unordered_set<int32_t> released_this_tick;
    for (auto it = spawn_release_queue.begin(); it != spawn_release_queue.end();) {
        int32_t src = it->spawn_source_id;
        if (released_this_tick.count(src) > 0 || spawn_source_cooldown.count(src) > 0) {
            ++it;
            continue;
        }

        auto cit = countries.find(it->country_id);
        auto uit = unit_index.find(it->unit_type);
        if (cit == countries.end() || !cit->second.alive || uit == unit_index.end()) {
            it = spawn_release_queue.erase(it);
            continue;
        }
        const UnitTypeDef &def = unit_catalog[uit->second];

        bool spawned_ok = false;
        if (src < 0 && def.domain != 2) {
            int32_t bid = -src;
            auto bit = military_bases.find(bid);
            if (bit != military_bases.end() && bit->second.owner_id == it->country_id) {
                int32_t into_b = (it->into_garrison && bit->second.build_days_left <= 0 &&
                                  count_base_garrison(bid) < bit->second.max_capacity()) ? bid : 0;
                Vector2 free_pt = (into_b > 0)
                    ? Vector2(bit->second.x, bit->second.y)
                    : find_free_spawn_cell_spiral(it->country_id, def.domain, bit->second.x, bit->second.y, 2.3f);
                uint64_t uid = spawn_unit_at_point(it->country_id, def, free_pt.x, free_pt.y, it->variant_name, into_b, it->surrogate_built);
                if (uid > 0) spawned_ok = true;
            }
        }
        if (!spawned_ok) {
            const RegionData *spawn_r = nullptr;
            bool redirected = false;
            std::string orig_city;
            if (src > 0) {
                auto rit = regions.find(src);
                if (rit != regions.end()) {
                    orig_city = rit->second.city_name;
                    if (rit->second.owner_id == it->country_id && (def.domain != 2 || rit->second.is_coastal)) {
                        spawn_r = &rit->second;
                    } else {
                        // Original city fell while waiting in release buffer -> pick NEAREST owned city (NOT random/capital!)
                        float ref_x = rit->second.cx, ref_y = rit->second.cy;
                        float best_d2 = 1e30f;
                        for (const RegionData *rp : regions_dense) {
                            if (rp->owner_id != it->country_id) continue;
                            if (def.domain == 2 && !rp->is_coastal) continue;
                            float d2 = (rp->cx - ref_x) * (rp->cx - ref_x) + (rp->cy - ref_y) * (rp->cy - ref_y);
                            if (d2 < best_d2) { best_d2 = d2; spawn_r = rp; }
                        }
                        redirected = (spawn_r != nullptr);
                    }
                }
            }
            if (spawn_r) {
                bool fb_used = false;
                int32_t fb_rid = spawn_r->id;
                Vector2 free_pt = find_free_spawn_cell_in_region(it->country_id, def.domain, spawn_r->id, spawn_r->cx, spawn_r->cy, 2.0f, &fb_used, &fb_rid);
                if (free_pt.x >= 0.0f) {
                    uint64_t uid = spawn_unit_at_point(it->country_id, def, free_pt.x, free_pt.y, it->variant_name, 0, it->surrogate_built);
                    if (uid > 0) {
                        spawned_ok = true;
                        if ((redirected || fb_used) && is_human_controlled(it->country_id)) {
                            const RegionData *act_r = get_region_ptr(fb_rid);
                            std::string act_name = act_r ? act_r->city_name : spawn_r->city_name;
                            push_event("military",
                                       (redirected ? ("г. " + orig_city + " занят — ") : "") +
                                       std::string("развёрнуто рядом: г. ") + act_name,
                                       free_pt.x, free_pt.y, it->country_id);
                        }
                    }
                }
            }
            if (!spawned_ok) {
                // Refund full unit cost if city/base was lost or completely blocked (zero silent loss!)
                ledger_add_money(it->country_id, std::max<int64_t>(0, double_to_cents(def.cost_treasury)));
                if (def.cost_steel > 0.0) ledger_add_commodity(it->country_id, static_cast<uint16_t>(CommodityId::STEEL), double_to_qty(def.cost_steel));
                if (def.cost_oil > 0.0) ledger_add_commodity(it->country_id, static_cast<uint16_t>(CommodityId::FUEL), double_to_qty(def.cost_oil));
                cit->second.manpower += def.cost_manpower;
                if (is_human_controlled(it->country_id)) {
                    push_event("military", "Развёртывание «" + def.name + "» отменено (нет свободного города/порта) — ресурсы возвращены.",
                               cit->second.cap_x, cit->second.cap_y, it->country_id);
                }
            }
        }

        released_this_tick.insert(src);
        spawn_source_cooldown[src] = 3; // Clean staggered physical rollout interval
        it = spawn_release_queue.erase(it);
    }
}

uint64_t PixelWarSim::spawn_unit_now(int32_t country_id, const UnitTypeDef &def, const RegionData &spawn_r,
                                     const std::string &variant_name, bool surrogate) {
    Vector2 free_pt = find_free_spawn_cell_in_region(country_id, def.domain, spawn_r.id, spawn_r.cx, spawn_r.cy, 2.0f);
    if (free_pt.x < 0.0f) return 0;
    return spawn_unit_at_point(country_id, def, free_pt.x, free_pt.y, variant_name, 0, surrogate);
}

uint64_t PixelWarSim::spawn_unit_at_point(int32_t country_id, const UnitTypeDef &def, float sx, float sy,
                                          const std::string &variant_name, int32_t into_base_id, bool surrogate) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return 0;
    const CountryData &c = cit->second;

    UnitData u;
    u.id = next_unit_id++;
    u.country_id = country_id;
    u.type_id = def.id;
    u.domain = def.domain;
    u.x = std::clamp(sx, 1.0f, static_cast<float>(grid_w - 2));
    u.y = std::clamp(sy, 1.0f, static_cast<float>(grid_h - 2));
    u.target_x = u.x;
    u.target_y = u.y;

    double atk_bonus = 1.0 + get_tech_bonus(c, "unit_attack") + get_tech_bonus(c, "infantry_atk");
    double def_bonus = 1.0 + get_tech_bonus(c, "unit_defense") + get_tech_bonus(c, "infantry_def");
    double spd_bonus = 1.0 + get_tech_bonus(c, "unit_speed");
    if (def.category == "armor") {
        atk_bonus += get_tech_bonus(c, "armor_attack") + get_tech_bonus(c, "armor_atk");
        def_bonus += get_tech_bonus(c, "armor_def");
    }
    if (def.domain == 1) atk_bonus += get_tech_bonus(c, "air_attack") + get_tech_bonus(c, "air_atk");
    if (def.domain == 2) atk_bonus += get_tech_bonus(c, "naval_attack");
    if (c.csto_exercise_bonus_days > 0) {
        atk_bonus *= 1.08;
        def_bonus *= 1.08;
    }

    std::string resolved_model;
    if (!variant_name.empty()) {
        for (const auto &v : c.custom_variants) {
            if (v.name == variant_name && v.base_type == def.id) {
                atk_bonus *= v.atk_mult;
                def_bonus *= v.def_mult;
                spd_bonus *= v.spd_mult;
                resolved_model = v.name;
                break;
            }
        }
    }
    if (resolved_model.empty()) {
        auto mit = def.national_models.find(c.iso_code);
        resolved_model = (mit != def.national_models.end()) ? mit->second : def.name;
    }

    u.model_name = surrogate ? (resolved_model + " (суррогат)") : resolved_model;
    u.surrogate_built = surrogate;
    float sur_m = surrogate ? 0.88f : 1.0f;
    u.max_hp = static_cast<float>(def.max_hp);
    u.hp = u.max_hp;
    u.attack = static_cast<float>(def.attack * atk_bonus) * sur_m;
    u.defense = static_cast<float>(def.defense * def_bonus) * (surrogate ? 0.92f : 1.0f);
    u.breakthrough = static_cast<float>(def.breakthrough * atk_bonus) * sur_m;
    u.speed = static_cast<float>(def.speed * spd_bonus) * sur_m;
    init_unit_combat_stats(u);

    if (into_base_id > 0 && def.domain != 2 && military_bases.count(into_base_id)) {
        const auto &mb = military_bases.at(into_base_id);
        if (mb.build_days_left <= 0 && count_base_garrison(into_base_id) < mb.max_capacity()) {
            u.garrison_base_id = into_base_id;
        }
    }

    uint64_t uid = u.id;
    units.insert_or_assign(std::move(u));
    return uid;
}

void PixelWarSim::step_unit_production_queue() {
    if (unit_production_queue.empty()) return;
    for (auto it = unit_production_queue.begin(); it != unit_production_queue.end();) {
        auto cit = countries.find(it->country_id);
        auto uit = unit_index.find(it->unit_type);
        if (cit == countries.end() || !cit->second.alive || uit == unit_index.end()) {
            it = unit_production_queue.erase(it);
            continue;
        }
        it->days_left--;
        if (it->days_left <= 0) {
            const UnitTypeDef &def = unit_catalog[uit->second];
            // Place finished assembly unit into the source's physical exit buffer (or base garrison if room!)
            if (it->region_id < 0 && def.domain != 2) {
                int32_t bid = -it->region_id;
                auto bit = military_bases.find(bid);
                if (bit != military_bases.end() && bit->second.owner_id == it->country_id) {
                    bool dock_gar = (bit->second.build_days_left <= 0 && count_base_garrison(bid) < bit->second.max_capacity());
                    enqueue_spawn_release(it->country_id, it->region_id, def.id, it->variant_name, dock_gar, it->surrogate_built);
                    if (!cit->second.is_ai || cit->second.id == human_country_id) {
                        std::string mname = it->variant_name.empty() ? def.name : it->variant_name;
                        push_event("military",
                                   "Сформировано соединение: " + mname + " (" + bit->second.name + ")",
                                   bit->second.x, bit->second.y, cit->second.id);
                    }
                    it = unit_production_queue.erase(it);
                    continue;
                }
            }
            const RegionData *spawn_r = nullptr;
            bool redirected = false;
            std::string orig_city;
            auto rit = regions.find(it->region_id);
            if (rit != regions.end()) {
                orig_city = rit->second.city_name;
                if (rit->second.owner_id == it->country_id && (def.domain != 2 || rit->second.is_coastal)) {
                    spawn_r = &rit->second;
                } else {
                    float ref_x = rit->second.cx, ref_y = rit->second.cy;
                    float best_d2 = 1e30f;
                    for (const RegionData *rp : regions_dense) {
                        if (rp->owner_id != it->country_id) continue;
                        if (def.domain == 2 && !rp->is_coastal) continue;
                        float d2 = (rp->cx - ref_x) * (rp->cx - ref_x) + (rp->cy - ref_y) * (rp->cy - ref_y);
                        if (d2 < best_d2) { best_d2 = d2; spawn_r = rp; }
                    }
                    redirected = (spawn_r != nullptr);
                }
            }
            if (spawn_r) {
                enqueue_spawn_release(it->country_id, spawn_r->id, def.id, it->variant_name, false, it->surrogate_built);
                if (is_human_controlled(cit->second.id)) {
                    std::string mname = it->variant_name.empty() ? def.name : it->variant_name;
                    std::string msg = redirected
                        ? ("г. " + orig_city + " занят: " + mname + " перенаправлен в г. " + spawn_r->city_name)
                        : ("Сформировано соединение: " + mname + " (г. " + spawn_r->city_name + ")");
                    push_event("military", msg, spawn_r->cx, spawn_r->cy, cit->second.id);
                }
            } else {
                // Refund resources cleanly if no valid owned region/port remains when assembly finishes
                ledger_add_money(it->country_id, std::max<int64_t>(0, double_to_cents(def.cost_treasury)));
                if (def.cost_steel > 0.0) ledger_add_commodity(it->country_id, static_cast<uint16_t>(CommodityId::STEEL), double_to_qty(def.cost_steel));
                if (def.cost_oil > 0.0) ledger_add_commodity(it->country_id, static_cast<uint16_t>(CommodityId::FUEL), double_to_qty(def.cost_oil));
                cit->second.manpower += def.cost_manpower;
                if (is_human_controlled(cit->second.id)) {
                    push_event("military", "Сборка «" + def.name + "» отменена (нет доступного города/порта) — средства возвращены.",
                               cit->second.cap_x, cit->second.cap_y, cit->second.id);
                }
            }
            it = unit_production_queue.erase(it);
        } else {
            ++it;
        }
    }
}

Array PixelWarSim::get_unit_production_queue(int32_t country_id) const {
    Array arr;
    for (const auto &ord : unit_production_queue) {
        if (ord.country_id != country_id) continue;
        Dictionary d;
        d["id"] = ord.id;
        d["region_id"] = ord.region_id;
        d["unit_type"] = String::utf8(ord.unit_type.c_str());
        std::string uname = ord.unit_type;
        auto uit = unit_index.find(ord.unit_type);
        if (uit != unit_index.end()) uname = unit_catalog[uit->second].name;
        d["unit_name"] = String::utf8((ord.variant_name.empty() ? uname : ord.variant_name).c_str());
        if (ord.region_id < 0 && military_bases.count(-ord.region_id)) {
            d["city_name"] = String::utf8(military_bases.at(-ord.region_id).name.c_str());
        } else {
            auto rit = regions.find(ord.region_id);
            d["city_name"] = String::utf8((rit != regions.end() ? rit->second.city_name : "").c_str());
        }
        d["days_left"] = ord.days_left;
        d["total_days"] = ord.total_days;
        double prog = (ord.total_days > 0)
            ? std::clamp(100.0 * static_cast<double>(ord.total_days - ord.days_left) / static_cast<double>(ord.total_days), 0.0, 100.0)
            : 100.0;
        d["progress_pct"] = prog;
        d["surrogate_built"] = ord.surrogate_built;
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarSim::cmd_train_unit_batch(int32_t country_id, const String &unit_type,
                                             int32_t region_id, const String &variant_name, int32_t count) {
    int32_t req = std::clamp(count, 1, 20);
    int32_t done = 0;
    Dictionary last_ok;
    Dictionary last_err;
    for (int32_t i = 0; i < req; ++i) {
        Dictionary r = cmd_train_unit_ex(country_id, unit_type, region_id, variant_name);
        if (static_cast<bool>(r.get("ok", false))) {
            done++;
            last_ok = r;
        } else {
            last_err = r;
            break;
        }
    }
    Dictionary out;
    out["ok"] = (done > 0);
    out["trained_count"] = done;
    out["requested_count"] = req;
    if (done > 0) {
        out["spawn_x"] = last_ok.get("spawn_x", 0.0f);
        out["spawn_y"] = last_ok.get("spawn_y", 0.0f);
        out["is_queued"] = last_ok.get("is_queued", false);
        if (done == 1) {
            out["message"] = last_ok.get("message", String(""));
        } else {
            String base_m = last_ok.get("message", String(""));
            out["message"] = String::utf8(("Заказано: " + std::to_string(done) + "/" + std::to_string(req) + " — ").c_str()) + base_m;
        }
    } else {
        out["message"] = last_err.get("message", String::utf8("Не удалось сформировать подразделения."));
    }
    return out;
}

int64_t PixelWarSim::find_nearest_transport_for_units(int32_t country_id, const PackedInt64Array &unit_ids) const {
    if (unit_ids.is_empty()) return 0;
    float cx = 0.0f, cy = 0.0f;
    int32_t cnt = 0;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        const UnitData *u = units.find_ptr(static_cast<uint64_t>(unit_ids[i]));
        if (u && u->hp > 0.0f && u->country_id == country_id && u->domain == 0 && u->garrison_base_id == 0 && u->embarked_ship_id == 0) {
            cx += u->x; cy += u->y; cnt++;
        }
    }
    if (cnt <= 0) return 0;
    cx /= static_cast<float>(cnt);
    cy /= static_cast<float>(cnt);

    const float max_r = 160.0f * grid_scale_factor();
    float best_d2 = max_r * max_r;
    int64_t best_ship = 0;
    for (const UnitData &sh : units.dense()) {
        if (sh.hp <= 0.0f || sh.country_id != country_id || sh.domain != 2 || !sh.cached_is_transport) continue;
        if (sh.cached_cargo_count >= 5) continue;
        float dx = sh.x - cx, dy = sh.y - cy;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_ship = static_cast<int64_t>(sh.id);
        }
    }
    return best_ship;
}

PackedInt64Array PixelWarSim::find_nearby_land_units_for_ship(int32_t country_id, int64_t ship_id, int32_t max_count) const {
    PackedInt64Array out;
    const UnitData *sh = units.find_ptr(static_cast<uint64_t>(ship_id));
    if (!sh || sh->hp <= 0.0f || sh->country_id != country_id || sh->domain != 2 || !sh->cached_is_transport) return out;
    int32_t room = std::min(std::clamp(max_count, 1, 5), std::max(0, 5 - sh->cached_cargo_count));
    if (room <= 0) return out;

    const float max_r = 36.0f * grid_scale_factor();
    const float max_r2 = max_r * max_r;
    std::vector<std::pair<float, uint64_t>> cands;
    for (const UnitData &u : units.dense()) {
        if (u.hp <= 0.0f || u.country_id != country_id || u.domain != 0 || u.garrison_base_id > 0 || u.embarked_ship_id > 0) continue;
        float dx = u.x - sh->x, dy = u.y - sh->y;
        float d2 = dx * dx + dy * dy;
        if (d2 <= max_r2) cands.emplace_back(d2, u.id);
    }
    std::sort(cands.begin(), cands.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (size_t i = 0; i < cands.size() && out.size() < room; ++i) {
        out.append(static_cast<int64_t>(cands[i].second));
    }
    return out;
}

Dictionary PixelWarSim::cmd_train_unit_ex(int32_t country_id, const String &unit_type,
                                          int32_t region_id, const String &variant_name) {
    Dictionary res;
    res["ok"] = false;
    res["id"] = -1;
    res["code"] = String("invalid");
    res["message"] = String::utf8("Не удалось сформировать соединение.");
    last_train_error_msg = String("");

    auto fail = [&](const char *code, const std::string &msg) -> Dictionary {
        res["code"] = String(code);
        res["message"] = String::utf8(msg.c_str());
        last_train_error_msg = res["message"];
        return res;
    };

    auto cit = countries.find(country_id);
    if (cit == countries.end() || !cit->second.alive) return fail("country_dead", "Государство не активно.");
    CountryData &c = cit->second;

    std::string ut = unit_type.utf8().get_data();
    auto uit = unit_index.find(ut);
    if (uit == unit_index.end()) return fail("unknown_unit", "Неизвестный тип соединения.");
    const UnitTypeDef &def = unit_catalog[uit->second];

    int64_t eff_mp = def.cost_manpower;
    if (c.total_population < 50000) {
        eff_mp = std::min(def.cost_manpower, std::max<int64_t>(50, c.total_population / 10));
    }

    if (!def.req_tech.empty() && !(sandbox.enabled && sandbox.unlock_all_techs) && !has_tech(c, def.req_tech)) {
        return fail("locked_tech", "Технология для этого рода войск ещё не изучена.");
    }
    int32_t mil_facs = compute_country_mil_factories(country_id);
    if (!(sandbox.enabled && sandbox.instant_train) && mil_facs < def.req_mil_factories) {
        return fail("need_mil_factories", "Недостаточно военных заводов (" + std::to_string(mil_facs) + "/" + std::to_string(def.req_mil_factories) + ").");
    }

    const CountryEcoProfile *ep_chk = get_eco_ptr(country_id);
    double inf_mult = 1.0;
    if (ep_chk) {
        inf_mult = 1.0 + std::max(0.0, static_cast<double>(ep_chk->inflation_bps - 250) / 10000.0);
    }
    const bool free_cash = (sandbox.enabled && sandbox.infinite_treasury);
    const bool free_res = (sandbox.enabled && sandbox.infinite_resources);
    const bool free_mp = (sandbox.enabled && sandbox.infinite_manpower);
    const bool fast_train = (sandbox.enabled && sandbox.instant_train);
    int64_t cost_tr_c = free_cash ? 0LL : std::max<int64_t>(0, double_to_cents(def.cost_treasury * inf_mult));
    int64_t cost_st_q = free_res ? 0LL : std::max<int64_t>(0, double_to_qty(def.cost_steel));
    int64_t cost_oi_q = free_res ? 0LL : std::max<int64_t>(0, double_to_qty(def.cost_oil));
    int64_t cost_tu_q = free_res ? 0LL : std::max<int64_t>(0, double_to_qty(def.cost_tungsten));
    if (free_mp) eff_mp = 0;
    if (!ep_chk || ep_chk->treasury_cents < cost_tr_c) {
        return fail("no_treasury", "Недостаточно казны (нужно " + std::to_string(cost_tr_c / 100LL) + ").");
    }
    if (ep_chk->stock[static_cast<size_t>(CommodityId::STEEL)] < cost_st_q) {
        return fail("no_steel", "Недостаточно стали на складе.");
    }
    if (ep_chk->stock[static_cast<size_t>(CommodityId::FUEL)] < cost_oi_q) {
        return fail("no_fuel", "Недостаточно топлива/нефти на складе.");
    }
    if (ep_chk->stock[static_cast<size_t>(CommodityId::TUNGSTEN)] < cost_tu_q) {
        return fail("no_tungsten", "Недостаточно вольфрама на складе.");
    }
    if (c.manpower < eff_mp) {
        return fail("no_manpower", "Недостаточно рекрутов (проведите мобилизацию).");
    }

    // Cap concurrent heavy/aviation/naval assembly lines strictly by effective own military factories (same rule for player & AI!)
    int32_t max_lines = std::clamp(std::max(2, mil_facs / 3 + 2), 2, 18);
    if (def.build_days > 0 && !fast_train) {
        int32_t active_prod = 0;
        for (const auto &ord : unit_production_queue) {
            if (ord.country_id == country_id) active_prod++;
        }
        if (active_prod >= max_lines) {
            return fail("queue_full", "Очередь сборки заполнена (" + std::to_string(active_prod) + "/" + std::to_string(max_lines) + " линий).");
        }
    }

    // Strict spawn target validation (ZERO silent jumps to capital / opposite side of map!)
    const MilitaryBaseData *spawn_base = nullptr;
    const RegionData *spawn_r = nullptr;
    if (region_id < 0) {
        if (def.domain == 2) {
            return fail("base_no_navy", "Корабли нельзя строить на сухопутной базе — выберите прибрежный город.");
        }
        auto bit = military_bases.find(-region_id);
        if (bit == military_bases.end() || bit->second.owner_id != country_id) {
            return fail("base_invalid", "Выбранная военная база недоступна.");
        }
        if (bit->second.build_days_left > 0) {
            return fail("base_building", "Военная база ещё строится (осталось " + std::to_string(bit->second.build_days_left) + " дн.).");
        }
        spawn_base = &bit->second;
    } else if (region_id > 0) {
        auto rit = regions.find(region_id);
        if (rit == regions.end()) {
            return fail("region_invalid", "Выбранный регион спавна не найден.");
        }
        if (rit->second.owner_id != country_id) {
            return fail("region_occupied", "г. " + rit->second.city_name + " оккупирован или не контролируется вашей страной.");
        }
        if (def.domain == 2 && !rit->second.is_coastal) {
            return fail("not_coastal", "Для флота выберите прибрежный город с портом (г. " + rit->second.city_name + " не имеет выхода к морю).");
        }
        spawn_r = &rit->second;
    } else {
        // Explicit 0 = capital fallback only when caller genuinely passed 0 (e.g. scripted default)
        for (const RegionData *rp : regions_dense) {
            if (rp->owner_id == country_id) {
                if (def.domain == 2 && !rp->is_coastal) continue;
                spawn_r = rp;
                if (rp->is_capital) break;
            }
        }
        if (!spawn_r) return fail("no_spawn_region", "Нет доступного города для развёртывания.");
    }

    // Pre-verify passable land/water cell exists right inside/near the chosen city BEFORE debiting resources!
    bool fb_used = false;
    int32_t fb_rid = spawn_r ? spawn_r->id : 0;
    Vector2 verified_pt(-1.0f, -1.0f);
    if (spawn_r && (def.build_days <= 0 || fast_train)) {
        verified_pt = find_free_spawn_cell_in_region(country_id, def.domain, spawn_r->id, spawn_r->cx, spawn_r->cy, 2.0f, &fb_used, &fb_rid);
        if (verified_pt.x < 0.0f) {
            return fail("no_land_cell", "Рядом с г. " + spawn_r->city_name + " нет свободной проходимой суши (город отрезан или занят).");
        }
    }

    bool is_surrogate = false;
    int64_t extra_sur_cents = 0;
    if (!free_res) {
        try_acquire_unit_rare_inputs(country_id, def.id, is_surrogate, extra_sur_cents);
    }

    if (cost_tr_c > 0) ledger_consume_money(country_id, cost_tr_c);
    if (extra_sur_cents > 0 && !free_cash) {
        const CountryEcoProfile *ep_now = get_eco_ptr(country_id);
        int64_t actual_sur = ep_now ? std::min(ep_now->treasury_cents, extra_sur_cents) : 0;
        if (actual_sur > 0) ledger_consume_money(country_id, actual_sur);
    }
    if (cost_st_q > 0) ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::STEEL), cost_st_q);
    if (cost_oi_q > 0) ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::FUEL), cost_oi_q);
    if (cost_tu_q > 0) ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::TUNGSTEN), cost_tu_q);
    if (eff_mp > 0) c.manpower -= eff_mp;
    if (is_surrogate && is_human_controlled(country_id)) {
        push_event("economy",
                   "Дефицит редких металлов/сплавов при сборке «" + def.name +
                   "»: применён суррогат (сборка дольше, ТТХ -12%).",
                   spawn_r ? spawn_r->cx : (spawn_base ? spawn_base->x : c.cap_x),
                   spawn_r ? spawn_r->cy : (spawn_base ? spawn_base->y : c.cap_y), country_id);
    }

    std::string vname = variant_name.utf8().get_data();
    if (def.build_days <= 0 || fast_train) {
        int64_t out_id = -1;
        float sx = spawn_base ? spawn_base->x : verified_pt.x;
        float sy = spawn_base ? spawn_base->y : verified_pt.y;
        std::string city_lbl = spawn_base ? spawn_base->name : spawn_r->city_name;
        if (spawn_base) {
            bool dock_gar = (count_base_garrison(spawn_base->id) < spawn_base->max_capacity());
            if (dock_gar) {
                out_id = static_cast<int64_t>(spawn_unit_at_point(country_id, def, spawn_base->x, spawn_base->y, vname, spawn_base->id, is_surrogate));
            } else {
                out_id = static_cast<int64_t>(enqueue_spawn_release(country_id, -spawn_base->id, def.id, vname, false, is_surrogate));
            }
        } else {
            int32_t src_id = spawn_r->id;
            bool gate_busy = false;
            if (!fast_train) {
                gate_busy = (spawn_source_cooldown.count(src_id) > 0);
                if (!gate_busy) {
                    for (const auto &sq : spawn_release_queue) {
                        if (sq.spawn_source_id == src_id) { gate_busy = true; break; }
                    }
                }
            }
            if (!gate_busy) {
                spawn_source_cooldown[src_id] = 3;
                out_id = static_cast<int64_t>(spawn_unit_at_point(country_id, def, verified_pt.x, verified_pt.y, vname, 0, is_surrogate));
            } else {
                out_id = static_cast<int64_t>(enqueue_spawn_release(country_id, src_id, def.id, vname, false, is_surrogate));
            }
            if (fb_used) {
                if (const RegionData *fbr = get_region_ptr(fb_rid)) city_lbl = fbr->city_name;
            }
        }
        res["ok"] = (out_id > 0);
        res["id"] = out_id;
        res["code"] = String("ok");
        res["is_queued"] = false;
        res["days_left"] = 0;
        res["spawn_x"] = sx;
        res["spawn_y"] = sy;
        res["spawn_city"] = String::utf8(city_lbl.c_str());
        res["message"] = String::utf8((fb_used
            ? ("Развёрнуто в соседнем дружественном районе: г. " + city_lbl)
            : ("Развёрнуто: " + def.name + " (" + city_lbl + ")")).c_str());
        return res;
    }

    double speed_mult = 1.0 + get_tech_bonus(c, "industry_output") * 0.35 + std::min(0.45, static_cast<double>(mil_facs) * 0.015);
    double sur_time_mult = is_surrogate ? 1.55 : 1.0;
    int32_t days_req = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(def.build_days) * sur_time_mult / speed_mult)), 2, 36);
    UnitProductionOrder ord;
    ord.id = next_unit_prod_id++;
    ord.country_id = country_id;
    ord.region_id = spawn_base ? -spawn_base->id : spawn_r->id;
    ord.unit_type = def.id;
    ord.variant_name = vname;
    ord.days_left = days_req;
    ord.total_days = days_req;
    ord.surrogate_built = is_surrogate;
    int32_t oid = ord.id;
    unit_production_queue.push_back(std::move(ord));

    std::string city_lbl = spawn_base ? spawn_base->name : spawn_r->city_name;
    res["ok"] = true;
    res["id"] = oid;
    res["code"] = String("queued");
    res["is_queued"] = true;
    res["days_left"] = days_req;
    res["spawn_x"] = spawn_base ? spawn_base->x : spawn_r->cx;
    res["spawn_y"] = spawn_base ? spawn_base->y : spawn_r->cy;
    res["spawn_city"] = String::utf8(city_lbl.c_str());
    res["message"] = String::utf8(("Поставлено в сборку: " + def.name + " -> " + city_lbl + " (" + std::to_string(days_req) + " дн.)").c_str());
    return res;
}

int64_t PixelWarSim::cmd_train_unit(int32_t country_id, const String &unit_type,
                                    int32_t region_id, const String &variant_name) {
    Dictionary d = cmd_train_unit_ex(country_id, unit_type, region_id, variant_name);
    return static_cast<bool>(d.get("ok", false)) ? static_cast<int64_t>(d.get("id", -1)) : -1;
}

bool PixelWarSim::cmd_create_unit_variant(int32_t country_id, const String &base_type, const String &name,
                                          float atk_mult, float def_mult, float spd_mult) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    std::string bt = base_type.utf8().get_data();
    if (!unit_index.count(bt)) return false;
    CountryData &c = cit->second;
    if (!ledger_consume_money(country_id, 30000LL)) return false;
    UnitVariant v;
    v.base_type = bt;
    v.name = name.utf8().get_data();
    v.atk_mult = std::clamp<double>(atk_mult, 0.9, 1.45);
    v.def_mult = std::clamp<double>(def_mult, 0.9, 1.45);
    v.spd_mult = std::clamp<double>(spd_mult, 0.9, 1.35);
    c.custom_variants.push_back(std::move(v));
    push_event("military", "Разработана новая модель техники: «" + c.custom_variants.back().name + "»",
               c.cap_x, c.cap_y, country_id);
    return true;
}

// ======================= SELECTIVE POPULATION MOBILIZATION =======================

Dictionary PixelWarSim::get_mobilization_preview(int32_t country_id, int64_t delta_count) const {
    Dictionary d;
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return d;
    const CountryData &c = cit->second;
    int64_t mob_pop = 0;
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id == country_id) {
            bool is_occ = (rp->core_owner_id > 0 && rp->owner_id != rp->core_owner_id);
            mob_pop += is_occ
                ? static_cast<int64_t>(std::llround(static_cast<double>(rp->population) * 0.15))
                : rp->population;
        }
    }
    int64_t pop = std::max<int64_t>(1, mob_pop > 0 ? mob_pop : c.total_population);
    int64_t active_army = compute_active_army_personnel(country_id);
    int64_t cur_mob = c.manpower + active_army + c.pending_mobilization;
    int64_t max_mob = static_cast<int64_t>(std::floor(static_cast<double>(pop) * 0.25));
    int64_t max_add = std::max<int64_t>(0, max_mob - cur_mob);
    int64_t max_demob = std::max<int64_t>(0, c.manpower + c.pending_mobilization);

    int64_t actual = 0;
    int32_t days_req = 1;
    double stab_delta = 0.0;
    if (delta_count >= 0) {
        actual = std::min(delta_count, max_add);
        double add_pct = (static_cast<double>(actual) / static_cast<double>(pop)) * 100.0;
        double new_ratio_pct = (static_cast<double>(cur_mob + actual) / static_cast<double>(pop)) * 100.0;
        days_req = std::clamp(static_cast<int32_t>(std::lround(3.0 + add_pct * 3.8)), 2, 45);
        if (actual == 0) days_req = 0;
        double fac_pen = std::clamp(std::max(0.0, (new_ratio_pct - 3.0) * 1.72), 0.0, 38.0);
        if (new_ratio_pct > 3.0 && actual > 0) {
            stab_delta = -std::min(18.0, add_pct * 0.55 + std::max(0.0, new_ratio_pct - 8.0) * 0.35);
        }
        d["recruits_delta"] = actual;
        d["days_required"] = days_req;
        d["factory_penalty_pct"] = std::round(fac_pen * 10.0) / 10.0;
        d["stability_delta"] = std::round(stab_delta * 10.0) / 10.0;
        d["new_ratio_pct"] = std::round(new_ratio_pct * 100.0) / 100.0;
        d["max_mobilizable"] = max_add;
    } else {
        int64_t demob = std::min(-delta_count, max_demob);
        double demob_pct = (static_cast<double>(demob) / static_cast<double>(pop)) * 100.0;
        double new_ratio_pct = (static_cast<double>(std::max<int64_t>(0, cur_mob - demob)) / static_cast<double>(pop)) * 100.0;
        double fac_pen = std::clamp(std::max(0.0, (new_ratio_pct - 3.0) * 1.72), 0.0, 38.0);
        stab_delta = std::min(6.0, demob_pct * 0.45);
        d["recruits_delta"] = -demob;
        d["days_required"] = (demob > 0) ? 1 : 0;
        d["factory_penalty_pct"] = std::round(fac_pen * 10.0) / 10.0;
        d["stability_delta"] = std::round(stab_delta * 10.0) / 10.0;
        d["new_ratio_pct"] = std::round(new_ratio_pct * 100.0) / 100.0;
        d["max_demobilizable"] = max_demob;
    }
    return d;
}

bool PixelWarSim::cmd_mobilize_citizens(int32_t country_id, int64_t count) {
    if (count <= 0) return false;
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    Dictionary prev = get_mobilization_preview(country_id, count);
    int64_t actual = static_cast<int64_t>(prev.get("recruits_delta", 0));
    int32_t days = static_cast<int32_t>(prev.get("days_required", 3));
    double stab_delta = static_cast<double>(prev.get("stability_delta", 0.0));
    if (actual <= 0) return false;

    CountryData &c = cit->second;
    c.pending_mobilization += actual;
    c.mobilization_days_left = std::max(c.mobilization_days_left, std::max(1, days));
    c.mobilization_daily_rate = std::max<int64_t>(1, (c.pending_mobilization + c.mobilization_days_left - 1) / c.mobilization_days_left);
    if (stab_delta < 0.0) {
        c.stability = std::clamp(c.stability + stab_delta * 0.45, 5.0, 100.0);
    }
    push_event("military",
               "Объявлена мобилизация: +" + format_ru_int(actual) + " чел. (срок " +
               std::to_string(c.mobilization_days_left) + " дн.)",
               c.cap_x, c.cap_y, country_id);
    return true;
}

bool PixelWarSim::cmd_demobilize_citizens(int32_t country_id, int64_t count) {
    if (count <= 0) return false;
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    CountryData &c = cit->second;

    int64_t avail = c.pending_mobilization + c.manpower;
    int64_t actual = std::min(count, avail);
    if (actual <= 0) return false;

    int64_t rem = actual;
    if (c.pending_mobilization > 0) {
        int64_t from_p = std::min(c.pending_mobilization, rem);
        c.pending_mobilization -= from_p;
        rem -= from_p;
        if (c.pending_mobilization == 0) {
            c.mobilization_days_left = 0;
            c.mobilization_daily_rate = 0;
        }
    }
    if (rem > 0) {
        c.manpower = std::max<int64_t>(0, c.manpower - rem);
    }

    double demob_pct = (static_cast<double>(actual) / std::max<double>(1.0, static_cast<double>(c.total_population))) * 100.0;
    c.stability = std::min(100.0, c.stability + std::min(5.0, demob_pct * 0.4));
    c.happiness = std::min(100.0, c.happiness + std::min(5.0, demob_pct * 0.4));
    push_event("military",
               "Демобилизовано из резерва: " + format_ru_int(actual) + " чел.",
               c.cap_x, c.cap_y, country_id);
    return true;
}

int32_t PixelWarSim::cmd_submit_lasso_order(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode) {
    // STRICT: Lasso NEVER auto-declares war on touched neutral neighbors!
    return submit_lasso_internal(country_id, polygon, arrow_mode, false, PackedInt64Array());
}

int32_t PixelWarSim::cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                                const PackedInt64Array &unit_ids) {
    // STRICT: Lasso NEVER auto-declares war on touched neutral neighbors!
    int32_t res = submit_lasso_internal(country_id, polygon, arrow_mode, false, unit_ids);
    if (res > 0) {
        for (int64_t i = 0; i < unit_ids.size(); ++i) {
            if (unit_ids[i] > 0) {
                if (UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_ids[i]))) {
                    if (up->country_id == country_id) up->net_priority_until_tick = sim_tick + 24ULL;
                }
            }
        }
    }
    return res;
}

bool PixelWarSim::sanitize_lasso_polygon(const PackedVector2Array &raw, bool arrow_mode,
                                         std::vector<float> &out_x, std::vector<float> &out_y,
                                         float &min_x, float &max_x, float &min_y, float &max_y) const {
    out_x.clear();
    out_y.clear();
    if (raw.size() < 2) return false;
    out_x.reserve(static_cast<size_t>(raw.size()));
    out_y.reserve(static_cast<size_t>(raw.size()));

    bool has_ref = false;
    float ref_x = 0.0f;
    for (int i = 0; i < raw.size(); ++i) {
        float rx = raw[i].x;
        float ry = raw[i].y;
        if (!std::isfinite(rx) || !std::isfinite(ry)) continue;
        // Unwrap polygon vertices continuously across the 180 deg Pacific seam relative to previous vertex!
        float px = wrap_x(rx);
        if (!has_ref) {
            ref_x = px;
            has_ref = true;
        } else {
            px = ref_x + wrap_dx(wrap_x(ref_x), px);
            ref_x = px;
        }
        float py = clamp_y(ry);
        if (!out_x.empty()) {
            float dx = px - out_x.back();
            float dy = py - out_y.back();
            if (dx * dx + dy * dy < 1.0f) continue; // Deduplicate near-identical consecutive vertices
        }
        out_x.push_back(px);
        out_y.push_back(py);
    }

    if (!arrow_mode && out_x.size() >= 3) {
        float dx = out_x.back() - out_x.front();
        float dy = out_y.back() - out_y.front();
        if (dx * dx + dy * dy < 1.0f) {
            out_x.pop_back();
            out_y.pop_back();
        }
    }

    if (arrow_mode) {
        if (out_x.size() < 2) return false;
        float total_len = 0.0f;
        for (size_t i = 0; i + 1 < out_x.size(); ++i) {
            total_len += std::hypot(out_x[i + 1] - out_x[i], out_y[i + 1] - out_y[i]);
        }
        if (total_len < 3.0f) return false;
    } else {
        if (out_x.size() < 3) return false;
        double area2 = 0.0;
        for (size_t i = 0, j = out_x.size() - 1; i < out_x.size(); j = i++) {
            area2 += static_cast<double>(out_x[j]) * static_cast<double>(out_y[i]) -
                     static_cast<double>(out_x[i]) * static_cast<double>(out_y[j]);
        }
        if (std::fabs(area2) * 0.5 < 4.0) return false; // Degenerate/collinear zero-area polygon
    }

    min_x = static_cast<float>(grid_w);
    max_x = 0.0f;
    min_y = static_cast<float>(grid_h);
    max_y = 0.0f;
    for (size_t i = 0; i < out_x.size(); ++i) {
        min_x = std::min(min_x, out_x[i]);
        max_x = std::max(max_x, out_x[i]);
        min_y = std::min(min_y, out_y[i]);
        max_y = std::max(max_y, out_y[i]);
    }
    if (!arrow_mode && (max_x - min_x < 2.0f || max_y - min_y < 2.0f)) return false;
    return true;
}

bool PixelWarSim::compute_war_theater_reachability(int32_t country_id, const std::vector<Vector2> &seed_pts,
                                                   int32_t min_gx, int32_t max_gx, int32_t min_gy, int32_t max_gy,
                                                   uint32_t &out_stamp, int32_t max_wave) const {
    out_stamp = 0u;
    if (seed_pts.empty() || nav_w <= 0 || nav_h <= 0 || nav_stride <= 0) return false;

    const int32_t ntotal = nav_w * nav_h;
    nav_scratch.ensure_size(ntotal);
    const uint32_t st = nav_scratch.next_stamp();
    out_stamp = st;

    auto pixel_war_land = [&](int32_t px, int32_t py) -> bool {
        if (px < 0 || px >= grid_w || py < 0 || py >= grid_h) return false;
        const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(grid_w) + static_cast<size_t>(px);
        if (cell_terrain[idx] == 0) return false;
        const uint16_t own = cell_owner[idx];
        if (own == 0) return false; // Strict: NEVER leak across unowned coastline/border pixels!
        if (own == static_cast<uint16_t>(country_id)) return true;
        const uint8_t df = get_diplo_flags(country_id, static_cast<int32_t>(own));
        return ((df & (DIPLO_ENTER | DIPLO_WAR)) != 0u);
    };

    auto war_los = [&](float x0, float y0, float x1, float y1) -> bool {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const int32_t steps = static_cast<int32_t>(std::ceil(std::max(std::fabs(dx), std::fabs(dy))));
        if (steps <= 0) return pixel_war_land(static_cast<int32_t>(std::round(x1)), static_cast<int32_t>(std::round(y1)));
        int32_t prev_x = std::clamp(static_cast<int32_t>(std::round(x0)), 0, grid_w - 1);
        int32_t prev_y = std::clamp(static_cast<int32_t>(std::round(y0)), 0, grid_h - 1);
        const float inv_s = 1.0f / static_cast<float>(steps);
        for (int32_t s = 1; s <= steps; ++s) {
            const float t = static_cast<float>(s) * inv_s;
            const int32_t px = std::clamp(static_cast<int32_t>(std::round(x0 + dx * t)), 0, grid_w - 1);
            const int32_t py = std::clamp(static_cast<int32_t>(std::round(y0 + dy * t)), 0, grid_h - 1);
            if (!pixel_war_land(px, py)) return false;
            if (px != prev_x && py != prev_y) {
                if (!pixel_war_land(px, prev_y) && !pixel_war_land(prev_x, py)) return false;
            }
            prev_x = px;
            prev_y = py;
        }
        return true;
    };

    auto eval_war_nav = [&](int32_t gx, int32_t gy, Vector2 &out_anchor) -> bool {
        if (gx < 0 || gx >= nav_w || gy < 0 || gy >= nav_h) return false;
        const int32_t nid = gy * nav_w + gx;
        const size_t u_nid = static_cast<size_t>(nid);
        if (nav_scratch.eval_stamp[u_nid] == st) {
            if (!nav_scratch.eval_ok[u_nid]) return false;
            out_anchor = nav_scratch.eval_wpt[u_nid];
            return true;
        }
        nav_scratch.eval_stamp[u_nid] = st;
        const uint8_t flags = nav_flags[u_nid];
        if ((flags & NAV_ALL_WATER) != 0u) {
            nav_scratch.eval_ok[u_nid] = 0u;
            return false;
        }
        if ((flags & (NAV_ANY_WATER | NAV_MIXED_OWNER)) == 0u) {
            const uint16_t own = nav_primary_owner[u_nid];
            bool ok = (own > 0 && (own == static_cast<uint16_t>(country_id) ||
                       (get_diplo_flags(country_id, static_cast<int32_t>(own)) & (DIPLO_ENTER | DIPLO_WAR)) != 0u));
            nav_scratch.eval_ok[u_nid] = ok ? 1u : 0u;
            if (ok) {
                const uint8_t oxy = nav_anchor_xy[u_nid];
                out_anchor = Vector2(static_cast<float>(gx * nav_stride + static_cast<int32_t>(oxy & 0x0Fu)),
                                     static_cast<float>(gy * nav_stride + static_cast<int32_t>(oxy >> 4)));
                nav_scratch.eval_wpt[u_nid] = out_anchor;
            }
            return ok;
        }
        const int32_t x0 = gx * nav_stride;
        const int32_t y0 = gy * nav_stride;
        const int32_t x1 = std::min(grid_w, x0 + nav_stride);
        const int32_t y1 = std::min(grid_h, y0 + nav_stride);
        int32_t bx = -1, by = -1, bsc = -100000;
        const int32_t cx_m = (x0 + x1) / 2;
        const int32_t cy_m = (y0 + y1) / 2;
        for (int32_t y = y0; y < y1; ++y) {
            for (int32_t x = x0; x < x1; ++x) {
                if (!pixel_war_land(x, y)) continue;
                int32_t sc_pt = -(std::abs(x - cx_m) + std::abs(y - cy_m));
                if (sc_pt > bsc) { bsc = sc_pt; bx = x; by = y; }
            }
        }
        if (bx < 0) {
            nav_scratch.eval_ok[u_nid] = 0u;
            return false;
        }
        out_anchor = Vector2(static_cast<float>(bx), static_cast<float>(by));
        nav_scratch.eval_ok[u_nid] = 1u;
        nav_scratch.eval_wpt[u_nid] = out_anchor;
        return true;
    };

    // Expand bounding box slightly around all seeds + target bbox
    int32_t bx0 = min_gx, bx1 = max_gx, by0 = min_gy, by1 = max_gy;
    for (const Vector2 &sp : seed_pts) {
        int32_t sgx = std::clamp(static_cast<int32_t>(sp.x) / nav_stride, 0, nav_w - 1);
        int32_t sgy = std::clamp(static_cast<int32_t>(sp.y) / nav_stride, 0, nav_h - 1);
        bx0 = std::min(bx0, sgx); bx1 = std::max(bx1, sgx);
        by0 = std::min(by0, sgy); by1 = std::max(by1, sgy);
    }
    const int32_t span = std::max(bx1 - bx0, by1 - by0);
    const int32_t pad = std::clamp(span / 2 + 32, 36, 96);
    bx0 = std::max(0, bx0 - pad);
    bx1 = std::min(nav_w - 1, bx1 + pad);
    by0 = std::max(0, by0 - pad);
    by1 = std::min(nav_h - 1, by1 + pad);

    for (const Vector2 &sp : seed_pts) {
        int32_t sgx = std::clamp(static_cast<int32_t>(sp.x) / nav_stride, 0, nav_w - 1);
        int32_t sgy = std::clamp(static_cast<int32_t>(sp.y) / nav_stride, 0, nav_h - 1);
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                int32_t gx = sgx + dx, gy = sgy + dy;
                if (gx < bx0 || gx > bx1 || gy < by0 || gy > by1) continue;
                Vector2 wpt;
                if (!eval_war_nav(gx, gy, wpt)) continue;
                if ((dx != 0 || dy != 0) && !war_los(sp.x, sp.y, wpt.x, wpt.y)) continue;
                int32_t nid = gy * nav_w + gx;
                if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st) {
                    nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
                    nav_scratch.g_score[static_cast<size_t>(nid)] = std::hypot(wpt.x - sp.x, wpt.y - sp.y) / static_cast<float>(nav_stride);
                    nav_scratch.heap_push(nav_scratch.g_score[static_cast<size_t>(nid)], nid);
                }
            }
        }
    }
    if (nav_scratch.heap.empty()) return false;

    static constexpr int32_t kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
    static constexpr int32_t kDy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
    static constexpr float kStep[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

    int32_t expanded = 0;
    const int32_t wave_limit = std::clamp(max_wave, 1000, 42000);
    while (!nav_scratch.heap.empty() && expanded < wave_limit) {
        NavHeapNode top = nav_scratch.heap_pop();
        const int32_t cur = top.id;
        if (nav_scratch.closed_stamp[static_cast<size_t>(cur)] == st) continue;
        nav_scratch.closed_stamp[static_cast<size_t>(cur)] = st;
        expanded++;

        const int32_t cx = cur % nav_w;
        const int32_t cy = cur / nav_w;
        Vector2 cur_wpt;
        if (!eval_war_nav(cx, cy, cur_wpt)) continue;
        const float cur_g = nav_scratch.g_score[static_cast<size_t>(cur)];
        const uint8_t cur_flags = nav_flags[static_cast<size_t>(cur)];
        bool ortho_ok[4] = {false, false, false, false};

        for (int d = 0; d < 8; ++d) {
            const int32_t nx = cx + kDx[d];
            const int32_t ny = cy + kDy[d];
            if (nx < bx0 || nx > bx1 || ny < by0 || ny > by1) continue;
            if (d == 4 && (!ortho_ok[0] || !ortho_ok[2])) continue;
            if (d == 5 && (!ortho_ok[1] || !ortho_ok[2])) continue;
            if (d == 6 && (!ortho_ok[0] || !ortho_ok[3])) continue;
            if (d == 7 && (!ortho_ok[1] || !ortho_ok[3])) continue;

            const int32_t nid = ny * nav_w + nx;
            if (nav_scratch.closed_stamp[static_cast<size_t>(nid)] == st) {
                if (d < 4) ortho_ok[d] = true;
                continue;
            }
            Vector2 nb_wpt;
            if (!eval_war_nav(nx, ny, nb_wpt)) continue;
            if (((cur_flags | nav_flags[static_cast<size_t>(nid)]) & (NAV_ANY_WATER | NAV_MIXED_OWNER)) != 0u) {
                if (!war_los(cur_wpt.x, cur_wpt.y, nb_wpt.x, nb_wpt.y)) {
                    // Check single-bend elbow for tight orthogonal corridors
                    bool elbow_ok = false;
                    if (d < 4) {
                        elbow_ok = (war_los(cur_wpt.x, cur_wpt.y, nb_wpt.x, cur_wpt.y) && war_los(nb_wpt.x, cur_wpt.y, nb_wpt.x, nb_wpt.y)) ||
                                   (war_los(cur_wpt.x, cur_wpt.y, cur_wpt.x, nb_wpt.y) && war_los(cur_wpt.x, nb_wpt.y, nb_wpt.x, nb_wpt.y));
                    }
                    if (!elbow_ok) continue;
                }
            }
            if (d < 4) ortho_ok[d] = true;
            const float ng = cur_g + kStep[d];
            if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st || ng < nav_scratch.g_score[static_cast<size_t>(nid)]) {
                nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
                nav_scratch.g_score[static_cast<size_t>(nid)] = ng;
                nav_scratch.heap_push(ng, nid);
            }
        }
    }
    return true;
}

int32_t PixelWarSim::submit_lasso_internal(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                           bool allow_auto_war, const PackedInt64Array &preferred_units) {
    auto cit = countries.find(country_id);
    if (cit == countries.end() || polygon.size() < 2) return -1;

    LassoOrder order;
    order.id = next_lasso_id++;
    order.country_id = country_id;
    order.arrow_mode = arrow_mode;
    order.active = true;

    float min_x = 0.0f, max_x = 0.0f, min_y = 0.0f, max_y = 0.0f;
    if (!sanitize_lasso_polygon(polygon, arrow_mode, order.poly_x, order.poly_y, min_x, max_x, min_y, max_y)) {
        return -1;
    }

    const float sc = grid_scale_factor();
    float pad = arrow_mode ? (12.0f * sc) : 2.0f;
    int x0 = static_cast<int>(std::floor(min_x - pad));
    int x1 = static_cast<int>(std::ceil(max_x + pad));
    if (x1 - x0 >= grid_w) { x0 = 0; x1 = grid_w - 1; }
    int y0 = std::clamp(static_cast<int>(min_y - pad), 0, grid_h - 1);
    int y1 = std::clamp(static_cast<int>(max_y + pad), 0, grid_h - 1);

    const float arrow_r = 12.0f * sc;
    const float arrow_r2 = arrow_r * arrow_r;

    std::vector<uint32_t> raw_enemy_cells;
    for (int y = y0; y <= y1; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int x = x0; x <= x1; ++x) {
            int wx_i = wrap_ix(x);
            uint32_t idx = static_cast<uint32_t>(row + static_cast<size_t>(wx_i));
            uint16_t owner = cell_owner[idx];
            if (owner == 0 || owner == static_cast<uint16_t>(country_id) || are_allies(country_id, owner)) continue;
            if (cell_terrain[idx] == 0) continue;
            if (!are_at_war(country_id, owner)) continue; // STRICT WAR-ONLY CLIPPING (ZERO accidental wars!)

            bool hit = false;
            if (!arrow_mode) {
                hit = point_in_polygon(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f,
                                       order.poly_x, order.poly_y);
            } else {
                for (size_t s = 0; s + 1 < order.poly_x.size(); ++s) {
                    if (dist_point_to_segment_sq(static_cast<float>(x), static_cast<float>(y),
                                                 order.poly_x[s], order.poly_y[s],
                                                 order.poly_x[s + 1], order.poly_y[s + 1]) <= arrow_r2) {
                        hit = true;
                        break;
                    }
                }
            }
            if (hit) {
                raw_enemy_cells.push_back(idx);
            }
        }
    }

    if (raw_enemy_cells.empty()) return -1;
    (void)allow_auto_war;

    // Raw polygon enemy centroid for initial unit selection
    double raw_cx = 0.0, raw_cy = 0.0;
    for (uint32_t idx : raw_enemy_cells) {
        raw_cx += static_cast<double>(idx % static_cast<uint32_t>(grid_w));
        raw_cy += static_cast<double>(idx / static_cast<uint32_t>(grid_w));
    }
    const float poly_cx = static_cast<float>(raw_cx / static_cast<double>(raw_enemy_cells.size()));
    const float poly_cy = static_cast<float>(raw_cy / static_cast<double>(raw_enemy_cells.size()));

    // Select either user-specified divisions OR nearest available friendly divisions
    std::vector<UnitData *> assigned;
    if (!preferred_units.is_empty()) {
        std::unordered_set<uint64_t> seen_u;
        for (int i = 0; i < preferred_units.size(); ++i) {
            if (preferred_units[i] <= 0) continue;
            uint64_t uid = static_cast<uint64_t>(preferred_units[i]);
            if (!seen_u.insert(uid).second) continue;
            UnitData *up = units.find_ptr(uid);
            if (up && up->country_id == country_id && up->domain != 2 &&
                up->garrison_base_id == 0 && up->hp > 0.0f) {
                assigned.push_back(up);
            }
        }
    }
    if (assigned.empty()) {
        std::vector<std::pair<float, UnitData *>> candidates;
        for (UnitData &u : units.dense()) {
            if (u.country_id != country_id || u.domain == 2 || u.garrison_base_id > 0 || u.hp <= 0.0f) continue;
            float dx = u.x - poly_cx;
            float dy = u.y - poly_cy;
            float d2 = dx * dx + dy * dy;
            float score = d2 * (u.lasso_order_id == 0 ? 0.65f : 1.4f);
            candidates.emplace_back(score, &u);
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const auto &a, const auto &b) { return a.first < b.first; });
        size_t max_assign = std::min<size_t>(candidates.size(), 24);
        for (size_t i = 0; i < max_assign; ++i) {
            assigned.push_back(candidates[i].second);
        }
    }
    if (assigned.empty()) return -1;

    flush_nav_grid_updates();

    // Compute exact NavGrid connected-component reachability & front-to-rear depth from assigned ground units!
    std::vector<Vector2> ground_seeds;
    double orig_x_sum = 0.0, orig_y_sum = 0.0;
    for (const UnitData *u : assigned) {
        orig_x_sum += static_cast<double>(u->x);
        orig_y_sum += static_cast<double>(u->y);
        if (u->domain == 0) {
            ground_seeds.emplace_back(u->x, u->y);
        }
    }
    order.origin_x = static_cast<float>(orig_x_sum / static_cast<double>(assigned.size()));
    order.origin_y = static_cast<float>(orig_y_sum / static_cast<double>(assigned.size()));

    uint32_t reach_stamp = 0u;
    bool have_reach = false;
    const bool is_human_order = is_human_controlled(country_id);
    if (!ground_seeds.empty() && nav_w > 0 && nav_h > 0) {
        const int32_t gx0 = std::clamp(x0 / nav_stride, 0, nav_w - 1);
        const int32_t gx1 = std::clamp(x1 / nav_stride, 0, nav_w - 1);
        const int32_t gy0 = std::clamp(y0 / nav_stride, 0, nav_h - 1);
        const int32_t gy1 = std::clamp(y1 / nav_stride, 0, nav_h - 1);
        have_reach = compute_war_theater_reachability(country_id, ground_seeds, gx0, gx1, gy0, gy1, reach_stamp,
                                                      is_human_order ? 28000 : 4000);
    }

    // Filter target_cells strictly to REACHABLE connected land component & record front-to-rear depth!
    std::vector<std::pair<float, uint32_t>> depth_cells;
    depth_cells.reserve(raw_enemy_cells.size());
    if (have_reach) {
        for (uint32_t idx : raw_enemy_cells) {
            const int32_t px = static_cast<int32_t>(idx % static_cast<uint32_t>(grid_w));
            const int32_t py = static_cast<int32_t>(idx / static_cast<uint32_t>(grid_w));
            const int32_t gx = std::clamp(px / nav_stride, 0, nav_w - 1);
            const int32_t gy = std::clamp(py / nav_stride, 0, nav_h - 1);
            const int32_t nid = gy * nav_w + gx;
            if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] == reach_stamp) {
                depth_cells.emplace_back(nav_scratch.g_score[static_cast<size_t>(nid)], idx);
            }
        }
    } else if (ground_seeds.empty()) {
        // Air-only lasso: all enemy land cells are reachable by air
        for (uint32_t idx : raw_enemy_cells) {
            float fx = static_cast<float>(idx % static_cast<uint32_t>(grid_w));
            float fy = static_cast<float>(idx / static_cast<uint32_t>(grid_w));
            depth_cells.emplace_back(std::hypot(fx - order.origin_x, fy - order.origin_y), idx);
        }
    }

    if (depth_cells.empty()) {
        return -1; // Zero reachable enemy cells inside polygon -> refuse instead of sending units into ocean/wall!
    }

    // Sort front-to-rear: cells closest to our advancing forces FIRST, deep rear LAST!
    std::sort(depth_cells.begin(), depth_cells.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });

    order.target_cells.reserve(depth_cells.size());
    double reach_cx = 0.0, reach_cy = 0.0;
    for (const auto &dc : depth_cells) {
        order.target_cells.push_back(dc.second);
        reach_cx += static_cast<double>(dc.second % static_cast<uint32_t>(grid_w));
        reach_cy += static_cast<double>(dc.second / static_cast<uint32_t>(grid_w));
    }
    order.target_cx = static_cast<float>(reach_cx / static_cast<double>(order.target_cells.size()));
    order.target_cy = static_cast<float>(reach_cy / static_cast<double>(order.target_cells.size()));
    order.initial_cell_count = static_cast<int32_t>(order.target_cells.size());

    // Build ordered frontline sectors: bordering enemy cells FIRST, or frontmost 15% leading edge if drawn behind border!
    std::vector<uint32_t> frontline_pts;
    for (uint32_t idx : order.target_cells) {
        if (is_border_cell_adjacent_to(idx, country_id)) {
            frontline_pts.push_back(idx);
        }
    }
    if (frontline_pts.empty()) {
        size_t lead_n = std::clamp<size_t>(order.target_cells.size() / 6, 1, 96);
        frontline_pts.assign(order.target_cells.begin(), order.target_cells.begin() + static_cast<ptrdiff_t>(lead_n));
    }

    // Compute advance axis (origin -> reachable target centroid) and lateral perpendicular for zero-crossing matching!
    float adv_dx = order.target_cx - order.origin_x;
    float adv_dy = order.target_cy - order.origin_y;
    float adv_len = std::hypot(adv_dx, adv_dy);
    if (adv_len < 1.0f) { adv_dx = 1.0f; adv_dy = 0.0f; }
    else { adv_dx /= adv_len; adv_dy /= adv_len; }
    const float lat_x = -adv_dy;
    const float lat_y = adv_dx;

    // Sort frontline sectors laterally (left -> right) and match units in identical lateral order!
    std::sort(frontline_pts.begin(), frontline_pts.end(), [&](uint32_t a, uint32_t b) {
        float ax = static_cast<float>(a % static_cast<uint32_t>(grid_w)) - order.origin_x;
        float ay = static_cast<float>(a / static_cast<uint32_t>(grid_w)) - order.origin_y;
        float bx = static_cast<float>(b % static_cast<uint32_t>(grid_w)) - order.origin_x;
        float by = static_cast<float>(b / static_cast<uint32_t>(grid_w)) - order.origin_y;
        return (ax * lat_x + ay * lat_y) < (bx * lat_x + by * lat_y);
    });
    std::sort(assigned.begin(), assigned.end(), [&](const UnitData *a, const UnitData *b) {
        float al = (a->x - order.origin_x) * lat_x + (a->y - order.origin_y) * lat_y;
        float bl = (b->x - order.origin_x) * lat_x + (b->y - order.origin_y) * lat_y;
        return al < bl;
    });

    // Keep initial unit-to-frontline assignment strictly forward & nearest-first (zero opposite-direction scatter!)
    const bool immediate_path = is_human_controlled(country_id);
    const size_t fn = frontline_pts.size();
    const size_t an = assigned.size();
    const size_t sample_stride = std::max<size_t>(1, fn / 64);
    for (size_t i = 0; i < an; ++i) {
        UnitData &u = *assigned[i];
        size_t pref_fi = (an <= 1) ? (fn / 2) : ((i * (fn - 1)) / (an - 1));
        float pref_lat = (static_cast<float>(frontline_pts[std::min(pref_fi, fn - 1)] % static_cast<uint32_t>(grid_w)) - order.origin_x) * lat_x +
                         (static_cast<float>(frontline_pts[std::min(pref_fi, fn - 1)] / static_cast<uint32_t>(grid_w)) - order.origin_y) * lat_y;
        uint32_t wp = frontline_pts[std::min(pref_fi, fn - 1)];
        float best_sc = 1e30f;
        for (size_t fi = 0; fi < fn; fi += sample_stride) {
            uint32_t cand = frontline_pts[fi];
            float fx = static_cast<float>(cand % static_cast<uint32_t>(grid_w));
            float fy = static_cast<float>(cand / static_cast<uint32_t>(grid_w));
            float flat = (fx - order.origin_x) * lat_x + (fy - order.origin_y) * lat_y;
            float sc_f = std::hypot(fx - u.x, fy - u.y) + std::fabs(flat - pref_lat) * 0.25f;
            if (sc_f < best_sc) {
                best_sc = sc_f;
                wp = cand;
            }
        }
        float wx = static_cast<float>(wp % static_cast<uint32_t>(grid_w));
        float wy = static_cast<float>(wp / static_cast<uint32_t>(grid_w));
        u.lasso_order_id = order.id;
        u.heading_to_base_id = 0;
        u.hold_position = false;
        u.tactical_cooldown = 0;
        if (u.domain == 0) {
            if (immediate_path) {
                LandPathResult lpr = compute_land_path_ex(country_id, u.cached_nav_class, u.x, u.y, wx, wy, 10000, 0);
                assign_unit_nav_path(u, lpr.waypoints, lpr.resolved_goal.x, lpr.resolved_goal.y, wx, wy);
            } else {
                assign_unit_nav_path(u, {}, wx, wy, wx, wy);
                u.needs_repath = true;
                u.reroute_cooldown = 0;
            }
            if (std::hypot(u.target_x - u.x, u.target_y - u.y) > 0.75f * sc) {
                u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
            }
        } else {
            assign_unit_nav_path(u, {}, wx, wy, wx, wy);
            u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        }
    }

    int count_cur = 0;
    int32_t oldest_id = -1;
    for (const auto &lkv : lasso_orders) {
        if (lkv.second.country_id == country_id && lkv.second.active) {
            count_cur++;
            if (oldest_id < 0 || lkv.first < oldest_id) oldest_id = lkv.first;
        }
    }
    if (count_cur >= 3 && oldest_id >= 0) {
        // Detach units cleanly from evicted lasso so ZERO units are ever orphaned!
        for (UnitData &u : units.dense()) {
            if (u.country_id == country_id && u.lasso_order_id == oldest_id) {
                u.lasso_order_id = 0;
            }
        }
        lasso_orders.erase(oldest_id);
    }

    int32_t oid = order.id;
    lasso_orders[oid] = std::move(order);
    return oid;
}

Dictionary PixelWarSim::get_lasso_preview_info(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode) const {
    Dictionary out;
    out["valid"] = false;
    out["total_available"] = 0;
    out["reachable_cells"] = 0;
    out["nearby_unit_ids"] = PackedInt64Array();
    out["enemy_names"] = Array();
    out["center_x"] = 0.0f;
    out["center_y"] = 0.0f;

    auto cit = countries.find(country_id);
    if (cit == countries.end() || polygon.size() < 2) {
        out["error_reason"] = String("polygon_too_small");
        return out;
    }

    std::vector<float> poly_x, poly_y;
    float min_x = 0.0f, max_x = 0.0f, min_y = 0.0f, max_y = 0.0f;
    if (!sanitize_lasso_polygon(polygon, arrow_mode, poly_x, poly_y, min_x, max_x, min_y, max_y)) {
        out["error_reason"] = String("polygon_too_small");
        return out;
    }

    const float sc = grid_scale_factor();
    float pad = arrow_mode ? (12.0f * sc) : 2.0f;
    int x0 = std::clamp(static_cast<int>(min_x - pad), 0, grid_w - 1);
    int x1 = std::clamp(static_cast<int>(max_x + pad), 0, grid_w - 1);
    int y0 = std::clamp(static_cast<int>(min_y - pad), 0, grid_h - 1);
    int y1 = std::clamp(static_cast<int>(max_y + pad), 0, grid_h - 1);
    const float arrow_r2 = (12.0f * sc) * (12.0f * sc);

    std::vector<uint32_t> sampled_enemy;
    std::unordered_set<int32_t> found_enemies_raw;
    int step = std::max(1, static_cast<int>(std::max(x1 - x0, y1 - y0) / 160));
    for (int y = y0; y <= y1; y += step) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int x = x0; x <= x1; x += step) {
            size_t idx = row + static_cast<size_t>(x);
            uint16_t own = cell_owner[idx];
            if (own == 0 || own == static_cast<uint16_t>(country_id) || !are_at_war(country_id, own)) continue;
            if (cell_terrain[idx] == 0) continue;
            bool hit = false;
            if (!arrow_mode) {
                hit = point_in_polygon(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, poly_x, poly_y);
            } else {
                for (size_t s = 0; s + 1 < poly_x.size(); ++s) {
                    if (dist_point_to_segment_sq(static_cast<float>(x), static_cast<float>(y),
                                                 poly_x[s], poly_y[s], poly_x[s + 1], poly_y[s + 1]) <= arrow_r2) {
                        hit = true;
                        break;
                    }
                }
            }
            if (hit) {
                sampled_enemy.push_back(static_cast<uint32_t>(idx));
                found_enemies_raw.insert(static_cast<int32_t>(own));
            }
        }
    }
    if (sampled_enemy.empty()) {
        out["error_reason"] = String("no_war_targets");
        return out;
    }

    // Collect available units & verify NavGrid connected-component land reachability!
    std::vector<Vector2> ground_seeds;
    bool has_air = false;
    for (const UnitData &u : units.dense()) {
        if (u.country_id != country_id || u.domain == 2 || u.garrison_base_id > 0 || u.hp <= 0.0f) continue;
        if (u.domain == 0) ground_seeds.emplace_back(u.x, u.y);
        else if (u.domain == 1) has_air = true;
    }

    uint32_t reach_stamp = 0u;
    bool have_reach = false;
    if (!ground_seeds.empty() && nav_w > 0 && nav_h > 0 && !nav_full_rebuild) {
        const int32_t gx0 = std::clamp(x0 / nav_stride, 0, nav_w - 1);
        const int32_t gx1 = std::clamp(x1 / nav_stride, 0, nav_w - 1);
        const int32_t gy0 = std::clamp(y0 / nav_stride, 0, nav_h - 1);
        const int32_t gy1 = std::clamp(y1 / nav_stride, 0, nav_h - 1);
        have_reach = compute_war_theater_reachability(country_id, ground_seeds, gx0, gx1, gy0, gy1, reach_stamp);
    }

    std::unordered_set<int32_t> found_enemies;
    double cx_sum = 0.0, cy_sum = 0.0;
    int reach_cnt = 0;
    for (uint32_t idx : sampled_enemy) {
        const int32_t px = static_cast<int32_t>(idx % static_cast<uint32_t>(grid_w));
        const int32_t py = static_cast<int32_t>(idx / static_cast<uint32_t>(grid_w));
        bool ok = false;
        if (have_reach) {
            const int32_t nid = std::clamp(py / nav_stride, 0, nav_h - 1) * nav_w +
                                std::clamp(px / nav_stride, 0, nav_w - 1);
            ok = (nav_scratch.visit_stamp[static_cast<size_t>(nid)] == reach_stamp);
        } else if (has_air && ground_seeds.empty()) {
            ok = true;
        }
        if (ok) {
            found_enemies.insert(static_cast<int32_t>(cell_owner[idx]));
            cx_sum += static_cast<double>(px);
            cy_sum += static_cast<double>(py);
            reach_cnt++;
        }
    }

    if (reach_cnt == 0) {
        out["error_reason"] = String("unreachable_targets");
        return out;
    }

    float plan_cx = static_cast<float>(cx_sum / static_cast<double>(reach_cnt));
    float plan_cy = static_cast<float>(cy_sum / static_cast<double>(reach_cnt));
    out["valid"] = true;
    out["reachable_cells"] = reach_cnt * step * step;
    out["center_x"] = plan_cx;
    out["center_y"] = plan_cy;

    Array enames;
    for (int32_t eid : found_enemies) {
        auto eit = countries.find(eid);
        if (eit != countries.end()) enames.append(String::utf8(eit->second.name.c_str()));
    }
    out["enemy_names"] = enames;

    std::vector<std::pair<float, uint64_t>> cands;
    for (const UnitData &u : units.dense()) {
        if (u.country_id != country_id || u.domain == 2 || u.garrison_base_id > 0 || u.hp <= 0.0f) continue;
        float dx = u.x - plan_cx;
        float dy = u.y - plan_cy;
        float d2 = dx * dx + dy * dy;
        cands.emplace_back(d2, u.id);
    }
    std::sort(cands.begin(), cands.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    PackedInt64Array ids;
    ids.resize(static_cast<int64_t>(cands.size()));
    for (size_t i = 0; i < cands.size(); ++i) {
        ids.set(static_cast<int64_t>(i), static_cast<int64_t>(cands[i].second));
    }
    out["nearby_unit_ids"] = ids;
    out["total_available"] = static_cast<int32_t>(cands.size());
    return out;
}

void PixelWarSim::cmd_clear_lasso_orders(int32_t country_id) {
    for (auto it = lasso_orders.begin(); it != lasso_orders.end();) {
        if (it->second.country_id == country_id) it = lasso_orders.erase(it);
        else ++it;
    }
    for (UnitData &u : units.dense()) {
        if (u.country_id == country_id) u.lasso_order_id = 0;
    }
}

bool PixelWarSim::cmd_move_unit(int32_t country_id, int64_t unit_id, float tx, float ty) {
    if (unit_id <= 0 || !std::isfinite(tx) || !std::isfinite(ty)) return false;
    UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_id));
    if (!up || up->country_id != country_id ||
        up->garrison_base_id > 0 || up->embarked_ship_id > 0 || up->hp <= 0.0f) return false;
    UnitData &u = *up;
    u.net_priority_until_tick = sim_tick + 24ULL;
    const float sc = grid_scale_factor();
    const float raw_tx = wrap_x(tx);
    const float raw_ty = clamp_y(ty);

    // Intuitive RMB Amphibious Disembark: clicking land near coast with a loaded transport ship!
    if (u.domain == 2 && u.cached_is_transport && count_ship_cargo(u.id) > 0 &&
        !is_water_cell(static_cast<int32_t>(std::round(raw_tx)), static_cast<int32_t>(std::round(raw_ty)))) {
        if (cmd_disembark_ship(country_id, static_cast<int64_t>(u.id), raw_tx, raw_ty)) {
            return true;
        }
    }

    float dest_x = raw_tx;
    float dest_y = raw_ty;
    std::vector<Vector2> wps;

    if (u.domain == 0) {
        flush_nav_grid_updates();
        int32_t move_nav_cid = country_id;
        if (u.expeditionary_host_id > 0 && u.expeditionary_mode == 1 &&
            can_land_unit_enter_country(u.expeditionary_host_id, country_id)) {
            move_nav_cid = u.expeditionary_host_id;
        }
        int32_t blocked_cid = 0;
        Vector2 cand = clamp_move_to_allowed_border(move_nav_cid, u.x, u.y, raw_tx, raw_ty, &blocked_cid);
        if (blocked_cid > 0 && is_human_controlled(country_id)) {
            std::string bname = countries.count(blocked_cid) ? countries[blocked_cid].name : "";
            push_event("border_blocked",
                       bname.empty() ? "Нет права прохода — войска выдвинуты к границе"
                                     : ("Нет права прохода через территорию страны " + bname + " — войска выдвинуты к границе"),
                       cand.x, cand.y, country_id, blocked_cid);
        }
        NavClass ncls = get_unit_nav_class(u.type_id);
        LandPathResult lpr = compute_land_path_ex(move_nav_cid, ncls, u.x, u.y, cand.x, cand.y, 28000, 0);
        if (!lpr.reached_goal && (cand.x != raw_tx || cand.y != raw_ty)) {
            // cand may have snapped to the far shore across water/border -> search directly toward raw_tx, raw_ty!
            LandPathResult lpr_raw = compute_land_path_ex(move_nav_cid, ncls, u.x, u.y, raw_tx, raw_ty, 28000, 0);
            if (lpr_raw.resolved_goal.distance_to(Vector2(raw_tx, raw_ty)) <
                lpr.resolved_goal.distance_to(Vector2(raw_tx, raw_ty))) {
                lpr = std::move(lpr_raw);
            }
        }
        if (lpr.reached_goal || lpr.unreachable_clamped) {
            dest_x = lpr.resolved_goal.x;
            dest_y = lpr.resolved_goal.y;
        } else {
            dest_x = cand.x;
            dest_y = cand.y;
        }
        wps = std::move(lpr.waypoints);
    } else if (u.domain == 2) {
        flush_nav_grid_updates();
        LandPathResult npr = compute_naval_path_ex(u.x, u.y, raw_tx, raw_ty, 24000);
        dest_x = npr.resolved_goal.x;
        dest_y = npr.resolved_goal.y;
        wps = std::move(npr.waypoints);
        if (u.trade_route_id > 0) {
            cmd_cancel_trade_route(country_id, u.trade_route_id);
        }
        u.naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
        u.escort_target_id = 0;
    } else if (u.domain == 1) {
        uint8_t def_m = (u.type_id == "fighter")
            ? static_cast<uint8_t>(AirMission::SUPERIORITY)
            : static_cast<uint8_t>(AirMission::CAS);
        if (u.air_mission == static_cast<uint8_t>(AirMission::STANDBY) ||
            u.air_mission == static_cast<uint8_t>(AirMission::RTB)) {
            u.air_mission = def_m;
            u.air_prev_mission = def_m;
        }
    }

    // Explicit player RMB immediately overrides combat lock & clears ALL stale routes/lasso/base bindings!
    bool was_fighting = (u.in_combat || u.target_unit_id > 0 ||
                         u.combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT) ||
                         u.combat_state == static_cast<uint8_t>(UnitCombatState::HOLDING_COMBAT));
    u.lasso_order_id = 0;
    u.heading_to_base_id = 0;
    u.heading_to_ship_id = 0;
    u.hold_position = false;
    u.tactical_cooldown = 0;
    assign_unit_nav_path(u, wps, dest_x, dest_y, raw_tx, raw_ty);
    if (was_fighting) {
        u.disengage_ticks = 30;
        u.combat_state = static_cast<uint8_t>(UnitCombatState::DISENGAGING);
    } else if (std::hypot(dest_x - u.x, dest_y - u.y) > 0.75f * sc) {
        u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
    } else {
        u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
    }
    prune_abandoned_human_lassos(country_id);
    return true;
}

int32_t PixelWarSim::cmd_move_units_group(int32_t country_id, const PackedInt64Array &unit_ids, float tx, float ty) {
    if (unit_ids.is_empty() || !std::isfinite(tx) || !std::isfinite(ty)) return 0;
    const float sc = grid_scale_factor();
    const float raw_tx = wrap_x(tx);
    const float raw_ty = clamp_y(ty);

    // Deduplicate & atomically collect all valid owned, alive, non-garrisoned units
    std::vector<UnitData *> land_units;
    std::vector<UnitData *> non_land_units;
    land_units.reserve(static_cast<size_t>(unit_ids.size()));
    std::unordered_set<uint64_t> seen_ids;
    seen_ids.reserve(static_cast<size_t>(unit_ids.size()) * 2 + 1);

    for (int i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] <= 0) continue;
        uint64_t uid = static_cast<uint64_t>(unit_ids[i]);
        if (UnitData *prio_u = units.find_ptr(uid)) {
            if (prio_u->country_id == country_id) prio_u->net_priority_until_tick = sim_tick + 24ULL;
        }
        if (!seen_ids.insert(uid).second) continue;
        UnitData *up = units.find_ptr(uid);
        if (!up || up->country_id != country_id ||
            up->garrison_base_id > 0 || up->embarked_ship_id > 0 || up->hp <= 0.0f) continue;
        if (up->domain == 0) land_units.push_back(up);
        else non_land_units.push_back(up);
    }
    if (land_units.empty() && non_land_units.empty()) return 0;

    int32_t moved = 0;
    auto finalize_unit_order = [&](UnitData *u, const std::vector<Vector2> &wps,
                                   float slot_x, float slot_y, float goal_x, float goal_y) {
        bool was_fighting = (u->in_combat || u->target_unit_id > 0 ||
                             u->combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT) ||
                             u->combat_state == static_cast<uint8_t>(UnitCombatState::HOLDING_COMBAT));
        u->lasso_order_id = 0;
        u->heading_to_base_id = 0;
        u->heading_to_ship_id = 0;
        u->hold_position = false;
        u->tactical_cooldown = 0;
        assign_unit_nav_path(*u, wps, slot_x, slot_y, goal_x, goal_y);
        if (was_fighting) {
            u->disengage_ticks = 30;
            u->combat_state = static_cast<uint8_t>(UnitCombatState::DISENGAGING);
        } else if (std::hypot(slot_x - u->x, slot_y - u->y) > 0.75f * sc) {
            u->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        } else {
            u->combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
        }
        moved++;
    };

    // 1) Air & Naval units: Air gets active mission + spiral patrol, Naval gets real Naval A* pathfinding!
    if (!non_land_units.empty()) {
        flush_nav_grid_updates();
        const float n_step = 2.6f * sc;
        const bool click_is_land = !is_water_cell(static_cast<int32_t>(std::round(raw_tx)), static_cast<int32_t>(std::round(raw_ty)));
        for (size_t i = 0; i < non_land_units.size(); ++i) {
            UnitData *u = non_land_units[i];
            float ang = static_cast<float>(i) * 2.3999632f;
            float rad = (i == 0) ? 0.0f : (n_step * std::sqrt(static_cast<float>(i)) * 0.65f);
            float fx = std::clamp(raw_tx + std::cos(ang) * rad, 1.0f, static_cast<float>(grid_w - 2));
            float fy = std::clamp(raw_ty + std::sin(ang) * rad, 1.0f, static_cast<float>(grid_h - 2));
            if (u->domain == 2) {
                if (click_is_land && u->cached_is_transport && count_ship_cargo(u->id) > 0) {
                    if (cmd_disembark_ship(country_id, static_cast<int64_t>(u->id), raw_tx, raw_ty)) {
                        moved++;
                        continue;
                    }
                }
                if (u->trade_route_id > 0) cmd_cancel_trade_route(country_id, u->trade_route_id);
                u->naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
                u->escort_target_id = 0;
                if (!is_water_cell(static_cast<int32_t>(std::round(fx)), static_cast<int32_t>(std::round(fy)))) {
                    Vector2 nw = find_nearest_water_cell(raw_tx, raw_ty, 120.0f);
                    if (nw.x >= 0.0f) { fx = nw.x; fy = nw.y; }
                }
                LandPathResult npr = compute_naval_path_ex(u->x, u->y, fx, fy, 18000);
                finalize_unit_order(u, npr.waypoints, npr.resolved_goal.x, npr.resolved_goal.y, npr.resolved_goal.x, npr.resolved_goal.y);
            } else {
                uint8_t def_m = (u->type_id == "fighter")
                    ? static_cast<uint8_t>(AirMission::SUPERIORITY)
                    : static_cast<uint8_t>(AirMission::CAS);
                if (u->air_mission == static_cast<uint8_t>(AirMission::STANDBY) ||
                    u->air_mission == static_cast<uint8_t>(AirMission::RTB)) {
                    u->air_mission = def_m;
                    u->air_prev_mission = def_m;
                }
                finalize_unit_order(u, {}, fx, fy, raw_tx, raw_ty);
            }
        }
    }

    // 2) Land units: Goal-Centric Multi-Source Dijkstra + Compact Connected BFS Slots + Zero-Crossing Assignment
    if (!land_units.empty()) {
        flush_nav_grid_updates();

        int32_t move_nav_cid = country_id;
        int32_t shared_exped_host = -1;
        for (const UnitData *u : land_units) {
            if (u->expeditionary_host_id > 0 && u->expeditionary_mode == 1) {
                if (shared_exped_host < 0) shared_exped_host = u->expeditionary_host_id;
                else if (shared_exped_host != u->expeditionary_host_id) { shared_exped_host = 0; break; }
            } else {
                shared_exped_host = 0;
                break;
            }
        }
        if (shared_exped_host > 0 && can_land_unit_enter_country(shared_exped_host, country_id)) {
            move_nav_cid = shared_exped_host;
        }

        int32_t blocked_cid = 0;
        const size_t raw_idx = static_cast<size_t>(static_cast<int32_t>(raw_ty)) * static_cast<size_t>(grid_w) +
                               static_cast<size_t>(static_cast<int32_t>(raw_tx));
        const uint16_t raw_own = cell_owner[raw_idx];
        if (raw_own > 0 && !can_land_unit_enter_country(move_nav_cid, static_cast<int32_t>(raw_own))) {
            blocked_cid = static_cast<int32_t>(raw_own);
        }

        Vector2 initial_goal(raw_tx, raw_ty);
        if (!is_land_cell_steppable(move_nav_cid, static_cast<int32_t>(std::round(raw_tx)),
                                    static_cast<int32_t>(std::round(raw_ty)))) {
            Vector2 near_ok = find_nearest_allowed_land_cell(move_nav_cid, raw_tx, raw_ty, 420.0f);
            if (near_ok.x >= 0.0f) initial_goal = near_ok;
        }
        if (blocked_cid > 0 && is_human_controlled(country_id)) {
            std::string bname = countries.count(blocked_cid) ? countries[blocked_cid].name : "";
            push_event("border_blocked",
                       bname.empty() ? "Нет права прохода — войска выдвинуты к границе"
                                     : ("Нет права прохода через территорию страны " + bname + " — войска выдвинуты к границе"),
                       initial_goal.x, initial_goal.y, country_id, blocked_cid);
        }

        // Spatial zero-crossing matching between a set of units and compact BFS slots around anchor
        auto match_units_to_slots = [](const std::vector<UnitData *> &u_list,
                                       const std::vector<Vector2> &slots,
                                       const Vector2 &anchor) -> std::vector<Vector2> {
            const size_t n = u_list.size();
            std::vector<Vector2> assigned_slots(n, anchor);
            if (n == 0) return assigned_slots;
            if (n == 1) { assigned_slots[0] = slots[0]; return assigned_slots; }

            double cx_s = 0.0, cy_s = 0.0;
            for (const UnitData *u : u_list) { cx_s += u->x; cy_s += u->y; }
            const float cx = static_cast<float>(cx_s / static_cast<double>(n));
            const float cy = static_cast<float>(cy_s / static_cast<double>(n));
            float max_rad = 0.0f;
            for (const UnitData *u : u_list) {
                max_rad = std::max(max_rad, std::hypot(u->x - cx, u->y - cy));
            }

            const float mdx = anchor.x - cx;
            const float mdy = anchor.y - cy;
            const float mlen = std::hypot(mdx, mdy);

            if (mlen > std::max(10.0f, max_rad * 0.72f)) {
                // Marching from outside group radius -> front-to-back bands + left-to-right within each band!
                const float fwd_x = mdx / mlen;
                const float fwd_y = mdy / mlen;
                const float right_x = -fwd_y;
                const float right_y = fwd_x;

                std::vector<size_t> u_idx(n), s_idx(n);
                for (size_t i = 0; i < n; ++i) { u_idx[i] = i; s_idx[i] = i; }

                auto u_fwd = [&](size_t i) -> float {
                    return (u_list[i]->x - anchor.x) * fwd_x + (u_list[i]->y - anchor.y) * fwd_y;
                };
                auto u_lat = [&](size_t i) -> float {
                    return (u_list[i]->x - anchor.x) * right_x + (u_list[i]->y - anchor.y) * right_y;
                };
                auto s_fwd = [&](size_t i) -> float {
                    return (slots[i].x - anchor.x) * fwd_x + (slots[i].y - anchor.y) * fwd_y;
                };
                auto s_lat = [&](size_t i) -> float {
                    return (slots[i].x - anchor.x) * right_x + (slots[i].y - anchor.y) * right_y;
                };

                // Front-most units (closest to anchor -> largest dot along fwd) get front-most slots past anchor!
                std::sort(u_idx.begin(), u_idx.end(), [&](size_t a, size_t b) { return u_fwd(a) > u_fwd(b); });
                std::sort(s_idx.begin(), s_idx.end(), [&](size_t a, size_t b) { return s_fwd(a) > s_fwd(b); });

                const size_t band_w = std::max<size_t>(1, static_cast<size_t>(std::round(std::sqrt(static_cast<double>(n)))));
                for (size_t b0 = 0; b0 < n; b0 += band_w) {
                    const size_t b1 = std::min(n, b0 + band_w);
                    std::sort(u_idx.begin() + static_cast<ptrdiff_t>(b0), u_idx.begin() + static_cast<ptrdiff_t>(b1),
                              [&](size_t a, size_t b) { return u_lat(a) < u_lat(b); });
                    std::sort(s_idx.begin() + static_cast<ptrdiff_t>(b0), s_idx.begin() + static_cast<ptrdiff_t>(b1),
                              [&](size_t a, size_t b) { return s_lat(a) < s_lat(b); });
                }
                for (size_t k = 0; k < n; ++k) {
                    assigned_slots[u_idx[k]] = slots[s_idx[k]];
                }
            } else {
                // Anchor inside group spread OR split group converging from multiple sides -> nearest-slot greedy!
                std::vector<size_t> u_idx(n);
                for (size_t i = 0; i < n; ++i) u_idx[i] = i;
                std::sort(u_idx.begin(), u_idx.end(), [&](size_t a, size_t b) {
                    float da = (u_list[a]->x - anchor.x) * (u_list[a]->x - anchor.x) +
                               (u_list[a]->y - anchor.y) * (u_list[a]->y - anchor.y);
                    float db = (u_list[b]->x - anchor.x) * (u_list[b]->x - anchor.x) +
                               (u_list[b]->y - anchor.y) * (u_list[b]->y - anchor.y);
                    return da < db;
                });
                std::vector<uint8_t> used(slots.size(), 0u);
                for (size_t idx_u : u_idx) {
                    const UnitData *u = u_list[idx_u];
                    float best_d2 = 1e30f;
                    size_t best_s = 0;
                    for (size_t si = 0; si < slots.size(); ++si) {
                        if (used[si]) continue;
                        float dx = slots[si].x - u->x;
                        float dy = slots[si].y - u->y;
                        float d2 = dx * dx + dy * dy;
                        if (d2 < best_d2) { best_d2 = d2; best_s = si; }
                    }
                    used[best_s] = 1u;
                    assigned_slots[idx_u] = slots[best_s];
                }
            }
            return assigned_slots;
        };

        // Shared Goal-Centric Multi-Source Dijkstra for ONE NavClass toward anchor_goal!
        // Expands ONCE outward from anchor_goal until ALL unit start cells (even on opposite sides of a wall!) are reached.
        auto compute_shared_paths_for_class = [&](NavClass cls, const Vector2 &anchor_goal,
                                                  const std::vector<UnitData *> &cls_units,
                                                  std::unordered_map<uint64_t, std::vector<Vector2>> &out_paths) {
            if (cls_units.empty() || nav_w <= 0 || nav_h <= 0) return;

            std::vector<UnitData *> need_wave;
            need_wave.reserve(cls_units.size());
            for (UnitData *u : cls_units) {
                float d = std::hypot(anchor_goal.x - u->x, anchor_goal.y - u->y);
                if (d <= 360.0f && has_clear_land_los(move_nav_cid, cls, u->x, u->y, anchor_goal.x, anchor_goal.y, true, 0)) {
                    out_paths[u->id] = {anchor_goal};
                } else {
                    need_wave.push_back(u);
                }
            }
            if (need_wave.empty()) return;

            // Small-group shortcut (<= 4 units): heuristic A* is 5-10x faster than undirected 360-deg Dijkstra!
            if (need_wave.size() <= 4) {
                for (UnitData *u : need_wave) {
                    LandPathResult lpr = compute_land_path_ex(move_nav_cid, cls, u->x, u->y, anchor_goal.x, anchor_goal.y, 28000, 0);
                    if (lpr.reached_goal) {
                        out_paths[u->id] = std::move(lpr.waypoints);
                    }
                }
                return;
            }

            const int32_t ntotal = nav_w * nav_h;
            nav_scratch.ensure_size(ntotal);
            const uint32_t st = nav_scratch.next_stamp();

            auto eval_cached_w = [&](int32_t gx, int32_t gy, float &cost, Vector2 &wpt) -> bool {
                const int32_t nid = gy * nav_w + gx;
                const size_t u_nid = static_cast<size_t>(nid);
                if (nav_scratch.eval_stamp[u_nid] == st) {
                    if (!nav_scratch.eval_ok[u_nid]) return false;
                    cost = nav_scratch.eval_cost[u_nid];
                    wpt = nav_scratch.eval_wpt[u_nid];
                    return true;
                }
                nav_scratch.eval_stamp[u_nid] = st;
                bool ok = nav_cell_eval(move_nav_cid, cls, gx, gy, cost, wpt, 0);
                nav_scratch.eval_ok[u_nid] = ok ? 1u : 0u;
                if (ok) {
                    nav_scratch.eval_cost[u_nid] = cost;
                    nav_scratch.eval_wpt[u_nid] = wpt;
                }
                return ok;
            };

            // Collect unique nav cells occupied by units needing routes (for instant early exit!)
            std::unordered_set<int32_t> pending_starts;
            pending_starts.reserve(need_wave.size() * 2 + 1);
            for (const UnitData *u : need_wave) {
                int32_t ux = std::clamp(static_cast<int32_t>(u->x) / nav_stride, 0, nav_w - 1);
                int32_t uy = std::clamp(static_cast<int32_t>(u->y) / nav_stride, 0, nav_h - 1);
                pending_starts.insert(uy * nav_w + ux);
            }

            const int32_t ggx = std::clamp(static_cast<int32_t>(anchor_goal.x) / nav_stride, 0, nav_w - 1);
            const int32_t ggy = std::clamp(static_cast<int32_t>(anchor_goal.y) / nav_stride, 0, nav_h - 1);

            // Compute adaptive detour bounding box around anchor_goal + all waiting starts
            int32_t bb_x0 = ggx, bb_x1 = ggx, bb_y0 = ggy, bb_y1 = ggy;
            for (const UnitData *u : need_wave) {
                int32_t ux = std::clamp(static_cast<int32_t>(u->x) / nav_stride, 0, nav_w - 1);
                int32_t uy = std::clamp(static_cast<int32_t>(u->y) / nav_stride, 0, nav_h - 1);
                bb_x0 = std::min(bb_x0, ux); bb_x1 = std::max(bb_x1, ux);
                bb_y0 = std::min(bb_y0, uy); bb_y1 = std::max(bb_y1, uy);
            }
            const int32_t span = std::max(bb_x1 - bb_x0, bb_y1 - bb_y0);
            const int32_t pad_bb = std::clamp(span + 44, 48, 128);
            const int32_t min_gx = std::max(0, bb_x0 - pad_bb);
            const int32_t max_gx = std::min(nav_w - 1, bb_x1 + pad_bb);
            const int32_t min_gy = std::max(0, bb_y0 - pad_bb);
            const int32_t max_gy = std::min(nav_h - 1, bb_y1 + pad_bb);

            auto seed_goal = [&](int32_t gx, int32_t gy, bool force_seed) {
                if (gx < 0 || gx >= nav_w || gy < 0 || gy >= nav_h) return;
                float cdummy = 1.0f;
                Vector2 wpt;
                if (!eval_cached_w(gx, gy, cdummy, wpt)) return;
                if (!force_seed && !has_clear_land_los(country_id, cls, anchor_goal.x, anchor_goal.y, wpt.x, wpt.y, false, 0)) return;
                int32_t nid = gy * nav_w + gx;
                float g0 = std::hypot(wpt.x - anchor_goal.x, wpt.y - anchor_goal.y) / static_cast<float>(nav_stride);
                if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st || g0 < nav_scratch.g_score[static_cast<size_t>(nid)]) {
                    nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
                    nav_scratch.g_score[static_cast<size_t>(nid)] = g0;
                    nav_scratch.came_from[static_cast<size_t>(nid)] = -1;
                    nav_scratch.heap_push(g0, nid);
                }
            };

            seed_goal(ggx, ggy, false);
            for (int32_t dy = -1; dy <= 1; ++dy) {
                for (int32_t dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    seed_goal(ggx + dx, ggy + dy, false);
                }
            }
            if (nav_scratch.heap.empty()) seed_goal(ggx, ggy, true);
            if (nav_scratch.heap.empty()) return;

            static constexpr int32_t kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
            static constexpr int32_t kDy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
            static constexpr float kStep[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

            int32_t expanded = 0;
            const int32_t max_wave = 32000;
            while (!nav_scratch.heap.empty() && expanded < max_wave && !pending_starts.empty()) {
                NavHeapNode top = nav_scratch.heap_pop();
                const int32_t cur = top.id;
                if (nav_scratch.closed_stamp[static_cast<size_t>(cur)] == st) continue;
                nav_scratch.closed_stamp[static_cast<size_t>(cur)] = st;
                expanded++;

                pending_starts.erase(cur);
                if (pending_starts.empty()) break;

                const int32_t cx = cur % nav_w;
                const int32_t cy = cur / nav_w;
                float cur_cost_dummy = 1.0f;
                Vector2 cur_wpt;
                if (!eval_cached_w(cx, cy, cur_cost_dummy, cur_wpt)) continue;

                const float cur_g = nav_scratch.g_score[static_cast<size_t>(cur)];
                bool ortho_ok[4] = {false, false, false, false};

                for (int d = 0; d < 8; ++d) {
                    const int32_t nx = cx + kDx[d];
                    const int32_t ny = cy + kDy[d];
                    if (nx < min_gx || nx > max_gx || ny < min_gy || ny > max_gy) continue;

                    if (d == 4 && (!ortho_ok[0] || !ortho_ok[2])) continue;
                    if (d == 5 && (!ortho_ok[1] || !ortho_ok[2])) continue;
                    if (d == 6 && (!ortho_ok[0] || !ortho_ok[3])) continue;
                    if (d == 7 && (!ortho_ok[1] || !ortho_ok[3])) continue;

                    const int32_t nid = ny * nav_w + nx;
                    if (nav_scratch.closed_stamp[static_cast<size_t>(nid)] == st) {
                        if (d < 4) ortho_ok[d] = true;
                        continue;
                    }

                    float nb_cost = 1.0f;
                    Vector2 nb_wpt;
                    if (!eval_cached_w(nx, ny, nb_cost, nb_wpt)) continue;
                    if (!nav_edge_passable(country_id, cls, cx, cy, cur_wpt, nx, ny, nb_wpt, 0)) continue;

                    if (d < 4) ortho_ok[d] = true;

                    const float ng = cur_g + kStep[d] * nb_cost;
                    if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st || ng < nav_scratch.g_score[static_cast<size_t>(nid)]) {
                        nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
                        nav_scratch.g_score[static_cast<size_t>(nid)] = ng;
                        nav_scratch.came_from[static_cast<size_t>(nid)] = cur;
                        nav_scratch.heap_push(ng, nid);
                    }
                }
            }

            // Reconstruct & smooth paths from the single Dijkstra tree, caching smoothed legs per entry nav cell!
            std::unordered_map<int32_t, std::vector<Vector2>> cached_entry_paths;
            cached_entry_paths.reserve(need_wave.size());

            for (UnitData *u : need_wave) {
                const int32_t ux = std::clamp(static_cast<int32_t>(u->x) / nav_stride, 0, nav_w - 1);
                const int32_t uy = std::clamp(static_cast<int32_t>(u->y) / nav_stride, 0, nav_h - 1);

                // Pick best reached entry cell among (ux, uy) and its 8 immediate LOS-visible neighbors
                int32_t best_entry = -1;
                float best_total = 1e30f;
                Vector2 best_entry_wpt;
                for (int32_t dy = -1; dy <= 1; ++dy) {
                    for (int32_t dx = -1; dx <= 1; ++dx) {
                        int32_t gx = ux + dx, gy = uy + dy;
                        if (gx < 0 || gx >= nav_w || gy < 0 || gy >= nav_h) continue;
                        int32_t nid = gy * nav_w + gx;
                        if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st) continue;
                        float cdummy = 1.0f;
                        Vector2 wpt;
                        if (!eval_cached_w(gx, gy, cdummy, wpt)) continue;
                        if (!has_clear_land_los(move_nav_cid, cls, u->x, u->y, wpt.x, wpt.y, false, 0)) continue;
                        float tot = nav_scratch.g_score[static_cast<size_t>(nid)] +
                                    std::hypot(wpt.x - u->x, wpt.y - u->y) / static_cast<float>(nav_stride);
                        if (tot < best_total) {
                            best_total = tot;
                            best_entry = nid;
                            best_entry_wpt = wpt;
                        }
                    }
                }
                if (best_entry < 0) continue; // Truly disconnected or outside wave budget

                auto cit = cached_entry_paths.find(best_entry);
                if (cit != cached_entry_paths.end()) {
                    out_paths[u->id] = cit->second;
                    continue;
                }

                // came_from walks strictly from best_entry -> ... -> anchor_goal (forward order!)
                nav_scratch.tmp_pts.clear();
                int32_t walk = best_entry;
                int32_t guard = 0;
                while (walk >= 0 && guard++ < 8192) {
                    float cdummy = 1.0f;
                    Vector2 wpt;
                    if (eval_cached_w(walk % nav_w, walk / nav_w, cdummy, wpt)) {
                        nav_scratch.tmp_pts.push_back(wpt);
                    }
                    walk = nav_scratch.came_from[static_cast<size_t>(walk)];
                }
                if (nav_scratch.tmp_pts.empty() || nav_scratch.tmp_pts.back().distance_to(anchor_goal) > 0.5f) {
                    nav_scratch.tmp_pts.push_back(anchor_goal);
                }
                std::vector<Vector2> smooth;
                smooth_waypoints_los(move_nav_cid, cls, best_entry_wpt.x, best_entry_wpt.y, nav_scratch.tmp_pts, smooth, 0);
                if (smooth.empty()) smooth.push_back(anchor_goal);
                cached_entry_paths[best_entry] = smooth;
                out_paths[u->id] = std::move(smooth);
            }
        };

        // Helper: assign a reached subset of units cleanly into compact connected slots around anchor_goal
        auto dispatch_reached_group = [&](const Vector2 &anchor_goal,
                                          const std::vector<UnitData *> &reached_list,
                                          const std::unordered_map<uint64_t, std::vector<Vector2>> &paths_map) {
            if (reached_list.empty()) return;
            std::vector<Vector2> slots = generate_compact_arrival_slots(move_nav_cid, NavClass::INFANTRY,
                                                                        anchor_goal.x, anchor_goal.y,
                                                                        reached_list.size());
            std::vector<Vector2> unit_slots = match_units_to_slots(reached_list, slots, anchor_goal);

            for (size_t i = 0; i < reached_list.size(); ++i) {
                UnitData *u = reached_list[i];
                const Vector2 &slot = unit_slots[i];
                const NavClass cls = get_unit_nav_class(u->type_id);

                if (has_clear_land_los(move_nav_cid, cls, u->x, u->y, slot.x, slot.y, true, 0)) {
                    finalize_unit_order(u, {slot}, slot.x, slot.y, anchor_goal.x, anchor_goal.y);
                    continue;
                }

                auto pit = paths_map.find(u->id);
                std::vector<Vector2> wps;
                if (pit != paths_map.end() && !pit->second.empty()) {
                    wps = pit->second;
                    // Smooth final transition into unit's personal compact slot (avoid detouring past slot to anchor!)
                    while (wps.size() >= 2 &&
                           has_clear_land_los(move_nav_cid, cls, wps[wps.size() - 2].x, wps[wps.size() - 2].y,
                                              slot.x, slot.y, true, 0)) {
                        wps.pop_back();
                    }
                    if (!wps.empty() && wps.back().distance_to(slot) <= 0.8f) {
                        wps.back() = slot;
                    } else if (wps.size() == 1 && has_clear_land_los(move_nav_cid, cls, u->x, u->y, slot.x, slot.y, true, 0)) {
                        wps[0] = slot;
                    } else {
                        wps.push_back(slot);
                    }
                } else {
                    wps.push_back(slot);
                }
                finalize_unit_order(u, wps, slot.x, slot.y, anchor_goal.x, anchor_goal.y);
            }
        };

        // Pass 1: route all land units toward initial_goal via at most 2 Goal-Centric Dijkstra waves (INF + ARM)
        std::vector<UnitData *> inf_sub, arm_sub;
        for (UnitData *u : land_units) {
            if (get_unit_nav_class(u->type_id) == NavClass::INFANTRY) inf_sub.push_back(u);
            else arm_sub.push_back(u);
        }
        std::unordered_map<uint64_t, std::vector<Vector2>> paths_pass1;
        paths_pass1.reserve(land_units.size());
        compute_shared_paths_for_class(NavClass::INFANTRY, initial_goal, inf_sub, paths_pass1);
        compute_shared_paths_for_class(NavClass::ARMOR, initial_goal, arm_sub, paths_pass1);

        std::vector<UnitData *> reached_p1;
        std::vector<UnitData *> remaining;
        reached_p1.reserve(land_units.size());
        for (UnitData *u : land_units) {
            if (paths_pass1.count(u->id)) reached_p1.push_back(u);
            else remaining.push_back(u);
        }
        dispatch_reached_group(initial_goal, reached_p1, paths_pass1);

        // Pass 2+: handle disconnected components / unreachable goal across water or sealed neutral borders!
        int32_t comp_guard = 0;
        while (!remaining.empty() && comp_guard++ < 4) {
            // Pick representative closest to clicked raw_tx, raw_ty
            UnitData *rep = remaining[0];
            float best_rd2 = 1e30f;
            for (UnitData *u : remaining) {
                float d2 = (u->x - raw_tx) * (u->x - raw_tx) + (u->y - raw_ty) * (u->y - raw_ty);
                if (d2 < best_rd2) { best_rd2 = d2; rep = u; }
            }
            const NavClass rep_cls = get_unit_nav_class(rep->type_id);
            LandPathResult rep_res = compute_land_path_ex(move_nav_cid, rep_cls, rep->x, rep->y, raw_tx, raw_ty, 28000, 0);
            const Vector2 comp_goal = rep_res.resolved_goal;

            std::vector<UnitData *> r_inf, r_arm;
            for (UnitData *u : remaining) {
                if (get_unit_nav_class(u->type_id) == NavClass::INFANTRY) r_inf.push_back(u);
                else r_arm.push_back(u);
            }
            std::unordered_map<uint64_t, std::vector<Vector2>> comp_paths;
            comp_paths.reserve(remaining.size());
            compute_shared_paths_for_class(NavClass::INFANTRY, comp_goal, r_inf, comp_paths);
            compute_shared_paths_for_class(NavClass::ARMOR, comp_goal, r_arm, comp_paths);

            std::vector<UnitData *> comp_reached;
            std::vector<UnitData *> still_rem;
            for (UnitData *u : remaining) {
                if (comp_paths.count(u->id)) comp_reached.push_back(u);
                else still_rem.push_back(u);
            }
            if (comp_reached.empty()) {
                // Representative is isolated on a tiny pocket -> assign directly and move on
                finalize_unit_order(rep, rep_res.waypoints, comp_goal.x, comp_goal.y, comp_goal.x, comp_goal.y);
                still_rem.clear();
                for (UnitData *u : remaining) {
                    if (u != rep) still_rem.push_back(u);
                }
            } else {
                dispatch_reached_group(comp_goal, comp_reached, comp_paths);
            }
            remaining = std::move(still_rem);
        }

        // Any extreme multi-island leftovers: individual A* fallback
        for (UnitData *u : remaining) {
            LandPathResult lpr = compute_land_path_ex(country_id, get_unit_nav_class(u->type_id),
                                                      u->x, u->y, raw_tx, raw_ty, 16000, 0);
            finalize_unit_order(u, lpr.waypoints, lpr.resolved_goal.x, lpr.resolved_goal.y,
                                lpr.resolved_goal.x, lpr.resolved_goal.y);
        }
    }

    prune_abandoned_human_lassos(country_id);
    return moved;
}

int32_t PixelWarSim::cmd_stop_units(int32_t country_id, const PackedInt64Array &unit_ids) {
    int32_t stopped = 0;
    for (int i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] <= 0) continue;
        UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_ids[i]));
        if (!up || up->country_id != country_id) continue;
        UnitData &u = *up;
        u.net_priority_until_tick = sim_tick + 24ULL;
        u.target_x = u.x;
        u.target_y = u.y;
        u.group_goal_x = u.x;
        u.group_goal_y = u.y;
        u.lasso_order_id = 0;
        u.heading_to_base_id = 0;
        u.heading_to_ship_id = 0;
        if (u.domain == 1) {
            u.air_mission = static_cast<uint8_t>(AirMission::STANDBY);
        } else if (u.domain == 2) {
            if (u.trade_route_id > 0) cmd_cancel_trade_route(country_id, u.trade_route_id);
            u.naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
            u.escort_target_id = 0;
        }
        u.path_waypoints.clear();
        u.path_wp_idx = 0;
        u.stuck_ticks = 0;
        u.no_progress_ticks = 0;
        u.reroute_cooldown = 0;
        u.slide_dir = 0;
        u.needs_repath = false;
        u.hold_position = true;
        u.tactical_cooldown = 0;
        u.disengage_ticks = 18;
        u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
        stopped++;
    }
    prune_abandoned_human_lassos(country_id);
    return stopped;
}

uint8_t PixelWarSim::fallout_ticks_to_level(uint16_t ticks) {
    if (ticks == 0) return 0u;
    // Maps 1..660 decay units (10..6600 ticks) cleanly into 1..15 intensity levels
    int32_t lvl = 1 + static_cast<int32_t>(std::min<uint32_t>(ticks, 600u) * 14u / 600u);
    return static_cast<uint8_t>(std::clamp(lvl, 1, 15));
}

void PixelWarSim::recompute_fallout_levels_from_map() {
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    cell_fallout_lvl.assign(total, 0u);
    for (size_t i = 0; i < total; ++i) set_cell_fallout(i, false);
    for (const auto &kv : active_fallout) {
        if (kv.first < total && kv.second > 0) {
            set_cell_fallout(kv.first, true);
            cell_fallout_lvl[kv.first] = fallout_ticks_to_level(kv.second);
        }
    }
}

void PixelWarSim::eval_missile_trajectory(const ActiveMissile &m, float t_in,
                                          float &out_x, float &out_y, float &out_alt,
                                          float &out_ang, uint8_t &out_phase) const {
    const float t = std::clamp(t_in, 0.0f, 1.0f);
    const float dx = wrap_dx(m.sx, m.tx);
    const float dy = m.ty - m.sy;
    out_x = wrap_x(m.sx + dx * t);
    out_y = clamp_y(m.sy + dy * t);

    auto eval_alt = [&](float s) -> float {
        if (!m.strategic) {
            // Tactical short/medium-range asymmetric ballistic parabola
            return m.arc_height * 4.0f * s * (1.0f - s) * (1.08f - 0.16f * s);
        }
        // Strategic ICBM 3-phase trajectory: steep boost -> high exoatmospheric arc -> steep terminal dive
        if (s < 0.22f) {
            float u = s / 0.22f;
            return m.arc_height * (0.76f * (1.0f - (1.0f - u) * (1.0f - u)));
        } else if (s < 0.78f) {
            float u = (s - 0.22f) / 0.56f;
            return m.arc_height * (0.76f + 0.24f * std::sin(u * 3.14159265f));
        } else {
            float u = (s - 0.78f) / 0.22f;
            return m.arc_height * (0.76f * (1.0f - u * u));
        }
    };

    out_alt = std::max(0.0f, eval_alt(t));
    if (!m.strategic) {
        out_phase = (t < 0.25f) ? 0u : ((t < 0.72f) ? 1u : 2u);
    } else {
        out_phase = (t < 0.22f) ? 0u : ((t < 0.78f) ? 1u : 2u);
    }

    const float eps = 0.01f;
    const float t0 = std::max(0.0f, t - eps);
    const float t1 = std::min(1.0f, t + eps);
    const float dt = std::max(1e-4f, t1 - t0);
    const float vx = dx;
    const float vy = dy - (eval_alt(t1) - eval_alt(t0)) / dt;
    out_ang = std::atan2(vy, vx);
}

Dictionary PixelWarSim::get_nuke_launch_preview(int32_t country_id, float tx, float ty, bool strategic) const {
    Dictionary out;
    out["valid"] = false;
    out["reason"] = String::utf8("Нет данных о стране");
    out["missing_tech_id"] = String("");
    const CountryData *cp = get_country_ptr(country_id);
    if (!cp || !cp->alive || !std::isfinite(tx) || !std::isfinite(ty)) return out;
    const CountryData &c = *cp;
    const float sc = grid_scale_factor();

    tx = wrap_x(tx);
    ty = clamp_y(ty);
    const int gx = wrap_ix(static_cast<int>(std::round(tx)));
    const int gy = std::clamp(static_cast<int>(std::round(ty)), 1, grid_h - 2);
    const size_t gidx = static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx);
    const int32_t target_cid = static_cast<int32_t>(cell_owner[gidx]);

    // Select closest valid launch origin: nuclear silo -> military base -> closest owned city -> capital
    float ox = c.cap_x;
    float oy = c.cap_y;
    float best_d2 = 1e30f;
    bool found_silo = false;
    int32_t silos_total = 0;
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id != country_id) continue;
        silos_total += rp->nuclear_silos;
        if (strategic && rp->nuclear_silos > 0) {
            float d2 = wrap_dist_sq(rp->cx, rp->cy, tx, ty);
            if (d2 < best_d2) { best_d2 = d2; ox = rp->cx; oy = rp->cy; found_silo = true; }
        }
    }
    if (!found_silo) {
        for (const auto &bkv : military_bases) {
            const MilitaryBaseData &mb = bkv.second;
            if (mb.owner_id != country_id || mb.build_days_left > 0) continue;
            float d2 = wrap_dist_sq(mb.x, mb.y, tx, ty);
            if (d2 < best_d2) { best_d2 = d2; ox = mb.x; oy = mb.y; }
        }
        for (const RegionData *rp : regions_dense) {
            if (rp->owner_id != country_id) continue;
            float d2 = wrap_dist_sq(rp->cx, rp->cy, tx, ty);
            if (d2 < best_d2) { best_d2 = d2; ox = rp->cx; oy = rp->cy; }
        }
    }

    const float dist = wrap_dist(ox, oy, tx, ty);
    const float max_range = strategic ? 99999.0f : (180.0f * sc);
    const float blast_r = (strategic ? (has_tech(c, "nuc_thermo") ? 21.0f : 16.0f) : 9.5f) * sc;
    const float fallout_r = (strategic ? 28.0f : 14.0f) * sc;
    uint8_t aa_lvl = get_cell_aa(gidx);
    const uint16_t trid_p = cell_region[gidx];
    if (const RegionData *trp = get_region_ptr(trid_p)) {
        aa_lvl = std::max<uint8_t>(aa_lvl, static_cast<uint8_t>(std::min(5, trp->aa_batteries)));
    }
    double intercept_p = (sandbox.enabled && sandbox.disable_abm_intercept)
        ? 0.0
        : (static_cast<double>(aa_lvl) * 0.09);
    if (!(sandbox.enabled && sandbox.disable_abm_intercept) && target_cid > 0 && countries.count(target_cid)) {
        intercept_p += get_tech_bonus(countries.at(target_cid), "abm_intercept");
    }
    intercept_p = std::min(0.65, intercept_p);
    out["origin_x"] = ox;
    out["origin_y"] = oy;
    out["distance"] = dist;
    out["max_range"] = max_range;
    out["blast_radius"] = blast_r;
    out["fallout_radius"] = fallout_r;
    out["intercept_chance"] = intercept_p;
    out["target_country"] = target_cid;
    out["silos_count"] = silos_total;
    out["enriched_uranium"] = c.res_enriched_uranium;
    out["nukes_tactical"] = c.nukes_tactical;
    out["nukes_strategic"] = c.nukes_strategic;

    const bool sb_bypass = (sandbox.enabled && sandbox.bypass_nuke_reqs);
    const bool sb_inf = (sandbox.enabled && sandbox.infinite_nukes);
    if (strategic) {
        if (!sb_bypass && !has_tech(c, "nuc_icbm") && c.nukes_strategic <= 0) {
            out["missing_tech_id"] = String("nuc_icbm");
            out["reason"] = String::utf8("Требуется технология «МБР и ракетные шахты»");
            return out;
        }
        if (!sb_inf && c.nukes_strategic <= 0) {
            if (silos_total <= 0) {
                out["reason"] = String::utf8("Нет готовых МБР: постройте «Ядерная шахта» и дождитесь сборки");
            } else {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "Нет готовых МБР (обогащение урана: %.0f/26)", c.res_enriched_uranium);
                out["reason"] = String::utf8(buf);
            }
            return out;
        }
    } else {
        if (!sb_bypass && !has_tech(c, "nuc_warheads") && c.nukes_tactical <= 0) {
            out["missing_tech_id"] = String("nuc_warheads");
            out["reason"] = String::utf8("Требуется технология «Тактические ядерные боеголовки»");
            return out;
        }
        if (!sb_inf && c.nukes_tactical <= 0) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "Нет готовых такт. зарядов (обогащение урана: %.0f/18)", c.res_enriched_uranium);
            out["reason"] = String::utf8(buf);
            return out;
        }
    }
    if (target_cid == country_id || (target_cid > 0 && are_allies(country_id, target_cid))) {
        out["reason"] = String::utf8("Цель на собственной или союзной территории");
        return out;
    }
    if (!strategic && dist > max_range) {
        out["reason"] = String::utf8("Вне дальности тактического ЯО (используйте МБР)");
        return out;
    }
    out["valid"] = true;
    out["reason"] = String("");
    return out;
}

bool PixelWarSim::cmd_launch_nuke(int32_t country_id, float tx, float ty, bool strategic) {
    auto cit = countries.find(country_id);
    if (cit == countries.end() || !cit->second.alive) return false;
    if (!std::isfinite(tx) || !std::isfinite(ty)) return false;
    CountryData &c = cit->second;

    const float c_tx = wrap_x(tx);
    const float c_ty = clamp_y(ty);
    Dictionary prev = get_nuke_launch_preview(country_id, c_tx, c_ty, strategic);
    if (!static_cast<bool>(prev.get("valid", false))) {
        if (is_human_controlled(country_id)) {
            String rsn = prev.get("reason", String::utf8("Пуск невозможен"));
            push_event("diplo_rejected", std::string("Ядерный пуск отменён: ") + rsn.utf8().get_data(),
                       c_tx, c_ty, country_id, 0);
        }
        return false;
    }

    if (!(sandbox.enabled && sandbox.infinite_nukes)) {
        if (strategic) c.nukes_strategic = std::max(0, c.nukes_strategic - 1);
        else c.nukes_tactical = std::max(0, c.nukes_tactical - 1);
    }

    const float ox = wrap_x(static_cast<float>(prev.get("origin_x", c.cap_x)));
    const float oy = clamp_y(static_cast<float>(prev.get("origin_y", c.cap_y)));
    const int32_t target_cid = static_cast<int32_t>(prev.get("target_country", 0));

    if (target_cid > 0 && target_cid != country_id && !are_at_war(country_id, target_cid)) {
        declare_war_internal(country_id, target_cid, true, "conquest");
    }

    const int gx = wrap_ix(static_cast<int>(std::round(c_tx)));
    const int gy = clamp_iy(static_cast<int>(std::round(c_ty)));
    const size_t gidx = static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx);
    uint8_t aa_lvl = get_cell_aa(gidx);
    // Also check nearby region/base AA umbrella
    const uint16_t trid = cell_region[gidx];
    if (const RegionData *trp = get_region_ptr(trid)) {
        aa_lvl = std::max<uint8_t>(aa_lvl, static_cast<uint8_t>(std::min(5, trp->aa_batteries)));
    }
    double intercept_chance = (sandbox.enabled && sandbox.disable_abm_intercept)
        ? 0.0
        : (static_cast<double>(aa_lvl) * 0.09);
    if (!(sandbox.enabled && sandbox.disable_abm_intercept) && target_cid > 0 && countries.count(target_cid)) {
        intercept_chance += get_tech_bonus(countries[target_cid], "abm_intercept");
    }
    intercept_chance = std::min(0.65, intercept_chance);
    std::uniform_real_distribution<double> u01(0.0, 1.0);
    const bool intercepted = (intercept_chance > 0.001) && (u01(rng) < intercept_chance);

    const float sc = grid_scale_factor();
    const float dist = std::max(8.0f, wrap_dist(ox, oy, c_tx, c_ty));
    ActiveMissile m;
    m.id = next_missile_id++;
    m.attacker_id = country_id;
    m.target_cid = target_cid;
    m.sx = ox;
    m.sy = oy;
    m.tx = c_tx;
    m.ty = c_ty;
    m.strategic = strategic;
    m.will_intercept = intercepted;
    m.intercept_t = strategic ? static_cast<float>(0.82 + u01(rng) * 0.11) : static_cast<float>(0.76 + u01(rng) * 0.14);
    m.arc_height = strategic
        ? std::clamp(dist * 0.42f, 95.0f * sc, 310.0f * sc)
        : std::clamp(dist * 0.28f, 24.0f * sc, 135.0f * sc);
    // Honest tick-based flight duration: Tactical ~28..58 ticks, Strategic ICBM ~55..110 ticks
    const float flight_ticks = strategic
        ? std::clamp(45.0f + dist / (14.0f * sc), 55.0f, 112.0f)
        : std::clamp(22.0f + dist / (11.0f * sc), 26.0f, 58.0f);
    m.speed_per_tick = 1.0f / flight_ticks;
    m.progress = 0.0f;
    eval_missile_trajectory(m, 0.0f, m.cur_x, m.cur_y, m.alt, m.angle, m.phase);
    active_missiles.push_back(m);

    push_event("nuke_launch",
               std::string(strategic ? "Запуск стратегической МБР (" : "Пуск тактического ядерного заряда (") +
               c.name + ")",
               c_tx, c_ty, country_id, target_cid, ox, oy, strategic);
    return true;
}

void PixelWarSim::detonate_nuke_missile(const ActiveMissile &m) {
    CountryData *cp = get_country_ptr(m.attacker_id);
    const std::string atk_name = cp ? cp->name : std::string("Неизвестно");
    const bool thermo = cp && has_tech(*cp, "nuc_thermo");
    const float sc = grid_scale_factor();

    const int gx = std::clamp(static_cast<int>(std::round(m.tx)), 0, grid_w - 1);
    const int gy = std::clamp(static_cast<int>(std::round(m.ty)), 0, grid_h - 1);
    const size_t gidx = static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx);
    const int32_t target_cid = (m.target_cid > 0) ? m.target_cid : static_cast<int32_t>(cell_owner[gidx]);

    const float blast_r = (m.strategic ? (thermo ? 21.0f : 16.0f) : 9.5f) * sc;
    const float blast_r2 = blast_r * blast_r;

    // Prevailing wind direction (mid-latitude westerlies / equatorial easterlies + slight spatial variation)
    const float lat_norm = std::fabs((m.ty / std::max(1.0f, static_cast<float>(grid_h))) - 0.5f) * 2.0f;
    const float wind_base = (lat_norm < 0.28f) ? 3.05f : -0.18f;
    const float wind_angle = wind_base + (hash2d(gx / 8, gy / 8, 913) - 0.5f) * 0.45f;
    const float wx_dir = std::cos(wind_angle);
    const float wy_dir = std::sin(wind_angle);

    // 1. Elliptical Wind-Driven Fallout Zone (Epicenter + Elongated Downwind Plume!)
    const float core_r = blast_r * 0.95f;
    const float plume_len = blast_r * (m.strategic ? 2.65f : 2.05f);
    const float plume_w = blast_r * (m.strategic ? 1.18f : 1.08f);
    const uint16_t max_ticks = static_cast<uint16_t>(m.strategic ? (thermo ? 660 : 540) : 340);

    // Offset ellipse center downwind so epicenter sits near the upwind focus and plume streams downwind
    const bool fallout_disabled = (sandbox.enabled && sandbox.fallout_mode == 2);
    const float semi_a = (core_r + plume_len) * 0.5f;
    const float semi_b = plume_w;
    const float shift = semi_a - core_r;
    const float ecx = m.tx + wx_dir * shift;
    const float ecy = m.ty + wy_dir * shift;
    const int pad = static_cast<int>(std::ceil(semi_a + 2.0f));
    const int x0 = static_cast<int>(std::floor(ecx)) - pad;
    const int x1 = static_cast<int>(std::ceil(ecx)) + pad;
    const int y0 = std::max(0, static_cast<int>(std::floor(ecy)) - pad);
    const int y1 = std::min(grid_h - 1, static_cast<int>(std::ceil(ecy)) + pad);
    const float inv_a = 1.0f / std::max(1.0f, semi_a);
    const float inv_b = 1.0f / std::max(1.0f, semi_b);

    std::unordered_set<int32_t> hit_regions;
    for (int ny = y0; ny <= y1; ++ny) {
        const float dy_e = static_cast<float>(ny) - ecy;
        const float dy_g = static_cast<float>(ny) - m.ty;
        const size_t row = static_cast<size_t>(ny) * static_cast<size_t>(grid_w);
        for (int nx_raw = x0; nx_raw <= x1; ++nx_raw) {
            const float dx_e = static_cast<float>(nx_raw) - ecx;
            const float along = dx_e * wx_dir + dy_e * wy_dir;
            const float cross = -dx_e * wy_dir + dy_e * wx_dir;
            const float norm_e = (along * inv_a) * (along * inv_a) + (cross * inv_b) * (cross * inv_b);
            if (norm_e > 1.0f) continue;

            const float dx_g = static_cast<float>(nx_raw) - m.tx;
            const float dg2 = dx_g * dx_g + dy_g * dy_g;
            const bool in_blast = (dg2 <= blast_r2);
            const int nx = wrap_ix(nx_raw);
            const uint32_t idx = static_cast<uint32_t>(row + static_cast<size_t>(nx));

            if (!fallout_disabled) {
                // Smooth organic edge taper: 100% intensity at ground zero, tapering down to 30% at plume tail
                const float core_w = std::clamp(1.0f - std::sqrt(dg2) / std::max(1.0f, blast_r * 1.15f), 0.0f, 1.0f);
                const float plume_w_f = std::clamp(1.0f - std::sqrt(norm_e), 0.0f, 1.0f);
                const float inten_f = std::clamp(std::max(core_w * 0.95f + 0.05f, plume_w_f * 0.72f + 0.16f), 0.18f, 1.0f);
                const uint16_t cell_t = static_cast<uint16_t>(std::max<int>(40, static_cast<int>(std::round(static_cast<float>(max_ticks) * inten_f))));

                auto fit = active_fallout.find(idx);
                if (fit == active_fallout.end() || cell_t > fit->second) {
                    active_fallout[idx] = cell_t;
                }
                set_cell_fallout(idx, true);
                if (idx < cell_fallout_lvl.size()) {
                    cell_fallout_lvl[idx] = fallout_ticks_to_level(active_fallout[idx]);
                }
            }
            if (in_blast) {
                uint8_t bl = get_cell_bunker(idx);
                if (bl > 0) set_cell_bunker(idx, static_cast<uint8_t>(std::max(0, static_cast<int>(bl) - (m.strategic ? 2 : 1))));
                uint8_t al = get_cell_aa(idx);
                if (al > 0) set_cell_aa(idx, static_cast<uint8_t>(std::max(0, static_cast<int>(al) - 1)));
                if (cell_region[idx] > 0) hit_regions.insert(cell_region[idx]);
            }
            mark_cell_dirty(idx);
        }
    }

    if (!fallout_disabled) {
        FalloutZone fz;
        fz.id = next_fallout_zone_id++;
        fz.x = wrap_x(m.tx);
        fz.y = clamp_y(m.ty);
        fz.wind_angle = wind_angle;
        fz.core_r = core_r;
        fz.plume_len = plume_len;
        fz.plume_w = plume_w;
        fz.ticks_left = max_ticks;
        fz.max_ticks = max_ticks;
        fz.strategic = m.strategic;
        fallout_zones.push_back(fz);
        if (fallout_zones.size() > 64) {
            fallout_zones.erase(fallout_zones.begin());
        }
    }

    // 2. Military Base Damage in Blast Radius
    std::unordered_set<int32_t> blasted_bases;
    for (auto &bkv : military_bases) {
        MilitaryBaseData &mb = bkv.second;
        if (wrap_dist_sq(mb.x, mb.y, m.tx, m.ty) <= blast_r2 * 1.15f) {
            blasted_bases.insert(mb.id);
            mb.fort_level = std::max(0, mb.fort_level - (m.strategic ? 2 : 1));
            mb.aa_level = std::max(0, mb.aa_level - 1);
            mb.supply_stock = std::max(0.0f, mb.supply_stock - (m.strategic ? 65.0f : 35.0f));
            bases_version++;
        }
    }

    // 3. Unit Blast & Thermal Damage (distance falloff + bunker/garrison mitigation + honest cargo loss!)
    std::vector<uint64_t> sunk_transports;
    for (size_t i = 0; i < units.size();) {
        UnitData &u = units.dense()[i];
        if (u.embarked_ship_id > 0) { ++i; continue; }
        float d2 = wrap_dist_sq(u.x, u.y, m.tx, m.ty);
        bool inside = (d2 <= blast_r2);
        if (!inside && u.garrison_base_id > 0 && blasted_bases.count(u.garrison_base_id)) {
            inside = true;
            d2 = 0.0f;
        }
        if (inside) {
            const float dist_frac = std::clamp(std::sqrt(d2) / std::max(1.0f, blast_r), 0.0f, 1.0f);
            const float falloff = 1.0f - dist_frac * 0.65f; // 1.0 at ground zero -> 0.35 at blast edge
            int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
            uint8_t bunk = get_cell_bunker(static_cast<size_t>(uy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ux));
            float mit = 1.0f - static_cast<float>(bunk) * 0.11f;
            if (u.garrison_base_id > 0) mit *= 0.58f; // Hardened base shelters garrison partially
            float dmg_ratio = (m.strategic ? 1.15f : 0.78f) * falloff * std::max(0.32f, mit);
            float dmg = u.max_hp * std::max(0.18f, dmg_ratio);
            float actual_lost = std::min(u.hp, dmg);
            u.hp -= dmg;
            u.org = std::max(0.0f, u.org - (m.strategic ? 65.0f : 42.0f) * falloff);
            int64_t mp_l = static_cast<int64_t>(std::llround(static_cast<double>(actual_lost / std::max(1.0f, u.max_hp)) * static_cast<double>(u.cached_manpower_cost)));
            record_war_casualties(u.country_id, m.attacker_id, mp_l, (u.cached_type_code != 0) ? 12 : 0, u.hp <= 0.0f);
            if (u.hp <= 0.0f) {
                if (u.cached_is_transport) sunk_transports.push_back(u.id);
                if (u.cached_is_trade) on_trade_ship_destroyed_cargo_loss(u.id, m.attacker_id);
                if (u.trade_route_id > 0) cmd_cancel_trade_route(u.country_id, u.trade_route_id);
                CombatDestroyEvent dev{u.id, u.country_id, u.type_id, u.x, u.y};
                if (pending_destroy_events.size() < 120) pending_destroy_events.push_back(dev);
                if (net_destroy_events.size() < 120) net_destroy_events.push_back(dev);
                units.erase_at(i);
                continue;
            }
        }
        ++i;
    }
    for (uint64_t sid : sunk_transports) {
        destroy_embarked_cargo_on_ship(sid, m.attacker_id);
    }

    // 4. Regional Population & Industry Destruction (mitigated by civil shelters)
    int64_t total_pop_lost = 0;
    for (int32_t rid : hit_regions) {
        auto rit = regions.find(rid);
        if (rit == regions.end()) continue;
        RegionData &r = rit->second;
        double shelter_mit = std::min(0.72, r.shelters * 0.08 + r.bunkers * 0.05);
        double loss_frac = (m.strategic ? (thermo ? 0.48 : 0.35) : 0.18) * (1.0 - shelter_mit);
        int64_t lost = static_cast<int64_t>(static_cast<double>(r.population) * loss_frac);
        r.population = std::max<int64_t>(100, r.population - lost);
        total_pop_lost += lost;
        if (r.civ_factories > 0) r.civ_factories = std::max(0, r.civ_factories - (m.strategic ? 2 : 1));
        if (r.mil_factories > 0) r.mil_factories = std::max(0, r.mil_factories - (m.strategic ? 2 : 1));
        if (r.power_plants > 0) r.power_plants = std::max(0, r.power_plants - 1);
        if (r.infrastructure > 0) r.infrastructure = std::max(0, r.infrastructure - (m.strategic ? 2 : 1));
        if (r.bunkers > 0) r.bunkers = std::max(0, r.bunkers - (m.strategic ? 2 : 1));
        if (r.aa_batteries > 0) r.aa_batteries = std::max(0, r.aa_batteries - 1);
        if (r.nuclear_silos > 0 && m.strategic) r.nuclear_silos = std::max(0, r.nuclear_silos - 1);
        if (r.farms > 0) r.farms = std::max(0, r.farms - (m.strategic ? 2 : 1));
        if (r.housing_districts > 1) {
            r.housing_districts = std::max(1, r.housing_districts - (m.strategic ? 3 : 1));
            r.housing_capacity = static_cast<int64_t>(r.housing_districts) * 420000LL;
        }
        net_dirty_regions.insert(rid);
    }
    if (!hit_regions.empty()) {
        recompute_country_aggregates();
    }

    if (target_cid > 0 && countries.count(target_cid)) {
        CountryData &tc = countries[target_cid];
        tc.stability = std::max(5.0, tc.stability - (m.strategic ? 18.0 : 9.0));
        tc.happiness = std::max(5.0, tc.happiness - (m.strategic ? 14.0 : 7.0));
        refresh_country_daily_income_preview(target_cid);
        // Honest AI Nuclear Retaliation Risk if victim possesses warheads!
        if (tc.alive && tc.is_ai && target_cid != m.attacker_id && cp &&
            sim_tick >= tc.nuke_retaliation_cooldown &&
            (tc.nukes_strategic > 0 || tc.nukes_tactical > 0)) {
            tc.nuke_retaliation_cooldown = sim_tick + 360;
            bool use_strat = (tc.nukes_strategic > 0 && has_tech(tc, "nuc_icbm"));
            if (use_strat || (tc.nukes_tactical > 0 && has_tech(tc, "nuc_warheads"))) {
                cmd_launch_nuke(target_cid, cp->cap_x, cp->cap_y, use_strat);
            }
        }
    }

    recompute_country_aggregates();
    NukeDetonationEvent nev{m.tx, m.ty, 0.0f, wind_angle, blast_r, m.strategic, false};
    pending_nuke_detonations.push_back(nev);
    net_nuke_detonations.push_back(nev);

    push_event("nuke",
               std::string(m.strategic ? "Стратегический ядерный удар (" : "Тактический ядерный удар (") +
               atk_name + "), потери: " + format_ru_int(total_pop_lost) + " чел.",
               m.tx, m.ty, m.attacker_id, target_cid, m.sx, m.sy, m.strategic);
    if (m.attacker_id > 0 && target_cid > 0 && m.attacker_id != target_cid) {
        record_diplomatic_action(m.attacker_id, target_cid, DiploActionType::NUKE_STRIKE,
                                 m.strategic ? 140 : 90, 0x04u);
    }

    // 5. NPT (ДНЯО) enforcement: non-existential nuclear strike triggers UN Security Council condemnation!
    if (cp && !(sandbox.enabled && sandbox.disable_infamy_sanctions)) {
        CountryData &c = *cp;
        bool existential_threat = (c.capital_occupied_by > 0) ||
                                  (c.starting_cells > 0 && static_cast<double>(c.current_cells) < static_cast<double>(c.starting_cells) * 0.55);
        if (!existential_threat) {
            c.npt_isolation_days = std::max(c.npt_isolation_days, 540);
            c.aggression_infamy = std::min(100.0, c.aggression_infamy + 40.0);
            for (auto &okv : countries) {
                if (okv.first != m.attacker_id && okv.second.alive && !are_allies(m.attacker_id, okv.first)) {
                    adjust_relations_internal(m.attacker_id, okv.first, -35.0);
                }
            }
            UNResolution res;
            res.id = next_un_res_id++;
            res.type = "npt_condemn";
            res.target_cid = m.attacker_id;
            res.proposer_cid = 0;
            res.secondary_cid = target_cid;
            res.title = "Нарушение ДНЯО: изоляция " + c.name;
            res.desc = "Совет Безопасности ООН осудил применение ядерного оружия без критической угрозы государству. Введены изоляция (-30% дохода, -40% полит. власти) и разрыв отношений.";
            res.date_str = format_date_ru(game_day, game_month, game_year);
            res.days_remaining = 540;
            res.votes_for = 14;
            res.votes_against = 1;
            res.votes_abstain = 0;
            res.active = true;
            un_resolutions.push_back(std::move(res));
            push_event("diplomacy",
                       "Резолюция ООН (ДНЯО): осуждение ядерного удара и дипломатическая изоляция " + c.name,
                       c.cap_x, c.cap_y, m.attacker_id, target_cid);
        }
    }
}

void PixelWarSim::step_nuclear_missiles() {
    if (active_missiles.empty()) return;
    for (size_t i = 0; i < active_missiles.size();) {
        ActiveMissile &m = active_missiles[i];
        m.progress = std::min(1.0f, m.progress + m.speed_per_tick);
        eval_missile_trajectory(m, m.progress, m.cur_x, m.cur_y, m.alt, m.angle, m.phase);

        if (m.will_intercept && m.progress >= m.intercept_t) {
            NukeDetonationEvent iev{m.cur_x, m.cur_y, m.alt, 0.0f, 10.0f * grid_scale_factor(), m.strategic, true};
            pending_nuke_detonations.push_back(iev);
            net_nuke_detonations.push_back(iev);
            const CountryData *cp = get_country_ptr(m.attacker_id);
            push_event("nuke_intercepted",
                       "ПВО/ПРО перехватила ядерную ракету (" + (cp ? cp->name : std::string()) + ")",
                       m.cur_x, m.cur_y, m.attacker_id, m.target_cid, m.sx, m.sy, m.strategic);
            active_missiles[i] = active_missiles.back();
            active_missiles.pop_back();
            continue;
        }
        if (m.progress >= 1.0f) {
            ActiveMissile copy = m;
            active_missiles[i] = active_missiles.back();
            active_missiles.pop_back();
            detonate_nuke_missile(copy);
            continue;
        }
        ++i;
    }
}

Array PixelWarSim::get_active_missiles_snapshot() const {
    Array arr;
    for (const ActiveMissile &m : active_missiles) {
        Dictionary d;
        d["id"] = static_cast<int64_t>(m.id);
        d["attacker_id"] = m.attacker_id;
        d["target_cid"] = m.target_cid;
        d["sx"] = m.sx; d["sy"] = m.sy;
        d["tx"] = m.tx; d["ty"] = m.ty;
        d["x"] = m.cur_x; d["y"] = m.cur_y;
        d["alt"] = m.alt; d["angle"] = m.angle;
        d["progress"] = m.progress;
        d["phase"] = static_cast<int32_t>(m.phase);
        d["strategic"] = m.strategic;
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_fallout_zones_snapshot() const {
    Array arr;
    for (const FalloutZone &fz : fallout_zones) {
        Dictionary d;
        d["id"] = fz.id;
        d["x"] = fz.x; d["y"] = fz.y;
        d["wind_angle"] = fz.wind_angle;
        d["core_r"] = fz.core_r;
        d["plume_len"] = fz.plume_len;
        d["plume_w"] = fz.plume_w;
        d["ticks_left"] = static_cast<int32_t>(fz.ticks_left);
        d["max_ticks"] = static_cast<int32_t>(fz.max_ticks);
        d["strategic"] = fz.strategic;
        arr.append(d);
    }
    return arr;
}

int32_t PixelWarSim::get_cell_fallout_level(int32_t x, int32_t y) const {
    if (x < 0 || x >= grid_w || y < 0 || y >= grid_h) return 0;
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
    if (idx < cell_fallout_lvl.size()) return static_cast<int32_t>(cell_fallout_lvl[idx]);
    return has_cell_fallout(idx) ? 8 : 0;
}

// ======================= AVIATION & NAVAL FLEET COMMANDS =======================

Vector2 PixelWarSim::find_nearest_airbase_point(int32_t country_id, float x, float y) const {
    float best_d2 = 1e30f;
    Vector2 best(-1.0f, -1.0f);
    for (const auto &bkv : military_bases) {
        const MilitaryBaseData &mb = bkv.second;
        if (mb.build_days_left > 0) continue;
        if (mb.owner_id != country_id && !are_allies(country_id, mb.owner_id)) continue;
        float d2 = (mb.x - x) * (mb.x - x) + (mb.y - y) * (mb.y - y);
        if (d2 < best_d2) { best_d2 = d2; best = Vector2(mb.x, mb.y); }
    }
    // Friendly aircraft carriers also serve as mobile seaborne airbases!
    for (const UnitData &u : units.dense()) {
        if (u.hp <= 0.0f || u.domain != 2 || u.type_id != "carrier") continue;
        if (u.country_id != country_id && !are_allies(country_id, u.country_id)) continue;
        float d2 = (u.x - x) * (u.x - x) + (u.y - y) * (u.y - y);
        if (d2 < best_d2) { best_d2 = d2; best = Vector2(u.x, u.y); }
    }
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id != country_id) continue;
        float d2 = (rp->cx - x) * (rp->cx - x) + (rp->cy - y) * (rp->cy - y);
        if (d2 < best_d2) { best_d2 = d2; best = Vector2(rp->cx, rp->cy); }
    }
    if (best.x < 0.0f) {
        if (const CountryData *cp = get_country_ptr(country_id)) {
            best = Vector2(cp->cap_x, cp->cap_y);
        } else {
            best = Vector2(x, y);
        }
    }
    return best;
}

int32_t PixelWarSim::count_ship_cargo(uint64_t ship_id) const {
    if (ship_id == 0) return 0;
    int32_t cnt = 0;
    for (const UnitData &u : units.dense()) {
        if (u.hp > 0.0f && u.embarked_ship_id == ship_id) cnt++;
    }
    return cnt;
}

void PixelWarSim::destroy_embarked_cargo_on_ship(uint64_t ship_id, int32_t killer_cid) {
    if (ship_id == 0) return;
    for (size_t i = 0; i < units.size();) {
        UnitData &u = units.dense()[i];
        if (u.embarked_ship_id == ship_id) {
            record_war_casualties(u.country_id, killer_cid, u.cached_manpower_cost, (u.cached_type_code != 0) ? 10 : 0, true);
            CombatDestroyEvent dev{u.id, u.country_id, u.type_id, u.x, u.y};
            if (pending_destroy_events.size() < 120) pending_destroy_events.push_back(dev);
            if (net_destroy_events.size() < 120) net_destroy_events.push_back(dev);
            units.erase_at(i);
            continue;
        }
        if (u.heading_to_ship_id == ship_id) {
            u.heading_to_ship_id = 0;
        }
        if (u.escort_target_id == ship_id) {
            u.escort_target_id = 0;
            u.naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
        }
        ++i;
    }
}

bool PixelWarSim::cmd_set_air_mission(int32_t country_id, const PackedInt64Array &unit_ids, int32_t mission, float tx, float ty) {
    if (unit_ids.is_empty()) return false;
    const uint8_t m = static_cast<uint8_t>(std::clamp(mission, 0, 4));
    const bool has_pt = std::isfinite(tx) && std::isfinite(ty) && tx >= 0.0f && ty >= 0.0f;
    int32_t applied = 0;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] <= 0) continue;
        UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_ids[i]));
        if (!up || up->country_id != country_id || up->domain != 1 || up->hp <= 0.0f) continue;
        UnitData &u = *up;
        u.air_mission = m;
        if (m == static_cast<uint8_t>(AirMission::SUPERIORITY) ||
            m == static_cast<uint8_t>(AirMission::CAS) ||
            m == static_cast<uint8_t>(AirMission::ESCORT)) {
            u.air_prev_mission = m;
            u.hold_position = false;
            if (has_pt) {
                float gx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
                float gy = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));
                assign_unit_nav_path(u, {}, gx, gy, gx, gy);
                u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
            } else if (u.group_goal_x <= 1.0f && u.group_goal_y <= 1.0f) {
                u.group_goal_x = u.x;
                u.group_goal_y = u.y;
            }
        } else if (m == static_cast<uint8_t>(AirMission::RTB) || m == static_cast<uint8_t>(AirMission::STANDBY)) {
            Vector2 home = find_nearest_airbase_point(country_id, u.x, u.y);
            assign_unit_nav_path(u, {}, home.x, home.y, home.x, home.y);
            u.target_unit_id = 0;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        }
        applied++;
    }
    return applied > 0;
}

int32_t PixelWarSim::cmd_embark_units(int32_t country_id, const PackedInt64Array &unit_ids, int64_t ship_id) {
    if (unit_ids.is_empty()) return 0;
    flush_nav_grid_updates();

    // Collect eligible land divisions
    std::vector<UnitData *> land_list;
    float cx_sum = 0.0f, cy_sum = 0.0f;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] <= 0) continue;
        UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_ids[i]));
        if (!up || up->country_id != country_id || up->domain != 0 ||
            up->garrison_base_id > 0 || up->embarked_ship_id > 0 || up->hp <= 0.0f) continue;
        land_list.push_back(up);
        cx_sum += up->x;
        cy_sum += up->y;
    }
    if (land_list.empty()) return 0;
    const float avg_x = cx_sum / static_cast<float>(land_list.size());
    const float avg_y = cy_sum / static_cast<float>(land_list.size());

    // Find target transport_ship (explicit or nearest available with spare slots)
    UnitData *ship = nullptr;
    if (ship_id > 0) {
        UnitData *cand = units.find_ptr(static_cast<uint64_t>(ship_id));
        if (cand && cand->country_id == country_id && cand->domain == 2 && cand->cached_is_transport && cand->hp > 0.0f) {
            ship = cand;
        }
    }
    if (!ship) {
        float best_d2 = 1e30f;
        for (UnitData &su : units.dense()) {
            if (su.country_id != country_id || su.domain != 2 || !su.cached_is_transport || su.hp <= 0.0f) continue;
            if (count_ship_cargo(su.id) >= 5) continue;
            float d2 = (su.x - avg_x) * (su.x - avg_x) + (su.y - avg_y) * (su.y - avg_y);
            if (d2 < best_d2) { best_d2 = d2; ship = &su; }
        }
    }
    if (!ship) return 0;

    int32_t cur_cargo = count_ship_cargo(ship->id);
    int32_t free_slots = std::max(0, 5 - cur_cargo);
    if (free_slots <= 0) return 0;

    // Pick coastal staging point nearest to the ship / troops
    Vector2 beach = find_nearest_coastal_land_cell(country_id, (avg_x + ship->x) * 0.5f, (avg_y + ship->y) * 0.5f, 180.0f, false);
    if (beach.x < 0.0f) beach = find_nearest_coastal_land_cell(country_id, avg_x, avg_y, 220.0f, false);
    if (beach.x < 0.0f) return 0;
    Vector2 pickup_w = find_nearest_water_cell(beach.x, beach.y, 48.0f);
    if (pickup_w.x < 0.0f) return 0;

    // Route transport ship to pickup_w & hold in EMBARK_WAIT
    LandPathResult spr = compute_naval_path_ex(ship->x, ship->y, pickup_w.x, pickup_w.y, 20000);
    ship->naval_mission = static_cast<uint8_t>(NavalMission::EMBARK_WAIT);
    ship->landing_x = beach.x;
    ship->landing_y = beach.y;
    assign_unit_nav_path(*ship, spr.waypoints, spr.resolved_goal.x, spr.resolved_goal.y, pickup_w.x, pickup_w.y);
    ship->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);

    int32_t assigned = 0;
    for (UnitData *u : land_list) {
        if (assigned >= free_slots) break;
        LandPathResult lpr = compute_land_path_ex(country_id, u->cached_nav_class, u->x, u->y, beach.x, beach.y, 20000, 0);
        u->lasso_order_id = 0;
        u->heading_to_base_id = 0;
        u->heading_to_ship_id = ship->id;
        u->hold_position = false;
        assign_unit_nav_path(*u, lpr.waypoints, lpr.resolved_goal.x, lpr.resolved_goal.y, beach.x, beach.y);
        u->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        assigned++;
    }
    return assigned;
}

bool PixelWarSim::cmd_disembark_ship(int32_t country_id, int64_t ship_id, float tx, float ty) {
    if (ship_id <= 0 || !std::isfinite(tx) || !std::isfinite(ty)) return false;
    UnitData *ship = units.find_ptr(static_cast<uint64_t>(ship_id));
    if (!ship || ship->country_id != country_id || ship->domain != 2 || !ship->cached_is_transport || ship->hp <= 0.0f) return false;
    if (count_ship_cargo(ship->id) <= 0) return false;

    flush_nav_grid_updates();
    const float raw_tx = wrap_x(tx);
    const float raw_ty = clamp_y(ty);

    // Check coastal beachhead (friendly, allied, military access, OR enemy at war!)
    Vector2 beach = find_nearest_coastal_land_cell(country_id, raw_tx, raw_ty, 110.0f, true);
    if (beach.x < 0.0f) {
        if (country_id == human_country_id) {
            push_event("border_blocked", "Высадка невозможна: нет доступного берега (объявите войну или выберите свой берег)",
                       raw_tx, raw_ty, country_id, 0);
        }
        return false;
    }
    Vector2 drop_w = find_nearest_water_cell(beach.x, beach.y, 32.0f);
    if (drop_w.x < 0.0f) return false;

    LandPathResult spr = compute_naval_path_ex(ship->x, ship->y, drop_w.x, drop_w.y, 24000);
    if (!spr.reached_goal && spr.resolved_goal.distance_to(drop_w) > 16.0f * grid_scale_factor()) {
        if (country_id == human_country_id) {
            push_event("border_blocked", "Нет морского пути до выбранного побережья", raw_tx, raw_ty, country_id, 0);
        }
        return false;
    }

    ship->naval_mission = static_cast<uint8_t>(NavalMission::LANDING);
    ship->landing_x = beach.x;
    ship->landing_y = beach.y;
    assign_unit_nav_path(*ship, spr.waypoints, spr.resolved_goal.x, spr.resolved_goal.y, drop_w.x, drop_w.y);
    ship->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
    return true;
}

int32_t PixelWarSim::cmd_naval_escort(int32_t country_id, const PackedInt64Array &ship_ids, int64_t target_ship_id) {
    if (ship_ids.is_empty()) return 0;
    uint64_t tgt_id = (target_ship_id > 0) ? static_cast<uint64_t>(target_ship_id) : 0;
    const UnitData *tgt = (tgt_id > 0) ? units.find_ptr(tgt_id) : nullptr;
    if (!tgt || tgt->hp <= 0.0f || tgt->domain != 2 ||
        (tgt->country_id != country_id && !are_allies(country_id, tgt->country_id))) {
        // Auto-select nearest friendly transport_ship or trade_ship
        tgt = nullptr;
        const UnitData *ref_u = units.find_ptr(static_cast<uint64_t>(ship_ids[0]));
        float rx = ref_u ? ref_u->x : 0.0f;
        float ry = ref_u ? ref_u->y : 0.0f;
        float best_d2 = 1e30f;
        for (const UnitData &u : units.dense()) {
            if (u.hp <= 0.0f || u.domain != 2 || (!u.cached_is_transport && !u.cached_is_trade)) continue;
            if (u.country_id != country_id && !are_allies(country_id, u.country_id)) continue;
            float d2 = (u.x - rx) * (u.x - rx) + (u.y - ry) * (u.y - ry);
            if (d2 < best_d2) { best_d2 = d2; tgt = &u; }
        }
    }
    if (!tgt) return 0;
    tgt_id = tgt->id;

    int32_t assigned = 0;
    for (int64_t i = 0; i < ship_ids.size(); ++i) {
        if (ship_ids[i] <= 0) continue;
        UnitData *su = units.find_ptr(static_cast<uint64_t>(ship_ids[i]));
        if (!su || su->country_id != country_id || su->domain != 2 || su->id == tgt_id ||
            su->cached_is_trade || su->hp <= 0.0f) continue;
        su->naval_mission = static_cast<uint8_t>(NavalMission::ESCORT);
        su->escort_target_id = tgt_id;
        su->hold_position = false;
        assigned++;
    }
    return assigned;
}

int32_t PixelWarSim::cmd_naval_blockade(int32_t country_id, const PackedInt64Array &ship_ids, float tx, float ty) {
    if (ship_ids.is_empty() || !std::isfinite(tx) || !std::isfinite(ty)) return 0;
    flush_nav_grid_updates();
    Vector2 blk_w = find_nearest_water_cell(tx, ty, 120.0f);
    if (blk_w.x < 0.0f) return 0;

    int32_t assigned = 0;
    for (int64_t i = 0; i < ship_ids.size(); ++i) {
        if (ship_ids[i] <= 0) continue;
        UnitData *su = units.find_ptr(static_cast<uint64_t>(ship_ids[i]));
        if (!su || su->country_id != country_id || su->domain != 2 || su->cached_is_trade || su->hp <= 0.0f) continue;
        LandPathResult npr = compute_naval_path_ex(su->x, su->y, blk_w.x, blk_w.y, 20000);
        su->naval_mission = static_cast<uint8_t>(NavalMission::BLOCKADE);
        su->escort_target_id = 0;
        su->hold_position = false;
        assign_unit_nav_path(*su, npr.waypoints, npr.resolved_goal.x, npr.resolved_goal.y, blk_w.x, blk_w.y);
        su->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        assigned++;
    }
    return assigned;
}

int32_t PixelWarSim::cmd_create_trade_route(int32_t country_id, int64_t ship_id, int32_t port_a_rid, int32_t port_b_rid) {
    if (ship_id <= 0) return -1;
    UnitData *ship = units.find_ptr(static_cast<uint64_t>(ship_id));
    if (!ship || ship->country_id != country_id || ship->domain != 2 || !ship->cached_is_trade || ship->hp <= 0.0f) return -1;

    flush_nav_grid_updates();

    // Resolve Port A (own coastal region, defaulting to nearest owned coastal region to ship)
    const RegionData *ra = (port_a_rid > 0) ? get_region_ptr(port_a_rid) : nullptr;
    if (!ra || ra->owner_id != country_id || !ra->is_coastal) {
        float best_d2 = 1e30f;
        for (const RegionData *rp : regions_dense) {
            if (rp->owner_id != country_id || !rp->is_coastal) continue;
            float d2 = (rp->cx - ship->x) * (rp->cx - ship->x) + (rp->cy - ship->y) * (rp->cy - ship->y);
            if (d2 < best_d2) { best_d2 = d2; ra = rp; }
        }
    }
    if (!ra) return -1;
    Vector2 wa = find_nearest_water_cell(ra->cx, ra->cy, 48.0f);
    if (wa.x < 0.0f) return -1;

    // Resolve Port B (requested coastal port OR best reachable profitable non-war partner port!)
    const RegionData *rb = (port_b_rid > 0 && port_b_rid != ra->id) ? get_region_ptr(port_b_rid) : nullptr;
    if (rb && (!rb->is_coastal || are_at_war(country_id, rb->owner_id))) {
        rb = nullptr;
    }

    Vector2 wb(-1.0f, -1.0f);
    LandPathResult best_path;
    if (rb) {
        wb = find_nearest_water_cell(rb->cx, rb->cy, 48.0f);
        if (wb.x >= 0.0f) {
            best_path = compute_naval_path_ex(wa.x, wa.y, wb.x, wb.y, 26000);
            if (!best_path.reached_goal) rb = nullptr;
        } else {
            rb = nullptr;
        }
    }
    if (!rb) {
        // Rank up to 8 promising partner coastal ports within reasonable sea range & pick the highest-value reachable one
        struct CandPort { const RegionData *r; double score; };
        std::vector<CandPort> cands;
        cands.reserve(64);
        const float sc = grid_scale_factor();
        for (const RegionData *rp : regions_dense) {
            if (rp->id == ra->id || !rp->is_coastal || rp->owner_id <= 0) continue;
            if (are_at_war(country_id, rp->owner_id)) continue;
            float dist = std::hypot(rp->cx - ra->cx, rp->cy - ra->cy);
            if (dist < 18.0f * sc || dist > 620.0f * sc) continue;
            bool intl = (rp->owner_id != country_id);
            double sc_v = (intl ? 1.45 : 0.90) * (20.0 + std::min(120.0, static_cast<double>(dist) * 0.28) +
                          static_cast<double>(rp->dockyards) * 14.0 + (rp->is_capital ? 18.0 : 0.0) +
                          std::min(30.0, static_cast<double>(rp->population) / 250000.0));
            cands.push_back({rp, sc_v});
        }
        std::sort(cands.begin(), cands.end(), [](const CandPort &a, const CandPort &b) { return a.score > b.score; });
        const bool is_hum = (country_id == human_country_id);
        const size_t tries = std::min<size_t>(cands.size(), is_hum ? 8 : 3);
        const int max_exp = is_hum ? 18000 : 7500;
        for (size_t k = 0; k < tries; ++k) {
            Vector2 tw = find_nearest_water_cell(cands[k].r->cx, cands[k].r->cy, 48.0f);
            if (tw.x < 0.0f) continue;
            LandPathResult pr = compute_naval_path_ex(wa.x, wa.y, tw.x, tw.y, max_exp);
            if (pr.reached_goal && !pr.waypoints.empty()) {
                rb = cands[k].r;
                wb = tw;
                best_path = std::move(pr);
                break;
            }
        }
    }
    if (!rb || wb.x < 0.0f || !best_path.reached_goal) return -1;

    if (ship->trade_route_id > 0) {
        cmd_cancel_trade_route(country_id, ship->trade_route_id);
    }

    // Calculate honest daily maritime trade revenue
    double sea_dist = 0.0;
    Vector2 prev_p = wa;
    for (const Vector2 &pt : best_path.waypoints) {
        sea_dist += static_cast<double>(prev_p.distance_to(pt));
        prev_p = pt;
    }
    const bool intl = (rb->owner_id != country_id);
    const double port_mult = 1.0 + 0.14 * static_cast<double>(std::min(6, ra->dockyards + rb->dockyards));
    const double dist_val = std::clamp(sea_dist / std::max(1.0, static_cast<double>(grid_scale_factor())) * 0.18, 12.0, 58.0);
    const double pop_val = std::min(22.0, static_cast<double>(ra->population + rb->population) / 600000.0);
    double daily_val = (14.0 + dist_val + pop_val) * port_mult * (intl ? 1.40 : 0.95);
    daily_val = std::clamp(daily_val, 16.0, 115.0);

    MaritimeTradeRoute tr;
    tr.id = next_trade_route_id++;
    tr.owner_id = country_id;
    tr.port_a_region_id = ra->id;
    tr.port_b_region_id = rb->id;
    tr.partner_country_id = rb->owner_id;
    tr.ship_id = ship->id;
    tr.port_a_wx = wa.x; tr.port_a_wy = wa.y;
    tr.port_b_wx = wb.x; tr.port_b_wy = wb.y;
    tr.heading_to_b = true;
    tr.blockaded = false;
    tr.active = true;
    tr.daily_value = daily_val;
    tr.sea_path.reserve(best_path.waypoints.size() + 1);
    tr.sea_path.push_back(wa);
    for (const Vector2 &pt : best_path.waypoints) tr.sea_path.push_back(pt);

    const int32_t rid_out = tr.id;
    maritime_trade_routes[rid_out] = std::move(tr);

    ship->trade_route_id = rid_out;
    ship->naval_mission = static_cast<uint8_t>(NavalMission::TRADE);
    ship->hold_position = false;
    LandPathResult to_b = compute_naval_path_ex(ship->x, ship->y, wb.x, wb.y, 18000);
    assign_unit_nav_path(*ship, to_b.waypoints, to_b.resolved_goal.x, to_b.resolved_goal.y, wb.x, wb.y);
    ship->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);

    if (country_id == human_country_id) {
        push_event("info_toast",
                   "Открыт морской торговый маршрут: " + ra->city_name + " - " + rb->city_name +
                   " (+" + std::to_string(static_cast<int>(std::round(daily_val))) + "/д)",
                   wb.x, wb.y, country_id, rb->owner_id);
    }
    return rid_out;
}

bool PixelWarSim::cmd_cancel_trade_route(int32_t country_id, int32_t route_id) {
    auto it = maritime_trade_routes.find(route_id);
    if (it == maritime_trade_routes.end()) return false;
    if (country_id > 0 && it->second.owner_id != country_id) return false;
    if (UnitData *su = units.find_ptr(it->second.ship_id)) {
        su->trade_route_id = 0;
        if (su->naval_mission == static_cast<uint8_t>(NavalMission::TRADE)) {
            su->naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
        }
    }
    maritime_trade_routes.erase(it);
    return true;
}

Array PixelWarSim::get_maritime_trade_routes(int32_t country_id) const {
    Array arr;
    for (const auto &kv : maritime_trade_routes) {
        const MaritimeTradeRoute &tr = kv.second;
        if (!tr.active) continue;
        if (country_id > 0 && tr.owner_id != country_id && tr.partner_country_id != country_id) continue;
        Dictionary d;
        d["id"] = tr.id;
        d["owner_id"] = tr.owner_id;
        d["partner_id"] = tr.partner_country_id;
        d["port_a_rid"] = tr.port_a_region_id;
        d["port_b_rid"] = tr.port_b_region_id;
        const RegionData *ra = get_region_ptr(tr.port_a_region_id);
        const RegionData *rb = get_region_ptr(tr.port_b_region_id);
        d["port_a_name"] = ra ? String::utf8(ra->city_name.c_str()) : String("");
        d["port_b_name"] = rb ? String::utf8(rb->city_name.c_str()) : String("");
        d["ship_id"] = static_cast<int64_t>(tr.ship_id);
        d["daily_value"] = tr.daily_value;
        d["blockaded"] = tr.blockaded;
        PackedVector2Array pts;
        pts.resize(static_cast<int64_t>(tr.sea_path.size()));
        for (size_t i = 0; i < tr.sea_path.size(); ++i) pts.set(static_cast<int64_t>(i), tr.sea_path[i]);
        d["sea_path"] = pts;
        arr.append(d);
    }
    return arr;
}

std::string PixelWarSim::detect_charter_type(const std::string &name) const {
    if (name.find("НАТО") != std::string::npos || name.find("NATO") != std::string::npos) return "nato";
    if (name.find("ОДКБ") != std::string::npos || name.find("CSTO") != std::string::npos) return "csto";
    return "custom";
}

int32_t PixelWarSim::find_or_create_war_record(int32_t attacker_id, int32_t defender_id, const std::string &war_goal,
                                               const std::string &atk_reason, const std::string &def_reason, int32_t preferred_war_id) {
    auto has_cid = [](const std::vector<WarParticipant> &vec, int32_t cid) {
        for (const auto &p : vec) if (p.country_id == cid) return true;
        return false;
    };
    // Direct attachment to parent war when NATO Article 5 / CSTO Article 4 / colony defense triggers!
    if (preferred_war_id > 0 && active_wars.count(preferred_war_id) && active_wars[preferred_war_id].active) {
        WarRecord &wr = active_wars[preferred_war_id];
        if (!has_cid(wr.attackers, attacker_id) && !has_cid(wr.defenders, attacker_id)) {
            wr.attackers.push_back(WarParticipant{attacker_id, atk_reason.empty() ? "Союзник по блоку" : atk_reason, 0, 0, 0});
        }
        if (!has_cid(wr.attackers, defender_id) && !has_cid(wr.defenders, defender_id)) {
            wr.defenders.push_back(WarParticipant{defender_id, def_reason.empty() ? "Оборона территории" : def_reason, 0, 0, 0});
        }
        return wr.id;
    }

    // Check if an active war already involves either side with the opposing party (merge ONLY secondary ally calls, not separate wars!)
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        if (!wr.active) continue;
        bool a_atk = has_cid(wr.attackers, attacker_id);
        bool a_def = has_cid(wr.defenders, attacker_id);
        bool b_atk = has_cid(wr.attackers, defender_id);
        bool b_def = has_cid(wr.defenders, defender_id);
        if ((a_atk && b_def) || (a_def && b_atk)) return wr.id;
        bool is_secondary_join = (atk_reason != "Инициатор" || def_reason != "Оборона территории");
        if (!is_secondary_join) continue;
        if (a_atk && !b_atk && !b_def) {
            wr.defenders.push_back(WarParticipant{defender_id, def_reason.empty() ? "Оборона территории" : def_reason, 0, 0, 0});
            return wr.id;
        }
        if (b_def && !a_atk && !a_def) {
            wr.attackers.push_back(WarParticipant{attacker_id, atk_reason.empty() ? "Союзник по блоку" : atk_reason, 0, 0, 0});
            return wr.id;
        }
        if (b_atk && !a_atk && !a_def) {
            wr.defenders.push_back(WarParticipant{attacker_id, atk_reason.empty() ? "Оборона территории" : atk_reason, 0, 0, 0});
            return wr.id;
        }
        if (a_def && !b_atk && !b_def) {
            wr.attackers.push_back(WarParticipant{defender_id, def_reason.empty() ? "Союзник по блоку" : def_reason, 0, 0, 0});
            return wr.id;
        }
    }

    WarRecord wr;
    wr.id = next_war_id++;
    std::string aname = countries.count(attacker_id) ? countries.at(attacker_id).name : "Страна";
    std::string bname = countries.count(defender_id) ? countries.at(defender_id).name : "Страна";
    wr.name = aname + " — " + bname;
    wr.war_goal = war_goal.empty() ? "conquest" : war_goal;
    wr.started_tick = sim_tick;
    wr.started_date = format_date_ru(game_day, game_month, game_year);
    wr.attackers.push_back(WarParticipant{attacker_id, atk_reason.empty() ? "Инициатор" : atk_reason, 0, 0, 0});
    wr.defenders.push_back(WarParticipant{defender_id, def_reason.empty() ? "Оборона территории" : def_reason, 0, 0, 0});
    wr.active = true;
    int32_t wid = wr.id;
    active_wars[wid] = std::move(wr);
    rebuild_active_wars_dense();
    return wid;
}

void PixelWarSim::record_war_casualties(int32_t victim_cid, int32_t attacker_cid,
                                        int64_t mp_lost, int32_t eq_lost, bool div_destroyed) {
    for (WarRecord *wr : active_wars_dense) {
        if (!wr->active) continue;
        bool found_opp = false;
        WarParticipant *vp = nullptr;
        for (auto &p : wr->attackers) {
            if (p.country_id == victim_cid) vp = &p;
            if (p.country_id == attacker_cid) found_opp = true;
        }
        for (auto &p : wr->defenders) {
            if (p.country_id == victim_cid) vp = &p;
            if (p.country_id == attacker_cid) found_opp = true;
        }
        if (vp && found_opp) {
            vp->manpower_lost += std::max<int64_t>(0, mp_lost);
            vp->equipment_lost += std::max<int32_t>(0, eq_lost);
            if (div_destroyed) vp->divisions_lost += 1;
            return;
        }
    }
}

void PixelWarSim::record_war_city_capture(int32_t capturer_cid, int32_t victim_cid, int32_t region_id) {
    if (region_id <= 0 || !regions.count(region_id)) return;
    const RegionData &reg = regions.at(region_id);
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        if (!wr.active) continue;
        bool has_c = false, has_v = false;
        for (const auto &p : wr.attackers) { if (p.country_id == capturer_cid) has_c = true; if (p.country_id == victim_cid) has_v = true; }
        for (const auto &p : wr.defenders) { if (p.country_id == capturer_cid) has_c = true; if (p.country_id == victim_cid) has_v = true; }
        if (has_c && has_v) {
            if (capturer_cid == reg.core_owner_id) {
                // Liberated back to original core owner: remove from captured list!
                wr.captured_city_controllers.erase(region_id);
                record_diplomatic_action(capturer_cid, reg.core_owner_id, DiploActionType::CITY_LIBERATED, 100, 0);
            } else {
                // Deduplicated in-place update: each region_id appears AT MOST ONCE!
                wr.captured_city_controllers[region_id] = capturer_cid;
                if (victim_cid > 0 && capturer_cid != victim_cid) {
                    record_diplomatic_action(capturer_cid, victim_cid, DiploActionType::CITY_CAPTURED_STRIKE, 100, 0);
                }
            }
            return;
        }
    }
}

void PixelWarSim::trigger_nato_non_member_response(int32_t aggressor_id, int32_t victim_id) {
    // NATO does NOT enter war for non-members — instead imposes economic sanctions & sends Lend-Lease aid
    // ONLY to friendly/non-hostile non-members (NEVER bankrolling hostile communist/authoritarian regimes like DPRK!)
    int32_t nato_id = 0;
    for (const auto &akv : alliances) {
        if (akv.second.charter_type == "nato") { nato_id = akv.first; break; }
    }
    if (nato_id <= 0) return;
    auto ia = countries.find(aggressor_id);
    auto ib = countries.find(victim_id);
    if (ia == countries.end() || ib == countries.end()) return;
    if (ia->second.alliance_id == nato_id || ib->second.alliance_id == nato_id) return;
    if (ib->second.alliance_id > 0 && alliances.count(ib->second.alliance_id) &&
        alliances[ib->second.alliance_id].charter_type == "csto") return;
    if (ib->second.government == "communism") return;
    int32_t nato_leader = alliances[nato_id].leader_id;
    if (nato_leader > 0 && get_relations_internal(nato_leader, victim_id) < -10.0) return;

    // Economic sanctions on aggressor + modest Lend-Lease resource package (NO free unit spawns bypassing queues!)
    ia->second.nato_sanctions_days = std::max(ia->second.nato_sanctions_days, 365);
    ledger_add_money(victim_id, 28000LL);
    ledger_add_commodity(victim_id, static_cast<uint16_t>(CommodityId::STEEL), 75LL * QTY_SCALE);
    ledger_add_commodity(victim_id, static_cast<uint16_t>(CommodityId::FUEL), 45LL * QTY_SCALE);
    ib->second.lend_lease_received_count++;

    for (int32_t m : alliances[nato_id].members) {
        if (m != aggressor_id && countries.count(m)) {
            adjust_relations_internal(m, aggressor_id, -18.0);
        }
    }
    push_event("diplomacy",
               "НАТО не вступает в войну (страна вне блока): введены санкции против " + ia->second.name +
               " и направлен ресурсный ленд-лиз для " + ib->second.name,
               ib->second.cap_x, ib->second.cap_y, aggressor_id, victim_id);
}

void PixelWarSim::declare_war_internal(int32_t a, int32_t b, bool call_allies, const std::string &war_goal,
                                       const std::string &a_reason, const std::string &b_reason, int32_t preferred_war_id) {
    if (a == b || a <= 0 || b <= 0) return;
    auto ia = countries.find(a);
    auto ib = countries.find(b);
    if (ia == countries.end() || ib == countries.end()) return;
    if (!ia->second.alive || !ib->second.alive) return;
    if (are_at_war(a, b)) return;
    // STRICT SERVER INVARIANT: Members of the same military alliance (CSTO/NATO/custom) can NEVER declare war on each other!
    if (are_allies(a, b)) return;

    std::string goal = war_goal.empty() ? "conquest" : war_goal;
    ia->second.wars_with.push_back(b);
    ib->second.wars_with.push_back(a);
    ia->second.war_goals[b] = goal;
    ib->second.war_goals[a] = "conquest";
    ia->second.war_started_tick[b] = sim_tick;
    ib->second.war_started_tick[a] = sim_tick;
    adjust_relations_internal(a, b, -80.0);
    palette_dirty = true;
    invalidate_nav_diplomacy();

    auto &na_a = ia->second.non_aggression_with;
    na_a.erase(std::remove(na_a.begin(), na_a.end(), b), na_a.end());
    auto &na_b = ib->second.non_aggression_with;
    na_b.erase(std::remove(na_b.begin(), na_b.end(), a), na_b.end());
    auto &ma_a = ia->second.mil_access_with;
    ma_a.erase(std::remove(ma_a.begin(), ma_a.end(), b), ma_a.end());
    auto &ma_b = ib->second.mil_access_with;
    ma_b.erase(std::remove(ma_b.begin(), ma_b.end(), a), ma_b.end());

    int32_t wid = find_or_create_war_record(a, b, goal,
                                            a_reason.empty() ? "Инициатор" : a_reason,
                                            b_reason.empty() ? "Оборона территории" : b_reason,
                                            preferred_war_id);

    push_event("war",
               ia->second.name + " -> " + ib->second.name + " (Цель: " + war_goal_to_ru(goal) + ")",
               ib->second.cap_x, ib->second.cap_y, a, b);
    record_diplomatic_action(a, b, call_allies ? DiploActionType::WAR_DECLARED_AGGR : DiploActionType::WAR_DECLARED_DEF,
                             100, call_allies ? 0x01u : 0x02u);

    if (call_allies) {
        if (ib->second.overlord_id != a) {
            ia->second.aggression_infamy = std::min(100.0, ia->second.aggression_infamy + 18.0);
        }

        if (ib->second.alliance_id > 0 && alliances.count(ib->second.alliance_id)) {
            const AllianceData &def_al = alliances[ib->second.alliance_id];
            std::string charter_reason = "Союзник по блоку «" + def_al.name + "»";
            if (def_al.charter_type == "nato") {
                charter_reason = "Статья 5 НАТО";
                push_event("war",
                           "Активирована Статья 5 Устава НАТО: коллективная оборона " + ib->second.name,
                           ib->second.cap_x, ib->second.cap_y, b, a);
            } else if (def_al.charter_type == "csto") {
                charter_reason = "Статья 4 ОДКБ";
                push_event("war",
                           "Активирована Статья 4 Договора ОДКБ: коллективная защита " + ib->second.name,
                           ib->second.cap_x, ib->second.cap_y, b, a);
            }
            bool human_involved = (is_human_controlled(a) || is_human_controlled(b));
            auto members = def_al.members;
            int called = 0;
            for (int32_t m : members) {
                if (m != a && m != b && countries.count(m) && countries[m].alive) {
                    if (is_human_controlled(m)) {
                        // Send BOTH a clear event AND an interactive Call-to-Arms card (Accept/Decline) in HUD!
                        bool already_req = false;
                        for (const auto &ar : aid_requests) {
                            if (ar.status == AidStatus::OPEN && ar.requester_id == b && ar.recipient_id == m && ar.aggressor_id == a) {
                                already_req = true;
                                break;
                            }
                        }
                        if (!already_req) {
                            AidRequest cta;
                            cta.id = next_aid_req_id++;
                            cta.requester_id = b;
                            cta.recipient_id = m;
                            cta.aggressor_id = a;
                            cta.urgency = (def_al.charter_type == "csto" || def_al.charter_type == "nato")
                                ? AidUrgency::CAPITAL_THREAT : AidUrgency::URGENT;
                            cta.wanted_flags = AID_FLAG_TROOPS | AID_FLAG_ARMS;
                            cta.wanted_divisions = 2;
                            cta.created_day = total_sim_days;
                            cta.expires_day = total_sim_days + 20;
                            cta.status = AidStatus::OPEN;
                            cta.reason_ru = charter_reason + ": нападение " + ia->second.name + " на союзника " + ib->second.name;
                            aid_requests.push_back(std::move(cta));
                            geo_net_version++;
                            geo_net_dirty = true;
                        }
                        push_event("diplomacy",
                                   charter_reason + ": союзник " + ib->second.name + " атакован (" + ia->second.name +
                                   ") — примите призыв «Вступить в войну» в сводке или карточке союзника",
                                   ib->second.cap_x, ib->second.cap_y, b, m);
                        continue;
                    }
                    if (!human_involved && def_al.charter_type == "custom" && called >= 3) break;
                    // Honest AI Call to Arms: charter allies (NATO/CSTO) or friendly custom allies with standing army respond!
                    bool will_join = (def_al.charter_type == "nato" || def_al.charter_type == "csto") ||
                                     (get_relations_internal(m, b) >= 25.0 && countries[m].wars_with.size() < 2);
                    if (will_join) {
                        declare_war_internal(a, m, false, "conquest", "Инициатор", charter_reason, wid);
                        called++;
                    }
                }
            }
        } else if (is_great_power(ia->second) || is_human_controlled(a)) {
            trigger_nato_non_member_response(a, b);
        }

        // Notify any human allies of the attacker too (so CSTO/alliance partner can click "Поддержать в войне" or send corps!)
        if (ia->second.alliance_id > 0 && alliances.count(ia->second.alliance_id)) {
            for (int32_t m : alliances[ia->second.alliance_id].members) {
                if (m != a && m != b && is_human_controlled(m) && !are_at_war(m, b)) {
                    push_event("diplomacy",
                               "Союзник " + ia->second.name + " начал войну против " + ib->second.name +
                               ": можно поддержать в карточке союзника",
                               ia->second.cap_x, ia->second.cap_y, a, m);
                }
            }
        }

        if (ib->second.overlord_id > 0 && ib->second.overlord_id != a &&
            countries.count(ib->second.overlord_id) && countries[ib->second.overlord_id].alive) {
            declare_war_internal(a, ib->second.overlord_id, false, "conquest", "Инициатор", "Защита колонии", wid);
        }
    }
}

void PixelWarSim::end_war_internal(int32_t a, int32_t b) {
    auto ia = countries.find(a);
    auto ib = countries.find(b);
    if (ia != countries.end()) {
        auto &wa = ia->second.wars_with;
        wa.erase(std::remove(wa.begin(), wa.end(), b), wa.end());
        ia->second.war_goals.erase(b);
        ia->second.war_started_tick.erase(b);
        ia->second.war_cooldown_ticks = std::max(ia->second.war_cooldown_ticks, 720);
    }
    if (ib != countries.end()) {
        auto &wb = ib->second.wars_with;
        wb.erase(std::remove(wb.begin(), wb.end(), a), wb.end());
        ib->second.war_goals.erase(a);
        ib->second.war_started_tick.erase(a);
        ib->second.war_cooldown_ticks = std::max(ib->second.war_cooldown_ticks, 720);
    }
    if (a > 0 && b > 0 && a != b) {
        truce_until_tick[pack_country_pair(a, b)] = sim_tick + 720ULL; // 60-day pairwise truce
    }
    // Prune WarRecords where no attacker is still at war with any defender
    for (auto wit = active_wars.begin(); wit != active_wars.end();) {
        bool still_fighting = false;
        for (const auto &ap : wit->second.attackers) {
            for (const auto &dp : wit->second.defenders) {
                if (are_at_war(ap.country_id, dp.country_id)) { still_fighting = true; break; }
            }
            if (still_fighting) break;
        }
        if (!still_fighting) wit = active_wars.erase(wit);
        else ++wit;
    }
    recall_expeditionary_for_war_end(a, b);
    cmd_clear_lasso_orders(a);
    cmd_clear_lasso_orders(b);
    palette_dirty = true;
    rebuild_active_wars_dense();
    invalidate_nav_diplomacy();
}

int32_t PixelWarSim::cmd_create_alliance(int32_t leader_id, const String &name,
                                         const String &emblem, const String &color_hex) {
    auto it = countries.find(leader_id);
    if (it == countries.end()) return -1;
    if (it->second.alliance_id > 0 && alliances.count(it->second.alliance_id)) {
        auto &old_m = alliances[it->second.alliance_id].members;
        old_m.erase(std::remove(old_m.begin(), old_m.end(), leader_id), old_m.end());
    }
    AllianceData al;
    al.id = next_alliance_id++;
    al.name = name.utf8().get_data();
    al.emblem = emblem.utf8().get_data();
    al.color_hex = color_hex.utf8().get_data();
    al.charter_type = detect_charter_type(al.name);
    al.leader_id = leader_id;
    al.members.push_back(leader_id);
    it->second.alliance_id = al.id;
    it->second.alliance_joined_tick = sim_tick;
    int32_t aid = al.id;
    alliances[aid] = std::move(al);
    palette_dirty = true;
    push_event("diplo_alliance",
               it->second.name + " " + ru_verb(it->second.name, "основал", "основала", "основало", "основали") +
               " блок «" + alliances[aid].name + "»",
               it->second.cap_x, it->second.cap_y, leader_id);
    return aid;
}

Dictionary PixelWarSim::evaluate_diplomacy_proposal(int32_t actor_id, int32_t target_id,
                                                    const String &proposal_type) const {
    Dictionary out;
    Array factors;
    int32_t score = 0;
    std::string summary = "Согласие: условия выполнены";

    auto add_factor = [&](const std::string &label, int32_t val) {
        Dictionary fd;
        fd["label"] = String::utf8(label.c_str());
        fd["value"] = val;
        factors.append(fd);
        score += val;
    };

    auto ia = countries.find(actor_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end() || actor_id == target_id) {
        add_factor("Некорректная цель", -1000);
        out["accepted"] = false;
        out["score"] = -1000;
        out["summary"] = String::utf8("Отказ: страна недоступна");
        out["factors"] = factors;
        return out;
    }

    const CountryData &a = ia->second;
    const CountryData &b = ib->second;
    std::string prop = proposal_type.utf8().get_data();
    double rel = get_relations_internal(actor_id, target_id);
    double pow_a = std::max(1.0, compute_country_military_power(actor_id));
    double pow_b = std::max(1.0, compute_country_military_power(target_id));
    double pow_ratio = pow_a / pow_b;
    bool neighbors = are_neighbors(actor_id, target_id);
    bool at_war = are_at_war(actor_id, target_id);
    bool target_gp = is_great_power(b);
    bool same_alliance = (a.alliance_id > 0 && a.alliance_id == b.alliance_id);

    if (prop == "make_colony") {
        if (b.overlord_id == actor_id) {
            add_factor("Уже является вашей колонией", -1000);
            summary = "Отказ: государство уже является вашей колонией";
        } else if (same_alliance) {
            add_factor("Союзник по военному блоку (запрещено уставом)", -1000);
            summary = "Отказ: нельзя превращать союзника по военному блоку в колонию";
        } else if (at_war) {
            // Wartime subjugation — requires military victory (capital capture / capitulation)
            add_factor("Сопротивление капитуляции", -85);
            if (target_gp) {
                add_factor("Стойкость великой державы", -35);
            }
            if (b.capital_occupied_by == actor_id) {
                add_factor("Столица захвачена вашими войсками", 125);
            } else {
                add_factor("Столица ещё не захвачена", -60);
            }
            double lost_frac = 1.0 - (static_cast<double>(b.current_cells) /
                                      std::max<double>(1.0, static_cast<double>(b.starting_cells)));
            if (lost_frac >= 0.60) {
                add_factor("Потеряно более 60% территории", 95);
            } else if (lost_frac >= 0.35) {
                add_factor("Потеряно более 35% территории", 40);
            } else {
                add_factor("Противник удерживает большую часть территории", -90);
            }
            int32_t enemy_units = count_country_units(target_id);
            if (enemy_units == 0 && lost_frac > 0.05) {
                add_factor("Армия противника полностью разгромлена", 70);
            }
            if (score < 0) {
                summary = (b.capital_occupied_by != actor_id)
                              ? "Отказ: для превращения в колонию захватите столицу и сломите сопротивление"
                              : "Отказ: противник ещё способен продолжать войну";
            } else {
                summary = "Капитуляция: государство вынуждено стать вашей колонией";
            }
        } else {
            // Peaceful vassalization — impossible for Great Powers & major nations!
            std::string block_reason;
            if (target_gp) {
                add_factor("Великая держава (категорический отказ)", -1000);
                block_reason = "Отказ: великая держава не откажется от суверенитета";
            }
            add_factor("Нежелание терять суверенитет", -120);

            bool has_other_allies = false;
            if (b.alliance_id > 0 && alliances.count(b.alliance_id)) {
                for (int32_t m : alliances.at(b.alliance_id).members) {
                    if (m != target_id && m != actor_id && countries.count(m) && countries.at(m).alive) {
                        has_other_allies = true;
                        break;
                    }
                }
            }
            if (has_other_allies) {
                add_factor("Защищена военным союзом", -260);
                if (block_reason.empty()) block_reason = "Отказ: государство состоит в военном союзе";
            }
            if (neighbors) {
                add_factor("Общая граница", 25);
            } else {
                add_factor("Нет общей границы", -180);
                if (block_reason.empty()) block_reason = "Отказ: нет общей границы";
            }
            if (rel >= 85.0) {
                add_factor("Высокие отношения (85+)", 50);
            } else {
                int32_t rpen = -45 - static_cast<int32_t>(std::round((85.0 - rel) * 1.5));
                add_factor("Недостаточно высокие отношения (нужно +85)", rpen);
                if (block_reason.empty()) block_reason = "Отказ: недостаточно высокие отношения (нужно от +85)";
            }
            if (pow_ratio >= 12.0) {
                add_factor("Подавляющее военное превосходство (12x+)", 75);
            } else {
                add_factor("Недостаточное военное превосходство (нужно 12x)", -160);
                if (block_reason.empty()) block_reason = "Отказ: ваша армия должна быть сильнее минимум в 12 раз";
            }
            if (score < 0) {
                summary = block_reason.empty() ? "Отказ: государство дорожит независимостью" : block_reason;
            } else {
                summary = "Согласие: слабое государство принимает протекторат";
            }
        }
    } else if (prop == "unify_country" || prop == "annex_colony") {
        if (b.overlord_id == actor_id) {
            if (b.autonomy <= 25.0) {
                add_factor("Интеграция подконтрольной колонии (автономия <=25%)", 60);
                summary = "Согласие: колония полностью интегрируется в государство";
            } else {
                add_factor("Высокая автономия колонии (нужно <=25%)", -120);
                summary = "Отказ: сначала снизьте автономию колонии до 25% или ниже";
            }
        } else {
            std::string block_reason;
            if (at_war) {
                add_factor("Состояние войны между странами", -1000);
                block_reason = "Отказ: страны находятся в состоянии войны";
            }
            if (target_gp) {
                add_factor("Великая держава не откажется от суверенитета", -1000);
                if (block_reason.empty()) block_reason = "Отказ: великая держава не откажется от суверенитета";
            }
            add_factor("Национальный суверенитет", -100);

            // 1) Same military alliance for >= 365 days
            if (!same_alliance) {
                add_factor("Мы не состоим в одном военном союзе", -300);
                if (block_reason.empty()) block_reason = "Отказ: мы не состоим в одном союзе";
            } else {
                uint64_t joined = std::max(a.alliance_joined_tick, b.alliance_joined_tick);
                int64_t days_in_alliance = static_cast<int64_t>((sim_tick >= joined ? (sim_tick - joined) : 0) / 12);
                if (days_in_alliance >= 365) {
                    add_factor("Союзники более 365 дней", 45);
                } else {
                    add_factor("В одном союзе менее 365 дней (" + std::to_string(days_in_alliance) + "/365 дн.)", -150);
                    if (block_reason.empty()) {
                        block_reason = "Отказ: союз должен длиться не менее 365 дней (сейчас " + std::to_string(days_in_alliance) + " дн.)";
                    }
                }
            }

            // 2) Relations +90..+100
            if (rel >= 90.0) {
                add_factor("Отличные отношения (+90 и выше)", 45);
            } else {
                add_factor("Недостаточно высокие отношения (нужно +90)", -130);
                if (block_reason.empty()) block_reason = "Отказ: недостаточно высокие отношения (нужно от +90)";
            }

            // 3) Same government form
            if (a.government == b.government) {
                add_factor("Единая форма правления", 25);
            } else {
                add_factor("Разные формы правления", -150);
                if (block_reason.empty()) block_reason = "Отказ: разные формы правления";
            }

            // 4) Shared border
            if (neighbors) {
                add_factor("Общая граница", 20);
            } else {
                add_factor("Нет общей границы", -130);
                if (block_reason.empty()) block_reason = "Отказ: нет общей границы";
            }

            // 5) Partner weaker and smaller
            if (a.gdp_billions > b.gdp_billions * 1.35 && pow_ratio > 1.35) {
                add_factor("Экономическое и военное превосходство инициатора", 20);
            } else {
                add_factor("Государство-партнёр не уступает вам по силе", -170);
                if (block_reason.empty()) block_reason = "Отказ: партнёр слишком силён для слияния";
            }

            if (score < 0) {
                summary = block_reason.empty() ? "Отказ: условия объединения не выполнены" : block_reason;
            } else {
                summary = "Согласие: дружественный союзник готов к объединению";
            }
        }
    } else if (prop == "invite_alliance" || prop == "join_alliance") {
        if (at_war) {
            add_factor("Состояние войны", -1000);
            summary = "Отказ: мы находимся в состоянии войны";
        } else if (!a.wars_with.empty() || !b.wars_with.empty()) {
            add_factor("Активная война (Устав блоков)", -1000);
            summary = "Отказ: вступление в военный блок невозможно во время активной войны";
        } else if (same_alliance) {
            add_factor("Уже состоим в одном союзе", -1000);
            summary = "Уже состоим в одном военном союзе";
        } else {
            add_factor("Базовая осторожность", -35);
            if (prop == "invite_alliance" && b.alliance_id > 0) {
                add_factor("Уже состоит в другом военном блоке", -220);
            }
            int32_t rel_pts = static_cast<int32_t>(std::round(rel * 0.85));
            add_factor("Уровень дипломатических отношений", rel_pts);
            if (a.government == b.government) {
                add_factor("Общая форма правления", 22);
            } else if ((a.government == "democracy" && b.government == "communism") ||
                       (b.government == "democracy" && a.government == "communism")) {
                add_factor("Идеологические противоречия", -28);
            }
            if (neighbors) add_factor("Общие интересы соседей", 12);
            if (b.ai_archetype == "friendly_ally" && actor_id == human_country_id) {
                add_factor("Дружественная политика", 45);
            }
            bool shared_enemy = false;
            for (int32_t e : a.wars_with) {
                if (are_at_war(target_id, e)) { shared_enemy = true; break; }
            }
            if (shared_enemy) add_factor("Общий враг в войне", 55);
            if (target_gp && pow_b > pow_a * 2.5 && rel < 55.0) {
                add_factor("Великая держава не видит выгоды", -45);
            }
            if (score < 0) {
                summary = (prop == "invite_alliance" && b.alliance_id > 0)
                              ? "Отказ: страна уже состоит в другом блоке"
                              : "Отказ: недостаточно высокие отношения для союза";
            } else {
                summary = "Согласие: государство готово заключить союз";
            }
        }
    } else if (prop == "non_aggression") {
        if (at_war) {
            add_factor("Идёт война", -1000);
            summary = "Отказ: сначала заключите мир";
        } else {
            add_factor("Базовая настороженность", -15);
            add_factor("Отношения между странами", static_cast<int32_t>(std::round(rel * 0.7)));
            if (b.ai_archetype == "expansionist" && pow_b > pow_a * 1.2) {
                add_factor("Экспансионистские планы соседа", -40);
            }
            if (score < 0) summary = "Отказ: недостаточно доверия для пакта";
            else summary = "Согласие: готовы подписать пакт о ненападении";
        }
    } else if (prop == "mil_access") {
        if (at_war) {
            add_factor("Идёт война", -1000);
            summary = "Отказ: невозможно открыть границы во время войны";
        } else if (same_alliance || b.overlord_id == actor_id) {
            add_factor("Союзники / протекторат", 100);
            summary = "Согласие: границы открыты для союзных войск";
        } else {
            add_factor("Пограничный контроль", -10);
            add_factor("Отношения между странами", static_cast<int32_t>(std::round(rel * 0.9)));
            if (a.government == b.government) add_factor("Общая форма правления", 14);
            if (b.ai_archetype == "friendly_ally" && actor_id == human_country_id) add_factor("Дружественная политика", 35);
            if (score < 0) summary = "Отказ: государство не доверяет проходу иностранных войск (улучшите отношения)";
            else summary = "Согласие: предоставлено право прохода войск";
        }
    } else if (prop == "make_peace") {
        if (!at_war) {
            add_factor("Мы не воюем", -1000);
            summary = "Страны уже находятся в мире";
        } else {
            add_factor("Желание продолжать войну", -45);
            if (b.capital_occupied_by == actor_id) add_factor("Столица занята противником", 90);
            double lost_frac = 1.0 - (static_cast<double>(b.current_cells) /
                                      std::max<double>(1.0, static_cast<double>(b.starting_cells)));
            if (lost_frac >= 0.20) add_factor("Потери территории", static_cast<int32_t>(lost_frac * 100.0));
            if (pow_ratio >= 1.5) add_factor("Военное превосходство противника", 35);
            uint64_t started = a.war_started_tick.count(target_id) ? a.war_started_tick.at(target_id) : 0;
            int64_t war_days = static_cast<int64_t>((sim_tick >= started ? (sim_tick - started) : 0) / 12);
            if (war_days >= 30) add_factor("Усталость от войны", std::min<int32_t>(55, static_cast<int32_t>(war_days / 2)));
            if (score < 0) summary = "Отказ: противник рассчитывает на победу";
            else summary = "Согласие: противник готов подписать мир";
        }
    }

    int32_t clamped_score = std::clamp(score, -1000, 100);
    bool accepted = (score >= 0);
    const bool target_is_human = is_human_controlled(target_id) && target_id != actor_id;
    if (target_is_human) {
        // NEVER auto-accept for a human player! Must be confirmed explicitly by the target player!
        accepted = false;
        if (prop == "make_colony" && same_alliance) {
            // Keep hard rejection reason
        } else {
            summary = "Ожидание ответа игрока (" + b.name + ") — требуется личное согласие";
        }
    }

    out["accepted"] = accepted;
    out["requires_human_consent"] = target_is_human;
    out["score"] = clamped_score;
    out["summary"] = String::utf8(summary.c_str());
    out["factors"] = factors;
    return out;
}

Dictionary PixelWarSim::cmd_diplomacy_action_ex(int32_t actor_id, int32_t target_id,
                                              const String &action_type, const String &extra) {
    Dictionary out;
    out["ok"] = false;
    out["code"] = String("invalid");
    out["message"] = String("");
    last_diplo_error_msg = String("");

    auto fail = [&](const char *code, const std::string &msg) -> Dictionary {
        out["code"] = String(code);
        out["message"] = String::utf8(msg.c_str());
        last_diplo_error_msg = out["message"];
        return out;
    };

    if (actor_id == target_id) return fail("same_country", "Нельзя применить дипломатическое действие к самому себе.");
    auto ia = countries.find(actor_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end() || !ia->second.alive || !ib->second.alive) {
        return fail("invalid_target", "Целевое государство не найдено или уже не существует.");
    }
    CountryData &a = ia->second;
    CountryData &b = ib->second;
    std::string act = action_type.utf8().get_data();

    if (act == "declare_war") {
        if (are_at_war(actor_id, target_id)) {
            return fail("already_at_war", "Война с государством " + b.name + " уже идёт.");
        }
        if (are_allies(actor_id, target_id)) {
            return fail("same_alliance", "Нельзя объявить войну союзнику по военному блоку (" + b.name + ").");
        }
        if (b.overlord_id == actor_id || a.overlord_id == target_id) {
            return fail("is_subject", "Нельзя объявить войну своей колонии или сюзерену.");
        }
        if (!(sandbox.enabled && sandbox.disable_diplo_cooldowns)) {
            uint64_t pk = pack_country_pair(actor_id, target_id);
            auto trit = truce_until_tick.find(pk);
            if (trit != truce_until_tick.end() && sim_tick < trit->second) {
                int64_t days_rem = std::max<int64_t>(1, static_cast<int64_t>((trit->second - sim_tick + 11ULL) / 12ULL));
                return fail("truce_active", "Действует перемирие с " + b.name + " (осталось " + std::to_string(days_rem) + " дн.).");
            }
        }
        std::string goal = extra.utf8().get_data();
        if (goal != "conquest" && goal != "regime_change" && goal != "colony") goal = "conquest";
        declare_war_internal(actor_id, target_id, true, goal);
        out["ok"] = true;
        out["code"] = String("ok");
        out["message"] = String::utf8(("Объявлена война государству " + b.name + ".").c_str());
        return out;
    }

    const size_t pre_prop_cnt = pending_diplo_proposals.size();
    bool ok = cmd_diplomacy_action(actor_id, target_id, action_type, extra);
    out["ok"] = ok;
    out["pending_consent"] = (pending_diplo_proposals.size() > pre_prop_cnt);
    out["code"] = String(ok ? "ok" : "rejected");
    out["message"] = ok ? (!last_diplo_error_msg.is_empty() ? last_diplo_error_msg : String::utf8("Дипломатическое действие выполнено."))
                        : (!last_diplo_error_msg.is_empty() ? last_diplo_error_msg : String::utf8("Предложение отклонено."));
    return out;
}

bool PixelWarSim::cmd_diplomacy_action(int32_t actor_id, int32_t target_id,
                                       const String &action_type, const String &extra) {
    return execute_diplomacy_action_authorized(actor_id, target_id, action_type.utf8().get_data(), extra.utf8().get_data(), false);
}

bool PixelWarSim::execute_diplomacy_action_authorized(int32_t actor_id, int32_t target_id,
                                                      const std::string &act, const std::string &extra_s,
                                                      bool consent_granted) {
    last_diplo_error_msg = String("");
    if (actor_id == target_id) return false;
    auto ia = countries.find(actor_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end()) return false;
    CountryData &a = ia->second;
    CountryData &b = ib->second;

    auto queue_human_consent = [&](const std::string &summary_ru) -> bool {
        // Deduplicate open identical proposal
        for (const auto &ex : pending_diplo_proposals) {
            if (ex.status == 0 && ex.actor_id == actor_id && ex.target_id == target_id && ex.action_type == act) {
                last_diplo_error_msg = String::utf8(("Предложение (" + summary_ru + ") уже ожидает ответа игрока (" + b.name + ").").c_str());
                return false;
            }
        }
        PendingDiploProposal pr;
        pr.id = next_diplo_prop_id++;
        pr.actor_id = actor_id;
        pr.target_id = target_id;
        pr.action_type = act;
        pr.extra = extra_s;
        pr.summary_ru = summary_ru;
        pr.created_day = total_sim_days;
        pr.expires_day = total_sim_days + 15;
        pr.status = 0;
        pending_diplo_proposals.push_back(std::move(pr));
        geo_net_version++;
        geo_net_dirty = true;
        std::string msg = "Предложение «" + summary_ru + "» отправлено игроку (" + b.name + ") — требуется подтверждение.";
        last_diplo_error_msg = String::utf8(msg.c_str());
        push_event("diplomacy", a.name + " направила предложение (" + summary_ru + ") государству " + b.name,
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    };

    if (act == "improve_relations") {
        // Legacy API compatibility routed strictly through substantive diplomatic delegation + humanitarian package
        // (spends real PP + treasury, records in RelationAnalyzer with diminishing returns — zero points out of thin air!)
        if (are_at_war(actor_id, target_id)) return false;
        if (a.political_power < 25.0) return false;
        const CountryEcoProfile *ea_p = get_eco_ptr(actor_id);
        int64_t pkg_cents = ea_p ? std::min<int64_t>(ea_p->treasury_cents, 4000LL) : 0;
        a.political_power -= 25.0;
        if (pkg_cents > 0) ledger_transfer_money(actor_id, target_id, pkg_cents);
        record_diplomatic_action(actor_id, target_id, DiploActionType::DIPLOMATIC_VISIT, 100, 0);
        record_diplomatic_action(actor_id, target_id, DiploActionType::HUMANITARIAN_AID, 100, 0);
        int rel_now = static_cast<int>(std::round(get_relations_internal(actor_id, target_id)));
        push_event("diplomacy",
                   "Дипломатическая делегация и гуманитарный пакет: " + a.name + " — " + b.name + " (" + (rel_now >= 0 ? "+" : "") + std::to_string(rel_now) + ")",
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "declare_war") {
        if (!a.alive || !b.alive) return false;
        if (are_at_war(actor_id, target_id)) return false;
        if (are_allies(actor_id, target_id)) {
            last_diplo_error_msg = String::utf8(("Нельзя объявить войну союзнику (" + b.name + ").").c_str());
            return false;
        }
        if (b.overlord_id == actor_id || a.overlord_id == target_id) return false;
        if (!(sandbox.enabled && sandbox.disable_diplo_cooldowns)) {
            uint64_t pk = pack_country_pair(actor_id, target_id);
            auto trit = truce_until_tick.find(pk);
            if (trit != truce_until_tick.end() && sim_tick < trit->second) {
                int64_t days_rem = std::max<int64_t>(1, static_cast<int64_t>((trit->second - sim_tick + 11ULL) / 12ULL));
                last_diplo_error_msg = String::utf8(("Действует перемирие с " + b.name + " (осталось " + std::to_string(days_rem) + " дн.).").c_str());
                return false;
            }
        }
        std::string goal = extra_s;
        if (goal != "conquest" && goal != "regime_change" && goal != "colony") goal = "conquest";
        declare_war_internal(actor_id, target_id, true, goal);
        return true;
    } else if (act == "make_peace") {
        if (!are_at_war(actor_id, target_id)) return false;
        if (is_human_controlled(target_id) && !consent_granted) {
            return queue_human_consent("Мирный договор");
        }
        if (!is_human_controlled(target_id) && !consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "make_peace");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }
        auto git = a.war_goals.find(target_id);
        if (git != a.war_goals.end() && git->second == "regime_change" &&
            compute_country_military_power(actor_id) >= compute_country_military_power(target_id)) {
            b.government = a.government;
        }
        end_war_internal(actor_id, target_id);
        b.capital_occupied_by = 0;
        a.capital_occupied_by = 0;
        record_diplomatic_action(actor_id, target_id, DiploActionType::PEACE_SIGNED, 100, 0);
        push_event("peace", "Мирный договор: " + a.name + " — " + b.name,
                   a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "non_aggression") {
        if (are_at_war(actor_id, target_id)) return false;
        if (is_human_controlled(target_id) && !consent_granted) {
            return queue_human_consent("Пакт о ненападении");
        }
        if (!is_human_controlled(target_id) && !consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "non_aggression");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }
        if (std::find(a.non_aggression_with.begin(), a.non_aggression_with.end(), target_id) == a.non_aggression_with.end()) {
            a.non_aggression_with.push_back(target_id);
            b.non_aggression_with.push_back(actor_id);
        }
        adjust_relations_internal(actor_id, target_id, 10.0);
        push_event("diplomacy", "Пакт о ненападении: " + a.name + " — " + b.name, a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "mil_access") {
        if (are_at_war(actor_id, target_id)) return false;
        if (is_human_controlled(target_id) && !consent_granted) {
            return queue_human_consent("Право прохода войск");
        }
        if (!is_human_controlled(target_id) && !consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "mil_access");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }
        if (std::find(a.mil_access_with.begin(), a.mil_access_with.end(), target_id) == a.mil_access_with.end()) {
            a.mil_access_with.push_back(target_id);
            b.mil_access_with.push_back(actor_id);
        }
        invalidate_nav_diplomacy();
        adjust_relations_internal(actor_id, target_id, 6.0);
        push_event("diplomacy", "Право прохода войск: " + a.name + " — " + b.name, b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "revoke_mil_access") {
        auto &ma_a = a.mil_access_with;
        ma_a.erase(std::remove(ma_a.begin(), ma_a.end(), target_id), ma_a.end());
        auto &ma_b = b.mil_access_with;
        ma_b.erase(std::remove(ma_b.begin(), ma_b.end(), actor_id), ma_b.end());
        invalidate_nav_diplomacy();
        adjust_relations_internal(actor_id, target_id, -6.0);
        push_event("diplomacy", "Отозвано право прохода войск: " + a.name + " — " + b.name, b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "invite_alliance") {
        if (are_at_war(actor_id, target_id) || !a.wars_with.empty() || !b.wars_with.empty()) {
            last_diplo_error_msg = String::utf8("Нельзя пригласить в военный блок во время активной войны.");
            return false;
        }
        if (is_human_controlled(target_id) && !consent_granted) {
            std::string aln = (a.alliance_id > 0 && alliances.count(a.alliance_id)) ? alliances[a.alliance_id].name : ("Союз " + a.name);
            return queue_human_consent("Приглашение в военный блок «" + aln + "»");
        }
        if (!is_human_controlled(target_id) && !consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "invite_alliance");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }
        if (a.alliance_id <= 0 || !alliances.count(a.alliance_id)) {
            if (b.alliance_id > 0 && alliances.count(b.alliance_id)) {
                a.alliance_id = b.alliance_id;
                a.alliance_joined_tick = sim_tick;
                auto &nm = alliances[b.alliance_id].members;
                if (std::find(nm.begin(), nm.end(), actor_id) == nm.end()) nm.push_back(actor_id);
                adjust_relations_internal(actor_id, target_id, 20.0);
                palette_dirty = true;
                invalidate_nav_diplomacy();
                push_event("diplo_alliance",
                           a.name + " " + ru_verb(a.name, "присоединился", "присоединилась", "присоединилось", "присоединились") +
                           " к блоку «" + alliances[b.alliance_id].name + "»",
                           a.cap_x, a.cap_y, actor_id, target_id);
                return true;
            }
            cmd_create_alliance(actor_id, String::utf8(("Союз " + a.name).c_str()), "shield", "#3B82F6");
        }
        if (b.alliance_id > 0 && alliances.count(b.alliance_id)) {
            auto &om = alliances[b.alliance_id].members;
            om.erase(std::remove(om.begin(), om.end(), target_id), om.end());
        }
        b.alliance_id = a.alliance_id;
        b.alliance_joined_tick = sim_tick;
        auto &nm = alliances[a.alliance_id].members;
        if (std::find(nm.begin(), nm.end(), target_id) == nm.end()) nm.push_back(target_id);
        adjust_relations_internal(actor_id, target_id, 20.0);
        palette_dirty = true;
        invalidate_nav_diplomacy();
        push_event("diplo_alliance",
                   b.name + " " + ru_verb(b.name, "присоединился", "присоединилась", "присоединилось", "присоединились") +
                   " к блоку «" + alliances[a.alliance_id].name + "»",
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "join_alliance") {
        if (are_at_war(actor_id, target_id) || !a.wars_with.empty() || !b.wars_with.empty()) {
            last_diplo_error_msg = String::utf8("Нельзя вступить в военный блок во время активной войны.");
            return false;
        }
        if (b.alliance_id <= 0 || !alliances.count(b.alliance_id)) return false;
        if (is_human_controlled(target_id) && !consent_granted) {
            return queue_human_consent("Заявка на вступление в блок «" + alliances[b.alliance_id].name + "»");
        }
        if (!is_human_controlled(target_id) && !consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "join_alliance");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }
        if (a.alliance_id > 0 && alliances.count(a.alliance_id)) {
            auto &om = alliances[a.alliance_id].members;
            om.erase(std::remove(om.begin(), om.end(), actor_id), om.end());
        }
        a.alliance_id = b.alliance_id;
        a.alliance_joined_tick = sim_tick;
        auto &nm = alliances[b.alliance_id].members;
        if (std::find(nm.begin(), nm.end(), actor_id) == nm.end()) nm.push_back(actor_id);
        adjust_relations_internal(actor_id, target_id, 20.0);
        palette_dirty = true;
        invalidate_nav_diplomacy();
        push_event("diplo_alliance",
                   a.name + " " + ru_verb(a.name, "присоединился", "присоединилась", "присоединилось", "присоединились") +
                   " к блоку «" + alliances[b.alliance_id].name + "»",
                   a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "leave_alliance") {
        Dictionary lr = cmd_leave_alliance(actor_id, a.alliance_id);
        last_diplo_error_msg = lr.get("message", String(""));
        return static_cast<bool>(lr.get("ok", false));
    } else if (act == "make_colony") {
        // STRICT INVARIANT: NEVER allow turning an ally into a colony OR forcing a human player without explicit consent!
        if (are_allies(actor_id, target_id)) {
            last_diplo_error_msg = String::utf8("Отказ: нельзя превращать союзника по военному блоку в колонию.");
            push_event("diplo_rejected", b.name + ": нельзя сделать союзника по блоку колонией", b.cap_x, b.cap_y, actor_id, target_id);
            return false;
        }
        if (is_human_controlled(target_id) && !consent_granted) {
            return queue_human_consent("Протекторат (стать колонией " + a.name + ")");
        }
        if (!consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "make_colony");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }
        b.overlord_id = actor_id;
        b.autonomy = 45.0;
        b.rebellion_risk = 25.0;
        b.capital_occupied_by = 0;
        end_war_internal(actor_id, target_id);
        if (a.alliance_id > 0 && alliances.count(a.alliance_id)) {
            if (b.alliance_id > 0 && b.alliance_id != a.alliance_id && alliances.count(b.alliance_id)) {
                auto &om = alliances[b.alliance_id].members;
                om.erase(std::remove(om.begin(), om.end(), target_id), om.end());
            }
            // End any conflicting wars with members of the new alliance so internal bloc wars NEVER happen!
            for (int32_t m : alliances[a.alliance_id].members) {
                if (m != target_id && are_at_war(target_id, m)) end_war_internal(target_id, m);
            }
            b.alliance_id = a.alliance_id;
            b.alliance_joined_tick = sim_tick;
            auto &nm = alliances[a.alliance_id].members;
            if (std::find(nm.begin(), nm.end(), target_id) == nm.end()) nm.push_back(target_id);
        }
        palette_dirty = true;
        invalidate_nav_diplomacy();
        push_event("colony",
                   b.name + " " + ru_verb(b.name, "стал", "стала", "стало", "стали") + " колонией (" + a.name + ")",
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "unify_country" || act == "annex_colony") {
        // STRICT INVARIANT: NEVER annex a live human player's country without explicit personal confirmation!
        if (is_human_controlled(target_id) && !consent_granted) {
            return queue_human_consent((act == "annex_colony") ? ("Интеграция / аннексия в состав " + a.name) : ("Объединение держав с " + a.name));
        }
        if (act == "annex_colony" && b.overlord_id != actor_id) {
            last_diplo_error_msg = String::utf8("Отказ: государство не является вашей колонией.");
            return false;
        }
        if (!consent_granted) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, act.c_str());
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", String::utf8("Отказ"))).utf8().get_data();
                last_diplo_error_msg = String::utf8(reason.c_str());
                push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
                return false;
            }
        }

        std::string new_name = extra_s;
        if (!new_name.empty()) a.name = new_name;

        for (size_t i = 0; i < cell_owner.size(); ++i) {
            if (cell_owner[i] == static_cast<uint16_t>(target_id)) {
                cell_owner[i] = static_cast<uint16_t>(actor_id);
                a.current_cells++;
                if (b.current_cells > 0) b.current_cells--;
                active_captures.erase(static_cast<uint32_t>(i));
                if (i < cell_capture_prog.size()) cell_capture_prog[i] = 0u;
                mark_cell_dirty(static_cast<uint32_t>(i), true);
            }
        }
        for (auto &rkv : regions) {
            if (rkv.second.owner_id == target_id) {
                rkv.second.owner_id = actor_id;
                rkv.second.is_capital = false;
                net_dirty_regions.insert(rkv.first);
            }
        }
        for (UnitData &u : units.dense()) {
            if (u.country_id == target_id) {
                u.country_id = actor_id;
                u.lasso_order_id = 0;
            }
        }
        merge_annexed_country_economy(actor_id, target_id, true);
        a.gdp_billions += b.gdp_billions;
        a.manpower += b.manpower;
        a.res_enriched_uranium += b.res_enriched_uranium;
        a.nukes_tactical += b.nukes_tactical;
        a.nukes_strategic += b.nukes_strategic;

        b.alive = false;
        b.overlord_id = 0;
        if (b.alliance_id > 0 && alliances.count(b.alliance_id)) {
            auto &om = alliances[b.alliance_id].members;
            om.erase(std::remove(om.begin(), om.end(), target_id), om.end());
            b.alliance_id = 0;
        }
        end_war_internal(actor_id, target_id);
        b.wars_with.clear();
        recompute_country_aggregates();
        refresh_country_daily_income_preview(actor_id);
        neighbors_dirty = true;
        supply_dirty = true;
        push_event("unification",
                   a.name + " и " + b.name + " объединились в единую державу",
                   a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "lend_lease") {
        const CountryEcoProfile *ea_ll = get_eco_ptr(actor_id);
        if (!ea_ll || ea_ll->treasury_cents < 25000LL) return false;
        ledger_transfer_money(actor_id, target_id, 25000LL);
        int64_t st_send = std::min<int64_t>(ea_ll->stock[static_cast<size_t>(CommodityId::STEEL)], 40LL * QTY_SCALE);
        if (st_send > 0) ledger_transfer_commodity(actor_id, target_id, static_cast<uint16_t>(CommodityId::STEEL), st_send);
        record_diplomatic_action(actor_id, target_id, DiploActionType::AID_ACCEPTED_FULL, 110, 0);
        push_event("diplomacy", "Военная помощь (ленд-лиз): " + a.name + " -> " + b.name,
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    }
    return false;
}

bool PixelWarSim::cmd_suppress_colony(int32_t overlord_id, int32_t colony_id) {
    auto io = countries.find(overlord_id);
    auto ic = countries.find(colony_id);
    if (io == countries.end() || ic == countries.end()) return false;
    if (ic->second.overlord_id != overlord_id) return false;
    if (!ledger_consume_money(overlord_id, 18000LL)) return false;
    ic->second.rebellion_risk = std::max(0.0, ic->second.rebellion_risk - 32.0);
    ic->second.autonomy = std::max(0.0, ic->second.autonomy - 15.0);
    push_event("diplomacy", "Беспорядки подавлены: " + ic->second.name + " (" + io->second.name + ")",
               ic->second.cap_x, ic->second.cap_y, overlord_id, colony_id);
    return true;
}

bool PixelWarSim::cmd_set_government_and_laws(int32_t country_id, const String &gov,
                                              int32_t conscription_law, int32_t tax_law) {
    auto it = countries.find(country_id);
    if (it == countries.end()) return false;
    CountryData &c = it->second;
    std::string g = gov.utf8().get_data();
    if (g == "democracy" || g == "authoritarian" || g == "communism" ||
        g == "monarchy" || g == "technocracy" || g == "theocracy") {
        if (c.government != g) {
            c.government = g;
            c.stability = std::max(20.0, c.stability - 8.0);
        }
    }
    if (conscription_law >= 0 && conscription_law <= 4) {
        c.conscription_law = conscription_law;
        static constexpr double kConscRate[5] = {0.015, 0.030, 0.055, 0.095, 0.160};
        int64_t target_mp = static_cast<int64_t>(static_cast<double>(c.total_population) * kConscRate[conscription_law]);
        if (target_mp > c.manpower) c.manpower = target_mp;
    }
    if (tax_law >= 0 && tax_law <= 4) {
        c.tax_law = tax_law;
    }
    return true;
}

bool PixelWarSim::is_border_cell_adjacent_to(uint32_t idx, int32_t country_id) const {
    int x = static_cast<int>(idx % grid_w);
    int y = static_cast<int>(idx / grid_w);
    auto matches = [&](int nx, int ny) {
        if (ny < 0 || ny >= grid_h || grid_w <= 0) return false;
        nx = wrap_ix(nx);
        size_t nidx = static_cast<size_t>(ny) * static_cast<size_t>(grid_w) + static_cast<size_t>(nx);
        if (cell_terrain[nidx] == 0) return false;
        int32_t o = cell_owner[nidx];
        return o == country_id || are_allies(country_id, o) || has_military_access(country_id, o);
    };
    if (matches(x - 1, y) || matches(x + 1, y) || matches(x, y - 1) || matches(x, y + 1)) {
        return true;
    }
    // 8-connected diagonal land contact prevents troops from stalling on 1px diagonal peninsulas, mountain passes & coastlines!
    return matches(x - 1, y - 1) || matches(x + 1, y - 1) || matches(x - 1, y + 1) || matches(x + 1, y + 1);
}

void PixelWarSim::recompute_supply_encirclements() {
    // Ultra-fast 1/4-res BFS with preallocated flat scratch buffers (ZERO per-call heap allocations!)
    const size_t csz = std::max<size_t>(1, country_by_id.size());
    scratch_sup_warring.assign(csz, 0u);
    bool any_warring = false;
    for (const CountryData *c : countries_dense) {
        if (c->alive && !c->wars_with.empty() && c->id > 0 && static_cast<size_t>(c->id) < csz) {
            scratch_sup_warring[static_cast<size_t>(c->id)] = 1u;
            any_warring = true;
        }
    }
    if (!any_warring) return;

    const int step = (grid_w >= 2048) ? 4 : ((grid_w >= 1024) ? 2 : 1);
    const int sw = (grid_w + step - 1) / step;
    const int sh = (grid_h + step - 1) / step;
    const size_t s_total = static_cast<size_t>(sw) * static_cast<size_t>(sh);
    scratch_sup_lo.assign(s_total, 0u);
    scratch_own_lo.assign(s_total, 0u);
    scratch_sup_q.clear();

    for (int sy = 0; sy < sh; ++sy) {
        int gy = std::min(grid_h - 1, sy * step);
        const size_t grow = static_cast<size_t>(gy) * static_cast<size_t>(grid_w);
        const size_t srow = static_cast<size_t>(sy) * static_cast<size_t>(sw);
        for (int sx = 0; sx < sw; ++sx) {
            int gx = std::min(grid_w - 1, sx * step);
            uint16_t o = cell_owner[grow + static_cast<size_t>(gx)];
            scratch_own_lo[srow + static_cast<size_t>(sx)] = (o < csz && scratch_sup_warring[o]) ? o : 0u;
        }
    }

    for (const RegionData *rp : regions_dense) {
        const RegionData &r = *rp;
        if (r.owner_id <= 0 || static_cast<size_t>(r.owner_id) >= csz || !scratch_sup_warring[static_cast<size_t>(r.owner_id)]) continue;
        if (!r.is_capital && r.infrastructure < 5) continue;
        int sx = std::clamp(static_cast<int>(r.cx) / step, 0, sw - 1);
        int sy = std::clamp(static_cast<int>(r.cy) / step, 0, sh - 1);
        uint32_t sidx = static_cast<uint32_t>(sy * sw + sx);
        if (scratch_own_lo[sidx] == static_cast<uint16_t>(r.owner_id) && !scratch_sup_lo[sidx]) {
            scratch_sup_lo[sidx] = 1u;
            scratch_sup_q.push_back(sidx);
        }
    }

    static constexpr int kDx[4] = {-1, 1, 0, 0};
    static constexpr int kDy[4] = {0, 0, -1, 1};
    size_t q_head = 0;
    while (q_head < scratch_sup_q.size()) {
        uint32_t cur = scratch_sup_q[q_head++];
        uint16_t owner = scratch_own_lo[cur];
        int x = static_cast<int>(cur % static_cast<uint32_t>(sw));
        int y = static_cast<int>(cur / static_cast<uint32_t>(sw));
        for (int d = 0; d < 4; ++d) {
            int ny = y + kDy[d];
            if (ny < 0 || ny >= sh) continue;
            int nx = (x + kDx[d] + sw) % sw;
            uint32_t nidx = static_cast<uint32_t>(ny * sw + nx);
            if (!scratch_sup_lo[nidx] && scratch_own_lo[nidx] == owner) {
                scratch_sup_lo[nidx] = 1u;
                scratch_sup_q.push_back(nidx);
            }
        }
    }

    // Only write back cells owned by warring nations (skipping peaceful cells completely!)
    for (int sy = 0; sy < sh; ++sy) {
        const size_t srow = static_cast<size_t>(sy) * static_cast<size_t>(sw);
        for (int sx = 0; sx < sw; ++sx) {
            uint16_t w_own = scratch_own_lo[srow + static_cast<size_t>(sx)];
            if (w_own == 0) continue;
            bool now_sup = (scratch_sup_lo[srow + static_cast<size_t>(sx)] != 0);
            int y0 = sy * step;
            int y1 = std::min(grid_h, y0 + step);
            int x0 = sx * step;
            int x1 = std::min(grid_w, x0 + step);
            for (int gy = y0; gy < y1; ++gy) {
                const size_t grow = static_cast<size_t>(gy) * static_cast<size_t>(grid_w);
                for (int gx = x0; gx < x1; ++gx) {
                    size_t idx = grow + static_cast<size_t>(gx);
                    if (cell_owner[idx] == w_own && is_cell_supplied(idx) != now_sup) {
                        set_cell_supplied(idx, now_sup);
                        mark_cell_dirty(static_cast<uint32_t>(idx));
                    }
                }
            }
        }
    }
}

void PixelWarSim::step_calendar() {
    if (sim_tick % 12 != 0) return;
    game_day++;
    static constexpr int kDaysInMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (game_day > kDaysInMonth[(game_month - 1) % 12]) {
        game_day = 1;
        game_month++;
        if (game_month > 12) {
            game_month = 1;
            game_year++;
        }
    }
}

void PixelWarSim::step_economy_and_demographics() {
    if (!geo_economy_initialized) init_geo_economy_for_world(false);
    const uint64_t phase = sim_tick % 12ULL;
    if (phase == 0ULL) {
        step_economy_day_prepare();
    } else if (phase >= 1ULL && phase <= 8ULL) {
        step_economy_country_slice(static_cast<int32_t>(phase - 1ULL), 8);
    } else if (phase == 9ULL) {
        step_trade_and_banking_daily();
        step_world_market_prices_daily();
    } else if (phase == 10ULL) {
        step_geo_economic_ai_slice();
    } else {
        step_diplomacy_and_aid_daily();
        geo_net_dirty = true;
    }
}

void PixelWarSim::step_research_and_nukes() {
    if (sim_tick % 6 != 3) return;

    const size_t csz = std::max<size_t>(1, country_by_id.size());
    scratch_silos_by_cid.assign(csz, 0);
    for (const RegionData *rp : regions_dense) {
        if (rp->nuclear_silos > 0 && rp->owner_id > 0 && static_cast<size_t>(rp->owner_id) < csz) {
            scratch_silos_by_cid[static_cast<size_t>(rp->owner_id)] += rp->nuclear_silos;
        }
    }

    for (CountryData *cp : countries_dense) {
        CountryData &c = *cp;
        if (!c.alive) continue;

        double speed = compute_country_research_speed(c);

        if (!c.active_research_id.empty() && tech_index.count(c.active_research_id)) {
            const TechDef &td = tech_catalog[tech_index[c.active_research_id]];
            c.research_progress += speed;
            if (c.research_progress >= td.cost) {
                c.completed_techs.push_back(td.id);
                c.active_research_id.clear();
                c.active_research_by.clear();
                c.research_progress = 0.0;
                if (is_human_controlled(c.id)) {
                    push_event("research", "Исследование завершено: " + td.name,
                               c.cap_x, c.cap_y, c.id);
                }
                // Auto-promote next eligible research from 4-slot queue!
                for (auto qit = c.research_queue.begin(); qit != c.research_queue.end(); ) {
                    auto tit = tech_index.find(*qit);
                    if (tit == tech_index.end() || has_tech(c, *qit)) {
                        qit = c.research_queue.erase(qit);
                        continue;
                    }
                    bool pre_ok = true;
                    for (const auto &pre : tech_catalog[tit->second].prereqs) {
                        if (!has_tech(c, pre)) { pre_ok = false; break; }
                    }
                    if (pre_ok) {
                        c.active_research_id = *qit;
                        c.research_queue.erase(qit);
                        break;
                    }
                    ++qit;
                }
            }
        } else if (!c.research_queue.empty()) {
            for (auto qit = c.research_queue.begin(); qit != c.research_queue.end(); ) {
                auto tit = tech_index.find(*qit);
                if (tit == tech_index.end() || has_tech(c, *qit)) {
                    qit = c.research_queue.erase(qit);
                    continue;
                }
                bool pre_ok = true;
                for (const auto &pre : tech_catalog[tit->second].prereqs) {
                    if (!has_tech(c, pre)) { pre_ok = false; break; }
                }
                if (pre_ok) {
                    c.active_research_id = *qit;
                    c.research_queue.erase(qit);
                    break;
                }
                ++qit;
            }
        }

        if (has_tech(c, "nuc_enrichment") && c.res_power >= -10.0) {
            const CountryEcoProfile *ep = get_eco_ptr(c.id);
            const uint16_t ku = static_cast<uint16_t>(CommodityId::URANIUM);
            if (ep && ep->stock[ku] >= 120LL) {
                int silos_e = (c.id > 0 && static_cast<size_t>(c.id) < csz) ? scratch_silos_by_cid[static_cast<size_t>(c.id)] : 0;
                ledger_consume_commodity(c.id, ku, 40LL);
                c.res_enriched_uranium += 0.85 + std::min(1.0, static_cast<double>(silos_e) * 0.25);
                // Reactor breeding produces real Plutonium-239 (Pu, #94) for strategic warheads!
                ledger_add_commodity(c.id, static_cast<uint16_t>(CommodityId::PLUTONIUM), 12LL);
            }
        }
        if (has_tech(c, "nuc_warheads") && c.res_enriched_uranium >= 18.0) {
            int silos = (c.id > 0 && static_cast<size_t>(c.id) < csz) ? scratch_silos_by_cid[static_cast<size_t>(c.id)] : 0;
            bool want_icbm = has_tech(c, "nuc_icbm") && silos > 0 && (c.nukes_strategic <= c.nukes_tactical);
            if (want_icbm) {
                if (c.res_enriched_uranium >= 26.0) {
                    const CountryEcoProfile *ep = get_eco_ptr(c.id);
                    const uint16_t kpu = static_cast<uint16_t>(CommodityId::PLUTONIUM);
                    const uint16_t kti = static_cast<uint16_t>(CommodityId::TITANIUM_ALLOY);
                    if (ep && ep->stock[kpu] >= 100LL) {
                        ledger_consume_commodity(c.id, kpu, 100LL);
                        c.res_enriched_uranium -= 18.0; // Plutonium core saves enriched uranium!
                    } else {
                        c.res_enriched_uranium -= 26.0;
                    }
                    if (ep && ep->stock[kti] >= 200LL) {
                        ledger_consume_commodity(c.id, kti, 200LL);
                    }
                    c.nukes_strategic++;
                }
            } else {
                c.res_enriched_uranium -= 18.0;
                c.nukes_tactical++;
            }
        }
    }
}

void PixelWarSim::step_wartime_ai_country(CountryData &c, size_t csz) {
    if (c.wars_with.empty() || !c.alive) return;
    if (ai_country_states.size() < csz) ai_country_states.resize(csz);
    CountryAiState &st = ai_country_states[static_cast<size_t>(c.id)];
    const float sc = grid_scale_factor();

    // 1) Clean dead war targets & select primary enemy
    int32_t primary_enemy = 0;
    for (size_t wi = 0; wi < c.wars_with.size(); ) {
        int32_t eid = c.wars_with[wi];
        CountryData *ecp = get_country_ptr(eid);
        if (!ecp || !ecp->alive) {
            end_war_internal(c.id, eid);
            continue;
        }
        if (primary_enemy == 0 || is_human_controlled(eid)) primary_enemy = eid;
        ++wi;
    }
    if (primary_enemy == 0 || c.wars_with.empty()) return;
    st.primary_enemy_id = primary_enemy;

    // 2) Single O(units) pass: scan own forces AND invading/bordering enemy threat vector + enemy artillery!
    std::vector<UnitData *> my_ground;
    std::vector<UnitData *> my_healthy;
    std::vector<UnitData *> my_armor_fast;
    std::vector<UnitData *> my_artillery;
    std::vector<UnitData *> my_infantry;
    my_ground.reserve(48);

    double my_power = 0.0;
    int my_inf_cnt = 0, my_arm_cnt = 0, my_art_cnt = 0;

    double thr_wsum = 0.0, thr_xsum = 0.0, thr_ysum = 0.0;
    float closest_en_d2 = 1e30f;
    float closest_en_x = -1.0f, closest_en_y = -1.0f;
    float closest_art_d2 = 1e30f;
    float best_art_x = -1.0f, best_art_y = -1.0f;
    int32_t en_total = 0, en_inf = 0, en_arm = 0, en_art = 0;
    float en_pow = 0.0f;
    const float theater_r2 = (145.0f * sc) * (145.0f * sc);

    for (UnitData &u : units.dense()) {
        if (u.hp <= 0.0f) continue;
        if (u.country_id == c.id) {
            if (u.domain == 0 && u.garrison_base_id == 0) {
                my_ground.push_back(&u);
                if (u.cached_is_artillery) my_art_cnt++;
                else if (u.cached_is_armor || u.type_id == "motorized") my_arm_cnt++;
                else my_inf_cnt++;
                my_power += static_cast<double>((u.attack + u.defense) * std::max(0.2f, u.hp / std::max(1.0f, u.max_hp)));
            }
        } else if (u.domain == 0 && u.garrison_base_id == 0 && are_at_war(c.id, u.country_id)) {
            int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
            uint16_t own_here = cell_owner[static_cast<size_t>(uy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ux)];
            float dcap_x = u.x - c.cap_x;
            float dcap_y = u.y - c.cap_y;
            float dcap2 = dcap_x * dcap_x + dcap_y * dcap_y;
            bool on_my_land = (own_here == static_cast<uint16_t>(c.id));
            bool near_border = false;
            if (!on_my_land) {
                if (dcap2 <= theater_r2) {
                    near_border = true;
                } else {
                    // Also check distance to ANY owned region (critical for wide countries like Turkey, Russia, USA, China!)
                    const float reg_alert_r2 = (72.0f * sc) * (72.0f * sc);
                    for (const RegionData *mrp : regions_dense) {
                        if (!mrp || mrp->owner_id != c.id) continue;
                        float rdx = u.x - mrp->cx;
                        float rdy = u.y - mrp->cy;
                        if (rdx * rdx + rdy * rdy <= reg_alert_r2) {
                            near_border = true;
                            break;
                        }
                    }
                }
            }
            if (!on_my_land && !near_border) continue;

            en_total++;
            float upow = (u.attack + u.defense) * std::max(0.25f, u.hp / std::max(1.0f, u.max_hp));
            en_pow += upow;
            if (u.cached_is_artillery) {
                en_art++;
                if (dcap2 < closest_art_d2) {
                    closest_art_d2 = dcap2;
                    best_art_x = u.x;
                    best_art_y = u.y;
                }
            } else if (u.cached_is_armor || u.type_id == "motorized") {
                en_arm++;
            } else {
                en_inf++;
            }

            // Weight invading spearheads (especially those inside our territory or closest to capital)
            double w = (on_my_land ? 3.0 : 1.0) * (1.0 + 180.0 / (20.0 + std::sqrt(static_cast<double>(dcap2))));
            thr_wsum += w;
            thr_xsum += static_cast<double>(u.x) * w;
            thr_ysum += static_cast<double>(u.y) * w;
            if (dcap2 < closest_en_d2) {
                closest_en_d2 = dcap2;
                closest_en_x = u.x;
                closest_en_y = u.y;
            }
        }
    }

    const CountryData *ecp = get_country_ptr(primary_enemy);
    if (thr_wsum > 0.0) {
        st.threat_x = static_cast<float>(thr_xsum / thr_wsum);
        st.threat_y = static_cast<float>(thr_ysum / thr_wsum);
    } else if (ecp) {
        st.threat_x = ecp->cap_x;
        st.threat_y = ecp->cap_y;
    } else {
        st.threat_x = c.cap_x;
        st.threat_y = c.cap_y;
    }
    st.enemy_art_x = best_art_x;
    st.enemy_art_y = best_art_y;
    st.enemy_total_near = en_total;
    st.enemy_inf_near = en_inf;
    st.enemy_arm_near = en_arm;
    st.enemy_art_near = en_art;
    st.enemy_near_power = en_pow;

    const bool losing_land = (st.last_cells_snapshot > 0 && c.current_cells + 4 < st.last_cells_snapshot);
    st.last_cells_snapshot = c.current_cells;
    st.under_invasion = (en_total >= 3) || losing_land || (c.capital_occupied_by > 0) ||
                        (en_pow > static_cast<float>(my_power) * 0.65f && en_total >= 1);
    st.last_eval_tick = sim_tick;

    // 3) Identify threatened frontline region (for bunkers/defense) & safe rear staging region (for spawns/recovery)
    int32_t cap_reg_id = -1;
    int32_t threat_reg_id = -1;
    int32_t safe_rear_reg_id = -1;
    float best_thr_reg_d2 = 1e30f;
    float best_rear_score = -1e18f;

    bool has_mainland_region = false;
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id == c.id && rp->cell_count >= 55) { has_mainland_region = true; break; }
    }
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id != c.id) continue;
        if (rp->is_capital) cap_reg_id = rp->id;
        const bool is_tiny_island = has_mainland_region && (rp->cell_count < 55) &&
                                    (count_local_land_cells(static_cast<int32_t>(std::round(rp->cx)), static_cast<int32_t>(std::round(rp->cy)), 12) < 95);
        float dx = rp->cx - st.threat_x;
        float dy = rp->cy - st.threat_y;
        float d2 = dx * dx + dy * dy;
        if (!is_tiny_island && d2 < best_thr_reg_d2) {
            best_thr_reg_d2 = d2;
            threat_reg_id = rp->id;
        }
        // Safe rear spawn/staging city: NEVER dump entire wartime army onto a tiny detached island (e.g. Jeju)!
        float d = std::sqrt(std::max(1.0f, d2));
        float rscore = -std::fabs(d - 24.0f * sc) + (rp->is_capital ? 8.0f : 0.0f) + static_cast<float>(rp->mil_factories) * 1.5f;
        if (d < 8.0f * sc) rscore -= 40.0f;
        if (is_tiny_island) rscore -= 220.0f;
        if (rscore > best_rear_score) {
            best_rear_score = rscore;
            safe_rear_reg_id = rp->id;
        }
    }
    st.threatened_region_id = (threat_reg_id > 0) ? threat_reg_id : cap_reg_id;
    int32_t spawn_reg_id = (safe_rear_reg_id > 0) ? safe_rear_reg_id : st.threatened_region_id;

    // 4) HONEST WARTIME ECONOMY: mobilization (cooldown + stability floor!), frontier fortifications & budget-aware training (ZERO CHEATS!)
    int64_t core_pop_ai = 0;
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id == c.id) {
            bool is_occ = (rp->core_owner_id > 0 && rp->owner_id != rp->core_owner_id);
            core_pop_ai += is_occ ? static_cast<int64_t>(std::llround(static_cast<double>(rp->population) * 0.15)) : rp->population;
        }
    }
    const double cur_mob_ratio = static_cast<double>(c.manpower + c.cached_army_personnel + c.pending_mobilization) /
                                 std::max<double>(1.0, static_cast<double>(std::max<int64_t>(1, core_pop_ai)));
    if (c.manpower < 180000 && c.pending_mobilization == 0 && core_pop_ai > 350000 &&
        c.stability >= 38.0 && cur_mob_ratio < 0.12 && (total_sim_days - st.last_mob_day >= 45)) {
        int64_t max_add = static_cast<int64_t>(std::floor(static_cast<double>(core_pop_ai) * 0.035));
        int64_t mob_req = std::clamp<int64_t>(max_add, 45000, (c.gdp_billions >= 250.0) ? 350000 : 140000);
        if (cmd_mobilize_citizens(c.id, mob_req)) {
            st.last_mob_day = total_sim_days;
        }
    }

    int active_builds = 0;
    int pending_mil_builds = 0;
    for (const auto &co : construction_queue) {
        if (co.country_id == c.id) {
            active_builds++;
            if (co.building_type == "mil_factory") pending_mil_builds += std::max(1, co.count);
        }
    }
    int32_t econ_sup_cap = compute_country_econ_supply_cap(c, core_pop_ai);
    if (active_builds < 2 && c.treasury > 340.0 && c.daily_income > -10.0 && st.threatened_region_id > 0) {
        RegionData *trp = get_region_ptr(st.threatened_region_id);
        RegionData *crp = (cap_reg_id > 0) ? get_region_ptr(cap_reg_id) : nullptr;
        if (st.under_invasion && trp && trp->bunkers < 4) {
            cmd_build_in_region(c.id, trp->id, "bunker", 1);
        } else if (st.under_invasion && crp && crp->bunkers < 4) {
            cmd_build_in_region(c.id, crp->id, "bunker", 1);
        } else if (c.res_steel < 160.0 && spawn_reg_id > 0) {
            cmd_build_in_region(c.id, spawn_reg_id, "steel_mine", 1);
        } else if (c.res_tungsten < 35.0 && spawn_reg_id > 0) {
            cmd_build_in_region(c.id, spawn_reg_id, "tungsten_mine", 1);
        } else if (c.res_oil < 90.0 && spawn_reg_id > 0) {
            cmd_build_in_region(c.id, spawn_reg_id, "oil_well", 1);
        } else if (c.res_power < 0.0 && spawn_reg_id > 0) {
            cmd_build_in_region(c.id, spawn_reg_id, "power_plant", 1);
        } else if (st.enemy_art_near >= 2 && trp && trp->aa_batteries < 2 && c.res_tungsten >= 20.0) {
            cmd_build_in_region(c.id, trp->id, "aa_battery", 1);
        } else if (spawn_reg_id > 0 && c.treasury > 650.0 && c.daily_income > 15.0 &&
                   (c.cached_mil_factories + pending_mil_builds) < std::max(4, econ_sup_cap - 1)) {
            cmd_build_in_region(c.id, spawn_reg_id, "mil_factory", 1);
        }
    }

    // Honest wartime production: strictly respects economic supply cap, budget/upkeep brake & shared assembly queue!
    int my_total_u = scratch_ai_unit_cnt[static_cast<size_t>(c.id)];
    int my_queued = scratch_ai_queued_cnt[static_cast<size_t>(c.id)];
    int sup_lim = compute_country_supply_limit(c.id);
    int war_cap = std::clamp(sup_lim + ((st.under_invasion && c.gdp_billions >= 350.0) ? 2 : 0), 4, 52);
    const uint64_t min_train_cd = (c.gdp_billions < 150.0) ? 24ULL : ((c.gdp_billions < 450.0) ? 15ULL : 9ULL);
    const bool budget_healthy = (c.daily_income >= -15.0 && c.treasury > 280.0);
    const bool budget_critical = (c.daily_income < -40.0 || c.treasury < 180.0);
    const bool emergency_inf_only = (my_total_u < std::max(3, sup_lim / 2)) && (c.treasury > 130.0);
    int trains_this_eval = 0;
    const int max_trains_eval = (st.under_invasion && c.gdp_billions >= 250.0) ? 2 : 1;
    if ((sim_tick >= st.last_train_tick + min_train_cd) && (!budget_critical || emergency_inf_only)) {
        while ((my_total_u + my_queued) < war_cap && trains_this_eval < max_trains_eval &&
               c.treasury > 140.0 && spawn_reg_id > 0) {
            int tot_g = std::max(1, my_inf_cnt + my_arm_cnt + my_art_cnt);
            float art_ratio = static_cast<float>(my_art_cnt) / static_cast<float>(tot_g);
            float arm_ratio = static_cast<float>(my_arm_cnt) / static_cast<float>(tot_g);
            const bool small_econ = (c.gdp_billions < 150.0);
            float want_art = small_econ ? 0.14f : ((en_art >= 2 || en_inf >= 12) ? 0.22f : 0.16f);
            float want_arm = small_econ ? 0.18f : ((en_art >= 2) ? 0.30f : ((en_inf >= 12) ? 0.26f : 0.22f));

            int64_t tid_res = -1;
            if (budget_healthy && !emergency_inf_only) {
                if (art_ratio < want_art && my_inf_cnt >= 3) {
                    tid_res = cmd_train_unit(c.id, "mlrs", spawn_reg_id, "");
                    if (tid_res < 0) tid_res = cmd_train_unit(c.id, "artillery", spawn_reg_id, "");
                    if (tid_res >= 0) my_art_cnt++;
                }
                if (tid_res < 0 && arm_ratio < want_arm && my_inf_cnt >= 2) {
                    if (!small_econ) {
                        tid_res = cmd_train_unit(c.id, "mbt", spawn_reg_id, "");
                    }
                    if (tid_res < 0) tid_res = cmd_train_unit(c.id, "medium_tank", spawn_reg_id, "");
                    if (tid_res < 0) tid_res = cmd_train_unit(c.id, "light_tank", spawn_reg_id, "");
                    if (tid_res < 0) tid_res = cmd_train_unit(c.id, "ifv", spawn_reg_id, "");
                    if (tid_res < 0) tid_res = cmd_train_unit(c.id, "motorized", spawn_reg_id, "");
                    if (tid_res >= 0) my_arm_cnt++;
                }
            }
            if (tid_res < 0) {
                tid_res = cmd_train_unit(c.id, "infantry", spawn_reg_id, "");
                if (tid_res >= 0) my_inf_cnt++;
            }
            if (tid_res < 0) break; // Honestly out of treasury/steel/manpower/production lines
            my_queued++;
            trains_this_eval++;
            st.last_train_tick = sim_tick;
        }
    }

    // 5) ECHELON ROTATION / RECOVERY & FORCE CLASSIFICATION
    // Find nearest safe recovery point (operational military base or safe rear city)
    float rec_x = c.cap_x, rec_y = c.cap_y;
    int32_t rec_base_id = 0;
    if (const RegionData *srp = get_region_ptr(spawn_reg_id)) {
        rec_x = srp->cx; rec_y = srp->cy;
    }
    for (const BaseObstacle &mb : active_base_obstacles) {
        if (mb.owner_id == c.id) {
            float d_thr = std::hypot(mb.x - st.threat_x, mb.y - st.threat_y);
            if (d_thr >= 20.0f * sc) {
                rec_x = mb.x; rec_y = mb.y; rec_base_id = mb.id;
                break;
            }
        }
    }

    int healthy_total = 0;
    for (UnitData *u : my_ground) {
        if (u->combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) continue;
        if (u->hp >= u->max_hp * 0.40f && u->org >= 26.0f) healthy_total++;
    }

    for (UnitData *u : my_ground) {
        if (u->combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) continue;
        if (u->ai_role == 4) {
            // Stay in recovery until HP >= 72% & Org >= 62%, or emergency (fewer than 2 healthy units left)
            if ((u->hp >= u->max_hp * 0.72f && u->org >= 62.0f) || healthy_total < 2) {
                u->ai_role = 0;
            } else {
                continue;
            }
        } else if (healthy_total >= 3 && (u->hp < u->max_hp * 0.34f || u->org < 22.0f)) {
            // Rotate battered division back to 2nd echelon / base to recover while fresh units hold the line!
            u->ai_role = 4;
            u->lasso_order_id = 0;
            u->hold_position = false;
            float rx = rec_x, ry = rec_y;
            if (!is_land_cell_steppable_ex(c.id, u->cached_nav_class, static_cast<int32_t>(std::round(rx)),
                                           static_cast<int32_t>(std::round(ry)), rec_base_id)) {
                Vector2 safe = find_nearest_allowed_land_cell(c.id, rx, ry, 14.0f * sc);
                if (safe.x >= 0.0f) { rx = safe.x; ry = safe.y; }
            }
            if (std::hypot(rx - u->x, ry - u->y) > 4.0f * sc) {
                bool los_ok = has_clear_land_los(c.id, u->cached_nav_class, u->x, u->y, rx, ry, false, rec_base_id);
                assign_unit_nav_path(*u, los_ok ? std::vector<Vector2>{Vector2(rx, ry)} : std::vector<Vector2>{}, rx, ry, rx, ry);
                if (!los_ok) u->needs_repath = true;
                u->disengage_ticks = 24;
            }
            continue;
        }
        my_healthy.push_back(u);
        if (u->cached_is_artillery) my_artillery.push_back(u);
        else if (u->cached_is_armor || u->type_id == "motorized") my_armor_fast.push_back(u);
        else my_infantry.push_back(u);
    }

    if (my_healthy.empty()) return;

    // Helper: issue non-thrashing move order to an AI division (routed via LOS or budgeted NavGrid repath queue!)
    auto issue_ai_sector = [&](UnitData &u, float gx, float gy, uint8_t role_tag, bool force_reissue = false) {
        u.ai_role = role_tag;
        u.lasso_order_id = 0;
        u.hold_position = false;
        int32_t igx = std::clamp(static_cast<int32_t>(std::round(gx)), 1, grid_w - 2);
        int32_t igy = std::clamp(static_cast<int32_t>(std::round(gy)), 1, grid_h - 2);
        if (!is_land_cell_steppable_ex(c.id, u.cached_nav_class, igx, igy, 0)) {
            Vector2 near_ok = find_nearest_allowed_land_cell(c.id, gx, gy, 14.0f * sc);
            if (near_ok.x >= 0.0f) { gx = near_ok.x; gy = near_ok.y; }
        }
        const float d_now = std::hypot(gx - u.x, gy - u.y);
        const float d_cur_tgt = std::hypot(gx - u.target_x, gy - u.target_y);
        const bool is_idle = (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE));
        if (!force_reissue && !is_idle && d_cur_tgt < 8.5f * sc) return;
        if (d_now <= 2.2f * sc) return;

        const bool direct_ok = (d_now <= 48.0f * sc) &&
            has_clear_land_los(c.id, u.cached_nav_class, u.x, u.y, gx, gy, false, 0);
        assign_unit_nav_path(u, direct_ok ? std::vector<Vector2>{Vector2(gx, gy)} : std::vector<Vector2>{}, gx, gy, gx, gy);
        if (!direct_ok) {
            u.needs_repath = true;
            u.reroute_cooldown = 0;
        }
        u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
    };

    // 6) COHESIVE ECHELONED FRONTLINE, COUNTER-BATTERY & FLANKING OR COUNTER-OFFENSIVE!
    const bool defensive_posture = st.under_invasion || (en_total >= 4) ||
                                   (static_cast<float>(my_power) < en_pow * 1.30f);

    if (defensive_posture) {
        // Cancel any wasteful AI attack lasso pointing away from the homeland defense!
        bool had_ai_lasso = false;
        for (const auto &lkv : lasso_orders) {
            if (lkv.second.country_id == c.id && lkv.second.active) { had_ai_lasso = true; break; }
        }
        if (had_ai_lasso) cmd_clear_lasso_orders(c.id);

        // Compute defensive line anchor just on OUR side of the invading spearhead, guarding threatened city/capital!
        float core_x = c.cap_x, core_y = c.cap_y;
        if (const RegionData *trp = get_region_ptr(st.threatened_region_id)) {
            core_x = trp->cx; core_y = trp->cy;
        }
        float ref_ex = (closest_en_x >= 0.0f) ? closest_en_x : st.threat_x;
        float ref_ey = (closest_en_y >= 0.0f) ? closest_en_y : st.threat_y;
        float fnx = ref_ex - core_x;
        float fny = ref_ey - core_y;
        float flen = std::hypot(fnx, fny);
        if (flen < 1.0f) { fnx = 1.0f; fny = 0.0f; }
        else { fnx /= flen; fny /= flen; }
        st.front_nx = fnx;
        st.front_ny = fny;
        const float lat_x = -fny;
        const float lat_y = fnx;

        // Place front anchor 6*sc in front of enemy spearhead on our steppable ground (closes into combat & blocks advance!)
        float anchor_x = std::clamp(ref_ex - fnx * (5.5f * sc), 2.0f, static_cast<float>(grid_w - 3));
        float anchor_y = std::clamp(ref_ey - fny * (5.5f * sc), 2.0f, static_cast<float>(grid_h - 3));
        if (!is_land_cell_steppable(c.id, static_cast<int32_t>(std::round(anchor_x)), static_cast<int32_t>(std::round(anchor_y)))) {
            Vector2 near_a = find_nearest_allowed_land_cell(c.id, anchor_x, anchor_y, 16.0f * sc);
            if (near_a.x >= 0.0f) { anchor_x = near_a.x; anchor_y = near_a.y; }
            else { anchor_x = core_x; anchor_y = core_y; }
        }
        st.front_anchor_x = anchor_x;
        st.front_anchor_y = anchor_y;

        // (A) COUNTER-BATTERY & FLANKING STRIKE GROUP (fast armor/motorized hunts enemy artillery!)
        size_t cb_used = 0;
        if (en_art >= 1 && best_art_x >= 0.0f && !my_armor_fast.empty()) {
            size_t cb_cnt = std::clamp<size_t>((my_armor_fast.size() + 1) / 2, 1, 6);
            for (size_t i = 0; i < cb_cnt && i < my_armor_fast.size(); ++i) {
                UnitData &u = *my_armor_fast[i];
                int8_t wing = (i % 2 == 0) ? 1 : -1;
                Vector2 cb_spot;
                if (find_tactical_engage_spot(u, best_art_x, best_art_y, u.fire_range * sc * 0.60f, wing, cb_spot)) {
                    issue_ai_sector(u, cb_spot.x, cb_spot.y, 2);
                } else {
                    // Flank laterally around the front toward enemy battery!
                    float fx = anchor_x + lat_x * (static_cast<float>(wing) * 18.0f * sc) + fnx * (4.0f * sc);
                    float fy = anchor_y + lat_y * (static_cast<float>(wing) * 18.0f * sc) + fny * (4.0f * sc);
                    issue_ai_sector(u, fx, fy, 2);
                }
                cb_used++;
            }
        }

        // (B) OWN ARTILLERY / MLRS 2ND ECHELON (counter-battery & defensive barrage behind friendly screen!)
        for (size_t i = 0; i < my_artillery.size(); ++i) {
            UnitData &u = *my_artillery[i];
            float art_tgt_x = (en_art >= 1 && best_art_x >= 0.0f) ? best_art_x : ref_ex;
            float art_tgt_y = (en_art >= 1 && best_art_x >= 0.0f) ? best_art_y : ref_ey;
            float standoff = std::clamp(u.fire_range * sc * 0.78f, 12.0f * sc, 20.0f * sc);
            float lat_off = (static_cast<float>(i) - 0.5f * static_cast<float>(my_artillery.size() - 1)) * (5.2f * sc);
            float ax = art_tgt_x - fnx * standoff + lat_x * lat_off;
            float ay = art_tgt_y - fny * standoff + lat_y * lat_off;
            issue_ai_sector(u, ax, ay, 2);
        }

        // (C) CONTINUOUS ECHELONED FRONTLINE (infantry + remaining armor, with anti-splash dispersion & bunker preference!)
        std::vector<UnitData *> line_units;
        line_units.reserve(my_infantry.size() + my_armor_fast.size());
        for (UnitData *u : my_infantry) line_units.push_back(u);
        for (size_t i = cb_used; i < my_armor_fast.size(); ++i) line_units.push_back(my_armor_fast[i]);

        // Keep 1-2 capital/rear screening divisions ONLY when we have >= 12 line divisions & capital isn't occupied
        size_t screen_cnt = (line_units.size() >= 12 && c.capital_occupied_by == 0) ? 2 : 0;
        // Sort by distance to anchor so closest units immediately anchor the 1st echelon and far reserves march in!
        std::sort(line_units.begin(), line_units.end(), [&](const UnitData *a, const UnitData *b) {
            float da = (a->x - anchor_x) * (a->x - anchor_x) + (a->y - anchor_y) * (a->y - anchor_y);
            float db = (b->x - anchor_x) * (b->x - anchor_x) + (b->y - anchor_y) * (b->y - anchor_y);
            return da < db;
        });

        const size_t front_n = line_units.size() - screen_cnt;
        // Wider lateral anti-splash dispersion when enemy artillery is pounding us!
        const float slot_step = (en_art >= 2) ? (4.6f * sc) : (3.1f * sc);
        const size_t max_per_row = 14;
        for (size_t i = 0; i < front_n; ++i) {
            UnitData &u = *line_units[i];
            const size_t row = i / max_per_row;
            const size_t col = i % max_per_row;
            const size_t row_n = std::min(max_per_row, front_n - row * max_per_row);
            const float lat_pos = (static_cast<float>(col) - 0.5f * static_cast<float>(row_n > 0 ? row_n - 1 : 0)) * slot_step;
            const float depth_back = static_cast<float>(row) * (6.2f * sc);

            float sx = std::clamp(anchor_x + lat_x * lat_pos - fnx * depth_back, 2.0f, static_cast<float>(grid_w - 3));
            float sy = std::clamp(anchor_y + lat_y * lat_pos - fny * depth_back, 2.0f, static_cast<float>(grid_h - 3));

            // Snap 1st-row infantry onto nearby friendly bunker within 3x3 grid if available!
            if (!u.cached_is_armor && row == 0) {
                int32_t bx0 = static_cast<int32_t>(std::round(sx));
                int32_t by0 = static_cast<int32_t>(std::round(sy));
                uint8_t best_b = 0;
                const int32_t step_b = std::max(2, static_cast<int32_t>(std::round(2.5f * sc)));
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int32_t cx = std::clamp(bx0 + dx * step_b, 1, grid_w - 2);
                        int32_t cy = std::clamp(by0 + dy * step_b, 1, grid_h - 2);
                        size_t ci = static_cast<size_t>(cy) * static_cast<size_t>(grid_w) + static_cast<size_t>(cx);
                        uint8_t bk = get_cell_bunker(ci);
                        if (bk > best_b && cell_owner[ci] == static_cast<uint16_t>(c.id) &&
                            is_land_cell_steppable_ex(c.id, u.cached_nav_class, cx, cy, 0)) {
                            best_b = bk;
                            sx = static_cast<float>(cx);
                            sy = static_cast<float>(cy);
                        }
                    }
                }
            }
            issue_ai_sector(u, sx, sy, 1);
        }
        // Minimal capital/border screen
        for (size_t i = front_n; i < line_units.size(); ++i) {
            float off = (i == front_n) ? (-4.0f * sc) : (4.0f * sc);
            issue_ai_sector(*line_units[i], c.cap_x + lat_x * off, c.cap_y + lat_y * off, 5);
        }
    } else if (ecp && are_neighbors(c.id, primary_enemy)) {
        // Coordinated counter-offensive posture: launch a front-to-rear lasso with our healthy battle group!
        bool has_lasso = false;
        for (const auto &lkv : lasso_orders) {
            if (lkv.second.country_id == c.id && lkv.second.active) { has_lasso = true; break; }
        }
        if (!has_lasso) {
            float dir_x = ecp->cap_x - c.cap_x;
            float dir_y = ecp->cap_y - c.cap_y;
            float len = std::max(1.0f, std::hypot(dir_x, dir_y));
            float max_reach = std::min(len, 65.0f * sc);
            float mid_x = c.cap_x + (dir_x / len) * (len * 0.5f);
            float mid_y = c.cap_y + (dir_y / len) * (len * 0.5f);
            PackedVector2Array arrow;
            arrow.append(Vector2(std::clamp(mid_x - (dir_x / len) * max_reach * 0.4f, 1.0f, static_cast<float>(grid_w - 2)),
                                 std::clamp(mid_y - (dir_y / len) * max_reach * 0.4f, 1.0f, static_cast<float>(grid_h - 2))));
            arrow.append(Vector2(std::clamp(ecp->cap_x, 1.0f, static_cast<float>(grid_w - 2)),
                                 std::clamp(ecp->cap_y, 1.0f, static_cast<float>(grid_h - 2))));
            PackedInt64Array atk_ids;
            atk_ids.resize(static_cast<int64_t>(my_healthy.size()));
            for (size_t i = 0; i < my_healthy.size(); ++i) {
                atk_ids.set(static_cast<int64_t>(i), static_cast<int64_t>(my_healthy[i]->id));
            }
            submit_lasso_internal(c.id, arrow, true, false, atk_ids);
        }
    }

    // 7) WARTIME AI AIR & NAVAL COORDINATION (deploy fighters/CAS over front, escort convoys, raid enemy ports & naval assault!)
    {
        std::vector<UnitData *> my_air;
        std::vector<UnitData *> my_warships;
        std::vector<UnitData *> my_transports;
        std::vector<UnitData *> my_traders;
        for (UnitData &u : units.dense()) {
            if (u.country_id != c.id || u.hp <= 0.0f || u.garrison_base_id > 0) continue;
            if (u.domain == 1) my_air.push_back(&u);
            else if (u.domain == 2) {
                if (u.cached_is_transport) my_transports.push_back(&u);
                else if (u.cached_is_trade) my_traders.push_back(&u);
                else my_warships.push_back(&u);
            }
        }
        // Deploy idle air squadrons to Air Superiority / CAS over active threat front!
        for (UnitData *au : my_air) {
            if (au->air_mission == static_cast<uint8_t>(AirMission::STANDBY) ||
                std::hypot(au->group_goal_x - st.threat_x, au->group_goal_y - st.threat_y) > 95.0f * sc) {
                if (au->air_mission != static_cast<uint8_t>(AirMission::RTB)) {
                    uint8_t want_m = (au->type_id == "fighter")
                        ? static_cast<uint8_t>(AirMission::SUPERIORITY)
                        : static_cast<uint8_t>(AirMission::CAS);
                    au->air_mission = want_m;
                    au->air_prev_mission = want_m;
                    assign_unit_nav_path(*au, {}, st.threat_x, st.threat_y, st.threat_x, st.threat_y);
                    au->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                }
            }
        }
        // Coastal wartime AI: assign warships to escort transports/traders OR raid enemy coastal ports/routes
        if (!my_warships.empty()) {
            uint64_t vip_ship = 0;
            if (!my_transports.empty()) vip_ship = my_transports[0]->id;
            else if (!my_traders.empty()) vip_ship = my_traders[0]->id;
            for (size_t wi = 0; wi < my_warships.size(); ++wi) {
                UnitData *ws = my_warships[wi];
                if (wi == 0 && vip_ship > 0 && ws->naval_mission != static_cast<uint8_t>(NavalMission::ESCORT)) {
                    ws->naval_mission = static_cast<uint8_t>(NavalMission::ESCORT);
                    ws->escort_target_id = vip_ship;
                } else if (ws->naval_mission == static_cast<uint8_t>(NavalMission::IDLE) && ecp) {
                    // Send idle combat ship to blockade nearest enemy coastal port
                    for (const RegionData *erp : regions_dense) {
                        if (erp->owner_id == primary_enemy && erp->is_coastal) {
                            PackedInt64Array sarr;
                            sarr.append(static_cast<int64_t>(ws->id));
                            cmd_naval_blockade(c.id, sarr, erp->cx, erp->cy);
                            break;
                        }
                    }
                }
            }
        }
        // Overseas amphibious landing if enemy is NOT land-adjacent and we have a transport + coastal reserve!
        if (ecp && !are_neighbors(c.id, primary_enemy) && !my_transports.empty() && my_healthy.size() >= 3 &&
            ((sim_tick / 3 + static_cast<uint64_t>(c.id)) % 5ULL == 0ULL)) {
            UnitData *trp = my_transports[0];
            int32_t cargo = count_ship_cargo(trp->id);
            if (cargo >= 2 && trp->naval_mission != static_cast<uint8_t>(NavalMission::LANDING)) {
                const RegionData *best_erp = nullptr;
                float best_ed2 = 1e30f;
                for (const RegionData *erp : regions_dense) {
                    if (erp->owner_id != primary_enemy || !erp->is_coastal) continue;
                    float d2 = (erp->cx - trp->x) * (erp->cx - trp->x) + (erp->cy - trp->y) * (erp->cy - trp->y);
                    if (d2 < best_ed2) { best_ed2 = d2; best_erp = erp; }
                }
                if (best_erp) {
                    cmd_disembark_ship(c.id, static_cast<int64_t>(trp->id), best_erp->cx, best_erp->cy);
                }
            } else if (cargo == 0 && trp->naval_mission == static_cast<uint8_t>(NavalMission::IDLE)) {
                PackedInt64Array board_ids;
                for (size_t k = 0; k < std::min<size_t>(3, my_healthy.size()); ++k) {
                    if (!my_healthy[k]->cached_is_artillery) board_ids.append(static_cast<int64_t>(my_healthy[k]->id));
                }
                if (!board_ids.is_empty()) cmd_embark_units(c.id, board_ids, static_cast<int64_t>(trp->id));
            }
        }
    }
}

void PixelWarSim::init_ai_doctrines_from_seed() {
    const size_t csz = std::max<size_t>(1, country_by_id.size());
    ai_country_states.assign(csz, CountryAiState{});

    // Iterate strictly in ascending country_id order for 100% cross-platform determinism for a given world_seed!
    std::vector<CountryData *> ordered = countries_dense;
    std::sort(ordered.begin(), ordered.end(), [](const CountryData *a, const CountryData *b) {
        return a->id < b->id;
    });

    for (CountryData *cp : ordered) {
        if (!cp || !cp->alive) continue;
        CountryData &c = *cp;
        CountryAiState &st = ai_country_states[static_cast<size_t>(c.id)];
        bool has_coast = false;
        for (const RegionData *rp : regions_dense) {
            if (rp && rp->owner_id == c.id && rp->is_coastal) { has_coast = true; break; }
        }

        // Weighted doctrine roll driven strictly by sim.rng (NO hardcoded Poland/Turkey-only expansionists!)
        uint32_t roll = rng() % 100u;
        if (!dynamic_world_mode) {
            // Historical-lean mode: gentler baseline while still varied by seed
            if (c.gdp_billions < 60.0) {
                st.doctrine = (roll < 48) ? 0 : (roll < 72 ? 4 : (roll < 90 ? 1 : (has_coast ? 2 : 3)));
            } else if (c.gdp_billions < 600.0) {
                st.doctrine = (roll < 28) ? 0 : (roll < 52 ? 1 : (roll < 66 && has_coast ? 2 : (roll < 78 ? 3 : (roll < 90 ? 4 : 5))));
            } else {
                st.doctrine = (roll < 22) ? 0 : (roll < 44 ? 1 : (roll < 58 && has_coast ? 2 : (roll < 74 ? 3 : (roll < 86 ? 4 : 5))));
            }
        } else {
            // Dynamic World mode: rich, non-repetitive geopolitical personalities every new match!
            if (c.gdp_billions < 55.0) {
                st.doctrine = (roll < 38) ? 0 : (roll < 62 ? 4 : (roll < 82 ? 1 : (roll < 92 && has_coast ? 2 : (roll < 96 ? 3 : 5))));
            } else if (c.gdp_billions < 550.0) {
                st.doctrine = (roll < 20) ? 0 : (roll < 40 ? 1 : (roll < 55 && has_coast ? 2 : (roll < 70 ? 3 : (roll < 84 ? 4 : 5))));
            } else {
                st.doctrine = (roll < 16) ? 0 : (roll < 36 ? 1 : (roll < 50 && has_coast ? 2 : (roll < 66 ? 3 : (roll < 78 ? 4 : 5))));
            }
        }

        st.trait_ambition  = static_cast<uint8_t>(22 + (rng() % 56) + (st.doctrine == 5 ? 18 : 0));
        st.trait_caution   = static_cast<uint8_t>(25 + (rng() % 52) + (st.doctrine == 0 ? 18 : (st.doctrine == 5 ? -12 : 0)));
        st.trait_trade     = static_cast<uint8_t>(25 + (rng() % 55) + ((st.doctrine == 1 || st.doctrine == 2) ? 16 : 0));
        st.trait_diplomacy = static_cast<uint8_t>(25 + (rng() % 55) + (st.doctrine == 4 ? 18 : 0));
        st.trait_ambition  = std::clamp<uint8_t>(st.trait_ambition, 10, 95);
        st.trait_caution   = std::clamp<uint8_t>(st.trait_caution, 15, 95);
        st.trait_trade     = std::clamp<uint8_t>(st.trait_trade, 10, 95);
        st.trait_diplomacy = std::clamp<uint8_t>(st.trait_diplomacy, 10, 95);
        st.last_diplo_day = -static_cast<int32_t>(rng() % 30);
        st.last_war_eval_day = -static_cast<int32_t>(rng() % 20);
        st.last_peace_eval_day = 0;

        // Sync human-readable archetype string for UI/passports without breaking legacy checks
        static const char *kArchMap[6] = {"defender", "economic", "maritime", "tech_rusher", "bloc_builder", "opportunist"};
        if (c.ai_archetype != "friendly_ally") {
            c.ai_archetype = kArchMap[st.doctrine % 6];
        }
    }

    // Soft dynamic diplomatic variance on new Dynamic World matches (eliminates deterministic pair locks!)
    if (dynamic_world_mode) {
        for (CountryData *cp : ordered) {
            if (!cp || !cp->alive) continue;
            auto nit = country_neighbors.find(cp->id);
            if (nit == country_neighbors.end() || nit->second.empty()) continue;
            std::vector<int32_t> nids(nit->second.begin(), nit->second.end());
            std::sort(nids.begin(), nids.end());
            int32_t worst_n = 0;
            double worst_rel = 1e9;
            for (int32_t nid : nids) {
                if (nid <= cp->id) continue;
                if (are_allies(cp->id, nid)) continue;
                int32_t jitter = static_cast<int32_t>(rng() % 37u) - 18; // -18 .. +18
                adjust_relations_internal(cp->id, nid, static_cast<double>(jitter));
            }
            for (int32_t nid : nids) {
                if (are_allies(cp->id, nid)) continue;
                double r = get_relations_internal(cp->id, nid);
                if (r < worst_rel) { worst_rel = r; worst_n = nid; }
            }
            if (worst_n > 0 && worst_rel < -8.0) {
                ai_country_states[static_cast<size_t>(cp->id)].rival_cid = worst_n;
            }
        }
    }
}

double PixelWarSim::compute_bloc_effective_power(int32_t target_cid, int32_t exclude_cid) const {
    const CountryData *tc = get_country_ptr(target_cid);
    if (!tc || !tc->alive) return 0.0;

    std::unordered_set<int32_t> defenders;
    defenders.insert(target_cid);

    // 1. Alliance collective defense (NATO Art. 5, CSTO Art. 4, custom alliances!)
    if (tc->alliance_id > 0 && alliances.count(tc->alliance_id)) {
        const AllianceData &al = alliances.at(tc->alliance_id);
        for (int32_t mid : al.members) {
            if (mid > 0 && mid != exclude_cid) {
                const CountryData *mp = get_country_ptr(mid);
                if (mp && mp->alive) defenders.insert(mid);
            }
        }
    }
    // 2. Bilateral security guarantees protecting target_cid
    for (const auto &g : security_guarantees) {
        if (g.days_remaining > 0 && g.beneficiary_id == target_cid && g.guarantor_id != exclude_cid) {
            const CountryData *gp = get_country_ptr(g.guarantor_id);
            if (gp && gp->alive) defenders.insert(g.guarantor_id);
        }
    }
    // 3. Overlord protection
    if (tc->overlord_id > 0 && tc->overlord_id != exclude_cid) {
        const CountryData *op = get_country_ptr(tc->overlord_id);
        if (op && op->alive) defenders.insert(tc->overlord_id);
    }

    auto single_country_eff_power = [&](int32_t cid) -> double {
        const CountryData *cp = get_country_ptr(cid);
        if (!cp || !cp->alive) return 0.0;
        const CountryEcoProfile *ep = get_eco_ptr(cid);
        double u_pow = (cid > 0 && static_cast<size_t>(cid) < scratch_ai_power.size() && scratch_ai_power[static_cast<size_t>(cid)] > 0.0)
            ? scratch_ai_power[static_cast<size_t>(cid)]
            : compute_country_military_power(cid);
        double econ_pow = std::sqrt(std::max(1.0, cp->gdp_billions)) * 3.8 +
                          static_cast<double>(cp->cached_mil_factories) * 9.5 +
                          std::min(28.0, static_cast<double>(cp->manpower) / 45000.0) * 4.5;
        double tech_mult = 1.0 + std::min(0.65, static_cast<double>(cp->completed_techs.size()) * 0.035);
        double raw = (u_pow + econ_pow) * tech_mult;

        // Live FUEL / STEEL / ARMS_CRATE & war/default vulnerability!
        if (ep) {
            if (ep->fuel_deficit_active || ep->stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE * 5LL) raw *= 0.68;
            if (ep->stock[static_cast<size_t>(CommodityId::STEEL)] < QTY_SCALE * 3LL) raw *= 0.85;
            if (ep->stock[static_cast<size_t>(CommodityId::ARMS_CRATE)] < QTY_SCALE * 2LL) raw *= 0.85;
            if (ep->default_count > 0 || ep->credit_rating <= 1) raw *= 0.72;
        }
        if (!cp->wars_with.empty()) {
            double cap = compute_country_capitulation_pct(cid);
            raw *= std::clamp(0.75 - cap * 0.005, 0.25, 0.75);
        }
        return std::max(10.0, raw);
    };

    double total = 0.0;
    for (int32_t did : defenders) {
        double p = single_country_eff_power(did);
        // Primary target contributes 100%, allied bloc members contribute 75% (force projection factor, still massive for NATO/CSTO!)
        total += (did == target_cid) ? p : (p * 0.75);
    }
    return total;
}

bool PixelWarSim::has_overland_border_contact(int32_t a, int32_t b, float *out_mtn_frac) const {
    if (out_mtn_frac) *out_mtn_frac = 0.0f;
    if (a <= 0 || b <= 0 || a == b) return false;
    const uint16_t ua = static_cast<uint16_t>(a);
    const uint16_t ub = static_cast<uint16_t>(b);
    // Fast bbox intersection of owned regions (O(R) < 0.005 ms) + sparse direct-contact scan
    int32_t ax0 = grid_w, ay0 = grid_h, ax1 = 0, ay1 = 0;
    int32_t bx0 = grid_w, by0 = grid_h, bx1 = 0, by1 = 0;
    bool ha = false, hb = false;
    for (const RegionData *rp : regions_dense) {
        if (!rp) continue;
        if (rp->owner_id == a) {
            ax0 = std::min(ax0, rp->min_x); ay0 = std::min(ay0, rp->min_y);
            ax1 = std::max(ax1, rp->max_x); ay1 = std::max(ay1, rp->max_y);
            ha = true;
        } else if (rp->owner_id == b) {
            bx0 = std::min(bx0, rp->min_x); by0 = std::min(by0, rp->min_y);
            bx1 = std::max(bx1, rp->max_x); by1 = std::max(by1, rp->max_y);
            hb = true;
        }
    }
    if (!ha || !hb) return false;
    int32_t ix0 = std::max(1, std::max(ax0, bx0) - 4);
    int32_t iy0 = std::max(1, std::max(ay0, by0) - 4);
    int32_t ix1 = std::min(grid_w - 2, std::min(ax1, bx1) + 4);
    int32_t iy1 = std::min(grid_h - 2, std::min(ay1, by1) + 4);
    if (ix0 > ix1 || iy0 > iy1) return false;

    int32_t contacts = 0;
    int32_t mtn_contacts = 0;
    const int32_t step = std::max(1, std::max(ix1 - ix0, iy1 - iy0) / 140);
    for (int32_t y = iy0; y <= iy1; y += step) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int32_t x = ix0; x <= ix1; x += step) {
            const size_t idx = row + static_cast<size_t>(x);
            if (cell_owner[idx] != ua || cell_terrain[idx] == 0) continue;
            bool touch = (cell_owner[idx + 1] == ub && cell_terrain[idx + 1] > 0) ||
                         (cell_owner[idx - 1] == ub && cell_terrain[idx - 1] > 0) ||
                         (cell_owner[idx + grid_w] == ub && cell_terrain[idx + grid_w] > 0) ||
                         (cell_owner[idx - grid_w] == ub && cell_terrain[idx - grid_w] > 0);
            if (!touch && step > 1) {
                int32_t nx = std::min(grid_w - 2, x + step);
                int32_t ny = std::min(grid_h - 2, y + step);
                touch = (cell_owner[row + nx] == ub && cell_terrain[row + nx] > 0) ||
                        (cell_owner[static_cast<size_t>(ny) * grid_w + x] == ub && cell_terrain[static_cast<size_t>(ny) * grid_w + x] > 0);
            }
            if (touch) {
                contacts++;
                if (cell_terrain[idx] == 3) mtn_contacts++;
            }
        }
    }
    if (out_mtn_frac && contacts > 0) {
        *out_mtn_frac = static_cast<float>(mtn_contacts) / static_cast<float>(contacts);
    }
    return contacts > 0;
}

void PixelWarSim::step_ai_brains() {
    // Two-tier Time-Sliced Utility AI brains:
    // - Peacetime countries: 1/15 slice every 3 ticks (45-tick cadence -> ~0.04 ms/tick)
    // - Wartime countries:   strictly AT MOST 1 wartime AI country per active AI tick via round-robin
    if (sim_tick % 3 != 0) return;
    const int32_t peace_slice = static_cast<int32_t>((sim_tick / 3) % 15);
    const size_t csz = std::max<size_t>(1, country_by_id.size());
    if (ai_country_states.size() < csz) ai_country_states.resize(csz);

    scratch_ai_target_reg.assign(csz, -1);
    for (const RegionData *rp : regions_dense) {
        int32_t oid = rp->owner_id;
        if (oid > 0 && static_cast<size_t>(oid) < csz) {
            if (scratch_ai_target_reg[static_cast<size_t>(oid)] < 0 || rp->is_capital) {
                scratch_ai_target_reg[static_cast<size_t>(oid)] = rp->id;
            }
        }
    }
    scratch_ai_unit_cnt.assign(csz, 0);
    scratch_ai_queued_cnt.assign(csz, 0);
    scratch_ai_power.assign(csz, 0.0);
    for (const UnitData &u : units.dense()) {
        if (u.hp > 0.0f && u.country_id > 0 && static_cast<size_t>(u.country_id) < csz) {
            scratch_ai_unit_cnt[static_cast<size_t>(u.country_id)]++;
            scratch_ai_power[static_cast<size_t>(u.country_id)] +=
                static_cast<double>(u.attack + u.defense + u.breakthrough) *
                static_cast<double>(u.hp / std::max(1.0f, u.max_hp));
        }
    }
    for (const auto &ord : unit_production_queue) {
        if (ord.country_id > 0 && static_cast<size_t>(ord.country_id) < csz) {
            scratch_ai_queued_cnt[static_cast<size_t>(ord.country_id)]++;
        }
    }
    for (const auto &sq : spawn_release_queue) {
        if (sq.country_id > 0 && static_cast<size_t>(sq.country_id) < csz) {
            scratch_ai_queued_cnt[static_cast<size_t>(sq.country_id)]++;
        }
    }

    int total_war_pairs = 0;
    std::vector<CountryData *> warring_ai_list;
    warring_ai_list.reserve(16);
    for (CountryData *cp : countries_dense) {
        if (cp->alive && !cp->wars_with.empty()) {
            total_war_pairs += static_cast<int>(cp->wars_with.size());
            if (!is_human_controlled(cp->id)) {
                warring_ai_list.push_back(cp);
            }
        }
    }
    int active_world_wars = total_war_pairs / 2;
    const int max_world_wars = 4 + difficulty;

    // Step AT MOST 1 wartime AI country per AI tick
    if (!warring_ai_list.empty()) {
        CountryData &wc = *warring_ai_list[war_ai_rr_cursor % warring_ai_list.size()];
        war_ai_rr_cursor++;
        CountryAiState &wst = ai_country_states[static_cast<size_t>(wc.id)];
        if (wc.active_research_id.empty()) {
            for (const auto &td : tech_catalog) {
                if (has_tech(wc, td.id)) continue;
                bool req_ok = true;
                for (const auto &p : td.prereqs) {
                    if (!has_tech(wc, p)) { req_ok = false; break; }
                }
                if (req_ok && (td.branch != "nuclear" || sim_tick > 600)) {
                    cmd_start_research(wc.id, String::utf8(td.id.c_str()));
                    break;
                }
            }
        }

        // Timely White Peace / Ceasefire on prolonged stalemate OR fuel/treasury exhaustion (AI vs AI ONLY!)
        bool resolved_stalemate = false;
        if (!wc.wars_with.empty() && (total_sim_days - wst.last_peace_eval_day >= 15)) {
            wst.last_peace_eval_day = total_sim_days;
            if (wst.war_cells_anchor == 0 || (total_sim_days - wst.war_cells_anchor_day >= 140)) {
                wst.war_cells_anchor = wc.current_cells;
                wst.war_cells_anchor_day = total_sim_days;
            }
            int32_t enemy0 = wc.wars_with[0];
            if (!is_human_controlled(enemy0) && !is_human_controlled(wc.id)) {
                int my_u = scratch_ai_unit_cnt[static_cast<size_t>(wc.id)];
                uint64_t started = wc.war_started_tick.count(enemy0) ? wc.war_started_tick[enemy0] : sim_tick;
                if (!wc.war_started_tick.count(enemy0)) wc.war_started_tick[enemy0] = sim_tick;
                int en_u = (enemy0 > 0 && static_cast<size_t>(enemy0) < csz) ? scratch_ai_unit_cnt[static_cast<size_t>(enemy0)] : 0;
                const uint64_t war_age = (sim_tick >= started) ? (sim_tick - started) : 0ULL;
                const CountryEcoProfile *wep = get_eco_ptr(wc.id);
                const bool exhausted = (wc.treasury < 120.0 && wc.daily_income < -5.0) ||
                                       (wep && wep->fuel_deficit_active && war_age >= 960ULL);
                const double cell_shift = std::fabs(static_cast<double>(wc.current_cells) - static_cast<double>(wst.war_cells_anchor)) /
                                          std::max(1.0, static_cast<double>(wst.war_cells_anchor));
                const bool stale_front = (war_age >= 2160ULL && (total_sim_days - wst.war_cells_anchor_day >= 90) && cell_shift < 0.04);
                if (war_age > 2800ULL || (war_age >= 360ULL && my_u == 0 && en_u >= 2) ||
                    (exhausted && war_age >= 1200ULL) || stale_front) {
                    end_war_internal(wc.id, enemy0);
                    wc.war_cooldown_ticks = std::max(wc.war_cooldown_ticks, 1800);
                    if (CountryData *ecp = get_country_ptr(enemy0)) {
                        ecp->war_cooldown_ticks = std::max(ecp->war_cooldown_ticks, 1800);
                    }
                    active_world_wars = std::max(0, active_world_wars - 1);
                    resolved_stalemate = true;
                }
            }
        }
        // Wartime AidRequest when under invasion (asks nearest friendly/allied major power!)
        if (!resolved_stalemate && !wc.wars_with.empty() && wst.under_invasion && (total_sim_days - wst.last_diplo_day >= 30)) {
            wst.last_diplo_day = total_sim_days;
            int32_t best_patron = 0;
            double best_pscore = 0.0;
            for (const CountryData *cand : countries_dense) {
                if (!cand || !cand->alive || cand->id == wc.id || !cand->wars_with.empty()) continue;
                if (are_at_war(wc.id, cand->id) || cand->gdp_billions < 180.0) continue;
                double rel = get_relations_internal(wc.id, cand->id);
                if (!are_allies(wc.id, cand->id) && rel < 20.0) continue;
                double sc_p = rel + (are_allies(wc.id, cand->id) ? 55.0 : 0.0) + std::sqrt(cand->gdp_billions);
                if (sc_p > best_pscore) { best_pscore = sc_p; best_patron = cand->id; }
            }
            if (best_patron > 0) {
                const CountryEcoProfile *wep = get_eco_ptr(wc.id);
                uint16_t want_c = (wep && wep->fuel_deficit_active)
                    ? static_cast<uint16_t>(CommodityId::FUEL)
                    : static_cast<uint16_t>(CommodityId::ARMS_CRATE);
                cmd_create_aid_request(wc.id, best_patron, 0x03, want_c, 2500LL, 25000LL, 0);
            }
        }
        if (!resolved_stalemate && !wc.wars_with.empty()) {
            step_wartime_ai_country(wc, csz);
        }
    }

    for (CountryData *cp : countries_dense) {
        CountryData &c = *cp;
        if (!c.alive || is_human_controlled(c.id)) continue;
        if (!c.wars_with.empty()) continue; // Wartime countries handled cleanly above (1/tick)
        if ((c.id % 15) != peace_slice) continue;

        CountryAiState &st = ai_country_states[static_cast<size_t>(c.id)];
        if (c.active_research_id.empty()) {
            for (const auto &td : tech_catalog) {
                if (has_tech(c, td.id)) continue;
                bool req_ok = true;
                for (const auto &p : td.prereqs) {
                    if (!has_tech(c, p)) { req_ok = false; break; }
                }
                if (!req_ok) continue;
                if (st.doctrine == 3 || st.doctrine == 5 || td.branch != "nuclear" || sim_tick > 600) {
                    cmd_start_research(c.id, String::utf8(td.id.c_str()));
                    break;
                }
            }
        }

        // Clear stale wartime roles once peace is restored (preserve seed-generated doctrine & traits!)
        if (st.primary_enemy_id != 0) {
            st.primary_enemy_id = 0;
            st.under_invasion = false;
            st.war_cells_anchor = 0;
            for (UnitData &u : units.dense()) {
                if (u.country_id == c.id) u.ai_role = 0;
            }
        }

        // Peacetime honest economic development & realistic GDP-scaled standing army readiness
        int32_t target_reg = (c.id > 0 && static_cast<size_t>(c.id) < csz) ? scratch_ai_target_reg[static_cast<size_t>(c.id)] : -1;
        int32_t sup_lim = compute_country_supply_limit(c.id);
        int32_t econ_cap_p = compute_country_econ_supply_cap(c, c.total_population);
        int32_t peace_builds = 0;
        int32_t peace_mil_builds = 0;
        for (const auto &co : construction_queue) {
            if (co.country_id == c.id) {
                peace_builds++;
                if (co.building_type == "mil_factory") peace_mil_builds += std::max(1, co.count);
            }
        }
        if (target_reg > 0 && peace_builds < 1 && c.treasury > 520.0 && c.daily_income > 5.0) {
            RegionData *trp = get_region_ptr(target_reg);
            if (c.housing_capacity < static_cast<int64_t>(static_cast<double>(c.total_population) * 1.15)) {
                cmd_build_in_region(c.id, target_reg, "housing", 1);
            } else if (c.res_steel < 140.0) {
                cmd_build_in_region(c.id, target_reg, "steel_mine", 1);
            } else if (c.res_tungsten < 35.0) {
                cmd_build_in_region(c.id, target_reg, "tungsten_mine", 1);
            } else if (st.doctrine == 0 && trp && trp->bunkers < 3) {
                cmd_build_in_region(c.id, target_reg, "bunker", 1);
            } else if ((sim_tick / 45) % 4 == 0 && c.daily_income > 15.0 &&
                       (c.cached_mil_factories + peace_mil_builds) < std::max(4, econ_cap_p - 1)) {
                cmd_build_in_region(c.id, target_reg, "mil_factory", 1);
            } else if (c.treasury > 680.0 && (trp == nullptr || trp->civ_factories < std::max(6, econ_cap_p))) {
                cmd_build_in_region(c.id, target_reg, "civ_factory", 1);
            }
        }

        int my_units = scratch_ai_unit_cnt[static_cast<size_t>(c.id)];
        int my_queued = scratch_ai_queued_cnt[static_cast<size_t>(c.id)];
        // Honest GDP-proportional standing forces (prevents tiny 17B economies matching 760B regional powers!)
        int max_units = (c.gdp_billions < 35.0)
            ? 2
            : static_cast<int>(std::round((2.0 + std::sqrt(c.gdp_billions) * 0.28) * get_difficulty_ai_mult()));
        max_units = std::clamp(max_units, 2, std::min(sup_lim, 18));
        if ((my_units + my_queued) < max_units && c.treasury > 520.0 && c.daily_income > 0.0 && target_reg > 0) {
            static const char *kAiPool[] = {"infantry", "infantry", "mbt", "artillery", "ifv", "motorized", "artillery", "light_tank"};
            const char *pick = (c.gdp_billions < 150.0 && ((sim_tick + c.id) % 3 != 0))
                ? "infantry"
                : kAiPool[(sim_tick + c.id) % 8];
            if (cmd_train_unit(c.id, pick, target_reg, "") < 0) {
                cmd_train_unit(c.id, "infantry", target_reg, "");
            }
        }

        // Coastal peacetime economies maintain a merchant trade ship on maritime route (MaritimeTrade favored!)
        if (c.cached_active_trade_routes == 0 && c.treasury > 420.0 &&
            (c.gdp_billions >= 350.0 || (st.doctrine == 2 && c.gdp_billions >= 120.0)) &&
            maritime_trade_routes.size() < 36 && ((sim_tick / 3 + static_cast<uint64_t>(c.id)) % 4ULL == 0ULL)) {
            int32_t coast_rid = -1;
            for (const RegionData *rp : regions_dense) {
                if (rp->owner_id == c.id && rp->is_coastal) { coast_rid = rp->id; break; }
            }
            if (coast_rid > 0) {
                UnitData *idle_tr = nullptr;
                bool has_any_tr = false;
                for (UnitData &u : units.dense()) {
                    if (u.country_id == c.id && u.domain == 2 && u.cached_is_trade && u.hp > 0.0f) {
                        has_any_tr = true;
                        if (u.trade_route_id == 0) { idle_tr = &u; break; }
                    }
                }
                if (!has_any_tr) {
                    for (const auto &po : unit_production_queue) {
                        if (po.country_id == c.id && po.unit_type == "trade_ship") { has_any_tr = true; break; }
                    }
                }
                if (idle_tr) cmd_create_trade_route(c.id, static_cast<int64_t>(idle_tr->id), coast_rid, 0);
                else if (!has_any_tr && (my_units + my_queued) < max_units) cmd_train_unit(c.id, "trade_ship", coast_rid, "");
            }
        }

        // Friendly ally co-op helper
        if (c.ai_archetype == "friendly_ally") {
            CountryData *hum = get_country_ptr(human_country_id);
            if (hum) {
                if (hum->alliance_id > 0 && c.alliance_id == 0 && hum->wars_with.empty() && c.wars_with.empty() &&
                    !are_at_war(c.id, human_country_id)) {
                    cmd_diplomacy_action(human_country_id, c.id, "invite_alliance", "");
                }
                for (int32_t he : hum->wars_with) {
                    if (!are_at_war(c.id, he) && are_allies(c.id, human_country_id) && !are_allies(c.id, he) && c.wars_with.size() < 2) {
                        std::string al_tag = "Союзник по блоку";
                        if (c.alliance_id > 0 && alliances.count(c.alliance_id)) {
                            const auto &al = alliances.at(c.alliance_id);
                            if (al.charter_type == "csto") al_tag = "Союзник по ОДКБ";
                            else if (al.charter_type == "nato") al_tag = "Союзник по НАТО";
                            else al_tag = "Союзник («" + al.name + "»)";
                        }
                        declare_war_internal(c.id, he, false, "conquest", al_tag, "Оборона территории");
                    }
                }
            }
        }

        // ==================== UTILITY DIPLOMACY: DEFENSIVE PACTS & DETERRENCE ====================
        auto nit = country_neighbors.find(c.id);
        if (nit == country_neighbors.end() || nit->second.empty()) continue;

        if (total_sim_days - st.last_diplo_day >= 28) {
            st.last_diplo_day = total_sim_days;
            double my_self_pow = scratch_ai_power[static_cast<size_t>(c.id)] + std::sqrt(std::max(1.0, c.gdp_billions)) * 3.8;
            int32_t strongest_threat = 0;
            double threat_ratio = 1.65;
            int32_t best_friend = 0;
            double best_friend_rel = 12.0;

            std::vector<int32_t> nlist(nit->second.begin(), nit->second.end());
            std::sort(nlist.begin(), nlist.end());
            for (int32_t nid : nlist) {
                const CountryData *ncp = get_country_ptr(nid);
                if (!ncp || !ncp->alive || are_allies(c.id, nid)) continue;
                double rel = get_relations_internal(c.id, nid);
                double npow = scratch_ai_power[static_cast<size_t>(nid)] + std::sqrt(std::max(1.0, ncp->gdp_billions)) * 3.8;
                if (rel < 5.0 && npow / std::max(10.0, my_self_pow) > threat_ratio) {
                    threat_ratio = npow / std::max(10.0, my_self_pow);
                    strongest_threat = nid;
                }
                if (rel > best_friend_rel && ncp->wars_with.empty()) {
                    best_friend_rel = rel;
                    best_friend = nid;
                }
            }
            st.threat_cid = strongest_threat;
            // Threatened countries actively pursue non-aggression / defensive ties with friendly neighbors!
            if (strongest_threat > 0 && best_friend > 0 && best_friend != strongest_threat) {
                if (std::find(c.non_aggression_with.begin(), c.non_aggression_with.end(), best_friend) == c.non_aggression_with.end()) {
                    cmd_diplomacy_action(c.id, best_friend, "non_aggression", "");
                } else if (c.alliance_id == 0 && st.trait_diplomacy >= 48) {
                    CountryData *fcp = get_country_ptr(best_friend);
                    if (fcp && fcp->alliance_id > 0 && alliances.count(fcp->alliance_id) &&
                        !are_allies(best_friend, strongest_threat) && best_friend_rel >= 28.0 && (rng() % 100u) < 30u) {
                        cmd_diplomacy_action(alliances[fcp->alliance_id].leader_id, c.id, "invite_alliance", "");
                    }
                }
            } else if ((st.doctrine == 4 || st.doctrine == 1 || st.doctrine == 2) && best_friend > 0 && (rng() % 100u) < 35u) {
                adjust_relations_internal(c.id, best_friend, 4.0);
            }
        }

        // ==================== UTILITY GEOPOLITICS: MULTI-FACTOR WAR / PRESSURE ENGINE ====================
        const CountryEcoProfile *my_eco = get_eco_ptr(c.id);
        const bool fuel_ok = (!my_eco || (!my_eco->fuel_deficit_active && my_eco->stock[static_cast<size_t>(CommodityId::FUEL)] >= QTY_SCALE * 8LL));
        const bool eco_ready = (c.treasury >= 260.0 && c.stability >= 44.0 && fuel_ok);
        const bool global_paced = (sim_tick >= 240ULL) && (sim_tick >= last_global_ai_war_tick + 160ULL);
        if (!eco_ready || !global_paced || c.war_cooldown_ticks > 0 || active_world_wars >= max_world_wars) {
            continue;
        }
        if (total_sim_days - st.last_war_eval_day < 14) continue;
        st.last_war_eval_day = total_sim_days;

        // Peaceful doctrines rarely consider offensive war unless target is hostile rival & collapsing
        const bool aggressive_actor = (st.doctrine == 5) || (st.trait_ambition >= 64 && c.gdp_billions >= 70.0);
        if (!aggressive_actor && (rng() % 100u) >= 18u) continue;

        double my_eff_pow = scratch_ai_power[static_cast<size_t>(c.id)] +
                            std::sqrt(std::max(1.0, c.gdp_billions)) * 3.8 +
                            static_cast<double>(c.cached_mil_factories) * 9.5;
        my_eff_pow *= (1.0 + std::min(0.65, static_cast<double>(c.completed_techs.size()) * 0.035));
        if (my_units < 2) continue;

        bool i_have_coast = false;
        for (const RegionData *rp : regions_dense) {
            if (rp && rp->owner_id == c.id && rp->is_coastal) { i_have_coast = true; break; }
        }
        bool i_have_transport = false;
        for (const UnitData &u : units.dense()) {
            if (u.country_id == c.id && u.domain == 2 && u.cached_is_transport && u.hp > 0.0f) { i_have_transport = true; break; }
        }

        struct WarCand {
            int32_t nid = 0;
            double utility = 0.0;
            double win_prob = 0.0;
            double rel = 0.0;
        };
        std::vector<WarCand> cands;
        cands.reserve(8);

        std::vector<int32_t> sorted_n(nit->second.begin(), nit->second.end());
        std::sort(sorted_n.begin(), sorted_n.end());

        for (int32_t nid : sorted_n) {
            const CountryData *tcp = get_country_ptr(nid);
            if (!tcp || !tcp->alive) continue;
            const CountryData &tc = *tcp;
            if (are_allies(c.id, nid) || tc.war_cooldown_ticks > 0) continue;
            if (std::find(c.non_aggression_with.begin(), c.non_aggression_with.end(), nid) != c.non_aggression_with.end()) continue;
            if (tc.overlord_id == c.id || c.overlord_id == nid) continue;
            if (truce_until_tick.count(pack_country_pair(c.id, nid)) && sim_tick < truce_until_tick.at(pack_country_pair(c.id, nid))) continue;
            if (difficulty <= 1 && is_human_controlled(nid) && sim_tick < 900ULL) continue;

            // Check overland contact & mountain terrain factor (prevents overseas stalemates without ships & Caucasus traps!)
            float mtn_frac = 0.0f;
            bool overland = has_overland_border_contact(c.id, nid, &mtn_frac);
            if (!overland && !i_have_transport) continue;

            // STRICT ANTI-SUICIDE: tiny nations NEVER attack healthy major powers (fixes Georgia vs Turkey!)
            const bool target_crippled = (!tc.wars_with.empty() && compute_country_capitulation_pct(nid) >= 35.0) ||
                                         (scratch_ai_unit_cnt[static_cast<size_t>(nid)] == 0);
            if (c.gdp_billions < 60.0 && tc.gdp_billions > 220.0 && !target_crippled) continue;

            // Honest full-bloc effective power (NATO Art. 5, CSTO Art. 4, security guarantees, overlord!)
            double t_bloc_pow = compute_bloc_effective_power(nid, c.id);
            double terrain_adj = 1.0 - static_cast<double>(mtn_frac) * 0.26 - (overland ? 0.0 : 0.22);
            double adj_my_pow = my_eff_pow * std::max(0.55, terrain_adj);
            double win_prob = adj_my_pow / std::max(1.0, adj_my_pow + t_bloc_pow);

            // Hard win-probability floor (never launch suicidal wars into NATO/CSTO or superior foes!)
            double min_win = 0.56 + (static_cast<double>(st.trait_caution) - 50.0) * 0.0022;
            if (tc.alliance_id > 0) min_win = std::max(min_win, 0.64);
            if (win_prob < min_win && !target_crippled) continue;

            double rel = get_relations_internal(c.id, nid);
            if (rel >= 30.0) continue; // Don't backstab friendly partners unprovoked!

            // Strategic prize: port access for landlocked nation, GDP, resources
            double prize = std::min(16.0, std::sqrt(std::max(1.0, tc.gdp_billions)) * 0.55);
            if (!i_have_coast) {
                for (const RegionData *rp : regions_dense) {
                    if (rp && rp->owner_id == nid && rp->is_coastal) { prize += 14.0; break; }
                }
            }
            // Dampen dogpiling tiny microstates when regional/strategic targets or peaceful growth make more sense
            if (tc.gdp_billions < 28.0 && c.gdp_billions > 400.0) prize -= 12.0;

            double trade_loss_pen = 0.0;
            for (const auto &tcon : trade_contracts) {
                if (tcon.active && ((tcon.seller_id == c.id && tcon.buyer_id == nid) ||
                                    (tcon.buyer_id == c.id && tcon.seller_id == nid))) {
                    trade_loss_pen += 14.0;
                }
            }

            double doc_bias = (st.doctrine == 5) ? 14.0
                            : ((st.doctrine == 0 || st.doctrine == 4) ? -18.0
                            : ((st.doctrine == 1 || st.doctrine == 2) ? -10.0 : -6.0));
            double rival_bonus = (nid == st.rival_cid) ? 10.0 : 0.0;
            double infamy_pen = c.aggression_infamy * 0.55 + (c.un_sanctions_days > 0 ? 20.0 : 0.0);
            double mtn_pen = static_cast<double>(mtn_frac) * 20.0;

            double util = (win_prob - 0.50) * 95.0 + prize + (-rel) * 0.28 + rival_bonus + doc_bias
                        - trade_loss_pen - infamy_pen - mtn_pen
                        + (static_cast<double>(st.trait_ambition) - 50.0) * 0.22;

            if (util > 12.0) {
                cands.push_back({nid, util, win_prob, rel});
            }
        }

        if (cands.empty()) continue;
        std::sort(cands.begin(), cands.end(), [](const WarCand &x, const WarCand &y) {
            return x.utility > y.utility;
        });
        if (cands.size() > 3) cands.resize(3);

        // Controlled probability gate scaled by best utility & difficulty (prevents early mass war spam!)
        const double best_u = cands[0].utility;
        const uint32_t act_chance = static_cast<uint32_t>(std::clamp(
            4.0 + (best_u - 12.0) * 0.42 + static_cast<double>(difficulty) * 2.5, 4.0, 28.0));
        if ((rng() % 100u) >= act_chance) continue;

        // Softmax temperature selection over top candidates using sim.rng -> natural variety across seeds!
        constexpr double kTemp = 10.0;
        double wsum = 0.0;
        double weights[3] = {0.0, 0.0, 0.0};
        for (size_t i = 0; i < cands.size(); ++i) {
            weights[i] = std::exp(std::clamp((cands[i].utility - best_u) / kTemp, -8.0, 0.0));
            wsum += weights[i];
        }
        double pick_r = (static_cast<double>(rng() % 10000u) / 10000.0) * wsum;
        size_t chosen_idx = 0;
        double acc = 0.0;
        for (size_t i = 0; i < cands.size(); ++i) {
            acc += weights[i];
            if (pick_r <= acc) { chosen_idx = i; break; }
        }
        const WarCand &pick = cands[chosen_idx];

        // Non-war escalation step first (sanctions / diplomatic friction) when relations aren't yet bitterly hostile
        if (pick.rel > -32.0 && (rng() % 100u) < 35u) {
            cmd_impose_sanctions(c.id, pick.nid, 0x01, false, false);
            adjust_relations_internal(c.id, pick.nid, -16.0);
            st.rival_cid = pick.nid;
            continue;
        }

        // Launch honest geopolitical war (respecting defensive bloc charters!)
        if (sandbox.enabled && sandbox.passive_ai) continue;
        declare_war_internal(c.id, pick.nid, true, "conquest");
        last_global_ai_war_tick = sim_tick;
        active_world_wars++;
    }
}

bool PixelWarSim::find_tactical_engage_spot(const UnitData &u, float ex, float ey, float ideal_dist,
                                            int8_t flank_bias, Vector2 &out_spot) const {
    const float sc = grid_scale_factor();
    const float eff_range = std::max(5.5f, u.fire_range) * sc;
    const float eff_range2 = eff_range * eff_range;
    const NavClass cls = u.cached_nav_class;
    const float sgn = (flank_bias >= 0) ? 1.0f : -1.0f;

    float bdx = u.x - ex;
    float bdy = u.y - ey;
    float blen = std::hypot(bdx, bdy);
    if (blen < 0.5f) {
        bdx = std::cos(u.facing_angle + 3.14159265f);
        bdy = std::sin(u.facing_angle + 3.14159265f);
        blen = 1.0f;
    } else {
        bdx /= blen;
        bdy /= blen;
    }
    const float base_ang = std::atan2(bdy, bdx);
    const float px_perp = -bdy;
    const float py_perp = bdx;

    const float crowd_r = (u.cached_is_armor ? 4.4f : 3.6f) * sc;
    const float crowd_r2 = crowd_r * crowd_r;
    const float max_flank_shift = (u.cached_is_armor ? 14.5f : 11.5f) * sc;

    float best_score = -1e18f;
    bool found = false;
    Vector2 best_pt(u.x, u.y);

    auto eval_candidate = [&](float cx, float cy) {
        cx = std::clamp(cx, 1.0f, static_cast<float>(grid_w - 2));
        cy = std::clamp(cy, 1.0f, static_cast<float>(grid_h - 2));
        const int32_t ix = static_cast<int32_t>(std::round(cx));
        const int32_t iy = static_cast<int32_t>(std::round(cy));
        if (!is_strict_land_cell(ix, iy)) return;
        if (!is_land_cell_steppable_ex(u.country_id, cls, ix, iy, 0)) return;

        const float d_en_x = cx - ex;
        const float d_en_y = cy - ey;
        const float d_en2 = d_en_x * d_en_x + d_en_y * d_en_y;
        const float d_en = std::sqrt(std::max(1e-4f, d_en2));
        // Strict forward progress guard: NEVER step non-artillery backwards away from enemy!
        if (!u.cached_is_artillery && d_en > blen + 1.2f * sc) return;
        const float d_me = std::hypot(cx - u.x, cy - u.y);

        // Count friendly crowding at candidate via O(1) L1-cached fast_buckets
        int ally_crowd = 0;
        int inf_crowd = 0;
        unit_spatial_grid.query_3x3_fast(cx, cy, [&](const SpatialUnitEntry &v) {
            if (v.id == u.id || v.country_id != u.country_id) return;
            float vx = v.x - cx;
            float vy = v.y - cy;
            if (vx * vx + vy * vy <= crowd_r2) {
                ally_crowd++;
                if (v.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) inf_crowd++;
            }
        });

        float score = 0.0f;
        if (d_en2 <= eff_range2 * 0.94f) {
            // Inside effective firing range! Strong bonus + slight preference for ideal standoff distance
            score += 42.0f - std::fabs(d_en - ideal_dist) * 0.65f;
        } else {
            // Outside firing range (enemy deeper behind border): reward closing as near to enemy as steppable!
            score += 18.0f - (d_en - eff_range) * 1.15f;
        }

        // Strongly penalize piling onto already-occupied friendly firing tiles (forces 2nd echelon onto flanks!)
        score -= static_cast<float>(ally_crowd) * (u.cached_is_armor ? 16.5f : 13.0f);
        if (u.cached_is_armor && inf_crowd >= 2) {
            score -= 10.0f; // Tanks avoid stacking behind dense infantry clumps
        }

        // Class-aware terrain & fortification affinity
        const size_t cidx = static_cast<size_t>(iy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ix);
        const uint8_t ter = cell_terrain[cidx];
        const uint8_t bk = get_cell_bunker(cidx);
        const uint16_t own = cell_owner[cidx];
        const bool own_or_ally = (own == static_cast<uint16_t>(u.country_id) || are_allies(u.country_id, static_cast<int32_t>(own)));

        if (u.cached_is_armor) {
            if (ter == 1) score += 9.5f;         // Open plains for armor breakthrough/flanking
            else if (ter == 3) score -= 22.0f;   // Armor avoids mountains
            else if (ter == 2 || ter == 6) score -= 4.5f;
        } else if (!u.cached_is_artillery) {
            if (bk > 0 && own_or_ally) score += 9.0f + static_cast<float>(bk) * 3.0f; // Infantry occupies friendly bunkers
            if (ter == 2 || ter == 6) score += 4.0f; // Forest cover
            else if (ter == 3) score += 5.5f;        // Mountain cover
        } else {
            // Artillery prefers safe rear distance (never right on top of enemy!)
            if (d_en < eff_range * 0.45f) score -= 35.0f;
            if (bk > 0 && own_or_ally) score += 6.0f;
        }

        // Slight preference for committed flank side & shorter march
        float lat_proj = (cx - ex) * px_perp + (cy - ey) * py_perp;
        if (lat_proj * sgn > 1.5f * sc) score += 3.5f;
        score -= d_me * 0.16f;

        if (d_me <= 24.0f * sc && has_clear_land_los(u.country_id, cls, u.x, u.y, cx, cy, false, 0)) {
            score += 7.5f;
        }

        if (score > best_score) {
            best_score = score;
            best_pt = Vector2(cx, cy);
            found = true;
        }
    };

    // 1) Direct firing & flanking arc around enemy target (covers 0..±82 deg at ideal and near-max firing range)
    static constexpr float kAngDeg[9] = {0.0f, 22.0f, -22.0f, 44.0f, -44.0f, 66.0f, -66.0f, 84.0f, -84.0f};
    const float r_near = std::clamp(ideal_dist, 3.0f * sc, eff_range * 0.90f);
    const float r_far = std::clamp(eff_range * 0.88f, r_near, eff_range * 0.95f);
    for (int k = 0; k < 9; ++k) {
        const float ang = base_ang + sgn * kAngDeg[k] * (3.14159265f / 180.0f);
        const float ca = std::cos(ang);
        const float sa = std::sin(ang);
        eval_candidate(ex + ca * r_near, ey + sa * r_near);
        if (std::fabs(r_far - r_near) > 1.8f * sc) {
            eval_candidate(ex + ca * r_far, ey + sa * r_far);
        }
    }

    // 2) If enemy is deeper behind an uncaptured border (or arc was blocked/crowded), probe along the ray back
    //    to friendly frontline + wide left/right 15..38 px flanking lanes parallel to the front!
    if (!found || best_score < 26.0f) {
        static constexpr float kLatFrac[7] = {0.0f, 0.36f, -0.36f, 0.72f, -0.72f, 1.15f, -1.15f};
        const float step_ray = std::max(3.0f, 2.4f * sc);
        const float max_ray = std::min(blen + 4.0f * sc, 36.0f * sc);
        for (int li = 0; li < 7; ++li) {
            const float lat = sgn * kLatFrac[li] * max_flank_shift;
            for (float rd = step_ray; rd <= max_ray; rd += step_ray) {
                const float cx = ex + bdx * rd + px_perp * lat;
                const float cy = ey + bdy * rd + py_perp * lat;
                const int32_t ix = std::clamp(static_cast<int32_t>(std::round(cx)), 1, grid_w - 2);
                const int32_t iy = std::clamp(static_cast<int32_t>(std::round(cy)), 1, grid_h - 2);
                if (is_land_cell_steppable_ex(u.country_id, cls, ix, iy, 0)) {
                    eval_candidate(static_cast<float>(ix), static_cast<float>(iy));
                    break; // Found the frontline edge along this flanking lane!
                }
            }
        }
    }

    if (found) {
        out_spot = best_pt;
        return true;
    }
    return false;
}

bool PixelWarSim::find_artillery_retreat_spot(const UnitData &u, float tx, float ty, Vector2 &out_spot) const {
    const float sc = grid_scale_factor();
    const float eff_range = std::max(12.0f, u.fire_range) * sc;
    const NavClass cls = u.cached_nav_class;

    float adx = u.x - tx;
    float ady = u.y - ty;
    float alen = std::hypot(adx, ady);
    if (alen < 0.5f) {
        const CountryData *cp = get_country_ptr(u.country_id);
        if (cp) {
            adx = cp->cap_x - u.x;
            ady = cp->cap_y - u.y;
            alen = std::max(1.0f, std::hypot(adx, ady));
        } else {
            adx = 1.0f; ady = 0.0f; alen = 1.0f;
        }
    }
    adx /= alen;
    ady /= alen;
    const float base_ang = std::atan2(ady, adx);

    static constexpr float kAngs[7] = {0.0f, 25.0f, -25.0f, 52.0f, -52.0f, 80.0f, -80.0f};
    const float dists[2] = {7.5f * sc, 12.5f * sc};

    float best_score = -1e18f;
    bool found = false;
    Vector2 best_pt(u.x, u.y);

    for (float d : dists) {
        for (int k = 0; k < 7; ++k) {
            const float ang = base_ang + kAngs[k] * (3.14159265f / 180.0f);
            const float cx = std::clamp(u.x + std::cos(ang) * d, 1.0f, static_cast<float>(grid_w - 2));
            const float cy = std::clamp(u.y + std::sin(ang) * d, 1.0f, static_cast<float>(grid_h - 2));
            const int32_t ix = static_cast<int32_t>(std::round(cx));
            const int32_t iy = static_cast<int32_t>(std::round(cy));
            if (!is_strict_land_cell(ix, iy)) continue;
            if (!is_land_cell_steppable_ex(u.country_id, cls, ix, iy, 0)) continue;

            const float d_thr = std::hypot(cx - tx, cy - ty);
            if (d_thr <= alen + 1.5f * sc) continue;

            // Bonus for friendly screening forces located between the threat and the retreat position
            int screen_allies = 0;
            const float mid_x = (tx + cx) * 0.5f;
            const float mid_y = (ty + cy) * 0.5f;
            unit_spatial_grid.query_3x3_fast(mid_x, mid_y, [&](const SpatialUnitEntry &v) {
                if (v.country_id == u.country_id && v.id != u.id && v.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                    float mdx = v.x - mid_x;
                    float mdy = v.y - mid_y;
                    if (mdx * mdx + mdy * mdy <= (9.0f * sc) * (9.0f * sc)) screen_allies++;
                }
            });

            float score = d_thr * 1.4f + static_cast<float>(std::min(screen_allies, 4)) * 7.5f;
            if (d_thr <= eff_range * 0.92f) score += 14.0f; // Keep firing from safe standoff!
            if (has_clear_land_los(u.country_id, cls, u.x, u.y, cx, cy, false, 0)) score += 10.0f;

            if (score > best_score) {
                best_score = score;
                best_pt = Vector2(cx, cy);
                found = true;
            }
        }
    }

    if (found) {
        out_spot = best_pt;
        return true;
    }
    return false;
}

void PixelWarSim::step_aviation_missions() {
    auto &uvec = units.dense();
    const float sc = grid_scale_factor();
    const float radar_patrol_r = 78.0f * sc;
    const float radar_patrol_r2 = radar_patrol_r * radar_patrol_r;
    const float orbit_r = 11.5f * sc;

    for (size_t i = 0; i < uvec.size(); ++i) {
        UnitData &u = uvec[i];
        if (u.domain != 1 || u.hp <= 0.0f || u.garrison_base_id > 0) continue;

        const CountryData *cp = get_country_ptr(u.country_id);
        CountryEcoProfile *ep = get_eco_ptr(u.country_id);
        const bool at_war = (cp && !cp->wars_with.empty());
        const bool no_fuel = (ep && (ep->fuel_deficit_active || ep->stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE));
        const float eff_r = std::max(14.0f, u.fire_range) * sc;

        auto refuel_from_stock = [&](float max_gain) {
            if (u.air_fuel >= 99.5f) return;
            if (!ep) { u.air_fuel = std::min(100.0f, u.air_fuel + max_gain); return; }
            const uint16_t kfu = static_cast<uint16_t>(CommodityId::FUEL);
            constexpr int64_t kRefuelBatch = 25LL; // 0.25 FUEL unit per refuel step
            if (ep->stock[kfu] >= kRefuelBatch) {
                ledger_consume_commodity(u.country_id, kfu, kRefuelBatch);
                ep->daily_cons[kfu] = safe_add_i64(ep->daily_cons[kfu], kRefuelBatch);
                ep->daily_army_cons[kfu] = safe_add_i64(ep->daily_army_cons[kfu], kRefuelBatch);
                u.air_fuel = std::min(100.0f, u.air_fuel + max_gain);
            }
        };

        // 1. RTB (Returning to nearest friendly airbase/city/carrier to rearm & refuel)
        if (u.air_mission == static_cast<uint8_t>(AirMission::RTB)) {
            Vector2 home = find_nearest_airbase_point(u.country_id, u.x, u.y);
            float dh = std::hypot(home.x - u.x, home.y - u.y);
            if (dh <= 6.5f * sc) {
                u.air_ammo = std::min(100.0f, u.air_ammo + 22.0f);
                refuel_from_stock(25.0f);
                u.hp = std::min(u.max_hp, u.hp + 1.0f);
                u.org = std::min(u.max_org, u.org + 3.5f);
                u.target_x = u.x;
                u.target_y = u.y;
                if (u.air_ammo >= 98.0f && u.air_fuel >= 98.0f && !no_fuel) {
                    uint8_t resume_m = (u.air_prev_mission >= 1 && u.air_prev_mission <= 3)
                        ? u.air_prev_mission
                        : ((u.type_id == "fighter") ? static_cast<uint8_t>(AirMission::SUPERIORITY)
                                                    : static_cast<uint8_t>(AirMission::CAS));
                    u.air_mission = resume_m;
                    if (u.group_goal_x > 1.0f || u.group_goal_y > 1.0f) {
                        u.target_x = u.group_goal_x;
                        u.target_y = u.group_goal_y;
                        u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                    }
                }
            } else {
                u.target_x = home.x;
                u.target_y = home.y;
                u.path_waypoints.clear();
                u.path_wp_idx = 0;
                u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
            }
            continue;
        }

        // 2. STANDBY (Parked at airbase: top off ammo/fuel, auto-scramble if enemy enters 48*sc & fuel > 0!)
        if (u.air_mission == static_cast<uint8_t>(AirMission::STANDBY)) {
            u.air_ammo = std::min(100.0f, u.air_ammo + 12.0f);
            refuel_from_stock(15.0f);
            if (at_war && !no_fuel && u.air_fuel >= 35.0f && !u.hold_position && ((sim_tick + u.id) % 6ULL == 0ULL)) {
                bool scramble = false;
                float sx = u.x, sy = u.y;
                const float scr_r2 = (48.0f * sc) * (48.0f * sc);
                unit_spatial_grid.query_radius(u.x, u.y, 48.0f * sc, [&](uint32_t b_idx) {
                    if (scramble) return;
                    const UnitData &b = uvec[b_idx];
                    if (b.hp <= 0.0f || b.garrison_base_id > 0 || b.embarked_ship_id > 0) return;
                    if (!are_at_war(u.country_id, b.country_id)) return;
                    float dx = b.x - u.x, dy = b.y - u.y;
                    if (dx * dx + dy * dy <= scr_r2) {
                        scramble = true;
                        sx = b.x; sy = b.y;
                    }
                });
                if (scramble) {
                    uint8_t sm = (u.type_id == "fighter")
                        ? static_cast<uint8_t>(AirMission::SUPERIORITY)
                        : static_cast<uint8_t>(AirMission::CAS);
                    u.air_mission = sm;
                    u.air_prev_mission = sm;
                    u.group_goal_x = sx;
                    u.group_goal_y = sy;
                    u.target_x = sx;
                    u.target_y = sy;
                    u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                }
            }
            continue;
        }

        // 3. ACTIVE SORTIE (AIR_SUPERIORITY, AIR_CAS, AIR_ESCORT)
        u.air_fuel = std::max(0.0f, u.air_fuel - (no_fuel ? 0.35f : 0.14f));
        if (u.air_fuel < (no_fuel ? 30.0f : 14.0f) || u.air_ammo <= 0.5f) {
            u.air_prev_mission = u.air_mission;
            u.air_mission = static_cast<uint8_t>(AirMission::RTB);
            u.target_unit_id = 0;
            Vector2 home = find_nearest_airbase_point(u.country_id, u.x, u.y);
            u.target_x = home.x;
            u.target_y = home.y;
            u.path_waypoints.clear();
            u.path_wp_idx = 0;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
            continue;
        }

        if (u.group_goal_x <= 1.0f && u.group_goal_y <= 1.0f) {
            u.group_goal_x = u.x;
            u.group_goal_y = u.y;
        }
        float ax = u.group_goal_x;
        float ay = u.group_goal_y;

        // ESCORT mode: anchor onto nearest active friendly ground/naval group within 85*sc
        if (u.air_mission == static_cast<uint8_t>(AirMission::ESCORT) && ((sim_tick + u.id) % 5ULL == 0ULL)) {
            float best_fd2 = (85.0f * sc) * (85.0f * sc);
            unit_spatial_grid.query_3x3(ax, ay, [&](uint32_t f_idx) {
                const UnitData &fu = uvec[f_idx];
                if (fu.hp <= 0.0f || fu.domain == 1 || fu.garrison_base_id > 0 || fu.embarked_ship_id > 0) return;
                if (fu.country_id != u.country_id && !are_allies(u.country_id, fu.country_id)) return;
                float dx = fu.x - ax, dy = fu.y - ay;
                float d2 = dx * dx + dy * dy;
                if (d2 < best_fd2) { best_fd2 = d2; ax = fu.x; ay = fu.y; }
            });
            u.group_goal_x = ax;
            u.group_goal_y = ay;
        }

        // Wide 360-degree radar acquisition around BOTH aircraft & patrol anchor (eliminates idle hovering!)
        const UnitData *best_tgt = nullptr;
        if (at_war) {
            if (u.target_unit_id > 0) {
                const UnitData *cur_t = units.find_ptr(u.target_unit_id);
                if (cur_t && cur_t->hp > 0.0f && cur_t->garrison_base_id == 0 && cur_t->embarked_ship_id == 0 &&
                    are_at_war(u.country_id, cur_t->country_id)) {
                    float d2a = (cur_t->x - ax) * (cur_t->x - ax) + (cur_t->y - ay) * (cur_t->y - ay);
                    float d2u = (cur_t->x - u.x) * (cur_t->x - u.x) + (cur_t->y - u.y) * (cur_t->y - u.y);
                    if (d2a <= radar_patrol_r2 * 1.35f || d2u <= radar_patrol_r2) {
                        best_tgt = cur_t;
                    }
                }
            }
            if (!best_tgt || ((sim_tick + u.id) % 4ULL == 0ULL)) {
                const bool is_cas = (u.air_mission == static_cast<uint8_t>(AirMission::CAS)) ||
                                    (u.type_id == "bomber" || u.type_id == "attack_heli" || u.type_id == "uav");
                float best_sc = -1e18f;
                auto eval_air_cand = [&](uint32_t b_idx) {
                    const UnitData &b = uvec[b_idx];
                    if (b.hp <= 0.0f || b.garrison_base_id > 0 || b.embarked_ship_id > 0) return;
                    if (!are_at_war(u.country_id, b.country_id)) return;
                    float dx_a = b.x - ax, dy_a = b.y - ay;
                    float dx_u = b.x - u.x, dy_u = b.y - u.y;
                    float d2_a = dx_a * dx_a + dy_a * dy_a;
                    float d2_u = dx_u * dx_u + dy_u * dy_u;
                    if (d2_a > radar_patrol_r2 && d2_u > radar_patrol_r2) return;
                    float d = std::sqrt(std::max(1.0f, d2_u));
                    float sc_v = -d * 0.45f;
                    if (!is_cas) {
                        if (b.domain == 1) sc_v += (b.type_id == "bomber" || b.type_id == "uav") ? 65.0f : 56.0f;
                        else if (b.cached_is_artillery) sc_v += 30.0f;
                        else sc_v += 18.0f;
                    } else {
                        if (b.cached_is_artillery) sc_v += 48.0f;
                        else if (b.cached_is_armor || b.cached_is_transport) sc_v += 34.0f;
                        else if (b.domain == 0 || b.domain == 2) sc_v += 26.0f;
                        else sc_v += 16.0f;
                    }
                    if (sc_v > best_sc) {
                        best_sc = sc_v;
                        best_tgt = &b;
                    }
                };
                unit_spatial_grid.query_radius(u.x, u.y, radar_patrol_r, eval_air_cand);
                if (std::hypot(ax - u.x, ay - u.y) > 22.0f * sc) {
                    unit_spatial_grid.query_radius(ax, ay, radar_patrol_r, eval_air_cand);
                }
            }
        }

        // Smooth pursuit & banking orbit: stays cleanly inside eff_r so weapons fire every reload without circling stalls!
        if (best_tgt) {
            float d_t = std::hypot(best_tgt->x - u.x, best_tgt->y - u.y);
            if (d_t > eff_r * 0.72f) {
                u.target_x = best_tgt->x;
                u.target_y = best_tgt->y;
            } else {
                u.air_orbit_phase += 0.14f;
                const float bank_r = eff_r * 0.48f;
                u.target_x = std::clamp(best_tgt->x + std::cos(u.air_orbit_phase) * bank_r, 1.0f, static_cast<float>(grid_w - 2));
                u.target_y = std::clamp(best_tgt->y + std::sin(u.air_orbit_phase) * bank_r, 1.0f, static_cast<float>(grid_h - 2));
            }
            u.path_waypoints.clear();
            u.path_wp_idx = 0;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        } else {
            // Smooth continuous patrol orbit around (ax, ay) so active squadron stays visibly airborne!
            float d_anchor = std::hypot(ax - u.x, ay - u.y);
            if (d_anchor > orbit_r * 1.85f) {
                u.target_x = ax;
                u.target_y = ay;
            } else {
                u.air_orbit_phase += 0.08f;
                u.target_x = std::clamp(ax + std::cos(u.air_orbit_phase + static_cast<float>(u.id % 11) * 0.57f) * orbit_r,
                                        1.0f, static_cast<float>(grid_w - 2));
                u.target_y = std::clamp(ay + std::sin(u.air_orbit_phase + static_cast<float>(u.id % 11) * 0.57f) * orbit_r,
                                        1.0f, static_cast<float>(grid_h - 2));
            }
            u.path_waypoints.clear();
            u.path_wp_idx = 0;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
        }
    }
}

void PixelWarSim::step_maritime_trade_and_naval() {
    auto &uvec = units.dense();
    const float sc = grid_scale_factor();

    // 1. Update transport cargo counts & sync embarked land units' positions to their transport ship
    for (UnitData &u : uvec) {
        if (u.domain == 2 && u.cached_is_transport) u.cached_cargo_count = 0;
    }
    for (UnitData &u : uvec) {
        if (u.hp <= 0.0f) continue;
        if (u.embarked_ship_id > 0) {
            UnitData *sh = units.find_ptr(u.embarked_ship_id);
            if (!sh || sh->hp <= 0.0f || sh->domain != 2 || !sh->cached_is_transport) {
                u.embarked_ship_id = 0;
                u.hp = 0.0f;
            } else {
                u.x = sh->x;
                u.y = sh->y;
                u.target_x = sh->x;
                u.target_y = sh->y;
                u.in_combat = false;
                u.encircled = false;
                u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                sh->cached_cargo_count++;
            }
        }
    }

    // 2. Process coastal boarding (land units with heading_to_ship_id > 0)
    const float board_r2 = (11.5f * sc) * (11.5f * sc);
    for (UnitData &u : uvec) {
        if (u.hp <= 0.0f || u.domain != 0 || u.heading_to_ship_id == 0 || u.embarked_ship_id > 0) continue;
        UnitData *sh = units.find_ptr(u.heading_to_ship_id);
        if (!sh || sh->hp <= 0.0f || sh->country_id != u.country_id || !sh->cached_is_transport) {
            u.heading_to_ship_id = 0;
            continue;
        }
        float dx = sh->x - u.x;
        float dy = sh->y - u.y;
        float d_beach = std::hypot(sh->landing_x - u.x, sh->landing_y - u.y);
        float d_sh_beach = std::hypot(sh->landing_x - sh->x, sh->landing_y - sh->y);
        if ((dx * dx + dy * dy <= board_r2) || (d_beach <= 5.5f * sc && d_sh_beach <= 12.0f * sc)) {
            if (sh->cached_cargo_count < 5) {
                u.embarked_ship_id = sh->id;
                u.heading_to_ship_id = 0;
                u.target_unit_id = 0;
                u.in_combat = false;
                u.lasso_order_id = 0;
                u.path_waypoints.clear();
                u.path_wp_idx = 0;
                u.x = sh->x;
                u.y = sh->y;
                u.target_x = sh->x;
                u.target_y = sh->y;
                u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                sh->cached_cargo_count++;
            } else {
                u.heading_to_ship_id = 0;
            }
        }
    }

    // 3. Process Deferred Expeditionary Sealift, Amphibious Disembarkation (NAVAL_LANDING) & Escort Shadowing
    for (UnitData &sh : uvec) {
        if (sh.hp <= 0.0f || sh.domain != 2) continue;

        if (sh.cached_is_transport && sh.naval_mission == static_cast<uint8_t>(NavalMission::EMBARK_WAIT) &&
            sh.pending_amphib_x > 1.0f && sh.cached_cargo_count > 0) {
            bool any_still_boarding = false;
            for (const UnitData &lu : uvec) {
                if (lu.hp > 0.0f && lu.heading_to_ship_id == sh.id && lu.embarked_ship_id == 0) {
                    any_still_boarding = true;
                    break;
                }
            }
            if (!any_still_boarding || sh.cached_cargo_count >= 5) {
                float lx = sh.pending_amphib_x;
                float ly = sh.pending_amphib_y;
                sh.pending_amphib_x = 0.0f;
                sh.pending_amphib_y = 0.0f;
                cmd_disembark_ship(sh.country_id, static_cast<int64_t>(sh.id), lx, ly);
            }
        }

        if (sh.cached_is_transport && sh.naval_mission == static_cast<uint8_t>(NavalMission::LANDING)) {
            float d_drop = std::hypot(sh.target_x - sh.x, sh.target_y - sh.y);
            float d_beach = std::hypot(sh.landing_x - sh.x, sh.landing_y - sh.y);
            if (d_drop <= 5.5f * sc || d_beach <= 10.5f * sc) {
                const int bx = std::clamp(static_cast<int>(std::round(sh.landing_x)), 1, grid_w - 2);
                const int by = std::clamp(static_cast<int>(std::round(sh.landing_y)), 1, grid_h - 2);
                const size_t bidx = static_cast<size_t>(by) * static_cast<size_t>(grid_w) + static_cast<size_t>(bx);
                const uint16_t beach_own = cell_owner[bidx];
                const bool hostile_beach = (beach_own > 0 && beach_own != static_cast<uint16_t>(sh.country_id) &&
                                            are_at_war(sh.country_id, beach_own));

                // Establish honest amphibious tactical beachhead on undefended immediate landing cells
                if (hostile_beach) {
                    const int brad = std::max(2, static_cast<int>(std::round(2.5f * sc)));
                    for (int dy = -brad; dy <= brad; ++dy) {
                        for (int dx = -brad; dx <= brad; ++dx) {
                            if (dx * dx + dy * dy > brad * brad) continue;
                            int nx = bx + dx, ny = by + dy;
                            if (nx < 1 || nx >= grid_w - 1 || ny < 1 || ny >= grid_h - 1) continue;
                            uint32_t cidx = static_cast<uint32_t>(ny * grid_w + nx);
                            if (cell_terrain[cidx] == 0) continue;
                            uint16_t old_o = cell_owner[cidx];
                            if (old_o == beach_own) {
                                cell_owner[cidx] = static_cast<uint16_t>(sh.country_id);
                                clear_cell_capture(cidx);
                                if (CountryData *ocp = get_country_ptr(old_o)) if (ocp->current_cells > 0) ocp->current_cells--;
                                if (CountryData *ncp = get_country_ptr(sh.country_id)) ncp->current_cells++;
                                mark_cell_dirty(cidx);
                            }
                        }
                    }
                    supply_dirty = true;
                }

                // Unload all embarked divisions cleanly onto steppable beachhead spiral cells!
                int32_t unloaded = 0;
                for (UnitData &lu : uvec) {
                    if (lu.hp <= 0.0f || lu.embarked_ship_id != sh.id) continue;
                    lu.embarked_ship_id = 0;
                    Vector2 spot = find_free_spawn_cell_spiral(sh.country_id, 0, sh.landing_x, sh.landing_y, 1.8f);
                    if (!is_strict_land_cell(static_cast<int32_t>(std::round(spot.x)), static_cast<int32_t>(std::round(spot.y)))) {
                        spot = find_nearest_coastal_land_cell(sh.country_id, sh.landing_x, sh.landing_y, 48.0f, true);
                        if (spot.x < 0.0f || !is_strict_land_cell(static_cast<int32_t>(std::round(spot.x)), static_cast<int32_t>(std::round(spot.y)))) {
                            spot = find_strict_country_land_cell(sh.country_id, sh.landing_x, sh.landing_y, true, true);
                        }
                    }
                    lu.x = spot.x;
                    lu.y = spot.y;
                    lu.target_x = spot.x;
                    lu.target_y = spot.y;
                    lu.group_goal_x = spot.x;
                    lu.group_goal_y = spot.y;
                    lu.path_waypoints.clear();
                    lu.path_wp_idx = 0;
                    lu.supply = 100.0f;
                    lu.org = std::max(lu.org, 65.0f);
                    lu.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                    unloaded++;
                }
                sh.cached_cargo_count = 0;
                sh.naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
                sh.target_x = sh.x;
                sh.target_y = sh.y;
                sh.path_waypoints.clear();
                sh.path_wp_idx = 0;
                if (unloaded > 0 && (sh.country_id == human_country_id || (hostile_beach && static_cast<int32_t>(beach_own) == human_country_id))) {
                    push_event("capture",
                               hostile_beach ? ("Морской десант высажен на побережье противника (" + std::to_string(unloaded) + " див.)")
                                             : ("Высадка войск на побережье завершена (" + std::to_string(unloaded) + " див.)"),
                               sh.landing_x, sh.landing_y, sh.country_id, hostile_beach ? static_cast<int32_t>(beach_own) : 0);
                }
            }
        } else if (sh.naval_mission == static_cast<uint8_t>(NavalMission::ESCORT) && ((sim_tick + sh.id) % 5ULL == 0ULL)) {
            const UnitData *vip = units.find_ptr(sh.escort_target_id);
            if (!vip || vip->hp <= 0.0f || vip->domain != 2) {
                sh.escort_target_id = 0;
                sh.naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
            } else {
                // First check if a hostile raider threatens the escorted ship within 34*sc!
                const UnitData *raider = nullptr;
                float best_rd2 = (34.0f * sc) * (34.0f * sc);
                const CountryData *cp = get_country_ptr(sh.country_id);
                if (cp && !cp->wars_with.empty()) {
                    for (const UnitData &eu : uvec) {
                        if (eu.hp <= 0.0f || eu.domain != 2 || !are_at_war(sh.country_id, eu.country_id)) continue;
                        float rdx = eu.x - vip->x, rdy = eu.y - vip->y;
                        float rd2 = rdx * rdx + rdy * rdy;
                        if (rd2 < best_rd2) { best_rd2 = rd2; raider = &eu; }
                    }
                }
                float gx = raider ? raider->x : (vip->x + std::cos(static_cast<float>(sh.id % 7) * 0.9f) * 5.0f * sc);
                float gy = raider ? raider->y : (vip->y + std::sin(static_cast<float>(sh.id % 7) * 0.9f) * 5.0f * sc);
                if (!is_water_cell(static_cast<int32_t>(std::round(gx)), static_cast<int32_t>(std::round(gy)))) {
                    gx = vip->x; gy = vip->y;
                }
                if (std::hypot(gx - sh.x, gy - sh.y) > 4.5f * sc) {
                    const bool los_ok = has_clear_water_los(sh.x, sh.y, gx, gy);
                    assign_unit_nav_path(sh, los_ok ? std::vector<Vector2>{Vector2(gx, gy)} : std::vector<Vector2>{}, gx, gy, gx, gy);
                    if (!los_ok) sh.needs_repath = true;
                    sh.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                }
            }
        }
    }

    // 4. Process Active Maritime Trade Routes (voyage turnaround, blockade check, war cancellation)
    if (!maritime_trade_routes.empty()) {
        const float blk_r2 = (22.0f * sc) * (22.0f * sc);
        const bool check_blk = (sim_tick % 6 == 0);
        for (auto it = maritime_trade_routes.begin(); it != maritime_trade_routes.end();) {
            MaritimeTradeRoute &tr = it->second;
            UnitData *sh = units.find_ptr(tr.ship_id);
            const RegionData *ra = get_region_ptr(tr.port_a_region_id);
            const RegionData *rb = get_region_ptr(tr.port_b_region_id);
            if (!tr.active || !sh || sh->hp <= 0.0f || !ra || !rb ||
                ra->owner_id != tr.owner_id || are_at_war(tr.owner_id, rb->owner_id)) {
                if (sh) {
                    sh->trade_route_id = 0;
                    if (sh->naval_mission == static_cast<uint8_t>(NavalMission::TRADE)) {
                        sh->naval_mission = static_cast<uint8_t>(NavalMission::IDLE);
                    }
                }
                it = maritime_trade_routes.erase(it);
                continue;
            }
            tr.partner_country_id = rb->owner_id;

            // Check enemy naval blockade near Port A, Port B, or the trade ship itself
            if (check_blk) {
                tr.blockaded = false;
                const CountryData *ocp = get_country_ptr(tr.owner_id);
                if (ocp && !ocp->wars_with.empty()) {
                    for (const UnitData &eu : uvec) {
                        if (eu.hp <= 0.0f || eu.domain != 2 || eu.cached_is_trade || eu.cached_is_transport) continue;
                        if (!are_at_war(tr.owner_id, eu.country_id)) continue;
                        float da = (eu.x - tr.port_a_wx) * (eu.x - tr.port_a_wx) + (eu.y - tr.port_a_wy) * (eu.y - tr.port_a_wy);
                        float db = (eu.x - tr.port_b_wx) * (eu.x - tr.port_b_wx) + (eu.y - tr.port_b_wy) * (eu.y - tr.port_b_wy);
                        float ds = (eu.x - sh->x) * (eu.x - sh->x) + (eu.y - sh->y) * (eu.y - sh->y);
                        if (da <= blk_r2 || db <= blk_r2 || ds <= blk_r2) {
                            tr.blockaded = true;
                            break;
                        }
                    }
                }
            }

            // Voyage turnaround upon arriving at destination port -> pays voyage bonus & reverses route!
            const float dst_x = tr.heading_to_b ? tr.port_b_wx : tr.port_a_wx;
            const float dst_y = tr.heading_to_b ? tr.port_b_wy : tr.port_a_wy;
            if (std::hypot(dst_x - sh->x, dst_y - sh->y) <= 5.5f * sc) {
                if (!tr.blockaded) {
                    int64_t bonus_c = std::max<int64_t>(0, double_to_cents(tr.daily_value * 0.45));
                    if (bonus_c > 0) ledger_add_money(tr.owner_id, bonus_c);
                }
                tr.heading_to_b = !tr.heading_to_b;
                const float nxt_x = tr.heading_to_b ? tr.port_b_wx : tr.port_a_wx;
                const float nxt_y = tr.heading_to_b ? tr.port_b_wy : tr.port_a_wy;
                std::vector<Vector2> leg = tr.sea_path;
                if (!tr.heading_to_b) std::reverse(leg.begin(), leg.end());
                assign_unit_nav_path(*sh, leg, nxt_x, nxt_y, nxt_x, nxt_y);
                sh->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
            }
            ++it;
        }
    }
}

void PixelWarSim::step_units_and_combat() {
    using Clk = std::chrono::steady_clock;
    auto t_p0 = perf_profiling_enabled ? Clk::now() : Clk::time_point{};
    flush_nav_grid_updates();
    auto t_p1 = perf_profiling_enabled ? Clk::now() : Clk::time_point{};
    if (perf_profiling_enabled) {
        double ms = std::chrono::duration<double, std::milli>(t_p1 - t_p0).count();
        PerfAccum::add(perf_acc.sum_nav_flush, perf_acc.max_nav_flush, ms);
    }
    if (bases_cache_dirty) {
        rebuild_active_bases_cache();
    }
    const float sc = grid_scale_factor();
    const float move_scale = (grid_w >= 4800) ? (sc * 1.28f) : (sc * 1.12f); // Crisp spacious division march speed on 5760x2880 & 3840x1920!

    // ==================== STAGE 3: BUILD O(1) SPATIAL HASH GRID FOR ALL ACTIVE UNITS ====================
    const float spatial_cell = std::max(28.0f, 30.0f * sc);
    const float sep_cell_sz = std::max(10.0f, 6.0f * sc);
    unit_spatial_grid.reset(grid_w, grid_h, spatial_cell);
    unit_spatial_grid.reset_fast(grid_w, grid_h, sep_cell_sz);
    auto &uvec = units.dense();
    const size_t u_cnt_init = uvec.size();
    scratch_warring_dense.clear();
    scratch_repath_dense.clear();
    if (scratch_warring_dense.capacity() < u_cnt_init) scratch_warring_dense.reserve(u_cnt_init);

    const size_t csz = std::max<size_t>(1, country_by_id.size());
    scratch_ucnt_by_cid.assign(csz, 0);

    for (size_t i = 0; i < u_cnt_init; ++i) {
        UnitData &u = uvec[i];
        if (u.country_id > 0 && static_cast<size_t>(u.country_id) < csz) {
            scratch_ucnt_by_cid[static_cast<size_t>(u.country_id)]++;
        }
        u.in_combat = false;
        if (u.out_of_combat_ticks < 10000) u.out_of_combat_ticks++;
        if (u.fire_cooldown > 0.0f) u.fire_cooldown = std::max(0.0f, u.fire_cooldown - 1.0f);
        if (u.disengage_ticks > 0) u.disengage_ticks--;
        if (u.reroute_cooldown > 0) u.reroute_cooldown--;
        if (u.tactical_cooldown > 0) u.tactical_cooldown--;

        if (u.hp <= 0.0f) continue;
        if (u.garrison_base_id == 0 && u.embarked_ship_id == 0) {
            unit_spatial_grid.insert(static_cast<uint32_t>(i), u.x, u.y);
            if (u.domain == 0) {
                unit_spatial_grid.insert_fast({static_cast<uint32_t>(i), u.id, u.x, u.y, u.country_id, u.facing_angle,
                                               static_cast<uint8_t>(u.domain), u.combat_state});
            }
            const CountryData *cp = get_country_ptr(u.country_id);
            const CountryData *ehp = (u.expeditionary_host_id > 0) ? get_country_ptr(u.expeditionary_host_id) : nullptr;
            if ((cp && !cp->wars_with.empty()) || (ehp && !ehp->wars_with.empty())) {
                scratch_warring_dense.push_back(static_cast<uint32_t>(i));
            }
        }
    }

    // Run lightweight O(air_units) aviation sortie/patrol/RTB state machine using freshly built spatial grid!
    step_aviation_missions();

    // Precompute per-country over-supply readiness ceiling (flat array, ZERO unordered_map!)
    scratch_sup_cap_by_cid.assign(csz, 100.0f);
    for (CountryData *cp : countries_dense) {
        const int32_t cid = cp->id;
        if (cid <= 0 || static_cast<size_t>(cid) >= csz) continue;
        const int32_t ucnt = scratch_ucnt_by_cid[static_cast<size_t>(cid)];
        cp->cached_unit_count = ucnt;
        if (ucnt <= 0) continue;
        int32_t lim = std::clamp(cp->cached_supply_limit, 5, 65);
        float cap_val = 100.0f;
        if (ucnt > lim) {
            float excess = static_cast<float>(ucnt - lim) / static_cast<float>(std::max(1, lim));
            cap_val = std::clamp(100.0f - excess * 65.0f, 25.0f, 100.0f);
        }
        if (cp->res_oil < 1.0) {
            cap_val = std::min(cap_val, 58.0f);
        }
        scratch_sup_cap_by_cid[static_cast<size_t>(cid)] = cap_val;
    }
    auto t_p2 = perf_profiling_enabled ? Clk::now() : Clk::time_point{};
    if (perf_profiling_enabled) {
        double ms = std::chrono::duration<double, std::milli>(t_p2 - t_p1).count();
        PerfAccum::add(perf_acc.sum_spatial_build, perf_acc.max_spatial_build, ms);
    }

    // Bounded cover mitigation: max -55% incoming damage (NEVER 99% invincible bunkers!)
    auto get_cover_damage_mult = [&](size_t cidx, int ix, int iy, bool shooter_is_artillery) -> float {
        float red = static_cast<float>(get_cell_bunker(cidx)) * 0.055f; // up to -27.5% at bunker lvl 5
        uint8_t t = cell_terrain[cidx];
        if (t == 3) red += 0.22f;                 // Mountains
        else if (t == 2 || t == 6) red += 0.10f;  // Forest / Taiga
        if ((ix > 0 && cell_terrain[cidx - 1] == 0) ||
            (ix + 1 < grid_w && cell_terrain[cidx + 1] == 0) ||
            (iy > 0 && cell_terrain[cidx - grid_w] == 0) ||
            (iy + 1 < grid_h && cell_terrain[cidx + grid_w] == 0)) {
            red += 0.10f; // River / coast cover
        }
        uint16_t rid = cell_region[cidx];
        if (const RegionData *rp = get_region_ptr(rid)) {
            float dx = rp->cx - static_cast<float>(ix);
            float dy = rp->cy - static_cast<float>(iy);
            if (dx * dx + dy * dy <= (6.5f * sc) * (6.5f * sc)) {
                if (rp->is_capital) red += 0.22f;
                else if (rp->population >= 500000) red += 0.16f;
                else red += 0.10f;
            }
        }
        if (shooter_is_artillery) {
            red *= 0.45f; // Artillery / MLRS bypasses more than half of trenches & urban cover!
        }
        float capped_red = std::clamp(red, 0.0f, 0.55f);
        return 1.0f - capped_red;
    };

    // ==================== STAGE 4: DIRECT UNIT-VS-UNIT TARGETING, SALVOS & DEATHS ====================
    scratch_war_clusters.clear();
    const float cluster_r2 = (14.0f * sc) * (14.0f * sc);

    auto add_war_summary = [&](float mx, float my, const UnitData &a, const UnitData &b) {
        int32_t s1 = std::min(a.country_id, b.country_id);
        int32_t s2 = std::max(a.country_id, b.country_id);
        BattleSummaryCluster *cl_ptr = nullptr;
        for (auto &cl : scratch_war_clusters) {
            if (cl.side_a == s1 && cl.side_b == s2) {
                float cx = cl.sum_x / std::max(1, cl.count);
                float cy = cl.sum_y / std::max(1, cl.count);
                float dx = cx - mx, dy = cy - my;
                if (dx * dx + dy * dy <= cluster_r2) { cl_ptr = &cl; break; }
            }
        }
        if (!cl_ptr) {
            BattleSummaryCluster nc;
            nc.side_a = s1; nc.side_b = s2;
            scratch_war_clusters.push_back(nc);
            cl_ptr = &scratch_war_clusters.back();
        }
        cl_ptr->sum_x += mx;
        cl_ptr->sum_y += my;
        cl_ptr->count++;
        float pa = (a.attack + a.defense) * std::max(0.15f, a.hp / std::max(1.0f, a.max_hp));
        float pb = (b.attack + b.defense) * std::max(0.15f, b.hp / std::max(1.0f, b.max_hp));
        if (a.country_id == cl_ptr->side_a) {
            cl_ptr->power_a += pa; cl_ptr->power_b += pb;
            cl_ptr->org_a += a.org; cl_ptr->org_b += b.org;
        } else {
            cl_ptr->power_a += pb; cl_ptr->power_b += pa;
            cl_ptr->org_a += b.org; cl_ptr->org_b += a.org;
        }
        cl_ptr->units_a++; cl_ptr->units_b++;
    };

    scratch_unit_local_adv.assign(u_cnt_init, 1.0f);
    scratch_unit_scan.assign(u_cnt_init, UnitCombatScan{});

    auto mp_for = [](const UnitData &u, float hp_dmg) -> int64_t {
        return static_cast<int64_t>(std::llround(static_cast<double>(hp_dmg / std::max(1.0f, u.max_hp)) * static_cast<double>(u.cached_manpower_cost)));
    };

    const float bal_r2 = (14.0f * sc) * (14.0f * sc);
    const float ally_near_r2 = (5.2f * sc) * (5.2f * sc);
    const float ally_ahead_r2 = (9.0f * sc) * (9.0f * sc);
    const float coop_ally_r2 = (30.0f * sc) * (30.0f * sc);
    const float splash_r2 = (4.2f * sc) * (4.2f * sc);
    const float clump_r2 = (7.5f * sc) * (7.5f * sc);

    for (uint32_t a_idx : scratch_warring_dense) {
        UnitData &a = uvec[a_idx];
        if (a.hp <= 0.0f || a.garrison_base_id > 0 || a.embarked_ship_id > 0) continue;
        if (a.cached_is_trade || a.fire_range <= 0.1f) continue;
        if (a.domain == 1 && (a.air_ammo <= 0.5f || a.air_mission == static_cast<uint8_t>(AirMission::RTB))) {
            a.target_unit_id = 0;
            continue;
        }

        float eff_range = std::max(5.5f, a.fire_range) * sc;
        float eff_range2 = eff_range * eff_range;
        const bool need_tac_scan = (a.domain == 0 && a.tactical_cooldown == 0 && a.lasso_order_id == 0 && !a.hold_position);
        const float aggro_r = (a.cached_is_artillery || a.cached_is_armor) ? (42.0f * sc) : (36.0f * sc);
        const float aggro_r2 = aggro_r * aggro_r;
        const float art_danger_r2 = (need_tac_scan && a.cached_is_artillery) ? ((eff_range * 0.36f) * (eff_range * 0.36f)) : 0.0f;
        const float fwd_x = need_tac_scan ? std::cos(a.facing_angle) : 1.0f;
        const float fwd_y = need_tac_scan ? std::sin(a.facing_angle) : 0.0f;
        UnitCombatScan &scan = scratch_unit_scan[a_idx];
        uint64_t best_fight_ally_tid = 0;

        // Allow artillery/MLRS, aircraft & ships to periodically re-evaluate targets so they prioritize high-value threats!
        const bool art_reval = (a.cached_is_artillery || a.domain == 1 || a.domain == 2) && (((sim_tick + a.id) & 7ULL) == 0ULL);
        int32_t chosen_tidx = -1;
        if (a.target_unit_id > 0 && !art_reval) {
            int32_t ti = units.find_index(a.target_unit_id);
            if (ti >= 0) {
                const UnitData &tu = uvec[static_cast<size_t>(ti)];
                if (tu.hp > 0.0f && tu.garrison_base_id == 0 && tu.embarked_ship_id == 0 && is_unit_hostile_to_unit(a, tu)) {
                    float dx = wrap_dx(a.x, tu.x);
                    float dy = tu.y - a.y;
                    const bool water_blocked = (a.domain == 0 && !a.cached_is_artillery && tu.domain == 0 &&
                                                has_wide_water_between(a.x, a.y, tu.x, tu.y, 2));
                    if (!water_blocked && dx * dx + dy * dy <= eff_range2 * 1.15f) {
                        chosen_tidx = ti;
                    }
                }
            }
        }

        float best_score = -1e18f;
        float local_friendly_pow = (a.attack + a.defense) * std::max(0.2f, a.hp / std::max(1.0f, a.max_hp));
        float local_enemy_pow = 0.0f;
        const float coop_r2_eff = (36.0f * sc) * (36.0f * sc);

        unit_spatial_grid.query_3x3(a.x, a.y, [&](uint32_t b_idx) {
            if (b_idx == a_idx) return;
            const UnitData &b = uvec[b_idx];
            if (b.hp <= 0.0f || b.garrison_base_id > 0) return;
            float dx = wrap_dx(a.x, b.x);
            float dy = b.y - a.y;
            float d2 = dx * dx + dy * dy;

            const bool units_allied = is_unit_allied_with_unit(a, b);
            if (units_allied) {
                if (b.domain == a.domain && b.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                    if (d2 <= bal_r2) {
                        local_friendly_pow += (b.attack + b.defense) * std::max(0.2f, b.hp / std::max(1.0f, b.max_hp));
                    }
                    if (need_tac_scan) {
                        if (d2 <= ally_near_r2 && scan.ally_near_cnt < 100) scan.ally_near_cnt++;
                        if (d2 <= ally_ahead_r2) {
                            float dot_f = dx * fwd_x + dy * fwd_y;
                            if (dot_f > 0.0f && (dot_f * dot_f) > 0.0625f * d2 && scan.ally_ahead_cnt < 100) {
                                scan.ally_ahead_cnt++;
                            }
                        }
                        if (d2 <= coop_r2_eff && b.target_unit_id > 0 && d2 < scan.nearest_fight_ally_d2) {
                            scan.nearest_fight_ally_d2 = d2;
                            best_fight_ally_tid = b.target_unit_id;
                        }
                    }
                }
                return;
            }
            if (!is_unit_hostile_to_unit(a, b)) return;
            if (d2 <= bal_r2 && b.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                local_enemy_pow += (b.attack + b.defense) * std::max(0.2f, b.hp / std::max(1.0f, b.max_hp));
            }
            // Cooperative aggro awareness (only when tactical scan is due -> 88% less inner-loop work!)
            if (need_tac_scan && b.domain == 0) {
                if (d2 <= aggro_r2 && (a.cached_is_artillery || !has_wide_water_between(a.x, a.y, b.x, b.y, 2))) {
                    float prio_d2 = d2;
                    if ((a.cached_is_artillery || a.cached_is_armor) && b.cached_is_artillery) prio_d2 *= 0.45f;
                    if (prio_d2 < scan.nearest_enemy_d2) {
                        scan.nearest_enemy_d2 = prio_d2;
                        scan.enemy_x = b.x;
                        scan.enemy_y = b.y;
                        scan.flags |= 0x01u;
                    }
                }
                if (art_danger_r2 > 0.0f && d2 <= art_danger_r2 && d2 < scan.close_threat_d2 &&
                    b.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                    scan.close_threat_d2 = d2;
                    scan.threat_x = b.x;
                    scan.threat_y = b.y;
                    scan.flags |= 0x04u;
                }
            }

            if (d2 > eff_range2) return;
            if (a.domain == 0 && b.domain == 2 && !a.cached_is_artillery) return;
            // Direct-fire land units (infantry/IFV/tanks) CANNOT shoot across wide open water/straits!
            if (a.domain == 0 && !a.cached_is_artillery && b.domain == 0 && has_wide_water_between(a.x, a.y, b.x, b.y, 2)) return;
            if (a.domain == 2 && a.type_id == "submarine" && b.domain != 2) return;

            if (chosen_tidx < 0 || art_reval) {
                float hard = b.cached_hardness;
                float match_bonus = (a.hard_attack > a.soft_attack) ? (hard * 18.0f) : ((1.0f - hard) * 14.0f);
                float routing_prio = (b.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) ? -10.0f : 6.0f;
                float score = -std::sqrt(d2) + match_bonus + routing_prio;

                if (a.domain == 1) {
                    const bool is_cas_role = (a.air_mission == static_cast<uint8_t>(AirMission::CAS)) ||
                                             (a.type_id == "bomber" || a.type_id == "attack_heli" || a.type_id == "uav");
                    score = -std::sqrt(d2) * 0.45f + routing_prio;
                    if (!is_cas_role) {
                        if (b.domain == 1) score += (b.type_id == "bomber" || b.type_id == "uav") ? 56.0f : 48.0f;
                        else if (b.cached_is_artillery) score += 26.0f;
                        else score += 16.0f;
                    } else {
                        if (b.cached_is_artillery) score += 42.0f;
                        else if (b.cached_is_armor || b.cached_is_transport) score += 30.0f;
                        else if (b.domain == 0 || b.domain == 2) score += 22.0f;
                        else score += 14.0f;
                    }
                } else if (a.domain == 2) {
                    score = -std::sqrt(d2) * 0.55f + routing_prio;
                    if (b.domain == 2) {
                        if (a.type_id == "submarine" && (b.cached_is_transport || b.cached_is_trade || b.type_id == "carrier")) score += 40.0f;
                        else if (a.type_id == "destroyer" && b.type_id == "submarine") score += 38.0f;
                        else if (b.cached_is_transport || b.cached_is_trade) score += 26.0f;
                        else score += 30.0f;
                    } else if (b.domain == 1 && a.type_id == "destroyer") {
                        score += 24.0f;
                    } else if (b.domain == 0) {
                        score += 14.0f;
                    }
                } else if (a.cached_is_artillery) {
                    score = -std::sqrt(d2) * 0.55f + routing_prio;
                    if (b.cached_is_artillery) score += 32.0f;
                    if (b.cached_is_armor) score += 11.0f;
                    int bx_i = std::clamp(static_cast<int>(b.x), 0, grid_w - 1);
                    int by_i = std::clamp(static_cast<int>(b.y), 0, grid_h - 1);
                    size_t b_cidx = static_cast<size_t>(by_i) * static_cast<size_t>(grid_w) + static_cast<size_t>(bx_i);
                    if (get_cell_bunker(b_cidx) > 0) score += 10.0f;
                    int clump_cnt = 0;
                    unit_spatial_grid.query_3x3_fast(b.x, b.y, [&](const SpatialUnitEntry &nb) {
                        if (nb.country_id == b.country_id && nb.id != b.id && clump_cnt < 6) {
                            float cdx = nb.x - b.x;
                            float cdy = nb.y - b.y;
                            if (cdx * cdx + cdy * cdy <= clump_r2) clump_cnt++;
                        }
                    });
                    score += static_cast<float>(clump_cnt) * 6.5f;
                } else if (a.cached_is_armor && b.cached_is_artillery) {
                    score += 18.0f;
                }

                if (score > best_score) {
                    best_score = score;
                    chosen_tidx = static_cast<int32_t>(b_idx);
                }
            }
        });

        // Resolve single closest fighting ally's target ONCE outside the inner loop (O(1) instead of O(K)!)
        if (best_fight_ally_tid > 0) {
            const UnitData *bt = units.find_ptr(best_fight_ally_tid);
            if (bt && bt->hp > 0.0f && bt->garrison_base_id == 0 && bt->domain == 0 &&
                is_unit_hostile_to_unit(a, *bt)) {
                scan.ally_tgt_x = bt->x;
                scan.ally_tgt_y = bt->y;
                scan.flags |= 0x02u;
            }
        }

        scratch_unit_local_adv[a_idx] = local_friendly_pow / std::max(1.0f, local_enemy_pow);

        if (chosen_tidx < 0) {
            a.target_unit_id = 0;
            continue;
        }
        UnitData &tgt = uvec[static_cast<size_t>(chosen_tidx)];
        if (tgt.hp <= 0.0f) {
            a.target_unit_id = 0;
            continue;
        }
        a.target_unit_id = tgt.id;

        a.in_combat = true;
        tgt.in_combat = true;
        a.out_of_combat_ticks = 0;
        tgt.out_of_combat_ticks = 0;

        if (a.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
            a.combat_state != static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
            a.facing_angle = std::atan2(tgt.y - a.y, wrap_dx(a.x, tgt.x));
        }

        if (a.domain != 1 || tgt.domain != 1) {
            add_war_summary(wrap_lerp_x(a.x, tgt.x, 0.5f), (a.y + tgt.y) * 0.5f, a, tgt);
        }

        if (a.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) continue;
        if (a.fire_cooldown > 0.0f) continue;

        int tx_i = std::clamp(static_cast<int>(tgt.x), 0, grid_w - 1);
        int ty_i = std::clamp(static_cast<int>(tgt.y), 0, grid_h - 1);
        size_t tidx = static_cast<size_t>(ty_i) * static_cast<size_t>(grid_w) + static_cast<size_t>(tx_i);

        float hardness = tgt.cached_hardness;
        float eff_atk = a.soft_attack * (1.0f - hardness) + a.hard_attack * hardness;
        float armor_mult = (a.piercing >= tgt.armor)
            ? 1.0f
            : std::clamp(0.45f + 0.55f * (a.piercing / std::max(1.0f, tgt.armor)), 0.45f, 1.0f);
        float cover_mult = (tgt.domain == 0) ? get_cover_damage_mult(tidx, tx_i, ty_i, a.cached_is_artillery || a.type_id == "bomber") : 1.0f;
        float sup_m = a.encircled ? 0.44f : (0.52f + 0.48f * (a.supply / 100.0f));
        const CountryEcoProfile *a_eco = get_eco_ptr(a.country_id);
        float fuel_atk_m = 1.0f;
        if (a_eco && (a_eco->fuel_deficit_active || a_eco->stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE)) {
            if (a.domain == 2 || a.cached_is_armor || a.cached_is_artillery || a.type_id == "motorized") {
                fuel_atk_m = 0.60f; // -40% combat power without FUEL
            } else if (a.domain == 1) {
                fuel_atk_m = 0.65f;
            }
        }
        float hp_m = 0.45f + 0.55f * (a.hp / std::max(1.0f, a.max_hp));
        float diseng_m = (a.combat_state == static_cast<uint8_t>(UnitCombatState::DISENGAGING)) ? 0.55f : 1.0f;

        // Combat-width & overstacking penalty: prevents a doomstack piled on a tiny island/bottleneck from out-shooting a wider front!
        float stack_atk_m = 1.0f;
        float stack_vul_m = 1.0f;
        const float overstack_r2 = (4.2f * sc) * (4.2f * sc);
        if (a.domain == 0) {
            int32_t my_stack = 1;
            unit_spatial_grid.query_3x3_fast(a.x, a.y, [&](const SpatialUnitEntry &nb) {
                if (nb.id != a.id && nb.country_id == a.country_id && my_stack < 24) {
                    const float sdx = nb.x - a.x;
                    const float sdy = nb.y - a.y;
                    if (sdx * sdx + sdy * sdy <= overstack_r2) my_stack++;
                }
            });
            if (my_stack > 4) {
                stack_atk_m = std::clamp(4.0f / (4.0f + 0.72f * static_cast<float>(my_stack - 4)), 0.18f, 1.0f);
            }
        }
        if (tgt.domain == 0) {
            int32_t tgt_stack = 1;
            unit_spatial_grid.query_3x3_fast(tgt.x, tgt.y, [&](const SpatialUnitEntry &nb) {
                if (nb.id != tgt.id && nb.country_id == tgt.country_id && tgt_stack < 24) {
                    const float sdx = nb.x - tgt.x;
                    const float sdy = nb.y - tgt.y;
                    if (sdx * sdx + sdy * sdy <= overstack_r2) tgt_stack++;
                }
            });
            if (tgt_stack > 4) {
                stack_vul_m = std::min(1.90f, 1.0f + 0.14f * static_cast<float>(tgt_stack - 4));
            }
        }

        float raw_dmg = (eff_atk * armor_mult * cover_mult * sup_m * fuel_atk_m * hp_m * diseng_m * stack_atk_m * stack_vul_m) /
                        (1.0f + tgt.defense * 0.028f) * (0.28f * std::max(1.5f, a.reload_time));
        float min_floor = std::max(0.45f, eff_atk * 0.14f * 0.22f * std::max(1.0f, a.reload_time * 0.5f) * stack_atk_m);
        float hp_dmg = std::max(min_floor, raw_dmg);

        if (a.domain == 1) {
            if (a.type_id == "fighter" && tgt.domain == 1) hp_dmg *= 1.38f;
            else if (a.type_id == "bomber" && tgt.domain == 0) hp_dmg *= 1.25f;
        } else if (a.domain == 2) {
            if (a.type_id == "destroyer" && (tgt.type_id == "submarine" || tgt.domain == 1)) hp_dmg *= 1.35f;
            else if (a.type_id == "submarine" && (tgt.cached_is_transport || tgt.cached_is_trade || tgt.type_id == "carrier" || tgt.type_id == "cruiser")) hp_dmg *= 1.45f;
        }

        if (tgt.domain == 1) {
            hp_dmg *= (1.0f + static_cast<float>(get_cell_aa(tidx)) * 0.22f);
        }
        if (tgt.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING) ||
            tgt.combat_state == static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
            hp_dmg *= 1.38f;
        }

        float actual_hp_lost = std::min(tgt.hp, hp_dmg);
        tgt.hp -= hp_dmg;
        float org_dmg = hp_dmg * 1.95f + 2.4f + tgt.combat_fatigue * 0.065f;
        tgt.org = std::max(0.0f, tgt.org - org_dmg);
        tgt.combat_fatigue = std::min(100.0f, tgt.combat_fatigue + 2.2f);
        a.combat_fatigue = std::min(100.0f, a.combat_fatigue + 1.0f);

        if (a.domain == 1) {
            a.air_ammo = std::max(0.0f, a.air_ammo - ((a.type_id == "bomber") ? 15.0f : 8.0f));
            if (a.type_id == "bomber" && tgt.domain == 0 && (sim_tick % 3 == 0)) {
                uint8_t bl = get_cell_bunker(tidx);
                if (bl > 0) { set_cell_bunker(tidx, bl - 1); mark_cell_dirty(static_cast<uint32_t>(tidx)); }
            }
        }
        if (tgt.hp <= 0.0f && tgt.domain == 2) {
            if (tgt.cached_is_trade) {
                ledger_add_money(a.country_id, 16000LL);
                on_trade_ship_destroyed_cargo_loss(tgt.id, a.country_id);
                if (tgt.trade_route_id > 0) cmd_cancel_trade_route(tgt.country_id, tgt.trade_route_id);
                if (a.country_id == human_country_id || tgt.country_id == human_country_id) {
                    push_event("naval_raid", "Торговый конвой потоплен в море (+160 казны рейдеру)",
                               tgt.x, tgt.y, a.country_id, tgt.country_id);
                }
            } else if (tgt.cached_is_transport) {
                destroy_embarked_cargo_on_ship(tgt.id, a.country_id);
            }
        }

        // Realistic bounded artillery/MLRS/bomber splash damage against tightly clumped ground enemies (up to 2 nearby units)
        if ((a.cached_is_artillery || a.type_id == "bomber") && tgt.domain == 0) {
            int splash_hits = 0;
            const float splash_mult = (a.weapon_type == 4 || a.type_id == "bomber") ? 0.34f : 0.26f;
            unit_spatial_grid.query_3x3_fast(tgt.x, tgt.y, [&](const SpatialUnitEntry &nb) {
                if (splash_hits >= 2 || nb.id == tgt.id || nb.dense_idx >= uvec.size()) return;
                UnitData &su = uvec[nb.dense_idx];
                if (su.hp <= 0.0f || su.garrison_base_id > 0 || su.embarked_ship_id > 0 || su.domain != 0) return;
                if (!is_unit_hostile_to_unit(a, su)) return;
                float sdx = su.x - tgt.x;
                float sdy = su.y - tgt.y;
                if (sdx * sdx + sdy * sdy > splash_r2) return;
                float s_hp = hp_dmg * splash_mult * (1.0f - su.cached_hardness * 0.35f);
                float s_lost = std::min(su.hp, s_hp);
                su.hp -= s_hp;
                su.org = std::max(0.0f, su.org - org_dmg * 0.35f);
                su.in_combat = true;
                su.out_of_combat_ticks = 0;
                int32_t s_eq = (su.cached_type_code != 0 && s_lost > 0.35f) ? std::max(1, static_cast<int>(s_lost * 1.2f)) : 0;
                record_war_casualties(su.country_id, a.country_id, mp_for(su, s_lost), s_eq, su.hp <= 0.0f);
                splash_hits++;
            });
        }

        float moving_reload_pen = (a.combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT)) ? 1.15f : 1.0f;
        a.fire_cooldown = std::max(1.5f, a.reload_time * moving_reload_pen);

        int32_t eq_lost = (tgt.cached_type_code != 0 && actual_hp_lost > 0.35f)
            ? std::max(1, static_cast<int>(actual_hp_lost * 1.5f)) : 0;
        record_war_casualties(tgt.country_id, a.country_id, mp_for(tgt, actual_hp_lost), eq_lost, tgt.hp <= 0.0f);

        CombatFireEvent fev;
        fev.shooter_id = a.id;
        fev.target_id = tgt.id;
        fev.weapon_type = (a.domain == 1) ? ((tgt.domain == 1) ? 5u : 7u) : a.weapon_type;
        fev.sx = a.x;
        fev.sy = a.y;
        fev.hx = tgt.x;
        fev.hy = tgt.y;
        fev.dmg = actual_hp_lost;
        if (pending_fire_events.size() < 240) pending_fire_events.push_back(fev);
        if (net_fire_events.size() < 160) net_fire_events.push_back(fev);
    }

    active_battles.clear();
    for (const auto &cl : scratch_war_clusters) {
        if (cl.count <= 0) continue;
        float bx = cl.sum_x / static_cast<float>(cl.count);
        float by = cl.sum_y / static_cast<float>(cl.count);
        int32_t atk_id = (cl.side_b == human_country_id) ? cl.side_b : cl.side_a;
        int32_t def_id = (atk_id == cl.side_a) ? cl.side_b : cl.side_a;
        float atk_pow = (atk_id == cl.side_a) ? cl.power_a : cl.power_b;
        float def_pow = (atk_id == cl.side_a) ? cl.power_b : cl.power_a;
        float atk_org = (atk_id == cl.side_a) ? (cl.org_a / std::max(1, cl.units_a)) : (cl.org_b / std::max(1, cl.units_b));
        float def_org = (atk_id == cl.side_a) ? (cl.org_b / std::max(1, cl.units_b)) : (cl.org_a / std::max(1, cl.units_a));
        float target_prog = std::clamp(
            (atk_pow / std::max(1.0f, atk_pow + def_pow)) * 55.0f +
            (atk_org / std::max(1.0f, atk_org + def_org)) * 45.0f, 5.0f, 95.0f);

        BattleData bd;
        bd.id = next_battle_id++;
        bd.x = bx; bd.y = by;
        bd.attacker_id = atk_id; bd.defender_id = def_id;
        bd.attacker_power = atk_pow; bd.defender_power = def_pow;
        bd.progress = target_prog;
        bd.active_ticks = 1;
        active_battles[bd.id] = bd;
    }
    auto t_p3 = perf_profiling_enabled ? Clk::now() : Clk::time_point{};
    if (perf_profiling_enabled) {
        double ms = std::chrono::duration<double, std::milli>(t_p3 - t_p2).count();
        PerfAccum::add(perf_acc.sum_combat_fire, perf_acc.max_combat_fire, ms);
    }

    auto find_retreat_point = [&](const UnitData &u) -> Vector2 {
        float best_rx = -1.0f, best_ry = -1.0f;
        float best_d2 = 1e18f;
        for (const BaseObstacle &mb : active_base_obstacles) {
            if (mb.owner_id != u.country_id) continue;
            float d2 = (mb.x - u.x) * (mb.x - u.x) + (mb.y - u.y) * (mb.y - u.y);
            if (d2 > (10.0f * sc) * (10.0f * sc) && d2 < best_d2) {
                best_d2 = d2; best_rx = mb.x; best_ry = mb.y;
            }
        }
        if (best_rx < 0.0f) {
            const CountryData *cp = get_country_ptr(u.country_id);
            if (cp) {
                best_rx = cp->cap_x;
                best_ry = cp->cap_y;
            } else {
                best_rx = grid_w * 0.5f;
                best_ry = grid_h * 0.5f;
            }
        }
        float rdx = best_rx - u.x;
        float rdy = best_ry - u.y;
        float rlen = std::hypot(rdx, rdy);
        if (rlen < 1.0f) {
            const UnitData *tu = units.find_ptr(u.target_unit_id);
            if (tu) {
                rdx = u.x - tu->x;
                rdy = u.y - tu->y;
                rlen = std::max(1.0f, std::hypot(rdx, rdy));
            } else {
                rdx = 1.0f; rdy = 0.0f; rlen = 1.0f;
            }
        }
        float retreat_dist = std::min(rlen, 24.0f * sc);
        float tx = std::clamp(u.x + (rdx / rlen) * retreat_dist, 1.0f, static_cast<float>(grid_w - 2));
        float ty = std::clamp(u.y + (rdy / rlen) * retreat_dist, 1.0f, static_cast<float>(grid_h - 2));
        if (u.domain == 0 && !is_land_cell_steppable(u.country_id, static_cast<int>(tx), static_cast<int>(ty))) {
            Vector2 safe = find_nearest_allowed_land_cell(u.country_id, tx, ty, 20.0f * sc);
            if (safe.x >= 0.0f) return safe;
        }
        return Vector2(tx, ty);
    };

    // ==================== STAGE 4b: PERMANENT DEATHS, SMOOTH ROUTING & RECOVERY ====================
    scratch_destroyed_ids.clear();
    for (size_t i = 0; i < uvec.size();) {
        UnitData &u = uvec[i];

        if (u.garrison_base_id == 0 && u.embarked_ship_id == 0 && u.domain != 1) {
            int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
            size_t uidx = static_cast<size_t>(uy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ux);
            if (has_cell_fallout(uidx)) {
                float fi = (uidx < cell_fallout_lvl.size() && cell_fallout_lvl[uidx] > 0)
                    ? (static_cast<float>(cell_fallout_lvl[uidx]) / 15.0f) : 0.65f;
                float mit = 1.0f;
                if (u.domain == 2) mit *= 0.22f;
                else {
                    if (u.cached_is_armor) mit *= 0.65f;
                    if (get_cell_bunker(uidx) > 0) mit *= 0.55f;
                }
                u.hp -= (0.22f + 0.62f * fi) * mit;
                u.org = std::max(0.0f, u.org - (0.55f + 1.20f * fi) * mit);
            }
        }

        if (u.hp <= 0.0f) {
            if (u.domain == 2 && u.cached_is_trade && u.trade_route_id > 0) {
                cmd_cancel_trade_route(u.country_id, u.trade_route_id);
            }
            if (u.domain == 2 && u.cached_is_transport) {
                destroy_embarked_cargo_on_ship(u.id, 0);
            }
            CombatDestroyEvent dev;
            dev.unit_id = u.id; dev.country_id = u.country_id;
            dev.type_id = u.type_id; dev.x = u.x; dev.y = u.y;
            if (pending_destroy_events.size() < 120) pending_destroy_events.push_back(dev);
            if (net_destroy_events.size() < 120) net_destroy_events.push_back(dev);
            scratch_destroyed_ids.push_back(u.id);
            if (i + 1 < scratch_unit_local_adv.size()) scratch_unit_local_adv[i] = scratch_unit_local_adv.back();
            if (!scratch_unit_local_adv.empty()) scratch_unit_local_adv.pop_back();
            if (i + 1 < scratch_unit_scan.size()) scratch_unit_scan[i] = scratch_unit_scan.back();
            if (!scratch_unit_scan.empty()) scratch_unit_scan.pop_back();
            units.erase_at(i);
            continue;
        }

        if (u.embarked_ship_id > 0) {
            ++i;
            continue;
        }

        if (u.garrison_base_id > 0) {
            auto bit = military_bases.find(u.garrison_base_id);
            if (bit == military_bases.end()) {
                u.garrison_base_id = 0;
            } else {
                u.x = bit->second.x; u.y = bit->second.y;
                u.target_x = u.x; u.target_y = u.y;
                u.encircled = false; u.supply = 100.0f;
                u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                if (u.out_of_combat_ticks >= 12) {
                    u.hp = std::min(u.max_hp, u.hp + 0.55f);
                    u.org = std::min(u.max_org, u.org + 4.0f);
                    u.combat_fatigue = std::max(0.0f, u.combat_fatigue - 4.0f);
                }
                ++i;
                continue;
            }
        }

        if (u.org <= 0.0f && u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
            u.combat_state = static_cast<uint8_t>(UnitCombatState::ROUTING);
            u.lasso_order_id = 0;
            u.heading_to_base_id = 0;
            Vector2 rpt = find_retreat_point(u);
            if (u.domain == 0) {
                LandPathResult lpr = compute_land_path_ex(u.country_id, u.cached_nav_class, u.x, u.y, rpt.x, rpt.y, 6000, 0);
                assign_unit_nav_path(u, lpr.waypoints, lpr.resolved_goal.x, lpr.resolved_goal.y, rpt.x, rpt.y);
            } else {
                assign_unit_nav_path(u, {}, rpt.x, rpt.y, rpt.x, rpt.y);
            }
        }

        if (u.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) {
            float d_ret = std::hypot(u.target_x - u.x, u.target_y - u.y);
            if (d_ret <= 3.0f * sc && u.out_of_combat_ticks >= 24) {
                u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                u.org = std::max(u.org, 24.0f);
                u.combat_fatigue = std::max(0.0f, u.combat_fatigue - 25.0f);
            }
        }

        int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
        int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
        size_t uidx = static_cast<size_t>(uy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ux);
        float max_sup = (u.country_id > 0 && static_cast<size_t>(u.country_id) < csz)
            ? scratch_sup_cap_by_cid[static_cast<size_t>(u.country_id)] : 100.0f;

        if (u.domain == 0) {
            bool on_unsupplied = (cell_owner[uidx] == static_cast<uint16_t>(u.country_id) && !is_cell_supplied(uidx));
            // Small-island overstacking & blockade attrition: an island cannot supply an oversized army!
            bool island_overcrowded = false;
            float island_drain = 0.0f;
            if (!on_unsupplied) {
                int32_t local_stack = 1;
                const float istack_r2 = (4.8f * sc) * (4.8f * sc);
                unit_spatial_grid.query_3x3_fast(u.x, u.y, [&](const SpatialUnitEntry &nb) {
                    if (nb.id != u.id && nb.country_id == u.country_id && local_stack < 24) {
                        const float sdx = nb.x - u.x;
                        const float sdy = nb.y - u.y;
                        if (sdx * sdx + sdy * sdy <= istack_r2) local_stack++;
                    }
                });
                if (local_stack > 3) {
                    const int32_t island_px = count_local_land_cells(ux, uy, 10);
                    if (island_px > 0 && island_px < 95) {
                        int32_t island_cap = std::max(2, island_px / 20);
                        const RegionData *irp = get_region_ptr(cell_region[uidx]);
                        if (irp && irp->owner_id == u.country_id) island_cap += std::min(4, irp->dockyards * 2);
                        if (local_stack > island_cap) {
                            island_overcrowded = true;
                            float excess = static_cast<float>(local_stack - island_cap);
                            bool blockaded = false;
                            const CountryData *ucp = get_country_ptr(u.country_id);
                            if (ucp && !ucp->wars_with.empty()) {
                                const float blk_r2 = (28.0f * sc) * (28.0f * sc);
                                unit_spatial_grid.query_3x3(u.x, u.y, [&](uint32_t bi) {
                                    if (blockaded || bi >= uvec.size()) return;
                                    const UnitData &eu = uvec[bi];
                                    if (eu.hp > 0.0f && eu.domain == 2 && !eu.cached_is_trade && are_at_war(u.country_id, eu.country_id)) {
                                        float bdx = eu.x - u.x, bdy = eu.y - u.y;
                                        if (bdx * bdx + bdy * bdy <= blk_r2) blockaded = true;
                                    }
                                });
                            }
                            island_drain = (0.55f + excess * 0.24f) * (blockaded ? 2.0f : 1.0f);
                            max_sup = std::min(max_sup, blockaded ? 15.0f : 42.0f);
                        }
                    }
                }
            }
            u.encircled = on_unsupplied;
            if (u.encircled) {
                u.supply = std::max(0.0f, u.supply - 1.2f);
                if (u.supply < 10.0f) u.hp -= 0.45f;
            } else if (island_overcrowded) {
                u.supply = std::max(0.0f, u.supply - island_drain);
                if (u.supply < 15.0f) u.hp -= 0.22f;
            } else {
                if (u.supply > max_sup) u.supply = std::max(max_sup, u.supply - 0.8f);
                else u.supply = std::min(max_sup, u.supply + 1.2f);
                if (u.out_of_combat_ticks >= 36 && u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                    if (u.hp < u.max_hp) u.hp = std::min(u.max_hp, u.hp + 0.16f);
                    if (u.org < u.max_org) u.org = std::min(u.max_org, u.org + 1.45f);
                    u.combat_fatigue = std::max(0.0f, u.combat_fatigue - 1.8f);
                }
            }
        } else {
            if (u.supply > max_sup) u.supply = std::max(max_sup, u.supply - 0.8f);
            else u.supply = std::min(max_sup, u.supply + 1.2f);
            if (u.out_of_combat_ticks >= 36 && u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                if (u.hp < u.max_hp) u.hp = std::min(u.max_hp, u.hp + 0.18f);
                if (u.org < u.max_org) u.org = std::min(u.max_org, u.org + 1.6f);
                u.combat_fatigue = std::max(0.0f, u.combat_fatigue - 2.0f);
            }
        }

        if (u.hp <= 0.0f) {
            CombatDestroyEvent dev;
            dev.unit_id = u.id; dev.country_id = u.country_id;
            dev.type_id = u.type_id; dev.x = u.x; dev.y = u.y;
            if (pending_destroy_events.size() < 120) pending_destroy_events.push_back(dev);
            if (net_destroy_events.size() < 120) net_destroy_events.push_back(dev);
            scratch_destroyed_ids.push_back(u.id);
            if (i + 1 < scratch_unit_local_adv.size()) scratch_unit_local_adv[i] = scratch_unit_local_adv.back();
            if (!scratch_unit_local_adv.empty()) scratch_unit_local_adv.pop_back();
            if (i + 1 < scratch_unit_scan.size()) scratch_unit_scan[i] = scratch_unit_scan.back();
            if (!scratch_unit_scan.empty()) scratch_unit_scan.pop_back();
            units.erase_at(i);
            continue;
        }
        ++i;
    }

    if (!scratch_destroyed_ids.empty()) {
        for (UnitData &u : uvec) {
            if (u.target_unit_id > 0 && !units.contains(u.target_unit_id)) {
                u.target_unit_id = 0;
            }
        }
        if (sim_tick % 6 == 0) {
            unit_spatial_grid.reset(grid_w, grid_h, spatial_cell);
            for (size_t i = 0; i < uvec.size(); ++i) {
                if (uvec[i].garrison_base_id == 0 && uvec[i].embarked_ship_id == 0 && uvec[i].hp > 0.0f) {
                    unit_spatial_grid.insert(static_cast<uint32_t>(i), uvec[i].x, uvec[i].y);
                }
            }
        }
    }
    auto t_p4 = perf_profiling_enabled ? Clk::now() : Clk::time_point{};
    if (perf_profiling_enabled) {
        double ms = std::chrono::duration<double, std::milli>(t_p4 - t_p3).count();
        PerfAccum::add(perf_acc.sum_deaths_recovery, perf_acc.max_deaths_recovery, ms);
    }

    // ==================== STAGE 4c: TIME-SLICED REPLANNING WITH STRICT NODE BUDGET (ZERO A* SPAM!) ====================
    {
        for (size_t i = 0; i < uvec.size(); ++i) {
            UnitData &u = uvec[i];
            if ((u.domain != 0 && u.domain != 2) || u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) continue;
            if (u.reroute_cooldown > 0) continue;
            if (u.needs_repath) {
                scratch_repath_dense.push_back(static_cast<uint32_t>(i));
            } else if (u.domain == 0 && u.path_nav_ver != nav_version &&
                       u.combat_state != static_cast<uint8_t>(UnitCombatState::IDLE) &&
                       ((sim_tick + u.id) % 12 == 0)) {
                const float nwx = (u.path_wp_idx < u.path_waypoints.size()) ? u.path_waypoints[u.path_wp_idx].x : u.target_x;
                const float nwy = (u.path_wp_idx < u.path_waypoints.size()) ? u.path_waypoints[u.path_wp_idx].y : u.target_y;
                if (std::hypot(nwx - u.x, nwy - u.y) <= 180.0f &&
                    has_clear_land_los(u.country_id, u.cached_nav_class, u.x, u.y, nwx, nwy, false, u.heading_to_base_id)) {
                    u.path_nav_ver = nav_version;
                } else {
                    scratch_repath_dense.push_back(static_cast<uint32_t>(i));
                }
            }
        }
        if (!scratch_repath_dense.empty()) {
            std::stable_partition(scratch_repath_dense.begin(), scratch_repath_dense.end(), [&](uint32_t uidx) {
                return is_human_controlled(uvec[uidx].country_id);
            });
            constexpr size_t kMaxRepathsPerTick = 12;
            constexpr int32_t kMaxHumanNodesPerTick = 6500;
            constexpr int32_t kMaxAiNodesPerTick = 2000;
            const size_t total_q = scratch_repath_dense.size();
            size_t processed = 0;
            int32_t nodes_spent = 0;

            size_t human_end = 0;
            while (human_end < total_q && is_human_controlled(uvec[scratch_repath_dense[human_end]].country_id)) {
                human_end++;
            }
            auto run_repath_one = [&](uint32_t uidx, bool is_human) {
                UnitData &u = uvec[uidx];
                if (u.hp <= 0.0f || u.garrison_base_id > 0 || u.embarked_ship_id > 0) return;
                const int32_t unit_cap = is_human
                    ? std::min(8000, std::max(2500, kMaxHumanNodesPerTick - nodes_spent))
                    : std::min(1800, std::max(600, kMaxAiNodesPerTick - nodes_spent));
                LandPathResult lpr = (u.domain == 2)
                    ? compute_naval_path_ex(u.x, u.y, u.target_x, u.target_y, unit_cap)
                    : compute_land_path_ex(u.country_id, u.cached_nav_class, u.x, u.y, u.target_x, u.target_y,
                                           unit_cap, u.heading_to_base_id);
                nodes_spent += lpr.nodes_expanded;
                u.path_waypoints = std::move(lpr.waypoints);
                u.path_wp_idx = 0;
                u.path_nav_ver = nav_version;
                u.needs_repath = false;
                u.reroute_cooldown = is_human ? 14 : ((lpr.unreachable_clamped || !lpr.reached_goal) ? 48 : 28);
                u.slide_dir = 0;
                u.stuck_ticks = 0;
                u.no_progress_ticks = 0;

                if (lpr.unreachable_clamped) {
                    const int32_t ggx = std::clamp(static_cast<int32_t>(std::round(u.group_goal_x)), 0, grid_w - 1);
                    const int32_t ggy = std::clamp(static_cast<int32_t>(std::round(u.group_goal_y)), 0, grid_h - 1);
                    const uint16_t gg_own = cell_owner[static_cast<size_t>(ggy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ggx)];
                    const bool pushing_enemy_land = (u.lasso_order_id > 0) ||
                        (gg_own > 0 && gg_own != static_cast<uint16_t>(u.country_id) && are_at_war(u.country_id, static_cast<int32_t>(gg_own)));
                    u.target_x = lpr.resolved_goal.x;
                    u.target_y = lpr.resolved_goal.y;
                    if (!pushing_enemy_land && std::hypot(u.target_x - u.x, u.target_y - u.y) <= 2.2f * sc) {
                        u.target_x = u.x;
                        u.target_y = u.y;
                        u.path_waypoints.clear();
                        u.path_wp_idx = 0;
                        if (!u.in_combat) u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                    }
                }
                const float wx = (!u.path_waypoints.empty()) ? u.path_waypoints[0].x : u.target_x;
                const float wy = (!u.path_waypoints.empty()) ? u.path_waypoints[0].y : u.target_y;
                u.last_wp_dist = std::hypot(wx - u.x, wy - u.y);
            };

            if (human_end > 0) {
                size_t start_h = human_repath_rr_cursor % human_end;
                size_t h_done = 0;
                for (size_t k = 0; k < human_end && processed < kMaxRepathsPerTick && nodes_spent < kMaxHumanNodesPerTick; ++k) {
                    size_t idx = (start_h + k) % human_end;
                    run_repath_one(scratch_repath_dense[idx], true);
                    processed++;
                    h_done++;
                }
                human_repath_rr_cursor = static_cast<uint32_t>((start_h + h_done) % human_end);
            }
            const size_t ai_cnt = total_q - human_end;
            if (ai_cnt > 0 && processed < kMaxRepathsPerTick && nodes_spent < kMaxAiNodesPerTick) {
                size_t start_ai = repath_rr_cursor % ai_cnt;
                size_t ai_done = 0;
                for (size_t k = 0; k < ai_cnt && processed < kMaxRepathsPerTick && nodes_spent < kMaxAiNodesPerTick; ++k) {
                    size_t idx = human_end + ((start_ai + k) % ai_cnt);
                    run_repath_one(scratch_repath_dense[idx], false);
                    processed++;
                    ai_done++;
                }
                repath_rr_cursor = static_cast<uint32_t>((start_ai + ai_done) % ai_cnt);
            }
        }
    }
    auto t_p5 = perf_profiling_enabled ? Clk::now() : Clk::time_point{};
    if (perf_profiling_enabled) {
        double ms = std::chrono::duration<double, std::milli>(t_p5 - t_p4).count();
        PerfAccum::add(perf_acc.sum_repath, perf_acc.max_repath, ms);
    }

    // ==================== STAGE 5: NON-BLOCKING GOAL-DOMINANT MOVEMENT & OBSTACLE AVOIDANCE ====================
    const float arrive_stop_r = 0.75f * sc;
    const float arrive_slow_r = 2.80f * sc;
    const float hold_wake_r = 2.40f * sc;
    const float steer_sep_rad = 1.55f * sc;
    const float steer_sep_rad2 = steer_sep_rad * steer_sep_rad;

    // Rebuild fast_buckets only if deaths shifted dense indices during Stage 4b (zero redundant build!)
    if (!scratch_destroyed_ids.empty()) {
        unit_spatial_grid.reset_fast(grid_w, grid_h, sep_cell_sz);
        for (size_t i = 0; i < uvec.size(); ++i) {
            const UnitData &lu = uvec[i];
            if (lu.garrison_base_id == 0 && lu.hp > 0.0f && lu.domain == 0) {
                unit_spatial_grid.insert_fast({static_cast<uint32_t>(i), lu.id, lu.x, lu.y, lu.country_id, lu.facing_angle,
                                               static_cast<uint8_t>(lu.domain), lu.combat_state});
            }
        }
    }

    for (size_t ui = 0; ui < uvec.size(); ++ui) {
        UnitData &u = uvec[ui];
        if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) continue;

        if (u.heading_to_base_id > 0) {
            auto bit = military_bases.find(u.heading_to_base_id);
            if (bit == military_bases.end() || bit->second.build_days_left > 0 ||
                (bit->second.owner_id != u.country_id && !are_allies(u.country_id, bit->second.owner_id))) {
                u.heading_to_base_id = 0;
            } else {
                float bdist = std::hypot(bit->second.x - u.x, bit->second.y - u.y);
                if (bdist <= 7.5f * sc) {
                    if (count_base_garrison(bit->first) < bit->second.max_capacity()) {
                        u.garrison_base_id = bit->first;
                        u.heading_to_base_id = 0;
                        u.target_unit_id = 0;
                        u.in_combat = false;
                        u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                        u.x = bit->second.x; u.y = bit->second.y;
                        u.target_x = u.x; u.target_y = u.y;
                        u.lasso_order_id = 0;
                        u.path_waypoints.clear();
                        u.path_wp_idx = 0;
                        refresh_country_daily_income_preview(u.country_id);
                        continue;
                    } else {
                        u.heading_to_base_id = 0;
                    }
                }
            }
        }

        const NavClass u_ncls = (u.domain == 0) ? u.cached_nav_class : NavClass::INFANTRY;
        float steer_tx = u.target_x;
        float steer_ty = u.target_y;
        while (u.path_wp_idx < u.path_waypoints.size()) {
            const Vector2 &wp = u.path_waypoints[u.path_wp_idx];
            const float wdx = wrap_dx(u.x, wp.x);
            const float wdy = wp.y - u.y;
            const float wd2 = wdx * wdx + wdy * wdy;
            bool advance_wp = (wd2 <= (1.75f * sc) * (1.75f * sc));
            if (!advance_wp && u.domain == 0 && (u.path_wp_idx + 1u) < u.path_waypoints.size() &&
                wd2 <= (3.4f * sc) * (3.4f * sc)) {
                const Vector2 &nwp = u.path_waypoints[u.path_wp_idx + 1u];
                if (has_clear_land_los(u.country_id, u_ncls, u.x, u.y, nwp.x, nwp.y, false, u.heading_to_base_id)) {
                    advance_wp = true;
                }
            }
            if (advance_wp) {
                u.path_wp_idx++;
                u.slide_dir = 0;
                u.no_progress_ticks = 0;
                const float ntx = (u.path_wp_idx < u.path_waypoints.size()) ? u.path_waypoints[u.path_wp_idx].x : u.target_x;
                const float nty = (u.path_wp_idx < u.path_waypoints.size()) ? u.path_waypoints[u.path_wp_idx].y : u.target_y;
                u.last_wp_dist = wrap_dist(u.x, u.y, ntx, nty);
            } else {
                steer_tx = wp.x;
                steer_ty = wp.y;
                break;
            }
        }
        bool on_final_leg = (u.path_wp_idx >= u.path_waypoints.size());

        float dx = wrap_dx(u.x, steer_tx);
        float dy = steer_ty - u.y;
        float dist = std::hypot(dx, dy);

        // ==================== SMART TACTICAL MICRO-AI: 2ND-ECHELON FLANKING, CLASS ROLES & ANTI-IDLE ====================
        // Strictly excludes active lasso units (u.lasso_order_id == 0) so lasso units NEVER deviate backward!
        const UnitCombatScan &u_scan = (ui < scratch_unit_scan.size()) ? scratch_unit_scan[ui] : UnitCombatScan{};
        const bool has_near_enemy = (u_scan.flags & 0x01u) != 0u;
        const bool has_coop_ally = (u_scan.flags & 0x02u) != 0u;
        const bool has_close_threat = (u_scan.flags & 0x04u) != 0u;

        if (u.domain == 0 && u.lasso_order_id == 0 && u.heading_to_base_id == 0 && !u.hold_position &&
            u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
            u.tactical_cooldown == 0 && u.ai_role != 4) {
            bool did_tac_action = false;
            // 1) Artillery / MLRS Close-Threat Standoff Retreat (pull back behind friendly screen if rushed!)
            if (u.cached_is_artillery && has_close_threat) {
                Vector2 ret_pt;
                if (find_artillery_retreat_spot(u, u_scan.threat_x, u_scan.threat_y, ret_pt)) {
                    const bool direct_ok = has_clear_land_los(u.country_id, u_ncls, u.x, u.y, ret_pt.x, ret_pt.y, false, 0);
                    assign_unit_nav_path(u, direct_ok ? std::vector<Vector2>{ret_pt} : std::vector<Vector2>{},
                                         ret_pt.x, ret_pt.y, ret_pt.x, ret_pt.y);
                    if (!direct_ok) u.needs_repath = true;
                    u.disengage_ticks = 14;
                    u.tactical_cooldown = 10;
                    steer_tx = ret_pt.x; steer_ty = ret_pt.y;
                    dx = steer_tx - u.x; dy = steer_ty - u.y;
                    dist = std::hypot(dx, dy);
                    on_final_leg = (u.path_wp_idx >= u.path_waypoints.size());
                    if (dist > arrive_stop_r) u.combat_state = static_cast<uint8_t>(UnitCombatState::DISENGAGING);
                    did_tac_action = true;
                }
            }
            // 2) Cooperative 2nd-Echelon Pull-Up & Flanking (eliminates 60% idle back-row soldiers/tanks!)
            else if (u.disengage_ticks == 0 && u.org > 18.0f && (has_near_enemy || has_coop_ally)) {
                const float ex = has_near_enemy ? u_scan.enemy_x : u_scan.ally_tgt_x;
                const float ey = has_near_enemy ? u_scan.enemy_y : u_scan.ally_tgt_y;
                const bool near_arrival = on_final_leg && (dist <= 6.0f * sc);
                const bool stalled_behind_front = !u.in_combat && (
                    (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE)) ||
                    near_arrival ||
                    (u.no_progress_ticks >= 6) ||
                    (!u.cached_is_artillery && (u_scan.ally_ahead_cnt >= 2 || u_scan.ally_near_cnt >= 3) &&
                     std::hypot(ex - u.x, ey - u.y) <= 32.0f * sc)
                );

                if (stalled_behind_front) {
                    if (u.flank_side == 0) u.flank_side = ((u.id & 1ULL) != 0ULL) ? 1 : -1;
                    if (u.no_progress_ticks >= 12) u.flank_side = static_cast<int8_t>(-u.flank_side);

                    const float eff_r = std::max(5.5f, u.fire_range) * sc;
                    const float ideal_r = u.cached_is_artillery
                        ? (eff_r * 0.80f)
                        : (u.cached_is_armor ? (eff_r * 0.60f) : (eff_r * 0.50f));
                    Vector2 spot;
                    if (find_tactical_engage_spot(u, ex, ey, ideal_r, u.flank_side, spot)) {
                        const float move_delta = std::hypot(spot.x - u.x, spot.y - u.y);
                        if (move_delta > 0.85f * sc) {
                            const bool direct_ok = (move_delta <= 40.0f * sc) &&
                                has_clear_land_los(u.country_id, u_ncls, u.x, u.y, spot.x, spot.y, false, 0);
                            assign_unit_nav_path(u, direct_ok ? std::vector<Vector2>{spot} : std::vector<Vector2>{},
                                                 spot.x, spot.y, ex, ey);
                            if (!direct_ok) u.needs_repath = true;
                            steer_tx = spot.x; steer_ty = spot.y;
                            dx = steer_tx - u.x; dy = steer_ty - u.y;
                            dist = std::hypot(dx, dy);
                            on_final_leg = (u.path_wp_idx >= u.path_waypoints.size());
                            if (dist > arrive_stop_r) u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                        }
                    }
                    u.tactical_cooldown = static_cast<uint8_t>(6 + (u.id % 5));
                    did_tac_action = true;
                }
                // 3) Infantry holding line in open ground -> step into adjacent friendly bunker if in range!
                else if (u.in_combat && !u.cached_is_artillery && !u.cached_is_armor &&
                         u.lasso_order_id == 0 && on_final_leg && dist <= 1.5f * sc && u.target_unit_id > 0) {
                    const int ux_i = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
                    const int uy_i = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
                    const size_t ucidx = static_cast<size_t>(uy_i) * static_cast<size_t>(grid_w) + static_cast<size_t>(ux_i);
                    if (get_cell_bunker(ucidx) == 0) {
                        const UnitData *t_now = units.find_ptr(u.target_unit_id);
                        if (t_now) {
                            const float eff_r2 = (std::max(5.5f, u.fire_range) * sc * 0.94f) * (std::max(5.5f, u.fire_range) * sc * 0.94f);
                            const int step_b = std::max(2, static_cast<int>(std::round(2.5f * sc)));
                            float best_bx = -1.0f, best_by = -1.0f;
                            uint8_t best_blvl = 0;
                            for (int bdy = -2; bdy <= 2; ++bdy) {
                                for (int bdx = -2; bdx <= 2; ++bdx) {
                                    if (bdx == 0 && bdy == 0) continue;
                                    int bx = std::clamp(ux_i + bdx * step_b, 1, grid_w - 2);
                                    int by = std::clamp(uy_i + bdy * step_b, 1, grid_h - 2);
                                    size_t bi = static_cast<size_t>(by) * static_cast<size_t>(grid_w) + static_cast<size_t>(bx);
                                    uint8_t bl = get_cell_bunker(bi);
                                    if (bl <= best_blvl) continue;
                                    if (!is_land_cell_steppable_ex(u.country_id, u_ncls, bx, by, 0)) continue;
                                    float tdx = static_cast<float>(bx) - t_now->x;
                                    float tdy = static_cast<float>(by) - t_now->y;
                                    if (tdx * tdx + tdy * tdy > eff_r2) continue;
                                    best_blvl = bl;
                                    best_bx = static_cast<float>(bx);
                                    best_by = static_cast<float>(by);
                                }
                            }
                            if (best_bx >= 0.0f && has_clear_land_los(u.country_id, u_ncls, u.x, u.y, best_bx, best_by, false, 0)) {
                                assign_unit_nav_path(u, {Vector2(best_bx, best_by)}, best_bx, best_by, best_bx, best_by);
                                steer_tx = best_bx; steer_ty = best_by;
                                dx = steer_tx - u.x; dy = steer_ty - u.y;
                                dist = std::hypot(dx, dy);
                                on_final_leg = (u.path_wp_idx >= u.path_waypoints.size());
                                if (dist > arrive_stop_r) u.combat_state = static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT);
                            }
                        }
                    }
                    u.tactical_cooldown = 24;
                    did_tac_action = true;
                }
            }
            if (!did_tac_action) {
                // Stagger next scan so quiet units don't re-scan every single tick (saves ~90% Stage 4 scan CPU!)
                u.tactical_cooldown = static_cast<uint8_t>(7 + (u.id % 5));
            }
        }

        float combat_speed_mult = 1.0f;
        bool wants_move = false;
        if (!on_final_leg) {
            wants_move = (dist > 0.25f);
        } else if (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE)) {
            wants_move = (dist > hold_wake_r);
        } else {
            wants_move = (dist > arrive_stop_r);
        }

        if (u.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) {
            combat_speed_mult = 1.12f;
        } else if (u.disengage_ticks > 0) {
            u.combat_state = wants_move ? static_cast<uint8_t>(UnitCombatState::DISENGAGING)
                                        : static_cast<uint8_t>(UnitCombatState::IDLE);
            combat_speed_mult = 0.85f;
        } else if (u.in_combat && u.domain == 0) {
            const UnitData *tgt_ptr = (u.target_unit_id > 0) ? units.find_ptr(u.target_unit_id) : nullptr;
            if (u.cached_is_artillery && tgt_ptr) {
                float d_tgt = std::hypot(tgt_ptr->x - u.x, tgt_ptr->y - u.y);
                if (d_tgt <= u.fire_range * sc * 0.82f) {
                    u.combat_state = static_cast<uint8_t>(UnitCombatState::HOLDING_COMBAT);
                    wants_move = false;
                }
            }
            if (wants_move) {
                u.combat_state = static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT);
                float adv_ratio = (ui < scratch_unit_local_adv.size()) ? scratch_unit_local_adv[ui] : 1.0f;
                float tgt_org_r = tgt_ptr ? (tgt_ptr->org / std::max(1.0f, tgt_ptr->max_org)) : 1.0f;
                float bth_bonus = std::clamp(u.breakthrough * 0.0035f, 0.0f, 0.18f);
                if (adv_ratio > 1.25f || tgt_org_r < 0.40f) {
                    float push = 0.35f + std::min(0.28f, (adv_ratio - 1.0f) * 0.22f) +
                                 std::max(0.0f, 0.45f - tgt_org_r) * 0.38f + bth_bonus;
                    combat_speed_mult = std::clamp(push, 0.35f, 0.72f);
                } else {
                    combat_speed_mult = std::clamp(0.14f + bth_bonus * 0.5f, 0.12f, 0.24f);
                }
            } else {
                u.combat_state = static_cast<uint8_t>(UnitCombatState::HOLDING_COMBAT);
            }
        } else {
            u.combat_state = wants_move ? static_cast<uint8_t>(UnitCombatState::MOVING)
                                        : static_cast<uint8_t>(UnitCombatState::IDLE);
            combat_speed_mult = 1.0f;
            if (!wants_move) {
                u.path_waypoints.clear();
                u.path_wp_idx = 0;
                u.stuck_ticks = 0;
                u.no_progress_ticks = 0;
                u.slide_dir = 0;
            }
        }

        if (wants_move && dist > 1e-4f) {
            int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
            size_t uidx = static_cast<size_t>(uy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ux);
            float ter_mult = 1.0f;
            if (u.domain == 0) {
                uint8_t t = cell_terrain[uidx];
                if (t == 3) ter_mult = (u_ncls == NavClass::ARMOR) ? 0.44f : 0.58f;
                else if (t == 2 || t == 6) ter_mult = (u_ncls == NavClass::ARMOR) ? 0.72f : 0.82f;
                if (has_cell_fallout(uidx)) {
                    float fi = (uidx < cell_fallout_lvl.size() && cell_fallout_lvl[uidx] > 0)
                        ? (static_cast<float>(cell_fallout_lvl[uidx]) / 15.0f) : 0.65f;
                    ter_mult *= (1.0f - 0.36f * fi);
                }
            }
            // Smooth arrival deceleration inside arrive_slow_r on final leg (zero overshoot / orbiting!)
            float arrive_mult = 1.0f;
            if (on_final_leg && dist < arrive_slow_r &&
                u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                arrive_mult = std::clamp(dist / arrive_slow_r, 0.32f, 1.0f);
            }

            const CountryEcoProfile *u_eco = get_eco_ptr(u.country_id);
            float fuel_spd_m = 1.0f;
            if (u_eco && (u_eco->fuel_deficit_active || u_eco->stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE)) {
                if (u.domain == 2 || u.cached_is_armor || u.cached_is_artillery || u.type_id == "motorized") {
                    fuel_spd_m = 0.45f; // -55% movement speed when out of FUEL!
                } else if (u.domain == 1) {
                    fuel_spd_m = 0.70f;
                }
            }
            float step = u.speed * 0.27f * move_scale * ter_mult * combat_speed_mult * arrive_mult * fuel_spd_m *
                         (0.45f + 0.55f * (u.supply / 100.0f));
            float step_d = std::min(step, dist);

            const float goal_dx = dx / dist;
            const float goal_dy = dy / dist;
            float steer_dx = goal_dx;
            float steer_dy = goal_dy;

            // Goal-dominant inline soft separation via O(1) L1-cached Spatial Hash Grid (ZERO hash lookups!)
            if (u.domain == 0) {
                float sep_x = 0.0f, sep_y = 0.0f;
                int sep_cnt = 0;
                unit_spatial_grid.query_3x3_fast(u.x, u.y, [&](const SpatialUnitEntry &v) {
                    if (v.id == u.id) return;
                    float odx = u.x - v.x;
                    float ody = u.y - v.y;
                    float od2 = odx * odx + ody * ody;
                    if (od2 >= steer_sep_rad2) return;
                    float od = std::sqrt(std::max(1e-6f, od2));
                    float nx_s, ny_s;
                    if (od > 0.04f) {
                        nx_s = odx / od;
                        ny_s = ody / od;
                    } else {
                        float a = static_cast<float>((u.id * 2654435761ULL) & 0xFFu) * 0.02454369f;
                        nx_s = std::cos(a);
                        ny_s = std::sin(a);
                    }
                    float falloff = 1.0f - (od / steer_sep_rad);
                    float weight = falloff * ((u.country_id != v.country_id) ? 0.30f : 0.16f);
                    sep_x += nx_s * weight;
                    sep_y += ny_s * weight;

                    // Right-hand passing bias when two friendly moving units meet head-on in a chokepoint!
                    if (u.country_id == v.country_id && v.combat_state != static_cast<uint8_t>(UnitCombatState::IDLE)) {
                        float vgx = std::cos(v.facing_angle);
                        float vgy = std::sin(v.facing_angle);
                        if (goal_dx * vgx + goal_dy * vgy < -0.35f) {
                            sep_x += (-goal_dy) * falloff * 0.20f;
                            sep_y += (goal_dx) * falloff * 0.20f;
                        }
                    }
                    sep_cnt++;
                });

                if (sep_cnt > 0) {
                    // Never allow separation to push a moving unit backwards away from its waypoint!
                    float back_dot = sep_x * goal_dx + sep_y * goal_dy;
                    if (back_dot < -0.10f) {
                        sep_x -= goal_dx * (back_dot + 0.10f);
                        sep_y -= goal_dy * (back_dot + 0.10f);
                    }
                    float slen = std::hypot(sep_x, sep_y);
                    const float max_sep = 0.30f; // Goal vector has length 1.0 -> strictly dominant!
                    if (slen > max_sep) {
                        sep_x = (sep_x / slen) * max_sep;
                        sep_y = (sep_y / slen) * max_sep;
                    }
                    float bx = goal_dx + sep_x;
                    float by = goal_dy + sep_y;
                    float blen = std::hypot(bx, by);
                    if (blen > 1e-4f) {
                        steer_dx = bx / blen;
                        steer_dy = by / blen;
                    }
                }
            }

            float base_ang = std::atan2(steer_dy, steer_dx);
            float nx = wrap_x(u.x + steer_dx * step_d);
            float ny = clamp_y(u.y + steer_dy * step_d);
            int inx = wrap_ix(static_cast<int>(std::round(nx)));
            int iny = clamp_iy(static_cast<int>(std::round(ny)));
            size_t nidx = static_cast<size_t>(iny) * static_cast<size_t>(grid_w) + static_cast<size_t>(inx);
            uint8_t nter = cell_terrain[nidx];

            if (!u.in_combat || u.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING) ||
                u.combat_state == static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
                u.facing_angle = base_ang;
            }

            if (u.domain == 1) {
                u.x = nx;
                u.y = ny;
            } else if (u.domain == 2) {
                auto can_sail_to = [&](float tx_s, float ty_s) -> bool {
                    int ex = wrap_ix(static_cast<int>(std::round(tx_s)));
                    int ey = std::clamp(static_cast<int>(std::round(ty_s)), 1, grid_h - 2);
                    if (!is_water_cell(ex, ey)) return false;
                    if (step_d > 1.25f) {
                        int mx = wrap_ix(static_cast<int>(std::round(wrap_lerp_x(u.x, tx_s, 0.5f))));
                        int my = std::clamp(static_cast<int>(std::round((u.y + ty_s) * 0.5f)), 1, grid_h - 2);
                        if (!is_water_cell(mx, my)) return false;
                    }
                    return true;
                };
                bool sailed_ok = false;
                if (can_sail_to(nx, ny)) {
                    u.x = nx; u.y = ny; sailed_ok = true;
                } else {
                    static constexpr float kNavSlideDeg[6] = {32.0f, -32.0f, 64.0f, -64.0f, 96.0f, -96.0f};
                    const float g_ang = std::atan2(goal_dy, goal_dx);
                    for (int k = 0; k < 6 && !sailed_ok; ++k) {
                        float ang = g_ang + kNavSlideDeg[k] * (3.14159265f / 180.0f);
                        float sx_p = wrap_x(u.x + std::cos(ang) * step_d);
                        float sy_p = clamp_y(u.y + std::sin(ang) * step_d);
                        if (can_sail_to(sx_p, sy_p)) {
                            u.x = sx_p; u.y = sy_p; sailed_ok = true;
                        }
                    }
                }
                const float new_wpd = wrap_dist(u.x, u.y, steer_tx, steer_ty);
                if (new_wpd <= u.last_wp_dist - std::max(0.05f, step_d * 0.14f) || new_wpd <= arrive_stop_r) {
                    u.last_wp_dist = new_wpd;
                    u.no_progress_ticks = 0;
                    u.stuck_ticks = 0;
                } else {
                    u.no_progress_ticks = std::min<uint8_t>(60, static_cast<uint8_t>(u.no_progress_ticks + 1));
                    if (!sailed_ok) u.stuck_ticks = std::min<uint8_t>(60, static_cast<uint8_t>(u.stuck_ticks + 1));
                    if ((u.no_progress_ticks >= 5 || u.stuck_ticks >= 2) && u.reroute_cooldown == 0) {
                        u.needs_repath = true;
                    }
                }
            } else {
                // Verify both midpoint & endpoint so fast armor NEVER tunnels over a 1px water/border barrier!
                auto can_step_to = [&](float tx_s, float ty_s) -> bool {
                    int ex = wrap_ix(static_cast<int>(std::round(tx_s)));
                    int ey = clamp_iy(static_cast<int>(std::round(ty_s)));
                    if (!is_strict_land_cell(ex, ey)) return false;
                    if (!is_land_cell_steppable_for_unit(u, ex, ey)) return false;
                    if (step_d > 1.25f) {
                        int mx = wrap_ix(static_cast<int>(std::round(wrap_lerp_x(u.x, tx_s, 0.5f))));
                        int my = clamp_iy(static_cast<int>(std::round((u.y + ty_s) * 0.5f)));
                        if (!is_strict_land_cell(mx, my)) return false;
                        if (!is_land_cell_steppable_for_unit(u, mx, my)) return false;
                    }
                    return true;
                };

                bool moved_ok = false;
                if (can_step_to(nx, ny)) {
                    u.x = nx;
                    u.y = ny;
                    moved_ok = true;
                } else {
                    // First retry pure goal direction (in case soft separation nudged into the wall)
                    float gnx = wrap_x(u.x + goal_dx * step_d);
                    float gny = clamp_y(u.y + goal_dy * step_d);
                    if (can_step_to(gnx, gny)) {
                        u.x = gnx;
                        u.y = gny;
                        moved_ok = true;
                    } else {
                        // Committed-side tangential wall slide (eliminates L/R wall jitter!)
                        const float g_ang = std::atan2(goal_dy, goal_dx);
                        if (u.slide_dir == 0) {
                            float ang_p = g_ang + 42.0f * (3.14159265f / 180.0f);
                            float ang_m = g_ang - 42.0f * (3.14159265f / 180.0f);
                            float px_p = wrap_x(u.x + std::cos(ang_p) * step_d);
                            float py_p = clamp_y(u.y + std::sin(ang_p) * step_d);
                            float px_m = wrap_x(u.x + std::cos(ang_m) * step_d);
                            float py_m = clamp_y(u.y + std::sin(ang_m) * step_d);
                            bool ok_p = can_step_to(px_p, py_p);
                            bool ok_m = can_step_to(px_m, py_m);
                            if (ok_p && !ok_m) u.slide_dir = 1;
                            else if (ok_m && !ok_p) u.slide_dir = -1;
                            else {
                                float dp = wrap_dist_sq(px_p, py_p, u.target_x, u.target_y);
                                float dm = wrap_dist_sq(px_m, py_m, u.target_x, u.target_y);
                                u.slide_dir = (dp <= dm) ? 1 : -1;
                            }
                        }
                        const float sgn = static_cast<float>(u.slide_dir);
                        static constexpr float kSameDeg[4] = {30.0f, 58.0f, 86.0f, 114.0f};
                        static constexpr float kOppDeg[3]  = {-45.0f, -82.0f, -114.0f};
                        for (int k = 0; k < 4 && !moved_ok; ++k) {
                            float ang = g_ang + sgn * kSameDeg[k] * (3.14159265f / 180.0f);
                            float sx_p = wrap_x(u.x + std::cos(ang) * step_d);
                            float sy_p = clamp_y(u.y + std::sin(ang) * step_d);
                            if (can_step_to(sx_p, sy_p)) {
                                u.x = sx_p;
                                u.y = sy_p;
                                moved_ok = true;
                            }
                        }
                        for (int k = 0; k < 3 && !moved_ok; ++k) {
                            float ang = g_ang + sgn * kOppDeg[k] * (3.14159265f / 180.0f);
                            float sx_p = wrap_x(u.x + std::cos(ang) * step_d);
                            float sy_p = clamp_y(u.y + std::sin(ang) * step_d);
                            if (can_step_to(sx_p, sy_p)) {
                                u.x = sx_p;
                                u.y = sy_p;
                                u.slide_dir = static_cast<int8_t>(-u.slide_dir);
                                moved_ok = true;
                            }
                        }
                    }
                }

                // Honest progress tracking toward active waypoint -> cooldown-throttled reroute (NEVER wall-presses!)
                const float new_wp_dist = wrap_dist(u.x, u.y, steer_tx, steer_ty);
                const float min_prog = std::max(0.05f, step_d * 0.14f);
                if (new_wp_dist <= u.last_wp_dist - min_prog || new_wp_dist <= arrive_stop_r) {
                    u.last_wp_dist = new_wp_dist;
                    u.no_progress_ticks = 0;
                    u.stuck_ticks = 0;
                } else {
                    u.no_progress_ticks = std::min<uint8_t>(60, static_cast<uint8_t>(u.no_progress_ticks + 1));
                    if (!moved_ok) {
                        u.stuck_ticks = std::min<uint8_t>(60, static_cast<uint8_t>(u.stuck_ticks + 1));
                    }
                    if ((u.no_progress_ticks >= 6 || u.stuck_ticks >= 3) && u.reroute_cooldown == 0) {
                        u.needs_repath = true;
                    } else if (u.no_progress_ticks >= 42 && on_final_leg && new_wp_dist <= 4.5f * sc) {
                        const int32_t ggx_s = std::clamp(static_cast<int32_t>(std::round(u.group_goal_x)), 0, grid_w - 1);
                        const int32_t ggy_s = std::clamp(static_cast<int32_t>(std::round(u.group_goal_y)), 0, grid_h - 1);
                        const uint16_t gg_own_s = cell_owner[static_cast<size_t>(ggy_s) * static_cast<size_t>(grid_w) + static_cast<size_t>(ggx_s)];
                        const bool advancing_enemy_land = (u.lasso_order_id > 0) ||
                            (gg_own_s > 0 && gg_own_s != static_cast<uint16_t>(u.country_id) &&
                             are_at_war(u.country_id, static_cast<int32_t>(gg_own_s)));
                        if (advancing_enemy_land) {
                            // Actively capturing a slow mountain/urban/coastal enemy tile ahead -> NEVER drop order or go IDLE!
                            u.no_progress_ticks = 0;
                            u.stuck_ticks = 0;
                            u.needs_repath = true;
                            u.reroute_cooldown = 12;
                        } else if ((has_near_enemy || has_coop_ally) && !u.hold_position && u.lasso_order_id == 0) {
                            // Enemy is still active nearby -> flip flanking wing instead of falling asleep in IDLE!
                            u.flank_side = static_cast<int8_t>(u.flank_side == 0 ? 1 : -u.flank_side);
                            u.no_progress_ticks = 0;
                            u.stuck_ticks = 0;
                            u.tactical_cooldown = 0;
                        } else {
                            // Already settled right at a crowded peaceful border/coast -> calm hold instead of pressing wall
                            u.target_x = u.x;
                            u.target_y = u.y;
                            u.path_waypoints.clear();
                            u.path_wp_idx = 0;
                            u.no_progress_ticks = 0;
                            u.stuck_ticks = 0;
                            if (!u.in_combat) u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                        }
                    }
                }
            }
        }
    }

    // ==================== STAGE 6: LIGHT DAMPED COLLISION CLEANUP (ZERO HASH LOOKUPS, ZERO JITTER!) ====================
    unit_spatial_grid.reset_fast(grid_w, grid_h, sep_cell_sz);
    for (size_t i = 0; i < uvec.size(); ++i) {
        const UnitData &lu = uvec[i];
        if (lu.garrison_base_id == 0 && lu.hp > 0.0f && lu.domain == 0) {
            unit_spatial_grid.insert_fast({static_cast<uint32_t>(i), lu.id, lu.x, lu.y, lu.country_id, lu.facing_angle,
                                           static_cast<uint8_t>(lu.domain), lu.combat_state});
        }
    }
    const float post_sep_rad = 1.45f * sc;
    const float post_sep_rad2 = post_sep_rad * post_sep_rad;
    scratch_sep_pushes.clear();
    if (scratch_sep_pushes.capacity() < uvec.size() / 2) scratch_sep_pushes.reserve(uvec.size() / 2);

    for (size_t ui = 0; ui < uvec.size(); ++ui) {
        const UnitData &u = uvec[ui];
        if (u.garrison_base_id > 0 || u.hp <= 0.0f || u.domain != 0) continue;
        const bool u_idle = (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE));
        float px = 0.0f, py = 0.0f;
        int ncnt = 0;

        unit_spatial_grid.query_3x3_fast(u.x, u.y, [&](const SpatialUnitEntry &v) {
            if (v.dense_idx == static_cast<uint32_t>(ui)) return;
            const bool v_idle = (v.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE));
            if (u.country_id == v.country_id && u_idle && v_idle) return;
            if (u.country_id == v.country_id && !u_idle) return;
            float dx = u.x - v.x;
            float dy = u.y - v.y;
            float d2 = dx * dx + dy * dy;
            if (d2 >= post_sep_rad2) return;

            float d = std::sqrt(std::max(1e-6f, d2));
            float nx_p = (d > 0.04f) ? (dx / d) : std::cos(static_cast<float>((u.id * 2654435761ULL) & 0xFFu) * 0.02454369f);
            float ny_p = (d > 0.04f) ? (dy / d) : std::sin(static_cast<float>((u.id * 2654435761ULL) & 0xFFu) * 0.02454369f);
            float w = (1.0f - d / post_sep_rad) * ((u.country_id != v.country_id) ? 0.28f : 0.14f);
            px += nx_p * w;
            py += ny_p * w;
            ncnt++;
        });

        if (ncnt > 0) {
            float max_push = u.speed * 0.27f * move_scale * 0.24f;
            float plen = std::hypot(px, py);
            if (plen > 0.002f) {
                float clamp_len = std::min(plen, max_push);
                scratch_sep_pushes.emplace_back(static_cast<uint32_t>(ui), Vector2((px / plen) * clamp_len, (py / plen) * clamp_len));
            }
        }
    }

    for (const auto &sp : scratch_sep_pushes) {
        UnitData &u = uvec[sp.first];
        if (u.embarked_ship_id > 0 || u.garrison_base_id > 0 || u.domain != 0) continue;
        float nx = wrap_x(u.x + sp.second.x);
        float ny = clamp_y(u.y + sp.second.y);
        if (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE) && !u.in_combat) {
            if (wrap_dist(nx, ny, u.target_x, u.target_y) > hold_wake_r * 0.85f) {
                continue;
            }
        }
        int32_t inx = wrap_ix(static_cast<int32_t>(std::round(nx)));
        int32_t iny = clamp_iy(static_cast<int32_t>(std::round(ny)));
        if (is_strict_land_cell(inx, iny) &&
            is_land_cell_steppable_ex(u.country_id, u.cached_nav_class, inx, iny, u.heading_to_base_id)) {
            u.x = nx;
            u.y = ny;
        }
    }
    // Final O(1)-per-unit water barrier: guarantees ZERO unembarked land units ever end a tick on water!
    for (UnitData &u : uvec) {
        if (u.hp <= 0.0f || u.domain != 0 || u.embarked_ship_id > 0 || u.garrison_base_id > 0) continue;
        u.x = wrap_x(u.x);
        u.y = clamp_y(u.y);
        int32_t ix = wrap_ix(static_cast<int32_t>(std::round(u.x)));
        int32_t iy = clamp_iy(static_cast<int32_t>(std::round(u.y)));
        if (!is_strict_land_cell(ix, iy)) {
            Vector2 safe = find_strict_country_land_cell(u.country_id, u.x, u.y, true, true);
            u.x = safe.x;
            u.y = safe.y;
            u.target_x = safe.x;
            u.target_y = safe.y;
            u.path_waypoints.clear();
            u.path_wp_idx = 0;
        }
    }
    if (perf_profiling_enabled) {
        auto t_p6 = Clk::now();
        double ms = std::chrono::duration<double, std::milli>(t_p6 - t_p5).count();
        PerfAccum::add(perf_acc.sum_move_sep, perf_acc.max_move_sep, ms);
    }
}

void PixelWarSim::step_lasso_capture() {
    bool any_flipped = false;
    bool any_city_flipped = false;
    bool human_captured_this_tick = false;
    float human_cap_x = 0.0f;
    float human_cap_y = 0.0f;

    auto &uvec = units.dense();
    const float sc = grid_scale_factor();
    const float land_atk_r2 = (12.0f * sc) * (12.0f * sc);
    const float cas_air_r2 = (22.0f * sc) * (22.0f * sc);
    const float city_r2 = (5.0f * sc) * (5.0f * sc);
    const float garrison_r2 = (7.5f * sc) * (7.5f * sc);

    auto flip_border_cell = [&](uint32_t idx, int32_t capturer_cid, uint16_t old_owner, float fx, float fy) {
        // Allied liberation rule: if capturing a cell whose core_owner is a living ally (or expeditionary host!),
        // return the liberated territory directly to the ally instead of occupying allied homeland!
        int32_t cid = capturer_cid;
        uint16_t rid_chk = cell_region[idx];
        if (const RegionData *reg_chk = get_region_ptr(rid_chk)) {
            int32_t core_o = reg_chk->core_owner_id;
            if (core_o > 0 && core_o != cid && core_o != static_cast<int32_t>(old_owner) &&
                are_allies(cid, core_o)) {
                const CountryData *core_cp = get_country_ptr(core_o);
                if (core_cp && core_cp->alive) {
                    cid = core_o;
                }
            }
        }
        cell_owner[idx] = static_cast<uint16_t>(cid);
        clear_cell_capture(idx);
        any_flipped = true;

        for (WarRecord *wr : active_wars_dense) {
            if (!wr->active) continue;
            bool has_c = false, has_o = false;
            for (const auto &p : wr->attackers) { if (p.country_id == cid) has_c = true; if (p.country_id == static_cast<int32_t>(old_owner)) has_o = true; }
            for (const auto &p : wr->defenders) { if (p.country_id == cid) has_c = true; if (p.country_id == static_cast<int32_t>(old_owner)) has_o = true; }
            if (has_c && has_o) {
                if (wr->cell_orig_owner.find(idx) == wr->cell_orig_owner.end()) {
                    wr->cell_orig_owner[idx] = old_owner;
                }
                break;
            }
        }

        CountryData *old_cp = get_country_ptr(old_owner);
        if (old_cp && old_cp->current_cells > 0) old_cp->current_cells--;
        CountryData *new_cp = get_country_ptr(cid);
        if (new_cp) new_cp->current_cells++;
        if (cid == human_country_id) {
            human_captured_this_tick = true;
            human_cap_x = fx;
            human_cap_y = fy;
        }

        int ix = static_cast<int>(idx % static_cast<uint32_t>(grid_w));
        int iy = static_cast<int>(idx / static_cast<uint32_t>(grid_w));
        static constexpr int kNx[4] = {-1, 1, 0, 0};
        static constexpr int kNy[4] = {0, 0, -1, 1};
        for (int nd = 0; nd < 4; ++nd) {
            int nx = ix + kNx[nd], ny = iy + kNy[nd];
            if (nx >= 0 && nx < grid_w && ny >= 0 && ny < grid_h) {
                uint16_t nb = cell_owner[static_cast<size_t>(ny) * static_cast<size_t>(grid_w) + static_cast<size_t>(nx)];
                if (nb > 0 && nb != static_cast<uint16_t>(cid)) {
                    if ((get_diplo_flags(cid, nb) & DIPLO_NEIGHBOR) == 0u) {
                        country_neighbors[cid].insert(nb);
                        country_neighbors[nb].insert(cid);
                        if (cid > 0 && cid < diplo_stride && nb < diplo_stride) {
                            diplo_matrix[static_cast<size_t>(cid) * static_cast<size_t>(diplo_stride) + static_cast<size_t>(nb)] |= DIPLO_NEIGHBOR;
                            diplo_matrix[static_cast<size_t>(nb) * static_cast<size_t>(diplo_stride) + static_cast<size_t>(cid)] |= DIPLO_NEIGHBOR;
                        }
                    }
                }
            }
        }

        uint16_t rid = cell_region[idx];
        if (old_cp) {
            float capdx = old_cp->cap_x - fx;
            float capdy = old_cp->cap_y - fy;
            if (capdx * capdx + capdy * capdy <= city_r2) {
                if (old_cp->capital_occupied_by != cid) {
                    old_cp->capital_occupied_by = cid;
                    std::string cap_msg = (cid == human_country_id)
                        ? ("Наши войска заняли столицу " + old_cp->capital_name + " (" + old_cp->name + ")")
                        : ((old_owner == human_country_id)
                            ? ("Противник (" + (new_cp ? new_cp->name : std::string()) + ") занял нашу столицу " + old_cp->capital_name)
                            : ((new_cp ? new_cp->name : std::string()) + ": занята столица " + old_cp->capital_name + " (" + old_cp->name + ")"));
                    push_event("capture", cap_msg, old_cp->cap_x, old_cp->cap_y, cid, old_owner);
                    int32_t cap_rid = static_cast<int32_t>(rid);
                    if (cap_rid <= 0 || !get_region_ptr(cap_rid)) {
                        for (const RegionData *rp : regions_dense) {
                            if (rp->core_owner_id == static_cast<int32_t>(old_owner) && rp->is_capital) {
                                cap_rid = rp->id;
                                break;
                            }
                        }
                    }
                    if (cap_rid > 0) record_war_city_capture(cid, old_owner, cap_rid);
                }
            }
        }

        if (RegionData *reg = get_region_ptr(rid)) {
            if (reg->owner_id != cid) {
                float cdx = reg->cx - fx;
                float cdy = reg->cy - fy;
                int rcx = std::clamp(static_cast<int>(std::round(reg->cx)), 0, grid_w - 1);
                int rcy = std::clamp(static_cast<int>(std::round(reg->cy)), 0, grid_h - 1);
                bool coastal_center_water = (cell_terrain[static_cast<size_t>(rcy) * static_cast<size_t>(grid_w) + static_cast<size_t>(rcx)] == 0);
                float eff_city_r2 = coastal_center_water ? (city_r2 * 2.5f) : (city_r2 * 1.25f);
                if (cdx * cdx + cdy * cdy <= eff_city_r2) {
                    int32_t prev_own = reg->owner_id;
                    bool was_cap = reg->is_capital;
                    reg->owner_id = cid;
                    net_dirty_regions.insert(static_cast<int32_t>(rid));
                    if (was_cap) {
                        if (CountryData *pcp = get_country_ptr(prev_own)) pcp->capital_occupied_by = cid;
                    }
                    any_city_flipped = true;
                    cap_regions_dirty = true;
                    regions_version++;
                    std::string city_msg = (cid == human_country_id)
                        ? ("Наши войска заняли город " + reg->city_name)
                        : ((prev_own == human_country_id)
                            ? ("Противник (" + (new_cp ? new_cp->name : std::string()) + ") занял город " + reg->city_name)
                            : ((new_cp ? new_cp->name : std::string()) + ": занят город " + reg->city_name));
                    push_event("capture", city_msg, reg->cx, reg->cy, cid, prev_own);
                    record_war_city_capture(cid, prev_own, static_cast<int32_t>(rid));
                }
            }
        }
    };

    const float front_cell = std::max(24.0f, 28.0f * sc);
    unit_spatial_grid.reset(grid_w, grid_h, front_cell);
    scratch_free_war_dense.clear();
    for (size_t i = 0; i < uvec.size(); ++i) {
        const UnitData &u = uvec[i];
        if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) continue;
        const CountryData *cp = get_country_ptr(u.country_id);
        const CountryData *ehp = (u.expeditionary_host_id > 0) ? get_country_ptr(u.expeditionary_host_id) : nullptr;
        const bool active_war_unit = (cp && !cp->wars_with.empty()) || (ehp && !ehp->wars_with.empty());
        if (!active_war_unit) continue;
        unit_spatial_grid.insert(static_cast<uint32_t>(i), u.x, u.y);
        if (u.domain == 0 && u.org > 5.0f &&
            u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
            u.combat_state != static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
            scratch_free_war_dense.push_back(static_cast<uint32_t>(i));
        }
    }

    const float tight_def_r2 = (3.8f * sc) * (3.8f * sc);
    const float inv_land_atk_r2 = 1.0f / std::max(1.0f, land_atk_r2);

    // Spatial-bucket candidate cache (exact 100% identical query_3x3 output, ~10x fewer bucket walks!)
    int64_t cached_qkey = -1;
    scratch_front_cands.clear();
    const float inv_front_cell = unit_spatial_grid.inv_cell;

    auto apply_frontline_progress = [&](uint32_t idx, int32_t cid) {
        uint16_t enemy_id = cell_owner[idx];
        if (enemy_id == 0 || enemy_id == static_cast<uint16_t>(cid) || !are_at_war(cid, enemy_id)) return;

        int ix = static_cast<int>(idx % static_cast<uint32_t>(grid_w));
        int iy = static_cast<int>(idx / static_cast<uint32_t>(grid_w));
        float fx = static_cast<float>(ix);
        float fy = static_cast<float>(iy);

        const int gx = std::clamp(static_cast<int>(fx * inv_front_cell), 0, unit_spatial_grid.cols - 1);
        const int gy = std::clamp(static_cast<int>(fy * inv_front_cell), 0, unit_spatial_grid.rows - 1);
        const int64_t qkey = (static_cast<int64_t>(cid) << 32) | (static_cast<int64_t>(gy) << 16) | static_cast<int64_t>(gx);
        if (qkey != cached_qkey) {
            cached_qkey = qkey;
            scratch_front_cands.clear();
            unit_spatial_grid.query_3x3(fx, fy, [&](uint32_t uidx) {
                const UnitData &u = uvec[uidx];
                if (u.country_id == cid || u.expeditionary_host_id == cid ||
                    are_at_war(cid, u.country_id) ||
                    (u.expeditionary_host_id > 0 && are_at_war(u.expeditionary_host_id, enemy_id))) {
                    scratch_front_cands.push_back(uidx);
                }
            });
        }

        double local_atk = 0.0;
        double local_def_units = 0.0;
        int32_t atk_divs_counted = 0;
        bool has_artillery_support = false;
        double cas_mult = 1.0;
        double air_supp_atk = 0.0;
        int32_t air_sup_cnt = 0;

        for (uint32_t uidx : scratch_front_cands) {
            const UnitData &u = uvec[uidx];
            const bool is_atk_side = (u.country_id == cid) || (u.expeditionary_host_id == cid);
            if (!is_atk_side && u.country_id != static_cast<int32_t>(enemy_id)) continue;
            float dx = u.x - fx;
            float dy = u.y - fy;
            float d2 = dx * dx + dy * dy;

            if (u.country_id == static_cast<int32_t>(enemy_id) && u.domain == 0) {
                if (d2 <= tight_def_r2 && u.org > 5.0f && u.hp > u.max_hp * 0.10f &&
                    u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                    local_def_units += (static_cast<double>(u.defense) + static_cast<double>(u.attack) * 0.5) *
                                       (static_cast<double>(u.org) / std::max(1.0, static_cast<double>(u.max_org)));
                }
            } else if (is_atk_side) {
                if (u.domain == 0) {
                    if (d2 <= land_atk_r2 && u.org > 5.0f &&
                        u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
                        u.combat_state != static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
                        if (u.cached_is_artillery) has_artillery_support = true;
                        if (atk_divs_counted < 4) {
                            atk_divs_counted++;
                            double sup_m = u.encircled ? 0.40 : (0.48 + 0.52 * static_cast<double>(u.supply) / 100.0);
                            double dist_m = 1.0 - 0.40 * std::sqrt(d2 * inv_land_atk_r2);
                            double cbt_m = u.in_combat ? 0.65 : 1.0;
                            local_atk += (static_cast<double>(u.breakthrough) * 0.80 + static_cast<double>(u.attack) * 0.50) * sup_m * dist_m * cbt_m;
                        }
                    }
                } else if (u.domain == 1 && d2 <= cas_air_r2 && u.air_ammo > 4.0f &&
                           u.air_mission != static_cast<uint8_t>(AirMission::STANDBY) &&
                           u.air_mission != static_cast<uint8_t>(AirMission::RTB)) {
                    const double role_boost = (u.air_mission == static_cast<uint8_t>(AirMission::CAS) || u.type_id == "bomber") ? 0.40 : 0.30;
                    cas_mult = std::min(2.00, cas_mult + role_boost);
                    air_sup_cnt++;
                    if (d2 <= land_atk_r2 * 1.45f) {
                        air_supp_atk += static_cast<double>(u.attack) * 0.42;
                    }
                }
            }
        }

        // Air Superiority / CAS suppresses enemy local defenders (-35% max) & can clear uncontested border/weak nodes!
        const bool air_only_cap = (atk_divs_counted == 0 && air_sup_cnt > 0 && local_def_units < 0.1 && get_cell_bunker(idx) <= 1);
        if (air_only_cap) {
            local_atk = std::min(36.0, air_supp_atk);
        }
        if ((atk_divs_counted == 0 && !air_only_cap) || local_atk <= 0.1) return;
        if (atk_divs_counted > 0) {
            local_atk *= cas_mult;
            if (air_sup_cnt > 0 && local_def_units > 0.1) {
                local_def_units *= std::max(0.65, 1.0 - 0.14 * static_cast<double>(air_sup_cnt));
            }
        }
        if (local_def_units > 0.1) {
            if (local_atk < local_def_units * 1.35) return;
            local_atk *= 0.42;
        }

        double def_res = 1.0 + static_cast<double>(get_cell_bunker(idx)) * 0.80;
        uint8_t ter = cell_terrain[idx];
        if (ter == 3) def_res *= 2.75;
        else if (ter == 2 || ter == 6) def_res *= 1.55;
        if ((ix > 0 && cell_terrain[idx - 1] == 0) ||
            (ix + 1 < grid_w && cell_terrain[idx + 1] == 0) ||
            (iy > 0 && cell_terrain[idx - grid_w] == 0) ||
            (iy + 1 < grid_h && cell_terrain[idx + grid_w] == 0)) {
            def_res *= 1.55;
        }
        uint16_t rid = cell_region[idx];
        bool is_urban = false;
        if (const RegionData *reg = get_region_ptr(rid)) {
            float cdx = reg->cx - fx;
            float cdy = reg->cy - fy;
            if (cdx * cdx + cdy * cdy <= garrison_r2) {
                is_urban = true;
                if (reg->is_capital) def_res *= 3.80;
                else if (reg->population >= 500000) def_res *= 2.70;
                else def_res *= 2.10;
            }
        }
        if (has_artillery_support && (is_urban || get_cell_bunker(idx) > 0)) {
            local_atk *= 1.35;
        }
        if (!is_cell_supplied(idx)) {
            def_res *= 0.42;
        }

        double organic_var = 0.72 + 0.56 * static_cast<double>(hash2d(ix, iy, cid * 17 + static_cast<int>(enemy_id)));
        double raw_delta = (local_atk / std::max(1.0, def_res)) * 0.42 * organic_var;
        double max_cap = (def_res <= 1.25 && local_def_units < 0.1) ? 44.0 : 18.0;
        double delta_cap = std::clamp(raw_delta, 2.5, max_cap);

        auto &ac = active_captures[idx];
        if (ac.capturer != static_cast<uint16_t>(cid)) {
            ac.capturer = static_cast<uint16_t>(cid);
            ac.progress = static_cast<uint8_t>(std::min(255.0, delta_cap));
            if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = ac.progress;
        } else {
            int next_val = static_cast<int>(ac.progress) + static_cast<int>(std::lround(delta_cap));
            if (next_val >= 255) {
                flip_border_cell(idx, cid, enemy_id, fx, fy);
            } else {
                ac.progress = static_cast<uint8_t>(next_val);
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = ac.progress;
            }
        }
        mark_cell_dirty(idx);
    };

    // Part A: Process active Lasso Offensive Battle Plans (strictly 4-connected frontline!)
    for (auto lit = lasso_orders.begin(); lit != lasso_orders.end();) {
        LassoOrder &order = lit->second;
        if (!order.active) {
            lit = lasso_orders.erase(lit);
            continue;
        }
        order.active_ticks++;
        int32_t cid = order.country_id;

        scratch_lasso_attackers.clear();
        for (size_t i = 0; i < uvec.size(); ++i) {
            if (uvec[i].country_id == cid && uvec[i].domain != 2 && uvec[i].lasso_order_id == order.id) {
                scratch_lasso_attackers.push_back(static_cast<uint32_t>(i));
            }
        }
        if (scratch_lasso_attackers.empty()) {
            if (cid == human_country_id) {
                lit = lasso_orders.erase(lit);
                continue;
            }
            for (size_t i = 0; i < uvec.size(); ++i) {
                if (uvec[i].country_id == cid && uvec[i].domain != 2 && uvec[i].lasso_order_id == 0) {
                    uvec[i].lasso_order_id = order.id;
                    scratch_lasso_attackers.push_back(static_cast<uint32_t>(i));
                    if (scratch_lasso_attackers.size() >= 4) break;
                }
            }
        }

        scratch_lasso_remaining.clear();
        scratch_lasso_frontier.clear();
        if (scratch_lasso_remaining.capacity() < order.target_cells.size()) {
            scratch_lasso_remaining.reserve(order.target_cells.size());
        }

        float bmin_x = static_cast<float>(grid_w), bmax_x = 0.0f;
        float bmin_y = static_cast<float>(grid_h), bmax_y = 0.0f;
        double rem_cx_sum = 0.0, rem_cy_sum = 0.0;
        for (uint32_t idx : order.target_cells) {
            uint16_t cur_owner = cell_owner[idx];
            if (cur_owner == 0 || cur_owner == static_cast<uint16_t>(cid)) continue;
            const uint8_t df = get_diplo_flags(cid, static_cast<int32_t>(cur_owner));
            if ((df & DIPLO_ALLY) != 0u || (df & DIPLO_WAR) == 0u) continue;
            scratch_lasso_remaining.push_back(idx);
            const float rx = static_cast<float>(idx % static_cast<uint32_t>(grid_w));
            const float ry = static_cast<float>(idx / static_cast<uint32_t>(grid_w));
            bmin_x = std::min(bmin_x, rx); bmax_x = std::max(bmax_x, rx);
            bmin_y = std::min(bmin_y, ry); bmax_y = std::max(bmax_y, ry);
            rem_cx_sum += static_cast<double>(rx);
            rem_cy_sum += static_cast<double>(ry);
            if (is_border_cell_adjacent_to(idx, cid)) {
                scratch_lasso_frontier.push_back(idx);
            }
        }

        order.target_cells.assign(scratch_lasso_remaining.begin(), scratch_lasso_remaining.end());
        if (order.target_cells.empty() || order.active_ticks > 9600) {
            for (uint32_t uidx : scratch_lasso_attackers) uvec[uidx].lasso_order_id = 0;
            lit = lasso_orders.erase(lit);
            continue;
        }
        order.target_cx = static_cast<float>(rem_cx_sum / static_cast<double>(order.target_cells.size()));
        order.target_cy = static_cast<float>(rem_cy_sum / static_cast<double>(order.target_cells.size()));

        if (scratch_lasso_frontier.empty() && !scratch_lasso_attackers.empty()) {
            // Bridge isolated pockets/1px seams within full ground capture radius (nearest-first, up to 32 cells!)
            struct BridgeCand { uint32_t idx; float d2; };
            std::vector<BridgeCand> bridges;
            const size_t b_stride = std::max<size_t>(1, order.target_cells.size() / 512);
            for (size_t bi = 0; bi < order.target_cells.size(); bi += b_stride) {
                uint32_t idx = order.target_cells[bi];
                float cx = static_cast<float>(idx % static_cast<uint32_t>(grid_w));
                float cy = static_cast<float>(idx / static_cast<uint32_t>(grid_w));
                float min_d2 = land_atk_r2 + 1.0f;
                for (uint32_t uidx : scratch_lasso_attackers) {
                    const UnitData &u = uvec[uidx];
                    if (u.domain != 0) continue;
                    float dx = u.x - cx;
                    float dy = u.y - cy;
                    float d2 = dx * dx + dy * dy;
                    if (d2 < min_d2) min_d2 = d2;
                }
                if (min_d2 <= land_atk_r2) {
                    bridges.push_back({idx, min_d2});
                }
            }
            if (!bridges.empty()) {
                std::sort(bridges.begin(), bridges.end(), [](const BridgeCand &a, const BridgeCand &b) {
                    return a.d2 < b.d2;
                });
                const size_t take_b = std::min<size_t>(bridges.size(), 32);
                for (size_t k = 0; k < take_b; ++k) {
                    scratch_lasso_frontier.push_back(bridges[k].idx);
                }
            }
        }

        if (sim_tick % 6 == 0 && !scratch_lasso_attackers.empty()) {
            // Build compact ordered sector anchors from reachable frontier (or full remaining target cells without NW bias!)
            struct SectorPt { float x; float y; float lat; };
            SectorPt anchors[64];
            size_t anchor_n = 0;

            float adv_dx = order.target_cx - order.origin_x;
            float adv_dy = order.target_cy - order.origin_y;
            float adv_len = std::hypot(adv_dx, adv_dy);
            if (adv_len < 1.0f) { adv_dx = 1.0f; adv_dy = 0.0f; }
            else { adv_dx /= adv_len; adv_dy /= adv_len; }
            const float lat_x = -adv_dy;
            const float lat_y = adv_dx;

            const auto &src_pts = !scratch_lasso_frontier.empty() ? scratch_lasso_frontier : order.target_cells;
            const size_t src_cap = src_pts.size();
            const size_t f_stride = std::max<size_t>(1, src_cap / 64);
            for (size_t fi = 0; fi < src_cap && anchor_n < 64; fi += f_stride) {
                uint32_t fidx = src_pts[fi];
                float fx = static_cast<float>(fidx % static_cast<uint32_t>(grid_w));
                float fy = static_cast<float>(fidx / static_cast<uint32_t>(grid_w));
                float lp = (fx - order.origin_x) * lat_x + (fy - order.origin_y) * lat_y;
                anchors[anchor_n++] = {fx, fy, lp};
            }
            if (anchor_n > 1) {
                std::sort(anchors, anchors + anchor_n, [](const SectorPt &a, const SectorPt &b) { return a.lat < b.lat; });
            }

            // Sort lasso attackers laterally so they spread cleanly across the front without crossing or scattering!
            if (scratch_lasso_attackers.size() > 1) {
                std::sort(scratch_lasso_attackers.begin(), scratch_lasso_attackers.end(), [&](uint32_t ai, uint32_t bi) {
                    float al = (uvec[ai].x - order.origin_x) * lat_x + (uvec[ai].y - order.origin_y) * lat_y;
                    float bl = (uvec[bi].x - order.origin_x) * lat_x + (uvec[bi].y - order.origin_y) * lat_y;
                    return al < bl;
                });
            }

            const float pad_cor = 3.0f * sc;
            const float en_cor_r2 = (14.0f * sc) * (14.0f * sc);
            const size_t atk_n = scratch_lasso_attackers.size();

            for (size_t ai = 0; ai < atk_n; ++ai) {
                UnitData &u = uvec[scratch_lasso_attackers[ai]];
                if (u.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING) || u.disengage_ticks > 0) continue;
                if (anchor_n == 0) continue;

                // Artillery on lasso: hold standoff firing distance behind front once enemy is in range!
                if (u.cached_is_artillery && u.in_combat && u.target_unit_id > 0) {
                    continue;
                }

                // Check if unit already has an active, valid, progressing path into the remaining lasso frontier
                const int tx_cur = std::clamp(static_cast<int>(std::round(u.target_x)), 0, grid_w - 1);
                const int ty_cur = std::clamp(static_cast<int>(std::round(u.target_y)), 0, grid_h - 1);
                const uint32_t cur_tidx = static_cast<uint32_t>(ty_cur) * static_cast<uint32_t>(grid_w) + static_cast<uint32_t>(tx_cur);
                const uint16_t cur_tgt_own = cell_owner[cur_tidx];
                const float dist_tgt = std::hypot(u.target_x - u.x, u.target_y - u.y);
                const bool tgt_in_lasso_box = (u.target_x >= bmin_x - 8.0f && u.target_x <= bmax_x + 8.0f &&
                                               u.target_y >= bmin_y - 8.0f && u.target_y <= bmax_y + 8.0f);
                const bool cur_still_valid_front = tgt_in_lasso_box &&
                                                   cur_tgt_own > 0 && cur_tgt_own != static_cast<uint16_t>(cid) &&
                                                   are_at_war(cid, cur_tgt_own) &&
                                                   (is_border_cell_adjacent_to(cur_tidx, cid) || scratch_lasso_frontier.empty());
                if (cur_still_valid_front && dist_tgt > 1.8f * sc && dist_tgt < 24.0f * sc &&
                    u.no_progress_ticks < 6 && !u.path_waypoints.empty()) {
                    continue;
                }

                // Engage nearby enemies ONLY when unit is ALREADY inside the lasso corridor!
                // Units outside the lasso march strictly forward into the nearest reachable lasso edge first (opp_dir = 0)!
                const bool u_in_box = (u.x >= bmin_x - 6.0f && u.x <= bmax_x + 6.0f &&
                                       u.y >= bmin_y - 6.0f && u.y <= bmax_y + 6.0f);
                float to_lasso_x = order.target_cx - u.x;
                float to_lasso_y = order.target_cy - u.y;
                float to_lasso_l = std::hypot(to_lasso_x, to_lasso_y);
                if (to_lasso_l > 0.5f) { to_lasso_x /= to_lasso_l; to_lasso_y /= to_lasso_l; }

                if (u_in_box && u.domain == 0) {
                    float best_ed2 = en_cor_r2;
                    float enemy_tx = -1.0f, enemy_ty = -1.0f;
                    unit_spatial_grid.query_3x3(u.x, u.y, [&](uint32_t e_idx) {
                        const UnitData &eu = uvec[e_idx];
                        if (eu.domain != 0 || eu.garrison_base_id > 0 || eu.hp <= 0.0f) return;
                        if (!are_at_war(cid, eu.country_id)) return;
                        if (eu.x < bmin_x - pad_cor || eu.x > bmax_x + pad_cor ||
                            eu.y < bmin_y - pad_cor || eu.y > bmax_y + pad_cor) return;
                        float edx = eu.x - u.x;
                        float edy = eu.y - u.y;
                        float ed2 = edx * edx + edy * edy;
                        if (ed2 < best_ed2) {
                            best_ed2 = ed2;
                            enemy_tx = eu.x;
                            enemy_ty = eu.y;
                        }
                    });
                    if (enemy_tx >= 0.0f) {
                        const float eff_r = std::max(5.5f, u.fire_range) * sc;
                        const float ideal_r = u.cached_is_artillery ? (eff_r * 0.80f) : (eff_r * 0.52f);
                        Vector2 spot;
                        if (find_tactical_engage_spot(u, enemy_tx, enemy_ty, ideal_r, u.flank_side, spot) &&
                            spot.x >= bmin_x - pad_cor && spot.x <= bmax_x + pad_cor &&
                            spot.y >= bmin_y - pad_cor && spot.y <= bmax_y + pad_cor) {
                            const float d_spot = std::hypot(spot.x - u.x, spot.y - u.y);
                            if (d_spot > 1.2f * sc) {
                                const bool direct_ok = (d_spot <= 36.0f * sc) &&
                                    has_clear_land_los(cid, u.cached_nav_class, u.x, u.y, spot.x, spot.y, false, 0);
                                assign_unit_nav_path(u, direct_ok ? std::vector<Vector2>{spot} : std::vector<Vector2>{},
                                                     spot.x, spot.y, enemy_tx, enemy_ty);
                                if (!direct_ok) u.needs_repath = true;
                            }
                            continue;
                        }
                    }
                }

                // Assign unit to its matched ordered sector anchor (strictly forward when outside lasso -> opp_dir = 0!)
                const size_t pref_idx = (atk_n <= 1) ? (anchor_n / 2) : ((ai * (anchor_n - 1)) / (atk_n - 1));
                const float pref_lat = anchors[std::min(pref_idx, anchor_n - 1)].lat;
                const float lat_w = u_in_box ? 0.52f : 0.14f;
                float best_sc = 1e30f;
                size_t best_ai = std::min(pref_idx, anchor_n - 1);
                for (size_t k = 0; k < anchor_n; ++k) {
                    const float ddx = anchors[k].x - u.x;
                    const float ddy = anchors[k].y - u.y;
                    const float dist_k = std::hypot(ddx, ddy);
                    float opp_pen = 0.0f;
                    if (!u_in_box && dist_k > 1.0f && to_lasso_l > 0.5f) {
                        float fwd_dot = (ddx / dist_k) * to_lasso_x + (ddy / dist_k) * to_lasso_y;
                        if (fwd_dot < 0.0f) opp_pen = 200.0f;
                    }
                    const float lat_pen = std::fabs(anchors[k].lat - pref_lat) * lat_w;
                    const float sc_k = dist_k + lat_pen + opp_pen;
                    if (sc_k < best_sc) {
                        best_sc = sc_k;
                        best_ai = k;
                    }
                }
                const float raw_fx = anchors[best_ai].x;
                const float raw_fy = anchors[best_ai].y;

                // Resolve a steppable destination on our side of the frontline & ALWAYS reset path_waypoints cleanly!
                float goal_x = raw_fx;
                float goal_y = raw_fy;
                if (u.domain == 0 && !is_land_cell_steppable_ex(cid, u.cached_nav_class,
                                                                static_cast<int32_t>(std::round(goal_x)),
                                                                static_cast<int32_t>(std::round(goal_y)), 0)) {
                    bool snapped = false;
                    // First try nearest steppable border tile directly around the frontier anchor (stays inside capture range!)
                    Vector2 near_f = find_nearest_allowed_land_cell(cid, raw_fx, raw_fy, 18.0f * sc);
                    if (near_f.x >= 0.0f &&
                        is_land_cell_steppable_ex(cid, u.cached_nav_class,
                                                  static_cast<int32_t>(std::round(near_f.x)),
                                                  static_cast<int32_t>(std::round(near_f.y)), 0)) {
                        goal_x = near_f.x;
                        goal_y = near_f.y;
                        snapped = true;
                    }
                    if (!snapped) {
                        // Fallback: walk back along ray from frontier anchor toward unit to find exact steppable border contact
                        float rdx = u.x - raw_fx;
                        float rdy = u.y - raw_fy;
                        float rlen = std::hypot(rdx, rdy);
                        if (rlen > 1.0f) {
                            rdx /= rlen; rdy /= rlen;
                            float step_r = std::max(2.0f, 1.5f * sc);
                            for (float rd = step_r; rd <= std::min(rlen, 28.0f * sc); rd += step_r) {
                                int32_t rx = std::clamp(static_cast<int32_t>(std::round(raw_fx + rdx * rd)), 1, grid_w - 2);
                                int32_t ry = std::clamp(static_cast<int32_t>(std::round(raw_fy + rdy * rd)), 1, grid_h - 2);
                                if (is_land_cell_steppable_ex(cid, u.cached_nav_class, rx, ry, 0)) {
                                    goal_x = static_cast<float>(rx);
                                    goal_y = static_cast<float>(ry);
                                    break;
                                }
                            }
                        }
                    }
                }

                const float d_prev = std::hypot(goal_x - u.target_x, goal_y - u.target_y);
                const float d_move = std::hypot(goal_x - u.x, goal_y - u.y);
                const bool asleep_away = (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE) && d_move > 1.2f * sc);
                if (d_prev > 2.2f * sc || u.path_waypoints.empty() || u.no_progress_ticks >= 6 || asleep_away) {
                    const bool direct_ok = (u.domain != 0) ||
                        ((d_move <= 44.0f * sc) && has_clear_land_los(cid, u.cached_nav_class, u.x, u.y, goal_x, goal_y, false, 0));
                    assign_unit_nav_path(u, direct_ok ? std::vector<Vector2>{Vector2(goal_x, goal_y)} : std::vector<Vector2>{},
                                         goal_x, goal_y, raw_fx, raw_fy);
                    if (d_move > 0.75f * sc && !u.in_combat) {
                        u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                    }
                    if (u.domain == 0 && !direct_ok) {
                        u.needs_repath = true;
                        u.reroute_cooldown = 0;
                    }
                }
            }
        }

        const size_t max_front_per_tick = 320;
        const size_t stride = (scratch_lasso_frontier.size() > max_front_per_tick)
            ? (scratch_lasso_frontier.size() / max_front_per_tick) : 1;
        const size_t start_off = static_cast<size_t>(sim_tick % stride);

        for (size_t fi = start_off; fi < scratch_lasso_frontier.size(); fi += stride) {
            apply_frontline_progress(scratch_lasso_frontier[fi], cid);
        }
        ++lit;
    }

    // Part B: Autonomous real-time frontline & footprint occupation for ALL non-lasso warring ground divisions!
    // Exact zero-false-negative NavGrid pre-check skips divisions deep inside own/allied territory (85%+ skipped!).
    {
        const int rad_i = std::clamp(static_cast<int>(std::round(4.5f * sc)), 3, 10);
        const int rad_i2 = rad_i * rad_i;
        const bool has_nav = (!nav_full_rebuild && nav_w > 0 && nav_h > 0 && nav_stride > 0);

        for (uint32_t uidx : scratch_free_war_dense) {
            UnitData &u = uvec[uidx];
            // Expeditionary units liberate enemy-occupied land directly in the name of their defended ally (host_id)!
            const int32_t cid = (u.expeditionary_host_id > 0) ? u.expeditionary_host_id : u.country_id;
            const int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            const int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);

            // Continuous Deep-Advance for RMB / Group-Move orders targeting undefended enemy territory:
            // When a player clicks deep inside enemy land, cmd_move_unit initially clamps target_x/y to the border
            // while storing the true destination in group_goal_x/y. As border pixels flip, smoothly advance target_x/y
            // deeper toward group_goal_x/y so divisions NEVER stall at the old border with zero enemies ahead!
            if (u.domain == 0 && u.lasso_order_id == 0 && u.heading_to_base_id == 0 && !u.hold_position &&
                u.group_goal_x > 0.5f && u.group_goal_y > 0.5f && ((sim_tick + u.id) % 8ULL == 0ULL)) {
                const float gg_dist = std::hypot(u.group_goal_x - u.x, u.group_goal_y - u.y);
                const float tgt_dist = std::hypot(u.target_x - u.x, u.target_y - u.y);
                if (gg_dist > 3.0f * sc && (tgt_dist <= 4.5f * sc || u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE))) {
                    const int ggx = std::clamp(static_cast<int>(std::round(u.group_goal_x)), 0, grid_w - 1);
                    const int ggy = std::clamp(static_cast<int>(std::round(u.group_goal_y)), 0, grid_h - 1);
                    const uint16_t gg_own = cell_owner[static_cast<size_t>(ggy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ggx)];
                    const bool gg_is_enemy = (gg_own > 0 && gg_own != static_cast<uint16_t>(cid) && are_at_war(cid, static_cast<int32_t>(gg_own)));
                    const bool gg_now_ours = (gg_own == static_cast<uint16_t>(cid));
                    if (gg_is_enemy || gg_now_ours) {
                        Vector2 next_dest = clamp_move_to_allowed_border(cid, u.x, u.y, u.group_goal_x, u.group_goal_y, nullptr);
                        const float next_to_gg = std::hypot(next_dest.x - u.group_goal_x, next_dest.y - u.group_goal_y);
                        if (std::hypot(next_dest.x - u.x, next_dest.y - u.y) > 1.0f * sc &&
                            next_to_gg + 0.5f < gg_dist) {
                            const bool los_ok = (std::hypot(next_dest.x - u.x, next_dest.y - u.y) <= 44.0f * sc) &&
                                has_clear_land_los(cid, u.cached_nav_class, u.x, u.y, next_dest.x, next_dest.y, false, 0);
                            assign_unit_nav_path(u, los_ok ? std::vector<Vector2>{next_dest} : std::vector<Vector2>{},
                                                 next_dest.x, next_dest.y, u.group_goal_x, u.group_goal_y);
                            if (!los_ok) {
                                u.needs_repath = true;
                                u.reroute_cooldown = 0;
                            }
                            if (!u.in_combat) u.combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                        }
                    }
                }
            }

            if (has_nav) {
                const int nx0 = std::clamp((ux - rad_i) / nav_stride, 0, nav_w - 1);
                const int nx1 = std::clamp((ux + rad_i) / nav_stride, 0, nav_w - 1);
                const int ny0 = std::clamp((uy - rad_i) / nav_stride, 0, nav_h - 1);
                const int ny1 = std::clamp((uy + rad_i) / nav_stride, 0, nav_h - 1);
                bool any_war_near = false;
                for (int ny = ny0; ny <= ny1 && !any_war_near; ++ny) {
                    const size_t nrow = static_cast<size_t>(ny) * static_cast<size_t>(nav_w);
                    for (int nx = nx0; nx <= nx1; ++nx) {
                        const size_t ni = nrow + static_cast<size_t>(nx);
                        if ((nav_flags[ni] & NAV_MIXED_OWNER) != 0u) {
                            any_war_near = true;
                            break;
                        }
                        const uint16_t pown = nav_primary_owner[ni];
                        if (pown > 0 && pown != static_cast<uint16_t>(cid) && are_at_war(cid, static_cast<int32_t>(pown))) {
                            any_war_near = true;
                            break;
                        }
                    }
                }
                if (!any_war_near) continue;
            }

            // Symmetric nearest-first capture selection (eliminates NW top-left scan bias & stall when pushing South/East!)
            struct CapCand { uint32_t idx; int d2; };
            CapCand cands[64];
            int cand_n = 0;
            const int y0 = std::max(0, uy - rad_i);
            const int y1 = std::min(grid_h - 1, uy + rad_i);
            const int x0 = std::max(0, ux - rad_i);
            const int x1 = std::min(grid_w - 1, ux + rad_i);
            for (int ny = y0; ny <= y1 && cand_n < 64; ++ny) {
                const int dy = ny - uy;
                const int dy2 = dy * dy;
                const size_t row_off = static_cast<size_t>(ny) * static_cast<size_t>(grid_w);
                for (int nx = x0; nx <= x1; ++nx) {
                    const int dx = nx - ux;
                    const int d2i = dx * dx + dy2;
                    if (d2i > rad_i2) continue;
                    const uint32_t idx = static_cast<uint32_t>(row_off + static_cast<size_t>(nx));
                    const uint16_t own = cell_owner[idx];
                    if (own > 0 && own != static_cast<uint16_t>(cid) &&
                        are_at_war(cid, own) && (d2i <= 9 || is_border_cell_adjacent_to(idx, cid))) {
                        cands[cand_n++] = {idx, d2i};
                        if (cand_n >= 64) break;
                    }
                }
            }
            if (cand_n > 1) {
                std::sort(cands, cands + cand_n, [](const CapCand &a, const CapCand &b) {
                    return a.d2 < b.d2;
                });
            }
            const int apply_n = std::min(cand_n, 16);
            for (int ci = 0; ci < apply_n; ++ci) {
                apply_frontline_progress(cands[ci].idx, cid);
            }
        }
    }

    // Part C: Active Combat Aviation suppression & uncontested frontier/weak-node neutralization!
    if (sim_tick % 2 == 0) {
        const int air_rad = std::clamp(static_cast<int>(std::round(11.0f * sc)), 6, 28);
        const int air_rad2 = air_rad * air_rad;
        for (const UnitData &u : uvec) {
            if (u.domain != 1 || u.hp <= 0.0f || u.garrison_base_id > 0 || u.air_ammo <= 5.0f) continue;
            if (u.air_mission == static_cast<uint8_t>(AirMission::STANDBY) ||
                u.air_mission == static_cast<uint8_t>(AirMission::RTB)) continue;
            const CountryData *cp = get_country_ptr(u.country_id);
            if (!cp || cp->wars_with.empty()) continue;

            const int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            const int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
            int touched = 0;
            const int y0 = std::max(0, uy - air_rad);
            const int y1 = std::min(grid_h - 1, uy + air_rad);
            const int x0 = std::max(0, ux - air_rad);
            const int x1 = std::min(grid_w - 1, ux + air_rad);
            for (int ny = y0; ny <= y1 && touched < 8; ++ny) {
                const int dy = ny - uy;
                const size_t row_off = static_cast<size_t>(ny) * static_cast<size_t>(grid_w);
                for (int nx = x0; nx <= x1; ++nx) {
                    const int dx = nx - ux;
                    if (dx * dx + dy * dy > air_rad2) continue;
                    const uint32_t idx = static_cast<uint32_t>(row_off + static_cast<size_t>(nx));
                    const uint16_t own = cell_owner[idx];
                    if (own > 0 && own != static_cast<uint16_t>(u.country_id) &&
                        are_at_war(u.country_id, own) && get_cell_bunker(idx) <= 1 &&
                        is_border_cell_adjacent_to(idx, u.country_id)) {
                        apply_frontline_progress(idx, u.country_id);
                        if (++touched >= 8) break;
                    }
                }
            }
        }
    }

    // Part D: Periodic cleanup & decay of stale/abandoned active_captures (prevents permanent stuck capture hatching!)
    if ((sim_tick % 18ULL) == 0ULL && !active_captures.empty()) {
        for (auto it = active_captures.begin(); it != active_captures.end(); ) {
            const uint32_t idx = it->first;
            const uint16_t own = (idx < cell_owner.size()) ? cell_owner[idx] : 0u;
            const uint16_t cap_c = it->second.capturer;
            if (own == 0u || own == cap_c || !are_at_war(static_cast<int32_t>(cap_c), static_cast<int32_t>(own))) {
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
                mark_cell_dirty(idx);
                it = active_captures.erase(it);
            } else if (it->second.progress <= 14u) {
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
                mark_cell_dirty(idx);
                it = active_captures.erase(it);
            } else {
                it->second.progress = static_cast<uint8_t>(it->second.progress - 12u);
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = it->second.progress;
                mark_cell_dirty(idx);
                ++it;
            }
        }
    }

    if (any_city_flipped) {
        recompute_country_aggregates();
    }
    if (human_captured_this_tick) {
        push_event("sector_capture", "", human_cap_x, human_cap_y, human_country_id);
    }
    if (any_flipped) {
        supply_dirty = true;
    }
}

void PixelWarSim::step_fallout_and_colonies() {
    const uint16_t decay_step = (sandbox.enabled && sandbox.fallout_mode == 2) ? 65535u
                              : ((sandbox.enabled && sandbox.fallout_mode == 1) ? 5u : 1u);
    if (sim_tick % 10 == 0 && !active_fallout.empty()) {
        for (auto it = active_fallout.begin(); it != active_fallout.end();) {
            uint32_t idx = it->first;
            if (it->second <= decay_step) {
                if (idx < cell_flags.size()) {
                    set_cell_fallout(idx, false);
                    if (idx < cell_fallout_lvl.size()) cell_fallout_lvl[idx] = 0u;
                    mark_cell_dirty(idx);
                }
                it = active_fallout.erase(it);
            } else {
                it->second = static_cast<uint16_t>(it->second - decay_step);
                uint8_t new_lvl = fallout_ticks_to_level(it->second);
                if (idx < cell_fallout_lvl.size() && cell_fallout_lvl[idx] != new_lvl) {
                    cell_fallout_lvl[idx] = new_lvl;
                    // Only re-upload chunk when quantized 4-bit visual intensity actually drops!
                    mark_cell_dirty(idx);
                }
                ++it;
            }
        }
        for (size_t i = 0; i < fallout_zones.size();) {
            if (fallout_zones[i].ticks_left <= decay_step) {
                fallout_zones[i] = fallout_zones.back();
                fallout_zones.pop_back();
            } else {
                fallout_zones[i].ticks_left = static_cast<uint16_t>(fallout_zones[i].ticks_left - decay_step);
                ++i;
            }
        }
    }
    if (sim_tick % 60 == 0) {
        for (auto &ckv : countries) {
            CountryData &c = ckv.second;
            if (!c.alive || c.overlord_id <= 0) continue;
            c.rebellion_risk = std::clamp(c.rebellion_risk + (c.happiness < 55.0 ? 2.5 : 0.6), 0.0, 100.0);
            if (c.rebellion_risk >= 95.0) {
                int32_t old_ov = c.overlord_id;
                c.overlord_id = 0;
                c.rebellion_risk = 0.0;
                declare_war_internal(c.id, old_ov, false, "conquest");
                push_event("rebellion",
                           "Восстание в колонии: " + c.name + " " +
                           ru_verb(c.name, "объявил", "объявила", "объявило", "объявили") + " независимость",
                           c.cap_x, c.cap_y, c.id, old_ov);
            }
        }
    }
}

void PixelWarSim::set_perf_profiling(bool enabled) {
    perf_profiling_enabled = enabled;
    if (enabled) perf_acc.reset();
}

Dictionary PixelWarSim::get_perf_breakdown() const {
    Dictionary d;
    double n = static_cast<double>(std::max<uint64_t>(1, perf_acc.ticks));
    auto put = [&](const char *k, double sum_v, double max_v) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.3f/%.3f", sum_v / n, max_v);
        d[k] = String(buf);
    };
    d["ticks"] = static_cast<int64_t>(perf_acc.ticks);
    put("calendar_eco", perf_acc.sum_calendar_eco, perf_acc.max_calendar_eco);
    put("research_nukes", perf_acc.sum_research_nukes, perf_acc.max_research_nukes);
    put("ai_brains", perf_acc.sum_ai_brains, perf_acc.max_ai_brains);
    put("spawn_queue", perf_acc.sum_spawn_queue, perf_acc.max_spawn_queue);
    put("nav_flush", perf_acc.sum_nav_flush, perf_acc.max_nav_flush);
    put("spatial_build", perf_acc.sum_spatial_build, perf_acc.max_spatial_build);
    put("combat_fire", perf_acc.sum_combat_fire, perf_acc.max_combat_fire);
    put("deaths_rec", perf_acc.sum_deaths_recovery, perf_acc.max_deaths_recovery);
    put("repath", perf_acc.sum_repath, perf_acc.max_repath);
    put("move_sep", perf_acc.sum_move_sep, perf_acc.max_move_sep);
    put("lasso_cap", perf_acc.sum_lasso_capture, perf_acc.max_lasso_capture);
    put("cap_fallout", perf_acc.sum_cap_fallout, perf_acc.max_cap_fallout);
    put("supply_nbr", perf_acc.sum_supply_neighbors, perf_acc.max_supply_neighbors);
    return d;
}

void PixelWarSim::step_tick() {
    if (!initialized) return;
    sim_tick++;
    {
        using namespace std::chrono;
        const uint64_t now_ms = static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
        host_last_step_ms = now_ms;
        if (host_tps_anchor_ms == 0ULL) {
            host_tps_anchor_ms = now_ms;
            host_tps_anchor_tick = sim_tick;
        } else if (now_ms >= host_tps_anchor_ms + 250ULL) {
            const double dt_s = static_cast<double>(now_ms - host_tps_anchor_ms) / 1000.0;
            const double inst_tps = static_cast<double>(sim_tick - host_tps_anchor_tick) / std::max(0.05, dt_s);
            host_effective_tps = static_cast<float>(std::clamp(host_effective_tps * 0.55 + inst_tps * 0.45, 0.0, 180.0));
            host_tps_anchor_ms = now_ms;
            host_tps_anchor_tick = sim_tick;
        }
    }
    auto capture_prev_unit_pos = [&]() {
        for (UnitData &u : units.dense()) {
            u.prev_tick_x = u.x;
            u.prev_tick_y = u.y;
        }
    };
    auto update_unit_velocities = [&]() {
        for (UnitData &u : units.dense()) {
            const float dx = u.x - u.prev_tick_x;
            const float dy = u.y - u.prev_tick_y;
            if (dx * dx + dy * dy <= 64.0f) {
                u.vel_x = dx;
                u.vel_y = dy;
            } else {
                u.vel_x = 0.0f;
                u.vel_y = 0.0f;
            }
        }
        render_kinematics_version++;
    };
    if (!perf_profiling_enabled) {
        // Deterministic 8-Stage Fixed-Tick Pipeline:
        step_calendar();
        step_economy_and_demographics();
        step_research_and_nukes();
        step_nuclear_missiles();
        step_ai_brains();
        step_spawn_release_queue();
        capture_prev_unit_pos();
        step_maritime_trade_and_naval();
        step_units_and_combat();
        update_unit_velocities();
        step_lasso_capture();
        step_capitulations();
        step_fallout_and_colonies();
        if (supply_dirty && sim_tick % 72 == 5) {
            recompute_supply_encirclements();
            supply_dirty = false;
        }
        if (neighbors_dirty) {
            rebuild_country_neighbors();
        }
        return;
    }
    using Clk = std::chrono::steady_clock;
    auto ms_diff = [](Clk::time_point a, Clk::time_point b) -> double {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    perf_acc.ticks++;
    auto t0 = Clk::now();
    step_calendar();
    step_economy_and_demographics();
    auto t1 = Clk::now();
    PerfAccum::add(perf_acc.sum_calendar_eco, perf_acc.max_calendar_eco, ms_diff(t0, t1));

    step_research_and_nukes();
    step_nuclear_missiles();
    auto t2 = Clk::now();
    PerfAccum::add(perf_acc.sum_research_nukes, perf_acc.max_research_nukes, ms_diff(t1, t2));

    step_ai_brains();
    auto t3 = Clk::now();
    PerfAccum::add(perf_acc.sum_ai_brains, perf_acc.max_ai_brains, ms_diff(t2, t3));

    step_spawn_release_queue();
    capture_prev_unit_pos();
    step_maritime_trade_and_naval();
    auto t4 = Clk::now();
    PerfAccum::add(perf_acc.sum_spawn_queue, perf_acc.max_spawn_queue, ms_diff(t3, t4));

    step_units_and_combat();
    update_unit_velocities();
    auto t5 = Clk::now();
    // move_sep is recorded at the end of step_units_and_combat()

    step_lasso_capture();
    auto t6 = Clk::now();
    PerfAccum::add(perf_acc.sum_lasso_capture, perf_acc.max_lasso_capture, ms_diff(t5, t6));

    step_capitulations();
    step_fallout_and_colonies();
    auto t7 = Clk::now();
    PerfAccum::add(perf_acc.sum_cap_fallout, perf_acc.max_cap_fallout, ms_diff(t6, t7));

    if (supply_dirty && sim_tick % 72 == 5) {
        recompute_supply_encirclements();
        supply_dirty = false;
    }
    if (neighbors_dirty) {
        rebuild_country_neighbors();
    }
    auto t8 = Clk::now();
    PerfAccum::add(perf_acc.sum_supply_neighbors, perf_acc.max_supply_neighbors, ms_diff(t7, t8));
}

// ======================= CHUNKED & FULL GPU RENDER EXPORTS =======================

Rect2i PixelWarSim::get_chunk_rect(int32_t cx, int32_t cy) const {
    cx = std::clamp(cx, 0, std::max(0, chunk_cols - 1));
    cy = std::clamp(cy, 0, std::max(0, chunk_rows - 1));
    int32_t x0 = chunk_x0(cx);
    int32_t y0 = chunk_y0(cy);
    return Rect2i(x0, y0, chunk_x1(cx) - x0, chunk_y1(cy) - y0);
}

PackedInt32Array PixelWarSim::pop_dirty_chunks() {
    PackedInt32Array out;
    map_dirty = false;
    for (size_t w = 0; w < dirty_chunk_mask.size(); ++w) {
        uint64_t m = dirty_chunk_mask[w];
        dirty_chunk_mask[w] = 0ULL;
        if (m == 0ULL) continue;
        int32_t base = static_cast<int32_t>(w * 64);
        for (int32_t b = 0; b < 64 && (base + b) < chunk_count; ++b) {
            if ((m & (1ULL << static_cast<uint32_t>(b))) != 0ULL) out.append(base + b);
        }
    }
    return out;
}

PackedInt32Array PixelWarSim::pop_dirty_region_chunks() {
    PackedInt32Array out;
    regions_dirty = false;
    for (size_t w = 0; w < dirty_region_chunk_mask.size(); ++w) {
        uint64_t m = dirty_region_chunk_mask[w];
        dirty_region_chunk_mask[w] = 0ULL;
        if (m == 0ULL) continue;
        int32_t base = static_cast<int32_t>(w * 64);
        for (int32_t b = 0; b < 64 && (base + b) < chunk_count; ++b) {
            if ((m & (1ULL << static_cast<uint32_t>(b))) != 0ULL) out.append(base + b);
        }
    }
    return out;
}

PackedByteArray PixelWarSim::get_ownership_chunk_rgba8(int32_t cx, int32_t cy) const {
    cx = std::clamp(cx, 0, std::max(0, chunk_cols - 1));
    cy = std::clamp(cy, 0, std::max(0, chunk_rows - 1));
    const int32_t x0 = chunk_x0(cx);
    const int32_t x1 = chunk_x1(cx);
    const int32_t y0 = chunk_y0(cy);
    const int32_t y1 = chunk_y1(cy);
    const int32_t tw = (x1 - x0) + 2; // 1px apron on every side (wrapping horizontally across 180 deg seam!)
    const int32_t th = (y1 - y0) + 2;

    PackedByteArray out;
    out.resize(static_cast<int64_t>(tw) * static_cast<int64_t>(th) * 4);
    uint8_t *p = out.ptrw();
    const uint16_t *own_ptr = cell_owner.data();
    const uint8_t *flg_ptr = cell_flags.data();
    const uint8_t *cap_ptr = (cell_capture_prog.size() == cell_owner.size()) ? cell_capture_prog.data() : nullptr;
    const uint8_t *flvl_ptr = (cell_fallout_lvl.size() == cell_owner.size()) ? cell_fallout_lvl.data() : nullptr;

    for (int32_t ty = 0; ty < th; ++ty) {
        int32_t gy = std::clamp(y0 + ty - 1, 0, grid_h - 1);
        const size_t grow = static_cast<size_t>(gy) * static_cast<size_t>(grid_w);
        size_t o = static_cast<size_t>(ty) * static_cast<size_t>(tw) * 4;
        for (int32_t tx = 0; tx < tw; ++tx) {
            int32_t gx = wrap_ix(x0 + tx - 1);
            size_t idx = grow + static_cast<size_t>(gx);
            uint16_t cid = own_ptr[idx];
            uint8_t cf = flg_ptr[idx];
            uint8_t sflags = 0;
            if ((cf & 0x07u) != 0u) sflags |= 1u;
            if ((cf & 0x38u) != 0u) sflags |= 2u;
            if ((cf & 0x80u) != 0u) {
                sflags |= 4u;
                uint8_t flv = flvl_ptr ? (flvl_ptr[idx] & 0x0Fu) : 8u;
                if (flv == 0u) flv = 1u;
                sflags |= static_cast<uint8_t>(flv << 4);
            }
            if (cid > 0 && (cf & 0x40u) == 0u) sflags |= 8u;

            p[o + 0] = static_cast<uint8_t>(cid & 0xFFu);
            p[o + 1] = static_cast<uint8_t>((cid >> 8) & 0xFFu);
            p[o + 2] = cap_ptr ? cap_ptr[idx] : 0u;
            p[o + 3] = sflags;
            o += 4;
        }
    }
    return out;
}

PackedByteArray PixelWarSim::get_regions_chunk_rg8(int32_t cx, int32_t cy) const {
    cx = std::clamp(cx, 0, std::max(0, chunk_cols - 1));
    cy = std::clamp(cy, 0, std::max(0, chunk_rows - 1));
    const int32_t x0 = chunk_x0(cx);
    const int32_t x1 = chunk_x1(cx);
    const int32_t y0 = chunk_y0(cy);
    const int32_t y1 = chunk_y1(cy);
    const int32_t tw = (x1 - x0) + 2;
    const int32_t th = (y1 - y0) + 2;

    PackedByteArray out;
    out.resize(static_cast<int64_t>(tw) * static_cast<int64_t>(th) * 2);
    uint8_t *p = out.ptrw();

    for (int32_t ty = 0; ty < th; ++ty) {
        int32_t gy = std::clamp(y0 + ty - 1, 0, grid_h - 1);
        const size_t grow = static_cast<size_t>(gy) * static_cast<size_t>(grid_w);
        size_t o = static_cast<size_t>(ty) * static_cast<size_t>(tw) * 2;
        for (int32_t tx = 0; tx < tw; ++tx) {
            int32_t gx = wrap_ix(x0 + tx - 1);
            uint16_t rid = cell_region[grow + static_cast<size_t>(gx)];
            p[o + 0] = static_cast<uint8_t>(rid & 0xFFu);
            p[o + 1] = static_cast<uint8_t>((rid >> 8) & 0xFFu);
            o += 2;
        }
    }
    return out;
}

PackedByteArray PixelWarSim::get_ownership_rgba8() const {
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    PackedByteArray out;
    out.resize(static_cast<int64_t>(total * 4));
    uint8_t *p = out.ptrw();
    const uint8_t *cap_ptr = (cell_capture_prog.size() == total) ? cell_capture_prog.data() : nullptr;
    const uint8_t *flvl_ptr = (cell_fallout_lvl.size() == total) ? cell_fallout_lvl.data() : nullptr;
    for (size_t i = 0; i < total; ++i) {
        uint16_t cid = cell_owner[i];
        uint8_t cf = cell_flags[i];
        uint8_t flags = 0;
        if ((cf & 0x07u) != 0u) flags |= 1u;
        if ((cf & 0x38u) != 0u) flags |= 2u;
        if ((cf & 0x80u) != 0u) {
            flags |= 4u;
            uint8_t flv = flvl_ptr ? (flvl_ptr[i] & 0x0Fu) : 8u;
            if (flv == 0u) flv = 1u;
            flags |= static_cast<uint8_t>(flv << 4);
        }
        if (cid > 0 && (cf & 0x40u) == 0u) flags |= 8u;
        size_t o = i * 4;
        p[o + 0] = static_cast<uint8_t>(cid & 0xFFu);
        p[o + 1] = static_cast<uint8_t>((cid >> 8) & 0xFFu);
        p[o + 2] = cap_ptr ? cap_ptr[i] : 0u;
        p[o + 3] = flags;
    }
    return out;
}

PackedByteArray PixelWarSim::get_regions_rgba8() const {
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    PackedByteArray out;
    out.resize(static_cast<int64_t>(total * 4));
    uint8_t *p = out.ptrw();
    for (size_t i = 0; i < total; ++i) {
        uint16_t rid = cell_region[i];
        size_t o = i * 4;
        p[o + 0] = static_cast<uint8_t>(rid & 0xFFu);
        p[o + 1] = static_cast<uint8_t>((rid >> 8) & 0xFFu);
        p[o + 2] = cell_terrain[i];
        p[o + 3] = 255;
    }
    return out;
}

PackedByteArray PixelWarSim::get_regions_rg8() const {
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    PackedByteArray out;
    out.resize(static_cast<int64_t>(total * 2));
    uint8_t *p = out.ptrw();
    for (size_t i = 0; i < total; ++i) {
        uint16_t rid = cell_region[i];
        size_t o = i * 2;
        p[o + 0] = static_cast<uint8_t>(rid & 0xFFu);
        p[o + 1] = static_cast<uint8_t>((rid >> 8) & 0xFFu);
    }
    return out;
}

PackedByteArray PixelWarSim::get_country_palette_rgba8() const {
    PackedByteArray out;
    out.resize(256 * 2 * 4);
    uint8_t *p = out.ptrw();
    std::memset(p, 0, static_cast<size_t>(out.size()));
    for (const auto &kv : countries) {
        int32_t id = kv.first;
        if (id <= 0 || id >= 512) continue;
        size_t o = static_cast<size_t>(id) * 4;
        uint32_t rgb = kv.second.color_rgb;
        p[o + 0] = static_cast<uint8_t>((rgb >> 16) & 0xFFu);
        p[o + 1] = static_cast<uint8_t>((rgb >> 8) & 0xFFu);
        p[o + 2] = static_cast<uint8_t>(rgb & 0xFFu);
        uint8_t rel = 255;
        if (id == human_country_id) rel = 230;
        else if (are_at_war(human_country_id, id)) rel = 128;
        else if (are_allies(human_country_id, id)) rel = 200;
        p[o + 3] = rel;
    }
    return out;
}

bool PixelWarSim::consume_map_dirty() {
    bool d = map_dirty;
    map_dirty = false;
    return d;
}

bool PixelWarSim::consume_regions_dirty() {
    bool d = regions_dirty;
    regions_dirty = false;
    return d;
}

bool PixelWarSim::consume_palette_dirty() {
    bool d = palette_dirty;
    palette_dirty = false;
    return d;
}

// ======================= UI QUERIES =======================

int32_t PixelWarSim::get_country_at_cell(int32_t x, int32_t y) const {
    if (grid_w <= 0 || y < 0 || y >= grid_h) return 0;
    x = wrap_ix(x);
    return static_cast<int32_t>(cell_owner[static_cast<size_t>(y) * grid_w + static_cast<size_t>(x)]);
}

int32_t PixelWarSim::get_region_at_cell(int32_t x, int32_t y) const {
    if (grid_w <= 0 || y < 0 || y >= grid_h) return 0;
    x = wrap_ix(x);
    return static_cast<int32_t>(cell_region[static_cast<size_t>(y) * grid_w + static_cast<size_t>(x)]);
}

Dictionary PixelWarSim::get_world_summary() const {
    Dictionary d;
    char date_buf[32];
    std::snprintf(date_buf, sizeof(date_buf), "%02d.%02d.%04d", game_day, game_month, game_year);
    int64_t world_pop = 0;
    int alive_cnt = 0;
    int war_pairs = 0;
    for (const auto &kv : countries) {
        if (kv.second.alive) {
            alive_cnt++;
            world_pop += kv.second.total_population;
            war_pairs += static_cast<int>(kv.second.wars_with.size());
        }
    }
    d["date"] = String::utf8(date_buf);
    d["tick"] = static_cast<int64_t>(sim_tick);
    d["difficulty"] = difficulty;
    d["alive_countries"] = alive_cnt;
    d["world_population"] = world_pop;
    d["active_wars"] = war_pairs / 2;
    d["unit_count"] = static_cast<int>(units.size());
    return d;
}

Dictionary PixelWarSim::get_country_info(int32_t country_id) const {
    Dictionary d;
    auto it = countries.find(country_id);
    if (it == countries.end()) return d;
    const CountryData &c = it->second;

    int64_t army_pers = compute_active_army_personnel(country_id);
    int32_t u_cnt = count_country_units(country_id);
    int64_t civ_pop = std::max<int64_t>(0, c.total_population - c.manpower - army_pers);
    double mob_pct = (static_cast<double>(c.manpower + army_pers + c.pending_mobilization) /
                      std::max<double>(1.0, static_cast<double>(c.total_population))) * 100.0;
    double fac_pen = std::clamp(std::max(0.0, (mob_pct - 3.0) * 1.72), 0.0, 38.0);

    d["id"] = c.id;
    d["iso"] = String::utf8(c.iso_code.c_str());
    d["name"] = String::utf8(c.name.c_str());
    d["capital"] = String::utf8(c.capital_name.c_str());
    d["leader"] = String::utf8(c.leader_name.c_str());
    d["currency_name"] = String::utf8(c.currency_name.c_str());
    d["currency_code"] = String::utf8(c.currency_code.c_str());
    d["bonus"] = String::utf8(c.bonus_text.c_str());
    d["continent"] = String::utf8(c.continent.c_str());
    d["color"] = String::utf8(color_to_hex(c.color_rgb).c_str());
    d["flag_layout"] = String::utf8(c.flag_layout.c_str());
    d["flag_c1"] = String::utf8(color_to_hex(c.flag_c1).c_str());
    d["flag_c2"] = String::utf8(color_to_hex(c.flag_c2).c_str());
    d["flag_c3"] = String::utf8(color_to_hex(c.flag_c3).c_str());
    d["flag_emblem"] = String::utf8(c.flag_emblem.c_str());
    d["government"] = String::utf8(c.government.c_str());
    d["conscription_law"] = c.conscription_law;
    d["tax_law"] = c.tax_law;
    d["is_ai"] = c.is_ai;
    d["ai_archetype"] = String::utf8(c.ai_archetype.c_str());
    d["alive"] = c.alive;
    d["treasury"] = c.treasury;
    d["daily_income"] = c.daily_income;
    d["political_power"] = c.political_power;
    d["gdp"] = c.gdp_billions;
    d["stability"] = c.stability;
    d["happiness"] = c.happiness;
    d["population"] = c.total_population;
    d["civilian_population"] = civ_pop;
    d["manpower"] = c.manpower;
    int32_t sup_limit = compute_country_supply_limit(country_id);
    int32_t mil_total = compute_country_mil_factories(country_id);
    double oil_need_d = 0.0;
    double army_upk = compute_country_army_upkeep(country_id, &oil_need_d);
    double over_pen = (u_cnt > sup_limit) ? (static_cast<double>(u_cnt - sup_limit) / static_cast<double>(std::max(1, sup_limit)) * 100.0) : 0.0;
    int32_t prod_cnt = 0;
    for (const auto &po : unit_production_queue) {
        if (po.country_id == country_id) prod_cnt++;
    }
    d["army_personnel"] = army_pers;
    d["unit_count"] = u_cnt;
    d["supply_limit"] = sup_limit;
    d["mil_factories_total"] = mil_total;
    d["army_upkeep_daily"] = std::round(army_upk * 10.0) / 10.0;
    d["army_oil_daily"] = std::round(oil_need_d * 10.0) / 10.0;
    d["over_supply_penalty_pct"] = std::round(over_pen * 10.0) / 10.0;
    d["unit_prod_count"] = prod_cnt;
    d["unit_prod_cap"] = std::clamp(std::max(2, mil_total / 3 + 2), 2, 18);
    d["pending_mobilization"] = c.pending_mobilization;
    d["mobilization_days_left"] = c.mobilization_days_left;
    d["mobilization_ratio_pct"] = std::round(mob_pct * 100.0) / 100.0;
    d["mobilization_factory_penalty_pct"] = std::round(fac_pen * 10.0) / 10.0;
    d["housing_capacity"] = c.housing_capacity;
    d["oil"] = c.res_oil;
    d["steel"] = c.res_steel;
    d["tungsten"] = c.res_tungsten;
    d["uranium"] = c.res_uranium;
    d["enriched_uranium"] = c.res_enriched_uranium;
    d["food"] = c.res_food;
    d["power"] = c.res_power;
    d["nukes_tactical"] = c.nukes_tactical;
    d["nukes_strategic"] = c.nukes_strategic;
    d["can_nuke_tactical"] = has_tech(c, "nuc_warheads");
    d["can_nuke_strategic"] = has_tech(c, "nuc_icbm");
    d["active_research"] = String::utf8(c.active_research_id.c_str());
    d["active_research_by"] = String::utf8(c.active_research_by.c_str());
    d["research_progress"] = c.research_progress;
    double req_cost = 100.0;
    if (!c.active_research_id.empty() && tech_index.count(c.active_research_id)) {
        req_cost = tech_catalog[tech_index.at(c.active_research_id)].cost;
    }
    d["research_cost"] = req_cost;
    d["alliance_id"] = c.alliance_id;
    d["alliance_name"] = (c.alliance_id > 0 && alliances.count(c.alliance_id))
                             ? String::utf8(alliances.at(c.alliance_id).name.c_str())
                             : String("");
    d["overlord_id"] = c.overlord_id;
    d["overlord_name"] = (c.overlord_id > 0 && countries.count(c.overlord_id))
                             ? String::utf8(countries.at(c.overlord_id).name.c_str())
                             : String("");
    d["autonomy"] = c.autonomy;
    d["rebellion_risk"] = c.rebellion_risk;
    d["cap_x"] = c.cap_x;
    d["cap_y"] = c.cap_y;
    d["label_x"] = c.label_x;
    d["label_y"] = c.label_y;
    d["label_span"] = c.label_span;
    d["area_px"] = static_cast<int64_t>(c.area_px);
    d["current_cells"] = static_cast<int64_t>(c.current_cells);
    d["at_war_with_player"] = are_at_war(human_country_id, c.id);
    d["ally_with_player"] = are_allies(human_country_id, c.id);
    d["has_mil_access_with_player"] = has_military_access(human_country_id, c.id);
    d["is_neighbor_of_player"] = are_neighbors(human_country_id, c.id);
    d["relations_with_player"] = std::round(get_relations_internal(human_country_id, c.id));
    d["is_great_power"] = is_great_power(c);
    d["capital_occupied_by"] = c.capital_occupied_by;
    d["aggression_infamy"] = std::round(c.aggression_infamy);
    d["un_sanctions_days"] = c.un_sanctions_days;
    d["npt_isolation_days"] = c.npt_isolation_days;
    d["nato_sanctions_days"] = c.nato_sanctions_days;
    d["csto_exercise_bonus_days"] = c.csto_exercise_bonus_days;
    d["lend_lease_received_count"] = c.lend_lease_received_count;
    d["maritime_trade_income"] = std::round(c.cached_maritime_trade_income * 10.0) / 10.0;
    d["active_trade_routes"] = c.cached_active_trade_routes;
    int64_t al_days = 0;
    if (countries.count(human_country_id) && c.alliance_id > 0 &&
        c.alliance_id == countries.at(human_country_id).alliance_id) {
        uint64_t jt = std::max(c.alliance_joined_tick, countries.at(human_country_id).alliance_joined_tick);
        al_days = static_cast<int64_t>((sim_tick >= jt ? (sim_tick - jt) : 0) / 12);
    }
    d["alliance_days_with_player"] = al_days;
    d["expeditionary_sent_count"] = count_expeditionary_units(human_country_id, c.id);
    Array joinable_enemies;
    if (are_allies(human_country_id, c.id)) {
        for (int32_t ew : c.wars_with) {
            if (ew != human_country_id && !are_at_war(human_country_id, ew) && !are_allies(human_country_id, ew)) {
                if (const CountryData *ecp = get_country_ptr(ew)) {
                    if (ecp->alive) joinable_enemies.append(String::utf8(ecp->name.c_str()));
                }
            }
        }
    }
    d["can_join_ally_war"] = !joinable_enemies.is_empty();
    d["ally_joinable_enemies"] = joinable_enemies;

    Array wars;
    Array war_details;
    for (int32_t w : c.wars_with) {
        wars.append(w);
        if (countries.count(w)) {
            Dictionary wd;
            wd["id"] = w;
            wd["name"] = String::utf8(countries.at(w).name.c_str());
            auto git = c.war_goals.find(w);
            std::string g = (git != c.war_goals.end()) ? git->second : "conquest";
            wd["goal"] = String::utf8(g.c_str());
            wd["goal_ru"] = String::utf8(war_goal_to_ru(g).c_str());
            war_details.append(wd);
        }
    }
    d["wars"] = wars;
    d["war_details"] = war_details;

    Array allies_arr;
    if (c.alliance_id > 0 && alliances.count(c.alliance_id)) {
        for (int32_t m : alliances.at(c.alliance_id).members) {
            if (m != c.id && countries.count(m) && countries.at(m).alive) {
                Dictionary ad;
                ad["id"] = m;
                ad["name"] = String::utf8(countries.at(m).name.c_str());
                allies_arr.append(ad);
            }
        }
    }
    d["allies"] = allies_arr;

    Array colonies;
    for (const auto &okv : countries) {
        if (okv.second.alive && okv.second.overlord_id == c.id) {
            Dictionary cd;
            cd["id"] = okv.first;
            cd["name"] = String::utf8(okv.second.name.c_str());
            cd["autonomy"] = okv.second.autonomy;
            cd["rebellion_risk"] = okv.second.rebellion_risk;
            cd["population"] = okv.second.total_population;
            colonies.append(cd);
        }
    }
    d["colonies"] = colonies;

    Array variants;
    for (const auto &v : c.custom_variants) {
        Dictionary vd;
        vd["base_type"] = String::utf8(v.base_type.c_str());
        vd["name"] = String::utf8(v.name.c_str());
        vd["atk_mult"] = v.atk_mult;
        vd["def_mult"] = v.def_mult;
        vd["spd_mult"] = v.spd_mult;
        variants.append(vd);
    }
    d["custom_variants"] = variants;

    int total_housing_b = 0, total_civ = 0, total_mil = 0, total_bunk = 0, total_aa = 0, total_shelters = 0, total_silos = 0;
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id == c.id) {
            total_housing_b += rkv.second.housing_districts;
            total_civ += rkv.second.civ_factories;
            total_mil += rkv.second.mil_factories;
            total_bunk += rkv.second.bunkers;
            total_aa += rkv.second.aa_batteries;
            total_shelters += rkv.second.shelters;
            total_silos += rkv.second.nuclear_silos;
        }
    }
    d["total_housing_districts"] = total_housing_b;
    d["total_civ_factories"] = total_civ;
    d["total_mil_factories"] = total_mil;
    d["total_bunkers"] = total_bunk;
    d["total_aa"] = total_aa;
    d["total_shelters"] = total_shelters;
    d["total_silos"] = total_silos;
    return d;
}

Array PixelWarSim::get_all_countries_summary() const {
    std::unordered_map<int32_t, int32_t> ucnt;
    for (const UnitData &u : units.dense()) ucnt[u.country_id]++;

    Array arr;
    for (const auto &kv : countries) {
        const auto &c = kv.second;
        if (!c.alive) continue;
        Dictionary d;
        d["id"] = c.id;
        d["iso"] = String::utf8(c.iso_code.c_str());
        d["name"] = String::utf8(c.name.c_str());
        d["capital"] = String::utf8(c.capital_name.c_str());
        d["leader"] = String::utf8(c.leader_name.c_str());
        d["bonus"] = String::utf8(c.bonus_text.c_str());
        d["continent"] = String::utf8(c.continent.c_str());
        d["color"] = String::utf8(color_to_hex(c.color_rgb).c_str());
        d["population"] = c.total_population;
        d["gdp"] = c.gdp_billions;
        d["government"] = String::utf8(c.government.c_str());
        d["ai_archetype"] = String::utf8(c.ai_archetype.c_str());
        d["alliance_id"] = c.alliance_id;
        d["alliance_name"] = (c.alliance_id > 0 && alliances.count(c.alliance_id))
                                 ? String::utf8(alliances.at(c.alliance_id).name.c_str())
                                 : String("");
        d["overlord_id"] = c.overlord_id;
        d["at_war_with_player"] = are_at_war(human_country_id, c.id);
        d["ally_with_player"] = are_allies(human_country_id, c.id);
        d["is_human_controlled"] = is_human_controlled(c.id);
        bool can_join_aw = false;
        if (are_allies(human_country_id, c.id) && !c.wars_with.empty()) {
            for (int32_t eid : c.wars_with) {
                if (eid > 0 && eid != human_country_id && !are_at_war(human_country_id, eid) && !are_allies(human_country_id, eid)) {
                    const CountryData *ce = get_country_ptr(eid);
                    if (ce && ce->alive) { can_join_aw = true; break; }
                }
            }
        }
        d["can_join_ally_war"] = can_join_aw;
        d["war_count"] = static_cast<int32_t>(c.wars_with.size());
        d["unit_count"] = ucnt.count(c.id) ? ucnt.at(c.id) : 0;
        d["cap_x"] = c.cap_x;
        d["cap_y"] = c.cap_y;
        d["label_x"] = c.label_x;
        d["label_y"] = c.label_y;
        d["label_span"] = c.label_span;
        d["area_px"] = static_cast<int64_t>(c.area_px);
    d["current_cells"] = static_cast<int64_t>(c.current_cells);
        d["flag_layout"] = String::utf8(c.flag_layout.c_str());
        d["flag_c1"] = String::utf8(color_to_hex(c.flag_c1).c_str());
        d["flag_c2"] = String::utf8(color_to_hex(c.flag_c2).c_str());
        d["flag_c3"] = String::utf8(color_to_hex(c.flag_c3).c_str());
        d["flag_emblem"] = String::utf8(c.flag_emblem.c_str());
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarSim::get_region_info(int32_t region_id) const {
    Dictionary d;
    auto it = regions.find(region_id);
    if (it == regions.end()) return d;
    const RegionData &r = it->second;
    d["id"] = r.id;
    d["name"] = String::utf8(r.name.c_str());
    d["city"] = String::utf8(r.city_name.c_str());
    d["owner_id"] = r.owner_id;
    d["is_capital"] = r.is_capital;
    d["is_coastal"] = r.is_coastal;
    d["x"] = r.cx;
    d["y"] = r.cy;
    d["population"] = r.population;
    d["housing_capacity"] = r.housing_capacity;
    d["housing_districts"] = r.housing_districts;
    d["civ_factories"] = r.civ_factories;
    d["mil_factories"] = r.mil_factories;
    d["dockyards"] = r.dockyards;
    d["power_plants"] = r.power_plants;
    d["infrastructure"] = r.infrastructure;
    d["bunkers"] = r.bunkers;
    d["aa_batteries"] = r.aa_batteries;
    d["shelters"] = r.shelters;
    d["nuclear_silos"] = r.nuclear_silos;
    d["oil_wells"] = r.oil_wells;
    d["steel_mines"] = r.steel_mines;
    d["tungsten_mines"] = r.tungsten_mines;
    d["uranium_mines"] = r.uranium_mines;
    d["farms"] = r.farms;
    uint8_t flvl = 0u;
    if (!cell_fallout_lvl.empty()) {
        int gx = std::clamp(static_cast<int>(std::round(r.cx)), 0, grid_w - 1);
        int gy = std::clamp(static_cast<int>(std::round(r.cy)), 0, grid_h - 1);
        size_t gidx = static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx);
        if (gidx < cell_fallout_lvl.size()) flvl = cell_fallout_lvl[gidx];
    }
    d["fallout_level"] = static_cast<int32_t>(flvl);
    return d;
}

Array PixelWarSim::get_country_regions(int32_t country_id) const {
    Array arr;
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id == country_id) {
            arr.append(get_region_info(rkv.first));
        }
    }
    return arr;
}

Array PixelWarSim::get_all_regions_map_markers() const {
    Array arr;
    for (const auto &rkv : regions) {
        const auto &r = rkv.second;
        Dictionary d;
        d["id"] = r.id;
        d["name"] = String::utf8(r.name.c_str());
        d["city"] = String::utf8(r.city_name.c_str());
        d["owner_id"] = r.owner_id;
        d["is_capital"] = r.is_capital;
        d["x"] = r.cx;
        d["y"] = r.cy;
        d["population"] = r.population;
        d["bunkers"] = r.bunkers;
        d["aa_batteries"] = r.aa_batteries;
        d["nuclear_silos"] = r.nuclear_silos;
        d["housing_districts"] = r.housing_districts;
        d["civ_factories"] = r.civ_factories;
        d["mil_factories"] = r.mil_factories;
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_tech_tree_for_country(int32_t country_id) const {
    Array arr;
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return arr;
    const CountryData &c = cit->second;
    const double speed_per_day = compute_country_research_speed(c) * 2.0; // step runs twice per day (ticks % 6 == 3)

    auto effect_ru = [](const std::string &ek, double ev) -> std::string {
        int pct = static_cast<int>(std::lround(ev * 100.0));
        if (ek == "industry_output") return "Выпуск промышленности и добычи +" + std::to_string(pct) + "%";
        if (ek == "research_speed") return "Скорость науки +" + std::to_string(pct) + "%";
        if (ek == "unit_attack" || ek == "infantry_atk") return "Атака пехоты и войск +" + std::to_string(pct) + "%";
        if (ek == "unit_defense" || ek == "infantry_def") return "Оборона пехоты и войск +" + std::to_string(pct) + "%";
        if (ek == "unit_speed") return "Скорость марша +" + std::to_string(pct) + "%";
        if (ek == "armor_attack" || ek == "armor_atk") return "Огневая мощь бронетехники +" + std::to_string(pct) + "%";
        if (ek == "armor_def") return "Броня и стойкость танков +" + std::to_string(pct) + "%";
        if (ek == "air_attack" || ek == "air_atk") return "Ударная мощь авиации +" + std::to_string(pct) + "%";
        if (ek == "naval_attack") return "Боевая мощь флота +" + std::to_string(pct) + "%";
        if (ek == "bunker_def") return "Эффективность укреплений +" + std::to_string(pct) + "%";
        if (ek == "aa_intercept") return "Перехват ПВО/ПРО +" + std::to_string(pct) + "%";
        return "";
    };

    for (const auto &td : tech_catalog) {
        Dictionary d;
        bool done = has_tech(c, td.id);
        bool active = (c.active_research_id == td.id);
        int32_t q_idx = -1;
        for (size_t qi = 0; qi < c.research_queue.size(); ++qi) {
            if (c.research_queue[qi] == td.id) { q_idx = static_cast<int32_t>(qi); break; }
        }
        bool unlockable = !done;
        bool queue_allowed = !done && !active && (q_idx < 0) && (c.research_queue.size() < 4);
        Array prs;
        for (const auto &p : td.prereqs) {
            prs.append(String::utf8(p.c_str()));
            if (!has_tech(c, p)) {
                unlockable = false;
                bool in_act_or_q = (c.active_research_id == p) ||
                    (std::find(c.research_queue.begin(), c.research_queue.end(), p) != c.research_queue.end());
                if (!in_act_or_q) queue_allowed = false;
            }
        }
        double cur_prog = active ? c.research_progress : (done ? td.cost : 0.0);
        double rem_cost = std::max(0.0, td.cost - cur_prog);
        int32_t eta_days = done ? 0 : std::max(1, static_cast<int32_t>(std::ceil(rem_cost / std::max(0.5, speed_per_day))));
        int32_t total_days = std::max(1, static_cast<int32_t>(std::ceil(td.cost / std::max(0.5, speed_per_day))));

        Array unlocks;
        for (const auto &u : unit_catalog) {
            if (u.req_tech == td.id) {
                unlocks.append(String::utf8(("Юнит: " + u.name).c_str()));
            }
        }
        if (td.id == "nuc_enrichment") unlocks.append(String::utf8("Производство: Обогащение урана и плутония"));
        else if (td.id == "nuc_warheads") unlocks.append(String::utf8("Оружие: Тактические ядерные боеголовки"));
        else if (td.id == "nuc_icbm") unlocks.append(String::utf8("Здание/Оружие: Шахты МБР и стратегические ракеты"));
        std::string eff_s = effect_ru(td.effect_key, td.effect_val);
        if (!eff_s.empty()) unlocks.append(String::utf8(("Бонус: " + eff_s).c_str()));

        d["id"] = String::utf8(td.id.c_str());
        d["name"] = String::utf8(td.name.c_str());
        d["branch"] = String::utf8(td.branch.c_str());
        d["tier"] = td.tier;
        d["cost"] = td.cost;
        d["desc"] = String::utf8(td.desc.c_str());
        d["effect_key"] = String::utf8(td.effect_key.c_str());
        d["effect_val"] = td.effect_val;
        d["prereqs"] = prs;
        d["completed"] = done;
        d["active"] = active;
        d["queued_index"] = q_idx;
        d["queue_allowed"] = queue_allowed;
        d["progress"] = cur_prog;
        d["eta_days"] = eta_days;
        d["total_days_est"] = total_days;
        d["research_speed_per_day"] = speed_per_day;
        d["active_research_by"] = active ? String::utf8(c.active_research_by.c_str()) : String("");
        d["unlocks_ru"] = unlocks;
        d["unlockable"] = unlockable;
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_unit_catalog_for_country(int32_t country_id) const {
    Array arr;
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return arr;
    const CountryData &c = cit->second;
    int32_t my_mil_facs = compute_country_mil_factories(country_id);
    for (const auto &u : unit_catalog) {
        Dictionary d;
        auto mit = u.national_models.find(c.iso_code);
        int64_t eff_mp = u.cost_manpower;
        if (c.total_population < 50000) {
            eff_mp = std::min(u.cost_manpower, std::max<int64_t>(50, c.total_population / 10));
        }
        d["id"] = String::utf8(u.id.c_str());
        d["name"] = String::utf8(u.name.c_str());
        d["model_name"] = String::utf8((mit != u.national_models.end() ? mit->second : u.name).c_str());
        d["category"] = String::utf8(u.category.c_str());
        d["domain"] = u.domain;
        d["attack"] = u.attack;
        d["defense"] = u.defense;
        d["breakthrough"] = u.breakthrough;
        d["speed"] = u.speed;
        d["cost_treasury"] = u.cost_treasury;
        d["cost_steel"] = u.cost_steel;
        d["cost_oil"] = u.cost_oil;
        d["cost_tungsten"] = u.cost_tungsten;
        d["cost_manpower"] = eff_mp;
        d["req_mil_factories"] = u.req_mil_factories;
        d["mil_factories_have"] = my_mil_facs;
        d["build_days"] = u.build_days;
        d["daily_upkeep"] = u.daily_upkeep;
        d["daily_oil"] = u.daily_oil;
        d["req_tech"] = String::utf8(u.req_tech.c_str());
        d["unlocked"] = has_tech(c, u.req_tech);
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_alliances_list() const {
    Array arr;
    for (const auto &akv : alliances) {
        const auto &a = akv.second;
        if (a.members.empty()) continue;
        Dictionary d;
        d["id"] = a.id;
        d["name"] = String::utf8(a.name.c_str());
        d["emblem"] = String::utf8(a.emblem.c_str());
        d["color"] = String::utf8(a.color_hex.c_str());
        d["charter_type"] = String::utf8(a.charter_type.c_str());
        d["leader_id"] = a.leader_id;
        Array mems;
        for (int32_t m : a.members) {
            if (countries.count(m) && countries.at(m).alive) {
                Dictionary md;
                md["id"] = m;
                md["name"] = String::utf8(countries.at(m).name.c_str());
                mems.append(md);
            }
        }
        d["members"] = mems;
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_units_snapshot() const {
    Array arr;
    arr.resize(static_cast<int64_t>(units.size()));
    int64_t idx = 0;
    for (const UnitData &u : units.dense()) {
        arr[idx++] = make_unit_dict(u);
    }
    return arr;
}

Dictionary PixelWarSim::pop_combat_vfx_events() {
    Dictionary out;
    Array fires;
    for (const auto &fe : pending_fire_events) {
        Dictionary d;
        d["shooter_id"] = static_cast<int64_t>(fe.shooter_id);
        d["target_id"] = static_cast<int64_t>(fe.target_id);
        d["weapon_type"] = static_cast<int32_t>(fe.weapon_type);
        d["sx"] = fe.sx;
        d["sy"] = fe.sy;
        d["hx"] = fe.hx;
        d["hy"] = fe.hy;
        d["dmg"] = fe.dmg;
        fires.append(d);
    }
    pending_fire_events.clear();

    Array destroys;
    for (const auto &de : pending_destroy_events) {
        Dictionary d;
        d["unit_id"] = static_cast<int64_t>(de.unit_id);
        d["country_id"] = de.country_id;
        d["type"] = String::utf8(de.type_id.c_str());
        d["x"] = de.x;
        d["y"] = de.y;
        destroys.append(d);
    }
    pending_destroy_events.clear();

    out["fires"] = fires;
    out["destroys"] = destroys;
    return out;
}

Array PixelWarSim::get_spawn_queue_badges(int32_t country_id) const {
    Array arr;
    if (!spawn_release_queue.empty()) {
        std::unordered_map<int64_t, SpawnQueueBadge> agg;
        for (const auto &ord : spawn_release_queue) {
            if (country_id > 0 && ord.country_id != country_id) continue;
            int64_t key = (static_cast<int64_t>(ord.country_id) << 32) | static_cast<uint32_t>(ord.spawn_source_id);
            auto it = agg.find(key);
            if (it == agg.end()) {
                SpawnQueueBadge b;
                b.country_id = ord.country_id;
                b.source_id = ord.spawn_source_id;
                b.count = 1;
                if (ord.spawn_source_id < 0) {
                    b.is_base = true;
                    auto bit = military_bases.find(-ord.spawn_source_id);
                    if (bit == military_bases.end()) continue;
                    b.x = bit->second.x;
                    b.y = bit->second.y;
                } else {
                    b.is_base = false;
                    auto rit = regions.find(ord.spawn_source_id);
                    if (rit == regions.end()) continue;
                    b.x = rit->second.cx;
                    b.y = rit->second.cy;
                }
                agg[key] = b;
            } else {
                it->second.count++;
            }
        }
        for (const auto &kv : agg) {
            const auto &b = kv.second;
            Dictionary d;
            d["country_id"] = b.country_id;
            d["source_id"] = b.source_id;
            d["x"] = b.x;
            d["y"] = b.y;
            d["count"] = b.count;
            d["is_base"] = b.is_base;
            arr.append(d);
        }
        return arr;
    }
    // Client fallback: render Host-synced spawn release queue badges!
    for (const auto &b : synced_spawn_badges) {
        if (country_id > 0 && b.country_id != country_id) continue;
        Dictionary d;
        d["country_id"] = b.country_id;
        d["source_id"] = b.source_id;
        d["x"] = b.x;
        d["y"] = b.y;
        d["count"] = b.count;
        d["is_base"] = b.is_base;
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_active_battles() const {
    Array arr;
    for (const auto &bkv : active_battles) {
        const BattleData &b = bkv.second;
        Dictionary d;
        d["id"] = b.id;
        d["x"] = b.x;
        d["y"] = b.y;
        d["attacker_id"] = b.attacker_id;
        d["defender_id"] = b.defender_id;
        d["attacker_power"] = b.attacker_power;
        d["defender_power"] = b.defender_power;
        d["progress"] = b.progress;
        d["active_ticks"] = b.active_ticks;
        d["player_involved"] = (b.attacker_id == human_country_id || b.defender_id == human_country_id);
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::get_active_lasso_orders() const {
    Array arr;
    for (const auto &lkv : lasso_orders) {
        const auto &o = lkv.second;
        if (!o.active) continue;
        Dictionary d;
        d["id"] = o.id;
        d["country_id"] = o.country_id;
        d["arrow_mode"] = o.arrow_mode;
        d["remaining_cells"] = static_cast<int>(o.target_cells.size());
        PackedVector2Array pts;
        pts.resize(static_cast<int64_t>(o.poly_x.size()));
        for (size_t i = 0; i < o.poly_x.size(); ++i) {
            pts.set(static_cast<int64_t>(i), Vector2(o.poly_x[i], o.poly_y[i]));
        }
        d["points"] = pts;
        arr.append(d);
    }
    return arr;
}

Array PixelWarSim::pop_recent_events() {
    Array arr;
    for (const auto &e : recent_events) {
        Dictionary d;
        d["category"] = String::utf8(e.category.c_str());
        d["message"] = String::utf8(e.message.c_str());
        d["date"] = String::utf8(e.date_str.c_str());
        d["x"] = e.x;
        d["y"] = e.y;
        d["from_x"] = e.from_x;
        d["from_y"] = e.from_y;
        d["actor_id"] = e.actor_id;
        d["target_id"] = e.target_id;
        d["extra_flag"] = e.extra_flag;
        arr.append(d);
    }
    recent_events.clear();
    return arr;
}

// ======================= WAR ANALYZER, UN / NATO / CSTO CHARTERS & MILITARY BASES =======================

int32_t PixelWarSim::count_base_garrison(int32_t base_id) const {
    int32_t cnt = 0;
    for (const UnitData &u : units.dense()) {
        if (u.garrison_base_id == base_id && u.hp > 0.0f) cnt++;
    }
    return cnt;
}

void PixelWarSim::step_military_bases_daily() {
    for (auto bit = military_bases.begin(); bit != military_bases.end();) {
        MilitaryBaseData &mb = bit->second;
        int bx = std::clamp(static_cast<int>(mb.x), 0, grid_w - 1);
        int by = std::clamp(static_cast<int>(mb.y), 0, grid_h - 1);
        size_t bidx = static_cast<size_t>(by) * grid_w + bx;
        uint16_t cur_own = cell_owner[bidx];

        // Check if enemy occupied the base tile with no surviving friendly garrison
        if (cur_own > 0 && cur_own != static_cast<uint16_t>(mb.owner_id) && !are_allies(mb.owner_id, cur_own)) {
            if (count_base_garrison(mb.id) == 0) {
                for (UnitData &u : units.dense()) {
                    if (u.heading_to_base_id == mb.id) u.heading_to_base_id = 0;
                }
                if (mb.owner_id == human_country_id) {
                    push_event("capture", "Потеряна военная база: " + mb.name, mb.x, mb.y, cur_own, mb.owner_id);
                }
                int32_t pad_b = std::max(4, static_cast<int32_t>(std::ceil(3.5f * grid_scale_factor())));
                int32_t old_bx = bx, old_by = by;
                bit = military_bases.erase(bit);
                bases_cache_dirty = true;
                bases_version++;
                mark_nav_rect_dirty_pixels(old_bx - pad_b, old_by - pad_b, old_bx + pad_b, old_by + pad_b);
                invalidate_nav_diplomacy();
                continue;
            }
        }

        if (mb.build_days_left > 0) {
            mb.build_days_left--;
            if (mb.build_days_left == 0) {
                bases_cache_dirty = true;
                bases_version++;
                for (int dy = -2; dy <= 2; ++dy) {
                    for (int dx = -2; dx <= 2; ++dx) {
                        int nx = bx + dx, ny = by + dy;
                        if (nx >= 0 && nx < grid_w && ny >= 0 && ny < grid_h) {
                            size_t nidx = static_cast<size_t>(ny) * grid_w + nx;
                            set_cell_bunker(nidx, std::max<uint8_t>(get_cell_bunker(nidx), static_cast<uint8_t>(std::min(5, mb.fort_level + 1))));
                            set_cell_aa(nidx, std::max<uint8_t>(get_cell_aa(nidx), static_cast<uint8_t>(std::min(5, mb.aa_level + 1))));
                            mark_cell_dirty(static_cast<uint32_t>(nidx));
                        }
                    }
                }
                int32_t pad_b = std::max(4, static_cast<int32_t>(std::ceil(3.5f * grid_scale_factor())));
                mark_nav_rect_dirty_pixels(bx - pad_b, by - pad_b, bx + pad_b, by + pad_b);
                invalidate_nav_diplomacy();
                if (mb.owner_id == human_country_id) {
                    push_event("build_complete", "Военная база введена в строй: " + mb.name, mb.x, mb.y, mb.owner_id);
                }
            }
        } else {
            mb.supply_stock = std::min(100.0f, mb.supply_stock + 4.0f);
        }
        ++bit;
    }
}

void PixelWarSim::step_international_orgs_daily() {
    for (auto &akv : alliances) {
        if (akv.second.council_cooldown_days > 0) akv.second.council_cooldown_days--;
        if (akv.second.exercises_cooldown_days > 0) akv.second.exercises_cooldown_days--;
    }

    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        if (!c.alive) continue;
        if (c.un_sanctions_days > 0) c.un_sanctions_days--;
        if (c.npt_isolation_days > 0) c.npt_isolation_days--;
        if (c.nato_sanctions_days > 0) c.nato_sanctions_days--;
        if (c.csto_exercise_bonus_days > 0) c.csto_exercise_bonus_days--;
        if (c.wars_with.empty() && c.aggression_infamy > 0.0) {
            c.aggression_infamy = std::max(0.0, c.aggression_infamy - 0.15);
        }

        if (c.aggression_infamy >= 32.0 && c.un_sanctions_days == 0 && !c.wars_with.empty() && (sim_tick % 120 == 0)) {
            c.un_sanctions_days = 365;
            UNResolution res;
            res.id = next_un_res_id++;
            res.type = "sanctions";
            res.target_cid = c.id;
            res.proposer_cid = 0;
            res.title = "Санкции СБ ООН против " + c.name;
            res.desc = "Осуждение неспровоцированной агрессии против нейтральных государств. Торговый доход -22%, прирост полит. власти -30%.";
            res.date_str = format_date_ru(game_day, game_month, game_year);
            res.days_remaining = 365;
            res.votes_for = 11;
            res.votes_against = 2;
            res.votes_abstain = 2;
            res.active = true;
            un_resolutions.push_back(std::move(res));
            push_event("diplomacy",
                       "Совет Безопасности ООН утвердил санкции против " + c.name + " за агрессию",
                       c.cap_x, c.cap_y, 0, c.id);
        }
    }

    if (sim_tick > 0 && (sim_tick % (12 * 45) == 0)) {
        int32_t nato_leader = 0;
        for (const auto &akv : alliances) {
            if (akv.second.charter_type == "nato") { nato_leader = akv.second.leader_id; break; }
        }
        for (const auto &wkv : active_wars) {
            const WarRecord &wr = wkv.second;
            if (!wr.active || wr.attackers.empty() || wr.defenders.empty()) continue;
            int32_t atk0 = wr.attackers[0].country_id;
            int32_t def0 = wr.defenders[0].country_id;
            bool rel_ok = (nato_leader <= 0) || (get_relations_internal(nato_leader, def0) >= -10.0);
            if (countries.count(atk0) && countries.count(def0) && rel_ok &&
                countries[atk0].nato_sanctions_days > 0 && countries[def0].alive &&
                countries[def0].alliance_id == 0 && countries[def0].government != "communism") {
                ledger_add_money(def0, 22000LL);
                ledger_add_commodity(def0, static_cast<uint16_t>(CommodityId::STEEL), 60LL * QTY_SCALE);
                countries[def0].lend_lease_received_count++;
                if (is_human_controlled(atk0) || is_human_controlled(def0)) {
                    push_event("diplomacy",
                               "Пакет ленд-лиза НАТО доставлен в " + countries[def0].name + " (+220 казны, +60 стали)",
                               countries[def0].cap_x, countries[def0].cap_y, atk0, def0);
                }
            }
        }
    }

    for (auto rit = un_resolutions.begin(); rit != un_resolutions.end();) {
        if (rit->days_remaining > 0) rit->days_remaining--;
        if (rit->days_remaining <= 0) {
            rit = un_resolutions.erase(rit);
        } else {
            ++rit;
        }
    }
}

Array PixelWarSim::get_wars_analyzer_data() const {
    Array out;

    struct SideUnitStats {
        int32_t divisions = 0;
        int64_t front_mp = 0;
        int32_t tanks = 0;
        int32_t aviation = 0;
        int32_t artillery = 0;
        double supply_sum = 0.0;
    };
    std::unordered_map<int32_t, SideUnitStats> ustats;
    for (const UnitData &u : units.dense()) {
        auto &st = ustats[u.country_id];
        st.divisions++;
        st.supply_sum += static_cast<double>(u.supply);
        st.front_mp += u.cached_manpower_cost;
        if (u.domain == 1) st.aviation++;
        else if (u.type_id == "mbt" || u.type_id == "medium_tank" || u.type_id == "light_tank" || u.type_id == "ifv") st.tanks++;
        else if (u.type_id == "artillery" || u.type_id == "mlrs") st.artillery++;
    }

    std::vector<const WarRecord *> ordered;
    for (const auto &wkv : active_wars) {
        if (wkv.second.active) ordered.push_back(&wkv.second);
    }
    auto involves_human = [&](const WarRecord *wr) -> bool {
        for (const auto &p : wr->attackers) if (p.country_id == human_country_id) return true;
        for (const auto &p : wr->defenders) if (p.country_id == human_country_id) return true;
        return false;
    };
    std::sort(ordered.begin(), ordered.end(), [&](const WarRecord *a, const WarRecord *b) {
        bool ha = involves_human(a), hb = involves_human(b);
        if (ha != hb) return ha > hb;
        return a->started_tick > b->started_tick;
    });

    for (const WarRecord *wr : ordered) {
        Dictionary wd;
        wd["id"] = wr->id;
        wd["name"] = String::utf8(wr->name.c_str());
        wd["war_goal"] = String::utf8(wr->war_goal.c_str());
        wd["war_goal_ru"] = String::utf8(war_goal_to_ru(wr->war_goal).c_str());
        wd["started_date"] = String::utf8(wr->started_date.c_str());
        int64_t dur_days = static_cast<int64_t>((sim_tick >= wr->started_tick ? (sim_tick - wr->started_tick) : 0) / 12);
        wd["duration_days"] = dur_days;

        std::string pl_side = "neutral";
        auto build_side = [&](const std::vector<WarParticipant> &parts, bool is_atk,
                              int32_t &tot_divs, int64_t &tot_mp, int32_t &tot_tanks, int32_t &tot_air,
                              int32_t &tot_art, double &avg_sup, int64_t &tot_mp_lost, int32_t &tot_eq_lost,
                              int32_t &tot_div_lost, double &max_cap_pct, double &avg_lost_terr,
                              bool &any_over_sup, bool &any_sanctions) -> Array {
            Array arr;
            double sup_acc = 0.0;
            int32_t sup_div_acc = 0;
            double terr_lost_acc = 0.0;
            int32_t terr_cnt = 0;
            for (const auto &p : parts) {
                auto cit = countries.find(p.country_id);
                if (cit == countries.end()) continue;
                const CountryData &c = cit->second;
                if (c.id == human_country_id) pl_side = is_atk ? "attacker" : "defender";

                const SideUnitStats st = ustats.count(c.id) ? ustats.at(c.id) : SideUnitStats{};
                double c_sup = (st.divisions > 0) ? (st.supply_sum / static_cast<double>(st.divisions)) : 100.0;
                double lost_pct = (c.starting_cells > 0)
                    ? std::clamp(100.0 * (1.0 - static_cast<double>(c.current_cells) / static_cast<double>(c.starting_cells)), 0.0, 100.0)
                    : 0.0;
                double cap_pct = compute_country_capitulation_pct(c.id);

                if (st.divisions > c.cached_supply_limit) any_over_sup = true;
                if (c.un_sanctions_days > 0 || c.nato_sanctions_days > 0 || c.npt_isolation_days > 0) any_sanctions = true;

                tot_divs += st.divisions;
                tot_mp += st.front_mp;
                tot_tanks += st.tanks;
                tot_air += st.aviation;
                tot_art += st.artillery;
                sup_acc += st.supply_sum;
                sup_div_acc += st.divisions;
                tot_mp_lost += p.manpower_lost;
                tot_eq_lost += p.equipment_lost;
                tot_div_lost += p.divisions_lost;
                max_cap_pct = std::max(max_cap_pct, cap_pct);
                terr_lost_acc += lost_pct;
                terr_cnt++;

                Dictionary pd;
                pd["country_id"] = c.id;
                pd["name"] = String::utf8(c.name.c_str());
                pd["iso"] = String::utf8(c.iso_code.c_str());
                pd["flag_layout"] = String::utf8(c.flag_layout.c_str());
                pd["flag_c1"] = String::utf8(color_to_hex(c.flag_c1).c_str());
                pd["flag_c2"] = String::utf8(color_to_hex(c.flag_c2).c_str());
                pd["flag_c3"] = String::utf8(color_to_hex(c.flag_c3).c_str());
                pd["flag_emblem"] = String::utf8(c.flag_emblem.c_str());
                pd["join_reason"] = String::utf8(p.join_reason.c_str());
                pd["divisions"] = st.divisions;
                pd["front_manpower"] = st.front_mp;
                pd["tanks"] = st.tanks;
                pd["aviation"] = st.aviation;
                pd["supply_pct"] = std::round(c_sup);
                pd["manpower_lost"] = p.manpower_lost;
                pd["equipment_lost"] = p.equipment_lost;
                pd["divisions_lost"] = p.divisions_lost;
                pd["territory_lost_pct"] = std::round(lost_pct * 10.0) / 10.0;
                pd["capitulation_pct"] = std::round(cap_pct);
                pd["capital_fallen"] = (c.capital_occupied_by > 0);
                pd["alive"] = c.alive;
                arr.append(pd);
            }
            avg_sup = (sup_div_acc > 0) ? (sup_acc / static_cast<double>(sup_div_acc)) : 100.0;
            avg_lost_terr = (terr_cnt > 0) ? (terr_lost_acc / static_cast<double>(terr_cnt)) : 0.0;
            return arr;
        };

        int32_t a_divs = 0, a_tanks = 0, a_air = 0, a_art = 0, a_eql = 0, a_divl = 0;
        int64_t a_mp = 0, a_mpl = 0;
        double a_sup = 100.0, a_cap = 0.0, a_terr = 0.0;
        bool a_oversup = false, a_sanc = false;

        int32_t d_divs = 0, d_tanks = 0, d_air = 0, d_art = 0, d_eql = 0, d_divl = 0;
        int64_t d_mp = 0, d_mpl = 0;
        double d_sup = 100.0, d_cap = 0.0, d_terr = 0.0;
        bool d_oversup = false, d_sanc = false;

        wd["attackers"] = build_side(wr->attackers, true, a_divs, a_mp, a_tanks, a_air, a_art, a_sup, a_mpl, a_eql, a_divl, a_cap, a_terr, a_oversup, a_sanc);
        wd["defenders"] = build_side(wr->defenders, false, d_divs, d_mp, d_tanks, d_air, d_art, d_sup, d_mpl, d_eql, d_divl, d_cap, d_terr, d_oversup, d_sanc);
        wd["player_involved"] = (pl_side != "neutral");
        wd["player_side"] = String::utf8(pl_side.c_str());

        Dictionary atot;
        atot["divisions"] = a_divs; atot["front_manpower"] = a_mp; atot["tanks"] = a_tanks; atot["aviation"] = a_air;
        atot["supply_pct"] = std::round(a_sup); atot["manpower_lost"] = a_mpl; atot["equipment_lost"] = a_eql;
        atot["divisions_lost"] = a_divl; atot["territory_lost_pct"] = std::round(a_terr * 10.0) / 10.0;
        atot["capitulation_pct"] = std::round(a_cap);
        wd["atk_totals"] = atot;

        Dictionary dtot;
        dtot["divisions"] = d_divs; dtot["front_manpower"] = d_mp; dtot["tanks"] = d_tanks; dtot["aviation"] = d_air;
        dtot["supply_pct"] = std::round(d_sup); dtot["manpower_lost"] = d_mpl; dtot["equipment_lost"] = d_eql;
        dtot["divisions_lost"] = d_divl; dtot["territory_lost_pct"] = std::round(d_terr * 10.0) / 10.0;
        dtot["capitulation_pct"] = std::round(d_cap);
        wd["def_totals"] = dtot;

        Array caps;
        std::vector<std::pair<int32_t, int32_t>> sorted_caps(wr->captured_city_controllers.begin(), wr->captured_city_controllers.end());
        std::sort(sorted_caps.begin(), sorted_caps.end(), [&](const auto &a, const auto &b) {
            bool ca = regions.count(a.first) ? regions.at(a.first).is_capital : false;
            bool cb = regions.count(b.first) ? regions.at(b.first).is_capital : false;
            if (ca != cb) return ca > cb;
            int64_t pa = regions.count(a.first) ? regions.at(a.first).population : 0;
            int64_t pb = regions.count(b.first) ? regions.at(b.first).population : 0;
            return pa > pb;
        });
        for (const auto &ckv : sorted_caps) {
            auto rit = regions.find(ckv.first);
            if (rit == regions.end()) continue;
            const RegionData &reg = rit->second;
            std::string ctrl_name = countries.count(ckv.second) ? countries.at(ckv.second).name : "";
            std::string orig_name = countries.count(reg.core_owner_id) ? countries.at(reg.core_owner_id).name : "";
            std::string label = "г. " + reg.city_name;
            if (reg.is_capital) label += " [Столица]";
            label += " — контроль: " + ctrl_name;
            if (!orig_name.empty() && ckv.second != reg.core_owner_id) {
                label += " (бывш. " + orig_name + ")";
            }
            caps.append(String::utf8(label.c_str()));
        }
        wd["captured_cities"] = caps;

        // Primary enemy & Peace Treaty eligibility for player
        int32_t primary_enemy_id = 0;
        std::string primary_enemy_name;
        double primary_enemy_cap = 0.0;
        int32_t pending_conf_id = 0;
        if (pl_side != "neutral") {
            const auto &opp_list = (pl_side == "defender") ? wr->attackers : wr->defenders;
            for (const auto &op : opp_list) {
                if (!are_at_war(human_country_id, op.country_id)) continue;
                double ecap = compute_country_capitulation_pct(op.country_id);
                if (primary_enemy_id == 0 || ecap > primary_enemy_cap) {
                    primary_enemy_id = op.country_id;
                    primary_enemy_cap = ecap;
                    primary_enemy_name = countries.count(op.country_id) ? countries.at(op.country_id).name : "";
                }
            }
            for (const auto &pc : pending_peace_conferences) {
                if (pc.winner_id == human_country_id && pc.loser_id == primary_enemy_id) {
                    pending_conf_id = pc.id;
                    break;
                }
            }
        }
        bool can_peace = false;
        if (primary_enemy_id > 0) {
            if (pending_conf_id > 0 || primary_enemy_cap >= 70.0) {
                can_peace = true;
            } else {
                Dictionary ev = evaluate_diplomacy_proposal(human_country_id, primary_enemy_id, "make_peace");
                can_peace = bool(ev.get("accepted", false));
            }
        }
        wd["primary_enemy_id"] = primary_enemy_id;
        wd["primary_enemy_name"] = String::utf8(primary_enemy_name.c_str());
        wd["primary_enemy_cap_pct"] = std::round(primary_enemy_cap);
        wd["can_sign_peace"] = can_peace;
        wd["pending_conference_id"] = pending_conf_id;

        Array analysis;
        auto push_diag = [&](const std::string &kind, const std::string &txt) {
            Dictionary dd;
            dd["kind"] = String::utf8(kind.c_str());
            dd["text"] = String::utf8(txt.c_str());
            analysis.append(dd);
        };

        bool pl_def = (pl_side == "defender");
        int32_t my_tanks = pl_def ? d_tanks : a_tanks, en_tanks = pl_def ? a_tanks : d_tanks;
        int32_t my_air = pl_def ? d_air : a_air, en_air = pl_def ? a_air : d_air;
        int32_t my_divs = pl_def ? d_divs : a_divs, my_art = pl_def ? d_art : a_art;
        double my_sup = pl_def ? d_sup : a_sup;
        bool my_oversup = pl_def ? d_oversup : a_oversup;
        bool my_sanc = pl_def ? d_sanc : a_sanc;
        double en_cap = pl_def ? a_cap : d_cap;

        if (my_tanks > en_tanks && my_tanks >= 2) {
            int pct = static_cast<int>(std::min(200.0, std::round((static_cast<double>(my_tanks - en_tanks) / std::max(1, en_tanks)) * 100.0)));
            push_diag("good", "Превосходство в бронетехнике +" + std::to_string(pct) + "%");
        } else if (en_tanks > my_tanks + 1) {
            push_diag("bad", "Противник превосходит по танкам (" + std::to_string(en_tanks) + " против " + std::to_string(my_tanks) + ")");
        }
        if (my_air > en_air && my_air >= 2) {
            push_diag("good", "Господство в воздухе: поддержка штурмов авиацией (+15..45%)");
        } else if (en_air > my_air + 1) {
            push_diag("warn", "Противник доминирует в воздухе — разверните ПВО и истребители");
        }
        if (my_oversup || my_sup < 75.0) {
            int pen = static_cast<int>(std::clamp(std::round((100.0 - my_sup) * 0.8), 12.0, 55.0));
            push_diag("bad", "Штраф за перегрузку снабжения -" + std::to_string(pen) + "% — стройте инфраструктуру или сократите лишние дивизии");
        } else {
            push_diag("good", "Стабильная логистика на фронте (снабжение " + std::to_string(static_cast<int>(std::round(my_sup))) + "%)");
        }
        if (my_divs >= 12) {
            push_diag("warn", "Ширина фронта: в одном секторе сражаются до 4 дивизий, остальные в резерве второго эшелона");
        }
        if (my_art == 0) {
            push_diag("warn", "Нехватка артиллерии / РСЗО: штурм городов и бункеров идёт медленнее");
        } else {
            push_diag("good", "Артиллерийская поддержка (" + std::to_string(my_art) + " див.): бонус +35% при штурме городов и бункеров");
        }
        if (my_sanc) {
            push_diag("bad", "Экономические санкции ООН / НАТО снижают военный бюджет");
        }
        if (en_cap >= 60.0) {
            push_diag("good", "Противник истощён и близок к капитуляции (" + std::to_string(static_cast<int>(std::round(en_cap))) + "%)");
        }

        int fort_regs = 0;
        const auto &opp_parts = pl_def ? wr->attackers : wr->defenders;
        for (const auto &op : opp_parts) {
            for (const auto &rkv : regions) {
                if (rkv.second.owner_id == op.country_id && rkv.second.bunkers > 0) fort_regs++;
            }
        }
        if (fort_regs > 0) {
            push_diag("warn", "Враг держит оборону в бункерах и укрепрайонах (" + std::to_string(fort_regs) + " р-нов)");
        }
        wd["front_analysis"] = analysis;

        out.append(wd);
    }
    return out;
}

// ======================= CAPITULATION, PEACE TREATIES & TERRITORY DEALS =======================

double PixelWarSim::compute_country_capitulation_pct(int32_t cid) const {
    const CountryData *cp = get_country_ptr(cid);
    if (!cp) return 100.0;
    const CountryData &c = *cp;
    if (!c.alive || c.current_cells == 0) return 100.0;

    double lost_cells_pct = (c.starting_cells > 0)
        ? std::clamp(100.0 * (1.0 - static_cast<double>(c.current_cells) / static_cast<double>(c.starting_cells)), 0.0, 100.0)
        : 0.0;

    const int32_t total_core_regs = c.cached_core_regions;
    const int32_t lost_core_regs = c.cached_lost_core_regions;
    const bool capital_reg_lost = (c.capital_occupied_by > 0) || c.cached_capital_core_lost;
    double lost_regs_pct = (total_core_regs > 0)
        ? (100.0 * static_cast<double>(lost_core_regs) / static_cast<double>(total_core_regs))
        : lost_cells_pct;
    double effective_lost = std::max(lost_cells_pct, lost_regs_pct);

    if (capital_reg_lost && effective_lost >= 85.0) {
        return 100.0;
    }
    return std::clamp(lost_cells_pct * 1.15 + (capital_reg_lost ? 35.0 : 0.0), 0.0, 100.0);
}

void PixelWarSim::ensure_country_capital_valid(int32_t cid) {
    auto cit = countries.find(cid);
    if (cit == countries.end() || !cit->second.alive) return;
    CountryData &c = cit->second;
    int32_t cx = std::clamp(static_cast<int32_t>(c.cap_x), 0, grid_w - 1);
    int32_t cy = std::clamp(static_cast<int32_t>(c.cap_y), 0, grid_h - 1);
    if (cell_owner[static_cast<size_t>(cy) * grid_w + cx] == static_cast<uint16_t>(cid)) {
        return;
    }
    // Relocate capital to the most populous remaining region owned by cid
    RegionData *best = nullptr;
    for (auto &rkv : regions) {
        if (rkv.second.owner_id == cid) {
            if (!best || rkv.second.population > best->population) {
                best = &rkv.second;
            }
        }
    }
    if (best) {
        for (auto &rkv : regions) {
            if (rkv.second.owner_id == cid) rkv.second.is_capital = false;
        }
        best->is_capital = true;
        c.cap_x = best->cx;
        c.cap_y = best->cy;
        c.capital_name = best->city_name;
        c.capital_occupied_by = 0;
    } else {
        // Fallback: pick any remaining cell owned by cid
        for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
            if (cell_owner[idx] == static_cast<uint16_t>(cid)) {
                c.cap_x = static_cast<float>(idx % grid_w);
                c.cap_y = static_cast<float>(idx / grid_w);
                c.capital_occupied_by = 0;
                break;
            }
        }
    }
}

void PixelWarSim::restore_war_borders_between(int32_t a, int32_t b) {
    // 1. Restore pixel-exact cell flips recorded in WarRecords
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        bool has_a = false, has_b = false;
        for (const auto &p : wr.attackers) { if (p.country_id == a) has_a = true; if (p.country_id == b) has_b = true; }
        for (const auto &p : wr.defenders) { if (p.country_id == a) has_a = true; if (p.country_id == b) has_b = true; }
        if (!has_a || !has_b) continue;
        for (const auto &ckv : wr.cell_orig_owner) {
            uint32_t idx = ckv.first;
            uint16_t orig = ckv.second;
            if (idx < cell_owner.size()) {
                uint16_t cur = cell_owner[idx];
                if ((orig == static_cast<uint16_t>(a) && cur == static_cast<uint16_t>(b)) ||
                    (orig == static_cast<uint16_t>(b) && cur == static_cast<uint16_t>(a))) {
                    cell_owner[idx] = orig;
                    mark_cell_dirty(idx, true);
                }
            }
        }
    }
    // 2. Fallback sweep via core_owner_id of each region (handles saves loaded from PWSV <= 5)
    for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
        uint16_t cur = cell_owner[idx];
        if (cur != static_cast<uint16_t>(a) && cur != static_cast<uint16_t>(b)) continue;
        uint16_t rid = cell_region[idx];
        if (rid > 0 && regions.count(rid)) {
            int32_t core = regions[rid].core_owner_id;
            if ((core == b && cur == static_cast<uint16_t>(a)) ||
                (core == a && cur == static_cast<uint16_t>(b))) {
                cell_owner[idx] = static_cast<uint16_t>(core);
                mark_cell_dirty(static_cast<uint32_t>(idx), true);
            }
        }
    }
    // 3. Restore RegionData ownership back to core owners
    for (auto &rkv : regions) {
        RegionData &reg = rkv.second;
        if ((reg.core_owner_id == b && reg.owner_id == a) ||
            (reg.core_owner_id == a && reg.owner_id == b)) {
            reg.owner_id = reg.core_owner_id;
        }
    }
}

void PixelWarSim::relocate_stranded_units_after_border_change(int32_t a, int32_t b) {
    for (UnitData &u : units.dense()) {
        if (u.country_id != a && u.country_id != b) continue;
        if (u.garrison_base_id > 0 || u.embarked_ship_id > 0) continue;
        u.in_combat = false;
        u.lasso_order_id = 0;
        if (u.domain != 0) continue;
        int ix = std::clamp(static_cast<int>(std::round(u.x)), 0, grid_w - 1);
        int iy = std::clamp(static_cast<int>(std::round(u.y)), 0, grid_h - 1);
        uint16_t tile_own = cell_owner[static_cast<size_t>(iy) * grid_w + ix];
        bool on_water = !is_strict_land_cell(ix, iy);
        bool on_forbidden_land = (tile_own > 0 && !can_land_unit_enter_country(u.country_id, static_cast<int32_t>(tile_own)));
        if (on_water || on_forbidden_land) {
            Vector2 safe = find_nearest_allowed_land_cell(u.country_id, u.x, u.y, 180.0f);
            bool safe_ok = (safe.x >= 0.0f && is_strict_land_cell(static_cast<int32_t>(std::round(safe.x)), static_cast<int32_t>(std::round(safe.y))));
            if (safe_ok && countries.count(u.country_id)) {
                const CountryData &uc = countries[u.country_id];
                const int32_t safe_land = count_local_land_cells(static_cast<int32_t>(std::round(safe.x)), static_cast<int32_t>(std::round(safe.y)), 10);
                const int32_t cap_land = count_local_land_cells(static_cast<int32_t>(std::round(uc.cap_x)), static_cast<int32_t>(std::round(uc.cap_y)), 10);
                if (safe_land < 55 && cap_land >= 80) {
                    safe_ok = false; // Avoid stranding an entire retreating army on a tiny island when mainland exists!
                }
            }
            if (safe_ok) {
                u.x = safe.x;
                u.y = safe.y;
            } else {
                float px = countries.count(u.country_id) ? countries[u.country_id].cap_x : u.x;
                float py = countries.count(u.country_id) ? countries[u.country_id].cap_y : u.y;
                Vector2 land = find_strict_country_land_cell(u.country_id, px, py, true, true);
                u.x = land.x;
                u.y = land.y;
            }
            u.target_x = u.x;
            u.target_y = u.y;
            u.group_goal_x = u.x;
            u.group_goal_y = u.y;
            u.path_waypoints.clear();
            u.path_wp_idx = 0;
        }
    }
}

void PixelWarSim::step_capitulations() {
    if (cap_regions_dirty) {
        refresh_capitulation_region_counts();
    }
    std::vector<std::tuple<int32_t, int32_t, int32_t>> triggered; // (winner_id, loser_id, war_id)

    for (const CountryData *cp : countries_dense) {
        const CountryData &c = *cp;
        if (c.wars_with.empty()) continue;

        bool already_pending = false;
        for (const auto &pc : pending_peace_conferences) {
            if (pc.loser_id == c.id) { already_pending = true; break; }
        }
        if (already_pending) continue;

        double cap = compute_country_capitulation_pct(c.id);
        if (cap < 100.0 && c.current_cells > 0 && c.alive) continue;

        // Pick primary victor among active enemies
        int32_t winner_id = 0;
        if (c.capital_occupied_by > 0 && are_at_war(c.id, c.capital_occupied_by)) {
            winner_id = c.capital_occupied_by;
        }
        // Count regions/cells held by each warring enemy
        std::unordered_map<int32_t, int32_t> enemy_score;
        for (const auto &rkv : regions) {
            if (rkv.second.core_owner_id == c.id && rkv.second.owner_id != c.id && are_at_war(c.id, rkv.second.owner_id)) {
                enemy_score[rkv.second.owner_id] += (rkv.second.is_capital ? 5 : 1);
            }
        }
        if (winner_id <= 0) {
            int32_t best_sc = -1;
            for (int32_t eid : c.wars_with) {
                int32_t sc_val = enemy_score[eid];
                if (is_human_controlled(eid)) sc_val += 2;
                if (sc_val > best_sc) { best_sc = sc_val; winner_id = eid; }
            }
        }
        // If ANY human (host OR MP client) is warring against this capitulating country and took part, let human preside!
        if (!is_human_controlled(winner_id)) {
            int32_t best_hum = 0;
            int32_t best_hum_sc = -1;
            for (int32_t eid : c.wars_with) {
                if (is_human_controlled(eid)) {
                    int32_t sc_h = enemy_score[eid];
                    if (sc_h > best_hum_sc) { best_hum_sc = sc_h; best_hum = eid; }
                }
            }
            if (best_hum > 0 && (best_hum_sc > 0 || enemy_score[winner_id] <= 2)) {
                winner_id = best_hum;
            }
        }
        if (winner_id <= 0) winner_id = c.wars_with[0];

        int32_t war_id = 0;
        for (const auto &wkv : active_wars) {
            bool has_w = false, has_l = false;
            for (const auto &p : wkv.second.attackers) { if (p.country_id == winner_id) has_w = true; if (p.country_id == c.id) has_l = true; }
            for (const auto &p : wkv.second.defenders) { if (p.country_id == winner_id) has_w = true; if (p.country_id == c.id) has_l = true; }
            if (has_w && has_l) { war_id = wkv.first; break; }
        }
        triggered.emplace_back(winner_id, c.id, war_id);
    }

    for (const auto &t : triggered) {
        int32_t winner_id = std::get<0>(t);
        int32_t loser_id = std::get<1>(t);
        int32_t war_id = std::get<2>(t);
        if (!countries.count(winner_id) || !countries.count(loser_id)) continue;

        if (is_human_controlled(winner_id)) {
            // Freeze active captures & battles against defeated country while human chooses Peace Treaty terms!
            for (auto it = active_captures.begin(); it != active_captures.end();) {
                uint32_t idx = it->first;
                if (idx < cell_owner.size() && (cell_owner[idx] == static_cast<uint16_t>(loser_id) || it->second.capturer == static_cast<uint16_t>(loser_id))) {
                    if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
                    it = active_captures.erase(it);
                } else {
                    ++it;
                }
            }
            for (auto it = active_battles.begin(); it != active_battles.end();) {
                if (it->second.attacker_id == loser_id || it->second.defender_id == loser_id) it = active_battles.erase(it);
                else ++it;
            }
            PendingPeaceConference pc;
            pc.id = next_peace_conf_id++;
            pc.war_id = war_id;
            pc.winner_id = winner_id;
            pc.loser_id = loser_id;
            pc.capitulation_pct = 100.0;
            pc.forced_capitulation = true;
            pending_peace_conferences.push_back(pc);

            const CountryData &lc = countries[loser_id];
            push_event("capitulation_ready",
                       "Капитуляция: " + lc.name + " прекратила сопротивление. Выберите условия Мирного договора.",
                       lc.cap_x, lc.cap_y, winner_id, loser_id);
        } else {
            // AI victor auto-concludes peace cleanly so no war ever hangs at 100%!
            std::string ai_treaty = (countries[loser_id].current_cells == 0) ? "full_annex" : "keep_occupied";
            if (is_human_controlled(loser_id)) ai_treaty = "keep_occupied";
            cmd_sign_peace_treaty(winner_id, loser_id, String::utf8(ai_treaty.c_str()));
        }
    }
}

Array PixelWarSim::get_pending_peace_conferences(int32_t country_id) const {
    Array out;
    for (const auto &pc : pending_peace_conferences) {
        if (country_id > 0 && pc.winner_id != country_id) continue;
        Dictionary d = get_peace_conference_preview(pc.winner_id, pc.loser_id);
        d["conference_id"] = pc.id;
        d["war_id"] = pc.war_id;
        d["forced_capitulation"] = pc.forced_capitulation;
        out.append(d);
    }
    return out;
}

Dictionary PixelWarSim::get_peace_conference_preview(int32_t winner_id, int32_t loser_id) const {
    Dictionary out;
    auto iw = countries.find(winner_id);
    auto il = countries.find(loser_id);
    if (iw == countries.end() || il == countries.end()) {
        out["valid"] = false;
        return out;
    }
    const CountryData &w = iw->second;
    const CountryData &l = il->second;

    bool forced = false;
    int32_t conf_id = 0;
    for (const auto &pc : pending_peace_conferences) {
        if (pc.winner_id == winner_id && pc.loser_id == loser_id) {
            forced = pc.forced_capitulation;
            conf_id = pc.id;
            break;
        }
    }
    double cap_pct = compute_country_capitulation_pct(loser_id);
    double lost_pct = (l.starting_cells > 0)
        ? std::clamp(100.0 * (1.0 - static_cast<double>(l.current_cells) / static_cast<double>(l.starting_cells)), 0.0, 100.0)
        : 100.0;

    int64_t w_mp_lost = 0, l_mp_lost = 0;
    int64_t duration_days = 0;
    std::string war_name = w.name + " — " + l.name;
    Array occ_cities;
    int32_t occ_cells = 0;

    for (const auto &wkv : active_wars) {
        const WarRecord &wr = wkv.second;
        bool has_w = false, has_l = false;
        for (const auto &p : wr.attackers) {
            if (p.country_id == winner_id) { has_w = true; w_mp_lost = p.manpower_lost; }
            if (p.country_id == loser_id) { has_l = true; l_mp_lost = p.manpower_lost; }
        }
        for (const auto &p : wr.defenders) {
            if (p.country_id == winner_id) { has_w = true; w_mp_lost = p.manpower_lost; }
            if (p.country_id == loser_id) { has_l = true; l_mp_lost = p.manpower_lost; }
        }
        if (has_w && has_l) {
            war_name = wr.name;
            duration_days = static_cast<int64_t>((sim_tick >= wr.started_tick ? (sim_tick - wr.started_tick) : 0) / 12);
            for (const auto &ckv : wr.captured_city_controllers) {
                if (ckv.second == winner_id && regions.count(ckv.first)) {
                    const RegionData &reg = regions.at(ckv.first);
                    if (reg.core_owner_id == loser_id) {
                        std::string lbl = "г. " + reg.city_name + (reg.is_capital ? " [Столица]" : "");
                        occ_cities.append(String::utf8(lbl.c_str()));
                    }
                }
            }
            for (const auto &oc : wr.cell_orig_owner) {
                if (oc.second == static_cast<uint16_t>(loser_id) && oc.first < cell_owner.size() &&
                    cell_owner[oc.first] == static_cast<uint16_t>(winner_id)) {
                    occ_cells++;
                }
            }
            break;
        }
    }

    // Reparations preview
    double rep_money = std::round(std::max(0.0, l.treasury * 0.35) + 150.0);
    int32_t l_units = 0;
    for (const UnitData &u : units.dense()) {
        if (u.country_id == loser_id) l_units++;
    }
    int32_t rep_units = std::min(6, std::max(0, l_units / 4));
    Array rep_techs;
    for (const auto &tid : l.completed_techs) {
        if (!has_tech(w, tid) && tech_index.count(tid)) {
            rep_techs.append(String::utf8(tech_catalog[tech_index.at(tid)].name.c_str()));
            if (rep_techs.size() >= 2) break;
        }
    }

    bool ai_willing = false;
    if (are_at_war(winner_id, loser_id)) {
        Dictionary ev = evaluate_diplomacy_proposal(winner_id, loser_id, "make_peace");
        ai_willing = bool(ev.get("accepted", false));
    }
    bool can_sign = forced || cap_pct >= 70.0 || ai_willing;

    out["valid"] = are_at_war(winner_id, loser_id) || forced;
    out["conference_id"] = conf_id;
    out["winner_id"] = winner_id;
    out["loser_id"] = loser_id;
    out["winner_name"] = String::utf8(w.name.c_str());
    out["loser_name"] = String::utf8(l.name.c_str());
    out["winner_iso"] = String::utf8(w.iso_code.c_str());
    out["loser_iso"] = String::utf8(l.iso_code.c_str());
    out["winner_flag_layout"] = String::utf8(w.flag_layout.c_str());
    out["winner_flag_c1"] = String::utf8(color_to_hex(w.flag_c1).c_str());
    out["winner_flag_c2"] = String::utf8(color_to_hex(w.flag_c2).c_str());
    out["winner_flag_c3"] = String::utf8(color_to_hex(w.flag_c3).c_str());
    out["winner_flag_emblem"] = String::utf8(w.flag_emblem.c_str());
    out["loser_flag_layout"] = String::utf8(l.flag_layout.c_str());
    out["loser_flag_c1"] = String::utf8(color_to_hex(l.flag_c1).c_str());
    out["loser_flag_c2"] = String::utf8(color_to_hex(l.flag_c2).c_str());
    out["loser_flag_c3"] = String::utf8(color_to_hex(l.flag_c3).c_str());
    out["loser_flag_emblem"] = String::utf8(l.flag_emblem.c_str());
    out["winner_gov_ru"] = String::utf8(gov_to_ru(w.government).c_str());
    out["war_name"] = String::utf8(war_name.c_str());
    out["duration_days"] = duration_days;
    out["winner_mp_lost"] = w_mp_lost;
    out["loser_mp_lost"] = l_mp_lost;
    out["loser_cap_pct"] = std::round(cap_pct);
    out["loser_lost_terr_pct"] = std::round(lost_pct * 10.0) / 10.0;
    out["loser_capital_fallen"] = (l.capital_occupied_by > 0);
    out["occupied_cities"] = occ_cities;
    out["occupied_cells"] = occ_cells;
    out["reparations_money"] = rep_money;
    out["reparations_units"] = rep_units;
    out["reparations_techs"] = rep_techs;
    out["forced_capitulation"] = forced;
    out["can_sign_peace"] = can_sign;
    out["can_impose_terms"] = (forced || cap_pct >= 70.0);

    // Exact bilateral financial/sanctions statuses for the 4 Peace Treaty clauses
    int64_t frz_cash = 0, frz_gold = 0, overdue_debt = 0;
    int32_t act_sanc = 0;
    bool has_transit_ban = false;
    for (const auto &fa : frozen_assets) {
        if (fa.status != FrozenAssetStatus::FROZEN && fa.status != FrozenAssetStatus::YIELD_REDIRECT) continue;
        bool bilat = (fa.owner_id == winner_id && fa.custodian_id == loser_id) ||
                     (fa.owner_id == loser_id && fa.custodian_id == winner_id);
        if (!bilat) continue;
        if (fa.asset_kind == FrozenAssetKind::GOLD) frz_gold = safe_add_i64(frz_gold, fa.principal_amount);
        else frz_cash = safe_add_i64(frz_cash, safe_add_i64(fa.principal_amount, fa.accrued_yield_cents));
    }
    for (const auto &sp : sanction_packages) {
        if (!sp.active) continue;
        if ((sp.issuer_id == winner_id && sp.target_id == loser_id) ||
            (sp.issuer_id == loser_id && sp.target_id == winner_id)) {
            act_sanc++;
            if (sp.flags & SANC_CLOSE_TRANSIT) has_transit_ban = true;
        }
    }
    for (const auto &ln : loan_contracts) {
        if (ln.is_domestic) continue;
        if (ln.status != LoanStatus::ACTIVE && ln.status != LoanStatus::ARREARS && ln.status != LoanStatus::DEFAULTED) continue;
        if ((ln.lender_id == winner_id && ln.borrower_id == loser_id) ||
            (ln.lender_id == loser_id && ln.borrower_id == winner_id)) {
            overdue_debt = safe_add_i64(overdue_debt, ln.remaining_principal_cents);
        }
    }
    if (const CountryEcoProfile *ew = get_eco_ptr(winner_id)) {
        if (ew->is_transit_closed_for(loser_id)) has_transit_ban = true;
    }
    if (const CountryEcoProfile *el = get_eco_ptr(loser_id)) {
        if (el->is_transit_closed_for(winner_id)) has_transit_ban = true;
    }
    out["frozen_cash_cents"] = frz_cash;
    out["frozen_gold_qty"] = frz_gold;
    out["active_sanctions_count"] = act_sanc;
    out["overdue_debt_cents"] = overdue_debt;
    out["has_trade_embargo"] = has_transit_ban || (act_sanc > 0);
    return out;
}

Dictionary PixelWarSim::cmd_sign_peace_treaty(int32_t actor_id, int32_t target_id, const String &treaty_type) {
    Dictionary res;
    res["ok"] = false;
    auto ia = countries.find(actor_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end()) {
        res["message"] = String::utf8("Государство не найдено.");
        return res;
    }

    bool forced = false;
    for (const auto &pc : pending_peace_conferences) {
        if (pc.winner_id == actor_id && pc.loser_id == target_id) { forced = true; break; }
    }
    if (!are_at_war(actor_id, target_id) && !forced) {
        res["message"] = String::utf8("Между странами нет активной войны.");
        return res;
    }

    std::string ttype = treaty_type.utf8().get_data();
    if (ttype.empty()) ttype = "keep_occupied";

    double cap_pct = compute_country_capitulation_pct(target_id);
    const bool target_is_human = is_human_controlled(target_id);
    const bool true_total_capitulation = (forced && cap_pct >= 100.0) || !ib->second.alive || (ib->second.current_cells == 0);
    if (are_allies(actor_id, target_id) && (ttype == "full_annex" || ttype == "make_colony")) {
        res["message"] = String::utf8("Нельзя аннексировать или сделать колонией союзника по военному блоку.");
        return res;
    }
    if (target_is_human && !true_total_capitulation) {
        if (ttype == "full_annex" || ttype == "make_colony") {
            res["message"] = String::utf8("Нельзя аннексировать или сделать колонией страну живого игрока без её полной 100% военной капитуляции.");
            return res;
        }
        // Peace with a live human player requires their explicit consent unless they fully capitulated!
        bool dup = false;
        for (const auto &p : pending_diplo_proposals) {
            if (p.status == 0 && p.actor_id == actor_id && p.target_id == target_id && p.action_type == "make_peace") {
                dup = true;
                break;
            }
        }
        if (!dup) {
            PendingDiploProposal prop;
            prop.id = next_diplo_prop_id++;
            prop.actor_id = actor_id;
            prop.target_id = target_id;
            prop.action_type = "make_peace";
            prop.summary_ru = "Заключить белый мир";
            prop.created_day = total_sim_days;
            prop.expires_day = total_sim_days + 30;
            prop.status = 0;
            pending_diplo_proposals.push_back(prop);
            geo_net_version++;
            geo_net_dirty = true;
        }
        res["ok"] = false;
        res["pending_consent"] = true;
        res["message"] = String::utf8(("Предложение о мире отправлено игроку за " + ib->second.name + " — ожидание подтверждения.").c_str());
        return res;
    }

    bool can_impose = forced || (cap_pct >= 70.0) || (!ib->second.alive);
    if (!can_impose && ttype != "white_peace") {
        res["message"] = String::utf8("Для навязывания условий мира требуется перевес не менее 70% или капитуляция врага.");
        return res;
    }
    if (!can_impose && ttype == "white_peace" && !target_is_human) {
        Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "make_peace");
        if (!bool(ev.get("accepted", false)) && cap_pct < 45.0) {
            res["message"] = String::utf8("Противник пока не готов к белому миру — добейтесь перевеса на фронте.");
            return res;
        }
    }

    CountryData &a = ia->second;
    CountryData &b = ib->second;
    std::string msg;

    if (ttype == "keep_occupied") {
        // Lock all occupied pixels to their current holder & align region ownership
        for (auto &rkv : regions) {
            RegionData &reg = rkv.second;
            int rx = std::clamp(static_cast<int>(reg.cx), 0, grid_w - 1);
            int ry = std::clamp(static_cast<int>(reg.cy), 0, grid_h - 1);
            int32_t cur_own = static_cast<int32_t>(cell_owner[static_cast<size_t>(ry) * grid_w + rx]);
            if ((reg.owner_id == target_id || reg.core_owner_id == target_id) && cur_own == actor_id) {
                reg.owner_id = actor_id;
                reg.core_owner_id = actor_id;
                reg.is_capital = false;
            } else if ((reg.owner_id == actor_id || reg.core_owner_id == actor_id) && cur_own == target_id) {
                reg.owner_id = target_id;
                reg.core_owner_id = target_id;
                reg.is_capital = false;
            }
        }
        // Transfer military bases standing on newly annexed cells
        for (auto &bkv : military_bases) {
            MilitaryBaseData &mb = bkv.second;
            int bx = std::clamp(static_cast<int>(mb.x), 0, grid_w - 1);
            int by = std::clamp(static_cast<int>(mb.y), 0, grid_h - 1);
            int32_t cur_own = static_cast<int32_t>(cell_owner[static_cast<size_t>(by) * grid_w + bx]);
            if (mb.owner_id == target_id && cur_own == actor_id) {
                mb.owner_id = actor_id;
                mb.host_country_id = actor_id;
            }
        }
        init_country_cell_counts();
        if (b.current_cells == 0) {
            b.alive = false;
            for (size_t ui = 0; ui < units.size();) {
                if (units.dense()[ui].country_id == target_id) units.erase_at(ui);
                else ++ui;
            }
        } else {
            ensure_country_capital_valid(target_id);
        }
        ensure_country_capital_valid(actor_id);
        a.starting_cells = std::max<uint32_t>(1u, a.current_cells);
        b.starting_cells = std::max<uint32_t>(1u, b.current_cells);
        msg = "Мирный договор: " + a.name + " присоединила занятые территории " + b.name + " и завершила войну.";
    } else if (ttype == "full_annex") {
        // Complete annexation of defeated state
        for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
            if (cell_owner[idx] == static_cast<uint16_t>(target_id)) {
                cell_owner[idx] = static_cast<uint16_t>(actor_id);
                mark_cell_dirty(static_cast<uint32_t>(idx), true);
            }
        }
        for (auto &rkv : regions) {
            if (rkv.second.owner_id == target_id || rkv.second.core_owner_id == target_id) {
                rkv.second.owner_id = actor_id;
                rkv.second.core_owner_id = actor_id;
                rkv.second.is_capital = false;
            }
        }
        for (auto &bkv : military_bases) {
            if (bkv.second.owner_id == target_id || bkv.second.host_country_id == target_id) {
                bkv.second.owner_id = actor_id;
                bkv.second.host_country_id = actor_id;
            }
        }
        for (size_t ui = 0; ui < units.size();) {
            if (units.dense()[ui].country_id == target_id) units.erase_at(ui);
            else ++ui;
        }
        merge_annexed_country_economy(actor_id, target_id, false);
        b.alive = false;
        b.overlord_id = 0;
        if (b.alliance_id > 0 && alliances.count(b.alliance_id)) {
            auto &ms = alliances[b.alliance_id].members;
            ms.erase(std::remove(ms.begin(), ms.end(), target_id), ms.end());
            b.alliance_id = 0;
        }
        init_country_cell_counts();
        a.starting_cells = std::max<uint32_t>(1u, a.current_cells);
        msg = "Мирный договор: полная аннексия — " + b.name + " полностью вошла в состав " + a.name + ".";
    } else if (ttype == "make_colony") {
        restore_war_borders_between(actor_id, target_id);
        b.alive = true;
        b.overlord_id = actor_id;
        b.autonomy = 30.0;
        b.rebellion_risk = 8.0;
        if (b.alliance_id > 0 && b.alliance_id != a.alliance_id && alliances.count(b.alliance_id)) {
            auto &ms = alliances[b.alliance_id].members;
            ms.erase(std::remove(ms.begin(), ms.end(), target_id), ms.end());
            b.alliance_id = 0;
        }
        if (std::find(a.mil_access_with.begin(), a.mil_access_with.end(), target_id) == a.mil_access_with.end()) {
            a.mil_access_with.push_back(target_id);
        }
        if (std::find(b.mil_access_with.begin(), b.mil_access_with.end(), actor_id) == b.mil_access_with.end()) {
            b.mil_access_with.push_back(actor_id);
        }
        init_country_cell_counts();
        ensure_country_capital_valid(target_id);
        a.starting_cells = std::max<uint32_t>(1u, a.current_cells);
        b.starting_cells = std::max<uint32_t>(1u, b.current_cells);
        msg = "Мирный договор: " + b.name + " стала зависимой колонией (марионеткой) государства " + a.name + ".";
    } else if (ttype == "regime_reparations") {
        restore_war_borders_between(actor_id, target_id);
        b.alive = true;
        b.government = a.government;
        b.stability = std::max(45.0, b.stability);
        const CountryEcoProfile *eb_rep = get_eco_ptr(target_id);
        int64_t avail_b = eb_rep ? eb_rep->treasury_cents : 0;
        int64_t want_rep = std::min(avail_b, std::max<int64_t>(15000LL, avail_b * 35 / 100));
        if (want_rep > 0) ledger_transfer_money(target_id, actor_id, want_rep);
        double paid = cents_to_double(want_rep);

        // Transfer up to 25% (max 6) units as war reparations
        std::vector<uint64_t> cand_units;
        for (const UnitData &u : units.dense()) {
            if (u.country_id == target_id && u.garrison_base_id == 0) {
                cand_units.push_back(u.id);
            }
        }
        std::sort(cand_units.begin(), cand_units.end(), [&](uint64_t u1, uint64_t u2) {
            const UnitData *p1 = units.find_ptr(u1);
            const UnitData *p2 = units.find_ptr(u2);
            return (p1 ? p1->attack : 0.0f) > (p2 ? p2->attack : 0.0f);
        });
        int32_t take_u = std::min<int32_t>(6, static_cast<int32_t>(cand_units.size()) / 4);
        for (int32_t i = 0; i < take_u; ++i) {
            UnitData *up = units.find_ptr(cand_units[i]);
            if (!up) continue;
            UnitData &u = *up;
            u.country_id = actor_id;
            u.lasso_order_id = 0;
            u.in_combat = false;
            u.target_unit_id = 0;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
            Vector2 free_p = find_free_spawn_cell_spiral(actor_id, u.domain, a.cap_x, a.cap_y, 2.2f);
            u.x = free_p.x;
            u.y = free_p.y;
            u.target_x = u.x;
            u.target_y = u.y;
            u.path_waypoints.clear();
        }
        // Transfer up to 2 tech blueprints
        int32_t transferred_techs = 0;
        for (const auto &tid : b.completed_techs) {
            if (!has_tech(a, tid)) {
                a.completed_techs.push_back(tid);
                transferred_techs++;
                if (transferred_techs >= 2) break;
            }
        }
        if (std::find(a.non_aggression_with.begin(), a.non_aggression_with.end(), target_id) == a.non_aggression_with.end()) {
            a.non_aggression_with.push_back(target_id);
        }
        if (std::find(b.non_aggression_with.begin(), b.non_aggression_with.end(), actor_id) == b.non_aggression_with.end()) {
            b.non_aggression_with.push_back(actor_id);
        }
        adjust_relations_internal(actor_id, target_id, 20.0);
        init_country_cell_counts();
        ensure_country_capital_valid(target_id);
        a.starting_cells = std::max<uint32_t>(1u, a.current_cells);
        b.starting_cells = std::max<uint32_t>(1u, b.current_cells);
        msg = "Мирный договор: в " + b.name + " установлена форма правления «" + gov_to_ru(a.government) +
              "», получены репарации (+" + std::to_string(static_cast<int>(std::round(std::max(150.0, paid)))) +
              " казны, техн.: " + std::to_string(transferred_techs) + ", див.: " + std::to_string(take_u) + ").";
    } else {
        // "white_peace"
        restore_war_borders_between(actor_id, target_id);
        if (std::find(a.non_aggression_with.begin(), a.non_aggression_with.end(), target_id) == a.non_aggression_with.end()) {
            a.non_aggression_with.push_back(target_id);
        }
        if (std::find(b.non_aggression_with.begin(), b.non_aggression_with.end(), actor_id) == b.non_aggression_with.end()) {
            b.non_aggression_with.push_back(actor_id);
        }
        init_country_cell_counts();
        ensure_country_capital_valid(actor_id);
        ensure_country_capital_valid(target_id);
        a.starting_cells = std::max<uint32_t>(1u, a.current_cells);
        b.starting_cells = std::max<uint32_t>(1u, b.current_cells);
        msg = "Белый мир: боевые действия между " + a.name + " и " + b.name + " остановлены, границы восстановлены.";
    }

    // Clear occupation flags, battles, captures, and pending conferences
    if (b.capital_occupied_by == actor_id) b.capital_occupied_by = 0;
    if (a.capital_occupied_by == target_id) a.capital_occupied_by = 0;

    for (auto it = active_battles.begin(); it != active_battles.end();) {
        bool rel = (it->second.attacker_id == actor_id && it->second.defender_id == target_id) ||
                   (it->second.attacker_id == target_id && it->second.defender_id == actor_id) ||
                   (!b.alive && (it->second.attacker_id == target_id || it->second.defender_id == target_id));
        if (rel) it = active_battles.erase(it);
        else ++it;
    }
    for (auto it = active_captures.begin(); it != active_captures.end();) {
        uint32_t idx = it->first;
        uint16_t own = (idx < cell_owner.size()) ? cell_owner[idx] : 0;
        bool rel = (it->second.capturer == static_cast<uint16_t>(actor_id) && own == static_cast<uint16_t>(target_id)) ||
                   (it->second.capturer == static_cast<uint16_t>(target_id) && own == static_cast<uint16_t>(actor_id)) ||
                   (!b.alive && (it->second.capturer == static_cast<uint16_t>(target_id) || own == static_cast<uint16_t>(target_id)));
        if (rel) {
            if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
            it = active_captures.erase(it);
        } else ++it;
    }

    pending_peace_conferences.erase(
        std::remove_if(pending_peace_conferences.begin(), pending_peace_conferences.end(),
                       [&](const PendingPeaceConference &pc) {
                           return (pc.winner_id == actor_id && pc.loser_id == target_id) ||
                                  (pc.winner_id == target_id && pc.loser_id == actor_id) ||
                                  (!b.alive && pc.loser_id == target_id);
                       }),
        pending_peace_conferences.end());

    // End war cleanly (and if target died, end all its remaining wars too!)
    end_war_internal(actor_id, target_id);
    if (!b.alive) {
        auto rem_wars = b.wars_with;
        for (int32_t oe : rem_wars) {
            end_war_internal(target_id, oe);
        }
    }

    relocate_stranded_units_after_border_change(actor_id, target_id);
    rebuild_region_cell_counts();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    recompute_supply_encirclements();
    mark_all_chunks_dirty(true);
    rebuild_nav_grid_full();
    regions_version++;
    palette_dirty = true;

    push_event("peace", msg, a.cap_x, a.cap_y, actor_id, target_id);
    res["ok"] = true;
    res["message"] = String::utf8(msg.c_str());
    res["treaty_type"] = treaty_type;
    return res;
}

Dictionary PixelWarSim::get_territory_deal_assets(int32_t country_id, int32_t partner_id) const {
    Dictionary out;
    auto ia = countries.find(country_id);
    auto ib = countries.find(partner_id);
    if (ia == countries.end() || ib == countries.end()) {
        out["valid"] = false;
        return out;
    }
    const CountryData &a = ia->second;
    const CountryData &b = ib->second;

    auto collect_side = [&](const CountryData &owner, const CountryData &other) -> Dictionary {
        Dictionary sd;
        sd["country_id"] = owner.id;
        sd["name"] = String::utf8(owner.name.c_str());
        sd["iso"] = String::utf8(owner.iso_code.c_str());
        sd["treasury"] = std::floor(std::max(0.0, owner.treasury));

        std::unordered_map<std::string, int32_t> ucnt;
        for (const UnitData &u : units.dense()) {
            if (u.country_id == owner.id) {
                ucnt[u.type_id]++;
            }
        }
        Array uarr;
        for (const auto &def : unit_catalog) {
            // Transferable military hardware (tanks, artillery, IFV, UAV, aviation, navy)
            if (def.id == "infantry" || def.id == "special_forces") continue;
            int32_t cnt = ucnt[def.id];
            if (cnt <= 0) continue;
            Dictionary ud;
            ud["type_id"] = String::utf8(def.id.c_str());
            ud["name"] = String::utf8(def.name.c_str());
            ud["count"] = cnt;
            ud["value"] = std::round(def.cost_treasury * 1.15);
            uarr.append(ud);
        }
        sd["units"] = uarr;

        Array tarr;
        for (const auto &tid : owner.completed_techs) {
            if (!has_tech(other, tid) && tech_index.count(tid)) {
                const TechDef &td = tech_catalog[tech_index.at(tid)];
                Dictionary td_dict;
                td_dict["id"] = String::utf8(td.id.c_str());
                td_dict["name"] = String::utf8(td.name.c_str());
                td_dict["value"] = std::round(260.0 + td.cost * 1.4);
                tarr.append(td_dict);
            }
        }
        sd["techs"] = tarr;
        return sd;
    };

    out["valid"] = true;
    out["at_war"] = are_at_war(country_id, partner_id);
    out["is_ally"] = are_allies(country_id, partner_id);
    out["relations"] = std::round(get_relations_internal(country_id, partner_id));
    out["proposer"] = collect_side(a, b);
    out["partner"] = collect_side(b, a);
    return out;
}

Dictionary PixelWarSim::preview_deal_lasso_polygon(int32_t proposer_cid, int32_t partner_cid,
                                                   const PackedVector2Array &polygon, const String &mode) const {
    Dictionary out;
    out["valid"] = false;
    out["give_cells"] = 0;
    out["take_cells"] = 0;
    out["give_has_capital"] = false;
    out["take_has_capital"] = false;
    out["give_region_ids"] = PackedInt32Array();
    out["take_region_ids"] = PackedInt32Array();
    out["give_summary"] = String();
    out["take_summary"] = String();
    if (!initialized || polygon.size() < 3 || proposer_cid <= 0 || partner_cid <= 0 || proposer_cid == partner_cid) {
        return out;
    }

    std::vector<float> vx, vy;
    vx.reserve(static_cast<size_t>(polygon.size()));
    vy.reserve(static_cast<size_t>(polygon.size()));
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < polygon.size(); ++i) {
        float px = std::clamp(polygon[i].x, 0.0f, static_cast<float>(grid_w - 1));
        float py = std::clamp(polygon[i].y, 0.0f, static_cast<float>(grid_h - 1));
        vx.push_back(px);
        vy.push_back(py);
        minx = std::min(minx, px); maxx = std::max(maxx, px);
        miny = std::min(miny, py); maxy = std::max(maxy, py);
    }
    if (vx.size() < 3) return out;

    const std::string mstr = mode.utf8().get_data();
    const bool want_give = (mstr == "give" || mstr == "auto" || mstr == "both");
    const bool want_take = (mstr == "take" || mstr == "auto" || mstr == "both");

    const int x0 = std::clamp(static_cast<int>(std::floor(minx)), 0, grid_w - 1);
    const int x1 = std::clamp(static_cast<int>(std::ceil(maxx)), 0, grid_w - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(miny)), 0, grid_h - 1);
    const int y1 = std::clamp(static_cast<int>(std::ceil(maxy)), 0, grid_h - 1);

    int32_t give_cells = 0;
    int32_t take_cells = 0;
    std::unordered_map<int32_t, int32_t> give_reg_hits;
    std::unordered_map<int32_t, int32_t> take_reg_hits;
    const uint16_t u_prop = static_cast<uint16_t>(proposer_cid);
    const uint16_t u_part = static_cast<uint16_t>(partner_cid);

    for (int y = y0; y <= y1; ++y) {
        const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        const float fy = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            const size_t idx = row_off + static_cast<size_t>(x);
            const uint16_t own = cell_owner[idx];
            if (own == 0) continue;
            if ((own == u_prop && want_give) || (own == u_part && want_take)) {
                if (point_in_polygon(static_cast<float>(x) + 0.5f, fy, vx, vy)) {
                    int32_t rid = static_cast<int32_t>(cell_region[idx]);
                    if (own == u_prop) {
                        give_cells++;
                        if (rid > 0) give_reg_hits[rid]++;
                    } else {
                        take_cells++;
                        if (rid > 0) take_reg_hits[rid]++;
                    }
                }
            }
        }
    }

    auto build_side = [&](int32_t owner_cid, int32_t cells_cnt,
                          const std::unordered_map<int32_t, int32_t> &hits,
                          PackedInt32Array &out_rids, bool &out_has_cap) -> String {
        out_has_cap = false;
        if (cells_cnt <= 0) return String();
        std::vector<const RegionData *> matched;
        for (const auto &rkv : regions) {
            const RegionData &r = rkv.second;
            if (r.owner_id != owner_cid) continue;
            bool center_in = point_in_polygon(r.cx, r.cy, vx, vy);
            auto hit_it = hits.find(r.id);
            bool hit_in = (hit_it != hits.end() && hit_it->second >= 6);
            if (center_in || hit_in) {
                matched.push_back(&r);
                if (r.is_capital && center_in) out_has_cap = true;
            }
        }
        std::sort(matched.begin(), matched.end(), [](const RegionData *a, const RegionData *b) {
            return a->population > b->population;
        });
        for (const RegionData *rp : matched) {
            out_rids.append(rp->id);
        }
        std::string sum;
        if (!matched.empty()) {
            sum = std::to_string(matched.size()) + " обл. (";
            const size_t show_n = std::min<size_t>(matched.size(), 3);
            for (size_t i = 0; i < show_n; ++i) {
                if (i > 0) sum += ", ";
                sum += matched[i]->city_name.empty() ? matched[i]->name : matched[i]->city_name;
            }
            if (matched.size() > show_n) sum += " +" + std::to_string(matched.size() - show_n);
            sum += ") | " + std::to_string(cells_cnt) + " кл.";
        } else {
            sum = "Участок на карте | " + std::to_string(cells_cnt) + " кл.";
        }
        return String::utf8(sum.c_str());
    };

    PackedInt32Array g_rids, t_rids;
    bool g_cap = false, t_cap = false;
    String g_sum = build_side(proposer_cid, give_cells, give_reg_hits, g_rids, g_cap);
    String t_sum = build_side(partner_cid, take_cells, take_reg_hits, t_rids, t_cap);

    out["valid"] = (give_cells > 0 || take_cells > 0);
    out["give_cells"] = give_cells;
    out["take_cells"] = take_cells;
    out["give_has_capital"] = g_cap;
    out["take_has_capital"] = t_cap;
    out["give_region_ids"] = g_rids;
    out["take_region_ids"] = t_rids;
    out["give_summary"] = g_sum;
    out["take_summary"] = t_sum;
    return out;
}

Dictionary PixelWarSim::evaluate_territory_deal(const Dictionary &deal) const {
    Dictionary out;
    out["valid"] = false;
    out["accepted"] = false;
    out["balance_pct"] = 50.0;
    out["breakdown_pop_gdp"] = 0.0;
    out["breakdown_buildings"] = 0.0;
    out["breakdown_resources"] = 0.0;
    out["breakdown_geo"] = 0.0;
    out["homeland_share_pct"] = 0.0;
    out["homeland_markup_mult"] = 1.0;
    out["base_land_value"] = 0.0;
    out["refusal_reason_ru"] = String();

    int32_t proposer_id = int32_t(deal.get("proposer_id", 0));
    int32_t target_id = int32_t(deal.get("target_id", 0));
    auto ia = countries.find(proposer_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end() || proposer_id == target_id || !ia->second.alive || !ib->second.alive) {
        out["summary"] = String::utf8("Выберите действующее государство для переговоров.");
        out["refusal_reason_ru"] = out["summary"];
        return out;
    }
    const CountryData &a = ia->second;
    const CountryData &b = ib->second;
    const CountryEcoProfile *ea = get_eco_ptr(proposer_id);
    const CountryEcoProfile *eb = get_eco_ptr(target_id);

    if (are_at_war(proposer_id, target_id)) {
        out["summary"] = String::utf8("Во время войны обмен землями недоступен — используйте Мирный договор.");
        out["refusal_reason_ru"] = out["summary"];
        return out;
    }

    auto extract_polygons = [](const Array &raw_polys) {
        std::vector<std::pair<std::vector<float>, std::vector<float>>> polys;
        for (int i = 0; i < raw_polys.size(); ++i) {
            Variant pv = raw_polys[i];
            std::vector<float> vx, vy;
            if (pv.get_type() == Variant::PACKED_VECTOR2_ARRAY) {
                PackedVector2Array arr = pv;
                for (int k = 0; k < arr.size(); ++k) { vx.push_back(arr[k].x); vy.push_back(arr[k].y); }
            } else if (pv.get_type() == Variant::ARRAY) {
                Array arr = pv;
                for (int k = 0; k < arr.size(); ++k) {
                    Variant pt = arr[k];
                    if (pt.get_type() == Variant::VECTOR2) {
                        Vector2 v = pt; vx.push_back(v.x); vy.push_back(v.y);
                    } else if (pt.get_type() == Variant::ARRAY) {
                        Array pa = pt;
                        if (pa.size() >= 2) { vx.push_back(float(pa[0])); vy.push_back(float(pa[1])); }
                    }
                }
            }
            if (vx.size() >= 3) polys.emplace_back(std::move(vx), std::move(vy));
        }
        return polys;
    };

    struct LandEvalResult {
        double base_val = 0.0;
        double val_pop_gdp = 0.0;
        double val_buildings = 0.0;
        double val_resources = 0.0;
        double val_geo = 0.0;
        int32_t cells = 0;
        int32_t core_cells = 0;
        int64_t pop_moved = 0;
        double gdp_moved = 0.0;
        int32_t regions_moved = 0;
        int32_t total_owner_regions = 0;
        int32_t coastal_moved = 0;
        int32_t total_owner_coastal = 0;
        double area_share = 0.0;
        double pop_share = 0.0;
        double gdp_share = 0.0;
        double max_share = 0.0;
        double core_share = 0.0;
        bool has_capital = false;
        Array names;
    };

    // Strategic commodities valued using LIVE world market prices!
    static constexpr uint16_t kValuableComms[] = {
        static_cast<uint16_t>(CommodityId::FUEL),
        static_cast<uint16_t>(CommodityId::COAL_CARBON),
        static_cast<uint16_t>(CommodityId::IRON),
        static_cast<uint16_t>(CommodityId::GOLD),
        static_cast<uint16_t>(CommodityId::PLATINUM),
        static_cast<uint16_t>(CommodityId::TITANIUM),
        static_cast<uint16_t>(CommodityId::PALLADIUM),
        static_cast<uint16_t>(CommodityId::RARE_EARTH_MIX),
        static_cast<uint16_t>(CommodityId::URANIUM),
        static_cast<uint16_t>(CommodityId::LITHIUM),
        static_cast<uint16_t>(CommodityId::COPPER),
        static_cast<uint16_t>(CommodityId::COBALT),
        static_cast<uint16_t>(CommodityId::NICKEL),
        static_cast<uint16_t>(CommodityId::TUNGSTEN),
    };

    auto eval_land = [&](int32_t owner_cid, const CountryData &owner, const CountryEcoProfile *owner_eco,
                         const Array &reg_arr, const Array &poly_arr) -> LandEvalResult {
        LandEvalResult res;
        int64_t tot_pop = 0;
        int32_t tot_fac = 0;
        int32_t tot_regs = 0;
        int32_t tot_coast = 0;
        for (const RegionData *rp : regions_dense) {
            if (!rp || rp->owner_id != owner_cid) continue;
            tot_pop += std::max<int64_t>(1, rp->population);
            tot_fac += std::max(0, rp->civ_factories + rp->mil_factories);
            tot_regs++;
            if (rp->is_coastal) tot_coast++;
        }
        tot_pop = std::max<int64_t>(1, tot_pop);
        res.total_owner_regions = tot_regs;
        res.total_owner_coastal = tot_coast;

        // Annual country fiscal baseline in treasury units (8-14 yr payback!)
        double daily_tax_u = (owner_eco && owner_eco->daily_tax_cents > 0)
            ? cents_to_double(owner_eco->daily_tax_cents)
            : std::max(6.0, std::sqrt(std::max(1.0, owner.gdp_billions)) * 2.6 + owner.gdp_billions * 0.045);
        double annual_country_tax = std::max(daily_tax_u * 365.0, std::max(1500.0, owner.gdp_billions * 18.0));

        // National mineral endowment capitalized over 4 years at live world market spot prices
        double country_mineral_pool = 0.0;
        if (owner_eco) {
            for (uint16_t cid_m : kValuableComms) {
                int32_t rich = owner_eco->deposit_richness[cid_m];
                if (rich <= 0) continue;
                double spot_u = std::max(0.5, cents_to_double(world_market.spot_price_cents[cid_m]));
                country_mineral_pool += (static_cast<double>(rich) * 0.045) * spot_u * 365.0 * 3.5;
            }
        }
        // Cap extreme outlier minerals so poor border parcels stay grounded while rich deposits remain high-value
        country_mineral_pool = std::clamp(country_mineral_pool, 0.0, std::max(45000.0, owner.gdp_billions * 240.0));

        std::unordered_set<int32_t> whole_reg_set;
        std::unordered_map<int32_t, int32_t> hit_cells_by_reg;
        std::unordered_set<int32_t> center_hit_regs;

        for (int i = 0; i < reg_arr.size(); ++i) {
            int32_t rid = int32_t(reg_arr[i]);
            auto rit = regions.find(rid);
            if (rit == regions.end() || rit->second.owner_id != owner_cid) continue;
            whole_reg_set.insert(rid);
        }
        if (!whole_reg_set.empty()) {
            const uint16_t u_own = static_cast<uint16_t>(owner_cid);
            for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
                if (cell_owner[idx] != u_own) continue;
                int32_t rid = static_cast<int32_t>(cell_region[idx]);
                if (whole_reg_set.count(rid)) {
                    hit_cells_by_reg[rid]++;
                    res.cells++;
                }
            }
        }

        // Rasterize EVERY lasso polygon pixel directly onto its region_id (ZERO lasso bypass!)
        auto polys = extract_polygons(poly_arr);
        std::unordered_set<uint32_t> extra_px;
        int32_t unmapped_px = 0;
        const uint16_t u_own = static_cast<uint16_t>(owner_cid);
        for (const auto &poly : polys) {
            const auto &vx = poly.first;
            const auto &vy = poly.second;
            float minx = vx[0], maxx = vx[0], miny = vy[0], maxy = vy[0];
            for (size_t k = 1; k < vx.size(); ++k) {
                minx = std::min(minx, vx[k]); maxx = std::max(maxx, vx[k]);
                miny = std::min(miny, vy[k]); maxy = std::max(maxy, vy[k]);
            }
            int x0 = std::clamp(static_cast<int>(std::floor(minx)), 0, grid_w - 1);
            int x1 = std::clamp(static_cast<int>(std::ceil(maxx)), 0, grid_w - 1);
            int y0 = std::clamp(static_cast<int>(std::floor(miny)), 0, grid_h - 1);
            int y1 = std::clamp(static_cast<int>(std::ceil(maxy)), 0, grid_h - 1);
            for (int y = y0; y <= y1; ++y) {
                const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
                const float fy = static_cast<float>(y) + 0.5f;
                for (int x = x0; x <= x1; ++x) {
                    const uint32_t idx = static_cast<uint32_t>(row_off + static_cast<size_t>(x));
                    if (cell_owner[idx] != u_own) continue;
                    int32_t rid = static_cast<int32_t>(cell_region[idx]);
                    if (whole_reg_set.count(rid)) continue;
                    if (point_in_polygon(static_cast<float>(x) + 0.5f, fy, vx, vy)) {
                        if (extra_px.insert(idx).second) {
                            res.cells++;
                            if (rid > 0) hit_cells_by_reg[rid]++;
                            else unmapped_px++;
                        }
                    }
                }
            }
            for (const RegionData *rp : regions_dense) {
                if (!rp || rp->owner_id != owner_cid || whole_reg_set.count(rp->id)) continue;
                if (point_in_polygon(rp->cx, rp->cy, vx, vy)) {
                    center_hit_regs.insert(rp->id);
                    if (hit_cells_by_reg.find(rp->id) == hit_cells_by_reg.end()) {
                        hit_cells_by_reg[rp->id] = std::max<int32_t>(1, static_cast<int32_t>(rp->cell_count / 2));
                    }
                }
            }
        }

        // Value EVERY affected region strictly by its transferred fraction (whole or partial lasso!)
        const double avg_fac = static_cast<double>(std::max(1, tot_fac)) / static_cast<double>(std::max(1, tot_regs));
        for (const auto &hkv : hit_cells_by_reg) {
            const RegionData *rp = get_region_ptr(hkv.first);
            if (!rp || rp->owner_id != owner_cid) continue;
            const RegionData &r = *rp;
            const bool is_whole = whole_reg_set.count(r.id) > 0;
            const bool cap_center = center_hit_regs.count(r.id) > 0;
            const double raw_frac = is_whole
                ? 1.0
                : std::clamp(static_cast<double>(hkv.second) / static_cast<double>(std::max<uint32_t>(1u, r.cell_count)), 0.0, 1.0);
            // If city center or >= 55% of region is taken by lasso, cmd_execute transfers the region ownership too -> value full buildings!
            const double city_frac = (is_whole || cap_center || raw_frac >= 0.55) ? 1.0 : raw_frac;
            const bool is_core = (r.core_owner_id == 0 || r.core_owner_id == owner_cid);

            if (r.is_capital && (is_whole || cap_center || raw_frac >= 0.20)) {
                res.has_capital = true;
            }
            if (is_whole || cap_center || raw_frac >= 0.55) {
                res.regions_moved++;
                if (r.is_coastal) res.coastal_moved++;
                res.names.append(String::utf8((r.name + " (г. " + r.city_name + ")").c_str()));
            }
            if (is_core) {
                res.core_cells += hkv.second;
            }

            const double r_pop = static_cast<double>(r.population) * city_frac;
            const double pop_w = static_cast<double>(r.population) / static_cast<double>(tot_pop);
            const double fac_w = (static_cast<double>(r.civ_factories + r.mil_factories) + 0.5) / (avg_fac + 0.5);
            const double econ_share = std::clamp(pop_w * (0.65 + 0.35 * std::clamp(fac_w, 0.3, 3.0)), 0.001, 1.0);
            res.pop_moved += static_cast<int64_t>(std::llround(r_pop));
            res.gdp_moved += owner.gdp_billions * econ_share * city_frac;

            // 1. Population & 10-12 Year Annual GDP/Tax Payback
            const double payback_yrs = is_core ? 11.5 : 7.0;
            const double reg_annual_tax = annual_country_tax * econ_share;
            const double v_pop = (r_pop / 100000.0) * (is_core ? 175.0 : 105.0);
            const double v_gdp = reg_annual_tax * payback_yrs * city_frac;
            res.val_pop_gdp += (v_pop + v_gdp);

            // 2. Full Replacement Cost of Infrastructure, Industry & Defense
            const double v_bld = (
                static_cast<double>(r.civ_factories) * 1100.0 +
                static_cast<double>(r.mil_factories) * 1550.0 +
                static_cast<double>(r.dockyards) * 1400.0 +
                static_cast<double>(r.power_plants) * 560.0 +
                static_cast<double>(r.housing_districts) * 165.0 +
                static_cast<double>(r.infrastructure) * 320.0 +
                static_cast<double>(r.bunkers) * 480.0 +
                static_cast<double>(r.aa_batteries) * 650.0 +
                static_cast<double>(r.shelters) * 280.0 +
                static_cast<double>(r.nuclear_silos) * 14000.0
            ) * city_frac;
            res.val_buildings += v_bld;

            // 3. Deposits & Strategic Commodities (live market spot valuation + local mines!)
            const double v_sites = (
                static_cast<double>(r.oil_wells) * 880.0 +
                static_cast<double>(r.steel_mines) * 760.0 +
                static_cast<double>(r.tungsten_mines) * 1250.0 +
                static_cast<double>(r.uranium_mines) * 2600.0 +
                static_cast<double>(r.farms) * 240.0
            ) * std::max(raw_frac, city_frac * 0.75);
            const double v_minerals = (country_mineral_pool / static_cast<double>(std::max(1, tot_regs))) * raw_frac;
            res.val_resources += (v_sites + v_minerals);

            // 4. Geostrategic Value (Ports, Megacities, Fortified Hubs, Capital)
            double v_geo = 0.0;
            if (r.is_coastal) {
                v_geo += (tot_coast <= 2 ? 7500.0 : 2400.0) * std::max(raw_frac, city_frac);
            }
            if (r.population >= 4000000LL) v_geo += 4800.0 * city_frac;
            else if (r.population >= 1500000LL) v_geo += 1800.0 * city_frac;
            if (r.bunkers + r.aa_batteries >= 3) v_geo += 1400.0 * city_frac;
            if (r.is_capital && (is_whole || cap_center || raw_frac >= 0.20)) v_geo += 95000.0;
            res.val_geo += v_geo;
        }

        if (unmapped_px > 0) {
            const float sc = grid_scale_factor();
            res.val_pop_gdp += static_cast<double>(unmapped_px) * (35.0 / std::max(0.5, static_cast<double>(sc * sc)));
        }

        const double owner_cells = static_cast<double>(std::max<uint32_t>(1u, owner.current_cells));
        res.area_share = std::clamp(static_cast<double>(res.cells) / owner_cells, 0.0, 1.0);
        res.pop_share = std::clamp(static_cast<double>(res.pop_moved) / static_cast<double>(tot_pop), 0.0, 1.0);
        res.gdp_share = std::clamp(res.gdp_moved / std::max(1.0, owner.gdp_billions), 0.0, 1.0);
        res.max_share = std::max({res.area_share, res.pop_share, res.gdp_share});
        res.core_share = std::clamp(static_cast<double>(res.core_cells) / owner_cells, 0.0, 1.0);
        if (res.core_cells > 0 && res.core_share < res.max_share) {
            // Core homeland share respects population/GDP weight too!
            double core_ratio = static_cast<double>(res.core_cells) / static_cast<double>(std::max(1, res.cells));
            res.core_share = std::max(res.core_share, res.max_share * core_ratio);
        }

        res.base_val = res.val_pop_gdp + res.val_buildings + res.val_resources + res.val_geo;
        return res;
    };

    LandEvalResult give_land = eval_land(proposer_id, a, ea, deal.get("give_regions", Array()), deal.get("give_polygons", Array()));
    LandEvalResult take_land = eval_land(target_id, b, eb, deal.get("take_regions", Array()), deal.get("take_polygons", Array()));

    const double raw_give_money = std::max(0.0, double(deal.get("give_money", 0.0)));
    const double raw_take_money = std::max(0.0, double(deal.get("take_money", 0.0)));
    const bool insufficient_proposer_cash = (raw_give_money > std::max(0.0, a.treasury) + 1.0);
    const double give_money = std::min(raw_give_money, std::max(0.0, a.treasury));
    const double take_money = std::min(raw_take_money, std::max(0.0, b.treasury));

    auto eval_units = [&](int32_t owner_cid, const Dictionary &udict) -> double {
        double uv = 0.0;
        std::unordered_map<std::string, int32_t> avail;
        for (const UnitData &u : units.dense()) {
            if (u.country_id == owner_cid) avail[u.type_id]++;
        }
        Array keys = udict.keys();
        for (int i = 0; i < keys.size(); ++i) {
            std::string tid = String(keys[i]).utf8().get_data();
            int32_t req = std::clamp(int32_t(udict[keys[i]]), 0, avail[tid]);
            if (req > 0 && unit_index.count(tid)) {
                uv += static_cast<double>(req) * unit_catalog[unit_index.at(tid)].cost_treasury * 1.15;
            }
        }
        return uv;
    };
    double give_units_val = eval_units(proposer_id, deal.get("give_units", Dictionary()));
    double take_units_val = eval_units(target_id, deal.get("take_units", Dictionary()));

    auto eval_techs = [&](const CountryData &giver, const CountryData &recv, const Array &tarr) -> double {
        double tv = 0.0;
        for (int i = 0; i < tarr.size(); ++i) {
            std::string tid = String(tarr[i]).utf8().get_data();
            if (has_tech(giver, tid) && !has_tech(recv, tid) && tech_index.count(tid)) {
                tv += 450.0 + tech_catalog[tech_index.at(tid)].cost * 2.2;
            }
        }
        return tv;
    };
    double give_techs_val = eval_techs(a, b, deal.get("give_techs", Array()));
    double take_techs_val = eval_techs(b, a, deal.get("take_techs", Array()));

    // Progressive Homeland Resistance Multiplier for Seller's Land!
    const double share = take_land.max_share;
    const double core_frac = (take_land.cells > 0)
        ? (static_cast<double>(take_land.core_cells) / static_cast<double>(take_land.cells))
        : 0.0;
    const bool is_vassal = (b.overlord_id == proposer_id);
    const bool is_colony_only = (take_land.cells > 0 && core_frac < 0.25);

    double homeland_mult = 1.0;
    if (take_land.cells > 0) {
        if (share <= 0.03) {
            homeland_mult = 1.0;
        } else if (share <= 0.10) {
            double t = (share - 0.03) / 0.07;
            homeland_mult = 2.0 + t * 1.5; // 2.0 .. 3.5
        } else if (share <= 0.25) {
            double t = (share - 0.10) / 0.15;
            homeland_mult = 5.0 + t * 7.0; // 5.0 .. 12.0
        } else {
            homeland_mult = 15.0 + (share - 0.25) * 42.0; // 15.0 .. 46.5+
        }
        if (is_colony_only) {
            homeland_mult = 1.0 + (homeland_mult - 1.0) * 0.45; // Non-core / colonial outskirts easier to trade
        } else if (is_vassal) {
            homeland_mult = 1.0 + (homeland_mult - 1.0) * 0.60;
        }
    }

    // Fair land-for-land swap softens the emotional sovereignty surcharge proportionally!
    const bool fair_land_swap = (take_land.base_val > 1.0 && give_land.base_val >= take_land.base_val * 0.72);
    double eff_homeland_mult = homeland_mult;
    if (fair_land_swap && share <= 0.35) {
        eff_homeland_mult = std::min(homeland_mult, 1.35);
    }

    const double weighted_take_land = take_land.base_val * eff_homeland_mult;
    const double offer_val = give_land.base_val + give_money + give_units_val + give_techs_val;
    const double request_val = weighted_take_land + take_money + take_units_val + take_techs_val;

    // Relations, wartime & fiscal-crisis adjustments
    const double rel = get_relations_internal(proposer_id, target_id);
    const bool in_fiscal_crisis = (eb && (eb->default_count > 0 || eb->credit_rating <= 2 || eb->daily_net_cents < -12000LL)) ||
                                  (b.treasury < 140.0 && b.daily_income < 0.0);
    const bool b_losing_war = (!b.wars_with.empty() && compute_country_capitulation_pct(target_id) >= 45.0);
    const bool b_near_collapse = (!b.wars_with.empty() && compute_country_capitulation_pct(target_id) >= 65.0);

    double rel_mult = 1.12;
    if (is_vassal) rel_mult = 0.78;
    else if (are_allies(proposer_id, target_id)) rel_mult = 0.85;
    else if (rel >= 45.0) rel_mult = 0.90;
    else if (rel >= 20.0) rel_mult = 0.98;
    else if (rel <= -25.0) rel_mult = 1.50;
    else if (rel < 0.0) rel_mult = 1.25;

    // Severe fiscal crisis makes selling 1-2 small border parcels easier, NEVER large core regions!
    if (in_fiscal_crisis && take_land.cells > 0 && share <= 0.08) {
        rel_mult *= 0.74;
    } else if (b_losing_war && take_land.cells > 0 && share <= 0.12) {
        rel_mult *= 0.80;
    }
    const double required_offer = request_val * rel_mult;

    // Hard Sovereign Refusal Rules (AI never sells core homeland/capital/sole port for cash!)
    const bool full_annex_blocked = (take_land.cells > 0 && (static_cast<uint32_t>(take_land.cells) >= b.current_cells ||
                                     (take_land.total_owner_regions <= 1 && take_land.regions_moved >= 1) ||
                                     take_land.area_share >= 0.92)) ||
                                    (give_land.cells > 0 && static_cast<uint32_t>(give_land.cells) >= a.current_cells);
    const bool sole_port_blocked = (take_land.total_owner_coastal > 0 &&
                                    take_land.coastal_moved >= take_land.total_owner_coastal &&
                                    give_land.coastal_moved == 0);
    const bool core_mass_sale_blocked = (take_land.core_share > 0.25 && !is_colony_only && !fair_land_swap && !b_near_collapse);
    const bool mid_core_crisis_blocked = (take_land.core_share > 0.12 && !is_colony_only && !fair_land_swap &&
                                          !in_fiscal_crisis && !b_losing_war && !is_vassal && rel < 45.0);
    const bool hostile_land_blocked = (take_land.cells > 0 && share > 0.05 && rel <= -25.0 && !fair_land_swap);

    bool accepted = false;
    const bool target_is_human = is_human_controlled(target_id);
    std::string summary;
    std::string refusal_reason;

    if (offer_val < 1.0 && request_val < 1.0) {
        summary = "Обведите лассо территории на карте (Отдать / Взять) либо укажите деньги, технику или технологии.";
    } else if (insufficient_proposer_cash) {
        refusal_reason = "Недостаточно средств в вашей казне для указанной суммы предложения.";
        summary = refusal_reason;
    } else if (full_annex_blocked) {
        refusal_reason = b.name + " не может отдать последний регион или всю свою территорию — оставьте хотя бы один регион.";
        summary = refusal_reason;
    } else if (target_is_human) {
        accepted = true;
        summary = "Игрок за " + b.name + " получит ваш запрос с подсвеченной зоной на карте и сам решит: принять или отклонить.";
    } else if (take_land.has_capital) {
        refusal_reason = b.name + " (ИИ) категорически отказывается продавать свою столицу в мирной сделке.";
        summary = refusal_reason;
    } else if (sole_port_blocked) {
        refusal_reason = b.name + " (ИИ) отказывается продавать единственный выход к морю и портовую инфраструктуру.";
        summary = refusal_reason;
    } else if (core_mass_sale_blocked) {
        char pbuf[64];
        std::snprintf(pbuf, sizeof(pbuf), "%.1f", share * 100.0);
        refusal_reason = b.name + " (ИИ) категорически отказывается продавать " + std::string(pbuf) +
                         "% национальной территории за деньги — суверенная земля не продаётся без равноценного обмена.";
        summary = refusal_reason;
    } else if (hostile_land_blocked) {
        refusal_reason = b.name + " (ИИ) отказывается уступать территории враждебному государству (отношения слишком низкие).";
        summary = refusal_reason;
    } else if (mid_core_crisis_blocked && offer_val < required_offer * 1.15) {
        char pbuf[64];
        std::snprintf(pbuf, sizeof(pbuf), "%.1f", share * 100.0);
        refusal_reason = b.name + " (ИИ) не продаёт " + std::string(pbuf) +
                         "% своей страны без острого кризиса или союзных отношений (дефицит ~" +
                         std::to_string(static_cast<int64_t>(std::llround(std::max(0.0, required_offer * 1.15 - offer_val)))) + ").";
        summary = refusal_reason;
    } else if (request_val < 1.0 && offer_val >= 1.0) {
        accepted = true;
        summary = b.name + " с готовностью примет безвозмездную передачу территорий и ресурсов.";
    } else if (offer_val >= required_offer * 0.97) {
        accepted = true;
        if (in_fiscal_crisis && take_land.cells > 0) {
            summary = b.name + " испытывает острый дефицит казны и готова продать указанный участок на ваших условиях.";
        } else {
            summary = (offer_val >= required_offer * 1.15)
                ? (b.name + " считает сделку очень выгодной и подпишет договор.")
                : (b.name + " считает условия равноценными и готова подписать сделку.");
        }
    } else {
        int64_t deficit = static_cast<int64_t>(std::llround(std::max(1.0, required_offer - offer_val)));
        refusal_reason = b.name + " (ИИ) откажется: цена не покрывает стоимость земли и наценку за суверенитет (дефицит ~" +
                         std::to_string(deficit) + ").";
        summary = refusal_reason;
    }

    double bal_pct = 50.0;
    if (core_mass_sale_blocked || take_land.has_capital || sole_port_blocked || full_annex_blocked) {
        bal_pct = 0.0;
    } else if (offer_val + required_offer > 1.0) {
        bal_pct = std::clamp(100.0 * offer_val / (offer_val + required_offer), 0.0, 100.0);
    }

    out["valid"] = (offer_val >= 1.0 || request_val >= 1.0) && !full_annex_blocked && !insufficient_proposer_cash &&
                   (target_is_human || (!take_land.has_capital && !sole_port_blocked));
    out["target_is_human"] = target_is_human;
    out["accepted"] = accepted;
    out["offer_value"] = std::round(offer_val);
    out["request_value"] = std::round(request_val);
    out["required_offer"] = std::round(required_offer);
    out["balance_pct"] = std::round(bal_pct);
    out["give_cells"] = give_land.cells;
    out["take_cells"] = take_land.cells;
    out["give_region_names"] = give_land.names;
    out["take_region_names"] = take_land.names;
    out["breakdown_pop_gdp"] = std::round(take_land.val_pop_gdp);
    out["breakdown_buildings"] = std::round(take_land.val_buildings);
    out["breakdown_resources"] = std::round(take_land.val_resources);
    out["breakdown_geo"] = std::round(take_land.val_geo);
    out["base_land_value"] = std::round(take_land.base_val);
    out["homeland_share_pct"] = std::round(share * 1000.0) / 10.0;
    out["homeland_markup_mult"] = std::round(eff_homeland_mult * 100.0) / 100.0;
    out["refusal_reason_ru"] = String::utf8(refusal_reason.c_str());
    out["summary"] = String::utf8(summary.c_str());
    return out;
}

Dictionary PixelWarSim::cmd_execute_territory_deal(const Dictionary &deal, bool force_accept) {
    Dictionary res;
    res["ok"] = false;
    Dictionary eval = evaluate_territory_deal(deal);
    if (!bool(eval.get("valid", false))) {
        res["message"] = eval.get("summary", String::utf8("Некорректные условия сделки."));
        return res;
    }
    int32_t proposer_id = int32_t(deal.get("proposer_id", 0));
    int32_t target_id = int32_t(deal.get("target_id", 0));
    CountryData &a = countries[proposer_id];
    CountryData &b = countries[target_id];

    if (is_human_controlled(target_id) && !force_accept) {
        res["message"] = String::utf8("Сделка с живым игроком требует его явного подтверждения в окне входящего предложения.");
        res["requires_human_consent"] = true;
        return res;
    }
    if (!force_accept && !bool(eval.get("accepted", false))) {
        res["message"] = eval.get("summary", String::utf8("Партнёр отклонил предложение."));
        return res;
    }

    auto extract_polygons = [](const Array &raw_polys) {
        std::vector<std::pair<std::vector<float>, std::vector<float>>> polys;
        for (int i = 0; i < raw_polys.size(); ++i) {
            Variant pv = raw_polys[i];
            std::vector<float> vx, vy;
            if (pv.get_type() == Variant::PACKED_VECTOR2_ARRAY) {
                PackedVector2Array arr = pv;
                for (int k = 0; k < arr.size(); ++k) { vx.push_back(arr[k].x); vy.push_back(arr[k].y); }
            } else if (pv.get_type() == Variant::ARRAY) {
                Array arr = pv;
                for (int k = 0; k < arr.size(); ++k) {
                    Variant pt = arr[k];
                    if (pt.get_type() == Variant::VECTOR2) {
                        Vector2 v = pt; vx.push_back(v.x); vy.push_back(v.y);
                    } else if (pt.get_type() == Variant::ARRAY) {
                        Array pa = pt;
                        if (pa.size() >= 2) { vx.push_back(float(pa[0])); vy.push_back(float(pa[1])); }
                    }
                }
            }
            if (vx.size() >= 3) polys.emplace_back(std::move(vx), std::move(vy));
        }
        return polys;
    };

    auto transfer_land = [&](int32_t from_cid, int32_t to_cid, const Array &reg_arr, const Array &poly_arr) {
        std::unordered_set<int32_t> reg_set;
        for (int i = 0; i < reg_arr.size(); ++i) {
            int32_t rid = int32_t(reg_arr[i]);
            auto rit = regions.find(rid);
            if (rit != regions.end() && rit->second.owner_id == from_cid) {
                reg_set.insert(rid);
                rit->second.owner_id = to_cid;
                rit->second.core_owner_id = to_cid;
                rit->second.is_capital = false;
            }
        }
        if (!reg_set.empty()) {
            for (int32_t rid : reg_set) net_dirty_regions.insert(rid);
            for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
                if (cell_owner[idx] == static_cast<uint16_t>(from_cid) && reg_set.count(static_cast<int32_t>(cell_region[idx]))) {
                    cell_owner[idx] = static_cast<uint16_t>(to_cid);
                    clear_cell_capture(static_cast<uint32_t>(idx));
                    mark_cell_dirty(static_cast<uint32_t>(idx), true);
                }
            }
        }
        auto polys = extract_polygons(poly_arr);
        std::unordered_map<int32_t, int32_t> flipped_by_reg;
        for (const auto &poly : polys) {
            const auto &vx = poly.first;
            const auto &vy = poly.second;
            float minx = vx[0], maxx = vx[0], miny = vy[0], maxy = vy[0];
            for (size_t k = 1; k < vx.size(); ++k) {
                minx = std::min(minx, vx[k]); maxx = std::max(maxx, vx[k]);
                miny = std::min(miny, vy[k]); maxy = std::max(maxy, vy[k]);
            }
            int x0 = std::clamp(static_cast<int>(std::floor(minx)), 0, grid_w - 1);
            int x1 = std::clamp(static_cast<int>(std::ceil(maxx)), 0, grid_w - 1);
            int y0 = std::clamp(static_cast<int>(std::floor(miny)), 0, grid_h - 1);
            int y1 = std::clamp(static_cast<int>(std::ceil(maxy)), 0, grid_h - 1);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    uint32_t idx = static_cast<uint32_t>(y) * static_cast<uint32_t>(grid_w) + static_cast<uint32_t>(x);
                    if (cell_owner[idx] != static_cast<uint16_t>(from_cid)) continue;
                    if (point_in_polygon(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, vx, vy)) {
                        cell_owner[idx] = static_cast<uint16_t>(to_cid);
                        clear_cell_capture(idx);
                        mark_cell_dirty(idx, true);
                        int32_t crid = static_cast<int32_t>(cell_region[idx]);
                        if (crid > 0) flipped_by_reg[crid]++;
                    }
                }
            }
            // Align region ownership when city center OR majority (>= 55%) of region cells transferred!
            for (auto &rkv : regions) {
                RegionData &reg = rkv.second;
                if (reg.owner_id != from_cid) continue;
                int rx = std::clamp(static_cast<int>(reg.cx), 0, grid_w - 1);
                int ry = std::clamp(static_cast<int>(reg.cy), 0, grid_h - 1);
                bool center_flipped = (cell_owner[static_cast<size_t>(ry) * static_cast<size_t>(grid_w) + static_cast<size_t>(rx)] == static_cast<uint16_t>(to_cid));
                auto fit = flipped_by_reg.find(reg.id);
                bool majority_flipped = (fit != flipped_by_reg.end() && reg.cell_count > 0 &&
                                         fit->second * 100 >= static_cast<int32_t>(reg.cell_count) * 55);
                if (center_flipped || majority_flipped) {
                    reg.owner_id = to_cid;
                    reg.core_owner_id = to_cid;
                    reg.is_capital = false;
                    net_dirty_regions.insert(reg.id);
                }
            }
        }
    };

    // 1. Atomic Land Transfers
    transfer_land(proposer_id, target_id, deal.get("give_regions", Array()), deal.get("give_polygons", Array()));
    transfer_land(target_id, proposer_id, deal.get("take_regions", Array()), deal.get("take_polygons", Array()));

    // 2. Money Transfers (strict double-entry ledger!)
    const CountryEcoProfile *ea_td = get_eco_ptr(proposer_id);
    const CountryEcoProfile *eb_td = get_eco_ptr(target_id);
    int64_t give_c = std::clamp<int64_t>(double_to_cents(double(deal.get("give_money", 0.0))), 0, ea_td ? ea_td->treasury_cents : 0);
    int64_t take_c = std::clamp<int64_t>(double_to_cents(double(deal.get("take_money", 0.0))), 0, eb_td ? eb_td->treasury_cents : 0);
    if (give_c > 0) ledger_transfer_money(proposer_id, target_id, give_c);
    if (take_c > 0) ledger_transfer_money(target_id, proposer_id, take_c);

    // 3. Military Equipment Transfers
    auto transfer_units = [&](int32_t from_cid, int32_t to_cid, const Dictionary &udict) {
        const CountryData &recv = countries[to_cid];
        Array keys = udict.keys();
        for (int i = 0; i < keys.size(); ++i) {
            std::string tid = String(keys[i]).utf8().get_data();
            int32_t need = int32_t(udict[keys[i]]);
            if (need <= 0) continue;
            for (UnitData &u : units.dense()) {
                if (need <= 0) break;
                if (u.country_id == from_cid && u.type_id == tid) {
                    u.country_id = to_cid;
                    u.lasso_order_id = 0;
                    u.garrison_base_id = 0;
                    u.heading_to_base_id = 0;
                    u.in_combat = false;
                    if (u.domain == 2) {
                        Vector2 wp = find_country_naval_water_spawn(to_cid, recv.cap_x, recv.cap_y);
                        u.x = wp.x;
                        u.y = wp.y;
                        u.target_x = wp.x;
                        u.target_y = wp.y;
                    } else if (u.domain == 0) {
                        Vector2 lp = find_free_spawn_cell_spiral(to_cid, 0, recv.cap_x, recv.cap_y, 2.0f);
                        if (!is_strict_land_cell(static_cast<int32_t>(std::round(lp.x)), static_cast<int32_t>(std::round(lp.y)))) {
                            lp = find_strict_country_land_cell(to_cid, recv.cap_x, recv.cap_y, true, true);
                        }
                        u.x = lp.x;
                        u.y = lp.y;
                        u.target_x = lp.x;
                        u.target_y = lp.y;
                        u.group_goal_x = lp.x;
                        u.group_goal_y = lp.y;
                    } else {
                        u.x = recv.cap_x;
                        u.y = recv.cap_y;
                        u.target_x = recv.cap_x;
                        u.target_y = recv.cap_y;
                    }
                    u.path_waypoints.clear();
                    need--;
                }
            }
        }
    };
    transfer_units(proposer_id, target_id, deal.get("give_units", Dictionary()));
    transfer_units(target_id, proposer_id, deal.get("take_units", Dictionary()));

    // 4. Technology Blueprint Transfers
    auto transfer_techs = [&](const CountryData &giver, CountryData &recv, const Array &tarr) {
        for (int i = 0; i < tarr.size(); ++i) {
            std::string tid = String(tarr[i]).utf8().get_data();
            if (has_tech(giver, tid) && !has_tech(recv, tid)) {
                recv.completed_techs.push_back(tid);
            }
        }
    };
    transfer_techs(a, b, deal.get("give_techs", Array()));
    transfer_techs(b, a, deal.get("take_techs", Array()));

    // 5. Recompute capitals, cell counts, neighbors, supply, and dirty GPU chunks cleanly
    init_country_cell_counts();
    ensure_country_capital_valid(proposer_id);
    ensure_country_capital_valid(target_id);
    a.starting_cells = std::max<uint32_t>(1u, a.current_cells);
    b.starting_cells = std::max<uint32_t>(1u, b.current_cells);
    relocate_stranded_units_after_border_change(proposer_id, target_id);
    rebuild_region_cell_counts();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    recompute_supply_encirclements();
    mark_all_chunks_dirty(true);
    rebuild_nav_grid_full();
    regions_version++;
    palette_dirty = true;
    adjust_relations_internal(proposer_id, target_id, 12.0);

    std::string ok_msg = "Территориальная сделка: " + a.name + " и " + b.name + " подписали соглашение об обмене.";
    push_event("diplomacy", ok_msg, a.cap_x, a.cap_y, proposer_id, target_id);
    res["ok"] = true;
    res["message"] = String::utf8(ok_msg.c_str());
    return res;
}

Dictionary PixelWarSim::get_un_and_charters_info(int32_t country_id) const {
    Dictionary out;
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return out;
    const CountryData &me = cit->second;

    out["aggression_infamy"] = std::round(me.aggression_infamy);
    out["un_sanctions_days"] = me.un_sanctions_days;
    out["npt_isolation_days"] = me.npt_isolation_days;
    out["nato_sanctions_days"] = me.nato_sanctions_days;
    out["csto_exercise_bonus_days"] = me.csto_exercise_bonus_days;
    out["player_pp"] = static_cast<int32_t>(std::floor(me.political_power));
    out["my_alliance_id"] = me.alliance_id;
    std::string my_charter = "none";
    if (me.alliance_id > 0 && alliances.count(me.alliance_id)) {
        my_charter = alliances.at(me.alliance_id).charter_type;
    }
    out["my_charter_type"] = String::utf8(my_charter.c_str());

    Array res_arr;
    for (auto it = un_resolutions.rbegin(); it != un_resolutions.rend(); ++it) {
        Dictionary rd;
        rd["id"] = it->id;
        rd["type"] = String::utf8(it->type.c_str());
        rd["target_cid"] = it->target_cid;
        rd["target_name"] = String::utf8((countries.count(it->target_cid) ? countries.at(it->target_cid).name : "Мировое сообщество").c_str());
        rd["proposer_cid"] = it->proposer_cid;
        rd["proposer_name"] = String::utf8((it->proposer_cid > 0 && countries.count(it->proposer_cid) ? countries.at(it->proposer_cid).name : "СБ ООН").c_str());
        rd["title"] = String::utf8(it->title.c_str());
        rd["desc"] = String::utf8(it->desc.c_str());
        rd["date"] = String::utf8(it->date_str.c_str());
        rd["days_remaining"] = it->days_remaining;
        rd["votes_for"] = it->votes_for;
        rd["votes_against"] = it->votes_against;
        rd["votes_abstain"] = it->votes_abstain;
        res_arr.append(rd);
    }
    out["resolutions"] = res_arr;

    // Precompute live unit counts once (O(U))
    std::unordered_map<int32_t, int32_t> ucnt;
    for (const UnitData &u : units.dense()) {
        if (u.hp > 0.0f) ucnt[u.country_id]++;
    }

    Array blocs;
    for (const auto &akv : alliances) {
        const AllianceData &al = akv.second;
        if (al.members.empty()) continue;
        Dictionary bd;
        bd["id"] = al.id;
        bd["name"] = String::utf8(al.name.c_str());
        bd["charter_type"] = String::utf8(al.charter_type.c_str());
        bd["leader_id"] = al.leader_id;
        bd["leader_name"] = String::utf8((countries.count(al.leader_id) ? countries.at(al.leader_id).name : "").c_str());
        bd["council_cooldown_days"] = al.council_cooldown_days;
        bd["exercises_cooldown_days"] = al.exercises_cooldown_days;
        bd["is_member"] = (me.alliance_id == al.id);
        bd["is_leader"] = (al.leader_id == country_id);
        bd["can_leave"] = (me.alliance_id == al.id);
        Array mems;
        Array mem_objs;
        for (int32_t m : al.members) {
            auto mit = countries.find(m);
            if (mit == countries.end() || !mit->second.alive) continue;
            const CountryData &mc = mit->second;
            mems.append(String::utf8(mc.name.c_str()));
            Dictionary md;
            md["id"] = mc.id;
            md["iso"] = String::utf8(mc.iso_code.c_str());
            md["name"] = String::utf8(mc.name.c_str());
            md["is_leader"] = (mc.id == al.leader_id);
            md["can_kick"] = (al.leader_id == country_id && mc.id != country_id);
            md["is_human"] = is_human_controlled(mc.id);
            md["at_war"] = !mc.wars_with.empty();
            bool under_atk = (mc.cached_lost_core_regions > 0) || (mc.capital_occupied_by > 0) ||
                             (!mc.wars_with.empty() && mc.current_cells < mc.starting_cells);
            md["under_attack"] = under_atk;
            bool can_jw = false;
            if (me.alliance_id == al.id && mc.id != country_id && !mc.wars_with.empty()) {
                for (int32_t eid : mc.wars_with) {
                    if (eid > 0 && eid != country_id && !are_at_war(country_id, eid) && !are_allies(country_id, eid)) {
                        const CountryData *ce = get_country_ptr(eid);
                        if (ce && ce->alive) { can_jw = true; break; }
                    }
                }
            }
            md["can_join_war"] = can_jw;
            md["army_count"] = ucnt.count(mc.id) ? ucnt.at(mc.id) : 0;
            md["relation"] = static_cast<int32_t>(std::lround(get_relations_internal(country_id, mc.id)));
            md["flag_layout"] = String::utf8(mc.flag_layout.c_str());
            md["flag_c1"] = String::utf8(color_to_hex(mc.flag_c1).c_str());
            md["flag_c2"] = String::utf8(color_to_hex(mc.flag_c2).c_str());
            md["flag_c3"] = String::utf8(color_to_hex(mc.flag_c3).c_str());
            md["flag_emblem"] = String::utf8(mc.flag_emblem.c_str());
            mem_objs.append(md);
        }
        bd["member_names"] = mems;
        bd["members"] = mem_objs;
        bd["member_count"] = mems.size();
        blocs.append(bd);
    }
    out["blocs"] = blocs;

    // Precompute frozen totals per country for UN Unfreeze sorting
    std::unordered_map<int32_t, int64_t> frz_by_owner;
    for (const auto &fa : frozen_assets) {
        if (fa.status == FrozenAssetStatus::FROZEN || fa.status == FrozenAssetStatus::YIELD_REDIRECT) {
            frz_by_owner[fa.owner_id] = safe_add_i64(frz_by_owner[fa.owner_id], fa.principal_amount);
        }
    }

    struct TargetSortRow {
        const CountryData *c;
        int32_t priority;
        int64_t frozen_amt;
    };
    std::vector<TargetSortRow> rows;
    rows.reserve(countries.size());
    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        if (!c.alive || c.id == country_id) continue;
        int64_t famt = frz_by_owner.count(c.id) ? frz_by_owner.at(c.id) : 0LL;
        int32_t prio = 0;
        if (are_at_war(country_id, c.id)) prio += 400;
        if (c.aggression_infamy >= 10.0) prio += 250 + static_cast<int32_t>(c.aggression_infamy);
        if (!c.wars_with.empty()) prio += 160;
        if (famt > 0) prio += 140;
        if (c.nukes_tactical > 0 || c.nukes_strategic > 0) prio += 90;
        if (is_human_controlled(c.id)) prio += 120;
        if (c.gdp_billions >= 800.0) prio += 50;
        rows.push_back({&c, prio, famt});
    }
    std::sort(rows.begin(), rows.end(), [](const TargetSortRow &a, const TargetSortRow &b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.c->gdp_billions > b.c->gdp_billions;
    });

    Array agg_targets;
    for (const auto &row : rows) {
        const CountryData &c = *row.c;
        int vf = 4, va = 2;
        if (!c.wars_with.empty()) vf += 5;
        if (c.aggression_infamy >= 15.0) vf += 4;
        if (c.npt_isolation_days > 0) vf += 3;
        if (is_great_power(c) && c.aggression_infamy < 18.0) va += 4;
        vf = std::clamp(vf, 1, 14);
        va = std::clamp(va, 1, 15 - vf);
        int vab = std::max(0, 15 - vf - va);
        bool has_npt = (c.nukes_tactical > 0 || c.nukes_strategic > 0 || c.npt_isolation_days > 0);

        Dictionary td;
        td["id"] = c.id;
        td["name"] = String::utf8(c.name.c_str());
        td["iso"] = String::utf8(c.iso_code.c_str());
        td["infamy"] = std::round(c.aggression_infamy);
        td["sanctioned"] = (c.un_sanctions_days > 0);
        td["at_war"] = !c.wars_with.empty();
        td["at_war_with_me"] = are_at_war(country_id, c.id);
        td["is_human"] = is_human_controlled(c.id);
        td["has_frozen_assets"] = (row.frozen_amt > 0);
        td["frozen_total"] = row.frozen_amt;
        td["has_npt_violation"] = has_npt;
        td["votes_for_sanc"] = vf;
        td["votes_against_sanc"] = va;
        td["votes_abstain_sanc"] = vab;
        agg_targets.append(td);
    }
    out["sanction_targets"] = agg_targets;
    return out;
}

Dictionary PixelWarSim::cmd_un_propose_resolution(int32_t actor_id, const String &res_type,
                                                  int32_t target_cid, int32_t secondary_cid) {
    Dictionary out;
    out["passed"] = false;
    out["message"] = String::utf8("Недостаточно политической власти (нужно 40)");
    auto ia = countries.find(actor_id);
    if (ia == countries.end() || !ia->second.alive) return out;
    CountryData &actor = ia->second;
    if (actor.political_power < 40.0) return out;

    std::string rtype = res_type.utf8().get_data();
    actor.political_power -= 40.0;

    if (rtype == "sanctions") {
        auto it = countries.find(target_cid);
        if (it == countries.end() || !it->second.alive || target_cid == actor_id) {
            actor.political_power += 40.0;
            out["message"] = String::utf8("Выберите корректную страну-цель для санкций ООН");
            return out;
        }
        CountryData &tgt = it->second;
        int votes_for = 4;
        int votes_against = 2;
        if (!tgt.wars_with.empty()) votes_for += 5;
        if (tgt.aggression_infamy >= 15.0) votes_for += 4;
        if (tgt.npt_isolation_days > 0) votes_for += 3;
        if (is_great_power(tgt) && tgt.aggression_infamy < 18.0) votes_against += 4;
        votes_for = std::clamp(votes_for, 1, 14);
        votes_against = std::clamp(votes_against, 1, 15 - votes_for);
        int abst = std::max(0, 15 - votes_for - votes_against);

        bool passed = (votes_for >= 9 && votes_for > votes_against);
        if (passed) {
            tgt.un_sanctions_days = std::max(tgt.un_sanctions_days, 365);
            UNResolution res;
            res.id = next_un_res_id++;
            res.type = "sanctions";
            res.target_cid = target_cid;
            res.proposer_cid = actor_id;
            res.title = "Санкции СБ ООН против " + tgt.name;
            res.desc = "Принята по инициативе " + actor.name + ". Снижает торговый доход (-22%) и прирост полит. власти (-30%) на 365 дн.";
            res.date_str = format_date_ru(game_day, game_month, game_year);
            res.days_remaining = 365;
            res.votes_for = votes_for;
            res.votes_against = votes_against;
            res.votes_abstain = abst;
            un_resolutions.push_back(std::move(res));
            push_event("diplomacy", "СБ ООН принял резолюцию о санкциях против " + tgt.name + " (" + std::to_string(votes_for) + " за)",
                       tgt.cap_x, tgt.cap_y, actor_id, target_cid);
            out["passed"] = true;
            out["message"] = String::utf8(("Резолюция принята (" + std::to_string(votes_for) + " за / " + std::to_string(votes_against) + " против): против " + tgt.name + " введены санкции ООН").c_str());
        } else {
            out["message"] = String::utf8(("Резолюция отклонена СБ ООН (" + std::to_string(votes_for) + " за / " + std::to_string(votes_against) + " против): недостаточно оснований для санкций").c_str());
        }
        return out;
    } else if (rtype == "peacekeeping") {
        auto wit = active_wars.find(target_cid);
        if (wit == active_wars.end() || !wit->second.active) {
            for (auto &wkv : active_wars) {
                if (wkv.second.active) { wit = active_wars.find(wkv.first); break; }
            }
        }
        if (wit == active_wars.end() || !wit->second.active) {
            actor.political_power += 40.0;
            out["message"] = String::utf8("Сейчас нет активных конфликтов для ввода миротворцев ООН");
            return out;
        }
        WarRecord wr_copy = wit->second;
        int64_t dur_days = static_cast<int64_t>((sim_tick >= wr_copy.started_tick ? (sim_tick - wr_copy.started_tick) : 0) / 12);
        int votes_for = 7 + (dur_days >= 20 ? 4 : 1);
        int votes_against = (dur_days < 10) ? 5 : 2;
        votes_for = std::clamp(votes_for, 1, 14);
        votes_against = std::clamp(votes_against, 1, 15 - votes_for);
        int abst = std::max(0, 15 - votes_for - votes_against);
        bool passed = (votes_for >= 9);
        if (passed) {
            std::vector<std::pair<int32_t, int32_t>> pairs;
            for (const auto &ap : wr_copy.attackers) {
                for (const auto &dp : wr_copy.defenders) {
                    if (are_at_war(ap.country_id, dp.country_id)) {
                        pairs.emplace_back(ap.country_id, dp.country_id);
                    }
                }
            }
            for (const auto &pr : pairs) {
                end_war_internal(pr.first, pr.second);
            }
            UNResolution res;
            res.id = next_un_res_id++;
            res.type = "peacekeeping";
            res.target_cid = wr_copy.defenders.empty() ? 0 : wr_copy.defenders[0].country_id;
            res.proposer_cid = actor_id;
            res.secondary_cid = secondary_cid;
            res.title = "Миротворческая миссия ООН: " + wr_copy.name;
            res.desc = "Введён миротворческий контингент ООН и обеспечено прекращение огня по линии разграничения.";
            res.date_str = format_date_ru(game_day, game_month, game_year);
            res.days_remaining = 180;
            res.votes_for = votes_for;
            res.votes_against = votes_against;
            res.votes_abstain = abst;
            un_resolutions.push_back(std::move(res));
            push_event("peace", "ООН: миротворческая миссия остановила конфликт «" + wr_copy.name + "»",
                       actor.cap_x, actor.cap_y, actor_id, res.target_cid);
            out["passed"] = true;
            out["message"] = String::utf8(("Резолюция принята (" + std::to_string(votes_for) + " за): миротворцы ООН прекратили конфликт «" + wr_copy.name + "»").c_str());
        } else {
            out["message"] = String::utf8(("Резолюция отклонена СБ ООН (" + std::to_string(votes_for) + " за / " + std::to_string(votes_against) + " против): конфликт слишком ранний").c_str());
        }
        return out;
    } else if (rtype == "npt_condemn") {
        auto it = countries.find(target_cid);
        if (it == countries.end() || !it->second.alive) {
            actor.political_power += 40.0;
            out["message"] = String::utf8("Выберите страну для проверки по ДНЯО");
            return out;
        }
        CountryData &tgt = it->second;
        bool has_nukes = (tgt.nukes_tactical > 0 || tgt.nukes_strategic > 0 || tgt.npt_isolation_days > 0);
        if (!has_nukes) {
            out["message"] = String::utf8(("Отклонено: у " + tgt.name + " не зафиксировано нарушений ДНЯО").c_str());
            return out;
        }
        tgt.npt_isolation_days = std::max(tgt.npt_isolation_days, 365);
        UNResolution res;
        res.id = next_un_res_id++;
        res.type = "npt_condemn";
        res.target_cid = target_cid;
        res.proposer_cid = actor_id;
        res.title = "Резолюция ДНЯО: контроль над " + tgt.name;
        res.desc = "Усилены ограничения по Договору о нераспространении ядерного оружия (-30% дохода, -40% полит. власти).";
        res.date_str = format_date_ru(game_day, game_month, game_year);
        res.days_remaining = 365;
        res.votes_for = 12;
        res.votes_against = 1;
        res.votes_abstain = 2;
        un_resolutions.push_back(std::move(res));
        push_event("diplomacy", "ООН (ДНЯО): принята резолюция об изоляции " + tgt.name, tgt.cap_x, tgt.cap_y, actor_id, target_cid);
        out["passed"] = true;
        out["message"] = String::utf8(("Резолюция ДНЯО принята против " + tgt.name).c_str());
        return out;
    } else if (rtype == "un_recovery_fund") {
        auto it = countries.find(target_cid);
        if (it == countries.end() || !it->second.alive) {
            actor.political_power += 40.0;
            out["message"] = String::utf8("Выберите страну-получателя средств Фонда восстановления ООН.");
            return out;
        }
        CountryData &tgt = it->second;
        EconomicFund *un_fund = nullptr;
        for (auto &fn : economic_funds) {
            if (fn.kind == FundKind::UN_RECOVERY) { un_fund = &fn; break; }
        }
        int64_t grant_cents = 0;
        if (un_fund && un_fund->cash_cents >= 5000LL) {
            grant_cents = std::min<int64_t>(un_fund->cash_cents, 35000LL);
            un_fund->cash_cents -= grant_cents;
            if (CountryEcoProfile *et = get_eco_ptr(target_cid)) {
                et->treasury_cents = safe_add_i64(et->treasury_cents, grant_cents);
                sync_country_legacy_from_eco(target_cid);
            }
        } else {
            const CountryEcoProfile *ea_un = get_eco_ptr(actor_id);
            grant_cents = ea_un ? std::min<int64_t>(ea_un->treasury_cents / 5, 25000LL) : 0;
            if (grant_cents >= 2000LL) {
                ledger_transfer_money(actor_id, target_cid, grant_cents);
            }
        }
        tgt.stability = std::min(100.0, tgt.stability + 5.0);
        record_diplomatic_action(actor_id, target_cid, DiploActionType::UN_VOTE_SUPPORT, 120, 0);
        UNResolution res;
        res.id = next_un_res_id++;
        res.type = "un_recovery_fund";
        res.target_cid = target_cid;
        res.proposer_cid = actor_id;
        res.title = "Фонд восстановления ООН для " + tgt.name;
        res.desc = "Выделен транш восстановления (" + std::to_string(grant_cents / 100LL) + " у.е.) и программа ремонта инфраструктуры.";
        res.date_str = format_date_ru(game_day, game_month, game_year);
        res.days_remaining = 180;
        res.votes_for = 12;
        res.votes_against = 1;
        res.votes_abstain = 2;
        un_resolutions.push_back(std::move(res));
        push_event("diplomacy", "ООН: утверждён транш Фонда восстановления для " + tgt.name, tgt.cap_x, tgt.cap_y, actor_id, target_cid);
        geo_net_dirty = true;
        out["passed"] = true;
        out["message"] = String::utf8(("Транш Фонда восстановления ООН для " + tgt.name + " утверждён.").c_str());
        return out;
    } else if (rtype == "un_unfreeze_assets") {
        auto it = countries.find(target_cid);
        if (it == countries.end() || !it->second.alive) {
            actor.political_power += 40.0;
            out["message"] = String::utf8("Выберите страну для резолюции о разморозке активов.");
            return out;
        }
        CountryData &tgt = it->second;
        int unfrozen_cnt = 0;
        for (auto &fa : frozen_assets) {
            if (fa.owner_id == target_cid &&
                (fa.status == FrozenAssetStatus::FROZEN || fa.status == FrozenAssetStatus::YIELD_REDIRECT)) {
                CountryEcoProfile *eo = get_eco_ptr(target_cid);
                if (!eo) continue;
                if (fa.asset_kind == FrozenAssetKind::GOLD) {
                    eo->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(eo->stock[static_cast<size_t>(CommodityId::GOLD)], fa.principal_amount);
                } else {
                    eo->treasury_cents = safe_add_i64(eo->treasury_cents, fa.principal_amount);
                }
                if (fa.accrued_yield_cents > 0) {
                    eo->treasury_cents = safe_add_i64(eo->treasury_cents, fa.accrued_yield_cents);
                }
                fa.principal_amount = 0;
                fa.accrued_yield_cents = 0;
                fa.status = FrozenAssetStatus::UNFROZEN;
                unfrozen_cnt++;
            }
        }
        if (unfrozen_cnt > 0) {
            sync_country_legacy_from_eco(target_cid);
            record_diplomatic_action(actor_id, target_cid, DiploActionType::ASSETS_UNFROZEN, 110, 0);
            record_diplomatic_action(actor_id, target_cid, DiploActionType::UN_VOTE_SUPPORT, 100, 0);
            UNResolution res;
            res.id = next_un_res_id++;
            res.type = "un_unfreeze_assets";
            res.target_cid = target_cid;
            res.proposer_cid = actor_id;
            res.title = "Резолюция ООН: разморозка активов " + tgt.name;
            res.desc = "Восстановлен доступ к замороженным зарубежным резервам (" + std::to_string(unfrozen_cnt) + " поз.).";
            res.date_str = format_date_ru(game_day, game_month, game_year);
            res.days_remaining = 180;
            res.votes_for = 11;
            res.votes_against = 2;
            res.votes_abstain = 2;
            un_resolutions.push_back(std::move(res));
            push_event("diplomacy", "ООН: принята резолюция о разморозке активов " + tgt.name, tgt.cap_x, tgt.cap_y, actor_id, target_cid);
            geo_net_dirty = true;
            out["passed"] = true;
            out["message"] = String::utf8(("Активы " + tgt.name + " разморожены по решению ООН.").c_str());
        } else {
            out["message"] = String::utf8(("У " + tgt.name + " нет замороженных активов.").c_str());
        }
        return out;
    }

    actor.political_power += 40.0;
    out["message"] = String::utf8("Неизвестный тип резолюции ООН");
    return out;
}

Dictionary PixelWarSim::cmd_alliance_charter_action(int32_t actor_id, const String &action_type) {
    Dictionary out;
    out["ok"] = false;
    out["message"] = String::utf8("Вы не состоите в военном блоке");
    auto ia = countries.find(actor_id);
    if (ia == countries.end() || ia->second.alliance_id <= 0 || !alliances.count(ia->second.alliance_id)) return out;
    CountryData &actor = ia->second;
    AllianceData &al = alliances[actor.alliance_id];
    std::string act = action_type.utf8().get_data();

    if (act == "joint_exercises") {
        if (al.exercises_cooldown_days > 0) {
            out["message"] = String::utf8(("Совместные учения доступны через " + std::to_string(al.exercises_cooldown_days) + " дн.").c_str());
            return out;
        }
        if (!ledger_consume_money(actor_id, 25000LL)) {
            out["message"] = String::utf8("Недостаточно средств в казне (нужно 250)");
            return out;
        }
        al.exercises_cooldown_days = 180;
        int boosted_units = 0;
        for (int32_t m : al.members) {
            if (!countries.count(m) || !countries[m].alive) continue;
            countries[m].csto_exercise_bonus_days = 180;
            for (UnitData &u : units.dense()) {
                if (u.country_id == m) {
                    u.attack = std::min(u.attack * 1.06f, 220.0f);
                    u.defense = std::min(u.defense * 1.06f, 220.0f);
                    u.org = u.max_org;
                    boosted_units++;
                }
            }
        }
        push_event("military",
                   "Проведены совместные учения блока «" + al.name + "»: боевой опыт всех дивизий +6% (180 дн.)",
                   actor.cap_x, actor.cap_y, actor_id);
        out["ok"] = true;
        out["message"] = String::utf8(("Совместные учения «" + al.name + "» проведены! Усилено соединений: " + std::to_string(boosted_units)).c_str());
        return out;
    } else if (act == "summon_council") {
        if (al.council_cooldown_days > 0) {
            out["message"] = String::utf8(("Совет альянса можно созвать через " + std::to_string(al.council_cooldown_days) + " дн.").c_str());
            return out;
        }
        if (actor.political_power < 30.0) {
            out["message"] = String::utf8("Недостаточно политической власти (нужно 30)");
            return out;
        }
        actor.political_power -= 30.0;
        al.council_cooldown_days = 120;
        for (int32_t m : al.members) {
            if (!countries.count(m) || !countries[m].alive) continue;
            countries[m].war_support = std::min(100.0, countries[m].war_support + 6.0);
            countries[m].stability = std::min(100.0, countries[m].stability + 4.0);
            if (m != actor_id) adjust_relations_internal(actor_id, m, 12.0);
        }
        push_event("diplo_alliance",
                   "Созван совет блока «" + al.name + "»: единство и стабильность союзников укреплены",
                   actor.cap_x, actor.cap_y, actor_id);
        out["ok"] = true;
        out["message"] = String::utf8(("Совет альянса «" + al.name + "» проведён: отношения +12, стабильность +4%").c_str());
        return out;
    }
    return out;
}

int32_t PixelWarSim::cmd_build_military_base(int32_t country_id, float x, float y) {
    return cmd_build_military_base_by(country_id, x, y, String(""));
}

int32_t PixelWarSim::cmd_build_military_base_by(int32_t country_id, float x, float y, const String &by_nick) {
    auto cit = countries.find(country_id);
    if (cit == countries.end() || !cit->second.alive) return -1;

    int ix = std::clamp(static_cast<int>(std::round(x)), 1, grid_w - 2);
    int iy = std::clamp(static_cast<int>(std::round(y)), 1, grid_h - 2);
    size_t idx = static_cast<size_t>(iy) * grid_w + ix;
    if (cell_terrain[idx] == 0) return -1;

    int32_t host_cid = static_cast<int32_t>(cell_owner[idx]);
    if (host_cid != country_id && !are_allies(country_id, host_cid)) {
        if (country_id == human_country_id) {
            push_event("border_blocked", "Военную базу можно строить только на своей или союзной территории", static_cast<float>(ix), static_cast<float>(iy), country_id);
        }
        return -1;
    }

    const float min_dist = 8.5f * grid_scale_factor();
    for (const auto &bkv : military_bases) {
        if (std::hypot(bkv.second.x - static_cast<float>(ix), bkv.second.y - static_cast<float>(iy)) < min_dist) {
            if (country_id == human_country_id) {
                push_event("border_blocked", "Рядом уже расположена другая военная база", static_cast<float>(ix), static_cast<float>(iy), country_id);
            }
            return -1;
        }
    }

    const int64_t cost_tr_c = (sandbox.enabled && sandbox.infinite_treasury) ? 0LL : 32000LL;
    const int64_t cost_st_q = (sandbox.enabled && sandbox.infinite_resources) ? 0LL : (35LL * QTY_SCALE);
    const CountryEcoProfile *ep_mb = get_eco_ptr(country_id);
    if (!ep_mb || ep_mb->treasury_cents < cost_tr_c || ep_mb->stock[static_cast<size_t>(CommodityId::STEEL)] < cost_st_q) {
        if (country_id == human_country_id) {
            push_event("border_blocked", "Недостаточно ресурсов для базы (нужно 320 казны и 35 стали)", static_cast<float>(ix), static_cast<float>(iy), country_id);
        }
        return -1;
    }
    if (cost_tr_c > 0) ledger_consume_money(country_id, cost_tr_c);
    if (cost_st_q > 0) ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::STEEL), cost_st_q);

    MilitaryBaseData mb;
    mb.id = next_base_id++;
    mb.owner_id = country_id;
    mb.host_country_id = host_cid;
    mb.region_id = static_cast<int32_t>(cell_region[idx]);
    mb.x = static_cast<float>(ix);
    mb.y = static_cast<float>(iy);
    mb.level = 1;
    mb.fort_level = 1;
    mb.aa_level = 1;
    mb.supply_stock = 100.0f;
    mb.build_days_left = (sandbox.enabled && sandbox.instant_build) ? 0 : 5;
    mb.total_build_days = 5;

    std::string loc_name;
    if (mb.region_id > 0 && regions.count(mb.region_id)) {
        loc_name = regions.at(mb.region_id).city_name;
    }
    int32_t my_num = 1;
    for (const auto &bkv : military_bases) {
        if (bkv.second.owner_id == country_id) my_num++;
    }
    mb.name = "Военная база №" + std::to_string(my_num) + (loc_name.empty() ? "" : (" (" + loc_name + ")"));
    mb.built_by = by_nick.utf8().get_data();

    int32_t bid = mb.id;
    military_bases[bid] = std::move(mb);
    bases_cache_dirty = true;
    bases_version++;
    if (country_id == human_country_id) {
        push_event("military", "Начато строительство: " + military_bases[bid].name + " (5 дн.)",
                   static_cast<float>(ix), static_cast<float>(iy), country_id);
    }
    return bid;
}

bool PixelWarSim::cmd_upgrade_military_base(int32_t country_id, int32_t base_id) {
    auto bit = military_bases.find(base_id);
    auto cit = countries.find(country_id);
    if (bit == military_bases.end() || cit == countries.end()) return false;
    MilitaryBaseData &mb = bit->second;
    if (mb.owner_id != country_id || mb.build_days_left > 0 || mb.level >= 5) return false;

    int64_t cost_tr_c = 28000LL * static_cast<int64_t>(mb.level);
    int64_t cost_st_q = 30LL * QTY_SCALE * static_cast<int64_t>(mb.level);
    const CountryEcoProfile *ep_up = get_eco_ptr(country_id);
    if (!ep_up || ep_up->treasury_cents < cost_tr_c || ep_up->stock[static_cast<size_t>(CommodityId::STEEL)] < cost_st_q) return false;

    ledger_consume_money(country_id, cost_tr_c);
    ledger_consume_commodity(country_id, static_cast<uint16_t>(CommodityId::STEEL), cost_st_q);
    mb.level++;
    bases_version++;
    mb.fort_level = std::min(5, mb.fort_level + 1);
    mb.aa_level = std::min(5, mb.aa_level + 1);

    int bx = std::clamp(static_cast<int>(mb.x), 0, grid_w - 1);
    int by = std::clamp(static_cast<int>(mb.y), 0, grid_h - 1);
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int nx = bx + dx, ny = by + dy;
            if (nx >= 0 && nx < grid_w && ny >= 0 && ny < grid_h) {
                size_t nidx = static_cast<size_t>(ny) * grid_w + nx;
                set_cell_bunker(nidx, std::max<uint8_t>(get_cell_bunker(nidx), static_cast<uint8_t>(mb.fort_level)));
                set_cell_aa(nidx, std::max<uint8_t>(get_cell_aa(nidx), static_cast<uint8_t>(mb.aa_level)));
                mark_cell_dirty(static_cast<uint32_t>(nidx));
            }
        }
    }
    if (country_id == human_country_id) {
        push_event("build_complete",
                   "Улучшена " + mb.name + " до ур. " + std::to_string(mb.level) +
                   " (вместимость: " + std::to_string(mb.max_capacity()) + " див.)",
                   mb.x, mb.y, country_id);
    }
    return true;
}

int32_t PixelWarSim::cmd_garrison_units_to_base(int32_t country_id, const PackedInt64Array &unit_ids, int32_t base_id) {
    auto bit = military_bases.find(base_id);
    if (bit == military_bases.end()) return 0;
    const MilitaryBaseData &mb = bit->second;
    if (mb.build_days_left > 0) return 0;
    if (mb.owner_id != country_id && !are_allies(country_id, mb.owner_id)) return 0;

    int32_t cur_gar = count_base_garrison(base_id);
    int32_t free_slots = std::max(0, mb.max_capacity() - cur_gar);
    if (free_slots <= 0) return 0;

    const float sc = grid_scale_factor();
    int32_t ordered = 0;
    for (int i = 0; i < unit_ids.size() && ordered < free_slots; ++i) {
        if (unit_ids[i] <= 0) continue;
        UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_ids[i]));
        if (!up || up->country_id != country_id) continue;
        UnitData &u = *up;
        if (u.domain == 2 || u.garrison_base_id == base_id) continue;
        u.garrison_base_id = 0;
        u.lasso_order_id = 0;
        u.disengage_ticks = 30;
        float dist = std::hypot(mb.x - u.x, mb.y - u.y);
        if (dist <= 11.0f * sc) {
            u.garrison_base_id = base_id;
            u.heading_to_base_id = 0;
            u.target_unit_id = 0;
            u.in_combat = false;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
            u.x = mb.x;
            u.y = mb.y;
            u.target_x = mb.x;
            u.target_y = mb.y;
            u.path_waypoints.clear();
        } else {
            u.heading_to_base_id = base_id;
            u.combat_state = static_cast<uint8_t>(UnitCombatState::DISENGAGING);
            if (u.domain == 0) {
                flush_nav_grid_updates();
                LandPathResult lpr = compute_land_path_ex(country_id, get_unit_nav_class(u.type_id),
                                                          u.x, u.y, mb.x, mb.y, 20000, base_id);
                assign_unit_nav_path(u, lpr.waypoints, lpr.resolved_goal.x, lpr.resolved_goal.y, mb.x, mb.y);
            } else {
                assign_unit_nav_path(u, {}, mb.x, mb.y, mb.x, mb.y);
            }
        }
        ordered++;
    }
    prune_abandoned_human_lassos(country_id);
    return ordered;
}

int32_t PixelWarSim::cmd_deploy_units_from_base(int32_t country_id, int32_t base_id,
                                                const PackedInt64Array &unit_ids, float deploy_tx, float deploy_ty) {
    auto bit = military_bases.find(base_id);
    if (bit == military_bases.end()) return 0;
    const MilitaryBaseData &mb = bit->second;

    std::unordered_set<uint64_t> filter_ids;
    for (int i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] > 0) filter_ids.insert(static_cast<uint64_t>(unit_ids[i]));
    }

    std::vector<UnitData *> to_deploy;
    for (UnitData &u : units.dense()) {
        if (u.country_id != country_id || u.garrison_base_id != base_id) continue;
        if (!filter_ids.empty() && filter_ids.count(u.id) == 0) continue;
        to_deploy.push_back(&u);
    }
    if (to_deploy.empty()) return 0;

    PackedInt64Array deployed_ids;
    deployed_ids.resize(static_cast<int64_t>(to_deploy.size()));
    for (size_t i = 0; i < to_deploy.size(); ++i) {
        UnitData *u = to_deploy[i];
        u->garrison_base_id = 0;
        u->heading_to_base_id = 0;
        u->target_unit_id = 0;
        u->combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
        Vector2 free_pt = find_free_spawn_cell_spiral(country_id, u->domain, mb.x, mb.y, 2.4f);
        u->x = free_pt.x;
        u->y = free_pt.y;
        u->target_x = free_pt.x;
        u->target_y = free_pt.y;
        u->path_waypoints.clear();
        deployed_ids.set(static_cast<int64_t>(i), static_cast<int64_t>(u->id));
    }

    if (deploy_tx > 0.5f || deploy_ty > 0.5f) {
        cmd_move_units_group(country_id, deployed_ids, deploy_tx, deploy_ty);
    }
    return static_cast<int32_t>(to_deploy.size());
}

Dictionary PixelWarSim::get_military_base_info(int32_t base_id) const {
    Dictionary d;
    auto bit = military_bases.find(base_id);
    if (bit == military_bases.end()) return d;
    const MilitaryBaseData &mb = bit->second;
    d["id"] = mb.id;
    d["owner_id"] = mb.owner_id;
    d["host_country_id"] = mb.host_country_id;
    d["owner_name"] = String::utf8((countries.count(mb.owner_id) ? countries.at(mb.owner_id).name : "").c_str());
    d["name"] = String::utf8(mb.name.c_str());
    d["built_by"] = String::utf8(mb.built_by.c_str());
    d["x"] = mb.x;
    d["y"] = mb.y;
    d["level"] = mb.level;
    d["fort_level"] = mb.fort_level;
    d["aa_level"] = mb.aa_level;
    d["capacity"] = mb.max_capacity();
    d["supply_stock"] = std::round(mb.supply_stock);
    d["build_days_left"] = mb.build_days_left;
    d["total_build_days"] = mb.total_build_days;
    d["upgrade_cost_treasury"] = 280 * mb.level;
    d["upgrade_cost_steel"] = 30 * mb.level;

    Array gar;
    for (const UnitData &u : units.dense()) {
        if (u.garrison_base_id != mb.id || u.hp <= 0.0f) continue;
        Dictionary ud;
        ud["id"] = u.id;
        ud["country_id"] = u.country_id;
        ud["type"] = String::utf8(u.type_id.c_str());
        ud["model"] = String::utf8(u.model_name.c_str());
        ud["domain"] = u.domain;
        ud["hp"] = u.hp;
        ud["max_hp"] = u.max_hp;
        ud["org"] = u.org;
        ud["max_org"] = u.max_org;
        gar.append(ud);
    }
    d["garrison_units"] = gar;
    d["garrison_count"] = gar.size();
    return d;
}

Array PixelWarSim::get_military_bases_snapshot() const {
    Array arr;
    for (const auto &bkv : military_bases) {
        arr.append(get_military_base_info(bkv.first));
    }
    return arr;
}

// ======================= MULTIPLAYER DELTA & .PWSAVE SERIALIZATION =======================

PackedByteArray PixelWarSim::pop_network_delta() {
    BinWriter w;
    w.write_pod(sim_tick);
    w.write_pod(game_year);
    w.write_pod(game_month);
    w.write_pod(game_day);

    uint32_t dcnt = static_cast<uint32_t>(std::min<size_t>(net_dirty_cells.size(), 16384));
    std::vector<std::pair<uint32_t, uint8_t>> dirty_fallout_lvls;
    dirty_fallout_lvls.reserve(256);
    w.write_pod(dcnt);
    for (uint32_t i = 0; i < dcnt; ++i) {
        uint32_t idx = net_dirty_cells[i];
        w.write_pod(idx);
        w.write_pod(cell_owner[idx]);
        w.write_pod(cell_flags[idx]);
        uint8_t cap = 0;
        auto cit = active_captures.find(idx);
        if (cit != active_captures.end()) cap = cit->second.progress;
        w.write_pod(cap);
        if (idx < cell_fallout_lvl.size() && cell_fallout_lvl[idx] > 0u) {
            dirty_fallout_lvls.emplace_back(idx, cell_fallout_lvl[idx]);
        }
    }
    net_dirty_cells.clear();
    net_dirty_set.clear();

    uint32_t ucnt = static_cast<uint32_t>(units.size());
    w.write_pod(ucnt);
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.country_id);
        w.write_str(u.type_id);
        w.write_str(u.model_name);
        w.write_pod(u.domain);
        w.write_pod(u.x);
        w.write_pod(u.y);
        w.write_pod(u.hp);
        w.write_pod(u.max_hp);
        w.write_pod(u.supply);
        uint8_t uflags = (u.in_combat ? 1u : 0u) | (u.encircled ? 2u : 0u);
        w.write_pod(uflags);
        w.write_pod(u.garrison_base_id);
        w.write_pod(u.heading_to_base_id);
    }

    uint32_t ccnt = static_cast<uint32_t>(countries.size());
    w.write_pod(ccnt);
    for (const auto &ckv : countries) {
        const auto &c = ckv.second;
        w.write_pod(c.id);
        w.write_pod(c.alive);
        w.write_pod(c.treasury);
        w.write_pod(c.total_population);
        w.write_pod(c.manpower);
        w.write_pod(c.pending_mobilization);
        w.write_pod(c.mobilization_days_left);
        w.write_pod(c.stability);
        w.write_pod(c.happiness);
        w.write_pod(c.nukes_tactical);
        w.write_pod(c.nukes_strategic);
        w.write_i32_vec(c.wars_with);
    }

    uint32_t bcnt = static_cast<uint32_t>(active_battles.size());
    w.write_pod(bcnt);
    for (const auto &bkv : active_battles) {
        const auto &b = bkv.second;
        w.write_pod(b.id);
        w.write_pod(b.x);
        w.write_pod(b.y);
        w.write_pod(b.attacker_id);
        w.write_pod(b.defender_id);
        w.write_pod(b.progress);
        w.write_pod(b.active_ticks);
    }

    // Unit Production Queue (PWSV v4+)
    w.write_pod(next_unit_prod_id);
    w.write_pod(static_cast<uint32_t>(unit_production_queue.size()));
    for (const auto &ord : unit_production_queue) {
        w.write_pod(ord.id);
        w.write_pod(ord.country_id);
        w.write_pod(ord.region_id);
        w.write_str(ord.unit_type);
        w.write_str(ord.variant_name);
        w.write_pod(ord.days_left);
        w.write_pod(ord.total_days);
    }

    // Military Bases Delta (PWSV v5+)
    w.write_pod(static_cast<uint32_t>(military_bases.size()));
    for (const auto &bkv : military_bases) {
        const auto &mb = bkv.second;
        w.write_pod(mb.id);
        w.write_pod(mb.owner_id);
        w.write_pod(mb.host_country_id);
        w.write_pod(mb.region_id);
        w.write_str(mb.name);
        w.write_str(mb.built_by);
        w.write_pod(mb.x);
        w.write_pod(mb.y);
        w.write_pod(mb.level);
        w.write_pod(mb.fort_level);
        w.write_pod(mb.aa_level);
        w.write_pod(mb.supply_stock);
        w.write_pod(mb.build_days_left);
        w.write_pod(mb.total_build_days);
    }

    // Co-op / MP Extended Delta (PWSV v6+): unit targets/org, construction queue, country resources/research, lasso orders
    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.target_x);
        w.write_pod(u.target_y);
        w.write_pod(u.org);
        w.write_pod(u.lasso_order_id);
    }
    w.write_pod(next_construction_id);
    w.write_pod(static_cast<uint32_t>(construction_queue.size()));
    for (const auto &ord : construction_queue) {
        w.write_pod(ord.id);
        w.write_pod(ord.country_id);
        w.write_pod(ord.region_id);
        w.write_str(ord.building_type);
        w.write_str(ord.started_by);
        w.write_pod(ord.count);
        w.write_pod(ord.days_left);
        w.write_pod(ord.total_days);
    }
    w.write_pod(static_cast<uint32_t>(countries.size()));
    for (const auto &ckv : countries) {
        const auto &c = ckv.second;
        w.write_pod(c.id);
        w.write_pod(c.res_oil);
        w.write_pod(c.res_steel);
        w.write_pod(c.res_tungsten);
        w.write_pod(c.res_uranium);
        w.write_pod(c.res_food);
        w.write_pod(c.res_power);
        w.write_pod(c.political_power);
        w.write_pod(c.daily_income);
        w.write_str(c.active_research_id);
        w.write_str(c.active_research_by);
        w.write_pod(c.research_progress);
        w.write_str_vec(c.completed_techs);
        w.write_pod(c.alliance_id);
        w.write_pod(c.overlord_id);
    }
    w.write_pod(static_cast<uint32_t>(lasso_orders.size()));
    for (const auto &lkv : lasso_orders) {
        const auto &o = lkv.second;
        w.write_pod(o.id);
        w.write_pod(o.country_id);
        w.write_pod(o.arrow_mode);
        w.write_pod(o.active);
        w.write_f32_vec(o.poly_x);
        w.write_f32_vec(o.poly_y);
    }

    // Dirty Regions Delta (syncs completed factories, housing, bunkers, AA, shelters, silos, mines immediately to co-op clients!)
    w.write_pod(static_cast<uint32_t>(net_dirty_regions.size()));
    for (int32_t rid : net_dirty_regions) {
        auto rit = regions.find(rid);
        if (rit == regions.end()) continue;
        const RegionData &reg = rit->second;
        w.write_pod(reg.id);
        w.write_pod(reg.owner_id);
        w.write_pod(reg.population);
        w.write_pod(reg.housing_capacity);
        w.write_pod(reg.housing_districts);
        w.write_pod(reg.civ_factories);
        w.write_pod(reg.mil_factories);
        w.write_pod(reg.dockyards);
        w.write_pod(reg.power_plants);
        w.write_pod(reg.infrastructure);
        w.write_pod(reg.bunkers);
        w.write_pod(reg.aa_batteries);
        w.write_pod(reg.shelters);
        w.write_pod(reg.nuclear_silos);
        w.write_pod(reg.oil_wells);
        w.write_pod(reg.steel_mines);
        w.write_pod(reg.tungsten_mines);
        w.write_pod(reg.uranium_mines);
        w.write_pod(reg.farms);
    }
    net_dirty_regions.clear();

    // Combat & Spawn Release Sync (PWSV v8+): direct target_unit_id, combat_state, facing_angle, FireEvents, DestroyEvents, SpawnQueueBadges
    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.target_unit_id);
        w.write_pod(u.combat_state);
        w.write_pod(u.weapon_type);
        w.write_pod(u.facing_angle);
        w.write_pod(u.combat_fatigue);
    }

    uint32_t fe_cnt = static_cast<uint32_t>(std::min<size_t>(net_fire_events.size(), 160));
    w.write_pod(fe_cnt);
    for (uint32_t i = 0; i < fe_cnt; ++i) {
        const auto &fe = net_fire_events[i];
        w.write_pod(fe.shooter_id);
        w.write_pod(fe.target_id);
        w.write_pod(fe.weapon_type);
        w.write_pod(fe.sx);
        w.write_pod(fe.sy);
        w.write_pod(fe.hx);
        w.write_pod(fe.hy);
        w.write_pod(fe.dmg);
    }
    net_fire_events.clear();

    uint32_t de_cnt = static_cast<uint32_t>(std::min<size_t>(net_destroy_events.size(), 120));
    w.write_pod(de_cnt);
    for (uint32_t i = 0; i < de_cnt; ++i) {
        const auto &de = net_destroy_events[i];
        w.write_pod(de.unit_id);
        w.write_pod(de.country_id);
        w.write_str(de.type_id);
        w.write_pod(de.x);
        w.write_pod(de.y);
    }
    net_destroy_events.clear();

    std::unordered_map<int64_t, SpawnQueueBadge> sq_agg;
    for (const auto &ord : spawn_release_queue) {
        int64_t key = (static_cast<int64_t>(ord.country_id) << 32) | static_cast<uint32_t>(ord.spawn_source_id);
        auto it = sq_agg.find(key);
        if (it == sq_agg.end()) {
            SpawnQueueBadge b;
            b.country_id = ord.country_id;
            b.source_id = ord.spawn_source_id;
            b.count = 1;
            if (ord.spawn_source_id < 0) {
                b.is_base = true;
                auto bit = military_bases.find(-ord.spawn_source_id);
                if (bit == military_bases.end()) continue;
                b.x = bit->second.x; b.y = bit->second.y;
            } else {
                b.is_base = false;
                auto rit = regions.find(ord.spawn_source_id);
                if (rit == regions.end()) continue;
                b.x = rit->second.cx; b.y = rit->second.cy;
            }
            sq_agg[key] = b;
        } else {
            it->second.count++;
        }
    }
    w.write_pod(static_cast<uint32_t>(sq_agg.size()));
    for (const auto &kv : sq_agg) {
        const auto &b = kv.second;
        w.write_pod(b.country_id);
        w.write_pod(b.source_id);
        w.write_pod(b.x);
        w.write_pod(b.y);
        w.write_pod(b.count);
        w.write_pod(b.is_base);
    }

    // Stage 2 Sync (PWSV v9+): 4-bit fallout levels, active ballistic missiles, nuke detonations, trade routes, unit air/naval state
    w.write_pod(static_cast<uint32_t>(dirty_fallout_lvls.size()));
    for (const auto &fl : dirty_fallout_lvls) {
        w.write_pod(fl.first);
        w.write_pod(fl.second);
    }

    w.write_pod(static_cast<uint32_t>(active_missiles.size()));
    for (const auto &m : active_missiles) {
        w.write_pod(m.id);
        w.write_pod(m.attacker_id);
        w.write_pod(m.target_cid);
        w.write_pod(m.sx);
        w.write_pod(m.sy);
        w.write_pod(m.tx);
        w.write_pod(m.ty);
        w.write_pod(m.cur_x);
        w.write_pod(m.cur_y);
        w.write_pod(m.alt);
        w.write_pod(m.angle);
        w.write_pod(m.progress);
        w.write_pod(m.speed_per_tick);
        w.write_pod(m.arc_height);
        w.write_pod(m.intercept_t);
        w.write_pod(m.strategic);
        w.write_pod(m.will_intercept);
        w.write_pod(m.phase);
    }

    uint32_t nd_cnt = static_cast<uint32_t>(std::min<size_t>(net_nuke_detonations.size(), 32));
    w.write_pod(nd_cnt);
    for (uint32_t i = 0; i < nd_cnt; ++i) {
        const auto &ev = net_nuke_detonations[i];
        w.write_pod(ev.x);
        w.write_pod(ev.y);
        w.write_pod(ev.alt);
        w.write_pod(ev.wind_angle);
        w.write_pod(ev.blast_r);
        w.write_pod(ev.strategic);
        w.write_pod(ev.intercepted);
    }
    net_nuke_detonations.clear();

    w.write_pod(static_cast<uint32_t>(maritime_trade_routes.size()));
    for (const auto &tkv : maritime_trade_routes) {
        const auto &tr = tkv.second;
        w.write_pod(tr.id);
        w.write_pod(tr.owner_id);
        w.write_pod(tr.port_a_region_id);
        w.write_pod(tr.port_b_region_id);
        w.write_pod(tr.partner_country_id);
        w.write_pod(tr.ship_id);
        w.write_pod(tr.port_a_wx);
        w.write_pod(tr.port_a_wy);
        w.write_pod(tr.port_b_wx);
        w.write_pod(tr.port_b_wy);
        w.write_pod(tr.heading_to_b);
        w.write_pod(tr.blockaded);
        w.write_pod(tr.active);
        w.write_pod(tr.daily_value);
        w.write_pod(static_cast<uint32_t>(tr.sea_path.size()));
        for (const Vector2 &sp : tr.sea_path) {
            w.write_pod(sp.x);
            w.write_pod(sp.y);
        }
    }

    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.air_mission);
        w.write_pod(u.air_ammo);
        w.write_pod(u.air_fuel);
        w.write_pod(u.naval_mission);
        w.write_pod(u.embarked_ship_id);
        w.write_pod(u.escort_target_id);
        w.write_pod(u.trade_route_id);
        w.write_pod(u.cached_cargo_count);
    }

    w.write_pod(static_cast<uint32_t>(countries.size()));
    for (const auto &ckv : countries) {
        w.write_pod(ckv.first);
        w.write_pod(ckv.second.cached_maritime_trade_income);
        w.write_pod(ckv.second.cached_active_trade_routes);
    }

    serialize_geo_network_delta(w.buf);

    return zstd_compress_framed(w.buf.data(), w.buf.size());
}

void PixelWarSim::apply_network_delta(const PackedByteArray &bytes) {
    if (bytes.is_empty() || !initialized) return;
    PackedByteArray raw = zstd_decompress_framed(bytes);
    if (raw.is_empty()) return;

    BinReader r{raw.ptr(), static_cast<size_t>(raw.size()), 0, true};
    sim_tick = r.read_pod<uint64_t>();
    game_year = r.read_pod<int32_t>();
    game_month = r.read_pod<int32_t>();
    game_day = r.read_pod<int32_t>();

    uint32_t dcnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < dcnt && r.ok; ++i) {
        uint32_t idx = r.read_pod<uint32_t>();
        uint16_t own = r.read_pod<uint16_t>();
        uint8_t cf = r.read_pod<uint8_t>();
        uint8_t cap = r.read_pod<uint8_t>();
        if (idx < cell_owner.size()) {
            cell_owner[idx] = own;
            cell_flags[idx] = cf;
            if (idx < cell_fallout_lvl.size() && !has_cell_fallout(idx)) {
                cell_fallout_lvl[idx] = 0u;
            }
            if (cap > 0) {
                active_captures[idx] = ActiveCapture{own, cap};
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = cap;
            } else {
                active_captures.erase(idx);
                if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
            }
            mark_cell_dirty(idx);
        }
    }

    uint32_t ucnt = r.read_pod<uint32_t>();
    if (r.ok && ucnt < 50000) {
        units.clear();
        units.reserve(ucnt);
        for (uint32_t i = 0; i < ucnt && r.ok; ++i) {
            UnitData u;
            u.id = r.read_pod<uint64_t>();
            u.country_id = r.read_pod<int32_t>();
            u.type_id = r.read_str();
            u.model_name = r.read_str();
            u.domain = r.read_pod<int32_t>();
            u.x = r.read_pod<float>();
            u.y = r.read_pod<float>();
            u.hp = r.read_pod<float>();
            u.max_hp = r.read_pod<float>();
            u.supply = r.read_pod<float>();
            uint8_t uflags = r.read_pod<uint8_t>();
            u.in_combat = (uflags & 1u) != 0;
            u.encircled = (uflags & 2u) != 0;
            u.garrison_base_id = r.read_pod<int32_t>();
            u.heading_to_base_id = r.read_pod<int32_t>();
            init_unit_combat_stats(u);
            units.insert_or_assign(std::move(u));
        }
    }

    bool diplo_changed = false;
    uint32_t ccnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < ccnt && r.ok; ++i) {
        int32_t cid = r.read_pod<int32_t>();
        bool alive = r.read_pod<bool>();
        double tr = r.read_pod<double>();
        int64_t pop = r.read_pod<int64_t>();
        int64_t mp = r.read_pod<int64_t>();
        int64_t pend_mob = r.read_pod<int64_t>();
        int32_t mob_days = r.read_pod<int32_t>();
        double stab = r.read_pod<double>();
        double hap = r.read_pod<double>();
        int32_t nt = r.read_pod<int32_t>();
        int32_t ns = r.read_pod<int32_t>();
        auto wars = r.read_i32_vec();
        if (countries.count(cid)) {
            auto &c = countries[cid];
            c.alive = alive;
            c.treasury = tr;
            c.total_population = pop;
            c.manpower = mp;
            c.pending_mobilization = pend_mob;
            c.mobilization_days_left = mob_days;
            c.stability = stab;
            c.happiness = hap;
            c.nukes_tactical = nt;
            c.nukes_strategic = ns;
            if (c.wars_with != wars) { palette_dirty = true; diplo_changed = true; }
            c.wars_with = std::move(wars);
        }
    }

    uint32_t bcnt = r.read_pod<uint32_t>();
    if (r.ok && bcnt < 4096) {
        active_battles.clear();
        for (uint32_t i = 0; i < bcnt && r.ok; ++i) {
            BattleData b;
            b.id = r.read_pod<int32_t>();
            b.x = r.read_pod<float>();
            b.y = r.read_pod<float>();
            b.attacker_id = r.read_pod<int32_t>();
            b.defender_id = r.read_pod<int32_t>();
            b.progress = r.read_pod<float>();
            b.active_ticks = r.read_pod<int32_t>();
            active_battles[b.id] = b;
        }
    }

    if (r.ok && r.pos + 8 <= r.size) {
        next_unit_prod_id = r.read_pod<int32_t>();
        uint32_t uqcnt = r.read_pod<uint32_t>();
        if (r.ok && uqcnt < 4096) {
            unit_production_queue.clear();
            for (uint32_t i = 0; i < uqcnt && r.ok; ++i) {
                UnitProductionOrder ord;
                ord.id = r.read_pod<int32_t>();
                ord.country_id = r.read_pod<int32_t>();
                ord.region_id = r.read_pod<int32_t>();
                ord.unit_type = r.read_str();
                ord.variant_name = r.read_str();
                ord.days_left = r.read_pod<int32_t>();
                ord.total_days = r.read_pod<int32_t>();
                unit_production_queue.push_back(std::move(ord));
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t mbcnt = r.read_pod<uint32_t>();
        if (r.ok && mbcnt < 2048) {
            military_bases.clear();
            bases_cache_dirty = true;
            bases_version++;
            for (uint32_t i = 0; i < mbcnt && r.ok; ++i) {
                MilitaryBaseData mb;
                mb.id = r.read_pod<int32_t>();
                mb.owner_id = r.read_pod<int32_t>();
                mb.host_country_id = r.read_pod<int32_t>();
                mb.region_id = r.read_pod<int32_t>();
                mb.name = r.read_str();
                mb.built_by = r.read_str();
                mb.x = r.read_pod<float>();
                mb.y = r.read_pod<float>();
                mb.level = r.read_pod<int32_t>();
                mb.fort_level = r.read_pod<int32_t>();
                mb.aa_level = r.read_pod<int32_t>();
                mb.supply_stock = r.read_pod<float>();
                mb.build_days_left = r.read_pod<int32_t>();
                mb.total_build_days = r.read_pod<int32_t>();
                military_bases[mb.id] = std::move(mb);
            }
        }
    }
    // Co-op / MP Extended Delta (PWSV v6+)
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t utcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < utcnt && r.ok; ++i) {
            uint64_t uid = r.read_pod<uint64_t>();
            float tx = r.read_pod<float>();
            float ty = r.read_pod<float>();
            float org = r.read_pod<float>();
            int32_t lid = r.read_pod<int32_t>();
            if (UnitData *up = units.find_ptr(uid)) {
                up->target_x = tx;
                up->target_y = ty;
                up->org = org;
                up->lasso_order_id = lid;
            }
        }
    }
    if (r.ok && r.pos + 8 <= r.size) {
        next_construction_id = r.read_pod<int32_t>();
        uint32_t cqcnt = r.read_pod<uint32_t>();
        if (r.ok && cqcnt < 4096) {
            construction_queue.clear();
            for (uint32_t i = 0; i < cqcnt && r.ok; ++i) {
                ConstructionOrder ord;
                ord.id = r.read_pod<int32_t>();
                ord.country_id = r.read_pod<int32_t>();
                ord.region_id = r.read_pod<int32_t>();
                ord.building_type = r.read_str();
                ord.started_by = r.read_str();
                ord.count = r.read_pod<int32_t>();
                ord.days_left = r.read_pod<int32_t>();
                ord.total_days = r.read_pod<int32_t>();
                construction_queue.push_back(std::move(ord));
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t cecnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < cecnt && r.ok; ++i) {
            int32_t cid = r.read_pod<int32_t>();
            double oil = r.read_pod<double>();
            double steel = r.read_pod<double>();
            double tung = r.read_pod<double>();
            double uran = r.read_pod<double>();
            double food = r.read_pod<double>();
            double pwr = r.read_pod<double>();
            double pp = r.read_pod<double>();
            double dinc = r.read_pod<double>();
            std::string arid = r.read_str();
            std::string arby = r.read_str();
            double rprog = r.read_pod<double>();
            auto ctechs = r.read_str_vec();
            int32_t al_id = r.read_pod<int32_t>();
            int32_t ov_id = r.read_pod<int32_t>();
            if (countries.count(cid)) {
                auto &c = countries[cid];
                c.res_oil = oil;
                c.res_steel = steel;
                c.res_tungsten = tung;
                c.res_uranium = uran;
                c.res_food = food;
                c.res_power = pwr;
                c.political_power = pp;
                c.daily_income = dinc;
                c.active_research_id = std::move(arid);
                c.active_research_by = std::move(arby);
                c.research_progress = rprog;
                c.completed_techs = std::move(ctechs);
                if (c.alliance_id != al_id || c.overlord_id != ov_id) { palette_dirty = true; diplo_changed = true; }
                c.alliance_id = al_id;
                c.overlord_id = ov_id;
            }
        }
    }
    if (diplo_changed) {
        rebuild_diplo_matrix();
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t lcnt = r.read_pod<uint32_t>();
        if (r.ok && lcnt < 1024) {
            lasso_orders.clear();
            for (uint32_t i = 0; i < lcnt && r.ok; ++i) {
                LassoOrder o;
                o.id = r.read_pod<int32_t>();
                o.country_id = r.read_pod<int32_t>();
                o.arrow_mode = r.read_pod<bool>();
                o.active = r.read_pod<bool>();
                o.poly_x = r.read_f32_vec();
                o.poly_y = r.read_f32_vec();
                lasso_orders[o.id] = std::move(o);
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t drcnt = r.read_pod<uint32_t>();
        bool any_reg_upd = false;
        for (uint32_t i = 0; i < drcnt && r.ok; ++i) {
            int32_t rid = r.read_pod<int32_t>();
            int32_t own = r.read_pod<int32_t>();
            int64_t pop = r.read_pod<int64_t>();
            int64_t hcap = r.read_pod<int64_t>();
            int32_t hdis = r.read_pod<int32_t>();
            int32_t civ = r.read_pod<int32_t>();
            int32_t mil = r.read_pod<int32_t>();
            int32_t dock = r.read_pod<int32_t>();
            int32_t pwr = r.read_pod<int32_t>();
            int32_t inf = r.read_pod<int32_t>();
            int32_t bnk = r.read_pod<int32_t>();
            int32_t aa = r.read_pod<int32_t>();
            int32_t shl = r.read_pod<int32_t>();
            int32_t sil = r.read_pod<int32_t>();
            int32_t oilw = r.read_pod<int32_t>();
            int32_t stlm = r.read_pod<int32_t>();
            int32_t tngm = r.read_pod<int32_t>();
            int32_t urnm = r.read_pod<int32_t>();
            int32_t frm = r.read_pod<int32_t>();
            if (regions.count(rid)) {
                RegionData &reg = regions[rid];
                reg.owner_id = own;
                reg.population = pop;
                reg.housing_capacity = hcap;
                reg.housing_districts = hdis;
                reg.civ_factories = civ;
                reg.mil_factories = mil;
                reg.dockyards = dock;
                reg.power_plants = pwr;
                reg.infrastructure = inf;
                reg.bunkers = bnk;
                reg.aa_batteries = aa;
                reg.shelters = shl;
                reg.nuclear_silos = sil;
                reg.oil_wells = oilw;
                reg.steel_mines = stlm;
                reg.tungsten_mines = tngm;
                reg.uranium_mines = urnm;
                reg.farms = frm;
                any_reg_upd = true;
            }
        }
        if (any_reg_upd) {
            recompute_country_aggregates();
        }
    }
    // Combat & Spawn Release Sync (PWSV v8+)
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t uecnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < uecnt && r.ok; ++i) {
            uint64_t uid = r.read_pod<uint64_t>();
            uint64_t tuid = r.read_pod<uint64_t>();
            uint8_t cstate = r.read_pod<uint8_t>();
            uint8_t wtype = r.read_pod<uint8_t>();
            float fang = r.read_pod<float>();
            float cfat = r.read_pod<float>();
            if (UnitData *up = units.find_ptr(uid)) {
                up->target_unit_id = tuid;
                up->combat_state = cstate;
                up->weapon_type = wtype;
                up->facing_angle = fang;
                up->combat_fatigue = cfat;
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t fecnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < fecnt && r.ok; ++i) {
            CombatFireEvent fe;
            fe.shooter_id = r.read_pod<uint64_t>();
            fe.target_id = r.read_pod<uint64_t>();
            fe.weapon_type = r.read_pod<uint8_t>();
            fe.sx = r.read_pod<float>();
            fe.sy = r.read_pod<float>();
            fe.hx = r.read_pod<float>();
            fe.hy = r.read_pod<float>();
            fe.dmg = r.read_pod<float>();
            if (pending_fire_events.size() < 240) pending_fire_events.push_back(fe);
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t decnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < decnt && r.ok; ++i) {
            CombatDestroyEvent de;
            de.unit_id = r.read_pod<uint64_t>();
            de.country_id = r.read_pod<int32_t>();
            de.type_id = r.read_str();
            de.x = r.read_pod<float>();
            de.y = r.read_pod<float>();
            if (pending_destroy_events.size() < 120) pending_destroy_events.push_back(de);
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t sqcnt = r.read_pod<uint32_t>();
        synced_spawn_badges.clear();
        for (uint32_t i = 0; i < sqcnt && r.ok; ++i) {
            SpawnQueueBadge b;
            b.country_id = r.read_pod<int32_t>();
            b.source_id = r.read_pod<int32_t>();
            b.x = r.read_pod<float>();
            b.y = r.read_pod<float>();
            b.count = r.read_pod<int32_t>();
            b.is_base = r.read_pod<bool>();
            synced_spawn_badges.push_back(b);
        }
    }
    // Stage 2 Sync (PWSV v9+)
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t flcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < flcnt && r.ok; ++i) {
            uint32_t idx = r.read_pod<uint32_t>();
            uint8_t lvl = r.read_pod<uint8_t>();
            if (idx < cell_fallout_lvl.size()) {
                cell_fallout_lvl[idx] = lvl;
                mark_cell_dirty(idx);
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t mcnt = r.read_pod<uint32_t>();
        if (r.ok && mcnt < 512) {
            active_missiles.clear();
            active_missiles.reserve(mcnt);
            for (uint32_t i = 0; i < mcnt && r.ok; ++i) {
                ActiveMissile m;
                m.id = r.read_pod<uint64_t>();
                m.attacker_id = r.read_pod<int32_t>();
                m.target_cid = r.read_pod<int32_t>();
                m.sx = r.read_pod<float>();
                m.sy = r.read_pod<float>();
                m.tx = r.read_pod<float>();
                m.ty = r.read_pod<float>();
                m.cur_x = r.read_pod<float>();
                m.cur_y = r.read_pod<float>();
                m.alt = r.read_pod<float>();
                m.angle = r.read_pod<float>();
                m.progress = r.read_pod<float>();
                m.speed_per_tick = r.read_pod<float>();
                m.arc_height = r.read_pod<float>();
                m.intercept_t = r.read_pod<float>();
                m.strategic = r.read_pod<bool>();
                m.will_intercept = r.read_pod<bool>();
                m.phase = r.read_pod<uint8_t>();
                active_missiles.push_back(m);
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t ndcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < ndcnt && r.ok; ++i) {
            NukeDetonationEvent ev;
            ev.x = r.read_pod<float>();
            ev.y = r.read_pod<float>();
            ev.alt = r.read_pod<float>();
            ev.wind_angle = r.read_pod<float>();
            ev.blast_r = r.read_pod<float>();
            ev.strategic = r.read_pod<bool>();
            ev.intercepted = r.read_pod<bool>();
            if (pending_nuke_detonations.size() < 48) pending_nuke_detonations.push_back(ev);
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t trcnt = r.read_pod<uint32_t>();
        if (r.ok && trcnt < 1024) {
            maritime_trade_routes.clear();
            for (uint32_t i = 0; i < trcnt && r.ok; ++i) {
                MaritimeTradeRoute tr;
                tr.id = r.read_pod<int32_t>();
                tr.owner_id = r.read_pod<int32_t>();
                tr.port_a_region_id = r.read_pod<int32_t>();
                tr.port_b_region_id = r.read_pod<int32_t>();
                tr.partner_country_id = r.read_pod<int32_t>();
                tr.ship_id = r.read_pod<uint64_t>();
                tr.port_a_wx = r.read_pod<float>();
                tr.port_a_wy = r.read_pod<float>();
                tr.port_b_wx = r.read_pod<float>();
                tr.port_b_wy = r.read_pod<float>();
                tr.heading_to_b = r.read_pod<bool>();
                tr.blockaded = r.read_pod<bool>();
                tr.active = r.read_pod<bool>();
                tr.daily_value = r.read_pod<double>();
                uint32_t spn = r.read_pod<uint32_t>();
                if (r.ok && spn < 2048) {
                    tr.sea_path.reserve(spn);
                    for (uint32_t k = 0; k < spn && r.ok; ++k) {
                        float spx = r.read_pod<float>();
                        float spy = r.read_pod<float>();
                        tr.sea_path.emplace_back(spx, spy);
                    }
                }
                maritime_trade_routes[tr.id] = std::move(tr);
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t u9cnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < u9cnt && r.ok; ++i) {
            uint64_t uid = r.read_pod<uint64_t>();
            uint8_t am = r.read_pod<uint8_t>();
            float aa = r.read_pod<float>();
            float af = r.read_pod<float>();
            uint8_t nm = r.read_pod<uint8_t>();
            uint64_t esid = r.read_pod<uint64_t>();
            uint64_t etid = r.read_pod<uint64_t>();
            int32_t trid = r.read_pod<int32_t>();
            int32_t ccnt = r.read_pod<int32_t>();
            if (UnitData *up = units.find_ptr(uid)) {
                up->air_mission = am;
                up->air_ammo = aa;
                up->air_fuel = af;
                up->naval_mission = nm;
                up->embarked_ship_id = esid;
                up->escort_target_id = etid;
                up->trade_route_id = trid;
                up->cached_cargo_count = ccnt;
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t c9cnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < c9cnt && r.ok; ++i) {
            int32_t cid = r.read_pod<int32_t>();
            double mti = r.read_pod<double>();
            int32_t atr = r.read_pod<int32_t>();
            if (countries.count(cid)) {
                countries[cid].cached_maritime_trade_income = mti;
                countries[cid].cached_active_trade_routes = atr;
            }
        }
    }
    if (r.ok && r.pos < r.size) {
        apply_geo_network_delta(r.data, r.size, r.pos);
    }
}

PackedByteArray PixelWarSim::serialize_world_bytes() const {
    BinWriter w;
    w.write_pod(PWSV_MAGIC);
    w.write_pod(PWSV_VERSION);
    w.write_pod(grid_w);
    w.write_pod(grid_h);
    w.write_pod(difficulty);
    w.write_pod(sim_tick);
    w.write_pod(game_year);
    w.write_pod(game_month);
    w.write_pod(game_day);
    w.write_pod(next_unit_id);
    w.write_pod(next_lasso_id);
    w.write_pod(next_alliance_id);
    w.write_pod(next_region_id);
    w.write_pod(next_country_id);
    w.write_pod(next_battle_id);
    w.write_pod(next_construction_id);

    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    w.write_bytes(cell_owner.data(), total * sizeof(uint16_t));
    w.write_bytes(cell_region.data(), total * sizeof(uint16_t));
    w.write_bytes(cell_terrain.data(), total * sizeof(uint8_t));
    w.write_bytes(cell_flags.data(), total * sizeof(uint8_t));

    // Sparse active captures
    w.write_pod(static_cast<uint32_t>(active_captures.size()));
    for (const auto &kv : active_captures) {
        w.write_pod(kv.first);
        w.write_pod(kv.second.capturer);
        w.write_pod(kv.second.progress);
    }

    // Sparse nuclear fallout
    w.write_pod(static_cast<uint32_t>(active_fallout.size()));
    for (const auto &kv : active_fallout) {
        w.write_pod(kv.first);
        w.write_pod(kv.second);
    }

    // Regions
    w.write_pod(static_cast<uint32_t>(regions.size()));
    for (const auto &kv : regions) {
        const auto &r = kv.second;
        w.write_pod(r.id);
        w.write_str(r.name);
        w.write_str(r.city_name);
        w.write_pod(r.owner_id);
        w.write_pod(r.core_owner_id);
        w.write_pod(r.is_capital);
        w.write_pod(r.is_coastal);
        w.write_pod(r.cx);
        w.write_pod(r.cy);
        w.write_pod(r.population);
        w.write_pod(r.housing_capacity);
        w.write_pod(r.housing_districts);
        w.write_pod(r.civ_factories);
        w.write_pod(r.mil_factories);
        w.write_pod(r.dockyards);
        w.write_pod(r.power_plants);
        w.write_pod(r.infrastructure);
        w.write_pod(r.bunkers);
        w.write_pod(r.aa_batteries);
        w.write_pod(r.shelters);
        w.write_pod(r.nuclear_silos);
        w.write_pod(r.oil_wells);
        w.write_pod(r.steel_mines);
        w.write_pod(r.tungsten_mines);
        w.write_pod(r.uranium_mines);
        w.write_pod(r.farms);
    }

    // Countries
    w.write_pod(static_cast<uint32_t>(countries.size()));
    for (const auto &kv : countries) {
        const auto &c = kv.second;
        w.write_pod(c.id);
        w.write_str(c.iso_code);
        w.write_str(c.name);
        w.write_str(c.capital_name);
        w.write_str(c.leader_name);
        w.write_str(c.currency_name);
        w.write_str(c.currency_code);
        w.write_str(c.bonus_text);
        w.write_str(c.continent);
        w.write_pod(c.color_rgb);
        w.write_str(c.flag_layout);
        w.write_pod(c.flag_c1);
        w.write_pod(c.flag_c2);
        w.write_pod(c.flag_c3);
        w.write_str(c.flag_emblem);
        w.write_str(c.government);
        w.write_pod(c.conscription_law);
        w.write_pod(c.tax_law);
        w.write_pod(c.is_ai);
        w.write_str(c.ai_archetype);
        w.write_pod(c.alive);
        w.write_pod(c.treasury);
        w.write_pod(c.gdp_billions);
        w.write_pod(c.stability);
        w.write_pod(c.happiness);
        w.write_pod(c.war_support);
        w.write_pod(c.total_population);
        w.write_pod(c.manpower);
        w.write_pod(c.housing_capacity);
        w.write_pod(c.pending_mobilization);
        w.write_pod(c.mobilization_days_left);
        w.write_pod(c.mobilization_daily_rate);
        w.write_pod(c.res_oil);
        w.write_pod(c.res_steel);
        w.write_pod(c.res_tungsten);
        w.write_pod(c.res_uranium);
        w.write_pod(c.res_food);
        w.write_pod(c.res_power);
        w.write_pod(c.res_enriched_uranium);
        w.write_pod(c.nukes_tactical);
        w.write_pod(c.nukes_strategic);
        w.write_str(c.active_research_id);
        w.write_pod(c.research_progress);
        w.write_str_vec(c.completed_techs);
        w.write_pod(c.alliance_id);
        w.write_pod(c.alliance_joined_tick);
        w.write_pod(c.overlord_id);
        w.write_pod(c.autonomy);
        w.write_pod(c.rebellion_risk);
        w.write_pod(c.capital_occupied_by);
        w.write_pod(c.starting_cells);
        w.write_pod(c.current_cells);
        w.write_pod(c.war_cooldown_ticks);
        w.write_i32_vec(c.wars_with);
        w.write_pod(static_cast<uint32_t>(c.war_goals.size()));
        for (const auto &wg : c.war_goals) {
            w.write_pod(wg.first);
            w.write_str(wg.second);
        }
        w.write_pod(static_cast<uint32_t>(c.relations.size()));
        for (const auto &rl : c.relations) {
            w.write_pod(rl.first);
            w.write_pod(rl.second);
        }
        w.write_i32_vec(c.non_aggression_with);
        w.write_i32_vec(c.mil_access_with);
        w.write_pod(c.cap_x);
        w.write_pod(c.cap_y);
        w.write_pod(c.label_x);
        w.write_pod(c.label_y);
        w.write_pod(c.label_span);
        w.write_pod(c.area_px);
        w.write_pod(static_cast<uint32_t>(c.custom_variants.size()));
        for (const auto &v : c.custom_variants) {
            w.write_str(v.base_type);
            w.write_str(v.name);
            w.write_pod(v.atk_mult);
            w.write_pod(v.def_mult);
            w.write_pod(v.spd_mult);
        }
    }

    // Units
    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.country_id);
        w.write_str(u.type_id);
        w.write_str(u.model_name);
        w.write_pod(u.domain);
        w.write_pod(u.x);
        w.write_pod(u.y);
        w.write_pod(u.target_x);
        w.write_pod(u.target_y);
        w.write_pod(u.hp);
        w.write_pod(u.max_hp);
        w.write_pod(u.org);
        w.write_pod(u.attack);
        w.write_pod(u.defense);
        w.write_pod(u.breakthrough);
        w.write_pod(u.speed);
        w.write_pod(u.supply);
        w.write_pod(u.lasso_order_id);
    }

    // Active Lasso Orders
    w.write_pod(static_cast<uint32_t>(lasso_orders.size()));
    for (const auto &kv : lasso_orders) {
        const auto &o = kv.second;
        w.write_pod(o.id);
        w.write_pod(o.country_id);
        w.write_pod(o.arrow_mode);
        w.write_pod(o.active);
        w.write_pod(o.active_ticks);
        w.write_f32_vec(o.poly_x);
        w.write_f32_vec(o.poly_y);
        w.write_u32_vec(o.target_cells);
    }

    // Alliances
    w.write_pod(static_cast<uint32_t>(alliances.size()));
    for (const auto &kv : alliances) {
        const auto &a = kv.second;
        w.write_pod(a.id);
        w.write_str(a.name);
        w.write_str(a.emblem);
        w.write_str(a.color_hex);
        w.write_pod(a.leader_id);
        w.write_i32_vec(a.members);
    }

    // Active Battles
    w.write_pod(static_cast<uint32_t>(active_battles.size()));
    for (const auto &kv : active_battles) {
        const auto &b = kv.second;
        w.write_pod(b.id);
        w.write_pod(b.x);
        w.write_pod(b.y);
        w.write_pod(b.attacker_id);
        w.write_pod(b.defender_id);
        w.write_pod(b.attacker_power);
        w.write_pod(b.defender_power);
        w.write_pod(b.progress);
        w.write_pod(b.active_ticks);
    }

    // Construction Queue
    w.write_pod(static_cast<uint32_t>(construction_queue.size()));
    for (const auto &ord : construction_queue) {
        w.write_pod(ord.id);
        w.write_pod(ord.country_id);
        w.write_pod(ord.region_id);
        w.write_str(ord.building_type);
        w.write_str(ord.started_by);
        w.write_pod(ord.count);
        w.write_pod(ord.days_left);
        w.write_pod(ord.total_days);
    }

    // Unit Production Queue (PWSV v4+)
    w.write_pod(next_unit_prod_id);
    w.write_pod(static_cast<uint32_t>(unit_production_queue.size()));
    for (const auto &ord : unit_production_queue) {
        w.write_pod(ord.id);
        w.write_pod(ord.country_id);
        w.write_pod(ord.region_id);
        w.write_str(ord.unit_type);
        w.write_str(ord.variant_name);
        w.write_pod(ord.days_left);
        w.write_pod(ord.total_days);
    }

    // PWSV v5+: War Records, UN Resolutions, Military Bases, Unit Garrisons & Country Charter Timers
    w.write_pod(next_war_id);
    w.write_pod(next_un_res_id);
    w.write_pod(next_base_id);

    w.write_pod(static_cast<uint32_t>(active_wars.size()));
    for (const auto &wkv : active_wars) {
        const auto &wr = wkv.second;
        w.write_pod(wr.id);
        w.write_str(wr.name);
        w.write_str(wr.war_goal);
        w.write_pod(wr.started_tick);
        w.write_str(wr.started_date);
        w.write_pod(wr.active);
        w.write_pod(static_cast<uint32_t>(wr.attackers.size()));
        for (const auto &p : wr.attackers) {
            w.write_pod(p.country_id); w.write_str(p.join_reason);
            w.write_pod(p.manpower_lost); w.write_pod(p.equipment_lost); w.write_pod(p.divisions_lost);
        }
        w.write_pod(static_cast<uint32_t>(wr.defenders.size()));
        for (const auto &p : wr.defenders) {
            w.write_pod(p.country_id); w.write_str(p.join_reason);
            w.write_pod(p.manpower_lost); w.write_pod(p.equipment_lost); w.write_pod(p.divisions_lost);
        }
        w.write_pod(static_cast<uint32_t>(wr.captured_city_controllers.size()));
        for (const auto &ckv : wr.captured_city_controllers) {
            w.write_pod(ckv.first);
            w.write_pod(ckv.second);
        }
        w.write_pod(static_cast<uint32_t>(wr.cell_orig_owner.size()));
        for (const auto &okv : wr.cell_orig_owner) {
            w.write_pod(okv.first);
            w.write_pod(okv.second);
        }
    }
    w.write_pod(next_peace_conf_id);
    w.write_pod(static_cast<uint32_t>(pending_peace_conferences.size()));
    for (const auto &pc : pending_peace_conferences) {
        w.write_pod(pc.id); w.write_pod(pc.war_id); w.write_pod(pc.winner_id);
        w.write_pod(pc.loser_id); w.write_pod(pc.capitulation_pct); w.write_pod(pc.forced_capitulation);
    }

    w.write_pod(static_cast<uint32_t>(un_resolutions.size()));
    for (const auto &res : un_resolutions) {
        w.write_pod(res.id); w.write_str(res.type);
        w.write_pod(res.target_cid); w.write_pod(res.proposer_cid); w.write_pod(res.secondary_cid);
        w.write_str(res.title); w.write_str(res.desc); w.write_str(res.date_str);
        w.write_pod(res.days_remaining); w.write_pod(res.votes_for); w.write_pod(res.votes_against);
        w.write_pod(res.votes_abstain); w.write_pod(res.active);
    }

    w.write_pod(static_cast<uint32_t>(military_bases.size()));
    for (const auto &bkv : military_bases) {
        const auto &mb = bkv.second;
        w.write_pod(mb.id); w.write_pod(mb.owner_id); w.write_pod(mb.host_country_id); w.write_pod(mb.region_id);
        w.write_str(mb.name); w.write_str(mb.built_by); w.write_pod(mb.x); w.write_pod(mb.y);
        w.write_pod(mb.level); w.write_pod(mb.fort_level); w.write_pod(mb.aa_level);
        w.write_pod(mb.supply_stock); w.write_pod(mb.build_days_left); w.write_pod(mb.total_build_days);
    }

    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.garrison_base_id);
        w.write_pod(u.heading_to_base_id);
    }
    w.write_pod(static_cast<uint32_t>(countries.size()));
    for (const auto &ckv : countries) {
        w.write_pod(ckv.first);
        w.write_pod(ckv.second.aggression_infamy);
        w.write_pod(ckv.second.un_sanctions_days);
        w.write_pod(ckv.second.npt_isolation_days);
        w.write_pod(ckv.second.nato_sanctions_days);
        w.write_pod(ckv.second.csto_exercise_bonus_days);
        w.write_pod(ckv.second.lend_lease_received_count);
        w.write_str(ckv.second.active_research_by);
    }
    w.write_pod(static_cast<uint32_t>(alliances.size()));
    for (const auto &akv : alliances) {
        w.write_pod(akv.first);
        w.write_str(akv.second.charter_type);
        w.write_pod(akv.second.council_cooldown_days);
        w.write_pod(akv.second.exercises_cooldown_days);
    }

    // PWSV v8+: Unit extended combat state & spawn release queue
    w.write_pod(next_spawn_release_id);
    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.target_unit_id);
        w.write_pod(u.combat_state);
        w.write_pod(u.facing_angle);
        w.write_pod(u.combat_fatigue);
        w.write_pod(u.out_of_combat_ticks);
    }
    w.write_pod(static_cast<uint32_t>(spawn_release_queue.size()));
    for (const auto &ord : spawn_release_queue) {
        w.write_pod(ord.id);
        w.write_pod(ord.country_id);
        w.write_pod(ord.spawn_source_id);
        w.write_str(ord.unit_type);
        w.write_str(ord.variant_name);
        w.write_pod(ord.into_garrison);
    }

    // PWSV v9+: Ballistic Missiles, Fallout Zones, Maritime Trade Routes & Unit Air/Naval State
    w.write_pod(next_missile_id);
    w.write_pod(next_fallout_zone_id);
    w.write_pod(next_trade_route_id);

    w.write_pod(static_cast<uint32_t>(active_missiles.size()));
    for (const auto &m : active_missiles) {
        w.write_pod(m.id);
        w.write_pod(m.attacker_id);
        w.write_pod(m.target_cid);
        w.write_pod(m.sx);
        w.write_pod(m.sy);
        w.write_pod(m.tx);
        w.write_pod(m.ty);
        w.write_pod(m.cur_x);
        w.write_pod(m.cur_y);
        w.write_pod(m.alt);
        w.write_pod(m.angle);
        w.write_pod(m.progress);
        w.write_pod(m.speed_per_tick);
        w.write_pod(m.arc_height);
        w.write_pod(m.intercept_t);
        w.write_pod(m.strategic);
        w.write_pod(m.will_intercept);
        w.write_pod(m.phase);
    }

    w.write_pod(static_cast<uint32_t>(fallout_zones.size()));
    for (const auto &fz : fallout_zones) {
        w.write_pod(fz.id);
        w.write_pod(fz.x);
        w.write_pod(fz.y);
        w.write_pod(fz.wind_angle);
        w.write_pod(fz.core_r);
        w.write_pod(fz.plume_len);
        w.write_pod(fz.plume_w);
        w.write_pod(fz.ticks_left);
        w.write_pod(fz.max_ticks);
        w.write_pod(fz.strategic);
    }

    w.write_pod(static_cast<uint32_t>(maritime_trade_routes.size()));
    for (const auto &tkv : maritime_trade_routes) {
        const auto &tr = tkv.second;
        w.write_pod(tr.id);
        w.write_pod(tr.owner_id);
        w.write_pod(tr.port_a_region_id);
        w.write_pod(tr.port_b_region_id);
        w.write_pod(tr.partner_country_id);
        w.write_pod(tr.ship_id);
        w.write_pod(tr.port_a_wx);
        w.write_pod(tr.port_a_wy);
        w.write_pod(tr.port_b_wx);
        w.write_pod(tr.port_b_wy);
        w.write_pod(tr.heading_to_b);
        w.write_pod(tr.blockaded);
        w.write_pod(tr.active);
        w.write_pod(tr.daily_value);
        w.write_pod(static_cast<uint32_t>(tr.sea_path.size()));
        for (const Vector2 &sp : tr.sea_path) {
            w.write_pod(sp.x);
            w.write_pod(sp.y);
        }
    }

    w.write_pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.write_pod(u.id);
        w.write_pod(u.air_mission);
        w.write_pod(u.air_prev_mission);
        w.write_pod(u.air_ammo);
        w.write_pod(u.air_fuel);
        w.write_pod(u.naval_mission);
        w.write_pod(u.embarked_ship_id);
        w.write_pod(u.heading_to_ship_id);
        w.write_pod(u.escort_target_id);
        w.write_pod(u.trade_route_id);
        w.write_pod(u.landing_x);
        w.write_pod(u.landing_y);
    }

    serialize_geo_economy_v10(w.buf);

    return zstd_compress_framed(w.buf.data(), w.buf.size());
}

bool PixelWarSim::deserialize_world_bytes(const PackedByteArray &compressed) {
    if (compressed.is_empty()) return false;
    PackedByteArray raw = zstd_decompress_framed(compressed);
    if (raw.is_empty()) return false;

    BinReader r{raw.ptr(), static_cast<size_t>(raw.size()), 0, true};
    uint32_t magic = r.read_pod<uint32_t>();
    uint32_t ver = r.read_pod<uint32_t>();
    if (!r.ok || magic != PWSV_MAGIC || (ver < 3u || ver > PWSV_VERSION)) return false;

    grid_w = r.read_pod<int32_t>();
    grid_h = r.read_pod<int32_t>();
    difficulty = r.read_pod<int32_t>();
    sim_tick = r.read_pod<uint64_t>();
    game_year = r.read_pod<int32_t>();
    game_month = r.read_pod<int32_t>();
    game_day = r.read_pod<int32_t>();
    next_unit_id = (ver >= 8u) ? r.read_pod<uint64_t>() : static_cast<uint64_t>(r.read_pod<int32_t>());
    next_lasso_id = r.read_pod<int32_t>();
    next_alliance_id = r.read_pod<int32_t>();
    next_region_id = r.read_pod<int32_t>();
    next_country_id = r.read_pod<int32_t>();
    next_battle_id = r.read_pod<int32_t>();
    next_construction_id = r.read_pod<int32_t>();
    if (!r.ok || grid_w <= 0 || grid_h <= 0 || grid_w > 8192 || grid_h > 4096) return false;
    configure_chunk_grid();
    sandbox = SandboxSettings{};
    sandbox_start_mult_applied = false;
    net_last_sandbox_hash = 0;

    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    cell_owner.resize(total);
    cell_region.resize(total);
    cell_terrain.resize(total);
    cell_flags.resize(total);

    r.read_bytes(cell_owner.data(), total * sizeof(uint16_t));
    r.read_bytes(cell_region.data(), total * sizeof(uint16_t));
    r.read_bytes(cell_terrain.data(), total * sizeof(uint8_t));
    r.read_bytes(cell_flags.data(), total * sizeof(uint8_t));

    cell_capture_prog.assign(total, 0u);
    active_captures.clear();
    uint32_t acnt_cap = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < acnt_cap && r.ok; ++i) {
        uint32_t idx = r.read_pod<uint32_t>();
        uint16_t capr = r.read_pod<uint16_t>();
        uint8_t prog = r.read_pod<uint8_t>();
        active_captures[idx] = ActiveCapture{capr, prog};
        if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = prog;
    }

    active_fallout.clear();
    uint32_t fcnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < fcnt && r.ok; ++i) {
        uint32_t idx = r.read_pod<uint32_t>();
        uint16_t ticks = r.read_pod<uint16_t>();
        active_fallout[idx] = ticks;
    }

    regions.clear();
    uint32_t rcnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < rcnt && r.ok; ++i) {
        RegionData reg;
        reg.id = r.read_pod<int32_t>();
        reg.name = r.read_str();
        reg.city_name = r.read_str();
        reg.owner_id = r.read_pod<int32_t>();
        reg.core_owner_id = r.read_pod<int32_t>();
        reg.is_capital = r.read_pod<bool>();
        reg.is_coastal = r.read_pod<bool>();
        reg.cx = r.read_pod<float>();
        reg.cy = r.read_pod<float>();
        reg.population = r.read_pod<int64_t>();
        reg.housing_capacity = r.read_pod<int64_t>();
        reg.housing_districts = r.read_pod<int32_t>();
        reg.civ_factories = r.read_pod<int32_t>();
        reg.mil_factories = r.read_pod<int32_t>();
        reg.dockyards = r.read_pod<int32_t>();
        reg.power_plants = r.read_pod<int32_t>();
        reg.infrastructure = r.read_pod<int32_t>();
        reg.bunkers = r.read_pod<int32_t>();
        reg.aa_batteries = r.read_pod<int32_t>();
        reg.shelters = r.read_pod<int32_t>();
        reg.nuclear_silos = r.read_pod<int32_t>();
        reg.oil_wells = r.read_pod<int32_t>();
        reg.steel_mines = r.read_pod<int32_t>();
        reg.tungsten_mines = r.read_pod<int32_t>();
        reg.uranium_mines = r.read_pod<int32_t>();
        reg.farms = r.read_pod<int32_t>();
        regions[reg.id] = std::move(reg);
    }

    countries.clear();
    uint32_t ccnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < ccnt && r.ok; ++i) {
        CountryData c;
        c.id = r.read_pod<int32_t>();
        c.iso_code = r.read_str();
        c.name = r.read_str();
        c.capital_name = r.read_str();
        c.leader_name = r.read_str();
        c.currency_name = r.read_str();
        c.currency_code = r.read_str();
        c.bonus_text = r.read_str();
        c.continent = r.read_str();
        c.color_rgb = r.read_pod<uint32_t>();
        c.flag_layout = r.read_str();
        c.flag_c1 = r.read_pod<uint32_t>();
        c.flag_c2 = r.read_pod<uint32_t>();
        c.flag_c3 = r.read_pod<uint32_t>();
        c.flag_emblem = r.read_str();
        c.government = r.read_str();
        c.conscription_law = r.read_pod<int32_t>();
        c.tax_law = r.read_pod<int32_t>();
        c.is_ai = r.read_pod<bool>();
        c.ai_archetype = r.read_str();
        c.alive = r.read_pod<bool>();
        c.treasury = r.read_pod<double>();
        c.gdp_billions = r.read_pod<double>();
        c.stability = r.read_pod<double>();
        c.happiness = r.read_pod<double>();
        c.war_support = r.read_pod<double>();
        c.total_population = r.read_pod<int64_t>();
        c.manpower = r.read_pod<int64_t>();
        c.housing_capacity = r.read_pod<int64_t>();
        c.pending_mobilization = r.read_pod<int64_t>();
        c.mobilization_days_left = r.read_pod<int32_t>();
        c.mobilization_daily_rate = r.read_pod<int64_t>();
        c.res_oil = r.read_pod<double>();
        c.res_steel = r.read_pod<double>();
        c.res_tungsten = r.read_pod<double>();
        c.res_uranium = r.read_pod<double>();
        c.res_food = r.read_pod<double>();
        c.res_power = r.read_pod<double>();
        c.res_enriched_uranium = r.read_pod<double>();
        c.nukes_tactical = r.read_pod<int32_t>();
        c.nukes_strategic = r.read_pod<int32_t>();
        c.active_research_id = r.read_str();
        c.research_progress = r.read_pod<double>();
        c.completed_techs = r.read_str_vec();
        c.alliance_id = r.read_pod<int32_t>();
        c.alliance_joined_tick = r.read_pod<uint64_t>();
        c.overlord_id = r.read_pod<int32_t>();
        c.autonomy = r.read_pod<double>();
        c.rebellion_risk = r.read_pod<double>();
        c.capital_occupied_by = r.read_pod<int32_t>();
        c.starting_cells = r.read_pod<uint32_t>();
        c.current_cells = r.read_pod<uint32_t>();
        c.war_cooldown_ticks = r.read_pod<int32_t>();
        c.wars_with = r.read_i32_vec();
        c.war_started_tick.clear();
        for (int32_t weid : c.wars_with) {
            c.war_started_tick[weid] = sim_tick;
        }
        uint32_t wgcnt = r.read_pod<uint32_t>();
        for (uint32_t j = 0; j < wgcnt && r.ok; ++j) {
            int32_t eid = r.read_pod<int32_t>();
            std::string g = r.read_str();
            c.war_goals[eid] = std::move(g);
        }
        uint32_t rlcnt = r.read_pod<uint32_t>();
        for (uint32_t j = 0; j < rlcnt && r.ok; ++j) {
            int32_t oid = r.read_pod<int32_t>();
            double rv = r.read_pod<double>();
            c.relations[oid] = rv;
        }
        c.non_aggression_with = r.read_i32_vec();
        c.mil_access_with = r.read_i32_vec();
        c.cap_x = r.read_pod<float>();
        c.cap_y = r.read_pod<float>();
        c.label_x = r.read_pod<float>();
        c.label_y = r.read_pod<float>();
        c.label_span = r.read_pod<float>();
        c.area_px = r.read_pod<uint32_t>();
        uint32_t vcnt = r.read_pod<uint32_t>();
        for (uint32_t v = 0; v < vcnt && r.ok; ++v) {
            UnitVariant uv;
            uv.base_type = r.read_str();
            uv.name = r.read_str();
            uv.atk_mult = r.read_pod<double>();
            uv.def_mult = r.read_pod<double>();
            uv.spd_mult = r.read_pod<double>();
            c.custom_variants.push_back(std::move(uv));
        }
        countries[c.id] = std::move(c);
    }

    units.clear();
    uint32_t ucnt = r.read_pod<uint32_t>();
    units.reserve(ucnt);
    for (uint32_t i = 0; i < ucnt && r.ok; ++i) {
        UnitData u;
        u.id = (ver >= 8u) ? r.read_pod<uint64_t>() : static_cast<uint64_t>(r.read_pod<int32_t>());
        u.country_id = r.read_pod<int32_t>();
        u.type_id = r.read_str();
        u.model_name = r.read_str();
        u.domain = r.read_pod<int32_t>();
        u.x = r.read_pod<float>();
        u.y = r.read_pod<float>();
        u.target_x = r.read_pod<float>();
        u.target_y = r.read_pod<float>();
        u.hp = r.read_pod<float>();
        u.max_hp = r.read_pod<float>();
        u.org = r.read_pod<float>();
        u.attack = r.read_pod<float>();
        u.defense = r.read_pod<float>();
        u.breakthrough = r.read_pod<float>();
        u.speed = r.read_pod<float>();
        u.supply = r.read_pod<float>();
        u.lasso_order_id = r.read_pod<int32_t>();
        init_unit_combat_stats(u);
        units.insert_or_assign(std::move(u));
    }

    lasso_orders.clear();
    ai_country_states.clear();
    uint32_t lcnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < lcnt && r.ok; ++i) {
        LassoOrder o;
        o.id = r.read_pod<int32_t>();
        o.country_id = r.read_pod<int32_t>();
        o.arrow_mode = r.read_pod<bool>();
        o.active = r.read_pod<bool>();
        o.active_ticks = r.read_pod<int32_t>();
        o.poly_x = r.read_f32_vec();
        o.poly_y = r.read_f32_vec();
        o.target_cells = r.read_u32_vec();
        lasso_orders[o.id] = std::move(o);
    }

    alliances.clear();
    uint32_t acnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < acnt && r.ok; ++i) {
        AllianceData a;
        a.id = r.read_pod<int32_t>();
        a.name = r.read_str();
        a.emblem = r.read_str();
        a.color_hex = r.read_str();
        a.leader_id = r.read_pod<int32_t>();
        a.members = r.read_i32_vec();
        a.charter_type = detect_charter_type(a.name);
        alliances[a.id] = std::move(a);
    }

    active_battles.clear();
    uint32_t bcnt_s = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < bcnt_s && r.ok; ++i) {
        BattleData b;
        b.id = r.read_pod<int32_t>();
        b.x = r.read_pod<float>();
        b.y = r.read_pod<float>();
        b.attacker_id = r.read_pod<int32_t>();
        b.defender_id = r.read_pod<int32_t>();
        b.attacker_power = r.read_pod<float>();
        b.defender_power = r.read_pod<float>();
        b.progress = r.read_pod<float>();
        b.active_ticks = r.read_pod<int32_t>();
        active_battles[b.id] = b;
    }

    construction_queue.clear();
    uint32_t qcnt = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < qcnt && r.ok; ++i) {
        ConstructionOrder ord;
        ord.id = r.read_pod<int32_t>();
        ord.country_id = r.read_pod<int32_t>();
        ord.region_id = r.read_pod<int32_t>();
        ord.building_type = r.read_str();
        if (ver >= 7u) ord.started_by = r.read_str();
        ord.count = r.read_pod<int32_t>();
        ord.days_left = r.read_pod<int32_t>();
        ord.total_days = r.read_pod<int32_t>();
        construction_queue.push_back(std::move(ord));
    }

    unit_production_queue.clear();
    next_unit_prod_id = 1;
    if (ver >= 4u) {
        next_unit_prod_id = r.read_pod<int32_t>();
        uint32_t uqcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < uqcnt && r.ok; ++i) {
            UnitProductionOrder ord;
            ord.id = r.read_pod<int32_t>();
            ord.country_id = r.read_pod<int32_t>();
            ord.region_id = r.read_pod<int32_t>();
            ord.unit_type = r.read_str();
            ord.variant_name = r.read_str();
            ord.days_left = r.read_pod<int32_t>();
            ord.total_days = r.read_pod<int32_t>();
            unit_production_queue.push_back(std::move(ord));
        }
    }

    active_wars.clear();
    pending_peace_conferences.clear();
    pending_diplo_proposals.clear();
    next_diplo_prop_id = 1;
    un_resolutions.clear();
    military_bases.clear();
    next_war_id = 1;
    next_un_res_id = 1;
    next_base_id = 1;
    next_peace_conf_id = 1;
    if (ver >= 5u && r.ok) {
        next_war_id = r.read_pod<int32_t>();
        next_un_res_id = r.read_pod<int32_t>();
        next_base_id = r.read_pod<int32_t>();

        uint32_t wcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < wcnt && r.ok; ++i) {
            WarRecord wr;
            wr.id = r.read_pod<int32_t>();
            wr.name = r.read_str();
            wr.war_goal = r.read_str();
            wr.started_tick = r.read_pod<uint64_t>();
            wr.started_date = r.read_str();
            wr.active = r.read_pod<bool>();
            uint32_t ac = r.read_pod<uint32_t>();
            for (uint32_t j = 0; j < ac && r.ok; ++j) {
                WarParticipant p;
                p.country_id = r.read_pod<int32_t>(); p.join_reason = r.read_str();
                p.manpower_lost = r.read_pod<int64_t>(); p.equipment_lost = r.read_pod<int32_t>(); p.divisions_lost = r.read_pod<int32_t>();
                wr.attackers.push_back(std::move(p));
            }
            uint32_t dc = r.read_pod<uint32_t>();
            for (uint32_t j = 0; j < dc && r.ok; ++j) {
                WarParticipant p;
                p.country_id = r.read_pod<int32_t>(); p.join_reason = r.read_str();
                p.manpower_lost = r.read_pod<int64_t>(); p.equipment_lost = r.read_pod<int32_t>(); p.divisions_lost = r.read_pod<int32_t>();
                wr.defenders.push_back(std::move(p));
            }
            if (ver >= 6u) {
                uint32_t cc = r.read_pod<uint32_t>();
                for (uint32_t j = 0; j < cc && r.ok; ++j) {
                    int32_t rid = r.read_pod<int32_t>();
                    int32_t ctrl = r.read_pod<int32_t>();
                    wr.captured_city_controllers[rid] = ctrl;
                }
                uint32_t oc = r.read_pod<uint32_t>();
                for (uint32_t j = 0; j < oc && r.ok; ++j) {
                    uint32_t cidx = r.read_pod<uint32_t>();
                    uint16_t orig = r.read_pod<uint16_t>();
                    wr.cell_orig_owner[cidx] = orig;
                }
            } else {
                (void)r.read_str_vec(); // Legacy v5 captured_cities string vector
            }
            active_wars[wr.id] = std::move(wr);
        }
        if (ver >= 6u) {
            next_peace_conf_id = r.read_pod<int32_t>();
            uint32_t pcc = r.read_pod<uint32_t>();
            for (uint32_t i = 0; i < pcc && r.ok; ++i) {
                PendingPeaceConference pc;
                pc.id = r.read_pod<int32_t>(); pc.war_id = r.read_pod<int32_t>();
                pc.winner_id = r.read_pod<int32_t>(); pc.loser_id = r.read_pod<int32_t>();
                pc.capitulation_pct = r.read_pod<double>(); pc.forced_capitulation = r.read_pod<bool>();
                pending_peace_conferences.push_back(pc);
            }
        }

        uint32_t rescnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < rescnt && r.ok; ++i) {
            UNResolution res;
            res.id = r.read_pod<int32_t>(); res.type = r.read_str();
            res.target_cid = r.read_pod<int32_t>(); res.proposer_cid = r.read_pod<int32_t>(); res.secondary_cid = r.read_pod<int32_t>();
            res.title = r.read_str(); res.desc = r.read_str(); res.date_str = r.read_str();
            res.days_remaining = r.read_pod<int32_t>(); res.votes_for = r.read_pod<int32_t>();
            res.votes_against = r.read_pod<int32_t>(); res.votes_abstain = r.read_pod<int32_t>(); res.active = r.read_pod<bool>();
            un_resolutions.push_back(std::move(res));
        }

        uint32_t mbcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < mbcnt && r.ok; ++i) {
            MilitaryBaseData mb;
            mb.id = r.read_pod<int32_t>(); mb.owner_id = r.read_pod<int32_t>();
            mb.host_country_id = r.read_pod<int32_t>(); mb.region_id = r.read_pod<int32_t>();
            mb.name = r.read_str();
            if (ver >= 7u) mb.built_by = r.read_str();
            mb.x = r.read_pod<float>(); mb.y = r.read_pod<float>();
            mb.level = r.read_pod<int32_t>(); mb.fort_level = r.read_pod<int32_t>(); mb.aa_level = r.read_pod<int32_t>();
            mb.supply_stock = r.read_pod<float>(); mb.build_days_left = r.read_pod<int32_t>(); mb.total_build_days = r.read_pod<int32_t>();
            military_bases[mb.id] = std::move(mb);
        }

        uint32_t ugcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < ugcnt && r.ok; ++i) {
            uint64_t uid = (ver >= 8u) ? r.read_pod<uint64_t>() : static_cast<uint64_t>(r.read_pod<int32_t>());
            int32_t gbid = r.read_pod<int32_t>();
            int32_t hbid = r.read_pod<int32_t>();
            if (UnitData *up = units.find_ptr(uid)) {
                up->garrison_base_id = gbid;
                up->heading_to_base_id = hbid;
            }
        }
        uint32_t cgcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < cgcnt && r.ok; ++i) {
            int32_t cid = r.read_pod<int32_t>();
            double inf = r.read_pod<double>();
            int32_t uns = r.read_pod<int32_t>();
            int32_t npt = r.read_pod<int32_t>();
            int32_t nat = r.read_pod<int32_t>();
            int32_t cst = r.read_pod<int32_t>();
            int32_t llc = r.read_pod<int32_t>();
            std::string arby;
            if (ver >= 7u) arby = r.read_str();
            if (countries.count(cid)) {
                auto &c = countries[cid];
                c.aggression_infamy = inf; c.un_sanctions_days = uns; c.npt_isolation_days = npt;
                c.nato_sanctions_days = nat; c.csto_exercise_bonus_days = cst; c.lend_lease_received_count = llc;
                if (ver >= 7u) c.active_research_by = std::move(arby);
            }
        }
        uint32_t agcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < agcnt && r.ok; ++i) {
            int32_t aid = r.read_pod<int32_t>();
            std::string ct = r.read_str();
            int32_t ccd = r.read_pod<int32_t>();
            int32_t ecd = r.read_pod<int32_t>();
            if (alliances.count(aid)) {
                alliances[aid].charter_type = ct;
                alliances[aid].council_cooldown_days = ccd;
                alliances[aid].exercises_cooldown_days = ecd;
            }
        }
    }

    spawn_release_queue.clear();
    spawn_source_cooldown.clear();
    synced_spawn_badges.clear();
    pending_fire_events.clear();
    net_fire_events.clear();
    pending_destroy_events.clear();
    net_destroy_events.clear();
    next_spawn_release_id = 1;
    if (ver >= 8u && r.ok) {
        next_spawn_release_id = r.read_pod<uint64_t>();
        uint32_t uecnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < uecnt && r.ok; ++i) {
            uint64_t uid = r.read_pod<uint64_t>();
            uint64_t tuid = r.read_pod<uint64_t>();
            uint8_t cstate = r.read_pod<uint8_t>();
            float fang = r.read_pod<float>();
            float cfat = r.read_pod<float>();
            int32_t ooc = r.read_pod<int32_t>();
            if (UnitData *up = units.find_ptr(uid)) {
                up->target_unit_id = tuid;
                up->combat_state = cstate;
                up->facing_angle = fang;
                up->combat_fatigue = cfat;
                up->out_of_combat_ticks = ooc;
            }
        }
        uint32_t sqcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < sqcnt && r.ok; ++i) {
            SpawnReleaseOrder ord;
            ord.id = r.read_pod<uint64_t>();
            ord.country_id = r.read_pod<int32_t>();
            ord.spawn_source_id = r.read_pod<int32_t>();
            ord.unit_type = r.read_str();
            ord.variant_name = r.read_str();
            ord.into_garrison = r.read_pod<bool>();
            spawn_release_queue.push_back(std::move(ord));
        }
    }

    active_missiles.clear();
    fallout_zones.clear();
    pending_nuke_detonations.clear();
    net_nuke_detonations.clear();
    maritime_trade_routes.clear();
    next_missile_id = 1;
    next_fallout_zone_id = 1;
    next_trade_route_id = 1;
    if (ver >= 9u && r.ok) {
        next_missile_id = r.read_pod<uint64_t>();
        next_fallout_zone_id = r.read_pod<int32_t>();
        next_trade_route_id = r.read_pod<int32_t>();

        uint32_t mcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < mcnt && r.ok; ++i) {
            ActiveMissile m;
            m.id = r.read_pod<uint64_t>();
            m.attacker_id = r.read_pod<int32_t>();
            m.target_cid = r.read_pod<int32_t>();
            m.sx = r.read_pod<float>();
            m.sy = r.read_pod<float>();
            m.tx = r.read_pod<float>();
            m.ty = r.read_pod<float>();
            m.cur_x = r.read_pod<float>();
            m.cur_y = r.read_pod<float>();
            m.alt = r.read_pod<float>();
            m.angle = r.read_pod<float>();
            m.progress = r.read_pod<float>();
            m.speed_per_tick = r.read_pod<float>();
            m.arc_height = r.read_pod<float>();
            m.intercept_t = r.read_pod<float>();
            m.strategic = r.read_pod<bool>();
            m.will_intercept = r.read_pod<bool>();
            m.phase = r.read_pod<uint8_t>();
            active_missiles.push_back(m);
        }

        uint32_t fzcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < fzcnt && r.ok; ++i) {
            FalloutZone fz;
            fz.id = r.read_pod<int32_t>();
            fz.x = r.read_pod<float>();
            fz.y = r.read_pod<float>();
            fz.wind_angle = r.read_pod<float>();
            fz.core_r = r.read_pod<float>();
            fz.plume_len = r.read_pod<float>();
            fz.plume_w = r.read_pod<float>();
            fz.ticks_left = r.read_pod<uint16_t>();
            fz.max_ticks = r.read_pod<uint16_t>();
            fz.strategic = r.read_pod<bool>();
            fallout_zones.push_back(fz);
        }

        uint32_t trcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < trcnt && r.ok; ++i) {
            MaritimeTradeRoute tr;
            tr.id = r.read_pod<int32_t>();
            tr.owner_id = r.read_pod<int32_t>();
            tr.port_a_region_id = r.read_pod<int32_t>();
            tr.port_b_region_id = r.read_pod<int32_t>();
            tr.partner_country_id = r.read_pod<int32_t>();
            tr.ship_id = r.read_pod<uint64_t>();
            tr.port_a_wx = r.read_pod<float>();
            tr.port_a_wy = r.read_pod<float>();
            tr.port_b_wx = r.read_pod<float>();
            tr.port_b_wy = r.read_pod<float>();
            tr.heading_to_b = r.read_pod<bool>();
            tr.blockaded = r.read_pod<bool>();
            tr.active = r.read_pod<bool>();
            tr.daily_value = r.read_pod<double>();
            uint32_t spn = r.read_pod<uint32_t>();
            if (r.ok && spn < 2048) {
                tr.sea_path.reserve(spn);
                for (uint32_t k = 0; k < spn && r.ok; ++k) {
                    float spx = r.read_pod<float>();
                    float spy = r.read_pod<float>();
                    tr.sea_path.emplace_back(spx, spy);
                }
            }
            maritime_trade_routes[tr.id] = std::move(tr);
        }

        uint32_t u9cnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < u9cnt && r.ok; ++i) {
            uint64_t uid = r.read_pod<uint64_t>();
            uint8_t am = r.read_pod<uint8_t>();
            uint8_t apm = r.read_pod<uint8_t>();
            float aa = r.read_pod<float>();
            float af = r.read_pod<float>();
            uint8_t nm = r.read_pod<uint8_t>();
            uint64_t esid = r.read_pod<uint64_t>();
            uint64_t hsid = r.read_pod<uint64_t>();
            uint64_t etid = r.read_pod<uint64_t>();
            int32_t trid = r.read_pod<int32_t>();
            float lx = r.read_pod<float>();
            float ly = r.read_pod<float>();
            if (UnitData *up = units.find_ptr(uid)) {
                up->air_mission = am;
                up->air_prev_mission = apm;
                up->air_ammo = aa;
                up->air_fuel = af;
                up->naval_mission = nm;
                up->embarked_ship_id = esid;
                up->heading_to_ship_id = hsid;
                up->escort_target_id = etid;
                up->trade_route_id = trid;
                up->landing_x = lx;
                up->landing_y = ly;
            }
        }
    }

    if (!r.ok) return false;
    load_tech_and_unit_catalogs("res://data/technologies.json", "res://data/units.json");
    for (UnitData &u : units.dense()) {
        init_unit_combat_stats(u);
        u.cached_cargo_count = 0;
    }
    for (const UnitData &u : units.dense()) {
        if (u.embarked_ship_id > 0 && u.hp > 0.0f) {
            if (UnitData *sh = units.find_ptr(u.embarked_ship_id)) {
                sh->cached_cargo_count++;
            }
        }
    }
    recompute_fallout_levels_from_map();
    bases_cache_dirty = true;
    rebuild_region_cell_counts();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    init_country_cell_counts();
    if (ver >= 10u && r.pos < r.size) {
        if (!deserialize_geo_economy_v10(r.data, r.size, r.pos)) {
            init_geo_economy_for_world(true);
        }
    } else {
        // Soft migration from legacy .pwsave v3..v9 preserving treasury, GDP, wars, and legacy stockpiles
        init_geo_economy_for_world(true);
    }
    recompute_supply_encirclements();
    sanitize_land_units_off_water();
    if (ai_country_states.size() < country_by_id.size()) {
        // Legacy save migration without AI1S block: preserve world_seed & initialize fresh doctrines deterministically
        init_ai_doctrines_from_seed();
    }
    initialized = true;
    net_last_snapshot_tick = sim_tick;
    net_last_applied_unreliable_tick = sim_tick;
    net_chunked_rx.clear();
    render_unit_vis.clear();
    render_kinematics_version++;
    recompute_map_checksum();
    reset_network_delta_trackers();
    mark_all_chunks_dirty(true);
    rebuild_nav_grid_full();
    palette_dirty = true;
    return true;
}

static uint32_t pw_save_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
        }
    }
    return ~crc;
}

static std::string hex_rgb_str(uint32_t rgb) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X", static_cast<unsigned>(rgb & 0xFFFFFFu));
    return std::string(buf);
}

String PixelWarSim::sanitize_save_slot_name(const String &raw) const {
    String s = raw.strip_edges();
    // Strip path traversal and Windows forbidden characters while preserving full Russian UTF-8 & spaces!
    s = s.replace("..", "_");
    static const char *kBad[] = {"/", "\\", ":", "*", "?", "\"", "<", ">", "|", "\r", "\n", "\t"};
    for (const char *b : kBad) {
        s = s.replace(String::utf8(b), "_");
    }
    while (s.ends_with(".") || s.ends_with(" ")) {
        s = s.substr(0, s.length() - 1);
    }
    while (s.begins_with(".") || s.begins_with(" ")) {
        s = s.substr(1);
    }
    if (s.length() > 64) s = s.substr(0, 64).strip_edges();
    String upper = s.to_upper();
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
        upper == "COM1" || upper == "COM2" || upper == "COM3" || upper == "LPT1" || upper == "LPT2") {
        s = String::utf8("Сохранение_") + s;
    }
    if (s.is_empty()) {
        std::string def_name = "Партия_" + std::to_string(game_year) + "-" +
                               (game_month < 10 ? "0" : "") + std::to_string(game_month);
        s = String::utf8(def_name.c_str());
    }
    return s;
}

bool PixelWarSim::save_world_to_file_ex(const String &path, const Dictionary &meta_dict) const {
    if (!initialized || path.is_empty()) return false;
    PackedByteArray compressed = serialize_world_bytes();
    if (compressed.size() < 16) return false;

    const uint32_t payload_crc = pw_save_crc32(compressed.ptr(), static_cast<size_t>(compressed.size()));
    const String tmp_path = path + String(".tmp");
    const String bak_path = path + String(".bak");

    // 1. Write atomically to *.pwsave.tmp
    {
        Ref<FileAccess> f = FileAccess::open(tmp_path, FileAccess::WRITE);
        if (!f.is_valid()) return false;
        f->store_buffer(compressed);
        f->flush();
    }

    // 2. Verify written tmp size & CRC32 before touching existing save
    {
        Ref<FileAccess> vf = FileAccess::open(tmp_path, FileAccess::READ);
        if (!vf.is_valid()) {
            DirAccess::remove_absolute(tmp_path);
            return false;
        }
        PackedByteArray check_buf = vf->get_buffer(vf->get_length());
        if (check_buf.size() != compressed.size() ||
            pw_save_crc32(check_buf.ptr(), static_cast<size_t>(check_buf.size())) != payload_crc) {
            DirAccess::remove_absolute(tmp_path);
            return false;
        }
    }

    // 3. Rotate previous *.pwsave -> *.bak, then atomically rename *.tmp -> *.pwsave
    if (FileAccess::file_exists(path)) {
        if (FileAccess::file_exists(bak_path)) {
            DirAccess::remove_absolute(bak_path);
        }
        DirAccess::rename_absolute(path, bak_path);
    }
    Error ren_err = DirAccess::rename_absolute(tmp_path, path);
    if (ren_err != OK) {
        if (!FileAccess::file_exists(path) && FileAccess::file_exists(bak_path)) {
            DirAccess::rename_absolute(bak_path, path);
        }
        DirAccess::remove_absolute(tmp_path);
        return false;
    }

    // 4. Write fast JSON sidecar *.pwsave.meta (< 2ms instant listing & MP lobby country preview!)
    Dictionary meta;
    meta["schema"] = 2;
    meta["pwsv_version"] = static_cast<int32_t>(PWSV_VERSION);
    meta["payload_crc32"] = static_cast<int64_t>(payload_crc);
    meta["payload_size"] = static_cast<int64_t>(compressed.size());
    meta["slot_name"] = meta_dict.get("slot_name", path.get_file().get_basename());
    meta["save_type"] = meta_dict.get("save_type", is_custom_map_world ? String("custom_map") : String("manual"));
    meta["game_date"] = String::utf8(format_date_ru(game_day, game_month, game_year).c_str());
    meta["game_year"] = game_year;
    meta["game_month"] = game_month;
    meta["game_day"] = game_day;
    meta["sim_tick"] = static_cast<int64_t>(sim_tick);
    meta["difficulty"] = difficulty;
    meta["world_seed"] = active_random_seed;
    meta["dynamic_world_mode"] = dynamic_world_mode;
    meta["map_checksum"] = String::num_uint64(cached_map_checksum);
    meta["is_custom_map"] = bool(meta_dict.get("is_custom_map", is_custom_map_world));

    std::time_t now_t = std::time(nullptr);
    std::tm now_tm{};
    localtime_s(&now_tm, &now_t);
    char ts_buf[32];
    std::strftime(ts_buf, sizeof(ts_buf), "%d.%m.%Y %H:%M", &now_tm);
    meta["saved_at_unix"] = static_cast<int64_t>(now_t);
    meta["saved_at_str"] = String::utf8(ts_buf);

    int32_t main_cid = int32_t(meta_dict.get("main_country_id", human_country_id));
    if (const CountryData *mc = get_country_ptr(main_cid)) {
        meta["main_country_id"] = mc->id;
        meta["main_country_name"] = String::utf8(mc->name.c_str());
        meta["main_country_iso"] = String::utf8(mc->iso_code.c_str());
        Dictionary mf;
        mf["layout"] = String::utf8(mc->flag_layout.c_str());
        mf["c1"] = String::utf8(hex_rgb_str(mc->flag_c1).c_str());
        mf["c2"] = String::utf8(hex_rgb_str(mc->flag_c2).c_str());
        mf["c3"] = String::utf8(hex_rgb_str(mc->flag_c3).c_str());
        mf["emblem"] = String::utf8(mc->flag_emblem.c_str());
        meta["main_flag"] = mf;
    }

    // Players list (from caller OR stored save_meta_players_json)
    if (meta_dict.has("players")) {
        meta["players"] = meta_dict["players"];
    } else if (!save_meta_players_json.empty()) {
        Variant pj = JSON::parse_string(String::utf8(save_meta_players_json.c_str()));
        meta["players"] = (pj.get_type() == Variant::ARRAY) ? Array(pj) : Array();
    } else {
        Array parr;
        if (const CountryData *mc = get_country_ptr(main_cid)) {
            Dictionary pd;
            pd["nick"] = meta_dict.get("player_nick", String::utf8("Игрок"));
            pd["token"] = meta_dict.get("player_token", String());
            pd["country_id"] = mc->id;
            pd["country_name"] = String::utf8(mc->name.c_str());
            pd["role"] = String("leader");
            parr.append(pd);
        }
        meta["players"] = parr;
    }

    // Precompute unit & region counts for instant MP lobby country roster from save!
    std::unordered_map<int32_t, int32_t> reg_cnts;
    for (const RegionData *rp : regions_dense) {
        if (rp && rp->owner_id > 0) reg_cnts[rp->owner_id]++;
    }
    std::unordered_map<int32_t, int32_t> unit_cnts;
    for (const UnitData &u : units.dense()) {
        if (u.hp > 0.0f) unit_cnts[u.country_id]++;
    }

    int32_t alive_cnt = 0;
    int32_t war_pairs = 0;
    Array cbrief;
    std::vector<const CountryData *> ord_c;
    ord_c.reserve(countries_dense.size());
    for (const CountryData *cp : countries_dense) {
        if (cp && cp->alive && cp->current_cells > 0) {
            ord_c.push_back(cp);
            alive_cnt++;
            war_pairs += static_cast<int32_t>(cp->wars_with.size());
        }
    }
    std::sort(ord_c.begin(), ord_c.end(), [](const CountryData *x, const CountryData *y) {
        return x->gdp_billions > y->gdp_billions;
    });
    for (const CountryData *cp : ord_c) {
        Dictionary cd;
        cd["id"] = cp->id;
        cd["iso"] = String::utf8(cp->iso_code.c_str());
        cd["name"] = String::utf8(cp->name.c_str());
        cd["capital"] = String::utf8(cp->capital_name.c_str());
        cd["leader"] = String::utf8(cp->leader_name.c_str());
        cd["continent"] = String::utf8(cp->continent.c_str());
        cd["gdp"] = std::round(cp->gdp_billions * 10.0) / 10.0;
        cd["alliance_id"] = cp->alliance_id;
        cd["color"] = String::utf8(hex_rgb_str(cp->color_rgb).c_str());
        cd["flag_layout"] = String::utf8(cp->flag_layout.c_str());
        cd["flag_c1"] = String::utf8(hex_rgb_str(cp->flag_c1).c_str());
        cd["flag_c2"] = String::utf8(hex_rgb_str(cp->flag_c2).c_str());
        cd["flag_c3"] = String::utf8(hex_rgb_str(cp->flag_c3).c_str());
        cd["flag_emblem"] = String::utf8(cp->flag_emblem.c_str());
        cd["regions_count"] = reg_cnts[cp->id];
        cd["units_count"] = unit_cnts[cp->id];
        cd["population"] = cp->total_population;
        cd["cap_x"] = cp->cap_x;
        cd["cap_y"] = cp->cap_y;
        cbrief.append(cd);
    }
    meta["alive_countries_count"] = alive_cnt;
    meta["wars_count"] = war_pairs / 2;
    meta["countries_brief"] = cbrief;

    const String meta_path = path + String(".meta");
    const String meta_tmp = meta_path + String(".tmp");
    {
        Ref<FileAccess> mf = FileAccess::open(meta_tmp, FileAccess::WRITE);
        if (mf.is_valid()) {
            mf->store_string(JSON::stringify(meta));
            mf->flush();
        }
    }
    DirAccess::rename_absolute(meta_tmp, meta_path);
    return true;
}

bool PixelWarSim::save_world_to_file(const String &path) const {
    return save_world_to_file_ex(path, Dictionary());
}

Dictionary PixelWarSim::inspect_save_file(const String &path, bool verify_crc) const {
    Dictionary out;
    out["path"] = path;
    out["slot_name"] = path.get_file().get_basename();
    out["valid"] = false;
    out["status"] = String("corrupt");
    out["status_ru"] = String::utf8("Повреждено");
    out["error_ru"] = String();
    out["save_type"] = String("manual");
    out["game_date"] = String("--.--.----");
    out["saved_at_unix"] = static_cast<int64_t>(0);
    out["saved_at_str"] = String();
    out["file_size_bytes"] = static_cast<int64_t>(0);
    out["main_country_id"] = 0;
    out["main_country_name"] = String::utf8("Неизвестно");
    out["main_country_iso"] = String();
    out["main_flag"] = Dictionary();
    out["players"] = Array();
    out["wars_count"] = 0;
    out["alive_countries_count"] = 0;
    out["world_seed"] = 0;
    out["map_checksum"] = String("0");
    out["is_custom_map"] = false;
    out["pwsv_version"] = 0;
    out["countries_brief"] = Array();

    if (!FileAccess::file_exists(path)) {
        out["error_ru"] = String::utf8("Файл сохранения не найден.");
        return out;
    }

    Ref<FileAccess> sf = FileAccess::open(path, FileAccess::READ);
    if (!sf.is_valid()) {
        out["error_ru"] = String::utf8("Нет доступа к файлу сохранения.");
        return out;
    }
    const uint64_t fsz = sf->get_length();
    out["file_size_bytes"] = static_cast<int64_t>(fsz);
    if (fsz < 16) {
        out["error_ru"] = String::utf8("Файл сохранения пуст или повреждён (размер < 16 байт).");
        return out;
    }

    // 1. Fast path: read lightweight *.pwsave.meta sidecar (ZERO full-world decompression!)
    const String meta_path = path + String(".meta");
    if (FileAccess::file_exists(meta_path)) {
        Ref<FileAccess> mf = FileAccess::open(meta_path, FileAccess::READ);
        if (mf.is_valid()) {
            Variant parsed = JSON::parse_string(mf->get_as_text());
            if (parsed.get_type() == Variant::DICTIONARY) {
                Dictionary md = parsed;
                const int64_t exp_sz = int64_t(md.get("payload_size", 0));
                const uint32_t exp_crc = static_cast<uint32_t>(int64_t(md.get("payload_crc32", 0)));
                const uint32_t ver = static_cast<uint32_t>(int32_t(md.get("pwsv_version", PWSV_VERSION)));

                bool integrity_ok = (exp_sz <= 0 || static_cast<uint64_t>(exp_sz) == fsz);
                if (integrity_ok && verify_crc && exp_crc != 0u) {
                    PackedByteArray buf = sf->get_buffer(fsz);
                    uint32_t got_crc = pw_save_crc32(buf.ptr(), static_cast<size_t>(buf.size()));
                    if (got_crc != exp_crc) {
                        integrity_ok = false;
                        out["error_ru"] = String::utf8("Контрольная сумма CRC32 файла сохранения не совпадает (файл повреждён).");
                    }
                } else if (!integrity_ok) {
                    out["error_ru"] = String::utf8("Размер файла не совпадает с заголовком (неполная запись).");
                }

                // Populate card metadata cleanly even if corrupt (so UI shows why without crashing!)
                out["slot_name"] = md.get("slot_name", out["slot_name"]);
                out["save_type"] = md.get("save_type", String("manual"));
                out["game_date"] = md.get("game_date", String("--.--.----"));
                out["saved_at_unix"] = md.get("saved_at_unix", static_cast<int64_t>(0));
                out["saved_at_str"] = md.get("saved_at_str", String());
                out["main_country_id"] = md.get("main_country_id", 0);
                out["main_country_name"] = md.get("main_country_name", String::utf8("Неизвестно"));
                out["main_country_iso"] = md.get("main_country_iso", String());
                out["main_flag"] = md.get("main_flag", Dictionary());
                out["players"] = md.get("players", Array());
                out["wars_count"] = md.get("wars_count", 0);
                out["alive_countries_count"] = md.get("alive_countries_count", 0);
                out["world_seed"] = md.get("world_seed", 0);
                out["map_checksum"] = md.get("map_checksum", String("0"));
                out["is_custom_map"] = md.get("is_custom_map", false);
                out["pwsv_version"] = static_cast<int32_t>(ver);
                out["countries_brief"] = md.get("countries_brief", Array());

                if (integrity_ok && ver >= 3u && ver <= PWSV_VERSION) {
                    out["valid"] = true;
                    out["status"] = (ver < PWSV_VERSION) ? String("legacy") : String("ready");
                    out["status_ru"] = (ver < PWSV_VERSION)
                        ? String::utf8(("Устарело (миграция v" + std::to_string(ver) + ")").c_str())
                        : String::utf8("Готово");
                }
                return out;
            }
        }
    }

    // 2. Legacy / sidecar-less .pwsave probe: validate framing & PWSV magic/header safely without crashing!
    PackedByteArray bytes = sf->get_buffer(fsz);
    PackedByteArray raw = zstd_decompress_framed(bytes);
    if (raw.size() < 44) {
        out["error_ru"] = String::utf8("Повреждённый архив сохранения (ошибка распаковки).");
        return out;
    }
    BinReader r{raw.ptr(), static_cast<size_t>(raw.size()), 0, true};
    uint32_t magic = r.read_pod<uint32_t>();
    uint32_t ver = r.read_pod<uint32_t>();
    if (!r.ok || magic != PWSV_MAGIC || ver < 3u || ver > PWSV_VERSION) {
        out["error_ru"] = String::utf8("Неизвестный или повреждённый формат файла .pwsave.");
        return out;
    }
    int32_t gw = r.read_pod<int32_t>();
    int32_t gh = r.read_pod<int32_t>();
    int32_t diff = r.read_pod<int32_t>();
    uint64_t tick = r.read_pod<uint64_t>();
    int32_t gy = r.read_pod<int32_t>();
    int32_t gm = r.read_pod<int32_t>();
    int32_t gd = r.read_pod<int32_t>();
    if (!r.ok || gw <= 0 || gh <= 0 || gw > 8192 || gh > 4096) {
        out["error_ru"] = String::utf8("Некорректные размеры карты в заголовке сохранения.");
        return out;
    }
    out["valid"] = true;
    out["pwsv_version"] = static_cast<int32_t>(ver);
    out["difficulty"] = diff;
    out["sim_tick"] = static_cast<int64_t>(tick);
    out["game_date"] = String::utf8(format_date_ru(gd, gm, gy).c_str());
    out["saved_at_unix"] = static_cast<int64_t>(FileAccess::get_modified_time(path));
    out["status"] = (ver < PWSV_VERSION) ? String("legacy") : String("ready");
    out["status_ru"] = (ver < PWSV_VERSION)
        ? String::utf8(("Устарело (миграция v" + std::to_string(ver) + ")").c_str())
        : String::utf8("Готово (без .meta)");
    return out;
}

bool PixelWarSim::load_world_from_file(const String &path) {
    if (!FileAccess::file_exists(path)) return false;
    Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
    if (!f.is_valid()) return false;
    PackedByteArray bytes = f->get_buffer(f->get_length());
    return deserialize_world_bytes(bytes);
}

// ======================= CONFIGURABLE SANDBOX+ MODE (SP & MP AUTHORITATIVE) =======================

uint64_t PixelWarSim::compute_sandbox_hash() const {
    auto mix = [](uint64_t h, uint64_t v) -> uint64_t {
        h ^= v;
        h *= 1099511628211ULL;
        return h;
    };
    uint64_t h = 14695981039346656037ULL;
    h = mix(h, sandbox.enabled ? 1ULL : 0ULL);
    h = mix(h, static_cast<uint64_t>(sandbox.mp_permission));
    h = mix(h, sandbox.forbid_tools_in_combat ? 1ULL : 0ULL);
    h = mix(h, sandbox.infinite_treasury ? 1ULL : 0ULL);
    h = mix(h, static_cast<uint64_t>(std::lround(sandbox.start_economy_mult * 100.0f)));
    h = mix(h, sandbox.infinite_resources ? 1ULL : 0ULL);
    h = mix(h, sandbox.disable_famine ? 1ULL : 0ULL);
    h = mix(h, sandbox.disable_inflation_defaults ? 1ULL : 0ULL);
    h = mix(h, sandbox.instant_build ? 1ULL : 0ULL);
    h = mix(h, sandbox.instant_train ? 1ULL : 0ULL);
    h = mix(h, sandbox.unlimited_supply_cap ? 1ULL : 0ULL);
    h = mix(h, sandbox.infinite_manpower ? 1ULL : 0ULL);
    h = mix(h, sandbox.free_army_upkeep ? 1ULL : 0ULL);
    h = mix(h, static_cast<uint64_t>(std::lround(sandbox.research_speed_mult * 100.0f)));
    h = mix(h, sandbox.unlock_all_techs ? 1ULL : 0ULL);
    h = mix(h, sandbox.infinite_nukes ? 1ULL : 0ULL);
    h = mix(h, sandbox.bypass_nuke_reqs ? 1ULL : 0ULL);
    h = mix(h, sandbox.disable_abm_intercept ? 1ULL : 0ULL);
    h = mix(h, static_cast<uint64_t>(sandbox.fallout_mode));
    h = mix(h, sandbox.passive_ai ? 1ULL : 0ULL);
    h = mix(h, sandbox.disable_infamy_sanctions ? 1ULL : 0ULL);
    h = mix(h, sandbox.disable_diplo_cooldowns ? 1ULL : 0ULL);
    h = mix(h, sandbox.allow_country_switch ? 1ULL : 0ULL);
    return h;
}

bool PixelWarSim::check_sandbox_auth(int32_t actor_cid, bool actor_is_host, std::string &err_out) const {
    if (!sandbox.enabled) {
        err_out = "Режим «Песочница» отключён (стандартная партия).";
        return false;
    }
    if (sandbox.mp_permission == 0u && !actor_is_host) {
        err_out = "Инструменты Песочницы разрешены только хосту.";
        return false;
    }
    if (sandbox.forbid_tools_in_combat && actor_cid > 0) {
        for (const UnitData &u : units.dense()) {
            if (u.country_id == actor_cid && u.hp > 0.0f && u.in_combat) {
                err_out = "Инструменты Песочницы заблокированы во время активного боя.";
                return false;
            }
        }
    }
    return true;
}

void PixelWarSim::apply_sandbox_world_effects() {
    if (!sandbox.enabled) return;
    if (sandbox.start_economy_mult > 1.01f && !sandbox_start_mult_applied && sim_tick <= 2ULL) {
        const double mult = std::clamp(static_cast<double>(sandbox.start_economy_mult), 1.0, 100.0);
        for (CountryData *cp : countries_dense) {
            if (!cp || !cp->alive) continue;
            cp->gdp_billions = std::min(500000.0, cp->gdp_billions * mult);
            if (CountryEcoProfile *ep = get_eco_ptr(cp->id)) {
                int64_t add_c = static_cast<int64_t>(std::llround(static_cast<double>(ep->treasury_cents) * (mult - 1.0)));
                if (add_c > 0) ledger_add_money(cp->id, add_c);
            }
        }
        sandbox_start_mult_applied = true;
    }
    if (sandbox.unlock_all_techs) {
        for (CountryData *cp : countries_dense) {
            if (!cp || !cp->alive) continue;
            for (const TechDef &td : tech_catalog) {
                if (!has_tech(*cp, td.id)) cp->completed_techs.push_back(td.id);
            }
            cp->active_research_id.clear();
            cp->research_progress = 0.0;
        }
    }
    if (sandbox.infinite_nukes) {
        for (CountryData *cp : countries_dense) {
            if (!cp || !cp->alive) continue;
            if (cp->nukes_tactical < 99) cp->nukes_tactical = 99;
            if (cp->nukes_strategic < 99) cp->nukes_strategic = 99;
        }
    }
    if (sandbox.disable_famine) {
        for (CountryData *cp : countries_dense) {
            if (!cp || !cp->alive) continue;
            if (CountryEcoProfile *ep = get_eco_ptr(cp->id)) {
                const uint16_t kf = static_cast<uint16_t>(CommodityId::FOOD);
                ep->deficit_flags[kf] = 0;
                if (ep->stock[kf] < QTY_SCALE * 800LL) {
                    ledger_add_commodity(cp->id, kf, QTY_SCALE * 800LL - ep->stock[kf]);
                }
            }
        }
    }
    if (sandbox.disable_infamy_sanctions) {
        for (CountryData *cp : countries_dense) {
            if (!cp || !cp->alive) continue;
            cp->aggression_infamy = 0.0;
            cp->un_sanctions_days = 0;
            cp->npt_isolation_days = 0;
            cp->nato_sanctions_days = 0;
        }
    }
    sync_all_legacy_from_eco();
    geo_net_version++;
    geo_net_dirty = true;
}

Dictionary PixelWarSim::get_sandbox_settings() const {
    Dictionary d;
    d["enabled"] = sandbox.enabled;
    d["mp_permission"] = static_cast<int32_t>(sandbox.mp_permission);
    d["forbid_tools_in_combat"] = sandbox.forbid_tools_in_combat;
    d["infinite_treasury"] = sandbox.infinite_treasury;
    d["start_economy_mult"] = sandbox.start_economy_mult;
    d["infinite_resources"] = sandbox.infinite_resources;
    d["disable_famine"] = sandbox.disable_famine;
    d["disable_inflation_defaults"] = sandbox.disable_inflation_defaults;
    d["instant_build"] = sandbox.instant_build;
    d["instant_train"] = sandbox.instant_train;
    d["unlimited_supply_cap"] = sandbox.unlimited_supply_cap;
    d["infinite_manpower"] = sandbox.infinite_manpower;
    d["free_army_upkeep"] = sandbox.free_army_upkeep;
    d["research_speed_mult"] = sandbox.research_speed_mult;
    d["unlock_all_techs"] = sandbox.unlock_all_techs;
    d["infinite_nukes"] = sandbox.infinite_nukes;
    d["bypass_nuke_reqs"] = sandbox.bypass_nuke_reqs;
    d["disable_abm_intercept"] = sandbox.disable_abm_intercept;
    d["fallout_mode"] = static_cast<int32_t>(sandbox.fallout_mode);
    d["passive_ai"] = sandbox.passive_ai;
    d["disable_infamy_sanctions"] = sandbox.disable_infamy_sanctions;
    d["disable_diplo_cooldowns"] = sandbox.disable_diplo_cooldowns;
    d["allow_country_switch"] = sandbox.allow_country_switch;
    return d;
}

Dictionary PixelWarSim::cmd_sandbox_set_config(bool actor_is_host, const Dictionary &cfg) {
    Dictionary out;
    out["ok"] = false;
    if (!actor_is_host) {
        out["error"] = String::utf8("Изменять настройки Песочницы может только хост.");
        return out;
    }
    const bool want_enabled = static_cast<bool>(cfg.get("enabled", sandbox.enabled));
    // Strict Standard-mode lock: once a Standard match is running (sim_tick > 0), Sandbox CANNOT be enabled mid-match!
    if (!sandbox.enabled && want_enabled && sim_tick > 0ULL) {
        out["error"] = String::utf8("Нельзя включить «Песочницу» в уже запущенной стандартной партии.");
        return out;
    }
    sandbox.enabled = want_enabled;
    if (sandbox.enabled) {
        sandbox.mp_permission = static_cast<uint8_t>(std::clamp<int32_t>(static_cast<int32_t>(cfg.get("mp_permission", sandbox.mp_permission)), 0, 1));
        sandbox.forbid_tools_in_combat = static_cast<bool>(cfg.get("forbid_tools_in_combat", sandbox.forbid_tools_in_combat));
        sandbox.infinite_treasury = static_cast<bool>(cfg.get("infinite_treasury", sandbox.infinite_treasury));
        sandbox.start_economy_mult = std::clamp(static_cast<float>(cfg.get("start_economy_mult", sandbox.start_economy_mult)), 1.0f, 100.0f);
        sandbox.infinite_resources = static_cast<bool>(cfg.get("infinite_resources", sandbox.infinite_resources));
        sandbox.disable_famine = static_cast<bool>(cfg.get("disable_famine", sandbox.disable_famine));
        sandbox.disable_inflation_defaults = static_cast<bool>(cfg.get("disable_inflation_defaults", sandbox.disable_inflation_defaults));
        sandbox.instant_build = static_cast<bool>(cfg.get("instant_build", sandbox.instant_build));
        sandbox.instant_train = static_cast<bool>(cfg.get("instant_train", sandbox.instant_train));
        sandbox.unlimited_supply_cap = static_cast<bool>(cfg.get("unlimited_supply_cap", sandbox.unlimited_supply_cap));
        sandbox.infinite_manpower = static_cast<bool>(cfg.get("infinite_manpower", sandbox.infinite_manpower));
        sandbox.free_army_upkeep = static_cast<bool>(cfg.get("free_army_upkeep", sandbox.free_army_upkeep));
        sandbox.research_speed_mult = std::clamp(static_cast<float>(cfg.get("research_speed_mult", sandbox.research_speed_mult)), 1.0f, 20.0f);
        sandbox.unlock_all_techs = static_cast<bool>(cfg.get("unlock_all_techs", sandbox.unlock_all_techs));
        sandbox.infinite_nukes = static_cast<bool>(cfg.get("infinite_nukes", sandbox.infinite_nukes));
        sandbox.bypass_nuke_reqs = static_cast<bool>(cfg.get("bypass_nuke_reqs", sandbox.bypass_nuke_reqs));
        sandbox.disable_abm_intercept = static_cast<bool>(cfg.get("disable_abm_intercept", sandbox.disable_abm_intercept));
        sandbox.fallout_mode = static_cast<uint8_t>(std::clamp<int32_t>(static_cast<int32_t>(cfg.get("fallout_mode", sandbox.fallout_mode)), 0, 2));
        sandbox.passive_ai = static_cast<bool>(cfg.get("passive_ai", sandbox.passive_ai));
        sandbox.disable_infamy_sanctions = static_cast<bool>(cfg.get("disable_infamy_sanctions", sandbox.disable_infamy_sanctions));
        sandbox.disable_diplo_cooldowns = static_cast<bool>(cfg.get("disable_diplo_cooldowns", sandbox.disable_diplo_cooldowns));
        sandbox.allow_country_switch = static_cast<bool>(cfg.get("allow_country_switch", sandbox.allow_country_switch));
        apply_sandbox_world_effects();
    } else {
        sandbox = SandboxSettings{};
    }
    geo_net_version++;
    geo_net_dirty = true;
    out["ok"] = true;
    out["settings"] = get_sandbox_settings();
    return out;
}

Dictionary PixelWarSim::cmd_sandbox_spawn_unit(int32_t actor_cid, int32_t target_cid, const String &unit_type,
                                               float wx, float wy, int32_t count, bool actor_is_host) {
    Dictionary out;
    out["ok"] = false;
    std::string err;
    if (!check_sandbox_auth(actor_cid, actor_is_host, err)) {
        out["error"] = String::utf8(err.c_str());
        return out;
    }
    CountryData *cp = get_country_ptr(target_cid);
    if (!cp || !cp->alive) {
        out["error"] = String::utf8("Целевая страна не найдена или уничтожена.");
        return out;
    }
    std::string ut = unit_type.utf8().get_data();
    auto uit = unit_index.find(ut);
    if (uit == unit_index.end()) {
        out["error"] = String::utf8("Неизвестный тип соединения.");
        return out;
    }
    const UnitTypeDef &def = unit_catalog[uit->second];
    const int32_t n = std::clamp(count, 1, 20);
    const float cx = wrap_x(wx);
    const float cy = clamp_y(wy);
    const int32_t gx = wrap_ix(static_cast<int32_t>(std::round(cx)));
    const int32_t gy = clamp_iy(static_cast<int32_t>(std::round(cy)));

    // Strict land/water guard even in Sandbox (ZERO ships on mountains, ZERO tanks on ocean!)
    float base_x = cx;
    float base_y = cy;
    if (def.domain == 0) {
        if (!is_strict_land_cell(gx, gy)) {
            out["error"] = String::utf8("Сухопутные войска можно спавнить только на суше.");
            return out;
        }
    } else if (def.domain == 2) {
        if (!is_water_cell(gx, gy)) {
            Vector2 near_w = find_nearest_water_cell(cx, cy, 32.0f);
            if (near_w.x < 0.0f) {
                out["error"] = String::utf8("Корабли можно спавнить только в воде (рядом нет акватории).");
                return out;
            }
            base_x = wrap_x(near_w.x);
            base_y = clamp_y(near_w.y);
        }
    }

    PackedInt64Array ids;
    const float sc = grid_scale_factor();
    for (int32_t i = 0; i < n; ++i) {
        float sx = base_x;
        float sy = base_y;
        if (i > 0) {
            float ang = static_cast<float>(i) * 2.3999632f;
            float rad = (1.6f * sc) * std::sqrt(static_cast<float>(i));
            float cand_x = wrap_x(base_x + std::cos(ang) * rad);
            float cand_y = clamp_y(base_y + std::sin(ang) * rad);
            int32_t ix = wrap_ix(static_cast<int32_t>(std::round(cand_x)));
            int32_t iy = clamp_iy(static_cast<int32_t>(std::round(cand_y)));
            if ((def.domain == 1) ||
                (def.domain == 0 && is_strict_land_cell(ix, iy)) ||
                (def.domain == 2 && is_water_cell(ix, iy))) {
                sx = cand_x;
                sy = cand_y;
            }
        }
        uint64_t uid = spawn_unit_at_point(target_cid, def, sx, sy, "", 0, false);
        if (uid > 0) ids.append(static_cast<int64_t>(uid));
    }
    if (ids.is_empty()) {
        out["error"] = String::utf8("Не удалось развернуть соединения в выбранной точке.");
        return out;
    }
    recompute_country_aggregates();
    push_event("military",
               "Песочница: развёрнуто " + def.name + " x" + std::to_string(ids.size()) + " (" + cp->name + ")",
               base_x, base_y, target_cid);
    out["ok"] = true;
    out["unit_ids"] = ids;
    out["spawned"] = static_cast<int32_t>(ids.size());
    out["message"] = String::utf8(("Развёрнуто: " + def.name + " x" + std::to_string(ids.size())).c_str());
    return out;
}

Dictionary PixelWarSim::cmd_sandbox_grant_resources(int32_t actor_cid, int32_t target_cid, const String &op,
                                                    int64_t amount, bool actor_is_host) {
    Dictionary out;
    out["ok"] = false;
    std::string err;
    if (!check_sandbox_auth(actor_cid, actor_is_host, err)) {
        out["error"] = String::utf8(err.c_str());
        return out;
    }
    CountryData *cp = get_country_ptr(target_cid);
    CountryEcoProfile *ep = get_eco_ptr(target_cid);
    if (!cp || !cp->alive || !ep) {
        out["error"] = String::utf8("Целевая страна не найдена.");
        return out;
    }
    const std::string sop = op.utf8().get_data();
    const int64_t amt = std::clamp<int64_t>(amount, 1LL, 1000000000LL);
    std::string msg;

    if (sop == "treasury") {
        ledger_add_money(target_cid, amt * 100LL);
        msg = "Казна +" + format_ru_int(amt);
    } else if (sop == "all_resources") {
        const uint16_t list[] = {
            static_cast<uint16_t>(CommodityId::FUEL),
            static_cast<uint16_t>(CommodityId::STEEL),
            static_cast<uint16_t>(CommodityId::FOOD),
            static_cast<uint16_t>(CommodityId::URANIUM),
            static_cast<uint16_t>(CommodityId::TECH),
            static_cast<uint16_t>(CommodityId::ARMS_CRATE),
            static_cast<uint16_t>(CommodityId::GOLD),
            static_cast<uint16_t>(CommodityId::TUNGSTEN),
            static_cast<uint16_t>(CommodityId::GOODS),
            static_cast<uint16_t>(CommodityId::TITANIUM_ALLOY),
            static_cast<uint16_t>(CommodityId::RARE_EARTH_MIX),
            static_cast<uint16_t>(CommodityId::PLUTONIUM)
        };
        for (uint16_t k : list) ledger_add_commodity(target_cid, k, amt * QTY_SCALE);
        msg = "Стратегические ресурсы +" + format_ru_int(amt) + " ко всем складам";
    } else if (sop == "fuel") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::FUEL), amt * QTY_SCALE);
        msg = "Топливо +" + format_ru_int(amt);
    } else if (sop == "steel") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::STEEL), amt * QTY_SCALE);
        msg = "Сталь +" + format_ru_int(amt);
    } else if (sop == "food") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::FOOD), amt * QTY_SCALE);
        ep->deficit_flags[static_cast<size_t>(CommodityId::FOOD)] = 0;
        msg = "Продовольствие +" + format_ru_int(amt);
    } else if (sop == "uranium") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::URANIUM), amt * QTY_SCALE);
        cp->res_enriched_uranium += static_cast<double>(amt) * 0.25;
        msg = "Уран +" + format_ru_int(amt);
    } else if (sop == "tech") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::TECH), amt * QTY_SCALE);
        msg = "Электроника/Чипы +" + format_ru_int(amt);
    } else if (sop == "arms") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::ARMS_CRATE), amt * QTY_SCALE);
        msg = "Вооружение +" + format_ru_int(amt);
    } else if (sop == "gold") {
        ledger_add_commodity(target_cid, static_cast<uint16_t>(CommodityId::GOLD), amt * QTY_SCALE);
        msg = "Золотой запас +" + format_ru_int(amt);
    } else if (sop == "clear_famine") {
        const uint16_t kf = static_cast<uint16_t>(CommodityId::FOOD);
        ledger_add_commodity(target_cid, kf, std::max<int64_t>(amt, 2500LL) * QTY_SCALE);
        ep->deficit_flags[kf] = 0;
        cp->stability = std::max(cp->stability, 75.0);
        cp->happiness = std::max(cp->happiness, 75.0);
        msg = "Голод полностью устранён, склады продовольствия пополнены";
    } else if (sop == "stability_100") {
        cp->stability = 100.0;
        cp->happiness = 100.0;
        cp->war_support = 100.0;
        ep->inflation_bps = 150;
        msg = "Стабильность и счастье установлены на 100%";
    } else if (sop == "manpower") {
        cp->manpower = std::min<int64_t>(cp->manpower + amt, 500000000LL);
        msg = "Рекруты +" + format_ru_int(amt);
    } else if (sop == "nukes_tac") {
        cp->nukes_tactical = std::min<int32_t>(999, cp->nukes_tactical + static_cast<int32_t>(std::min<int64_t>(amt, 100LL)));
        msg = "Тактические ЯО +" + std::to_string(std::min<int64_t>(amt, 100LL));
    } else if (sop == "nukes_strat") {
        cp->nukes_strategic = std::min<int32_t>(999, cp->nukes_strategic + static_cast<int32_t>(std::min<int64_t>(amt, 100LL)));
        msg = "Стратегические МБР +" + std::to_string(std::min<int64_t>(amt, 100LL));
    } else if (sop == "unlock_all_techs") {
        for (const TechDef &td : tech_catalog) {
            if (!has_tech(*cp, td.id)) cp->completed_techs.push_back(td.id);
        }
        cp->active_research_id.clear();
        cp->research_progress = 0.0;
        msg = "Изучены все технологии (" + std::to_string(cp->completed_techs.size()) + ")";
    } else {
        out["error"] = String::utf8("Неизвестная операция выдачи ресурсов.");
        return out;
    }

    sync_country_legacy_from_eco(target_cid);
    refresh_country_daily_income_preview(target_cid);
    geo_net_version++;
    geo_net_dirty = true;
    push_event("economy", "Песочница (" + cp->name + "): " + msg, cp->cap_x, cp->cap_y, target_cid);
    out["ok"] = true;
    out["message"] = String::utf8(msg.c_str());
    return out;
}

Dictionary PixelWarSim::cmd_sandbox_diplomacy(int32_t actor_cid, int32_t cid_a, int32_t cid_b,
                                              const String &op, int32_t extra_id, bool actor_is_host) {
    Dictionary out;
    out["ok"] = false;
    std::string err;
    if (!check_sandbox_auth(actor_cid, actor_is_host, err)) {
        out["error"] = String::utf8(err.c_str());
        return out;
    }
    CountryData *ca = get_country_ptr(cid_a);
    CountryData *cb = get_country_ptr(cid_b);
    if (!ca || !ca->alive) {
        out["error"] = String::utf8("Первая страна не найдена.");
        return out;
    }
    const std::string sop = op.utf8().get_data();
    std::string msg;
    if (sop == "declare_war") {
        if (!cb || !cb->alive || cid_a == cid_b) {
            out["error"] = String::utf8("Выберите две разные живые страны.");
            return out;
        }
        if (ca->alliance_id > 0 && ca->alliance_id == cb->alliance_id) {
            // Remove from shared alliance first so instant war works cleanly
            auto ait = alliances.find(cb->alliance_id);
            if (ait != alliances.end()) {
                auto &m = ait->second.members;
                m.erase(std::remove(m.begin(), m.end(), cid_b), m.end());
            }
            cb->alliance_id = 0;
        }
        truce_until_tick.erase(pack_country_pair(cid_a, cid_b));
        declare_war_internal(cid_a, cid_b, false, "conquest");
        msg = "Мгновенная война: " + ca->name + " против " + cb->name;
    } else if (sop == "white_peace") {
        if (!cb || !cb->alive || cid_a == cid_b) {
            out["error"] = String::utf8("Выберите две разные живые страны.");
            return out;
        }
        end_war_internal(cid_a, cid_b);
        msg = "Мгновенный белый мир: " + ca->name + " и " + cb->name;
    } else if (sop == "add_to_alliance") {
        int32_t aid = (extra_id > 0) ? extra_id : (cb ? cb->alliance_id : 0);
        if (aid <= 0 || !alliances.count(aid)) {
            out["error"] = String::utf8("Указанный военный блок не найден.");
            return out;
        }
        if (ca->alliance_id > 0 && ca->alliance_id != aid && alliances.count(ca->alliance_id)) {
            auto &om = alliances[ca->alliance_id].members;
            om.erase(std::remove(om.begin(), om.end(), cid_a), om.end());
        }
        ca->alliance_id = aid;
        ca->alliance_joined_tick = sim_tick;
        auto &nm = alliances[aid].members;
        if (std::find(nm.begin(), nm.end(), cid_a) == nm.end()) nm.push_back(cid_a);
        invalidate_nav_diplomacy();
        palette_dirty = true;
        msg = ca->name + " добавлена в блок «" + alliances[aid].name + "»";
    } else if (sop == "remove_from_alliance") {
        if (ca->alliance_id <= 0) {
            out["error"] = String::utf8("Страна не состоит ни в одном блоке.");
            return out;
        }
        int32_t old_aid = ca->alliance_id;
        std::string bname = alliances.count(old_aid) ? alliances[old_aid].name : "";
        if (alliances.count(old_aid)) {
            auto &om = alliances[old_aid].members;
            om.erase(std::remove(om.begin(), om.end(), cid_a), om.end());
            if (alliances[old_aid].leader_id == cid_a && !om.empty()) {
                alliances[old_aid].leader_id = om[0];
            }
            if (om.empty()) alliances.erase(old_aid);
        }
        ca->alliance_id = 0;
        invalidate_nav_diplomacy();
        palette_dirty = true;
        msg = ca->name + " исключена из блока «" + bname + "»";
    } else {
        out["error"] = String::utf8("Неизвестная дипломатическая команда Песочницы.");
        return out;
    }

    geo_net_version++;
    geo_net_dirty = true;
    push_event("diplomacy", "Песочница: " + msg, ca->cap_x, ca->cap_y, cid_a, cid_b);
    out["ok"] = true;
    out["message"] = String::utf8(msg.c_str());
    return out;
}

Dictionary PixelWarSim::cmd_sandbox_paint_region(int32_t actor_cid, int32_t target_cid, float wx, float wy,
                                                 float radius_px, bool whole_region, bool actor_is_host) {
    Dictionary out;
    out["ok"] = false;
    std::string err;
    if (!check_sandbox_auth(actor_cid, actor_is_host, err)) {
        out["error"] = String::utf8(err.c_str());
        return out;
    }
    CountryData *cp = get_country_ptr(target_cid);
    if (!cp) {
        out["error"] = String::utf8("Целевая страна для кисти не найдена.");
        return out;
    }
    const int32_t gx = wrap_ix(static_cast<int32_t>(std::round(wx)));
    const int32_t gy = clamp_iy(static_cast<int32_t>(std::round(wy)));
    const size_t cidx = static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx);
    if (cidx >= cell_terrain.size() || cell_terrain[cidx] == 0u) {
        out["error"] = String::utf8("Кисть перекраски работает только по суше.");
        return out;
    }

    int32_t painted_cells = 0;
    std::unordered_set<int32_t> touched_regions;
    if (whole_region) {
        const int32_t rid = static_cast<int32_t>(cell_region[cidx]);
        RegionData *rp = get_region_ptr(rid);
        if (!rp) {
            out["error"] = String::utf8("Регион в точке клика не найден.");
            return out;
        }
        rp->owner_id = target_cid;
        net_dirty_regions.insert(rid);
        touched_regions.insert(rid);
        for (size_t i = 0; i < cell_region.size(); ++i) {
            if (cell_region[i] == static_cast<uint16_t>(rid) && cell_terrain[i] > 0u) {
                cell_owner[i] = static_cast<uint16_t>(target_cid);
                clear_cell_capture(static_cast<uint32_t>(i));
                mark_cell_dirty(static_cast<uint32_t>(i), true);
                painted_cells++;
            }
        }
    } else {
        const int32_t rad = std::clamp<int32_t>(static_cast<int32_t>(std::round(radius_px)), 2, 64);
        const int32_t r2 = rad * rad;
        for (int32_t dy = -rad; dy <= rad; ++dy) {
            int32_t ny = gy + dy;
            if (ny < 0 || ny >= grid_h) continue;
            size_t row = static_cast<size_t>(ny) * static_cast<size_t>(grid_w);
            for (int32_t dx = -rad; dx <= rad; ++dx) {
                if (dx * dx + dy * dy > r2) continue;
                int32_t nx = wrap_ix(gx + dx);
                size_t idx = row + static_cast<size_t>(nx);
                if (cell_terrain[idx] == 0u) continue;
                if (cell_owner[idx] != static_cast<uint16_t>(target_cid)) {
                    cell_owner[idx] = static_cast<uint16_t>(target_cid);
                    clear_cell_capture(static_cast<uint32_t>(idx));
                    mark_cell_dirty(static_cast<uint32_t>(idx), true);
                    painted_cells++;
                    if (cell_region[idx] > 0) touched_regions.insert(static_cast<int32_t>(cell_region[idx]));
                }
            }
        }
        // Update region owner when center pixel was painted
        for (int32_t rid : touched_regions) {
            if (RegionData *rp = get_region_ptr(rid)) {
                int32_t rcx = wrap_ix(static_cast<int32_t>(std::round(rp->cx)));
                int32_t rcy = clamp_iy(static_cast<int32_t>(std::round(rp->cy)));
                size_t ridx = static_cast<size_t>(rcy) * static_cast<size_t>(grid_w) + static_cast<size_t>(rcx);
                if (ridx < cell_owner.size() && cell_owner[ridx] == static_cast<uint16_t>(target_cid)) {
                    rp->owner_id = target_cid;
                    net_dirty_regions.insert(rid);
                }
            }
        }
    }

    if (painted_cells > 0) {
        cp->alive = true;
        init_country_cell_counts();
        recompute_country_aggregates();
        neighbors_dirty = true;
        supply_dirty = true;
        cap_regions_dirty = true;
        regions_version++;
        palette_dirty = true;
        geo_net_version++;
        geo_net_dirty = true;
    }
    out["ok"] = true;
    out["painted_cells"] = painted_cells;
    out["message"] = String::utf8(("Перекрашено клеток: " + std::to_string(painted_cells) + " -> " + cp->name).c_str());
    return out;
}

Dictionary PixelWarSim::cmd_sandbox_test_nuke(int32_t actor_cid, int32_t attacker_cid, float wx, float wy,
                                              bool strategic, bool actor_is_host) {
    Dictionary out;
    out["ok"] = false;
    std::string err;
    if (!check_sandbox_auth(actor_cid, actor_is_host, err)) {
        out["error"] = String::utf8(err.c_str());
        return out;
    }
    CountryData *cp = get_country_ptr(attacker_cid);
    if (!cp || !cp->alive) {
        out["error"] = String::utf8("Страна-инициатор пуска не найдена.");
        return out;
    }
    const float c_tx = wrap_x(wx);
    const float c_ty = clamp_y(wy);
    const float ox = wrap_x(cp->cap_x);
    const float oy = clamp_y(cp->cap_y);
    const int32_t gx = wrap_ix(static_cast<int32_t>(std::round(c_tx)));
    const int32_t gy = clamp_iy(static_cast<int32_t>(std::round(c_ty)));
    const size_t gidx = static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx);
    const int32_t target_cid = (gidx < cell_owner.size()) ? static_cast<int32_t>(cell_owner[gidx]) : 0;

    const float sc = grid_scale_factor();
    const float dist = std::max(8.0f, wrap_dist(ox, oy, c_tx, c_ty));
    ActiveMissile m;
    m.id = next_missile_id++;
    m.attacker_id = attacker_cid;
    m.target_cid = target_cid;
    m.sx = ox;
    m.sy = oy;
    m.tx = c_tx;
    m.ty = c_ty;
    m.strategic = strategic;
    m.will_intercept = false;
    m.intercept_t = 0.99f;
    m.arc_height = strategic
        ? std::clamp(dist * 0.42f, 95.0f * sc, 310.0f * sc)
        : std::clamp(dist * 0.28f, 24.0f * sc, 135.0f * sc);
    // Crisp test flight (~22..45 ticks) so the full trajectory + mushroom cloud + fallout are visible quickly!
    const float flight_ticks = strategic ? 40.0f : 22.0f;
    m.speed_per_tick = 1.0f / flight_ticks;
    m.progress = 0.0f;
    eval_missile_trajectory(m, 0.0f, m.cur_x, m.cur_y, m.alt, m.angle, m.phase);
    active_missiles.push_back(m);

    push_event("nuke_launch",
               std::string("Песочница: тестовый пуск ") + (strategic ? "МБР (" : "такт. ЯО (") + cp->name + ")",
               c_tx, c_ty, attacker_cid, target_cid, ox, oy, strategic);
    out["ok"] = true;
    out["missile_id"] = static_cast<int64_t>(m.id);
    out["message"] = String::utf8(strategic ? "Тестовая МБР запущена." : "Тестовый такт. заряд запущен.");
    return out;
}

} // namespace godot
