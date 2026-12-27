#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace pw_zip {

namespace fs = std::filesystem;

inline uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    static const std::array<uint32_t, 256> table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

inline uint16_t rd_u16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t rd_u32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t rd_u64(const uint8_t *p) {
    return static_cast<uint64_t>(rd_u32(p)) | (static_cast<uint64_t>(rd_u32(p + 4)) << 32);
}

// Strict Zip-Slip / Path-Traversal Validation
inline bool sanitize_relative_path(const std::string &raw, fs::path &out_rel) {
    if (raw.empty() || raw.size() > 512) return false;
    if (raw.find('\0') != std::string::npos) return false;
    std::string norm = raw;
    for (char &c : norm) {
        if (c == '\\') c = '/';
    }
    if (norm[0] == '/') return false;
    if (norm.size() >= 2 && norm[1] == ':') return false;

    fs::path rel;
    size_t i = 0;
    while (i < norm.size()) {
        size_t j = norm.find('/', i);
        if (j == std::string::npos) j = norm.size();
        std::string seg = norm.substr(i, j - i);
        i = (j < norm.size()) ? j + 1 : j;
        if (seg.empty() || seg == ".") continue;
        if (seg == ".." || seg.find(':') != std::string::npos) return false;
        // Reject Windows reserved device names
        std::string up = seg;
        for (char &c : up) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        }
        size_t dot = up.find('.');
        std::string stem = (dot == std::string::npos) ? up : up.substr(0, dot);
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
            (stem.size() == 4 && (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) &&
             stem[3] >= '1' && stem[3] <= '9')) {
            return false;
        }
        std::u8string u8seg(reinterpret_cast<const char8_t *>(seg.data()), seg.size());
        rel /= fs::path(u8seg);
    }
    if (rel.empty()) return false;
    out_rel = rel;
    return true;
}

// Self-contained RFC-1951 DEFLATE Inflater (zero external zlib dependency!)
class Inflater {
public:
    bool inflate(const uint8_t *src, size_t src_len, std::vector<uint8_t> &out, size_t expected_size) {
        src_ = src;
        src_len_ = src_len;
        bit_pos_ = 0;
        out.clear();
        if (expected_size > 0 && expected_size <= 512ULL * 1024ULL * 1024ULL) {
            out.reserve(expected_size);
        }

        uint32_t bfinal = 0;
        do {
            if (!read_bits(1, bfinal)) return false;
            uint32_t btype = 0;
            if (!read_bits(2, btype)) return false;

            if (btype == 0) {
                // Stored uncompressed block
                align_byte();
                size_t byte_pos = bit_pos_ >> 3;
                if (byte_pos + 4 > src_len_) return false;
                uint16_t len = rd_u16(src_ + byte_pos);
                uint16_t nlen = rd_u16(src_ + byte_pos + 2);
                if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) return false;
                byte_pos += 4;
                if (byte_pos + len > src_len_) return false;
                out.insert(out.end(), src_ + byte_pos, src_ + byte_pos + len);
                bit_pos_ = (byte_pos + len) << 3;
            } else if (btype == 1 || btype == 2) {
                HuffTable litlen_tab, dist_tab;
                if (btype == 1) {
                    build_fixed_tables(litlen_tab, dist_tab);
                } else {
                    if (!read_dynamic_tables(litlen_tab, dist_tab)) return false;
                }
                if (!decode_huffman_block(litlen_tab, dist_tab, out)) return false;
            } else {
                return false;
            }
        } while (!bfinal);
        return true;
    }

