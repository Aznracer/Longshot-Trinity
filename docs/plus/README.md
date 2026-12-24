# PS5 Longshot Plus (`PPSA99198`)

**PlayStation 5 Native Port & Cross-Platform Builder (Windows, Linux & macOS) — `v0.3.6-plus`**

> Longshot Plus's own page, kept as it was at v0.3.6-plus. Longshot Trinity: [README](../../README.md).
> 
> 🌐 **Language / Idioma:** **English (`README.md`)** · [Español (`README_ES.md` — Guía Completa en Español)](README_ES.md)

---

> [!CAUTION]
> **Experimental Build Notice (`v0.3.6-plus`):** The changes applied in this release—including native **120Hz HDMI VideoOut (`sceVideoOut` mode 15)** initialization in `platform_init` —are currently **experimental** and intended for testing on 120Hz-capable displays.

## Credits & Acknowledgments

* **MagicBeanDev:** Core *Longshot* static recompilation engine and Vulkan renderer.
* **HeydeMoura:** PlayStation 5 native port (`PS5_Vulkan` / `RADV`) and cross-platform Builder.
* **Community of Testers & Contributors:** Real-world PS5 testing (Fat, Slim, Pro), telemetry sharing (`crash_trace.txt`), and daily refinements.

---

## Critical Build & Installation Recommendations (`v0.3.6-plus`)

* **PC Rebuild (`v0.3.6-plus`):** Compiling a fresh `PPSA99198` folder from scratch is highly recommended due to updated console executables (`eboot.bin` / `image.bin`), automatic Title ID `.nup` scanning, compute watchdog telemetry, and RDNA 2 subgroup atomic fixes (`#2088`).
* **PS5 Clean Installation:** Overwriting files works, but deleting legacy shader caches (`cache/` and `radv-shader-cache/`) is strongly advised to prevent stale pipelines.

---

## How to Back Up Your Save Data (`user/`) Before Updating

Save data, slots, thumbnails, and settings reside in **`user/`**. Always back up this directory inside `/data/homebrew/PPSA99198/` via FTP (port `2121`) along with `longshot_options.ini` and `fsr4/lite/` before replacing the build.

---

## Automatic `.nup` ROM Discovery & PS5 Folder Structure

Automatic ROM scanning verifies the official *Ocarina of Time* Title ID (`0400486024DEC000`) across priority paths:
1. `/data/longshotplus/roms/` (Primary)
2. `/data/longshot/roms/` (Fallback)
3. `/data/eglantineps5/roms/` (Fallback)
4. `/data/lichii/roms/oot/` (Fallback)

### PS5 Directory Layout Diagram

```text
/data/
├── homebrew/
│   └── PPSA99198/                     <-- Output folder built by PS5 Longshot Plus Builder
│       ├── eboot.bin                  <-- Recompiled main PS5 executable
│       ├── image.bin                  <-- Translated AArch64 game code
│       ├── longshot_env.txt           <-- Memory & performance switches (PS5 Fat / Pro profile)
│       ├── longshot_options.ini       <-- In-game menu settings (created on first save)
│       ├── user/                      <-- ★ YOUR GAME SAVES (ALWAYS BACK UP!)
│       ├── fsr4/lite/                 <-- Optional AMD FSR 4.1.2 Lite INT8 shader weights
│       ├── cache/ & radv-shader-cache/ <-- Auto-regenerated shader caches
│       └── logs/crash_trace.txt       <-- Real-time O_SYNC watchdog & memory telemetry log
└── longshotplus/roms/oot.nup          <-- ★ Your .nup dump (Title ID 0400486024DEC000)
```

---

## Known Gameplay Advisories

* **⚠️ Monster Coliseum:** Currently **not recommended** due to a compute shader (`prog_key=53fcaee4dc45c6ee`) causing GPU hangs after ~30 seconds on RDNA 2.
* **Verified Areas:** Kokiri Forest, Hyrule Field, Lon Lon Ranch, Kakariko, Zora's Domain, Gerudo Valley, and Forest Temple.
* **Memory Safety:** If free memory drops below `220 MiB`, a clean `MEMORY_FLOOR_EXIT` triggers to protect saves; simply relaunch from the home screen.

---

## What's New in `v0.3.6-plus`

