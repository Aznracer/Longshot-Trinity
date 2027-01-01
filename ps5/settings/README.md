# The settings of a PS5 Pro build

Since v1.5.0 the game has its settings itself, and its menu is where you change them. Since v2.0.0 they are native 4K with no upscaler, textures up to 4096, at most 60 fps, HDR and frame
generation off. **Quality preset** at the top of the Graphics tab goes back to them (**PS5 Pro 4K (as shipped)**), or to 1440p with frame generation to 120, or to one for a base PS5, a
1080p display, or a 4K TV with smoother edges. Over Remote Play they are the same, the picture made smaller for its 1080p display.

These two files are for trying other values. Every line in them starts with a `#` and does nothing until you take it off:

- `longshot_env.txt`: a line without the `#` goes over the game's setting at each start
- `longshot_env_remote.txt`: goes over the other while Remote Play is connected

**A row you change in the game's menu goes over its line here** from then on. The game keeps the names of those lines in `longshot_env_menu.txt`: delete it, or change
the line, to go by the line again.

**From a version before v1.5.0**, your own `longshot_env.txt` has all its lines without the `#`. It still works, and the menu goes over it. To start clean, back it up
from `/data/homebrew/PPSA99198` and copy both files there.

**Frame generation and HDR have no line here:** both are off at first and yours to turn on in the game's menu, on the Graphics tab.
The 1440p preset is played with Frame generation on Auto, HDR paper white 200 and HDR peak brightness 1000.

If the game closes itself in a heavy area, set `RX_VK_TEX_MAX_DIM=2048` first.

**The TV goes to 1080p when the game starts** (v2.0.2 on): the PS5 has 120 Hz for some TVs at 1080p alone, and for a 4K one too where **Settings > Screen and Video > Video Output > 4K Video Transfer
Rate** is -1 or -2. Trinity asks for 120 Hz for VRR and frame generation. Without frame generation it now stays at 4K 60 Hz there. `HOS_PS5_KEEP_4K=0` has 120 Hz all the same, and `HOS_PS5_HZ=60` never asks for it.

**On a base PS5** the settings above do not apply: it has less memory for the game. The game's own BC textures are up to 4096 there too, but the ASTC ones, which it has to decode, are up to 512
(built for "PS5 / PS5 Slim") or 1024 (a PS5 Pro build on a base PS5). The Quality presets in the menu change the resolution, not these. To try sharper ones, put these lines in
`longshot_env.txt`, in place of its own `RX_VK_TEX_MAX_DIM` and `RX_VK_TEX_SKIP_MB`. Nobody has tested them on a base PS5 yet; 1536 is what Longshot Oberon plays with there, and its author warns that 2048
once took the whole console down, so do not go higher:

```
RX_VK_TEX_MAX_DIM=1536
RX_VK_TEX_SKIP_MB=16
RX_VK_TEX_GOV=1
RX_VK_TEX_GOV_LOW_MB=500
RX_VK_TEX_GOV_HIGH_MB=800
```
