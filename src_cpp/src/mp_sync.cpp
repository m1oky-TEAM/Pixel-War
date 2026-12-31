#include "world_sim.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace godot {

namespace {

static constexpr int32_t PW_NET_PROTOCOL_VERSION = 17;
static constexpr uint32_t PWSN_MAGIC = 0x4E535750u; // "PWSN" (RLE + ZSTD compact network snapshot)
static constexpr uint32_t PWSN_VERSION = 1u;
static constexpr uint8_t RSUB_CELLS = 1;
static constexpr uint8_t RSUB_REGIONS = 2;
static constexpr uint8_t RSUB_UNIT_LIFECYCLE = 3;
static constexpr uint8_t RSUB_COUNTRIES_AND_QUEUES = 4;
static constexpr uint8_t RSUB_GEO_ECONOMY = 5;
static constexpr uint8_t RSUB_GEO_COUNTRIES = 6;
static constexpr uint8_t RSUB_GEO_TABLES = 7;
static constexpr uint8_t RSUB_GEO_MARKET = 8;
static constexpr uint8_t RSUB_DIPLO_LEDGER_APPEND = 9;
static constexpr uint8_t USUB_UNIT_SLICE = 10;
static constexpr uint8_t USUB_UNIT_SLICE_V2 = 11;
static constexpr uint8_t RSUB_CHUNKED = 12;
static constexpr uint8_t RSUB_WARS_AND_ALLIANCES = 13;
static constexpr uint8_t RSUB_NUKE_EVENTS = 14;
static constexpr uint8_t RSUB_SANDBOX = 15;
static constexpr uint8_t RSUB_TERRITORY_OPS = 16;
static constexpr uint8_t RSUB_WEATHER = 17;

inline bool mp_point_in_polygon(float px, float py, const std::vector<float> &vx, const std::vector<float> &vy) {
    const size_t n = vx.size();
    if (n < 3 || vy.size() != n) return false;
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        if ((vy[i] > py) != (vy[j] > py)) {
            float dy = vy[j] - vy[i];
            float x_int = vx[i] + (vx[j] - vx[i]) * (py - vy[i]) / dy;
            if (px < x_int) inside = !inside;
        }
    }
    return inside;
}

inline void write_varint_u32(std::vector<uint8_t> &buf, uint32_t v) {
    while (v >= 0x80u) {
        buf.push_back(static_cast<uint8_t>((v & 0x7Fu) | 0x80u));
        v >>= 7;
    }
    buf.push_back(static_cast<uint8_t>(v));
}

struct BakedStaticGeoCache {
    std::mutex mtx;
    std::string reg_path;
    std::string ter_path;
    int32_t w = 0;
    int32_t h = 0;
    std::vector<uint16_t> region_raw;
    std::vector<uint8_t> terrain_alpha;
};

BakedStaticGeoCache &get_static_geo_cache() {
    static BakedStaticGeoCache cache;
    return cache;
}

inline uint64_t sync_now_msec() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

inline int16_t quant_vel(float v) {
    float scaled = std::clamp(v * 50.0f, -32760.0f, 32760.0f);
    return static_cast<int16_t>(std::lround(scaled));
}

inline float dequant_vel(int16_t q) {
    return static_cast<float>(q) * 0.02f;
}

inline uint8_t angle_diff_u8(uint8_t a, uint8_t b) {
    uint8_t d = static_cast<uint8_t>(a - b);
    return (d > 128u) ? static_cast<uint8_t>(256u - d) : d;
}

inline uint64_t fnv_mix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

inline uint64_t hash_str_fnv(uint64_t h, const std::string &s) {
    h = fnv_mix(h, static_cast<uint64_t>(s.size()));
    for (unsigned char c : s) {
        h = fnv_mix(h, static_cast<uint64_t>(c));
    }
    return h;
}

struct MpBinW {
    std::vector<uint8_t> buf;
    template <typename T>
    void pod(const T &v) {
        const uint8_t *p = reinterpret_cast<const uint8_t *>(&v);
        buf.insert(buf.end(), p, p + sizeof(T));
    }
    void str(const std::string &s) {
        uint16_t n = static_cast<uint16_t>(std::min<size_t>(s.size(), 65000));
        pod(n);
        if (n > 0) buf.insert(buf.end(), s.begin(), s.begin() + n);
    }
    void i32_vec(const std::vector<int32_t> &v) {
        uint16_t n = static_cast<uint16_t>(std::min<size_t>(v.size(), 4096));
        pod(n);
        for (uint16_t i = 0; i < n; ++i) pod(v[i]);
    }
    void str_vec(const std::vector<std::string> &v) {
        uint16_t n = static_cast<uint16_t>(std::min<size_t>(v.size(), 1024));
        pod(n);
        for (uint16_t i = 0; i < n; ++i) str(v[i]);
    }
    void f32_vec(const std::vector<float> &v) {
        uint16_t n = static_cast<uint16_t>(std::min<size_t>(v.size(), 2048));
        pod(n);
        for (uint16_t i = 0; i < n; ++i) pod(v[i]);
    }
};

struct MpBinR {
    const uint8_t *data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    bool ok = true;

    template <typename T>
    T pod() {
        T v{};
        if (!ok || pos + sizeof(T) > size) {
            ok = false;
            return v;
        }
        std::memcpy(&v, data + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    std::string str() {
        uint16_t n = pod<uint16_t>();
        if (!ok || pos + n > size) {
            ok = false;
            return {};
        }
        std::string s(reinterpret_cast<const char *>(data + pos), n);
        pos += n;
        return s;
    }
    std::vector<int32_t> i32_vec() {
        uint16_t n = pod<uint16_t>();
        if (!ok || n > 4096 || pos + static_cast<size_t>(n) * sizeof(int32_t) > size) {
            ok = false;
            return {};
        }
        std::vector<int32_t> out(n);
        for (uint16_t i = 0; i < n; ++i) out[i] = pod<int32_t>();
        return out;
    }
    std::vector<std::string> str_vec() {
        uint16_t n = pod<uint16_t>();
        if (!ok || n > 1024) {
            ok = false;
            return {};
        }
        std::vector<std::string> out;
        out.reserve(n);
        for (uint16_t i = 0; i < n && ok; ++i) out.push_back(str());
        return out;
    }
    std::vector<float> f32_vec() {
        uint16_t n = pod<uint16_t>();
        if (!ok || n > 2048 || pos + static_cast<size_t>(n) * sizeof(float) > size) {
            ok = false;
            return {};
        }
        std::vector<float> out(n);
        for (uint16_t i = 0; i < n; ++i) out[i] = pod<float>();
        return out;
    }
    uint32_t varint_u32() {
        uint32_t res = 0;
        uint32_t shift = 0;
        for (int i = 0; i < 5; ++i) {
            uint8_t b = pod<uint8_t>();
            if (!ok) return 0;
            res |= static_cast<uint32_t>(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0u) return res;
            shift += 7;
        }
        ok = false;
        return 0;
    }
};

inline void write_rle_u16(MpBinW &w, const std::vector<uint16_t> &arr) {
    const size_t n = arr.size();
    size_t i = 0;
    while (i < n) {
        const uint16_t val = arr[i];
        size_t j = i + 1;
        while (j < n && arr[j] == val) ++j;
        w.pod(val);
        write_varint_u32(w.buf, static_cast<uint32_t>(j - i));
        i = j;
    }
}

inline void write_rle_u8(MpBinW &w, const std::vector<uint8_t> &arr) {
    const size_t n = arr.size();
    size_t i = 0;
    while (i < n) {
        const uint8_t val = arr[i];
        size_t j = i + 1;
        while (j < n && arr[j] == val) ++j;
        w.pod(val);
        write_varint_u32(w.buf, static_cast<uint32_t>(j - i));
        i = j;
    }
}

inline bool read_rle_u16(MpBinR &r, std::vector<uint16_t> &out, size_t total) {
    out.resize(total);
    size_t pos = 0;
    while (pos < total && r.ok) {
        uint16_t val = r.pod<uint16_t>();
        uint32_t len = r.varint_u32();
        if (!r.ok || len == 0u || static_cast<size_t>(len) > total - pos) {
            r.ok = false;
            return false;
        }
        std::fill_n(out.data() + pos, static_cast<size_t>(len), val);
        pos += static_cast<size_t>(len);
    }
    if (pos != total) {
        r.ok = false;
        return false;
    }
    return r.ok;
}

inline bool read_rle_u8(MpBinR &r, std::vector<uint8_t> &out, size_t total) {
    out.resize(total);
    size_t pos = 0;
    while (pos < total && r.ok) {
        uint8_t val = r.pod<uint8_t>();
        uint32_t len = r.varint_u32();
        if (!r.ok || len == 0u || static_cast<size_t>(len) > total - pos) {
            r.ok = false;
            return false;
        }
        std::memset(out.data() + pos, val, static_cast<size_t>(len));
        pos += static_cast<size_t>(len);
    }
    if (pos != total) {
        r.ok = false;
        return false;
    }
    return r.ok;
}

PackedByteArray mp_zstd_pack(const uint8_t *raw_ptr, size_t raw_size) {
    if (!raw_ptr || raw_size == 0) return PackedByteArray();
    // Skip ZSTD compressor overhead on tiny payloads (<= 220 B): saves ~150+ ZSTD calls/sec on host!
    if (raw_size <= 220u) {
        PackedByteArray out;
        out.resize(static_cast<int64_t>(1 + raw_size));
        out.ptrw()[0] = 0u; // flag 0 = raw
        std::memcpy(out.ptrw() + 1, raw_ptr, raw_size);
        return out;
    }
    PackedByteArray raw;
    raw.resize(static_cast<int64_t>(raw_size));
    std::memcpy(raw.ptrw(), raw_ptr, raw_size);
    PackedByteArray comp = raw.compress(FileAccess::COMPRESSION_ZSTD);
    // Use raw uncompressed framing if ZSTD did not shrink payloads (saves CPU + bytes!)
    if (comp.size() + 5 >= raw.size() + 1) {
        PackedByteArray out;
        out.resize(1 + raw.size());
        out.ptrw()[0] = 0u; // flag 0 = raw
        std::memcpy(out.ptrw() + 1, raw.ptr(), raw_size);
        return out;
    }
    PackedByteArray out;
    out.resize(5 + comp.size());
    out.ptrw()[0] = 1u; // flag 1 = ZSTD
    uint32_t orig_sz = static_cast<uint32_t>(raw_size);
    std::memcpy(out.ptrw() + 1, &orig_sz, 4);
    if (comp.size() > 0) std::memcpy(out.ptrw() + 5, comp.ptr(), static_cast<size_t>(comp.size()));
    return out;
}

PackedByteArray mp_zstd_unpack(const PackedByteArray &framed) {
    if (framed.size() < 2) return PackedByteArray();
    uint8_t mode = framed.ptr()[0];
    if (mode == 0u) {
        return framed.slice(1);
    }
    if (mode != 1u || framed.size() <= 5) return PackedByteArray();
    uint32_t orig_sz = 0;
    std::memcpy(&orig_sz, framed.ptr() + 1, 4);
    if (orig_sz == 0 || orig_sz > (32u * 1024u * 1024u)) return PackedByteArray();
    PackedByteArray body = framed.slice(5);
    return body.decompress(static_cast<int64_t>(orig_sz), FileAccess::COMPRESSION_ZSTD);
}

inline uint16_t quant_coord(float v, int32_t max_dim) {
    if (max_dim <= 0) return 0;
    float norm = std::clamp(v / static_cast<float>(max_dim), 0.0f, 1.0f);
    return static_cast<uint16_t>(std::lround(norm * 65535.0f));
}

inline float dequant_coord(uint16_t q, int32_t max_dim) {
    return (static_cast<float>(q) / 65535.0f) * static_cast<float>(max_dim);
}

inline uint16_t quant_hp(float hp) {
    return static_cast<uint16_t>(std::clamp<int32_t>(static_cast<int32_t>(std::lround(hp * 10.0f)), 0, 65535));
}

inline float dequant_hp(uint16_t q) {
    return static_cast<float>(q) * 0.1f;
}

inline uint8_t quant_angle(float ang) {
    constexpr float kTwoPi = 6.28318530718f;
    float a = std::fmod(ang, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return static_cast<uint8_t>(std::clamp<int>(static_cast<int>(std::lround((a / kTwoPi) * 255.0f)), 0, 255));
}

inline float dequant_angle(uint8_t q) {
    constexpr float kTwoPi = 6.28318530718f;
    return (static_cast<float>(q) / 255.0f) * kTwoPi;
}

} // namespace

// ============================================================================
// VERSIONING, BUILD HASH & MAP CHECKSUM
// ============================================================================

int32_t PixelWarSim::get_protocol_version() const {
    return PW_NET_PROTOCOL_VERSION;
}

void PixelWarSim::set_debug_build_hash_override(const String &override_hash) {
    debug_build_hash_override = override_hash.utf8().get_data();
}

String PixelWarSim::get_core_build_hash() const {
    if (!debug_build_hash_override.empty()) {
        return String::utf8(debug_build_hash_override.c_str());
    }
    static std::string cached_hash;
    if (cached_hash.empty()) {
        uint64_t h = 14695981039346656037ULL;
        h = fnv_mix(h, static_cast<uint64_t>(PW_NET_PROTOCOL_VERSION));
        h = fnv_mix(h, static_cast<uint64_t>(13u)); // PWSV_VERSION = 13
        h = fnv_mix(h, static_cast<uint64_t>(COMMODITY_COUNT));
        h = fnv_mix(h, static_cast<uint64_t>(sizeof(CountryEcoProfile)));
        h = fnv_mix(h, static_cast<uint64_t>(sizeof(RelationModifier)));
        h = fnv_mix(h, static_cast<uint64_t>(get_commodity_catalog().size()));
        // Hash immutable rules JSON files once (skip '\r' so LF/CRLF checkouts on Windows/Linux ALWAYS match!)
        static const char *kRulesFiles[] = {"res://data/units.json", "res://data/technologies.json"};
        for (const char *path : kRulesFiles) {
            if (FileAccess::file_exists(path)) {
                Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
                if (f.is_valid()) {
                    PackedByteArray b = f->get_buffer(f->get_length());
                    const uint8_t *p = b.ptr();
                    uint64_t norm_len = 0;
                    for (int64_t i = 0; i < b.size(); ++i) {
                        if (p[i] == '\r') continue;
                        if ((norm_len & 7ULL) == 0ULL) {
                            h = fnv_mix(h, static_cast<uint64_t>(p[i]));
                        }
                        norm_len++;
                    }
                    h = fnv_mix(h, norm_len);
                }
            }
        }
        char buf[32];
        std::snprintf(buf, sizeof(buf), "PW%d-%016llX", PW_NET_PROTOCOL_VERSION, static_cast<unsigned long long>(h));
        cached_hash = buf;
    }
    return String::utf8(cached_hash.c_str());
}

void PixelWarSim::recompute_map_checksum() {
    uint64_t h = 14695981039346656037ULL;
    h = fnv_mix(h, static_cast<uint64_t>(grid_w));
    h = fnv_mix(h, static_cast<uint64_t>(grid_h));
    const size_t n = std::min(cell_region.size(), cell_terrain.size());
    // Deterministic stride-4 checksum over immutable base geometry (regions + terrain): ~1.5 ms for 3840x1920
    for (size_t i = 0; i < n; i += 4) {
        uint64_t v = static_cast<uint64_t>(cell_region[i]) | (static_cast<uint64_t>(cell_terrain[i]) << 16);
        h = fnv_mix(h, v);
    }
    cached_map_checksum = h;
}

int64_t PixelWarSim::get_map_checksum() const {
    return static_cast<int64_t>(cached_map_checksum);
}

int64_t PixelWarSim::compute_baked_map_checksum(const String &regions_png_path, const String &terrain_png_path) const {
    if (regions_png_path.is_empty() || terrain_png_path.is_empty()) return 0;
    const std::string rp_str = regions_png_path.utf8().get_data();
    const std::string tp_str = terrain_png_path.utf8().get_data();
    auto &cache = get_static_geo_cache();
    std::lock_guard<std::mutex> lk(cache.mtx);

    if (!(cache.w > 0 && cache.h > 0 && cache.reg_path == rp_str && cache.ter_path == tp_str &&
          cache.region_raw.size() == static_cast<size_t>(cache.w) * static_cast<size_t>(cache.h) &&
          cache.terrain_alpha.size() == cache.region_raw.size())) {
        auto load_png = [](const String &path) -> Ref<Image> {
            if (FileAccess::file_exists(path)) {
                Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
                if (f.is_valid()) {
                    PackedByteArray buf = f->get_buffer(f->get_length());
                    Ref<Image> img;
                    img.instantiate();
                    if (img->load_png_from_buffer(buf) == OK) return img;
                }
            }
            ResourceLoader *rl = ResourceLoader::get_singleton();
            if (rl && rl->exists(path)) {
                Ref<Texture2D> tex = rl->load(path);
                if (tex.is_valid()) {
                    Ref<Image> img = tex->get_image();
                    if (img.is_valid()) {
                        if (img->is_compressed()) img->decompress();
                        return img;
                    }
                }
            }
            return Ref<Image>();
        };
        Ref<Image> reg_img = load_png(regions_png_path);
        Ref<Image> ter_img = load_png(terrain_png_path);
        if (!reg_img.is_valid() || !ter_img.is_valid()) return 0;
        const int32_t w = reg_img->get_width();
        const int32_t h_dim = reg_img->get_height();
        if (w <= 0 || h_dim <= 0 || w != ter_img->get_width() || h_dim != ter_img->get_height()) return 0;
        reg_img->convert(Image::FORMAT_RGBA8);
        ter_img->convert(Image::FORMAT_RGBA8);
        PackedByteArray rb = reg_img->get_data();
        PackedByteArray tb = ter_img->get_data();
        const uint8_t *rp = rb.ptr();
        const uint8_t *tp = tb.ptr();
        const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h_dim);
        cache.region_raw.resize(total);
        cache.terrain_alpha.resize(total);
        for (size_t i = 0; i < total; ++i) {
            const size_t o = i * 4;
            cache.region_raw[i] = static_cast<uint16_t>(rp[o]) | (static_cast<uint16_t>(rp[o + 1]) << 8);
            cache.terrain_alpha[i] = tp[o + 3];
        }
        cache.reg_path = rp_str;
        cache.ter_path = tp_str;
        cache.w = w;
        cache.h = h_dim;
    }

    const size_t total = cache.region_raw.size();
    uint64_t h = 14695981039346656037ULL;
    h = fnv_mix(h, static_cast<uint64_t>(cache.w));
    h = fnv_mix(h, static_cast<uint64_t>(cache.h));
    for (size_t i = 0; i < total; i += 4) {
        uint16_t rid = cache.region_raw[i];
        uint8_t ter = cache.terrain_alpha[i];
        if (rid == 0) ter = 0;
        else if (ter == 0 || ter > 7) ter = 1;
        uint64_t v = static_cast<uint64_t>(rid) | (static_cast<uint64_t>(ter) << 16);
        h = fnv_mix(h, v);
    }
    return static_cast<int64_t>(h);
}

// ============================================================================
// 5-SUBSYSTEM DETERMINISTIC STATE HASH (MAP / UNITS / ECO / DIPLO / RNG)
// ============================================================================

Dictionary PixelWarSim::compute_subsystem_hashes() const {
    // 1. MAP HASH (order-independent over regions + strided cell_owner & cell_fallout_lvl)
    uint64_t map_sum = 0, map_xor = 0;
    if (!regions_dense.empty()) {
        for (const RegionData *rp : regions_dense) {
            const RegionData &r = *rp;
            uint64_t rh = 14695981039346656037ULL;
            rh = fnv_mix(rh, static_cast<uint64_t>(r.id));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.owner_id));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.civ_factories));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.mil_factories));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.dockyards));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.bunkers));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.aa_batteries));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.nuclear_silos));
            uint64_t m = splitmix64(rh);
            map_sum += m;
            map_xor ^= m;
        }
    } else {
        for (const auto &rkv : regions) {
            const RegionData &r = rkv.second;
            uint64_t rh = 14695981039346656037ULL;
            rh = fnv_mix(rh, static_cast<uint64_t>(r.id));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.owner_id));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.civ_factories));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.mil_factories));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.dockyards));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.bunkers));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.aa_batteries));
            rh = fnv_mix(rh, static_cast<uint64_t>(r.nuclear_silos));
            uint64_t m = splitmix64(rh);
            map_sum += m;
            map_xor ^= m;
        }
    }
    uint64_t map_h = 14695981039346656037ULL;
    map_h = fnv_mix(map_h, static_cast<uint64_t>(grid_w));
    map_h = fnv_mix(map_h, static_cast<uint64_t>(grid_h));
    map_h = fnv_mix(map_h, map_sum);
    map_h = fnv_mix(map_h, map_xor);
    const size_t csz = cell_owner.size();
    const uint16_t *own_p = cell_owner.data();
    const uint8_t *fl_p = (cell_fallout_lvl.size() >= csz) ? cell_fallout_lvl.data() : nullptr;
    if (fl_p && !active_fallout.empty()) {
        for (size_t i = 0; i < csz; i += 64) {
            uint64_t cv = static_cast<uint64_t>(own_p[i]) | (static_cast<uint64_t>(fl_p[i]) << 16);
            map_h = fnv_mix(map_h, cv);
        }
    } else if (fl_p) {
        for (size_t i = 0; i < csz; i += 64) {
            map_h = fnv_mix(map_h, static_cast<uint64_t>(own_p[i]));
        }
    } else {
        const size_t fl_sz = cell_fallout_lvl.size();
        for (size_t i = 0; i < csz; i += 64) {
            uint64_t cv = static_cast<uint64_t>(own_p[i]);
            if (i < fl_sz) cv |= (static_cast<uint64_t>(cell_fallout_lvl[i]) << 16);
            map_h = fnv_mix(map_h, cv);
        }
    }

    // WeatherGrid deterministic hash (mixed into map_h and exposed separately!)
    uint64_t weather_h = 14695981039346656037ULL;
    weather_h = fnv_mix(weather_h, static_cast<uint64_t>(weather_step_seq));
    weather_h = fnv_mix(weather_h, weather_rng_state);
    for (int32_t i = 0; i < WEATHER_CELLS; ++i) {
        const WeatherCell &wc = weather_cells[static_cast<size_t>(i)];
        uint64_t packed = 0ULL;
        static_assert(sizeof(WeatherCell) == sizeof(uint64_t), "WeatherCell must be 8 bytes");
        std::memcpy(&packed, &wc, sizeof(uint64_t));
        weather_h = fnv_mix(weather_h, packed);
    }
    map_h = fnv_mix(map_h, weather_h);

    // 2. UNITS HASH (order-independent over authoritative reliable unit roster/state)
    uint64_t u_sum = 0, u_xor = 0;
    for (const UnitData &u : units.dense()) {
        uint64_t uh = 14695981039346656037ULL;
        uh = fnv_mix(uh, u.id);
        uh = fnv_mix(uh, static_cast<uint64_t>(u.country_id));
        uh = fnv_mix(uh, static_cast<uint64_t>(u.cached_type_code));
        uh = fnv_mix(uh, static_cast<uint64_t>(u.domain));
        uh = fnv_mix(uh, static_cast<uint64_t>(u.personnel_count));
        uh = fnv_mix(uh, static_cast<uint64_t>(u.garrison_base_id));
        uh = fnv_mix(uh, u.embarked_ship_id);
        uh = fnv_mix(uh, static_cast<uint64_t>(u.expeditionary_owner_id));
        uh = fnv_mix(uh, static_cast<uint64_t>(u.expeditionary_host_id));
        uh = fnv_mix(uh, static_cast<uint64_t>(u.expeditionary_mode));
        uint64_t m = splitmix64(uh);
        u_sum += m;
        u_xor ^= m;
    }
    uint64_t units_h = 14695981039346656037ULL;
    units_h = fnv_mix(units_h, static_cast<uint64_t>(units.size()));
    units_h = fnv_mix(units_h, u_sum);
    units_h = fnv_mix(units_h, u_xor);

    // 3. ECONOMY HASH (strict int64 geo-economy ledger)
    uint64_t eco_h = 14695981039346656037ULL;
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(total_sim_days));
    for (const CountryEcoProfile &e : country_eco) {
        if (!e.active) continue;
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.country_id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.treasury_cents));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.domestic_credit_pool_cents));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.domestic_debt_cents));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.credit_rating));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.financial_trust));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.global_trust));
        for (uint16_t k : get_strategic_core_commodity_ids()) {
            eco_h = fnv_mix(eco_h, static_cast<uint64_t>(e.stock[k]));
        }
    }
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(trade_contracts.size()));
    for (const auto &tc : trade_contracts) {
        if (!tc.active) continue;
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(tc.id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(tc.total_delivered_qty));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(tc.total_paid_cents));
    }
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(loan_contracts.size()));
    for (const auto &ln : loan_contracts) {
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(ln.id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(ln.remaining_principal_cents));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(ln.status));
    }
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(frozen_assets.size()));
    for (const auto &fa : frozen_assets) {
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(fa.id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(fa.principal_amount));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(fa.status));
    }
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(economic_funds.size()));
    for (const auto &fn : economic_funds) {
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(fn.id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(fn.cash_cents));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(fn.gold_qty));
    }
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(transfer_offers.size()));
    for (const auto &tf : transfer_offers) {
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(tf.id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(tf.status));
    }
    eco_h = fnv_mix(eco_h, static_cast<uint64_t>(active_reparations.size()));
    for (const ActiveReparationPact &rp : active_reparations) {
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(rp.id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(rp.payer_id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(rp.receiver_id));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(rp.monthly_cents));
        eco_h = fnv_mix(eco_h, static_cast<uint64_t>(rp.months_left));
    }
    eco_h = fnv_mix(eco_h, compute_sandbox_hash());

    // 4. DIPLOMACY HASH (order-independent countries wars/alliances + action ledger + aid)
    uint64_t d_sum = 0, d_xor = 0;
    auto hash_one_country = [&](const CountryData &c) {
        uint64_t ch = 14695981039346656037ULL;
        ch = fnv_mix(ch, static_cast<uint64_t>(c.id));
        ch = fnv_mix(ch, c.alive ? 1ULL : 0ULL);
        ch = fnv_mix(ch, static_cast<uint64_t>(c.alliance_id));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.overlord_id));
        ch = hash_str_fnv(ch, c.name);
        ch = hash_str_fnv(ch, c.capital_name);
        ch = fnv_mix(ch, c.has_custom_flag ? 1ULL : 0ULL);
        ch = fnv_mix(ch, static_cast<uint64_t>(c.color_rgb));
        ch = hash_str_fnv(ch, c.flag_layout);
        ch = fnv_mix(ch, static_cast<uint64_t>(c.flag_c1));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.flag_c2));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.flag_c3));
        ch = hash_str_fnv(ch, c.flag_emblem);
        ch = fnv_mix(ch, static_cast<uint64_t>(c.flag_emblem_color));
        ch = fnv_mix(ch, c.flag_emblem_outline ? 1ULL : 0ULL);
        ch = fnv_mix(ch, static_cast<uint64_t>(std::lround(c.flag_emblem_scale * 100.0f)));
        ch = fnv_mix(ch, static_cast<uint64_t>(std::lround(c.flag_emblem_pos_x * 100.0f)));
        ch = fnv_mix(ch, static_cast<uint64_t>(std::lround(c.flag_emblem_pos_y * 100.0f)));
        ch = fnv_mix(ch, c.map_flag_overlay ? 1ULL : 0ULL);
        ch = fnv_mix(ch, static_cast<uint64_t>(c.attack_mode));
        ch = hash_str_fnv(ch, c.cosmetic_tag);
        uint64_t w_xor = 0;
        for (int32_t w : c.wars_with) w_xor ^= splitmix64(static_cast<uint64_t>(w));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.wars_with.size()));
        ch = fnv_mix(ch, w_xor);
        uint64_t m = splitmix64(ch);
        d_sum += m;
        d_xor ^= m;
    };
    if (!countries_dense.empty()) {
        for (const CountryData *cp : countries_dense) hash_one_country(*cp);
    } else {
        for (const auto &ckv : countries) hash_one_country(ckv.second);
    }
    uint64_t diplo_h = 14695981039346656037ULL;
    diplo_h = fnv_mix(diplo_h, d_sum);
    diplo_h = fnv_mix(diplo_h, d_xor);
    // Include authoritative unions/alliances (name, tag, flag, language, currency, leader, members)
    {
        uint64_t al_sum = 0, al_xor = 0;
        for (const auto &akv : alliances) {
            const AllianceData &al = akv.second;
            uint64_t ah = fnv_mix(14695981039346656037ULL, static_cast<uint64_t>(al.id));
            ah = hash_str_fnv(ah, al.name);
            ah = hash_str_fnv(ah, al.tag);
            ah = hash_str_fnv(ah, al.emblem);
            ah = hash_str_fnv(ah, al.color_hex);
            ah = hash_str_fnv(ah, al.flag_layout);
            ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_c1));
            ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_c2));
            ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_c3));
            ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_emblem_color));
            ah = fnv_mix(ah, al.flag_emblem_outline ? 1ULL : 0ULL);
            ah = fnv_mix(ah, static_cast<uint64_t>(std::lround(al.flag_emblem_scale * 100.0f)));
            ah = fnv_mix(ah, static_cast<uint64_t>(std::lround(al.flag_emblem_pos_x * 100.0f)));
            ah = fnv_mix(ah, static_cast<uint64_t>(std::lround(al.flag_emblem_pos_y * 100.0f)));
            ah = hash_str_fnv(ah, al.official_language);
            ah = hash_str_fnv(ah, al.currency_name);
            ah = hash_str_fnv(ah, al.currency_code);
            ah = fnv_mix(ah, static_cast<uint64_t>(al.leader_id));
            ah = fnv_mix(ah, static_cast<uint64_t>(al.members.size()));
            for (int32_t m : al.members) ah = fnv_mix(ah, static_cast<uint64_t>(m));
            uint64_t am = splitmix64(ah);
            al_sum += am;
            al_xor ^= am;
        }
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(alliances.size()));
        diplo_h = fnv_mix(diplo_h, al_sum);
        diplo_h = fnv_mix(diplo_h, al_xor);
    }
    diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(diplo_action_ledger.size()));
    for (const auto &rec : diplo_action_ledger) {
        diplo_h = fnv_mix(diplo_h, rec.seq_id);
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(rec.action_type));
    }
    diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(aid_requests.size()));
    for (const auto &ar : aid_requests) {
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(ar.id));
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(ar.status));
    }
    diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(un_resolutions.size()));
    for (const auto &ur : un_resolutions) {
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(ur.id));
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(ur.days_remaining));
    }
    diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(pending_diplo_proposals.size()));
    for (const auto &pr : pending_diplo_proposals) {
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(pr.id));
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(pr.status));
    }
    // Include active WarGoals in diplo_hash (order-independent over active_wars)
    {
        uint64_t wg_sum = 0, wg_xor = 0;
        for (const auto &wkv : active_wars) {
            const WarRecord &wr = wkv.second;
            const WarGoalData &g = wr.goal_data;
            uint64_t wh = fnv_mix(14695981039346656037ULL, static_cast<uint64_t>(wr.id));
            wh = fnv_mix(wh, static_cast<uint64_t>(g.type));
            wh = fnv_mix(wh, static_cast<uint64_t>(g.status));
            wh = fnv_mix(wh, static_cast<uint64_t>(g.attacker_id));
            wh = fnv_mix(wh, static_cast<uint64_t>(g.defender_id));
            wh = fnv_mix(wh, static_cast<uint64_t>(g.beneficiary_id));
            wh = fnv_mix(wh, static_cast<uint64_t>(std::lround(g.war_goal_progress * 10.0f)));
            wh = fnv_mix(wh, static_cast<uint64_t>(g.required_warscore));
            wh = fnv_mix(wh, g.goal_held_by_attacker ? 1ULL : 0ULL);
            wh = fnv_mix(wh, static_cast<uint64_t>(g.target_region_ids.size()));
            for (int32_t rid : g.target_region_ids) wh = fnv_mix(wh, static_cast<uint64_t>(rid));
            uint64_t wm = splitmix64(wh);
            wg_sum += wm;
            wg_xor ^= wm;
        }
        diplo_h = fnv_mix(diplo_h, static_cast<uint64_t>(active_wars.size()));
        diplo_h = fnv_mix(diplo_h, wg_sum);
        diplo_h = fnv_mix(diplo_h, wg_xor);
    }

    // 5. RNG / CLOCK HASH
    uint64_t rng_h = 14695981039346656037ULL;
    rng_h = fnv_mix(rng_h, sim_tick);
    rng_h = fnv_mix(rng_h, static_cast<uint64_t>(total_sim_days));
    rng_h = fnv_mix(rng_h, static_cast<uint64_t>(game_year));
    rng_h = fnv_mix(rng_h, static_cast<uint64_t>(game_month));
    rng_h = fnv_mix(rng_h, static_cast<uint64_t>(game_day));
    rng_h = fnv_mix(rng_h, static_cast<uint64_t>(world_hour));
    rng_h = fnv_mix(rng_h, next_unit_id);

    uint64_t total_h = 14695981039346656037ULL;
    total_h = fnv_mix(total_h, map_h);
    total_h = fnv_mix(total_h, units_h);
    total_h = fnv_mix(total_h, eco_h);
    total_h = fnv_mix(total_h, diplo_h);
    total_h = fnv_mix(total_h, rng_h);

    Dictionary d;
    d["sim_tick"] = static_cast<int64_t>(sim_tick);
    d["state_hash"] = static_cast<int64_t>(total_h);
    d["map_hash"] = static_cast<int64_t>(map_h);
    d["weather_hash"] = static_cast<int64_t>(weather_h);
    d["units_hash"] = static_cast<int64_t>(units_h);
    d["eco_hash"] = static_cast<int64_t>(eco_h);
    d["diplo_hash"] = static_cast<int64_t>(diplo_h);
    d["rng_hash"] = static_cast<int64_t>(rng_h);
    return d;
}

