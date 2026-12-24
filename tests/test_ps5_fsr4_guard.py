"""Check PS5 native Vulkan FSR 4 integration guards: PC path preserved, B_DIRECT drained, no binary weights committed."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    vk_fsr4 = (ROOT / "gpu/vk/vk_fsr4.cpp").read_text(encoding="utf-8")
    for marker in ("#ifndef __PROSPERO__", "#else   // (__PROSPERO__)", "#endif", "LONGSHOT_FSR"):
        if marker not in vk_fsr4:
            raise SystemExit(f"FAIL: gpu/vk/vk_fsr4.cpp missing {marker}")

    pc_part, ps5_part = vk_fsr4.split("#else   // (__PROSPERO__)", 1)
    if "Fsr411::Upscaler" not in ps5_part or '::mkwvk::rec::boundary(::mkwvk::rec::B_DIRECT)' not in ps5_part:
        raise SystemExit("FAIL: PS5 branch in gpu/vk/vk_fsr4.cpp missing Fsr411::Upscaler or B_DIRECT barrier")
    if "s.upscaler->Record(fr)" not in ps5_part or ps5_part.index("B_DIRECT") > ps5_part.index("s.upscaler->Record(fr)"):
        raise SystemExit("FAIL: B_DIRECT barrier must precede s.upscaler->Record(fr)")
    # (asked for by its switch alone: never a preset's pick, a stop of the row or its Auto, which would save it)
    if 'env_switch("RX_VK_FSR4") > 0' not in ps5_part or "g_why = FSR_NO_MODEL;" not in ps5_part:
        raise SystemExit("FAIL: PS5 FSR 4 must be off unless RX_VK_FSR4 asks, and give way to the row's upscaler when it fails")
    for name, line in (("vk_main.cpp", "hw.fsr4_built = fsr4_built();"), ("vk_menu.cpp", "ur::fsr4_bits(fsr4_why() == FSR_OK) |")):
        text = (ROOT / "gpu/vk" / name).read_text(encoding="utf-8")
        if "#ifndef __PROSPERO__" not in text[max(0, text.index(line) - 200):text.index(line)]:
            raise SystemExit(f"FAIL: gpu/vk/{name} offers FSR 4 to the PS5's presets or Upscaler row")
    if "amd_fidelityfx" not in pc_part:
        raise SystemExit("FAIL: PC branch in gpu/vk/vk_fsr4.cpp must keep upstream FidelityFX path")

    fsr4_dir = ROOT / "gpu/vk/fsr4"
    for req in ("fsr411.h", "fsr411.cpp"):
        if not (fsr4_dir / req).is_file():
            raise SystemExit(f"FAIL: missing gpu/vk/fsr4/{req}")
    bins = [p.name for p in fsr4_dir.rglob("*") if p.suffix.lower() in (".spv", ".bin", ".dll", ".so")]
    if bins:
        raise SystemExit(f"FAIL: binary/asset files must not be committed in gpu/vk/fsr4: {bins}")

    build_py = (ROOT / "ps5/build.py").read_text(encoding="utf-8")
    if "fsr411.cpp" not in build_py or "fsr4_fsr411.o" not in build_py:
        raise SystemExit("FAIL: ps5/build.py does not compile gpu/vk/fsr4/fsr411.cpp -> fsr4_fsr411.o")

    print("ok: PS5 native Vulkan FSR 4 integration keeps PC path, drains B_DIRECT, and commits source only")
    return 0


if __name__ == "__main__":
    sys.exit(main())
