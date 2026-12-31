#pragma once

#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/rect2i.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <queue>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dense_unit_store.h"
#include "geo_economy.h"

namespace godot {

inline String to_gd_utf8(const char *s) {
    return (s && s[0] != '\0') ? String::utf8(s) : String("");
}
inline String to_gd_utf8(const std::string &s) {
    return s.empty() ? String("") : String::utf8(s.c_str());
}

inline std::string sanitize_utf8_text(const std::string &raw, size_t max_chars, bool allow_empty = true) {
    std::string clean;
    clean.reserve(std::min(raw.size(), max_chars * 4));
    size_t chars = 0;
    size_t i = 0;
    const size_t n = raw.size();
    while (i < n && chars < max_chars) {
        uint8_t b = static_cast<uint8_t>(raw[i]);
        if (b < 0x20u || b == 0x7Fu) {
            ++i;
            continue;
        }
        if ((b & 0x80u) == 0u) {
            clean.push_back(static_cast<char>(b));
            ++i;
            ++chars;
        } else if ((b & 0xE0u) == 0xC0u && i + 1 < n) {
            uint8_t b1 = static_cast<uint8_t>(raw[i + 1]);
            if ((b1 & 0xC0u) == 0x80u && b >= 0xC2u) {
                clean.push_back(static_cast<char>(b));
                clean.push_back(static_cast<char>(b1));
                i += 2;
                ++chars;
            } else {
                ++i;
            }
        } else if ((b & 0xF0u) == 0xE0u && i + 2 < n) {
            uint8_t b1 = static_cast<uint8_t>(raw[i + 1]);
            uint8_t b2 = static_cast<uint8_t>(raw[i + 2]);
            bool ok = ((b1 & 0xC0u) == 0x80u) && ((b2 & 0xC0u) == 0x80u);
            if (b == 0xE0u && b1 < 0xA0u) ok = false;
            if (b == 0xEDu && b1 >= 0xA0u) ok = false;
            if (ok) {
                clean.push_back(static_cast<char>(b));
                clean.push_back(static_cast<char>(b1));
                clean.push_back(static_cast<char>(b2));
                i += 3;
                ++chars;
            } else {
                ++i;
            }
        } else if ((b & 0xF8u) == 0xF0u && i + 3 < n) {
            uint8_t b1 = static_cast<uint8_t>(raw[i + 1]);
            uint8_t b2 = static_cast<uint8_t>(raw[i + 2]);
            uint8_t b3 = static_cast<uint8_t>(raw[i + 3]);
            bool ok = ((b1 & 0xC0u) == 0x80u) && ((b2 & 0xC0u) == 0x80u) && ((b3 & 0xC0u) == 0x80u) && (b <= 0xF4u);
            if (b == 0xF0u && b1 < 0x90u) ok = false;
            if (b == 0xF4u && b1 >= 0x90u) ok = false;
            if (ok) {
                clean.push_back(static_cast<char>(b));
                clean.push_back(static_cast<char>(b1));
                clean.push_back(static_cast<char>(b2));
                clean.push_back(static_cast<char>(b3));
                i += 4;
                ++chars;
            } else {
                ++i;
            }
        } else {
            ++i;
        }
    }
    size_t s0 = 0;
    while (s0 < clean.size() && clean[s0] == ' ') ++s0;
    size_t s1 = clean.size();
    while (s1 > s0 && clean[s1 - 1] == ' ') --s1;
    clean = clean.substr(s0, s1 - s0);
    if (clean.empty() && !allow_empty) return std::string();
    return clean;
}

inline std::string sanitize_ascii_id(const std::string &raw, size_t max_len) {
    std::string out;
    out.reserve(std::min(raw.size(), max_len));
    for (char ch : raw) {
        if (out.size() >= max_len) break;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') {
            out.push_back(ch);
        }
    }
    return out;
}

enum class AttackMode : uint8_t {
    CAUTIOUS = 0,
    STANDARD = 1,
    ASSAULT = 2,
    BREAKTHROUGH = 3
};

enum class WeatherType : uint8_t {
    CLEAR = 0,
    CLOUDY = 1,
    RAIN = 2,
    STORM = 3,
    SNOW = 4,
    BLIZZARD = 5,
    FOG = 6,
    DUST_HEAT = 7
};

enum class SeasonType : uint8_t {
    WINTER = 0,
    SPRING = 1,
    SUMMER = 2,
    AUTUMN = 3,
    DRY_TROPIC = 4,
    WET_TROPIC = 5
};

enum class DayPhase : uint8_t {
    DAWN = 0,
    DAY = 1,
    DUSK = 2,
    NIGHT = 3
};

struct WeatherCell {
    uint8_t weather_type = 0; // WeatherType
    uint8_t cloud_q = 0;      // 0..255 -> 0..1
    uint8_t precip_q = 0;     // 0..255 -> 0..1
    int8_t temp_c = 15;       // -50..+55 C
    int8_t wind_x_q = 8;      // 0.25 m/s per unit (-32..+32 m/s)
    int8_t wind_y_q = 0;      // 0.25 m/s per unit (-32..+32 m/s)
    uint8_t snow_q = 0;       // 0..255 -> 0..1 snow cover
    uint8_t mud_q = 0;        // 0..255 -> 0..1 mud / rasputitsa
};

struct WeatherCellStatic {
    float lat_deg = 0.0f;
    float lon_deg = 0.0f;
    float ocean_frac = 0.0f;
    float elev_avg = 0.0f;
    float desert_frac = 0.0f;
    float forest_frac = 0.0f;
    float mountain_frac = 0.0f;
};

struct WeatherFront {
    float x = 0.0f;           // 0..WEATHER_W (wraps by X)
    float y = 24.0f;          // 0..WEATHER_H
    float vx = 0.4f;          // cells per weather step
    float vy = 0.0f;
    float radius_x = 10.0f;
    float radius_y = 6.0f;
    float intensity = 0.7f;   // 0.2..1.0
    float moisture_add = 0.6f;
    int16_t ttl_steps = 40;
    uint8_t kind = 0;         // 0=cyclone/low, 1=anticyclone/high, 2=storm/monsoon, 3=heat_ridge
};

struct CombatEnvModifiers {
    uint8_t terrain_kind = 1; // 0=water,1=plains,2=forest,3=mountains,4=desert,5=tundra,6=jungle,7=urban,8=hills
    bool is_river_crossing = false;
    bool is_urban_center = false;
    bool is_capital_city = false;
    uint8_t weather_type = 0;
    uint8_t season_type = 0;
    uint8_t day_phase = 1;
    float local_hour = 12.0f;
    float temp_c = 15.0f;
    float wind_ms = 2.0f;
    float wind_x_ms = 2.0f;
    float wind_y_ms = 0.0f;
    float cloud = 0.0f;
    float precip = 0.0f;
    float snow = 0.0f;
    float mud = 0.0f;

    // Factor deltas (percentage points as fractions, e.g. -0.25 = -25%) for UI breakdown
    float terrain_atk_mod = 0.0f;
    float terrain_def_mod = 0.0f;
    float terrain_spd_mod = 0.0f;
    float weather_atk_mod = 0.0f;
    float weather_def_mod = 0.0f;
    float weather_spd_mod = 0.0f;
    float wind_support_mod = 0.0f;
    float season_atk_mod = 0.0f;
    float season_spd_mod = 0.0f;
    float time_atk_mod = 0.0f;
    float time_def_mod = 0.0f;
    float time_spd_mod = 0.0f;

    // Final clamped combat/movement multipliers (strictly bounded, never 0 or NaN!)
    float atk_mult = 1.0f;          // [0.25 .. 1.50]
    float def_mult = 1.0f;          // [0.40 .. 1.85]
    float spd_mult = 1.0f;          // [0.25 .. 1.25]
    float bth_mult = 1.0f;          // [0.25 .. 1.40]
    float air_eff_mult = 1.0f;      // [0.30 .. 1.15]
    float supply_drain_mult = 1.0f; // [1.00 .. 2.20]
    float attrition_hp_tick = 0.0f; // [0.00 .. 0.14]
    float org_rec_mult = 1.0f;      // [0.35 .. 1.15]
};

enum class WarGoalType : uint8_t {
    CONQUER_REGION = 0,
    ANNEX_ALL = 1,
    PUPPET = 2,
    REPARATIONS = 3,
    LIBERATE_CORES = 4
};

enum class WarGoalStatus : uint8_t {
    ACTIVE = 0,
    ACHIEVED = 1,
    FAILED = 2
};

struct WarGoalData {
    WarGoalType type = WarGoalType::CONQUER_REGION;
    WarGoalStatus status = WarGoalStatus::ACTIVE;
    int32_t attacker_id = 0;
    int32_t defender_id = 0;
    int32_t beneficiary_id = 0;
    std::vector<int32_t> target_region_ids;
    float war_goal_progress = 0.0f; // -35..+50 ticking warscore bonus
    int32_t required_warscore = 40;
    bool goal_held_by_attacker = false;
};

struct ActiveReparationPact {
    int32_t id = 0;
    int32_t payer_id = 0;
    int32_t receiver_id = 0;
    int64_t monthly_cents = 0;
    int32_t months_left = 12;
    int32_t next_pay_day = 0;
};

struct AttackModeMods {
    float atk_dmg = 1.0f;
    float armor_atk_bonus = 1.0f;
    float taken_dmg = 1.0f;
    float flank_vul_extra = 1.0f;
    float taken_org = 1.0f;
    float move_spd = 1.0f;
    float armor_spd_bonus = 1.0f;
    float capture_pace = 1.0f;
    float weak_sector_cap_bonus = 1.0f;
    double upkeep_oil = 1.0;
    float combat_supply_drain = 0.0f;
};

inline AttackModeMods get_attack_mode_mods(uint8_t mode) {
    AttackModeMods m;
    switch (mode) {
        case 0: // CAUTIOUS (positional)
            m.atk_dmg = 0.80f;
            m.taken_dmg = 0.70f;
            m.taken_org = 0.75f;
            m.move_spd = 0.80f;
            m.capture_pace = 0.65f;
            m.upkeep_oil = 0.72;
            m.combat_supply_drain = 0.08f;
            break;
        case 2: // ASSAULT (aggressive storm)
            m.atk_dmg = 1.24f;
            m.taken_dmg = 1.32f;
            m.taken_org = 1.22f;
            m.move_spd = 1.14f;
            m.capture_pace = 1.38f;
            m.upkeep_oil = 1.35;
            m.combat_supply_drain = 0.45f;
            break;
        case 3: // BREAKTHROUGH (blitzkrieg)
            m.atk_dmg = 1.06f;
            m.armor_atk_bonus = 1.38f;
            m.taken_dmg = 1.26f;
            m.flank_vul_extra = 1.26f;
            m.taken_org = 1.24f;
            m.move_spd = 1.28f;
            m.armor_spd_bonus = 1.12f;
            m.capture_pace = 1.52f;
            m.weak_sector_cap_bonus = 1.25f;
            m.upkeep_oil = 1.62;
            m.combat_supply_drain = 0.82f;
            break;
        default: // STANDARD (1) - exact baseline
            break;
    }
    return m;
}

struct PendingDiploProposal {
    int32_t id = 0;
    int32_t actor_id = 0;
    int32_t target_id = 0;
    std::string action_type; // "make_colony", "unify_country", "annex_colony", "invite_alliance", "join_alliance", "non_aggression", "mil_access", "make_peace", "white_peace"
    std::string extra;
    std::string summary_ru;
    int32_t created_day = 0;
    int32_t expires_day = 0;
    uint8_t status = 0; // 0=OPEN, 1=ACCEPTED, 2=REJECTED, 3=EXPIRED
};

struct SandboxSettings {
    bool enabled = false;
    uint8_t mp_permission = 0; // 0=HOST_ONLY, 1=ALL_PLAYERS
    bool forbid_tools_in_combat = false;
    // Economy
    bool infinite_treasury = false;
    float start_economy_mult = 1.0f; // 1.0..100.0
    bool infinite_resources = false;
    bool disable_famine = false;
    bool disable_inflation_defaults = false;
    // Army & Construction
    bool instant_build = false;
    bool instant_train = false;
    bool unlimited_supply_cap = false;
    bool infinite_manpower = false;
    bool free_army_upkeep = false;
    float research_speed_mult = 1.0f; // 1.0..20.0
    bool unlock_all_techs = false;
    // Nuclear
    bool infinite_nukes = false;
    bool bypass_nuke_reqs = false;
    bool disable_abm_intercept = false;
    uint8_t fallout_mode = 0; // 0=normal, 1=fast_decay, 2=disabled
    // AI & Diplomacy
    bool passive_ai = false;
    bool disable_infamy_sanctions = false;
    bool disable_diplo_cooldowns = false;
    bool allow_country_switch = false;
};

struct TechDef {
    std::string id;
    std::string name;
    std::string branch;
    int tier = 1;
    double cost = 100.0;
    std::vector<std::string> prereqs;
    std::string effect_key;
    double effect_val = 0.0;
    std::string desc;
};

struct UnitTypeDef {
    std::string id;
    std::string name;
    std::string category;
    int domain = 0; // 0=land, 1=air, 2=naval
    double max_hp = 100.0;
    double attack = 15.0;
    double defense = 12.0;
    double breakthrough = 10.0;
    double speed = 1.0;
    double cost_treasury = 120.0;
    double cost_steel = 20.0;
    double cost_oil = 5.0;
    double cost_tungsten = 0.0;
    int64_t cost_manpower = 12000;
    int32_t req_mil_factories = 0;
    int32_t build_days = 0;
    double daily_upkeep = 2.6;
    double daily_oil = 0.15;
    std::string req_tech;
    std::unordered_map<std::string, std::string> national_models;
};

struct UnitVariant {
    std::string base_type;
    std::string name;
    double atk_mult = 1.1;
    double def_mult = 1.1;
    double spd_mult = 1.05;
};

struct ActiveCapture {
    uint16_t capturer = 0;
    uint8_t progress = 0;
};

struct BattleData {
    int32_t id = 0;
    float x = 0.0f;
    float y = 0.0f;
    int32_t attacker_id = 0;
    int32_t defender_id = 0;
    float attacker_power = 0.0f;
    float defender_power = 0.0f;
    float progress = 50.0f; // 0..100 (>50 attacker winning, <50 defender holding)
    int32_t active_ticks = 0;
};

struct ConstructionOrder {
    int32_t id = 0;
    int32_t country_id = 0;
    int32_t region_id = 0;
    std::string building_type;
    std::string started_by;
    int32_t count = 1;
    int32_t days_left = 5;
    int32_t total_days = 5;
};

struct UnitProductionOrder {
    int32_t id = 0;
    int32_t country_id = 0;
    int32_t region_id = 0;
    std::string unit_type;
    std::string variant_name;
    int32_t days_left = 4;
    int32_t total_days = 4;
    bool surrogate_built = false;
};

enum class UnitCombatState : uint8_t {
    IDLE = 0,
    MOVING = 1,
    ADVANCING_IN_COMBAT = 2,
    HOLDING_COMBAT = 3,
    ROUTING = 4,
    DISENGAGING = 5
};

enum class NavClass : uint8_t {
    INFANTRY = 0,
    ARMOR = 1
};

struct SpawnReleaseOrder {
    uint64_t id = 0;
    int32_t country_id = 0;
    int32_t spawn_source_id = 0; // >0 = region_id (city), <0 = -base_id (military base)
    std::string unit_type;
    std::string variant_name;
    bool into_garrison = false;
    bool surrogate_built = false;
};

struct SpawnQueueBadge {
    int32_t country_id = 0;
    int32_t source_id = 0;
    float x = 0.0f;
    float y = 0.0f;
    int32_t count = 0;
    bool is_base = false;
};

struct CombatFireEvent {
    uint64_t shooter_id = 0;
    uint64_t target_id = 0;
    uint8_t weapon_type = 0; // 0=small_arms, 1=autocannon, 2=tank_cannon, 3=artillery, 4=mlrs, 5=air, 6=naval
    float sx = 0.0f;
    float sy = 0.0f;
    float hx = 0.0f;
    float hy = 0.0f;
    float dmg = 0.0f;
};

struct CombatDestroyEvent {
    uint64_t unit_id = 0;
    int32_t country_id = 0;
    std::string type_id;
    float x = 0.0f;
    float y = 0.0f;
};

struct SpatialUnitEntry {
    uint32_t dense_idx = 0;
    uint64_t id = 0;
    float x = 0.0f;
    float y = 0.0f;
    int32_t country_id = 0;
    float facing_angle = 0.0f;
    uint8_t domain = 0;
    uint8_t combat_state = 0;
};

struct UnitSpatialGrid {
    float inv_cell = 1.0f / 64.0f;
    int32_t cols = 1;
    int32_t rows = 1;
    std::vector<std::vector<uint32_t>> buckets;
    std::vector<uint32_t> used_buckets;

    float fast_inv_cell = 1.0f / 16.0f;
    int32_t fast_cols = 1;
    int32_t fast_rows = 1;
    std::vector<std::vector<SpatialUnitEntry>> fast_buckets;
    std::vector<uint32_t> fast_used_buckets;

