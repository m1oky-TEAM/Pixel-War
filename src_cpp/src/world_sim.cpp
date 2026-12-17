#include "world_sim.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <sstream>

namespace godot {

namespace {

constexpr uint32_t PWSV_MAGIC = 0x56535750u; // "PWSV"
constexpr uint32_t PWSV_VERSION = 8u;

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
        bool cond = ((vy[i] > py) != (vy[j] > py)) &&
                    (px < (vx[j] - vx[i]) * (py - vy[i]) / ((vy[j] - vy[i]) + 1e-6f) + vx[i]);
        if (cond) inside = !inside;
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
    ClassDB::bind_method(D_METHOD("cmd_cancel_research", "country_id"), &PixelWarSim::cmd_cancel_research);
    ClassDB::bind_method(D_METHOD("cmd_train_unit", "country_id", "unit_type", "region_id", "variant_name"),
                         &PixelWarSim::cmd_train_unit);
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
    ClassDB::bind_method(D_METHOD("get_relations", "a", "b"), &PixelWarSim::get_relations);
    ClassDB::bind_method(D_METHOD("evaluate_diplomacy_proposal", "actor_id", "target_id", "proposal_type"),
                         &PixelWarSim::evaluate_diplomacy_proposal);
    ClassDB::bind_method(D_METHOD("cmd_diplomacy_action", "actor_id", "target_id", "action_type", "extra"),
                         &PixelWarSim::cmd_diplomacy_action);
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
    ClassDB::bind_method(D_METHOD("pop_combat_vfx_events"), &PixelWarSim::pop_combat_vfx_events);
    ClassDB::bind_method(D_METHOD("get_spawn_queue_badges", "country_id"), &PixelWarSim::get_spawn_queue_badges, DEFVAL(0));

    ClassDB::bind_method(D_METHOD("get_wars_analyzer_data"), &PixelWarSim::get_wars_analyzer_data);
    ClassDB::bind_method(D_METHOD("get_pending_peace_conferences", "country_id"), &PixelWarSim::get_pending_peace_conferences);
    ClassDB::bind_method(D_METHOD("get_peace_conference_preview", "winner_id", "loser_id"), &PixelWarSim::get_peace_conference_preview);
    ClassDB::bind_method(D_METHOD("cmd_sign_peace_treaty", "actor_id", "target_id", "treaty_type"), &PixelWarSim::cmd_sign_peace_treaty);
    ClassDB::bind_method(D_METHOD("get_territory_deal_assets", "country_id", "partner_id"), &PixelWarSim::get_territory_deal_assets);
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
    ClassDB::bind_method(D_METHOD("load_world_from_file", "path"), &PixelWarSim::load_world_from_file);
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
    rng.seed(static_cast<uint32_t>(seed));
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
    dirty_chunk_mask = 0xFFFFFFFFu;
    if (include_regions) {
        regions_dirty = true;
        dirty_region_chunk_mask = 0xFFFFFFFFu;
    }
    nav_full_rebuild = true;
    nav_version++;
}

void PixelWarSim::mark_cell_dirty(uint32_t idx, bool region_changed) {
    map_dirty = true;
    if (grid_w > 0 && grid_h > 0) {
        int32_t x = static_cast<int32_t>(idx % static_cast<uint32_t>(grid_w));
        int32_t y = static_cast<int32_t>(idx / static_cast<uint32_t>(grid_w));
        int32_t cx = std::min(CHUNK_COLS - 1, (x * CHUNK_COLS) / grid_w);
        int32_t cy = std::min(CHUNK_ROWS - 1, (y * CHUNK_ROWS) / grid_h);

        auto flag_chunk = [&](int32_t c_x, int32_t c_y) {
            if (c_x < 0 || c_x >= CHUNK_COLS || c_y < 0 || c_y >= CHUNK_ROWS) return;
            uint32_t bit = 1u << static_cast<uint32_t>(c_y * CHUNK_COLS + c_x);
            dirty_chunk_mask |= bit;
            if (region_changed) dirty_region_chunk_mask |= bit;
        };

        flag_chunk(cx, cy);
        // Flag adjacent chunk if pixel lies on the 1px shared apron edge for seamless borders
        if (x == chunk_x0(cx) && cx > 0) flag_chunk(cx - 1, cy);
        if (x == chunk_x1(cx) - 1 && cx + 1 < CHUNK_COLS) flag_chunk(cx + 1, cy);
        if (y == chunk_y0(cy) && cy > 0) flag_chunk(cx, cy - 1);
        if (y == chunk_y1(cy) - 1 && cy + 1 < CHUNK_ROWS) flag_chunk(cx, cy + 1);

        if (!nav_full_rebuild && nav_w > 0 && nav_h > 0) {
            mark_nav_cell_dirty_pixel(x, y);
        }
    }
    if (region_changed) regions_dirty = true;
    if (net_dirty_set.insert(idx).second) {
        net_dirty_cells.push_back(idx);
    }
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
    auto it = countries.find(a);
    if (it == countries.end()) return false;
    const auto &w = it->second.wars_with;
    return std::find(w.begin(), w.end(), b) != w.end();
}

bool PixelWarSim::are_allies(int32_t a, int32_t b) const {
    if (a == b) return true;
    auto ia = countries.find(a);
    auto ib = countries.find(b);
    if (ia == countries.end() || ib == countries.end()) return false;
    if (ia->second.alliance_id > 0 && ia->second.alliance_id == ib->second.alliance_id) return true;
    if (ia->second.overlord_id == b || ib->second.overlord_id == a) return true;
    return false;
}

bool PixelWarSim::has_military_access(int32_t a, int32_t b) const {
    if (a == b) return true;
    auto ia = countries.find(a);
    if (ia == countries.end()) return false;
    const auto &ma = ia->second.mil_access_with;
    return std::find(ma.begin(), ma.end(), b) != ma.end();
}

NavClass PixelWarSim::get_unit_nav_class(const std::string &type_id) {
    if (type_id == "infantry" || type_id == "motorized") {
        return NavClass::INFANTRY;
    }
    return NavClass::ARMOR;
}

void PixelWarSim::invalidate_nav_diplomacy() {
    nav_version++;
}

void PixelWarSim::mark_nav_cell_dirty_pixel(int32_t px, int32_t py) {
    if (nav_full_rebuild || nav_w <= 0 || nav_h <= 0 || nav_stride <= 0) return;
    int32_t nx = std::clamp(px / nav_stride, 0, nav_w - 1);
    int32_t ny = std::clamp(py / nav_stride, 0, nav_h - 1);
    auto enqueue_nc = [&](int32_t gx, int32_t gy) {
        if (gx < 0 || gx >= nav_w || gy < 0 || gy >= nav_h) return;
        int32_t nid = gy * nav_w + gx;
        if (!nav_dirty_flag[static_cast<size_t>(nid)]) {
            nav_dirty_flag[static_cast<size_t>(nid)] = 1u;
            nav_dirty_list.push_back(nid);
        }
    };
    enqueue_nc(nx, ny);
    int32_t lx = px - nx * nav_stride;
    int32_t ly = py - ny * nav_stride;
    if (lx == 0 && nx > 0) enqueue_nc(nx - 1, ny);
    if (lx == nav_stride - 1 && nx + 1 < nav_w) enqueue_nc(nx + 1, ny);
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

    if (!has_land) {
        nav_base_cost_inf[ni] = 255u;
        nav_base_cost_arm[ni] = 255u;
    } else {
        int32_t ci = 10;
        int32_t ca = 10;
        if (flags & NAV_HAS_FOREST) { ci += 2; ca += 7; }
        if (flags & NAV_HAS_MTN)    { ci += 10; ca += 35; }
        if (flags & NAV_HAS_FALLOUT){ ci += 35; ca += 35; }
        nav_base_cost_inf[ni] = static_cast<uint8_t>(std::clamp(ci, 10, 240));
        nav_base_cost_arm[ni] = static_cast<uint8_t>(std::clamp(ca, 10, 240));
    }
}

void PixelWarSim::rebuild_nav_grid_full() {
    if (grid_w <= 0 || grid_h <= 0 || cell_terrain.empty()) return;
    nav_stride = (grid_w >= 2048) ? 4 : 2;
    nav_w = std::max(1, (grid_w + nav_stride - 1) / nav_stride);
    nav_h = std::max(1, (grid_h + nav_stride - 1) / nav_stride);
    const size_t ntotal = static_cast<size_t>(nav_w) * static_cast<size_t>(nav_h);

    nav_flags.assign(ntotal, 0u);
    nav_primary_owner.assign(ntotal, 0u);
    nav_anchor_xy.assign(ntotal, 0u);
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
            int32_t mtn_cnt = 0, for_cnt = 0, land_cnt = 0;
            uint8_t max_bunk = 0;

            for (int32_t y = y0; y < y1; ++y) {
                const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
                for (int32_t x = x0; x < x1; ++x) {
                    const size_t idx = row + static_cast<size_t>(x);
                    const uint8_t ter = cell_terrain[idx];
                    if (ter == 0) { has_water = true; continue; }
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
            if (!has_land) {
                nav_base_cost_inf[ni] = 255u;
                nav_base_cost_arm[ni] = 255u;
            } else {
                int32_t ci = 10, ca = 10;
                if (flags & NAV_HAS_FOREST) { ci += 2; ca += 7; }
                if (flags & NAV_HAS_MTN)    { ci += 10; ca += 35; }
                if (flags & NAV_HAS_FALLOUT){ ci += 35; ca += 35; }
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
    if (are_at_war(unit_cid, territory_cid)) return true;
    if (are_allies(unit_cid, territory_cid)) return true;
    if (has_military_access(unit_cid, territory_cid)) return true;
    return false;
}

bool PixelWarSim::is_land_cell_steppable(int32_t country_id, int32_t x, int32_t y) const {
    if (x < 0 || x >= grid_w || y < 0 || y >= grid_h) return false;
    size_t idx = static_cast<size_t>(y) * static_cast<size_t>(grid_w) + static_cast<size_t>(x);
    if (cell_terrain[idx] == 0) return false;
    uint16_t own = cell_owner[idx];
    if (own > 0 && !can_land_unit_enter_country(country_id, static_cast<int32_t>(own))) return false;
    if (own > 0 && own != static_cast<uint16_t>(country_id) &&
        !are_allies(country_id, own) && are_at_war(country_id, own) &&
        !is_border_cell_adjacent_to(static_cast<uint32_t>(idx), country_id)) {
        return false;
    }
    return true;
}

bool PixelWarSim::is_land_cell_steppable_ex(int32_t country_id, NavClass cls, int32_t x, int32_t y, int32_t allow_base_id) const {
    (void)cls;
    if (!is_land_cell_steppable(country_id, x, y)) return false;
    if (!military_bases.empty()) {
        const float core_r = 1.6f * grid_scale_factor();
        const float core_r2 = core_r * core_r;
        const float fx = static_cast<float>(x);
        const float fy = static_cast<float>(y);
        for (const auto &bkv : military_bases) {
            const MilitaryBaseData &mb = bkv.second;
            if (mb.build_days_left > 0 || mb.id == allow_base_id) continue;
            if (mb.owner_id == country_id || are_allies(country_id, mb.owner_id)) continue;
            float dx = fx - mb.x;
            float dy = fy - mb.y;
            if (dx * dx + dy * dy <= core_r2) return false;
        }
    }
    return true;
}

bool PixelWarSim::has_clear_land_los(int32_t country_id, NavClass cls, float x0, float y0, float x1, float y1,
                                     bool avoid_high_cost, int32_t allow_base_id) const {
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return false;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float max_d = std::max(std::fabs(dx), std::fabs(dy));
    const int32_t steps = static_cast<int32_t>(std::ceil(max_d));
    if (steps <= 0) {
        return is_land_cell_steppable_ex(country_id, cls, static_cast<int32_t>(std::round(x1)),
                                         static_cast<int32_t>(std::round(y1)), allow_base_id);
    }
    if (steps > 2400) return false;

    int32_t prev_x = std::clamp(static_cast<int32_t>(std::round(x0)), 0, grid_w - 1);
    int32_t prev_y = std::clamp(static_cast<int32_t>(std::round(y0)), 0, grid_h - 1);
    const float inv_s = 1.0f / static_cast<float>(steps);

    for (int32_t s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) * inv_s;
        const int32_t px = std::clamp(static_cast<int32_t>(std::round(x0 + dx * t)), 0, grid_w - 1);
        const int32_t py = std::clamp(static_cast<int32_t>(std::round(y0 + dy * t)), 0, grid_h - 1);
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
    if (has_cell_fallout(bidx)) c += 3.5f;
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

    const float csx = std::clamp(sx, 1.0f, static_cast<float>(grid_w - 2));
    const float csy = std::clamp(sy, 1.0f, static_cast<float>(grid_h - 2));
    const float ctx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    const float cty = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));
    res.resolved_goal = Vector2(ctx, cty);

    const bool target_steppable = is_land_cell_steppable_ex(country_id, cls,
                                                            static_cast<int32_t>(std::round(ctx)),
                                                            static_cast<int32_t>(std::round(cty)), allow_base_id);

    const float total_d = std::hypot(ctx - csx, cty - csy);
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
        float adx = static_cast<float>(std::abs(gx - tgx));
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
        if (gx < 0 || gx >= nav_w || gy < 0 || gy >= nav_h) return;
        float c_dummy = 1.0f;
        Vector2 wpt;
        if (!eval_cached(gx, gy, c_dummy, wpt)) return;
        if (!force_seed && !has_clear_land_los(country_id, cls, csx, csy, wpt.x, wpt.y, false, allow_base_id)) return;
        int32_t nid = gy * nav_w + gx;
        float g0 = std::hypot(wpt.x - csx, wpt.y - csy) / static_cast<float>(nav_stride);
        if (nav_scratch.visit_stamp[static_cast<size_t>(nid)] != st || g0 < nav_scratch.g_score[static_cast<size_t>(nid)]) {
            nav_scratch.visit_stamp[static_cast<size_t>(nid)] = st;
            nav_scratch.g_score[static_cast<size_t>(nid)] = g0;
            nav_scratch.came_from[static_cast<size_t>(nid)] = -1;
            nav_scratch.heap_push(g0 + octile_h(gx, gy) * 1.08f, nid);
            float ed2 = (wpt.x - ctx) * (wpt.x - ctx) + (wpt.y - cty) * (wpt.y - cty);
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

        const float ed2 = (cur_wpt.x - ctx) * (cur_wpt.x - ctx) + (cur_wpt.y - cty) * (cur_wpt.y - cty);
        if (ed2 < best_euclid2) {
            best_euclid2 = ed2;
            best_id = cur;
            best_world = cur_wpt;
        }

        // Check if we can step directly to exact target from an adjacent nav cell (handles thin-wall goal cell)
        if (target_steppable && std::abs(cx - tgx) <= 1 && std::abs(cy - tgy) <= 1 &&
            has_clear_land_los(country_id, cls, cur_wpt.x, cur_wpt.y, ctx, cty, false, allow_base_id)) {
            best_id = cur;
            best_world = Vector2(ctx, cty);
            found_goal = true;
            break;
        }

        const float cur_g = nav_scratch.g_score[static_cast<size_t>(cur)];
        bool ortho_ok[4] = {false, false, false, false};

        for (int d = 0; d < 8; ++d) {
            const int32_t nx = cx + kDx[d];
            const int32_t ny = cy + kDy[d];
            if (nx < 0 || nx >= nav_w || ny < 0 || ny >= nav_h) continue;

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

    const float ax = std::clamp(anchor_x, 1.0f, static_cast<float>(grid_w - 2));
    const float ay = std::clamp(anchor_y, 1.0f, static_cast<float>(grid_h - 2));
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
    u.target_x = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    u.target_y = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));
    u.group_goal_x = std::clamp(gx, 1.0f, static_cast<float>(grid_w - 2));
    u.group_goal_y = std::clamp(gy, 1.0f, static_cast<float>(grid_h - 2));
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
    const float fdx = first_x - u.x;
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
            for (const auto &ukv : units) {
                if (ukv.second.country_id == country_id && ukv.second.lasso_order_id == lit->first) {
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
    auto it = country_neighbors.find(a);
    if (it == country_neighbors.end()) return false;
    return it->second.count(b) > 0;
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
    auto rit = ia->second.relations.find(b);
    if (rit != ia->second.relations.end()) {
        return std::clamp(rit->second, -100.0, 100.0);
    }
    if (are_at_war(a, b)) return -90.0;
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
    return std::clamp(base, -100.0, 100.0);
}

void PixelWarSim::adjust_relations_internal(int32_t a, int32_t b, double delta) {
    if (a == b || !countries.count(a) || !countries.count(b)) return;
    double cur = get_relations_internal(a, b);
    double nxt = std::clamp(cur + delta, -100.0, 100.0);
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
    for (const auto &ukv : units) {
        if (ukv.second.country_id != country_id) continue;
        auto uit = unit_index.find(ukv.second.type_id);
        int64_t base_mp = (uit != unit_index.end()) ? unit_catalog[uit->second].cost_manpower : 10000;
        double hp_frac = std::clamp(static_cast<double>(ukv.second.hp) / std::max(1.0, static_cast<double>(ukv.second.max_hp)), 0.1, 1.0);
        total += static_cast<int64_t>(std::llround(static_cast<double>(base_mp) * hp_frac));
    }
    return total;
}

int32_t PixelWarSim::count_country_units(int32_t country_id) const {
    int32_t cnt = 0;
    for (const auto &ukv : units) {
        if (ukv.second.country_id == country_id) cnt++;
    }
    return cnt;
}

int32_t PixelWarSim::compute_country_mil_factories(int32_t country_id) const {
    auto it = countries.find(country_id);
    if (it != countries.end()) return it->second.cached_mil_factories;
    return 0;
}

int32_t PixelWarSim::compute_country_supply_limit(int32_t country_id) const {
    auto it = countries.find(country_id);
    if (it != countries.end()) return std::clamp(it->second.cached_supply_limit, 6, 65);
    return 8;
}

double PixelWarSim::compute_country_army_upkeep(int32_t country_id, double *out_oil_need) const {
    double base_upkeep = 0.0;
    double oil_need = 0.0;
    int32_t ucnt = 0;
    for (const auto &ukv : units) {
        if (ukv.second.country_id != country_id) continue;
        ucnt++;
        auto uit = unit_index.find(ukv.second.type_id);
        if (uit != unit_index.end()) {
            base_upkeep += unit_catalog[uit->second].daily_upkeep;
            oil_need += unit_catalog[uit->second].daily_oil;
        } else {
            base_upkeep += 3.0;
            oil_need += 0.2;
        }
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
    for (const auto &ukv : units) {
        if (ukv.second.country_id == country_id) {
            power += static_cast<double>(ukv.second.attack + ukv.second.defense + ukv.second.breakthrough) *
                     (static_cast<double>(ukv.second.hp) / std::max(1.0, static_cast<double>(ukv.second.max_hp)));
        }
    }
    auto cit = countries.find(country_id);
    if (cit != countries.end()) {
        power += std::sqrt(std::max(1.0, cit->second.gdp_billions)) * 2.5;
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

            if (x + 1 < grid_w) {
                uint16_t c2 = cell_owner[row + x + 1];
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

            // Sample short maritime straits every 4th coastal pixel
            if (((x & 3) == 0) && ((y & 3) == 0)) {
                static constexpr int kDx[4] = {1, -1, 0, 0};
                static constexpr int kDy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int nx = x + kDx[d];
                    int ny = y + kDy[d];
                    if (nx < 0 || nx >= grid_w || ny < 0 || ny >= grid_h) continue;
                    if (cell_owner[static_cast<size_t>(ny) * grid_w + nx] != 0) continue;
                    for (int step = 2; step <= strait_reach; step += 2) {
                        int sx = x + kDx[d] * step;
                        int sy = y + kDy[d] * step;
                        if (sx < 0 || sx >= grid_w || sy < 0 || sy >= grid_h) break;
                        uint16_t hit = cell_owner[static_cast<size_t>(sy) * grid_w + sx];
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
    }
    for (int y = 0; y < grid_h; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(grid_w);
        for (int x = 0; x < grid_w; ++x) {
            size_t idx = row + x;
            uint16_t rid = cell_region[idx];
            if (rid == 0) continue;
            auto it = regions.find(rid);
            if (it == regions.end()) continue;
            it->second.cell_count++;
            if (!it->second.is_coastal) {
                if ((x > 0 && cell_terrain[idx - 1] == 0) ||
                    (x + 1 < grid_w && cell_terrain[idx + 1] == 0) ||
                    (y > 0 && cell_terrain[idx - grid_w] == 0) ||
                    (y + 1 < grid_h && cell_terrain[idx + grid_w] == 0)) {
                    it->second.is_coastal = true;
                }
            }
        }
    }
}

void PixelWarSim::recompute_country_aggregates() {
    std::unordered_map<int32_t, int32_t> infra_acc;
    infra_acc.reserve(countries.size());
    for (auto &kv : countries) {
        kv.second.total_population = 0;
        kv.second.housing_capacity = 0;
        kv.second.cached_mil_factories = 0;
        kv.second.cached_supply_limit = 6;
        kv.second.alive = false;
    }
    for (const auto &rkv : regions) {
        const auto &r = rkv.second;
        auto it = countries.find(r.owner_id);
        if (it != countries.end()) {
            it->second.total_population += r.population;
            it->second.housing_capacity += r.housing_capacity;
            it->second.cached_mil_factories += r.mil_factories;
            infra_acc[r.owner_id] += r.infrastructure;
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
        c.cached_supply_limit = std::clamp(
            5 + static_cast<int32_t>(std::lround(static_cast<double>(c.cached_mil_factories) * 0.65)) + (inf_v / 16),
            6, 65);
        if (c.total_population > 0 && c.manpower <= 0 && sim_tick == 0) {
            static constexpr double kConscRate[5] = {0.015, 0.030, 0.055, 0.095, 0.160};
            double rate = kConscRate[std::clamp(c.conscription_law, 0, 4)];
            int64_t init_mp = static_cast<int64_t>(static_cast<double>(c.total_population) * rate);
            c.manpower = std::min(c.total_population / 4, std::max<int64_t>(120, init_mp));
        }
    }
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
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);

    cell_owner.assign(total, 0);
    cell_region.assign(total, 0);
    cell_terrain.assign(total, 0);
    cell_flags.assign(total, 0x40u); // supplied=1, bunker=0, aa=0, fallout=0
    active_captures.clear();
    active_fallout.clear();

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
    alliances.clear();
    active_wars.clear();
    pending_peace_conferences.clear();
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
        c.leader_name = String(cd.get("leader", "Глава государства")).utf8().get_data();
        c.currency_name = String(cd.get("currency_name", "Кредит")).utf8().get_data();
        c.currency_code = String(cd.get("currency_code", "CRD")).utf8().get_data();
        c.bonus_text = String(cd.get("bonus", "Промышленная мощь +10%")).utf8().get_data();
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
        r.name = String(rd.get("name", "Область")).utf8().get_data();
        r.city_name = String(rd.get("city", "Город")).utf8().get_data();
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
        al.name = String(ad.get("name", "Союз")).utf8().get_data();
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
    spawn_starting_forces();
    recompute_supply_encirclements();

    initialized = true;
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
    num_countries = std::clamp(num_countries, 4, 24);
    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);

    cell_owner.assign(total, 0);
    cell_region.assign(total, 0);
    cell_terrain.assign(total, 0);
    cell_flags.assign(total, 0x40u);
    active_captures.clear();
    active_fallout.clear();

    countries.clear();
    regions.clear();
    units.clear();
    lasso_orders.clear();
    alliances.clear();
    active_wars.clear();
    pending_peace_conferences.clear();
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
    spawn_starting_forces();
    recompute_supply_encirclements();
    initialized = true;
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
            return a->population > b->population;
        });

        int force_scale = (c.gdp_billions > 1500.0) ? 6 : (c.gdp_billions > 400.0 ? 3 : (c.gdp_billions > 80.0 ? 2 : 1));
        static const char *kStartTypes[] = {"infantry", "mbt", "artillery", "ifv", "fighter", "attack_heli"};
        size_t spread = std::min<size_t>(my_regs.size(), 6);
        for (int i = 0; i < force_scale; ++i) {
            const RegionData *r = my_regs[static_cast<size_t>(i) % spread];
            std::string utype = kStartTypes[i % 6];
            auto uit = unit_index.find(utype);
            UnitData u;
            u.id = next_unit_id++;
            u.country_id = c.id;
            u.type_id = utype;
            u.x = std::clamp(r->cx + static_cast<float>((i % 3) - 1) * 3.0f * sc, 1.0f, static_cast<float>(grid_w - 2));
            u.y = std::clamp(r->cy + static_cast<float>((i / 3) - 1) * 3.0f * sc, 1.0f, static_cast<float>(grid_h - 2));
            u.target_x = u.x;
            u.target_y = u.y;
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
            units[u.id] = std::move(u);
        }
    }
}

int32_t PixelWarSim::create_custom_country(const Dictionary &passport_dict) {
    int32_t cid = next_country_id++;
    CountryData c;
    c.id = cid;
    c.iso_code = String(passport_dict.get("iso", "CST")).utf8().get_data();
    c.name = String(passport_dict.get("name", "Новое Государство")).utf8().get_data();
    c.capital_name = String(passport_dict.get("capital", "Новая Столица")).utf8().get_data();
    c.leader_name = String(passport_dict.get("leader", "Основатель")).utf8().get_data();
    c.currency_name = String(passport_dict.get("currency_name", "Рубль")).utf8().get_data();
    c.currency_code = String(passport_dict.get("currency_code", "CST")).utf8().get_data();
    c.bonus_text = String(passport_dict.get("bonus", "Дух нации: +15% к захвату и экономике")).utf8().get_data();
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
                    mark_cell_dirty(idx, true);
                    continue;
                }
            }
            if (cell_terrain[idx] == 0 && terrain_override < 0) continue;
            if (country_id >= 0) cell_owner[idx] = static_cast<uint16_t>(country_id);
            if (region_id >= 0) cell_region[idx] = static_cast<uint16_t>(region_id);
            active_captures.erase(idx);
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
    const size_t total = cell_region.size();
    for (size_t i = 0; i < total; ++i) {
        if (cell_region[i] == static_cast<uint16_t>(region_id)) {
            if (is_aa) set_cell_aa(i, clamped);
            else set_cell_bunker(i, clamped);
            mark_cell_dirty(static_cast<uint32_t>(i));
        }
    }
}

void PixelWarSim::apply_finished_building(CountryData &c, RegionData &r, const std::string &bt, int32_t count) {
    if (bt == "housing") {
        r.housing_districts += count;
        r.housing_capacity += static_cast<int64_t>(count) * 420000LL;
        c.happiness = std::min(100.0, c.happiness + 1.5 * count);
        c.stability = std::min(100.0, c.stability + 0.8 * count);
    } else if (bt == "civ_factory") r.civ_factories += count;
    else if (bt == "mil_factory") r.mil_factories += count;
    else if (bt == "dockyard") r.dockyards += count;
    else if (bt == "power_plant") r.power_plants += count;
    else if (bt == "infrastructure") r.infrastructure = std::min(10, r.infrastructure + count);
    else if (bt == "bunker") {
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
    } else if (bt == "oil_well") r.oil_wells += count;
    else if (bt == "steel_mine") r.steel_mines += count;
    else if (bt == "tungsten_mine") r.tungsten_mines += count;
    else if (bt == "uranium_mine") r.uranium_mines += count;
    else if (bt == "farm") r.farms += count;
    net_dirty_regions.insert(r.id);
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
        if (!has_tech(c, "nuc_icbm") && !has_tech(c, "nuc_warheads")) return false;
        cost_t = 850.0; cost_steel = 120.0; base_days = 18;
    }
    else if (bt == "oil_well" || bt == "steel_mine" || bt == "tungsten_mine" ||
             bt == "uranium_mine" || bt == "farm") {
        cost_t = 160.0; cost_steel = 18.0; base_days = 6;
    } else {
        return false;
    }

    double ind_disc = std::max(0.55, 1.0 - get_tech_bonus(c, "build_cost_discount"));
    double total_t = cost_t * count * ind_disc;
    double total_s = cost_steel * count * ind_disc;
    double total_w = cost_tung * count * ind_disc;
    if (c.treasury < total_t || c.res_steel < total_s || c.res_tungsten < total_w) return false;

    c.treasury -= total_t;
    c.res_steel -= total_s;
    c.res_tungsten -= total_w;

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
            apply_finished_building(cit->second, rit->second, it->building_type, it->count);
            any_completed = true;
            if (!cit->second.is_ai || cit->second.id == human_country_id) {
                push_event("build_complete",
                           "Построен объект: " + building_type_to_ru(it->building_type) + " (г. " + rit->second.city_name + ")",
                           rit->second.cx, rit->second.cy, cit->second.id);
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
    if (c.active_research_id != tid) {
        c.active_research_id = tid;
        c.active_research_by = by_nick.utf8().get_data();
        c.research_progress = 0.0;
    }
    return true;
}

bool PixelWarSim::cmd_cancel_research(int32_t country_id) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    cit->second.active_research_id.clear();
    cit->second.active_research_by.clear();
    cit->second.research_progress = 0.0;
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
        u.soft_attack = atk * 1.05f;
        u.hard_attack = atk * 1.10f;
        u.armor = 12.0f;
        u.piercing = 36.0f;
        u.fire_range = 18.5f;
        u.reload_time = 5.0f;
        u.weapon_type = 5;
    } else if (u.domain == 2) {
        u.soft_attack = atk * 0.95f;
        u.hard_attack = atk * 1.15f;
        u.armor = 32.0f;
        u.piercing = 38.0f;
        u.fire_range = 16.5f;
        u.reload_time = 5.0f;
        u.weapon_type = 6;
    } else {
        u.soft_attack = atk;
        u.hard_attack = atk * 0.65f;
        u.armor = 8.0f;
        u.piercing = 16.0f;
        u.fire_range = 8.0f;
        u.reload_time = 3.0f;
        u.weapon_type = 0;
    }
}

