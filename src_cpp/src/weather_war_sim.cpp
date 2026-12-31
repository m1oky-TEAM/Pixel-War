#include "world_sim.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace godot {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDeg2Rad = kPi / 180.0f;

inline uint64_t splitmix64_step(uint64_t &state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

inline int32_t wrap_wx(int32_t wx, int32_t w) {
    if (w <= 0) return 0;
    int32_t r = wx % w;
    return (r < 0) ? (r + w) : r;
}

inline float wrap_wxf(float x, float w) {
    if (w <= 0.0f) return 0.0f;
    float r = std::fmod(x, w);
    if (r < 0.0f) r += w;
    if (r >= w) r -= w;
    return r;
}

inline float wrap_wdx(float x0, float x1, float w) {
    float dx = x1 - x0;
    const float hw = w * 0.5f;
    if (dx > hw) dx -= w;
    else if (dx < -hw) dx += w;
    return dx;
}

inline const char *weather_type_key(uint8_t wt) {
    switch (wt) {
        case 1: return "cloudy";
        case 2: return "rain";
        case 3: return "storm";
        case 4: return "snow";
        case 5: return "blizzard";
        case 6: return "fog";
        case 7: return "dust_heat";
        default: return "clear";
    }
}

inline const char *weather_type_ru(uint8_t wt) {
    switch (wt) {
        case 1: return "Облачно";
        case 2: return "Дождь";
        case 3: return "Ливень / Гроза";
        case 4: return "Снег";
        case 5: return "Метель";
        case 6: return "Туман";
        case 7: return "Жара / Пыльная буря";
        default: return "Ясно";
    }
}

inline const char *season_type_key(uint8_t st) {
    switch (st) {
        case 0: return "winter";
        case 1: return "spring";
        case 2: return "summer";
        case 3: return "autumn";
        case 4: return "dry_tropic";
        case 5: return "wet_tropic";
        default: return "summer";
    }
}

inline const char *season_type_ru(uint8_t st) {
    switch (st) {
        case 0: return "Зима";
        case 1: return "Весна";
        case 2: return "Лето";
        case 3: return "Осень";
        case 4: return "Сухой сезон";
        case 5: return "Сезон дождей";
        default: return "Лето";
    }
}

inline const char *day_phase_key(uint8_t dp) {
    switch (dp) {
        case 0: return "dawn";
        case 1: return "day";
        case 2: return "dusk";
        case 3: return "night";
        default: return "day";
    }
}

inline const char *day_phase_ru(uint8_t dp) {
    switch (dp) {
        case 0: return "Утро";
        case 1: return "День";
        case 2: return "Вечер";
        case 3: return "Ночь";
        default: return "День";
    }
}

inline const char *terrain_kind_ru(uint8_t tk) {
    switch (tk) {
        case 0: return "Море";
        case 2: return "Лес / Тайга";
        case 3: return "Горы";
        case 4: return "Пустыня";
        case 5: return "Тундра";
        case 6: return "Джунгли";
        case 7: return "Городская застройка";
        case 8: return "Холмы";
        default: return "Равнина";
    }
}

inline const char *war_goal_type_key_fn(WarGoalType t) {
    switch (t) {
        case WarGoalType::CONQUER_REGION: return "conquer_region";
        case WarGoalType::ANNEX_ALL:      return "annex_all";
        case WarGoalType::PUPPET:         return "puppet";
        case WarGoalType::REPARATIONS:    return "reparations";
        case WarGoalType::LIBERATE_CORES: return "liberate_cores";
        default:                          return "conquer_region";
    }
}

inline const char *war_goal_type_ru_fn(WarGoalType t) {
    switch (t) {
        case WarGoalType::CONQUER_REGION: return "Завоевание региона";
        case WarGoalType::ANNEX_ALL:      return "Полная аннексия";
        case WarGoalType::PUPPET:         return "Вассализация";
        case WarGoalType::REPARATIONS:    return "Репарации и унижение";
        case WarGoalType::LIBERATE_CORES: return "Освобождение территорий";
        default:                          return "Завоевание региона";
    }
}

inline const char *war_goal_status_key_fn(WarGoalStatus s) {
    switch (s) {
        case WarGoalStatus::ACHIEVED: return "achieved";
        case WarGoalStatus::FAILED:   return "failed";
        default:                      return "active";
    }
}

inline const char *war_goal_status_ru_fn(WarGoalStatus s) {
    switch (s) {
        case WarGoalStatus::ACHIEVED: return "Выполнена";
        case WarGoalStatus::FAILED:   return "Утрачена";
        default:                      return "Активна";
    }
}

inline WarGoalType parse_legacy_goal_str(const std::string &s) {
    if (s == "annex_all" || s == "full_annex") return WarGoalType::ANNEX_ALL;
    if (s == "puppet" || s == "colony" || s == "make_colony") return WarGoalType::PUPPET;
    if (s == "reparations" || s == "regime_change" || s == "regime_reparations") return WarGoalType::REPARATIONS;
    if (s == "liberate_cores" || s == "liberate") return WarGoalType::LIBERATE_CORES;
    return WarGoalType::CONQUER_REGION;
}

inline int32_t default_required_warscore(WarGoalType t, size_t region_count) {
    switch (t) {
        case WarGoalType::CONQUER_REGION:
            return std::clamp(35 + static_cast<int32_t>(std::max<size_t>(1, region_count) - 1u) * 15, 35, 70);
        case WarGoalType::ANNEX_ALL:
            return 85;
        case WarGoalType::PUPPET:
            return 65;
        case WarGoalType::REPARATIONS:
            return 40;
        case WarGoalType::LIBERATE_CORES:
            return std::clamp(35 + static_cast<int32_t>(std::max<size_t>(1, region_count) - 1u) * 10, 35, 65);
        default:
            return 45;
    }
}

Ref<Image> load_relief_png_helper(const String &path) {
    if (FileAccess::file_exists(path)) {
        Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
        if (f.is_valid()) {
            PackedByteArray raw = f->get_buffer(static_cast<int64_t>(f->get_length()));
            f->close();
            Ref<Image> img;
            img.instantiate();
            if (img->load_png_from_buffer(raw) == OK) {
                return img;
            }
        }
    }
    if (ResourceLoader::get_singleton() && ResourceLoader::get_singleton()->exists(path)) {
        Ref<Resource> res = ResourceLoader::get_singleton()->load(path);
        Ref<Texture2D> tex = res;
        if (tex.is_valid()) return tex->get_image();
        Ref<Image> img = res;
        if (img.is_valid()) return img;
    }
    return Ref<Image>();
}

} // namespace

// ============================================================================
// DETERMINISTIC WEATHER PRNG, GEOGRAPHY, SEASONS & TIME OF DAY
// ============================================================================

uint64_t PixelWarSim::weather_next_u64() {
    return splitmix64_step(weather_rng_state);
}

float PixelWarSim::weather_rand01() {
    const uint64_t v = weather_next_u64();
    return static_cast<float>((v >> 40) & 0xFFFFFFu) / 16777216.0f;
}

float PixelWarSim::compute_latitude_deg(float y) const {
    const float h = static_cast<float>(std::max(1, grid_h));
    const float ny = std::clamp(y / h, 0.0f, 1.0f);
    // Exact cartographic projection used by data/world_map/ (process_world_geojson.py): +82N .. -60S
    return 82.0f - ny * 142.0f;
}