    void reset(int32_t gw, int32_t gh, float cell_sz) {
        inv_cell = 1.0f / std::max(8.0f, cell_sz);
        int32_t nc = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gw) * inv_cell)));
        int32_t nr = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gh) * inv_cell)));
        size_t need = static_cast<size_t>(nc) * static_cast<size_t>(nr);
        if (nc != cols || nr != rows || buckets.size() != need) {
            cols = nc;
            rows = nr;
            buckets.assign(need, {});
            used_buckets.clear();
        } else {
            for (uint32_t b : used_buckets) {
                buckets[b].clear();
            }
            used_buckets.clear();
        }
    }

    void reset_fast(int32_t gw, int32_t gh, float cell_sz) {
        fast_inv_cell = 1.0f / std::max(8.0f, cell_sz);
        int32_t nc = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gw) * fast_inv_cell)));
        int32_t nr = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gh) * fast_inv_cell)));
        size_t need = static_cast<size_t>(nc) * static_cast<size_t>(nr);
        if (nc != fast_cols || nr != fast_rows || fast_buckets.size() != need) {
            fast_cols = nc;
            fast_rows = nr;
            fast_buckets.assign(need, {});
            fast_used_buckets.clear();
        } else {
            for (uint32_t b : fast_used_buckets) {
                fast_buckets[b].clear();
            }
            fast_used_buckets.clear();
        }
    }

    inline int32_t cell_x(float x) const {
        if (cols <= 1) return 0;
        int32_t c = static_cast<int32_t>(std::floor(x * inv_cell)) % cols;
        return (c < 0) ? (c + cols) : c;
    }
    inline int32_t cell_y(float y) const {
        return std::clamp(static_cast<int32_t>(y * inv_cell), 0, rows - 1);
    }
    inline int32_t fast_cell_x(float x) const {
        if (fast_cols <= 1) return 0;
        int32_t c = static_cast<int32_t>(std::floor(x * fast_inv_cell)) % fast_cols;
        return (c < 0) ? (c + fast_cols) : c;
    }
    inline int32_t fast_cell_y(float y) const {
        return std::clamp(static_cast<int32_t>(y * fast_inv_cell), 0, fast_rows - 1);
    }
    inline void insert(uint32_t dense_idx, float x, float y) {
        uint32_t idx = static_cast<uint32_t>(cell_y(y) * cols + cell_x(x));
        if (idx < buckets.size()) {
            if (buckets[idx].empty()) used_buckets.push_back(idx);
            buckets[idx].push_back(dense_idx);
        }
    }
    inline void insert_fast(const SpatialUnitEntry &e) {
        uint32_t idx = static_cast<uint32_t>(fast_cell_y(e.y) * fast_cols + fast_cell_x(e.x));
        if (idx < fast_buckets.size()) {
            if (fast_buckets[idx].empty()) fast_used_buckets.push_back(idx);
            fast_buckets[idx].push_back(e);
        }
    }

    template <typename Fn>
    void query_3x3(float x, float y, Fn &&fn) const {
        if (buckets.empty()) return;
        int32_t cx = cell_x(x);
        int32_t cy = cell_y(y);
        int32_t y0 = std::max(0, cy - 1), y1 = std::min(rows - 1, cy + 1);
        int32_t dx_min = (cols >= 3) ? -1 : 0;
        int32_t dx_max = (cols >= 3) ? 1 : (cols - 1);
        for (int32_t by = y0; by <= y1; ++by) {
            size_t row_off = static_cast<size_t>(by) * static_cast<size_t>(cols);
            for (int32_t dx = dx_min; dx <= dx_max; ++dx) {
                int32_t bx = (cols >= 3) ? ((cx + dx + cols) % cols) : dx;
                for (uint32_t uidx : buckets[row_off + static_cast<size_t>(bx)]) {
                    fn(uidx);
                }
            }
        }
    }

    template <typename Fn>
    void query_radius(float x, float y, float radius, Fn &&fn) const {
        if (buckets.empty()) return;
        int32_t cx = cell_x(x);
        int32_t cy = cell_y(y);
        int32_t r_cells = std::clamp(static_cast<int32_t>(std::ceil(radius * inv_cell)), 1, 6);
        int32_t y0 = std::max(0, cy - r_cells), y1 = std::min(rows - 1, cy + r_cells);
        bool full_x = (r_cells * 2 + 1 >= cols);
        int32_t dx_min = full_x ? 0 : -r_cells;
        int32_t dx_max = full_x ? (cols - 1) : r_cells;
        for (int32_t by = y0; by <= y1; ++by) {
            size_t row_off = static_cast<size_t>(by) * static_cast<size_t>(cols);
            for (int32_t dx = dx_min; dx <= dx_max; ++dx) {
                int32_t bx = full_x ? dx : ((cx + dx + cols * 8) % cols);
                for (uint32_t uidx : buckets[row_off + static_cast<size_t>(bx)]) {
                    fn(uidx);
                }
            }
        }
    }

    template <typename Fn>
    void query_3x3_fast(float x, float y, Fn &&fn) const {
        if (fast_buckets.empty()) return;
        int32_t cx = fast_cell_x(x);
        int32_t cy = fast_cell_y(y);
        int32_t y0 = std::max(0, cy - 1), y1 = std::min(fast_rows - 1, cy + 1);
        int32_t dx_min = (fast_cols >= 3) ? -1 : 0;
        int32_t dx_max = (fast_cols >= 3) ? 1 : (fast_cols - 1);
        for (int32_t by = y0; by <= y1; ++by) {
            size_t row_off = static_cast<size_t>(by) * static_cast<size_t>(fast_cols);
            for (int32_t dx = dx_min; dx <= dx_max; ++dx) {
                int32_t bx = (fast_cols >= 3) ? ((cx + dx + fast_cols) % fast_cols) : dx;
                for (const SpatialUnitEntry &e : fast_buckets[row_off + static_cast<size_t>(bx)]) {
                    fn(e);
                }
            }
        }
    }
};

struct RegionData {
    int32_t id = 0;
    std::string name;
    std::string city_name;
    int32_t owner_id = 0;
    int32_t core_owner_id = 0;
    bool is_capital = false;
    bool is_coastal = false;
    float cx = 0.0f;
    float cy = 0.0f;
    uint32_t cell_count = 0;

    int64_t population = 500000;
    int64_t housing_capacity = 650000;
    int32_t housing_districts = 4;
    int32_t civ_factories = 2;
    int32_t mil_factories = 1;
    int32_t dockyards = 0;
    int32_t power_plants = 2;
    int32_t infrastructure = 3;
    int32_t bunkers = 0;
    int32_t aa_batteries = 0;
    int32_t shelters = 1;
    int32_t nuclear_silos = 0;
    int32_t oil_wells = 1;
    int32_t steel_mines = 1;
    int32_t tungsten_mines = 0;
    int32_t uranium_mines = 0;
    int32_t farms = 2;
    int32_t min_x = 0, max_x = 0, min_y = 0, max_y = 0; // Cached pixel bbox for O(bbox) bunker/AA paint
    bool is_small_island = false; // Precomputed in rebuild_region_cell_counts() for O(1) overstack check
};

struct CountryData {
    int32_t id = 0;
    std::string iso_code;
    std::string name;
    std::string capital_name;
    std::string leader_name;
    std::string currency_name;
    std::string currency_code;
    std::string bonus_text;
    std::string continent = "other";

    uint32_t color_rgb = 0x55AA55;
    std::string flag_layout = "h_tri";
    uint32_t flag_c1 = 0xFFFFFF;
    uint32_t flag_c2 = 0x0039A6;
    uint32_t flag_c3 = 0xD52B1E;
    std::string flag_emblem = "none";
    uint32_t flag_emblem_color = 0xFACC15u;
    bool flag_emblem_outline = true;
    float flag_emblem_scale = 1.0f;
    float flag_emblem_pos_x = 0.5f;
    float flag_emblem_pos_y = 0.5f;
    bool map_flag_overlay = false;
    uint8_t attack_mode = 1u; // AttackMode: 0=Cautious, 1=Standard, 2=Assault, 3=Breakthrough
    bool has_custom_flag = false;
    std::string cosmetic_tag;
    std::string base_name;
    int32_t capital_move_cooldown_days = 0;
    int32_t oob_standing_divisions = 0;

    std::string government = "democracy";
    int32_t conscription_law = 1;
    int32_t tax_law = 2;

    bool is_ai = true;
    std::string ai_archetype = "defender";
    bool alive = true;

    double treasury = 1500.0;
    double daily_income = 0.0;
    double political_power = 120.0;
    double gdp_billions = 250.0;
    double stability = 72.0;
    double happiness = 70.0;
    double war_support = 45.0;

    int64_t total_population = 0;
    int64_t manpower = 0;
    int64_t housing_capacity = 0;
    int32_t cached_mil_factories = 0;
    int32_t cached_supply_limit = 12;
    int32_t cached_core_regions = 0;
    int32_t cached_lost_core_regions = 0;
    bool cached_capital_core_lost = false;
    int32_t cached_unit_count = 0;
    int64_t cached_army_personnel = 0;
    double cached_army_upkeep = 0.0;
    double cached_army_oil = 0.0;

    // Selective population mobilization state
    int64_t pending_mobilization = 0;
    int32_t mobilization_days_left = 0;
    int64_t mobilization_daily_rate = 0;

    double res_oil = 200.0;
    double res_steel = 300.0;
    double res_tungsten = 80.0;
    double res_uranium = 30.0;
    double res_food = 300.0;
    double res_power = 100.0;
    double res_enriched_uranium = 0.0;

    int32_t nukes_tactical = 0;
    int32_t nukes_strategic = 0;

    std::string active_research_id;
    std::string active_research_by;
    double research_progress = 0.0;
    std::vector<std::string> completed_techs;
    std::vector<std::string> research_queue; // Up to 4 queued tech IDs (saved compatibly in .pwsave)

    // Multiplayer Co-op membership (owner + approved co-rulers share full build/research/army rights)
    int32_t owner_peer_id = -1;
    std::vector<int32_t> co_op_peers;

    inline bool has_co_op_member(int32_t peer_id) const {
        if (owner_peer_id < 0 && co_op_peers.empty()) {
            return peer_id == 0;
        }
        if (peer_id == owner_peer_id) return true;
        for (int32_t p : co_op_peers) {
            if (p == peer_id) return true;
        }
        return false;
    }

    int32_t alliance_id = 0;
    uint64_t alliance_joined_tick = 0;
    int32_t overlord_id = 0;
    double autonomy = 100.0;
    double rebellion_risk = 0.0;

    int32_t capital_occupied_by = 0;
    uint32_t starting_cells = 0;
    uint32_t current_cells = 0;

    int32_t war_cooldown_ticks = 0;
    std::vector<int32_t> wars_with;
    std::unordered_map<int32_t, std::string> war_goals;
    std::unordered_map<int32_t, uint64_t> war_started_tick;
    std::unordered_map<int32_t, double> relations; // other_cid -> -100..+100
    std::vector<int32_t> non_aggression_with;
    std::vector<int32_t> mil_access_with;

    // International law, UN, NATO sanctions & CSTO joint exercises
    double aggression_infamy = 0.0;
    int32_t un_sanctions_days = 0;
    int32_t npt_isolation_days = 0;
    int32_t nato_sanctions_days = 0;
    int32_t csto_exercise_bonus_days = 0;
    int32_t lend_lease_received_count = 0;
    double cached_maritime_trade_income = 0.0;
    int32_t cached_active_trade_routes = 0;
    uint64_t nuke_retaliation_cooldown = 0;

    float cap_x = 0.0f;
    float cap_y = 0.0f;
    float label_x = 0.0f;
    float label_y = 0.0f;
    float label_span = 80.0f;
    uint32_t area_px = 100;
    // Runtime-only largest-landmass UV bbox for GPU map flag fill (normalized [0..1], wrap-safe X)
    float flag_bbox_x0 = 0.0f;
    float flag_bbox_y0 = 0.0f;
    float flag_bbox_w = 0.0f;
    float flag_bbox_h = 0.0f;
    std::vector<UnitVariant> custom_variants;
};

struct UnitData {
    uint64_t id = 0; // Globally unique monotonic server-assigned ID (NEVER reused!)
    int32_t country_id = 0;
    std::string type_id;
    std::string model_name;
    int32_t domain = 0;
    float x = 0.0f;
    float y = 0.0f;
    float target_x = 0.0f;
    float target_y = 0.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;
    float org = 100.0f;
    float max_org = 100.0f;
    float attack = 15.0f;
    float defense = 12.0f;
    float breakthrough = 10.0f;
    float speed = 1.0f;
    float supply = 100.0f;

    // Direct Unit-vs-Unit Combat Stats & State
    float soft_attack = 14.0f;
    float hard_attack = 6.0f;
    float armor = 0.0f;
    float piercing = 8.0f;
    float fire_range = 6.5f;   // Base grid units (multiplied by grid_scale_factor())
    float reload_time = 2.0f;  // Sim ticks between salvos
    float fire_cooldown = 0.0f;
    float combat_fatigue = 0.0f; // 0..100 progressive exhaustion during prolonged fights
    float facing_angle = 0.0f;   // Radians (aims at target_unit_id in combat or move vector)
    uint64_t target_unit_id = 0; // Current enemy unit targeted directly (0 = none)
    uint8_t combat_state = 0;    // UnitCombatState
    uint8_t weapon_type = 0;     // 0=small_arms, 1=autocannon, 2=tank_cannon, 3=artillery, 4=mlrs, 5=air, 6=naval
    int32_t out_of_combat_ticks = 40; // Must be >=36 (3 days) before ANY HP/Org recovery starts
    int32_t disengage_ticks = 0;      // >0 when player manually orders RMB withdrawal/reposition

    bool in_combat = false;
    bool encircled = false;
    int32_t lasso_order_id = 0;
    int32_t garrison_base_id = 0;   // >0 when stored inside a MilitaryBaseData (hidden from map)
    int32_t heading_to_base_id = 0; // >0 when marching to dock into a MilitaryBaseData
    uint8_t stuck_ticks = 0;
    uint8_t reroute_cooldown = 0;
    uint8_t no_progress_ticks = 0;
    int8_t slide_dir = 0;           // Committed tangential slide side (-1, 0, +1)
    uint16_t path_wp_idx = 0;       // O(1) active index into path_waypoints
    bool needs_repath = false;
    uint32_t path_nav_ver = 0;
    float last_wp_dist = 0.0f;
    float group_goal_x = 0.0f;
    float group_goal_y = 0.0f;
    uint8_t cached_type_code = 0;
    float cached_hardness = 0.05f;
    NavClass cached_nav_class = NavClass::ARMOR;
    bool cached_is_artillery = false;
    bool cached_is_armor = false;
    bool cached_is_rot_air = false;
    bool cached_is_transport = false;
    bool cached_is_trade = false;
    bool hold_position = false;      // Explicit "Stop/Hold" command (disables auto-pullup until next order)
    uint8_t tactical_cooldown = 0;   // Staggered tactical micro-AI cooldown (flank/cover/standoff)
    int8_t flank_side = 0;           // Committed flanking wing (-1 left, +1 right)
    uint8_t ai_role = 0;             // Runtime strategic AI role: 0=none,1=front,2=counter_art,3=flank,4=recover,5=screen

    // Aviation Mission & Sortie State (domain == 1)
    uint8_t air_mission = 0;         // 0=standby, 1=superiority, 2=cas, 3=escort, 4=rtb
    uint8_t air_prev_mission = 1;    // Mission resumed automatically after RTB rearm/refuel
    float air_ammo = 100.0f;         // 0..100 sortie ordnance
    float air_fuel = 100.0f;         // 0..100 sortie endurance
    float air_orbit_phase = 0.0f;    // Smooth patrol orbit angle

    // Naval / Amphibious Transport / Trade / Escort State (domain == 2 + embarked land units)
    uint8_t naval_mission = 0;       // 0=idle/patrol, 1=embark_wait, 2=landing, 3=escort, 4=trade, 5=blockade
    uint64_t embarked_ship_id = 0;   // >0 when land unit is aboard a transport_ship (hidden from land map)
    uint64_t heading_to_ship_id = 0; // >0 when land unit is marching to board a transport_ship
    uint64_t escort_target_id = 0;   // >0 when combat ship escorts a transport or trade ship
    int32_t trade_route_id = 0;      // >0 when trade_ship runs a MaritimeTradeRoute
    float landing_x = 0.0f;          // Target beachhead land X for NAVAL_LANDING
    float landing_y = 0.0f;          // Target beachhead land Y for NAVAL_LANDING
    float pending_amphib_x = 0.0f;   // Deferred auto-sail target X once boarding completes (runtime)
    float pending_amphib_y = 0.0f;   // Deferred auto-sail target Y once boarding completes (runtime)
    int32_t cached_cargo_count = 0;  // Live embarked division count (0..5) for transport_ship

