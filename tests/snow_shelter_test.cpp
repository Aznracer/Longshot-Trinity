// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// Where the lying snow may be (gpu/vk/snow_shelter.h), on a made-up map: what Longshot PC's own tests of its shelter map ask of it. tests/test_snow.py runs it.
#include <cstdio>
#include <functional>
#include <set>
#include <thread>

#include "snow_shelter.h"

using namespace mkwvk::snow;
static int failed = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) failed++, printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } while (0)

struct World {
    std::function<void(Column&)> at;   // (sets top and water where there is any)
    size_t cast = 0;
    std::set<std::pair<float, float>> seen;
    void step(Columns& c, int most = 1 << 30) {
        int n = 0;
        c.step([&](Column& k) { at(k), cast++, seen.insert({k.x, k.z}); }, [&] { return ++n >= most; });
    }
};
static float float_of(uint16_t h) {
    const int e = h >> 10 & 31;
    const float m = (float)(h & 1023);
    return (h & 0x8000 ? -1.0f : 1.0f) * (e ? std::ldexp(1024 + m, e - 25) : std::ldexp(m, -24));
}
/// All that is asked for at `now` cast and learnt; how many tiles' worth of columns
static size_t fill(Field& f, Columns& c, World& w, const float (&eye)[3], double now) {
    const size_t before = w.cast;
    f.centre(eye);
    for (int i = 0; i < 200; i++) f.cast(eye, now, c), w.step(c);
    return (w.cast - before);
}
struct Got { float top, water, sure; };
static Got cell(const std::vector<uint16_t>& m, const Field& f, float x, float z) {
    const int i = (int)std::floor(x - f.corner[0]), j = (int)std::floor(z - f.corner[2]);
    const uint16_t* const p = &m[((size_t)j * kSide + i) * 4];
    return {float_of(p[0]), float_of(p[1]), float_of(p[2])};
}

