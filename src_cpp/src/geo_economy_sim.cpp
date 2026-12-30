#include "world_sim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>

namespace godot {

namespace {

inline bool is_valid_comm(uint16_t id) {
    return id >= 1 && id < COMMODITY_COUNT;
}

inline bool is_tradable_comm(uint16_t id) {
    if (!is_valid_comm(id)) return false;
    return get_commodity_catalog()[id].market_tier != MarketTier::LAB_ONLY;
}

bool is_iso_in(const std::string &iso, std::initializer_list<const char *> list) {
    for (const char *s : list) {
        if (iso == s) return true;
    }
    return false;
}

} // namespace

// ============================================================================
// FLAT ACCESSORS & STRICT DOUBLE-ENTRY LEDGER PRIMITIVES
// ============================================================================

CountryEcoProfile *PixelWarSim::get_eco_ptr(int32_t cid) {
    if (cid <= 0 || static_cast<size_t>(cid) >= country_eco.size()) return nullptr;
    CountryEcoProfile &e = country_eco[static_cast<size_t>(cid)];
    return e.active ? &e : nullptr;
}

const CountryEcoProfile *PixelWarSim::get_eco_ptr(int32_t cid) const {
    if (cid <= 0 || static_cast<size_t>(cid) >= country_eco.size()) return nullptr;
    const CountryEcoProfile &e = country_eco[static_cast<size_t>(cid)];
    return e.active ? &e : nullptr;
}

void PixelWarSim::ensure_eco_capacity(size_t sz) {
    if (country_eco.size() < sz) {
        country_eco.resize(sz);
    }
}

void PixelWarSim::sync_country_legacy_from_eco(int32_t cid) {
    CountryData *cp = get_country_ptr(cid);
    const CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!cp || !ep) return;
    cp->treasury = cents_to_double(ep->treasury_cents);
    cp->daily_income = cents_to_double(ep->daily_net_cents);
    cp->res_oil = qty_to_double(ep->stock[static_cast<size_t>(CommodityId::FUEL)]);
    cp->res_steel = qty_to_double(ep->stock[static_cast<size_t>(CommodityId::STEEL)]);
    cp->res_tungsten = qty_to_double(ep->stock[static_cast<size_t>(CommodityId::TUNGSTEN)]);
    cp->res_uranium = qty_to_double(ep->stock[static_cast<size_t>(CommodityId::URANIUM)]);
    cp->res_food = qty_to_double(ep->stock[static_cast<size_t>(CommodityId::FOOD)]);
}

void PixelWarSim::sync_all_legacy_from_eco() {
    for (CountryData *cp : countries_dense) {
        if (cp) sync_country_legacy_from_eco(cp->id);
    }
}

void PixelWarSim::sync_eco_from_country_legacy_delta(int32_t cid) {
    CountryData *cp = get_country_ptr(cid);
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!cp || !ep) return;

    int64_t want_tr = std::max<int64_t>(0, double_to_cents(cp->treasury));
    int64_t d_tr = safe_sub_i64(want_tr, ep->treasury_cents);
    if (d_tr > 0) ledger_add_money(cid, d_tr);
    else if (d_tr < 0) ledger_consume_money(cid, -d_tr);

    auto sync_c = [&](CommodityId id, double val) {
        uint16_t k = static_cast<uint16_t>(id);
        int64_t want_q = std::max<int64_t>(0, double_to_qty(val));
        int64_t dq = safe_sub_i64(want_q, ep->stock[k]);
        if (dq > 0) ledger_add_commodity(cid, k, dq);
        else if (dq < 0) ledger_consume_commodity(cid, k, -dq);
    };
    sync_c(CommodityId::FUEL, cp->res_oil);
    sync_c(CommodityId::STEEL, cp->res_steel);
    sync_c(CommodityId::TUNGSTEN, cp->res_tungsten);
    sync_c(CommodityId::URANIUM, cp->res_uranium);
    sync_c(CommodityId::FOOD, cp->res_food);
}

bool PixelWarSim::ledger_add_money(int32_t cid, int64_t cents) {
    if (cents <= 0) return cents == 0;
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!ep) return false;
    int64_t next_v = safe_add_i64(ep->treasury_cents, cents);
    if (next_v == MAX_SAFE_I64 && ep->treasury_cents > MAX_SAFE_I64 - cents) {
        ledger_audit.money_overflow_events++;
        return false;
    }
    ep->treasury_cents = next_v;
    ledger_audit.total_money_created_cents = safe_add_i64(ledger_audit.total_money_created_cents, cents);
    if (CountryData *cp = get_country_ptr(cid)) cp->treasury = cents_to_double(ep->treasury_cents);
    return true;
}

bool PixelWarSim::ledger_consume_money(int32_t cid, int64_t cents) {
    if (cents <= 0) return cents == 0;
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!ep) return false;
    if (ep->treasury_cents < cents) {
        ledger_audit.negative_clamp_events++;
        return false;
    }
    ep->treasury_cents -= cents;
    ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, cents);
    if (CountryData *cp = get_country_ptr(cid)) cp->treasury = cents_to_double(ep->treasury_cents);
    return true;
}

bool PixelWarSim::ledger_transfer_money(int32_t from_cid, int32_t to_cid, int64_t cents) {
    if (cents <= 0) return cents == 0;
    if (from_cid == to_cid) return true;
    CountryEcoProfile *ef = get_eco_ptr(from_cid);
    CountryEcoProfile *et = get_eco_ptr(to_cid);
    if (!ef || !et) return false;
    if (ef->treasury_cents < cents) return false;
    int64_t next_to = safe_add_i64(et->treasury_cents, cents);
    if (next_to == MAX_SAFE_I64 && et->treasury_cents > MAX_SAFE_I64 - cents) {
        ledger_audit.money_overflow_events++;
        return false;
    }
    ef->treasury_cents -= cents;
    et->treasury_cents = next_to;
    if (CountryData *cf = get_country_ptr(from_cid)) cf->treasury = cents_to_double(ef->treasury_cents);
    if (CountryData *ct = get_country_ptr(to_cid)) ct->treasury = cents_to_double(et->treasury_cents);
    return true;
}

bool PixelWarSim::ledger_add_commodity(int32_t cid, uint16_t comm_id, int64_t qty) {
    if (qty <= 0 || !is_valid_comm(comm_id)) return qty == 0;
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!ep) return false;
    int64_t cap = std::max<int64_t>(QTY_SCALE * 1000LL, ep->storage_cap);
    int64_t room = std::max<int64_t>(0, cap - ep->stock[comm_id]);
    int64_t actual = std::min(qty, room);
    if (actual <= 0) return true;
    ep->stock[comm_id] = safe_add_i64(ep->stock[comm_id], actual);
    ledger_audit.total_comm_created[comm_id] = safe_add_i64(ledger_audit.total_comm_created[comm_id], actual);
    sync_country_legacy_from_eco(cid);
    return true;
}

bool PixelWarSim::ledger_consume_commodity(int32_t cid, uint16_t comm_id, int64_t qty) {
    if (qty <= 0 || !is_valid_comm(comm_id)) return qty == 0;
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!ep) return false;
    if (ep->stock[comm_id] < qty) return false;
    ep->stock[comm_id] -= qty;
    ledger_audit.total_comm_destroyed[comm_id] = safe_add_i64(ledger_audit.total_comm_destroyed[comm_id], qty);
    sync_country_legacy_from_eco(cid);
    return true;
}

bool PixelWarSim::ledger_transfer_commodity(int32_t from_cid, int32_t to_cid, uint16_t comm_id, int64_t qty) {
    if (qty <= 0 || !is_valid_comm(comm_id)) return qty == 0;
    if (from_cid == to_cid) return true;
    CountryEcoProfile *ef = get_eco_ptr(from_cid);
    CountryEcoProfile *et = get_eco_ptr(to_cid);
    if (!ef || !et) return false;
    if (ef->stock[comm_id] < qty) return false;
    int64_t next_to = safe_add_i64(et->stock[comm_id], qty);
    if (next_to == MAX_SAFE_I64 && et->stock[comm_id] > MAX_SAFE_I64 - qty) return false;
    ef->stock[comm_id] -= qty;
    et->stock[comm_id] = next_to;
    sync_country_legacy_from_eco(from_cid);
    sync_country_legacy_from_eco(to_cid);
    return true;
}

void PixelWarSim::merge_annexed_country_economy(int32_t winner_id, int32_t loser_id, bool full_transfer) {
    if (winner_id == loser_id) return;
    CountryEcoProfile *ew = get_eco_ptr(winner_id);
    CountryEcoProfile *el = get_eco_ptr(loser_id);
    if (!ew || !el) return;

    int64_t take_cash = full_transfer ? el->treasury_cents : (el->treasury_cents / 2);
    int64_t burn_cash = el->treasury_cents - take_cash;
    if (take_cash > 0) ledger_transfer_money(loser_id, winner_id, take_cash);
    if (burn_cash > 0) ledger_consume_money(loser_id, burn_cash);

    for (uint16_t k = 1; k < COMMODITY_COUNT; ++k) {
        int64_t st = el->stock[k];
        if (st <= 0) continue;
        int64_t take_q = full_transfer ? st : (st / 2);
        int64_t burn_q = st - take_q;
        if (take_q > 0) ledger_transfer_commodity(loser_id, winner_id, k, take_q);
        if (burn_q > 0) ledger_consume_commodity(loser_id, k, burn_q);
    }

    // Transfer domestic credit pool cleanly (or absorb half in war annexation)
    if (el->domestic_credit_pool_cents > 0) {
        int64_t take_pool = full_transfer ? el->domestic_credit_pool_cents : (el->domestic_credit_pool_cents / 2);
        int64_t burn_pool = el->domestic_credit_pool_cents - take_pool;
        el->domestic_credit_pool_cents = 0;
        ew->domestic_credit_pool_cents = safe_add_i64(ew->domestic_credit_pool_cents, take_pool);
        if (burn_pool > 0) {
            ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, burn_pool);
        }
    }

    // Cancel active contracts belonging to annexed country and refund escrow/cargo cleanly
    for (auto &tc : trade_contracts) {
        if (!tc.active) continue;
        if (tc.seller_id == loser_id || tc.buyer_id == loser_id) {
            if (tc.prepaid_escrow_cents > 0) {
                int32_t refund_to = (tc.buyer_id == loser_id) ? winner_id : tc.buyer_id;
                if (CountryEcoProfile *er = get_eco_ptr(refund_to)) {
                    er->treasury_cents = safe_add_i64(er->treasury_cents, tc.prepaid_escrow_cents);
                    sync_country_legacy_from_eco(refund_to);
                } else {
                    ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, tc.prepaid_escrow_cents);
                }
                tc.prepaid_escrow_cents = 0;
            }
            if (tc.cargo_in_transit_qty > 0 && is_valid_comm(tc.commodity_id)) {
                int32_t return_to = (tc.seller_id == loser_id) ? winner_id : tc.seller_id;
                if (CountryEcoProfile *er = get_eco_ptr(return_to)) {
                    er->stock[tc.commodity_id] = safe_add_i64(er->stock[tc.commodity_id], tc.cargo_in_transit_qty);
                    sync_country_legacy_from_eco(return_to);
                } else {
                    ledger_audit.total_comm_destroyed[tc.commodity_id] = safe_add_i64(ledger_audit.total_comm_destroyed[tc.commodity_id], tc.cargo_in_transit_qty);
                }
                tc.cargo_in_transit_qty = 0;
            }
            tc.active = false;
        }
    }
    // Re-assign foreign deposits owned by loser to winner (conserves 100% of gold/cash)
    for (auto &d : foreign_deposits) {
        if (d.owner_id == loser_id) d.owner_id = winner_id;
    }
    sync_country_legacy_from_eco(winner_id);
    sync_country_legacy_from_eco(loser_id);
    geo_net_dirty = true;
}

void PixelWarSim::init_eco_for_custom_country(int32_t cid) {
    CountryData *cp = get_country_ptr(cid);
    if (!cp) return;
    ensure_eco_capacity(static_cast<size_t>(cid) + 1);
    CountryEcoProfile &e = country_eco[static_cast<size_t>(cid)];
    e = CountryEcoProfile{};
    e.country_id = cid;
    e.active = true;
    int64_t tr_c = std::max<int64_t>(0, double_to_cents(cp->treasury));
    int64_t pool_c = std::max<int64_t>(15000LL, double_to_cents(std::max(10.0, cp->gdp_billions) * 1.8));
    e.treasury_cents = tr_c;
    e.domestic_credit_pool_cents = pool_c;
    e.storage_cap = QTY_SCALE * 30000LL;
    ledger_audit.total_money_created_cents = safe_add_i64(ledger_audit.total_money_created_cents, safe_add_i64(tr_c, pool_c));

    auto seed_c = [&](CommodityId id, double val) {
        uint16_t k = static_cast<uint16_t>(id);
        int64_t q = std::max<int64_t>(0, double_to_qty(val));
        e.stock[k] = q;
        ledger_audit.total_comm_created[k] = safe_add_i64(ledger_audit.total_comm_created[k], q);
    };
    seed_c(CommodityId::FUEL, cp->res_oil);
    seed_c(CommodityId::STEEL, cp->res_steel);
    seed_c(CommodityId::TUNGSTEN, cp->res_tungsten);
    seed_c(CommodityId::URANIUM, cp->res_uranium);
    seed_c(CommodityId::FOOD, cp->res_food);
    seed_c(CommodityId::IRON, 200.0);
    seed_c(CommodityId::COAL_CARBON, 200.0);
    seed_c(CommodityId::COPPER, 100.0);
    seed_c(CommodityId::ALUMINUM, 120.0);
    seed_c(CommodityId::SILICON, 80.0);
    seed_c(CommodityId::GOLD, 35.0);
    seed_c(CommodityId::TECH, 40.0);
    seed_c(CommodityId::GOODS, 200.0);
    seed_c(CommodityId::ARMS_CRATE, 60.0);
    e.deposit_richness[static_cast<size_t>(CommodityId::IRON)] = 500;
    e.deposit_richness[static_cast<size_t>(CommodityId::COAL_CARBON)] = 500;
    e.deposit_richness[static_cast<size_t>(CommodityId::COPPER)] = 350;
    e.deposit_richness[static_cast<size_t>(CommodityId::ALUMINUM)] = 350;
    e.deposit_richness[static_cast<size_t>(CommodityId::SILICON)] = 300;
    e.deposit_richness[static_cast<size_t>(CommodityId::GOLD)] = 250;
    sync_country_legacy_from_eco(cid);
    geo_net_dirty = true;
}

int64_t PixelWarSim::get_country_gold_foreign(int32_t cid) const {
    int64_t total = 0;
    for (const auto &d : foreign_deposits) {
        if (d.owner_id == cid && d.is_gold && d.amount > 0) total = safe_add_i64(total, d.amount);
    }
    return total;
}

int64_t PixelWarSim::get_country_gold_frozen(int32_t cid) const {
    int64_t total = 0;
    for (const auto &f : frozen_assets) {
        if (f.owner_id == cid && f.asset_kind == FrozenAssetKind::GOLD &&
            f.status != FrozenAssetStatus::CONFISCATED && f.status != FrozenAssetStatus::UNFROZEN) {
            total = safe_add_i64(total, f.principal_amount);
        }
    }
    return total;
}

int64_t PixelWarSim::get_country_gold_in_funds(int32_t cid) const {
    int64_t total = 0;
    for (const auto &fn : economic_funds) {
        if (fn.owner_id == cid && fn.alliance_id == 0 && fn.gold_qty > 0) {
            total = safe_add_i64(total, fn.gold_qty);
        }
    }
    return total;
}

int64_t PixelWarSim::get_country_cash_foreign(int32_t cid) const {
    int64_t total = 0;
    for (const auto &d : foreign_deposits) {
        if (d.owner_id == cid && !d.is_gold && d.amount > 0) total = safe_add_i64(total, d.amount);
    }
    return total;
}

int64_t PixelWarSim::get_country_cash_frozen(int32_t cid) const {
    int64_t total = 0;
    for (const auto &f : frozen_assets) {
        if (f.owner_id == cid && f.asset_kind != FrozenAssetKind::GOLD &&
            f.status != FrozenAssetStatus::CONFISCATED && f.status != FrozenAssetStatus::UNFROZEN) {
            total = safe_add_i64(total, safe_add_i64(f.principal_amount, f.accrued_yield_cents));
        }
    }
    return total;
}

// ============================================================================
// REAL-WORLD GEOGRAPHIC SEEDING & SOFT MIGRATION FOR .pwsave v3..v9
// ============================================================================

void PixelWarSim::init_geo_economy_for_world(bool is_migration) {
    const auto &catalog = get_commodity_catalog();
    const size_t csz = std::max<size_t>(1, country_by_id.size());

    ledger_audit.reset();
    trade_offers.clear();
    trade_contracts.clear();
    customs_unions.clear();
    loan_contracts.clear();
    foreign_deposits.clear();
    frozen_assets.clear();
    economic_funds.clear();
    sanction_packages.clear();
    diplo_action_ledger.clear();
    relation_modifiers.clear();
    aid_requests.clear();
    security_guarantees.clear();
    active_ultimatums.clear();
    ultimatum_cooldown_until_day.clear();
    fear_memory_bonus.clear();

    next_trade_offer_id = 1;
    next_trade_contract_id = 1;
    next_customs_union_id = 1;
    next_loan_id = 1;
    next_deposit_id = 1;
    next_frozen_id = 1;
    next_fund_id = 1;
    next_fund_prop_id = 1;
    next_sanction_id = 1;
    next_aid_req_id = 1;
    next_ultimatum_id = 1;
    next_action_seq_id = 1;

    // Initialize world market prices from catalog base prices
    for (uint16_t k = 1; k < COMMODITY_COUNT; ++k) {
        world_market.spot_price_cents[k] = catalog[k].base_price_cents;
        world_market.prev_price_cents[k] = catalog[k].base_price_cents;
        world_market.global_supply[k] = 0;
        world_market.global_demand[k] = 0;
        world_market.global_traded_vol[k] = 0;
        world_market.global_reserves[k] = 0;
    }

    country_eco.assign(csz, CountryEcoProfile{});

    // Identify key financial hubs for initial foreign reserve diversification
    int32_t hub_usa = 0, hub_che = 0, hub_deu = 0, hub_gbr = 0, hub_chn = 0;
    for (const CountryData *cp : countries_dense) {
        if (!cp) continue;
        if (cp->iso_code == "USA") hub_usa = cp->id;
        else if (cp->iso_code == "CHE") hub_che = cp->id;
        else if (cp->iso_code == "DEU") hub_deu = cp->id;
        else if (cp->iso_code == "GBR") hub_gbr = cp->id;
        else if (cp->iso_code == "CHN") hub_chn = cp->id;
    }

    for (CountryData *cp : countries_dense) {
        if (!cp) continue;
        const CountryData &c = *cp;
        if (c.id <= 0 || static_cast<size_t>(c.id) >= country_eco.size()) continue;

        CountryEcoProfile &e = country_eco[static_cast<size_t>(c.id)];
        e = CountryEcoProfile{};
        e.country_id = c.id;
        e.active = true;

        const double gdp = std::max(1.0, c.gdp_billions);
        const std::string &iso = c.iso_code;
        const std::string &cont = c.continent;

        // Preserve exact existing treasury (crucial for v3..v9 migration & backward compat!)
        e.treasury_cents = std::max<int64_t>(0, double_to_cents(c.treasury));
        // Finite domestic credit pool scales realistically with GDP & stability
        e.domestic_credit_pool_cents = std::max<int64_t>(
            15000LL, double_to_cents(gdp * 1.85 * (0.65 + c.stability / 200.0)));
        e.storage_cap = std::max<int64_t>(
            QTY_SCALE * 25000LL,
            static_cast<int64_t>(std::llround((20000.0 + gdp * 14.0 + (static_cast<double>(c.total_population) / 1000000.0) * 45.0) * static_cast<double>(QTY_SCALE))));

        // Financial hub status, trust, credit rating & clearing network
        e.is_financial_hub = is_iso_in(iso, {"USA", "GBR", "DEU", "FRA", "CHE", "CHN", "JPN", "SGP", "ARE", "RUS", "NLD", "LUX", "BEL"});
        if (iso == "CHE") {
            e.financial_trust = 940;
            e.credit_rating = 950;
            e.global_trust = 860;
        } else if (is_iso_in(iso, {"USA", "DEU", "GBR", "FRA", "JPN", "SGP", "NLD", "CAN", "AUS", "NOR", "SWE"})) {
            e.financial_trust = 860;
            e.credit_rating = 880;
            e.global_trust = 780;
        } else if (is_iso_in(iso, {"CHN", "ARE", "SAU", "KOR", "IND", "BRA"})) {
            e.financial_trust = 740;
            e.credit_rating = 790;
            e.global_trust = 730;
        } else if (iso == "RUS") {
            e.financial_trust = 710;
            e.credit_rating = 760;
            e.global_trust = 710;
        } else {
            e.financial_trust = std::clamp(520 + static_cast<int32_t>(std::sqrt(gdp) * 5.0), 450, 780);
            e.credit_rating = std::clamp(560 + static_cast<int32_t>(std::sqrt(gdp) * 5.5 + (c.stability - 50.0) * 2.0), 380, 860);
            e.global_trust = 700;
        }
        e.clearing_network_id = 1; // Global clearing network by default
        e.inflation_bps = (gdp > 800.0) ? 240 : 340;
        e.domestic_rate_bps = std::clamp(e.inflation_bps + (1000 - e.credit_rating) / 2, 220, 2400);
        e.pipeline_level = (gdp >= 1000.0) ? 3 : ((gdp >= 200.0) ? 2 : 1);

        // Seed realistic regional geology (1..118 elements, strictly ZERO for LAB_ONLY & Pu!)
        const uint32_t seed_h = static_cast<uint32_t>(c.id * 2654435761u) ^ 0x9E3779B9u;
        for (uint16_t k = 1; k <= ELEMENT_MAX_Z; ++k) {
            if (catalog[k].market_tier == MarketTier::LAB_ONLY) {
                e.deposit_richness[k] = 0; // LAB_ONLY NEVER spawns in mines!
                continue;
            }
            if (k == static_cast<uint16_t>(CommodityId::PLUTONIUM)) {
                e.deposit_richness[k] = 0; // Bred ONLY in nuclear reactors!
                continue;
            }
            uint32_t h = (seed_h ^ (static_cast<uint32_t>(k) * 2246822519u));
            h = (h ^ (h >> 13)) * 3266489917u;
            int32_t base_r = static_cast<int32_t>(h % 140u);
            if (catalog[k].market_tier == MarketTier::INDUSTRIAL) {
                base_r = 120 + static_cast<int32_t>(h % 260u);
            } else if (catalog[k].market_tier == MarketTier::SPECIALTY) {
                base_r = ((h % 100u) < 42u) ? (60 + static_cast<int32_t>((h >> 8) % 240u)) : 0;
            } else { // STRATEGIC natural elements
                base_r = 90 + static_cast<int32_t>(h % 220u);
            }
            // Larger area -> better geological diversity
            double area_m = std::clamp(std::sqrt(static_cast<double>(std::max<uint32_t>(1, c.area_px)) / 1800.0), 0.55, 1.85);
            e.deposit_richness[k] = std::clamp(static_cast<int32_t>(std::lround(base_r * area_m)), 0, 1000);
        }

        auto boost = [&](CommodityId id, int32_t val) {
            uint16_t k = static_cast<uint16_t>(id);
            e.deposit_richness[k] = std::max(e.deposit_richness[k], std::clamp(val, 0, 1000));
        };
        // Composite extraction richness (COAL_CARBON, FUEL, FOOD, RARE_EARTH_MIX)
        e.deposit_richness[static_cast<size_t>(CommodityId::COAL_CARBON)] = std::clamp(180 + static_cast<int32_t>(seed_h % 280u), 120, 650);
        e.deposit_richness[static_cast<size_t>(CommodityId::FUEL)]        = std::clamp(160 + static_cast<int32_t>((seed_h >> 3) % 300u), 80, 650);
        e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)]        = std::clamp(560 + static_cast<int32_t>((seed_h >> 5) % 200u), 520, 760);
        e.deposit_richness[static_cast<size_t>(CommodityId::RARE_EARTH_MIX)] = ((seed_h % 10u) < 4u) ? (120 + static_cast<int32_t>(seed_h % 200u)) : 35;

        // Real-world geographic geology overrides
        if (iso == "RUS") {
            boost(CommodityId::FUEL, 960); boost(CommodityId::COAL_CARBON, 880);
            boost(CommodityId::PALLADIUM, 980); boost(CommodityId::NICKEL, 920);
            boost(CommodityId::PLATINUM, 840); boost(CommodityId::GOLD, 890);
            boost(CommodityId::TITANIUM, 900); boost(CommodityId::IRON, 900);
            boost(CommodityId::URANIUM, 850); boost(CommodityId::ALUMINUM, 860);
            boost(CommodityId::COPPER, 780); boost(CommodityId::TUNGSTEN, 760);
            boost(CommodityId::FOOD, 910); boost(CommodityId::RARE_EARTH_MIX, 620);
            boost(CommodityId::Cr, 700); boost(CommodityId::Ag, 780); boost(CommodityId::Si, 720);
        } else if (iso == "CHN") {
            boost(CommodityId::RARE_EARTH_MIX, 980); boost(CommodityId::TUNGSTEN, 960);
            boost(CommodityId::ALUMINUM, 920); boost(CommodityId::COAL_CARBON, 950);
            boost(CommodityId::SILICON, 960); boost(CommodityId::IRON, 860);
            boost(CommodityId::LITHIUM, 820); boost(CommodityId::GOLD, 840);
            boost(CommodityId::Nd, 960); boost(CommodityId::Dy, 960); boost(CommodityId::Ga, 940); boost(CommodityId::Ge, 920);
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 760; boost(CommodityId::COPPER, 740);
        } else if (iso == "USA") {
            boost(CommodityId::FUEL, 920); boost(CommodityId::COAL_CARBON, 840);
            boost(CommodityId::SILICON, 880); boost(CommodityId::GOLD, 820);
            boost(CommodityId::COPPER, 800); boost(CommodityId::ALUMINUM, 760);
            boost(CommodityId::IRON, 780); boost(CommodityId::LITHIUM, 680);
            boost(CommodityId::RARE_EARTH_MIX, 580); boost(CommodityId::FOOD, 940);
            boost(CommodityId::URANIUM, 640); boost(CommodityId::TITANIUM, 620);
        } else if (is_iso_in(iso, {"SAU", "ARE", "QAT", "KWT", "IRQ", "IRN", "OMN", "VEN", "NOR", "KAZ", "AZE"})) {
            boost(CommodityId::FUEL, 940);
            if (iso == "KAZ") { boost(CommodityId::URANIUM, 960); boost(CommodityId::CHROMIUM, 900); boost(CommodityId::COPPER, 780); boost(CommodityId::FOOD, 870); }
        } else if (iso == "AUS") {
            boost(CommodityId::IRON, 960); boost(CommodityId::LITHIUM, 950);
            boost(CommodityId::URANIUM, 900); boost(CommodityId::GOLD, 880);
            boost(CommodityId::COAL_CARBON, 900); boost(CommodityId::ALUMINUM, 880);
            boost(CommodityId::TITANIUM, 860); boost(CommodityId::RARE_EARTH_MIX, 760);
            boost(CommodityId::FOOD, 910);
        } else if (is_iso_in(iso, {"CHL", "PER", "ARG", "BOL", "BRA"})) {
            boost(CommodityId::COPPER, 940); boost(CommodityId::LITHIUM, 920);
            boost(CommodityId::SILVER, 860); boost(CommodityId::IRON, 880);
            boost(CommodityId::FOOD, (iso == "BRA" || iso == "ARG") ? 920 : 800);
            if (iso == "BRA") { boost(CommodityId::Nb, 960); boost(CommodityId::ALUMINUM, 840); boost(CommodityId::GOLD, 760); }
        } else if (is_iso_in(iso, {"ZAF", "COD", "ZWE", "NAM"})) {
            boost(CommodityId::PLATINUM, 960); boost(CommodityId::PALLADIUM, 900);
            boost(CommodityId::CHROMIUM, 940); boost(CommodityId::GOLD, 860);
            boost(CommodityId::COBALT, 960); boost(CommodityId::URANIUM, 780);
        } else if (is_iso_in(iso, {"CAN", "UKR", "IND", "IDN", "DEU", "FRA", "GBR", "JPN", "KOR", "TUR"})) {
            if (iso == "CAN") { boost(CommodityId::URANIUM, 920); boost(CommodityId::NICKEL, 860); boost(CommodityId::FUEL, 840); boost(CommodityId::GOLD, 820); boost(CommodityId::K, 920); boost(CommodityId::FOOD, 920); }
            if (iso == "UKR") { boost(CommodityId::IRON, 860); boost(CommodityId::TITANIUM, 820); boost(CommodityId::FOOD, 940); boost(CommodityId::COAL_CARBON, 760); boost(CommodityId::Ne, 880); }
            if (iso == "IDN") { boost(CommodityId::NICKEL, 960); boost(CommodityId::Sn, 880); boost(CommodityId::COAL_CARBON, 860); boost(CommodityId::GOLD, 780); boost(CommodityId::FOOD, 780); }
            if (iso == "IND") { boost(CommodityId::IRON, 860); boost(CommodityId::COAL_CARBON, 860); e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 780; boost(CommodityId::ALUMINUM, 800); boost(CommodityId::Th, 900); }
            if (iso == "FRA") { boost(CommodityId::FOOD, 900); boost(CommodityId::COAL_CARBON, 620); boost(CommodityId::SILICON, 760); }
            else if (is_iso_in(iso, {"DEU", "GBR", "JPN", "KOR"})) {
                boost(CommodityId::COAL_CARBON, 620); boost(CommodityId::SILICON, 760);
            }
        } else if (cont == "africa") {
            boost(CommodityId::GOLD, 620); boost(CommodityId::COBALT, 540); boost(CommodityId::COPPER, 580);
        }

        // Realistic agricultural calibration: agrarian exporters vs arid/dense/sanctioned importers
        if (is_iso_in(iso, {"POL", "THA", "VNM", "NZL", "URY", "HUN", "ROU", "BGR", "PRY", "BLR"})) {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 880;
        } else if (is_iso_in(iso, {"DEU", "ESP", "ITA", "TUR", "MEX", "PAK", "IRN"})) {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 770;
        } else if (iso == "PRK") {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 280;
        } else if (iso == "EGY") {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 360;
        } else if (iso == "JPN") {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 430;
        } else if (iso == "KOR") {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 540;
        } else if (is_iso_in(iso, {"SAU", "ARE", "QAT", "KWT", "BHR", "OMN", "YEM", "LBY", "JOR"})) {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 260;
        } else if (is_iso_in(iso, {"ISR", "IRQ", "DZA", "LBN", "SGP", "HKG"})) {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = (iso == "SGP" || iso == "HKG") ? 180 : 350;
        } else if (is_iso_in(iso, {"BGD", "GBR", "NLD", "BEL", "CHE"})) {
            e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)] = 560;
        }

        // Seed starting physical stocks (syncing legacy res_* fields 1:1!)
        const double scale_gdp = std::clamp(std::sqrt(gdp / 120.0), 0.35, 6.0);
        const double pop_m_seed = static_cast<double>(std::max<int64_t>(0, c.total_population)) / 1000000.0;
        e.stock[static_cast<size_t>(CommodityId::FUEL)]           = std::max<int64_t>(QTY_SCALE * 60LL, double_to_qty(c.res_oil + static_cast<double>(e.deposit_richness[static_cast<size_t>(CommodityId::FUEL)]) * 0.35));
        e.stock[static_cast<size_t>(CommodityId::STEEL)]          = std::max<int64_t>(QTY_SCALE * 50LL, double_to_qty(c.res_steel));
        e.stock[static_cast<size_t>(CommodityId::TUNGSTEN)]       = std::max<int64_t>(QTY_SCALE * 10LL, double_to_qty(c.res_tungsten));
        e.stock[static_cast<size_t>(CommodityId::URANIUM)]        = std::max<int64_t>(0LL, double_to_qty(c.res_uranium));
        e.stock[static_cast<size_t>(CommodityId::FOOD)]           = is_migration
            ? std::max<int64_t>(QTY_SCALE * 80LL, double_to_qty(c.res_food))
            : std::max<int64_t>(QTY_SCALE * 160LL, double_to_qty(std::max(c.res_food, pop_m_seed * 18.0)));

        e.stock[static_cast<size_t>(CommodityId::IRON)]           = double_to_qty(140.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::IRON)] * 0.35);
        e.stock[static_cast<size_t>(CommodityId::COAL_CARBON)]    = double_to_qty(130.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::COAL_CARBON)] * 0.35);
        e.stock[static_cast<size_t>(CommodityId::ALUMINUM)]       = double_to_qty(90.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::ALUMINUM)] * 0.25);
        e.stock[static_cast<size_t>(CommodityId::COPPER)]         = double_to_qty(85.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::COPPER)] * 0.25);
        e.stock[static_cast<size_t>(CommodityId::SILICON)]        = double_to_qty(80.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::SILICON)] * 0.25);
        e.stock[static_cast<size_t>(CommodityId::TITANIUM)]       = double_to_qty(35.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::TITANIUM)] * 0.18);
        e.stock[static_cast<size_t>(CommodityId::TITANIUM_ALLOY)] = double_to_qty(28.0 * scale_gdp);
        e.stock[static_cast<size_t>(CommodityId::NICKEL)]         = double_to_qty(45.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::NICKEL)] * 0.16);
        e.stock[static_cast<size_t>(CommodityId::CHROMIUM)]       = double_to_qty(45.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::CHROMIUM)] * 0.16);
        e.stock[static_cast<size_t>(CommodityId::LITHIUM)]        = double_to_qty(30.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::LITHIUM)] * 0.15);
        e.stock[static_cast<size_t>(CommodityId::COBALT)]         = double_to_qty(25.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::COBALT)] * 0.12);
        e.stock[static_cast<size_t>(CommodityId::SILVER)]         = double_to_qty(30.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::SILVER)] * 0.14);
        e.stock[static_cast<size_t>(CommodityId::PLATINUM)]       = double_to_qty(12.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::PLATINUM)] * 0.08);
        e.stock[static_cast<size_t>(CommodityId::PALLADIUM)]      = double_to_qty(14.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::PALLADIUM)] * 0.09);
        e.stock[static_cast<size_t>(CommodityId::RARE_EARTH_MIX)] = double_to_qty(26.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::RARE_EARTH_MIX)] * 0.18);
        e.stock[static_cast<size_t>(CommodityId::TECH)]           = double_to_qty((is_iso_in(iso, {"USA","CHN","DEU","JPN","KOR","GBR","FRA","RUS","TWN","NLD"}) ? 90.0 : 32.0) * scale_gdp);
        e.stock[static_cast<size_t>(CommodityId::GOODS)]          = double_to_qty(120.0 * scale_gdp);
        e.stock[static_cast<size_t>(CommodityId::ARMS_CRATE)]     = double_to_qty(95.0 * scale_gdp);
        e.stock[static_cast<size_t>(CommodityId::PLUTONIUM)]      = (c.nukes_strategic > 0 || has_tech(c, "nuc_enrichment")) ? double_to_qty(18.0) : 0LL;

        // Unified physical GOLD reserves (home vault!)
        double gold_base = 24.0 * scale_gdp + e.deposit_richness[static_cast<size_t>(CommodityId::GOLD)] * 0.12;
        if (iso == "USA") gold_base = 420.0;
        else if (iso == "DEU" || iso == "RUS" || iso == "CHN" || iso == "FRA" || iso == "ITA" || iso == "CHE") gold_base = 240.0;
        else if (is_iso_in(iso, {"GBR", "JPN", "IND", "TUR", "NLD"})) gold_base = 150.0;
        e.stock[static_cast<size_t>(CommodityId::GOLD)] = double_to_qty(gold_base);

        // Seed modest stocks for natural INDUSTRIAL & SPECIALTY elements where present
        for (uint16_t k : get_active_market_commodity_ids()) {
            if (catalog[k].is_strategic_core) continue;
            if (e.deposit_richness[k] > 80) {
                e.stock[k] = double_to_qty(static_cast<double>(e.deposit_richness[k]) * 0.08 * std::min(2.5, scale_gdp));
            }
        }

        sync_country_legacy_from_eco(c.id);
    }

    // Seed realistic initial Sovereign Funds & Foreign Reserve Deposits for major economies
    // (Strictly moving from home cash/gold -> deposits/funds BEFORE recording initial ledger totals!)
    auto seed_foreign_dep = [&](int32_t owner, int32_t hub, bool is_gold, int64_t amt) {
        if (owner <= 0 || hub <= 0 || owner == hub || amt <= 0) return;
        CountryEcoProfile *eo = get_eco_ptr(owner);
        if (!eo) return;
        if (is_gold) {
            uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
            int64_t mv = std::min(amt, eo->stock[gk] / 3);
            if (mv <= 0) return;
            eo->stock[gk] -= mv;
            ForeignReserveDeposit d;
            d.id = next_deposit_id++;
            d.owner_id = owner;
            d.custodian_id = hub;
            d.is_gold = true;
            d.amount = mv;
            d.daily_withdraw_cap = std::max<int64_t>(QTY_SCALE * 5LL, mv / 6);
            foreign_deposits.push_back(d);
        } else {
            int64_t mv = std::min(amt, eo->treasury_cents / 4);
            if (mv <= 0) return;
            eo->treasury_cents -= mv;
            ForeignReserveDeposit d;
            d.id = next_deposit_id++;
            d.owner_id = owner;
            d.custodian_id = hub;
            d.is_gold = false;
            d.amount = mv;
            d.daily_withdraw_cap = std::max<int64_t>(5000LL, mv / 6);
            d.yield_rate_bps = 380;
            foreign_deposits.push_back(d);
            sync_country_legacy_from_eco(owner);
        }
    };

    if (!is_migration) {
        for (const CountryData *cp : countries_dense) {
            if (!cp || !cp->alive || cp->gdp_billions < 220.0) continue;
            CountryEcoProfile *ep = get_eco_ptr(cp->id);
            if (!ep) continue;
            // Create a Sovereign Reserve Fund for major economies (strictly transferring from treasury)
            int64_t fund_seed = std::min<int64_t>(ep->treasury_cents / 5, 45000LL);
            if (fund_seed >= 5000LL) {
                ep->treasury_cents -= fund_seed;
                EconomicFund f;
                f.id = next_fund_id++;
                f.name = "Суверенный фонд (" + cp->name + ")";
                f.kind = FundKind::SOVEREIGN_RESERVE;
                f.owner_id = cp->id;
                f.strategy = is_iso_in(cp->iso_code, {"RUS", "CHN", "CHE"}) ? FundStrategy::CONSERVATIVE_HOME_GOLD : FundStrategy::YIELD_FOREIGN_HUB;
                f.custodian_hub_id = (hub_che > 0 && cp->id != hub_che) ? hub_che : hub_usa;
                f.cash_cents = fund_seed;
                f.auto_contrib_bps = 800;
                f.members.push_back({cp->id, fund_seed, false});
                economic_funds.push_back(std::move(f));
                sync_country_legacy_from_eco(cp->id);
            }
            // Place realistic foreign reserve deposits in financial hubs (USA/DEU/CHE/GBR)
            int32_t hub1 = (cp->id != hub_deu && hub_deu > 0) ? hub_deu : hub_che;
            int32_t hub2 = (cp->id != hub_usa && hub_usa > 0) ? hub_usa : hub_gbr;
            if (hub1 > 0 && cp->id != hub1) {
                seed_foreign_dep(cp->id, hub1, false, ep->treasury_cents / 6);
                if (cp->gdp_billions >= 600.0) seed_foreign_dep(cp->id, hub1, true, ep->stock[static_cast<size_t>(CommodityId::GOLD)] / 5);
            }
            if (hub2 > 0 && cp->id != hub2 && cp->gdp_billions >= 400.0) {
                seed_foreign_dep(cp->id, hub2, false, ep->treasury_cents / 8);
            }
        }
        // Create global UN Recovery Fund
        EconomicFund unf;
        unf.id = next_fund_id++;
        unf.name = "Международный фонд восстановления ООН";
        unf.kind = FundKind::UN_RECOVERY;
        unf.owner_id = 0;
        unf.alliance_id = 0;
        unf.strategy = FundStrategy::CONSERVATIVE_HOME_GOLD;
        unf.cash_cents = 0;
        unf.auto_contrib_bps = 0;
        unf.voting_mode = 0;
        economic_funds.push_back(std::move(unf));
    }

    // Record exact initial ledger totals (baseline for zero-leak conservation verification!)
    int64_t init_m = 0;
    std::array<int64_t, COMMODITY_COUNT> init_c{};
    for (const auto &e : country_eco) {
        if (!e.active) continue;
        init_m = safe_add_i64(init_m, e.treasury_cents);
        init_m = safe_add_i64(init_m, e.domestic_credit_pool_cents);
        init_m = safe_add_i64(init_m, e.escrow_cash_cents);
        for (uint16_t k = 1; k < COMMODITY_COUNT; ++k) {
            init_c[k] = safe_add_i64(init_c[k], safe_add_i64(e.stock[k], e.escrow_comm[k]));
        }
    }
    for (const auto &d : foreign_deposits) {
        if (d.is_gold) init_c[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(init_c[static_cast<size_t>(CommodityId::GOLD)], d.amount);
        else init_m = safe_add_i64(init_m, d.amount);
    }
    for (const auto &fn : economic_funds) {
        init_m = safe_add_i64(init_m, fn.cash_cents);
        init_c[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(init_c[static_cast<size_t>(CommodityId::GOLD)], fn.gold_qty);
    }
    ledger_audit.initial_money_cents = init_m;
    ledger_audit.initial_comm = init_c;
    world_market.global_reserves = init_c;

    geo_economy_initialized = true;
    geo_net_version++;
    geo_net_dirty = true;
}

// ============================================================================
// SANCTIONS, CLEARING & OVERLAND TRANSIT HELPERS
// ============================================================================

bool PixelWarSim::has_sanction_flag(int32_t issuer_id, int32_t target_id, uint32_t flag) const {
    for (const auto &sp : sanction_packages) {
        if (!sp.active) continue;
        if (sp.issuer_id == issuer_id && sp.target_id == target_id && (sp.flags & flag) != 0u) {
            return true;
        }
    }
    return false;
}

bool PixelWarSim::is_commodity_embargoed(int32_t seller_id, int32_t buyer_id, uint16_t comm_id) const {
    if (!is_valid_comm(comm_id)) return true;
    if (are_at_war(seller_id, buyer_id)) return true;
    const CountryEcoProfile *es = get_eco_ptr(seller_id);
    if (es && es->export_ban[comm_id] != 0u) return true;

    const bool is_tech_group = (comm_id == static_cast<uint16_t>(CommodityId::TECH) ||
                                comm_id == static_cast<uint16_t>(CommodityId::SILICON) ||
                                comm_id == static_cast<uint16_t>(CommodityId::RARE_EARTH_MIX));
    const bool is_strat_group = (comm_id == static_cast<uint16_t>(CommodityId::TITANIUM) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::TITANIUM_ALLOY) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::PALLADIUM) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::PLATINUM) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::TUNGSTEN) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::URANIUM) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::PLUTONIUM) ||
                                 comm_id == static_cast<uint16_t>(CommodityId::ARMS_CRATE));
    const bool is_fuel = (comm_id == static_cast<uint16_t>(CommodityId::FUEL));

    for (const auto &sp : sanction_packages) {
        if (!sp.active) continue;
        if (sp.issuer_id == seller_id && sp.target_id == buyer_id) {
            if (is_tech_group && (sp.flags & SANC_EMBARGO_TECH)) return true;
            if (is_strat_group && (sp.flags & SANC_EMBARGO_STRATEGIC)) return true;
        }
        if (sp.issuer_id == buyer_id && sp.target_id == seller_id) {
            if (is_fuel && (sp.flags & SANC_FUEL_CAP)) return true;
        }
    }
    return false;
}

