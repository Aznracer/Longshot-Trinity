# v1.0.3
**Smoother riding, and more memory left free.** The small hiccup about once a second in Hyrule Field is fixed. 59.8 fps on average on a PS5 Pro, at 1440p with textures up to 4096.

**Smoother**
- The game tidies up its textures about once a second, and each time one frame came late. In play it does so every five seconds now, and more often on loading screens, where no one sees it
- A third fewer late frames than v1.0.1: 251 in 12 minutes of play, where it had 387

**Memory**
- Textures no one is looking at go earlier when memory runs down fast, on a warp or a quick turn, so new ones need not be blurry for a moment. It did not happen once in the last run
- At the tightest moment of a run over Remote Play, 808 MB were free. The last full Remote Play run before it, a test build before v1.0.0, had 634 MB and 58.3 fps

**Your game file is found in more places**
- One copy can serve Longshot Oberon too: Trinity also looks in Oberon's folder (`/data/homebrew/PPSA93339`), in its own (`/data/homebrew/PPSA99198`) and in `/data/lichii/roms/oot`, for any file name
- If the game can't start, the screen says why: no file there, not readable, not copied whole, another game's, or not a `.nup`

**Known**
- These numbers are from Remote Play (1440p output, 1080p display). On a 4K TV, where the picture takes more memory, v1.0.3 itself has not been measured yet; v1.0.1 and the test build before this one ran at 59.8 fps there

**Upgrading from v0.8.84 or later**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- Keep your shaders: they have not changed. Leave `cache/` and `radv-shader-cache/` where they are
- Your saves (`user/`) and settings stay as they are
- From before v1.0.0, to play with the settings these numbers come from: back up your `longshot_env.txt`, then copy `longshot_env.txt` and `longshot_env_remote.txt` from the new folder too, and delete `longshot_options.ini` on the PS5 (your menu settings and buttons, which start fresh). Frame generation and HDR are off then: turn them on in the game's menu

**First time, or from Longshot Plus**
- Back up `user/` and `longshot_env.txt` from `/data/homebrew/PPSA99198/`, then copy the whole folder the builder made there
- Shaders: tick **Prepare shaders on this computer** before you build (PS5 Pro only; confirmed on a Mac with Apple Silicon, not yet on Windows or Linux) and copy `cache/` and `radv-shader-cache/` with the rest. Or leave it, and the PS5 makes them at its first start, about an hour

**Builders** (you need your own copy of the game)
- Windows: the windows-x64 zip
- Linux: the AppImage
- Mac with Apple Silicon: the macos-arm64 zip
- Intel Mac: the macos-x64 zip

Each one appears here as soon as it is built.

Credits are in the README and NOTICE.
