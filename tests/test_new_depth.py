"""Where a new depth image begins (Longshot Trinity v1.5.0, gpu/vk/new_depth.h, after Longshot Oberon's sky fix by rimidalv333): one half the size of a screen's at the far plane, in
every resolution the game takes; the screen's own, a quarter-size one, a square shadow map and one made before any screen's at 0. And that the renderer asks it, on the console alone."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CODE = r"""
#include "new_depth.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
int main() {
    mkwvk::new_depth::Screens s;
    CHECK(s.start(1280, 720) == 0.0f);              // (a screen's, the first)
    CHECK(s.start(640, 360) == 1.0f);
    CHECK(s.start(2560, 1440) == 0.0f && s.start(1280, 720) == 1.0f && s.start(640, 360) == 1.0f && s.start(320, 180) == 0.0f);
    CHECK(s.start(1746, 982) == 0.0f && s.start(873, 491) == 1.0f && s.start(436, 245) == 0.0f && s.start(437, 246) == 0.0f);   // (Oberon's sizes; the quarter one washed the picture white)
    CHECK(s.start(2560, 1080) == 0.0f && s.start(1280, 540) == 1.0f);
    CHECK(s.start(2200, 2200) == 0.0f && s.start(1100, 1100) == 0.0f && s.start(384, 384) == 0.0f && s.start(16, 9) == 0.0f);
    for (uint32_t i = 0; i < 100; i++) s.start(3000 + 2 * i, 1000);                                                             // (more than it holds: no harm)
    CHECK(s.n == mkwvk::new_depth::Screens::kMost && s.start(1280, 720) == 1.0f);
    std::puts("PASS: where a new depth image begins");
}
"""


def main():
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.cpp", Path(d) / "t"
        c.write_text(CODE, encoding="utf-8")
        subprocess.run(["c++", "-std=c++20", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", f"-I{ROOT / 'gpu/vk'}", str(c), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    tex = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    at = tex.index("start = screens.start(x.width, x.height);")
    assert "#ifdef __PROSPERO__" in tex[at - 900:at] and "const VkClearDepthStencilValue z{start, 0};" in tex[at:at + 700]


if __name__ == "__main__":
    main()