int64_t PixelWarSim::compute_state_hash() const {
    Dictionary d = compute_subsystem_hashes();
    return static_cast<int64_t>(d["state_hash"]);
}

// ============================================================================
// COMPACT MTU-SAFE SPLIT SYNC (CHANNEL 0 RELIABLE + CHANNEL 2 UNRELIABLE)
// ============================================================================

void PixelWarSim::reset_network_delta_trackers() {
    peer_unit_sync.clear();
    net_chunked_rx.clear();
    net_known_unit_meta.clear();
    net_last_unit_kin.clear();
    net_last_region_hash.clear();
    net_last_region_pop.clear();
    net_last_cell_sent.clear();
    net_last_country_hash.clear();
    net_last_country_diplo_hash.clear();
    net_last_country_tech_hash.clear();
    net_last_passport_hash.clear();
    net_last_eco_hash.clear();
    net_last_eco_core_stocks.clear();
    net_last_eco_core_escrow.clear();
    clear_net_dirty_cells();
    net_dirty_regions.clear();
    net_territory_ops.clear();
    net_teleported_units.clear();
    net_fire_events.clear();
    net_destroy_events.clear();
    net_nuke_detonations.clear();
    net_last_geo_tables_hash = 0;
    net_last_market_hash = 0;
    net_last_queues_hash = 0;
    net_last_human_queues_hash = 0;
    net_last_wars_alliances_hash = 0;
    net_last_bases_hash = 0;
    net_last_lassos_hash = 0;
    net_last_routes_hash = 0;
    net_last_scanned_regions_ver = UINT64_MAX;
    net_last_geo_version = geo_net_version;
    net_last_geo_day = total_sim_days;
    net_unit_rr_cursor = 0;
    net_vis_win_start_ms = sync_now_msec();
    net_vis_updates_cur = 0;
    net_vis_unique_units_cur.clear();
    net_vis_update_hz = 0.0f;
    net_smooth_err_avg_px = 0.0f;
    net_smooth_err_max_px = 0.0f;
    net_err_accum_px = 0.0;
    net_err_samples = 0;
    net_err_window_max_px = 0.0f;

    for (const auto &rkv : regions) {
        const RegionData &reg = rkv.second;
        uint64_t rh = 14695981039346656037ULL;
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.owner_id));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.core_owner_id));
        rh = fnv_mix(rh, reg.is_capital ? 1ULL : 0ULL);
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.housing_capacity));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.housing_districts));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.civ_factories));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.mil_factories));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.dockyards));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.power_plants));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.infrastructure));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.bunkers));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.aa_batteries));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.shelters));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.nuclear_silos));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.oil_wells));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.steel_mines));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.tungsten_mines));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.uranium_mines));
        rh = fnv_mix(rh, static_cast<uint64_t>(reg.farms));
        net_last_region_hash[reg.id] = rh;
        net_last_region_pop[reg.id] = reg.population;
    }

    for (const UnitData &u : units.dense()) {
        uint64_t mh = 14695981039346656037ULL;
        mh = fnv_mix(mh, static_cast<uint64_t>(u.country_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.cached_type_code));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.domain));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.personnel_count));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.garrison_base_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.heading_to_base_id));
        mh = fnv_mix(mh, u.embarked_ship_id);
        mh = fnv_mix(mh, static_cast<uint64_t>(u.air_mission));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.naval_mission));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.expeditionary_owner_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.expeditionary_host_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.expeditionary_mode));
        net_known_unit_meta[u.id] = mh;

        NetUnitKinematics k;
        k.x_q = quant_coord(u.x, grid_w);
        k.y_q = quant_coord(u.y, grid_h);
        k.tx_q = quant_coord(u.target_x, grid_w);
        k.ty_q = quant_coord(u.target_y, grid_h);
        k.hp_q = quant_hp(u.hp);
        k.supply_org = static_cast<uint8_t>((std::clamp(static_cast<int>(u.supply * 15.0f), 0, 15) << 4) |
                                            std::clamp(static_cast<int>(u.org * 0.15f), 0, 15));
        k.facing_q = quant_angle(u.facing_angle);
        k.state_flags = (u.in_combat ? 1u : 0u) | (u.encircled ? 2u : 0u);
        k.combat_weapon = static_cast<uint8_t>((u.combat_state & 0x0Fu) | ((u.weapon_type & 0x0Fu) << 4));
        net_last_unit_kin[u.id] = k;
    }

    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        uint64_t dh = 14695981039346656037ULL;
        dh = fnv_mix(dh, c.alive ? 1ULL : 0ULL);
        dh = fnv_mix(dh, static_cast<uint64_t>(c.nukes_tactical));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.nukes_strategic));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.alliance_id));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.overlord_id));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.wars_with.size()));
        for (int32_t w : c.wars_with) dh = fnv_mix(dh, static_cast<uint64_t>(w));
        net_last_country_diplo_hash[c.id] = dh;

        uint64_t th = 14695981039346656037ULL;
        th = fnv_mix(th, static_cast<uint64_t>(c.completed_techs.size()));
        for (const auto &ts : c.completed_techs) th = hash_str_fnv(th, ts);
        net_last_country_tech_hash[c.id] = th;

        uint64_t ph = 14695981039346656037ULL;
        ph = hash_str_fnv(ph, c.name);
        ph = hash_str_fnv(ph, c.capital_name);
        ph = hash_str_fnv(ph, c.leader_name);
        ph = hash_str_fnv(ph, c.government);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.color_rgb));
        ph = hash_str_fnv(ph, c.flag_layout);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_c1));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_c2));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_c3));
        ph = hash_str_fnv(ph, c.flag_emblem);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_emblem_color));
        ph = fnv_mix(ph, c.flag_emblem_outline ? 1ULL : 0ULL);
        ph = fnv_mix(ph, static_cast<uint64_t>(std::lround(c.flag_emblem_scale * 100.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(std::lround(c.flag_emblem_pos_x * 100.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(std::lround(c.flag_emblem_pos_y * 100.0f)));
        ph = fnv_mix(ph, c.map_flag_overlay ? 1ULL : 0ULL);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.attack_mode));
        ph = fnv_mix(ph, c.has_custom_flag ? 1ULL : 0ULL);
        ph = hash_str_fnv(ph, c.cosmetic_tag);
        ph = fnv_mix(ph, static_cast<uint64_t>(std::llround(c.cap_x * 10.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(std::llround(c.cap_y * 10.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.conscription_law));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.tax_law));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.starting_cells));
        net_last_passport_hash[c.id] = ph;

        uint64_t ch = dh;
        ch = fnv_mix(ch, static_cast<uint64_t>(std::llround(c.treasury * 100.0)));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.total_population));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.manpower));
        ch = fnv_mix(ch, static_cast<uint64_t>(std::llround(c.stability * 10.0)));
        ch = hash_str_fnv(ch, c.active_research_id);
        ch = fnv_mix(ch, th);
        ch = fnv_mix(ch, ph);
        net_last_country_hash[c.id] = ch;
    }

    const auto &core_ids = get_strategic_core_commodity_ids();
    const size_t n_core = std::min<size_t>(core_ids.size(), 64);
    for (const CountryEcoProfile &e : country_eco) {
        if (!e.active) continue;
        uint64_t eh = 14695981039346656037ULL;
        eh = fnv_mix(eh, static_cast<uint64_t>(e.treasury_cents));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.domestic_credit_pool_cents));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.domestic_debt_cents));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.escrow_cash_cents));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.daily_net_cents));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.tax_rate_pct));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.mil_budget_pct));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.social_budget_pct));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.infra_rd_budget_pct));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.subsidy_pct));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.inflation_bps));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.credit_rating));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.financial_trust));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.global_trust));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.default_count));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.clearing_network_id));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.customs_union_id));
        eh = fnv_mix(eh, static_cast<uint64_t>(e.pipeline_level));
        eh = fnv_mix(eh, e.auto_import_deficit ? 1ULL : 0ULL);
        std::array<int64_t, 64> st{}, es{};
        for (size_t k = 0; k < n_core; ++k) {
            uint16_t cid = core_ids[k];
            st[k] = e.stock[cid];
            es[k] = e.escrow_comm[cid];
            eh = fnv_mix(eh, static_cast<uint64_t>(st[k]));
            eh = fnv_mix(eh, static_cast<uint64_t>(es[k]));
        }
        net_last_eco_hash[e.country_id] = eh;
        net_last_eco_core_stocks[e.country_id] = st;
        net_last_eco_core_escrow[e.country_id] = es;
    }

    uint64_t mh = 14695981039346656037ULL;
    for (size_t k = 0; k < n_core; ++k) {
        mh = fnv_mix(mh, static_cast<uint64_t>(world_market.spot_price_cents[core_ids[k]]));
    }
    net_last_market_hash = mh;

    uint64_t th = 14695981039346656037ULL;
    th = fnv_mix(th, static_cast<uint64_t>(trade_offers.size()));
    th = fnv_mix(th, static_cast<uint64_t>(trade_contracts.size()));
    for (const auto &tc : trade_contracts) {
        th = fnv_mix(th, static_cast<uint64_t>(tc.id));
        th = fnv_mix(th, static_cast<uint64_t>(tc.total_delivered_qty));
        th = fnv_mix(th, static_cast<uint64_t>(tc.total_paid_cents));
        th = fnv_mix(th, tc.active ? 1ULL : 0ULL);
    }
    th = fnv_mix(th, static_cast<uint64_t>(customs_unions.size()));
    th = fnv_mix(th, static_cast<uint64_t>(loan_contracts.size()));
    for (const auto &ln : loan_contracts) {
        th = fnv_mix(th, static_cast<uint64_t>(ln.id));
        th = fnv_mix(th, static_cast<uint64_t>(ln.remaining_principal_cents));
        th = fnv_mix(th, static_cast<uint64_t>(ln.status));
    }
    th = fnv_mix(th, static_cast<uint64_t>(foreign_deposits.size()));
    th = fnv_mix(th, static_cast<uint64_t>(frozen_assets.size()));
    for (const auto &fa : frozen_assets) {
        th = fnv_mix(th, static_cast<uint64_t>(fa.id));
        th = fnv_mix(th, static_cast<uint64_t>(fa.principal_amount));
        th = fnv_mix(th, static_cast<uint64_t>(fa.status));
    }
    th = fnv_mix(th, static_cast<uint64_t>(economic_funds.size()));
    for (const auto &fn : economic_funds) {
        th = fnv_mix(th, static_cast<uint64_t>(fn.id));
        th = fnv_mix(th, static_cast<uint64_t>(fn.cash_cents));
        th = fnv_mix(th, static_cast<uint64_t>(fn.gold_qty));
    }
    th = fnv_mix(th, static_cast<uint64_t>(sanction_packages.size()));
    th = fnv_mix(th, static_cast<uint64_t>(aid_requests.size()));
    for (const auto &ar : aid_requests) {
        th = fnv_mix(th, static_cast<uint64_t>(ar.id));
        th = fnv_mix(th, static_cast<uint64_t>(ar.status));
    }
    th = fnv_mix(th, static_cast<uint64_t>(security_guarantees.size()));
    th = fnv_mix(th, static_cast<uint64_t>(active_ultimatums.size()));
    for (const auto &u : active_ultimatums) {
        th = fnv_mix(th, static_cast<uint64_t>(u.id));
        th = fnv_mix(th, static_cast<uint64_t>(u.status));
    }
    th = fnv_mix(th, static_cast<uint64_t>(fear_memory_bonus.size()));
    th = fnv_mix(th, static_cast<uint64_t>(transfer_offers.size()));
    for (const auto &tf : transfer_offers) {
        th = fnv_mix(th, static_cast<uint64_t>(tf.id));
        th = fnv_mix(th, static_cast<uint64_t>(tf.status));
        th = fnv_mix(th, static_cast<uint64_t>(tf.commodity_qty));
        th = fnv_mix(th, static_cast<uint64_t>(tf.money_cents));
    }
    th = fnv_mix(th, static_cast<uint64_t>(pending_diplo_proposals.size()));
    for (const auto &pr : pending_diplo_proposals) {
        th = fnv_mix(th, static_cast<uint64_t>(pr.id));
        th = fnv_mix(th, static_cast<uint64_t>(pr.status));
    }
    net_last_geo_tables_hash = th;
    net_last_diplo_ledger_seq = diplo_action_ledger.empty() ? 0ULL : diplo_action_ledger.back().seq_id;

    // Seed human queue & wars/alliances hashes so snapshot baseline emits 0 redundant packets
    uint64_t hqh = 14695981039346656037ULL;
    for (const auto &o : unit_production_queue) {
        if (!is_human_controlled(o.country_id)) continue;
        hqh = fnv_mix(hqh, static_cast<uint64_t>(o.id));
        hqh = fnv_mix(hqh, static_cast<uint64_t>(o.region_id));
        hqh = fnv_mix(hqh, static_cast<uint64_t>(o.days_left));
    }
    for (const auto &o : construction_queue) {
        if (!is_human_controlled(o.country_id)) continue;
        hqh = fnv_mix(hqh, static_cast<uint64_t>(o.id));
        hqh = fnv_mix(hqh, static_cast<uint64_t>(o.days_left));
    }
    net_last_human_queues_hash = hqh;

    uint64_t bh_init = 14695981039346656037ULL;
    bh_init = fnv_mix(bh_init, static_cast<uint64_t>(military_bases.size()));
    bh_init = fnv_mix(bh_init, bases_version);
    for (const auto &bkv : military_bases) {
        bh_init = fnv_mix(bh_init, static_cast<uint64_t>(bkv.second.owner_id));
        bh_init = fnv_mix(bh_init, static_cast<uint64_t>(bkv.second.host_country_id));
        bh_init = fnv_mix(bh_init, static_cast<uint64_t>(bkv.second.level));
        bh_init = fnv_mix(bh_init, static_cast<uint64_t>(bkv.second.build_days_left));
    }
    net_last_bases_hash = bh_init;

    uint64_t lh_init = 14695981039346656037ULL;
    lh_init = fnv_mix(lh_init, static_cast<uint64_t>(lasso_orders.size()));
    for (const auto &lkv : lasso_orders) {
        lh_init = fnv_mix(lh_init, static_cast<uint64_t>(lkv.first));
        lh_init = fnv_mix(lh_init, static_cast<uint64_t>(lkv.second.attack_mode));
    }
    net_last_lassos_hash = lh_init;

    net_last_wars_alliances_hash = compute_wars_alliances_sync_hash();
    net_last_sandbox_hash = compute_sandbox_hash();
    net_last_weather_seq = weather_step_seq;
    net_last_world_hour = world_hour;
    net_last_weather_cells = weather_cells;
    net_weather_has_baseline = true;
    net_weather_force_full = false;
    net_last_weather_day = total_sim_days;
    net_weather_bytes_sent = 0;
    net_weather_packets_sent = 0;
}

uint64_t PixelWarSim::compute_wars_alliances_sync_hash() const {
    uint64_t wah = 14695981039346656037ULL;
    wah = fnv_mix(wah, static_cast<uint64_t>(active_wars.size()));
    uint64_t aw_sum = 0, aw_xor = 0;
    for (const auto &wkv : active_wars) {
        uint64_t wh = fnv_mix(14695981039346656037ULL, static_cast<uint64_t>(wkv.first));
        wh = fnv_mix(wh, wkv.second.active ? 1ULL : 0ULL);
        wh = fnv_mix(wh, static_cast<uint64_t>(wkv.second.attackers.size()));
        wh = fnv_mix(wh, static_cast<uint64_t>(wkv.second.defenders.size()));
        for (const auto &p : wkv.second.attackers) {
            wh = fnv_mix(wh, static_cast<uint64_t>(p.country_id));
            wh = fnv_mix(wh, static_cast<uint64_t>(p.divisions_lost));
        }
        for (const auto &p : wkv.second.defenders) {
            wh = fnv_mix(wh, static_cast<uint64_t>(p.country_id));
            wh = fnv_mix(wh, static_cast<uint64_t>(p.divisions_lost));
        }
        wh = fnv_mix(wh, static_cast<uint64_t>(wkv.second.captured_city_controllers.size()));
        const WarGoalData &g = wkv.second.goal_data;
        wh = fnv_mix(wh, static_cast<uint64_t>(g.type));
        wh = fnv_mix(wh, static_cast<uint64_t>(g.status));
        wh = fnv_mix(wh, static_cast<uint64_t>(g.attacker_id));
        wh = fnv_mix(wh, static_cast<uint64_t>(g.defender_id));
        wh = fnv_mix(wh, static_cast<uint64_t>(g.beneficiary_id));
        wh = fnv_mix(wh, static_cast<uint64_t>(std::lround(g.war_goal_progress * 10.0f)));
        wh = fnv_mix(wh, static_cast<uint64_t>(g.required_warscore));
        wh = fnv_mix(wh, g.goal_held_by_attacker ? 1ULL : 0ULL);
        wh = fnv_mix(wh, static_cast<uint64_t>(g.target_region_ids.size()));
        for (int32_t rid : g.target_region_ids) wh = fnv_mix(wh, static_cast<uint64_t>(rid));
        uint64_t wm = splitmix64(wh);
        aw_sum += wm; aw_xor ^= wm;
    }
    wah = fnv_mix(wah, aw_sum);
    wah = fnv_mix(wah, aw_xor);
    wah = fnv_mix(wah, static_cast<uint64_t>(active_reparations.size()));
    for (const ActiveReparationPact &rp : active_reparations) {
        wah = fnv_mix(wah, static_cast<uint64_t>(rp.id));
        wah = fnv_mix(wah, static_cast<uint64_t>(rp.payer_id));
        wah = fnv_mix(wah, static_cast<uint64_t>(rp.receiver_id));
        wah = fnv_mix(wah, static_cast<uint64_t>(rp.monthly_cents));
        wah = fnv_mix(wah, static_cast<uint64_t>(rp.months_left));
        wah = fnv_mix(wah, static_cast<uint64_t>(rp.next_pay_day));
    }
    wah = fnv_mix(wah, static_cast<uint64_t>(pending_peace_conferences.size()));
    for (const auto &pc : pending_peace_conferences) {
        wah = fnv_mix(wah, static_cast<uint64_t>(pc.id));
        wah = fnv_mix(wah, static_cast<uint64_t>(pc.winner_id));
        wah = fnv_mix(wah, static_cast<uint64_t>(pc.loser_id));
    }
    wah = fnv_mix(wah, static_cast<uint64_t>(alliances.size()));
    uint64_t al_sum = 0, al_xor = 0;
    for (const auto &akv : alliances) {
        const AllianceData &al = akv.second;
        uint64_t ah = fnv_mix(14695981039346656037ULL, static_cast<uint64_t>(akv.first));
        ah = hash_str_fnv(ah, al.name);
        ah = hash_str_fnv(ah, al.tag);
        ah = hash_str_fnv(ah, al.emblem);
        ah = hash_str_fnv(ah, al.color_hex);
        ah = hash_str_fnv(ah, al.flag_layout);
        ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_c1));
        ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_c2));
        ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_c3));
        ah = fnv_mix(ah, static_cast<uint64_t>(al.flag_emblem_color));
        ah = fnv_mix(ah, al.flag_emblem_outline ? 1ULL : 0ULL);
        ah = fnv_mix(ah, static_cast<uint64_t>(std::lround(al.flag_emblem_scale * 100.0f)));
        ah = fnv_mix(ah, static_cast<uint64_t>(std::lround(al.flag_emblem_pos_x * 100.0f)));
        ah = fnv_mix(ah, static_cast<uint64_t>(std::lround(al.flag_emblem_pos_y * 100.0f)));
        ah = hash_str_fnv(ah, al.official_language);
        ah = hash_str_fnv(ah, al.currency_name);
        ah = hash_str_fnv(ah, al.currency_code);
        ah = fnv_mix(ah, static_cast<uint64_t>(al.leader_id));
        ah = fnv_mix(ah, static_cast<uint64_t>(al.members.size()));
        for (int32_t m : al.members) ah = fnv_mix(ah, static_cast<uint64_t>(m));
        uint64_t am = splitmix64(ah);
        al_sum += am; al_xor ^= am;
    }
    wah = fnv_mix(wah, al_sum);
    wah = fnv_mix(wah, al_xor);
    uint64_t ma_sum = 0, ma_xor = 0;
    for (const auto &ckv : countries) {
        if (ckv.second.mil_access_with.empty()) continue;
        uint64_t mah = fnv_mix(14695981039346656037ULL, static_cast<uint64_t>(ckv.first));
        for (int32_t a : ckv.second.mil_access_with) mah = fnv_mix(mah, static_cast<uint64_t>(a));
        uint64_t mm = splitmix64(mah);
        ma_sum += mm; ma_xor ^= mm;
    }
    wah = fnv_mix(wah, ma_sum);
    wah = fnv_mix(wah, ma_xor);
    wah = fnv_mix(wah, static_cast<uint64_t>(un_resolutions.size()));
    for (const auto &ur : un_resolutions) {
        wah = fnv_mix(wah, static_cast<uint64_t>(ur.id));
        wah = fnv_mix(wah, static_cast<uint64_t>(ur.days_remaining));
    }
    uint64_t un_sum = 0, un_xor = 0;
    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        if (c.un_sanctions_days == 0 && c.npt_isolation_days == 0 && c.nato_sanctions_days == 0 &&
            c.csto_exercise_bonus_days == 0 && c.aggression_infamy < 0.5) continue;
        uint64_t uh = fnv_mix(14695981039346656037ULL, static_cast<uint64_t>(c.id));
        uh = fnv_mix(uh, static_cast<uint64_t>(c.un_sanctions_days));
        uh = fnv_mix(uh, static_cast<uint64_t>(c.npt_isolation_days));
        uh = fnv_mix(uh, static_cast<uint64_t>(c.nato_sanctions_days));
        uh = fnv_mix(uh, static_cast<uint64_t>(c.csto_exercise_bonus_days));
        uh = fnv_mix(uh, static_cast<uint64_t>(std::llround(c.aggression_infamy)));
        uint64_t um = splitmix64(uh);
        un_sum += um; un_xor ^= um;
    }
    wah = fnv_mix(wah, un_sum);
    wah = fnv_mix(wah, un_xor);
    return wah;
}

void PixelWarSim::enqueue_net_territory_op(NetTerritoryOp op) {
    net_last_cell_sent.clear();
    net_territory_ops.push_back(std::move(op));
}

void PixelWarSim::apply_net_territory_op_local(const NetTerritoryOp &op) {
    if (!initialized || cell_owner.empty() || grid_w <= 0 || grid_h <= 0) return;
    const size_t total = cell_owner.size();
    switch (op.kind) {
        case NetTerrOpKind::COUNTRY_ANNEX: {
            if (op.from_cid <= 0 || op.to_cid <= 0) break;
            const uint16_t src = static_cast<uint16_t>(op.from_cid);
            const uint16_t dst = static_cast<uint16_t>(op.to_cid);
            for (size_t i = 0; i < total; ++i) {
                if (cell_owner[i] == src) {
                    cell_owner[i] = dst;
                    clear_cell_capture(static_cast<uint32_t>(i));
                    mark_cell_dirty_local_only(static_cast<uint32_t>(i), true);
                }
            }
            mark_country_label_dirty(op.from_cid);
            mark_country_label_dirty(op.to_cid);
            break;
        }
        case NetTerrOpKind::REGIONS_TRANSFER: {
            if (op.to_cid <= 0 || op.region_ids.empty()) break;
            std::unordered_set<uint16_t> rset(op.region_ids.begin(), op.region_ids.end());
            const uint16_t src = static_cast<uint16_t>(std::max(0, op.from_cid));
            const uint16_t dst = static_cast<uint16_t>(op.to_cid);
            uint16_t last_marked = 0u;
            for (size_t i = 0; i < total; ++i) {
                if (!rset.count(cell_region[i])) continue;
                if (src == 0u) {
                    if (i < cell_terrain.size() && cell_terrain[i] == 0u) continue;
                } else {
                    if (cell_owner[i] != src) continue;
                }
                const uint16_t prev_own = cell_owner[i];
                if (prev_own != dst) {
                    if (prev_own > 0u && prev_own != last_marked) {
                        mark_country_label_dirty(static_cast<int32_t>(prev_own));
                        last_marked = prev_own;
                    }
                    cell_owner[i] = dst;
                }
                clear_cell_capture(static_cast<uint32_t>(i));
                mark_cell_dirty_local_only(static_cast<uint32_t>(i), true);
            }
            if (op.from_cid > 0) mark_country_label_dirty(op.from_cid);
            mark_country_label_dirty(op.to_cid);
            break;
        }
        case NetTerrOpKind::POLYGON_TRANSFER: {
            if (op.from_cid <= 0 || op.to_cid <= 0 || op.poly_x.size() < 3 || op.poly_x.size() != op.poly_y.size()) break;
            const auto &vx = op.poly_x;
            const auto &vy = op.poly_y;
            float minx = vx[0], maxx = vx[0], miny = vy[0], maxy = vy[0];
            for (size_t k = 1; k < vx.size(); ++k) {
                minx = std::min(minx, vx[k]); maxx = std::max(maxx, vx[k]);
                miny = std::min(miny, vy[k]); maxy = std::max(maxy, vy[k]);
            }
            int x0 = std::clamp(static_cast<int>(std::floor(minx)), 0, grid_w - 1);
            int x1 = std::clamp(static_cast<int>(std::ceil(maxx)), 0, grid_w - 1);
            int y0 = std::clamp(static_cast<int>(std::floor(miny)), 0, grid_h - 1);
            int y1 = std::clamp(static_cast<int>(std::ceil(maxy)), 0, grid_h - 1);
            const uint16_t src = static_cast<uint16_t>(op.from_cid);
            const uint16_t dst = static_cast<uint16_t>(op.to_cid);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    uint32_t idx = static_cast<uint32_t>(y) * static_cast<uint32_t>(grid_w) + static_cast<uint32_t>(x);
                    if (idx >= total || cell_owner[idx] != src) continue;
                    if (mp_point_in_polygon(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, vx, vy)) {
                        cell_owner[idx] = dst;
                        clear_cell_capture(idx);
                        mark_cell_dirty_local_only(idx, true);
                    }
                }
            }
            mark_country_label_dirty(op.from_cid);
            mark_country_label_dirty(op.to_cid);
            break;
        }
        case NetTerrOpKind::CIRCLE_PAINT: {
            if (op.to_cid <= 0) break;
            const int32_t rad = std::clamp<int32_t>(op.radius, 2, 64);
            const int32_t r2 = rad * rad;
            const int32_t gx = wrap_ix(op.gx);
            const int32_t gy = clamp_iy(op.gy);
            const uint16_t dst = static_cast<uint16_t>(op.to_cid);
            uint16_t last_marked = 0u;
            for (int32_t dy = -rad; dy <= rad; ++dy) {
                int32_t ny = gy + dy;
                if (ny < 0 || ny >= grid_h) continue;
                size_t row = static_cast<size_t>(ny) * static_cast<size_t>(grid_w);
                for (int32_t dx = -rad; dx <= rad; ++dx) {
                    if (dx * dx + dy * dy > r2) continue;
                    int32_t nx = wrap_ix(gx + dx);
                    size_t idx = row + static_cast<size_t>(nx);
                    if (idx >= total || cell_terrain[idx] == 0u) continue;
                    const uint16_t prev_own = cell_owner[idx];
                    if (prev_own != dst) {
                        if (prev_own > 0u && prev_own != last_marked) {
                            mark_country_label_dirty(static_cast<int32_t>(prev_own));
                            last_marked = prev_own;
                        }
                        cell_owner[idx] = dst;
                        clear_cell_capture(static_cast<uint32_t>(idx));
                        mark_cell_dirty_local_only(static_cast<uint32_t>(idx), true);
                    }
                }
            }
            mark_country_label_dirty(op.to_cid);
            break;
        }
        case NetTerrOpKind::RESTORE_CORE_BORDERS: {
            const int32_t a = op.from_cid;
            const int32_t b = op.to_cid;
            if (a <= 0 || b <= 0) break;
            for (const auto &ov : op.exact_overrides) {
                if (ov.first < total) {
                    const uint16_t prev_own = cell_owner[ov.first];
                    if (prev_own != ov.second) {
                        if (prev_own > 0u) mark_country_label_dirty(static_cast<int32_t>(prev_own));
                        if (ov.second > 0u) mark_country_label_dirty(static_cast<int32_t>(ov.second));
                    }
                    cell_owner[ov.first] = ov.second;
                    clear_cell_capture(ov.first);
                    mark_cell_dirty_local_only(ov.first, true);
                }
            }
            const uint16_t ua = static_cast<uint16_t>(a);
            const uint16_t ub = static_cast<uint16_t>(b);
            for (size_t idx = 0; idx < total; ++idx) {
                uint16_t cur = cell_owner[idx];
                if (cur != ua && cur != ub) continue;
                uint16_t rid = cell_region[idx];
                if (rid > 0) {
                    const RegionData *rp = get_region_ptr(static_cast<int32_t>(rid));
                    if (rp) {
                        int32_t core = rp->core_owner_id;
                        if ((core == b && cur == ua) || (core == a && cur == ub)) {
                            cell_owner[idx] = static_cast<uint16_t>(core);
                            clear_cell_capture(static_cast<uint32_t>(idx));
                            mark_cell_dirty_local_only(static_cast<uint32_t>(idx), true);
                        }
                    }
                }
            }
            mark_country_label_dirty(a);
            mark_country_label_dirty(b);
            break;
        }
        default:
            break;
    }
}

