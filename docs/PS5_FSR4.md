# AMD FSR 4 on the PS5

`gpu/vk/vk_fsr4.cpp` runs AMD FSR 4.1.2 Lite (INT8) on the console through `gpu/vk/fsr4/fsr411.{h,cpp}`
(GPL-2.0-or-later, from [beamng-fsr4-linux](https://github.com/Mob1K7105/beamng-fsr4-linux); the PS5 side by
BattleAngelES for PS5_Longshot). It is off unless asked for.

- **On:** `RX_VK_FSR4=1` in `longshot_env.txt`, or in `longshot_env_remote.txt` for Remote Play alone. The Upscaler row
  and its saved value do not change.
- **Its files:** that project's `assets/lite` folder as `fsr4/lite` in the title folder (or `/data/longshottrinity/fsr4/lite`):
  `t1080_m0` for pictures up to 1920x1080, `t2160_m0` up to 3840x2160, `_m1` for Ultra Performance. None are in this
  repository; AMD's notice comes with them there.
- **Without the files, or when it fails:** the Upscaler row's upscaler draws, and the log says why (`vk: AMD FSR 4:`).
- **Cost, measured by its author on a base PS5 at 1920x1080 from 67 %:** 56 MB of images and 80 MB of its own.
