/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v2.0.0) What a DualSense's triggers and light bar go by, read of the game: the item Link has on ZR and its ammunition, his hearts, his tunic, whether he fishes
   (host/ps5/pad_feel.h says what is made of it). Read only, at Link's own update (game/oot_tools.c hos_oot_lift_player), which stands still in a menu, a load and the title: no update for a
   while is no play. Where the item is in his player object, and the codes, are RenHDrum's patch for Longshot's (github.com/trzz1214/RenHDrum, GPL-3.0-or-later), by way of PC Longshot. */
#include "game_host.h"
#include "flags.h"
#include "../host/ps5/pad_feel.h"

int hos_mem_region(uint64_t addr, uint64_t size);
int64_t hos_now_ns(void);
extern volatile int hos_oc_wait;   /* (host/nn_hid.c: 1 while the ocarina waits for a note) */

enum { AT_PLAYER = 0x358, AT_ZR_ITEM = 0x7d0, AT_ACTION = 0x188, AT_LAYER = 0x1c0, AT_ID = 0x28, AT_WRAPPED = 0x4c, WRAPPING = 0x11a, FISHING = 52 };
#define LIFE 0x31ab5580u       /* PlayerStatus.Life (Int, quarter hearts) */
#define LIFE_MAX 0xfbe01da1u   /* PlayerStatus.MaxLife */
#define AWAY_NS 250000000LL    /* (no update of Link's for this long: a menu, a load) */

static uint64_t rd64(uint64_t a) { return a && hos_mem_region(a, 8) ? G64(a) : 0; }
static uint32_t rd32(uint64_t a) { return a && hos_mem_region(a, 4) ? G32(a) : 0; }
static uint32_t named(const char *name) { return game_flag_hash(name, strlen(name)); }

/* The writer is Link's update, one at a time (its caller's lock); the reader the pads' poll. Each word by itself: a look between two of them is one update's item with the last one's hearts */
static volatile int64_t seen_ns;
static volatile int now_item, now_ammo = -1, now_life, now_max, now_tunic;
#define LOAD(p) __atomic_load_n(&(p), __ATOMIC_RELAXED)
#define STORE(p, v) __atomic_store_n(&(p), (v), __ATOMIC_RELAXED)

void hos_oot_pad_feel_update(uint64_t actor, uint64_t components) {
    static int64_t flags_ns;
    const int64_t now = hos_now_ns();
    const uint32_t code = rd32(rd64(components + AT_PLAYER) + AT_ZR_ITEM);
    int item = pad_feel_item(code);
    const uint64_t layer = rd64(rd64(rd64(actor + 0x270) + AT_ACTION) + AT_LAYER);
    uint32_t id = rd32(layer + AT_ID);
    if (id == WRAPPING) id = rd32(layer + AT_WRAPPED);
    if (layer && id == FISHING) item = PAD_ITEM_ROD;
    if (now - flags_ns >= 50000000LL || item != LOAD(now_item)) {   /* (the flags: 20 times a second) */
        flags_ns = now;
        const uint64_t mgr = game_flags_mgr();
        int64_t v;
        int ammo = -1;
        if (item == PAD_ITEM_BOW) {
            static uint32_t seeds, arrows;
            if (!seeds) seeds = named("PouchData.Item_DekuSeed.StockNum"), arrows = named("PouchData.Item_Arrow_Normal.StockNum");
            if (game_flag_number(mgr, GAME_FLAG_INT, code == 0x04 ? seeds : arrows, &v) && v >= 0 && v < 10000) ammo = (int)v;
        }
        STORE(now_ammo, ammo);
        const int has = game_flag_number(mgr, GAME_FLAG_INT, LIFE_MAX, &v) && v > 0 && v <= 400;
        const int max = has ? (int)v : 0;
        const int life = has && game_flag_number(mgr, GAME_FLAG_INT, LIFE, &v) && v >= 0 && v <= max ? (int)v : 0;
        STORE(now_life, life), STORE(now_max, max);
        static uint32_t armor;
        if (!armor) armor = named("PlayerStatus.EquipArmor");
        char worn[64] = "";
        const int known = game_flag_text(mgr, armor, worn, sizeof worn);
        STORE(now_tunic, strstr(worn, "Goron") ? PAD_TUNIC_GORON : strstr(worn, "Zora") ? PAD_TUNIC_ZORA : PAD_TUNIC_KOKIRI);
        static int said, said_item = -1, said_tunic = -1;   /* (what a report's log shows of these reads) */
        if (max && said < 24 && (item != said_item || now_tunic != said_tunic)) {
            said++, said_item = item, said_tunic = now_tunic;
            hos_log("pad: Link has %#x on ZR (feel %d, ammunition %d), wears \"%s\"%s, %d of %d quarter hearts", (unsigned)code, item, ammo, worn, known ? "" : " (not read)", life, max);
        }
    }
    STORE(now_item, item);
    __atomic_store_n(&seen_ns, now, __ATOMIC_RELEASE);
}
/* The pads' poll: what was last seen, and whether Link plays now */
void hos_oot_pad_feel_now(PadFeelGame *g) {
    const int64_t at = __atomic_load_n(&seen_ns, __ATOMIC_ACQUIRE);
    g->play = at && hos_now_ns() - at < AWAY_NS && hos_oc_wait != 1;
    g->item = LOAD(now_item), g->ammo = LOAD(now_ammo), g->life = LOAD(now_life), g->life_max = LOAD(now_max), g->tunic = LOAD(now_tunic);
}