void PixelWarSim::set_peer_viewport(int32_t peer_id, float min_x, float min_y, float max_x, float max_y, float zoom) {
    if (peer_id <= 0) return;
    if (!std::isfinite(min_x) || !std::isfinite(min_y) || !std::isfinite(max_x) || !std::isfinite(max_y)) return;
    PeerViewportAoI &vp = peer_viewports[peer_id];
    vp.min_x = std::min(min_x, max_x);
    vp.min_y = std::min(min_y, max_y);
    vp.max_x = std::max(min_x, max_x);
    vp.max_y = std::max(min_y, max_y);
    vp.zoom = std::clamp(zoom, 0.2f, 20.0f);
    vp.valid = true;
    vp.updated_ms = sync_now_msec();
}

void PixelWarSim::clear_peer_sync_state(int32_t peer_id) {
    peer_viewports.erase(peer_id);
    peer_unit_sync.erase(peer_id);
}

void PixelWarSim::clear_net_ephemeral_events() {
    net_fire_events.clear();
    net_destroy_events.clear();
}

Array PixelWarSim::pop_reliable_sync_packets(bool force_geo_if_dirty) {
    return pop_reliable_sync_packets_ex(force_geo_if_dirty, true, true);
}

Array PixelWarSim::pop_reliable_sync_packets_ex(bool force_geo_if_dirty, bool allow_cells_drain, bool allow_human_fiscal) {
    Array packets;
    if (!initialized) return packets;

    // MTU-safe Ch 1 reliable packer: splits any oversized compressed payload (> 940B) into RSUB_CHUNKED <= 900B frames!
    auto push_mtu_safe = [&](const uint8_t *raw_ptr, size_t raw_sz) {
        PackedByteArray packed = mp_zstd_pack(raw_ptr, raw_sz);
        if (packed.is_empty()) return;
        constexpr int64_t MAX_SINGLE = 940;
        if (packed.size() <= MAX_SINGLE) {
            packets.append(packed);
            return;
        }
        constexpr size_t CHUNK_PAYLOAD = 880;
        const size_t total_len = static_cast<size_t>(packed.size());
        const size_t n_chunks = (total_len + CHUNK_PAYLOAD - 1) / CHUNK_PAYLOAD;
        if (n_chunks == 0 || n_chunks > 1024) return;
        const uint32_t mid = net_next_chunked_msg_id++;
        if (net_next_chunked_msg_id == 0) net_next_chunked_msg_id = 1;
        const uint8_t *src = packed.ptr();
        for (size_t ci = 0; ci < n_chunks; ++ci) {
            const size_t off = ci * CHUNK_PAYLOAD;
            const size_t clen = std::min(CHUNK_PAYLOAD, total_len - off);
            PackedByteArray frame;
            // Frame format: [0=raw_mode][RSUB_CHUNKED][sim_tick(8)][msg_id(4)][idx(2)][total(2)][bytes]
            frame.resize(static_cast<int64_t>(1 + 1 + 8 + 4 + 2 + 2 + clen));
            uint8_t *dst = frame.ptrw();
            dst[0] = 0u; // uncompressed framing (inner payload is already ZSTD-compressed!)
            dst[1] = RSUB_CHUNKED;
            std::memcpy(dst + 2, &sim_tick, 8);
            std::memcpy(dst + 10, &mid, 4);
            uint16_t ci16 = static_cast<uint16_t>(ci);
            uint16_t nt16 = static_cast<uint16_t>(n_chunks);
            std::memcpy(dst + 14, &ci16, 2);
            std::memcpy(dst + 16, &nt16, 2);
            std::memcpy(dst + 18, src + off, clen);
            packets.append(frame);
        }
    };

    // 1. RSUB_REGIONS: Structural hash diff across all regions + major population shifts (>= 50k, e.g. nukes)
    //    Emitted BEFORE RSUB_TERRITORY_OPS so core_owner_id/owner_id updates are active before border restores!
    //    Skip full 3000-region scan on 15 Hz ticks unless regions_version changed, fiscal sweep (2 Hz), or beacon!
    if (force_geo_if_dirty || allow_human_fiscal || regions_version != net_last_scanned_regions_ver) {
        net_last_scanned_regions_ver = regions_version;
        for (const RegionData *rp : regions_dense) {
            if (!rp) continue;
            const RegionData &reg = *rp;
            uint64_t rh = 14695981039346656037ULL;
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.owner_id));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.core_owner_id));
            rh = fnv_mix(rh, reg.is_capital ? 1ULL : 0ULL);
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.housing_capacity));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.housing_districts));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.civ_factories));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.mil_factories));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.dockyards));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.power_plants));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.infrastructure));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.bunkers));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.aa_batteries));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.shelters));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.nuclear_silos));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.oil_wells));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.steel_mines));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.tungsten_mines));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.uranium_mines));
            rh = fnv_mix(rh, static_cast<uint64_t>(reg.farms));
            auto it = net_last_region_hash.find(reg.id);
            auto pit = net_last_region_pop.find(reg.id);
            bool pop_major = (pit == net_last_region_pop.end()) || (std::abs(reg.population - pit->second) >= 50000LL);
            if (it == net_last_region_hash.end() || it->second != rh || pop_major) {
                net_last_region_hash[reg.id] = rh;
                net_last_region_pop[reg.id] = reg.population;
                net_dirty_regions.insert(reg.id);
            }
        }
    }
    if (!net_dirty_regions.empty()) {
        std::vector<int32_t> rids(net_dirty_regions.begin(), net_dirty_regions.end());
        net_dirty_regions.clear();
        constexpr size_t MAX_REGS_PER_PKT = 10;
        for (size_t off = 0; off < rids.size(); off += MAX_REGS_PER_PKT) {
            size_t cnt = std::min(MAX_REGS_PER_PKT, rids.size() - off);
            MpBinW w;
            w.pod(RSUB_REGIONS);
            w.pod(sim_tick);
            w.pod(static_cast<uint16_t>(cnt));
            for (size_t i = 0; i < cnt; ++i) {
                auto rit = regions.find(rids[off + i]);
                if (rit == regions.end()) {
                    w.pod(static_cast<int32_t>(0));
                    continue;
                }
                const RegionData &reg = rit->second;
                w.pod(reg.id);
                w.pod(reg.owner_id);
                w.pod(reg.core_owner_id);
                w.pod(reg.is_capital);
                w.pod(reg.population);
                w.pod(reg.housing_capacity);
                w.pod(reg.housing_districts);
                w.pod(reg.civ_factories);
                w.pod(reg.mil_factories);
                w.pod(reg.dockyards);
                w.pod(reg.power_plants);
                w.pod(reg.infrastructure);
                w.pod(reg.bunkers);
                w.pod(reg.aa_batteries);
                w.pod(reg.shelters);
                w.pod(reg.nuclear_silos);
                w.pod(reg.oil_wells);
                w.pod(reg.steel_mines);
                w.pod(reg.tungsten_mines);
                w.pod(reg.uranium_mines);
                w.pod(reg.farms);
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
    }

    // 1b. RSUB_TERRITORY_OPS: Compact authoritative macro territory operations (annex/peace/deal/lasso/paint)
    //     Replaces multi-megabyte full snapshots with tens-to-hundreds of bytes executed identically on clients!
    if (!net_territory_ops.empty()) {
        MpBinW w;
        w.pod(RSUB_TERRITORY_OPS);
        w.pod(sim_tick);
        const uint16_t op_cnt = static_cast<uint16_t>(std::min<size_t>(net_territory_ops.size(), 256));
        w.pod(op_cnt);
        for (uint16_t i = 0; i < op_cnt; ++i) {
            const NetTerritoryOp &op = net_territory_ops[i];
            w.pod(static_cast<uint8_t>(op.kind));
            w.pod(op.from_cid);
            w.pod(op.to_cid);
            switch (op.kind) {
                case NetTerrOpKind::REGIONS_TRANSFER: {
                    const uint16_t rn = static_cast<uint16_t>(std::min<size_t>(op.region_ids.size(), 16384));
                    w.pod(rn);
                    for (uint16_t k = 0; k < rn; ++k) w.pod(op.region_ids[k]);
                    break;
                }
                case NetTerrOpKind::POLYGON_TRANSFER: {
                    w.f32_vec(op.poly_x);
                    w.f32_vec(op.poly_y);
                    break;
                }
                case NetTerrOpKind::CIRCLE_PAINT: {
                    w.pod(op.gx);
                    w.pod(op.gy);
                    w.pod(op.radius);
                    break;
                }
                case NetTerrOpKind::RESTORE_CORE_BORDERS: {
                    const uint32_t ovn = static_cast<uint32_t>(std::min<size_t>(op.exact_overrides.size(), 262144));
                    w.pod(ovn);
                    for (uint32_t k = 0; k < ovn; ++k) {
                        w.pod(op.exact_overrides[k].first);
                        w.pod(op.exact_overrides[k].second);
                    }
                    break;
                }
                case NetTerrOpKind::COUNTRY_ANNEX:
                default:
                    break;
            }
        }
        net_territory_ops.clear();
        push_mtu_safe(w.buf.data(), w.buf.size());
    }

    // 2. RSUB_CELLS: Coalesced RLE-compressed dirty map cells (owner/flags/fallout + coarse capture progress!)
    //    Emitted AFTER RSUB_TERRITORY_OPS so any cell modified outside/after a macro op overwrites to exact host value.
    if ((allow_cells_drain || force_geo_if_dirty) && !net_dirty_cells.empty()) {
        std::sort(net_dirty_cells.begin(), net_dirty_cells.end());
        net_dirty_cells.erase(std::unique(net_dirty_cells.begin(), net_dirty_cells.end()), net_dirty_cells.end());

        struct CellRun { uint32_t start_idx; uint16_t run_len; uint16_t own; uint8_t flags; uint8_t cap; uint8_t fallout; };
        std::vector<CellRun> runs;
        runs.reserve(std::min<size_t>(net_dirty_cells.size(), 4096));
        for (uint32_t idx : net_dirty_cells) {
            if (idx >= cell_owner.size()) continue;
            uint16_t own = cell_owner[idx];
            uint8_t cf = cell_flags[idx];
            uint8_t cap = 0;
            auto cit = active_captures.find(idx);
            if (cit != active_captures.end()) cap = cit->second.progress;
            uint8_t fl = (idx < cell_fallout_lvl.size()) ? cell_fallout_lvl[idx] : 0u;
            // Filter out micro capture-progress increments (<25% step) unless owner/flags/fallout changed!
            uint32_t sig = static_cast<uint32_t>(own) |
                           (static_cast<uint32_t>(cf) << 16) |
                           (static_cast<uint32_t>(fl & 0x0Fu) << 24) |
                           (static_cast<uint32_t>(cap >> 6) << 28);
            auto prev_it = net_last_cell_sent.find(idx);
            if (prev_it != net_last_cell_sent.end() && prev_it->second == sig) {
                continue;
            }
            if (net_last_cell_sent.size() > 131072) net_last_cell_sent.clear();
            net_last_cell_sent[idx] = sig;
            if (!runs.empty()) {
                auto &bk = runs.back();
                if (bk.start_idx + bk.run_len == idx && bk.run_len < 65000 &&
                    bk.own == own && bk.flags == cf && bk.cap == cap && bk.fallout == fl) {
                    bk.run_len++;
                    continue;
                }
            }
            runs.push_back({idx, 1, own, cf, cap, fl});
        }
        clear_net_dirty_cells();

        constexpr size_t MAX_RUNS_PER_PKT = 65; // 65 * 11B = 715B -> strictly < 900B!
        for (size_t off = 0; off < runs.size(); off += MAX_RUNS_PER_PKT) {
            size_t cnt = std::min(MAX_RUNS_PER_PKT, runs.size() - off);
            MpBinW w;
            w.pod(RSUB_CELLS);
            w.pod(sim_tick);
            w.pod(static_cast<uint16_t>(cnt));
            for (size_t i = 0; i < cnt; ++i) {
                const auto &rn = runs[off + i];
                w.pod(rn.start_idx);
                w.pod(rn.run_len);
                w.pod(rn.own);
                w.pod(rn.flags);
                w.pod(rn.cap);
                w.pod(rn.fallout);
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
    }

    // 3. RSUB_UNIT_LIFECYCLE: Spawns, removals, structural meta changes & border-relocation teleports!
    std::vector<uint64_t> removed_ids;
    std::vector<std::pair<const UnitData *, uint8_t>> upserted_units;
    for (auto it = net_known_unit_meta.begin(); it != net_known_unit_meta.end(); ) {
        if (!units.find_ptr(it->first)) {
            removed_ids.push_back(it->first);
            net_last_unit_kin.erase(it->first);
            for (auto &pkv : peer_unit_sync) {
                pkv.second.last_sent.erase(it->first);
            }
            it = net_known_unit_meta.erase(it);
        } else {
            ++it;
        }
    }
    for (const UnitData &u : units.dense()) {
        uint64_t mh = 14695981039346656037ULL;
        mh = fnv_mix(mh, static_cast<uint64_t>(u.country_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.cached_type_code));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.domain));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.personnel_count));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.garrison_base_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.heading_to_base_id));
        mh = fnv_mix(mh, u.embarked_ship_id);
        mh = fnv_mix(mh, static_cast<uint64_t>(u.air_mission));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.naval_mission));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.expeditionary_owner_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.expeditionary_host_id));
        mh = fnv_mix(mh, static_cast<uint64_t>(u.expeditionary_mode));
        const bool teleported = (net_teleported_units.find(u.id) != net_teleported_units.end());
        auto mit = net_known_unit_meta.find(u.id);
        if (teleported || mit == net_known_unit_meta.end() || mit->second != mh) {
            net_known_unit_meta[u.id] = mh;
            upserted_units.push_back({&u, teleported ? 1u : 0u});
        }
    }
    net_teleported_units.clear();
    if (!removed_ids.empty() || !upserted_units.empty()) {
        // Chunk removals first (up to 90 per packet = ~720B)
        for (size_t off = 0; off < removed_ids.size(); off += 90) {
            size_t cnt = std::min<size_t>(90, removed_ids.size() - off);
            MpBinW w;
            w.pod(RSUB_UNIT_LIFECYCLE);
            w.pod(sim_tick);
            w.pod(static_cast<uint16_t>(cnt));
            for (size_t i = 0; i < cnt; ++i) w.pod(removed_ids[off + i]);
            w.pod(static_cast<uint16_t>(0));
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
        // Chunk spawns/meta updates (up to 12 per packet = ~750B)
        for (size_t off = 0; off < upserted_units.size(); off += 12) {
            size_t cnt = std::min<size_t>(12, upserted_units.size() - off);
            MpBinW w;
            w.pod(RSUB_UNIT_LIFECYCLE);
            w.pod(sim_tick);
            w.pod(static_cast<uint16_t>(0));
            w.pod(static_cast<uint16_t>(cnt));
            for (size_t i = 0; i < cnt; ++i) {
                const UnitData &u = *upserted_units[off + i].first;
                const uint8_t uflags = upserted_units[off + i].second;
                w.pod(u.id);
                w.pod(u.country_id);
                auto uit = unit_index.find(u.type_id);
                w.pod(static_cast<uint16_t>(uit != unit_index.end() ? uit->second : 0));
                w.str(u.model_name);
                w.pod(static_cast<uint8_t>(u.domain));
                w.pod(u.x);
                w.pod(u.y);
                w.pod(u.target_x);
                w.pod(u.target_y);
                w.pod(u.hp);
                w.pod(u.max_hp);
                w.pod(u.supply);
                w.pod(u.org);
                w.pod(u.garrison_base_id);
                w.pod(u.heading_to_base_id);
                w.pod(u.embarked_ship_id);
                w.pod(u.air_mission);
                w.pod(u.naval_mission);
                w.pod(u.expeditionary_owner_id);
                w.pod(u.expeditionary_host_id);
                w.pod(u.expeditionary_mode);
                w.pod(u.surrogate_built);
                w.pod(u.personnel_count);
                w.pod(uflags);
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
    }

    // 4. RSUB_COUNTRIES_AND_QUEUES:
    //    - Immediate on diplomacy/war/alive/nukes change or human country change
    //    - Full changed-country fiscal sweep ONLY when force_geo_if_dirty (every 60 ticks before SyncBeacon)
    //    - Packed up to 16 countries per packet with tech-list skip flag -> stays < 850B ZSTD!
    struct ChangedCountryItem { const CountryData *c; bool send_techs; bool send_passport; };
    std::vector<ChangedCountryItem> changed_countries;
    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        uint64_t dh = 14695981039346656037ULL;
        dh = fnv_mix(dh, c.alive ? 1ULL : 0ULL);
        dh = fnv_mix(dh, static_cast<uint64_t>(c.nukes_tactical));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.nukes_strategic));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.alliance_id));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.overlord_id));
        dh = fnv_mix(dh, static_cast<uint64_t>(c.wars_with.size()));
        for (int32_t w : c.wars_with) dh = fnv_mix(dh, static_cast<uint64_t>(w));

        uint64_t ph = 14695981039346656037ULL;
        ph = hash_str_fnv(ph, c.name);
        ph = hash_str_fnv(ph, c.capital_name);
        ph = hash_str_fnv(ph, c.leader_name);
        ph = hash_str_fnv(ph, c.government);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.color_rgb));
        ph = hash_str_fnv(ph, c.flag_layout);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_c1));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_c2));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_c3));
        ph = hash_str_fnv(ph, c.flag_emblem);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.flag_emblem_color));
        ph = fnv_mix(ph, c.flag_emblem_outline ? 1ULL : 0ULL);
        ph = fnv_mix(ph, static_cast<uint64_t>(std::lround(c.flag_emblem_scale * 100.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(std::lround(c.flag_emblem_pos_x * 100.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(std::lround(c.flag_emblem_pos_y * 100.0f)));
        ph = fnv_mix(ph, c.map_flag_overlay ? 1ULL : 0ULL);
        ph = fnv_mix(ph, static_cast<uint64_t>(c.attack_mode));
        ph = fnv_mix(ph, c.has_custom_flag ? 1ULL : 0ULL);
        ph = hash_str_fnv(ph, c.cosmetic_tag);
        ph = fnv_mix(ph, static_cast<uint64_t>(std::llround(c.cap_x * 10.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(std::llround(c.cap_y * 10.0f)));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.conscription_law));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.tax_law));
        ph = fnv_mix(ph, static_cast<uint64_t>(c.starting_cells));

        auto dit = net_last_country_diplo_hash.find(c.id);
        bool diplo_dirty = (dit == net_last_country_diplo_hash.end() || dit->second != dh);
        auto pit = net_last_passport_hash.find(c.id);
        bool passport_dirty = (pit == net_last_passport_hash.end() || pit->second != ph);

        if (!diplo_dirty && !passport_dirty && !force_geo_if_dirty && (!allow_human_fiscal || c.is_ai)) {
            continue;
        }

        uint64_t th = 14695981039346656037ULL;
        th = fnv_mix(th, static_cast<uint64_t>(c.completed_techs.size()));
        for (const auto &ts : c.completed_techs) th = hash_str_fnv(th, ts);
        th = fnv_mix(th, static_cast<uint64_t>(c.research_queue.size()));
        for (const auto &qs : c.research_queue) th = hash_str_fnv(th, qs);
        auto tit = net_last_country_tech_hash.find(c.id);
        bool tech_dirty = (tit == net_last_country_tech_hash.end() || tit->second != th);

        uint64_t ch = dh;
        ch = fnv_mix(ch, static_cast<uint64_t>(std::llround(c.treasury * 100.0)));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.total_population));
        ch = fnv_mix(ch, static_cast<uint64_t>(c.manpower));
        ch = fnv_mix(ch, static_cast<uint64_t>(std::llround(c.stability * 10.0)));
        ch = hash_str_fnv(ch, c.active_research_id);
        ch = fnv_mix(ch, th);
        ch = fnv_mix(ch, ph);

        auto it = net_last_country_hash.find(c.id);
        if (diplo_dirty || passport_dirty || it == net_last_country_hash.end() || it->second != ch) {
            net_last_country_diplo_hash[c.id] = dh;
            net_last_country_tech_hash[c.id] = th;
            net_last_passport_hash[c.id] = ph;
            net_last_country_hash[c.id] = ch;
            changed_countries.push_back({&c, tech_dirty, passport_dirty});
        }
    }

    // Compute compact hashes for queues, bases, lassos:
    // - Full queue sync runs on 60-tick beacon sweep to prevent AI daily queue spam
    // - Human country queues sync IMMEDIATELY (hash-gated, 0 B when idle) so ordered tanks/buildings show instantly on MP clients!
    bool send_queues = false;
    {
        uint64_t hqh = 14695981039346656037ULL;
        for (const auto &o : unit_production_queue) {
            if (!is_human_controlled(o.country_id)) continue;
            hqh = fnv_mix(hqh, static_cast<uint64_t>(o.id));
            hqh = fnv_mix(hqh, static_cast<uint64_t>(o.region_id));
            hqh = fnv_mix(hqh, static_cast<uint64_t>(o.days_left));
        }
        for (const auto &o : construction_queue) {
            if (!is_human_controlled(o.country_id)) continue;
            hqh = fnv_mix(hqh, static_cast<uint64_t>(o.id));
            hqh = fnv_mix(hqh, static_cast<uint64_t>(o.days_left));
        }
        if (hqh != net_last_human_queues_hash) {
            net_last_human_queues_hash = hqh;
            send_queues = true;
        }
    }
    if (force_geo_if_dirty) {
        uint64_t qh = 14695981039346656037ULL;
        qh = fnv_mix(qh, static_cast<uint64_t>(unit_production_queue.size()));
        for (const auto &o : unit_production_queue) { qh = fnv_mix(qh, static_cast<uint64_t>(o.id)); qh = fnv_mix(qh, static_cast<uint64_t>(o.days_left)); }
        qh = fnv_mix(qh, static_cast<uint64_t>(construction_queue.size()));
        for (const auto &o : construction_queue) { qh = fnv_mix(qh, static_cast<uint64_t>(o.id)); qh = fnv_mix(qh, static_cast<uint64_t>(o.days_left)); }
        if (qh != net_last_queues_hash) {
            net_last_queues_hash = qh;
            send_queues = true;
        }
    }

    uint64_t bh = 14695981039346656037ULL;
    bh = fnv_mix(bh, static_cast<uint64_t>(military_bases.size()));
    bh = fnv_mix(bh, bases_version);
    for (const auto &bkv : military_bases) {
        bh = fnv_mix(bh, static_cast<uint64_t>(bkv.second.owner_id));
        bh = fnv_mix(bh, static_cast<uint64_t>(bkv.second.host_country_id));
        bh = fnv_mix(bh, static_cast<uint64_t>(bkv.second.level));
        bh = fnv_mix(bh, static_cast<uint64_t>(bkv.second.build_days_left));
    }
    bool send_bases = (bh != net_last_bases_hash);
    if (send_bases) net_last_bases_hash = bh;

    uint64_t lh = 14695981039346656037ULL;
    lh = fnv_mix(lh, static_cast<uint64_t>(lasso_orders.size()));
    for (const auto &lkv : lasso_orders) {
        lh = fnv_mix(lh, static_cast<uint64_t>(lkv.first));
        lh = fnv_mix(lh, static_cast<uint64_t>(lkv.second.attack_mode));
    }
    bool send_lassos = (lh != net_last_lassos_hash);
    if (send_lassos) net_last_lassos_hash = lh;

    // Always emit clock sync if force_geo_if_dirty (right before SyncBeacon!) or if anything changed
    if (force_geo_if_dirty || !changed_countries.empty() || send_queues || send_bases || send_lassos) {
        constexpr size_t MAX_C_PER_PKT = 14;
        size_t total_c = changed_countries.size();
        size_t c_batches = std::max<size_t>(1, (total_c + MAX_C_PER_PKT - 1) / MAX_C_PER_PKT);
        for (size_t b = 0; b < c_batches; ++b) {
            size_t off = b * MAX_C_PER_PKT;
            size_t cnt = (off < total_c) ? std::min<size_t>(MAX_C_PER_PKT, total_c - off) : 0;
            MpBinW w;
            w.pod(RSUB_COUNTRIES_AND_QUEUES);
            w.pod(sim_tick);
            w.pod(total_sim_days);
            w.pod(game_year);
            w.pod(game_month);
            w.pod(game_day);
            w.pod(world_hour);
            w.pod(next_unit_id);
            w.pod(active_random_seed);
            w.pod(static_cast<uint16_t>(cnt));
            for (size_t i = 0; i < cnt; ++i) {
                const CountryData &c = *changed_countries[off + i].c;
                uint8_t cflags = (changed_countries[off + i].send_techs ? 1u : 0u) |
                                 (changed_countries[off + i].send_passport ? 2u : 0u);
                w.pod(c.id);
                w.pod(cflags);
                w.pod(c.alive);
                w.pod(c.treasury);
                w.pod(c.total_population);
                w.pod(c.manpower);
                w.pod(c.pending_mobilization);
                w.pod(c.mobilization_days_left);
                w.pod(c.stability);
                w.pod(c.happiness);
                w.pod(c.nukes_tactical);
                w.pod(c.nukes_strategic);
                w.i32_vec(c.wars_with);
                w.pod(c.res_oil);
                w.pod(c.res_steel);
                w.pod(c.res_tungsten);
                w.pod(c.res_uranium);
                w.pod(c.res_food);
                w.pod(c.res_power);
                w.pod(c.political_power);
                w.pod(c.daily_income);
                w.str(c.active_research_id);
                w.str(c.active_research_by);
                w.pod(c.research_progress);
                if (cflags & 1u) {
                    w.str_vec(c.completed_techs);
                    w.str_vec(c.research_queue);
                }
                w.pod(c.alliance_id);
                w.pod(c.overlord_id);
                w.pod(c.cached_maritime_trade_income);
                w.pod(c.cached_active_trade_routes);
                if (cflags & 2u) {
                    w.str(c.name);
                    w.str(c.capital_name);
                    w.str(c.leader_name);
                    w.str(c.currency_name);
                    w.str(c.currency_code);
                    w.str(c.bonus_text);
                    w.str(c.government);
                    w.pod(c.color_rgb);
                    w.str(c.flag_layout);
                    w.pod(c.flag_c1);
                    w.pod(c.flag_c2);
                    w.pod(c.flag_c3);
                    w.str(c.flag_emblem);
                    w.pod(c.flag_emblem_color);
                    w.pod(c.flag_emblem_outline);
                    w.pod(c.flag_emblem_scale);
                    w.pod(c.flag_emblem_pos_x);
                    w.pod(c.flag_emblem_pos_y);
                    w.pod(c.map_flag_overlay);
                    w.pod(c.attack_mode);
                    w.pod(c.has_custom_flag);
                    w.str(c.cosmetic_tag);
                    w.pod(c.cap_x);
                    w.pod(c.cap_y);
                    w.pod(c.capital_move_cooldown_days);
                    w.pod(c.conscription_law);
                    w.pod(c.tax_law);
                    w.pod(c.starting_cells);
                }
            }
            uint8_t ext_flags = 0u;
            if (b == 0) {
                if (send_queues) ext_flags |= 1u;
                if (send_bases) ext_flags |= 2u;
                if (send_lassos) ext_flags |= 4u;
            }
            w.pod(ext_flags);
            if (ext_flags & 1u) {
                w.pod(next_unit_prod_id);
                // Prioritize human-controlled queues first so AI queues NEVER crowd out player build lines!
                std::vector<const UnitProductionOrder *> up_sorted;
                up_sorted.reserve(unit_production_queue.size());
                for (const auto &o : unit_production_queue) if (is_human_controlled(o.country_id)) up_sorted.push_back(&o);
                for (const auto &o : unit_production_queue) if (!is_human_controlled(o.country_id)) up_sorted.push_back(&o);
                const size_t up_n = std::min<size_t>(up_sorted.size(), 96);
                w.pod(static_cast<uint16_t>(up_n));
                for (size_t i = 0; i < up_n; ++i) {
                    const auto &o = *up_sorted[i];
                    w.pod(o.id); w.pod(o.country_id); w.pod(o.region_id);
                    w.str(o.unit_type); w.str(o.variant_name);
                    w.pod(o.days_left); w.pod(o.total_days); w.pod(o.surrogate_built);
                }
                w.pod(next_construction_id);
                std::vector<const ConstructionOrder *> cq_sorted;
                cq_sorted.reserve(construction_queue.size());
                for (const auto &o : construction_queue) if (is_human_controlled(o.country_id)) cq_sorted.push_back(&o);
                for (const auto &o : construction_queue) if (!is_human_controlled(o.country_id)) cq_sorted.push_back(&o);
                const size_t cq_n = std::min<size_t>(cq_sorted.size(), 96);
                w.pod(static_cast<uint16_t>(cq_n));
                for (size_t i = 0; i < cq_n; ++i) {
                    const auto &o = *cq_sorted[i];
                    w.pod(o.id); w.pod(o.country_id); w.pod(o.region_id);
                    w.str(o.building_type); w.str(o.started_by);
                    w.pod(o.count); w.pod(o.days_left); w.pod(o.total_days);
                }
            }
            if (ext_flags & 2u) {
                w.pod(static_cast<uint16_t>(std::min<size_t>(military_bases.size(), 512)));
                size_t bi = 0;
                for (const auto &bkv : military_bases) {
                    if (bi++ >= 512) break;
                    const auto &mb = bkv.second;
                    w.pod(mb.id); w.pod(mb.owner_id); w.pod(mb.host_country_id); w.pod(mb.region_id);
                    w.str(mb.name); w.str(mb.built_by);
                    w.pod(mb.x); w.pod(mb.y); w.pod(mb.level); w.pod(mb.fort_level); w.pod(mb.aa_level);
                    w.pod(mb.supply_stock); w.pod(mb.build_days_left); w.pod(mb.total_build_days);
                }
            }
            if (ext_flags & 4u) {
                w.pod(static_cast<uint16_t>(std::min<size_t>(lasso_orders.size(), 256)));
                size_t li = 0;
                for (const auto &lkv : lasso_orders) {
                    if (li++ >= 256) break;
                    const auto &o = lkv.second;
                    w.pod(o.id); w.pod(o.country_id); w.pod(o.arrow_mode); w.pod(o.active); w.pod(o.attack_mode);
                    w.f32_vec(o.poly_x); w.f32_vec(o.poly_y);
                }
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
    }

    // 4b. RSUB_WARS_AND_ALLIANCES: hash-gated incremental sync of active_wars, pending_peace_conferences,
    //     alliances, and mil_access_with (0 bytes during steady state; instant sync on war/peace/alliance/access change!)
    {
        const uint64_t wah = compute_wars_alliances_sync_hash();

        if (wah != net_last_wars_alliances_hash) {
            net_last_wars_alliances_hash = wah;
            MpBinW w;
            w.pod(RSUB_WARS_AND_ALLIANCES);
            w.pod(sim_tick);
            w.pod(static_cast<uint16_t>(std::min<size_t>(active_wars.size(), 256)));
            size_t wi = 0;
            for (const auto &wkv : active_wars) {
                if (wi++ >= 256) break;
                const WarRecord &wr = wkv.second;
                w.pod(wr.id);
                w.str(wr.name);
                w.str(wr.war_goal);
                w.pod(wr.started_tick);
                w.str(wr.started_date);
                w.pod(wr.active);
                w.pod(static_cast<uint16_t>(std::min<size_t>(wr.attackers.size(), 64)));
                for (size_t k = 0; k < std::min<size_t>(wr.attackers.size(), 64); ++k) {
                    const auto &p = wr.attackers[k];
                    w.pod(p.country_id); w.str(p.join_reason);
                    w.pod(p.manpower_lost); w.pod(p.equipment_lost); w.pod(p.divisions_lost);
                }
                w.pod(static_cast<uint16_t>(std::min<size_t>(wr.defenders.size(), 64)));
                for (size_t k = 0; k < std::min<size_t>(wr.defenders.size(), 64); ++k) {
                    const auto &p = wr.defenders[k];
                    w.pod(p.country_id); w.str(p.join_reason);
                    w.pod(p.manpower_lost); w.pod(p.equipment_lost); w.pod(p.divisions_lost);
                }
                w.pod(static_cast<uint16_t>(std::min<size_t>(wr.captured_city_controllers.size(), 128)));
                size_t ci = 0;
                for (const auto &ck : wr.captured_city_controllers) {
                    if (ci++ >= 128) break;
                    w.pod(ck.first);
                    w.pod(ck.second);
                }
                const WarGoalData &g = wr.goal_data;
                w.pod(static_cast<uint8_t>(g.type));
                w.pod(static_cast<uint8_t>(g.status));
                w.pod(g.attacker_id);
                w.pod(g.defender_id);
                w.pod(g.beneficiary_id);
                w.pod(g.war_goal_progress);
                w.pod(g.required_warscore);
                w.pod(g.goal_held_by_attacker);
                w.i32_vec(g.target_region_ids);
            }
            w.pod(static_cast<uint16_t>(std::min<size_t>(active_reparations.size(), 128)));
            for (size_t i = 0; i < std::min<size_t>(active_reparations.size(), 128); ++i) {
                const ActiveReparationPact &rp = active_reparations[i];
                w.pod(rp.id);
                w.pod(rp.payer_id);
                w.pod(rp.receiver_id);
                w.pod(rp.monthly_cents);
                w.pod(rp.months_left);
                w.pod(rp.next_pay_day);
            }
            w.pod(static_cast<uint16_t>(std::min<size_t>(pending_peace_conferences.size(), 64)));
            for (size_t i = 0; i < std::min<size_t>(pending_peace_conferences.size(), 64); ++i) {
                const auto &pc = pending_peace_conferences[i];
                w.pod(pc.id); w.pod(pc.war_id); w.pod(pc.winner_id); w.pod(pc.loser_id);
                w.pod(pc.capitulation_pct); w.pod(pc.forced_capitulation);
            }
            w.pod(static_cast<uint16_t>(std::min<size_t>(alliances.size(), 128)));
            size_t ai = 0;
            for (const auto &akv : alliances) {
                if (ai++ >= 128) break;
                const auto &al = akv.second;
                w.pod(al.id); w.str(al.name); w.str(al.tag); w.str(al.emblem); w.str(al.color_hex); w.str(al.charter_type);
                w.str(al.flag_layout); w.pod(al.flag_c1); w.pod(al.flag_c2); w.pod(al.flag_c3);
                w.pod(al.flag_emblem_color); w.pod(al.flag_emblem_outline);
                w.pod(al.flag_emblem_scale); w.pod(al.flag_emblem_pos_x); w.pod(al.flag_emblem_pos_y);
                w.str(al.official_language); w.str(al.currency_name); w.str(al.currency_code);
                w.pod(al.leader_id); w.pod(al.council_cooldown_days); w.pod(al.exercises_cooldown_days);
                w.i32_vec(al.members);
            }
            std::vector<const CountryData *> ma_countries;
            for (const auto &ckv : countries) {
                if (!ckv.second.mil_access_with.empty()) ma_countries.push_back(&ckv.second);
            }
            w.pod(static_cast<uint16_t>(std::min<size_t>(ma_countries.size(), 512)));
            for (size_t i = 0; i < std::min<size_t>(ma_countries.size(), 512); ++i) {
                w.pod(ma_countries[i]->id);
                w.i32_vec(ma_countries[i]->mil_access_with);
            }
            // Active UN resolutions & international law status days
            w.pod(static_cast<uint16_t>(std::min<size_t>(un_resolutions.size(), 128)));
            for (size_t i = 0; i < std::min<size_t>(un_resolutions.size(), 128); ++i) {
                const auto &ur = un_resolutions[i];
                w.pod(ur.id); w.str(ur.type); w.pod(ur.target_cid); w.pod(ur.proposer_cid); w.pod(ur.secondary_cid);
                w.str(ur.title); w.str(ur.desc); w.str(ur.date_str);
                w.pod(ur.days_remaining); w.pod(ur.votes_for); w.pod(ur.votes_against); w.pod(ur.votes_abstain); w.pod(ur.active);
            }
            std::vector<const CountryData *> un_stat_c;
            for (const auto &ckv : countries) {
                const CountryData &c = ckv.second;
                if (c.un_sanctions_days > 0 || c.npt_isolation_days > 0 || c.nato_sanctions_days > 0 ||
                    c.csto_exercise_bonus_days > 0 || c.aggression_infamy >= 0.5) {
                    un_stat_c.push_back(&c);
                }
            }
            w.pod(static_cast<uint16_t>(std::min<size_t>(un_stat_c.size(), 256)));
            for (size_t i = 0; i < std::min<size_t>(un_stat_c.size(), 256); ++i) {
                const CountryData &c = *un_stat_c[i];
                w.pod(c.id);
                w.pod(static_cast<int16_t>(std::lround(c.aggression_infamy)));
                w.pod(static_cast<int16_t>(c.un_sanctions_days));
                w.pod(static_cast<int16_t>(c.npt_isolation_days));
                w.pod(static_cast<int16_t>(c.nato_sanctions_days));
                w.pod(static_cast<int16_t>(c.csto_exercise_bonus_days));
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
    }

    // 5. COMPACT MTU-SAFE GEO-ECONOMY DELTA (REPLACES 103KB MONOLITHIC RSUB_GEO_ECONOMY!)
    //    Only emitted when force_geo_if_dirty (every 60 ticks right before SyncBeacon, OR on player geo command)!
    if (force_geo_if_dirty) {
        geo_net_dirty = false;
        net_last_geo_version = geo_net_version;
        net_last_geo_day = total_sim_days;

        const auto &core_ids = get_strategic_core_commodity_ids();
        const size_t n_core = std::min<size_t>(core_ids.size(), 64);

        // 5a. RSUB_GEO_COUNTRIES: only changed active countries + only changed strategic stocks (12/pkt <= 850B ZSTD!)
        struct GeoStockDelta {
            uint8_t core_idx;
            int64_t stock, escrow, prod, cons, net, army_c, ind_c, trd_n, aid_n;
            uint8_t def_flag;
        };
        struct GeoCountryDelta {
            const CountryEcoProfile *e;
            std::vector<GeoStockDelta> changed_stocks;
        };
        std::vector<GeoCountryDelta> changed_eco;
        changed_eco.reserve(64);

        for (const CountryEcoProfile &e : country_eco) {
            if (!e.active) continue;
            uint64_t eh = 14695981039346656037ULL;
            eh = fnv_mix(eh, static_cast<uint64_t>(e.treasury_cents));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.domestic_credit_pool_cents));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.domestic_debt_cents));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.escrow_cash_cents));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.daily_net_cents));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.tax_rate_pct));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.mil_budget_pct));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.social_budget_pct));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.infra_rd_budget_pct));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.subsidy_pct));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.inflation_bps));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.credit_rating));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.financial_trust));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.global_trust));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.default_count));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.clearing_network_id));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.customs_union_id));
            eh = fnv_mix(eh, static_cast<uint64_t>(e.pipeline_level));
            eh = fnv_mix(eh, e.auto_import_deficit ? 1ULL : 0ULL);
            eh = fnv_mix(eh, e.fuel_deficit_active ? 1ULL : 0ULL);
            eh = fnv_mix(eh, static_cast<uint64_t>(e.storage_cap));
            for (size_t k = 0; k < n_core; ++k) {
                uint16_t cid = core_ids[k];
                eh = fnv_mix(eh, static_cast<uint64_t>(e.stock[cid]));
                eh = fnv_mix(eh, static_cast<uint64_t>(e.escrow_comm[cid]));
                eh = fnv_mix(eh, static_cast<uint64_t>(e.daily_net[cid]));
                eh = fnv_mix(eh, static_cast<uint64_t>(e.deficit_flags[cid]));
            }

            auto it = net_last_eco_hash.find(e.country_id);
            if (it == net_last_eco_hash.end() || it->second != eh) {
                bool had_prev = (net_last_eco_core_stocks.find(e.country_id) != net_last_eco_core_stocks.end());
                auto &prev_st = net_last_eco_core_stocks[e.country_id];
                auto &prev_es = net_last_eco_core_escrow[e.country_id];
                const bool send_all_core = !had_prev || is_human_controlled(e.country_id);
                GeoCountryDelta d{&e, {}};
                for (size_t k = 0; k < n_core; ++k) {
                    uint16_t cid = core_ids[k];
                    int64_t s = e.stock[cid];
                    int64_t es = e.escrow_comm[cid];
                    if (send_all_core || prev_st[k] != s || prev_es[k] != es) {
                        prev_st[k] = s;
                        prev_es[k] = es;
                        d.changed_stocks.push_back({
                            static_cast<uint8_t>(k), s, es,
                            e.daily_prod[cid], e.daily_cons[cid], e.daily_net[cid],
                            e.daily_army_cons[cid], e.daily_ind_cons[cid],
                            e.last_trade_comm_net[cid], e.last_aid_comm_net[cid],
                            e.deficit_flags[cid]
                        });
                    }
                }
                net_last_eco_hash[e.country_id] = eh;
                changed_eco.push_back(std::move(d));
            }
        }

        constexpr size_t MAX_ECO_PER_PKT = 10;
        for (size_t off = 0; off < changed_eco.size(); off += MAX_ECO_PER_PKT) {
            size_t cnt = std::min(MAX_ECO_PER_PKT, changed_eco.size() - off);
            MpBinW w;
            w.pod(RSUB_GEO_COUNTRIES);
            w.pod(sim_tick);
            w.pod(static_cast<uint16_t>(cnt));
            for (size_t i = 0; i < cnt; ++i) {
                const CountryEcoProfile &e = *changed_eco[off + i].e;
                w.pod(static_cast<int16_t>(e.country_id));
                w.pod(e.treasury_cents);
                w.pod(e.domestic_credit_pool_cents);
                w.pod(e.domestic_debt_cents);
                w.pod(e.escrow_cash_cents);
                w.pod(e.daily_tax_cents);
                w.pod(e.daily_trade_net_cents);
                w.pod(e.daily_budget_spend_cents);
                w.pod(e.daily_debt_service_cents);
                w.pod(e.daily_net_cents);
                w.pod(e.storage_cap);
                w.pod(static_cast<int8_t>(e.tax_rate_pct));
                w.pod(static_cast<int8_t>(e.mil_budget_pct));
                w.pod(static_cast<int8_t>(e.social_budget_pct));
                w.pod(static_cast<int8_t>(e.infra_rd_budget_pct));
                w.pod(static_cast<int8_t>(e.subsidy_pct));
                w.pod(static_cast<int16_t>(e.inflation_bps));
                w.pod(static_cast<int16_t>(e.credit_rating));
                w.pod(static_cast<int16_t>(e.financial_trust));
                w.pod(static_cast<int16_t>(e.global_trust));
                w.pod(static_cast<int16_t>(e.domestic_rate_bps));
                w.pod(static_cast<int16_t>(e.default_count));
                w.pod(static_cast<int16_t>(e.default_cooldown_days));
                w.pod(static_cast<int16_t>(e.clearing_network_id));
                w.pod(static_cast<int16_t>(e.customs_union_id));
                w.pod(static_cast<int16_t>(e.base_tariff_bps));
                w.pod(static_cast<int16_t>(e.transit_fee_bps));
                w.pod(static_cast<uint8_t>(e.pipeline_level));
                uint8_t bflags = (e.auto_import_deficit ? 1u : 0u) |
                                 (e.fuel_deficit_active ? 2u : 0u) |
                                 (e.fuel_air_grounded ? 4u : 0u);
                w.pod(bflags);
                w.pod(static_cast<uint8_t>(std::clamp(e.fuel_speed_pen_pct, 0, 100)));
                w.pod(static_cast<uint8_t>(std::clamp(e.fuel_combat_pen_pct, 0, 100)));
                w.pod(e.daily_food_base_prod);
                w.pod(e.daily_food_farm_prod);
                w.pod(e.daily_food_civ_cons);
                w.pod(e.daily_food_army_cons);
                w.pod(e.daily_food_ind_cons);
                const auto &cs = changed_eco[off + i].changed_stocks;
                w.pod(static_cast<uint8_t>(cs.size()));
                for (const auto &sd : cs) {
                    w.pod(sd.core_idx);
                    w.pod(sd.stock); w.pod(sd.escrow);
                    w.pod(sd.prod); w.pod(sd.cons); w.pod(sd.net);
                    w.pod(sd.army_c); w.pod(sd.ind_c); w.pod(sd.trd_n); w.pod(sd.aid_n);
                    w.pod(sd.def_flag);
                }
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }

        // 5b. RSUB_GEO_MARKET: 19 strategic spot prices ONLY when changed (~200B ZSTD)
        uint64_t mh = 14695981039346656037ULL;
        for (size_t k = 0; k < n_core; ++k) {
            mh = fnv_mix(mh, static_cast<uint64_t>(world_market.spot_price_cents[core_ids[k]]));
        }
        if (mh != net_last_market_hash) {
            net_last_market_hash = mh;
            MpBinW w;
            w.pod(RSUB_GEO_MARKET);
            w.pod(sim_tick);
            w.pod(static_cast<uint8_t>(n_core));
            for (size_t k = 0; k < n_core; ++k) {
                uint16_t cid = core_ids[k];
                w.pod(cid);
                w.pod(world_market.spot_price_cents[cid]);
                w.pod(world_market.prev_price_cents[cid]);
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }

        // 5c. RSUB_DIPLO_LEDGER_APPEND: incremental tail-only diplo_action_ledger sync (chunked 20/pkt <= 700B!)
        std::vector<const DiplomacyActionRecord *> new_ledger;
        for (const auto &rec : diplo_action_ledger) {
            if (rec.seq_id > net_last_diplo_ledger_seq) {
                new_ledger.push_back(&rec);
            }
        }
        if (!new_ledger.empty()) {
            net_last_diplo_ledger_seq = new_ledger.back()->seq_id;
            constexpr size_t MAX_LEDGER_PER_PKT = 20;
            for (size_t off = 0; off < new_ledger.size(); off += MAX_LEDGER_PER_PKT) {
                size_t cnt = std::min(MAX_LEDGER_PER_PKT, new_ledger.size() - off);
                MpBinW w;
                w.pod(RSUB_DIPLO_LEDGER_APPEND);
                w.pod(sim_tick);
                w.pod(static_cast<uint16_t>(cnt));
                for (size_t i = 0; i < cnt; ++i) w.pod(*new_ledger[off + i]);
                push_mtu_safe(w.buf.data(), w.buf.size());
            }
        }

        // 5d. RSUB_GEO_TABLES: contracts/loans/funds/sanctions/aid ONLY when changed (0 bytes during normal war!)
        uint64_t th = 14695981039346656037ULL;
        th = fnv_mix(th, static_cast<uint64_t>(trade_offers.size()));
        th = fnv_mix(th, static_cast<uint64_t>(trade_contracts.size()));
        for (const auto &tc : trade_contracts) {
            th = fnv_mix(th, static_cast<uint64_t>(tc.id));
            th = fnv_mix(th, static_cast<uint64_t>(tc.total_delivered_qty));
            th = fnv_mix(th, static_cast<uint64_t>(tc.total_paid_cents));
            th = fnv_mix(th, tc.active ? 1ULL : 0ULL);
        }
        th = fnv_mix(th, static_cast<uint64_t>(customs_unions.size()));
        th = fnv_mix(th, static_cast<uint64_t>(loan_contracts.size()));
        for (const auto &ln : loan_contracts) {
            th = fnv_mix(th, static_cast<uint64_t>(ln.id));
            th = fnv_mix(th, static_cast<uint64_t>(ln.remaining_principal_cents));
            th = fnv_mix(th, static_cast<uint64_t>(ln.status));
        }
        th = fnv_mix(th, static_cast<uint64_t>(foreign_deposits.size()));
        th = fnv_mix(th, static_cast<uint64_t>(frozen_assets.size()));
        for (const auto &fa : frozen_assets) {
            th = fnv_mix(th, static_cast<uint64_t>(fa.id));
            th = fnv_mix(th, static_cast<uint64_t>(fa.principal_amount));
            th = fnv_mix(th, static_cast<uint64_t>(fa.status));
        }
        th = fnv_mix(th, static_cast<uint64_t>(economic_funds.size()));
        for (const auto &fn : economic_funds) {
            th = fnv_mix(th, static_cast<uint64_t>(fn.id));
            th = fnv_mix(th, static_cast<uint64_t>(fn.cash_cents));
            th = fnv_mix(th, static_cast<uint64_t>(fn.gold_qty));
        }
        th = fnv_mix(th, static_cast<uint64_t>(sanction_packages.size()));
        th = fnv_mix(th, static_cast<uint64_t>(aid_requests.size()));
        for (const auto &ar : aid_requests) {
            th = fnv_mix(th, static_cast<uint64_t>(ar.id));
            th = fnv_mix(th, static_cast<uint64_t>(ar.status));
        }
        th = fnv_mix(th, static_cast<uint64_t>(security_guarantees.size()));
        th = fnv_mix(th, static_cast<uint64_t>(active_ultimatums.size()));
        for (const auto &u : active_ultimatums) {
            th = fnv_mix(th, static_cast<uint64_t>(u.id));
            th = fnv_mix(th, static_cast<uint64_t>(u.status));
        }
        th = fnv_mix(th, static_cast<uint64_t>(fear_memory_bonus.size()));
        th = fnv_mix(th, static_cast<uint64_t>(transfer_offers.size()));
        for (const auto &tf : transfer_offers) {
            th = fnv_mix(th, static_cast<uint64_t>(tf.id));
            th = fnv_mix(th, static_cast<uint64_t>(tf.status));
            th = fnv_mix(th, static_cast<uint64_t>(tf.commodity_qty));
            th = fnv_mix(th, static_cast<uint64_t>(tf.money_cents));
        }
        th = fnv_mix(th, static_cast<uint64_t>(pending_diplo_proposals.size()));
        for (const auto &pr : pending_diplo_proposals) {
            th = fnv_mix(th, static_cast<uint64_t>(pr.id));
            th = fnv_mix(th, static_cast<uint64_t>(pr.status));
        }

        if (th != net_last_geo_tables_hash) {
            net_last_geo_tables_hash = th;
            MpBinW w;
            w.pod(RSUB_GEO_TABLES);
            w.pod(sim_tick);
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
            w.pod(static_cast<uint32_t>(customs_unions.size()));
            for (const auto &cu : customs_unions) {
                w.pod(cu.id); w.str(cu.name); w.pod(cu.leader_id); w.pod(cu.external_tariff_bps); w.i32_vec(cu.members);
            }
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
            w.pod(static_cast<uint32_t>(aid_requests.size()));
            for (const auto &ar : aid_requests) {
                w.pod(ar.id); w.pod(ar.requester_id); w.pod(ar.recipient_id); w.pod(ar.aggressor_id);
                w.pod(ar.urgency); w.pod(ar.wanted_flags); w.pod(ar.wanted_commodity_id);
                w.pod(ar.wanted_commodity_qty); w.pod(ar.wanted_money_cents); w.pod(ar.wanted_divisions);
                w.pod(ar.created_day); w.pod(ar.expires_day); w.pod(ar.status); w.str(ar.reason_ru);
            }
            w.pod(static_cast<uint32_t>(security_guarantees.size()));
            for (const auto &g : security_guarantees) w.pod(g);
            w.pod(static_cast<uint32_t>(active_ultimatums.size()));
            for (const auto &u : active_ultimatums) {
                w.pod(u.id); w.pod(u.actor_id); w.pod(u.target_id); w.pod(u.demand_flags);
                w.pod(u.demand_money_cents); w.pod(u.demand_commodity_id); w.pod(u.demand_commodity_qty);
                w.i32_vec(u.demand_region_ids);
                w.pod(u.fear_at_issue); w.pod(u.demand_weight);
                w.pod(u.created_day); w.pod(u.expires_day); w.pod(u.status); w.str(u.summary_ru);
            }
            w.pod(static_cast<uint32_t>(ultimatum_cooldown_until_day.size()));
            for (const auto &kv : ultimatum_cooldown_until_day) { w.pod(kv.first); w.pod(kv.second); }
            w.pod(static_cast<uint32_t>(fear_memory_bonus.size()));
            for (const auto &kv : fear_memory_bonus) { w.pod(kv.first); w.pod(kv.second); }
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
            w.pod(static_cast<uint32_t>(pending_diplo_proposals.size()));
            for (const auto &pr : pending_diplo_proposals) {
                w.pod(pr.id); w.pod(pr.actor_id); w.pod(pr.target_id);
                w.str(pr.action_type); w.str(pr.extra); w.str(pr.summary_ru);
                w.pod(pr.created_day); w.pod(pr.expires_day); w.pod(pr.status);
            }
            push_mtu_safe(w.buf.data(), w.buf.size());
        }
    }

    // 6. RSUB_NUKE_EVENTS: Reliable nuclear detonation VFX & fallout zone plumes for MP clients!
    if (!net_nuke_detonations.empty()) {
        MpBinW w;
        w.pod(RSUB_NUKE_EVENTS);
        w.pod(sim_tick);
        const uint16_t dcnt = static_cast<uint16_t>(std::min<size_t>(net_nuke_detonations.size(), 32));
        w.pod(dcnt);
        for (uint16_t i = 0; i < dcnt; ++i) {
            w.pod(net_nuke_detonations[i]);
        }
        const uint16_t fcnt = static_cast<uint16_t>(std::min<size_t>(fallout_zones.size(), 64));
        w.pod(fcnt);
        for (uint16_t i = 0; i < fcnt; ++i) {
            w.pod(fallout_zones[i]);
        }
        net_nuke_detonations.clear();
        push_mtu_safe(w.buf.data(), w.buf.size());
    }

    // 7. RSUB_SANDBOX: Reliable authoritative Sandbox+ config sync when changed
    const uint64_t sbx_h = compute_sandbox_hash();
    if (sbx_h != net_last_sandbox_hash) {
        net_last_sandbox_hash = sbx_h;
        MpBinW w;
        w.pod(RSUB_SANDBOX);
        w.pod(sim_tick);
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
        push_mtu_safe(w.buf.data(), w.buf.size());
    }

    // 8. RSUB_WEATHER: Authoritative byte-delta planar ZSTD sync of WeatherGrid (emitted ONLY once per weather step — zero per-tick flood, 100% bit-exact!)
    if (weather_step_seq != net_last_weather_seq) {
        const int64_t pkts_before = packets.size();
        MpBinW w;
        w.pod(RSUB_WEATHER);
        w.pod(sim_tick);
        w.pod(world_hour);
        const uint8_t mode_b = net_weather_has_baseline ? 3u : 1u;
        w.pod(mode_b);
        w.pod(weather_step_seq);
        w.pod(weather_rng_state);
        const uint16_t fcnt = static_cast<uint16_t>(std::min<size_t>(weather_fronts.size(), 64));
        w.pod(fcnt);
        for (uint16_t i = 0; i < fcnt; ++i) {
            const WeatherFront &wf = weather_fronts[i];
            w.pod(wf.x); w.pod(wf.y); w.pod(wf.vx); w.pod(wf.vy);
            w.pod(wf.radius_x); w.pod(wf.radius_y);
            w.pod(wf.intensity); w.pod(wf.moisture_add);
            w.pod(wf.ttl_steps); w.pod(wf.kind);
        }
        if (mode_b == 3u) {
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].weather_type - net_last_weather_cells[static_cast<size_t>(i)].weather_type));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].cloud_q - net_last_weather_cells[static_cast<size_t>(i)].cloud_q));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].precip_q - net_last_weather_cells[static_cast<size_t>(i)].precip_q));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].temp_c) - static_cast<uint8_t>(net_last_weather_cells[static_cast<size_t>(i)].temp_c)));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].wind_x_q) - static_cast<uint8_t>(net_last_weather_cells[static_cast<size_t>(i)].wind_x_q)));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].wind_y_q) - static_cast<uint8_t>(net_last_weather_cells[static_cast<size_t>(i)].wind_y_q)));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].snow_q - net_last_weather_cells[static_cast<size_t>(i)].snow_q));
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(static_cast<uint8_t>(weather_cells[static_cast<size_t>(i)].mud_q - net_last_weather_cells[static_cast<size_t>(i)].mud_q));
        } else {
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].weather_type);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].cloud_q);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].precip_q);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].temp_c);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].wind_x_q);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].wind_y_q);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].snow_q);
            for (int32_t i = 0; i < WEATHER_CELLS; ++i) w.pod(weather_cells[static_cast<size_t>(i)].mud_q);
        }
        net_last_weather_seq = weather_step_seq;
        net_last_weather_cells = weather_cells;
        net_weather_has_baseline = true;
        net_weather_force_full = false;
        net_last_weather_day = total_sim_days;
        net_last_world_hour = world_hour;
        push_mtu_safe(w.buf.data(), w.buf.size());
        for (int64_t pi = pkts_before; pi < packets.size(); ++pi) {
            PackedByteArray pb = packets[pi];
            net_weather_bytes_sent += static_cast<uint64_t>(pb.size());
            net_weather_packets_sent++;
        }
    }

    return packets;
}

