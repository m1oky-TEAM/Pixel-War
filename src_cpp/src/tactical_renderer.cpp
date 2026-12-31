#include "world_sim.h"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/transform2d.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace godot {

namespace {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTau = 6.28318530717958647692f;
static constexpr size_t kMaxRenderTracers = 300;
static constexpr size_t kMaxRenderExplosions = 150;
static constexpr size_t kMaxRenderWrecks = 80;

static_assert(std::is_trivially_copyable_v<Vector2>, "Vector2 must be trivially copyable");
static_assert(std::is_trivially_copyable_v<Color>, "Color must be trivially copyable");

inline Color rgb_u32_to_color(uint32_t rgb, float alpha = 1.0f) {
    return Color(
        static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(rgb & 0xFFu) / 255.0f,
        alpha
    );
}

inline void batch_quad(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                       float x0, float y0, float x1, float y1, const Color &c) {
    const int32_t base = static_cast<int32_t>(pts.size());
    pts.emplace_back(x0, y0);
    pts.emplace_back(x1, y0);
    pts.emplace_back(x1, y1);
    pts.emplace_back(x0, y1);
    cols.push_back(c);
    cols.push_back(c);
    cols.push_back(c);
    cols.push_back(c);
    idx.push_back(base);
    idx.push_back(base + 1);
    idx.push_back(base + 2);
    idx.push_back(base);
    idx.push_back(base + 2);
    idx.push_back(base + 3);
}

inline void batch_rect_outline(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                               float x0, float y0, float x1, float y1, float w, const Color &c) {
    const float hw = w * 0.5f;
    batch_quad(pts, cols, idx, x0 - hw, y0 - hw, x1 + hw, y0 + hw, c); // top
    batch_quad(pts, cols, idx, x0 - hw, y1 - hw, x1 + hw, y1 + hw, c); // bottom
    batch_quad(pts, cols, idx, x0 - hw, y0 + hw, x0 + hw, y1 - hw, c); // left
    batch_quad(pts, cols, idx, x1 - hw, y0 + hw, x1 + hw, y1 - hw, c); // right
}

inline void batch_line(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                       float x0, float y0, float x1, float y1, float w, const Color &c) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1e-6f) return;
    const float inv_len = 1.0f / std::sqrt(len2);
    const float nx = -dy * inv_len * (w * 0.5f);
    const float ny = dx * inv_len * (w * 0.5f);
    const int32_t base = static_cast<int32_t>(pts.size());
    pts.emplace_back(x0 + nx, y0 + ny);
    pts.emplace_back(x1 + nx, y1 + ny);
    pts.emplace_back(x1 - nx, y1 - ny);
    pts.emplace_back(x0 - nx, y0 - ny);
    cols.push_back(c);
    cols.push_back(c);
    cols.push_back(c);
    cols.push_back(c);
    idx.push_back(base);
    idx.push_back(base + 1);
    idx.push_back(base + 2);
    idx.push_back(base);
    idx.push_back(base + 2);
    idx.push_back(base + 3);
}

inline void batch_dashed_line(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                              float x0, float y0, float x1, float y1, float w, float dash, const Color &c) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f || dash <= 1e-4f) return;
    const float ux = dx / len;
    const float uy = dy / len;
    const float step = dash * 2.0f;
    // Cap segments to avoid thousands of tiny dashes on extreme zoom
    const float eff_step = std::max(step, len / 48.0f);
    const float eff_dash = eff_step * 0.5f;
    for (float d = 0.0f; d < len; d += eff_step) {
        const float d1 = std::min(len, d + eff_dash);
        batch_line(pts, cols, idx, x0 + ux * d, y0 + uy * d, x0 + ux * d1, y0 + uy * d1, w, c);
    }
}

inline void batch_circle_filled(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                                float cx, float cy, float r, int segs, const Color &c) {
    if (r <= 1e-4f || segs < 3) return;
    const int32_t center = static_cast<int32_t>(pts.size());
    pts.emplace_back(cx, cy);
    cols.push_back(c);
    const float step = kTau / static_cast<float>(segs);
    for (int i = 0; i < segs; ++i) {
        const float a = static_cast<float>(i) * step;
        pts.emplace_back(cx + std::cos(a) * r, cy + std::sin(a) * r);
        cols.push_back(c);
    }
    for (int i = 0; i < segs; ++i) {
        const int32_t next = (i + 1 < segs) ? (center + 1 + i + 1) : (center + 1);
        idx.push_back(center);
        idx.push_back(center + 1 + i);
        idx.push_back(next);
    }
}

inline void batch_ring(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                       float cx, float cy, float r, int segs, float w, const Color &c) {
    if (r <= 1e-4f || segs < 3) return;
    const float r_in = std::max(0.0f, r - w * 0.5f);
    const float r_out = r + w * 0.5f;
    const int32_t base = static_cast<int32_t>(pts.size());
    const float step = kTau / static_cast<float>(segs);
    for (int i = 0; i < segs; ++i) {
        const float a = static_cast<float>(i) * step;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        pts.emplace_back(cx + ca * r_in, cy + sa * r_in);
        pts.emplace_back(cx + ca * r_out, cy + sa * r_out);
        cols.push_back(c);
        cols.push_back(c);
    }
    for (int i = 0; i < segs; ++i) {
        const int32_t i0 = base + i * 2;
        const int32_t i1 = base + ((i + 1) % segs) * 2;
        idx.push_back(i0);
        idx.push_back(i0 + 1);
        idx.push_back(i1 + 1);
        idx.push_back(i0);
        idx.push_back(i1 + 1);
        idx.push_back(i1);
    }
}

inline void batch_diamond(std::vector<Vector2> &pts, std::vector<Color> &cols, std::vector<int32_t> &idx,
                          float cx, float cy, float r, const Color &c) {
    const int32_t base = static_cast<int32_t>(pts.size());
    pts.emplace_back(cx, cy - r);
    pts.emplace_back(cx + r, cy);
    pts.emplace_back(cx, cy + r);
    pts.emplace_back(cx - r, cy);
    cols.push_back(c);
    cols.push_back(c);
    cols.push_back(c);
    cols.push_back(c);
    idx.push_back(base);
    idx.push_back(base + 1);
    idx.push_back(base + 2);
    idx.push_back(base);
    idx.push_back(base + 2);
    idx.push_back(base + 3);
}

inline void batch_tex_quad(std::vector<Vector2> &pts, std::vector<Color> &cols,
                           std::vector<Vector2> &uvs, std::vector<int32_t> &idx,
                           float x0, float y0, float x1, float y1,
                           float u0, float v0, float u1, float v1, const Color &tint) {
    const int32_t base = static_cast<int32_t>(pts.size());
    pts.emplace_back(x0, y0);
    pts.emplace_back(x1, y0);
    pts.emplace_back(x1, y1);
    pts.emplace_back(x0, y1);
    uvs.emplace_back(u0, v0);
    uvs.emplace_back(u1, v0);
    uvs.emplace_back(u1, v1);
    uvs.emplace_back(u0, v1);
    cols.push_back(tint);
    cols.push_back(tint);
    cols.push_back(tint);
    cols.push_back(tint);
    idx.push_back(base);
    idx.push_back(base + 1);
    idx.push_back(base + 2);
    idx.push_back(base);
    idx.push_back(base + 2);
    idx.push_back(base + 3);
}

inline void batch_tex_quad_rot(std::vector<Vector2> &pts, std::vector<Color> &cols,
                               std::vector<Vector2> &uvs, std::vector<int32_t> &idx,
                               float cx, float cy, float hw, float hh, float ca, float sa,
                               float u0, float v0, float u1, float v1, const Color &tint) {
    const int32_t base = static_cast<int32_t>(pts.size());
    const float rx = hw * ca;
    const float ry = hw * sa;
    const float ux = -hh * sa;
    const float uy = hh * ca;
    pts.emplace_back(cx - rx - ux, cy - ry - uy);
    pts.emplace_back(cx + rx - ux, cy + ry - uy);
    pts.emplace_back(cx + rx + ux, cy + ry + uy);
    pts.emplace_back(cx - rx + ux, cy - ry + uy);
    uvs.emplace_back(u0, v0);
    uvs.emplace_back(u1, v0);
    uvs.emplace_back(u1, v1);
    uvs.emplace_back(u0, v1);
    cols.push_back(tint);
    cols.push_back(tint);
    cols.push_back(tint);
    cols.push_back(tint);
    idx.push_back(base);
    idx.push_back(base + 1);
    idx.push_back(base + 2);
    idx.push_back(base);
    idx.push_back(base + 2);
    idx.push_back(base + 3);
}

inline void submit_untextured_batch(RenderingServer *rs, const RID &ci,
                                    const std::vector<Vector2> &pts,
                                    const std::vector<Color> &cols,
                                    const std::vector<int32_t> &idx,
                                    PackedVector2Array &pk_pts,
                                    PackedColorArray &pk_cols,
                                    PackedInt32Array &pk_idx) {
    if (idx.empty()) return;
    pk_pts.resize(static_cast<int64_t>(pts.size()));
    std::memcpy(pk_pts.ptrw(), pts.data(), pts.size() * sizeof(Vector2));
    pk_cols.resize(static_cast<int64_t>(cols.size()));
    std::memcpy(pk_cols.ptrw(), cols.data(), cols.size() * sizeof(Color));
    pk_idx.resize(static_cast<int64_t>(idx.size()));
    std::memcpy(pk_idx.ptrw(), idx.data(), idx.size() * sizeof(int32_t));
    rs->canvas_item_add_triangle_array(ci, pk_idx, pk_pts, pk_cols);
}

inline void submit_textured_batch(RenderingServer *rs, const RID &ci, const RID &tex_rid,
                                  const std::vector<Vector2> &pts,
                                  const std::vector<Color> &cols,
                                  const std::vector<Vector2> &uvs,
                                  const std::vector<int32_t> &idx,
                                  PackedVector2Array &pk_pts,
                                  PackedColorArray &pk_cols,
                                  PackedVector2Array &pk_uvs,
                                  PackedInt32Array &pk_idx,
                                  const PackedInt32Array &empty_i32,
                                  const PackedFloat32Array &empty_f32) {
    if (idx.empty() || !tex_rid.is_valid()) return;
    pk_pts.resize(static_cast<int64_t>(pts.size()));
    std::memcpy(pk_pts.ptrw(), pts.data(), pts.size() * sizeof(Vector2));
    pk_cols.resize(static_cast<int64_t>(cols.size()));
    std::memcpy(pk_cols.ptrw(), cols.data(), cols.size() * sizeof(Color));
    pk_uvs.resize(static_cast<int64_t>(uvs.size()));
    std::memcpy(pk_uvs.ptrw(), uvs.data(), uvs.size() * sizeof(Vector2));
    pk_idx.resize(static_cast<int64_t>(idx.size()));
    std::memcpy(pk_idx.ptrw(), idx.data(), idx.size() * sizeof(int32_t));
    rs->canvas_item_add_triangle_array(ci, pk_idx, pk_pts, pk_cols, pk_uvs, empty_i32, empty_f32, tex_rid, -1);
}

static std::string color_hex_u32(uint32_t rgb) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X", rgb & 0xFFFFFFu);
    return std::string(buf);
}

static std::string war_goal_ru_local(const std::string &g) {
    if (g == "annex_all" || g == "annex") return "Полная аннексия";
    if (g == "puppet" || g == "colony") return "Вассализация";
    if (g == "reparations") return "Репарации и унижение";
    if (g == "liberate_cores" || g == "liberate") return "Освобождение территорий";
    if (g == "conquer_region" || g == "conquest") return "Завоевание региона";
    if (g == "regime") return "Смена режима";
    return "Завоевание региона";
}

} // namespace

// ======================= FAST PTRCALL BRIDGE QUERIES =======================

Dictionary PixelWarSim::make_unit_dict(const UnitData &u) const {
    static const StringName k_id("id");
    static const StringName k_cid("country_id");
    static const StringName k_type("type");
    static const StringName k_model("model");
    static const StringName k_dom("domain");
    static const StringName k_x("x");
    static const StringName k_y("y");
    static const StringName k_tx("tx");
    static const StringName k_ty("ty");
    static const StringName k_hp("hp");
    static const StringName k_mhp("max_hp");
    static const StringName k_org("org");
    static const StringName k_morg("max_org");
    static const StringName k_sup("supply");
    static const StringName k_cbt("in_combat");
    static const StringName k_enc("encircled");
    static const StringName k_las("lasso_order_id");
    static const StringName k_gbid("garrison_base_id");
    static const StringName k_hbid("heading_to_base_id");
    static const StringName k_tuid("target_unit_id");
    static const StringName k_cst("combat_state");
    static const StringName k_fang("facing_angle");
    static const StringName k_wt("weapon_type");
    static const StringName k_fr("fire_range");
    static const StringName k_cf("combat_fatigue");
    static const StringName k_am("air_mission");
    static const StringName k_aa("air_ammo");
    static const StringName k_af("air_fuel");
    static const StringName k_nm("naval_mission");
    static const StringName k_es("embarked_ship_id");
    static const StringName k_et("escort_target_id");
    static const StringName k_tr("trade_route_id");
    static const StringName k_cc("cargo_count");
    static const StringName k_eown("expeditionary_owner_id");
    static const StringName k_ehst("expeditionary_host_id");
    static const StringName k_emod("expeditionary_mode");

    Dictionary d;
    d[k_id] = static_cast<int64_t>(u.id);
    d[k_cid] = u.country_id;
    d[k_type] = String::utf8(u.type_id.c_str());
    d[k_model] = String::utf8(u.model_name.c_str());
    d[k_dom] = u.domain;
    d[k_x] = u.x;
    d[k_y] = u.y;
    d[k_tx] = u.target_x;
    d[k_ty] = u.target_y;
    d[k_hp] = u.hp;
    d[k_mhp] = u.max_hp;
    d[k_org] = u.org;
    d[k_morg] = u.max_org;
    d[k_sup] = u.supply;
    d[k_cbt] = u.in_combat;
    d[k_enc] = u.encircled;
    d[k_las] = u.lasso_order_id;
    d[k_gbid] = u.garrison_base_id;
    d[k_hbid] = u.heading_to_base_id;
    d[k_tuid] = static_cast<int64_t>(u.target_unit_id);
    d[k_cst] = static_cast<int32_t>(u.combat_state);
    d[k_fang] = u.facing_angle;
    d[k_wt] = static_cast<int32_t>(u.weapon_type);
    d[k_fr] = u.fire_range;
    d[k_cf] = u.combat_fatigue;
    d[k_am] = static_cast<int32_t>(u.air_mission);
    d[k_aa] = u.air_ammo;
    d[k_af] = u.air_fuel;
    d[k_nm] = static_cast<int32_t>(u.naval_mission);
    d[k_es] = static_cast<int64_t>(u.embarked_ship_id);
    d[k_et] = static_cast<int64_t>(u.escort_target_id);
    d[k_tr] = u.trade_route_id;
    d[k_cc] = u.cached_cargo_count;
    d[k_eown] = u.expeditionary_owner_id;
    d[k_ehst] = u.expeditionary_host_id;
    d[k_emod] = static_cast<int32_t>(u.expeditionary_mode);
    return d;
}

