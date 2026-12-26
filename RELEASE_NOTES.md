# v1.0.0
On a PS5 Pro now 57.5 fps on average over Remote Play (1440p output, 1080p display), half of the time a full 60, over six places; v0.8.98 had 54

**New since v0.8.98**
- 5 fps more in the busiest scenes, 55 now: each frame's drawing begins 4 to 5 ms earlier, while the game still finishes the frame's last data; what changed by then is put right before the graphics chip gets it. It checks every frame and turns itself off if too much differs (`RX_VK_EARLY_START=0` in `longshot_env.txt` for the old way)
- Sharper after a warp: fewer textures start out blurred while the new place loads, and what is on the screen and most blurred gets sharp first
- Hyrule Field without a pair of slow frames that came now and then: the models of a texture the game moves in its memory keep their recorded commands (from PC Longshot, by Veix; `HOS_TEX_MOVES_KEEP_COMMANDS=0` for the old way)
- A fresh play profile: the busiest thread does the same work in about 5% less time
- Movies: FFmpeg 9.0.3 and dav1d 1.6.0, which fix rare stalls while a movie plays
- A shader that finds no memory while it is made is refused and made afresh at a later start; before, a broken copy could be kept for good (from PS5_Mesa, by Mihawk)

**Upgrading from v0.8.84 or later**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- Keep your shaders: they have not changed. Leave `cache/` and `radv-shader-cache/` where they are
- Your saves (`user/`) and settings stay as they are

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
