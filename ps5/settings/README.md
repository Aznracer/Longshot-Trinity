# The settings of a PS5 Pro build

The builder puts these two files in the title folder of a PS5 Pro build. They are the setup Trinity is played and measured with, on a
4K TV at 120 Hz: 4K output from a 1440p picture, textures up to 4096, at most 60 fps, and the game's own upscaler.

- `longshot_env.txt`: everything. A line here goes over the game's menu at every start
- `longshot_env_remote.txt`: goes over the other while Remote Play is connected. The output is 1440p, for a 1080p display

**Frame generation and HDR have no line here:** both are off at first and yours to turn on in the game's menu, on the Graphics tab.
Trinity is played with Frame generation on Auto, HDR paper white 200 and HDR peak brightness 1000.

**If you upgrade** and want these settings: back up your own `longshot_env.txt` from `/data/homebrew/PPSA99198`, copy both files
there, and delete `longshot_options.ini` next to it (your menu settings and buttons, which start fresh).

The console takes the largest size and rate the TV has. If the game closes itself in a heavy area, set `RX_VK_TEX_MAX_DIM=2048` first.
