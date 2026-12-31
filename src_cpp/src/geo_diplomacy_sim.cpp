#include "world_sim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace godot {

namespace {

constexpr size_t MAX_DIPLO_LEDGER = 4096;
constexpr size_t MAX_RELATION_MODS = 8192;

struct GeoBinW {
    std::vector<uint8_t> &buf;
    template <typename T>
    void pod(const T &v) {
        size_t p = buf.size();
        buf.resize(p + sizeof(T));
        std::memcpy(buf.data() + p, &v, sizeof(T));
    }
    void bytes(const void *ptr, size_t n) {
        if (n == 0) return;
        size_t p = buf.size();
        buf.resize(p + n);
        std::memcpy(buf.data() + p, ptr, n);
    }
    void str(const std::string &s) {
        uint32_t l = static_cast<uint32_t>(s.size());
        pod(l);
        bytes(s.data(), l);
    }
    void i32_vec(const std::vector<int32_t> &v) {
        uint32_t n = static_cast<uint32_t>(v.size());
        pod(n);
        if (n > 0) bytes(v.data(), n * sizeof(int32_t));
    }
};

struct GeoBinR {
    const uint8_t *data = nullptr;
    size_t size = 0;
    size_t &pos;
    bool ok = true;

    template <typename T>
    T pod() {
        T v{};
        if (!ok || pos + sizeof(T) > size) { ok = false; return v; }
        std::memcpy(&v, data + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    bool peek_u32(uint32_t &out) const {
        if (!ok || pos + sizeof(uint32_t) > size) return false;
        std::memcpy(&out, data + pos, sizeof(uint32_t));
        return true;
    }
    bool check_count(uint32_t n, uint32_t limit) {
        if (!ok || n > limit) {
            ok = false;
            return false;
        }
        return true;
    }
    void bytes(void *dst, size_t n) {
        if (!ok || pos + n > size) { ok = false; return; }
        if (n > 0) std::memcpy(dst, data + pos, n);
        pos += n;
    }
    std::string str() {
        uint32_t l = pod<uint32_t>();
        if (!ok || l > (1u << 20) || pos + l > size) { ok = false; return {}; }
        std::string s(reinterpret_cast<const char *>(data + pos), l);
        pos += l;
        return s;
    }
    std::vector<int32_t> i32_vec() {
        uint32_t n = pod<uint32_t>();
        std::vector<int32_t> out;
        if (!ok || n > 100000 || pos + n * sizeof(int32_t) > size) { ok = false; return out; }
        out.resize(n);
        if (n > 0) bytes(out.data(), n * sizeof(int32_t));
        return out;
    }
};

struct ActionSpec {
    int32_t base_tenths;      // Direct effect on target in tenths (+150 = +15.0)
    int32_t ally_pct;         // Secondary effect % on target's allies
    int32_t enemy_pct;        // Secondary effect % on target's enemies (usually negative of direct)
    int32_t duration_days;    // Decay horizon
    int32_t category_cap;     // Hard cap in tenths for this action_type per pair (anti-spam!)
    int32_t global_trust_d;   // Global trust delta on actor
};

ActionSpec get_action_spec(DiploActionType t) {
    switch (t) {
        case DiploActionType::WAR_DECLARED_AGGR:     return {-450,  55, -35, 1095, -600, -75};
        case DiploActionType::WAR_DECLARED_DEF:      return {-240,  25, -20,  540, -350,   0};
        case DiploActionType::CITY_CAPTURED_STRIKE:  return {-140,  35, -25,  540, -350, -15};
        case DiploActionType::NUKE_STRIKE:           return {-750,  70,  40, 1825, -900, -240};
        case DiploActionType::EXPEDITIONARY_SENT:    return { 240,  45, -55,  540,  420,  20};
        case DiploActionType::CITY_LIBERATED:        return { 180,  40, -45,  540,  360,  15};
        case DiploActionType::CONVOY_SUNK:           return {-160,  35, -20,  365, -300, -20};
        case DiploActionType::NAVAL_BLOCKADE:        return {-130,  30, -15,  365, -260, -10};
        case DiploActionType::TRADE_DEAL_FAVORABLE:  return {  95,  25, -20,  240,  220,   5};
        case DiploActionType::TRADE_CONTRACT_BROKEN: return {-150,  30, -10,  365, -300, -30};
        case DiploActionType::TARIFF_HIKE:           return { -85,  20, -10,  240, -200,  -5};
        case DiploActionType::EMBARGO_IMPOSED:       return {-175,  35, -30,  540, -320,  -5};
        case DiploActionType::SECONDARY_SANCTION:    return {-190,  35, -20,  540, -340, -25};
        case DiploActionType::ASSETS_FROZEN:         return {-230,  40, -30,  730, -400, -15};
        case DiploActionType::YIELD_REDIRECTED:      return {-260,  40, -35,  900, -450, -35};
        case DiploActionType::ASSETS_CONFISCATED:    return {-420,  55, -25, 1460, -650, -160};
        case DiploActionType::ASSETS_UNFROZEN:       return { 140,  25, -15,  365,  220,  30};
        case DiploActionType::LOAN_GRANTED:          return { 130,  30, -25,  365,  260,  10};
        case DiploActionType::DEBT_FORGIVEN:         return { 220,  35, -20,  540,  360,  25};
        case DiploActionType::LOAN_DEFAULTED:        return {-280,  40, -10,  900, -450, -85};
        case DiploActionType::TRANSIT_CLOSED:        return {-145,  30, -20,  365, -260, -10};
        case DiploActionType::HUMANITARIAN_AID:      return { 145,  35, -15,  240,  240,  15};
        case DiploActionType::RESOURCE_SUPPLY_GIFT:  return { 135,  30, -30,  270,  250,   8};
        case DiploActionType::DIPLOMATIC_VISIT:      return {  80,  20, -10,  150,  160,   4};
        case DiploActionType::SECURITY_GUARANTEE:    return { 190,  40, -40,  540,  240,  15};
        case DiploActionType::UN_VOTE_SUPPORT:       return { 120,  30, -25,  365,  220,  10};
        case DiploActionType::PACT_BROKEN:           return {-360,  50, -15, 1095, -550, -110};
        case DiploActionType::AID_ACCEPTED_FULL:     return { 260,  50, -60,  730,  450,  25};
        case DiploActionType::AID_ACCEPTED_PARTIAL:  return { 155,  35, -35,  450,  300,  12};
        case DiploActionType::AID_REFUSED_EXPIRED:   return {-240,  40, -15,  730, -420, -45};
        case DiploActionType::PEACE_SIGNED:          return { 180,  25, -10,  365,  250,  20};
        case DiploActionType::ALLIANCE_FORMED:       return { 200,  35, -35,  730,  280,  10};
        case DiploActionType::ULTIMATUM_YIELDED:     return {-380,  55, -20, 1095, -600, -65};
        case DiploActionType::ULTIMATUM_REFUSED:     return {-420,  55, -25, 1095, -600, -70};
    }
    return {50, 20, -10, 180, 150, 0};
}

inline int32_t diminish_pct(int32_t recent_same_count) {
    if (recent_same_count <= 0) return 100;
    if (recent_same_count == 1) return 55;
    if (recent_same_count == 2) return 25;
    return 10;
}

inline uint64_t fnv1a_mix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

} // namespace

// ============================================================================
// DETERMINISTIC RELATION ANALYZER & ACTION LEDGER
// ============================================================================

void PixelWarSim::record_diplomatic_action(int32_t actor_id, int32_t target_id, DiploActionType atype,
                                           int32_t magnitude, uint32_t context_flags) {
    if (!geo_economy_initialized || actor_id <= 0 || target_id <= 0 || actor_id == target_id) return;
    const CountryData *ca = get_country_ptr(actor_id);
    const CountryData *ct = get_country_ptr(target_id);
    if (!ca || !ct) return;

    // Count recent identical actions (within 90 days) for anti-spam diminishing returns!
    int32_t recent_same = 0;
    for (auto it = diplo_action_ledger.rbegin(); it != diplo_action_ledger.rend(); ++it) {
        if (total_sim_days - it->day > 90) break;
        if (it->actor_id == actor_id && it->target_id == target_id && it->action_type == atype) {
            recent_same++;
        }
    }

    // Record into bounded dense ring ledger
    DiplomacyActionRecord rec;
    rec.seq_id = next_action_seq_id++;
    rec.actor_id = actor_id;
    rec.target_id = target_id;
    rec.action_type = atype;
    rec.magnitude = std::clamp(magnitude, 10, 500);
    rec.day = total_sim_days;
    rec.context_flags = context_flags;
    if (diplo_action_ledger.size() >= MAX_DIPLO_LEDGER) {
        diplo_action_ledger.erase(diplo_action_ledger.begin(), diplo_action_ledger.begin() + 512);
    }
    diplo_action_ledger.push_back(rec);

    const ActionSpec spec = get_action_spec(atype);
    const int32_t dim = diminish_pct(recent_same);
    int32_t direct_t = static_cast<int32_t>(
        (static_cast<int64_t>(spec.base_tenths) * static_cast<int64_t>(rec.magnitude) * static_cast<int64_t>(dim)) / 10000LL);
    if ((context_flags & DCTX_PACT_VIOLATION) != 0u && direct_t < 0) direct_t = (direct_t * 135) / 100;
    if ((context_flags & DCTX_DEFAULT_LEGAL) != 0u && direct_t < 0) direct_t = (direct_t * 45) / 100;
    if (direct_t == 0 && spec.base_tenths != 0) direct_t = (spec.base_tenths > 0) ? 5 : -5;

    auto upsert_mod = [&](int32_t subj_id, int32_t val_t, bool is_sec) {
        if (subj_id <= 0 || subj_id == actor_id || val_t == 0) return;
        int32_t cap = is_sec ? (spec.category_cap / 2) : spec.category_cap;
        // Merge with existing modifier of same (actor, subject, action_type, is_sec) respecting strict cap!
        for (auto &m : relation_modifiers) {
            if (m.actor_id == actor_id && m.subject_id == subj_id &&
                m.action_type == atype && m.is_secondary == is_sec &&
                (!is_sec || m.source_target_id == target_id)) {
                int32_t combined = m.current_tenths + val_t;
                if (cap > 0) combined = std::min(combined, cap);
                else if (cap < 0) combined = std::max(combined, cap);
                m.current_tenths = combined;
                m.initial_tenths = combined;
                m.days_left = spec.duration_days;
                m.total_days = spec.duration_days;
                m.created_day = total_sim_days;
                return;
            }
        }
        if (cap > 0) val_t = std::min(val_t, cap);
        else if (cap < 0) val_t = std::max(val_t, cap);
        if (relation_modifiers.size() >= MAX_RELATION_MODS) {
            // Evict oldest small decaying modifier
            auto min_it = std::min_element(relation_modifiers.begin(), relation_modifiers.end(),
                [](const RelationModifier &a, const RelationModifier &b) {
                    return std::abs(a.current_tenths) * a.days_left < std::abs(b.current_tenths) * b.days_left;
                });
            if (min_it != relation_modifiers.end()) *min_it = relation_modifiers.back();
            relation_modifiers.pop_back();
        }
        RelationModifier nm;
        nm.actor_id = actor_id;
        nm.subject_id = subj_id;
        nm.action_type = atype;
        nm.current_tenths = val_t;
        nm.initial_tenths = val_t;
        nm.days_left = spec.duration_days;
        nm.total_days = spec.duration_days;
        nm.is_secondary = is_sec;
        nm.source_target_id = target_id;
        nm.created_day = total_sim_days;
        relation_modifiers.push_back(nm);
    };

    // 1. Direct reaction on target
    upsert_mod(target_id, direct_t, false);

    // 2. Event-driven secondary reaction on target's allies (O(k), NEVER O(N^2)!)
    int32_t ally_t = (direct_t * spec.ally_pct) / 100;
    if (ally_t != 0 && ct->alliance_id > 0 && alliances.count(ct->alliance_id)) {
        const auto &mems = alliances.at(ct->alliance_id).members;
        for (int32_t mid : mems) {
            if (mid != target_id && mid != actor_id) upsert_mod(mid, ally_t, true);
        }
    }

    // 3. Event-driven secondary reaction on target's enemies (helping B upsets enemies of B!)
    int32_t enemy_t = (direct_t * spec.enemy_pct) / 100;
    if (enemy_t != 0 && !ct->wars_with.empty()) {
        for (int32_t eid : ct->wars_with) {
            if (eid != actor_id && eid != target_id) upsert_mod(eid, enemy_t, true);
        }
    }

    // 4. Global trust impact (O(1), read by all nations in get_relations_internal!)
    if (spec.global_trust_d != 0) {
        if (CountryEcoProfile *ea = get_eco_ptr(actor_id)) {
            int32_t gd = (spec.global_trust_d * dim) / 100;
            if ((context_flags & DCTX_DEFAULT_LEGAL) != 0u && gd < 0) gd /= 3;
            ea->global_trust = std::clamp(ea->global_trust + gd, 50, 1000);
        }
    }

    geo_net_version++;
    geo_net_dirty = true;
}

int32_t PixelWarSim::compute_analyzer_relation_bonus_tenths(int32_t a, int32_t b) const {
    if (!geo_economy_initialized || a <= 0 || b <= 0 || a == b) return 0;
    int32_t sum_t = 0;
    for (const auto &m : relation_modifiers) {
        if ((m.actor_id == a && m.subject_id == b) || (m.actor_id == b && m.subject_id == a)) {
            sum_t += m.current_tenths;
        }
    }
    // Global trust reputation factor (deviations from neutral 700 gently shift world opinion!)
    if (const CountryEcoProfile *ea = get_eco_ptr(a)) {
        if (ea->global_trust < 650) sum_t += ((ea->global_trust - 650) * 10) / 30;
        else if (ea->global_trust > 780) sum_t += ((ea->global_trust - 780) * 10) / 40;
    }
    if (const CountryEcoProfile *eb = get_eco_ptr(b)) {
        if (eb->global_trust < 650) sum_t += ((eb->global_trust - 650) * 10) / 30;
    }
    return std::clamp(sum_t, -1000, 1000);
}

Dictionary PixelWarSim::preview_diplomatic_action(int32_t actor_id, int32_t target_id,
                                                  int32_t action_type, int32_t magnitude) const {
    Dictionary out;
    if (actor_id <= 0 || target_id <= 0 || actor_id == target_id) return out;
    DiploActionType atype = static_cast<DiploActionType>(std::clamp(action_type, 0, 31));
    int32_t mag = std::clamp(magnitude, 10, 500);

    int32_t recent_same = 0;
    for (auto it = diplo_action_ledger.rbegin(); it != diplo_action_ledger.rend(); ++it) {
        if (total_sim_days - it->day > 90) break;
        if (it->actor_id == actor_id && it->target_id == target_id && it->action_type == atype) {
            recent_same++;
        }
    }

    const ActionSpec spec = get_action_spec(atype);
    const int32_t dim = diminish_pct(recent_same);
    int32_t direct_t = static_cast<int32_t>(
        (static_cast<int64_t>(spec.base_tenths) * static_cast<int64_t>(mag) * static_cast<int64_t>(dim)) / 10000LL);
    if (direct_t == 0 && spec.base_tenths != 0) direct_t = (spec.base_tenths > 0) ? 5 : -5;

    // Respect per-category cap in preview too so preview == actual 100%!
    int32_t existing_t = 0;
    for (const auto &m : relation_modifiers) {
        if (m.actor_id == actor_id && m.subject_id == target_id && m.action_type == atype && !m.is_secondary) {
            existing_t = m.current_tenths;
            break;
        }
    }
    int32_t capped_after = existing_t + direct_t;
    if (spec.category_cap > 0) capped_after = std::min(capped_after, spec.category_cap);
    else if (spec.category_cap < 0) capped_after = std::max(capped_after, spec.category_cap);
    int32_t effective_direct_t = capped_after - existing_t;

    int32_t ally_t = (direct_t * spec.ally_pct) / 100;
    int32_t enemy_t = (direct_t * spec.enemy_pct) / 100;

    const CountryData *ct = get_country_ptr(target_id);
    int32_t ally_cnt = 0;
    int32_t enemy_cnt = 0;
    std::string enemy_names;
    if (ct) {
        if (ct->alliance_id > 0 && alliances.count(ct->alliance_id)) {
            for (int32_t mid : alliances.at(ct->alliance_id).members) {
                if (mid != target_id && mid != actor_id) ally_cnt++;
            }
        }
        for (int32_t eid : ct->wars_with) {
            if (eid != actor_id && eid != target_id) {
                enemy_cnt++;
                if (enemy_cnt <= 2) {
                    if (!enemy_names.empty()) enemy_names += ", ";
                    if (const CountryData *ce = get_country_ptr(eid)) enemy_names += ce->name;
                }
            }
        }
    }

    double direct_d = static_cast<double>(effective_direct_t) / 10.0;
    double ally_d = static_cast<double>(ally_t) / 10.0;
    double enemy_d = static_cast<double>(enemy_t) / 10.0;

    char buf[256];
    std::string tname = ct ? ct->name : "?";
    if (ally_cnt > 0 && enemy_cnt > 0) {
        std::snprintf(buf, sizeof(buf), "%+.1f к %s, %+.1f к союзникам (%d), %+.1f к врагам (%s)",
                      direct_d, tname.c_str(), ally_d, ally_cnt, enemy_d, enemy_names.c_str());
    } else if (ally_cnt > 0) {
        std::snprintf(buf, sizeof(buf), "%+.1f к %s, %+.1f к союзникам (%d)",
                      direct_d, tname.c_str(), ally_d, ally_cnt);
    } else if (enemy_cnt > 0) {
        std::snprintf(buf, sizeof(buf), "%+.1f к %s, %+.1f к врагам (%s)",
                      direct_d, tname.c_str(), enemy_d, enemy_names.c_str());
    } else {
        std::snprintf(buf, sizeof(buf), "%+.1f к %s (эффективность: %d%%, срок: %d дн.)",
                      direct_d, tname.c_str(), dim, spec.duration_days);
    }

    out["direct_delta"] = direct_d;
    out["ally_delta"] = ally_d;
    out["ally_count"] = ally_cnt;
    out["enemy_delta"] = enemy_d;
    out["enemy_count"] = enemy_cnt;
    out["diminishing_pct"] = dim;
    out["duration_days"] = spec.duration_days;
    out["global_trust_delta"] = (spec.global_trust_d * dim) / 100;
    out["summary"] = String::utf8(buf);
    return out;
}

Dictionary PixelWarSim::get_relation_dossier(int32_t viewer_cid, int32_t target_cid) const {
    Dictionary out;
    if (viewer_cid <= 0 || target_cid <= 0) return out;
    double total_rel = get_relations_internal(viewer_cid, target_cid);
    int32_t analyzer_t = compute_analyzer_relation_bonus_tenths(viewer_cid, target_cid);

    int32_t trend_sum = 0;
    Array mods_arr;
    for (const auto &m : relation_modifiers) {
        if (!((m.actor_id == viewer_cid && m.subject_id == target_cid) ||
              (m.actor_id == target_cid && m.subject_id == viewer_cid))) continue;
        Dictionary md;
        md["actor_id"] = m.actor_id;
        md["subject_id"] = m.subject_id;
        md["action_type"] = static_cast<int32_t>(m.action_type);
        md["label_ru"] = String::utf8(diplo_action_type_to_ru(m.action_type));
        md["value"] = static_cast<double>(m.current_tenths) / 10.0;
        md["days_left"] = m.days_left;
        md["total_days"] = m.total_days;
        md["is_secondary"] = m.is_secondary;
        if (m.is_secondary && m.source_target_id > 0) {
            const CountryData *sc = get_country_ptr(m.source_target_id);
            md["source_name"] = String::utf8(sc ? sc->name.c_str() : "?");
        }
        mods_arr.append(md);
        // Recent modifiers created in last 60 days indicate direction of trend
        if (total_sim_days - m.created_day <= 60) trend_sum += m.current_tenths;
    }

    Array ledger_arr;
    int32_t shown = 0;
    for (auto it = diplo_action_ledger.rbegin(); it != diplo_action_ledger.rend() && shown < 18; ++it) {
        if (it->actor_id != viewer_cid && it->target_id != viewer_cid &&
            it->actor_id != target_cid && it->target_id != target_cid) continue;
        bool involves_pair = (it->actor_id == viewer_cid && it->target_id == target_cid) ||
                             (it->actor_id == target_cid && it->target_id == viewer_cid) ||
                             (it->actor_id == target_cid || it->target_id == target_cid);
        if (!involves_pair) continue;
        Dictionary ld;
        ld["seq_id"] = static_cast<int64_t>(it->seq_id);
        ld["actor_id"] = it->actor_id;
        ld["target_id"] = it->target_id;
        const CountryData *ca = get_country_ptr(it->actor_id);
        const CountryData *ct = get_country_ptr(it->target_id);
        ld["actor_name"] = String::utf8(ca ? ca->name.c_str() : "?");
        ld["target_name"] = String::utf8(ct ? ct->name.c_str() : "?");
        ld["label_ru"] = String::utf8(diplo_action_type_to_ru(it->action_type));
        ld["day"] = it->day;
        ld["magnitude"] = it->magnitude;
        ledger_arr.append(ld);
        shown++;
    }

    bool has_guarantee = false;
    for (const auto &g : security_guarantees) {
        if (g.guarantor_id == viewer_cid && g.beneficiary_id == target_cid && g.days_remaining > 0) {
            has_guarantee = true;
            break;
        }
    }

    out["score"] = total_rel;
    out["analyzer_delta"] = static_cast<double>(analyzer_t) / 10.0;
    out["trend"] = (trend_sum > 15) ? String::utf8("растёт") : ((trend_sum < -15) ? String::utf8("падает") : String::utf8("стабильно"));
    out["trend_val"] = trend_sum;
    out["has_guarantee"] = has_guarantee;
    const CountryEcoProfile *et = get_eco_ptr(target_cid);
    out["target_global_trust"] = et ? et->global_trust : 700;
    out["target_financial_trust"] = et ? et->financial_trust : 650;
    out["modifiers"] = mods_arr;
    out["ledger"] = ledger_arr;
    return out;
}

Dictionary PixelWarSim::cmd_substantive_diplomacy(int32_t actor_id, int32_t target_id,
                                                  const String &action_kind, const Dictionary &params) {
    Dictionary res;
    res["ok"] = false;
    if (actor_id <= 0 || target_id <= 0 || actor_id == target_id) return res;
    CountryData *ca = get_country_ptr(actor_id);
    CountryData *ct = get_country_ptr(target_id);
    CountryEcoProfile *ea = get_eco_ptr(actor_id);
    CountryEcoProfile *et = get_eco_ptr(target_id);
    if (!ca || !ct || !ea || !et || !ca->alive || !ct->alive) return res;

    std::string kind = action_kind.utf8().get_data();

    if (kind == "visit") {
        if (are_at_war(actor_id, target_id)) { res["message"] = String::utf8("Визит невозможен во время войны."); return res; }
        if (ca->political_power < 20.0 || ea->treasury_cents < 4000LL) {
            res["message"] = String::utf8("Требуется 20 полит. власти и 40.00 казны на госвизит.");
            return res;
        }
        ca->political_power -= 20.0;
        ledger_consume_money(actor_id, 4000LL);
        record_diplomatic_action(actor_id, target_id, DiploActionType::DIPLOMATIC_VISIT, 100, 0);
        push_event("diplomacy", "Государственный визит: " + ca->name + " — " + ct->name, ct->cap_x, ct->cap_y, actor_id, target_id);
        res["ok"] = true;
        res["message"] = String::utf8("Государственный визит проведён.");
        return res;
    } else if (kind == "humanitarian_aid") {
        int64_t money_c = std::clamp<int64_t>(static_cast<int64_t>(params.get("money_cents", 8000LL)), 2000LL, 250000LL);
        int64_t food_q = std::clamp<int64_t>(static_cast<int64_t>(params.get("food_qty", QTY_SCALE * 25LL)), 0LL, QTY_SCALE * 500LL);
        uint16_t kf = static_cast<uint16_t>(CommodityId::FOOD);
        if (ea->treasury_cents < money_c || ea->stock[kf] < food_q) {
            res["message"] = String::utf8("Недостаточно казны или продовольствия для гуманитарной помощи.");
            return res;
        }
        ledger_transfer_money(actor_id, target_id, money_c);
        if (food_q > 0) ledger_transfer_commodity(actor_id, target_id, kf, food_q);
        ct->stability = std::min(100.0, ct->stability + 2.5);
        int32_t mag = static_cast<int32_t>(std::clamp<int64_t>(60 + money_c / 200LL + food_q / QTY_SCALE, 70LL, 220LL));
        record_diplomatic_action(actor_id, target_id, DiploActionType::HUMANITARIAN_AID, mag, 0);
        push_event("diplomacy", "Гуманитарная помощь доставлена: " + ca->name + " -> " + ct->name, ct->cap_x, ct->cap_y, actor_id, target_id);
        res["ok"] = true;
        res["message"] = String::utf8("Гуманитарная помощь отправлена.");
        return res;
    } else if (kind == "resource_gift") {
        uint16_t cid_k = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(params.get("commodity_id", static_cast<int32_t>(CommodityId::FUEL))), 1, static_cast<int32_t>(COMMODITY_COUNT) - 1));
        int64_t qty = std::clamp<int64_t>(static_cast<int64_t>(params.get("qty", QTY_SCALE * 25LL)), QTY_SCALE, QTY_SCALE * 1000LL);
        if (ea->stock[cid_k] < qty) {
            res["message"] = String::utf8("Недостаточно выбранного ресурса на складе.");
            return res;
        }
        ledger_transfer_commodity(actor_id, target_id, cid_k, qty);
        int64_t val = safe_mul_div_i64(qty, world_market.spot_price_cents[cid_k], QTY_SCALE);
        int32_t mag = static_cast<int32_t>(std::clamp<int64_t>(50 + val / 180LL, 40LL, 220LL));
        record_diplomatic_action(actor_id, target_id, DiploActionType::RESOURCE_SUPPLY_GIFT, mag, 0);
        push_event("diplomacy", "Безвозмездная поставка (" + std::string(get_commodity_catalog()[cid_k].name_ru) + "): " + ca->name + " -> " + ct->name,
                   ct->cap_x, ct->cap_y, actor_id, target_id);
        res["ok"] = true;
        res["message"] = String::utf8("Партия ресурсов передана партнёру.");
        return res;
    } else if (kind == "security_guarantee") {
        if (are_at_war(actor_id, target_id)) { res["message"] = String::utf8("Недоступно во время войны."); return res; }
        if (ca->political_power < 35.0) { res["message"] = String::utf8("Требуется 35 ед. политической власти."); return res; }
        for (const auto &g : security_guarantees) {
            if (g.guarantor_id == actor_id && g.beneficiary_id == target_id && g.days_remaining > 0) {
                res["message"] = String::utf8("Гарантия безопасности уже действует.");
                return res;
            }
        }
        ca->political_power -= 35.0;
        security_guarantees.push_back({actor_id, target_id, 365});
        record_diplomatic_action(actor_id, target_id, DiploActionType::SECURITY_GUARANTEE, 100, 0);
        push_event("diplomacy", ca->name + " предоставила гарантию безопасности государству " + ct->name, ct->cap_x, ct->cap_y, actor_id, target_id);
        res["ok"] = true;
        res["message"] = String::utf8("Гарантия безопасности оформлена на 365 дней.");
        return res;
    } else if (kind == "debt_forgive") {
        int32_t forgave = 0;
        for (auto &ln : loan_contracts) {
            if (!ln.is_domestic && ln.lender_id == actor_id && ln.borrower_id == target_id &&
                (ln.status == LoanStatus::ACTIVE || ln.status == LoanStatus::ARREARS || ln.status == LoanStatus::RESTRUCTURED)) {
                ln.remaining_principal_cents = 0;
                ln.accrued_interest_cents = 0;
                ln.status = LoanStatus::PAID_OFF;
                forgave++;
            }
        }
        if (forgave == 0) {
            res["message"] = String::utf8("У выбранного государства нет активных долгов перед вами.");
            return res;
        }
        record_diplomatic_action(actor_id, target_id, DiploActionType::DEBT_FORGIVEN, 150, 0);
        push_event("diplomacy", ca->name + " списала внешний долг государству " + ct->name, ct->cap_x, ct->cap_y, actor_id, target_id);
        res["ok"] = true;
        res["message"] = String::utf8("Внешний долг полностью списан.");
        return res;
    }
    res["message"] = String::utf8("Неизвестное дипломатическое действие.");
    return res;
}