bool PixelWarSim::apply_reliable_sync_packet(const PackedByteArray &bytes) {
    if (bytes.is_empty() || !initialized) return false;
    PackedByteArray raw = mp_zstd_unpack(bytes);
    if (raw.is_empty()) return false;
    return apply_reliable_subpacket_raw(raw.ptr(), static_cast<size_t>(raw.size()));
}

bool PixelWarSim::apply_reliable_subpacket_raw(const uint8_t *raw_ptr, size_t raw_size) {
    if (!raw_ptr || raw_size < 9 || !initialized) return false;
    MpBinR r{raw_ptr, raw_size, 0, true};
    uint8_t sub = r.pod<uint8_t>();
    uint64_t pkt_tick = r.pod<uint64_t>();
    if (!r.ok) return false;
    if (pkt_tick > sim_tick) sim_tick = pkt_tick;

    if (sub == RSUB_CHUNKED) {
        uint32_t msg_id = r.pod<uint32_t>();
        uint16_t idx = r.pod<uint16_t>();
        uint16_t total = r.pod<uint16_t>();
        if (!r.ok || total == 0 || total > 1024 || idx >= total || r.pos >= r.size) return false;
        if (net_chunked_rx.size() > 32) net_chunked_rx.clear();
        auto &rx = net_chunked_rx[msg_id];
        if (rx.total_chunks != total) {
            rx.total_chunks = total;
            rx.received_chunks = 0;
            rx.parts.assign(total, {});
        }
        if (rx.parts[idx].empty()) {
            rx.parts[idx].assign(r.data + r.pos, r.data + r.size);
            rx.received_chunks++;
        }
        if (rx.received_chunks < rx.total_chunks) return true;
        size_t full_sz = 0;
        for (const auto &pt : rx.parts) full_sz += pt.size();
        PackedByteArray joined;
        joined.resize(static_cast<int64_t>(full_sz));
        size_t off = 0;
        for (const auto &pt : rx.parts) {
            if (!pt.empty()) {
                std::memcpy(joined.ptrw() + off, pt.data(), pt.size());
                off += pt.size();
            }
        }
        net_chunked_rx.erase(msg_id);
        PackedByteArray unpacked = mp_zstd_unpack(joined);
        if (unpacked.is_empty()) return false;
        return apply_reliable_subpacket_raw(unpacked.ptr(), static_cast<size_t>(unpacked.size()));
    }

    if (sub == RSUB_CELLS) {
        uint16_t cnt = r.pod<uint16_t>();
        bool any_owner_changed = false;
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            uint32_t sidx = r.pod<uint32_t>();
            uint16_t rlen = r.pod<uint16_t>();
            uint16_t own = r.pod<uint16_t>();
            uint8_t cf = r.pod<uint8_t>();
            uint8_t cap = r.pod<uint8_t>();
            uint8_t fl = r.pod<uint8_t>();
            if (!r.ok) break;
            for (uint16_t k = 0; k < rlen; ++k) {
                uint32_t idx = sidx + k;
                if (idx >= cell_owner.size()) break;
                const uint16_t old_own = cell_owner[idx];
                if (old_own != own) {
                    if (old_own > 0u) {
                        if (CountryData *oc = get_country_ptr(static_cast<int32_t>(old_own))) {
                            if (oc->current_cells > 0u) oc->current_cells--;
                        }
                        mark_country_label_dirty(static_cast<int32_t>(old_own));
                    }
                    if (own > 0u) {
                        if (CountryData *nc = get_country_ptr(static_cast<int32_t>(own))) {
                            nc->current_cells++;
                        }
                        mark_country_label_dirty(static_cast<int32_t>(own));
                    }
                    any_owner_changed = true;
                }
                cell_owner[idx] = own;
                cell_flags[idx] = cf;
                if (idx < cell_fallout_lvl.size()) cell_fallout_lvl[idx] = fl;
                if (cap > 0) {
                    active_captures[idx] = ActiveCapture{own, cap};
                    if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = cap;
                } else {
                    active_captures.erase(idx);
                    if (idx < cell_capture_prog.size()) cell_capture_prog[idx] = 0u;
                }
                mark_cell_dirty_local_only(idx, false);
            }
        }
        if (any_owner_changed) {
            supply_dirty = true;
            const uint64_t now_ms = sync_now_msec();
            if (labels_dirty_any && now_ms >= client_last_label_recompute_ms + 1200ULL) {
                client_last_label_recompute_ms = now_ms;
                recompute_dirty_country_labels(true);
            }
            if (now_ms >= client_last_supply_recompute_ms + 3500ULL) {
                client_last_supply_recompute_ms = now_ms;
                recompute_supply_encirclements();
                supply_dirty = false;
            }
        }
        return r.ok;
    }

    if (sub == RSUB_TERRITORY_OPS) {
        uint16_t cnt = r.pod<uint16_t>();
        if (!r.ok || cnt > 256u) return false;
        std::vector<NetTerritoryOp> ops;
        ops.reserve(cnt);
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            NetTerritoryOp op;
            uint8_t k = r.pod<uint8_t>();
            if (k < 1u || k > 5u) { r.ok = false; break; }
            op.kind = static_cast<NetTerrOpKind>(k);
            op.from_cid = r.pod<int32_t>();
            op.to_cid = r.pod<int32_t>();
            switch (op.kind) {
                case NetTerrOpKind::REGIONS_TRANSFER: {
                    uint16_t rn = r.pod<uint16_t>();
                    if (!r.ok || rn > 16384u) { r.ok = false; break; }
                    op.region_ids.resize(rn);
                    for (uint16_t j = 0; j < rn && r.ok; ++j) op.region_ids[j] = r.pod<uint16_t>();
                    break;
                }
                case NetTerrOpKind::POLYGON_TRANSFER: {
                    op.poly_x = r.f32_vec();
                    op.poly_y = r.f32_vec();
                    if (!r.ok || op.poly_x.size() != op.poly_y.size()) { r.ok = false; break; }
                    break;
                }
                case NetTerrOpKind::CIRCLE_PAINT: {
                    op.gx = r.pod<int32_t>();
                    op.gy = r.pod<int32_t>();
                    op.radius = r.pod<int32_t>();
                    break;
                }
                case NetTerrOpKind::RESTORE_CORE_BORDERS: {
                    uint32_t ovn = r.pod<uint32_t>();
                    if (!r.ok || ovn > 262144u) { r.ok = false; break; }
                    op.exact_overrides.resize(ovn);
                    for (uint32_t j = 0; j < ovn && r.ok; ++j) {
                        uint32_t idx = r.pod<uint32_t>();
                        uint16_t own = r.pod<uint16_t>();
                        op.exact_overrides[j] = {idx, own};
                    }
                    break;
                }
                case NetTerrOpKind::COUNTRY_ANNEX:
                default:
                    break;
            }
            if (r.ok) ops.push_back(std::move(op));
        }
        if (!r.ok) return false;
        for (const auto &op : ops) {
            apply_net_territory_op_local(op);
        }
        if (!ops.empty()) {
            init_country_cell_counts();
            recompute_country_aggregates();
            rebuild_country_neighbors();
            rebuild_diplo_matrix();
            scratch_sup_applied_lo.clear();
            recompute_supply_encirclements();
            supply_dirty = false;
            client_last_supply_recompute_ms = sync_now_msec();
            recompute_dirty_country_labels(true);
            client_last_label_recompute_ms = sync_now_msec();
            flush_nav_grid_updates();
            nav_version++;
            regions_version++;
            palette_dirty = true;
            flag_atlas_version++;
        }
        return true;
    }

    if (sub == RSUB_REGIONS) {
        uint16_t cnt = r.pod<uint16_t>();
        bool any_upd = false;
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            int32_t rid = r.pod<int32_t>();
            if (rid == 0) continue;
            int32_t own = r.pod<int32_t>();
            int32_t core_own = r.pod<int32_t>();
            bool is_cap = r.pod<bool>();
            int64_t pop = r.pod<int64_t>();
            int64_t hcap = r.pod<int64_t>();
            int32_t hdis = r.pod<int32_t>();
            int32_t civ = r.pod<int32_t>();
            int32_t mil = r.pod<int32_t>();
            int32_t dock = r.pod<int32_t>();
            int32_t pwr = r.pod<int32_t>();
            int32_t inf = r.pod<int32_t>();
            int32_t bnk = r.pod<int32_t>();
            int32_t aa = r.pod<int32_t>();
            int32_t shl = r.pod<int32_t>();
            int32_t sil = r.pod<int32_t>();
            int32_t oilw = r.pod<int32_t>();
            int32_t stlm = r.pod<int32_t>();
            int32_t tngm = r.pod<int32_t>();
            int32_t urnm = r.pod<int32_t>();
            int32_t frm = r.pod<int32_t>();
            if (r.ok && regions.count(rid)) {
                RegionData &reg = regions[rid];
                const bool bnk_changed = (reg.bunkers != bnk);
                const bool aa_changed = (reg.aa_batteries != aa);
                reg.owner_id = own; reg.core_owner_id = core_own; reg.is_capital = is_cap;
                reg.population = pop; reg.housing_capacity = hcap;
                reg.housing_districts = hdis; reg.civ_factories = civ; reg.mil_factories = mil;
                reg.dockyards = dock; reg.power_plants = pwr; reg.infrastructure = inf;
                reg.bunkers = bnk; reg.aa_batteries = aa; reg.shelters = shl;
                reg.nuclear_silos = sil; reg.oil_wells = oilw; reg.steel_mines = stlm;
                reg.tungsten_mines = tngm; reg.uranium_mines = urnm; reg.farms = frm;
                if (bnk_changed) paint_bunker_or_aa_in_region(rid, false, static_cast<uint8_t>(std::max(0, bnk)));
                if (aa_changed) paint_bunker_or_aa_in_region(rid, true, static_cast<uint8_t>(std::max(0, aa)));
                any_upd = true;
            }
        }
        if (any_upd) recompute_country_aggregates();
        return r.ok;
    }

    if (sub == RSUB_UNIT_LIFECYCLE) {
        uint16_t rem_cnt = r.pod<uint16_t>();
        for (uint16_t i = 0; i < rem_cnt && r.ok; ++i) {
            uint64_t uid = r.pod<uint64_t>();
            units.erase_id(uid);
        }
        uint16_t ups_cnt = r.pod<uint16_t>();
        for (uint16_t i = 0; i < ups_cnt && r.ok; ++i) {
            uint64_t uid = r.pod<uint64_t>();
            int32_t cid = r.pod<int32_t>();
            uint16_t tidx = r.pod<uint16_t>();
            std::string mname = r.str();
            uint8_t dom = r.pod<uint8_t>();
            float ux = r.pod<float>();
            float uy = r.pod<float>();
            float tx = r.pod<float>();
            float ty = r.pod<float>();
            float hp = r.pod<float>();
            float mhp = r.pod<float>();
            float sup = r.pod<float>();
            float org = r.pod<float>();
            int32_t gbid = r.pod<int32_t>();
            int32_t hbid = r.pod<int32_t>();
            uint64_t esid = r.pod<uint64_t>();
            uint8_t am = r.pod<uint8_t>();
            uint8_t nm = r.pod<uint8_t>();
            int32_t eown = r.pod<int32_t>();
            int32_t ehst = r.pod<int32_t>();
            uint8_t emod = r.pod<uint8_t>();
            bool surr = r.pod<bool>();
            int32_t pcnt = r.pod<int32_t>();
            uint8_t uflags = r.pod<uint8_t>();
            if (!r.ok) break;

            UnitData *existing = units.find_ptr(uid);
            if (existing) {
                const bool vis_state_changed = (existing->garrison_base_id != gbid) ||
                                               (existing->embarked_ship_id != esid) ||
                                               (existing->country_id != cid) ||
                                               ((uflags & 1u) != 0u);
                existing->country_id = cid;
                if (tidx < unit_catalog.size()) {
                    existing->type_id = unit_catalog[tidx].id;
                    existing->cached_type_code = unit_type_to_code(existing->type_id);
                }
                existing->model_name = std::move(mname);
                existing->domain = static_cast<int32_t>(dom);
                // Do not jump-overwrite smooth Ch 2 kinematics if this unit already receives live Ch 2 updates
                // unless it just transitioned garrison/embark/owner/border-relocation state!
                if (vis_state_changed || !render_unit_vis.find_ptr(uid)) {
                    existing->x = ux; existing->y = uy;
                    existing->target_x = tx; existing->target_y = ty;
                    if (vis_state_changed) {
                        render_unit_vis.erase_id(uid);
                    }
                }
                existing->hp = hp; existing->max_hp = mhp;
                existing->supply = sup; existing->org = org;
                existing->garrison_base_id = gbid;
                existing->heading_to_base_id = hbid;
                existing->embarked_ship_id = esid;
                existing->air_mission = am;
                existing->naval_mission = nm;
                existing->expeditionary_owner_id = eown;
                existing->expeditionary_host_id = ehst;
                existing->expeditionary_mode = emod;
                existing->surrogate_built = surr;
                existing->personnel_count = pcnt;
            } else {
                UnitData u;
                u.id = uid;
                u.country_id = cid;
                u.type_id = (tidx < unit_catalog.size()) ? unit_catalog[tidx].id : "infantry";
                u.model_name = std::move(mname);
                u.domain = static_cast<int32_t>(dom);
                u.x = ux; u.y = uy;
                u.target_x = tx; u.target_y = ty;
                u.hp = hp; u.max_hp = mhp;
                u.supply = sup; u.org = org;
                u.garrison_base_id = gbid;
                u.heading_to_base_id = hbid;
                u.embarked_ship_id = esid;
                u.air_mission = am;
                u.naval_mission = nm;
                u.expeditionary_owner_id = eown;
                u.expeditionary_host_id = ehst;
                u.expeditionary_mode = emod;
                u.surrogate_built = surr;
                u.personnel_count = pcnt;
                init_unit_combat_stats(u);
                u.personnel_count = pcnt;
                units.insert_or_assign(std::move(u));
            }
        }
        render_kinematics_version++;
        return r.ok;
    }

    if (sub == RSUB_COUNTRIES_AND_QUEUES) {
        total_sim_days = r.pod<int32_t>();
        game_year = r.pod<int32_t>();
        game_month = r.pod<int32_t>();
        game_day = r.pod<int32_t>();
        world_hour = static_cast<uint8_t>(r.pod<uint8_t>() % 24u);
        next_unit_id = r.pod<uint64_t>();
        active_random_seed = r.pod<int32_t>();
        uint16_t cnt = r.pod<uint16_t>();
        bool diplo_changed = false;
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            int32_t cid = r.pod<int32_t>();
            uint8_t cflags = r.pod<uint8_t>();
            bool alive = r.pod<bool>();
            double tr = r.pod<double>();
            int64_t pop = r.pod<int64_t>();
            int64_t mp = r.pod<int64_t>();
            int64_t pmob = r.pod<int64_t>();
            int32_t mdays = r.pod<int32_t>();
            double stab = r.pod<double>();
            double hap = r.pod<double>();
            int32_t nt = r.pod<int32_t>();
            int32_t ns = r.pod<int32_t>();
            auto wars = r.i32_vec();
            double oil = r.pod<double>();
            double stl = r.pod<double>();
            double tng = r.pod<double>();
            double urn = r.pod<double>();
            double food = r.pod<double>();
            double pwr = r.pod<double>();
            double pp = r.pod<double>();
            double dinc = r.pod<double>();
            std::string arid = r.str();
            std::string arby = r.str();
            double rprog = r.pod<double>();
            std::vector<std::string> ctechs;
            std::vector<std::string> rqueue;
            if (cflags & 1u) {
                ctechs = r.str_vec();
                rqueue = r.str_vec();
            }
            int32_t alid = r.pod<int32_t>();
            int32_t ovid = r.pod<int32_t>();
            double mti = r.pod<double>();
            int32_t atr = r.pod<int32_t>();
            std::string p_name, p_cap, p_lead, p_curn, p_curc, p_bon, p_gov, p_fl, p_fe, p_ctag;
            uint32_t p_col = 0, p_fc1 = 0, p_fc2 = 0, p_fc3 = 0, p_fec = 0xFACC15u;
            bool p_hcf = false, p_feo = true, p_mfo = false;
            float p_cx = 0.0f, p_cy = 0.0f, p_fes = 1.0f, p_fex = 0.5f, p_fey = 0.5f;
            uint8_t p_am = 1u;
            int32_t p_cmcd = 0, p_consc = 0, p_tax = 0;
            uint32_t p_scells = 0;
            if (cflags & 2u) {
                p_name = r.str(); p_cap = r.str(); p_lead = r.str();
                p_curn = r.str(); p_curc = r.str(); p_bon = r.str(); p_gov = r.str();
                p_col = r.pod<uint32_t>(); p_fl = r.str();
                p_fc1 = r.pod<uint32_t>(); p_fc2 = r.pod<uint32_t>(); p_fc3 = r.pod<uint32_t>();
                p_fe = r.str();
                p_fec = r.pod<uint32_t>(); p_feo = r.pod<bool>();
                p_fes = r.pod<float>(); p_fex = r.pod<float>(); p_fey = r.pod<float>();
                p_mfo = r.pod<bool>(); p_am = r.pod<uint8_t>();
                p_hcf = r.pod<bool>(); p_ctag = r.str();
                p_cx = r.pod<float>(); p_cy = r.pod<float>(); p_cmcd = r.pod<int32_t>();
                p_consc = r.pod<int32_t>(); p_tax = r.pod<int32_t>(); p_scells = r.pod<uint32_t>();
            }
            if (r.ok && countries.count(cid)) {
                CountryData &c = countries[cid];
                const bool alive_chg = (c.alive != alive);
                c.alive = alive; c.total_population = pop; c.manpower = mp;
                c.pending_mobilization = pmob; c.mobilization_days_left = mdays;
                c.stability = stab; c.happiness = hap; c.nukes_tactical = nt; c.nukes_strategic = ns;
                if (c.wars_with != wars || c.alliance_id != alid || c.overlord_id != ovid) {
                    palette_dirty = true;
                    diplo_changed = true;
                }
                if (alive_chg) {
                    palette_dirty = true;
                    flag_atlas_version++;
                    mark_country_label_dirty(cid);
                }
                for (int32_t nw : wars) {
                    if (c.war_started_tick.find(nw) == c.war_started_tick.end()) {
                        c.war_started_tick[nw] = sim_tick;
                    }
                }
                c.wars_with = std::move(wars);
                // Keep country_eco as single authoritative source of truth for treasury/resources!
                if (!geo_economy_initialized || !get_eco_ptr(cid)) {
                    c.treasury = tr;
                    c.res_oil = oil; c.res_steel = stl; c.res_tungsten = tng; c.res_uranium = urn;
                    c.res_food = food; c.daily_income = dinc;
                } else {
                    sync_country_legacy_from_eco(cid);
                }
                c.res_power = pwr; c.political_power = pp;
                c.active_research_id = std::move(arid); c.active_research_by = std::move(arby);
                c.research_progress = rprog;
                if (cflags & 1u) {
                    c.completed_techs = std::move(ctechs);
                    c.research_queue = std::move(rqueue);
                }
                c.alliance_id = alid; c.overlord_id = ovid;
                c.cached_maritime_trade_income = mti; c.cached_active_trade_routes = atr;
                if (cflags & 2u) {
                    bool fl_chg = (c.flag_layout != p_fl || c.flag_c1 != p_fc1 || c.flag_c2 != p_fc2 ||
                                   c.flag_c3 != p_fc3 || c.flag_emblem != p_fe || c.flag_emblem_color != p_fec ||
                                   c.flag_emblem_outline != p_feo || std::abs(c.flag_emblem_scale - p_fes) > 0.005f ||
                                   std::abs(c.flag_emblem_pos_x - p_fex) > 0.005f || std::abs(c.flag_emblem_pos_y - p_fey) > 0.005f ||
                                   c.map_flag_overlay != p_mfo || c.has_custom_flag != p_hcf);
                    bool lbl_chg = (c.name != p_name || c.capital_name != p_cap || c.color_rgb != p_col ||
                                    c.cosmetic_tag != p_ctag || std::abs(c.cap_x - p_cx) > 0.05f || std::abs(c.cap_y - p_cy) > 0.05f);
                    c.name = std::move(p_name); c.capital_name = std::move(p_cap); c.leader_name = std::move(p_lead);
                    c.currency_name = std::move(p_curn); c.currency_code = std::move(p_curc); c.bonus_text = std::move(p_bon);
                    c.government = std::move(p_gov); c.color_rgb = p_col;
                    c.flag_layout = std::move(p_fl); c.flag_c1 = p_fc1; c.flag_c2 = p_fc2; c.flag_c3 = p_fc3;
                    c.flag_emblem = std::move(p_fe); c.flag_emblem_color = p_fec; c.flag_emblem_outline = p_feo;
                    c.flag_emblem_scale = std::clamp(p_fes, 0.50f, 1.60f);
                    c.flag_emblem_pos_x = std::clamp(p_fex, 0.18f, 0.82f);
                    c.flag_emblem_pos_y = std::clamp(p_fey, 0.22f, 0.78f);
                    c.map_flag_overlay = p_mfo;
                    c.attack_mode = std::min<uint8_t>(p_am, 3u);
                    c.has_custom_flag = p_hcf; c.cosmetic_tag = std::move(p_ctag);
                    c.cap_x = p_cx; c.cap_y = p_cy; c.capital_move_cooldown_days = p_cmcd;
                    c.conscription_law = p_consc; c.tax_law = p_tax; c.starting_cells = p_scells;
                    palette_dirty = true;
                    if (fl_chg || lbl_chg) flag_atlas_version++;
                    if (lbl_chg) {
                        mark_country_label_dirty(cid);
                        label_layout_version++;
                    }
                }
            }
        }
        if (diplo_changed) {
            rebuild_diplo_matrix();
            supply_dirty = true;
        }
        if (labels_dirty_any || labels_dirty_all) {
            recompute_dirty_country_labels(true);
        }

        uint8_t ext_flags = r.pod<uint8_t>();
        if (r.ok && (ext_flags & 1u)) {
            next_unit_prod_id = r.pod<int32_t>();
            uint16_t uqn = r.pod<uint16_t>();
            unit_production_queue.clear();
            for (uint16_t i = 0; i < uqn && r.ok; ++i) {
                UnitProductionOrder o;
                o.id = r.pod<int32_t>(); o.country_id = r.pod<int32_t>(); o.region_id = r.pod<int32_t>();
                o.unit_type = r.str(); o.variant_name = r.str();
                o.days_left = r.pod<int32_t>(); o.total_days = r.pod<int32_t>(); o.surrogate_built = r.pod<bool>();
                unit_production_queue.push_back(std::move(o));
            }
            next_construction_id = r.pod<int32_t>();
            uint16_t cqn = r.pod<uint16_t>();
            construction_queue.clear();
            for (uint16_t i = 0; i < cqn && r.ok; ++i) {
                ConstructionOrder o;
                o.id = r.pod<int32_t>(); o.country_id = r.pod<int32_t>(); o.region_id = r.pod<int32_t>();
                o.building_type = r.str(); o.started_by = r.str();
                o.count = r.pod<int32_t>(); o.days_left = r.pod<int32_t>(); o.total_days = r.pod<int32_t>();
                construction_queue.push_back(std::move(o));
            }
        }
        if (r.ok && (ext_flags & 2u)) {
            uint16_t bn = r.pod<uint16_t>();
            military_bases.clear();
            bases_cache_dirty = true;
            bases_version++;
            for (uint16_t i = 0; i < bn && r.ok; ++i) {
                MilitaryBaseData mb;
                mb.id = r.pod<int32_t>(); mb.owner_id = r.pod<int32_t>();
                mb.host_country_id = r.pod<int32_t>(); mb.region_id = r.pod<int32_t>();
                mb.name = r.str(); mb.built_by = r.str();
                mb.x = r.pod<float>(); mb.y = r.pod<float>();
                mb.level = r.pod<int32_t>(); mb.fort_level = r.pod<int32_t>(); mb.aa_level = r.pod<int32_t>();
                mb.supply_stock = r.pod<float>(); mb.build_days_left = r.pod<int32_t>(); mb.total_build_days = r.pod<int32_t>();
                military_bases[mb.id] = std::move(mb);
            }
        }
        if (r.ok && (ext_flags & 4u)) {
            uint16_t ln = r.pod<uint16_t>();
            lasso_orders.clear();
            for (uint16_t i = 0; i < ln && r.ok; ++i) {
                LassoOrder o;
                o.id = r.pod<int32_t>(); o.country_id = r.pod<int32_t>();
                o.arrow_mode = r.pod<bool>(); o.active = r.pod<bool>(); o.attack_mode = std::min<uint8_t>(r.pod<uint8_t>(), 3u);
                o.poly_x = r.f32_vec(); o.poly_y = r.f32_vec();
                lasso_orders[o.id] = std::move(o);
            }
        }
        return r.ok;
    }

    if (sub == RSUB_GEO_ECONOMY) {
        size_t p = r.pos;
        return deserialize_geo_economy_v10(r.data, r.size, p);
    }

    if (sub == RSUB_GEO_COUNTRIES) {
        const auto &core_ids = get_strategic_core_commodity_ids();
        const size_t n_core = std::min<size_t>(core_ids.size(), 64);
        uint16_t cnt = r.pod<uint16_t>();
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            int32_t cid = static_cast<int32_t>(r.pod<int16_t>());
            int64_t tr = r.pod<int64_t>();
            int64_t cpool = r.pod<int64_t>();
            int64_t debt = r.pod<int64_t>();
            int64_t esc = r.pod<int64_t>();
            int64_t dtax = r.pod<int64_t>();
            int64_t dtrd = r.pod<int64_t>();
            int64_t dbud = r.pod<int64_t>();
            int64_t dds = r.pod<int64_t>();
            int64_t dnet = r.pod<int64_t>();
            int64_t scap = r.pod<int64_t>();
            int32_t tax = static_cast<int32_t>(r.pod<int8_t>());
            int32_t mil = static_cast<int32_t>(r.pod<int8_t>());
            int32_t soc = static_cast<int32_t>(r.pod<int8_t>());
            int32_t inf = static_cast<int32_t>(r.pod<int8_t>());
            int32_t subp = static_cast<int32_t>(r.pod<int8_t>());
            int32_t infl = static_cast<int32_t>(r.pod<int16_t>());
            int32_t crat = static_cast<int32_t>(r.pod<int16_t>());
            int32_t ftr = static_cast<int32_t>(r.pod<int16_t>());
            int32_t gtr = static_cast<int32_t>(r.pod<int16_t>());
            int32_t drat = static_cast<int32_t>(r.pod<int16_t>());
            int32_t dcnt = static_cast<int32_t>(r.pod<int16_t>());
            int32_t dcd = static_cast<int32_t>(r.pod<int16_t>());
            int32_t clr = static_cast<int32_t>(r.pod<int16_t>());
            int32_t cu = static_cast<int32_t>(r.pod<int16_t>());
            int32_t btar = static_cast<int32_t>(r.pod<int16_t>());
            int32_t tfee = static_cast<int32_t>(r.pod<int16_t>());
            int32_t plvl = static_cast<int32_t>(r.pod<uint8_t>());
            uint8_t bflags = r.pod<uint8_t>();
            int32_t fsp = static_cast<int32_t>(r.pod<uint8_t>());
            int32_t fcp = static_cast<int32_t>(r.pod<uint8_t>());
            int64_t dfb = r.pod<int64_t>();
            int64_t dff = r.pod<int64_t>();
            int64_t dfc = r.pod<int64_t>();
            int64_t dfa = r.pod<int64_t>();
            int64_t dfi = r.pod<int64_t>();
            uint8_t nst = r.pod<uint8_t>();

            CountryEcoProfile *ep = (cid > 0 && static_cast<size_t>(cid) < country_eco.size())
                ? &country_eco[static_cast<size_t>(cid)] : nullptr;
            if (r.ok && ep && ep->active) {
                ep->treasury_cents = tr;
                ep->domestic_credit_pool_cents = cpool;
                ep->domestic_debt_cents = debt;
                ep->escrow_cash_cents = esc;
                ep->daily_tax_cents = dtax;
                ep->daily_trade_net_cents = dtrd;
                ep->daily_budget_spend_cents = dbud;
                ep->daily_debt_service_cents = dds;
                ep->daily_net_cents = dnet;
                ep->storage_cap = scap;
                ep->tax_rate_pct = tax;
                ep->mil_budget_pct = mil;
                ep->social_budget_pct = soc;
                ep->infra_rd_budget_pct = inf;
                ep->subsidy_pct = subp;
                ep->inflation_bps = infl;
                ep->credit_rating = crat;
                ep->financial_trust = ftr;
                ep->global_trust = gtr;
                ep->domestic_rate_bps = drat;
                ep->default_count = dcnt;
                ep->default_cooldown_days = dcd;
                ep->clearing_network_id = clr;
                ep->customs_union_id = cu;
                ep->base_tariff_bps = btar;
                ep->transit_fee_bps = tfee;
                ep->pipeline_level = plvl;
                ep->auto_import_deficit = (bflags & 1u) != 0u;
                ep->fuel_deficit_active = (bflags & 2u) != 0u;
                ep->fuel_air_grounded = (bflags & 4u) != 0u;
                ep->fuel_speed_pen_pct = fsp;
                ep->fuel_combat_pen_pct = fcp;
                ep->daily_food_base_prod = dfb;
                ep->daily_food_farm_prod = dff;
                ep->daily_food_civ_cons = dfc;
                ep->daily_food_army_cons = dfa;
                ep->daily_food_ind_cons = dfi;
            }
            for (uint8_t s = 0; s < nst && r.ok; ++s) {
                uint8_t k = r.pod<uint8_t>();
                int64_t sv = r.pod<int64_t>();
                int64_t ev = r.pod<int64_t>();
                int64_t pv = r.pod<int64_t>();
                int64_t cv = r.pod<int64_t>();
                int64_t nv = r.pod<int64_t>();
                int64_t av = r.pod<int64_t>();
                int64_t iv = r.pod<int64_t>();
                int64_t tv = r.pod<int64_t>();
                int64_t aiv = r.pod<int64_t>();
                uint8_t df = r.pod<uint8_t>();
                if (r.ok && ep && ep->active && k < n_core) {
                    uint16_t com_id = core_ids[k];
                    ep->stock[com_id] = sv;
                    ep->escrow_comm[com_id] = ev;
                    ep->daily_prod[com_id] = pv;
                    ep->daily_cons[com_id] = cv;
                    ep->daily_net[com_id] = nv;
                    ep->daily_army_cons[com_id] = av;
                    ep->daily_ind_cons[com_id] = iv;
                    ep->last_trade_comm_net[com_id] = tv;
                    ep->last_aid_comm_net[com_id] = aiv;
                    ep->deficit_flags[com_id] = df;
                }
            }
            if (r.ok && ep && ep->active) {
                sync_country_legacy_from_eco(cid);
            }
        }
        return r.ok;
    }

    if (sub == RSUB_GEO_MARKET) {
        uint8_t n = r.pod<uint8_t>();
        for (uint8_t i = 0; i < n && r.ok; ++i) {
            uint16_t cid = r.pod<uint16_t>();
            int64_t sp = r.pod<int64_t>();
            int64_t pp = r.pod<int64_t>();
            if (r.ok && cid < COMMODITY_COUNT) {
                world_market.spot_price_cents[cid] = sp;
                world_market.prev_price_cents[cid] = pp;
            }
        }
        return r.ok;
    }

    if (sub == RSUB_DIPLO_LEDGER_APPEND) {
        uint16_t cnt = r.pod<uint16_t>();
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            DiplomacyActionRecord rec = r.pod<DiplomacyActionRecord>();
            if (r.ok && (diplo_action_ledger.empty() || rec.seq_id > diplo_action_ledger.back().seq_id)) {
                diplo_action_ledger.push_back(rec);
                if (diplo_action_ledger.size() > 4096) {
                    diplo_action_ledger.erase(diplo_action_ledger.begin(), diplo_action_ledger.begin() + 512);
                }
            }
        }
        return r.ok;
    }

    if (sub == RSUB_GEO_TABLES) {
        trade_offers.clear();
        uint32_t ofn = r.pod<uint32_t>();
        if (r.ok && ofn < 16384) {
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
        }
        trade_contracts.clear();
        uint32_t tcn = r.pod<uint32_t>();
        if (r.ok && tcn < 16384) {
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
                if (r.ok && wpn < 1024) {
                    tc.corridor_waypoints.reserve(wpn);
                    for (uint32_t j = 0; j < wpn && r.ok; ++j) {
                        float wx = r.pod<float>(); float wy = r.pod<float>();
                        tc.corridor_waypoints.emplace_back(wx, wy);
                    }
                }
                tc.cargo_in_transit_qty = r.pod<int64_t>(); tc.prepaid_escrow_cents = r.pod<int64_t>();
                tc.active = r.pod<bool>(); tc.paused_blocked = r.pod<bool>(); tc.block_reason = r.str();
                tc.total_delivered_qty = r.pod<int64_t>(); tc.total_paid_cents = r.pod<int64_t>();
                tc.gray_detection_heat = r.pod<int32_t>();
                trade_contracts.push_back(std::move(tc));
            }
        }
        customs_unions.clear();
        uint32_t cun = r.pod<uint32_t>();
        if (r.ok && cun < 1024) {
            for (uint32_t i = 0; i < cun && r.ok; ++i) {
                CustomsUnion cu;
                cu.id = r.pod<int32_t>(); cu.name = r.str(); cu.leader_id = r.pod<int32_t>();
                cu.external_tariff_bps = r.pod<int32_t>(); cu.members = r.i32_vec();
                customs_unions.push_back(std::move(cu));
            }
        }
        loan_contracts.clear();
        uint32_t lnn = r.pod<uint32_t>();
        if (r.ok && lnn < 16384) {
            loan_contracts.resize(lnn);
            for (uint32_t i = 0; i < lnn && r.ok; ++i) loan_contracts[i] = r.pod<LoanContract>();
        }
        foreign_deposits.clear();
        uint32_t fdn = r.pod<uint32_t>();
        if (r.ok && fdn < 16384) {
            foreign_deposits.resize(fdn);
            for (uint32_t i = 0; i < fdn && r.ok; ++i) foreign_deposits[i] = r.pod<ForeignReserveDeposit>();
        }
        frozen_assets.clear();
        uint32_t fan = r.pod<uint32_t>();
        if (r.ok && fan < 16384) {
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
        }
        economic_funds.clear();
        uint32_t fnn = r.pod<uint32_t>();
        if (r.ok && fnn < 4096) {
            economic_funds.reserve(fnn);
            for (uint32_t i = 0; i < fnn && r.ok; ++i) {
                EconomicFund fn;
                fn.id = r.pod<int32_t>(); fn.name = r.str(); fn.kind = r.pod<FundKind>();
                fn.owner_id = r.pod<int32_t>(); fn.alliance_id = r.pod<int32_t>();
                fn.strategy = r.pod<FundStrategy>(); fn.custodian_hub_id = r.pod<int32_t>();
                fn.cash_cents = r.pod<int64_t>(); fn.gold_qty = r.pod<int64_t>();
                fn.auto_contrib_bps = r.pod<int32_t>(); fn.voting_mode = r.pod<uint8_t>();
                uint32_t msn = r.pod<uint32_t>();
                if (r.ok && msn < 1024) {
                    fn.members.resize(msn);
                    for (uint32_t j = 0; j < msn && r.ok; ++j) fn.members[j] = r.pod<FundMemberShare>();
                }
                uint32_t prn = r.pod<uint32_t>();
                if (r.ok && prn < 1024) {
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
                }
                economic_funds.push_back(std::move(fn));
            }
        }
        sanction_packages.clear();
        uint32_t spn = r.pod<uint32_t>();
        if (r.ok && spn < 16384) {
            sanction_packages.resize(spn);
            for (uint32_t i = 0; i < spn && r.ok; ++i) sanction_packages[i] = r.pod<SanctionPackage>();
        }
        aid_requests.clear();
        uint32_t arn = r.pod<uint32_t>();
        if (r.ok && arn < 8192) {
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
        }
        security_guarantees.clear();
        uint32_t sgn = r.pod<uint32_t>();
        if (r.ok && sgn < 8192) {
            security_guarantees.resize(sgn);
            for (uint32_t i = 0; i < sgn && r.ok; ++i) security_guarantees[i] = r.pod<SecurityGuarantee>();
        }
        active_ultimatums.clear();
        uint32_t uln = r.pod<uint32_t>();
        if (r.ok && uln < 4096) {
            active_ultimatums.reserve(uln);
            for (uint32_t i = 0; i < uln && r.ok; ++i) {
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
        }
        ultimatum_cooldown_until_day.clear();
        uint32_t cdn = r.pod<uint32_t>();
        if (r.ok && cdn < 16384) {
            for (uint32_t i = 0; i < cdn && r.ok; ++i) {
                uint64_t k = r.pod<uint64_t>();
                int32_t v = r.pod<int32_t>();
                ultimatum_cooldown_until_day[k] = v;
            }
        }
        fear_memory_bonus.clear();
        uint32_t fbn = r.pod<uint32_t>();
        if (r.ok && fbn < 16384) {
            for (uint32_t i = 0; i < fbn && r.ok; ++i) {
                uint64_t k = r.pod<uint64_t>();
                int32_t v = r.pod<int32_t>();
                fear_memory_bonus[k] = v;
            }
        }
        transfer_offers.clear();
        uint32_t tfn = r.pod<uint32_t>();
        if (r.ok && tfn < 4096) {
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
        }
        pending_diplo_proposals.clear();
        if (r.ok && r.pos + sizeof(uint32_t) <= r.size) {
            uint32_t dpn = r.pod<uint32_t>();
            if (r.ok && dpn < 4096u) {
                pending_diplo_proposals.reserve(dpn);
                for (uint32_t i = 0; i < dpn && r.ok; ++i) {
                    PendingDiploProposal pr;
                    pr.id = r.pod<int32_t>(); pr.actor_id = r.pod<int32_t>(); pr.target_id = r.pod<int32_t>();
                    pr.action_type = r.str(); pr.extra = r.str(); pr.summary_ru = r.str();
                    pr.created_day = r.pod<int32_t>(); pr.expires_day = r.pod<int32_t>(); pr.status = r.pod<uint8_t>();
                    pending_diplo_proposals.push_back(std::move(pr));
                }
            }
        }
        return r.ok;
    }

    if (sub == RSUB_NUKE_EVENTS) {
        uint16_t dcnt = r.pod<uint16_t>();
        for (uint16_t i = 0; i < dcnt && r.ok; ++i) {
            NukeDetonationEvent nev = r.pod<NukeDetonationEvent>();
            if (r.ok && pending_nuke_detonations.size() < 48) {
                pending_nuke_detonations.push_back(nev);
            }
        }
        uint16_t fcnt = r.pod<uint16_t>();
        if (r.ok && fcnt <= 64) {
            fallout_zones.clear();
            fallout_zones.reserve(fcnt);
            for (uint16_t i = 0; i < fcnt && r.ok; ++i) {
                FalloutZone fz = r.pod<FalloutZone>();
                if (r.ok) fallout_zones.push_back(fz);
            }
        }
        return r.ok;
    }

    if (sub == RSUB_SANDBOX) {
        SandboxSettings ns;
        ns.enabled = r.pod<bool>();
        ns.mp_permission = r.pod<uint8_t>();
        ns.forbid_tools_in_combat = r.pod<bool>();
        ns.infinite_treasury = r.pod<bool>();
        ns.start_economy_mult = r.pod<float>();
        ns.infinite_resources = r.pod<bool>();
        ns.disable_famine = r.pod<bool>();
        ns.disable_inflation_defaults = r.pod<bool>();
        ns.instant_build = r.pod<bool>();
        ns.instant_train = r.pod<bool>();
        ns.unlimited_supply_cap = r.pod<bool>();
        ns.infinite_manpower = r.pod<bool>();
        ns.free_army_upkeep = r.pod<bool>();
        ns.research_speed_mult = r.pod<float>();
        ns.unlock_all_techs = r.pod<bool>();
        ns.infinite_nukes = r.pod<bool>();
        ns.bypass_nuke_reqs = r.pod<bool>();
        ns.disable_abm_intercept = r.pod<bool>();
        ns.fallout_mode = r.pod<uint8_t>();
        ns.passive_ai = r.pod<bool>();
        ns.disable_infamy_sanctions = r.pod<bool>();
        ns.disable_diplo_cooldowns = r.pod<bool>();
        ns.allow_country_switch = r.pod<bool>();
        bool sm_app = r.pod<bool>();
        if (r.ok) {
            sandbox = ns;
            sandbox_start_mult_applied = sm_app;
            net_last_sandbox_hash = compute_sandbox_hash();
        }
        return r.ok;
    }

    if (sub == RSUB_WARS_AND_ALLIANCES) {
        std::unordered_map<int32_t, WarRecord> next_wars;
        uint16_t wn = r.pod<uint16_t>();
        for (uint16_t i = 0; i < wn && r.ok; ++i) {
            WarRecord wr;
            wr.id = r.pod<int32_t>();
            wr.name = r.str();
            wr.war_goal = r.str();
            wr.started_tick = r.pod<uint64_t>();
            wr.started_date = r.str();
            wr.active = r.pod<bool>();
            uint16_t an = r.pod<uint16_t>();
            for (uint16_t k = 0; k < an && r.ok; ++k) {
                WarParticipant p;
                p.country_id = r.pod<int32_t>(); p.join_reason = r.str();
                p.manpower_lost = r.pod<int64_t>(); p.equipment_lost = r.pod<int32_t>(); p.divisions_lost = r.pod<int32_t>();
                wr.attackers.push_back(std::move(p));
            }
            uint16_t dn = r.pod<uint16_t>();
            for (uint16_t k = 0; k < dn && r.ok; ++k) {
                WarParticipant p;
                p.country_id = r.pod<int32_t>(); p.join_reason = r.str();
                p.manpower_lost = r.pod<int64_t>(); p.equipment_lost = r.pod<int32_t>(); p.divisions_lost = r.pod<int32_t>();
                wr.defenders.push_back(std::move(p));
            }
            uint16_t cn = r.pod<uint16_t>();
            for (uint16_t k = 0; k < cn && r.ok; ++k) {
                int32_t rid = r.pod<int32_t>();
                int32_t ctrl = r.pod<int32_t>();
                wr.captured_city_controllers[rid] = ctrl;
            }
            wr.goal_data.type = static_cast<WarGoalType>(std::min<uint8_t>(r.pod<uint8_t>(), 4u));
            wr.goal_data.status = static_cast<WarGoalStatus>(std::min<uint8_t>(r.pod<uint8_t>(), 2u));
            wr.goal_data.attacker_id = r.pod<int32_t>();
            wr.goal_data.defender_id = r.pod<int32_t>();
            wr.goal_data.beneficiary_id = r.pod<int32_t>();
            wr.goal_data.war_goal_progress = r.pod<float>();
            wr.goal_data.required_warscore = r.pod<int32_t>();
            wr.goal_data.goal_held_by_attacker = r.pod<bool>();
            wr.goal_data.target_region_ids = r.i32_vec();
            auto oit = active_wars.find(wr.id);
            if (oit != active_wars.end()) {
                wr.cell_orig_owner = std::move(oit->second.cell_orig_owner);
            }
            next_wars[wr.id] = std::move(wr);
        }
        uint16_t rpn = r.pod<uint16_t>();
        std::vector<ActiveReparationPact> next_reps;
        next_reps.reserve(rpn);
        for (uint16_t i = 0; i < rpn && r.ok; ++i) {
            ActiveReparationPact rp;
            rp.id = r.pod<int32_t>();
            rp.payer_id = r.pod<int32_t>();
            rp.receiver_id = r.pod<int32_t>();
            rp.monthly_cents = r.pod<int64_t>();
            rp.months_left = r.pod<int32_t>();
            rp.next_pay_day = r.pod<int32_t>();
            next_reps.push_back(rp);
        }
        uint16_t pcn = r.pod<uint16_t>();
        std::vector<PendingPeaceConference> next_pcs;
        next_pcs.reserve(pcn);
        for (uint16_t i = 0; i < pcn && r.ok; ++i) {
            PendingPeaceConference pc;
            pc.id = r.pod<int32_t>(); pc.war_id = r.pod<int32_t>();
            pc.winner_id = r.pod<int32_t>(); pc.loser_id = r.pod<int32_t>();
            pc.capitulation_pct = r.pod<double>(); pc.forced_capitulation = r.pod<bool>();
            next_pcs.push_back(pc);
        }
        uint16_t aln = r.pod<uint16_t>();
        std::unordered_map<int32_t, AllianceData> next_al;
        for (uint16_t i = 0; i < aln && r.ok; ++i) {
            AllianceData al;
            al.id = r.pod<int32_t>(); al.name = r.str(); al.tag = r.str(); al.emblem = r.str(); al.color_hex = r.str();
            al.charter_type = r.str();
            al.flag_layout = r.str(); al.flag_c1 = r.pod<uint32_t>(); al.flag_c2 = r.pod<uint32_t>(); al.flag_c3 = r.pod<uint32_t>();
            al.flag_emblem_color = r.pod<uint32_t>(); al.flag_emblem_outline = r.pod<bool>();
            al.flag_emblem_scale = std::clamp(r.pod<float>(), 0.50f, 1.60f);
            al.flag_emblem_pos_x = std::clamp(r.pod<float>(), 0.18f, 0.82f);
            al.flag_emblem_pos_y = std::clamp(r.pod<float>(), 0.22f, 0.78f);
            al.official_language = r.str(); al.currency_name = r.str(); al.currency_code = r.str();
            al.leader_id = r.pod<int32_t>();
            al.council_cooldown_days = r.pod<int32_t>(); al.exercises_cooldown_days = r.pod<int32_t>();
            al.members = r.i32_vec();
            next_al[al.id] = std::move(al);
        }
        uint16_t man = r.pod<uint16_t>();
        std::unordered_map<int32_t, std::vector<int32_t>> next_ma;
        for (uint16_t i = 0; i < man && r.ok; ++i) {
            int32_t cid = r.pod<int32_t>();
            next_ma[cid] = r.i32_vec();
        }
        uint16_t urn = r.pod<uint16_t>();
        std::vector<UNResolution> next_ur;
        next_ur.reserve(urn);
        for (uint16_t i = 0; i < urn && r.ok; ++i) {
            UNResolution ur;
            ur.id = r.pod<int32_t>(); ur.type = r.str(); ur.target_cid = r.pod<int32_t>();
            ur.proposer_cid = r.pod<int32_t>(); ur.secondary_cid = r.pod<int32_t>();
            ur.title = r.str(); ur.desc = r.str(); ur.date_str = r.str();
            ur.days_remaining = r.pod<int32_t>(); ur.votes_for = r.pod<int32_t>();
            ur.votes_against = r.pod<int32_t>(); ur.votes_abstain = r.pod<int32_t>(); ur.active = r.pod<bool>();
            next_ur.push_back(std::move(ur));
        }
        uint16_t usn = r.pod<uint16_t>();
        struct UnStatRec { int32_t cid; int16_t inf, un_d, npt_d, nato_d, csto_d; };
        std::vector<UnStatRec> next_us;
        next_us.reserve(usn);
        for (uint16_t i = 0; i < usn && r.ok; ++i) {
            UnStatRec u;
            u.cid = r.pod<int32_t>(); u.inf = r.pod<int16_t>(); u.un_d = r.pod<int16_t>();
            u.npt_d = r.pod<int16_t>(); u.nato_d = r.pod<int16_t>(); u.csto_d = r.pod<int16_t>();
            next_us.push_back(u);
        }
        if (r.ok) {
            active_wars = std::move(next_wars);
            active_reparations = std::move(next_reps);
            rebuild_active_wars_dense();
            pending_peace_conferences = std::move(next_pcs);
            alliances = std::move(next_al);
            un_resolutions = std::move(next_ur);
            for (auto &ckv : countries) {
                auto mit = next_ma.find(ckv.first);
                if (mit != next_ma.end()) ckv.second.mil_access_with = std::move(mit->second);
                else ckv.second.mil_access_with.clear();
                ckv.second.aggression_infamy = 0.0;
                ckv.second.un_sanctions_days = 0;
                ckv.second.npt_isolation_days = 0;
                ckv.second.nato_sanctions_days = 0;
                ckv.second.csto_exercise_bonus_days = 0;
            }
            for (const auto &u : next_us) {
                if (CountryData *cp = get_country_ptr(u.cid)) {
                    cp->aggression_infamy = static_cast<double>(u.inf);
                    cp->un_sanctions_days = u.un_d;
                    cp->npt_isolation_days = u.npt_d;
                    cp->nato_sanctions_days = u.nato_d;
                    cp->csto_exercise_bonus_days = u.csto_d;
                }
            }
            rebuild_diplo_matrix();
            palette_dirty = true;
        }
        return r.ok;
    }

    if (sub == RSUB_WEATHER) {
        const uint8_t nhr = r.pod<uint8_t>();
        const uint8_t mode = r.pod<uint8_t>();
        if (!r.ok) return false;
        world_hour = static_cast<uint8_t>(nhr % 24u);
        if (mode == 0u) {
            return true;
        }
        if (mode == 4u) {
            const uint32_t target_seq = r.pod<uint32_t>();
            const uint8_t steps = r.pod<uint8_t>();
            if (!r.ok || steps == 0u || steps > 16u) return false;
            for (uint8_t si = 0u; si < steps; ++si) {
                step_weather_grid();
            }
            weather_step_seq = target_seq;
            return true;
        }
        const uint32_t seq = r.pod<uint32_t>();
        const uint64_t rng_s = r.pod<uint64_t>();
        const uint16_t fcnt = r.pod<uint16_t>();
        if (!r.ok || fcnt > 128u) return false;
        std::vector<WeatherFront> next_fronts(fcnt);
        for (uint16_t i = 0; i < fcnt && r.ok; ++i) {
            WeatherFront &wf = next_fronts[i];
            wf.x = r.pod<float>(); wf.y = r.pod<float>(); wf.vx = r.pod<float>(); wf.vy = r.pod<float>();
            wf.radius_x = r.pod<float>(); wf.radius_y = r.pod<float>();
            wf.intensity = r.pod<float>(); wf.moisture_add = r.pod<float>();
            wf.ttl_steps = r.pod<int16_t>(); wf.kind = r.pod<uint8_t>();
        }
        if (mode == 3u) {
            std::array<WeatherCell, WEATHER_CELLS> next_cells = weather_cells;
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].weather_type = std::min<uint8_t>(static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].weather_type + r.pod<uint8_t>()), 7u);
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].cloud_q = static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].cloud_q + r.pod<uint8_t>());
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].precip_q = static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].precip_q + r.pod<uint8_t>());
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].temp_c = static_cast<int8_t>(static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].temp_c) + r.pod<uint8_t>());
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].wind_x_q = static_cast<int8_t>(static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].wind_x_q) + r.pod<uint8_t>());
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].wind_y_q = static_cast<int8_t>(static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].wind_y_q) + r.pod<uint8_t>());
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].snow_q = static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].snow_q + r.pod<uint8_t>());
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].mud_q = static_cast<uint8_t>(next_cells[static_cast<size_t>(i)].mud_q + r.pod<uint8_t>());
            if (r.ok) {
                weather_step_seq = seq;
                weather_rng_state = rng_s;
                weather_fronts = std::move(next_fronts);
                weather_cells = next_cells;
                weather_visual_version++;
            }
            return r.ok;
        }
        if (mode == 1u) {
            std::array<WeatherCell, WEATHER_CELLS> next_cells{};
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].weather_type = std::min<uint8_t>(r.pod<uint8_t>(), 7u);
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].cloud_q = r.pod<uint8_t>();
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].precip_q = r.pod<uint8_t>();
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].temp_c = r.pod<int8_t>();
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].wind_x_q = r.pod<int8_t>();
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].wind_y_q = r.pod<int8_t>();
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].snow_q = r.pod<uint8_t>();
            for (int32_t i = 0; i < WEATHER_CELLS && r.ok; ++i) next_cells[static_cast<size_t>(i)].mud_q = r.pod<uint8_t>();
            if (r.ok) {
                weather_step_seq = seq;
                weather_rng_state = rng_s;
                weather_fronts = std::move(next_fronts);
                weather_cells = next_cells;
                weather_visual_version++;
            }
            return r.ok;
        }
        if (mode == 2u) {
            const uint16_t dcnt = r.pod<uint16_t>();
            if (!r.ok || dcnt > static_cast<uint16_t>(WEATHER_CELLS)) return false;
            std::vector<std::pair<uint16_t, WeatherCell>> patches;
            patches.reserve(dcnt);
            for (uint16_t i = 0; i < dcnt && r.ok; ++i) {
                uint16_t ci = r.pod<uint16_t>();
                WeatherCell wc = r.pod<WeatherCell>();
                if (ci < static_cast<uint16_t>(WEATHER_CELLS)) {
                    wc.weather_type = std::min<uint8_t>(wc.weather_type, 7u);
                    patches.emplace_back(ci, wc);
                }
            }
            if (r.ok) {
                weather_step_seq = seq;
                weather_rng_state = rng_s;
                weather_fronts = std::move(next_fronts);
                for (const auto &p : patches) {
                    weather_cells[p.first] = p.second;
                }
                weather_visual_version++;
            }
            return r.ok;
        }
        return false;
    }

    return false;
}