private:
    static constexpr int kMaxBits = 15;
    struct HuffTable {
        std::array<uint16_t, kMaxBits + 1> count{};
        std::vector<uint16_t> symbols;
    };

    const uint8_t *src_ = nullptr;
    size_t src_len_ = 0;
    size_t bit_pos_ = 0;

    bool read_bits(int n, uint32_t &val) {
        if (bit_pos_ + static_cast<size_t>(n) > src_len_ * 8ULL) return false;
        uint32_t res = 0;
        for (int i = 0; i < n; ++i) {
            size_t b = bit_pos_ + static_cast<size_t>(i);
            uint32_t bit = (src_[b >> 3] >> (b & 7u)) & 1u;
            res |= (bit << i);
        }
        bit_pos_ += static_cast<size_t>(n);
        val = res;
        return true;
    }

    void align_byte() {
        size_t rem = bit_pos_ & 7u;
        if (rem != 0) bit_pos_ += (8u - rem);
    }

    static bool build_table(const uint8_t *lengths, int num_syms, HuffTable &tab) {
        tab.count.fill(0);
        for (int i = 0; i < num_syms; ++i) {
            if (lengths[i] > kMaxBits) return false;
            tab.count[lengths[i]]++;
        }
        tab.count[0] = 0;
        std::array<uint16_t, kMaxBits + 1> offs{};
        uint16_t total = 0;
        for (int bits = 1; bits <= kMaxBits; ++bits) {
            offs[bits] = total;
            total = static_cast<uint16_t>(total + tab.count[bits]);
        }
        tab.symbols.assign(total, 0);
        for (int i = 0; i < num_syms; ++i) {
            uint8_t l = lengths[i];
            if (l != 0) {
                tab.symbols[offs[l]++] = static_cast<uint16_t>(i);
            }
        }
        return true;
    }

    static void build_fixed_tables(HuffTable &litlen, HuffTable &dist) {
        uint8_t ll[288];
        for (int i = 0; i <= 143; ++i) ll[i] = 8;
        for (int i = 144; i <= 255; ++i) ll[i] = 9;
        for (int i = 256; i <= 279; ++i) ll[i] = 7;
        for (int i = 280; i <= 287; ++i) ll[i] = 8;
        build_table(ll, 288, litlen);
        uint8_t dl[32];
        std::fill(std::begin(dl), std::end(dl), static_cast<uint8_t>(5));
        build_table(dl, 32, dist);
    }

    bool decode_sym(const HuffTable &tab, uint16_t &sym) {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            if (bit_pos_ >= src_len_ * 8ULL) return false;
            int bit = (src_[bit_pos_ >> 3] >> (bit_pos_ & 7u)) & 1;
            ++bit_pos_;
            code = (code << 1) | bit;
            int cnt = tab.count[len];
            if (code - cnt < first) {
                size_t idx = static_cast<size_t>(index + (code - first));
                if (idx >= tab.symbols.size()) return false;
                sym = tab.symbols[idx];
                return true;
            }
            index += cnt;
            first = (first + cnt) << 1;
        }
        return false;
    }

    bool read_dynamic_tables(HuffTable &litlen, HuffTable &dist) {
        uint32_t hlit = 0, hdist = 0, hclen = 0;
        if (!read_bits(5, hlit) || !read_bits(5, hdist) || !read_bits(4, hclen)) return false;
        int nlit = static_cast<int>(hlit) + 257;
        int ndist = static_cast<int>(hdist) + 1;
        int nclen = static_cast<int>(hclen) + 4;
        if (nlit > 286 || ndist > 30) return false;

        static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        uint8_t clen_lens[19] = {};
        for (int i = 0; i < nclen; ++i) {
            uint32_t v = 0;
            if (!read_bits(3, v)) return false;
            clen_lens[kOrder[i]] = static_cast<uint8_t>(v);
        }
        HuffTable clen_tab;
        if (!build_table(clen_lens, 19, clen_tab)) return false;

        std::vector<uint8_t> lens(static_cast<size_t>(nlit + ndist), 0);
        int i = 0;
        while (i < nlit + ndist) {
            uint16_t sym = 0;
            if (!decode_sym(clen_tab, sym)) return false;
            if (sym < 16) {
                lens[static_cast<size_t>(i++)] = static_cast<uint8_t>(sym);
            } else if (sym == 16) {
                if (i == 0) return false;
                uint32_t rep = 0;
                if (!read_bits(2, rep)) return false;
                uint8_t prev = lens[static_cast<size_t>(i - 1)];
                int cnt = static_cast<int>(rep) + 3;
                if (i + cnt > nlit + ndist) return false;
                for (int k = 0; k < cnt; ++k) lens[static_cast<size_t>(i++)] = prev;
            } else if (sym == 17) {
                uint32_t rep = 0;
                if (!read_bits(3, rep)) return false;
                int cnt = static_cast<int>(rep) + 3;
                if (i + cnt > nlit + ndist) return false;
                i += cnt;
            } else if (sym == 18) {
                uint32_t rep = 0;
                if (!read_bits(7, rep)) return false;
                int cnt = static_cast<int>(rep) + 11;
                if (i + cnt > nlit + ndist) return false;
                i += cnt;
            } else {
                return false;
            }
        }
        return build_table(lens.data(), nlit, litlen) &&
               build_table(lens.data() + nlit, ndist, dist);
    }

    bool decode_huffman_block(const HuffTable &litlen, const HuffTable &dist, std::vector<uint8_t> &out) {
        static constexpr uint16_t kLenBase[29] = {
            3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
            35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
        };
        static constexpr uint8_t kLenExtra[29] = {
            0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
            3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
        };
        static constexpr uint16_t kDistBase[30] = {
            1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
            257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
        };
        static constexpr uint8_t kDistExtra[30] = {
            0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
            7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
        };

        for (;;) {
            uint16_t sym = 0;
            if (!decode_sym(litlen, sym)) return false;
            if (sym < 256) {
                out.push_back(static_cast<uint8_t>(sym));
            } else if (sym == 256) {
                return true;
            } else {
                int lidx = static_cast<int>(sym) - 257;
                if (lidx < 0 || lidx >= 29) return false;
                uint32_t lex = 0;
                if (kLenExtra[lidx] > 0 && !read_bits(kLenExtra[lidx], lex)) return false;
                size_t length = static_cast<size_t>(kLenBase[lidx]) + lex;

                uint16_t dsym = 0;
                if (!decode_sym(dist, dsym) || dsym >= 30) return false;
                uint32_t dex = 0;
                if (kDistExtra[dsym] > 0 && !read_bits(kDistExtra[dsym], dex)) return false;
                size_t distance = static_cast<size_t>(kDistBase[dsym]) + dex;
                if (distance == 0 || distance > out.size()) return false;

                size_t start = out.size() - distance;
                for (size_t k = 0; k < length; ++k) {
                    out.push_back(out[start + k]);
                }
            }
        }
    }
};