// ============================================================================
// DYNAMIC AID REQUESTS & NON-TELEPORTING EXPEDITIONARY CORPS
// ============================================================================

int32_t PixelWarSim::cmd_create_aid_request(int32_t requester_id, int32_t recipient_id, int32_t wanted_flags,
                                            int32_t comm_id, int64_t comm_qty, int64_t money_cents, int32_t divisions) {
    if (requester_id <= 0 || recipient_id <= 0 || requester_id == recipient_id) return -1;
    const CountryData *cr = get_country_ptr(requester_id);
    const CountryData *cp = get_country_ptr(recipient_id);
    if (!cr || !cp || !cr->alive || !cp->alive || are_at_war(requester_id, recipient_id)) return -1;
    if (wanted_flags == 0) return -1;

    // Anti-spam: prevent duplicate open requests between the exact same pair
    for (const auto &ar : aid_requests) {
        if (ar.status == AidStatus::OPEN && ar.requester_id == requester_id && ar.recipient_id == recipient_id) {
            return ar.id;
        }
    }

    AidRequest req;
    req.id = next_aid_req_id++;
    req.requester_id = requester_id;
    req.recipient_id = recipient_id;
    req.aggressor_id = !cr->wars_with.empty() ? cr->wars_with[0] : 0;

    double cap_pct = compute_country_capitulation_pct(requester_id);
    if (cr->cached_capital_core_lost || cap_pct >= 55.0) req.urgency = AidUrgency::CAPITAL_THREAT;
    else if (cap_pct >= 22.0 || !cr->wars_with.empty()) req.urgency = AidUrgency::URGENT;
    else req.urgency = AidUrgency::WARNING;

    req.wanted_flags = static_cast<uint32_t>(wanted_flags);
    req.wanted_commodity_id = static_cast<uint16_t>(std::clamp(comm_id, 1, static_cast<int32_t>(COMMODITY_COUNT) - 1));
    req.wanted_commodity_qty = std::max<int64_t>(0, comm_qty);
    req.wanted_money_cents = std::max<int64_t>(0, money_cents);
    req.wanted_divisions = std::clamp(divisions, 0, 12);
    req.created_day = total_sim_days;
    req.expires_day = total_sim_days + ((req.urgency == AidUrgency::CAPITAL_THREAT) ? 14 : 24);
    req.status = AidStatus::OPEN;
    if (req.urgency == AidUrgency::CAPITAL_THREAT) req.reason_ru = "Столица под угрозой, фронт прорван";
    else if (req.aggressor_id > 0) {
        const CountryData *ag = get_country_ptr(req.aggressor_id);
        req.reason_ru = "Тяжёлые бои против " + (ag ? ag->name : std::string("агрессора"));
    } else {
        req.reason_ru = "Кризис снабжения и экономики";
    }

    int32_t rid = req.id;
    aid_requests.push_back(std::move(req));
    geo_net_version++;
    geo_net_dirty = true;

    if (is_human_controlled(recipient_id) || is_human_controlled(requester_id)) {
        push_event("diplomacy",
                   "Срочный запрос о помощи от " + cr->name + ": " + aid_requests.back().reason_ru,
                   cr->cap_x, cr->cap_y, requester_id, recipient_id);
    }
    return rid;
}

Dictionary PixelWarSim::cmd_respond_aid_request(int32_t responder_id, int32_t req_id, const Dictionary &resp) {
    Dictionary out;
    out["ok"] = false;
    AidRequest *req_ptr = nullptr;
    for (auto &ar : aid_requests) {
        if (ar.id == req_id && ar.status == AidStatus::OPEN && ar.recipient_id == responder_id) {
            req_ptr = &ar;
            break;
        }
    }
    if (!req_ptr) {
        out["message"] = String::utf8("Открытый запрос о помощи не найден.");
        return out;
    }

    AidRequest &req = *req_ptr;
    const int32_t requester_id = req.requester_id;
    const int32_t aggressor_id = req.aggressor_id;
    CountryData *cr = get_country_ptr(requester_id);
    CountryData *cs = get_country_ptr(responder_id);
    CountryEcoProfile *er = get_eco_ptr(requester_id);
    CountryEcoProfile *es = get_eco_ptr(responder_id);
    if (!cr || !cs || !er || !es) return out;

    bool accept = static_cast<bool>(resp.get("accept", true));
    if (!accept) {
        req.status = AidStatus::REJECTED;
        bool is_ally = are_allies(responder_id, requester_id);
        int32_t pen_mag = is_ally ? (req.urgency == AidUrgency::CAPITAL_THREAT ? 180 : 120) : 25;
        record_diplomatic_action(responder_id, requester_id, DiploActionType::AID_REFUSED_EXPIRED, pen_mag,
                                 is_ally ? DCTX_PACT_VIOLATION : 0);
        // Refusing a desperate ally under capital threat can break the alliance!
        if (is_ally && req.urgency == AidUrgency::CAPITAL_THREAT && get_relations_internal(responder_id, requester_id) < 10.0) {
            cmd_diplomacy_action(requester_id, responder_id, "leave_alliance", "");
            push_event("diplomacy", cr->name + " разорвала союз с " + cs->name + " после отказа в экстренной помощи",
                       cr->cap_x, cr->cap_y, responder_id, requester_id);
        }
        geo_net_version++;
        geo_net_dirty = true;
        out["ok"] = true;
        out["message"] = String::utf8("Запрос о помощи отклонён.");
        return out;
    }

    int32_t fulfilled_parts = 0;
    int32_t troops_sent = 0;
    std::string troops_note;

    // 1. REAL EXPEDITIONARY TROOPS (STRICTLY NO TELEPORTATION ACROSS FOREIGN SEA!)
    int32_t want_divs = static_cast<int32_t>(resp.get("divisions", 0));
    uint8_t ctrl_mode = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(resp.get("control_mode", 1)), 1, 2));
    PackedInt64Array explicit_uids;
    if (resp.has("unit_ids")) explicit_uids = resp["unit_ids"];

    if (want_divs > 0 || !explicit_uids.is_empty()) {
        // Grant mutual military access so expeditionary divisions can physically march onto ally soil!
        if (!has_military_access(responder_id, requester_id)) {
            if (std::find(cs->mil_access_with.begin(), cs->mil_access_with.end(), requester_id) == cs->mil_access_with.end()) {
                cs->mil_access_with.push_back(requester_id);
                cr->mil_access_with.push_back(responder_id);
                invalidate_nav_diplomacy();
            }
        }
        std::vector<uint64_t> candidates;
        if (!explicit_uids.is_empty()) {
            for (int i = 0; i < explicit_uids.size(); ++i) {
                uint64_t uid = static_cast<uint64_t>(explicit_uids[i]);
                if (UnitData *u = units.find_ptr(uid)) {
                    if (u->country_id == responder_id && u->domain == 0 && u->hp > 25.0f && u->embarked_ship_id == 0 && u->garrison_base_id == 0) {
                        candidates.push_back(uid);
                    }
                }
            }
        } else {
            for (const UnitData &u : units.dense()) {
                if (static_cast<int32_t>(candidates.size()) >= want_divs) break;
                if (u.country_id == responder_id && u.domain == 0 && u.hp > 40.0f &&
                    !u.in_combat && u.embarked_ship_id == 0 && u.garrison_base_id == 0 && u.expeditionary_host_id == 0) {
                    candidates.push_back(u.id);
                }
            }
        }

        // Find coastal landing fallback if overland path doesn't exist
        UnitData *free_transport = nullptr;
        for (UnitData &su : units.dense()) {
            if (su.country_id == responder_id && su.domain == 2 && su.cached_is_transport &&
                su.hp > 20.0f && su.cached_cargo_count < 5 && su.naval_mission != static_cast<uint8_t>(NavalMission::LANDING)) {
                free_transport = &su;
                break;
            }
        }
        Vector2 coast_dst = find_nearest_coastal_land_cell(requester_id, cr->cap_x, cr->cap_y, 120.0f, false);

        PackedInt64Array naval_embark_ids;
        for (uint64_t uid : candidates) {
            UnitData *u = units.find_ptr(uid);
            if (!u) continue;
            // Check REAL overland NavGrid path first (strictly no teleport!)
            LandPathResult lp = compute_land_path_ex(responder_id, u->cached_nav_class, u->x, u->y, cr->cap_x, cr->cap_y, 18000, 0);
            if (lp.reached_goal && !lp.waypoints.empty()) {
                u->expeditionary_owner_id = responder_id;
                u->expeditionary_host_id = requester_id;
                u->expeditionary_mode = ctrl_mode;
                if (ctrl_mode == 2) {
                    // Temporarily placed under defender's operational command (recalled on peace!)
                    u->country_id = requester_id;
                }
                assign_unit_nav_path(*u, lp.waypoints, cr->cap_x, cr->cap_y, cr->cap_x, cr->cap_y);
                u->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
                u->hold_position = false;
                troops_sent++;
            } else if (free_transport && coast_dst.x > 1.0f && naval_embark_ids.size() < 5) {
                // Physical amphibious sealift via Stage 2 transport_ship (NO teleport!)
                u->expeditionary_owner_id = responder_id;
                u->expeditionary_host_id = requester_id;
                u->expeditionary_mode = ctrl_mode;
                naval_embark_ids.append(static_cast<int64_t>(uid));
                troops_sent++;
            } else {
                troops_note = "Нет сухопутного маршрута и свободного БДК для переброски части дивизий.";
            }
        }
        if (!naval_embark_ids.is_empty() && free_transport) {
            free_transport->pending_amphib_x = coast_dst.x;
            free_transport->pending_amphib_y = coast_dst.y;
            cmd_embark_units(responder_id, naval_embark_ids, static_cast<int64_t>(free_transport->id));
        }
        if (troops_sent > 0) {
            fulfilled_parts++;
            record_diplomatic_action(responder_id, requester_id, DiploActionType::EXPEDITIONARY_SENT, 100 + troops_sent * 25, DCTX_DEFENSIVE);
        }
    }

    // 2. ARMS / RESOURCES TRANSFER (STRICT CONSERVATION!)
    int32_t send_comm_id = static_cast<int32_t>(resp.get("commodity_id", static_cast<int32_t>(req.wanted_commodity_id)));
    int64_t send_comm_qty = static_cast<int64_t>(resp.get("commodity_qty", 0));
    if (send_comm_qty > 0 && send_comm_id > 0 && send_comm_id < static_cast<int32_t>(COMMODITY_COUNT)) {
        uint16_t k = static_cast<uint16_t>(send_comm_id);
        int64_t actual = std::min(send_comm_qty, es->stock[k]);
        if (actual > 0) {
            ledger_transfer_commodity(responder_id, requester_id, k, actual);
            fulfilled_parts++;
            record_diplomatic_action(responder_id, requester_id, DiploActionType::RESOURCE_SUPPLY_GIFT, 110, DCTX_DEFENSIVE);
        }
    }
    int64_t send_arms_qty = static_cast<int64_t>(resp.get("arms_qty", 0));
    if (send_arms_qty > 0) {
        uint16_t ka = static_cast<uint16_t>(CommodityId::ARMS_CRATE);
        int64_t actual = std::min(send_arms_qty, es->stock[ka]);
        if (actual > 0) {
            ledger_transfer_commodity(responder_id, requester_id, ka, actual);
            fulfilled_parts++;
        }
    }

    // 3. MONEY GRANT OR EMERGENCY LEND-LEASE LOAN (STRICT CONSERVATION!)
    int64_t send_money = static_cast<int64_t>(resp.get("money_cents", 0));
    bool as_loan = static_cast<bool>(resp.get("as_loan", false));
    if (send_money > 0 && es->treasury_cents >= send_money) {
        if (as_loan) {
            Dictionary ld;
            ld["lender_id"] = responder_id;
            ld["borrower_id"] = requester_id;
            ld["principal_cents"] = send_money;
            ld["rate_bps"] = 250;
            ld["term_days"] = 365;
            ld["is_lend_lease"] = true;
            ld["defer_ai_reply"] = true;
            int32_t lid = cmd_propose_external_loan(responder_id, ld);
            if (lid > 0) {
                Dictionary lres = cmd_respond_external_loan(requester_id, lid, true);
                if (static_cast<bool>(lres.get("ok", false))) fulfilled_parts++;
            }
        } else {
            if (ledger_transfer_money(responder_id, requester_id, send_money)) fulfilled_parts++;
        }
    }

    // 4. SANCTIONS OR MILITARY INTERVENTION AGAINST AGGRESSOR
    bool impose_sanc = static_cast<bool>(resp.get("impose_sanctions", false));
    bool join_war = static_cast<bool>(resp.get("join_war", false));
    if (impose_sanc && aggressor_id > 0 && aggressor_id != responder_id) {
        cmd_impose_sanctions(responder_id, aggressor_id, SANC_FREEZE_ASSETS | SANC_EMBARGO_TECH | SANC_EMBARGO_STRATEGIC, false, false);
        fulfilled_parts++;
    }
    if (join_war && aggressor_id > 0 && aggressor_id != responder_id && !are_at_war(responder_id, aggressor_id)) {
        if (are_allies(responder_id, aggressor_id)) {
            out["message"] = String::utf8("Нельзя вступить в войну против союзника по военному блоку — сначала выйдите или исключите его из союза.");
            return out;
        }
        declare_war_internal(responder_id, aggressor_id, false, "conquest", "Вмешательство по запросу о помощи", "Оборона");
        fulfilled_parts++;
    }

    if (fulfilled_parts <= 0) {
        out["message"] = String::utf8(troops_note.empty() ? "Не удалось выполнить ни один пункт пакета помощи (проверьте ресурсы/маршрут)." : troops_note.c_str());
        return out;
    }

    bool full = (fulfilled_parts >= 2) || (troops_sent >= req.wanted_divisions && send_money >= req.wanted_money_cents);
    req.status = full ? AidStatus::ACCEPTED_FULL : AidStatus::ACCEPTED_PARTIAL;
    record_diplomatic_action(responder_id, requester_id,
                             full ? DiploActionType::AID_ACCEPTED_FULL : DiploActionType::AID_ACCEPTED_PARTIAL,
                             full ? 120 : 90, DCTX_DEFENSIVE);

    push_event("diplomacy",
               cs->name + " направила помощь государству " + cr->name +
               (troops_sent > 0 ? (" (экспедиц. див.: " + std::to_string(troops_sent) + ")") : ""),
               cr->cap_x, cr->cap_y, responder_id, requester_id);
    geo_net_version++;
    geo_net_dirty = true;
    out["ok"] = true;
    out["troops_sent"] = troops_sent;
    out["troops_note"] = String::utf8(troops_note.c_str());
    out["fulfilled_parts"] = fulfilled_parts;
    out["message"] = String::utf8("Пакет помощи отправлен.");
    return out;
}

int32_t PixelWarSim::cmd_recall_expeditionary(int32_t owner_id, int32_t host_id) {
    int32_t recalled = 0;
    const CountryData *co = get_country_ptr(owner_id);
    if (!co) return 0;
    for (UnitData &u : units.dense()) {
        if (u.hp <= 0.0f) continue;
        if (u.expeditionary_owner_id == owner_id && (host_id <= 0 || u.expeditionary_host_id == host_id)) {
            u.country_id = owner_id;
            u.expeditionary_owner_id = 0;
            u.expeditionary_host_id = 0;
            u.expeditionary_mode = 0;
            u.lasso_order_id = 0;
            // March home cleanly via NavGrid (NO teleport!)
            LandPathResult lp = compute_land_path_ex(owner_id, u.cached_nav_class, u.x, u.y, co->cap_x, co->cap_y, 12000, 0);
            if (!lp.waypoints.empty()) {
                assign_unit_nav_path(u, lp.waypoints, co->cap_x, co->cap_y, co->cap_x, co->cap_y);
            }
            recalled++;
        }
    }
    if (recalled > 0) {
        geo_net_version++;
        geo_net_dirty = true;
    }
    return recalled;
}

int32_t PixelWarSim::count_expeditionary_units(int32_t owner_id, int32_t host_id) const {
    int32_t cnt = 0;
    for (const UnitData &u : units.dense()) {
        if (u.hp <= 0.0f) continue;
        if (u.expeditionary_owner_id == owner_id && (host_id <= 0 || u.expeditionary_host_id == host_id)) {
            cnt++;
        }
    }
    return cnt;
}

Dictionary PixelWarSim::cmd_join_ally_war(int32_t actor_id, int32_t ally_id, int32_t enemy_id) {
    Dictionary out;
    out["ok"] = false;
    out["joined_enemies"] = 0;
    if (actor_id <= 0 || ally_id <= 0 || actor_id == ally_id) {
        out["message"] = String::utf8("Некорректная цель союзной поддержки.");
        return out;
    }
    CountryData *ca = get_country_ptr(actor_id);
    CountryData *cb = get_country_ptr(ally_id);
    if (!ca || !cb || !ca->alive || !cb->alive) {
        out["message"] = String::utf8("Союзное государство не найдено.");
        return out;
    }
    if (!are_allies(actor_id, ally_id)) {
        out["message"] = String::utf8("Государства не состоят в одном военном союзе.");
        return out;
    }
    if (cb->wars_with.empty()) {
        out["message"] = String::utf8("Союзник сейчас не ведёт активных войн.");
        return out;
    }

    // Ensure mutual military access for seamless joint frontline operations
    if (std::find(ca->mil_access_with.begin(), ca->mil_access_with.end(), ally_id) == ca->mil_access_with.end()) {
        ca->mil_access_with.push_back(ally_id);
    }
    if (std::find(cb->mil_access_with.begin(), cb->mil_access_with.end(), actor_id) == cb->mil_access_with.end()) {
        cb->mil_access_with.push_back(actor_id);
    }

    std::string al_tag = "Поддержка союзника";
    if (ca->alliance_id > 0 && alliances.count(ca->alliance_id)) {
        const auto &al = alliances.at(ca->alliance_id);
        if (al.charter_type == "csto") al_tag = "Союзный долг (ОДКБ)";
        else if (al.charter_type == "nato") al_tag = "Союзный долг (НАТО)";
        else al_tag = "Поддержка блока «" + al.name + "»";
    }

    int32_t joined = 0;
    std::string enemy_names;
    std::vector<int32_t> ally_enemies = cb->wars_with;
    for (int32_t eid : ally_enemies) {
        if (enemy_id > 0 && eid != enemy_id) continue;
        if (eid <= 0 || eid == actor_id || are_at_war(actor_id, eid) || are_allies(actor_id, eid)) continue;
        const CountryData *ce = get_country_ptr(eid);
        if (!ce || !ce->alive) continue;

        // Attach to the ally's EXISTING WarRecord so allies share a single war & front (no unprovoked aggression penalty!)
        int32_t existing_wid = 0;
        for (const auto &wkv : active_wars) {
            if (!wkv.second.active) continue;
            bool has_ally = false, has_en = false;
            for (const auto &p : wkv.second.attackers) {
                if (p.country_id == ally_id) has_ally = true;
                if (p.country_id == eid) has_en = true;
            }
            for (const auto &p : wkv.second.defenders) {
                if (p.country_id == ally_id) has_ally = true;
                if (p.country_id == eid) has_en = true;
            }
            if (has_ally && has_en) {
                existing_wid = wkv.first;
                break;
            }
        }

        // Clear any old truce with this enemy cleanly since we are legally honoring an alliance pact
        truce_until_tick.erase(pack_country_pair(actor_id, eid));
        declare_war_internal(actor_id, eid, false, "conquest", al_tag, "Оборона территории", existing_wid);
        if (joined > 0) enemy_names += ", ";
        enemy_names += ce->name;
        joined++;
    }

    if (joined <= 0) {
        out["message"] = String::utf8("Вы уже участвуете во всех активных войнах этого союзника.");
        return out;
    }

    // Auto-close matching OPEN call-to-arms AidRequests from this ally
    for (auto &ar : aid_requests) {
        if (ar.status == AidStatus::OPEN && ar.requester_id == ally_id && ar.recipient_id == actor_id) {
            if (enemy_id <= 0 || ar.aggressor_id == enemy_id) {
                ar.status = AidStatus::ACCEPTED_FULL;
            }
        }
    }

    record_diplomatic_action(actor_id, ally_id, DiploActionType::AID_ACCEPTED_FULL, 150, DCTX_DEFENSIVE);
    adjust_relations_internal(actor_id, ally_id, 18.0);
    push_event("war",
               ca->name + " вступила в войну на стороне союзника " + cb->name + " против: " + enemy_names,
               cb->cap_x, cb->cap_y, actor_id, ally_id);
    invalidate_nav_diplomacy();
    palette_dirty = true;
    geo_net_version++;
    geo_net_dirty = true;

    out["ok"] = true;
    out["joined_enemies"] = joined;
    out["message"] = String::utf8(("Вы вступили в войну на стороне союзника (" + enemy_names + ").").c_str());
    return out;
}

Dictionary PixelWarSim::cmd_kick_alliance_member(int32_t actor_id, int32_t alliance_id, int32_t target_cid) {
    Dictionary out;
    out["ok"] = false;
    if (actor_id <= 0 || target_cid <= 0 || actor_id == target_cid) {
        out["message"] = String::utf8("Некорректная цель исключения из блока.");
        return out;
    }
    CountryData *ca = get_country_ptr(actor_id);
    CountryData *ct = get_country_ptr(target_cid);
    if (!ca || !ct || !ca->alive || !ct->alive) {
        out["message"] = String::utf8("Государство не найдено.");
        return out;
    }
    int32_t aid = (alliance_id > 0) ? alliance_id : ca->alliance_id;
    auto ait = alliances.find(aid);
    if (ait == alliances.end()) {
        out["message"] = String::utf8("Военный блок не найден.");
        return out;
    }
    AllianceData &al = ait->second;
    if (al.leader_id != actor_id) {
        out["message"] = String::utf8("Исключать участников может только лидер военного блока.");
        return out;
    }
    if (ct->alliance_id != aid || std::find(al.members.begin(), al.members.end(), target_cid) == al.members.end()) {
        out["message"] = String::utf8("Выбранное государство не состоит в этом военном блоке.");
        return out;
    }

    al.members.erase(std::remove(al.members.begin(), al.members.end(), target_cid), al.members.end());
    ct->alliance_id = 0;
    ct->alliance_joined_tick = 0;
    // Revoke alliance-only mutual military access with former bloc members so armies cannot linger illegally
    for (int32_t m : al.members) {
        if (CountryData *cm = get_country_ptr(m)) {
            auto &mm = cm->mil_access_with;
            mm.erase(std::remove(mm.begin(), mm.end(), target_cid), mm.end());
            auto &tm = ct->mil_access_with;
            tm.erase(std::remove(tm.begin(), tm.end(), m), tm.end());
            // Short 30-day post-kick stabilization truce to prevent instant zero-warning exploits
            truce_until_tick[pack_country_pair(m, target_cid)] = std::max(truce_until_tick[pack_country_pair(m, target_cid)], sim_tick + 360ULL);
        }
    }
    // Recall any expeditionary forces between kicked member and bloc
    cmd_recall_expeditionary(target_cid, 0);
    for (int32_t m : al.members) cmd_recall_expeditionary(m, target_cid);

    adjust_relations_internal(actor_id, target_cid, -45.0);
    record_diplomatic_action(actor_id, target_cid, DiploActionType::PACT_BROKEN, 140, DCTX_PACT_VIOLATION);
    rebuild_diplo_matrix();
    invalidate_nav_diplomacy();
    palette_dirty = true;
    geo_net_version++;
    geo_net_dirty = true;

    std::string msg = ca->name + " исключила " + ct->name + " из военного блока «" + al.name + "» (перемирие 30 дн.).";
    push_event("diplo_alliance", msg, ct->cap_x, ct->cap_y, actor_id, target_cid);
    out["ok"] = true;
    out["message"] = String::utf8(msg.c_str());
    return out;
}

Dictionary PixelWarSim::cmd_leave_alliance(int32_t actor_id, int32_t alliance_id) {
    Dictionary out;
    out["ok"] = false;
    CountryData *ca = get_country_ptr(actor_id);
    if (!ca || !ca->alive) {
        out["message"] = String::utf8("Государство не найдено.");
        return out;
    }
    int32_t aid = (alliance_id > 0) ? alliance_id : ca->alliance_id;
    auto ait = alliances.find(aid);
    if (aid <= 0 || ait == alliances.end() || ca->alliance_id != aid) {
        out["message"] = String::utf8("Вы не состоите в этом военном блоке.");
        return out;
    }
    AllianceData &al = ait->second;
    std::string al_name = al.name;
    al.members.erase(std::remove(al.members.begin(), al.members.end(), actor_id), al.members.end());
    ca->alliance_id = 0;
    ca->alliance_joined_tick = 0;

    for (int32_t m : al.members) {
        if (CountryData *cm = get_country_ptr(m)) {
            auto &mm = cm->mil_access_with;
            mm.erase(std::remove(mm.begin(), mm.end(), actor_id), mm.end());
            auto &am = ca->mil_access_with;
            am.erase(std::remove(am.begin(), am.end(), m), am.end());
            cmd_recall_expeditionary(actor_id, m);
            cmd_recall_expeditionary(m, actor_id);
            adjust_relations_internal(actor_id, m, -18.0);
            truce_until_tick[pack_country_pair(actor_id, m)] = std::max(truce_until_tick[pack_country_pair(actor_id, m)], sim_tick + 360ULL);
        }
    }
    if (al.members.empty()) {
        alliances.erase(ait);
    } else if (al.leader_id == actor_id) {
        // Hand leadership to the strongest remaining alive member
        int32_t new_leader = al.members[0];
        double best_gdp = -1.0;
        for (int32_t m : al.members) {
            if (const CountryData *cm = get_country_ptr(m)) {
                if (cm->alive && cm->gdp_billions > best_gdp) {
                    best_gdp = cm->gdp_billions;
                    new_leader = m;
                }
            }
        }
        al.leader_id = new_leader;
    }

    rebuild_diplo_matrix();
    invalidate_nav_diplomacy();
    palette_dirty = true;
    geo_net_version++;
    geo_net_dirty = true;

    std::string msg = ca->name + " вышла из военного блока «" + al_name + "» (перемирие 30 дн.).";
    push_event("diplo_alliance", msg, ca->cap_x, ca->cap_y, actor_id, 0);
    out["ok"] = true;
    out["message"] = String::utf8(msg.c_str());
    return out;
}