Dictionary PixelWarSim::get_hud_fast_snapshot(int32_t country_id) const {
    static const StringName k_id("id");
    static const StringName k_iso("iso");
    static const StringName k_name("name");
    static const StringName k_fl_lay("flag_layout");
    static const StringName k_fl_c1("flag_c1");
    static const StringName k_fl_c2("flag_c2");
    static const StringName k_fl_c3("flag_c3");
    static const StringName k_fl_emb("flag_emblem");
    static const StringName k_treasury("treasury");
    static const StringName k_daily_inc("daily_income");
    static const StringName k_gdp("gdp");
    static const StringName k_oil("oil");
    static const StringName k_steel("steel");
    static const StringName k_tungsten("tungsten");
    static const StringName k_uranium("uranium");
    static const StringName k_power("power");
    static const StringName k_pop("population");
    static const StringName k_civ_pop("civilian_population");
    static const StringName k_manpower("manpower");
    static const StringName k_army_pers("army_personnel");
    static const StringName k_housing("housing_capacity");
    static const StringName k_pend_mob("pending_mobilization");
    static const StringName k_mob_days("mobilization_days_left");
    static const StringName k_mob_ratio("mobilization_ratio_pct");
    static const StringName k_mob_fpen("mobilization_factory_penalty_pct");
    static const StringName k_stab("stability");
    static const StringName k_hap("happiness");
    static const StringName k_pp("political_power");
    static const StringName k_ucnt("unit_count");
    static const StringName k_suplim("supply_limit");
    static const StringName k_upk("army_upkeep_daily");
    static const StringName k_aoil("army_oil_daily");
    static const StringName k_overpen("over_supply_penalty_pct");
    static const StringName k_nt("nukes_tactical");
    static const StringName k_ns("nukes_strategic");
    static const StringName k_milfac("mil_factories_total");
    static const StringName k_uprod_cnt("unit_prod_count");
    static const StringName k_uprod_cap("unit_prod_cap");
    static const StringName k_war_det("war_details");
    static const StringName k_goal_ru("goal_ru");
    static const StringName k_date("date");
    static const StringName k_active_wars("active_wars");
    static const StringName k_cap_x("cap_x");
    static const StringName k_cap_y("cap_y");
    static const StringName k_act_res("active_research");
    static const StringName k_act_res_by("active_research_by");
    static const StringName k_res_prog("research_progress");
    static const StringName k_res_cost("research_cost");
    static const StringName k_cvar_cnt("custom_variants_count");
    static const StringName k_mtrade_inc("maritime_trade_income");
    static const StringName k_mtrade_cnt("active_trade_routes");

    Dictionary d;
    const CountryData *cp = get_country_ptr(country_id);
    if (!cp) return d;
    const CountryData &c = *cp;

    // Single contiguous linear pass over dense units for 100% live exact army numbers (~0.005 ms)
    int32_t u_cnt = 0;
    int64_t army_pers = 0;
    double base_upk = 0.0;
    double oil_need_d = 0.0;
    const bool at_war = !c.wars_with.empty();
    for (const UnitData &u : units.dense()) {
        if (u.country_id != country_id || u.hp <= 0.0f) continue;
        u_cnt++;
        double hp_frac = std::clamp(static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)), 0.05, 1.0);
        int64_t p_full = (u.personnel_count > 0) ? static_cast<int64_t>(u.personnel_count) : u.cached_manpower_cost;
        army_pers += static_cast<int64_t>(std::llround(static_cast<double>(p_full) * hp_frac));
        double field_up_m = at_war ? (u.in_combat ? 1.12 : 0.82) : 0.42;
        if (u.domain == 0 && !u.cached_is_armor) {
            double gdp_p10m = std::max(1.0, c.gdp_billions) / std::max(0.25, static_cast<double>(std::max<int64_t>(1, c.total_population)) / 10000000.0);
            double wage_m = std::clamp(std::pow(gdp_p10m / 120.0, 0.28), 0.36, 1.15);
            field_up_m *= wage_m;
        }
        const double gar_upk_m = (u.garrison_base_id > 0) ? (field_up_m * 0.55) : field_up_m;
        double gar_oil_m = at_war ? 0.72 : 0.38;
        if (u.garrison_base_id > 0) gar_oil_m = 0.22;
        else if (u.in_combat || (u.domain == 1 && u.air_mission >= 1 && u.air_mission <= 3)) gar_oil_m = 2.20;
        else if (u.combat_state == static_cast<uint8_t>(UnitCombatState::MOVING) ||
                 u.combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT) ||
                 (u.domain == 2 && u.naval_mission != static_cast<uint8_t>(NavalMission::IDLE))) gar_oil_m = 1.45;
        base_upk += u.cached_daily_upkeep * gar_upk_m;
        oil_need_d += u.cached_daily_oil * gar_oil_m;
    }
    const int32_t sup_limit = (sandbox.enabled && sandbox.unlimited_supply_cap) ? 9999 : std::clamp(c.cached_supply_limit, 8, 420);
    const int32_t mil_total = c.cached_mil_factories;
    double army_upk = (sandbox.enabled && sandbox.free_army_upkeep) ? 0.0 : base_upk;
    if (!(sandbox.enabled && sandbox.free_army_upkeep) && u_cnt > sup_limit) {
        double excess = static_cast<double>(u_cnt - sup_limit) / static_cast<double>(std::max(1, sup_limit));
        army_upk *= (1.0 + excess * 2.5);
    }
    const double over_pen = (u_cnt > sup_limit)
        ? (static_cast<double>(u_cnt - sup_limit) / static_cast<double>(std::max(1, sup_limit)) * 100.0)
        : 0.0;

    int32_t prod_cnt = 0;
    for (const auto &po : unit_production_queue) {
        if (po.country_id == country_id) prod_cnt++;
    }

    const int64_t civ_pop = std::max<int64_t>(0, c.total_population - c.manpower - army_pers);
    const double mob_pct = (static_cast<double>(c.manpower + army_pers + c.pending_mobilization) /
                            std::max<double>(1.0, static_cast<double>(c.total_population))) * 100.0;
    const double fac_pen = std::clamp(std::max(0.0, (mob_pct - 3.0) * 1.72), 0.0, 38.0);

    d[k_id] = c.id;
    d[k_iso] = String::utf8(c.iso_code.c_str());
    d[k_name] = String::utf8(c.name.c_str());
    d[k_fl_lay] = String::utf8(c.flag_layout.c_str());
    d[k_fl_c1] = String::utf8(color_hex_u32(c.flag_c1).c_str());
    d[k_fl_c2] = String::utf8(color_hex_u32(c.flag_c2).c_str());
    d[k_fl_c3] = String::utf8(color_hex_u32(c.flag_c3).c_str());
    d[k_fl_emb] = String::utf8(c.flag_emblem.c_str());
    d["flag_emblem_color"] = String::utf8(color_hex_u32(c.flag_emblem_color).c_str());
    d["flag_emblem_outline"] = c.flag_emblem_outline;
    d["flag_emblem_scale"] = c.flag_emblem_scale;
    d["flag_emblem_pos_x"] = c.flag_emblem_pos_x;
    d["flag_emblem_pos_y"] = c.flag_emblem_pos_y;
    d["map_flag_overlay"] = c.map_flag_overlay;
    d["attack_mode"] = static_cast<int32_t>(c.attack_mode);
    d["alliance_id"] = c.alliance_id;
    if (c.alliance_id > 0 && alliances.count(c.alliance_id)) {
        const AllianceData &al = alliances.at(c.alliance_id);
        d["alliance_name"] = String::utf8(al.name.c_str());
        d["alliance_tag"] = String::utf8(al.tag.c_str());
        d["alliance_language"] = String::utf8(al.official_language.c_str());
        d["alliance_currency_code"] = String::utf8(al.currency_code.c_str());
        d["union_currency_active"] = al.has_shared_currency();
    } else {
        d["alliance_name"] = String("");
        d["alliance_tag"] = String("");
        d["alliance_language"] = String("");
        d["alliance_currency_code"] = String("");
        d["union_currency_active"] = false;
    }
    d["has_custom_flag"] = c.has_custom_flag;
    d["cosmetic_tag"] = String::utf8(c.cosmetic_tag.c_str());
    d["flag_atlas_version"] = static_cast<int64_t>(flag_atlas_version);
    d[k_treasury] = c.treasury;
    d[k_daily_inc] = c.daily_income;
    d[k_gdp] = c.gdp_billions;
    d[k_oil] = c.res_oil;
    d[k_steel] = c.res_steel;
    d[k_tungsten] = c.res_tungsten;
    d[k_uranium] = c.res_uranium;
    d[k_power] = c.res_power;
    d[k_pop] = c.total_population;
    d[k_civ_pop] = civ_pop;
    d[k_manpower] = c.manpower;
    d[k_army_pers] = army_pers;
    d[k_housing] = c.housing_capacity;
    d[k_pend_mob] = c.pending_mobilization;
    d[k_mob_days] = c.mobilization_days_left;
    d[k_mob_ratio] = std::round(mob_pct * 100.0) / 100.0;
    d[k_mob_fpen] = std::round(fac_pen * 10.0) / 10.0;
    d[k_stab] = c.stability;
    d[k_hap] = c.happiness;
    d[k_pp] = c.political_power;
    d[k_ucnt] = u_cnt;
    d[k_suplim] = sup_limit;
    d[k_upk] = std::round(army_upk * 10.0) / 10.0;
    d[k_aoil] = std::round(oil_need_d * 10.0) / 10.0;
    d[k_overpen] = std::round(over_pen * 10.0) / 10.0;
    d[k_nt] = c.nukes_tactical;
    d[k_ns] = c.nukes_strategic;
    d[k_milfac] = mil_total;
    d[k_uprod_cnt] = prod_cnt;
    d[k_uprod_cap] = std::clamp(std::max(2, mil_total / 3 + 2), 2, 18);
    d[k_cap_x] = c.cap_x;
    d[k_cap_y] = c.cap_y;
    d[k_act_res] = String::utf8(c.active_research_id.c_str());
    d[k_act_res_by] = String::utf8(c.active_research_by.c_str());
    d[k_res_prog] = c.research_progress;
    double req_cost = 100.0;
    if (!c.active_research_id.empty()) {
        auto tit = tech_index.find(c.active_research_id);
        if (tit != tech_index.end()) req_cost = tech_catalog[tit->second].cost;
    }
    d[k_res_cost] = req_cost;
    d[k_cvar_cnt] = static_cast<int32_t>(c.custom_variants.size());
    d[k_mtrade_inc] = std::round(c.cached_maritime_trade_income * 10.0) / 10.0;
    d[k_mtrade_cnt] = c.cached_active_trade_routes;

    Array war_details;
    for (int32_t w : c.wars_with) {
        const CountryData *wcp = get_country_ptr(w);
        if (!wcp) continue;
        Dictionary wd;
        wd[k_id] = w;
        wd[k_name] = String::utf8(wcp->name.c_str());
        const WarRecord *wr = find_war_between(c.id, w);
        if (wr) {
            wd["war_id"] = wr->id;
            wd[k_goal_ru] = String::utf8(format_war_goal_short_ru(wr->goal_data).c_str());
            wd["goal_type"] = static_cast<int32_t>(wr->goal_data.type);
            wd["goal_progress"] = std::round(wr->goal_data.war_goal_progress * 10.0f) / 10.0f;
            wd["required_warscore"] = wr->goal_data.required_warscore;
            PackedInt32Array trids;
            for (int32_t rid : wr->goal_data.target_region_ids) trids.append(rid);
            wd["target_region_ids"] = trids;
        } else {
            auto git = c.war_goals.find(w);
            std::string g = (git != c.war_goals.end()) ? git->second : "conquer_region";
            wd[k_goal_ru] = String::utf8(war_goal_ru_local(g).c_str());
        }
        war_details.append(wd);
    }
    d[k_war_det] = war_details;

    char date_buf[32];
    std::snprintf(date_buf, sizeof(date_buf), "%02d.%02d.%04d", game_day, game_month, game_year);
    d[k_date] = String::utf8(date_buf);

    // Deterministic sub-day time, season & capital weather summary for compact HUD strip
    float cap_lh = 12.0f;
    const DayPhase cap_dp = compute_day_phase_at(c.cap_x, c.cap_y, &cap_lh, nullptr);
    const SeasonType cap_sn = compute_season_at_lat(compute_latitude_deg(c.cap_y), game_month, game_day);
    const WeatherCell &cap_wc = get_weather_cell_at(c.cap_x, c.cap_y);
    char hr_buf[16];
    const int32_t lh_i = std::clamp(static_cast<int32_t>(std::floor(cap_lh)), 0, 23);
    std::snprintf(hr_buf, sizeof(hr_buf), "%02d:00", lh_i);
    static const char *kPhaseKeys[] = {"dawn", "day", "dusk", "night"};
    static const char *kPhaseRu[] = {"Утро", "День", "Вечер", "Ночь"};
    static const char *kSeasonKeys[] = {"winter", "spring", "summer", "autumn", "dry_tropic", "wet_tropic"};
    static const char *kSeasonRu[] = {"Зима", "Весна", "Лето", "Осень", "Сухой сезон", "Сезон дождей"};
    static const char *kWeatherKeys[] = {"clear", "cloudy", "rain", "storm", "snow", "blizzard", "fog", "dust_heat"};
    static const char *kWeatherRu[] = {"Ясно", "Облачно", "Дождь", "Гроза", "Снег", "Метель", "Туман", "Жара/Пыль"};
    const size_t dp_i = std::min<size_t>(static_cast<size_t>(cap_dp), 3u);
    const size_t sn_i = std::min<size_t>(static_cast<size_t>(cap_sn), 5u);
    const size_t wt_i = std::min<size_t>(static_cast<size_t>(cap_wc.weather_type), 7u);
    const float wx_ms = static_cast<float>(cap_wc.wind_x_q) * 0.25f;
    const float wy_ms = static_cast<float>(cap_wc.wind_y_q) * 0.25f;
    d["world_hour"] = static_cast<int32_t>(world_hour);
    d["local_hour"] = lh_i;
    d["local_hour_str"] = String::utf8(hr_buf);
    d["day_phase"] = String(kPhaseKeys[dp_i]);
    d["day_phase_ru"] = String::utf8(kPhaseRu[dp_i]);
    d["season"] = String(kSeasonKeys[sn_i]);
    d["season_ru"] = String::utf8(kSeasonRu[sn_i]);
    d["cap_weather"] = String(kWeatherKeys[wt_i]);
    d["cap_weather_ru"] = String::utf8(kWeatherRu[wt_i]);
    d["cap_temp_c"] = static_cast<int32_t>(cap_wc.temp_c);
    d["cap_wind_ms"] = std::round(std::sqrt(wx_ms * wx_ms + wy_ms * wy_ms) * 10.0f) / 10.0f;

    int32_t war_pairs = 0;
    for (const CountryData *oc : countries_dense) {
        if (oc->alive) war_pairs += static_cast<int32_t>(oc->wars_with.size());
    }
    d[k_active_wars] = war_pairs / 2;
    return d;
}

Array PixelWarSim::pop_recent_events_for_player(int32_t player_cid) {
    static const StringName k_cat("category");
    static const StringName k_msg("message");
    static const StringName k_date("date");
    static const StringName k_x("x");
    static const StringName k_y("y");
    static const StringName k_fx("from_x");
    static const StringName k_fy("from_y");
    static const StringName k_aid("actor_id");
    static const StringName k_tid("target_id");
    static const StringName k_ef("extra_flag");
    static const StringName k_imp("important");

    Array arr;
    if (recent_events.empty()) return arr;
    arr.resize(static_cast<int64_t>(recent_events.size()));

    char cur_date_buf[32];
    std::snprintf(cur_date_buf, sizeof(cur_date_buf), "%02d.%02d.%04d", game_day, game_month, game_year);
    String cur_date_s = String::utf8(cur_date_buf);

    for (size_t i = 0; i < recent_events.size(); ++i) {
        const SimEvent &e = recent_events[i];
        bool is_imp = (e.actor_id == player_cid || e.target_id == player_cid);
        if (!is_imp && player_cid > 0) {
            if ((get_diplo_flags(player_cid, e.actor_id) & DIPLO_ALLY) != 0u ||
                (get_diplo_flags(player_cid, e.target_id) & DIPLO_ALLY) != 0u) {
                is_imp = true;
            }
        }
        if (!is_imp) {
            const std::string &cat = e.category;
            if (cat == "save" || cat == "network" || cat == "nuke" || cat == "nuke_intercepted" || cat == "border_blocked") {
                is_imp = true;
            } else if (cat == "war" || cat == "peace" || cat == "capture" || cat == "diplo_alliance" || cat == "unification" || cat == "colony") {
                if ((get_diplo_flags(player_cid, e.actor_id) & DIPLO_NEIGHBOR) != 0u ||
                    (get_diplo_flags(player_cid, e.target_id) & DIPLO_NEIGHBOR) != 0u) {
                    is_imp = true;
                }
            }
        }

        Dictionary d;
        d[k_cat] = String::utf8(e.category.c_str());
        d[k_msg] = String::utf8(e.message.c_str());
        d[k_date] = e.date_str.empty() ? cur_date_s : String::utf8(e.date_str.c_str());
        d[k_x] = e.x;
        d[k_y] = e.y;
        d[k_fx] = e.from_x;
        d[k_fy] = e.from_y;
        d[k_aid] = e.actor_id;
        d[k_tid] = e.target_id;
        d[k_ef] = e.extra_flag;
        d[k_imp] = is_imp;
        arr[static_cast<int64_t>(i)] = d;
    }
    recent_events.clear();
    return arr;
}

Dictionary PixelWarSim::get_country_hover_info(int32_t cid, int32_t rid) const {
    static const StringName k_cname("country_name");
    static const StringName k_rname("region_name");
    static const StringName k_city("city");
    static const StringName k_pop("population");
    static const StringName k_bunk("bunkers");
    static const StringName k_aa("aa_batteries");
    Dictionary d;
    const CountryData *cp = get_country_ptr(cid);
    if (!cp) return d;
    d[k_cname] = String::utf8(cp->name.c_str());
    const RegionData *rp = get_region_ptr(rid);
    if (rp) {
        d[k_rname] = String::utf8(rp->name.c_str());
        d[k_city] = String::utf8(rp->city_name.c_str());
        d[k_pop] = rp->population;
        d[k_bunk] = rp->bunkers;
        d[k_aa] = rp->aa_batteries;
    } else {
        d[k_rname] = String("");
        d[k_city] = String("");
        d[k_pop] = static_cast<int64_t>(0);
        d[k_bunk] = 0;
        d[k_aa] = 0;
    }
    return d;
}

bool PixelWarSim::is_country_ally_with_player(int32_t cid) const {
    return are_allies(human_country_id, cid);
}

PackedVector2Array PixelWarSim::get_region_coords_by_ids(const PackedInt32Array &region_ids) const {
    PackedVector2Array out;
    out.resize(region_ids.size());
    int64_t n = 0;
    for (int64_t i = 0; i < region_ids.size(); ++i) {
        const RegionData *rp = get_region_ptr(region_ids[i]);
        if (rp) {
            out.set(n++, Vector2(rp->cx, rp->cy));
        }
    }
    out.resize(n);
    return out;
}

PackedInt64Array PixelWarSim::get_regions_and_bases_version() const {
    PackedInt64Array out;
    out.resize(2);
    out.set(0, static_cast<int64_t>(regions_version));
    out.set(1, static_cast<int64_t>(bases_version));
    return out;
}

Vector2 PixelWarSim::get_closest_battle_to(const Vector2 &world_pos, float map_scale) const {
    float best_d2 = 1e30f;
    Vector2 best(0.0f, 0.0f);
    const float ms = std::max(0.001f, map_scale);
    const float wgx = wrap_x(world_pos.x / ms);
    const float wgy = world_pos.y / ms;
    for (const auto &bkv : active_battles) {
        const BattleData &b = bkv.second;
        const float dx = wrap_dx(wgx, b.x) * ms;
        const float dy = (b.y - wgy) * ms;
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = Vector2(b.x, b.y);
        }
    }
    return best;
}

Array PixelWarSim::get_player_lasso_orders(int32_t country_id) const {
    static const StringName k_id("id");
    static const StringName k_cid("country_id");
    static const StringName k_arrow("arrow_mode");
    static const StringName k_pts("points");
    static const StringName k_ox("origin_x");
    static const StringName k_oy("origin_y");
    static const StringName k_tx("target_cx");
    static const StringName k_ty("target_cy");
    static const StringName k_rem("remaining_cells");
    static const StringName k_init("initial_cells");
    Array arr;
    for (const auto &lkv : lasso_orders) {
        const LassoOrder &o = lkv.second;
        if (!o.active || o.country_id != country_id) continue;
        Dictionary d;
        d[k_id] = o.id;
        d[k_cid] = o.country_id;
        d[k_arrow] = o.arrow_mode;
        d["attack_mode"] = static_cast<int32_t>(o.attack_mode);
        d[k_ox] = o.origin_x;
        d[k_oy] = o.origin_y;
        d[k_tx] = o.target_cx;
        d[k_ty] = o.target_cy;
        d[k_rem] = static_cast<int32_t>(o.target_cells.size());
        d[k_init] = o.initial_cell_count;
        PackedVector2Array pts;
        pts.resize(static_cast<int64_t>(o.poly_x.size()));
        for (size_t i = 0; i < o.poly_x.size(); ++i) {
            pts.set(static_cast<int64_t>(i), Vector2(o.poly_x[i], o.poly_y[i]));
        }
        d[k_pts] = pts;
        arr.append(d);
    }
    return arr;
}

PackedInt64Array PixelWarSim::filter_alive_open_units(const PackedInt64Array &unit_ids) const {
    PackedInt64Array out;
    if (unit_ids.is_empty()) return out;
    out.resize(unit_ids.size());
    int64_t n = 0;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        const int64_t raw = unit_ids[i];
        if (raw <= 0) continue;
        const UnitData *up = units.find_ptr(static_cast<uint64_t>(raw));
        if (up && up->hp > 0.0f && up->garrison_base_id == 0 && up->embarked_ship_id == 0) {
            out.set(n++, raw);
        }
    }
    out.resize(n);
    return out;
}

Array PixelWarSim::get_units_by_ids(const PackedInt64Array &unit_ids) const {
    Array arr;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        const int64_t raw = unit_ids[i];
        if (raw <= 0) continue;
        const UnitData *up = units.find_ptr(static_cast<uint64_t>(raw));
        if (up && up->hp > 0.0f && up->garrison_base_id == 0 && up->embarked_ship_id == 0) {
            arr.append(make_unit_dict(*up));
        }
    }
    return arr;
}

PackedInt64Array PixelWarSim::select_units_in_rect(int32_t player_cid, const Rect2 &world_rect, float map_scale) const {
    PackedInt64Array out;
    std::vector<int64_t> ids;
    ids.reserve(64);
    const float world_w = static_cast<float>(std::max(1, grid_w)) * map_scale;
    const int k_min = std::max(-2, static_cast<int>(std::floor(world_rect.position.x / world_w)));
    const int k_max = std::min(2, static_cast<int>(std::floor((world_rect.position.x + world_rect.size.x) / world_w)));
    for (const UnitData &u : units.dense()) {
        if (u.country_id != player_cid || u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) continue;
        const float ux = wrap_x(u.x) * map_scale;
        const float uy = u.y * map_scale;
        for (int k = k_min; k <= k_max; ++k) {
            if (world_rect.has_point(Vector2(ux + static_cast<float>(k) * world_w, uy))) {
                ids.push_back(static_cast<int64_t>(u.id));
                break;
            }
        }
    }
    out.resize(static_cast<int64_t>(ids.size()));
    for (size_t i = 0; i < ids.size(); ++i) {
        out.set(static_cast<int64_t>(i), ids[i]);
    }
    return out;
}

