/* SPDX-License-Identifier: GPL-3.0-or-later
   (Longshot Trinity) game/oot_grass.c on a made-up game: the view's three words are made n times as far and nothing else is touched, whatever they hold, and the hook is on only
   while the row is above the game's. tests/test_grass_distance.py runs it. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint64_t x[32]; } Ctx;
#define A64_NOESC
typedef int (*HosSiteFn)(Ctx *c);
static uint8_t mem[0x3000];
static int bad, said_n;
#define CHECK(x) do { if (!(x)) bad++, printf("line %d: %s\n", __LINE__, #x); } while (0)
static void *GP(uint64_t a) { return mem + a; }
int hos_mem_region(uint64_t a, uint64_t n) { return a && a + n <= sizeof mem; }
static void hos_log(const char *f, ...) { (void)f, said_n++; }
static HosSiteFn at;
static int has = 1, sets;
static int hos_site_set(const char *name, HosSiteFn fn) { CHECK(!strcmp(name, "foliage.grassReach")); return sets++, at = has ? fn : NULL, has; }
static float reach_row = 1.0f;
float rx_grass_reach(void) { return reach_row; }

#include "oot_grass.c"

enum { SP = 0x800, BLOCK = SP + 360 };   /* (the block's word n is word 36 + n of the programs' c3) */
static float word(int c3) { float v; memcpy(&v, mem + BLOCK + 4 * (c3 - 36), 4); return v; }
static void made(float radius, float a, float b) {
    for (size_t i = 0; i < sizeof mem / 4; i++) memcpy(mem + 4 * i, &(float){12.0f}, 4);
    memcpy(mem + BLOCK + 4 * (75 - 36), &radius, 4), memcpy(mem + BLOCK + 4 * (46 - 36), &a, 4), memcpy(mem + BLOCK + 4 * (47 - 36), &b, 4);
}
static int others(void) {
    int n = 0;
    for (size_t i = 0; i < sizeof mem / 4; i++) { float v; memcpy(&v, mem + 4 * i, 4); n += !(v == 12.0f); }
    return n;
}
int main(void) {
    Ctx c = {{0}};
    c.x[31] = SP;
    const float a = 0.002634859f, b = 0.0014420771f;   /* (Hyrule Field's) */
    hos_oot_grass_update();
    CHECK(!at && !sets);
    for (int n = 2; n <= 4; n++) {
        reach_row = (float)n;
        hos_oot_grass_update();
        CHECK(at && sets == 1);
        for (int view = 0; view < 3; view++) {   /* (made anew for each view: nothing adds up) */
            made(22.0f, a, b);
            CHECK(at(&c) == 0 && word(75) == 22.0f * (float)n && fabsf(word(46) * (float)n - a) < 1e-9f && fabsf(word(47) * (float)n - b) < 1e-9f && others() == 3);
        }
    }
    CHECK(said_n == 3);   /* (once for each the row is set to) */
    made(NAN, -4.0f, 0.0f);   /* (what is no reach stays) */
    at(&c);
    CHECK(isnan(word(75)) && word(46) == -4.0f && word(47) == 0.0f);
    made(22.0f, a, b);
    c.x[31] = sizeof mem - 0x100;
    CHECK(at(&c) == 0 && word(75) == 22.0f);
    c.x[31] = SP;
    HosSiteFn const late = at;   /* (a view under way as the row goes back) */
    reach_row = 1.0f;
    hos_oot_grass_update();
    CHECK(!at && sets == 2 && late(&c) == 0 && word(75) == 22.0f && word(46) == a && word(47) == b);
    has = 0, reach_row = 2.0f;
    hos_oot_grass_update(), hos_oot_grass_update();
    CHECK(sets == 3 && said_n == 5);
    puts(bad ? "FAILED" : "OK");
    return bad != 0;
}
