# Architecture

Longshot runs the game's Switch 2 code natively on x86-64 Windows and Linux. Its AArch64 code is lifted ahead of time
from your own dump to LLVM IR and compiled with clang. Horizon OS and NVN2 are implemented natively in the host, and the
game's GPU work is replayed on Vulkan. Nothing is emulated at run time.

This page covers how the parts fit together, how a build becomes a game folder, how a frame moves through the parts,
how the renderer accounts for memory and decides per PC, and the rules the code keeps. To build and run it, see
[setup](../setup.md) and [the build](build.md). For switches, see [switches](switches.md). For timing tools, see
[profiling](profiling.md).

## The parts

| Part | Where | What it is |
|---|---|---|
| The builder | [`builder/`](../../../builder) | `longshot-builder`: reads the dump, lays out the image, lifts each guest function to LLVM IR through its mid IR, compiles and links the game and the renderer, writes the game folder ([the builder](builder.md)) |
| The host | [`host/`](../../../host) | Horizon OS: threads, SVCs, memory, file system, HID, audio, display, and NVN2 (`nvn_native.c`) |
| The game | [`game/`](../../../game) | Everything about Ocarina of Time: the hook sites (as data the lift reads) and their callbacks ([hook sites](hooks.md)), the game's features, the mods' loader, its Insert menu rows and its Rust; behind [`game/game.h`](../../../game/game.h) and [`host/game_host.h`](../../../host/game_host.h) ([the game side](#the-game-side)) |
| The game's Rust | [`longshot-rs/`](../../../longshot-rs), [`game/crates/`](../../../game/crates) | The one staticlib the game links (`liblongshot_rs.a`): the game's crates, ported from its C one part at a time |
| The renderer | [`gpu/vk/`](../../../gpu/vk) | The Vulkan back end: replays NVN2 command streams, translates shaders, presents, runs upscalers and frame generation |
| Vendored code | [`third_party/`](../../../third_party), `gpu/vk/eden`, `gpu/vk/sirit` | Eden's SM86 shader recompiler, SDL, ImGui, zstd, libopus, Tracy, the upscaler SDKs' headers. Each part of `third_party/` is checked against its `PROVENANCE.md`; `gpu/vk/eden` and `gpu/vk/sirit` are adapted copies kept in the tree |

At run time the game is one program and one library. The lifted code and the host are linked into `longshot(.exe)`;
the renderer is `longshot_vk.so` / `longshot_vk.dll`, which the host loads:

```mermaid
flowchart TD
    subgraph exe["longshot(.exe)"]
        lifted["the lifted game (gen/'s units):<br/>the game's code, libc, nn::util, NVN2's front end"]
        rt["the runtime (gen/rt): the context, guest memory,<br/>page marks, a64_lookup for indirect calls"]
        host["the host (host/): Horizon OS's SVCs and the HLE<br/>nn:: functions, files, input, audio, NVN2 (nvn_native.c)"]
    end
    vk["the renderer (gpu/vk, longshot_vk.so / .dll):<br/>replays the op stream on Vulkan, translates shaders, presents"]
    lifted <--> rt
    lifted -->|SVCs, HLE calls, NVN2 calls| host
    host -->|game_call, the guest's callbacks| lifted
    host -->|"the op streams at each queue submit (MkwVkHost / MkwVkRenderer)"| vk
```

The lineage: mkw-recomp (Mario Kart World) supplied the first lifter, runtime, NVN2 layer and Vulkan back end, and
Longshot continues [Hookshot](https://git.magicbean.dev/MagicBeanDev/Hookshot). `host/` and `gpu/` stay close to
mkw-recomp so its fixes still apply as a patch, which is why game-specific code goes in new files where possible.

### The game side

`host/` and `gpu/` are the generic Switch: Horizon OS and the NVN2 replay, which know nothing of the game. Everything
about Ocarina of Time is in `game/` ([its README](../../../game/README.md)). The line between them is two headers:

- [`host/game_host.h`](../../../host/game_host.h): what the host gives the game. Guest memory and `Ctx`, calling the
  game's functions (`game_call`), the RomFS and the file readers, logging, the options (`rx_option`), input, the
  frame's clock, the input recordings and the button prompts. `game/` includes it and nothing else of `host/` or
  `gpu/` (bar the lift's runtime, `a64.h`).
- [`game/game.h`](../../../game/game.h): what the game gives the host and the renderer. Its start (`game_init`), the
  frame's hooks, the input hooks, the control bridge's game commands, the Mods and Cheats pages, the performance
  summary, the files mods replace and the game's rows of the Insert menu. With [`game/options.h`](../../../game/options.h), the game's option ids, it is
  all `host/` and `gpu/` include of `game/`. Its names are generic (`game_*`): no file of `host/` or `gpu/` names an
  `oot_` symbol.

`tests/test_game_boundary.py` checks both sides. Each hook is a plain C function; a table of function pointers is used
only where the host keeps one already (the control bridge's `HosControlGame`). The game's C is compiled with the
host's flags into the same game binary; its C++ (`game/*.cpp`) too, with `-std=c++17 -fno-exceptions -fno-rtti`
added, and since the C driver links the game it may use nothing of the C++ runtime (no `new`, `throw`, `typeid` or
the standard library's compiled parts). The game's Rust is linked into it through `longshot-rs`, the one staticlib:
two would each carry Rust's standard library. A player's build compiles no Rust: the release carries a
`liblongshot_rs.a` of the tree's Rust sources for each platform (`builder/crates/build-compile/src/rust.rs`).

### From dump to game folder

`longshot-builder build` runs the whole build ([the build](build.md), [the builder](builder.md)). The stages:

```
.nup ──read (game-files)──▶ exefs/ (the code modules; LZ4 and ZBIC segments decoded)      ┐
  │                         longshot_romfs.idx in the game folder: the romfs read in place  │ on a thread of its own,
  │                                                                                         │ beside the lift and compile
  │  image (image::build): the modules in Eden's layout from 0x80000000 (rtld, main, subsdk*, sdk),
  │  the mods' ExeFS patches written into main, relocated, imports bound, the HLE set hooked
  ▼
image/image.bin + image.json
  │  lift (cfg, sites, edits, lift, passes, llvm): discovery; the hook sites and patches placed as mid IR edits;
  │  each function as mid IR, simplified, written as LLVM IR; units cut by compile cost
  ▼
gen/: units.txt (each lifted_*.ll unit's text made as the compile needs it), table.c, imports.c, image.c, rt/
  │  compile (build-compile): clang -O1 (hot units -O2, never-run units -O0), the host against gen/rt, the renderer;
  │  objects by key; lld
  ▼
longshot(.exe) = lifted game + host/      longshot_vk.so / longshot_vk.dll = gpu/vk, loaded by host/rx_backend.c
  │  finish: the files swapped in; assets from the romfs (texts, prompts, shader list, pipeline lists, icon)
  ▼
the game folder   ──shaders: longshot --prepare-shaders──▶ the shader store and cache/
```

Each stage is cached by exactly what makes it, and the caches outlive a builder release:

| Cache | Where | Keyed by |
|---|---|---|
| The lift | `gen/lift.key`, the lifts' store `<store>/lifts/<key>/` | the lifter's sources, the edits' data, the image, the options, the site tables, the host sources the lift reads, `main.npdm`, the guest profile |
| A lifted unit | `gen/units.txt` | the lifter, the IR options and its functions' keys (each function's instructions, labels, tables, edits, profile counts) |
| An object | the object store `<store>/compile/` | the compiler's identity, the flags, the source's content, every header it read |
| A link | `build/` | what it reads and writes |
| An asset | the work folder | exactly the romfs files and repository assets it is made from |
| The shader caches | the shader cache folder (play's: `<cache>/shaders/<translator stamp>/<driver>/`, [where things are](build.md#where-things-are); else the game folder's `cache/`), the shader store | the shader translator's stamp (its sources' tokens), the drivers and GPUs |

No path, builder version or build-wide option is in a key, so one mod, site or patch change rebuilds only what it
changed, and a new builder release reuses the object store ([the builder](builder.md#the-compile)).

### The mid IR and the hook sites

The lifter does not write C and patch it. Each guest function is built as mid IR (`builder/crates/mir`): blocks of typed
SSA values over the guest state's locations, each instruction's semantics from the Arm ARM (`crates/sem`). Every change
Longshot makes to a function is an edit of that IR, in Rust data (`crates/edits`): each [hook site](hooks.md)'s form,
placed by `crates/sites` from `game/`'s tables, the supported build's patches, and the host's entry hooks of the
SDK's functions. The function builder writes them in as it builds the function, where it knows each instruction's
place, so nothing matches lifted text. The passes then share page marks and remove the guest state's dead reads and
writes, and the LLVM writer syncs the state with the context only where it must: guest memory never aliases the CPU
state, registers are SSA values between the places that need them in memory, flags are values.

### gen/, the runtime and the host

gen/ is the contract between the lift and the compile ([the gen/ folder](builder.md#the-gen-folder)): the units and
`units.txt`, the function table (`table.c`, what `a64_lookup` searches), the import stubs (`imports.c`), the boot
constants `host/hos_main.c` reads (`image.c`), and the runtime in `gen/rt/`, copied from
[`builder/rt`](../../../builder/rt) with the lift's config (`a64_config.h`). The host is compiled with `-I gen/rt`, so the
lifted code and the host share one guest model: the context, guest memory, the page marks, the exclusive monitor, the
setjmp calls, the float helpers ([the runtime](builder.md#the-runtime)).

The host reads the game's romfs through one API, [`host/romfs.h`](../../../host/romfs.h), over the builder's index of
the player's .nup (`host/romfs_index.c`) or a romfs folder ([the romfs, read in place](builder.md#the-romfs-read-in-place)).
At its start the game opens the index beside `image.bin` and checks that the .nup it names is there and is the one it
was built from (its size and its TOC's SHA-256), or stops with `nup_moved`. Then a game's file call
(`host/nn_fs.c`) finds its file in this order:

```mermaid
flowchart TD
    call["the game opens a file of its RomFS (nn_fs.c)"] --> overlay{"HOS_FS_OVERLAY has the file?<br/>(developers)"}
    overlay -->|yes| ovfile["the overlay's file"]
    overlay -->|no| mods{"a mod has the file?<br/>(mods.c)"}
    mods -->|yes| modfile["the mod's file"]
    mods -->|no| damaged{"a texture damaged in this dump,<br/>with a whole stand-in? (oot_damaged_files.c)"}
    damaged -->|yes: the stand-in| api
    damaged -->|no| api["host/romfs.h"]
    api --> where{"an index open?"}
    where -->|no| folder["the romfs folder<br/>(--romfs, or romfs beside the game)"]
    where -->|yes| entry["the file's entry in longshot_romfs.idx:<br/>its offset and size in the .nup"]
    entry -->|stored as it is| inplace["read in place from the .nup, at its offset"]
    entry -->|stored as one zstd frame| copy{"a decoded copy open or kept?"}
    copy -->|yes| reuse["that copy"]
    copy -->|no| decode["decoded whole from the .nup at its open,<br/>kept after its close (256 MB of closed copies,<br/>the least recently used let go first)"]
```

A folder of the RomFS is listed from `romfs.h` with the mods' own entries added.

### The game folder

What the build puts in it is listed in [the builder](builder.md#the-game-folder): the game and the renderer (a folder an
older builder made has them in `bin/`, which the host still reads), `image.bin`, `longshot_romfs.idx`, the
assets and the build's records. It has no `romfs` folder: the game reads the .nup in place, so the .nup must stay where
it was. What the game writes at run time goes in two subfolders, which the host creates (`game/game_layout.c`,
`gpu/vk/vk_paths.h`):

- `cache/`: the program cache (`longshot_programs.bin` and `.idx`), pipeline caches, this PC's pipeline state list
  (`longshot_pipeline_states.bin`) and `longshot_driver_faults.txt`. The caches are made for this translator and GPU, so
  they can be deleted. A game longshot-builder starts for a profile keeps all of them in the shared shader cache folder
  instead (`LONGSHOT_SHADER_CACHE`: `<the builder's cache>/shaders/<translator stamp>/<driver>/`, every build of that
  translator on this driver sharing it; `vk_paths.h` `cache_path`), and its `cache/` holds only what the build put
  there. Deleting the driver faults file sends the programs that crashed the driver's compiler to it again, and
  deleting the state list loses the pipelines this PC's play recorded.
- `logs/`: logs and traces. In a folder the builder organized (its image in `data/image.bin`), it is
  `diagnostics/logs/`, beside the crash records' `diagnostics/bug-reports/`; the host makes `diagnostics/` again when
  it is missing.

The programs' SPIR-V is not in `longshot_programs.bin` but in the player's **shader store** (`gpu/vk/spirv_pack.h`):
`%LOCALAPPDATA%\Longshot\shaders` on Windows, `$XDG_CACHE_HOME/longshot/shaders` (else `~/.cache/longshot/shaders`) on
Linux. Each program's SPIR-V is kept there once, by its content, for every game folder, and a record names its place
and hash: a read gives those words or nothing, whatever is at that place now. Builds with different translators share
nearly all of it (99.6% of programs between a stable and a nightly), so a further build adds about 0.15 GB of records
instead of about 8 GB. The cache file's head names the store, and a cache of a store that is gone starts over. Deleting
the store while no game runs is safe: each game folder prepares again. A store made again is new files put in the old
ones' place, never the old ones cut short, so a game still reading them keeps them (Linux), and while one has them open
they are not replaced (Windows). `longshot-builder` and the launcher keep `LONGSHOT_SHADER_STORE` for the game they start (the
shaders' preparation at the build, the launcher's Play), so the shaders are prepared in the store the game plays with.
The primary program cache records its store's id and folder in `longshot_shader_store_ref.txt`. A
game started directly with no `LONGSHOT_SHADER_STORE` can reopen that store to keep its prepared
programs. The check runs off the startup thread with a 750 ms deadline. If the store is missing,
unreadable, or too slow, the original cache and record stay intact. The game releases their lock
and uses `longshot_programs.fallback.bin` with its own index and lock. It uses the standard store
for the fallback when available and keeps SPIR-V inline otherwise. Later starts can reuse the
fallback until the original store returns. An explicit `LONGSHOT_SHADER_STORE` still selects the
store the builder or player requested. A deleted standard store is recreated, which invalidates
caches that still name its old generation.

When shader preparation opens a shared pack larger than 8 GiB, it can compact it to at most
6 GiB if no other current renderer has it open. Compaction keeps the most recently appended
blobs and verifies their hashes. Existing program caches resolve moved blobs by hash and
retranslate evicted ones as needed. Normal launches don't perform the compaction.

### The host

- **The SDK is replaced at the `nn::` boundary.** `HLE(<mangled name>)` functions in `host/` stand in for the SDK's
  OS-facing functions. The rest of the SDK (libc, `nn::util`, `nn::mem`, NVN2's front end) runs as lifted code. Any
  OS-facing import with no implementation gets a generated stub that logs its first call.
- **Memory** is one reservation of 512 GB (`host/hos.h`). The image sits at `0x80000000`, the heap grows up from 64 GB,
  and address regions grow down from 512 GB. Memory is committed when it is handed out or first touched.
- **Guest threads** run on virtual cores (`HOS_VCORES`, on by default).
- **The game's code stays in memory** (Linux). A guest thread that faults on a page of code the page cache let go waits
  for the disk with its virtual core held, and the threads behind it, the main thread among them, wait too: on a 16 GB
  PC with the game on a hard drive, frames of 100-500 ms while playing. So a host thread at nice 19
  ([`host/code_warm.c`](../../../host/code_warm.c), `HOS_CODE_WARM`) reads a byte of each cached page of the process's
  main executable's mappings every 2 s, and the kernel reclaims other memory first. Its `code:` line in the log, once a minute,
  says how much code it keeps and what a pass costs.
- **Game-specific hooks** are gated on the game's build ID, never matched by guest address alone. For example, MKW's
  hooks check `hos_game_is_mkw`.

### The renderer

- `host/nvn_native.c` implements NVN2 over guest memory in place: objects live wherever the game puts them. Command
  buffers record an op stream (`gpu/render/rx_nvn.h`), and queue submits hand that stream to the back end.
- `gpu/vk` replays it on Vulkan 1.3. Guest pools are imported as host memory and mirrored in VRAM. SM86 programs go
  through Eden's recompiler to SPIR-V, and mesh and task programs use `VK_EXT_mesh_shader` or a compute fallback
  (`RX_VK_MESH_SHADERS`). NVN wrote those programs for 32-lane warps. Where a compute stage can be held to 32 lanes, the
  fallback's warp is the subgroup's, and on RADV it stays the subgroup's on GCN too (RX 400/500 and Vega, 64 lanes
  only), where it compiles and draws right. On AMD's Windows driver on GCN, whose compiler took minutes over each such
  stage, and on Mesa's Intel driver, a 32-invocation stage with no warp operation in a loop has its ballots, votes and
  shuffles go through workgroup memory instead (`device_policy.h` `mesh_shared_warp`, `RX_VK_MESH_SHARED_WARP`).
- Its threads: the game's own, one render thread that replays every command buffer, from 4 cores (where Auto's mode is
  safe; or alone with serial replay at 6 or more cores when only buffer-pool mirrors are absent on integrated GPUs or
  `RX_VK_MIRROR=0`) a recorder thread that makes the driver's calls for it and ends and submits each part the replay hands
  it, and a presenter thread ([threads.md](threads.md)).
- `gpu/vk` is the only renderer. Without a usable Vulkan nothing is drawn, and the log says "no renderer".
- The interface between the host and the renderer is `MkwVkHost` / `MkwVkRenderer` in
  [`gpu/vk/vk_api.h`](../../../gpu/vk/vk_api.h). Any change to it bumps `MKWVK_API_VERSION`, and both binaries are rebuilt
  together: the renderer takes a host of its own version only, so its code never checks a host's version.
- The host publishes small samples that the renderer reads, such as the pointer (`MkwVkPointer`,
  `host/display_pointer.h`) and the frame's jitter (`MkwVkJitter`). Each sits behind a short lock of its own. The
  renderer never calls the window system for them, and no window call runs while one of those locks is held.

Why Vulkan: the game draws its detailed geometry with NVN2 task and mesh programs, which `VK_EXT_mesh_shader` runs as
they are. `VK_EXT_external_memory_host` lets the GPU use the game's pools in place instead of through copies, SPIR-V
comes straight from Eden's IR, and descriptors are bindless like NVN's own pools. The renderer is a library of its own
(`longshot_vk.dll`, `longshot_vk.so`), loaded by `host/rx_backend.c`. Where its code comes from is in
[`gpu/PROVENANCE.md`](../../../gpu/PROVENANCE.md).

## The frame pipeline

With the render thread on (Threaded rendering, `RX_VK_ASYNC`), a frame passes through four stages. In order: the game's
threads, the render thread (`replay_thread_main` in `vk_replay.cpp`), the presenter thread if it is on, and the GPU.

Notation: `P(k)` is present k, `S(k)` is the main thread's CPU signal for frame k, and `G(k)` is when the GPU finishes
frame k.

1. The main thread and its Presentation Thread hand over frame k's submits (`submit_q`: a capture of the pages
   written, then a job). The game's queues stop at an `nvnCommandBufferWaitEvent` on an event the CPU signals, so
   nothing can be recorded yet.
2. The Presentation Thread calls the present. It is held until `S(k)`.
3. The main thread runs **the game's frame wait**: `nvnSyncWait`, with no timeout, on the previous present's fence. The
   wait ends at `G(k-1)`.
4. The main thread signals `S(k)` (`nvnEventSignal`), with a capture of what was written since the submits.
5. `P(k)` is handed over (`RX_VK_PRESENT_AFTER_SIGNAL`, on). The render thread replays jobs as they come: the submits'
   memory work, then the signal's job, which records the frame's draws in parts and submits each part when it ends: a
   part ends at the first place the game has ended its render pass from `RX_VK_PART_MIN` (120) draws on (a submission's
   first from `RX_VK_PART_FIRST`, 32), and at `RX_VK_PART_MAX` (512) at most ([threads.md](threads.md)). Where the GPU
   sets the pace, a part also ends as soon as the GPU is nearly through with what it has, by the last frame's times
   (`RX_VK_PART_PLAN`, on on the PS5: [`part_plan.h`](../../../gpu/vk/part_plan.h), after Longshot Oberon). With **the
   frame gate** (`RX_VK_FRAME_GATE=1`, a test) it starts frame k's jobs only once `P(k)` is handed over: whole frames.
6. The present's job records the copy into the window and calls `vkQueuePresentKHR`. On Linux, NVIDIA's driver holds
   that call until the copy is done.
7. Meanwhile the game's threads build the next frame. Each readback (`nvnBufferInvalidateMappedRange`) waits for the
   part that writes its range back.

So a frame is a ring: `G(k-1)` releases the frame wait, the signal follows, the render thread records frame k, and the
GPU runs it until `G(k)`. Nothing of frame k can be recorded before `S(k)`, and `S(k)` follows the frame wait.

### The waits

| Wait | Where | Why |
|---|---|---|
| The game's frame wait | the game | It keeps the game at most one frame ahead of the GPU. It also puts each read of GPU results (the exposure meter, the culling tables) one frame after its frame, and guards the per-frame memory the game fills in turn |
| The present after the signal (`RX_VK_PRESENT_AFTER_SIGNAL`, on with the render thread) | `vk_replay.cpp` | Present k is handed over after `S(k)`, once the game has written the frame's data; at most `RX_VK_FRAME_GATE_MS` (1000) |
| The frame gate (`gate_ready`, `RX_VK_FRAME_GATE=1`, off: a test) | `vk_replay.cpp` | Whole frames: a frame's jobs start at its present. Jobs a game thread waits on go through at once (`gate_upto`), and so does any job held past `RX_VK_FRAME_GATE_MS` (1000) with no present behind it. Off, jobs replay as they come |
| One present ahead (`RX_VK_PRESENTS_AHEAD`, 1) | `vk_replay.cpp` | Present k+1 is not accepted until present k is replayed |
| The present | the driver | NVIDIA on Linux returns when the frame's GPU work is done; other drivers return at once. `RX_VK_PRESENT_THREAD=1` (off) moves the present to a thread and queue of its own |

### What does not shorten the frame

The GPU idles at the start of each frame while the render thread records, and this is a property of the design, not
something to tune away. These have all been measured and do not help:

- **Recording faster at the end of the frame.** The GPU is behind by then, so the time saved goes to the present's wait.
- **Feeding the GPU sooner at the frame's start.** The idle time moves to mid-frame instead.
- **More presents ahead, or the presenter thread alone.** Frame k+1's draws still wait for `S(k+1)`.
- **Recording ahead of the signal.** The game writes per-frame data just before every signal, so a
  frame's first part is never final early.
- **Answering the frame wait early, and nothing more.** The frame's last recording both reads and writes the game's memory, so the only
  earlier answer is two frames ahead, and that made shadows flicker. What does work is answering it early and waiting the rest
  right after the signal: [the console's order](#the-consoles-order).

The way to a shorter frame is recording the geometry passes faster, because that is where the GPU outruns the render
thread.

### The console's order

On a PS5 Pro (Longshot Trinity, `RX_VK_CONSOLE_ORDER`, on there; from Longshot Oberon 4.5.0) the frame wait ends once `F(k-1)` is
recorded and the GPU has only that frame's tail left, when `S(k)` is still to come, and the main thread waits for `G(k-1)` right after
`S(k)` instead ([`console_order.h`](../../../gpu/vk/console_order.h)). The render thread records frame k meanwhile, and the main thread
starts frame k+1 with frame k-1 done on the GPU, as on the console: nothing runs further ahead than there.

The tail is what comes after the frame's last work that reads the game's memory where it lies: the passes over the whole picture, the
interface, the present. Where it begins is taken from the frame before, and a part of the submission ends right there (`co_tail_split`).
From then on each bind of the game's memory is a copy in the recording's stream (`memory_co_bind`), with the bytes as they were submitted.
What cannot be a copy is noted by its part (`memory_co_in_place`): a program that follows pointers, a storage buffer that is written and that
the CPU writes too, a range the GPU wrote, a large one. The frame wait ends only past the last such part, so a tail begun too early costs
time and no picture.

Before the tail, most of the scene binds the game's memory where it lies. But the game changes some of its blocks as soon as it has handed frame
k over, with frame k-1 still on the GPU here (on the console the GPU has passed those draws by then), and far rocks went black for a frame. Those
pages are learned at `S(k)` (`memory_co_window`), and a bind that touches one is a copy as well. Its bytes are the ones captured at the submit,
unless they differ from what lies there now and a program has written there lately (`RecentPages`): a capture does not have those, culled foliage's
counts and records among them, and the draw reads them where they lie. `vk: the console's order, before the tail` counts both kinds.

What the main thread does between its wait and `S(k)`:

- **Its reads of GPU results** wait for the part that wrote the range, not for the frame (`co_read`). A result of the frame in
  flight is read as it is. With `HOS_GPU_RESULTS=1` three of them take the frame before's instead, through the `wait.*` hook sites
  ([`oot_gpu_results.c`](../../../game/oot_gpu_results.c)): the visible counts, the exposure's sums, and the sky light's block, which
  the GPU resets itself.
- **Its writes** are under nothing the GPU still reads.

`vk: the console's order` says how often it was let on, what it waited for before and after the signal, and which reads waited;
`vk: the console's order, a frame's tail` says how many draws and dispatches the tail has, and which work is the last before it: the one to look at for a
longer tail. `nvn: the console's order` names the reads by their place in the game. `HOS_AB=RX_VK_CONSOLE_ORDER=0` measures it against the plain
wait within one run.

### A frame begun before the signal

In the console's order the render thread has a frame's commands in hand 4 to 5 ms before the main thread signals the event they wait for, and the
graphics chip then waited as long for the first parts of the frame. `RX_VK_EARLY_START` ([`early_start.h`](../../../gpu/vk/early_start.h)) goes on past the
wait: `replay_thread_main` begins the frame once it has as many submissions as the last ones had (`early_start_due`), into one part that is handed to nobody.
The jobs that come meanwhile are looked at between two draws; the signal's takes its capture, the account is settled, and the part ends at the next draw.

Nothing is guessed about what the GPU reads where it lies: it reads that after the signal, as before. The rest is kept account of. Copies are made again
where their pages changed. What the recording writes into the game's memory on the CPU, and the marks of the GPU's writes that the game's reads are timed by,
are kept back until the signal. The words the recording itself goes by (texture handles, a dispatch's size, conditions) are compared: one that
changed was gone by wrongly for that frame, some two frames in a thousand on v0.8.100's run. Too many of those, or signals that do not come, and it rests for
a minute.

Before the signal the graphics chip may still write results of the frame before that this one reads on the CPU, uniform blocks above all. v0.9.0 waited for
them, once a frame: 3.7 of the 4.6 ms won. Such a copy is now made of what is there and made again at the signal (`read_for_copy`); a word is gone by as it is, with
the stream's own updates over it, and compared at the signal (`read_for_word`). A page whose word was another one by then is waited for from there on.
The read that made the wait was a third one, which v0.9.1's log named: `pointer_table` (vk_bank.cpp) searches every small storage buffer a mesh or compute
program has bound for pointers, and OoT's mesh draws keep the GPU's own counters in one. It binds the pools the pointers lie in, so what is compared at the signal
is the pool each word points into, not the word. That file is part of the shaders' stamp and says nothing of what it reads for: a read that names no purpose and is
at most 256 bytes is taken for its (`early_scan_asks`).

A frame that is recorded whole before its signal goes to the graphics chip as one part, and the game's main thread waits for the end of the frame before it in the console's order: for some
10 ms then, where the tail alone is 1 to 2. That makes the next signal late too, and the next frame whole again. It is what held songs at 44 to 51 fps (v1.5.1's long run: in the songs that fell 49 to
277 of 600 frames had been let on at their tail, in those that did not 383 to 448). So a recording that reaches the frame's tail without the signal stops there for it (v2.0.0, `RX_VK_EARLY_TAIL`,
`TailWait`), 10 ms at most, and not at all for 2 seconds after three waits for nothing (twice as long each time again, up to 32, until one is answered). And the account finds the writes a read goes over by the 64-byte lines they lie in, where it went through all
of them for every read: 7.7 ms of a song's frame, 0.2 now.

`vk: an early start` says how much earlier the frames begin and what was put right; `what went wrong` counts the frames with a changed word.
`HOS_AB=RX_VK_EARLY_START=0` measures it within one run. `tests/test_early_start.py` compares the account with a recording made after the signal, and
runs the render thread's side against a small model of a late game.

### Draws in a row

Most plain draws follow one of the same program in the same pass, and little changes between the two: a uniform buffer, a vertex stream, the index
buffer, sometimes a texture. `RX_VK_DRAW_RUNS` ([`draw_runs.h`](../../../gpu/vk/draw_runs.h), after Longshot Oberon) sends such a draw a short way:
it looks up what each descriptor is once per program, compares the state with the last draw's, and binds only what differs. `draw()` keeps how each
whole draw was made (`DrawRun`: its program, state, pipeline, descriptors and what those were made from), up to 1,024 of them, and tries the short way
first. A draw like the last one goes on from it. One like an earlier draw of the pass jumps back to what was kept for that one: its pipeline, state,
constants and all its descriptors are bound again, with what changed since brought up to date by the same code. A program with more descriptors than can be
pushed gets a set from the recording's pool. A draw may read a target of its pass that it does not write, where `draw_hazards` has nothing to say for it.
One like a draw of an earlier pass or frame takes that one's way too, once what hung on the pass is asked again with the functions the whole way asks
(`run_renew`): the program and pipeline, every texture, which targets it reads and writes, how the depth is held. In the frame's tail every buffer is
asked for anew. A pass's first draw takes its way too (mode 10): what it reads is looked up, then the pass begins as `draw()` begins it (`run_open`: `draw_hazards`,
the depth textures it reads, `begin_pass`), then it is bound whole. Anything else it does not know (a stand-in for a texture, a temporal upscaler) goes the whole
way, and the log says how many went for which reason.

It checks itself: the first 2,000 draws of a kind (a jump is a kind of its own, and so are one to an earlier pass's way, one in the tail and a pass's first), the first 16 of a
program, and one in 64 after that (one in 256, 1,024 and 4,096 once 5,000, 20,000 and 200,000 were equal) go the whole way too, and what the short way would have bound is
compared with what was. The two look one after the other, so a buffer that differs is asked for a third time: what was written, or bound as another buffer over the same memory,
in between counts for neither. The third difference among 1,000 turns that kind of draw off for the session, the third of a program where one in 500 of its own differed that
program alone; each has a line in the log. (The third of a session did until v1.4.5. Its first long session came to it after 40,252 equal ones, and Kokiri Forest's 1,400 draws of
that kind went the whole way from there on: 56.5 fps where the version before had 57.7.)
`vk: draws in a row` says how many draws a frame go which way, and why. `tests/test_draw_runs.py` compares it with draws made from nothing.

A state is a way of its own only where it says something of the draw: how a target that is not bound would be blended or masked, which a pass with more of them leaves behind,
does not make another. A full book gives back the quarter drawn longest ago (`RunBook::give_back`); `what was new of the ways kept` in the log says what still makes new ones.

A way that is kept is about 5 KB, and up to 1,024 are, more than the caches hold. A play profile of a PS5 Pro at the entrance of Kokiri Forest (v1.4.2, 4,200 draws a
frame) had 11 % of the render thread's time in looking for one: each step through the ways of a program read the way itself, cold. The list is numbers now, side by
side ([`draw_runs.h`](../../../gpu/vk/draw_runs.h), `RunBook`), and a way is read once it is the one. Where it lies is noted by its program and the targets
bound (`run_places`), so that the second thread (`RX_VK_DRAW_AHEAD`) can ask for its lines some draws ahead, on a core that shares its last cache with the render
thread's. A place decides nothing: it only says which lines to fetch.

Tables of textures go the short way too (mode 9). What lights shine on has a table of 64 textures, the lights' shadow maps, which its pixels index. The whole way evaluates
the table's program for each light and looks 64 handles up at every draw, and they are the same for everything that is lit. So a table is asked for once while nothing it is
read from changed (`run_table_now`), its textures are looked up once a pass and submission (`run_table_ready`), and all the ways that have it share it.
`vk: draws in a row, the programs that went the whole way most` names what is left.

`RX_VK_DRAW_QUICK` covers smaller steps of every draw: the words the shaders' constants are read from
([`quick_words.h`](../../../gpu/vk/quick_words.h)), texture handles ([`handle_eval.h`](../../../gpu/vk/handle_eval.h)), and the descriptor push made as
one block of bytes. `HOS_AB` can flip both switches within one run.

### Dispatches in a row

The renderer had a barrier before each dispatch that came after other work, and outdoors 136 of 147 a frame came right after another dispatch. The GPU runs dry at each. The console
orders no dispatch after another, and the game says where it needs that. So a dispatch of the same program as the one right before it goes on beside it (`RX_VK_DISPATCH_RUNS`,
[`dispatch_runs.h`](../../../gpu/vk/dispatch_runs.h)): with no barrier of the game's and nothing else recorded between the two, and where both write buffers alone.
`vk: dispatches in a row` says how many do. `tests/test_dispatch_runs.py` checks the rule.

### Programs read ahead of their loads

A compute program's kept translations are all read at the game's create call, and some have dozens, one for each set of answers their textures gave. A song in v1.4.4's log waited
30 ms for such a load. So once the game runs and nothing else is being loaded, a thread reads the programs with the most kept variants (`RX_VK_LOAD_AHEAD`, `lights_reader` in
[`vk_programs.cpp`](../../../gpu/vk/vk_programs.cpp)), those that earlier sessions dispatched first. Their load takes what was read; one that comes earlier reads its own, as before.

### What the log counts

Every 600 presents, `vk: frame overlap (600 presents)` gives the GPU's idle time and upload time per frame, measured with GPU
timestamps. It splits them into the time before the frame's first recording with a draw and the time after. A second
line, `vk: frame overlap, by place`, gives a pair for each of the 2nd to 12th recordings, so you can see where in the
frame the GPU waited (`gpu/vk/frame_overlap.h`). The `vk: frame ahead` lines count what arrived with the signal.

## Memory budget

[`gpu/vk/mem_account.h`](../../../gpu/vk/mem_account.h) is the one place where the renderer's roughly twenty memory pools
meet. Each pool reports what it holds. One log line sums them beside the driver's count, and one arbiter asks the pools
for memory back when the card is nearly full. `tests/test_mem_account.py` checks it.

### How much of a PS5's GPU works

The driver describes one GPU for both consoles, a base PS5's with 36 compute units; a Pro has 60. The masks that say which units take pixels and vertices would keep pixels
to 32 of them by that description, but they are sent as 0 (the winsys never sets `spi_cu_en`), which the hardware is said to ignore. What it does is measured, not
read off: `RX_VK_UNITS_TEST` ([`gpu_units.h`](../../../gpu/vk/gpu_units.h)) times the same arithmetic in compute and in pixel shaders once at the start, and
`vk: the GPU's own speed` says how many units' worth each did. A Pro's answer: compute shaders all 60, and pixel shaders too (v1.4.7). They seemed to do half as much until then
(v1.4.4 to v1.4.6): that was the test's own doing.

The units are not idle, though. `vk: the GPU's units` says which SIMDs ran the waves (`gl_CoreIDARM`, the console's own number for them by `ps5/mesa-patches/0007`), how many there
were at once, with how many lanes at work, and the GPU's own clock meanwhile. Pixel shaders' waves ran on all 120 SIMDs of a Pro alike (v1.4.5), as many at once as compute shaders',
and each still did half as much; eight ways to deal the screen out to the shader arrays changed nothing, and are gone again. So the next question is what holds a wave up (v1.4.6): both
kinds are timed in waves of 64 and of 32 lanes, with instructions of eight bytes and of four.

A test build (`host/test_build.h`) also looks at itself in play, so that an ordinary run says what the next version needs to know. Where two counts of 120 presents in a row had
3,400 draws a frame or more, 600 presents are timed by pass and 600 more by program ([`pass_timing_self.h`](../../../gpu/vk/pass_timing_self.h)), as often as `TRINITY_TEST_LOOKS`
says (it costs the render thread some 2 ms a frame) and only for more than the look before; draws go the short way meanwhile, so what is timed is what is played. In frames of 3,700 draws the render thread is sampled every millisecond for 30 s
(`HOS_PS5_SAMPLE=self`; `TRINITY_TEST_SAMPLES` 0: not in this build). `vk: the render thread's core runs at` is its real clock ([`core_clock.h`](../../../gpu/vk/core_clock.h)). And a thread looks every 4 ms whether the game's main
thread stands: a stand of 25 ms or more has a line with the game's code it waits in, who was on the game's cores meanwhile, and the files read
([`stand_watch.h`](../../../host/stand_watch.h)). `ps5/tools/trinity_run.py` puts all of it into its summary. A release has each of them off.

What cannot be worked out is tried, in play and in turn, there and back, so that a view that gets heavier weighs on each way alike (v1.4.9):
[`network_trial.h`](../../../gpu/vk/network_trial.h) (`RX_VK_NETWORK_TRIAL`) times the game's upscaler two ways and compares pictures made both ways, and the new way's with itself.

Where the renderer's threads run was tried so as well (v1.4.9, v1.5.0). The console's last cache is in two halves, one of logical processors 0 to 7 and one of 8 to 12, and the render thread
waits for memory half of its time. With the render thread, the thread that prepares its draws and the recorder alone in the second half, 1,000 draws took the render thread 3.87 ms where
they took 4.28, and 15.7 % of the frames came late where 21.5 % did. That is the layout in play since v1.6.0 ([`play_cores.h`](../../../gpu/vk/play_cores.h), `RX_VK_PLAY_CORES`); while the game
loads, its threads have every core but the render thread's.

A warp song reads the next place while this one is still drawn, and in Kakariko it took the frame rate to 40 to 50 for two seconds. The game's own signal that a frame's data is there comes some 14 ms after the
renderer could have begun, where it is 1 to 2 ms else; the frame is recorded by then (`RX_VK_EARLY_START`) and goes to the GPU as one. Its decompressing on a core of its own (`kReading`, `RX_VK_PLAY_CORES=2`)
was tried in turn with the layout of play and is no better: 7.8 % of the frames late and 8.4 %.

The virtual cores are a part of it (v1.5.1, `HOS_VCORE_KEEP`, `host/vcore_keep.h`). The game ties its loading threads to core 1, where `ModuleSystemWorker1` and `BaseProcExecutor1` live too, and the frame waits for
those at each of its job systems' steps. Windows of 600 frames in which the threads waited 500 to 900 ms for a core have 1 or 2 late frames, those with 4 to 7 s have 8 to 29. A core that a frame's worker leaves for a block stays free for 250 us for it, and the worker looks for a core it has asked for for 20 us before it sleeps. In turn with the cores given out as before
(`HOS_VCORE_KEEP=2`, `gpu/vk/keep_trial.h`), 2 of 144 frames of two songs were late, and 25 of 216 as before. The rest of play had no difference, turns after an arrival included, and there the loading threads
only wait longer. So a core is kept while the game reads the next place, and not else: the lowest two seconds of three songs were 58.0 fps in one run then, and 44 to 51 in the next. A test build says what the game does while its word is late (`host/late_signal.h`).

The turns are the textures'. The game's main thread stands at the end of the frame before last then (`nvnSyncWait`), and the render thread is what is late: a turn on Epona brings 100 to 500 textures back in one
frame, 40 to 100 MB, and putting their block-linear rows in order at some 7 GB a second is nearly all that an upload takes of it, 9 ms of a frame of 23. Three threads do that beside it (v1.5.1,
[`texel_pool.h`](../../../gpu/vk/texel_pool.h), `RX_VK_TEXEL_THREADS`), into the staging memory that the recorded copies read. What is not done when the frame's commands are sent, the render thread finishes or
waits for (37 ms in all for 2.5 GB in a run of four minutes): the GPU never reads a texel that is not there, and the game's memory is read before the submission whose end lets the game change it, as before.
In an arrival's longest frames 100 MB of uploads take the render thread 9.8 ms, 15.7 before.

A movie's pictures are decoded up to eight ahead by a thread of the decoder's own (`host/nn_video.c`, `HOS_VIDEO_AHEAD`), so a picture that takes longer than a frame to decode is not one that is missed.

### The picture to the screen

An SDR picture went to an HDR10 screen in three steps, each over the whole screen: scaled and sharpened into an RGBA8 image (`fg_scale.comp`), expanded to HDR10 into an RGB10A2 one
(`hdr_encode.comp`), copied into the screen's. At 4K that is 33 MB written or read again five times for a picture shown, and with frame generation at 120 Hz two are shown for a frame of the game. The
passes' timing does not hold it, since the present has a command buffer of its own; `vk: frame overlap` had it as idle time, 1.0 to 1.7 ms a frame.

`framegen_present_hdr` (v1.5.0, `RX_VK_PRESENT_ONE`) does it in one: `fg_scale.comp` compiled with `FG_SCALE_HDR` scales, sharpens, smooths the steps of even areas (`RX_VK_HDR_DEBAND`), expands ([`hdr_expand.glsl`](../../../gpu/vk/shaders/hdr_expand.glsl),
`hdr_encode.comp`'s own words) and stores into the swapchain's image, which the console's driver makes in the same tiles with storage usage or without. The menu's overlays are drawn over it as
before. The game's own HDR picture, black bars, the colour vision correction, ultrawide's menu sides, the split view and a CRT filter keep the three steps, and so does a swapchain that is
refused with storage usage. `tests/test_present_one.py` runs both ways on a software Vulkan device: with the picture between the steps kept in floats they are the same to 1 of 1,023 steps;
what differs from the three steps as they were is their 8 bits in between, up to 38 steps in the darkest tones.

[`end_times.h`](../../../gpu/vk/end_times.h) (`RX_VK_END_TIMES`, on in a test build) times frame generation and each picture's way to the screen all the time, by two time stamps each, and tries the
two ways in turn for 8 s.

### The game's upscaler, two sums at a time

The game's own upscaler is a network: program `9dc98871eb7fc101` over the whole 2560x1440, 3.0 to 3.1 ms of every frame on a PS5 Pro, the longest single piece of it. Most of
that is one matrix multiply, called many times, which the translator writes with 64 f32 multiply-adds a lane (`mma_software.h`). The chip has no f16 dot product, but it has `v_pk_fma_f16`, two f16
multiply-adds in one instruction. [`mma_packed.h`](../../../gpu/vk/mma_packed.h) rewrites that one function in the finished SPIR-V: 102 vector instructions become 51. It is a
pass over the program's code and not a form of the translator's, because the translator's sources are in the shader stamp and a change there has every player make every shader again.
At start the device runs the rewritten multiply on 32,768 sums and compares them with the exact ones (`vk_coopmat.cpp` `try_packed`); in play a worker makes the second pipeline
(`packed_network_make`), and the dispatch binds it once it is there. A sum is rounded at each step instead of every eight, so it is about twice as far from the exact one as before,
0.67 of an f16 rounding on average against 0.33 (`tests/test_mma_packed.py`). `RX_VK_MMA_PACKED=0` keeps the old one.

### What a barrier asks of a PS5's driver

The console's driver turns a barrier into the caches it empties, by the kinds of access that are named: any write named as the source throws the whole second cache (4 MB) away,
and a target's access flushes the targets' caches. A full barrier names everything, and Hyrule Field has some 370 of them a frame. So a barrier asks only for what the commands
before it can have left behind (`RX_VK_BARRIER_LEAN`, [`barrier_lean.h`](../../../gpu/vk/barrier_lean.h), after Longshot Oberon): each command that writes by another way than a
shader notes it (`vk_work.h`), and a barrier with none of those before it keeps the second cache, which shaders share. It waits for the same work as before.

### How long textures stay on a PS5

The console has one memory for everything, so the textures' budget there is less a size than a wait ([`evict_slide.h`](../../../gpu/vk/evict_slide.h)):
a texture nothing uses goes after 2 seconds with only the reserve (`HOS_PS5_TEX_RESERVE_MB`) free, and after 10 with 512 MB more.
From 1.44 GB free on it stays 5 seconds longer, less down to 1.25, if the memory is not falling (v1.5.1, `RX_VK_EVICT_CALM_PRESENTS`): of 31,000 let go in eight minutes of rides and warps,
7,500 were back within 5 seconds. With it, on a like route, 600 of 10,800 were, and some 130 MB more are held.

What the game gives back comes back in 64 KB units, which are kept for its next commits: 256 MB of them at most, 64 with less than 1 GB free ([`win32_ps5.c`](../../../host/ps5/win32_ps5.c)
`kept_trim`). The rest goes to the console in aligned runs of 1 to 4 MB, because the driver takes nothing under 2. After many warps there are hardly any such runs left: 450 to 530 MB were kept
through the second half of a run of twenty minutes, its tightest moments included. The runtime's own heap has a use for short runs, and took 650 MB from the console in that time. So up to 96 MB of them are on
the list its next segments are made of (v2.0.0, `kept_to_pieces`, `HOS_PS5_KEPT_PIECES_MB`), and more as it takes them. `direct_room_now` counts none of that as free: a texture can't have it.

The render targets' memory is in blocks by size for the same reason: a small one that stays keeps the whole block it lies in. Up to 8 MB apart from the large (`RX_VK_TARGET_SPLIT_MB`), and up to 1 MB
apart from those, in blocks of 4 MB (v2.0.0, `RX_VK_TARGET_TINY_KB`): the small ones' blocks had held 224 to 288 MB for 51 to 150 MB of images. A test build says who holds the heap and the
graphics chip's buffers ([`heap_who.h`](../../../gpu/vk/heap_who.h)).

Its first look, 22 minutes into a session, found three things of the driver's ([`0008-kept-once.patch`](../../../ps5/mesa-patches/0008-kept-once.patch)). The pipeline cache's file, 270 MB, was in memory
whole, and the session had asked for 75 MB of it: its entries stay in the file now, each read when a pipeline asks for it ([`pcache_entries.h`](../../../gpu/vk/pcache_entries.h), `RX_VK_PCACHE_ENTRIES`), with
a mark of its bytes, so that one that is not what it was is a miss and not a wrong shader (v2.0.0's second test still held all of it: the console gives no second descriptor of an open file, so the file is opened
again). Every shader's code was there twice, the graphics chip's and a copy for the day a cache is written: 142 MB. And
a stream of commands kept the largest buffer it ever had: 115 MB in all.

**The Christmas event** (`christmas_event`; [`vk_festive.cpp`](../../../gpu/vk/vk_festive.cpp), [`ps5/christmas`](../../../ps5/christmas/README.md)) is drawn over the picture the
gameplay upscale wrote and before the game's HUD (`finish_upscale_picture`), so the network never sees snow that has no motion of the game's. The scene is found as the temporal
upscalers find it, by a draw into the scene's colour with a camera block of its size, but only those few words are read on the CPU: the shaders read the camera itself where the game
has it. Everything that stands in a map comes from one buffer made of the pack; the snow is a function of the time, the flake's number and the eye's place, wrapped into a box round the
camera, so nothing is kept from frame to frame. It goes into a layer of twice the picture's size (at most 5120 x 2880), hidden by the scene's depth in the fragment shader with the
jitter taken into account, and one dispatch lays it over the picture and measures the picture's brightness, which the next frame's props are lit by. The layer and the pack's buffers
take some 135 MB while it is on, and are given back ten seconds after it is off. `tests/test_festive.py` checks the pack and what it goes by.

Its snow on the ground ([`vk_snow.cpp`](../../../gpu/vk/vk_snow.cpp), [`draw_snow.h`](../../../gpu/vk/draw_snow.h)) is PC Longshot's coat: a lit program's fragment stage with its base colour,
roughness, normal and ambient turned to the snow's where the surface faces the sky ([`coat_spirv.h`](../../../gpu/vk/coat_spirv.h)), so the snow takes the scene's own sun, shadows and lamps. The PC
makes a variant of the program; here it is one more pipeline of the draw's own entry, with the same state and descriptors and one set more, so the draws in a row stay in their row. Two
workers make them while the game draws with its own, and the driver's cache keeps them. The set has the camera's block, made on the graphics chip from the game's own one at the frame's
first such draw (`snow_block.comp`), a small noise, and the shelter map: what is over each square metre of the 128 around the camera, and the water
([`snow_shelter.h`](../../../gpu/vk/snow_shelter.h)). The game's own collision says so: its physics' thread looks straight down at some places after each step, for at most 150 us
([`oot_snow.c`](../../../game/oot_snow.c), the hooks `physics.stepped` and `physics.steppedOther`, off until the event is on). `tests/test_snow.py` runs the map, the patch and the rest that needs no
console.

The 2.5 to 3 GB that are free in play are not to spare: a warp takes 1 to 2 GB of them within two seconds. v0.8.96 kept unused textures for minutes
in that room, and each warp then ran short: the governor (`RX_VK_TEX_GOV`) had the new area's textures made at 128 texels, and at their own size
seconds later. So the area behind goes before the new one comes: in a load's black frames, or as soon as the new area shows by its textures, when
less than `RX_VK_LOAD_ROOM_MB` (2560) is free.

One image of the area behind did not go: the far shadows' 12288 x 12288 depth, 288 MB. The GPU drew it, so its image is its only copy, and such a one stays for
600 presents unused. Every map but Hyrule Field draws it anew as it loads; Hyrule Field never touches it, and its textures came in while the 288 MB lay there. The
free memory does not tell a new map from a cutscene on the same one, so the game's own name of the map does ([`map_left.h`](../../../gpu/vk/map_left.h)): once it
is another, an image of 256 MB or more last used before that goes (`RX_VK_MAP_LEFT=0`: it stays).

The governor makes a texture small by where the free memory will be: a second ahead, 300 ms ahead from half way between its lines up (`RX_VK_TEX_GOV_FAR_MB`). A
warp's fall of 1.5 GB a second lasts half a second, so the longer look saw the floor where the memory never went: 17 of the 33 times the textures went small in three
runs. The longer look now has what nothing uses let go first.

What the renderer may hold in all (`HOS_PS5_RENDER_MB`, 2560) is under what it holds in play, on purpose: "VRAM critical" in the log is its usual
state there. It keeps drawn textures the game has left for 600 presents, not 3,600, and has the textures' blocks compacted every 120 presents. With
4,608 MB allowed (v0.8.96 and v0.8.97) 400 MB more of old render targets stayed, a third of the compactions ran, and 550 to 780 MiB were left free
after a warp.

### Imports on a PS5

The renderer reads the game's memory where it lies: a pool the game binds from is imported (`VK_EXT_external_memory_host`), and one not bound for 600
recordings (half a second) is let go, so that its zeros can go back to the console. The import itself was the cost: the driver changed the protection of
every page of it, 18 ms for 240 MiB, on the render thread. The guest window's mappings have the GPU's access from the start, so the driver asks
`hos_ps5_gpu_reaches` first (`host/ps5/win32_ps5.c`, `ps5/mesa-patches/0006-import-access.patch`) and leaves such a range as it is. Anything that changes a
protection in the window must keep `GPU_RW`. `HOS_PS5_GPU_GRANT=1` grants at each import, as before. `vk: a long frame:` says how many imports a slow frame
made and what they took.

A thread that a frame or the game waits for takes the window's lock with `window_enter`: the reclaim of zero units, which holds the lock over and over for a
tenth of a second, stands back while one waits. `tests/test_ps5_import_access.py` runs both.

### The budget line

The line appears every 600 presents, after `vk: memory:`, `vk: memory heaps:`, `vk: image blocks`,
`vk: render target images:` and `vk: VRAM:`:

```
vk: budget: VRAM <sum> of <allowed> MB (<used> MB by the driver, <unaccounted> MB unaccounted): <pool> <MB>, ...; RAM <sum> MB (the process's private memory <private> MB): <pool> <MB>, ...
```

Pools are listed largest first. Pools under 1 MB are grouped as `others`. Each pool is listed under the heap its memory
is in. On Linux, the guest memory behind `imports` is shared memory, so it is not part of the private figure.

| Pool | What it holds |
|---|---|
| `textures`, `sparse textures`, `textures in RAM` | The texture cache |
| `target pool` | Images from dead render targets, kept for the next target of the same shape |
| `dead images`, `dead buffers` | Allocations that are released but still wait for the GPU |
| `other images`, `other buffers` | Every image or buffer made through `vk_vma.cpp` that no other pool reports: upscaler and frame generation images, recording streams, the 24 MB guest page table, mesh rings |
| `blocks free` | Free space inside the allocator's blocks (the driver counts a whole block as used) |
| `mirrors`, `shadows` | VRAM copies of the game's pools, and the write-back's second copy |
| `staging` | The texture upload arenas |
| `captures`, `capture spares`, `capture staging spares`, `capture table` | Submit-time copies of guest pages, plus spares kept for reuse |
| `imports`, `retired imports`, `retired records` | Guest memory the driver has pinned for the GPU |

Capture spares are bounded by twelve buffers and their existing byte allowance
(at most 768 MB, 32 MB while Linux is reclaiming memory). A completed capture
that fits the allowance replaces spares of the most represented size first,
oldest-returned on a tie. The incoming buffer counts as a representative too,
so it can replace its own class without flushing the only spare of another
class. This lets the cached size mix follow a new area's submissions while
retaining rare large loading spares through repeated small returns. Otherwise a pool
of unsuitable sizes can reject every return of the new size and allocate it
again on every submission. Prewarm workers' byte and slot reservations remain
protected; a speculative prewarm never displaces a returned spare. Displaced
buffers are destroyed outside the spare-pool mutex, using the usual asynchronous
release path unless `RX_VK_CAP_FREE_ASYNC=0` is set.

`unaccounted` is the driver's count less the VRAM sum. It is the memory the renderer did not allocate itself: the
swapchain, the driver's pipelines and its own objects, memory the upscaler libraries allocate internally, two small
buffers made outside the allocator, plus a few tens of MB of timing noise. It reads `n/a` without
`VK_EXT_memory_budget`.

### The arbiter

At every eviction pass (every 10 presents), the arbiter compares `pressure` (the driver's count less the free space the
textures could still take) against two thresholds:

| Level | Trigger |
|---|---|
| 1 | `pressure` past 90% of the driver's allowance |
| 2 | the driver's count itself past 97% of the allowance |

At level 1 or 2, the pools that keep memory only for reuse are asked in order, until the excess is covered:

1. `capture spares`: trimmed to 32 MB (`cap_free_trim`). This happens only where the spares are device memory, as on an
   integrated GPU.
2. `staging`: idle VRAM arenas are released at the next present.
3. `blocks free`: compaction runs at the next present.
4. `target pool`: `pool_trim`, keeping half its cap at level 1 and nothing at level 2.

Steps 1 to 3 run once each time the level rises, and memory counts as calm again after 60 looks in a row at level 0.
Without that rule, a pool that is costly to remake would be freed and remade every pass. What the pools return comes
off the 90% rule's excess, not the 97% rule's. Mirrors, shadows, imports and captures in use are never
asked. Mirrors keep their own budget instead (`gpu/vk/mirror_budget.h`). Each return is logged as
`vk: budget: gave back`.

What the pools leave comes off the texture cache's budget. Within the allowance that budget never falls below a floor
(`gpu/vk/vram_compact.h`: 1800 MB on a card the driver allows under 8 GB, a quarter of the allowance above, and on the
smaller cards a floor that rises with an idle card up to half the allowance), so a full card does not evict the textures
in use one pass after another. Past the allowance there is no floor (`floor_within`): the driver pages VRAM out to system
memory there, and only the textures used in the last 60 presents stay.

Below 60 fps, the compaction hold's three-second and reserve's ten-second waits, and the keep time for GPU-drawn
textures, go by each texture's own time since it was last used (`vram_compact::AgeClock`, marked at each look at the
budget; presents slower than 2 fps count as at 2 fps). The eviction's own wait stays 60 presents, and a texture the GPU
drew is kept at least 120, since the game samples some textures at intervals measured in frames.
`RX_VK_EVICT_BY_PRESENTS=1` keeps every wait in presents; at 60 fps or above they are the same either way.

A texture the GPU drew that an eviction lets go is written back into the game's memory first, since its image holds the
only copy of its texels. Its copies go into the present's uploads and nothing waits for them: the texture stays in the
cache, *retiring*, its bytes counted as already gone, until a later present finds the GPU past the copies. Then its
texels go into its memory (pages the CPU wrote since keep the CPU's bytes) and it is destroyed. One used, drawn into or
finalized while retiring is live again, and one drawn over by another image since is not written back
(`gpu/vk/evict_retire.h`). Guest pages unmapped or remapped under a retiring texture (`vmap_changing`) write it back
into the old mapping at once and make it live again; its pending write-back is dropped, since it would land in the new
mapping. `RX_VK_EVICT_WRITEBACK_WAIT=1` waits for the write-backs in the eviction pass instead, as
before; that wait drained the queue and made a 320 ms frame on an RX 580.

### Each heap's budget

The allowance above is the sum over the device-local heaps, and one heap can be full while the sum has room. A card
without resizable BAR, and an AMD APU on Windows, has a second device-local heap of 256 MB that the CPU can write: the
window of VRAM (or of the UMA carve-out) behind the BAR. VMA puts a host-visible buffer the GPU reads there, the staging
arenas among them. On a Legion Go (8 GB UMA) a save load's staging took that heap to 252-277 MB of the 243 MB AMD's
driver allows while VRAM as a whole stood at 1.9 of 7.8 GB, and the driver refused every submit after
(`vk: submit ... failed (-2)`, VK_ERROR_OUT_OF_DEVICE_MEMORY): a black screen with the sound going on (#1879).

- `create_buffer` makes a host-visible buffer within its heap's budget first, so VMA takes the next memory type the
  buffer can use (system memory) when that heap is full, and makes it as before where no heap has room
  (`RX_VK_BUFFER_BUDGET=0`: as before). The `vk: memory heaps:` line shows each heap's use and budget.
- A submit the driver refuses for want of memory is made again, up to three tries, after the GPU's earlier work has
  finished, and the next present frees the idle staging arenas and the image reaper's queue (`gpu/vk/submit_retry.h`,
  `vk_replay.cpp`'s `submit_or_retry`; `RX_VK_SUBMIT_RETRY=0`: dropped, as before). Nothing is destroyed under the
  queue's lock. `RX_VK_TEST_SUBMIT_REFUSE=<n>` refuses the first try of every n-th submit, so any card plays the path.

## The memory check

`RX_VK_MEM_CHECK=1` counts breaks of the memory-sync rules. It never changes what the renderer does, and with it unset
each hook costs one flag test. It logs the first eight cases of each kind
and a summary every 600 submits (`vk: mem check`). Counts are totals since the start.

The renderer keeps several copies of each guest page: the pages captured at each submit, the VRAM mirrors, and the
write-back shadows. Most flashes and stale frames have come from two of those tables disagreeing, and the check tells
you which rule broke and on which page.

| Counter | Rule |
|---|---|
| `take_open`, `collect_open` | A capture is taken, and written pages are collected, only between recordings |
| `seq_mismatch` | Each submission takes the capture its own submit made (`takes not paired` counts paths the check does not cover) |
| `live reads` | Nothing the replay reads comes from live guest memory ([rule 2](#rules-from-mkw)), broken down by why no capture had the page |
| `gen_back` | The 64-bit page generation counter only goes up |
| `sync_over_gpu`, `sync_over_gpu_only` | Candidates only: a mirror sync copied over a page the GPU wrote. The check reads the page back. `replaced` means a word went back to its previous value, which is either a loss or the CPU resetting a counter, and the bytes cannot tell those apart. `on a page no CPU write made dirty` is the certain part: a real loss |
| `pages late at the replay` | Not a break. These are pages the replay found late (`RX_VK_LATE_AT_REPLAY`, on). Use `=0` to A/B against the behaviour without it |

The rules and counters are in [`gpu/vk/mem_check.h`](../../../gpu/vk/mem_check.h), which has no Vulkan in it and is
driven by `tests/test_mem_check.py`. The hooks are in `vk_memory.cpp` (`memory_capture_submit`, `memory_take_capture`,
`mirror_sync`) and `vk_replay.cpp` (`submit_q`, `submit_memory_work`).

The check has blind spots:

- A GPU write of more than 64 MB in one binding is tracked as a range, so every page in it counts as written.
- With `RX_VK_CAPTURE_WAIT=0`, every page the GPU ever wrote is a candidate.
- Host writes that carry no write mark are not covered. `tests/test_host_guest_writes.py` holds those to the rule by
  their source text instead.

## Device policy

[`gpu/vk/device_policy.h`](../../../gpu/vk/device_policy.h) is where the renderer decides by the PC: the GPU's vendor and
driver, VRAM, RAM, CPU count and OS. `tests/test_device_policy.py` runs every rule on made-up PCs.

- **`DeviceFacts`** is what `create_device` (`vk_main.cpp`) learns once, before the device is made. Rules ask the
  facts (including `arch()` / `arch_name()` from [`gpu/vk/gpu_arch.h`](../../../gpu/vk/gpu_arch.h), plus `rdna1()`..`rdna4()`
  and `amd_win()`), never Vulkan.
- **`device_policy(facts)`** gives each rule's default for this PC.
- **`device_policy_env(policy, facts, get)`** applies the switches and records which fields a switch set. The result is
  `dev.policy`.

Each field's comment says **read** (its site uses `dev.policy`) or **site** (its site still decides with its own
switch, and the header only mirrors the rule for the log and the test). Sizes that depend on the driver's allowance are
computed in `policy_rule`, and each site calls the rule again at its first use.

The program cache's stamp covers `vk_shader.cpp`, `vk_bank.cpp`, `vk_state.h`, `eden/`, `sirit/` and `compat/`
(`builder/crates/build-compile/src/generated/shader_stamp.rs`). `device_policy.h` is not in the stamp, so every field `vk_shader.cpp` reads must be folded
into `translator_stamp`. The test fails if one is not.

### How switches are read

`device_policy_env` reads every switch it handles by one rule:

- **Yes/no:** unset or empty gives the default. `0`, `false`, `off` or `no` turns it off (any case, surrounding spaces
  ignored). Any other value turns it on.
- **Number:** decimal digits only, within the field's range (`RX_VK_EQ_BIAS` allows one decimal point). Anything else is
  ignored, the default stays, and the log says so.

The shader translation's switches keep their own parsing: `RX_VK_FETCH_BOUNDS`, `RX_VK_NAN_BITS` and
`RX_VK_GATHER_OFFSET` in `device_policy_fixes_env`, and `RX_VK_WARP64` and `RX_VK_FRAG_SHUFFLE_FALLBACK` in
`make_profile`.

### The log

After `vk: driver:`, six `vk: policy:` lines appear: the facts, the driver fixes, what the card can do and what was
measured, sizes by the allowance, auto settings and threads, and finally the switches. A `*` after a value means a
switch set it, and the last line names those switches along with any ignored values. A field still decided at its site
shows only its default.

### Adding or changing a rule

1. Write the rule in `device_policy()` as a test of the facts. Test the **driver** (`driver_id`) when the cause is a
   driver's code, and the vendor only when it is the hardware. Add a version bound when a report names the driver that
   fixed it. The field's comment says which PCs it applies to, why, the issue, the driver version and the switch.
2. If you need a fact the struct lacks, add it to `DeviceFacts` and fill it in `create_device`.
3. If the rule has a switch, read it in `device_policy_env` and give it an `Sw` value and a row in
   [`switches.def`](../../../gpu/vk/switches.def). Prefer a default that is right for every PC over a new switch.
4. Make the site read `dev.policy`, not Vulkan, the vendor ID or the environment.
5. Add the field to `tests/test_device_policy.py` (`BOOLS` or `NUMS`), with its value on every made-up PC and a case for
   its switch.
6. If the rule changes what a GPU gets, say which GPUs and how in the pull request.

Some rules are keyed on a fact that may be the wrong one, and settling each needs a run on that hardware:

- **The native float add list** (`native_fadd_listed`).
- **Intel vendor rules** (the equal-depth margin, the part split before a draw, the uniform snapshot). These also catch
  Mesa's Intel driver.
- **"NVIDIA" rules.** These also catch NVK.
- **`mesh_no_optimizer`** on RDNA 3 and 4.
- **Small-card sizes**, such as the mirrors' third of VRAM on a 4 GB card.
- **The worker counts' thresholds.**

## Rules from MKW

These rules come from mkw-recomp. The code that keeps each one carries a `// doc:` comment pointing here, so
read the rule before you simplify that code.

1. **Cross-queue `nvnCommandBufferWaitEvent` is honoured.** The game's queues hand stages back and forth with events,
   and replaying them in arrival order on one Vulkan queue causes flashes. `submit_job` (`vk_replay.cpp`) replays each
   submission as far as its waits allow, keeping state per queue. A stopped queue's submits still do their memory work
   in submit order and run later, when what they wait on is signalled.
2. **Nothing the replay reads comes from live guest memory.** Games write per-frame data ahead of the GPU. Every read
   comes from submit-time captures, and pools up to `RX_VK_CAPTURE_POOL_MB` (64) are captured from their creation, not
   from their first GPU use (`vk_memory.cpp`). Check: `live reads` in the [memory check](#the-memory-check) stays near 0.
3. **Texture and sampler registrations are queued in order with the submits** (`register_texture_queued`), never
   applied out of band. Applied at once, a frame being replayed would sample the next frames' render targets, which
   have another size.
4. **GPU timestamps drive dynamic resolution.** Counter reports (`NOP_REPORT_COUNTER`, `vk_replay.cpp`) give the time
   since the frame's present, scaled by `RX_VK_TS_SCALE` (0.1), in the 19.2 MHz counter ticks the game reads. The game's
   resolution controller has to settle where the PC can actually keep up. If the controller read the replay's real
   clock, it would see the replay's lag instead of GPU time and drop to its floor. Check: the render size it picks over
   time.
5. **Clears after draws, and draws that sample a target their pass already wrote (or write a target an earlier draw of
   the pass sampled), get passes of their own** (`clear_after_draws`, `draw_hazards` in `vk_draw.cpp`). Within one pass
   the GPU orders attachment writes only with each other, not with texture reads. A draw that samples a target it
   writes itself stays in the pass.
6. **2D views of 3D textures need `VK_EXT_image_2d_view_of_3d`.** Without the extension, such a sample gets no view.
7. **The CPU saturates first.** The game's threads, the replay, captures and pipeline compiles share the cores, and
   extra helper threads have lowered fps before. Measure thread counts (`HOS_THREAD_TIMES`, `HOS_SAMPLE`); never raise
   them by default (`RX_VK_CAPTURE_THREADS`).

## Frame generation's presents

These rules apply to a fixed frame generation multiplier. Breaking any of them looks as if frame generation were off:
the FPS counter and the display thread's counts say the frames were made on time, but the screen shows the game's
frame rate. `tests/test_framegen_fixed_pace.py` runs the timing functions through a model of the display loop.

1. **Frame pacing is measured on the screen, not in the log.** The display thread's `shown on time` and `shown apart`
   counts measure its present calls, and a present can still wait for the GPU after the call. Use PresentMon's
   `DisplayedTime` (the share under 2 ms, p10 to p90). To find where a frame waited, compare `DisplayLatency` against
   `CPUBusy` and `GPULatency` + `GPUTime`. The method is in the
   [measure skill](../../../.claude/skills/measure/SKILL.md).
2. **A set is shown on the game's timeline, in every present mode** (`fixed_on_timeline`, `fixed_dues`, `pace_lead`
   in `vk_framegen.cpp`), whatever the Frame pacing setting says.
   - Under immediate (V-Sync Off), a set presented as it arrives shows almost only the game's frame.
   - Spacing a set's frames evenly makes the motion stutter as much as the game's frame times vary.
   - Under FIFO, a frame goes at its time but no sooner than a refresh after the frame before (`fifo_slot`).
   - The game's timeline is the game's thread's presents (`fixed_clock`, the time `present` in `vk_replay.cpp` was
     called), not the render thread's hand-over of the frame. The hand-over comes after the main thread's signal and the
     frame's replay, a few milliseconds later and several times less even, and the screen follows whichever the set's
     times are taken from. So the presents give the intervals and the hand-over's lag after them, smoothed, the phase:
     the GPU's delay (rule 3) then takes up only how much the lag varies, and stays under a game frame even when the lag
     is near one. A set whose present is not known is put at its hand-over, the lag kept.
   - That holds while the game runs at its cap. Below it, the game's thread waits in its present: for the main thread's
     signal that the frame's data is written, then for room in the render thread's queue. Each present then comes the
     game's own work after the present before let it go, and sets placed on them take in how both vary. `fixed_clock`
     smooths how long the thread waited in its present (`game_wait`, from the present's time to its job in the queue,
     taken in `enqueue`): over 1 ms the sets are at their hand-over, under 0.5 ms they go back on the presents. Without
     the render thread (`RX_VK_ASYNC=0`) no wait is taken and the sets stay on the presents.
     `RX_VK_FG_GAME_CLOCK=0` takes the times from the hand-over for an A/B.
   - `RX_VK_FG_TIMELINE=0` turns this off for an A/B.
3. **The GPU's delay is fed back only from sets taken as they came** (`pace_delay`, and `as_came` in `display_main`).
   A set that was late for another reason (no free swapchain image, the display thread busy) would raise the delay by
   its own lateness. That pushes the next set's copies later still, and at 4x the delay grows to a whole game frame.
   Nor from a set after a long game frame, on the game's timeline or in the hand-overs (`pace_feeds`): it came early or
   late by that frame, not by the GPU.
4. **A set presented ahead needs a frame slot for every frame of both sets in flight, plus two sets' spare swapchain
   images** (`present_slots_for` in `vk_replay.cpp`; `create_swapchain` in `vk_main.cpp`; `present_ahead_wanted`).
   - Each present waits for the copy last made in its slot. With fewer slots, a set's copies wait behind each other, or
     behind the shown set's copies and all the game work queued before them.
   - Under FIFO, a set too big for the chain to hold, or a display whose refresh is unknown, gets one set's spare images
     and frame slots, not two: the frames then go out as they come, and two sets would only deepen FIFO's queue.
   - The slot count is `dev.swap_slots`, at most `kPresentSlotsMax` (8). `RX_VK_FG_TIMELINE=0` keeps 3 slots.
   - An app may hold only imageCount - minImageCount acquired images, so the next set's copies go out as images come
     free (`copy_up_to`), never all-or-nothing.
   - Whatever a copy reads must live through `kPresentSlotsMax` presents after it: the overlays' staging buffers and
     old textures (`kFramesLater` in `vk_imgui.cpp`), and Dear ImGui's vertex buffers (`ImageCount`).
5. **A present waits on the queue it is made on.** On the replay's graphics queue it waits behind the game's next
   frame. A compute family's queue runs beside it and gives far more even frames (`RX_VK_PRESENT_QUEUE`,
   `create_device`). It is **off by default on every PC**, because with frame generation it lost the device on
   an RTX 5080 and gave an RTX 4090 a black screen. The cause has not been found.
6. **Under FIFO the made frames do not queue** (`fifo_catch_up` and `fifo_pick` in `vk_framegen.cpp`;
   `fifo_min_interval_us` in `vk_reflex.cpp`). FIFO shows one frame per refresh. Once the game's rate times the
   multiplier passes the refresh, the sets would queue, hold the game back and show each game frame later and later.
   - FIFO's catch-up keeps the most frames of a set that still let its game frame (its last) appear within a refresh
     of its time. The frames left out are spread evenly over the set (6x with 3 shown: the 2nd, 4th and 6th), and their
     copies are never made.
   - At most all made frames but one are left out, so 2x keeps its made frame.
   - A set on the game's presents whose game frame was due before the render thread handed it over (its lag past the
     smoothed one by more than the set's lead and the GPU's delay, as with a present held in the replay) is measured
     from where its hand-over puts that frame, as with `RX_VK_FG_GAME_CLOCK=0`. Its frames cannot be shown sooner, and
     measured from a time already past it left all its made frames out but one.
   - The GPU's delay is still fed back against the set's first frame.
   - `RX_VK_FG_FIFO_CAP=1` (off) uses Reflex to cap the game at the multiplier's share of refresh − refresh²/3600.
     This suits G-SYNC and FreeSync displays only: on a fixed-refresh display it leaves refreshes without a new frame.

**Auto catches up too** (`auto_catch_up`, `RX_VK_FG_CATCH_UP`). It makes a frame for each refresh, so nothing ever made up for a delay. A game at 60.00 frames a second on a
119.88 Hz screen gives one too many every eight seconds, and each stayed until all three sets waited: v1.4.4's log shows a game frame 17 ms after its hand-over at first and
58 a minute later. Then the render thread waits for a set to be shown, a whole number of refreshes at a time, and a game that could do 60 stayed at 53. So Auto's frames get a refresh each
as well (`fifo_slot`), and where the display is a refresh or more behind, the set's first frames are left out, unless the GPU is what is waited for.
`tests/test_framegen_auto.py` plays the game, its sets, the display's thread and the screen for two minutes both ways.

## Rules for resources and presentation

Each line below is enforced by a game-free check under `tests/` ([run the checks](../developing.md#run-the-checks)).

- **CPU reads of GPU-written mapped memory** take three steps: a copy-to-host-read barrier
  (`capture_host_read_barrier`), a wait on the owning fence or timeline value, and `invalidate_mapped` before the read.
  This covers screenshots, frame dumps and frame-log slots.
- **CPU writes to mapped memory are flushed before GPU use:** texture staging slices (aligned to
  `nonCoherentAtomSize`), UI texture uploads, and each recording's streams. Mapped memory need not be coherent.
- **Per-frame constants live in the recording's upload stream** (FSR's included), never in a ring sized by CPU frames.
- **Release on the GPU timeline, not by present count.** Anything retired waits for `vk_retirement_value()`. This
  covers FSR images from an old size and retired samplers.
- **A failed creation is never cached as a handle.** Samplers, image views and texel buffer views retry, at most once
  per present (or texture frame) per key. An object is published only when it is complete: frame generation's
  pipelines and images, recording streams and descriptor pools, and imports (`vkBindBufferMemory` is checked).
- **Samplers stay under `maxSamplerAllocationCount`.** One sampler is kept per distinct create info, and from 3/4 of
  the room the least recently used one is retired (`sampler_room` in `vk_draw.cpp`). `bind_descriptors` refuses a
  draw with a failed sampler and never substitutes another filter.
- **Texel buffer views** are keyed by the imported `VkBuffer`, not by guest address, and are released before their
  buffer (`destroy_import_buffer`).
- **`VK_ERROR_DEVICE_LOST` is terminal everywhere,** presentation included. `device_lost()` writes its report, then
  `replay_fatal()` flushes the log and exits.
- **A failed swapchain replacement still retires the old chain.** It is dropped, and the next present recreates the
  chain before acquiring. Reflex checks the swapchain generation before it marks a frame.
- **Files are written to a temporary and replaced atomically:** PNGs and the pipeline caches. The pipeline caches are
  read and written through file mappings, never a cache-sized buffer.
- **Presentation geometry** lives in `vk_present_rect.h`. A crop is clipped by `present_source_rect`, and an empty
  crop gets a black clear. The host's aspect describes the picture after the crop.
- **Temporal history is reset in the same frame when camera reprojection fails.** This applies to every upscaler path
  and to frame interpolation.
- **Float colour outputs are kept finite** (`GuardFragmentOutputs`, `RX_VK_NAN_GUARD`). A single NaN spreads through
  the bloom to the whole picture.
- **Fog and exposure come from the game's own values.** No Longshot factor scales them.
- **A program the driver's compiler faulted on is never sent to that driver again**, in this run or later ones
  (`gpu/vk/driver_faults.h`, `RX_VK_DRIVER_FAULTS`).
- **The renderer's own compute pipelines are asked again without the optimizer** when the driver refuses the optimized
  build (`extern_guarded_compute`; `texture_compute_pipeline` for the texture pipelines and the upscale helpers, through
  the pipeline cache). Intel's Windows driver on the Arc A-series answered `VK_ERROR_UNKNOWN` for optimized builds it made
  without the optimizer, and the GPU ASTC decoder was lost to it: every ASTC texture decoded on the CPU (#1874).
- **Render conditions read reports from earlier in the same stream**, so they cannot be resolved at record time.
- **Mesh compute fallback pipelines** use a static vertex stride. Binding one invalidates dynamic strides, so the draw
  path drops both vertex-bind skip caches at that bind.

## The Insert menu

Every row of the Insert (F1) menu belongs to a feature module: one feature's rows in a file of `gpu/vk/menu/`, with the
code that is theirs (state, texts, hints, actions), placed by the module itself. A row that changes the game, not the
picture, is the game's: see [the game's rows](#the-games-rows). `gpu/vk/menu_model.h` is the model (no
ImGui or Vulkan in it), `gpu/vk/menu_module.h` what a module includes, and `vk_menu.cpp` draws what the model builds. The
build compiles every `gpu/vk/menu/*.cpp`, so a new feature is a new file. A section and its rows (`gpu/vk/menu/hdr.cpp`):

```cpp
MENU_MODULE(hdr) {
    menu::tab("graphics")
        .heading("hdr", "HDR", menu::after("screen"))
        .row({.key = "hdr", .label = "HDR", .help = "...", .value = &opts.hdr, .lo = 0, .hi = 2, .preset_exempt = true,
              .text = [](int v) { return std::string(tx_hdr(v)); }, .hint = hdr_sdr_hint});
}
```

- **Its key is its line** in `longshot_options.ini` and its name over the control bridge. Every saved key is in FROZEN in
  `tests/test_menu_ini_keys.py`: a new row's key goes there, and a row renamed or moved keeps its key, or players lose
  that setting.
- **Its texts are the translations' keys**: a row moved keeps its label, help and choices to the character.
- **Where it goes**: `after(key)` / `before(key)` beside a row, `first()`, `last()`, `order(n)`, `at(n)` within its
  section; a section (`heading(id, label, place)`) is placed among its tab's the same way. The tabs are `graphics`,
  `audio`, `gameplay`, `controls`, `nfc`, `mods`, `debug` and the pages `motion`, `fps_details`, `recordings`, `controls_page`. The
  order is worked out once, whatever order the modules register in.
- **Kinds**: Choice, Toggle, Slider, headings, Action (a button: `on_activate`, `verb`, `confirm`) and Page (`opens`).
- **Hooks** instead of checks by label elsewhere: `shown`, `locked`, `text`, `hint`, `step_fn`, `on_change`,
  `on_activate`, `restart_value`, `stops_at_ends`, `restart`, `preset_exempt`.
- **What needs the renderer is fenced**: the checks compile every module with `MENU_LAYOUT_ONLY`, without Vulkan. Such
  code goes under `#ifndef MENU_LAYOUT_ONLY` and its hooks are `MENU_HOOK(...)`. What a module asks of the renderer is
  declared in `menu_module.h`'s "what modules ask the renderer" section.
- **Room for 256** module rows and headings (`kModuleRowsMax`, `tests/test_menu_module_slots.py`).

### The game's rows

A row is the game's when it changes the game, not the picture, and is plain data: Field of view, Text speed, Text size,
Skip title screen, Skip opening, Discord status, Ultrawide menus. It goes in `game/menu/` as a `GameMenuRow`
([`game/game.h`](../../../game/game.h)): its key, texts, tab, kind (toggle, slider or choice), option id
([`game/options.h`](../../../game/options.h)), range, default, choices and hints, and its place (`after` or `before` a
key, `order`). The game's build compiles `game/menu/*.c` with the game's C, and the host hands the table to the renderer
(`MkwVkHost`'s `game_menu_rows`).

One generic module, `gpu/vk/menu/game_rows.cpp`, adds the rows to the menu in place, as any module adds its own. The
renderer keeps their values, one int by option id. The menu loads and saves them as every row, under their keys, and the
option callback (`vk_replay.cpp`) answers `rx_option` for their ids. A row that needs the renderer's code (a `shown`,
`hint` or `on_change` hook, an action, ImGui) stays in `gpu/vk/menu/`, even when it is about the game: the HUD layout and
its placement, Damage taken and Autosave (the Debug tools'), Game language.

### The core's rows and the checks

`vk_menu.cpp`'s own table keeps only the core's three section headings (`resolution`, `screen`, `developer`) and the
custom rows it still draws itself (Custom output size's text field, the Controls row's bindings grid, the Debug tools'
panel: `Custom` items in the model, `bespoke_row`); the Mods tab's lines are drawn by `draw_mods`. Checks:
`tests/test_menu_modules.py` builds every module (no game) and fails on a missing anchor, a cycle or a doubled key; a
check that reads rows uses `tests/menu_model_fixture.py` (`menu_text()`, `built_menu()`, and `game_rows()` for the
game's), and `tests/test_settings_table.py` compares the menu as built with the settings table in
[graphics and controls](../../user/graphics-and-controls.md).

## Tools

| Tool | Use |
|---|---|
| `scripts/memtour.py` | Drives a game through areas and writes the `vk: budget:` figures to `mem.csv`, one column per pool |
| `scripts/perf.py chain` | Walks each frame back from its present in a `HOS_CHAIN` recording |
| PresentMon | Frame generation's pacing on screen ([rule 1](#frame-generations-presents)) |