Dictionary PixelWarSim::cmd_respond_diplo_proposal(int32_t responder_id, int32_t prop_id, bool accept) {
    Dictionary out;
    out["ok"] = false;
    out["message"] = String::utf8("Дипломатическое предложение не найдено или устарело.");

    for (auto &pr : pending_diplo_proposals) {
        if (pr.id != prop_id || pr.status != 0) continue;
        if (pr.target_id != responder_id) {
            out["message"] = String::utf8("Вы не являетесь адресатом этого предложения.");
            return out;
        }
        CountryData *ca = get_country_ptr(pr.actor_id);
        CountryData *ct = get_country_ptr(pr.target_id);
        if (!ca || !ct || !ca->alive || !ct->alive) {
            pr.status = 3;
            geo_net_version++;
            geo_net_dirty = true;
            return out;
        }
        if (!accept) {
            pr.status = 2;
            std::string msg = ct->name + " отклонила предложение (" + pr.summary_ru + ") от " + ca->name + ".";
            push_event("diplo_rejected", msg, ct->cap_x, ct->cap_y, pr.actor_id, pr.target_id);
            geo_net_version++;
            geo_net_dirty = true;
            out["ok"] = true;
            out["accepted"] = false;
            out["message"] = String::utf8(msg.c_str());
            return out;
        }
        pr.status = 1;
        bool exec_ok = false;
        if (pr.action_type == "white_peace") {
            Dictionary pres = cmd_sign_peace_treaty(pr.actor_id, pr.target_id, String::utf8("white_peace"));
            exec_ok = static_cast<bool>(pres.get("ok", false));
        } else {
            exec_ok = execute_diplomacy_action_authorized(pr.actor_id, pr.target_id, pr.action_type, pr.extra, true);
        }
        geo_net_version++;
        geo_net_dirty = true;
        out["ok"] = exec_ok;
        out["accepted"] = exec_ok;
        out["message"] = exec_ok
            ? String::utf8(("Предложение принято: " + pr.summary_ru + ".").c_str())
            : (!last_diplo_error_msg.is_empty() ? last_diplo_error_msg : String::utf8("Условия предложения более не выполнимы."));
        return out;
    }
    return out;
}

Dictionary PixelWarSim::get_pending_diplo_proposals(int32_t country_id) const {
    Dictionary out;
    Array inc, outg;
    for (const auto &pr : pending_diplo_proposals) {
        if (pr.status != 0) continue;
        if (pr.target_id != country_id && pr.actor_id != country_id) continue;
        Dictionary d;
        d["id"] = pr.id;
        d["actor_id"] = pr.actor_id;
        d["target_id"] = pr.target_id;
        const CountryData *ca = get_country_ptr(pr.actor_id);
        const CountryData *ct = get_country_ptr(pr.target_id);
        d["actor_name"] = to_gd_utf8(ca ? ca->name : "?");
        d["target_name"] = to_gd_utf8(ct ? ct->name : "?");
        d["action_type"] = to_gd_utf8(pr.action_type);
        d["summary_ru"] = to_gd_utf8(pr.summary_ru);
        d["days_left"] = std::max(0, pr.expires_day - total_sim_days);
        if (pr.target_id == country_id) inc.append(d);
        else outg.append(d);
    }
    out["incoming"] = inc;
    out["outgoing"] = outg;
    return out;
}

Dictionary PixelWarSim::cmd_send_expeditionary_corps(int32_t sender_id, int32_t ally_id,
                                                     const PackedInt64Array &unit_ids, int32_t count) {
    Dictionary out;
    out["ok"] = false;
    out["troops_sent"] = 0;
    if (sender_id <= 0 || ally_id <= 0 || sender_id == ally_id) {
        out["message"] = String::utf8("Некорректные параметры отправки экспедиционного корпуса.");
        return out;
    }
    CountryData *cs = get_country_ptr(sender_id);
    CountryData *ca = get_country_ptr(ally_id);
    if (!cs || !ca || !cs->alive || !ca->alive) {
        out["message"] = String::utf8("Государство не найдено.");
        return out;
    }
    if (are_at_war(sender_id, ally_id)) {
        out["message"] = String::utf8("Нельзя отправить корпус враждебному государству.");
        return out;
    }
    const bool allied = are_allies(sender_id, ally_id) || (ca->overlord_id == sender_id) || (cs->overlord_id == ally_id);
    if (!allied && get_relations_internal(sender_id, ally_id) < 25.0) {
        out["message"] = String::utf8("Отправка экспедиционного корпуса доступна союзникам или дружественным странам (отношения от +25).");
        return out;
    }
    if (ca->wars_with.empty()) {
        out["message"] = String::utf8("Союзник сейчас не находится в состоянии войны.");
        return out;
    }

    // Grant mutual military access automatically so expeditionary troops cross allied borders cleanly
    if (std::find(cs->mil_access_with.begin(), cs->mil_access_with.end(), ally_id) == cs->mil_access_with.end()) {
        cs->mil_access_with.push_back(ally_id);
        ca->mil_access_with.push_back(sender_id);
        invalidate_nav_diplomacy();
    }

    // Target staging point inside ally territory (nearest to ally's active enemy front or ally capital)
    float dest_x = ca->cap_x;
    float dest_y = ca->cap_y;
    const CountryData *en0 = get_country_ptr(ca->wars_with[0]);
    if (en0) {
        float best_d2 = 1e30f;
        for (const RegionData *rp : regions_dense) {
            if (rp->owner_id != ally_id) continue;
            float d2 = (rp->cx - en0->cap_x) * (rp->cx - en0->cap_x) + (rp->cy - en0->cap_y) * (rp->cy - en0->cap_y);
            if (d2 < best_d2) {
                best_d2 = d2;
                dest_x = rp->cx;
                dest_y = rp->cy;
            }
        }
    }
    if (!is_land_cell_steppable(sender_id, static_cast<int32_t>(std::round(dest_x)), static_cast<int32_t>(std::round(dest_y)))) {
        Vector2 safe_d = find_nearest_allowed_land_cell(sender_id, dest_x, dest_y, 28.0f * grid_scale_factor());
        if (safe_d.x >= 0.0f) { dest_x = safe_d.x; dest_y = safe_d.y; }
    }

    std::vector<uint64_t> candidates;
    if (!unit_ids.is_empty()) {
        for (int64_t i = 0; i < unit_ids.size(); ++i) {
            if (unit_ids[i] <= 0) continue;
            uint64_t uid = static_cast<uint64_t>(unit_ids[i]);
            if (UnitData *u = units.find_ptr(uid)) {
                if (u->country_id == sender_id && u->domain == 0 && u->hp > 15.0f &&
                    u->garrison_base_id == 0 && u->embarked_ship_id == 0) {
                    candidates.push_back(uid);
                }
            }
        }
    } else {
        int32_t want = std::clamp(count, 1, 12);
        std::vector<std::pair<float, uint64_t>> scored;
        for (const UnitData &u : units.dense()) {
            if (u.country_id == sender_id && u.domain == 0 && u.hp > 35.0f &&
                !u.in_combat && u.garrison_base_id == 0 && u.embarked_ship_id == 0 &&
                u.expeditionary_host_id == 0) {
                float d2 = (u.x - dest_x) * (u.x - dest_x) + (u.y - dest_y) * (u.y - dest_y);
                scored.emplace_back(d2, u.id);
            }
        }
        std::sort(scored.begin(), scored.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (size_t i = 0; i < scored.size() && static_cast<int32_t>(candidates.size()) < want; ++i) {
            candidates.push_back(scored[i].second);
        }
    }

    if (candidates.empty()) {
        out["message"] = String::utf8("Нет доступных наземных дивизий для отправки в экспедиционный корпус.");
        return out;
    }

    // Optional physical amphibious transport fallback if overseas (strictly NO teleportation!)
    UnitData *free_transport = nullptr;
    for (UnitData &su : units.dense()) {
        if (su.country_id == sender_id && su.domain == 2 && su.cached_is_transport &&
            su.hp > 20.0f && su.cached_cargo_count < 5 && su.naval_mission != static_cast<uint8_t>(NavalMission::LANDING)) {
            free_transport = &su;
            break;
        }
    }
    Vector2 coast_dst = find_nearest_coastal_land_cell(ally_id, dest_x, dest_y, 120.0f, false);

    int32_t sent = 0;
    int32_t no_route = 0;
    PackedInt64Array naval_ids;
    std::vector<Vector2> slots = generate_compact_arrival_slots(sender_id, NavClass::INFANTRY, dest_x, dest_y, candidates.size());
    for (size_t idx_c = 0; idx_c < candidates.size(); ++idx_c) {
        UnitData *u = units.find_ptr(candidates[idx_c]);
        if (!u) continue;
        Vector2 slot_pt = (idx_c < slots.size()) ? slots[idx_c] : Vector2(dest_x, dest_y);
        // Large overland budget (up to 48000 nodes for trans-Eurasian routes like Moscow -> Manchuria)
        LandPathResult lp = compute_land_path_ex(sender_id, u->cached_nav_class, u->x, u->y, slot_pt.x, slot_pt.y, 48000, 0);
        if (!lp.waypoints.empty() && (lp.reached_goal || !lp.unreachable_clamped)) {
            u->expeditionary_owner_id = sender_id;
            u->expeditionary_host_id = ally_id;
            u->expeditionary_mode = 1; // Remains under sender's manual command; sender stays at peace (Войны: 0)
            u->hold_position = false;
            u->lasso_order_id = 0;
            assign_unit_nav_path(*u, lp.waypoints, slot_pt.x, slot_pt.y, slot_pt.x, slot_pt.y);
            u->combat_state = static_cast<uint8_t>(UnitCombatState::MOVING);
            u->net_priority_until_tick = sim_tick + 24ULL;
            sent++;
        } else if (free_transport && coast_dst.x > 1.0f && naval_ids.size() < 5) {
            u->expeditionary_owner_id = sender_id;
            u->expeditionary_host_id = ally_id;
            u->expeditionary_mode = 1;
            naval_ids.append(static_cast<int64_t>(u->id));
            sent++;
        } else {
            no_route++;
        }
    }
    if (!naval_ids.is_empty() && free_transport) {
        free_transport->pending_amphib_x = coast_dst.x;
        free_transport->pending_amphib_y = coast_dst.y;
        cmd_embark_units(sender_id, naval_ids, static_cast<int64_t>(free_transport->id));
    }

    if (sent <= 0) {
        out["message"] = String::utf8("Нет сухопутного маршрута и свободного десантного корабля (БДК) до территории союзника.");
        return out;
    }

    record_diplomatic_action(sender_id, ally_id, DiploActionType::EXPEDITIONARY_SENT, 100 + sent * 20, DCTX_DEFENSIVE);
    push_event("diplomacy",
               cs->name + " направила экспедиционный корпус в " + ca->name + " (" + std::to_string(sent) + " див., без вступления в войну)",
               dest_x, dest_y, sender_id, ally_id);
    geo_net_version++;
    geo_net_dirty = true;

    out["ok"] = true;
    out["troops_sent"] = sent;
    out["skipped_no_route"] = no_route;
    out["message"] = String::utf8(("Отправлен экспедиционный корпус: " + std::to_string(sent) + " див. (идут маршем к союзнику, статус мира сохранён).").c_str());
    return out;
}

Dictionary PixelWarSim::cmd_send_ally_subsidy(int32_t sender_id, int32_t ally_id, int64_t money_cents,
                                              int32_t steel_units, int32_t fuel_units, const String &equip_unit_type) {
    Dictionary out;
    out["ok"] = false;
    if (sender_id <= 0 || ally_id <= 0 || sender_id == ally_id) {
        out["message"] = String::utf8("Некорректный получатель помощи.");
        return out;
    }
    CountryData *cs = get_country_ptr(sender_id);
    CountryData *ca = get_country_ptr(ally_id);
    CountryEcoProfile *es = get_eco_ptr(sender_id);
    CountryEcoProfile *ea = get_eco_ptr(ally_id);
    if (!cs || !ca || !es || !ea || !cs->alive || !ca->alive) {
        out["message"] = String::utf8("Государство не найдено.");
        return out;
    }
    if (are_at_war(sender_id, ally_id)) {
        out["message"] = String::utf8("Нельзя передавать помощь во время войны с этой страной.");
        return out;
    }

    int32_t parts = 0;
    std::string summary;

    if (money_cents > 0) {
        if (es->treasury_cents < money_cents) {
            out["message"] = String::utf8("Недостаточно средств в казне для субсидии союзнику.");
            return out;
        }
        if (ledger_transfer_money(sender_id, ally_id, money_cents)) {
            parts++;
            summary += "+" + std::to_string(money_cents / 100LL) + " казны";
        }
    }
    if (steel_units > 0) {
        int64_t qty = static_cast<int64_t>(steel_units) * QTY_SCALE;
        int64_t avail = std::min(qty, es->stock[static_cast<size_t>(CommodityId::STEEL)]);
        if (avail > 0 && ledger_transfer_commodity(sender_id, ally_id, static_cast<uint16_t>(CommodityId::STEEL), avail)) {
            parts++;
            if (!summary.empty()) summary += ", ";
            summary += "+" + std::to_string(avail / QTY_SCALE) + " стали";
        }
    }
    if (fuel_units > 0) {
        int64_t qty = static_cast<int64_t>(fuel_units) * QTY_SCALE;
        int64_t avail = std::min(qty, es->stock[static_cast<size_t>(CommodityId::FUEL)]);
        if (avail > 0 && ledger_transfer_commodity(sender_id, ally_id, static_cast<uint16_t>(CommodityId::FUEL), avail)) {
            parts++;
            if (!summary.empty()) summary += ", ";
            summary += "+" + std::to_string(avail / QTY_SCALE) + " топлива";
        }
    }

    // Optional real paid military equipment delivery (debited 100% from sender, queued in ally's safe rear city!)
    std::string eq_type = equip_unit_type.utf8().get_data();
    if (!eq_type.empty() && unit_index.count(eq_type)) {
        const UnitTypeDef &def = unit_catalog[unit_index.at(eq_type)];
        int64_t eq_money = std::max<int64_t>(0, double_to_cents(def.cost_treasury));
        int64_t eq_steel = std::max<int64_t>(0, double_to_qty(def.cost_steel));
        int64_t eq_fuel = std::max<int64_t>(0, double_to_qty(def.cost_oil));
        int64_t eq_tung = std::max<int64_t>(0, double_to_qty(def.cost_tungsten));
        if (es->treasury_cents < eq_money ||
            es->stock[static_cast<size_t>(CommodityId::STEEL)] < eq_steel ||
            es->stock[static_cast<size_t>(CommodityId::FUEL)] < eq_fuel ||
            es->stock[static_cast<size_t>(CommodityId::TUNGSTEN)] < eq_tung) {
            out["message"] = String::utf8("Недостаточно казны/стали/топлива/вольфрама для поставки техники союзнику.");
            return out;
        }
        const RegionData *ally_rear = nullptr;
        for (const RegionData *rp : regions_dense) {
            if (rp->owner_id != ally_id) continue;
            if (def.domain == 2 && !rp->is_coastal) continue;
            ally_rear = rp;
            if (rp->is_capital) break;
        }
        if (ally_rear) {
            ledger_consume_money(sender_id, eq_money);
            if (eq_steel > 0) ledger_consume_commodity(sender_id, static_cast<uint16_t>(CommodityId::STEEL), eq_steel);
            if (eq_fuel > 0) ledger_consume_commodity(sender_id, static_cast<uint16_t>(CommodityId::FUEL), eq_fuel);
            if (eq_tung > 0) ledger_consume_commodity(sender_id, static_cast<uint16_t>(CommodityId::TUNGSTEN), eq_tung);
            UnitProductionOrder ord;
            ord.id = next_unit_prod_id++;
            ord.country_id = ally_id;
            ord.region_id = ally_rear->id;
            ord.unit_type = def.id;
            ord.variant_name = "";
            ord.days_left = std::max(2, def.build_days);
            ord.total_days = ord.days_left;
            ord.surrogate_built = false;
            unit_production_queue.push_back(std::move(ord));
            ca->lend_lease_received_count++;
            parts++;
            if (!summary.empty()) summary += ", ";
            summary += "поставка «" + def.name + "» (" + std::to_string(std::max(2, def.build_days)) + " дн. в г. " + ally_rear->city_name + ")";
        }
    }

    if (parts <= 0) {
        out["message"] = String::utf8("Недостаточно ресурсов для отправки помощи союзнику.");
        return out;
    }

    sync_country_legacy_from_eco(sender_id);
    sync_country_legacy_from_eco(ally_id);
    record_diplomatic_action(sender_id, ally_id, DiploActionType::RESOURCE_SUPPLY_GIFT, 120, DCTX_DEFENSIVE);
    push_event("diplomacy",
               "Союзная помощь: " + cs->name + " -> " + ca->name + " (" + summary + ")",
               ca->cap_x, ca->cap_y, sender_id, ally_id);
    geo_net_version++;
    geo_net_dirty = true;

    out["ok"] = true;
    out["message"] = String::utf8(("Помощь союзнику отправлена: " + summary + ".").c_str());
    return out;
}

void PixelWarSim::recall_expeditionary_for_war_end(int32_t a, int32_t b) {
    for (UnitData &u : units.dense()) {
        if (u.hp <= 0.0f || u.expeditionary_owner_id <= 0) continue;
        if (u.expeditionary_host_id == a || u.expeditionary_host_id == b) {
            int32_t home_cid = u.expeditionary_owner_id;
            u.country_id = home_cid;
            u.expeditionary_owner_id = 0;
            u.expeditionary_host_id = 0;
            u.expeditionary_mode = 0;
            u.lasso_order_id = 0;
        }
    }
}

void PixelWarSim::evaluate_ai_aid_requests_and_offers(int32_t cid) {
    CountryData *cp = get_country_ptr(cid);
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!cp || !ep || !cp->alive) return;

    // 1. Outgoing crisis AidRequest generation when AI is losing war or suffering acute crisis
    if (!cp->wars_with.empty() && total_sim_days - ep->ai_last_aid_req_day >= 22) {
        double cap_pct = compute_country_capitulation_pct(cid);
        bool acute_crisis = (cap_pct >= 16.0) || cp->cached_capital_core_lost ||
                            (ep->treasury_cents < 8000LL) ||
                            (ep->stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE * 10LL);
        if (acute_crisis) {
            // Find best ally or friendly power (including human player!) to ask for help
            int32_t best_friend = 0;
            double best_score = 18.0;
            for (const CountryData *oc : countries_dense) {
                if (!oc || !oc->alive || oc->id == cid || are_at_war(cid, oc->id)) continue;
                double sc = get_relations_internal(cid, oc->id);
                if (are_allies(cid, oc->id)) sc += 60.0;
                if (is_human_controlled(oc->id) && sc >= 20.0) sc += 25.0;
                if (sc > best_score && oc->gdp_billions >= cp->gdp_billions * 0.35) {
                    best_score = sc;
                    best_friend = oc->id;
                }
            }
            if (best_friend > 0) {
                int32_t flags = AID_FLAG_MONEY | AID_FLAG_RESOURCES | AID_FLAG_ARMS;
                if (cap_pct >= 25.0 || cp->cached_capital_core_lost) flags |= AID_FLAG_TROOPS | AID_FLAG_SANCTIONS;
                cmd_create_aid_request(cid, best_friend, flags,
                                       static_cast<int32_t>(CommodityId::FUEL), QTY_SCALE * 35LL, 15000LL, 2);
                ep->ai_last_aid_req_day = total_sim_days;
            }
        }
    }

    // 2. Evaluate incoming open AidRequests addressed to this AI country
    for (size_t i = 0; i < aid_requests.size(); ++i) {
        if (aid_requests[i].status != AidStatus::OPEN || aid_requests[i].recipient_id != cid) continue;
        if (total_sim_days - aid_requests[i].created_day < 1) continue;
        const AidRequest ar = aid_requests[i];
        double rel = get_relations_internal(cid, ar.requester_id);
        bool ally = are_allies(cid, ar.requester_id);
        Dictionary resp;
        if (rel >= (ally ? -10.0 : 25.0) && ep->treasury_cents >= 15000LL) {
            resp["accept"] = true;
            if ((ar.wanted_flags & AID_FLAG_MONEY) && ep->treasury_cents >= ar.wanted_money_cents * 2LL) {
                resp["money_cents"] = std::min<int64_t>(ar.wanted_money_cents, ep->treasury_cents / 5LL);
                resp["as_loan"] = !ally;
            }
            if ((ar.wanted_flags & AID_FLAG_RESOURCES) && ar.wanted_commodity_qty > 0 &&
                ep->stock[ar.wanted_commodity_id] >= ar.wanted_commodity_qty * 2LL) {
                resp["commodity_id"] = static_cast<int32_t>(ar.wanted_commodity_id);
                resp["commodity_qty"] = ar.wanted_commodity_qty / 2LL;
            }
            if ((ar.wanted_flags & AID_FLAG_TROOPS) && ally && cp->wars_with.empty() && cp->cached_unit_count >= 5) {
                resp["divisions"] = std::min(2, ar.wanted_divisions);
                resp["control_mode"] = 1;
            }
            if ((ar.wanted_flags & AID_FLAG_SANCTIONS) && ar.aggressor_id > 0 && rel >= 35.0) {
                resp["impose_sanctions"] = true;
            }
            cmd_respond_aid_request(cid, ar.id, resp);
        } else if (total_sim_days - ar.created_day >= 4) {
            resp["accept"] = false;
            cmd_respond_aid_request(cid, ar.id, resp);
        }
    }
}

void PixelWarSim::step_diplomacy_and_aid_daily() {
    if (!geo_economy_initialized) return;

    // 1. Decay relation modifiers linearly & prune expired ones
    for (auto it = relation_modifiers.begin(); it != relation_modifiers.end();) {
        if (it->days_left > 0) it->days_left--;
        if (it->days_left <= 0) {
            it = relation_modifiers.erase(it);
        } else {
            it->current_tenths = static_cast<int32_t>(
                (static_cast<int64_t>(it->initial_tenths) * static_cast<int64_t>(it->days_left)) /
                static_cast<int64_t>(std::max(1, it->total_days)));
            if (it->current_tenths == 0) it = relation_modifiers.erase(it);
            else ++it;
        }
    }

    // 2. Security guarantees countdown
    for (auto it = security_guarantees.begin(); it != security_guarantees.end();) {
        it->days_remaining--;
        if (it->days_remaining <= 0) it = security_guarantees.erase(it);
        else ++it;
    }

    // 3. Expire ignored AidRequests (applies trust penalty for allies!)
    for (auto &ar : aid_requests) {
        if (ar.status == AidStatus::OPEN && total_sim_days >= ar.expires_day) {
            ar.status = AidStatus::EXPIRED;
            bool ally = are_allies(ar.recipient_id, ar.requester_id);
            record_diplomatic_action(ar.recipient_id, ar.requester_id, DiploActionType::AID_REFUSED_EXPIRED,
                                     ally ? 130 : 20, ally ? DCTX_PACT_VIOLATION : 0);
        }
    }

    // 3b. Expire unanswered PendingDiploProposals cleanly
    for (auto &pr : pending_diplo_proposals) {
        if (pr.status == 0 && total_sim_days >= pr.expires_day) {
            pr.status = 3;
        }
    }

    // 4. Expire ignored UltimatumOffers -> automatic refusal & war declaration!
    for (auto &u : active_ultimatums) {
        if (u.status == UltimatumStatus::OPEN && total_sim_days >= u.expires_day) {
            u.status = UltimatumStatus::EXPIRED;
            const CountryData *ca = get_country_ptr(u.actor_id);
            const CountryData *ct = get_country_ptr(u.target_id);
            if (ca && ct && ca->alive && ct->alive && !are_at_war(u.actor_id, u.target_id) && !are_allies(u.actor_id, u.target_id)) {
                record_diplomatic_action(u.actor_id, u.target_id, DiploActionType::ULTIMATUM_REFUSED, 120, DCTX_AGGRESSIVE);
                cmd_diplomacy_action(u.actor_id, u.target_id, "declare_war", "conquest");
                push_event("diplomacy",
                           ct->name + " проигнорировала ультиматум " + ca->name + " — объявлена война!",
                           ct->cap_x, ct->cap_y, u.actor_id, u.target_id);
            }
            geo_net_version++;
            geo_net_dirty = true;
        }
    }

    // 5. Gradual decay of fear_memory_bonus every 30 days & expire unanswered transfer offers
    for (auto &tf : transfer_offers) {
        if (tf.status == TransferStatus::PENDING && total_sim_days >= tf.expires_day) {
            tf.status = TransferStatus::EXPIRED;
            geo_net_version++;
            geo_net_dirty = true;
        }
    }
    if (transfer_offers.size() > 256) {
        transfer_offers.erase(
            std::remove_if(transfer_offers.begin(), transfer_offers.end(), [&](const TransferOffer &t) {
                return t.status != TransferStatus::PENDING && (total_sim_days - t.created_day > 60);
            }),
            transfer_offers.end());
    }
    if (total_sim_days > 0 && (total_sim_days % 30) == 0) {
        for (auto it = fear_memory_bonus.begin(); it != fear_memory_bonus.end(); ) {
            if (it->second > 1) {
                it->second--;
                ++it;
            } else {
                it = fear_memory_bonus.erase(it);
            }
        }
    }
}

Dictionary PixelWarSim::get_aid_requests_snapshot(int32_t country_id) const {
    Dictionary out;
    Array inc, outg, exp_sent, exp_host;
    for (const auto &ar : aid_requests) {
        if (ar.status != AidStatus::OPEN) continue;
        if (ar.recipient_id != country_id && ar.requester_id != country_id) continue;
        Dictionary d;
        d["id"] = ar.id;
        d["requester_id"] = ar.requester_id;
        d["recipient_id"] = ar.recipient_id;
        d["aggressor_id"] = ar.aggressor_id;
        const CountryData *cr = get_country_ptr(ar.requester_id);
        const CountryData *cp = get_country_ptr(ar.recipient_id);
        const CountryData *ca = get_country_ptr(ar.aggressor_id);
        d["requester_name"] = String::utf8(cr ? cr->name.c_str() : "?");
        d["recipient_name"] = String::utf8(cp ? cp->name.c_str() : "?");
        d["aggressor_name"] = String::utf8(ca ? ca->name.c_str() : "");
        d["urgency"] = static_cast<int32_t>(ar.urgency);
        d["wanted_flags"] = static_cast<int32_t>(ar.wanted_flags);
        d["wanted_commodity_id"] = static_cast<int32_t>(ar.wanted_commodity_id);
        d["wanted_commodity_name"] = String::utf8(get_commodity_catalog()[ar.wanted_commodity_id].name_ru);
        d["wanted_commodity_qty"] = ar.wanted_commodity_qty;
        d["wanted_money_cents"] = ar.wanted_money_cents;
        d["wanted_divisions"] = ar.wanted_divisions;
        d["days_left"] = std::max(0, ar.expires_day - total_sim_days);
        d["reason_ru"] = String::utf8(ar.reason_ru.c_str());
        if (ar.recipient_id == country_id) inc.append(d);
        else outg.append(d);
    }
    for (const UnitData &u : units.dense()) {
        if (u.hp <= 0.0f || u.expeditionary_owner_id <= 0) continue;
        if (u.expeditionary_owner_id == country_id || u.expeditionary_host_id == country_id) {
            Dictionary ud;
            ud["unit_id"] = static_cast<int64_t>(u.id);
            ud["model_name"] = String::utf8(u.model_name.c_str());
            ud["owner_id"] = u.expeditionary_owner_id;
            ud["host_id"] = u.expeditionary_host_id;
            ud["mode"] = static_cast<int32_t>(u.expeditionary_mode);
            if (u.expeditionary_owner_id == country_id) exp_sent.append(ud);
            else exp_host.append(ud);
        }
    }
    out["incoming"] = inc;
    out["outgoing"] = outg;
    out["expeditionary_sent"] = exp_sent;
    out["expeditionary_hosted"] = exp_host;
    return out;
}

