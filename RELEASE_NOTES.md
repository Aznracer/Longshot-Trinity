# v0.8.95
**New since v0.8.90**
- The graphics chip starts on the next frame while it finishes the end of the one before, as on the Switch 2. It used to have nothing to do for about 3.5 ms of every frame in Hyrule Field (after Longshot Oberon 4.5.0, by rimidalv333; `RX_VK_CONSOLE_ORDER=0` in `longshot_env.txt` for the old way)
- Shorter stops after arriving in a place: the game no longer waits for the graphics chip each time it writes a texture (from PC Longshot, by Veix)
- The short black flickers on far rocks in Hyrule Field, mostly when Epona dashes: the game changes some of the scene's data while the graphics chip here still draws with it. That data is now copied first. And a small depth picture was read before anything was in it
- About 530 MB that sat unused inside the game's heap goes back to the console: more room before the game has to close itself, above all around warps (`HOS_PS5_HEAP_GIVE=0` in `longshot_env.txt` for the old way)
- With an upscaler on, Link's right eye no longer goes blurry and drifts as he moves (from PC Longshot, by Veix)
- For testing: `RX_VK_FLICKER_LOG=1` finds a part of the picture that goes black for one frame, tells the log what that frame did, and saves pictures of it in `flicker/`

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
