/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v2.0.0) What a DualSense's triggers and light bar do as Link plays.

   The triggers. R2 is ZR, where the game puts an item in Link's hand, and the item says how R2 feels: a bow's string that pulls back harder the farther it goes, slack with no arrows left; the
   Hookshot's catch, that gives way like a trigger; the Megaton Hammer's weight, and the ground's shake after a blow; Din's Fire; the rod with a fish on it. L2 gives one short shake as Link is
   hit. Both are let go in a menu, a load, a conversation with the ocarina's notes, and with nothing in his hand.
   The items' codes, what each stands for and the times come from RenHDrum's trigger director and its patch for Longshot (github.com/trzz1214/RenHDrum, GPL-3.0-or-later), as PC Longshot has
   them; here each is one of the console's own trigger effects, which the controller plays by itself.

   The light bar. The colour of the tunic Link wears, or his hearts, green over yellow to red. Over either, a short red flash as he is hit, two a second at most, and a slow orange breath at one
   heart or less (the same patch's colours and times).

   Pure, no console: tests/test_ps5_pad_feel.py. The console's calls are host/ps5/hos_sdl_ps5.c's (pad_feel_*), what is read of the game is game/oot_pad_feel.c's. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

/* One trigger's effect as the console takes it (scePadSetTriggerEffect): places 0 to 9 along the pull, strengths 0 to 8, a frequency in Hz */
enum {
    PAD_TRIGGER_OFF = 0,
    PAD_TRIGGER_PULL = 1,       /* data: from which place, how strong */
    PAD_TRIGGER_CATCH = 2,      /* data: from (2 to 7), to (up to 8), how strong: a trigger's click */
    PAD_TRIGGER_SHAKE = 3,      /* data: from which place, how strong, frequency */
    PAD_TRIGGER_PULL_EACH = 4,  /* data: ten strengths, one a place */
    PAD_TRIGGER_SLOPE = 5,      /* data: from (0 to 8), to (up to 9), how strong there and there (1 to 8) */
};
typedef struct { uint32_t mode; uint8_t zero[4], data[48]; } PadTrigger;
typedef struct { uint8_t which, zero[7]; PadTrigger side[2]; } PadTriggers;   /* (which: 1 L2, 2 R2, 3 both; side: L2, R2) */
_Static_assert(sizeof(PadTriggers) == 120, "the console's trigger effects are 120 bytes");

/* What Link has on ZR, of what R2 has a feel for */
enum { PAD_ITEM_NONE, PAD_ITEM_BOW, PAD_ITEM_HOOK, PAD_ITEM_SPELL, PAD_ITEM_HAMMER, PAD_ITEM_ROD };
enum { PAD_TUNIC_KOKIRI, PAD_TUNIC_GORON, PAD_TUNIC_ZORA };
enum { PAD_LIGHT_OFF, PAD_LIGHT_TUNIC, PAD_LIGHT_HEARTS };

typedef struct {
    int play;             /* 1: Link moves by the player's hand now */
    int item, ammo;       /* ammo: -1 none to count, or not known */
    int life, life_max;   /* in quarter hearts; life_max 0: not known */
    int tunic;
} PadFeelGame;
typedef struct {
    int life;                              /* the last seen; 0 none */
    int64_t hit_ns, flash_ns, quake_ns;    /* when Link was hit; when the last flash began; until when the hammer's blow shakes R2 (0: none) */
    float quake;
} PadFeel;

/* The game's codes for the item on ZR */
static inline int pad_feel_item(uint32_t code) {
    switch (code) {
    case 0x04: case 0x1e: case 0x2e: case 0x2f: case 0x30: return PAD_ITEM_BOW;   /* (the slingshot, the bow, and with fire, ice and light) */
    case 0x05: case 0x06: return PAD_ITEM_HOOK;                                   /* (the Hookshot, the Longshot) */
    case 0x07: return PAD_ITEM_HAMMER;
    case 0x0a: return PAD_ITEM_SPELL;
    }
    return PAD_ITEM_NONE;
}
/* Each look at the game: whether Link was hit since the last. A load, with less life, is none: life_max 0 or no play between */
static inline void pad_feel_look(PadFeel *f, const PadFeelGame *g, int64_t now) {
    if (g->life_max <= 0) { f->life = 0; return; }
    if (g->play && f->life > 0 && g->life > 0 && g->life < f->life) f->hit_ns = now;
    f->life = g->life;
}

#define PAD_HIT_SHAKE_NS 150000000LL
#define PAD_QUAKE_NS 450000000LL
#define PAD_BLOW 0.06f     /* (the game's vibration as the hammer strikes) */
#define PAD_RUMBLE 0.03f   /* (its vibration, for what follows it) */
static inline PadTrigger pad_trigger(uint32_t mode, int a, int b, int c) {
    PadTrigger t;
    memset(&t, 0, sizeof t);
    t.mode = mode, t.data[0] = (uint8_t)a, t.data[1] = (uint8_t)b, t.data[2] = (uint8_t)c;
    return t;
}
static inline int pad_strength(float v, int least) {   /* (the game's 0.03 to 0.3 for most of what it shakes) */
    const int s = least + (int)(v * 20.0f);
    return s > 8 ? 8 : s < least ? least : s;
}
/* Both triggers now, L2 then R2. rumble: the game's strongest vibration at this moment, 0 to 1 */
static inline void pad_feel_triggers(PadFeel *f, const PadFeelGame *g, float rumble, int64_t now, PadTrigger out[2]) {
    memset(out, 0, 2 * sizeof *out);
    if (!g->play) { f->quake_ns = 0; return; }
    if (f->hit_ns && now - f->hit_ns < PAD_HIT_SHAKE_NS) out[0] = pad_trigger(PAD_TRIGGER_SHAKE, 0, 5, 30);
    switch (g->item) {
    case PAD_ITEM_BOW:
        if (!g->ammo) break;   /* (none left: a slack string) */
        out[1].mode = PAD_TRIGGER_PULL_EACH;
        for (int i = 0; i < 10; i++) out[1].data[i] = (uint8_t)(i < 2 ? 0 : i > 8 ? 8 : i);
        break;
    case PAD_ITEM_HOOK: out[1] = pad_trigger(PAD_TRIGGER_CATCH, 3, 6, 7); break;
    case PAD_ITEM_HAMMER:
        if (rumble >= PAD_BLOW) {
            if (now >= f->quake_ns || rumble > f->quake) f->quake = rumble;
            f->quake_ns = now + PAD_QUAKE_NS;
        }
        out[1] = now < f->quake_ns ? pad_trigger(PAD_TRIGGER_SHAKE, 0, pad_strength(f->quake, 4), 22) : pad_trigger(PAD_TRIGGER_PULL, 1, 5, 0);
        break;
    case PAD_ITEM_SPELL: out[1] = rumble >= PAD_RUMBLE ? pad_trigger(PAD_TRIGGER_SHAKE, 0, pad_strength(rumble, 2), 40) : pad_trigger(PAD_TRIGGER_PULL, 3, 3, 0); break;
    case PAD_ITEM_ROD: out[1] = rumble >= PAD_RUMBLE ? pad_trigger(PAD_TRIGGER_SHAKE, 0, pad_strength(rumble, 3), 12) : pad_trigger(PAD_TRIGGER_PULL, 2, 3, 0); break;
    }
}
/* The bow's pull for a console that does not take a strength for each place (0x80920001 on a PS5 Pro, 13.60). plainer 1: the one that grows from a place to another. 2: that one not taken either: the
   plain pull, as strong as R2 is far down now (place, pad_pull_place), sent again as that changes */
static inline PadTrigger pad_trigger_plainer(PadTrigger t, int plainer, int place) {
    if (t.mode != PAD_TRIGGER_PULL_EACH || !plainer) return t;
    if (plainer == 1) {
        t = pad_trigger(PAD_TRIGGER_SLOPE, 1, 8, 2);
        t.data[3] = 8;
        return t;
    }
    return pad_trigger(PAD_TRIGGER_PULL, 1, place < 1 ? 2 : place > 6 ? 8 : place + 2, 0);
}
/* How far R2 is down, 0 to 9, from its 0 to 255. Held at the edge of a place it stays in the one it was in */
static inline int pad_pull_place(int was, int r2) {
    const int now = r2 * 10 / 256;
    return now > was || r2 < was * 256 / 10 - 8 ? now : was;
}

/* The light bar's colour for the menu's row: 0 when there is none to show yet (no Link seen) */
static inline int pad_feel_light(PadFeel *f, const PadFeelGame *g, int row, int64_t now, uint8_t rgb[3]) {
    static const uint8_t tunics[3][3] = {{10, 130, 25}, {150, 45, 0}, {0, 60, 170}};
    if (row == PAD_LIGHT_OFF || g->life_max <= 0) return 0;
    if (f->hit_ns && f->hit_ns > f->flash_ns && (!f->flash_ns || f->hit_ns - f->flash_ns >= 500000000LL)) f->flash_ns = f->hit_ns;
    if (f->flash_ns && now - f->flash_ns < 150000000LL) {
        rgb[0] = 255, rgb[1] = rgb[2] = 0;
        return 1;
    }
    if (g->life > 0 && g->life <= 4) {
        const float turn = (float)(now % 1000000000LL) * 1e-9f, k = 0.15f + 0.85f * (1.0f - cosf(6.2831853f * turn)) * 0.5f;
        rgb[0] = (uint8_t)(255.0f * k), rgb[1] = (uint8_t)(64.0f * k), rgb[2] = 0;
        return 1;
    }
    if (row == PAD_LIGHT_HEARTS) {
        float part = (float)g->life / (float)g->life_max;
        part = part > 1.0f ? 1.0f : part < 0.0f ? 0.0f : part;
        rgb[0] = (uint8_t)(part >= 0.5f ? 360.0f * (1.0f - part) : 180.0f), rgb[1] = (uint8_t)(part >= 0.5f ? 140.0f : 280.0f * part), rgb[2] = 0;
        return 1;
    }
    memcpy(rgb, tunics[g->tunic >= 0 && g->tunic < 3 ? g->tunic : 0], 3);
    return 1;
}
