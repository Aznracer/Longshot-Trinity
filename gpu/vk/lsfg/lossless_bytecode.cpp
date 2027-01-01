// SPDX-FileCopyrightText: Copyright 2026 Longshot Trinity
// SPDX-License-Identifier: GPL-3.0-or-later

// (Longshot Trinity v2.0.2, #8) lossless_bytecode.h says what and why. The way through the DLL's resources and what each shader binds are after Longshot Oberon's vk_lossless.cpp
// (rimidalv333, GPL-3.0-or-later). GPL-3.0-or-later.
#include "lossless_bytecode.h"

#include <cstdio>
#include <cstring>
#include <utility>

#include "dxbc_spirv.h"
#include "lsfg_translate.h"

namespace lsfg
{
namespace
{
	constexpr size_t kMostBytes = 64u << 20;   // (the real one is 6 to 8 MB)

	// What each of the chain's shaders binds: constant buffers, samplers, pictures read, pictures written
	struct Shape { u16 id; u8 constants, samplers, reads, writes; };
	constexpr Shape kShapes[] = {
		{255, 1, 1, 1, 7}, {256, 1, 2, 5, 1},
		{290, 0, 1, 1, 1}, {291, 0, 1, 1, 1}, {292, 0, 1, 1, 2}, {293, 0, 1, 2, 2},
		{298, 0, 1, 6, 2}, {299, 0, 1, 2, 2}, {300, 0, 1, 2, 2}, {301, 0, 1, 2, 2}, {302, 1, 1, 2, 6},
		{280, 1, 2, 5, 3}, {282, 0, 1, 3, 2}, {283, 0, 1, 2, 2}, {284, 0, 1, 2, 2}, {285, 1, 2, 4, 1},
		{286, 0, 1, 3, 2}, {287, 0, 1, 2, 2}, {288, 0, 1, 2, 2}, {289, 1, 2, 4, 1},
		{281, 1, 2, 6, 1}, {294, 0, 1, 1, 1}, {295, 0, 1, 1, 1}, {296, 0, 1, 1, 1}, {297, 1, 2, 2, 1},
	};

	// The RCDATA resources of a Windows DLL by their numbers: three levels of directories (type, number, language) of 8-byte entries. Every read is checked
	class Resources
	{
	public:
		explicit Resources(std::span<const u8> file) : b(file)
		{
			const u32 pe = At<u32>(0x3C);
			if (At<u16>(0) != 0x5A4D || At<u32>(pe) != 0x4550) return;
			const u16 count = At<u16>(pe + 6ull), optional = At<u16>(pe + 20ull);
			const u64 head = (u64)pe + 24;
			const bool wide = At<u16>(head) == 0x20B;
			sections = head + optional, section_count = count;
			const u32 tree_at = At<u32>(head + (wide ? 112 : 96) + 2 * 8);
			if (!ok || !tree_at || !(tree = Place(tree_at))) return;
			rcdata = Child(tree, 10);
		}
		// (empty: not there)
		std::span<const u8> Find(u32 id)
		{
			ok = true;
			const u64 languages = rcdata ? Child(rcdata, id) : 0;
			if (!languages) return {};
			const u32 leaf = At<u32>(languages + 16 + 4);   // (the first language)
			if (!ok || (leaf >> 31)) return {};
			const u64 from = Place(At<u32>(tree + leaf));
			const u32 bytes = At<u32>(tree + leaf + 4ull);
			if (!ok || !from || from > b.size() || b.size() - from < bytes) return {};
			return b.subspan((size_t)from, bytes);
		}

