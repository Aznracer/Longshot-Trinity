# v1.0.0
**59.8 fps on average on a PS5 Pro**, at 1440p on a 4K TV with textures up to 4096, and at 55 or more for 98% of the time. v0.8.98 had 54. Riding Epona through Hyrule Field holds 60 now, and so do the busiest views of Kokiri Forest, which had 50. These are the game's own frames, measured with HDR and frame generation on.

What is left: the first seconds after a warp, and a short hiccup now and then when the camera turns all the way round.

**Faster**
- Most of what is on the screen takes a short way to the graphics chip, and a second processor core prepares it ahead (the second is after PC Longshot's, by Veix and HumanBean)
- The threads that draw have half of the processor's cache to themselves while you play: a tenth less time for the busiest one
- Each frame's drawing begins 4 to 5 ms earlier, while the game still finishes the frame's last data
- What is hidden behind walls and trees is no longer drawn, as on the Switch 2
- The game's own upscaler takes half the time, 1.7 ms instead of 3.3, and the picture goes to an HDR screen in one step instead of three

**Smoother**
- A shorter freeze at the end of a warp, and new places come in sharper: what is on the screen gets its full textures first
- Frame generation on Auto no longer falls behind the game: up to three frames, some 40 ms, less delay
- Hyrule Field without a pair of slow frames that came now and then (from PC Longshot, by Veix)

**Fixed**
- Link no longer flashes white when he goes into water, nor the screen when an effect is first drawn (after Longshot Oberon)
- When the game stops with an error it closes itself, where the console could hang
- A shader that finds no memory while it is made is made again at a later start; before, a broken copy could be kept for good (from PS5_Mesa, by Mihawk)
- Movies: FFmpeg 9.0.3 and dav1d 1.6.0, which fix rare stalls while one plays

**The settings it is played with**
- A new PS5 Pro build starts with the setup these numbers come from: 4K output from a 1440p picture, textures up to 4096, at most 60 fps. Before, the builder wrote 1080p and 1024
- **Frame generation and HDR are off at first**, so you see the game's real frames. Turn either on in the game's menu, on the Graphics tab

**New to look at**
- The start: the title's red knot stays on the screen from launch to game, with the shaders' progress under it as a bar of the same light. The builder has the same colours
- [Trinity next to the Switch 2, Longshot Oberon and Longshot Plus](https://github.com/Aznracer/Longshot-Trinity#next-to-the-switch-2-and-the-other-ps5-ports): frame rate, picture, textures and memory in one picture

**Upgrading from v0.8.84 or later**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- Keep your shaders: they have not changed. Leave `cache/` and `radv-shader-cache/` where they are
- Your saves (`user/`) and settings stay as they are
- To play with this version's settings: back up your `longshot_env.txt`, then copy `longshot_env.txt` and `longshot_env_remote.txt` from the new folder too, and delete `longshot_options.ini` on the PS5 (your menu settings and buttons, which start fresh)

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