    // Expeditionary Corps & Surrogate Production State
    int32_t expeditionary_owner_id = 0; // >0 = home sender while deployed abroad
    int32_t expeditionary_host_id = 0;  // >0 = defended ally receiving support
    uint8_t expeditionary_mode = 0;     // 0=none, 1=sender_controlled, 2=host_commanded
    bool surrogate_built = false;       // true if assembled with rare-metal surrogate slowdown

    int64_t cached_manpower_cost = 10000;
    int32_t personnel_count = 0; // Full-strength real manpower represented by this division/wing/task group
    double cached_daily_upkeep = 3.0;
    double cached_daily_oil = 0.2;
    // Runtime-only kinematics velocity (cells/sim_tick) & MP priority boost (NOT serialized in .pwsave)
    float prev_tick_x = 0.0f;
    float prev_tick_y = 0.0f;
    float vel_x = 0.0f;
    float vel_y = 0.0f;
    uint64_t net_priority_until_tick = 0;
    std::vector<Vector2> path_waypoints; // Smoothed navigation waypoints (runtime)
};

enum class AirMission : uint8_t {
    STANDBY = 0,
    SUPERIORITY = 1,
    CAS = 2,
    ESCORT = 3,
    RTB = 4
};

enum class NavalMission : uint8_t {
    IDLE = 0,
    EMBARK_WAIT = 1,
    LANDING = 2,
    ESCORT = 3,
    TRADE = 4,
    BLOCKADE = 5
};

struct ActiveMissile {
    uint64_t id = 0;
    int32_t attacker_id = 0;
    int32_t target_cid = 0;
    float sx = 0.0f, sy = 0.0f;
    float tx = 0.0f, ty = 0.0f;
    float cur_x = 0.0f, cur_y = 0.0f;
    float alt = 0.0f;
    float angle = 0.0f;
    float progress = 0.0f;
    float speed_per_tick = 0.014f;
    float arc_height = 70.0f;
    float intercept_t = 0.88f;
    bool strategic = false;
    bool will_intercept = false;
    uint8_t phase = 0; // 0=boost, 1=exoatmospheric/midcourse, 2=terminal
};

struct FalloutZone {
    int32_t id = 0;
    float x = 0.0f, y = 0.0f;
    float wind_angle = 0.0f;
    float core_r = 10.0f;
    float plume_len = 24.0f;
    float plume_w = 12.0f;
    uint16_t ticks_left = 300;
    uint16_t max_ticks = 300;
    bool strategic = false;
};

struct NukeDetonationEvent {
    float x = 0.0f, y = 0.0f, alt = 0.0f;
    float wind_angle = 0.0f;
    float blast_r = 12.0f;
    bool strategic = false;
    bool intercepted = false;
};

struct MaritimeTradeRoute {
    int32_t id = 0;
    int32_t owner_id = 0;
    int32_t port_a_region_id = 0;
    int32_t port_b_region_id = 0;
    int32_t partner_country_id = 0;
    uint64_t ship_id = 0;
    float port_a_wx = 0.0f, port_a_wy = 0.0f;
    float port_b_wx = 0.0f, port_b_wy = 0.0f;
    bool heading_to_b = true;
    bool blockaded = false;
    bool active = true;
    double daily_value = 0.0;
    std::vector<Vector2> sea_path;
};

struct WarParticipant {
    int32_t country_id = 0;
    std::string join_reason;
    int64_t manpower_lost = 0;
    int32_t equipment_lost = 0;
    int32_t divisions_lost = 0;
};

struct WarRecord {
    int32_t id = 0;
    std::string name;
    std::string war_goal = "conquest";
    WarGoalData goal_data;
    uint64_t started_tick = 0;
    std::string started_date;
    std::vector<WarParticipant> attackers;
    std::vector<WarParticipant> defenders;
    std::unordered_map<int32_t, int32_t> captured_city_controllers; // region_id -> current controller_cid (100% deduplicated)
    std::unordered_map<uint32_t, uint16_t> cell_orig_owner;         // pixel_idx -> original owner before this war
    bool active = true;
};

struct PendingPeaceConference {
    int32_t id = 0;
    int32_t war_id = 0;
    int32_t winner_id = 0;
    int32_t loser_id = 0;
    double capitulation_pct = 100.0;
    bool forced_capitulation = true;
};

struct UNResolution {
    int32_t id = 0;
    std::string type; // "sanctions", "peacekeeping", "npt_condemn"
    int32_t target_cid = 0;
    int32_t proposer_cid = 0;
    int32_t secondary_cid = 0;
    std::string title;
    std::string desc;
    std::string date_str;
    int32_t days_remaining = 365;
    int32_t votes_for = 0;
    int32_t votes_against = 0;
    int32_t votes_abstain = 0;
    bool active = true;
};

struct MilitaryBaseData {
    int32_t id = 0;
    int32_t owner_id = 0;
    int32_t host_country_id = 0;
    int32_t region_id = 0;
    std::string name;
    std::string built_by;
    float x = 0.0f;
    float y = 0.0f;
    int32_t level = 1;       // 1..5 -> capacity 15, 25, 35, 45, 55
    int32_t fort_level = 1;
    int32_t aa_level = 1;
    float supply_stock = 100.0f;
    int32_t build_days_left = 6;
    int32_t total_build_days = 6;

    inline int32_t max_capacity() const { return 15 + std::max(0, level - 1) * 10; }
};

struct LassoOrder {
    int32_t id = 0;
    int32_t country_id = 0;
    bool arrow_mode = false;
    bool active = true;
    uint8_t attack_mode = 1u; // AttackMode: 0=Cautious, 1=Standard, 2=Assault, 3=Breakthrough
    int32_t active_ticks = 0;
    std::vector<float> poly_x;
    std::vector<float> poly_y;
    std::vector<uint32_t> target_cells;
    // Runtime-only operational progress & advance vector (NOT serialized -> 100% .pwsave compatible)
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    float target_cx = 0.0f;
    float target_cy = 0.0f;
    int32_t initial_cell_count = 0;
};

struct AllianceData {
    int32_t id = 0;
    std::string name;
    std::string tag;
    std::string emblem = "shield";
    std::string color_hex = "#3B82F6";
    std::string charter_type = "custom"; // "nato", "csto", "custom"
    std::string flag_layout = "h_tri";
    uint32_t flag_c1 = 0x1D4ED8u;
    uint32_t flag_c2 = 0xF59E0Bu;
    uint32_t flag_c3 = 0x1E293Bu;
    uint32_t flag_emblem_color = 0xFACC15u;
    bool flag_emblem_outline = true;
    float flag_emblem_scale = 1.0f;
    float flag_emblem_pos_x = 0.5f;
    float flag_emblem_pos_y = 0.5f;
    std::string official_language = "Русский";
    std::string currency_name;
    std::string currency_code;
    int32_t leader_id = 0;
    int32_t council_cooldown_days = 0;
    int32_t exercises_cooldown_days = 0;
    std::vector<int32_t> members;

    inline bool has_shared_currency() const { return !currency_code.empty(); }
};

struct SimEvent {
    std::string category;
    std::string message;
    std::string date_str;
    float x = 0.0f;
    float y = 0.0f;
    float from_x = 0.0f;
    float from_y = 0.0f;
    int32_t actor_id = 0;
    int32_t target_id = 0;
    bool extra_flag = false;
};

class PixelWarSim : public Node {
    GDCLASS(PixelWarSim, Node)

public:
    static constexpr uint8_t DIPLO_WAR      = 0x01u;
    static constexpr uint8_t DIPLO_ALLY     = 0x02u;
    static constexpr uint8_t DIPLO_ACCESS   = 0x04u;
    static constexpr uint8_t DIPLO_ENTER    = 0x08u;
    static constexpr uint8_t DIPLO_NEIGHBOR = 0x10u;

private:
    bool initialized = false;
    int32_t grid_w = 1024;
    int32_t grid_h = 512;
    int32_t chunk_cols = 16;
    int32_t chunk_rows = 8;
    int32_t chunk_count = 128;
    SandboxSettings sandbox;
    bool sandbox_start_mult_applied = false;
    uint64_t net_last_sandbox_hash = 0;
    int32_t difficulty = 1;
    uint64_t sim_tick = 0;
    int32_t game_year = 2026;
    int32_t game_month = 1;
    int32_t game_day = 1;
    uint8_t world_hour = 0; // 0..23 UTC-shifted sub-day hour (advances +2 per sim tick; local_hour = fmod(world_hour + x/W*24, 24))

    // Deterministic Coarse WeatherGrid (96x48, wrap-by-X), Elevation LUT & War Reparations
    static constexpr int32_t WEATHER_W = 96;
    static constexpr int32_t WEATHER_H = 48;
    static constexpr int32_t WEATHER_CELLS = WEATHER_W * WEATHER_H;
    uint64_t weather_rng_state = 0x9E3779B97F4A7C15ULL;
    uint32_t weather_step_seq = 0;
    uint64_t weather_visual_version = 1;
    std::array<WeatherCell, WEATHER_CELLS> weather_cells{};
    std::array<WeatherCellStatic, WEATHER_CELLS> weather_static{};
    std::vector<WeatherFront> weather_fronts;
    int32_t elev_w = 0;
    int32_t elev_h = 0;
    std::vector<uint8_t> elev_grid;
    std::vector<ActiveReparationPact> active_reparations;
    int32_t next_reparation_id = 1;
    uint32_t net_last_weather_seq = UINT32_MAX;
    uint8_t net_last_world_hour = 255u;
    std::array<WeatherCell, WEATHER_CELLS> net_last_weather_cells{};
    bool net_weather_has_baseline = false;
    bool net_weather_force_full = false;
    int32_t net_last_weather_day = -1;
    uint64_t net_weather_bytes_sent = 0;
    uint32_t net_weather_packets_sent = 0;
    bool render_day_night_enabled = true;
    float render_visual_hour = 0.0f;

    // Derived zero-cost lookup caches for compute_combat_env_modifiers() (purely derived from world state; 0 hash impact!)
    struct RegionUrbanHint {
        float cx = 0.0f;
        float cy = 0.0f;
        uint8_t valid = 0;
        uint8_t is_capital = 0;
    };
    mutable std::vector<RegionUrbanHint> env_region_lut;
    mutable size_t env_region_lut_count = 0;
    mutable int32_t env_astro_doy = -1;
    mutable uint8_t env_astro_hour = 255u;
    mutable float env_decl_sin = 0.0f;
    mutable float env_decl_cos = 1.0f;
    mutable std::array<float, WEATHER_H> env_lat_sin{};
    mutable std::array<float, WEATHER_H> env_lat_cos{};
    mutable std::array<float, WEATHER_H> env_lat_deg{};
    mutable std::array<SeasonType, WEATHER_H> env_lat_season{};
    mutable std::array<float, WEATHER_W> env_lon_cos_ha{};
    mutable std::array<float, WEATHER_W> env_lon_local_h{};
    mutable bool env_lat_trig_init = false;
    std::vector<float> scratch_unit_env_spd;
    void refresh_env_fast_caches() const;
    uint64_t next_unit_id = 1;
    uint64_t next_spawn_release_id = 1;
    uint64_t next_missile_id = 1;
    int32_t next_fallout_zone_id = 1;
    int32_t next_trade_route_id = 1;
    int32_t next_lasso_id = 1;
    int32_t next_alliance_id = 1;
    int32_t next_region_id = 1;
    int32_t next_country_id = 1;
    int32_t next_battle_id = 1;
    int32_t next_construction_id = 1;
    int32_t next_unit_prod_id = 1;
    int32_t next_war_id = 1;
    int32_t next_un_res_id = 1;
    int32_t next_base_id = 1;
    int32_t next_peace_conf_id = 1;
    int32_t human_country_id = 1;
    int32_t total_sim_days = 0;

    // =================== GEO-ECONOMY, BANKING, SANCTIONS, RELATION ANALYZER & AID STATE ===================
    bool geo_economy_initialized = false;
    bool show_trade_routes_layer = true;
    int32_t next_trade_offer_id = 1;
    int32_t next_trade_contract_id = 1;
    int32_t next_customs_union_id = 1;
    int32_t next_loan_id = 1;
    int32_t next_deposit_id = 1;
    int32_t next_frozen_id = 1;
    int32_t next_fund_id = 1;
    int32_t next_fund_prop_id = 1;
    int32_t next_sanction_id = 1;
    int32_t next_aid_req_id = 1;
    int32_t next_ultimatum_id = 1;
    int32_t next_transfer_offer_id = 1;
    int32_t next_diplo_prop_id = 1;
    uint64_t next_action_seq_id = 1;
    uint32_t eco_ai_rr_cursor = 0;
    uint64_t geo_net_version = 1;
    bool geo_net_dirty = false;

    WorldLedgerAudit ledger_audit;
    WorldMarketState world_market;
    std::vector<CountryEcoProfile> country_eco; // Indexed directly by country_id (O(1) flat array!)
    std::vector<TradeOffer> trade_offers;
    std::vector<TradeContract> trade_contracts;
    std::vector<CustomsUnion> customs_unions;
    std::vector<LoanContract> loan_contracts;
    std::vector<ForeignReserveDeposit> foreign_deposits;
    std::vector<FrozenAsset> frozen_assets;
    std::vector<EconomicFund> economic_funds;
    std::vector<SanctionPackage> sanction_packages;
    std::vector<DiplomacyActionRecord> diplo_action_ledger; // Bounded dense ring buffer (max 4096)
    std::vector<RelationModifier> relation_modifiers;
    std::vector<AidRequest> aid_requests;
    std::vector<SecurityGuarantee> security_guarantees;
    std::vector<UltimatumOffer> active_ultimatums;
    std::vector<TransferOffer> transfer_offers;
    std::vector<PendingDiploProposal> pending_diplo_proposals;
    std::unordered_map<uint64_t, int32_t> ultimatum_cooldown_until_day;
    std::unordered_map<uint64_t, int32_t> fear_memory_bonus;
    std::vector<int32_t> scratch_silos_by_cid; // Reusable buffer (eliminates per-tick unordered_map!)
    std::array<int64_t, COMMODITY_COUNT> scratch_mkt_supply{};
    std::array<int64_t, COMMODITY_COUNT> scratch_mkt_demand{};
    std::array<int64_t, COMMODITY_COUNT> scratch_mkt_reserves{};

    std::vector<uint16_t> cell_owner;
    std::vector<uint16_t> cell_region;
    std::vector<uint8_t> cell_terrain;
    std::vector<uint8_t> cell_flags;
    std::vector<uint8_t> cell_capture_prog;
    std::vector<uint8_t> cell_fallout_lvl; // Quantized 0..15 radiation intensity for O(1) shader & debuff reads

    std::unordered_map<uint32_t, ActiveCapture> active_captures;
    std::unordered_map<uint32_t, uint16_t> active_fallout;
    std::vector<ActiveMissile> active_missiles;
    std::vector<FalloutZone> fallout_zones;
    std::vector<NukeDetonationEvent> pending_nuke_detonations;
    std::vector<NukeDetonationEvent> net_nuke_detonations;
    std::unordered_map<int32_t, MaritimeTradeRoute> maritime_trade_routes;
    std::unordered_map<int32_t, BattleData> active_battles;
    std::vector<ConstructionOrder> construction_queue;
    std::vector<UnitProductionOrder> unit_production_queue;
    std::vector<SpawnReleaseOrder> spawn_release_queue;
    std::unordered_map<int32_t, int32_t> spawn_source_cooldown;
    std::vector<SpawnQueueBadge> synced_spawn_badges;
    std::vector<CombatFireEvent> pending_fire_events;
    std::vector<CombatFireEvent> net_fire_events;
    std::vector<CombatDestroyEvent> pending_destroy_events;
    std::vector<CombatDestroyEvent> net_destroy_events;
    UnitSpatialGrid unit_spatial_grid;

    // Unified flat Passability / Cost Navigation Grid (incremental regional updates)
    static constexpr uint8_t NAV_ANY_WATER   = 0x01u;
    static constexpr uint8_t NAV_ALL_WATER   = 0x02u;
    static constexpr uint8_t NAV_HAS_MTN     = 0x04u;
    static constexpr uint8_t NAV_HAS_FOREST  = 0x08u;
    static constexpr uint8_t NAV_HAS_BUNKER  = 0x10u;
    static constexpr uint8_t NAV_MIXED_OWNER = 0x20u;
    static constexpr uint8_t NAV_HAS_FALLOUT = 0x40u;
    static constexpr uint8_t NAV_HAS_BASE    = 0x80u;

    int32_t nav_stride = 4;
    int32_t nav_w = 0;
    int32_t nav_h = 0;
    uint32_t nav_version = 1;
    bool nav_full_rebuild = true;
    std::vector<uint8_t> nav_flags;
    std::vector<uint16_t> nav_primary_owner;
    std::vector<uint8_t> nav_anchor_xy;
    std::vector<uint8_t> nav_water_anchor_xy;
    std::vector<uint8_t> nav_base_cost_inf;
    std::vector<uint8_t> nav_base_cost_arm;
    std::vector<uint8_t> nav_dirty_flag;
    std::vector<int32_t> nav_dirty_list;

