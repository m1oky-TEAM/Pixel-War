#include "world_sim.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_set>

namespace godot {

namespace {

inline float hash_coords(int x, int y, int salt) {
    uint32_t h = static_cast<uint32_t>(x * 374761393 + y * 668265263 + salt * 1442695041);
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h ^ (h >> 16)) / 4294967295.0f;
}

std::string res_type_to_ru(const std::string &rt) {
    if (rt == "oil") return "Нефть";
    if (rt == "gas") return "Природный газ";
    if (rt == "coal") return "Уголь";
    if (rt == "steel") return "Железная руда / Сталь";
    if (rt == "rare") return "Редкие металлы";
    return rt;
}

std::string missile_type_to_ru(const std::string &mt) {
    if (mt == "iskander") return "ОТРК «Искандер-М»";
    if (mt == "oreshnik") return "БРСД «Орешник»";
    if (mt == "solntsepek") return "ТОС-1А «Солнцепёк»";
    return mt;
}

double base_resource_price(const std::string &rt) {
    if (rt == "oil") return 3.4;
    if (rt == "gas") return 2.9;
    if (rt == "coal") return 2.1;
    if (rt == "steel") return 3.0;
    if (rt == "rare") return 5.4;
    return 3.0;
}

double get_country_res_val(const CountryData &c, const std::string &rt) {
    if (rt == "oil") return c.res_oil;
    if (rt == "gas") return c.res_gas;
    if (rt == "coal") return c.res_coal;
    if (rt == "steel") return c.res_steel;
    if (rt == "rare") return c.res_tungsten;
    return 0.0;
}

void add_country_res_val(CountryData &c, const std::string &rt, double delta) {
    if (rt == "oil") c.res_oil = std::clamp(c.res_oil + delta, 0.0, 99999.0);
    else if (rt == "gas") c.res_gas = std::clamp(c.res_gas + delta, 0.0, 99999.0);
    else if (rt == "coal") c.res_coal = std::clamp(c.res_coal + delta, 0.0, 99999.0);
    else if (rt == "steel") c.res_steel = std::clamp(c.res_steel + delta, 0.0, 99999.0);
    else if (rt == "rare") c.res_tungsten = std::clamp(c.res_tungsten + delta, 0.0, 99999.0);
}

double get_country_res_prod(const CountryData &c, const std::string &rt) {
    if (rt == "oil") return c.prod_oil;
    if (rt == "gas") return c.prod_gas;
    if (rt == "coal") return c.prod_coal;
    if (rt == "steel") return c.prod_steel;
    if (rt == "rare") return c.prod_rare;
    return 0.0;
}

double get_country_res_net(const CountryData &c, const std::string &rt) {
    if (rt == "oil") return c.prod_oil - c.cons_oil_army - c.cons_oil_ind + c.trade_oil;
    if (rt == "gas") return c.prod_gas - c.cons_gas_ind + c.trade_gas;
    if (rt == "coal") return c.prod_coal - c.cons_coal_ind + c.trade_coal;
    if (rt == "steel") return c.prod_steel - c.cons_steel_ind + c.trade_steel;
    if (rt == "rare") return c.prod_rare - c.cons_rare_ind + c.trade_rare;
    return 0.0;
}

struct MissileSpec {
    const char *id;
    const char *name;
    const char *role;
    int32_t range_km;
    double range_base_cells; // multiplied by grid_scale_factor()
    double cost_treasury;
    double cost_steel;
    double cost_oil;
    double cost_rare;
    int32_t build_days;
    int32_t req_mil_factories;
    bool nuclear;
};

static const MissileSpec kMissileSpecs[3] = {
    {"iskander",   "ОТРК «Искандер-М»",  "Оперативно-тактическая баллистическая ракета (высокая точность, прорыв ПВО)",
     500,  52.0,  320.0, 35.0, 18.0, 22.0, 4,  2, false},
    {"oreshnik",   "БРСД «Орешник»",     "Гиперзвуковая БРСД (~10 Махов, 6 неядерных боевых блоков, вне ДНЯО)",
     5500, 272.0, 1250.0, 95.0, 55.0, 85.0, 10, 4, false},
    {"solntsepek", "ТОС-1А «Солнцепёк»", "Залп термобарических ракет ближнего боя (игнорирует бункеры и застройку)",
     45,   16.0,  190.0, 24.0, 16.0, 8.0,  2,  1, false},
};

const MissileSpec *find_missile_spec(const std::string &mtype) {
    for (const auto &sp : kMissileSpecs) {
        if (mtype == sp.id) return &sp;
    }
    return nullptr;
}

} // namespace

// =========================================================================
// REAL-WORLD RESOURCE DEPOSITS & STARTING MISSILES
// =========================================================================
void PixelWarSim::init_world_resource_deposits() {
    auto is_in = [](const std::string &iso, std::initializer_list<const char *> lst) -> bool {
        for (const char *s : lst) {
            if (iso == s) return true;
        }
        return false;
    };

    for (auto &rkv : regions) {
        RegionData &r = rkv.second;
        std::string iso = "UNK";
        auto cit = countries.find(r.owner_id);
        if (cit != countries.end()) iso = cit->second.iso_code;

        int ix = static_cast<int>(r.cx);
        int iy = static_cast<int>(r.cy);
        float h1 = hash_coords(ix, iy, 11);
        float h2 = hash_coords(ix, iy, 29);
        float h3 = hash_coords(ix, iy, 47);
        float h4 = hash_coords(ix, iy, 67);
        float h5 = hash_coords(ix, iy, 89);

        // Baseline deposits (0..2) plus real-world geographic & country richness (up to 5)
        int d_oil = (h1 > 0.68f) ? 2 : ((h1 > 0.34f) ? 1 : 0);
        int d_gas = (h2 > 0.68f) ? 2 : ((h2 > 0.36f) ? 1 : 0);
        int d_coal = (h3 > 0.66f) ? 2 : ((h3 > 0.32f) ? 1 : 0);
        int d_steel = (h4 > 0.62f) ? 2 : ((h4 > 0.28f) ? 1 : 0);
        int d_rare = (h5 > 0.78f) ? 2 : ((h5 > 0.48f) ? 1 : 0);

        if (is_in(iso, {"RUS", "SAU", "USA", "IRQ", "IRN", "ARE", "KWT", "VEN", "CAN", "NOR", "KAZ", "NGA", "LBY", "AZE"})) {
            d_oil = std::min(5, d_oil + 2 + (h1 > 0.45f ? 1 : 0));
        } else if (is_in(iso, {"BRA", "CHN", "MEX", "QAT", "DZA", "AGO", "GBR", "IDN", "OMN", "COL", "ECU"})) {
            d_oil = std::min(5, d_oil + 1 + (h1 > 0.55f ? 1 : 0));
        }

        if (is_in(iso, {"RUS", "IRN", "QAT", "USA", "TKM", "NOR", "CAN", "AUS", "SAU", "DZA", "AZE"})) {
            d_gas = std::min(5, d_gas + 2 + (h2 > 0.45f ? 1 : 0));
        } else if (is_in(iso, {"CHN", "UZB", "KAZ", "NGA", "IDN", "MYS", "EGY", "NLD", "GBR", "ARG"})) {
            d_gas = std::min(5, d_gas + 1 + (h2 > 0.55f ? 1 : 0));
        }

        if (is_in(iso, {"CHN", "USA", "IND", "AUS", "RUS", "IDN", "ZAF", "POL", "DEU", "KAZ", "UKR"})) {
            d_coal = std::min(5, d_coal + 2 + (h3 > 0.48f ? 1 : 0));
        } else if (is_in(iso, {"COL", "TUR", "CAN", "MNG", "VNM", "CZE", "GBR", "BRA"})) {
            d_coal = std::min(5, d_coal + 1 + (h3 > 0.55f ? 1 : 0));
        }

        if (is_in(iso, {"AUS", "BRA", "CHN", "IND", "RUS", "UKR", "CAN", "USA", "SWE", "ZAF", "KAZ", "IRN"})) {
            d_steel = std::min(5, d_steel + 2 + (h4 > 0.45f ? 1 : 0));
        } else if (is_in(iso, {"DEU", "FRA", "JPN", "KOR", "TUR", "MEX", "PER", "CHL", "ITA", "ESP"})) {
            d_steel = std::min(5, d_steel + 1 + (h4 > 0.55f ? 1 : 0));
        }

        if (is_in(iso, {"CHN", "RUS", "VNM", "BRA", "AUS", "USA", "IND", "COD", "ZAF", "CAN", "KAZ"})) {
            d_rare = std::min(5, d_rare + 2 + (h5 > 0.50f ? 1 : 0));
        } else if (is_in(iso, {"KOR", "JPN", "SWE", "FIN", "NOR", "CHL", "ARG", "BOL", "IDN", "MYS", "TUR", "UKR"})) {
            d_rare = std::min(5, d_rare + 1 + (h5 > 0.55f ? 1 : 0));
        }

        // Capitals always have at least moderate industrial extraction baseline
        if (r.is_capital) {
            d_oil = std::max(1, d_oil);
            d_gas = std::max(1, d_gas);
            d_coal = std::max(1, d_coal);
            d_steel = std::max(2, d_steel);
            d_rare = std::max(1, d_rare);
        }

        r.dep_oil = static_cast<uint8_t>(std::clamp(d_oil, 0, 5));
        r.dep_gas = static_cast<uint8_t>(std::clamp(d_gas, 0, 5));
        r.dep_coal = static_cast<uint8_t>(std::clamp(d_coal, 0, 5));
        r.dep_steel = static_cast<uint8_t>(std::clamp(d_steel, 0, 5));
        r.dep_rare = static_cast<uint8_t>(std::clamp(d_rare, 0, 5));

        // Seed starting gas fields & coal mines proportionally to regional deposits
        r.gas_fields = std::max(r.is_capital ? 1 : 0, static_cast<int32_t>(r.dep_gas) / 2);
        r.coal_mines = std::max(r.is_capital ? 1 : 0, static_cast<int32_t>(r.dep_coal) / 2);
        if (r.dep_oil >= 3 && r.oil_wells < 2) r.oil_wells = 2;
        if (r.dep_steel >= 3 && r.steel_mines < 2) r.steel_mines = 2;
        if (r.dep_rare >= 3 && r.tungsten_mines < 1) r.tungsten_mines = 1;
    }

    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        c.res_gas = std::max(140.0, c.res_oil * 0.95);
        c.res_coal = std::max(160.0, c.res_steel * 0.85);
        c.res_tungsten = std::max(60.0, c.res_tungsten);
    }
}