* **Exact Handle Staleness & Descriptor Cache Retention (`RX_VK_EXACT_STALE`, `#2343`)**: Tracks individual destroyed or compacted texture IDs (`gone_note`) and validates cached descriptor handles via `texture_still_resolved` instead of globally invalidating every texture handle per frame, reducing CPU spikes during zone transitions and menu closures on PS5.
* **Hardware-Aware `Auto (This PS5)` Preset (`PS5 Fat/Slim` vs `PS5 Pro`)**: Automatically configures **`1280x720` with `35%` sharpness** on **PS5 / PS5 Slim** (preventing memory pressure during extended multi-zone play sessions) and **`1920x1080 (native)` with `30%` sharpness** on **PS5 Pro**, paired with `TV Mode`, `AMD FSR 3.1 / FSR 4`, `Auto` dynamic internal resolution, and `2x` Built-in Frame Generation.
* **Complete Builder Environment Profiles (`ps5/builder/pipeline.py`)**: Embeds `HOS_PS5_ZERO_FIRST=1`, `RX_VK_IMPORT_CHUNK_MB=4`, `RX_VK_IMPORT_SPAN_MB=16`, `RX_VK_EXACT_STALE=1`, and tailored renderer/reserve memory budgets directly into `longshot_env.txt` for both **PS5 / PS5 Slim** (`2560`/`2200 MiB`) and **PS5 Pro** (`3584`/`1600 MiB`).
* **Frozen Zora's Domain Texture & Register Boundary Fix (`#2179`)**: Maps 128-bit global loads straddling the reserved register boundary (`R206–R207` → extended registers `462–463`) in the Ampere-to-Maxwell shader translator (`lower_to_maxwell.h`), eliminating pink and green rock/snow artifacts in Adult Link's frozen Zora's Domain.
* **PS5 Dark Theme Builder UI & Retina macOS Icon (`longshot.icns`)**: Redesigned `ps5/builder/app.py` with a PlayStation 5 dark theme, official logo badge, aligned multi-platform grid layout, bounds-checked step/progress parsing, and automatic Retina `.icns` icon generation from `icon0.png`.
* **4-Platform Cross-Platform Release Matrix**: Native `.app` bundles for **macOS Apple Silicon (`arm64`)** and **macOS Intel (`x64`)** alongside **Linux x64 (AppImage)** and **Windows x64 (Portable ZIP)**, each with standalone SHA-256 checksums.

* **Real-Time Clock (`Show clock` — `Off` / `12h` / `24h`)**: New option in **Gameplay** displaying the local system time in the top-right corner of the internal menu bar and the in-game HUD (automatically padded above the FPS counter when both are top-right).
* **Compute Dispatch `RX_VK_SKIP_CODE` & Stage Code Telemetry**: Extended `RX_VK_SKIP_CODE` (and `RX_VK_SKIP_PROG` stage code logging) to compute dispatches to isolate and diagnose RDNA 2 compute shader hangs (such as Monster Coliseum `prog_key=53fcaee4dc45c6ee`).
* **Enhanced PS5 Pro Profile (`13.2 GiB` Direct Memory)**: Expanded PS5 Pro builder profile (`HOS_PS5_RENDER_MB=3584`, `HOS_PS5_TEX_RESERVE_MB=1800 (base) / 1600 (Pro)`, `RX_VK_EVICT_MIN_UNUSED=60`) for 3.5 GiB renderer budget and sustained 1024-texel texture retention without affecting base PS5 / PS5 Slim stability.
* **Recompiled CPU Signed-Compare Folding (`A64_SUB_V`, `#1871`)**: Folds subtraction overflow flags (`V = N xor (a < b)`) into single host comparisons across ~170,000 signed branch/select sites, reducing CPU overhead and binary size on PS5.
* **RDNA 2 / RADV Compute Atomic Hang Fix (`#2088`)**: Serializes subgroup floating-point atomic add loops.
* **Dedicated ROM Scanner (`/data/longshotplus/roms/`)**: Auto-detects valid `.nup` files.
* **FSR 3.1 Direct Output (`#2085`) & High-FPS Backflip (`#2071`)**: Saves ~1 ms/frame and fixes high-FPS takeoff height.
* **4-Tier Base PS5 Memory Management**: Proactive `zone_boost`, ASTC lock, render target purging, and `MEMORY_FLOOR_EXIT`.
* **Extended Compute Telemetry**: Unbuffered `O_SYNC` logs for `is_compute`, `prog_key`, `free_mem`, and `zone_boost`.
* **Builder Enhancements (`#59`, `#62`, `#63`)**: CLI redirection, low-memory build mode, and PyQt6 fixes.

---

## Download PS5 Longshot Plus Builder (`v0.3.6-plus` Experimental)

Download the installer for your platform from [**Official Releases (`groovy2312/PS5_Longshot_Plus`)**](https://github.com/groovy2312/PS5_Longshot_Plus/releases):

* **Linux (x64):** `PS5LongshotPlusBuilder-v0.3.6-plus-x86_64.AppImage` (`.sha256` included)
* **Windows (x64):** `PS5LongshotPlusBuilder-v0.3.6-plus-windows-x64.zip` (`.sha256` included)
* **macOS (Apple Silicon / Intel):** `PS5LongshotPlusBuilder-v0.3.6-plus-macos-arm64.zip` / `macos-x64.zip`

---

## PS5 Installation & Controls (`PPSA99198`)

1. Build `PPSA99198` on your computer from your own `.nup` dump (`Title ID 0400486024DEC000`, update `v131072`).
2. Transfer `PPSA99198` to `/data/homebrew/PPSA99198/` via FTP (port `2121`) and place your `.nup` at `/data/longshotplus/roms/oot.nup`.
3. **In-Game Menu:** Press **Touchpad Click + Options** together (`L1/R1` switch tabs, `D-Pad` navigates, `Circle` confirms, `Cross` closes).
4. **120Hz HDMI VideoOut:** Automatically configures `sceVideoOut` mode 15 on 120Hz displays at startup (`platform_init`).

---

## License & Repository

* **Repository & Releases:** [https://github.com/groovy2312/PS5_Longshot_Plus](https://github.com/groovy2312/PS5_Longshot_Plus)
* **License:** GNU General Public License v3.0 (`GPL-3.0-or-later`)