    struct NavHeapNode {
        float f;
        int32_t id;
    };
    struct NavScratch {
        int32_t size = 0;
        uint32_t stamp = 1;
        std::vector<uint32_t> visit_stamp;
        std::vector<uint32_t> closed_stamp;
        std::vector<uint32_t> eval_stamp;
        std::vector<uint8_t> eval_ok;
        std::vector<float> eval_cost;
        std::vector<Vector2> eval_wpt;
        std::vector<float> g_score;
        std::vector<int32_t> came_from;
        std::vector<NavHeapNode> heap;
        std::vector<int32_t> raw_cells;
        std::vector<Vector2> tmp_pts;
        std::vector<Vector2> smooth_pts;

        void ensure_size(int32_t n) {
            if (n < 0) n = 0;
            if (size != n) {
                size = n;
                visit_stamp.assign(static_cast<size_t>(n), 0u);
                closed_stamp.assign(static_cast<size_t>(n), 0u);
                eval_stamp.assign(static_cast<size_t>(n), 0u);
                eval_ok.assign(static_cast<size_t>(n), 0u);
                eval_cost.assign(static_cast<size_t>(n), 1.0f);
                eval_wpt.assign(static_cast<size_t>(n), Vector2());
                g_score.assign(static_cast<size_t>(n), 0.0f);
                came_from.assign(static_cast<size_t>(n), -1);
                stamp = 1;
            }
            heap.clear();
            raw_cells.clear();
            tmp_pts.clear();
            smooth_pts.clear();
        }
        uint32_t next_stamp() {
            if (stamp >= 0xFFFFFFFCu) {
                std::fill(visit_stamp.begin(), visit_stamp.end(), 0u);
                std::fill(closed_stamp.begin(), closed_stamp.end(), 0u);
                std::fill(eval_stamp.begin(), eval_stamp.end(), 0u);
                stamp = 1;
            }
            return ++stamp;
        }
        inline void heap_push(float f, int32_t id) {
            heap.push_back({f, id});
            size_t i = heap.size() - 1;
            while (i > 0) {
                size_t p = (i - 1) >> 1;
                if (heap[p].f <= heap[i].f) break;
                std::swap(heap[p], heap[i]);
                i = p;
            }
        }
        inline NavHeapNode heap_pop() {
            NavHeapNode top = heap[0];
            NavHeapNode last = heap.back();
            heap.pop_back();
            if (!heap.empty()) {
                size_t n = heap.size();
                size_t i = 0;
                heap[0] = last;
                while (true) {
                    size_t l = (i << 1) + 1;
                    if (l >= n) break;
                    size_t r = l + 1;
                    size_t s = (r < n && heap[r].f < heap[l].f) ? r : l;
                    if (heap[i].f <= heap[s].f) break;
                    std::swap(heap[i], heap[s]);
                    i = s;
                }
            }
            return top;
        }
    };
    mutable NavScratch nav_scratch;

    // Reusable slot-BFS scratch (zero per-order heap allocations)
    mutable std::vector<uint32_t> slot_bfs_stamp;
    mutable uint32_t slot_bfs_gen = 1;
    mutable std::vector<int32_t> slot_bfs_queue;

    // Reusable hot-loop buffers for step_units_and_combat() / step_lasso_capture() / AI / Supply (ZERO per-tick mallocs!)
    struct CountryEcoAcc {
        int32_t civ = 0, mil = 0, infra = 0, pow = 0, oil = 0, steel = 0, tung = 0, uran = 0, farm = 0, house_dist = 0;
        int32_t unit_cnt = 0;
        int64_t pop = 0, house = 0, active_army = 0;
        int64_t core_pop = 0, tax_pop = 0;
        double upkeep = 0.0;
        double oil_upkeep = 0.0;
    };
    struct BattleSummaryCluster {
        float sum_x = 0.0f, sum_y = 0.0f;
        int count = 0;
        int32_t side_a = 0, side_b = 0;
        float power_a = 0.0f, power_b = 0.0f;
        float org_a = 0.0f, org_b = 0.0f;
        int units_a = 0, units_b = 0;
    };
    struct BaseObstacle {
        int32_t id = 0;
        int32_t owner_id = 0;
        float x = 0.0f;
        float y = 0.0f;
    };
    struct UnitCombatScan {
        float enemy_x = 0.0f;
        float enemy_y = 0.0f;
        float nearest_enemy_d2 = 1e30f;
        float ally_tgt_x = 0.0f;
        float ally_tgt_y = 0.0f;
        float nearest_fight_ally_d2 = 1e30f;
        float threat_x = 0.0f;
        float threat_y = 0.0f;
        float close_threat_d2 = 1e30f;
        int16_t ally_ahead_cnt = 0;
        int16_t ally_near_cnt = 0;
        uint8_t flags = 0; // bit0=has_enemy, bit1=has_ally_tgt, bit2=has_threat
    };
    struct AiFrontState {
        int32_t enemy_id = 0;
        float threat_x = 0.0f;
        float threat_y = 0.0f;
        float front_anchor_x = 0.0f;
        float front_anchor_y = 0.0f;
        float front_nx = 1.0f;
        float front_ny = 0.0f;
        float weak_flank_x = 0.0f;
        float weak_flank_y = 0.0f;
        float enemy_art_x = -1.0f;
        float enemy_art_y = -1.0f;
        int32_t enemy_total_near = 0;
        int32_t enemy_inf_near = 0;
        int32_t enemy_arm_near = 0;
        int32_t enemy_art_near = 0;
        float enemy_near_power = 0.0f;
        float terrain_hardness = 0.0f;
        int32_t threatened_region_id = -1;
        bool is_overland = false;
        bool under_invasion = false;
        bool has_weak_flank = false;
    };
    struct CountryAiState {
        int32_t primary_enemy_id = 0;
        float threat_x = 0.0f;
        float threat_y = 0.0f;
        float front_anchor_x = 0.0f;
        float front_anchor_y = 0.0f;
        float front_nx = 1.0f;
        float front_ny = 0.0f;
        float enemy_art_x = -1.0f;
        float enemy_art_y = -1.0f;
        int32_t enemy_total_near = 0;
        int32_t enemy_inf_near = 0;
        int32_t enemy_arm_near = 0;
        int32_t enemy_art_near = 0;
        float enemy_near_power = 0.0f;
        int32_t threatened_region_id = -1;
        uint32_t last_cells_snapshot = 0;
        bool under_invasion = false;
        uint64_t last_eval_tick = 0;
        int32_t last_mob_day = -1000;
        uint64_t last_train_tick = 0;
        // Multi-front operational state (runtime-only, rebuilt during staggered wartime planning)
        std::vector<AiFrontState> fronts;
        int32_t last_monthly_plan_day = -40;
        int32_t last_formable_check_day = -60;
        // Utility AI Geopolitical Brain (seed-driven, serialized in .pwsave!)
        // 0=Defensive, 1=Economic, 2=MaritimeTrade, 3=Technological, 4=Diplomatic, 5=Opportunistic
        uint8_t doctrine = 0;
        uint8_t trait_ambition = 50;
        uint8_t trait_caution = 55;
        uint8_t trait_trade = 50;
        uint8_t trait_diplomacy = 50;
        int32_t last_diplo_day = -100;
        int32_t last_war_eval_day = -100;
        int32_t last_peace_eval_day = -100;
        int32_t rival_cid = 0;
        int32_t threat_cid = 0;
        uint32_t war_cells_anchor = 0;
        int32_t war_cells_anchor_day = 0;
    };

    std::vector<uint32_t> scratch_warring_dense;
    std::vector<uint32_t> scratch_repath_dense;
    std::vector<std::pair<uint32_t, Vector2>> scratch_sep_pushes;
    std::vector<int32_t> scratch_ucnt_by_cid;
    std::vector<float> scratch_sup_cap_by_cid;
    std::vector<float> scratch_unit_local_adv;
    std::vector<UnitCombatScan> scratch_unit_scan;
    std::vector<uint8_t> scratch_destroyed_flag;
    std::vector<uint64_t> scratch_destroyed_ids;
    std::vector<uint32_t> scratch_free_war_dense;
    std::vector<uint32_t> scratch_lasso_remaining;
    std::vector<uint32_t> scratch_lasso_frontier;
    std::vector<uint32_t> scratch_lasso_attackers;
    std::vector<int32_t> scratch_ai_target_reg;
    std::vector<int32_t> scratch_ai_unit_cnt;
    std::vector<int32_t> scratch_ai_queued_cnt;
    std::vector<double> scratch_ai_power;
    std::vector<CountryAiState> ai_country_states;
    std::vector<CountryEcoAcc> scratch_eco_acc;
    std::vector<BattleSummaryCluster> scratch_war_clusters;
    std::vector<BaseObstacle> active_base_obstacles;
    std::vector<WarRecord *> active_wars_dense;
    std::vector<uint8_t> scratch_sup_warring;
    std::vector<uint8_t> scratch_sup_lo;
    std::vector<uint32_t> scratch_sup_stamp;
    uint32_t scratch_sup_gen = 0;
    std::vector<uint16_t> scratch_own_lo;
    std::vector<uint32_t> scratch_sup_q;
    std::vector<uint32_t> scratch_sup_applied_lo;
    std::vector<uint8_t> scratch_sup_block_dirty;
    int32_t scratch_sup_step = 4;
    int32_t scratch_sup_sw = 0;
    int32_t scratch_sup_sh = 0;
    std::vector<uint32_t> scratch_front_cands;
    // Persistent zero-alloc scratch buffers for recompute_dirty_country_labels & tick caches
    std::vector<uint16_t> scratch_lbl_sgrid;
    std::vector<int32_t> scratch_lbl_visited;
    std::vector<int32_t> scratch_lbl_dist;
    std::vector<int32_t> scratch_lbl_ux;
    std::vector<int32_t> scratch_lbl_q;
    std::vector<int32_t> scratch_lbl_cur_comp;
    std::vector<int32_t> scratch_lbl_best_comp;
    std::vector<std::vector<int32_t>> scratch_lbl_cells_by_cid;
    std::vector<uint8_t> scratch_fuel_deficit_by_cid;
    std::vector<uint8_t> scratch_at_war_by_cid;
    std::vector<double> scratch_wage_m_by_cid;
    uint32_t repath_rr_cursor = 0;
    uint32_t human_repath_rr_cursor = 0;
    uint32_t war_ai_rr_cursor = 0;
    bool cap_regions_dirty = true;
    bool bases_cache_dirty = true;
    uint64_t regions_version = 1;
    uint64_t bases_version = 1;

    // =================== DIRECT C++ RENDERINGSERVER TACTICAL RENDERER STATE ===================
    struct UnitVisState {
        uint64_t id = 0;
        // Rendered visual position & facing (screen-space smooth, zero-jump C0 continuous)
        float x = 0.0f;
        float y = 0.0f;
        float srv_x = 0.0f;
        float srv_y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float err_x = 0.0f;
        float err_y = 0.0f;
        float extrap_elapsed = 0.0f;
        float fx = 1.0f;
        float fy = 0.0f;
        float facing_angle = 0.0f;
        float target_facing = 0.0f;
        float pred_tx = 0.0f;
        float pred_ty = 0.0f;
        float pred_ttl = 0.0f;
        float pred_speed = 0.0f;
        bool has_net_kin = false;
        float recoil = 0.0f;
        float hit_flash = 0.0f;
        float last_hp = 100.0f;
        float wake_last_x = -1.0f;
        float wake_last_y = -1.0f;
        uint32_t seen_gen = 0;
    };
    struct RenderShipWake {
        float x = 0.0f, y = 0.0f;
        float dx = 1.0f, dy = 0.0f;
        float t = 0.0f, dur = 2.4f;
        float width = 1.0f;
    };
    struct RenderSeaCreature {
        float x = 0.0f, y = 0.0f;
        float dir_x = 1.0f, dir_y = 0.0f;
        float t = 0.0f, dur = 7.5f;
        float scale = 1.0f;
        uint8_t kind = 0; // 0=whale, 1=dolphins, 2=fish_school
    };
    struct RenderTracer {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        float t = 0.0f, dur = 0.25f;
        uint8_t wtype = 0;
        bool impact_done = false;
    };
    struct RenderExplosion {
        float x = 0.0f, y = 0.0f, t = 0.0f, dur = 0.4f, size = 1.0f;
        bool is_kill = false;
    };
    struct RenderWreck {
        float x = 0.0f, y = 0.0f, t = 0.0f, dur = 5.2f;
        bool armored = false;
    };
    struct RenderNukeCloud {
        float x = 0.0f, y = 0.0f, alt = 0.0f;
        float wind_angle = 0.0f;
        float max_r = 28.0f;
        float t = 0.0f;
        float dur = 13.5f;
        bool strategic = false;
        bool intercepted = false;
    };
    struct RenderAtlasRect {
        float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
        bool valid = false;
    };
    struct RenderedBaseHit {
        int32_t id = 0;
        int32_t owner_id = 0;
        int32_t build_days_left = 0;
        float wx = 0.0f;
        float wy = 0.0f;
        std::string name;
    };
    struct RenderedAirbaseHit {
        int32_t country_id = 0;
        Rect2 rect;
        std::vector<uint64_t> unit_ids;
    };
    struct RenderedStackHit {
        int32_t country_id = 0;
        float wx = 0.0f;
        float wy = 0.0f;
        std::vector<uint64_t> unit_ids;
    };
    struct RenderCityMarker {
        float x = 0.0f;
        float y = 0.0f;
        int64_t pop = 0;
        bool is_capital = false;
    };

    DenseUnitStore<UnitVisState> render_unit_vis;
    std::vector<RenderTracer> render_tracers;
    std::vector<RenderExplosion> render_explosions;
    std::vector<RenderWreck> render_wrecks;
    std::vector<RenderNukeCloud> render_nuke_clouds;
    std::vector<RenderShipWake> render_ship_wakes;
    std::vector<RenderSeaCreature> render_sea_creatures;
    int32_t render_sea_quality = 2; // 0=Off, 1=Normal, 2=High
    float render_creature_spawn_cd = 1.2f;
    uint32_t render_cosmetic_rng = 0x9E3779B9u;
    RID render_sprite_atlas_rid;
    RenderAtlasRect render_sprite_uvs[24];
    RID render_flag_atlas_rid;
    std::vector<RenderAtlasRect> render_flag_uvs;
    Ref<Font> render_font;
    std::vector<RenderedBaseHit> render_bases_hit;
    std::vector<RenderedAirbaseHit> render_airbases_hit;
    std::vector<RenderedStackHit> render_stacks_hit;
    std::vector<RenderCityMarker> render_megacities;
    uint64_t render_megacities_ver = 0;
    uint32_t render_vis_gen = 1;
    uint64_t render_kinematics_version = 1;
    uint64_t render_last_kin_version = 0;
    uint64_t render_last_drawn_tick = UINT64_MAX;
    float render_map_scale = 1.0f;
    int32_t client_game_speed = 1;
    Rect2 render_last_cam_rect;
    float render_last_zoom = -1.0f;
    uint64_t render_last_sel_hash = 0;
    bool render_last_had_motion = true;
    bool render_last_had_targeting = false;
    Vector2 render_last_mouse_world;
    int32_t render_last_player_cid = -1;

    // Client-side smoothness & visible update-rate telemetry (zero overhead in SP!)
    uint64_t net_vis_win_start_ms = 0;
    uint32_t net_vis_updates_cur = 0;
    std::unordered_set<uint64_t> net_vis_unique_units_cur;
    float net_vis_update_hz = 0.0f;
    float net_smooth_err_avg_px = 0.0f;
    float net_smooth_err_max_px = 0.0f;
    double net_err_accum_px = 0.0;
    uint32_t net_err_samples = 0;
    float net_err_window_max_px = 0.0f;
    float net_client_eff_tps = 12.0f;

    // Host-side real-time simulation tick rate estimator (ticks/sec -> exact real-time velocity)
    uint64_t host_tps_anchor_ms = 0;
    uint64_t host_tps_anchor_tick = 0;
    uint64_t host_last_step_ms = 0;
    float host_effective_tps = 12.0f;

    // Reusable zero-alloc vertex/index staging buffers for RenderingServer triangle-array batching
    std::vector<Vector2> rb_pts_ground, rb_pts_sprites, rb_pts_ui, rb_pts_flags, rb_pts_vfx, rb_pts_cities;
    std::vector<Color> rb_col_ground, rb_col_sprites, rb_col_ui, rb_col_flags, rb_col_vfx, rb_col_cities;
    std::vector<Vector2> rb_uv_sprites, rb_uv_flags, rb_uv_cities;
    std::vector<int32_t> rb_idx_ground, rb_idx_sprites, rb_idx_ui, rb_idx_flags, rb_idx_vfx, rb_idx_cities;
    PackedVector2Array pk_pts, pk_uvs;
    PackedColorArray pk_cols;
    PackedInt32Array pk_idx, pk_empty_i32;
    PackedFloat32Array pk_empty_f32;
    std::unordered_set<uint64_t> rb_sel_set;
    std::unordered_map<int64_t, int32_t> rb_base_gar_counts;
    std::unordered_map<int64_t, SpawnQueueBadge> rb_spawn_agg;