bool PixelWarSim::can_use_clearing(int32_t a_id, int32_t b_id, int32_t net_id) const {
    if (net_id <= 0) return false;
    const CountryEcoProfile *ea = get_eco_ptr(a_id);
    const CountryEcoProfile *eb = get_eco_ptr(b_id);
    if (!ea || !eb) return false;
    if (ea->clearing_network_id != net_id || eb->clearing_network_id != net_id) return false;
    if (has_sanction_flag(a_id, b_id, SANC_CLEARING_CUT) || has_sanction_flag(b_id, a_id, SANC_CLEARING_CUT)) {
        return false;
    }
    return true;
}

bool PixelWarSim::find_overland_transit_path(int32_t seller_id, int32_t buyer_id,
                                             std::vector<int32_t> &out_transit,
                                             std::vector<Vector2> &out_waypoints) const {
    out_transit.clear();
    out_waypoints.clear();
    if (seller_id <= 0 || buyer_id <= 0 || seller_id == buyer_id) return false;
    const CountryData *cs = get_country_ptr(seller_id);
    const CountryData *cb = get_country_ptr(buyer_id);
    if (!cs || !cb || !cs->alive || !cb->alive) return false;

    const size_t csz = std::max<size_t>(1, country_by_id.size());
    std::vector<int32_t> parent(csz, -1);
    std::vector<uint8_t> visited(csz, 0);
    std::queue<int32_t> q;
    q.push(seller_id);
    visited[static_cast<size_t>(seller_id)] = 1;

    bool found = false;
    while (!q.empty()) {
        int32_t cur = q.front();
        q.pop();
        if (cur == buyer_id) { found = true; break; }
        auto nit = country_neighbors.find(cur);
        if (nit == country_neighbors.end()) continue;
        for (int32_t nxt : nit->second) {
            if (nxt <= 0 || static_cast<size_t>(nxt) >= csz || visited[static_cast<size_t>(nxt)]) continue;
            const CountryData *ncp = get_country_ptr(nxt);
            if (!ncp || !ncp->alive) continue;
            if (nxt != buyer_id) {
                // Transit country must not be at war with seller or buyer, nor blocking transit!
                if (are_at_war(nxt, seller_id) || are_at_war(nxt, buyer_id)) continue;
                if (has_sanction_flag(nxt, seller_id, SANC_CLOSE_TRANSIT) || has_sanction_flag(nxt, buyer_id, SANC_CLOSE_TRANSIT)) continue;
                const CountryEcoProfile *ne = get_eco_ptr(nxt);
                if (ne && (ne->is_transit_closed_for(seller_id) || ne->is_transit_closed_for(buyer_id))) continue;
            }
            visited[static_cast<size_t>(nxt)] = 1;
            parent[static_cast<size_t>(nxt)] = cur;
            q.push(nxt);
        }
    }
    if (!found) return false;

    std::vector<int32_t> chain;
    for (int32_t x = buyer_id; x > 0; x = parent[static_cast<size_t>(x)]) {
        chain.push_back(x);
        if (x == seller_id) break;
    }
    std::reverse(chain.begin(), chain.end());
    for (size_t i = 0; i < chain.size(); ++i) {
        if (i > 0 && i + 1 < chain.size()) out_transit.push_back(chain[i]);
        if (const CountryData *cp = get_country_ptr(chain[i])) {
            out_waypoints.emplace_back(cp->cap_x, cp->cap_y);
        }
    }
    return out_waypoints.size() >= 2;
}

// ============================================================================
// RARE METAL / NO-SOFTLOCK UNIT PRODUCTION INPUT CHECK
// ============================================================================

bool PixelWarSim::try_acquire_unit_rare_inputs(int32_t cid, const std::string &unit_type,
                                               bool &out_surrogate, int64_t &out_extra_cost_cents) {
    out_surrogate = false;
    out_extra_cost_cents = 0;
    if (!geo_economy_initialized) return true;
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!ep) return true;

    // Basic infantry never hard-blocks on rare metals!
    if (unit_type == "infantry" || unit_type == "trade_ship") {
        // Consumes small ARMS_CRATE if available (soft bonus)
        uint16_t ak = static_cast<uint16_t>(CommodityId::ARMS_CRATE);
        if (unit_type == "infantry" && ep->stock[ak] >= QTY_SCALE * 3LL) {
            ledger_consume_commodity(cid, ak, QTY_SCALE * 3LL);
        }
        return true;
    }

    struct ReqItem { uint16_t comm; int64_t qty; };
    ReqItem reqs[4];
    int nreq = 0;
    auto add_req = [&](CommodityId id, double q) {
        if (nreq < 4 && q > 0.0) reqs[nreq++] = {static_cast<uint16_t>(id), double_to_qty(q)};
    };

    if (unit_type == "fighter" || unit_type == "bomber") {
        add_req(CommodityId::TITANIUM_ALLOY, unit_type == "bomber" ? 14.0 : 10.0);
        add_req(CommodityId::TECH, 10.0);
        add_req(CommodityId::PALLADIUM, 3.0);
        add_req(CommodityId::RARE_EARTH_MIX, 4.0);
    } else if (unit_type == "attack_heli" || unit_type == "transport_heli" || unit_type == "uav") {
        add_req(CommodityId::ALUMINUM, 12.0);
        add_req(CommodityId::TECH, 6.0);
        add_req(CommodityId::LITHIUM, unit_type == "uav" ? 6.0 : 3.0);
    } else if (unit_type == "submarine" || unit_type == "cruiser" || unit_type == "carrier") {
        add_req(CommodityId::TITANIUM_ALLOY, unit_type == "submarine" ? 16.0 : 10.0);
        add_req(CommodityId::TECH, 10.0);
        add_req(CommodityId::COPPER, 14.0);
    } else if (unit_type == "mlrs" || unit_type == "artillery") {
        add_req(CommodityId::TECH, unit_type == "mlrs" ? 7.0 : 3.0);
        add_req(CommodityId::RARE_EARTH_MIX, unit_type == "mlrs" ? 4.0 : 1.5);
        add_req(CommodityId::ARMS_CRATE, 8.0);
    } else if (unit_type == "mbt" || unit_type == "medium_tank" || unit_type == "ifv" || unit_type == "light_tank") {
        add_req(CommodityId::NICKEL, 5.0);
        add_req(CommodityId::CHROMIUM, 4.0);
        add_req(CommodityId::ARMS_CRATE, 6.0);
    } else if (unit_type == "destroyer" || unit_type == "transport_ship") {
        add_req(CommodityId::COPPER, 8.0);
        add_req(CommodityId::ALUMINUM, 8.0);
    }

    for (int i = 0; i < nreq; ++i) {
        uint16_t k = reqs[i].comm;
        int64_t need = reqs[i].qty;
        if (ep->stock[k] >= need) {
            ledger_consume_commodity(cid, k, need);
            ep->deficit_flags[k] = 0;
            continue;
        }
        int64_t missing = need - ep->stock[k];
        // Consume what we have on hand first only if we can fulfill via auto-import
        bool bought = false;
        if (ep->auto_import_deficit) {
            Dictionary res = cmd_spot_trade(cid, static_cast<int32_t>(k), missing, true);
            if (static_cast<bool>(res.get("ok", false)) && ep->stock[k] >= need) {
                ledger_consume_commodity(cid, k, need);
                ep->deficit_flags[k] = 1; // Auto-imported
                bought = true;
            }
        }
        if (!bought) {
            // Honest surrogate fallback (NO softlock, NO free lunch: higher price, slower assembly, lower stats!)
            if (ep->stock[k] > 0) ledger_consume_commodity(cid, k, ep->stock[k]);
            ep->deficit_flags[k] = 2; // Active deficit -> surrogate
            out_surrogate = true;
            int64_t sur_cost = safe_mul_div_i64(missing, world_market.spot_price_cents[k], QTY_SCALE * 3LL);
            out_extra_cost_cents = safe_add_i64(out_extra_cost_cents, sur_cost);
        }
    }
    return true;
}

// ============================================================================
// TIME-SLICED 12-PHASE DAILY ECONOMY ENGINE (ZERO DAILY p95 SPIKE!)
// ============================================================================

void PixelWarSim::step_economy_day_prepare() {
    total_sim_days++;
    step_construction_queue();
    step_unit_production_queue();
    step_military_bases_daily();
    step_international_orgs_daily();

    const size_t csz = std::max<size_t>(1, country_by_id.size());
    ensure_eco_capacity(csz);
    scratch_eco_acc.assign(csz, CountryEcoAcc{});
    scratch_mkt_supply.fill(0);
    scratch_mkt_demand.fill(0);
    scratch_mkt_reserves.fill(0);

    // Precompute per-country infantry wage multiplier ONCE (235 pow() calls instead of 1500+!)
    scratch_wage_m_by_cid.assign(csz, 1.0);
    for (const CountryData *cp : countries_dense) {
        if (!cp || cp->id <= 0 || static_cast<size_t>(cp->id) >= csz) continue;
        double gdp_p10m = std::max(1.0, cp->gdp_billions) /
                          std::max(0.25, static_cast<double>(std::max<int64_t>(1, cp->total_population)) / 10000000.0);
        scratch_wage_m_by_cid[static_cast<size_t>(cp->id)] = std::clamp(std::pow(gdp_p10m / 120.0, 0.28), 0.36, 1.15);
    }

    for (const UnitData &u : units.dense()) {
        if (u.country_id <= 0 || static_cast<size_t>(u.country_id) >= csz || u.hp <= 0.0f) continue;
        auto &a = scratch_eco_acc[static_cast<size_t>(u.country_id)];
        const CountryData *ucp = get_country_ptr(u.country_id);
        const bool at_war = ucp && !ucp->wars_with.empty();
        a.unit_cnt++;
        // Honest standing upkeep: peacetime readiness is cheaper than wartime deployment;
        // garrisoning in a MilitaryBase ALWAYS grants a clean -45% upkeep reduction (0.55x)!
        double field_up_m = at_war ? (u.in_combat ? 1.12 : 0.82) : 0.42;
        if (ucp && u.domain == 0 && !u.cached_is_armor) {
            field_up_m *= scratch_wage_m_by_cid[static_cast<size_t>(u.country_id)];
        }
        double base_up_m = (u.garrison_base_id > 0) ? (field_up_m * 0.55) : field_up_m;
        double base_oil_m = at_war ? 0.72 : 0.38; // Peacetime barracks vs wartime readiness
        if (u.garrison_base_id > 0) {
            base_oil_m = 0.22;
        } else if (u.in_combat || (u.domain == 1 && u.air_mission >= 1 && u.air_mission <= 3)) {
            base_oil_m = 2.20; // Heavy combat / active air sortie burn
        } else if (u.combat_state == static_cast<uint8_t>(UnitCombatState::MOVING) ||
                   u.combat_state == static_cast<uint8_t>(UnitCombatState::ADVANCING_IN_COMBAT) ||
                   (u.domain == 2 && u.naval_mission != static_cast<uint8_t>(NavalMission::IDLE))) {
            base_oil_m = 1.45; // March / naval cruise burn
        }
        if (at_war || u.in_combat || u.lasso_order_id > 0) {
            base_oil_m *= get_attack_mode_mods(get_unit_attack_mode(u)).upkeep_oil;
        }
        a.upkeep += u.cached_daily_upkeep * base_up_m;
        a.oil_upkeep += u.cached_daily_oil * base_oil_m;
        double hp_frac = std::clamp(static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)), 0.05, 1.0);
        int64_t p_full = (u.personnel_count > 0) ? static_cast<int64_t>(u.personnel_count) : u.cached_manpower_cost;
        a.active_army += static_cast<int64_t>(std::llround(static_cast<double>(p_full) * hp_frac));
    }

    const bool any_fallout_active = !active_fallout.empty() && !cell_fallout_lvl.empty();
    for (RegionData *rp : regions_dense) {
        RegionData &r = *rp;
        CountryData *cp = get_country_ptr(r.owner_id);
        if (!cp || !cp->alive) continue;
        const CountryData &c = *cp;

        double rad_i = 0.0;
        if (any_fallout_active) {
            const int rcx = std::clamp(static_cast<int>(std::round(r.cx)), 0, grid_w - 1);
            const int rcy = std::clamp(static_cast<int>(std::round(r.cy)), 0, grid_h - 1);
            const size_t rc_idx = static_cast<size_t>(rcy) * static_cast<size_t>(grid_w) + static_cast<size_t>(rcx);
            if (rc_idx < cell_fallout_lvl.size() && cell_fallout_lvl[rc_idx] > 0) {
                rad_i = static_cast<double>(cell_fallout_lvl[rc_idx]) / 15.0;
            }
        }
        const double eco_rad_m = 1.0 - 0.48 * rad_i;

        double pop_growth_mod = (c.government == "democracy") ? 1.10 : (c.government == "monarchy" ? 1.08 : 1.0);
        double fill_ratio = static_cast<double>(r.population) / std::max<double>(1.0, static_cast<double>(r.housing_capacity));
        double growth_rate = 0.000045 * pop_growth_mod;
        if (fill_ratio < 0.88) growth_rate *= 1.65;
        else if (fill_ratio > 1.05) growth_rate *= 0.15;
        const CountryEcoProfile *ep_pop = get_eco_ptr(r.owner_id);
        const bool in_famine_pop = ep_pop && (ep_pop->deficit_flags[static_cast<size_t>(CommodityId::FOOD)] >= 2);
        if (in_famine_pop) growth_rate -= 0.00009;
        if (rad_i > 0.01) growth_rate -= 0.00065 * rad_i;
        int64_t delta_pop = static_cast<int64_t>(std::llround(static_cast<double>(r.population) * growth_rate));
        if (delta_pop == 0 && growth_rate > 0.0 && r.population >= 10000) delta_pop = 11;
        else if (delta_pop == 0 && growth_rate < 0.0 && r.population >= 1000) delta_pop = -15;
        r.population = std::max<int64_t>(500, r.population + delta_pop);

        const bool is_occ = (r.core_owner_id > 0 && r.owner_id != r.core_owner_id);
        const double occ_eco_m = is_occ ? 0.22 : 1.0;
        const double occ_pop_m = is_occ ? 0.15 : 1.0;
        const double eff_m = eco_rad_m * occ_eco_m;

        auto &a = scratch_eco_acc[static_cast<size_t>(r.owner_id)];
        a.civ += static_cast<int32_t>(std::lround(static_cast<double>(r.civ_factories) * eff_m));
        a.mil += static_cast<int32_t>(std::lround(static_cast<double>(r.mil_factories) * eff_m));
        a.infra += static_cast<int32_t>(std::lround(static_cast<double>(r.infrastructure) * occ_eco_m));
        a.pow += static_cast<int32_t>(std::lround(static_cast<double>(r.power_plants) * occ_eco_m));
        a.oil += static_cast<int32_t>(std::lround(static_cast<double>(r.oil_wells) * eff_m));
        a.steel += static_cast<int32_t>(std::lround(static_cast<double>(r.steel_mines) * eff_m));
        a.tung += static_cast<int32_t>(std::lround(static_cast<double>(r.tungsten_mines) * eff_m));
        a.uran += static_cast<int32_t>(std::lround(static_cast<double>(r.uranium_mines) * eff_m));
        a.farm += static_cast<int32_t>(std::lround(static_cast<double>(r.farms) * eff_m));
        a.house_dist += static_cast<int32_t>(std::lround(static_cast<double>(r.housing_districts) * occ_eco_m));
        a.pop += r.population;
        a.core_pop += is_occ ? static_cast<int64_t>(std::llround(static_cast<double>(r.population) * occ_pop_m)) : r.population;
        a.tax_pop += is_occ ? static_cast<int64_t>(std::llround(static_cast<double>(r.population) * occ_eco_m)) : r.population;
        a.house += r.housing_capacity;
    }

    for (auto &bkv : military_bases) {
        MilitaryBaseData &mb = bkv.second;
        if (mb.build_days_left > 0) continue;
        int bx = std::clamp(static_cast<int>(std::round(mb.x)), 0, grid_w - 1);
        int by = std::clamp(static_cast<int>(std::round(mb.y)), 0, grid_h - 1);
        size_t bidx = static_cast<size_t>(by) * static_cast<size_t>(grid_w) + static_cast<size_t>(bx);
        if (bidx < cell_fallout_lvl.size() && cell_fallout_lvl[bidx] > 0) {
            float ri = static_cast<float>(cell_fallout_lvl[bidx]) / 15.0f;
            mb.supply_stock = std::max(0.0f, mb.supply_stock - 7.5f * ri);
        }
    }

    for (CountryData *cp : countries_dense) {
        cp->cached_maritime_trade_income = 0.0;
        cp->cached_active_trade_routes = 0;
    }
    for (const auto &kv : maritime_trade_routes) {
        const MaritimeTradeRoute &tr = kv.second;
        if (!tr.active) continue;
        if (CountryData *ocp = get_country_ptr(tr.owner_id)) {
            if (ocp->alive) {
                double mult = tr.blockaded ? 0.25 : 1.0;
                ocp->cached_maritime_trade_income += tr.daily_value * mult;
                ocp->cached_active_trade_routes++;
            }
        }
        if (tr.partner_country_id > 0 && tr.partner_country_id != tr.owner_id) {
            if (CountryData *pcp = get_country_ptr(tr.partner_country_id)) {
                if (pcp->alive && !are_at_war(tr.owner_id, tr.partner_country_id)) {
                    double mult = tr.blockaded ? 0.15 : 0.35;
                    pcp->cached_maritime_trade_income += tr.daily_value * mult;
                }
            }
        }
    }
}