Dictionary PixelWarSim::cmd_sign_peace_treaty_ex(int32_t actor_id, int32_t target_id,
                                                 const String &treaty_type, const Dictionary &clauses) {
    Dictionary res = cmd_sign_peace_treaty(actor_id, target_id, treaty_type);
    if (!static_cast<bool>(res.get("ok", false))) return res;

    // Apply extended economic & financial clauses from PeaceTreatyDialog!
    if (static_cast<bool>(clauses.get("unfreeze_assets", false))) {
        for (size_t i = 0; i < frozen_assets.size(); ++i) {
            const FrozenAsset &fa = frozen_assets[i];
            if ((fa.owner_id == target_id && fa.custodian_id == actor_id) ||
                (fa.owner_id == actor_id && fa.custodian_id == target_id)) {
                if (fa.status == FrozenAssetStatus::FROZEN || fa.status == FrozenAssetStatus::YIELD_REDIRECT) {
                    cmd_manage_frozen_asset(fa.custodian_id, fa.id, 3, 0, 0);
                }
            }
        }
    }
    if (static_cast<bool>(clauses.get("lift_sanctions", false))) {
        cmd_lift_sanctions(actor_id, target_id);
        cmd_lift_sanctions(target_id, actor_id);
    }
    if (static_cast<bool>(clauses.get("forgive_debts", false))) {
        cmd_substantive_diplomacy(actor_id, target_id, "debt_forgive", Dictionary());
    } else if (static_cast<bool>(clauses.get("restructure_debts", false))) {
        for (const auto &ln : loan_contracts) {
            if (!ln.is_domestic &&
                ((ln.lender_id == actor_id && ln.borrower_id == target_id) ||
                 (ln.lender_id == target_id && ln.borrower_id == actor_id))) {
                cmd_restructure_loan(ln.lender_id, ln.id, 180, 300, 15);
            }
        }
    }
    int64_t extra_rep = static_cast<int64_t>(clauses.get("reparations_extra_cents", 0));
    if (extra_rep > 0) {
        if (CountryEcoProfile *et = get_eco_ptr(target_id)) {
            int64_t pay = std::min(et->treasury_cents / 2LL, extra_rep);
            if (pay > 0) ledger_transfer_money(target_id, actor_id, pay);
        }
    }
    int32_t trade_comm = static_cast<int32_t>(clauses.get("trade_pact_commodity", 0));
    if (trade_comm > 0 && trade_comm < static_cast<int32_t>(COMMODITY_COUNT)) {
        Dictionary td;
        td["target_id"] = target_id;
        td["actor_is_seller"] = false;
        td["commodity_id"] = trade_comm;
        td["qty"] = QTY_SCALE * 15LL;
        td["unit_price_cents"] = (world_market.spot_price_cents[static_cast<size_t>(trade_comm)] * 85LL) / 100LL;
        td["duration_days"] = 180;
        td["defer_ai_reply"] = true;
        int32_t oid = cmd_propose_trade_offer(actor_id, td);
        if (oid > 0) cmd_respond_trade_offer(target_id, oid, true);
    }

    recall_expeditionary_for_war_end(actor_id, target_id);
    record_diplomatic_action(actor_id, target_id, DiploActionType::PEACE_SIGNED, 100, 0);
    geo_net_version++;
    geo_net_dirty = true;
    return res;
}

// NOTE: compute_state_hash() & compute_subsystem_hashes() are implemented in mp_sync.cpp
// covering all 5 subsystems (map, units, economy, diplomacy, rng).

// ============================================================================
// .pwsave v10 BINARY SERIALIZATION & COMPACT ENet DELTA SYNC
// ============================================================================

// ============================================================================
// COERCIVE DIPLOMACY: FEAR SCALE (0..100%) & ULTIMATUMS (THREAT OF WAR)
// ============================================================================

namespace {

inline uint64_t make_pair_key(int32_t actor_id, int32_t target_id) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(actor_id)) << 32) |
           static_cast<uint64_t>(static_cast<uint32_t>(target_id));
}

inline const char *fear_level_label_ru(int32_t fear) {
    if (fear >= 90) return "Паника";
    if (fear >= 70) return "В ужасе";
    if (fear >= 45) return "Опасается";
    if (fear >= 20) return "Насторожена";
    return "Бесстрашна";
}

} // namespace

Dictionary PixelWarSim::get_country_fear_profile(int32_t viewer_cid, int32_t target_cid) const {
    Dictionary out;
    out["fear"] = 0;
    out["label_ru"] = String::utf8("Бесстрашна");
    out["cooldown_days"] = 0;
    Array factors;

    const CountryData *ca = get_country_ptr(viewer_cid);
    const CountryData *ct = get_country_ptr(target_cid);
    if (!ca || !ct || !ca->alive || !ct->alive || viewer_cid == target_cid) {
        out["factors"] = factors;
        return out;
    }

    auto compute_mil_power = [&](int32_t cid) -> double {
        double p = 0.0;
        const CountryData *c = get_country_ptr(cid);
        if (!c || !c->alive) return 0.0;
        for (const UnitData &u : units.dense()) {
            if (u.country_id != cid || u.hp <= 0.0f) continue;
            double w = 1.0;
            if (u.domain == 1) w = 1.8;      // Naval
            else if (u.domain == 2) w = 1.6; // Air
            else if (u.type_id.find("tank") != std::string::npos || u.type_id == "mbt") w = 1.55;
            else if (u.type_id == "artillery" || u.type_id == "mlrs") w = 1.35;
            p += w * std::clamp(static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)), 0.2, 1.5);
        }
        p += std::sqrt(std::max(0.0, static_cast<double>(c->manpower)) / 50000.0) * 1.4;
        p += std::sqrt(std::max(0.0, c->gdp_billions)) * 0.22;
        return std::max(1.0, p);
    };

    double actor_pow = compute_mil_power(viewer_cid);
    double target_pow = compute_mil_power(target_cid);

    // Account for target's alliance & security guarantors (reduces fear!)
    double ally_shield = 0.0;
    int32_t ally_cnt = 0;
    if (ct->alliance_id > 0) {
        for (const auto &ckv : countries) {
            const CountryData &oc = ckv.second;
            if (oc.id == target_cid || oc.id == viewer_cid || !oc.alive) continue;
            if (oc.alliance_id == ct->alliance_id) {
                ally_shield += compute_mil_power(oc.id) * 0.45;
                ally_cnt++;
            }
        }
    }
    for (const auto &g : security_guarantees) {
        if (g.beneficiary_id == target_cid && g.guarantor_id != viewer_cid && g.days_remaining > 0) {
            ally_shield += compute_mil_power(g.guarantor_id) * 0.40;
            ally_cnt++;
        }
    }

    // 1. Military superiority (0..+42)
    double effective_def = target_pow + ally_shield * 0.65;
    double ratio = actor_pow / std::max(1.0, effective_def);
    int32_t mil_pts = 0;
    if (ratio >= 1.0) {
        mil_pts = std::clamp<int32_t>(static_cast<int32_t>(std::lround(std::log2(ratio) * 18.0 + 4.0)), 0, 42);
    } else {
        mil_pts = std::clamp<int32_t>(static_cast<int32_t>(std::lround(std::log2(std::max(0.125, ratio)) * 10.0)), -18, 0);
    }
    if (mil_pts != 0) {
        Dictionary f;
        f["label"] = String::utf8("Военный перевес");
        f["delta"] = mil_pts;
        factors.append(f);
    }

    // 2. Nuclear deterrence asymmetry (0..+24)
    int32_t a_nukes = ca->nukes_tactical + ca->nukes_strategic * 2;
    int32_t t_nukes = ct->nukes_tactical + ct->nukes_strategic * 2;
    int32_t nuke_pts = 0;
    if (a_nukes > 0 && t_nukes == 0) {
        nuke_pts = std::clamp(12 + a_nukes, 12, 24);
    } else if (a_nukes > t_nukes * 2 && a_nukes >= 4) {
        nuke_pts = std::clamp(6 + (a_nukes - t_nukes) / 2, 6, 14);
    } else if (t_nukes > 0 && a_nukes == 0) {
        nuke_pts = -14;
    }
    if (nuke_pts != 0) {
        Dictionary f;
        f["label"] = String::utf8("Ядерный фактор");
        f["delta"] = nuke_pts;
        factors.append(f);
    }

    // 3. Border proximity & troop concentration near target territory (0..+18)
    bool neighbors = are_neighbors(viewer_cid, target_cid);
    int32_t border_units = 0;
    const float sc = static_cast<float>(std::max(1, grid_w)) / 320.0f;
    const float near_r2 = (42.0f * sc) * (42.0f * sc);
    for (const UnitData &u : units.dense()) {
        if (u.country_id != viewer_cid || u.hp <= 0.0f || u.garrison_base_id > 0) continue;
        float dx = u.x - ct->cap_x;
        float dy = u.y - ct->cap_y;
        if (dx * dx + dy * dy <= near_r2 * 2.25f) {
            border_units++;
            if (border_units >= 25) break;
        }
    }
    int32_t prox_pts = (neighbors ? 8 : 0) + std::min(10, border_units / 2);
    if (!neighbors && border_units == 0) {
        float dx = ca->cap_x - ct->cap_x;
        float dy = ca->cap_y - ct->cap_y;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > 140.0f * sc) prox_pts -= 8; // Far away with no forward presence
    }
    if (prox_pts != 0) {
        Dictionary f;
        f["label"] = String::utf8(neighbors ? "Войска у границ" : "Близость сил");
        f["delta"] = prox_pts;
        factors.append(f);
    }

    // 4. Target exhaustion: active wars & low stability (0..+16)
    int32_t exh_pts = 0;
    if (!ct->wars_with.empty()) exh_pts += std::min<int32_t>(12, static_cast<int32_t>(ct->wars_with.size()) * 7);
    if (ct->stability < 55.0) exh_pts += static_cast<int32_t>(std::lround((55.0 - ct->stability) * 0.16));
    exh_pts = std::clamp(exh_pts, 0, 16);
    if (exh_pts > 0) {
        Dictionary f;
        f["label"] = String::utf8("Истощение и войны цели");
        f["delta"] = exh_pts;
        factors.append(f);
    }

    // 5. Alliance & guarantee deterrence (-20..0)
    int32_t ally_pen = 0;
    if (ally_shield > target_pow * 0.6 && ally_cnt > 0) {
        ally_pen = -std::clamp<int32_t>(static_cast<int32_t>(std::lround(std::min(20.0, 5.0 + (ally_shield / std::max(1.0, actor_pow)) * 12.0))), 4, 20);
        Dictionary f;
        f["label"] = String::utf8("Защита альянса / гарантов");
        f["delta"] = ally_pen;
        factors.append(f);
    }

    // 6. Reputation of aggression + past threat memory (0..+20)
    int32_t rep_pts = 0;
    const CountryEcoProfile *ea = get_eco_ptr(viewer_cid);
    if (ea && ea->global_trust < 600) {
        rep_pts += std::min(10, (600 - ea->global_trust) / 35);
    }
    auto fmit = fear_memory_bonus.find(make_pair_key(viewer_cid, target_cid));
    if (fmit != fear_memory_bonus.end()) {
        rep_pts += std::min(14, fmit->second);
    }
    if (rep_pts > 0) {
        Dictionary f;
        f["label"] = String::utf8("Репутация и прошлые угрозы");
        f["delta"] = rep_pts;
        factors.append(f);
    }

    int32_t raw_fear = mil_pts + nuke_pts + prox_pts + exh_pts + ally_pen + rep_pts;
    if (are_allies(viewer_cid, target_cid)) raw_fear = std::min(raw_fear, 15);
    if (ct->overlord_id == viewer_cid) raw_fear = std::max(raw_fear, 78);
    int32_t fear = std::clamp(raw_fear, 0, 100);

    int32_t cd_left = 0;
    auto cdit = ultimatum_cooldown_until_day.find(make_pair_key(viewer_cid, target_cid));
    if (cdit != ultimatum_cooldown_until_day.end() && cdit->second > total_sim_days) {
        cd_left = cdit->second - total_sim_days;
    }

    out["fear"] = fear;
    out["label_ru"] = String::utf8(fear_level_label_ru(fear));
    out["factors"] = factors;
    out["cooldown_days"] = cd_left;
    out["actor_power"] = actor_pow;
    out["target_power"] = target_pow;
    out["ally_shield"] = ally_shield;
    return out;
}

Dictionary PixelWarSim::evaluate_ultimatum(int32_t actor_id, int32_t target_id, const Dictionary &demand) const {
    Dictionary res;
    res["valid"] = false;
    res["will_accept"] = false;
    res["acceptance_chance"] = 0;
    res["fear"] = 0;
    res["demand_weight"] = 0;
    res["verdict_ru"] = String::utf8("Некорректные параметры ультиматума.");

    const CountryData *ca = get_country_ptr(actor_id);
    const CountryData *ct = get_country_ptr(target_id);
    if (!ca || !ct || !ca->alive || !ct->alive || actor_id == target_id) {
        return res;
    }
    if (are_at_war(actor_id, target_id)) {
        res["verdict_ru"] = String::utf8("Вы уже находитесь в состоянии войны с этой страной.");
        return res;
    }
    if (are_allies(actor_id, target_id)) {
        res["verdict_ru"] = String::utf8("Нельзя предъявить ультиматум военному союзнику.");
        return res;
    }
    if (!(sandbox.enabled && sandbox.disable_diplo_cooldowns)) {
        auto cdit = ultimatum_cooldown_until_day.find(make_pair_key(actor_id, target_id));
        if (cdit != ultimatum_cooldown_until_day.end() && cdit->second > total_sim_days) {
            int32_t left = cdit->second - total_sim_days;
            res["verdict_ru"] = String::utf8(("Повторный ультиматум возможен через " + std::to_string(left) + " дн.").c_str());
            return res;
        }
    }

    // Check if an open ultimatum already exists between these two countries
    for (const auto &u : active_ultimatums) {
        if (u.status == UltimatumStatus::OPEN && u.actor_id == actor_id && u.target_id == target_id) {
            res["verdict_ru"] = String::utf8("Ультиматум этой стране уже отправлен и ожидает ответа.");
            return res;
        }
    }

    Dictionary fp = get_country_fear_profile(actor_id, target_id);
    int32_t fear = int32_t(fp.get("fear", 0));
    const CountryEcoProfile *et = get_eco_ptr(target_id);

    int64_t money_cents = std::max<int64_t>(0, int64_t(demand.get("money_cents", 0)));
    if (money_cents == 0 && double(demand.get("money", 0.0)) > 0.0) {
        money_cents = double_to_cents(double(demand.get("money", 0.0)));
    }
    if (et) money_cents = std::min(money_cents, std::max<int64_t>(0, et->treasury_cents));

    int32_t comm_id = int32_t(demand.get("commodity_id", 0));
    int64_t comm_qty = std::max<int64_t>(0, int64_t(demand.get("commodity_qty", 0)));
    if (et && comm_id > 0 && static_cast<size_t>(comm_id) < COMMODITY_COUNT) {
        comm_qty = std::min(comm_qty, std::max<int64_t>(0, et->stock[static_cast<size_t>(comm_id)]));
    } else {
        comm_qty = 0;
    }

    Array reg_arr = demand.get("region_ids", Array());
    std::vector<int32_t> valid_regs;
    int32_t total_target_regs = 0;
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id == target_id) total_target_regs++;
    }
    bool includes_capital = false;
    int64_t req_pop = 0;
    for (int i = 0; i < reg_arr.size(); ++i) {
        int32_t rid = int32_t(reg_arr[i]);
        auto rit = regions.find(rid);
        if (rit != regions.end() && rit->second.owner_id == target_id) {
            if (std::find(valid_regs.begin(), valid_regs.end(), rid) == valid_regs.end()) {
                valid_regs.push_back(rid);
                if (rit->second.is_capital) includes_capital = true;
                req_pop += rit->second.population;
            }
        }
    }
    if (total_target_regs > 0 && static_cast<int32_t>(valid_regs.size()) >= total_target_regs) {
        res["verdict_ru"] = String::utf8("Нельзя забрать все регионы страны сразу — оставьте хотя бы один регион или потребуйте вассалитет.");
        return res;
    }

    bool want_access = bool(demand.get("mil_access", false)) && !has_military_access(actor_id, target_id);
    bool want_vassal = bool(demand.get("vassalize", false)) && (ct->overlord_id != actor_id);

    if (money_cents <= 0 && comm_qty <= 0 && valid_regs.empty() && !want_access && !want_vassal) {
        res["verdict_ru"] = String::utf8("Выберите хотя бы одно требование (деньги, ресурсы, территории, проход или вассалитет).");
        return res;
    }

    // Calculate demand weight (0..135)
    int32_t weight = 12; // Base sovereignty pride against any threat
    if (money_cents > 0) {
        double treas = et ? std::max(10000.0, static_cast<double>(et->treasury_cents)) : 100000.0;
        double frac = std::clamp(static_cast<double>(money_cents) / treas, 0.0, 1.0);
        weight += std::clamp<int32_t>(static_cast<int32_t>(std::lround(8.0 + frac * 34.0)), 8, 42);
    }
    if (comm_qty > 0 && et) {
        double stk = std::max(100.0, static_cast<double>(et->stock[static_cast<size_t>(comm_id)]));
        double frac = std::clamp(static_cast<double>(comm_qty) / stk, 0.0, 1.0);
        weight += std::clamp<int32_t>(static_cast<int32_t>(std::lround(7.0 + frac * 24.0)), 7, 31);
    }
    if (!valid_regs.empty()) {
        double reg_frac = static_cast<double>(valid_regs.size()) / static_cast<double>(std::max(1, total_target_regs));
        double pop_frac = static_cast<double>(req_pop) / static_cast<double>(std::max<int64_t>(1, ct->total_population));
        weight += static_cast<int32_t>(std::lround(22.0 + valid_regs.size() * 11.0 + reg_frac * 35.0 + pop_frac * 20.0));
        if (includes_capital) weight += 32;
    }
    if (want_access) weight += 16;
    if (want_vassal) {
        weight += 62;
        if (ct->gdp_billions > 800.0 || ct->total_population > 45000000) weight += 28; // Great powers resist vassalization!
    }

    // Target pride for major powers
    if (ct->nukes_strategic > 0) weight += 14;
    if (ct->gdp_billions > 1500.0) weight += 10;

    int32_t margin = fear - weight;
    int32_t chance = std::clamp(50 + margin * 3, 0, 100);
    bool will_accept = (margin >= 0);

    std::string verdict;
    if (is_human_controlled(target_id)) {
        verdict = "Цель управляется игроком: ультиматум будет отправлен на рассмотрение (10 дн., при отказе или истечении срока — война).";
    } else if (margin >= 15) {
        verdict = ct->name + " в панике перед вашей мощью и почти наверняка выполнит требования.";
    } else if (margin >= 0) {
        verdict = ct->name + " опасается войны и с высокой вероятностью уступит ультиматуму.";
    } else if (margin >= -15) {
        verdict = ct->name + " скорее откажется и примет бой — снизьте требования или усильте давление у границ.";
    } else {
        verdict = ct->name + " не боится вас достаточно для таких уступок и гарантированно выберет войну!";
    }

    res["valid"] = true;
    res["fear"] = fear;
    res["fear_label"] = fp.get("label_ru", String::utf8("Бесстрашна"));
    res["demand_weight"] = weight;
    res["margin"] = margin;
    res["acceptance_chance"] = chance;
    res["will_accept"] = will_accept;
    res["target_is_ai"] = ct->is_ai;
    res["verdict_ru"] = String::utf8(verdict.c_str());
    return res;
}

Dictionary PixelWarSim::execute_ultimatum_terms(UltimatumOffer &u) {
    Dictionary res;
    res["ok"] = false;
    CountryData *ca = get_country_ptr(u.actor_id);
    CountryData *ct = get_country_ptr(u.target_id);
    if (!ca || !ct || !ca->alive || !ct->alive) return res;

    std::vector<std::string> done_parts;

    // 1. Money tribute (strict int64 double-entry transfer!)
    if ((u.demand_flags & ULTI_FLAG_MONEY) && u.demand_money_cents > 0) {
        const CountryEcoProfile *et = get_eco_ptr(u.target_id);
        int64_t pay = et ? std::min(u.demand_money_cents, std::max<int64_t>(0, et->treasury_cents)) : 0;
        if (pay > 0 && ledger_transfer_money(u.target_id, u.actor_id, pay)) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.0f казны", static_cast<double>(pay) / 100.0);
            done_parts.push_back(buf);
        }
    }

    // 2. Strategic resource tribute
    if ((u.demand_flags & ULTI_FLAG_COMMODITY) && u.demand_commodity_qty > 0 &&
        u.demand_commodity_id > 0 && u.demand_commodity_id < COMMODITY_COUNT) {
        const CountryEcoProfile *et = get_eco_ptr(u.target_id);
        int64_t qty = et ? std::min(u.demand_commodity_qty, std::max<int64_t>(0, et->stock[u.demand_commodity_id])) : 0;
        if (qty > 0 && ledger_transfer_commodity(u.target_id, u.actor_id, u.demand_commodity_id, qty)) {
            const auto &cat = get_commodity_catalog();
            std::string cname = cat[u.demand_commodity_id].name_ru;
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%lld ед. (%s)", static_cast<long long>(qty / QTY_SCALE), cname.c_str());
            done_parts.push_back(buf);
        }
    }

    // 3. Territory transfer (regions + all owned cells)
    if ((u.demand_flags & ULTI_FLAG_REGIONS) && !u.demand_region_ids.empty()) {
        std::unordered_set<int32_t> reg_set;
        for (int32_t rid : u.demand_region_ids) {
            auto rit = regions.find(rid);
            if (rit != regions.end() && rit->second.owner_id == u.target_id) {
                reg_set.insert(rid);
                rit->second.owner_id = u.actor_id;
                rit->second.core_owner_id = u.actor_id;
                rit->second.is_capital = false;
                net_dirty_regions.insert(rid);
            }
        }
        if (!reg_set.empty()) {
            std::vector<uint16_t> ult_rids;
            ult_rids.reserve(reg_set.size());
            for (int32_t rid : reg_set) {
                if (rid > 0 && rid <= 65535) ult_rids.push_back(static_cast<uint16_t>(rid));
            }
            bool any_ult_cell = false;
            for (size_t idx = 0; idx < cell_owner.size(); ++idx) {
                if (cell_owner[idx] == static_cast<uint16_t>(u.target_id) &&
                    reg_set.count(static_cast<int32_t>(cell_region[idx]))) {
                    cell_owner[idx] = static_cast<uint16_t>(u.actor_id);
                    clear_cell_capture(static_cast<uint32_t>(idx));
                    mark_cell_dirty_local_only(static_cast<uint32_t>(idx), true);
                    any_ult_cell = true;
                }
            }
            if (any_ult_cell && !ult_rids.empty()) {
                NetTerritoryOp op;
                op.kind = NetTerrOpKind::REGIONS_TRANSFER;
                op.from_cid = u.target_id;
                op.to_cid = u.actor_id;
                op.region_ids = std::move(ult_rids);
                enqueue_net_territory_op(std::move(op));
            }
            // Relocate target units standing on ceded land back to target capital so none get stranded
            for (UnitData &un : units.dense()) {
                if (un.country_id == u.target_id && un.domain == 0 && un.hp > 0.0f) {
                    int gx = std::clamp(static_cast<int>(un.x), 0, grid_w - 1);
                    int gy = std::clamp(static_cast<int>(un.y), 0, grid_h - 1);
                    uint32_t cidx = static_cast<uint32_t>(gy * grid_w + gx);
                    if (cidx < cell_owner.size() && cell_owner[cidx] == static_cast<uint16_t>(u.actor_id)) {
                        un.x = ct->cap_x;
                        un.y = ct->cap_y;
                        un.target_x = ct->cap_x;
                        un.target_y = ct->cap_y;
                        un.path_waypoints.clear();
                        un.net_priority_until_tick = sim_tick + 30ULL;
                        net_teleported_units.insert(un.id);
                    }
                }
            }
            regions_version++;
            cap_regions_dirty = true;
            supply_dirty = true;
            palette_dirty = true;
            init_country_cell_counts();
            if (ct->current_cells == 0u) {
                ct->alive = false;
            } else {
                ensure_country_capital_valid(u.target_id);
            }
            ensure_country_capital_valid(u.actor_id);
            recompute_country_aggregates();
            rebuild_country_neighbors();
            mark_country_label_dirty(u.actor_id);
            mark_country_label_dirty(u.target_id);
            recompute_dirty_country_labels(true);
            done_parts.push_back(std::to_string(reg_set.size()) + " рег.");
        }
    }

    // 4. Forced Military Access
    if (u.demand_flags & ULTI_FLAG_MIL_ACCESS) {
        if (std::find(ca->mil_access_with.begin(), ca->mil_access_with.end(), u.target_id) == ca->mil_access_with.end()) {
            ca->mil_access_with.push_back(u.target_id);
        }
        if (std::find(ct->mil_access_with.begin(), ct->mil_access_with.end(), u.actor_id) == ct->mil_access_with.end()) {
            ct->mil_access_with.push_back(u.actor_id);
        }
        invalidate_nav_diplomacy();
        done_parts.push_back("право прохода");
    }

    // 5. Forced Vassalization / Protectorate
    if (u.demand_flags & ULTI_FLAG_VASSALIZE) {
        ct->overlord_id = u.actor_id;
        ct->alliance_id = ca->alliance_id;
        if (std::find(ca->mil_access_with.begin(), ca->mil_access_with.end(), u.target_id) == ca->mil_access_with.end()) {
            ca->mil_access_with.push_back(u.target_id);
        }
        if (std::find(ct->mil_access_with.begin(), ct->mil_access_with.end(), u.actor_id) == ct->mil_access_with.end()) {
            ct->mil_access_with.push_back(u.actor_id);
        }
        palette_dirty = true;
        invalidate_nav_diplomacy();
        done_parts.push_back("вассалитет");
    }

    sync_all_legacy_from_eco();
    record_diplomatic_action(u.actor_id, u.target_id, DiploActionType::ULTIMATUM_YIELDED, 120, DCTX_AGGRESSIVE);
    fear_memory_bonus[make_pair_key(u.actor_id, u.target_id)] =
        std::min(20, fear_memory_bonus[make_pair_key(u.actor_id, u.target_id)] + 12);
    ultimatum_cooldown_until_day[make_pair_key(u.actor_id, u.target_id)] = total_sim_days + 30;
    geo_net_version++;
    geo_net_dirty = true;

    std::string summary;
    for (size_t i = 0; i < done_parts.size(); ++i) {
        if (i > 0) summary += ", ";
        summary += done_parts[i];
    }
    if (summary.empty()) summary = "уступки";
    std::string msg = ct->name + " испугалась войны и приняла ультиматум " + ca->name + " (" + summary + ").";
    push_event("diplomacy", msg, ct->cap_x, ct->cap_y, u.actor_id, u.target_id);

    res["ok"] = true;
    res["accepted"] = true;
    res["war_started"] = false;
    res["message"] = String::utf8(msg.c_str());
    return res;
}

