#pragma once

#include "Script/Ini/ResourceDesc.h"
#include <cstdint>
#include "Common/EnumName.h"
#include <string>

namespace xxmi {

// Base of every object that the graphics backend owns and scripts refer to by name.
class BackendObject {
public:
	// The virtual destructor lets a parsed target own the ones the backend builds while parsing.
	virtual ~BackendObject() = default;
};

}

namespace xxmi {

// A BackendObject that is a resource, with a name and usage flags.
class BackendResource : public BackendObject {
public:
	virtual ResourceUsageFlags UsageFlags() const = 0;
	virtual const std::wstring &Name() const = 0;

	// Reaches every resource that shares this one's flags (the elements of its pool);
	// false when the flags are refused.
	virtual bool AddUsageFlags(const ResourceUsageFlags &extra) = 0;
};

}

namespace xxmi {

enum class ResourceFilterTargetType : uint32_t {
	INVALID = 0b00000000000000000000000000000000,

	FILTER = 0b00000000000000000000000000000001,
	EMPTY = 0b00000000000000000000000000000010,
};
SENSIBLE_ENUM(ResourceFilterTargetType);
static constexpr EnumName_t<const wchar_t*, ResourceFilterTargetType> ResourceFilterTypeNames[] = {
	{L"Filter", ResourceFilterTargetType::FILTER},
	{L"Empty", ResourceFilterTargetType::EMPTY},

	{nullptr, ResourceFilterTargetType::INVALID} // End of list marker
};

enum class ResourceFilterTargetEvaluationMode : uint32_t {
	INVALID         = 0b00000000000000000000000000000000,

	FILTER_IDENTITY = 0b00000000000000000000000000000001,
	FORMAT          = 0b00000000000000000000000000000010,
	CONFIDENCE      = 0b00000000000000000000000000000100,
};
SENSIBLE_ENUM(ResourceFilterTargetEvaluationMode);
static constexpr EnumName_t<const wchar_t*, ResourceFilterTargetEvaluationMode> ResourceFilterTargetEvaluationModeNames[] = {
	{L"FilterIdentity", ResourceFilterTargetEvaluationMode::FILTER_IDENTITY},
	{L"Format", ResourceFilterTargetEvaluationMode::FORMAT},
	{L"Confidence", ResourceFilterTargetEvaluationMode::CONFIDENCE},

	{nullptr, ResourceFilterTargetEvaluationMode::INVALID} // End of list marker
};

// What a filter reference says in the ini, with the backend filter it names already looked up.
struct ParsedFilterTarget {
	ResourceFilterTargetType type = ResourceFilterTargetType::INVALID;
	ResourceFilterTargetEvaluationMode evaluation_mode = ResourceFilterTargetEvaluationMode::INVALID;
	BackendObject *filter = nullptr;
};

}

namespace xxmi {

enum class ResourceCopyTargetType : uint32_t {
	INVALID                = 0b00000000000000000000000000000000, // 0x00000000

	// D3D resources
	EMPTY                  = 0b00000000000000000000000000000001, // 0x00000001
	CONSTANT_BUFFER        = 0b00000000000000000000000000000010, // 0x00000002
	SHADER_RESOURCE        = 0b00000000000000000000000000000100, // 0x00000004
	//
	// SAMPLER             = 0b00000000000000000000000000001000, // 0x00000008
	VERTEX_BUFFER          = 0b00000000000000000000000000010000, // 0x00000010
	INDEX_BUFFER           = 0b00000000000000000000000000100000, // 0x00000020
	STREAM_OUTPUT          = 0b00000000000000000000000001000000, // 0x00000040
	RENDER_TARGET          = 0b00000000000000000000000010000000, // 0x00000080
	DEPTH_STENCIL_TARGET   = 0b00000000000000000000000100000000, // 0x00000100
	UNORDERED_ACCESS_VIEW  = 0b00000000000000000000001000000000, // 0x00000200
	CUSTOM_RESOURCE        = 0b00000000000000000000010000000000, // 0x00000400