void PixelWarSim::step_economy_country_slice(int32_t slice_idx, int32_t num_slices) {
    if (!geo_economy_initialized) return;
    const auto &active_ids = get_active_market_commodity_ids();
    const auto &catalog = get_commodity_catalog();
    const size_t csz = scratch_eco_acc.size();

    for (size_t idx = 0; idx < countries_dense.size(); ++idx) {
        if (static_cast<int32_t>(idx % static_cast<size_t>(num_slices)) != slice_idx) continue;
        CountryData &c = *countries_dense[idx];
        if (!c.alive || c.id <= 0 || static_cast<size_t>(c.id) >= csz) continue;
        CountryEcoProfile *ep = get_eco_ptr(c.id);
        if (!ep) continue;
        CountryEcoProfile &e = *ep;

        e.last_trade_comm_net = e.daily_trade_comm_net;
        e.last_aid_comm_net = e.daily_aid_comm_net;
        e.daily_trade_comm_net.fill(0);
        e.daily_aid_comm_net.fill(0);
        e.daily_prod.fill(0);
        e.daily_cons.fill(0);
        e.daily_army_cons.fill(0);
        e.daily_ind_cons.fill(0);
        e.daily_net.fill(0);
        e.daily_tax_cents = 0;
        e.daily_budget_spend_cents = 0;
        e.daily_debt_service_cents = 0;

        if (c.war_cooldown_ticks > 0) c.war_cooldown_ticks = std::max(0, c.war_cooldown_ticks - 12);
        if (c.capital_move_cooldown_days > 0) c.capital_move_cooldown_days--;
        if (e.default_cooldown_days > 0) e.default_cooldown_days--;

        // Selective mobilization progression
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

        const CountryEcoAcc &a = scratch_eco_acc[static_cast<size_t>(c.id)];
        c.total_population = a.pop;
        c.housing_capacity = a.house;
        c.cached_unit_count = a.unit_cnt;
        c.cached_army_personnel = a.active_army;
        c.cached_army_oil = a.oil_upkeep;

        e.storage_cap = std::max<int64_t>(
            QTY_SCALE * 25000LL,
            static_cast<int64_t>(std::llround((20000.0 + c.gdp_billions * 14.0 + a.infra * 250.0 + (static_cast<double>(a.pop) / 1000000.0) * 45.0) * static_cast<double>(QTY_SCALE))));

        // Government & tech multipliers (single source of truth shared with UI building previews!)
        double tax_mod = 1.0, stab_target = 70.0;
        if (c.government == "democracy") { stab_target = 80.0; }
        else if (c.government == "authoritarian") { stab_target = 68.0; }
        else if (c.government == "communism") { tax_mod = 1.12; stab_target = 72.0; }
        else if (c.government == "monarchy") { stab_target = 78.0; }
        else if (c.government == "technocracy") { stab_target = 76.0; }
        else if (c.government == "theocracy") { stab_target = 88.0; }

        double mob_pct = (static_cast<double>(c.manpower + a.active_army) /
                          std::max<double>(1.0, static_cast<double>(c.total_population))) * 100.0;
        double mob_factory_mult = std::clamp(1.0 - std::max(0.0, (mob_pct - 5.5) * 0.0155), 0.58, 1.0);
        double mob_stab_pen = -std::clamp(std::max(0.0, (mob_pct - 10.0) * 0.80), 0.0, 16.0);

        double mine_scale = 1.0, farm_eff = 1.0, power_eff = 1.0, goods_ok = 1.0;
        c.res_power = static_cast<double>(a.pow) * 6.5 - static_cast<double>(a.civ + a.mil) * 1.4;
        double eco_mod = compute_country_eco_multipliers(c, e, a, &mine_scale, &farm_eff, &power_eff, &goods_ok);

        // 1. RESOURCE EXTRACTION (All natural active elements + FUEL/COAL/FOOD/REE; ZERO LAB_ONLY!)
        auto add_prod = [&](uint16_t k, int64_t q) {
            if (q <= 0) return;
            ledger_add_commodity(c.id, k, q);
            e.daily_prod[k] = safe_add_i64(e.daily_prod[k], q);
        };
        auto use_cons = [&](uint16_t k, int64_t q, bool is_army = false) -> int64_t {
            if (q <= 0) return 0;
            int64_t avail = std::min(e.stock[k], q);
            if (avail > 0) {
                ledger_consume_commodity(c.id, k, avail);
                e.daily_cons[k] = safe_add_i64(e.daily_cons[k], avail);
                if (is_army) e.daily_army_cons[k] = safe_add_i64(e.daily_army_cons[k], avail);
                else e.daily_ind_cons[k] = safe_add_i64(e.daily_ind_cons[k], avail);
            }
            return avail;
        };

        // Primary strategic extraction tied to regional mines & geology (100% aligned with Construction UI preview!)
        add_prod(static_cast<uint16_t>(CommodityId::FUEL),
                 double_to_qty((static_cast<double>(a.oil) * 10.0 + e.deposit_richness[static_cast<size_t>(CommodityId::FUEL)] * 0.045) * mine_scale));
        add_prod(static_cast<uint16_t>(CommodityId::IRON),
                 double_to_qty((static_cast<double>(a.steel) * 9.5 + e.deposit_richness[static_cast<size_t>(CommodityId::IRON)] * 0.025) * mine_scale));
        add_prod(static_cast<uint16_t>(CommodityId::COAL_CARBON),
                 double_to_qty((static_cast<double>(a.steel) * 5.0 + e.deposit_richness[static_cast<size_t>(CommodityId::COAL_CARBON)] * 0.020) * mine_scale));
        add_prod(static_cast<uint16_t>(CommodityId::TUNGSTEN),
                 double_to_qty((static_cast<double>(a.tung) * 5.0 + e.deposit_richness[static_cast<size_t>(CommodityId::TUNGSTEN)] * 0.008) * mine_scale));
        add_prod(static_cast<uint16_t>(CommodityId::URANIUM),
                 double_to_qty((static_cast<double>(a.uran) * 3.5 + e.deposit_richness[static_cast<size_t>(CommodityId::URANIUM)] * 0.006) * mine_scale));
        // Agriculture: split transparently into Base Rural/Regional output + Agrocomplexes (+12.0 * farm_eff per farm)!
        const double pop_m = static_cast<double>(a.pop) / 1000000.0;
        const double rural_self_suff = 0.25 + (static_cast<double>(e.deposit_richness[static_cast<size_t>(CommodityId::FOOD)]) / 1000.0) * 0.92;
        int64_t food_base_prod_q = double_to_qty((0.8 + pop_m * 1.20 * rural_self_suff) * farm_eff);
        int64_t food_farm_prod_q = double_to_qty(static_cast<double>(a.farm) * 12.0 * farm_eff);
        int64_t food_prod_total_q = safe_add_i64(food_base_prod_q, food_farm_prod_q);
        e.daily_food_base_prod = food_base_prod_q;
        e.daily_food_farm_prod = food_farm_prod_q;
        e.daily_food_civ_cons = 0;
        e.daily_food_army_cons = 0;
        e.daily_food_ind_cons = 0;
        add_prod(static_cast<uint16_t>(CommodityId::FOOD), food_prod_total_q);

        // Strategic & natural elements extraction (skips LAB_ONLY & Pu automatically!)
        const double geo_fac = (0.35 + static_cast<double>(a.civ + a.steel) * 0.025) * mine_scale;
        for (uint16_t k : active_ids) {
            if (catalog[k].is_composite) continue;
            if (k == static_cast<uint16_t>(CommodityId::IRON) ||
                k == static_cast<uint16_t>(CommodityId::TUNGSTEN) ||
                k == static_cast<uint16_t>(CommodityId::URANIUM) ||
                k == static_cast<uint16_t>(CommodityId::PLUTONIUM)) continue;
            int32_t rich = e.deposit_richness[k];
            if (rich <= 40) continue;
            double rate = (catalog[k].market_tier == MarketTier::STRATEGIC) ? 0.0032
                        : (catalog[k].market_tier == MarketTier::INDUSTRIAL ? 0.0018 : 0.0009);
            if (k == static_cast<uint16_t>(CommodityId::GOLD)) rate = 0.0011;
            else if (k == static_cast<uint16_t>(CommodityId::PLATINUM) || k == static_cast<uint16_t>(CommodityId::PALLADIUM)) rate = 0.0014;
            int64_t q = double_to_qty(static_cast<double>(rich) * rate * geo_fac);
            if (q > 0) add_prod(k, q);
        }
        // Rare earth mix consolidated from geological REE deposits (Nd/Dy/Y/La/Ce)
        int32_t ree_r = (e.deposit_richness[static_cast<size_t>(CommodityId::RARE_EARTH_MIX)] +
                         e.deposit_richness[static_cast<size_t>(CommodityId::Nd)] / 2 +
                         e.deposit_richness[static_cast<size_t>(CommodityId::Dy)] / 2) / 2;
        if (ree_r > 30) {
            add_prod(static_cast<uint16_t>(CommodityId::RARE_EARTH_MIX),
                     double_to_qty(static_cast<double>(ree_r) * 0.0028 * geo_fac));
        }

        // 2. METALLURGY & ASSEMBLY CHAINS (EXACT CONSERVATION: consume inputs -> produce alloys/goods)
        // 2a. STEEL smelting: 1.2 IRON + 0.6 COAL_CARBON -> 1.0 STEEL
        {
            uint16_t k_fe = static_cast<uint16_t>(CommodityId::IRON);
            uint16_t k_co = static_cast<uint16_t>(CommodityId::COAL_CARBON);
            uint16_t k_st = static_cast<uint16_t>(CommodityId::STEEL);
            int64_t cap_st = double_to_qty((2.5 + static_cast<double>(a.steel) * 8.0 + static_cast<double>(a.civ) * 0.8) * mine_scale);
            int64_t max_by_fe = (e.stock[k_fe] * 10LL) / 12LL;
            int64_t max_by_co = (e.stock[k_co] * 10LL) / 6LL;
            int64_t make_st = std::min({cap_st, max_by_fe, max_by_co});
            if (make_st > 0) {
                use_cons(k_fe, (make_st * 12LL) / 10LL);
                use_cons(k_co, (make_st * 6LL) / 10LL);
                add_prod(k_st, make_st);
            }
        }
        // 2b. TITANIUM_ALLOY smelting: 1.0 TITANIUM + 0.25 ALUMINUM -> 1.0 TITANIUM_ALLOY
        {
            uint16_t k_ti = static_cast<uint16_t>(CommodityId::TITANIUM);
            uint16_t k_al = static_cast<uint16_t>(CommodityId::ALUMINUM);
            uint16_t k_ta = static_cast<uint16_t>(CommodityId::TITANIUM_ALLOY);
            int64_t cap_ta = double_to_qty((0.4 + static_cast<double>(a.mil) * 0.35) * mine_scale);
            int64_t max_by_al = e.stock[k_al] * 4LL;
            int64_t make_ta = std::min({cap_ta, e.stock[k_ti], max_by_al});
            if (make_ta > 0) {
                use_cons(k_ti, make_ta);
                use_cons(k_al, std::max<int64_t>(1, make_ta / 4LL));
                add_prod(k_ta, make_ta);
            }
        }
        // 2c. TECH electronics assembly: 0.8 Si + 0.5 Cu + 0.1 REE + 0.05 Au/Pd -> 1.0 TECH
        {
            uint16_t k_si = static_cast<uint16_t>(CommodityId::SILICON);
            uint16_t k_cu = static_cast<uint16_t>(CommodityId::COPPER);
            uint16_t k_re = static_cast<uint16_t>(CommodityId::RARE_EARTH_MIX);
            uint16_t k_au = static_cast<uint16_t>(CommodityId::GOLD);
            uint16_t k_pd = static_cast<uint16_t>(CommodityId::PALLADIUM);
            uint16_t k_te = static_cast<uint16_t>(CommodityId::TECH);
            int64_t cap_te = double_to_qty((0.6 + static_cast<double>(a.civ) * 0.28) * mine_scale * (1.0 + static_cast<double>(e.infra_rd_budget_pct) * 0.015));
            int64_t m_si = (e.stock[k_si] * 10LL) / 8LL;
            int64_t m_cu = e.stock[k_cu] * 2LL;
            int64_t m_re = e.stock[k_re] * 10LL;
            int64_t m_pm = (e.stock[k_pd] + e.stock[k_au]) * 20LL;
            int64_t make_te = std::min({cap_te, m_si, m_cu, m_re, m_pm});
            if (make_te >= 20LL) {
                use_cons(k_si, (make_te * 8LL) / 10LL);
                use_cons(k_cu, make_te / 2LL);
                use_cons(k_re, std::max<int64_t>(1, make_te / 10LL));
                int64_t pm_need = std::max<int64_t>(1, make_te / 20LL);
                int64_t pd_used = use_cons(k_pd, pm_need);
                if (pd_used < pm_need) use_cons(k_au, pm_need - pd_used);
                add_prod(k_te, make_te);
            }
        }
        // 2d. ARMS_CRATE MIC assembly: 0.6 STEEL + 0.15 Al + 0.1 Cu + 0.1 FUEL -> 1.0 ARMS_CRATE
        {
            uint16_t k_st = static_cast<uint16_t>(CommodityId::STEEL);
            uint16_t k_al = static_cast<uint16_t>(CommodityId::ALUMINUM);
            uint16_t k_cu = static_cast<uint16_t>(CommodityId::COPPER);
            uint16_t k_fu = static_cast<uint16_t>(CommodityId::FUEL);
            uint16_t k_ar = static_cast<uint16_t>(CommodityId::ARMS_CRATE);
            int64_t cap_ar = double_to_qty((0.8 + static_cast<double>(a.mil) * 0.55) * mine_scale * (0.7 + static_cast<double>(e.mil_budget_pct) * 0.02));
            int64_t make_ar = std::min({cap_ar, (e.stock[k_st] * 10LL) / 6LL, (e.stock[k_al] * 20LL) / 3LL, e.stock[k_cu] * 10LL, e.stock[k_fu] * 10LL});
            if (make_ar >= 20LL) {
                use_cons(k_st, (make_ar * 6LL) / 10LL);
                use_cons(k_al, std::max<int64_t>(1, (make_ar * 3LL) / 20LL));
                use_cons(k_cu, std::max<int64_t>(1, make_ar / 10LL));
                use_cons(k_fu, std::max<int64_t>(1, make_ar / 10LL));
                add_prod(k_ar, make_ar);
            }
        }
        // 2e. PRIORITY CITIZEN & ARMY FOOD CONSUMPTION FIRST (factories NEVER starve citizens before people eat!)
        // Realistic per-person consumption: civilian = 1.20/1M/day, soldier = 1.92/1M/day (1.6x civilian, NOT 50x!)
        const double army_m = static_cast<double>(a.active_army) / 1000000.0;
        int64_t food_army_need = double_to_qty(army_m * 1.92);
        int64_t food_civ_need = double_to_qty(1.0 + pop_m * 1.20);
        int64_t food_need = safe_add_i64(food_army_need, food_civ_need);
        if (sandbox.enabled && (sandbox.disable_famine || sandbox.infinite_resources)) {
            const uint16_t kf = static_cast<uint16_t>(CommodityId::FOOD);
            if (e.stock[kf] < food_need * 4LL + QTY_SCALE * 500LL) {
                add_prod(kf, (food_need * 4LL + QTY_SCALE * 500LL) - e.stock[kf]);
            }
        }
        int64_t food_army_used = use_cons(static_cast<uint16_t>(CommodityId::FOOD), food_army_need, true);
        int64_t food_civ_used = use_cons(static_cast<uint16_t>(CommodityId::FOOD), food_civ_need, false);
        e.daily_food_army_cons = food_army_used;
        e.daily_food_civ_cons = food_civ_used;
        int64_t food_used = safe_add_i64(food_army_used, food_civ_used);
        const bool food_shortfall = !(sandbox.enabled && (sandbox.disable_famine || sandbox.infinite_resources)) &&
                                    (food_used + QTY_SCALE / 4 < food_need);
        e.deficit_flags[static_cast<size_t>(CommodityId::FOOD)] = food_shortfall ? 2 : 0;

        // 2f. GOODS civilian industry: 0.3 Fe + 0.08 FUEL + 0.12 surplus FOOD -> 1.0 GOODS
        // Strictly capped to <= 50% of daily food surplus AND requires >= 3-day citizen buffer so factories NEVER drag FOOD negative!
        {
            uint16_t k_fe = static_cast<uint16_t>(CommodityId::IRON);
            uint16_t k_fu = static_cast<uint16_t>(CommodityId::FUEL);
            uint16_t k_fo = static_cast<uint16_t>(CommodityId::FOOD);
            uint16_t k_go = static_cast<uint16_t>(CommodityId::GOODS);
            int64_t cap_go = double_to_qty((1.5 + static_cast<double>(a.civ) * 0.95 + pop_m * 0.032) * mine_scale);
            int64_t daily_food_surplus = std::max<int64_t>(0LL, safe_sub_i64(food_prod_total_q, food_need));
            int64_t stock_food_surplus = std::max<int64_t>(0LL, safe_sub_i64(e.stock[k_fo], food_need * 3LL));
            int64_t food_for_go_cap = std::min(daily_food_surplus / 2LL, stock_food_surplus);
            int64_t max_by_food = (food_for_go_cap * 100LL) / 12LL;
            int64_t make_go = std::min({cap_go, (e.stock[k_fe] * 10LL) / 3LL, (e.stock[k_fu] * 25LL) / 2LL, max_by_food});
            if (make_go >= 20LL) {
                use_cons(k_fe, (make_go * 3LL) / 10LL);
                use_cons(k_fu, std::max<int64_t>(1, (make_go * 2LL) / 25LL));
                int64_t food_go_used = use_cons(k_fo, std::max<int64_t>(1, (make_go * 12LL) / 100LL));
                e.daily_food_ind_cons = food_go_used;
                add_prod(k_go, make_go);
            }
        }
        // 2g. PLUTONIUM breeding in nuclear reactors: 1.0 U -> 0.3 Pu
        if (has_tech(c, "nuc_enrichment") && c.res_power >= -10.0) {
            uint16_t k_u = static_cast<uint16_t>(CommodityId::URANIUM);
            uint16_t k_pu = static_cast<uint16_t>(CommodityId::PLUTONIUM);
            if (e.stock[k_u] >= QTY_SCALE) {
                use_cons(k_u, QTY_SCALE / 2LL);
                add_prod(k_pu, (QTY_SCALE * 3LL) / 20LL);
            }
        }

        // 3. REAL CONSUMPTION (Army FUEL, Industry/Power FUEL, Population GOODS)
        if (sandbox.enabled && sandbox.infinite_resources) {
            const uint16_t keep_ids[] = {
                static_cast<uint16_t>(CommodityId::FUEL),
                static_cast<uint16_t>(CommodityId::STEEL),
                static_cast<uint16_t>(CommodityId::GOODS),
                static_cast<uint16_t>(CommodityId::URANIUM),
                static_cast<uint16_t>(CommodityId::TUNGSTEN),
                static_cast<uint16_t>(CommodityId::TECH),
                static_cast<uint16_t>(CommodityId::ARMS_CRATE)
            };
            for (uint16_t k : keep_ids) {
                if (e.stock[k] < QTY_SCALE * 2000LL) {
                    add_prod(k, QTY_SCALE * 2000LL - e.stock[k]);
                }
                e.deficit_flags[k] = 0;
            }
        }
        int64_t fuel_army_need = (sandbox.enabled && sandbox.free_army_upkeep) ? 0LL : double_to_qty(a.oil_upkeep);
        int64_t fuel_ind_need = double_to_qty(static_cast<double>(a.civ + a.mil) * 0.035 + static_cast<double>(a.pow) * 0.055);
        int64_t fuel_army_used = use_cons(static_cast<uint16_t>(CommodityId::FUEL), fuel_army_need, true);
        int64_t fuel_ind_used = use_cons(static_cast<uint16_t>(CommodityId::FUEL), fuel_ind_need, false);
        int64_t fuel_need = safe_add_i64(fuel_army_need, fuel_ind_need);
        int64_t fuel_used = safe_add_i64(fuel_army_used, fuel_ind_used);
        const bool sb_no_def = (sandbox.enabled && (sandbox.disable_famine || sandbox.infinite_resources));
        e.deficit_flags[static_cast<size_t>(CommodityId::FUEL)] = (!sb_no_def && fuel_used + QTY_SCALE / 4 < fuel_need) ? 2 : 0;
        bool fuel_empty = (!sb_no_def) && (
                          (e.stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE) ||
                          (e.deficit_flags[static_cast<size_t>(CommodityId::FUEL)] == 2 &&
                           e.stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE * 2LL));
        e.fuel_deficit_active = fuel_empty;
        e.fuel_speed_pen_pct = fuel_empty ? 55 : 0;
        e.fuel_combat_pen_pct = fuel_empty ? 40 : 0;
        e.fuel_air_grounded = fuel_empty;

        int64_t goods_need = double_to_qty(0.4 + static_cast<double>(a.pop) * 0.00000004);
        int64_t goods_used = use_cons(static_cast<uint16_t>(CommodityId::GOODS), goods_need, false);
        e.deficit_flags[static_cast<size_t>(CommodityId::GOODS)] = (!sb_no_def && goods_used + QTY_SCALE / 4 < goods_need) ? 2 : 0;

        // 4. STABILITY, HAPPINESS, FISCAL POLICY & INFLATION
        double housing_ratio = static_cast<double>(a.house) / std::max<double>(1.0, static_cast<double>(a.pop));
        double housing_hap = std::clamp((housing_ratio - 0.85) * 40.0, -18.0, 14.0);
        double war_penalty = c.wars_with.empty() ? 0.0 : -6.0;
        double tax_hap = (22.0 - static_cast<double>(e.tax_rate_pct)) * 0.65;
        if (e.tax_rate_pct > 28 && goods_ok < 0.95) tax_hap -= 8.0; // High taxes without GOODS hit stability!
        double social_hap = (static_cast<double>(e.social_budget_pct) - 15.0) * 0.45;
        double food_pen = (e.deficit_flags[static_cast<size_t>(CommodityId::FOOD)] == 2) ? -12.0 : 0.0;
        double infl_hap = -std::max(0.0, static_cast<double>(e.inflation_bps - 500) / 180.0);

        double target_hap = std::clamp(68.0 + tax_hap + social_hap + housing_hap + war_penalty + food_pen + infl_hap + mob_stab_pen * 0.5, 10.0, 100.0);
        c.happiness += (target_hap - c.happiness) * 0.05;
        c.stability += ((stab_target + housing_hap * 0.5 + social_hap * 0.4 + war_penalty + food_pen * 0.6 + mob_stab_pen) - c.stability) * 0.03;
        c.stability = std::clamp(c.stability, 5.0, 100.0);

        // Sanctions & customs union revenue multipliers
        double sanctions_inc_mult = 1.0;
        double sanctions_pp_mult = 1.0;
        if (c.un_sanctions_days > 0) { sanctions_inc_mult *= 0.78; sanctions_pp_mult *= 0.70; }
        if (c.npt_isolation_days > 0) { sanctions_inc_mult *= 0.70; sanctions_pp_mult *= 0.60; }
        if (c.nato_sanctions_days > 0) { sanctions_inc_mult *= 0.88; }
        double fta_bonus = (e.customs_union_id > 0) ? 1.05 : 1.0;
        if (c.alliance_id > 0 && alliances.count(c.alliance_id)) {
            const AllianceData &ual = alliances.at(c.alliance_id);
            if (ual.has_shared_currency() && ual.members.size() >= 2) {
                fta_bonus *= 1.03; // Transparent +3% intra-union monetary efficiency bonus
            }
        }
        double hub_bonus = e.is_financial_hub ? (1.0 + static_cast<double>(e.financial_trust) / 8000.0) : 1.0;

        // Tax & budget cashflows in exact int64_t cents! Every economic building directly lifts tax/royalty revenue:
        //   civ_factory (+9.5), housing districts (+1.4), infrastructure (+1.8), power_plant (+2.2),
        //   oil_well (+3.6), steel_mine (+3.0), tungsten_mine (+3.2), uranium_mine (+3.8), farm (+2.4)
        double tax_mult = std::clamp(static_cast<double>(e.tax_rate_pct) / 22.0, 0.35, 2.05);
        double gdp_per_10m = std::max(1.0, c.gdp_billions) / std::max(0.5, static_cast<double>(std::max<int64_t>(1, a.core_pop)) / 10000000.0);
        double gdp_prod_mult = std::clamp(std::pow(gdp_per_10m / 100.0, 0.38), 0.42, 1.24);
        double bld_rev = static_cast<double>(a.civ) * 9.5 +
                         static_cast<double>(a.house_dist) * 1.4 +
                         static_cast<double>(a.infra) * 1.8 +
                         static_cast<double>(a.pow) * 2.2 +
                         static_cast<double>(a.oil) * 3.6 +
                         static_cast<double>(a.steel) * 3.0 +
                         static_cast<double>(a.tung) * 3.2 +
                         static_cast<double>(a.uran) * 3.8 +
                         static_cast<double>(a.farm) * 2.4;
        double gross_inc_f = (bld_rev + static_cast<double>(a.tax_pop) * 0.0000016) *
                             gdp_prod_mult * tax_mult * tax_mod * eco_mod * goods_ok * sanctions_inc_mult * fta_bonus * hub_bonus +
                             c.cached_maritime_trade_income;
        int64_t gross_cents = std::max<int64_t>(0, double_to_cents(gross_inc_f));
        e.daily_tax_cents = gross_cents;

        int32_t standing_floor = std::max(8, c.oob_standing_divisions + 6);
        int32_t ind_cap = 10 + static_cast<int32_t>(std::lround(static_cast<double>(a.mil) * 2.2)) + (a.infra / 6);
        int32_t econ_cap = compute_country_econ_supply_cap(c, a.core_pop);
        int32_t sup_limit = (sandbox.enabled && sandbox.unlimited_supply_cap)
            ? 9999 : std::clamp(std::max(standing_floor, std::min(ind_cap, econ_cap)), 8, 420);
        c.cached_mil_factories = a.mil;
        c.cached_supply_limit = sup_limit;
        double eff_upkeep = (sandbox.enabled && sandbox.free_army_upkeep) ? 0.0 : (a.upkeep + static_cast<double>(a.mil) * 0.65);
        if (!(sandbox.enabled && sandbox.free_army_upkeep) && a.unit_cnt > sup_limit) {
            double excess = static_cast<double>(a.unit_cnt - sup_limit) / static_cast<double>(std::max(1, sup_limit));
            eff_upkeep *= (1.0 + excess * 2.5);
        }
        // Inflation raises army upkeep & state costs
        eff_upkeep *= (1.0 + static_cast<double>(e.inflation_bps) / 10000.0);
        c.cached_army_upkeep = eff_upkeep;

        int64_t budget_spend_cents = double_to_cents(eff_upkeep) +
            safe_mul_div_i64(gross_cents, static_cast<int64_t>(e.social_budget_pct + e.infra_rd_budget_pct + e.subsidy_pct), 160LL);
        e.daily_budget_spend_cents = budget_spend_cents;

        // Apply double-entry budget revenue & expenditure
        int64_t net_budget = gross_cents - budget_spend_cents;
        if (net_budget > 0) {
            ledger_add_money(c.id, net_budget);
        } else if (net_budget < 0) {
            int64_t deficit = -net_budget;
            int64_t pay_now = std::min(e.treasury_cents, deficit);
            if (pay_now > 0) ledger_consume_money(c.id, pay_now);
            // Unpaid shortfall causes mild inflation/stability drag
            if (pay_now < deficit && !(sandbox.enabled && sandbox.disable_inflation_defaults)) {
                e.inflation_bps = std::min(4500, e.inflation_bps + 8);
            }
        }
        if (sandbox.enabled && sandbox.infinite_treasury && e.treasury_cents < 50000000LL) {
            ledger_add_money(c.id, 50000000LL - e.treasury_cents);
        }
        if (sandbox.enabled && sandbox.disable_inflation_defaults) {
            e.inflation_bps = std::min(e.inflation_bps, 200);
            e.default_cooldown_days = 0;
        }
        if (sandbox.enabled && sandbox.infinite_manpower && c.manpower < 5000000LL) {
            c.manpower = 5000000LL;
        }

        // Colony tribute (strict double-entry transfer!)
        if (c.overlord_id > 0 && get_eco_ptr(c.overlord_id)) {
            int64_t trib = std::min(e.treasury_cents, safe_mul_div_i64(gross_cents, 20LL, 100LL));
            if (trib > 0) ledger_transfer_money(c.id, c.overlord_id, trib);
        }

        // Sovereign fund auto-contribution from daily surplus (strict transfer!)
        if (net_budget > 500LL) {
            for (auto &fn : economic_funds) {
                if (fn.owner_id == c.id && fn.kind == FundKind::SOVEREIGN_RESERVE && fn.auto_contrib_bps > 0) {
                    int64_t contrib = std::min(e.treasury_cents, safe_mul_div_i64(net_budget, fn.auto_contrib_bps, 10000LL));
                    if (contrib > 0) {
                        e.treasury_cents -= contrib;
                        fn.cash_cents = safe_add_i64(fn.cash_cents, contrib);
                        for (auto &ms : fn.members) {
                            if (ms.country_id == c.id) { ms.contributed_cents = safe_add_i64(ms.contributed_cents, contrib); break; }
                        }
                    }
                    break;
                }
            }
        }

        // Macro indicators evolution: inflation decay, credit rating, domestic credit pool replenishment
        if (e.inflation_bps > 220) e.inflation_bps = std::max(220, e.inflation_bps - 3);
        int64_t debt_gdp_bps = (c.gdp_billions > 0.1)
            ? safe_mul_div_i64(e.domestic_debt_cents, 10000LL, std::max<int64_t>(100LL, double_to_cents(c.gdp_billions * 10.0)))
            : 5000LL;
        e.domestic_rate_bps = std::clamp(
            e.inflation_bps + (1000 - e.credit_rating) / 2 + static_cast<int32_t>(std::min<int64_t>(1200LL, debt_gdp_bps / 8LL)),
            180, 3500);
        if (e.default_cooldown_days == 0 && e.credit_rating < 760 && c.wars_with.empty()) {
            e.credit_rating = std::min(950, e.credit_rating + 1);
        }
        // Crowding out: draining domestic_credit_pool slows private GDP growth!
        int64_t target_pool = std::max<int64_t>(15000LL, double_to_cents(c.gdp_billions * 1.85));
        double pool_ratio = std::clamp(static_cast<double>(e.domestic_credit_pool_cents) / static_cast<double>(std::max<int64_t>(1, target_pool)), 0.15, 1.15);
        double tax_gdp_drag = std::clamp(1.15 - static_cast<double>(e.tax_rate_pct) * 0.012, 0.60, 1.12);
        double infra_gdp_boost = 1.0 + static_cast<double>(e.infra_rd_budget_pct) * 0.015;
        // Compound proportional GDP growth (~2-8%/yr in peace, damped in war) — prevents minor nations
        // with many regions from hyper-inflating $40B -> $3,000B GDP by 2029!
        const double war_gdp_drag = c.wars_with.empty() ? 1.0 : 0.30;
        const double civ_intensity = std::min(1.8, static_cast<double>(a.civ) / std::max(6.0, std::sqrt(std::max(1.0, c.gdp_billions)) * 1.4));
        const double daily_gdp_rate = (0.000045 + 0.000105 * civ_intensity) * power_eff * mob_factory_mult *
                                      pool_ratio * tax_gdp_drag * infra_gdp_boost * fta_bonus * war_gdp_drag;
        const double flat_floor = std::min(0.010, static_cast<double>(a.civ) * 0.00035) * power_eff * war_gdp_drag;
        c.gdp_billions = std::max(0.2, c.gdp_billions * (1.0 + daily_gdp_rate) + flat_floor);

        // Gentle domestic pool savings growth (strictly ledger-accounted!)
        if (e.domestic_credit_pool_cents < target_pool && e.default_cooldown_days == 0) {
            int64_t sav_add = std::min<int64_t>(target_pool - e.domestic_credit_pool_cents, std::max<int64_t>(100LL, target_pool / 365LL));
            e.domestic_credit_pool_cents = safe_add_i64(e.domestic_credit_pool_cents, sav_add);
            ledger_audit.total_money_created_cents = safe_add_i64(ledger_audit.total_money_created_cents, sav_add);
        }

        double pp_gain = (1.6 + (c.stability / 100.0) * 1.4 +
                          (c.government == "authoritarian" ? 0.5 : (c.government == "theocracy" ? 0.6 : 0.0))) * sanctions_pp_mult;
        c.political_power = std::min(2000.0, c.political_power + pp_gain);

        // Baseline volunteer trickle (reduced under acute food deficit)
        int64_t base_vol = static_cast<int64_t>(static_cast<double>(c.total_population) * (c.is_ai ? 0.03 : 0.01));
        if (c.manpower < base_vol && e.deficit_flags[static_cast<size_t>(CommodityId::FOOD)] != 2) {
            c.manpower = std::min(base_vol, c.manpower + std::max<int64_t>(50, (base_vol - c.manpower) / 90));
        }

        // Accumulate daily net flows (production - consumption + trade + ally aid) and market supply/demand
        for (uint16_t k : active_ids) {
            e.daily_net[k] = safe_add_i64(
                safe_sub_i64(e.daily_prod[k], e.daily_cons[k]),
                safe_add_i64(e.last_trade_comm_net[k], e.last_aid_comm_net[k]));
            scratch_mkt_supply[k] = safe_add_i64(scratch_mkt_supply[k], e.daily_prod[k]);
            scratch_mkt_demand[k] = safe_add_i64(scratch_mkt_demand[k], e.daily_cons[k]);
            scratch_mkt_reserves[k] = safe_add_i64(scratch_mkt_reserves[k], e.stock[k]);
        }

        e.daily_net_cents = safe_add_i64(net_budget, safe_sub_i64(e.daily_trade_net_cents, e.daily_debt_service_cents));
        e.daily_trade_net_cents = 0; // Reset accumulator for next day's trade settlement
        sync_country_legacy_from_eco(c.id);
    }
}