struct ExtractResult {
    bool ok = false;
    bool cancelled = false;
    int files_extracted = 0;
    std::string error;
};

// Extract ZIP safely to dest_dir with strict zip-slip checks, CRC32 check, and progress callback
inline ExtractResult extract_zip_safe(
    const fs::path &zip_path,
    const fs::path &dest_dir,
    const std::atomic<bool> &cancel_flag,
    const std::function<void(uint64_t done_bytes, uint64_t total_bytes, const std::string &entry_name)> &progress_cb
) {
    ExtractResult res;
    std::ifstream in(zip_path, std::ios::binary | std::ios::ate);
    if (!in) {
        res.error = "Не удалось открыть ZIP-архив для распаковки.";
        return res;
    }
    std::streamsize sz = in.tellg();
    if (sz < 22) {
        res.error = "Архив повреждён (слишком малый размер).";
        return res;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char *>(buf.data()), sz)) {
        res.error = "Ошибка чтения ZIP-архива.";
        return res;
    }
    in.close();

    // Locate End of Central Directory (EOCD: 0x06054b50)
    size_t eocd_pos = std::string::npos;
    size_t min_pos = (buf.size() > 65557) ? (buf.size() - 65557) : 0;
    for (size_t i = buf.size() - 22; ; --i) {
        if (rd_u32(buf.data() + i) == 0x06054B50u) {
            uint16_t comment_len = rd_u16(buf.data() + i + 20);
            if (i + 22 + comment_len == buf.size()) {
                eocd_pos = i;
                break;
            }
        }
        if (i == min_pos) break;
    }
    if (eocd_pos == std::string::npos) {
        res.error = "Не найден заголовок центрального каталога ZIP.";
        return res;
    }

    uint16_t total_entries = rd_u16(buf.data() + eocd_pos + 10);
    uint32_t cd_size = rd_u32(buf.data() + eocd_pos + 12);
    uint32_t cd_off = rd_u32(buf.data() + eocd_pos + 16);
    if (static_cast<uint64_t>(cd_off) + static_cast<uint64_t>(cd_size) > buf.size()) {
        res.error = "Повреждённый центральный каталог ZIP.";
        return res;
    }

    struct Entry {
        std::string name;
        fs::path rel_path;
        bool is_dir = false;
        uint16_t method = 0;
        uint32_t crc = 0;
        uint64_t comp_size = 0;
        uint64_t uncomp_size = 0;
        uint64_t local_off = 0;
    };

    std::vector<Entry> entries;
    entries.reserve(total_entries);
    uint64_t total_uncomp = 0;

    size_t p = cd_off;
    for (uint16_t idx = 0; idx < total_entries; ++idx) {
        if (p + 46 > buf.size() || rd_u32(buf.data() + p) != 0x02014B50u) {
            res.error = "Повреждённая запись в каталоге ZIP.";
            return res;
        }
        Entry e;
        e.method = rd_u16(buf.data() + p + 10);
        e.crc = rd_u32(buf.data() + p + 16);
        e.comp_size = rd_u32(buf.data() + p + 20);
        e.uncomp_size = rd_u32(buf.data() + p + 24);
        uint16_t nlen = rd_u16(buf.data() + p + 28);
        uint16_t xlen = rd_u16(buf.data() + p + 30);
        uint16_t clen = rd_u16(buf.data() + p + 32);
        e.local_off = rd_u32(buf.data() + p + 42);
        if (p + 46 + nlen + xlen + clen > buf.size()) {
            res.error = "Усечённая запись в каталоге ZIP.";
            return res;
        }
        e.name.assign(reinterpret_cast<const char *>(buf.data() + p + 46), nlen);
        // Handle optional ZIP64 extra field (0x0001)
        size_t xp = p + 46 + nlen;
        size_t xend = xp + xlen;
        while (xp + 4 <= xend) {
            uint16_t hdr_id = rd_u16(buf.data() + xp);
            uint16_t dsz = rd_u16(buf.data() + xp + 2);
            xp += 4;
            if (xp + dsz > xend) break;
            if (hdr_id == 0x0001u) {
                size_t zp = xp;
                if (e.uncomp_size == 0xFFFFFFFFu && zp + 8 <= xp + dsz) { e.uncomp_size = rd_u64(buf.data() + zp); zp += 8; }
                if (e.comp_size == 0xFFFFFFFFu && zp + 8 <= xp + dsz) { e.comp_size = rd_u64(buf.data() + zp); zp += 8; }
                if (e.local_off == 0xFFFFFFFFu && zp + 8 <= xp + dsz) { e.local_off = rd_u64(buf.data() + zp); zp += 8; }
            }
            xp += dsz;
        }
        p += 46 + nlen + xlen + clen;

        e.is_dir = (!e.name.empty() && (e.name.back() == '/' || e.name.back() == '\\'));
        if (!sanitize_relative_path(e.name, e.rel_path)) {
            res.error = "Заблокирован небезопасный путь в архиве (zip-slip): " + e.name;
            return res;
        }
        if (!e.is_dir) total_uncomp += e.uncomp_size;
        entries.push_back(std::move(e));
    }

    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    fs::path canon_root = fs::weakly_canonical(dest_dir, ec);
    if (ec) canon_root = dest_dir;

    uint64_t done_bytes = 0;
    Inflater inflater;
    std::vector<uint8_t> inflated;

    for (const Entry &e : entries) {
        if (cancel_flag.load()) {
            res.cancelled = true;
            res.error = "Распаковка отменена пользователем.";
            return res;
        }
        fs::path out_path = dest_dir / e.rel_path;
        // Double-check resolved path stays strictly inside dest_dir
        fs::path canon_out = fs::weakly_canonical(out_path, ec);
        if (!ec) {
            std::wstring cr = canon_root.wstring();
            std::wstring co = canon_out.wstring();
            if (co.size() < cr.size() || co.compare(0, cr.size(), cr) != 0) {
                res.error = "Обнаружен выход за пределы каталога установки (zip-slip).";
                return res;
            }
        }
        if (e.is_dir) {
            fs::create_directories(out_path, ec);
            continue;
        }
        if (e.local_off + 30 > buf.size() || rd_u32(buf.data() + e.local_off) != 0x04034B50u) {
            res.error = "Повреждённый локальный заголовок ZIP: " + e.name;
            return res;
        }
        uint16_t lnlen = rd_u16(buf.data() + e.local_off + 26);
        uint16_t lxlen = rd_u16(buf.data() + e.local_off + 28);
        uint64_t data_off = e.local_off + 30 + lnlen + lxlen;
        if (data_off + e.comp_size > buf.size()) {
            res.error = "Усечённые данные файла в ZIP: " + e.name;
            return res;
        }
        const uint8_t *cdata = buf.data() + data_off;
        const uint8_t *final_data = nullptr;
        size_t final_len = 0;

        if (e.method == 0) {
            if (e.comp_size != e.uncomp_size) {
                res.error = "Некорректный размер Stored-файла в ZIP: " + e.name;
                return res;
            }
            final_data = cdata;
            final_len = static_cast<size_t>(e.uncomp_size);
        } else if (e.method == 8) {
            if (!inflater.inflate(cdata, static_cast<size_t>(e.comp_size), inflated, static_cast<size_t>(e.uncomp_size))) {
                res.error = "Ошибка распаковки DEFLATE для файла: " + e.name;
                return res;
            }
            if (inflated.size() != e.uncomp_size) {
                res.error = "Размер после распаковки не совпадает: " + e.name;
                return res;
            }
            final_data = inflated.data();
            final_len = inflated.size();
        } else {
            res.error = "Неподдерживаемый метод сжатия ZIP (" + std::to_string(e.method) + "): " + e.name;
            return res;
        }

        uint32_t actual_crc = crc32_update(0u, final_data, final_len);
        if (actual_crc != e.crc) {
            res.error = "Ошибка CRC32 при распаковке файла: " + e.name;
            return res;
        }

        fs::create_directories(out_path.parent_path(), ec);
        std::ofstream out_f(out_path, std::ios::binary | std::ios::trunc);
        if (!out_f) {
            res.error = "Не удалось записать файл: " + e.name;
            return res;
        }
        if (final_len > 0) {
            out_f.write(reinterpret_cast<const char *>(final_data), static_cast<std::streamsize>(final_len));
        }
        if (!out_f.good()) {
            res.error = "Ошибка записи на диск: " + e.name;
            return res;
        }
        out_f.close();

        res.files_extracted++;
        done_bytes += e.uncomp_size;
        if (progress_cb) progress_cb(done_bytes, std::max<uint64_t>(1, total_uncomp), e.name);
    }

    res.ok = true;
    return res;
}

} // namespace pw_zip