Vector2 PixelWarSim::find_free_spawn_cell_spiral(int32_t country_id, int32_t domain, float gate_x, float gate_y, float min_sep_cells) const {
    const float sc = grid_scale_factor();
    const float sep_r = std::max(1.5f, min_sep_cells * sc);
    const float sep_r2 = sep_r * sep_r;
    const float gx = std::clamp(gate_x, 2.0f, static_cast<float>(grid_w - 3));
    const float gy = std::clamp(gate_y, 2.0f, static_cast<float>(grid_h - 3));

    auto is_cell_valid_for_domain = [&](int ix, int iy) -> bool {
        if (ix < 1 || ix >= grid_w - 1 || iy < 1 || iy >= grid_h - 1) return false;
        size_t idx = static_cast<size_t>(iy) * grid_w + ix;
        if (domain == 1) return true;
        if (domain == 2) return cell_terrain[idx] == 0;
        return cell_terrain[idx] > 0 && can_land_unit_enter_country(country_id, static_cast<int32_t>(cell_owner[idx]));
    };

    auto count_crowding = [&](float px, float py) -> int {
        int c = 0;
        for (const auto &ukv : units) {
            const UnitData &u = ukv.second;
            if (u.garrison_base_id > 0 || u.domain != domain) continue;
            float dx = u.x - px;
            float dy = u.y - py;
            if (dx * dx + dy * dy <= sep_r2) c++;
        }
        return c;
    };

    // Spiral outward from gate looking for a passable non-crowded tile (Golden-angle spiral rings!)
    float best_x = gx;
    float best_y = gy;
    int best_crowd = 999999;
    const float max_rad = 26.0f * sc;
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
            if (!is_cell_valid_for_domain(static_cast<int>(cx), static_cast<int>(cy))) continue;
            int cr = count_crowding(cx, cy);
            if (cr == 0) {
                return Vector2(cx, cy);
            }
            if (cr < best_crowd) {
                best_crowd = cr;
                best_x = cx;
                best_y = cy;
            }
        }
    }
    return Vector2(best_x, best_y);
}

uint64_t PixelWarSim::enqueue_spawn_release(int32_t country_id, int32_t spawn_source_id, const std::string &unit_type,
                                            const std::string &variant_name, bool into_garrison) {
    SpawnReleaseOrder ord;
    ord.id = next_spawn_release_id++;
    ord.country_id = country_id;
    ord.spawn_source_id = spawn_source_id;
    ord.unit_type = unit_type;
    ord.variant_name = variant_name;
    ord.into_garrison = into_garrison;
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
                uint64_t uid = spawn_unit_at_point(it->country_id, def, free_pt.x, free_pt.y, it->variant_name, into_b);
                if (uid > 0) spawned_ok = true;
            }
        }
        if (!spawned_ok) {
            const RegionData *spawn_r = nullptr;
            if (src > 0) {
                auto rit = regions.find(src);
                if (rit != regions.end() && rit->second.owner_id == it->country_id &&
                    (def.domain != 2 || rit->second.is_coastal)) {
                    spawn_r = &rit->second;
                }
            }
            if (!spawn_r) {
                for (const auto &rkv : regions) {
                    if (rkv.second.owner_id == it->country_id) {
                        if (def.domain == 2 && !rkv.second.is_coastal) continue;
                        spawn_r = &rkv.second;
                        if (rkv.second.is_capital) break;
                    }
                }
            }
            if (spawn_r) {
                Vector2 free_pt = find_free_spawn_cell_spiral(it->country_id, def.domain, spawn_r->cx, spawn_r->cy, 2.3f);
                uint64_t uid = spawn_unit_at_point(it->country_id, def, free_pt.x, free_pt.y, it->variant_name, 0);
                if (uid > 0) spawned_ok = true;
            }
        }

        released_this_tick.insert(src);
        spawn_source_cooldown[src] = 3; // Clean staggered physical rollout interval
        it = spawn_release_queue.erase(it);
    }
}

uint64_t PixelWarSim::spawn_unit_now(int32_t country_id, const UnitTypeDef &def, const RegionData &spawn_r,
                                     const std::string &variant_name) {
    Vector2 free_pt = find_free_spawn_cell_spiral(country_id, def.domain, spawn_r.cx, spawn_r.cy, 2.3f);
    return spawn_unit_at_point(country_id, def, free_pt.x, free_pt.y, variant_name, 0);
}

uint64_t PixelWarSim::spawn_unit_at_point(int32_t country_id, const UnitTypeDef &def, float sx, float sy,
                                          const std::string &variant_name, int32_t into_base_id) {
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

    u.model_name = resolved_model;
    u.max_hp = static_cast<float>(def.max_hp);
    u.hp = u.max_hp;
    u.attack = static_cast<float>(def.attack * atk_bonus);
    u.defense = static_cast<float>(def.defense * def_bonus);
    u.breakthrough = static_cast<float>(def.breakthrough * atk_bonus);
    u.speed = static_cast<float>(def.speed * spd_bonus);
    init_unit_combat_stats(u);

    if (into_base_id > 0 && def.domain != 2 && military_bases.count(into_base_id)) {
        const auto &mb = military_bases.at(into_base_id);
        if (mb.build_days_left <= 0 && count_base_garrison(into_base_id) < mb.max_capacity()) {
            u.garrison_base_id = into_base_id;
        }
    }

    uint64_t uid = u.id;
    units[uid] = std::move(u);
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
                    enqueue_spawn_release(it->country_id, it->region_id, def.id, it->variant_name, dock_gar);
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
            auto rit = regions.find(it->region_id);
            if (rit != regions.end() && rit->second.owner_id == it->country_id &&
                (def.domain != 2 || rit->second.is_coastal)) {
                spawn_r = &rit->second;
            }
            if (!spawn_r) {
                for (const auto &rkv : regions) {
                    if (rkv.second.owner_id == it->country_id) {
                        if (def.domain == 2 && !rkv.second.is_coastal) continue;
                        spawn_r = &rkv.second;
                        if (rkv.second.is_capital) break;
                    }
                }
            }
            if (spawn_r) {
                enqueue_spawn_release(it->country_id, spawn_r->id, def.id, it->variant_name, false);
                if (!cit->second.is_ai || cit->second.id == human_country_id) {
                    std::string mname = it->variant_name.empty() ? def.name : it->variant_name;
                    push_event("military",
                               "Сформировано соединение: " + mname + " (г. " + spawn_r->city_name + ")",
                               spawn_r->cx, spawn_r->cy, cit->second.id);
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
        arr.append(d);
    }
    return arr;
}

int64_t PixelWarSim::cmd_train_unit(int32_t country_id, const String &unit_type,
                                    int32_t region_id, const String &variant_name) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return -1;
    CountryData &c = cit->second;

    std::string ut = unit_type.utf8().get_data();
    auto uit = unit_index.find(ut);
    if (uit == unit_index.end()) return -1;
    const UnitTypeDef &def = unit_catalog[uit->second];

    int64_t eff_mp = def.cost_manpower;
    if (c.total_population < 50000) {
        eff_mp = std::min(def.cost_manpower, std::max<int64_t>(50, c.total_population / 10));
    }

    if (!def.req_tech.empty() && !has_tech(c, def.req_tech)) return -1;
    int32_t mil_facs = compute_country_mil_factories(country_id);
    if (mil_facs < def.req_mil_factories) return -1;

    if (c.treasury < def.cost_treasury || c.res_steel < def.cost_steel ||
        c.res_oil < def.cost_oil || c.res_tungsten < def.cost_tungsten ||
        c.manpower < eff_mp) {
        return -1;
    }

    // Cap concurrent heavy/aviation/naval assembly lines by country's military factories
    if (def.build_days > 0) {
        int32_t active_prod = 0;
        for (const auto &ord : unit_production_queue) {
            if (ord.country_id == country_id) active_prod++;
        }
        int32_t max_lines = std::clamp(std::max(3, mil_facs / 2 + 2), 3, 18);
        if (active_prod >= max_lines) return -1;
    }

    // Support spawning directly at a built Military Base (negative region_id = -base_id)!
    const MilitaryBaseData *spawn_base = nullptr;
    if (region_id < 0 && def.domain != 2) {
        auto bit = military_bases.find(-region_id);
        if (bit != military_bases.end() && bit->second.owner_id == country_id && bit->second.build_days_left <= 0) {
            spawn_base = &bit->second;
        }
    }

    const RegionData *spawn_r = nullptr;
    if (!spawn_base) {
        auto rit = regions.find(region_id);
        if (rit != regions.end() && rit->second.owner_id == country_id) {
            if (def.domain != 2 || rit->second.is_coastal) spawn_r = &rit->second;
        }
        if (!spawn_r) {
            for (const auto &rkv : regions) {
                if (rkv.second.owner_id == country_id) {
                    if (def.domain == 2 && !rkv.second.is_coastal) continue;
                    spawn_r = &rkv.second;
                    if (rkv.second.is_capital) break;
                }
            }
        }
        if (!spawn_r) return -1;
    }

    c.treasury -= def.cost_treasury;
    c.res_steel -= def.cost_steel;
    c.res_oil -= def.cost_oil;
    c.res_tungsten -= def.cost_tungsten;
    c.manpower -= eff_mp;

    std::string vname = variant_name.utf8().get_data();
    if (def.build_days <= 0) {
        // Immediate units enter the physical exit buffer (or base garrison if room) so mass x45 orders
        // NEVER stack onto a single pixel or pop out of a moving stack on the road!
        if (spawn_base) {
            bool dock_gar = (count_base_garrison(spawn_base->id) < spawn_base->max_capacity());
            if (dock_gar) {
                return static_cast<int64_t>(spawn_unit_at_point(country_id, def, spawn_base->x, spawn_base->y, vname, spawn_base->id));
            }
            return static_cast<int64_t>(enqueue_spawn_release(country_id, -spawn_base->id, def.id, vname, false));
        }
        int32_t src_id = spawn_r->id;
        // Release the very first unit immediately if the gate isn't on cooldown & queue is empty,
        // and queue subsequent mass orders (+5 / x45) into the staggered gate release buffer!
        bool gate_busy = (spawn_source_cooldown.count(src_id) > 0);
        if (!gate_busy) {
            for (const auto &sq : spawn_release_queue) {
                if (sq.spawn_source_id == src_id) { gate_busy = true; break; }
            }
        }
        if (!gate_busy) {
            spawn_source_cooldown[src_id] = 3;
            return static_cast<int64_t>(spawn_unit_now(country_id, def, *spawn_r, vname));
        }
        return static_cast<int64_t>(enqueue_spawn_release(country_id, src_id, def.id, vname, false));
    }

    double speed_mult = 1.0 + get_tech_bonus(c, "industry_output") * 0.35 + std::min(0.45, static_cast<double>(mil_facs) * 0.015);
    int32_t days_req = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(def.build_days) / speed_mult)), 2, 24);
    UnitProductionOrder ord;
    ord.id = next_unit_prod_id++;
    ord.country_id = country_id;
    ord.region_id = spawn_base ? -spawn_base->id : spawn_r->id;
    ord.unit_type = def.id;
    ord.variant_name = vname;
    ord.days_left = days_req;
    ord.total_days = days_req;
    int32_t oid = ord.id;
    unit_production_queue.push_back(std::move(ord));
    return oid;
}

