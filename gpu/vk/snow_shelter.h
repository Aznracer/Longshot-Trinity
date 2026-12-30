// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity) Where the lying snow of the Christmas event may be (vk_snow.cpp): what is over each square metre around the camera, and the water. After
// Longshot PC's services/coat.rs, whose rules these are: the game's own collision looked at straight down from above, a tile of cells at a
// time, the nearest to the camera first, each kept while the map stays and looked at again ever less often as long as nothing changes; and the maps'
// rooms, bare from the first frame. Nothing of Vulkan or of the game here: tests/snow_shelter_test.cpp runs it alone.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace mkwvk::snow {

constexpr int kSide = 128, kTile = 16, kTiles = kSide / kTile;   // (cells of a metre a side of the square, and of a tile; the square moves by whole tiles)
constexpr float kReach = 250.0f;           // (how far over and under the camera a column goes)
constexpr float kNothing = -1000.0f;       // (a height where there is nothing: far under every surface)
constexpr float kDeepest = 60.0f;          // (how far over its ground a column's water is looked for)
constexpr float kNever = -1e30f;

/// One place seen straight down from above: the highest of the ground's kind, and the water over it (kNever: none)
struct Column {
    float x = 0, z = 0, from = 0, to = 0, top = kNever, water = kNever;
};

/// The columns being cast. The renderer's thread asks and takes, the game's stepping thread casts: neither waits for the other
class Columns {
public:
    uint32_t left() const { return left_.load(std::memory_order_acquire); }
    bool ask(std::vector<Column> of) {
        std::unique_lock lk(mu_, std::try_to_lock);
        if (!lk || !of_.empty() || of.empty()) return false;
        of_ = std::move(of), next_ = 0;
        left_.store((uint32_t)of_.size(), std::memory_order_release);
        return true;
    }
    template <class Cast, class Done> void step(Cast&& cast, Done&& done) {
        if (!left()) return;
        std::unique_lock lk(mu_, std::try_to_lock);
        if (!lk) return;
        while (next_ < of_.size()) {
            cast(of_[next_++]);
            if (done()) break;
        }
        left_.store((uint32_t)(of_.size() - next_), std::memory_order_release);
    }
    bool take(std::vector<Column>& out) {
        if (left()) return false;
        std::unique_lock lk(mu_, std::try_to_lock);
        if (!lk || of_.empty()) return false;
        out = std::move(of_);
        of_.clear(), next_ = 0;
        return true;
    }
    void cancel() {   // (a step holds the lock for its set time at most)
        std::lock_guard lk(mu_);
        of_.clear(), next_ = 0;
        left_.store(0, std::memory_order_release);
    }

private:
    std::mutex mu_;
    std::vector<Column> of_;
    size_t next_ = 0;
    std::atomic<uint32_t> left_{0};
};

/// A place under a roof: every cell whose middle is in the turned rectangle, up to `top`
struct Roof {
    float x, z, half_u, half_v, cos, sin, top;
    bool over(float px, float pz) const {
        const float dx = px - x, dz = pz - z;
        return std::fabs(dx * cos + dz * sin) <= half_u && std::fabs(dz * cos - dx * sin) <= half_v;
    }
};
/// A room of the pack (festive_pack.h ROOMS, 12 floats) as its roofs: the room, and its way in, a narrower strip past its end
inline void roofs_of(const float (&r)[12], std::vector<Roof>& out) {
    const float c = r[4], s = r[5], top = r[7], length = r[9], half = r[10];
    out.push_back({r[0], r[1], r[2], r[3], c, s, top});
    if (length == 0.0f) return;
    const float at = std::copysign(r[3], length) + length / 2;   // (its middle, along the second axis)
    out.push_back({r[0] - s * at, r[1] + c * at, half, std::fabs(length) / 2, c, s, top});
}

