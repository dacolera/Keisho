/*
    Created on: Nov 6, 2019

	Copyright 2019 flyinghead

	This file is part of Flycast.

    Flycast is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    Flycast is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Flycast.  If not, see <https://www.gnu.org/licenses/>.
*/
#include "compiler.h"
#include "vulkan_context.h"
#include "oslib/oslib.h"
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>

int ShaderCompiler::initCount;

void ShaderCompiler::Init()
{
	if (initCount++ == 0) {
		bool rc = glslang::InitializeProcess();
		verify(rc);
	}
}
void ShaderCompiler::Term()
{
	if (--initCount == 0)
		glslang::FinalizeProcess();
	initCount = std::max(initCount, 0);
}

static EShLanguage translateShaderStage(vk::ShaderStageFlagBits stage)
{
	switch (stage)
	{
	case vk::ShaderStageFlagBits::eVertex:                  return EShLangVertex;
	case vk::ShaderStageFlagBits::eTessellationControl:     return EShLangTessControl;
	case vk::ShaderStageFlagBits::eTessellationEvaluation:  return EShLangTessEvaluation;
	case vk::ShaderStageFlagBits::eGeometry:                return EShLangGeometry;
	case vk::ShaderStageFlagBits::eFragment:                return EShLangFragment;
	case vk::ShaderStageFlagBits::eCompute:                 return EShLangCompute;
	case vk::ShaderStageFlagBits::eRaygenNV:                return EShLangRayGenNV;
	case vk::ShaderStageFlagBits::eAnyHitNV:                return EShLangAnyHitNV;
	case vk::ShaderStageFlagBits::eClosestHitNV:            return EShLangClosestHitNV;
	case vk::ShaderStageFlagBits::eMissNV:                  return EShLangMissNV;
	case vk::ShaderStageFlagBits::eIntersectionNV:          return EShLangIntersectNV;
	case vk::ShaderStageFlagBits::eCallableNV:              return EShLangCallableNV;
	case vk::ShaderStageFlagBits::eTaskNV:                  return EShLangTaskNV;
	case vk::ShaderStageFlagBits::eMeshNV:                  return EShLangMeshNV;

	default:
		die("Unknown shader stage");
		return EShLangVertex;
	}
}

static bool GLSLtoSPV(const vk::ShaderStageFlagBits shaderType, std::string const& glslShader, std::vector<unsigned int> &spvShader)
{
	EShLanguage stage = translateShaderStage(shaderType);

	const char *shaderStrings[1];
	shaderStrings[0] = glslShader.data();

	glslang::TShader shader(stage);
	shader.setStrings(shaderStrings, 1);

	// Enable SPIR-V and Vulkan rules when parsing GLSL
	EShMessages messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

	if (!shader.parse(GetDefaultResources(), 100, false, messages))
	{
		ERROR_LOG(RENDERER, "%s", shader.getInfoLog());
		ERROR_LOG(RENDERER, "%s", shader.getInfoDebugLog());
        return false;  // something didn't work
	}

	glslang::TProgram program;
	program.addShader(&shader);

	//
	// Program-level processing...
	//

	if (!program.link(messages))
	{
		ERROR_LOG(RENDERER, "%s", shader.getInfoLog());
		ERROR_LOG(RENDERER, "%s", shader.getInfoDebugLog());
		return false;
	}

	glslang::GlslangToSpv(*program.getIntermediate(stage), spvShader);
	return true;
}

// Keisho: the SPIR-V of every shader compiled so far, kept on disk. Turning
// GLSL into SPIR-V costs several milliseconds a shader and the pipeline cache
// does not cover it, so each new material stalled a frame in every session.
// A host may also link a cache into the program (keisho_spirv_seed), which
// serves the shaders of a first run; SPIR-V is the same on every machine.
namespace
{
#if defined(KEISHO_STATIC_CORE)
extern "C" {
extern const unsigned char keisho_spirv_seed[] __attribute__((weak));
extern const unsigned int keisho_spirv_seed_size __attribute__((weak));
}
#endif

class SpirvCache
{
public:
	bool find(u64 key, std::vector<unsigned int>& spv)
	{
		std::lock_guard<std::mutex> lock(mutex);
		load();
		auto it = entries.find(key);
		if (it == entries.end())
			return false;
		spv = it->second;
		return true;
	}

