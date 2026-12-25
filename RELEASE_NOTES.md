# v0.8.90
**New since v0.8.89**
- Fewer short black flickers on far rocks in Hyrule Field: the game reads a small depth picture, and Trinity left old data in its place. One was still seen in a 7 minute test (`RX_VK_DEPTH_TWIN=0` in `longshot_env.txt` goes back to the old way)
- A little less memory held by render targets, about 50 MB in the test: small ones no longer keep large blocks from going back to the console (`RX_VK_TARGET_SPLIT_MB=0` for the old way)
- Hyrule Field on a PS5 Pro over Remote Play (1440p output, 1080p display, 60 cap, not counting frame generation): 43 to 60 fps, 50 on average
- A remembered memory lookup could answer for the block next to it (from Grapnel Shot Next, by hypnotiqphil)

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