Dictionary PixelWarSim::pick_tactical_entity_at(const Vector2 &world_pos, float zoom, int32_t player_cid, bool rmb_base_only) const {
    Dictionary out;
    const float z = std::max(0.20f, zoom);
    const float inv_z = 1.0f / z;
    const float ms = (render_map_scale > 0.01f) ? render_map_scale : 1.0f;
    const float world_w = static_cast<float>(std::max(1, grid_w)) * ms;
    auto wdx = [&](float ax, float bx) -> float {
        float d = bx - ax;
        if (world_w > 1.0f) {
            d = std::fmod(d + world_w * 0.5f, world_w);
            if (d < 0.0f) d += world_w;
            d -= world_w * 0.5f;
        }
        return d;
    };

    if (rmb_base_only) {
        const float b_rad = 22.0f * inv_z;
        const float b_rad2 = b_rad * b_rad;
        for (const auto &rb : render_bases_hit) {
            if (rb.build_days_left > 0 || rb.owner_id != player_cid) continue;
            const float dx = wdx(world_pos.x, rb.wx);
            const float dy = rb.wy - world_pos.y;
            if (dx * dx + dy * dy <= b_rad2) {
                out["kind"] = String("base");
                out["id"] = rb.id;
                out["name"] = String::utf8(rb.name.c_str());
                return out;
            }
        }
        // Also detect friendly transport_ship for intuitive RMB amphibious boarding!
        for (const auto &st : render_stacks_hit) {
            if (st.country_id != player_cid || st.unit_ids.empty()) continue;
            const float dx = wdx(world_pos.x, st.wx);
            const float dy = st.wy - world_pos.y;
            if (dx * dx + dy * dy > b_rad2) continue;
            for (uint64_t uid : st.unit_ids) {
                const UnitData *up = units.find_ptr(uid);
                if (up && up->hp > 0.0f && up->cached_is_transport) {
                    out["kind"] = String("transport");
                    out["ship_id"] = static_cast<int64_t>(up->id);
                    out["cargo_count"] = up->cached_cargo_count;
                    return out;
                }
            }
        }
        return out;
    }

    // 0. Military Bases (any owner -> opens base dialog)
    {
        const float b_rad = 18.0f * inv_z;
        const float b_rad2 = b_rad * b_rad;
        for (const auto &rb : render_bases_hit) {
            const float dx = wdx(world_pos.x, rb.wx);
            const float dy = rb.wy - world_pos.y;
            if (dx * dx + dy * dy <= b_rad2) {
                out["kind"] = String("base");
                out["id"] = rb.id;
                return out;
            }
        }
    }

    // 1. Player Airbase Wing Badges
    Vector2 canon_pos(world_pos.x, world_pos.y);
    if (world_w > 1.0f) {
        canon_pos.x = std::fmod(canon_pos.x, world_w);
        if (canon_pos.x < 0.0f) canon_pos.x += world_w;
    }
    for (const auto &ab : render_airbases_hit) {
        if (ab.country_id != player_cid) continue;
        Rect2 g = ab.rect.grow(4.0f * inv_z);
        bool hit_ab = g.has_point(canon_pos) ||
                      g.has_point(Vector2(canon_pos.x - world_w, canon_pos.y)) ||
                      g.has_point(Vector2(canon_pos.x + world_w, canon_pos.y));
        if (hit_ab) {
            PackedInt64Array uids;
            Array uarr;
            for (uint64_t uid : ab.unit_ids) {
                const UnitData *up = units.find_ptr(uid);
                if (!up || up->hp <= 0.0f) continue;
                uids.append(static_cast<int64_t>(uid));
                uarr.append(make_unit_dict(*up));
            }
            if (!uids.is_empty()) {
                out["kind"] = String("airbase");
                out["unit_ids"] = uids;
                out["units"] = uarr;
                return out;
            }
        }
    }

    // 2. Closest Player Corps Stack
    const RenderedStackHit *best_st = nullptr;
    float best_d2 = (18.0f * inv_z) * (18.0f * inv_z);
    for (const auto &st : render_stacks_hit) {
        if (st.country_id != player_cid) continue;
        const float dx = wdx(world_pos.x, st.wx);
        const float dy = st.wy - world_pos.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_st = &st;
        }
    }
    if (best_st) {
        PackedInt64Array uids;
        Array uarr;
        for (uint64_t uid : best_st->unit_ids) {
            const UnitData *up = units.find_ptr(uid);
            if (!up || up->hp <= 0.0f) continue;
            uids.append(static_cast<int64_t>(uid));
            uarr.append(make_unit_dict(*up));
        }
        if (!uids.is_empty()) {
            out["kind"] = String("stack");
            out["unit_ids"] = uids;
            out["units"] = uarr;
            return out;
        }
    }

    return out;
}

// ======================= DIRECT C++ RENDERINGSERVER BATCHED RENDERER =======================

void PixelWarSim::render_init_atlases(const RID &sprite_atlas_rid,
                                      const PackedVector2Array &sprite_uv_min,
                                      const PackedVector2Array &sprite_uv_max,
                                      const RID &flag_atlas_rid,
                                      const PackedInt32Array &flag_cids,
                                      const PackedVector2Array &flag_uv_min,
                                      const PackedVector2Array &flag_uv_max,
                                      const Ref<Font> &font) {
    render_sprite_atlas_rid = sprite_atlas_rid;
    for (int i = 0; i < 24; ++i) {
        if (i < sprite_uv_min.size() && i < sprite_uv_max.size()) {
            const Vector2 mn = sprite_uv_min[i];
            const Vector2 mx = sprite_uv_max[i];
            render_sprite_uvs[i] = {mn.x, mn.y, mx.x, mx.y, (mx.x > mn.x && mx.y > mn.y)};
        } else {
            render_sprite_uvs[i] = {0, 0, 0, 0, false};
        }
    }

    render_flag_atlas_rid = flag_atlas_rid;
    int32_t max_cid = 0;
    for (int64_t i = 0; i < flag_cids.size(); ++i) {
        if (flag_cids[i] > max_cid) max_cid = flag_cids[i];
    }
    render_flag_uvs.assign(static_cast<size_t>(std::max(0, max_cid) + 1), RenderAtlasRect{});
    const int64_t fn = std::min<int64_t>(flag_cids.size(), std::min<int64_t>(flag_uv_min.size(), flag_uv_max.size()));
    for (int64_t i = 0; i < fn; ++i) {
        const int32_t cid = flag_cids[i];
        if (cid > 0 && static_cast<size_t>(cid) < render_flag_uvs.size()) {
            const Vector2 mn = flag_uv_min[i];
            const Vector2 mx = flag_uv_max[i];
            render_flag_uvs[static_cast<size_t>(cid)] = {mn.x, mn.y, mx.x, mx.y, (mx.x > mn.x && mx.y > mn.y)};
        }
    }

    render_font = font;
    render_last_drawn_tick = UINT64_MAX;
    render_last_had_motion = true;
}

void PixelWarSim::render_reset_visuals() {
    render_unit_vis.clear();
    render_tracers.clear();
    render_explosions.clear();
    render_wrecks.clear();
    render_nuke_clouds.clear();
    render_ship_wakes.clear();
    render_sea_creatures.clear();
    render_bases_hit.clear();
    render_airbases_hit.clear();
    render_stacks_hit.clear();
    render_megacities.clear();
    render_megacities_ver = 0;
    render_last_drawn_tick = UINT64_MAX;
    render_last_kin_version = 0;
    render_kinematics_version++;
    render_last_had_motion = true;
}

void PixelWarSim::render_set_sea_quality(int32_t q) {
    render_sea_quality = std::clamp(q, 0, 2);
    if (render_sea_quality == 0) {
        render_ship_wakes.clear();
        render_sea_creatures.clear();
    } else if (render_sea_quality == 1) {
        render_sea_creatures.clear();
    }
    render_last_had_motion = true;
}

void PixelWarSim::feed_unit_vis_net_state(const UnitData &u, float real_vx, float real_vy, bool in_aoi) {
    if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) return;
    const float ms = (render_map_scale > 0.01f) ? render_map_scale : 1.0f;
    const float sx = wrap_x(u.x) * ms;
    const float sy = u.y * ms;
    const float vx_w = real_vx * ms;
    const float vy_w = real_vy * ms;
    const float snap_thresh_sq = (80.0f * ms) * (80.0f * ms);

    UnitVisState *vs = render_unit_vis.find_ptr(u.id);
    if (!vs) {
        UnitVisState nv;
        nv.id = u.id;
        nv.x = sx;
        nv.y = sy;
        nv.srv_x = sx;
        nv.srv_y = sy;
        nv.vx = vx_w;
        nv.vy = vy_w;
        nv.err_x = 0.0f;
        nv.err_y = 0.0f;
        nv.extrap_elapsed = 0.0f;
        nv.facing_angle = u.facing_angle;
        nv.target_facing = u.facing_angle;
        nv.fx = std::cos(u.facing_angle);
        nv.fy = std::sin(u.facing_angle);
        nv.has_net_kin = true;
        nv.last_hp = u.hp;
        nv.seen_gen = render_vis_gen;
        render_unit_vis.insert_or_assign(std::move(nv));
        return;
    }

    // Cylindrical shortest-path delta -> ZERO cross-planet jump when crossing the 180 deg Pacific seam!
    const float dx = wrap_dx(vs->x / ms, sx / ms) * ms;
    const float dy = sy - vs->y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > snap_thresh_sq) {
        vs->x = sx;
        vs->y = sy;
        vs->err_x = 0.0f;
        vs->err_y = 0.0f;
    } else {
        // C0-continuous correction: absorb entire wrapped delta into err_x/y -> 0.000 px jump at packet arrival!
        vs->err_x = -dx;
        vs->err_y = vs->y - sy;
        if (in_aoi) {
            const float z_cur = std::max(0.20f, render_last_zoom > 0.0f ? render_last_zoom : 1.0f);
            const float err_px = std::sqrt(vs->err_x * vs->err_x + vs->err_y * vs->err_y) * z_cur;
            net_err_accum_px += static_cast<double>(err_px);
            net_err_samples++;
            if (err_px > net_err_window_max_px) net_err_window_max_px = err_px;
        }
    }
    vs->srv_x = sx;
    vs->srv_y = sy;
    vs->vx = vx_w;
    vs->vy = vy_w;
    vs->extrap_elapsed = 0.0f;
    vs->target_facing = u.facing_angle;
    vs->has_net_kin = true;
    // Once authoritative host starts moving unit, seamlessly hand off from local order prediction
    if (vs->pred_ttl > 0.0f && (vx_w * vx_w + vy_w * vy_w > 0.01f)) {
        vs->pred_ttl = 0.0f;
    }
    if (u.hp < vs->last_hp - 0.15f) {
        vs->hit_flash = 1.0f;
    }
    vs->last_hp = u.hp;
    vs->seen_gen = render_vis_gen;
}

void PixelWarSim::predict_local_unit_move(int32_t country_id, const PackedInt64Array &unit_ids, float tx, float ty) {
    if (!initialized || unit_ids.is_empty() || !std::isfinite(tx) || !std::isfinite(ty)) return;
    const float ms = (render_map_scale > 0.01f) ? render_map_scale : 1.0f;
    const float raw_tx = wrap_x(tx);
    const float raw_ty = clamp_y(ty);
    const float tx_w = raw_tx * ms;
    const float ty_w = raw_ty * ms;
    const float sc = grid_scale_factor();
    const float eff_tps = (client_game_speed > 0) ? std::clamp(net_client_eff_tps, 8.0f, 60.0f) : 0.0f;

    bool any_pred = false;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        if (unit_ids[i] <= 0) continue;
        UnitData *up = units.find_ptr(static_cast<uint64_t>(unit_ids[i]));
        if (!up || up->country_id != country_id || up->hp <= 0.0f ||
            up->garrison_base_id > 0 || up->embarked_ship_id > 0) {
            continue;
        }
        // Set visual target immediately for instant order line feedback (target_x/y is NOT part of SyncBeacon hash!)
        up->target_x = raw_tx;
        up->target_y = raw_ty;

        UnitVisState *vs = render_unit_vis.find_ptr(up->id);
        if (!vs) {
            UnitVisState nv;
            nv.id = up->id;
            nv.x = up->x * ms;
            nv.y = up->y * ms;
            nv.srv_x = nv.x;
            nv.srv_y = nv.y;
            nv.facing_angle = up->facing_angle;
            nv.target_facing = up->facing_angle;
            nv.fx = std::cos(up->facing_angle);
            nv.fy = std::sin(up->facing_angle);
            nv.has_net_kin = true;
            nv.last_hp = up->hp;
            nv.seen_gen = render_vis_gen;
            render_unit_vis.insert_or_assign(std::move(nv));
            vs = render_unit_vis.find_ptr(up->id);
        }
        if (!vs) continue;

        const float dx = wrap_dx(vs->x / ms, tx_w / ms) * ms;
        const float dy = ty_w - vs->y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > 1.5f * ms) {
            vs->target_facing = std::atan2(dy, dx);
            if (eff_tps > 0.1f) {
                // Find passable initial direction (direct or tangential along coast) so coastal orders respond on frame 1!
                const float base_ang = std::atan2(dy, dx);
                static constexpr float kAngOffsets[5] = {0.0f, 0.55f, -0.55f, 1.05f, -1.05f};
                float best_ang = base_ang;
                bool passable = (up->domain != 0);
                if (!passable) {
                    for (float ao : kAngOffsets) {
                        const float cand_a = base_ang + ao;
                        const float nx = up->x + std::cos(cand_a) * 1.4f;
                        const float ny = up->y + std::sin(cand_a) * 1.4f;
                        const int32_t cx = std::clamp(static_cast<int32_t>(std::round(nx)), 0, std::max(0, grid_w - 1));
                        const int32_t cy = std::clamp(static_cast<int32_t>(std::round(ny)), 0, std::max(0, grid_h - 1));
                        const size_t cidx = static_cast<size_t>(cy) * static_cast<size_t>(grid_w) + static_cast<size_t>(cx);
                        if (cidx < cell_terrain.size() && cell_terrain[cidx] != 0u) {
                            best_ang = cand_a;
                            passable = true;
                            break;
                        }
                    }
                }
                if (passable) {
                    vs->pred_tx = vs->x + std::cos(best_ang) * std::min(dist, 16.0f * ms);
                    vs->pred_ty = vs->y + std::sin(best_ang) * std::min(dist, 16.0f * ms);
                    vs->pred_ttl = 0.42f;
                    vs->pred_speed = std::clamp(static_cast<float>(up->speed) * sc * 0.50f * eff_tps * ms, 2.0f * ms, 42.0f * ms);
                    vs->has_net_kin = true;
                }
            }
            any_pred = true;
        }
    }
    if (any_pred) {
        render_kinematics_version++;
    }
}

void PixelWarSim::set_client_game_speed(int32_t spd) {
    client_game_speed = std::clamp(spd, 0, 5);
    if (client_game_speed == 0) {
        for (UnitVisState &vs : render_unit_vis.dense()) {
            vs.pred_ttl = 0.0f;
            vs.vx = 0.0f;
            vs.vy = 0.0f;
        }
    }
}

PackedVector2Array PixelWarSim::get_render_unit_positions(const PackedInt64Array &unit_ids) const {
    PackedVector2Array out;
    out.resize(unit_ids.size());
    const float ms = (render_map_scale > 0.01f) ? render_map_scale : 1.0f;
    for (int64_t i = 0; i < unit_ids.size(); ++i) {
        const int64_t raw = unit_ids[i];
        if (raw <= 0) {
            out.set(i, Vector2(0.0f, 0.0f));
            continue;
        }
        const uint64_t uid = static_cast<uint64_t>(raw);
        if (const UnitVisState *vs = render_unit_vis.find_ptr(uid)) {
            out.set(i, Vector2(vs->x, vs->y));
        } else if (const UnitData *up = units.find_ptr(uid)) {
            out.set(i, Vector2(up->x * ms, up->y * ms));
        } else {
            out.set(i, Vector2(0.0f, 0.0f));
        }
    }
    return out;
}

Dictionary PixelWarSim::get_mp_smoothness_telemetry() const {
    Dictionary d;
    d["visible_update_hz"] = net_vis_update_hz;
    d["avg_err_px"] = net_smooth_err_avg_px;
    d["max_err_px"] = net_smooth_err_max_px;
    d["client_eff_tps"] = net_client_eff_tps;
    d["host_eff_tps"] = host_effective_tps;
    return d;
}

void PixelWarSim::rebuild_render_megacities() {
    render_megacities.clear();
    render_megacities.reserve(256);
    for (const RegionData *rp : regions_dense) {
        if (rp->is_capital || rp->population >= 1500000LL) {
            render_megacities.push_back({rp->cx, rp->cy, rp->population, rp->is_capital});
        }
    }
    std::sort(render_megacities.begin(), render_megacities.end(), [](const RenderCityMarker &a, const RenderCityMarker &b) {
        if (a.is_capital != b.is_capital) return a.is_capital > b.is_capital;
        return a.pop > b.pop;
    });
    render_megacities_ver = regions_version;
}