void PixelWarSim::step_trade_and_banking_daily() {
    if (!geo_economy_initialized) return;

    // 1. Expire stale trade offers
    for (auto &of : trade_offers) {
        if ((of.status == OfferStatus::PENDING || of.status == OfferStatus::COUNTERED) && total_sim_days >= of.expires_day) {
            of.status = OfferStatus::EXPIRED;
        }
    }

    // 2. Execute Active Bilateral Trade Contracts (Maritime + Overland + Barter + Parallel Gray Import!)
    for (auto &tc : trade_contracts) {
        if (!tc.active) continue;
        CountryEcoProfile *es = get_eco_ptr(tc.seller_id);
        CountryEcoProfile *eb = get_eco_ptr(tc.buyer_id);
        CountryData *cs = get_country_ptr(tc.seller_id);
        CountryData *cb = get_country_ptr(tc.buyer_id);
        if (!es || !eb || !cs || !cb || !cs->alive || !cb->alive || are_at_war(tc.seller_id, tc.buyer_id)) {
            // Return any prepaid escrow & in-transit cargo safely (zero leak!)
            if (tc.prepaid_escrow_cents > 0 && eb) {
                eb->treasury_cents = safe_add_i64(eb->treasury_cents, tc.prepaid_escrow_cents);
                tc.prepaid_escrow_cents = 0;
                sync_country_legacy_from_eco(tc.buyer_id);
            }
            if (tc.cargo_in_transit_qty > 0 && es) {
                es->stock[tc.commodity_id] = safe_add_i64(es->stock[tc.commodity_id], tc.cargo_in_transit_qty);
                tc.cargo_in_transit_qty = 0;
                sync_country_legacy_from_eco(tc.seller_id);
            }
            tc.active = false;
            continue;
        }

        // Check embargoes (parallel broker bypasses direct embargo at markup + secondary sanction risk!)
        bool direct_embargo = is_commodity_embargoed(tc.seller_id, tc.buyer_id, tc.commodity_id);
        if (direct_embargo && tc.parallel_broker_id <= 0) {
            tc.paused_blocked = true;
            tc.block_reason = "Эмбарго / запрет экспорта";
            continue;
        }
        if (tc.parallel_broker_id > 0) {
            CountryEcoProfile *ebrk = get_eco_ptr(tc.parallel_broker_id);
            if (!ebrk || are_at_war(tc.parallel_broker_id, tc.seller_id) || are_at_war(tc.parallel_broker_id, tc.buyer_id) ||
                is_commodity_embargoed(tc.seller_id, tc.parallel_broker_id, tc.commodity_id)) {
                tc.paused_blocked = true;
                tc.block_reason = "Серый посредник заблокирован";
                continue;
            }
            // Secondary sanction detection risk for parallel import!
            tc.gray_detection_heat = std::min(100, tc.gray_detection_heat + 6);
            if (tc.gray_detection_heat >= 45 && direct_embargo) {
                // Initiator of embargo notices broker and can apply secondary sanctions
                if (!has_sanction_flag(tc.seller_id, tc.parallel_broker_id, SANC_SECONDARY)) {
                    SanctionPackage sec;
                    sec.id = next_sanction_id++;
                    sec.issuer_id = tc.seller_id;
                    sec.target_id = tc.parallel_broker_id;
                    sec.flags = SANC_SECONDARY | SANC_EMBARGO_TECH;
                    sec.days_remaining = 180;
                    sec.active = true;
                    sanction_packages.push_back(sec);
                    record_diplomatic_action(tc.seller_id, tc.parallel_broker_id, DiploActionType::SECONDARY_SANCTION, 100, 0);
                    if (tc.seller_id == human_country_id || tc.buyer_id == human_country_id || tc.parallel_broker_id == human_country_id) {
                        CountryData *brk_c = get_country_ptr(tc.parallel_broker_id);
                        push_event("economy",
                                   "Вторичные санкции против посредника " + (brk_c ? brk_c->name : std::string("?")) + " за параллельный импорт",
                                   cb->cap_x, cb->cap_y, tc.seller_id, tc.parallel_broker_id);
                    }
                }
            }
        }

        // Verify physical route (Maritime Stage 2 route OR Overland corridor with dynamic reroute!)
        tc.paused_blocked = false;
        tc.block_reason.clear();
        if (tc.route_mode == 0 && tc.maritime_route_id > 0) {
            auto mit = maritime_trade_routes.find(tc.maritime_route_id);
            if (mit == maritime_trade_routes.end() || !mit->second.active) {
                // Attempt overland fallback
                if (find_overland_transit_path(tc.seller_id, tc.buyer_id, tc.transit_countries, tc.corridor_waypoints)) {
                    tc.route_mode = 1;
                    tc.maritime_route_id = 0;
                } else {
                    tc.paused_blocked = true;
                    tc.block_reason = "Морской маршрут прерван";
                    continue;
                }
            } else if (mit->second.blockaded) {
                tc.paused_blocked = true;
                tc.block_reason = "Морская блокада маршрута";
                continue;
            }
        } else if (tc.route_mode == 1) {
            // Re-validate transit countries aren't blocking or conquered by enemy
            bool corridor_ok = !tc.corridor_waypoints.empty();
            for (int32_t tcid : tc.transit_countries) {
                const CountryData *tcp = get_country_ptr(tcid);
                const CountryEcoProfile *te = get_eco_ptr(tcid);
                if (!tcp || !tcp->alive || are_at_war(tcid, tc.seller_id) || are_at_war(tcid, tc.buyer_id) ||
                    has_sanction_flag(tcid, tc.seller_id, SANC_CLOSE_TRANSIT) || has_sanction_flag(tcid, tc.buyer_id, SANC_CLOSE_TRANSIT) ||
                    (te && (te->is_transit_closed_for(tc.seller_id) || te->is_transit_closed_for(tc.buyer_id)))) {
                    corridor_ok = false;
                    break;
                }
            }
            if (!corridor_ok) {
                if (!find_overland_transit_path(tc.seller_id, tc.buyer_id, tc.transit_countries, tc.corridor_waypoints)) {
                    tc.paused_blocked = true;
                    tc.block_reason = "Сухопутный транзит перекрыт";
                    if (tc.seller_id == human_country_id || tc.buyer_id == human_country_id) {
                        push_event("economy", "Торговый контракт #" + std::to_string(tc.id) + " на паузе: перекрыт сухопутный транзит",
                                   cb->cap_x, cb->cap_y, tc.seller_id, tc.buyer_id);
                    }
                    continue;
                }
            }
        }

        // Clearing network check (BARTER & PHYSICAL_GOLD always bypass SWIFT clearing cut!)
        bool need_clearing = (tc.kind != TradeDealKind::BARTER && tc.pay_mode != TradePayMode::PHYSICAL_GOLD);
        if (need_clearing && !can_use_clearing(tc.seller_id, tc.buyer_id, tc.clearing_network_id)) {
            // Allow alternative network if both share network 2, otherwise blocked unless gold/barter
            if (!(es->clearing_network_id == 2 && eb->clearing_network_id == 2)) {
                tc.paused_blocked = true;
                tc.block_reason = "Отключение от клиринга (нужен бартер или золото)";
                continue;
            }
        }

        // Execute daily delivery!
        int64_t qty = std::min(tc.qty_per_day, es->stock[tc.commodity_id]);
        if (qty <= 0) {
            if (tc.days_remaining > 0) tc.days_remaining--;
            if (tc.days_remaining == 0) tc.active = false;
            continue;
        }

        // 1) Settle previous cargo_in_transit arrival first (if any)
        if (tc.cargo_in_transit_qty > 0) {
            int64_t arrived = tc.cargo_in_transit_qty;
            tc.cargo_in_transit_qty = 0;
            eb->stock[tc.commodity_id] = safe_add_i64(eb->stock[tc.commodity_id], arrived);
            tc.total_delivered_qty = safe_add_i64(tc.total_delivered_qty, arrived);
            eb->daily_prod[tc.commodity_id] = safe_add_i64(eb->daily_prod[tc.commodity_id], arrived);
        }

        if (tc.kind == TradeDealKind::BARTER && is_valid_comm(tc.barter_commodity_id)) {
            int64_t bqty = std::min(tc.barter_qty, eb->stock[tc.barter_commodity_id]);
            if (bqty > 0) {
                int64_t scaled_qty = safe_mul_div_i64(qty, bqty, std::max<int64_t>(1, tc.barter_qty));
                if (scaled_qty > 0) {
                    ledger_transfer_commodity(tc.seller_id, tc.buyer_id, tc.commodity_id, scaled_qty);
                    ledger_transfer_commodity(tc.buyer_id, tc.seller_id, tc.barter_commodity_id, bqty);
                    tc.total_delivered_qty = safe_add_i64(tc.total_delivered_qty, scaled_qty);
                    world_market.global_traded_vol[tc.commodity_id] = safe_add_i64(world_market.global_traded_vol[tc.commodity_id], scaled_qty);
                    world_market.global_traded_vol[tc.barter_commodity_id] = safe_add_i64(world_market.global_traded_vol[tc.barter_commodity_id], bqty);
                }
            }
        } else if (tc.pay_mode == TradePayMode::PHYSICAL_GOLD) {
            int64_t gross_cents = safe_mul_div_i64(qty, tc.unit_price_cents, QTY_SCALE);
            int64_t gold_price = std::max<int64_t>(100LL, world_market.spot_price_cents[static_cast<size_t>(CommodityId::GOLD)]);
            int64_t gold_need = std::max<int64_t>(1LL, safe_mul_div_i64(gross_cents, QTY_SCALE, gold_price));
            uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
            if (eb->stock[gk] >= gold_need) {
                ledger_transfer_commodity(tc.buyer_id, tc.seller_id, gk, gold_need);
                ledger_transfer_commodity(tc.seller_id, tc.buyer_id, tc.commodity_id, qty);
                tc.total_delivered_qty = safe_add_i64(tc.total_delivered_qty, qty);
                tc.total_paid_cents = safe_add_i64(tc.total_paid_cents, gross_cents);
                world_market.global_traded_vol[tc.commodity_id] = safe_add_i64(world_market.global_traded_vol[tc.commodity_id], qty);
            }
        } else {
            // Cash / Prepay / Credit settlement with Tariff + Transit Fee + Broker Markup + Pipeline Discount!
            int64_t base_val = safe_mul_div_i64(qty, tc.unit_price_cents, QTY_SCALE);
            bool same_fta = (es->customs_union_id > 0 && es->customs_union_id == eb->customs_union_id);
            bool same_union_cur = share_union_currency(tc.seller_id, tc.buyer_id);
            int32_t tariff_bps = (same_fta || same_union_cur) ? 0 : eb->get_tariff_for(tc.seller_id);
            int32_t total_transit_bps = 0;
            for (int32_t tcid : tc.transit_countries) {
                if (const CountryEcoProfile *te = get_eco_ptr(tcid)) {
                    int32_t t_bps = std::max(50, te->transit_fee_bps - te->pipeline_level * 30);
                    total_transit_bps += t_bps;
                }
            }
            int32_t broker_bps = (tc.parallel_broker_id > 0) ? 1200 : 0; // +12% gray intermediary markup
            int32_t ins_bps = (tc.incoterm == TradeIncoterm::INSURED) ? 300 : 0;
            int32_t ship_bps = (tc.route_mode == 1) ? std::max(100, 350 - es->pipeline_level * 40) : 280;
            if (same_union_cur) {
                // Single union currency removes FX conversion spread (-50% settlement/shipping overhead)
                ship_bps = ship_bps / 2;
            }

            int64_t transit_cents = safe_mul_div_i64(base_val, total_transit_bps, 10000LL);
            int64_t broker_cents  = safe_mul_div_i64(base_val, broker_bps, 10000LL);
            int64_t ship_cents    = safe_mul_div_i64(base_val, ship_bps + ins_bps, 10000LL);
            int64_t total_buyer_pay = safe_add_i64(base_val, safe_add_i64(transit_cents, safe_add_i64(broker_cents, ship_cents)));
            // Import tariff is collected by buyer's own state (stays inside buyer treasury, only affects price competitiveness)
            (void)tariff_bps;

            bool paid = false;
            if (tc.prepaid_escrow_cents >= total_buyer_pay) {
                tc.prepaid_escrow_cents -= total_buyer_pay;
                paid = true;
            } else if (eb->treasury_cents >= total_buyer_pay) {
                eb->treasury_cents -= total_buyer_pay;
                paid = true;
            }
            if (paid) {
                // Exact double-entry split of total_buyer_pay!
                es->treasury_cents = safe_add_i64(es->treasury_cents, base_val);
                es->daily_trade_net_cents = safe_add_i64(es->daily_trade_net_cents, base_val);
                eb->daily_trade_net_cents = safe_sub_i64(eb->daily_trade_net_cents, total_buyer_pay);
                int64_t distributed_transit = 0;
                if (transit_cents > 0 && !tc.transit_countries.empty()) {
                    int64_t per_t = transit_cents / static_cast<int64_t>(tc.transit_countries.size());
                    for (int32_t tcid : tc.transit_countries) {
                        if (CountryEcoProfile *te = get_eco_ptr(tcid)) {
                            te->treasury_cents = safe_add_i64(te->treasury_cents, per_t);
                            te->daily_trade_net_cents = safe_add_i64(te->daily_trade_net_cents, per_t);
                            distributed_transit += per_t;
                            sync_country_legacy_from_eco(tcid);
                        }
                    }
                }
                int64_t rem_transit = transit_cents - distributed_transit;
                if (rem_transit > 0) {
                    ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, rem_transit);
                }
                if (broker_cents > 0) {
                    if (CountryEcoProfile *ebrk = get_eco_ptr(tc.parallel_broker_id)) {
                        ebrk->treasury_cents = safe_add_i64(ebrk->treasury_cents, broker_cents);
                        ebrk->daily_trade_net_cents = safe_add_i64(ebrk->daily_trade_net_cents, broker_cents);
                        sync_country_legacy_from_eco(tc.parallel_broker_id);
                    } else {
                        ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, broker_cents);
                    }
                }
                if (ship_cents > 0) {
                    ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, ship_cents);
                }

                // Dispatch physical goods: maritime route puts cargo in transit (vulnerable to convoy sinking!)
                if (tc.route_mode == 0 && tc.maritime_route_id > 0) {
                    es->stock[tc.commodity_id] -= qty;
                    tc.cargo_in_transit_qty = safe_add_i64(tc.cargo_in_transit_qty, qty);
                    es->daily_trade_comm_net[tc.commodity_id] = safe_sub_i64(es->daily_trade_comm_net[tc.commodity_id], qty);
                } else {
                    ledger_transfer_commodity(tc.seller_id, tc.buyer_id, tc.commodity_id, qty);
                    tc.total_delivered_qty = safe_add_i64(tc.total_delivered_qty, qty);
                    es->daily_trade_comm_net[tc.commodity_id] = safe_sub_i64(es->daily_trade_comm_net[tc.commodity_id], qty);
                    eb->daily_trade_comm_net[tc.commodity_id] = safe_add_i64(eb->daily_trade_comm_net[tc.commodity_id], qty);
                }
                tc.total_paid_cents = safe_add_i64(tc.total_paid_cents, total_buyer_pay);
                world_market.global_traded_vol[tc.commodity_id] = safe_add_i64(world_market.global_traded_vol[tc.commodity_id], qty);
                sync_country_legacy_from_eco(tc.seller_id);
                sync_country_legacy_from_eco(tc.buyer_id);
            }
        }

        if (tc.days_remaining > 0) {
            tc.days_remaining--;
            if (tc.days_remaining == 0) {
                // Deliver final in-transit cargo & refund any remaining escrow
                if (tc.cargo_in_transit_qty > 0) {
                    eb->stock[tc.commodity_id] = safe_add_i64(eb->stock[tc.commodity_id], tc.cargo_in_transit_qty);
                    tc.total_delivered_qty = safe_add_i64(tc.total_delivered_qty, tc.cargo_in_transit_qty);
                    tc.cargo_in_transit_qty = 0;
                }
                if (tc.prepaid_escrow_cents > 0) {
                    eb->treasury_cents = safe_add_i64(eb->treasury_cents, tc.prepaid_escrow_cents);
                    tc.prepaid_escrow_cents = 0;
                }
                tc.active = false;
                sync_country_legacy_from_eco(tc.buyer_id);
            }
        }
    }

    // 3. Service Active Domestic & External Loans
    for (auto &ln : loan_contracts) {
        if (ln.status != LoanStatus::ACTIVE && ln.status != LoanStatus::ARREARS && ln.status != LoanStatus::RESTRUCTURED) continue;
        CountryEcoProfile *eb = get_eco_ptr(ln.borrower_id);
        CountryData *cb = get_country_ptr(ln.borrower_id);
        if (!eb || !cb || !cb->alive) {
            ln.status = LoanStatus::DEFAULTED;
            continue;
        }
        // Wartime lend-lease defers payments until borrower's wars end
        if (ln.is_lend_lease && !cb->wars_with.empty()) continue;

        if (ln.grace_days_left > 0) {
            ln.grace_days_left--;
            continue;
        }
        int64_t daily_int = (ln.rate_bps > 0)
            ? std::max<int64_t>(1LL, safe_mul_div_i64(ln.remaining_principal_cents, ln.rate_bps, 3650000LL))
            : 0LL;
        ln.accrued_interest_cents = safe_add_i64(ln.accrued_interest_cents, daily_int);

        int64_t due_principal = 0;
        if (ln.days_remaining <= 1) {
            due_principal = ln.remaining_principal_cents;
        } else if (ln.repay_mode == LoanRepayMode::ANNUITY) {
            due_principal = std::max<int64_t>(1LL, ln.remaining_principal_cents / static_cast<int64_t>(ln.days_remaining));
        }
        int64_t due_interest = ln.accrued_interest_cents;
        int64_t total_due = safe_add_i64(due_principal, due_interest);

        // External clearing check (if cut off, external cash loan can settle in GOLD or accrue arrears)
        bool clearing_ok = ln.is_domestic || can_use_clearing(ln.borrower_id, ln.lender_id, ln.clearing_network_id);
        bool paid_ok = false;

        if (ln.repay_mode == LoanRepayMode::COMMODITY_DELIVERY && !ln.is_domestic && is_valid_comm(ln.repay_commodity_id)) {
            int64_t cprice = std::max<int64_t>(50LL, world_market.spot_price_cents[ln.repay_commodity_id]);
            int64_t need_q = std::max<int64_t>(1LL, safe_mul_div_i64(total_due, QTY_SCALE, cprice));
            if (eb->stock[ln.repay_commodity_id] >= need_q && get_eco_ptr(ln.lender_id)) {
                ledger_transfer_commodity(ln.borrower_id, ln.lender_id, ln.repay_commodity_id, need_q);
                ln.remaining_principal_cents = std::max<int64_t>(0, ln.remaining_principal_cents - due_principal);
                ln.accrued_interest_cents = 0;
                paid_ok = true;
            }
        } else if (ln.is_domestic) {
            if (eb->treasury_cents >= total_due) {
                eb->treasury_cents -= total_due;
                // Principal & interest return to domestic banking credit pool (strict double-entry!)
                eb->domestic_credit_pool_cents = safe_add_i64(eb->domestic_credit_pool_cents, total_due);
                eb->domestic_debt_cents = std::max<int64_t>(0, eb->domestic_debt_cents - due_principal);
                eb->daily_debt_service_cents = safe_add_i64(eb->daily_debt_service_cents, total_due);
                ln.remaining_principal_cents = std::max<int64_t>(0, ln.remaining_principal_cents - due_principal);
                ln.accrued_interest_cents = 0;
                sync_country_legacy_from_eco(ln.borrower_id);
                paid_ok = true;
            }
        } else if (clearing_ok && eb->treasury_cents >= total_due) {
            bool dst_ok = false;
            if (ln.source_fund_id > 0) {
                for (auto &fn : economic_funds) {
                    if (fn.id == ln.source_fund_id) {
                        eb->treasury_cents -= total_due;
                        fn.cash_cents = safe_add_i64(fn.cash_cents, total_due);
                        dst_ok = true;
                        break;
                    }
                }
            } else if (CountryEcoProfile *el = get_eco_ptr(ln.lender_id)) {
                eb->treasury_cents -= total_due;
                el->treasury_cents = safe_add_i64(el->treasury_cents, total_due);
                sync_country_legacy_from_eco(ln.lender_id);
                dst_ok = true;
            }
            if (dst_ok) {
                eb->daily_debt_service_cents = safe_add_i64(eb->daily_debt_service_cents, total_due);
                ln.remaining_principal_cents = std::max<int64_t>(0, ln.remaining_principal_cents - due_principal);
                ln.accrued_interest_cents = 0;
                sync_country_legacy_from_eco(ln.borrower_id);
                paid_ok = true;
            }
        } else if (!clearing_ok && !ln.is_domestic) {
            // Try settling in physical GOLD when disconnected from clearing!
            uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
            int64_t gprice = std::max<int64_t>(100LL, world_market.spot_price_cents[gk]);
            int64_t gneed = std::max<int64_t>(1LL, safe_mul_div_i64(total_due, QTY_SCALE, gprice));
            if (eb->stock[gk] >= gneed && get_eco_ptr(ln.lender_id)) {
                ledger_transfer_commodity(ln.borrower_id, ln.lender_id, gk, gneed);
                ln.remaining_principal_cents = std::max<int64_t>(0, ln.remaining_principal_cents - due_principal);
                ln.accrued_interest_cents = 0;
                paid_ok = true;
            }
        }

        if (paid_ok) {
            ln.missed_days = 0;
            if (ln.days_remaining > 0) ln.days_remaining--;
            if (ln.remaining_principal_cents <= 0 && ln.accrued_interest_cents <= 0) {
                ln.status = LoanStatus::PAID_OFF;
                eb->credit_rating = std::min(980, eb->credit_rating + 12);
            }
        } else {
            ln.missed_days++;
            ln.status = LoanStatus::ARREARS;
            eb->credit_rating = std::max(80, eb->credit_rating - 6);
            if (!ln.is_domestic && ln.missed_days == 10) {
                record_diplomatic_action(ln.borrower_id, ln.lender_id, DiploActionType::LOAN_DEFAULTED, 60, 0);
            }
            if (ln.missed_days >= 30 && !(sandbox.enabled && sandbox.disable_inflation_defaults)) {
                cmd_default_loan(ln.borrower_id, ln.id);
            }
        }
    }

    // 4. Foreign Reserve Deposits daily yield & daily withdrawal limit reset
    for (auto &d : foreign_deposits) {
        d.withdrawn_today = 0;
        if (!d.is_gold && d.amount > 0) {
            int64_t y = safe_mul_div_i64(d.amount, d.yield_rate_bps, 3650000LL);
            if (y > 0) {
                d.amount = safe_add_i64(d.amount, y);
                ledger_audit.total_money_created_cents = safe_add_i64(ledger_audit.total_money_created_cents, y);
            }
        }
    }

    // 5. Frozen Assets daily yield accrual & YIELD_REDIRECT disbursement (exact zero-leak!)
    for (auto &f : frozen_assets) {
        if (f.status != FrozenAssetStatus::FROZEN && f.status != FrozenAssetStatus::YIELD_REDIRECT) continue;
        int64_t base_val_cents = (f.asset_kind == FrozenAssetKind::GOLD)
            ? safe_mul_div_i64(f.principal_amount, world_market.spot_price_cents[static_cast<size_t>(CommodityId::GOLD)], QTY_SCALE)
            : f.principal_amount;
        int64_t y = safe_mul_div_i64(base_val_cents, 420LL, 3650000LL); // ~4.2% annual yield on frozen reserves
        if (y <= 0) continue;
        ledger_audit.total_money_created_cents = safe_add_i64(ledger_audit.total_money_created_cents, y);
        if (f.status == FrozenAssetStatus::YIELD_REDIRECT) {
            int64_t send_y = safe_add_i64(y, f.accrued_yield_cents);
            f.accrued_yield_cents = 0;
            bool sent = false;
            if (f.yield_target_fund_id > 0) {
                for (auto &fn : economic_funds) {
                    if (fn.id == f.yield_target_fund_id) {
                        fn.cash_cents = safe_add_i64(fn.cash_cents, send_y);
                        sent = true;
                        break;
                    }
                }
            }
            if (!sent && f.yield_beneficiary_cid > 0) {
                if (CountryEcoProfile *eben = get_eco_ptr(f.yield_beneficiary_cid)) {
                    eben->treasury_cents = safe_add_i64(eben->treasury_cents, send_y);
                    sync_country_legacy_from_eco(f.yield_beneficiary_cid);
                    sent = true;
                }
            }
            if (!sent) f.accrued_yield_cents = safe_add_i64(f.accrued_yield_cents, send_y);
        } else {
            f.accrued_yield_cents = safe_add_i64(f.accrued_yield_cents, y);
        }
    }

    // 6. Sanction package countdown & cleanup
    for (auto &sp : sanction_packages) {
        if (!sp.active) continue;
        if (sp.days_remaining > 0) {
            sp.days_remaining--;
            if (sp.days_remaining == 0) sp.active = false;
        }
    }

    // 7. Expire old EconomicFund tranche proposals
    for (auto &fn : economic_funds) {
        for (auto &pr : fn.proposals) {
            if (!pr.executed && !pr.rejected && total_sim_days >= pr.expires_day) {
                pr.rejected = true;
            }
        }
    }
}

void PixelWarSim::step_world_market_prices_daily() {
    if (!geo_economy_initialized) return;
    const auto &catalog = get_commodity_catalog();
    const auto &active_ids = get_active_market_commodity_ids();

    // Count active wars & blockaded routes as global risk premium
    int32_t active_war_cnt = static_cast<int32_t>(active_wars_dense.size());
    int32_t blockaded_cnt = 0;
    for (const auto &kv : maritime_trade_routes) {
        if (kv.second.active && kv.second.blockaded) blockaded_cnt++;
    }
    int32_t fallout_cnt = static_cast<int32_t>(fallout_zones.size());

    for (uint16_t k : active_ids) {
        world_market.prev_price_cents[k] = world_market.spot_price_cents[k];
        world_market.global_supply[k] = scratch_mkt_supply[k];
        world_market.global_demand[k] = scratch_mkt_demand[k];
        world_market.global_reserves[k] = scratch_mkt_reserves[k];

        int64_t base_p = catalog[k].base_price_cents;
        int64_t sup = std::max<int64_t>(QTY_SCALE, world_market.global_supply[k]);
        int64_t dem = world_market.global_demand[k];
        double ratio = static_cast<double>(dem) / static_cast<double>(sup);

        // War, naval blockades & nuclear fallout raise prices of strategic goods!
        double war_shock = 1.0;
        if (catalog[k].is_strategic_core) {
            war_shock += std::min(0.45, active_war_cnt * 0.04 + blockaded_cnt * 0.05 + fallout_cnt * 0.08);
        }
        double target_mult = std::clamp((0.68 + ratio * 0.42) * war_shock, 0.35, 4.50);
        int64_t target_p = std::clamp(
            static_cast<int64_t>(std::llround(static_cast<double>(base_p) * target_mult)),
            std::max<int64_t>(20LL, base_p / 4LL),
            base_p * 6LL);
        // Smooth EMA (90% old + 10% target) -> zero jitter, no NaN/Inf
        int64_t cur_p = world_market.spot_price_cents[k];
        world_market.spot_price_cents[k] = (cur_p * 9LL + target_p) / 10LL;
    }
}

void PixelWarSim::on_trade_ship_destroyed_cargo_loss(uint64_t ship_id, int32_t killer_cid) {
    if (!geo_economy_initialized || ship_id == 0) return;
    int32_t route_id = 0;
    int32_t victim_owner = 0;
    for (const auto &kv : maritime_trade_routes) {
        if (kv.second.ship_id == ship_id) {
            route_id = kv.first;
            victim_owner = kv.second.owner_id;
            break;
        }
    }
    if (route_id <= 0) return;

    if (killer_cid > 0 && victim_owner > 0 && killer_cid != victim_owner) {
        record_diplomatic_action(killer_cid, victim_owner, DiploActionType::CONVOY_SUNK, 100, DCTX_AGGRESSIVE);
    }

    for (auto &tc : trade_contracts) {
        if (!tc.active || tc.maritime_route_id != route_id) continue;
        if (tc.cargo_in_transit_qty > 0) {
            int64_t lost_q = tc.cargo_in_transit_qty;
            tc.cargo_in_transit_qty = 0;
            // Exact double-entry destruction of sunk physical cargo!
            ledger_audit.total_comm_destroyed[tc.commodity_id] = safe_add_i64(ledger_audit.total_comm_destroyed[tc.commodity_id], lost_q);
            int64_t lost_val = safe_mul_div_i64(lost_q, tc.unit_price_cents, QTY_SCALE);

            // Financial risk allocation strictly per Incoterm (FOB / CIF / INSURED)!
            if (tc.incoterm == TradeIncoterm::CIF) {
                // Seller bears transit loss -> refunds buyer!
                CountryEcoProfile *es = get_eco_ptr(tc.seller_id);
                int64_t ref = es ? std::min(es->treasury_cents, lost_val) : 0;
                if (ref > 0) ledger_transfer_money(tc.seller_id, tc.buyer_id, ref);
            } else if (tc.incoterm == TradeIncoterm::INSURED) {
                // Maritime insurer compensates 75% of lost cargo value to buyer (funded from insurance fees paid)
                int64_t comp = safe_mul_div_i64(lost_val, 75LL, 100LL);
                if (comp > 0) ledger_add_money(tc.buyer_id, comp);
            }
            // FOB: buyer already paid and bears the loss directly!
            if (tc.seller_id == human_country_id || tc.buyer_id == human_country_id) {
                const CountryData *cb = get_country_ptr(tc.buyer_id);
                push_event("economy",
                           "Потоплен торговый конвой по контракту #" + std::to_string(tc.id) +
                           " (потеряно груза: " + std::to_string(static_cast<int64_t>(qty_to_double(lost_q))) + " ед.)",
                           cb ? cb->cap_x : 0.0f, cb ? cb->cap_y : 0.0f, killer_cid, tc.buyer_id);
            }
        }
        tc.paused_blocked = true;
        tc.block_reason = "Торговое судно потоплено";
    }
}

void PixelWarSim::trigger_capital_flight_from_hub(int32_t custodian_id, int32_t severity) {
    CountryEcoProfile *ec = get_eco_ptr(custodian_id);
    if (!ec) return;
    // Find best competing high-trust financial hub
    int32_t alt_hub = 0;
    int32_t best_trust = 0;
    for (const auto &e : country_eco) {
        if (!e.active || e.country_id == custodian_id || !e.is_financial_hub) continue;
        const CountryData *cp = get_country_ptr(e.country_id);
        if (!cp || !cp->alive) continue;
        if (e.financial_trust > best_trust) {
            best_trust = e.financial_trust;
            alt_hub = e.country_id;
        }
    }

    int32_t withdrawn_cnt = 0;
    std::vector<ForeignReserveDeposit> added_deposits;
    for (auto &d : foreign_deposits) {
        if (d.custodian_id != custodian_id || d.amount <= 0) continue;
        // Neutral and non-allied countries pull reserves out of a confiscating custodian!
        if (are_allies(d.owner_id, custodian_id)) continue;
        CountryEcoProfile *eo = get_eco_ptr(d.owner_id);
        if (!eo) continue;
        int64_t pull = safe_mul_div_i64(d.amount, std::clamp(severity, 25, 90), 100LL);
        if (pull <= 0) continue;
        d.amount -= pull;
        if (d.is_gold) {
            // Repatriate gold directly into home vault (unified GOLD conservation!)
            eo->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(eo->stock[static_cast<size_t>(CommodityId::GOLD)], pull);
        } else if (alt_hub > 0 && alt_hub != d.owner_id && best_trust > ec->financial_trust + 80) {
            // Half to competing high-trust hub, half home treasury
            int64_t to_alt = pull / 2LL;
            int64_t to_home = pull - to_alt;
            eo->treasury_cents = safe_add_i64(eo->treasury_cents, to_home);
            ForeignReserveDeposit nd;
            nd.id = next_deposit_id++;
            nd.owner_id = d.owner_id;
            nd.custodian_id = alt_hub;
            nd.is_gold = false;
            nd.amount = to_alt;
            nd.daily_withdraw_cap = std::max<int64_t>(5000LL, to_alt / 6LL);
            nd.yield_rate_bps = 350;
            added_deposits.push_back(nd);
            sync_country_legacy_from_eco(d.owner_id);
        } else {
            eo->treasury_cents = safe_add_i64(eo->treasury_cents, pull);
            sync_country_legacy_from_eco(d.owner_id);
        }
        withdrawn_cnt++;
    }
    if (!added_deposits.empty()) {
        foreign_deposits.insert(foreign_deposits.end(), added_deposits.begin(), added_deposits.end());
    }
    if (withdrawn_cnt > 0) {
        const CountryData *cc = get_country_ptr(custodian_id);
        push_event("economy",
                   "Отток капитала из банков " + (cc ? cc->name : std::string("?")) +
                   ": нейтральные страны вывели резервы (" + std::to_string(withdrawn_cnt) + " депоз.)",
                   cc ? cc->cap_x : 0.0f, cc ? cc->cap_y : 0.0f, custodian_id, 0);
    }
}

void PixelWarSim::step_geo_economic_ai_slice() {
    if (!geo_economy_initialized || countries_dense.empty()) return;
    // Process 8 AI countries per day slice (lightweight O(1), zero spikes!)
    const size_t n = countries_dense.size();
    const size_t batch = std::min<size_t>(n, 16);
    for (size_t i = 0; i < batch; ++i) {
        CountryData &c = *countries_dense[(eco_ai_rr_cursor++) % n];
        if (!c.alive || is_human_controlled(c.id)) continue;
        CountryEcoProfile *ep = get_eco_ptr(c.id);
        if (!ep) continue;
        CountryEcoProfile &e = *ep;

        // 1. Pre-war / high-tension precautionary withdrawal from hostile financial hubs!
        for (auto &d : foreign_deposits) {
            if (d.owner_id != c.id || d.amount <= 0) continue;
            double rel = get_relations_internal(c.id, d.custodian_id);
            if (rel <= -25.0 || are_at_war(c.id, d.custodian_id)) {
                int64_t pull = std::min(d.amount, std::max<int64_t>(QTY_SCALE * 5LL, d.daily_withdraw_cap));
                if (pull > 0) cmd_withdraw_foreign_reserve(c.id, d.id, pull);
            }
        }

        // 2. Cover critical core shortages via open spot market (honest paid purchase!)
        if (total_sim_days - e.ai_last_trade_day >= 12 && e.treasury_cents > 20000LL) {
            static constexpr CommodityId kAiNeeds[] = {
                CommodityId::FUEL, CommodityId::STEEL, CommodityId::FOOD,
                CommodityId::TITANIUM_ALLOY, CommodityId::TECH, CommodityId::RARE_EARTH_MIX
            };
            for (CommodityId cid_k : kAiNeeds) {
                uint16_t k = static_cast<uint16_t>(cid_k);
                if (e.stock[k] < QTY_SCALE * 25LL && e.daily_net[k] < 0) {
                    cmd_spot_trade(c.id, k, QTY_SCALE * 15LL, true);
                    e.ai_last_trade_day = total_sim_days;
                    break;
                }
            }
        }

        // 3. Budget crisis avoidance: cut spending or take domestic stabilization loan instead of blind collapse
        if (e.treasury_cents < 12000LL && e.domestic_credit_pool_cents > 25000LL &&
            total_sim_days - e.ai_last_loan_day >= 45 && e.domestic_debt_cents < e.domestic_credit_pool_cents) {
            cmd_take_domestic_loan(c.id, 18000LL, 180, false);
            e.ai_last_loan_day = total_sim_days;
        }

        // 4. Wartime sanctions coordination & counter-sanctions
        if (!c.wars_with.empty()) {
            int32_t enemy = c.wars_with[0];
            if (!has_sanction_flag(c.id, enemy, SANC_FREEZE_ASSETS)) {
                cmd_impose_sanctions(c.id, enemy, SANC_FREEZE_ASSETS | SANC_EMBARGO_TECH | SANC_EMBARGO_STRATEGIC, false, false);
            }
        }

        // 5. Aid request generation & evaluation (handled in geo_diplomacy_sim.cpp)
        evaluate_ai_aid_requests_and_offers(c.id);
    }
}

// ============================================================================
// AUTHORITATIVE COMMANDS: FISCAL, MARKET, TRADE, LOANS, RESERVES, FUNDS, SANCTIONS
// ============================================================================

bool PixelWarSim::cmd_set_fiscal_policy(int32_t country_id, int32_t tax_pct, int32_t mil_pct, int32_t social_pct,
                                        int32_t infra_pct, int32_t subsidy_pct, bool auto_import) {
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return false;
    ep->tax_rate_pct = std::clamp(tax_pct, 5, 45);
    ep->mil_budget_pct = std::clamp(mil_pct, 5, 40);
    ep->social_budget_pct = std::clamp(social_pct, 5, 35);
    ep->infra_rd_budget_pct = std::clamp(infra_pct, 5, 30);
    ep->subsidy_pct = std::clamp(subsidy_pct, 0, 25);
    ep->auto_import_deficit = auto_import;
    if (CountryData *cp = get_country_ptr(country_id)) {
        cp->tax_law = std::clamp((ep->tax_rate_pct - 5) / 10, 0, 4);
    }
    refresh_country_daily_income_preview(country_id);
    geo_net_version++;
    geo_net_dirty = true;
    return true;
}

Dictionary PixelWarSim::cmd_issue_currency_emission(int32_t country_id, int64_t amount_cents) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    CountryData *cp = get_country_ptr(country_id);
    if (!ep || !cp || amount_cents <= 0) {
        res["message"] = String::utf8("Некорректная сумма эмиссии.");
        return res;
    }
    int64_t max_emit = std::max<int64_t>(20000LL, double_to_cents(cp->gdp_billions * 0.6));
    int64_t actual = std::min(amount_cents, max_emit);
    if (!ledger_add_money(country_id, actual)) {
        res["message"] = String::utf8("Превышен лимит казны.");
        return res;
    }
    int32_t infl_add = static_cast<int32_t>(std::clamp<int64_t>(
        safe_mul_div_i64(actual, 450LL, std::max<int64_t>(10000LL, double_to_cents(cp->gdp_billions * 0.5))),
        40LL, 950LL));
    ep->inflation_bps = std::min(4800, ep->inflation_bps + infl_add);
    ep->financial_trust = std::max(100, ep->financial_trust - infl_add / 10);
    ep->credit_rating = std::max(120, ep->credit_rating - infl_add / 12);
    geo_net_version++;
    geo_net_dirty = true;
    res["ok"] = true;
    res["emitted_cents"] = actual;
    res["inflation_bps"] = ep->inflation_bps;
    res["message"] = String::utf8("Эмиссия выполнена: инфляция и ставки выросли.");
    return res;
}

