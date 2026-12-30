// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity) What the Christmas event goes by that is no work of the renderer's: its pack (ps5/christmas/bake.py makes it), when it is on, and how much
// snow falls. vk_festive.cpp draws it; tests/festive_pack_test.cpp checks this file.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mkwvk::festive {

enum Section { VERTICES, MATERIALS, INSTANCES, BULBS, CORDS, ROOMS, INDICES, DRAWS, MAPS, TEXTURES, SPRITES, SECTIONS };
constexpr uint32_t kSectionAlign = 256;
constexpr uint32_t kTexels = 512, kTextureLevels = 10, kSpriteTexels = 64, kSpriteLevels = 7, kSprites = 4;
constexpr uint32_t kEach[SECTIONS] = {16, 16, 80, 16, 32, 48, 2, 20, 96, 1, 1};   // (bytes)

constexpr uint32_t kRiders = 2;
inline const char* rider_type(uint32_t i) { return i ? "Enemy_Tektite_Blue" : "Enemy_Tektite"; }   // (an actor's type as the game names it)
constexpr const char* kRiderNames = "Enemy_Tektite";   // (what they all begin with)
/// Which of the two an actor of that name is, and how its hat sits: this high over its middle, this large (the mod's own numbers for the two)
inline uint32_t rider_kind(const char* name) { return std::strstr(name, "_Blue") ? 1 : 0; }
constexpr float kRiderUp[kRiders] = {0.55f, 0.9f}, kRiderScale[kRiders] = {1.0f, 1.4f};
/// A map's row for one of them (3 rows of 4), made the other's: the pack has a row of the kind the mod knows of there, and the game may have both
inline void rider_row(float (&row)[12], uint32_t from, uint32_t to) {
    const float by = kRiderScale[to] / kRiderScale[from];
    row[7] -= kRiderUp[from];
    for (float& v : row) v *= by;
    row[7] += kRiderUp[to];
}
/// A rotation out of what stands there: its columns made of unit length (a scale taken out); false: it is none
inline bool rotation(const float (&m)[9], float (&out)[9]) {
    for (int c = 0; c < 3; c++) {
        const float n = std::sqrt(m[c] * m[c] + m[c + 3] * m[c + 3] + m[c + 6] * m[c + 6]);
        if (!(n > 0.01f && n < 100.0f)) return false;
        for (int r = 0; r < 3; r++) out[r * 3 + c] = m[r * 3 + c] / n;
    }
    return true;
}

struct Draw { uint32_t first_index, indices, base_vertex, first_instance, instances; };
struct Range { uint32_t first, count; };
struct Map {
    char name[48];
    Range draws, bulbs, cords, rooms;   // (cords: their pieces)
    uint32_t snows;
    Range rider;      // (a draw of its own, of what rides an actor, its instance the row to be turned and moved with it; none: 0)
    uint32_t rides;   // (which: bake.py RIDERS)
};
static_assert(sizeof(Draw) == 20 && sizeof(Map) == 96);

