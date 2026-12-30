/* SPDX-License-Identifier: GPL-3.0-or-later
   (Longshot Trinity) game/oot_snow.c on a made-up game: the ray query it builds is the one the game's executor reads, a column asks for the ground and then for the water over it alone,
   the actors told of are those of the type, and the hooks are on only while there is a use for them. tests/test_snow.py runs it. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t x[32]; } Ctx;
#define A64_NOESC
typedef int (*HosSiteFn)(Ctx *c);
static uint8_t mem[1 << 20];                                 /* (the made-up game's memory: its first megabyte, and the few places named by address) */
static uint64_t slot = 0x7000;
static int bad;
#define CHECK(x) do { if (!(x)) bad++, printf("line %d: %s\n", __LINE__, #x); } while (0)
static void *GP(uint64_t a) { return a == 0x84cd7580ull ? (void *)&slot : a < sizeof mem ? mem + a : (abort(), (void *)0); }
#define G64(a) (*(uint64_t *)GP(a))
int hos_mem_region(uint64_t a, uint64_t n) { return a == 0x84cd7580ull || (a && a + n <= sizeof mem); }
static void hos_log(const char *f, ...) { (void)f; }

static struct { char name[32]; HosSiteFn fn; } site[3];
static int hos_site_set(const char *name, HosSiteFn fn) {
    for (int i = 0; i < 3; i++)
        if (!site[i].name[0] || !strcmp(site[i].name, name)) return snprintf(site[i].name, 32, "%s", name), site[i].fn = fn, 1;
    return 0;
}
static HosSiteFn at_site(const char *name) {
    for (int i = 0; i < 3; i++)
        if (!strcmp(site[i].name, name)) return site[i].fn;
    return NULL;
}

/* the game: a floor at 1.5 m, water at 3 m west of x 0, nothing at all past x 50 */
static float f32_at(uint64_t a) { float v; memcpy(&v, GP(a), 4); return v; }
static uint64_t u64_at(uint64_t a) { return G64(a); }
static uint32_t u32_at(uint64_t a) { uint32_t v; memcpy(&v, GP(a), 4); return v; }
static int inits, casts;
static float asked_to[64], asked_from[64];
static uint64_t asked_layers[64];
int game_call(Ctx *c, uint64_t fn, uint64_t sp, int n, const uint64_t *args, uint64_t *ret) {
    CHECK(!(sp & 15) && sp + 0x180 + 0x40 <= c->x[31]);
    if (fn == 0x803f3bf0ull) {
        CHECK(n == 2 && args[0] == sp + 0x128 && args[1] == 48);
        const uint64_t mask = 0x3ffffffff;
        const uint32_t layer = 0x1040 | 0x15;
        memcpy(GP(args[0] + 0x10), &mask, 8), memcpy(GP(args[0] + 8), &layer, 4);
        return inits++, 1;
    }
    CHECK(fn == 0x80e86730ull && n == 1 && args[0] == sp);
    const uint64_t q = args[0];
    CHECK(u64_at(q) == 0x8499fb90ull + 0x10 && u64_at(q + 0x60) == q + 0x128 && u64_at(q + 0x128) == 0x7010 && u64_at(q + 0x120) == ~0ull && u64_at(q + 0x158) == 1);
    CHECK(f32_at(q + 0x3c) == -1.0f && u32_at(q + 0x90) == 1 && u32_at(q + 0x114) == 1 && ((uint8_t *)GP(q))[0x118] == 4 && !(((uint8_t *)GP(q))[0x20]));
    CHECK(u32_at(q + 0x130) == (0x1040 | 3) && u64_at(q + 0x140) == 0x07ffffffeeffffffull);
    const float x = f32_at(q + 8), from = f32_at(q + 0xc), to = f32_at(q + 0x18);
    CHECK(x == f32_at(q + 0x14) && f32_at(q + 0x10) == f32_at(q + 0x1c));
    const uint64_t layers = u64_at(q + 0x138);
    asked_layers[casts] = layers, asked_from[casts] = from, asked_to[casts++] = to;
    const float y = layers == 0x2803c0 ? (x > 50 ? NAN : 1.5f) : layers == 0x20 ? (x < 0 ? 3.0f : NAN) : (bad++, NAN);
    const int hit = y == y && y <= from && y >= to;
    if (hit) memcpy(GP(q + 0x28), &y, 4), *(uint8_t *)GP(q + 0x20) = 1, *(uint8_t *)GP(q + 0x118) |= 8;   /* (8: done, and nothing more is done with it) */
    if (ret) *ret = 0xabc0 | (uint64_t)hit;
    return 1;
}

