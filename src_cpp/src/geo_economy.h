#pragma once

#include <godot_cpp/variant/vector2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace godot {

// ============================================================================
// FIXED-POINT DOUBLE-ENTRY ARITHMETIC (int64_t, ZERO FLOAT DRIFT)
// ============================================================================
constexpr int64_t MONEY_SCALE = 100LL; // 1.00 treasury unit = 100 cents
constexpr int64_t QTY_SCALE   = 100LL; // 1.00 physical commodity unit = 100 fixed hundredths
constexpr int64_t MAX_SAFE_I64 = 4000000000000000000LL; // 4e18 cap against overflow

inline int64_t safe_add_i64(int64_t a, int64_t b) {
    if (b > 0 && a > MAX_SAFE_I64 - b) return MAX_SAFE_I64;
    if (b < 0 && a < -MAX_SAFE_I64 - b) return -MAX_SAFE_I64;
    return a + b;
}

inline int64_t safe_sub_i64(int64_t a, int64_t b) {
    if (b < 0 && a > MAX_SAFE_I64 + b) return MAX_SAFE_I64;
    if (b > 0 && a < -MAX_SAFE_I64 + b) return -MAX_SAFE_I64;
    return a - b;
}

inline int64_t safe_mul_div_i64(int64_t a, int64_t b, int64_t d) {
    if (d == 0 || a == 0 || b == 0) return 0;
#if defined(__SIZEOF_INT128__)
    __int128 prod = static_cast<__int128>(a) * static_cast<__int128>(b);
    __int128 q = prod / static_cast<__int128>(d);
    if (q > static_cast<__int128>(MAX_SAFE_I64)) return MAX_SAFE_I64;
    if (q < static_cast<__int128>(-MAX_SAFE_I64)) return -MAX_SAFE_I64;
    return static_cast<int64_t>(q);
#else
    long double r = (static_cast<long double>(a) * static_cast<long double>(b)) / static_cast<long double>(d);
    if (!std::isfinite(r)) return 0;
    if (r > static_cast<long double>(MAX_SAFE_I64)) return MAX_SAFE_I64;
    if (r < static_cast<long double>(-MAX_SAFE_I64)) return -MAX_SAFE_I64;
    return static_cast<int64_t>(std::llround(r));
#endif
}

inline int64_t double_to_cents(double v) {
    if (!std::isfinite(v)) return 0;
    double scaled = std::clamp(v * static_cast<double>(MONEY_SCALE),
                               static_cast<double>(-MAX_SAFE_I64 / 2),
                               static_cast<double>(MAX_SAFE_I64 / 2));
    return static_cast<int64_t>(std::llround(scaled));
}

inline double cents_to_double(int64_t cents) {
    return static_cast<double>(cents) / static_cast<double>(MONEY_SCALE);
}

inline int64_t double_to_qty(double v) {
    if (!std::isfinite(v)) return 0;
    double scaled = std::clamp(v * static_cast<double>(QTY_SCALE),
                               0.0,
                               static_cast<double>(MAX_SAFE_I64 / 2));
    return static_cast<int64_t>(std::llround(scaled));
}

inline double qty_to_double(int64_t q) {
    return static_cast<double>(q) / static_cast<double>(QTY_SCALE);
}

// ============================================================================
// COMMODITY IDS: 1..118 = ALL 118 PERIODIC TABLE ELEMENTS, 119..127 = COMPOSITES/ALLOYS
// ============================================================================
enum class CommodityId : uint16_t {
    NONE = 0,
    // 1..118: Exact IUPAC atomic numbers
    H  = 1,  He = 2,  Li = 3,  Be = 4,  B  = 5,  C  = 6,  N  = 7,  O  = 8,  F  = 9,  Ne = 10,
    Na = 11, Mg = 12, Al = 13, Si = 14, P  = 15, S  = 16, Cl = 17, Ar = 18,
    K  = 19, Ca = 20, Sc = 21, Ti = 22, V  = 23, Cr = 24, Mn = 25, Fe = 26, Co = 27, Ni = 28,
    Cu = 29, Zn = 30, Ga = 31, Ge = 32, As = 33, Se = 34, Br = 35, Kr = 36,
    Rb = 37, Sr = 38, Y  = 39, Zr = 40, Nb = 41, Mo = 42, Tc = 43, Ru = 44, Rh = 45, Pd = 46,
    Ag = 47, Cd = 48, In = 49, Sn = 50, Sb = 51, Te = 52, I  = 53, Xe = 54,
    Cs = 55, Ba = 56, La = 57, Ce = 58, Pr = 59, Nd = 60, Pm = 61, Sm = 62, Eu = 63, Gd = 64,
    Tb = 65, Dy = 66, Ho = 67, Er = 68, Tm = 69, Yb = 70, Lu = 71,
    Hf = 72, Ta = 73, W  = 74, Re = 75, Os = 76, Ir = 77, Pt = 78, Au = 79, Hg = 80, Tl = 81,
    Pb = 82, Bi = 83, Po = 84, At = 85, Rn = 86,
    Fr = 87, Ra = 88, Ac = 89, Th = 90, Pa = 91, U  = 92, Np = 93, Pu = 94, Am = 95, Cm = 96,
    Bk = 97, Cf = 98, Es = 99, Fm = 100, Md = 101, No = 102, Lr = 103,
    Rf = 104, Db = 105, Sg = 106, Bh = 107, Hs = 108, Mt = 109, Ds = 110, Rg = 111, Cn = 112,
    Nh = 113, Fl = 114, Mc = 115, Lv = 116, Ts = 117, Og = 118,

