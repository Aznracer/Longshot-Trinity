"""host/test_build.h (Longshot Trinity v1.4.7): a test build measures itself, a release does not. Which one it is goes by the README's row of the version in VERSION: "(a test, not
released)" or not. And each thing a test build measures by itself asks there, and has a switch of its own."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def main():
    version = read("VERSION").strip()
    row = re.search(r"^\| %s( \(a test, not released\))? \|" % re.escape(version), read("README.md"), re.M)
    assert row, "the README has no row for %s" % version
    now = int(re.search(r"^#define TRINITY_TEST_BUILD ([01])$", read("host/test_build.h"), re.M).group(1))
    assert now == (1 if row.group(1) else 0), "%s is %s, and host/test_build.h says %d" % (version, "a test" if row.group(1) else "a release", now)
    for path, what, also in (("gpu/vk/gpu_units.h", 'env_on_or("RX_VK_UNITS_TEST", normal)', " && TRINITY_TEST_UNITS"), ("gpu/vk/vk_gprof.cpp", 'env_on_or("RX_VK_PASS_TIMING_SELF", normal)', " && TRINITY_TEST_LOOKS"),
                             ("host/hos_thread.c", 'env_on_or("HOS_STAND_WATCH", normal)', ""), ("host/hos_thread.c", 'env_on_or("HOS_LATE_WATCH", normal)', " && TRINITY_TEST_LATE"), ("gpu/vk/vk_draw.cpp", 'env_on_or("RX_VK_NETWORK_TRIAL", normal)', " && TRINITY_TEST_NETWORK"),
                             ("gpu/vk/end_times.h", 'env_on_or("RX_VK_END_TIMES", normal)', " && TRINITY_TEST_ENDS"),
                             ("gpu/vk/vk_flicker.cpp", 'env_on_or("RX_VK_FLICKER_LOG", normal)', " && TRINITY_TEST_FLICKER")):
        text = read(path)
        at = text.index(what)
        assert re.search(r"(?:constexpr|const) int normal = TRINITY_TEST_BUILD%s;\n#else\n\s*(?:constexpr|const) int normal = 0;" % also, text[max(0, at - 400):at]), "%s: %s" % (path, what)
    for name in ("LOOKS", "SAMPLES", "UNITS", "ENDS", "NETWORK", "FLICKER", "CORES", "KEEP", "LATE", "HEAP"):
        assert re.search(r"^#define TRINITY_TEST_%s \d$" % name, read("host/test_build.h"), re.M), name
    assert 'getenv("HOS_PS5_SAMPLE")' in read("host/ps5/win32_ps5.c") and 'e = TRINITY_TEST_BUILD && TRINITY_TEST_SAMPLES ? "self,30,3700" : "";' in read("host/ps5/win32_ps5.c")
    print("PASS: %s is a %s, and measures itself%s" % (version, "test build" if now else "release", "" if now else " not at all"))


if __name__ == "__main__":
    main()