bool PixelWarSim::cmd_set_trade_policy(int32_t country_id, int32_t base_tariff_bps, int32_t transit_fee_bps,
                                       int32_t partner_id, int32_t partner_tariff_bps, int32_t export_ban_cid,
                                       bool ban_val, int32_t close_transit_cid, bool close_val) {
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return false;
    if (base_tariff_bps >= 0) ep->base_tariff_bps = std::clamp(base_tariff_bps, 0, 5000);
    if (transit_fee_bps >= 0) ep->transit_fee_bps = std::clamp(transit_fee_bps, 0, 3000);
    if (partner_id > 0 && partner_id != country_id && partner_tariff_bps >= 0) {
        int32_t clamped = std::clamp(partner_tariff_bps, 0, 6000);
        int32_t old_t = ep->get_tariff_for(partner_id);
        bool updated = false;
        for (auto &kv : ep->partner_tariffs) {
            if (kv.first == partner_id) { kv.second = clamped; updated = true; break; }
        }
        if (!updated) ep->partner_tariffs.emplace_back(partner_id, clamped);
        if (clamped >= old_t + 1000) {
            record_diplomatic_action(country_id, partner_id, DiploActionType::TARIFF_HIKE, clamped / 50, 0);
        }
    }
    if (export_ban_cid > 0 && export_ban_cid < static_cast<int32_t>(COMMODITY_COUNT)) {
        ep->export_ban[static_cast<size_t>(export_ban_cid)] = ban_val ? 1u : 0u;
    }
    if (close_transit_cid > 0 && close_transit_cid != country_id) {
        auto &v = ep->transit_closed_for;
        if (close_val) {
            if (std::find(v.begin(), v.end(), close_transit_cid) == v.end()) {
                v.push_back(close_transit_cid);
                record_diplomatic_action(country_id, close_transit_cid, DiploActionType::TRANSIT_CLOSED, 100, 0);
            }
        } else {
            v.erase(std::remove(v.begin(), v.end(), close_transit_cid), v.end());
        }
    }
    geo_net_version++;
    geo_net_dirty = true;
    return true;
}

Dictionary PixelWarSim::cmd_upgrade_pipeline(int32_t country_id) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return res;
    if (ep->pipeline_level >= 5) {
        res["message"] = String::utf8("Достигнут максимальный уровень магистралей и трубопроводов (ур. 5).");
        return res;
    }
    int64_t cost_cents = static_cast<int64_t>(260 + ep->pipeline_level * 140) * MONEY_SCALE;
    int64_t steel_need = static_cast<int64_t>(30 + ep->pipeline_level * 18) * QTY_SCALE;
    uint16_t k_st = static_cast<uint16_t>(CommodityId::STEEL);
    if (ep->treasury_cents < cost_cents || ep->stock[k_st] < steel_need) {
        res["message"] = String::utf8("Недостаточно казны или стали для расширения магистрали.");
        return res;
    }
    ledger_consume_money(country_id, cost_cents);
    ledger_consume_commodity(country_id, k_st, steel_need);
    ep->pipeline_level++;
    geo_net_version++;
    geo_net_dirty = true;
    res["ok"] = true;
    res["pipeline_level"] = ep->pipeline_level;
    res["message"] = String::utf8(("Магистрали и трубопроводы улучшены до уровня " + std::to_string(ep->pipeline_level)).c_str());
    return res;
}

Dictionary PixelWarSim::cmd_create_or_join_customs_union(int32_t country_id, const String &name, int32_t join_union_id, int32_t ext_tariff_bps) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return res;
    if (join_union_id > 0) {
        for (auto &cu : customs_unions) {
            if (cu.id == join_union_id) {
                if (are_at_war(country_id, cu.leader_id)) {
                    res["message"] = String::utf8("Нельзя вступить в таможенный союз во время войны с лидером.");
                    return res;
                }
                if (std::find(cu.members.begin(), cu.members.end(), country_id) == cu.members.end()) {
                    cu.members.push_back(country_id);
                }
                ep->customs_union_id = cu.id;
                ep->base_tariff_bps = cu.external_tariff_bps;
                geo_net_version++;
                geo_net_dirty = true;
                res["ok"] = true;
                res["union_id"] = cu.id;
                res["message"] = String::utf8(("Вы вступили в ЗСТ «" + cu.name + "» (0% пошлин внутри блока).").c_str());
                return res;
            }
        }
        res["message"] = String::utf8("Таможенный союз не найден.");
        return res;
    }
    CustomsUnion cu;
    cu.id = next_customs_union_id++;
    cu.name = name.is_empty() ? "Таможенный союз" : std::string(name.utf8().get_data());
    cu.leader_id = country_id;
    cu.external_tariff_bps = std::clamp(ext_tariff_bps, 200, 3000);
    cu.members.push_back(country_id);
    ep->customs_union_id = cu.id;
    ep->base_tariff_bps = cu.external_tariff_bps;
    customs_unions.push_back(cu);
    geo_net_version++;
    geo_net_dirty = true;
    res["ok"] = true;
    res["union_id"] = cu.id;
    res["message"] = String::utf8(("Создана зона свободной торговли «" + cu.name + "».").c_str());
    return res;
}

Dictionary PixelWarSim::cmd_spot_trade(int32_t country_id, int32_t commodity_id, int64_t qty_units, bool is_buy) {
    Dictionary res;
    res["ok"] = false;
    if (!geo_economy_initialized || commodity_id <= 0 || commodity_id >= static_cast<int32_t>(COMMODITY_COUNT) || qty_units <= 0) {
        res["message"] = String::utf8("Некорректные параметры спотовой сделки.");
        return res;
    }
    uint16_t k = static_cast<uint16_t>(commodity_id);
    if (!is_tradable_comm(k)) {
        res["message"] = String::utf8("Лабораторные элементы не торгуются на мировом спотовом рынке.");
        return res;
    }
    CountryEcoProfile *me = get_eco_ptr(country_id);
    if (!me) return res;

    int64_t spot_p = std::max<int64_t>(20LL, world_market.spot_price_cents[k]);

    if (is_buy) {
        // Find real counterparty country with surplus and no embargo!
        int32_t best_seller = 0;
        int64_t best_avail = 0;
        for (const auto &e : country_eco) {
            if (!e.active || e.country_id == country_id) continue;
            const CountryData *cp = get_country_ptr(e.country_id);
            if (!cp || !cp->alive) continue;
            if (is_commodity_embargoed(e.country_id, country_id, k)) continue;
            if (!can_use_clearing(e.country_id, country_id, me->clearing_network_id) &&
                me->stock[static_cast<size_t>(CommodityId::GOLD)] < QTY_SCALE) continue;
            int64_t surplus = e.stock[k] - QTY_SCALE * 12LL;
            if (surplus > best_avail) {
                best_avail = surplus;
                best_seller = e.country_id;
            }
        }
        if (best_seller <= 0 || best_avail <= 0) {
            res["message"] = String::utf8("Нет доступных экспортёров на рынке (дефицит или эмбарго).");
            return res;
        }
        int64_t trade_q = std::min(qty_units, best_avail);
        CountryEcoProfile *es = get_eco_ptr(best_seller);
        bool same_fta = (me->customs_union_id > 0 && me->customs_union_id == es->customs_union_id);
        int32_t fee_bps = same_fta ? 150 : (450 + me->get_tariff_for(best_seller) / 4);
        int64_t base_c = safe_mul_div_i64(trade_q, spot_p, QTY_SCALE);
        int64_t fee_c  = safe_mul_div_i64(base_c, fee_bps, 10000LL);
        int64_t total_c = safe_add_i64(base_c, fee_c);
        if (me->treasury_cents < total_c) {
            res["message"] = String::utf8("Недостаточно средств в казне для покупки.");
            return res;
        }
        // Strict double-entry execution!
        me->treasury_cents -= total_c;
        es->treasury_cents = safe_add_i64(es->treasury_cents, base_c);
        ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, fee_c);
        ledger_transfer_commodity(best_seller, country_id, k, trade_q);
        world_market.global_traded_vol[k] = safe_add_i64(world_market.global_traded_vol[k], trade_q);
        sync_country_legacy_from_eco(country_id);
        sync_country_legacy_from_eco(best_seller);
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["qty"] = trade_q;
        res["cost_cents"] = total_c;
        res["partner_id"] = best_seller;
        res["message"] = String::utf8("Спотовая закупка выполнена.");
        return res;
    } else {
        // Sell to real counterparty with cash & no embargo
        if (me->stock[k] < qty_units) {
            res["message"] = String::utf8("Недостаточно запасов на складе для продажи.");
            return res;
        }
        int32_t best_buyer = 0;
        int64_t best_cash = 0;
        for (const auto &e : country_eco) {
            if (!e.active || e.country_id == country_id) continue;
            const CountryData *cp = get_country_ptr(e.country_id);
            if (!cp || !cp->alive) continue;
            if (is_commodity_embargoed(country_id, e.country_id, k)) continue;
            if (!can_use_clearing(country_id, e.country_id, me->clearing_network_id)) continue;
            if (e.treasury_cents > best_cash && e.stock[k] < e.storage_cap - qty_units) {
                best_cash = e.treasury_cents;
                best_buyer = e.country_id;
            }
        }
        if (best_buyer <= 0) {
            res["message"] = String::utf8("Нет доступных покупателей на мировом рынке.");
            return res;
        }
        int64_t base_c = safe_mul_div_i64(qty_units, spot_p, QTY_SCALE);
        int64_t fee_c = safe_mul_div_i64(base_c, 350LL, 10000LL);
        int64_t buyer_pay = safe_add_i64(base_c, fee_c);
        CountryEcoProfile *eb = get_eco_ptr(best_buyer);
        if (!eb || eb->treasury_cents < buyer_pay) {
            res["message"] = String::utf8("У покупателя недостаточно ликвидности.");
            return res;
        }
        eb->treasury_cents -= buyer_pay;
        me->treasury_cents = safe_add_i64(me->treasury_cents, base_c);
        ledger_audit.total_money_destroyed_cents = safe_add_i64(ledger_audit.total_money_destroyed_cents, fee_c);
        ledger_transfer_commodity(country_id, best_buyer, k, qty_units);
        world_market.global_traded_vol[k] = safe_add_i64(world_market.global_traded_vol[k], qty_units);
        sync_country_legacy_from_eco(country_id);
        sync_country_legacy_from_eco(best_buyer);
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["qty"] = qty_units;
        res["revenue_cents"] = base_c;
        res["partner_id"] = best_buyer;
        res["message"] = String::utf8("Спотовая продажа выполнена.");
        return res;
    }
}

// ============================================================================
// TWO-SIDED TRADE NEGOTIATION (SP + MP IDENTICAL QUEUE)
// ============================================================================

int32_t PixelWarSim::cmd_propose_trade_offer(int32_t actor_id, const Dictionary &d) {
    int32_t target_id = static_cast<int32_t>(d.get("target_id", 0));
    if (actor_id <= 0 || target_id <= 0 || actor_id == target_id) return -1;
    if (!get_eco_ptr(actor_id) || !get_eco_ptr(target_id)) return -1;
    if (are_at_war(actor_id, target_id)) return -1;

    uint16_t comm_id = static_cast<uint16_t>(static_cast<int32_t>(d.get("commodity_id", static_cast<int32_t>(CommodityId::FUEL))));
    if (!is_tradable_comm(comm_id)) return -1;

    TradeOffer of;
    of.id = next_trade_offer_id++;
    of.proposer_id = actor_id;
    of.target_id = target_id;
    bool actor_is_seller = static_cast<bool>(d.get("actor_is_seller", false));
    of.seller_id = actor_is_seller ? actor_id : target_id;
    of.buyer_id = actor_is_seller ? target_id : actor_id;
    of.last_editor_id = actor_id;
    of.round = 1;
    of.kind = static_cast<TradeDealKind>(std::clamp(static_cast<int32_t>(d.get("kind", 0)), 0, 3));
    of.commodity_id = comm_id;
    of.qty_per_day = std::clamp<int64_t>(static_cast<int64_t>(d.get("qty", QTY_SCALE * 10LL)), QTY_SCALE, QTY_SCALE * 5000LL);
    of.is_one_shot = static_cast<bool>(d.get("is_one_shot", false));
    of.barter_commodity_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(d.get("barter_commodity_id", 0)), 0, static_cast<int32_t>(COMMODITY_COUNT) - 1));
    of.barter_qty = std::max<int64_t>(0, static_cast<int64_t>(d.get("barter_qty", 0)));
    of.arms_unit_type = String(d.get("arms_unit_type", "")).utf8().get_data();
    of.arms_unit_count = std::clamp(static_cast<int32_t>(d.get("arms_unit_count", 0)), 0, 10);

    int64_t spot = std::max<int64_t>(20LL, world_market.spot_price_cents[comm_id]);
    int64_t req_price = static_cast<int64_t>(d.get("unit_price_cents", spot));
    of.unit_price_cents = std::clamp(req_price, std::max<int64_t>(10LL, (spot * 4LL) / 10LL), (spot * 25LL) / 10LL);
    of.duration_days = std::clamp(static_cast<int32_t>(d.get("duration_days", 90)), 0, 730);
    of.pay_mode = static_cast<TradePayMode>(std::clamp(static_cast<int32_t>(d.get("pay_mode", 1)), 0, 3));
    of.clearing_network_id = std::clamp(static_cast<int32_t>(d.get("clearing_network_id", 1)), 0, 2);
    of.incoterm = static_cast<TradeIncoterm>(std::clamp(static_cast<int32_t>(d.get("incoterm", 0)), 0, 2));
    of.parallel_broker_id = static_cast<int32_t>(d.get("parallel_broker_id", 0));
    of.status = OfferStatus::PENDING;
    of.created_day = total_sim_days;
    of.expires_day = total_sim_days + 25;

    int32_t oid = of.id;
    trade_offers.push_back(std::move(of));
    geo_net_version++;
    geo_net_dirty = true;

    // If target is AI (not human-controlled), evaluate immediately through same negotiation pipeline!
    CountryData *tc = get_country_ptr(target_id);
    if (tc && !is_human_controlled(target_id) && !static_cast<bool>(d.get("defer_ai_reply", false))) {
        TradeOffer &ref = trade_offers.back();
        double rel = get_relations_internal(actor_id, target_id);
        int64_t sp = std::max<int64_t>(20LL, world_market.spot_price_cents[ref.commodity_id]);
        bool embargoed = is_commodity_embargoed(ref.seller_id, ref.buyer_id, ref.commodity_id) && ref.parallel_broker_id <= 0;
        if (embargoed || rel < -55.0) {
            ref.status = OfferStatus::REJECTED;
        } else if (ref.kind == TradeDealKind::BARTER) {
            int64_t v_give = safe_mul_div_i64(ref.qty_per_day, sp, QTY_SCALE);
            int64_t v_get = is_valid_comm(ref.barter_commodity_id)
                ? safe_mul_div_i64(ref.barter_qty, world_market.spot_price_cents[ref.barter_commodity_id], QTY_SCALE) : 0;
            bool fair = (ref.seller_id == target_id) ? (v_get * 100 >= v_give * 88) : (v_give * 100 >= v_get * 88);
            if (fair) cmd_respond_trade_offer(target_id, oid, true);
            else {
                ref.barter_qty = std::max<int64_t>(QTY_SCALE, safe_mul_div_i64(v_give, QTY_SCALE, std::max<int64_t>(20LL, world_market.spot_price_cents[ref.barter_commodity_id])));
                ref.status = OfferStatus::COUNTERED;
                ref.last_editor_id = target_id;
                ref.round++;
            }
        } else {
            bool ai_sells = (ref.seller_id == target_id);
            bool good_price = ai_sells ? (ref.unit_price_cents * 100 >= sp * (rel >= 20 ? 85 : 95))
                                       : (ref.unit_price_cents * 100 <= sp * (rel >= 20 ? 115 : 105));
            if (good_price) {
                cmd_respond_trade_offer(target_id, oid, true);
            } else {
                // Counteroffer with fair market-adjusted price!
                ref.unit_price_cents = ai_sells ? (sp * 104LL) / 100LL : (sp * 96LL) / 100LL;
                ref.status = OfferStatus::COUNTERED;
                ref.last_editor_id = target_id;
                ref.round++;
            }
        }
    }
    return oid;
}

bool PixelWarSim::cmd_counter_trade_offer(int32_t actor_id, int32_t offer_id, const Dictionary &d) {
    for (auto &of : trade_offers) {
        if (of.id != offer_id) continue;
        if (of.status != OfferStatus::PENDING && of.status != OfferStatus::COUNTERED) return false;
        if (actor_id != of.proposer_id && actor_id != of.target_id) return false;

        int64_t spot = std::max<int64_t>(20LL, world_market.spot_price_cents[of.commodity_id]);
        if (d.has("unit_price_cents")) {
            of.unit_price_cents = std::clamp<int64_t>(static_cast<int64_t>(d["unit_price_cents"]), (spot * 4LL) / 10LL, (spot * 25LL) / 10LL);
        }
        if (d.has("qty")) {
            of.qty_per_day = std::clamp<int64_t>(static_cast<int64_t>(d["qty"]), QTY_SCALE, QTY_SCALE * 5000LL);
        }
        if (d.has("duration_days")) {
            of.duration_days = std::clamp(static_cast<int32_t>(d["duration_days"]), 0, 730);
        }
        if (d.has("pay_mode")) {
            of.pay_mode = static_cast<TradePayMode>(std::clamp(static_cast<int32_t>(d["pay_mode"]), 0, 3));
        }
        if (d.has("barter_qty")) {
            of.barter_qty = std::max<int64_t>(QTY_SCALE, static_cast<int64_t>(d["barter_qty"]));
        }
        of.last_editor_id = actor_id;
        of.round++;
        of.status = OfferStatus::COUNTERED;
        of.expires_day = total_sim_days + 25;
        geo_net_version++;
        geo_net_dirty = true;
        return true;
    }
    return false;
}

Dictionary PixelWarSim::cmd_respond_trade_offer(int32_t actor_id, int32_t offer_id, bool accept) {
    Dictionary res;
    res["ok"] = false;
    for (auto &of : trade_offers) {
        if (of.id != offer_id) continue;
        if (of.status != OfferStatus::PENDING && of.status != OfferStatus::COUNTERED) {
            res["message"] = String::utf8("Предложение уже закрыто.");
            return res;
        }
        if (actor_id != of.proposer_id && actor_id != of.target_id) {
            res["message"] = String::utf8("Нет прав на ответ по сделке.");
            return res;
        }
        if (!accept) {
            of.status = OfferStatus::REJECTED;
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8("Торговое предложение отклонено.");
            return res;
        }

        CountryEcoProfile *es = get_eco_ptr(of.seller_id);
        CountryEcoProfile *eb = get_eco_ptr(of.buyer_id);
        if (!es || !eb || are_at_war(of.seller_id, of.buyer_id)) {
            of.status = OfferStatus::REJECTED;
            res["message"] = String::utf8("Сделка невозможна (война или сторона недоступна).");
            return res;
        }

        // Handle ONE-SHOT deal immediately (arms export, one-shot barter, or one-shot cargo)
        if (of.is_one_shot || of.kind == TradeDealKind::ARMS_EXPORT) {
            int64_t qty = std::min(of.qty_per_day, es->stock[of.commodity_id]);
            int64_t total_c = safe_mul_div_i64(qty, of.unit_price_cents, QTY_SCALE);
            if (of.kind == TradeDealKind::BARTER && is_valid_comm(of.barter_commodity_id)) {
                if (qty <= 0 || eb->stock[of.barter_commodity_id] < of.barter_qty) {
                    res["message"] = String::utf8("Недостаточно товаров для бартерного обмена.");
                    return res;
                }
                ledger_transfer_commodity(of.seller_id, of.buyer_id, of.commodity_id, qty);
                ledger_transfer_commodity(of.buyer_id, of.seller_id, of.barter_commodity_id, of.barter_qty);
            } else if (of.pay_mode == TradePayMode::PHYSICAL_GOLD) {
                uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
                int64_t gneed = std::max<int64_t>(1LL, safe_mul_div_i64(total_c, QTY_SCALE, std::max<int64_t>(100LL, world_market.spot_price_cents[gk])));
                if (qty <= 0 || eb->stock[gk] < gneed) {
                    res["message"] = String::utf8("Недостаточно физического золота для расчёта.");
                    return res;
                }
                ledger_transfer_commodity(of.buyer_id, of.seller_id, gk, gneed);
                ledger_transfer_commodity(of.seller_id, of.buyer_id, of.commodity_id, qty);
            } else {
                if (qty <= 0 || eb->treasury_cents < total_c) {
                    res["message"] = String::utf8("Недостаточно товара у продавца или казны у покупателя.");
                    return res;
                }
                ledger_transfer_money(of.buyer_id, of.seller_id, total_c);
                ledger_transfer_commodity(of.seller_id, of.buyer_id, of.commodity_id, qty);
            }
            // Optional ready military units transfer (real deduction from seller's units!)
            if (of.kind == TradeDealKind::ARMS_EXPORT && !of.arms_unit_type.empty() && of.arms_unit_count > 0) {
                int32_t moved = 0;
                const CountryData *cb = get_country_ptr(of.buyer_id);
                // Precompute coastal water spawn for naval units so ships NEVER spawn in inland capitals!
                Vector2 naval_port_w(-1.0f, -1.0f);
                bool checked_naval_port = false;
                for (UnitData &u : units.dense()) {
                    if (moved >= of.arms_unit_count) break;
                    if (u.country_id == of.seller_id && u.type_id == of.arms_unit_type && u.hp > 50.0f && !u.in_combat) {
                        if (u.domain == 2 && cb) {
                            if (!checked_naval_port) {
                                checked_naval_port = true;
                                naval_port_w = find_country_naval_water_spawn(of.buyer_id, cb->cap_x, cb->cap_y);
                            }
                            if (naval_port_w.x < 0.0f || naval_port_w.y < 0.0f) {
                                // Landlocked buyer has no sea access: do not strand ship on dry land!
                                continue;
                            }
                        }
                        u.country_id = of.buyer_id;
                        u.garrison_base_id = 0;
                        u.heading_to_base_id = 0;
                        u.embarked_ship_id = 0;
                        u.lasso_order_id = 0;
                        u.naval_mission = 0;
                        u.air_mission = 0;
                        u.path_waypoints.clear();
                        u.combat_state = static_cast<uint8_t>(UnitCombatState::IDLE);
                        if (cb) {
                            Vector2 sp = (u.domain == 2)
                                ? find_free_spawn_cell_spiral(of.buyer_id, 2, naval_port_w.x, naval_port_w.y, 2.2f)
                                : find_free_spawn_cell_spiral(of.buyer_id, u.domain, cb->cap_x, cb->cap_y, 2.0f);
                            u.x = sp.x; u.y = sp.y; u.target_x = sp.x; u.target_y = sp.y;
                        }
                        moved++;
                    }
                }
            }
            of.status = OfferStatus::ACCEPTED;
            int64_t spot = std::max<int64_t>(20LL, world_market.spot_price_cents[of.commodity_id]);
            int32_t discount_mag = (of.unit_price_cents < spot) ? 140 : 80;
            record_diplomatic_action(of.seller_id, of.buyer_id, DiploActionType::TRADE_DEAL_FAVORABLE, discount_mag, 0);
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8("Разовая торговая сделка выполнена.");
            return res;
        }

        // Ongoing TradeContract creation
        TradeContract tc;
        tc.id = next_trade_contract_id++;
        tc.seller_id = of.seller_id;
        tc.buyer_id = of.buyer_id;
        tc.kind = of.kind;
        tc.commodity_id = of.commodity_id;
        tc.qty_per_day = of.qty_per_day;
        tc.barter_commodity_id = of.barter_commodity_id;
        tc.barter_qty = of.barter_qty;
        tc.unit_price_cents = of.unit_price_cents;
        tc.days_remaining = (of.duration_days <= 0) ? -1 : of.duration_days;
        tc.pay_mode = of.pay_mode;
        tc.clearing_network_id = of.clearing_network_id;
        tc.incoterm = of.incoterm;
        tc.parallel_broker_id = of.parallel_broker_id;
        tc.active = true;

        // Prepay escrow (locks 15 days upfront from buyer into contract escrow, zero leak!)
        if (tc.pay_mode == TradePayMode::PREPAY) {
            int64_t up = safe_mul_div_i64(tc.qty_per_day * 15LL, tc.unit_price_cents, QTY_SCALE);
            int64_t lock = std::min(eb->treasury_cents, up);
            if (lock > 0) {
                eb->treasury_cents -= lock;
                tc.prepaid_escrow_cents = lock;
                sync_country_legacy_from_eco(tc.buyer_id);
            }
        }

        // Physical route selection: check existing Stage 2 maritime route first, else overland corridor!
        int32_t linked_sea = 0;
        for (const auto &kv : maritime_trade_routes) {
            if (!kv.second.active) continue;
            if ((kv.second.owner_id == tc.seller_id && kv.second.partner_country_id == tc.buyer_id) ||
                (kv.second.owner_id == tc.buyer_id && kv.second.partner_country_id == tc.seller_id)) {
                linked_sea = kv.first;
                break;
            }
        }
        if (tc.parallel_broker_id > 0) {
            tc.route_mode = 2;
            const CountryData *cs = get_country_ptr(tc.seller_id);
            const CountryData *cm = get_country_ptr(tc.parallel_broker_id);
            const CountryData *cb = get_country_ptr(tc.buyer_id);
            if (cs && cm && cb) {
                tc.corridor_waypoints = {Vector2(cs->cap_x, cs->cap_y), Vector2(cm->cap_x, cm->cap_y), Vector2(cb->cap_x, cb->cap_y)};
            }
        } else if (linked_sea > 0) {
            tc.route_mode = 0;
            tc.maritime_route_id = linked_sea;
        } else if (find_overland_transit_path(tc.seller_id, tc.buyer_id, tc.transit_countries, tc.corridor_waypoints)) {
            tc.route_mode = 1;
        } else {
            // Maritime corridor between coastal ports (even without dedicated Stage 2 trade ship yet, uses maritime lane!)
            tc.route_mode = 0;
            const CountryData *cs = get_country_ptr(tc.seller_id);
            const CountryData *cb = get_country_ptr(tc.buyer_id);
            if (cs && cb) tc.corridor_waypoints = {Vector2(cs->cap_x, cs->cap_y), Vector2(cb->cap_x, cb->cap_y)};
        }

        if (tc.kind == TradeDealKind::TRANSIT_RIGHT) {
            CountryEcoProfile *es_p = get_eco_ptr(tc.seller_id);
            if (es_p) {
                auto &v = es_p->transit_closed_for;
                v.erase(std::remove(v.begin(), v.end(), tc.buyer_id), v.end());
            }
        }

        int32_t cid_new = tc.id;
        trade_contracts.push_back(std::move(tc));
        of.status = OfferStatus::ACCEPTED;

        int64_t spot = std::max<int64_t>(20LL, world_market.spot_price_cents[of.commodity_id]);
        int32_t discount_mag = (of.unit_price_cents < (spot * 92LL) / 100LL) ? 150 : 90;
        record_diplomatic_action(of.seller_id, of.buyer_id, DiploActionType::TRADE_DEAL_FAVORABLE, discount_mag, 0);

        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["contract_id"] = cid_new;
        res["message"] = String::utf8(("Подписан торговый контракт #" + std::to_string(cid_new)).c_str());
        return res;
    }
    res["message"] = String::utf8("Предложение не найдено.");
    return res;
}

bool PixelWarSim::cmd_cancel_trade_contract(int32_t actor_id, int32_t contract_id) {
    for (auto &tc : trade_contracts) {
        if (tc.id != contract_id || !tc.active) continue;
        if (actor_id != tc.seller_id && actor_id != tc.buyer_id) return false;
        int32_t other = (actor_id == tc.seller_id) ? tc.buyer_id : tc.seller_id;
        // Return prepaid escrow & in-transit cargo safely (zero leak!)
        if (tc.prepaid_escrow_cents > 0) {
            if (CountryEcoProfile *eb = get_eco_ptr(tc.buyer_id)) {
                eb->treasury_cents = safe_add_i64(eb->treasury_cents, tc.prepaid_escrow_cents);
                sync_country_legacy_from_eco(tc.buyer_id);
            }
            tc.prepaid_escrow_cents = 0;
        }
        if (tc.cargo_in_transit_qty > 0) {
            if (CountryEcoProfile *es = get_eco_ptr(tc.seller_id)) {
                es->stock[tc.commodity_id] = safe_add_i64(es->stock[tc.commodity_id], tc.cargo_in_transit_qty);
                sync_country_legacy_from_eco(tc.seller_id);
            }
            tc.cargo_in_transit_qty = 0;
        }
        // Early cancellation penalty (small penalty transfer + diplomatic hit!)
        if (tc.days_remaining > 10) {
            int64_t pen = safe_mul_div_i64(tc.qty_per_day * 3LL, tc.unit_price_cents, QTY_SCALE);
            CountryEcoProfile *ea = get_eco_ptr(actor_id);
            int64_t actual_pen = ea ? std::min(ea->treasury_cents / 5LL, pen) : 0;
            if (actual_pen > 0) ledger_transfer_money(actor_id, other, actual_pen);
            record_diplomatic_action(actor_id, other, DiploActionType::TRADE_CONTRACT_BROKEN, 100, DCTX_PACT_VIOLATION);
        }
        tc.active = false;
        geo_net_version++;
        geo_net_dirty = true;
        return true;
    }
    return false;
}

// ============================================================================
// DOMESTIC & EXTERNAL LOANS, RESTRUCTURING & DEFAULT
// ============================================================================

Dictionary PixelWarSim::cmd_take_domestic_loan(int32_t country_id, int64_t amount_cents, int32_t term_days, bool monetize_cb) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep || amount_cents <= 0) {
        res["message"] = String::utf8("Некорректные параметры внутреннего займа.");
        return res;
    }
    term_days = std::clamp(term_days, 60, 730);
    if (!monetize_cb) {
        if (ep->domestic_credit_pool_cents < amount_cents) {
            res["message"] = String::utf8("Недостаточно средств во внутреннем кредитном пуле банков.");
            return res;
        }
        // Exact double-entry transfer: domestic_credit_pool -> treasury!
        ep->domestic_credit_pool_cents -= amount_cents;
        ep->treasury_cents = safe_add_i64(ep->treasury_cents, amount_cents);
        ep->domestic_debt_cents = safe_add_i64(ep->domestic_debt_cents, amount_cents);
    } else {
        // Central bank monetization creates money (ledger-accounted) and raises inflation sharply!
        ledger_add_money(country_id, amount_cents);
        ep->domestic_debt_cents = safe_add_i64(ep->domestic_debt_cents, amount_cents);
        ep->inflation_bps = std::min(4800, ep->inflation_bps + 220);
        ep->credit_rating = std::max(100, ep->credit_rating - 35);
    }

    LoanContract ln;
    ln.id = next_loan_id++;
    ln.lender_id = country_id;
    ln.borrower_id = country_id;
    ln.proposer_id = country_id;
    ln.is_domestic = true;
    ln.principal_cents = amount_cents;
    ln.remaining_principal_cents = amount_cents;
    ln.rate_bps = ep->domestic_rate_bps;
    ln.term_days = term_days;
    ln.days_remaining = term_days;
    ln.repay_mode = LoanRepayMode::ANNUITY;
    ln.status = LoanStatus::ACTIVE;
    ln.created_day = total_sim_days;

    int32_t lid = ln.id;
    loan_contracts.push_back(ln);
    sync_country_legacy_from_eco(country_id);
    geo_net_version++;
    geo_net_dirty = true;
    res["ok"] = true;
    res["loan_id"] = lid;
    res["rate_bps"] = ln.rate_bps;
    res["message"] = String::utf8("Размещён выпуск гособлигаций / внутренний кредит.");
    return res;
}

Dictionary PixelWarSim::cmd_repay_loan_early(int32_t country_id, int32_t loan_id, int64_t pay_cents) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *eb = get_eco_ptr(country_id);
    if (!eb || pay_cents <= 0) return res;
    for (auto &ln : loan_contracts) {
        if (ln.id != loan_id || ln.borrower_id != country_id) continue;
        if (ln.status != LoanStatus::ACTIVE && ln.status != LoanStatus::ARREARS && ln.status != LoanStatus::RESTRUCTURED) continue;
        int64_t owed = safe_add_i64(ln.remaining_principal_cents, ln.accrued_interest_cents);
        int64_t pay = std::min({pay_cents, owed, eb->treasury_cents});
        if (pay <= 0) {
            res["message"] = String::utf8("Недостаточно средств для погашения.");
            return res;
        }
        int64_t int_part = std::min(pay, ln.accrued_interest_cents);
        int64_t prin_part = pay - int_part;

        if (ln.is_domestic) {
            eb->treasury_cents -= pay;
            eb->domestic_credit_pool_cents = safe_add_i64(eb->domestic_credit_pool_cents, pay);
            eb->domestic_debt_cents = std::max<int64_t>(0, eb->domestic_debt_cents - prin_part);
        } else if (ln.source_fund_id > 0) {
            for (auto &fn : economic_funds) {
                if (fn.id == ln.source_fund_id) {
                    eb->treasury_cents -= pay;
                    fn.cash_cents = safe_add_i64(fn.cash_cents, pay);
                    break;
                }
            }
        } else {
            if (!ledger_transfer_money(country_id, ln.lender_id, pay)) return res;
        }
        ln.accrued_interest_cents -= int_part;
        ln.remaining_principal_cents -= prin_part;
        if (ln.remaining_principal_cents <= 0 && ln.accrued_interest_cents <= 0) {
            ln.status = LoanStatus::PAID_OFF;
            eb->credit_rating = std::min(980, eb->credit_rating + 15);
        }
        sync_country_legacy_from_eco(country_id);
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["paid_cents"] = pay;
        res["remaining_cents"] = safe_add_i64(ln.remaining_principal_cents, ln.accrued_interest_cents);
        res["message"] = String::utf8("Досрочное погашение выполнено.");
        return res;
    }
    res["message"] = String::utf8("Кредит не найден.");
    return res;
}