Array PixelWarSim::build_unreliable_unit_slices(int32_t max_slice_bytes) {
    return build_unreliable_unit_slices_for_peer(0, max_slice_bytes, 4, true);
}

Array PixelWarSim::build_unreliable_unit_slices_for_peer(int32_t peer_id, int32_t max_slice_bytes,
                                                         int32_t max_slices, bool include_meta) {
    Array slices;
    if (!initialized) return slices;
    const int32_t cap = std::clamp(max_slice_bytes, 300, 1020);
    const size_t slice_cap = static_cast<size_t>(std::clamp(max_slices, 1, 6));
    const uint64_t now_ms = sync_now_msec();

    // Compute live real-time host simulation tick rate (0.0 when paused -> zero client dead-reckoning overshoot!)
    float eff_tps = 0.0f;
    if (host_last_step_ms > 0ULL && now_ms <= host_last_step_ms + 300ULL) {
        eff_tps = std::clamp(host_effective_tps, 0.0f, 180.0f);
    }
    const uint16_t eff_tps_x10 = static_cast<uint16_t>(std::clamp<int>(static_cast<int>(std::lround(eff_tps * 10.0f)), 0, 65535));

    // Two-ring Viewport AoI:
    //   Ring A (STRICT on-screen + 6% safety border): Tier 1 -> 20-30 Hz, NEVER starved!
    //   Ring B (near-screen apron 6%..28%): Tier 2 -> smooth pre-warm before units enter screen!
    bool has_aoi = false;
    float aoi_in_x0 = 0.0f, aoi_in_y0 = 0.0f, aoi_in_x1 = static_cast<float>(grid_w), aoi_in_y1 = static_cast<float>(grid_h);
    float aoi_out_x0 = 0.0f, aoi_out_y0 = 0.0f, aoi_out_x1 = static_cast<float>(grid_w), aoi_out_y1 = static_cast<float>(grid_h);
    if (peer_id > 0) {
        auto vpit = peer_viewports.find(peer_id);
        if (vpit != peer_viewports.end() && vpit->second.valid) {
            const PeerViewportAoI &vp = vpit->second;
            const float vw = std::max(60.0f, vp.max_x - vp.min_x);
            const float vh = std::max(40.0f, vp.max_y - vp.min_y);
            const float mx_in = vw * 0.06f + 8.0f;
            const float my_in = vh * 0.06f + 8.0f;
            const float mx_out = vw * 0.28f + 24.0f;
            const float my_out = vh * 0.28f + 24.0f;
            aoi_in_x0 = vp.min_x - mx_in;
            aoi_in_y0 = vp.min_y - my_in;
            aoi_in_x1 = vp.max_x + mx_in;
            aoi_in_y1 = vp.max_y + my_in;
            aoi_out_x0 = vp.min_x - mx_out;
            aoi_out_y0 = vp.min_y - my_out;
            aoi_out_x1 = vp.max_x + mx_out;
            aoi_out_y1 = vp.max_y + my_out;
            has_aoi = true;
        }
    }

    PeerUnitSyncState &pstate = peer_unit_sync[peer_id];
    const auto &dense = units.dense();
    const size_t total_u = dense.size();

    struct UnitDeltaCand {
        uint32_t id;
        uint8_t mask;
        uint8_t tier; // 0=cmd_prio, 1=strict_onscreen, 2=near_apron_or_state_evt, 3=offscreen_bg
        uint64_t age_ms;
        NetUnitKinematics k;
    };
    static thread_local std::vector<UnitDeltaCand> prio_cands;
    static thread_local std::vector<UnitDeltaCand> bg_cands;
    prio_cands.clear();
    bg_cands.clear();
    prio_cands.reserve(256);
    bg_cands.reserve(128);

    // Fair background round-robin slice for off-screen units (~24 per step -> 1-3 Hz background sync)
    const size_t bg_rr_count = std::min<size_t>(total_u, 24);
    const size_t bg_rr_start = (total_u > 0) ? (pstate.bg_rr_cursor % total_u) : 0;
    if (total_u > 0) {
        pstate.bg_rr_cursor = static_cast<uint32_t>((bg_rr_start + bg_rr_count) % total_u);
    }

    for (size_t i = 0; i < total_u; ++i) {
        const UnitData &u = dense[i];
        if (u.hp <= 0.0f || u.garrison_base_id > 0 || u.embarked_ship_id > 0) continue;

        const float ux_c = wrap_x(u.x);
        const float gw_f = static_cast<float>(std::max(1, grid_w));
        auto in_wrap_rect = [&](float x0, float y0, float x1, float y1) -> bool {
            if (u.y < y0 || u.y > y1) return false;
            return (ux_c >= x0 && ux_c <= x1) ||
                   (ux_c - gw_f >= x0 && ux_c - gw_f <= x1) ||
                   (ux_c + gw_f >= x0 && ux_c + gw_f <= x1);
        };
        const bool in_screen = (!has_aoi) || in_wrap_rect(aoi_in_x0, aoi_in_y0, aoi_in_x1, aoi_in_y1);
        const bool in_apron = (!in_screen && has_aoi) && in_wrap_rect(aoi_out_x0, aoi_out_y0, aoi_out_x1, aoi_out_y1);
        const bool is_cmd_prio = (u.net_priority_until_tick >= sim_tick);

        NetUnitKinematics k;
        k.x_q = quant_coord(ux_c, grid_w);
        k.y_q = quant_coord(u.y, grid_h);
        k.vx_q = quant_vel(u.vel_x * eff_tps);
        k.vy_q = quant_vel(u.vel_y * eff_tps);
        k.tx_q = quant_coord(wrap_x(u.target_x), grid_w);
        k.ty_q = quant_coord(u.target_y, grid_h);
        k.hp_q = quant_hp(u.hp);
        k.supply_org = static_cast<uint8_t>((std::clamp(static_cast<int>(u.supply * 15.0f), 0, 15) << 4) |
                                            std::clamp(static_cast<int>(u.org * 0.15f), 0, 15));
        k.facing_q = quant_angle(u.facing_angle);
        k.state_flags = (u.in_combat ? 1u : 0u) | (u.encircled ? 2u : 0u);
        k.combat_weapon = static_cast<uint8_t>((u.combat_state & 0x0Fu) | ((u.weapon_type & 0x0Fu) << 4));

        auto it = pstate.last_sent.find(u.id);
        const uint64_t age_ms = (it != pstate.last_sent.end() && now_ms >= it->second.sent_ms)
            ? (now_ms - it->second.sent_ms) : 60000ULL;

        const bool is_moving = (k.vx_q != 0 || k.vy_q != 0);
        uint8_t mask = 0u;
        bool major_state_evt = false;
        if (it == pstate.last_sent.end()) {
            mask = 0x1Fu; // First sync for this peer: send all fields!
            major_state_evt = true;
        } else {
            const NetUnitKinematics &pk = it->second.kin;
            if (pk.x_q != k.x_q || pk.y_q != k.y_q ||
                std::abs(static_cast<int>(pk.vx_q) - static_cast<int>(k.vx_q)) >= 2 ||
                std::abs(static_cast<int>(pk.vy_q) - static_cast<int>(k.vy_q)) >= 2) {
                mask |= 0x01u;
            }
            if (pk.tx_q != k.tx_q || pk.ty_q != k.ty_q) {
                mask |= 0x02u;
            }
            if (pk.hp_q != k.hp_q || pk.supply_org != k.supply_org) {
                mask |= 0x04u;
                if (std::abs(static_cast<int>(pk.hp_q) - static_cast<int>(k.hp_q)) >= 80) {
                    major_state_evt = true;
                }
            }
            if (angle_diff_u8(pk.facing_q, k.facing_q) >= 2u) {
                mask |= 0x08u;
            }
            if (pk.state_flags != k.state_flags || pk.combat_weapon != k.combat_weapon) {
                mask |= 0x10u;
                major_state_evt = true;
            }
        }

        if (in_screen) mask |= 0x20u; // bit5 = strictly visible on-screen telemetry flag

        if (is_cmd_prio && ((mask & 0x1Fu) != 0u || age_ms >= 30ULL)) {
            if ((mask & 0x1Fu) == 0u) mask |= 0x01u;
            prio_cands.push_back({static_cast<uint32_t>(u.id), mask, 0u, age_ms, k});
        } else if (in_screen) {
            // Strict on-screen visible moving/fighting units get 20-30 Hz continuous refresh!
            if ((mask & 0x1Fu) != 0u || (is_moving && age_ms >= 32ULL) || age_ms >= 550ULL) {
                if ((mask & 0x1Fu) == 0u) mask |= 0x01u;
                prio_cands.push_back({static_cast<uint32_t>(u.id), mask, 1u, age_ms, k});
            }
        } else if (in_apron) {
            // Near-screen apron: smooth ~8 Hz pre-warm so units entering view are already synced!
            if (((mask & 0x1Fu) != 0u && age_ms >= 110ULL) || (is_moving && age_ms >= 140ULL) || major_state_evt) {
                if ((mask & 0x1Fu) == 0u) mask |= 0x01u;
                bg_cands.push_back({static_cast<uint32_t>(u.id), mask, 2u, age_ms, k});
            }
        } else {
            // Off-screen unit: immediate on major state transition, otherwise 1-3 Hz background cadence!
            if (major_state_evt && age_ms >= 180ULL) {
                bg_cands.push_back({static_cast<uint32_t>(u.id), mask, 2u, age_ms, k});
            } else {
                const bool in_rr = (bg_rr_start + bg_rr_count <= total_u)
                    ? (i >= bg_rr_start && i < bg_rr_start + bg_rr_count)
                    : (i >= bg_rr_start || i < (bg_rr_start + bg_rr_count - total_u));
                if (((mask & 0x1Fu) != 0u && age_ms >= 420ULL) || (in_rr && (mask & 0x1Fu) != 0u && age_ms >= 340ULL) || (in_rr && age_ms >= 1200ULL)) {
                    if ((mask & 0x1Fu) == 0u) mask |= 0x01u;
                    bg_cands.push_back({static_cast<uint32_t>(u.id), mask, 3u, age_ms, k});
                }
            }
        }
    }

    // Fair oldest-first ordering inside visible AoI -> ZERO starvation for ANY visible unit!
    std::sort(prio_cands.begin(), prio_cands.end(), [](const UnitDeltaCand &a, const UnitDeltaCand &b) {
        if (a.tier != b.tier) return a.tier < b.tier;
        return a.age_ms > b.age_ms;
    });
    if (bg_cands.size() > 64) {
        std::partial_sort(bg_cands.begin(), bg_cands.begin() + 64, bg_cands.end(), [](const UnitDeltaCand &a, const UnitDeltaCand &b) {
            if (a.tier != b.tier) return a.tier < b.tier;
            return a.age_ms > b.age_ms;
        });
        bg_cands.resize(64);
    }

    // Merge visible priority candidates first, then off-screen background refresh
    static thread_local std::vector<UnitDeltaCand> ordered;
    ordered.clear();
    ordered.reserve(prio_cands.size() + bg_cands.size());
    ordered.insert(ordered.end(), prio_cands.begin(), prio_cands.end());
    ordered.insert(ordered.end(), bg_cands.begin(), bg_cands.end());

    const bool has_any_meta = include_meta && (!active_battles.empty() || !active_missiles.empty() || !net_fire_events.empty());
    if (ordered.empty() && !has_any_meta) {
        return slices;
    }

    auto cand_byte_size = [](uint8_t m) -> size_t {
        size_t sz = 5; // uint32 id + uint8 mask
        if (m & 0x01u) sz += 8; // x, y, vx, vy
        if (m & 0x02u) sz += 4; // tx, ty
        if (m & 0x04u) sz += 3; // hp, supply_org
        if (m & 0x08u) sz += 1; // facing
        if (m & 0x10u) sz += 2; // state_flags, combat_weapon
        return sz;
    };

    // Pack strictly into <= slice_cap slices, each guaranteed <= cap bytes EVEN BEFORE ZSTD!
    size_t cursor = 0;
    for (size_t s = 0; s < slice_cap; ++s) {
        const bool emit_meta = (s == 0 && include_meta);
        if (cursor >= ordered.size() && !emit_meta) break;

        size_t meta_est = 0;
        if (emit_meta) {
            meta_est = 3 + std::min<size_t>(active_battles.size(), 10) * 13 +
                       std::min<size_t>(active_missiles.size(), 6) * 16 +
                       std::min<size_t>(net_fire_events.size(), 10) * 9;
        }
        const size_t header_sz = 1 + 8 + 2 + 1 + 2; // 14B
        const size_t raw_limit = (static_cast<size_t>(cap) > header_sz + meta_est + 24)
            ? (static_cast<size_t>(cap) - meta_est - 16) : 240;

        size_t batch_start = cursor;
        size_t batch_bytes = header_sz;
        while (cursor < ordered.size()) {
            size_t u_sz = cand_byte_size(ordered[cursor].mask);
            if (batch_bytes + u_sz > raw_limit && cursor > batch_start) break;
            batch_bytes += u_sz;
            cursor++;
        }
        const size_t cnt = cursor - batch_start;
        if (cnt == 0 && !emit_meta) break;

        MpBinW w;
        w.buf.reserve(batch_bytes + meta_est + 16);
        w.pod(USUB_UNIT_SLICE_V2);
        w.pod(sim_tick);
        w.pod(eff_tps_x10);
        w.pod(static_cast<uint8_t>(emit_meta ? 1u : 0u));
        w.pod(static_cast<uint16_t>(cnt));
        for (size_t i = batch_start; i < cursor; ++i) {
            const UnitDeltaCand &c = ordered[i];
            w.pod(c.id);
            w.pod(c.mask);
            if (c.mask & 0x01u) {
                w.pod(c.k.x_q);
                w.pod(c.k.y_q);
                w.pod(c.k.vx_q);
                w.pod(c.k.vy_q);
            }
            if (c.mask & 0x02u) {
                w.pod(c.k.tx_q);
                w.pod(c.k.ty_q);
            }
            if (c.mask & 0x04u) {
                w.pod(c.k.hp_q);
                w.pod(c.k.supply_org);
            }
            if (c.mask & 0x08u) {
                w.pod(c.k.facing_q);
            }
            if (c.mask & 0x10u) {
                w.pod(c.k.state_flags);
                w.pod(c.k.combat_weapon);
            }
            // Commit last_sent ONLY for units actually transmitted to THIS peer!
            pstate.last_sent[static_cast<uint64_t>(c.id)] = PeerUnitEntry{c.k, now_ms};
        }
        if (emit_meta) {
            uint8_t bcnt = static_cast<uint8_t>(std::min<size_t>(active_battles.size(), 10));
            w.pod(bcnt);
            uint8_t bi = 0;
            for (const auto &bkv : active_battles) {
                if (bi++ >= bcnt) break;
                const auto &b = bkv.second;
                w.pod(b.id);
                w.pod(quant_coord(b.x, grid_w));
                w.pod(quant_coord(b.y, grid_h));
                w.pod(static_cast<int16_t>(b.attacker_id));
                w.pod(static_cast<int16_t>(b.defender_id));
                w.pod(static_cast<uint8_t>(std::clamp(static_cast<int>(b.progress * 255.0f), 0, 255)));
            }
            uint8_t mcnt = static_cast<uint8_t>(std::min<size_t>(active_missiles.size(), 6));
            w.pod(mcnt);
            for (uint8_t i = 0; i < mcnt; ++i) {
                const auto &m = active_missiles[i];
                w.pod(static_cast<uint32_t>(m.id));
                w.pod(static_cast<int16_t>(m.attacker_id));
                w.pod(static_cast<int16_t>(m.target_cid));
                w.pod(quant_coord(m.cur_x, grid_w));
                w.pod(quant_coord(m.cur_y, grid_h));
                w.pod(static_cast<uint16_t>(std::clamp(static_cast<int>(m.alt * 10.0f), 0, 65535)));
                w.pod(quant_angle(m.angle));
                w.pod(static_cast<uint8_t>((m.phase & 0x0Fu) | (m.strategic ? 0x10u : 0u) | (m.will_intercept ? 0x20u : 0u)));
            }
            uint8_t fecnt = static_cast<uint8_t>(std::min<size_t>(net_fire_events.size(), 10));
            w.pod(fecnt);
            for (uint8_t i = 0; i < fecnt; ++i) {
                const auto &fe = net_fire_events[i];
                w.pod(fe.weapon_type);
                w.pod(quant_coord(fe.sx, grid_w));
                w.pod(quant_coord(fe.sy, grid_h));
                w.pod(quant_coord(fe.hx, grid_w));
                w.pod(quant_coord(fe.hy, grid_h));
            }
            if (peer_id == 0) {
                net_fire_events.clear();
                net_destroy_events.clear();
            }
        }

        PackedByteArray packed = mp_zstd_pack(w.buf.data(), w.buf.size());
        if (packed.size() > 0 && packed.size() <= cap) {
            slices.append(packed);
        }
    }
    return slices;
}