    // Semantic aliases into the 118 table
    LITHIUM   = 3,
    ALUMINUM  = 13,
    SILICON   = 14,
    TITANIUM  = 22,
    CHROMIUM  = 24,
    IRON      = 26,
    COBALT    = 27,
    NICKEL    = 28,
    COPPER    = 29,
    PALLADIUM = 46,
    SILVER    = 47,
    TUNGSTEN  = 74,
    PLATINUM  = 78,
    GOLD      = 79,
    URANIUM   = 92,
    PLUTONIUM = 94,

    // 119..127: Composite Energy, Alloys, Economy & Defense Goods
    COAL_CARBON    = 119,
    FUEL           = 120,
    STEEL          = 121,
    TITANIUM_ALLOY = 122,
    FOOD           = 123,
    TECH           = 124,
    GOODS          = 125,
    RARE_EARTH_MIX = 126,
    ARMS_CRATE     = 127,

    COUNT = 128
};

constexpr size_t COMMODITY_COUNT = static_cast<size_t>(CommodityId::COUNT);
constexpr uint16_t ELEMENT_MAX_Z = 118;

enum class ElementCategory : uint8_t {
    ALKALI         = 0,
    ALKALINE_EARTH = 1,
    TRANSITION     = 2,
    POST_TRANSITION = 3,
    METALLOID      = 4,
    NONMETAL       = 5,
    HALOGEN        = 6,
    NOBLE_GAS      = 7,
    LANTHANIDE     = 8,
    ACTINIDE       = 9,
    NOBLE_METAL    = 10,
    SYNTHETIC      = 11,
    COMPOSITE_ALLOY = 12
};

enum class MarketTier : uint8_t {
    STRATEGIC  = 0, // ~24 core war/economy metals, alloys, energy, food, tech, arms
    INDUSTRIAL = 1, // Broad natural industrial elements (S, P, Cl, Mg, Zn, Pb, Sn, Mn, V, Mo, etc.)
    SPECIALTY  = 2, // Niche high-tech/precious/REE specialty elements (Re, Os, Ir, Rh, Ru, Ga, Ge, In, Te, Ta, Nb, etc.)
    LAB_ONLY   = 3  // Short-lived synthetic/superheavy elements (no mines, skipped in daily market & AI)
};

struct ElementDef {
    uint16_t id = 0;            // 1..118 atomic number, 119..127 composites
    const char *symbol = "";
    const char *name_ru = "";
    uint8_t period = 1;         // 1..7 (0 for composite)
    uint8_t group = 1;          // 1..18 (0 for lanthanides/actinides/composite)
    ElementCategory category = ElementCategory::NONMETAL;
    MarketTier market_tier = MarketTier::INDUSTRIAL;
    int64_t base_price_cents = 100; // per 1.00 unit (QTY_SCALE)
    float storage_density = 1.0f;
    bool is_radioactive = false;
    bool is_composite = false;
    bool is_strategic_core = false;
    const char *recipe_ru = "";
    const char *role_ru = "";
};

const std::array<ElementDef, COMMODITY_COUNT> &get_commodity_catalog();
const std::vector<uint16_t> &get_active_market_commodity_ids();
const std::vector<uint16_t> &get_strategic_core_commodity_ids();
const char *element_category_to_ru(ElementCategory cat);
const char *market_tier_to_ru(MarketTier tier);

