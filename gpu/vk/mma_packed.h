// (Longshot Trinity v1.4.9) The software matrix multiply (eden/.../mma_software.h, the UnrolledF16 form) with its multiply-adds two at a time:
// a pass over a finished program's SPIR-V, not a form of the translator's. The translator's sources are part of every player's shader
// stamp, so a form added there has every shader made again; this changes the one pipeline it is asked for, from the code already kept.
//
// The game's own upscaler (9dc98871eb7fc101, 2560x1440) is the longest single piece of work of a frame on a PS5 Pro: 3.03 to 3.12 ms of a
// 14 ms frame, in every place, and three quarters of it is this multiply. A multiply is D(2x2 a lane) = A * B + C over 16 columns of K: 64
// v_fma_mix_f32 a lane (f16 in, f32 sum), then the sums rounded to f16. The chip has no f16 pair dot product (v_dot2c: ps5/mesa-patches 0004),
// but it has v_pk_fma_f16, two f16 multiply-adds in one instruction. A's and B's words hold K pairs (k, k + 1), so a sum is kept as two
// halves, one of the even k and one of the odd: acc = fma(A's word, B's word, acc), 8 a sum, 32 a multiply, and at the end acc.x + acc.y + C.
//
// Not the same words: the sums are rounded to f16 at every step rather than after every 8 columns. An f16 multiply-add rounds once (the
// product is exact), the running sums are the halves of a row's, without C, and C comes in last, so the error stays near the one f16
// result's own rounding (tests/test_mma_packed.py: 0.67 of a rounding from the exact sum on average, the unchanged form 0.33; a tensor core's
// result differs from the unchanged form's as well). vk_coopmat.cpp runs both forms on the device at start, and vk_draw.cpp compares two real pictures.
#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mkwvk::mma_packed {

struct Result {
    std::vector<uint32_t> code;   // (empty: the program has no such function, or not in the form known here)
    int functions = 0, calls = 0;
    const char* why = "";
};

namespace detail {
// (SPIR-V's numbers, so that the header needs none of the two SPIR-V headers the build has)
enum Op : uint32_t {
    ExtInstImport = 11, ExtInst = 12, TypeInt = 21, TypeFloat = 22, TypeVector = 23, Function = 54, FunctionParameter = 55, FunctionEnd = 56,
    FunctionCall = 57, Store = 62, Decorate = 71, Name = 5, CompositeConstruct = 80, CompositeExtract = 81, FConvert = 115, Bitcast = 124,
    FAdd = 129, FMul = 133, TypeFunction = 33, Constant = 43, GroupNonUniformShuffleXor = 346,
};
constexpr uint32_t kFma = 50, kPackHalf2x16 = 58, kUnpackHalf2x16 = 62;   // (GLSL.std.450)
struct Ins { uint32_t op; size_t at, n; };   // (at: its first word; n: words)
/// A half of a word: which u32 holds it, low half first
struct Half { uint32_t word = 0, half = 0; };
/// A sum on the way: C's half, then the K pairs taken so far
struct Sum {
    Half c;
    std::array<std::array<uint32_t, 2>, 8> pairs{};   // (A's word, B's word)
    int n = 0, half = 0;                              // (whole pairs; 1: the pair's low half is in, its high half not)
    bool ok = false;
};
}   // namespace detail