inline uint16_t half_of(float v) {
    uint32_t b;
    std::memcpy(&b, &v, 4);
    const uint32_t sign = b >> 16 & 0x8000;
    const int32_t e = (int32_t)(b >> 23 & 255) - 112;
    if (e <= 0) return (uint16_t)sign;
    if (e >= 31) return (uint16_t)(sign | 0x7bff);
    const uint32_t r = (uint32_t)e << 10 | (b >> 13 & 0x3ff);
    return (uint16_t)(sign | (r + (b >> 12 & 1)));
}

/// What is known of the map around the camera
class Field {
public:
    static constexpr double kComesIn = 1.0;       // (seconds a tile's cells come in over once known)
    static constexpr double kEvery = 0.2;         // (between two squares handed on while tiles come in: each is 128 KB)
    static constexpr double kAgain = 30, kAgainBare = 4, kAgainMost = 240;   // (until a tile is looked at again; one with nothing under it somewhere, whose ground may only not be loaded, sooner)
    static constexpr int kFew = kTile * kTile / 16;   // (a look's columns: one of every four by four cells, another one each time)
    static constexpr size_t kTogether = 4, kKept = 1024;

    float corner[3] = {};   // (the square's: x, its base height, z)
    bool known() const { return known_; }
    size_t tiles() const { return tiles_.size(); }