bool PixelWarSim::apply_unreliable_unit_slice(const PackedByteArray &bytes) {
    if (bytes.is_empty() || !initialized) return false;
    PackedByteArray raw = mp_zstd_unpack(bytes);
    if (raw.is_empty()) return false;

    MpBinR r{raw.ptr(), static_cast<size_t>(raw.size()), 0, true};
    uint8_t sub = r.pod<uint8_t>();
    if (!r.ok || (sub != USUB_UNIT_SLICE && sub != USUB_UNIT_SLICE_V2)) return false;

    uint64_t pkt_tick = r.pod<uint64_t>();
    uint8_t has_meta = 0u;
    uint16_t cnt = 0u;
    if (sub == USUB_UNIT_SLICE_V2) {
        uint16_t eff_tps_x10 = r.pod<uint16_t>();
        has_meta = r.pod<uint8_t>();
        cnt = r.pod<uint16_t>();
        if (!r.ok) return false;
        net_client_eff_tps = static_cast<float>(eff_tps_x10) * 0.1f;
    } else {
        (void)r.pod<int32_t>(); // yr
        (void)r.pod<int32_t>(); // mo
        (void)r.pod<int32_t>(); // dy
        has_meta = r.pod<uint8_t>();
        cnt = r.pod<uint16_t>();
        if (!r.ok) return false;
    }

    // Drop stale unreliable slices that predate our latest snapshot or latest applied frame!
    // NOTE: NEVER overwrite authoritative sim_tick / calendar from Ch 2 unreliable packets —
    // Ch 2 can overtake Ch 1 reliable diffs under packet loss and would desync SyncBeacon(tick)!
    if (pkt_tick < net_last_snapshot_tick) return false;
    if (pkt_tick + 24ULL < net_last_applied_unreliable_tick) return false;
    if (pkt_tick > net_last_applied_unreliable_tick) net_last_applied_unreliable_tick = pkt_tick;

    const uint64_t now_ms = sync_now_msec();
    if (net_vis_win_start_ms == 0ULL) net_vis_win_start_ms = now_ms;
    if (now_ms >= net_vis_win_start_ms + 1000ULL) {
        const double secs = static_cast<double>(now_ms - net_vis_win_start_ms) / 1000.0;
        const size_t uniq = net_vis_unique_units_cur.size();
        net_vis_update_hz = (uniq > 0 && secs > 0.05)
            ? static_cast<float>(static_cast<double>(net_vis_updates_cur) / (static_cast<double>(uniq) * secs))
            : 0.0f;
        net_vis_updates_cur = 0;
        net_vis_unique_units_cur.clear();
        net_vis_win_start_ms = now_ms;
    }

    if (sub == USUB_UNIT_SLICE_V2) {
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            uint32_t uid32 = r.pod<uint32_t>();
            uint8_t mask = r.pod<uint8_t>();
            if (!r.ok) break;
            UnitData *up = units.find_ptr(static_cast<uint64_t>(uid32));

            float new_vx = 0.0f, new_vy = 0.0f;
            bool has_pos_vel = (mask & 0x01u) != 0u;
            if (has_pos_vel) {
                uint16_t xq = r.pod<uint16_t>();
                uint16_t yq = r.pod<uint16_t>();
                int16_t vxq = r.pod<int16_t>();
                int16_t vyq = r.pod<int16_t>();
                if (!r.ok) break;
                new_vx = dequant_vel(vxq);
                new_vy = dequant_vel(vyq);
                if (up) {
                    up->x = dequant_coord(xq, grid_w);
                    up->y = dequant_coord(yq, grid_h);
                    up->vel_x = new_vx;
                    up->vel_y = new_vy;
                }
            }
            if (mask & 0x02u) {
                uint16_t txq = r.pod<uint16_t>();
                uint16_t tyq = r.pod<uint16_t>();
                if (!r.ok) break;
                if (up) {
                    up->target_x = dequant_coord(txq, grid_w);
                    up->target_y = dequant_coord(tyq, grid_h);
                }
            }
            if (mask & 0x04u) {
                uint16_t hpq = r.pod<uint16_t>();
                uint8_t so = r.pod<uint8_t>();
                if (!r.ok) break;
                if (up) {
                    up->hp = dequant_hp(hpq);
                    up->supply = static_cast<float>((so >> 4) & 0x0Fu) / 15.0f;
                    up->org = static_cast<float>(so & 0x0Fu) * (100.0f / 15.0f);
                }
            }
            if (mask & 0x08u) {
                uint8_t fq = r.pod<uint8_t>();
                if (!r.ok) break;
                if (up) {
                    up->facing_angle = dequant_angle(fq);
                }
            }
            if (mask & 0x10u) {
                uint8_t sf = r.pod<uint8_t>();
                uint8_t cw = r.pod<uint8_t>();
                if (!r.ok) break;
                if (up) {
                    up->in_combat = (sf & 1u) != 0;
                    up->encircled = (sf & 2u) != 0;
                    up->combat_state = cw & 0x0Fu;
                    up->weapon_type = (cw >> 4) & 0x0Fu;
                }
            }
            if (up) {
                const bool in_aoi = (mask & 0x20u) != 0u;
                feed_unit_vis_net_state(*up, has_pos_vel ? new_vx : up->vel_x, has_pos_vel ? new_vy : up->vel_y, in_aoi);
                if (in_aoi && has_pos_vel) {
                    net_vis_updates_cur++;
                    net_vis_unique_units_cur.insert(up->id);
                }
            }
        }
    } else {
        for (uint16_t i = 0; i < cnt && r.ok; ++i) {
            uint32_t uid32 = r.pod<uint32_t>();
            uint16_t xq = r.pod<uint16_t>();
            uint16_t yq = r.pod<uint16_t>();
            uint16_t txq = r.pod<uint16_t>();
            uint16_t tyq = r.pod<uint16_t>();
            uint16_t hpq = r.pod<uint16_t>();
            uint8_t so = r.pod<uint8_t>();
            uint8_t fq = r.pod<uint8_t>();
            uint8_t sf = r.pod<uint8_t>();
            uint8_t cw = r.pod<uint8_t>();
            if (!r.ok) break;
            if (UnitData *up = units.find_ptr(static_cast<uint64_t>(uid32))) {
                up->x = dequant_coord(xq, grid_w);
                up->y = dequant_coord(yq, grid_h);
                up->target_x = dequant_coord(txq, grid_w);
                up->target_y = dequant_coord(tyq, grid_h);
                up->hp = dequant_hp(hpq);
                up->supply = static_cast<float>((so >> 4) & 0x0Fu) / 15.0f;
                up->org = static_cast<float>(so & 0x0Fu) * (100.0f / 15.0f);
                up->facing_angle = dequant_angle(fq);
                up->in_combat = (sf & 1u) != 0;
                up->encircled = (sf & 2u) != 0;
                up->combat_state = cw & 0x0Fu;
                up->weapon_type = (cw >> 4) & 0x0Fu;
                feed_unit_vis_net_state(*up, 0.0f, 0.0f, true);
            }
        }
    }

    // Wake C++ tactical renderer immediately on Ch 2 kinematics arrival (eliminates 1-3s sim_tick freeze bug!)
    render_kinematics_version++;

    if (r.ok && has_meta != 0u) {
        uint8_t bcnt = r.pod<uint8_t>();
        if (r.ok) {
            active_battles.clear();
            for (uint8_t i = 0; i < bcnt && r.ok; ++i) {
                BattleData b;
                b.id = r.pod<int32_t>();
                b.x = dequant_coord(r.pod<uint16_t>(), grid_w);
                b.y = dequant_coord(r.pod<uint16_t>(), grid_h);
                b.attacker_id = r.pod<int16_t>();
                b.defender_id = r.pod<int16_t>();
                b.progress = static_cast<float>(r.pod<uint8_t>()) / 255.0f;
                b.active_ticks = 1;
                active_battles[b.id] = b;
            }
        }
        uint8_t mcnt = r.pod<uint8_t>();
        if (r.ok) {
            active_missiles.clear();
            for (uint8_t i = 0; i < mcnt && r.ok; ++i) {
                ActiveMissile m;
                m.id = r.pod<uint32_t>();
                m.attacker_id = r.pod<int16_t>();
                m.target_cid = r.pod<int16_t>();
                m.cur_x = dequant_coord(r.pod<uint16_t>(), grid_w);
                m.cur_y = dequant_coord(r.pod<uint16_t>(), grid_h);
                m.alt = static_cast<float>(r.pod<uint16_t>()) * 0.1f;
                m.angle = dequant_angle(r.pod<uint8_t>());
                uint8_t mf = r.pod<uint8_t>();
                m.phase = mf & 0x0Fu;
                m.strategic = (mf & 0x10u) != 0;
                m.will_intercept = (mf & 0x20u) != 0;
                active_missiles.push_back(m);
            }
        }
        uint8_t fecnt = r.pod<uint8_t>();
        if (r.ok) {
            for (uint8_t i = 0; i < fecnt && r.ok; ++i) {
                CombatFireEvent fe;
                fe.weapon_type = r.pod<uint8_t>();
                fe.sx = dequant_coord(r.pod<uint16_t>(), grid_w);
                fe.sy = dequant_coord(r.pod<uint16_t>(), grid_h);
                fe.hx = dequant_coord(r.pod<uint16_t>(), grid_w);
                fe.hy = dequant_coord(r.pod<uint16_t>(), grid_h);
                if (pending_fire_events.size() < 180) pending_fire_events.push_back(fe);
            }
        }
    }

    return r.ok;
}