int32_t PixelWarSim::cmd_propose_external_loan(int32_t actor_id, const Dictionary &d) {
    int32_t lender_id = static_cast<int32_t>(d.get("lender_id", 0));
    int32_t borrower_id = static_cast<int32_t>(d.get("borrower_id", 0));
    if (lender_id <= 0 || borrower_id <= 0 || lender_id == borrower_id) return -1;
    if (actor_id != lender_id && actor_id != borrower_id) return -1;
    if (!get_eco_ptr(lender_id) || !get_eco_ptr(borrower_id) || are_at_war(lender_id, borrower_id)) return -1;

    int64_t principal = std::clamp<int64_t>(static_cast<int64_t>(d.get("principal_cents", 20000LL)), 1000LL, 50000000LL);
    LoanContract ln;
    ln.id = next_loan_id++;
    ln.lender_id = lender_id;
    ln.borrower_id = borrower_id;
    ln.proposer_id = actor_id;
    ln.source_fund_id = static_cast<int32_t>(d.get("source_fund_id", 0));
    ln.is_domestic = false;
    ln.is_lend_lease = static_cast<bool>(d.get("is_lend_lease", false));
    ln.principal_cents = principal;
    ln.remaining_principal_cents = principal;
    ln.rate_bps = std::clamp(static_cast<int32_t>(d.get("rate_bps", 650)), 0, 3500);
    ln.term_days = std::clamp(static_cast<int32_t>(d.get("term_days", 180)), 30, 730);
    ln.days_remaining = ln.term_days;
    ln.grace_days_left = std::clamp(static_cast<int32_t>(d.get("grace_days", 0)), 0, 180);
    ln.repay_mode = static_cast<LoanRepayMode>(std::clamp(static_cast<int32_t>(d.get("repay_mode", 0)), 0, 2));
    ln.repay_commodity_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(d.get("repay_commodity_id", 0)), 0, static_cast<int32_t>(COMMODITY_COUNT) - 1));
    ln.collateral_kind = static_cast<LoanCollateralKind>(std::clamp(static_cast<int32_t>(d.get("collateral_kind", 0)), 0, 4));
    ln.collateral_amount = std::max<int64_t>(0, static_cast<int64_t>(d.get("collateral_amount", 0)));
    ln.collateral_commodity_id = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(d.get("collateral_commodity_id", 0)), 0, static_cast<int32_t>(COMMODITY_COUNT) - 1));
    ln.clearing_network_id = std::clamp(static_cast<int32_t>(d.get("clearing_network_id", 1)), 0, 2);
    ln.status = LoanStatus::OFFERED;
    ln.created_day = total_sim_days;

    int32_t lid = ln.id;
    loan_contracts.push_back(ln);
    geo_net_version++;
    geo_net_dirty = true;

    int32_t other_id = (actor_id == lender_id) ? borrower_id : lender_id;
    CountryData *oc = get_country_ptr(other_id);
    if (oc && !is_human_controlled(other_id) && !static_cast<bool>(d.get("defer_ai_reply", false))) {
        CountryEcoProfile *el = get_eco_ptr(lender_id);
        CountryEcoProfile *eb = get_eco_ptr(borrower_id);
        double rel = get_relations_internal(lender_id, borrower_id);
        if (other_id == lender_id) {
            bool can_lend = el && el->treasury_cents >= principal * 2LL && rel >= -10.0 && eb && eb->credit_rating >= 350;
            if (can_lend) cmd_respond_external_loan(other_id, lid, true);
            else if (el && el->treasury_cents >= principal && rel >= -20.0) {
                // AI lender counteroffers higher rate
                loan_contracts.back().rate_bps = std::min(2200, ln.rate_bps + 250);
                loan_contracts.back().status = LoanStatus::COUNTERED;
            } else {
                loan_contracts.back().status = LoanStatus::REJECTED;
            }
        } else {
            // AI borrower accepts favorable credit
            if (rel >= -15.0 && ln.rate_bps <= 1100) cmd_respond_external_loan(other_id, lid, true);
            else loan_contracts.back().status = LoanStatus::REJECTED;
        }
    }
    return lid;
}

bool PixelWarSim::cmd_counter_external_loan(int32_t actor_id, int32_t loan_id, const Dictionary &d) {
    for (auto &ln : loan_contracts) {
        if (ln.id != loan_id || (ln.status != LoanStatus::OFFERED && ln.status != LoanStatus::COUNTERED)) continue;
        if (actor_id != ln.lender_id && actor_id != ln.borrower_id) return false;
        if (d.has("principal_cents")) {
            ln.principal_cents = std::clamp<int64_t>(static_cast<int64_t>(d["principal_cents"]), 1000LL, 50000000LL);
            ln.remaining_principal_cents = ln.principal_cents;
        }
        if (d.has("rate_bps")) ln.rate_bps = std::clamp(static_cast<int32_t>(d["rate_bps"]), 0, 3500);
        if (d.has("term_days")) {
            ln.term_days = std::clamp(static_cast<int32_t>(d["term_days"]), 30, 730);
            ln.days_remaining = ln.term_days;
        }
        if (d.has("grace_days")) ln.grace_days_left = std::clamp(static_cast<int32_t>(d["grace_days"]), 0, 180);
        ln.status = LoanStatus::COUNTERED;
        geo_net_version++;
        geo_net_dirty = true;
        return true;
    }
    return false;
}

Dictionary PixelWarSim::cmd_respond_external_loan(int32_t actor_id, int32_t loan_id, bool accept) {
    Dictionary res;
    res["ok"] = false;
    for (auto &ln : loan_contracts) {
        if (ln.id != loan_id) continue;
        if (ln.status != LoanStatus::OFFERED && ln.status != LoanStatus::COUNTERED) {
            res["message"] = String::utf8("Заявка на кредит уже закрыта.");
            return res;
        }
        if (actor_id != ln.lender_id && actor_id != ln.borrower_id) {
            res["message"] = String::utf8("Нет прав на подписание кредита.");
            return res;
        }
        if (!accept) {
            ln.status = LoanStatus::REJECTED;
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8("Кредитное предложение отклонено.");
            return res;
        }
        // Disburse real principal from lender (treasury or fund) -> borrower (zero leak!)
        CountryEcoProfile *el = get_eco_ptr(ln.lender_id);
        CountryEcoProfile *eb = get_eco_ptr(ln.borrower_id);
        if (!el || !eb) return res;

        // Verify lender liquidity BEFORE locking borrower collateral gold!
        if (ln.source_fund_id > 0) {
            bool has_fund_cash = false;
            for (const auto &fn : economic_funds) {
                if (fn.id == ln.source_fund_id && fn.cash_cents >= ln.principal_cents) {
                    has_fund_cash = true;
                    break;
                }
            }
            if (!has_fund_cash) {
                res["message"] = String::utf8("В выбранном фонде недостаточно средств для выдачи займа.");
                return res;
            }
        } else if (el->treasury_cents < ln.principal_cents) {
            res["message"] = String::utf8("У кредитора недостаточно ликвидных средств.");
            return res;
        }

        // If collateral is CUSTODY_GOLD, move borrower's gold into custody deposit at lender!
        if (ln.collateral_kind == LoanCollateralKind::CUSTODY_GOLD && ln.collateral_amount > 0) {
            uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
            if (eb->stock[gk] < ln.collateral_amount) {
                res["message"] = String::utf8("У заёмщика недостаточно физического золота для залога.");
                return res;
            }
            eb->stock[gk] -= ln.collateral_amount;
            ForeignReserveDeposit dep;
            dep.id = next_deposit_id++;
            dep.owner_id = ln.borrower_id;
            dep.custodian_id = ln.lender_id;
            dep.is_gold = true;
            dep.amount = ln.collateral_amount;
            dep.daily_withdraw_cap = 0; // Locked as collateral until repaid!
            foreign_deposits.push_back(dep);
        }

        if (ln.source_fund_id > 0) {
            bool paid_f = false;
            for (auto &fn : economic_funds) {
                if (fn.id == ln.source_fund_id && fn.cash_cents >= ln.principal_cents) {
                    fn.cash_cents -= ln.principal_cents;
                    eb->treasury_cents = safe_add_i64(eb->treasury_cents, ln.principal_cents);
                    paid_f = true;
                    break;
                }
            }
            if (!paid_f) {
                res["message"] = String::utf8("В выбранном фонде недостаточно средств для выдачи займа.");
                return res;
            }
        } else {
            if (!ledger_transfer_money(ln.lender_id, ln.borrower_id, ln.principal_cents)) {
                res["message"] = String::utf8("У кредитора недостаточно ликвидных средств.");
                return res;
            }
        }

        ln.status = LoanStatus::ACTIVE;
        sync_country_legacy_from_eco(ln.lender_id);
        sync_country_legacy_from_eco(ln.borrower_id);
        int32_t mag = static_cast<int32_t>(std::clamp<int64_t>(ln.principal_cents / 400LL, 60LL, 250LL));
        record_diplomatic_action(ln.lender_id, ln.borrower_id, DiploActionType::LOAN_GRANTED, mag, 0);
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["loan_id"] = ln.id;
        res["message"] = String::utf8("Внешний кредит выдан и зачислен в казну заёмщика.");
        return res;
    }
    res["message"] = String::utf8("Кредит не найден.");
    return res;
}

Dictionary PixelWarSim::cmd_restructure_loan(int32_t actor_id, int32_t loan_id, int32_t extra_days, int32_t new_rate_bps, int32_t haircut_pct) {
    Dictionary res;
    res["ok"] = false;
    for (auto &ln : loan_contracts) {
        if (ln.id != loan_id) continue;
        if (ln.status != LoanStatus::ACTIVE && ln.status != LoanStatus::ARREARS && ln.status != LoanStatus::RESTRUCTURED) continue;
        if (actor_id != ln.lender_id && !ln.is_domestic) {
            // Borrower requesting restructuring from AI lender
            CountryData *lc = get_country_ptr(ln.lender_id);
            if (!lc || is_human_controlled(ln.lender_id)) {
                res["message"] = String::utf8("Реструктуризацию внешнего долга утверждает кредитор.");
                return res;
            }
            if (get_relations_internal(actor_id, ln.lender_id) < -25.0) {
                res["message"] = String::utf8("Кредитор отказал в реструктуризации долга.");
                return res;
            }
        }
        extra_days = std::clamp(extra_days, 30, 365);
        haircut_pct = std::clamp(haircut_pct, 0, 50);
        ln.days_remaining += extra_days;
        ln.term_days += extra_days;
        if (new_rate_bps >= 0) ln.rate_bps = std::clamp(new_rate_bps, 0, 2500);
        if (haircut_pct > 0) {
            int64_t cut = safe_mul_div_i64(ln.remaining_principal_cents, haircut_pct, 100LL);
            ln.remaining_principal_cents = std::max<int64_t>(0, ln.remaining_principal_cents - cut);
            if (ln.is_domestic) {
                if (CountryEcoProfile *eb = get_eco_ptr(ln.borrower_id)) {
                    eb->domestic_debt_cents = std::max<int64_t>(0, eb->domestic_debt_cents - cut);
                }
            } else {
                record_diplomatic_action(ln.lender_id, ln.borrower_id, DiploActionType::DEBT_FORGIVEN, 80 + haircut_pct * 3, 0);
            }
        }
        ln.missed_days = 0;
        ln.status = LoanStatus::RESTRUCTURED;
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["message"] = String::utf8("Долг реструктурирован.");
        return res;
    }
    res["message"] = String::utf8("Кредит не найден.");
    return res;
}

Dictionary PixelWarSim::cmd_default_loan(int32_t borrower_id, int32_t loan_id) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *eb = get_eco_ptr(borrower_id);
    CountryData *cb = get_country_ptr(borrower_id);
    if (!eb || !cb) return res;
    for (auto &ln : loan_contracts) {
        if (ln.id != loan_id || ln.borrower_id != borrower_id) continue;
        if (ln.status == LoanStatus::DEFAULTED || ln.status == LoanStatus::PAID_OFF) continue;

        ln.status = LoanStatus::DEFAULTED;
        ln.lender_has_default_claim = true;
        if (ln.is_domestic) {
            eb->domestic_debt_cents = std::max<int64_t>(0, eb->domestic_debt_cents - ln.remaining_principal_cents);
        }
        eb->default_count++;
        eb->default_cooldown_days = 365;
        eb->credit_rating = std::max(50, eb->credit_rating - 280);
        eb->financial_trust = std::max(80, eb->financial_trust - 140);
        eb->domestic_rate_bps = std::min(3500, eb->domestic_rate_bps + 450);
        cb->stability = std::max(5.0, cb->stability - 14.0);

        if (!ln.is_domestic) {
            record_diplomatic_action(borrower_id, ln.lender_id, DiploActionType::LOAN_DEFAULTED, 180, DCTX_PACT_VIOLATION);
            // Lender gains legal right to seize/freeze borrower's collateral/deposits in lender's jurisdiction!
            if (ln.collateral_kind == LoanCollateralKind::CUSTODY_GOLD && ln.collateral_amount > 0) {
                for (auto &d : foreign_deposits) {
                    if (d.owner_id == borrower_id && d.custodian_id == ln.lender_id && d.is_gold && d.amount > 0) {
                        int64_t seize = std::min(d.amount, ln.collateral_amount);
                        d.amount -= seize;
                        if (CountryEcoProfile *el = get_eco_ptr(ln.lender_id)) {
                            el->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(el->stock[static_cast<size_t>(CommodityId::GOLD)], seize);
                        }
                        break;
                    }
                }
            }
        }
        push_event("economy", "Объявлен дефолт по кредиту #" + std::to_string(ln.id) + " (" + cb->name + "): рейтинг и доверие обрушены",
                   cb->cap_x, cb->cap_y, borrower_id, ln.lender_id);
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["credit_rating"] = eb->credit_rating;
        res["domestic_rate_bps"] = eb->domestic_rate_bps;
        res["message"] = String::utf8("Объявлен дефолт. Кредитный рейтинг обрушен, кредитор получил право взыскания активов.");
        return res;
    }
    res["message"] = String::utf8("Активный кредит для дефолта не найден.");
    return res;
}

// ============================================================================
// FOREIGN RESERVES, CLEARING NETWORKS & ECONOMIC FUNDS
// ============================================================================

Dictionary PixelWarSim::cmd_deposit_foreign_reserve(int32_t owner_id, int32_t custodian_id, bool is_gold, int64_t amount) {
    Dictionary res;
    res["ok"] = false;
    if (owner_id <= 0 || custodian_id <= 0 || owner_id == custodian_id || amount <= 0) return res;
    CountryEcoProfile *eo = get_eco_ptr(owner_id);
    CountryEcoProfile *ec = get_eco_ptr(custodian_id);
    if (!eo || !ec || are_at_war(owner_id, custodian_id) || has_sanction_flag(custodian_id, owner_id, SANC_FREEZE_ASSETS)) {
        res["message"] = String::utf8("Невозможно разместить резервы в этой юрисдикции.");
        return res;
    }
    if (is_gold) {
        uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
        if (eo->stock[gk] < amount) {
            res["message"] = String::utf8("Недостаточно физического золота в домашнем хранилище.");
            return res;
        }
        // Strict unified GOLD move: Home vault -> Foreign custody (ZERO duplication!)
        eo->stock[gk] -= amount;
    } else {
        if (eo->treasury_cents < amount) {
            res["message"] = String::utf8("Недостаточно ликвидной казны для размещения депозита.");
            return res;
        }
        eo->treasury_cents -= amount;
        sync_country_legacy_from_eco(owner_id);
    }

    // Merge into existing deposit at same custodian if present
    for (auto &d : foreign_deposits) {
        if (d.owner_id == owner_id && d.custodian_id == custodian_id && d.is_gold == is_gold && d.origin_fund_id == 0) {
            d.amount = safe_add_i64(d.amount, amount);
            d.daily_withdraw_cap = std::max<int64_t>(d.daily_withdraw_cap, d.amount / 6LL);
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["deposit_id"] = d.id;
            res["message"] = String::utf8("Резервы размещены на хранении в банке-хранителе.");
            return res;
        }
    }
    ForeignReserveDeposit dep;
    dep.id = next_deposit_id++;
    dep.owner_id = owner_id;
    dep.custodian_id = custodian_id;
    dep.is_gold = is_gold;
    dep.amount = amount;
    dep.daily_withdraw_cap = std::max<int64_t>(is_gold ? (QTY_SCALE * 5LL) : 5000LL, amount / 6LL);
    dep.yield_rate_bps = ec->is_financial_hub ? 400 : 280;
    int32_t did = dep.id;
    foreign_deposits.push_back(dep);
    geo_net_version++;
    geo_net_dirty = true;
    res["ok"] = true;
    res["deposit_id"] = did;
    res["message"] = String::utf8("Открыт зарубежный депозит резервов.");
    return res;
}

Dictionary PixelWarSim::cmd_withdraw_foreign_reserve(int32_t owner_id, int32_t deposit_id, int64_t amount) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *eo = get_eco_ptr(owner_id);
    if (!eo || amount <= 0) return res;
    for (auto &d : foreign_deposits) {
        if (d.id != deposit_id || d.owner_id != owner_id || d.amount <= 0) continue;
        if (has_sanction_flag(d.custodian_id, owner_id, SANC_FREEZE_ASSETS)) {
            res["message"] = String::utf8("Вывод заблокирован санкциями страны-хранителя.");
            return res;
        }
        int64_t rem_cap = std::max<int64_t>(0, d.daily_withdraw_cap - d.withdrawn_today);
        if (d.daily_withdraw_cap == 0) {
            res["message"] = String::utf8("Депозит заблокирован в качестве залога по кредиту.");
            return res;
        }
        int64_t pull = std::min({amount, d.amount, rem_cap});
        if (pull <= 0) {
            res["message"] = String::utf8("Достигнут суточный лимит вывода резервов.");
            return res;
        }
        d.amount -= pull;
        d.withdrawn_today += pull;
        if (d.is_gold) {
            eo->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(eo->stock[static_cast<size_t>(CommodityId::GOLD)], pull);
        } else {
            eo->treasury_cents = safe_add_i64(eo->treasury_cents, pull);
            sync_country_legacy_from_eco(owner_id);
        }
        geo_net_version++;
        geo_net_dirty = true;
        res["ok"] = true;
        res["withdrawn"] = pull;
        res["remaining"] = d.amount;
        res["message"] = String::utf8("Часть зарубежных резервов возвращена домой.");
        return res;
    }
    res["message"] = String::utf8("Зарубежный депозит не найден.");
    return res;
}

bool PixelWarSim::cmd_switch_clearing_network(int32_t country_id, int32_t network_id) {
    CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return false;
    ep->clearing_network_id = std::clamp(network_id, 0, 2);
    geo_net_version++;
    geo_net_dirty = true;
    return true;
}

int32_t PixelWarSim::cmd_create_fund(int32_t owner_id, const String &name, int32_t kind, int32_t strategy,
                                     int32_t custodian_hub_id, int32_t auto_bps, int32_t voting_mode) {
    CountryEcoProfile *eo = get_eco_ptr(owner_id);
    CountryData *co = get_country_ptr(owner_id);
    if (!eo || !co) return -1;

    EconomicFund f;
    f.id = next_fund_id++;
    f.name = name.is_empty() ? std::string(fund_kind_to_ru(static_cast<FundKind>(std::clamp(kind, 0, 5)))) : std::string(name.utf8().get_data());
    f.kind = static_cast<FundKind>(std::clamp(kind, 0, 5));
    f.owner_id = owner_id;
    f.alliance_id = (f.kind == FundKind::COALITION_INTERNATIONAL) ? co->alliance_id : 0;
    f.strategy = static_cast<FundStrategy>(std::clamp(strategy, 0, 1));
    f.custodian_hub_id = custodian_hub_id;
    f.auto_contrib_bps = std::clamp(auto_bps, 0, 3000);
    f.voting_mode = static_cast<uint8_t>(std::clamp(voting_mode, 0, 1));
    f.members.push_back({owner_id, 0, false});
    if (f.alliance_id > 0 && alliances.count(f.alliance_id)) {
        for (int32_t mcid : alliances.at(f.alliance_id).members) {
            if (mcid != owner_id) f.members.push_back({mcid, 0, false});
        }
    }
    int32_t fid = f.id;
    economic_funds.push_back(std::move(f));
    geo_net_version++;
    geo_net_dirty = true;
    return fid;
}

Dictionary PixelWarSim::cmd_fund_transfer(int32_t country_id, int32_t fund_id, bool is_deposit, bool is_gold, int64_t amount) {
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *ec = get_eco_ptr(country_id);
    if (!ec || amount <= 0) return res;

    for (auto &fn : economic_funds) {
        if (fn.id != fund_id) continue;
        bool is_member = (fn.owner_id == country_id || fn.kind == FundKind::UN_RECOVERY);
        for (const auto &ms : fn.members) {
            if (ms.country_id == country_id) { is_member = true; break; }
        }
        if (is_deposit) {
            if (is_gold) {
                uint16_t gk = static_cast<uint16_t>(CommodityId::GOLD);
                if (ec->stock[gk] < amount) { res["message"] = String::utf8("Недостаточно золота для взноса."); return res; }
                ec->stock[gk] -= amount;
                fn.gold_qty = safe_add_i64(fn.gold_qty, amount);
            } else {
                if (ec->treasury_cents < amount) { res["message"] = String::utf8("Недостаточно казны для взноса."); return res; }
                ec->treasury_cents -= amount;
                fn.cash_cents = safe_add_i64(fn.cash_cents, amount);
                sync_country_legacy_from_eco(country_id);
            }
            bool found_m = false;
            int64_t val_c = is_gold ? safe_mul_div_i64(amount, world_market.spot_price_cents[static_cast<size_t>(CommodityId::GOLD)], QTY_SCALE) : amount;
            for (auto &ms : fn.members) {
                if (ms.country_id == country_id) { ms.contributed_cents = safe_add_i64(ms.contributed_cents, val_c); found_m = true; break; }
            }
            if (!found_m) fn.members.push_back({country_id, val_c, false});
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8("Средства зачислены в фонд.");
            return res;
        } else {
            // Direct withdrawal allowed only for sole national fund owner (international funds use voting tranches!)
            if (fn.owner_id != country_id || fn.alliance_id > 0 || fn.kind == FundKind::UN_RECOVERY || !is_member) {
                res["message"] = String::utf8("Из международного фонда средства выделяются только голосованием за транш.");
                return res;
            }
            if (is_gold) {
                int64_t mv = std::min(amount, fn.gold_qty);
                if (mv <= 0) { res["message"] = String::utf8("В фонде нет золота."); return res; }
                fn.gold_qty -= mv;
                ec->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(ec->stock[static_cast<size_t>(CommodityId::GOLD)], mv);
            } else {
                int64_t mv = std::min(amount, fn.cash_cents);
                if (mv <= 0) { res["message"] = String::utf8("В фонде нет средств."); return res; }
                fn.cash_cents -= mv;
                ec->treasury_cents = safe_add_i64(ec->treasury_cents, mv);
                sync_country_legacy_from_eco(country_id);
            }
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8("Средства изъяты из национального фонда в казну.");
            return res;
        }
    }
    res["message"] = String::utf8("Фонд не найден.");
    return res;
}

int32_t PixelWarSim::cmd_fund_propose_tranche(int32_t proposer_id, int32_t fund_id, int32_t recipient_id, int32_t tranche_kind, int64_t amount_cents) {
    if (proposer_id <= 0 || recipient_id <= 0 || amount_cents <= 0) return -1;
    for (auto &fn : economic_funds) {
        if (fn.id != fund_id || fn.cash_cents < amount_cents) continue;
        FundTrancheProposal p;
        p.id = next_fund_prop_id++;
        p.proposer_id = proposer_id;
        p.recipient_id = recipient_id;
        p.tranche_kind = static_cast<uint8_t>(std::clamp(tranche_kind, 0, 3));
        p.amount_cents = amount_cents;
        p.created_day = total_sim_days;
        p.expires_day = total_sim_days + 20;
        p.votes_for.push_back(proposer_id);
        int32_t pid = p.id;
        fn.proposals.push_back(std::move(p));
        // Auto-vote by AI coalition members based on relations with recipient!
        for (const auto &ms : fn.members) {
            if (ms.country_id == proposer_id || ms.frozen) continue;
            CountryData *mc = get_country_ptr(ms.country_id);
            if (mc && !is_human_controlled(ms.country_id)) {
                bool yes = (get_relations_internal(ms.country_id, recipient_id) >= -10.0) && !are_at_war(ms.country_id, recipient_id);
                cmd_fund_vote_tranche(ms.country_id, fund_id, pid, yes);
            }
        }
        // Check if single-member fund passes immediately
        cmd_fund_vote_tranche(proposer_id, fund_id, pid, true);
        geo_net_version++;
        geo_net_dirty = true;
        return pid;
    }
    return -1;
}

Dictionary PixelWarSim::cmd_fund_vote_tranche(int32_t voter_id, int32_t fund_id, int32_t prop_id, bool vote_yes) {
    Dictionary res;
    res["ok"] = false;
    for (auto &fn : economic_funds) {
        if (fn.id != fund_id) continue;
        for (auto &pr : fn.proposals) {
            if (pr.id != prop_id || pr.executed || pr.rejected) continue;
            auto &vf = pr.votes_for;
            auto &va = pr.votes_against;
            vf.erase(std::remove(vf.begin(), vf.end(), voter_id), vf.end());
            va.erase(std::remove(va.begin(), va.end(), voter_id), va.end());
            if (vote_yes) vf.push_back(voter_id);
            else va.push_back(voter_id);

            int64_t total_w = 0, yes_w = 0, no_w = 0;
            for (const auto &ms : fn.members) {
                if (ms.frozen) continue;
                int64_t w = (fn.voting_mode == 1) ? std::max<int64_t>(100LL, ms.contributed_cents) : 1LL;
                total_w += w;
                if (std::find(vf.begin(), vf.end(), ms.country_id) != vf.end()) yes_w += w;
                if (std::find(va.begin(), va.end(), ms.country_id) != va.end()) no_w += w;
            }
            if (total_w <= 0) total_w = 1;

            if (yes_w * 2 > total_w) {
                // Approved -> disburse real funds (strict conservation!)
                int64_t pay = std::min(fn.cash_cents, pr.amount_cents);
                CountryEcoProfile *er = get_eco_ptr(pr.recipient_id);
                if (pay > 0 && er) {
                    fn.cash_cents -= pay;
                    er->treasury_cents = safe_add_i64(er->treasury_cents, pay);
                    sync_country_legacy_from_eco(pr.recipient_id);
                    if (pr.tranche_kind == 1 || pr.tranche_kind == 2) {
                        // Crisis loan / Lend-lease from fund!
                        LoanContract ln;
                        ln.id = next_loan_id++;
                        ln.lender_id = (fn.owner_id > 0) ? fn.owner_id : pr.proposer_id;
                        ln.borrower_id = pr.recipient_id;
                        ln.proposer_id = pr.proposer_id;
                        ln.source_fund_id = fn.id;
                        ln.is_lend_lease = (pr.tranche_kind == 2);
                        ln.principal_cents = pay;
                        ln.remaining_principal_cents = pay;
                        ln.rate_bps = 250;
                        ln.term_days = 365;
                        ln.days_remaining = 365;
                        ln.status = LoanStatus::ACTIVE;
                        ln.created_day = total_sim_days;
                        loan_contracts.push_back(ln);
                    }
                    pr.executed = true;
                    res["executed"] = true;
                }
            } else if (no_w * 2 >= total_w) {
                pr.rejected = true;
                res["rejected"] = true;
            }
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8(pr.executed ? "Транш фонда одобрен и перечислен." : (pr.rejected ? "Транш отклонён голосованием." : "Голос учтён."));
            return res;
        }
    }
    res["message"] = String::utf8("Голосование фонда не найдено.");
    return res;
}

// ============================================================================
// ECONOMIC WARFARE: SANCTIONS, COUNTER-SANCTIONS & RF/EU ASSET FREEZE LIFECYCLE
// ============================================================================

Dictionary PixelWarSim::cmd_impose_sanctions(int32_t issuer_id, int32_t target_id, int32_t flags_in, bool is_counter, bool require_gold) {
    Dictionary res;
    res["ok"] = false;
    if (sandbox.enabled && sandbox.disable_infamy_sanctions) {
        res["message"] = String::utf8("Санкции и заморозка активов отключены правилами Песочницы.");
        return res;
    }
    if (issuer_id <= 0 || target_id <= 0 || issuer_id == target_id) return res;
    uint32_t flags = static_cast<uint32_t>(flags_in);
    if (flags == 0u) return res;

    SanctionPackage *existing = nullptr;
    for (auto &sp : sanction_packages) {
        if (sp.active && sp.issuer_id == issuer_id && sp.target_id == target_id) {
            existing = &sp;
            break;
        }
    }
    if (existing) {
        existing->flags |= flags;
        existing->is_counter_sanction = existing->is_counter_sanction || is_counter;
        existing->require_gold_payment = existing->require_gold_payment || require_gold;
        existing->days_remaining = std::max(existing->days_remaining, 365);
    } else {
        SanctionPackage sp;
        sp.id = next_sanction_id++;
        sp.issuer_id = issuer_id;
        sp.target_id = target_id;
        sp.flags = flags;
        sp.is_counter_sanction = is_counter;
        sp.require_gold_payment = require_gold;
        sp.days_remaining = 365;
        sp.active = true;
        sanction_packages.push_back(sp);
    }

    int32_t frozen_cnt = 0;
    if ((flags & SANC_FREEZE_ASSETS) != 0u) {
        // Freeze ALL foreign deposits of target_id held inside issuer_id's jurisdiction! (ZERO duplication!)
        for (auto &d : foreign_deposits) {
            if (d.owner_id == target_id && d.custodian_id == issuer_id && d.amount > 0) {
                FrozenAsset fa;
                fa.id = next_frozen_id++;
                fa.owner_id = target_id;
                fa.custodian_id = issuer_id;
                fa.asset_kind = d.is_gold ? FrozenAssetKind::GOLD : FrozenAssetKind::CASH;
                fa.principal_amount = d.amount;
                fa.origin_fund_id = d.origin_fund_id;
                fa.status = FrozenAssetStatus::FROZEN;
                fa.frozen_day = total_sim_days;
                fa.reason = is_counter ? "Зеркальные контрсанкции" : "Санкционный пакет";
                d.amount = 0; // Exact transfer from active deposit -> FrozenAsset!
                frozen_assets.push_back(std::move(fa));
                frozen_cnt++;
            }
        }
        // Also freeze target's member voting share inside issuer's funds
        for (auto &fn : economic_funds) {
            if (fn.owner_id == issuer_id) {
                for (auto &ms : fn.members) {
                    if (ms.country_id == target_id) ms.frozen = true;
                }
            }
        }
        record_diplomatic_action(issuer_id, target_id, DiploActionType::ASSETS_FROZEN, 110, 0);
    }
    if ((flags & (SANC_EMBARGO_TECH | SANC_EMBARGO_STRATEGIC | SANC_FUEL_CAP)) != 0u) {
        record_diplomatic_action(issuer_id, target_id, DiploActionType::EMBARGO_IMPOSED, 100, 0);
    }
    if ((flags & SANC_CLOSE_TRANSIT) != 0u) {
        cmd_set_trade_policy(issuer_id, -1, -1, 0, -1, 0, false, target_id, true);
    }
    if ((flags & SANC_CLEARING_CUT) != 0u) {
        if (CountryEcoProfile *et = get_eco_ptr(target_id)) {
            if (CountryEcoProfile *ei = get_eco_ptr(issuer_id)) {
                if (ei->is_financial_hub && et->clearing_network_id == 1) {
                    // Disconnect target from Global Clearing Network if a major Western/Global hub cuts them off
                    int32_t hub_cuts = 0;
                    for (const auto &sp : sanction_packages) {
                        if (sp.active && sp.target_id == target_id && (sp.flags & SANC_CLEARING_CUT)) {
                            if (const CountryEcoProfile *he = get_eco_ptr(sp.issuer_id)) {
                                if (he->is_financial_hub) hub_cuts++;
                            }
                        }
                    }
                    if (hub_cuts >= 1) et->clearing_network_id = 0; // Forces barter / gold / alternative network 2!
                }
            }
        }
    }

    geo_net_version++;
    geo_net_dirty = true;
    res["ok"] = true;
    res["frozen_count"] = frozen_cnt;
    res["message"] = String::utf8(is_counter ? "Введены зеркальные контрсанкции." : "Санкционный пакет введён в действие.");
    return res;
}

bool PixelWarSim::cmd_lift_sanctions(int32_t issuer_id, int32_t target_id) {
    bool changed = false;
    for (auto &sp : sanction_packages) {
        if (sp.active && sp.issuer_id == issuer_id && sp.target_id == target_id) {
            sp.active = false;
            changed = true;
        }
    }
    if (CountryEcoProfile *ei = get_eco_ptr(issuer_id)) {
        auto &v = ei->transit_closed_for;
        v.erase(std::remove(v.begin(), v.end(), target_id), v.end());
    }
    if (changed) {
        geo_net_version++;
        geo_net_dirty = true;
    }
    return changed;
}