    /// Another map's: nothing known
    void reset(Columns& rays) { rays.cancel(), *this = Field(), dirty_ = true; }
    /// The map loads, or no snow lies: what is being cast may be of what was there before, and what is known stays only until it is cast again
    void age(Columns& rays) {
        if (!waits_.tiles.empty()) rays.cancel(), waits_ = {};
        if (aged_) return;
        aged_ = true, quiet_until_ = 0;
        for (auto& [k, t] : tiles_) t.whole = true, t.due = 0;
    }
    /// The square put around the camera
    void centre(const float (&eye)[3]) {
        const float base = has_ && std::fabs(eye[1] - base_) < 24.0f ? base_ : std::round(eye[1] / 16.0f) * 16.0f;
        const Key at{start_of(eye[0], at_[0]), start_of(eye[2], at_[1])};
        if (has_ && at == at_ && base == base_) return;
        has_ = dirty_ = true, at_ = at, base_ = base, quiet_until_ = 0;
        corner[0] = (float)(at_[0] * kTile), corner[1] = base_, corner[2] = (float)(at_[1] * kTile);
    }
    /// A frame's share of the casting: what was cast taken, the next asked for
    void cast(const float (&eye)[3], double now, Columns& rays) {
        aged_ = false;
        if (waits_.tiles.empty() && now < quiet_until_) return;
        if (!waits_.tiles.empty()) {
            std::vector<Column> c;
            if (!rays.take(c)) return;
            learn(waits_, c, now);
            waits_ = {};
        }
        Batch b = next(eye, now);
        if (b.tiles.empty()) {
            known_ = true;
            quiet_until_ = 1e300;
            each_tile([&](Key k) { if (const auto t = tiles_.find(k); t != tiles_.end()) quiet_until_ = std::min(quiet_until_, t->second.due); });
            return;
        }
        if (rays.ask(columns(b, eye))) waits_ = std::move(b);
    }
    /// The square as the shader reads it, four half floats a cell (the height over it, the water's, how sure of both), when it changed and it is time
    bool square(const std::vector<Roof>& roofs, double now, std::vector<uint16_t>& out) {
        if (!has_ || !(dirty_ || now < moving_until_ + kEvery) || (sent_ > 0 && now - sent_ < kEvery)) return false;
        dirty_ = false, sent_ = now;
        constexpr int kWide = kSide + 2;   // (a cell more on each side, for the neighbours'. A cell not known: over nothing, no water, and not sure)
        std::vector<float> top(kWide * kWide, kNever), water(kWide * kWide, kNever), sure(kWide * kWide, 0.0f);
        for (int tj = -1; tj <= kTiles; tj++)
            for (int ti = -1; ti <= kTiles; ti++) {
                const auto t = tiles_.find({at_[0] + ti, at_[1] + tj});
                if (t == tiles_.end()) continue;
                const float share = (float)std::clamp((now - t->second.first) / kComesIn, 0.0, 1.0);
                for (int z = 0; z < kTile; z++)
                    for (int x = 0; x < kTile; x++) {
                        const int px = ti * kTile + x + 1, pz = tj * kTile + z + 1;
                        if (px < 0 || pz < 0 || px >= kWide || pz >= kWide) continue;
                        const Cell& c = t->second.cells[z * kTile + x];
                        top[pz * kWide + px] = c.top, water[pz * kWide + px] = c.water, sure[pz * kWide + px] = share;
                    }
            }
        std::vector<float> cells((size_t)kSide * kSide * 3);
        const auto height = [&](float v) { return v > kNever ? std::max(v - base_, kNothing) : kNothing; };
        for (int z = 0; z < kSide; z++)
            for (int x = 0; x < kSide; x++) {
                const int at = (z + 1) * kWide + x + 1;
                float* const o = &cells[((size_t)z * kSide + x) * 3];
                o[0] = o[1] = kNothing, o[2] = 0;
                if (sure[at] == 0) continue;
                float w = water[at];
                if (w == kNever)   // (a shore's cells have the water's height, by which the snow stops at it and not a cell away)
                    for (int dz = -1; dz <= 1; dz++)
                        for (int dx = -1; dx <= 1; dx++) w = std::max(w, water[at + dz * kWide + dx]);
                // (what is known ends at the square's edge: it fades there, over the last cells)
                const int edge = std::min({x, z, kSide - 1 - x, kSide - 1 - z});
                o[0] = height(top[at]), o[1] = height(w), o[2] = sure[at] * std::min((float)edge / 6.0f, 1.0f);
            }
        for (const Roof& r : roofs) {   // (a roof's own cells only: a map has tens of rooms, the square thousands of cells)
            const float c = std::fabs(r.cos), s = std::fabs(r.sin), rx = r.half_u * c + r.half_v * s, rz = r.half_u * s + r.half_v * c;
            const auto low = [](float v) { return (int)std::floor(std::clamp(v, 0.0f, (float)kSide)); };
            const auto high = [](float v) { return (int)std::ceil(std::clamp(v, 0.0f, (float)kSide)); };
            for (int z = low(r.z - rz - corner[2]); z < high(r.z + rz - corner[2]); z++)
                for (int x = low(r.x - rx - corner[0]); x < high(r.x + rx - corner[0]); x++)
                    if (r.over(corner[0] + (float)x + 0.5f, corner[2] + (float)z + 0.5f)) {
                        float* const o = &cells[((size_t)z * kSide + x) * 3];
                        o[0] = std::max(o[0], height(r.top)), o[2] = 1;
                    }
        }
        out.resize((size_t)kSide * kSide * 4);
        for (size_t i = 0; i < (size_t)kSide * kSide; i++) {
            for (int c = 0; c < 3; c++) out[i * 4 + c] = half_of(cells[i * 3 + c]);
            out[i * 4 + 3] = 0;
        }
        return true;
    }

private:
    using Key = std::array<int, 2>;
    struct Cell { float top, water; };
    struct Tile {
        std::vector<Cell> cells;
        double first = 0, due = 0, wait = 0;   // (when it was first known; when it is looked at next; the seconds from the last look to that)
        int looks = 0;                         // (since it was cast whole)
        bool whole = false;                    // (to be cast whole at the next look: a look found something else, or its map was loaded again)
        int few(int i) const {   // (the cells its next look is at: a step of 5 through the sixteen places of a four by four)
            const int k = looks * 5 % 16;
            return (i / 4 * 4 + k / 4) * kTile + i % 4 * 4 + k % 4;
        }
    };
    struct Batch {
        std::vector<Key> tiles;
        bool look = false;   // (a look at tiles that are known; else tiles cast whole)
    };

    std::map<Key, Tile> tiles_;
    Batch waits_;
    double quiet_until_ = 0, sent_ = 0, moving_until_ = 0;
    bool aged_ = false, has_ = false, dirty_ = false, known_ = false;
    Key at_{};
    float base_ = 0;

