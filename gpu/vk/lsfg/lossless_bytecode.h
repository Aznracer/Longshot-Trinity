// SPDX-FileCopyrightText: Copyright 2026 Longshot Trinity
// SPDX-License-Identifier: GPL-3.0-or-later

// (Longshot Trinity v2.0.2, #8) The player's own Lossless.dll of Lossless Scaling 3.3 (December 18, 2026) and later. The one before carried its compute shaders twice, as Direct3D
// bytecode and as SPIR-V, and third_party/lsfg/lossless_dll.cpp reads the SPIR-V. This one has the bytecode alone: it is made SPIR-V here as it is read (dxbc_spirv.h, Longshot Oberon's).
// They are the same shaders under the same numbers, those of LSFG 3.1's lighter set, so the chain that draws with them stays as it is. LSFG 4, which this DLL brings too, is not used.
// GPL-3.0-or-later.
#pragma once

#include <string>

#include "lossless_dll.h"

namespace lsfg
{
// The chain's shaders from their bytecode in a DLL in memory; MissingShaders or TranslationFailed otherwise, with `why`.
LosslessStatus ParseBytecodeShaders(std::span<const u8> image, ShaderModules& out_modules, std::string& why);
// The same from a file.
LosslessStatus LoadBytecodeShaders(const std::string& path, ShaderModules& out_modules, std::string& why);
} // namespace lsfg
