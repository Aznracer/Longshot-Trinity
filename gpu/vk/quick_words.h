// (Longshot Trinity v0.8.96) The two questions a draw asks most, answered the quick way: a word of a driver bank (bank_words.h) and what a texture's handle program
// gives (handle_eval.h). vk_shader.h includes this last, so vk_shader.cpp and vk_draw.cpp ask here under the names they always used: vk_shader.cpp is one of the
// translator's sources, whose bytes every player's prepared shaders hang on (ps5/pylib/translator_files.py), and the answers are the same ones to the bit
#pragma once

#include "bank_words.h"
#include "handle_eval.h"
#include "vk_state.h"

namespace mkwvk {

/// Where each word of c0 [0] and c2 [1] lies in the bound state, by stage (bank_words.h; filled once by bank_words_start, vk_draw.cpp). 0: ask bank_word_ask
extern int16_t g_bank_places[2][kNvnStages][bank_words::kWords];
/// A word with no place there: a compute program's c0, laid out by the program; before the start, or RX_VK_BANK_WORDS=0 or check, any word
uint32_t bank_word_ask(const NvnState& s, int bank, int stage, uint32_t offset);
/// driver_bank_word's answer
inline uint32_t driver_bank_word_quick(const NvnState& s, int bank, int stage, uint32_t offset) {
    if (!(bank & ~2) && (unsigned)stage < (unsigned)kNvnStages && offset < 0xA00 && !(offset & 3)) [[likely]] {
        const int at = __atomic_load_n(&g_bank_places[bank >> 1][stage][offset >> 2], __ATOMIC_RELAXED);
        if (at > 0) [[likely]] return bank_words::word(s, at);
        if (at == bank_words::kZero) return 0;
        if (!at) return bank_word_ask(s, bank, stage, offset);
    }
    return driver_bank_word(s, bank, stage, offset);
}
void bank_words_start();   // (before the first draw is recorded)

}   // namespace mkwvk

#define driver_bank_word driver_bank_word_quick
#define EvaluateHandleProgram EvaluateHandleProgramQuick