    void rebuild_render_megacities();
    Dictionary make_unit_dict(const UnitData &u) const;

    struct LandPathResult {
        std::vector<Vector2> waypoints;
        Vector2 resolved_goal;
        int32_t nodes_expanded = 0;
        bool reached_goal = false;
        bool unreachable_clamped = false;
    };

    std::unordered_map<int32_t, std::unordered_set<int32_t>> country_neighbors;
    bool neighbors_dirty = false;

    bool map_dirty = true;
    bool regions_dirty = true;
    bool palette_dirty = true;
    bool supply_dirty = true;
    std::vector<uint64_t> dirty_chunk_mask{ ~0ULL, ~0ULL };
    std::vector<uint64_t> dirty_region_chunk_mask{ ~0ULL, ~0ULL };
    std::vector<uint32_t> net_dirty_cells;
    std::vector<uint64_t> net_dirty_bits;
    std::unordered_set<int32_t> net_dirty_regions;
    inline void clear_net_dirty_cells() {
        if (!net_dirty_bits.empty()) {
            if (net_dirty_cells.size() * 8u < net_dirty_bits.size()) {
                for (uint32_t idx : net_dirty_cells) {
                    const size_t w = static_cast<size_t>(idx) >> 6;
                    if (w < net_dirty_bits.size()) net_dirty_bits[w] = 0ULL;
                }
            } else {
                std::fill(net_dirty_bits.begin(), net_dirty_bits.end(), 0ULL);
            }
        }
        net_dirty_cells.clear();
    }

    // Compact authoritative territory & border-change delta operations (replaces megabyte full resyncs!)
    enum class NetTerrOpKind : uint8_t {
        COUNTRY_ANNEX = 1,       // all cells owned by from_cid -> to_cid (+ clear captures)
        REGIONS_TRANSFER = 2,    // all land cells in region_ids where (from_cid==0 || owner==from_cid) -> to_cid
        POLYGON_TRANSFER = 3,    // deterministic point_in_polygon(from_cid -> to_cid, poly_x, poly_y)
        CIRCLE_PAINT = 4,        // deterministic sandbox brush circle(to_cid, gx, gy, radius)
        RESTORE_CORE_BORDERS = 5 // restore war borders between from_cid and to_cid via core_owner + rare exact overrides
    };
    struct NetTerritoryOp {
        NetTerrOpKind kind = NetTerrOpKind::COUNTRY_ANNEX;
        int32_t from_cid = 0;
        int32_t to_cid = 0;
        int32_t gx = 0;
        int32_t gy = 0;
        int32_t radius = 0;
        std::vector<uint16_t> region_ids;
        std::vector<float> poly_x;
        std::vector<float> poly_y;
        std::vector<std::pair<uint32_t, uint16_t>> exact_overrides;
    };
    std::vector<NetTerritoryOp> net_territory_ops;
    std::unordered_set<uint64_t> net_teleported_units;
    mutable uint64_t last_net_snap_raw_bytes = 0;
    mutable uint64_t last_net_snap_comp_bytes = 0;
    mutable bool last_net_snap_omitted_static_geo = false;

    std::unordered_map<int32_t, CountryData> countries;
    std::unordered_map<int32_t, RegionData> regions;
    DenseUnitStore<UnitData> units;
    std::vector<CountryData *> country_by_id;
    std::vector<CountryData *> countries_dense;
    std::vector<RegionData *> region_by_id;
    std::vector<RegionData *> regions_dense;
    int32_t diplo_stride = 0;
    std::vector<uint8_t> diplo_matrix;
    std::unordered_map<int32_t, LassoOrder> lasso_orders;
    std::unordered_map<int32_t, AllianceData> alliances;
    std::unordered_map<int32_t, WarRecord> active_wars;
    std::vector<PendingPeaceConference> pending_peace_conferences;
    std::vector<UNResolution> un_resolutions;
    std::unordered_map<int32_t, MilitaryBaseData> military_bases;

    std::vector<TechDef> tech_catalog;
    std::unordered_map<std::string, size_t> tech_index;
    std::vector<UnitTypeDef> unit_catalog;
    std::unordered_map<std::string, size_t> unit_index;

    // Data-driven Real World Armies OOB (data/real_armies_oob.json) & Country Cosmetics/Formables (data/country_cosmetics.json)
    struct RealArmyOobEntry {
        int64_t active_personnel = 0;
        int64_t reserve_personnel = 0;
        float armor_score = 0.22f;
        float artillery_score = 0.14f;
        float air_score = 0.08f;
        float navy_score = 0.06f;
        int32_t tech_tier_hint = 1;
        std::vector<std::string> extra_techs;
    };
    struct CosmeticVariantDef {
        std::string name;
        std::string color_hex;
        std::string flag_layout;
        std::string flag_c1;
        std::string flag_c2;
        std::string flag_c3;
        std::string flag_emblem;
    };
    struct FormableNationDef {
        std::string id;
        std::string name;
        std::string desc;
        std::string color_hex;
        std::string flag_layout;
        std::string flag_c1;
        std::string flag_c2;
        std::string flag_c3;
        std::string flag_emblem;
        std::vector<std::string> eligible_isos;
        std::vector<std::string> required_core_isos;
        float min_core_ratio = 0.65f;
        std::vector<int32_t> resolved_required_regions;
        std::vector<int32_t> resolved_required_capitals;
    };
    int32_t oob_inf_personnel = 15000;
    int32_t oob_armor_personnel = 12000;
    int32_t oob_art_personnel = 8000;
    int32_t oob_air_personnel = 4000;
    int32_t oob_navy_personnel = 5000;
    std::unordered_map<std::string, RealArmyOobEntry> real_armies_oob;
    std::unordered_map<std::string, std::unordered_map<std::string, CosmeticVariantDef>> gov_cosmetics_by_iso;
    std::unordered_map<std::string, std::string> iso_adjectives_ru;
    std::unordered_map<std::string, std::string> union_pair_names_ru;
    std::vector<FormableNationDef> formable_nations;
    uint64_t flag_atlas_version = 1;
    uint64_t label_layout_version = 1;
    std::vector<uint8_t> dirty_label_cids;
    bool labels_dirty_any = false;
    bool labels_dirty_all = false;
    uint64_t last_label_recompute_tick = 0;
    uint64_t client_last_supply_recompute_ms = 0;
    uint64_t client_last_label_recompute_ms = 0;
    std::unordered_map<int32_t, uint64_t> net_last_passport_hash;

    struct CountryBriefSnap {
        int32_t id = 0;
        std::string iso;
        std::string name;
        std::string capital;
        std::string leader;
        std::string continent;
        double gdp = 0.0;
        int32_t alliance_id = 0;
        uint32_t color_rgb = 0;
        std::string flag_layout;
        uint32_t flag_c1 = 0;
        uint32_t flag_c2 = 0;
        uint32_t flag_c3 = 0;
        std::string flag_emblem;
        bool has_custom_flag = false;
        int32_t regions_count = 0;
        int32_t units_count = 0;
        int64_t population = 0;
        float cap_x = 0.0f;
        float cap_y = 0.0f;
    };
    struct AsyncSaveJob {
        std::vector<uint8_t> header_bytes;
        std::vector<uint16_t> cell_owner_copy;
        std::vector<uint8_t> cell_flags_copy;
        std::vector<uint16_t> cell_region_copy;
        std::vector<uint8_t> cell_terrain_copy;
        std::vector<uint8_t> tail_bytes;
        bool read_static_geo_direct = false;
        size_t total_cells = 0;
        std::vector<CountryBriefSnap> countries_brief;
        std::filesystem::path dst_path;
        std::filesystem::path tmp_path;
        std::filesystem::path bak_path;
        std::filesystem::path meta_path;
        std::filesystem::path meta_tmp_path;
        std::string meta_json_template;
        std::string path_str;
        std::string slot_name;
        std::string game_date;
    };
    struct AsyncSaveResult {
        bool ok = false;
        std::string path;
        std::string slot_name;
        std::string game_date;
        std::string error_msg;
    };
    mutable std::mutex async_save_mtx;
    mutable std::condition_variable async_save_cv;
    mutable std::deque<AsyncSaveJob> async_save_queue;
    mutable std::deque<AsyncSaveResult> async_save_results;
    mutable std::vector<uint16_t> async_save_reusable_owner;
    mutable std::vector<uint8_t> async_save_reusable_flags;
    mutable std::vector<uint8_t> async_save_reusable_tail;
    mutable size_t async_save_prewarm_cells = 0;
    mutable std::thread async_save_thread;
    mutable bool async_save_stop = false;
    mutable bool async_save_in_flight = false;
    void start_async_save_worker_locked() const;
    void async_save_worker_loop() const;
    void stop_async_save_worker();

    std::vector<SimEvent> recent_events;
    std::mt19937 rng{20260401};
    int32_t active_random_seed = 20260401;
    bool seed_explicitly_set = false;
    bool dynamic_world_mode = true;
    uint64_t last_global_ai_war_tick = 0;
    bool is_custom_map_world = false;
    mutable std::string save_meta_players_json;
    mutable std::string last_save_io_error;
    uint64_t cached_map_checksum = 0;
    std::string debug_build_hash_override;

    // Compact MTU-safe delta tracking (Host-side only, zero per-tick cost in SP!)
    struct NetUnitKinematics {
        uint16_t x_q = 0, y_q = 0, tx_q = 0, ty_q = 0, hp_q = 0;
        int16_t vx_q = 0, vy_q = 0;
        uint8_t supply_org = 0, facing_q = 0, state_flags = 0, combat_weapon = 0;
    };
    struct PeerViewportAoI {
        float min_x = 0.0f, min_y = 0.0f, max_x = 0.0f, max_y = 0.0f;
        float zoom = 1.0f;
        bool valid = false;
        uint64_t updated_ms = 0;
    };
    struct PeerUnitEntry {
        NetUnitKinematics kin;
        uint64_t sent_ms = 0;
    };
    struct PeerUnitSyncState {
        std::unordered_map<uint64_t, PeerUnitEntry> last_sent;
        uint32_t bg_rr_cursor = 0;
    };
    struct ChunkedReliableRx {
        uint16_t total_chunks = 0;
        uint16_t received_chunks = 0;
        std::vector<std::vector<uint8_t>> parts;
    };
    std::unordered_map<int32_t, PeerViewportAoI> peer_viewports;
    std::unordered_map<int32_t, PeerUnitSyncState> peer_unit_sync;
    std::unordered_map<uint32_t, ChunkedReliableRx> net_chunked_rx;
    uint32_t net_next_chunked_msg_id = 1;
    std::unordered_map<uint64_t, uint64_t> net_known_unit_meta;
    std::unordered_map<uint64_t, NetUnitKinematics> net_last_unit_kin;
    std::unordered_map<int32_t, uint64_t> net_last_region_hash;
    std::unordered_map<int32_t, int64_t> net_last_region_pop;
    std::unordered_map<uint32_t, uint32_t> net_last_cell_sent; // cell_idx -> packed (own | flags<<16 | fallout<<24 | cap_q<<28)
    std::unordered_map<int32_t, uint64_t> net_last_country_hash;
    std::unordered_map<int32_t, uint64_t> net_last_country_diplo_hash;
    std::unordered_map<int32_t, uint64_t> net_last_country_tech_hash;
    std::unordered_map<int32_t, uint64_t> net_last_eco_hash;
    std::unordered_map<int32_t, std::array<int64_t, 64>> net_last_eco_core_stocks;
    std::unordered_map<int32_t, std::array<int64_t, 64>> net_last_eco_core_escrow;
    uint64_t net_last_geo_tables_hash = 0;
    uint64_t net_last_diplo_ledger_seq = 0;
    uint64_t net_last_market_hash = 0;
    uint64_t net_last_queues_hash = 0;
    uint64_t net_last_human_queues_hash = 0;
    uint64_t net_last_wars_alliances_hash = 0;
    uint64_t net_last_bases_hash = 0;
    uint64_t net_last_lassos_hash = 0;
    uint64_t net_last_routes_hash = 0;
    std::unordered_map<uint64_t, uint64_t> truce_until_tick; // packed(min(a,b), max(a,b)) -> sim_tick
    String last_train_error_msg;
    String last_diplo_error_msg;
    uint64_t net_last_geo_version = UINT64_MAX;
    uint64_t net_last_scanned_regions_ver = UINT64_MAX;
    int32_t net_last_geo_day = -1;
    uint32_t net_unit_rr_cursor = 0;
    uint64_t net_last_applied_unreliable_tick = 0;
    uint64_t net_last_snapshot_tick = 0;

    void feed_unit_vis_net_state(const UnitData &u, float real_vx, float real_vy, bool in_aoi);
    bool apply_reliable_subpacket_raw(const uint8_t *raw_ptr, size_t raw_size);

    // Opt-in zero-overhead internal tick profiler
    bool perf_profiling_enabled = false;
    struct PerfAccum {
        uint64_t ticks = 0;
        double sum_calendar_eco = 0.0, max_calendar_eco = 0.0;
        double sum_research_nukes = 0.0, max_research_nukes = 0.0;
        double sum_ai_brains = 0.0, max_ai_brains = 0.0;
        double sum_spawn_queue = 0.0, max_spawn_queue = 0.0;
        double sum_nav_flush = 0.0, max_nav_flush = 0.0;
        double sum_spatial_build = 0.0, max_spatial_build = 0.0;
        double sum_combat_fire = 0.0, max_combat_fire = 0.0;
        double sum_deaths_recovery = 0.0, max_deaths_recovery = 0.0;
        double sum_repath = 0.0, max_repath = 0.0;
        double sum_move_sep = 0.0, max_move_sep = 0.0;
        double sum_lasso_capture = 0.0, max_lasso_capture = 0.0;
        double sum_cap_fallout = 0.0, max_cap_fallout = 0.0;
        double sum_supply_neighbors = 0.0, max_supply_neighbors = 0.0;
        void reset() { *this = PerfAccum{}; }
        static inline void add(double &sum_v, double &max_v, double ms) {
            sum_v += ms;
            if (ms > max_v) max_v = ms;
        }
    } perf_acc;

    inline uint8_t get_cell_bunker(size_t idx) const { return cell_flags[idx] & 0x07u; }
    inline void set_cell_bunker(size_t idx, uint8_t lvl) {
        cell_flags[idx] = static_cast<uint8_t>((cell_flags[idx] & ~0x07u) | (lvl & 0x07u));
    }
    inline uint8_t get_cell_aa(size_t idx) const { return (cell_flags[idx] >> 3) & 0x07u; }
    inline void set_cell_aa(size_t idx, uint8_t lvl) {
        cell_flags[idx] = static_cast<uint8_t>((cell_flags[idx] & ~0x38u) | ((lvl & 0x07u) << 3));
    }
    inline bool is_cell_supplied(size_t idx) const { return (cell_flags[idx] & 0x40u) != 0; }
    inline void set_cell_supplied(size_t idx, bool val) {
        if (val) cell_flags[idx] |= 0x40u;
        else cell_flags[idx] &= static_cast<uint8_t>(~0x40u);
    }
    inline bool has_cell_fallout(size_t idx) const { return (cell_flags[idx] & 0x80u) != 0; }
    inline void set_cell_fallout(size_t idx, bool val) {
        if (val) cell_flags[idx] |= 0x80u;
        else cell_flags[idx] &= static_cast<uint8_t>(~0x80u);
    }

    inline void configure_chunk_grid() {
        if (grid_w >= 4800 && grid_h >= 2400) {
            chunk_cols = 12;
            chunk_rows = 6;
        } else {
            chunk_cols = 16;
            chunk_rows = 8;
        }
        chunk_count = chunk_cols * chunk_rows;
        const size_t words = static_cast<size_t>((chunk_count + 63) / 64);
        dirty_chunk_mask.assign(words, ~0ULL);
        dirty_region_chunk_mask.assign(words, ~0ULL);
    }
    inline int32_t chunk_x0(int32_t cx) const { return (cx * grid_w) / std::max(1, chunk_cols); }
    inline int32_t chunk_x1(int32_t cx) const { return ((cx + 1) * grid_w) / std::max(1, chunk_cols); }
    inline int32_t chunk_y0(int32_t cy) const { return (cy * grid_h) / std::max(1, chunk_rows); }
    inline int32_t chunk_y1(int32_t cy) const { return ((cy + 1) * grid_h) / std::max(1, chunk_rows); }
    inline float grid_scale_factor() const {
        if (grid_w <= 3840) return std::max(0.5f, static_cast<float>(grid_w) / 1536.0f);
        return 2.5f + static_cast<float>(grid_w - 3840) / 5485.0f;
    }