void PixelWarSim::init_starting_missiles() {
    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        if (!c.alive) continue;
        if (c.iso_code == "RUS") {
            c.missiles_iskander = 3;
            c.missiles_oreshnik = 1;
            c.missiles_solntsepek = 4;
        } else if (c.iso_code == "USA" || c.iso_code == "CHN") {
            c.missiles_iskander = 3;
            c.missiles_oreshnik = 1;
            c.missiles_solntsepek = 2;
        } else if (c.gdp_billions >= 800.0 || c.iso_code == "IRN" || c.iso_code == "PRK" ||
                   c.iso_code == "ISR" || c.iso_code == "TUR" || c.iso_code == "IND" || c.iso_code == "KOR") {
            c.missiles_iskander = 2;
            c.missiles_oreshnik = (c.gdp_billions >= 1800.0) ? 1 : 0;
            c.missiles_solntsepek = 2;
        } else if (c.gdp_billions >= 180.0) {
            c.missiles_iskander = 1;
            c.missiles_oreshnik = 0;
            c.missiles_solntsepek = 1;
        } else {
            c.missiles_iskander = 0;
            c.missiles_oreshnik = 0;
            c.missiles_solntsepek = 0;
        }
    }
}

// =========================================================================
// TRADE ROUTES, RESOURCE CONTRACTS & ARMS / FLEET / MERCENARY MARKET
// =========================================================================
bool PixelWarSim::country_has_coastal_access(int32_t cid) const {
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id == cid && rkv.second.is_coastal) {
            return true;
        }
    }
    return false;
}

bool PixelWarSim::has_land_trade_corridor(int32_t a, int32_t b) const {
    if (a == b) return true;
    if (are_neighbors(a, b)) return true;

    std::queue<int32_t> q;
    std::unordered_set<int32_t> visited;
    q.push(a);
    visited.insert(a);
    int steps = 0;
    while (!q.empty() && steps < 96) {
        int32_t cur = q.front();
        q.pop();
        steps++;
        auto nit = country_neighbors.find(cur);
        if (nit == country_neighbors.end()) continue;
        for (int32_t nb : nit->second) {
            if (nb == b) return true;
            if (visited.count(nb)) continue;
            auto cit = countries.find(nb);
            if (cit == countries.end() || !cit->second.alive) continue;
            if (are_at_war(a, nb) || are_at_war(b, nb)) continue;
            // Transit permitted via allies, countries with military access, or friendly neutral states
            bool transit_ok = are_allies(a, nb) || are_allies(b, nb) ||
                              has_military_access(a, nb) || has_military_access(b, nb) ||
                              (get_relations_internal(a, nb) >= 0.0 && get_relations_internal(b, nb) >= 0.0);
            if (transit_ok) {
                visited.insert(nb);
                q.push(nb);
            }
        }
    }
    return false;
}

Dictionary PixelWarSim::check_trade_route(int32_t country_a, int32_t country_b) const {
    Dictionary d;
    d["valid"] = false;
    d["route_type"] = String("none");
    d["route_ru"] = String("Нет маршрута");
    d["transit_days"] = 3;
    d["reason"] = String("Страна не найдена");

    if (country_a == country_b || !countries.count(country_a) || !countries.count(country_b)) return d;
    const CountryData &ca = countries.at(country_a);
    const CountryData &cb = countries.at(country_b);
    if (!ca.alive || !cb.alive) {
        d["reason"] = String("Государство не активно");
        return d;
    }
    if (are_at_war(country_a, country_b)) {
        d["reason"] = String("Торговля невозможна в состоянии войны");
        return d;
    }
    if ((ca.un_sanctions_days > 0 || ca.npt_isolation_days > 0 || cb.un_sanctions_days > 0 || cb.npt_isolation_days > 0) &&
        !are_allies(country_a, country_b)) {
        d["reason"] = String("Действует торговое эмбарго / санкции ООН");
        return d;
    }

    float sc = grid_scale_factor();
    float dist = std::hypot(ca.cap_x - cb.cap_x, ca.cap_y - cb.cap_y);
    int32_t tdays = std::clamp(2 + static_cast<int32_t>(dist / std::max(80.0f, 360.0f * sc)), 2, 5);
    d["transit_days"] = tdays;

    bool land_ok = has_land_trade_corridor(country_a, country_b);
    bool sea_ok = country_has_coastal_access(country_a) && country_has_coastal_access(country_b);

    if (land_ok) {
        d["valid"] = true;
        d["route_type"] = String("land");
        d["route_ru"] = String(are_neighbors(country_a, country_b) ? "Прямой сухопутный маршрут" : "Сухопутный транзит");
        d["reason"] = String("Торговый маршрут открыт");
    } else if (sea_ok) {
        d["valid"] = true;
        d["route_type"] = String("sea");
        d["route_ru"] = String("Морской торговый маршрут");
        d["reason"] = String("Морские порты обеих стран открыты");
    } else {
        d["reason"] = String("Нет сухопутного транзита через друзей и нет выхода к морю у одной из сторон");
    }
    return d;
}