// ============================================================================
// WORLD DOUBLE-ENTRY CONSERVATION LEDGER (ZERO MONEY / MATTER LEAK AUDIT)
// ============================================================================
struct WorldLedgerAudit {
    int64_t initial_money_cents = 0;
    int64_t total_money_created_cents = 0;
    int64_t total_money_destroyed_cents = 0;
    int64_t money_transfer_imbalance_cents = 0;
    int64_t money_overflow_events = 0;

    std::array<int64_t, COMMODITY_COUNT> initial_comm{};
    std::array<int64_t, COMMODITY_COUNT> total_comm_created{};
    std::array<int64_t, COMMODITY_COUNT> total_comm_destroyed{};
    std::array<int64_t, COMMODITY_COUNT> comm_transfer_imbalance{};
    int64_t negative_clamp_events = 0;

    void reset() {
        initial_money_cents = 0;
        total_money_created_cents = 0;
        total_money_destroyed_cents = 0;
        money_transfer_imbalance_cents = 0;
        money_overflow_events = 0;
        initial_comm.fill(0);
        total_comm_created.fill(0);
        total_comm_destroyed.fill(0);
        comm_transfer_imbalance.fill(0);
        negative_clamp_events = 0;
    }
};

// ============================================================================
// PER-COUNTRY DENSE GEO-ECONOMIC PROFILE (FLAT ARRAYS, ZERO HOT UNORDERED_MAP)
// ============================================================================
struct CountryEcoProfile {
    int32_t country_id = 0;
    bool active = false;

    // Authoritative int64_t money accounts (cents: 100 = 1.00 treasury unit)
    int64_t treasury_cents = 0;             // Liquid home treasury
    int64_t domestic_credit_pool_cents = 0; // Finite domestic banking/citizen credit capacity
    int64_t domestic_debt_cents = 0;        // Outstanding domestic bonds/loans
    int64_t escrow_cash_cents = 0;          // Cash temporarily locked in pending prepay offers

    // Daily cashflow breakdown (cents/day)
    int64_t daily_tax_cents = 0;
    int64_t daily_trade_net_cents = 0;
    int64_t daily_budget_spend_cents = 0;
    int64_t daily_debt_service_cents = 0;
    int64_t daily_net_cents = 0;

    // Domestic fiscal policy sliders & macroeconomic indicators
    int32_t tax_rate_pct = 22;          // 5..45%
    int32_t mil_budget_pct = 15;        // 5..40%
    int32_t social_budget_pct = 18;     // 5..35%
    int32_t infra_rd_budget_pct = 14;   // 5..30%
    int32_t subsidy_pct = 5;            // 0..25%
    int32_t inflation_bps = 250;        // 0..5000 (250 = 2.50%)
    int32_t credit_rating = 750;        // 0..1000 (900+ AAA, 750 A, 500 BBB, <250 D)
    int32_t financial_trust = 650;      // 0..1000 (global trust in custodian banks)
    int32_t global_trust = 700;         // 0..1000 (diplomatic global reputation)
    int32_t domestic_rate_bps = 550;    // annual interest rate in bps (550 = 5.50%)
    int32_t default_count = 0;
    int32_t default_cooldown_days = 0;

    // Financial hub, clearing system & trade policy
    bool is_financial_hub = false;
    int32_t clearing_network_id = 1;    // 1=Global SWIFT-like, 2=Alternative Bloc, 0=Disconnected
    int32_t customs_union_id = 0;       // 0=none, >0=FTA/Customs Union ID
    int32_t base_tariff_bps = 500;      // 0..5000 (500 = 5.0%)
    int32_t transit_fee_bps = 350;      // 0..3000 (350 = 3.5%)
    int32_t pipeline_level = 1;         // 0..5 (boosts overland corridor throughput & lowers fee)
    bool auto_import_deficit = true;    // Automatically buys rare deficit on open market before surrogate slowdown
    bool capital_controls = false;      // Limits foreign reserve outflows during crisis

    // Storage cap (in QTY_SCALE units per commodity)
    int64_t storage_cap = 2500000LL; // 25,000.00 units default

