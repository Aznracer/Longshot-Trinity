# v0.9.2
**New since v0.8.95**
- Each frame's drawing now begins 4 to 5 ms earlier, while the game still finishes the frame's last data; what changed by then is put right before the graphics chip gets it. It checks every frame and turns itself off if too much differs (`RX_VK_EARLY_START=0` in `longshot_env.txt` for the old way)
- Hyrule Field without a pair of slow frames that came now and then: the models of a texture the game moves in its memory keep their recorded commands (from PC Longshot, by Veix; `HOS_TEX_MOVES_KEEP_COMMANDS=0` for the old way)
- Movies: FFmpeg 9.0.3 and dav1d 1.6.0, which fix rare stalls while a movie plays
- A shader that finds no memory while it is made is refused and made afresh at a later start; before, a broken copy could be kept for good (from PS5_Mesa, by Mihawk)
- 1 to 2 fps more in busy scenes: when a draw is much like the one before it, only what changed is looked up and sent. It checks itself as it plays and turns itself off if anything differs (after Longshot Oberon 4.5.0, by rimidalv333; `RX_VK_DRAW_RUNS=0` in `longshot_env.txt` for the old way)
- Sharp sooner after a warp: the textures of the place behind go as soon as the loading starts, so the new ones are made at full size right away (`RX_VK_LOAD_ROOM_MB=0` for the old way)
- A fresh play profile: the busiest thread does the same work in about 5% less time
- When your game file is missing on the PS5, or its copy was cut off, a message on the screen says so. Before, the game stayed at "Starting the game"
- From PC Longshot: a few textures that shaders find by an unusual kind of handle were looked up under the wrong one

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