void PixelWarSim::cancel_trade_between(int32_t a, int32_t b, const std::string &reason) {
    bool any_canceled = false;
    for (auto it = trade_contracts.begin(); it != trade_contracts.end();) {
        if ((it->buyer_id == a && it->seller_id == b) || (it->buyer_id == b && it->seller_id == a)) {
            any_canceled = true;
            it = trade_contracts.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = arms_shipments.begin(); it != arms_shipments.end();) {
        if ((it->buyer_id == a && it->seller_id == b) || (it->buyer_id == b && it->seller_id == a)) {
            any_canceled = true;
            it = arms_shipments.erase(it);
        } else {
            ++it;
        }
    }
    if (any_canceled && (a == human_country_id || b == human_country_id)) {
        std::string na = countries.count(a) ? countries[a].name : "";
        std::string nb = countries.count(b) ? countries[b].name : "";
        push_event("trade", "Торговые контракты между " + na + " и " + nb + " разорваны (" + reason + ")",
                   countries.count(a) ? countries[a].cap_x : 0.0f,
                   countries.count(a) ? countries[a].cap_y : 0.0f, a, b);
    }
}

Dictionary PixelWarSim::evaluate_resource_trade(int32_t buyer_id, int32_t seller_id,
                                                const String &res_type, double daily_amount) const {
    Dictionary d;
    d["ok"] = false;
    d["accepted"] = false;
    d["unit_price"] = 3.0;
    d["daily_cost"] = 0.0;
    d["reason"] = String("Некорректные параметры");

    std::string rt = res_type.utf8().get_data();
    if (rt != "oil" && rt != "gas" && rt != "coal" && rt != "steel" && rt != "rare") return d;
    if (daily_amount < 1.0 || daily_amount > 120.0) return d;

    Dictionary route = check_trade_route(buyer_id, seller_id);
    d["route_type"] = route["route_type"];
    d["route_ru"] = route["route_ru"];
    if (!static_cast<bool>(route["valid"])) {
        d["reason"] = route["reason"];
        return d;
    }

    const CountryData &buyer = countries.at(buyer_id);
    const CountryData &seller = countries.at(seller_id);
    double rel = get_relations_internal(buyer_id, seller_id);
    bool ally = are_allies(buyer_id, seller_id);
    double seller_stock = get_country_res_val(seller, rt);
    double seller_prod = get_country_res_prod(seller, rt);
    double seller_net = get_country_res_net(seller, rt);

    double price = base_resource_price(rt);
    if (ally) price *= 0.85;
    else if (rel >= 40.0) price *= 0.94;
    else if (rel <= -10.0) price *= 1.25;
    if (seller_stock < 80.0) price *= 1.18;
    price = std::round(price * 100.0) / 100.0;
    double daily_cost = std::round(price * daily_amount * 10.0) / 10.0;

    d["unit_price"] = price;
    d["daily_cost"] = daily_cost;
    d["seller_stock"] = std::round(seller_stock * 10.0) / 10.0;
    d["seller_prod"] = std::round(seller_prod * 10.0) / 10.0;
    d["seller_net"] = std::round(seller_net * 10.0) / 10.0;

    if (buyer.treasury < daily_cost * 2.0) {
        d["reason"] = String("Недостаточно средств в казне для оплаты контракта");
        return d;
    }

    // Check seller willingness (AI rules; human partner can accept in MP)
    if (rel < -30.0 && !ally) {
        d["reason"] = String("Правительство продавца отказывает в поставках из-за враждебных отношений");
        return d;
    }
    if (seller_stock < daily_amount * 2.5 && seller_prod < daily_amount * 0.75) {
        d["reason"] = String("У продавца недостаточно свободных объёмов этого сырья для экспорта");
        return d;
    }

    d["ok"] = true;
    d["accepted"] = true;
    d["reason"] = String("Продавец согласен заключить долгосрочный контракт");
    return d;
}

Dictionary PixelWarSim::cmd_create_trade_contract(int32_t buyer_id, int32_t seller_id,
                                                  const String &res_type, double daily_amount,
                                                  bool force_accept) {
    Dictionary res;
    res["ok"] = false;
    res["contract_id"] = -1;
    res["message"] = String("Не удалось заключить торговый контракт.");

    Dictionary ev = evaluate_resource_trade(buyer_id, seller_id, res_type, daily_amount);
    if (!force_accept && !static_cast<bool>(ev.get("accepted", false))) {
        res["message"] = ev.get("reason", String("Контракт отклонён."));
        return res;
    }
    Dictionary route = check_trade_route(buyer_id, seller_id);
    if (!static_cast<bool>(route["valid"])) {
        res["message"] = route["reason"];
        return res;
    }

    std::string rt = res_type.utf8().get_data();
    // Limit duplicate identical active contracts between same pair & resource by updating existing one
    for (auto &tc : trade_contracts) {
        if (tc.active && tc.buyer_id == buyer_id && tc.seller_id == seller_id && tc.resource_type == rt) {
            tc.daily_amount = std::min(120.0, tc.daily_amount + daily_amount);
            tc.unit_price = static_cast<double>(ev.get("unit_price", base_resource_price(rt)));
            tc.daily_cost = std::round(tc.daily_amount * tc.unit_price * 10.0) / 10.0;
            res["ok"] = true;
            res["contract_id"] = tc.id;
            res["message"] = String::utf8(("Контракт расширен: " + res_type_to_ru(rt) + " (" +
                                           std::to_string(static_cast<int>(std::round(tc.daily_amount))) + "/д)").c_str());
            adjust_relations_internal(buyer_id, seller_id, 3.0);
            return res;
        }
    }

    ResourceTradeContract tc;
    tc.id = next_trade_contract_id++;
    tc.buyer_id = buyer_id;
    tc.seller_id = seller_id;
    tc.resource_type = rt;
    tc.daily_amount = daily_amount;
    tc.unit_price = static_cast<double>(ev.get("unit_price", base_resource_price(rt)));
    tc.daily_cost = std::round(tc.daily_amount * tc.unit_price * 10.0) / 10.0;
    tc.route_type = String(route.get("route_type", "land")).utf8().get_data();
    tc.active = true;
    int32_t cid = tc.id;
    trade_contracts.push_back(std::move(tc));

    adjust_relations_internal(buyer_id, seller_id, 5.0);
    const CountryData &cb = countries.at(buyer_id);
    const CountryData &cs = countries.at(seller_id);
    std::string msg = "Торговый контракт: " + cb.name + " закупает " + res_type_to_ru(rt) +
                      " (" + std::to_string(static_cast<int>(std::round(daily_amount))) + "/д) у " + cs.name;
    push_event("trade", msg, cb.cap_x, cb.cap_y, buyer_id, seller_id);

    res["ok"] = true;
    res["contract_id"] = cid;
    res["message"] = String::utf8(msg.c_str());
    return res;
}

bool PixelWarSim::cmd_cancel_trade_contract(int32_t country_id, int32_t contract_id) {
    for (auto it = trade_contracts.begin(); it != trade_contracts.end(); ++it) {
        if (it->id == contract_id && (it->buyer_id == country_id || it->seller_id == country_id)) {
            std::string rt = res_type_to_ru(it->resource_type);
            int32_t other = (it->buyer_id == country_id) ? it->seller_id : it->buyer_id;
            trade_contracts.erase(it);
            if (countries.count(country_id)) {
                push_event("trade", "Торговый контракт на «" + rt + "» расторгнут",
                           countries[country_id].cap_x, countries[country_id].cap_y, country_id, other);
            }
            return true;
        }
    }
    return false;
}

Array PixelWarSim::get_trade_contracts(int32_t country_id) const {
    Array arr;
    for (const auto &tc : trade_contracts) {
        if (!tc.active) continue;
        if (country_id > 0 && tc.buyer_id != country_id && tc.seller_id != country_id) continue;
        Dictionary d;
        d["id"] = tc.id;
        d["buyer_id"] = tc.buyer_id;
        d["seller_id"] = tc.seller_id;
        d["buyer_name"] = countries.count(tc.buyer_id) ? String::utf8(countries.at(tc.buyer_id).name.c_str()) : String("");
        d["seller_name"] = countries.count(tc.seller_id) ? String::utf8(countries.at(tc.seller_id).name.c_str()) : String("");
        d["resource_type"] = String::utf8(tc.resource_type.c_str());
        d["resource_ru"] = String::utf8(res_type_to_ru(tc.resource_type).c_str());
        d["daily_amount"] = tc.daily_amount;
        d["unit_price"] = tc.unit_price;
        d["daily_cost"] = tc.daily_cost;
        d["route_type"] = String::utf8(tc.route_type.c_str());
        d["route_ru"] = String::utf8((tc.route_type == "sea") ? "Морской маршрут" : "Сухопутный транзит");
        d["is_import"] = (tc.buyer_id == country_id);
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarSim::evaluate_arms_deal(int32_t buyer_id, int32_t seller_id,
                                           const String &unit_type, int32_t count, bool is_mercenary) const {
    Dictionary d;
    d["ok"] = false;
    d["accepted"] = false;
    d["total_cost"] = 0.0;
    d["transit_days"] = 3;
    d["reason"] = String("Некорректные параметры заказа");

    if (count < 1 || count > 10) return d;
    std::string ut = unit_type.utf8().get_data();
    auto uit = unit_index.find(ut);
    if (uit == unit_index.end()) return d;
    const UnitTypeDef &def = unit_catalog[uit->second];

    Dictionary route = check_trade_route(buyer_id, seller_id);
    d["route_type"] = route["route_type"];
    d["route_ru"] = route["route_ru"];
    d["transit_days"] = route["transit_days"];
    if (!static_cast<bool>(route["valid"])) {
        d["reason"] = route["reason"];
        return d;
    }

    const CountryData &buyer = countries.at(buyer_id);
    const CountryData &seller = countries.at(seller_id);
    if (def.domain == 2 && !country_has_coastal_access(buyer_id)) {
        d["reason"] = String("Для покупки боевых кораблей и подлодок необходим выход к морю и порт");
        return d;
    }

    double rel = get_relations_internal(buyer_id, seller_id);
    bool ally = are_allies(buyer_id, seller_id);
    double unit_val = def.cost_treasury + def.cost_steel * 2.1 + def.cost_oil * 1.9 + def.cost_tungsten * 3.6;
    if (is_mercenary) {
        // Ready-to-fight infantry / volunteer battalion for elevated treasury fee (0 manpower cost to buyer!)
        unit_val = std::max(340.0, def.cost_treasury * 2.4 + def.cost_steel * 2.2);
    }
    double rel_mult = ally ? 0.88 : (rel >= 35.0 ? 0.96 : (rel >= 0.0 ? 1.12 : 1.32));
    double total_cost = std::round(unit_val * static_cast<double>(count) * rel_mult);

    d["unit_name"] = String::utf8(def.name.c_str());
    d["domain"] = def.domain;
    d["total_cost"] = total_cost;
    d["is_mercenary"] = is_mercenary;

    if (buyer.treasury < total_cost) {
        d["reason"] = String("Недостаточно средств в казне для оплаты закупки");
        return d;
    }
    if (rel < -20.0 && !ally) {
        d["reason"] = String("Продавец отказывается поставлять вооружение недружественному государству");
        return d;
    }
    if (!seller.wars_with.empty() && !ally && seller.is_ai) {
        d["reason"] = String("Продавец сам ведёт войну и сохраняет вооружение для собственной армии");
        return d;
    }
    if (!is_mercenary && def.req_mil_factories >= 3 && compute_country_mil_factories(seller_id) < 2 && seller.is_ai) {
        d["reason"] = String("У выбранной страны нет развитого ВПК для экспорта этого класса техники");
        return d;
    }
    if (def.domain == 2 && !country_has_coastal_access(seller_id)) {
        d["reason"] = String("У продавца нет верфей и выхода к морю для поставки кораблей");
        return d;
    }

    d["ok"] = true;
    d["accepted"] = true;
    d["reason"] = String("Поставщик готов выполнить военный контракт");
    return d;
}

Dictionary PixelWarSim::cmd_execute_arms_trade(int32_t buyer_id, int32_t seller_id,
                                               const String &unit_type, int32_t count,
                                               int32_t dest_region_id, bool is_mercenary,
                                               bool force_accept) {
    Dictionary res;
    res["ok"] = false;
    res["shipment_id"] = -1;
    res["message"] = String("Не удалось оформить военную закупку.");

    Dictionary ev = evaluate_arms_deal(buyer_id, seller_id, unit_type, count, is_mercenary);
    if (!force_accept && !static_cast<bool>(ev.get("accepted", false))) {
        res["message"] = ev.get("reason", String("Контракт отклонён поставщиком."));
        return res;
    }

    std::string ut = unit_type.utf8().get_data();
    auto uit = unit_index.find(ut);
    if (uit == unit_index.end()) return res;
    const UnitTypeDef &def = unit_catalog[uit->second];

    CountryData &buyer = countries[buyer_id];
    CountryData &seller = countries[seller_id];
    double total_cost = static_cast<double>(ev.get("total_cost", 400.0));
    if (buyer.treasury < total_cost) {
        res["message"] = String("Недостаточно средств в казне.");
        return res;
    }

    // Validate destination (Military Base if < 0, else owned region; coastal region for navy!)
    int32_t final_dest = dest_region_id;
    if (def.domain == 2) {
        bool valid_coast = (final_dest > 0 && regions.count(final_dest) &&
                            regions[final_dest].owner_id == buyer_id && regions[final_dest].is_coastal);
        if (!valid_coast) {
            final_dest = 0;
            for (const auto &rkv : regions) {
                if (rkv.second.owner_id == buyer_id && rkv.second.is_coastal) {
                    final_dest = rkv.first;
                    if (rkv.second.dockyards > 0 || rkv.second.is_capital) break;
                }
            }
        }
        if (final_dest <= 0) {
            res["message"] = String("Нет доступного морского порта для приёма кораблей.");
            return res;
        }
    } else if (final_dest < 0) {
        int32_t bid = -final_dest;
        if (!military_bases.count(bid) || military_bases[bid].owner_id != buyer_id || military_bases[bid].build_days_left > 0) {
            final_dest = 0;
        }
    } else if (final_dest > 0) {
        if (!regions.count(final_dest) || regions[final_dest].owner_id != buyer_id) {
            final_dest = 0;
        }
    }
    if (final_dest == 0) {
        for (const auto &rkv : regions) {
            if (rkv.second.owner_id == buyer_id) {
                final_dest = rkv.first;
                if (rkv.second.is_capital) break;
            }
        }
    }

    buyer.treasury -= total_cost;
    seller.treasury += total_cost;
    // Seller ships from military stockpiles/warehouses
    seller.res_steel = std::max(0.0, seller.res_steel - def.cost_steel * 0.35 * count);
    if (is_mercenary) {
        int64_t mp_pool = std::min<int64_t>(seller.manpower / 4, def.cost_manpower * count / 2);
        seller.manpower = std::max<int64_t>(0, seller.manpower - mp_pool);
    }

    std::string mname;
    auto mit = def.national_models.find(seller.iso_code);
    mname = (mit != def.national_models.end()) ? mit->second : def.name;
    if (is_mercenary) {
        mname = "Контрактный батальон («" + seller.name + "»)";
    }

    int32_t tdays = std::clamp(static_cast<int32_t>(ev.get("transit_days", 3)), 2, 5);
    ArmsShipment sh;
    sh.id = next_arms_shipment_id++;
    sh.buyer_id = buyer_id;
    sh.seller_id = seller_id;
    sh.unit_type = ut;
    sh.model_name = mname;
    sh.count = count;
    sh.total_cost = total_cost;
    sh.dest_region_id = final_dest;
    sh.days_left = tdays;
    sh.total_days = tdays;
    sh.is_mercenary = is_mercenary;
    int32_t sid = sh.id;
    arms_shipments.push_back(std::move(sh));

    adjust_relations_internal(buyer_id, seller_id, 4.0);
    std::string msg = "Военный контракт: " + buyer.name + " закупил " + std::to_string(count) + "x " + mname +
                      " у " + seller.name + " (прибытие через " + std::to_string(tdays) + " дн.)";
    push_event("trade", msg, buyer.cap_x, buyer.cap_y, buyer_id, seller_id);

    res["ok"] = true;
    res["shipment_id"] = sid;
    res["message"] = String::utf8(msg.c_str());
    return res;
}

Dictionary PixelWarSim::cmd_sell_arms_to_country(int32_t seller_id, int32_t buyer_id,
                                                 const String &unit_type, int32_t count,
                                                 bool force_accept) {
    Dictionary res;
    res["ok"] = false;
    res["message"] = String("Не удалось продать вооружение.");
    if (count < 1 || count > 10) return res;
    if (!countries.count(seller_id) || !countries.count(buyer_id)) return res;

    Dictionary route = check_trade_route(seller_id, buyer_id);
    if (!static_cast<bool>(route["valid"])) {
        res["message"] = route["reason"];
        return res;
    }

    std::string ut = unit_type.utf8().get_data();
    auto uit = unit_index.find(ut);
    if (uit == unit_index.end()) return res;
    const UnitTypeDef &def = unit_catalog[uit->second];

    CountryData &seller = countries[seller_id];
    CountryData &buyer = countries[buyer_id];
    if (def.domain == 2 && !country_has_coastal_access(buyer_id)) {
        res["message"] = String("У покупателя нет выхода к морю для приёма кораблей.");
        return res;
    }

    double rel = get_relations_internal(seller_id, buyer_id);
    if (!force_accept && rel < -20.0 && !are_allies(seller_id, buyer_id)) {
        res["message"] = String("Покупатель отказывается приобретать технику из-за напряжённых отношений.");
        return res;
    }

    // Collect seller's own non-combat units of this type to export
    std::vector<int32_t> candidate_uids;
    for (const auto &ukv : units) {
        if (ukv.second.country_id == seller_id && ukv.second.type_id == ut && !ukv.second.in_combat) {
            candidate_uids.push_back(ukv.first);
        }
    }
    if (static_cast<int32_t>(candidate_uids.size()) < count) {
        res["message"] = String("На складах и в строю недостаточно свободных единиц этого типа для продажи.");
        return res;
    }

    double unit_val = (def.cost_treasury + def.cost_steel * 1.9 + def.cost_oil * 1.5 + def.cost_tungsten * 3.0) * 0.82;
    double total_price = std::round(unit_val * static_cast<double>(count));
    if (!force_accept && buyer.treasury < total_price * 0.65) {
        res["message"] = String("У страны-покупателя недостаточно средств в казне для оплаты партии.");
        return res;
    }
    double paid = std::min(buyer.treasury, total_price);

    std::string model_label = units[candidate_uids[0]].model_name;
    for (int32_t i = 0; i < count; ++i) {
        units.erase(candidate_uids[i]);
    }
    buyer.treasury -= paid;
    seller.treasury += paid;

    int32_t dest_rid = 0;
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id == buyer_id && (def.domain != 2 || rkv.second.is_coastal)) {
            dest_rid = rkv.first;
            if (rkv.second.is_capital) break;
        }
    }
    int32_t tdays = std::clamp(static_cast<int32_t>(route.get("transit_days", 3)), 2, 5);
    ArmsShipment sh;
    sh.id = next_arms_shipment_id++;
    sh.buyer_id = buyer_id;
    sh.seller_id = seller_id;
    sh.unit_type = ut;
    sh.model_name = model_label;
    sh.count = count;
    sh.total_cost = paid;
    sh.dest_region_id = dest_rid;
    sh.days_left = tdays;
    sh.total_days = tdays;
    sh.is_mercenary = false;
    arms_shipments.push_back(std::move(sh));

    adjust_relations_internal(seller_id, buyer_id, 5.0);
    std::string msg = "Экспорт вооружений: " + seller.name + " продал " + std::to_string(count) + "x " +
                      model_label + " стране " + buyer.name + " (+" + std::to_string(static_cast<int>(paid)) + " казны)";
    push_event("trade", msg, seller.cap_x, seller.cap_y, seller_id, buyer_id);
    res["ok"] = true;
    res["message"] = String::utf8(msg.c_str());
    return res;
}

Array PixelWarSim::get_arms_shipments(int32_t country_id) const {
    Array arr;
    for (const auto &sh : arms_shipments) {
        if (country_id > 0 && sh.buyer_id != country_id && sh.seller_id != country_id) continue;
        Dictionary d;
        d["id"] = sh.id;
        d["buyer_id"] = sh.buyer_id;
        d["seller_id"] = sh.seller_id;
        d["buyer_name"] = countries.count(sh.buyer_id) ? String::utf8(countries.at(sh.buyer_id).name.c_str()) : String("");
        d["seller_name"] = countries.count(sh.seller_id) ? String::utf8(countries.at(sh.seller_id).name.c_str()) : String("");
        d["unit_type"] = String::utf8(sh.unit_type.c_str());
        d["model_name"] = String::utf8(sh.model_name.c_str());
        d["count"] = sh.count;
        d["total_cost"] = sh.total_cost;
        d["dest_region_id"] = sh.dest_region_id;
        std::string dest_name = "Столица";
        if (sh.dest_region_id < 0 && military_bases.count(-sh.dest_region_id)) {
            dest_name = military_bases.at(-sh.dest_region_id).name;
        } else if (sh.dest_region_id > 0 && regions.count(sh.dest_region_id)) {
            dest_name = "г. " + regions.at(sh.dest_region_id).city_name;
        }
        d["dest_name"] = String::utf8(dest_name.c_str());
        d["days_left"] = sh.days_left;
        d["total_days"] = sh.total_days;
        d["is_mercenary"] = sh.is_mercenary;
        d["is_incoming"] = (sh.buyer_id == country_id);
        arr.append(d);
    }
    return arr;
}

Dictionary PixelWarSim::get_world_market_info(int32_t country_id) const {
    Dictionary out;
    out["has_coast"] = country_has_coastal_access(country_id);
    out["contracts"] = get_trade_contracts(country_id);
    out["shipments"] = get_arms_shipments(country_id);

    // Count player's own sellable non-combat units by type
    std::unordered_map<std::string, int32_t> own_counts;
    for (const auto &ukv : units) {
        if (ukv.second.country_id == country_id && !ukv.second.in_combat) {
            own_counts[ukv.second.type_id]++;
        }
    }
    Dictionary own_dict;
    for (const auto &kv : own_counts) {
        own_dict[String::utf8(kv.first.c_str())] = kv.second;
    }
    out["own_sellable_units"] = own_dict;

    // Trade partner directory sorted by GDP + friendliness
    Array partners;
    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        if (!c.alive || c.id == country_id) continue;
        Dictionary pd;
        pd["id"] = c.id;
        pd["iso"] = String::utf8(c.iso_code.c_str());
        pd["name"] = String::utf8(c.name.c_str());
        pd["is_ai"] = c.is_ai;
        pd["gdp"] = c.gdp_billions;
        pd["treasury"] = std::round(c.treasury);
        pd["relations"] = std::round(get_relations_internal(country_id, c.id));
        pd["ally"] = are_allies(country_id, c.id);
        pd["at_war"] = are_at_war(country_id, c.id);
        pd["sanctioned"] = (c.un_sanctions_days > 0 || c.npt_isolation_days > 0);
        pd["has_coast"] = country_has_coastal_access(c.id);
        pd["mil_factories"] = compute_country_mil_factories(c.id);
        pd["oil"] = std::round(c.res_oil);
        pd["gas"] = std::round(c.res_gas);
        pd["coal"] = std::round(c.res_coal);
        pd["steel"] = std::round(c.res_steel);
        pd["rare"] = std::round(c.res_tungsten);
        pd["prod_oil"] = std::round(c.prod_oil * 10.0) / 10.0;
        pd["prod_gas"] = std::round(c.prod_gas * 10.0) / 10.0;
        pd["prod_coal"] = std::round(c.prod_coal * 10.0) / 10.0;
        pd["prod_steel"] = std::round(c.prod_steel * 10.0) / 10.0;
        pd["prod_rare"] = std::round(c.prod_rare * 10.0) / 10.0;
        partners.append(pd);
    }
    out["partners"] = partners;

    // Delivery destinations for buyer (Military Bases + Coastal Ports + Major Cities)
    Array dests;
    for (const auto &bkv : military_bases) {
        if (bkv.second.owner_id == country_id && bkv.second.build_days_left <= 0) {
            Dictionary dd;
            dd["id"] = -bkv.first;
            dd["name"] = String::utf8(("[Военная база] " + bkv.second.name).c_str());
            dd["is_coastal"] = false;
            dd["is_base"] = true;
            dests.append(dd);
        }
    }
    for (const auto &rkv : regions) {
        if (rkv.second.owner_id != country_id) continue;
        if (!rkv.second.is_capital && !rkv.second.is_coastal && rkv.second.mil_factories < 2 && dests.size() >= 24) continue;
        Dictionary dd;
        dd["id"] = rkv.first;
        std::string tag = rkv.second.is_coastal ? "[Порт / Город] " : (rkv.second.is_capital ? "[Столица] " : "[Аэродром / Город] ");
        dd["name"] = String::utf8((tag + rkv.second.city_name + " (" + rkv.second.name + ")").c_str());
        dd["is_coastal"] = rkv.second.is_coastal;
        dd["is_base"] = false;
        dests.append(dd);
    }
    out["destinations"] = dests;
    return out;
}