    // Dense 128-slot inventory & daily flows (1..118 elements, 119..127 composites)
    // NOTE: stock[GOLD] is strictly physical GOLD stored AT HOME (never duplicated with foreign custody/frozen!)
    std::array<int64_t, COMMODITY_COUNT> stock{};
    std::array<int64_t, COMMODITY_COUNT> escrow_comm{}; // Locked in pending offers / transit
    std::array<int64_t, COMMODITY_COUNT> daily_prod{};
    std::array<int64_t, COMMODITY_COUNT> daily_cons{};
    std::array<int64_t, COMMODITY_COUNT> daily_net{};
    std::array<int64_t, COMMODITY_COUNT> daily_army_cons{};
    std::array<int64_t, COMMODITY_COUNT> daily_ind_cons{};
    std::array<int64_t, COMMODITY_COUNT> daily_trade_comm_net{};
    std::array<int64_t, COMMODITY_COUNT> daily_aid_comm_net{};
    std::array<int64_t, COMMODITY_COUNT> last_trade_comm_net{};
    std::array<int64_t, COMMODITY_COUNT> last_aid_comm_net{};
    std::array<int32_t, COMMODITY_COUNT> deposit_richness{}; // 0..1000 regional geology richness
    std::array<uint8_t, COMMODITY_COUNT> export_ban{};       // 0=open, 1=banned
    std::array<uint8_t, COMMODITY_COUNT> deficit_flags{};    // 0=ok, 1=auto_imported, 2=surrogate_slowdown

    // Live physical FUEL deficit state (authoritative, mirrored to HUD & MP clients)
    bool fuel_deficit_active = false;
    int32_t fuel_speed_pen_pct = 0;
    int32_t fuel_combat_pen_pct = 0;
    bool fuel_air_grounded = false;

    // Exact daily FOOD breakdown (QTY_SCALE hundredths/day, exposed in HUD tooltip & economy dialog)
    int64_t daily_food_base_prod = 0;
    int64_t daily_food_farm_prod = 0;
    int64_t daily_food_civ_cons = 0;
    int64_t daily_food_army_cons = 0;
    int64_t daily_food_ind_cons = 0;

    // Compact per-partner tariff overrides (small flat vector: <partner_cid, tariff_bps>)
    std::vector<std::pair<int32_t, int32_t>> partner_tariffs;
    // Closed borders / transit bans against specific countries
    std::vector<int32_t> transit_closed_for;

    // Cooldowns for AI anti-spam
    int32_t ai_last_trade_day = -30;
    int32_t ai_last_loan_day = -30;
    int32_t ai_last_aid_req_day = -30;

    int32_t get_tariff_for(int32_t partner_id) const {
        for (const auto &kv : partner_tariffs) {
            if (kv.first == partner_id) return kv.second;
        }
        return base_tariff_bps;
    }

    bool is_transit_closed_for(int32_t other_id) const {
        for (int32_t cid : transit_closed_for) {
            if (cid == other_id) return true;
        }
        return false;
    }

    const char *rating_grade() const {
        if (credit_rating >= 900) return "AAA";
        if (credit_rating >= 800) return "AA";
        if (credit_rating >= 700) return "A";
        if (credit_rating >= 580) return "BBB";
        if (credit_rating >= 450) return "BB";
        if (credit_rating >= 320) return "B";
        if (credit_rating >= 180) return "CCC";
        return "D";
    }
};

// ============================================================================
// GLOBAL SPOT MARKET, BILATERAL TRADE, LOGISTICS & CUSTOMS UNIONS
// ============================================================================
struct WorldMarketState {
    std::array<int64_t, COMMODITY_COUNT> spot_price_cents{};
    std::array<int64_t, COMMODITY_COUNT> prev_price_cents{};
    std::array<int64_t, COMMODITY_COUNT> global_supply{};
    std::array<int64_t, COMMODITY_COUNT> global_demand{};
    std::array<int64_t, COMMODITY_COUNT> global_traded_vol{};
    std::array<int64_t, COMMODITY_COUNT> global_reserves{};
};

enum class TradeDealKind : uint8_t {
    BUY_SELL      = 0,
    BARTER        = 1,
    ARMS_EXPORT   = 2,
    TRANSIT_RIGHT = 3
};

enum class TradePayMode : uint8_t {
    PREPAY        = 0,
    ON_DELIVERY   = 1,
    CREDIT_LINE   = 2,
    PHYSICAL_GOLD = 3
};

enum class TradeIncoterm : uint8_t {
    FOB     = 0, // Buyer bears transit loss
    CIF     = 1, // Seller bears transit loss
    INSURED = 2  // Insured cargo (+3% fee, insurer compensates)
};

enum class OfferStatus : uint8_t {
    PENDING   = 0,
    COUNTERED = 1,
    ACCEPTED  = 2,
    REJECTED  = 3,
    EXPIRED   = 4,
    CANCELLED = 5
};

struct TradeOffer {
    int32_t id = 0;
    int32_t proposer_id = 0;
    int32_t target_id = 0;
    int32_t seller_id = 0;
    int32_t buyer_id = 0;
    int32_t last_editor_id = 0;
    int32_t round = 1;

