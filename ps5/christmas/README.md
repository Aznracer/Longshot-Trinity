# The Christmas event

Snow on the ground and in the air, strings of lights, decorated trees, snowmen, presents and hats on the Tektites: the Christmas mod of Longshot PC (`game/mods/christmas`), made by **omgitsgela** and given away
under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). Its models, textures and places are used as they are; how they are drawn on the console is Trinity's own
([`gpu/vk/vk_festive.cpp`](../../gpu/vk/vk_festive.cpp); [`gpu/vk/vk_snow.cpp`](../../gpu/vk/vk_snow.cpp) for the ground's snow). Nothing in it is the game's: `data/rooms.json` says where the maps' rooms are, so that no snow falls in them.

- `christmas.pack.xz`: what the title carries, 14 MB unpacked. The build puts it into `eboot.bin` ([`ps5/pylib/christmas_pack.py`](../pylib/christmas_pack.py)), so a player copies
  nothing more.
- `bake.py`: makes the pack from the mod. It is run by hand, when the mod changes:

```
python3 ps5/christmas/bake.py --mod <Longshot PC's source>/game/mods/christmas
```

In the game's menu, on the Gameplay tab: **Christmas event** is Off, Christmas days (December 24 and 25 by the console's date) or Always, with **Snow on the ground**,
**Falling snow** and **Lights and decorations** under it. In `longshot_options.ini`: `christmas_event=0/1/2`, `christmas_snow_on_the_ground=0/1`, `christmas_falling_snow=0/1/2/3`,
`christmas_lights_and_props=0/1`.

As in the mod: the places and rooms, the storms of each day (one to three in a day of 12 minutes, drawn from the mod's own seed), the maps it snows on, and the welcome at its first
start. Left out: the mod's switch for the game engine's own snowfall, which is off on a PC too, and its two builders for placing lights and props.
