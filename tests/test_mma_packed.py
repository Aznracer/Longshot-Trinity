"""The software matrix multiply with its sums made two at a time (gpu/vk/mma_packed.h), a pass over a finished program's SPIR-V.

The game's own upscaler is the longest single piece of a frame on a PS5 Pro, and three quarters of it is this multiply. The pass changes the
64 f32 multiply-adds of a lane into 32 f16 pairs. Without a GPU this checks what can be checked:

- the self-test's program (vk_coopmat.cpp software_test_shader) and the emitter's (DefineSoftwareMatrixFunction, as games' programs get it), with B
  through workgroup memory and through shuffles: the pass finds the function, and what it gives passes spirv-val;
- both programs run here, lane by lane (a small SPIR-V interpreter, 128 lanes in four subgroups), on a network's kind of numbers: the changed one's
  sums are the same matrix product: within ten f16 roundings of the exact sum, where a lane or a word taken for another is off by whole values, and on
  average no more than three times as far from the exact sum as the unchanged form's;
- small whole numbers, whose sums f16 holds exactly: the same words as the unchanged form's, every one;
- a program without the multiply, the loop form, and code cut short or changed inside are left alone, with a reason.
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between
import test_mma_software as software

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--headers", "{spirv_headers}", "--spirv-val", "{spirv_val}"]
RUN_ALL_SKIP = {"windows": "needs spirv-val: checked on Linux"}
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/vk"

SOURCE = r"""
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <sirit/sirit.h>
#include "shader_recompiler/backend/spirv/mma_software.h"
#include "mma_packed.h"
using namespace Sirit;
@SHADER@
static int failed = 0;
static void check(bool ok, const char* what) { std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what); failed += !ok; }

// ---- f16, by way of double (a product of two f16 is exact in it; a sum with a third is, but for one case in 2^40)
static double from_half(uint32_t h) {
    const int e = h >> 10 & 31, m = h & 1023;
    const double v = e == 31 ? (m ? NAN : INFINITY) : e ? std::ldexp(1024.0 + m, e - 25) : std::ldexp((double)m, -24);
    return h & 0x8000 ? -v : v;
}
static uint32_t to_half(double v) {
    const uint32_t sign = std::signbit(v) ? 0x8000 : 0;
    v = std::fabs(v);
    if (std::isnan(v)) return 0x7e00;
    if (v >= 65520.0) return sign | 0x7c00;
    if (v < std::ldexp(1.0, -14)) return sign | (uint32_t)std::nearbyint(std::ldexp(v, 24));
    int e;
    std::frexp(v, &e);   // (v = f * 2^e, f in [0.5, 1))
    uint32_t m = (uint32_t)std::nearbyint(std::ldexp(v, 11 - e));   // (1024 .. 2048)
    if (m == 2048) m = 1024, e++;
    return sign | (uint32_t)(e + 14) << 10 | (m - 1024);
}
static float as_float(uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }
static uint32_t as_bits(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }

// ---- The interpreter: every lane of one 128-lane workgroup in step (the program's branches are the same for all). A value is up to four words
struct Machine {
    static constexpr uint32_t kLanes = 128;
    using Value = std::array<uint32_t, 4>;
    struct Ins { uint32_t op; std::vector<uint32_t> w; };
    struct Pointer { int space = 0; std::vector<uint32_t> at; };   // (1 storage buffer, 2 workgroup, 3 function, 4 input; the words' places)
    std::vector<Ins> code;
    std::map<uint32_t, size_t> labels, functions;
    std::map<uint32_t, uint32_t> builtin, half_type, vector_of, vector_n, constants;
    std::map<uint32_t, std::vector<Value>> v;
    std::map<uint32_t, Pointer> pointers;
    std::map<uint32_t, uint32_t> result_type;
    std::vector<uint32_t>& buffer;
    std::vector<uint32_t> shared = std::vector<uint32_t>(4096, 0xdeadbeef);
    std::map<uint32_t, std::vector<Value>> locals;
    uint32_t entry = 0, group = 0, lanes = 0;
    std::map<uint32_t, uint32_t> pointee, storage;
    int counted = 0;   // (multiply-adds run, a lane)

