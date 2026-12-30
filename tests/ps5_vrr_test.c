/* tests/test_ps5_vrr.py's: the driver's own flips (ps5/mesa-patches/0010-vrr.patch) over a model of a 4K120 display that keeps 119.88 Hz or, released on a VRR link,
   refreshes when a flip comes and by itself at 48 Hz. ps5_vrr_rules.inc and ps5_vrr_flips.inc are the patch's code as it is. */
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX2(a, b) ((a) > (b) ? (a) : (b))
#define PUBLIC
#define PS5_VIDEO_OUT_FLIP_STATUS_WORDS 16
#define PS5_VIDEO_OUT_FLIP_VSYNC 1
#define VIDEOOUT_FLIP_AT_ONCE 2
typedef int mtx_t;
typedef int once_flag;
static int videoout_once;
static void videoout_output_init_once(void) {}
#define call_once(a, b) ((void)(a), (b)())
#define mtx_lock(m) ((void)(m))
#define mtx_unlock(m) ((void)(m))

#include "ps5_vrr_rules.inc"

/* ---- the console and its display ---- */
enum { SCAN = 8342, FLOOR = 20873 };
static struct {
   bool link, released, mark, refuses_at_once;   /* link: VRR on in the console's settings and on the display */
   double now, scan, vblank;                     /* us: the last scan-out's start, whatever began it, and the last by a vblank */
   int64_t waiting, shown;                       /* a flip for the next vblank; the one on the screen */
   double shown_at;
   int tears, holds, releases;
} tv;
static double shown_us[4096];
static void scan(double at, bool vblank) {
   tv.scan = at;
   if (vblank) tv.vblank = at;
   if (tv.waiting) tv.shown = tv.waiting, tv.shown_at = at, shown_us[tv.shown % 4096] = at, tv.waiting = 0;
}
static void run_to(double t) {
   for (;;) {
      double next;
      if (!(tv.link && tv.released)) next = tv.scan + SCAN;
      else if (tv.waiting && tv.now <= tv.scan + SCAN) next = tv.scan + SCAN;   /* (waits at the end of the scan-out: shown there) */
      else next = tv.scan + FLOOR;
      if (next > t) break;
      tv.now = next;
      scan(next, true);
   }
   tv.now = t;
}
static int sceVideoOutVrrUnpegFromFixedRate(int32_t h) {
   (void)h;
   tv.releases++;
   if (tv.mark) return (int)0x8029001cu;
   tv.mark = true, tv.released = true;
   return 0;
}
static int sceVideoOutVrrPegToFixedRate(int32_t h, uint64_t a, uint64_t b) {
   (void)h, (void)a, (void)b;
   tv.holds++;
   if (!tv.mark) return (int)0x8029001cu;
   tv.mark = false, tv.released = false;
   return 0;
}
static int sceVideoOutSubmitFlip(int32_t h, int32_t buffer, uint32_t mode, int64_t argument) {
   (void)h, (void)buffer;
   if (mode == VIDEOOUT_FLIP_AT_ONCE) {
      if (tv.refuses_at_once) return -1;
      if (tv.now < tv.scan + SCAN) tv.tears++;
      tv.waiting = argument;
      scan(tv.now, false);
   } else {
      tv.waiting = argument;
   }
   return 0;
}
static int sceVideoOutGetVblankStatus(int32_t h, void *status) { (void)h; ((uint64_t *)status)[1] = (uint64_t)tv.vblank; return 0; }
static uint64_t sceKernelGetProcessTime(void) { return (uint64_t)tv.now; }

struct wsi_videoout_output {
   mtx_t lock;
   int handle;
   int64_t flip_argument;
   bool vrr_declared, vrr_calls, vrr_possible, vrr_wanted;
   int vrr_state;
   int32_t vrr_answer;
   struct wsi_videoout_vrr_counts vrr_counts;
   uint64_t vrr_last_us, vrr_at_once_us;
   uint64_t vrr_held_us;
   bool vrr_asking;
};
static struct wsi_videoout_output videoout_output;
static int64_t videoout_shown_argument_locked(void) { return videoout_output.flip_argument ? tv.shown : 0; }

#include "ps5_vrr_flips.inc"