int32_t PixelWarSim::compute_day_of_year() const {
    static constexpr int32_t kMonthStart[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const int32_t m = std::clamp(game_month, 1, 12) - 1;
    const int32_t d = std::clamp(game_day, 1, 31) - 1;
    return std::clamp(kMonthStart[m] + d, 0, 364);
}

SeasonType PixelWarSim::compute_season_at_lat(float lat_deg, int32_t month, int32_t /*day*/) const {
    const int32_t m = std::clamp(month, 1, 12);
    // Equatorial belt (-14 .. +14 deg): no snowy winter, alternates Dry vs Wet tropical season
    if (std::abs(lat_deg) < 14.0f) {
        if (lat_deg >= 0.0f) {
            return (m >= 5 && m <= 10) ? SeasonType::WET_TROPIC : SeasonType::DRY_TROPIC;
        }
        return (m >= 11 || m <= 4) ? SeasonType::WET_TROPIC : SeasonType::DRY_TROPIC;
    }
    const bool north = (lat_deg >= 0.0f);
    if (north) {
        if (m == 12 || m == 1 || m == 2) return SeasonType::WINTER;
        if (m >= 3 && m <= 5) return SeasonType::SPRING;
        if (m >= 6 && m <= 8) return SeasonType::SUMMER;
        return SeasonType::AUTUMN;
    }
    // Southern hemisphere: inverted
    if (m >= 6 && m <= 8) return SeasonType::WINTER;
    if (m >= 9 && m <= 11) return SeasonType::SPRING;
    if (m == 12 || m == 1 || m == 2) return SeasonType::SUMMER;
    return SeasonType::AUTUMN;
}

DayPhase PixelWarSim::compute_day_phase_at(float x, float y, float *out_local_hour, float *out_daylight) const {
    const float w = static_cast<float>(std::max(1, grid_w));
    const float nx = wrap_x(x) / w;
    float lh = std::fmod(static_cast<float>(world_hour) + nx * 24.0f, 24.0f);
    if (lh < 0.0f) lh += 24.0f;
    if (out_local_hour) *out_local_hour = lh;

    const float lat = compute_latitude_deg(y);
    const int32_t doy = compute_day_of_year();
    // Solar declination: +23.44 deg at northern summer solstice (~June 21, doy=171), -23.44 deg in Dec
    const float decl_rad = (23.44f * kDeg2Rad) * std::sin(kTwoPi * static_cast<float>(doy - 80) / 365.0f);
    const float lat_rad = std::clamp(lat, -70.0f, 70.0f) * kDeg2Rad;
    // Day half-length in hours: ~6h at equator, shorter in winter high-lat (~3h), longer in summer (~9h)
    const float seasonal_shift = 3.2f * std::sin(lat_rad) * (std::sin(decl_rad) / 0.3978f);
    const float half_day = std::clamp(6.0f + seasonal_shift, 2.6f, 9.4f);
    const float sunrise = 12.0f - half_day;
    const float sunset = 12.0f + half_day;

    if (out_daylight) {
        const float d_noon = std::abs(lh - 12.0f);
        float dl = 1.0f;
        if (d_noon > half_day + 1.5f) {
            dl = 0.0f;
        } else if (d_noon > half_day - 1.5f) {
            float t = (half_day + 1.5f - d_noon) / 3.0f;
            t = std::clamp(t, 0.0f, 1.0f);
            dl = t * t * (3.0f - 2.0f * t);
        }
        *out_daylight = dl;
    }

    if (lh >= sunrise - 1.5f && lh < sunrise + 1.5f) return DayPhase::DAWN;
    if (lh >= sunrise + 1.5f && lh < sunset - 1.5f) return DayPhase::DAY;
    if (lh >= sunset - 1.5f && lh < sunset + 1.5f) return DayPhase::DUSK;
    return DayPhase::NIGHT;
}

void PixelWarSim::load_elevation_lut_from_relief(const String &relief_png_path) {
    env_region_lut.clear();
    env_region_lut_count = 0;
    env_astro_doy = -1;
    env_astro_hour = 255u;
    elev_w = 360;
    elev_h = 180;
    elev_grid.assign(static_cast<size_t>(elev_w) * static_cast<size_t>(elev_h), 0u);

    Ref<Image> img = relief_png_path.is_empty() ? Ref<Image>() : load_relief_png_helper(relief_png_path);
    if (img.is_valid() && img->get_width() > 0 && img->get_height() > 0) {
        if (img->get_format() != Image::FORMAT_RGBA8) {
            img->convert(Image::FORMAT_RGBA8);
        }
        const int32_t rw = img->get_width();
        const int32_t rh = img->get_height();
        PackedByteArray raw = img->get_data();
        const uint8_t *p = raw.ptr();
        for (int32_t ey = 0; ey < elev_h; ++ey) {
            const int32_t sy = std::clamp((ey * rh + rh / 2) / elev_h, 0, rh - 1);
            for (int32_t ex = 0; ex < elev_w; ++ex) {
                const int32_t sx = std::clamp((ex * rw + rw / 2) / elev_w, 0, rw - 1);
                const size_t off = (static_cast<size_t>(sy) * static_cast<size_t>(rw) + static_cast<size_t>(sx)) * 4u;
                // Blue channel of relief_baked.png holds normalized elevation [0..255]
                elev_grid[static_cast<size_t>(ey) * static_cast<size_t>(elev_w) + static_cast<size_t>(ex)] = p[off + 2];
            }
        }
        return;
    }

    // Deterministic procedural fallback when relief_baked.png is unavailable (e.g. custom maps)
    if (cell_terrain.empty() || grid_w <= 0 || grid_h <= 0) return;
    for (int32_t ey = 0; ey < elev_h; ++ey) {
        const int32_t gy = std::clamp((ey * grid_h) / elev_h, 0, grid_h - 1);
        for (int32_t ex = 0; ex < elev_w; ++ex) {
            const int32_t gx = std::clamp((ex * grid_w) / elev_w, 0, grid_w - 1);
            const uint8_t t = cell_terrain[static_cast<size_t>(gy) * static_cast<size_t>(grid_w) + static_cast<size_t>(gx)];
            uint8_t ev = 24u;
            if (t == 0u) ev = 0u;
            else if (t == 3u) ev = 175u;
            else if (t == 5u) ev = 64u;
            else if (t == 4u) ev = 48u;
            elev_grid[static_cast<size_t>(ey) * static_cast<size_t>(elev_w) + static_cast<size_t>(ex)] = ev;
        }
    }
}

float PixelWarSim::sample_elevation_01(float x, float y) const {
    if (elev_grid.empty() || elev_w <= 0 || elev_h <= 0 || grid_w <= 0 || grid_h <= 0) return 0.0f;
    const float u = wrap_x(x) / static_cast<float>(grid_w);
    const float v = std::clamp(y / static_cast<float>(grid_h), 0.0f, 0.9999f);
    const int32_t ex = std::clamp(static_cast<int32_t>(u * static_cast<float>(elev_w)), 0, elev_w - 1);
    const int32_t ey = std::clamp(static_cast<int32_t>(v * static_cast<float>(elev_h)), 0, elev_h - 1);
    return static_cast<float>(elev_grid[static_cast<size_t>(ey) * static_cast<size_t>(elev_w) + static_cast<size_t>(ex)]) / 255.0f;
}

void PixelWarSim::build_weather_static_climate() {
    if (grid_w <= 0 || grid_h <= 0 || cell_terrain.empty()) return;
    const float gw_f = static_cast<float>(grid_w);
    const float gh_f = static_cast<float>(grid_h);

    for (int32_t wy = 0; wy < WEATHER_H; ++wy) {
        const int32_t y0 = (wy * grid_h) / WEATHER_H;
        const int32_t y1 = std::max(y0 + 1, ((wy + 1) * grid_h) / WEATHER_H);
        const float cy = (static_cast<float>(wy) + 0.5f) / static_cast<float>(WEATHER_H) * gh_f;
        const float lat = compute_latitude_deg(cy);
        const int32_t step_y = std::max(1, (y1 - y0) / 6);

        for (int32_t wx = 0; wx < WEATHER_W; ++wx) {
            const int32_t x0 = (wx * grid_w) / WEATHER_W;
            const int32_t x1 = std::max(x0 + 1, ((wx + 1) * grid_w) / WEATHER_W);
            const float cx = (static_cast<float>(wx) + 0.5f) / static_cast<float>(WEATHER_W) * gw_f;
            const float lon = (cx / gw_f) * 360.0f - 180.0f;
            const int32_t step_x = std::max(1, (x1 - x0) / 6);

            int32_t total_s = 0;
            int32_t ocean_s = 0;
            int32_t desert_s = 0;
            int32_t forest_s = 0;
            int32_t mtn_s = 0;
            float elev_sum = 0.0f;

            for (int32_t py = y0; py < y1; py += step_y) {
                const size_t row = static_cast<size_t>(std::clamp(py, 0, grid_h - 1)) * static_cast<size_t>(grid_w);
                for (int32_t px = x0; px < x1; px += step_x) {
                    const int32_t cpx = std::clamp(px, 0, grid_w - 1);
                    const uint8_t ter = cell_terrain[row + static_cast<size_t>(cpx)];
                    total_s++;
                    if (ter == 0u) ocean_s++;
                    else if (ter == 4u) desert_s++;
                    else if (ter == 2u || ter == 6u) forest_s++;
                    else if (ter == 3u) mtn_s++;
                    elev_sum += sample_elevation_01(static_cast<float>(cpx), static_cast<float>(py));
                }
            }
            const float inv = 1.0f / static_cast<float>(std::max(1, total_s));
            WeatherCellStatic &st = weather_static[static_cast<size_t>(wy) * WEATHER_W + static_cast<size_t>(wx)];
            st.lat_deg = lat;
            st.lon_deg = lon;
            st.ocean_frac = static_cast<float>(ocean_s) * inv;
            st.desert_frac = static_cast<float>(desert_s) * inv;
            st.forest_frac = static_cast<float>(forest_s) * inv;
            st.mountain_frac = static_cast<float>(mtn_s) * inv;
            st.elev_avg = elev_sum * inv;
        }
    }
}

void PixelWarSim::init_weather_for_world() {
    if (elev_grid.empty()) {
        load_elevation_lut_from_relief(is_custom_map_world ? String("") : String("res://data/world_map/relief_baked.png"));
    }
    build_weather_static_climate();

    // Seed dedicated deterministic WeatherGrid PRNG cleanly from world seed (independent from combat rng!)
    weather_rng_state = (static_cast<uint64_t>(static_cast<uint32_t>(active_random_seed)) * 0xD1B54A32D192ED03ULL) ^ 0x5745415448455231ULL;
    if (weather_rng_state == 0ULL) weather_rng_state = 0x9E3779B97F4A7C15ULL;
    weather_step_seq = 0;
    world_hour = 0u; // Gives 12:00 noon at lon=0 (Europe/Russia) on Day 1!

    // Spawn 16 realistic atmospheric systems (cyclones, anticyclones, tropical monsoons, arid ridges)
    weather_fronts.clear();
    weather_fronts.reserve(16);
    for (int i = 0; i < 16; ++i) {
        WeatherFront f;
        f.x = weather_rand01() * static_cast<float>(WEATHER_W);
        // Distribute across mid-latitudes (storm tracks) and tropics
        if (i < 10) {
            // Mid/high latitude storm tracks (North & South)
            const bool north = (i % 2 == 0);
            f.y = north ? (6.0f + weather_rand01() * 14.0f) : (32.0f + weather_rand01() * 12.0f);
            f.vx = 0.55f + weather_rand01() * 0.65f; // Westerlies move East (+X)
            f.vy = (weather_rand01() - 0.5f) * 0.18f;
            f.kind = (i % 3 == 0) ? 1u : ((i % 4 == 1) ? 2u : 0u);
        } else {
            // Tropical / subtropical belt (monsoon lows & subtropical highs)
            f.y = 19.0f + weather_rand01() * 14.0f;
            f.vx = -(0.35f + weather_rand01() * 0.45f); // Trade winds move West (-X)
            f.vy = (weather_rand01() - 0.5f) * 0.12f;
            f.kind = (i % 2 == 0) ? 2u : 3u;
        }
        f.radius_x = 6.5f + weather_rand01() * 6.5f;
        f.radius_y = 4.2f + weather_rand01() * 3.8f;
        f.intensity = 0.45f + weather_rand01() * 0.55f;
        f.moisture_add = (f.kind == 1u || f.kind == 3u) ? -0.35f : (0.45f + weather_rand01() * 0.45f);
        f.ttl_steps = static_cast<int16_t>(24 + static_cast<int32_t>(weather_rand01() * 48.0f));
        weather_fronts.push_back(f);
    }

    // Initialize snow baseline matching starting season (e.g. Jan 1 -> snow in Northern high latitudes!)
    const int32_t doy = compute_day_of_year();
    const float seasonal_cos = std::cos(kTwoPi * static_cast<float>(doy - 15) / 365.0f); // +1 in mid-Jan, -1 in mid-Jul
    for (int32_t idx = 0; idx < WEATHER_CELLS; ++idx) {
        const WeatherCellStatic &st = weather_static[static_cast<size_t>(idx)];
        WeatherCell &wc = weather_cells[static_cast<size_t>(idx)];
        wc = WeatherCell{};
        const float abs_lat = std::abs(st.lat_deg);
        const float hemi = (st.lat_deg >= 0.0f) ? 1.0f : -1.0f;
        const float base_t = 29.5f - abs_lat * 0.52f - st.elev_avg * 22.0f;
        const float amp = std::clamp((abs_lat - 10.0f) * 0.44f, 0.0f, 23.0f) * (1.0f - st.ocean_frac * 0.42f);
        const float t_est = base_t - hemi * seasonal_cos * amp;
        wc.temp_c = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(t_est)), -50, 55));
        if (st.ocean_frac < 0.75f && t_est < -1.0f && abs_lat >= 16.0f) {
            const float sn = std::clamp((-t_est - 1.0f) / 14.0f, 0.15f, 0.92f);
            wc.snow_q = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(sn * 255.0f)), 0, 255));
        } else {
            wc.snow_q = 0u;
        }
        wc.mud_q = 0u;
    }

    // Run 3 warm-up weather steps so realistic cloud fronts, winds & storms populate immediately on tick 0
    for (int s = 0; s < 3; ++s) {
        step_weather_grid();
    }
    weather_step_seq = 1;
    weather_visual_version++;
    net_weather_has_baseline = false;
    net_last_weather_seq = UINT32_MAX;
    net_last_world_hour = 255u;
}

