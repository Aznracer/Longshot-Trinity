// (Longshot Trinity v0.8.96, after Longshot Oberon 4.5.0's TURBO7 / BW1 by rimidalv333) A word of a driver bank (c0, c2) read where it comes from.
//
// A draw or dispatch asks a dozen words and more of them, for its storage buffers' addresses and its textures' handles, and each went through
// vk_bank.cpp driver_bank_word's rules anew: 14 times a draw on a PS5 Pro, by the renderer's play profile, and for a compute program its layout first, under
// a lock and in a map. But nearly every word is a copy of one word of the bound state, always the same one for a stage (for c0 of compute, for a program).
// Which one is found by asking driver_bank_word itself, with a state whose every word says where it is. What it answers from anything else (the pointer table)
// is asked of it each time, as before. tests/test_quick_words.py
#pragma once
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>

namespace bank_words {

constexpr uint32_t kWords = 0xA00 / 4;   // (a bank's)
constexpr int16_t kAsk = -1, kZero = -2;   // (a place: the word's in the state, in words, + 1; ask: made of something else; always 0; 0: not looked for yet)

/// State: the bound state (trivially copied). A word of it by its place
template <class State>
inline uint32_t word(const State& s, int place) {
    uint32_t v;
    std::memcpy(&v, reinterpret_cast<const char*>(&s) + (size_t)(place - 1) * 4, 4);
    return v;
}

/// Two states whose every word says where it is
template <class State>
class Probe {
    static_assert(std::is_trivially_copyable_v<State> && sizeof(State) % 4 == 0 && sizeof(State) / 4 < 32000);

public:
    Probe() {
        for (int i = 0; i < 2; i++) {
            std::unique_ptr<uint32_t[]> p(new uint32_t[sizeof(State) / 4]);
            for (uint32_t k = 0; k < sizeof(State) / 4; k++) p[k] = kMark[i] + k;
            std::memcpy(static_cast<void*>(&at_[i]), p.get(), sizeof(State));
        }
    }
    /// fix(state): what must not be a mark. ask(state): the word asked about
    template <class Fix, class Ask>
    int16_t find(Fix&& fix, Ask&& ask) {
        uint32_t v[2], w[2];
        for (int i = 0; i < 2; i++) {
            fix(at_[i]);
            v[i] = ask(static_cast<const State&>(at_[i]));
            w[i] = v[i] - kMark[i];
        }
        if (!v[0] && !v[1]) return kZero;
        return w[0] == w[1] && w[0] < sizeof(State) / 4 ? (int16_t)(w[0] + 1) : kAsk;
    }

private:
    static constexpr uint32_t kMark[2] = {0x9E370000u, 0x61C90000u};
    State at_[2];
};

}   // namespace bank_words