	D3D_RESOURCE_MASK      = 0b00000000000000000000011111111110, // 0x000007FE

	// Swap chains
	SWAP_CHAIN             = 0b00000000000000000000100000000000, // 0x00000800 - Meaning depends on whether or not upscaling has run yet this frame
	REAL_SWAP_CHAIN        = 0b00000000000000000001000000000000, // 0x00001000 - need this for upscaling used with "r_bb"
	FAKE_SWAP_CHAIN        = 0b00000000000000000010000000000000, // 0x00002000 - need this for upscaling used with "f_bb"
	
	SWAP_CHAIN_MASK        = 0b00000000000000000011100000000000, // 0x00003800

	// Special resources / pseudo-resources
	INI_PARAMS             = 0b00000000000000000100000000000000, // 0x00004000
	CURSOR_MASK            = 0b00000000000000001000000000000000, // 0x00008000
	CURSOR_COLOR           = 0b00000000000000010000000000000000, // 0x00010000
	THIS_RESOURCE          = 0b00000000000000100000000000000000, // 0x00020000
	POOL                   = 0b00000000000001000000000000000000, // 0x00040000
	CPU                    = 0b00000000000010000000000000000000, // 0x00080000
	VARIABLE               = 0b00000000000100000000000000000000, // 0x00100000

	SPECIAL_RESOURCE_MASK  = 0b00000000000111111100000000000000, // 0x001FC000

};
SENSIBLE_ENUM(ResourceCopyTargetType);
static constexpr EnumName_t<const wchar_t*, ResourceCopyTargetType> ResourceCopyTargetTypeNames[] = {
	{L"Empty", ResourceCopyTargetType::EMPTY},
	{L"ConstantBuffer", ResourceCopyTargetType::CONSTANT_BUFFER},
	{L"ShaderResource", ResourceCopyTargetType::SHADER_RESOURCE},
	{L"VertexBuffer", ResourceCopyTargetType::VERTEX_BUFFER},
	{L"IndexBuffer", ResourceCopyTargetType::INDEX_BUFFER},
	{L"StreamOutput", ResourceCopyTargetType::STREAM_OUTPUT},
	{L"RenderTarget", ResourceCopyTargetType::RENDER_TARGET},
	{L"DepthStencilTarget", ResourceCopyTargetType::DEPTH_STENCIL_TARGET},
	{L"UnorderedAccessView", ResourceCopyTargetType::UNORDERED_ACCESS_VIEW},
	{L"CustomResource", ResourceCopyTargetType::CUSTOM_RESOURCE},
	{L"IniParams", ResourceCopyTargetType::INI_PARAMS},
	{L"CursorMask", ResourceCopyTargetType::CURSOR_MASK},
	{L"CursorColor", ResourceCopyTargetType::CURSOR_COLOR},
	{L"ThisResource", ResourceCopyTargetType::THIS_RESOURCE},
	{L"Pool", ResourceCopyTargetType::POOL},
	{L"SwapChain", ResourceCopyTargetType::SWAP_CHAIN},
	{L"RealSwapChain", ResourceCopyTargetType::REAL_SWAP_CHAIN},
	{L"FakeSwapChain", ResourceCopyTargetType::FAKE_SWAP_CHAIN},
	{L"CPU", ResourceCopyTargetType::CPU},

	{nullptr, ResourceCopyTargetType::INVALID} // End of list marker
};

enum class ResourceCopyTargetEvaluationMode : uint32_t {
	INVALID                   = 0b00000000000000000000000000000000,

