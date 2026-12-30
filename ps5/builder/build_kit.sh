#!/usr/bin/env bash
# Longshot Trinity Builder: the kit, from a fresh clone on Linux, with no game.
#
#   bash ps5/builder/build_kit.sh [--jobs N] [--out dist/kit] [--prepare]
#   bash ps5/builder/build_kit.sh --packages            the apt packages it needs
#   sudo bash ps5/builder/build_kit.sh --install-packages
#
# The kit is everything of the PS5 title that is not made from the game, compiled already (ps5/builder/make_kit.py says what
# is in it). This fetches and builds what it is made of, each at a pinned revision, and is what the release workflow runs
# (.github/workflows/builder-release.yml):
#   PS5_Vulkan       the submodule ps5/deps/PS5_Vulkan: the link recipe, the tool that makes the console's executable, libc.prx
#   PS5_Mesa         RADV, Mesa's Vulkan driver, built for the console by PS5_Vulkan (the long step)
#   PS5_PayloadSDK   the platform layer the title is compiled with
#   PS5_MihawkGen    frame generation
#   FFmpeg, dav1d, zstd for the console; the Vulkan, SPIR-V and VMA headers
# then compiles the runtime and the Vulkan back end (ps5/build.py --kit) and lays the kit out. A second run does only
# what changed. From PS5_Hookshot's build-title.sh (mihawk-99), which went on to build the game's part as well; that part
# is the builder's now (ps5/builder/pipeline.py), on the player's PC.
set -euo pipefail

MESA_REV=0f86253f674c425052948eb3cb116c81e646a734
SDK_REV=55a2de04e3364f0a6c8d6c337dc95436cf091ef0
MIHAWKGEN_REV=c57232a9f16bcb6df5fe07c9bb631518f2b1cc0e
# (the headers gpu/vk is compiled with: scripts/linux/deps.sh's pins, which ps5/build.py names)
VK_HEADERS=v1.4.345 SPIRV_HEADERS=vulkan-sdk-1.4.341.0 VMA=v3.3.0
# (Cargo.toml's rust-version)
RUST_VERSION=1.99
# (RADV's build; the translation is upstream's builder now, Rust: no Python package of its own)
PYTHON_PACKAGES=(meson ninja mako pyyaml packaging)
APT_PACKAGES="git curl wget unzip xz-utils rsync make nasm pkg-config bison flex file ca-certificates python3 python3-venv \
clang lld llvm llvm-dev libclang-rt-18-dev libclang-dev libclang-cpp-dev libclc-18-dev libllvmspirvlib-18-dev spirv-tools glslang-tools \
zlib1g-dev libzstd-dev g++"

die() { printf '\nbuild_kit: %s\n' "$*" >&2; exit 1; }
step() { printf '\n==> %s\n' "$*"; }
note() { printf '    %s\n' "$*"; }

jobs= out= prepare=
while (( $# )); do
    case $1 in
        --packages) echo "$APT_PACKAGES"; exit 0 ;;
        --install-packages)
            command -v apt-get > /dev/null || die "--install-packages is for apt (Ubuntu, Debian): --packages lists them"
            apt-get update
            # shellcheck disable=SC2086
            DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends $APT_PACKAGES
            exit 0 ;;
        --jobs) jobs=${2:?--jobs takes a number}; shift ;;
        --out) out=${2:?--out takes a folder}; shift ;;
        --prepare) prepare=1 ;;
        -h | --help) sed -n '2,18p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option $1 (--help says what there is)" ;;
    esac
    shift
done

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
projects="$root/.local/projects"
logs="$root/work/build-kit"
deps="$root/.local/ps5-deps"
mkdir -p "$logs" "$deps/downloads" "$projects"
cd "$root"

run() {   # log-name command...: quiet while it works, the end of its log when it fails
    local log="$logs/$1.log" start=$SECONDS
    shift
    "$@" > "$log" 2>&1 || { tail -n 40 "$log" >&2; die "that step failed; the whole log: $log"; }
    note "done in $(( SECONDS - start )) s"
}

