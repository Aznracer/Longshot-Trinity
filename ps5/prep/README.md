# Preparing the shaders on a PC or Mac

At its first start on a PS5 the title translates the game's ~40,000 shaders and builds its pipelines, about an hour's work. This
does it on a computer instead, and the console takes the result.

```
python3 ps5/prep/prepare_shaders.py --title <the PPSA99198 folder the builder made>
```

Run it on the finished title folder, before copying it to the console. It leaves two folders in it, `cache/` and
`radv-shader-cache/`: copy them to `/data/homebrew/PPSA99198/` with the rest, in place of any there. If it is stopped, run it
again: it goes on from what is done. No game file leaves your computer.

| System | What is needed |
|---|---|
| Linux (Ubuntu 24.04) | Nothing first: the packages it lacks are installed with `apt` (it asks for your password through `sudo`) |
| Windows | WSL2 with Ubuntu 24.04 (`wsl --install Ubuntu-24.04`), then as on Linux. The title folder is under `/mnt/c/...` there |
| Mac | [Lima](https://lima-vm.io) (`brew install lima`). It makes a small Linux VM, `trinity-prep`, the first time |

- **The same version:** prepare with the source the title was built from. The caches carry a stamp of the shader translator, and
  a console with another one makes its own again.
- **The same settings:** the title folder's `longshot_env.txt` and `longshot_options.ini` are read, as the console reads them.
- **PS5 Pro only:** the base PS5 has another GPU to the driver, and nothing here was tried for it.
- **Room:** about 5 GB for the driver and renderer it builds (`~/.cache/longshot-trinity-prep`, or the VM), and up to a few GB
  in the title folder.

## Checking the result

`compare_caches.py` reads the console's own caches, over FTP or from a copy, and says whether the computer's are the same:

```
python3 ps5/prep/compare_caches.py --title <the prepared title folder> --ps5 <the console's address>
```

If the console still prepares its shaders at the start, the caches did not match: nothing is lost but the time.

## How it works

`prep_linux.sh` builds two things for the computer: the console's Vulkan driver (RADV from PS5_Mesa, at the revision
`ps5/builder/build_kit.sh` names, over `ps5host.c`, which stands in for the console's kernel and GPU calls), and `longshot-prep`,
the console's renderer (`gpu/vk` compiled with `__PROSPERO__`) with no window and no game. No GPU is used: the driver compiles the
shaders for the PS5's GPU as it would there. On an ARM Mac the console's x86 instructions are answered by `prep_arch.h`.

`tests/test_ps5_prep.py` checks that the console calls and default settings here are still the console's.