void PixelWarSim::step_weather_grid() {
    if (grid_w <= 0 || grid_h <= 0) return;
    if (weather_fronts.empty()) {
        init_weather_for_world();
        return;
    }

    const int32_t doy = compute_day_of_year();
    // +1 around Jan 15 (Northern winter / Southern summer), -1 around Jul 15 (Northern summer / Southern winter)
    const float seasonal_cos = std::cos(kTwoPi * static_cast<float>(doy - 15) / 365.0f);

    // 1. Advance and recycle deterministic atmospheric fronts (wrap-by-X!)
    for (WeatherFront &f : weather_fronts) {
        f.x = wrap_wxf(f.x + f.vx, static_cast<float>(WEATHER_W));
        f.y = std::clamp(f.y + f.vy, 2.0f, static_cast<float>(WEATHER_H - 3));
        f.ttl_steps--;
        // Gentle Rossby-wave meandering
        f.vy = std::clamp(f.vy + (weather_rand01() - 0.5f) * 0.08f, -0.35f, 0.35f);
        if (f.ttl_steps <= 0) {
            f.x = weather_rand01() * static_cast<float>(WEATHER_W);
            const float pick = weather_rand01();
            if (pick < 0.42f) {
                // Northern storm track
                f.y = 5.0f + weather_rand01() * 16.0f;
                f.vx = 0.50f + weather_rand01() * 0.70f;
                f.kind = (weather_rand01() < 0.28f) ? 1u : ((weather_rand01() < 0.42f) ? 2u : 0u);
            } else if (pick < 0.72f) {
                // Southern storm track
                f.y = 31.0f + weather_rand01() * 13.0f;
                f.vx = 0.50f + weather_rand01() * 0.70f;
                f.kind = (weather_rand01() < 0.28f) ? 1u : ((weather_rand01() < 0.42f) ? 2u : 0u);
            } else {
                // Tropical / subtropical
                f.y = 18.0f + weather_rand01() * 15.0f;
                f.vx = -(0.32f + weather_rand01() * 0.48f);
                f.kind = (weather_rand01() < 0.55f) ? 2u : 3u;
            }
            f.vy = (weather_rand01() - 0.5f) * 0.16f;
            f.radius_x = 6.5f + weather_rand01() * 7.0f;
            f.radius_y = 4.0f + weather_rand01() * 4.2f;
            f.intensity = 0.45f + weather_rand01() * 0.55f;
            f.moisture_add = (f.kind == 1u || f.kind == 3u) ? -0.38f : (0.45f + weather_rand01() * 0.48f);
            f.ttl_steps = static_cast<int16_t>(26 + static_cast<int32_t>(weather_rand01() * 46.0f));
        }
    }

    // 2. Evaluate all 96x48 weather cells smoothly & deterministically
    constexpr float kW = static_cast<float>(WEATHER_W);
    for (int32_t wy = 0; wy < WEATHER_H; ++wy) {
        const float fy = static_cast<float>(wy) + 0.5f;
        for (int32_t wx = 0; wx < WEATHER_W; ++wx) {
            const size_t idx = static_cast<size_t>(wy) * WEATHER_W + static_cast<size_t>(wx);
            const WeatherCellStatic &st = weather_static[idx];
            WeatherCell &wc = weather_cells[idx];
            const float fx = static_cast<float>(wx) + 0.5f;

            const float abs_lat = std::abs(st.lat_deg);
            const float hemi = (st.lat_deg >= 0.0f) ? 1.0f : -1.0f;
            const SeasonType season = compute_season_at_lat(st.lat_deg, game_month, game_day);

            // Prevailing zonal winds (Westerlies in mid-latitudes, Trade Easterlies in tropics)
            float wind_x = (abs_lat < 26.0f)
                ? (-5.5f - st.ocean_frac * 3.5f)
                : (6.5f + st.ocean_frac * 5.2f);
            float wind_y = 0.8f * std::sin((fx / kW) * kTwoPi * 3.0f + static_cast<float>(weather_step_seq) * 0.04f);

            // Base humidity: oceans, tropics & forests hold more moisture; deserts are arid
            float moisture = 0.24f + st.ocean_frac * 0.30f + st.forest_frac * 0.14f - st.desert_frac * 0.34f;
            if (season == SeasonType::WET_TROPIC) moisture += 0.24f;
            else if (season == SeasonType::DRY_TROPIC) moisture -= 0.14f;
            else if (season == SeasonType::AUTUMN || season == SeasonType::SPRING) moisture += 0.08f;

            float pressure_anom = 0.0f; // negative = low pressure cyclone, positive = high pressure clear
            float front_storm = 0.0f;

            for (const WeatherFront &f : weather_fronts) {
                const float dx = wrap_wdx(f.x, fx, kW);
                const float dy = fy - f.y;
                const float nx = dx / std::max(1.5f, f.radius_x);
                const float ny = dy / std::max(1.5f, f.radius_y);
                const float r2 = nx * nx + ny * ny;
                if (r2 >= 2.25f) continue; // strict fast reject (1.5*radius)

                const float w_inf = std::exp(-r2 * 1.45f) * f.intensity;
                moisture += f.moisture_add * w_inf;
                if (f.kind == 0u || f.kind == 2u) {
                    pressure_anom -= w_inf;
                    if (f.kind == 2u) front_storm += w_inf;
                    // Cyclonic swirl around low-pressure center (Coriolis sign flips by hemisphere!)
                    const float spin = (st.lat_deg >= 0.0f) ? 1.0f : -1.0f;
                    wind_x += (-ny * spin * 9.5f + f.vx * 5.0f) * w_inf;
                    wind_y += (nx * spin * 8.5f + f.vy * 4.0f) * w_inf;
                } else {
                    pressure_anom += w_inf * 0.85f;
                    if (f.kind == 3u) wind_x += 3.5f * w_inf;
                }
            }

            // Orographic lift: mountains trap incoming moisture & amplify precipitation on slopes
            if (st.elev_avg > 0.24f && moisture > 0.35f) {
                moisture += (st.elev_avg - 0.24f) * 0.32f;
            }
            // High-altitude ridge wind amplification
            if (st.elev_avg > 0.30f) {
                const float ridge_k = 1.0f + (st.elev_avg - 0.30f) * 0.65f;
                wind_x *= ridge_k;
                wind_y *= ridge_k;
            }

            // Clamp wind to [-30..+30] m/s & smooth temporally with previous cell state
            const float prev_wx = static_cast<float>(wc.wind_x_q) * 0.25f;
            const float prev_wy = static_cast<float>(wc.wind_y_q) * 0.25f;
            wind_x = std::clamp(prev_wx * 0.35f + wind_x * 0.65f, -30.0f, 30.0f);
            wind_y = std::clamp(prev_wy * 0.35f + wind_y * 0.65f, -30.0f, 30.0f);
            const float wind_spd = std::hypot(wind_x, wind_y);

            // Cloud density & precipitation
            const float prev_cloud = static_cast<float>(wc.cloud_q) / 255.0f;
            float target_cloud = std::clamp(moisture * 0.88f - pressure_anom * 0.32f, 0.0f, 1.0f);
            if (st.desert_frac > 0.55f) target_cloud *= 0.45f;
            const float cloud = std::clamp(prev_cloud * 0.32f + target_cloud * 0.68f, 0.0f, 1.0f);

            // Temperature: latitude + hemisphere season + altitude lapse rate + ocean moderation + cloud cooling
            const float base_temp = 29.8f - abs_lat * 0.53f - st.elev_avg * 23.0f;
            const float season_amp = std::clamp((abs_lat - 10.0f) * 0.45f, 0.0f, 24.0f) * (1.0f - st.ocean_frac * 0.42f);
            float temp = base_temp - hemi * seasonal_cos * season_amp;
            if (st.desert_frac > 0.35f) {
                temp += 5.5f * st.desert_frac - cloud * 3.0f;
            }
            if (pressure_anom < -0.25f) temp -= 1.8f * std::min(1.0f, -pressure_anom);
            else if (pressure_anom > 0.25f && season == SeasonType::SUMMER) temp += 2.6f * std::min(1.0f, pressure_anom);
            // Equatorial guarantee: never freezing snow on equatorial lowlands
            if (abs_lat < 14.0f && st.elev_avg < 0.62f) {
                temp = std::max(temp, 18.0f);
            }
            const float prev_temp = static_cast<float>(wc.temp_c);
            temp = std::clamp(prev_temp * 0.30f + temp * 0.70f, -50.0f, 55.0f);

            // Precipitation intensity & weather classification
            float precip = 0.0f;
            if (cloud > 0.54f && moisture > 0.48f) {
                precip = std::clamp((cloud - 0.50f) * 1.95f + front_storm * 0.32f, 0.0f, 1.0f);
            }
            if (st.desert_frac > 0.55f) precip *= 0.22f;

            uint8_t wtype = static_cast<uint8_t>(WeatherType::CLEAR);
            if (st.desert_frac > 0.38f && temp >= 29.0f && precip < 0.15f && (wind_spd >= 10.5f || temp >= 36.0f)) {
                wtype = static_cast<uint8_t>(WeatherType::DUST_HEAT);
                precip = std::clamp((wind_spd - 7.0f) / 18.0f, 0.20f, 0.85f);
            } else if (precip >= 0.18f) {
                if (temp <= 0.8f && abs_lat >= 14.0f) {
                    wtype = (wind_spd >= 12.5f || precip >= 0.74f)
                        ? static_cast<uint8_t>(WeatherType::BLIZZARD)
                        : static_cast<uint8_t>(WeatherType::SNOW);
                } else {
                    wtype = (wind_spd >= 13.0f || precip >= 0.72f)
                        ? static_cast<uint8_t>(WeatherType::STORM)
                        : static_cast<uint8_t>(WeatherType::RAIN);
                }
            } else if (moisture > 0.56f && wind_spd < 6.8f && st.ocean_frac < 0.85f &&
                       temp > -2.0f && temp < 17.0f && cloud > 0.36f) {
                wtype = static_cast<uint8_t>(WeatherType::FOG);
            } else if (cloud >= 0.34f) {
                wtype = static_cast<uint8_t>(WeatherType::CLOUDY);
            } else {
                wtype = static_cast<uint8_t>(WeatherType::CLEAR);
            }

            // Snow depth & spring/autumn mud (rasputitsa!) state evolution
            float snow = static_cast<float>(wc.snow_q) / 255.0f;
            float mud = static_cast<float>(wc.mud_q) / 255.0f;
            if (st.ocean_frac >= 0.82f) {
                snow = 0.0f;
                mud = 0.0f;
            } else {
                if (abs_lat < 14.0f && st.elev_avg < 0.65f) {
                    snow = 0.0f;
                } else if (wtype == static_cast<uint8_t>(WeatherType::SNOW) || wtype == static_cast<uint8_t>(WeatherType::BLIZZARD)) {
                    snow = std::min(1.0f, snow + 0.08f + precip * 0.14f);
                } else if (temp <= -2.0f && season == SeasonType::WINTER && abs_lat >= 28.0f) {
                    snow = std::min(1.0f, snow + 0.025f);
                } else if (temp > 1.5f && snow > 0.0f) {
                    const float melt = std::min(snow, 0.04f + (temp - 1.5f) * 0.012f);
                    snow -= melt;
                    // Melting snow feeds spring rasputitsa mud on non-desert land!
                    if (st.desert_frac < 0.40f) {
                        mud = std::min(1.0f, mud + melt * 1.35f);
                    }
                }

                // Heavy rain/storm in spring/autumn creates rasputitsa mud!
                if (st.desert_frac < 0.45f && temp > 0.5f &&
                    (wtype == static_cast<uint8_t>(WeatherType::RAIN) || wtype == static_cast<uint8_t>(WeatherType::STORM))) {
                    const float season_mud_k = (season == SeasonType::SPRING || season == SeasonType::AUTUMN) ? 1.55f : 0.75f;
                    mud = std::min(1.0f, mud + (0.06f + precip * 0.12f) * season_mud_k);
                } else if (temp <= -1.0f) {
                    // Ground freezes hard in deep winter -> mud hardens
                    mud = std::max(0.0f, mud - 0.10f);
                } else {
                    const float dry_rate = (wtype == static_cast<uint8_t>(WeatherType::CLEAR)) ? 0.055f : 0.022f;
                    mud = std::max(0.0f, mud - dry_rate * (1.0f + std::max(0.0f, temp - 12.0f) * 0.03f));
                }
            }

            wc.weather_type = wtype;
            wc.cloud_q = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(cloud * 255.0f)), 0, 255));
            wc.precip_q = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(precip * 255.0f)), 0, 255));
            wc.temp_c = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(temp)), -50, 55));
            wc.wind_x_q = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(wind_x * 4.0f)), -127, 127));
            wc.wind_y_q = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(wind_y * 4.0f)), -127, 127));
            wc.snow_q = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(snow * 255.0f)), 0, 255));
            wc.mud_q = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(mud * 255.0f)), 0, 255));
        }
    }

    weather_step_seq++;
    weather_visual_version++;
}