bool PixelWarSim::cmd_create_unit_variant(int32_t country_id, const String &base_type, const String &name,
                                          float atk_mult, float def_mult, float spd_mult) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    std::string bt = base_type.utf8().get_data();
    if (!unit_index.count(bt)) return false;
    CountryData &c = cit->second;
    if (c.treasury < 300.0) return false;
    c.treasury -= 300.0;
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
    int64_t pop = std::max<int64_t>(1, c.total_population);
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
    return submit_lasso_internal(country_id, polygon, arrow_mode, false, unit_ids);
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

    float min_x = static_cast<float>(grid_w), max_x = 0.0f;
    float min_y = static_cast<float>(grid_h), max_y = 0.0f;
    for (int i = 0; i < polygon.size(); ++i) {
        float px = std::clamp(polygon[i].x, 0.0f, static_cast<float>(grid_w - 1));
        float py = std::clamp(polygon[i].y, 0.0f, static_cast<float>(grid_h - 1));
        order.poly_x.push_back(px);
        order.poly_y.push_back(py);
        min_x = std::min(min_x, px);
        max_x = std::max(max_x, px);
        min_y = std::min(min_y, py);
        max_y = std::max(max_y, py);
    }

    const float sc = grid_scale_factor();
    float pad = arrow_mode ? (12.0f * sc) : 2.0f;
    int x0 = std::clamp(static_cast<int>(min_x - pad), 0, grid_w - 1);
    int x1 = std::clamp(static_cast<int>(max_x + pad), 0, grid_w - 1);
    int y0 = std::clamp(static_cast<int>(min_y - pad), 0, grid_h - 1);
    int y1 = std::clamp(static_cast<int>(max_y + pad), 0, grid_h - 1);

    std::unordered_set<int32_t> enemy_targets_found;
    const float arrow_r = 12.0f * sc;
    const float arrow_r2 = arrow_r * arrow_r;

    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            uint32_t idx = static_cast<uint32_t>(y * grid_w + x);
            uint16_t owner = cell_owner[idx];
            if (owner == 0 || owner == country_id || are_allies(country_id, owner)) continue;
            if (cell_terrain[idx] == 0) continue;

            bool hit = false;
            if (!arrow_mode && order.poly_x.size() >= 3) {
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
                // STRICT WAR-ONLY CLIPPING: ignore neutral & allied countries unconditionally (ZERO accidental wars!)
                if (!are_at_war(country_id, owner)) continue;
                order.target_cells.push_back(idx);
                enemy_targets_found.insert(owner);
            }
        }
    }

    if (order.target_cells.empty()) return -1;
    (void)allow_auto_war;

    std::vector<uint32_t> frontline_pts;
    double cx_sum = 0.0, cy_sum = 0.0;
    for (uint32_t idx : order.target_cells) {
        if (is_border_cell_adjacent_to(idx, country_id)) {
            frontline_pts.push_back(idx);
            cx_sum += static_cast<double>(idx % grid_w);
            cy_sum += static_cast<double>(idx / grid_w);
        }
    }
    const auto &waypoints = frontline_pts.empty() ? order.target_cells : frontline_pts;
    if (frontline_pts.empty()) {
        for (uint32_t idx : order.target_cells) {
            cx_sum += static_cast<double>(idx % grid_w);
            cy_sum += static_cast<double>(idx / grid_w);
        }
    }
    float plan_cx = static_cast<float>(cx_sum / std::max<size_t>(1, waypoints.size()));
    float plan_cy = static_cast<float>(cy_sum / std::max<size_t>(1, waypoints.size()));

    // Select either user-specified divisions OR the nearest available friendly divisions (battle plan!)
    std::vector<UnitData *> assigned;
    if (!preferred_units.is_empty()) {
        for (int i = 0; i < preferred_units.size(); ++i) {
            auto uit = units.find(static_cast<uint64_t>(preferred_units[i]));
            if (uit != units.end() && uit->second.country_id == country_id && uit->second.domain != 2 &&
                uit->second.garrison_base_id == 0) {
                assigned.push_back(&uit->second);
            }
        }
    }
    if (assigned.empty()) {
        std::vector<std::pair<float, UnitData *>> candidates;
        for (auto &ukv : units) {
            UnitData &u = ukv.second;
            if (u.country_id != country_id || u.domain == 2 || u.garrison_base_id > 0) continue;
            float dx = u.x - plan_cx;
            float dy = u.y - plan_cy;
            float d2 = dx * dx + dy * dy;
            // Prioritize idle units slightly over already committed units
            float score = d2 * (u.lasso_order_id == 0 ? 0.65f : 1.4f);
            candidates.emplace_back(score, &u);
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const auto &a, const auto &b) { return a.first < b.first; });
        size_t max_assign = std::min<size_t>(candidates.size(), 8);
        for (size_t i = 0; i < max_assign; ++i) {
            assigned.push_back(candidates[i].second);
        }
    }

    flush_nav_grid_updates();
    for (size_t i = 0; i < assigned.size(); ++i) {
        uint32_t wp = waypoints[(i * 37) % waypoints.size()];
        float wx = static_cast<float>(wp % static_cast<uint32_t>(grid_w));
        float wy = static_cast<float>(wp / static_cast<uint32_t>(grid_w));
        assigned[i]->lasso_order_id = order.id;
        assigned[i]->heading_to_base_id = 0;
        if (assigned[i]->domain == 0) {
            NavClass ncls = get_unit_nav_class(assigned[i]->type_id);
            LandPathResult lpr = compute_land_path_ex(country_id, ncls, assigned[i]->x, assigned[i]->y, wx, wy, 14000, 0);
            assign_unit_nav_path(*assigned[i], lpr.waypoints, wx, wy, wx, wy);
        } else {
            assign_unit_nav_path(*assigned[i], {}, wx, wy, wx, wy);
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
    out["nearby_unit_ids"] = PackedInt64Array();
    out["enemy_names"] = Array();
    out["center_x"] = 0.0f;
    out["center_y"] = 0.0f;

    auto cit = countries.find(country_id);
    if (cit == countries.end() || polygon.size() < 2) return out;

    std::vector<float> poly_x, poly_y;
    float min_x = static_cast<float>(grid_w), max_x = 0.0f;
    float min_y = static_cast<float>(grid_h), max_y = 0.0f;
    for (int i = 0; i < polygon.size(); ++i) {
        float px = std::clamp(polygon[i].x, 0.0f, static_cast<float>(grid_w - 1));
        float py = std::clamp(polygon[i].y, 0.0f, static_cast<float>(grid_h - 1));
        poly_x.push_back(px);
        poly_y.push_back(py);
        min_x = std::min(min_x, px);
        max_x = std::max(max_x, px);
        min_y = std::min(min_y, py);
        max_y = std::max(max_y, py);
    }

    const float sc = grid_scale_factor();
    float pad = arrow_mode ? (12.0f * sc) : 2.0f;
    int x0 = std::clamp(static_cast<int>(min_x - pad), 0, grid_w - 1);
    int x1 = std::clamp(static_cast<int>(max_x + pad), 0, grid_w - 1);
    int y0 = std::clamp(static_cast<int>(min_y - pad), 0, grid_h - 1);
    int y1 = std::clamp(static_cast<int>(max_y + pad), 0, grid_h - 1);
    const float arrow_r2 = (12.0f * sc) * (12.0f * sc);

    std::unordered_set<int32_t> found_enemies;
    double cx_sum = 0.0, cy_sum = 0.0;
    int hit_cnt = 0;
    int step = std::max(1, static_cast<int>(std::max(x1 - x0, y1 - y0) / 160));
    for (int y = y0; y <= y1; y += step) {
        for (int x = x0; x <= x1; x += step) {
            size_t idx = static_cast<size_t>(y) * grid_w + x;
            uint16_t own = cell_owner[idx];
            if (own == 0 || own == static_cast<uint16_t>(country_id) || !are_at_war(country_id, own)) continue;
            if (cell_terrain[idx] == 0) continue;
            bool hit = false;
            if (!arrow_mode && poly_x.size() >= 3) {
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
                found_enemies.insert(static_cast<int32_t>(own));
                cx_sum += static_cast<double>(x);
                cy_sum += static_cast<double>(y);
                hit_cnt++;
            }
        }
    }
    if (hit_cnt == 0) {
        out["error_reason"] = String("no_war_targets");
        return out;
    }

    float plan_cx = static_cast<float>(cx_sum / static_cast<double>(hit_cnt));
    float plan_cy = static_cast<float>(cy_sum / static_cast<double>(hit_cnt));
    out["valid"] = true;
    out["center_x"] = plan_cx;
    out["center_y"] = plan_cy;

    Array enames;
    for (int32_t eid : found_enemies) {
        auto eit = countries.find(eid);
        if (eit != countries.end()) enames.append(String::utf8(eit->second.name.c_str()));
    }
    out["enemy_names"] = enames;

    std::vector<std::pair<float, uint64_t>> cands;
    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
        if (u.country_id != country_id || u.domain == 2 || u.garrison_base_id > 0) continue;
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
    for (auto &ukv : units) {
        if (ukv.second.country_id == country_id) ukv.second.lasso_order_id = 0;
    }
}

bool PixelWarSim::cmd_move_unit(int32_t country_id, int64_t unit_id, float tx, float ty) {
    if (unit_id <= 0 || !std::isfinite(tx) || !std::isfinite(ty)) return false;
    auto it = units.find(static_cast<uint64_t>(unit_id));
    if (it == units.end() || it->second.country_id != country_id ||
        it->second.garrison_base_id > 0 || it->second.hp <= 0.0f) return false;
    UnitData &u = it->second;
    const float sc = grid_scale_factor();
    const float raw_tx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    const float raw_ty = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));

    float dest_x = raw_tx;
    float dest_y = raw_ty;
    std::vector<Vector2> wps;

    if (u.domain == 0) {
        flush_nav_grid_updates();
        int32_t blocked_cid = 0;
        Vector2 cand = clamp_move_to_allowed_border(country_id, u.x, u.y, raw_tx, raw_ty, &blocked_cid);
        if (blocked_cid > 0 && country_id == human_country_id) {
            std::string bname = countries.count(blocked_cid) ? countries[blocked_cid].name : "";
            push_event("border_blocked",
                       bname.empty() ? "Нет права прохода — войска выдвинуты к границе"
                                     : ("Нет права прохода через территорию страны " + bname + " — войска выдвинуты к границе"),
                       cand.x, cand.y, country_id, blocked_cid);
        }
        NavClass ncls = get_unit_nav_class(u.type_id);
        LandPathResult lpr = compute_land_path_ex(country_id, ncls, u.x, u.y, cand.x, cand.y, 28000, 0);
        if (!lpr.reached_goal && (cand.x != raw_tx || cand.y != raw_ty)) {
            // cand may have snapped to the far shore across water/border -> search directly toward raw_tx, raw_ty!
            LandPathResult lpr_raw = compute_land_path_ex(country_id, ncls, u.x, u.y, raw_tx, raw_ty, 28000, 0);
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
    }

    // Explicit player RMB immediately overrides combat lock & clears ALL stale routes/lasso/base bindings!
    bool was_fighting = (u.in_combat || u.target_unit_id > 0 ||
                         u.combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT) ||
                         u.combat_state == static_cast<uint8_t>(UnitCombatState::HOLDING_COMBAT));
    u.lasso_order_id = 0;
    u.heading_to_base_id = 0;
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
    const float raw_tx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    const float raw_ty = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));

    // Deduplicate & atomically collect all valid owned, alive, non-garrisoned units
    std::vector<UnitData *> land_units;
    std::vector<UnitData *> non_land_units;
    land_units.reserve(static_cast<size_t>(unit_ids.size()));
    std::unordered_set<uint64_t> seen_ids;
    seen_ids.reserve(static_cast<size_t>(unit_ids.size()) * 2 + 1);

    for (int i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] <= 0) continue;
        uint64_t uid = static_cast<uint64_t>(unit_ids[i]);
        if (!seen_ids.insert(uid).second) continue;
        auto it = units.find(uid);
        if (it == units.end() || it->second.country_id != country_id ||
            it->second.garrison_base_id > 0 || it->second.hp <= 0.0f) continue;
        if (it->second.domain == 0) land_units.push_back(&it->second);
        else non_land_units.push_back(&it->second);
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

    // 1) Air & Naval units: compact spiral around raw target
    if (!non_land_units.empty()) {
        const float n_step = 2.0f * sc;
        for (size_t i = 0; i < non_land_units.size(); ++i) {
            UnitData *u = non_land_units[i];
            float ang = static_cast<float>(i) * 2.3999632f;
            float rad = (i == 0) ? 0.0f : (n_step * std::sqrt(static_cast<float>(i)) * 0.65f);
            float fx = std::clamp(raw_tx + std::cos(ang) * rad, 1.0f, static_cast<float>(grid_w - 2));
            float fy = std::clamp(raw_ty + std::sin(ang) * rad, 1.0f, static_cast<float>(grid_h - 2));
            if (u->domain == 2) {
                size_t tidx = static_cast<size_t>(static_cast<int>(fy)) * static_cast<size_t>(grid_w) +
                              static_cast<size_t>(static_cast<int>(fx));
                if (cell_terrain[tidx] != 0) { fx = raw_tx; fy = raw_ty; }
            }
            finalize_unit_order(u, {}, fx, fy, raw_tx, raw_ty);
        }
    }

    // 2) Land units: Goal-Centric Multi-Source Dijkstra + Compact Connected BFS Slots + Zero-Crossing Assignment
    if (!land_units.empty()) {
        flush_nav_grid_updates();

        int32_t blocked_cid = 0;
        const size_t raw_idx = static_cast<size_t>(static_cast<int32_t>(raw_ty)) * static_cast<size_t>(grid_w) +
                               static_cast<size_t>(static_cast<int32_t>(raw_tx));
        const uint16_t raw_own = cell_owner[raw_idx];
        if (raw_own > 0 && !can_land_unit_enter_country(country_id, static_cast<int32_t>(raw_own))) {
            blocked_cid = static_cast<int32_t>(raw_own);
        }

        Vector2 initial_goal(raw_tx, raw_ty);
        if (!is_land_cell_steppable(country_id, static_cast<int32_t>(std::round(raw_tx)),
                                    static_cast<int32_t>(std::round(raw_ty)))) {
            Vector2 near_ok = find_nearest_allowed_land_cell(country_id, raw_tx, raw_ty, 420.0f);
            if (near_ok.x >= 0.0f) initial_goal = near_ok;
        }
        if (blocked_cid > 0 && country_id == human_country_id) {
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
                if (d <= 360.0f && has_clear_land_los(country_id, cls, u->x, u->y, anchor_goal.x, anchor_goal.y, true, 0)) {
                    out_paths[u->id] = {anchor_goal};
                } else {
                    need_wave.push_back(u);
                }
            }
            if (need_wave.empty()) return;

            // Small-group shortcut (<= 4 units): heuristic A* is 5-10x faster than undirected 360-deg Dijkstra!
            if (need_wave.size() <= 4) {
                for (UnitData *u : need_wave) {
                    LandPathResult lpr = compute_land_path_ex(country_id, cls, u->x, u->y, anchor_goal.x, anchor_goal.y, 28000, 0);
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
                bool ok = nav_cell_eval(country_id, cls, gx, gy, cost, wpt, 0);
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
                        if (!has_clear_land_los(country_id, cls, u->x, u->y, wpt.x, wpt.y, false, 0)) continue;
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
                smooth_waypoints_los(country_id, cls, best_entry_wpt.x, best_entry_wpt.y, nav_scratch.tmp_pts, smooth, 0);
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
            std::vector<Vector2> slots = generate_compact_arrival_slots(country_id, NavClass::INFANTRY,
                                                                        anchor_goal.x, anchor_goal.y,
                                                                        reached_list.size());
            std::vector<Vector2> unit_slots = match_units_to_slots(reached_list, slots, anchor_goal);

            for (size_t i = 0; i < reached_list.size(); ++i) {
                UnitData *u = reached_list[i];
                const Vector2 &slot = unit_slots[i];
                const NavClass cls = get_unit_nav_class(u->type_id);

                if (has_clear_land_los(country_id, cls, u->x, u->y, slot.x, slot.y, true, 0)) {
                    finalize_unit_order(u, {slot}, slot.x, slot.y, anchor_goal.x, anchor_goal.y);
                    continue;
                }

                auto pit = paths_map.find(u->id);
                std::vector<Vector2> wps;
                if (pit != paths_map.end() && !pit->second.empty()) {
                    wps = pit->second;
                    // Smooth final transition into unit's personal compact slot (avoid detouring past slot to anchor!)
                    while (wps.size() >= 2 &&
                           has_clear_land_los(country_id, cls, wps[wps.size() - 2].x, wps[wps.size() - 2].y,
                                              slot.x, slot.y, true, 0)) {
                        wps.pop_back();
                    }
                    if (!wps.empty() && wps.back().distance_to(slot) <= 0.8f) {
                        wps.back() = slot;
                    } else if (wps.size() == 1 && has_clear_land_los(country_id, cls, u->x, u->y, slot.x, slot.y, true, 0)) {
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
            LandPathResult rep_res = compute_land_path_ex(country_id, rep_cls, rep->x, rep->y, raw_tx, raw_ty, 28000, 0);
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
        auto it = units.find(static_cast<uint64_t>(unit_ids[i]));
        if (it == units.end() || it->second.country_id != country_id) continue;
        UnitData &u = it->second;
        u.target_x = u.x;
        u.target_y = u.y;
        u.group_goal_x = u.x;
        u.group_goal_y = u.y;
        u.lasso_order_id = 0;
        u.heading_to_base_id = 0;
        u.path_waypoints.clear();
        u.path_wp_idx = 0;
        u.stuck_ticks = 0;
        u.no_progress_ticks = 0;
        u.reroute_cooldown = 0;
        u.slide_dir = 0;
        u.needs_repath = false;
        u.disengage_ticks = 18;
        u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
        stopped++;
    }
    prune_abandoned_human_lassos(country_id);
    return stopped;
}

bool PixelWarSim::cmd_launch_nuke(int32_t country_id, float tx, float ty, bool strategic) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return false;
    CountryData &c = cit->second;

    if (strategic) {
        if (!has_tech(c, "nuc_icbm") || c.nukes_strategic <= 0) return false;
        c.nukes_strategic--;
    } else {
        if (!has_tech(c, "nuc_warheads") || c.nukes_tactical <= 0) return false;
        c.nukes_tactical--;
    }

    int gx = std::clamp(static_cast<int>(tx), 0, grid_w - 1);
    int gy = std::clamp(static_cast<int>(ty), 0, grid_h - 1);
    size_t gidx = static_cast<size_t>(gy) * grid_w + gx;
    int32_t target_cid = cell_owner[gidx];
    if (target_cid > 0 && target_cid != country_id && !are_at_war(country_id, target_cid)) {
        declare_war_internal(country_id, target_cid, true, "conquest");
    }

    uint8_t aa_lvl = get_cell_aa(gidx);
    double intercept_chance = static_cast<double>(aa_lvl) * 0.11;
    if (target_cid > 0 && countries.count(target_cid)) {
        intercept_chance += get_tech_bonus(countries[target_cid], "abm_intercept");
    }
    intercept_chance = std::min(0.68, intercept_chance);
    std::uniform_real_distribution<double> u01(0.0, 1.0);
    if (u01(rng) < intercept_chance) {
        push_event("nuke_intercepted",
                   "ПВО/ПРО перехватила ядерную ракету (" + c.name + ")",
                   tx, ty, country_id, target_cid, c.cap_x, c.cap_y, strategic);
        return true;
    }

    const float sc = grid_scale_factor();
    int radius = static_cast<int>(std::round((strategic ? (has_tech(c, "nuc_thermo") ? 20.0f : 15.0f) : 9.0f) * sc));
    int r2 = radius * radius;
    std::unordered_set<int32_t> hit_regions;

    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy > r2) continue;
            int nx = gx + dx;
            int ny = gy + dy;
            if (nx < 0 || nx >= grid_w || ny < 0 || ny >= grid_h) continue;
            uint32_t idx = static_cast<uint32_t>(ny * grid_w + nx);
            active_fallout[idx] = static_cast<uint16_t>(strategic ? 500 : 280);
            set_cell_fallout(idx, true);
            uint8_t bl = get_cell_bunker(idx);
            if (bl > 0) set_cell_bunker(idx, bl - 1);
            if (cell_region[idx] > 0) hit_regions.insert(cell_region[idx]);
            mark_cell_dirty(idx);
        }
    }

    float rad_f = static_cast<float>(radius);
    for (auto it = units.begin(); it != units.end();) {
        float dx = it->second.x - tx;
        float dy = it->second.y - ty;
        if (dx * dx + dy * dy <= rad_f * rad_f) {
            int ux = std::clamp(static_cast<int>(it->second.x), 0, grid_w - 1);
            int uy = std::clamp(static_cast<int>(it->second.y), 0, grid_h - 1);
            uint8_t bunk = get_cell_bunker(static_cast<size_t>(uy) * grid_w + ux);
            float dmg_ratio = (strategic ? 0.85f : 0.60f) * (1.0f - static_cast<float>(bunk) * 0.12f);
            it->second.hp -= it->second.max_hp * std::max(0.15f, dmg_ratio);
            if (it->second.hp <= 0.0f) {
                it = units.erase(it);
                continue;
            }
        }
        ++it;
    }

    int64_t total_pop_lost = 0;
    for (int32_t rid : hit_regions) {
        auto rit = regions.find(rid);
        if (rit == regions.end()) continue;
        RegionData &r = rit->second;
        double shelter_mitigation = std::min(0.80, r.shelters * 0.08 + r.bunkers * 0.05);
        double loss_frac = (strategic ? 0.22 : 0.10) * (1.0 - shelter_mitigation);
        int64_t lost = static_cast<int64_t>(static_cast<double>(r.population) * loss_frac);
        r.population = std::max<int64_t>(100, r.population - lost);
        total_pop_lost += lost;
        if (r.civ_factories > 0) r.civ_factories = std::max(0, r.civ_factories - (strategic ? 2 : 1));
        if (r.mil_factories > 0) r.mil_factories = std::max(0, r.mil_factories - 1);
        if (r.housing_districts > 1) {
            r.housing_districts = std::max(1, r.housing_districts - (strategic ? 3 : 1));
            r.housing_capacity = static_cast<int64_t>(r.housing_districts) * 420000LL;
        }
    }

    if (target_cid > 0 && countries.count(target_cid)) {
        countries[target_cid].stability = std::max(5.0, countries[target_cid].stability - (strategic ? 18.0 : 9.0));
    }
    recompute_country_aggregates();
    push_event("nuke",
               std::string(strategic ? "Стратегический ядерный удар (" : "Тактический ядерный удар (") +
               c.name + "), потери: " + format_ru_int(total_pop_lost) + " чел.",
               tx, ty, country_id, target_cid, c.cap_x, c.cap_y, strategic);

    // NPT (ДНЯО) enforcement: non-existential nuclear strike triggers UN Security Council condemnation & diplomatic isolation!
    bool existential_threat = (c.capital_occupied_by > 0) ||
                              (c.starting_cells > 0 && static_cast<double>(c.current_cells) < static_cast<double>(c.starting_cells) * 0.55);
    if (!existential_threat) {
        c.npt_isolation_days = std::max(c.npt_isolation_days, 540);
        c.aggression_infamy = std::min(100.0, c.aggression_infamy + 40.0);
        for (auto &okv : countries) {
            if (okv.first != country_id && okv.second.alive && !are_allies(country_id, okv.first)) {
                adjust_relations_internal(country_id, okv.first, -35.0);
            }
        }
        UNResolution res;
        res.id = next_un_res_id++;
        res.type = "npt_condemn";
        res.target_cid = country_id;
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
                   c.cap_x, c.cap_y, country_id, target_cid);
    }
    return true;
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
    return wid;
}

void PixelWarSim::record_war_casualties(int32_t victim_cid, int32_t attacker_cid,
                                        int64_t mp_lost, int32_t eq_lost, bool div_destroyed) {
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        if (!wr.active) continue;
        bool found_opp = false;
        WarParticipant *vp = nullptr;
        for (auto &p : wr.attackers) {
            if (p.country_id == victim_cid) vp = &p;
            if (p.country_id == attacker_cid) found_opp = true;
        }
        for (auto &p : wr.defenders) {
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
            } else {
                // Deduplicated in-place update: each region_id appears AT MOST ONCE!
                wr.captured_city_controllers[region_id] = capturer_cid;
            }
            return;
        }
    }
}

void PixelWarSim::trigger_nato_non_member_response(int32_t aggressor_id, int32_t victim_id) {
    // NATO does NOT enter war for non-members — instead imposes economic sanctions & sends Lend-Lease aid!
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

    // Economic sanctions on aggressor + Lend-Lease equipment package to defender
    ia->second.nato_sanctions_days = std::max(ia->second.nato_sanctions_days, 365);
    ib->second.treasury += 480.0;
    ib->second.res_steel += 140.0;
    ib->second.res_oil += 80.0;
    ib->second.lend_lease_received_count++;

    // Deliver 1 armored/IFV lend-lease unit to defender's capital if under supply cap
    const RegionData *cap_r = nullptr;
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id == victim_id) {
            cap_r = &rkv.second;
            if (rkv.second.is_capital) break;
        }
    }
    if (cap_r && count_country_units(victim_id) < compute_country_supply_limit(victim_id) + 4) {
        auto uit = unit_index.find("ifv");
        if (uit == unit_index.end()) uit = unit_index.find("infantry");
        if (uit != unit_index.end()) {
            spawn_unit_now(victim_id, unit_catalog[uit->second], *cap_r, "");
        }
    }
    for (int32_t m : alliances[nato_id].members) {
        if (m != aggressor_id && countries.count(m)) {
            adjust_relations_internal(m, aggressor_id, -18.0);
        }
    }
    push_event("diplomacy",
               "НАТО не вступает в войну (страна вне блока): введены санкции против " + ia->second.name +
               " и направлен ленд-лиз техникой для " + ib->second.name,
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
            bool human_involved = (a == human_country_id || b == human_country_id);
            auto members = def_al.members;
            int called = 0;
            for (int32_t m : members) {
                if (m != a && m != b && countries.count(m) && countries[m].alive) {
                    if (!human_involved && def_al.charter_type == "custom" && called >= 3) break;
                    declare_war_internal(a, m, false, "conquest", "Инициатор", charter_reason, wid);
                    called++;
                }
            }
        } else if (is_great_power(ia->second) || a == human_country_id) {
            trigger_nato_non_member_response(a, b);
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
    cmd_clear_lasso_orders(a);
    cmd_clear_lasso_orders(b);
    palette_dirty = true;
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
    if (!b.is_ai && target_id != actor_id) {
        accepted = true;
    }

    out["accepted"] = accepted;
    out["score"] = clamped_score;
    out["summary"] = String::utf8(summary.c_str());
    out["factors"] = factors;
    return out;
}

bool PixelWarSim::cmd_diplomacy_action(int32_t actor_id, int32_t target_id,
                                       const String &action_type, const String &extra) {
    if (actor_id == target_id) return false;
    auto ia = countries.find(actor_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end()) return false;
    CountryData &a = ia->second;
    CountryData &b = ib->second;
    std::string act = action_type.utf8().get_data();

    if (act == "improve_relations") {
        if (are_at_war(actor_id, target_id)) return false;
        if (a.political_power < 25.0) return false;
        a.political_power -= 25.0;
        adjust_relations_internal(actor_id, target_id, 15.0);
        int rel_now = static_cast<int>(std::round(get_relations_internal(actor_id, target_id)));
        push_event("diplomacy",
                   "Улучшены отношения: " + a.name + " — " + b.name + " (" + (rel_now >= 0 ? "+" : "") + std::to_string(rel_now) + ")",
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "declare_war") {
        std::string goal = extra.utf8().get_data();
        if (goal != "conquest" && goal != "regime_change" && goal != "colony") goal = "conquest";
        declare_war_internal(actor_id, target_id, true, goal);
        return true;
    } else if (act == "make_peace") {
        if (!are_at_war(actor_id, target_id)) return false;
        if (b.is_ai && target_id != human_country_id) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "make_peace");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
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
        adjust_relations_internal(actor_id, target_id, 25.0);
        push_event("peace", "Мирный договор: " + a.name + " — " + b.name,
                   a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "non_aggression") {
        if (are_at_war(actor_id, target_id)) return false;
        if (b.is_ai && target_id != human_country_id) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "non_aggression");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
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
        if (b.is_ai && target_id != human_country_id) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "mil_access");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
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
        if (are_at_war(actor_id, target_id)) return false;
        if (b.is_ai && target_id != human_country_id) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "invite_alliance");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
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
        if (are_at_war(actor_id, target_id)) return false;
        if (b.alliance_id <= 0 || !alliances.count(b.alliance_id)) return false;
        if (b.is_ai && target_id != human_country_id) {
            Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "join_alliance");
            if (!static_cast<bool>(ev.get("accepted", false))) {
                std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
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
        if (a.alliance_id > 0 && alliances.count(a.alliance_id)) {
            auto &m = alliances[a.alliance_id].members;
            m.erase(std::remove(m.begin(), m.end(), actor_id), m.end());
            a.alliance_id = 0;
            a.alliance_joined_tick = 0;
            palette_dirty = true;
            invalidate_nav_diplomacy();
        }
        return true;
    } else if (act == "make_colony") {
        Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, "make_colony");
        if (!static_cast<bool>(ev.get("accepted", false))) {
            std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
            push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
            return false;
        }
        b.overlord_id = actor_id;
        b.autonomy = 45.0;
        b.rebellion_risk = 25.0;
        b.capital_occupied_by = 0;
        end_war_internal(actor_id, target_id);
        if (a.alliance_id > 0) {
            b.alliance_id = a.alliance_id;
            b.alliance_joined_tick = sim_tick;
            auto &nm = alliances[a.alliance_id].members;
            if (std::find(nm.begin(), nm.end(), target_id) == nm.end()) nm.push_back(target_id);
        }
        palette_dirty = true;
        push_event("colony",
                   b.name + " " + ru_verb(b.name, "стал", "стала", "стало", "стали") + " колонией (" + a.name + ")",
                   b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "unify_country" || act == "annex_colony") {
        Dictionary ev = evaluate_diplomacy_proposal(actor_id, target_id, act.c_str());
        if (!static_cast<bool>(ev.get("accepted", false))) {
            std::string reason = String(ev.get("summary", "Отказ")).utf8().get_data();
            push_event("diplo_rejected", b.name + ": " + reason, b.cap_x, b.cap_y, actor_id, target_id);
            return false;
        }

        std::string new_name = extra.utf8().get_data();
        if (!new_name.empty()) a.name = new_name;

        for (size_t i = 0; i < cell_owner.size(); ++i) {
            if (cell_owner[i] == static_cast<uint16_t>(target_id)) {
                cell_owner[i] = static_cast<uint16_t>(actor_id);
                a.current_cells++;
                if (b.current_cells > 0) b.current_cells--;
                active_captures.erase(static_cast<uint32_t>(i));
                mark_cell_dirty(static_cast<uint32_t>(i));
            }
        }
        for (auto &rkv : regions) {
            if (rkv.second.owner_id == target_id) {
                rkv.second.owner_id = actor_id;
                rkv.second.is_capital = false;
            }
        }
        for (auto &ukv : units) {
            if (ukv.second.country_id == target_id) {
                ukv.second.country_id = actor_id;
                ukv.second.lasso_order_id = 0;
            }
        }
        a.treasury += b.treasury;
        a.gdp_billions += b.gdp_billions;
        a.manpower += b.manpower;
        a.res_oil += b.res_oil;
        a.res_steel += b.res_steel;
        a.res_tungsten += b.res_tungsten;
        a.res_uranium += b.res_uranium;
        a.res_food += b.res_food;
        a.res_enriched_uranium += b.res_enriched_uranium;
        a.nukes_tactical += b.nukes_tactical;
        a.nukes_strategic += b.nukes_strategic;

        b.alive = false;
        b.overlord_id = 0;
        end_war_internal(actor_id, target_id);
        b.wars_with.clear();
        recompute_country_aggregates();
        neighbors_dirty = true;
        supply_dirty = true;
        push_event("unification",
                   a.name + " и " + b.name + " объединились в единую державу",
                   a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "lend_lease") {
        if (a.treasury < 250.0) return false;
        a.treasury -= 250.0;
        b.treasury += 250.0;
        b.res_steel += 40.0;
        a.res_steel = std::max(0.0, a.res_steel - 40.0);
        adjust_relations_internal(actor_id, target_id, 12.0);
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
    if (io->second.treasury < 180.0) return false;
    io->second.treasury -= 180.0;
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
        if (nx < 0 || nx >= grid_w || ny < 0 || ny >= grid_h) return false;
        int32_t o = cell_owner[static_cast<size_t>(ny) * grid_w + nx];
        return o == country_id || are_allies(country_id, o);
    };
    return matches(x - 1, y) || matches(x + 1, y) || matches(x, y - 1) || matches(x, y + 1);
}