Dictionary PixelWarSim::cmd_issue_ultimatum(int32_t actor_id, int32_t target_id, const Dictionary &demand) {
    Dictionary ev = evaluate_ultimatum(actor_id, target_id, demand);
    if (!bool(ev.get("valid", false))) {
        Dictionary err;
        err["ok"] = false;
        err["accepted"] = false;
        err["war_started"] = false;
        err["message"] = ev.get("verdict_ru", String::utf8("Невозможно предъявить ультиматум."));
        return err;
    }

    CountryData *ca = get_country_ptr(actor_id);
    CountryData *ct = get_country_ptr(target_id);
    const CountryEcoProfile *et = get_eco_ptr(target_id);

    UltimatumOffer u;
    u.id = next_ultimatum_id++;
    u.actor_id = actor_id;
    u.target_id = target_id;
    u.fear_at_issue = int32_t(ev.get("fear", 0));
    u.demand_weight = int32_t(ev.get("demand_weight", 0));
    u.created_day = total_sim_days;
    u.expires_day = total_sim_days + 10;
    u.status = UltimatumStatus::OPEN;

    int64_t money_cents = std::max<int64_t>(0, int64_t(demand.get("money_cents", 0)));
    if (money_cents == 0 && double(demand.get("money", 0.0)) > 0.0) {
        money_cents = double_to_cents(double(demand.get("money", 0.0)));
    }
    if (et) money_cents = std::min(money_cents, std::max<int64_t>(0, et->treasury_cents));
    if (money_cents > 0) {
        u.demand_flags |= ULTI_FLAG_MONEY;
        u.demand_money_cents = money_cents;
    }

    int32_t comm_id = int32_t(demand.get("commodity_id", 0));
    int64_t comm_qty = std::max<int64_t>(0, int64_t(demand.get("commodity_qty", 0)));
    if (et && comm_id > 0 && static_cast<size_t>(comm_id) < COMMODITY_COUNT && comm_qty > 0) {
        comm_qty = std::min(comm_qty, std::max<int64_t>(0, et->stock[static_cast<size_t>(comm_id)]));
        if (comm_qty > 0) {
            u.demand_flags |= ULTI_FLAG_COMMODITY;
            u.demand_commodity_id = static_cast<uint16_t>(comm_id);
            u.demand_commodity_qty = comm_qty;
        }
    }

    Array reg_arr = demand.get("region_ids", Array());
    for (int i = 0; i < reg_arr.size(); ++i) {
        int32_t rid = int32_t(reg_arr[i]);
        auto rit = regions.find(rid);
        if (rit != regions.end() && rit->second.owner_id == target_id) {
            if (std::find(u.demand_region_ids.begin(), u.demand_region_ids.end(), rid) == u.demand_region_ids.end()) {
                u.demand_region_ids.push_back(rid);
            }
        }
    }
    if (!u.demand_region_ids.empty()) u.demand_flags |= ULTI_FLAG_REGIONS;
    if (bool(demand.get("mil_access", false)) && !has_military_access(actor_id, target_id)) {
        u.demand_flags |= ULTI_FLAG_MIL_ACCESS;
    }
    if (bool(demand.get("vassalize", false)) && ct->overlord_id != actor_id) {
        u.demand_flags |= ULTI_FLAG_VASSALIZE;
    }

    // Build human-readable summary
    std::vector<std::string> parts;
    if (u.demand_flags & ULTI_FLAG_MONEY) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.0f казны", static_cast<double>(u.demand_money_cents) / 100.0);
        parts.push_back(buf);
    }
    if (u.demand_flags & ULTI_FLAG_COMMODITY) {
        const auto &cat = get_commodity_catalog();
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%lld ед. %s", static_cast<long long>(u.demand_commodity_qty / QTY_SCALE), cat[u.demand_commodity_id].name_ru);
        parts.push_back(buf);
    }
    if (u.demand_flags & ULTI_FLAG_REGIONS) {
        std::string rnames;
        for (size_t i = 0; i < std::min<size_t>(u.demand_region_ids.size(), 3); ++i) {
            if (i > 0) rnames += ", ";
            auto rit = regions.find(u.demand_region_ids[i]);
            rnames += (rit != regions.end()) ? rit->second.city_name : ("#" + std::to_string(u.demand_region_ids[i]));
        }
        if (u.demand_region_ids.size() > 3) rnames += " (+" + std::to_string(u.demand_region_ids.size() - 3) + ")";
        parts.push_back("территории: " + rnames);
    }
    if (u.demand_flags & ULTI_FLAG_MIL_ACCESS) parts.push_back("право прохода");
    if (u.demand_flags & ULTI_FLAG_VASSALIZE) parts.push_back("вассалитет");
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) u.summary_ru += "; ";
        u.summary_ru += parts[i];
    }

    // Case 1: Target is controlled by a HUMAN player (SP/MP/co-op) -> NEVER auto-accept! Queue pending ultimatum
    if (is_human_controlled(target_id)) {
        active_ultimatums.push_back(u);
        geo_net_version++;
        geo_net_dirty = true;
        std::string ev_msg = ca->name + " предъявила ультиматум " + ct->name + " (" + u.summary_ru + ")! Срок ответа: 10 дн.";
        push_event("diplomacy", ev_msg, ct->cap_x, ct->cap_y, actor_id, target_id);
        Dictionary out;
        out["ok"] = true;
        out["pending_player"] = true;
        out["accepted"] = false;
        out["war_started"] = false;
        out["ultimatum_id"] = u.id;
        out["message"] = String::utf8(("Ультиматум отправлен игроку (" + ct->name + "). Ожидание ответа (10 дн.)...").c_str());
        return out;
    }

    // Case 2: Target is AI -> immediate deterministic resolution based on Fear vs Demand Weight
    bool accepts = bool(ev.get("will_accept", false));
    if (accepts) {
        u.status = UltimatumStatus::ACCEPTED;
        return execute_ultimatum_terms(u);
    } else {
        u.status = UltimatumStatus::REJECTED;
        record_diplomatic_action(actor_id, target_id, DiploActionType::ULTIMATUM_REFUSED, 120, DCTX_AGGRESSIVE);
        ultimatum_cooldown_until_day[make_pair_key(actor_id, target_id)] = total_sim_days + 30;
        cmd_diplomacy_action(actor_id, target_id, "declare_war", "conquest");
        geo_net_version++;
        geo_net_dirty = true;
        std::string msg = ct->name + " отвергла ультиматум " + ca->name + " (" + u.summary_ru + ") — началась война!";
        push_event("diplomacy", msg, ct->cap_x, ct->cap_y, actor_id, target_id);
        Dictionary out;
        out["ok"] = true;
        out["accepted"] = false;
        out["war_started"] = true;
        out["message"] = String::utf8(msg.c_str());
        return out;
    }
}

Dictionary PixelWarSim::cmd_respond_ultimatum(int32_t responder_id, int32_t ultimatum_id, bool accept) {
    Dictionary err;
    err["ok"] = false;
    err["message"] = String::utf8("Ультиматум не найден или уже закрыт.");

    for (auto &u : active_ultimatums) {
        if (u.id != ultimatum_id || u.status != UltimatumStatus::OPEN) continue;
        if (u.target_id != responder_id) {
            err["message"] = String::utf8("Вы не являетесь адресатом этого ультиматума.");
            return err;
        }
        const CountryData *ca = get_country_ptr(u.actor_id);
        const CountryData *ct = get_country_ptr(u.target_id);
        if (!ca || !ct || !ca->alive || !ct->alive) {
            u.status = UltimatumStatus::EXPIRED;
            return err;
        }
        if (accept) {
            u.status = UltimatumStatus::ACCEPTED;
            return execute_ultimatum_terms(u);
        } else {
            u.status = UltimatumStatus::REJECTED;
            record_diplomatic_action(u.actor_id, u.target_id, DiploActionType::ULTIMATUM_REFUSED, 120, DCTX_AGGRESSIVE);
            ultimatum_cooldown_until_day[make_pair_key(u.actor_id, u.target_id)] = total_sim_days + 30;
            cmd_diplomacy_action(u.actor_id, u.target_id, "declare_war", "conquest");
            geo_net_version++;
            geo_net_dirty = true;
            std::string msg = ct->name + " отклонила ультиматум " + ca->name + " — объявлена война!";
            push_event("diplomacy", msg, ct->cap_x, ct->cap_y, u.actor_id, u.target_id);
            Dictionary out;
            out["ok"] = true;
            out["accepted"] = false;
            out["war_started"] = true;
            out["message"] = String::utf8(msg.c_str());
            return out;
        }
    }
    return err;
}

Dictionary PixelWarSim::get_ultimatums_snapshot(int32_t country_id) const {
    Dictionary out;
    Array inc, outg;
    for (const auto &u : active_ultimatums) {
        if (u.status != UltimatumStatus::OPEN) continue;
        if (u.target_id != country_id && u.actor_id != country_id) continue;
        Dictionary d;
        d["id"] = u.id;
        d["actor_id"] = u.actor_id;
        d["target_id"] = u.target_id;
        const CountryData *ca = get_country_ptr(u.actor_id);
        const CountryData *ct = get_country_ptr(u.target_id);
        d["actor_name"] = String::utf8(ca ? ca->name.c_str() : "?");
        d["target_name"] = String::utf8(ct ? ct->name.c_str() : "?");
        d["demand_flags"] = static_cast<int32_t>(u.demand_flags);
        d["money"] = static_cast<double>(u.demand_money_cents) / 100.0;
        d["summary_ru"] = String::utf8(u.summary_ru.c_str());
        d["fear_at_issue"] = u.fear_at_issue;
        d["days_left"] = std::max(0, u.expires_day - total_sim_days);
        if (u.target_id == country_id) inc.append(d);
        else outg.append(d);
    }
    out["incoming"] = inc;
    out["outgoing"] = outg;
    return out;
}

void PixelWarSim::serialize_geo_economy_v10(std::vector<uint8_t> &out_buf) const {
    GeoBinW w{out_buf};
    w.pod(geo_economy_initialized);
    w.pod(total_sim_days);
    w.pod(next_trade_offer_id);
    w.pod(next_trade_contract_id);
    w.pod(next_customs_union_id);
    w.pod(next_loan_id);
    w.pod(next_deposit_id);
    w.pod(next_frozen_id);
    w.pod(next_fund_id);
    w.pod(next_fund_prop_id);
    w.pod(next_sanction_id);
    w.pod(next_aid_req_id);
    w.pod(next_action_seq_id);

    // Ledger audit totals
    w.pod(ledger_audit.initial_money_cents);
    w.pod(ledger_audit.total_money_created_cents);
    w.pod(ledger_audit.total_money_destroyed_cents);
    w.bytes(ledger_audit.initial_comm.data(), sizeof(int64_t) * COMMODITY_COUNT);
    w.bytes(ledger_audit.total_comm_created.data(), sizeof(int64_t) * COMMODITY_COUNT);
    w.bytes(ledger_audit.total_comm_destroyed.data(), sizeof(int64_t) * COMMODITY_COUNT);

    // World market
    w.bytes(world_market.spot_price_cents.data(), sizeof(int64_t) * COMMODITY_COUNT);
    w.bytes(world_market.prev_price_cents.data(), sizeof(int64_t) * COMMODITY_COUNT);
    w.bytes(world_market.global_supply.data(), sizeof(int64_t) * COMMODITY_COUNT);
    w.bytes(world_market.global_demand.data(), sizeof(int64_t) * COMMODITY_COUNT);
    w.bytes(world_market.global_reserves.data(), sizeof(int64_t) * COMMODITY_COUNT);

    // Active CountryEcoProfiles
    uint32_t ecnt = 0;
    for (const auto &e : country_eco) if (e.active) ecnt++;
    w.pod(ecnt);
    for (const auto &e : country_eco) {
        if (!e.active) continue;
        w.pod(e.country_id);
        w.pod(e.treasury_cents);
        w.pod(e.domestic_credit_pool_cents);
        w.pod(e.domestic_debt_cents);
        w.pod(e.escrow_cash_cents);
        w.pod(e.daily_tax_cents);
        w.pod(e.daily_trade_net_cents);
        w.pod(e.daily_budget_spend_cents);
        w.pod(e.daily_debt_service_cents);
        w.pod(e.daily_net_cents);
        w.pod(e.tax_rate_pct);
        w.pod(e.mil_budget_pct);
        w.pod(e.social_budget_pct);
        w.pod(e.infra_rd_budget_pct);
        w.pod(e.subsidy_pct);
        w.pod(e.inflation_bps);
        w.pod(e.credit_rating);
        w.pod(e.financial_trust);
        w.pod(e.global_trust);
        w.pod(e.domestic_rate_bps);
        w.pod(e.default_count);
        w.pod(e.default_cooldown_days);
        w.pod(e.is_financial_hub);
        w.pod(e.clearing_network_id);
        w.pod(e.customs_union_id);
        w.pod(e.base_tariff_bps);
        w.pod(e.transit_fee_bps);
        w.pod(e.pipeline_level);
        w.pod(e.auto_import_deficit);
        w.pod(e.storage_cap);
        w.bytes(e.stock.data(), sizeof(int64_t) * COMMODITY_COUNT);
        w.bytes(e.escrow_comm.data(), sizeof(int64_t) * COMMODITY_COUNT);
        w.bytes(e.deposit_richness.data(), sizeof(int32_t) * COMMODITY_COUNT);
        w.bytes(e.export_ban.data(), COMMODITY_COUNT);
        w.bytes(e.deficit_flags.data(), COMMODITY_COUNT);
        uint32_t ptn = static_cast<uint32_t>(e.partner_tariffs.size());
        w.pod(ptn);
        for (const auto &kv : e.partner_tariffs) { w.pod(kv.first); w.pod(kv.second); }
        w.i32_vec(e.transit_closed_for);
    }

    // Trade offers & contracts
    w.pod(static_cast<uint32_t>(trade_offers.size()));
    for (const auto &of : trade_offers) {
        w.pod(of.id); w.pod(of.proposer_id); w.pod(of.target_id); w.pod(of.seller_id); w.pod(of.buyer_id);
        w.pod(of.last_editor_id); w.pod(of.round); w.pod(of.kind); w.pod(of.commodity_id); w.pod(of.qty_per_day);
        w.pod(of.is_one_shot); w.pod(of.barter_commodity_id); w.pod(of.barter_qty); w.str(of.arms_unit_type);
        w.pod(of.arms_unit_count); w.pod(of.unit_price_cents); w.pod(of.duration_days); w.pod(of.pay_mode);
        w.pod(of.clearing_network_id); w.pod(of.incoterm); w.pod(of.parallel_broker_id); w.pod(of.status);
        w.pod(of.created_day); w.pod(of.expires_day);
    }
    w.pod(static_cast<uint32_t>(trade_contracts.size()));
    for (const auto &tc : trade_contracts) {
        w.pod(tc.id); w.pod(tc.seller_id); w.pod(tc.buyer_id); w.pod(tc.kind); w.pod(tc.commodity_id);
        w.pod(tc.qty_per_day); w.pod(tc.barter_commodity_id); w.pod(tc.barter_qty); w.pod(tc.unit_price_cents);
        w.pod(tc.days_remaining); w.pod(tc.pay_mode); w.pod(tc.clearing_network_id); w.pod(tc.incoterm);
        w.pod(tc.parallel_broker_id); w.pod(tc.route_mode); w.pod(tc.maritime_route_id);
        w.i32_vec(tc.transit_countries);
        w.pod(static_cast<uint32_t>(tc.corridor_waypoints.size()));
        for (const Vector2 &v : tc.corridor_waypoints) { w.pod(v.x); w.pod(v.y); }
        w.pod(tc.cargo_in_transit_qty); w.pod(tc.prepaid_escrow_cents);
        w.pod(tc.active); w.pod(tc.paused_blocked); w.str(tc.block_reason);
        w.pod(tc.total_delivered_qty); w.pod(tc.total_paid_cents); w.pod(tc.gray_detection_heat);
    }

    // Customs unions
    w.pod(static_cast<uint32_t>(customs_unions.size()));
    for (const auto &cu : customs_unions) {
        w.pod(cu.id); w.str(cu.name); w.pod(cu.leader_id); w.pod(cu.external_tariff_bps); w.i32_vec(cu.members);
    }

    // Loans, Foreign Deposits, Frozen Assets, Funds, Sanctions
    w.pod(static_cast<uint32_t>(loan_contracts.size()));
    for (const auto &ln : loan_contracts) w.pod(ln);
    w.pod(static_cast<uint32_t>(foreign_deposits.size()));
    for (const auto &d : foreign_deposits) w.pod(d);
    w.pod(static_cast<uint32_t>(frozen_assets.size()));
    for (const auto &fa : frozen_assets) {
        w.pod(fa.id); w.pod(fa.owner_id); w.pod(fa.custodian_id); w.pod(fa.asset_kind);
        w.pod(fa.principal_amount); w.pod(fa.accrued_yield_cents); w.pod(fa.origin_fund_id);
        w.pod(fa.yield_beneficiary_cid); w.pod(fa.yield_target_fund_id); w.pod(fa.status);
        w.pod(fa.frozen_day); w.str(fa.reason);
    }
    w.pod(static_cast<uint32_t>(economic_funds.size()));
    for (const auto &fn : economic_funds) {
        w.pod(fn.id); w.str(fn.name); w.pod(fn.kind); w.pod(fn.owner_id); w.pod(fn.alliance_id);
        w.pod(fn.strategy); w.pod(fn.custodian_hub_id); w.pod(fn.cash_cents); w.pod(fn.gold_qty);
        w.pod(fn.auto_contrib_bps); w.pod(fn.voting_mode);
        w.pod(static_cast<uint32_t>(fn.members.size()));
        for (const auto &ms : fn.members) w.pod(ms);
        w.pod(static_cast<uint32_t>(fn.proposals.size()));
        for (const auto &pr : fn.proposals) {
            w.pod(pr.id); w.pod(pr.proposer_id); w.pod(pr.recipient_id); w.pod(pr.tranche_kind);
            w.pod(pr.amount_cents); w.pod(pr.created_day); w.pod(pr.expires_day);
            w.i32_vec(pr.votes_for); w.i32_vec(pr.votes_against); w.pod(pr.executed); w.pod(pr.rejected);
        }
    }
    w.pod(static_cast<uint32_t>(sanction_packages.size()));
    for (const auto &sp : sanction_packages) w.pod(sp);

    // Diplomatic Ledger, Relation Modifiers, Aid Requests, Security Guarantees
    w.pod(static_cast<uint32_t>(diplo_action_ledger.size()));
    for (const auto &rec : diplo_action_ledger) w.pod(rec);
    w.pod(static_cast<uint32_t>(relation_modifiers.size()));
    for (const auto &m : relation_modifiers) w.pod(m);
    w.pod(static_cast<uint32_t>(aid_requests.size()));
    for (const auto &ar : aid_requests) {
        w.pod(ar.id); w.pod(ar.requester_id); w.pod(ar.recipient_id); w.pod(ar.aggressor_id);
        w.pod(ar.urgency); w.pod(ar.wanted_flags); w.pod(ar.wanted_commodity_id);
        w.pod(ar.wanted_commodity_qty); w.pod(ar.wanted_money_cents); w.pod(ar.wanted_divisions);
        w.pod(ar.created_day); w.pod(ar.expires_day); w.pod(ar.status); w.str(ar.reason_ru);
    }
    w.pod(static_cast<uint32_t>(security_guarantees.size()));
    for (const auto &g : security_guarantees) w.pod(g);

    // Unit expeditionary flags
    w.pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.pod(u.id);
        w.pod(u.expeditionary_owner_id);
        w.pod(u.expeditionary_host_id);
        w.pod(u.expeditionary_mode);
        w.pod(u.surrogate_built);
    }

    // Optional backward-compatible tail: Ultimatums & Fear Memory ("ULT1")
    constexpr uint32_t kUltMagic = 0x554C5431u;
    w.pod(kUltMagic);
    w.pod(next_ultimatum_id);
    w.pod(static_cast<uint32_t>(active_ultimatums.size()));
    for (const auto &u : active_ultimatums) {
        w.pod(u.id); w.pod(u.actor_id); w.pod(u.target_id); w.pod(u.demand_flags);
        w.pod(u.demand_money_cents); w.pod(u.demand_commodity_id); w.pod(u.demand_commodity_qty);
        w.i32_vec(u.demand_region_ids);
        w.pod(u.fear_at_issue); w.pod(u.demand_weight);
        w.pod(u.created_day); w.pod(u.expires_day); w.pod(u.status);
        w.str(u.summary_ru);
    }
    w.pod(static_cast<uint32_t>(ultimatum_cooldown_until_day.size()));
    for (const auto &kv : ultimatum_cooldown_until_day) {
        w.pod(kv.first); w.pod(kv.second);
    }
    w.pod(static_cast<uint32_t>(fear_memory_bonus.size()));
    for (const auto &kv : fear_memory_bonus) {
        w.pod(kv.first); w.pod(kv.second);
    }

    // Optional backward-compatible tail: Research Queue + Transfer Offers ("TRF1")
    constexpr uint32_t kTrfMagic = 0x54524631u;
    w.pod(kTrfMagic);
    w.pod(next_transfer_offer_id);
    w.pod(static_cast<uint32_t>(transfer_offers.size()));
    for (const auto &tf : transfer_offers) {
        w.pod(tf.id); w.pod(tf.sender_id); w.pod(tf.recipient_id); w.pod(tf.linked_aid_req_id);
        w.pod(tf.kind); w.pod(tf.mode); w.pod(tf.commodity_id); w.pod(tf.commodity_qty);
        w.str(tf.equip_unit_type); w.pod(tf.equip_count); w.pod(tf.money_cents);
        w.pod(tf.is_daily); w.pod(tf.duration_days);
        w.pod(tf.loan_term_days); w.pod(tf.loan_rate_bps); w.pod(tf.loan_grace_days);
        w.pod(tf.barter_commodity_id); w.pod(tf.barter_qty); w.pod(tf.barter_money_cents);
        w.pod(tf.created_day); w.pod(tf.expires_day); w.pod(tf.status); w.str(tf.note_ru);
    }
    uint32_t rq_cnt = 0;
    for (const auto &ckv : countries) {
        if (!ckv.second.research_queue.empty()) rq_cnt++;
    }
    w.pod(rq_cnt);
    for (const auto &ckv : countries) {
        if (ckv.second.research_queue.empty()) continue;
        w.pod(ckv.first);
        w.pod(static_cast<uint16_t>(std::min<size_t>(ckv.second.research_queue.size(), 8)));
        for (size_t qi = 0; qi < std::min<size_t>(ckv.second.research_queue.size(), 8); ++qi) {
            w.str(ckv.second.research_queue[qi]);
        }
    }

    // Optional backward-compatible tail: RNG state, Seed, Dynamic Mode, AI Doctrines & Save Players ("AI1S")
    constexpr uint32_t kAi1Magic = 0x41493153u;
    w.pod(kAi1Magic);
    w.pod(active_random_seed);
    w.pod(dynamic_world_mode);
    w.pod(last_global_ai_war_tick);
    w.pod(is_custom_map_world);
    w.pod(human_country_id);
    {
        std::ostringstream oss;
        oss << rng;
        w.str(oss.str());
    }
    w.str(save_meta_players_json);
    w.pod(static_cast<uint32_t>(ai_country_states.size()));
    for (size_t i = 0; i < ai_country_states.size(); ++i) {
        const CountryAiState &st = ai_country_states[i];
        w.pod(st.doctrine);
        w.pod(st.trait_ambition);
        w.pod(st.trait_caution);
        w.pod(st.trait_trade);
        w.pod(st.trait_diplomacy);
        w.pod(st.last_diplo_day);
        w.pod(st.last_war_eval_day);
        w.pod(st.last_peace_eval_day);
        w.pod(st.rival_cid);
        w.pod(st.threat_cid);
        w.pod(st.primary_enemy_id);
        w.pod(st.last_mob_day);
        w.pod(st.war_cells_anchor);
        w.pod(st.war_cells_anchor_day);
    }

    // Optional backward-compatible tail: Pending Diplomatic Proposals ("DPR1")
    constexpr uint32_t kDpr1Magic = 0x44505231u;
    w.pod(kDpr1Magic);
    w.pod(next_diplo_prop_id);
    w.pod(static_cast<uint32_t>(pending_diplo_proposals.size()));
    for (const auto &pr : pending_diplo_proposals) {
        w.pod(pr.id);
        w.pod(pr.actor_id);
        w.pod(pr.target_id);
        w.str(pr.action_type);
        w.str(pr.extra);
        w.str(pr.summary_ru);
        w.pod(pr.created_day);
        w.pod(pr.expires_day);
        w.pod(pr.status);
    }

    // Optional backward-compatible tail: Sandbox+ Settings ("SBX1")
    constexpr uint32_t kSbx1Magic = 0x53425831u;
    w.pod(kSbx1Magic);
    w.pod(sandbox.enabled);
    w.pod(sandbox.mp_permission);
    w.pod(sandbox.forbid_tools_in_combat);
    w.pod(sandbox.infinite_treasury);
    w.pod(sandbox.start_economy_mult);
    w.pod(sandbox.infinite_resources);
    w.pod(sandbox.disable_famine);
    w.pod(sandbox.disable_inflation_defaults);
    w.pod(sandbox.instant_build);
    w.pod(sandbox.instant_train);
    w.pod(sandbox.unlimited_supply_cap);
    w.pod(sandbox.infinite_manpower);
    w.pod(sandbox.free_army_upkeep);
    w.pod(sandbox.research_speed_mult);
    w.pod(sandbox.unlock_all_techs);
    w.pod(sandbox.infinite_nukes);
    w.pod(sandbox.bypass_nuke_reqs);
    w.pod(sandbox.disable_abm_intercept);
    w.pod(sandbox.fallout_mode);
    w.pod(sandbox.passive_ai);
    w.pod(sandbox.disable_infamy_sanctions);
    w.pod(sandbox.disable_diplo_cooldowns);
    w.pod(sandbox.allow_country_switch);
    w.pod(sandbox_start_mult_applied);

    // Optional backward-compatible tail: Real Armies OOB + Passport Cosmetics + Food Breakdown ("OOB1")
    constexpr uint32_t kOob1Magic = 0x4F4F4231u;
    w.pod(kOob1Magic);
    std::vector<int32_t> sorted_cids;
    sorted_cids.reserve(countries.size());
    for (const auto &ckv : countries) sorted_cids.push_back(ckv.first);
    std::sort(sorted_cids.begin(), sorted_cids.end());
    w.pod(static_cast<uint32_t>(sorted_cids.size()));
    for (int32_t cid : sorted_cids) {
        const CountryData &c = countries.at(cid);
        w.pod(c.id);
        w.pod(c.has_custom_flag);
        w.str(c.cosmetic_tag);
        w.str(c.base_name);
        w.pod(c.capital_move_cooldown_days);
        w.pod(c.oob_standing_divisions);
    }
    w.pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.pod(u.id);
        w.pod(u.personnel_count);
    }
    w.pod(static_cast<uint32_t>(country_eco.size()));
    for (const CountryEcoProfile &e : country_eco) {
        w.pod(e.active);
        if (!e.active) continue;
        w.pod(e.daily_food_base_prod);
        w.pod(e.daily_food_farm_prod);
        w.pod(e.daily_food_civ_cons);
        w.pod(e.daily_food_army_cons);
        w.pod(e.daily_food_ind_cons);
    }

    // PWSV v11+ Lossless Extended State Tail ("EXT1", length-prefixed for strict framing & forward safety)
    constexpr uint32_t kExt1Magic = 0x45585431u; // "EXT1"
    constexpr uint32_t kExt1Version = 1u;
    constexpr uint32_t kExt1EndSentinel = 0x31545845u; // "1TXE"
    std::vector<uint8_t> ext_buf;
    ext_buf.reserve(65536);
    GeoBinW ew{ext_buf};
    ew.pod(kExt1Version);

    // 1. Extended country fields & exact war_started_tick map
    ew.pod(static_cast<uint32_t>(sorted_cids.size()));
    for (int32_t cid : sorted_cids) {
        const CountryData &c = countries.at(cid);
        ew.pod(c.id);
        ew.pod(c.political_power);
        ew.pod(c.daily_income);
        ew.pod(c.cached_maritime_trade_income);
        ew.pod(c.cached_active_trade_routes);
        ew.pod(c.nuke_retaliation_cooldown);
        std::vector<std::pair<int32_t, uint64_t>> wst;
        wst.reserve(c.war_started_tick.size());
        for (const auto &wkv : c.war_started_tick) wst.emplace_back(wkv.first, wkv.second);
        std::sort(wst.begin(), wst.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        ew.pod(static_cast<uint32_t>(wst.size()));
        for (const auto &wkv : wst) {
            ew.pod(wkv.first);
            ew.pod(wkv.second);
        }
    }

    // 2. Extended unit fields (orders, combat flags, amphibious/air state)
    ew.pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        ew.pod(u.id);
        ew.pod(u.max_org);
        ew.pod(u.fire_cooldown);
        ew.pod(u.disengage_ticks);
        ew.pod(u.in_combat);
        ew.pod(u.encircled);
        ew.pod(u.hold_position);
        ew.pod(u.air_orbit_phase);
        ew.pod(u.pending_amphib_x);
        ew.pod(u.pending_amphib_y);
    }

    // 3. Queue surrogate flags
    ew.pod(static_cast<uint32_t>(unit_production_queue.size()));
    for (const auto &ord : unit_production_queue) {
        ew.pod(ord.id);
        ew.pod(ord.surrogate_built);
    }
    ew.pod(static_cast<uint32_t>(spawn_release_queue.size()));
    for (const auto &ord : spawn_release_queue) {
        ew.pod(ord.id);
        ew.pod(ord.surrogate_built);
    }

    // 4. Pairwise peace truces & spawn cooldowns (sorted for deterministic serialization)
    std::vector<std::pair<uint64_t, uint64_t>> sorted_truces(truce_until_tick.begin(), truce_until_tick.end());
    std::sort(sorted_truces.begin(), sorted_truces.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    ew.pod(static_cast<uint32_t>(sorted_truces.size()));
    for (const auto &kv : sorted_truces) {
        ew.pod(kv.first);
        ew.pod(kv.second);
    }
    std::vector<std::pair<int32_t, int32_t>> sorted_scd(spawn_source_cooldown.begin(), spawn_source_cooldown.end());
    std::sort(sorted_scd.begin(), sorted_scd.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    ew.pod(static_cast<uint32_t>(sorted_scd.size()));
    for (const auto &kv : sorted_scd) {
        ew.pod(kv.first);
        ew.pod(kv.second);
    }

    // 5. Simulation scheduler cursors & world traded volume
    ew.pod(eco_ai_rr_cursor);
    ew.pod(repath_rr_cursor);
    ew.pod(human_repath_rr_cursor);
    ew.pod(war_ai_rr_cursor);
    ew.bytes(world_market.global_traded_vol.data(), sizeof(int64_t) * COMMODITY_COUNT);

    // 6. Active CountryEcoProfile extended daily rates & fuel deficit flags
    uint32_t ext_ecnt = 0;
    for (const auto &e : country_eco) if (e.active) ext_ecnt++;
    ew.pod(ext_ecnt);
    for (const auto &e : country_eco) {
        if (!e.active) continue;
        ew.pod(e.country_id);
        ew.pod(e.capital_controls);
        ew.pod(e.fuel_deficit_active);
        ew.pod(e.fuel_speed_pen_pct);
        ew.pod(e.fuel_combat_pen_pct);
        ew.pod(e.fuel_air_grounded);
        ew.pod(e.ai_last_trade_day);
        ew.pod(e.ai_last_loan_day);
        ew.pod(e.ai_last_aid_req_day);
        ew.bytes(e.daily_prod.data(), sizeof(int64_t) * COMMODITY_COUNT);
        ew.bytes(e.daily_cons.data(), sizeof(int64_t) * COMMODITY_COUNT);
        ew.bytes(e.daily_net.data(), sizeof(int64_t) * COMMODITY_COUNT);
        ew.bytes(e.daily_army_cons.data(), sizeof(int64_t) * COMMODITY_COUNT);
        ew.bytes(e.daily_ind_cons.data(), sizeof(int64_t) * COMMODITY_COUNT);
        ew.bytes(e.last_trade_comm_net.data(), sizeof(int64_t) * COMMODITY_COUNT);
        ew.bytes(e.last_aid_comm_net.data(), sizeof(int64_t) * COMMODITY_COUNT);
    }
    ew.pod(kExt1EndSentinel);

    w.pod(kExt1Magic);
    w.pod(static_cast<uint32_t>(ext_buf.size()));
    w.bytes(ext_buf.data(), ext_buf.size());

    // PWSV v12+ Extended Unions, Attack Modes & Flag Customization ("EXT2", length-prefixed & backward-compatible)
    constexpr uint32_t kExt2Magic = 0x45585432u; // "EXT2"
    constexpr uint32_t kExt2Version = 1u;
    constexpr uint32_t kExt2EndSentinel = 0x32545845u; // "2TXE"
    std::vector<uint8_t> ext2_buf;
    ext2_buf.reserve(16384);
    GeoBinW e2{ext2_buf};
    e2.pod(kExt2Version);

    // 1. Country extended flag customization, map flag overlay & attack mode
    e2.pod(static_cast<uint32_t>(sorted_cids.size()));
    for (int32_t cid : sorted_cids) {
        const CountryData &c = countries.at(cid);
        e2.pod(c.id);
        e2.pod(c.flag_emblem_color);
        e2.pod(c.flag_emblem_outline);
        e2.pod(c.flag_emblem_scale);
        e2.pod(c.flag_emblem_pos_x);
        e2.pod(c.flag_emblem_pos_y);
        e2.pod(c.map_flag_overlay);
        e2.pod(c.attack_mode);
    }

    // 2. Alliance / Custom Union extended symbolism, language & shared currency
    std::vector<int32_t> sorted_aids;
    sorted_aids.reserve(alliances.size());
    for (const auto &akv : alliances) sorted_aids.push_back(akv.first);
    std::sort(sorted_aids.begin(), sorted_aids.end());
    e2.pod(static_cast<uint32_t>(sorted_aids.size()));
    for (int32_t aid : sorted_aids) {
        const AllianceData &al = alliances.at(aid);
        e2.pod(al.id);
        e2.str(al.tag);
        e2.str(al.flag_layout);
        e2.pod(al.flag_c1);
        e2.pod(al.flag_c2);
        e2.pod(al.flag_c3);
        e2.pod(al.flag_emblem_color);
        e2.pod(al.flag_emblem_outline);
        e2.pod(al.flag_emblem_scale);
        e2.pod(al.flag_emblem_pos_x);
        e2.pod(al.flag_emblem_pos_y);
        e2.str(al.official_language);
        e2.str(al.currency_name);
        e2.str(al.currency_code);
    }

    // 3. LassoOrder attack modes
    std::vector<int32_t> sorted_lids;
    sorted_lids.reserve(lasso_orders.size());
    for (const auto &lkv : lasso_orders) sorted_lids.push_back(lkv.first);
    std::sort(sorted_lids.begin(), sorted_lids.end());
    e2.pod(static_cast<uint32_t>(sorted_lids.size()));
    for (int32_t lid : sorted_lids) {
        const LassoOrder &lo = lasso_orders.at(lid);
        e2.pod(lo.id);
        e2.pod(lo.attack_mode);
    }
    e2.pod(kExt2EndSentinel);

    w.pod(kExt2Magic);
    w.pod(static_cast<uint32_t>(ext2_buf.size()));
    w.bytes(ext2_buf.data(), ext2_buf.size());

    // PWSV v13+ WeatherGrid, Sub-day Time, Structured War Goals & Active Reparations ("EXT3", length-prefixed & backward-compatible)
    constexpr uint32_t kExt3Magic = 0x45585433u; // "EXT3"
    constexpr uint32_t kExt3Version = 1u;
    constexpr uint32_t kExt3EndSentinel = 0x33545845u; // "3TXE"
    std::vector<uint8_t> ext3_buf;
    ext3_buf.reserve(44000);
    GeoBinW e3{ext3_buf};
    e3.pod(kExt3Version);

    // 1. Sub-day clock & WeatherGrid deterministic state
    e3.pod(world_hour);
    e3.pod(weather_step_seq);
    e3.pod(weather_rng_state);
    e3.pod(static_cast<uint32_t>(weather_fronts.size()));
    for (const WeatherFront &wf : weather_fronts) {
        e3.pod(wf.x);
        e3.pod(wf.y);
        e3.pod(wf.vx);
        e3.pod(wf.vy);
        e3.pod(wf.radius_x);
        e3.pod(wf.radius_y);
        e3.pod(wf.intensity);
        e3.pod(wf.moisture_add);
        e3.pod(wf.ttl_steps);
        e3.pod(wf.kind);
    }
    // Planar layout of WEATHER_CELLS (4608) for high ZSTD compression ratio
    e3.pod(static_cast<uint32_t>(WEATHER_CELLS));
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].weather_type);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].cloud_q);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].precip_q);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].temp_c);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].wind_x_q);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].wind_y_q);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].snow_q);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) e3.pod(weather_cells[static_cast<size_t>(i)].mud_q);

    // 2. Structured WarGoalData per active war (sorted by war_id)
    std::vector<int32_t> sorted_wids;
    sorted_wids.reserve(active_wars.size());
    for (const auto &wkv : active_wars) sorted_wids.push_back(wkv.first);
    std::sort(sorted_wids.begin(), sorted_wids.end());
    e3.pod(static_cast<uint32_t>(sorted_wids.size()));
    for (int32_t wid : sorted_wids) {
        const WarGoalData &g = active_wars.at(wid).goal_data;
        e3.pod(wid);
        e3.pod(static_cast<uint8_t>(g.type));
        e3.pod(static_cast<uint8_t>(g.status));
        e3.pod(g.attacker_id);
        e3.pod(g.defender_id);
        e3.pod(g.beneficiary_id);
        e3.pod(g.war_goal_progress);
        e3.pod(g.required_warscore);
        e3.pod(g.goal_held_by_attacker);
        e3.i32_vec(g.target_region_ids);
    }

    // 3. Active war reparation monthly pacts
    e3.pod(next_reparation_id);
    e3.pod(static_cast<uint32_t>(active_reparations.size()));
    for (const ActiveReparationPact &rp : active_reparations) {
        e3.pod(rp.id);
        e3.pod(rp.payer_id);
        e3.pod(rp.receiver_id);
        e3.pod(rp.monthly_cents);
        e3.pod(rp.months_left);
        e3.pod(rp.next_pay_day);
    }
    e3.pod(kExt3EndSentinel);

    w.pod(kExt3Magic);
    w.pod(static_cast<uint32_t>(ext3_buf.size()));
    w.bytes(ext3_buf.data(), ext3_buf.size());
}