    TradeDealKind kind = TradeDealKind::BUY_SELL;
    uint16_t commodity_id = static_cast<uint16_t>(CommodityId::FUEL);
    int64_t qty_per_day = 0;        // Fixed QTY_SCALE (or total batch if one_shot)
    bool is_one_shot = false;

    uint16_t barter_commodity_id = 0;
    int64_t barter_qty = 0;
    std::string arms_unit_type;     // Optional ready unit type for ARMS_EXPORT
    int32_t arms_unit_count = 0;

    int64_t unit_price_cents = 100; // Per 1.00 unit (QTY_SCALE)
    int32_t duration_days = 90;     // 30 / 90 / 180 / 365 / 0 = indefinite
    TradePayMode pay_mode = TradePayMode::ON_DELIVERY;
    int32_t clearing_network_id = 1;
    TradeIncoterm incoterm = TradeIncoterm::FOB;
    int32_t parallel_broker_id = 0; // >0 = neutral intermediary for gray import

    OfferStatus status = OfferStatus::PENDING;
    int32_t created_day = 0;
    int32_t expires_day = 30;
};

struct TradeContract {
    int32_t id = 0;
    int32_t seller_id = 0;
    int32_t buyer_id = 0;
    TradeDealKind kind = TradeDealKind::BUY_SELL;
    uint16_t commodity_id = static_cast<uint16_t>(CommodityId::FUEL);
    int64_t qty_per_day = 0;
    uint16_t barter_commodity_id = 0;
    int64_t barter_qty = 0;
    int64_t unit_price_cents = 100;
    int32_t days_remaining = 90;    // -1 = indefinite
    TradePayMode pay_mode = TradePayMode::ON_DELIVERY;
    int32_t clearing_network_id = 1;
    TradeIncoterm incoterm = TradeIncoterm::FOB;
    int32_t parallel_broker_id = 0; // >0 = parallel import broker

    // Physical logistics (reuses Stage 2 maritime_trade_routes when route_mode == 0!)
    uint8_t route_mode = 0;         // 0=MARITIME, 1=OVERLAND_CORRIDOR, 2=PARALLEL_GRAY
    int32_t maritime_route_id = 0;  // Linked Stage 2 MaritimeTradeRoute id
    std::vector<int32_t> transit_countries;
    std::vector<Vector2> corridor_waypoints; // World grid coords for map layer rendering
    int64_t cargo_in_transit_qty = 0;        // Real physical goods currently at sea / on rail
    int64_t prepaid_escrow_cents = 0;        // Real escrowed cash for PREPAY contracts

    bool active = true;
    bool paused_blocked = false;
    std::string block_reason;
    int64_t total_delivered_qty = 0;
    int64_t total_paid_cents = 0;
    int32_t gray_detection_heat = 0; // 0..100 secondary sanction risk counter
};

struct CustomsUnion {
    int32_t id = 0;
    std::string name;
    int32_t leader_id = 0;
    int32_t external_tariff_bps = 800; // 8.0%
    std::vector<int32_t> members;
};

// ============================================================================
// LOANS (DOMESTIC & EXTERNAL), RESERVES, FUNDS, SANCTIONS & ASSET FREEZE
// ============================================================================
enum class LoanRepayMode : uint8_t {
    ANNUITY            = 0,
    INTEREST_BULLET    = 1,
    COMMODITY_DELIVERY = 2
};

enum class LoanCollateralKind : uint8_t {
    NONE               = 0,
    CUSTODY_GOLD       = 1,
    COMMODITY_DISCOUNT = 2,
    TRANSIT_RIGHTS     = 3,
    DIPLO_CONCESSION   = 4
};

enum class LoanStatus : uint8_t {
    OFFERED      = 0,
    COUNTERED    = 1,
    ACTIVE       = 2,
    ARREARS      = 3,
    RESTRUCTURED = 4,
    DEFAULTED    = 5,
    PAID_OFF     = 6,
    REJECTED     = 7
};

struct LoanContract {
    int32_t id = 0;
    int32_t lender_id = 0;       // == borrower_id for domestic loans/bonds
    int32_t borrower_id = 0;
    int32_t proposer_id = 0;
    int32_t source_fund_id = 0;  // >0 if issued from an EconomicFund
    bool is_domestic = false;
    bool is_lend_lease = false;  // Payment deferred until borrower's war ends