void PixelWarSim::step_trade_daily() {
    for (auto &ckv : countries) {
        CountryData &c = ckv.second;
        c.trade_oil = 0.0;
        c.trade_gas = 0.0;
        c.trade_coal = 0.0;
        c.trade_steel = 0.0;
        c.trade_rare = 0.0;
        c.trade_treasury_daily = 0.0;
    }

    // 1. Execute active daily resource contracts
    for (auto it = trade_contracts.begin(); it != trade_contracts.end();) {
        if (!it->active || !countries.count(it->buyer_id) || !countries.count(it->seller_id)) {
            it = trade_contracts.erase(it);
            continue;
        }
        Dictionary route = check_trade_route(it->buyer_id, it->seller_id);
        if (!static_cast<bool>(route["valid"])) {
            std::string reason = String(route.get("reason", "маршрут перекрыт")).utf8().get_data();
            if (it->buyer_id == human_country_id || it->seller_id == human_country_id) {
                push_event("trade", "Контракт на «" + res_type_to_ru(it->resource_type) + "» прекращён: " + reason,
                           countries[it->buyer_id].cap_x, countries[it->buyer_id].cap_y, it->buyer_id, it->seller_id);
            }
            it = trade_contracts.erase(it);
            continue;
        }

        CountryData &buyer = countries[it->buyer_id];
        CountryData &seller = countries[it->seller_id];
        double avail = get_country_res_val(seller, it->resource_type);
        double amt = std::min(it->daily_amount, avail);
        double cost = amt * it->unit_price;
        if (buyer.treasury < cost && it->unit_price > 0.01) {
            amt = std::max(0.0, buyer.treasury / it->unit_price);
            cost = amt * it->unit_price;
        }
        if (amt > 0.05) {
            add_country_res_val(seller, it->resource_type, -amt);
            add_country_res_val(buyer, it->resource_type, amt);
            buyer.treasury = std::max(0.0, buyer.treasury - cost);
            seller.treasury += cost;
            buyer.trade_treasury_daily -= cost;
            seller.trade_treasury_daily += cost;

            auto add_tr = [](CountryData &cc, const std::string &rt, double v) {
                if (rt == "oil") cc.trade_oil += v;
                else if (rt == "gas") cc.trade_gas += v;
                else if (rt == "coal") cc.trade_coal += v;
                else if (rt == "steel") cc.trade_steel += v;
                else if (rt == "rare") cc.trade_rare += v;
            };
            add_tr(buyer, it->resource_type, amt);
            add_tr(seller, it->resource_type, -amt);
        }
        ++it;
    }

    // 2. Deliver pending arms, naval vessels, submarines & mercenary cohorts
    for (auto it = arms_shipments.begin(); it != arms_shipments.end();) {
        if (!countries.count(it->buyer_id) || !countries[it->buyer_id].alive ||
            are_at_war(it->buyer_id, it->seller_id)) {
            it = arms_shipments.erase(it);
            continue;
        }
        it->days_left--;
        if (it->days_left <= 0) {
            auto uit = unit_index.find(it->unit_type);
            if (uit != unit_index.end()) {
                const UnitTypeDef &def = unit_catalog[uit->second];
                float ev_x = countries[it->buyer_id].cap_x;
                float ev_y = countries[it->buyer_id].cap_y;
                std::string loc_name = countries[it->buyer_id].capital_name;

                if (it->dest_region_id < 0 && def.domain != 2 && military_bases.count(-it->dest_region_id) &&
                    military_bases[-it->dest_region_id].owner_id == it->buyer_id) {
                    const MilitaryBaseData &mb = military_bases[-it->dest_region_id];
                    ev_x = mb.x;
                    ev_y = mb.y;
                    loc_name = mb.name;
                    for (int32_t k = 0; k < it->count; ++k) {
                        int32_t uid = spawn_unit_at_point(it->buyer_id, def, mb.x, mb.y, "", mb.id);
                        if (uid > 0 && units.count(uid)) units[uid].model_name = it->model_name;
                    }
                } else {
                    const RegionData *spawn_r = nullptr;
                    if (it->dest_region_id > 0 && regions.count(it->dest_region_id) &&
                        regions[it->dest_region_id].owner_id == it->buyer_id &&
                        (def.domain != 2 || regions[it->dest_region_id].is_coastal)) {
                        spawn_r = &regions[it->dest_region_id];
                    }
                    if (!spawn_r) {
                        for (const auto &rkv : regions) {
                            if (rkv.second.owner_id == it->buyer_id && (def.domain != 2 || rkv.second.is_coastal)) {
                                spawn_r = &rkv.second;
                                if (rkv.second.is_capital) break;
                            }
                        }
                    }
                    if (spawn_r) {
                        ev_x = spawn_r->cx;
                        ev_y = spawn_r->cy;
                        loc_name = "г. " + spawn_r->city_name;
                        for (int32_t k = 0; k < it->count; ++k) {
                            int32_t uid = spawn_unit_now(it->buyer_id, def, *spawn_r, "");
                            if (uid > 0 && units.count(uid)) units[uid].model_name = it->model_name;
                        }
                    }
                }
                if (!countries[it->buyer_id].is_ai || it->buyer_id == human_country_id) {
                    push_event("trade",
                               "Прибыла партия вооружений: " + std::to_string(it->count) + "x " + it->model_name + " (" + loc_name + ")",
                               ev_x, ev_y, it->buyer_id, it->seller_id);
                }
            }
            it = arms_shipments.erase(it);
        } else {
            ++it;
        }
    }
}

