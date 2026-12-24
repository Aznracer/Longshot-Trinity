#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
# The console's shaders and pipelines prepared for a title folder, by the driver and renderer beside this file (prep_linux.sh
# made them): cache/ and radv-shader-cache/ in the title folder, as the PS5's first start leaves them.
#   sh run.sh <title folder>
# Nothing is installed and no GPU is used. Run by prepare_shaders.py; a stopped run goes on from what is done.
set -u
here=$(cd -- "$(dirname -- "$0")" && pwd) || exit 1
title=$(cd -- "${1:?a title folder}" && pwd) || exit 1
[ -f "$title/longshot_shaders.bin" ] || { echo "prepare: no longshot_shaders.bin in $title" >&2; exit 1; }
if [ "$(uname -m)" != "$(cat "$here/arch")" ]; then
    # (an x86-64 build on an ARM machine: its emulation, Rosetta in the Mac's VM, runs it, or this first try says that it does not)
    echo "made for $(cat "$here/arch"), run on $(uname -m)"
fi
run="$title/.prep-run"
clean() { rm -rf "$run" "$title/.prep-ld" "$title/.prep-home"; }
stopped() { clean; exit 130; }
clean
mkdir -p "$run" || exit 1
trap stopped INT TERM HUP
printf '{ "file_format_version": "1.0.1", "ICD": { "library_path": "%s/lib/libvulkan_radeon.so", "api_version": "1.4.0" } }\n' "$here" > "$run/driver.json"
# (the program is started by the loader copied here: the renderer keeps cache/ in the folder of the program that runs)
cp "$here/lib/ld.so" "$title/.prep-ld" && chmod 755 "$title/.prep-ld" || { clean; exit 1; }
start=$(date +%s)
(
    cd "$title" || exit 1
    VK_DRIVER_FILES="$run/driver.json" ./.prep-ld --library-path "$here/lib" "$here/bin/longshot-prep" "$title" 2> "$run/log"
    echo "$?" > "$run/exit"
) | grep -E '^@@(stage|progress|done|error)'
code=$(cat "$run/exit" 2> /dev/null || echo 1)
grep -E "program cache|precompile:|not translated|FATAL" "$run/log" | cut -c1-240 | tail -8
if [ "$code" != 0 ] || [ ! -d "$title/cache" ] || [ ! -d "$title/radv-shader-cache" ]; then
    tail -30 "$run/log"
    echo "prepare: the preparation did not finish (exit $code). Run it again: it goes on from what is done" >&2
    clean
    [ "$code" != 0 ] || code=1
    exit "$code"
fi
# (the driver cache's folder as the console names it: the record the console's start compares, gpu/vk/driver_cache_env.h)
tab=$(printf '\t')
[ ! -f "$title/cache/longshot_driver_env.txt" ] ||
    sed -i "s#Mesa's cache in [^$tab]* (mesa_shader_cache_db)#Mesa's cache in /app0/radv-shader-cache (mesa_shader_cache_db)#" "$title/cache/longshot_driver_env.txt"
clean
echo "prepared in $((($(date +%s) - start) / 60)) minutes"