const WeatherCell &PixelWarSim::get_weather_cell_at(float x, float y, int32_t *out_wx, int32_t *out_wy) const {
    const float gw = static_cast<float>(std::max(1, grid_w));
    const float gh = static_cast<float>(std::max(1, grid_h));
    const float u = wrap_x(x) / gw;
    const float v = std::clamp(y / gh, 0.0f, 0.9999f);
    const int32_t wx = wrap_wx(static_cast<int32_t>(u * static_cast<float>(WEATHER_W)), WEATHER_W);
    const int32_t wy = std::clamp(static_cast<int32_t>(v * static_cast<float>(WEATHER_H)), 0, WEATHER_H - 1);
    if (out_wx) *out_wx = wx;
    if (out_wy) *out_wy = wy;
    return weather_cells[static_cast<size_t>(wy) * WEATHER_W + static_cast<size_t>(wx)];
}

// ============================================================================
// UNIFIED DETERMINISTIC COMBAT & MOVEMENT ENVIRONMENT MODIFIERS (C++20)
// ============================================================================

void PixelWarSim::refresh_env_fast_caches() const {
    if (!env_lat_trig_init) {
        for (int32_t wy = 0; wy < WEATHER_H; ++wy) {
            const float v = (static_cast<float>(wy) + 0.5f) / static_cast<float>(WEATHER_H);
            const float lat = 82.0f - v * 142.0f;
            const float lr = lat * kDeg2Rad;
            env_lat_deg[static_cast<size_t>(wy)] = lat;
            env_lat_sin[static_cast<size_t>(wy)] = std::sin(lr);
            env_lat_cos[static_cast<size_t>(wy)] = std::cos(lr);
        }
        env_lat_trig_init = true;
    }
    const int32_t doy = compute_day_of_year();
    if (env_astro_doy != doy) {
        env_astro_doy = doy;
        const float decl_rad = 23.44f * std::sin(kTwoPi * static_cast<float>(doy - 80) / 365.0f) * kDeg2Rad;
        env_decl_sin = std::sin(decl_rad);
        env_decl_cos = std::cos(decl_rad);
        for (int32_t wy = 0; wy < WEATHER_H; ++wy) {
            env_lat_season[static_cast<size_t>(wy)] = compute_season_at_lat(env_lat_deg[static_cast<size_t>(wy)], game_month, game_day);
        }
    }
    if (env_astro_hour != world_hour) {
        env_astro_hour = world_hour;
        const float wh = static_cast<float>(world_hour);
        for (int32_t wx = 0; wx < WEATHER_W; ++wx) {
            const float u = (static_cast<float>(wx) + 0.5f) / static_cast<float>(WEATHER_W);
            float lh = std::fmod(wh + u * 24.0f, 24.0f);
            if (lh < 0.0f) lh += 24.0f;
            env_lon_local_h[static_cast<size_t>(wx)] = lh;
            env_lon_cos_ha[static_cast<size_t>(wx)] = std::cos((lh - 12.0f) * (kTwoPi / 24.0f));
        }
    }
    if (env_region_lut_count != regions.size() || env_region_lut.empty()) {
        int32_t max_rid = 0;
        for (const auto &rkv : regions) {
            if (rkv.first > max_rid) max_rid = rkv.first;
        }
        env_region_lut.assign(static_cast<size_t>(std::max(1, max_rid + 1)), RegionUrbanHint{});
        for (const auto &rkv : regions) {
            if (rkv.first >= 0 && static_cast<size_t>(rkv.first) < env_region_lut.size()) {
                RegionUrbanHint &h = env_region_lut[static_cast<size_t>(rkv.first)];
                h.cx = rkv.second.cx;
                h.cy = rkv.second.cy;
                h.valid = 1u;
                h.is_capital = rkv.second.is_capital ? 1u : 0u;
            }
        }
        env_region_lut_count = regions.size();
    }
}

CombatEnvModifiers PixelWarSim::compute_combat_env_modifiers(
    float x, float y, int32_t domain, bool is_armor, bool is_artillery,
    uint8_t attack_mode, bool is_attacker, float supply_pct) const {

    CombatEnvModifiers m;
    if (grid_w <= 0 || grid_h <= 0 || cell_terrain.empty()) return m;
    refresh_env_fast_caches();

    const float sc = grid_scale_factor();
    const int32_t ix = wrap_ix(static_cast<int32_t>(std::floor(x)));
    const int32_t iy = clamp_iy(static_cast<int32_t>(std::floor(y)));
    const size_t cidx = static_cast<size_t>(iy) * static_cast<size_t>(grid_w) + static_cast<size_t>(ix);

    const uint8_t raw_ter = (cidx < cell_terrain.size()) ? cell_terrain[cidx] : 1u;
    const float elev = (domain == 0) ? sample_elevation_01(x, y) : 0.0f;

    // O(1) flat weather cell + precomputed astronomical & seasonal tables (0 trig calls, 0 unordered_map lookups!)
    const int32_t wx = std::clamp((ix * WEATHER_W) / grid_w, 0, WEATHER_W - 1);
    const int32_t wy = std::clamp((iy * WEATHER_H) / grid_h, 0, WEATHER_H - 1);
    const WeatherCell &wc = weather_cells[static_cast<size_t>(wy) * WEATHER_W + static_cast<size_t>(wx)];
    const float lat = env_lat_deg[static_cast<size_t>(wy)];
    const SeasonType st = env_lat_season[static_cast<size_t>(wy)];
    const float lh = env_lon_local_h[static_cast<size_t>(wx)];
    const float sin_alt = env_lat_sin[static_cast<size_t>(wy)] * env_decl_sin +
                          env_lat_cos[static_cast<size_t>(wy)] * env_decl_cos * env_lon_cos_ha[static_cast<size_t>(wx)];
    DayPhase dp = DayPhase::DAY;
    if (sin_alt <= -0.06f) {
        dp = DayPhase::NIGHT;
    } else if (sin_alt < 0.14f) {
        dp = (lh < 12.0f) ? DayPhase::DAWN : DayPhase::DUSK;
    }

    // Detect urban / capital center via flat O(1) env_region_lut & river/strait crossing
    bool urban_center = (raw_ter == 7u);
    bool capital_city = false;
    bool river_crossing = false;
    if (domain == 0) {
        if (cidx < cell_region.size()) {
            const int32_t rid = cell_region[cidx];
            if (rid >= 0 && static_cast<size_t>(rid) < env_region_lut.size()) {
                const RegionUrbanHint &rh = env_region_lut[static_cast<size_t>(rid)];
                if (rh.valid) {
                    const float dx = wrap_dx(static_cast<float>(ix), rh.cx);
                    const float dy = rh.cy - static_cast<float>(iy);
                    const float urban_r = 6.5f * sc;
                    if (dx * dx + dy * dy <= urban_r * urban_r) {
                        urban_center = true;
                        capital_city = (rh.is_capital != 0u);
                    }
                }
            }
        }
        if (raw_ter > 0u) {
            const int32_t lx = (ix > 0) ? (ix - 1) : (grid_w - 1);
            const int32_t rx = (ix + 1 < grid_w) ? (ix + 1) : 0;
            const size_t row = static_cast<size_t>(iy) * static_cast<size_t>(grid_w);
            if (cell_terrain[row + static_cast<size_t>(lx)] == 0u ||
                cell_terrain[row + static_cast<size_t>(rx)] == 0u ||
                (iy > 0 && cell_terrain[cidx - static_cast<size_t>(grid_w)] == 0u) ||
                (iy + 1 < grid_h && cell_terrain[cidx + static_cast<size_t>(grid_w)] == 0u)) {
                river_crossing = true;
            }
        }
    }

    uint8_t tk = raw_ter;
    if (urban_center) {
        tk = 7u;
    } else if (raw_ter == 3u || (raw_ter > 0u && elev >= 0.48f)) {
        tk = 3u; // Mountains / high alpine
    } else if ((raw_ter == 1u || raw_ter == 2u || raw_ter == 5u) && elev >= 0.17f && elev < 0.48f) {
        tk = 8u; // Hills / uplands from relief_baked!
    }

    const float wx_ms = static_cast<float>(wc.wind_x_q) * 0.25f;
    const float wy_ms = static_cast<float>(wc.wind_y_q) * 0.25f;
    const float wind_ms = std::sqrt(wx_ms * wx_ms + wy_ms * wy_ms);
    const float temp_c = static_cast<float>(wc.temp_c);
    const float snow = static_cast<float>(wc.snow_q) * (1.0f / 255.0f);
    const float mud = static_cast<float>(wc.mud_q) * (1.0f / 255.0f);

    m.terrain_kind = tk;
    m.is_river_crossing = river_crossing;
    m.is_urban_center = urban_center;
    m.is_capital_city = capital_city;
    m.weather_type = wc.weather_type;
    m.season_type = static_cast<uint8_t>(st);
    m.day_phase = static_cast<uint8_t>(dp);
    m.local_hour = lh;
    m.temp_c = temp_c;
    m.wind_ms = wind_ms;
    m.wind_x_ms = wx_ms;
    m.wind_y_ms = wy_ms;
    m.cloud = static_cast<float>(wc.cloud_q) / 255.0f;
    m.precip = static_cast<float>(wc.precip_q) / 255.0f;
    m.snow = snow;
    m.mud = mud;

    float bth_mod = 0.0f;
    float air_mod = 0.0f;
    float sup_add = 0.0f;
    float attr_add = 0.0f;
    float org_mod = 0.0f;

    // 1. TERRAIN MODIFIERS (Land units; air/naval bypass ground friction)
    if (domain == 0) {
        switch (tk) {
            case 8: // Hills
                m.terrain_atk_mod = is_armor ? -0.16f : -0.10f;
                m.terrain_def_mod = 0.18f;
                m.terrain_spd_mod = is_armor ? -0.20f : -0.14f;
                bth_mod -= 0.14f;
                break;
            case 3: // Mountains
                m.terrain_atk_mod = is_armor ? -0.42f : -0.30f;
                m.terrain_def_mod = 0.36f;
                m.terrain_spd_mod = is_armor ? -0.52f : -0.40f;
                bth_mod -= 0.35f;
                sup_add += 0.32f;
                attr_add += 0.022f;
                break;
            case 2: // Forest / Taiga
            case 6: // Jungle
                m.terrain_atk_mod = is_armor ? -0.24f : -0.12f;
                m.terrain_def_mod = (tk == 6) ? 0.24f : 0.20f;
                m.terrain_spd_mod = is_armor ? -0.28f : -0.18f;
                bth_mod -= 0.20f;
                if (tk == 6) { sup_add += 0.20f; attr_add += 0.014f; }
                break;
            case 4: // Desert
                m.terrain_atk_mod = -0.06f;
                m.terrain_def_mod = -0.04f;
                m.terrain_spd_mod = -0.10f;
                sup_add += 0.28f;
                attr_add += (temp_c >= 34.0f) ? 0.026f : 0.012f;
                break;
            case 5: // Tundra
                m.terrain_atk_mod = -0.08f;
                m.terrain_def_mod = 0.06f;
                m.terrain_spd_mod = -0.16f;
                sup_add += 0.22f;
                if (temp_c <= -5.0f) attr_add += 0.015f;
                break;
            case 7: // Urban / Capital
                m.terrain_atk_mod = capital_city ? -0.28f : -0.20f;
                m.terrain_def_mod = capital_city ? 0.36f : 0.26f;
                m.terrain_spd_mod = -0.12f;
                bth_mod -= 0.24f;
                if (is_artillery) m.terrain_atk_mod *= 0.45f; // Artillery suppresses urban strongpoints
                break;
            default: // Plains (1)
                break;
        }
        if (river_crossing) {
            if (is_attacker) m.terrain_atk_mod -= 0.16f;
            m.terrain_def_mod += 0.14f;
            bth_mod -= 0.14f;
        }
    }

    // 2. WEATHER & WIND MODIFIERS
    switch (wc.weather_type) {
        case static_cast<uint8_t>(WeatherType::CLOUDY):
            air_mod -= 0.08f;
            break;
        case static_cast<uint8_t>(WeatherType::RAIN):
            m.weather_atk_mod = -0.12f;
            m.weather_def_mod = 0.06f;
            m.weather_spd_mod = -0.16f;
            bth_mod -= 0.15f;
            air_mod -= 0.22f;
            sup_add += 0.14f;
            org_mod -= 0.08f;
            break;
        case static_cast<uint8_t>(WeatherType::STORM):
            m.weather_atk_mod = -0.24f;
            m.weather_def_mod = 0.10f;
            m.weather_spd_mod = -0.28f;
            bth_mod -= 0.26f;
            air_mod -= 0.45f;
            sup_add += 0.34f;
            org_mod -= 0.22f;
            attr_add += (domain == 2) ? 0.015f : 0.008f;
            break;
        case static_cast<uint8_t>(WeatherType::SNOW):
            m.weather_atk_mod = -0.18f;
            m.weather_def_mod = 0.10f;
            m.weather_spd_mod = -0.26f;
            bth_mod -= 0.22f;
            air_mod -= 0.30f;
            sup_add += 0.28f;
            org_mod -= 0.16f;
            attr_add += 0.018f;
            break;
        case static_cast<uint8_t>(WeatherType::BLIZZARD):
            m.weather_atk_mod = -0.34f;
            m.weather_def_mod = 0.14f;
            m.weather_spd_mod = -0.40f;
            bth_mod -= 0.35f;
            air_mod -= 0.58f;
            sup_add += 0.52f;
            org_mod -= 0.34f;
            attr_add += 0.042f + ((tk == 3u) ? 0.020f : 0.0f);
            break;
        case static_cast<uint8_t>(WeatherType::FOG):
            m.weather_atk_mod = -0.20f;
            m.weather_def_mod = 0.16f; // Stealth & ambush advantage to defender
            m.weather_spd_mod = -0.12f;
            air_mod -= 0.42f;
            break;
        case static_cast<uint8_t>(WeatherType::DUST_HEAT):
            m.weather_atk_mod = -0.18f;
            m.weather_def_mod = 0.04f;
            m.weather_spd_mod = -0.22f;
            bth_mod -= 0.18f;
            air_mod -= 0.36f;
            sup_add += 0.38f;
            org_mod -= 0.18f;
            attr_add += 0.032f;
            break;
        default: // CLEAR
            break;
    }

    // Strong wind affects aviation, artillery fire accuracy, and severe storms
    if (wind_ms > 9.0f) {
        const float w_excess = std::clamp((wind_ms - 9.0f) / 18.0f, 0.0f, 1.0f);
        m.wind_support_mod = -0.26f * w_excess;
        air_mod += m.wind_support_mod;
        if (is_artillery || domain == 1) {
            m.weather_atk_mod += m.wind_support_mod * 0.75f;
        } else if (wc.weather_type == static_cast<uint8_t>(WeatherType::STORM) ||
                   wc.weather_type == static_cast<uint8_t>(WeatherType::BLIZZARD) ||
                   wc.weather_type == static_cast<uint8_t>(WeatherType::DUST_HEAT)) {
            m.weather_atk_mod -= 0.08f * w_excess;
            m.weather_spd_mod -= 0.08f * w_excess;
        }
    }

    // 3. SEASON & SOIL (WINTER FROSTBITE / SPRING-AUTUMN RASPUTITSA MUD)
    if (domain == 0) {
        if (st == SeasonType::WINTER && temp_c <= 0.0f && std::abs(lat) >= 14.0f) {
            const float cold_k = std::clamp((-temp_c) / 24.0f, 0.15f, 1.0f);
            m.season_atk_mod -= 0.08f * cold_k;
            m.season_spd_mod -= (0.08f + snow * 0.12f) * cold_k;
            sup_add += 0.16f * cold_k;
            // Frostbite risk ramps sharply when supply is degraded!
            const float low_sup = std::clamp((75.0f - supply_pct) / 75.0f, 0.0f, 1.0f);
            attr_add += (0.008f + 0.036f * low_sup) * cold_k;
            org_mod -= 0.10f * cold_k;
        }
        if (mud > 0.18f) {
            const float mud_eff = std::clamp((mud - 0.15f) / 0.85f, 0.0f, 1.0f);
            m.season_atk_mod -= 0.12f * mud_eff;
            m.season_spd_mod -= (is_armor ? 0.34f : 0.24f) * mud_eff;
            bth_mod -= (is_armor ? 0.28f : 0.18f) * mud_eff;
            sup_add += 0.22f * mud_eff;
        }
        if (st == SeasonType::SUMMER && tk == 4u && temp_c >= 36.0f) {
            const float heat_k = std::clamp((temp_c - 35.0f) / 15.0f, 0.0f, 1.0f);
            attr_add += 0.022f * heat_k;
            sup_add += 0.18f * heat_k;
        }
    }

    // 4. TIME OF DAY (MORNING / DAY / EVENING / NIGHT)
    if (dp == DayPhase::NIGHT) {
        m.time_atk_mod = -0.18f;
        m.time_def_mod = (attack_mode == static_cast<uint8_t>(AttackMode::CAUTIOUS)) ? 0.20f : 0.12f;
        m.time_spd_mod = -0.18f;
        air_mod -= 0.24f;
        bth_mod -= 0.18f;
    } else if (dp == DayPhase::DAWN || dp == DayPhase::DUSK) {
        m.time_atk_mod = -0.06f;
        m.time_def_mod = 0.04f;
        m.time_spd_mod = -0.05f;
        air_mod -= 0.08f;
    }

    // 5. COMBINE & CLAMP STRICTLY (NO 0-speed stalls, NO NaN, NO one-tick army wipes!)
    const float raw_atk = (1.0f + m.terrain_atk_mod) * (1.0f + m.weather_atk_mod) *
                          (1.0f + m.season_atk_mod) * (1.0f + m.time_atk_mod);
    const float raw_def = (1.0f + m.terrain_def_mod) * (1.0f + m.weather_def_mod) *
                          (1.0f + m.time_def_mod);
    const float raw_spd = (1.0f + m.terrain_spd_mod) * (1.0f + m.weather_spd_mod) *
                          (1.0f + m.season_spd_mod) * (1.0f + m.time_spd_mod);

    m.atk_mult = std::clamp(raw_atk, 0.25f, 1.50f);
    m.def_mult = std::clamp(raw_def, 0.40f, 1.85f);
    m.spd_mult = std::clamp(raw_spd, 0.25f, 1.25f);
    m.bth_mult = std::clamp(1.0f + bth_mod, 0.25f, 1.40f);
    m.air_eff_mult = std::clamp(1.0f + air_mod, 0.30f, 1.15f);
    m.supply_drain_mult = std::clamp(1.0f + sup_add, 1.0f, 2.20f);
    m.attrition_hp_tick = std::clamp(attr_add, 0.0f, 0.14f);
    m.org_rec_mult = std::clamp(1.0f + org_mod, 0.35f, 1.15f);
    return m;
}