static int wants;
static const char *wants_type;
int rx_snow_wants(const char **type) { return *type = wants_type, wants; }
static int columns_left;
int rx_snow_columns(void) { return columns_left; }
static float col[4][6];
void rx_snow_cast(void (*cast)(void *, float *), void *ctx, int us) {
    CHECK(us > 0 && us <= 500);
    for (int i = 0; i < columns_left; i++) cast(ctx, col[i]);
    columns_left = 0;
}
static uint64_t told[8];
static float told_y[8];
static int told_n;
static char told_name[8][64];
void rx_snow_actor(uint64_t actor, const char *name, const float *pos, const float *rot) { strcpy(told_name[told_n], name), told[told_n] = actor, told_y[told_n++] = pos[1] + rot[8]; }

#include "oot_snow.c"

int main(void) {
    Ctx c = {{0}};
    c.x[31] = 0x8008;
    hos_oot_snow_update();
    CHECK(!at_site("physics.stepped") && !at_site("actors.update"));
    wants = 1;
    hos_oot_snow_update();
    CHECK(at_site("physics.stepped") && at_site("physics.stepped") == at_site("physics.steppedOther") && !at_site("actors.update"));
    const float none = -1e30f;
    const float given[4][6] = {{5, 7, 250, -250, none, none}, {-5, 7, 250, -250, none, none}, {60, 7, 250, -250, none, none}, {-5, 7, 20, -480, none, none}};
    memcpy(col, given, sizeof col), columns_left = 4;
    CHECK(at_site("physics.stepped")(&c) == 0);
    CHECK(inits == 1 && casts == 8 && c.x[31] == 0x8008);   /* (made once a step) */
    CHECK(col[0][4] == 1.5f && col[0][5] == none && col[1][4] == 1.5f && col[1][5] == 3.0f && col[2][4] == none && col[2][5] == none && col[3][5] == 3.0f);
    CHECK(asked_layers[0] == 0x2803c0 && asked_layers[1] == 0x20 && asked_from[1] == 61.5f && asked_to[1] == 1.5f && asked_from[5] == 250 && asked_to[5] == -250 && asked_from[7] == 20);
    at_site("physics.stepped")(&c);
    CHECK(inits == 1);   /* (nothing to look at: nothing done) */
    /* six actors: the two kinds of the type; one with no life and no name; one whose name is its actor file's; one of another type; one whose name is no name */
    wants = 3, wants_type = "Enemy_Tektite";
    hos_oot_snow_update();
    for (uint64_t i = 0; i < 6; i++) {
        const uint64_t actor = 0x10000 + i * 0x1000, parts = actor + 0x600, life = actor + 0xa00, resource = actor + 0xb00;
        const float pos[3] = {1, 10.0f + (float)i, 3}, rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        memcpy(GP(actor + 0x31c), pos, 12), memcpy(GP(actor + 0x328), rot, 36);
        G64(actor + 0x270) = parts;
        if (i < 2 || i > 3) G64(parts + 0x2b8) = life, G64(life + 0x10) = resource, strcpy(GP(resource + 0x58), (const char *[]){"Enemy_Tektite", "Enemy_Tektite_Blue", "", "", "Enemy_Octorok", "Enemy_Tektite\x01"}[i]);
        if (i == 3) G64(actor + 0x260) = actor + 0xc00, strcpy(GP(actor + 0xc00), "Enemy_Tektite");
        c.x[0] = actor;
        CHECK(at_site("actors.update")(&c) == 0);
    }
    c.x[0] = 0;
    at_site("actors.update")(&c);
    CHECK(told_n == 3 && told[0] == 0x10000 && told_y[0] == 11 && told[1] == 0x11000 && !strcmp(told_name[1], "Enemy_Tektite_Blue") && told[2] == 0x13000);
    wants = 0;
    hos_oot_snow_update();
    CHECK(!at_site("physics.stepped") && !at_site("physics.steppedOther") && !at_site("actors.update"));
    puts(bad ? "FAILED" : "OK");
    return bad != 0;
}