    int64_t principal_cents = 0;
    int64_t remaining_principal_cents = 0;
    int64_t accrued_interest_cents = 0;
    int32_t rate_bps = 600;      // Annual interest rate in bps (600 = 6.00%)
    int32_t term_days = 180;
    int32_t days_remaining = 180;
    int32_t grace_days_left = 0;
    int32_t missed_days = 0;

    LoanRepayMode repay_mode = LoanRepayMode::ANNUITY;
    uint16_t repay_commodity_id = 0;

    LoanCollateralKind collateral_kind = LoanCollateralKind::NONE;
    int64_t collateral_amount = 0; // GOLD qty or cents equivalent
    uint16_t collateral_commodity_id = 0;
    int32_t clearing_network_id = 1;

    LoanStatus status = LoanStatus::OFFERED;
    int32_t created_day = 0;
    bool lender_has_default_claim = false;
};

struct ForeignReserveDeposit {
    int32_t id = 0;
    int32_t owner_id = 0;
    int32_t custodian_id = 0;
    bool is_gold = false;            // false = cash_cents, true = GOLD qty_units (unified GOLD!)
    int64_t amount = 0;              // cents or QTY_SCALE gold
    int64_t daily_withdraw_cap = 0;  // max withdraw per day
    int64_t withdrawn_today = 0;
    int32_t origin_fund_id = 0;      // 0 = state reserves, >0 = EconomicFund
    int32_t yield_rate_bps = 350;    // annual yield for cash deposits
};

enum class FrozenAssetKind : uint8_t {
    CASH          = 0,
    GOLD          = 1,
    FUND_SHARE    = 2,
    TRADE_PAYMENT = 3
};

enum class FrozenAssetStatus : uint8_t {
    ACTIVE         = 0,
    FROZEN         = 1,
    YIELD_REDIRECT = 2,
    CONFISCATED    = 3,
    UNFROZEN       = 4
};

struct FrozenAsset {
    int32_t id = 0;
    int32_t owner_id = 0;
    int32_t custodian_id = 0;
    FrozenAssetKind asset_kind = FrozenAssetKind::CASH;
    int64_t principal_amount = 0;    // cents (CASH/FUND_SHARE/TRADE_PAYMENT) or QTY_SCALE (GOLD)
    int64_t accrued_yield_cents = 0; // interest accumulated while frozen
    int32_t origin_fund_id = 0;
    int32_t yield_beneficiary_cid = 0; // victim country receiving redirected yield
    int32_t yield_target_fund_id = 0;  // or reconstruction fund receiving redirected yield
    FrozenAssetStatus status = FrozenAssetStatus::FROZEN;
    int32_t frozen_day = 0;
    std::string reason;
};

enum class FundKind : uint8_t {
    SOVEREIGN_RESERVE       = 0,
    DEFENSE                 = 1,
    RECONSTRUCTION          = 2,
    HUMANITARIAN            = 3,
    COALITION_INTERNATIONAL = 4,
    UN_RECOVERY             = 5
};

enum class FundStrategy : uint8_t {
    CONSERVATIVE_HOME_GOLD = 0,
    YIELD_FOREIGN_HUB      = 1
};

struct FundMemberShare {
    int32_t country_id = 0;
    int64_t contributed_cents = 0;
    bool frozen = false;
};

struct FundTrancheProposal {
    int32_t id = 0;
    int32_t proposer_id = 0;
    int32_t recipient_id = 0;
    uint8_t tranche_kind = 0; // 0=subsidy, 1=crisis_loan, 2=lend_lease, 3=reconstruction
    int64_t amount_cents = 0;
    int32_t created_day = 0;
    int32_t expires_day = 15;
    std::vector<int32_t> votes_for;
    std::vector<int32_t> votes_against;
    bool executed = false;
    bool rejected = false;
};

struct EconomicFund {
    int32_t id = 0;
    std::string name;
    FundKind kind = FundKind::SOVEREIGN_RESERVE;
    int32_t owner_id = 0;        // state owner or coalition leader (0 = UN)
    int32_t alliance_id = 0;     // >0 for coalition fund
    FundStrategy strategy = FundStrategy::CONSERVATIVE_HOME_GOLD;
    int32_t custodian_hub_id = 0;
    int64_t cash_cents = 0;
    int64_t gold_qty = 0;        // Unified GOLD held inside this fund!
    int32_t auto_contrib_bps = 1000; // 10% of daily surplus
    uint8_t voting_mode = 0;     // 0 = 1 country 1 vote, 1 = share-weighted
    std::vector<FundMemberShare> members;
    std::vector<FundTrancheProposal> proposals;
};

