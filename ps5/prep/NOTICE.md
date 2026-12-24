# What this folder is made of

The shader preparation's program, driver and the libraries they load, built on Ubuntu 24.04. No game file is in it.

| File | What it is | License |
|---|---|---|
| `bin/longshot-prep` | This project's renderer built for a PC (`ps5/prep`) | GPL-3.0-or-later |
| `lib/libvulkan_radeon.so` | Mesa's RADV with the PS5 winsys, from [PS5_Mesa](https://github.com/mihawk-99/PS5_Mesa), over `ps5/prep/ps5host.c` | MIT; `ps5host.c` GPL-3.0-or-later |
| `lib/libvulkan.so.1` | Khronos's Vulkan loader | Apache-2.0 |
| `lib/libc.so.6`, `libm.so.6`, `ld.so` | The GNU C Library | LGPL-2.1-or-later |
| `lib/libstdc++.so.6`, `libgcc_s.so.1` | GCC's runtime | GPL-3.0 with the runtime library exception |
| `lib/libc++.so.1`, `libc++abi.so.1`, `libunwind.so.1` | LLVM 18's C++ runtime | Apache-2.0 with LLVM exceptions |
| `lib/libdrm.so.2`, `libz.so.1`, `libzstd.so.1` | libdrm, zlib, zstd | MIT; zlib; BSD-3-Clause |

The libraries are Ubuntu's packages, unchanged; their sources are at https://packages.ubuntu.com/noble/ (each package's
"Source Package"). They can be replaced: `run.sh` loads whatever is in `lib/`. The rest is built by `ps5/prep/prep_linux.sh`.
