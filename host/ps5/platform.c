/*
 * PS5 Vulkan Template - the console: klog, the splash, the pad, sound, time, the exit.
 *
 * Copyright (C) 2026 Mihawk
 *
 * This code is licensed under the MIT license (MIT) (http://opensource.org/licenses/MIT)
 *
 * Every console call here is one PS5_vkQuake, PS5_RetroArch or PS5_Vulkan's
 * smoke test runs with; no SDK header declares them.
 */
#include "platform.h"

#include "pad_haptics.h"

#include <ps5platform/klog.h>
#include <ps5platform/videoout.h>

#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>   /* (getenv: undeclared, it was taken to return an int) */
#include <string.h>
#include <time.h>

int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int sceUserServiceInitialize(const void *params);
int sceUserServiceGetInitialUser(int32_t *user_id);
/* The signed-in users, at most four; unused entries are -1. */
struct user_list {
   int32_t user_id[4];
};
int sceUserServiceGetLoginUserIdList(struct user_list *list);
int scePadInit(void);
int scePadOpen(int32_t user_id, int32_t port_type, int32_t index, const void *params);
int scePadGetHandle(int32_t user_id, int32_t port_type, int32_t index);
int scePadRead(int32_t handle, void *samples, int32_t capacity);
int scePadClose(int32_t handle);
int scePadSetVibrationMode(int32_t handle, int32_t mode);
int scePadSetVibration(int32_t handle, const void *vibration);
int scePadSetLightBar(int32_t handle, const void *color);
int scePadResetLightBar(int32_t handle);
int scePadSetTriggerEffect(int32_t handle, const void *effects);
int scePadSetMotionSensorState(int32_t handle, bool enabled);
int scePadSetTiltCorrectionState(int32_t handle, bool enabled);
int scePadSetAngularVelocityDeadbandState(int32_t handle, bool enabled);
int scePadResetOrientation(int32_t handle);
int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate,
                    uint32_t format);
int sceAudioOutOutput(int32_t port, const void *samples);
int sceAudioOutClose(int32_t port);
int sceKernelUsleep(uint32_t microseconds);
int sceKernelHasNeoMode(void);   /* (1: the console can run Neo mode, as the Pro does; 0: a base PS5) */
int sceKernelIsNeoMode(void);    /* (1: it runs Neo mode now) */

void
platform_init(const char *title_name)
{
   static char prefix[64];
   snprintf(prefix, sizeof(prefix), "[%s] ", title_name);
   const int captured = ps5_klog_capture_stderr(prefix);
   int hos_ps5_klog_queue_start(void);   /* (klog_queue.c: no thread of the game waits for klog) */
   const int queued = captured == 0 && hos_ps5_klog_queue_start();
   say("starts (standard error to klog: %s)", captured != 0 ? "no" : queued ? "yes, by a queue" : "yes");
   /* The shell's splash covers the title's frames until it is dismissed. */
   say("splash dismissed: %d", sceSystemServiceHideSplashScreen());
   const int32_t vout = sceVideoOutOpen(PS5_VIDEO_OUT_USER_SYSTEM, 0, 0, NULL);
   if (vout >= 0) {
      if (sceVideoOutIsOutputSupported(vout, PS5_VIDEO_OUT_MODE_HIGH_FRAME_RATE, NULL, NULL, NULL) > 0) {
         const int rc = sceVideoOutConfigureOutput(vout, PS5_VIDEO_OUT_MODE_HIGH_FRAME_RATE, NULL, NULL, NULL);
         say("120Hz VideoOut: mode 15 configured (rc=0x%08x)", (unsigned)rc);
      }
      sceVideoOutClose(vout);
   }
   const int pro = platform_is_pro();
   say("console: %s", pro == 1 ? "a PS5 Pro" : pro == 0 ? "a base PS5" : "its kind not read");
}

/* 1 on a PS5 Pro, 0 on a base PS5, -1 when the console does not say, read once. sceKernelHasNeoMode and
 * sceKernelIsNeoMode are libkernel's: the ones a title may call. The model-name call the SDK's samples/hwinfo uses is the
 * owner of a library a title loads none of, so it is a null import at run time: it is not used. Neo mode is the Pro's:
 * the base console answers 0 to both, the Pro 1 to both. */
int
platform_is_pro(void)
{
   static int pro = -1;
   if (pro < 0) {   /* (v1.5.0: asked again while the console does not say: the first to ask is before main now, host/hos_main.c pro_defaults) */
      const int has = sceKernelHasNeoMode(), neo = sceKernelIsNeoMode();
      pro = has < 0 || neo < 0 ? -1 : neo ? 1 : 0;
   }
   return pro;
}

