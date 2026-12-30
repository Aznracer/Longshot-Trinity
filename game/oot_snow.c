/* (Longshot Trinity) What the Christmas event asks of the game (gpu/vk/vk_snow.cpp, gpu/vk/vk_festive.cpp), as Longshot PC's mods ask it (its game_core
   rays and actors, whose layouts these are):

   - what is over each square metre around the camera, and the water there, for the snow on the ground: the places are looked at straight down through the
     game's own collision, on the thread that steps its physics, right after a step (the hook sites physics.stepped and physics.steppedOther), a few of them
     a step;
   - where its Tektites are, for their hats: each actor's own update (actors.update) tells its place.

   The sites are off, a byte looked at, until the event is on and has a use for them: Link's update switches them (hos_oot_snow_update). */
#include "game_host.h"   /* (what the host gives the game: host/game_host.h) */
#include "a64.h"
#include "game.h"
#include "sites.h"
#include "../host/game_call.h"
#include <string.h>

int hos_mem_region(uint64_t addr, uint64_t size);
/* (the renderer's: 1 places are to be looked at, 2 the actors whose type begins with *type are) */
int rx_snow_wants(const char **type);
int rx_snow_columns(void);
void rx_snow_cast(void (*cast)(void *ctx, float column[6]), void *ctx, int us);
void rx_snow_actor(uint64_t actor, const char *name, const float pos[3], const float rot[9]);

#define RAY_EXECUTE 0x80e86730ull        /* (the query's executor: takes the world's lock shared, casts, answers in the query) */
#define RAY_FILTER_INIT 0x803f3bf0ull    /* (a collision filter set from one of the game's presets: x0 the filter, w1 the preset) */
#define RAY_QUERY_VTABLE 0x8499fb90ull
#define RAY_FILTER_VTABLE_SLOT 0x84cd7580ull
/* The ray query as the game's ground check (f_80e865e0) builds it on its stack: 0x180 bytes */
enum {
    Q_SIZE = 0x180, Q_VTABLE = 0, Q_FROM = 8, Q_TO = 0x14, Q_HIT = 0x20, Q_POSITION = 0x24, Q_FRACTION = 0x3c, Q_FILTER_PTR = 0x60, Q_ONE_90 = 0x90,
    Q_ONE_114 = 0x114, Q_FLAGS = 0x118, Q_BODY = 0x120, Q_FILTER = 0x128, Q_LAYER = 0x130, Q_MASK = 0x138, Q_MASK2 = 0x148, Q_ONE_158 = 0x158
};
#define LAYERS_GROUND 0x2803c0ull
#define LAYERS_WATER (1ull << 5)
#define SUBLAYERS 0x07ffffffeeffffffull
#define DEEPEST 60.0f                    /* (how far over a place's ground its water is looked for) */
#define STEP_US 150                      /* (the longest a step goes on casting, past the one it is at) */

typedef struct {
    Ctx *c;
    uint64_t q;                          /* (the query, below the thread's stack: the calls run under it) */
    uint8_t made[Q_SIZE];
} Caster;

static void put(uint8_t *q, int at, const void *v, size_t n) { memcpy(q + at, v, n); }
static void put64(uint8_t *q, int at, uint64_t v) { put(q, at, &v, 8); }
static void put32(uint8_t *q, int at, uint32_t v) { put(q, at, &v, 4); }

/* The query made, once a step: all but the ray and the layers it asks for */
static int make(Caster *k) {
    uint8_t *const q = k->made;
    const uint64_t filter = hos_mem_region(RAY_FILTER_VTABLE_SLOT, 8) ? G64(RAY_FILTER_VTABLE_SLOT) : 0;
    k->q = (k->c->x[31] - Q_SIZE - 0x40) & ~0xfull;   /* (x31: the stack pointer) */
    if (!filter || !hos_mem_region(k->q, Q_SIZE)) return 0;
    memset(q, 0, Q_SIZE);
    const float none = -1.0f;
    put64(q, Q_VTABLE, RAY_QUERY_VTABLE + 0x10), put(q, Q_FRACTION, &none, 4), put64(q, Q_FILTER_PTR, k->q + Q_FILTER);
    put32(q, Q_ONE_90, 1), put32(q, Q_ONE_114, 1), put64(q, Q_ONE_158, 1), put64(q, Q_BODY, ~0ull), put64(q, Q_FILTER, filter + 0x10);
    for (int at = Q_MASK; at <= Q_MASK2; at += Q_MASK2 - Q_MASK) put64(q, at, 0x3fffff), put64(q, at + 8, SUBLAYERS);
    memcpy(GP(k->q), q, Q_SIZE);
    if (!game_call(k->c, RAY_FILTER_INIT, k->q, 2, (const uint64_t[]){k->q + Q_FILTER, 48}, NULL)) return 0;   /* (48: every layer) */
    memcpy(q, GP(k->q), Q_SIZE);
    uint32_t layer;
    memcpy(&layer, q + Q_LAYER, 4);
    put32(q, Q_LAYER, (layer & ~0x3fu) | 3);
    put64(q, Q_MASK + 8, SUBLAYERS);
    q[Q_FLAGS] |= 4;
    return 1;
}
/* The height a ray straight down hits something of these layers at. 0: nothing there */
static int down(Caster *k, float x, float z, float from, float to, uint64_t layers, float *y) {
    const float a[3] = {x, from, z}, b[3] = {x, to, z};
    uint8_t *const q = GP(k->q);
    memcpy(q, k->made, Q_SIZE);
    put(q, Q_FROM, a, 12), put(q, Q_TO, b, 12), put64(q, Q_MASK, layers);
    uint64_t hit = 0;
    if (!game_call(k->c, RAY_EXECUTE, k->q, 1, (const uint64_t[]){k->q}, &hit) || !(hit & 1) || !(q[Q_HIT] & 1)) return 0;
    float at;
    memcpy(&at, q + Q_POSITION + 4, 4);
    if (!(at >= to - 1.0f && at <= from + 1.0f)) return 0;   /* (nor what is no number) */
    *y = at;
    return 1;
}
/* x, z, from, to: the highest of the ground's kind there, and the water over it (left as they are where there is none) */
static void column(void *ctx, float c[6]) {
    Caster *const k = ctx;
    float top = c[3], water;
    const int ground = down(k, c[0], c[1], c[2], c[3], LAYERS_GROUND, &top);
    if (ground) c[4] = top;
    /* (what is under the ground, or under a bridge, is no matter: the water over it alone) */
    const float from = ground && top + DEEPEST < c[2] ? top + DEEPEST : c[2];
    if (from > top && down(k, c[0], c[1], from, top, LAYERS_WATER, &water)) c[5] = water;
}