// =========================================================================
// CONVENTIONAL BALLISTIC & ROCKET COMPLEXES (ISKANDER-M, ORESHNIK, SOLNTSEPEK)
// =========================================================================
double PixelWarSim::get_missile_range_cells(const std::string &mtype) const {
    const MissileSpec *sp = find_missile_spec(mtype);
    if (!sp) return 30.0 * grid_scale_factor();
    return sp->range_base_cells * static_cast<double>(grid_scale_factor());
}

Dictionary PixelWarSim::get_missile_arsenal_info(int32_t country_id) const {
    Dictionary out;
    if (!countries.count(country_id)) return out;
    const CountryData &c = countries.at(country_id);
    int32_t mil_facs = compute_country_mil_factories(country_id);

    Dictionary stocks;
    stocks["iskander"] = c.missiles_iskander;
    stocks["oreshnik"] = c.missiles_oreshnik;
    stocks["solntsepek"] = c.missiles_solntsepek;
    out["stock"] = stocks;
    out["mil_factories"] = mil_facs;

    Array catalog;
    for (const auto &sp : kMissileSpecs) {
        Dictionary md;
        md["id"] = String::utf8(sp.id);
        md["name"] = String::utf8(sp.name);
        md["role"] = String::utf8(sp.role);
        md["range_km"] = sp.range_km;
        md["range_cells"] = sp.range_base_cells * static_cast<double>(grid_scale_factor());
        md["cost_treasury"] = sp.cost_treasury;
        md["cost_steel"] = sp.cost_steel;
        md["cost_oil"] = sp.cost_oil;
        md["cost_rare"] = sp.cost_rare;
        md["build_days"] = sp.build_days;
        md["req_mil_factories"] = sp.req_mil_factories;
        int32_t cnt = (std::string(sp.id) == "iskander") ? c.missiles_iskander
                    : ((std::string(sp.id) == "oreshnik") ? c.missiles_oreshnik : c.missiles_solntsepek);
        md["stock"] = cnt;
        md["can_produce"] = (mil_facs >= sp.req_mil_factories &&
                             c.treasury >= sp.cost_treasury &&
                             c.res_steel >= sp.cost_steel &&
                             c.res_oil >= sp.cost_oil &&
                             c.res_tungsten >= sp.cost_rare);
        catalog.append(md);
    }
    out["catalog"] = catalog;

    Array queue_arr;
    for (const auto &mo : missile_production_queue) {
        if (mo.country_id != country_id) continue;
        Dictionary qd;
        qd["id"] = mo.id;
        qd["missile_type"] = String::utf8(mo.missile_type.c_str());
        qd["name"] = String::utf8(missile_type_to_ru(mo.missile_type).c_str());
        qd["count"] = mo.count;
        qd["days_left"] = mo.days_left;
        qd["total_days"] = mo.total_days;
        queue_arr.append(qd);
    }
    out["production_queue"] = queue_arr;

    // Available launch sites: Operational Military Bases + Capital Command + Mobile Frontline Artillery/MLRS
    Array launchers;
    for (const auto &bkv : military_bases) {
        if (bkv.second.owner_id == country_id && bkv.second.build_days_left <= 0) {
            Dictionary ld;
            ld["base_id"] = bkv.first;
            ld["name"] = String::utf8(("[База] " + bkv.second.name).c_str());
            ld["x"] = bkv.second.x;
            ld["y"] = bkv.second.y;
            ld["kind"] = String("base");
            launchers.append(ld);
        }
    }
    {
        Dictionary cap_l;
        cap_l["base_id"] = 0;
        cap_l["name"] = String::utf8(("[Штаб] " + c.capital_name).c_str());
        cap_l["x"] = c.cap_x;
        cap_l["y"] = c.cap_y;
        cap_l["kind"] = String("capital");
        launchers.append(cap_l);
    }
    // Add up to 6 frontline ground/MLRS divisions as mobile launch positions (great for TOS-1A Solntsepek!)
    int added_mob = 0;
    for (const auto &ukv : units) {
        if (added_mob >= 6) break;
        const UnitData &u = ukv.second;
        if (u.country_id != country_id || u.domain != 0 || u.garrison_base_id > 0) continue;
        if (u.type_id == "mlrs" || u.type_id == "artillery" || u.in_combat || added_mob < 2) {
            Dictionary ml;
            ml["base_id"] = -u.id; // Negative ID marks mobile unit launcher
            ml["name"] = String::utf8(("[Мобильный дивизион] " + u.model_name).c_str());
            ml["x"] = u.x;
            ml["y"] = u.y;
            ml["kind"] = String("mobile");
            launchers.append(ml);
            added_mob++;
        }
    }
    out["launchers"] = launchers;
    return out;
}

bool PixelWarSim::cmd_produce_missile(int32_t country_id, const String &missile_type, int32_t count) {
    if (count < 1 || count > 10 || !countries.count(country_id)) return false;
    std::string mt = missile_type.utf8().get_data();
    const MissileSpec *sp = find_missile_spec(mt);
    if (!sp) return false;

    CountryData &c = countries[country_id];
    int32_t mil_facs = compute_country_mil_factories(country_id);
    if (mil_facs < sp->req_mil_factories) return false;

    double ct = sp->cost_treasury * count;
    double cs = sp->cost_steel * count;
    double co = sp->cost_oil * count;
    double cr = sp->cost_rare * count;
    if (c.treasury < ct || c.res_steel < cs || c.res_oil < co || c.res_tungsten < cr) return false;

    c.treasury -= ct;
    c.res_steel -= cs;
    c.res_oil -= co;
    c.res_tungsten -= cr;

    double speed_mult = 1.0 + get_tech_bonus(c, "industry_output") * 0.35 + std::min(0.40, mil_facs * 0.015);
    int32_t days_req = std::clamp(static_cast<int32_t>(std::lround((sp->build_days * count) / speed_mult)), 2, 30);

    MissileProductionOrder ord;
    ord.id = next_missile_prod_id++;
    ord.country_id = country_id;
    ord.missile_type = mt;
    ord.count = count;
    ord.days_left = days_req;
    ord.total_days = days_req;
    missile_production_queue.push_back(std::move(ord));
    return true;
}

