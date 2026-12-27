// (Longshot Trinity v1.4.9) The game's upscaler with its matrix multiplies two at a time (mma_packed.h): vk_coopmat.cpp tries the form on the device as the
// renderer starts, vk_progcache.cpp hands over the program's code as it is read, and vk_draw.cpp makes the second pipeline of it on a worker.
#pragma once

#include <cstdint>
#include <vector>

namespace mkwvk {

/// The device's self-test passed (and RX_VK_MMA_PACKED allows it)
bool packed_network_wanted();
/// A copy of an upscaler program's SPIR-V, for packed_network_kept. program: its key and its variant (packed_network_id)
void packed_network_keep(uint64_t program, const std::vector<uint32_t>& spirv);
/// That copy, once; empty: none (translated in this session; or its pipeline was made by its module's identifier, and the code was not read: program_cache_code_of then)
std::vector<uint32_t> packed_network_kept(uint64_t program);
/// The code with its multiplies two at a time; empty: not in the form known (the log says why)
std::vector<uint32_t> packed_network_change(const std::vector<uint32_t>& spirv);
inline uint64_t packed_network_id(uint64_t key, uint64_t variant) { return key ^ (variant * 0x9e3779b97f4a7c15ull); }
/// The gameplay upscaler's two programs: 100 % resolution, and the game's usual 3/4
inline bool packed_network_key(uint64_t key) { return key == 0x9dc98871eb7fc101ull || key == 0xfd029a317a9a4b94ull; }

}   // namespace mkwvk