/// The pack as it lies in memory: nothing copied. ok() only when every section is whole and everything it names is in it
class Pack {
public:
    Pack() = default;
    Pack(const uint8_t* data, size_t size) {
        uint32_t head[4 + 2 * SECTIONS];
        if (!data || size < kSectionAlign || size > UINT32_MAX) return;
        std::memcpy(head, data, sizeof head);
        if (head[0] != 0x314D5854u || head[1] != SECTIONS || !head[2] || head[2] > 256) return;
        layers_ = head[2];
        for (int i = 0; i < SECTIONS; i++) {
            const uint32_t at = head[4 + 2 * i], n = head[5 + 2 * i];
            if (at % kSectionAlign || at < kSectionAlign || at > size || n > size - at || n % kEach[i]) return;
            part_[i] = {at, n};
        }
        uint64_t texels = 0, sprites = 0;
        for (uint32_t l = 0; l < kTextureLevels; l++) texels += texture_bytes(l);
        for (uint32_t l = 0; l < kSpriteLevels; l++) sprites += sprite_bytes(l);
        if (part_[TEXTURES].count != texels || part_[SPRITES].count != sprites) return;
        data_ = data;
        const uint32_t nv = count(VERTICES), ni = count(INDICES), nd = count(DRAWS), nn = count(INSTANCES);
        const auto within = [](const Range& r, uint32_t n) { return r.first <= n && r.count <= n - r.first; };
        for (uint32_t i = 0; i < nd; i++) {
            const Draw d = draw(i);
            if (!within({d.first_index, d.indices}, ni) || d.base_vertex > nv || !within({d.first_instance, d.instances}, nn)) { data_ = nullptr; return; }
        }
        for (uint32_t i = 0; i < count(MAPS); i++) {
            const Map& m = map(i);
            if (!std::memchr(m.name, 0, sizeof m.name) || !within(m.draws, nd) || !within(m.bulbs, count(BULBS)) || !within(m.cords, count(CORDS)) ||
                !within(m.rooms, count(ROOMS)) || !within(m.rider, nd) || m.rider.count > 1 || m.rides >= kRiders) { data_ = nullptr; return; }
        }
    }
    bool ok() const { return data_; }
    const uint8_t* data() const { return data_; }
    uint32_t layers() const { return layers_; }
    uint32_t offset(Section s) const { return part_[s].first; }
    uint32_t bytes(Section s) const { return part_[s].count; }
    uint32_t count(Section s) const { return part_[s].count / kEach[s]; }
    /// What goes to the GPU as it is: all before the textures but the lists the CPU goes by lie in one run from offset(VERTICES)
    uint32_t geometry_bytes() const { return part_[DRAWS].first - part_[VERTICES].first; }
    uint32_t texture_bytes(uint32_t level) const {
        const uint32_t blocks = std::max(1u, (kTexels >> level) / 4);
        return blocks * blocks * 16 * layers_;
    }
    static uint32_t sprite_bytes(uint32_t level) { return (kSpriteTexels >> level) * (kSpriteTexels >> level) * 4 * kSprites; }
    Draw draw(uint32_t i) const {
        Draw d;
        std::memcpy(&d, data_ + part_[DRAWS].first + i * sizeof d, sizeof d);
        return d;
    }
    const Map& map(uint32_t i) const { return reinterpret_cast<const Map*>(data_ + part_[MAPS].first)[i]; }
    /// The map of this name (the game's, "KakarikoVillage_Child"; what stands after a space is not the name's), or -1
    int find(const char* name) const {
        const size_t n = name ? std::strcspn(name, " ") : 0;
        if (!data_ || !n || n >= sizeof Map::name) return -1;
        for (uint32_t i = 0; i < count(MAPS); i++)
            if (!std::strncmp(map(i).name, name, n) && !map(i).name[n]) return (int)i;
        return -1;
    }

private:
    const uint8_t* data_ = nullptr;
    uint32_t layers_ = 0;
    Range part_[SECTIONS]{};
};

/// The row: Off, Christmas days (Longshot PC's own dates for it), Always
enum When { OFF, DAYS, ALWAYS };
inline bool on(int when, int month, int day) { return when == ALWAYS || (when == DAYS && month == 12 && (day == 24 || day == 25)); }

/// Falling snow: off, light, as it comes, heavy
enum Fall { FALL_OFF, FALL_LIGHT, FALL_CHANGING, FALL_HEAVY };
constexpr uint32_t kFlakes = 2010;   // (at most, Longshot PC's)

/// Falling snow as it comes: Longshot PC's own plan of each day (its mod's src/snow/weather.ts, data/schedule.json), everyone's the same. A day has one to three
/// storms, each of 6 to 16 hours, swelling from nothing to its peak and back; peaks are drawn by equal ratios, so light falls are common and a whiteout is
/// rare. A day is 12 minutes of play, and the first begins at 6. The numbers are JavaScript's, doubles and all: tests/festive_pack_test.cpp has the mod's own
class Weather {
public:
    /// How much falls at an hour of a day (from 1), 0 to 1
    double amount_at(int day, double hour) {
        double a = 0;
        const Day& d = plan(day);
        for (int i = 0; i < d.falling; i++) {
            const double x = (hour - d.storm[i].start) / d.storm[i].hours;
            if (x > 0 && x < 1) a += d.storm[i].peak * std::pow(std::sin(3.141592653589793 * x), 1.3);
        }
        return std::min(1.0, a);
    }
    /// The same after so many seconds of play
    double amount(double played) {
        const double hours = 6 + played / 720.0 * 24.0;
        return amount_at((int)(hours / 24) + 1, std::fmod(hours, 24.0));
    }

private:
    struct Storm { double start, hours, peak; };
    struct Day {
        int day = 0, own = 0, falling = 0;   // (its own storms first, then what the day before still has running, in this day's hours)
        Storm storm[8];
    };
    Day last_, before_;