int main() {
    for (const float v : {0.0f, 1.0f, -1.0f, 0.1f, -1000.0f, 63.97f, 255.9f, 0.333f}) CHECK(std::fabs(float_of(half_of(v)) - v) <= std::fabs(v) / 1024);
    const float eye[3] = {5, 2, 5};
    {   // the nearest tile first, each asked once, and every one of the square's
        Field f;
        Columns c;
        World w{[](Column& k) { k.top = 0; }};
        f.reset(c), f.centre(eye), f.cast(eye, 1, c);
        CHECK(c.left() == 4 * 256);
        std::vector<Column> none;
        CHECK(!c.take(none));   // (not cast yet)
        w.step(c, 1000);        // (a step's share)
        CHECK(c.left() == 24 && w.seen.count({0.5f, 0.5f}) && !f.known());
        fill(f, c, w, eye, 1);
        CHECK(w.cast == (size_t)kSide * kSide && w.seen.size() == w.cast && f.known() && !c.left());
        // what stays as it is is looked at ever less, a few of its places at a time
        double now = 1;
        for (const double wait : {30.0, 60.0, 120.0, 240.0, 240.0}) {
            CHECK(fill(f, c, w, eye, now + wait - 0.1) == 0);
            now += wait;
            CHECK(fill(f, c, w, eye, now) == 64 * 16);
        }
        // a gate opens: its tile alone is cast again
        w.at = [](Column& k) { k.top = k.x > 0 && k.x < 16 && k.z > 0 && k.z < 16 ? 5.0f : 0.0f; };
        now += 240;
        CHECK(fill(f, c, w, eye, now) == 64 * 16 + 256);
        std::vector<uint16_t> m;
        CHECK(f.square({}, now + 2, m) && cell(m, f, 8, 8).top == 5 - f.corner[1] && cell(m, f, 24, 8).top == 0 - f.corner[1]);
        // a camera on a tile's edge moves nothing, and a walk asks for the new side alone
        const float was = f.corner[0];
        for (const float x : {7.9f, 11.0f, 3.0f}) {
            f.centre({x, 2, 5});
            CHECK(f.corner[0] == was);
        }
        CHECK(fill(f, c, w, {24, 2, 5}, now + 1) == 8 * 256 && f.corner[0] == was + 16);
        // another map: nothing known, what is being cast dropped
        f.cast({200, 2, 5}, now + 1, c), f.centre({200, 2, 5}), f.cast({200, 2, 5}, now + 1, c);
        CHECK(c.left());
        f.reset(c);
        CHECK(!c.left() && !f.known() && !f.tiles());
    }
    {   // a roof 8 m wide at 6 m, water west of x -20 at 1 m, nothing at all south of z 40
        Field f;
        Columns c;
        World w{[](Column& k) {
            if (k.z > 40) return;
            k.top = k.x > 0 && k.x < 8 && k.z > 0 && k.z < 8 ? 6.0f : 0.0f;
            if (k.x < -20) k.water = 1;
        }};
        f.reset(c);
        fill(f, c, w, {0, 0, 0}, 1);
        std::vector<Roof> roofs;
        const float room[12] = {30, 10, 4, 6, 0, 1, 0, 9, 12, 5, 1, 0};   // (turned a quarter: 6 m along x, 4 along z; its way in 5 m past its end, 2 wide)
        roofs_of(room, roofs);
        CHECK(roofs.size() == 2);
        std::vector<uint16_t> m;
        CHECK(f.square(roofs, 1.5, m) && m.size() == (size_t)kSide * kSide * 4);
        CHECK(std::fabs(cell(m, f, 4.5f, 4.5f).sure - 0.5f) < 0.01f);   // (it comes in over a second)
        int more = 0;
        for (double t = 1.51; t < 9; t += 1.0 / 60) more += f.square(roofs, t, m);
        CHECK(more == 3 && !f.square(roofs, 9, m));   // (five a second at most, and none when nothing changes)
        CHECK(cell(m, f, 4.5f, 4.5f).top == 6 && cell(m, f, 9.5f, 4.5f).top == 0 && cell(m, f, 4.5f, 4.5f).sure == 1);
        CHECK(cell(m, f, -30.5f, 0.5f).water == 1 && cell(m, f, -19.5f, 0.5f).water == 1 && cell(m, f, -18.5f, 0.5f).water == kNothing);   // (a shore has the water's height)
        CHECK(cell(m, f, 0.5f, 50.5f).top == kNothing);
        CHECK(cell(m, f, 25.5f, 10.5f).top == 9 && cell(m, f, 35.5f, 12.5f).top == 9 && cell(m, f, 30.5f, 15.5f).top == 0);
        CHECK(cell(m, f, 21.5f, 10.5f).top == 9 && cell(m, f, 21.5f, 12.5f).top == 0 && cell(m, f, 38.5f, 10.5f).top == 0);   // (the way in lies at the end its length points to)
        CHECK(cell(m, f, f.corner[0] + 0.5f, 0.5f).sure == 0 && cell(m, f, f.corner[0] + 3.5f, 0.5f).sure == 0.5f);   // (it fades at the square's edge)
        // places with nothing under them are looked at again soon: their ground may only not be loaded yet
        w.at = [](Column& k) { k.top = 0; };
        CHECK(fill(f, c, w, {0, 0, 0}, 9) >= 256 && f.square(roofs, 10, m) && cell(m, f, 0.5f, 50.5f).top == 0);
        // the snow off or a load: cast again when it goes on, and shown as it was until then
        f.age(c);
        CHECK(fill(f, c, w, {0, 0, 0}, 11) == (size_t)kSide * kSide);
    }
    {   // the game's thread and the renderer's at once
        Field f;
        Columns c;
        World w{[](Column& k) { k.top = 0; }};
        f.reset(c), f.centre(eye);
        std::atomic<bool> stop{false};
        std::thread game([&] { while (!stop) w.step(c, 7); });
        for (int i = 0; i < 200000 && !f.known(); i++) f.cast(eye, 1, c), std::this_thread::yield();
        for (int i = 0; i < 50; i++) f.reset(c), f.centre(eye), f.cast(eye, 1, c), std::this_thread::yield();
        for (int i = 0; i < 2000000 && !f.known(); i++) f.cast(eye, 1, c), std::this_thread::yield();
        stop = true;
        game.join();
        CHECK(f.known() && f.tiles() == 64);
    }
    puts(failed ? "FAILED" : "OK");
    return failed != 0;
}