    // Unified Cylindrical World Math (X = seamless wrap around 0..grid_w, Y = pole clamp)
    inline float wrap_x(float x) const {
        if (grid_w <= 0) return 0.0f;
        const float w = static_cast<float>(grid_w);
        float r = std::fmod(x, w);
        if (r < 0.0f) r += w;
        if (r >= w) r -= w;
        return r;
    }
    inline int32_t wrap_ix(int32_t x) const {
        if (grid_w <= 0) return 0;
        int32_t r = x % grid_w;
        return (r < 0) ? (r + grid_w) : r;
    }
    inline float clamp_y(float y) const {
        return std::clamp(y, 1.0f, static_cast<float>(std::max(2, grid_h - 2)));
    }
    inline int32_t clamp_iy(int32_t y) const {
        return std::clamp(y, 0, std::max(0, grid_h - 1));
    }
    inline float wrap_dx(float from_x, float to_x) const {
        float dx = to_x - from_x;
        if (grid_w > 0) {
            const float w = static_cast<float>(grid_w);
            const float hw = w * 0.5f;
            if (dx > hw) dx -= w;
            else if (dx < -hw) dx += w;
        }
        return dx;
    }
    inline float wrap_dist_sq(float x0, float y0, float x1, float y1) const {
        const float dx = wrap_dx(x0, x1);
        const float dy = y1 - y0;
        return dx * dx + dy * dy;
    }
    inline float wrap_dist(float x0, float y0, float x1, float y1) const {
        return std::sqrt(wrap_dist_sq(x0, y0, x1, y1));
    }
    inline float wrap_lerp_x(float x0, float x1, float t) const {
        return wrap_x(x0 + wrap_dx(x0, x1) * t);
    }

    bool check_sandbox_auth(int32_t actor_cid, bool actor_is_host, std::string &err_out) const;
    uint64_t compute_sandbox_hash() const;
    void apply_sandbox_world_effects();

    inline CountryData *get_country_ptr(int32_t cid) const {
        return (cid > 0 && static_cast<size_t>(cid) < country_by_id.size()) ? country_by_id[static_cast<size_t>(cid)] : nullptr;
    }
    inline bool is_human_controlled(int32_t cid) const {
        if (cid <= 0) return false;
        if (cid == human_country_id) return true;
        const CountryData *cp = get_country_ptr(cid);
        return cp && !cp->is_ai;
    }
    inline uint64_t pack_country_pair(int32_t a, int32_t b) const {
        uint32_t lo = static_cast<uint32_t>(std::min(a, b));
        uint32_t hi = static_cast<uint32_t>(std::max(a, b));
        return (static_cast<uint64_t>(lo) << 32) | static_cast<uint64_t>(hi);
    }
    inline bool is_unit_hostile_to_country(const UnitData &u, int32_t target_cid) const {
        if (target_cid <= 0 || target_cid == u.country_id) return false;
        if (are_at_war(u.country_id, target_cid)) return true;
        if (u.expeditionary_host_id > 0 && target_cid != u.expeditionary_host_id &&
            !are_allies(u.country_id, target_cid) &&
            are_at_war(u.expeditionary_host_id, target_cid)) {
            return true;
        }
        return false;
    }
    inline bool is_unit_hostile_to_unit(const UnitData &a, const UnitData &b) const {
        if (a.country_id == b.country_id) return false;
        return is_unit_hostile_to_country(a, b.country_id) || is_unit_hostile_to_country(b, a.country_id);
    }
    inline bool is_unit_allied_with_unit(const UnitData &a, const UnitData &b) const {
        if (a.country_id == b.country_id) return true;
        if (are_allies(a.country_id, b.country_id)) return true;
        if (a.expeditionary_host_id > 0 && (b.country_id == a.expeditionary_host_id || are_allies(a.expeditionary_host_id, b.country_id))) return true;
        if (b.expeditionary_host_id > 0 && (a.country_id == b.expeditionary_host_id || are_allies(b.expeditionary_host_id, a.country_id))) return true;
        return false;
    }
    inline RegionData *get_region_ptr(int32_t rid) const {
        return (rid > 0 && static_cast<size_t>(rid) < region_by_id.size()) ? region_by_id[static_cast<size_t>(rid)] : nullptr;
    }
    inline uint8_t get_diplo_flags(int32_t a, int32_t b) const {
        if (a <= 0 || b <= 0 || a >= diplo_stride || b >= diplo_stride) return 0u;
        return diplo_matrix[static_cast<size_t>(a) * static_cast<size_t>(diplo_stride) + static_cast<size_t>(b)];
    }
    inline void set_cell_capture(uint32_t idx, uint16_t capturer, uint8_t prog) {
        if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = prog;
        active_captures[idx] = ActiveCapture{capturer, prog};
    }
    inline void clear_cell_capture(uint32_t idx) {
        if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
        active_captures.erase(idx);
    }
    inline void clear_all_captures() {
        std::fill(cell_capture_prog.begin(), cell_capture_prog.end(), 0u);
        active_captures.clear();
    }
    void rebuild_fast_indices();
    void rebuild_diplo_matrix();
    void rebuild_active_bases_cache();
    void rebuild_active_wars_dense();
    void refresh_capitulation_region_counts();
    static uint8_t unit_type_to_code(const std::string &type_id);

    void load_tech_and_unit_catalogs(const String &tech_json_path, const String &units_json_path);
    void load_real_armies_oob(const String &oob_json_path);
    void load_country_cosmetics(const String &cosmetics_json_path);
    void resolve_formables_for_loaded_world();
    void update_country_dynamic_cosmetics(int32_t cid, bool allow_flag_change = true);
    void apply_puppet_cosmetic_name(int32_t colony_id, int32_t overlord_id);
    void apply_union_cosmetic_name(int32_t winner_id, const std::string &absorbed_iso, const std::string &absorbed_name);
    double compute_country_eco_multipliers(const CountryData &c, const CountryEcoProfile &e, const CountryEcoAcc &a,
                                           double *out_mine_scale = nullptr, double *out_farm_eff = nullptr,
                                           double *out_power_eff = nullptr, double *out_goods_ok = nullptr) const;
    void step_peacetime_monthly_ai(CountryData &c);
    void calibrate_starting_farms();
    void recompute_country_aggregates();
    void recompute_supply_encirclements();
    void rebuild_country_neighbors();
    void init_country_cell_counts();
    void mark_cell_visual_dirty_only(int32_t x, int32_t y);
    void mark_cell_dirty_local_only(uint32_t idx, bool region_changed = false);
    void mark_cell_dirty(uint32_t idx, bool region_changed = false);
    void mark_all_chunks_dirty(bool include_regions = false);
    void mark_country_label_dirty(int32_t cid);
    void mark_all_country_labels_dirty();
    void recompute_dirty_country_labels(bool force_now = true);
    void verify_country_labels_after_load();
    void enqueue_net_territory_op(NetTerritoryOp op);
    void apply_net_territory_op_local(const NetTerritoryOp &op);
    uint64_t compute_wars_alliances_sync_hash() const;
    void push_event(const std::string &cat, const std::string &msg, float x = 0.0f, float y = 0.0f,
                    int32_t actor = 0, int32_t target = 0, float fx = 0.0f, float fy = 0.0f, bool flag = false);

