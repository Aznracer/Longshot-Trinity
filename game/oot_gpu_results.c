/* (Longshot Trinity v0.8.93, from Longshot Oberon 4.5.0 by rimidalv333, its TURBO6 and TURBO10; gpu/vk/console_order.h) The GPU's results the game
   reads, and the blocks it fills anew for the GPU, at a frame's end. There its main thread runs what may change only while the GPU is idle
   (0x80441630), just after it has waited for the frame before. In the console's order the end of that frame is still being drawn here, and each of these
   may be a wait for it. With HOS_GPU_RESULTS=1 (off by default since v0.8.94: the picture is made of the same results as on the console), instead:
   - the visible counts of glows and flares (f_80354060: per object a slot a frame, read, turned into 0..1, set to zero): where the GPU has not
     written the slot yet, the object's slot of the frame before that, which is done; this one is read, and set to zero, a frame later;
   - the block the GPU gathers the sky's light in (f_80357060: 0x90 bytes, never read, reset each frame): reset on the GPU, in the commands of the
     frame that is about to go, where the game's own store would change it under the frame still being drawn;
   - the exposure's sums (f_80357060): the newest ones of a frame the game has waited for, from their copies, apart from the block the GPU adds them
     up in; the game's zero goes beside them. The mean over the last frames is made of them, so a frame older is the same picture.
   The hook sites wait.* (game/sites/sites.toml; a build may be without them: then every read waits, as it does with the switch unset) */
#include "game_host.h"   /* (what the host gives the game: host/game_host.h) */
#include "a64.h"
#include "game.h"
#include <stdlib.h>
#include <string.h>

/* (which of the game's functions have come by their hooks: only then does the renderer's wait for that read go) */
static volatile int seen_counts, seen_reset, seen_sums;
static int on(void) {
    static int v = -1;
    int n = __atomic_load_n(&v, __ATOMIC_RELAXED);
    if (n < 0) {
        const char *e = getenv("HOS_GPU_RESULTS");
        n = e && !env_value_off(e) && hos_gpu_in_order();   /* (the renderer runs by now: it has made what is read here) */
        __atomic_store_n(&v, n, __ATOMIC_RELAXED);
        hos_log("game: the GPU's results still being made are read from the frame before: %s (HOS_GPU_RESULTS)", n ? "on" : "off");
    }
    return n;
}
int game_reads_older(uint64_t lr) {
    switch (lr) {
    case 0x80354174ULL: return seen_counts;   /* a visible count */
    case 0x80357cc8ULL:                       /* the sky light's block, before the reset, */
    case 0x80357d10ULL: return seen_reset;    /* and after it */
    case 0x80357d58ULL: return seen_sums;     /* the third sum: each is read once, now or a frame later */
    }
    return 0;
}

static uint32_t word_at(uint64_t at) { uint32_t v; memcpy(&v, GP(at), 4); return v; }
static void zero_at(uint64_t at) { const uint32_t v = 0; memcpy(GP(at), &v, 4); }

/* ---- the visible counts ---- */
/* The slots of an object whose count the GPU had not written when it was read: read the next time. By the object's address. One not
   looked at for COUNTS_GONE frames may be another object by then, and the slot it left another's memory: forgotten, not read and not set to
   zero. One not looked at for COUNTS_OLD gives its place to a new object where there is no free one */
