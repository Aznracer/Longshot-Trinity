/* (longshot) The texture data heap's compaction asked for once in a while: the lifted f_80797240 calls
   hos_oot_tex_compact_due where the game asks for a round (the hook site texture.compactAsk); game/oot_tex_compact.h
   has why and the rule.
   HOS_TEX_COMPACT_MS=<ms>: at least that long between two rounds (1000 with no switch; on a PS5 it goes by what is drawn:
   oot_tex_compact_paced_gap_ns); 0: at every frame, as the game has it; off: never. */
#include "game_host.h"   /* (what the host gives the game: host/game_host.h) */
#include "oot_tex_compact.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>

/* (the gap with no switch. Standing in Castle Town's market, 9950X3D and RTX 4070 SUPER, two runs a setting: frames of 16.7 ms
   or more 11.0 and 9.8 % at every frame, 1.4 and 1.4 % at 1000, 1.7 and 1.3 % at 3000, 3.0 and 1.2 % never. 1000 keeps the
   heap compacted, 50 to 88 rounds in those runs, for the same frames as never) */
#define OOT_TEX_COMPACT_DEFAULT_MS 1000

static OotTexCompact compact = OOT_TEX_COMPACT_INIT;
static SRWLOCK compact_lock = SRWLOCK_INIT;   /* (the manager's step runs under its own lock; this does not rely on it) */
static int64_t compact_gap = INT64_MIN;       /* (read once, under compact_lock) */
static long long compact_calls, compact_yes;  /* (under compact_lock: the log's counts) */
static int compact_paced;                     /* (under compact_lock: the gap goes by the last frame's draws) */
static long long compact_quiet;               /* (under compact_lock: rounds asked for while little was drawn) */
#ifdef __PROSPERO__
int hos_ps5_last_draws(void);   /* (host/ps5/win32_ps5.c) */
#endif

/* (the gap's clock: the wall's, or the game clock's while an input recording is recorded or played, so a compaction falls on
   the same frame of a replay as of its recording: host/input_movie.c; under compact_lock) */
int64_t hos_input_movie_time(HosMovieTime *t, int64_t wall_ns);
static HosMovieTime compact_time;

int hos_oot_tex_compact_due(void) {
    const int64_t wall = hos_now_ns();
    AcquireSRWLockExclusive(&compact_lock);
    const int64_t now = hos_input_movie_time(&compact_time, wall);
    if (compact_gap == INT64_MIN) {
        compact_gap = oot_tex_compact_gap_ns(getenv("HOS_TEX_COMPACT_MS"), OOT_TEX_COMPACT_DEFAULT_MS);
#ifdef __PROSPERO__
        const char *set = getenv("HOS_TEX_COMPACT_MS");
        compact_paced = !(set && *set);
#endif
        if (compact_paced)
            hos_log("tex: the game's texture heap is compacted at most every %d ms in play and every %d ms while little is drawn "
                    "(HOS_TEX_COMPACT_MS=1000: once a second, as before v1.0.2)", OOT_TEX_COMPACT_PLAY_MS, OOT_TEX_COMPACT_QUIET_MS);
        else if (compact_gap < 0)
            hos_log("tex: the game's texture heap is never compacted (HOS_TEX_COMPACT_MS=off; 0: at every frame, the game's own)");
        else if (compact_gap > 0)
            hos_log("tex: the game's texture heap is compacted at most every %lld ms (HOS_TEX_COMPACT_MS; 0: at every frame, "
                    "the game's own; off: never)", (long long)(compact_gap / 1000000));
    }
    int quiet = 0;
    int64_t gap = compact_gap;
#ifdef __PROSPERO__
    if (compact_paced) {
        const int draws = hos_ps5_last_draws();
        gap = oot_tex_compact_paced_gap_ns(draws), quiet = oot_tex_compact_quiet(draws);
    }
#endif
    const int due = oot_tex_compact_due(&compact, gap, now);
    compact_calls++, compact_yes += due, compact_quiet += due && quiet;
    /* (with a gap, every 3,600 asks: how many rounds the manager was let ask for) */
    if (compact_gap != 0 && compact_calls % 3600 == 0)
        hos_log("tex: the game's texture heap: %lld compaction rounds asked for in %lld frames without one running, "
                "%lld of them while little was drawn", compact_yes, compact_calls, compact_quiet);
    ReleaseSRWLockExclusive(&compact_lock);
    return due;
}
