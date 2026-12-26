# v0.8.96
**New since v0.8.95**
- Less work for the processor core that holds the busiest scenes under 60 fps: when a draw is much like the one before it, only what changed is looked up and sent. It checks itself as it plays and turns itself off if anything differs (after Longshot Oberon 4.5.0, by rimidalv333; `RX_VK_DRAW_RUNS=0` in `longshot_env.txt` for the old way)
- Places you just left stay sharp when you go back: on a PS5 Pro their textures are kept for up to three minutes while about 2 GB or more sits unused, instead of ten seconds, and go at once when a new place needs the memory (`RX_VK_EVICT_FAR_PRESENTS=0` for the old way)
- The renderer no longer takes the console for full while gigabytes are free, so it makes far fewer pictures anew (`HOS_PS5_RENDER_MAX_MB=0` for the old way)
- More room to start on the next frame while the graphics chip finishes the one before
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
