/* (Longshot Trinity) Grass distance: how far the short grass blades reach (Kokiri Forest's tufts, the moss on stones and walls), as Longshot PC has it since its #4325.

   The game draws those blades from patches its compute programs hand out around Link within a radius, 22 m or 30 m, and fades each by its distance in the programs that draw it. The
   foliage view makes the three numbers for each view every frame, in a block on its stack that it then copies to the view's constants: the hook site foliage.grassReach is right before
   that copy. At n times the reach the radius is made n times as large and both fades n times as far.

   Before, the renderer changed the numbers in the copies of four programs it knew by name. The game has 44 that read them, and goes from one to another as it plays: whenever one ran that
   was not among the four, all the grass past the game's own reach was gone for those frames. It flickered (a player's report, December 29, 2026). */
#include "game_host.h"
#include "a64.h"
#include "game.h"
#include "sites.h"
#include <string.h>

int hos_mem_region(uint64_t addr, uint64_t size);
float rx_grass_reach(void);   /* (the renderer's, gpu/vk/vk_menu.cpp: the row's, or RX_VK_GRASS_DISTANCE's for the run) */

static volatile float reach_now = 1.0f;

/* A word of the view's made by times as large: a number above 0 alone. The game makes it anew for each view, so nothing adds up */
static void scale(uint64_t at, float by) {
    float v;
    memcpy(&v, GP(at), 4);
    if (!(v > 0.0f && v < 1e9f)) return;
    v *= by;
    memcpy(GP(at), &v, 4);
}

/* foliage.grassReach: the block made, not copied yet */
int hos_site_foliage_grass_reach(Ctx *A64_NOESC c) {
    const float reach = reach_now;
    const uint64_t sp = c->x[31];
    if (!(reach > 1.0f) || !hos_mem_region(sp + 0x190, 0x78)) return 0;
    static volatile float said;   /* (the times last told: once for each the row is set to) */
    float was[3];
    memcpy(&was[0], GP(sp + 0x204), 4), memcpy(&was[1], GP(sp + 0x190), 8);
    scale(sp + 0x204, reach);         /* (the radius) */
    scale(sp + 0x190, 1.0f / reach);  /* (the fades' reciprocals) */
    scale(sp + 0x194, 1.0f / reach);
    if (said != reach) {
        float now;
        memcpy(&now, GP(sp + 0x204), 4);
        said = reach;
        hos_log("grass: Grass distance %gx: the short blades' radius %g m, the game's %g; the game's fades %g %g", (double)reach, (double)now, (double)was[0], (double)was[1], (double)was[2]);
    }
    return 0;
}

/* Link's update, once a frame of play (game/oot_tools.c): the site on while the row is above the game's */
void hos_oot_grass_update(void) {
    static int on;
    const float reach = rx_grass_reach();
    const int want = reach > 1.0f;
    if (on && !want) hos_log("grass: Grass distance: the game's own again");
    reach_now = reach;
    if (want == on) return;
    on = want;
    if (!hos_site_set("foliage.grassReach", want ? hos_site_foliage_grass_reach : NULL) && want) hos_log("grass: this build has no hook where the game makes the grass's reach: Grass distance does nothing");
}
