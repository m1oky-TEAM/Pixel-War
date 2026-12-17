#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/rect2i.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace godot {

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
    std::vector<std::vector<uint64_t>> buckets;

    float fast_inv_cell = 1.0f / 16.0f;
    int32_t fast_cols = 1;
    int32_t fast_rows = 1;
    std::vector<std::vector<SpatialUnitEntry>> fast_buckets;

    void reset(int32_t gw, int32_t gh, float cell_sz) {
        inv_cell = 1.0f / std::max(8.0f, cell_sz);
        cols = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gw) * inv_cell)));
        rows = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gh) * inv_cell)));
        size_t need = static_cast<size_t>(cols) * static_cast<size_t>(rows);
        if (buckets.size() != need) buckets.resize(need);
        for (auto &b : buckets) b.clear();
    }

    void reset_fast(int32_t gw, int32_t gh, float cell_sz) {
        fast_inv_cell = 1.0f / std::max(8.0f, cell_sz);
        fast_cols = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gw) * fast_inv_cell)));
        fast_rows = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gh) * fast_inv_cell)));
        size_t need = static_cast<size_t>(fast_cols) * static_cast<size_t>(fast_rows);
        if (fast_buckets.size() != need) fast_buckets.resize(need);
        for (auto &b : fast_buckets) b.clear();
    }

    inline int32_t cell_x(float x) const {
        return std::clamp(static_cast<int32_t>(x * inv_cell), 0, cols - 1);
    }
    inline int32_t cell_y(float y) const {
        return std::clamp(static_cast<int32_t>(y * inv_cell), 0, rows - 1);
    }
    inline int32_t fast_cell_x(float x) const {
        return std::clamp(static_cast<int32_t>(x * fast_inv_cell), 0, fast_cols - 1);
    }
    inline int32_t fast_cell_y(float y) const {
        return std::clamp(static_cast<int32_t>(y * fast_inv_cell), 0, fast_rows - 1);
    }
    inline void insert(uint64_t uid, float x, float y) {
        size_t idx = static_cast<size_t>(cell_y(y)) * static_cast<size_t>(cols) + static_cast<size_t>(cell_x(x));
        if (idx < buckets.size()) buckets[idx].push_back(uid);
    }
    inline void insert_fast(const SpatialUnitEntry &e) {
        size_t idx = static_cast<size_t>(fast_cell_y(e.y)) * static_cast<size_t>(fast_cols) + static_cast<size_t>(fast_cell_x(e.x));
        if (idx < fast_buckets.size()) fast_buckets[idx].push_back(e);
    }

    template <typename Fn>
    void query_3x3(float x, float y, Fn &&fn) const {
        if (buckets.empty()) return;
        int32_t cx = cell_x(x);
        int32_t cy = cell_y(y);
        int32_t y0 = std::max(0, cy - 1), y1 = std::min(rows - 1, cy + 1);
        int32_t x0 = std::max(0, cx - 1), x1 = std::min(cols - 1, cx + 1);
        for (int32_t by = y0; by <= y1; ++by) {
            size_t row_off = static_cast<size_t>(by) * static_cast<size_t>(cols);
            for (int32_t bx = x0; bx <= x1; ++bx) {
                for (uint64_t uid : buckets[row_off + static_cast<size_t>(bx)]) {
                    fn(uid);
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
        int32_t x0 = std::max(0, cx - 1), x1 = std::min(fast_cols - 1, cx + 1);
        for (int32_t by = y0; by <= y1; ++by) {
            size_t row_off = static_cast<size_t>(by) * static_cast<size_t>(fast_cols);
            for (int32_t bx = x0; bx <= x1; ++bx) {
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

    float cap_x = 0.0f;
    float cap_y = 0.0f;
    float label_x = 0.0f;
    float label_y = 0.0f;
    float label_span = 80.0f;
    uint32_t area_px = 100;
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
    std::vector<Vector2> path_waypoints; // Smoothed navigation waypoints (runtime)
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
    int32_t active_ticks = 0;
    std::vector<float> poly_x;
    std::vector<float> poly_y;
    std::vector<uint32_t> target_cells;
};

struct AllianceData {
    int32_t id = 0;
    std::string name;
    std::string emblem = "shield";
    std::string color_hex = "#3B82F6";
    std::string charter_type = "custom"; // "nato", "csto", "custom"
    int32_t leader_id = 0;
    int32_t council_cooldown_days = 0;
    int32_t exercises_cooldown_days = 0;
    std::vector<int32_t> members;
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
    static constexpr int32_t CHUNK_COLS = 8;
    static constexpr int32_t CHUNK_ROWS = 4;

private:
    bool initialized = false;
    int32_t grid_w = 1024;
    int32_t grid_h = 512;
    int32_t difficulty = 1;
    uint64_t sim_tick = 0;
    int32_t game_year = 2026;
    int32_t game_month = 1;
    int32_t game_day = 1;
    uint64_t next_unit_id = 1;
    uint64_t next_spawn_release_id = 1;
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

    std::vector<uint16_t> cell_owner;
    std::vector<uint16_t> cell_region;
    std::vector<uint8_t> cell_terrain;
    std::vector<uint8_t> cell_flags;

    std::unordered_map<uint32_t, ActiveCapture> active_captures;
    std::unordered_map<uint32_t, uint16_t> active_fallout;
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

    // Reusable hot-loop buffers for step_units_and_combat()
    std::vector<uint64_t> scratch_active_units;
    std::vector<uint64_t> scratch_warring_units;
    std::vector<uint64_t> scratch_repath_units;
    std::vector<std::pair<uint64_t, Vector2>> scratch_sep_pushes;
    uint32_t repath_rr_cursor = 0;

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
    uint32_t dirty_chunk_mask = 0xFFFFFFFFu;
    uint32_t dirty_region_chunk_mask = 0xFFFFFFFFu;
    std::vector<uint32_t> net_dirty_cells;
    std::unordered_set<uint32_t> net_dirty_set;
    std::unordered_set<int32_t> net_dirty_regions;

    std::unordered_map<int32_t, CountryData> countries;
    std::unordered_map<int32_t, RegionData> regions;
    std::unordered_map<uint64_t, UnitData> units;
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

    std::vector<SimEvent> recent_events;
    std::mt19937 rng{20260401};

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

    inline int32_t chunk_x0(int32_t cx) const { return (cx * grid_w) / CHUNK_COLS; }
    inline int32_t chunk_x1(int32_t cx) const { return ((cx + 1) * grid_w) / CHUNK_COLS; }
    inline int32_t chunk_y0(int32_t cy) const { return (cy * grid_h) / CHUNK_ROWS; }
    inline int32_t chunk_y1(int32_t cy) const { return ((cy + 1) * grid_h) / CHUNK_ROWS; }
    inline float grid_scale_factor() const { return std::max(0.5f, static_cast<float>(grid_w) / 1536.0f); }

    void load_tech_and_unit_catalogs(const String &tech_json_path, const String &units_json_path);
    void recompute_country_aggregates();
    void recompute_supply_encirclements();
    void rebuild_country_neighbors();
    void init_country_cell_counts();
    void mark_cell_dirty(uint32_t idx, bool region_changed = false);
    void mark_all_chunks_dirty(bool include_regions = false);
    void push_event(const std::string &cat, const std::string &msg, float x = 0.0f, float y = 0.0f,
                    int32_t actor = 0, int32_t target = 0, float fx = 0.0f, float fy = 0.0f, bool flag = false);

    bool are_at_war(int32_t a, int32_t b) const;
    bool are_allies(int32_t a, int32_t b) const;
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
    bool is_land_cell_steppable_ex(int32_t country_id, NavClass cls, int32_t x, int32_t y, int32_t allow_base_id = 0) const;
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
    uint64_t enqueue_spawn_release(int32_t country_id, int32_t spawn_source_id, const std::string &unit_type,
                                   const std::string &variant_name, bool into_garrison = false);
    void step_spawn_release_queue();
    uint64_t spawn_unit_at_point(int32_t country_id, const UnitTypeDef &def, float sx, float sy,
                                 const std::string &variant_name, int32_t into_base_id = 0);
    bool is_great_power(const CountryData &c) const;
    double get_relations_internal(int32_t a, int32_t b) const;
    void adjust_relations_internal(int32_t a, int32_t b, double delta);
    bool has_tech(const CountryData &c, const std::string &tech_id) const;
    double get_tech_bonus(const CountryData &c, const std::string &effect_key) const;
    double get_difficulty_ai_mult() const;
    double get_difficulty_player_mult() const;
    int64_t compute_active_army_personnel(int32_t country_id) const;
    int32_t count_country_units(int32_t country_id) const;
    int32_t compute_country_mil_factories(int32_t country_id) const;
    int32_t compute_country_supply_limit(int32_t country_id) const;
    double compute_country_army_upkeep(int32_t country_id, double *out_oil_need = nullptr) const;
    uint64_t spawn_unit_now(int32_t country_id, const UnitTypeDef &def, const RegionData &spawn_r, const std::string &variant_name);
    double compute_country_military_power(int32_t country_id) const;
    bool is_border_cell_adjacent_to(uint32_t idx, int32_t country_id) const;
    void declare_war_internal(int32_t a, int32_t b, bool call_allies, const std::string &war_goal = "conquest",
                              const std::string &a_reason = "", const std::string &b_reason = "", int32_t preferred_war_id = 0);
    void end_war_internal(int32_t a, int32_t b);
    void spawn_starting_forces();
    void apply_finished_building(CountryData &c, RegionData &r, const std::string &bt, int32_t count);

    void step_calendar();
    void step_economy_and_demographics();
    void step_construction_queue();
    void step_unit_production_queue();
    void step_research_and_nukes();
    void step_ai_brains();
    void step_units_and_combat();
    void step_lasso_capture();
    void step_fallout_and_colonies();

    void paint_bunker_or_aa_in_region(int32_t region_id, bool is_aa, uint8_t new_level);
    int32_t submit_lasso_internal(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                  bool allow_auto_war, const PackedInt64Array &preferred_units = PackedInt64Array());
    void rebuild_region_cell_counts();

protected:
    static void _bind_methods();

public:
    PixelWarSim();
    ~PixelWarSim() override = default;

    bool is_initialized() const { return initialized; }
    void set_human_country(int32_t cid);
    void set_human_countries(const PackedInt32Array &cids);
    void set_country_co_op_members(int32_t country_id, int32_t owner_peer, const PackedInt32Array &member_peers);
    bool is_peer_authorized_for_country(int32_t country_id, int32_t peer_id) const;
    void set_random_seed(int32_t seed);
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

    // Simulation Step & Authoritative Commands
    void step_tick();
    bool cmd_build_in_region(int32_t country_id, int32_t region_id, const String &building_type, int32_t count);
    bool cmd_build_in_region_by(int32_t country_id, int32_t region_id, const String &building_type, int32_t count, const String &by_nick);
    Array get_construction_queue(int32_t country_id) const;
    Array get_unit_production_queue(int32_t country_id) const;
    bool cmd_start_research(int32_t country_id, const String &tech_id);
    bool cmd_start_research_by(int32_t country_id, const String &tech_id, const String &by_nick);
    bool cmd_cancel_research(int32_t country_id);
    int64_t cmd_train_unit(int32_t country_id, const String &unit_type, int32_t region_id, const String &variant_name);
    int32_t cmd_submit_lasso_order(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode);
    int32_t cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                       const PackedInt64Array &unit_ids);
    Dictionary get_lasso_preview_info(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode) const;
    void cmd_clear_lasso_orders(int32_t country_id);
    bool can_land_unit_enter_country(int32_t unit_cid, int32_t territory_cid) const;
    bool cmd_move_unit(int32_t country_id, int64_t unit_id, float tx, float ty);
    int32_t cmd_move_units_group(int32_t country_id, const PackedInt64Array &unit_ids, float tx, float ty);
    int32_t cmd_stop_units(int32_t country_id, const PackedInt64Array &unit_ids);
    bool cmd_launch_nuke(int32_t country_id, float tx, float ty, bool strategic);

    // Realistic Diplomacy Evaluation & Execution
    double get_relations(int32_t a, int32_t b) const;
    Dictionary evaluate_diplomacy_proposal(int32_t actor_id, int32_t target_id, const String &proposal_type) const;
    bool cmd_diplomacy_action(int32_t actor_id, int32_t target_id, const String &action_type, const String &extra);
    int32_t cmd_create_alliance(int32_t leader_id, const String &name, const String &emblem, const String &color_hex);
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
    Vector2i get_chunk_grid() const { return Vector2i(CHUNK_COLS, CHUNK_ROWS); }
    Rect2i get_chunk_rect(int32_t cx, int32_t cy) const;
    PackedInt32Array pop_dirty_chunks();
    PackedInt32Array pop_dirty_region_chunks();
    PackedByteArray get_ownership_chunk_rgba8(int32_t cx, int32_t cy) const;
    PackedByteArray get_regions_chunk_rg8(int32_t cx, int32_t cy) const;

    PackedByteArray get_ownership_rgba8() const;
    PackedByteArray get_regions_rgba8() const;
    PackedByteArray get_regions_rg8() const;
    PackedByteArray get_country_palette_rgba8() const;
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
    Dictionary pop_combat_vfx_events();
    Array get_spawn_queue_badges(int32_t country_id = 0) const;

    // War Analyzer, Peace Treaties, Territory Deals, International Orgs (UN / NATO / CSTO) & Military Bases
    Array get_wars_analyzer_data() const;
    Array get_pending_peace_conferences(int32_t country_id) const;
    Dictionary get_peace_conference_preview(int32_t winner_id, int32_t loser_id) const;
    Dictionary cmd_sign_peace_treaty(int32_t actor_id, int32_t target_id, const String &treaty_type);
    Dictionary get_territory_deal_assets(int32_t country_id, int32_t partner_id) const;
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
    bool deserialize_world_bytes(const PackedByteArray &compressed);
    bool save_world_to_file(const String &path) const;
    bool load_world_from_file(const String &path);
};

} // namespace godot
