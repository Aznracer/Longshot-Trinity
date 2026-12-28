# v1.0.1
**Your game file can stay on a USB drive now**, so the PS5 needs no 25 GB for it. The frame rate is v1.0.0's: 59.8 fps on average on a PS5 Pro, at 1440p on a 4K TV with textures up to 4096.

**Play from a USB drive**
- Format the drive as exFAT and copy your `.nup` to it, with any name, on the drive itself or in a folder (up to two deep)
- A copy inside the PS5 is used first. To play from the drive, take `oot.nup` out of `/data/longshottrinity/` or rename it, `oot.nup.off` for one
- Leave the drive plugged in while you play: the game loads from it all the time. An SSD is better than a stick
- What starts the game has to show it the drive. ShadowMountPlus 1.7 beta 4 and later does. If the game says your file is not on the PS5, that is the first thing to look at
- Played on a PS5 Pro from a USB SSD: warps took at most half a second longer than from the inside. Not tried yet: a USB stick, a base PS5, and rest mode with the game open
- Where drives are mounted is after Grapnel Shot Next and PS5_Mariachii

**Also new**
- A `.nup` with a name of its own is found inside the PS5 too, where only the fixed names were
- The game's own sound filter, which it uses in the Water Temple and here and there in Hyrule Field (from PC Longshot, by llun; after Eden)
- Less to load again: a place you visited before gets some of its textures during the warp's black screen, and what is out of sight stays longer while more than 2 GB of memory is free

**Known**
- Hyrule Field: one frame comes a little late nearly every second. The cause is found, and the next version is after it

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