// Sanction bitflags
constexpr uint32_t SANC_FREEZE_ASSETS     = 0x01u;
constexpr uint32_t SANC_EMBARGO_TECH      = 0x02u;
constexpr uint32_t SANC_EMBARGO_STRATEGIC = 0x04u;
constexpr uint32_t SANC_FUEL_CAP          = 0x08u;
constexpr uint32_t SANC_CLEARING_CUT      = 0x10u;
constexpr uint32_t SANC_CLOSE_TRANSIT     = 0x20u;
constexpr uint32_t SANC_SECONDARY         = 0x40u;

struct SanctionPackage {
    int32_t id = 0;
    int32_t issuer_id = 0;
    int32_t target_id = 0;
    uint32_t flags = 0;
    bool is_counter_sanction = false;
    bool require_gold_payment = false;
    int32_t days_remaining = 365;
    bool active = true;
};

// ============================================================================
// DIPLOMATIC ACTION LEDGER, RELATION ANALYZER & DYNAMIC AID REQUESTS
// ============================================================================
enum class DiploActionType : uint8_t {
    WAR_DECLARED_AGGR     = 0,
    WAR_DECLARED_DEF      = 1,
    CITY_CAPTURED_STRIKE  = 2,
    NUKE_STRIKE           = 3,
    EXPEDITIONARY_SENT    = 4,
    CITY_LIBERATED        = 5,
    CONVOY_SUNK           = 6,
    NAVAL_BLOCKADE        = 7,
    TRADE_DEAL_FAVORABLE  = 8,
    TRADE_CONTRACT_BROKEN = 9,
    TARIFF_HIKE           = 10,
    EMBARGO_IMPOSED       = 11,
    SECONDARY_SANCTION    = 12,
    ASSETS_FROZEN         = 13,
    YIELD_REDIRECTED      = 14,
    ASSETS_CONFISCATED    = 15,
    ASSETS_UNFROZEN       = 16,
    LOAN_GRANTED          = 17,
    DEBT_FORGIVEN         = 18,
    LOAN_DEFAULTED        = 19,
    TRANSIT_CLOSED        = 20,
    HUMANITARIAN_AID      = 21,
    RESOURCE_SUPPLY_GIFT  = 22,
    DIPLOMATIC_VISIT      = 23,
    SECURITY_GUARANTEE    = 24,
    UN_VOTE_SUPPORT       = 25,
    PACT_BROKEN           = 26,
    AID_ACCEPTED_FULL     = 27,
    AID_ACCEPTED_PARTIAL  = 28,
    AID_REFUSED_EXPIRED   = 29,
    PEACE_SIGNED          = 30,
    ALLIANCE_FORMED       = 31,
    ULTIMATUM_YIELDED     = 32,
    ULTIMATUM_REFUSED     = 33
};

// Context flags on DiplomacyActionRecord
constexpr uint32_t DCTX_DEFENSIVE     = 0x01u;
constexpr uint32_t DCTX_AGGRESSIVE    = 0x02u;
constexpr uint32_t DCTX_PACT_VIOLATION = 0x04u;
constexpr uint32_t DCTX_NUCLEAR       = 0x08u;
constexpr uint32_t DCTX_PROXY         = 0x10u;
constexpr uint32_t DCTX_HIGH_LOSS     = 0x20u;
constexpr uint32_t DCTX_DEFAULT_LEGAL = 0x40u;

struct DiplomacyActionRecord {
    uint64_t seq_id = 0;
    int32_t actor_id = 0;
    int32_t target_id = 0;
    DiploActionType action_type = DiploActionType::DIPLOMATIC_VISIT;
    int32_t magnitude = 100; // scaled metric (e.g. 100 = standard)
    int32_t day = 0;
    uint32_t context_flags = 0;
};

struct RelationModifier {
    int32_t actor_id = 0;      // Who performed the deed
    int32_t subject_id = 0;    // Whose opinion of actor_id is modified
    DiploActionType action_type = DiploActionType::DIPLOMATIC_VISIT;
    int32_t current_tenths = 0; // Signed tenths of a relation point (+185 = +18.5)
    int32_t initial_tenths = 0;
    int32_t days_left = 180;
    int32_t total_days = 180;
    bool is_secondary = false;
    int32_t source_target_id = 0;
    int32_t created_day = 0;
};

