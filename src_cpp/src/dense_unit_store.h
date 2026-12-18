#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace godot {

// Data-Oriented dense contiguous unit storage with stable uint64_t IDs and O(1) flat open-addressed lookup.
// - Hot simulation & rendering loops iterate dense() sequentially in L1/L2 cache with zero pointer chasing.
// - Swap-and-pop removal keeps storage compact with zero per-tick allocations.
// - Valid IDs must be >= 1 and < UINT64_MAX (0 = empty slot, UINT64_MAX = tombstone).
template <typename T>
class DenseUnitStore {
public:
    static constexpr uint64_t kEmptyKey = 0ULL;
    static constexpr uint64_t kTombstoneKey = ~0ULL;

    struct Slot {
        uint64_t key = kEmptyKey;
        uint32_t idx = 0u;
    };

    DenseUnitStore() {
        rehash(64);
    }

    size_t size() const { return dense_.size(); }
    bool empty() const { return dense_.empty(); }

    void clear() {
        dense_.clear();
        for (auto &s : table_) {
            s.key = kEmptyKey;
            s.idx = 0u;
        }
        tombstones_ = 0;
    }

    void reserve(size_t n) {
        dense_.reserve(n);
        size_t need = 64;
        while (need < n * 2 + 16) need <<= 1;
        if (need > table_.size()) {
            rehash(need);
        }
    }

    std::vector<T> &dense() { return dense_; }
    const std::vector<T> &dense() const { return dense_; }

    T &at_dense(size_t dense_idx) { return dense_[dense_idx]; }
    const T &at_dense(size_t dense_idx) const { return dense_[dense_idx]; }

    int32_t find_index(uint64_t id) const {
        if (id == kEmptyKey || id == kTombstoneKey || table_.empty()) return -1;
        const size_t mask = table_.size() - 1;
        size_t pos = hash_u64(id) & mask;
        for (size_t probes = 0; probes <= mask; ++probes) {
            const Slot &s = table_[pos];
            if (s.key == id) return static_cast<int32_t>(s.idx);
            if (s.key == kEmptyKey) return -1;
            pos = (pos + 1) & mask;
        }
        return -1;
    }

    bool contains(uint64_t id) const {
        return find_index(id) >= 0;
    }

    T *find_ptr(uint64_t id) {
        int32_t idx = find_index(id);
        return (idx >= 0) ? &dense_[static_cast<size_t>(idx)] : nullptr;
    }

    const T *find_ptr(uint64_t id) const {
        int32_t idx = find_index(id);
        return (idx >= 0) ? &dense_[static_cast<size_t>(idx)] : nullptr;
    }

    // Inserts a new unit or overwrites an existing unit with the same u.id. Returns dense index.
    uint32_t insert_or_assign(T u) {
        const uint64_t id = u.id;
        if (id == kEmptyKey || id == kTombstoneKey) return 0u;
        ensure_capacity_for_insert();

        const size_t mask = table_.size() - 1;
        size_t pos = hash_u64(id) & mask;
        size_t first_tomb = table_.size();

        for (size_t probes = 0; probes <= mask; ++probes) {
            Slot &s = table_[pos];
            if (s.key == id) {
                dense_[s.idx] = std::move(u);
                return s.idx;
            }
            if (s.key == kTombstoneKey) {
                if (first_tomb == table_.size()) first_tomb = pos;
            } else if (s.key == kEmptyKey) {
                size_t dst = (first_tomb != table_.size()) ? first_tomb : pos;
                if (dst == first_tomb && tombstones_ > 0) tombstones_--;
                uint32_t new_idx = static_cast<uint32_t>(dense_.size());
                dense_.push_back(std::move(u));
                table_[dst].key = id;
                table_[dst].idx = new_idx;
                return new_idx;
            }
            pos = (pos + 1) & mask;
        }

        // Table somehow saturated by tombstones: clean rehash and retry once.
        rehash(table_.size() * 2);
        return insert_or_assign(std::move(u));
    }

    bool erase_id(uint64_t id) {
        if (id == kEmptyKey || id == kTombstoneKey || table_.empty()) return false;
        const size_t mask = table_.size() - 1;
        size_t pos = hash_u64(id) & mask;
        for (size_t probes = 0; probes <= mask; ++probes) {
            Slot &s = table_[pos];
            if (s.key == id) {
                uint32_t rm_idx = s.idx;
                s.key = kTombstoneKey;
                s.idx = 0u;
                tombstones_++;

                const size_t last_idx = dense_.size() - 1;
                if (static_cast<size_t>(rm_idx) != last_idx) {
                    uint64_t moved_id = dense_[last_idx].id;
                    dense_[rm_idx] = std::move(dense_[last_idx]);
                    dense_.pop_back();
                    update_index_existing(moved_id, rm_idx);
                } else {
                    dense_.pop_back();
                }

                if (tombstones_ * 4 > table_.size() && table_.size() >= 64) {
                    size_t target = 64;
                    while (target < dense_.size() * 2 + 16) target <<= 1;
                    rehash(target);
                }
                return true;
            }
            if (s.key == kEmptyKey) return false;
            pos = (pos + 1) & mask;
        }
        return false;
    }

    bool erase_at(size_t dense_idx) {
        if (dense_idx >= dense_.size()) return false;
        return erase_id(dense_[dense_idx].id);
    }

private:
    std::vector<T> dense_;
    std::vector<Slot> table_;
    size_t tombstones_ = 0;

    static inline size_t hash_u64(uint64_t x) {
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        x *= 0x94d049bb133111ebULL;
        x ^= x >> 31;
        return static_cast<size_t>(x);
    }

    void ensure_capacity_for_insert() {
        if (table_.empty()) {
            rehash(64);
            return;
        }
        if ((dense_.size() + tombstones_ + 1) * 2 >= table_.size()) {
            size_t next_cap = table_.size();
            if ((dense_.size() + 1) * 2 >= next_cap) next_cap <<= 1;
            rehash(next_cap);
        }
    }

    void update_index_existing(uint64_t id, uint32_t new_idx) {
        const size_t mask = table_.size() - 1;
        size_t pos = hash_u64(id) & mask;
        for (size_t probes = 0; probes <= mask; ++probes) {
            Slot &s = table_[pos];
            if (s.key == id) {
                s.idx = new_idx;
                return;
            }
            if (s.key == kEmptyKey) return;
            pos = (pos + 1) & mask;
        }
    }

    void rehash(size_t new_cap) {
        if (new_cap < 64) new_cap = 64;
        // Round up to power of two
        size_t p2 = 64;
        while (p2 < new_cap) p2 <<= 1;
        table_.assign(p2, Slot{});
        tombstones_ = 0;
        const size_t mask = p2 - 1;
        for (uint32_t i = 0; i < static_cast<uint32_t>(dense_.size()); ++i) {
            const uint64_t id = dense_[i].id;
            size_t pos = hash_u64(id) & mask;
            while (table_[pos].key != kEmptyKey) {
                pos = (pos + 1) & mask;
            }
            table_[pos].key = id;
            table_[pos].idx = i;
        }
    }
};

} // namespace godot