void PixelWarSim::step_missile_production_queue() {
    if (missile_production_queue.empty()) return;
    bool slow_day = ((sim_tick / 12) % 2 == 1);
    for (auto it = missile_production_queue.begin(); it != missile_production_queue.end();) {
        auto cit = countries.find(it->country_id);
        if (cit == countries.end() || !cit->second.alive) {
            it = missile_production_queue.erase(it);
            continue;
        }
        CountryData &c = cit->second;
        // Steel / rare metals shortage slows missile production by 50%!
        if ((c.steel_deficit || c.rare_deficit) && slow_day) {
            ++it;
            continue;
        }
        it->days_left--;
        if (it->days_left <= 0) {
            if (it->missile_type == "iskander") c.missiles_iskander += it->count;
            else if (it->missile_type == "oreshnik") c.missiles_oreshnik += it->count;
            else if (it->missile_type == "solntsepek") c.missiles_solntsepek += it->count;

            if (!c.is_ai || c.id == human_country_id) {
                push_event("military",
                           "Поступили в арсенал: " + std::to_string(it->count) + "x " + missile_type_to_ru(it->missile_type),
                           c.cap_x, c.cap_y, c.id);
            }
            it = missile_production_queue.erase(it);
        } else {
            ++it;
        }
    }
}

Dictionary PixelWarSim::cmd_launch_missile(int32_t country_id, const String &missile_type,
                                           float from_x, float from_y, float tx, float ty, int32_t base_id) {
    Dictionary res;
    res["ok"] = false;
    res["message"] = String("Не удалось выполнить ракетный пуск.");

    if (!countries.count(country_id)) return res;
    std::string mt = missile_type.utf8().get_data();
    const MissileSpec *sp = find_missile_spec(mt);
    if (!sp) return res;

    CountryData &c = countries[country_id];
    int32_t *stock_ptr = (mt == "iskander") ? &c.missiles_iskander
                       : ((mt == "oreshnik") ? &c.missiles_oreshnik : &c.missiles_solntsepek);
    if (*stock_ptr <= 0) {
        res["message"] = String("Нет готовых ракет этого типа в арсенале. Закажите производство.");
        return res;
    }

    // Resolve authoritative launch coordinates
    float lx = from_x;
    float ly = from_y;
    if (base_id > 0 && military_bases.count(base_id) &&
        military_bases[base_id].owner_id == country_id && military_bases[base_id].build_days_left <= 0) {
        lx = military_bases[base_id].x;
        ly = military_bases[base_id].y;
    } else if (base_id < 0 && units.count(-base_id) && units[-base_id].country_id == country_id) {
        lx = units[-base_id].x;
        ly = units[-base_id].y;
    } else if (lx <= 0.1f && ly <= 0.1f) {
        lx = c.cap_x;
        ly = c.cap_y;
    }

    tx = std::clamp(tx, 1.0f, static_cast<float>(grid_w - 2));
    ty = std::clamp(ty, 1.0f, static_cast<float>(grid_h - 2));

    double max_range = get_missile_range_cells(mt);
    double dist = static_cast<double>(std::hypot(tx - lx, ty - ly));
    if (dist > max_range * 1.04) {
        res["message"] = String::utf8(("Цель вне радиуса действия комплекса " + std::string(sp->name) +
                                       " (макс. " + std::to_string(sp->range_km) + " км).").c_str());
        return res;
    }

    (*stock_ptr)--;
    // Small operational launch fuel draw
    c.res_oil = std::max(0.0, c.res_oil - (mt == "oreshnik" ? 6.0 : 2.0));

    int gx = std::clamp(static_cast<int>(tx), 0, grid_w - 1);
    int gy = std::clamp(static_cast<int>(ty), 0, grid_h - 1);
    size_t gidx = static_cast<size_t>(gy) * grid_w + gx;
    int32_t target_cid = cell_owner[gidx];
    if (target_cid > 0 && target_cid != country_id && !are_at_war(country_id, target_cid)) {
        declare_war_internal(country_id, target_cid, true, "conquest");
    }

    // Evaluate enemy AA / ABM / Mobile SAM interception probability!
    uint8_t aa_lvl = get_cell_aa(gidx);
    int32_t nearby_sams = 0;
    float sc = grid_scale_factor();
    float sam_r2 = (22.0f * sc) * (22.0f * sc);
    float sam_x = tx, sam_y = ty;
    for (const auto &ukv : units) {
        const UnitData &u = ukv.second;
        if (u.country_id == target_cid && u.type_id == "sam" && u.garrison_base_id == 0) {
            float dx = u.x - tx;
            float dy = u.y - ty;
            if (dx * dx + dy * dy <= sam_r2) {
                nearby_sams++;
                sam_x = u.x;
                sam_y = u.y;
            }
        }
    }
    int32_t base_aa = 0;
    for (const auto &bkv : military_bases) {
        if (bkv.second.owner_id == target_cid && bkv.second.build_days_left <= 0) {
            float dx = bkv.second.x - tx;
            float dy = bkv.second.y - ty;
            if (dx * dx + dy * dy <= sam_r2) {
                base_aa = std::max(base_aa, bkv.second.aa_level);
                sam_x = bkv.second.x;
                sam_y = bkv.second.y;
            }
        }
    }

    double raw_aa = static_cast<double>(aa_lvl) * 0.11 + static_cast<double>(nearby_sams) * 0.14 + static_cast<double>(base_aa) * 0.08;
    if (target_cid > 0 && countries.count(target_cid)) {
        raw_aa += get_tech_bonus(countries[target_cid], "abm_intercept");
    }

    double intercept_prob = 0.0;
    if (mt == "iskander") {
        // Quasi-ballistic evasive maneuvers cut standard AA effectiveness drastically
        intercept_prob = std::min(0.22, raw_aa * 0.34);
    } else if (mt == "oreshnik") {
        // Mach-10 hypersonic MRBM — practically uninterceptable by standard AA (requires dense layered ABM >= 0.45)
        intercept_prob = (raw_aa >= 0.45) ? std::min(0.05, (raw_aa - 0.35) * 0.12) : 0.0;
    } else {
        // Dense close-range thermobaric salvo
        intercept_prob = std::min(0.06, raw_aa * 0.10);
    }

    std::uniform_real_distribution<double> u01(0.0, 1.0);
    bool will_intercept = (raw_aa > 0.05) && (u01(rng) < intercept_prob);

    // Spawn booster ignition smoke/flash right at launch point
    spawn_explosion(0, lx, ly, 3.2f * sc, 0.55f);

    if (mt == "iskander") {
        float arc_h = std::clamp(static_cast<float>(dist) * 0.42f, 20.0f * sc, 115.0f * sc);
        float spd = std::clamp(1.0f / (24.0f + static_cast<float>(dist) * 0.12f), 0.016f, 0.045f);
        spawn_projectile(6, 1, lx, ly, tx, ty, spd, arc_h, country_id, target_cid, will_intercept);
        if (raw_aa > 0.05) {
            // Enemy AA visually fires interceptor missile toward incoming trajectory!
            float ix_m = lx + (tx - lx) * 0.74f;
            float iy_m = ly + (ty - ly) * 0.74f;
            spawn_projectile(4, 0, sam_x, sam_y, ix_m, iy_m, spd * 1.38f, arc_h * 0.55f, target_cid, country_id, false);
        }
    } else if (mt == "oreshnik") {
        float arc_h = std::clamp(static_cast<float>(dist) * 0.44f, 48.0f * sc, 210.0f * sc);
        float spd = std::clamp(1.0f / (22.0f + static_cast<float>(dist) * 0.042f), 0.020f, 0.048f);
        spawn_projectile(7, 2, lx, ly, tx, ty, spd, arc_h, country_id, target_cid, will_intercept);
        if (raw_aa > 0.12) {
            float ix_m = lx + (tx - lx) * 0.78f;
            float iy_m = ly + (ty - ly) * 0.78f;
            spawn_projectile(4, 0, sam_x, sam_y, ix_m, iy_m, spd * 1.32f, arc_h * 0.45f, target_cid, country_id, false);
        }
    } else {
        // TOS-1A Solntsepek: dense salvo of 8 fiery thermobaric rockets saturating target sector!
        float arc_h = std::clamp(static_cast<float>(dist) * 0.28f, 6.0f * sc, 22.0f * sc);
        float base_spd = std::clamp(1.0f / (12.0f + static_cast<float>(dist) * 0.14f), 0.045f, 0.095f);
        for (int k = 0; k < 8; ++k) {
            float ang = static_cast<float>(k) * (6.2831853f / 8.0f) + 0.3f;
            float spread = (k == 0) ? 0.0f : (1.8f + static_cast<float>(k % 3) * 1.4f) * sc;
            float rx = std::clamp(tx + std::cos(ang) * spread, 1.0f, static_cast<float>(grid_w - 2));
            float ry = std::clamp(ty + std::sin(ang) * spread, 1.0f, static_cast<float>(grid_h - 2));
            uint8_t pid = (k == 0) ? 3 : 0; // Lead rocket carries primary volumetric blast resolution
            float spd_k = base_spd * (0.86f + 0.04f * static_cast<float>(k));
            spawn_projectile(8, pid, lx, ly, rx, ry, spd_k, arc_h * (0.90f + 0.04f * static_cast<float>(k % 3)),
                             country_id, target_cid, (k == 0 && will_intercept));
        }
    }

    std::string tname = (target_cid > 0 && countries.count(target_cid)) ? countries[target_cid].name : "цель на карте";
    std::string msg = "Пуск " + std::string(sp->name) + ": " + c.name + " -> " + tname;
    push_event("missile_launch", msg, tx, ty, country_id, target_cid, lx, ly, (mt == "oreshnik"));

    res["ok"] = true;
    res["message"] = String::utf8(msg.c_str());
    return res;
}

