#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/rect2i.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <cstdint>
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
    int64_t cost_manpower = 10000;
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
    int32_t leader_id = 0;
    std::vector<int32_t> members;
};

struct SimEvent {
    std::string category;
    std::string message;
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
    int32_t next_unit_id = 1;
    int32_t next_lasso_id = 1;
    int32_t next_alliance_id = 1;
    int32_t next_region_id = 1;
    int32_t next_country_id = 1;
    int32_t next_battle_id = 1;
    int32_t next_construction_id = 1;
    int32_t human_country_id = 1;

    std::vector<uint16_t> cell_owner;
    std::vector<uint16_t> cell_region;
    std::vector<uint8_t> cell_terrain;
    std::vector<uint8_t> cell_flags;

    std::unordered_map<uint32_t, ActiveCapture> active_captures;
    std::unordered_map<uint32_t, uint16_t> active_fallout;
    std::unordered_map<int32_t, BattleData> active_battles;
    std::vector<ConstructionOrder> construction_queue;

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
    bool are_neighbors(int32_t a, int32_t b) const;
    bool is_great_power(const CountryData &c) const;
    double get_relations_internal(int32_t a, int32_t b) const;
    void adjust_relations_internal(int32_t a, int32_t b, double delta);
    bool has_tech(const CountryData &c, const std::string &tech_id) const;
    double get_tech_bonus(const CountryData &c, const std::string &effect_key) const;
    double get_difficulty_ai_mult() const;
    double get_difficulty_player_mult() const;
    int64_t compute_active_army_personnel(int32_t country_id) const;
    int32_t count_country_units(int32_t country_id) const;
    double compute_country_military_power(int32_t country_id) const;
    bool is_border_cell_adjacent_to(uint32_t idx, int32_t country_id) const;
    void declare_war_internal(int32_t a, int32_t b, bool call_allies, const std::string &war_goal = "conquest");
    void end_war_internal(int32_t a, int32_t b);
    void spawn_starting_forces();
    void apply_finished_building(CountryData &c, RegionData &r, const std::string &bt, int32_t count);

    void step_calendar();
    void step_economy_and_demographics();
    void step_construction_queue();
    void step_research_and_nukes();
    void step_ai_brains();
    void step_units_and_combat();
    void step_lasso_capture();
    void step_fallout_and_colonies();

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
    void set_human_country(int32_t cid) { human_country_id = cid; palette_dirty = true; }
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
    bool cmd_start_research(int32_t country_id, const String &tech_id);
    int32_t cmd_train_unit(int32_t country_id, const String &unit_type, int32_t region_id, const String &variant_name);
    int32_t cmd_submit_lasso_order(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode);
    int32_t cmd_submit_lasso_for_units(int32_t country_id, const PackedVector2Array &polygon, bool arrow_mode,
                                       const PackedInt32Array &unit_ids);
    void cmd_clear_lasso_orders(int32_t country_id);
    bool cmd_move_unit(int32_t country_id, int32_t unit_id, float tx, float ty);
    int32_t cmd_move_units_group(int32_t country_id, const PackedInt32Array &unit_ids, float tx, float ty);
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

    // Multiplayer Delta Sync & Compressed .pwsave Binary Save/Load
    PackedByteArray pop_network_delta();
    void apply_network_delta(const PackedByteArray &bytes);
    PackedByteArray serialize_world_bytes() const;
    bool deserialize_world_bytes(const PackedByteArray &compressed);
    bool save_world_to_file(const String &path) const;
    bool load_world_from_file(const String &path);
};

} // namespace godot