step "this PC"
missing=()
for command in git curl wget unzip tar xz rsync make nasm pkg-config bison flex python3 clang clang++ llvm-ar \
        glslangValidator flock sha256sum cargo; do
    command -v "$command" > /dev/null || missing+=("$command")
done
if (( ${#missing[@]} )); then
    note "not found: ${missing[*]}"
    note "on Ubuntu or Debian: sudo bash ${BASH_SOURCE[0]} --install-packages"
    note "cargo: Rust, from https://rustup.rs (version $RUST_VERSION: rustup installs it below when it is there), with the rust-src component"
    exit 1
fi
clang_major=$(clang --version | sed -n 's/.*clang version \([0-9]*\).*/\1/p' | head -1)
[[ -n $clang_major && $clang_major -ge 18 ]] || die "clang 18 or later is needed (this one: ${clang_major:-unknown})"
note "ok: clang $clang_major, $(nproc) cores, $(awk '/MemTotal/ { printf "%.0f GB of memory", $2 / 1048576 }' /proc/meminfo)"

step "Python's packages, in .local/venv"
python="$root/.local/venv/bin/python"
stamp="${PYTHON_PACKAGES[*]}"
if [[ ! -x $python || $(cat "$root/.local/venv/.packages" 2> /dev/null) != "$stamp" ]]; then
    [[ -x $python ]] || python3 -m venv "$root/.local/venv" ||
        die "python3 cannot make a virtual environment (sudo apt install python3-venv)"
    run pip "$python" -m pip install --disable-pip-version-check "${PYTHON_PACKAGES[@]}"
    printf '%s\n' "$stamp" > "$root/.local/venv/.packages"
else
    note "there already"
fi
export PATH="$root/.local/venv/bin:$PATH"

step "the projects it is made of"
vulkan="$root/ps5/deps/PS5_Vulkan"
[[ -f $vulkan/tools/radv-link.sh ]] || git submodule update --init ps5/deps/PS5_Vulkan
[[ -f $vulkan/tools/radv-link.sh ]] || die "the PS5_Vulkan submodule is not there (git submodule update --init ps5/deps/PS5_Vulkan)"
note "PS5_Vulkan: $(git -C "$vulkan" rev-parse --short HEAD) (the submodule)"
project() {   # name revision [clone options]
    local name=$1 revision=$2 path="$projects/$1"
    shift 2
    if [[ ! -d $path/.git ]]; then
        note "$name: cloning"
        git clone -q "$@" "https://github.com/mihawk-99/$name.git" "$path"
    fi
    git -C "$path" cat-file -e "$revision^{commit}" 2> /dev/null || git -C "$path" fetch -q origin
    git -C "$path" cat-file -e "$revision^{commit}" 2> /dev/null || die "$path does not have $revision"
    [[ " $* " == *" --no-checkout "* ]] || git -C "$path" checkout -q --detach "$revision"
    note "$name: ${revision:0:11}"
}
project PS5_Mesa "$MESA_REV" --no-checkout   # (its revision is exported by PS5_Vulkan's build: no files of its own)
project PS5_PayloadSDK "$SDK_REV" --no-checkout
# (Longshot Trinity) ps5/mihawkgen-patches over that revision: the files they change are made afresh from it each time
mihawkgen_patches=("$root"/ps5/mihawkgen-patches/*.patch)
mapfile -t mihawkgen_files < <(sed -n 's|^+++ b/||p' "${mihawkgen_patches[@]}" | sort -u)
[[ ! -d $projects/PS5_MihawkGen/.git ]] || git -C "$projects/PS5_MihawkGen" checkout -q -- "${mihawkgen_files[@]}"
project PS5_MihawkGen "$MIHAWKGEN_REV"
for patch in "${mihawkgen_patches[@]}"; do
    git -C "$projects/PS5_MihawkGen" apply "$patch" || die "$patch does not apply to PS5_MihawkGen ${MIHAWKGEN_REV:0:11}"
    note "$(basename "$patch")"
done
# (PS5_Vulkan looks for its forks beside itself: these name where they are here)
export PS5_PAYLOAD_SDK_FORK="$projects/PS5_PayloadSDK" PS5_MESA_FORK="$projects/PS5_Mesa"

step "PS5_Vulkan: its payload SDK"
sdk_pin=$(sed -n 's/^sdk_revision=//p' "$vulkan/tools/setup-native-dependencies.sh")
if [[ $(cat "$vulkan/.deps/native/ps5-payload-sdk/.ps5-sdk-revision" 2> /dev/null) == "$sdk_pin" ]]; then
    note "there already"
else
    # (zlib.net, where that script fetches zlib, gave a runner something else (2026-11-29): the same archive from zlib's
    # releases is put where the script looks first; it checks the archive's hash itself, and fetches again otherwise)
    zlib_version=$(sed -n 's/^zlib_version="\(.*\)"$/\1/p' "$vulkan/tools/setup-native-dependencies.sh")
    zlib_archive="$vulkan/.deps/native/zlib/zlib-$zlib_version.tar.gz"
    if [[ -n $zlib_version && ! -f $zlib_archive ]]; then
        mkdir -p "$(dirname "$zlib_archive")"
        curl -fsSL --retry 3 "https://github.com/madler/zlib/releases/download/v$zlib_version/zlib-$zlib_version.tar.gz" \
            -o "$zlib_archive" || rm -f -- "$zlib_archive"
    fi
    (cd "$vulkan" && run vulkan-sdk bash tools/setup-native-dependencies.sh)
fi

step "PS5_Vulkan: the tool that makes the console's executable, and libc.prx"
if [[ -x $vulkan/build/host/ps5-native-tool && -f $vulkan/runtime/libc.prx ]]; then
    note "there already"
else
    # (make goes on to PS5_Vulkan's own sample title, which the kit does not need: the two files are what counts)
    (cd "$vulkan" && make > "$logs/vulkan-make.log" 2>&1) || true
    [[ -x $vulkan/build/host/ps5-native-tool && -f $vulkan/runtime/libc.prx ]] ||
        { tail -n 30 "$logs/vulkan-make.log" >&2; die "PS5_Vulkan's make did not build them; the whole log: $logs/vulkan-make.log"; }
    note "done"
fi

step "RADV, the Vulkan driver, at PS5 Mesa ${MESA_REV:0:11} (the long step: 10 to 30 minutes the first time)"
archive="$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a"
export PKG_CONFIG_PATH="$vulkan/.deps/native/zlib/root/usr/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
mkdir -p "$vulkan/.deps/native/zlib/root/usr/lib/pkgconfig"
printf "prefix=%s\nlibdir=\${prefix}/lib\nincludedir=\${prefix}/include\nName: zlib\nDescription: zlib\nVersion: 1.3.2\nLibs: -L\${libdir} -lz\nCflags: -I\${includedir}\n" "$vulkan/.deps/native/zlib/root/usr" > "$vulkan/.deps/native/zlib/root/usr/lib/pkgconfig/zlib.pc"
(cd "$vulkan" && PS5_MESA_REVISION=$MESA_REV run radv bash tools/build-radv.sh release)
[[ -f $archive ]] || die "no RADV archive at $archive"

# (Longshot Trinity) ps5/mesa-patches over that revision. The driver keeps the revision as its build id, which names the
# console's shader caches: a patch here changes no compiled shader, so what is prepared stays (one that does must change the
# revision). Each patched file is made from the revision's own, so a second run, or a patch changed, starts from that
radv_patches=("$root"/ps5/mesa-patches/*.patch)
radv_patched="$vulkan/.deps/native/radv-release/.trinity-patches"   # (build-radv.sh deletes the folder when it builds again)
radv_stamp=$(cat "${radv_patches[@]}" | sha256sum | cut -d' ' -f1)
if [[ $(cat "$radv_patched" 2> /dev/null) == "$radv_stamp" ]]; then
    note "its patches: there already"
else
    radv_source="$vulkan/.deps/work/radv-src" radv_build="$vulkan/.deps/work/radv-build-ps5-release"
    [[ $(cat "$radv_source/.revision" 2> /dev/null) == "$MESA_REV" && -f $radv_build/build.ninja ]] ||
        die "RADV's source or build is not at ${MESA_REV:0:11}: delete $vulkan/.deps/native/radv-release and run this again"
    tree=$(mktemp -d)
    mapfile -t radv_files < <(sed -n 's|^+++ b/||p' "${radv_patches[@]}" | sort -u)
    git -C "$projects/PS5_Mesa" archive "$MESA_REV" "${radv_files[@]}" | tar -x -C "$tree"
    for patch in "${radv_patches[@]}"; do
        (cd "$tree" && GIT_CEILING_DIRECTORIES=$(dirname "$tree") git apply "$patch") || die "$patch does not apply to PS5_Mesa ${MESA_REV:0:11}"
        note "$(basename "$patch")"
    done
    for file in "${radv_files[@]}"; do
        cmp -s "$tree/$file" "$radv_source/$file" || cp "$tree/$file" "$radv_source/$file"
    done
    rm -rf -- "$tree"
    PATH="$vulkan/.deps/work/radv-clc-bin:$PATH" run radv-patches ninja -C "$radv_build" src/amd/vulkan/libvulkan_radeon.a
    cp "$radv_build/src/amd/vulkan/libvulkan_radeon.a" "$archive"
    printf '%s\n' "$radv_stamp" > "$radv_patched"
fi

step "the payload SDK the title is compiled with, at ${SDK_REV:0:11}"
sdk="$deps/ps5-payload-sdk"
# (Longshot Trinity) ps5/sdk-patches over that revision: installed again when a patch changes, its hash beside the revision
sdk_patches=("$root"/ps5/sdk-patches/*.patch)
sdk_stamp=$(cat "${sdk_patches[@]}" | sha256sum | cut -d' ' -f1)
if [[ $(cat "$sdk/.ps5-sdk-revision" 2> /dev/null) == "$SDK_REV" && $(cat "$sdk/.trinity-patches" 2> /dev/null) == "$sdk_stamp" ]]; then
    note "there already"
else
    tree=$(mktemp -d)
    git -C "$projects/PS5_PayloadSDK" archive "$SDK_REV" | tar -x -C "$tree"
    for patch in "${sdk_patches[@]}"; do
        (cd "$tree" && GIT_CEILING_DIRECTORIES=$(dirname "$tree") git apply "$patch") || die "$patch does not apply to PS5_PayloadSDK ${SDK_REV:0:11}"
        note "$(basename "$patch")"
    done
    rm -f -- "$sdk/.ps5-sdk-revision"   # (setup-sdk.sh leaves an SDK of the same revision as it is)
    run sdk bash "$tree/platform/tools/setup-sdk.sh" "$sdk" "$SDK_REV" "$deps/downloads"
    # (the release's import stubs come built: libSceVideoOut's is made again from the source 0002 adds two names to)
    PS5_PAYLOAD_SDK="$sdk" run sdk-videoout sh "$vulkan/tooling/prospero-clang18" -std=gnu11 -O2 -fPIC -c "$tree/sce_stubs/libSceVideoOut.c" -o "$tree/videoout.o"
    run sdk-videoout "$sdk/bin/prospero-lld" --shared -soname libSceVideoOut.sprx -o "$tree/libSceVideoOut.so" "$tree/videoout.o"
    install -m 0755 "$tree/libSceVideoOut.so" "$sdk/target/lib/libSceVideoOut.so"
    printf '%s\n' "$sdk_stamp" > "$sdk/.trinity-patches"
    rm -rf -- "$tree"
fi
[[ -x $sdk/bin/prospero-lld ]] || die "the payload SDK at $sdk is incomplete"
export PS5_PAYLOAD_SDK="$sdk" PS5_VULKAN="$vulkan" PS5_MIHAWKGEN="$projects/PS5_MihawkGen"
# (the renderer built with the play profile in ps5/profile, unless PS5_VK_PGO says otherwise: ps5/build.py)
if [[ -z ${PS5_VK_PGO+set} ]]; then
    xz -dc "$root/ps5/profile/renderer.profdata.xz" > "$root/.local/renderer.profdata"
    export PS5_VK_PGO="$root/.local/renderer.profdata"
fi
note "the renderer's play profile: ${PS5_VK_PGO:-off}"

step "the Vulkan, SPIR-V and VMA headers"
headers() {   # repository tag name
    local to="$deps/cpm/$3/$2"
    [[ -d $to/include ]] && return
    curl -fsSL --retry 5 --retry-all-errors --proto '=https' -o "$deps/downloads/$3-$2.tar.gz" "https://github.com/$1/archive/refs/tags/$2.tar.gz"
    mkdir -p "$to"
    tar -xzf "$deps/downloads/$3-$2.tar.gz" -C "$to" --strip-components=1
}
headers KhronosGroup/Vulkan-Headers "$VK_HEADERS" vulkanheaders
headers KhronosGroup/SPIRV-Headers "$SPIRV_HEADERS" spirv-headers
headers GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator "$VMA" vulkanmemoryallocator
note "there"

step "FFmpeg and zstd for the console (the game's movies, and the game file's compressed parts)"
run ffmpeg bash ps5/tools/build-ffmpeg.sh
run zstd bash ps5/tools/build-zstd.sh

step "the game's Rust for the console, and the translator for this PC (cargo; 5 to 15 minutes the first time)"
# (the Rust the workspace asks for, with the standard library's sources: build-rust.sh builds that library for the console.
# With rustup there it is installed and chosen here; without it, the cargo found is used as it is)
if command -v rustup > /dev/null; then
    run rust-toolchain rustup toolchain install "$RUST_VERSION" --profile minimal --component rust-src
    export RUSTUP_TOOLCHAIN=$RUST_VERSION
fi
run rust-console bash ps5/tools/build-rust.sh
run rust-builder cargo build --release -p longshot-builder
[[ -x $root/target/release/longshot-builder ]] || die "cargo did not leave target/release/longshot-builder"

step "the runtime and the renderer, compiled for the console (10 to 20 minutes the first time)"
[[ -n $jobs ]] || jobs=$(awk -v cores="$(nproc)" '/MemTotal/ { m = int($2 / 1572864); c = cores; j = c < m ? c : m; print j < 1 ? 1 : j }' /proc/meminfo)
note "$jobs files at once (--jobs)"
"$python" -I ps5/build.py --kit --jobs "$jobs" 2>&1 | tee "$logs/objects.log" | grep -E '^ps5:|FAILED' || true
grep -q '^ps5: .* 0 failed' "$logs/objects.log" || { tail -n 40 "$logs/objects.log" >&2; die "the kit's objects did not all compile; the whole log: $logs/objects.log"; }

step "the kit"
"$python" -I ps5/builder/make_kit.py ${out:+--out "$out"}

# (--prepare: the builder's packages carry ps5/prep, to prepare a title's shaders on the player's computer: x86-64 Linux programs,
# which Windows runs in WSL2 and a Mac in a VM. Not made for a kit that is only used here)
if [[ -n $prepare ]]; then
    step "the shader preparation the packages carry (10 to 20 minutes the first time)"
    [[ $(uname -m) == x86_64 ]] || die "--prepare: the packages' preparation is x86-64, this machine is $(uname -m)"
    kit=${out:-$root/dist/kit}
    run prep env -u PS5_VK_PGO bash ps5/prep/prep_linux.sh "$root" --pack="$kit/prep" "$root/.local/prep"
    cp ps5/prep/prepare_shaders.py "$kit/prep/"
    note "$(du -sm "$kit/prep" | cut -f1) MB"
fi