    struct Rng {
        uint32_t a;
        double operator()() {   // (mulberry32)
            a += 0x6d2b79f5u;
            uint32_t t = a;
            t = (t ^ (t >> 15)) * (t | 1u);
            t ^= t + (t ^ (t >> 7)) * (t | 61u);
            return (double)(t ^ (t >> 14)) / 4294967296.0;
        }
    };
    const Day& plan(int day) {
        if (last_.day != day) {
            if (last_.day == day - 1) before_ = last_;
            else if (before_.day != day - 1) {   // (from the first on: a day may begin in the storm before it)
                before_ = {};
                for (int d = 1; d < day; d++) before_ = make(d, before_);
            }
            last_ = make(day, before_);
        }
        return last_;
    }
    static Day make(int day, const Day& before) {
        constexpr double kGap = 0.25, kLeast = 6, kMost = 16, kFaintest = 0.06;
        Day d;
        d.day = day;
        Storm spill[4];
        int spills = 0;
        for (int i = 0; day > 1 && i < before.own; i++)
            if (before.storm[i].start + before.storm[i].hours > 24) spill[spills++] = {before.storm[i].start - 24, before.storm[i].hours, before.storm[i].peak};
        Rng rng{(uint32_t)(uint64_t)std::fmod(20261219.0 * 2654435761.0, 4294967296.0) ^ (uint32_t)day * 40503u};
        rng();   // (whether it is a clear day: none is)
        const int want = 1 + (int)(rng() * 3);
        const auto peak = [&] { return std::min(1.0, kFaintest * std::pow(1.0 / kFaintest, rng())); };
        for (int tries = 0; tries < 8 && d.own < want; tries++) {
            const double hours = kLeast + rng() * (kMost - kLeast), start = rng() * 24;
            bool clash = false;
            const auto meets = [&](const Storm& s) { return start < s.start + s.hours + kGap && s.start < start + hours + kGap; };
            for (int i = 0; i < d.own; i++) clash |= meets(d.storm[i]);
            for (int i = 0; i < spills; i++) clash |= meets(spill[i]);
            if (!clash) d.storm[d.own] = {start, hours, 0}, d.storm[d.own].peak = peak(), d.own++;
        }
        if (d.own < 1) {   // (room kept after yesterday's when chance found none)
            double earliest = 0;
            for (int i = 0; i < spills; i++) earliest = std::max(earliest, spill[i].start + spill[i].hours + kGap);
            if (earliest < 24) {
                const double slack = 24 - earliest, extra = rng() * (kMost - kLeast), start = earliest + rng() * slack;
                d.storm[0] = {start, kLeast + extra, 0}, d.storm[0].peak = peak(), d.own = 1;
            }
        }
        d.falling = d.own;
        for (int i = 0; i < spills; i++) d.storm[d.falling++] = spill[i];
        return d;
    }
};

/// How much is to fall, 0 to 1
inline float amount(int fall, Weather& weather, double played) {
    switch (fall) {
    case FALL_LIGHT: return 0.2f;
    case FALL_HEAVY: return 1.0f;
    case FALL_CHANGING: return (float)weather.amount(played);
    default: return 0.0f;
    }
}

/// The layer the event is drawn in: up to twice the picture each way, which smooths its edges, and no more texels than 3840 x 2160: one and a half times a 1440p picture (festive.comp takes
/// what of it a pixel covers), a native 4K one's own size. It was 5120 x 2880, four texels a pixel at 1440p, near twice the work (December 29, 2026: 1 ms of the GPU's time for the whole event)
struct Size { uint32_t width, height; };
inline Size layer_size(uint32_t width, uint32_t height) {
    const double most = 3840.0 * 2160.0, by = std::min(2.0, std::sqrt(most / std::max(1.0, (double)width * height)));
    const auto texels = [&](uint32_t n) { return std::max(1u, (uint32_t)std::lround(n * std::max(1.0, by))); };
    return {texels(width), texels(height)};
}

}  // namespace mkwvk::festive
