#!/usr/bin/env bash
# The console's shaders and pipelines prepared for a title folder, as the PS5's first start prepares them (prepare_shaders.py runs it).
#   bash prep_linux.sh <this project's folder> <title folder> <work folder>
# 1. the console's RADV (PS5_Mesa at the kit's revision, its PS5 winsys) built for this machine over ps5host.c, once;
# 2. longshot-prep: the console's renderer (gpu/vk with __PROSPERO__), built for this machine;
# 3. longshot-prep run in the title folder: cache/ (the translated programs, the pipeline cache) and radv-shader-cache/.
set -euo pipefail
root=$(cd -- "$1" && pwd) title=$(cd -- "$2" && pwd)
mkdir -p "$3"
work=$(cd -- "$3" && pwd) src=$root/ps5/prep
say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nprepare: %s\n' "$*" >&2; exit 1; }

packages="$("$BASH" "$root/ps5/builder/build_kit.sh" --packages) build-essential libdrm-dev libvulkan1 libexpat1-dev libc++-18-dev libc++abi-18-dev"
if command -v dpkg-query > /dev/null; then
    missing=
    for p in $packages; do dpkg-query -W -f='${Status}' "$p" 2> /dev/null | grep -q "ok installed" || missing+=" $p"; done
    if [[ -n $missing ]]; then
        say "packages (once):$missing"
        root_do=; [[ $(id -u) == 0 ]] || root_do=sudo
        $root_do apt-get update -q > "$work/apt.log" 2>&1 || true
        # shellcheck disable=SC2086
        $root_do env DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends $missing >> "$work/apt.log" 2>&1 ||
            { tail -20 "$work/apt.log"; die "the packages above did not install"; }
    fi
else
    say "not Ubuntu or Debian: these packages, or this system's own of them, are needed: $packages"
fi
if [[ ! -x $work/venv/bin/meson ]]; then
    python3 -m venv "$work/venv" && "$work/venv/bin/pip" install -q --disable-pip-version-check meson ninja mako pyyaml packaging ||
        die "Python's packages (meson, ninja, mako, pyyaml, packaging) did not install"
fi
export PATH=$work/venv/bin:$PATH

fetch() {   # folder, repository, tag
    [[ -f $work/deps/$1/.tag && $(cat "$work/deps/$1/.tag") == "$3" ]] && return
    rm -rf "${work:?}/deps/$1"
    git -c advice.detachedHead=false clone -q --depth 1 --branch "$3" "https://github.com/$2" "$work/deps/$1" || die "$2 $3 did not download"
    echo "$3" > "$work/deps/$1/.tag"
}
mkdir -p "$work/deps"
fetch vulkanheaders KhronosGroup/Vulkan-Headers v1.4.345
fetch spirv-headers KhronosGroup/SPIRV-Headers vulkan-sdk-1.4.341.0
fetch vma GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator v3.3.0

