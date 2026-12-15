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
constexpr uint32_t PWSV_VERSION = 3u;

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
    ClassDB::bind_method(D_METHOD("cmd_start_research", "country_id", "tech_id"), &PixelWarSim::cmd_start_research);
    ClassDB::bind_method(D_METHOD("cmd_train_unit", "country_id", "unit_type", "region_id", "variant_name"),
                         &PixelWarSim::cmd_train_unit);
    ClassDB::bind_method(D_METHOD("cmd_submit_lasso_order", "country_id", "polygon", "arrow_mode"),
                         &PixelWarSim::cmd_submit_lasso_order);
    ClassDB::bind_method(D_METHOD("cmd_submit_lasso_for_units", "country_id", "polygon", "arrow_mode", "unit_ids"),
                         &PixelWarSim::cmd_submit_lasso_for_units);
    ClassDB::bind_method(D_METHOD("cmd_clear_lasso_orders", "country_id"), &PixelWarSim::cmd_clear_lasso_orders);
    ClassDB::bind_method(D_METHOD("cmd_move_unit", "country_id", "unit_id", "tx", "ty"), &PixelWarSim::cmd_move_unit);
    ClassDB::bind_method(D_METHOD("cmd_move_units_group", "country_id", "unit_ids", "tx", "ty"),
                         &PixelWarSim::cmd_move_units_group);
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

    ClassDB::bind_method(D_METHOD("pop_network_delta"), &PixelWarSim::pop_network_delta);
    ClassDB::bind_method(D_METHOD("apply_network_delta", "bytes"), &PixelWarSim::apply_network_delta);
    ClassDB::bind_method(D_METHOD("serialize_world_bytes"), &PixelWarSim::serialize_world_bytes);
    ClassDB::bind_method(D_METHOD("deserialize_world_bytes", "compressed"), &PixelWarSim::deserialize_world_bytes);
    ClassDB::bind_method(D_METHOD("save_world_to_file", "path"), &PixelWarSim::save_world_to_file);
    ClassDB::bind_method(D_METHOD("load_world_from_file", "path"), &PixelWarSim::load_world_from_file);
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

