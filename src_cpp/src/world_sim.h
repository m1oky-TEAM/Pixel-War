#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/rect2.hpp>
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

struct UnitSpatialGrid {
    float inv_cell = 1.0f / 64.0f;
    int32_t cols = 1;
    int32_t rows = 1;
    std::vector<std::vector<int32_t>> buckets;

    void reset(int32_t gw, int32_t gh, float cell_sz) {
        inv_cell = 1.0f / std::max(8.0f, cell_sz);
        cols = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gw) * inv_cell)));
        rows = std::max(1, static_cast<int32_t>(std::ceil(static_cast<float>(gh) * inv_cell)));
        size_t need = static_cast<size_t>(cols) * static_cast<size_t>(rows);
        if (buckets.size() != need) buckets.resize(need);
        for (auto &b : buckets) b.clear();
    }

    inline int32_t cell_x(float x) const {
        return std::clamp(static_cast<int32_t>(x * inv_cell), 0, cols - 1);
    }
    inline int32_t cell_y(float y) const {
        return std::clamp(static_cast<int32_t>(y * inv_cell), 0, rows - 1);
    }
    inline void insert(int32_t uid, float x, float y) {
        buckets[static_cast<size_t>(cell_y(y)) * cols + cell_x(x)].push_back(uid);
    }

    template <typename Fn>
    void query_3x3(float x, float y, Fn &&fn) const {
        int32_t cx = cell_x(x);
        int32_t cy = cell_y(y);
        int32_t y0 = std::max(0, cy - 1), y1 = std::min(rows - 1, cy + 1);
        int32_t x0 = std::max(0, cx - 1), x1 = std::min(cols - 1, cx + 1);
        for (int32_t by = y0; by <= y1; ++by) {
            size_t row_off = static_cast<size_t>(by) * cols;
            for (int32_t bx = x0; bx <= x1; ++bx) {
                for (int32_t uid : buckets[row_off + bx]) {
                    fn(uid);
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
    int32_t gas_fields = 1;
    int32_t coal_mines = 1;
    int32_t steel_mines = 1;
    int32_t tungsten_mines = 0;
    int32_t uranium_mines = 0;
    int32_t farms = 2;

    // Real-world natural resource deposit richness (0..5)
    uint8_t dep_oil = 1;
    uint8_t dep_gas = 1;
    uint8_t dep_coal = 1;
    uint8_t dep_steel = 1;
    uint8_t dep_rare = 1;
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
    double res_gas = 180.0;
    double res_coal = 200.0;
    double res_steel = 300.0;
    double res_tungsten = 80.0; // Rare metals / electronics / ballistic guidance
    double res_uranium = 30.0;
    double res_food = 300.0;
    double res_power = 100.0;
    double res_enriched_uranium = 0.0;

    // Daily resource balance breakdown (runtime + synced in MP delta)
    double prod_oil = 0.0;
    double prod_gas = 0.0;
    double prod_coal = 0.0;
    double prod_steel = 0.0;
    double prod_rare = 0.0;
    double cons_oil_army = 0.0;
    double cons_oil_ind = 0.0;
    double cons_gas_ind = 0.0;
    double cons_coal_ind = 0.0;
    double cons_steel_ind = 0.0;
    double cons_rare_ind = 0.0;
    double trade_oil = 0.0;
    double trade_gas = 0.0;
    double trade_coal = 0.0;
    double trade_steel = 0.0;
    double trade_rare = 0.0;
    double trade_treasury_daily = 0.0;
    bool oil_deficit = false;
    bool gas_deficit = false;
    bool coal_deficit = false;
    bool steel_deficit = false;
    bool rare_deficit = false;

    int32_t nukes_tactical = 0;
    int32_t nukes_strategic = 0;

    // Conventional Missile Arsenal (Iskander-M, Oreshnik, TOS-1A Solntsepek)
    int32_t missiles_iskander = 0;
    int32_t missiles_oreshnik = 0;
    int32_t missiles_solntsepek = 0;

    std::string active_research_id;
    double research_progress = 0.0;
    std::vector<std::string> completed_techs;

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
    int32_t id = 0;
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
    bool in_combat = false;
    bool encircled = false;
    int32_t lasso_order_id = 0;
    int32_t garrison_base_id = 0;   // >0 when stored inside a MilitaryBaseData (hidden from map)
    int32_t heading_to_base_id = 0; // >0 when marching to dock into a MilitaryBaseData
    uint8_t stuck_ticks = 0;
    float last_fire_tx = 0.0f;
    float last_fire_ty = 0.0f;
    uint64_t last_fire_tick = 0;
    std::vector<Vector2> path_waypoints; // Coarse A* navigation path (runtime, rebuilt on move/stuck)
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

struct ResourceTradeContract {
    int32_t id = 0;
    int32_t buyer_id = 0;
    int32_t seller_id = 0;
    std::string resource_type; // "oil", "gas", "coal", "steel", "rare"
    double daily_amount = 10.0;
    double unit_price = 3.0;
    double daily_cost = 30.0;
    std::string route_type = "land"; // "land" or "sea"
    bool active = true;
};

struct ArmsShipment {
    int32_t id = 0;
    int32_t buyer_id = 0;
    int32_t seller_id = 0;
    std::string unit_type;
    std::string model_name;
    int32_t count = 1;
    double total_cost = 0.0;
    int32_t dest_region_id = 0; // >0 region/port/airfield, <0 -base_id
    int32_t days_left = 3;
    int32_t total_days = 3;
    bool is_mercenary = false;
};

struct MissileProductionOrder {
    int32_t id = 0;
    int32_t country_id = 0;
    std::string missile_type; // "iskander", "oreshnik", "solntsepek"
    int32_t count = 1;
    int32_t days_left = 4;
    int32_t total_days = 4;
};

struct CombatProjectile {
    bool active = false;
    uint8_t kind = 0;       // 0=tracer,1=tank,2=arty,3=air,4=aa_sam,5=naval,6=iskander,7=oreshnik,8=solntsepek,9=oreshnik_mirv
    uint8_t payload_id = 0; // 0=visual, 1=iskander, 2=oreshnik, 3=solntsepek, 4=oreshnik_mirv
    bool intercepted = false;
    bool split_done = false;
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float prev_x = 0.0f;
    float prev_y = 0.0f;
    float altitude = 0.0f;
    float arc_height = 0.0f;
    float progress = 0.0f;
    float speed = 0.16f;
    float maneuver_phase = 0.0f;
    int32_t attacker_cid = 0;
    int32_t target_cid = 0;
    int32_t id = 0;
};

struct CombatExplosion {
    bool active = false;
    uint8_t kind = 0; // 0=small, 1=medium, 2=iskander, 3=thermobaric, 4=oreshnik_kinetic, 5=aa_intercept
    float x = 0.0f;
    float y = 0.0f;
    float radius = 6.0f;
    float age = 0.0f;
    float max_age = 1.0f;
    float seed = 0.0f;
    int32_t id = 0;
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
    int32_t next_unit_id = 1;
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
    int32_t next_trade_contract_id = 1;
    int32_t next_arms_shipment_id = 1;
    int32_t next_missile_prod_id = 1;
    int32_t next_proj_id = 1;
    int32_t next_exp_id = 1;
    int32_t human_country_id = 1;

    static constexpr size_t MAX_PROJECTILES = 512;
    static constexpr size_t MAX_EXPLOSIONS = 256;
    std::vector<CombatProjectile> projectile_pool;
    std::vector<CombatExplosion> explosion_pool;
    size_t proj_pool_cursor = 0;
    size_t exp_pool_cursor = 0;
    std::vector<ResourceTradeContract> trade_contracts;
    std::vector<ArmsShipment> arms_shipments;
    std::vector<MissileProductionOrder> missile_production_queue;

    std::vector<uint16_t> cell_owner;
    std::vector<uint16_t> cell_region;
    std::vector<uint8_t> cell_terrain;
    std::vector<uint8_t> cell_flags;

    std::unordered_map<uint32_t, ActiveCapture> active_captures;
    std::unordered_map<uint32_t, uint16_t> active_fallout;
    std::unordered_map<int32_t, BattleData> active_battles;
    std::vector<ConstructionOrder> construction_queue;
    std::vector<UnitProductionOrder> unit_production_queue;
    UnitSpatialGrid unit_spatial_grid;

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

    std::unordered_map<int32_t, CountryData> countries;
    std::unordered_map<int32_t, RegionData> regions;
    std::unordered_map<int32_t, UnitData> units;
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
    Vector2 clamp_move_to_allowed_border(int32_t country_id, float sx, float sy, float tx, float ty, int32_t *out_blocked_cid = nullptr) const;
    Vector2 find_nearest_allowed_land_cell(int32_t country_id, float tx, float ty, float max_radius) const;
    std::vector<Vector2> compute_land_path(int32_t country_id, float sx, float sy, float tx, float ty) const;
    bool is_land_cell_steppable(int32_t country_id, int32_t x, int32_t y) const;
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
    int32_t spawn_unit_at_point(int32_t country_id, const UnitTypeDef &def, float sx, float sy,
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
    int32_t spawn_unit_now(int32_t country_id, const UnitTypeDef &def, const RegionData &spawn_r, const std::string &variant_name);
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
    void step_missile_production_queue();
    void step_trade_daily();
    void step_research_and_nukes();
    void step_ai_brains();
    void step_units_and_combat();
    void step_projectiles_and_explosions();
    void step_lasso_capture();
    void step_fallout_and_colonies();

    void init_world_resource_deposits();
    void init_starting_missiles();
    void cancel_trade_between(int32_t a, int32_t b, const std::string &reason);
    bool country_has_coastal_access(int32_t cid) const;
    bool has_land_trade_corridor(int32_t a, int32_t b) const;
    int32_t spawn_projectile(uint8_t kind, uint8_t payload_id, float x0, float y0, float x1, float y1,
                             float speed, float arc_height, int32_t attacker_cid, int32_t target_cid,
                             bool intercepted = false);
    int32_t spawn_explosion(uint8_t kind, float x, float y, float radius, float max_age);
    void resolve_missile_impact(const CombatProjectile &p);
    double get_missile_range_cells(const std::string &mtype) const;

    void paint_bunker_or_aa_in_region(int32_t region_id, bool is_aa, uint8_t new_level);
    int32_t submit_lasso_internal(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                  bool allow_auto_war, const PackedInt32Array &preferred_units = PackedInt32Array());
    void rebuild_region_cell_counts();

protected:
    static void _bind_methods();

public:
    PixelWarSim();
    ~PixelWarSim() override = default;

    bool is_initialized() const { return initialized; }
    void set_human_country(int32_t cid);
    void set_human_countries(const PackedInt32Array &cids);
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
    Array get_construction_queue(int32_t country_id) const;
    Array get_unit_production_queue(int32_t country_id) const;
    bool cmd_start_research(int32_t country_id, const String &tech_id);
    int32_t cmd_train_unit(int32_t country_id, const String &unit_type, int32_t region_id, const String &variant_name);
    int32_t cmd_submit_lasso_order(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode);
    int32_t cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                       const PackedInt32Array &unit_ids);
    Dictionary get_lasso_preview_info(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode) const;
    void cmd_clear_lasso_orders(int32_t country_id);
    bool can_land_unit_enter_country(int32_t unit_cid, int32_t territory_cid) const;
    bool cmd_move_unit(int32_t country_id, int32_t unit_id, float tx, float ty);
    int32_t cmd_move_units_group(int32_t country_id, const PackedInt32Array &unit_ids, float tx, float ty);
    int32_t cmd_stop_units(int32_t country_id, const PackedInt32Array &unit_ids);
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
    bool cmd_upgrade_military_base(int32_t country_id, int32_t base_id);
    int32_t cmd_garrison_units_to_base(int32_t country_id, const PackedInt32Array &unit_ids, int32_t base_id);
    int32_t cmd_deploy_units_from_base(int32_t country_id, int32_t base_id, const PackedInt32Array &unit_ids, float deploy_tx, float deploy_ty);
    Array get_military_bases_snapshot() const;
    Dictionary get_military_base_info(int32_t base_id) const;

    // Strategic Resources, International Trade & Arms Market
    Dictionary check_trade_route(int32_t country_a, int32_t country_b) const;
    Dictionary evaluate_resource_trade(int32_t buyer_id, int32_t seller_id, const String &res_type, double daily_amount) const;
    Dictionary cmd_create_trade_contract(int32_t buyer_id, int32_t seller_id, const String &res_type, double daily_amount, bool force_accept = false);
    bool cmd_cancel_trade_contract(int32_t country_id, int32_t contract_id);
    Array get_trade_contracts(int32_t country_id) const;
    Dictionary evaluate_arms_deal(int32_t buyer_id, int32_t seller_id, const String &unit_type, int32_t count, bool is_mercenary) const;
    Dictionary cmd_execute_arms_trade(int32_t buyer_id, int32_t seller_id, const String &unit_type, int32_t count, int32_t dest_region_id, bool is_mercenary, bool force_accept = false);
    Dictionary cmd_sell_arms_to_country(int32_t seller_id, int32_t buyer_id, const String &unit_type, int32_t count, bool force_accept = false);
    Array get_arms_shipments(int32_t country_id) const;
    Dictionary get_world_market_info(int32_t country_id) const;

    // Conventional Ballistic & Rocket Complexes (Iskander-M, Oreshnik, TOS-1A Solntsepek)
    Dictionary get_missile_arsenal_info(int32_t country_id) const;
    bool cmd_produce_missile(int32_t country_id, const String &missile_type, int32_t count);
    Dictionary cmd_launch_missile(int32_t country_id, const String &missile_type, float from_x, float from_y, float tx, float ty, int32_t base_id);

    // Viewport-Culled Zero-Allocation Combat VFX Exports
    PackedFloat32Array get_visible_projectiles_packed(const Rect2 &view_rect) const;
    PackedFloat32Array get_visible_explosions_packed(const Rect2 &view_rect) const;
    Array get_active_strategic_missiles() const;

    // Multiplayer Delta Sync & Compressed .pwsave Binary Save/Load
    PackedByteArray pop_network_delta();
    void apply_network_delta(const PackedByteArray &bytes);
    PackedByteArray serialize_world_bytes() const;
    bool deserialize_world_bytes(const PackedByteArray &compressed);
    bool save_world_to_file(const String &path) const;
    bool load_world_from_file(const String &path);
};

} // namespace godot