bool PixelWarSim::deserialize_geo_economy_v10(const uint8_t *data, size_t size, size_t &pos) {
    GeoBinR r{data, size, pos, true};
    geo_economy_initialized = r.pod<bool>();
    total_sim_days = r.pod<int32_t>();
    next_trade_offer_id = r.pod<int32_t>();
    next_trade_contract_id = r.pod<int32_t>();
    next_customs_union_id = r.pod<int32_t>();
    next_loan_id = r.pod<int32_t>();
    next_deposit_id = r.pod<int32_t>();
    next_frozen_id = r.pod<int32_t>();
    next_fund_id = r.pod<int32_t>();
    next_fund_prop_id = r.pod<int32_t>();
    next_sanction_id = r.pod<int32_t>();
    next_aid_req_id = r.pod<int32_t>();
    next_action_seq_id = r.pod<uint64_t>();

    ledger_audit.reset();
    ledger_audit.initial_money_cents = r.pod<int64_t>();
    ledger_audit.total_money_created_cents = r.pod<int64_t>();
    ledger_audit.total_money_destroyed_cents = r.pod<int64_t>();
    r.bytes(ledger_audit.initial_comm.data(), sizeof(int64_t) * COMMODITY_COUNT);
    r.bytes(ledger_audit.total_comm_created.data(), sizeof(int64_t) * COMMODITY_COUNT);
    r.bytes(ledger_audit.total_comm_destroyed.data(), sizeof(int64_t) * COMMODITY_COUNT);

    r.bytes(world_market.spot_price_cents.data(), sizeof(int64_t) * COMMODITY_COUNT);
    r.bytes(world_market.prev_price_cents.data(), sizeof(int64_t) * COMMODITY_COUNT);
    r.bytes(world_market.global_supply.data(), sizeof(int64_t) * COMMODITY_COUNT);
    r.bytes(world_market.global_demand.data(), sizeof(int64_t) * COMMODITY_COUNT);
    r.bytes(world_market.global_reserves.data(), sizeof(int64_t) * COMMODITY_COUNT);

    const size_t csz = std::max<size_t>(1, country_by_id.size());
    country_eco.assign(csz, CountryEcoProfile{});
    uint32_t ecnt = r.pod<uint32_t>();
    if (!r.check_count(ecnt, 4096u)) return false;
    for (uint32_t i = 0; i < ecnt && r.ok; ++i) {
        int32_t cid = r.pod<int32_t>();
        if (!r.ok || cid <= 0 || cid > 8192) { r.ok = false; return false; }
        CountryEcoProfile e;
        e.country_id = cid;
        e.active = true;
        e.treasury_cents = r.pod<int64_t>();
        e.domestic_credit_pool_cents = r.pod<int64_t>();
        e.domestic_debt_cents = r.pod<int64_t>();
        e.escrow_cash_cents = r.pod<int64_t>();
        e.daily_tax_cents = r.pod<int64_t>();
        e.daily_trade_net_cents = r.pod<int64_t>();
        e.daily_budget_spend_cents = r.pod<int64_t>();
        e.daily_debt_service_cents = r.pod<int64_t>();
        e.daily_net_cents = r.pod<int64_t>();
        e.tax_rate_pct = r.pod<int32_t>();
        e.mil_budget_pct = r.pod<int32_t>();
        e.social_budget_pct = r.pod<int32_t>();
        e.infra_rd_budget_pct = r.pod<int32_t>();
        e.subsidy_pct = r.pod<int32_t>();
        e.inflation_bps = r.pod<int32_t>();
        e.credit_rating = r.pod<int32_t>();
        e.financial_trust = r.pod<int32_t>();
        e.global_trust = r.pod<int32_t>();
        e.domestic_rate_bps = r.pod<int32_t>();
        e.default_count = r.pod<int32_t>();
        e.default_cooldown_days = r.pod<int32_t>();
        e.is_financial_hub = r.pod<bool>();
        e.clearing_network_id = r.pod<int32_t>();
        e.customs_union_id = r.pod<int32_t>();
        e.base_tariff_bps = r.pod<int32_t>();
        e.transit_fee_bps = r.pod<int32_t>();
        e.pipeline_level = r.pod<int32_t>();
        e.auto_import_deficit = r.pod<bool>();
        e.storage_cap = r.pod<int64_t>();
        r.bytes(e.stock.data(), sizeof(int64_t) * COMMODITY_COUNT);
        r.bytes(e.escrow_comm.data(), sizeof(int64_t) * COMMODITY_COUNT);
        r.bytes(e.deposit_richness.data(), sizeof(int32_t) * COMMODITY_COUNT);
        r.bytes(e.export_ban.data(), COMMODITY_COUNT);
        r.bytes(e.deficit_flags.data(), COMMODITY_COUNT);
        uint32_t ptn = r.pod<uint32_t>();
        if (!r.check_count(ptn, 1024u)) return false;
        e.partner_tariffs.reserve(ptn);
        for (uint32_t j = 0; j < ptn && r.ok; ++j) {
            int32_t pid = r.pod<int32_t>();
            int32_t tbps = r.pod<int32_t>();
            e.partner_tariffs.emplace_back(pid, tbps);
        }
        e.transit_closed_for = r.i32_vec();
        if (!r.ok) return false;
        if (static_cast<size_t>(cid) >= country_eco.size()) country_eco.resize(static_cast<size_t>(cid) + 1);
        country_eco[static_cast<size_t>(cid)] = std::move(e);
    }

    trade_offers.clear();
    uint32_t ofn = r.pod<uint32_t>();
    if (!r.check_count(ofn, 16384u)) return false;
    trade_offers.reserve(ofn);
    for (uint32_t i = 0; i < ofn && r.ok; ++i) {
        TradeOffer of;
        of.id = r.pod<int32_t>(); of.proposer_id = r.pod<int32_t>(); of.target_id = r.pod<int32_t>();
        of.seller_id = r.pod<int32_t>(); of.buyer_id = r.pod<int32_t>(); of.last_editor_id = r.pod<int32_t>();
        of.round = r.pod<int32_t>(); of.kind = r.pod<TradeDealKind>(); of.commodity_id = r.pod<uint16_t>();
        of.qty_per_day = r.pod<int64_t>(); of.is_one_shot = r.pod<bool>();
        of.barter_commodity_id = r.pod<uint16_t>(); of.barter_qty = r.pod<int64_t>();
        of.arms_unit_type = r.str(); of.arms_unit_count = r.pod<int32_t>();
        of.unit_price_cents = r.pod<int64_t>(); of.duration_days = r.pod<int32_t>();
        of.pay_mode = r.pod<TradePayMode>(); of.clearing_network_id = r.pod<int32_t>();
        of.incoterm = r.pod<TradeIncoterm>(); of.parallel_broker_id = r.pod<int32_t>();
        of.status = r.pod<OfferStatus>(); of.created_day = r.pod<int32_t>(); of.expires_day = r.pod<int32_t>();
        trade_offers.push_back(std::move(of));
    }

    trade_contracts.clear();
    uint32_t tcn = r.pod<uint32_t>();
    if (!r.check_count(tcn, 16384u)) return false;
    trade_contracts.reserve(tcn);
    for (uint32_t i = 0; i < tcn && r.ok; ++i) {
        TradeContract tc;
        tc.id = r.pod<int32_t>(); tc.seller_id = r.pod<int32_t>(); tc.buyer_id = r.pod<int32_t>();
        tc.kind = r.pod<TradeDealKind>(); tc.commodity_id = r.pod<uint16_t>();
        tc.qty_per_day = r.pod<int64_t>(); tc.barter_commodity_id = r.pod<uint16_t>();
        tc.barter_qty = r.pod<int64_t>(); tc.unit_price_cents = r.pod<int64_t>();
        tc.days_remaining = r.pod<int32_t>(); tc.pay_mode = r.pod<TradePayMode>();
        tc.clearing_network_id = r.pod<int32_t>(); tc.incoterm = r.pod<TradeIncoterm>();
        tc.parallel_broker_id = r.pod<int32_t>(); tc.route_mode = r.pod<uint8_t>();
        tc.maritime_route_id = r.pod<int32_t>(); tc.transit_countries = r.i32_vec();
        uint32_t wpn = r.pod<uint32_t>();
        if (!r.check_count(wpn, 1024u)) return false;
        tc.corridor_waypoints.reserve(wpn);
        for (uint32_t j = 0; j < wpn && r.ok; ++j) {
            float wx = r.pod<float>(); float wy = r.pod<float>();
            tc.corridor_waypoints.emplace_back(wx, wy);
        }
        tc.cargo_in_transit_qty = r.pod<int64_t>(); tc.prepaid_escrow_cents = r.pod<int64_t>();
        tc.active = r.pod<bool>(); tc.paused_blocked = r.pod<bool>(); tc.block_reason = r.str();
        tc.total_delivered_qty = r.pod<int64_t>(); tc.total_paid_cents = r.pod<int64_t>();
        tc.gray_detection_heat = r.pod<int32_t>();
        trade_contracts.push_back(std::move(tc));
    }

    customs_unions.clear();
    uint32_t cun = r.pod<uint32_t>();
    if (!r.check_count(cun, 1024u)) return false;
    for (uint32_t i = 0; i < cun && r.ok; ++i) {
        CustomsUnion cu;
        cu.id = r.pod<int32_t>(); cu.name = r.str(); cu.leader_id = r.pod<int32_t>();
        cu.external_tariff_bps = r.pod<int32_t>(); cu.members = r.i32_vec();
        customs_unions.push_back(std::move(cu));
    }

    loan_contracts.clear();
    uint32_t lnn = r.pod<uint32_t>();
    if (!r.check_count(lnn, 16384u)) return false;
    loan_contracts.resize(lnn);
    for (uint32_t i = 0; i < lnn && r.ok; ++i) loan_contracts[i] = r.pod<LoanContract>();
    foreign_deposits.clear();
    uint32_t fdn = r.pod<uint32_t>();
    if (!r.check_count(fdn, 16384u)) return false;
    foreign_deposits.resize(fdn);
    for (uint32_t i = 0; i < fdn && r.ok; ++i) foreign_deposits[i] = r.pod<ForeignReserveDeposit>();
    frozen_assets.clear();
    uint32_t fan = r.pod<uint32_t>();
    if (!r.check_count(fan, 16384u)) return false;
    frozen_assets.reserve(fan);
    for (uint32_t i = 0; i < fan && r.ok; ++i) {
        FrozenAsset fa;
        fa.id = r.pod<int32_t>(); fa.owner_id = r.pod<int32_t>(); fa.custodian_id = r.pod<int32_t>();
        fa.asset_kind = r.pod<FrozenAssetKind>(); fa.principal_amount = r.pod<int64_t>();
        fa.accrued_yield_cents = r.pod<int64_t>(); fa.origin_fund_id = r.pod<int32_t>();
        fa.yield_beneficiary_cid = r.pod<int32_t>(); fa.yield_target_fund_id = r.pod<int32_t>();
        fa.status = r.pod<FrozenAssetStatus>(); fa.frozen_day = r.pod<int32_t>(); fa.reason = r.str();
        frozen_assets.push_back(std::move(fa));
    }
    economic_funds.clear();
    uint32_t fnn = r.pod<uint32_t>();
    if (!r.check_count(fnn, 4096u)) return false;
    economic_funds.reserve(fnn);
    for (uint32_t i = 0; i < fnn && r.ok; ++i) {
        EconomicFund fn;
        fn.id = r.pod<int32_t>(); fn.name = r.str(); fn.kind = r.pod<FundKind>();
        fn.owner_id = r.pod<int32_t>(); fn.alliance_id = r.pod<int32_t>();
        fn.strategy = r.pod<FundStrategy>(); fn.custodian_hub_id = r.pod<int32_t>();
        fn.cash_cents = r.pod<int64_t>(); fn.gold_qty = r.pod<int64_t>();
        fn.auto_contrib_bps = r.pod<int32_t>(); fn.voting_mode = r.pod<uint8_t>();
        uint32_t msn = r.pod<uint32_t>();
        if (!r.check_count(msn, 1024u)) return false;
        fn.members.resize(msn);
        for (uint32_t j = 0; j < msn && r.ok; ++j) fn.members[j] = r.pod<FundMemberShare>();
        uint32_t prn = r.pod<uint32_t>();
        if (!r.check_count(prn, 1024u)) return false;
        fn.proposals.reserve(prn);
        for (uint32_t j = 0; j < prn && r.ok; ++j) {
            FundTrancheProposal pr;
            pr.id = r.pod<int32_t>(); pr.proposer_id = r.pod<int32_t>(); pr.recipient_id = r.pod<int32_t>();
            pr.tranche_kind = r.pod<uint8_t>(); pr.amount_cents = r.pod<int64_t>();
            pr.created_day = r.pod<int32_t>(); pr.expires_day = r.pod<int32_t>();
            pr.votes_for = r.i32_vec(); pr.votes_against = r.i32_vec();
            pr.executed = r.pod<bool>(); pr.rejected = r.pod<bool>();
            fn.proposals.push_back(std::move(pr));
        }
        economic_funds.push_back(std::move(fn));
    }
    sanction_packages.clear();
    uint32_t spn = r.pod<uint32_t>();
    if (!r.check_count(spn, 16384u)) return false;
    sanction_packages.resize(spn);
    for (uint32_t i = 0; i < spn && r.ok; ++i) sanction_packages[i] = r.pod<SanctionPackage>();

    diplo_action_ledger.clear();
    uint32_t dln = r.pod<uint32_t>();
    if (!r.check_count(dln, static_cast<uint32_t>(MAX_DIPLO_LEDGER * 2))) return false;
    diplo_action_ledger.resize(dln);
    for (uint32_t i = 0; i < dln && r.ok; ++i) diplo_action_ledger[i] = r.pod<DiplomacyActionRecord>();
    relation_modifiers.clear();
    uint32_t rmn = r.pod<uint32_t>();
    if (!r.check_count(rmn, static_cast<uint32_t>(MAX_RELATION_MODS * 2))) return false;
    relation_modifiers.resize(rmn);
    for (uint32_t i = 0; i < rmn && r.ok; ++i) relation_modifiers[i] = r.pod<RelationModifier>();
    aid_requests.clear();
    uint32_t arn = r.pod<uint32_t>();
    if (!r.check_count(arn, 8192u)) return false;
    aid_requests.reserve(arn);
    for (uint32_t i = 0; i < arn && r.ok; ++i) {
        AidRequest ar;
        ar.id = r.pod<int32_t>(); ar.requester_id = r.pod<int32_t>(); ar.recipient_id = r.pod<int32_t>();
        ar.aggressor_id = r.pod<int32_t>(); ar.urgency = r.pod<AidUrgency>(); ar.wanted_flags = r.pod<uint32_t>();
        ar.wanted_commodity_id = r.pod<uint16_t>(); ar.wanted_commodity_qty = r.pod<int64_t>();
        ar.wanted_money_cents = r.pod<int64_t>(); ar.wanted_divisions = r.pod<int32_t>();
        ar.created_day = r.pod<int32_t>(); ar.expires_day = r.pod<int32_t>();
        ar.status = r.pod<AidStatus>(); ar.reason_ru = r.str();
        aid_requests.push_back(std::move(ar));
    }
    security_guarantees.clear();
    uint32_t sgn = r.pod<uint32_t>();
    if (!r.check_count(sgn, 8192u)) return false;
    security_guarantees.resize(sgn);
    for (uint32_t i = 0; i < sgn && r.ok; ++i) security_guarantees[i] = r.pod<SecurityGuarantee>();

    uint32_t u10n = r.pod<uint32_t>();
    if (!r.check_count(u10n, 200000u)) return false;
    for (uint32_t i = 0; i < u10n && r.ok; ++i) {
        uint64_t uid = r.pod<uint64_t>();
        int32_t eo = r.pod<int32_t>();
        int32_t eh = r.pod<int32_t>();
        uint8_t em = r.pod<uint8_t>();
        bool sb = r.pod<bool>();
        if (UnitData *up = units.find_ptr(uid)) {
            up->expeditionary_owner_id = eo;
            up->expeditionary_host_id = eh;
            up->expeditionary_mode = em;
            up->surrogate_built = sb;
        }
    }
    if (!r.ok) return false;

    active_ultimatums.clear();
    ultimatum_cooldown_until_day.clear();
    fear_memory_bonus.clear();
    next_ultimatum_id = 1;
    uint32_t peek_m = 0;
    if (r.peek_u32(peek_m) && peek_m == 0x554C5431u) {
        (void)r.pod<uint32_t>();
        next_ultimatum_id = r.pod<int32_t>();
        uint32_t un = r.pod<uint32_t>();
        if (!r.check_count(un, 4096u)) return false;
        active_ultimatums.reserve(un);
        for (uint32_t i = 0; i < un && r.ok; ++i) {
            UltimatumOffer u;
            u.id = r.pod<int32_t>(); u.actor_id = r.pod<int32_t>(); u.target_id = r.pod<int32_t>();
            u.demand_flags = r.pod<uint32_t>(); u.demand_money_cents = r.pod<int64_t>();
            u.demand_commodity_id = r.pod<uint16_t>(); u.demand_commodity_qty = r.pod<int64_t>();
            u.demand_region_ids = r.i32_vec();
            u.fear_at_issue = r.pod<int32_t>(); u.demand_weight = r.pod<int32_t>();
            u.created_day = r.pod<int32_t>(); u.expires_day = r.pod<int32_t>();
            u.status = r.pod<UltimatumStatus>(); u.summary_ru = r.str();
            active_ultimatums.push_back(std::move(u));
        }
        uint32_t cdn = r.pod<uint32_t>();
        if (!r.check_count(cdn, 16384u)) return false;
        for (uint32_t i = 0; i < cdn && r.ok; ++i) {
            uint64_t k = r.pod<uint64_t>();
            int32_t v = r.pod<int32_t>();
            ultimatum_cooldown_until_day[k] = v;
        }
        uint32_t fbn = r.pod<uint32_t>();
        if (!r.check_count(fbn, 16384u)) return false;
        for (uint32_t i = 0; i < fbn && r.ok; ++i) {
            uint64_t k = r.pod<uint64_t>();
            int32_t v = r.pod<int32_t>();
            fear_memory_bonus[k] = v;
        }
        if (!r.ok) return false;
    }

    transfer_offers.clear();
    next_transfer_offer_id = 1;
    for (auto &ckv : countries) ckv.second.research_queue.clear();
    if (r.peek_u32(peek_m) && peek_m == 0x54524631u) {
        (void)r.pod<uint32_t>();
        next_transfer_offer_id = r.pod<int32_t>();
        uint32_t tfn = r.pod<uint32_t>();
        if (!r.check_count(tfn, 4096u)) return false;
        transfer_offers.reserve(tfn);
        for (uint32_t i = 0; i < tfn && r.ok; ++i) {
            TransferOffer tf;
            tf.id = r.pod<int32_t>(); tf.sender_id = r.pod<int32_t>(); tf.recipient_id = r.pod<int32_t>();
            tf.linked_aid_req_id = r.pod<int32_t>();
            tf.kind = r.pod<TransferKind>(); tf.mode = r.pod<TransferMode>();
            tf.commodity_id = r.pod<uint16_t>(); tf.commodity_qty = r.pod<int64_t>();
            tf.equip_unit_type = r.str(); tf.equip_count = r.pod<int32_t>(); tf.money_cents = r.pod<int64_t>();
            tf.is_daily = r.pod<bool>(); tf.duration_days = r.pod<int32_t>();
            tf.loan_term_days = r.pod<int32_t>(); tf.loan_rate_bps = r.pod<int32_t>(); tf.loan_grace_days = r.pod<int32_t>();
            tf.barter_commodity_id = r.pod<uint16_t>(); tf.barter_qty = r.pod<int64_t>(); tf.barter_money_cents = r.pod<int64_t>();
            tf.created_day = r.pod<int32_t>(); tf.expires_day = r.pod<int32_t>();
            tf.status = r.pod<TransferStatus>(); tf.note_ru = r.str();
            transfer_offers.push_back(std::move(tf));
        }
        uint32_t rqn = r.pod<uint32_t>();
        if (!r.check_count(rqn, 4096u)) return false;
        for (uint32_t i = 0; i < rqn && r.ok; ++i) {
            int32_t cid_q = r.pod<int32_t>();
            uint16_t qsz = r.pod<uint16_t>();
            if (!r.check_count(qsz, 64u)) return false;
            std::vector<std::string> qv;
            qv.reserve(qsz);
            for (uint16_t j = 0; j < qsz && r.ok; ++j) qv.push_back(r.str());
            if (r.ok && countries.count(cid_q)) {
                countries[cid_q].research_queue = std::move(qv);
            }
        }
        if (!r.ok) return false;
    }

    if (r.peek_u32(peek_m) && peek_m == 0x41493153u) {
        (void)r.pod<uint32_t>();
        active_random_seed = r.pod<int32_t>();
        dynamic_world_mode = r.pod<bool>();
        last_global_ai_war_tick = r.pod<uint64_t>();
        is_custom_map_world = r.pod<bool>();
        human_country_id = r.pod<int32_t>();
        std::string rng_str = r.str();
        if (r.ok && !rng_str.empty()) {
            std::istringstream iss(rng_str);
            iss >> rng;
            if (iss.fail()) {
                rng.seed(static_cast<uint32_t>(active_random_seed));
            }
        } else if (r.ok) {
            rng.seed(static_cast<uint32_t>(active_random_seed));
        }
        save_meta_players_json = r.str();
        uint32_t ain = r.pod<uint32_t>();
        if (!r.check_count(ain, 8192u)) return false;
        ai_country_states.assign(ain, CountryAiState{});
        for (uint32_t i = 0; i < ain && r.ok; ++i) {
            CountryAiState &st = ai_country_states[i];
            st.doctrine = r.pod<uint8_t>();
            st.trait_ambition = r.pod<uint8_t>();
            st.trait_caution = r.pod<uint8_t>();
            st.trait_trade = r.pod<uint8_t>();
            st.trait_diplomacy = r.pod<uint8_t>();
            st.last_diplo_day = r.pod<int32_t>();
            st.last_war_eval_day = r.pod<int32_t>();
            st.last_peace_eval_day = r.pod<int32_t>();
            st.rival_cid = r.pod<int32_t>();
            st.threat_cid = r.pod<int32_t>();
            st.primary_enemy_id = r.pod<int32_t>();
            st.last_mob_day = r.pod<int32_t>();
            st.war_cells_anchor = r.pod<uint32_t>();
            st.war_cells_anchor_day = r.pod<int32_t>();
        }
        if (!r.ok) return false;
    }

    pending_diplo_proposals.clear();
    next_diplo_prop_id = 1;
    if (r.peek_u32(peek_m) && peek_m == 0x44505231u) {
        (void)r.pod<uint32_t>();
        next_diplo_prop_id = r.pod<int32_t>();
        uint32_t dpn = r.pod<uint32_t>();
        if (!r.check_count(dpn, 4096u)) return false;
        pending_diplo_proposals.reserve(dpn);
        for (uint32_t i = 0; i < dpn && r.ok; ++i) {
            PendingDiploProposal pr;
            pr.id = r.pod<int32_t>();
            pr.actor_id = r.pod<int32_t>();
            pr.target_id = r.pod<int32_t>();
            pr.action_type = r.str();
            pr.extra = r.str();
            pr.summary_ru = r.str();
            pr.created_day = r.pod<int32_t>();
            pr.expires_day = r.pod<int32_t>();
            pr.status = r.pod<uint8_t>();
            pending_diplo_proposals.push_back(std::move(pr));
        }
        if (!r.ok) return false;
    }

    sandbox = SandboxSettings{};
    sandbox_start_mult_applied = false;
    if (r.peek_u32(peek_m) && peek_m == 0x53425831u) {
        (void)r.pod<uint32_t>();
        sandbox.enabled = r.pod<bool>();
        sandbox.mp_permission = r.pod<uint8_t>();
        sandbox.forbid_tools_in_combat = r.pod<bool>();
        sandbox.infinite_treasury = r.pod<bool>();
        sandbox.start_economy_mult = r.pod<float>();
        sandbox.infinite_resources = r.pod<bool>();
        sandbox.disable_famine = r.pod<bool>();
        sandbox.disable_inflation_defaults = r.pod<bool>();
        sandbox.instant_build = r.pod<bool>();
        sandbox.instant_train = r.pod<bool>();
        sandbox.unlimited_supply_cap = r.pod<bool>();
        sandbox.infinite_manpower = r.pod<bool>();
        sandbox.free_army_upkeep = r.pod<bool>();
        sandbox.research_speed_mult = r.pod<float>();
        sandbox.unlock_all_techs = r.pod<bool>();
        sandbox.infinite_nukes = r.pod<bool>();
        sandbox.bypass_nuke_reqs = r.pod<bool>();
        sandbox.disable_abm_intercept = r.pod<bool>();
        sandbox.fallout_mode = r.pod<uint8_t>();
        sandbox.passive_ai = r.pod<bool>();
        sandbox.disable_infamy_sanctions = r.pod<bool>();
        sandbox.disable_diplo_cooldowns = r.pod<bool>();
        sandbox.allow_country_switch = r.pod<bool>();
        sandbox_start_mult_applied = r.pod<bool>();
        if (!r.ok) return false;
    }

    if (r.peek_u32(peek_m) && peek_m == 0x4F4F4231u) {
        (void)r.pod<uint32_t>();
        uint32_t cn = r.pod<uint32_t>();
        if (!r.check_count(cn, 4096u)) return false;
        for (uint32_t i = 0; i < cn && r.ok; ++i) {
            int32_t cid = r.pod<int32_t>();
            bool hcf = r.pod<bool>();
            std::string ctag = r.str();
            std::string bname = r.str();
            int32_t cmcd = r.pod<int32_t>();
            int32_t oobd = r.pod<int32_t>();
            if (r.ok && countries.count(cid)) {
                CountryData &c = countries[cid];
                c.has_custom_flag = hcf;
                c.cosmetic_tag = std::move(ctag);
                c.base_name = bname.empty() ? c.name : std::move(bname);
                c.capital_move_cooldown_days = cmcd;
                c.oob_standing_divisions = oobd;
            }
        }
        uint32_t un = r.pod<uint32_t>();
        if (!r.check_count(un, 200000u)) return false;
        for (uint32_t i = 0; i < un && r.ok; ++i) {
            uint64_t uid = r.pod<uint64_t>();
            int32_t pcnt = r.pod<int32_t>();
            if (r.ok) {
                if (UnitData *up = units.find_ptr(uid)) up->personnel_count = pcnt;
            }
        }
        uint32_t en = r.pod<uint32_t>();
        if (!r.check_count(en, 8192u)) return false;
        for (uint32_t i = 0; i < en && r.ok; ++i) {
            bool act = r.pod<bool>();
            if (!act) continue;
            int64_t fb = r.pod<int64_t>();
            int64_t ff = r.pod<int64_t>();
            int64_t fc = r.pod<int64_t>();
            int64_t fa = r.pod<int64_t>();
            int64_t fi = r.pod<int64_t>();
            if (r.ok && i < country_eco.size() && country_eco[i].active) {
                country_eco[i].daily_food_base_prod = fb;
                country_eco[i].daily_food_farm_prod = ff;
                country_eco[i].daily_food_civ_cons = fc;
                country_eco[i].daily_food_army_cons = fa;
                country_eco[i].daily_food_ind_cons = fi;
            }
        }
        if (!r.ok) return false;
        flag_atlas_version++;
    }

    truce_until_tick.clear();
    spawn_source_cooldown.clear();
    if (r.peek_u32(peek_m) && peek_m == 0x45585431u) {
        (void)r.pod<uint32_t>();
        const uint32_t ext_len = r.pod<uint32_t>();
        if (!r.ok || r.pos + static_cast<size_t>(ext_len) > size) { r.ok = false; return false; }
        const size_t ext_end = r.pos + static_cast<size_t>(ext_len);
        const uint32_t ext_ver = r.pod<uint32_t>();
        if (!r.ok || ext_ver != 1u) { r.ok = false; return false; }

        uint32_t c_ext_n = r.pod<uint32_t>();
        if (!r.check_count(c_ext_n, 4096u)) return false;
        for (uint32_t i = 0; i < c_ext_n && r.ok; ++i) {
            int32_t cid = r.pod<int32_t>();
            double pp = r.pod<double>();
            double dinc = r.pod<double>();
            double mti = r.pod<double>();
            int32_t atr = r.pod<int32_t>();
            uint64_t nrc = r.pod<uint64_t>();
            uint32_t wst_n = r.pod<uint32_t>();
            if (!r.check_count(wst_n, 4096u)) return false;
            std::unordered_map<int32_t, uint64_t> wst;
            wst.reserve(wst_n);
            for (uint32_t j = 0; j < wst_n && r.ok; ++j) {
                int32_t eid = r.pod<int32_t>();
                uint64_t stk = r.pod<uint64_t>();
                wst[eid] = stk;
            }
            if (r.ok && countries.count(cid)) {
                CountryData &c = countries[cid];
                c.political_power = pp;
                c.daily_income = dinc;
                c.cached_maritime_trade_income = mti;
                c.cached_active_trade_routes = atr;
                c.nuke_retaliation_cooldown = nrc;
                c.war_started_tick = std::move(wst);
            }
        }

        uint32_t u_ext_n = r.pod<uint32_t>();
        if (!r.check_count(u_ext_n, 200000u)) return false;
        for (uint32_t i = 0; i < u_ext_n && r.ok; ++i) {
            uint64_t uid = r.pod<uint64_t>();
            float morg = r.pod<float>();
            float fcd = r.pod<float>();
            int32_t dticks = r.pod<int32_t>();
            bool inc = r.pod<bool>();
            bool enc = r.pod<bool>();
            bool hold = r.pod<bool>();
            float aop = r.pod<float>();
            float pax = r.pod<float>();
            float pay = r.pod<float>();
            if (r.ok) {
                if (UnitData *up = units.find_ptr(uid)) {
                    up->max_org = morg;
                    up->fire_cooldown = fcd;
                    up->disengage_ticks = dticks;
                    up->in_combat = inc;
                    up->encircled = enc;
                    up->hold_position = hold;
                    up->air_orbit_phase = aop;
                    up->pending_amphib_x = pax;
                    up->pending_amphib_y = pay;
                }
            }
        }

        uint32_t upq_n = r.pod<uint32_t>();
        if (!r.check_count(upq_n, 32768u)) return false;
        for (uint32_t i = 0; i < upq_n && r.ok; ++i) {
            int32_t oid = r.pod<int32_t>();
            bool surr = r.pod<bool>();
            for (auto &ord : unit_production_queue) {
                if (ord.id == oid) { ord.surrogate_built = surr; break; }
            }
        }

        uint32_t srq_n = r.pod<uint32_t>();
        if (!r.check_count(srq_n, 32768u)) return false;
        for (uint32_t i = 0; i < srq_n && r.ok; ++i) {
            uint64_t oid = r.pod<uint64_t>();
            bool surr = r.pod<bool>();
            for (auto &ord : spawn_release_queue) {
                if (ord.id == oid) { ord.surrogate_built = surr; break; }
            }
        }

        uint32_t tr_n = r.pod<uint32_t>();
        if (!r.check_count(tr_n, 65536u)) return false;
        for (uint32_t i = 0; i < tr_n && r.ok; ++i) {
            uint64_t pk = r.pod<uint64_t>();
            uint64_t ut = r.pod<uint64_t>();
            truce_until_tick[pk] = ut;
        }

        uint32_t scd_n = r.pod<uint32_t>();
        if (!r.check_count(scd_n, 32768u)) return false;
        for (uint32_t i = 0; i < scd_n && r.ok; ++i) {
            int32_t sid = r.pod<int32_t>();
            int32_t cd = r.pod<int32_t>();
            spawn_source_cooldown[sid] = cd;
        }

        eco_ai_rr_cursor = r.pod<uint32_t>();
        repath_rr_cursor = r.pod<uint32_t>();
        human_repath_rr_cursor = r.pod<uint32_t>();
        war_ai_rr_cursor = r.pod<uint32_t>();
        r.bytes(world_market.global_traded_vol.data(), sizeof(int64_t) * COMMODITY_COUNT);

        uint32_t ee_n = r.pod<uint32_t>();
        if (!r.check_count(ee_n, 4096u)) return false;
        for (uint32_t i = 0; i < ee_n && r.ok; ++i) {
            int32_t cid = r.pod<int32_t>();
            bool cc = r.pod<bool>();
            bool fda = r.pod<bool>();
            int32_t fsp = r.pod<int32_t>();
            int32_t fcp = r.pod<int32_t>();
            bool fag = r.pod<bool>();
            int32_t alt = r.pod<int32_t>();
            int32_t all = r.pod<int32_t>();
            int32_t ala = r.pod<int32_t>();
            std::array<int64_t, COMMODITY_COUNT> dp{}, dc{}, dn{}, dac{}, dic{}, ltc{}, lac{};
            r.bytes(dp.data(), sizeof(int64_t) * COMMODITY_COUNT);
            r.bytes(dc.data(), sizeof(int64_t) * COMMODITY_COUNT);
            r.bytes(dn.data(), sizeof(int64_t) * COMMODITY_COUNT);
            r.bytes(dac.data(), sizeof(int64_t) * COMMODITY_COUNT);
            r.bytes(dic.data(), sizeof(int64_t) * COMMODITY_COUNT);
            r.bytes(ltc.data(), sizeof(int64_t) * COMMODITY_COUNT);
            r.bytes(lac.data(), sizeof(int64_t) * COMMODITY_COUNT);
            if (r.ok && cid > 0 && static_cast<size_t>(cid) < country_eco.size() && country_eco[static_cast<size_t>(cid)].active) {
                CountryEcoProfile &e = country_eco[static_cast<size_t>(cid)];
                e.capital_controls = cc;
                e.fuel_deficit_active = fda;
                e.fuel_speed_pen_pct = fsp;
                e.fuel_combat_pen_pct = fcp;
                e.fuel_air_grounded = fag;
                e.ai_last_trade_day = alt;
                e.ai_last_loan_day = all;
                e.ai_last_aid_req_day = ala;
                e.daily_prod = dp;
                e.daily_cons = dc;
                e.daily_net = dn;
                e.daily_army_cons = dac;
                e.daily_ind_cons = dic;
                e.last_trade_comm_net = ltc;
                e.last_aid_comm_net = lac;
            }
        }
        uint32_t end_sent = r.pod<uint32_t>();
        if (!r.ok || end_sent != 0x31545845u || r.pos != ext_end) {
            r.ok = false;
            return false;
        }
    }

    // Optional PWSV v12+ EXT2 block (absent in v10/v11 saves -> clean safe defaults!)
    if (r.peek_u32(peek_m) && peek_m == 0x45585432u) {
        (void)r.pod<uint32_t>();
        const uint32_t ext2_len = r.pod<uint32_t>();
        if (!r.ok || r.pos + static_cast<size_t>(ext2_len) > size) { r.ok = false; return false; }
        const size_t ext2_end = r.pos + static_cast<size_t>(ext2_len);
        const uint32_t ext2_ver = r.pod<uint32_t>();
        if (!r.ok || ext2_ver != 1u) { r.ok = false; return false; }

        uint32_t c2_n = r.pod<uint32_t>();
        if (!r.check_count(c2_n, 4096u)) return false;
        for (uint32_t i = 0; i < c2_n && r.ok; ++i) {
            int32_t cid = r.pod<int32_t>();
            uint32_t ec = r.pod<uint32_t>();
            bool eo = r.pod<bool>();
            float es = r.pod<float>();
            float epx = r.pod<float>();
            float epy = r.pod<float>();
            bool mfo = r.pod<bool>();
            uint8_t am = r.pod<uint8_t>();
            if (r.ok && countries.count(cid)) {
                CountryData &c = countries[cid];
                c.flag_emblem_color = ec;
                c.flag_emblem_outline = eo;
                c.flag_emblem_scale = std::clamp(es, 0.50f, 1.60f);
                c.flag_emblem_pos_x = std::clamp(epx, 0.18f, 0.82f);
                c.flag_emblem_pos_y = std::clamp(epy, 0.22f, 0.78f);
                c.map_flag_overlay = mfo;
                c.attack_mode = std::min<uint8_t>(am, 3u);
            }
        }

        uint32_t a2_n = r.pod<uint32_t>();
        if (!r.check_count(a2_n, 1024u)) return false;
        for (uint32_t i = 0; i < a2_n && r.ok; ++i) {
            int32_t aid = r.pod<int32_t>();
            std::string tag = r.str();
            std::string fl = r.str();
            uint32_t c1 = r.pod<uint32_t>();
            uint32_t c2 = r.pod<uint32_t>();
            uint32_t c3 = r.pod<uint32_t>();
            uint32_t ec = r.pod<uint32_t>();
            bool eo = r.pod<bool>();
            float es = r.pod<float>();
            float epx = r.pod<float>();
            float epy = r.pod<float>();
            std::string lang = r.str();
            std::string cn = r.str();
            std::string cc = r.str();
            if (r.ok && alliances.count(aid)) {
                AllianceData &al = alliances[aid];
                al.tag = std::move(tag);
                if (!fl.empty()) al.flag_layout = std::move(fl);
                al.flag_c1 = c1;
                al.flag_c2 = c2;
                al.flag_c3 = c3;
                al.flag_emblem_color = ec;
                al.flag_emblem_outline = eo;
                al.flag_emblem_scale = std::clamp(es, 0.50f, 1.60f);
                al.flag_emblem_pos_x = std::clamp(epx, 0.18f, 0.82f);
                al.flag_emblem_pos_y = std::clamp(epy, 0.22f, 0.78f);
                if (!lang.empty()) al.official_language = std::move(lang);
                al.currency_name = std::move(cn);
                al.currency_code = std::move(cc);
            }
        }

        uint32_t l2_n = r.pod<uint32_t>();
        if (!r.check_count(l2_n, 8192u)) return false;
        for (uint32_t i = 0; i < l2_n && r.ok; ++i) {
            int32_t lid = r.pod<int32_t>();
            uint8_t am = r.pod<uint8_t>();
            if (r.ok && lasso_orders.count(lid)) {
                lasso_orders[lid].attack_mode = std::min<uint8_t>(am, 3u);
            }
        }

        uint32_t end2 = r.pod<uint32_t>();
        if (!r.ok || end2 != 0x32545845u || r.pos != ext2_end) {
            r.ok = false;
            return false;
        }
        flag_atlas_version++;
    }

    // Optional PWSV v13+ EXT3 block (absent in v3..v12 saves -> safe deterministic defaults filled on load!)
    world_hour = 0u;
    weather_step_seq = 0u;
    weather_fronts.clear();
    active_reparations.clear();
    next_reparation_id = 1;
    if (r.peek_u32(peek_m) && peek_m == 0x45585433u) {
        (void)r.pod<uint32_t>();
        const uint32_t ext3_len = r.pod<uint32_t>();
        if (!r.ok || r.pos + static_cast<size_t>(ext3_len) > size) { r.ok = false; return false; }
        const size_t ext3_end = r.pos + static_cast<size_t>(ext3_len);
        const uint32_t ext3_ver = r.pod<uint32_t>();
        if (!r.ok || ext3_ver != 1u) { r.ok = false; return false; }

        world_hour = static_cast<uint8_t>(r.pod<uint8_t>() % 24u);
        weather_step_seq = r.pod<uint32_t>();
        weather_rng_state = r.pod<uint64_t>();
        uint32_t f_n = r.pod<uint32_t>();
        if (!r.check_count(f_n, 256u)) return false;
        weather_fronts.resize(f_n);
        for (uint32_t i = 0; i < f_n && r.ok; ++i) {
            WeatherFront &wf = weather_fronts[i];
            wf.x = r.pod<float>();
            wf.y = r.pod<float>();
            wf.vx = r.pod<float>();
            wf.vy = r.pod<float>();
            wf.radius_x = r.pod<float>();
            wf.radius_y = r.pod<float>();
            wf.intensity = r.pod<float>();
            wf.moisture_add = r.pod<float>();
            wf.ttl_steps = r.pod<int16_t>();
            wf.kind = r.pod<uint8_t>();
        }
        uint32_t wc_n = r.pod<uint32_t>();
        if (!r.ok || wc_n != static_cast<uint32_t>(WEATHER_CELLS)) { r.ok = false; return false; }
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].weather_type = std::min<uint8_t>(r.pod<uint8_t>(), 7u);
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].cloud_q = r.pod<uint8_t>();
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].precip_q = r.pod<uint8_t>();
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].temp_c = r.pod<int8_t>();
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].wind_x_q = r.pod<int8_t>();
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].wind_y_q = r.pod<int8_t>();
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].snow_q = r.pod<uint8_t>();
        for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) weather_cells[static_cast<size_t>(i)].mud_q = r.pod<uint8_t>();

        uint32_t wg_n = r.pod<uint32_t>();
        if (!r.check_count(wg_n, 2048u)) return false;
        for (uint32_t i = 0; i < wg_n && r.ok; ++i) {
            int32_t wid = r.pod<int32_t>();
            uint8_t gt = r.pod<uint8_t>();
            uint8_t gs = r.pod<uint8_t>();
            int32_t atk = r.pod<int32_t>();
            int32_t def = r.pod<int32_t>();
            int32_t ben = r.pod<int32_t>();
            float prog = r.pod<float>();
            int32_t req = r.pod<int32_t>();
            bool held = r.pod<bool>();
            std::vector<int32_t> rids = r.i32_vec();
            auto wit = active_wars.find(wid);
            if (r.ok && wit != active_wars.end()) {
                WarGoalData &g = wit->second.goal_data;
                g.type = static_cast<WarGoalType>(std::min<uint8_t>(gt, 4u));
                g.status = static_cast<WarGoalStatus>(std::min<uint8_t>(gs, 2u));
                g.attacker_id = atk;
                g.defender_id = def;
                g.beneficiary_id = ben;
                g.war_goal_progress = std::isfinite(prog) ? std::clamp(prog, -40.0f, 60.0f) : 0.0f;
                g.required_warscore = std::clamp(req, 10, 100);
                g.goal_held_by_attacker = held;
                g.target_region_ids = std::move(rids);
            }
        }

        next_reparation_id = std::max<int32_t>(1, r.pod<int32_t>());
        uint32_t rp_n = r.pod<uint32_t>();
        if (!r.check_count(rp_n, 2048u)) return false;
        active_reparations.reserve(rp_n);
        for (uint32_t i = 0; i < rp_n && r.ok; ++i) {
            ActiveReparationPact rp;
            rp.id = r.pod<int32_t>();
            rp.payer_id = r.pod<int32_t>();
            rp.receiver_id = r.pod<int32_t>();
            rp.monthly_cents = r.pod<int64_t>();
            rp.months_left = r.pod<int32_t>();
            rp.next_pay_day = r.pod<int32_t>();
            if (r.ok && rp.months_left > 0 && rp.monthly_cents > 0) {
                active_reparations.push_back(rp);
            }
        }

        uint32_t end3 = r.pod<uint32_t>();
        if (!r.ok || end3 != 0x33545845u || r.pos != ext3_end) {
            r.ok = false;
            return false;
        }
        weather_visual_version++;
    }
    resolve_formables_for_loaded_world();
    sync_all_legacy_from_eco();
    pos = r.pos;
    return r.ok;
}

