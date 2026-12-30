"""The DualSense's triggers and light bar (host/ps5/pad_feel.h) and what is read of the game for them (game/oot_pad_feel.c). Compiled and run.

R2 by the item on ZR: the bow's pull grows along the trigger and is slack with no arrows, the Hookshot has a catch, the
hammer is heavy and shakes after a blow, the rod shakes with a fish; L2 shakes once for a hit, and a load with less life is
none. No play lets both go. Every effect is one the console takes: places 0 to 9, strengths 0 to 8. The light bar has the
tunic's colour or the hearts', flashes at most twice a second and breathes at the last heart. The reads are bounded: a
pointer to nowhere is no item.

    python -I -B tests/test_ps5_pad_feel.py [--cc gcc]
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int failed;
#define CHECK(x) do { if (!(x)) printf("FAIL %d: %s\n", __LINE__, #x), failed = 1; } while (0)
/* ---- a made-up game */
static uint8_t mem[0x9000];
static int64_t now_ns = 1000000000;
#define G64(a) (*(uint64_t *)(mem + (a)))
#define G32(a) (*(uint32_t *)(mem + (a)))
int hos_mem_region(uint64_t a, uint64_t n) { return a >= 0x100 && a + n <= sizeof mem; }
int64_t hos_now_ns(void) { return now_ns; }
void hos_log(const char *f, ...) { (void)f; }
volatile int hos_oc_wait;
#include "flags.h"
static int64_t life = 12, life_max = 40, arrows = 30, seeds = 0;
static const char *armor = "Armor_Adult_Zora";
uint64_t game_flags_mgr(void) { return 1; }
uint32_t game_flag_hash(const char *s, size_t n) { return strstr(s, "Seed") ? 1 : strstr(s, "Arrow") ? 2 : n == strlen("PlayerStatus.EquipArmor") ? 3 : 0; }
int game_flag_number(uint64_t m, int kind, uint32_t h, int64_t *v) {
    CHECK(m == 1 && kind == GAME_FLAG_INT);
    *v = h == 1 ? seeds : h == 2 ? arrows : h == 0x31ab5580u ? life : h == 0xfbe01da1u ? life_max : -1;
    return h == 1 || h == 2 || h == 0x31ab5580u || h == 0xfbe01da1u;
}
int game_flag_text(uint64_t m, uint32_t h, char *b, size_t n) { CHECK(m == 1 && h == 3); return armor ? snprintf(b, n, "%s", armor), 1 : (b[0] = 0); }
#include "oot_pad_feel.c"

enum { ACTOR = 0x1000, PARTS = 0x2000, PLAYER = 0x3000, ACTION = 0x4000, LAYER = 0x5000 };
static PadFeelGame look(uint32_t code, uint32_t doing) {
    PadFeelGame g;
    G64(ACTOR + 0x270) = PARTS, G64(PARTS + 0x358) = PLAYER, G32(PLAYER + 0x7d0) = code;
    G64(PARTS + 0x188) = ACTION, G64(ACTION + 0x1c0) = LAYER, G32(LAYER + 0x28) = doing;
    now_ns += 60000000;
    hos_oot_pad_feel_update(ACTOR, PARTS);
    hos_oot_pad_feel_now(&g);
    return g;
}
/* ---- what the console takes */
static void takes(const PadTrigger *t, int line) {
    int ok = t->mode <= PAD_TRIGGER_SLOPE;
    const uint8_t *d = t->data;
    if (t->mode == PAD_TRIGGER_PULL) ok &= d[0] <= 9 && d[1] >= 1 && d[1] <= 8;
    if (t->mode == PAD_TRIGGER_CATCH) ok &= d[0] >= 2 && d[0] <= 7 && d[1] > d[0] && d[1] <= 8 && d[2] >= 1 && d[2] <= 8;
    if (t->mode == PAD_TRIGGER_SHAKE) ok &= d[0] <= 9 && d[1] >= 1 && d[1] <= 8 && d[2] >= 1;
    if (t->mode == PAD_TRIGGER_PULL_EACH) for (int i = 0; i < 10; i++) ok &= d[i] <= 8;
    if (t->mode == PAD_TRIGGER_SLOPE) ok &= d[0] <= 8 && d[1] > d[0] && d[1] <= 9 && d[2] >= 1 && d[2] <= 8 && d[3] >= 1 && d[3] <= 8;
    for (int i = 10; i < 48; i++) ok &= !d[i];
    if (!ok) printf("FAIL %d: mode %u, %u %u %u\n", line, t->mode, d[0], d[1], d[2]), failed = 1;
}
static PadFeel f;
static PadTrigger t[2];
static void at(const PadFeelGame *g, float rumble, int64_t ns) {
    pad_feel_look(&f, g, ns);
    pad_feel_triggers(&f, g, rumble, ns, t);
    takes(&t[0], __LINE__), takes(&t[1], __LINE__);
}
int main(void) {
    CHECK(sizeof(PadTrigger) == 56 && offsetof(PadTriggers, side) == 8 && offsetof(PadTrigger, data) == 8);
    /* the game's reads */
    PadFeelGame g;
    hos_oot_pad_feel_now(&g);
    CHECK(!g.play);
    g = look(0x1e, 40);
    CHECK(g.play && g.item == PAD_ITEM_BOW && g.ammo == 30 && g.life == 12 && g.life_max == 40 && g.tunic == PAD_TUNIC_ZORA);
    armor = "Armor_Adult_Goron";
    g = look(0x04, 40);
    CHECK(g.item == PAD_ITEM_BOW && g.ammo == 0 && g.tunic == PAD_TUNIC_GORON);
    armor = NULL;
    CHECK(look(0x05, 40).item == PAD_ITEM_HOOK && look(0x06, 40).item == PAD_ITEM_HOOK && look(0x07, 40).item == PAD_ITEM_HAMMER && look(0x0a, 40).item == PAD_ITEM_SPELL);
    CHECK(look(0x03, 40).item == PAD_ITEM_NONE && look(0xffffffffu, 40).item == PAD_ITEM_NONE && look(0x05, 40).tunic == PAD_TUNIC_KOKIRI);
    CHECK(look(0x1e, 52).item == PAD_ITEM_ROD);
    G32(LAYER + 0x4c) = 52;
    CHECK(look(0x1e, 0x11a).item == PAD_ITEM_ROD);
    G64(PARTS + 0x358) = 0xdead0000, G64(ACTION + 0x1c0) = 0;
    now_ns += 60000000;
    hos_oot_pad_feel_update(ACTOR, PARTS);
    hos_oot_pad_feel_now(&g);
    CHECK(g.play && g.item == PAD_ITEM_NONE && g.ammo == -1);
    hos_oc_wait = 1, hos_oot_pad_feel_now(&g);
    CHECK(!g.play);
    hos_oc_wait = 0, now_ns += 300000000, hos_oot_pad_feel_now(&g);
    CHECK(!g.play);
    /* the triggers */
    int64_t ns = 5000000000LL;
    g = (PadFeelGame){1, PAD_ITEM_BOW, 5, 40, 40, 0};
    at(&g, 0, ns);
    CHECK(t[0].mode == PAD_TRIGGER_OFF && t[1].mode == PAD_TRIGGER_PULL_EACH && !t[1].data[0] && t[1].data[9] == 8);
    for (int i = 1; i < 10; i++) CHECK(t[1].data[i] >= t[1].data[i - 1]);
    CHECK(pad_trigger_plainer(t[1], 0, 5).mode == PAD_TRIGGER_PULL_EACH);
    const PadTrigger slope = pad_trigger_plainer(t[1], 1, 5);
    takes(&slope, __LINE__);
    CHECK(slope.mode == PAD_TRIGGER_SLOPE && slope.data[3] > slope.data[2]);
    for (int i = 0, was = 0; i < 10; i++) {   /* (the plain one: stronger the farther R2 is down) */
        const PadTrigger plain = pad_trigger_plainer(t[1], 2, i);
        takes(&plain, __LINE__);
        CHECK(plain.mode == PAD_TRIGGER_PULL && plain.data[1] >= was);
        was = plain.data[1];
        if (i == 9) CHECK(was == 8);
    }
    {   /* (R2 down and up: every place, no to and fro at an edge) */
        int place = 0, changes = 0;
        for (int r = 0; r < 256; r++) { const int p = pad_pull_place(place, r); changes += p != place, place = p; }
        CHECK(place == 9 && changes == 9);
        for (int r = 255; r >= 0; r--) place = pad_pull_place(place, r);
        CHECK(place == 0);
        place = pad_pull_place(0, 128), changes = 0;
        for (int i = 0; i < 100; i++) { const int p = pad_pull_place(place, 128 - (i & 1) * 5); changes += p != place, place = p; }
        CHECK(place == 5 && !changes);
    }
    g.ammo = 0, at(&g, 0, ns);
    CHECK(t[1].mode == PAD_TRIGGER_OFF);
    g.ammo = -1, at(&g, 0, ns);
    CHECK(t[1].mode == PAD_TRIGGER_PULL_EACH);
    g.item = PAD_ITEM_HOOK, at(&g, 0.5f, ns);
    CHECK(t[1].mode == PAD_TRIGGER_CATCH && pad_trigger_plainer(t[1], 2, 5).mode == PAD_TRIGGER_CATCH);
    g.item = PAD_ITEM_HAMMER, at(&g, 0.05f, ns);
    CHECK(t[1].mode == PAD_TRIGGER_PULL);
    at(&g, 0.2f, ns);
    CHECK(t[1].mode == PAD_TRIGGER_SHAKE && t[1].data[1] == 8);
    at(&g, 0, ns + 400000000);
    CHECK(t[1].mode == PAD_TRIGGER_SHAKE);
    at(&g, 0, ns + 460000000);
    CHECK(t[1].mode == PAD_TRIGGER_PULL);
    for (int k = 0; k <= 20; k++)
        for (int item = 0; item <= PAD_ITEM_ROD; item++) g.item = item, at(&g, (float)k / 20.0f, ns += 1000000000);
    g.item = PAD_ITEM_ROD, at(&g, 0, ns += 1000000000);
    CHECK(t[1].mode == PAD_TRIGGER_PULL);
    at(&g, 0.1f, ns);
    CHECK(t[1].mode == PAD_TRIGGER_SHAKE);
    g.life = 36, at(&g, 0, ns += 1000000000);   /* (a hit) */
    CHECK(t[0].mode == PAD_TRIGGER_SHAKE);
    at(&g, 0, ns + 149000000);
    CHECK(t[0].mode == PAD_TRIGGER_SHAKE);
    at(&g, 0, ns + 150000000);
    CHECK(t[0].mode == PAD_TRIGGER_OFF);
    g.play = 0, at(&g, 1, ns + 160000000);
    CHECK(!t[0].mode && !t[1].mode);
    g.life = 8, at(&g, 1, ns + 170000000);      /* (a load with less life) */
    g.play = 1, at(&g, 0, ns + 180000000);
    CHECK(!t[0].mode);
    g.life_max = 0, at(&g, 0, ns), g.life = 4, g.life_max = 40, at(&g, 0, ns + 1000000000);
    CHECK(!t[0].mode);
    /* the light bar */
    uint8_t c[3], d[3];
    memset(&f, 0, sizeof f);
    g = (PadFeelGame){1, 0, -1, 40, 40, PAD_TUNIC_KOKIRI};
    ns = 100000000000LL;
    pad_feel_look(&f, &g, ns);
    CHECK(pad_feel_light(&f, &g, PAD_LIGHT_TUNIC, ns, c) && c[1] > c[0] && c[1] > c[2]);
    g.tunic = PAD_TUNIC_GORON;
    CHECK(pad_feel_light(&f, &g, PAD_LIGHT_TUNIC, ns, c) && c[0] > c[1] && c[0] < 200);
    g.tunic = PAD_TUNIC_ZORA;
    CHECK(pad_feel_light(&f, &g, PAD_LIGHT_TUNIC, ns, c) && c[2] > c[1]);
    CHECK(!pad_feel_light(&f, &g, PAD_LIGHT_OFF, ns, c));
    int flashes = 0, red = 0;
    for (int ms = 0; ms < 5000; ms += 10) {     /* (hit ten times a second for five: at most two flashes a second) */
        if (ms % 100 == 0) g.life = g.life == 40 ? 39 : 40;
        pad_feel_look(&f, &g, ns + ms * 1000000LL);
        pad_feel_light(&f, &g, PAD_LIGHT_TUNIC, ns + ms * 1000000LL, c);
        const int is = c[0] == 255 && !c[1] && !c[2];
        flashes += is && !red, red = is;
    }
    CHECK(flashes >= 5 && flashes <= 11);
    ns += 60000000000LL;
    g.life = 40, pad_feel_look(&f, &g, ns);
    CHECK(pad_feel_light(&f, &g, PAD_LIGHT_HEARTS, ns, c) && c[1] == 140 && !c[0]);
    g.life = 20, f.life = 20, pad_feel_light(&f, &g, PAD_LIGHT_HEARTS, ns, c);
    CHECK(c[0] == 180 && c[1] == 140);
    g.life = 5, f.life = 5, pad_feel_light(&f, &g, PAD_LIGHT_HEARTS, ns, c);
    CHECK(c[0] == 180 && c[1] < 60);
    g.life = 4, f.life = 4, pad_feel_light(&f, &g, PAD_LIGHT_HEARTS, ns, c), pad_feel_light(&f, &g, PAD_LIGHT_HEARTS, ns + 500000000, d);
    CHECK(c[0] < 50 && d[0] > 240 && d[1] > 50 && !d[2]);
    g.life_max = 0;
    CHECK(!pad_feel_light(&f, &g, PAD_LIGHT_HEARTS, ns, c));
    return failed;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"))
    args = parser.parse_args()
    code = (ROOT / "game/oot_pad_feel.c").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory() as td:
        # (the game's header is the lift's: the made-up game above stands in for it)
        Path(td, "oot_pad_feel.c").write_text(code.replace('#include "game_host.h"\n', "").replace('"../host/ps5/pad_feel.h"', '"ps5/pad_feel.h"'), encoding="utf-8")
        src, exe = Path(td) / "t.c", Path(td) / "t"
        src.write_text("#include <stddef.h>\n" + TEST, encoding="utf-8")
        subprocess.run([args.cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fno-strict-aliasing", "-I", td, "-I", str(ROOT / "host"), "-I", str(ROOT / "game"), str(src), "-o", str(exe), "-lm"],
                       check=True)
        subprocess.run([str(exe)], check=True)
    # the pads' poll drives it, a closing game lets go, and Link's update is where the game is read
    pads, layer = ((ROOT / f).read_text(encoding="utf-8") for f in ("host/pad_sdl.c", "host/ps5/hos_sdl_ps5.c"))
    assert "hos_ps5_pad_feel_tick(rx_option(HOS_OPT_ADAPTIVE_TRIGGERS, 1), rx_option(HOS_OPT_LIGHT_BAR, 1), strongest);" in pads
    assert pads.index("hos_ps5_pad_feel_end();\n#endif") < pads.index("hos_pad_speaker_forget(pads[i].gc);\n        hos_sdl_pad_close(pads[i].gc);")
    assert "if (rx_option(1, 0)) g.play = 0;" in layer
    assert "hos_oot_pad_feel_update(actor, components);" in (ROOT / "game/oot_tools.c").read_text(encoding="utf-8")
    print("test_ps5_pad_feel: OK")


if __name__ == "__main__":
    main()