Dictionary PixelWarSim::cmd_manage_frozen_asset(int32_t custodian_id, int32_t frozen_id, int32_t action,
                                                int32_t beneficiary_cid, int32_t target_fund_id) {
    // action: 1=YIELD_REDIRECT, 2=CONFISCATE, 3=UNFREEZE
    Dictionary res;
    res["ok"] = false;
    CountryEcoProfile *ec = get_eco_ptr(custodian_id);
    CountryData *cc = get_country_ptr(custodian_id);
    if (!ec || !cc) return res;

    for (auto &fa : frozen_assets) {
        if (fa.id != frozen_id || fa.custodian_id != custodian_id) continue;
        if (fa.status == FrozenAssetStatus::CONFISCATED || fa.status == FrozenAssetStatus::UNFROZEN) {
            res["message"] = String::utf8("Актив уже конфискован или разморожен.");
            return res;
        }
        int32_t owner_id = fa.owner_id;
        CountryEcoProfile *eo = get_eco_ptr(owner_id);

        if (action == 1) { // YIELD_REDIRECT -> redirect accrued & future interest to victim/recovery fund
            fa.status = FrozenAssetStatus::YIELD_REDIRECT;
            fa.yield_beneficiary_cid = (beneficiary_cid > 0) ? beneficiary_cid : custodian_id;
            fa.yield_target_fund_id = target_fund_id;
            // Immediately disburse already accrued yield (exact zero-leak transfer!)
            if (fa.accrued_yield_cents > 0) {
                int64_t y = fa.accrued_yield_cents;
                fa.accrued_yield_cents = 0;
                bool sent = false;
                if (target_fund_id > 0) {
                    for (auto &fn : economic_funds) {
                        if (fn.id == target_fund_id) { fn.cash_cents = safe_add_i64(fn.cash_cents, y); sent = true; break; }
                    }
                }
                if (!sent) {
                    if (CountryEcoProfile *eb = get_eco_ptr(fa.yield_beneficiary_cid)) {
                        eb->treasury_cents = safe_add_i64(eb->treasury_cents, y);
                        sync_country_legacy_from_eco(fa.yield_beneficiary_cid);
                        sent = true;
                    }
                }
                if (!sent) fa.accrued_yield_cents = y;
            }
            ec->financial_trust = std::max(100, ec->financial_trust - 35); // Moderate reputation hit
            record_diplomatic_action(custodian_id, owner_id, DiploActionType::YIELD_REDIRECTED, 100, 0);
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["financial_trust"] = ec->financial_trust;
            res["message"] = String::utf8("Процентный доход с замороженных активов перенаправлен в фонд восстановления.");
            return res;
        } else if (action == 2) { // CONFISCATE -> seize principal (RF/EU scenario: severe trust crash + capital flight!)
            bool has_legal_default = false;
            for (const auto &ln : loan_contracts) {
                if (ln.lender_id == custodian_id && ln.borrower_id == owner_id && ln.lender_has_default_claim) {
                    has_legal_default = true;
                    break;
                }
            }
            int64_t prin = fa.principal_amount;
            int64_t yld = fa.accrued_yield_cents;
            fa.principal_amount = 0;
            fa.accrued_yield_cents = 0;
            fa.status = FrozenAssetStatus::CONFISCATED;

            int32_t dest_cid = (beneficiary_cid > 0 && get_eco_ptr(beneficiary_cid)) ? beneficiary_cid : custodian_id;
            bool to_fund = false;
            if (target_fund_id > 0) {
                for (auto &fn : economic_funds) {
                    if (fn.id == target_fund_id) {
                        if (fa.asset_kind == FrozenAssetKind::GOLD) fn.gold_qty = safe_add_i64(fn.gold_qty, prin);
                        else fn.cash_cents = safe_add_i64(fn.cash_cents, prin);
                        if (yld > 0) fn.cash_cents = safe_add_i64(fn.cash_cents, yld);
                        to_fund = true;
                        break;
                    }
                }
            }
            if (!to_fund) {
                CountryEcoProfile *ed = get_eco_ptr(dest_cid);
                if (ed) {
                    if (fa.asset_kind == FrozenAssetKind::GOLD) {
                        ed->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(ed->stock[static_cast<size_t>(CommodityId::GOLD)], prin);
                    } else {
                        ed->treasury_cents = safe_add_i64(ed->treasury_cents, prin);
                    }
                    if (yld > 0) ed->treasury_cents = safe_add_i64(ed->treasury_cents, yld);
                    sync_country_legacy_from_eco(dest_cid);
                }
            }

            if (has_legal_default) {
                ec->financial_trust = std::max(100, ec->financial_trust - 55);
                record_diplomatic_action(custodian_id, owner_id, DiploActionType::ASSETS_CONFISCATED, 80, DCTX_DEFAULT_LEGAL);
            } else {
                // Severe global trust crash + borrowing rate spike + neutral capital flight!
                ec->financial_trust = std::max(60, ec->financial_trust - 260);
                ec->credit_rating = std::max(150, ec->credit_rating - 95);
                ec->domestic_rate_bps = std::min(3500, ec->domestic_rate_bps + 220);
                ec->global_trust = std::max(100, ec->global_trust - 140);
                record_diplomatic_action(custodian_id, owner_id, DiploActionType::ASSETS_CONFISCATED, 200, DCTX_AGGRESSIVE);
                trigger_capital_flight_from_hub(custodian_id, 60);
            }

            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["financial_trust"] = ec->financial_trust;
            res["domestic_rate_bps"] = ec->domestic_rate_bps;
            res["message"] = String::utf8("Тело актива конфисковано. Доверие к банкам хранителя упало, нейтральные страны выводят резервы.");
            return res;
        } else if (action == 3) { // UNFREEZE -> return remaining principal + yield to owner!
            if (!eo) {
                res["message"] = String::utf8("Владелец актива больше не существует.");
                return res;
            }
            int64_t prin = fa.principal_amount;
            int64_t yld = fa.accrued_yield_cents;
            fa.principal_amount = 0;
            fa.accrued_yield_cents = 0;
            fa.status = FrozenAssetStatus::UNFROZEN;
            if (fa.asset_kind == FrozenAssetKind::GOLD) {
                eo->stock[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(eo->stock[static_cast<size_t>(CommodityId::GOLD)], prin);
            } else {
                eo->treasury_cents = safe_add_i64(eo->treasury_cents, prin);
            }
            if (yld > 0) eo->treasury_cents = safe_add_i64(eo->treasury_cents, yld);
            sync_country_legacy_from_eco(owner_id);
            record_diplomatic_action(custodian_id, owner_id, DiploActionType::ASSETS_UNFROZEN, 100, 0);
            geo_net_version++;
            geo_net_dirty = true;
            res["ok"] = true;
            res["message"] = String::utf8("Активы разморожены и возвращены владельцу.");
            return res;
        }
    }
    res["message"] = String::utf8("Замороженный актив не найден.");
    return res;
}

// ============================================================================
// SNAPSHOTS FOR UI (5 TABS + PERIODIC TABLE + CORRIDORS + LEDGER AUDIT)
// ============================================================================

Array PixelWarSim::get_periodic_table_catalog() const {
    Array arr;
    const auto &cat = get_commodity_catalog();
    for (uint16_t k = 1; k < COMMODITY_COUNT; ++k) {
        const ElementDef &e = cat[k];
        Dictionary d;
        d["id"] = static_cast<int32_t>(e.id);
        d["symbol"] = String::utf8(e.symbol);
        d["name_ru"] = String::utf8(e.name_ru);
        d["period"] = static_cast<int32_t>(e.period);
        d["group"] = static_cast<int32_t>(e.group);
        d["category"] = static_cast<int32_t>(e.category);
        d["category_ru"] = String::utf8(element_category_to_ru(e.category));
        d["tier"] = static_cast<int32_t>(e.market_tier);
        d["tier_ru"] = String::utf8(market_tier_to_ru(e.market_tier));
        d["base_price_cents"] = e.base_price_cents;
        d["storage_density"] = e.storage_density;
        d["is_radioactive"] = e.is_radioactive;
        d["is_composite"] = e.is_composite;
        d["is_strategic_core"] = e.is_strategic_core;
        d["recipe_ru"] = String::utf8(e.recipe_ru);
        d["role_ru"] = String::utf8(e.role_ru);
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarSim::get_resource_strip_snapshot(int32_t country_id) const {
    Dictionary out;
    const CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return out;
    const CountryEcoProfile &e = *ep;
    const auto &cat = get_commodity_catalog();

    // Exact 10 key strategic resources in display priority order
    static constexpr uint16_t kKey10[10] = {
        static_cast<uint16_t>(CommodityId::FUEL),        // 0: Нефть / Топливо
        static_cast<uint16_t>(CommodityId::STEEL),       // 1: Сталь
        static_cast<uint16_t>(CommodityId::FOOD),        // 2: Продовольствие
        static_cast<uint16_t>(CommodityId::TECH),        // 3: Электроника / Чипы
        static_cast<uint16_t>(CommodityId::URANIUM),     // 4: Уран
        static_cast<uint16_t>(CommodityId::ARMS_CRATE),  // 5: Вооружения (ВПК)
        static_cast<uint16_t>(CommodityId::GOLD),        // 6: Золото
        static_cast<uint16_t>(CommodityId::TITANIUM),    // 7: Титан
        static_cast<uint16_t>(CommodityId::COAL_CARBON), // 8: Уголь
        static_cast<uint16_t>(CommodityId::GOODS),       // 9: Товары (ТНП)
    };
    static const char *kIcons10[10] = {
        "oil", "steel", "food", "tech", "uranium",
        "arms_crate", "gold_bar", "shield", "factory", "economy"
    };
    static const char *kShort10[10] = {
        "Топливо", "Сталь", "Еда", "Чипы", "Уран",
        "Оружие", "Золото", "Титан", "Уголь", "Товары"
    };

    Array items;
    for (int i = 0; i < 10; ++i) {
        uint16_t k = kKey10[i];
        int64_t stock = e.stock[k];
        int64_t prod = e.daily_prod[k];
        int64_t cons = e.daily_cons[k];
        int64_t army_c = e.daily_army_cons[k];
        int64_t ind_c = e.daily_ind_cons[k];
        int64_t trd_n = e.last_trade_comm_net[k];
        int64_t aid_n = e.last_aid_comm_net[k];
        int64_t net = e.daily_net[k];
        int32_t days_left = -1;
        if (net < 0) {
            days_left = static_cast<int32_t>(std::min<int64_t>(9999LL, stock / std::max<int64_t>(1LL, -net)));
        }
        Dictionary rd;
        rd["id"] = static_cast<int32_t>(k);
        rd["symbol"] = String::utf8(cat[k].symbol);
        rd["name_ru"] = String::utf8(cat[k].name_ru);
        rd["short_ru"] = String::utf8(kShort10[i]);
        rd["icon"] = String(kIcons10[i]);
        rd["stock"] = stock;
        rd["storage_cap"] = e.storage_cap;
        rd["daily_prod"] = prod;
        rd["daily_cons"] = cons;
        rd["daily_army_cons"] = army_c;
        rd["daily_ind_cons"] = ind_c;
        rd["daily_trade_net"] = trd_n;
        rd["daily_aid_net"] = aid_n;
        rd["daily_net"] = net;
        rd["days_left"] = days_left;
        rd["deficit_flag"] = static_cast<int32_t>(e.deficit_flags[k]);
        rd["spot_price_cents"] = world_market.spot_price_cents[k];
        if (k == static_cast<uint16_t>(CommodityId::FOOD)) {
            rd["food_base_prod"] = e.daily_food_base_prod;
            rd["food_farm_prod"] = e.daily_food_farm_prod;
            rd["food_civ_cons"] = e.daily_food_civ_cons;
            rd["food_army_cons"] = e.daily_food_army_cons;
            rd["food_ind_cons"] = e.daily_food_ind_cons;
        }
        items.append(rd);
    }

    bool fuel_def = e.fuel_deficit_active || (e.stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE);
    bool food_def = (e.deficit_flags[static_cast<size_t>(CommodityId::FOOD)] >= 2);
    int32_t total_farms = 0;
    for (const RegionData *rp : regions_dense) {
        if (rp && rp->owner_id == country_id) total_farms += rp->farms;
    }
    out["items"] = items;
    out["treasury_cents"] = e.treasury_cents;
    out["daily_net_cents"] = e.daily_net_cents;
    out["fuel_deficit_active"] = fuel_def;
    out["fuel_speed_pen_pct"] = fuel_def ? std::max(55, e.fuel_speed_pen_pct) : 0;
    out["fuel_combat_pen_pct"] = fuel_def ? std::max(40, e.fuel_combat_pen_pct) : 0;
    out["fuel_air_grounded"] = fuel_def;
    out["food_deficit_active"] = food_def;
    out["farms_total"] = total_farms;
    out["food_base_prod"] = e.daily_food_base_prod;
    out["food_farm_prod"] = e.daily_food_farm_prod;
    out["food_civ_cons"] = e.daily_food_civ_cons;
    out["food_army_cons"] = e.daily_food_army_cons;
    out["food_ind_cons"] = e.daily_food_ind_cons;
    return out;
}

double PixelWarSim::compute_country_eco_multipliers(const CountryData &c, const CountryEcoProfile &e,
                                                    const CountryEcoAcc &a,
                                                    double *out_mine_scale, double *out_farm_eff,
                                                    double *out_power_eff, double *out_goods_ok) const {
    double eco_mod = 1.0;
    if (c.government == "democracy") eco_mod = 1.15;
    else if (c.government == "authoritarian") eco_mod = 1.02;
    else if (c.government == "communism") eco_mod = 1.08;
    else if (c.government == "monarchy") eco_mod = 1.05;
    else if (c.government == "technocracy") eco_mod = 1.22;
    else if (c.government == "theocracy") eco_mod = 1.04;

    double mob_pct = (static_cast<double>(c.manpower + a.active_army) /
                      std::max<double>(1.0, static_cast<double>(std::max<int64_t>(1, a.pop)))) * 100.0;
    double mob_factory_mult = std::clamp(1.0 - std::max(0.0, (mob_pct - 5.5) * 0.0155), 0.58, 1.0);
    double diff_mod = c.is_ai ? get_difficulty_ai_mult() : get_difficulty_player_mult();
    double fuel_ok = (e.stock[static_cast<size_t>(CommodityId::FUEL)] > QTY_SCALE * 5LL) ? 1.0 : 0.72;
    double goods_ok = (e.stock[static_cast<size_t>(CommodityId::GOODS)] > QTY_SCALE * 10LL) ? 1.0 : 0.88;
    double infl_pen = std::clamp(1.0 - std::max(0.0, static_cast<double>(e.inflation_bps - 400) / 8000.0), 0.65, 1.0);
    double power_net = static_cast<double>(a.pow) * 6.5 - static_cast<double>(a.civ + a.mil) * 1.4;
    double power_eff = (power_net >= 0.0)
        ? (1.0 + std::min(0.10, power_net * 0.0020))
        : std::clamp(1.0 + power_net * 0.014, 0.72, 1.0);
    eco_mod *= (1.0 + get_tech_bonus(c, "industry_output")) * diff_mod * mob_factory_mult * fuel_ok * infl_pen * power_eff;

    if (out_mine_scale) *out_mine_scale = std::max(0.35, eco_mod);
    if (out_farm_eff) *out_farm_eff = 0.85 + 0.15 * eco_mod;
    if (out_power_eff) *out_power_eff = power_eff;
    if (out_goods_ok) *out_goods_ok = goods_ok;
    return eco_mod;
}

void PixelWarSim::calibrate_starting_farms() {
    if (!geo_economy_initialized) return;
    std::unordered_map<int32_t, std::vector<RegionData *>> regs_by_c;
    for (RegionData *rp : regions_dense) {
        if (rp && rp->owner_id > 0) regs_by_c[rp->owner_id].push_back(rp);
    }
    for (CountryData *cp : countries_dense) {
        if (!cp || !cp->alive) continue;
        const CountryEcoProfile *ep = get_eco_ptr(cp->id);
        auto it = regs_by_c.find(cp->id);
        if (!ep || it == regs_by_c.end() || it->second.empty()) continue;
        auto &rlist = it->second;
        std::sort(rlist.begin(), rlist.end(), [](const RegionData *a, const RegionData *b) {
            if (a->is_capital != b->is_capital) return a->is_capital > b->is_capital;
            return a->population > b->population;
        });
        int32_t rich = ep->deposit_richness[static_cast<size_t>(CommodityId::FOOD)];
        double pop_m = static_cast<double>(std::max<int64_t>(0, cp->total_population)) / 1000000.0;
        int32_t target_farms = 1;
        if (rich >= 840) {
            target_farms = std::clamp(static_cast<int32_t>(std::lround(2.0 + pop_m * 0.08)), 3, 28);
        } else if (rich >= 650) {
            target_farms = std::clamp(static_cast<int32_t>(std::lround(1.0 + pop_m * 0.025)), 2, 24);
        } else if (rich >= 480) {
            target_farms = std::clamp(static_cast<int32_t>(std::lround(1.0 + pop_m * 0.018)), 1, 6);
        } else {
            target_farms = std::clamp(static_cast<int32_t>(std::lround(pop_m * 0.03)), 0, 3);
            if (pop_m >= 15.0 && target_farms < 1) target_farms = 1;
        }
        for (RegionData *rp : rlist) rp->farms = 0;
        const size_t spread = std::min<size_t>(rlist.size(), 8);
        for (int32_t f = 0; f < target_farms; ++f) {
            rlist[static_cast<size_t>(f) % spread]->farms++;
        }
    }
}

Dictionary PixelWarSim::get_building_preview_info(int32_t country_id, int32_t region_id) const {
    Dictionary out;
    const CountryData *cp = get_country_ptr(country_id);
    const CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!cp || !ep) return out;
    const CountryData &c = *cp;
    const CountryEcoProfile &e = *ep;

    CountryEcoAcc a;
    for (const UnitData &u : units.dense()) {
        if (u.country_id != country_id || u.hp <= 0.0f) continue;
        a.unit_cnt++;
        double hp_frac = std::clamp(static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)), 0.05, 1.0);
        int64_t p_full = (u.personnel_count > 0) ? static_cast<int64_t>(u.personnel_count) : u.cached_manpower_cost;
        a.active_army += static_cast<int64_t>(std::llround(static_cast<double>(p_full) * hp_frac));
    }
    for (const RegionData *rp : regions_dense) {
        if (!rp || rp->owner_id != country_id) continue;
        const bool is_occ = (rp->core_owner_id > 0 && rp->owner_id != rp->core_owner_id);
        const double occ_m = is_occ ? 0.22 : 1.0;
        a.civ += static_cast<int32_t>(std::lround(static_cast<double>(rp->civ_factories) * occ_m));
        a.mil += static_cast<int32_t>(std::lround(static_cast<double>(rp->mil_factories) * occ_m));
        a.pow += static_cast<int32_t>(std::lround(static_cast<double>(rp->power_plants) * occ_m));
        a.pop += rp->population;
        a.core_pop += is_occ ? static_cast<int64_t>(std::llround(static_cast<double>(rp->population) * 0.15)) : rp->population;
    }

    double mine_scale = 1.0, farm_eff = 1.0, power_eff = 1.0, goods_ok = 1.0;
    double eco_mod = compute_country_eco_multipliers(c, e, a, &mine_scale, &farm_eff, &power_eff, &goods_ok);

    // Region-specific multiplier (occupied non-core regions yield 22%!)
    double reg_eff = 1.0;
    bool reg_coastal = true;
    if (const RegionData *tr = get_region_ptr(region_id)) {
        if (tr->owner_id == country_id) {
            reg_coastal = tr->is_coastal;
            if (tr->core_owner_id > 0 && tr->owner_id != tr->core_owner_id) reg_eff = 0.22;
            const int rcx = std::clamp(static_cast<int>(std::round(tr->cx)), 0, grid_w - 1);
            const int rcy = std::clamp(static_cast<int>(std::round(tr->cy)), 0, grid_h - 1);
            const size_t rc_idx = static_cast<size_t>(rcy) * static_cast<size_t>(grid_w) + static_cast<size_t>(rcx);
            if (rc_idx < cell_fallout_lvl.size() && cell_fallout_lvl[rc_idx] > 0) {
                reg_eff *= (1.0 - 0.48 * (static_cast<double>(cell_fallout_lvl[rc_idx]) / 15.0));
            }
        }
    }

    double tax_mod = (c.government == "communism") ? 1.12 : 1.0;
    double sanctions_inc_mult = 1.0;
    if (c.un_sanctions_days > 0) sanctions_inc_mult *= 0.78;
    if (c.npt_isolation_days > 0) sanctions_inc_mult *= 0.70;
    if (c.nato_sanctions_days > 0) sanctions_inc_mult *= 0.88;
    double fta_bonus = (e.customs_union_id > 0) ? 1.05 : 1.0;
    double hub_bonus = e.is_financial_hub ? (1.0 + static_cast<double>(e.financial_trust) / 8000.0) : 1.0;
    double tax_mult = std::clamp(static_cast<double>(e.tax_rate_pct) / 22.0, 0.35, 2.05);
    double gdp_per_10m = std::max(1.0, c.gdp_billions) / std::max(0.5, static_cast<double>(std::max<int64_t>(1, a.core_pop)) / 10000000.0);
    double gdp_prod_mult = std::clamp(std::pow(gdp_per_10m / 100.0, 0.38), 0.42, 1.24);
    double budget_keep = std::max(0.15, 1.0 - static_cast<double>(e.social_budget_pct + e.infra_rd_budget_pct + e.subsidy_pct) / 160.0);
    double rev_scale = gdp_prod_mult * tax_mult * tax_mod * eco_mod * goods_ok * sanctions_inc_mult * fta_bonus * hub_bonus * budget_keep * reg_eff;

    double ind_disc = std::max(0.55, 1.0 - get_tech_bonus(c, "build_cost_discount"));
    double inf_mult = 1.0 + std::max(0.0, static_cast<double>(e.inflation_bps - 250) / 10000.0);
    double speed_mult = 1.0 + get_tech_bonus(c, "industry_output") * 0.5;
    const bool free_cash = (sandbox.enabled && sandbox.infinite_treasury);
    const bool free_res = (sandbox.enabled && sandbox.infinite_resources);
    const bool inst_bld = (sandbox.enabled && sandbox.instant_build);

    auto make_entry = [&](const char *key, double base_c, double base_st, double base_w, int32_t base_d,
                          double bld_rev_w, double d_food, double d_fuel, double d_steel, double d_tung,
                          double d_uran, double d_pow, const std::string &short_ru, const std::string &tip_ru) {
        double c_tr = free_cash ? 0.0 : std::round(base_c * ind_disc * inf_mult);
        double c_st = free_res ? 0.0 : std::round(base_st * ind_disc);
        double c_w  = free_res ? 0.0 : std::round(base_w * ind_disc);
        int32_t days = inst_bld ? 0 : std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_d) / speed_mult)), 2, 45);
        double d_inc = std::round(bld_rev_w * rev_scale * 10.0) / 10.0;

        char cost_buf[128];
        if (inst_bld) {
            if (c_w > 0.5) std::snprintf(cost_buf, sizeof(cost_buf), "%.0f к. · %.0f ст. · %.0f вольфр. · мгн.", c_tr, c_st, c_w);
            else std::snprintf(cost_buf, sizeof(cost_buf), "%.0f к. · %.0f ст. · мгн.", c_tr, c_st);
        } else {
            if (c_w > 0.5) std::snprintf(cost_buf, sizeof(cost_buf), "%.0f к. · %.0f ст. · %.0f вольфр. · %d дн.", c_tr, c_st, c_w, days);
            else std::snprintf(cost_buf, sizeof(cost_buf), "%.0f к. · %.0f ст. · %d дн.", c_tr, c_st, days);
        }

        Dictionary ed;
        ed["cost_treasury"] = c_tr;
        ed["cost_steel"] = c_st;
        ed["cost_tungsten"] = c_w;
        ed["build_days"] = days;
        ed["daily_income_delta"] = d_inc;
        ed["daily_food"] = std::round(d_food * 10.0) / 10.0;
        ed["daily_fuel"] = std::round(d_fuel * 10.0) / 10.0;
        ed["daily_steel"] = std::round(d_steel * 10.0) / 10.0;
        ed["daily_tungsten"] = std::round(d_tung * 10.0) / 10.0;
        ed["daily_uranium"] = std::round(d_uran * 10.0) / 10.0;
        ed["daily_power"] = std::round(d_pow * 10.0) / 10.0;
        ed["cost_line"] = String::utf8(cost_buf);
        ed["cost_text"] = String::utf8(cost_buf);
        ed["effect_line"] = String::utf8(short_ru.c_str());
        ed["effect_text"] = String::utf8(short_ru.c_str());
        ed["tooltip"] = String::utf8(tip_ru.c_str());
        out[String(key)] = ed;
    };

    auto fmt1 = [](double v) -> std::string {
        char b[32];
        std::snprintf(b, sizeof(b), "%.1f", v);
        return std::string(b);
    };

    const double f_food = 12.0 * farm_eff * reg_eff;
    const double f_fuel = 10.0 * mine_scale * reg_eff;
    const double f_steel = 8.0 * mine_scale * reg_eff;
    const double f_iron = 9.5 * mine_scale * reg_eff;
    const double f_tung = 5.0 * mine_scale * reg_eff;
    const double f_uran = 3.5 * mine_scale * reg_eff;
    const double f_pow  = 6.5 * reg_eff;

    make_entry("housing", 90, 10, 0, 4, 1.4, 0, 0, 0, 0, 0, 0,
               "+420к жилья, +" + fmt1(1.4 * rev_scale) + " к./д",
               "Жилой квартал: +420 000 мест жилья, +" + fmt1(1.4 * rev_scale) + " дохода казны/д, +1.5% счастья, +0.8% стабильности.");
    make_entry("civ_factory", 220, 30, 0, 10, 9.5, 0, 0, 0, 0, 0, -1.4,
               "+" + fmt1(9.5 * rev_scale) + " к./д, +ВВП, товары",
               "Гражданский завод: +" + fmt1(9.5 * rev_scale) + " чистого дохода/д, +0.35 млрд ВВП, выпуск товаров (ТНП) и чипов. Потребляет 1.4 МВт энергии.");
    make_entry("power_plant", 180, 20, 0, 8, 2.2, 0, 0, 0, 0, 0, f_pow,
               "+" + fmt1(f_pow) + " эн./д, +" + fmt1(2.2 * rev_scale) + " к./д",
               "Электростанция: +" + fmt1(f_pow) + " МВт энергии/д для заводов и центрифуг, +" + fmt1(2.2 * rev_scale) + " дохода/д.");
    make_entry("infrastructure", 140, 20, 0, 6, 1.8, 0, 0, 0, 0, 0, 0,
               "+снабж., +склад, +" + fmt1(1.8 * rev_scale) + " к./д",
               "Инфраструктура: +" + fmt1(1.8 * rev_scale) + " дохода/д, +250 к складу, +лимит снабжения армии (ур. 5+ создаёт узел снабжения).");
    make_entry("oil_well", 160, 18, 0, 6, 3.6, 0, f_fuel, 0, 0, 0, 0,
               "+" + fmt1(f_fuel) + " нефти/д, +" + fmt1(3.6 * rev_scale) + " к./д",
               "Нефтяная вышка: добыча +" + fmt1(f_fuel) + " ед. топлива/д (по фактической формуле экономики) и +" + fmt1(3.6 * rev_scale) + " к./д в бюджет.");
    make_entry("steel_mine", 160, 18, 0, 6, 3.0, 0, 0, f_steel, 0, 0, 0,
               "+" + fmt1(f_steel) + " стали/д, +" + fmt1(3.0 * rev_scale) + " к./д",
               "Стальной рудник: +" + fmt1(f_iron) + " руды Fe, +" + fmt1(5.0 * mine_scale * reg_eff) + " угля, выплавка +" + fmt1(f_steel) + " стали/д и +" + fmt1(3.0 * rev_scale) + " к./д.");
    make_entry("tungsten_mine", 160, 18, 0, 6, 3.2, 0, 0, 0, f_tung, 0, 0,
               "+" + fmt1(f_tung) + " вольфр./д, +" + fmt1(3.2 * rev_scale) + " к./д",
               "Вольфрамовый рудник: +" + fmt1(f_tung) + " вольфрама/д для ПВО/ПРО, ракет и тяжёлой техники, +" + fmt1(3.2 * rev_scale) + " к./д.");
    make_entry("uranium_mine", 160, 18, 0, 6, 3.8, 0, 0, 0, 0, f_uran, 0,
               "+" + fmt1(f_uran) + " урана/д, +" + fmt1(3.8 * rev_scale) + " к./д",
               "Урановая шахта: +" + fmt1(f_uran) + " урана/д для реакторов и обогащения, +" + fmt1(3.8 * rev_scale) + " к./д.");
    make_entry("farm", 160, 18, 0, 6, 2.4, f_food, 0, 0, 0, 0, 0,
               "+" + fmt1(f_food) + " еды/д, +" + fmt1(2.4 * rev_scale) + " к./д",
               "Агрокомплекс: реальный выпуск +" + fmt1(f_food) + " продовольствия/д (напрямую поднимает баланс Еды и снимает голод) и +" + fmt1(2.4 * rev_scale) + " к./д.");
    make_entry("mil_factory", 240, 35, 0, 11, 0.0, 0, 0, 0, 0, 0, -1.4,
               "+ВПК, +2.2 лимита, +слот",
               "Военный завод: +вооружения ВПК, +2.2 к лимиту снабжения армии, слоты сборки техники. Содержание 0.65 к./д и 1.4 МВт.");
    make_entry("dockyard", 260, 40, 0, 12, 0.0, 0, 0, 0, 0, 0, 0,
               reg_coastal ? "+флот, +доход портов" : "Только прибрежн. регион",
               "Верфь (только в прибрежном регионе): постройка кораблей и БДК, +бонус к стоимости морских торговых маршрутов.");
    make_entry("nuclear_silo", 850, 120, 0, 18, 0.0, 0, 0, 0, 0, 0, 0,
               "пуск МБР, +1 МБР, +обогащ.",
               "Ядерная шахта (требует ядерные технологии): ускоряет обогащение урана, при изученной МБР сразу вооружается 1 ракетой.");
    make_entry("bunker", 170, 35, 0, 8, 0.0, 0, 0, 0, 0, 0, 0,
               "+оборона, -потери в бою",
               "Бункер / ДОТ: резко замедляет вражеский захват региона и снижает потери обороняющихся дивизий.");
    make_entry("aa_battery", 340, 40, 14, 10, 0.0, 0, 0, 0, 0, 0, 0,
               "+9% ПРО/ур., сбивает авиа",
               "ПВО / ПРО: +9% к перехвату ядерных ракет за уровень (макс. 65% с техами) и огонь по вражеской авиации.");
    make_entry("shelter", 150, 20, 0, 6, 0.0, 0, 0, 0, 0, 0, 0,
               "-8% потерь граждан/ур.",
               "Убежище ГО: снижает потери мирного населения при бомбардировках и ядерных ударах (-8% за уровень, до -72%).");
    return out;
}