    bool are_at_war(int32_t a, int32_t b) const;
    bool are_allies(int32_t a, int32_t b) const;
    bool share_union_currency(int32_t a, int32_t b, std::string *out_code = nullptr) const;
    uint8_t get_unit_attack_mode(const UnitData &u) const;
    bool has_military_access(int32_t a, int32_t b) const;
    bool are_neighbors(int32_t a, int32_t b) const;
    static NavClass get_unit_nav_class(const std::string &type_id);
    void rebuild_nav_grid_full();
    void update_nav_cell(int32_t nx, int32_t ny);
    void mark_nav_cell_dirty_pixel(int32_t px, int32_t py);
    void mark_nav_rect_dirty_pixels(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
    void flush_nav_grid_updates();
    void invalidate_nav_diplomacy();
    bool is_land_cell_steppable(int32_t country_id, int32_t x, int32_t y) const;
    bool is_land_cell_steppable_for_unit(const UnitData &u, int32_t x, int32_t y) const;
    bool is_land_cell_steppable_ex(int32_t country_id, NavClass cls, int32_t x, int32_t y, int32_t allow_base_id = 0) const;
    bool is_water_cell(int32_t x, int32_t y) const;
    bool is_strict_land_cell(int32_t x, int32_t y) const;
    Vector2 find_strict_country_land_cell(int32_t country_id, float prefer_x, float prefer_y,
                                          bool allow_friendly = true, bool allow_any_land_fallback = true) const;
    void init_ai_doctrines_from_seed();
    double compute_bloc_effective_power(int32_t target_cid, int32_t exclude_cid = 0) const;
    bool has_overland_border_contact(int32_t a, int32_t b, float *out_mtn_frac = nullptr) const;
    bool has_wide_water_between(float x0, float y0, float x1, float y1, int32_t min_water_px = 2) const;
    int32_t count_local_land_cells(int32_t cx, int32_t cy, int32_t radius) const;
    void refresh_country_daily_income_preview(int32_t cid);
    bool execute_diplomacy_action_authorized(int32_t actor_id, int32_t target_id, const std::string &act, const std::string &extra_s, bool consent_granted);
    bool has_clear_water_los(float x0, float y0, float x1, float y1) const;
    Vector2 find_nearest_water_cell(float tx, float ty, float max_radius) const;
    Vector2 find_country_naval_water_spawn(int32_t country_id, float prefer_x, float prefer_y) const;
    Vector2 find_nearest_coastal_land_cell(int32_t country_id, float tx, float ty, float max_radius, bool allow_enemy_war = true) const;
    LandPathResult compute_naval_path_ex(float sx, float sy, float tx, float ty, int32_t max_expansions = 22000) const;
    void smooth_naval_waypoints_los(float sx, float sy, const std::vector<Vector2> &raw, std::vector<Vector2> &out) const;
    static uint8_t fallout_ticks_to_level(uint16_t ticks);
    void eval_missile_trajectory(const ActiveMissile &m, float t, float &out_x, float &out_y, float &out_alt, float &out_ang, uint8_t &out_phase) const;
    void detonate_nuke_missile(const ActiveMissile &m);
    void step_nuclear_missiles();
    void step_maritime_trade_and_naval();
    void step_aviation_missions();
    Vector2 find_nearest_airbase_point(int32_t country_id, float x, float y) const;
    int32_t count_ship_cargo(uint64_t ship_id) const;
    void destroy_embarked_cargo_on_ship(uint64_t ship_id, int32_t killer_cid);
    void recompute_fallout_levels_from_map();
    bool has_clear_land_los(int32_t country_id, NavClass cls, float x0, float y0, float x1, float y1,
                            bool avoid_high_cost = false, int32_t allow_base_id = 0) const;
    bool nav_cell_eval(int32_t country_id, NavClass cls, int32_t nx, int32_t ny,
                       float &out_cost, Vector2 &out_anchor, int32_t allow_base_id = 0) const;
    bool nav_edge_passable(int32_t country_id, NavClass cls, int32_t ax, int32_t ay, const Vector2 &wa,
                           int32_t bx, int32_t by, const Vector2 &wb, int32_t allow_base_id = 0) const;
    void smooth_waypoints_los(int32_t country_id, NavClass cls, float sx, float sy,
                              const std::vector<Vector2> &raw, std::vector<Vector2> &out,
                              int32_t allow_base_id = 0) const;
    Vector2 clamp_move_to_allowed_border(int32_t country_id, float sx, float sy, float tx, float ty, int32_t *out_blocked_cid = nullptr) const;
    Vector2 find_nearest_allowed_land_cell(int32_t country_id, float tx, float ty, float max_radius) const;
    LandPathResult compute_land_path_ex(int32_t country_id, NavClass cls, float sx, float sy, float tx, float ty,
                                        int32_t max_expansions = 24000, int32_t allow_base_id = 0) const;
    std::vector<Vector2> compute_land_path(int32_t country_id, float sx, float sy, float tx, float ty) const;
    std::vector<Vector2> generate_compact_arrival_slots(int32_t country_id, NavClass cls,
                                                        float anchor_x, float anchor_y, size_t count) const;
    void assign_unit_nav_path(UnitData &u, const std::vector<Vector2> &wps, float tx, float ty,
                              float gx, float gy);
    void prune_abandoned_human_lassos(int32_t country_id);
    bool sanitize_lasso_polygon(const PackedVector2Array &raw, bool arrow_mode,
                                std::vector<float> &out_x, std::vector<float> &out_y,
                                float &min_x, float &max_x, float &min_y, float &max_y) const;
    bool compute_war_theater_reachability(int32_t country_id, const std::vector<Vector2> &seed_pts,
                                          int32_t min_gx, int32_t max_gx, int32_t min_gy, int32_t max_gy,
                                          uint32_t &out_stamp, int32_t max_wave = 24000) const;
    bool compute_war_theater_reachability_for_targets(int32_t country_id, const std::vector<Vector2> &seed_pts,
                                                      const std::vector<uint32_t> &target_cells,
                                                      uint32_t &out_reach_stamp,
                                                      std::vector<uint8_t> *out_seed_reachable = nullptr,
                                                      bool compute_depth = true) const;
    bool find_tactical_engage_spot(const UnitData &u, float ex, float ey, float ideal_dist,
                                   int8_t flank_bias, Vector2 &out_spot) const;
    bool find_artillery_retreat_spot(const UnitData &u, float tx, float ty, Vector2 &out_spot) const;
    void step_wartime_ai_country(CountryData &c, size_t csz);
    std::string detect_charter_type(const std::string &name) const;
    int32_t find_or_create_war_record(int32_t attacker_id, int32_t defender_id, const std::string &war_goal,
                                      const std::string &atk_reason, const std::string &def_reason, int32_t preferred_war_id = 0);
    void record_war_casualties(int32_t victim_cid, int32_t attacker_cid, int64_t mp_lost, int32_t eq_lost, bool div_destroyed);
    void record_war_city_capture(int32_t capturer_cid, int32_t victim_cid, int32_t region_id);
    double compute_country_capitulation_pct(int32_t cid) const;
    void step_capitulations();
    void restore_war_borders_between(int32_t a, int32_t b);
    void relocate_stranded_units_after_border_change(int32_t a, int32_t b);
    void ensure_country_capital_valid(int32_t cid);
    void trigger_nato_non_member_response(int32_t aggressor_id, int32_t victim_id);
    void step_international_orgs_daily();
    void step_military_bases_daily();
    int32_t count_base_garrison(int32_t base_id) const;
    void init_unit_combat_stats(UnitData &u) const;
    Vector2 find_free_spawn_cell_spiral(int32_t country_id, int32_t domain, float gate_x, float gate_y, float min_sep_cells = 2.1f) const;
    Vector2 find_free_spawn_cell_in_region(int32_t country_id, int32_t domain, int32_t region_id,
                                           float gate_x, float gate_y, float min_sep_cells = 2.1f,
                                           bool *out_used_fallback = nullptr, int32_t *out_fallback_rid = nullptr) const;
    int32_t compute_country_econ_supply_cap(const CountryData &c, int64_t core_pop) const;
    uint64_t enqueue_spawn_release(int32_t country_id, int32_t spawn_source_id, const std::string &unit_type,
                                   const std::string &variant_name, bool into_garrison = false, bool surrogate = false);
    void step_spawn_release_queue();
    uint64_t spawn_unit_at_point(int32_t country_id, const UnitTypeDef &def, float sx, float sy,
                                 const std::string &variant_name, int32_t into_base_id = 0, bool surrogate = false);
    bool is_great_power(const CountryData &c) const;
    double get_relations_internal(int32_t a, int32_t b) const;
    void adjust_relations_internal(int32_t a, int32_t b, double delta);
    bool has_tech(const CountryData &c, const std::string &tech_id) const;
    double get_tech_bonus(const CountryData &c, const std::string &effect_key) const;
    double compute_country_research_speed(const CountryData &c) const;
    double get_difficulty_ai_mult() const;
    double get_difficulty_player_mult() const;
    int64_t compute_active_army_personnel(int32_t country_id) const;
    int32_t count_country_units(int32_t country_id) const;
    int32_t compute_country_mil_factories(int32_t country_id) const;
    int32_t compute_country_supply_limit(int32_t country_id) const;
    double compute_country_army_upkeep(int32_t country_id, double *out_oil_need = nullptr) const;
    uint64_t spawn_unit_now(int32_t country_id, const UnitTypeDef &def, const RegionData &spawn_r, const std::string &variant_name, bool surrogate = false);
    double compute_country_military_power(int32_t country_id) const;
    bool is_border_cell_adjacent_to(uint32_t idx, int32_t country_id) const;
    void declare_war_internal(int32_t a, int32_t b, bool call_allies, const std::string &war_goal = "conquest",
                              const std::string &a_reason = "", const std::string &b_reason = "", int32_t preferred_war_id = 0);
    void end_war_internal(int32_t a, int32_t b);
    void spawn_starting_forces();
    void apply_finished_building(CountryData &c, RegionData &r, const std::string &bt, int32_t count);

    void step_calendar();
    void load_elevation_lut_from_relief(const String &relief_png_path);
    void build_weather_static_climate();
    void init_weather_for_world();
    void step_weather_grid();
    void step_war_goals_daily();
    void step_reparations_daily();
    void migrate_legacy_war_goals();
    uint64_t weather_next_u64();
    float weather_rand01();
    float compute_latitude_deg(float y) const;
    int32_t compute_day_of_year() const;
    SeasonType compute_season_at_lat(float lat_deg, int32_t month, int32_t day) const;
    DayPhase compute_day_phase_at(float x, float y, float *out_local_hour = nullptr, float *out_daylight = nullptr) const;
    float sample_elevation_01(float x, float y) const;
    const WeatherCell &get_weather_cell_at(float x, float y, int32_t *out_wx = nullptr, int32_t *out_wy = nullptr) const;
    CombatEnvModifiers compute_combat_env_modifiers(float x, float y, int32_t domain, bool is_armor, bool is_artillery,
                                                    uint8_t attack_mode, bool is_attacker, float supply_pct = 100.0f) const;
    Dictionary env_modifiers_to_dict(const CombatEnvModifiers &m) const;
    WarRecord *find_war_between(int32_t a, int32_t b);
    const WarRecord *find_war_between(int32_t a, int32_t b) const;
    std::string format_war_goal_short_ru(const WarGoalData &g) const;
    bool check_war_goal_held_by_attacker(const WarGoalData &g) const;
    double compute_effective_warscore_against(int32_t winner_id, int32_t loser_id, const WarRecord **out_war = nullptr) const;
    void sanitize_war_goal_targets(WarRecord &wr);
    void step_economy_and_demographics();
    void step_construction_queue();
    void step_unit_production_queue();
    void step_research_and_nukes();
    void step_ai_brains();
    void step_units_and_combat();
    void step_lasso_capture();
    void step_fallout_and_colonies();

    // Geo-Economy, Market, Banking, Sanctions, Relation Analyzer & Aid internal helpers
    CountryEcoProfile *get_eco_ptr(int32_t cid);
    const CountryEcoProfile *get_eco_ptr(int32_t cid) const;
    void ensure_eco_capacity(size_t sz);
    void sync_country_legacy_from_eco(int32_t cid);
    void sync_all_legacy_from_eco();
    void sync_eco_from_country_legacy_delta(int32_t cid);
    bool ledger_add_money(int32_t cid, int64_t cents);
    bool ledger_consume_money(int32_t cid, int64_t cents);
    bool ledger_transfer_money(int32_t from_cid, int32_t to_cid, int64_t cents);
    bool ledger_add_commodity(int32_t cid, uint16_t comm_id, int64_t qty);
    bool ledger_consume_commodity(int32_t cid, uint16_t comm_id, int64_t qty);
    bool ledger_transfer_commodity(int32_t from_cid, int32_t to_cid, uint16_t comm_id, int64_t qty);
    void merge_annexed_country_economy(int32_t winner_id, int32_t loser_id, bool full_transfer);
    void init_eco_for_custom_country(int32_t cid);
    void init_geo_economy_for_world(bool is_migration = false);
    void step_economy_day_prepare();
    void step_economy_country_slice(int32_t slice_idx, int32_t num_slices);
    void step_trade_and_banking_daily();
    void step_world_market_prices_daily();
    void step_geo_economic_ai_slice();
    void step_diplomacy_and_aid_daily();
    bool has_sanction_flag(int32_t issuer_id, int32_t target_id, uint32_t flag) const;
    bool is_commodity_embargoed(int32_t seller_id, int32_t buyer_id, uint16_t comm_id) const;
    bool can_use_clearing(int32_t a_id, int32_t b_id, int32_t net_id) const;
    bool find_overland_transit_path(int32_t seller_id, int32_t buyer_id,
                                    std::vector<int32_t> &out_transit,
                                    std::vector<Vector2> &out_waypoints) const;
    void on_trade_ship_destroyed_cargo_loss(uint64_t ship_id, int32_t killer_cid);
    void trigger_capital_flight_from_hub(int32_t custodian_id, int32_t severity);
    int64_t get_country_gold_foreign(int32_t cid) const;
    int64_t get_country_gold_frozen(int32_t cid) const;
    int64_t get_country_gold_in_funds(int32_t cid) const;
    int64_t get_country_cash_foreign(int32_t cid) const;
    int64_t get_country_cash_frozen(int32_t cid) const;
    bool try_acquire_unit_rare_inputs(int32_t cid, const std::string &unit_type,
                                      bool &out_surrogate, int64_t &out_extra_cost_cents);
    void record_diplomatic_action(int32_t actor_id, int32_t target_id, DiploActionType atype,
                                  int32_t magnitude = 100, uint32_t context_flags = 0);
    int32_t compute_analyzer_relation_bonus_tenths(int32_t a, int32_t b) const;
    void recall_expeditionary_for_war_end(int32_t a, int32_t b);
    void evaluate_ai_aid_requests_and_offers(int32_t cid);
    void serialize_geo_economy_v10(std::vector<uint8_t> &out_buf) const;
    bool deserialize_geo_economy_v10(const uint8_t *data, size_t size, size_t &pos);
    void serialize_geo_network_delta(std::vector<uint8_t> &out_buf);
    void apply_geo_network_delta(const uint8_t *data, size_t size, size_t &pos);

    void paint_bunker_or_aa_in_region(int32_t region_id, bool is_aa, uint8_t new_level);
    int32_t submit_lasso_internal(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                  bool allow_auto_war, const PackedInt64Array &preferred_units = PackedInt64Array(),
                                  int32_t attack_mode_override = -1);
    void rebuild_region_cell_counts();

protected:
    static void _bind_methods();

public:
    PixelWarSim();
    ~PixelWarSim() override;

    bool is_initialized() const { return initialized; }
    void set_human_country(int32_t cid);
    void set_human_countries(const PackedInt32Array &cids);
    void set_country_co_op_members(int32_t country_id, int32_t owner_peer, const PackedInt32Array &member_peers);
    bool is_peer_authorized_for_country(int32_t country_id, int32_t peer_id) const;
    void set_random_seed(int32_t seed);
    int32_t generate_entropy_seed() const;
    void set_dynamic_world_mode(bool enabled);
    bool is_dynamic_world_mode() const { return dynamic_world_mode; }
    Dictionary get_ai_doctrine_info(int32_t country_id) const;
    int32_t sanitize_land_units_off_water();
    int32_t count_land_units_on_water() const;
    int32_t get_terrain_at_cell(int32_t x, int32_t y) const;
    int32_t get_human_country() const { return human_country_id; }
    void set_difficulty(int32_t diff);

    bool load_baked_world(const String &ownership_png_path, const String &regions_png_path,
                          const String &terrain_png_path, const String &metadata_json_path,
                          const String &tech_json_path, const String &units_json_path, int32_t diff);
    bool generate_procedural_world(int32_t seed, int32_t width, int32_t height, int32_t num_countries,
                                   const String &tech_json_path, const String &units_json_path, int32_t diff);

    // Custom Map / Country Editor
    int32_t create_custom_country(const Dictionary &passport_dict);
    int32_t create_custom_region(int32_t country_id, const String &region_name, const String &city_name,
                                 float cx, float cy, bool is_capital);
    void editor_paint_territory(int32_t country_id, int32_t region_id, float cx, float cy,
                                float radius, int32_t terrain_override);
    void editor_carve_lasso_country(int32_t country_id, int32_t region_id, const PackedVector2Array &polygon);
    void editor_rename_region_and_city(int32_t region_id, const String &region_name,
                                       const String &city_name, bool set_capital, float cap_x, float cap_y);
    void cmd_update_country_passport(int32_t country_id, const Dictionary &passport);
    Dictionary cmd_move_capital(int32_t country_id, int32_t target_region_id);
    Array get_available_formables(int32_t country_id) const;
    Dictionary cmd_proclaim_formable(int32_t country_id, const String &formable_id);
    int64_t get_flag_atlas_version() const { return static_cast<int64_t>(flag_atlas_version); }
    int64_t get_label_layout_version() const { return static_cast<int64_t>(label_layout_version); }
    Array get_country_labels_compact() const;
    Dictionary get_building_preview_info(int32_t country_id, int32_t region_id) const;
    Dictionary get_country_oob_stats(int32_t country_id) const;

    // Simulation Step & Authoritative Commands
    void step_tick();
    int64_t get_sim_tick() const { return sim_tick; }
    void set_perf_profiling(bool enabled);
    Dictionary get_perf_breakdown() const;
    bool cmd_build_in_region(int32_t country_id, int32_t region_id, const String &building_type, int32_t count);
    bool cmd_build_in_region_by(int32_t country_id, int32_t region_id, const String &building_type, int32_t count, const String &by_nick);
    Array get_construction_queue(int32_t country_id) const;
    Array get_unit_production_queue(int32_t country_id) const;
    bool cmd_start_research(int32_t country_id, const String &tech_id);
    bool cmd_start_research_by(int32_t country_id, const String &tech_id, const String &by_nick);
    bool cmd_queue_research(int32_t country_id, const String &tech_id, const String &by_nick);
    bool cmd_dequeue_research(int32_t country_id, const String &tech_id);
    bool cmd_cancel_research(int32_t country_id);
    int64_t cmd_train_unit(int32_t country_id, const String &unit_type, int32_t region_id, const String &variant_name);
    Dictionary cmd_train_unit_ex(int32_t country_id, const String &unit_type, int32_t region_id, const String &variant_name);
    Dictionary cmd_train_unit_batch(int32_t country_id, const String &unit_type, int32_t region_id, const String &variant_name, int32_t count);
    int64_t find_nearest_transport_for_units(int32_t country_id, const PackedInt64Array &unit_ids) const;
    PackedInt64Array find_nearby_land_units_for_ship(int32_t country_id, int64_t ship_id, int32_t max_count) const;
    String get_last_train_error() const { return last_train_error_msg; }
    int32_t cmd_submit_lasso_order(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode);
    int32_t cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                       const PackedInt64Array &unit_ids);
    int32_t cmd_submit_lasso_for_units_ex(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                          const PackedInt64Array &unit_ids, int32_t attack_mode);
    bool cmd_set_attack_mode(int32_t country_id, int32_t mode);
    int32_t get_country_attack_mode(int32_t country_id) const;
    Dictionary get_lasso_preview_info(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode);
    void cmd_clear_lasso_orders(int32_t country_id);
    bool can_land_unit_enter_country(int32_t unit_cid, int32_t territory_cid) const;
    bool cmd_move_unit(int32_t country_id, int64_t unit_id, float tx, float ty);
    int32_t cmd_move_units_group(int32_t country_id, const PackedInt64Array &unit_ids, float tx, float ty);
    int32_t cmd_stop_units(int32_t country_id, const PackedInt64Array &unit_ids);
    bool cmd_launch_nuke(int32_t country_id, float tx, float ty, bool strategic);
    Dictionary get_nuke_launch_preview(int32_t country_id, float tx, float ty, bool strategic) const;
    Array get_active_missiles_snapshot() const;
    Array get_fallout_zones_snapshot() const;
    int32_t get_cell_fallout_level(int32_t x, int32_t y) const;

    bool cmd_set_air_mission(int32_t country_id, const PackedInt64Array &unit_ids, int32_t mission, float tx, float ty);
    int32_t cmd_embark_units(int32_t country_id, const PackedInt64Array &unit_ids, int64_t ship_id);
    bool cmd_disembark_ship(int32_t country_id, int64_t ship_id, float tx, float ty);
    int32_t cmd_naval_escort(int32_t country_id, const PackedInt64Array &ship_ids, int64_t target_ship_id);
    int32_t cmd_naval_blockade(int32_t country_id, const PackedInt64Array &ship_ids, float tx, float ty);
    int32_t cmd_create_trade_route(int32_t country_id, int64_t ship_id, int32_t port_a_rid, int32_t port_b_rid);
    bool cmd_cancel_trade_route(int32_t country_id, int32_t route_id);
    Array get_maritime_trade_routes(int32_t country_id = 0) const;

    // Realistic Diplomacy Evaluation & Execution
    double get_relations(int32_t a, int32_t b) const;
    Dictionary evaluate_diplomacy_proposal(int32_t actor_id, int32_t target_id, const String &proposal_type) const;
    bool cmd_diplomacy_action(int32_t actor_id, int32_t target_id, const String &action_type, const String &extra);
    Dictionary cmd_diplomacy_action_ex(int32_t actor_id, int32_t target_id, const String &action_type, const String &extra);
    Dictionary cmd_join_ally_war(int32_t actor_id, int32_t ally_id, int32_t enemy_id = 0);
    Dictionary cmd_kick_alliance_member(int32_t actor_id, int32_t alliance_id, int32_t target_cid);
    Dictionary cmd_leave_alliance(int32_t actor_id, int32_t alliance_id = 0);
    Dictionary cmd_respond_diplo_proposal(int32_t responder_id, int32_t prop_id, bool accept);
    Dictionary get_pending_diplo_proposals(int32_t country_id) const;
    Dictionary cmd_send_expeditionary_corps(int32_t sender_id, int32_t ally_id, const PackedInt64Array &unit_ids, int32_t count);
    Dictionary cmd_send_ally_subsidy(int32_t sender_id, int32_t ally_id, int64_t money_cents, int32_t steel_units, int32_t fuel_units, const String &equip_unit_type);
    int32_t count_expeditionary_units(int32_t owner_id, int32_t host_id) const;
    bool is_country_human_controlled(int32_t cid) const { return is_human_controlled(cid); }
    int32_t cmd_create_alliance(int32_t leader_id, const String &name, const String &emblem, const String &color_hex);
    Dictionary cmd_create_union(int32_t leader_id, const Dictionary &cfg);
    Dictionary cmd_update_union(int32_t actor_id, int32_t alliance_id, const Dictionary &cfg);
    Dictionary cmd_transfer_union_leadership(int32_t actor_id, int32_t alliance_id, int32_t new_leader_id);
    Dictionary cmd_dissolve_union(int32_t actor_id, int32_t alliance_id);
    bool cmd_set_government_and_laws(int32_t country_id, const String &gov, int32_t conscription_law, int32_t tax_law);
    bool cmd_create_unit_variant(int32_t country_id, const String &base_type, const String &name,
                                 float atk_mult, float def_mult, float spd_mult);
    bool cmd_suppress_colony(int32_t overlord_id, int32_t colony_id);

    // Selective Population Mobilization
    Dictionary get_mobilization_preview(int32_t country_id, int64_t delta_count) const;
    bool cmd_mobilize_citizens(int32_t country_id, int64_t count);
    bool cmd_demobilize_citizens(int32_t country_id, int64_t count);

    // Fast GPU Chunked & Full Texture Exports
    Vector2i get_grid_size() const { return Vector2i(grid_w, grid_h); }
    Vector2i get_chunk_grid() const { return Vector2i(chunk_cols, chunk_rows); }
    Rect2i get_chunk_rect(int32_t cx, int32_t cy) const;
    PackedInt32Array pop_dirty_chunks();
    PackedInt32Array pop_dirty_region_chunks();
    PackedByteArray get_ownership_chunk_rgba8(int32_t cx, int32_t cy) const;
    PackedByteArray get_regions_chunk_rg8(int32_t cx, int32_t cy) const;

    PackedByteArray get_ownership_rgba8() const;
    PackedByteArray get_regions_rgba8() const;
    PackedByteArray get_regions_rg8() const;
    PackedByteArray get_country_palette_rgba8() const;
    PackedFloat32Array get_country_flag_bounds_rgba32f() const;
    bool consume_map_dirty();
    bool consume_regions_dirty();
    bool consume_palette_dirty();

    int32_t get_country_at_cell(int32_t x, int32_t y) const;
    int32_t get_region_at_cell(int32_t x, int32_t y) const;
    Dictionary get_world_summary() const;
    Dictionary get_country_info(int32_t country_id) const;
    Array get_all_countries_summary() const;
    Array get_country_regions(int32_t country_id) const;
    Array get_all_regions_map_markers() const;
    Dictionary get_region_info(int32_t region_id) const;
    Array get_tech_tree_for_country(int32_t country_id) const;
    Array get_unit_catalog_for_country(int32_t country_id) const;
    Array get_alliances_list() const;
    Array get_units_snapshot() const;
    Array get_active_battles() const;
    Array get_active_lasso_orders() const;
    Array pop_recent_events();
    Array pop_recent_events_for_player(int32_t player_cid);
    Dictionary pop_combat_vfx_events();
    Array get_spawn_queue_badges(int32_t country_id = 0) const;