Dictionary PixelWarSim::env_modifiers_to_dict(const CombatEnvModifiers &m) const {
    Dictionary d;
    d["terrain_kind"] = static_cast<int32_t>(m.terrain_kind);
    d["terrain_ru"] = String::utf8(terrain_kind_ru(m.terrain_kind));
    d["is_river_crossing"] = m.is_river_crossing;
    d["is_urban_center"] = m.is_urban_center;
    d["is_capital_city"] = m.is_capital_city;

    d["weather_type"] = static_cast<int32_t>(m.weather_type);
    d["weather_key"] = String(weather_type_key(m.weather_type));
    d["weather_ru"] = String::utf8(weather_type_ru(m.weather_type));

    d["season_type"] = static_cast<int32_t>(m.season_type);
    d["season_key"] = String(season_type_key(m.season_type));
    d["season_ru"] = String::utf8(season_type_ru(m.season_type));

    d["day_phase"] = static_cast<int32_t>(m.day_phase);
    d["day_phase_key"] = String(day_phase_key(m.day_phase));
    d["day_phase_ru"] = String::utf8(day_phase_ru(m.day_phase));
    d["local_hour"] = m.local_hour;

    d["temp_c"] = m.temp_c;
    d["wind_ms"] = std::round(m.wind_ms * 10.0f) / 10.0f;
    d["wind_x_ms"] = m.wind_x_ms;
    d["wind_y_ms"] = m.wind_y_ms;
    d["cloud"] = m.cloud;
    d["precip"] = m.precip;
    d["snow"] = m.snow;
    d["mud"] = m.mud;

    // Integer percentages for direct compact UI labels
    d["terrain_atk_pct"] = static_cast<int32_t>(std::lround(m.terrain_atk_mod * 100.0f));
    d["terrain_def_pct"] = static_cast<int32_t>(std::lround(m.terrain_def_mod * 100.0f));
    d["terrain_spd_pct"] = static_cast<int32_t>(std::lround(m.terrain_spd_mod * 100.0f));
    d["weather_atk_pct"] = static_cast<int32_t>(std::lround(m.weather_atk_mod * 100.0f));
    d["weather_def_pct"] = static_cast<int32_t>(std::lround(m.weather_def_mod * 100.0f));
    d["weather_spd_pct"] = static_cast<int32_t>(std::lround(m.weather_spd_mod * 100.0f));
    d["wind_support_pct"] = static_cast<int32_t>(std::lround(m.wind_support_mod * 100.0f));
    d["season_atk_pct"] = static_cast<int32_t>(std::lround(m.season_atk_mod * 100.0f));
    d["season_spd_pct"] = static_cast<int32_t>(std::lround(m.season_spd_mod * 100.0f));
    d["time_atk_pct"] = static_cast<int32_t>(std::lround(m.time_atk_mod * 100.0f));
    d["time_def_pct"] = static_cast<int32_t>(std::lround(m.time_def_mod * 100.0f));
    d["time_spd_pct"] = static_cast<int32_t>(std::lround(m.time_spd_mod * 100.0f));

    d["atk_mult"] = m.atk_mult;
    d["def_mult"] = m.def_mult;
    d["spd_mult"] = m.spd_mult;
    d["bth_mult"] = m.bth_mult;
    d["air_eff_mult"] = m.air_eff_mult;
    d["supply_drain_mult"] = m.supply_drain_mult;
    d["attrition_hp_tick"] = m.attrition_hp_tick;
    d["org_rec_mult"] = m.org_rec_mult;
    return d;
}

// ============================================================================
// WEATHER GPU TEXTURE EXPORTS & QUERY API
// ============================================================================

PackedByteArray PixelWarSim::get_weather_grid_rgba8() const {
    PackedByteArray out;
    out.resize(static_cast<int64_t>(WEATHER_CELLS) * 4);
    uint8_t *dst = out.ptrw();
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) {
        const WeatherCell &wc = weather_cells[static_cast<size_t>(i)];
        const int32_t o = i * 4;
        dst[o + 0] = wc.cloud_q;
        dst[o + 1] = wc.precip_q;
        // Map signed int8 [-127..127] -> [0..255] with 128 = 0 m/s
        dst[o + 2] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(wc.wind_x_q) + 128, 0, 255));
        dst[o + 3] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(wc.wind_y_q) + 128, 0, 255));
    }
    return out;
}