void PixelWarSim::refresh_country_daily_income_preview(int32_t cid) {
    CountryData *cp = get_country_ptr(cid);
    CountryEcoProfile *ep = get_eco_ptr(cid);
    if (!cp || !ep || !cp->alive) return;
    CountryData &c = *cp;
    CountryEcoProfile &e = *ep;

    const bool at_war = !c.wars_with.empty();
    const double gdp_p10m = std::max(1.0, c.gdp_billions) /
                            std::max(0.25, static_cast<double>(std::max<int64_t>(1, c.total_population)) / 10000000.0);
    const double c_wage_m = std::clamp(std::pow(gdp_p10m / 120.0, 0.28), 0.36, 1.15);
    CountryEcoAcc a;
    for (const UnitData &u : units.dense()) {
        if (u.country_id != cid || u.hp <= 0.0f) continue;
        a.unit_cnt++;
        double field_up_m = at_war ? (u.in_combat ? 1.12 : 0.82) : 0.42;
        if (u.domain == 0 && !u.cached_is_armor) {
            field_up_m *= c_wage_m;
        }
        double base_up_m = (u.garrison_base_id > 0) ? (field_up_m * 0.55) : field_up_m;
        a.upkeep += u.cached_daily_upkeep * base_up_m;
        double hp_frac = std::clamp(static_cast<double>(u.hp) / std::max(1.0, static_cast<double>(u.max_hp)), 0.05, 1.0);
        int64_t p_full = (u.personnel_count > 0) ? static_cast<int64_t>(u.personnel_count) : u.cached_manpower_cost;
        a.active_army += static_cast<int64_t>(std::llround(static_cast<double>(p_full) * hp_frac));
    }
    for (const RegionData *rp : regions_dense) {
        if (!rp || rp->owner_id != cid) continue;
        const RegionData &r = *rp;
        double rad_i = 0.0;
        const int rcx = std::clamp(static_cast<int>(std::round(r.cx)), 0, grid_w - 1);
        const int rcy = std::clamp(static_cast<int>(std::round(r.cy)), 0, grid_h - 1);
        const size_t rc_idx = static_cast<size_t>(rcy) * static_cast<size_t>(grid_w) + static_cast<size_t>(rcx);
        if (rc_idx < cell_fallout_lvl.size() && cell_fallout_lvl[rc_idx] > 0) {
            rad_i = static_cast<double>(cell_fallout_lvl[rc_idx]) / 15.0;
        }
        const double eco_rad_m = 1.0 - 0.48 * rad_i;
        const bool is_occ = (r.core_owner_id > 0 && r.owner_id != r.core_owner_id);
        const double occ_eco_m = is_occ ? 0.22 : 1.0;
        const double occ_pop_m = is_occ ? 0.15 : 1.0;
        const double eff_m = eco_rad_m * occ_eco_m;
        a.civ += static_cast<int32_t>(std::lround(static_cast<double>(r.civ_factories) * eff_m));
        a.mil += static_cast<int32_t>(std::lround(static_cast<double>(r.mil_factories) * eff_m));
        a.infra += static_cast<int32_t>(std::lround(static_cast<double>(r.infrastructure) * occ_eco_m));
        a.pow += static_cast<int32_t>(std::lround(static_cast<double>(r.power_plants) * occ_eco_m));
        a.oil += static_cast<int32_t>(std::lround(static_cast<double>(r.oil_wells) * eff_m));
        a.steel += static_cast<int32_t>(std::lround(static_cast<double>(r.steel_mines) * eff_m));
        a.tung += static_cast<int32_t>(std::lround(static_cast<double>(r.tungsten_mines) * eff_m));
        a.uran += static_cast<int32_t>(std::lround(static_cast<double>(r.uranium_mines) * eff_m));
        a.farm += static_cast<int32_t>(std::lround(static_cast<double>(r.farms) * eff_m));
        a.house_dist += static_cast<int32_t>(std::lround(static_cast<double>(r.housing_districts) * occ_eco_m));
        a.pop += r.population;
        a.core_pop += is_occ ? static_cast<int64_t>(std::llround(static_cast<double>(r.population) * occ_pop_m)) : r.population;
        a.tax_pop += is_occ ? static_cast<int64_t>(std::llround(static_cast<double>(r.population) * occ_eco_m)) : r.population;
        a.house += r.housing_capacity;
    }

    double tax_mod = (c.government == "communism") ? 1.12 : 1.0;
    double mine_scale = 1.0, farm_eff = 1.0, power_eff = 1.0, goods_ok = 1.0;
    c.res_power = static_cast<double>(a.pow) * 6.5 - static_cast<double>(a.civ + a.mil) * 1.4;
    double eco_mod = compute_country_eco_multipliers(c, e, a, &mine_scale, &farm_eff, &power_eff, &goods_ok);

    double sanctions_inc_mult = 1.0;
    if (c.un_sanctions_days > 0) sanctions_inc_mult *= 0.78;
    if (c.npt_isolation_days > 0) sanctions_inc_mult *= 0.70;
    if (c.nato_sanctions_days > 0) sanctions_inc_mult *= 0.88;
    double fta_bonus = (e.customs_union_id > 0) ? 1.05 : 1.0;
    double hub_bonus = e.is_financial_hub ? (1.0 + static_cast<double>(e.financial_trust) / 8000.0) : 1.0;
    double tax_mult = std::clamp(static_cast<double>(e.tax_rate_pct) / 22.0, 0.35, 2.05);
    double gdp_per_10m = std::max(1.0, c.gdp_billions) / std::max(0.5, static_cast<double>(std::max<int64_t>(1, a.core_pop)) / 10000000.0);
    double gdp_prod_mult = std::clamp(std::pow(gdp_per_10m / 100.0, 0.38), 0.42, 1.24);
    double bld_rev = static_cast<double>(a.civ) * 9.5 +
                     static_cast<double>(a.house_dist) * 1.4 +
                     static_cast<double>(a.infra) * 1.8 +
                     static_cast<double>(a.pow) * 2.2 +
                     static_cast<double>(a.oil) * 3.6 +
                     static_cast<double>(a.steel) * 3.0 +
                     static_cast<double>(a.tung) * 3.2 +
                     static_cast<double>(a.uran) * 3.8 +
                     static_cast<double>(a.farm) * 2.4;
    double gross_inc_f = (bld_rev + static_cast<double>(a.tax_pop) * 0.0000016) *
                         gdp_prod_mult * tax_mult * tax_mod * eco_mod * goods_ok * sanctions_inc_mult * fta_bonus * hub_bonus +
                         c.cached_maritime_trade_income;
    int64_t gross_cents = std::max<int64_t>(0, double_to_cents(gross_inc_f));
    e.daily_tax_cents = gross_cents;

    int32_t standing_floor = std::max(8, c.oob_standing_divisions + 6);
    int32_t ind_cap = 10 + static_cast<int32_t>(std::lround(static_cast<double>(a.mil) * 2.2)) + (a.infra / 6);
    int32_t econ_cap = compute_country_econ_supply_cap(c, a.core_pop);
    int32_t sup_limit = (sandbox.enabled && sandbox.unlimited_supply_cap)
        ? 9999 : std::clamp(std::max(standing_floor, std::min(ind_cap, econ_cap)), 8, 420);
    c.cached_mil_factories = a.mil;
    c.cached_supply_limit = sup_limit;
    double eff_upkeep = (sandbox.enabled && sandbox.free_army_upkeep) ? 0.0 : (a.upkeep + static_cast<double>(a.mil) * 0.65);
    if (!(sandbox.enabled && sandbox.free_army_upkeep) && a.unit_cnt > sup_limit) {
        double excess = static_cast<double>(a.unit_cnt - sup_limit) / static_cast<double>(std::max(1, sup_limit));
        eff_upkeep *= (1.0 + excess * 2.5);
    }
    eff_upkeep *= (1.0 + static_cast<double>(e.inflation_bps) / 10000.0);
    c.cached_army_upkeep = eff_upkeep;
    int64_t budget_spend_cents = double_to_cents(eff_upkeep) +
        safe_mul_div_i64(gross_cents, static_cast<int64_t>(e.social_budget_pct + e.infra_rd_budget_pct + e.subsidy_pct), 160LL);
    e.daily_budget_spend_cents = budget_spend_cents;
    int64_t net_budget = gross_cents - budget_spend_cents;
    e.daily_net_cents = safe_add_i64(net_budget, safe_sub_i64(e.daily_trade_net_cents, e.daily_debt_service_cents));
    sync_country_legacy_from_eco(cid);
}

Dictionary PixelWarSim::get_country_economy_snapshot(int32_t country_id) const {
    Dictionary d;
    const CountryEcoProfile *ep = get_eco_ptr(country_id);
    const CountryData *cp = get_country_ptr(country_id);
    if (!ep || !cp) return d;
    const CountryEcoProfile &e = *ep;

    d["country_id"] = country_id;
    d["treasury_cents"] = e.treasury_cents;
    d["domestic_credit_pool_cents"] = e.domestic_credit_pool_cents;
    d["domestic_debt_cents"] = e.domestic_debt_cents;
    d["daily_tax_cents"] = e.daily_tax_cents;
    d["daily_budget_spend_cents"] = e.daily_budget_spend_cents;
    d["daily_trade_net_cents"] = e.daily_trade_net_cents;
    d["daily_debt_service_cents"] = e.daily_debt_service_cents;
    d["daily_net_cents"] = e.daily_net_cents;

    d["tax_rate_pct"] = e.tax_rate_pct;
    d["mil_budget_pct"] = e.mil_budget_pct;
    d["social_budget_pct"] = e.social_budget_pct;
    d["infra_rd_budget_pct"] = e.infra_rd_budget_pct;
    d["subsidy_pct"] = e.subsidy_pct;
    d["inflation_bps"] = e.inflation_bps;
    d["credit_rating"] = e.credit_rating;
    d["rating_grade"] = String::utf8(e.rating_grade());
    d["financial_trust"] = e.financial_trust;
    d["global_trust"] = e.global_trust;
    d["domestic_rate_bps"] = e.domestic_rate_bps;
    d["is_financial_hub"] = e.is_financial_hub;
    d["clearing_network_id"] = e.clearing_network_id;
    d["customs_union_id"] = e.customs_union_id;
    if (cp->alliance_id > 0 && alliances.count(cp->alliance_id) && alliances.at(cp->alliance_id).has_shared_currency()) {
        const AllianceData &ual = alliances.at(cp->alliance_id);
        d["union_currency_active"] = true;
        d["union_currency_code"] = String::utf8(ual.currency_code.c_str());
        d["union_currency_name"] = String::utf8(ual.currency_name.c_str());
        d["union_name"] = String::utf8(ual.name.c_str());
        d["union_currency_trade_bonus_pct"] = (ual.members.size() >= 2) ? 3 : 0;
        d["union_currency_fx_discount_pct"] = 50;
    } else {
        d["union_currency_active"] = false;
        d["union_currency_code"] = String("");
        d["union_currency_name"] = String("");
        d["union_name"] = String("");
        d["union_currency_trade_bonus_pct"] = 0;
        d["union_currency_fx_discount_pct"] = 0;
    }
    d["base_tariff_bps"] = e.base_tariff_bps;
    d["transit_fee_bps"] = e.transit_fee_bps;
    d["pipeline_level"] = e.pipeline_level;
    d["auto_import_deficit"] = e.auto_import_deficit;
    d["storage_cap"] = e.storage_cap;
    d["gdp_billions"] = cp->gdp_billions;
    bool fuel_def = e.fuel_deficit_active || (e.stock[static_cast<size_t>(CommodityId::FUEL)] < QTY_SCALE);
    d["fuel_deficit_active"] = fuel_def;
    d["fuel_speed_pen_pct"] = fuel_def ? std::max(55, e.fuel_speed_pen_pct) : 0;
    d["fuel_combat_pen_pct"] = fuel_def ? std::max(40, e.fuel_combat_pen_pct) : 0;
    d["fuel_air_grounded"] = fuel_def;

    // Unified GOLD breakdown (zero double counting!)
    d["gold_home_qty"] = e.stock[static_cast<size_t>(CommodityId::GOLD)];
    d["gold_foreign_qty"] = get_country_gold_foreign(country_id);
    d["gold_frozen_qty"] = get_country_gold_frozen(country_id);
    d["gold_fund_qty"] = get_country_gold_in_funds(country_id);
    d["cash_foreign_cents"] = get_country_cash_foreign(country_id);
    d["cash_frozen_cents"] = get_country_cash_frozen(country_id);

    PackedInt64Array stocks, prods, conss, nets, prices, gres, army_c, ind_c, trd_n, aid_n;
    PackedInt32Array richness, deficits, bans;
    stocks.resize(COMMODITY_COUNT); prods.resize(COMMODITY_COUNT);
    conss.resize(COMMODITY_COUNT); nets.resize(COMMODITY_COUNT);
    prices.resize(COMMODITY_COUNT); gres.resize(COMMODITY_COUNT);
    army_c.resize(COMMODITY_COUNT); ind_c.resize(COMMODITY_COUNT);
    trd_n.resize(COMMODITY_COUNT); aid_n.resize(COMMODITY_COUNT);
    richness.resize(COMMODITY_COUNT); deficits.resize(COMMODITY_COUNT); bans.resize(COMMODITY_COUNT);
    for (size_t k = 0; k < COMMODITY_COUNT; ++k) {
        stocks[k] = e.stock[k];
        prods[k] = e.daily_prod[k];
        conss[k] = e.daily_cons[k];
        nets[k] = e.daily_net[k];
        army_c[k] = e.daily_army_cons[k];
        ind_c[k] = e.daily_ind_cons[k];
        trd_n[k] = e.last_trade_comm_net[k];
        aid_n[k] = e.last_aid_comm_net[k];
        prices[k] = world_market.spot_price_cents[k];
        gres[k] = world_market.global_reserves[k];
        richness[k] = e.deposit_richness[k];
        deficits[k] = e.deficit_flags[k];
        bans[k] = e.export_ban[k];
    }
    d["stocks"] = stocks;
    d["daily_prod"] = prods;
    d["daily_cons"] = conss;
    d["daily_net"] = nets;
    d["daily_army_cons"] = army_c;
    d["daily_ind_cons"] = ind_c;
    d["daily_trade_net"] = trd_n;
    d["daily_aid_net"] = aid_n;
    d["spot_prices"] = prices;
    d["global_reserves"] = gres;
    d["richness"] = richness;
    d["deficits"] = deficits;
    d["export_bans"] = bans;
    return d;
}

Dictionary PixelWarSim::get_world_market_snapshot(int32_t viewer_cid) const {
    Dictionary out;
    const auto &cat = get_commodity_catalog();
    const auto &active_ids = get_active_market_commodity_ids();
    const CountryEcoProfile *ev = get_eco_ptr(viewer_cid);

    Array items;
    for (uint16_t k : active_ids) {
        Dictionary it;
        it["id"] = static_cast<int32_t>(k);
        it["symbol"] = String::utf8(cat[k].symbol);
        it["name_ru"] = String::utf8(cat[k].name_ru);
        it["tier"] = static_cast<int32_t>(cat[k].market_tier);
        it["category"] = static_cast<int32_t>(cat[k].category);
        it["is_strategic_core"] = cat[k].is_strategic_core;
        int64_t p = world_market.spot_price_cents[k];
        int64_t pp = std::max<int64_t>(1LL, world_market.prev_price_cents[k]);
        it["price_cents"] = p;
        it["base_price_cents"] = cat[k].base_price_cents;
        it["pct_change"] = (static_cast<double>(p - pp) * 100.0) / static_cast<double>(pp);
        it["supply"] = world_market.global_supply[k];
        it["demand"] = world_market.global_demand[k];
        it["reserves"] = world_market.global_reserves[k];
        it["traded_vol"] = world_market.global_traded_vol[k];
        it["my_stock"] = ev ? ev->stock[k] : 0LL;
        it["my_net"] = ev ? ev->daily_net[k] : 0LL;
        it["my_ban"] = ev ? (ev->export_ban[k] != 0u) : false;
        items.append(it);
    }
    out["items"] = items;

    Array unions_arr;
    for (const auto &cu : customs_unions) {
        Dictionary ud;
        ud["id"] = cu.id;
        ud["name"] = String::utf8(cu.name.c_str());
        ud["leader_id"] = cu.leader_id;
        ud["external_tariff_bps"] = cu.external_tariff_bps;
        ud["member_count"] = static_cast<int32_t>(cu.members.size());
        unions_arr.append(ud);
    }
    out["customs_unions"] = unions_arr;
    out["my_customs_union_id"] = ev ? ev->customs_union_id : 0;
    out["base_tariff_bps"] = ev ? ev->base_tariff_bps : 500;
    out["transit_fee_bps"] = ev ? ev->transit_fee_bps : 350;
    out["pipeline_level"] = ev ? ev->pipeline_level : 1;
    return out;
}

Dictionary PixelWarSim::get_trade_offers_and_contracts(int32_t country_id) const {
    Dictionary out;
    const auto &cat = get_commodity_catalog();
    Array offers_arr, contracts_arr;

    for (const auto &of : trade_offers) {
        if (of.status != OfferStatus::PENDING && of.status != OfferStatus::COUNTERED) continue;
        if (of.proposer_id != country_id && of.target_id != country_id) continue;
        Dictionary d;
        d["id"] = of.id;
        d["proposer_id"] = of.proposer_id;
        d["target_id"] = of.target_id;
        d["seller_id"] = of.seller_id;
        d["buyer_id"] = of.buyer_id;
        d["last_editor_id"] = of.last_editor_id;
        d["round"] = of.round;
        d["kind"] = static_cast<int32_t>(of.kind);
        d["commodity_id"] = static_cast<int32_t>(of.commodity_id);
        d["commodity_name"] = String::utf8(cat[of.commodity_id].name_ru);
        d["qty"] = of.qty_per_day;
        d["is_one_shot"] = of.is_one_shot;
        d["barter_commodity_id"] = static_cast<int32_t>(of.barter_commodity_id);
        d["barter_commodity_name"] = is_valid_comm(of.barter_commodity_id) ? String::utf8(cat[of.barter_commodity_id].name_ru) : String("");
        d["barter_qty"] = of.barter_qty;
        d["unit_price_cents"] = of.unit_price_cents;
        d["duration_days"] = of.duration_days;
        d["pay_mode"] = static_cast<int32_t>(of.pay_mode);
        d["incoterm"] = static_cast<int32_t>(of.incoterm);
        d["parallel_broker_id"] = of.parallel_broker_id;
        d["status"] = static_cast<int32_t>(of.status);
        d["expires_in"] = std::max(0, of.expires_day - total_sim_days);
        const CountryData *cs = get_country_ptr(of.seller_id);
        const CountryData *cb = get_country_ptr(of.buyer_id);
        d["seller_name"] = String::utf8(cs ? cs->name.c_str() : "?");
        d["buyer_name"] = String::utf8(cb ? cb->name.c_str() : "?");
        offers_arr.append(d);
    }

    for (const auto &tc : trade_contracts) {
        if (!tc.active) continue;
        if (country_id > 0 && tc.seller_id != country_id && tc.buyer_id != country_id && tc.parallel_broker_id != country_id) continue;
        Dictionary d;
        d["id"] = tc.id;
        d["seller_id"] = tc.seller_id;
        d["buyer_id"] = tc.buyer_id;
        const CountryData *cs = get_country_ptr(tc.seller_id);
        const CountryData *cb = get_country_ptr(tc.buyer_id);
        d["seller_name"] = String::utf8(cs ? cs->name.c_str() : "?");
        d["buyer_name"] = String::utf8(cb ? cb->name.c_str() : "?");
        d["kind"] = static_cast<int32_t>(tc.kind);
        d["commodity_id"] = static_cast<int32_t>(tc.commodity_id);
        d["commodity_name"] = String::utf8(cat[tc.commodity_id].name_ru);
        d["qty_per_day"] = tc.qty_per_day;
        d["barter_commodity_id"] = static_cast<int32_t>(tc.barter_commodity_id);
        d["barter_qty"] = tc.barter_qty;
        d["unit_price_cents"] = tc.unit_price_cents;
        d["days_remaining"] = tc.days_remaining;
        d["pay_mode"] = static_cast<int32_t>(tc.pay_mode);
        d["incoterm"] = static_cast<int32_t>(tc.incoterm);
        d["route_mode"] = static_cast<int32_t>(tc.route_mode);
        d["maritime_route_id"] = tc.maritime_route_id;
        d["parallel_broker_id"] = tc.parallel_broker_id;
        d["paused_blocked"] = tc.paused_blocked;
        d["block_reason"] = String::utf8(tc.block_reason.c_str());
        d["total_delivered_qty"] = tc.total_delivered_qty;
        d["total_paid_cents"] = tc.total_paid_cents;
        d["gray_detection_heat"] = tc.gray_detection_heat;
        Array tnames;
        for (int32_t tcid : tc.transit_countries) {
            if (const CountryData *ct = get_country_ptr(tcid)) tnames.append(String::utf8(ct->name.c_str()));
        }
        d["transit_names"] = tnames;
        contracts_arr.append(d);
    }

    out["offers"] = offers_arr;
    out["contracts"] = contracts_arr;
    out["maritime_routes"] = get_maritime_trade_routes(country_id);
    return out;
}

Array PixelWarSim::get_trade_corridors_for_map(int32_t viewer_cid) const {
    Array arr;
    for (const auto &tc : trade_contracts) {
        if (!tc.active || tc.corridor_waypoints.size() < 2) continue;
        bool mine = (tc.seller_id == viewer_cid || tc.buyer_id == viewer_cid || tc.parallel_broker_id == viewer_cid);
        Dictionary d;
        d["id"] = tc.id;
        d["route_mode"] = static_cast<int32_t>(tc.route_mode);
        d["blocked"] = tc.paused_blocked;
        d["is_mine"] = mine;
        PackedVector2Array pts;
        for (const Vector2 &v : tc.corridor_waypoints) pts.append(v);
        d["points"] = pts;
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarSim::get_finance_and_funds_snapshot(int32_t country_id) const {
    Dictionary out;
    const CountryEcoProfile *ep = get_eco_ptr(country_id);
    if (!ep) return out;
    const CountryEcoProfile &e = *ep;

    out["treasury_cents"] = e.treasury_cents;
    out["gold_home_qty"] = e.stock[static_cast<size_t>(CommodityId::GOLD)];
    out["gold_foreign_qty"] = get_country_gold_foreign(country_id);
    out["gold_frozen_qty"] = get_country_gold_frozen(country_id);
    out["gold_fund_qty"] = get_country_gold_in_funds(country_id);
    out["cash_foreign_cents"] = get_country_cash_foreign(country_id);
    out["cash_frozen_cents"] = get_country_cash_frozen(country_id);
    out["domestic_credit_pool_cents"] = e.domestic_credit_pool_cents;
    out["domestic_debt_cents"] = e.domestic_debt_cents;
    out["domestic_rate_bps"] = e.domestic_rate_bps;
    out["credit_rating"] = e.credit_rating;
    out["rating_grade"] = String::utf8(e.rating_grade());
    out["financial_trust"] = e.financial_trust;
    out["inflation_bps"] = e.inflation_bps;
    out["clearing_network_id"] = e.clearing_network_id;

    // Custodian Hubs directory
    Array hubs;
    for (const auto &he : country_eco) {
        if (!he.active || !he.is_financial_hub || he.country_id == country_id) continue;
        const CountryData *hc = get_country_ptr(he.country_id);
        if (!hc || !hc->alive) continue;
        Dictionary hd;
        hd["id"] = hc->id;
        hd["name"] = String::utf8(hc->name.c_str());
        hd["iso"] = String::utf8(hc->iso_code.c_str());
        hd["financial_trust"] = he.financial_trust;
        hd["rating_grade"] = String::utf8(he.rating_grade());
        hd["clearing_network_id"] = he.clearing_network_id;
        hubs.append(hd);
    }
    out["custodian_hubs"] = hubs;

    // Foreign Reserve Deposits (both ours abroad & foreign assets held in our banks!)
    Array deps_out, deps_held;
    for (const auto &d : foreign_deposits) {
        if (d.amount <= 0) continue;
        if (d.owner_id == country_id || d.custodian_id == country_id) {
            Dictionary dd;
            dd["id"] = d.id;
            dd["owner_id"] = d.owner_id;
            dd["custodian_id"] = d.custodian_id;
            const CountryData *co = get_country_ptr(d.owner_id);
            const CountryData *cc = get_country_ptr(d.custodian_id);
            dd["owner_name"] = String::utf8(co ? co->name.c_str() : "?");
            dd["custodian_name"] = String::utf8(cc ? cc->name.c_str() : "?");
            dd["is_gold"] = d.is_gold;
            dd["amount"] = d.amount;
            dd["daily_withdraw_cap"] = d.daily_withdraw_cap;
            dd["yield_rate_bps"] = d.yield_rate_bps;
            if (d.owner_id == country_id) deps_out.append(dd);
            else deps_held.append(dd);
        }
    }
    out["my_foreign_deposits"] = deps_out;
    out["foreign_deposits_in_my_banks"] = deps_held;

    // Domestic & External Loans
    Array dom_loans, ext_loans;
    for (const auto &ln : loan_contracts) {
        if (ln.status == LoanStatus::PAID_OFF || ln.status == LoanStatus::REJECTED) continue;
        if (ln.borrower_id != country_id && ln.lender_id != country_id) continue;
        Dictionary ld;
        ld["id"] = ln.id;
        ld["lender_id"] = ln.lender_id;
        ld["borrower_id"] = ln.borrower_id;
        const CountryData *cl = get_country_ptr(ln.lender_id);
        const CountryData *cb = get_country_ptr(ln.borrower_id);
        ld["lender_name"] = String::utf8(cl ? cl->name.c_str() : "?");
        ld["borrower_name"] = String::utf8(cb ? cb->name.c_str() : "?");
        ld["is_domestic"] = ln.is_domestic;
        ld["is_lend_lease"] = ln.is_lend_lease;
        ld["principal_cents"] = ln.principal_cents;
        ld["remaining_principal_cents"] = ln.remaining_principal_cents;
        ld["accrued_interest_cents"] = ln.accrued_interest_cents;
        ld["rate_bps"] = ln.rate_bps;
        ld["term_days"] = ln.term_days;
        ld["days_remaining"] = ln.days_remaining;
        ld["grace_days_left"] = ln.grace_days_left;
        ld["missed_days"] = ln.missed_days;
        ld["repay_mode"] = static_cast<int32_t>(ln.repay_mode);
        ld["collateral_kind"] = static_cast<int32_t>(ln.collateral_kind);
        ld["status"] = static_cast<int32_t>(ln.status);
        ld["status_ru"] = String::utf8(loan_status_to_ru(ln.status));
        if (ln.is_domestic) dom_loans.append(ld);
        else ext_loans.append(ld);
    }
    out["domestic_loans"] = dom_loans;
    out["external_loans"] = ext_loans;

    // National & International Funds
    Array funds_arr;
    const CountryData *my_c = get_country_ptr(country_id);
    int32_t my_al = my_c ? my_c->alliance_id : 0;
    for (const auto &fn : economic_funds) {
        bool rel_f = (fn.owner_id == country_id || fn.kind == FundKind::UN_RECOVERY || (my_al > 0 && fn.alliance_id == my_al));
        for (const auto &ms : fn.members) {
            if (ms.country_id == country_id) { rel_f = true; break; }
        }
        if (!rel_f) continue;
        Dictionary fd;
        fd["id"] = fn.id;
        fd["name"] = String::utf8(fn.name.c_str());
        fd["kind"] = static_cast<int32_t>(fn.kind);
        fd["kind_ru"] = String::utf8(fund_kind_to_ru(fn.kind));
        fd["owner_id"] = fn.owner_id;
        fd["alliance_id"] = fn.alliance_id;
        fd["strategy"] = static_cast<int32_t>(fn.strategy);
        fd["cash_cents"] = fn.cash_cents;
        fd["gold_qty"] = fn.gold_qty;
        fd["auto_contrib_bps"] = fn.auto_contrib_bps;
        fd["voting_mode"] = static_cast<int32_t>(fn.voting_mode);
        fd["member_count"] = static_cast<int32_t>(fn.members.size());
        Array props;
        for (const auto &pr : fn.proposals) {
            if (pr.executed || pr.rejected) continue;
            Dictionary pd;
            pd["id"] = pr.id;
            pd["proposer_id"] = pr.proposer_id;
            pd["recipient_id"] = pr.recipient_id;
            const CountryData *cr = get_country_ptr(pr.recipient_id);
            pd["recipient_name"] = String::utf8(cr ? cr->name.c_str() : "?");
            pd["tranche_kind"] = static_cast<int32_t>(pr.tranche_kind);
            pd["amount_cents"] = pr.amount_cents;
            pd["votes_for"] = static_cast<int32_t>(pr.votes_for.size());
            pd["votes_against"] = static_cast<int32_t>(pr.votes_against.size());
            props.append(pd);
        }
        fd["proposals"] = props;
        funds_arr.append(fd);
    }
    out["funds"] = funds_arr;
    return out;
}

Dictionary PixelWarSim::get_sanctions_and_freezes_snapshot(int32_t country_id) const {
    Dictionary out;
    Array sanc_by_me, sanc_on_me, frozen_by_me, frozen_mine, parallel_arr;
    for (const auto &sp : sanction_packages) {
        if (!sp.active) continue;
        if (sp.issuer_id != country_id && sp.target_id != country_id) continue;
        Dictionary d;
        d["id"] = sp.id;
        d["issuer_id"] = sp.issuer_id;
        d["target_id"] = sp.target_id;
        const CountryData *ci = get_country_ptr(sp.issuer_id);
        const CountryData *ct = get_country_ptr(sp.target_id);
        d["issuer_name"] = String::utf8(ci ? ci->name.c_str() : "?");
        d["target_name"] = String::utf8(ct ? ct->name.c_str() : "?");
        d["flags"] = static_cast<int32_t>(sp.flags);
        d["is_counter"] = sp.is_counter_sanction;
        d["require_gold"] = sp.require_gold_payment;
        d["days_remaining"] = sp.days_remaining;
        if (sp.issuer_id == country_id) sanc_by_me.append(d);
        else sanc_on_me.append(d);
    }

    for (const auto &fa : frozen_assets) {
        if (fa.owner_id != country_id && fa.custodian_id != country_id) continue;
        Dictionary d;
        d["id"] = fa.id;
        d["owner_id"] = fa.owner_id;
        d["custodian_id"] = fa.custodian_id;
        const CountryData *co = get_country_ptr(fa.owner_id);
        const CountryData *cc = get_country_ptr(fa.custodian_id);
        d["owner_name"] = String::utf8(co ? co->name.c_str() : "?");
        d["custodian_name"] = String::utf8(cc ? cc->name.c_str() : "?");
        d["asset_kind"] = static_cast<int32_t>(fa.asset_kind);
        d["principal_amount"] = fa.principal_amount;
        d["accrued_yield_cents"] = fa.accrued_yield_cents;
        d["status"] = static_cast<int32_t>(fa.status);
        d["status_ru"] = String::utf8(frozen_status_to_ru(fa.status));
        d["reason"] = String::utf8(fa.reason.c_str());
        if (fa.custodian_id == country_id) frozen_by_me.append(d);
        else frozen_mine.append(d);
    }

    for (const auto &tc : trade_contracts) {
        if (!tc.active || tc.parallel_broker_id <= 0) continue;
        if (tc.seller_id == country_id || tc.buyer_id == country_id || tc.parallel_broker_id == country_id) {
            Dictionary pd;
            pd["contract_id"] = tc.id;
            pd["seller_id"] = tc.seller_id;
            pd["buyer_id"] = tc.buyer_id;
            pd["broker_id"] = tc.parallel_broker_id;
            const CountryData *cm = get_country_ptr(tc.parallel_broker_id);
            pd["broker_name"] = String::utf8(cm ? cm->name.c_str() : "?");
            pd["commodity_name"] = String::utf8(get_commodity_catalog()[tc.commodity_id].name_ru);
            pd["heat"] = tc.gray_detection_heat;
            parallel_arr.append(pd);
        }
    }

    const CountryEcoProfile *ep = get_eco_ptr(country_id);
    out["clearing_network_id"] = ep ? ep->clearing_network_id : 1;
    out["financial_trust"] = ep ? ep->financial_trust : 500;
    out["sanctions_by_me"] = sanc_by_me;
    out["sanctions_on_me"] = sanc_on_me;
    out["frozen_by_me"] = frozen_by_me;
    out["frozen_mine"] = frozen_mine;
    out["parallel_imports"] = parallel_arr;
    return out;
}

void PixelWarSim::set_show_trade_routes_layer(bool enabled) {
    show_trade_routes_layer = enabled;
}

Dictionary PixelWarSim::verify_ledger_conservation() const {
    Dictionary res;
    int64_t live_money = 0;
    bool has_neg = false;
    bool has_nan = false;
    std::array<int64_t, COMMODITY_COUNT> live_comm{};
    int64_t gold_home = 0, gold_foreign = 0, gold_frozen = 0, gold_fund = 0;

    for (const auto &e : country_eco) {
        if (!e.active) continue;
        if (e.treasury_cents < 0 || e.domestic_credit_pool_cents < 0 || e.escrow_cash_cents < 0) has_neg = true;
        live_money = safe_add_i64(live_money, e.treasury_cents);
        live_money = safe_add_i64(live_money, e.domestic_credit_pool_cents);
        live_money = safe_add_i64(live_money, e.escrow_cash_cents);
        for (uint16_t k = 1; k < COMMODITY_COUNT; ++k) {
            if (e.stock[k] < 0 || e.escrow_comm[k] < 0) has_neg = true;
            live_comm[k] = safe_add_i64(live_comm[k], safe_add_i64(e.stock[k], e.escrow_comm[k]));
        }
        gold_home = safe_add_i64(gold_home, e.stock[static_cast<size_t>(CommodityId::GOLD)]);
    }
    for (const CountryData *cp : countries_dense) {
        if (!cp) continue;
        if (!std::isfinite(cp->treasury) || !std::isfinite(cp->gdp_billions) || !std::isfinite(cp->stability)) has_nan = true;
    }
    for (const auto &d : foreign_deposits) {
        if (d.amount < 0) has_neg = true;
        if (d.is_gold) {
            live_comm[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(live_comm[static_cast<size_t>(CommodityId::GOLD)], d.amount);
            gold_foreign = safe_add_i64(gold_foreign, d.amount);
        } else {
            live_money = safe_add_i64(live_money, d.amount);
        }
    }
    for (const auto &fa : frozen_assets) {
        if (fa.principal_amount < 0 || fa.accrued_yield_cents < 0) has_neg = true;
        if (fa.status == FrozenAssetStatus::CONFISCATED || fa.status == FrozenAssetStatus::UNFROZEN) continue;
        if (fa.asset_kind == FrozenAssetKind::GOLD) {
            live_comm[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(live_comm[static_cast<size_t>(CommodityId::GOLD)], fa.principal_amount);
            gold_frozen = safe_add_i64(gold_frozen, fa.principal_amount);
            live_money = safe_add_i64(live_money, fa.accrued_yield_cents);
        } else {
            live_money = safe_add_i64(live_money, safe_add_i64(fa.principal_amount, fa.accrued_yield_cents));
        }
    }
    for (const auto &fn : economic_funds) {
        if (fn.cash_cents < 0 || fn.gold_qty < 0) has_neg = true;
        live_money = safe_add_i64(live_money, fn.cash_cents);
        live_comm[static_cast<size_t>(CommodityId::GOLD)] = safe_add_i64(live_comm[static_cast<size_t>(CommodityId::GOLD)], fn.gold_qty);
        gold_fund = safe_add_i64(gold_fund, fn.gold_qty);
    }
    for (const auto &tc : trade_contracts) {
        if (!tc.active) continue;
        if (tc.prepaid_escrow_cents < 0 || tc.cargo_in_transit_qty < 0) has_neg = true;
        live_money = safe_add_i64(live_money, tc.prepaid_escrow_cents);
        if (is_valid_comm(tc.commodity_id)) {
            live_comm[tc.commodity_id] = safe_add_i64(live_comm[tc.commodity_id], tc.cargo_in_transit_qty);
        }
    }

    int64_t expected_money = safe_sub_i64(safe_add_i64(ledger_audit.initial_money_cents, ledger_audit.total_money_created_cents),
                                          ledger_audit.total_money_destroyed_cents);
    int64_t money_leak = live_money - expected_money;

    int64_t max_comm_leak = 0;
    int32_t worst_comm_id = 0;
    int64_t gold_leak = 0;
    for (uint16_t k = 1; k < COMMODITY_COUNT; ++k) {
        int64_t exp_c = safe_sub_i64(safe_add_i64(ledger_audit.initial_comm[k], ledger_audit.total_comm_created[k]),
                                     ledger_audit.total_comm_destroyed[k]);
        int64_t leak = live_comm[k] - exp_c;
        if (k == static_cast<uint16_t>(CommodityId::GOLD)) gold_leak = leak;
        if (std::abs(leak) > std::abs(max_comm_leak)) {
            max_comm_leak = leak;
            worst_comm_id = static_cast<int32_t>(k);
        }
    }

    res["money_leak_cents"] = money_leak;
    res["commodity_leak"] = max_comm_leak;
    res["worst_commodity_id"] = worst_comm_id;
    res["gold_leak"] = gold_leak;
    res["gold_home_total"] = gold_home;
    res["gold_foreign_total"] = gold_foreign;
    res["gold_frozen_total"] = gold_frozen;
    res["gold_fund_total"] = gold_fund;
    res["has_nan"] = has_nan;
    res["has_negative"] = has_neg;
    res["has_overflow"] = (ledger_audit.money_overflow_events > 0);
    res["live_money_cents"] = live_money;
    res["expected_money_cents"] = expected_money;
    return res;
}

} // namespace godot