#define COUNTS 1024
#define COUNTS_NEAR 32
#define COUNTS_GONE 16
#define COUNTS_OLD 512
typedef struct {
    uint64_t object;   /* (0: free) */
    uint64_t slot;     /* (the slot left to be read, 0: none) */
    uint32_t last;     /* (the count last given, as its float's bits) */
    uint32_t used;     /* (the frame it was last looked at in) */
} CountLeft;
static CountLeft counts[COUNTS];
static _Thread_local int left_as_it_is;
static CountLeft *count_of(uint64_t object) {
    const uint32_t now = (uint32_t)hos_present_count;
    for (int tries = 0; tries < 4; tries++) {
        uint32_t h = (uint32_t)((object >> 4) * 0x9E3779B1u) >> 22, most = COUNTS_OLD;
        CountLeft *place = NULL;
        uint64_t was = 0;
        for (int i = 0; i < COUNTS_NEAR; i++, h = (h + 1) & (COUNTS - 1)) {
            CountLeft *o = &counts[h];
            const uint64_t have = __atomic_load_n(&o->object, __ATOMIC_ACQUIRE);
            const uint32_t age = now - __atomic_load_n(&o->used, __ATOMIC_RELAXED);
            if (have == object) {
                if (age > COUNTS_GONE) o->slot = 0, o->last = 0;
                __atomic_store_n(&o->used, now, __ATOMIC_RELAXED);
                return o;
            }
            if (!have) { place = o, was = 0; break; }
            if ((int32_t)age >= (int32_t)most) most = age, place = o, was = have;
        }
        if (!place) return NULL;   /* (all in use: read where it is, as it is) */
        __atomic_store_n(&place->used, now, __ATOMIC_RELAXED);   /* (first: nobody else takes it for an old one then) */
        if (__atomic_compare_exchange_n(&place->object, &was, object, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            place->slot = 0, place->last = 0;
            return place;
        }
    }
    return NULL;
}
static volatile long long st_counts, st_counts_late;
/* The count of object, whose slot of this frame is at at: the float's bits. Its slot's own when the GPU has written it; else the one
   left the last time, which it has by now, and this one is left until then (not set to zero either) */
uint32_t hos_game_count_take(uint64_t at, uint64_t object) {
    left_as_it_is = 0;
    if (!on()) return word_at(at);
    CountLeft *o = count_of(object);
    const long long n = __atomic_add_fetch(&st_counts, 1, __ATOMIC_RELAXED);
    uint32_t v;
    if (!o || !hos_gpu_pending(at & ~63ULL, 64)) {
        v = word_at(at);
        if (o && o->slot) {   /* (the one left is older than this: gone past, and set to zero for the frame that uses it next) */
            if (o->slot != at) zero_at(o->slot);
            o->slot = 0;
        }
    } else {
        __atomic_add_fetch(&st_counts_late, 1, __ATOMIC_RELAXED);
        v = o->last;
        if (o->slot && o->slot != at) v = word_at(o->slot), zero_at(o->slot);
        o->slot = at, left_as_it_is = 1;
    }
    if (o) o->last = v;
    if (n % 60000 == 0) hos_log("game: %lld visible counts read, %lld of them a frame older than their slot's", n, st_counts_late);
    return v;
}
/* (and the zero the game stores after it: 1, not now) */
int hos_game_count_left(void) { return left_as_it_is; }

/* ---- the sky light's block ---- */
/* at is about to be reset: where the game is to write it instead (at itself: there) */
static uint64_t reset_shadow;
static _Thread_local uint64_t reset_real;
uint64_t hos_game_reset_at(uint64_t at) {
    reset_real = 0;
    if (!at || !on()) return at;
    uint64_t s = __atomic_load_n(&reset_shadow, __ATOMIC_ACQUIRE);
    if (!s) {
        uint64_t none = 0;
        s = hos_region_alloc(0x10000, 0x10000);
        if (!s) return at;
        memset(GP(s), 0, 0x1000);
        if (!__atomic_compare_exchange_n(&reset_shadow, &none, s, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) s = none;
    }
    reset_real = at;
    return s;
}
/* (written) */
void hos_game_reset_done(void) {
    if (!reset_real) return;
    if (!hos_gpu_reset(reset_real, reset_shadow)) memcpy(GP(reset_real), GP(reset_shadow), MKWVK_CO_RESET_BYTES);
    reset_real = 0;
}

/* ---- the exposure's sums ---- */
/* f_80357060 reads two blocks a program of the GPU has added a frame's light up in, and sets the sums back to zero for the next one. The renderer clears them
   itself before each program and keeps a copy of each frame's (gpu/vk/vk_memory.cpp memory_sums_take): the game is given those, in a place of its own, and
   its zero goes there too. A sum is among 16 bytes; 0: no place left for one more block.
   Where there are no new sums yet it is given the last ones again: the game's own zeros there would be a frame with no light at all in the mean the exposure is
   made of, and the whole picture would step by 5-20 %. A block whose copies stop coming for SUMS_AGAIN looks (none more than one or two with the GPU merely late)
   is the game's own again, what lies there set back to zero first: no read finds more than was added since the last zero, and where nothing is measured it finds
   none, as on the console */
#define SUMS 32
#define SUMS_AGAIN 8
typedef struct {
    uint64_t at;     /* (the 16 bytes in the game's memory, 0: free) */
    int from;        /* (this frame's: 0 not read yet, 1 from its place here, 2 from the game's memory) */
    int again;       /* (how often the last ones may still be given again, 0: there are none) */
    int apart;       /* (the game's zeros go to the place here: what lies in its memory is not what was added since the last one) */
    uint32_t last[4];
} SumsBlock;
static SumsBlock sums[SUMS];
static uint64_t sums_places;
static SumsBlock *sums_of(uint64_t at) {
    if (!at || !on()) return NULL;
    if (!__atomic_load_n(&sums_places, __ATOMIC_ACQUIRE)) {
        const uint64_t s = hos_region_alloc(0x10000, 0x10000);
        uint64_t none = 0;
        if (!s) return NULL;
        memset(GP(s), 0, 0x1000);
        __atomic_compare_exchange_n(&sums_places, &none, s, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    }
    for (int i = 0; i < SUMS; i++) {
        uint64_t was = __atomic_load_n(&sums[i].at, __ATOMIC_ACQUIRE);
        if (was == at || (!was && (__atomic_compare_exchange_n(&sums[i].at, &was, at, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || was == at))) return &sums[i];
    }
    return NULL;
}
static uint64_t sums_place(const SumsBlock *b) { return sums_places + (uint64_t)(b - sums) * 64; }
static volatile long long st_sums, st_sums_again, st_sums_back;
static void sums_take(SumsBlock *b, uint64_t at) {
    uint32_t w[4];
    const int r = hos_gpu_sums(at, w);
    if (r > 0) {
        memcpy(b->last, w, sizeof w), b->again = SUMS_AGAIN, b->apart = 1;
    } else if (!r && b->again > 0) {
        b->again--;
        __atomic_add_fetch(&st_sums_again, 1, __ATOMIC_RELAXED);
    } else {   /* (where they lie: a block's first time, or no copies of it any more) */
        if (b->apart) {
            memset(GP(b->at), 0, sizeof b->last), b->apart = 0;
            const long long n = __atomic_add_fetch(&st_sums_back, 1, __ATOMIC_RELAXED);
            if (n <= 8 || n % 256 == 0)
                hos_log("game: no new sums of the exposure in the block at %#llx for a while: the game's own again, %lld times so far", (unsigned long long)b->at, n);
        }
        if (r < 0) memcpy(b->last, GP(b->at), sizeof b->last), b->again = SUMS_AGAIN;
        b->from = 2;
        return;
    }
    memcpy(GP(sums_place(b)), b->last, sizeof b->last);
    b->from = 1;
    const long long n = __atomic_add_fetch(&st_sums, 1, __ATOMIC_RELAXED);
    if (n == 100 || n % 40000 == 0) hos_log("game: %lld sums of the exposure read apart, %lld times there was no new one: the last again", n, st_sums_again);
}
/* where the game reads a sum it has at at, and where it sets the 16 bytes (or the one word) there back to zero */
uint64_t hos_game_sums_read(uint64_t at) {
    SumsBlock *b = sums_of(at & ~15ULL);
    if (!b) return at;
    sums_take(b, at);
    return b->from == 1 ? sums_place(b) + (at & 15) : at;
}
uint64_t hos_game_sums_zero(uint64_t at) {
    SumsBlock *b = sums_of(at & ~15ULL);
    if (!b) return at;
    if (!b->from) sums_take(b, at);   /* (zeroed without a look, as the game does in some frames: gone all the same) */
    const int from = b->from;
    b->from = 0;
    return from == 1 ? sums_place(b) + (at & 15) : at;
}

/* ---- the hook sites (each in place of the instruction its comment names) ---- */
int hos_site_wait_count(Ctx *A64_NOESC c) {   /* ldr s0, [x8, x21] */
    seen_counts = on();
    const uint64_t v = hos_game_count_take(c->x[8] + c->x[21], c->x[19]);
    c->vreg[0][0] = v, c->vreg[0][1] = 0;
    return 0;
}
int hos_site_wait_count_clear(Ctx *A64_NOESC c) {   /* str wzr, [x21, x8] */
    if (!hos_game_count_left()) recomp_store32(c, c->x[21] + c->x[8], 0);
    return 0;
}
int hos_site_wait_sky_reset(Ctx *A64_NOESC c) {   /* (after add x8, x22, x8) */
    seen_reset = on();
    c->x[8] = hos_game_reset_at(c->x[8]);
    return 0;
}
int hos_site_wait_sky_reset_done(Ctx *A64_NOESC c) {
    (void)c;
    hos_game_reset_done();
    return 0;
}
int hos_site_wait_sum(Ctx *A64_NOESC c) {   /* ldr s0, [x21, x8] */
    seen_sums = on();
    c->vreg[0][0] = (uint32_t)recomp_load32(c, hos_game_sums_read(c->x[21] + c->x[8])), c->vreg[0][1] = 0;
    return 0;
}
int hos_site_wait_sum_clear(Ctx *A64_NOESC c) {   /* str wzr, [x21, x8] */
    recomp_store32(c, hos_game_sums_zero(c->x[21] + c->x[8]), 0);
    return 0;
}
int hos_site_wait_sums(Ctx *A64_NOESC c) {   /* ldr s2, [x20, #12] */
    seen_sums = on();
    c->vreg[2][0] = (uint32_t)recomp_load32(c, hos_game_sums_read(c->x[20] + 12)), c->vreg[2][1] = 0;
    return 0;
}
int hos_site_wait_sums_clear(Ctx *A64_NOESC c) {   /* stp xzr, xzr, [x20] */
    const uint64_t at = hos_game_sums_zero(c->x[20]);
    recomp_store64(c, at, 0), recomp_store64(c, at + 8, 0);
    return 0;
}
