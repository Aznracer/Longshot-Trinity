# v0.8.88
**New since v0.8.87**
- Bringing your save is easier: press **Import a save** in the builder (it finds emulator saves on your computer, or takes a folder or a .zip), or copy the save into `/data/longshottrinity/import-save` on the PS5. The game takes it in at its next start and keeps your old save
- **Back up my saves** in the builder copies the saves from the PS5 to your computer
- Fixed: **Send to PS5** in the builder stopped at the first file in a folder. Now it sends the whole title folder
- Fixed: the game could close after the Trial of the Hero of Time with a very full pouch, before the win was saved (from PC Longshot)
- Fixed: preparing shaders on a slow computer or disk could be stopped as if the graphics driver were stuck (from PC Longshot)
- For Lossless Scaling frame generation, put your own `Lossless.dll` in `/data/longshottrinity/lossless/`, then choose it under **Frame generation by** in the menu. It isn't included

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
