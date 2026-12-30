# v2.0.0

Native 4K at 60 fps on a PS5 Pro, the whole DualSense, Hyrule at Christmas, songs that hold their frame rate, and more free memory in long sessions.

**The shaders changed in this version**: see Upgrading below.

**Native 4K**
- A PS5 Pro starts at **3840x2160 with nothing scaled**: no upscaler, 60 fps, HDR and frame generation off. It is the sharpest picture, with rougher edges, and ran at 59.8 fps on average over 23 minutes and six places, at 55 or more for 99% of the time
- **Quality preset**, on the menu's Graphics tab, has the other way to play a Pro beside it: **PS5 Pro 1440p, 120 FPS**, with the game's own upscaler and frame generation. The presets for a base PS5 and for a 1080p display are as they were, and **Custom** is each row as you set it
- If you played with what v1.5.0 came with, you go on in native 4K. With HDR or frame generation on, or a preset or settings of your own, everything stays as you had it
- Over Remote Play it plays at 1440p with the game's own upscaler, as before

**Frame rate**
- **Songs:** the frame rate fell for two seconds as the ocarina played, and in a few busy fights. The game waited for the graphics chip's whole frame there. The end of the frame is handed over at its own time now
- **Turning the camera and arriving:** textures that come back are put in order by three helper threads, where the thread that draws did it alone. 100 MB of them take 10 ms of an arrival's frame now, where they took 16
- **Textures behind you** stay 5 seconds longer while there is memory to spare, so a look over the shoulder brings far fewer of them back
- **Stops now and then:** after a warp a frame could stand still for up to a tenth of a second, as old copies of the textures' memory were cleared away at once. They go a few at a time now
- What the console compiles as you play is kept on its drive for the next time. It never was, though it tried
- Lossless Scaling takes less of the graphics chip at 4K: the part that finds how things move is no larger there than at 1440p

**Memory**
- After many warps, half a gigabyte lay unused in small pieces while textures were made small for want of room. The game's program uses those pieces now
- A shader's code is let go once its program is made (JorgeHSantana's work, PS5_Longshot)
- The graphics driver kept some 400 MB more than it used after twenty minutes of play. Finished shaders stay in their file until they are asked for, and are in memory once, not twice
- 4 to 5 MB more were held for each minute of play, for locks the game had finished with. They are given back (from Grapnel Shot Next, by hypnotiqphil)

**New shaders**
- The first run after the shaders are made is as smooth as the ones after it. Until now it had a short stop wherever something was drawn for the first time

**Controller**
- **HD rumble** is twice as strong at the same **Vibration strength**. If it is still too soft or too strong for you, that row goes from 25% to 200%
- **Adaptive triggers:** R2 feels like what Link holds on it. A bow's string pulls back, and is slack with no arrows; the Hookshot has a catch; the Megaton Hammer is heavy, and the ground shakes after a blow; the rod shakes with a fish on the line. L2 shakes when he is hit
- **Light bar:** green, red or blue as Link's tunic is, or green to red as he loses his hearts. It flashes red when he is hit and glows orange at his last heart
- **Controller sounds:** Navi, pick-ups, the ocarina, menus and more from the controller's own speaker. Which ones, and how loud, is on the Audio tab under **Controller speaker**. Not over Remote Play, which has no way for them
- Each of the three can be turned off in the menu. How strong the triggers and how loud the speaker are is in the PS5's own settings too
- **HD rumble over Remote Play** works, with a DualSense: a new row on the Controls tab, off at first. Turn it on and press **Test vibration**. If your app or controller plays nothing, turn it off again for plain vibration

**Picture**
- Random flashes, and a crash long into a session: the graphics driver could lose count of how far the graphics chip was, and used memory again too early. It counts right now (found by rimidalv333, Longshot Oberon)
- Objects that flashed for a moment as you came into a place: a frame now waits up to 3 ms for their shaders
- Phantom Ganon's paintings no longer have dark spots and black strokes (from PC Longshot, by llun)
- The thin red line on the street of the child's Market is gone (from PC Longshot, by DanGM)
- Far trees no longer blink from the top of Death Mountain (from PC Longshot, by llun)
- **Grass distance** at 2x, 3x and 4x no longer makes the grass flicker (from PC Longshot, by llun), and keeps the grass of the fields full farther out, where it moved the forest's short blades alone
- The textures that give surfaces their relief have finer steps, at the same size (from PC Longshot, by HumanBean)
- Less banding in smooth surfaces, such as a sky or a wall in the shade (after rimidalv333's encoder, Longshot Oberon and PS5_Mariachii)
- Frame generation by MihawkGen, the one that needs no `Lossless.dll`, no longer empties the graphics chip's cache at each of its steps. Its frames are the same (after rimidalv333's work on PS5_Mariachii). And **Frame generation by** can be set to it again: the row skipped it
- The performance overlay names Longshot Trinity / Aznracer, so a picture of it says which port it is
- **Output resolution** has two sizes between 1440p and 1800p, 2816x1584 and 2944x1656, between the two presets for a Pro
- The performance overlay's VRAM line (Dev) says what the renderer holds and what is free. It was red at "3.2 of 2.5 GB" in ordinary play, which meant nothing

**Christmas event**
- Hyrule in winter, from PC Longshot's Christmas mod by omgitsgela: snow on the ground, the roofs and the trees, storms that come and go, strings of lights, decorated trees, snowmen, presents, and hats on the Tektites of Kokiri Forest and the child's Death Mountain Trail
- On the Gameplay tab, **Christmas event** has it on December 24 and 25, always, or never. **Snow on the ground**, **Falling snow** and **Lights and decorations** under it can each be turned off
- The first time you visit a place with it on, the ground's snow settles over some seconds: the console makes the shaders for it, once

**Known**
- Arriving somewhere still stops the picture for a moment: a tenth of a second for most, a quarter at the first start
- While a song plays in a busy view, the frame rate can still fall to 54 to 57 for a few seconds
- Settings are for the PS5 Pro. On a base PS5, pick the **PS5** Quality preset: a player with a launch PS5 had 60 fps with a few hiccups on it in v1.5.0, and around 53 on the Pro's

**Upgrading from v0.8.84 or later**
- Build with this version's builder. Close the game, then copy only `eboot.bin` from the folder it made to `/data/homebrew/PPSA99198/` on the PS5, in place of the old one
- The shaders changed. Either tick **Prepare shaders on this computer** before you build (PS5 Pro), then copy `cache/` and `radv-shader-cache/` to `/data/homebrew/PPSA99198/` too, in place of the old ones (a Mac with an M1 Max made them in 9 minutes); or copy nothing more, and the PS5 makes them at its next start, up to an hour
- Your saves (`user/`), buttons, sound, HDR and frame generation stay as they are. If you never changed the picture, it is native 4K now. To go back, choose **PS5 Pro 1440p, 120 FPS** under **Quality preset**, and turn **Frame generation** off if you do not want it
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