	void add(u64 key, const std::vector<unsigned int>& spv)
	{
		std::lock_guard<std::mutex> lock(mutex);
		load();
		entries[key] = spv;
		FILE *f = fopen(path.c_str(), "ab");
		if (f == nullptr)
			return;
		const u32 header[2] = { Magic, (u32)spv.size() };
		fwrite(header, sizeof(header), 1, f);
		fwrite(&key, sizeof(key), 1, f);
		fwrite(spv.data(), sizeof(unsigned int), spv.size(), f);
		fclose(f);
	}

	static u64 hash(vk::ShaderStageFlagBits stage, const std::string& text)
	{
		// FNV-1a
		u64 h = 0xcbf29ce484222325ull ^ (u64)(u32)stage;
		h *= 0x100000001b3ull;
		for (unsigned char c : text) {
			h ^= c;
			h *= 0x100000001b3ull;
		}
		return h;
	}

private:
	static constexpr u32 Magic = 0x3156534b;	// "KSV1"

	// Records are a header (magic, word count), the key and the words. A file
	// cut short by a crash loses its last record only.
	void parse(const u8 *data, size_t size)
	{
		size_t pos = 0;
		while (pos + 16 <= size)
		{
			u32 header[2];
			u64 key;
			memcpy(header, data + pos, sizeof(header));
			memcpy(&key, data + pos + 8, sizeof(key));
			pos += 16;
			const size_t bytes = (size_t)header[1] * sizeof(unsigned int);
			if (header[0] != Magic || bytes > size - pos)
				break;
			std::vector<unsigned int>& spv = entries[key];
			spv.resize(header[1]);
			memcpy(spv.data(), data + pos, bytes);
			pos += bytes;
		}
	}

	void load()
	{
		if (loaded)
			return;
		loaded = true;
#if defined(KEISHO_STATIC_CORE)
		if (&keisho_spirv_seed_size != nullptr && keisho_spirv_seed_size != 0)
			parse(keisho_spirv_seed, keisho_spirv_seed_size);
#endif
		const size_t seeded = entries.size();
		path = hostfs::getShaderCachePath("spirv.cache");
		FILE *f = fopen(path.c_str(), "rb");
		if (f != nullptr)
		{
			fseek(f, 0, SEEK_END);
			const long size = ftell(f);
			fseek(f, 0, SEEK_SET);
			std::vector<u8> data(size > 0 ? size : 0);
			if (!data.empty() && fread(data.data(), 1, data.size(), f) == data.size())
				parse(data.data(), data.size());
			fclose(f);
		}
		NOTICE_LOG(RENDERER, "SPIR-V cache: %zu shaders (%zu built in) from %s", entries.size(), seeded, path.c_str());
	}

	std::mutex mutex;
	std::unordered_map<u64, std::vector<unsigned int>> entries;
	std::string path;
	bool loaded = false;
};
SpirvCache spirvCache;
}

vk::UniqueShaderModule ShaderCompiler::Compile(vk::ShaderStageFlagBits shaderStage, std::string const& shaderText)
{
	std::vector<unsigned int> shaderSPV;
	const u64 key = SpirvCache::hash(shaderStage, shaderText);
	if (!spirvCache.find(key, shaderSPV))
	{
		bool ok = GLSLtoSPV(shaderStage, shaderText, shaderSPV);
		verify(ok);
		spirvCache.add(key, shaderSPV);
	}

	return VulkanContext::Instance()->GetDevice().createShaderModuleUnique
			(vk::ShaderModuleCreateInfo(vk::ShaderModuleCreateFlags(), shaderSPV));
}
