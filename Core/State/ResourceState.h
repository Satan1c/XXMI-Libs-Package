#pragma once

#include <cstdint>
#include <set>
#include "../../Graphics/Common/EnumName.h"

enum class ShaderHashType {
	INVALID = -1,
	FNV,
	EMBEDDED,
	BYTECODE,
};
static constexpr xxmi::EnumName_t<const wchar_t *, ShaderHashType> ShaderHashNames[] = {
	{L"3dmigoto", ShaderHashType::FNV},
	{L"embedded", ShaderHashType::EMBEDDED},
	{L"bytecode", ShaderHashType::BYTECODE},
	{nullptr, ShaderHashType::INVALID} // End of list marker
};

enum class AsyncQueryType
{
	QUERY,
	PREDICATE,
	COUNTER,
};

// Bit values equal the D3D11_BIND_* flags; Commands/CommandList.h asserts it.
enum class DataCacheBindFlags {
	INVALID = 0x00000000,
	VERTEX_BUFFER = 0x1,
	INDEX_BUFFER = 0x2,
	CONSTANT_BUFFER = 0x4,
	SHADER_RESOURCE = 0x8,
	UNORDERED_ACCESS = 0x80,

	ALL_MASK = 0x1 | 0x2 | 0x4 | 0x8 | 0x80,
};
SENSIBLE_ENUM(DataCacheBindFlags);
static constexpr xxmi::EnumName_t<const wchar_t*, DataCacheBindFlags> DataCacheBindFlagNames[] = {
	{L"vertex_buffer", DataCacheBindFlags::VERTEX_BUFFER},
	{L"index_buffer", DataCacheBindFlags::INDEX_BUFFER},
	{L"constant_buffer", DataCacheBindFlags::CONSTANT_BUFFER},
	{L"shader_resource", DataCacheBindFlags::SHADER_RESOURCE},
	{L"unordered_access", DataCacheBindFlags::UNORDERED_ACCESS},
	{L"all", DataCacheBindFlags::ALL_MASK},
	{nullptr, DataCacheBindFlags::INVALID} // End of list marker
};

struct ResourceState
{
	bool deferred_contexts_enabled = true;
	bool dump_mips = true;

	ShaderHashType shader_hash_type = ShaderHashType::FNV;
	bool track_region_hashes = false;
	bool async_resource_load = false;
	DataCacheBindFlags cache_resource_data = static_cast<DataCacheBindFlags>(0);
	bool track_implicit_index_buffers = false;
	bool allow_buffer_resize = true;
	int texture_hash_version = 0;
	int dhash_mip_size = 0;
	bool dhash_allow_rehash = false;
	int track_texture_updates = 0;
	uint32_t ZBufferHashToInject = 0;

	// These five items work with the *original* resource hash:
	std::set<uint32_t> mRenderTargetInfo;					// std::set so that ShaderUsage.txt is sorted - lookup time is O(log N)
	std::set<uint32_t> mUnorderedAccessInfo;				// std::set so that ShaderUsage.txt is sorted - lookup time is O(log N)
	std::set<uint32_t> mDepthTargetInfo;					// std::set so that ShaderUsage.txt is sorted - lookup time is O(log N)
	std::set<uint32_t> mShaderResourceInfo;					// std::set so that ShaderUsage.txt is sorted - lookup time is O(log N)
	std::set<uint32_t> mCopiedResourceInfo;					// std::set so that ShaderUsage.txt is sorted - lookup time is O(log N)
};
