// gpu/vk/festive_pack.h: the Christmas event's pack, when the event is on, how much snow falls (tests/test_festive.py)
#include "festive_pack.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace mkwvk::festive;
static int bad = 0;
#define CHECK(c) do { if (!(c)) printf("line %d: %s\n", __LINE__, #c), bad++; } while (0)

int main(int, char** argv) {
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    const Pack p(b.data(), b.size());
    CHECK(p.ok());
    if (!p.ok()) return printf("the pack does not read\n"), 1;
    CHECK(p.offset(MATERIALS) >= p.offset(VERTICES) + p.bytes(VERTICES) && p.geometry_bytes() >= p.offset(INDICES) - p.offset(VERTICES) + p.bytes(INDICES));
    // the maps, by the names the game gives them
    const int kakariko = p.find("KakarikoVillage_Child"), told = p.find("KakarikoVillage_Child (child)");
    CHECK(kakariko >= 0 && told == kakariko);
    CHECK(p.find("KakarikoVillage") < 0 && p.find("KakarikoVillage_Chil") < 0 && p.find("") < 0 && p.find(nullptr) < 0 && p.find("GanonCastleInside") < 0);
    CHECK(p.map(kakariko).bulbs.count == 2171 && p.map(kakariko).snows && p.map(kakariko).rooms.count == 8);
    CHECK(!p.map(p.find("GoronCity_Child")).snows);
    CHECK(p.find("HauntedWasteland_Adult") < 0);
    uint32_t most = 0;
    for (uint32_t i = 0; i < p.count(MAPS); i++) {
        uint32_t n = 0;
        for (uint32_t k = 0; k < p.map(i).draws.count; k++) n += p.draw(p.map(i).draws.first + k).indices / 3 * p.draw(p.map(i).draws.first + k).instances;
        most = std::max(most, n);
    }
    printf("%u maps, at most %u triangles\n", p.count(MAPS), most);
    CHECK(most > 50000 && most <= 200000);   // (the mod's own limit)
    // every index within its model's vertices, every material there is
    for (uint32_t i = 0; i < p.count(DRAWS); i++) {
        const Draw d = p.draw(i);
        uint16_t top = 0;
        for (uint32_t k = 0; k < d.indices; k++) {
            uint16_t v;
            std::memcpy(&v, p.data() + p.offset(INDICES) + 2 * (d.first_index + k), 2);
            top = std::max(top, v);
        }
        CHECK(d.base_vertex + top < p.count(VERTICES));
    }
    for (uint32_t i = 0; i < p.count(VERTICES); i++) {
        uint16_t m;
        std::memcpy(&m, p.data() + p.offset(VERTICES) + 16 * i + 6, 2);
        if (m >= p.count(MATERIALS)) { CHECK(!"a vertex names no material"); break; }
    }
    for (uint32_t i = 0; i < p.count(MATERIALS); i++) {
        float m[4];
        std::memcpy(m, p.data() + p.offset(MATERIALS) + 16 * i, 16);
        CHECK(m[3] >= -1 && m[3] < (float)p.layers());
    }
    // a pack cut short, of another kind, or that names what is not there is none
    for (size_t n : {size_t(0), size_t(100), size_t(256), b.size() / 2, b.size() - 256}) CHECK(!Pack(b.data(), n).ok());
    std::vector<uint8_t> c = b;
    c[0] ^= 1;
    CHECK(!Pack(c.data(), c.size()).ok());
    c = b;
    const uint32_t far = 0x7fffffff;
    std::memcpy(&c[p.offset(DRAWS) + 4], &far, 4);
    CHECK(!Pack(c.data(), c.size()).ok());
    c = b;
    std::memcpy(&c[p.offset(MAPS) + 48 + 8 + 4], &far, 4);
    CHECK(!Pack(c.data(), c.size()).ok());
    CHECK(!Pack(nullptr, 1 << 20).ok());
    // when it is on
    CHECK(!on(OFF, 12, 24) && on(DAYS, 12, 24) && on(DAYS, 12, 25) && !on(DAYS, 12, 23) && !on(DAYS, 12, 26) && !on(DAYS, 1, 25) && on(ALWAYS, 7, 1));
    // how much falls: the mod's own numbers, day by day (its src/snow/weather.ts run in node), in whatever order they are asked for
    Weather w;
    double sum = 0;
    for (int d = 1; d <= 60; d++)
        for (int h = 0; h < 48; h++) sum += w.amount_at(d, h / 2.0);
    CHECK(std::fabs(sum - 362.10263610055273) < 1e-9);
    const double mod[][3] = {{1, 6, 0}, {1, 13, 0}, {1, 20, 0.0762953173161743}, {2, 1, 0.038280598844977955}, {4, 18, 0.1952027684812639}, {7, 3, 0.11359288405050809}, {17, 22, 0.10109256689715056}, {40, 8, 0}};
    for (const auto& m : mod) CHECK(std::fabs(w.amount_at((int)m[0], m[1]) - m[2]) < 1e-12);
    CHECK(w.amount(0) == 0 && std::fabs(w.amount(14 * 30) - w.amount_at(1, 20)) < 1e-12 && std::fabs(w.amount(720 + 7 * 30) - w.amount_at(2, 13)) < 1e-12);   // (from 6 on the first day, a day in 12 minutes)
    float most_falls = 0, step = 0, was = 0;
    for (double t = 0; t < 20 * 720; t += 1.0 / 60) {
        const float a = amount(FALL_CHANGING, w, t);
        most_falls = std::max(most_falls, a), step = std::max(step, std::fabs(a - was)), was = a;
    }
    printf("snow up to %.2f in 20 days, at most %.5f a frame\n", most_falls, step);
    CHECK(most_falls > 0.5f && most_falls <= 1.0f && step < 0.001f);
    // what rides an actor: a row of its own, of a type there is
    uint32_t riders = 0;
    for (uint32_t i = 0; i < p.count(MAPS); i++) riders += p.map(i).rider.count;
    CHECK(riders == 3 && p.map((uint32_t)p.find("DeathMountainTrail_Child")).rides == 1 && !std::strcmp(rider_type(1), "Enemy_Tektite_Blue"));
    {   // (the pack's own rows, each made the other kind's: the mod's numbers for it; and there and back)
        const auto row_of = [&](const char* map, float (&row)[12]) { const Draw d = p.draw(p.map((uint32_t)p.find(map)).rider.first); std::memcpy(row, p.data() + p.offset(INSTANCES) + d.first_instance * kEach[INSTANCES], sizeof row); };
        float red[12], blue[12], a[12];
        row_of("KokiriForest_Child", red), row_of("DeathMountainTrail_Child", blue);
        std::memcpy(a, red, sizeof a), rider_row(a, 0, 1);
        for (int i = 0; i < 12; i++) CHECK(std::fabs(a[i] - blue[i]) < 1e-4f);
        rider_row(a, 1, 0);
        for (int i = 0; i < 12; i++) CHECK(std::fabs(a[i] - red[i]) < 1e-4f);
        CHECK(rider_kind("Enemy_Tektite") == 0 && rider_kind("Enemy_Tektite_Blue") == 1);
        const float turned[9] = {0, 0, 2.5f, 0, 2.5f, 0, -2.5f, 0, 0}, none[9] = {};
        float r[9];
        CHECK(rotation(turned, r) && r[2] == 1 && r[4] == 1 && r[6] == -1 && r[0] == 0 && !rotation(none, r));
    }
    CHECK(amount(FALL_OFF, w, 100) == 0 && amount(FALL_LIGHT, w, 100) > 0 && amount(FALL_HEAVY, w, 5) == 1);
    // the layer
    const Size a = layer_size(2560, 1440), four = layer_size(3840, 2160), small = layer_size(1280, 720), huge = layer_size(7680, 4320);
    CHECK(a.width == 3840 && a.height == 2160 && small.width == 2560 && small.height == 1440);
    CHECK(four.width == 3840 && four.height == 2160);
    CHECK(huge.width == 7680 && huge.height == 4320);
    puts(bad ? "FAILED" : "OK");
    return bad != 0;
}
