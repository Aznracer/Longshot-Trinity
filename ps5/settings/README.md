# Settings Trinity is played with

The builder writes a careful `longshot_env.txt`: 1920x1080 and textures up to 1024. These two files are the setup Trinity is
tested with on a PS5 Pro and a 120 Hz 4K TV: 4K output, textures up to 4096, and a 60 fps cap with frame generation filling to
120.

1. Back up the title folder's own `longshot_env.txt` (in `/data/homebrew/PPSA99198`).
2. Copy both files there, `longshot_env.txt` in place of the one there.
3. For HDR, turn it on in the game's menu, or take the `#` off the three HDR lines in the file.

`longshot_env_remote.txt` goes over the other while Remote Play is connected: 1080p output from a 1440p picture.

If the game closes itself in a heavy area, set `RX_VK_TEX_MAX_DIM=2048` first. On a 60 Hz TV, take out `HOS_PS5_HZ=120`.