// ============================================================================
// FAST COMPACT NETWORK SNAPSHOT (PWSN v1: RLE + ZSTD + STATIC GEO OMISSION)
// ============================================================================

namespace {

static constexpr uint32_t PWSN_LEGACY_PWSV_MAGIC = 0x56535750u; // "PWSV"

PackedByteArray pwsn_zstd_compress_framed(const uint8_t *raw_ptr, size_t raw_size) {
    if (!raw_ptr || raw_size == 0) return PackedByteArray();
    PackedByteArray raw;
    raw.resize(static_cast<int64_t>(raw_size));
    std::memcpy(raw.ptrw(), raw_ptr, raw_size);
    PackedByteArray comp = raw.compress(FileAccess::COMPRESSION_ZSTD);
    PackedByteArray out;
    out.resize(4 + comp.size());
    uint32_t orig_sz = static_cast<uint32_t>(raw_size);
    std::memcpy(out.ptrw(), &orig_sz, 4);
    if (comp.size() > 0) std::memcpy(out.ptrw() + 4, comp.ptr(), static_cast<size_t>(comp.size()));
    return out;
}

PackedByteArray pwsn_zstd_decompress_framed(const PackedByteArray &framed) {
    if (framed.size() <= 4) return PackedByteArray();
    uint32_t orig_sz = 0;
    std::memcpy(&orig_sz, framed.ptr(), 4);
    if (orig_sz == 0 || orig_sz > (256u * 1024u * 1024u)) return PackedByteArray();
    PackedByteArray body = framed.slice(4);
    return body.decompress(static_cast<int64_t>(orig_sz), FileAccess::COMPRESSION_ZSTD);
}

bool ensure_baked_static_geo_loaded(const String &regions_png_path, const String &terrain_png_path,
                                    int32_t expected_w, int32_t expected_h,
                                    std::vector<uint16_t> &out_region, std::vector<uint8_t> &out_terrain_alpha) {
    if (regions_png_path.is_empty() || terrain_png_path.is_empty()) return false;
    const std::string rp_str = regions_png_path.utf8().get_data();
    const std::string tp_str = terrain_png_path.utf8().get_data();
    auto &cache = get_static_geo_cache();
    std::lock_guard<std::mutex> lk(cache.mtx);
    const size_t total = static_cast<size_t>(expected_w) * static_cast<size_t>(expected_h);
    if (cache.w == expected_w && cache.h == expected_h &&
        cache.reg_path == rp_str && cache.ter_path == tp_str &&
        cache.region_raw.size() == total && cache.terrain_alpha.size() == total) {
        out_region = cache.region_raw;
        out_terrain_alpha = cache.terrain_alpha;
        return true;
    }

    auto load_png = [](const String &path) -> Ref<Image> {
        if (FileAccess::file_exists(path)) {
            Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
            if (f.is_valid()) {
                PackedByteArray buf = f->get_buffer(f->get_length());
                Ref<Image> img;
                img.instantiate();
                if (img->load_png_from_buffer(buf) == OK) return img;
            }
        }
        ResourceLoader *rl = ResourceLoader::get_singleton();
        if (rl && rl->exists(path)) {
            Ref<Texture2D> tex = rl->load(path);
            if (tex.is_valid()) {
                Ref<Image> img = tex->get_image();
                if (img.is_valid()) {
                    if (img->is_compressed()) img->decompress();
                    return img;
                }
            }
        }
        return Ref<Image>();
    };
    Ref<Image> reg_img = load_png(regions_png_path);
    Ref<Image> ter_img = load_png(terrain_png_path);
    if (!reg_img.is_valid() || !ter_img.is_valid()) return false;
    if (reg_img->get_width() != expected_w || reg_img->get_height() != expected_h ||
        ter_img->get_width() != expected_w || ter_img->get_height() != expected_h) {
        return false;
    }
    reg_img->convert(Image::FORMAT_RGBA8);
    ter_img->convert(Image::FORMAT_RGBA8);
    PackedByteArray rb = reg_img->get_data();
    PackedByteArray tb = ter_img->get_data();
    const uint8_t *rp = rb.ptr();
    const uint8_t *tp = tb.ptr();
    cache.region_raw.resize(total);
    cache.terrain_alpha.resize(total);
    for (size_t i = 0; i < total; ++i) {
        const size_t o = i * 4;
        cache.region_raw[i] = static_cast<uint16_t>(rp[o]) | (static_cast<uint16_t>(rp[o + 1]) << 8);
        cache.terrain_alpha[i] = tp[o + 3];
    }
    cache.reg_path = rp_str;
    cache.ter_path = tp_str;
    cache.w = expected_w;
    cache.h = expected_h;
    out_region = cache.region_raw;
    out_terrain_alpha = cache.terrain_alpha;
    return true;
}

} // namespace

PackedByteArray PixelWarSim::serialize_net_snapshot_bytes(bool allow_omit_static_geo) const {
    if (!initialized) return PackedByteArray();
    const bool omit_static = allow_omit_static_geo && !is_custom_map_world && cached_map_checksum != 0ULL;

    MpBinW w;
    w.buf.reserve(4 * 1024 * 1024);

    w.pod(PWSN_MAGIC);
    w.pod(PWSN_VERSION);
    w.pod(static_cast<uint8_t>(omit_static ? 1u : 0u));
    w.pod(cached_map_checksum);
    w.pod(is_custom_map_world);
    w.pod(dynamic_world_mode);
    w.pod(grid_w);
    w.pod(grid_h);
    w.pod(difficulty);
    w.pod(sim_tick);
    w.pod(game_year);
    w.pod(game_month);
    w.pod(game_day);
    w.pod(next_unit_id);
    w.pod(next_lasso_id);
    w.pod(next_alliance_id);
    w.pod(next_region_id);
    w.pod(next_country_id);
    w.pod(next_battle_id);
    w.pod(next_construction_id);
    w.pod(next_unit_prod_id);
    w.pod(next_war_id);
    w.pod(next_un_res_id);
    w.pod(next_base_id);
    w.pod(next_peace_conf_id);
    w.pod(next_spawn_release_id);
    w.pod(next_missile_id);
    w.pod(next_fallout_zone_id);
    w.pod(next_trade_route_id);

    // RLE-encoded grid arrays (16.6M cells compress ~20-40x before ZSTD!)
    write_rle_u16(w, cell_owner);
    write_rle_u8(w, cell_flags);
    if (!omit_static) {
        write_rle_u16(w, cell_region);
        write_rle_u8(w, cell_terrain);
    }

    // Active captures
    w.pod(static_cast<uint32_t>(active_captures.size()));
    for (const auto &kv : active_captures) {
        w.pod(kv.first);
        w.pod(kv.second.capturer);
        w.pod(kv.second.progress);
    }

    // Active fallout
    w.pod(static_cast<uint32_t>(active_fallout.size()));
    for (const auto &kv : active_fallout) {
        w.pod(kv.first);
        w.pod(kv.second);
    }

    // Regions (includes precomputed static geometry bounds so clients skip 16.6M unordered_map scan!)
    w.pod(static_cast<uint32_t>(regions.size()));
    for (const auto &rkv : regions) {
        const RegionData &reg = rkv.second;
        w.pod(reg.id);
        w.str(reg.name);
        w.str(reg.city_name);
        w.pod(reg.owner_id);
        w.pod(reg.core_owner_id);
        w.pod(reg.is_capital);
        w.pod(reg.is_coastal);
        w.pod(reg.is_small_island);
        w.pod(reg.cx);
        w.pod(reg.cy);
        w.pod(reg.cell_count);
        w.pod(reg.min_x);
        w.pod(reg.max_x);
        w.pod(reg.min_y);
        w.pod(reg.max_y);
        w.pod(reg.population);
        w.pod(reg.housing_capacity);
        w.pod(reg.housing_districts);
        w.pod(reg.civ_factories);
        w.pod(reg.mil_factories);
        w.pod(reg.dockyards);
        w.pod(reg.power_plants);
        w.pod(reg.infrastructure);
        w.pod(reg.bunkers);
        w.pod(reg.aa_batteries);
        w.pod(reg.shelters);
        w.pod(reg.nuclear_silos);
        w.pod(reg.oil_wells);
        w.pod(reg.steel_mines);
        w.pod(reg.tungsten_mines);
        w.pod(reg.uranium_mines);
        w.pod(reg.farms);
    }

    // Countries (single unified pass)
    w.pod(static_cast<uint32_t>(countries.size()));
    for (const auto &ckv : countries) {
        const CountryData &c = ckv.second;
        w.pod(c.id);
        w.str(c.iso_code);
        w.str(c.name);
        w.str(c.capital_name);
        w.str(c.leader_name);
        w.str(c.currency_name);
        w.str(c.currency_code);
        w.str(c.bonus_text);
        w.str(c.continent);
        w.pod(c.color_rgb);
        w.str(c.flag_layout);
        w.pod(c.flag_c1);
        w.pod(c.flag_c2);
        w.pod(c.flag_c3);
        w.str(c.flag_emblem);
        w.str(c.government);
        w.pod(c.conscription_law);
        w.pod(c.tax_law);
        w.pod(c.is_ai);
        w.str(c.ai_archetype);
        w.pod(c.alive);
        w.pod(c.treasury);
        w.pod(c.gdp_billions);
        w.pod(c.stability);
        w.pod(c.happiness);
        w.pod(c.war_support);
        w.pod(c.total_population);
        w.pod(c.manpower);
        w.pod(c.housing_capacity);
        w.pod(c.pending_mobilization);
        w.pod(c.mobilization_days_left);
        w.pod(c.mobilization_daily_rate);
        w.pod(c.res_oil);
        w.pod(c.res_steel);
        w.pod(c.res_tungsten);
        w.pod(c.res_uranium);
        w.pod(c.res_food);
        w.pod(c.res_power);
        w.pod(c.res_enriched_uranium);
        w.pod(c.political_power);
        w.pod(c.daily_income);
        w.pod(c.cached_maritime_trade_income);
        w.pod(c.cached_active_trade_routes);
        w.pod(c.nukes_tactical);
        w.pod(c.nukes_strategic);
        w.str(c.active_research_id);
        w.str(c.active_research_by);
        w.pod(c.research_progress);
        w.str_vec(c.completed_techs);
        w.pod(c.alliance_id);
        w.pod(c.alliance_joined_tick);
        w.pod(c.overlord_id);
        w.pod(c.autonomy);
        w.pod(c.rebellion_risk);
        w.pod(c.capital_occupied_by);
        w.pod(c.starting_cells);
        w.pod(c.current_cells);
        w.pod(c.war_cooldown_ticks);
        w.i32_vec(c.wars_with);
        w.pod(static_cast<uint32_t>(c.war_goals.size()));
        for (const auto &wg : c.war_goals) { w.pod(wg.first); w.str(wg.second); }
        w.pod(static_cast<uint32_t>(c.relations.size()));
        for (const auto &rl : c.relations) { w.pod(rl.first); w.pod(rl.second); }
        w.i32_vec(c.non_aggression_with);
        w.i32_vec(c.mil_access_with);
        w.pod(c.cap_x);
        w.pod(c.cap_y);
        w.pod(c.label_x);
        w.pod(c.label_y);
        w.pod(c.label_span);
        w.pod(c.area_px);
        w.pod(c.aggression_infamy);
        w.pod(c.un_sanctions_days);
        w.pod(c.npt_isolation_days);
        w.pod(c.nato_sanctions_days);
        w.pod(c.csto_exercise_bonus_days);
        w.pod(c.lend_lease_received_count);
        w.pod(static_cast<uint32_t>(c.custom_variants.size()));
        for (const auto &v : c.custom_variants) {
            w.str(v.base_type); w.str(v.name);
            w.pod(v.atk_mult); w.pod(v.def_mult); w.pod(v.spd_mult);
        }
    }

    // Units (single unified pass with full v3+v5+v8+v9 state)
    w.pod(static_cast<uint32_t>(units.size()));
    for (const UnitData &u : units.dense()) {
        w.pod(u.id);
        w.pod(u.country_id);
        w.str(u.type_id);
        w.str(u.model_name);
        w.pod(u.domain);
        w.pod(u.x); w.pod(u.y);
        w.pod(u.target_x); w.pod(u.target_y);
        w.pod(u.hp); w.pod(u.max_hp); w.pod(u.org);
        w.pod(u.attack); w.pod(u.defense); w.pod(u.breakthrough);
        w.pod(u.speed); w.pod(u.supply);
        w.pod(u.lasso_order_id);
        w.pod(u.garrison_base_id);
        w.pod(u.heading_to_base_id);
        w.pod(u.target_unit_id);
        w.pod(u.combat_state);
        w.pod(u.facing_angle);
        w.pod(u.combat_fatigue);
        w.pod(u.out_of_combat_ticks);
        w.pod(u.air_mission);
        w.pod(u.air_prev_mission);
        w.pod(u.air_ammo);
        w.pod(u.air_fuel);
        w.pod(u.naval_mission);
        w.pod(u.embarked_ship_id);
        w.pod(u.heading_to_ship_id);
        w.pod(u.escort_target_id);
        w.pod(u.trade_route_id);
        w.pod(u.landing_x);
        w.pod(u.landing_y);
        w.pod(u.personnel_count);
    }

    // Lasso Orders
    w.pod(static_cast<uint32_t>(lasso_orders.size()));
    for (const auto &kv : lasso_orders) {
        const auto &o = kv.second;
        w.pod(o.id); w.pod(o.country_id); w.pod(o.arrow_mode); w.pod(o.active); w.pod(o.active_ticks);
        w.f32_vec(o.poly_x); w.f32_vec(o.poly_y);
        w.pod(static_cast<uint32_t>(o.target_cells.size()));
        for (uint32_t tc : o.target_cells) w.pod(tc);
    }

    // Alliances (single pass including charter & cooldowns)
    w.pod(static_cast<uint32_t>(alliances.size()));
    for (const auto &kv : alliances) {
        const auto &a = kv.second;
        w.pod(a.id); w.str(a.name); w.str(a.emblem); w.str(a.color_hex); w.str(a.charter_type);
        w.pod(a.leader_id); w.pod(a.council_cooldown_days); w.pod(a.exercises_cooldown_days);
        w.i32_vec(a.members);
    }

    // Active Battles
    w.pod(static_cast<uint32_t>(active_battles.size()));
    for (const auto &kv : active_battles) {
        const auto &b = kv.second;
        w.pod(b.id); w.pod(b.x); w.pod(b.y); w.pod(b.attacker_id); w.pod(b.defender_id);
        w.pod(b.attacker_power); w.pod(b.defender_power); w.pod(b.progress); w.pod(b.active_ticks);
    }

    // Construction Queue
    w.pod(static_cast<uint32_t>(construction_queue.size()));
    for (const auto &ord : construction_queue) {
        w.pod(ord.id); w.pod(ord.country_id); w.pod(ord.region_id);
        w.str(ord.building_type); w.str(ord.started_by);
        w.pod(ord.count); w.pod(ord.days_left); w.pod(ord.total_days);
    }

    // Unit Production Queue
    w.pod(static_cast<uint32_t>(unit_production_queue.size()));
    for (const auto &ord : unit_production_queue) {
        w.pod(ord.id); w.pod(ord.country_id); w.pod(ord.region_id);
        w.str(ord.unit_type); w.str(ord.variant_name);
        w.pod(ord.days_left); w.pod(ord.total_days); w.pod(ord.surrogate_built);
    }

    // Active Wars
    w.pod(static_cast<uint32_t>(active_wars.size()));
    for (const auto &wkv : active_wars) {
        const auto &wr = wkv.second;
        w.pod(wr.id); w.str(wr.name); w.str(wr.war_goal); w.pod(wr.started_tick); w.str(wr.started_date); w.pod(wr.active);
        w.pod(static_cast<uint32_t>(wr.attackers.size()));
        for (const auto &p : wr.attackers) {
            w.pod(p.country_id); w.str(p.join_reason);
            w.pod(p.manpower_lost); w.pod(p.equipment_lost); w.pod(p.divisions_lost);
        }
        w.pod(static_cast<uint32_t>(wr.defenders.size()));
        for (const auto &p : wr.defenders) {
            w.pod(p.country_id); w.str(p.join_reason);
            w.pod(p.manpower_lost); w.pod(p.equipment_lost); w.pod(p.divisions_lost);
        }
        w.pod(static_cast<uint32_t>(wr.captured_city_controllers.size()));
        for (const auto &ckv : wr.captured_city_controllers) { w.pod(ckv.first); w.pod(ckv.second); }
        w.pod(static_cast<uint32_t>(wr.cell_orig_owner.size()));
        for (const auto &okv : wr.cell_orig_owner) { w.pod(okv.first); w.pod(okv.second); }
    }

    // Pending Peace Conferences
    w.pod(static_cast<uint32_t>(pending_peace_conferences.size()));
    for (const auto &pc : pending_peace_conferences) {
        w.pod(pc.id); w.pod(pc.war_id); w.pod(pc.winner_id); w.pod(pc.loser_id);
        w.pod(pc.capitulation_pct); w.pod(pc.forced_capitulation);
    }

    // UN Resolutions
    w.pod(static_cast<uint32_t>(un_resolutions.size()));
    for (const auto &res : un_resolutions) {
        w.pod(res.id); w.str(res.type);
        w.pod(res.target_cid); w.pod(res.proposer_cid); w.pod(res.secondary_cid);
        w.str(res.title); w.str(res.desc); w.str(res.date_str);
        w.pod(res.days_remaining); w.pod(res.votes_for); w.pod(res.votes_against);
        w.pod(res.votes_abstain); w.pod(res.active);
    }

    // Military Bases
    w.pod(static_cast<uint32_t>(military_bases.size()));
    for (const auto &bkv : military_bases) {
        const auto &mb = bkv.second;
        w.pod(mb.id); w.pod(mb.owner_id); w.pod(mb.host_country_id); w.pod(mb.region_id);
        w.str(mb.name); w.str(mb.built_by); w.pod(mb.x); w.pod(mb.y);
        w.pod(mb.level); w.pod(mb.fort_level); w.pod(mb.aa_level);
        w.pod(mb.supply_stock); w.pod(mb.build_days_left); w.pod(mb.total_build_days);
    }

    // Spawn Release Queue
    w.pod(static_cast<uint32_t>(spawn_release_queue.size()));
    for (const auto &ord : spawn_release_queue) {
        w.pod(ord.id); w.pod(ord.country_id); w.pod(ord.spawn_source_id);
        w.str(ord.unit_type); w.str(ord.variant_name); w.pod(ord.into_garrison);
    }

    // Active Missiles
    w.pod(static_cast<uint32_t>(active_missiles.size()));
    for (const auto &m : active_missiles) {
        w.pod(m.id); w.pod(m.attacker_id); w.pod(m.target_cid);
        w.pod(m.sx); w.pod(m.sy); w.pod(m.tx); w.pod(m.ty);
        w.pod(m.cur_x); w.pod(m.cur_y); w.pod(m.alt); w.pod(m.angle);
        w.pod(m.progress); w.pod(m.speed_per_tick); w.pod(m.arc_height);
        w.pod(m.intercept_t); w.pod(m.strategic); w.pod(m.will_intercept); w.pod(m.phase);
    }

    // Fallout Zones
    w.pod(static_cast<uint32_t>(fallout_zones.size()));
    for (const auto &fz : fallout_zones) {
        w.pod(fz.id); w.pod(fz.x); w.pod(fz.y); w.pod(fz.wind_angle);
        w.pod(fz.core_r); w.pod(fz.plume_len); w.pod(fz.plume_w);
        w.pod(fz.ticks_left); w.pod(fz.max_ticks); w.pod(fz.strategic);
    }

    // Maritime Trade Routes
    w.pod(static_cast<uint32_t>(maritime_trade_routes.size()));
    for (const auto &tkv : maritime_trade_routes) {
        const auto &tr = tkv.second;
        w.pod(tr.id); w.pod(tr.owner_id); w.pod(tr.port_a_region_id); w.pod(tr.port_b_region_id);
        w.pod(tr.partner_country_id); w.pod(tr.ship_id);
        w.pod(tr.port_a_wx); w.pod(tr.port_a_wy); w.pod(tr.port_b_wx); w.pod(tr.port_b_wy);
        w.pod(tr.heading_to_b); w.pod(tr.blockaded); w.pod(tr.active); w.pod(tr.daily_value);
        w.pod(static_cast<uint32_t>(tr.sea_path.size()));
        for (const Vector2 &sp : tr.sea_path) { w.pod(sp.x); w.pod(sp.y); }
    }

    // Geo-economy + AI + Sandbox + OOB + Passport tails
    serialize_geo_economy_v10(w.buf);

    PackedByteArray comp = pwsn_zstd_compress_framed(w.buf.data(), w.buf.size());
    last_net_snap_raw_bytes = static_cast<uint64_t>(w.buf.size());
    last_net_snap_comp_bytes = static_cast<uint64_t>(comp.size());
    last_net_snap_omitted_static_geo = omit_static;
    return comp;
}

