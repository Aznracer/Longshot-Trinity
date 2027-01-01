# v2.0.2

One save for Trinity and Oberon, 4K kept on TVs that have 120 Hz at 1080p alone, the newest Lossless.dll, a higher frame rate with FSR 3.1, FSR 4 or XeSS, and a start that stays black now mends itself. In its last test, in native 4K: 59.9 fps on average over 8 minutes and 7 arrivals, at 55 or more all the time.

**From v2.0.0 and v2.0.1 the shaders stay as they are**: copy `eboot.bin` (Upgrading below).

**Starting the game**
- Once in a great while the game stopped in its own start, and the picture stayed black until you closed it. Trinity sees that after 40 seconds now and starts the game again by itself, once. Nothing has been played at that point, so nothing is lost. `HOS_PS5_START_WATCH=0` turns it off

**Frame generation**
- The `Lossless.dll` of **Lossless Scaling 3.3** (December 18, 2026) and later works. Its shaders come in another form, so Trinity did not take it, and MihawkGen made the frames instead. sokritech reported it ([#8](https://github.com/Aznracer/Longshot-Trinity/issues/8)), and what reads the new form is rimidalv333's, from Longshot Oberon
- It runs the same LSFG 3.1 as the file of 3.2.2 and before, which still works. LSFG 4 is not used yet

**Saves**
- Trinity can play the save of Longshot Oberon, or of another port made from Longshot, where it is, so both go on with the same one: take the `#` from `#HOS_PS5_SAVES=PPSA93339` in `longshot_env.txt`, or make `user/save` a symbolic link to the other port's. A copy of that save is made first. What Trinity writes there stays open to the other port

**The TV**
- On some TVs, and with some of the PS5's own settings, the PS5 has 120 Hz at 1080p alone. It then sent the whole game in 1080p, whatever its resolution. Trinity stays at 4K 60 Hz there now, unless Frame generation is on. lasisdabomb reported it ([#10](https://github.com/Aznracer/Longshot-Trinity/issues/10)). For 4K 120 Hz with VRR, set **4K Video Transfer Rate** to **Automatic** in the PS5's **Screen and Video** settings
- The log says what size the TV is sent

**Upscalers**
- With **FSR 3.1**, **FSR 4** or **XeSS** as the **Upscaler**, everything the game draws took the long way through Trinity's renderer. Now most of it takes the short one, as it does without them. JustinPries found it, mended it and measured 46.9 to 59.9 fps in Kokiri Forest on his PS5 Pro ([#9](https://github.com/Aznracer/Longshot-Trinity/issues/9))
- The presets use none of the three, so they run as before

**Known**
- If native 4K stutters for you, choose **PS5 Pro 1440p, 120 FPS** under **Quality preset**. A player whose picture stuttered in Hyrule Field on v2.0.0 finds it a lot better
- Riding Epona at full speed in Hyrule Field, with the camera turned, can still fall to 56 or 57 fps for a second or two in native 4K: the graphics chip has no time left there. The next version is about that
- At the border of Lake Hylia and Hyrule Field the game itself stops for 0.08 seconds, each time: it waits for one piece of its own work
- Arriving somewhere still stops the picture for a moment: a tenth of a second for most, a quarter at the first start
- While a song plays in a busy view, the frame rate can still fall to 54 to 57 for a few seconds
- Settings are for the PS5 Pro. On a base PS5, pick the **PS5** Quality preset: a player with a launch PS5 had 60 fps with a few hiccups on it in v1.5.0, and around 53 on the Pro's

**Upgrading from v2.0.1**
- Build with this version's builder. Close the game, then copy `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one. To share a save with another port, copy `longshot_env.txt` too, or add the line to yours

**Upgrading from v2.0.0**
- Build with this version's builder. Close the game, then copy `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one. The shaders on the PS5 are right already
- For VRR, copy `sce_sys/param.json` to `/data/homebrew/PPSA99198/sce_sys/` too. The PS5 keeps what it read when the game was registered, so register it again: open `http://<your PS5's address>:10101` (ShadowMountPlus), Library, Longshot Trinity, **Uninstall**, and wait until the game is back on the home screen. Not **Delete source**, which deletes the folder. Without this step the game runs as before, without VRR

**Upgrading from v0.8.84 to v1.5.0**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- The shaders changed in v2.0.0. Either tick **Prepare shaders on this computer** before you build (PS5 Pro), then copy `cache/` and `radv-shader-cache/` to `/data/homebrew/PPSA99198/` too, in place of the old ones (a Mac with an M1 Max made them in 9 minutes); or copy nothing more, and the PS5 makes them at its next start, up to an hour
- Your saves (`user/`), buttons, sound, HDR and frame generation stay as they are. If you never changed the picture, it is native 4K since v2.0.0. To go back, choose **PS5 Pro 1440p, 120 FPS** under **Quality preset**, and turn **Frame generation** off if you do not want it
- You can also copy `longshot_env.txt` and `longshot_env_remote.txt` from the new folder. Every line in them has a `#` now, as the game has these settings itself. Take the `#` away to try a line. With your old files the game works too: what you change in the menu goes over them

**First time, or from Longshot Plus**
- Back up `user/` and `longshot_env.txt` from `/data/homebrew/PPSA99198/`, then copy the whole folder the builder made there
- Shaders: tick **Prepare shaders on this computer** before you build (PS5 Pro only; confirmed on a Mac with Apple Silicon and on Windows in WSL, not yet on Linux) and copy `cache/` and `radv-shader-cache/` with the rest. Or leave it, and the PS5 makes them at its first start, about an hour

**Builders** (you need your own copy of the game)
- Windows: the windows-x64 zip
- Linux: the AppImage
- Mac with Apple Silicon: the macos-arm64 zip
- Intel Mac: the macos-x64 zip

Each one appears here as soon as it is built.

Credits are in the README and NOTICE.
