// (Longshot Trinity v0.8.96) gpu/vk/handle_eval.h and gpu/vk/bank_words.h against what they stand in for: Eden's EvaluateHandleProgram and vk_bank.cpp's
// driver_bank_word, cut from the sources by tests/test_quick_words.py beside stand-ins for the rest
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

using u32 = uint32_t;
using s32 = int32_t;
namespace Shader {
#include "handle_op.inc"
#include "evaluate.inc"
}
#include "handle_eval.h"
#include "bank_words.h"

#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)

namespace mkwvk {
constexpr int kNvnStages = 8;
struct nvn_prog { uint64_t serial = 0, more[9]{}; };
struct nvn_p_bind_buf { int32_t stage = 0, index = 0; uint64_t addr = 0, size = 0; };
struct NvnState {
    nvn_prog prog{};
    bool has_prog = false;
    nvn_p_bind_buf ubo[kNvnStages][16]{}, ssbo[kNvnStages][16]{};
    uint64_t tex[kNvnStages][128]{}, samp[kNvnStages][128]{}, img[kNvnStages][32]{};
    uint8_t cs_push[0x400]{};
    uint32_t cs_push_n = 0;
    uint32_t grid[3]{};
    uint64_t samples_passed = 0;
};
struct PointerEntry { uint64_t addr, size; };
constexpr uint32_t kPointerTable = 0x880, kPointerEntries = 3;
int64_t pointer_asks = 0;
const PointerEntry* pointer_table(const NvnState& s, int stage) {
    static PointerEntry e[kPointerEntries];
    pointer_asks++;
    for (uint32_t i = 0; i < kPointerEntries; i++) e[i] = {s.ssbo[stage][i].addr ^ 0x1234567800ull, 0x1000u * (i + 1)};
    return e;
}
struct CsLayout {   // (as vk_bank.cpp's: by the program)
    uint32_t ubo = 0, ssbo = 0, tex = 0, img = 0, push = 0;
    uint32_t ubo_at() const { return 0x10 + push; }
    uint32_t ssbo_at() const { return ubo_at() + 16 * ubo; }
    uint32_t tex_at() const { return ssbo_at() + 16 * ssbo; }
    uint32_t img_at() const { return tex_at() + 8 * tex; }
    uint32_t end() const { return img_at() + 8 * img; }
};
CsLayout cs_layout(const NvnState& s) {
    CsLayout l;
    l.push = (uint32_t)(s.prog.serial % 5) * 16, l.ubo = (uint32_t)(s.prog.serial / 5 % 9), l.ssbo = (uint32_t)(s.prog.serial / 7 % 17);
    l.tex = (uint32_t)(s.prog.serial / 11 % 40), l.img = (uint32_t)(s.prog.serial / 13 % 20);
    return l;
}
thread_local const uint8_t* seed_cs_control = nullptr;
int logged = 0;
void logf(const char* f, ...) { (void)f, logged++; }
#include "driver_bank_word.inc"
int g_draw_quick = 1;
#define TLS_OBJECT(name, ...) \
    thread_local __VA_ARGS__* name##_tls = nullptr; \
    inline __VA_ARGS__& name() { if (!name##_tls) name##_tls = new __VA_ARGS__(); return *name##_tls; }
#include "bank_compute.inc"
extern int16_t g_bank_places[2][kNvnStages][bank_words::kWords];
uint32_t bank_word_ask(const NvnState& s, int bank, int stage, uint32_t offset);
#include "quick_inline.inc"
#include "bank_quick.inc"
}   // namespace mkwvk
using namespace mkwvk;

struct Rng {
    std::mt19937_64 g{12345};
    uint64_t operator()() { return g(); }
    uint32_t under(uint32_t n) { return (uint32_t)(g() % n); }
};

void handle_programs(Rng& r) {
    using Op = Shader::HandleOp;
    int64_t answered = 0, malformed = 0;
    for (int n = 0; n < 200000; n++) {
        std::vector<u32> code;
        const int ops = 1 + (int)r.under(n % 50 == 0 ? 200 : 24);
        int depth = 0;
        for (int i = 0; i < ops; i++) {
            // (mostly what keeps the stack in order; now and then anything)
            u32 op = r.under(20) ? (depth < 2 ? (std::array<u32, 5>{0, 1, 1, (u32)Op::Load, (u32)Op::Index})[r.under(5)] : r.under((u32)Op::Index + 1)) : r.under(60);
            code.push_back(op);
            switch ((Op)op) {
            case Op::Immediate: code.push_back(r.under(4) ? r.under(40) : (u32)r()), depth++; break;
            case Op::Cbuf: code.push_back(r.under(8)), code.push_back(r.under(0xA00)), depth++; break;
            case Op::CbufDynamic: code.push_back(r.under(8)); break;
            case Op::Storage: code.push_back(r.under(16)); break;
            case Op::Tee: code.push_back(r.under(10) ? r.under(8) : r.under(300)); break;
            case Op::Load: code.push_back(r.under(10) ? r.under(8) : r.under(300)), depth++; break;
            case Op::Index: depth++; break;
            case Op::Neg: case Op::Not: case Op::LNot: break;
            case Op::Select: depth -= 2; break;
            default: depth--;
            }
        }
        while (depth-- > 1 && r.under(50)) code.push_back((u32)Op::Add + r.under(4));
        if (!r.under(30) && code.size() > 1) code.pop_back();   // (an operand short)
        std::vector<std::array<u32, 3>> was, is;
        const auto word = [](u32 a, u32 b) { return a * 2654435761u ^ b * 40503u ^ (b >> 3 & 1 ? 0u : 0x80000000u); };
        const u32 element = r.under(5);
        const auto a = Shader::EvaluateHandleProgram(std::span<const u32>(code), [&](u32 i, u32 o) { was.push_back({0, i, o}); return word(i, o); },
                                                     [&](u32 i, u32 o) { was.push_back({1, i, o}); return word(i + 100, o); }, element);
        const auto b = Shader::EvaluateHandleProgramQuick(std::span<const u32>(code), [&](u32 i, u32 o) { is.push_back({0, i, o}); return word(i, o); },
                                                          [&](u32 i, u32 o) { is.push_back({1, i, o}); return word(i + 100, o); }, element);
        CHECK(a == b);
        CHECK(was == is);
        (a ? answered : malformed)++;
    }
    CHECK(answered > 20000 && malformed > 20000);
    printf("handle programs: %lld answers and %lld refusals the same\n", (long long)answered, (long long)malformed);
}

void fill(NvnState& s, Rng& r) {
    uint8_t* p = reinterpret_cast<uint8_t*>(&s);
    for (size_t i = 0; i < sizeof s; i++) p[i] = (uint8_t)r();
    s.has_prog = true;
    s.prog.serial = r.under(400);
    s.cs_push_n = r.under(sizeof s.cs_push + 1);
}

void bank_words_all(Rng& r) {
    auto s = std::make_unique<NvnState>();
    fill(*s, r);
    CHECK(driver_bank_word_quick(*s, 2, 1, 0x20) == driver_bank_word(*s, 2, 1, 0x20));   // (before the start: asked)
    bank_words_start();
    const int64_t at_start = pointer_asks;
    CHECK(at_start == 0);   // (the marked states' tables are never followed)
    int64_t asked = 0;
    for (int mode : {1, 0, 1, 2}) {
        g_draw_quick = mode;
        if (mode) bank_words_thread();
        bank_words_use(mode == 1);
        for (int n = 0; n < 60; n++) {
            fill(*s, r);
            for (int bank = -1; bank <= 4; bank++)
                for (int stage = -1; stage <= kNvnStages; stage++)
                    for (uint32_t off = 0; off < 0xA20; off += r.under(16) ? 4 : 1 + r.under(7)) {
                        CHECK(driver_bank_word_quick(*s, bank, stage, off) == driver_bank_word(*s, bank, stage, off));
                        asked++;
                    }
        }
    }
    CHECK(logged > 0 && !bank_differed && bank_checked > 0);
    int places = 0;
    for (auto& b : bank_places_all) for (auto& st : b) for (int16_t v : st) places += v > 0;
    CHECK(places == 8 * (128 + 128 + 9 + 32) + 7 * 16 * 3);   // (c2: samplers, textures twice, images; c0: the storage buffers of seven stages)
    // (a program's compute words are found too, not asked for each time)
    CHECK(bank_compute().found > 1000);
    printf("bank words: %lld the same, %d places\n", (long long)asked, places);
}

int main() {
    Rng r;
    handle_programs(r);
    bank_words_all(r);
    puts("OK");
}