	private:
		template <typename T> T At(u64 where)
		{
			T v{};
			if (where > b.size() || b.size() - where < sizeof(T)) ok = false;
			else std::memcpy(&v, b.data() + where, sizeof(T));
			return v;
		}
		// Where an address of the loaded DLL is in the file; 0: nowhere
		u64 Place(u32 address)
		{
			for (u32 i = 0; i < section_count; i++)
			{
				const u64 s = sections + i * 40ull;
				const u32 start = At<u32>(s + 12), bytes = At<u32>(s + 16);
				if (ok && address >= start && address - start < bytes) return (u64)At<u32>(s + 20) + (address - start);
			}
			return 0;
		}
		// The directory the entry `number` of `directory` leads to; 0: none
		u64 Child(u64 directory, u32 number)
		{
			const u32 named = At<u16>(directory + 12), numbered = At<u16>(directory + 14);
			for (u32 i = named; ok && i < named + numbered; i++)
			{
				const u64 e = directory + 16 + i * 8ull;
				const u32 id = At<u32>(e), to = At<u32>(e + 4);
				if (ok && id == number) return (to >> 31) ? tree + (to & 0x7FFFFFFFu) : 0;
			}
			return 0;
		}

		std::span<const u8> b;
		bool ok = true;
		u64 sections = 0, tree = 0, rcdata = 0;
		u32 section_count = 0;
	};
} // Anonymous namespace

LosslessStatus ParseBytecodeShaders(std::span<const u8> image, ShaderModules& out_modules, std::string& why)
{
	out_modules.clear();
	Resources resources(image);
	for (const Shape& s : kShapes)
	{
		const std::span<const u8> data = resources.Find(s.id);
		if (data.size() < 32 || std::memcmp(data.data(), "DXBC", 4) != 0)
			return out_modules.clear(), why = "no shader " + std::to_string(s.id) + " as bytecode", LosslessStatus::MissingShaders;
		std::vector<u32> code;
		dxbc_spirv::Info info;
		std::string said;
		if (!dxbc_spirv::translate(data.data(), data.size(), code, said, {}, &info))
			return out_modules.clear(), why = "shader " + std::to_string(s.id) + ": " + said, LosslessStatus::TranslationFailed;
		if (info.constants.size() != s.constants || info.samplers.size() != s.samplers || info.textures.size() != s.reads || info.uavs.size() != s.writes)
		{
			char what[96];
			std::snprintf(what, sizeof what, "shader %u binds %zu/%zu/%zu/%zu, not %u/%u/%u/%u", s.id, info.constants.size(), info.samplers.size(), info.textures.size(), info.uavs.size(),
				s.constants, s.samplers, s.reads, s.writes);
			return out_modules.clear(), why = what, LosslessStatus::TranslationFailed;
		}
		// (its bindings 0, 1, 2... by kind, as the chain's layouts have them: constants at 0, samplers at 100, pictures at 200, those written at 300 in what comes out)
		std::vector<u32> adopted = AdoptSpirvModule({reinterpret_cast<const u8*>(code.data()), code.size() * sizeof(u32)});
		if (adopted.empty())
			return out_modules.clear(), why = "shader " + std::to_string(s.id) + ": not SPIR-V", LosslessStatus::TranslationFailed;
		out_modules.emplace(s.id, std::move(adopted));
	}
	return LosslessStatus::Ok;
}

LosslessStatus LoadBytecodeShaders(const std::string& path, ShaderModules& out_modules, std::string& why)
{
	std::FILE* f = std::fopen(path.c_str(), "rb");
	if (!f) return why = "not read", LosslessStatus::UnreadableFile;
	std::vector<u8> image;
	const long size = std::fseek(f, 0, SEEK_END) == 0 ? std::ftell(f) : -1;
	bool ok = size > 0 && (size_t)size <= kMostBytes && std::fseek(f, 0, SEEK_SET) == 0;
	if (ok) image.resize((size_t)size), ok = std::fread(image.data(), 1, image.size(), f) == image.size();
	std::fclose(f);
	return ok ? ParseBytecodeShaders(image, out_modules, why) : (why = "not read", LosslessStatus::UnreadableFile);
}
} // namespace lsfg
