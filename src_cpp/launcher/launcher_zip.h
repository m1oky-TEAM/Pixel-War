#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace pw_zip {

namespace fs = std::filesystem;

inline uint16_t rd16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline uint32_t rd32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline void wr16(std::vector<uint8_t> &out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}
inline void wr32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

inline uint32_t crc32_compute(const uint8_t *data, size_t len) {
    static uint32_t tbl[256] = {};
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            tbl[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = tbl[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

// Strict Zip-Slip & Windows path safety validator
inline bool is_safe_archive_relpath(const std::string &name) {
    if (name.empty() || name.size() > 512) return false;
    if (name[0] == '/' || name[0] == '\\') return false;
    if (name.find(':') != std::string::npos) return false;
    if (name.find('\0') != std::string::npos) return false;

    size_t i = 0;
    while (i < name.size()) {
        size_t j = name.find_first_of("/\\", i);
        if (j == std::string::npos) j = name.size();
        std::string comp = name.substr(i, j - i);
        if (comp == ".." || comp == ".") return false;
        if (!comp.empty()) {
            // Check Windows reserved device names (CON, PRN, AUX, NUL, COM1-9, LPT1-9)
            std::string up;
            for (char c : comp) {
                if (c == '.') break;
                up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            }
            if (up == "CON" || up == "PRN" || up == "AUX" || up == "NUL") return false;
            if (up.size() == 4 && (up.rfind("COM", 0) == 0 || up.rfind("LPT", 0) == 0) &&
                up[3] >= '1' && up[3] <= '9') {
                return false;
            }
        }
        i = (j < name.size()) ? (j + 1) : j;
    }
    return true;
}

// Minimal RFC 1951 Deflate decompressor (zero external dependencies)
class Inflater {
public:
    Inflater(const uint8_t *src, size_t len) : src_(src), len_(len) {}

    bool inflate(std::vector<uint8_t> &out, size_t expected_size) {
        out.clear();
        if (expected_size > 0 && expected_size <= 512u * 1024u * 1024u) {
            out.reserve(expected_size);
        }
        bool bfinal = false;
        while (!bfinal) {
            uint32_t bf = 0, btype = 0;
            if (!read_bits(1, bf) || !read_bits(2, btype)) return false;
            bfinal = (bf != 0);
            if (btype == 0) {
                align_byte();
                if (byte_pos_ + 4 > len_) return false;
                uint16_t blen = rd16(src_ + byte_pos_);
                uint16_t nlen = rd16(src_ + byte_pos_ + 2);
                byte_pos_ += 4;
                if (static_cast<uint16_t>(~blen) != nlen) return false;
                if (byte_pos_ + blen > len_) return false;
                if (out.size() + blen > 1024u * 1024u * 1024u) return false;
                out.insert(out.end(), src_ + byte_pos_, src_ + byte_pos_ + blen);
                byte_pos_ += blen;
            } else if (btype == 1) {
                HuffTable lit, dist;
                build_fixed(lit, dist);
                if (!decode_block(lit, dist, out)) return false;
            } else if (btype == 2) {
                HuffTable lit, dist;
                if (!read_dynamic_tables(lit, dist)) return false;
                if (!decode_block(lit, dist, out)) return false;
            } else {
                return false;
            }
        }
        return true;
    }

private:
    struct HuffTable {
        static constexpr int MAX_BITS = 15;
        uint16_t counts[MAX_BITS + 1] = {};
        uint16_t symbols[320] = {};
    };

    const uint8_t *src_ = nullptr;
    size_t len_ = 0;
    size_t byte_pos_ = 0;
    uint32_t bit_buf_ = 0;
    int bit_cnt_ = 0;

    void align_byte() {
        bit_buf_ = 0;
        bit_cnt_ = 0;
    }

    bool read_bits(int n, uint32_t &out) {
        while (bit_cnt_ < n) {
            if (byte_pos_ >= len_) return false;
            bit_buf_ |= static_cast<uint32_t>(src_[byte_pos_++]) << bit_cnt_;
            bit_cnt_ += 8;
        }
        out = bit_buf_ & ((1u << n) - 1u);
        bit_buf_ >>= n;
        bit_cnt_ -= n;
        return true;
    }

    static bool build_table(const uint8_t *lengths, int n, HuffTable &t) {
        std::memset(t.counts, 0, sizeof(t.counts));
        for (int i = 0; i < n; ++i) {
            if (lengths[i] > HuffTable::MAX_BITS) return false;
            t.counts[lengths[i]]++;
        }
        if (t.counts[0] == n) return true;
        int left = 1;
        for (int b = 1; b <= HuffTable::MAX_BITS; ++b) {
            left <<= 1;
            left -= t.counts[b];
            if (left < 0) return false;
        }
        uint16_t offs[HuffTable::MAX_BITS + 1] = {};
        for (int b = 1; b < HuffTable::MAX_BITS; ++b) {
            offs[b + 1] = static_cast<uint16_t>(offs[b] + t.counts[b]);
        }
        for (int sym = 0; sym < n; ++sym) {
            if (lengths[sym] != 0) {
                t.symbols[offs[lengths[sym]]++] = static_cast<uint16_t>(sym);
            }
        }
        return true;
    }

    bool decode_sym(const HuffTable &t, int &sym) {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= HuffTable::MAX_BITS; ++len) {
            uint32_t bit = 0;
            if (!read_bits(1, bit)) return false;
            code |= static_cast<int>(bit);
            int cnt = t.counts[len];
            if (code - cnt < first) {
                sym = t.symbols[index + (code - first)];
                return true;
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }
        return false;
    }

    static void build_fixed(HuffTable &lit, HuffTable &dist) {
        uint8_t ll[288];
        for (int i = 0; i <= 143; ++i) ll[i] = 8;
        for (int i = 144; i <= 255; ++i) ll[i] = 9;
        for (int i = 256; i <= 279; ++i) ll[i] = 7;
        for (int i = 280; i <= 287; ++i) ll[i] = 8;
        build_table(ll, 288, lit);
        uint8_t dl[32];
        std::memset(dl, 5, sizeof(dl));
        build_table(dl, 32, dist);
    }

    bool read_dynamic_tables(HuffTable &lit, HuffTable &dist) {
        uint32_t hlit = 0, hdist = 0, hclen = 0;
        if (!read_bits(5, hlit) || !read_bits(5, hdist) || !read_bits(4, hclen)) return false;
        const int nlit = static_cast<int>(hlit) + 257;
        const int ndist = static_cast<int>(hdist) + 1;
        const int nclen = static_cast<int>(hclen) + 4;
        if (nlit > 286 || ndist > 30) return false;

        static const uint8_t kOrder[19] = {
            16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
        };
        uint8_t clen_lens[19] = {};
        for (int i = 0; i < nclen; ++i) {
            uint32_t v = 0;
            if (!read_bits(3, v)) return false;
            clen_lens[kOrder[i]] = static_cast<uint8_t>(v);
        }
        HuffTable ct;
        if (!build_table(clen_lens, 19, ct)) return false;

        uint8_t all_lens[320] = {};
        int total = nlit + ndist;
        int idx = 0;
        while (idx < total) {
            int s = 0;
            if (!decode_sym(ct, s)) return false;
            if (s < 16) {
                all_lens[idx++] = static_cast<uint8_t>(s);
            } else {
                uint8_t val = 0;
                uint32_t rep = 0;
                if (s == 16) {
                    if (idx == 0) return false;
                    val = all_lens[idx - 1];
                    if (!read_bits(2, rep)) return false;
                    rep += 3;
                } else if (s == 17) {
                    if (!read_bits(3, rep)) return false;
                    rep += 3;
                } else if (s == 18) {
                    if (!read_bits(7, rep)) return false;
                    rep += 11;
                } else {
                    return false;
                }
                if (idx + static_cast<int>(rep) > total) return false;
                for (uint32_t k = 0; k < rep; ++k) all_lens[idx++] = val;
            }
        }
        return build_table(all_lens, nlit, lit) && build_table(all_lens + nlit, ndist, dist);
    }

    bool decode_block(const HuffTable &lit, const HuffTable &dist, std::vector<uint8_t> &out) {
        static const uint16_t kLenBase[29] = {
            3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
            35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
        };
        static const uint8_t kLenExtra[29] = {
            0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
            3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
        };
        static const uint16_t kDistBase[30] = {
            1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
            257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
            8193, 12289, 16385, 24577
        };
        static const uint8_t kDistExtra[30] = {
            0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
            7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
        };

        for (;;) {
            int s = 0;
            if (!decode_sym(lit, s)) return false;
            if (s < 256) {
                if (out.size() >= 1024u * 1024u * 1024u) return false;
                out.push_back(static_cast<uint8_t>(s));
            } else if (s == 256) {
                return true;
            } else if (s <= 285) {
                int li = s - 257;
                uint32_t ex = 0;
                if (kLenExtra[li] > 0 && !read_bits(kLenExtra[li], ex)) return false;
                size_t match_len = kLenBase[li] + ex;

                int ds = 0;
                if (!decode_sym(dist, ds) || ds >= 30) return false;
                uint32_t dex = 0;
                if (kDistExtra[ds] > 0 && !read_bits(kDistExtra[ds], dex)) return false;
                size_t match_dist = kDistBase[ds] + dex;
                if (match_dist == 0 || match_dist > out.size()) return false;
                if (out.size() + match_len > 1024u * 1024u * 1024u) return false;

                size_t src_i = out.size() - match_dist;
                for (size_t k = 0; k < match_len; ++k) {
                    out.push_back(out[src_i + k]);
                }
            } else {
                return false;
            }
        }
    }
};

struct CentralEntry {
    std::string name;
    uint16_t version_made = 0;
    uint16_t method = 0;
    uint32_t crc32 = 0;
    uint32_t comp_size = 0;
    uint32_t uncomp_size = 0;
    uint32_t ext_attr = 0;
    uint32_t local_offset = 0;
};

// Safe ZIP extractor with Zip-Slip, symlink, and zip-bomb defense
inline bool extract_zip_safe(const fs::path &zip_path,
                             const fs::path &dest_dir,
                             std::atomic<bool> &cancel_flag,
                             const std::function<void(size_t, size_t, const std::string &)> &on_entry,
                             std::string &out_err) {
    std::ifstream f(zip_path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        out_err = "Не удалось открыть ZIP-архив для распаковки";
        return false;
    }
    const std::streamoff total_len_off = f.tellg();
    if (total_len_off < 22) {
        out_err = "Архив повреждён (слишком малый размер)";
        return false;
    }
    const uint64_t file_len = static_cast<uint64_t>(total_len_off);

    const uint64_t search_len = std::min<uint64_t>(file_len, 65557ull);
    std::vector<uint8_t> tail(static_cast<size_t>(search_len));
    f.seekg(static_cast<std::streamoff>(file_len - search_len));
    f.read(reinterpret_cast<char *>(tail.data()), static_cast<std::streamsize>(search_len));

    int eocd_pos = -1;
    for (int i = static_cast<int>(tail.size()) - 22; i >= 0; --i) {
        if (rd32(tail.data() + i) == 0x06054B50u) {
            eocd_pos = i;
            break;
        }
    }
    if (eocd_pos < 0) {
        out_err = "Не найдена структура ZIP (EOCD)";
        return false;
    }

    uint16_t num_entries = rd16(tail.data() + eocd_pos + 10);
    uint32_t cd_size = rd32(tail.data() + eocd_pos + 12);
    uint32_t cd_offset = rd32(tail.data() + eocd_pos + 16);
    if (static_cast<uint64_t>(cd_offset) + cd_size > file_len) {
        out_err = "Повреждённый каталог ZIP-архива";
        return false;
    }

    std::vector<uint8_t> cd(cd_size);
    f.seekg(static_cast<std::streamoff>(cd_offset));
    f.read(reinterpret_cast<char *>(cd.data()), static_cast<std::streamsize>(cd_size));

    std::vector<CentralEntry> entries;
    entries.reserve(num_entries);
    uint64_t total_uncompressed_bytes = 0;
    constexpr uint64_t kMaxTotalExtractBytes = 2ull * 1024ull * 1024ull * 1024ull; // 2 GB cap

    size_t pos = 0;
    while (pos + 46 <= cd.size()) {
        if (rd32(cd.data() + pos) != 0x02014B50u) break;
        CentralEntry ce;
        ce.version_made = rd16(cd.data() + pos + 4);
        ce.method = rd16(cd.data() + pos + 10);
        ce.crc32 = rd32(cd.data() + pos + 16);
        ce.comp_size = rd32(cd.data() + pos + 20);
        ce.uncomp_size = rd32(cd.data() + pos + 24);
        uint16_t name_len = rd16(cd.data() + pos + 28);
        uint16_t extra_len = rd16(cd.data() + pos + 30);
        uint16_t comm_len = rd16(cd.data() + pos + 32);
        ce.ext_attr = rd32(cd.data() + pos + 38);
        ce.local_offset = rd32(cd.data() + pos + 42);
        if (pos + 46 + name_len + extra_len + comm_len > cd.size()) {
            out_err = "Повреждена запись в каталоге ZIP";
            return false;
        }
        ce.name.assign(reinterpret_cast<const char *>(cd.data() + pos + 46), name_len);
        pos += 46 + name_len + extra_len + comm_len;

        // Defense 1: Zip-Slip / path traversal
        if (!is_safe_archive_relpath(ce.name)) {
            out_err = "Обнаружен опасный путь в архиве (zip-slip): " + ce.name;
            return false;
        }

        // Defense 2: UNIX symlink entries inside ZIP
        const uint8_t host_os = static_cast<uint8_t>((ce.version_made >> 8) & 0xFFu);
        const uint32_t unix_mode = (ce.ext_attr >> 16) & 0xFFFFu;
        if (host_os == 3 && (unix_mode & 0170000u) == 0120000u) {
            out_err = "Символические ссылки внутри архива запрещены: " + ce.name;
            return false;
        }

        // Defense 3: Zip-bomb total extracted size cap
        total_uncompressed_bytes += ce.uncomp_size;
        if (total_uncompressed_bytes > kMaxTotalExtractBytes) {
            out_err = "Превышен безопасный лимит объёма распаковки архива";
            return false;
        }

        entries.push_back(std::move(ce));
    }

    if (entries.empty()) {
        out_err = "ZIP-архив не содержит файлов";
        return false;
    }

    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    const fs::path canon_dest = fs::weakly_canonical(dest_dir, ec);

    for (size_t i = 0; i < entries.size(); ++i) {
        if (cancel_flag.load()) {
            out_err = "Отменено пользователем";
            return false;
        }
        const auto &ce = entries[i];
        if (on_entry) on_entry(i + 1, entries.size(), ce.name);

        std::u8string u8name(reinterpret_cast<const char8_t *>(ce.name.data()), ce.name.size());
        fs::path target = dest_dir / fs::path(u8name);
        fs::path canon_target = fs::weakly_canonical(target, ec);
        std::wstring d_str = canon_dest.wstring();
        std::wstring t_str = canon_target.wstring();
        if (!d_str.empty() && d_str.back() != L'\\' && d_str.back() != L'/') d_str.push_back(L'\\');
        if (t_str.size() < d_str.size() || t_str.compare(0, d_str.size(), d_str) != 0) {
            out_err = "Блокирован выход за пределы папки распаковки: " + ce.name;
            return false;
        }

        if (!ce.name.empty() && (ce.name.back() == '/' || ce.name.back() == '\\')) {
            fs::create_directories(target, ec);
            continue;
        }

        if (static_cast<uint64_t>(ce.local_offset) + 30 > file_len) {
            out_err = "Некорректное смещение локального заголовка ZIP";
            return false;
        }
        uint8_t lh[30];
        f.seekg(static_cast<std::streamoff>(ce.local_offset));
        f.read(reinterpret_cast<char *>(lh), 30);
        if (rd32(lh) != 0x04034B50u) {
            out_err = "Неверная сигнатура локального заголовка ZIP";
            return false;
        }
        uint16_t l_name = rd16(lh + 26);
        uint16_t l_extra = rd16(lh + 28);
        uint64_t data_off = static_cast<uint64_t>(ce.local_offset) + 30 + l_name + l_extra;
        if (data_off + ce.comp_size > file_len) {
            out_err = "Усечённые данные файла в ZIP: " + ce.name;
            return false;
        }

        std::vector<uint8_t> comp(ce.comp_size);
        if (ce.comp_size > 0) {
            f.seekg(static_cast<std::streamoff>(data_off));
            f.read(reinterpret_cast<char *>(comp.data()), static_cast<std::streamsize>(ce.comp_size));
        }

        std::vector<uint8_t> plain;
        if (ce.method == 0) {
            plain = std::move(comp);
        } else if (ce.method == 8) {
            Inflater inf(comp.data(), comp.size());
            if (!inf.inflate(plain, ce.uncomp_size)) {
                out_err = "Ошибка распаковки Deflate: " + ce.name;
                return false;
            }
        } else {
            out_err = "Неподдерживаемый метод сжатия ZIP (" + std::to_string(ce.method) + ")";
            return false;
        }

        if (plain.size() != ce.uncomp_size || crc32_compute(plain.data(), plain.size()) != ce.crc32) {
            out_err = "Несовпадение контрольной суммы CRC32 в архиве: " + ce.name;
            return false;
        }

        fs::create_directories(target.parent_path(), ec);
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            out_err = "Не удалось записать распакованный файл: " + ce.name;
            return false;
        }
        if (!plain.empty()) {
            out.write(reinterpret_cast<const char *>(plain.data()), static_cast<std::streamsize>(plain.size()));
        }
        if (!out.good()) {
            out.close();
            out_err = "Ошибка записи на диск при распаковке: " + ce.name;
            return false;
        }
        out.close();
    }

    return true;
}

// ============================================================================
// Pure C++20 ZIP Writer (PKZIP Store with UTF-8 filenames + IEEE CRC-32)
// Used for diagnostic log bundle ("Собрать логи (.zip)") without external tools
// ============================================================================
struct ZipWriteEntry {
    std::string archive_name; // UTF-8 relative path inside zip
    std::vector<uint8_t> data;
};

inline bool create_zip_from_entries(const fs::path &zip_out_path,
                                    const std::vector<ZipWriteEntry> &entries,
                                    std::string &out_err) {
    std::error_code ec;
    if (zip_out_path.has_parent_path()) {
        fs::create_directories(zip_out_path.parent_path(), ec);
    }

    // Current local time -> DOS time/date
    std::time_t now = std::time(nullptr);
    std::tm tm_now{};
    localtime_s(&tm_now, &now);
    const uint16_t dos_time = static_cast<uint16_t>(
        ((tm_now.tm_hour & 0x1F) << 11) |
        ((tm_now.tm_min & 0x3F) << 5) |
        ((tm_now.tm_sec / 2) & 0x1F)
    );
    const uint16_t dos_date = static_cast<uint16_t>(
        ((std::max(0, tm_now.tm_year - 80) & 0x7F) << 9) |
        (((tm_now.tm_mon + 1) & 0x0F) << 5) |
        (tm_now.tm_mday & 0x1F)
    );

    std::ofstream out(zip_out_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        out_err = "Не удалось создать ZIP-архив для логов";
        return false;
    }

    struct CdRec {
        std::string name;
        uint32_t crc = 0;
        uint32_t size = 0;
        uint32_t local_off = 0;
    };
    std::vector<CdRec> cd_recs;
    cd_recs.reserve(entries.size());
    uint64_t offset = 0;

    for (const auto &e : entries) {
        if (!is_safe_archive_relpath(e.archive_name)) continue;
        if (e.data.size() > 0xFFFFFFFFu || offset > 0xFFFFFFFFu) {
            out_err = "Слишком большой файл для ZIP-архива логов";
            return false;
        }
        const uint32_t crc = crc32_compute(e.data.data(), e.data.size());
        const uint32_t sz = static_cast<uint32_t>(e.data.size());
        const uint16_t nlen = static_cast<uint16_t>(e.archive_name.size());

        std::vector<uint8_t> lh;
        lh.reserve(30 + nlen);
        wr32(lh, 0x04034B50u); // Local file header signature
        wr16(lh, 20);          // Version needed (2.0)
        wr16(lh, 0x0800u);     // General purpose bit 11: UTF-8 filename
        wr16(lh, 0);           // Method 0: Store
        wr16(lh, dos_time);
        wr16(lh, dos_date);
        wr32(lh, crc);
        wr32(lh, sz);
        wr32(lh, sz);
        wr16(lh, nlen);
        wr16(lh, 0);           // Extra field len
        lh.insert(lh.end(), e.archive_name.begin(), e.archive_name.end());

        out.write(reinterpret_cast<const char *>(lh.data()), static_cast<std::streamsize>(lh.size()));
        if (!e.data.empty()) {
            out.write(reinterpret_cast<const char *>(e.data.data()), static_cast<std::streamsize>(e.data.size()));
        }
        if (!out.good()) {
            out_err = "Ошибка записи в ZIP-архив логов";
            return false;
        }

        cd_recs.push_back(CdRec{e.archive_name, crc, sz, static_cast<uint32_t>(offset)});
        offset += lh.size() + sz;
    }

    const uint32_t cd_offset = static_cast<uint32_t>(offset);
    std::vector<uint8_t> cd;
    for (const auto &r : cd_recs) {
        const uint16_t nlen = static_cast<uint16_t>(r.name.size());
        wr32(cd, 0x02014B50u); // Central directory header signature
        wr16(cd, 20);          // Version made by
        wr16(cd, 20);          // Version needed
        wr16(cd, 0x0800u);     // UTF-8 filename
        wr16(cd, 0);           // Store
        wr16(cd, dos_time);
        wr16(cd, dos_date);
        wr32(cd, r.crc);
        wr32(cd, r.size);
        wr32(cd, r.size);
        wr16(cd, nlen);
        wr16(cd, 0);           // Extra
        wr16(cd, 0);           // Comment
        wr16(cd, 0);           // Disk start
        wr16(cd, 0);           // Internal attrs
        wr32(cd, 0);           // External attrs
        wr32(cd, r.local_off);
        cd.insert(cd.end(), r.name.begin(), r.name.end());
    }

    std::vector<uint8_t> eocd;
    wr32(eocd, 0x06054B50u);
    wr16(eocd, 0);
    wr16(eocd, 0);
    wr16(eocd, static_cast<uint16_t>(cd_recs.size()));
    wr16(eocd, static_cast<uint16_t>(cd_recs.size()));
    wr32(eocd, static_cast<uint32_t>(cd.size()));
    wr32(eocd, cd_offset);
    wr16(eocd, 0);

    if (!cd.empty()) {
        out.write(reinterpret_cast<const char *>(cd.data()), static_cast<std::streamsize>(cd.size()));
    }
    out.write(reinterpret_cast<const char *>(eocd.data()), static_cast<std::streamsize>(eocd.size()));
    out.flush();
    if (!out.good()) {
        out_err = "Ошибка завершения ZIP-архива логов";
        return false;
    }
    return true;
}

} // namespace pw_zip