// ============================================================================
// UNIFIED EXACT ALLY TRANSFER / AID / LOAN / BARTER SYSTEM (SP + ENET MP)
// ============================================================================

Dictionary PixelWarSim::preview_transfer_offer(int32_t sender_id, const Dictionary &offer_dict) const {
    Dictionary out;
    out["valid"] = false;
    out["error_ru"] = String::utf8("Некорректные параметры передачи.");
    const int32_t recip_id = static_cast<int32_t>(offer_dict.get("recipient_id", 0));
    const CountryData *cs = get_country_ptr(sender_id);
    const CountryData *cr = get_country_ptr(recip_id);
    const CountryEcoProfile *es = get_eco_ptr(sender_id);
    const CountryEcoProfile *er = get_eco_ptr(recip_id);
    if (!cs || !cr || !es || !er || !cs->alive || !cr->alive || sender_id == recip_id) {
        out["error_ru"] = String::utf8("Выберите действующее государство-получатель.");
        return out;
    }
    if (are_at_war(sender_id, recip_id)) {
        out["error_ru"] = String::utf8("Передача невозможна: страны находятся в состоянии войны.");
        return out;
    }

    const int32_t kind_i = std::clamp(static_cast<int32_t>(offer_dict.get("kind", 0)), 0, 2);
    const int32_t mode_i = std::clamp(static_cast<int32_t>(offer_dict.get("mode", 0)), 0, 2);
    const uint16_t comm_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(offer_dict.get("commodity_id", 120)), 0, static_cast<int32_t>(COMMODITY_COUNT - 1)));
    const int64_t comm_qty = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("commodity_qty", 0)));
    const String eq_str = offer_dict.get("equip_unit_type", String(""));
    const std::string eq_type = eq_str.utf8().get_data();
    const int32_t eq_cnt = std::clamp(static_cast<int32_t>(offer_dict.get("equip_count", 0)), 0, 10);
    const int64_t money_c = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("money_cents", 0)));
    const bool is_daily = static_cast<bool>(offer_dict.get("is_daily", false));
    const int32_t dur_days = std::clamp(static_cast<int32_t>(offer_dict.get("duration_days", 30)), 7, 365);
    const uint16_t b_comm_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(offer_dict.get("barter_commodity_id", 0)), 0, static_cast<int32_t>(COMMODITY_COUNT - 1)));
    const int64_t b_qty = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("barter_qty", 0)));
    const int64_t b_money = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("barter_money_cents", 0)));

    int64_t sender_have = 0;
    int64_t sender_send = 0;
    int64_t est_val_cents = 0;
    std::string unit_lbl = "ед.";

    if (kind_i == 0) { // RESOURCE
        if (comm_id == 0 || comm_id >= COMMODITY_COUNT || comm_qty <= 0) {
            out["error_ru"] = String::utf8("Укажите ресурс и объём больше нуля.");
            return out;
        }
        sender_have = es->stock[comm_id];
        sender_send = comm_qty;
        if (sender_send > sender_have) {
            out["error_ru"] = String::utf8("Объём превышает ваш доступный запас на складе.");
            return out;
        }
        int64_t sp = std::max<int64_t>(50LL, world_market.spot_price_cents[comm_id]);
        est_val_cents = safe_mul_div_i64(sender_send, sp, QTY_SCALE);
        if (is_daily) est_val_cents = safe_mul_div_i64(est_val_cents, dur_days, 1LL);
    } else if (kind_i == 1) { // ARMS (ARMS_CRATE or concrete equipment unit batch)
        if (eq_type.empty()) {
            uint16_t ak = static_cast<uint16_t>(CommodityId::ARMS_CRATE);
            sender_have = es->stock[ak];
            sender_send = comm_qty;
            if (sender_send <= 0 || sender_send > sender_have) {
                out["error_ru"] = String::utf8("Недостаточно вооружений (ВПК) на складе.");
                return out;
            }
            int64_t sp = std::max<int64_t>(100LL, world_market.spot_price_cents[ak]);
            est_val_cents = safe_mul_div_i64(sender_send, sp, QTY_SCALE);
        } else {
            auto uit = unit_index.find(eq_type);
            if (uit == unit_index.end() || eq_cnt <= 0) {
                out["error_ru"] = String::utf8("Выберите тип техники и количество партий (1-10).");
                return out;
            }
            const UnitTypeDef &def = unit_catalog[uit->second];
            int64_t need_m = safe_mul_div_i64(std::max<int64_t>(0, double_to_cents(def.cost_treasury)), eq_cnt, 1LL);
            int64_t need_st = safe_mul_div_i64(std::max<int64_t>(0, double_to_qty(def.cost_steel)), eq_cnt, 1LL);
            int64_t need_fu = safe_mul_div_i64(std::max<int64_t>(0, double_to_qty(def.cost_oil)), eq_cnt, 1LL);
            int64_t need_tu = safe_mul_div_i64(std::max<int64_t>(0, double_to_qty(def.cost_tungsten)), eq_cnt, 1LL);
            if (es->treasury_cents < need_m ||
                es->stock[static_cast<size_t>(CommodityId::STEEL)] < need_st ||
                es->stock[static_cast<size_t>(CommodityId::FUEL)] < need_fu ||
                es->stock[static_cast<size_t>(CommodityId::TUNGSTEN)] < need_tu) {
                out["error_ru"] = String::utf8("Недостаточно казны, стали, топлива или вольфрама для этой партии техники.");
                return out;
            }
            bool has_city = false;
            for (const RegionData *rp : regions_dense) {
                if (rp->owner_id == recip_id && (def.domain != 2 || rp->is_coastal)) { has_city = true; break; }
            }
            if (!has_city) {
                out["error_ru"] = String::utf8("У получателя нет подходящего города/порта для приёма этой техники.");
                return out;
            }
            sender_have = es->treasury_cents;
            sender_send = need_m;
            est_val_cents = need_m + safe_mul_div_i64(need_st, std::max<int64_t>(50LL, world_market.spot_price_cents[static_cast<size_t>(CommodityId::STEEL)]), QTY_SCALE);
            unit_lbl = "див.";
        }
    } else { // MONEY
        sender_have = es->treasury_cents;
        sender_send = money_c;
        if (sender_send <= 0 || sender_send > sender_have) {
            out["error_ru"] = String::utf8("Сумма превышает доступную казну.");
            return out;
        }
        est_val_cents = sender_send;
        unit_lbl = "у.е.";
    }

    if (mode_i == 2) { // BARTER validation
        if (b_money <= 0 && (b_comm_id == 0 || b_qty <= 0)) {
            out["error_ru"] = String::utf8("Для бартера укажите встречный ресурс или доплату.");
            return out;
        }
        if (b_comm_id > 0 && b_qty > 0 && er->stock[b_comm_id] < b_qty) {
            out["error_ru"] = String::utf8("У партнёра недостаточно встречного ресурса на складе.");
            return out;
        }
        if (b_money > 0 && er->treasury_cents < b_money) {
            out["error_ru"] = String::utf8("У партнёра недостаточно средств в казне для встречной доплаты.");
            return out;
        }
    }

    // Route & ETA preview
    std::vector<int32_t> tr_cids;
    std::vector<Vector2> tr_wps;
    bool has_land = find_overland_transit_path(sender_id, recip_id, tr_cids, tr_wps);
    std::string route_ru = has_land
        ? (tr_cids.empty() ? "Прямая граница / ж/д магистраль" : ("Сухопутный транзит (" + std::to_string(tr_cids.size()) + " стран)"))
        : "Морской конвой / воздушный мост";
    int32_t eta_days = (kind_i == 1 && !eq_type.empty()) ? 4 : (has_land ? (tr_cids.empty() ? 1 : 2) : 3);
    if (is_daily) eta_days = dur_days;

    double rel_delta = (mode_i == 0) ? std::clamp(3.0 + static_cast<double>(est_val_cents) / 8000.0, 3.0, 22.0)
                     : ((mode_i == 1) ? 4.0 : 2.5);

    out["valid"] = true;
    out["error_ru"] = String("");
    out["sender_have"] = sender_have;
    out["sender_send"] = sender_send;
    out["sender_after"] = std::max<int64_t>(0, sender_have - sender_send);
    out["recipient_gain"] = (kind_i == 1 && !eq_type.empty()) ? static_cast<int64_t>(eq_cnt) : sender_send;
    out["estimated_value_cents"] = est_val_cents;
    out["route_ru"] = String::utf8(route_ru.c_str());
    out["eta_days"] = eta_days;
    out["relation_delta"] = std::round(rel_delta * 10.0) / 10.0;
    out["unit_label"] = String::utf8(unit_lbl.c_str());
    return out;
}