rev=$(sed -n 's/^MESA_REV=//p' "$root/ps5/builder/build_kit.sh")
[[ $rev =~ ^[0-9a-f]{40}$ ]] || die "no Mesa revision in ps5/builder/build_kit.sh"
build=$work/radv-host
lib=$build/src/amd/vulkan/libvulkan_radeon.so
if [[ ! -f $lib || $(cat "$build/.rev" 2> /dev/null) != "$rev" ]]; then
    say "the console's Vulkan driver for this machine (once: a few minutes)"
    mesa=$work/mesa-src
    [[ -d $mesa/.git ]] || { git init -q "$mesa"; git -C "$mesa" remote add origin https://github.com/mihawk-99/PS5_Mesa; }
    git -C "$mesa" cat-file -e "$rev^{commit}" 2> /dev/null || git -C "$mesa" fetch -q --depth 1 origin "$rev" || die "PS5_Mesa did not download"
    git -C "$mesa" checkout -q -f "$rev"
    git -C "$mesa" apply "$src/mesa-host.patch"
    if [[ $(uname -m) != x86_64 ]]; then   # (its x86 instructions in the PS5 parts: a full fence, a spin's pause, the
        # cache line flush before a submission, which has no GPU to see it here)
        git -C "$mesa" grep -l -e __builtin_ia32_pause -e __builtin_ia32_mfence -e clflushopt -- src | while read -r f; do
            sed -i -e 's/__builtin_ia32_mfence()/__atomic_thread_fence(__ATOMIC_SEQ_CST)/g' \
                -e 's/__builtin_ia32_pause()/__asm__ __volatile__("yield")/g' \
                -e '/clflushopt/s/__asm__ volatile(.*);/(void)at;/' "$mesa/$f"
        done
    fi
    gcc -O2 -fPIC -I"$src/include" -c "$src/ps5host.c" -o "$work/ps5host.o"
    rm -f "$work/libps5host.a" && ar rcs "$work/libps5host.a" "$work/ps5host.o"
    rm -rf "$build"
    meson setup "$build" "$mesa" -Dvulkan-drivers=amd -Dgallium-drivers= -Dplatforms= -Dradv-winsys=ps5 \
        -Dllvm=enabled -Dshared-llvm=enabled -Damd-use-llvm=false -Dmesa-clc=enabled -Dvideo-codecs= \
        -Dbuildtype=debugoptimized -Db_ndebug=true -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false \
        -Dgles1=disabled -Dgles2=disabled -Dvalgrind=disabled -Dlibunwind=disabled -Dzstd=disabled -Dzlib=enabled \
        -Dexpat=disabled -Dxmlconfig=disabled -Dshader-cache=enabled -Dbuild-tests=false -Dvulkan-layers= -Dtools= \
        -Dradv-build-id="$rev" -Dc_args="-I$src/include" -Dcpp_args="-I$src/include" \
        -Dc_link_args="$work/libps5host.a" -Dcpp_link_args="$work/libps5host.a" > "$work/meson.log" 2>&1 ||
        { tail -40 "$work/meson.log"; die "the driver's setup failed"; }
    ninja -C "$build" src/amd/vulkan/libvulkan_radeon.so > "$work/ninja.log" 2>&1 ||
        { grep -E "error:|FAILED" "$work/ninja.log" | cut -c1-400 | head -20; die "the driver did not build (the log: $work/ninja.log)"; }
    echo "$rev" > "$build/.rev"
fi
icd=$build/radeon_ps5host.json
printf '{ "file_format_version": "1.0.1", "ICD": { "library_path": "%s", "api_version": "1.4.0" } }\n' "$lib" > "$icd"

say "the console's renderer for this machine ($(cat "$root/VERSION"); the first time several minutes, then only what changed)"
python3 "$src/build_prep.py" --root "$root" --deps "$work/deps" --out "$work/out" --opt=-O2

say "the shaders and pipelines, as the console's first start prepares them (this is the long part)"
start=$SECONDS
# (run from the title folder itself: the renderer keeps cache/ beside the program)
cp "$work/out/longshot-prep" "$title/longshot-prep"
set +e
(cd "$title" && VK_DRIVER_FILES=$icd ./longshot-prep "$title" 2> "$work/prep.log") | tee "$work/prep.out" | grep --line-buffered -E '^@@(stage|done|error)'
rc=${PIPESTATUS[0]}
set -e
rm -rf "$title/longshot-prep" "$title/.prep-home"
grep -E "program cache|precompile:|not translated|FATAL" "$work/prep.log" | cut -c1-240 | tail -8 || true
if [[ $rc != 0 ]] || ! grep -q '^@@done' "$work/prep.out"; then
    tail -30 "$work/prep.log"
    die "the preparation did not finish (exit $rc; the log: $work/prep.log). Run it again: it goes on from what is done"
fi
[[ -d $title/cache && -d $title/radv-shader-cache ]] || die "the preparation ended with no cache/ or radv-shader-cache/ in the title folder (the log: $work/prep.log)"
# (the driver cache's folder as the console names it: the record the console's start compares, gpu/vk/driver_cache_env.h)
[[ ! -f $title/cache/longshot_driver_env.txt ]] ||
    sed -i "s#Mesa's cache in [^	]* (mesa_shader_cache_db)#Mesa's cache in /app0/radv-shader-cache (mesa_shader_cache_db)#" "$title/cache/longshot_driver_env.txt"
echo "prepared in $(((SECONDS - start) / 60)) minutes"
