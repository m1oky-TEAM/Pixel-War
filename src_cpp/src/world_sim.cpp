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
constexpr uint32_t PWSV_VERSION = 7u;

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
    if (bt == "oil_well") return "Нефтяная вышка";
    if (bt == "gas_field") return "Газовый промысел";
    if (bt == "coal_mine") return "Угольная шахта";
    if (bt == "steel_mine") return "Железорудный рудник";
    if (bt == "tungsten_mine") return "Рудник редких металлов";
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

PixelWarSim::PixelWarSim() {
    projectile_pool.resize(MAX_PROJECTILES);
    explosion_pool.resize(MAX_EXPLOSIONS);
}

void PixelWarSim::_bind_methods() {
    ClassDB::bind_method(D_METHOD("is_initialized"), &PixelWarSim::is_initialized);
    ClassDB::bind_method(D_METHOD("set_human_country", "cid"), &PixelWarSim::set_human_country);
    ClassDB::bind_method(D_METHOD("set_human_countries", "cids"), &PixelWarSim::set_human_countries);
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
    ClassDB::bind_method(D_METHOD("get_construction_queue", "country_id"),
                         &PixelWarSim::get_construction_queue);
    ClassDB::bind_method(D_METHOD("get_unit_production_queue", "country_id"),
                         &PixelWarSim::get_unit_production_queue);
    ClassDB::bind_method(D_METHOD("cmd_start_research", "country_id", "tech_id"), &PixelWarSim::cmd_start_research);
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
    ClassDB::bind_method(D_METHOD("cmd_upgrade_military_base", "country_id", "base_id"),
                         &PixelWarSim::cmd_upgrade_military_base);
    ClassDB::bind_method(D_METHOD("cmd_garrison_units_to_base", "country_id", "unit_ids", "base_id"),
                         &PixelWarSim::cmd_garrison_units_to_base);
    ClassDB::bind_method(D_METHOD("cmd_deploy_units_from_base", "country_id", "base_id", "unit_ids", "deploy_tx", "deploy_ty"),
                         &PixelWarSim::cmd_deploy_units_from_base);
    ClassDB::bind_method(D_METHOD("get_military_bases_snapshot"), &PixelWarSim::get_military_bases_snapshot);
    ClassDB::bind_method(D_METHOD("get_military_base_info", "base_id"), &PixelWarSim::get_military_base_info);

    // Strategic Resources, Trade & Arms Market
    ClassDB::bind_method(D_METHOD("check_trade_route", "country_a", "country_b"), &PixelWarSim::check_trade_route);
    ClassDB::bind_method(D_METHOD("evaluate_resource_trade", "buyer_id", "seller_id", "res_type", "daily_amount"),
                         &PixelWarSim::evaluate_resource_trade);
    ClassDB::bind_method(D_METHOD("cmd_create_trade_contract", "buyer_id", "seller_id", "res_type", "daily_amount", "force_accept"),
                         &PixelWarSim::cmd_create_trade_contract, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("cmd_cancel_trade_contract", "country_id", "contract_id"),
                         &PixelWarSim::cmd_cancel_trade_contract);
    ClassDB::bind_method(D_METHOD("get_trade_contracts", "country_id"), &PixelWarSim::get_trade_contracts);
    ClassDB::bind_method(D_METHOD("evaluate_arms_deal", "buyer_id", "seller_id", "unit_type", "count", "is_mercenary"),
                         &PixelWarSim::evaluate_arms_deal);
    ClassDB::bind_method(D_METHOD("cmd_execute_arms_trade", "buyer_id", "seller_id", "unit_type", "count", "dest_region_id", "is_mercenary", "force_accept"),
                         &PixelWarSim::cmd_execute_arms_trade, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("cmd_sell_arms_to_country", "seller_id", "buyer_id", "unit_type", "count", "force_accept"),
                         &PixelWarSim::cmd_sell_arms_to_country, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("get_arms_shipments", "country_id"), &PixelWarSim::get_arms_shipments);
    ClassDB::bind_method(D_METHOD("get_world_market_info", "country_id"), &PixelWarSim::get_world_market_info);

    // Conventional Missile Arsenal (Iskander-M, Oreshnik, TOS-1A Solntsepek)
    ClassDB::bind_method(D_METHOD("get_missile_arsenal_info", "country_id"), &PixelWarSim::get_missile_arsenal_info);
    ClassDB::bind_method(D_METHOD("cmd_produce_missile", "country_id", "missile_type", "count"),
                         &PixelWarSim::cmd_produce_missile);
    ClassDB::bind_method(D_METHOD("cmd_launch_missile", "country_id", "missile_type", "from_x", "from_y", "tx", "ty", "base_id"),
                         &PixelWarSim::cmd_launch_missile);

    // Viewport-Culled Zero-Alloc Combat VFX Pools
    ClassDB::bind_method(D_METHOD("get_visible_projectiles_packed", "view_rect"), &PixelWarSim::get_visible_projectiles_packed);
    ClassDB::bind_method(D_METHOD("get_visible_explosions_packed", "view_rect"), &PixelWarSim::get_visible_explosions_packed);
    ClassDB::bind_method(D_METHOD("get_active_strategic_missiles"), &PixelWarSim::get_active_strategic_missiles);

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

bool PixelWarSim::can_land_unit_enter_country(int32_t unit_cid, int32_t territory_cid) const {
    if (territory_cid <= 0 || territory_cid == unit_cid) return true;
    if (are_at_war(unit_cid, territory_cid)) return true;
    if (are_allies(unit_cid, territory_cid)) return true;
    if (has_military_access(unit_cid, territory_cid)) return true;
    return false;
}

bool PixelWarSim::is_land_cell_steppable(int32_t country_id, int32_t x, int32_t y) const {
    if (x < 0 || x >= grid_w || y < 0 || y >= grid_h) return false;
    size_t idx = static_cast<size_t>(y) * grid_w + static_cast<size_t>(x);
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

Vector2 PixelWarSim::find_nearest_allowed_land_cell(int32_t country_id, float tx, float ty, float max_radius) const {
    int cx = std::clamp(static_cast<int>(std::round(tx)), 1, grid_w - 2);
    int cy = std::clamp(static_cast<int>(std::round(ty)), 1, grid_h - 2);
    if (is_land_cell_steppable(country_id, cx, cy)) {
        return Vector2(static_cast<float>(cx), static_cast<float>(cy));
    }
    int max_r = std::clamp(static_cast<int>(std::round(max_radius)), 6, 420);
    int step = 2;
    for (int r = step; r <= max_r; r += (r < 40 ? 2 : 5)) {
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

std::vector<Vector2> PixelWarSim::compute_land_path(int32_t country_id, float sx, float sy, float tx, float ty) const {
    std::vector<Vector2> out;
    float total_d = std::hypot(tx - sx, ty - sy);
    if (total_d < 8.0f) {
        out.push_back(Vector2(tx, ty));
        return out;
    }

    // Fast straight-line LOS check first (saves A* on clean open land!)
    int los_steps = std::clamp(static_cast<int>(total_d / 3.0f), 4, 240);
    bool clear_los = true;
    for (int s = 1; s < los_steps; ++s) {
        float t = static_cast<float>(s) / static_cast<float>(los_steps);
        int px = std::clamp(static_cast<int>(sx + (tx - sx) * t), 1, grid_w - 2);
        int py = std::clamp(static_cast<int>(sy + (ty - sy) * t), 1, grid_h - 2);
        if (!is_land_cell_steppable(country_id, px, py)) {
            clear_los = false;
            break;
        }
    }
    if (clear_los) {
        out.push_back(Vector2(tx, ty));
        return out;
    }

    // Coarse-grid A* (stride = 8px on 3840x1920 -> 480x240, max 2600 nodes -> < 0.15 ms!)
    const int stride = (grid_w >= 2048) ? 8 : 4;
    const int cw = std::max(1, (grid_w + stride - 1) / stride);
    const int ch = std::max(1, (grid_h + stride - 1) / stride);

    int sgx = std::clamp(static_cast<int>(sx) / stride, 0, cw - 1);
    int sgy = std::clamp(static_cast<int>(sy) / stride, 0, ch - 1);
    int tgx = std::clamp(static_cast<int>(tx) / stride, 0, cw - 1);
    int tgy = std::clamp(static_cast<int>(ty) / stride, 0, ch - 1);
    if (sgx == tgx && sgy == tgy) {
        out.push_back(Vector2(tx, ty));
        return out;
    }

    auto cell_passable = [&](int gx, int gy, Vector2 &world_pt) -> bool {
        if (gx < 0 || gx >= cw || gy < 0 || gy >= ch) return false;
        int bx = std::clamp(gx * stride + stride / 2, 1, grid_w - 2);
        int by = std::clamp(gy * stride + stride / 2, 1, grid_h - 2);
        if (is_land_cell_steppable(country_id, bx, by)) {
            world_pt = Vector2(static_cast<float>(bx), static_cast<float>(by));
            return true;
        }
        static constexpr int kPx[4] = {-2, 2, -2, 2};
        static constexpr int kPy[4] = {-2, -2, 2, 2};
        for (int k = 0; k < 4; ++k) {
            int px = std::clamp(bx + kPx[k], 1, grid_w - 2);
            int py = std::clamp(by + kPy[k], 1, grid_h - 2);
            if (is_land_cell_steppable(country_id, px, py)) {
                world_pt = Vector2(static_cast<float>(px), static_cast<float>(py));
                return true;
            }
        }
        return false;
    };

    struct NodePQ {
        float f;
        int32_t id;
        bool operator>(const NodePQ &o) const { return f > o.f; }
    };
    std::priority_queue<NodePQ, std::vector<NodePQ>, std::greater<NodePQ>> pq;
    std::unordered_map<int32_t, float> g_score;
    std::unordered_map<int32_t, int32_t> came_from;
    std::unordered_map<int32_t, Vector2> node_world;
    g_score.reserve(1024);
    came_from.reserve(1024);

    int32_t start_id = sgy * cw + sgx;
    int32_t goal_id = tgy * cw + tgx;
    auto h_dist = [&](int gx, int gy) -> float {
        return std::hypot(static_cast<float>(gx - tgx), static_cast<float>(gy - tgy));
    };

    g_score[start_id] = 0.0f;
    node_world[start_id] = Vector2(sx, sy);
    pq.push({h_dist(sgx, sgy), start_id});

    int32_t best_id = start_id;
    float best_h = h_dist(sgx, sgy);
    int expanded = 0;
    static constexpr int kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
    static constexpr int kDy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
    static constexpr float kCost[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.414f, 1.414f, 1.414f, 1.414f};

    while (!pq.empty() && expanded < 2600) {
        NodePQ top = pq.top();
        pq.pop();
        int32_t cur = top.id;
        if (cur == goal_id) {
            best_id = goal_id;
            break;
        }
        expanded++;
        int cx = cur % cw;
        int cy = cur / cw;
        float cur_g = g_score[cur];
        if (top.f - h_dist(cx, cy) > cur_g + 0.01f) continue;

        for (int d = 0; d < 8; ++d) {
            int nx = cx + kDx[d];
            int ny = cy + kDy[d];
            if (nx < 0 || nx >= cw || ny < 0 || ny >= ch) continue;
            int32_t nid = ny * cw + nx;
            Vector2 wpt;
            if (nid != goal_id && !cell_passable(nx, ny, wpt)) continue;
            if (nid == goal_id) wpt = Vector2(tx, ty);
            // Slight terrain preference so units naturally route around mountains when equally short
            size_t tidx = static_cast<size_t>(std::clamp(static_cast<int>(wpt.y), 0, grid_h - 1)) * grid_w +
                          static_cast<size_t>(std::clamp(static_cast<int>(wpt.x), 0, grid_w - 1));
            float ter_w = (cell_terrain[tidx] == 3) ? 1.35f : 1.0f;
            float ng = cur_g + kCost[d] * ter_w;
            auto git = g_score.find(nid);
            if (git == g_score.end() || ng < git->second) {
                g_score[nid] = ng;
                came_from[nid] = cur;
                node_world[nid] = wpt;
                float nh = h_dist(nx, ny);
                if (nh < best_h) {
                    best_h = nh;
                    best_id = nid;
                }
                pq.push({ng + nh * 1.15f, nid});
            }
        }
    }

    if (best_id == start_id) {
        out.push_back(Vector2(tx, ty));
        return out;
    }

    std::vector<Vector2> rev;
    int32_t walk = best_id;
    int guard = 0;
    while (walk != start_id && guard++ < 1200) {
        auto wit = node_world.find(walk);
        if (wit != node_world.end()) rev.push_back(wit->second);
        auto pit = came_from.find(walk);
        if (pit == came_from.end()) break;
        walk = pit->second;
    }
    std::reverse(rev.begin(), rev.end());
    // Thin consecutive colinear points to keep waypoint vector tiny & fast
    for (size_t i = 0; i < rev.size(); ++i) {
        if (i == rev.size() - 1 || (i % 2 == 0)) out.push_back(rev[i]);
    }
    if (best_id == goal_id && (out.empty() || out.back().distance_to(Vector2(tx, ty)) > 2.0f)) {
        out.push_back(Vector2(tx, ty));
    }
    return out;
}

Vector2 PixelWarSim::clamp_move_to_allowed_border(int32_t country_id, float sx, float sy,
                                                  float tx, float ty, int32_t *out_blocked_cid) const {
    if (out_blocked_cid) *out_blocked_cid = 0;
    float cx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    float cy = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));
    size_t dest_idx = static_cast<size_t>(static_cast<int>(cy)) * grid_w + static_cast<size_t>(static_cast<int>(cx));
    uint16_t dest_own = cell_owner[dest_idx];

    // Case 1: Target ITSELF is inside a closed neutral country -> find nearest allowed point ON OUR BORDER facing the click!
    if (dest_own > 0 && !can_land_unit_enter_country(country_id, static_cast<int32_t>(dest_own))) {
        if (out_blocked_cid) *out_blocked_cid = static_cast<int32_t>(dest_own);
        // Prefer nearest allowed border cell to the clicked point (so unit marches ALL THE WAY to the border facing target!)
        Vector2 near_b = find_nearest_allowed_land_cell(country_id, cx, cy, 340.0f);
        if (near_b.x >= 0.0f) return near_b;
        // Fallback ray march from start
        float dx = cx - sx, dy = cy - sy;
        float dist = std::sqrt(dx * dx + dy * dy);
        int steps = std::clamp(static_cast<int>(std::ceil(dist)), 1, 2400);
        float last_x = sx, last_y = sy;
        for (int s = 1; s <= steps; ++s) {
            float t = static_cast<float>(s) / static_cast<float>(steps);
            int px = std::clamp(static_cast<int>(sx + dx * t), 1, grid_w - 2);
            int py = std::clamp(static_cast<int>(sy + dy * t), 1, grid_h - 2);
            if (!is_land_cell_steppable(country_id, px, py)) break;
            last_x = static_cast<float>(px);
            last_y = static_cast<float>(py);
        }
        return Vector2(last_x, last_y);
    }

    // Case 2: Target is in water or deep unconquered enemy interior -> snap cleanly to nearest allowed land/frontline cell!
    if (!is_land_cell_steppable(country_id, static_cast<int>(cx), static_cast<int>(cy))) {
        Vector2 near_ok = find_nearest_allowed_land_cell(country_id, cx, cy, 220.0f);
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
    trade_contracts.clear();
    arms_shipments.clear();
    missile_production_queue.clear();
    projectile_pool.assign(MAX_PROJECTILES, CombatProjectile{});
    explosion_pool.assign(MAX_EXPLOSIONS, CombatExplosion{});
    proj_pool_cursor = 0;
    exp_pool_cursor = 0;
    next_unit_prod_id = 1;
    next_war_id = 1;
    next_un_res_id = 1;
    next_base_id = 1;
    next_peace_conf_id = 1;
    next_trade_contract_id = 1;
    next_arms_shipment_id = 1;
    next_missile_prod_id = 1;
    next_proj_id = 1;
    next_exp_id = 1;
    recent_events.clear();
    net_dirty_cells.clear();
    net_dirty_set.clear();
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
    init_world_resource_deposits();
    init_starting_missiles();
    recompute_country_aggregates();
    spawn_starting_forces();
    recompute_supply_encirclements();

    initialized = true;
    mark_all_chunks_dirty(true);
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
    trade_contracts.clear();
    arms_shipments.clear();
    missile_production_queue.clear();
    projectile_pool.assign(MAX_PROJECTILES, CombatProjectile{});
    explosion_pool.assign(MAX_EXPLOSIONS, CombatExplosion{});
    proj_pool_cursor = 0;
    exp_pool_cursor = 0;
    next_unit_prod_id = 1;
    next_war_id = 1;
    next_un_res_id = 1;
    next_base_id = 1;
    next_peace_conf_id = 1;
    next_trade_contract_id = 1;
    next_arms_shipment_id = 1;
    next_missile_prod_id = 1;
    next_proj_id = 1;
    next_exp_id = 1;
    recent_events.clear();
    net_dirty_cells.clear();
    net_dirty_set.clear();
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
    trade_contracts.clear();
    arms_shipments.clear();
    missile_production_queue.clear();
    projectile_pool.assign(MAX_PROJECTILES, CombatProjectile{});
    explosion_pool.assign(MAX_EXPLOSIONS, CombatExplosion{});
    init_world_resource_deposits();
    init_starting_missiles();
    recompute_country_aggregates();
    rebuild_country_neighbors();
    init_country_cell_counts();
    recompute_country_aggregates();
    spawn_starting_forces();
    recompute_supply_encirclements();
    initialized = true;
    mark_all_chunks_dirty(true);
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
    else if (bt == "gas_field") r.gas_fields += count;
    else if (bt == "coal_mine") r.coal_mines += count;
    else if (bt == "steel_mine") r.steel_mines += count;
    else if (bt == "tungsten_mine") r.tungsten_mines += count;
    else if (bt == "uranium_mine") r.uranium_mines += count;
    else if (bt == "farm") r.farms += count;
}

bool PixelWarSim::cmd_build_in_region(int32_t country_id, int32_t region_id,
                                      const String &building_type, int32_t count) {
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
    else if (bt == "oil_well" || bt == "gas_field" || bt == "coal_mine" ||
             bt == "steel_mine" || bt == "tungsten_mine" ||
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
        c.research_progress = 0.0;
    }
    return true;
}

int32_t PixelWarSim::spawn_unit_now(int32_t country_id, const UnitTypeDef &def, const RegionData &spawn_r,
                                    const std::string &variant_name) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return -1;
    const CountryData &c = cit->second;

    UnitData u;
    u.id = next_unit_id++;
    u.country_id = country_id;
    u.type_id = def.id;
    u.domain = def.domain;

    float sx = spawn_r.cx;
    float sy = spawn_r.cy;
    if (def.domain == 2) {
        bool found = false;
        int max_rad = static_cast<int>(std::round(18.0f * grid_scale_factor()));
        for (int rad = 1; rad <= max_rad && !found; ++rad) {
            for (int dy = -rad; dy <= rad && !found; ++dy) {
                for (int dx = -rad; dx <= rad && !found; ++dx) {
                    int nx = std::clamp(static_cast<int>(sx) + dx, 0, grid_w - 1);
                    int ny = std::clamp(static_cast<int>(sy) + dy, 0, grid_h - 1);
                    if (cell_terrain[static_cast<size_t>(ny) * grid_w + nx] == 0) {
                        sx = static_cast<float>(nx);
                        sy = static_cast<float>(ny);
                        found = true;
                    }
                }
            }
        }
    }
    u.x = sx;
    u.y = sy;
    u.target_x = sx;
    u.target_y = sy;

    double atk_bonus = 1.0 + get_tech_bonus(c, "unit_attack");
    double def_bonus = 1.0 + get_tech_bonus(c, "unit_defense");
    double spd_bonus = 1.0 + get_tech_bonus(c, "unit_speed");
    if (def.category == "armor") atk_bonus += get_tech_bonus(c, "armor_attack");
    if (def.domain == 1) atk_bonus += get_tech_bonus(c, "air_attack");
    if (def.domain == 2) atk_bonus += get_tech_bonus(c, "naval_attack");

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

    int32_t uid = u.id;
    units[uid] = std::move(u);
    return uid;
}

int32_t PixelWarSim::spawn_unit_at_point(int32_t country_id, const UnitTypeDef &def, float sx, float sy,
                                         const std::string &variant_name, int32_t into_base_id) {
    auto cit = countries.find(country_id);
    if (cit == countries.end()) return -1;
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

    double atk_bonus = 1.0 + get_tech_bonus(c, "infantry_atk") + get_tech_bonus(c, "armor_atk") + get_tech_bonus(c, "air_atk");
    double def_bonus = 1.0 + get_tech_bonus(c, "infantry_def") + get_tech_bonus(c, "armor_def");
    double spd_bonus = 1.0 + get_tech_bonus(c, "unit_speed");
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

    if (into_base_id > 0 && def.domain != 2 && military_bases.count(into_base_id)) {
        const auto &mb = military_bases.at(into_base_id);
        if (mb.build_days_left <= 0 && count_base_garrison(into_base_id) < mb.max_capacity()) {
            u.garrison_base_id = into_base_id;
        }
    }

    int32_t uid = u.id;
    units[uid] = std::move(u);
    return uid;
}

void PixelWarSim::step_unit_production_queue() {
    if (unit_production_queue.empty()) return;
    bool slow_day = ((sim_tick / 12) % 2 == 1);
    for (auto it = unit_production_queue.begin(); it != unit_production_queue.end();) {
        auto cit = countries.find(it->country_id);
        auto uit = unit_index.find(it->unit_type);
        if (cit == countries.end() || !cit->second.alive || uit == unit_index.end()) {
            it = unit_production_queue.erase(it);
            continue;
        }
        // Steel / Rare Metals deficit slows military hardware assembly by 50%
        if ((cit->second.steel_deficit || cit->second.rare_deficit) && slow_day) {
            ++it;
            continue;
        }
        it->days_left--;
        if (it->days_left <= 0) {
            const UnitTypeDef &def = unit_catalog[uit->second];
            // Support negative region_id = -base_id -> spawn directly at/inside Military Base!
            if (it->region_id < 0 && def.domain != 2) {
                int32_t bid = -it->region_id;
                auto bit = military_bases.find(bid);
                if (bit != military_bases.end() && bit->second.owner_id == it->country_id) {
                    int32_t uid = spawn_unit_at_point(it->country_id, def, bit->second.x, bit->second.y, it->variant_name, bid);
                    if (uid > 0 && (!cit->second.is_ai || cit->second.id == human_country_id)) {
                        push_event("military",
                                   "Сформировано соединение: " + units[uid].model_name + " (" + bit->second.name + ")",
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
                int32_t uid = spawn_unit_now(it->country_id, def, *spawn_r, it->variant_name);
                if (uid > 0 && (!cit->second.is_ai || cit->second.id == human_country_id)) {
                    push_event("military",
                               "Сформировано соединение: " + units[uid].model_name + " (г. " + spawn_r->city_name + ")",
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

int32_t PixelWarSim::cmd_train_unit(int32_t country_id, const String &unit_type,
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
        if (spawn_base) {
            return spawn_unit_at_point(country_id, def, spawn_base->x, spawn_base->y, vname, spawn_base->id);
        }
        return spawn_unit_now(country_id, def, *spawn_r, vname);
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
    return submit_lasso_internal(country_id, polygon, arrow_mode, false, PackedInt32Array());
}

int32_t PixelWarSim::cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                                const PackedInt32Array &unit_ids) {
    // STRICT: Lasso NEVER auto-declares war on touched neutral neighbors!
    return submit_lasso_internal(country_id, polygon, arrow_mode, false, unit_ids);
}

int32_t PixelWarSim::submit_lasso_internal(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                           bool allow_auto_war, const PackedInt32Array &preferred_units) {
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
            auto uit = units.find(preferred_units[i]);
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

    for (size_t i = 0; i < assigned.size(); ++i) {
        uint32_t wp = waypoints[(i * 37) % waypoints.size()];
        assigned[i]->lasso_order_id = order.id;
        assigned[i]->heading_to_base_id = 0;
        assigned[i]->target_x = static_cast<float>(wp % grid_w);
        assigned[i]->target_y = static_cast<float>(wp / grid_w);
        if (assigned[i]->domain == 0) {
            assigned[i]->path_waypoints = compute_land_path(country_id, assigned[i]->x, assigned[i]->y,
                                                            assigned[i]->target_x, assigned[i]->target_y);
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
    out["nearby_unit_ids"] = PackedInt32Array();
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

    std::vector<std::pair<float, int32_t>> cands;
    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
        if (u.country_id != country_id || u.domain == 2 || u.garrison_base_id > 0) continue;
        float dx = u.x - plan_cx;
        float dy = u.y - plan_cy;
        float d2 = dx * dx + dy * dy;
        cands.emplace_back(d2, u.id);
    }
    std::sort(cands.begin(), cands.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    PackedInt32Array ids;
    ids.resize(static_cast<int64_t>(cands.size()));
    for (size_t i = 0; i < cands.size(); ++i) {
        ids.set(static_cast<int64_t>(i), cands[i].second);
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

bool PixelWarSim::cmd_move_unit(int32_t country_id, int32_t unit_id, float tx, float ty) {
    auto it = units.find(unit_id);
    if (it == units.end() || it->second.country_id != country_id || it->second.garrison_base_id > 0) return false;
    UnitData &u = it->second;
    float dest_x = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    float dest_y = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));

    if (u.domain == 0) {
        int32_t blocked_cid = 0;
        Vector2 clamped = clamp_move_to_allowed_border(country_id, u.x, u.y, dest_x, dest_y, &blocked_cid);
        dest_x = clamped.x;
        dest_y = clamped.y;
        if (blocked_cid > 0 && country_id == human_country_id) {
            std::string bname = countries.count(blocked_cid) ? countries[blocked_cid].name : "";
            push_event("border_blocked",
                       bname.empty() ? "Нет права прохода — войска выдвинуты к границе"
                                     : ("Нет права прохода через территорию страны " + bname + " — войска выдвинуты к границе"),
                       dest_x, dest_y, country_id, blocked_cid);
        }
        u.path_waypoints = compute_land_path(country_id, u.x, u.y, dest_x, dest_y);
    } else {
        u.path_waypoints.clear();
    }

    u.target_x = dest_x;
    u.target_y = dest_y;
    u.lasso_order_id = 0;
    u.heading_to_base_id = 0;
    u.stuck_ticks = 0;
    prune_abandoned_human_lassos(country_id);
    return true;
}

int32_t PixelWarSim::cmd_move_units_group(int32_t country_id, const PackedInt32Array &unit_ids, float tx, float ty) {
    if (unit_ids.is_empty()) return 0;
    const float sc = grid_scale_factor();
    float raw_tx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    float raw_ty = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));

    std::vector<UnitData *> group;
    group.reserve(static_cast<size_t>(unit_ids.size()));
    double sum_x = 0.0, sum_y = 0.0;
    bool has_land = false;
    for (int i = 0; i < unit_ids.size(); ++i) {
        auto it = units.find(unit_ids[i]);
        if (it == units.end() || it->second.country_id != country_id || it->second.garrison_base_id > 0) continue;
        group.push_back(&it->second);
        sum_x += it->second.x;
        sum_y += it->second.y;
        if (it->second.domain == 0) has_land = true;
    }
    if (group.empty()) return 0;

    float avg_x = static_cast<float>(sum_x / static_cast<double>(group.size()));
    float avg_y = static_cast<float>(sum_y / static_cast<double>(group.size()));

    // Enforce strict neutral border clamping: march all the way to the border facing target!
    float anchor_x = raw_tx;
    float anchor_y = raw_ty;
    int32_t blocked_cid = 0;
    if (has_land) {
        float best_d2 = 1e18f;
        float ref_x = avg_x, ref_y = avg_y;
        for (const UnitData *u : group) {
            if (u->domain != 0) continue;
            float ddx = u->x - raw_tx, ddy = u->y - raw_ty;
            float d2 = ddx * ddx + ddy * ddy;
            if (d2 < best_d2) { best_d2 = d2; ref_x = u->x; ref_y = u->y; }
        }
        Vector2 cl = clamp_move_to_allowed_border(country_id, ref_x, ref_y, raw_tx, raw_ty, &blocked_cid);
        anchor_x = cl.x;
        anchor_y = cl.y;
        if (blocked_cid > 0 && country_id == human_country_id) {
            std::string bname = countries.count(blocked_cid) ? countries[blocked_cid].name : "";
            push_event("border_blocked",
                       bname.empty() ? "Нет права прохода — войска выдвинуты к границе"
                                     : ("Нет права прохода через территорию страны " + bname + " — войска выдвинуты к границе"),
                       anchor_x, anchor_y, country_id, blocked_cid);
        }
    }

    // Build tactical line / echelon fan perpendicular to march vector
    float mdx = anchor_x - avg_x;
    float mdy = anchor_y - avg_y;
    float mlen = std::sqrt(mdx * mdx + mdy * mdy);
    float dir_x = (mlen > 0.5f) ? (mdx / mlen) : 1.0f;
    float dir_y = (mlen > 0.5f) ? (mdy / mlen) : 0.0f;
    float perp_x = -dir_y;
    float perp_y = dir_x;

    int total_n = static_cast<int>(group.size());
    int rank_width = std::min(total_n, 6);
    float spacing = 3.6f * sc;
    int32_t moved = 0;

    for (int i = 0; i < total_n; ++i) {
        UnitData *u = group[i];
        int rank = i / rank_width;
        int idx_in_rank = i % rank_width;
        int cur_rank_n = std::min(rank_width, total_n - rank * rank_width);
        float lat = (static_cast<float>(idx_in_rank) - static_cast<float>(cur_rank_n - 1) * 0.5f) * spacing;
        float back = -static_cast<float>(rank) * spacing;

        float base_x = (u->domain == 0) ? anchor_x : raw_tx;
        float base_y = (u->domain == 0) ? anchor_y : raw_ty;
        float fx = std::clamp(base_x + perp_x * lat + dir_x * back, 1.0f, static_cast<float>(grid_w - 2));
        float fy = std::clamp(base_y + perp_y * lat + dir_y * back, 1.0f, static_cast<float>(grid_h - 2));

        if (u->domain == 0) {
            if (!is_land_cell_steppable(country_id, static_cast<int>(fx), static_cast<int>(fy))) {
                Vector2 near_slot = find_nearest_allowed_land_cell(country_id, fx, fy, 18.0f * sc);
                if (near_slot.x >= 0.0f) { fx = near_slot.x; fy = near_slot.y; }
                else { fx = anchor_x; fy = anchor_y; }
            }
            u->path_waypoints = compute_land_path(country_id, u->x, u->y, fx, fy);
        } else {
            u->path_waypoints.clear();
        }

        // Immediately cancel ALL old lasso / base / previous route bindings!
        u->target_x = fx;
        u->target_y = fy;
        u->lasso_order_id = 0;
        u->heading_to_base_id = 0;
        u->stuck_ticks = 0;
        moved++;
    }
    prune_abandoned_human_lassos(country_id);
    return moved;
}

int32_t PixelWarSim::cmd_stop_units(int32_t country_id, const PackedInt32Array &unit_ids) {
    int32_t stopped = 0;
    for (int i = 0; i < unit_ids.size(); ++i) {
        auto it = units.find(unit_ids[i]);
        if (it == units.end() || it->second.country_id != country_id) continue;
        it->second.target_x = it->second.x;
        it->second.target_y = it->second.y;
        it->second.lasso_order_id = 0;
        it->second.heading_to_base_id = 0;
        it->second.path_waypoints.clear();
        it->second.stuck_ticks = 0;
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

    auto &na_a = ia->second.non_aggression_with;
    na_a.erase(std::remove(na_a.begin(), na_a.end(), b), na_a.end());
    auto &na_b = ib->second.non_aggression_with;
    na_b.erase(std::remove(na_b.begin(), na_b.end(), a), na_b.end());
    auto &ma_a = ia->second.mil_access_with;
    ma_a.erase(std::remove(ma_a.begin(), ma_a.end(), b), ma_a.end());
    auto &ma_b = ib->second.mil_access_with;
    ma_b.erase(std::remove(ma_b.begin(), ma_b.end(), a), ma_b.end());

    cancel_trade_between(a, b, "объявление войны");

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
        adjust_relations_internal(actor_id, target_id, 6.0);
        push_event("diplomacy", "Право прохода войск: " + a.name + " — " + b.name, b.cap_x, b.cap_y, actor_id, target_id);
        return true;
    } else if (act == "revoke_mil_access") {
        auto &ma_a = a.mil_access_with;
        ma_a.erase(std::remove(ma_a.begin(), ma_a.end(), target_id), ma_a.end());
        auto &ma_b = b.mil_access_with;
        ma_b.erase(std::remove(ma_b.begin(), ma_b.end(), actor_id), ma_b.end());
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
        a.res_gas += b.res_gas;
        a.res_coal += b.res_coal;
        a.res_steel += b.res_steel;
        a.res_tungsten += b.res_tungsten;
        a.res_uranium += b.res_uranium;
        a.res_food += b.res_food;
        a.res_enriched_uranium += b.res_enriched_uranium;
        a.nukes_tactical += b.nukes_tactical;
        a.nukes_strategic += b.nukes_strategic;
        a.missiles_iskander += b.missiles_iskander;
        a.missiles_oreshnik += b.missiles_oreshnik;
        a.missiles_solntsepek += b.missiles_solntsepek;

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
    step_missile_production_queue();
    step_military_bases_daily();
    step_international_orgs_daily();

    struct CountryEcoAcc {
        int32_t civ = 0, mil = 0, infra = 0, pow = 0, uran = 0, farm = 0;
        double oil_out = 0.0, gas_out = 0.0, coal_out = 0.0, steel_out = 0.0, rare_out = 0.0;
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
        a.oil_out += static_cast<double>(r.oil_wells) * (0.65 + static_cast<double>(r.dep_oil) * 0.45);
        a.gas_out += static_cast<double>(r.gas_fields) * (0.65 + static_cast<double>(r.dep_gas) * 0.45);
        a.coal_out += static_cast<double>(r.coal_mines) * (0.65 + static_cast<double>(r.dep_coal) * 0.45);
        a.steel_out += static_cast<double>(r.steel_mines) * (0.65 + static_cast<double>(r.dep_steel) * 0.45);
        a.rare_out += static_cast<double>(r.tungsten_mines) * (0.65 + static_cast<double>(r.dep_rare) * 0.45);
        a.uran += r.uranium_mines;
        a.farm += r.farms;
        a.pop += r.population;
        a.house += r.housing_capacity;
    }

    // Execute international trade contracts & pending arms deliveries BEFORE daily balance snapshot
    step_trade_daily();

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
        if (c.res_gas < 1.5) power_eff *= 0.86;
        if (c.res_coal < 1.5) eco_mod *= 0.88;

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
            countries[c.overlord_id].res_oil += a.oil_out * 0.4;
            countries[c.overlord_id].res_steel += a.steel_out * 0.5;
        }

        c.daily_income = net_income + c.trade_treasury_daily;
        c.treasury = std::max(0.0, c.treasury + net_income);
        double pp_gain = (1.6 + (c.stability / 100.0) * 1.4 +
                          (c.government == "authoritarian" ? 0.5 : (c.government == "theocracy" ? 0.6 : 0.0))) * sanctions_pp_mult;
        c.political_power = std::min(2000.0, c.political_power + pp_gain);
        c.gdp_billions = std::max(0.2, c.gdp_billions + (a.civ * 0.05 * power_eff * mob_factory_mult));

        // 5 Strategic Resources: Production, Consumption (Army + Industry) & Deficit Flags
        c.prod_oil = a.oil_out * 1.45 * eco_mod;
        c.prod_gas = a.gas_out * 1.50 * eco_mod;
        c.prod_coal = a.coal_out * 1.55 * eco_mod;
        c.prod_steel = a.steel_out * 1.75 * eco_mod;
        c.prod_rare = a.rare_out * 1.15 * eco_mod;

        c.cons_oil_army = a.oil_upkeep;
        c.cons_oil_ind = static_cast<double>(a.mil) * 0.12;
        c.cons_gas_ind = static_cast<double>(a.pow) * 0.34 + static_cast<double>(a.civ) * 0.14;
        c.cons_coal_ind = static_cast<double>(a.mil) * 0.30 + static_cast<double>(a.civ) * 0.12;
        c.cons_steel_ind = static_cast<double>(a.mil) * 0.26;
        c.cons_rare_ind = static_cast<double>(a.mil) * 0.09;

        c.res_oil = std::clamp(c.res_oil + c.prod_oil - c.cons_oil_army - c.cons_oil_ind, 0.0, 99999.0);
        c.res_gas = std::clamp(c.res_gas + c.prod_gas - c.cons_gas_ind, 0.0, 99999.0);
        c.res_coal = std::clamp(c.res_coal + c.prod_coal - c.cons_coal_ind, 0.0, 99999.0);
        c.res_steel = std::clamp(c.res_steel + c.prod_steel - c.cons_steel_ind, 0.0, 99999.0);
        c.res_tungsten = std::clamp(c.res_tungsten + c.prod_rare - c.cons_rare_ind, 0.0, 99999.0);
        c.res_uranium = std::min(99999.0, c.res_uranium + static_cast<double>(a.uran) * 0.85 * eco_mod);
        c.res_food = std::clamp(c.res_food + static_cast<double>(a.farm) * 2.2 - static_cast<double>(a.pop) * 0.00000008, 0.0, 99999.0);

        c.oil_deficit = (c.res_oil < 1.5);
        c.gas_deficit = (c.res_gas < 1.5);
        c.coal_deficit = (c.res_coal < 1.5);
        c.steel_deficit = (c.res_steel < 5.0);
        c.rare_deficit = (c.res_tungsten < 3.0);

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
    const float sc = grid_scale_factor();
    const float move_scale = sc * 1.10f; // Realistic division march speed on 3840x1920 grid

    // 1. Collect warring units & build O(1) Spatial Hash Grid (eliminates O(N^2) unit-vs-unit scan!)
    const float spatial_cell = std::max(24.0f, 28.0f * sc);
    unit_spatial_grid.reset(grid_w, grid_h, spatial_cell);
    std::vector<int32_t> combat_unit_ids;
    combat_unit_ids.reserve(units.size());
    std::unordered_map<int32_t, int32_t> ucnt_per_country;
    for (auto &ukv : units) {
        ukv.second.in_combat = false;
        ucnt_per_country[ukv.second.country_id]++;
        auto cit = countries.find(ukv.second.country_id);
        if (cit != countries.end() && !cit->second.wars_with.empty()) {
            combat_unit_ids.push_back(ukv.first);
            unit_spatial_grid.insert(ukv.first, ukv.second.x, ukv.second.y);
        }
    }

    // Precompute per-country over-supply readiness ceiling (keeps army sizes realistic!)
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
            cap_val = std::min(cap_val, 58.0f); // Fuel shortage cap
        }
        country_sup_cap[ckv.first] = cap_val;
    }

    const float land_range = 7.5f * sc;
    const float air_range = 15.0f * sc;
    const float battle_merge_r2 = (12.0f * sc) * (12.0f * sc);

    // Track fresh battle clusters this tick
    struct BattleCluster {
        float sum_x = 0.0f;
        float sum_y = 0.0f;
        int count = 0;
        int32_t side_a = 0;
        int32_t side_b = 0;
        float power_a = 0.0f;
        float power_b = 0.0f;
        float org_ratio_a = 0.0f;
        float org_ratio_b = 0.0f;
        int units_a = 0;
        int units_b = 0;
    };
    std::vector<BattleCluster> clusters;

    auto find_or_create_cluster = [&](float mx, float my, int32_t ca, int32_t cb) -> BattleCluster & {
        int32_t s1 = std::min(ca, cb);
        int32_t s2 = std::max(ca, cb);
        for (auto &cl : clusters) {
            if (cl.side_a == s1 && cl.side_b == s2) {
                float cx = cl.sum_x / std::max(1, cl.count);
                float cy = cl.sum_y / std::max(1, cl.count);
                float dx = cx - mx;
                float dy = cy - my;
                if (dx * dx + dy * dy <= battle_merge_r2) {
                    return cl;
                }
            }
        }
        BattleCluster nc;
        nc.side_a = s1;
        nc.side_b = s2;
        clusters.push_back(nc);
        return clusters.back();
    };

    auto get_cell_defense_mult = [&](size_t cidx, int ix, int iy) -> float {
        float def = 1.0f + static_cast<float>(get_cell_bunker(cidx)) * 0.38f;
        uint8_t t = cell_terrain[cidx];
        if (t == 3) def *= 1.90f;        // Mountains
        else if (t == 2 || t == 6) def *= 1.40f; // Forest / Taiga
        // Coastal / river-edge defense bonus
        if ((ix > 0 && cell_terrain[cidx - 1] == 0) ||
            (ix + 1 < grid_w && cell_terrain[cidx + 1] == 0) ||
            (iy > 0 && cell_terrain[cidx - grid_w] == 0) ||
            (iy + 1 < grid_h && cell_terrain[cidx + grid_w] == 0)) {
            def *= 1.30f;
        }
        uint16_t rid = cell_region[cidx];
        if (rid > 0 && regions.count(rid)) {
            const auto &r = regions.at(rid);
            float dx = r.cx - static_cast<float>(ix);
            float dy = r.cy - static_cast<float>(iy);
            if (dx * dx + dy * dy <= (7.5f * sc) * (7.5f * sc)) {
                if (r.is_capital) def *= 2.15f;
                else if (r.population >= 500000) def *= 1.75f;
                else def *= 1.50f;
            }
        }
        return def;
    };

    // Per-sector Combat Width (max 4 ground divisions per country actively fighting in one sector;
    // divisions #5..N wait in 2nd-echelon reserve and rotate in as frontline divisions tire!)
    const float cw_cell = std::max(18.0f, 18.0f * sc);
    auto sector_key = [&](int32_t cid, float x, float y) -> uint64_t {
        uint64_t sx = static_cast<uint64_t>(std::max(0, static_cast<int>(x / cw_cell)));
        uint64_t sy = static_cast<uint64_t>(std::max(0, static_cast<int>(y / cw_cell)));
        return (static_cast<uint64_t>(static_cast<uint32_t>(cid)) << 32) | ((sy & 0xFFFFu) << 16) | (sx & 0xFFFFu);
    };
    std::unordered_map<uint64_t, std::vector<int32_t>> sector_divs;
    for (int32_t uid : combat_unit_ids) {
        auto it = units.find(uid);
        if (it == units.end() || it->second.hp <= 0.0f) continue;
        if (it->second.domain == 0) {
            sector_divs[sector_key(it->second.country_id, it->second.x, it->second.y)].push_back(uid);
        }
    }
    std::unordered_set<int32_t> front_echelon_set;
    front_echelon_set.reserve(combat_unit_ids.size());
    for (auto &skv : sector_divs) {
        auto &vec = skv.second;
        if (vec.size() > 4) {
            std::partial_sort(vec.begin(), vec.begin() + 4, vec.end(), [&](int32_t u1, int32_t u2) {
                const UnitData &a1 = units.at(u1);
                const UnitData &a2 = units.at(u2);
                return (a1.org * (a1.hp / std::max(1.0f, a1.max_hp))) >
                       (a2.org * (a2.hp / std::max(1.0f, a2.max_hp)));
            });
            for (int k = 0; k < 4; ++k) front_echelon_set.insert(vec[k]);
        } else {
            for (int32_t u : vec) front_echelon_set.insert(u);
        }
    }

    auto is_artillery_type = [](const std::string &tid) -> bool {
        return tid == "artillery" || tid == "mlrs";
    };

    for (int32_t uid_a : combat_unit_ids) {
        auto it_a = units.find(uid_a);
        if (it_a == units.end() || it_a->second.hp <= 0.0f) continue;
        UnitData &a = it_a->second;
        if (a.domain == 0 && front_echelon_set.count(uid_a) == 0) continue;

        unit_spatial_grid.query_3x3(a.x, a.y, [&](int32_t uid_b) {
            if (uid_b <= uid_a) return;
            auto it_b = units.find(uid_b);
            if (it_b == units.end() || it_b->second.hp <= 0.0f) return;
            UnitData &b = it_b->second;
            if (b.domain == 0 && front_echelon_set.count(uid_b) == 0) return;
            if (a.country_id == b.country_id || !are_at_war(a.country_id, b.country_id)) return;
            // Garrisoned units only fight when an enemy attacks their base at close range!
            if (a.garrison_base_id > 0 && b.garrison_base_id > 0) return;

            float dx = a.x - b.x;
            float dy = a.y - b.y;
            float range = (a.domain == 1 || b.domain == 1) ? air_range : land_range;
            if (dx * dx + dy * dy <= range * range) {
                a.in_combat = true;
                b.in_combat = true;

                int ax = std::clamp(static_cast<int>(a.x), 0, grid_w - 1);
                int ay = std::clamp(static_cast<int>(a.y), 0, grid_h - 1);
                int bx = std::clamp(static_cast<int>(b.x), 0, grid_w - 1);
                int by = std::clamp(static_cast<int>(b.y), 0, grid_h - 1);
                size_t aidx = static_cast<size_t>(ay) * grid_w + ax;
                size_t bidx = static_cast<size_t>(by) * grid_w + bx;

                float a_def_m = get_cell_defense_mult(aidx, ax, ay);
                float b_def_m = get_cell_defense_mult(bidx, bx, by);
                if (a.garrison_base_id > 0 && military_bases.count(a.garrison_base_id)) {
                    a_def_m *= (1.40f + static_cast<float>(military_bases.at(a.garrison_base_id).level) * 0.12f);
                }
                if (b.garrison_base_id > 0 && military_bases.count(b.garrison_base_id)) {
                    b_def_m *= (1.40f + static_cast<float>(military_bases.at(b.garrison_base_id).level) * 0.12f);
                }

                float a_sup = a.encircled ? 0.32f : (0.42f + 0.58f * a.supply / 100.0f);
                float b_sup = b.encircled ? 0.32f : (0.42f + 0.58f * b.supply / 100.0f);
                float a_siege = (is_artillery_type(a.type_id) && b_def_m > 1.35f) ? 1.35f : 1.0f;
                float b_siege = (is_artillery_type(b.type_id) && a_def_m > 1.35f) ? 1.35f : 1.0f;

                // Realistic HoI4-paced combat bounded by Combat Width (4 divs/sector)
                float dmg_to_b = (a.attack * a_sup * a_siege) / std::max(6.0f, b.defense * b_def_m) * 0.72f;
                float dmg_to_a = (b.attack * b_sup * b_siege) / std::max(6.0f, a.defense * a_def_m) * 0.72f;

                if (b.domain == 1) dmg_to_b *= (1.0f + static_cast<float>(get_cell_aa(bidx)) * 0.25f + (a.type_id == "sam" ? 1.25f : 0.0f));
                if (a.domain == 1) dmg_to_a *= (1.0f + static_cast<float>(get_cell_aa(aidx)) * 0.25f + (b.type_id == "sam" ? 1.25f : 0.0f));

                // Record combat aim & spawn live pooled projectiles (tracers, tank shells, artillery arcs, air bombs, SAM!)
                a.last_fire_tx = b.x;
                a.last_fire_ty = b.y;
                a.last_fire_tick = sim_tick;
                b.last_fire_tx = a.x;
                b.last_fire_ty = a.y;
                b.last_fire_tick = sim_tick;

                auto emit_combat_shot = [&](const UnitData &shooter, const UnitData &target) {
                    uint8_t pk = 0;
                    float spd = 0.28f;
                    float arch = 0.2f;
                    uint64_t mod = 3;
                    if (shooter.domain == 1) {
                        pk = 3; spd = 0.22f; arch = 2.8f * sc; mod = 4;
                    } else if (shooter.domain == 2) {
                        pk = 5; spd = 0.20f; arch = 1.6f * sc; mod = 5;
                    } else if (shooter.type_id == "sam" && target.domain == 1) {
                        pk = 4; spd = 0.26f; arch = 3.5f * sc; mod = 5;
                    } else if (shooter.type_id == "artillery" || shooter.type_id == "mlrs") {
                        pk = 2; spd = 0.14f; arch = 5.2f * sc; mod = 6;
                    } else if (shooter.type_id == "mbt" || shooter.type_id == "medium_tank" ||
                               shooter.type_id == "light_tank" || shooter.type_id == "ifv") {
                        pk = 1; spd = 0.25f; arch = 0.7f * sc; mod = 4;
                    } else {
                        pk = 0; spd = 0.34f; arch = 0.15f; mod = 3;
                    }
                    if (((sim_tick + static_cast<uint64_t>(shooter.id)) % mod) == 0) {
                        spawn_projectile(pk, 0, shooter.x, shooter.y, target.x, target.y,
                                         spd, arch, shooter.country_id, target.country_id, false);
                    }
                };
                emit_combat_shot(a, b);
                emit_combat_shot(b, a);

                float actual_b = std::min(b.hp, std::max(0.0f, dmg_to_b));
                float actual_a = std::min(a.hp, std::max(0.0f, dmg_to_a));
                b.hp -= dmg_to_b;
                a.hp -= dmg_to_a;
                b.org = std::max(0.0f, b.org - dmg_to_b * 1.65f - 0.45f);
                a.org = std::max(0.0f, a.org - dmg_to_a * 1.65f - 0.45f);

                // Record real manpower & equipment casualties into War Analyzer!
                auto mp_for = [&](const UnitData &u, float hp_dmg) -> int64_t {
                    int64_t base_mp = 10000;
                    auto uit = unit_index.find(u.type_id);
                    if (uit != unit_index.end()) base_mp = unit_catalog[uit->second].cost_manpower;
                    return static_cast<int64_t>(std::llround(static_cast<double>(hp_dmg / std::max(1.0f, u.max_hp)) * static_cast<double>(base_mp)));
                };
                int32_t eq_b = (b.type_id != "infantry" && actual_b > 0.35f) ? std::max(1, static_cast<int>(actual_b * 1.4f)) : 0;
                int32_t eq_a = (a.type_id != "infantry" && actual_a > 0.35f) ? std::max(1, static_cast<int>(actual_a * 1.4f)) : 0;
                record_war_casualties(b.country_id, a.country_id, mp_for(b, actual_b), eq_b, b.hp <= 0.0f);
                record_war_casualties(a.country_id, b.country_id, mp_for(a, actual_a), eq_a, a.hp <= 0.0f);

                // Anchor battle marker strictly on frontline contact (NEVER floating mid-air between distant units!)
                if (a.domain != 1 || b.domain != 1) {
                    float mx = (a.domain == 1) ? b.x : ((b.domain == 1) ? a.x : ((a.x + b.x) * 0.5f));
                    float my = (a.domain == 1) ? b.y : ((b.domain == 1) ? a.y : ((a.y + b.y) * 0.5f));
                    BattleCluster &cl = find_or_create_cluster(mx, my, a.country_id, b.country_id);
                    cl.sum_x += mx;
                    cl.sum_y += my;
                    cl.count++;
                    float pa = (a.attack + a.defense) * a_sup * std::max(0.15f, a.hp / std::max(1.0f, a.max_hp));
                    float pb = (b.attack + b.defense) * b_sup * std::max(0.15f, b.hp / std::max(1.0f, b.max_hp));
                    if (a.country_id == cl.side_a) {
                        cl.power_a += pa;
                        cl.power_b += pb;
                        cl.org_ratio_a += a.org;
                        cl.org_ratio_b += b.org;
                        cl.units_a++;
                        cl.units_b++;
                    } else {
                        cl.power_a += pb;
                        cl.power_b += pa;
                        cl.org_ratio_a += b.org;
                        cl.org_ratio_b += a.org;
                        cl.units_a++;
                        cl.units_b++;
                    }
                }
            }
        });
    }

    // 2. Sync active_battles map cleanly (preserving IDs and smooth progress bars)
    std::unordered_map<int32_t, BattleData> next_battles;
    for (const auto &cl : clusters) {
        if (cl.count <= 0) continue;
        float bx = cl.sum_x / static_cast<float>(cl.count);
        float by = cl.sum_y / static_cast<float>(cl.count);

        // Pick attacker_id as human if involved, else side_a
        int32_t atk_id = (cl.side_b == human_country_id) ? cl.side_b : cl.side_a;
        int32_t def_id = (atk_id == cl.side_a) ? cl.side_b : cl.side_a;
        float atk_pow = (atk_id == cl.side_a) ? cl.power_a : cl.power_b;
        float def_pow = (atk_id == cl.side_a) ? cl.power_b : cl.power_a;
        float atk_org = (atk_id == cl.side_a) ? (cl.org_ratio_a / std::max(1, cl.units_a)) : (cl.org_ratio_b / std::max(1, cl.units_b));
        float def_org = (atk_id == cl.side_a) ? (cl.org_ratio_b / std::max(1, cl.units_b)) : (cl.org_ratio_a / std::max(1, cl.units_a));

        float target_prog = 50.0f;
        float total_pow = std::max(1.0f, atk_pow + def_pow);
        float pow_share = (atk_pow / total_pow) * 100.0f;
        float org_share = (atk_org / std::max(1.0f, atk_org + def_org)) * 100.0f;
        target_prog = std::clamp(pow_share * 0.55f + org_share * 0.45f, 5.0f, 95.0f);

        // Reuse existing nearby battle ID if found
        int32_t matched_id = -1;
        for (const auto &bkv : active_battles) {
            const BattleData &old_b = bkv.second;
            bool same_pair = (old_b.attacker_id == atk_id && old_b.defender_id == def_id) ||
                             (old_b.attacker_id == def_id && old_b.defender_id == atk_id);
            if (!same_pair) continue;
            float dx = old_b.x - bx;
            float dy = old_b.y - by;
            if (dx * dx + dy * dy <= battle_merge_r2 * 1.6f) {
                matched_id = old_b.id;
                break;
            }
        }

        BattleData bd;
        if (matched_id > 0 && active_battles.count(matched_id)) {
            bd = active_battles[matched_id];
            bd.x = bd.x * 0.7f + bx * 0.3f;
            bd.y = bd.y * 0.7f + by * 0.3f;
            bd.attacker_id = atk_id;
            bd.defender_id = def_id;
            bd.attacker_power = atk_pow;
            bd.defender_power = def_pow;
            bd.progress = bd.progress * 0.82f + target_prog * 0.18f;
            bd.active_ticks++;
        } else {
            bd.id = next_battle_id++;
            bd.x = bx;
            bd.y = by;
            bd.attacker_id = atk_id;
            bd.defender_id = def_id;
            bd.attacker_power = atk_pow;
            bd.defender_power = def_pow;
            bd.progress = target_prog;
            bd.active_ticks = 1;
        }
        next_battles[bd.id] = bd;
    }
    active_battles = std::move(next_battles);

    // Emit throttled combat audio trigger for zoomed-in gunfire sound
    if (!active_battles.empty() && (sim_tick % 14 == 0)) {
        const BattleData *chosen = nullptr;
        for (const auto &bkv : active_battles) {
            if (bkv.second.attacker_id == human_country_id || bkv.second.defender_id == human_country_id) {
                chosen = &bkv.second;
                break;
            }
            if (!chosen) chosen = &bkv.second;
        }
        if (chosen) {
            push_event("combat_tick", "", chosen->x, chosen->y, chosen->attacker_id, chosen->defender_id);
        }
    }

    // 3. Process retreat, supply, org recovery, and movement (halted while in_combat!)
    for (auto it = units.begin(); it != units.end();) {
        UnitData &u = it->second;
        if (u.hp <= 0.0f) {
            it = units.erase(it);
            continue;
        }

        // Units stored inside a Military Base: zero attrition, 3x fast recovery, stay docked!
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
                if (!u.in_combat) {
                    u.hp = std::min(u.max_hp, u.hp + 0.45f);
                    u.org = std::min(u.max_org, u.org + 3.5f);
                }
                ++it;
                continue;
            }
        }

        // Retreat if organization collapses or critically damaged while in combat
        if (u.in_combat && (u.org <= 12.0f || u.hp <= u.max_hp * 0.20f)) {
            auto cit = countries.find(u.country_id);
            float cap_x = (cit != countries.end()) ? cit->second.cap_x : (grid_w * 0.5f);
            float cap_y = (cit != countries.end()) ? cit->second.cap_y : (grid_h * 0.5f);
            float rdx = cap_x - u.x;
            float rdy = cap_y - u.y;
            float rlen = std::max(1.0f, std::sqrt(rdx * rdx + rdy * rdy));
            float push_dist = 13.0f * sc;
            float rx = std::clamp(u.x + (rdx / rlen) * push_dist, 1.0f, static_cast<float>(grid_w - 2));
            float ry = std::clamp(u.y + (rdy / rlen) * push_dist, 1.0f, static_cast<float>(grid_h - 2));
            size_t ridx = static_cast<size_t>(static_cast<int>(ry)) * grid_w + static_cast<size_t>(static_cast<int>(rx));
            uint16_t rown = cell_owner[ridx];
            if (u.domain != 0 || (cell_terrain[ridx] > 0 && can_land_unit_enter_country(u.country_id, static_cast<int32_t>(rown)))) {
                u.x = rx;
                u.y = ry;
            }
            u.target_x = u.x;
            u.target_y = u.y;
            u.path_waypoints.clear();
            u.org = 26.0f;
            u.in_combat = false;
            if (u.country_id != human_country_id) {
                u.lasso_order_id = 0;
            }
        }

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
                        u.x = bit->second.x;
                        u.y = bit->second.y;
                        u.target_x = u.x;
                        u.target_y = u.y;
                        u.lasso_order_id = 0;
                        u.path_waypoints.clear();
                        ++it;
                        continue;
                    } else {
                        u.heading_to_base_id = 0;
                    }
                }
            }
        }

        int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
        int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
        size_t uidx = static_cast<size_t>(uy) * grid_w + ux;

        float max_sup = country_sup_cap.count(u.country_id) ? country_sup_cap[u.country_id] : 100.0f;
        if (u.domain == 0) {
            bool on_unsupplied = (cell_owner[uidx] == static_cast<uint16_t>(u.country_id) && !is_cell_supplied(uidx));
            u.encircled = on_unsupplied;
            if (u.encircled) {
                u.supply = std::max(0.0f, u.supply - 1.2f);
                if (u.supply < 10.0f) u.hp -= 0.40f;
            } else {
                if (u.supply > max_sup) u.supply = std::max(max_sup, u.supply - 0.8f);
                else u.supply = std::min(max_sup, u.supply + 1.2f);
                if (!u.in_combat) {
                    if (u.hp < u.max_hp) u.hp = std::min(u.max_hp, u.hp + 0.14f);
                    if (u.org < u.max_org) u.org = std::min(u.max_org, u.org + 1.25f);
                }
            }
        } else {
            if (u.supply > max_sup) u.supply = std::max(max_sup, u.supply - 0.8f);
            else u.supply = std::min(max_sup, u.supply + 1.2f);
            if (!u.in_combat && u.org < u.max_org) {
                u.org = std::min(u.max_org, u.org + 1.5f);
            }
        }

        if (has_cell_fallout(uidx)) {
            u.hp -= 0.6f;
        }
        if (u.hp <= 0.0f) {
            it = units.erase(it);
            continue;
        }

        // Land units pinned in combat DO NOT advance past the enemy line!
        if (u.in_combat && u.domain == 0) {
            ++it;
            continue;
        }

        // Follow A* waypoints cleanly (pops waypoint when reached!)
        float steer_tx = u.target_x;
        float steer_ty = u.target_y;
        while (!u.path_waypoints.empty()) {
            float wdx = u.path_waypoints.front().x - u.x;
            float wdy = u.path_waypoints.front().y - u.y;
            if (wdx * wdx + wdy * wdy <= (4.0f * sc) * (4.0f * sc)) {
                u.path_waypoints.erase(u.path_waypoints.begin());
            } else {
                steer_tx = u.path_waypoints.front().x;
                steer_ty = u.path_waypoints.front().y;
                break;
            }
        }

        // Autonomous tactical combat AI: idle warring land divisions intercept nearby enemy forces!
        float dx = steer_tx - u.x;
        float dy = steer_ty - u.y;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (u.domain == 0 && u.lasso_order_id == 0 && u.heading_to_base_id == 0 &&
            u.path_waypoints.empty() && dist <= 2.4f * sc && u.org > 25.0f && (sim_tick % 6 == 0)) {
            auto cit_u = countries.find(u.country_id);
            if (cit_u != countries.end() && !cit_u->second.wars_with.empty()) {
                float best_e_d2 = (22.0f * sc) * (22.0f * sc);
                float e_tx = -1.0f, e_ty = -1.0f;
                unit_spatial_grid.query_3x3(u.x, u.y, [&](int32_t euid) {
                    auto eit = units.find(euid);
                    if (eit == units.end() || eit->second.domain != 0 || eit->second.garrison_base_id > 0) return;
                    if (!are_at_war(u.country_id, eit->second.country_id)) return;
                    float edx = eit->second.x - u.x;
                    float edy = eit->second.y - u.y;
                    float ed2 = edx * edx + edy * edy;
                    if (ed2 < best_e_d2) {
                        size_t eidx = static_cast<size_t>(std::clamp(static_cast<int>(eit->second.y), 0, grid_h - 1)) * grid_w +
                                      static_cast<size_t>(std::clamp(static_cast<int>(eit->second.x), 0, grid_w - 1));
                        if (can_land_unit_enter_country(u.country_id, static_cast<int32_t>(cell_owner[eidx]))) {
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
                    dist = std::sqrt(dx * dx + dy * dy);
                }
            }
        }

        if (dist > 0.6f * sc) {
            float ter_mult = 1.0f;
            if (u.domain == 0) {
                uint8_t t = cell_terrain[uidx];
                if (t == 3) ter_mult = 0.48f;
                else if (t == 2 || t == 6) ter_mult = 0.72f;
            }
            float fuel_mult = 1.0f;
            auto cit_f = countries.find(u.country_id);
            if (cit_f != countries.end() && cit_f->second.oil_deficit && (u.domain > 0 || u.type_id != "infantry")) {
                fuel_mult = 0.58f; // Oil shortage slows tanks, mechanized, aviation & fleet by 42%
            }
            float step = u.speed * 0.26f * move_scale * ter_mult * fuel_mult * (0.4f + 0.6f * (u.supply / 100.0f));
            float step_d = std::min(step, dist);
            float base_ang = std::atan2(dy, dx);
            float nx = u.x + std::cos(base_ang) * step_d;
            float ny = u.y + std::sin(base_ang) * step_d;
            int inx = std::clamp(static_cast<int>(nx), 0, grid_w - 1);
            int iny = std::clamp(static_cast<int>(ny), 0, grid_h - 1);
            size_t nidx = static_cast<size_t>(iny) * grid_w + inx;
            uint8_t nter = cell_terrain[nidx];

            if (u.domain == 1) {
                u.x = nx;
                u.y = ny;
            } else if (u.domain == 2) {
                if (nter == 0) { u.x = nx; u.y = ny; }
            } else {
                if (is_land_cell_steppable(u.country_id, inx, iny)) {
                    u.x = nx;
                    u.y = ny;
                    u.stuck_ticks = 0;
                } else {
                    // 8-angle tangential detour smoothly slides around rivers, coasts & neutral borders!
                    static constexpr float kDetourDeg[8] = {35.0f, -35.0f, 65.0f, -65.0f, 95.0f, -95.0f, 125.0f, -125.0f};
                    bool slid = false;
                    for (int k = 0; k < 8; ++k) {
                        float ang = base_ang + kDetourDeg[k] * (3.14159265f / 180.0f);
                        float sx_p = std::clamp(u.x + std::cos(ang) * step_d, 1.0f, static_cast<float>(grid_w - 2));
                        float sy_p = std::clamp(u.y + std::sin(ang) * step_d, 1.0f, static_cast<float>(grid_h - 2));
                        if (is_land_cell_steppable(u.country_id, static_cast<int>(sx_p), static_cast<int>(sy_p))) {
                            u.x = sx_p;
                            u.y = sy_p;
                            slid = true;
                            break;
                        }
                    }
                    if (!slid) {
                        u.stuck_ticks = std::min<uint8_t>(20, u.stuck_ticks + 1);
                        if (u.stuck_ticks == 3) {
                            // Auto-recompute full A* detour around obstacle!
                            Vector2 safe_t = clamp_move_to_allowed_border(u.country_id, u.x, u.y, u.target_x, u.target_y, nullptr);
                            u.target_x = safe_t.x;
                            u.target_y = safe_t.y;
                            u.path_waypoints = compute_land_path(u.country_id, u.x, u.y, u.target_x, u.target_y);
                        } else if (u.stuck_ticks >= 12) {
                            // Already right at closest reachable border point -> hold cleanly
                            u.target_x = u.x;
                            u.target_y = u.y;
                            u.path_waypoints.clear();
                            u.stuck_ticks = 0;
                        }
                    } else {
                        u.stuck_ticks = 0;
                    }
                }
            }
        }
        ++it;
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

        // 1. HARD STOP if an active battle is raging in this sector!
        for (const auto &bkv : active_battles) {
            const BattleData &bd = bkv.second;
            bool relevant = (bd.attacker_id == cid && bd.defender_id == static_cast<int32_t>(enemy_id)) ||
                            (bd.defender_id == cid && bd.attacker_id == static_cast<int32_t>(enemy_id));
            if (!relevant) continue;
            float bdx = bd.x - fx;
            float bdy = bd.y - fy;
            if (bdx * bdx + bdy * bdy <= battle_block_r2) {
                return; // Capture paused while divisions fight for this sector!
            }
        }

        // 2 & 3. SINGLE O(1) 3x3 SPATIAL QUERY with COMBAT WIDTH CAP (max 3 advancing divs per pixel!)
        bool blocked_by_enemy = false;
        double local_atk = 0.0;
        int32_t atk_divs_counted = 0;
        bool has_artillery_support = false;
        double cas_mult = 1.0;

        unit_spatial_grid.query_3x3(fx, fy, [&](int32_t uid) {
            if (blocked_by_enemy) return;
            auto uit = units.find(uid);
            if (uit == units.end()) return;
            const UnitData &u = uit->second;
            float dx = u.x - fx;
            float dy = u.y - fy;
            float d2 = dx * dx + dy * dy;

            if (u.country_id == static_cast<int32_t>(enemy_id) && u.domain == 0) {
                if (d2 <= enemy_block_r2) {
                    blocked_by_enemy = true;
                }
            } else if (u.country_id == cid && u.garrison_base_id == 0) {
                if (u.domain == 0) {
                    if (!u.in_combat && u.org > 18.0f && d2 <= land_atk_r2) {
                        if (u.type_id == "artillery" || u.type_id == "mlrs") has_artillery_support = true;
                        if (atk_divs_counted < 3) {
                            atk_divs_counted++;
                            double sup_m = u.encircled ? 0.35 : (0.45 + 0.55 * static_cast<double>(u.supply) / 100.0);
                            double dist_m = 1.0 - 0.45 * std::sqrt(d2 / land_atk_r2);
                            local_atk += (static_cast<double>(u.breakthrough) * 0.75 + static_cast<double>(u.attack) * 0.45) * sup_m * dist_m;
                        }
                    }
                } else if (u.domain == 1 && d2 <= cas_air_r2) {
                    cas_mult = std::min(1.45, cas_mult + 0.15);
                }
            }
        });

        if (blocked_by_enemy || atk_divs_counted == 0 || local_atk <= 0.1) return;
        local_atk *= cas_mult;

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
        double organic_var = 0.62 + 0.76 * static_cast<double>(hash2d(ix, iy, cid * 17 + static_cast<int>(enemy_id)));

        // Balanced HoI4-paced capture bounded by Combat Width (3 active divs/cell)
        double raw_delta = (local_atk / std::max(1.0, def_res)) * 0.165 * organic_var;
        double delta_cap = std::clamp(raw_delta, 1.8, 15.5);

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

        // Smart persistent nearest-sector assignment: each division advances cleanly into its nearest enemy cell/unit!
        if (!frontier.empty() && (sim_tick % 6 == 0)) {
            const size_t f_stride = std::max<size_t>(1, frontier.size() / 96);
            for (UnitData *u : attackers) {
                if (u->in_combat) continue;
                int tx_cur = std::clamp(static_cast<int>(u->target_x), 0, grid_w - 1);
                int ty_cur = std::clamp(static_cast<int>(u->target_y), 0, grid_h - 1);
                uint16_t cur_tgt_own = cell_owner[static_cast<size_t>(ty_cur) * grid_w + tx_cur];
                float dist_tgt = std::hypot(u->target_x - u->x, u->target_y - u->y);

                // First priority: engage nearby enemy ground division blocking our lasso advance!
                float best_ed2 = (26.0f * sc) * (26.0f * sc);
                float enemy_tx = -1.0f, enemy_ty = -1.0f;
                unit_spatial_grid.query_3x3(u->x, u->y, [&](int32_t euid) {
                    auto eit = units.find(euid);
                    if (eit == units.end() || eit->second.domain != 0) return;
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
                    u->target_x = enemy_tx;
                    u->target_y = enemy_ty;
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
                u->target_x = static_cast<float>(best_fidx % grid_w);
                u->target_y = static_cast<float>(best_fidx / grid_w);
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

    // Part B: Autonomous frontline occupation for ALL non-lasso warring land divisions adjacent to enemy territory!
    if (sim_tick % 2 == 0) {
        std::unordered_map<int32_t, std::vector<UnitData *>> free_war_divs;
        for (auto &ukv : units) {
            UnitData &u = ukv.second;
            if (u.domain == 0 && u.lasso_order_id == 0 && u.garrison_base_id == 0 && !u.in_combat && u.org > 18.0f) {
                auto cit = countries.find(u.country_id);
                if (cit != countries.end() && !cit->second.wars_with.empty()) {
                    free_war_divs[u.country_id].push_back(&u);
                }
            }
        }
        const int rad_i = std::clamp(static_cast<int>(std::round(4.5f * sc)), 3, 8);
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
                        if (dx * dx + dy * dy > rad_i * rad_i) continue;
                        uint32_t idx = static_cast<uint32_t>(ny * grid_w + nx);
                        uint16_t own = cell_owner[idx];
                        if (own > 0 && own != static_cast<uint16_t>(cid) &&
                            are_at_war(cid, own) && is_border_cell_adjacent_to(idx, cid)) {
                            apply_frontline_progress(idx, cid);
                            if (++touched >= 18) break;
                        }
                    }
                    if (touched >= 18) break;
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
    step_calendar();
    step_economy_and_demographics();
    step_research_and_nukes();
    step_ai_brains();
    step_units_and_combat();
    step_projectiles_and_explosions();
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
    d["gas"] = c.res_gas;
    d["coal"] = c.res_coal;
    d["steel"] = c.res_steel;
    d["tungsten"] = c.res_tungsten;
    d["rare"] = c.res_tungsten;
    d["uranium"] = c.res_uranium;
    d["enriched_uranium"] = c.res_enriched_uranium;
    d["food"] = c.res_food;
    d["power"] = c.res_power;

    auto mk_res_d = [](double stock, double prod, double ca, double ci, double tr, bool def) -> Dictionary {
        Dictionary rd;
        rd["stock"] = std::round(stock * 10.0) / 10.0;
        rd["prod"] = std::round(prod * 10.0) / 10.0;
        rd["cons_army"] = std::round(ca * 10.0) / 10.0;
        rd["cons_ind"] = std::round(ci * 10.0) / 10.0;
        rd["trade"] = std::round(tr * 10.0) / 10.0;
        rd["net"] = std::round((prod - ca - ci + tr) * 10.0) / 10.0;
        rd["deficit"] = def;
        return rd;
    };
    Dictionary rbal;
    rbal["oil"] = mk_res_d(c.res_oil, c.prod_oil, c.cons_oil_army, c.cons_oil_ind, c.trade_oil, c.oil_deficit);
    rbal["gas"] = mk_res_d(c.res_gas, c.prod_gas, 0.0, c.cons_gas_ind, c.trade_gas, c.gas_deficit);
    rbal["coal"] = mk_res_d(c.res_coal, c.prod_coal, 0.0, c.cons_coal_ind, c.trade_coal, c.coal_deficit);
    rbal["steel"] = mk_res_d(c.res_steel, c.prod_steel, 0.0, c.cons_steel_ind, c.trade_steel, c.steel_deficit);
    rbal["rare"] = mk_res_d(c.res_tungsten, c.prod_rare, 0.0, c.cons_rare_ind, c.trade_rare, c.rare_deficit);
    d["res_balance"] = rbal;
    d["trade_treasury_daily"] = std::round(c.trade_treasury_daily * 10.0) / 10.0;
    d["oil_deficit"] = c.oil_deficit;
    d["steel_deficit"] = c.steel_deficit;
    d["rare_deficit"] = c.rare_deficit;

    d["nukes_tactical"] = c.nukes_tactical;
    d["nukes_strategic"] = c.nukes_strategic;
    d["missiles_iskander"] = c.missiles_iskander;
    d["missiles_oreshnik"] = c.missiles_oreshnik;
    d["missiles_solntsepek"] = c.missiles_solntsepek;
    d["can_nuke_tactical"] = has_tech(c, "nuc_warheads");
    d["can_nuke_strategic"] = has_tech(c, "nuc_icbm");
    d["active_research"] = String::utf8(c.active_research_id.c_str());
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
    d["gas_fields"] = r.gas_fields;
    d["coal_mines"] = r.coal_mines;
    d["steel_mines"] = r.steel_mines;
    d["tungsten_mines"] = r.tungsten_mines;
    d["uranium_mines"] = r.uranium_mines;
    d["farms"] = r.farms;
    d["dep_oil"] = static_cast<int32_t>(r.dep_oil);
    d["dep_gas"] = static_cast<int32_t>(r.dep_gas);
    d["dep_coal"] = static_cast<int32_t>(r.dep_coal);
    d["dep_steel"] = static_cast<int32_t>(r.dep_steel);
    d["dep_rare"] = static_cast<int32_t>(r.dep_rare);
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
        d["id"] = u.id;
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
        d["firing_recent"] = (u.last_fire_tick > 0 && sim_tick >= u.last_fire_tick && (sim_tick - u.last_fire_tick) <= 6);
        d["fire_tx"] = u.last_fire_tx;
        d["fire_ty"] = u.last_fire_ty;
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
                bit = military_bases.erase(bit);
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
        std::vector<int32_t> cand_units;
        for (const auto &ukv : units) {
            if (ukv.second.country_id == target_id && ukv.second.garrison_base_id == 0) {
                cand_units.push_back(ukv.first);
            }
        }
        std::sort(cand_units.begin(), cand_units.end(), [&](int32_t u1, int32_t u2) {
            return units[u1].attack > units[u2].attack;
        });
        int32_t take_u = std::min<int32_t>(6, static_cast<int32_t>(cand_units.size()) / 4);
        for (int32_t i = 0; i < take_u; ++i) {
            UnitData &u = units[cand_units[i]];
            u.country_id = actor_id;
            u.lasso_order_id = 0;
            u.in_combat = false;
            u.x = a.cap_x;
            u.y = a.cap_y;
            u.target_x = a.cap_x;
            u.target_y = a.cap_y;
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

int32_t PixelWarSim::cmd_garrison_units_to_base(int32_t country_id, const PackedInt32Array &unit_ids, int32_t base_id) {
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
        auto uit = units.find(unit_ids[i]);
        if (uit == units.end() || uit->second.country_id != country_id) continue;
        UnitData &u = uit->second;
        if (u.domain == 2 || u.garrison_base_id == base_id) continue;
        u.garrison_base_id = 0;
        u.lasso_order_id = 0;
        float dist = std::hypot(mb.x - u.x, mb.y - u.y);
        if (dist <= 11.0f * sc) {
            u.garrison_base_id = base_id;
            u.heading_to_base_id = 0;
            u.x = mb.x;
            u.y = mb.y;
            u.target_x = mb.x;
            u.target_y = mb.y;
            u.path_waypoints.clear();
        } else {
            u.heading_to_base_id = base_id;
            u.target_x = mb.x;
            u.target_y = mb.y;
            if (u.domain == 0) {
                u.path_waypoints = compute_land_path(country_id, u.x, u.y, mb.x, mb.y);
            } else {
                u.path_waypoints.clear();
            }
        }
        ordered++;
    }
    prune_abandoned_human_lassos(country_id);
    return ordered;
}

int32_t PixelWarSim::cmd_deploy_units_from_base(int32_t country_id, int32_t base_id,
                                                const PackedInt32Array &unit_ids, float deploy_tx, float deploy_ty) {
    auto bit = military_bases.find(base_id);
    if (bit == military_bases.end()) return 0;
    const MilitaryBaseData &mb = bit->second;

    std::unordered_set<int32_t> filter_ids;
    for (int i = 0; i < unit_ids.size(); ++i) filter_ids.insert(unit_ids[i]);

    std::vector<UnitData *> to_deploy;
    for (auto &ukv : units) {
        UnitData &u = ukv.second;
        if (u.country_id != country_id || u.garrison_base_id != base_id) continue;
        if (!filter_ids.empty() && filter_ids.count(u.id) == 0) continue;
        to_deploy.push_back(&u);
    }
    if (to_deploy.empty()) return 0;

    const float sc = grid_scale_factor();
    PackedInt32Array deployed_ids;
    deployed_ids.resize(static_cast<int64_t>(to_deploy.size()));
    for (size_t i = 0; i < to_deploy.size(); ++i) {
        UnitData *u = to_deploy[i];
        u->garrison_base_id = 0;
        u->heading_to_base_id = 0;
        float ang = (static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, to_deploy.size()))) * 6.2831853f;
        float r = 4.2f * sc;
        float sx = std::clamp(mb.x + std::cos(ang) * r, 1.0f, static_cast<float>(grid_w - 2));
        float sy = std::clamp(mb.y + std::sin(ang) * r, 1.0f, static_cast<float>(grid_h - 2));
        if (u->domain == 0 && !is_land_cell_steppable(country_id, static_cast<int>(sx), static_cast<int>(sy))) {
            sx = mb.x;
            sy = mb.y;
        }
        u->x = sx;
        u->y = sy;
        u->target_x = sx;
        u->target_y = sy;
        u->path_waypoints.clear();
        deployed_ids.set(static_cast<int64_t>(i), u->id);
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

    // PWSV v7 MP/Co-op Delta: 5-Resource Balance, Trade, Arms Shipments, Missiles & Live VFX Pools
    w.write_pod(static_cast<uint32_t>(countries.size()));
    for (const auto &ckv : countries) {
        const auto &c = ckv.second;
        w.write_pod(c.id);
        w.write_pod(c.res_gas);
        w.write_pod(c.res_coal);
        w.write_pod(c.prod_oil); w.write_pod(c.prod_gas); w.write_pod(c.prod_coal); w.write_pod(c.prod_steel); w.write_pod(c.prod_rare);
        w.write_pod(c.cons_oil_army); w.write_pod(c.cons_oil_ind); w.write_pod(c.cons_gas_ind); w.write_pod(c.cons_coal_ind);
        w.write_pod(c.cons_steel_ind); w.write_pod(c.cons_rare_ind);
        w.write_pod(c.trade_oil); w.write_pod(c.trade_gas); w.write_pod(c.trade_coal); w.write_pod(c.trade_steel); w.write_pod(c.trade_rare);
        w.write_pod(c.trade_treasury_daily);
        uint8_t dflags = (c.oil_deficit ? 1u : 0u) | (c.gas_deficit ? 2u : 0u) | (c.coal_deficit ? 4u : 0u) |
                         (c.steel_deficit ? 8u : 0u) | (c.rare_deficit ? 16u : 0u);
        w.write_pod(dflags);
        w.write_pod(c.missiles_iskander);
        w.write_pod(c.missiles_oreshnik);
        w.write_pod(c.missiles_solntsepek);
    }
    w.write_pod(static_cast<uint32_t>(trade_contracts.size()));
    for (const auto &tc : trade_contracts) {
        w.write_pod(tc.id); w.write_pod(tc.buyer_id); w.write_pod(tc.seller_id);
        w.write_str(tc.resource_type); w.write_pod(tc.daily_amount); w.write_pod(tc.unit_price);
        w.write_pod(tc.daily_cost); w.write_str(tc.route_type); w.write_pod(tc.active);
    }
    w.write_pod(static_cast<uint32_t>(arms_shipments.size()));
    for (const auto &sh : arms_shipments) {
        w.write_pod(sh.id); w.write_pod(sh.buyer_id); w.write_pod(sh.seller_id);
        w.write_str(sh.unit_type); w.write_str(sh.model_name); w.write_pod(sh.count);
        w.write_pod(sh.total_cost); w.write_pod(sh.dest_region_id); w.write_pod(sh.days_left);
        w.write_pod(sh.total_days); w.write_pod(sh.is_mercenary);
    }
    w.write_pod(static_cast<uint32_t>(missile_production_queue.size()));
    for (const auto &mo : missile_production_queue) {
        w.write_pod(mo.id); w.write_pod(mo.country_id); w.write_str(mo.missile_type);
        w.write_pod(mo.count); w.write_pod(mo.days_left); w.write_pod(mo.total_days);
    }
    uint32_t active_p = 0;
    for (const auto &p : projectile_pool) if (p.active) active_p++;
    w.write_pod(active_p);
    for (const auto &p : projectile_pool) {
        if (!p.active) continue;
        w.write_pod(p.id); w.write_pod(p.kind); w.write_pod(p.payload_id);
        w.write_pod(p.x0); w.write_pod(p.y0); w.write_pod(p.x1); w.write_pod(p.y1);
        w.write_pod(p.x); w.write_pod(p.y); w.write_pod(p.prev_x); w.write_pod(p.prev_y);
        w.write_pod(p.altitude); w.write_pod(p.arc_height); w.write_pod(p.progress);
        w.write_pod(p.attacker_cid); w.write_pod(p.target_cid);
    }
    uint32_t active_e = 0;
    for (const auto &e : explosion_pool) if (e.active) active_e++;
    w.write_pod(active_e);
    for (const auto &e : explosion_pool) {
        if (!e.active) continue;
        w.write_pod(e.id); w.write_pod(e.kind); w.write_pod(e.x); w.write_pod(e.y);
        w.write_pod(e.radius); w.write_pod(e.age); w.write_pod(e.max_age); w.write_pod(e.seed);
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
            u.id = r.read_pod<int32_t>();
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
            int32_t uid = r.read_pod<int32_t>();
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
    // PWSV v7 MP/Co-op Delta: 5-Resource Balance, Trade, Arms Shipments, Missiles & Live VFX Pools
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t v7c = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < v7c && r.ok; ++i) {
            int32_t cid = r.read_pod<int32_t>();
            double rgas = r.read_pod<double>();
            double rcoal = r.read_pod<double>();
            double po = r.read_pod<double>(), pg = r.read_pod<double>(), pc = r.read_pod<double>(), ps = r.read_pod<double>(), pr = r.read_pod<double>();
            double coa = r.read_pod<double>(), coi = r.read_pod<double>(), cgi = r.read_pod<double>(), cci = r.read_pod<double>();
            double csi = r.read_pod<double>(), cri = r.read_pod<double>();
            double to = r.read_pod<double>(), tg = r.read_pod<double>(), tc_v = r.read_pod<double>(), ts = r.read_pod<double>(), tr_v = r.read_pod<double>();
            double ttd = r.read_pod<double>();
            uint8_t df = r.read_pod<uint8_t>();
            int32_t mi = r.read_pod<int32_t>(), mo = r.read_pod<int32_t>(), ms = r.read_pod<int32_t>();
            if (countries.count(cid)) {
                auto &c = countries[cid];
                c.res_gas = rgas; c.res_coal = rcoal;
                c.prod_oil = po; c.prod_gas = pg; c.prod_coal = pc; c.prod_steel = ps; c.prod_rare = pr;
                c.cons_oil_army = coa; c.cons_oil_ind = coi; c.cons_gas_ind = cgi; c.cons_coal_ind = cci;
                c.cons_steel_ind = csi; c.cons_rare_ind = cri;
                c.trade_oil = to; c.trade_gas = tg; c.trade_coal = tc_v; c.trade_steel = ts; c.trade_rare = tr_v;
                c.trade_treasury_daily = ttd;
                c.oil_deficit = (df & 1u) != 0; c.gas_deficit = (df & 2u) != 0; c.coal_deficit = (df & 4u) != 0;
                c.steel_deficit = (df & 8u) != 0; c.rare_deficit = (df & 16u) != 0;
                c.missiles_iskander = mi; c.missiles_oreshnik = mo; c.missiles_solntsepek = ms;
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t tcc = r.read_pod<uint32_t>();
        if (r.ok && tcc < 2048) {
            trade_contracts.clear();
            for (uint32_t i = 0; i < tcc && r.ok; ++i) {
                ResourceTradeContract tc;
                tc.id = r.read_pod<int32_t>(); tc.buyer_id = r.read_pod<int32_t>(); tc.seller_id = r.read_pod<int32_t>();
                tc.resource_type = r.read_str(); tc.daily_amount = r.read_pod<double>(); tc.unit_price = r.read_pod<double>();
                tc.daily_cost = r.read_pod<double>(); tc.route_type = r.read_str(); tc.active = r.read_pod<bool>();
                trade_contracts.push_back(std::move(tc));
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t shc = r.read_pod<uint32_t>();
        if (r.ok && shc < 2048) {
            arms_shipments.clear();
            for (uint32_t i = 0; i < shc && r.ok; ++i) {
                ArmsShipment sh;
                sh.id = r.read_pod<int32_t>(); sh.buyer_id = r.read_pod<int32_t>(); sh.seller_id = r.read_pod<int32_t>();
                sh.unit_type = r.read_str(); sh.model_name = r.read_str(); sh.count = r.read_pod<int32_t>();
                sh.total_cost = r.read_pod<double>(); sh.dest_region_id = r.read_pod<int32_t>();
                sh.days_left = r.read_pod<int32_t>(); sh.total_days = r.read_pod<int32_t>(); sh.is_mercenary = r.read_pod<bool>();
                arms_shipments.push_back(std::move(sh));
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t moc = r.read_pod<uint32_t>();
        if (r.ok && moc < 2048) {
            missile_production_queue.clear();
            for (uint32_t i = 0; i < moc && r.ok; ++i) {
                MissileProductionOrder mo;
                mo.id = r.read_pod<int32_t>(); mo.country_id = r.read_pod<int32_t>(); mo.missile_type = r.read_str();
                mo.count = r.read_pod<int32_t>(); mo.days_left = r.read_pod<int32_t>(); mo.total_days = r.read_pod<int32_t>();
                missile_production_queue.push_back(std::move(mo));
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t ap = r.read_pod<uint32_t>();
        if (r.ok && ap <= MAX_PROJECTILES) {
            projectile_pool.assign(MAX_PROJECTILES, CombatProjectile{});
            for (uint32_t i = 0; i < ap && r.ok; ++i) {
                CombatProjectile &p = projectile_pool[i];
                p.active = true;
                p.id = r.read_pod<int32_t>(); p.kind = r.read_pod<uint8_t>(); p.payload_id = r.read_pod<uint8_t>();
                p.x0 = r.read_pod<float>(); p.y0 = r.read_pod<float>(); p.x1 = r.read_pod<float>(); p.y1 = r.read_pod<float>();
                p.x = r.read_pod<float>(); p.y = r.read_pod<float>(); p.prev_x = r.read_pod<float>(); p.prev_y = r.read_pod<float>();
                p.altitude = r.read_pod<float>(); p.arc_height = r.read_pod<float>(); p.progress = r.read_pod<float>();
                p.attacker_cid = r.read_pod<int32_t>(); p.target_cid = r.read_pod<int32_t>();
            }
        }
    }
    if (r.ok && r.pos + 4 <= r.size) {
        uint32_t ae = r.read_pod<uint32_t>();
        if (r.ok && ae <= MAX_EXPLOSIONS) {
            explosion_pool.assign(MAX_EXPLOSIONS, CombatExplosion{});
            for (uint32_t i = 0; i < ae && r.ok; ++i) {
                CombatExplosion &e = explosion_pool[i];
                e.active = true;
                e.id = r.read_pod<int32_t>(); e.kind = r.read_pod<uint8_t>();
                e.x = r.read_pod<float>(); e.y = r.read_pod<float>();
                e.radius = r.read_pod<float>(); e.age = r.read_pod<float>(); e.max_age = r.read_pod<float>(); e.seed = r.read_pod<float>();
            }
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
        w.write_str(mb.name); w.write_pod(mb.x); w.write_pod(mb.y);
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
    }
    w.write_pod(static_cast<uint32_t>(alliances.size()));
    for (const auto &akv : alliances) {
        w.write_pod(akv.first);
        w.write_str(akv.second.charter_type);
        w.write_pod(akv.second.council_cooldown_days);
        w.write_pod(akv.second.exercises_cooldown_days);
    }

    // PWSV v7: Strategic Resources, Real-World Deposits, Trade Contracts, Arms Shipments & Missiles
    w.write_pod(next_trade_contract_id);
    w.write_pod(next_arms_shipment_id);
    w.write_pod(next_missile_prod_id);
    w.write_pod(static_cast<uint32_t>(regions.size()));
    for (const auto &rkv : regions) {
        w.write_pod(rkv.first);
        w.write_pod(rkv.second.gas_fields);
        w.write_pod(rkv.second.coal_mines);
        w.write_pod(rkv.second.dep_oil);
        w.write_pod(rkv.second.dep_gas);
        w.write_pod(rkv.second.dep_coal);
        w.write_pod(rkv.second.dep_steel);
        w.write_pod(rkv.second.dep_rare);
    }
    w.write_pod(static_cast<uint32_t>(countries.size()));
    for (const auto &ckv : countries) {
        w.write_pod(ckv.first);
        w.write_pod(ckv.second.res_gas);
        w.write_pod(ckv.second.res_coal);
        w.write_pod(ckv.second.missiles_iskander);
        w.write_pod(ckv.second.missiles_oreshnik);
        w.write_pod(ckv.second.missiles_solntsepek);
    }
    w.write_pod(static_cast<uint32_t>(trade_contracts.size()));
    for (const auto &tc : trade_contracts) {
        w.write_pod(tc.id); w.write_pod(tc.buyer_id); w.write_pod(tc.seller_id);
        w.write_str(tc.resource_type); w.write_pod(tc.daily_amount); w.write_pod(tc.unit_price);
        w.write_pod(tc.daily_cost); w.write_str(tc.route_type); w.write_pod(tc.active);
    }
    w.write_pod(static_cast<uint32_t>(arms_shipments.size()));
    for (const auto &sh : arms_shipments) {
        w.write_pod(sh.id); w.write_pod(sh.buyer_id); w.write_pod(sh.seller_id);
        w.write_str(sh.unit_type); w.write_str(sh.model_name); w.write_pod(sh.count);
        w.write_pod(sh.total_cost); w.write_pod(sh.dest_region_id); w.write_pod(sh.days_left);
        w.write_pod(sh.total_days); w.write_pod(sh.is_mercenary);
    }
    w.write_pod(static_cast<uint32_t>(missile_production_queue.size()));
    for (const auto &mo : missile_production_queue) {
        w.write_pod(mo.id); w.write_pod(mo.country_id); w.write_str(mo.missile_type);
        w.write_pod(mo.count); w.write_pod(mo.days_left); w.write_pod(mo.total_days);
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
    next_unit_id = r.read_pod<int32_t>();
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
        u.id = r.read_pod<int32_t>();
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
            mb.name = r.read_str(); mb.x = r.read_pod<float>(); mb.y = r.read_pod<float>();
            mb.level = r.read_pod<int32_t>(); mb.fort_level = r.read_pod<int32_t>(); mb.aa_level = r.read_pod<int32_t>();
            mb.supply_stock = r.read_pod<float>(); mb.build_days_left = r.read_pod<int32_t>(); mb.total_build_days = r.read_pod<int32_t>();
            military_bases[mb.id] = std::move(mb);
        }

        uint32_t ugcnt = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < ugcnt && r.ok; ++i) {
            int32_t uid = r.read_pod<int32_t>();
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
            if (countries.count(cid)) {
                auto &c = countries[cid];
                c.aggression_infamy = inf; c.un_sanctions_days = uns; c.npt_isolation_days = npt;
                c.nato_sanctions_days = nat; c.csto_exercise_bonus_days = cst; c.lend_lease_received_count = llc;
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

    trade_contracts.clear();
    arms_shipments.clear();
    missile_production_queue.clear();
    projectile_pool.assign(MAX_PROJECTILES, CombatProjectile{});
    explosion_pool.assign(MAX_EXPLOSIONS, CombatExplosion{});
    next_trade_contract_id = 1;
    next_arms_shipment_id = 1;
    next_missile_prod_id = 1;
    if (ver >= 7u && r.ok) {
        next_trade_contract_id = r.read_pod<int32_t>();
        next_arms_shipment_id = r.read_pod<int32_t>();
        next_missile_prod_id = r.read_pod<int32_t>();
        uint32_t rv7 = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < rv7 && r.ok; ++i) {
            int32_t rid = r.read_pod<int32_t>();
            int32_t gf = r.read_pod<int32_t>();
            int32_t cm = r.read_pod<int32_t>();
            uint8_t doil = r.read_pod<uint8_t>(), dgas = r.read_pod<uint8_t>(), dcoal = r.read_pod<uint8_t>();
            uint8_t dsteel = r.read_pod<uint8_t>(), drare = r.read_pod<uint8_t>();
            if (regions.count(rid)) {
                auto &reg = regions[rid];
                reg.gas_fields = gf; reg.coal_mines = cm;
                reg.dep_oil = doil; reg.dep_gas = dgas; reg.dep_coal = dcoal; reg.dep_steel = dsteel; reg.dep_rare = drare;
            }
        }
        uint32_t cv7 = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < cv7 && r.ok; ++i) {
            int32_t cid = r.read_pod<int32_t>();
            double rg = r.read_pod<double>(), rc = r.read_pod<double>();
            int32_t mi = r.read_pod<int32_t>(), mo = r.read_pod<int32_t>(), ms = r.read_pod<int32_t>();
            if (countries.count(cid)) {
                auto &c = countries[cid];
                c.res_gas = rg; c.res_coal = rc;
                c.missiles_iskander = mi; c.missiles_oreshnik = mo; c.missiles_solntsepek = ms;
            }
        }
        uint32_t tcc = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < tcc && r.ok; ++i) {
            ResourceTradeContract tc;
            tc.id = r.read_pod<int32_t>(); tc.buyer_id = r.read_pod<int32_t>(); tc.seller_id = r.read_pod<int32_t>();
            tc.resource_type = r.read_str(); tc.daily_amount = r.read_pod<double>(); tc.unit_price = r.read_pod<double>();
            tc.daily_cost = r.read_pod<double>(); tc.route_type = r.read_str(); tc.active = r.read_pod<bool>();
            trade_contracts.push_back(std::move(tc));
        }
        uint32_t shc = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < shc && r.ok; ++i) {
            ArmsShipment sh;
            sh.id = r.read_pod<int32_t>(); sh.buyer_id = r.read_pod<int32_t>(); sh.seller_id = r.read_pod<int32_t>();
            sh.unit_type = r.read_str(); sh.model_name = r.read_str(); sh.count = r.read_pod<int32_t>();
            sh.total_cost = r.read_pod<double>(); sh.dest_region_id = r.read_pod<int32_t>();
            sh.days_left = r.read_pod<int32_t>(); sh.total_days = r.read_pod<int32_t>(); sh.is_mercenary = r.read_pod<bool>();
            arms_shipments.push_back(std::move(sh));
        }
        uint32_t moc = r.read_pod<uint32_t>();
        for (uint32_t i = 0; i < moc && r.ok; ++i) {
            MissileProductionOrder mo;
            mo.id = r.read_pod<int32_t>(); mo.country_id = r.read_pod<int32_t>(); mo.missile_type = r.read_str();
            mo.count = r.read_pod<int32_t>(); mo.days_left = r.read_pod<int32_t>(); mo.total_days = r.read_pod<int32_t>();
            missile_production_queue.push_back(std::move(mo));
        }
    } else if (ver < 7u) {
        init_world_resource_deposits();
        init_starting_missiles();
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