/* ---- the game ---- */
static bool marked;                          /* system software 13.60 answers a first release with 0x8029001c: its mark is set as the title opens the output */
static uint32_t seed = 1;
static double noise(void) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0 - 0.5; }
static void start(bool link, bool possible) {
   memset(&tv, 0, sizeof tv), memset(&videoout_output, 0, sizeof videoout_output);
   tv.link = link, tv.now = tv.scan = tv.vblank = 1e6;
   tv.released = true, tv.mark = marked;      /* (as the system opens a title that declares it) */
   videoout_output.vrr_calls = videoout_output.vrr_declared = true, videoout_output.vrr_possible = possible;
   videoout_output.vrr_state = -1;
   seed = 1;
}
/* n frames, one each `each` us with up to `jitter` between two; the unevenness: how far the time between two frames on the screen is from the time between the two being done */
static double play(int n, double each, double jitter, bool plain, double *worst) {
   double t = tv.now, last_done = 0, last_shown = 0, sum = 0;
   double *done = calloc((size_t)n + 1, sizeof(double)), *seen = calloc((size_t)n + 1, sizeof(double));
   const int64_t first = videoout_output.flip_argument + 1;
   for (int i = 0; i < n; i++) {
      t += each + noise() * 2 * jitter;
      run_to(t);
      const int64_t argument = videoout_output.flip_argument + 1;
      const int r = plain ? sceVideoOutSubmitFlip(0, 0, PS5_VIDEO_OUT_FLIP_VSYNC, argument) : videoout_submit_flip_locked(0, argument);
      if (r) exit(printf("a flip refused: %d\n", r));
      videoout_output.flip_argument = argument;
      done[i] = t;
      if (i > 0) seen[i - 1] = shown_us[(argument - 1) % 4096];
   }
   run_to(t + 50000);
   seen[n - 1] = shown_us[videoout_output.flip_argument % 4096];
   (void)first;
   *worst = 0;
   int counted = 0;
   for (int i = 10; i < n; i++) {
      if (last_done) {
         const double off = fabs((seen[i] - last_shown) - (done[i] - last_done));
         sum += off * off, counted++;
         if (off > *worst) *worst = off;
      }
      last_done = done[i], last_shown = seen[i];
   }
   free(done), free(seen);
   return sqrt(sum / counted) / 1000;
}
#define NEED(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static int all(void) {
   double worst, held, plain, on;
   uint64_t c[4];

   /* what param.json's words mean to the console, and which 119.88 Hz is kept */
   NEED(wsi_videoout_vrr_declared(0x8440040) && wsi_videoout_vrr_declared(0x40040) && !wsi_videoout_vrr_declared(0x8540040) && !wsi_videoout_vrr_declared(0x140040) && !wsi_videoout_vrr_declared(0x80040));
   NEED(wsi_videoout_keeps_high_refresh(true, 20873000) && wsi_videoout_keeps_high_refresh(true, 8342000) && !wsi_videoout_keeps_high_refresh(true, 16683000) && !wsi_videoout_keeps_high_refresh(true, 0));
   NEED(wsi_videoout_keeps_high_refresh(false, 8342000) && !wsi_videoout_keeps_high_refresh(false, 16683000) && !wsi_videoout_keeps_high_refresh(false, 20873000) && !wsi_videoout_keeps_high_refresh(false, 0));
   NEED(!wsi_videoout_vrr_bound(0, 0) && !wsi_videoout_vrr_bound(5, 5) && !wsi_videoout_vrr_bound(5, 0) && wsi_videoout_vrr_bound(5, 9));

   for (int song = 0; song < 2; song++) {
      const double each = song ? 17700 : 16667, jitter = song ? 1500 : 400;     /* 56.5 a second, unevenly, as a song plays; the steady 60 */
      /* held, nothing asked for: the output the system opened released is held, and frames go at the refreshes of 119.88 Hz */
      start(true, true);
      NEED(wsi_videoout_set_vrr(0) == 1);
      held = play(2000, each, jitter, false, &worst);
      NEED(tv.released == false && wsi_videoout_vrr_state(c) == 0 && tv.tears == 0);
      /* the flag alone, every flip for the next vblank */
      start(true, true);
      sceVideoOutVrrUnpegFromFixedRate(0);
      plain = play(2000, each, jitter, true, &worst);
      /* the driver's */
      start(true, true);
      wsi_videoout_set_vrr(1);
      on = play(2000, each, jitter, false, &worst);
      NEED(wsi_videoout_vrr_state(c) == 1 && tv.released && tv.tears == 0);
      printf("%s: off by %.2f ms at 119.88 Hz, %.2f with VRR and its flips left as they were, %.2f with the driver's; at once %" PRIu64 ", behind %" PRIu64 ", at 48 Hz %" PRIu64 "\n",
             song ? "56.5 a second, uneven" : "60 a second", held, plain, on, c[0], c[1], c[2]);
      NEED(on < 0.35 && on < held / 4 && plain > held && c[0] > 1900);
   }

   /* frames past the display's own refresh and in pairs: never torn, never lost */
   start(true, true);
   wsi_videoout_set_vrr(1);
   play(1500, 24000, 9000, false, &worst);
   NEED(tv.tears == 0 && wsi_videoout_vrr_state(c) == 1 && c[1] > 50 && c[3] > 500 && tv.shown == videoout_output.flip_argument);
   play(1500, 9000, 8000, false, &worst);
   NEED(tv.tears == 0);

   /* the console's VRR off, or none on this display: the calls answer 0 and it keeps 119.88 Hz. Held after a second, and never torn */
   start(false, true);
   wsi_videoout_set_vrr(1);
   play(400, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 2 && !tv.released && tv.tears == 0 && c[0] == 0);
   /* asked for again from the menu: tried again */
   wsi_videoout_set_vrr(0), wsi_videoout_set_vrr(1);
   play(10, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 1);
   /* and one that never waited is not asked again by itself */
   play(400, 16667, 400, false, &worst);
   tv.releases = 0;
   play(1200, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 2 && tv.releases == 0 && !tv.released && tv.tears == 0);

   /* the PS button's menu over the game (a player's log, v2.0.1's test): the output is at a fixed rate meanwhile, and VRR stayed off for the rest of the session.
      Asked again every 2 s, quietly (the title is told a fixed rate all the while), never torn, and on within some 3 s of the menu's end; every time it is opened */
   start(true, true);
   wsi_videoout_set_vrr(1);
   play(300, 16667, 400, false, &worst);
   for (int times = 0; times < 3; times++) {
      NEED(wsi_videoout_vrr_state(c) == 1 && tv.released);
      tv.link = false, tv.releases = 0;
      play(200, 16667, 400, false, &worst);
      for (int i = 0; i < 20; i++) {
         play(60, 16667, 400, false, &worst);
         NEED(wsi_videoout_vrr_state(c) == 2 && tv.tears == 0);
      }
      NEED(tv.releases >= 6 && tv.releases <= 30);
      tv.link = true;
      play(190, 16667, 400, false, &worst);
      NEED(wsi_videoout_vrr_state(c) == 1 && tv.released && tv.tears == 0);
      on = play(600, 16667, 400, false, &worst);
      NEED(on < 0.35 && wsi_videoout_vrr_state(c) == 1);
   }
   /* turned off from the menu's row while the system's menu is over it: stays off, and on when asked */
   tv.link = false;
   play(200, 16667, 400, false, &worst);
   wsi_videoout_set_vrr(0);
   tv.link = true, tv.releases = 0;
   play(600, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 0 && !tv.released && tv.releases <= 1);
   wsi_videoout_set_vrr(1);
   play(20, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 1 && tv.released);

   /* a flip at once refused: that flip goes at the next vblank and the output is held */
   start(true, true);
   tv.refuses_at_once = true;
   wsi_videoout_set_vrr(1);
   play(100, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 2 && !tv.released && tv.shown == videoout_output.flip_argument);
   /* and of a display that took them before: tried again */
   start(true, true);
   wsi_videoout_set_vrr(1);
   play(300, 16667, 400, false, &worst);
   tv.refuses_at_once = true;
   play(300, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 2 && tv.shown == videoout_output.flip_argument);
   tv.refuses_at_once = false;
   play(190, 16667, 400, false, &worst);
   NEED(wsi_videoout_vrr_state(c) == 1 && tv.released && tv.tears == 0);

   /* on and off from the menu while it plays */
   start(true, true);
   for (int i = 0; i < 8; i++) {
      wsi_videoout_set_vrr(i & 1);
      play(100, 16667, 400, false, &worst);
      NEED(tv.released == (i & 1) && wsi_videoout_vrr_state(c) == (i & 1) && tv.tears == 0);
   }
   /* a 59.94 Hz output: held, whatever is asked */
   start(true, false);
   NEED(wsi_videoout_set_vrr(1) == 0);
   play(20, 16667, 400, false, &worst);
   NEED(!tv.released && wsi_videoout_vrr_state(c) == -2);
   /* no such calls in the system software, or a title that does not declare it: nothing is called */
   start(false, false);
   videoout_output.vrr_calls = false, tv.releases = tv.holds = 0;
   wsi_videoout_set_vrr(1);
   play(20, 16667, 400, false, &worst);
   NEED(tv.releases == 0 && tv.holds == 0);
   return 0;
}
int main(void) {
   for (int i = 0; i < 2; i++) {
      marked = i != 0;
      printf("%s\n", marked ? "a first release answered with 0x8029001c:" : "a first release taken:");
      if (all()) return 1;
   }
   puts("OK");
   return 0;
}