// AidRequest bitflags
constexpr uint32_t AID_FLAG_TROOPS    = 0x01u;
constexpr uint32_t AID_FLAG_ARMS      = 0x02u;
constexpr uint32_t AID_FLAG_RESOURCES = 0x04u;
constexpr uint32_t AID_FLAG_MONEY     = 0x08u;
constexpr uint32_t AID_FLAG_SANCTIONS = 0x10u;

enum class AidUrgency : uint8_t {
    WARNING        = 0,
    URGENT         = 1,
    CAPITAL_THREAT = 2
};

enum class AidStatus : uint8_t {
    OPEN             = 0,
    ACCEPTED_FULL    = 1,
    ACCEPTED_PARTIAL = 2,
    REJECTED         = 3,
    EXPIRED          = 4
};

struct AidRequest {
    int32_t id = 0;
    int32_t requester_id = 0;
    int32_t recipient_id = 0;
    int32_t aggressor_id = 0;
    AidUrgency urgency = AidUrgency::WARNING;
    uint32_t wanted_flags = 0;
    uint16_t wanted_commodity_id = static_cast<uint16_t>(CommodityId::FUEL);
    int64_t wanted_commodity_qty = 0;
    int64_t wanted_money_cents = 0;
    int32_t wanted_divisions = 0;
    int32_t created_day = 0;
    int32_t expires_day = 20;
    AidStatus status = AidStatus::OPEN;
    std::string reason_ru;
};

struct SecurityGuarantee {
    int32_t guarantor_id = 0;
    int32_t beneficiary_id = 0;
    int32_t days_remaining = 365;
};

// Ultimatum / Threat demand bitflags
constexpr uint32_t ULTI_FLAG_MONEY      = 0x01u;
constexpr uint32_t ULTI_FLAG_COMMODITY  = 0x02u;
constexpr uint32_t ULTI_FLAG_REGIONS    = 0x04u;
constexpr uint32_t ULTI_FLAG_MIL_ACCESS = 0x08u;
constexpr uint32_t ULTI_FLAG_VASSALIZE  = 0x10u;

enum class UltimatumStatus : uint8_t {
    OPEN     = 0,
    ACCEPTED = 1,
    REJECTED = 2,
    EXPIRED  = 3
};

struct UltimatumOffer {
    int32_t id = 0;
    int32_t actor_id = 0;
    int32_t target_id = 0;
    uint32_t demand_flags = 0;
    int64_t demand_money_cents = 0;
    uint16_t demand_commodity_id = static_cast<uint16_t>(CommodityId::FUEL);
    int64_t demand_commodity_qty = 0;
    std::vector<int32_t> demand_region_ids;
    int32_t fear_at_issue = 0;
    int32_t demand_weight = 0;
    int32_t created_day = 0;
    int32_t expires_day = 10;
    UltimatumStatus status = UltimatumStatus::OPEN;
    std::string summary_ru;
};

// Unified Direct Transfer / Ally Aid Offer (Gift / Loan / Barter — SP + ENet MP)
enum class TransferKind : uint8_t {
    RESOURCE = 0,
    ARMS     = 1,
    MONEY    = 2
};

enum class TransferMode : uint8_t {
    GIFT   = 0,
    LOAN   = 1,
    BARTER = 2
};

enum class TransferStatus : uint8_t {
    PENDING  = 0,
    ACCEPTED = 1,
    REJECTED = 2,
    EXPIRED  = 3
};

struct TransferOffer {
    int32_t id = 0;
    int32_t sender_id = 0;
    int32_t recipient_id = 0;
    int32_t linked_aid_req_id = 0;
    TransferKind kind = TransferKind::RESOURCE;
    TransferMode mode = TransferMode::GIFT;
    uint16_t commodity_id = static_cast<uint16_t>(CommodityId::FUEL);
    int64_t commodity_qty = 0;
    std::string equip_unit_type;
    int32_t equip_count = 0;
    int64_t money_cents = 0;
    bool is_daily = false;
    int32_t duration_days = 30;
    int32_t loan_term_days = 90;
    int32_t loan_rate_bps = 0;
    int32_t loan_grace_days = 15;
    uint16_t barter_commodity_id = 0;
    int64_t barter_qty = 0;
    int64_t barter_money_cents = 0;
    int32_t created_day = 0;
    int32_t expires_day = 15;
    TransferStatus status = TransferStatus::PENDING;
    std::string note_ru;
};

const char *diplo_action_type_to_ru(DiploActionType t);
const char *frozen_status_to_ru(FrozenAssetStatus s);
const char *loan_status_to_ru(LoanStatus s);
const char *fund_kind_to_ru(FundKind k);

} // namespace godot
