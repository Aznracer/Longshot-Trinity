# v2.0.1

Saves from your own Switch 2, 5.1 sound, VRR, shorter stops on coming back to a place and after the map, songs, native 4K over Remote Play, and the sounds from the controller.

**From v2.0.0 the shaders stay as they are**: copy `eboot.bin` and `sce_sys/param.json`, and register the game again for VRR (Upgrading below).

**Saves**
- **A save from a real console no longer closes the game.** Such a save is linked to a Nintendo Account, and the game then asked the system for something Trinity did not answer: it closed about 22 seconds into every start. Import your save again. Nothing goes online (the fix is PC Longshot's, by MarkT93)
- A save, or the whole `user` folder, copied into the title folder by hand can belong to the program that copied it. The game could then not write its saves, or not start, and **Import a save** failed over it. Now the game makes its own copy at the start. The folder you copied in is kept beside it, with `.before-` and the time in its name
- When a save you sent can't be read, the screen says so

**5.1 sound**
- **Speaker layout** on the menu's Audio tab plays real 5.1 now: choose **5.1** and start the game again. In v2.0.0 that setting left out the center speaker, and with it the voices. **Auto** is stereo on the PS5, which does not tell the game what speakers you have (the console's 5.1 output is from Longshot Oberon, by mtp-24). I have tried it on my own PS5 Pro. Tell me how it sounds on yours

**VRR (variable refresh rate)**
- On a TV with VRR and 120 Hz the TV shows each frame when it is done, so a drop under 60, as while a song plays, looks smoother
- For it: VRR on in the PS5's Settings > Screen and Video > Video Output, and in the TV's own settings; **Frame generation** Off, as it comes. With Frame generation on, and over Remote Play, the TV stays at its fixed refresh rate as before
- When you open the PS5's own menu with the PS button, the TV can go back to its fixed refresh rate. VRR then returns by itself about three seconds after you close it
- **VRR** on the menu's Graphics tab turns it off or on at once. The line under it says whether the TV does it, and if not, why
- Until now the PS5 refused it from Trinity: one of the title's flags told it not to

**Coming back to a place**
- The way back to a place you left a while ago stops the picture for less time: 0.41 seconds in all in Hyrule Field, 0.79 before. Trinity let go of what a place was drawn with after three areas, to save memory, and v2.0.0 made the picture wait while it was made again: some 600 pieces, 0.4 of 0.8 seconds, in Hyrule Field. v1.5.0 left those objects out for a moment instead, which is why it felt smoother. A PS5 Pro keeps them for 12 areas now, and lets them go early only while memory is short
- **The map and the pause menu** no longer cost you the place behind them. Trinity took the map for a loading screen and let go of the place's textures. Opened and closed a few times in Kokiri Forest, that ended in a stop of a whole second. It no longer does

**Songs**
- While the ocarina plays, the frame rate should fall less (made for it, not measured over a long run yet). The game's main thread runs late there, and the frame it lets go stood behind work for the next one and reached the graphics chip as one piece
- Two waits in the graphics driver never slept: they went round on a processor core for as long as they lasted

**Remote Play**
- It draws native 4K now, as on the TV. v2.0.0 went down to 1440p with the game's upscaler there. Remote Play still sends 1080p at most, so the picture is made smaller for it: each pixel is made of the 4K ones under it, which shows finer detail than 1440p did
- Not fast enough for you? Choose **PS5 Pro 1440p, 120 FPS** under **Quality preset**, with **Frame generation** off if you do not want it

**Controller sounds**
- **Controller sounds**, on the menu's Audio tab, turns the DualSense's speaker off or on, and **Controller volume** under it sets how loud it is, from 0 to 200%
- **Choose controller sounds** has 14 kinds of sounds: Navi's voice, Navi's flight, Z-targeting, the ocarina, pick-ups, items, fairies, the menus, the Stone of Agony, the low health alarm, fishing, bottles, swords and shields. Each is **Off** (it plays on the TV), **On** (from the controller alone) or **On + TV**. **All sounds** turns every one of them off or on at once
- Swords and shields are new, and off until you turn them on
- What you chose in v2.0.0 stays

**Adaptive triggers**
- The bow's string pulls back harder the farther R2 is down. A PS5 Pro does not take the effect made for it, so the string pulled the same all the way

**When something goes wrong**
- `longshot_trace.txt`, in the title's folder, now says why the game closed, and how it runs: the frame rate, how many stops there were and what they waited for, a line after the first minute and then every five. Send that file with a report

**Known**
- If native 4K stutters for you, choose **PS5 Pro 1440p, 120 FPS** under **Quality preset**. A player whose picture stuttered in Hyrule Field on v2.0.0 finds it a lot better
- Riding fast and turning the camera all the way round in Hyrule Field can still make a hiccup
- At the border of Lake Hylia and Hyrule Field the game itself stops for 0.08 seconds, each time: it waits for one piece of its own work
- Arriving somewhere still stops the picture for a moment: a tenth of a second for most, a quarter at the first start
- While a song plays in a busy view, the frame rate can still fall to 54 to 57 for a few seconds
- Settings are for the PS5 Pro. On a base PS5, pick the **PS5** Quality preset: a player with a launch PS5 had 60 fps with a few hiccups on it in v1.5.0, and around 53 on the Pro's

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