PackedByteArray PixelWarSim::get_weather_climate_rgba8() const {
    PackedByteArray out;
    out.resize(static_cast<int64_t>(WEATHER_CELLS) * 4);
    uint8_t *dst = out.ptrw();
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) {
        const WeatherCell &wc = weather_cells[static_cast<size_t>(i)];
        const int32_t o = i * 4;
        dst[o + 0] = wc.snow_q;
        dst[o + 1] = wc.mud_q;
        const int32_t temp_q = static_cast<int32_t>(std::lround((static_cast<float>(wc.temp_c) + 50.0f) * (255.0f / 105.0f)));
        dst[o + 2] = static_cast<uint8_t>(std::clamp(temp_q, 0, 255));
        dst[o + 3] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(wc.weather_type) * 36, 0, 255));
    }
    return out;
}

Dictionary PixelWarSim::get_world_time_info() const {
    Dictionary d;
    char date_buf[32];
    std::snprintf(date_buf, sizeof(date_buf), "%02d.%02d.%04d", game_day, game_month, game_year);
    const int32_t doy = compute_day_of_year();
    const float decl_deg = 23.44f * std::sin(kTwoPi * static_cast<float>(doy - 80) / 365.0f);
    // Compute player capital local time & season for the HUD clock
    float px = static_cast<float>(grid_w) * 0.5f;
    float py = static_cast<float>(grid_h) * 0.25f;
    if (const CountryData *cp = get_country_ptr(human_country_id)) {
        px = cp->cap_x;
        py = cp->cap_y;
    }
    float local_h = 12.0f;
    float daylight = 1.0f;
    const DayPhase dp = compute_day_phase_at(px, py, &local_h, &daylight);
    const float lat = compute_latitude_deg(py);
    const SeasonType st = compute_season_at_lat(lat, game_month, game_day);
    char hour_buf[16];
    const int32_t hh = static_cast<int32_t>(std::floor(local_h)) % 24;
    std::snprintf(hour_buf, sizeof(hour_buf), "%02d:00", hh);

    d["date"] = String::utf8(date_buf);
    d["year"] = game_year;
    d["month"] = game_month;
    d["day"] = game_day;
    d["day_of_year"] = doy;
    d["world_hour"] = static_cast<int32_t>(world_hour);
    d["local_hour"] = local_h;
    d["local_hour_str"] = String::utf8(hour_buf);
    d["day_phase"] = static_cast<int32_t>(dp);
    d["day_phase_key"] = String(day_phase_key(static_cast<uint8_t>(dp)));
    d["day_phase_ru"] = String::utf8(day_phase_ru(static_cast<uint8_t>(dp)));
    d["daylight"] = daylight;
    d["solar_decl_deg"] = decl_deg;
    d["season_type"] = static_cast<int32_t>(st);
    d["season_key"] = String(season_type_key(static_cast<uint8_t>(st)));
    d["season_ru"] = String::utf8(season_type_ru(static_cast<uint8_t>(st)));
    d["season_year_frac"] = static_cast<float>(doy) / 365.0f;
    d["weather_version"] = static_cast<int64_t>(weather_visual_version);
    d["weather_step_seq"] = static_cast<int64_t>(weather_step_seq);
    return d;
}

Dictionary PixelWarSim::get_weather_at_cell(float x, float y) const {
    const WeatherCell &wc = get_weather_cell_at(x, y);
    const float lat = compute_latitude_deg(y);
    const SeasonType st = compute_season_at_lat(lat, game_month, game_day);
    float lh = 12.0f;
    float daylight = 1.0f;
    const DayPhase dp = compute_day_phase_at(x, y, &lh, &daylight);
    const float wx_ms = static_cast<float>(wc.wind_x_q) * 0.25f;
    const float wy_ms = static_cast<float>(wc.wind_y_q) * 0.25f;
    const float wind_ms = std::hypot(wx_ms, wy_ms);

    Dictionary d;
    d["weather_type"] = static_cast<int32_t>(wc.weather_type);
    d["weather_key"] = String(weather_type_key(wc.weather_type));
    d["weather_ru"] = String::utf8(weather_type_ru(wc.weather_type));
    d["season_type"] = static_cast<int32_t>(st);
    d["season_key"] = String(season_type_key(static_cast<uint8_t>(st)));
    d["season_ru"] = String::utf8(season_type_ru(static_cast<uint8_t>(st)));
    d["day_phase"] = static_cast<int32_t>(dp);
    d["day_phase_key"] = String(day_phase_key(static_cast<uint8_t>(dp)));
    d["day_phase_ru"] = String::utf8(day_phase_ru(static_cast<uint8_t>(dp)));
    d["local_hour"] = lh;
    d["daylight"] = daylight;
    d["lat_deg"] = lat;
    d["temp_c"] = static_cast<int32_t>(wc.temp_c);
    d["cloud"] = static_cast<float>(wc.cloud_q) / 255.0f;
    d["precip"] = static_cast<float>(wc.precip_q) / 255.0f;
    d["snow"] = static_cast<float>(wc.snow_q) / 255.0f;
    d["mud"] = static_cast<float>(wc.mud_q) / 255.0f;
    d["wind_x_ms"] = wx_ms;
    d["wind_y_ms"] = wy_ms;
    d["wind_ms"] = std::round(wind_ms * 10.0f) / 10.0f;
    return d;
}

Dictionary PixelWarSim::get_env_modifiers_at_cell(float x, float y, int32_t domain, bool is_armor,
                                                  bool is_artillery, int32_t attack_mode, bool is_attacker,
                                                  float supply_pct) const {
    const CombatEnvModifiers m = compute_combat_env_modifiers(
        x, y, domain, is_armor, is_artillery,
        static_cast<uint8_t>(std::clamp(attack_mode, 0, 3)), is_attacker, supply_pct);
    return env_modifiers_to_dict(m);
}

Dictionary PixelWarSim::get_unit_env_modifiers(int64_t unit_id) const {
    if (unit_id <= 0) return Dictionary();
    const UnitData *u = units.find_ptr(static_cast<uint64_t>(unit_id));
    if (!u) return Dictionary();
    const uint8_t amode = get_unit_attack_mode(*u);
    const CombatEnvModifiers m = compute_combat_env_modifiers(
        u->x, u->y, u->domain, u->cached_is_armor, u->cached_is_artillery,
        amode, true, u->supply);
    Dictionary d = env_modifiers_to_dict(m);
    d["unit_id"] = unit_id;
    return d;
}

Dictionary PixelWarSim::get_weather_net_telemetry() const {
    Dictionary d;
    d["weather_bytes_sent"] = static_cast<int64_t>(net_weather_bytes_sent);
    d["weather_packets_sent"] = static_cast<int64_t>(net_weather_packets_sent);
    d["weather_step_seq"] = static_cast<int64_t>(weather_step_seq);
    d["world_hour"] = static_cast<int32_t>(world_hour);
    return d;
}

void PixelWarSim::render_set_day_night_visual(bool enabled, float visual_hour) {
    render_day_night_enabled = enabled;
    render_visual_hour = std::fmod(visual_hour, 24.0f);
    if (render_visual_hour < 0.0f) render_visual_hour += 24.0f;
}

bool PixelWarSim::cmd_sandbox_set_weather_area(float cx, float cy, float radius_cells, int32_t weather_type,
                                               float temp_c, float wind_x_ms, float wind_y_ms, float snow_01, float mud_01,
                                               int32_t set_month, int32_t set_day, int32_t set_world_hour) {
    if (!initialized || !sandbox.enabled) return false;
    if (set_month >= 1 && set_month <= 12) game_month = set_month;
    if (set_day >= 1 && set_day <= 28) game_day = set_day;
    if (set_world_hour >= 0 && set_world_hour <= 23) world_hour = static_cast<uint8_t>(set_world_hour);

    const float gw = static_cast<float>(std::max(1, grid_w));
    const float gh = static_cast<float>(std::max(1, grid_h));
    const float fcx = (wrap_x(cx) / gw) * static_cast<float>(WEATHER_W);
    const float fcy = std::clamp(cy / gh, 0.0f, 0.9999f) * static_cast<float>(WEATHER_H);
    const float rw = std::max(1.0f, (radius_cells / gw) * static_cast<float>(WEATHER_W));
    const float rh = std::max(1.0f, (radius_cells / gh) * static_cast<float>(WEATHER_H));

    const uint8_t wt = static_cast<uint8_t>(std::clamp(weather_type, 0, 7));
    const uint8_t cq = (wt == 0u) ? 20u : ((wt == 1u || wt == 6u) ? 165u : ((wt == 7u) ? 95u : 235u));
    const uint8_t pq = (wt == 2u || wt == 4u) ? 155u : ((wt == 3u || wt == 5u) ? 235u : ((wt == 7u) ? 160u : 0u));
    const int8_t tc = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(temp_c)), -50, 55));
    const int8_t wxq = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(wind_x_ms * 4.0f)), -127, 127));
    const int8_t wyq = static_cast<int8_t>(std::clamp(static_cast<int32_t>(std::lround(wind_y_ms * 4.0f)), -127, 127));
    const uint8_t sq = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(snow_01 * 255.0f)), 0, 255));
    const uint8_t mq = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(mud_01 * 255.0f)), 0, 255));

    for (int32_t wy = 0; wy < WEATHER_H; ++wy) {
        const float dy = (static_cast<float>(wy) + 0.5f - fcy) / rh;
        if (dy * dy > 1.0f) continue;
        for (int32_t wx = 0; wx < WEATHER_W; ++wx) {
            const float dx = wrap_wdx(fcx, static_cast<float>(wx) + 0.5f, static_cast<float>(WEATHER_W)) / rw;
            if (dx * dx + dy * dy <= 1.0f) {
                WeatherCell &wc = weather_cells[static_cast<size_t>(wy) * WEATHER_W + static_cast<size_t>(wx)];
                wc.weather_type = wt;
                wc.cloud_q = cq;
                wc.precip_q = pq;
                wc.temp_c = tc;
                wc.wind_x_q = wxq;
                wc.wind_y_q = wyq;
                wc.snow_q = sq;
                wc.mud_q = mq;
            }
        }
    }
    weather_step_seq++;
    weather_visual_version++;
    net_weather_force_full = true;
    return true;
}

// ============================================================================
// STRUCTURED WAR GOALS SYSTEM (5 TYPES, VALIDATION, TICKING SCORE & REPARATIONS)
// ============================================================================

WarRecord *PixelWarSim::find_war_between(int32_t a, int32_t b) {
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        if (!wr.active) continue;
        bool a_atk = false, a_def = false, b_atk = false, b_def = false;
        for (const auto &p : wr.attackers) {
            if (p.country_id == a) a_atk = true;
            if (p.country_id == b) b_atk = true;
        }
        for (const auto &p : wr.defenders) {
            if (p.country_id == a) a_def = true;
            if (p.country_id == b) b_def = true;
        }
        if ((a_atk && b_def) || (a_def && b_atk)) return &wr;
    }
    return nullptr;
}

const WarRecord *PixelWarSim::find_war_between(int32_t a, int32_t b) const {
    for (const auto &wkv : active_wars) {
        const WarRecord &wr = wkv.second;
        if (!wr.active) continue;
        bool a_atk = false, a_def = false, b_atk = false, b_def = false;
        for (const auto &p : wr.attackers) {
            if (p.country_id == a) a_atk = true;
            if (p.country_id == b) b_atk = true;
        }
        for (const auto &p : wr.defenders) {
            if (p.country_id == a) a_def = true;
            if (p.country_id == b) b_def = true;
        }
        if ((a_atk && b_def) || (a_def && b_atk)) return &wr;
    }
    return nullptr;
}

