# v1.5.0
**HD rumble, a menu made for the PS5, and shorter freezes on arriving somewhere new.** The biggest update since v1.0.0.

**HD rumble**
- The DualSense's voice coils play the game's own HD rumble, each hand's own. Before it was plain vibration. Over Remote Play it still is
- **Controller > Test vibration** in the menu lets you feel it

**The menu**
- What you change in it stays. Before, `longshot_env.txt` went over the menu at every start, so a new output resolution or sharpness was gone the next time
- **Quality presets** for the PS5: as shipped for the PS5 Pro, one for a base PS5, one for a 1080p display and a sharper 4K picture. The first one brings back what Trinity comes with, the Upscaler too
- Rows that only a PC has are gone, and the menu is Trinity's own, black and red
- **Restart** starts the game again. Where the console only closes it, the screen says that your settings are saved

**Warps**
- The ground's, the grass's and Link's textures stay in memory from place to place. Each arrival loaded them again in its first frame, up to 300 MB
- The place you leave goes as soon as the screen is black, so the next one finds its room

**From your reports**
- The opening movie and the title's ride hardly leave out a picture now (17 of 5,947, where it was 154 to 256): they are decoded ahead (#6; after Longshot Oberon, by rimidalv333)
- HDR Expanded: no more bands around the sun and in smooth skies (#3)
- The menu has all its letters in Simplified and Traditional Chinese, Japanese and Korean (#2)
- **Dynamic resolution** follows the load now, where it stood at 75% whatever was in view: from 100% at each start, a step down under 57 fps where the graphics chip is what holds it back (#4, #5; after JorgeHSantana and Longshot Oberon). The preset for a base PS5 has it on. Not measured on a base PS5 yet: please say in an issue how it runs
- The README's credits are complete now, with everyone whose work is in here (#7)
- An error that ends the game has its reason in klog (by JorgeHSantana)

**Fixes**
- A crash on the way into the Lost Woods as an adult, and one that could end the game at any time (both from PC Longshot, by llun)
- The sky and the clouds no longer drop out of the fog for a frame (after Longshot Oberon, by rimidalv333)
- Ocarina notes moved to other buttons play with the frogs of Zora's River and at the red-hatted scarecrow (from PC Longshot, by llun)
- With the game's file on an M.2 drive and on a USB drive, the one on the M.2 drive is used

**Known**
- 59.8 fps on average on a 4K TV with a PS5 Pro, at 1440p with textures up to 4096, and 55 or more for 98% of the time. 0.6 GB of memory stayed free at the tightest
- A warp song in Kakariko falls to 40 to 50 fps for two seconds, as it did before. That is what comes next
- Settings are for the PS5 Pro. On a base PS5, pick its Quality preset

**Upgrading from v0.8.84 or later**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- Keep your shaders: they have not changed. Leave `cache/` and `radv-shader-cache/` where they are
- Your saves (`user/`), buttons, sound, HDR and frame generation stay as they are. Resolution, Sharpness and the other rows that `longshot_env.txt` went over start at what you were really seeing; what you change now stays
- You can also copy `longshot_env.txt` and `longshot_env_remote.txt` from the new folder. Every line in them has a `#` now, as the game has these settings itself. Take the `#` away to try a line. With your old files the game works too: what you change in the menu goes over them

**First time, or from Longshot Plus**
- Back up `user/` and `longshot_env.txt` from `/data/homebrew/PPSA99198/`, then copy the whole folder the builder made there
- Shaders: tick **Prepare shaders on this computer** before you build (PS5 Pro only; confirmed on a Mac with Apple Silicon and on Windows in WSL, not yet on Linux) and copy `cache/` and `radv-shader-cache/` with the rest. Or leave it, and the PS5 makes them at its first start, about an hour

**Builders** (you need your own copy of the game)
- Windows: the windows-x64 zip
- Linux: the AppImage
- Mac with Apple Silicon: the macos-arm64 zip
- Intel Mac: the macos-x64 zip

Each one appears here as soon as it is built.

Credits are in the README and NOTICE.
