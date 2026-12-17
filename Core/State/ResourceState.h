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
	{.name = L"3dmigoto", .val = ShaderHashType::FNV},
	{.name = L"embedded", .val = ShaderHashType::EMBEDDED},
	{.name = L"bytecode", .val = ShaderHashType::BYTECODE},
	{.name = nullptr, .val = ShaderHashType::INVALID} // End of list marker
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
	{.name = L"vertex_buffer", .val = DataCacheBindFlags::VERTEX_BUFFER},
	{.name = L"index_buffer", .val = DataCacheBindFlags::INDEX_BUFFER},
	{.name = L"constant_buffer", .val = DataCacheBindFlags::CONSTANT_BUFFER},
	{.name = L"shader_resource", .val = DataCacheBindFlags::SHADER_RESOURCE},
	{.name = L"unordered_access", .val = DataCacheBindFlags::UNORDERED_ACCESS},
	{.name = L"all", .val = DataCacheBindFlags::ALL_MASK},
	{.name = nullptr, .val = DataCacheBindFlags::INVALID} // End of list marker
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