std::string PixelWarSim::format_war_goal_short_ru(const WarGoalData &g) const {
    std::string base = war_goal_type_ru_fn(g.type);
    if ((g.type == WarGoalType::CONQUER_REGION || g.type == WarGoalType::LIBERATE_CORES) && !g.target_region_ids.empty()) {
        const RegionData *r0 = get_region_ptr(g.target_region_ids[0]);
        if (r0) {
            base += " — " + (r0->name.empty() ? r0->city_name : r0->name);
            if (g.target_region_ids.size() > 1u) {
                base += " (+" + std::to_string(g.target_region_ids.size() - 1u) + ")";
            }
        }
    }
    return base;
}

bool PixelWarSim::check_war_goal_held_by_attacker(const WarGoalData &g) const {
    const CountryData *def_c = get_country_ptr(g.defender_id);
    if (!def_c || !def_c->alive) return true;

    auto is_attacker_side = [&](int32_t holder) -> bool {
        if (holder <= 0) return false;
        if (holder == g.attacker_id || (g.beneficiary_id > 0 && holder == g.beneficiary_id)) return true;
        return are_allies(g.attacker_id, holder);
    };

    switch (g.type) {
        case WarGoalType::CONQUER_REGION:
        case WarGoalType::LIBERATE_CORES: {
            if (g.target_region_ids.empty()) return false;
            int32_t valid_cnt = 0;
            int32_t held_cnt = 0;
            for (int32_t rid : g.target_region_ids) {
                const RegionData *rp = get_region_ptr(rid);
                if (!rp) continue;
                valid_cnt++;
                const int32_t rx = wrap_ix(static_cast<int32_t>(std::round(rp->cx)));
                const int32_t ry = clamp_iy(static_cast<int32_t>(std::round(rp->cy)));
                const int32_t cur_own = static_cast<int32_t>(cell_owner[static_cast<size_t>(ry) * static_cast<size_t>(grid_w) + static_cast<size_t>(rx)]);
                if (is_attacker_side(cur_own) || is_attacker_side(rp->owner_id)) {
                    held_cnt++;
                }
            }
            return valid_cnt > 0 && held_cnt == valid_cnt;
        }
        case WarGoalType::ANNEX_ALL: {
            const double lost = (def_c->starting_cells > 0u)
                ? (1.0 - static_cast<double>(def_c->current_cells) / static_cast<double>(def_c->starting_cells))
                : 1.0;
            return (def_c->capital_occupied_by > 0 && is_attacker_side(def_c->capital_occupied_by)) || lost >= 0.45;
        }
        case WarGoalType::PUPPET: {
            const double lost = (def_c->starting_cells > 0u)
                ? (1.0 - static_cast<double>(def_c->current_cells) / static_cast<double>(def_c->starting_cells))
                : 1.0;
            return (def_c->capital_occupied_by > 0 && is_attacker_side(def_c->capital_occupied_by)) || lost >= 0.30;
        }
        case WarGoalType::REPARATIONS: {
            const double lost = (def_c->starting_cells > 0u)
                ? (1.0 - static_cast<double>(def_c->current_cells) / static_cast<double>(def_c->starting_cells))
                : 1.0;
            if (lost >= 0.12) return true;
            if (const WarRecord *wr = find_war_between(g.attacker_id, g.defender_id)) {
                for (const auto &ckv : wr->captured_city_controllers) {
                    if (is_attacker_side(ckv.second)) return true;
                }
                int64_t atk_loss = 0, def_loss = 0;
                for (const auto &p : wr->attackers) atk_loss += p.manpower_lost;
                for (const auto &p : wr->defenders) def_loss += p.manpower_lost;
                if (def_loss >= 15000 && def_loss > atk_loss * 12 / 10) return true;
            }
            return false;
        }
        default:
            return false;
    }
}

void PixelWarSim::sanitize_war_goal_targets(WarRecord &wr) {
    WarGoalData &g = wr.goal_data;
    if (g.attacker_id <= 0 && !wr.attackers.empty()) g.attacker_id = wr.attackers[0].country_id;
    if (g.defender_id <= 0 && !wr.defenders.empty()) g.defender_id = wr.defenders[0].country_id;
    if (g.beneficiary_id <= 0) g.beneficiary_id = g.attacker_id;

    const CountryData *def_c = get_country_ptr(g.defender_id);
    if (!def_c || !def_c->alive) {
        if (g.status == WarGoalStatus::ACTIVE) {
            g.status = g.goal_held_by_attacker ? WarGoalStatus::ACHIEVED : WarGoalStatus::FAILED;
        }
        return;
    }

    if (g.type == WarGoalType::CONQUER_REGION || g.type == WarGoalType::LIBERATE_CORES) {
        std::vector<int32_t> kept;
        kept.reserve(g.target_region_ids.size());
        for (int32_t rid : g.target_region_ids) {
            const RegionData *rp = get_region_ptr(rid);
            if (!rp) continue;
            // Keep if still owned by defender OR currently occupied/held by attacker or its war allies
            const int32_t rx = wrap_ix(static_cast<int32_t>(std::round(rp->cx)));
            const int32_t ry = clamp_iy(static_cast<int32_t>(std::round(rp->cy)));
            const int32_t pix_own = static_cast<int32_t>(cell_owner[static_cast<size_t>(ry) * static_cast<size_t>(grid_w) + static_cast<size_t>(rx)]);
            const bool relevant = (rp->owner_id == g.defender_id) || (rp->core_owner_id == g.defender_id) ||
                                  (rp->owner_id == g.attacker_id) || (pix_own == g.attacker_id) ||
                                  (pix_own == g.defender_id) || are_allies(g.attacker_id, pix_own) ||
                                  are_allies(g.defender_id, rp->owner_id);
            if (relevant) {
                kept.push_back(rid);
            }
        }
        g.target_region_ids = std::move(kept);
        if (g.target_region_ids.empty() && g.status == WarGoalStatus::ACTIVE) {
            g.status = WarGoalStatus::FAILED;
            g.goal_held_by_attacker = false;
        }
    }
}

void PixelWarSim::step_war_goals_daily() {
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        if (!wr.active) continue;
        sanitize_war_goal_targets(wr);
        WarGoalData &g = wr.goal_data;
        if (g.status != WarGoalStatus::ACTIVE) continue;

        const bool held = check_war_goal_held_by_attacker(g);
        g.goal_held_by_attacker = held;
        if (held) {
            g.war_goal_progress = std::min(50.0f, g.war_goal_progress + 2.5f);
        } else {
            g.war_goal_progress = std::max(-35.0f, g.war_goal_progress - 1.0f);
        }
    }
}

void PixelWarSim::step_reparations_daily() {
    if (active_reparations.empty()) return;
    bool changed = false;
    for (auto it = active_reparations.begin(); it != active_reparations.end();) {
        ActiveReparationPact &rp = *it;
        const CountryData *payer = get_country_ptr(rp.payer_id);
        const CountryData *recv = get_country_ptr(rp.receiver_id);
        if (!payer || !payer->alive || !recv || !recv->alive || rp.months_left <= 0 || are_at_war(rp.payer_id, rp.receiver_id)) {
            it = active_reparations.erase(it);
            changed = true;
            continue;
        }
        if (total_sim_days >= rp.next_pay_day) {
            const CountryEcoProfile *ep = get_eco_ptr(rp.payer_id);
            const int64_t avail = ep ? std::max<int64_t>(0LL, ep->treasury_cents) : 0LL;
            const int64_t pay = std::min(avail, std::max<int64_t>(0LL, rp.monthly_cents));
            if (pay > 0LL) {
                ledger_transfer_money(rp.payer_id, rp.receiver_id, pay);
            }
            rp.months_left--;
            rp.next_pay_day = total_sim_days + 30;
            changed = true;
            if (rp.months_left <= 0) {
                it = active_reparations.erase(it);
                continue;
            }
        }
        ++it;
    }
    if (changed) {
        geo_net_version++;
        geo_net_dirty = true;
    }
}

double PixelWarSim::compute_effective_warscore_against(int32_t winner_id, int32_t loser_id, const WarRecord **out_war) const {
    const double base_cap = compute_country_capitulation_pct(loser_id);
    const WarRecord *wr = find_war_between(winner_id, loser_id);
    if (out_war) *out_war = wr;
    if (!wr) return base_cap;
    const WarGoalData &g = wr->goal_data;
    double goal_bonus = 0.0;
    if (g.status == WarGoalStatus::ACTIVE || g.status == WarGoalStatus::ACHIEVED) {
        if (g.attacker_id == winner_id && g.defender_id == loser_id) {
            goal_bonus = static_cast<double>(g.war_goal_progress);
        } else if (g.defender_id == winner_id && g.attacker_id == loser_id) {
            goal_bonus = static_cast<double>(-g.war_goal_progress);
        }
    }
    return std::clamp(base_cap + std::max(0.0, goal_bonus), 0.0, 100.0);
}

void PixelWarSim::migrate_legacy_war_goals() {
    for (auto &wkv : active_wars) {
        WarRecord &wr = wkv.second;
        WarGoalData &g = wr.goal_data;
        if (g.attacker_id > 0 && g.defender_id > 0 && g.required_warscore > 0) continue;
        g.type = parse_legacy_goal_str(wr.war_goal);
        g.status = WarGoalStatus::ACTIVE;
        g.attacker_id = wr.attackers.empty() ? 0 : wr.attackers[0].country_id;
        g.defender_id = wr.defenders.empty() ? 0 : wr.defenders[0].country_id;
        g.beneficiary_id = g.attacker_id;
        g.target_region_ids.clear();
        if (g.type == WarGoalType::CONQUER_REGION && g.defender_id > 0) {
            // Pick closest region of defender to attacker's capital
            const CountryData *ac = get_country_ptr(g.attacker_id);
            float ax = ac ? ac->cap_x : static_cast<float>(grid_w) * 0.5f;
            float ay = ac ? ac->cap_y : static_cast<float>(grid_h) * 0.5f;
            int32_t best_rid = 0;
            float best_d2 = 1e30f;
            for (const RegionData *rp : regions_dense) {
                if (rp->owner_id != g.defender_id) continue;
                const float d2 = wrap_dist_sq(ax, ay, rp->cx, rp->cy);
                if (d2 < best_d2) { best_d2 = d2; best_rid = rp->id; }
            }
            if (best_rid > 0) g.target_region_ids.push_back(best_rid);
        }
        g.required_warscore = default_required_warscore(g.type, g.target_region_ids.size());
        g.war_goal_progress = 0.0f;
        g.goal_held_by_attacker = false;
    }
}