    Machine(const std::vector<uint32_t>& spirv, std::vector<uint32_t>& data) : buffer(data) {
        for (size_t at = 5; at < spirv.size();) {
            const uint32_t n = spirv[at] >> 16;
            code.push_back({spirv[at] & 0xffff, {spirv.begin() + (long)at + 1, spirv.begin() + (long)(at + n)}});
            at += n;
        }
        for (size_t k = 0; k < code.size(); k++) {
            const auto& [op, w] = code[k];
            if (op == 15) entry = w[1];
            else if (op == 16 && w[1] == 17) lanes = w[2];
            else if (op == 71 && w[1] == 11) builtin[w[0]] = w[2];
            else if (op == 22) half_type[w[0]] = w[1] == 16;
            else if (op == 23) vector_of[w[0]] = w[1], vector_n[w[0]] = w[2], half_type[w[0]] = half_type[w[1]];
            else if (op == 32) storage[w[0]] = w[1], pointee[w[0]] = w[2];
            else if (op == 43) constants[w[1]] = w[2];
            else if (op == 54) functions[w[1]] = k;
            else if (op == 248) labels[w[0]] = k;
            else if (op == 59 && w[2] != 7) pointers[w[1]] = {w[2] == 12 ? 1 : w[2] == 4 ? 2 : 4, {w[1]}};
        }
    }
    Value get(uint32_t id, uint32_t lane) {
        if (const auto c = constants.find(id); c != constants.end()) return {c->second, 0, 0, 0};
        const auto it = v.find(id);
        if (it == v.end()) { std::printf("FAIL: value %u is read before it is made\n", id); std::exit(1); }
        return it->second[lane];
    }
    bool is_half(uint32_t type) { return half_type.count(type) && half_type[type]; }
    uint32_t width(uint32_t type) { return vector_n.count(type) ? vector_n[type] : 1; }
    std::vector<Value> run(size_t k, const std::vector<uint32_t>& args) {
        std::vector<uint32_t> params;
        for (;; k++) {
            const auto& [op, w] = code[k];
            const auto each = [&](auto f) {
                std::vector<Value> out(kLanes);
                for (uint32_t l = 0; l < lanes; l++) out[l] = f(l);
                v[w[1]] = std::move(out);
            };
            switch (op) {
            case 54: case 247: case 246: case 224: break;
            case 55: v[w[1]] = v[args[params.size()]]; params.push_back(w[1]); break;
            case 248: break;
            case 59: locals[w[1]] = std::vector<Value>(kLanes), pointers[w[1]] = {3, {w[1]}}; break;
            case 249: k = labels[w[0]] - 1; break;
            case 250: k = labels[get(w[0], 0)[0] ? w[1] : w[2]] - 1; break;
            case 253: return {};
            case 254: { std::vector<Value> out(kLanes); for (uint32_t l = 0; l < lanes; l++) out[l] = get(w[0], l); return out; }
            case 57: {
                std::vector<uint32_t> given(w.begin() + 3, w.end());
                for (const uint32_t g : given) if (!v.count(g)) { std::vector<Value> c(kLanes); for (uint32_t l = 0; l < lanes; l++) c[l] = get(g, l); v[g] = c; }
                auto out = run(functions[w[2]], given);
                v[w[1]] = std::move(out);
                break;
            }
            case 65: {   // (access chain: a word of the buffer, or of the tiles)
                Pointer p = pointers[w[2]];
                std::vector<uint32_t> at(kLanes);
                for (uint32_t l = 0; l < lanes; l++)
                    at[l] = p.space == 1 ? get(w[4], l)[0] : get(w[3], l)[0] * 4 + (w.size() > 4 ? get(w[4], l)[0] : 0);
                pointers[w[1]] = {p.space, at};
                break;
            }
            case 61: {
                const Pointer p = pointers[w[2]];
                const uint32_t n = width(w[0]);
                if (p.space == 4) each([&](uint32_t l) -> Value {
                    const uint32_t b = builtin[w[2]];
                    return b == 28 ? Value{group * lanes + l, 0, 0, 0} : b == 41 ? Value{l % 32} : b == 40 ? Value{l / 32} : (std::printf("FAIL: input %u\n", b), std::exit(1), Value{});
                });
                else if (p.space == 3) v[w[1]] = locals[p.at[0]];
                else each([&](uint32_t l) { Value x{}; for (uint32_t c = 0; c < n; c++) x[c] = (p.space == 1 ? buffer : shared).at(p.at[l] + c); return x; });
                break;
            }
            case 62: {
                const Pointer p = pointers[w[0]];
                for (uint32_t l = 0; l < lanes; l++) {
                    const Value x = get(w[1], l);
                    if (p.space == 3) locals[p.at[0]][l] = x;
                    else (p.space == 1 ? buffer : shared).at(p.at[l]) = x[0];
                }
                break;
            }
            case 80: each([&](uint32_t l) { Value x{}; size_t c = 0; for (size_t i = 2; i < w.size(); i++) x[c++] = get(w[i], l)[0]; return x; }); break;
            case 81: each([&](uint32_t l) { return Value{get(w[2], l)[w[3]]}; }); break;
            case 115: each([&](uint32_t l) { const uint32_t x = get(w[2], l)[0]; return Value{is_half(w[0]) ? to_half(as_float(x)) : as_bits((float)from_half(x))}; }); break;
            case 124: each([&](uint32_t l) {   // (bitcast: a word to two halves, two halves to a word, or a word to itself)
                const Value x = get(w[2], l);
                if (is_half(w[0]) && width(w[0]) == 2) return Value{x[0] & 0xffff, x[0] >> 16};
                return result_type[w[2]] && is_half(result_type[w[2]]) && width(result_type[w[2]]) == 2 ? Value{x[0] | x[1] << 16} : x;
            }); break;
            case 128: each([&](uint32_t l) { return Value{get(w[2], l)[0] + get(w[3], l)[0]}; }); break;
            case 132: each([&](uint32_t l) { return Value{get(w[2], l)[0] * get(w[3], l)[0]}; }); break;
            case 129: case 133: each([&](uint32_t l) {
                const Value a = get(w[2], l), b = get(w[3], l);
                Value x{};
                for (uint32_t c = 0; c < width(w[0]); c++) x[c] = to_half(op == 129 ? from_half(a[c]) + from_half(b[c]) : from_half(a[c]) * from_half(b[c]));
                return x;
            }); counted += op == 133; break;
            case 176: each([&](uint32_t l) { return Value{get(w[2], l)[0] < get(w[3], l)[0]}; }); break;
            case 194: each([&](uint32_t l) { return Value{get(w[2], l)[0] >> get(w[3], l)[0]}; }); break;
            case 196: each([&](uint32_t l) { return Value{get(w[2], l)[0] << get(w[3], l)[0]}; }); break;
            case 199: each([&](uint32_t l) { return Value{get(w[2], l)[0] & get(w[3], l)[0]}; }); break;
            case 345: each([&](uint32_t l) { return get(w[3], l / 32 * 32 + get(w[4], l)[0] % 32); }); break;
            case 346: each([&](uint32_t l) { return get(w[3], l ^ get(w[4], l)[0]); }); break;
            case 365: each([&](uint32_t l) { return get(w[3], l / 4 * 4 + get(w[4], l)[0]); }); break;
            case 12: {
                const uint32_t f = w[3];
                if (f == 62) each([&](uint32_t l) { const uint32_t x = get(w[4], l)[0]; return Value{as_bits((float)from_half(x & 0xffff)), as_bits((float)from_half(x >> 16))}; });
                else if (f == 58) each([&](uint32_t l) { const Value x = get(w[4], l); return Value{to_half(as_float(x[0])) | to_half(as_float(x[1])) << 16}; });
                else if (f == 50) counted++, each([&](uint32_t l) {
                    const Value a = get(w[4], l), b = get(w[5], l), c = get(w[6], l);
                    if (!is_half(w[0])) return Value{as_bits(std::fma(as_float(a[0]), as_float(b[0]), as_float(c[0])))};
                    Value x{};
                    for (uint32_t i = 0; i < width(w[0]); i++) x[i] = to_half(std::fma(from_half(a[i]), from_half(b[i]), from_half(c[i])));
                    return x;
                });
                else { std::printf("FAIL: GLSL.std.450 %u is not known here\n", f); std::exit(1); }
                break;
            }
            default: std::printf("FAIL: instruction %u is not known here\n", op); std::exit(1);
            }
            if (w.size() > 1 && op != 54 && op != 62 && op != 248 && op != 249 && op != 250 && op != 246 && op != 247) result_type[w[1]] = w[0];
        }
    }
    void dispatch(uint32_t groups) { for (group = 0; group < groups; group++) run(functions[entry], {}); }
};