void
say(const char *format, ...)
{
   va_list args;
   va_start(args, format);
   vfprintf(stderr, format, args);
   va_end(args);
   fputc('\n', stderr);
   fflush(stderr);
}

double
now_seconds(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* The title ends by asking the shell to close it. exit() and returning from
 * _start both kill it, and the console then reports a crash over a run that
 * worked. The CRT calls this after main returns; the shell closes the title
 * asynchronously, so it must wait and never return. */
void
catchReturnFromMain(int status)
{
   say("exit status %d: asking the shell to close the title", status);
   fflush(NULL);
   (void)sceSystemServiceLoadExec("exit", NULL);
   for (;;)
      sceKernelUsleep(100000);
}

/* ----------------------------------------------------------------- the pad */

/* One sample as the console writes it: 120 bytes, the layout PS5_vkQuake and
 * ProsperoLight read. */
struct pad_sample {
   uint32_t buttons;
   uint8_t left_x, left_y, right_x, right_y, l2, r2;
   uint8_t padding[2];
   float orientation[4]; /* x, y, z, w: the pad's own fusion, unused (host/hos_motion.h fuses the two below) */
   float accel[3];       /* G, once scePadSetMotionSensorState has turned the sensors on */
   float gyro[3];        /* rad/s */
   uint8_t touch[24];
   int32_t connected;
   uint64_t timestamp_us;
   uint8_t extension[16];
   uint8_t connected_count;
   uint8_t remaining[15];
};
_Static_assert(sizeof(struct pad_sample) == 120, "the console's pad samples are 120 bytes");
_Static_assert(offsetof(struct pad_sample, connected) == 0x4c, "connection state sits at 0x4c");
_Static_assert(offsetof(struct pad_sample, timestamp_us) == 0x50, "the timestamp sits at 0x50");
_Static_assert(offsetof(struct pad_sample, accel) == 0x1c && offsetof(struct pad_sample, gyro) == 0x28,
               "the motion sensors sit at 0x1c and 0x28 (SavageWind's runtime/ps5/input.c, EdGlantine's ps5_pad.hpp)");

/* The two-motor rumble, as PS5_vkQuake and ProsperoLight drive it (the other
 * mode is the DualSense's haptics). */
#define PAD_VIBRATION_COMPATIBLE 2

/* A player: a signed-in user's controller, PS5_ProsperoEden's way. The console
 * pairs each controller with a user, and scePadOpen opens a user's. Player 0 is
 * the user who started the title and stays theirs; about once a second
 * pad_poll reads the signed-in users again, a new user's controller takes the
 * first free player, and a player is let go when their user signs out. */
struct pad_player_state {
   int32_t user;
   int32_t handle;
   bool connected;
   struct pad_sample last;
   struct pad_reading taken[64];
   int taken_count;
   int32_t motion_handle; /* the handle pad_motion turned the sensors on for, -1 none */
};

static struct pad_player_state pad_states[PAD_PLAYERS];
static bool pad_service;
static double pad_next_scan;
/* A user whose controller would not open, said once rather than every scan. */
static int32_t pad_unopened = -1;
#define PAD_SCAN_SECONDS 1.0

/* A player's state while they have a controller, else NULL (and always NULL
 * before pad_open has set the players up). */
static struct pad_player_state *
pad_state(int player)
{
   /* (HOS_PS5_NO_PAD=1, a test run's: no controller is read, so only its input script plays. A press on the real one
    * during a run took the game through the menus early and to another place, and the run measured something else) */
   static int no_pad = -1;
   if (no_pad < 0)
      no_pad = getenv("HOS_PS5_NO_PAD") != NULL;
   if (no_pad || !pad_service || player < 0 || player >= PAD_PLAYERS || pad_states[player].handle < 0)
      return NULL;
   return &pad_states[player];
}

static void
pad_rest(struct pad_player_state *state)
{
   memset(state, 0, sizeof(*state));
   state->user = state->handle = state->motion_handle = -1;
   state->last.left_x = state->last.left_y = state->last.right_x = state->last.right_y = 128;
}

static int pad_openings; /* (player 0's pad opened so many times: pad_opening) */

static bool
pad_player_open(int player, int32_t user, int attempts)
{
   struct pad_player_state *state = &pad_states[player];
   pad_rest(state);
   /* A title can start before the pad service has published the device. */
   int32_t handle = -1;
   for (int attempt = 0; attempt < attempts && handle < 0; attempt++) {
      handle = scePadOpen(user, 0, 0, NULL);
      if (handle < 0 && attempt + 1 < attempts)
         sceKernelUsleep(100000);
   }
   /* A handle this process already holds for the user is reused. */
   if (handle < 0)
      handle = scePadGetHandle(user, 0, 0);
   if (handle < 0) {
      if (user != pad_unopened)
         say("pad: scePadOpen failed for user %d (player %d)", (int)user, player);
      pad_unopened = user;
      return false;
   }
   state->user = user;
   state->handle = handle;
   if (player == 0)
      pad_openings++;
   say("pad: player %d opened for user %d, rumble mode %d", player, (int)user,
       scePadSetVibrationMode(handle, PAD_VIBRATION_COMPATIBLE));
   return true;
}

static void
pad_player_close(int player, const char *why)
{
   struct pad_player_state *state = &pad_states[player];
   if (state->handle < 0)
      return;
   say("pad: player %d let go (user %d %s), close %d", player, (int)state->user, why,
       scePadClose(state->handle));
   pad_rest(state);
}

/* The signed-in users again: player 0 stays; a player whose user signed out is
 * let go; a new user's controller takes the first free player. */
static void
pad_scan(void)
{
   struct user_list list = {{-1, -1, -1, -1}};
   if (sceUserServiceGetLoginUserIdList(&list) < 0)
      return;
   for (int player = 1; player < PAD_PLAYERS; player++) {
      if (pad_states[player].handle < 0)
         continue;
      bool signed_in = false;
      for (int i = 0; i < 4; i++)
         signed_in |= list.user_id[i] >= 0 && list.user_id[i] == pad_states[player].user;
      if (!signed_in)
         pad_player_close(player, "signed out");
   }
   for (int i = 0; i < 4; i++) {
      const int32_t user = list.user_id[i];
      bool known = user < 0;
      for (int player = 0; player < PAD_PLAYERS && !known; player++)
         known = pad_states[player].handle >= 0 && pad_states[player].user == user;
      for (int player = 0; player < PAD_PLAYERS && !known; player++) {
         if (pad_states[player].handle < 0) {
            (void)pad_player_open(player, user, 1);
            break;
         }
      }
   }
}

bool
pad_open(void)
{
   for (int player = 0; player < PAD_PLAYERS; player++)
      pad_rest(&pad_states[player]);
   (void)sceUserServiceInitialize(NULL);
   int32_t user = -1;
   if (sceUserServiceGetInitialUser(&user) < 0 || scePadInit() < 0) {
      say("pad: no user or no pad service");
      return false;
   }
   pad_service = true;
   const bool opened = pad_player_open(0, user, 10);
   pad_scan();
   pad_next_scan = now_seconds() + PAD_SCAN_SECONDS;
   return opened;
}

static float
stick(uint8_t value)
{
   const float v = ((float)value - 128.0f) / 127.0f;
   const float dead = 0.12f;
   if (v > -dead && v < dead)
      return 0.0f;
   return v > 0 ? (v - dead) / (1.0f - dead) : (v + dead) / (1.0f - dead);
}

static void
pad_fill(const struct pad_player_state *state, struct pad *pad)
{
   const uint32_t before = pad->held;
   pad->held = state->handle >= 0 ? state->last.buttons : 0;
   pad->pressed = pad->held & ~before;
   pad->left_x = stick(state->last.left_x);
   pad->left_y = stick(state->last.left_y);
   pad->right_x = stick(state->last.right_x);
   pad->right_y = stick(state->last.right_y);
   pad->l2 = state->last.l2 / 255.0f;
   pad->r2 = state->last.r2 / 255.0f;
   const bool motion = state->handle >= 0 && state->motion_handle == state->handle;
   for (int i = 0; i < 3; i++) {
      pad->accel[i] = motion ? state->last.accel[i] : 0.0f;
      pad->gyro[i] = motion ? state->last.gyro[i] : 0.0f;
   }
}

void
pad_poll(struct pad *pad)
{
   if (pad_service && now_seconds() >= pad_next_scan) {
      pad_scan();
      pad_next_scan = now_seconds() + PAD_SCAN_SECONDS;
   }
   static struct pad_sample samples[64];
   for (int player = 0; player < PAD_PLAYERS; player++) {
      struct pad_player_state *state = pad_state(player);
      if (state == NULL)
         continue;
      state->taken_count = 0;
      const int count = scePadRead(state->handle, samples, 64);
      if (count < 0)
         state->connected = false, state->motion_handle = -1;
      for (int i = 0; i < count && i < 64; i++) {
         const struct pad_sample *s = &samples[i];
         state->taken[state->taken_count++] = (struct pad_reading){
            s->buttons, s->left_x, s->left_y, s->right_x, s->right_y, s->l2, s->r2,
            s->connected != 0, s->timestamp_us};
         state->connected = s->connected != 0;
         /* (a controller that went away comes back with its sensors off, under the same handle: pad_motion sends its
          * switch again when hos_sdl_ps5.c's pad is opened anew and asks, instead of taking it for on already) */
         if (!s->connected)
            state->motion_handle = -1;
         if (s->connected && !(s->buttons & PAD_INTERCEPTED))
            state->last = *s;
         else if (s->connected) /* (the shell has the pad: the aim stops rather than keep the last turn) */
            memset(state->last.gyro, 0, sizeof(state->last.gyro));
      }
   }
   (void)pad_player(0, pad);
}

bool
pad_motion(bool on)
{
   struct pad_player_state *state = pad_state(0);
   if (state == NULL)
      return false;
   if (on == (state->motion_handle == state->handle))
      return true;
   const int r = scePadSetMotionSensorState(state->handle, on);
   if (r < 0) {
      say("pad: motion sensors not turned %s (%#x)", on ? "on" : "off", (unsigned)r);
      return false;
   }
   if (on) {
      const int tilt = scePadSetTiltCorrectionState(state->handle, false);
      const int deadband = scePadSetAngularVelocityDeadbandState(state->handle, false);
      const int reset = scePadResetOrientation(state->handle);
      state->motion_handle = state->handle;
      say("pad: motion sensors on (tilt correction off %#x, angular-velocity deadband off %#x, orientation reset %#x)",
          (unsigned)tilt, (unsigned)deadband, (unsigned)reset);
   } else {
      state->motion_handle = -1;
      say("pad: motion sensors off");
   }
   return true;
}

uint32_t
pad_players(void)
{
   uint32_t players = 0;
   for (int player = 0; player < PAD_PLAYERS; player++) {
      const struct pad_player_state *state = pad_state(player);
      if (state != NULL && state->connected)
         players |= 1u << player;
   }
   return players;
}

bool
pad_player(int player, struct pad *pad)
{
   const struct pad_player_state *state = pad_state(player);
   if (state == NULL) {
      struct pad_player_state rest;
      pad_rest(&rest);
      pad_fill(&rest, pad);
      return false;
   }
   pad_fill(state, pad);
   return true;
}

int
pad_player_readings(int player, const struct pad_reading **readings)
{
   const struct pad_player_state *state = pad_state(player);
   *readings = state != NULL ? state->taken : NULL;
   return state != NULL ? state->taken_count : 0;
}

int
pad_readings(const struct pad_reading **readings)
{
   return pad_player_readings(0, readings);
}

void
pad_player_vibrate(int player, float large, float small)
{
   const struct pad_player_state *state = pad_state(player);
   if (state == NULL)
      return;
   const float l = large < 0.0f ? 0.0f : large > 1.0f ? 1.0f : large;
   const float s = small < 0.0f ? 0.0f : small > 1.0f ? 1.0f : small;
   const uint8_t motors[2] = {(uint8_t)(l * 255.0f), (uint8_t)(s * 255.0f)};
   (void)scePadSetVibration(state->handle, motors);
}

void
pad_vibrate(float large, float small)
{
   pad_player_vibrate(0, large, small);
}

void
pad_player_light_bar(int player, uint8_t r, uint8_t g, uint8_t b)
{
   const struct pad_player_state *state = pad_state(player);
   if (state == NULL)
      return;
   const uint8_t color[4] = {r, g, b, 0};
   (void)scePadSetLightBar(state->handle, color);
}

void
pad_light_bar_own(void)
{
   const struct pad_player_state *state = pad_state(0);
   if (state != NULL)
      (void)scePadResetLightBar(state->handle);
}

int
pad_trigger_effects(const void *effects)
{
   const struct pad_player_state *state = pad_state(0);
   return state == NULL ? -1 : scePadSetTriggerEffect(state->handle, effects);
}

int
pad_r2(void)
{
   const struct pad_player_state *state = pad_state(0);
   return state == NULL ? 0 : state->last.r2;
}

int
pad_opening(void)
{
   return pad_state(0) == NULL ? 0 : pad_openings;
}

int32_t
pad_user(void)
{
   const struct pad_player_state *state = pad_state(0);
   return state == NULL ? -1 : state->user;
}

void
pad_light_bar(uint8_t r, uint8_t g, uint8_t b)
{
   pad_player_light_bar(0, r, g, b);
}

/* --------------------------------------------------------------- the sound */

/* (Longshot Trinity v0.8.70) 512 frames, 10.7 ms: with 256 the next grain had to be there within 5.3 ms, from a thread at the
 * game's own priority, and a busy console was later than that now and then: a gap in the sound. HOS_PS5_AUDIO_GRAIN: 256 to
 * 2048, in steps of 256 (the sizes the port takes). v0.8.74: 256 unless set, as v0.8.66 */
static int audio_grain = 256;
#define AUDIO_ALREADY_INITIALISED ((int)0x8026000e)

/* sceAudioOutOpen's formats: 16-bit stereo, and 16-bit with eight channels (v2.0.1, as Longshot Oberon's @mtp-24 found it plays 5.1) */
#define AUDIO_S16_STEREO 1
#define AUDIO_S16_8CH 2

static int32_t audio_port = -1;
static pthread_t audio_thread;
static atomic_bool audio_running;
static audio_fill_fn audio_fill;
static void *audio_user;
static atomic_uint audio_late, audio_late_worst;

int scePthreadGetprio(pthread_t thread, int *priority) __attribute__((weak));
int scePthreadSetprio(pthread_t thread, int priority) __attribute__((weak));

/* (v0.8.70, as Longshot Oberon's PR1 does for its pacing thread) SetThreadPriority only lowers on the console, so the mixer
 * and the output ran at the game's threads' priority and waited behind them. Both sleep nearly all the time. A lower number
 * is a higher priority, 256 the highest a title may take. */
void
platform_raise_sound_thread(const char *name)
{
   const char *e = getenv("HOS_PS5_AUDIO_PRIO");
   const int steps = e && *e ? atoi(e) : 0;   /* (v0.8.74: left alone unless set, as v0.8.66; it was 64) */
   int was = 0;
   if (steps <= 0 || !scePthreadGetprio || !scePthreadSetprio || scePthreadGetprio(pthread_self(), &was) != 0)
      return;
   const int to = was - steps < 256 ? 256 : was - steps;
   const int r = scePthreadSetprio(pthread_self(), to);
   say("audio: the %s at priority %d (was %d)%s", name, r == 0 ? to : was, was, r == 0 ? "" : ": not raised");
}

unsigned
audio_late_take(unsigned *worst_us)
{
   *worst_us = atomic_exchange(&audio_late_worst, 0);
   return atomic_exchange(&audio_late, 0);
}

static void *
audio_main(void *unused)
{
   (void)unused;
   static int16_t grain[AUDIO_GRAIN_MAX * 8] __attribute__((aligned(64)));
   unsigned errors = 0;
   platform_raise_sound_thread("output");
   double taken = 0.0; /* (when the last grain was taken) */
   while (atomic_load(&audio_running)) {
      audio_fill(grain, audio_grain, audio_user);
      if (taken > 0.0) { /* (the console plays the grain before this one meanwhile: past its length, nothing was left) */
         const double us = (now_seconds() - taken) * 1e6;
         if (us > audio_grain * 1e6 / 48000.0) {
            atomic_fetch_add(&audio_late, 1);
            if (us > atomic_load(&audio_late_worst))
               atomic_store(&audio_late_worst, (unsigned)us);
         }
      }
      /* Blocks for one grain: this is what paces the thread. An output that
       * stops taking grains is said once, not left to stall the program. */
      if (sceAudioOutOutput(audio_port, grain) < 0) {
         if (errors++ == 0)
            say("audio: sceAudioOutOutput failed");
         sceKernelUsleep(5000);
      }
      taken = now_seconds();
   }
   (void)sceAudioOutOutput(audio_port, NULL); /* drain the grain still queued */
   return NULL;
}

bool
audio_start(audio_fill_fn fill, void *user, int channels)
{
   const uint32_t format = channels == 8 ? AUDIO_S16_8CH : AUDIO_S16_STEREO;
   if (audio_port >= 0 || fill == NULL)
      return false;
   const int init = sceAudioOutInit();
   if (init < 0 && init != AUDIO_ALREADY_INITIALISED) {
      say("audio: sceAudioOutInit 0x%08x", (unsigned)init);
      return false;
   }
   const char *want = getenv("HOS_PS5_AUDIO_GRAIN");
   audio_grain = want && *want ? atoi(want) / 256 * 256 : 256;
   if (audio_grain < 256)
      audio_grain = 256;
   if (audio_grain > AUDIO_GRAIN_MAX)
      audio_grain = AUDIO_GRAIN_MAX;
   /* The system user's main port: 48 kHz, 16-bit. */
   audio_port = sceAudioOutOpen(0xff, 0, 0, (uint32_t)audio_grain, 48000, format);
   if (audio_port < 0 && audio_grain != 256) { /* (the size every build before took) */
      say("audio: a grain of %d frames not taken (0x%08x): 256", audio_grain, (unsigned)audio_port);
      audio_grain = 256;
      audio_port = sceAudioOutOpen(0xff, 0, 0, (uint32_t)audio_grain, 48000, format);
   }
   if (audio_port < 0) {
      say("audio: sceAudioOutOpen 0x%08x (%d channels)", (unsigned)audio_port, channels);
      audio_port = -1;
      return false;
   }
   audio_fill = fill;
   audio_user = user;
   atomic_store(&audio_running, true);
   if (pthread_create(&audio_thread, NULL, audio_main, NULL) != 0) {
      say("audio: no thread");
      atomic_store(&audio_running, false);
      (void)sceAudioOutClose(audio_port);
      audio_port = -1;
      return false;
   }
   say("audio: 48 kHz %s on port %d, %d frames at a time (HOS_PS5_AUDIO_GRAIN)", channels == 8 ? "5.1 (eight channels)" : "stereo", (int)audio_port, audio_grain);
   return true;
}

void
audio_stop(void)
{
   if (audio_port < 0)
      return;
   atomic_store(&audio_running, false);
   pthread_join(audio_thread, NULL);
   (void)sceAudioOutClose(audio_port);
   audio_port = -1;
}

/* ---- (Longshot Trinity v1.5.0) player 0's voice coils: the game's HD rumble as sound (pad_haptics.h), through the console's
 * vibration port, one channel a grip. The port's type and the pad's other vibration mode are as PS5_RetroArch, PS5_Mariachii and
 * ProsperoEden (GPL-3.0) found them on the console; what is played is ours. While it plays, the pad is in the mode that has no motors.
 * A thread writes a grain at a time, which paces it, and sleeps while nothing vibrates ---- */
#define PAD_VIBRATION_HAPTICS 1
#define AUDIO_PORT_VIBRATION 10
#define AUDIO_FORMAT_S16_STEREO 1
#define AUDIO_FORMAT_F32_STEREO 4
#define HAPTICS_FAILURES 40       /* grains refused one after another: the motors again */
#define HAPTICS_QUIET_GRAINS 190  /* ~1 s of silence: the thread sleeps */

static struct {
   pthread_mutex_t lock;
   pthread_cond_t woken;
   pthread_t thread;
   PadHapticsSide side[2];
   int32_t port, handle;
   bool as_float, open, stop, failed, asleep, done;
   bool test;      /* (the menu's Test vibration: both bands at half) */
   float gain;
   unsigned grains, played, refused;
} haptics = {.lock = PTHREAD_MUTEX_INITIALIZER, .woken = PTHREAD_COND_INITIALIZER, .port = -1, .handle = -1, .gain = 1.0f};

void
haptics_push(int side, const float value[4])
{
   pthread_mutex_lock(&haptics.lock);
   const bool loud = value[0] > 0.0f || value[2] > 0.0f;
   if (haptics.open && (loud || !haptics.asleep)) { /* (silence is not kept for a thread that sleeps: it would go before what wakes it) */
      pad_haptics_push(&haptics.side[side & 1], value);
      if (haptics.asleep)
         pthread_cond_signal(&haptics.woken);
      haptics.asleep = false;
   }
   pthread_mutex_unlock(&haptics.lock);
}

void
haptics_tick(bool test, float gain)
{
   pthread_mutex_lock(&haptics.lock);
   haptics.gain = gain;
   if (test && !haptics.test)
      pthread_cond_signal(&haptics.woken);
   haptics.test = test;
   pthread_mutex_unlock(&haptics.lock);
}

static void *
haptics_main(void *unused)
{
   (void)unused;
   static int16_t grain[PAD_HAPTICS_GRAIN * 2] __attribute__((aligned(64)));
   static float grain_f[PAD_HAPTICS_GRAIN * 2] __attribute__((aligned(64)));
   float value[2][PAD_HAPTICS_QUEUE][4];
   int quiet = 0, refused = 0;
   bool said = false;
   pthread_mutex_lock(&haptics.lock);
   while (!haptics.stop) {
      int n[2];
      for (int i = 0; i < 2; i++) {
         n[i] = pad_haptics_take(&haptics.side[i], value[i]);
         if (haptics.test) {
            static const float buzz[4] = {0.5f, 160.0f, 0.5f, 320.0f};
            memcpy(value[i][0], buzz, sizeof buzz), n[i] = 1;
         }
      }
      const float gain = haptics.gain;
      const int32_t port = haptics.port;
      const bool as_float = haptics.as_float;
      pthread_mutex_unlock(&haptics.lock);
      int moved = 0;
      for (int i = 0; i < 2; i++)
         moved |= pad_haptics_render(&haptics.side[i], value[i], n[i], gain, PAD_HAPTICS_GRAIN, grain + i);
      if (as_float)
         for (int i = 0; i < PAD_HAPTICS_GRAIN * 2; i++)
            grain_f[i] = grain[i] / 32768.0f;
      const int r = sceAudioOutOutput(port, as_float ? (const void *)grain_f : (const void *)grain); /* (waits for the grain before) */
      if (moved && !said) {
         said = true;
         say("haptics: the first vibration played: left low %.2f at %.0f Hz, high %.2f at %.0f Hz, the port answered 0x%x", value[0][0][0], value[0][0][1],
             value[0][0][2], value[0][0][3], (unsigned)r);
      }
      if (r < 0)
         sceKernelUsleep(5000);
      refused = r < 0 ? refused + 1 : 0;
      quiet = moved ? 0 : quiet + 1;
      pthread_mutex_lock(&haptics.lock);
      haptics.grains++, haptics.played += moved, haptics.refused += r < 0;
      if (refused >= HAPTICS_FAILURES) {
         say("haptics: the port refused %d grains (0x%x): the motors again", refused, (unsigned)r);
         haptics.failed = true;
         break;
      }
      if (quiet >= HAPTICS_QUIET_GRAINS) {
         quiet = 0;
         bool loud = false; /* (a value that came while the last grain was written) */
         for (int i = 0; i < 2; i++)
            for (int k = 0; k < haptics.side[i].n; k++)
               loud |= haptics.side[i].value[k][0] > 0.0f || haptics.side[i].value[k][2] > 0.0f;
         if (!loud)
            haptics.side[0].n = haptics.side[1].n = 0;
         haptics.asleep = !loud;
         while (haptics.asleep && !haptics.stop && !haptics.test)
            pthread_cond_wait(&haptics.woken, &haptics.lock);
         haptics.asleep = false;
      }
   }
   haptics.done = true;
   pthread_mutex_unlock(&haptics.lock);
   return NULL;
}

bool
haptics_wanted(bool remote_too)
{
   /* HOS_PS5_HAPTICS=0: the motors, as before. 1: over Remote Play too. Unset: while Remote Play is connected (asked every 5 s) only with the menu's row
    * for it on (remote_too), where a game's vibration port (GTA VI's) reached no controller while the motors' vibration does */
   static int forced = -1, remote = -1, too = -1;
   static double next;
   if (forced < 0) {
      const char *e = getenv("HOS_PS5_HAPTICS");
      forced = e && *e ? (atoi(e) != 0 ? 1 : 0) : 2;
      if (forced != 2)
         say("haptics: %s (HOS_PS5_HAPTICS)", forced ? "on, over Remote Play too" : "off: the motors");
   }
   if (forced != 2)
      return forced;
   const double now = now_seconds();
   if (remote < 0 || now >= next) {
      int hos_ps5_remote_play_now(void);
      const int was = remote;
      remote = hos_ps5_remote_play_now();
      next = now + 5.0;
      if (remote != was)
         too = -1;
   }
   if (too != remote_too) { /* (at first, when Remote Play comes or goes, and when the menu's row changes) */
      too = remote_too;
      say("haptics: %s", !remote      ? "the game's HD rumble goes to the DualSense's voice coils (HOS_PS5_HAPTICS=0: plain vibration)"
                         : remote_too ? "Remote Play is connected: the voice coils there too (the menu's HD rumble over Remote Play)"
                                      : "Remote Play is connected: plain vibration (the menu's HD rumble over Remote Play: the voice coils there too)");
   }
   return !remote || remote_too;
}

bool
haptics_alive(void)
{
   const struct pad_player_state *state = pad_state(0);
   pthread_mutex_lock(&haptics.lock);
   const bool alive = haptics.open && !haptics.failed && !haptics.stop && state && state->handle == haptics.handle;
   pthread_mutex_unlock(&haptics.lock);
   return alive;
}

void
haptics_close(void)
{
   pthread_mutex_lock(&haptics.lock);
   const bool was = haptics.open;
   haptics.stop = true;
   pthread_cond_signal(&haptics.woken);
   pthread_mutex_unlock(&haptics.lock);
   if (!was)
      return;
   bool done = false;
   for (int i = 0; i < 100 && !done; i++) { /* (a grain is 5 ms; the pads' poll and the title's end must not wait for a port that never answers) */
      pthread_mutex_lock(&haptics.lock);
      done = haptics.done;
      pthread_mutex_unlock(&haptics.lock);
      if (!done)
         sceKernelUsleep(2000);
   }
   const struct pad_player_state *state = pad_state(0);
   if (!done) {
      say("haptics: the port did not take its last grain: left open, the motors from now on");
      if (state && state->handle == haptics.handle)
         (void)scePadSetVibrationMode(state->handle, PAD_VIBRATION_COMPATIBLE);
      return; /* (still open: haptics_open refuses, haptics_alive says no) */
   }
   pthread_join(haptics.thread, NULL);
   (void)sceAudioOutClose(haptics.port);
   int mode = -1;
   if (state && state->handle == haptics.handle)
      mode = scePadSetVibrationMode(state->handle, PAD_VIBRATION_COMPATIBLE);
   say("haptics: closed: %u grains, %u with vibration, %u refused; the motors' mode answered 0x%x", haptics.grains, haptics.played, haptics.refused, (unsigned)mode);
   pthread_mutex_lock(&haptics.lock);
   haptics.open = false, haptics.port = haptics.handle = -1;
   pthread_mutex_unlock(&haptics.lock);
}

bool
haptics_open(void)
{
   const struct pad_player_state *state = pad_state(0);
   if (state == NULL || haptics.open)
      return false;
   static int tries;
   const bool tell = tries++ < 3;
   const int init = sceAudioOutInit();
   if (init < 0 && init != AUDIO_ALREADY_INITIALISED) {
      if (tell)
         say("haptics: sceAudioOutInit 0x%08x", (unsigned)init);
      return false;
   }
   bool as_float = false;
   int32_t port = sceAudioOutOpen(state->user, AUDIO_PORT_VIBRATION, 0, PAD_HAPTICS_GRAIN, PAD_HAPTICS_RATE, AUDIO_FORMAT_S16_STEREO);
   if (port < 0) {
      if (tell)
         say("haptics: the vibration port is not taken as 16-bit (0x%08x): as float", (unsigned)port);
      as_float = true;
      port = sceAudioOutOpen(state->user, AUDIO_PORT_VIBRATION, 0, PAD_HAPTICS_GRAIN, PAD_HAPTICS_RATE, AUDIO_FORMAT_F32_STEREO);
   }
   if (port < 0) {
      if (tell)
         say("haptics: no vibration port for user %d (0x%08x): the motors", (int)state->user, (unsigned)port);
      return false;
   }
   const int mode = scePadSetVibrationMode(state->handle, PAD_VIBRATION_HAPTICS);
   if (mode != 0) {
      if (tell)
         say("haptics: the pad's haptics mode answered 0x%08x: the motors", (unsigned)mode);
      (void)sceAudioOutClose(port);
      (void)scePadSetVibrationMode(state->handle, PAD_VIBRATION_COMPATIBLE);
      return false;
   }
   pthread_mutex_lock(&haptics.lock);
   memset(haptics.side, 0, sizeof haptics.side);
   haptics.port = port, haptics.handle = state->handle, haptics.as_float = as_float;
   haptics.stop = haptics.failed = haptics.test = haptics.asleep = haptics.done = false;
   haptics.grains = haptics.played = haptics.refused = 0;
   haptics.open = pthread_create(&haptics.thread, NULL, haptics_main, NULL) == 0;
   const bool open = haptics.open;
   pthread_mutex_unlock(&haptics.lock);
   if (!open) {
      say("haptics: no thread: the motors");
      (void)sceAudioOutClose(port);
      (void)scePadSetVibrationMode(state->handle, PAD_VIBRATION_COMPATIBLE);
      return false;
   }
   say("haptics: the vibration port %d for user %d, 48 kHz %s, %d frames at a time", (int)port, (int)state->user, as_float ? "float" : "16-bit", PAD_HAPTICS_GRAIN);
   return true;
}