/// The program with every software multiply's sums made two at a time. The multiply's exchange of A and B between the lanes stays as it is
inline Result rewrite(const std::vector<uint32_t>& in) {
    using namespace detail;
    Result r;
    const auto no = [&](const char* why) { r.why = why, r.code.clear(); return r; };
    if (in.size() < 6 || in[0] != 0x07230203u) return no("not SPIR-V");
    std::vector<Ins> all;
    for (size_t at = 5; at < in.size();) {
        const uint32_t op = in[at] & 0xffff, n = in[at] >> 16;
        if (!n || at + n > in.size()) return no("a broken instruction");
        all.push_back({op, at, n});
        at += n;
    }
    uint32_t u32 = 0, f16 = 0, f32 = 0, u32x2 = 0, u32x4 = 0, f16x2 = 0, glsl = 0, bound = in[3];
    size_t first_function = 0;
    const auto w = [&](const Ins& i, size_t k) { return k < i.n ? in[i.at + k] : 0u; };
    std::unordered_map<uint32_t, std::vector<uint32_t>> function_types;   // (result type, parameter types)
    for (size_t k = 0; k < all.size(); k++) {
        const Ins& i = all[k];
        if (i.op == Function) { first_function = k; break; }
        if (i.op == ExtInstImport) glsl = w(i, 2) == 0x4c534c47u ? w(i, 1) : glsl;   // ("GLSL.std.450")
        else if (i.op == TypeInt && w(i, 2) == 32 && w(i, 3) == 0) u32 = w(i, 1);
        else if (i.op == TypeFloat && w(i, 2) == 16) f16 = w(i, 1);
        else if (i.op == TypeFloat && w(i, 2) == 32) f32 = w(i, 1);
        else if (i.op == TypeVector && w(i, 2) == u32 && w(i, 3) == 2) u32x2 = w(i, 1);
        else if (i.op == TypeVector && w(i, 2) == u32 && w(i, 3) == 4) u32x4 = w(i, 1);
        else if (i.op == TypeVector && w(i, 2) == f16 && w(i, 3) == 2) f16x2 = w(i, 1);
        else if (i.op == TypeFunction) function_types[w(i, 1)].assign(in.begin() + (long)i.at + 2, in.begin() + (long)(i.at + i.n));
    }
    if (!first_function || !u32 || !f16 || !f32 || !u32x2 || !u32x4 || !glsl) return no("no f16 software multiply (types)");
    const uint32_t new_f16x2 = f16x2 ? 0 : bound++;
    if (!f16x2) f16x2 = new_f16x2;

    std::unordered_set<size_t> left_out;                          // (instructions, by index)
    std::unordered_map<size_t, std::vector<uint32_t>> put;       // (words put in an instruction's place)
    std::unordered_set<uint32_t> gone, multiplies;               // (ids no longer there; the functions changed)
    for (size_t f = first_function; f < all.size(); f++) {
        if (all[f].op != Function) continue;
        size_t end = f;
        while (end < all.size() && all[end].op != FunctionEnd) end++;
        if (end == all.size()) return no("a function without an end");
        const auto t = function_types.find(w(all[f], 4));
        const bool shape = t != function_types.end() && t->second == std::vector<uint32_t>{u32x2, u32x4, u32x2, u32x2};
        int fmas = 0;
        for (size_t k = f; shape && k < end; k++) fmas += all[k].op == ExtInst && w(all[k], 3) == glsl && w(all[k], 4) == kFma;
        if (!shape || fmas != 64) { f = end; continue; }

        std::unordered_map<uint32_t, uint32_t> unpacked, same, joined_a, joined_b;   // (id: the word; the sum's id; a pair's two)
        std::unordered_map<uint32_t, Half> halves;
        std::unordered_map<uint32_t, Sum> sums;
        const auto sum_of = [&](uint32_t id) -> const Sum* {
            for (int step = 0; step < 8; step++) {
                if (const auto s = sums.find(id); s != sums.end()) return &s->second;
                const auto next = same.find(id);
                if (next == same.end()) return nullptr;
                id = next->second;
            }
            return nullptr;
        };
        std::vector<size_t> packs;
        std::vector<Sum> results;
        const auto drop = [&](size_t k) { left_out.insert(k), gone.insert(w(all[k], 2)); };
        for (size_t k = f; k < end; k++) {
            const Ins& i = all[k];
            const uint32_t type = w(i, 1), id = w(i, 2), a = w(i, 3);
            if (i.op == ExtInst && a == glsl && w(i, 4) == kUnpackHalf2x16) {
                unpacked[id] = w(i, 5), drop(k);
            } else if (i.op == CompositeExtract && type == f32 && unpacked.count(a) && i.n == 5) {
                halves[id] = {unpacked[a], w(i, 4)}, drop(k);
            } else if (i.op == ExtInst && a == glsl && w(i, 4) == kFma) {
                const auto x = halves.find(w(i, 5)), y = halves.find(w(i, 6));
                if (type != f32 || x == halves.end() || y == halves.end() || x->second.half != y->second.half) return no("a multiply-add of another form");
                Sum s;
                if (const Sum* before = sum_of(w(i, 7))) s = *before;
                else if (const auto c = halves.find(w(i, 7)); c != halves.end()) s.c = c->second, s.ok = true;
                if (!s.ok || (int)x->second.half != s.half || s.n >= 8) return no("a sum of another form");
                if (!s.half) s.pairs[(size_t)s.n] = {x->second.word, y->second.word}, s.half = 1;
                else if (s.pairs[(size_t)s.n] == std::array<uint32_t, 2>{x->second.word, y->second.word}) s.half = 0, s.n++;
                else return no("a pair of another form");
                sums[id] = s, drop(k);
            } else if ((i.op == Bitcast || i.op == FConvert) && sum_of(a)) {   // (the rounding after each 8 columns)
                same[id] = a, drop(k);
            } else if (i.op == GroupNonUniformShuffleXor && sum_of(w(i, 4))) {
                same[id] = w(i, 4), drop(k);
            } else if (i.op == CompositeConstruct && i.n == 5 && sum_of(a) && sum_of(w(i, 4))) {
                joined_a[id] = a, joined_b[id] = w(i, 4), drop(k);
            } else if (i.op == ExtInst && a == glsl && w(i, 4) == kPackHalf2x16 && joined_a.count(w(i, 5))) {
                packs.push_back(k);
                results.push_back(*sum_of(joined_a[w(i, 5)])), results.push_back(*sum_of(joined_b[w(i, 5)]));
            } else {
                // (anything else that reads what is left out: not the form known here)
                for (size_t q = 1; q < i.n; q++)
                    if (q != 2 && gone.count(in[i.at + q]) && i.op != Constant && !(i.op == CompositeExtract && q == 4) && !(i.op == ExtInst && q == 4))
                        return no("a value of the sums read elsewhere");
            }
        }
        if (packs.size() != 2) return no("another number of results");
        for (size_t p = 0; p < 2; p++) {
            const Sum &x = results[p * 2], &y = results[p * 2 + 1];
            if (x.n != 8 || y.n != 8 || x.half || y.half || x.c.word != y.c.word || x.c.half != 0 || y.c.half != 1) return no("a result of another form");
        }
        // The new sums, where the first result was packed: every word they read is made before it, in its block or the function's first
        std::vector<uint32_t>& out = put[packs[0]];
        const auto emit = [&](uint32_t op, std::initializer_list<uint32_t> words) {
            out.push_back((uint32_t)(words.size() + 1) << 16 | op);
            out.insert(out.end(), words);
        };
        std::unordered_map<uint32_t, uint32_t> as_pair;   // (a u32 word as two f16)
        const auto pair_of = [&](uint32_t word) {
            uint32_t& id = as_pair[word];
            if (!id) id = bound++, emit(Bitcast, {f16x2, id, word});
            return id;
        };
        for (size_t p = 0; p < 2; p++) {
            std::array<uint32_t, 2> d{};
            for (size_t col = 0; col < 2; col++) {
                const Sum& s = results[p * 2 + col];
                uint32_t acc = 0;
                for (const auto& [a, b] : s.pairs) {
                    const uint32_t x = pair_of(a), y = pair_of(b), id = bound++;
                    if (!acc) emit(FMul, {f16x2, id, x, y});
                    else emit(ExtInst, {f16x2, id, glsl, kFma, x, y, acc});
                    acc = id;
                }
                const uint32_t lo = bound++, hi = bound++;
                emit(CompositeExtract, {f16, lo, acc, 0}), emit(CompositeExtract, {f16, hi, acc, 1});
                emit(FAdd, {f16, d[col] = bound++, lo, hi});
            }
            const uint32_t both = bound++, whole = bound++, c = pair_of(results[p * 2].c.word);
            emit(CompositeConstruct, {f16x2, both, d[0], d[1]});
            emit(FAdd, {f16x2, whole, both, c});
            emit(Bitcast, {u32, w(all[packs[p]], 2), whole});   // (the packed result's own id)
        }
        left_out.insert(packs[0]), left_out.insert(packs[1]);
        multiplies.insert(w(all[f], 2)), r.functions++;
        f = end;
    }
    if (!r.functions) return no("no f16 software multiply");

    r.code.reserve(in.size() + 1024);
    r.code.assign(in.begin(), in.begin() + 5);
    for (size_t k = 0; k < all.size(); k++) {
        const Ins& i = all[k];
        if (k == first_function && new_f16x2) r.code.insert(r.code.end(), {4u << 16 | TypeVector, new_f16x2, f16, 2u});
        if (const auto it = put.find(k); it != put.end()) r.code.insert(r.code.end(), it->second.begin(), it->second.end());
        if (left_out.count(k)) continue;
        if ((i.op == Decorate || i.op == Name) && gone.count(w(i, 1))) continue;
        r.calls += i.op == FunctionCall && multiplies.count(w(i, 3));
        r.code.insert(r.code.end(), in.begin() + (long)i.at, in.begin() + (long)(i.at + i.n));
    }
    r.code[3] = bound;
    return r;
}

}   // namespace mkwvk::mma_packed