static void place_a(int t, int e, int& r, int& k) { const int g = t / 4, i = t % 4; r = g + ((e >> 1) & 1) * 8; k = 2 * i + (e & 1) + (e >> 2) * 8; }
static void place_b(int t, int e, int& k, int& n) { const int g = t / 4, i = t % 4; k = 2 * i + (e & 1) + (e >> 1) * 8; n = g; }
static void place_c(int t, int e, int& r, int& n) { const int g = t / 4, i = t % 4; r = g + (e >> 1) * 8; n = 2 * i + (e & 1); }

/// Every sum's distance from the exact one: the share of ten roundings at most, and the mean square in roundings of the sum's own size
struct Off { double worst = 0, mean = 0; };
static Off off(const std::vector<uint32_t>& d, uint32_t warps) {
    Off o;
    const auto at = [&](uint32_t word, int upper) { return from_half(upper ? d[word] >> 16 : d[word] & 0xffff); };
    for (uint32_t warp = 0; warp < warps; warp++) {
        double a[16][16], b[16][8];
        for (int t = 0; t < 32; t++) {
            const uint32_t lane = (warp * 32 + (uint32_t)t) * 8;
            for (int e = 0, r, k; e < 8; e++) place_a(t, e, r, k), a[r][k] = at(lane + (uint32_t)e / 2, e & 1);
            for (int e = 0, k, n; e < 4; e++) place_b(t, e, k, n), b[k][n] = at(lane + 4 + (uint32_t)e / 2, e & 1);
        }
        for (int t = 0; t < 32; t++)
            for (int e = 0, r, n; e < 4; e++) {
                place_c(t, e, r, n);
                const double c = at((warp * 32 + (uint32_t)t) * 8 + 6 + (uint32_t)e / 2, e & 1);
                double sum = c, size = 0;
                for (int k = 0; k < 16; k++) sum += a[r][k] * b[k][n], size += std::fabs(a[r][k] * b[k][n]);
                const double got = at(8 * kSoftwareTestLanes + (warp * 32 + (uint32_t)t) * 2 + (uint32_t)e / 2, e & 1);
                o.worst = std::max(o.worst, std::isfinite(got) ? std::fabs(got - sum) / ((10 * size + std::fabs(c)) * 0x1p-11 + 0x1p-20) : 1e9);
                const double unit = (got - sum) / ((size + std::fabs(c)) * 0x1p-11 + 0x1p-20);
                o.mean += unit * unit / (warps * 128.0);
            }
    }
    o.mean = std::sqrt(o.mean);
    return o;
}