    /// Where along an axis the square starts for a camera at v, keeping the one it has until the camera is three quarters of a tile off its middle
    int start_of(float v, int now) const {
        const float ideal = v / kTile - kTiles / 2.0f;
        return has_ && std::fabs(ideal - (float)now) < 0.75f ? now : (int)std::lround(ideal);
    }
    template <class F> void each_tile(F&& f) const {
        for (int j = 0; j < kTiles; j++)
            for (int i = 0; i < kTiles; i++) f(Key{at_[0] + i, at_[1] + j});
    }
    /// The nearest tiles not known, else the nearest of those to be cast again, else a look at every tile whose time it is
    Batch next(const float (&eye)[3], double now) const {
        std::vector<Key> fresh, again, look;
        each_tile([&](Key k) {
            const auto t = tiles_.find(k);
            if (t == tiles_.end()) fresh.push_back(k);
            else if (now >= t->second.due) (t->second.whole ? again : look).push_back(k);
        });
        std::vector<Key>& of = fresh.empty() ? again : fresh;
        if (of.empty()) return {std::move(look), true};
        const auto far = [&](const Key& k) { return std::hypot(((float)k[0] + 0.5f) * kTile - eye[0], ((float)k[1] + 0.5f) * kTile - eye[2]); };
        std::stable_sort(of.begin(), of.end(), [&](const Key& a, const Key& b) { return far(a) < far(b); });
        if (of.size() > kTogether) of.resize(kTogether);
        return {std::move(of), false};
    }
    std::vector<Column> columns(const Batch& b, const float (&eye)[3]) const {
        std::vector<Column> out;
        const auto put = [&](Key k, int i) {
            Column c;
            c.x = (float)(k[0] * kTile + i % kTile) + 0.5f, c.z = (float)(k[1] * kTile + i / kTile) + 0.5f;
            c.from = eye[1] + kReach, c.to = eye[1] - kReach;
            out.push_back(c);
        };
        for (const Key& k : b.tiles)
            for (int i = 0; i < (b.look ? kFew : kTile * kTile); i++) put(k, b.look ? tiles_.at(k).few(i) : i);
        return out;
    }
    static bool same(const Cell& a, const Cell& b) {
        const auto near = [](float p, float q) { return p == q || std::fabs(p - q) < 0.1f; };
        return near(a.top, b.top) && near(a.water, b.water);
    }
    void learn(const Batch& b, const std::vector<Column>& c, double now) {
        const size_t each = b.look ? kFew : kTile * kTile;
        if (c.size() != b.tiles.size() * each) return;
        for (size_t n = 0; n < b.tiles.size(); n++) {
            const Column* const at = &c[n * each];
            if (!b.look) {
                learn_whole(b.tiles[n], at, now);
                continue;
            }
            Tile& t = tiles_.at(b.tiles[n]);
            bool all = true;
            for (int i = 0; i < kFew && all; i++) all = same(t.cells[t.few(i)], {at[i].top, at[i].water});
            if (all) t.wait = std::min(t.wait * 2, kAgainMost), t.looks++, t.due = now + t.wait;
            else t.whole = true, t.due = now;
        }
    }
    void learn_whole(Key k, const Column* c, double now) {
        Tile t;
        bool bare = false, changed = false;
        const auto was = tiles_.find(k);
        t.first = was == tiles_.end() ? now : was->second.first;
        t.cells.resize(kTile * kTile);
        for (int i = 0; i < kTile * kTile; i++) {
            t.cells[i] = {c[i].top, c[i].water};
            bare |= c[i].top == kNever && c[i].water == kNever;
            changed |= was == tiles_.end() || !same(was->second.cells[i], t.cells[i]);
        }
        if (changed) dirty_ = true, moving_until_ = std::max(moving_until_, t.first + kComesIn);
        if (was == tiles_.end() && tiles_.size() >= kKept)
            tiles_.erase(std::min_element(tiles_.begin(), tiles_.end(), [](const auto& a, const auto& b) { return a.second.due < b.second.due; }));
        t.wait = bare ? kAgainBare : kAgain, t.due = now + t.wait;
        tiles_[k] = std::move(t);
    }
};

}   // namespace mkwvk::snow