Array PixelWarSim::get_war_goal_candidate_regions(int32_t actor_id, int32_t target_id, int32_t goal_type) const {
    Array out;
    const CountryData *ac = get_country_ptr(actor_id);
    const CountryData *tc = get_country_ptr(target_id);
    if (!ac || !tc || !ac->alive || !tc->alive) return out;

    const WarGoalType gt = static_cast<WarGoalType>(std::clamp(goal_type, 0, 4));
    struct Cand { const RegionData *r; float d2; bool is_own_core; };
    std::vector<Cand> cands;
    for (const RegionData *rp : regions_dense) {
        if (rp->owner_id != target_id) continue;
        if (gt == WarGoalType::LIBERATE_CORES) {
            const bool foreign_core = (rp->core_owner_id > 0 && rp->core_owner_id != target_id);
            if (!foreign_core) continue;
            const bool own_or_ally = (rp->core_owner_id == actor_id || are_allies(actor_id, rp->core_owner_id));
            cands.push_back({rp, wrap_dist_sq(ac->cap_x, ac->cap_y, rp->cx, rp->cy), own_or_ally});
        } else {
            cands.push_back({rp, wrap_dist_sq(ac->cap_x, ac->cap_y, rp->cx, rp->cy), rp->core_owner_id == actor_id});
        }
    }
    std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) {
        if (a.is_own_core != b.is_own_core) return a.is_own_core > b.is_own_core;
        return a.d2 < b.d2;
    });
    for (const Cand &c : cands) {
        const RegionData &r = *c.r;
        Dictionary d;
        d["id"] = r.id;
        d["name"] = String::utf8(r.name.c_str());
        d["city"] = String::utf8(r.city_name.c_str());
        d["owner_id"] = r.owner_id;
        d["core_owner_id"] = r.core_owner_id;
        d["core_owner_name"] = countries.count(r.core_owner_id) ? String::utf8(countries.at(r.core_owner_id).name.c_str()) : String("");
        d["is_capital"] = r.is_capital;
        d["population"] = r.population;
        d["x"] = r.cx;
        d["y"] = r.cy;
        out.append(d);
    }
    return out;
}

Dictionary PixelWarSim::validate_war_goal(int32_t actor_id, int32_t target_id, int32_t goal_type,
                                          const PackedInt32Array &target_region_ids, int32_t beneficiary_id) const {
    Dictionary out;
    out["valid"] = false;
    out["code"] = String("invalid");
    out["message"] = String("");

    auto fail = [&](const char *code, const std::string &msg) -> Dictionary {
        out["code"] = String(code);
        out["message"] = String::utf8(msg.c_str());
        return out;
    };

    if (goal_type < 0 || goal_type > 4) {
        return fail("invalid_goal_type", "Указан неизвестный тип цели войны.");
    }
    if (actor_id == target_id) {
        return fail("same_country", "Нельзя объявить войну собственному государству.");
    }
    const CountryData *ac = get_country_ptr(actor_id);
    const CountryData *tc = get_country_ptr(target_id);
    if (!ac || !tc || !ac->alive || !tc->alive) {
        return fail("invalid_country", "Целевое государство не существует или уже ликвидировано.");
    }
    if (are_at_war(actor_id, target_id)) {
        return fail("already_at_war", "Война с государством " + tc->name + " уже ведётся.");
    }
    if (tc->overlord_id == actor_id || ac->overlord_id == target_id) {
        return fail("is_subject", "Нельзя объявить войну своей колонии или собственному сюзерену.");
    }
    if (are_allies(actor_id, target_id)) {
        return fail("same_alliance", "Нельзя объявить войну союзнику по военному блоку.");
    }
    if (!(sandbox.enabled && sandbox.disable_diplo_cooldowns)) {
        const uint64_t pk = pack_country_pair(actor_id, target_id);
        auto trit = truce_until_tick.find(pk);
        if (trit != truce_until_tick.end() && sim_tick < trit->second) {
            int64_t days_rem = std::max<int64_t>(1, static_cast<int64_t>((trit->second - sim_tick + 11ULL) / 12ULL));
            return fail("truce_active", "Действует перемирие с " + tc->name + " (осталось " + std::to_string(days_rem) + " дн.).");
        }
    }

    const WarGoalType gt = static_cast<WarGoalType>(goal_type);
    if (gt == WarGoalType::PUPPET) {
        if (ac->overlord_id == target_id) {
            return fail("puppet_overlord", "Нельзя сделать вассалом собственного сюзерена.");
        }
        if (tc->overlord_id == actor_id) {
            return fail("already_puppet", tc->name + " уже является вашим вассалом.");
        }
    }

    std::vector<int32_t> clean_rids;
    if (gt == WarGoalType::CONQUER_REGION || gt == WarGoalType::LIBERATE_CORES) {
        if (target_region_ids.is_empty()) {
            return fail("missing_target_region",
                        gt == WarGoalType::CONQUER_REGION
                            ? "Выберите хотя бы один целевой регион противника."
                            : "Выберите хотя бы один оккупированный/национальный регион для освобождения.");
        }
        if (target_region_ids.size() > 8) {
            return fail("too_many_regions", "В одной цели войны можно указать не более 8 регионов.");
        }
        std::unordered_set<int32_t> seen;
        for (int64_t i = 0; i < target_region_ids.size(); ++i) {
            const int32_t rid = target_region_ids[i];
            if (seen.count(rid)) continue;
            seen.insert(rid);
            const RegionData *rp = get_region_ptr(rid);
            if (!rp) {
                return fail("region_not_found", "Указанный регион (ID " + std::to_string(rid) + ") не найден на карте.");
            }
            if (rp->owner_id != target_id) {
                return fail("region_not_owned_by_target",
                            "Регион «" + rp->name + "» не принадлежит государству " + tc->name + ".");
            }
            if (gt == WarGoalType::LIBERATE_CORES) {
                if (rp->core_owner_id <= 0 || rp->core_owner_id == target_id) {
                    return fail("region_not_foreign_core",
                                "Регион «" + rp->name + "» является исконной территорией " + tc->name +
                                " — для него выберите цель «Завоевание региона».");
                }
            }
            clean_rids.push_back(rid);
        }
    }

    int32_t eff_ben = (beneficiary_id > 0) ? beneficiary_id : actor_id;
    if (gt == WarGoalType::LIBERATE_CORES && !clean_rids.empty() && beneficiary_id <= 0) {
        const RegionData *r0 = get_region_ptr(clean_rids[0]);
        if (r0 && r0->core_owner_id > 0 && r0->core_owner_id != target_id) {
            const CountryData *bc = get_country_ptr(r0->core_owner_id);
            if (bc && bc->alive && !are_at_war(actor_id, bc->id)) {
                eff_ben = bc->id;
            }
        }
    }
    if (eff_ben == target_id || !get_country_ptr(eff_ben) || !get_country_ptr(eff_ben)->alive) {
        eff_ben = actor_id;
    }

    out["valid"] = true;
    out["code"] = String("ok");
    out["required_warscore"] = default_required_warscore(gt, clean_rids.size());
    out["beneficiary_id"] = eff_ben;
    out["goal_key"] = String(war_goal_type_key_fn(gt));
    out["goal_ru"] = String::utf8(war_goal_type_ru_fn(gt));
    return out;
}

Dictionary PixelWarSim::cmd_declare_war_with_goal(int32_t actor_id, int32_t target_id, int32_t goal_type,
                                                  const PackedInt32Array &target_region_ids, int32_t beneficiary_id) {
    Dictionary val = validate_war_goal(actor_id, target_id, goal_type, target_region_ids, beneficiary_id);
    Dictionary out;
    out["ok"] = false;
    out["code"] = val.get("code", String("invalid"));
    out["message"] = val.get("message", String(""));
    out["war_id"] = 0;
    if (!static_cast<bool>(val.get("valid", false))) {
        last_diplo_error_msg = out["message"];
        return out;
    }

    const WarGoalType gt = static_cast<WarGoalType>(goal_type);
    const std::string gkey = war_goal_type_key_fn(gt);
    declare_war_internal(actor_id, target_id, true, gkey);

    WarRecord *wr = find_war_between(actor_id, target_id);
    if (!wr) {
        out["code"] = String("war_failed");
        out["message"] = String::utf8("Не удалось инициировать войну.");
        last_diplo_error_msg = out["message"];
        return out;
    }

    WarGoalData &g = wr->goal_data;
    g.type = gt;
    g.status = WarGoalStatus::ACTIVE;
    g.attacker_id = actor_id;
    g.defender_id = target_id;
    g.beneficiary_id = static_cast<int32_t>(val.get("beneficiary_id", actor_id));
    g.target_region_ids.clear();
    if (gt == WarGoalType::CONQUER_REGION || gt == WarGoalType::LIBERATE_CORES) {
        std::unordered_set<int32_t> seen;
        for (int64_t i = 0; i < target_region_ids.size(); ++i) {
            const int32_t rid = target_region_ids[i];
            if (seen.insert(rid).second) g.target_region_ids.push_back(rid);
        }
    }
    g.required_warscore = static_cast<int32_t>(val.get("required_warscore", default_required_warscore(gt, g.target_region_ids.size())));
    g.war_goal_progress = 0.0f;
    g.goal_held_by_attacker = check_war_goal_held_by_attacker(g);
    wr->war_goal = gkey;

    if (CountryData *ac = get_country_ptr(actor_id)) {
        ac->war_goals[target_id] = gkey;
    }

    const CountryData *tc = get_country_ptr(target_id);
    const std::string short_goal = format_war_goal_short_ru(g);
    out["ok"] = true;
    out["code"] = String("ok");
    out["war_id"] = wr->id;
    out["goal_ru"] = String::utf8(short_goal.c_str());
    out["message"] = String::utf8(("Объявлена война " + (tc ? tc->name : std::string("")) + " — Цель: " + short_goal).c_str());
    last_diplo_error_msg = out["message"];
    return out;
}

Dictionary PixelWarSim::get_war_goal_info(int32_t war_id) const {
    Dictionary d;
    auto it = active_wars.find(war_id);
    if (it == active_wars.end()) {
        d["valid"] = false;
        return d;
    }
    const WarRecord &wr = it->second;
    const WarGoalData &g = wr.goal_data;
    d["valid"] = true;
    d["war_id"] = wr.id;
    d["type"] = static_cast<int32_t>(g.type);
    d["type_key"] = String(war_goal_type_key_fn(g.type));
    d["type_ru"] = String::utf8(war_goal_type_ru_fn(g.type));
    d["short_ru"] = String::utf8(format_war_goal_short_ru(g).c_str());
    d["status"] = static_cast<int32_t>(g.status);
    d["status_key"] = String(war_goal_status_key_fn(g.status));
    d["status_ru"] = String::utf8(war_goal_status_ru_fn(g.status));
    d["attacker_id"] = g.attacker_id;
    d["defender_id"] = g.defender_id;
    d["beneficiary_id"] = g.beneficiary_id;
    d["war_goal_progress"] = std::round(g.war_goal_progress * 10.0f) / 10.0f;
    d["required_warscore"] = g.required_warscore;
    d["goal_held_by_attacker"] = g.goal_held_by_attacker;
    d["effective_warscore"] = std::round(compute_effective_warscore_against(g.attacker_id, g.defender_id));

    PackedInt32Array rids;
    Array rnames;
    for (int32_t rid : g.target_region_ids) {
        rids.append(rid);
        if (const RegionData *rp = get_region_ptr(rid)) {
            rnames.append(String::utf8((rp->name.empty() ? rp->city_name : rp->name).c_str()));
        }
    }
    d["target_region_ids"] = rids;
    d["target_region_names"] = rnames;
    return d;
}

Array PixelWarSim::get_active_reparations_snapshot(int32_t country_id) const {
    Array out;
    for (const ActiveReparationPact &rp : active_reparations) {
        if (country_id > 0 && rp.payer_id != country_id && rp.receiver_id != country_id) continue;
        Dictionary d;
        d["id"] = rp.id;
        d["payer_id"] = rp.payer_id;
        d["receiver_id"] = rp.receiver_id;
        d["payer_name"] = countries.count(rp.payer_id) ? String::utf8(countries.at(rp.payer_id).name.c_str()) : String("");
        d["receiver_name"] = countries.count(rp.receiver_id) ? String::utf8(countries.at(rp.receiver_id).name.c_str()) : String("");
        d["monthly_cents"] = rp.monthly_cents;
        d["monthly_money"] = static_cast<double>(rp.monthly_cents) / 100.0;
        d["months_left"] = rp.months_left;
        d["next_pay_day"] = rp.next_pay_day;
        out.append(d);
    }
    return out;
}

} // namespace godot