void PixelWarSim::push_event(const std::string &cat, const std::string &msg, float x, float y,
                             int32_t actor, int32_t target, float fx, float fy, bool flag) {
    if (recent_events.size() > 64) {
        recent_events.erase(recent_events.begin());
    }
    SimEvent ev;
    ev.category = cat;
    ev.message = msg;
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
                    u.cost_manpower = static_cast<int64_t>(ud.get("cost_manpower", 10000));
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
    for (auto &kv : countries) {
        kv.second.total_population = 0;
        kv.second.housing_capacity = 0;
        kv.second.alive = false;
    }
    for (const auto &rkv : regions) {
        const auto &r = rkv.second;
        auto it = countries.find(r.owner_id);
        if (it != countries.end()) {
            it->second.total_population += r.population;
            it->second.housing_capacity += r.housing_capacity;
            it->second.alive = true;
            if (r.is_capital) {
                it->second.cap_x = r.cx;
                it->second.cap_y = r.cy;
            }
        }
    }
    for (auto &kv : countries) {
        auto &c = kv.second;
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
    active_battles.clear();
    construction_queue.clear();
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
    active_battles.clear();
    construction_queue.clear();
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
    int32_t base_days = 7;
    if (bt == "housing") { cost_t = 90.0; cost_steel = 10.0; base_days = 4; }
    else if (bt == "civ_factory") { cost_t = 220.0; cost_steel = 30.0; base_days = 10; }
    else if (bt == "mil_factory") { cost_t = 240.0; cost_steel = 35.0; base_days = 11; }
    else if (bt == "dockyard") { cost_t = 260.0; cost_steel = 40.0; base_days = 12; if (!r.is_coastal) return false; }
    else if (bt == "power_plant") { cost_t = 180.0; cost_steel = 20.0; base_days = 8; }
    else if (bt == "infrastructure") { cost_t = 140.0; cost_steel = 20.0; base_days = 6; }
    else if (bt == "bunker") { cost_t = 170.0; cost_steel = 35.0; base_days = 8; }
    else if (bt == "aa_battery") { cost_t = 190.0; cost_steel = 25.0; base_days = 7; }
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
    if (c.treasury < total_t || c.res_steel < total_s) return false;

    c.treasury -= total_t;
    c.res_steel -= total_s;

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
                           rit->second.city_name + ": завершено строительство — " + building_type_to_ru(it->building_type),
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
    if (c.treasury < def.cost_treasury || c.res_steel < def.cost_steel ||
        c.res_oil < def.cost_oil || c.res_tungsten < def.cost_tungsten ||
        c.manpower < eff_mp) {
        return -1;
    }

    const RegionData *spawn_r = nullptr;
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

    c.treasury -= def.cost_treasury;
    c.res_steel -= def.cost_steel;
    c.res_oil -= def.cost_oil;
    c.res_tungsten -= def.cost_tungsten;
    c.manpower -= eff_mp;

    UnitData u;
    u.id = next_unit_id++;
    u.country_id = country_id;
    u.type_id = def.id;
    u.domain = def.domain;

    float sx = spawn_r->cx;
    float sy = spawn_r->cy;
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

    std::string vname = variant_name.utf8().get_data();
    std::string resolved_model;
    if (!vname.empty()) {
        for (const auto &v : c.custom_variants) {
            if (v.name == vname && v.base_type == def.id) {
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
    push_event("military", c.name + ": разработана новая модель техники «" + c.custom_variants.back().name + "»",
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
               c.name + ": объявлена мобилизация (" + std::to_string(actual) + " чел., срок: " +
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
               c.name + ": демобилизовано " + std::to_string(actual) + " чел. резерва",
               c.cap_x, c.cap_y, country_id);
    return true;
}

int32_t PixelWarSim::cmd_submit_lasso_order(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode) {
    return submit_lasso_internal(country_id, polygon, arrow_mode, true, PackedInt32Array());
}

int32_t PixelWarSim::cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                                const PackedInt32Array &unit_ids) {
    return submit_lasso_internal(country_id, polygon, arrow_mode, true, unit_ids);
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
                if (!allow_auto_war && !are_at_war(country_id, owner)) continue;
                order.target_cells.push_back(idx);
                enemy_targets_found.insert(owner);
            }
        }
    }

    if (order.target_cells.empty()) return -1;

    if (allow_auto_war) {
        for (int32_t eid : enemy_targets_found) {
            if (!are_at_war(country_id, eid)) {
                declare_war_internal(country_id, eid, true, "conquest");
            }
        }
    }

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
            if (uit != units.end() && uit->second.country_id == country_id && uit->second.domain != 2) {
                assigned.push_back(&uit->second);
            }
        }
    }
    if (assigned.empty()) {
        std::vector<std::pair<float, UnitData *>> candidates;
        for (auto &ukv : units) {
            UnitData &u = ukv.second;
            if (u.country_id != country_id || u.domain == 2) continue;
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
        assigned[i]->target_x = static_cast<float>(wp % grid_w);
        assigned[i]->target_y = static_cast<float>(wp / grid_w);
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
    if (it == units.end() || it->second.country_id != country_id) return false;
    it->second.target_x = std::clamp(tx, 0.0f, static_cast<float>(grid_w - 1));
    it->second.target_y = std::clamp(ty, 0.0f, static_cast<float>(grid_h - 1));
    it->second.lasso_order_id = 0;
    return true;
}

int32_t PixelWarSim::cmd_move_units_group(int32_t country_id, const PackedInt32Array &unit_ids, float tx, float ty) {
    if (unit_ids.is_empty()) return 0;
    const float sc = grid_scale_factor();
    int32_t moved = 0;
    int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(unit_ids.size())))));
    float spacing = 3.5f * sc;
    for (int i = 0; i < unit_ids.size(); ++i) {
        auto it = units.find(unit_ids[i]);
        if (it == units.end() || it->second.country_id != country_id) continue;
        int gx = (moved % cols) - (cols / 2);
        int gy = (moved / cols) - (cols / 2);
        it->second.target_x = std::clamp(tx + static_cast<float>(gx) * spacing, 1.0f, static_cast<float>(grid_w - 2));
        it->second.target_y = std::clamp(ty + static_cast<float>(gy) * spacing, 1.0f, static_cast<float>(grid_h - 2));
        it->second.lasso_order_id = 0;
        moved++;
    }
    return moved;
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
                   "ПВО/ПРО перехватила ядерную ракету " + c.name,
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
               std::string(strategic ? "Стратегический ядерный удар: " : "Тактический ядерный удар: ") +
               c.name + " (потери населения: " + std::to_string(total_pop_lost) + ")",
               tx, ty, country_id, target_cid, c.cap_x, c.cap_y, strategic);
    return true;
}

