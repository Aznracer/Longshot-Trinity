// (Longshot Trinity v0.8.96, from Longshot Oberon 4.5.0 by rimidalv333, its TURBO7's HE1) A texture's handle program (eden/shader_recompiler/shader_info.h,
// EvaluateHandleProgram) without the 1.25 KB that clears at each call: its stack and slots. That was more than the rest of it takes, and a draw runs one to three
// of them. The same operations on the same words in the same order, and the same answer (tests/test_quick_words.py runs both side by side).
// Not in shader_info.h itself: that is one of the translator's sources, and a change there drops every player's prepared shaders
// (ps5/pylib/translator_files.py). vk_shader.h has its callers use this one (quick_words.h)
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "shader_recompiler/shader_info.h"

namespace Shader {

template <typename ReadCbuf, typename ReadStorage>
inline std::optional<u32> EvaluateHandleProgramQuick(std::span<const u32> code, ReadCbuf&& read_cbuf, ReadStorage&& read_storage, u32 element = 0) {
    using Op = HandleOp;
    constexpr size_t kStack = 64, kSlots = 256;
    u32 stack[kStack + 1], slots[kSlots];
    uint64_t kept[kSlots / 64]{};   // (the slots that hold a value: any other is 0)
    u32* top = stack;               // (the top value; stack[0], 0, is what an empty stack gives)
    stack[0] = 0;
    const u32* pc = code.data();
    const u32* const end = pc + code.size();
    const auto operand = [&]() -> u32 { return pc < end ? *pc++ : 0u; };
    const auto pop = [&]() -> u32 {
        const u32 v = *top;
        top -= top != stack;
        return v;
    };
    const auto push = [&](u32 v) {
        if (top != stack + kStack) [[likely]] *++top = v;
    };
    while (pc < end) {
        const Op op = static_cast<Op>(*pc++);
        switch (op) {
        case Op::Immediate: push(operand()); continue;
        case Op::Cbuf: {
            const u32 index = operand();
            push(read_cbuf(index, operand()));
            continue;
        }
        case Op::CbufDynamic: {
            const u32 index = operand();
            push(read_cbuf(index, pop()));
            continue;
        }
        case Op::Storage: {
            const u32 binding = operand();
            push(read_storage(binding, pop()));
            continue;
        }
        case Op::Neg: push(0u - pop()); continue;
        case Op::Not: push(~pop()); continue;
        case Op::LNot: push(pop() == 0 ? 1u : 0u); continue;
        case Op::Tee: {
            const u32 slot = operand();
            if (slot < kSlots && top != stack) slots[slot] = *top, kept[slot / 64] |= 1ull << (slot % 64);
            continue;
        }
        case Op::Load: {
            const u32 slot = operand();
            push(slot < kSlots && (kept[slot / 64] >> (slot % 64) & 1) ? slots[slot] : 0u);
            continue;
        }
        case Op::Index: push(element); continue;
        case Op::Select: {
            const u32 no = pop(), yes = pop(), condition = pop();
            push(condition != 0 ? yes : no);
            continue;
        }
        default: break;
        }
        const u32 b = pop(), a = pop();
        const s32 sa = static_cast<s32>(a), sb = static_cast<s32>(b);
        u32 r;
        switch (op) {
        case Op::Add: r = a + b; break;
        case Op::Sub: r = a - b; break;
        case Op::Mul: r = a * b; break;
        case Op::And: r = a & b; break;
        case Op::Or: r = a | b; break;
        case Op::Xor: r = a ^ b; break;
        case Op::Shl: r = b >= 32 ? 0u : a << b; break;
        case Op::Shr: r = b >= 32 ? 0u : a >> b; break;
        case Op::Sar: r = static_cast<u32>(sa >> (b >= 32 ? 31 : b)); break;
        case Op::UMin: r = a < b ? a : b; break;
        case Op::UMax: r = a > b ? a : b; break;
        case Op::SMin: r = static_cast<u32>(sa < sb ? sa : sb); break;
        case Op::SMax: r = static_cast<u32>(sa > sb ? sa : sb); break;
        case Op::SLt: r = sa < sb; break;
        case Op::SLe: r = sa <= sb; break;
        case Op::SGt: r = sa > sb; break;
        case Op::SGe: r = sa >= sb; break;
        case Op::ULt: r = a < b; break;
        case Op::ULe: r = a <= b; break;
        case Op::UGt: r = a > b; break;
        case Op::UGe: r = a >= b; break;
        case Op::Eq: r = a == b; break;
        case Op::Ne: r = a != b; break;
        case Op::LAnd: r = a != 0 && b != 0; break;
        case Op::LOr: r = a != 0 || b != 0; break;
        case Op::LXor: r = (a != 0) != (b != 0); break;
        default: return std::nullopt;   // (malformed)
        }
        push(r);
    }
    if (top != stack + 1) return std::nullopt;
    return *top;
}

}   // namespace Shader
