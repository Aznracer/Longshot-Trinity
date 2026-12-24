"""gpu/vk/vk_memory.cpp: the pin an import takes on the game's pages goes with it, whichever way it goes (Longshot Trinity).

import_pool backs and pins the pages (hos_ps5_commit_now); pinned pages are never given back though they hold only zeros. The idle
imports given back kept their pins: 0.8 to 1.1 GB of zeros held for the session. Checked in the source: every place that frees an
import's memory drops its pin, and import_pool keeps one only for an import it made."""
import re
import sys
from pathlib import Path

t = (Path(__file__).resolve().parents[1] / "gpu/vk/vk_memory.cpp").read_text(encoding="utf-8")
bad = []
start = t.index("bool import_pool(uint64_t lo, uint64_t hi, Pool& p) {")
body = t[start:t.index("\n} // namespace\n", start)]
after = body[body.index("hos_ps5_commit_now(ptr"):]
if "~Pin() { if (!made) import_unpin(lo, hi); }" not in after or re.search(r"return true;", after) or after.count("return pin.made = true;") != 2:
    bad.append("import_pool: an import not made keeps its pin, or one made loses it")
if t.count("hos_ps5_commit_now(") != 2 or t.count("hos_ps5_gpu_unpin(") != 2:
    bad.append("a pin taken or dropped outside import_pool and import_unpin")
rest = t[t.index("\n} // namespace\n", start):]
for m in re.finditer(r"vkFreeMemory\(dev\.device, [^;]*pieces[^;]*;|for \(VkDeviceMemory \w+ : [^)]*pieces\)[^;]*;", rest):
    if "import_unpin(" not in rest[m.end():m.end() + 260]:
        bad.append("an import freed keeps its pin: " + rest[m.start():m.end()][:90])
print("\n".join("FAIL: " + b for b in bad) or "import pins: ok (%d places)" % t.count("import_unpin("))
sys.exit(bool(bad))