/* physics.stepped, physics.steppedOther: the world is stepped, its lock about to be released */
int hos_site_physics_stepped(Ctx *A64_NOESC c) {
    if (!rx_snow_columns()) return 0;
    static _Thread_local Caster k;
    k.c = c;
    if (make(&k)) rx_snow_cast(column, &k, STEP_US);
    return 0;
}

static uint64_t rd64(uint64_t a) { return a && hos_mem_region(a, 8) ? G64(a) : 0; }
static const char *volatile hat_type;   /* (what the names of those told of begin with; a literal of the renderer's) */
#define NAME_MOST 64
/* A name of the game's at `at`: letters, digits and _, ended. 0: none */
static int name_at(uint64_t at, char name[NAME_MOST]) {
    if (!at || !hos_mem_region(at, NAME_MOST)) return 0;
    memcpy(name, GP(at), NAME_MOST);
    int n = 0;
    while (n < NAME_MOST && ((name[n] >= 'A' && name[n] <= 'Z') || (name[n] >= 'a' && name[n] <= 'z') || (name[n] >= '0' && name[n] <= '9') || name[n] == '_')) n++;
    return n && n < NAME_MOST && !name[n];
}
/* (the log: each enemy's name as it is first met while hats are looked for, so that one with no hat can be told from none there) */
static void met(const char *name) {
    static uint32_t seen[32];
    static int n;
    uint32_t h = 2166136261u;
    for (const char *s = name; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    const int have = __atomic_load_n(&n, __ATOMIC_ACQUIRE);
    if (have >= 32) return;
    for (int i = 0; i < have; i++) if (seen[i] == h) return;
    seen[have] = h, __atomic_store_n(&n, have + 1, __ATOMIC_RELEASE);
    hos_log("snow: an enemy here: %s", name);
}

/* actors.update: x0 the actor about to be updated. Its type is its life component's resource's name, or, where that is none, its actor file's; its place at +0x31c, its rotation
   (rows) at +0x328 */
int hos_site_actors_update(Ctx *A64_NOESC c) {
    const char *const type = hat_type;
    const uint64_t actor = c->x[0];
    if (!type || !actor || !hos_mem_region(actor, 0x360)) return 0;
    const uint64_t parts = G64(actor + 0x270), life = parts ? rd64(parts + 0x2b8) : 0, resource = rd64(life ? life + 0x10 : 0);
    char name[NAME_MOST];
    if (!(resource && name_at(resource + 0x58, name)) && !name_at(G64(actor + 0x260), name)) return 0;
    if (!memcmp(name, "Enemy_", 6)) met(name);
    if (strncmp(name, type, strlen(type))) return 0;
    float pos[3], rot[9];
    memcpy(pos, GP(actor + 0x31c), sizeof pos), memcpy(rot, GP(actor + 0x328), sizeof rot);
    rx_snow_actor(actor, name, pos, rot);
    return 0;
}

/* Link's update, once a frame of play (game/oot_tools.c): the sites on while there is a use for them */
void hos_oot_snow_update(void) {
    static int was;
    const char *type = NULL;
    const int wants = rx_snow_wants(&type);
    if (wants & 2) hat_type = type;
    if (wants == was) return;
    if ((wants ^ was) & 1) {
        HosSiteFn const fn = wants & 1 ? hos_site_physics_stepped : NULL;
        if (!hos_site_set("physics.stepped", fn) || !hos_site_set("physics.steppedOther", fn)) hos_log("snow: this build has no hook in the physics' step: the rooms alone keep the snow off");
    }
    if ((wants ^ was) & 2 && !hos_site_set("actors.update", wants & 2 ? hos_site_actors_update : NULL)) hos_log("snow: this build has no hook in the actors' update: no hats");
    was = wants;
}
