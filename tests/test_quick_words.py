"""gpu/vk/quick_words.h: a driver bank's word by its place in the bound state (bank_words.h) and a texture's handle program without what it cleared at each call
(handle_eval.h) give what vk_bank.cpp driver_bank_word and Eden's EvaluateHandleProgram give, on random states and programs, malformed ones too. No GPU, no game.

And the translator's stamp does not hold them: they are used under the old names by a header the stamp leaves out (vk_shader.h), last in it."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
BROKEN = {   # (header, what is changed, into what: each must be caught)
    "a slot never kept is read": ("handle_eval.h", "slot < kSlots && (kept[slot / 64] >> (slot % 64) & 1) ? slots[slot] : 0u", "slot < kSlots ? slots[slot] : 0u"),
    "a shift by 32 or more": ("handle_eval.h", "r = b >= 32 ? 0u : a >> b", "r = a >> (b & 31)"),
    "an empty stack": ("handle_eval.h", "top -= top != stack;", "top--;"),
    "the word beside": ("bank_words.h", "(size_t)(place - 1) * 4", "(size_t)place * 4"),
    "a word of another program": ("vk_draw.cpp", "if (e.serial != s.prog.serial) e.serial", "if (false) e.serial"),
    "push constants taken for 0": ("vk_draw.cpp", "if (place == bank_words::kZero) place = bank_words::kAsk;", ""),
}


def between(text, a, b):
    i = text.index(a)
    return text[i:text.index(b, i)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    info = (VK / "eden/shader_recompiler/shader_info.h").read_text(encoding="utf-8")
    bank = (VK / "vk_bank.cpp").read_text(encoding="utf-8")
    texts = {n: (VK / n).read_text(encoding="utf-8") for n in ("handle_eval.h", "bank_words.h", "vk_draw.cpp", "quick_words.h", "vk_shader.h")}
    shader_h = texts["vk_shader.h"].rstrip().splitlines()
    assert shader_h[-1].startswith('#include "quick_words.h"'), "vk_shader.h: quick_words.h is not its last line: what comes after it sees the renamed names"
    sys.path.insert(0, str(ROOT / "ps5" / "pylib"))
    import translator_files
    assert not {"quick_words.h", "bank_words.h", "handle_eval.h", "vk_shader.h"} & set(translator_files.FILES)

    def build(where, changed=None):
        t = dict(texts)
        if changed:
            name, old, new = BROKEN[changed]
            assert t[name].count(old) == 1, "%s: %r is there %d times" % (name, old, t[name].count(old))
            t[name] = t[name].replace(old, new)
        draw = t["vk_draw.cpp"]
        (where / "shader_recompiler").mkdir(parents=True)
        files = {
            "handle_op.inc": between(info, "enum class HandleOp", "\n};") + "\n};\n",
            "evaluate.inc": "template <typename ReadCbuf, typename ReadStorage>\n" + block(info, "std::optional<u32> EvaluateHandleProgram(") + "\n",
            "shader_recompiler/shader_info.h": "#pragma once\n",
            "handle_eval.h": t["handle_eval.h"],
            "bank_words.h": t["bank_words.h"],
            "driver_bank_word.inc": block(bank, "uint32_t driver_bank_word(const NvnState& s") + "\n",
            "bank_compute.inc": between(draw, "struct BankCompute {", "// ---- (longshot) RX_VK_PROF_FINE=1"),
            "quick_inline.inc": block(t["quick_words.h"], "inline uint32_t driver_bank_word_quick(") + "\n",
            "bank_quick.inc": between(draw, "int16_t g_bank_places[2]", "/// (the replay's thread, as a recording begins)").replace("#define driver_bank_word driver_bank_word_quick\n", ""),
        }
        for n, text in files.items():
            (where / n).write_text(text, encoding="utf-8")
        exe = where / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-Wno-deprecated-enum-enum-conversion", "-I", str(where), str(ROOT / "tests" / "quick_words_test.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)

    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        r = build(d / "good")
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the quick answers differ"
        for i, name in enumerate(BROKEN):
            r = build(d / ("broken%d" % i), name)
            assert r.returncode != 0, "not caught: " + name
    print("PASS: the quick answers are the long ways', and %d broken variants are caught" % len(BROKEN))


if __name__ == "__main__":
    main()