PackedFloat32Array PixelWarSim::render_step_and_draw_tactical(const RID &canvas_item,
                                                              float delta,
                                                              float time_sec,
                                                              const Rect2 &cam_rect,
                                                              float zoom,
                                                              float map_scale,
                                                              int32_t player_cid,
                                                              const Vector2 &mouse_world,
                                                              const PackedInt64Array &selected_unit_ids,
                                                              bool force_redraw) {
    PackedFloat32Array audio_out;
    if (!initialized || !canvas_item.is_valid()) return audio_out;
    RenderingServer *rs = RenderingServer::get_singleton();
    if (!rs) return audio_out;

    const float z = std::max(0.20f, zoom);
    const float inv_z = 1.0f / z;
    const float dt = std::clamp(delta, 0.0f, 0.05f);
    const Vector2 cam_center = cam_rect.position + cam_rect.size * 0.5f;
    render_map_scale = map_scale;
    const float world_w = static_cast<float>(std::max(1, grid_w)) * map_scale;
    const int k_min = std::max(-2, static_cast<int>(std::floor(cam_rect.position.x / world_w)));
    const int k_max = std::min(2, static_cast<int>(std::floor((cam_rect.position.x + cam_rect.size.x) / world_w)));
    auto cam_has_wrap = [&](float wx, float wy, float pad = 0.0f) -> bool {
        if (wy < cam_rect.position.y - pad || wy > cam_rect.position.y + cam_rect.size.y + pad) return false;
        for (int k = k_min; k <= k_max; ++k) {
            const float sx = wx + static_cast<float>(k) * world_w;
            if (sx >= cam_rect.position.x - pad && sx <= cam_rect.position.x + cam_rect.size.x + pad) return true;
        }
        return false;
    };
    auto wrap_world_dx = [&](float ax, float bx) -> float {
        return wrap_dx(ax / map_scale, bx / map_scale) * map_scale;
    };

    // 1. Reconcile authoritative dense units -> render_unit_vis (ZERO Dictionaries, ZERO string hashing!)
    //    Triggered on BOTH sim_tick changes (SP/Host/Ch1) AND render_kinematics_version (Client Ch2 slices)!
    const auto &uvec = units.dense();
    const bool tick_changed = (sim_tick != render_last_drawn_tick) ||
                              (render_kinematics_version != render_last_kin_version) ||
                              force_redraw;
    const float snap_thresh_sq = (80.0f * map_scale) * (80.0f * map_scale);

    if (tick_changed || render_unit_vis.size() != uvec.size()) {
        render_vis_gen++;
        if (render_vis_gen == 0) render_vis_gen = 1;

        for (const UnitData &u : uvec) {
            if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) continue;
            const float sx = u.x * map_scale;
            const float sy = u.y * map_scale;
            const float fx = std::cos(u.facing_angle);
            const float fy = std::sin(u.facing_angle);
            UnitVisState *vs = render_unit_vis.find_ptr(u.id);
            if (!vs) {
                UnitVisState nv;
                nv.id = u.id;
                nv.x = sx;
                nv.y = sy;
                nv.srv_x = sx;
                nv.srv_y = sy;
                nv.facing_angle = u.facing_angle;
                nv.target_facing = u.facing_angle;
                nv.fx = fx;
                nv.fy = fy;
                nv.last_hp = u.hp;
                nv.seen_gen = render_vis_gen;
                render_unit_vis.insert_or_assign(std::move(nv));
            } else {
                if (!vs->has_net_kin) {
                    // Singleplayer & Host path (wrapped across 180 deg seam -> ZERO jump!)
                    const float dx = wrap_world_dx(vs->x, sx);
                    const float dy = sy - vs->y;
                    if (dx * dx + dy * dy > snap_thresh_sq) {
                        vs->x = sx;
                        vs->y = sy;
                    }
                    vs->srv_x = sx;
                    vs->srv_y = sy;
                    vs->target_facing = u.facing_angle;
                    vs->facing_angle = u.facing_angle;
                    vs->fx = fx;
                    vs->fy = fy;
                }
                if (u.hp < vs->last_hp - 0.15f) {
                    vs->hit_flash = 1.0f;
                }
                vs->last_hp = u.hp;
                vs->seen_gen = render_vis_gen;
            }
        }
        // Swap-and-pop prune dead or garrisoned visual states immediately
        for (size_t i = 0; i < render_unit_vis.size();) {
            if (render_unit_vis.dense()[i].seen_gen != render_vis_gen) {
                render_unit_vis.erase_at(i);
            } else {
                ++i;
            }
        }
    }

    // 2. Consume pending C++ combat VFX events directly in C++ (ZERO Dictionary allocations!)
    // Also collect at most 1 closest audible sound per weapon class (0..5) + 1 closest explosion!
    struct BestAudio {
        float d2 = 1e30f;
        float cx = 0.0f;
        float cy = 0.0f;
        bool valid = false;
    };
    BestAudio best_wf[8];
    BestAudio best_boom;
    BestAudio best_nuke_boom;
    BestAudio best_nuke_abm;

    if (!pending_fire_events.empty()) {
        for (const CombatFireEvent &fe : pending_fire_events) {
            Vector2 sp_w(wrap_x(fe.sx) * map_scale, fe.sy * map_scale);
            Vector2 hp_w(wrap_x(fe.hx) * map_scale, fe.hy * map_scale);
            if (!cam_has_wrap(sp_w.x, sp_w.y) && !cam_has_wrap(hp_w.x, hp_w.y)) continue;

            if (UnitVisState *sh = render_unit_vis.find_ptr(fe.shooter_id)) {
                sp_w.x = sh->x;
                sp_w.y = sh->y;
                sh->recoil = (fe.weapon_type >= 2 && fe.weapon_type <= 4) ? 2.0f
                           : ((fe.weapon_type == 6) ? 1.8f : ((fe.weapon_type == 1) ? 1.0f : 0.45f));
            }
            if (UnitVisState *tg = render_unit_vis.find_ptr(fe.target_id)) {
                hp_w.x = tg->x;
                hp_w.y = tg->y;
                tg->hit_flash = 1.0f;
            }
            // Store unwrapped target X relative to shooter X so cross-seam tracers fly shortest path!
            const float hp_x_unwrapped = sp_w.x + wrap_world_dx(sp_w.x, hp_w.x);
            if (render_tracers.size() < kMaxRenderTracers) {
                const float dur = (fe.weapon_type <= 1) ? 0.22f
                                : ((fe.weapon_type == 2) ? 0.32f
                                : ((fe.weapon_type == 5) ? 0.44f
                                : ((fe.weapon_type == 7) ? 0.26f : 0.56f)));
                render_tracers.push_back({sp_w.x, sp_w.y, hp_x_unwrapped, hp_w.y, 0.0f, dur, fe.weapon_type, false});
            }
            const int wcls = std::clamp<int>(fe.weapon_type, 0, 7);
            const float cdx = wrap_world_dx(cam_center.x, hp_w.x);
            const float d2 = cdx * cdx + (hp_w.y - cam_center.y) * (hp_w.y - cam_center.y);
            if (d2 < best_wf[wcls].d2) {
                best_wf[wcls] = {d2, fe.hx, fe.hy, true};
            }
        }
        pending_fire_events.clear();
    }

    if (!pending_nuke_detonations.empty()) {
        for (const NukeDetonationEvent &ev : pending_nuke_detonations) {
            const float wx = wrap_x(ev.x) * map_scale;
            const float wy = ev.y * map_scale;
            if (render_nuke_clouds.size() >= 24) {
                render_nuke_clouds.erase(render_nuke_clouds.begin());
            }
            RenderNukeCloud nc;
            nc.x = wx;
            nc.y = wy;
            nc.alt = ev.alt * map_scale;
            nc.max_r = std::max(8.0f, ev.blast_r * map_scale);
            nc.wind_angle = ev.wind_angle;
            nc.t = 0.0f;
            nc.dur = ev.intercepted ? 1.85f : (ev.strategic ? 14.5f : 11.5f);
            nc.strategic = ev.strategic;
            nc.intercepted = ev.intercepted;
            render_nuke_clouds.push_back(nc);

            const float d2 = (wx - cam_center.x) * (wx - cam_center.x) + (wy - cam_center.y) * (wy - cam_center.y);
            if (ev.intercepted) {
                if (d2 < best_nuke_abm.d2) best_nuke_abm = {d2, ev.x, ev.y, true};
            } else {
                if (d2 < best_nuke_boom.d2) best_nuke_boom = {d2, ev.x, ev.y, true};
            }
        }
        pending_nuke_detonations.clear();
    }

    if (!pending_destroy_events.empty()) {
        for (const CombatDestroyEvent &de : pending_destroy_events) {
            Vector2 dp_w(wrap_x(de.x) * map_scale, de.y * map_scale);
            if (!cam_has_wrap(dp_w.x, dp_w.y)) continue;
            if (render_explosions.size() < kMaxRenderExplosions) {
                render_explosions.push_back({dp_w.x, dp_w.y, 0.0f, 0.58f, 1.65f, true});
            }
            if (render_wrecks.size() >= kMaxRenderWrecks) {
                render_wrecks.erase(render_wrecks.begin());
            }
            render_wrecks.push_back({dp_w.x, dp_w.y, 0.0f, 5.2f, de.type_id != "infantry"});
            const float cdx = wrap_world_dx(cam_center.x, dp_w.x);
            const float d2 = cdx * cdx + (dp_w.y - cam_center.y) * (dp_w.y - cam_center.y);
            if (d2 < best_boom.d2) {
                best_boom = {d2, de.x, de.y, true};
            }
        }
        pending_destroy_events.clear();
    }

    // Emit closest audible combat sound triggers (max 11 triplets total: 8 weapon classes + kill + nuke + ABM)
    {
        float tmp_aud[36];
        int tmp_n = 0;
        for (int wcls = 0; wcls < 8; ++wcls) {
            if (best_wf[wcls].valid) {
                tmp_aud[tmp_n++] = static_cast<float>(wcls);
                tmp_aud[tmp_n++] = best_wf[wcls].cx;
                tmp_aud[tmp_n++] = best_wf[wcls].cy;
            }
        }
        if (best_boom.valid) {
            tmp_aud[tmp_n++] = -1.0f;
            tmp_aud[tmp_n++] = best_boom.cx;
            tmp_aud[tmp_n++] = best_boom.cy;
        }
        if (best_nuke_boom.valid) {
            tmp_aud[tmp_n++] = -2.0f;
            tmp_aud[tmp_n++] = best_nuke_boom.cx;
            tmp_aud[tmp_n++] = best_nuke_boom.cy;
        }
        if (best_nuke_abm.valid) {
            tmp_aud[tmp_n++] = -3.0f;
            tmp_aud[tmp_n++] = best_nuke_abm.cx;
            tmp_aud[tmp_n++] = best_nuke_abm.cy;
        }
        if (tmp_n > 0) {
            audio_out.resize(tmp_n);
            std::memcpy(audio_out.ptrw(), tmp_aud, static_cast<size_t>(tmp_n) * sizeof(float));
        }
    }

    // 3. Smooth per-frame Dead Reckoning + Velocity-Clamped Exponential Error Decay + Facing Slerp (contiguous float loop!)
    const float u_blend = std::clamp(1.0f - std::exp(-14.0f * dt), 0.0f, 1.0f);
    const float f_blend = std::clamp(1.0f - std::exp(-14.0f * dt), 0.0f, 1.0f);
    const float err_decay_norm = std::exp(-8.5f * dt);
    const float err_decay_med = std::exp(-11.0f * dt);
    const float max_corr_per_sec = std::max(28.0f, 18.0f * std::max(1.0f, net_client_eff_tps / 12.0f)) * map_scale;
    const float max_corr_step = max_corr_per_sec * dt;
    bool any_visible_anim = false;
    for (UnitVisState &vs : render_unit_vis.dense()) {
        const bool in_v = cam_has_wrap(vs.x, vs.y) || cam_has_wrap(vs.srv_x, vs.srv_y);
        if (vs.has_net_kin) {
            // MP Client smooth kinematics: Local Order Prediction / Velocity Dead Reckoning (<= 250ms) + Smooth Error Decay
            if (vs.pred_ttl > 0.0f && client_game_speed > 0) {
                vs.pred_ttl = std::max(0.0f, vs.pred_ttl - dt);
                const float pdx = wrap_world_dx(vs.srv_x, vs.pred_tx);
                const float pdy = vs.pred_ty - vs.srv_y;
                const float pdist = std::sqrt(pdx * pdx + pdy * pdy);
                const float step = vs.pred_speed * dt;
                if (pdist > step && pdist > 0.1f) {
                    vs.srv_x = wrap_x((vs.srv_x + (pdx / pdist) * step) / map_scale) * map_scale;
                    vs.srv_y += (pdy / pdist) * step;
                    if (in_v) any_visible_anim = true;
                } else {
                    vs.pred_ttl = 0.0f;
                }
            } else if (client_game_speed > 0 && vs.extrap_elapsed < 0.25f && (vs.vx * vs.vx + vs.vy * vs.vy) > 1e-5f) {
                const float step_dt = std::min(dt, 0.25f - vs.extrap_elapsed);
                const float taper = (vs.extrap_elapsed > 0.16f)
                    ? std::clamp(1.0f - (vs.extrap_elapsed - 0.16f) / 0.09f, 0.0f, 1.0f)
                    : 1.0f;
                vs.srv_x = wrap_x((vs.srv_x + vs.vx * step_dt * taper) / map_scale) * map_scale;
                vs.srv_y += vs.vy * step_dt * taper;
                vs.extrap_elapsed += step_dt;
                if (in_v) any_visible_anim = true;
            }

            const float err2 = vs.err_x * vs.err_x + vs.err_y * vs.err_y;
            if (err2 > 0.0004f) {
                const float decay = (err2 > 16.0f) ? err_decay_med : err_decay_norm;
                float d_ex = vs.err_x * (1.0f - decay);
                float d_ey = vs.err_y * (1.0f - decay);
                const float corr_len = std::sqrt(d_ex * d_ex + d_ey * d_ey);
                // Slew-rate limit large corrections so off-screen catchups NEVER produce a single-frame 20+ px jump!
                if (corr_len > max_corr_step && corr_len > 1e-4f) {
                    const float sc_c = max_corr_step / corr_len;
                    d_ex *= sc_c;
                    d_ey *= sc_c;
                }
                vs.err_x -= d_ex;
                vs.err_y -= d_ey;
                if (in_v) any_visible_anim = true;
            } else {
                vs.err_x = 0.0f;
                vs.err_y = 0.0f;
            }
            vs.x = wrap_x((vs.srv_x + vs.err_x) / map_scale) * map_scale;
            vs.y = vs.srv_y + vs.err_y;

            float da = vs.target_facing - vs.facing_angle;
            while (da > kPi) da -= kTau;
            while (da < -kPi) da += kTau;
            if (std::abs(da) > 0.005f) {
                vs.facing_angle += da * f_blend;
                if (in_v) any_visible_anim = true;
            } else {
                vs.facing_angle = vs.target_facing;
            }
            vs.fx = std::cos(vs.facing_angle);
            vs.fy = std::sin(vs.facing_angle);
        } else {
            // Singleplayer & Host smooth chase (cylindrical shortest-path across 180 deg seam!)
            const float dx = wrap_world_dx(vs.x, vs.srv_x);
            const float dy = vs.srv_y - vs.y;
            if (dx * dx + dy * dy > 0.002f) {
                vs.x = wrap_x((vs.x + dx * u_blend) / map_scale) * map_scale;
                vs.y += dy * u_blend;
                if (in_v) any_visible_anim = true;
            } else {
                vs.x = vs.srv_x;
                vs.y = vs.srv_y;
            }
        }
        if (vs.recoil > 0.01f) {
            vs.recoil = std::max(0.0f, vs.recoil - dt * 11.0f);
            if (in_v) any_visible_anim = true;
        }
        if (vs.hit_flash > 0.01f) {
            vs.hit_flash = std::max(0.0f, vs.hit_flash - dt * 6.5f);
            if (in_v) any_visible_anim = true;
        }
    }

    // Roll smoothing error telemetry once >= 24 samples accumulate (zero overhead in SP!)
    if (net_err_samples >= 24u) {
        const float avg_now = static_cast<float>(net_err_accum_px / static_cast<double>(net_err_samples));
        net_smooth_err_avg_px = (net_smooth_err_avg_px <= 0.001f) ? avg_now : (net_smooth_err_avg_px * 0.5f + avg_now * 0.5f);
        net_smooth_err_max_px = net_err_window_max_px;
        net_err_accum_px = 0.0;
        net_err_samples = 0;
        net_err_window_max_px = 0.0f;
    }

    bool any_visible_vfx = false;
    for (size_t i = 0; i < render_tracers.size();) {
        RenderTracer &tr = render_tracers[i];
        tr.t += dt;
        if (cam_has_wrap(tr.x0, tr.y0) || cam_has_wrap(tr.x1, tr.y1)) {
            any_visible_vfx = true;
        }
        if (tr.t >= std::max(0.05f, tr.dur)) {
            if (!tr.impact_done && render_explosions.size() < kMaxRenderExplosions) {
                tr.impact_done = true;
                const float esz = (tr.wtype <= 1) ? 0.55f : ((tr.wtype == 2) ? 1.05f : 1.45f);
                const float edur = (tr.wtype <= 1) ? 0.34f : 0.48f;
                render_explosions.push_back({wrap_x(tr.x1 / map_scale) * map_scale, tr.y1, 0.0f, edur, esz, false});
            }
            render_tracers[i] = render_tracers.back();
            render_tracers.pop_back();
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < render_explosions.size();) {
        RenderExplosion &ex = render_explosions[i];
        ex.t += dt;
        if (cam_has_wrap(ex.x, ex.y)) any_visible_vfx = true;
        if (ex.t >= std::max(0.05f, ex.dur)) {
            render_explosions[i] = render_explosions.back();
            render_explosions.pop_back();
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < render_wrecks.size();) {
        RenderWreck &wr = render_wrecks[i];
        wr.t += dt;
        if (cam_has_wrap(wr.x, wr.y)) any_visible_vfx = true;
        if (wr.t >= std::max(0.1f, wr.dur)) {
            render_wrecks[i] = render_wrecks.back();
            render_wrecks.pop_back();
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < render_nuke_clouds.size();) {
        RenderNukeCloud &nc = render_nuke_clouds[i];
        nc.t += dt;
        any_visible_vfx = true;
        if (nc.t >= std::max(0.2f, nc.dur)) {
            render_nuke_clouds[i] = render_nuke_clouds.back();
            render_nuke_clouds.pop_back();
        } else {
            ++i;
        }
    }
    if (!active_missiles.empty()) {
        any_visible_vfx = true;
    }

    // 3b. Client-only Animated Sea Cosmetics: Ship Propeller Wakes + Rare Deep-Water Marine Wildlife
    //     Strictly cosmetic: uses client-only render_cosmetic_rng, zero impact on sim/state_hash/ENet!
    auto next_cos_f01 = [&]() -> float {
        uint32_t x = render_cosmetic_rng;
        if (x == 0u) x = 0x9E3779B9u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        render_cosmetic_rng = x;
        return static_cast<float>(x & 0x00FFFFFFu) / 16777216.0f;
    };

    if (render_sea_quality >= 1) {
        // Emit V-wake foam samples behind moving naval vessels (domain == 2)
        const float min_wake_step = std::max(0.72f * map_scale, 1.9f * inv_z);
        const float min_wake_step2 = min_wake_step * min_wake_step;
        for (const UnitData &u : uvec) {
            if (u.domain != 2 || u.hp <= 0.0f || u.garrison_base_id > 0) continue;
            UnitVisState *vs = render_unit_vis.find_ptr(u.id);
            if (!vs) continue;
            if (!cam_has_wrap(vs->x, vs->y, 36.0f * inv_z)) {
                vs->wake_last_x = vs->x;
                vs->wake_last_y = vs->y;
                continue;
            }
            if (vs->wake_last_x < 0.0f) {
                vs->wake_last_x = vs->x;
                vs->wake_last_y = vs->y;
                continue;
            }
            const float wdx = wrap_world_dx(vs->wake_last_x, vs->x);
            const float wdy = vs->y - vs->wake_last_y;
            const float wd2 = wdx * wdx + wdy * wdy;
            if (wd2 >= min_wake_step2 && wd2 <= (90.0f * map_scale) * (90.0f * map_scale)) {
                const float wlen = std::sqrt(wd2);
                const float dir_x = wdx / wlen;
                const float dir_y = wdy / wlen;
                // Anchor slightly behind stern
                const float stern_off = 5.2f * inv_z;
                const float sx = wrap_x((vs->x - dir_x * stern_off) / map_scale) * map_scale;
                const float sy = clamp_y((vs->y - dir_y * stern_off) / map_scale) * map_scale;
                if (render_ship_wakes.size() >= 512) {
                    render_ship_wakes.erase(render_ship_wakes.begin());
                }
                const float w_scale = (u.type_id == "carrier" || u.type_id == "battleship") ? 1.40f
                                    : ((u.type_id == "submarine") ? 0.78f : 1.08f);
                render_ship_wakes.push_back({sx, sy, dir_x, dir_y, 0.0f, 3.4f, w_scale});
                vs->wake_last_x = vs->x;
                vs->wake_last_y = vs->y;
            } else if (wd2 > (90.0f * map_scale) * (90.0f * map_scale)) {
                vs->wake_last_x = vs->x;
                vs->wake_last_y = vs->y;
            }
        }
        for (size_t i = 0; i < render_ship_wakes.size();) {
            RenderShipWake &wk = render_ship_wakes[i];
            wk.t += dt;
            if (wk.t >= wk.dur) {
                render_ship_wakes[i] = render_ship_wakes.back();
                render_ship_wakes.pop_back();
            } else {
                if (cam_has_wrap(wk.x, wk.y, 24.0f * inv_z)) any_visible_vfx = true;
                ++i;
            }
        }
    } else if (!render_ship_wakes.empty()) {
        render_ship_wakes.clear();
    }

    if (render_sea_quality >= 2 && z >= 1.15f && !cell_terrain.empty()) {
        for (size_t i = 0; i < render_sea_creatures.size();) {
            RenderSeaCreature &sc_ev = render_sea_creatures[i];
            sc_ev.t += dt;
            const float glide_spd = (sc_ev.kind == 1) ? (5.2f * inv_z) : ((sc_ev.kind == 0) ? (1.8f * inv_z) : (2.6f * inv_z));
            sc_ev.x = wrap_x((sc_ev.x + sc_ev.dir_x * glide_spd * dt) / map_scale) * map_scale;
            sc_ev.y = clamp_y((sc_ev.y + sc_ev.dir_y * glide_spd * dt) / map_scale) * map_scale;
            if (sc_ev.t >= sc_ev.dur || !cam_has_wrap(sc_ev.x, sc_ev.y, 80.0f * inv_z)) {
                render_sea_creatures[i] = render_sea_creatures.back();
                render_sea_creatures.pop_back();
            } else {
                any_visible_vfx = true;
                ++i;
            }
        }
        render_creature_spawn_cd -= dt;
        const size_t max_creatures = (z >= 2.2f) ? 8u : 5u;
        if (render_creature_spawn_cd <= 0.0f && render_sea_creatures.size() < max_creatures) {
            render_creature_spawn_cd = 1.1f + next_cos_f01() * 1.9f;
            // Try up to 10 random samples inside visible screen to find deep open water (8-cell water margin)
            for (int tries = 0; tries < 10; ++tries) {
                const float rx_w = cam_rect.position.x + (0.08f + 0.84f * next_cos_f01()) * cam_rect.size.x;
                const float ry_w = cam_rect.position.y + (0.08f + 0.84f * next_cos_f01()) * cam_rect.size.y;
                const int32_t gx = wrap_ix(static_cast<int32_t>(std::floor(rx_w / map_scale)));
                const int32_t gy = clamp_iy(static_cast<int32_t>(std::floor(ry_w / map_scale)));
                if (gy < 24 || gy > grid_h - 24) continue;
                bool deep_water = true;
                static constexpr int32_t kChk[9][2] = {{0,0},{-8,0},{8,0},{0,-8},{0,8},{-6,-6},{6,-6},{-6,6},{6,6}};
                for (int k = 0; k < 9; ++k) {
                    const int32_t cx = wrap_ix(gx + kChk[k][0]);
                    const int32_t cy = clamp_iy(gy + kChk[k][1]);
                    if (cell_terrain[static_cast<size_t>(cy) * static_cast<size_t>(grid_w) + static_cast<size_t>(cx)] != 0u) {
                        deep_water = false;
                        break;
                    }
                }
                if (!deep_water) continue;
                const float ang = next_cos_f01() * kTau;
                const float roll = next_cos_f01();
                const uint8_t kind = (roll < 0.34f) ? 0u : ((roll < 0.68f) ? 1u : 2u);
                RenderSeaCreature ev;
                ev.x = wrap_x(rx_w / map_scale) * map_scale;
                ev.y = static_cast<float>(gy) * map_scale;
                ev.dir_x = std::cos(ang);
                ev.dir_y = std::sin(ang);
                ev.t = 0.0f;
                ev.dur = (kind == 0u) ? 7.8f : ((kind == 1u) ? 5.6f : 6.4f);
                ev.scale = 0.85f + next_cos_f01() * 0.35f;
                ev.kind = kind;
                render_sea_creatures.push_back(ev);
                any_visible_vfx = true;
                break;
            }
        }
    } else if (!render_sea_creatures.empty()) {
        render_sea_creatures.clear();
    }

    // Selection hash for dirty check
    uint64_t sel_hash = static_cast<uint64_t>(selected_unit_ids.size()) * 1469598103934665603ULL;
    for (int64_t i = 0; i < selected_unit_ids.size(); ++i) {
        sel_hash ^= static_cast<uint64_t>(selected_unit_ids[i]) + 0x9e3779b97f4a7c15ULL + (sel_hash << 6) + (sel_hash >> 2);
    }

    const bool cam_changed =
        std::abs(cam_rect.position.x - render_last_cam_rect.position.x) > 0.05f ||
        std::abs(cam_rect.position.y - render_last_cam_rect.position.y) > 0.05f ||
        std::abs(cam_rect.size.x - render_last_cam_rect.size.x) > 0.05f ||
        std::abs(cam_rect.size.y - render_last_cam_rect.size.y) > 0.05f ||
        std::abs(z - render_last_zoom) > 0.0005f;
    const bool sel_changed = (sel_hash != render_last_sel_hash) || (player_cid != render_last_player_cid);
    const bool mouse_tgt_changed = render_last_had_targeting &&
        (std::abs(mouse_world.x - render_last_mouse_world.x) > 0.5f ||
         std::abs(mouse_world.y - render_last_mouse_world.y) > 0.5f);

    // Quick visibility probe if nothing camera/selection changed and no visible anim/VFX:
    // Avoid rebuilding canvas commands over empty ocean or static paused frames even on 5x!
    if (!force_redraw && !cam_changed && !sel_changed && !mouse_tgt_changed && !any_visible_anim && !any_visible_vfx && !render_last_had_motion) {
        if (!tick_changed) {
            return audio_out;
        }
        bool any_ent_visible = false;
        for (const UnitVisState &vs : render_unit_vis.dense()) {
            if (cam_has_wrap(vs.x, vs.y)) { any_ent_visible = true; break; }
        }
        if (!any_ent_visible) {
            for (const auto &bkv : military_bases) {
                if (cam_has_wrap(bkv.second.x * map_scale, bkv.second.y * map_scale)) {
                    any_ent_visible = true;
                    break;
                }
            }
        }
        if (!any_ent_visible && show_trade_routes_layer && (!maritime_trade_routes.empty() || !trade_contracts.empty())) {
            for (const auto &tkv : maritime_trade_routes) {
                const auto &tr = tkv.second;
                if (!tr.active || tr.sea_path.empty()) continue;
                for (size_t k = 0; k < tr.sea_path.size(); k += 3) {
                    if (cam_rect.has_point(Vector2(tr.sea_path[k].x * map_scale, tr.sea_path[k].y * map_scale))) {
                        any_ent_visible = true;
                        break;
                    }
                }
                if (any_ent_visible) break;
            }
            if (!any_ent_visible) {
                for (const auto &tc : trade_contracts) {
                    if (!tc.active || tc.corridor_waypoints.size() < 2) continue;
                    for (const Vector2 &wp : tc.corridor_waypoints) {
                        if (cam_rect.has_point(Vector2(wp.x * map_scale, wp.y * map_scale))) {
                            any_ent_visible = true;
                            break;
                        }
                    }
                    if (any_ent_visible) break;
                }
            }
        }
        if (!any_ent_visible) {
            render_last_drawn_tick = sim_tick;
            render_last_kin_version = render_kinematics_version;
            return audio_out;
        }
    }

    render_last_drawn_tick = sim_tick;
    render_last_kin_version = render_kinematics_version;
    render_last_cam_rect = cam_rect;
    render_last_zoom = z;
    render_last_sel_hash = sel_hash;
    render_last_player_cid = player_cid;
    render_last_mouse_world = mouse_world;

    // 4. Clear staging vectors (retains heap capacity -> ZERO mallocs!)
    rb_pts_cities.clear(); rb_col_cities.clear(); rb_uv_cities.clear(); rb_idx_cities.clear();
    rb_pts_ground.clear(); rb_col_ground.clear(); rb_idx_ground.clear();
    rb_pts_sprites.clear(); rb_col_sprites.clear(); rb_uv_sprites.clear(); rb_idx_sprites.clear();
    rb_pts_ui.clear(); rb_col_ui.clear(); rb_idx_ui.clear();
    rb_pts_flags.clear(); rb_col_flags.clear(); rb_uv_flags.clear(); rb_idx_flags.clear();
    rb_pts_vfx.clear(); rb_col_vfx.clear(); rb_idx_vfx.clear();

    render_bases_hit.clear();
    render_airbases_hit.clear();
    render_stacks_hit.clear();

    struct PendingText {
        float x = 0.0f;
        float y = 0.0f;
        int32_t size = 10;
        Color col;
        std::string txt;
    };
    static thread_local std::vector<PendingText> pending_texts;
    pending_texts.clear();

    rb_sel_set.clear();
    for (int64_t i = 0; i < selected_unit_ids.size(); ++i) {
        if (selected_unit_ids[i] > 0) rb_sel_set.insert(static_cast<uint64_t>(selected_unit_ids[i]));
    }

    // 5a. Subtle Warm-Amber Night City Lights (client-only visual when Day/Night terminator is active, 0 extra draw calls!)
    if (render_day_night_enabled && z >= 0.25f) {
        if (render_megacities_ver != regions_version) {
            rebuild_render_megacities();
        }
        const float doy_f = static_cast<float>(compute_day_of_year());
        const float decl = 0.4091f * std::sin(kTau * (doy_f - 80.0f) / 365.0f);
        const float sin_d = std::sin(decl);
        const float cos_d = std::cos(decl);
        const float gw_f = static_cast<float>(std::max(1, grid_w));
        const float hr_shift = render_visual_hour / 24.0f - 0.5f;
        int drawn_lights = 0;
        for (const auto &mc : render_megacities) {
            if (drawn_lights >= 180) break;
            const float wx = wrap_x(mc.x) * map_scale;
            const float wy = mc.y * map_scale;
            if (!cam_has_wrap(wx, wy, 12.0f * inv_z)) continue;
            const float u = wrap_x(mc.x) / gw_f;
            const float lat_rad = compute_latitude_deg(mc.y) * (kPi / 180.0f);
            const float h_ang = (u + hr_shift) * kTau;
            const float sin_alt = std::sin(lat_rad) * sin_d + std::cos(lat_rad) * cos_d * std::cos(h_ang);
            if (sin_alt >= 0.04f) continue;
            const float night_k = std::clamp((-sin_alt + 0.04f) / 0.24f, 0.0f, 1.0f);
            drawn_lights++;
            const float pop_k = mc.is_capital ? 1.15f : std::clamp(static_cast<float>(mc.pop) / 6000000.0f, 0.65f, 1.25f);
            const float r_halo = (2.6f + 1.8f * pop_k) * inv_z;
            const float r_core = (1.1f + 0.7f * pop_k) * inv_z;
            batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, wx, wy, r_halo, 8,
                                Color(0.92f, 0.64f, 0.22f, 0.24f * night_k));
            batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, wx, wy, r_core, 6,
                                Color(1.0f, 0.86f, 0.54f, 0.76f * night_k));
        }
    }

    // 5. Layer 1: Megacities & Capitals ONLY at strong zoom (z >= 2.60)
    if (z >= 2.60f && render_sprite_atlas_rid.is_valid()) {
        if (render_megacities_ver != regions_version) {
            rebuild_render_megacities();
        }
        int drawn_c = 0;
        for (const auto &mc : render_megacities) {
            if (drawn_c >= 64) break;
            const float wx = wrap_x(mc.x) * map_scale;
            const float wy = mc.y * map_scale;
            if (!cam_has_wrap(wx, wy)) continue;
            drawn_c++;
            const float base_px = std::clamp((mc.is_capital ? 24.0f : 18.0f) + (z - 2.60f) * 4.5f, 18.0f, 38.0f);
            const float w_sz = base_px * inv_z;
            const float h_sz = w_sz * 0.76f;
            const RenderAtlasRect &uv = render_sprite_uvs[mc.is_capital ? 17 : 18];
            if (uv.valid) {
                batch_tex_quad(rb_pts_cities, rb_col_cities, rb_uv_cities, rb_idx_cities,
                               wx - w_sz * 0.5f, wy - h_sz * 0.62f,
                               wx + w_sz * 0.5f, wy + h_sz * 0.38f,
                               uv.u0, uv.v0, uv.u1, uv.v1, Color(1.0f, 1.0f, 1.0f, 1.0f));
            }
        }
    }

    // 6. Military Bases (ground rings -> Layer 2, base sprite -> Layer 3, flag border/bars/pill -> Layer 4, flag -> Layer 5, text -> Layer 7)
    if (!military_bases.empty()) {
        rb_base_gar_counts.clear();
        for (const UnitData &u : uvec) {
            if (u.garrison_base_id > 0 && u.hp > 0.0f) {
                rb_base_gar_counts[u.garrison_base_id]++;
            }
        }
        const RenderAtlasRect &base_uv = render_sprite_uvs[20];
        for (const auto &bkv : military_bases) {
            const MilitaryBaseData &mb = bkv.second;
            const float bx = wrap_x(mb.x) * map_scale;
            const float by = mb.y * map_scale;
            if (!cam_has_wrap(bx, by)) continue;

            render_bases_hit.push_back({mb.id, mb.owner_id, mb.build_days_left, bx, by, mb.name});

            const float bw = std::clamp(28.0f + (z - 1.0f) * 3.0f, 26.0f, 40.0f) * inv_z;
            const float bh = bw * 0.81f;
            const bool is_mine_b = (mb.owner_id == player_cid);
            const Color ring_b = is_mine_b ? Color(0.32f, 0.80f, 1.0f, 0.95f) : Color(0.94f, 0.42f, 0.36f, 0.90f);

            batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground,
                       bx, by + bh * 0.24f, bw * 0.46f, 18, 1.4f * inv_z,
                       Color(ring_b.r, ring_b.g, ring_b.b, 0.55f));

            if (base_uv.valid) {
                const Color tint_b = (mb.build_days_left > 0) ? Color(0.85f, 0.92f, 1.0f, 0.65f) : Color(1.0f, 1.0f, 1.0f, 1.0f);
                batch_tex_quad(rb_pts_sprites, rb_col_sprites, rb_uv_sprites, rb_idx_sprites,
                               bx - bw * 0.5f, by - bh * 0.52f, bx + bw * 0.5f, by + bh * 0.48f,
                               base_uv.u0, base_uv.v0, base_uv.u1, base_uv.v1, tint_b);
            }

            if (mb.owner_id > 0 && static_cast<size_t>(mb.owner_id) < render_flag_uvs.size()) {
                const RenderAtlasRect &fuv = render_flag_uvs[static_cast<size_t>(mb.owner_id)];
                if (fuv.valid) {
                    const float fl_w = 11.0f * inv_z;
                    const float fl_h = 7.0f * inv_z;
                    const float fl_x = bx - bw * 0.48f;
                    const float fl_y = by - bh * 0.52f;
                    batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui,
                               fl_x - 0.8f * inv_z, fl_y - 0.8f * inv_z,
                               fl_x + fl_w + 0.8f * inv_z, fl_y + fl_h + 0.8f * inv_z,
                               Color(0.05f, 0.07f, 0.11f, 0.94f));
                    batch_tex_quad(rb_pts_flags, rb_col_flags, rb_uv_flags, rb_idx_flags,
                                   fl_x, fl_y, fl_x + fl_w, fl_y + fl_h,
                                   fuv.u0, fuv.v0, fuv.u1, fuv.v1, Color(1.0f, 1.0f, 1.0f, 1.0f));
                }
            }

            if (mb.build_days_left > 0) {
                const float pb_w = 28.0f * inv_z;
                const float pb_h = 4.0f * inv_z;
                const float pb_x = bx - pb_w * 0.5f;
                const float pb_y = by + bh * 0.44f;
                const int32_t b_tot = std::max(1, mb.total_build_days);
                const float frac_b = std::clamp(static_cast<float>(b_tot - mb.build_days_left) / static_cast<float>(b_tot), 0.1f, 1.0f);
                batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, pb_x, pb_y, pb_x + pb_w, pb_y + pb_h, Color(0.06f, 0.08f, 0.12f, 0.95f));
                batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, pb_x, pb_y, pb_x + pb_w * frac_b, pb_y + pb_h, Color(0.98f, 0.78f, 0.26f, 0.98f));
            } else {
                const int32_t g_cnt = rb_base_gar_counts.count(mb.id) ? rb_base_gar_counts[mb.id] : 0;
                const int32_t g_cap = mb.max_capacity();
                char gbuf[32];
                const int glen = std::snprintf(gbuf, sizeof(gbuf), "%d/%d", g_cnt, g_cap);
                const float gp_w = (10.0f + static_cast<float>(glen) * 5.8f) * inv_z;
                const float gp_h = 13.0f * inv_z;
                const float gp_x = bx - gp_w * 0.5f;
                const float gp_y = by + bh * 0.36f;
                batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, gp_x, gp_y, gp_x + gp_w, gp_y + gp_h, Color(0.05f, 0.09f, 0.15f, 0.95f));
                batch_rect_outline(rb_pts_ui, rb_col_ui, rb_idx_ui, gp_x, gp_y, gp_x + gp_w, gp_y + gp_h, 1.0f * inv_z, ring_b);
                pending_texts.push_back({gp_x + 4.0f * inv_z, gp_y + 10.0f * inv_z, 9, Color(0.84f, 0.96f, 1.0f, 1.0f), std::string(gbuf)});
            }
        }
    }

    // 7. Fading Battlefield Wrecks / Craters (Layer 2 ground)
    // 7a. Animated Sea Cosmetics: Ship Propeller V-Wakes & Deep-Ocean Marine Wildlife (Layer 2 ground, under sprites!)
    if (!render_ship_wakes.empty()) {
        for (const RenderShipWake &wk : render_ship_wakes) {
            if (!cam_has_wrap(wk.x, wk.y, 24.0f * inv_z)) continue;
            const float f = std::clamp(wk.t / std::max(0.1f, wk.dur), 0.0f, 1.0f);
            const float fade = (1.0f - f) * (1.0f - f);
            if (fade <= 0.02f) continue;
            const float px = -wk.dy;
            const float py = wk.dx;
            const float spread = (1.6f + f * 9.5f) * wk.width * inv_z;
            const float seg_len = (3.4f + f * 5.2f) * wk.width * inv_z;
            const float w_arm = std::max(0.75f, (1.75f - f * 0.85f)) * wk.width * inv_z;
            const Color foam_c(0.86f, 0.96f, 1.0f, fade * 0.76f);
            const Color wash_c(0.68f, 0.88f, 0.96f, fade * 0.44f);
            // Left & right diverging V-arms behind stern
            const float bx = wk.x - wk.dx * seg_len;
            const float by = wk.y - wk.dy * seg_len;
            batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                       wk.x + px * (spread * 0.48f), wk.y + py * (spread * 0.48f),
                       bx + px * spread, by + py * spread, w_arm, foam_c);
            batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                       wk.x - px * (spread * 0.48f), wk.y - py * (spread * 0.48f),
                       bx - px * spread, by - py * spread, w_arm, foam_c);
            // Subtle aerated center propeller trail
            batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground,
                                wk.x - wk.dx * (seg_len * 0.45f), wk.y - wk.dy * (seg_len * 0.45f),
                                (1.2f + f * 2.2f) * wk.width * inv_z, 6, wash_c);
        }
    }
    if (!render_sea_creatures.empty() && z >= 1.15f) {
        const float zoom_vis = std::clamp((z - 1.15f) / 0.85f, 0.0f, 1.0f);
        for (const RenderSeaCreature &ev : render_sea_creatures) {
            if (!cam_has_wrap(ev.x, ev.y, 32.0f * inv_z)) continue;
            const float f = std::clamp(ev.t / std::max(0.1f, ev.dur), 0.0f, 1.0f);
            // Smooth dive-in / surface / dive-out envelope
            const float env = std::sin(f * kPi) * zoom_vis;
            if (env <= 0.03f) continue;
            const float px = -ev.dir_y;
            const float py = ev.dir_x;
            const float s = ev.scale * inv_z;
            if (ev.kind == 0u) {
                // Breaching whale silhouette + concentric ripple ring + mist spout at apex
                const Color body_c(0.24f, 0.44f, 0.58f, env * 0.72f);
                const float hx = ev.x + ev.dir_x * 5.5f * s;
                const float hy = ev.y + ev.dir_y * 5.5f * s;
                const float tx = ev.x - ev.dir_x * 7.5f * s;
                const float ty = ev.y - ev.dir_y * 7.5f * s;
                batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground, tx, ty, hx, hy, 4.2f * s, body_c);
                batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, hx, hy, 2.6f * s, 8, body_c);
                // Tail fluke
                batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                           tx - ev.dir_x * 2.4f * s + px * 3.4f * s, ty - ev.dir_y * 2.4f * s + py * 3.4f * s,
                           tx - ev.dir_x * 2.4f * s - px * 3.4f * s, ty - ev.dir_y * 2.4f * s - py * 3.4f * s,
                           1.6f * s, body_c);
                // Expanding surface ripple ring
                const float ring_f = std::fmod(f * 2.2f, 1.0f);
                batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground,
                           ev.x, ev.y, (3.8f + ring_f * 12.0f) * s, 16, 1.05f * inv_z,
                           Color(0.76f, 0.92f, 0.98f, env * (1.0f - ring_f) * 0.58f));
                // Brief spout mist puff near surface apex (f in 0.25..0.68)
                if (f > 0.25f && f < 0.68f) {
                    const float sp = std::sin(((f - 0.25f) / 0.43f) * kPi);
                    batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground,
                                        hx + ev.dir_x * 1.4f * s, hy - (2.2f + sp * 4.0f) * s,
                                        (1.4f + sp * 2.3f) * s, 8,
                                        Color(0.90f, 0.97f, 1.0f, sp * zoom_vis * 0.78f));
                }
            } else if (ev.kind == 1u) {
                // Dolphin pod (3 sleek silhouettes gliding in tight echelon)
                const Color dol_c(0.30f, 0.54f, 0.68f, env * 0.74f);
                const Color rip_c(0.78f, 0.93f, 0.99f, env * 0.54f);
                static constexpr float kOffF[3] = {3.4f, -2.8f, -3.8f};
                static constexpr float kOffS[3] = {0.0f, 4.4f, -3.8f};
                for (int d = 0; d < 3; ++d) {
                    const float phase = std::sin(ev.t * 4.5f + static_cast<float>(d) * 1.7f);
                    const float bx = ev.x + (ev.dir_x * kOffF[d] + px * kOffS[d]) * s;
                    const float by = ev.y + (ev.dir_y * kOffF[d] + py * kOffS[d]) * s;
                    const float len = (3.2f + 0.7f * phase) * s;
                    batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                               bx - ev.dir_x * len, by - ev.dir_y * len,
                               bx + ev.dir_x * len, by + ev.dir_y * len, 1.65f * s, dol_c);
                    batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground,
                               bx - ev.dir_x * len, by - ev.dir_y * len,
                               (1.9f + 1.0f * std::abs(phase)) * s, 10, 0.80f * inv_z, rip_c);
                }
            } else {
                // Subtle shimmering school of fish beneath the surface
                const Color fish_c(0.46f, 0.76f, 0.86f, env * 0.54f);
                for (int k = 0; k < 6; ++k) {
                    const float ka = static_cast<float>(k) * 1.0472f + ev.t * 0.9f;
                    const float r_off = (2.4f + static_cast<float>(k % 3) * 2.2f) * s;
                    const float fx_p = ev.x + std::cos(ka) * r_off;
                    const float fy_p = ev.y + std::sin(ka) * r_off * 0.75f;
                    batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                               fx_p - ev.dir_x * 1.9f * s, fy_p - ev.dir_y * 1.9f * s,
                               fx_p + ev.dir_x * 1.9f * s, fy_p + ev.dir_y * 1.9f * s,
                               1.15f * s, fish_c);
                }
            }
        }
    }
    for (const RenderWreck &wr : render_wrecks) {
        if (!cam_has_wrap(wr.x, wr.y)) continue;
        const float frac = std::clamp(wr.t / std::max(0.1f, wr.dur), 0.0f, 1.0f);
        const float alpha = (1.0f - frac) * 0.78f;
        const float r_cr = (wr.armored ? 5.2f : 3.8f) * inv_z;
        batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, wr.x, wr.y, r_cr, 10, Color(0.10f, 0.09f, 0.09f, alpha * 0.82f));
        batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground, wr.x, wr.y, r_cr * 1.08f, 10, 1.0f * inv_z, Color(0.34f, 0.24f, 0.16f, alpha * 0.65f));
        const float sm_x = wr.x + std::sin(time_sec * 2.2f + wr.x) * 2.5f * inv_z;
        const float sm_y = wr.y - (3.0f + frac * 11.0f) * inv_z;
        batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, sm_x, sm_y, (2.2f + frac * 3.0f) * inv_z, 8, Color(0.24f, 0.25f, 0.28f, alpha * 0.55f));
    }

    // 7b. Maritime Trade Routes, Overland Corridors/Pipelines & Expeditionary Route Markers (Layer 2 ground, viewport-culled)
    if (show_trade_routes_layer && !maritime_trade_routes.empty()) {
        const float lane_dash = 6.0f * inv_z;
        const Color col_own_lane(0.36f, 0.66f, 0.78f, 0.78f);
        const Color col_other_lane(0.30f, 0.50f, 0.60f, 0.36f);
        const Color col_block_lane(0.82f, 0.30f, 0.24f, 0.80f);
        for (const auto &tkv : maritime_trade_routes) {
            const auto &tr = tkv.second;
            if (!tr.active) continue;
            const size_t n = tr.sea_path.size();
            if (n < 2) continue;
            const bool is_mine_r = (tr.owner_id == player_cid || tr.partner_country_id == player_cid);
            if (!is_mine_r && z < 0.75f) continue;
            const float lane_w = (is_mine_r ? 1.80f : 1.25f) * inv_z;
            const Color lc = tr.blockaded ? col_block_lane : (is_mine_r ? col_own_lane : col_other_lane);
            for (size_t i = 0; i + 1 < n; ++i) {
                const float x0 = wrap_x(tr.sea_path[i].x) * map_scale;
                const float y0 = tr.sea_path[i].y * map_scale;
                const float x1 = x0 + wrap_world_dx(x0, wrap_x(tr.sea_path[i + 1].x) * map_scale);
                const float y1 = tr.sea_path[i + 1].y * map_scale;
                if (!cam_has_wrap(x0, y0) && !cam_has_wrap(x1, y1)) continue;
                batch_dashed_line(rb_pts_ground, rb_col_ground, rb_idx_ground, x0, y0, x1, y1, lane_w, lane_dash, lc);
            }
            const float ax = wrap_x(tr.sea_path.front().x) * map_scale;
            const float ay = tr.sea_path.front().y * map_scale;
            const float bx = wrap_x(tr.sea_path.back().x) * map_scale;
            const float by = tr.sea_path.back().y * map_scale;
            if (cam_has_wrap(ax, ay)) {
                batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground, ax, ay, 4.2f * inv_z, 12, 1.15f * inv_z, lc);
            }
            if (cam_has_wrap(bx, by)) {
                batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground, bx, by, 4.2f * inv_z, 12, 1.15f * inv_z, lc);
            }
        }
    }
    if (show_trade_routes_layer && !trade_contracts.empty()) {
        const float cor_dash = 7.5f * inv_z;
        const Color col_pipe(0.85f, 0.61f, 0.15f, 0.80f);      // Digital HQ amber for fuel pipelines
        const Color col_land(0.32f, 0.72f, 0.56f, 0.72f);      // Steel-emerald for overland rail corridors
        const Color col_gray(0.68f, 0.62f, 0.44f, 0.68f);      // Muted ochre for parallel import relays
        const Color col_blocked(0.82f, 0.28f, 0.24f, 0.85f);   // Alert crimson for blocked/embargoed corridor
        for (const auto &tc : trade_contracts) {
            if (!tc.active) continue;
            const bool is_mine_c = (tc.seller_id == player_cid || tc.buyer_id == player_cid || tc.parallel_broker_id == player_cid);
            if (!is_mine_c && z < 0.80f) continue;
            std::vector<Vector2> pts = tc.corridor_waypoints;
            if (pts.size() < 2) {
                const CountryData *cs = get_country_ptr(tc.seller_id);
                const CountryData *cb = get_country_ptr(tc.buyer_id);
                if (!cs || !cb) continue;
                pts.clear();
                pts.emplace_back(cs->cap_x, cs->cap_y);
                if (tc.parallel_broker_id > 0) {
                    if (const CountryData *cm = get_country_ptr(tc.parallel_broker_id)) {
                        pts.emplace_back(cm->cap_x, cm->cap_y);
                    }
                }
                pts.emplace_back(cb->cap_x, cb->cap_y);
            }
            Color lc = col_land;
            if (tc.paused_blocked) lc = col_blocked;
            else if (tc.parallel_broker_id > 0) lc = col_gray;
            else if (tc.route_mode == 2 || tc.commodity_id == static_cast<uint16_t>(CommodityId::FUEL)) lc = col_pipe;
            if (!is_mine_c) lc.a *= 0.42f;
            const float cw = (is_mine_c ? 2.0f : 1.25f) * inv_z;
            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                const float x0 = wrap_x(pts[i].x) * map_scale;
                const float y0 = pts[i].y * map_scale;
                const float x1 = x0 + wrap_world_dx(x0, wrap_x(pts[i + 1].x) * map_scale);
                const float y1 = pts[i + 1].y * map_scale;
                if (!cam_has_wrap(x0, y0) && !cam_has_wrap(x1, y1)) continue;
                batch_dashed_line(rb_pts_ground, rb_col_ground, rb_idx_ground, x0, y0, x1, y1, cw, cor_dash, lc);
            }
            // Draw transit hub nodes & blocked X markers
            for (size_t i = 0; i < pts.size(); ++i) {
                const float px = wrap_x(pts[i].x) * map_scale;
                const float py = pts[i].y * map_scale;
                if (!cam_has_wrap(px, py)) continue;
                const bool is_transit = (i > 0 && i + 1 < pts.size());
                batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground, px, py,
                           (is_transit ? 5.4f : 3.8f) * inv_z, 12, 1.25f * inv_z, lc);
            }
        }
    }
    // 7c. Expeditionary Corps Tactical Ground Rings & Route Lines (Amber Allied Force indicator)
    {
        const Color col_exp(0.85f, 0.61f, 0.15f, 0.85f);
        for (const UnitData &u : uvec) {
            if (u.hp <= 0.0f || u.expeditionary_owner_id <= 0 || u.garrison_base_id > 0 || u.embarked_ship_id > 0) continue;
            const float ux = wrap_x(u.x) * map_scale;
            const float uy = u.y * map_scale;
            if (!cam_has_wrap(ux, uy)) continue;
            batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground, ux, uy, 8.8f * inv_z, 14, 1.4f * inv_z, col_exp);
            const float tx = ux + wrap_world_dx(ux, u.target_x * map_scale);
            const float ty = u.target_y * map_scale;
            if ((tx - ux) * (tx - ux) + (ty - uy) * (ty - uy) > (4.0f * map_scale) * (4.0f * map_scale)) {
                batch_dashed_line(rb_pts_ground, rb_col_ground, rb_idx_ground, ux, uy, tx, ty, 1.5f * inv_z, 6.0f * inv_z, col_exp);
            }
        }
    }

    // 8. Viewport-Culled Tight Same-Tile Stacking + Docked Airbases (ZERO String keys!)
    const float tight_tile = std::max(1.65f * map_scale, 2.2f);
    const float inv_tight = 1.0f / tight_tile;
    const float air_cell = std::clamp(26.0f * inv_z, 8.0f, 48.0f);
    const float inv_air = 1.0f / air_cell;
    const float air_park_r2 = (2.8f * map_scale) * (2.8f * map_scale);
    const float stat_r2 = (1.2f * map_scale) * (1.2f * map_scale);

    struct AirBucket {
        int32_t country_id = 0;
        float sum_x = 0.0f, sum_y = 0.0f;
        bool any_sel = false;
        std::vector<uint64_t> uids;
    };
    struct StackBucket {
        int32_t country_id = 0;
        uint8_t type_code = 0;
        bool is_rot_air = false;
        uint32_t lead_idx = 0;
        float sum_x = 0.0f, sum_y = 0.0f;
        float hp_sum = 0.0f, org_sum = 0.0f;
        bool any_sel = false, any_cbt = false, any_enc = false, any_routing = false;
        std::vector<uint64_t> uids;
    };
    static thread_local std::unordered_map<uint64_t, AirBucket> air_buckets;
    static thread_local std::unordered_map<uint64_t, StackBucket> stack_buckets;
    air_buckets.clear();
    stack_buckets.clear();

    for (size_t ui = 0; ui < uvec.size(); ++ui) {
        const UnitData &u = uvec[ui];
        if (u.garrison_base_id > 0 || u.embarked_ship_id > 0 || u.hp <= 0.0f) continue;

        float px = u.x * map_scale;
        float py = u.y * map_scale;
        if (const UnitVisState *vs = render_unit_vis.find_ptr(u.id)) {
            px = vs->x;
            py = vs->y;
        }
        if (!cam_has_wrap(px, py)) continue;

        const float tx = px + wrap_world_dx(px, u.target_x * map_scale);
        const float ty = u.target_y * map_scale;
        const float dtx = tx - px;
        const float dty = ty - py;
        const float dt2 = dtx * dtx + dty * dty;
        const bool is_sel_u = (!rb_sel_set.empty() && rb_sel_set.count(u.id) > 0);

        if (u.domain == 1 && u.air_mission == 0u && !u.in_combat && dt2 <= air_park_r2) {
            const int32_t gx = static_cast<int32_t>(std::floor(px * inv_air)) + 32768;
            const int32_t gy = static_cast<int32_t>(std::floor(py * inv_air)) + 32768;
            const uint64_t ak = (static_cast<uint64_t>(static_cast<uint16_t>(u.country_id)) << 40) |
                                (static_cast<uint64_t>(static_cast<uint32_t>(gx) & 0xFFFFFu) << 20) |
                                static_cast<uint64_t>(static_cast<uint32_t>(gy) & 0xFFFFFu);
            auto &ab = air_buckets[ak];
            if (ab.uids.empty()) ab.country_id = u.country_id;
            ab.sum_x += px;
            ab.sum_y += py;
            ab.uids.push_back(u.id);
            if (is_sel_u) ab.any_sel = true;
            continue;
        }

        const uint8_t mot_grp = (u.combat_state == 4u) ? 2u : ((u.combat_state == 0u && dt2 <= stat_r2) ? 0u : 1u);
        const int32_t gx = static_cast<int32_t>(std::floor(px * inv_tight)) + 131072;
        const int32_t gy = static_cast<int32_t>(std::floor(py * inv_tight)) + 131072;
        const uint64_t sk = (static_cast<uint64_t>(static_cast<uint16_t>(u.country_id)) << 46) |
                            (static_cast<uint64_t>(u.cached_type_code & 0x1Fu) << 41) |
                            (static_cast<uint64_t>(mot_grp & 0x3u) << 39) |
                            (static_cast<uint64_t>(static_cast<uint32_t>(gx) & 0x7FFFFu) << 20) |
                            static_cast<uint64_t>(static_cast<uint32_t>(gy) & 0xFFFFFu);
        auto &sb = stack_buckets[sk];
        if (sb.uids.empty()) {
            sb.country_id = u.country_id;
            sb.type_code = u.cached_type_code;
            sb.is_rot_air = u.cached_is_rot_air;
            sb.lead_idx = static_cast<uint32_t>(ui);
        }
        sb.sum_x += px;
        sb.sum_y += py;
        sb.hp_sum += std::clamp(u.hp / std::max(1.0f, u.max_hp), 0.0f, 1.0f);
        sb.org_sum += std::clamp(u.org / std::max(1.0f, u.max_org), 0.0f, 1.0f);
        sb.uids.push_back(u.id);
        if (is_sel_u) sb.any_sel = true;
        if (u.in_combat || u.target_unit_id > 0) sb.any_cbt = true;
        if (u.encircled) sb.any_enc = true;
        if (u.combat_state == 4u) sb.any_routing = true;
    }

    // 8a. Compact Airbase Wing Badges (bg/border -> Layer 2 ground, wing sprite -> Layer 3 SpriteAtlas, count -> Layer 7 text)
    const RenderAtlasRect &wing_uv = render_sprite_uvs[19];
    for (auto &akv : air_buckets) {
        AirBucket &ab = akv.second;
        const int32_t w_cnt = static_cast<int32_t>(ab.uids.size());
        const int32_t cid = ab.country_id;
        const bool is_mine = (cid == player_cid);
        const float inv_n = 1.0f / static_cast<float>(std::max(1, w_cnt));
        const float bx = ab.sum_x * inv_n + 22.0f * inv_z;
        const float by = ab.sum_y * inv_n - 14.0f * inv_z;
        const float badge_w = 32.0f * inv_z;
        const float badge_h = 16.0f * inv_z;
        const float rx0 = bx - badge_w * 0.5f;
        const float ry0 = by - badge_h * 0.5f;
        const Rect2 b_rect(rx0, ry0, badge_w, badge_h);

        render_airbases_hit.push_back({cid, b_rect, std::move(ab.uids)});

        const CountryData *cp = get_country_ptr(cid);
        const Color c_col = cp ? rgb_u32_to_color(cp->color_rgb, 1.0f)
                               : (is_mine ? Color(0.32f, 0.85f, 0.54f, 1.0f) : Color(0.92f, 0.36f, 0.34f, 1.0f));
        const Color border_c = ab.any_sel ? Color(0.98f, 0.88f, 0.28f, 1.0f) : Color(c_col.r, c_col.g, c_col.b, 0.92f);

        batch_quad(rb_pts_ground, rb_col_ground, rb_idx_ground, rx0, ry0, rx0 + badge_w, ry0 + badge_h, Color(0.05f, 0.08f, 0.13f, 0.92f));
        batch_quad(rb_pts_ground, rb_col_ground, rb_idx_ground, rx0, ry0, rx0 + 2.6f * inv_z, ry0 + badge_h, c_col);
        batch_rect_outline(rb_pts_ground, rb_col_ground, rb_idx_ground, rx0, ry0, rx0 + badge_w, ry0 + badge_h, (ab.any_sel ? 1.6f : 1.0f) * inv_z, border_c);

        if (wing_uv.valid) {
            batch_tex_quad(rb_pts_sprites, rb_col_sprites, rb_uv_sprites, rb_idx_sprites,
                           rx0 + 4.0f * inv_z, ry0 + 2.0f * inv_z,
                           rx0 + 18.0f * inv_z, ry0 + 14.0f * inv_z,
                           wing_uv.u0, wing_uv.v0, wing_uv.u1, wing_uv.v1, Color(1.0f, 1.0f, 1.0f, 1.0f));
        }
        char nbuf[16];
        std::snprintf(nbuf, sizeof(nbuf), "%d", w_cnt);
        pending_texts.push_back({rx0 + 19.0f * inv_z, ry0 + 12.0f * inv_z, 10, Color(0.92f, 0.96f, 1.0f, 1.0f), std::string(nbuf)});
    }

    // 8b. 2.5D Isometric Unit Miniatures + Flags + HP/Org Bars + xN Pills (ALL batched by layer!)
    const float unit_screen_sz = std::clamp(26.0f + (z - 1.0f) * 3.2f, 24.0f, 36.0f);
    const float u_world_sz = unit_screen_sz * inv_z;
    const float u_half = u_world_sz * 0.5f;
    const float hover_r2 = (u_world_sz * 0.9f) * (u_world_sz * 0.9f);
    bool any_smoke_anim = false;
    bool any_vis_targeting = false;

    for (auto &skv : stack_buckets) {
        StackBucket &sb = skv.second;
        const int32_t cnt = static_cast<int32_t>(sb.uids.size());
        const UnitData &lead = uvec[sb.lead_idx];
        const int32_t cid = sb.country_id;
        const bool is_mine = (cid == player_cid);
        const float inv_n = 1.0f / static_cast<float>(std::max(1, cnt));
        const float px = sb.sum_x * inv_n;
        const float py = sb.sum_y * inv_n;
        const float tpx = px + wrap_world_dx(px, lead.target_x * map_scale);
        const float tpy = lead.target_y * map_scale;

        render_stacks_hit.push_back({cid, px, py, std::move(sb.uids)});

        float fx = std::cos(lead.facing_angle);
        float fy = std::sin(lead.facing_angle);
        float recoil_px = 0.0f;
        float hit_flash = 0.0f;
        if (const UnitVisState *vs = render_unit_vis.find_ptr(lead.id)) {
            fx = vs->fx;
            fy = vs->fy;
            recoil_px = vs->recoil;
            hit_flash = vs->hit_flash;
        }
        const float dx_draw = px - fx * (recoil_px * inv_z);
        const float dy_draw = py - fy * (recoil_px * inv_z);

        // Movement / Retreat lines -> Layer 2 ground
        const float m_dx = tpx - px;
        const float m_dy = tpy - py;
        const float m_dist = std::sqrt(m_dx * m_dx + m_dy * m_dy);
        if (sb.any_routing && m_dist > 3.5f * inv_z) {
            const float rx = m_dx / m_dist;
            const float ry = m_dy / m_dist;
            const float rlen = std::min(m_dist, 28.0f * inv_z);
            const float ex = px + rx * rlen;
            const float ey = py + ry * rlen;
            const Color r_col(0.76f, 0.34f, 0.34f, 0.80f);
            batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground, px, py, ex, ey, 1.5f * inv_z, r_col);
            const float ppx = -ry;
            const float ppy = rx;
            batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground, ex, ey, ex - rx * 5.0f * inv_z + ppx * 3.2f * inv_z, ey - ry * 5.0f * inv_z + ppy * 3.2f * inv_z, 1.4f * inv_z, r_col);
            batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground, ex, ey, ex - rx * 5.0f * inv_z - ppx * 3.2f * inv_z, ey - ry * 5.0f * inv_z - ppy * 3.2f * inv_z, 1.4f * inv_z, r_col);
        } else if (sb.any_sel && is_mine && m_dist > 4.0f * inv_z) {
            batch_line(rb_pts_ground, rb_col_ground, rb_idx_ground, px, py, tpx, tpy, 1.8f * inv_z, Color(0.32f, 0.92f, 0.58f, 0.88f));
            batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, tpx, tpy, 3.4f * inv_z, 10, Color(0.32f, 0.92f, 0.58f, 0.95f));
        }

        // Direct-fire dashed targeting line -> Layer 2 ground
        if (lead.target_unit_id > 0) {
            any_vis_targeting = true;
            const float mdx = px - mouse_world.x;
            const float mdy = py - mouse_world.y;
            const bool is_hov = (mdx * mdx + mdy * mdy <= hover_r2);
            if (sb.any_sel || is_hov || z >= 2.2f) {
                float twx = 0.0f, twy = 0.0f;
                bool has_t = false;
                if (const UnitVisState *tvs = render_unit_vis.find_ptr(lead.target_unit_id)) {
                    twx = tvs->x; twy = tvs->y; has_t = true;
                } else if (const UnitData *tu = units.find_ptr(lead.target_unit_id)) {
                    twx = tu->x * map_scale; twy = tu->y * map_scale; has_t = true;
                }
                if (has_t) {
                    const float twx_u = dx_draw + wrap_world_dx(dx_draw, twx);
                    batch_dashed_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                                      dx_draw, dy_draw, twx_u, twy, 1.0f * inv_z, 4.0f * inv_z,
                                      Color(0.98f, 0.56f, 0.22f, sb.any_sel ? 0.78f : 0.52f));
                }
            }
        }

        const CountryData *cp = get_country_ptr(cid);
        const Color c_col = cp ? rgb_u32_to_color(cp->color_rgb, 1.0f)
                               : (is_mine ? Color(0.32f, 0.85f, 0.54f, 1.0f) : Color(0.92f, 0.36f, 0.34f, 1.0f));
        const Color ring_col = sb.any_sel ? Color(0.98f, 0.88f, 0.28f, 0.98f)
                             : (sb.any_routing ? Color(0.74f, 0.36f, 0.36f, 0.86f)
                             : (sb.any_cbt ? Color(0.98f, 0.52f, 0.16f, 0.92f)
                                           : Color(c_col.r, c_col.g, c_col.b, 0.82f)));

        if (sb.any_sel || sb.any_cbt) {
            batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground,
                       dx_draw, dy_draw + u_half * 0.42f, u_half * 0.62f, 16,
                       (sb.any_sel ? 2.0f : 1.35f) * inv_z, ring_col);
        }

        // 2.5D Isometric Miniature -> Layer 3 SpriteAtlas (1 single GPU draw call for ALL units!)
        const Color tint = sb.any_routing ? Color(0.72f, 0.62f, 0.62f, 0.86f)
                         : ((hit_flash > 0.05f) ? Color(1.0f + hit_flash * 0.55f, 1.0f + hit_flash * 0.35f, 1.0f - hit_flash * 0.15f, 1.0f)
                                                : Color(1.0f, 1.0f, 1.0f, 1.0f));
        if (sb.type_code < 17 || sb.type_code == 21 || sb.type_code == 22) {
            const RenderAtlasRect &suv = render_sprite_uvs[sb.type_code];
            if (suv.valid) {
                if (sb.is_rot_air) {
                    const float len_f = std::sqrt(fx * fx + fy * fy);
                    const float ca = (len_f > 1e-4f) ? (fx / len_f) : 1.0f;
                    const float sa = (len_f > 1e-4f) ? (fy / len_f) : 0.0f;
                    batch_tex_quad_rot(rb_pts_sprites, rb_col_sprites, rb_uv_sprites, rb_idx_sprites,
                                       dx_draw, dy_draw, u_half, u_half, ca, sa,
                                       suv.u0, suv.v0, suv.u1, suv.v1, tint);
                } else if (fx < -0.15f) {
                    batch_tex_quad(rb_pts_sprites, rb_col_sprites, rb_uv_sprites, rb_idx_sprites,
                                   dx_draw - u_half, dy_draw - u_half, dx_draw + u_half, dy_draw + u_half,
                                   suv.u1, suv.v0, suv.u0, suv.v1, tint);
                } else {
                    batch_tex_quad(rb_pts_sprites, rb_col_sprites, rb_uv_sprites, rb_idx_sprites,
                                   dx_draw - u_half, dy_draw - u_half, dx_draw + u_half, dy_draw + u_half,
                                   suv.u0, suv.v0, suv.u1, suv.v1, tint);
                }
            }
        }

        // Small crisp country flag chip (top-left) -> border in Layer 4, texture in Layer 5 FlagAtlas
        if (cid > 0 && static_cast<size_t>(cid) < render_flag_uvs.size()) {
            const RenderAtlasRect &fuv = render_flag_uvs[static_cast<size_t>(cid)];
            if (fuv.valid) {
                const float fl_w = 11.0f * inv_z;
                const float fl_h = 7.0f * inv_z;
                const float fl_x = dx_draw - u_half * 0.95f;
                const float fl_y = dy_draw - u_half * 0.88f;
                batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui,
                           fl_x - 0.8f * inv_z, fl_y - 0.8f * inv_z,
                           fl_x + fl_w + 0.8f * inv_z, fl_y + fl_h + 0.8f * inv_z,
                           Color(0.05f, 0.07f, 0.11f, 0.92f));
                batch_tex_quad(rb_pts_flags, rb_col_flags, rb_uv_flags, rb_idx_flags,
                               fl_x, fl_y, fl_x + fl_w, fl_y + fl_h,
                               fuv.u0, fuv.v0, fuv.u1, fuv.v1, Color(1.0f, 1.0f, 1.0f, 1.0f));
            }
        }

        // HP & Org micro-bars -> Layer 4
        const float hp_frac = std::clamp(sb.hp_sum * inv_n, 0.0f, 1.0f);
        const float org_frac = std::clamp(sb.org_sum * inv_n, 0.0f, 1.0f);
        if (sb.any_sel || sb.any_cbt || sb.any_routing || hp_frac < 0.98f || z >= 1.15f) {
            const float bar_w = std::max(20.0f * inv_z, u_world_sz * 0.78f);
            const float bar_h = 2.4f * inv_z;
            const float bar_x = dx_draw - bar_w * 0.5f;
            const float bar_y = dy_draw + u_half * 0.72f;
            const Color hp_col = (hp_frac > 0.55f) ? Color(0.24f, 0.92f, 0.48f, 1.0f)
                               : ((hp_frac > 0.28f) ? Color(0.96f, 0.80f, 0.24f, 1.0f)
                                                    : Color(0.96f, 0.26f, 0.22f, 1.0f));
            const Color org_col = sb.any_routing ? Color(0.78f, 0.36f, 0.36f, 1.0f) : Color(0.42f, 0.84f, 1.0f, 1.0f);
            batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui,
                       bar_x - 0.7f * inv_z, bar_y - 0.7f * inv_z,
                       bar_x + bar_w + 0.7f * inv_z, bar_y + bar_h * 2.0f + 1.3f * inv_z,
                       Color(0.04f, 0.06f, 0.10f, 0.92f));
            batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, bar_x, bar_y, bar_x + bar_w * hp_frac, bar_y + bar_h, hp_col);
            const float oy = bar_y + bar_h + 0.7f * inv_z;
            batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, bar_x, oy, bar_x + bar_w * org_frac, oy + bar_h * 0.74f, org_col);
        }

        // Damaged vehicle rising smoke plume when HP < 40%
        if (hp_frac < 0.40f && z >= 1.1f) {
            any_smoke_anim = true;
            const float sm_ph = std::fmod(time_sec * 1.4f + static_cast<float>(lead.id % 1000) * 0.37f, 1.0f);
            const float sm_x = dx_draw + std::sin(time_sec * 3.0f + static_cast<float>(lead.id % 1000)) * 2.0f * inv_z;
            const float sm_y = dy_draw - (3.0f + sm_ph * 12.0f) * inv_z;
            batch_circle_filled(rb_pts_ui, rb_col_ui, rb_idx_ui, sm_x, sm_y, (1.8f + sm_ph * 3.2f) * inv_z, 8,
                                Color(0.22f, 0.24f, 0.28f, (1.0f - sm_ph) * 0.52f));
        }

        // Honest Tight-Tile Stack Counter Pill ("x8") -> bg/border in Layer 4, text in Layer 7
        if (cnt > 1) {
            char tbuf[16];
            const int tlen = std::snprintf(tbuf, sizeof(tbuf), "x%d", cnt);
            const float pill_w = (10.0f + static_cast<float>(tlen) * 6.2f) * inv_z;
            const float pill_h = 13.0f * inv_z;
            const float pill_x = dx_draw + u_half * 0.22f;
            const float pill_y = dy_draw + u_half * 0.16f;
            batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, pill_x, pill_y, pill_x + pill_w, pill_y + pill_h, Color(0.05f, 0.08f, 0.14f, 0.95f));
            batch_rect_outline(rb_pts_ui, rb_col_ui, rb_idx_ui, pill_x, pill_y, pill_x + pill_w, pill_y + pill_h, 1.1f * inv_z, ring_col);
            pending_texts.push_back({pill_x + 3.5f * inv_z, pill_y + 10.0f * inv_z, 10, Color(0.98f, 0.96f, 0.84f, 1.0f), std::string(tbuf)});
        }

        // Encircled warning diamond
        if (sb.any_enc) {
            batch_diamond(rb_pts_ui, rb_col_ui, rb_idx_ui, dx_draw + u_half * 0.78f, dy_draw - u_half * 0.72f, 3.5f * inv_z, Color(0.98f, 0.72f, 0.14f, 1.0f));
        }

        // Transport Ship Embarked Cargo Pill ("3/5") in Digital HQ graphite/amber palette
        if (lead.cached_is_transport && (lead.cached_cargo_count > 0 || sb.any_sel)) {
            char cbuf[16];
            const int clen = std::snprintf(cbuf, sizeof(cbuf), "%d/5", lead.cached_cargo_count);
            const float cp_w = (9.0f + static_cast<float>(clen) * 5.8f) * inv_z;
            const float cp_h = 12.0f * inv_z;
            const float cp_x = dx_draw - cp_w * 0.5f;
            const float cp_y = dy_draw - u_half * 1.15f - cp_h;
            const Color brd = (lead.cached_cargo_count > 0) ? Color(0.85f, 0.61f, 0.15f, 0.96f) : Color(0.32f, 0.52f, 0.60f, 0.85f);
            batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, cp_x, cp_y, cp_x + cp_w, cp_y + cp_h, Color(0.08f, 0.09f, 0.08f, 0.94f));
            batch_rect_outline(rb_pts_ui, rb_col_ui, rb_idx_ui, cp_x, cp_y, cp_x + cp_w, cp_y + cp_h, 1.0f * inv_z, brd);
            pending_texts.push_back({cp_x + 3.5f * inv_z, cp_y + 9.2f * inv_z, 9, Color(0.95f, 0.88f, 0.68f, 1.0f), std::string(cbuf)});
        }

        // Naval Escort / Blockade visual tether when selected
        if (lead.domain == 2 && sb.any_sel && is_mine) {
            if (lead.naval_mission == 3u && lead.escort_target_id > 0) {
                if (const UnitData *etu = units.find_ptr(lead.escort_target_id)) {
                    batch_dashed_line(rb_pts_ground, rb_col_ground, rb_idx_ground,
                                      dx_draw, dy_draw, etu->x * map_scale, etu->y * map_scale,
                                      1.2f * inv_z, 5.0f * inv_z, Color(0.34f, 0.64f, 0.76f, 0.78f));
                }
            } else if (lead.naval_mission == 5u) {
                batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground,
                           tpx, tpy, 14.0f * map_scale, 20, 1.3f * inv_z, Color(0.82f, 0.36f, 0.24f, 0.55f));
            }
        }

        // Active Air Sortie mission ring & RTB indicator
        if (lead.domain == 1 && lead.air_mission != 0u) {
            if (sb.any_sel && is_mine && lead.air_mission != 4u) {
                const float apx = lead.target_x * map_scale;
                const float apy = lead.target_y * map_scale;
                const Color acol = (lead.air_mission == 2u) ? Color(0.86f, 0.58f, 0.18f, 0.50f) : Color(0.35f, 0.64f, 0.76f, 0.48f);
                batch_dashed_line(rb_pts_ground, rb_col_ground, rb_idx_ground, dx_draw, dy_draw, apx, apy, 1.0f * inv_z, 5.0f * inv_z, acol);
                batch_ring(rb_pts_ground, rb_col_ground, rb_idx_ground, apx, apy, 16.0f * map_scale, 20, 1.15f * inv_z, acol);
            }
            if (lead.air_mission == 4u && (sb.any_sel || z >= 1.3f)) {
                const float rp_w = 24.0f * inv_z;
                const float rp_h = 11.0f * inv_z;
                const float rp_x = dx_draw - rp_w * 0.5f;
                const float rp_y = dy_draw - u_half * 1.12f - rp_h;
                batch_quad(rb_pts_ui, rb_col_ui, rb_idx_ui, rp_x, rp_y, rp_x + rp_w, rp_y + rp_h, Color(0.10f, 0.11f, 0.10f, 0.92f));
                batch_rect_outline(rb_pts_ui, rb_col_ui, rb_idx_ui, rp_x, rp_y, rp_x + rp_w, rp_y + rp_h, 0.9f * inv_z, Color(0.82f, 0.62f, 0.22f, 0.90f));
                pending_texts.push_back({rp_x + 3.0f * inv_z, rp_y + 8.6f * inv_z, 8, Color(0.95f, 0.85f, 0.58f, 1.0f), "RTB"});
            }
        }
    }

    // 9. Layer 6: Combat VFX (Muzzle flashes, Direct-fire tracers, Artillery arcs, Impact & Kill explosions)
    for (const RenderTracer &tr : render_tracers) {
        if (!cam_has_wrap(tr.x0, tr.y0) && !cam_has_wrap(tr.x1, tr.y1)) continue;
        const float frac = std::clamp(tr.t / std::max(0.05f, tr.dur), 0.0f, 1.0f);
        const float ddx = tr.x1 - tr.x0;
        const float ddy = tr.y1 - tr.y0;
        const float d2 = ddx * ddx + ddy * ddy;
        const float dist = (d2 > 0.01f) ? std::sqrt(d2) : 1.0f;
        const float dir_x = (d2 > 0.01f) ? (ddx / dist) : 1.0f;
        const float dir_y = (d2 > 0.01f) ? (ddy / dist) : 0.0f;
        const float mz_x = tr.x0 + dir_x * (u_half * 0.55f);
        const float mz_y = tr.y0 + dir_y * (u_half * 0.55f);

        if (frac < 0.28f) {
            const float mf_r = ((tr.wtype <= 1) ? 2.6f : ((tr.wtype == 2) ? 4.4f : 5.2f)) * (1.0f - frac * 2.2f) * inv_z;
            if (mf_r > 0.4f * inv_z) {
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, mz_x, mz_y, mf_r * 1.45f, 8, Color(1.0f, 0.56f, 0.14f, 0.58f));
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, mz_x, mz_y, mf_r * 0.75f, 8, Color(1.0f, 0.97f, 0.82f, 0.96f));
            }
        }

        if (tr.wtype == 3 || tr.wtype == 4 || tr.wtype == 6) {
            const float arc_h = std::clamp(dist * ((tr.wtype == 6) ? 0.26f : 0.34f), 8.0f * inv_z, 42.0f * inv_z);
            const float hx = mz_x + (tr.x1 - mz_x) * frac;
            const float hy = mz_y + (tr.y1 - mz_y) * frac - std::sin(frac * kPi) * arc_h;
            const float tail_f = std::max(0.0f, frac - 0.22f);
            const float tx_p = mz_x + (tr.x1 - mz_x) * tail_f;
            const float ty_p = mz_y + (tr.y1 - mz_y) * tail_f - std::sin(tail_f * kPi) * arc_h;
            const Color col_sh = (tr.wtype == 6) ? Color(0.86f, 0.78f, 0.56f, 0.94f)
                               : ((tr.wtype == 3) ? Color(1.0f, 0.62f, 0.18f, 0.95f) : Color(1.0f, 0.38f, 0.20f, 0.96f));
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_p, ty_p, hx, hy, ((tr.wtype == 4) ? 2.0f : 1.75f) * inv_z, col_sh);
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, hx, hy, 2.2f * inv_z, 8, Color(1.0f, 0.96f, 0.82f, 0.98f));
        } else if (tr.wtype == 5) {
            // Air-to-air guided missile: thin ivory-steel smoke trail + bright amber-white warhead
            const float tail_f = std::max(0.0f, frac - 0.42f);
            const float mid_f = std::max(0.0f, frac - 0.14f);
            const float hx = mz_x + (tr.x1 - mz_x) * frac;
            const float hy = mz_y + (tr.y1 - mz_y) * frac;
            const float mx = mz_x + (tr.x1 - mz_x) * mid_f;
            const float my = mz_y + (tr.y1 - mz_y) * mid_f;
            const float tx_p = mz_x + (tr.x1 - mz_x) * tail_f;
            const float ty_p = mz_y + (tr.y1 - mz_y) * tail_f;
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_p, ty_p, mx, my, 1.35f * inv_z, Color(0.76f, 0.82f, 0.86f, 0.58f));
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, mx, my, hx, hy, 1.85f * inv_z, Color(0.96f, 0.86f, 0.58f, 0.95f));
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, hx, hy, 2.0f * inv_z, 8, Color(1.0f, 0.98f, 0.90f, 0.98f));
        } else if (tr.wtype == 7) {
            // Air-to-ground CAS strafe / rocket burst: twin offset amber autocannon streams
            const float tail_f = std::max(0.0f, frac - 0.30f);
            const float px_n = -dir_y * 2.2f * inv_z;
            const float py_n = dir_x * 2.2f * inv_z;
            const float hx = mz_x + (tr.x1 - mz_x) * frac;
            const float hy = mz_y + (tr.y1 - mz_y) * frac;
            const float tx_p = mz_x + (tr.x1 - mz_x) * tail_f;
            const float ty_p = mz_y + (tr.y1 - mz_y) * tail_f;
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_p + px_n, ty_p + py_n, hx + px_n * 0.4f, hy + py_n * 0.4f, 1.35f * inv_z, Color(0.96f, 0.72f, 0.24f, 0.94f));
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_p - px_n, ty_p - py_n, hx - px_n * 0.4f, hy - py_n * 0.4f, 1.35f * inv_z, Color(0.96f, 0.58f, 0.18f, 0.92f));
        } else {
            const float tail_f = std::max(0.0f, frac - ((tr.wtype <= 1) ? 0.28f : 0.22f));
            const float hx = mz_x + (tr.x1 - mz_x) * frac;
            const float hy = mz_y + (tr.y1 - mz_y) * frac;
            const float tx_p = mz_x + (tr.x1 - mz_x) * tail_f;
            const float ty_p = mz_y + (tr.y1 - mz_y) * tail_f;
            const Color col_tr = (tr.wtype == 0) ? Color(1.0f, 0.92f, 0.64f, 0.90f)
                               : ((tr.wtype == 1) ? Color(1.0f, 0.82f, 0.32f, 0.94f)
                                                  : Color(1.0f, 0.58f, 0.16f, 0.98f));
            const float wid = ((tr.wtype == 0) ? 1.1f : ((tr.wtype == 1) ? 1.5f : 2.1f)) * inv_z;
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_p, ty_p, hx, hy, wid, col_tr);
            if (tr.wtype == 2) {
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, hx, hy, 1.9f * inv_z, 8, Color(1.0f, 0.96f, 0.80f, 0.98f));
            }
        }
    }

    for (const RenderExplosion &ex : render_explosions) {
        if (!cam_has_wrap(ex.x, ex.y)) continue;
        const float frac = std::clamp(ex.t / std::max(0.05f, ex.dur), 0.0f, 1.0f);
        const float inv_f = 1.0f - frac;
        const float r_out = (3.5f + frac * 7.5f) * ex.size * inv_z;
        batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, ex.x, ex.y, r_out, 12,
                            Color(1.0f, 0.44f, 0.12f, inv_f * (ex.is_kill ? 0.68f : 0.45f)));
        batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, ex.x, ex.y, r_out * 0.52f, 10,
                            Color(1.0f, 0.94f, 0.72f, inv_f * 0.92f));
        if (ex.is_kill || ex.size >= 1.0f) {
            batch_ring(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, ex.x, ex.y, r_out * 1.25f, 14, 1.3f * inv_z,
                       Color(0.98f, 0.68f, 0.24f, inv_f * 0.72f));
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, ex.x, ex.y - frac * 8.5f * inv_z,
                                (2.2f + frac * 4.5f) * ex.size * inv_z, 10,
                                Color(0.35f, 0.36f, 0.40f, inv_f * 0.48f));
        }
    }

    // 9b. Authoritative Ballistic Missiles (Tactical Parabola + Strategic 3-Phase ICBM Arc)
    if (!active_missiles.empty()) {
        const float sc_m = grid_scale_factor();
        for (const ActiveMissile &m : active_missiles) {
            const float tx_w = wrap_x(m.tx) * map_scale;
            const float ty_w = m.ty * map_scale;
            const float blast_w = (m.strategic ? 16.0f : 9.0f) * sc_m * map_scale;

            // Target impact reticle (muted crimson-amber Digital HQ ring + crosshair)
            if (cam_has_wrap(tx_w, ty_w, blast_w + 40.0f * inv_z)) {
                const float pulse = 0.65f + 0.35f * std::sin(time_sec * 8.0f);
                const Color rcol(0.84f, 0.28f, 0.22f, 0.55f * pulse);
                batch_ring(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_w, ty_w, blast_w, 22, 1.35f * inv_z, rcol);
                const float cr = 7.0f * inv_z;
                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_w - cr, ty_w, tx_w + cr, ty_w, 1.2f * inv_z, Color(0.92f, 0.62f, 0.24f, 0.85f));
                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tx_w, ty_w - cr, tx_w, ty_w + cr, 1.2f * inv_z, Color(0.92f, 0.62f, 0.24f, 0.85f));
            }

            // Sample full trajectory curve (24 segments, continuously unwrapped across 180 deg Pacific seam!)
            constexpr int kArcSteps = 24;
            float prev_x = 0.0f, prev_y = 0.0f;
            const float sx_w = wrap_x(m.sx) * map_scale;
            const float arc_dx_w = wrap_dx(m.sx, m.tx) * map_scale;
            const Color arc_plan_col = m.strategic ? Color(0.76f, 0.34f, 0.26f, 0.34f) : Color(0.82f, 0.58f, 0.24f, 0.38f);
            for (int s = 0; s <= kArcSteps; ++s) {
                const float sf = static_cast<float>(s) / static_cast<float>(kArcSteps);
                float gx = 0.0f, gy = 0.0f, galt = 0.0f, gang = 0.0f;
                uint8_t gph = 0u;
                eval_missile_trajectory(m, sf, gx, gy, galt, gang, gph);
                const float wx = sx_w + arc_dx_w * sf;
                const float wy = (gy - galt) * map_scale;
                if (s > 0 && (s % 2 == 1 || sf <= m.progress)) {
                    if (cam_has_wrap(wrap_x(wx / map_scale) * map_scale, wy, 40.0f * inv_z) ||
                        cam_has_wrap(wrap_x(prev_x / map_scale) * map_scale, prev_y, 40.0f * inv_z)) {
                        if (sf <= m.progress) {
                            const float age = std::clamp(1.0f - (m.progress - sf) / 0.34f, 0.0f, 1.0f);
                            if (age > 0.01f) {
                                const Color plume = (gph == 1u && m.strategic)
                                    ? Color(0.84f, 0.86f, 0.88f, age * 0.72f)
                                    : Color(0.94f, 0.64f, 0.24f, age * 0.88f);
                                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, prev_x, prev_y, wx, wy,
                                           ((m.strategic ? 2.6f : 2.0f) * (0.45f + 0.55f * age)) * inv_z, plume);
                            } else {
                                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, prev_x, prev_y, wx, wy, 1.0f * inv_z, Color(0.52f, 0.54f, 0.52f, 0.24f));
                            }
                        } else {
                            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, prev_x, prev_y, wx, wy, 1.0f * inv_z, arc_plan_col);
                        }
                    }
                }
                prev_x = wx;
                prev_y = wy;
            }

            // Warhead body oriented along tangent angle + exhaust flare
            const float mx = wrap_x(m.cur_x) * map_scale;
            const float my = (m.cur_y - m.alt) * map_scale;
            if (cam_has_wrap(mx, my, 30.0f * inv_z)) {
                const float ca = std::cos(m.angle);
                const float sa = std::sin(m.angle);
                const float mlen = (m.strategic ? 11.5f : 8.5f) * inv_z;
                const float mwid = (m.strategic ? 3.2f : 2.4f) * inv_z;
                const float tail_x = mx - ca * mlen;
                const float tail_y = my - sa * mlen;
                const float nose_x = mx + ca * (mlen * 0.45f);
                const float nose_y = my + sa * (mlen * 0.45f);
                // Ground shadow directly beneath missile
                batch_circle_filled(rb_pts_ground, rb_col_ground, rb_idx_ground, mx, m.cur_y * map_scale,
                                    3.2f * inv_z, 8, Color(0.04f, 0.05f, 0.04f, 0.36f));
                // Exhaust flare
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tail_x, tail_y, (m.strategic ? 4.4f : 3.2f) * inv_z,
                                    10, Color(0.96f, 0.62f, 0.20f, 0.72f));
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tail_x, tail_y, (m.strategic ? 2.2f : 1.6f) * inv_z,
                                    8, Color(1.0f, 0.96f, 0.84f, 0.98f));
                // Fuselage + crimson/amber nosecone
                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, tail_x, tail_y, mx, my, mwid, Color(0.86f, 0.87f, 0.85f, 0.98f));
                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, mx, my, nose_x, nose_y, mwid * 0.75f, Color(0.88f, 0.30f, 0.20f, 0.98f));
            }
        }
    }

    // 9c. Multi-Phase Nuclear Mushroom Cloud & ABM Intercept VFX (Restrained Digital HQ atmospheric palette, ZERO acid neon)
    if (!render_nuke_clouds.empty()) {
        for (const RenderNukeCloud &nc : render_nuke_clouds) {
            const float f = std::clamp(nc.t / std::max(0.2f, nc.dur), 0.0f, 1.0f);
            const float vis_r = std::max(nc.max_r * 1.15f, (nc.strategic ? 44.0f : 30.0f) * inv_z);
            if (!cam_has_wrap(nc.x, nc.y, vis_r * 3.5f)) continue;

            if (nc.intercepted) {
                const float inv_f = 1.0f - f;
                const float alt_y = nc.y - 26.0f * inv_z;
                const float ring_r = (6.0f + f * 32.0f) * inv_z;
                batch_ring(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x, alt_y, ring_r, 20, 1.8f * inv_z,
                           Color(0.56f, 0.78f, 0.88f, inv_f * 0.85f));
                if (f < 0.35f) {
                    const float ff = 1.0f - f / 0.35f;
                    batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x, alt_y, (10.0f * ff + 3.0f) * inv_z,
                                        14, Color(0.95f, 0.98f, 1.0f, ff * 0.95f));
                }
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x + 4.0f * f * inv_z, alt_y - 3.0f * f * inv_z,
                                    (5.0f + f * 12.0f) * inv_z, 12, Color(0.68f, 0.73f, 0.76f, inv_f * 0.42f));
                continue;
            }

            // Phase 1 (0.00..0.10): Thermal Flash & Expanding Ground Shockwave
            if (f < 0.14f) {
                const float pf = f / 0.14f;
                const float flash_a = (1.0f - pf) * (1.0f - pf);
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x, nc.y, vis_r * (0.55f + pf * 1.15f),
                                    22, Color(0.96f, 0.78f, 0.42f, flash_a * 0.55f));
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x, nc.y, vis_r * (0.35f + pf * 0.45f),
                                    18, Color(1.0f, 0.96f, 0.88f, flash_a * 0.96f));
            }
            if (f < 0.28f) {
                const float sf = f / 0.28f;
                const float sw_r = vis_r * (0.25f + sf * 2.15f);
                const float sw_a = (1.0f - sf) * 0.78f;
                batch_ring(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x, nc.y, sw_r, 28,
                           std::max(1.8f * inv_z, vis_r * 0.08f * (1.0f - sf * 0.5f)),
                           Color(0.92f, 0.82f, 0.62f, sw_a));
                batch_ring(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x, nc.y, sw_r * 0.78f, 24,
                           std::max(1.2f * inv_z, vis_r * 0.05f),
                           Color(0.62f, 0.56f, 0.46f, sw_a * 0.55f));
            }

            // Phase 2 & 3 (0.03..1.00): Rising Stem, Billowing Mushroom Cap, Downwind Drift & Ash Dispersion
            const float rise = std::clamp((f - 0.02f) / 0.34f, 0.0f, 1.0f);
            const float rise_ease = 1.0f - (1.0f - rise) * (1.0f - rise);
            const float fade = (f < 0.62f) ? 1.0f : std::clamp(1.0f - (f - 0.62f) / 0.38f, 0.0f, 1.0f);
            const float glow = std::clamp(1.0f - f / 0.42f, 0.0f, 1.0f);
            const float drift_frac = std::clamp((f - 0.30f) / 0.70f, 0.0f, 1.0f);
            const float wx_d = std::cos(nc.wind_angle) * vis_r * 1.45f * drift_frac;
            const float wy_d = std::sin(nc.wind_angle) * vis_r * 1.15f * drift_frac;

            const float stem_h = vis_r * (0.30f + 1.55f * rise_ease);
            const float cap_x = nc.x + wx_d;
            const float cap_y = nc.y - stem_h + wy_d * 0.45f;
            const float cap_rx = vis_r * (0.48f + 0.58f * rise_ease + 0.45f * drift_frac);
            const float cap_ry = vis_r * (0.34f + 0.32f * rise_ease + 0.14f * drift_frac);

            // Ground dust skirt / base surge
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, nc.x + wx_d * 0.25f, nc.y + wy_d * 0.15f,
                                vis_r * (0.46f + 0.45f * rise_ease), 18,
                                Color(0.28f, 0.27f, 0.24f, fade * 0.54f));

            // Rising stem (tapered charcoal/ash column)
            const float stem_w = vis_r * (0.28f + 0.10f * rise_ease);
            batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx,
                       nc.x, nc.y, cap_x, cap_y + cap_ry * 0.25f,
                       stem_w, Color(0.24f, 0.24f, 0.22f, fade * 0.76f));
            if (glow > 0.04f) {
                batch_line(rb_pts_vfx, rb_col_vfx, rb_idx_vfx,
                           nc.x, nc.y, cap_x, cap_y + cap_ry * 0.35f,
                           stem_w * 0.44f, Color(0.84f, 0.46f, 0.18f, glow * 0.64f));
            }

            // Mid-stem condensation collar ring
            if (rise_ease > 0.35f && f < 0.75f) {
                const float col_x = nc.x + wx_d * 0.48f;
                const float col_y = nc.y - stem_h * 0.54f + wy_d * 0.22f;
                batch_ring(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, col_x, col_y,
                           stem_w * 0.92f, 16, std::max(1.4f * inv_z, vis_r * 0.06f),
                           Color(0.76f, 0.75f, 0.70f, fade * 0.42f));
            }

            // Billowing layered mushroom cap (back shadow -> left/right lobes -> center dome -> warm lit underside)
            const Color col_ash_dark(0.22f, 0.23f, 0.21f, fade * 0.86f);
            const Color col_ash_mid(0.36f, 0.36f, 0.33f, fade * 0.84f);
            const Color col_ash_top(0.54f, 0.53f, 0.48f, fade * 0.72f);
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x - cap_rx * 0.44f, cap_y + cap_ry * 0.08f, cap_ry * 0.86f, 16, col_ash_dark);
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x + cap_rx * 0.44f, cap_y + cap_ry * 0.08f, cap_ry * 0.86f, 16, col_ash_dark);
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x, cap_y - cap_ry * 0.14f, cap_ry * 1.04f, 18, col_ash_mid);
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x - cap_rx * 0.20f, cap_y - cap_ry * 0.34f, cap_ry * 0.68f, 14, col_ash_top);
            batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x + cap_rx * 0.22f, cap_y - cap_ry * 0.28f, cap_ry * 0.64f, 14, col_ash_top);

            if (glow > 0.02f) {
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x, cap_y + cap_ry * 0.22f, cap_ry * 0.76f, 16,
                                    Color(0.85f, 0.48f, 0.16f, glow * 0.76f));
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, cap_x, cap_y + cap_ry * 0.18f, cap_ry * 0.42f, 12,
                                    Color(0.98f, 0.80f, 0.36f, glow * 0.88f));
            }

            // Downwind ash/fallout plume trail emerging in Phase 3
            if (drift_frac > 0.05f) {
                const float p_x = cap_x + std::cos(nc.wind_angle) * cap_rx * 0.75f;
                const float p_y = cap_y + std::sin(nc.wind_angle) * cap_ry * 0.65f;
                batch_circle_filled(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, p_x, p_y, cap_ry * (0.72f + 0.35f * drift_frac),
                                    14, Color(0.38f, 0.37f, 0.31f, fade * drift_frac * 0.46f));
            }
        }
    }

    // 10. City & Base Spawn Exit Queue Badges ("Выход: N") drawn ABOVE units & VFX
    {
        auto emit_spawn_badge = [&](float sx, float sy, int32_t scnt) {
            if (scnt <= 0) return;
            const float wx = wrap_x(sx) * map_scale;
            const float wy = sy * map_scale;
            if (!cam_has_wrap(wx, wy)) return;
            char sbuf[40];
            std::snprintf(sbuf, sizeof(sbuf), "\xD0\x92\xD1\x8B\xD1\x85\xD0\xBE\xD0\xB4: %d", scnt); // "Выход: %d"
            // UTF-8 char length: "Выход: " is 7 chars + digit count
            int digits = 1;
            for (int v = scnt; v >= 10; v /= 10) digits++;
            const int char_len = 7 + digits;
            const float sq_w = (12.0f + static_cast<float>(char_len) * 5.8f) * inv_z;
            const float sq_h = 15.0f * inv_z;
            const float sq_x = wx - sq_w * 0.5f;
            const float sq_y = wy - 32.0f * inv_z;
            batch_quad(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, sq_x, sq_y, sq_x + sq_w, sq_y + sq_h, Color(0.04f, 0.08f, 0.15f, 0.96f));
            batch_rect_outline(rb_pts_vfx, rb_col_vfx, rb_idx_vfx, sq_x, sq_y, sq_x + sq_w, sq_y + sq_h, 1.1f * inv_z, Color(0.34f, 0.84f, 1.0f, 0.95f));
            pending_texts.push_back({sq_x + 5.5f * inv_z, sq_y + 11.0f * inv_z, 9, Color(0.88f, 0.97f, 1.0f, 1.0f), std::string(sbuf)});
        };

        if (!spawn_release_queue.empty()) {
            rb_spawn_agg.clear();
            for (const auto &ord : spawn_release_queue) {
                if (player_cid > 0 && ord.country_id != player_cid) continue;
                const int64_t key = (static_cast<int64_t>(ord.country_id) << 32) | static_cast<uint32_t>(ord.spawn_source_id);
                auto it = rb_spawn_agg.find(key);
                if (it == rb_spawn_agg.end()) {
                    SpawnQueueBadge b;
                    b.country_id = ord.country_id;
                    b.source_id = ord.spawn_source_id;
                    b.count = 1;
                    if (ord.spawn_source_id < 0) {
                        auto bit = military_bases.find(-ord.spawn_source_id);
                        if (bit == military_bases.end()) continue;
                        b.x = bit->second.x; b.y = bit->second.y;
                    } else {
                        const RegionData *rp = get_region_ptr(ord.spawn_source_id);
                        if (!rp) continue;
                        b.x = rp->cx; b.y = rp->cy;
                    }
                    rb_spawn_agg[key] = b;
                } else {
                    it->second.count++;
                }
            }
            for (const auto &kv : rb_spawn_agg) {
                emit_spawn_badge(kv.second.x, kv.second.y, kv.second.count);
            }
        } else if (!synced_spawn_badges.empty()) {
            for (const auto &b : synced_spawn_badges) {
                if (player_cid > 0 && b.country_id != player_cid) continue;
                emit_spawn_badge(b.x, b.y, b.count);
            }
        }
    }

        // 10b. Mirror ALL batched geometry & texts across every visible repeating horizontal world copy [k_min..k_max]!
    //      Notice how clean this is: canonical [0..world_w) geometry is built ONCE in canonical coordinates above,
    //      then emitted with zero-cost X translation into RenderingServer for every visible copy k in [k_min..k_max]!
    //      Wait: ensure canonical visibility checks above also accept any visible copy via cam_has_wrap!
    rs->canvas_item_clear(canvas_item);

    for (int k_copy = k_min; k_copy <= k_max; ++k_copy) {
        const float x_shift = static_cast<float>(k_copy) * world_w;
        rs->canvas_item_add_set_transform(canvas_item, Transform2D(1.0f, 0.0f, 0.0f, 1.0f, x_shift, 0.0f));
        submit_textured_batch(rs, canvas_item, render_sprite_atlas_rid, rb_pts_cities, rb_col_cities, rb_uv_cities, rb_idx_cities,
                              pk_pts, pk_cols, pk_uvs, pk_idx, pk_empty_i32, pk_empty_f32);
        submit_untextured_batch(rs, canvas_item, rb_pts_ground, rb_col_ground, rb_idx_ground, pk_pts, pk_cols, pk_idx);
        submit_textured_batch(rs, canvas_item, render_sprite_atlas_rid, rb_pts_sprites, rb_col_sprites, rb_uv_sprites, rb_idx_sprites,
                              pk_pts, pk_cols, pk_uvs, pk_idx, pk_empty_i32, pk_empty_f32);
        submit_untextured_batch(rs, canvas_item, rb_pts_ui, rb_col_ui, rb_idx_ui, pk_pts, pk_cols, pk_idx);
        submit_textured_batch(rs, canvas_item, render_flag_atlas_rid, rb_pts_flags, rb_col_flags, rb_uv_flags, rb_idx_flags,
                              pk_pts, pk_cols, pk_uvs, pk_idx, pk_empty_i32, pk_empty_f32);
        submit_untextured_batch(rs, canvas_item, rb_pts_vfx, rb_col_vfx, rb_idx_vfx, pk_pts, pk_cols, pk_idx);

        if (!pending_texts.empty() && render_font.is_valid()) {
            rs->canvas_item_add_set_transform(canvas_item, Transform2D(inv_z, 0.0f, 0.0f, inv_z, x_shift, 0.0f));
            for (const auto &pt : pending_texts) {
                render_font->draw_string(canvas_item, Vector2(pt.x * z, pt.y * z),
                                         String::utf8(pt.txt.c_str()), HORIZONTAL_ALIGNMENT_LEFT,
                                         -1.0f, pt.size, pt.col);
            }
        }
    }
    rs->canvas_item_add_set_transform(canvas_item, Transform2D());

    // Only force next-frame redraw when active animations/VFX/smoke/missiles/clouds exist;
    // static units/cities/ground retain their CanvasItem GPU buffer across idle/paused frames!
    render_last_had_targeting = any_vis_targeting;
    render_last_had_motion = any_visible_anim || any_visible_vfx || any_smoke_anim ||
                             !active_missiles.empty() || !render_nuke_clouds.empty();
    return audio_out;
}

} // namespace godot