    // High-Speed ptrcall Bridge & Direct C++ RenderingServer Batched Tactical Renderer
    Dictionary get_hud_fast_snapshot(int32_t country_id) const;
    Dictionary get_country_hover_info(int32_t cid, int32_t rid) const;
    bool is_country_ally_with_player(int32_t cid) const;
    PackedVector2Array get_region_coords_by_ids(const PackedInt32Array &region_ids) const;
    PackedInt64Array get_regions_and_bases_version() const;
    Vector2 get_closest_battle_to(const Vector2 &world_pos, float map_scale) const;
    Array get_player_lasso_orders(int32_t country_id) const;
    PackedInt64Array filter_alive_open_units(const PackedInt64Array &unit_ids) const;
    Array get_units_by_ids(const PackedInt64Array &unit_ids) const;
    PackedInt64Array select_units_in_rect(int32_t player_cid, const Rect2 &world_rect, float map_scale) const;
    Dictionary pick_tactical_entity_at(const Vector2 &world_pos, float zoom, int32_t player_cid, bool rmb_base_only) const;
    void render_init_atlases(const RID &sprite_atlas_rid, const PackedVector2Array &sprite_uv_min,
                             const PackedVector2Array &sprite_uv_max, const RID &flag_atlas_rid,
                             const PackedInt32Array &flag_cids, const PackedVector2Array &flag_uv_min,
                             const PackedVector2Array &flag_uv_max, const Ref<Font> &font);
    void render_reset_visuals();
    void render_set_sea_quality(int32_t q);
    int32_t render_get_sea_quality() const { return render_sea_quality; }
    void render_set_day_night_visual(bool enabled, float visual_hour);
    // Weather, Seasons, Time-of-Day & Combat Environment Modifiers API (C++20)
    int64_t get_weather_version() const { return static_cast<int64_t>(weather_visual_version); }
    Vector2i get_weather_grid_size() const { return Vector2i(WEATHER_W, WEATHER_H); }
    PackedByteArray get_weather_grid_rgba8() const;
    PackedByteArray get_weather_climate_rgba8() const;
    Dictionary get_world_time_info() const;
    int32_t get_world_hour() const { return static_cast<int32_t>(world_hour); }
    Dictionary get_weather_at_cell(float x, float y) const;
    Dictionary get_env_modifiers_at_cell(float x, float y, int32_t domain = 0, bool is_armor = false,
                                         bool is_artillery = false, int32_t attack_mode = 1, bool is_attacker = true,
                                         float supply_pct = 100.0f) const;
    Dictionary get_unit_env_modifiers(int64_t unit_id) const;
    Dictionary get_weather_net_telemetry() const;
    bool cmd_sandbox_set_weather_area(float cx, float cy, float radius_cells, int32_t weather_type,
                                      float temp_c, float wind_x_ms, float wind_y_ms, float snow_01, float mud_01,
                                      int32_t set_month = -1, int32_t set_day = -1, int32_t set_world_hour = -1);

    // Structured War Goals API (5 WarGoalTypes, validation, candidates & progress)
    Array get_war_goal_candidate_regions(int32_t actor_id, int32_t target_id, int32_t goal_type) const;
    Dictionary validate_war_goal(int32_t actor_id, int32_t target_id, int32_t goal_type,
                                 const PackedInt32Array &target_region_ids, int32_t beneficiary_id = 0) const;
    Dictionary cmd_declare_war_with_goal(int32_t actor_id, int32_t target_id, int32_t goal_type,
                                         const PackedInt32Array &target_region_ids, int32_t beneficiary_id = 0);
    Dictionary get_war_goal_info(int32_t war_id) const;
    Array get_active_reparations_snapshot(int32_t country_id = 0) const;
    PackedFloat32Array render_step_and_draw_tactical(const RID &canvas_item, float delta, float time_sec,
                                                     const Rect2 &cam_rect, float zoom, float map_scale,
                                                     int32_t player_cid, const Vector2 &mouse_world,
                                                     const PackedInt64Array &selected_unit_ids, bool force_redraw);

    // War Analyzer, Peace Treaties, Territory Deals, International Orgs (UN / NATO / CSTO) & Military Bases
    Array get_wars_analyzer_data() const;
    Array get_pending_peace_conferences(int32_t country_id) const;
    Dictionary get_peace_conference_preview(int32_t winner_id, int32_t loser_id) const;
    Dictionary cmd_sign_peace_treaty(int32_t actor_id, int32_t target_id, const String &treaty_type);
    Dictionary get_territory_deal_assets(int32_t country_id, int32_t partner_id) const;
    Dictionary preview_deal_lasso_polygon(int32_t proposer_cid, int32_t partner_cid,
                                          const PackedVector2Array &polygon, const String &mode) const;
    Dictionary evaluate_territory_deal(const Dictionary &deal) const;
    Dictionary cmd_execute_territory_deal(const Dictionary &deal, bool force_accept = false);
    Dictionary get_un_and_charters_info(int32_t country_id) const;
    Dictionary cmd_un_propose_resolution(int32_t actor_id, const String &res_type, int32_t target_cid, int32_t secondary_cid);
    Dictionary cmd_alliance_charter_action(int32_t actor_id, const String &action_type);

    int32_t cmd_build_military_base(int32_t country_id, float x, float y);
    int32_t cmd_build_military_base_by(int32_t country_id, float x, float y, const String &by_nick);
    bool cmd_upgrade_military_base(int32_t country_id, int32_t base_id);
    int32_t cmd_garrison_units_to_base(int32_t country_id, const PackedInt64Array &unit_ids, int32_t base_id);
    int32_t cmd_deploy_units_from_base(int32_t country_id, int32_t base_id, const PackedInt64Array &unit_ids, float deploy_tx, float deploy_ty);
    Array get_military_bases_snapshot() const;
    Dictionary get_military_base_info(int32_t base_id) const;

    // Multiplayer Delta Sync & Compressed .pwsave Binary Save/Load
    PackedByteArray pop_network_delta();
    void apply_network_delta(const PackedByteArray &bytes);
    PackedByteArray serialize_world_bytes() const;
    PackedByteArray serialize_world_bytes_with_players(const std::string *players_json_override) const;
    bool serialize_world_raw_bytes_with_players(const std::string *players_json_override, std::vector<uint8_t> &out_raw) const;
    bool serialize_world_header_and_tail_with_players(const std::string *players_json_override,
                                                      std::vector<uint8_t> &out_header,
                                                      std::vector<uint8_t> &out_tail) const;
    bool deserialize_world_bytes(const PackedByteArray &compressed);
    bool deserialize_world_bytes_internal(const PackedByteArray &compressed, bool allow_rollback);
    PackedByteArray serialize_net_snapshot_bytes(bool allow_omit_static_geo = true) const;
    bool deserialize_net_snapshot_bytes(const PackedByteArray &compressed,
                                        const String &regions_png_path = String("res://data/world_map/regions.png"),
                                        const String &terrain_png_path = String("res://data/world_map/terrain.png"));
    Dictionary get_last_snapshot_metrics() const;
    bool save_world_to_file(const String &path) const;
    bool save_world_to_file_ex(const String &path, const Dictionary &meta_dict) const;
    bool save_world_to_file_async(const String &path, const Dictionary &meta_dict) const;
    void prewarm_async_save_buffer() const;
    Dictionary poll_async_save_result() const;
    bool is_async_save_busy() const;
    void wait_for_async_saves() const;
    bool load_world_from_file(const String &path);
    Dictionary inspect_save_file(const String &path, bool verify_crc = true) const;
    String get_last_save_error() const { return String::utf8(last_save_io_error.c_str()); }
    Dictionary validate_save_slot_name(const String &raw) const;
    String sanitize_save_slot_name(const String &raw) const;
    bool atomic_rename_file(const String &src_path, const String &dst_path) const;
    bool is_custom_map() const { return is_custom_map_world; }
    void set_is_custom_map(bool v) { is_custom_map_world = v; }
    void set_save_meta_players_json(const String &j) { save_meta_players_json = j.utf8().get_data(); }
    String get_save_meta_players_json() const { return String::utf8(save_meta_players_json.c_str()); }

    // VPN-Optimized MTU-Safe Split Sync, Viewport AoI, Interpolation & Subsystem Hashes (C++20)
    int32_t get_protocol_version() const;
    String get_core_build_hash() const;
    void set_debug_build_hash_override(const String &override_hash);
    int64_t get_map_checksum() const;
    int64_t compute_baked_map_checksum(const String &regions_png_path, const String &terrain_png_path) const;
    int32_t get_random_seed() const { return active_random_seed; }
    void recompute_map_checksum();
    void reset_network_delta_trackers();
    void set_peer_viewport(int32_t peer_id, float min_x, float min_y, float max_x, float max_y, float zoom);
    void clear_peer_sync_state(int32_t peer_id);
    void clear_net_ephemeral_events();
    Array pop_reliable_sync_packets(bool force_geo_if_dirty = false);
    Array pop_reliable_sync_packets_ex(bool force_geo_if_dirty = false, bool allow_cells_drain = true, bool allow_human_fiscal = true);
    bool apply_reliable_sync_packet(const PackedByteArray &bytes);
    Array build_unreliable_unit_slices(int32_t max_slice_bytes = 960);
    Array build_unreliable_unit_slices_for_peer(int32_t peer_id, int32_t max_slice_bytes = 940, int32_t max_slices = 2, bool include_meta = true);
    bool apply_unreliable_unit_slice(const PackedByteArray &bytes);
    void predict_local_unit_move(int32_t country_id, const PackedInt64Array &unit_ids, float tx, float ty);
    void set_client_game_speed(int32_t spd);
    PackedVector2Array get_render_unit_positions(const PackedInt64Array &unit_ids) const;
    Dictionary get_mp_smoothness_telemetry() const;
    Dictionary compute_subsystem_hashes() const;

    // =================== GEO-ECONOMY, PERIODIC TABLE, TRADE, LOANS, FUNDS, SANCTIONS, RELATION ANALYZER & AID API ===================
    Array get_periodic_table_catalog() const;
    Dictionary get_resource_strip_snapshot(int32_t country_id) const;
    Dictionary get_country_economy_snapshot(int32_t country_id) const;
    Dictionary get_world_market_snapshot(int32_t viewer_cid) const;
    Dictionary get_trade_offers_and_contracts(int32_t country_id) const;
    Array get_trade_corridors_for_map(int32_t viewer_cid) const;
    Dictionary get_finance_and_funds_snapshot(int32_t country_id) const;
    Dictionary get_sanctions_and_freezes_snapshot(int32_t country_id) const;
    Dictionary get_relation_dossier(int32_t viewer_cid, int32_t target_cid) const;
    Dictionary preview_diplomatic_action(int32_t actor_id, int32_t target_id, int32_t action_type, int32_t magnitude) const;
    Dictionary get_aid_requests_snapshot(int32_t country_id) const;

    bool cmd_set_fiscal_policy(int32_t country_id, int32_t tax_pct, int32_t mil_pct, int32_t social_pct,
                               int32_t infra_pct, int32_t subsidy_pct, bool auto_import);
    Dictionary cmd_issue_currency_emission(int32_t country_id, int64_t amount_cents);
    bool cmd_set_trade_policy(int32_t country_id, int32_t base_tariff_bps, int32_t transit_fee_bps,
                              int32_t partner_id, int32_t partner_tariff_bps, int32_t export_ban_cid,
                              bool ban_val, int32_t close_transit_cid, bool close_val);
    Dictionary cmd_upgrade_pipeline(int32_t country_id);
    Dictionary cmd_create_or_join_customs_union(int32_t country_id, const String &name, int32_t join_union_id, int32_t ext_tariff_bps);
    Dictionary cmd_spot_trade(int32_t country_id, int32_t commodity_id, int64_t qty_units, bool is_buy);

    int32_t cmd_propose_trade_offer(int32_t actor_id, const Dictionary &offer_dict);
    bool cmd_counter_trade_offer(int32_t actor_id, int32_t offer_id, const Dictionary &counter_dict);
    Dictionary cmd_respond_trade_offer(int32_t actor_id, int32_t offer_id, bool accept);
    bool cmd_cancel_trade_contract(int32_t actor_id, int32_t contract_id);

    Dictionary cmd_take_domestic_loan(int32_t country_id, int64_t amount_cents, int32_t term_days, bool monetize_cb);
    Dictionary cmd_repay_loan_early(int32_t country_id, int32_t loan_id, int64_t pay_cents);
    int32_t cmd_propose_external_loan(int32_t actor_id, const Dictionary &loan_dict);
    bool cmd_counter_external_loan(int32_t actor_id, int32_t loan_id, const Dictionary &counter_dict);
    Dictionary cmd_respond_external_loan(int32_t actor_id, int32_t loan_id, bool accept);
    Dictionary cmd_restructure_loan(int32_t actor_id, int32_t loan_id, int32_t extra_days, int32_t new_rate_bps, int32_t haircut_pct);
    Dictionary cmd_default_loan(int32_t borrower_id, int32_t loan_id);

    Dictionary cmd_deposit_foreign_reserve(int32_t owner_id, int32_t custodian_id, bool is_gold, int64_t amount);
    Dictionary cmd_withdraw_foreign_reserve(int32_t owner_id, int32_t deposit_id, int64_t amount);
    bool cmd_switch_clearing_network(int32_t country_id, int32_t network_id);

    int32_t cmd_create_fund(int32_t owner_id, const String &name, int32_t kind, int32_t strategy,
                            int32_t custodian_hub_id, int32_t auto_bps, int32_t voting_mode);
    Dictionary cmd_fund_transfer(int32_t country_id, int32_t fund_id, bool is_deposit, bool is_gold, int64_t amount);
    int32_t cmd_fund_propose_tranche(int32_t proposer_id, int32_t fund_id, int32_t recipient_id, int32_t tranche_kind, int64_t amount_cents);
    Dictionary cmd_fund_vote_tranche(int32_t voter_id, int32_t fund_id, int32_t prop_id, bool vote_yes);

    Dictionary cmd_impose_sanctions(int32_t issuer_id, int32_t target_id, int32_t flags, bool is_counter, bool require_gold);
    bool cmd_lift_sanctions(int32_t issuer_id, int32_t target_id);
    Dictionary cmd_manage_frozen_asset(int32_t custodian_id, int32_t frozen_id, int32_t action, int32_t beneficiary_cid, int32_t target_fund_id);

    Dictionary cmd_substantive_diplomacy(int32_t actor_id, int32_t target_id, const String &action_kind, const Dictionary &params);
    int32_t cmd_create_aid_request(int32_t requester_id, int32_t recipient_id, int32_t wanted_flags,
                                   int32_t comm_id, int64_t comm_qty, int64_t money_cents, int32_t divisions);
    Dictionary cmd_respond_aid_request(int32_t responder_id, int32_t req_id, const Dictionary &response);
    int32_t cmd_recall_expeditionary(int32_t owner_id, int32_t host_id);
    Dictionary cmd_sign_peace_treaty_ex(int32_t actor_id, int32_t target_id, const String &treaty_type, const Dictionary &clauses);

    // Coercive Diplomacy: Fear Scale (0..100%) & Ultimatums (Money / Resources / Territories / Vassalize or War)
    Dictionary get_country_fear_profile(int32_t viewer_cid, int32_t target_cid) const;
    Dictionary evaluate_ultimatum(int32_t actor_id, int32_t target_id, const Dictionary &demand) const;
    Dictionary cmd_issue_ultimatum(int32_t actor_id, int32_t target_id, const Dictionary &demand);
    Dictionary cmd_respond_ultimatum(int32_t responder_id, int32_t ultimatum_id, bool accept);
    Dictionary get_ultimatums_snapshot(int32_t country_id) const;
    Dictionary execute_ultimatum_terms(UltimatumOffer &u);

    // Unified Exact Ally Transfer / Aid / Barter / Loan System (SP + ENet MP)
    Dictionary preview_transfer_offer(int32_t sender_id, const Dictionary &offer_dict) const;
    Dictionary cmd_send_transfer_offer(int32_t sender_id, const Dictionary &offer_dict);
    Dictionary cmd_respond_transfer_offer(int32_t responder_id, int32_t offer_id, bool accept,
                                          int64_t override_qty = -1, int64_t override_money_cents = -1);
    Dictionary get_transfer_offers_snapshot(int32_t country_id) const;

    void set_show_trade_routes_layer(bool enabled);
    bool get_show_trade_routes_layer() const { return show_trade_routes_layer; }
    Dictionary verify_ledger_conservation() const;
    int64_t compute_state_hash() const;

    // =================== CONFIGURABLE SANDBOX+ MODE (SP & MP AUTHORITATIVE) ===================
    Dictionary get_sandbox_settings() const;
    Dictionary cmd_sandbox_set_config(bool actor_is_host, const Dictionary &cfg);
    Dictionary cmd_sandbox_spawn_unit(int32_t actor_cid, int32_t target_cid, const String &unit_type,
                                      float wx, float wy, int32_t count, bool actor_is_host);
    Dictionary cmd_sandbox_grant_resources(int32_t actor_cid, int32_t target_cid, const String &op,
                                           int64_t amount, bool actor_is_host);
    Dictionary cmd_sandbox_diplomacy(int32_t actor_cid, int32_t cid_a, int32_t cid_b,
                                     const String &op, int32_t extra_id, bool actor_is_host);
    Dictionary cmd_sandbox_paint_region(int32_t actor_cid, int32_t target_cid, float wx, float wy,
                                        float radius_px, bool whole_region, bool actor_is_host);
    Dictionary cmd_sandbox_test_nuke(int32_t actor_cid, int32_t attacker_cid, float wx, float wy,
                                     bool strategic, bool actor_is_host);
};

} // namespace godot