	// RESOURCE
	RESOURCE                  = 0b00000000000000000000000000000001,
	RESOURCE_IDENTITY         = 0b00000000000000000000000000000010,
	RESOURCE_STRIDE           = 0b00000000000000000000000000000100,
	RESOURCE_SOURCE_STRIDE    = 0b00000000000000000000000000001000,
	RESOURCE_SIZE             = 0b00000000000000000000000000010000,
	RESOURCE_OFFSET           = 0b00000000000000000000000000100000,
	RESOURCE_REGION_HASH      = 0b00000000000000000000000001000000,
	RESOURCE_SPATIAL_HASH     = 0b00000000000000000000000010000000,
	RESOURCE_REGION           = 0b00000000000000000000000100000000,
	RESOURCE_FORMAT           = 0b00000000000000000000001000000000,
	RESOURCE_WIDTH            = 0b00000000000000000000010000000000,
	RESOURCE_HEIGHT           = 0b00000000000000000000100000000000,
	RESOURCE_ARRAY            = 0b00000000000000000001000000000000,
	RESOURCE_MIPS             = 0b00000000000000000010000000000000,
	RESOURCE_BIND_FLAGS       = 0b00000000000000000100000000000000,
	RESOURCE_MATCH            = 0b00000000000000001000000000000000,
	RESOURCE_HAMMING_DISTANCE = 0b00000000000000010000000000000000,
	// Placeholder            = 0b00000000000000100000000000000000,
	RESOURCE_MASK             = 0b00000000000000111111111111111111,

	// POOL
	POOL_IDENTITY             = 0b00000000000001000000000000000000,
	POOL_SIZE                 = 0b00000000000010000000000000000000,
	POOL_INDEX                = 0b00000000000100000000000000000000,
	POOL_FULL_RANGE_RESOURCE  = 0b00000000001000000000000000000000,
	POOL_FULL_RANGE_VARIABLE  = 0b00000000010000000000000000000000,
	POOL_LAST_FRAME           = 0b00000000100000000000000000000000,
	POOL_RANGE                = 0b00000001000000000000000000000000, // PoolFoo[$a:$b]

	POOL_MASK                 = 0b00000001111111000000000000000000,

	// VARIABLE
	VARIABLE                  = 0b00000010000000000000000000000000,

	// LAYOUT
	LAYOUT_ELEMENT_FORMAT     = 0b00000100000000000000000000000000,
	LAYOUT_ELEMENT_OFFSET     = 0b00001000000000000000000000000000,

	// PIPELINE SLOT
	SLOT_RANGE                = 0b00010000000000000000000000000000, // ps-t[$a:$b]
	SLOT_FILTER               = 0b00100000000000000000000000000000, // ps-t[FilterA]