void PixelWarSim::recompute_supply_encirclements() {
    // Ultra-fast 1/4-res BFS (960x480 -> < 1.2 ms!) affecting ONLY countries currently at war.
    // Peaceful nations remain supplied (zero spurious dirty chunks outside warzones!).
    std::unordered_set<uint16_t> warring_cids;
    for (const auto &ckv : countries) {
        if (ckv.second.alive && !ckv.second.wars_with.empty()) {
            warring_cids.insert(static_cast<uint16_t>(ckv.first));
        }
    }
    if (warring_cids.empty()) return;

    const int step = (grid_w >= 2048) ? 4 : ((grid_w >= 1024) ? 2 : 1);
    const int sw = (grid_w + step - 1) / step;
    const int sh = (grid_h + step - 1) / step;
    std::vector<uint8_t> sup_lo(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0);
    std::vector<uint16_t> own_lo(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0);

    for (int sy = 0; sy < sh; ++sy) {
        int gy = std::min(grid_h - 1, sy * step);
        const size_t grow = static_cast<size_t>(gy) * grid_w;
        const size_t srow = static_cast<size_t>(sy) * sw;
        for (int sx = 0; sx < sw; ++sx) {
            int gx = std::min(grid_w - 1, sx * step);
            uint16_t o = cell_owner[grow + gx];
            own_lo[srow + sx] = warring_cids.count(o) ? o : 0;
        }
    }

    std::queue<uint32_t> q;
    for (const auto &rkv : regions) {
        const auto &r = rkv.second;
        if (r.owner_id <= 0 || !warring_cids.count(static_cast<uint16_t>(r.owner_id))) continue;
        if (!r.is_capital && r.infrastructure < 5) continue;
        int sx = std::clamp(static_cast<int>(r.cx) / step, 0, sw - 1);
        int sy = std::clamp(static_cast<int>(r.cy) / step, 0, sh - 1);
        uint32_t sidx = static_cast<uint32_t>(sy * sw + sx);
        if (own_lo[sidx] == static_cast<uint16_t>(r.owner_id) && !sup_lo[sidx]) {
            sup_lo[sidx] = 1;
            q.push(sidx);
        }
    }

    static constexpr int kDx[4] = {-1, 1, 0, 0};
    static constexpr int kDy[4] = {0, 0, -1, 1};
    while (!q.empty()) {
        uint32_t cur = q.front();
        q.pop();
        uint16_t owner = own_lo[cur];
        int x = static_cast<int>(cur % sw);
        int y = static_cast<int>(cur / sw);
        for (int d = 0; d < 4; ++d) {
            int nx = x + kDx[d];
            int ny = y + kDy[d];
            if (nx < 0 || nx >= sw || ny < 0 || ny >= sh) continue;
            uint32_t nidx = static_cast<uint32_t>(ny * sw + nx);
            if (!sup_lo[nidx] && own_lo[nidx] == owner) {
                sup_lo[nidx] = 1;
                q.push(nidx);
            }
        }
    }

    // Only write back cells owned by warring nations (skipping peaceful cells completely!)
    for (int sy = 0; sy < sh; ++sy) {
        const size_t srow = static_cast<size_t>(sy) * sw;
        for (int sx = 0; sx < sw; ++sx) {
            uint16_t w_own = own_lo[srow + sx];
            if (w_own == 0) continue;
            bool now_sup = (sup_lo[srow + sx] != 0);
            int y0 = sy * step;
            int y1 = std::min(grid_h, y0 + step);
            int x0 = sx * step;
            int x1 = std::min(grid_w, x0 + step);
            for (int gy = y0; gy < y1; ++gy) {
                const size_t grow = static_cast<size_t>(gy) * grid_w;
                for (int gx = x0; gx < x1; ++gx) {
                    size_t idx = grow + gx;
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
    if (sim_tick % 12 != 0) return;

    step_construction_queue();
    step_unit_production_queue();
    step_military_bases_daily();
    step_international_orgs_daily();

    struct CountryEcoAcc {
        int32_t civ = 0, mil = 0, infra = 0, pow = 0, oil = 0, steel = 0, tung = 0, uran = 0, farm = 0;
        int32_t unit_cnt = 0;
        int64_t pop = 0, house = 0, active_army = 0;
        double upkeep = 0.0;
        double oil_upkeep = 0.0;
    };
    std::unordered_map<int32_t, CountryEcoAcc> acc;
    acc.reserve(countries.size());

    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
        auto &a = acc[u.country_id];
        a.unit_cnt++;
        // Units garrisoned inside a Military Base consume 45% less upkeep & 65% less fuel!
        double base_up_m = (u.garrison_base_id > 0) ? 0.55 : 1.0;
        double base_oil_m = (u.garrison_base_id > 0) ? 0.35 : 1.0;
        auto uit = unit_index.find(u.type_id);
        if (uit != unit_index.end()) {
            a.upkeep += unit_catalog[uit->second].daily_upkeep * base_up_m;
            a.oil_upkeep += unit_catalog[uit->second].daily_oil * base_oil_m;
            a.active_army += unit_catalog[uit->second].cost_manpower;
        } else {
            a.upkeep += 3.0 * base_up_m;
            a.oil_upkeep += 0.2 * base_oil_m;
            a.active_army += 10000;
        }
    }

    for (auto &rkv : regions) {
        RegionData &r = rkv.second;
        auto cit = countries.find(r.owner_id);
        if (cit == countries.end() || !cit->second.alive) continue;
        const CountryData &c = cit->second;

        double pop_growth_mod = (c.government == "democracy") ? 1.10 : (c.government == "monarchy" ? 1.08 : 1.0);
        double fill_ratio = static_cast<double>(r.population) / std::max<double>(1.0, static_cast<double>(r.housing_capacity));
        double growth_rate = 0.000045 * pop_growth_mod;
        if (fill_ratio < 0.88) growth_rate *= 1.65;
        else if (fill_ratio > 1.05) growth_rate *= 0.15;
        if (c.res_food < 20.0) growth_rate -= 0.00008;
        int64_t delta_pop = static_cast<int64_t>(std::llround(static_cast<double>(r.population) * growth_rate));
        if (delta_pop == 0 && growth_rate > 0.0 && r.population >= 10000) delta_pop = 11;
        r.population = std::max<int64_t>(500, r.population + delta_pop);

        auto &a = acc[r.owner_id];
        a.civ += r.civ_factories;
        a.mil += r.mil_factories;
        a.infra += r.infrastructure;
        a.pow += r.power_plants;
        a.oil += r.oil_wells;
        a.steel += r.steel_mines;
        a.tung += r.tungsten_mines;
        a.uran += r.uranium_mines;
        a.farm += r.farms;
        a.pop += r.population;
        a.house += r.housing_capacity;
    }

    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        if (!c.alive) continue;

        if (c.war_cooldown_ticks > 0) {
            c.war_cooldown_ticks = std::max(0, c.war_cooldown_ticks - 12);
        }

        // Process ongoing selective population mobilization gradually day by day
        if (c.pending_mobilization > 0) {
            int64_t daily = std::max<int64_t>(1, c.mobilization_daily_rate);
            int64_t step_mp = std::min(c.pending_mobilization, daily);
            c.pending_mobilization -= step_mp;
            c.manpower += step_mp;
            if (c.mobilization_days_left > 0) c.mobilization_days_left--;
            if (c.pending_mobilization == 0) {
                c.mobilization_days_left = 0;
                c.mobilization_daily_rate = 0;
            }
        }

        double eco_mod = 1.0, tax_mod = 1.0, stab_target = 70.0;
        if (c.government == "democracy") { eco_mod = 1.15; stab_target = 80.0; }
        else if (c.government == "authoritarian") { eco_mod = 1.02; stab_target = 68.0; }
        else if (c.government == "communism") { eco_mod = 1.08; tax_mod = 1.12; stab_target = 72.0; }
        else if (c.government == "monarchy") { eco_mod = 1.05; stab_target = 78.0; }
        else if (c.government == "technocracy") { eco_mod = 1.22; stab_target = 76.0; }
        else if (c.government == "theocracy") { eco_mod = 1.04; stab_target = 88.0; }

        const CountryEcoAcc &a = acc[c.id];
        c.total_population = a.pop;
        c.housing_capacity = a.house;

        // Industrial & stability impact of high selective mobilization ratio (> 3%)
        double mob_pct = (static_cast<double>(c.manpower + a.active_army) /
                          std::max<double>(1.0, static_cast<double>(c.total_population))) * 100.0;
        double mob_factory_mult = std::clamp(1.0 - std::max(0.0, (mob_pct - 3.0) * 0.0172), 0.55, 1.0);
        double mob_stab_pen = -std::clamp(std::max(0.0, (mob_pct - 8.0) * 0.85), 0.0, 16.0);

        static constexpr double kTaxIncome[5] = {0.65, 0.85, 1.0, 1.25, 1.50};
        static constexpr double kTaxHap[5] = {10.0, 4.0, 0.0, -7.0, -16.0};
        double diff_mod = c.is_ai ? get_difficulty_ai_mult() : get_difficulty_player_mult();
        eco_mod *= (1.0 + get_tech_bonus(c, "industry_output")) * diff_mod * mob_factory_mult;

        double housing_ratio = static_cast<double>(a.house) / std::max<double>(1.0, static_cast<double>(a.pop));
        double housing_hap = std::clamp((housing_ratio - 0.85) * 40.0, -18.0, 14.0);
        double war_penalty = c.wars_with.empty() ? 0.0 : -6.0;
        double target_hap = std::clamp(68.0 + kTaxHap[std::clamp(c.tax_law, 0, 4)] + housing_hap + war_penalty + mob_stab_pen * 0.5, 10.0, 100.0);
        c.happiness += (target_hap - c.happiness) * 0.05;
        c.stability += ((stab_target + housing_hap * 0.5 + war_penalty + mob_stab_pen) - c.stability) * 0.03;
        c.stability = std::clamp(c.stability, 5.0, 100.0);

        double power_need = static_cast<double>(a.civ + a.mil) * 1.4;
        double power_gen = static_cast<double>(a.pow) * 6.5;
        c.res_power = power_gen - power_need;
        double power_eff = (c.res_power >= 0.0) ? 1.0 : 0.72;

        double sanctions_inc_mult = 1.0;
        double sanctions_pp_mult = 1.0;
        if (c.un_sanctions_days > 0) { sanctions_inc_mult *= 0.78; sanctions_pp_mult *= 0.70; }
        if (c.npt_isolation_days > 0) { sanctions_inc_mult *= 0.70; sanctions_pp_mult *= 0.60; }
        if (c.nato_sanctions_days > 0) { sanctions_inc_mult *= 0.88; }

        double daily_income = (static_cast<double>(a.civ) * 3.8 + static_cast<double>(a.pop) * 0.0000018) *
                              kTaxIncome[std::clamp(c.tax_law, 0, 4)] * tax_mod * eco_mod * power_eff * sanctions_inc_mult;
        int32_t sup_limit = std::clamp(5 + static_cast<int32_t>(std::lround(static_cast<double>(a.mil) * 0.65)) + (a.infra / 16), 6, 65);
        c.cached_mil_factories = a.mil;
        c.cached_supply_limit = sup_limit;
        double eff_upkeep = a.upkeep;
        if (a.unit_cnt > sup_limit) {
            double excess = static_cast<double>(a.unit_cnt - sup_limit) / static_cast<double>(std::max(1, sup_limit));
            eff_upkeep *= (1.0 + excess * 2.5);
        }
        double net_income = daily_income - eff_upkeep;

        if (c.overlord_id > 0 && countries.count(c.overlord_id)) {
            double tribute = std::max(0.0, daily_income * 0.25);
            net_income -= tribute;
            countries[c.overlord_id].treasury += tribute;
            countries[c.overlord_id].res_oil += static_cast<double>(a.oil) * 0.6;
            countries[c.overlord_id].res_steel += static_cast<double>(a.steel) * 0.8;
        }

        c.daily_income = net_income;
        c.treasury = std::max(0.0, c.treasury + net_income);
        double pp_gain = (1.6 + (c.stability / 100.0) * 1.4 +
                          (c.government == "authoritarian" ? 0.5 : (c.government == "theocracy" ? 0.6 : 0.0))) * sanctions_pp_mult;
        c.political_power = std::min(2000.0, c.political_power + pp_gain);
        c.gdp_billions = std::max(0.2, c.gdp_billions + (a.civ * 0.05 * power_eff * mob_factory_mult));
        c.res_oil = std::clamp(c.res_oil + static_cast<double>(a.oil) * 1.6 * eco_mod - a.oil_upkeep, 0.0, 99999.0);
        c.res_steel = std::min(99999.0, c.res_steel + static_cast<double>(a.steel) * 2.0 * eco_mod);
        c.res_tungsten = std::min(99999.0, c.res_tungsten + static_cast<double>(a.tung) * 1.1 * eco_mod);
        c.res_uranium = std::min(99999.0, c.res_uranium + static_cast<double>(a.uran) * 0.85 * eco_mod);
        c.res_food = std::clamp(c.res_food + static_cast<double>(a.farm) * 2.2 - static_cast<double>(a.pop) * 0.00000008, 0.0, 99999.0);

        // Gentle baseline volunteer trickle (1% baseline for AI / idle states); selective mobilization controls 0..25%!
        int64_t base_vol = static_cast<int64_t>(static_cast<double>(c.total_population) * (c.is_ai ? 0.03 : 0.01));
        if (c.manpower < base_vol) {
            c.manpower = std::min(base_vol, c.manpower + std::max<int64_t>(50, (base_vol - c.manpower) / 90));
        }
    }
}

void PixelWarSim::step_research_and_nukes() {
    if (sim_tick % 6 != 0) return;

    std::unordered_map<int32_t, int> silos_by_country;
    for (const auto &rkv : regions) {
        if (rkv.second.nuclear_silos > 0) silos_by_country[rkv.second.owner_id] += rkv.second.nuclear_silos;
    }

    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        if (!c.alive) continue;

        double speed = 1.6 + get_tech_bonus(c, "research_speed");
        if (c.government == "technocracy") speed *= 1.32;
        if (c.government == "democracy") speed *= 1.12;
        if (c.alliance_id > 0 && alliances.count(c.alliance_id) && alliances[c.alliance_id].members.size() > 1) {
            speed *= 1.15;
        }
        speed *= (c.is_ai ? get_difficulty_ai_mult() : get_difficulty_player_mult());

        if (!c.active_research_id.empty() && tech_index.count(c.active_research_id)) {
            const TechDef &td = tech_catalog[tech_index[c.active_research_id]];
            c.research_progress += speed;
            if (c.research_progress >= td.cost) {
                c.completed_techs.push_back(td.id);
                c.active_research_id.clear();
                c.research_progress = 0.0;
                if (!c.is_ai || c.id == human_country_id) {
                    push_event("research", "Исследование завершено: " + td.name,
                               c.cap_x, c.cap_y, c.id);
                }
            }
        }

        if (has_tech(c, "nuc_enrichment") && c.res_uranium >= 1.5 && c.res_power >= -10.0) {
            c.res_uranium -= 0.4;
            c.res_enriched_uranium += 0.35;
        }
        if (has_tech(c, "nuc_warheads") && c.res_enriched_uranium >= 18.0) {
            int silos = silos_by_country[c.id];
            if (has_tech(c, "nuc_icbm") && silos > 0 && c.res_enriched_uranium >= 26.0) {
                c.res_enriched_uranium -= 26.0;
                c.nukes_strategic++;
            } else {
                c.res_enriched_uranium -= 18.0;
                c.nukes_tactical++;
            }
        }
    }
}

void PixelWarSim::step_ai_brains() {
    if (sim_tick % 45 != 0) return;

    std::unordered_map<int32_t, int32_t> target_reg_by_country;
    for (const auto &rkv : regions) {
        int32_t oid = rkv.second.owner_id;
        if (!target_reg_by_country.count(oid) || rkv.second.is_capital) {
            target_reg_by_country[oid] = rkv.first;
        }
    }
    std::unordered_map<int32_t, int> unit_cnt_by_country;
    std::unordered_map<int32_t, double> power_by_country;
    for (const auto &ukv : units) {
        unit_cnt_by_country[ukv.second.country_id]++;
        power_by_country[ukv.second.country_id] += static_cast<double>(ukv.second.attack + ukv.second.defense + ukv.second.breakthrough);
    }

    int total_war_pairs = 0;
    for (const auto &ckv : countries) {
        if (ckv.second.alive) total_war_pairs += static_cast<int>(ckv.second.wars_with.size());
    }
    int active_world_wars = total_war_pairs / 2;
    const int max_world_wars = 6 + difficulty * 2;
    const float sc = grid_scale_factor();

    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        if (!c.alive || !c.is_ai || c.id == human_country_id) continue;

        if (c.active_research_id.empty()) {
            for (const auto &td : tech_catalog) {
                if (has_tech(c, td.id)) continue;
                bool req_ok = true;
                for (const auto &p : td.prereqs) {
                    if (!has_tech(c, p)) { req_ok = false; break; }
                }
                if (!req_ok) continue;
                if (c.ai_archetype == "tech_rusher" || c.ai_archetype == "expansionist" || td.branch != "nuclear" || sim_tick > 600) {
                    cmd_start_research(c.id, String::utf8(td.id.c_str()));
                    break;
                }
            }
        }

        int32_t target_reg = target_reg_by_country.count(c.id) ? target_reg_by_country[c.id] : -1;
        if (target_reg > 0 && c.treasury > 420.0) {
            if (c.housing_capacity < static_cast<int64_t>(static_cast<double>(c.total_population) * 1.15)) {
                cmd_build_in_region(c.id, target_reg, "housing", 1);
            } else if (c.ai_archetype == "defender" && regions[target_reg].bunkers < 3) {
                cmd_build_in_region(c.id, target_reg, "bunker", 1);
            } else if ((sim_tick / 45) % 3 == 0) {
                cmd_build_in_region(c.id, target_reg, "mil_factory", 1);
            } else {
                cmd_build_in_region(c.id, target_reg, "civ_factory", 1);
            }
        }

        int my_units = unit_cnt_by_country[c.id];
        int my_queued = 0;
        for (const auto &ord : unit_production_queue) {
            if (ord.country_id == c.id) my_queued++;
        }
        int sup_lim = compute_country_supply_limit(c.id);
        int max_units = static_cast<int>(5 + (c.gdp_billions / 280.0) * get_difficulty_ai_mult());
        max_units = std::clamp(max_units, 3, std::min(sup_lim, 36));
        if ((my_units + my_queued) < max_units && c.treasury > 520.0 && target_reg > 0) {
            static const char *kAiPool[] = {"infantry", "mbt", "artillery", "ifv", "mlrs", "attack_heli", "fighter", "uav"};
            const char *pick = kAiPool[(sim_tick + c.id) % 8];
            if (cmd_train_unit(c.id, pick, target_reg, "") < 0) {
                cmd_train_unit(c.id, "infantry", target_reg, "");
            }
        }

        if (c.ai_archetype == "friendly_ally" && countries.count(human_country_id)) {
            const auto &hum = countries[human_country_id];
            if (hum.alliance_id > 0 && c.alliance_id == 0 && hum.wars_with.empty() && c.wars_with.empty() &&
                !are_at_war(c.id, human_country_id)) {
                cmd_diplomacy_action(human_country_id, c.id, "invite_alliance", "");
            }
            for (int32_t he : hum.wars_with) {
                if (!are_at_war(c.id, he) && are_allies(c.id, human_country_id) && c.wars_with.size() < 2) {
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

        // Wartime tactical maneuvering + AI peace resolution
        if (!c.wars_with.empty()) {
            int32_t enemy = c.wars_with[0];
            if (!countries.count(enemy) || !countries[enemy].alive) {
                end_war_internal(c.id, enemy);
                continue;
            }
            // Conclude stalled AI-vs-AI wars so the world never locks in eternal war
            if (enemy != human_country_id && c.id != human_country_id) {
                uint64_t started = c.war_started_tick.count(enemy) ? c.war_started_tick[enemy] : 0;
                if (sim_tick > started + 1200 || (unit_cnt_by_country[c.id] == 0 && unit_cnt_by_country[enemy] >= 2)) {
                    end_war_internal(c.id, enemy);
                    active_world_wars = std::max(0, active_world_wars - 1);
                    continue;
                }
            }

            bool has_lasso = false;
            for (const auto &lkv : lasso_orders) {
                if (lkv.second.country_id == c.id && lkv.second.active) { has_lasso = true; break; }
            }
            if (!has_lasso && are_neighbors(c.id, enemy)) {
                // Find a short localized frontline vector into enemy territory (no globe-spanning lines!)
                const auto &ec = countries[enemy];
                float dir_x = ec.cap_x - c.cap_x;
                float dir_y = ec.cap_y - c.cap_y;
                float len = std::max(1.0f, std::sqrt(dir_x * dir_x + dir_y * dir_y));
                float max_reach = std::min(len, 65.0f * sc);
                float mid_x = c.cap_x + (dir_x / len) * (len * 0.5f);
                float mid_y = c.cap_y + (dir_y / len) * (len * 0.5f);
                PackedVector2Array arrow;
                arrow.append(Vector2(std::clamp(mid_x - (dir_x / len) * max_reach * 0.4f, 1.0f, static_cast<float>(grid_w - 2)),
                                     std::clamp(mid_y - (dir_y / len) * max_reach * 0.4f, 1.0f, static_cast<float>(grid_h - 2))));
                arrow.append(Vector2(std::clamp(ec.cap_x, 1.0f, static_cast<float>(grid_w - 2)),
                                     std::clamp(ec.cap_y, 1.0f, static_cast<float>(grid_h - 2))));
                submit_lasso_internal(c.id, arrow, true, false);
            }
        } else if (sim_tick >= 360 && c.war_cooldown_ticks <= 0 && active_world_wars < max_world_wars &&
                   (c.ai_archetype == "expansionist" || (difficulty >= 3 && c.ai_archetype == "bloc_builder")) &&
                   (rng() % 1000) < (3 + difficulty * 2)) {
            // STRICT SANE AI WAR RULES:
            // 1) Must be direct land or maritime strait neighbor (country_neighbors)
            // 2) Max 1 active war per AI country (c.wars_with.empty() verified above)
            // 3) Target must have no active wars & not be allied / NAP / vassal
            // 4) Must hold >= 1.25x military superiority
            auto nit = country_neighbors.find(c.id);
            if (nit == country_neighbors.end() || nit->second.empty()) continue;

            double my_pow = power_by_country[c.id] + std::sqrt(std::max(1.0, c.gdp_billions)) * 2.5;
            int32_t best_t = -1;
            double best_ratio = 1.25;
            for (int32_t nid : nit->second) {
                auto tit = countries.find(nid);
                if (tit == countries.end() || !tit->second.alive) continue;
                const CountryData &tc = tit->second;
                if (are_allies(c.id, nid) || !tc.wars_with.empty() || tc.war_cooldown_ticks > 0) continue;
                if (std::find(c.non_aggression_with.begin(), c.non_aggression_with.end(), nid) != c.non_aggression_with.end()) continue;
                if (tc.overlord_id == c.id || c.overlord_id == nid) continue;
                // Avoid triggering massive alliance wars when picking AI-vs-AI targets on Easy/Normal
                if (difficulty <= 1 && tc.alliance_id > 0 && nid != human_country_id) continue;

                double t_pow = std::max(10.0, power_by_country[nid] + std::sqrt(std::max(1.0, tc.gdp_billions)) * 2.5);
                double ratio = my_pow / t_pow;
                if (ratio > best_ratio) {
                    best_ratio = ratio;
                    best_t = nid;
                }
            }
            if (best_t > 0) {
                bool call_al = (best_t == human_country_id);
                declare_war_internal(c.id, best_t, call_al, "conquest");
                active_world_wars++;
            }
        }
    }
}

void PixelWarSim::step_units_and_combat() {
    flush_nav_grid_updates();
    const float sc = grid_scale_factor();
    const float move_scale = sc * 1.12f; // Realistic division march speed on 3840x1920 grid

    // ==================== STAGE 3: BUILD O(1) SPATIAL HASH GRID FOR ALL ACTIVE UNITS ====================
    const float spatial_cell = std::max(28.0f, 30.0f * sc);
    unit_spatial_grid.reset(grid_w, grid_h, spatial_cell);
    scratch_active_units.clear();
    scratch_warring_units.clear();
    scratch_repath_units.clear();
    if (scratch_active_units.capacity() < units.size()) scratch_active_units.reserve(units.size());
    if (scratch_warring_units.capacity() < units.size()) scratch_warring_units.reserve(units.size());
    auto &active_unit_ids = scratch_active_units;
    auto &warring_unit_ids = scratch_warring_units;
    std::unordered_map<int32_t, int32_t> ucnt_per_country;

    for (auto &ukv : units) {
        UnitData &u = ukv.second;
        ucnt_per_country[u.country_id]++;
        u.in_combat = false;
        if (u.out_of_combat_ticks < 10000) u.out_of_combat_ticks++;
        if (u.fire_cooldown > 0.0f) u.fire_cooldown = std::max(0.0f, u.fire_cooldown - 1.0f);
        if (u.disengage_ticks > 0) u.disengage_ticks--;
        if (u.reroute_cooldown > 0) u.reroute_cooldown--;

        if (u.hp <= 0.0f) continue;
        if (u.garrison_base_id == 0) {
            active_unit_ids.push_back(u.id);
            unit_spatial_grid.insert(u.id, u.x, u.y);
            auto cit = countries.find(u.country_id);
            if (cit != countries.end() && !cit->second.wars_with.empty()) {
                warring_unit_ids.push_back(u.id);
            }
        }
    }

    // Precompute per-country over-supply readiness ceiling
    std::unordered_map<int32_t, float> country_sup_cap;
    for (const auto &ckv : ucnt_per_country) {
        int32_t lim = compute_country_supply_limit(ckv.first);
        float cap_val = 100.0f;
        if (ckv.second > lim) {
            float excess = static_cast<float>(ckv.second - lim) / static_cast<float>(std::max(1, lim));
            cap_val = std::clamp(100.0f - excess * 65.0f, 25.0f, 100.0f);
        }
        auto cit = countries.find(ckv.first);
        if (cit != countries.end() && cit->second.res_oil < 1.0) {
            cap_val = std::min(cap_val, 58.0f);
        }
        country_sup_cap[ckv.first] = cap_val;
    }

    auto get_unit_hardness = [](const std::string &tid) -> float {
        if (tid == "mbt") return 0.94f;
        if (tid == "medium_tank") return 0.84f;
        if (tid == "light_tank") return 0.68f;
        if (tid == "ifv") return 0.58f;
        if (tid == "artillery" || tid == "mlrs" || tid == "motorized") return 0.25f;
        return 0.05f;
    };

    auto is_artillery_type = [](const std::string &tid) -> bool {
        return tid == "artillery" || tid == "mlrs";
    };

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
        if (rid > 0 && regions.count(rid)) {
            const auto &r = regions.at(rid);
            float dx = r.cx - static_cast<float>(ix);
            float dy = r.cy - static_cast<float>(iy);
            if (dx * dx + dy * dy <= (6.5f * sc) * (6.5f * sc)) {
                if (r.is_capital) red += 0.22f;
                else if (r.population >= 500000) red += 0.16f;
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
    struct BattleSummaryCluster {
        float sum_x = 0.0f, sum_y = 0.0f;
        int count = 0;
        int32_t side_a = 0, side_b = 0;
        float power_a = 0.0f, power_b = 0.0f;
        float org_a = 0.0f, org_b = 0.0f;
        int units_a = 0, units_b = 0;
    };
    std::vector<BattleSummaryCluster> war_clusters;
    const float cluster_r2 = (14.0f * sc) * (14.0f * sc);

    auto add_war_summary = [&](float mx, float my, const UnitData &a, const UnitData &b) {
        int32_t s1 = std::min(a.country_id, b.country_id);
        int32_t s2 = std::max(a.country_id, b.country_id);
        BattleSummaryCluster *cl_ptr = nullptr;
        for (auto &cl : war_clusters) {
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
            war_clusters.push_back(nc);
            cl_ptr = &war_clusters.back();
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

    // Per-unit local balance cache (used in Stage 5 to determine ADVANCING_IN_COMBAT push speed!)
    std::unordered_map<uint64_t, float> unit_local_adv;
    unit_local_adv.reserve(warring_unit_ids.size());

    auto mp_for = [&](const UnitData &u, float hp_dmg) -> int64_t {
        int64_t base_mp = 10000;
        auto uit = unit_index.find(u.type_id);
        if (uit != unit_index.end()) base_mp = unit_catalog[uit->second].cost_manpower;
        return static_cast<int64_t>(std::llround(static_cast<double>(hp_dmg / std::max(1.0f, u.max_hp)) * static_cast<double>(base_mp)));
    };

    for (uint64_t uid : warring_unit_ids) {
        auto it_a = units.find(uid);
        if (it_a == units.end() || it_a->second.hp <= 0.0f) continue;
        UnitData &a = it_a->second;

        float eff_range = std::max(5.5f, a.fire_range) * sc;
        float eff_range2 = eff_range * eff_range;

        // 1) Check if current target_unit_id is still alive, enemy, open-map, and in weapon range
        uint64_t chosen_tid = 0;
        if (a.target_unit_id > 0) {
            auto tit = units.find(a.target_unit_id);
            if (tit != units.end() && tit->second.hp > 0.0f && tit->second.garrison_base_id == 0 &&
                are_at_war(a.country_id, tit->second.country_id)) {
                float dx = tit->second.x - a.x;
                float dy = tit->second.y - a.y;
                if (dx * dx + dy * dy <= eff_range2 * 1.12f) {
                    chosen_tid = a.target_unit_id;
                }
            }
        }

        // 2) Scan O(1) 3x3 Spatial Hash Grid for enemies in weapon range + local force balance
        float best_score = -1e18f;
        float local_friendly_pow = (a.attack + a.defense) * std::max(0.2f, a.hp / std::max(1.0f, a.max_hp));
        float local_enemy_pow = 0.0f;
        const float bal_r2 = (14.0f * sc) * (14.0f * sc);

        unit_spatial_grid.query_3x3(a.x, a.y, [&](uint64_t other_id) {
            if (other_id == uid) return;
            auto oit = units.find(other_id);
            if (oit == units.end() || oit->second.hp <= 0.0f || oit->second.garrison_base_id > 0) return;
            const UnitData &b = oit->second;
            float dx = b.x - a.x;
            float dy = b.y - a.y;
            float d2 = dx * dx + dy * dy;

            if (b.country_id == a.country_id || are_allies(a.country_id, b.country_id)) {
                if (d2 <= bal_r2 && b.domain == a.domain && b.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                    local_friendly_pow += (b.attack + b.defense) * std::max(0.2f, b.hp / std::max(1.0f, b.max_hp));
                }
                return;
            }
            if (!are_at_war(a.country_id, b.country_id)) return;
            if (d2 <= bal_r2 && b.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                local_enemy_pow += (b.attack + b.defense) * std::max(0.2f, b.hp / std::max(1.0f, b.max_hp));
            }
            if (d2 > eff_range2) return;
            // Land units cannot shoot high-altitude fighters/bombers unless AA, only ground & helis/low-air
            if (a.domain == 0 && b.domain == 2) return;
            if (a.domain == 2 && b.domain == 0 && d2 > (10.0f * sc) * (10.0f * sc)) return;

            if (chosen_tid == 0) {
                float hard = get_unit_hardness(b.type_id);
                float match_bonus = (a.hard_attack > a.soft_attack) ? (hard * 18.0f) : ((1.0f - hard) * 14.0f);
                float routing_prio = (b.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) ? -10.0f : 6.0f;
                float score = -std::sqrt(d2) + match_bonus + routing_prio;
                if (score > best_score) {
                    best_score = score;
                    chosen_tid = other_id;
                }
            }
        });

        a.target_unit_id = chosen_tid;
        unit_local_adv[uid] = local_friendly_pow / std::max(1.0f, local_enemy_pow);

        if (chosen_tid == 0) continue;

        auto tit = units.find(chosen_tid);
        if (tit == units.end() || tit->second.hp <= 0.0f) {
            a.target_unit_id = 0;
            continue;
        }
        UnitData &tgt = tit->second;

        // Both shooter and target are actively engaged -> reset out-of-combat timer (ZERO combat healing!)
        a.in_combat = true;
        tgt.in_combat = true;
        a.out_of_combat_ticks = 0;
        tgt.out_of_combat_ticks = 0;

        // Rotate shooter facing toward its real enemy target (unless fleeing/disengaging)
        if (a.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
            a.combat_state != static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
            a.facing_angle = std::atan2(tgt.y - a.y, tgt.x - a.x);
        }

        if (a.domain != 1 || tgt.domain != 1) {
            add_war_summary((a.x + tgt.x) * 0.5f, (a.y + tgt.y) * 0.5f, a, tgt);
        }

        // Routing units flee in disorder and cannot deliver organized fire; Disengaging units fire at 50% rate
        if (a.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) continue;
        if (a.fire_cooldown > 0.0f) continue;

        // Compute realistic direct-fire salvo with armor/piercing, bounded cover (-25%..-55%), & non-zero floor!
        int tx_i = std::clamp(static_cast<int>(tgt.x), 0, grid_w - 1);
        int ty_i = std::clamp(static_cast<int>(tgt.y), 0, grid_h - 1);
        size_t tidx = static_cast<size_t>(ty_i) * grid_w + tx_i;

        float hardness = get_unit_hardness(tgt.type_id);
        float eff_atk = a.soft_attack * (1.0f - hardness) + a.hard_attack * hardness;
        float armor_mult = (a.piercing >= tgt.armor)
            ? 1.0f
            : std::clamp(0.45f + 0.55f * (a.piercing / std::max(1.0f, tgt.armor)), 0.45f, 1.0f);
        float cover_mult = get_cover_damage_mult(tidx, tx_i, ty_i, is_artillery_type(a.type_id));
        float sup_m = a.encircled ? 0.44f : (0.52f + 0.48f * (a.supply / 100.0f));
        float hp_m = 0.45f + 0.55f * (a.hp / std::max(1.0f, a.max_hp));
        float diseng_m = (a.combat_state == static_cast<uint8_t>(UnitCombatState::DISENGAGING)) ? 0.55f : 1.0f;

        float raw_dmg = (eff_atk * armor_mult * cover_mult * sup_m * hp_m * diseng_m) /
                        (1.0f + tgt.defense * 0.028f) * (0.28f * std::max(1.5f, a.reload_time));
        // Guaranteed non-zero suppression/shrapnel floor (at least 14% effective damage -> ZERO endless stalemates!)
        float min_floor = std::max(0.85f, eff_atk * 0.14f * 0.22f * std::max(1.0f, a.reload_time * 0.5f));
        float hp_dmg = std::max(min_floor, raw_dmg);

        if (tgt.domain == 1) {
            hp_dmg *= (1.0f + static_cast<float>(get_cell_aa(tidx)) * 0.25f);
        }
        // Pursuit bonus against routing or disengaging enemy!
        if (tgt.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING) ||
            tgt.combat_state == static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
            hp_dmg *= 1.38f;
        }

        float actual_hp_lost = std::min(tgt.hp, hp_dmg);
        tgt.hp -= hp_dmg;
        // Progressive fatigue guarantees even identical armies decisively crack and route/die!
        float org_dmg = hp_dmg * 1.95f + 2.4f + tgt.combat_fatigue * 0.065f;
        tgt.org = std::max(0.0f, tgt.org - org_dmg);
        tgt.combat_fatigue = std::min(100.0f, tgt.combat_fatigue + 2.2f);
        a.combat_fatigue = std::min(100.0f, a.combat_fatigue + 1.0f);

        float moving_reload_pen = (a.combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT)) ? 1.15f : 1.0f;
        a.fire_cooldown = std::max(1.5f, a.reload_time * moving_reload_pen);

        // Record real casualties into War Analyzer!
        int32_t eq_lost = (tgt.type_id != "infantry" && actual_hp_lost > 0.35f)
            ? std::max(1, static_cast<int>(actual_hp_lost * 1.5f)) : 0;
        record_war_casualties(tgt.country_id, a.country_id, mp_for(tgt, actual_hp_lost), eq_lost, tgt.hp <= 0.0f);

        // Emit synchronized FireEvent for direct tracer, muzzle flash, shell arc & spatial audio!
        CombatFireEvent fev;
        fev.shooter_id = a.id;
        fev.target_id = tgt.id;
        fev.weapon_type = a.weapon_type;
        fev.sx = a.x;
        fev.sy = a.y;
        fev.hx = tgt.x;
        fev.hy = tgt.y;
        fev.dmg = actual_hp_lost;
        if (pending_fire_events.size() < 240) pending_fire_events.push_back(fev);
        if (net_fire_events.size() < 160) net_fire_events.push_back(fev);
    }

    // Update lightweight War Analyzer battle summaries (NOT drawn as floating circles on map!)
    std::unordered_map<int32_t, BattleData> next_battles;
    for (const auto &cl : war_clusters) {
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
        next_battles[bd.id] = bd;
    }
    active_battles = std::move(next_battles);

    // Helper: compute a real walkable rear fallback point for ROUTING units (ZERO teleportation!)
    auto find_retreat_point = [&](const UnitData &u) -> Vector2 {
        float best_rx = -1.0f, best_ry = -1.0f;
        float best_d2 = 1e18f;
        // Prefer nearest friendly Military Base or friendly City away from enemy
        for (const auto &bkv : military_bases) {
            const auto &mb = bkv.second;
            if (mb.owner_id != u.country_id || mb.build_days_left > 0) continue;
            float d2 = (mb.x - u.x) * (mb.x - u.x) + (mb.y - u.y) * (mb.y - u.y);
            if (d2 > (10.0f * sc) * (10.0f * sc) && d2 < best_d2) {
                best_d2 = d2; best_rx = mb.x; best_ry = mb.y;
            }
        }
        if (best_rx < 0.0f) {
            auto cit = countries.find(u.country_id);
            if (cit != countries.end()) {
                best_rx = cit->second.cap_x;
                best_ry = cit->second.cap_y;
            } else {
                best_rx = grid_w * 0.5f;
                best_ry = grid_h * 0.5f;
            }
        }
        float rdx = best_rx - u.x;
        float rdy = best_ry - u.y;
        float rlen = std::hypot(rdx, rdy);
        if (rlen < 1.0f) {
            // Already near capital -> step slightly away from target_unit_id if known
            auto tit = units.find(u.target_unit_id);
            if (tit != units.end()) {
                rdx = u.x - tit->second.x;
                rdy = u.y - tit->second.y;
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
    std::unordered_set<uint64_t> destroyed_this_tick;
    for (auto it = units.begin(); it != units.end();) {
        UnitData &u = it->second;

        // Fallout & Encircled attrition
        if (u.garrison_base_id == 0) {
            int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
            int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
            size_t uidx = static_cast<size_t>(uy) * grid_w + ux;
            if (has_cell_fallout(uidx)) u.hp -= 0.65f;
        }

        // Permanent destruction at HP <= 0 (NEVER clamp to 1.0!)
        if (u.hp <= 0.0f) {
            CombatDestroyEvent dev;
            dev.unit_id = u.id;
            dev.country_id = u.country_id;
            dev.type_id = u.type_id;
            dev.x = u.x;
            dev.y = u.y;
            if (pending_destroy_events.size() < 120) pending_destroy_events.push_back(dev);
            if (net_destroy_events.size() < 120) net_destroy_events.push_back(dev);
            destroyed_this_tick.insert(u.id);
            it = units.erase(it);
            continue;
        }

        // Units stored inside a Military Base: zero attrition, fast 3x recovery when not under fire
        if (u.garrison_base_id > 0) {
            auto bit = military_bases.find(u.garrison_base_id);
            if (bit == military_bases.end()) {
                u.garrison_base_id = 0;
            } else {
                u.x = bit->second.x;
                u.y = bit->second.y;
                u.target_x = u.x;
                u.target_y = u.y;
                u.encircled = false;
                u.supply = 100.0f;
                u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                if (u.out_of_combat_ticks >= 12) {
                    u.hp = std::min(u.max_hp, u.hp + 0.55f);
                    u.org = std::min(u.max_org, u.org + 4.0f);
                    u.combat_fatigue = std::max(0.0f, u.combat_fatigue - 4.0f);
                }
                ++it;
                continue;
            }
        }

        // Smooth physical ROUTING when Organization hits 0 (ZERO teleportation!)
        if (u.org <= 0.0f && u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
            u.combat_state = static_cast<uint8_t>(UnitCombatState::ROUTING);
            u.lasso_order_id = 0;
            u.heading_to_base_id = 0;
            Vector2 rpt = find_retreat_point(u);
            if (u.domain == 0) {
                NavClass ncls = get_unit_nav_class(u.type_id);
                LandPathResult lpr = compute_land_path_ex(u.country_id, ncls, u.x, u.y, rpt.x, rpt.y, 12000, 0);
                assign_unit_nav_path(u, lpr.waypoints, lpr.resolved_goal.x, lpr.resolved_goal.y, rpt.x, rpt.y);
            } else {
                assign_unit_nav_path(u, {}, rpt.x, rpt.y, rpt.x, rpt.y);
            }
        }

        // Rally after a routing unit has reached its fallback point AND stayed out of combat for 2 days (24 ticks)
        if (u.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) {
            float d_ret = std::hypot(u.target_x - u.x, u.target_y - u.y);
            if (d_ret <= 3.0f * sc && u.out_of_combat_ticks >= 24) {
                u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                u.org = std::max(u.org, 24.0f);
                u.combat_fatigue = std::max(0.0f, u.combat_fatigue - 25.0f);
            }
        }

        // Supply & Strict Recovery Rule: ZERO HP/Org recovery during combat or within 3 days (36 ticks) of combat!
        int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
        int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
        size_t uidx = static_cast<size_t>(uy) * grid_w + ux;
        float max_sup = country_sup_cap.count(u.country_id) ? country_sup_cap[u.country_id] : 100.0f;

        if (u.domain == 0) {
            bool on_unsupplied = (cell_owner[uidx] == static_cast<uint16_t>(u.country_id) && !is_cell_supplied(uidx));
            u.encircled = on_unsupplied;
            if (u.encircled) {
                u.supply = std::max(0.0f, u.supply - 1.2f);
                if (u.supply < 10.0f) u.hp -= 0.45f;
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
            destroyed_this_tick.insert(u.id);
            it = units.erase(it);
            continue;
        }
        ++it;
    }

    // Clear dead target_unit_id pointers immediately
    if (!destroyed_this_tick.empty()) {
        for (auto &ukv : units) {
            if (destroyed_this_tick.count(ukv.second.target_unit_id) > 0) {
                ukv.second.target_unit_id = 0;
            }
        }
    }

    // ==================== STAGE 4c: TIME-SLICED REPLANNING WITH STRICT NODE BUDGET (ZERO A* SPAM!) ====================
    {
        for (auto &ukv : units) {
            UnitData &u = ukv.second;
            if (u.domain != 0 || u.garrison_base_id > 0 || u.hp <= 0.0f) continue;
            if (u.reroute_cooldown > 0) continue;
            if (u.needs_repath) {
                scratch_repath_units.push_back(u.id);
            } else if (u.path_nav_ver != nav_version &&
                       u.combat_state != static_cast<uint8_t>(UnitCombatState::IDLE) &&
                       ((sim_tick + u.id) % 12 == 0)) {
                // Staggered validation: check LOS once every 12 ticks per unit after diplomacy/map change
                const float nwx = (u.path_wp_idx < u.path_waypoints.size()) ? u.path_waypoints[u.path_wp_idx].x : u.target_x;
                const float nwy = (u.path_wp_idx < u.path_waypoints.size()) ? u.path_waypoints[u.path_wp_idx].y : u.target_y;
                if (std::hypot(nwx - u.x, nwy - u.y) <= 180.0f &&
                    has_clear_land_los(u.country_id, get_unit_nav_class(u.type_id), u.x, u.y, nwx, nwy, false, u.heading_to_base_id)) {
                    u.path_nav_ver = nav_version;
                } else {
                    scratch_repath_units.push_back(u.id);
                }
            }
        }
        if (!scratch_repath_units.empty()) {
            // Prioritize human player units first so player orders react immediately!
            std::stable_partition(scratch_repath_units.begin(), scratch_repath_units.end(), [&](uint64_t uid) {
                auto it = units.find(uid);
                return it != units.end() && it->second.country_id == human_country_id;
            });
            constexpr size_t kMaxRepathsPerTick = 5;
            constexpr int32_t kMaxHumanNodesPerTick = 10000;
            constexpr int32_t kMaxAiNodesPerTick = 2400;
            const size_t total_q = scratch_repath_units.size();
            size_t processed = 0;
            int32_t nodes_spent = 0;

            size_t human_end = 0;
            while (human_end < total_q) {
                auto it = units.find(scratch_repath_units[human_end]);
                if (it == units.end() || it->second.country_id != human_country_id) break;
                human_end++;
            }
            auto run_repath_one = [&](uint64_t uid, bool is_human) {
                auto it = units.find(uid);
                if (it == units.end() || it->second.hp <= 0.0f || it->second.garrison_base_id > 0) return;
                UnitData &u = it->second;
                const NavClass ncls = get_unit_nav_class(u.type_id);
                const int32_t unit_cap = is_human
                    ? std::min(10000, std::max(3000, kMaxHumanNodesPerTick - nodes_spent))
                    : std::min(1800, std::max(600, kMaxAiNodesPerTick - nodes_spent));
                LandPathResult lpr = compute_land_path_ex(u.country_id, ncls, u.x, u.y, u.target_x, u.target_y,
                                                          unit_cap, u.heading_to_base_id);
                nodes_spent += lpr.nodes_expanded;
                u.path_waypoints = std::move(lpr.waypoints);
                u.path_wp_idx = 0;
                u.path_nav_ver = nav_version;
                u.needs_repath = false;
                u.reroute_cooldown = is_human ? 18 : ((lpr.unreachable_clamped || !lpr.reached_goal) ? 64 : 36);
                u.slide_dir = 0;
                u.stuck_ticks = 0;
                u.no_progress_ticks = 0;

                if (lpr.unreachable_clamped) {
                    u.target_x = lpr.resolved_goal.x;
                    u.target_y = lpr.resolved_goal.y;
                    if (std::hypot(u.target_x - u.x, u.target_y - u.y) <= 2.2f * sc) {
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

            for (size_t i = 0; i < human_end && processed < kMaxRepathsPerTick && nodes_spent < kMaxHumanNodesPerTick; ++i) {
                run_repath_one(scratch_repath_units[i], true);
                processed++;
            }
            const size_t ai_cnt = total_q - human_end;
            if (ai_cnt > 0 && processed < kMaxRepathsPerTick && nodes_spent < kMaxAiNodesPerTick) {
                size_t start_ai = repath_rr_cursor % ai_cnt;
                size_t ai_done = 0;
                for (size_t k = 0; k < ai_cnt && processed < kMaxRepathsPerTick && nodes_spent < kMaxAiNodesPerTick; ++k) {
                    size_t idx = human_end + ((start_ai + k) % ai_cnt);
                    run_repath_one(scratch_repath_units[idx], false);
                    processed++;
                    ai_done++;
                }
                repath_rr_cursor = static_cast<uint32_t>((start_ai + ai_done) % ai_cnt);
            }
        }
    }

    // ==================== STAGE 5: NON-BLOCKING GOAL-DOMINANT MOVEMENT & OBSTACLE AVOIDANCE ====================
    const float arrive_stop_r = 0.75f * sc;
    const float arrive_slow_r = 2.80f * sc;
    const float hold_wake_r = 2.40f * sc;
    const float steer_sep_rad = 1.55f * sc;
    const float steer_sep_rad2 = steer_sep_rad * steer_sep_rad;

    // Build tight L1-friendly flat spatial grid for Stage 5 steering (ZERO unordered_map::find in neighbor loops!)
    const float sep_cell_sz = std::max(10.0f, 6.0f * sc);
    unit_spatial_grid.reset_fast(grid_w, grid_h, sep_cell_sz);
    for (const auto &ukv : units) {
        const UnitData &lu = ukv.second;
        if (lu.garrison_base_id == 0 && lu.hp > 0.0f && lu.domain == 0) {
            unit_spatial_grid.insert_fast({lu.id, lu.x, lu.y, lu.country_id, lu.facing_angle,
                                           static_cast<uint8_t>(lu.domain), lu.combat_state});
        }
    }

    for (auto &ukv : units) {
        UnitData &u = ukv.second;
        if (u.garrison_base_id > 0 || u.hp <= 0.0f) continue;

        // Auto-dock into Military Base when marching to garrison!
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
                        u.x = bit->second.x;
                        u.y = bit->second.y;
                        u.target_x = u.x;
                        u.target_y = u.y;
                        u.lasso_order_id = 0;
                        u.path_waypoints.clear();
                        u.path_wp_idx = 0;
                        continue;
                    } else {
                        u.heading_to_base_id = 0;
                    }
                }
            }
        }

        // Follow smoothed waypoints in O(1) via path_wp_idx (NEVER cuts blind corners into walls!)
        const NavClass u_ncls = (u.domain == 0) ? get_unit_nav_class(u.type_id) : NavClass::INFANTRY;
        float steer_tx = u.target_x;
        float steer_ty = u.target_y;
        while (u.path_wp_idx < u.path_waypoints.size()) {
            const Vector2 &wp = u.path_waypoints[u.path_wp_idx];
            const float wdx = wp.x - u.x;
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
                u.last_wp_dist = std::hypot(ntx - u.x, nty - u.y);
            } else {
                steer_tx = wp.x;
                steer_ty = wp.y;
                break;
            }
        }
        const bool on_final_leg = (u.path_wp_idx >= u.path_waypoints.size());

        // Autonomous tactical combat AI: idle warring ground divisions intercept nearby enemies ONLY if reachable by clear land!
        float dx = steer_tx - u.x;
        float dy = steer_ty - u.y;
        float dist = std::hypot(dx, dy);
        if (u.domain == 0 && u.lasso_order_id == 0 && u.heading_to_base_id == 0 &&
            u.disengage_ticks == 0 && u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
            !is_artillery_type(u.type_id) && on_final_leg && dist <= 2.4f * sc &&
            u.org > 25.0f && (sim_tick % 6 == 0)) {
            auto cit_u = countries.find(u.country_id);
            if (cit_u != countries.end() && !cit_u->second.wars_with.empty()) {
                float best_e_d2 = (22.0f * sc) * (22.0f * sc);
                float e_tx = -1.0f, e_ty = -1.0f;
                unit_spatial_grid.query_3x3(u.x, u.y, [&](uint64_t euid) {
                    auto eit = units.find(euid);
                    if (eit == units.end() || eit->second.domain != 0 || eit->second.garrison_base_id > 0) return;
                    if (!are_at_war(u.country_id, eit->second.country_id)) return;
                    float edx = eit->second.x - u.x;
                    float edy = eit->second.y - u.y;
                    float ed2 = edx * edx + edy * edy;
                    if (ed2 < best_e_d2) {
                        size_t eidx = static_cast<size_t>(std::clamp(static_cast<int>(eit->second.y), 0, grid_h - 1)) * static_cast<size_t>(grid_w) +
                                      static_cast<size_t>(std::clamp(static_cast<int>(eit->second.x), 0, grid_w - 1));
                        if (can_land_unit_enter_country(u.country_id, static_cast<int32_t>(cell_owner[eidx])) &&
                            has_clear_land_los(u.country_id, u_ncls, u.x, u.y, eit->second.x, eit->second.y, false, 0)) {
                            best_e_d2 = ed2;
                            e_tx = eit->second.x;
                            e_ty = eit->second.y;
                        }
                    }
                });
                if (e_tx >= 0.0f) {
                    u.target_x = e_tx;
                    u.target_y = e_ty;
                    steer_tx = e_tx;
                    steer_ty = e_ty;
                    dx = steer_tx - u.x;
                    dy = steer_ty - u.y;
                    dist = std::hypot(dx, dy);
                    u.last_wp_dist = dist;
                }
            }
        }

        // Determine non-blocking combat movement state, arrival hysteresis & speed multiplier!
        float combat_speed_mult = 1.0f;
        bool wants_move = false;
        if (!on_final_leg) {
            wants_move = (dist > 0.25f);
        } else if (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE)) {
            wants_move = (dist > hold_wake_r); // Calm hold hysteresis prevents post-arrival jitter!
        } else {
            wants_move = (dist > arrive_stop_r);
        }

        if (u.combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING)) {
            combat_speed_mult = 1.12f; // Fleeing in disorder to fallback point
        } else if (u.disengage_ticks > 0) {
            u.combat_state = wants_move ? static_cast<uint8_t>(UnitCombatState::DISENGAGING)
                                        : static_cast<uint8_t>(UnitCombatState::IDLE);
            combat_speed_mult = 0.85f; // Player RMB overrides combat lock cleanly!
        } else if (u.in_combat && u.domain == 0) {
            // Artillery & MLRS hold their second-line standoff range while shelling!
            if (is_artillery_type(u.type_id) && u.target_unit_id > 0) {
                auto tit = units.find(u.target_unit_id);
                if (tit != units.end()) {
                    float d_tgt = std::hypot(tit->second.x - u.x, tit->second.y - u.y);
                    if (d_tgt <= u.fire_range * sc * 0.82f) {
                        u.combat_state = static_cast<uint8_t>(UnitCombatState::HOLDING_COMBAT);
                        wants_move = false;
                    }
                }
            }
            if (wants_move) {
                u.combat_state = static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT);
                float adv_ratio = unit_local_adv.count(u.id) ? unit_local_adv[u.id] : 1.0f;
                float tgt_org_r = 1.0f;
                if (u.target_unit_id > 0 && units.count(u.target_unit_id)) {
                    const UnitData &tgt = units.at(u.target_unit_id);
                    tgt_org_r = tgt.org / std::max(1.0f, tgt.max_org);
                }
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
            }
            // Smooth arrival deceleration inside arrive_slow_r on final leg (zero overshoot / orbiting!)
            float arrive_mult = 1.0f;
            if (on_final_leg && dist < arrive_slow_r &&
                u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING)) {
                arrive_mult = std::clamp(dist / arrive_slow_r, 0.32f, 1.0f);
            }

            float step = u.speed * 0.27f * move_scale * ter_mult * combat_speed_mult * arrive_mult *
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
            float nx = std::clamp(u.x + steer_dx * step_d, 1.0f, static_cast<float>(grid_w - 2));
            float ny = std::clamp(u.y + steer_dy * step_d, 1.0f, static_cast<float>(grid_h - 2));
            int inx = std::clamp(static_cast<int>(std::round(nx)), 0, grid_w - 1);
            int iny = std::clamp(static_cast<int>(std::round(ny)), 0, grid_h - 1);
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
                if (nter == 0) {
                    u.x = nx;
                    u.y = ny;
                }
            } else {
                // Verify both midpoint & endpoint so fast armor NEVER tunnels over a 1px water/border barrier!
                auto can_step_to = [&](float tx_s, float ty_s) -> bool {
                    int ex = std::clamp(static_cast<int>(std::round(tx_s)), 0, grid_w - 1);
                    int ey = std::clamp(static_cast<int>(std::round(ty_s)), 0, grid_h - 1);
                    if (!is_land_cell_steppable_ex(u.country_id, u_ncls, ex, ey, u.heading_to_base_id)) return false;
                    if (step_d > 1.25f) {
                        int mx = std::clamp(static_cast<int>(std::round((u.x + tx_s) * 0.5f)), 0, grid_w - 1);
                        int my = std::clamp(static_cast<int>(std::round((u.y + ty_s) * 0.5f)), 0, grid_h - 1);
                        if (!is_land_cell_steppable_ex(u.country_id, u_ncls, mx, my, u.heading_to_base_id)) return false;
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
                    float gnx = std::clamp(u.x + goal_dx * step_d, 1.0f, static_cast<float>(grid_w - 2));
                    float gny = std::clamp(u.y + goal_dy * step_d, 1.0f, static_cast<float>(grid_h - 2));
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
                            float px_p = std::clamp(u.x + std::cos(ang_p) * step_d, 1.0f, static_cast<float>(grid_w - 2));
                            float py_p = std::clamp(u.y + std::sin(ang_p) * step_d, 1.0f, static_cast<float>(grid_h - 2));
                            float px_m = std::clamp(u.x + std::cos(ang_m) * step_d, 1.0f, static_cast<float>(grid_w - 2));
                            float py_m = std::clamp(u.y + std::sin(ang_m) * step_d, 1.0f, static_cast<float>(grid_h - 2));
                            bool ok_p = can_step_to(px_p, py_p);
                            bool ok_m = can_step_to(px_m, py_m);
                            if (ok_p && !ok_m) u.slide_dir = 1;
                            else if (ok_m && !ok_p) u.slide_dir = -1;
                            else {
                                float dp = (px_p - u.target_x) * (px_p - u.target_x) + (py_p - u.target_y) * (py_p - u.target_y);
                                float dm = (px_m - u.target_x) * (px_m - u.target_x) + (py_m - u.target_y) * (py_m - u.target_y);
                                u.slide_dir = (dp <= dm) ? 1 : -1;
                            }
                        }
                        const float sgn = static_cast<float>(u.slide_dir);
                        static constexpr float kSameDeg[4] = {30.0f, 58.0f, 86.0f, 114.0f};
                        static constexpr float kOppDeg[3]  = {-45.0f, -82.0f, -114.0f};
                        for (int k = 0; k < 4 && !moved_ok; ++k) {
                            float ang = g_ang + sgn * kSameDeg[k] * (3.14159265f / 180.0f);
                            float sx_p = std::clamp(u.x + std::cos(ang) * step_d, 1.0f, static_cast<float>(grid_w - 2));
                            float sy_p = std::clamp(u.y + std::sin(ang) * step_d, 1.0f, static_cast<float>(grid_h - 2));
                            if (can_step_to(sx_p, sy_p)) {
                                u.x = sx_p;
                                u.y = sy_p;
                                moved_ok = true;
                            }
                        }
                        for (int k = 0; k < 3 && !moved_ok; ++k) {
                            float ang = g_ang + sgn * kOppDeg[k] * (3.14159265f / 180.0f);
                            float sx_p = std::clamp(u.x + std::cos(ang) * step_d, 1.0f, static_cast<float>(grid_w - 2));
                            float sy_p = std::clamp(u.y + std::sin(ang) * step_d, 1.0f, static_cast<float>(grid_h - 2));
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
                const float new_wp_dist = std::hypot(steer_tx - u.x, steer_ty - u.y);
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
                        // Already settled right at a crowded border/coast -> calm hold instead of pressing wall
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

    // ==================== STAGE 6: LIGHT DAMPED COLLISION CLEANUP (ZERO HASH LOOKUPS, ZERO JITTER!) ====================
    unit_spatial_grid.reset_fast(grid_w, grid_h, sep_cell_sz);
    for (const auto &ukv : units) {
        const UnitData &lu = ukv.second;
        if (lu.garrison_base_id == 0 && lu.hp > 0.0f && lu.domain == 0) {
            unit_spatial_grid.insert_fast({lu.id, lu.x, lu.y, lu.country_id, lu.facing_angle,
                                           static_cast<uint8_t>(lu.domain), lu.combat_state});
        }
    }
    const float post_sep_rad = 1.45f * sc;
    const float post_sep_rad2 = post_sep_rad * post_sep_rad;
    scratch_sep_pushes.clear();
    if (scratch_sep_pushes.capacity() < units.size() / 2) scratch_sep_pushes.reserve(units.size() / 2);

    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
        if (u.garrison_base_id > 0 || u.hp <= 0.0f || u.domain != 0) continue;
        const bool u_idle = (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE));
        float px = 0.0f, py = 0.0f;
        int ncnt = 0;

        unit_spatial_grid.query_3x3_fast(u.x, u.y, [&](const SpatialUnitEntry &v) {
            if (v.id == u.id) return;
            const bool v_idle = (v.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE));
            // Settled IDLE friendly units NEVER push each other (even infantry vs tanks -> 0 post-arrival jitter!)
            if (u.country_id == v.country_id && u_idle && v_idle) {
                return;
            }
            if (u.country_id == v.country_id && !u_idle) {
                return;
            }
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
                scratch_sep_pushes.emplace_back(u.id, Vector2((px / plen) * clamp_len, (py / plen) * clamp_len));
            }
        }
    }

    for (const auto &sp : scratch_sep_pushes) {
        auto it = units.find(sp.first);
        if (it == units.end()) continue;
        UnitData &u = it->second;
        float nx = std::clamp(u.x + sp.second.x, 1.0f, static_cast<float>(grid_w - 2));
        float ny = std::clamp(u.y + sp.second.y, 1.0f, static_cast<float>(grid_h - 2));
        // Keep IDLE units inside their calm hold_wake_r when merely yielding to a friendly passerby
        if (u.combat_state == static_cast<uint8_t>(UnitCombatState::IDLE) && !u.in_combat) {
            if (std::hypot(nx - u.target_x, ny - u.target_y) > hold_wake_r * 0.85f) {
                continue;
            }
        }
        if (is_land_cell_steppable_ex(u.country_id, get_unit_nav_class(u.type_id),
                                      static_cast<int32_t>(std::round(nx)),
                                      static_cast<int32_t>(std::round(ny)), u.heading_to_base_id)) {
            u.x = nx;
            u.y = ny;
        }
    }
}

void PixelWarSim::step_lasso_capture() {
    bool any_flipped = false;
    bool human_captured_this_tick = false;
    float human_cap_x = 0.0f;
    float human_cap_y = 0.0f;

    const float sc = grid_scale_factor();
    const float land_atk_r2 = (12.0f * sc) * (12.0f * sc);
    const float cas_air_r2 = (18.0f * sc) * (18.0f * sc);
    const float enemy_block_r2 = (7.5f * sc) * (7.5f * sc);
    const float battle_block_r2 = (9.0f * sc) * (9.0f * sc);
    const float city_r2 = (5.0f * sc) * (5.0f * sc);
    const float garrison_r2 = (7.5f * sc) * (7.5f * sc);
    const float beach_r2 = (8.0f * sc) * (8.0f * sc);

    auto flip_border_cell = [&](uint32_t idx, int32_t cid, uint16_t old_owner, float fx, float fy) {
        cell_owner[idx] = static_cast<uint16_t>(cid);
        active_captures.erase(idx);
        any_flipped = true;

        // Record original pre-war owner for exact restoration on white_peace / make_colony / regime_reparations
        for (auto &wkv : active_wars) {
            WarRecord &wr = wkv.second;
            if (!wr.active) continue;
            bool has_c = false, has_o = false;
            for (const auto &p : wr.attackers) { if (p.country_id == cid) has_c = true; if (p.country_id == static_cast<int32_t>(old_owner)) has_o = true; }
            for (const auto &p : wr.defenders) { if (p.country_id == cid) has_c = true; if (p.country_id == static_cast<int32_t>(old_owner)) has_o = true; }
            if (has_c && has_o) {
                if (wr.cell_orig_owner.find(idx) == wr.cell_orig_owner.end()) {
                    wr.cell_orig_owner[idx] = old_owner;
                }
                break;
            }
        }

        if (countries.count(old_owner) && countries[old_owner].current_cells > 0) {
            countries[old_owner].current_cells--;
        }
        if (countries.count(cid)) {
            countries[cid].current_cells++;
        }
        if (cid == human_country_id) {
            human_captured_this_tick = true;
            human_cap_x = fx;
            human_cap_y = fy;
        }

        // O(1) incremental neighbor graph update (avoids full 7.37M-pixel rescan!)
        int ix = static_cast<int>(idx % grid_w);
        int iy = static_cast<int>(idx / grid_w);
        static constexpr int kNx[4] = {-1, 1, 0, 0};
        static constexpr int kNy[4] = {0, 0, -1, 1};
        for (int nd = 0; nd < 4; ++nd) {
            int nx = ix + kNx[nd], ny = iy + kNy[nd];
            if (nx >= 0 && nx < grid_w && ny >= 0 && ny < grid_h) {
                uint16_t nb = cell_owner[static_cast<size_t>(ny) * grid_w + nx];
                if (nb > 0 && nb != static_cast<uint16_t>(cid)) {
                    country_neighbors[cid].insert(nb);
                    country_neighbors[nb].insert(cid);
                }
            }
        }

        uint16_t rid = cell_region[idx];
        // Check enemy capital occupation directly
        if (countries.count(old_owner)) {
            auto &ec = countries[old_owner];
            float capdx = ec.cap_x - fx;
            float capdy = ec.cap_y - fy;
            if (capdx * capdx + capdy * capdy <= city_r2) {
                if (ec.capital_occupied_by != cid) {
                    ec.capital_occupied_by = cid;
                    std::string cap_msg = (cid == human_country_id)
                        ? ("Наши войска заняли столицу " + ec.capital_name + " (" + ec.name + ")")
                        : ((old_owner == human_country_id)
                            ? ("Противник (" + countries[cid].name + ") занял нашу столицу " + ec.capital_name)
                            : (countries[cid].name + ": занята столица " + ec.capital_name + " (" + ec.name + ")"));
                    push_event("capture", cap_msg, ec.cap_x, ec.cap_y, cid, old_owner);
                    int32_t cap_rid = static_cast<int32_t>(rid);
                    if (cap_rid <= 0 || !regions.count(cap_rid)) {
                        for (const auto &rkv : regions) {
                            if (rkv.second.core_owner_id == static_cast<int32_t>(old_owner) && rkv.second.is_capital) {
                                cap_rid = rkv.first;
                                break;
                            }
                        }
                    }
                    if (cap_rid > 0) record_war_city_capture(cid, old_owner, cap_rid);
                }
            }
        }

        if (rid > 0 && regions.count(rid)) {
            RegionData &reg = regions[rid];
            if (reg.owner_id != cid) {
                float cdx = reg.cx - fx;
                float cdy = reg.cy - fy;
                if (cdx * cdx + cdy * cdy <= city_r2) {
                    int32_t prev_own = reg.owner_id;
                    bool was_cap = reg.is_capital;
                    reg.owner_id = cid;
                    if (was_cap && countries.count(prev_own)) {
                        countries[prev_own].capital_occupied_by = cid;
                    }
                    recompute_country_aggregates();
                    std::string city_msg = (cid == human_country_id)
                        ? ("Наши войска заняли город " + reg.city_name)
                        : ((prev_own == human_country_id)
                            ? ("Противник (" + countries[cid].name + ") занял город " + reg.city_name)
                            : (countries[cid].name + ": занят город " + reg.city_name));
                    push_event("capture", city_msg, reg.cx, reg.cy, cid, prev_own);
                    record_war_city_capture(cid, prev_own, static_cast<int32_t>(rid));
                }
            }
        }
    };

    // Build O(1) spatial hash of all warring units ONCE for ultra-fast frontline lookup!
    const float front_cell = std::max(24.0f, 28.0f * sc);
    unit_spatial_grid.reset(grid_w, grid_h, front_cell);
    for (const auto &ukv : units) {
        auto cit = countries.find(ukv.second.country_id);
        if (cit != countries.end() && !cit->second.wars_with.empty()) {
            unit_spatial_grid.insert(ukv.first, ukv.second.x, ukv.second.y);
        }
    }

    auto apply_frontline_progress = [&](uint32_t idx, int32_t cid) {
        uint16_t enemy_id = cell_owner[idx];
        if (enemy_id == 0 || enemy_id == static_cast<uint16_t>(cid) || !are_at_war(cid, enemy_id)) return;

        int ix = static_cast<int>(idx % grid_w);
        int iy = static_cast<int>(idx / grid_w);
        float fx = static_cast<float>(ix);
        float fy = static_cast<float>(iy);

        // 1 & 2. SINGLE O(1) 3x3 SPATIAL QUERY — NO battle_block_r2 freeze!
        // Only combat-capable enemy defenders (Org > 5, HP > 10%, NOT ROUTING) right on the tile resist capture;
        // ADVANCING_IN_COMBAT divisions actively push & capture sectors in real time!
        double local_atk = 0.0;
        double local_def_units = 0.0;
        int32_t atk_divs_counted = 0;
        bool has_artillery_support = false;
        double cas_mult = 1.0;
        const float tight_def_r2 = (3.8f * sc) * (3.8f * sc);

        unit_spatial_grid.query_3x3(fx, fy, [&](uint64_t uid) {
            auto uit = units.find(uid);
            if (uit == units.end()) return;
            const UnitData &u = uit->second;
            if (u.garrison_base_id > 0 || u.hp <= 0.0f) return;
            float dx = u.x - fx;
            float dy = u.y - fy;
            float d2 = dx * dx + dy * dy;

            if (u.country_id == static_cast<int32_t>(enemy_id) && u.domain == 0) {
                bool combat_capable = (u.org > 5.0f && u.hp > u.max_hp * 0.10f &&
                                       u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING));
                if (combat_capable && d2 <= tight_def_r2) {
                    local_def_units += (static_cast<double>(u.defense) + static_cast<double>(u.attack) * 0.5) *
                                       (static_cast<double>(u.org) / std::max(1.0, static_cast<double>(u.max_org)));
                }
            } else if (u.country_id == cid) {
                if (u.domain == 0) {
                    bool can_capture = (u.org > 5.0f &&
                                        u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
                                        u.combat_state != static_cast<uint8_t>(UnitCombatState::DISENGAGING));
                    if (can_capture && d2 <= land_atk_r2) {
                        if (u.type_id == "artillery" || u.type_id == "mlrs") has_artillery_support = true;
                        if (atk_divs_counted < 4) {
                            atk_divs_counted++;
                            double sup_m = u.encircled ? 0.40 : (0.48 + 0.52 * static_cast<double>(u.supply) / 100.0);
                            double dist_m = 1.0 - 0.40 * std::sqrt(d2 / land_atk_r2);
                            double cbt_m = u.in_combat ? 0.65 : 1.0;
                            local_atk += (static_cast<double>(u.breakthrough) * 0.80 + static_cast<double>(u.attack) * 0.50) * sup_m * dist_m * cbt_m;
                        }
                    }
                } else if (u.domain == 1 && d2 <= cas_air_r2) {
                    cas_mult = std::min(1.45, cas_mult + 0.15);
                }
            }
        });

        // If enemy holds strong combat-capable defense right on this cell, hold until weakened/overwhelmed;
        // overwhelming local attacker (> 1.45x defender) still pushes capture steadily!
        if (atk_divs_counted == 0 || local_atk <= 0.1) return;
        local_atk *= cas_mult;
        if (local_def_units > 0.1) {
            if (local_atk < local_def_units * 1.35) return;
            local_atk *= 0.42; // Gradual contested push
        }

        // 4. Hardened Terrain, Rivers/Coast, Bunkers, and Major City / Capital Garrison Resistance
        double def_res = 1.0 + static_cast<double>(get_cell_bunker(idx)) * 0.80;
        uint8_t ter = cell_terrain[idx];
        if (ter == 3) def_res *= 2.75;            // Mountains strongly slow advance
        else if (ter == 2 || ter == 6) def_res *= 1.55; // Forests / Taiga
        // River / coastal crossing penalty
        if ((ix > 0 && cell_terrain[idx - 1] == 0) ||
            (ix + 1 < grid_w && cell_terrain[idx + 1] == 0) ||
            (iy > 0 && cell_terrain[idx - grid_w] == 0) ||
            (iy + 1 < grid_h && cell_terrain[idx + grid_w] == 0)) {
            def_res *= 1.55;
        }
        // Fortified city / capital garrison resistance (requires siege, artillery or encirclement!)
        uint16_t rid = cell_region[idx];
        bool is_urban = false;
        if (rid > 0 && regions.count(rid)) {
            const auto &reg = regions.at(rid);
            float cdx = reg.cx - fx;
            float cdy = reg.cy - fy;
            if (cdx * cdx + cdy * cdy <= garrison_r2) {
                is_urban = true;
                if (reg.is_capital) def_res *= 3.80;
                else if (reg.population >= 500000) def_res *= 2.70;
                else def_res *= 2.10;
            }
        }
        if (has_artillery_support && (is_urban || get_cell_bunker(idx) > 0)) {
            local_atk *= 1.35; // Artillery/MLRS siege breakthrough bonus!
        }
        if (!is_cell_supplied(idx)) {
            def_res *= 0.42; // Encircled cities & pockets collapse rapidly!
        }

        // Organic frontline micro-variance (eliminates geometric circles!)
        double organic_var = 0.72 + 0.56 * static_cast<double>(hash2d(ix, iy, cid * 17 + static_cast<int>(enemy_id)));

        // Responsive real-time capture pace:
        // - Undefended open field under advancing troops: ~12 in-game hours (~6 ticks -> ~42/tick)
        // - Fortified cities, bunkers, mountains & contested sectors: 2.5..5 in-game days (~6..11/tick)
        double raw_delta = (local_atk / std::max(1.0, def_res)) * 0.42 * organic_var;
        double max_cap = (def_res <= 1.25 && local_def_units < 0.1) ? 44.0 : 18.0;
        double delta_cap = std::clamp(raw_delta, 2.5, max_cap);

        auto &ac = active_captures[idx];
        if (ac.capturer != static_cast<uint16_t>(cid)) {
            ac.capturer = static_cast<uint16_t>(cid);
            ac.progress = static_cast<uint8_t>(std::min(255.0, delta_cap));
        } else {
            int next_val = static_cast<int>(ac.progress) + static_cast<int>(std::lround(delta_cap));
            if (next_val >= 255) {
                flip_border_cell(idx, cid, enemy_id, fx, fy);
            } else {
                ac.progress = static_cast<uint8_t>(next_val);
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

        std::vector<UnitData *> attackers;
        for (auto &ukv : units) {
            if (ukv.second.country_id == cid && ukv.second.domain != 2) {
                if (ukv.second.lasso_order_id == order.id) attackers.push_back(&ukv.second);
            }
        }
        if (attackers.empty()) {
            // NEVER hijack player's manually redirected armies — cancel abandoned human lasso cleanly!
            if (cid == human_country_id) {
                lit = lasso_orders.erase(lit);
                continue;
            }
            for (auto &ukv : units) {
                if (ukv.second.country_id == cid && ukv.second.domain != 2 && ukv.second.lasso_order_id == 0) {
                    ukv.second.lasso_order_id = order.id;
                    attackers.push_back(&ukv.second);
                    if (attackers.size() >= 4) break;
                }
            }
        }

        std::vector<uint32_t> remaining;
        remaining.reserve(order.target_cells.size());
        std::vector<uint32_t> frontier;

        for (uint32_t idx : order.target_cells) {
            uint16_t cur_owner = cell_owner[idx];
            if (cur_owner == 0 || cur_owner == static_cast<uint16_t>(cid) || are_allies(cid, cur_owner)) {
                continue;
            }
            if (!are_at_war(cid, cur_owner)) continue;
            remaining.push_back(idx);
            if (is_border_cell_adjacent_to(idx, cid)) {
                frontier.push_back(idx);
            }
        }

        order.target_cells = std::move(remaining);
        if (order.target_cells.empty() || order.active_ticks > 9600) {
            for (auto *u : attackers) u->lasso_order_id = 0;
            lit = lasso_orders.erase(lit);
            continue;
        }

        // Strict amphibious beachhead fallback ONLY when no land border exists and land division is on the coast
        if (frontier.empty() && !attackers.empty()) {
            for (uint32_t idx : order.target_cells) {
                float cx = static_cast<float>(idx % grid_w);
                float cy = static_cast<float>(idx / grid_w);
                for (auto *u : attackers) {
                    if (u->domain != 0) continue;
                    float dx = u->x - cx;
                    float dy = u->y - cy;
                    if (dx * dx + dy * dy <= beach_r2) {
                        frontier.push_back(idx);
                        break;
                    }
                }
                if (frontier.size() >= 4) break;
            }
        }

        // Smart persistent nearest-sector assignment: divisions ALWAYS advance along frontier (even while fighting!)
        if (!frontier.empty() && (sim_tick % 6 == 0)) {
            const size_t f_stride = std::max<size_t>(1, frontier.size() / 96);
            for (UnitData *u : attackers) {
                if (u->combat_state == static_cast<uint8_t>(UnitCombatState::ROUTING) || u->disengage_ticks > 0) continue;
                int tx_cur = std::clamp(static_cast<int>(u->target_x), 0, grid_w - 1);
                int ty_cur = std::clamp(static_cast<int>(u->target_y), 0, grid_h - 1);
                uint16_t cur_tgt_own = cell_owner[static_cast<size_t>(ty_cur) * grid_w + tx_cur];
                float dist_tgt = std::hypot(u->target_x - u->x, u->target_y - u->y);

                // First priority: engage nearby enemy ground division blocking our lasso advance!
                float best_ed2 = (26.0f * sc) * (26.0f * sc);
                float enemy_tx = -1.0f, enemy_ty = -1.0f;
                unit_spatial_grid.query_3x3(u->x, u->y, [&](uint64_t euid) {
                    auto eit = units.find(euid);
                    if (eit == units.end() || eit->second.domain != 0 || eit->second.garrison_base_id > 0) return;
                    if (!are_at_war(cid, eit->second.country_id)) return;
                    float edx = eit->second.x - u->x;
                    float edy = eit->second.y - u->y;
                    float ed2 = edx * edx + edy * edy;
                    if (ed2 < best_ed2) {
                        best_ed2 = ed2;
                        enemy_tx = eit->second.x;
                        enemy_ty = eit->second.y;
                    }
                });
                if (enemy_tx >= 0.0f) {
                    const float prev_tx = u->target_x, prev_ty = u->target_y;
                    u->target_x = enemy_tx;
                    u->target_y = enemy_ty;
                    if (u->domain == 0 && u->reroute_cooldown == 0 &&
                        std::hypot(enemy_tx - prev_tx, enemy_ty - prev_ty) > 6.0f &&
                        !has_clear_land_los(cid, get_unit_nav_class(u->type_id), u->x, u->y, enemy_tx, enemy_ty, false, 0)) {
                        u->needs_repath = true;
                    }
                    continue;
                }

                // Keep current enemy border target if still valid and reasonably close (no ping-ponging!)
                bool cur_still_enemy = (cur_tgt_own > 0 && cur_tgt_own != static_cast<uint16_t>(cid) &&
                                        are_at_war(cid, cur_tgt_own) &&
                                        is_border_cell_adjacent_to(static_cast<uint32_t>(ty_cur * grid_w + tx_cur), cid));
                if (cur_still_enemy && dist_tgt < 22.0f * sc) {
                    continue;
                }

                // Assign nearest uncaptured frontier pixel to THIS specific division!
                float best_d2 = 1e18f;
                uint32_t best_fidx = frontier[0];
                for (size_t fi = 0; fi < frontier.size(); fi += f_stride) {
                    uint32_t fidx = frontier[fi];
                    float fx = static_cast<float>(fidx % grid_w);
                    float fy = static_cast<float>(fidx / grid_w);
                    float ddx = fx - u->x;
                    float ddy = fy - u->y;
                    float d2 = ddx * ddx + ddy * ddy;
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        best_fidx = fidx;
                    }
                }
                const float prev_fx = u->target_x, prev_fy = u->target_y;
                u->target_x = static_cast<float>(best_fidx % grid_w);
                u->target_y = static_cast<float>(best_fidx / grid_w);
                if (u->domain == 0 && u->reroute_cooldown == 0 &&
                    std::hypot(u->target_x - prev_fx, u->target_y - prev_fy) > 6.0f &&
                    !has_clear_land_los(cid, get_unit_nav_class(u->type_id), u->x, u->y, u->target_x, u->target_y, false, 0)) {
                    u->needs_repath = true;
                }
            }
        }

        const size_t max_front_per_tick = 320;
        const size_t stride = (frontier.size() > max_front_per_tick) ? (frontier.size() / max_front_per_tick) : 1;
        const size_t start_off = static_cast<size_t>(sim_tick % stride);

        for (size_t fi = start_off; fi < frontier.size(); fi += stride) {
            apply_frontline_progress(frontier[fi], cid);
        }
        ++lit;
    }

    // Part B: Autonomous real-time frontline & footprint occupation for ALL non-lasso warring ground divisions!
    {
        std::unordered_map<int32_t, std::vector<UnitData *>> free_war_divs;
        for (auto &ukv : units) {
            UnitData &u = ukv.second;
            if (u.domain == 0 && u.lasso_order_id == 0 && u.garrison_base_id == 0 &&
                u.org > 5.0f && u.combat_state != static_cast<uint8_t>(UnitCombatState::ROUTING) &&
                u.combat_state != static_cast<uint8_t>(UnitCombatState::DISENGAGING)) {
                auto cit = countries.find(u.country_id);
                if (cit != countries.end() && !cit->second.wars_with.empty()) {
                    free_war_divs[u.country_id].push_back(&u);
                }
            }
        }
        const int rad_i = std::clamp(static_cast<int>(std::round(4.5f * sc)), 3, 10);
        for (auto &kv : free_war_divs) {
            int32_t cid = kv.first;
            for (UnitData *u : kv.second) {
                int ux = std::clamp(static_cast<int>(u->x), 0, grid_w - 1);
                int uy = std::clamp(static_cast<int>(u->y), 0, grid_h - 1);
                int touched = 0;
                for (int dy = -rad_i; dy <= rad_i; ++dy) {
                    int ny = uy + dy;
                    if (ny < 0 || ny >= grid_h) continue;
                    for (int dx = -rad_i; dx <= rad_i; ++dx) {
                        int nx = ux + dx;
                        if (nx < 0 || nx >= grid_w) continue;
                        int d2i = dx * dx + dy * dy;
                        if (d2i > rad_i * rad_i) continue;
                        uint32_t idx = static_cast<uint32_t>(ny * grid_w + nx);
                        uint16_t own = cell_owner[idx];
                        // Capture both 4-connected frontline cells AND the immediate footprint under advancing tracks (d <= 2 px)!
                        if (own > 0 && own != static_cast<uint16_t>(cid) &&
                            are_at_war(cid, own) && (d2i <= 5 || is_border_cell_adjacent_to(idx, cid))) {
                            apply_frontline_progress(idx, cid);
                            if (++touched >= 12) break;
                        }
                    }
                    if (touched >= 12) break;
                }
            }
        }
    }

    if (human_captured_this_tick) {
        push_event("sector_capture", "", human_cap_x, human_cap_y, human_country_id);
    }
    if (any_flipped) {
        supply_dirty = true;
    }
}

void PixelWarSim::step_fallout_and_colonies() {
    if (sim_tick % 10 == 0 && !active_fallout.empty()) {
        for (auto it = active_fallout.begin(); it != active_fallout.end();) {
            if (it->second <= 1) {
                uint32_t idx = it->first;
                if (idx < cell_flags.size()) {
                    set_cell_fallout(idx, false);
                    mark_cell_dirty(idx);
                }
                it = active_fallout.erase(it);
            } else {
                it->second--;
                ++it;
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

void PixelWarSim::step_tick() {
    if (!initialized) return;
    sim_tick++;
    // Deterministic 8-Stage Fixed-Tick Pipeline:
    // 1. Calendar, Economy, Production & AI Orders
    step_calendar();
    step_economy_and_demographics();
    step_research_and_nukes();
    step_ai_brains();
    // 2. Staggered physical spawn release from cities & military bases (spiral free tiles)
    step_spawn_release_queue();
    // 3..7. Spatial Hash Grid -> Direct Unit-vs-Unit Fire -> Deaths/Routing -> Non-blocking Movement -> Damped Separation -> Border Slide
    step_units_and_combat();
    // 8. Real-time frontline tile capture (dirty_rect updates) & capitulations
    step_lasso_capture();
    step_capitulations();
    step_fallout_and_colonies();

    if (supply_dirty && sim_tick % 72 == 0) {
        recompute_supply_encirclements();
        supply_dirty = false;
    }
    if (neighbors_dirty) {
        rebuild_country_neighbors();
    }
}

// ======================= CHUNKED & FULL GPU RENDER EXPORTS =======================

Rect2i PixelWarSim::get_chunk_rect(int32_t cx, int32_t cy) const {
    cx = std::clamp(cx, 0, CHUNK_COLS - 1);
    cy = std::clamp(cy, 0, CHUNK_ROWS - 1);
    int32_t x0 = chunk_x0(cx);
    int32_t y0 = chunk_y0(cy);
    return Rect2i(x0, y0, chunk_x1(cx) - x0, chunk_y1(cy) - y0);
}

PackedInt32Array PixelWarSim::pop_dirty_chunks() {
    PackedInt32Array out;
    uint32_t mask = dirty_chunk_mask;
    dirty_chunk_mask = 0u;
    map_dirty = false;
    if (mask == 0u) return out;
    for (int32_t i = 0; i < CHUNK_COLS * CHUNK_ROWS; ++i) {
        if ((mask & (1u << static_cast<uint32_t>(i))) != 0u) {
            out.append(i);
        }
    }
    return out;
}

PackedInt32Array PixelWarSim::pop_dirty_region_chunks() {
    PackedInt32Array out;
    uint32_t mask = dirty_region_chunk_mask;
    dirty_region_chunk_mask = 0u;
    regions_dirty = false;
    if (mask == 0u) return out;
    for (int32_t i = 0; i < CHUNK_COLS * CHUNK_ROWS; ++i) {
        if ((mask & (1u << static_cast<uint32_t>(i))) != 0u) {
            out.append(i);
        }
    }
    return out;
}

PackedByteArray PixelWarSim::get_ownership_chunk_rgba8(int32_t cx, int32_t cy) const {
    cx = std::clamp(cx, 0, CHUNK_COLS - 1);
    cy = std::clamp(cy, 0, CHUNK_ROWS - 1);
    const int32_t x0 = chunk_x0(cx);
    const int32_t x1 = chunk_x1(cx);
    const int32_t y0 = chunk_y0(cy);
    const int32_t y1 = chunk_y1(cy);
    const int32_t tw = (x1 - x0) + 2; // 1px apron on every side for seamless 4-neighbor borders!
    const int32_t th = (y1 - y0) + 2;

    PackedByteArray out;
    out.resize(static_cast<int64_t>(tw) * static_cast<int64_t>(th) * 4);
    uint8_t *p = out.ptrw();
    const bool has_caps = !active_captures.empty();

    for (int32_t ty = 0; ty < th; ++ty) {
        int32_t gy = std::clamp(y0 + ty - 1, 0, grid_h - 1);
        const size_t grow = static_cast<size_t>(gy) * static_cast<size_t>(grid_w);
        size_t o = static_cast<size_t>(ty) * static_cast<size_t>(tw) * 4;
        for (int32_t tx = 0; tx < tw; ++tx) {
            int32_t gx = std::clamp(x0 + tx - 1, 0, grid_w - 1);
            size_t idx = grow + static_cast<size_t>(gx);
            uint16_t cid = cell_owner[idx];
            uint8_t cf = cell_flags[idx];
            uint8_t sflags = 0;
            if ((cf & 0x07u) != 0u) sflags |= 1u;
            if ((cf & 0x38u) != 0u) sflags |= 2u;
            if ((cf & 0x80u) != 0u) sflags |= 4u;
            if (cid > 0 && (cf & 0x40u) == 0u) sflags |= 8u;

            uint8_t cap = 0;
            if (has_caps) {
                auto it = active_captures.find(static_cast<uint32_t>(idx));
                if (it != active_captures.end()) cap = it->second.progress;
            }
            p[o + 0] = static_cast<uint8_t>(cid & 0xFFu);
            p[o + 1] = static_cast<uint8_t>((cid >> 8) & 0xFFu);
            p[o + 2] = cap;
            p[o + 3] = sflags;
            o += 4;
        }
    }
    return out;
}

PackedByteArray PixelWarSim::get_regions_chunk_rg8(int32_t cx, int32_t cy) const {
    cx = std::clamp(cx, 0, CHUNK_COLS - 1);
    cy = std::clamp(cy, 0, CHUNK_ROWS - 1);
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
            int32_t gx = std::clamp(x0 + tx - 1, 0, grid_w - 1);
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
    const bool has_caps = !active_captures.empty();
    for (size_t i = 0; i < total; ++i) {
        uint16_t cid = cell_owner[i];
        uint8_t cf = cell_flags[i];
        uint8_t flags = 0;
        if ((cf & 0x07u) != 0u) flags |= 1u;
        if ((cf & 0x38u) != 0u) flags |= 2u;
        if ((cf & 0x80u) != 0u) flags |= 4u;
        if (cid > 0 && (cf & 0x40u) == 0u) flags |= 8u;
        uint8_t cap = 0;
        if (has_caps) {
            auto it = active_captures.find(static_cast<uint32_t>(i));
            if (it != active_captures.end()) cap = it->second.progress;
        }
        size_t o = i * 4;
        p[o + 0] = static_cast<uint8_t>(cid & 0xFFu);
        p[o + 1] = static_cast<uint8_t>((cid >> 8) & 0xFFu);
        p[o + 2] = cap;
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
    if (x < 0 || x >= grid_w || y < 0 || y >= grid_h) return 0;
    return static_cast<int32_t>(cell_owner[static_cast<size_t>(y) * grid_w + x]);
}

int32_t PixelWarSim::get_region_at_cell(int32_t x, int32_t y) const {
    if (x < 0 || x >= grid_w || y < 0 || y >= grid_h) return 0;
    return static_cast<int32_t>(cell_region[static_cast<size_t>(y) * grid_w + x]);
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
    d["unit_prod_cap"] = std::clamp(std::max(3, mil_total / 2 + 2), 3, 18);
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
    int64_t al_days = 0;
    if (countries.count(human_country_id) && c.alliance_id > 0 &&
        c.alliance_id == countries.at(human_country_id).alliance_id) {
        uint64_t jt = std::max(c.alliance_joined_tick, countries.at(human_country_id).alliance_joined_tick);
        al_days = static_cast<int64_t>((sim_tick >= jt ? (sim_tick - jt) : 0) / 12);
    }
    d["alliance_days_with_player"] = al_days;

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
    for (const auto &ukv : units) ucnt[ukv.second.country_id]++;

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
        d["war_count"] = static_cast<int32_t>(c.wars_with.size());
        d["unit_count"] = ucnt.count(c.id) ? ucnt.at(c.id) : 0;
        d["cap_x"] = c.cap_x;
        d["cap_y"] = c.cap_y;
        d["label_x"] = c.label_x;
        d["label_y"] = c.label_y;
        d["label_span"] = c.label_span;
        d["area_px"] = static_cast<int64_t>(c.area_px);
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
    for (const auto &td : tech_catalog) {
        Dictionary d;
        bool done = has_tech(c, td.id);
        bool unlockable = !done;
        Array prs;
        for (const auto &p : td.prereqs) {
            prs.append(String::utf8(p.c_str()));
            if (!has_tech(c, p)) unlockable = false;
        }
        d["id"] = String::utf8(td.id.c_str());
        d["name"] = String::utf8(td.name.c_str());
        d["branch"] = String::utf8(td.branch.c_str());
        d["tier"] = td.tier;
        d["cost"] = td.cost;
        d["desc"] = String::utf8(td.desc.c_str());
        d["prereqs"] = prs;
        d["completed"] = done;
        d["active"] = (c.active_research_id == td.id);
        d["progress"] = (c.active_research_id == td.id) ? c.research_progress : (done ? td.cost : 0.0);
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
    for (const auto &ukv : units) {
        const auto &u = ukv.second;
        Dictionary d;
        d["id"] = static_cast<int64_t>(u.id);
        d["country_id"] = u.country_id;
        d["type"] = String::utf8(u.type_id.c_str());
        d["model"] = String::utf8(u.model_name.c_str());
        d["domain"] = u.domain;
        d["x"] = u.x;
        d["y"] = u.y;
        d["tx"] = u.target_x;
        d["ty"] = u.target_y;
        d["hp"] = u.hp;
        d["max_hp"] = u.max_hp;
        d["org"] = u.org;
        d["max_org"] = u.max_org;
        d["supply"] = u.supply;
        d["in_combat"] = u.in_combat;
        d["encircled"] = u.encircled;
        d["lasso_order_id"] = u.lasso_order_id;
        d["garrison_base_id"] = u.garrison_base_id;
        d["heading_to_base_id"] = u.heading_to_base_id;
        d["target_unit_id"] = static_cast<int64_t>(u.target_unit_id);
        d["combat_state"] = static_cast<int32_t>(u.combat_state);
        d["facing_angle"] = u.facing_angle;
        d["weapon_type"] = static_cast<int32_t>(u.weapon_type);
        d["fire_range"] = u.fire_range;
        d["combat_fatigue"] = u.combat_fatigue;
        arr.append(d);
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
    for (const auto &ukv : units) {
        if (ukv.second.garrison_base_id == base_id && ukv.second.hp > 0.0f) cnt++;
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
                for (auto &ukv : units) {
                    if (ukv.second.heading_to_base_id == mb.id) ukv.second.heading_to_base_id = 0;
                }
                if (mb.owner_id == human_country_id) {
                    push_event("capture", "Потеряна военная база: " + mb.name, mb.x, mb.y, cur_own, mb.owner_id);
                }
                int32_t pad_b = std::max(4, static_cast<int32_t>(std::ceil(3.5f * grid_scale_factor())));
                int32_t old_bx = bx, old_by = by;
                bit = military_bases.erase(bit);
                mark_nav_rect_dirty_pixels(old_bx - pad_b, old_by - pad_b, old_bx + pad_b, old_by + pad_b);
                invalidate_nav_diplomacy();
                continue;
            }
        }

        if (mb.build_days_left > 0) {
            mb.build_days_left--;
            if (mb.build_days_left == 0) {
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
        for (const auto &wkv : active_wars) {
            const WarRecord &wr = wkv.second;
            if (!wr.active || wr.attackers.empty() || wr.defenders.empty()) continue;
            int32_t atk0 = wr.attackers[0].country_id;
            int32_t def0 = wr.defenders[0].country_id;
            if (countries.count(atk0) && countries.count(def0) &&
                countries[atk0].nato_sanctions_days > 0 && countries[def0].alive &&
                countries[def0].alliance_id == 0) {
                countries[def0].treasury += 320.0;
                countries[def0].res_steel += 90.0;
                countries[def0].lend_lease_received_count++;
                if (atk0 == human_country_id || def0 == human_country_id) {
                    push_event("diplomacy",
                               "Пакет ленд-лиза НАТО доставлен в " + countries[def0].name + " (+320 казны, +90 стали)",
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
    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
        auto &st = ustats[u.country_id];
        st.divisions++;
        st.supply_sum += static_cast<double>(u.supply);
        auto uit = unit_index.find(u.type_id);
        st.front_mp += (uit != unit_index.end()) ? unit_catalog[uit->second].cost_manpower : 10000;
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
    auto cit = countries.find(cid);
    if (cit == countries.end()) return 100.0;
    const CountryData &c = cit->second;
    if (!c.alive || c.current_cells == 0) return 100.0;

    double lost_cells_pct = (c.starting_cells > 0)
        ? std::clamp(100.0 * (1.0 - static_cast<double>(c.current_cells) / static_cast<double>(c.starting_cells)), 0.0, 100.0)
        : 0.0;

    int32_t total_core_regs = 0;
    int32_t lost_core_regs = 0;
    bool capital_reg_lost = (c.capital_occupied_by > 0);
    for (const auto &rkv : regions) {
        const RegionData &r = rkv.second;
        if (r.core_owner_id == cid) {
            total_core_regs++;
            if (r.owner_id != cid) {
                lost_core_regs++;
                if (r.is_capital) capital_reg_lost = true;
            }
        }
    }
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
                    mark_cell_dirty(idx, false);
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
                mark_cell_dirty(static_cast<uint32_t>(idx), false);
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
    for (auto &ukv : units) {
        UnitData &u = ukv.second;
        if (u.country_id != a && u.country_id != b) continue;
        if (u.garrison_base_id > 0) continue;
        u.in_combat = false;
        u.lasso_order_id = 0;
        if (u.domain != 0) continue;
        int ix = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
        int iy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
        uint16_t tile_own = cell_owner[static_cast<size_t>(iy) * grid_w + ix];
        if (tile_own > 0 && !can_land_unit_enter_country(u.country_id, static_cast<int32_t>(tile_own))) {
            Vector2 safe = find_nearest_allowed_land_cell(u.country_id, u.x, u.y, 180.0f);
            if (safe.x >= 0.0f) {
                u.x = safe.x;
                u.y = safe.y;
            } else if (countries.count(u.country_id)) {
                u.x = countries[u.country_id].cap_x;
                u.y = countries[u.country_id].cap_y;
            }
            u.target_x = u.x;
            u.target_y = u.y;
            u.path_waypoints.clear();
        }
    }
}

void PixelWarSim::step_capitulations() {
    std::vector<std::tuple<int32_t, int32_t, int32_t>> triggered; // (winner_id, loser_id, war_id)

    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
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
                if (eid == human_country_id) sc_val += 2;
                if (sc_val > best_sc) { best_sc = sc_val; winner_id = eid; }
            }
        }
        // If human is warring against this capitulating country and took part, let human preside over the peace treaty!
        if (winner_id != human_country_id && are_at_war(human_country_id, c.id)) {
            if (enemy_score[human_country_id] > 0 || enemy_score[winner_id] <= 2) {
                winner_id = human_country_id;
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

        if (winner_id == human_country_id) {
            // Freeze active captures & battles against defeated country while human chooses Peace Treaty terms!
            for (auto it = active_captures.begin(); it != active_captures.end();) {
                uint32_t idx = it->first;
                if (idx < cell_owner.size() && (cell_owner[idx] == static_cast<uint16_t>(loser_id) || it->second.capturer == static_cast<uint16_t>(loser_id))) {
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
            if (loser_id == human_country_id) ai_treaty = "keep_occupied";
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
    for (const auto &ukv : units) {
        if (ukv.second.country_id == loser_id) l_units++;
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
    bool can_impose = forced || (cap_pct >= 70.0) || (!ib->second.alive);
    if (!can_impose && ttype != "white_peace") {
        res["message"] = String::utf8("Для навязывания условий мира требуется перевес не менее 70% или капитуляция врага.");
        return res;
    }
    if (!can_impose && ttype == "white_peace" && ib->second.is_ai) {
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
            for (auto uit = units.begin(); uit != units.end();) {
                if (uit->second.country_id == target_id) uit = units.erase(uit);
                else ++uit;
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
                mark_cell_dirty(static_cast<uint32_t>(idx), false);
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
        for (auto uit = units.begin(); uit != units.end();) {
            if (uit->second.country_id == target_id) uit = units.erase(uit);
            else ++uit;
        }
        a.treasury += std::max(0.0, b.treasury * 0.5);
        a.res_steel += b.res_steel * 0.5;
        a.res_oil += b.res_oil * 0.5;
        b.treasury = 0.0;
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
        double rep = std::max(0.0, b.treasury * 0.35) + 150.0;
        double paid = std::min(b.treasury, rep);
        b.treasury = std::max(0.0, b.treasury - paid);
        a.treasury += std::max(150.0, paid);

        // Transfer up to 25% (max 6) units as war reparations
        std::vector<uint64_t> cand_units;
        for (const auto &ukv : units) {
            if (ukv.second.country_id == target_id && ukv.second.garrison_base_id == 0) {
                cand_units.push_back(ukv.first);
            }
        }
        std::sort(cand_units.begin(), cand_units.end(), [&](uint64_t u1, uint64_t u2) {
            return units[u1].attack > units[u2].attack;
        });
        int32_t take_u = std::min<int32_t>(6, static_cast<int32_t>(cand_units.size()) / 4);
        for (int32_t i = 0; i < take_u; ++i) {
            UnitData &u = units[cand_units[i]];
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
        if (rel) it = active_captures.erase(it);
        else ++it;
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
    recompute_country_aggregates();
    rebuild_country_neighbors();
    recompute_supply_encirclements();
    mark_all_chunks_dirty(true);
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
        for (const auto &ukv : units) {
            if (ukv.second.country_id == owner.id) {
                ucnt[ukv.second.type_id]++;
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

Dictionary PixelWarSim::evaluate_territory_deal(const Dictionary &deal) const {
    Dictionary out;
    out["valid"] = false;
    out["accepted"] = false;
    out["balance_pct"] = 50.0;

    int32_t proposer_id = int32_t(deal.get("proposer_id", 0));
    int32_t target_id = int32_t(deal.get("target_id", 0));
    auto ia = countries.find(proposer_id);
    auto ib = countries.find(target_id);
    if (ia == countries.end() || ib == countries.end() || proposer_id == target_id || !ia->second.alive || !ib->second.alive) {
        out["summary"] = String::utf8("Выберите действующее государство для переговоров.");
        return out;
    }
    const CountryData &a = ia->second;
    const CountryData &b = ib->second;

    if (are_at_war(proposer_id, target_id)) {
        out["summary"] = String::utf8("Во время войны обмен землями недоступен — используйте Мирный договор.");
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

    auto eval_land = [&](int32_t owner_cid, const Array &reg_arr, const Array &poly_arr,
                         int32_t &out_cells, Array &out_names, bool &out_has_cap) -> double {
        double val = 0.0;
        out_cells = 0;
        out_has_cap = false;
        std::unordered_set<int32_t> reg_set;
        for (int i = 0; i < reg_arr.size(); ++i) {
            int32_t rid = int32_t(reg_arr[i]);
            auto rit = regions.find(rid);
            if (rit == regions.end() || rit->second.owner_id != owner_cid) continue;
            if (!reg_set.insert(rid).second) continue;
            const RegionData &r = rit->second;
            if (r.is_capital) out_has_cap = true;
            double rval = 140.0 + static_cast<double>(r.population) / 28000.0
                        + static_cast<double>(r.civ_factories + r.mil_factories) * 85.0
                        + static_cast<double>(r.oil_wells + r.steel_mines + r.tungsten_mines + r.uranium_mines) * 60.0
                        + (r.is_capital ? 3500.0 : 0.0);
            val += rval;
            out_names.append(String::utf8((r.name + " (г. " + r.city_name + ")").c_str()));
        }
        if (!reg_set.empty()) {
            for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
                if (cell_owner[idx] == static_cast<uint16_t>(owner_cid) && reg_set.count(static_cast<int32_t>(cell_region[idx]))) {
                    out_cells++;
                }
            }
        }
        auto polys = extract_polygons(poly_arr);
        const float sc = grid_scale_factor();
        const double px_val = 1.65 / std::max(0.5, static_cast<double>(sc * sc));
        std::unordered_set<uint32_t> extra_cells;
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
            int32_t poly_px = 0;
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    uint32_t idx = static_cast<uint32_t>(y) * static_cast<uint32_t>(grid_w) + static_cast<uint32_t>(x);
                    if (cell_owner[idx] != static_cast<uint16_t>(owner_cid)) continue;
                    if (reg_set.count(static_cast<int32_t>(cell_region[idx]))) continue;
                    if (point_in_polygon(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, vx, vy)) {
                        if (extra_cells.insert(idx).second) {
                            poly_px++;
                        }
                    }
                }
            }
            if (poly_px > 0) {
                out_cells += poly_px;
                val += static_cast<double>(poly_px) * px_val;
                // Check if any city center lies inside this lasso polygon
                for (const auto &rkv : regions) {
                    const RegionData &r = rkv.second;
                    if (r.owner_id != owner_cid || reg_set.count(r.id)) continue;
                    if (point_in_polygon(r.cx, r.cy, vx, vy)) {
                        if (r.is_capital) out_has_cap = true;
                        val += 120.0 + static_cast<double>(r.population) / 32000.0 + (r.is_capital ? 3500.0 : 0.0);
                    }
                }
            }
        }
        return val;
    };

    int32_t give_cells = 0, take_cells = 0;
    Array give_reg_names, take_reg_names;
    bool give_has_cap = false, take_has_cap = false;

    double give_land_val = eval_land(proposer_id, deal.get("give_regions", Array()), deal.get("give_polygons", Array()), give_cells, give_reg_names, give_has_cap);
    double take_land_val = eval_land(target_id, deal.get("take_regions", Array()), deal.get("take_polygons", Array()), take_cells, take_reg_names, take_has_cap);

    double give_money = std::clamp(double(deal.get("give_money", 0.0)), 0.0, std::max(0.0, a.treasury));
    double take_money = std::clamp(double(deal.get("take_money", 0.0)), 0.0, std::max(0.0, b.treasury));

    auto eval_units = [&](int32_t owner_cid, const Dictionary &udict) -> double {
        double uv = 0.0;
        std::unordered_map<std::string, int32_t> avail;
        for (const auto &ukv : units) {
            if (ukv.second.country_id == owner_cid) avail[ukv.second.type_id]++;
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
                tv += 260.0 + tech_catalog[tech_index.at(tid)].cost * 1.4;
            }
        }
        return tv;
    };
    double give_techs_val = eval_techs(a, b, deal.get("give_techs", Array()));
    double take_techs_val = eval_techs(b, a, deal.get("take_techs", Array()));

    double offer_val = give_land_val + give_money + give_units_val + give_techs_val;
    double request_val = take_land_val + take_money + take_units_val + take_techs_val;

    double rel = get_relations_internal(proposer_id, target_id);
    double rel_mult = 1.05;
    if (are_allies(proposer_id, target_id) || b.overlord_id == proposer_id) rel_mult = 0.90;
    else if (rel >= 35.0) rel_mult = 0.96;
    else if (rel <= -25.0) rel_mult = 1.22;
    double required_offer = request_val * rel_mult;

    bool accepted = false;
    std::string summary;
    if (offer_val < 1.0 && request_val < 1.0) {
        summary = "Выберите территории на карте, сумму, технику или технологии для обмена.";
    } else if (take_has_cap) {
        summary = b.name + " категорически откажется передавать свою столицу мирным путём.";
    } else if (take_cells > 0 && static_cast<uint32_t>(take_cells) >= b.current_cells) {
        summary = b.name + " не согласится отдать всю свою территорию целиком.";
    } else if (give_cells > 0 && static_cast<uint32_t>(give_cells) >= a.current_cells) {
        summary = "Нельзя отдать всю собственную территорию.";
    } else if (request_val < 1.0 && offer_val >= 1.0) {
        accepted = true;
        summary = b.name + " с готовностью примет безвозмездную передачу.";
    } else if (offer_val >= required_offer * 0.96) {
        accepted = true;
        summary = (offer_val >= required_offer * 1.15)
            ? (b.name + " считает сделку очень выгодной и подпишет договор.")
            : (b.name + " считает условия равноценными и готова подписать сделку.");
    } else {
        double deficit = std::round(required_offer - offer_val);
        summary = b.name + " откажется: не хватает ценности предложения (дефицит ~" + std::to_string(static_cast<int>(deficit)) + ").";
    }

    double bal_pct = 50.0;
    if (offer_val + required_offer > 1.0) {
        bal_pct = std::clamp(100.0 * offer_val / (offer_val + required_offer), 0.0, 100.0);
    }

    out["valid"] = (offer_val >= 1.0 || request_val >= 1.0) && !take_has_cap &&
                   !(give_cells > 0 && static_cast<uint32_t>(give_cells) >= a.current_cells);
    out["accepted"] = accepted;
    out["offer_value"] = std::round(offer_val);
    out["request_value"] = std::round(request_val);
    out["required_offer"] = std::round(required_offer);
    out["balance_pct"] = std::round(bal_pct);
    out["give_cells"] = give_cells;
    out["take_cells"] = take_cells;
    out["give_region_names"] = give_reg_names;
    out["take_region_names"] = take_reg_names;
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
            for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
                if (cell_owner[idx] == static_cast<uint16_t>(from_cid) && reg_set.count(static_cast<int32_t>(cell_region[idx]))) {
                    cell_owner[idx] = static_cast<uint16_t>(to_cid);
                    mark_cell_dirty(static_cast<uint32_t>(idx), false);
                }
            }
        }
        auto polys = extract_polygons(poly_arr);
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
                        mark_cell_dirty(idx, false);
                    }
                }
            }
            // Align region centers that fell inside the transferred polygon
            for (auto &rkv : regions) {
                RegionData &reg = rkv.second;
                if (reg.owner_id != from_cid) continue;
                int rx = std::clamp(static_cast<int>(reg.cx), 0, grid_w - 1);
                int ry = std::clamp(static_cast<int>(reg.cy), 0, grid_h - 1);
                if (cell_owner[static_cast<size_t>(ry) * grid_w + rx] == static_cast<uint16_t>(to_cid)) {
                    reg.owner_id = to_cid;
                    reg.core_owner_id = to_cid;
                    reg.is_capital = false;
                }
            }
        }
    };

    // 1. Atomic Land Transfers
    transfer_land(proposer_id, target_id, deal.get("give_regions", Array()), deal.get("give_polygons", Array()));
    transfer_land(target_id, proposer_id, deal.get("take_regions", Array()), deal.get("take_polygons", Array()));

    // 2. Money Transfers
    double give_money = std::clamp(double(deal.get("give_money", 0.0)), 0.0, std::max(0.0, a.treasury));
    double take_money = std::clamp(double(deal.get("take_money", 0.0)), 0.0, std::max(0.0, b.treasury));
    a.treasury = std::max(0.0, a.treasury - give_money) + take_money;
    b.treasury = std::max(0.0, b.treasury - take_money) + give_money;

    // 3. Military Equipment Transfers
    auto transfer_units = [&](int32_t from_cid, int32_t to_cid, const Dictionary &udict) {
        const CountryData &recv = countries[to_cid];
        Array keys = udict.keys();
        for (int i = 0; i < keys.size(); ++i) {
            std::string tid = String(keys[i]).utf8().get_data();
            int32_t need = int32_t(udict[keys[i]]);
            if (need <= 0) continue;
            for (auto &ukv : units) {
                if (need <= 0) break;
                UnitData &u = ukv.second;
                if (u.country_id == from_cid && u.type_id == tid) {
                    u.country_id = to_cid;
                    u.lasso_order_id = 0;
                    u.garrison_base_id = 0;
                    u.heading_to_base_id = 0;
                    u.in_combat = false;
                    u.x = recv.cap_x;
                    u.y = recv.cap_y;
                    u.target_x = recv.cap_x;
                    u.target_y = recv.cap_y;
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
    recompute_country_aggregates();
    rebuild_country_neighbors();
    recompute_supply_encirclements();
    mark_all_chunks_dirty(true);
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
        Array mems;
        for (int32_t m : al.members) {
            if (countries.count(m) && countries.at(m).alive) mems.append(String::utf8(countries.at(m).name.c_str()));
        }
        bd["member_names"] = mems;
        bd["member_count"] = mems.size();
        blocs.append(bd);
    }
    out["blocs"] = blocs;

    Array agg_targets;
    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        if (!c.alive || c.id == country_id) continue;
        if (!c.wars_with.empty() || c.aggression_infamy >= 10.0) {
            Dictionary td;
            td["id"] = c.id;
            td["name"] = String::utf8(c.name.c_str());
            td["infamy"] = std::round(c.aggression_infamy);
            td["sanctioned"] = (c.un_sanctions_days > 0);
            agg_targets.append(td);
        }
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
        if (actor.treasury < 250.0) {
            out["message"] = String::utf8("Недостаточно средств в казне (нужно 250)");
            return out;
        }
        actor.treasury -= 250.0;
        al.exercises_cooldown_days = 180;
        int boosted_units = 0;
        for (int32_t m : al.members) {
            if (!countries.count(m) || !countries[m].alive) continue;
            countries[m].csto_exercise_bonus_days = 180;
            for (auto &ukv : units) {
                if (ukv.second.country_id == m) {
                    ukv.second.attack = std::min(ukv.second.attack * 1.06f, 220.0f);
                    ukv.second.defense = std::min(ukv.second.defense * 1.06f, 220.0f);
                    ukv.second.org = ukv.second.max_org;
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
    CountryData &c = cit->second;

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

    const double cost_tr = 320.0;
    const double cost_st = 35.0;
    if (c.treasury < cost_tr || c.res_steel < cost_st) {
        if (country_id == human_country_id) {
            push_event("border_blocked", "Недостаточно ресурсов для базы (нужно 320 казны и 35 стали)", static_cast<float>(ix), static_cast<float>(iy), country_id);
        }
        return -1;
    }
    c.treasury -= cost_tr;
    c.res_steel -= cost_st;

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
    mb.build_days_left = 5;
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
    CountryData &c = cit->second;

    double cost_tr = 280.0 * static_cast<double>(mb.level);
    double cost_st = 30.0 * static_cast<double>(mb.level);
    if (c.treasury < cost_tr || c.res_steel < cost_st) return false;

    c.treasury -= cost_tr;
    c.res_steel -= cost_st;
    mb.level++;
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
        auto uit = units.find(static_cast<uint64_t>(unit_ids[i]));
        if (uit == units.end() || uit->second.country_id != country_id) continue;
        UnitData &u = uit->second;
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
    for (auto &ukv : units) {
        UnitData &u = ukv.second;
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
    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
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
    }
    net_dirty_cells.clear();
    net_dirty_set.clear();

    uint32_t ucnt = static_cast<uint32_t>(units.size());
    w.write_pod(ucnt);
    for (const auto &ukv : units) {
        const auto &u = ukv.second;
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
    for (const auto &ukv : units) {
        const auto &u = ukv.second;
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
    for (const auto &ukv : units) {
        const auto &u = ukv.second;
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
            if (cap > 0) active_captures[idx] = ActiveCapture{own, cap};
            else active_captures.erase(idx);
            mark_cell_dirty(idx);
        }
    }

    uint32_t ucnt = r.read_pod<uint32_t>();
    if (r.ok && ucnt < 50000) {
        units.clear();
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
            units[u.id] = std::move(u);
        }
    }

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
            if (c.wars_with != wars) palette_dirty = true;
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
            if (units.count(uid)) {
                units[uid].target_x = tx;
                units[uid].target_y = ty;
                units[uid].org = org;
                units[uid].lasso_order_id = lid;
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
                if (c.alliance_id != al_id || c.overlord_id != ov_id) palette_dirty = true;
                c.alliance_id = al_id;
                c.overlord_id = ov_id;
            }
        }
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
            if (units.count(uid)) {
                auto &u = units[uid];
                u.target_unit_id = tuid;
                u.combat_state = cstate;
                u.weapon_type = wtype;
                u.facing_angle = fang;
                u.combat_fatigue = cfat;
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
    for (const auto &kv : units) {
        const auto &u = kv.second;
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
    for (const auto &ukv : units) {
        w.write_pod(ukv.first);
        w.write_pod(ukv.second.garrison_base_id);
        w.write_pod(ukv.second.heading_to_base_id);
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
    for (const auto &ukv : units) {
        const auto &u = ukv.second;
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

    const size_t total = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    cell_owner.resize(total);
    cell_region.resize(total);
    cell_terrain.resize(total);
    cell_flags.resize(total);

    r.read_bytes(cell_owner.data(), total * sizeof(uint16_t));
    r.read_bytes(cell_region.data(), total * sizeof(uint16_t));
    r.read_bytes(cell_terrain.data(), total * sizeof(uint8_t));
    r.read_bytes(cell_flags.data(), total * sizeof(uint8_t));

    active_captures.clear();
    uint32_t acnt_cap = r.read_pod<uint32_t>();
    for (uint32_t i = 0; i < acnt_cap && r.ok; ++i) {
        uint32_t idx = r.read_pod<uint32_t>();
        uint16_t capr = r.read_pod<uint16_t>();
        uint8_t prog = r.read_pod<uint8_t>();
        active_captures[idx] = ActiveCapture{capr, prog};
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
        units[u.id] = std::move(u);
    }

    lasso_orders.clear();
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
            if (units.count(uid)) {
                units[uid].garrison_base_id = gbid;
                units[uid].heading_to_base_id = hbid;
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
            if (units.count(uid)) {
                auto &u = units[uid];
                u.target_unit_id = tuid;
                u.combat_state = cstate;
                u.facing_angle = fang;
                u.combat_fatigue = cfat;
                u.out_of_combat_ticks = ooc;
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

    if (!r.ok) return false;
    load_tech_and_unit_catalogs("res://data/technologies.json", "res://data/units.json");
    rebuild_region_cell_counts();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    init_country_cell_counts();
    recompute_supply_encirclements();
    initialized = true;
    mark_all_chunks_dirty(true);
    rebuild_nav_grid_full();
    palette_dirty = true;
    return true;
}

bool PixelWarSim::save_world_to_file(const String &path) const {
    if (!initialized) return false;
    PackedByteArray compressed = serialize_world_bytes();
    if (compressed.is_empty()) return false;
    Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
    if (!f.is_valid()) return false;
    f->store_buffer(compressed);
    f->flush();
    return true;
}

bool PixelWarSim::load_world_from_file(const String &path) {
    if (!FileAccess::file_exists(path)) return false;
    Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
    if (!f.is_valid()) return false;
    PackedByteArray bytes = f->get_buffer(f->get_length());
    return deserialize_world_bytes(bytes);
}

} // namespace godot
