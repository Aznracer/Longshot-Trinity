#!/usr/bin/env python3
"""ps5/mesa-patches/0005-refused-shaders.patch: a pipeline whose shader has no memory is refused and never cached, and the patch
changes nothing a prepared shader depends on: no compiler file, no line of a pipeline's or a shader's hash, no trait the compiler
reads. (That it applies is build_kit.sh's to see.)"""
import re
import sys
from pathlib import Path

PATCH = (Path(__file__).resolve().parents[1] / "ps5/mesa-patches/0005-refused-shaders.patch").read_text(encoding="utf-8")


def problems(text):
    files = re.findall(r"^\+\+\+ b/(\S+)", text, re.M)
    changed = [l for l in text.splitlines() if re.match(r"[+-](?![+-]{2} )", l)]
    out = ["a compiler file: " + f for f in files if re.match(r"src/(amd/(compiler|common)|compiler)/", f)]
    out += ["a hash or a compiler trait: " + l for l in changed if re.search(r"blake3_(init|update|final)|compiler_info\.(has|key)", l)]
    for need in ("VK_ERROR_OUT_OF_DEVICE_MEMORY", "if (num_shaders == 0) {", "if (result == VK_SUCCESS && !skip_shaders_cache) {",
                 "info->has_zero_index_buffer_bug = model.has_zero_index_buffer_bug;"):
        if not any(l.startswith("+") and need in l for l in changed): out.append("not there: " + need)
    return out


def main():
    found = problems(PATCH)
    if found: sys.exit("FAIL: " + "; ".join(found))
    # (and the check itself: each of these must be caught)
    for broken in (PATCH.replace("+++ b/src/amd/vulkan/radv_pipeline_cache.c", "+++ b/src/amd/common/radv_pipeline_cache.c"),
                   PATCH + "\n+         _mesa_blake3_update(&ctx, &gs_policy, sizeof(gs_policy));\n",
                   PATCH + "\n+   info->compiler_info.has_ngg_fully_culled_bug = true;\n",
                   PATCH.replace("+   if (result == VK_SUCCESS && !skip_shaders_cache) {", "+   if (!skip_shaders_cache) {")):
        if not problems(broken): sys.exit("FAIL: a broken patch passes")
    print("PASS: a shader without memory is refused and not cached, and prepared shaders stay valid")
    return 0


if __name__ == "__main__":
    sys.exit(main())
