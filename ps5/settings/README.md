# The settings of a PS5 Pro build

Since v1.5.0 the game has its settings itself, and its menu is where you change them: 4K output from a 1440p picture, textures up to 4096, at most 60 fps, and the
game's own upscaler, for a 4K TV at 120 Hz. **Quality preset** at the top of the Graphics tab goes back to them (**PS5 Pro (as shipped)**), or to one for a base PS5, a
1080p display or a sharper 4K picture. Over Remote Play the picture is 1440p, for a 1080p display.

These two files are for trying other values. Every line in them starts with a `#` and does nothing until you take it off:

- `longshot_env.txt`: a line without the `#` goes over the game's setting at each start
- `longshot_env_remote.txt`: goes over the other while Remote Play is connected

**A row you change in the game's menu goes over its line here** from then on. The game keeps the names of those lines in `longshot_env_menu.txt`: delete it, or change
the line, to go by the line again.

**From a version before v1.5.0**, your own `longshot_env.txt` has all its lines without the `#`. It still works, and the menu goes over it. To start clean, back it up
from `/data/homebrew/PPSA99198` and copy both files there.

**Frame generation and HDR have no line here:** both are off at first and yours to turn on in the game's menu, on the Graphics tab.
Trinity is played with Frame generation on Auto, HDR paper white 200 and HDR peak brightness 1000.

If the game closes itself in a heavy area, set `RX_VK_TEX_MAX_DIM=2048` first.