bool PixelWarSim::deserialize_net_snapshot_bytes(const PackedByteArray &compressed,
                                                 const String &regions_png_path,
                                                 const String &terrain_png_path) {
    wait_for_async_saves();
    if (compressed.is_empty()) return false;
    PackedByteArray raw = pwsn_zstd_decompress_framed(compressed);
    if (raw.size() < 8) return false;

    uint32_t peek_magic = 0;
    std::memcpy(&peek_magic, raw.ptr(), 4);
    if (peek_magic == PWSN_LEGACY_PWSV_MAGIC) {
        last_net_snap_raw_bytes = static_cast<uint64_t>(raw.size());
        last_net_snap_comp_bytes = static_cast<uint64_t>(compressed.size());
        last_net_snap_omitted_static_geo = false;
        return deserialize_world_bytes(compressed);
    }

    MpBinR r{raw.ptr(), static_cast<size_t>(raw.size()), 0, true};
    uint32_t magic = r.pod<uint32_t>();
    uint32_t ver = r.pod<uint32_t>();
    if (!r.ok || magic != PWSN_MAGIC || ver != PWSN_VERSION) return false;

    const uint8_t flags = r.pod<uint8_t>();
    const bool omit_static = (flags & 1u) != 0u;
    const uint64_t expected_map_cs = r.pod<uint64_t>();
    const bool snap_custom_map = r.pod<bool>();
    const bool snap_dynamic_world = r.pod<bool>();
    const int32_t new_w = r.pod<int32_t>();
    const int32_t new_h = r.pod<int32_t>();
    const int32_t new_diff = r.pod<int32_t>();
    const uint64_t new_tick = r.pod<uint64_t>();
    const int32_t new_yr = r.pod<int32_t>();
    const int32_t new_mo = r.pod<int32_t>();
    const int32_t new_dy = r.pod<int32_t>();
    if (!r.ok || new_w <= 0 || new_h <= 0 || new_w > 8192 || new_h > 4096) return false;

    const size_t total = static_cast<size_t>(new_w) * static_cast<size_t>(new_h);
    const bool same_grid = initialized && (grid_w == new_w) && (grid_h == new_h);
    const bool can_reuse_static = same_grid && omit_static && !snap_custom_map &&
                                  (cached_map_checksum == expected_map_cs) &&
                                  cell_region.size() == total && cell_terrain.size() == total;
    const bool diff_dirty_chunks = can_reuse_static && cell_owner.size() == total && cell_flags.size() == total;

    is_custom_map_world = snap_custom_map;
    dynamic_world_mode = snap_dynamic_world;
    grid_w = new_w;
    grid_h = new_h;
    difficulty = new_diff;
    sim_tick = new_tick;
    game_year = new_yr;
    game_month = new_mo;
    game_day = new_dy;
    next_unit_id = r.pod<uint64_t>();
    next_lasso_id = r.pod<int32_t>();
    next_alliance_id = r.pod<int32_t>();
    next_region_id = r.pod<int32_t>();
    next_country_id = r.pod<int32_t>();
    next_battle_id = r.pod<int32_t>();
    next_construction_id = r.pod<int32_t>();
    next_unit_prod_id = r.pod<int32_t>();
    next_war_id = r.pod<int32_t>();
    next_un_res_id = r.pod<int32_t>();
    next_base_id = r.pod<int32_t>();
    next_peace_conf_id = r.pod<int32_t>();
    next_spawn_release_id = r.pod<uint64_t>();
    next_missile_id = r.pod<uint64_t>();
    next_fallout_zone_id = r.pod<int32_t>();
    next_trade_route_id = r.pod<int32_t>();
    if (!r.ok) return false;

    if (!same_grid) {
        configure_chunk_grid();
    }
    sandbox = SandboxSettings{};
    sandbox_start_mult_applied = false;
    net_last_sandbox_hash = 0;

    // Mark previously active captures/fallout dirty before clearing when doing incremental dirty diff
    if (diff_dirty_chunks) {
        for (const auto &kv : active_captures) {
            if (kv.first < total) mark_cell_dirty_local_only(kv.first, false);
        }
        for (const auto &kv : active_fallout) {
            if (kv.first < total) mark_cell_dirty_local_only(kv.first, false);
        }
    }

    // Decode cell_owner (diff in-place against previous grid when diff_dirty_chunks is true -> zero full GPU re-upload!)
    if (diff_dirty_chunks) {
        size_t pos = 0;
        while (pos < total && r.ok) {
            uint16_t val = r.pod<uint16_t>();
            uint32_t len = r.varint_u32();
            if (!r.ok || len == 0u || static_cast<size_t>(len) > total - pos) { r.ok = false; break; }
            const size_t end = pos + static_cast<size_t>(len);
            for (size_t i = pos; i < end; ++i) {
                if (cell_owner[i] != val) {
                    cell_owner[i] = val;
                    mark_cell_dirty_local_only(static_cast<uint32_t>(i), false);
                }
            }
            pos = end;
        }
        if (pos != total) r.ok = false;

        pos = 0;
        while (pos < total && r.ok) {
            uint8_t val = r.pod<uint8_t>();
            uint32_t len = r.varint_u32();
            if (!r.ok || len == 0u || static_cast<size_t>(len) > total - pos) { r.ok = false; break; }
            const size_t end = pos + static_cast<size_t>(len);
            for (size_t i = pos; i < end; ++i) {
                if (cell_flags[i] != val) {
                    cell_flags[i] = val;
                    mark_cell_dirty_local_only(static_cast<uint32_t>(i), false);
                }
            }
            pos = end;
        }
        if (pos != total) r.ok = false;
    } else {
        if (!read_rle_u16(r, cell_owner, total)) return false;
        if (!read_rle_u8(r, cell_flags, total)) return false;
    }
    if (!r.ok) return false;

    if (!omit_static) {
        if (!read_rle_u16(r, cell_region, total)) return false;
        if (!read_rle_u8(r, cell_terrain, total)) return false;
    } else if (!can_reuse_static) {
        std::vector<uint16_t> reg_raw;
        std::vector<uint8_t> ter_alpha;
        if (!ensure_baked_static_geo_loaded(regions_png_path, terrain_png_path, grid_w, grid_h, reg_raw, ter_alpha)) {
            UtilityFunctions::printerr("PixelWarSim: PWSN static geo PNG load failed.");
            return false;
        }
        cell_region = std::move(reg_raw);
        cell_terrain.resize(total);
        for (size_t i = 0; i < total; ++i) {
            if (cell_region[i] == 0u) {
                cell_terrain[i] = 0u;
            } else {
                uint8_t ter = ter_alpha[i];
                cell_terrain[i] = (ter == 0u || ter > 7u) ? 1u : ter;
            }
        }
        recompute_map_checksum();
        if (expected_map_cs != 0ULL && cached_map_checksum != expected_map_cs) {
            UtilityFunctions::printerr("PixelWarSim: PWSN static map checksum mismatch!");
            return false;
        }
    }

    // Active captures
    cell_capture_prog.assign(total, 0u);
    active_captures.clear();
    uint32_t acnt_cap = r.pod<uint32_t>();
    if (!r.ok || acnt_cap > 2000000u) return false;
    for (uint32_t i = 0; i < acnt_cap && r.ok; ++i) {
        uint32_t idx = r.pod<uint32_t>();
        uint16_t capr = r.pod<uint16_t>();
        uint8_t prog = r.pod<uint8_t>();
        if (idx < total) {
            active_captures[idx] = ActiveCapture{capr, prog};
            cell_capture_prog[idx] = prog;
            if (diff_dirty_chunks) mark_cell_dirty_local_only(idx, false);
        }
    }

    // Active fallout
    active_fallout.clear();
    uint32_t fcnt = r.pod<uint32_t>();
    if (!r.ok || fcnt > 4000000u) return false;
    for (uint32_t i = 0; i < fcnt && r.ok; ++i) {
        uint32_t idx = r.pod<uint32_t>();
        uint16_t ticks = r.pod<uint16_t>();
        if (idx < total) {
            active_fallout[idx] = ticks;
            if (diff_dirty_chunks) mark_cell_dirty_local_only(idx, false);
        }
    }

    // Regions
    regions.clear();
    uint32_t rcnt = r.pod<uint32_t>();
    if (!r.ok || rcnt > 65536u) return false;
    for (uint32_t i = 0; i < rcnt && r.ok; ++i) {
        RegionData reg;
        reg.id = r.pod<int32_t>();
        reg.name = r.str();
        reg.city_name = r.str();
        reg.owner_id = r.pod<int32_t>();
        reg.core_owner_id = r.pod<int32_t>();
        reg.is_capital = r.pod<bool>();
        reg.is_coastal = r.pod<bool>();
        reg.is_small_island = r.pod<bool>();
        reg.cx = r.pod<float>();
        reg.cy = r.pod<float>();
        reg.cell_count = r.pod<int32_t>();
        reg.min_x = r.pod<int32_t>();
        reg.max_x = r.pod<int32_t>();
        reg.min_y = r.pod<int32_t>();
        reg.max_y = r.pod<int32_t>();
        reg.population = r.pod<int64_t>();
        reg.housing_capacity = r.pod<int64_t>();
        reg.housing_districts = r.pod<int32_t>();
        reg.civ_factories = r.pod<int32_t>();
        reg.mil_factories = r.pod<int32_t>();
        reg.dockyards = r.pod<int32_t>();
        reg.power_plants = r.pod<int32_t>();
        reg.infrastructure = r.pod<int32_t>();
        reg.bunkers = r.pod<int32_t>();
        reg.aa_batteries = r.pod<int32_t>();
        reg.shelters = r.pod<int32_t>();
        reg.nuclear_silos = r.pod<int32_t>();
        reg.oil_wells = r.pod<int32_t>();
        reg.steel_mines = r.pod<int32_t>();
        reg.tungsten_mines = r.pod<int32_t>();
        reg.uranium_mines = r.pod<int32_t>();
        reg.farms = r.pod<int32_t>();
        regions[reg.id] = std::move(reg);
    }

    // Countries
    countries.clear();
    uint32_t ccnt = r.pod<uint32_t>();
    if (!r.ok || ccnt > 4096u) return false;
    for (uint32_t i = 0; i < ccnt && r.ok; ++i) {
        CountryData c;
        c.id = r.pod<int32_t>();
        c.iso_code = r.str();
        c.name = r.str();
        c.capital_name = r.str();
        c.leader_name = r.str();
        c.currency_name = r.str();
        c.currency_code = r.str();
        c.bonus_text = r.str();
        c.continent = r.str();
        c.color_rgb = r.pod<uint32_t>();
        c.flag_layout = r.str();
        c.flag_c1 = r.pod<uint32_t>();
        c.flag_c2 = r.pod<uint32_t>();
        c.flag_c3 = r.pod<uint32_t>();
        c.flag_emblem = r.str();
        c.government = r.str();
        c.conscription_law = r.pod<int32_t>();
        c.tax_law = r.pod<int32_t>();
        c.is_ai = r.pod<bool>();
        c.ai_archetype = r.str();
        c.alive = r.pod<bool>();
        c.treasury = r.pod<double>();
        c.gdp_billions = r.pod<double>();
        c.stability = r.pod<double>();
        c.happiness = r.pod<double>();
        c.war_support = r.pod<double>();
        c.total_population = r.pod<int64_t>();
        c.manpower = r.pod<int64_t>();
        c.housing_capacity = r.pod<int64_t>();
        c.pending_mobilization = r.pod<int64_t>();
        c.mobilization_days_left = r.pod<int32_t>();
        c.mobilization_daily_rate = r.pod<int64_t>();
        c.res_oil = r.pod<double>();
        c.res_steel = r.pod<double>();
        c.res_tungsten = r.pod<double>();
        c.res_uranium = r.pod<double>();
        c.res_food = r.pod<double>();
        c.res_power = r.pod<double>();
        c.res_enriched_uranium = r.pod<double>();
        c.political_power = r.pod<double>();
        c.daily_income = r.pod<double>();
        c.cached_maritime_trade_income = r.pod<double>();
        c.cached_active_trade_routes = r.pod<int32_t>();
        c.nukes_tactical = r.pod<int32_t>();
        c.nukes_strategic = r.pod<int32_t>();
        c.active_research_id = r.str();
        c.active_research_by = r.str();
        c.research_progress = r.pod<double>();
        c.completed_techs = r.str_vec();
        c.alliance_id = r.pod<int32_t>();
        c.alliance_joined_tick = r.pod<uint64_t>();
        c.overlord_id = r.pod<int32_t>();
        c.autonomy = r.pod<double>();
        c.rebellion_risk = r.pod<double>();
        c.capital_occupied_by = r.pod<int32_t>();
        c.starting_cells = r.pod<uint32_t>();
        c.current_cells = r.pod<uint32_t>();
        c.war_cooldown_ticks = r.pod<int32_t>();
        c.wars_with = r.i32_vec();
        c.war_started_tick.clear();
        for (int32_t weid : c.wars_with) c.war_started_tick[weid] = sim_tick;
        uint32_t wgcnt = r.pod<uint32_t>();
        if (!r.ok || wgcnt > 4096u) { r.ok = false; break; }
        for (uint32_t j = 0; j < wgcnt && r.ok; ++j) {
            int32_t eid = r.pod<int32_t>();
            c.war_goals[eid] = r.str();
        }
        uint32_t rlcnt = r.pod<uint32_t>();
        if (!r.ok || rlcnt > 4096u) { r.ok = false; break; }
        for (uint32_t j = 0; j < rlcnt && r.ok; ++j) {
            int32_t oid = r.pod<int32_t>();
            c.relations[oid] = r.pod<double>();
        }
        c.non_aggression_with = r.i32_vec();
        c.mil_access_with = r.i32_vec();
        c.cap_x = r.pod<float>();
        c.cap_y = r.pod<float>();
        c.label_x = r.pod<float>();
        c.label_y = r.pod<float>();
        c.label_span = r.pod<float>();
        c.area_px = r.pod<uint32_t>();
        c.aggression_infamy = r.pod<double>();
        c.un_sanctions_days = r.pod<int32_t>();
        c.npt_isolation_days = r.pod<int32_t>();
        c.nato_sanctions_days = r.pod<int32_t>();
        c.csto_exercise_bonus_days = r.pod<int32_t>();
        c.lend_lease_received_count = r.pod<int32_t>();
        uint32_t vcnt = r.pod<uint32_t>();
        if (!r.ok || vcnt > 256u) { r.ok = false; break; }
        for (uint32_t v = 0; v < vcnt && r.ok; ++v) {
            UnitVariant uv;
            uv.base_type = r.str(); uv.name = r.str();
            uv.atk_mult = r.pod<double>(); uv.def_mult = r.pod<double>(); uv.spd_mult = r.pod<double>();
            c.custom_variants.push_back(std::move(uv));
        }
        countries[c.id] = std::move(c);
    }

    // Units
    units.clear();
    uint32_t ucnt = r.pod<uint32_t>();
    if (!r.ok || ucnt > 200000u) return false;
    units.reserve(ucnt);
    for (uint32_t i = 0; i < ucnt && r.ok; ++i) {
        UnitData u;
        u.id = r.pod<uint64_t>();
        u.country_id = r.pod<int32_t>();
        u.type_id = r.str();
        u.model_name = r.str();
        u.domain = r.pod<int32_t>();
        u.x = r.pod<float>(); u.y = r.pod<float>();
        u.target_x = r.pod<float>(); u.target_y = r.pod<float>();
        u.hp = r.pod<float>(); u.max_hp = r.pod<float>(); u.org = r.pod<float>();
        u.attack = r.pod<float>(); u.defense = r.pod<float>(); u.breakthrough = r.pod<float>();
        u.speed = r.pod<float>(); u.supply = r.pod<float>();
        u.lasso_order_id = r.pod<int32_t>();
        u.garrison_base_id = r.pod<int32_t>();
        u.heading_to_base_id = r.pod<int32_t>();
        u.target_unit_id = r.pod<uint64_t>();
        u.combat_state = r.pod<uint8_t>();
        u.facing_angle = r.pod<float>();
        u.combat_fatigue = r.pod<float>();
        u.out_of_combat_ticks = r.pod<int32_t>();
        u.air_mission = r.pod<uint8_t>();
        u.air_prev_mission = r.pod<uint8_t>();
        u.air_ammo = r.pod<float>();
        u.air_fuel = r.pod<float>();
        u.naval_mission = r.pod<uint8_t>();
        u.embarked_ship_id = r.pod<uint64_t>();
        u.heading_to_ship_id = r.pod<uint64_t>();
        u.escort_target_id = r.pod<uint64_t>();
        u.trade_route_id = r.pod<int32_t>();
        u.landing_x = r.pod<float>();
        u.landing_y = r.pod<float>();
        u.personnel_count = r.pod<int32_t>();
        units.insert_or_assign(std::move(u));
    }

    // Lasso Orders
    lasso_orders.clear();
    ai_country_states.clear();
    uint32_t lcnt = r.pod<uint32_t>();
    if (!r.ok || lcnt > 8192u) return false;
    for (uint32_t i = 0; i < lcnt && r.ok; ++i) {
        LassoOrder o;
        o.id = r.pod<int32_t>(); o.country_id = r.pod<int32_t>();
        o.arrow_mode = r.pod<bool>(); o.active = r.pod<bool>(); o.active_ticks = r.pod<int32_t>();
        o.poly_x = r.f32_vec(); o.poly_y = r.f32_vec();
        uint32_t tcn = r.pod<uint32_t>();
        if (!r.ok || tcn > 2000000u) { r.ok = false; break; }
        o.target_cells.resize(tcn);
        for (uint32_t k = 0; k < tcn && r.ok; ++k) o.target_cells[k] = r.pod<uint32_t>();
        lasso_orders[o.id] = std::move(o);
    }

    // Alliances
    alliances.clear();
    uint32_t acnt = r.pod<uint32_t>();
    if (!r.ok || acnt > 1024u) return false;
    for (uint32_t i = 0; i < acnt && r.ok; ++i) {
        AllianceData a;
        a.id = r.pod<int32_t>(); a.name = r.str(); a.emblem = r.str(); a.color_hex = r.str(); a.charter_type = r.str();
        a.leader_id = r.pod<int32_t>(); a.council_cooldown_days = r.pod<int32_t>(); a.exercises_cooldown_days = r.pod<int32_t>();
        a.members = r.i32_vec();
        alliances[a.id] = std::move(a);
    }

    // Active Battles
    active_battles.clear();
    uint32_t bcnt_s = r.pod<uint32_t>();
    if (!r.ok || bcnt_s > 8192u) return false;
    for (uint32_t i = 0; i < bcnt_s && r.ok; ++i) {
        BattleData b;
        b.id = r.pod<int32_t>(); b.x = r.pod<float>(); b.y = r.pod<float>();
        b.attacker_id = r.pod<int32_t>(); b.defender_id = r.pod<int32_t>();
        b.attacker_power = r.pod<float>(); b.defender_power = r.pod<float>();
        b.progress = r.pod<float>(); b.active_ticks = r.pod<int32_t>();
        active_battles[b.id] = b;
    }

    // Construction Queue
    construction_queue.clear();
    uint32_t qcnt = r.pod<uint32_t>();
    if (!r.ok || qcnt > 32768u) return false;
    construction_queue.reserve(qcnt);
    for (uint32_t i = 0; i < qcnt && r.ok; ++i) {
        ConstructionOrder ord;
        ord.id = r.pod<int32_t>(); ord.country_id = r.pod<int32_t>(); ord.region_id = r.pod<int32_t>();
        ord.building_type = r.str(); ord.started_by = r.str();
        ord.count = r.pod<int32_t>(); ord.days_left = r.pod<int32_t>(); ord.total_days = r.pod<int32_t>();
        construction_queue.push_back(std::move(ord));
    }

    // Unit Production Queue
    unit_production_queue.clear();
    uint32_t uqcnt = r.pod<uint32_t>();
    if (!r.ok || uqcnt > 32768u) return false;
    unit_production_queue.reserve(uqcnt);
    for (uint32_t i = 0; i < uqcnt && r.ok; ++i) {
        UnitProductionOrder ord;
        ord.id = r.pod<int32_t>(); ord.country_id = r.pod<int32_t>(); ord.region_id = r.pod<int32_t>();
        ord.unit_type = r.str(); ord.variant_name = r.str();
        ord.days_left = r.pod<int32_t>(); ord.total_days = r.pod<int32_t>(); ord.surrogate_built = r.pod<bool>();
        unit_production_queue.push_back(std::move(ord));
    }

    // Active Wars
    active_wars.clear();
    uint32_t wcnt = r.pod<uint32_t>();
    if (!r.ok || wcnt > 4096u) return false;
    for (uint32_t i = 0; i < wcnt && r.ok; ++i) {
        WarRecord wr;
        wr.id = r.pod<int32_t>(); wr.name = r.str(); wr.war_goal = r.str();
        wr.started_tick = r.pod<uint64_t>(); wr.started_date = r.str(); wr.active = r.pod<bool>();
        uint32_t ac = r.pod<uint32_t>();
        if (!r.ok || ac > 512u) { r.ok = false; break; }
        for (uint32_t j = 0; j < ac && r.ok; ++j) {
            WarParticipant p;
            p.country_id = r.pod<int32_t>(); p.join_reason = r.str();
            p.manpower_lost = r.pod<int64_t>(); p.equipment_lost = r.pod<int32_t>(); p.divisions_lost = r.pod<int32_t>();
            wr.attackers.push_back(std::move(p));
        }
        uint32_t dc = r.pod<uint32_t>();
        if (!r.ok || dc > 512u) { r.ok = false; break; }
        for (uint32_t j = 0; j < dc && r.ok; ++j) {
            WarParticipant p;
            p.country_id = r.pod<int32_t>(); p.join_reason = r.str();
            p.manpower_lost = r.pod<int64_t>(); p.equipment_lost = r.pod<int32_t>(); p.divisions_lost = r.pod<int32_t>();
            wr.defenders.push_back(std::move(p));
        }
        uint32_t cc = r.pod<uint32_t>();
        if (!r.ok || cc > 16384u) { r.ok = false; break; }
        for (uint32_t j = 0; j < cc && r.ok; ++j) {
            int32_t rid = r.pod<int32_t>();
            wr.captured_city_controllers[rid] = r.pod<int32_t>();
        }
        uint32_t oc = r.pod<uint32_t>();
        if (!r.ok || oc > 4000000u) { r.ok = false; break; }
        for (uint32_t j = 0; j < oc && r.ok; ++j) {
            uint32_t cidx = r.pod<uint32_t>();
            wr.cell_orig_owner[cidx] = r.pod<uint16_t>();
        }
        active_wars[wr.id] = std::move(wr);
    }

    // Pending Peace Conferences
    pending_peace_conferences.clear();
    uint32_t pcc = r.pod<uint32_t>();
    if (!r.ok || pcc > 1024u) return false;
    for (uint32_t i = 0; i < pcc && r.ok; ++i) {
        PendingPeaceConference pc;
        pc.id = r.pod<int32_t>(); pc.war_id = r.pod<int32_t>();
        pc.winner_id = r.pod<int32_t>(); pc.loser_id = r.pod<int32_t>();
        pc.capitulation_pct = r.pod<double>(); pc.forced_capitulation = r.pod<bool>();
        pending_peace_conferences.push_back(pc);
    }

    // UN Resolutions
    un_resolutions.clear();
    uint32_t rescnt = r.pod<uint32_t>();
    if (!r.ok || rescnt > 1024u) return false;
    for (uint32_t i = 0; i < rescnt && r.ok; ++i) {
        UNResolution res;
        res.id = r.pod<int32_t>(); res.type = r.str();
        res.target_cid = r.pod<int32_t>(); res.proposer_cid = r.pod<int32_t>(); res.secondary_cid = r.pod<int32_t>();
        res.title = r.str(); res.desc = r.str(); res.date_str = r.str();
        res.days_remaining = r.pod<int32_t>(); res.votes_for = r.pod<int32_t>();
        res.votes_against = r.pod<int32_t>(); res.votes_abstain = r.pod<int32_t>(); res.active = r.pod<bool>();
        un_resolutions.push_back(std::move(res));
    }

    // Military Bases
    military_bases.clear();
    uint32_t mbcnt = r.pod<uint32_t>();
    if (!r.ok || mbcnt > 4096u) return false;
    for (uint32_t i = 0; i < mbcnt && r.ok; ++i) {
        MilitaryBaseData mb;
        mb.id = r.pod<int32_t>(); mb.owner_id = r.pod<int32_t>();
        mb.host_country_id = r.pod<int32_t>(); mb.region_id = r.pod<int32_t>();
        mb.name = r.str(); mb.built_by = r.str(); mb.x = r.pod<float>(); mb.y = r.pod<float>();
        mb.level = r.pod<int32_t>(); mb.fort_level = r.pod<int32_t>(); mb.aa_level = r.pod<int32_t>();
        mb.supply_stock = r.pod<float>(); mb.build_days_left = r.pod<int32_t>(); mb.total_build_days = r.pod<int32_t>();
        military_bases[mb.id] = std::move(mb);
    }

    // Spawn Release Queue
    spawn_release_queue.clear();
    spawn_source_cooldown.clear();
    synced_spawn_badges.clear();
    pending_fire_events.clear();
    net_fire_events.clear();
    pending_destroy_events.clear();
    net_destroy_events.clear();
    uint32_t sqcnt = r.pod<uint32_t>();
    if (!r.ok || sqcnt > 32768u) return false;
    for (uint32_t i = 0; i < sqcnt && r.ok; ++i) {
        SpawnReleaseOrder ord;
        ord.id = r.pod<uint64_t>(); ord.country_id = r.pod<int32_t>(); ord.spawn_source_id = r.pod<int32_t>();
        ord.unit_type = r.str(); ord.variant_name = r.str(); ord.into_garrison = r.pod<bool>();
        spawn_release_queue.push_back(std::move(ord));
    }

    // Active Missiles
    active_missiles.clear();
    uint32_t mcnt = r.pod<uint32_t>();
    if (!r.ok || mcnt > 2048u) return false;
    for (uint32_t i = 0; i < mcnt && r.ok; ++i) {
        ActiveMissile m;
        m.id = r.pod<uint64_t>(); m.attacker_id = r.pod<int32_t>(); m.target_cid = r.pod<int32_t>();
        m.sx = r.pod<float>(); m.sy = r.pod<float>(); m.tx = r.pod<float>(); m.ty = r.pod<float>();
        m.cur_x = r.pod<float>(); m.cur_y = r.pod<float>(); m.alt = r.pod<float>(); m.angle = r.pod<float>();
        m.progress = r.pod<float>(); m.speed_per_tick = r.pod<float>(); m.arc_height = r.pod<float>();
        m.intercept_t = r.pod<float>(); m.strategic = r.pod<bool>(); m.will_intercept = r.pod<bool>(); m.phase = r.pod<uint8_t>();
        active_missiles.push_back(m);
    }

    // Fallout Zones
    fallout_zones.clear();
    pending_nuke_detonations.clear();
    net_nuke_detonations.clear();
    uint32_t fzcnt = r.pod<uint32_t>();
    if (!r.ok || fzcnt > 1024u) return false;
    for (uint32_t i = 0; i < fzcnt && r.ok; ++i) {
        FalloutZone fz;
        fz.id = r.pod<int32_t>(); fz.x = r.pod<float>(); fz.y = r.pod<float>(); fz.wind_angle = r.pod<float>();
        fz.core_r = r.pod<float>(); fz.plume_len = r.pod<float>(); fz.plume_w = r.pod<float>();
        fz.ticks_left = r.pod<uint16_t>(); fz.max_ticks = r.pod<uint16_t>(); fz.strategic = r.pod<bool>();
        fallout_zones.push_back(fz);
    }

    // Maritime Trade Routes
    maritime_trade_routes.clear();
    uint32_t trcnt = r.pod<uint32_t>();
    if (!r.ok || trcnt > 4096u) return false;
    for (uint32_t i = 0; i < trcnt && r.ok; ++i) {
        MaritimeTradeRoute tr;
        tr.id = r.pod<int32_t>(); tr.owner_id = r.pod<int32_t>();
        tr.port_a_region_id = r.pod<int32_t>(); tr.port_b_region_id = r.pod<int32_t>();
        tr.partner_country_id = r.pod<int32_t>(); tr.ship_id = r.pod<uint64_t>();
        tr.port_a_wx = r.pod<float>(); tr.port_a_wy = r.pod<float>();
        tr.port_b_wx = r.pod<float>(); tr.port_b_wy = r.pod<float>();
        tr.heading_to_b = r.pod<bool>(); tr.blockaded = r.pod<bool>(); tr.active = r.pod<bool>();
        tr.daily_value = r.pod<double>();
        uint32_t spn = r.pod<uint32_t>();
        if (!r.ok || spn > 2048u) { r.ok = false; break; }
        tr.sea_path.reserve(spn);
        for (uint32_t k = 0; k < spn && r.ok; ++k) {
            float spx = r.pod<float>();
            float spy = r.pod<float>();
            tr.sea_path.emplace_back(spx, spy);
        }
        maritime_trade_routes[tr.id] = std::move(tr);
    }
    if (!r.ok) return false;

    if (tech_catalog.empty() || unit_catalog.empty()) {
        load_tech_and_unit_catalogs("res://data/technologies.json", "res://data/units.json");
    }
    for (UnitData &u : units.dense()) {
        const int32_t saved_pcnt = u.personnel_count;
        init_unit_combat_stats(u);
        if (saved_pcnt > 0) u.personnel_count = saved_pcnt;
        u.cached_cargo_count = 0;
    }
    for (const UnitData &u : units.dense()) {
        if (u.embarked_ship_id > 0 && u.hp > 0.0f) {
            if (UnitData *sh = units.find_ptr(u.embarked_ship_id)) {
                sh->cached_cargo_count++;
            }
        }
    }

    if (active_fallout.empty()) {
        cell_fallout_lvl.assign(total, 0u);
    } else {
        recompute_fallout_levels_from_map();
    }
    bases_cache_dirty = true;
    bases_version++;
    rebuild_fast_indices();
    rebuild_active_wars_dense();
    recompute_country_aggregates();
    init_country_cell_counts();

    pending_diplo_proposals.clear();
    next_diplo_prop_id = 1;
    if (r.pos < r.size) {
        if (!deserialize_geo_economy_v10(r.data, r.size, r.pos)) {
            UtilityFunctions::printerr("PixelWarSim: PWSN geo-economy/extension deserialization failed.");
            return false;
        }
    } else {
        UtilityFunctions::printerr("PixelWarSim: PWSN snapshot missing geo-economy block.");
        return false;
    }
    // Recompute aggregates & diplo matrix AFTER SBX1/OOB1/EXT1 restored sandbox, OOB standing divisions, and truces!
    recompute_country_aggregates();
    rebuild_country_neighbors();
    rebuild_active_wars_dense();
    scratch_sup_applied_lo.clear();
    recompute_supply_encirclements();
    client_last_supply_recompute_ms = sync_now_msec();
    client_last_label_recompute_ms = sync_now_msec();
    if (ai_country_states.size() < country_by_id.size()) {
        init_ai_doctrines_from_seed();
    }
    if (elev_grid.empty()) {
        load_elevation_lut_from_relief("res://data/world_map/relief_baked.png");
    }
    build_weather_static_climate();
    if (weather_fronts.empty() && weather_step_seq == 0u) {
        init_weather_for_world();
    }
    migrate_legacy_war_goals();
    weather_visual_version++;

    initialized = true;
    net_last_snapshot_tick = sim_tick;
    net_last_applied_unreliable_tick = sim_tick;
    net_chunked_rx.clear();
    render_unit_vis.clear();
    render_kinematics_version++;
    if (!can_reuse_static) {
        recompute_map_checksum();
    }
    reset_network_delta_trackers();
    if (!diff_dirty_chunks) {
        mark_all_chunks_dirty(true);
    }
    rebuild_nav_grid_full();
    verify_country_labels_after_load();
    nav_version++;
    regions_version++;
    palette_dirty = true;
    flag_atlas_version++;

    last_net_snap_raw_bytes = static_cast<uint64_t>(raw.size());
    last_net_snap_comp_bytes = static_cast<uint64_t>(compressed.size());
    last_net_snap_omitted_static_geo = omit_static;
    return true;
}

Dictionary PixelWarSim::get_last_snapshot_metrics() const {
    Dictionary d;
    d["raw_bytes"] = static_cast<int64_t>(last_net_snap_raw_bytes);
    d["compressed_bytes"] = static_cast<int64_t>(last_net_snap_comp_bytes);
    d["omitted_static_geo"] = last_net_snap_omitted_static_geo;
    return d;
}

} // namespace godot