void PixelWarSim::resolve_missile_impact(const CombatProjectile &p) {
    float sc = grid_scale_factor();
    int gx = std::clamp(static_cast<int>(p.x1), 0, grid_w - 1);
    int gy = std::clamp(static_cast<int>(p.y1), 0, grid_h - 1);
    size_t gidx = static_cast<size_t>(gy) * grid_w + gx;
    int32_t target_cid = cell_owner[gidx];

    if (p.payload_id == 1) {
        // ОТРК «Искандер-М»: precision strike against bunkers, AA, military bases & enemy troops
        float rad = 8.5f * sc;
        float rad2 = rad * rad;
        int ir = static_cast<int>(std::round(rad));
        std::unordered_set<int32_t> hit_regs;
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                if (dx * dx + dy * dy > ir * ir) continue;
                int nx = gx + dx, ny = gy + dy;
                if (nx < 0 || nx >= grid_w || ny < 0 || ny >= grid_h) continue;
                uint32_t idx = static_cast<uint32_t>(ny * grid_w + nx);
                uint8_t bl = get_cell_bunker(idx);
                uint8_t al = get_cell_aa(idx);
                if (bl > 0) { set_cell_bunker(idx, bl > 2 ? bl - 2 : 0); mark_cell_dirty(idx); }
                if (al > 0) { set_cell_aa(idx, al > 2 ? al - 2 : 0); mark_cell_dirty(idx); }
                if (cell_region[idx] > 0) hit_regs.insert(cell_region[idx]);
            }
        }
        int32_t units_hit = 0;
        for (auto it = units.begin(); it != units.end();) {
            if (it->second.country_id == p.attacker_cid) { ++it; continue; }
            float dx = it->second.x - p.x1, dy = it->second.y - p.y1;
            if (dx * dx + dy * dy <= rad2) {
                float dmg = it->second.max_hp * 0.44f;
                it->second.hp -= dmg;
                it->second.org = std::max(0.0f, it->second.org - 46.0f);
                units_hit++;
                record_war_casualties(it->second.country_id, p.attacker_cid, 3200, 18, it->second.hp <= 0.0f);
                if (it->second.hp <= 0.0f) { it = units.erase(it); continue; }
            }
            ++it;
        }
        for (auto &bkv : military_bases) {
            MilitaryBaseData &mb = bkv.second;
            if (mb.owner_id == p.attacker_cid) continue;
            float dx = mb.x - p.x1, dy = mb.y - p.y1;
            if (dx * dx + dy * dy <= rad2 * 1.35f) {
                mb.fort_level = std::max(0, mb.fort_level - 1);
                mb.aa_level = std::max(0, mb.aa_level - 1);
                mb.supply_stock = std::max(10.0f, mb.supply_stock - 38.0f);
            }
        }
        for (int32_t rid : hit_regs) {
            if (!regions.count(rid)) continue;
            RegionData &r = regions[rid];
            if (r.owner_id == p.attacker_cid) continue;
            if (r.bunkers > 0) r.bunkers = std::max(0, r.bunkers - 2);
            if (r.aa_batteries > 0) r.aa_batteries = std::max(0, r.aa_batteries - 2);
            if (r.mil_factories > 0) r.mil_factories = std::max(0, r.mil_factories - 1);
            break; // precision strike hits primary target region
        }
        spawn_explosion(2, p.x1, p.y1, 10.0f * sc, 1.45f);
        push_event("missile_impact",
                   "Удар ОТРК «Искандер-М» поразил цели (укрепрайон / ПВО, поражено див.: " + std::to_string(units_hit) + ")",
                   p.x1, p.y1, p.attacker_cid, target_cid);
    } else if (p.payload_id == 4) {
        // БРСД «Орешник» MIRV kinetic sub-block (NON-NUCLEAR: zero fallout, zero NPT violation!)
        float rad = 11.0f * sc;
        float rad2 = rad * rad;
        int ir = static_cast<int>(std::round(rad));
        std::unordered_set<int32_t> hit_regs;
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                if (dx * dx + dy * dy > ir * ir) continue;
                int nx = gx + dx, ny = gy + dy;
                if (nx < 0 || nx >= grid_w || ny < 0 || ny >= grid_h) continue;
                uint32_t idx = static_cast<uint32_t>(ny * grid_w + nx);
                uint8_t bl = get_cell_bunker(idx);
                uint8_t al = get_cell_aa(idx);
                if (bl > 0) { set_cell_bunker(idx, bl > 2 ? bl - 2 : 0); mark_cell_dirty(idx); }
                if (al > 0) { set_cell_aa(idx, al > 1 ? al - 1 : 0); mark_cell_dirty(idx); }
                if (cell_region[idx] > 0) hit_regs.insert(cell_region[idx]);
            }
        }
        for (auto it = units.begin(); it != units.end();) {
            if (it->second.country_id == p.attacker_cid) { ++it; continue; }
            float dx = it->second.x - p.x1, dy = it->second.y - p.y1;
            if (dx * dx + dy * dy <= rad2) {
                it->second.hp -= it->second.max_hp * 0.42f;
                it->second.org = std::max(0.0f, it->second.org - 45.0f);
                record_war_casualties(it->second.country_id, p.attacker_cid, 3800, 24, it->second.hp <= 0.0f);
                if (it->second.hp <= 0.0f) { it = units.erase(it); continue; }
            }
            ++it;
        }
        for (auto &bkv : military_bases) {
            MilitaryBaseData &mb = bkv.second;
            if (mb.owner_id == p.attacker_cid) continue;
            float dx = mb.x - p.x1, dy = mb.y - p.y1;
            if (dx * dx + dy * dy <= rad2 * 1.4f) {
                mb.level = std::max(1, mb.level - 1);
                mb.fort_level = std::max(0, mb.fort_level - 1);
                mb.aa_level = std::max(0, mb.aa_level - 1);
                mb.supply_stock = std::max(0.0f, mb.supply_stock - 40.0f);
            }
        }
        for (int32_t rid : hit_regs) {
            if (!regions.count(rid)) continue;
            RegionData &r = regions[rid];
            if (r.owner_id == p.attacker_cid) continue;
            if (r.civ_factories > 0) r.civ_factories = std::max(0, r.civ_factories - 1);
            if (r.mil_factories > 0) r.mil_factories = std::max(0, r.mil_factories - 1);
            if (r.infrastructure > 1) r.infrastructure = std::max(1, r.infrastructure - 1);
            if (r.bunkers > 0) r.bunkers = std::max(0, r.bunkers - 1);
            break;
        }
        if (target_cid > 0 && countries.count(target_cid)) {
            countries[target_cid].stability = std::max(10.0, countries[target_cid].stability - 1.5);
        }
        spawn_explosion(4, p.x1, p.y1, 13.5f * sc, 1.85f);
        // Lead MIRV sub-block emits the headline event (maneuver_phase == 1.0f marks block #0)
        if (p.maneuver_phase > 0.5f) {
            push_event("oreshnik_impact",
                       "Гиперзвуковые блоки БРСД «Орешник» поразили стратегические объекты (неядерный удар, вне ДНЯО)",
                       p.x1, p.y1, p.attacker_cid, target_cid);
        }
    } else if (p.payload_id == 3) {
        // ТОС-1А «Солнцепёк»: volumetric thermobaric blast IGNORING bunkers, trenches & urban defense!
        float rad = 10.5f * sc;
        float rad2 = rad * rad;
        int ir = static_cast<int>(std::round(rad));
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                if (dx * dx + dy * dy > ir * ir) continue;
                int nx = gx + dx, ny = gy + dy;
                if (nx < 0 || nx >= grid_w || ny < 0 || ny >= grid_h) continue;
                uint32_t idx = static_cast<uint32_t>(ny * grid_w + nx);
                uint8_t bl = get_cell_bunker(idx);
                if (bl > 0) { set_cell_bunker(idx, bl - 1); mark_cell_dirty(idx); }
            }
        }
        int32_t inf_hit = 0;
        for (auto it = units.begin(); it != units.end();) {
            if (it->second.country_id == p.attacker_cid || it->second.domain != 0) { ++it; continue; }
            float dx = it->second.x - p.x1, dy = it->second.y - p.y1;
            if (dx * dx + dy * dy <= rad2) {
                bool is_inf = (it->second.type_id == "infantry" || it->second.type_id == "motorized");
                // Thermobaric pressure wave bypasses ALL fortifications & urban cover!
                float dmg_frac = is_inf ? 0.64f : 0.34f;
                it->second.hp -= it->second.max_hp * dmg_frac;
                it->second.org = std::max(0.0f, it->second.org - (is_inf ? 72.0f : 48.0f));
                inf_hit++;
                record_war_casualties(it->second.country_id, p.attacker_cid, is_inf ? 5800 : 2400, is_inf ? 0 : 14, it->second.hp <= 0.0f);
                if (it->second.hp <= 0.0f) { it = units.erase(it); continue; }
            }
            ++it;
        }
        spawn_explosion(3, p.x1, p.y1, 12.5f * sc, 1.70f);
        push_event("thermobaric_impact",
                   "Термобарический залп ТОС-1А «Солнцепёк» выжег укрепления сектора (поражено див.: " + std::to_string(inf_hit) + ")",
                   p.x1, p.y1, p.attacker_cid, target_cid);
    }
}

// =========================================================================
// C++20 ZERO-ALLOCATION OBJECT POOLS FOR PROJECTILES & EXPLOSIONS
// =========================================================================
int32_t PixelWarSim::spawn_projectile(uint8_t kind, uint8_t payload_id, float x0, float y0, float x1, float y1,
                                      float speed, float arc_height, int32_t attacker_cid, int32_t target_cid,
                                      bool intercepted) {
    if (projectile_pool.size() < MAX_PROJECTILES) projectile_pool.resize(MAX_PROJECTILES);
    // Find first inactive slot starting at cursor (never overwrite strategic missiles with bullets!)
    size_t chosen = MAX_PROJECTILES;
    for (size_t k = 0; k < MAX_PROJECTILES; ++k) {
        size_t idx = (proj_pool_cursor + k) % MAX_PROJECTILES;
        if (!projectile_pool[idx].active) {
            chosen = idx;
            proj_pool_cursor = (idx + 1) % MAX_PROJECTILES;
            break;
        }
    }
    if (chosen == MAX_PROJECTILES) {
        // Pool full: recycle oldest non-strategic visual bullet
        for (size_t k = 0; k < MAX_PROJECTILES; ++k) {
            size_t idx = (proj_pool_cursor + k) % MAX_PROJECTILES;
            if (projectile_pool[idx].payload_id == 0) {
                chosen = idx;
                proj_pool_cursor = (idx + 1) % MAX_PROJECTILES;
                break;
            }
        }
    }
    if (chosen == MAX_PROJECTILES) return -1;

    CombatProjectile &p = projectile_pool[chosen];
    p.active = true;
    p.kind = kind;
    p.payload_id = payload_id;
    p.intercepted = intercepted;
    p.split_done = false;
    p.x0 = x0;
    p.y0 = y0;
    p.x1 = x1;
    p.y1 = y1;
    p.x = x0;
    p.y = y0;
    p.prev_x = x0;
    p.prev_y = y0;
    p.altitude = 0.0f;
    p.arc_height = arc_height;
    p.progress = 0.0f;
    p.speed = std::max(0.01f, speed);
    p.maneuver_phase = 0.0f;
    p.attacker_cid = attacker_cid;
    p.target_cid = target_cid;
    p.id = next_proj_id++;
    return p.id;
}