	// PoolFoo[Filter.A] as the destination of a filter pool; stores a link, not a resource.
	POOL_FILTER_ENTRY         = 0b01000000000000000000000000000000,
};
SENSIBLE_ENUM(ResourceCopyTargetEvaluationMode);
static constexpr EnumName_t<const wchar_t*, ResourceCopyTargetEvaluationMode> ResourceCopyTargetEvaluationModeNames[] = {
	{L"Resource", ResourceCopyTargetEvaluationMode::RESOURCE},
	{L"ResourceIdentity", ResourceCopyTargetEvaluationMode::RESOURCE_IDENTITY},
	{L"ResourceStride", ResourceCopyTargetEvaluationMode::RESOURCE_STRIDE},
	{L"ResourceSourceStride", ResourceCopyTargetEvaluationMode::RESOURCE_SOURCE_STRIDE},
	{L"ResourceSize", ResourceCopyTargetEvaluationMode::RESOURCE_SIZE},
	{L"ResourceOffset", ResourceCopyTargetEvaluationMode::RESOURCE_OFFSET},
	{L"ResourceRegionHash", ResourceCopyTargetEvaluationMode::RESOURCE_REGION_HASH},
	{L"ResourceSpatialHash", ResourceCopyTargetEvaluationMode::RESOURCE_SPATIAL_HASH},
	{L"ResourceFormat", ResourceCopyTargetEvaluationMode::RESOURCE_FORMAT},
	{L"ResourceWidth", ResourceCopyTargetEvaluationMode::RESOURCE_WIDTH},
	{L"ResourceHeight", ResourceCopyTargetEvaluationMode::RESOURCE_HEIGHT},
	{L"ResourceArray", ResourceCopyTargetEvaluationMode::RESOURCE_ARRAY},
	{L"ResourceMips", ResourceCopyTargetEvaluationMode::RESOURCE_MIPS},
	{L"ResourceHammingDistance", ResourceCopyTargetEvaluationMode::RESOURCE_HAMMING_DISTANCE},
	{L"ResourceMatch", ResourceCopyTargetEvaluationMode::RESOURCE_MATCH},
	{L"ResourceBindFlags", ResourceCopyTargetEvaluationMode::RESOURCE_BIND_FLAGS},

	{L"PoolIdentity", ResourceCopyTargetEvaluationMode::POOL_IDENTITY},
	{L"PoolSize", ResourceCopyTargetEvaluationMode::POOL_SIZE},
	{L"PoolIndex", ResourceCopyTargetEvaluationMode::POOL_INDEX},
	{L"PoolFullRangeResource", ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE},
	{L"PoolFullRangeVariable", ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE},
	{L"PoolRange", ResourceCopyTargetEvaluationMode::POOL_RANGE},
	{L"SlotRange", ResourceCopyTargetEvaluationMode::SLOT_RANGE},
	{L"PoolFilterEntry", ResourceCopyTargetEvaluationMode::POOL_FILTER_ENTRY},

	{L"Variable", ResourceCopyTargetEvaluationMode::VARIABLE},

	{L"LayoutElementFormat", ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT},
	{L"LayoutElementOffset", ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET},

	{nullptr, ResourceCopyTargetEvaluationMode::INVALID} // End of list marker
};

// What a command-list target says in the ini, apart from what it resolves to at run time.
struct ResourceTargetSpec {
	ResourceCopyTargetType type = ResourceCopyTargetType::INVALID;
	ResourceCopyTargetEvaluationMode evaluation_mode = ResourceCopyTargetEvaluationMode::RESOURCE;
	// Pipeline stage letter of a slot target (v, h, d, g, p, c):
	wchar_t shader_type = L'\0';
	unsigned slot = 0;
	// Bound for a slot given as an expression (ps-t[$i]):
	unsigned max_slot = 0;
	// Key of the custom resource or pool the target names:
	std::wstring custom_resource_name;
	bool forbid_view_cache = false;
	// PoolFoo->Match(x) on a filter pool: a custom resource target whose resource is picked when it runs.
	bool pool_match = false;
	// src-ps-t0: what the game last bound to the slot, whatever is bound to it now.
	bool game_binding = false;

	bool IsRange() const
	{
		return evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE
			|| evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE;
	}

	// src-ps-t0->Match(x) as a source: the slot is only taken when it matches.
	bool IsGameBindingMatch() const
	{
		return game_binding && evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH;
	}
};

// What two reads have to agree on to be reading the same pipeline slot.
struct SlotKey {
	ResourceCopyTargetType type = ResourceCopyTargetType::INVALID;
	wchar_t shader_type = L'\0';
	unsigned slot = 0;
	// ps-t0 and src-ps-t0 can hold different resources.
	bool game_binding = false;

	SlotKey() = default;
	explicit SlotKey(const ResourceTargetSpec &spec) :
		type(spec.type), shader_type(spec.shader_type), slot(spec.slot), game_binding(spec.game_binding)
	{}

	bool operator==(const SlotKey &) const = default;

	// A bind by a command list replaces what the slot holds, never what the game bound to it.
	bool IsReplacedByBind(ResourceCopyTargetType bound_type, wchar_t bound_shader_type, unsigned bound_slot) const
	{
		return !game_binding && type == bound_type && shader_type == bound_shader_type && slot == bound_slot;
	}
};

}