void PixelWarSim::declare_war_internal(int32_t a, int32_t b, bool call_allies, const std::string &war_goal) {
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

    push_event("war",
               ia->second.name + " объявила войну " + ib->second.name + " (Цель: " + war_goal_to_ru(goal) + ")",
               ib->second.cap_x, ib->second.cap_y, a, b);

    if (call_allies) {
        // Collective defense activates when human is involved OR defending alliance is attacked
        bool human_involved = (a == human_country_id || b == human_country_id);
        if (ib->second.alliance_id > 0 && alliances.count(ib->second.alliance_id)) {
            auto members = alliances[ib->second.alliance_id].members;
            int called = 0;
            for (int32_t m : members) {
                if (m != a && m != b && countries.count(m) && countries[m].alive) {
                    if (!human_involved && called >= 3) break; // Prevent 40-nation cascades in AI skirmishes
                    declare_war_internal(a, m, false, "conquest");
                    called++;
                }
            }
        }
        if (human_involved && ia->second.alliance_id > 0 && alliances.count(ia->second.alliance_id)) {
            auto members = alliances[ia->second.alliance_id].members;
            for (int32_t m : members) {
                if (m != a && m != b && countries.count(m) && countries[m].alive) {
                    declare_war_internal(m, b, false, "conquest");
                }
            }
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
    al.leader_id = leader_id;
    al.members.push_back(leader_id);
    it->second.alliance_id = al.id;
    it->second.alliance_joined_tick = sim_tick;
    int32_t aid = al.id;
    alliances[aid] = std::move(al);
    palette_dirty = true;
    push_event("diplo_alliance", it->second.name + " основала военно-экономический блок «" + alliances[aid].name + "»",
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
                   a.name + " улучшила отношения с " + b.name + " (теперь: " + (rel_now >= 0 ? "+" : "") + std::to_string(rel_now) + ")",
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
        push_event("diplomacy", "Мирный договор между " + a.name + " и " + b.name,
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
        if (std::find(a.mil_access_with.begin(), a.mil_access_with.end(), target_id) == a.mil_access_with.end()) {
            a.mil_access_with.push_back(target_id);
            b.mil_access_with.push_back(actor_id);
        }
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
                push_event("diplo_alliance", a.name + " вступила в союз «" + alliances[b.alliance_id].name + "»",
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
        push_event("diplo_alliance", b.name + " вступила в союз «" + alliances[a.alliance_id].name + "»",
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
        push_event("diplo_alliance", a.name + " вступила в союз «" + alliances[b.alliance_id].name + "»",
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
        push_event("diplo_alliance", b.name + " стала колонией государства " + a.name,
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
                   "Объединение государств: " + a.name + " и " + b.name + " слились в единую державу",
                   a.cap_x, a.cap_y, actor_id, target_id);
        return true;
    } else if (act == "lend_lease") {
        if (a.treasury < 250.0) return false;
        a.treasury -= 250.0;
        b.treasury += 250.0;
        b.res_steel += 40.0;
        a.res_steel = std::max(0.0, a.res_steel - 40.0);
        adjust_relations_internal(actor_id, target_id, 12.0);
        push_event("diplomacy", a.name + " направила военную помощь (ленд-лиз) стране " + b.name,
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
    push_event("diplomacy", io->second.name + " подавила беспорядки в колонии " + ic->second.name,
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

    struct CountryEcoAcc {
        int32_t civ = 0, mil = 0, pow = 0, oil = 0, steel = 0, tung = 0, uran = 0, farm = 0;
        int64_t pop = 0, house = 0, active_army = 0;
        double upkeep = 0.0;
    };
    std::unordered_map<int32_t, CountryEcoAcc> acc;
    acc.reserve(countries.size());

    for (const auto &ukv : units) {
        auto &a = acc[ukv.second.country_id];
        a.upkeep += 1.2;
        auto uit = unit_index.find(ukv.second.type_id);
        int64_t bmp = (uit != unit_index.end()) ? unit_catalog[uit->second].cost_manpower : 10000;
        a.active_army += bmp;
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

        double daily_income = (static_cast<double>(a.civ) * 3.8 + static_cast<double>(a.pop) * 0.0000018) *
                              kTaxIncome[std::clamp(c.tax_law, 0, 4)] * tax_mod * eco_mod * power_eff;
        double net_income = daily_income - a.upkeep;

        if (c.overlord_id > 0 && countries.count(c.overlord_id)) {
            double tribute = std::max(0.0, daily_income * 0.25);
            net_income -= tribute;
            countries[c.overlord_id].treasury += tribute;
            countries[c.overlord_id].res_oil += static_cast<double>(a.oil) * 0.6;
            countries[c.overlord_id].res_steel += static_cast<double>(a.steel) * 0.8;
        }

        c.daily_income = net_income;
        c.treasury = std::max(0.0, c.treasury + net_income);
        double pp_gain = 1.6 + (c.stability / 100.0) * 1.4 +
                         (c.government == "authoritarian" ? 0.5 : (c.government == "theocracy" ? 0.6 : 0.0));
        c.political_power = std::min(2000.0, c.political_power + pp_gain);
        c.gdp_billions = std::max(0.2, c.gdp_billions + (a.civ * 0.05 * power_eff * mob_factory_mult));
        c.res_oil = std::min(99999.0, c.res_oil + static_cast<double>(a.oil) * 1.6 * eco_mod);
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
                    push_event("research", c.name + ": завершено исследование «" + td.name + "»",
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
        int max_units = static_cast<int>(4 + (c.gdp_billions / 350.0) * get_difficulty_ai_mult());
        max_units = std::clamp(max_units, 3, 14);
        if (my_units < max_units && c.treasury > 350.0 && target_reg > 0) {
            static const char *kAiPool[] = {"infantry", "mbt", "artillery", "ifv", "mlrs", "attack_heli", "fighter", "uav"};
            const char *pick = kAiPool[(sim_tick + c.id) % 8];
            if (cmd_train_unit(c.id, pick, target_reg, "") < 0) {
                cmd_train_unit(c.id, "infantry", target_reg, "");
            }
        }

        if (c.ai_archetype == "friendly_ally" && countries.count(human_country_id)) {
            const auto &hum = countries[human_country_id];
            if (hum.alliance_id > 0 && c.alliance_id == 0 && !are_at_war(c.id, human_country_id)) {
                cmd_diplomacy_action(human_country_id, c.id, "invite_alliance", "");
            }
            for (int32_t he : hum.wars_with) {
                if (!are_at_war(c.id, he) && are_allies(c.id, human_country_id) && c.wars_with.size() < 2) {
                    declare_war_internal(c.id, he, false, "conquest");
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

    // 1. Collect warring units and detect active engagements BEFORE movement so fighting units HALT!
    std::vector<int32_t> combat_unit_ids;
    combat_unit_ids.reserve(units.size());
    for (auto &ukv : units) {
        ukv.second.in_combat = false;
        auto cit = countries.find(ukv.second.country_id);
        if (cit != countries.end() && !cit->second.wars_with.empty()) {
            combat_unit_ids.push_back(ukv.first);
        }
    }

    const float land_range = 14.0f * sc;
    const float air_range = 22.0f * sc;
    const float battle_merge_r2 = (22.0f * sc) * (22.0f * sc);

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
        float def = 1.0f + static_cast<float>(get_cell_bunker(cidx)) * 0.28f;
        uint8_t t = cell_terrain[cidx];
        if (t == 3) def *= 1.75f;        // Mountains
        else if (t == 2 || t == 6) def *= 1.35f; // Forest / Taiga
        // Coastal / river-edge defense bonus
        if ((ix > 0 && cell_terrain[cidx - 1] == 0) ||
            (ix + 1 < grid_w && cell_terrain[cidx + 1] == 0) ||
            (iy > 0 && cell_terrain[cidx - grid_w] == 0) ||
            (iy + 1 < grid_h && cell_terrain[cidx + grid_w] == 0)) {
            def *= 1.22f;
        }
        uint16_t rid = cell_region[cidx];
        if (rid > 0 && regions.count(rid)) {
            const auto &r = regions.at(rid);
            float dx = r.cx - static_cast<float>(ix);
            float dy = r.cy - static_cast<float>(iy);
            if (dx * dx + dy * dy <= (6.5f * sc) * (6.5f * sc)) {
                def *= r.is_capital ? 1.85f : 1.45f; // Urban / Capital garrison defense
            }
        }
        return def;
    };

    for (size_t i = 0; i < combat_unit_ids.size(); ++i) {
        auto it_a = units.find(combat_unit_ids[i]);
        if (it_a == units.end() || it_a->second.hp <= 0.0f) continue;
        UnitData &a = it_a->second;

        for (size_t j = i + 1; j < combat_unit_ids.size(); ++j) {
            auto it_b = units.find(combat_unit_ids[j]);
            if (it_b == units.end() || it_b->second.hp <= 0.0f) continue;
            UnitData &b = it_b->second;
            if (a.country_id == b.country_id || !are_at_war(a.country_id, b.country_id)) continue;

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
                float a_sup = a.encircled ? 0.32f : (0.42f + 0.58f * a.supply / 100.0f);
                float b_sup = b.encircled ? 0.32f : (0.42f + 0.58f * b.supply / 100.0f);

                // Realistic HoI4-paced combat (both HP and Organization drop over seconds)
                float dmg_to_b = (a.attack * a_sup) / std::max(6.0f, b.defense * b_def_m) * 0.52f;
                float dmg_to_a = (b.attack * b_sup) / std::max(6.0f, a.defense * a_def_m) * 0.52f;

                if (b.domain == 1) dmg_to_b *= (1.0f + static_cast<float>(get_cell_aa(bidx)) * 0.25f);
                if (a.domain == 1) dmg_to_a *= (1.0f + static_cast<float>(get_cell_aa(aidx)) * 0.25f);

                b.hp -= dmg_to_b;
                a.hp -= dmg_to_a;
                b.org = std::max(0.0f, b.org - dmg_to_b * 1.45f - 0.35f);
                a.org = std::max(0.0f, a.org - dmg_to_a * 1.45f - 0.35f);

                float mx = (a.x + b.x) * 0.5f;
                float my = (a.y + b.y) * 0.5f;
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

        // Retreat if organization collapses or critically damaged while in combat
        if (u.in_combat && (u.org <= 12.0f || u.hp <= u.max_hp * 0.20f)) {
            auto cit = countries.find(u.country_id);
            float cap_x = (cit != countries.end()) ? cit->second.cap_x : (grid_w * 0.5f);
            float cap_y = (cit != countries.end()) ? cit->second.cap_y : (grid_h * 0.5f);
            float rdx = cap_x - u.x;
            float rdy = cap_y - u.y;
            float rlen = std::max(1.0f, std::sqrt(rdx * rdx + rdy * rdy));
            float push_dist = 24.0f * sc;
            float rx = std::clamp(u.x + (rdx / rlen) * push_dist, 1.0f, static_cast<float>(grid_w - 2));
            float ry = std::clamp(u.y + (rdy / rlen) * push_dist, 1.0f, static_cast<float>(grid_h - 2));
            size_t ridx = static_cast<size_t>(static_cast<int>(ry)) * grid_w + static_cast<size_t>(static_cast<int>(rx));
            if (u.domain != 0 || cell_terrain[ridx] > 0) {
                u.x = rx;
                u.y = ry;
            }
            u.target_x = rx;
            u.target_y = ry;
            u.org = 26.0f;
            u.in_combat = false;
            u.lasso_order_id = 0;
        }

        int ux = std::clamp(static_cast<int>(u.x), 0, grid_w - 1);
        int uy = std::clamp(static_cast<int>(u.y), 0, grid_h - 1);
        size_t uidx = static_cast<size_t>(uy) * grid_w + ux;

        if (u.domain == 0) {
            bool on_unsupplied = (cell_owner[uidx] == static_cast<uint16_t>(u.country_id) && !is_cell_supplied(uidx));
            u.encircled = on_unsupplied;
            if (u.encircled) {
                u.supply = std::max(0.0f, u.supply - 1.2f);
                if (u.supply < 10.0f) u.hp -= 0.40f;
            } else {
                u.supply = std::min(100.0f, u.supply + 1.2f);
                if (!u.in_combat) {
                    if (u.hp < u.max_hp) u.hp = std::min(u.max_hp, u.hp + 0.14f);
                    if (u.org < u.max_org) u.org = std::min(u.max_org, u.org + 1.25f);
                }
            }
        } else if (!u.in_combat && u.org < u.max_org) {
            u.org = std::min(u.max_org, u.org + 1.5f);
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

        float dx = u.target_x - u.x;
        float dy = u.target_y - u.y;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > 0.6f * sc) {
            float ter_mult = 1.0f;
            if (u.domain == 0) {
                uint8_t t = cell_terrain[uidx];
                if (t == 3) ter_mult = 0.48f;
                else if (t == 2 || t == 6) ter_mult = 0.72f;
            }
            float step = u.speed * 0.26f * move_scale * ter_mult * (0.4f + 0.6f * (u.supply / 100.0f));
            float nx = u.x + (dx / dist) * std::min(step, dist);
            float ny = u.y + (dy / dist) * std::min(step, dist);
            int inx = std::clamp(static_cast<int>(nx), 0, grid_w - 1);
            int iny = std::clamp(static_cast<int>(ny), 0, grid_h - 1);
            size_t nidx = static_cast<size_t>(iny) * grid_w + inx;
            uint8_t nter = cell_terrain[nidx];

            bool passable = (u.domain == 1) || (u.domain == 2 && nter == 0) || (u.domain == 0 && nter > 0);
            if (passable) {
                // Land divisions cannot teleport deep into unconquered enemy interior — they stop at the frontline!
                if (u.domain == 0) {
                    uint16_t nown = cell_owner[nidx];
                    if (nown > 0 && nown != static_cast<uint16_t>(u.country_id) &&
                        !are_allies(u.country_id, nown) && are_at_war(u.country_id, nown) &&
                        !is_border_cell_adjacent_to(static_cast<uint32_t>(nidx), u.country_id)) {
                        // Hold right at the enemy frontline until border pixels are captured!
                        ++it;
                        continue;
                    }
                }
                u.x = nx;
                u.y = ny;
            } else if (u.domain == 0) {
                float nx2 = u.x + (dx / dist) * std::min(step, dist);
                int c1 = std::clamp(static_cast<int>(nx2), 0, grid_w - 1);
                if (cell_terrain[static_cast<size_t>(uy) * grid_w + c1] > 0) u.x = nx2;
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
    const float land_atk_r2 = (18.0f * sc) * (18.0f * sc);
    const float cas_air_r2 = (26.0f * sc) * (26.0f * sc);
    const float enemy_block_r2 = (16.0f * sc) * (16.0f * sc);
    const float battle_block_r2 = (20.0f * sc) * (20.0f * sc);
    const float city_r2 = (5.0f * sc) * (5.0f * sc);
    const float garrison_r2 = (7.5f * sc) * (7.5f * sc);
    const float beach_r2 = (8.0f * sc) * (8.0f * sc);

    auto flip_border_cell = [&](uint32_t idx, int32_t cid, uint16_t old_owner, float fx, float fy) {
        cell_owner[idx] = static_cast<uint16_t>(cid);
        active_captures.erase(idx);
        any_flipped = true;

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

        // Check enemy capital occupation directly
        if (countries.count(old_owner)) {
            auto &ec = countries[old_owner];
            float capdx = ec.cap_x - fx;
            float capdy = ec.cap_y - fy;
            if (capdx * capdx + capdy * capdy <= city_r2) {
                if (ec.capital_occupied_by != cid) {
                    ec.capital_occupied_by = cid;
                    push_event("capture",
                               countries[cid].name + " заняла столицу " + ec.capital_name + " (" + ec.name + ")",
                               ec.cap_x, ec.cap_y, cid, old_owner);
                }
            }
        }

        uint16_t rid = cell_region[idx];
        if (rid > 0 && regions.count(rid)) {
            RegionData &reg = regions[rid];
            if (reg.owner_id != cid) {
                float cdx = reg.cx - fx;
                float cdy = reg.cy - fy;
                if (cdx * cdx + cdy * cdy <= city_r2) {
                    int32_t prev_own = reg.owner_id;
                    bool was_cap = reg.is_capital;
                    reg.owner_id = cid;
                    reg.is_capital = false;
                    if (was_cap && countries.count(prev_own)) {
                        countries[prev_own].capital_occupied_by = cid;
                    }
                    recompute_country_aggregates();
                    push_event("capture",
                               countries[cid].name + " захватила город " + reg.city_name + " (" + reg.name + ")",
                               reg.cx, reg.cy, cid, prev_own);
                }
            }
        }
    };

    auto apply_frontline_progress = [&](uint32_t idx, int32_t cid,
                                        const std::vector<UnitData *> &friendly_units,
                                        const std::vector<const UnitData *> &enemy_units) {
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

        // 2. HARD STOP if an enemy land division directly defends this sector!
        for (const UnitData *eu : enemy_units) {
            if (eu->country_id == enemy_id && eu->domain == 0) {
                float dx = eu->x - fx;
                float dy = eu->y - fy;
                if (dx * dx + dy * dy <= enemy_block_r2) {
                    return; // Must push back or destroy defending enemy division first!
                }
            }
        }

        // 3. STRICT LOCAL DIVISION REQUIREMENT (NO ghost oval expansion without real divisions!)
        double local_atk = 0.0;
        bool has_ground_div = false;
        for (const UnitData *u : friendly_units) {
            if (u->domain == 0) {
                if (u->in_combat || u->org <= 18.0f) continue;
                float dx = u->x - fx;
                float dy = u->y - fy;
                if (dx * dx + dy * dy <= land_atk_r2) {
                    has_ground_div = true;
                    double sup_m = u->encircled ? 0.35 : (0.45 + 0.55 * static_cast<double>(u->supply) / 100.0);
                    double dist_m = 1.0 - 0.45 * std::sqrt((dx * dx + dy * dy) / land_atk_r2);
                    local_atk += (static_cast<double>(u->breakthrough) * 0.75 + static_cast<double>(u->attack) * 0.45) * sup_m * dist_m;
                }
            }
        }
        if (!has_ground_div || local_atk <= 0.1) return;

        // Close air support bonus if friendly aircraft operate overhead
        double cas_mult = 1.0;
        for (const UnitData *u : friendly_units) {
            if (u->domain == 1) {
                float dx = u->x - fx;
                float dy = u->y - fy;
                if (dx * dx + dy * dy <= cas_air_r2) {
                    cas_mult = std::min(1.45, cas_mult + 0.15);
                }
            }
        }
        local_atk *= cas_mult;

        // 4. Terrain, rivers/coast, bunkers, and city garrison resistance
        double def_res = 1.0 + static_cast<double>(get_cell_bunker(idx)) * 0.55;
        uint8_t ter = cell_terrain[idx];
        if (ter == 3) def_res *= 2.30;            // Mountains strongly slow advance
        else if (ter == 2 || ter == 6) def_res *= 1.45; // Forests / Taiga
        // River / coastal crossing penalty
        if ((ix > 0 && cell_terrain[idx - 1] == 0) ||
            (ix + 1 < grid_w && cell_terrain[idx + 1] == 0) ||
            (iy > 0 && cell_terrain[idx - grid_w] == 0) ||
            (iy + 1 < grid_h && cell_terrain[idx + grid_w] == 0)) {
            def_res *= 1.35;
        }
        // Fortified city / capital garrison resistance
        uint16_t rid = cell_region[idx];
        if (rid > 0 && regions.count(rid)) {
            const auto &reg = regions.at(rid);
            float cdx = reg.cx - fx;
            float cdy = reg.cy - fy;
            if (cdx * cdx + cdy * cdy <= garrison_r2) {
                def_res *= reg.is_capital ? 2.55 : 1.85;
            }
        }
        if (!is_cell_supplied(idx)) {
            def_res *= 0.48; // Encircled pockets collapse faster!
        }

        // Organic frontline micro-variance (eliminates geometric circles!)
        double organic_var = 0.62 + 0.76 * static_cast<double>(hash2d(ix, iy, cid * 17 + static_cast<int>(enemy_id)));

        // 15-20x SLOWER REALISTIC FRONTLINE PACE (1 border pixel = 3 to 9 in-game days!)
        double raw_delta = (local_atk / std::max(1.0, def_res)) * 0.062 * organic_var;
        double delta_cap = std::clamp(raw_delta, 1.0, 9.0);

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
            // Re-assign nearest idle divisions if assigned ones were lost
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

        // Guide assigned non-combat divisions smoothly along the active frontline
        if (!frontier.empty() && (sim_tick % 10 == 0)) {
            for (size_t i = 0; i < attackers.size(); ++i) {
                if (attackers[i]->in_combat) continue;
                uint32_t fidx = frontier[(i * 19 + sim_tick) % frontier.size()];
                attackers[i]->target_x = static_cast<float>(fidx % grid_w);
                attackers[i]->target_y = static_cast<float>(fidx / grid_w);
            }
        }

        std::vector<const UnitData *> enemy_units;
        for (const auto &ukv : units) {
            if (ukv.second.country_id != cid && are_at_war(cid, ukv.second.country_id)) {
                enemy_units.push_back(&ukv.second);
            }
        }

        const size_t max_front_per_tick = 320;
        const size_t stride = (frontier.size() > max_front_per_tick) ? (frontier.size() / max_front_per_tick) : 1;
        const size_t start_off = static_cast<size_t>(sim_tick % stride);

        for (size_t fi = start_off; fi < frontier.size(); fi += stride) {
            apply_frontline_progress(frontier[fi], cid, attackers, enemy_units);
        }
        ++lit;
    }

    // Part B: Direct frontline push by non-lasso player/AI land divisions ordered to attack across a border
    if (sim_tick % 2 == 0) {
        std::unordered_map<int32_t, std::vector<UnitData *>> free_war_divs;
        for (auto &ukv : units) {
            UnitData &u = ukv.second;
            if (u.domain == 0 && u.lasso_order_id == 0 && !u.in_combat && u.org > 18.0f) {
                auto cit = countries.find(u.country_id);
                if (cit != countries.end() && !cit->second.wars_with.empty()) {
                    free_war_divs[u.country_id].push_back(&u);
                }
            }
        }
        const int rad_i = std::clamp(static_cast<int>(std::round(4.0f * sc)), 2, 7);
        for (auto &kv : free_war_divs) {
            int32_t cid = kv.first;
            std::vector<const UnitData *> enemy_units;
            for (const auto &ukv : units) {
                if (ukv.second.country_id != cid && are_at_war(cid, ukv.second.country_id)) {
                    enemy_units.push_back(&ukv.second);
                }
            }
            for (UnitData *u : kv.second) {
                // Only push if the division's move order aims into enemy territory
                int tx = std::clamp(static_cast<int>(u->target_x), 0, grid_w - 1);
                int ty = std::clamp(static_cast<int>(u->target_y), 0, grid_h - 1);
                uint16_t tgt_own = cell_owner[static_cast<size_t>(ty) * grid_w + tx];
                if (tgt_own == 0 || !are_at_war(cid, tgt_own)) continue;

                int ux = std::clamp(static_cast<int>(u->x), 0, grid_w - 1);
                int uy = std::clamp(static_cast<int>(u->y), 0, grid_h - 1);
                std::vector<UnitData *> single = {u};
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
                            apply_frontline_progress(idx, cid, single, enemy_units);
                        }
                    }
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
                push_event("rebellion", "Восстание в колонии: " + c.name + " объявила независимость",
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
    step_lasso_capture();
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
    d["army_personnel"] = army_pers;
    d["unit_count"] = u_cnt;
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
    d["is_neighbor_of_player"] = are_neighbors(human_country_id, c.id);
    d["relations_with_player"] = std::round(get_relations_internal(human_country_id, c.id));
    d["is_great_power"] = is_great_power(c);
    d["capital_occupied_by"] = c.capital_occupied_by;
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

    return zstd_compress_framed(w.buf.data(), w.buf.size());
}

bool PixelWarSim::deserialize_world_bytes(const PackedByteArray &compressed) {
    if (compressed.is_empty()) return false;
    PackedByteArray raw = zstd_decompress_framed(compressed);
    if (raw.is_empty()) return false;

    BinReader r{raw.ptr(), static_cast<size_t>(raw.size()), 0, true};
    uint32_t magic = r.read_pod<uint32_t>();
    uint32_t ver = r.read_pod<uint32_t>();
    if (!r.ok || magic != PWSV_MAGIC || ver != PWSV_VERSION) return false;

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

    if (!r.ok) return false;
    load_tech_and_unit_catalogs("res://data/technologies.json", "res://data/units.json");
    rebuild_region_cell_counts();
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