int main(int argc, char** argv) {
    using Form = Shader::Backend::SPIRV::SoftwareMmaForm;
    const std::string folder = argv[1];
    const auto save = [&](const std::string& name, const std::vector<uint32_t>& w) { std::ofstream(folder + "/" + name, std::ios::binary).write((const char*)w.data(), (long)w.size() * 4); };
    for (int k = 2; k < argc; k++) {   // (the emitter's programs)
        std::ifstream in(argv[k], std::ios::binary | std::ios::ate);
        std::vector<uint32_t> w((size_t)in.tellg() / 4);
        in.seekg(0), in.read((char*)w.data(), (long)w.size() * 4);
        const auto r = mkwvk::mma_packed::rewrite(w);
        std::printf("EMITTED %s %d %s\n", argv[k], r.functions, r.functions ? "changed" : r.why);
        if (r.functions) save("emitted" + std::to_string(k) + ".spv", r.code);
    }
    for (const bool staged : {true, false})
        for (const bool quad : {true, false}) {
            const std::string name = std::string(staged ? "B through workgroup memory" : "B through shuffles") + (quad ? ", A through quads" : ", A through shuffles");
            const auto before = software_test_shader(Form::UnrolledF16, quad, staged);
            const auto r = mkwvk::mma_packed::rewrite(before);
            check(r.functions == 1 && r.calls == 1, (name + ": the function found, and its one call").c_str());
            if (r.code.empty()) continue;
            save("self" + std::to_string(staged) + std::to_string(quad) + ".spv", r.code);
            const uint32_t warps = 64;
            uint32_t x = 0x1234567;
            const auto next = [&] { x ^= x << 13, x ^= x >> 17, x ^= x << 5; return x; };
            for (int kind = 0; kind < 2; kind++) {
                std::vector<uint32_t> data(10 * kSoftwareTestLanes, 0);
                const auto half = [&]() -> uint32_t {
                    if (kind) return to_half((double)((int)(next() % 9) - 4));   // (small whole numbers)
                    return (next() & 0x8000) | (10 + next() % 10) << 10 | (next() & 0x3ff);
                };
                for (uint32_t i = 0; i < warps * 256; i++) { const uint32_t lo = half(); data[i] = lo | half() << 16; }
                std::vector<uint32_t> one = data, two = data;
                Machine m1(before, one), m2(r.code, two);
                m1.dispatch(warps * 32 / m1.lanes), m2.dispatch(warps * 32 / m2.lanes);
                const Off a = off(one, warps), b = off(two, warps);
                if (kind) {
                    check(one == two && b.worst == 0, (name + ": small whole numbers: the same words, and exact").c_str());
                } else {
                    std::printf("%s: from the exact sum, one at a time %.3f roundings on average and %.0f %% of the bound at most; two at a time %.3f and %.0f %%\n", name.c_str(),
                                a.mean, a.worst * 100, b.mean, b.worst * 100);
                    check(b.worst <= 1.0 && a.worst <= 1.0, (name + ": every sum within ten f16 roundings").c_str());
                    check(b.mean <= 3 * a.mean, (name + ": no more than three times the unchanged form's distance on average").c_str());
                    check(m1.counted == 2 * m2.counted && m2.counted == 32 * (int)(warps * 32 / m2.lanes), (name + ": half the multiply-adds").c_str());
                }
            }
        }
    const auto loop = mkwvk::mma_packed::rewrite(software_test_shader(Form::Loop, false, false));
    check(loop.code.empty() && *loop.why, "the loop form is left alone");
    const auto whole = software_test_shader(Form::UnrolledF16, true, true);
    check(mkwvk::mma_packed::rewrite({}).code.empty() && mkwvk::mma_packed::rewrite({whole.begin(), whole.begin() + (long)whole.size() / 2}).code.empty(), "no code, and half a program, are left alone");
    // (any one multiply-add reading another half or another sum: not the form known, so not changed; never changed into something else)
    int kept = 0, tried = 0, wrong = 0;
    std::vector<uint32_t> data(10 * kSoftwareTestLanes, 0);
    for (uint32_t i = 0; i < 8 * 128; i++) data[i] = to_half((double)((int)(i * 7919u % 9) - 4)) | to_half((double)((int)(i * 104729u % 7) - 3)) << 16;
    std::vector<uint32_t> fmas;
    for (size_t at = 5; at < whole.size(); at += whole[at] >> 16) if ((whole[at] & 0xffff) == 12 && whole[at + 4] == 50) fmas.push_back((uint32_t)at);
    for (size_t k = 0; k + 1 < fmas.size(); k += 3) {
        auto changed = whole;
        std::swap(changed[fmas[k] + 5 + k % 2], changed[fmas[k + 1] + 5 + k % 2]);   // (two multiply-adds' factors changed over)
        const auto r = mkwvk::mma_packed::rewrite(changed);
        tried++;
        if (r.code.empty()) { kept++; continue; }
        auto one = data, two = data;
        Machine m1(changed, one), m2(r.code, two);
        m1.dispatch(1), m2.dispatch(1);
        wrong += one != two;
    }
    std::printf("programs with two factors changed over: %d, %d left alone\n", tried, kept);
    check(tried > 15 && !wrong, "a program changed inside is left alone, or still gives its own sums");
    return failed != 0;
}
"""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="c++")
    parser.add_argument("--headers", default="")
    parser.add_argument("--spirv-val", default="spirv-val")
    args = parser.parse_args()
    cut = between((VK / "vk_coopmat.cpp").read_text(encoding="utf-8"), "constexpr uint32_t kSoftwareTestLanes", "/// The fragments the forms are compared on")
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        emitted = folder / "emitted"
        emitted.mkdir()
        software.emitter(args.cxx, args.headers, args.spirv_val, emitted)
        programs = sorted(str(p) for p in emitted.glob("*.spv"))
        exe = software.compile_fixture(args.cxx, SOURCE.replace("@SHADER@", cut), [f"-I{VK}", *software.sirit_flags(args.headers)], folder, "packed")
        run = subprocess.run([str(exe), str(folder), *programs], capture_output=True, text=True)
        print(run.stdout, end="")
        if run.returncode:
            raise SystemExit(run.stderr or "FAIL: the packed multiplies")
        lines = [line.split(" ", 3) for line in run.stdout.splitlines() if line.startswith("EMITTED")]
        if not any(line[2] == "1" for line in lines):
            raise SystemExit("FAIL: none of the emitter's programs was changed")
        for spv in sorted(folder.glob("*.spv")):
            software.validate(args.spirv_val, spv, f"packed: {spv.name}")
        print(f"PASS: {len(list(folder.glob('*.spv')))} changed programs, {sum(line[2] == '1' for line in lines)} of the emitter's: spirv-val")
        coopmat = (VK / "vk_coopmat.cpp").read_text(encoding="utf-8")
        assert "if (form == SoftwareMmaForm::UnrolledF16) try_packed(quad, spirv::mma_software_staged_b != 0);" in coopmat
        progcache = (VK / "vk_progcache.cpp").read_text(encoding="utf-8")
        assert progcache.count("packed_network_keep(packed_network_id(") == 3
        draw = (VK / "vk_draw.cpp").read_text(encoding="utf-8")
        assert "if (upscaler && !optimized) packed_network_make(p);" in draw
        assert "if (code.empty() && !program_cache_code_of(*q, code)) return logf(" in draw   # (its pipeline made by its module's identifier, its code never read)
        print("PASS: tried where the form it changes is chosen, the code kept wherever a program is read, the pipeline asked for by the dispatch")


if __name__ == "__main__":
    main()