Dictionary PixelWarSim::cmd_send_transfer_offer(int32_t sender_id, const Dictionary &offer_dict) {
    Dictionary out;
    out["ok"] = false;
    out["offer_id"] = 0;
    out["pending_confirm"] = false;
    Dictionary prev = preview_transfer_offer(sender_id, offer_dict);
    if (!static_cast<bool>(prev.get("valid", false))) {
        out["message"] = prev.get("error_ru", String::utf8("Передача отклонена."));
        return out;
    }

    const int32_t recip_id = static_cast<int32_t>(offer_dict.get("recipient_id", 0));
    TransferOffer tf;
    tf.id = next_transfer_offer_id++;
    tf.sender_id = sender_id;
    tf.recipient_id = recip_id;
    tf.linked_aid_req_id = static_cast<int32_t>(offer_dict.get("aid_req_id", 0));
    tf.kind = static_cast<TransferKind>(std::clamp(static_cast<int32_t>(offer_dict.get("kind", 0)), 0, 2));
    tf.mode = static_cast<TransferMode>(std::clamp(static_cast<int32_t>(offer_dict.get("mode", 0)), 0, 2));
    tf.commodity_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(offer_dict.get("commodity_id", 120)), 0, static_cast<int32_t>(COMMODITY_COUNT - 1)));
    if (tf.kind == TransferKind::ARMS && String(offer_dict.get("equip_unit_type", String(""))).is_empty()) {
        tf.commodity_id = static_cast<uint16_t>(CommodityId::ARMS_CRATE);
    }
    tf.commodity_qty = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("commodity_qty", 0)));
    tf.equip_unit_type = String(offer_dict.get("equip_unit_type", String(""))).utf8().get_data();
    tf.equip_count = std::clamp(static_cast<int32_t>(offer_dict.get("equip_count", 0)), 0, 10);
    tf.money_cents = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("money_cents", 0)));
    tf.is_daily = static_cast<bool>(offer_dict.get("is_daily", false));
    tf.duration_days = std::clamp(static_cast<int32_t>(offer_dict.get("duration_days", 30)), 7, 365);
    tf.loan_term_days = std::clamp(static_cast<int32_t>(offer_dict.get("loan_term_days", 90)), 30, 730);
    tf.loan_rate_bps = std::clamp(static_cast<int32_t>(offer_dict.get("loan_rate_bps", 0)), 0, 1500);
    tf.loan_grace_days = std::clamp(static_cast<int32_t>(offer_dict.get("loan_grace_days", 15)), 0, 90);
    tf.barter_commodity_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(offer_dict.get("barter_commodity_id", 0)), 0, static_cast<int32_t>(COMMODITY_COUNT - 1)));
    tf.barter_qty = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("barter_qty", 0)));
    tf.barter_money_cents = std::max<int64_t>(0, static_cast<int64_t>(offer_dict.get("barter_money_cents", 0)));
    tf.created_day = total_sim_days;
    tf.expires_day = total_sim_days + 15;
    tf.status = TransferStatus::PENDING;
    tf.note_ru = String(offer_dict.get("note_ru", String(""))).utf8().get_data();

    const int32_t oid = tf.id;
    transfer_offers.push_back(std::move(tf));
    geo_net_version++;
    geo_net_dirty = true;

    const bool defer_reply = static_cast<bool>(offer_dict.get("defer_reply", false));
    const bool recip_human = is_human_controlled(recip_id);
    if (recip_human || defer_reply) {
        const CountryData *cs = get_country_ptr(sender_id);
        const CountryData *cr = get_country_ptr(recip_id);
        if (cs && cr) {
            push_event("diplomacy",
                       cs->name + " направила предложение передачи/помощи государству " + cr->name,
                       cr->cap_x, cr->cap_y, sender_id, recip_id);
        }
        out["ok"] = true;
        out["offer_id"] = oid;
        out["pending_confirm"] = true;
        out["message"] = String::utf8("Предложение передачи отправлено — ожидается подтверждение получателя.");
        return out;
    }

    // AI recipient evaluates honestly immediately
    const TransferOffer &stored = transfer_offers.back();
    bool ai_accept = false;
    double rel = get_relations_internal(recip_id, sender_id);
    if (stored.mode == TransferMode::GIFT) {
        ai_accept = (rel > -60.0);
    } else if (stored.mode == TransferMode::LOAN) {
        ai_accept = (stored.loan_rate_bps <= 1200) && (rel >= -20.0 || are_allies(sender_id, recip_id));
    } else { // BARTER: fair value check
        int64_t give_val = static_cast<int64_t>(prev.get("estimated_value_cents", 0));
        int64_t want_val = stored.barter_money_cents;
        if (stored.barter_commodity_id > 0 && stored.barter_qty > 0) {
            int64_t bp = std::max<int64_t>(50LL, world_market.spot_price_cents[stored.barter_commodity_id]);
            want_val = safe_add_i64(want_val, safe_mul_div_i64(stored.barter_qty, bp, QTY_SCALE));
        }
        ai_accept = (want_val <= 0) || (give_val * 100LL >= want_val * 78LL);
    }
    Dictionary rres = cmd_respond_transfer_offer(recip_id, oid, ai_accept, -1, -1);
    rres["offer_id"] = oid;
    return rres;
}

Dictionary PixelWarSim::cmd_respond_transfer_offer(int32_t responder_id, int32_t offer_id, bool accept,
                                                   int64_t override_qty, int64_t override_money_cents) {
    Dictionary out;
    out["ok"] = false;
    out["loan_id"] = 0;
    out["contract_id"] = 0;
    TransferOffer *tfp = nullptr;
    for (auto &t : transfer_offers) {
        if (t.id == offer_id && t.status == TransferStatus::PENDING) {
            tfp = &t;
            break;
        }
    }
    if (!tfp) {
        out["message"] = String::utf8("Предложение передачи не найдено или уже завершено.");
        return out;
    }
    TransferOffer &tf = *tfp;
    if (tf.recipient_id != responder_id) {
        out["message"] = String::utf8("Только получатель может ответить на это предложение.");
        return out;
    }
    CountryData *cs = get_country_ptr(tf.sender_id);
    CountryData *cr = get_country_ptr(tf.recipient_id);
    CountryEcoProfile *es = get_eco_ptr(tf.sender_id);
    CountryEcoProfile *er = get_eco_ptr(tf.recipient_id);
    if (!cs || !cr || !es || !er || !cs->alive || !cr->alive || are_at_war(tf.sender_id, tf.recipient_id)) {
        tf.status = TransferStatus::REJECTED;
        out["message"] = String::utf8("Передача отменена: стороны недоступны или в состоянии войны.");
        return out;
    }

    if (!accept) {
        tf.status = TransferStatus::REJECTED;
        geo_net_version++;
        geo_net_dirty = true;
        out["ok"] = true;
        out["accepted"] = false;
        out["message"] = String::utf8((cr->name + " отклонила предложение передачи.").c_str());
        return out;
    }

    // Optional recipient volume adjustment (capped strictly to <= original offer & sender's live stock!)
    if (override_qty > 0 && (tf.kind == TransferKind::RESOURCE || (tf.kind == TransferKind::ARMS && tf.equip_unit_type.empty()))) {
        tf.commodity_qty = std::min(tf.commodity_qty, override_qty);
    }
    if (override_money_cents > 0 && tf.kind == TransferKind::MONEY) {
        tf.money_cents = std::min(tf.money_cents, override_money_cents);
    }

    int64_t principal_cents = 0;
    std::string summary;

    // 1. Validate & check barter counter-offer first so execution is 100% atomic (zero partial leaks!)
    if (tf.mode == TransferMode::BARTER) {
        if (tf.barter_commodity_id > 0 && tf.barter_qty > 0 && er->stock[tf.barter_commodity_id] < tf.barter_qty) {
            out["message"] = String::utf8("У получателя недостаточно ресурса для завершения бартера.");
            return out;
        }
        if (tf.barter_money_cents > 0 && er->treasury_cents < tf.barter_money_cents) {
            out["message"] = String::utf8("У получателя недостаточно казны для завершения обмена.");
            return out;
        }
    }

    // 2. Execute sender -> recipient leg with strict double-entry conservation!
    if (tf.kind == TransferKind::RESOURCE) {
        uint16_t k = tf.commodity_id;
        if (k == 0 || k >= COMMODITY_COUNT || tf.commodity_qty <= 0 || es->stock[k] < tf.commodity_qty) {
            out["message"] = String::utf8("У отправителя недостаточно ресурса на складе.");
            return out;
        }
        if (tf.is_daily && tf.mode != TransferMode::LOAN) {
            // Create active daily TradeContract (0 price for gift, barter_comm for barter)
            TradeContract tc;
            tc.id = next_trade_contract_id++;
            tc.seller_id = tf.sender_id;
            tc.buyer_id = tf.recipient_id;
            tc.kind = (tf.mode == TransferMode::BARTER) ? TradeDealKind::BARTER : TradeDealKind::BUY_SELL;
            tc.commodity_id = k;
            tc.qty_per_day = tf.commodity_qty;
            tc.barter_commodity_id = (tf.mode == TransferMode::BARTER) ? tf.barter_commodity_id : 0;
            tc.barter_qty = (tf.mode == TransferMode::BARTER) ? tf.barter_qty : 0;
            tc.unit_price_cents = 0; // Free ally supply or pure barter
            tc.days_remaining = tf.duration_days;
            tc.pay_mode = TradePayMode::ON_DELIVERY;
            tc.clearing_network_id = es->clearing_network_id;
            tc.route_mode = 1;
            find_overland_transit_path(tf.sender_id, tf.recipient_id, tc.transit_countries, tc.corridor_waypoints);
            tc.active = true;
            out["contract_id"] = tc.id;
            trade_contracts.push_back(std::move(tc));
        }
        // Deliver immediate first shipment cleanly (zero leak!)
        if (!ledger_transfer_commodity(tf.sender_id, tf.recipient_id, k, tf.commodity_qty)) {
            out["message"] = String::utf8("Ошибка перевода ресурса.");
            return out;
        }
        es->daily_aid_comm_net[k] = safe_sub_i64(es->daily_aid_comm_net[k], tf.commodity_qty);
        er->daily_aid_comm_net[k] = safe_add_i64(er->daily_aid_comm_net[k], tf.commodity_qty);
        int64_t sp = std::max<int64_t>(50LL, world_market.spot_price_cents[k]);
        principal_cents = safe_mul_div_i64(tf.commodity_qty, sp, QTY_SCALE);
        summary = std::string(get_commodity_catalog()[k].name_ru) + " (" + std::to_string(tf.commodity_qty / QTY_SCALE) + " ед.)";
    } else if (tf.kind == TransferKind::ARMS) {
        if (tf.equip_unit_type.empty()) {
            uint16_t ak = static_cast<uint16_t>(CommodityId::ARMS_CRATE);
            if (tf.commodity_qty <= 0 || es->stock[ak] < tf.commodity_qty) {
                out["message"] = String::utf8("У отправителя недостаточно вооружений (ВПК).");
                return out;
            }
            if (!ledger_transfer_commodity(tf.sender_id, tf.recipient_id, ak, tf.commodity_qty)) {
                out["message"] = String::utf8("Ошибка передачи вооружений.");
                return out;
            }
            es->daily_aid_comm_net[ak] = safe_sub_i64(es->daily_aid_comm_net[ak], tf.commodity_qty);
            er->daily_aid_comm_net[ak] = safe_add_i64(er->daily_aid_comm_net[ak], tf.commodity_qty);
            int64_t sp = std::max<int64_t>(100LL, world_market.spot_price_cents[ak]);
            principal_cents = safe_mul_div_i64(tf.commodity_qty, sp, QTY_SCALE);
            summary = "Вооружения (ВПК) " + std::to_string(tf.commodity_qty / QTY_SCALE) + " ед.";
        } else {
            auto uit = unit_index.find(tf.equip_unit_type);
            if (uit == unit_index.end() || tf.equip_count <= 0) {
                out["message"] = String::utf8("Некорректный тип техники.");
                return out;
            }
            const UnitTypeDef &def = unit_catalog[uit->second];
            int64_t need_m = safe_mul_div_i64(std::max<int64_t>(0, double_to_cents(def.cost_treasury)), tf.equip_count, 1LL);
            int64_t need_st = safe_mul_div_i64(std::max<int64_t>(0, double_to_qty(def.cost_steel)), tf.equip_count, 1LL);
            int64_t need_fu = safe_mul_div_i64(std::max<int64_t>(0, double_to_qty(def.cost_oil)), tf.equip_count, 1LL);
            int64_t need_tu = safe_mul_div_i64(std::max<int64_t>(0, double_to_qty(def.cost_tungsten)), tf.equip_count, 1LL);
            if (es->treasury_cents < need_m ||
                es->stock[static_cast<size_t>(CommodityId::STEEL)] < need_st ||
                es->stock[static_cast<size_t>(CommodityId::FUEL)] < need_fu ||
                es->stock[static_cast<size_t>(CommodityId::TUNGSTEN)] < need_tu) {
                out["message"] = String::utf8("У отправителя недостаточно средств/ресурсов для поставки техники.");
                return out;
            }
            const RegionData *rear = nullptr;
            for (const RegionData *rp : regions_dense) {
                if (rp->owner_id != tf.recipient_id) continue;
                if (def.domain == 2 && !rp->is_coastal) continue;
                rear = rp;
                if (rp->is_capital) break;
            }
            if (!rear) {
                out["message"] = String::utf8("У получателя нет подходящего города для развёртывания техники.");
                return out;
            }
            ledger_consume_money(tf.sender_id, need_m);
            if (need_st > 0) ledger_consume_commodity(tf.sender_id, static_cast<uint16_t>(CommodityId::STEEL), need_st);
            if (need_fu > 0) ledger_consume_commodity(tf.sender_id, static_cast<uint16_t>(CommodityId::FUEL), need_fu);
            if (need_tu > 0) ledger_consume_commodity(tf.sender_id, static_cast<uint16_t>(CommodityId::TUNGSTEN), need_tu);
            for (int32_t qi = 0; qi < tf.equip_count; ++qi) {
                UnitProductionOrder ord;
                ord.id = next_unit_prod_id++;
                ord.country_id = tf.recipient_id;
                ord.region_id = rear->id;
                ord.unit_type = def.id;
                ord.days_left = std::max(2, def.build_days);
                ord.total_days = ord.days_left;
                unit_production_queue.push_back(std::move(ord));
            }
            cr->lend_lease_received_count += tf.equip_count;
            principal_cents = need_m + safe_mul_div_i64(need_st, std::max<int64_t>(50LL, world_market.spot_price_cents[static_cast<size_t>(CommodityId::STEEL)]), QTY_SCALE);
            summary = def.name + " x" + std::to_string(tf.equip_count) + " (в г. " + rear->city_name + ")";
        }
    } else { // MONEY
        if (tf.money_cents <= 0 || es->treasury_cents < tf.money_cents) {
            out["message"] = String::utf8("У отправителя недостаточно средств в казне.");
            return out;
        }
        if (!ledger_transfer_money(tf.sender_id, tf.recipient_id, tf.money_cents)) {
            out["message"] = String::utf8("Ошибка перевода средств.");
            return out;
        }
        principal_cents = tf.money_cents;
        summary = std::to_string(tf.money_cents / 100LL) + " у.е.";
    }

    // 3. Execute mode-specific counterpart (LoanContract or Barter reverse leg)
    if (tf.mode == TransferMode::LOAN && principal_cents > 0) {
        LoanContract ln;
        ln.id = next_loan_id++;
        ln.lender_id = tf.sender_id;
        ln.borrower_id = tf.recipient_id;
        ln.proposer_id = tf.sender_id;
        ln.is_domestic = false;
        ln.is_lend_lease = (tf.kind == TransferKind::ARMS);
        ln.principal_cents = principal_cents;
        ln.remaining_principal_cents = principal_cents;
        ln.rate_bps = tf.loan_rate_bps;
        ln.term_days = tf.loan_term_days;
        ln.days_remaining = tf.loan_term_days;
        ln.grace_days_left = tf.loan_grace_days;
        ln.clearing_network_id = es->clearing_network_id;
        ln.status = LoanStatus::ACTIVE;
        ln.created_day = total_sim_days;
        out["loan_id"] = ln.id;
        loan_contracts.push_back(ln);
        summary += " [кредит " + std::to_string(tf.loan_rate_bps / 100) + "%, " + std::to_string(tf.loan_term_days) + " дн.]";
    } else if (tf.mode == TransferMode::BARTER) {
        if (tf.barter_commodity_id > 0 && tf.barter_qty > 0) {
            ledger_transfer_commodity(tf.recipient_id, tf.sender_id, tf.barter_commodity_id, tf.barter_qty);
            er->daily_aid_comm_net[tf.barter_commodity_id] = safe_sub_i64(er->daily_aid_comm_net[tf.barter_commodity_id], tf.barter_qty);
            es->daily_aid_comm_net[tf.barter_commodity_id] = safe_add_i64(es->daily_aid_comm_net[tf.barter_commodity_id], tf.barter_qty);
            summary += " <-> " + std::string(get_commodity_catalog()[tf.barter_commodity_id].name_ru) +
                       " (" + std::to_string(tf.barter_qty / QTY_SCALE) + " ед.)";
        }
        if (tf.barter_money_cents > 0) {
            ledger_transfer_money(tf.recipient_id, tf.sender_id, tf.barter_money_cents);
            summary += " <-> " + std::to_string(tf.barter_money_cents / 100LL) + " у.е.";
        }
    }

    // 4. Mark linked AidRequest fulfilled if applicable
    if (tf.linked_aid_req_id > 0) {
        for (auto &ar : aid_requests) {
            if (ar.id == tf.linked_aid_req_id && ar.status == AidStatus::OPEN) {
                ar.status = AidStatus::ACCEPTED_FULL;
                break;
            }
        }
    }

    tf.status = TransferStatus::ACCEPTED;
    sync_country_legacy_from_eco(tf.sender_id);
    sync_country_legacy_from_eco(tf.recipient_id);
    DiploActionType dat = (tf.mode == TransferMode::LOAN) ? DiploActionType::LOAN_GRANTED
                        : ((tf.mode == TransferMode::BARTER) ? DiploActionType::TRADE_DEAL_FAVORABLE
                                                             : DiploActionType::RESOURCE_SUPPLY_GIFT);
    record_diplomatic_action(tf.sender_id, tf.recipient_id, dat, 115, DCTX_DEFENSIVE);
    push_event("diplomacy",
               "Передача выполнена: " + cs->name + " -> " + cr->name + " (" + summary + ")",
               cr->cap_x, cr->cap_y, tf.sender_id, tf.recipient_id);
    geo_net_version++;
    geo_net_dirty = true;

    out["ok"] = true;
    out["accepted"] = true;
    out["message"] = String::utf8(("Передача выполнена: " + summary + ".").c_str());
    return out;
}

Dictionary PixelWarSim::get_transfer_offers_snapshot(int32_t country_id) const {
    Dictionary out;
    Array incoming, outgoing;
    const auto &cat = get_commodity_catalog();
    for (const auto &tf : transfer_offers) {
        if (tf.status != TransferStatus::PENDING) continue;
        if (tf.sender_id != country_id && tf.recipient_id != country_id) continue;
        Dictionary d;
        d["id"] = tf.id;
        d["sender_id"] = tf.sender_id;
        d["recipient_id"] = tf.recipient_id;
        const CountryData *cs = get_country_ptr(tf.sender_id);
        const CountryData *cr = get_country_ptr(tf.recipient_id);
        d["sender_name"] = String::utf8(cs ? cs->name.c_str() : "?");
        d["recipient_name"] = String::utf8(cr ? cr->name.c_str() : "?");
        d["kind"] = static_cast<int32_t>(tf.kind);
        d["mode"] = static_cast<int32_t>(tf.mode);
        d["commodity_id"] = static_cast<int32_t>(tf.commodity_id);
        d["commodity_name"] = (tf.commodity_id > 0 && tf.commodity_id < COMMODITY_COUNT) ? String::utf8(cat[tf.commodity_id].name_ru) : String("");
        d["commodity_qty"] = tf.commodity_qty;
        d["equip_unit_type"] = String::utf8(tf.equip_unit_type.c_str());
        std::string eq_ru = tf.equip_unit_type;
        if (!tf.equip_unit_type.empty() && unit_index.count(tf.equip_unit_type)) {
            eq_ru = unit_catalog[unit_index.at(tf.equip_unit_type)].name;
        }
        d["equip_unit_name"] = String::utf8(eq_ru.c_str());
        d["equip_count"] = tf.equip_count;
        d["money_cents"] = tf.money_cents;
        d["is_daily"] = tf.is_daily;
        d["duration_days"] = tf.duration_days;
        d["loan_term_days"] = tf.loan_term_days;
        d["loan_rate_bps"] = tf.loan_rate_bps;
        d["loan_grace_days"] = tf.loan_grace_days;
        d["barter_commodity_id"] = static_cast<int32_t>(tf.barter_commodity_id);
        d["barter_commodity_name"] = (tf.barter_commodity_id > 0 && tf.barter_commodity_id < COMMODITY_COUNT) ? String::utf8(cat[tf.barter_commodity_id].name_ru) : String("");
        d["barter_qty"] = tf.barter_qty;
        d["barter_money_cents"] = tf.barter_money_cents;
        d["expires_in"] = std::max(0, tf.expires_day - total_sim_days);
        if (tf.recipient_id == country_id) incoming.append(d);
        else outgoing.append(d);
    }
    out["incoming"] = incoming;
    out["outgoing"] = outgoing;
    return out;
}

void PixelWarSim::serialize_geo_network_delta(std::vector<uint8_t> &out_buf) {
    GeoBinW w{out_buf};
    // Only send compact geo payload when state actually changed (or once per day) -> zero frame spam!
    bool send_full = geo_net_dirty || (sim_tick % 12ULL == 0ULL);
    w.pod(send_full);
    if (!send_full) return;
    geo_net_dirty = false;
    serialize_geo_economy_v10(out_buf);
}

void PixelWarSim::apply_geo_network_delta(const uint8_t *data, size_t size, size_t &pos) {
    if (pos + 1 > size) return;
    GeoBinR r{data, size, pos, true};
    bool has_geo = r.pod<bool>();
    if (!r.ok || !has_geo) return;
    deserialize_geo_economy_v10(data, size, pos);
}

} // namespace godot
