# v0.8.89
**New since v0.8.88**
- Less waiting on the graphics chip, most of all in Hyrule Field. In the slow places it was made to stop and finish everything about 930 times a frame. Three causes of that are gone or lighter:
  - each patch of grass or leaves, up to five times each (`RX_VK_MESH_LIGHT=0` in `longshot_env.txt` goes back to the old way)
  - each check of whether something should be drawn, three times each (`RX_VK_COND_LIGHT=0`)
  - waits where only compute work came before (`RX_VK_COMPUTE_BARRIER=0`)
- Measured standing still in Hyrule Field on a PS5 Pro, against each of them turned off: up to 1.3 ms less GPU time a frame, about 1 fps faster each. Over a whole ride it is about 1 fps in all: the graphics chip now waits for the processor more
- Known: a few very short black flickers on the far rocks in Hyrule Field, there in earlier versions too
- The README has the Trinity picture, and what each version brought with its frame rates

**Upgrading from v0.8.84 or later**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- Keep your shaders: they have not changed. Leave `cache/` and `radv-shader-cache/` where they are
- Your saves (`user/`) and settings stay as they are

**First time, or from Longshot Plus**
- Back up `user/` and `longshot_env.txt` from `/data/homebrew/PPSA99198/`, then copy the whole folder the builder made there
- Shaders: tick **Prepare shaders on this computer** before you build (experimental, PS5 Pro) and copy `cache/` and `radv-shader-cache/` with the rest. Or leave it, and the PS5 makes them at its first start, about an hour

**Builders** (you need your own copy of the game)
- Windows: the windows-x64 zip
- Linux: the AppImage
- Mac with Apple Silicon: the macos-arm64 zip
- Intel Mac: the macos-x64 zip

Each one appears here as soon as it is built.

Credits are in the README and NOTICE.
