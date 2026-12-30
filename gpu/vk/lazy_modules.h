// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE),
// and the authors named in vk_lazy_modules.cpp
// lazy_modules.h: the SPIR-V of the programs read from the program cache kept packed on the PS5 (vk_lazy_modules.cpp).
#pragma once
#include <cstdint>
#include <vector>
#include "vk_loader.h"

namespace mkwvk {
/// Whether they are (on by default on the console alone; RX_VK_LAZY_MODULES=0 off, =1 on anywhere)
bool lazy_modules_on();
/// Right after load_device, before any program is read or any pipeline made: the pipeline and module functions swapped for the
/// ones that know a stand-in. Without it no stage is packed
void lazy_modules_install();
/// A module for a stage read from the program cache: a stand-in with its SPIR-V packed behind it, or the driver's module as
/// make_module gives it (off, or the packing was not made). Not for a module the driver is asked anything else about
/// (vkGetShaderModuleIdentifierEXT): it is known to vkCreateGraphicsPipelines, vkCreateComputePipelines and
/// vkDestroyShaderModule only
VkShaderModule lazy_module(const std::vector<uint32_t>& spirv, uint64_t program);
/// The SPIR-V behind a stand-in (any thread). False: not one, or it does not unpack
bool lazy_module_code(VkShaderModule m, std::vector<uint32_t>& spirv);
/// What they hold, with the memory heaps every 600 presents
void lazy_modules_report();
/// (vk_draw.cpp, pcache_entries.h) Likewise the pipeline cache's entries left in their file. Nothing where there are none
void pcache_entries_report();
}   // namespace mkwvk