int32_t PixelWarSim::spawn_explosion(uint8_t kind, float x, float y, float radius, float max_age) {
    if (explosion_pool.size() < MAX_EXPLOSIONS) explosion_pool.resize(MAX_EXPLOSIONS);
    size_t chosen = exp_pool_cursor;
    for (size_t k = 0; k < MAX_EXPLOSIONS; ++k) {
        size_t idx = (exp_pool_cursor + k) % MAX_EXPLOSIONS;
        if (!explosion_pool[idx].active) {
            chosen = idx;
            break;
        }
    }
    exp_pool_cursor = (chosen + 1) % MAX_EXPLOSIONS;

    CombatExplosion &e = explosion_pool[chosen];
    e.active = true;
    e.kind = kind;
    e.x = x;
    e.y = y;
    e.radius = radius;
    e.age = 0.0f;
    e.max_age = std::max(0.25f, max_age);
    e.seed = hash_coords(static_cast<int>(x * 3.0f), static_cast<int>(y * 3.0f), next_exp_id);
    e.id = next_exp_id++;
    return e.id;
}

void PixelWarSim::step_projectiles_and_explosions() {
    float dt = 1.0f / 12.0f; // Fixed 12 Hz simulation tick
    float sc = grid_scale_factor();

    for (size_t i = 0; i < projectile_pool.size(); ++i) {
        CombatProjectile &p = projectile_pool[i];
        if (!p.active) continue;

        p.prev_x = p.x;
        p.prev_y = p.y;
        p.progress += p.speed;

        // Oreshnik Mach-10 MIRV Warhead Split at progress >= 0.68 -> 6 glowing hypersonic kinetic sub-blocks!
        if (p.payload_id == 2 && !p.split_done && p.progress >= 0.68f && !p.intercepted) {
            p.split_done = true;
            float cur_x = p.x0 + (p.x1 - p.x0) * p.progress;
            float cur_y = p.y0 + (p.y1 - p.y0) * p.progress;
            float cur_alt = 4.0f * p.progress * (1.0f - p.progress) * p.arc_height;
            int32_t atk = p.attacker_cid;
            int32_t tgt = p.target_cid;
            float tx = p.x1, ty = p.y1;
            p.active = false;

            spawn_explosion(5, cur_x, cur_y - cur_alt * 0.6f, 6.5f * sc, 0.75f);
            for (int k = 0; k < 6; ++k) {
                float ang = static_cast<float>(k) * (6.2831853f / 6.0f) + 0.25f;
                float dist_off = (k == 0) ? 0.0f : (4.0f + static_cast<float>(k % 2) * 3.2f) * sc;
                float sub_tx = std::clamp(tx + std::cos(ang) * dist_off, 1.0f, static_cast<float>(grid_w - 2));
                float sub_ty = std::clamp(ty + std::sin(ang) * dist_off, 1.0f, static_cast<float>(grid_h - 2));
                int32_t sid = spawn_projectile(9, 4, cur_x, cur_y, sub_tx, sub_ty,
                                               0.088f + 0.012f * static_cast<float>(k % 3),
                                               cur_alt * 0.55f, atk, tgt, false);
                if (sid > 0 && k == 0) {
                    // Mark block #0 so only 1 headline event fires
                    for (auto &sp_it : projectile_pool) {
                        if (sp_it.active && sp_it.id == sid) { sp_it.maneuver_phase = 1.0f; break; }
                    }
                }
            }
            continue;
        }

        // AA / ABM Mid-Air Interception!
        if (p.intercepted && p.progress >= 0.74f) {
            float ix = p.x0 + (p.x1 - p.x0) * p.progress;
            float iy = p.y0 + (p.y1 - p.y0) * p.progress;
            float ialt = 4.0f * p.progress * (1.0f - p.progress) * p.arc_height;
            spawn_explosion(5, ix, iy - ialt * 0.35f, 8.5f * sc, 1.15f);
            if (p.payload_id >= 1) {
                push_event("missile_intercepted",
                           "ПВО/ПРО перехватила ракету в воздухе!",
                           ix, iy, p.target_cid, p.attacker_cid);
            }
            p.active = false;
            continue;
        }

        float t = std::min(1.0f, p.progress);
        float lx = p.x0 + (p.x1 - p.x0) * t;
        float ly = p.y0 + (p.y1 - p.y0) * t;
        // Quasi-ballistic terminal evasive weave for Iskander-M
        if (p.kind == 6 && t > 0.55f && t < 0.96f) {
            float dx = p.x1 - p.x0, dy = p.y1 - p.y0;
            float len = std::max(1.0f, std::hypot(dx, dy));
            float px = -dy / len, py = dx / len;
            float weave = std::sin((t - 0.55f) * 26.0f) * 2.8f * sc * (1.0f - t);
            lx += px * weave;
            ly += py * weave;
        }
        p.x = lx;
        p.y = ly;
        if (p.kind == 9) {
            // Steep hypersonic terminal dive from split altitude
            p.altitude = p.arc_height * (1.0f - t);
        } else {
            p.altitude = 4.0f * t * (1.0f - t) * p.arc_height;
        }

        if (p.progress >= 1.0f) {
            CombatProjectile done = p;
            p.active = false;
            if (done.payload_id > 0) {
                resolve_missile_impact(done);
            } else if (done.kind == 1 || done.kind == 2 || done.kind == 3 || done.kind == 5) {
                uint8_t ek = (done.kind == 2 || done.kind == 3) ? 1 : 0;
                float erad = (done.kind == 3) ? (5.4f * sc) : ((done.kind == 2) ? (4.6f * sc) : (2.6f * sc));
                spawn_explosion(ek, done.x1, done.y1, erad, (ek == 1) ? 0.95f : 0.55f);
            } else if (done.kind == 8) {
                // Secondary Solntsepek thermobaric salvo rocket
                spawn_explosion(3, done.x1, done.y1, 6.2f * sc, 1.15f);
            } else if (done.kind == 4) {
                spawn_explosion(5, done.x1, done.y1, 4.2f * sc, 0.70f);
            }
        }
    }

    for (auto &e : explosion_pool) {
        if (!e.active) continue;
        e.age += dt;
        if (e.age >= e.max_age) {
            e.active = false;
        }
    }
}

PackedFloat32Array PixelWarSim::get_visible_projectiles_packed(const Rect2 &view_rect) const {
    // Stride 10 floats: x, y, prev_x, prev_y, altitude, kind, progress, arc_height, x1, y1
    PackedFloat32Array out;
    Rect2 expanded = view_rect.grow(96.0f);
    std::vector<float> tmp;
    tmp.reserve(64 * 10);

    for (const auto &p : projectile_pool) {
        if (!p.active) continue;
        bool in_view = expanded.has_point(Vector2(p.x, p.y)) ||
                       expanded.has_point(Vector2(p.x, p.y - p.altitude)) ||
                       (p.kind >= 6 && (expanded.has_point(Vector2(p.x0, p.y0)) || expanded.has_point(Vector2(p.x1, p.y1))));
        if (!in_view) continue;
        tmp.push_back(p.x);
        tmp.push_back(p.y);
        tmp.push_back(p.prev_x);
        tmp.push_back(p.prev_y);
        tmp.push_back(p.altitude);
        tmp.push_back(static_cast<float>(p.kind));
        tmp.push_back(p.progress);
        tmp.push_back(p.arc_height);
        tmp.push_back(p.x1);
        tmp.push_back(p.y1);
    }

    if (!tmp.empty()) {
        out.resize(static_cast<int64_t>(tmp.size()));
        std::memcpy(out.ptrw(), tmp.data(), tmp.size() * sizeof(float));
    }
    return out;
}

PackedFloat32Array PixelWarSim::get_visible_explosions_packed(const Rect2 &view_rect) const {
    // Stride 6 floats: x, y, radius, age_norm, kind, seed
    PackedFloat32Array out;
    Rect2 expanded = view_rect.grow(64.0f);
    std::vector<float> tmp;
    tmp.reserve(32 * 6);

    for (const auto &e : explosion_pool) {
        if (!e.active) continue;
        if (!expanded.has_point(Vector2(e.x, e.y))) continue;
        tmp.push_back(e.x);
        tmp.push_back(e.y);
        tmp.push_back(e.radius);
        tmp.push_back(std::clamp(e.age / std::max(0.05f, e.max_age), 0.0f, 1.0f));
        tmp.push_back(static_cast<float>(e.kind));
        tmp.push_back(e.seed);
    }

    if (!tmp.empty()) {
        out.resize(static_cast<int64_t>(tmp.size()));
        std::memcpy(out.ptrw(), tmp.data(), tmp.size() * sizeof(float));
    }
    return out;
}

Array PixelWarSim::get_active_strategic_missiles() const {
    Array arr;
    for (const auto &p : projectile_pool) {
        if (!p.active || p.kind < 6) continue;
        Dictionary d;
        d["id"] = p.id;
        d["kind"] = static_cast<int32_t>(p.kind);
        d["x0"] = p.x0;
        d["y0"] = p.y0;
        d["x1"] = p.x1;
        d["y1"] = p.y1;
        d["x"] = p.x;
        d["y"] = p.y;
        d["alt"] = p.altitude;
        d["arc_h"] = p.arc_height;
        d["progress"] = p.progress;
        d["attacker_cid"] = p.attacker_cid;
        d["target_cid"] = p.target_cid;
        arr.append(d);
    }
    return arr;
}

} // namespace godot
