<p align="center"><img src="ps5/sce_sys/icon0.png" width="220" alt="Longshot Trinity: a red three-cornered knot"></p>

# Longshot Trinity

A native PlayStation 5 build of [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot), the static recompilation of
*The Legend of Zelda: Ocarina of Time* for Switch 2, tuned for the PS5 Pro. The version is in [`VERSION`](VERSION).

**No game files are included, and none can be asked for here.** You need your own dump of the game (`.nup`, title ID
`0400486024DEC000`, update v131072). This is an unofficial fan project, not affiliated with or endorsed by Nintendo or Sony.

## What Trinity adds

Trinity is the PS5 Pro's codename, and the Pro is what this build is made for. It starts from PS5 Longshot Plus v0.3.6-plus and
adds:

- **Textures:** up to 4096 at 4K output on a Pro (Plus's Pro profile has 1024), with the memory handling to carry them
- **HDR10** at the console's own video output, on the TV and over Remote Play
- **Speed:** 60 fps, or within a frame of it, at 1440p: a core of its own for the render thread and a second one that prepares its
  draws, a half of the processor's cache for them alone, a renderer built from recorded play, and PC Longshot's later CPU work
- **Memory:** unused game memory given back while playing, an area's textures let go as it is left, and textures let go before
  the console runs short
- **Frame rate:** caps from 31 to 59, such as 40 for frame generation at 3x on a 120 Hz TV
- **Remote Play:** settings of its own, `longshot_env_remote.txt`, used when a session is connected
- **Tools:** invincible, infinite magic, items and rupees in the Debug tab
- **Shaders prepared on a PC or Mac** instead of at the console's first start ([`ps5/prep`](ps5/prep/README.md))
- **A start screen of its own:** the title's red knot from launch to game, with the shaders' progress under it
- **Fixes:** many of PC Longshot's later ones, with their authors kept in the history and [named below](#credits)

The ocarina can be played by voice through the DualSense's microphone, with the game's own microphone option on. `HOS_PS5_MIC=0` in `longshot_env.txt` keeps the
microphone closed.

Frame generation (MihawkGen, or Lossless Scaling with [your own `Lossless.dll`](#lossless-scaling-frame-generation)) is Plus's, kept. FSR 4 Lite is optional
([`docs/PS5_FSR4.md`](docs/PS5_FSR4.md)).

It is played and tested on a PS5 Pro. The base PS5 has not been tested with Trinity's changes.

## Building

1. Get the **Longshot Trinity Builder** for Windows, Mac or Linux from the
   [releases](https://github.com/Aznracer/Longshot-Trinity/releases), or build it yourself ([`ps5/builder`](ps5/builder/README.md)).
2. Choose your own `.nup`, a folder and your console, and build. It takes 40 to 70 minutes and 12 GB of disk.
3. Copy the folder it makes to `/data/homebrew/PPSA99198` on the console, or send it from the builder over FTP.
4. Copy your `.nup` to `/data/longshottrinity/oot.nup`, all 25 GB of it: the game reads its files from there. Without it, it stays at
   "Starting the game" (from v0.8.97 on, a message says so).

   One copy may serve Longshot Oberon too (from v1.0.3 on): Trinity also finds it in Oberon's folder, in its own (`/data/homebrew/PPSA99198`) and in
   `/data/lichii/roms/oot`, by any name. When it can't start with it, it says on the screen what is wrong with the file.

   Or keep it on an **M.2 drive** in the PS5's slot or a **USB drive** (from v1.0.1 on), and the console's own storage needs no room for it. A USB drive is exFAT;
   the M.2 drive is `/mnt/ext1` over FTP. The file has any name, in no folder or up to two folders deep. With one on both, the M.2 drive's is read (from v1.0.4 on). A copy inside the PS5 is used first, so there must be none. Leave the drive in while you play: the game loads from it all the time, so an SSD
   is better than a stick. What starts the game has to show it the drive, as ShadowMountPlus 1.7 beta 4 and later does.

The console prepares the game's shaders at the first start, about an hour. The builder can do it on your computer instead
(**Prepare shaders on this computer**, PS5 Pro only; [what each system needs](ps5/prep/README.md)). Shaders made on a Mac with Apple
Silicon and on Windows (in WSL, tested by a player) are confirmed: the PS5 Pro goes straight into the game. Linux is not confirmed yet.

**Settings:** a PS5 Pro starts with what Trinity is played and measured with: 4K output from a 1440p picture, textures up
to 4096, at most 60 fps, and the game's own upscaler. **Frame generation and HDR are off at first**, so what you see are the game's
real frames: turn both on in the game's menu, on the Graphics tab. **Quality preset**, at the top of that tab, has settings for a base PS5, a 1080p
display and a sharper 4K picture, and goes back to these. What the menu has no row for are lines in `longshot_env.txt` in the title folder, to try other values
([what they are](ps5/settings/README.md)).

### Bringing your save

From an emulator, a PC version of Longshot or Hookshot, another Longshot on the PS5, or a dump of your own console's save (v0.8.88
on):

- **With the builder:** press **Import a save**, and choose one it found on your computer, a folder or a `.zip`. Then start the game.
- **By hand:** copy the save's folder into `/data/longshottrinity/import-save/` on the console, over FTP in binary mode. Any folder
  above it does too, such as the emulator's. Then start the game.

Close the game before you copy. At its next start it checks the save, puts it in and says so on the screen. It replaces the slots
you had: your old save is kept whole in `user/save-backup/`. To go back, put that folder in `import-save` the same way.

### Lossless Scaling frame generation

Optional, and it needs your own copy of [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/): its
`Lossless.dll` is not included here and must not be shared.

1. Find `Lossless.dll` on your PC: in Steam, right-click Lossless Scaling > Manage > Browse local files.
2. On the console, make a folder named `lossless` and copy the file into it:
   `/data/longshottrinity/lossless/Lossless.dll`
3. In the game's menu, set **Frame generation by** to **Lossless Scaling**. No rebuild is needed.

It stays there through updates. `/data/homebrew/PPSA99198/lossless/` works too, but goes when you replace the title folder.
Without the file, MihawkGen makes the frames.

**Never share the folder the builder makes:** it is made from your game.

**Updating:** each [release](https://github.com/Aznracer/Longshot-Trinity/releases) says what to replace: usually only `eboot.bin` in
`/data/homebrew/PPSA99198/`, and the shaders (`cache/` and `radv-shader-cache/`, same place) when they changed.

**Back up `user/` in the title folder before you update:** it holds your saves. The builder's **Back up my saves** copies them.

More: [the PS5 port](docs/PS5.md), [the port's working notes](ps5/README.md), and
[Longshot Plus's own page](docs/plus/README.md) ([Español](docs/plus/README_ES.md)).

## Versions and performance

Frame rates are from a PS5 Pro: the game's own frames, without the ones frame generation adds. The cap was 60, with textures up to
4096 and HDR on. The game's output is 1440p in both setups, unless a row says 1080p: on the TV it is shown on a 4K display, over
Remote Play on a 1080p one.

| Version | Hyrule Field | Elsewhere | Played on |
| --- | --- | --- | --- |
| v1.5.0 | 59.6 fps on average | 59.8 fps on average over all places, at 55 or more for 98% of the time, and 60.0 in the heaviest views: 60.0 in the Sacred Grove and Kokiri Forest, 59.9 in the Graveyard, 59.2 in Kakariko, with 40 for two seconds as a warp song played there, as in the versions before. 0.6 GB of memory free at the tightest, where v1.0.5 had 0.3, and the freeze on arriving somewhere about a tenth shorter. The opening movie leaves out 17 of its 5,947 pictures, where it left out 154 to 256. With frame generation filling to 120 | TV: 4K output from 1440p |
| v1.0.5 (a test, not released) | 59.7 fps on average | 59.8 fps on average over all places, at 55 or more for 98% of the time: 60.0 in the Sacred Grove, 59.9 in Kokiri Forest, 59.8 in the Graveyard, 59.6 in Kakariko, with 49 for two seconds as a warp song ended there. A sixth fewer late frames than v1.0.4. 0.3 GB of memory free at the tightest, for a moment on arriving in Kokiri Forest. v1.5.0 is after both. With frame generation filling to 120 | TV: 4K output from 1440p |
| v1.0.4 (a test, not released) | 59.7 fps on average | 59.7 fps on average over all places, at 55 or more for 98% of the time. 0.7 GB of memory free at the tightest, where v1.0.2 had 0.3. In Kakariko it fell to 46 for some seconds as the ocarina was taken out, which v1.0.5 is after | TV: 4K output from 1440p |
| v1.0.3 | 59.6 fps on average, without the frame that came late each second | 59.8 fps on average over all places, at 55 or more for 98% of the time: 59.9 in the Sacred Grove and Kokiri Forest, 59.8 in Kakariko, 59.5 in the Graveyard. The last Remote Play run over these places, a test build before v1.0.0, had 58.3. 0.8 GB of memory free at the tightest, where that one had 0.6. With frame generation filling to 120 | Remote Play: 1440p output, 1080p display; its test build |
| v1.0.2 (a test, not released) | 59.7 fps on average, the frame late each second gone | 59.8 fps on average over all places, at 55 or more for 98% of the time; a quarter fewer late frames than v1.0.1. 0.3 GB of memory free at the tightest, for a moment in a warp, which v1.0.3 is after | TV: 1440p output, 4K display; the game's file on a USB SSD |
| v1.0.1 | 59.7 fps on average; one frame a little late nearly every second, which the next version is after | 59.8 fps on average over all places, at 55 or more for 98% of the time: 59.9 in the Sacred Grove and Kokiri Forest, 59.8 in Kakariko, 59.5 in the Graveyard. With frame generation filling to 120 | TV: 1440p output, 4K display; the game's file on a USB SSD; its test build |
| v1.0.0 | 59.7 fps on average, a full 60 riding Epona; a short hiccup now and then when the camera turns all the way round | 59.8 fps on average over all places, at 55 or more for 98% of the time, and a full 60 in the busiest views: 59.9 in the Sacred Grove and Kokiri Forest, 59.6 in the Graveyard, 59.7 in Kakariko. v0.8.98 had 54 on average and 50 in the busiest scenes. With frame generation filling to 120 | TV: 1440p output, 4K display |
| v0.8.98 | | 46 to 60 fps, 54 on average, over Lake Hylia, Hyrule Field, the Sacred Grove, the Graveyard and Kakariko | Remote Play: 1440p output, 1080p display |
| v0.8.95 at 1080p | | 48 to 60 fps, 55 on average, over 8 places, Hyrule Field among them | 1080p output |
| v0.8.95 | 42 to 59 fps, 50 on average, riding by day, at dusk and by night | | TV: 1440p output, 4K display |
| v0.8.92 | not measured | not measured | |
| v0.8.91 | 47 to 59 fps, 53 on average | 47 to 60 fps, 55 on average, in Lake Hylia, the Sacred Grove and the Graveyard | Remote Play: 1440p output, 1080p display |
| v0.8.90 | 43 to 60 fps, 50 on average: 47 standing still, 54 riding | | Remote Play: 1440p output, 1080p display |
| v0.8.89 | 45 to 57 fps, 50 on average | | TV: 1440p output, 4K display |
| v0.8.88 | 42 to 54 fps | 55 on average over 28 minutes and 14 places; 41 at the lowest | TV: 1440p output, 4K display |
| v0.8.87 | 44 to 48 fps | | Remote Play: 1440p output, 1080p display |
| v0.8.86 | 46 to 49 fps | | TV: 1440p output, 4K display |

What each version brought ([all releases](https://github.com/Aznracer/Longshot-Trinity/releases)):

- **v1.5.0:** HD rumble, a menu that is the PS5's own, and shorter freezes on arriving. It is all of v1.0.4 and v1.0.5 too, which were not released.
  **HD rumble:** the DualSense's voice coils play the game's own HD rumble, each hand's own, where it was plain vibration (over Remote Play it still is).
  **The menu:** what you change in it stays. `longshot_env.txt` went over it at every start, so a new output resolution or sharpness was gone the next time. The game has its settings
  itself now, and every line of that file is there only to try others. The **Quality presets** are for the PS5, with one that goes back to what Trinity comes with; rows for a PC's windows,
  mouse and graphics cards are gone. **Restart** starts the game again, or says that your settings are saved where the console only closes it. And the menu is Trinity's, black and red
  (**Menu theme** has the others).
  **Warps:** the ground's, the grass's and Link's textures stay in memory from place to place. Each arrival loaded them again in its first frame, up to 300 MB, which was the largest part of
  its freeze. The place behind goes as soon as the screen is black, so the next one finds its room. What still
  slows a warp song in Kakariko is not found yet.
  **Fixes:** a crash on the way into the Lost Woods as an adult, and one that could end the game at any time as it handed its drawing over (both from PC Longshot, by llun). The sky and the
  clouds no longer drop out of the fog for a frame where the game moves its depth picture (after Longshot Oberon, by rimidalv333). Ocarina notes moved to other buttons play with the frogs of
  Zora's River and at the red-hatted scarecrow (from PC Longshot, by llun).
  **From players' reports:** the opening movie and the title's ride decode ahead on a thread of their own, and hardly leave out a picture now ([#6](https://github.com/Aznracer/Longshot-Trinity/issues/6);
  after Longshot Oberon, by rimidalv333). With HDR Expanded, a smooth sky has no bands around the sun any more ([#3](https://github.com/Aznracer/Longshot-Trinity/issues/3)). The menu has
  all its letters in Simplified and Traditional Chinese, Japanese and Korean ([#2](https://github.com/Aznracer/Longshot-Trinity/issues/2)). A preset sets the Upscaler too. **Dynamic resolution** follows
  the load now, where the game's own kept one size ([#5](https://github.com/Aznracer/Longshot-Trinity/issues/5)): from 100% at each start, a step down under 57 fps, and only where the graphics chip is what holds it
  back (after JorgeHSantana), and up again where the larger size would still fit (after Longshot Oberon, by rimidalv333). The preset for a base PS5 has it on. An error that ends the game has its reason in klog.
  **Building:** a builder used again for a new version makes only what changed
- **v1.0.5:** a test: smoother arrivals, and the ocarina. Taking it out in Kakariko, or in Kokiri Forest from the map, the game takes 530 MB of memory in about two seconds, and got it in
  8,500 pieces of 64 KB, each an interruption for every thread: it gets up to 1 MB at a time now. What the game draws into was made anew some 23,000 times in 12 minutes, because Trinity took itself to be out of memory by a number of its own with
  2 GB of the console's free: it goes by the console's free memory now, uses them again, and moves its textures about less. A warp prepares textures ahead with less free too, and
  leaves out the ones it prepared twice for nothing (3 in 10 were)
- **v1.0.4:** a test: fewer textures loaded twice. In play, what no one looks at stays up to 30 seconds while 1.5 to 2 GB is free, where it went after 10; while memory is taken fast it is 10 as
  before. FSR 4 and MihawkGen no longer give up a frame whenever some texture is let go (from PC Longshot, by Jer9). Compute work the game asks for while its drawing is off runs, as on the
  Switch 2 (from PC Longshot, by Jer9). And with HDR on the menu has a brightness of its own (after PC Longshot's, by Jer9).
  The game's file on an M.2 drive is read before one on a USB drive
- **v1.0.3:** smoother riding, and more memory left free. The game tidies up its 2.4 GB of textures about once a second, and each time one frame came late, all through Hyrule Field: in
  play it does so every five seconds now, and four times a second on loading screens, where no one sees it. A quick turn or an arrival takes up to 1.4 GB in a second: what no one has
  looked at goes earlier then, so that new textures need not be made small and blurry for a moment, and a warp prepares textures ahead only with 1.75 GB free. The game's file is found
  in Longshot Oberon's folder and in Trinity's own too, and when the game can't start with it, the screen says why: not there, not readable, not whole, or not a `.nup`
- **v1.0.2:** a test, never released: the first half of v1.0.3, the textures tidied up every five seconds
- **v1.0.1:** the game's file can stay on a USB drive, so the PS5 needs no 25 GB for it. Played from a USB SSD on a PS5 Pro, warps took at most half a second longer than from the
  inside. A file with a name of its own is found inside the PS5 too, where only the fixed names were. The game's own sound filter is there, which it uses in the Water Temple and
  here and there in Hyrule Field (from PC Longshot, by llun; after Eden). And there is less to load again: a place that was visited before gets some of its textures during
  the black screen of the warp, and what is out of sight stays longer while more than 2 GB is free
- **v1.0.0:** a steady 60, near enough, where v0.8.98 had 54. Most of what is on the screen takes a short way to the graphics chip, and a second processor core prepares it ahead. The
  threads that draw have one half of the processor's cache to themselves, and each frame begins 4 to 5 ms earlier. What is hidden behind walls and trees is no longer drawn, as on the Switch 2.
  The game's own upscaler takes half the time, and the picture goes to an HDR screen in one step. New places come in sharper and with a shorter freeze. And the start is the title's own
  picture now, with the shaders' progress under it. A new build starts with the settings these numbers come from, frame
  generation and HDR off until you turn them on. It was tried out as v0.8.99 to v1.6.0 (below)
- **v0.8.98:** as much memory left free at each warp as before v0.8.96: old pictures the game has left are let go in seconds again
- **v0.8.97:** a new place is sharp sooner after a warp: the textures of the place behind go as its loading starts, not seconds after;
  a message on the screen when the game file is missing on the PS5 or was not copied whole
- **v0.8.96:** less work for the processor core that holds the busy scenes back, 1 to 2 fps more in them. It also
  kept old textures and pictures longer, which left warps short of memory: taken back in v0.8.97 and v0.8.98
- **v0.8.95:** no more short black flickers on far rocks when Epona dashes, and none on grass and foliage: what the game changes while
  the graphics chip still draws with it is copied first, with the graphics chip's own changes kept
- **v0.8.94:** the graphics chip starts on the next frame while it finishes the end of the one before, without v0.8.93's copies of the
  scene's data: the grass held still, the far rocks flickered again; Link's right eye stays in place with an upscaler on (from PC Longshot)
- **v0.8.93:** the first try at that, after Longshot Oberon: grass and foliage shimmered in it; the game no longer waits for the
  graphics chip when it writes a texture (from PC Longshot)
- **v0.8.92:** a small depth picture the game reads is filled before its first read, one cause of the black flickers on far rocks
- **v0.8.91:** memory that sat unused inside the game's heap goes back to the console, about 530 MB
- **v0.8.90:** fewer short black flickers on far rocks: a depth picture the game reads is kept up to date again; a little less
  memory held by render targets; a memory lookup fix from Grapnel Shot Next
- **v0.8.89:** grass, foliage and the game's visibility checks no longer make the graphics chip finish everything else first; a
  wait after compute work alone is shorter
- **v0.8.88:** saves imported from a folder or the builder, and backed up by it; two fixes from PC Longshot
- **v0.8.87:** a frame's wait for the graphics chip ends sooner
- **v0.8.86:** game memory no longer in use is given back sooner; the graphics driver's work handed over by one thread
- **v0.8.85:** shader code packed into less memory; no closing over one image that did not fit; the log and the shader cache no
  longer hold the game up
- **v0.8.84:** infinite rupees fixed; the builder can prepare the shaders on a PC or Mac. The first release

<details><summary><b>The test builds on the way, never released</b>: v0.8.99 to v1.6.0 led to v1.0.0, whatever their numbers say. The v1.5.0 in here is not the one above</summary>

| Version | Hyrule Field | Elsewhere | Played on |
| --- | --- | --- | --- |
| v1.6.0 (a test, not released) | 59.7 fps on average, a full 60 riding Epona | 59.8 fps on average over all places, at 55 or more for 99% of the time; 60.0 in the twelve heaviest views, the busiest thread 13.5 ms a frame there where v1.5.0 had 15.0 | TV: 1440p output, 4K display |
| v1.5.0 (a test, not released) | 59.5 fps on average, a full 60 riding Epona; 56 to 58 for moments when the camera turns all the way round | 59.7 fps on average over all places, at 55 or more for 98% of the time: a full 60 in the Sacred Grove and Kokiri Forest, 59.6 in the Graveyard and Kakariko. 59.8 in the twelve heaviest views | TV: 1440p output, 4K display |
| v1.4.9 (a test, not released) | | not measured: v1.5.0 has all of it | |
| v1.4.8 (a test, not released) | 59 fps on average, 52 to 57 riding Epona where the most is in view | 59.4 fps on average over all places, at 55 or more for 97% of the time: 60 in the Sacred Grove and Kokiri Forest, 59 in the Graveyard and Kakariko. A full 60 in Kokiri Forest's heaviest view | TV: 1440p output, 4K display |
| v1.4.7 (a test, not released) | | stopped with an error on arriving at Lake Hylia: fixed in v1.4.8 | |
| v1.4.6 (a test, not released) | | not measured yet | |
| v1.4.5 (a test, not released) | 59 fps on average | 58.3 fps on average over all places, at 55 or more for 83% of the time: 60 in the Sacred Grove, 59 in the Graveyard and Kakariko, 56.5 in Kokiri Forest and 53.3 where the most is in view there (v1.4.6 has why) | Remote Play: 1440p output, 1080p display |
| v1.4.4 (a test, not released) | 58 to 59 fps on average | 58.1 fps on average over all places, at 55 or more for 85% of the time (76% in v1.4.2); 55.3 where the most is in view (53.4) | Remote Play: 1440p output, 1080p display |
| v1.4.3 (a test, not released) | | not measured yet | |
| v1.4.2 (a test, not released) | 58 fps on average, 51 to 60 | 57.5 fps on average over all places, 53 to 54 at the Kokiri entrance, the heaviest view (49 to 51 in v1.3.3) | Remote Play: 1440p output, 1080p display |
| v1.4.1 (a test, not released) | | never ran: it did not build | |
| v1.4.0 (a test, not released) | | never ran: it did not build | |
| v1.3.3 (a test, not released) | 58 fps on average, 50 to 55 where the most is in view | 57 fps on average, at 55 or more for 80% of the time, over the same places as v1.3.1; 49 to 51 at the entrance of Kokiri Forest | Remote Play: 1440p output, 1080p display |
| v1.3.2 (a test, not released) | | not measured | |
| v1.3.1 (a test, not released) | 51 to 55 fps on average | 38 to 60 fps, 53 on average, 4 less than v1.0.0 (v1.3.3 has why), over the Sacred Grove, the Graveyard, Kakariko, Hyrule Field and Kokiri Forest | Remote Play: 1440p output, 1080p display |
| v1.3.0 (a test, not released) | | not measured yet | |
| v1.2.0 (a test, not released) | | not measured yet | |
| v1.1.0 (a test, not released) | | not measured yet | |
| v0.9.2 (a test, not released) | | 49 to 60 fps, 57.5 on average, half of the time a full 60; 55 in the busiest scenes, 5 more than v0.8.98. Over Lake Hylia, Hyrule Field, the Sacred Grove, the Graveyard, Kakariko and Kokiri Forest | Remote Play: 1440p output, 1080p display |
| v0.9.1 (a test, not released) | | 55 fps on average, half of the time 58 or more, over Lake Hylia, Hyrule Field, the Sacred Grove, the Graveyard and Kakariko: as v0.9.0 | Remote Play: 1440p output, 1080p display |
| v0.9.0 (a test, not released) | | 56 fps on average, half of the time 58 or more; 51 to 52 in the busiest scenes, 2 more than v0.8.99 | Remote Play: 1440p output, 1080p display |
| v0.8.99 (a test, not released) | | 44 to 60 fps, 53 on average, over Lake Hylia, Hyrule Field, the Sacred Grove, the Graveyard and Kakariko, in busier scenes than v0.8.98's run; half a frame per second more at the same load | Remote Play: 1440p output, 1080p display |
| v0.8.97 (a test, not released) | | 45 to 60 fps, 54 on average, over Lake Hylia, Hyrule Field, the Sacred Grove, the Graveyard and Kakariko | Remote Play: 1440p output, 1080p display |
| v0.8.96 (a test, not released) | 47 to 56 fps, 52 on average | 45 to 60 fps, 54 on average, in Lake Hylia, the Sacred Grove, the Graveyard and Kakariko | TV: 1440p output, 4K display |
| v0.8.94 (a test, not released) | 43 to 55 fps, 50 on average | not measured | TV: 1440p output, 4K display |
| v0.8.93 (a test, not released) | 41 to 55 fps, 47 on average, mostly at dusk and by night | 41 to 60 fps, 52 on average | TV: 1440p output, 4K display |

- **v1.6.0:** a test, the last one planned before the release: the drawing threads get one half of the processor's cache to themselves while you play, and the game's threads the other. v1.5.0
  tried three ways in turn, and this one took a tenth off the busiest thread's time in heavy views; while the game loads, it has every core as before. The test no longer times its passes
  while you play: that was the drop in Kakariko in v1.5.0. And one command records a new play profile and builds with it. v1.5.0's own changes, measured: the game's upscaler takes 1.8 ms
  of the graphics chip's time where it took 3.2, and each picture's way to the screen 0.7 where it took 0.9.
- **v1.5.0:** a test: the picture goes to an HDR screen in one step instead of three. It was scaled and sharpened, then made HDR, then copied to the screen, each over the whole 4K picture, and
  with frame generation twice for every frame of the game. One step does all of it, which leaves the graphics chip more room where the most is in view, and frees 66 MB. The picture is the
  same but for the darkest tones, which are smoother: in between, it was kept in 8 bits. The test times both ways, compares two pictures made both ways, and says for the first time what
  frame generation costs the graphics chip.
- **v1.4.9:** a test: less work for the graphics chip and the busiest processor thread, where riding Epona through Hyrule Field still falls under 60. The game's own upscaler, 3 ms of
  every frame, does its sums two at a time, which a PS5's graphics chip can and its shaders did not. The sums stay right to the format's own rounding, and the test compares four
  pictures made both ways. The upscaler and its picture size are the same as before. A thing drawn before is found again by a number for its state, not by comparing the whole of it. The test tries
  which processor cores the drawing threads are best on. And it measures its passes once, for 20 seconds, not in each new place: that was the drop to 56 fps on arriving in Kokiri Forest.
- **v1.4.8:** the stop at Lake Hylia is fixed. Many draws are made from what the same thing's last draw left, and one that then went the long way for a check kept another program's
  list of where each entry lies. The draw after it wrote its data in the wrong places, and the driver read a buffer as a picture. The fault was possible since v1.1.0, and likely since
  v1.4.6; v0.8.98 does not have it. And where the game does stop with an error, it now closes itself: v1.4.7 ran into the same error again and again, and the console hung as the
  game was closed. Shadow maps that hold nothing but what others left are cleared, not unpacked, up to 17 ms of a frame each.
- **v1.4.7:** a test that measures itself. Where the most is in view it times what the graphics chip does, pass by pass, looks where the busiest processor thread's time goes,
  and checks how fast the processor really runs, each for some seconds. So one ordinary run answers what took a second one with a setting before. When a frame stands still, the
  log says what the game waited for. And the memory a new area streams into is made ready while it loads, not in the frame that first draws it: that had cost 21 frames of
  fourteen minutes 2 to 14 ms each. Shaders can be prepared on a computer again: v1.4.5's and v1.4.6's tool did not build.
- **v1.4.6:** a test: what made Kokiri Forest slower in v1.4.5. A check compares the short way of drawing with the long one now and then. Three differences in a whole session,
  among 40,000 comparisons that were equal, put a third of the forest back on the long way. Most likely the game had written between the check's two looks, so it now looks a third
  time, and what still differs sets one shader aside instead of a whole kind. More takes the short way as well: the first thing of each drawing pass, and what differed only in
  settings left over from another pass. The graphics chip no longer waits between pieces of one kind of work (grass, particles) where the game does not ask for it. And
  shaders with many kept versions are read ahead, so that a song or a new area waits less for them.
- **v1.4.5:** a test, for a steady 60. With frame generation on Auto the picture could fall up to three frames behind the game and stay there, which also held the game to
  53 fps; it now catches up at once, about 40 ms less delay. Things that lights shine on, half of what was still drawn the slow way in Kokiri Forest, are drawn the short way
  too. The graphics chip keeps its big cache between shaders that do not need it emptied, and gets the next work before it runs dry, both after Longshot Oberon. And the start
  tries eight ways to deal the picture out to a Pro's graphics chip, whose pixel work runs at half the speed of its other work. All 60 compute units take part, and none of the
  eight made it faster.
- **v1.4.4:** a test: the busiest thread waits less for memory. What a draw was made of last time is looked up in a small list that stays in the processor's cache, and the
  second thread now fetches it before the draw needs it: at the entrance of Kokiri Forest a tenth of that thread's time went into those waits. The game also times the graphics
  chip once at its start, and the log says how many of its compute units took part.
- **v1.4.3:** a test: new areas come in at full texture quality more often. A 288 MB shadow image of the area you left stayed for ten seconds after a warp to Hyrule Field, and
  the new area's textures were made small to save memory. It now goes as soon as you are on the new map. And a short dip in free memory clears what nothing uses, where it made
  textures small before.
- **v1.4.2:** a test: the first that builds with what v1.4.0 and v1.4.1 brought. And fewer single slow frames: the game's memory was opened to the graphics chip again and
  again, some 3,500 times in 13 minutes of play, up to 67 ms of one frame as a menu closed, though it is open from the start. That is no longer done. The clean-up
  of unused memory every ten seconds steps aside for a frame that waits, and a shadow map read before it is drawn costs less
- **v1.4.1:** a test: what is worked out for an object is kept for the next drawing pass and the next frame. A busy view prepared 1,000 to 1,400 objects a frame from nothing;
  most of them can now take the short way the others take. Characters take it again too: since v1.3.1 none of theirs did
- **v1.4.0:** a test: a second processor thread runs a few hundred objects ahead of the one that prepares each frame. It finds the shaders each object needs and
  brings what will be read closer. Its answers are compared with the first thread's own before they are used, and it switches itself off should they ever differ
  (after PC Longshot's draw-ahead thread by Veix and HumanBean)
- **v1.3.3:** a test: v1.3.0's gain, which cost more than it brought. Whether a thing is hidden was asked of the graphics chip again for each thing, up to 1,400 times a
  frame, each time with a stop in the drawing (1,489 drawing passes a frame for 291). It is now read where it was counted, and what is hidden is not prepared either.
  A check that switched off part of v1.1.0's gain by mistake no longer does
- **v1.3.2:** a test: the thread that prepares each frame, the one with the least time to spare, no longer wakes the thread that sends its work to the
  graphics chip for every small piece, but once enough is waiting. The test line for processor use no longer stops the game to count its memory
- **v1.3.1:** a test: Link no longer flashes white when he goes into water, nor the screen when an effect is first drawn: neither is left out
  of a frame while its shaders are fetched (after Longshot Oberon)
- **v1.3.0:** a test: what is hidden behind walls and trees is no longer drawn, as on the Switch 2: the game asks the graphics chip what can be
  seen, and gets its answer now. The picture stays the same. On a PC it saved 8% of Kokiri Forest's objects and 16% of the market's (measured by
  PC Longshot)
- **v1.2.0:** a test: a shorter freeze at the end of a warp or a loading screen. A place's shaders are read one at a time, only as far as
  the scene needs, and an empty shadow picture of 288 MB is no longer read through, which also filled that much memory at every warp
- **v1.1.0:** a test: most of a busy scene's objects take a short way to the graphics chip. Before, only those like the one right before them
  did, and in Kokiri Forest's heaviest view more than half took the long one
- **v0.9.2:** a test: 5 fps more in the busiest scenes: each frame's drawing begins 4 to 5 ms earlier, while the game still finishes the frame's last
  data. After a warp fewer textures start out blurred, and what is on the screen gets sharp first. A pair of slow frames that came now and then in
  Hyrule Field is gone (from PC Longshot, by Veix). Newer movie libraries.
- **v0.9.1:** a test: a first try at that wait, which missed the one read that made it. Newer movie libraries (FFmpeg 9.0.3, dav1d 1.6.0), and a shader that finds no memory is refused instead of being kept broken
- **v0.9.0:** a test: each frame's drawing begins 4 to 5 ms earlier, while the game still finishes the frame's last data; what changed
  by then is put right before the graphics chip gets it
- **v0.8.99:** a fresh play profile, recorded on a PS5 Pro: the busiest thread does the same work in about 5% less time. It also counts
  how much of a frame's drawing could be handed to more processor cores

</details>

### Next to the Switch 2 and the other PS5 ports

<p align="center"><img src="docs/compare/trinity-comparison.jpg" width="640" alt="Longshot Trinity 1.5.0 next to the Switch 2, Longshot Oberon and Longshot Plus: frame rate, pixels drawn, textures and memory. The table below has the same figures"></p>

The game's own frames, without the ones frame generation adds:

| | Runs on | Frame rate | Game resolution | Textures | Memory for the game | HDR | Frame generation |
| --- | --- | --- | --- | --- | --- | --- | --- |
| The original game | Switch 2, docked | 60 fps, very steady ([Digital Foundry's test](https://www.nintendolife.com/news/2026/11/worth-your-time-digital-foundry-delivers-its-tech-review-for-zelda-ocarina-of-time)) | 1080p to 1440p, by the load | The game's own, full size | [9 GB of its 12](https://www.nintendolife.com/news/2025/05/nintendo-switch-2-final-tech-specs-have-been-confirmed) | [Yes](https://gameranx.com/?p=564098) | |
| **Longshot Trinity** v1.5.0 | PS5 Pro | 59.8 fps on average on a 4K TV, at 55 or more for 98% of the time | 1440p, or 1080p | Up to 4096 | 13.2 GB; 0.6 of it free at the tightest on a 4K TV, for a moment | Yes, HDR10 | Up to 120 |
| [Longshot Oberon](https://github.com/rimidalv333/longshot-oberon/releases/tag/v4.5.0) 4.5.0 | Base PS5 | 60 fps, stable, says its author; no measurements published yet | 1080p, the 3D at 90% of it (1746 x 982) and down to 75% under load | Up to 1536 | 12 GB | No | Up to 120 |
| [Longshot Plus](https://github.com/groovy2312/PS5_Longshot_Plus) v0.3.6 | PS5 Pro | 47 fps in Kokiri Forest, standing still (its `docs/PS5.md`) | 1080p | Up to 1024 on a Pro, 512 on a base PS5 | 13.2 GB on a Pro | No | 2x to 4x |

This is a guide, not a race: each figure is from its own place, settings and console, and nobody has run them side by side. Trinity
draws 1.8 times the pixels of 1080p, and about twice Oberon's 3D picture. Textures are the largest side in texels: a bigger one is
shown at half its size, or a quarter, until it fits. For 60 frames a second on a base PS5, look at Oberon.

The picture is made from [`docs/compare`](docs/compare/compare.html), each part of it alone too, for a post.

The start screen, while the PS5 makes its shaders:

<p align="center"><img src="docs/compare/trinity-start-screen.jpg" width="640" alt="The start screen: the red Trinity knot, the title's name, and a glowing bar at 63 percent, 24,450 of 38,809 shaders"></p>

## Credits

Trinity is mostly other people's work. If you are missing here, or a line about you is wrong, please [open an issue](https://github.com/Aznracer/Longshot-Trinity/issues): it will be put right.

**What it is made from**

| Project | By | What it is here |
| --- | --- | --- |
| [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot) | MagicBeanDev and its contributors, and NotRexed and the contributors of [Hookshot](https://github.com/NotRexed/Hookshot) before it | The recompilation, the runtime and the Vulkan renderer: nearly all of it |
| [PS5_Longshot](https://github.com/heydemoura/PS5_Longshot) | heydemoura | The PS5 port and the builder |
| | JorgeHSantana | In the PS5 port: Lossless Scaling's frame generation from your own `Lossless.dll`, the row that chooses the generator and its steps by the free memory; the DualSense's button prompts; the trace file and the fault report; game memory imported in 4 MB pieces, zeroed before the game has it, and its page table; the mutex index; the upscaler and the resolution by the load, and the textures' governor; the syncs with upstream Longshot and the move to its Rust builder. And from his open pull requests there: when the resolution steps down ([#103](https://github.com/heydemoura/PS5_Longshot/pull/103)) and an error's reason in klog ([#127](https://github.com/heydemoura/PS5_Longshot/pull/127)) |
| [PS5 Longshot Plus](https://github.com/groovy2312/PS5_Longshot_Plus) | groovy2312 | The build Trinity starts from, v0.3.6 |
| [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan), PS5_Mesa, PS5_PayloadSDK, PS5_Hookshot, [MihawkGen](https://github.com/mihawk-99/PS5_MihawkGen) | mihawk-99 | Vulkan on the PS5, the kit it is compiled with, an earlier PS5 port, and frame generation |
| | KrisEnigma | HDR10 output on the PS5, after punktfunk's PS5 client |

**What Trinity took from other ports** (all GPL-3.0; the files and the commits say which part)

| Project | By | What came from it |
| --- | --- | --- |
| [Longshot Oberon](https://github.com/rimidalv333/longshot-oberon) | rimidalv333 | The frame loop in the console's order with the graphics chip's results read a frame older, the short way for draws in a row and for constants, handles and descriptors, what a barrier asks of the driver, the packed shader code, draws never left out, the faster memory compare, the slower letting go of textures and pipelines, the movies decoded ahead, where a half-size depth picture begins, when the resolution may go up again, the fixes for the Ice Cavern's icicles, Zora's snow and the menus' counts, and that a menu needs Noto Sans CJK here |
| [Grapnel Shot Next](https://github.com/hypnotiqphil/PS5_GrapnelShotNext) | hypnotiqphil | The packed shader code's own memory, room made before an image, faster thread lookups, klog and the shader cache no longer holding the game, one thread for the graphics chip's submissions, a remembered memory pool that answers only for its own addresses, and where drives are mounted |
| [Grapnel](https://github.com/morpheus302/PS5_Grapnel) | morpheus302 | The DualSense's microphone |
| [PS5_RetroArch](https://github.com/mihawk-99/PS5_RetroArch), [PS5_Mariachii](https://github.com/mihawk-99/PS5_Mariachii) | mihawk-99 | The microphone and the vibration port, where drives are mounted, and measurements of the console's memory |
| [ProsperoEden](https://github.com/blackbearreloaded/ProsperoEden) | BlackBearReloaded, and the [Eden](https://github.com/eden-emulator/mirror) project | The vibration port, the controllers and the kind of memory the game gets |
| [ProsperoCraft](https://github.com/mateo-cogeanu/ProsperoCraft) | mateo-cogeanu | Its notes on the console's microphone |
| ProsperoHookshot | iaminto | Smaller imports of the game's memory |
| [PS5SX2](https://github.com/Swordpdf/PS5SX2), Eden, [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk) | Swordpdf, the Eden project, PancakeTAS | Lossless Scaling's frame generation on Vulkan. Nothing of Lossless Scaling itself is here: you bring your own `Lossless.dll` |
| [Rekarina](https://github.com/hooxielooxie/Rekarina) | hooxielooxie | The idea of recording draws in stretches |

**PC Longshot's later changes**, brought to the PS5 one by one, by their authors (their pull requests there):
siantm (#2030, #2810, #2811, #2899, #2902, #2903, #2920, #2949, #2952, #2968, #2976, #2991, #2997, #3001, #3004, #3048), HumanBean (#2765, #2789, #2839, #2860, #2864, #2893, #2907, #2909,
#2916, #3059, #3361, #3826, #3903, #4637, #4640), llun (#2779, #2785, #2796, #2863, #2939, #3000, #3474, #3863, #4051, #4280, #4499, #4749), klimovich008 (#2768, #3081, #3328, #3875, #3982,
#3986, #4030, #4060, #4240, #4279, #4451), Veix (#2650, #2843, #2900, #4220, #4567, #4698), neotoxic (#3259, #3479, #3679, #3684, #4453, #4454), Jer9 (#2348, #3336, #4733, #4735), cuecuemoar
(#2929, #3039, #3710), dyst (#2235, #3530), jcabarca (#3214, #3560), charleszard (#4274, #4387), d4nkn3ss (#2293), DuckNintendo (#2457), omgitsgela (#2802), futondestroyer (#2866) and
decohered (#2998).

**And** Eden, Mesa (RADV), FFmpeg, dav1d, zstd, Dear ImGui, Libertinus, Noto Sans CJK and the other projects the title and the builder use ([`third_party`](third_party)), under their own licenses; and everyone who plays it
and reports what is wrong: zhm86's, BelcrowHD's and JorgeHSantana's issues are why v1.5.0 has some of its fixes.

## License

[GNU General Public License v3.0](LICENSE), as Longshot and PS5 Longshot Plus. Third-party parts keep their own licenses.

What Trinity added is copyright (C) 2026 Aznracer and the Longshot Trinity contributors. If you reuse it, keep the credit:
[NOTICE](NOTICE) says what is Trinity's and what to keep. What came from the projects above stays theirs.
