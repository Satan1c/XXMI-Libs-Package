#pragma once

#include "../D3D11Objects.h"

#include <memory>
#include <array>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <forward_list>
#include <d3d11_1.h>
#include <DirectXMath.h>
#include "../util.h"
#include <WICTextureLoader.h>
#include <DDSTextureLoader.h>

#include "../DrawCallInfo.h"
#include "../Resources/ResourceHash.h"
#include "../Resources/D3D11InputLayout.h"
#include "../D3D11ScriptBackend.h"
#include "../../../Core/PoolIndex.h"
#include "../../../Core/IniParam.h"
#include "../../../Core/Commands/FlowCommands.h"
#include "../../../Core/Commands/RunCommands.h"
#include "../../../Core/Commands/IfCommand.h"
#include "../../../Core/Commands/CopyCommandList.h"
#include "../../../Core/Commands/AssignmentCommands.h"
#include "../../../Core/Commands/PoolVariableOperation.h"
#include "../../../Core/Commands/PoolCopyOperation.h"
#include "../../../Core/Commands/PoolRangeCopy.h"
#include "../../../Core/Commands/ResetPerFrameLimits.h"
#include "../../../Core/Commands/FilterCopy.h"
#include "../../../Core/Commands/ConditionalSlotCopy.h"
#include "../../../Script/Expressions/Expression.h"
#include "../../../Script/Commands/FlowControl.h"

// Forward declarations instead of #includes to resolve circular includes (we
// include D3D11*.h, which includes Globals.h, which includes us):
enum class FrameAnalysisOptions;
class ResourceFilterTarget;

static constexpr EnumName_t<const wchar_t *, VariableFlags> VariableFlagNames[] = {
	{L"global",  VariableFlags::GLOBAL},
	{L"persist", VariableFlags::PERSIST},
	{L"locked",  VariableFlags::LOCKED},

	{nullptr,       VariableFlags::INVALID} // End of list marker
};

extern std::vector<CommandList*> registered_command_lists;
extern std::unordered_set<CommandList*> command_lists_profiling;
extern std::unordered_set<CommandListCommand*> command_lists_cmd_profiling;
void clear_command_list_profiling();

struct InitialTexturesSnapshot
{
	static constexpr UINT SLOT_COUNT = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;

	// Initial SRVs captured at the beginning of the draw.
	// Non-null means that the slot is eligible for matching.
	std::array<ID3D11ShaderResourceView*, SLOT_COUNT> initial_textures{};

	// Hamming distance accepted for each slot during this draw.
	std::array<uint8_t, SLOT_COUNT> hamming_distance{};

	bool active = false;
	unsigned frame_number = 0;
	unsigned call_number = 0;

	UINT first_srv_slot = 0;
	UINT last_srv_slot = 0;

	InitialTexturesSnapshot()
	{
		hamming_distance.fill(65);
	}

	~InitialTexturesSnapshot();
	void Clear();
	void ResetMatches();

	void SnapshotInitialTextures(CommandListState* state);
};

// Forward declaration to avoid circular reference since Override.h includes
// D3D11Device.h includes D3D11Context.h includes CommandList.h
class PresetOverride;

class PresetCommand : public D3D11ScriptCommand {
public:
	PresetOverride *preset;
	bool exclude;

	PresetCommand() :
		preset(nullptr),
		exclude(false)
	{}

	void run(CommandListState*) override;
};

// One explicit command list section, as stored in explicitCommandListSections.
// The shape moved to Core (RunCommands.h) so the portable command can hold a
// pointer to it; CommandList is xxmi::ScriptProgram, so the two are the same
// type and there is exactly one definition.
using ExplicitCommandListSection = xxmi::ExplicitCommandListSection;

typedef std::unordered_map<std::wstring, ExplicitCommandListSection> ExplicitCommandListSections;
extern ExplicitCommandListSections explicitCommandListSections;

// Runs an explicit command list section. The run logic lives in the portable
// Core command; the adapter mirrors the parse-time fields into it and runs
// each nested list through RunD3D11Script so the observer instrumentation
// (profiling) is unchanged.
class RunExplicitCommandList : public D3D11ScriptCommand {
public:
	xxmi::RunExplicitCommandList portable;

	RunExplicitCommandList() = default;

	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

// XXX: If this is ever used for a purpose other than ShaderRegex in the future
// make sure the unlink_command_lists_and_filter_index function won't break
// whatever it is you are using it for.
class RunLinkedCommandList : public D3D11ScriptCommand {
public:
	xxmi::RunLinkedCommandList portable;

	RunLinkedCommandList(CommandList *link) :
		portable(link)
	{}

	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/gg615083(v=vs.85).aspx
enum class D3DCompileFlags {
	DEBUG                              = (1 << 0),
	SKIP_VALIDATION                    = (1 << 1),
	SKIP_OPTIMIZATION                  = (1 << 2),
	PACK_MATRIX_ROW_MAJOR              = (1 << 3),
	PACK_MATRIX_COLUMN_MAJOR           = (1 << 4),
	PARTIAL_PRECISION                  = (1 << 5),
	FORCE_VS_SOFTWARE_NO_OPT           = (1 << 6),
	FORCE_PS_SOFTWARE_NO_OPT           = (1 << 7),
	NO_PRESHADER                       = (1 << 8),
	AVOID_FLOW_CONTROL                 = (1 << 9),
	PREFER_FLOW_CONTROL                = (1 << 10),
	ENABLE_STRICTNESS                  = (1 << 11),
	ENABLE_BACKWARDS_COMPATIBILITY     = (1 << 12),
	IEEE_STRICTNESS                    = (1 << 13),
	OPTIMIZATION_LEVEL0                = (1 << 14),
	OPTIMIZATION_LEVEL1                = 0,
	OPTIMIZATION_LEVEL2                = ((1 << 14) | (1 << 15)),
	OPTIMIZATION_LEVEL3                = (1 << 15),
	WARNINGS_ARE_ERRORS                = (1 << 18),
	RESOURCES_MAY_ALIAS                = (1 << 19),
	ENABLE_UNBOUNDED_DESCRIPTOR_TABLES = (1 << 20),
	ALL_RESOURCES_BOUND                = (1 << 21),
	INVALID                            = (signed)0xffffffff,
};
SENSIBLE_ENUM(D3DCompileFlags);
static constexpr EnumName_t<const wchar_t *, D3DCompileFlags> D3DCompileFlagNames[] = {
	{L"debug", D3DCompileFlags::DEBUG},
	{L"skip_validation", D3DCompileFlags::SKIP_VALIDATION},
	{L"skip_optimization", D3DCompileFlags::SKIP_OPTIMIZATION},
	{L"pack_matrix_row_major", D3DCompileFlags::PACK_MATRIX_ROW_MAJOR},
	{L"pack_matrix_column_major", D3DCompileFlags::PACK_MATRIX_COLUMN_MAJOR},
	{L"partial_precision", D3DCompileFlags::PARTIAL_PRECISION},
	{L"force_vs_software_no_opt", D3DCompileFlags::FORCE_VS_SOFTWARE_NO_OPT},
	{L"force_ps_software_no_opt", D3DCompileFlags::FORCE_PS_SOFTWARE_NO_OPT},
	{L"no_preshader", D3DCompileFlags::NO_PRESHADER},
	{L"avoid_flow_control", D3DCompileFlags::AVOID_FLOW_CONTROL},
	{L"prefer_flow_control", D3DCompileFlags::PREFER_FLOW_CONTROL},
	{L"enable_strictness", D3DCompileFlags::ENABLE_STRICTNESS},
	{L"enable_backwards_compatibility", D3DCompileFlags::ENABLE_BACKWARDS_COMPATIBILITY},
	{L"ieee_strictness", D3DCompileFlags::IEEE_STRICTNESS},
	{L"optimization_level0", D3DCompileFlags::OPTIMIZATION_LEVEL0},
	{L"optimization_level1", D3DCompileFlags::OPTIMIZATION_LEVEL1},
	{L"optimization_level2", D3DCompileFlags::OPTIMIZATION_LEVEL2},
	{L"optimization_level3", D3DCompileFlags::OPTIMIZATION_LEVEL3},
	{L"warnings_are_errors", D3DCompileFlags::WARNINGS_ARE_ERRORS},
	// d3dcompiler47 only, but they won't hurt and adding them now means we
	// can use them when we do migrate later:
	{L"resources_may_alias", D3DCompileFlags::RESOURCES_MAY_ALIAS},
	{L"enable_unbounded_descriptor_tables", D3DCompileFlags::ENABLE_UNBOUNDED_DESCRIPTOR_TABLES},
	{L"all_resources_bound", D3DCompileFlags::ALL_RESOURCES_BOUND},
	{nullptr, D3DCompileFlags::INVALID} // End of list marker
};

class CustomShader
{
public:
	bool vs_override, hs_override, ds_override, gs_override, ps_override, cs_override;
	D3DCompileFlags compile_flags;
	ID3D11VertexShader *vs;
	ID3D11HullShader *hs;
	ID3D11DomainShader *ds;
	ID3D11GeometryShader *gs;
	ID3D11PixelShader *ps;
	ID3D11ComputeShader *cs;

	ID3DBlob *vs_bytecode, *hs_bytecode, *ds_bytecode;
	ID3DBlob *gs_bytecode, *ps_bytecode, *cs_bytecode;

	int blend_override;
	D3D11_BLEND_DESC blend_desc;
	D3D11_BLEND_DESC blend_mask;
	ID3D11BlendState *blend_state;
	FLOAT blend_factor[4], blend_factor_merge_mask[4];
	UINT blend_sample_mask, blend_sample_mask_merge_mask;

	int depth_stencil_override;
	D3D11_DEPTH_STENCIL_DESC depth_stencil_desc;
	D3D11_DEPTH_STENCIL_DESC depth_stencil_mask;
	ID3D11DepthStencilState *depth_stencil_state;
	UINT stencil_ref, stencil_ref_mask;

	int rs_override;
	D3D11_RASTERIZER_DESC rs_desc;
	D3D11_RASTERIZER_DESC rs_mask;
	ID3D11RasterizerState *rs_state;

	int sampler_override;
	D3D11_SAMPLER_DESC sampler_desc;
	ID3D11SamplerState* sampler_state;

	D3D11_PRIMITIVE_TOPOLOGY topology;

	CommandList command_list;
	CommandList post_command_list;

	bool substantiated;

	int max_executions_per_frame;
	unsigned frame_no;
	int executions_this_frame;

	CustomShader();
	~CustomShader();

	bool compile(char type, wchar_t *filename, const wstring *wname, const wstring *mod_namespace);
	void substantiate(ID3D11Device *mOrigDevice);

	void merge_blend_states(ID3D11BlendState *state, FLOAT blend_factor[4], UINT sample_mask, ID3D11Device *mOrigDevice);
	void merge_depth_stencil_states(ID3D11DepthStencilState *state, UINT stencil_ref, ID3D11Device *mOrigDevice);
	void merge_rasterizer_states(ID3D11RasterizerState *state, ID3D11Device *mOrigDevice);
};

typedef std::unordered_map<std::wstring, class CustomShader> CustomShaders;
extern CustomShaders customShaders;

class RunCustomShaderCommand : public D3D11ScriptCommand {
public:
	CustomShader *custom_shader;

	RunCustomShaderCommand() :
		custom_shader(nullptr)
	{}

	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

class SkipCommand : public D3D11ScriptCommand {
public:
	xxmi::SkipCommand portable;

	SkipCommand(wstring section) :
		portable(std::move(section))
	{}

	void run(CommandListState*) override;
};

// Handling=abort aborts the current command list, and any command lists that
// called it. e.g. it can be used in conjunction with checktextureoverride = oD
// to abort command list execution if a specific depth target is in use.
class AbortCommand : public D3D11ScriptCommand {
public:
	xxmi::AbortCommand portable;

	AbortCommand(wstring section) :
		portable(std::move(section))
	{}

	void run(CommandListState*) override;
};


enum class CustomResourceType {
	INVALID,
	BUFFER,
	STRUCTURED_BUFFER,
	RAW_BUFFER,
	TEXTURE1D,
	TEXTURE2D,
	TEXTURE3D,
	CUBE,
};
static constexpr EnumName_t<const wchar_t *, CustomResourceType> CustomResourceTypeNames[] = {
	// Use the same names as HLSL here since they are what shaderhackers
	// will see in the shaders, even if some of these have no distinction
	// from our point of view, or are just a misc flag:
	{L"Buffer", CustomResourceType::BUFFER},
	{L"StructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"AppendStructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"ConsumeStructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"ByteAddressBuffer", CustomResourceType::RAW_BUFFER},
	{L"Texture1D", CustomResourceType::TEXTURE1D},
	{L"Texture2D", CustomResourceType::TEXTURE2D},
	{L"Texture3D", CustomResourceType::TEXTURE3D},
	{L"TextureCube", CustomResourceType::CUBE},
	// RW variants are identical to the above (it's the usage that counts):
	{L"RWBuffer", CustomResourceType::BUFFER},
	{L"RWStructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"RWByteAddressBuffer", CustomResourceType::RAW_BUFFER},
	{L"RWTexture1D", CustomResourceType::TEXTURE1D},
	{L"RWTexture2D", CustomResourceType::TEXTURE2D},
	{L"RWTexture3D", CustomResourceType::TEXTURE3D},

	{nullptr, CustomResourceType::INVALID} // End of list marker
};

enum class CustomColorSpace {
	DEFAULT = DirectX::WIC_LOADER_FLAGS::WIC_LOADER_DEFAULT,
	SRGB    = DirectX::WIC_LOADER_FLAGS::WIC_LOADER_FORCE_SRGB,
	LINEAR  = DirectX::WIC_LOADER_FLAGS::WIC_LOADER_IGNORE_SRGB,
};
static constexpr EnumName_t<const wchar_t *, CustomColorSpace> CustomColorSpaceNames[] = {
	{L"sRGB", CustomColorSpace::SRGB},
	{L"Linear", CustomColorSpace::LINEAR},

	{nullptr, CustomColorSpace::DEFAULT} // End of list marker
};

// The bind flags are usually set automatically, but there are cases where
// these can be used to influence driver heuristics (e.g. a buffer that
// includes a render target or UAV bind flag may be stereoised), so we allow
// them to be set manually as well. If specified these will *replace* the bind
// flags 3DMigoto sets automatically - if you use these, you presumably know
// what you are doing. This enumeration is essentially the same as
// D3D11_BIND_FLAG, but this allows us to use parse_enum_option_string.
enum class CustomResourceBindFlags {
	INVALID         = 0x00000000,
	VERTEX_BUFFER   = D3D11_BIND_VERTEX_BUFFER,
	INDEX_BUFFER    = D3D11_BIND_INDEX_BUFFER,
	CONSTANT_BUFFER = D3D11_BIND_CONSTANT_BUFFER,
	SHADER_RESOURCE = D3D11_BIND_SHADER_RESOURCE,
	STREAM_OUTPUT   = D3D11_BIND_STREAM_OUTPUT,
	RENDER_TARGET   = D3D11_BIND_RENDER_TARGET,
	DEPTH_STENCIL   = D3D11_BIND_DEPTH_STENCIL,
	UNORDERED_ACCESS= D3D11_BIND_UNORDERED_ACCESS,
	DECODER         = D3D11_BIND_DECODER,
	VIDEO_ENCODER   = D3D11_BIND_VIDEO_ENCODER,
};
SENSIBLE_ENUM(CustomResourceBindFlags);
static constexpr EnumName_t<const wchar_t *, CustomResourceBindFlags> CustomResourceBindFlagNames[] = {
	{L"vertex_buffer", CustomResourceBindFlags::VERTEX_BUFFER},
	{L"index_buffer", CustomResourceBindFlags::INDEX_BUFFER},
	{L"constant_buffer", CustomResourceBindFlags::CONSTANT_BUFFER},
	{L"shader_resource", CustomResourceBindFlags::SHADER_RESOURCE},
	{L"stream_output", CustomResourceBindFlags::STREAM_OUTPUT},
	{L"render_target", CustomResourceBindFlags::RENDER_TARGET},
	{L"depth_stencil", CustomResourceBindFlags::DEPTH_STENCIL},
	{L"unordered_access", CustomResourceBindFlags::UNORDERED_ACCESS},
	{L"decoder", CustomResourceBindFlags::DECODER},
	{L"video_encoder", CustomResourceBindFlags::VIDEO_ENCODER},
	{nullptr, CustomResourceBindFlags::INVALID} // End of list marker
};

enum class DataCacheBindFlags {
	INVALID = 0x00000000,
	VERTEX_BUFFER = D3D11_BIND_VERTEX_BUFFER,
	INDEX_BUFFER = D3D11_BIND_INDEX_BUFFER,
	CONSTANT_BUFFER = D3D11_BIND_CONSTANT_BUFFER,

	ALL_MASK = D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER | D3D11_BIND_CONSTANT_BUFFER,
};
SENSIBLE_ENUM(DataCacheBindFlags);
static constexpr EnumName_t<const wchar_t*, DataCacheBindFlags> DataCacheBindFlagNames[] = {
	{L"vertex_buffer", DataCacheBindFlags::VERTEX_BUFFER},
	{L"index_buffer", DataCacheBindFlags::INDEX_BUFFER},
	{L"constant_buffer", DataCacheBindFlags::CONSTANT_BUFFER},
	{L"all", DataCacheBindFlags::ALL_MASK},
	{nullptr, DataCacheBindFlags::INVALID} // End of list marker
};

class ResourceFilter
{
public:
	wstring name;
	bool is_empty = true;

	uint64_t match_dhash = 0;
	DXGI_FORMAT match_format = DXGI_FORMAT_UNKNOWN;
	float match_confidence = 0.75f;

	ResourceFilter* ResolveFilter();
	bool SetSource(ResourceFilter* source);
	void CopyMetadataFrom(const ResourceFilter& src);

private:
	ResourceFilter* source_filter = nullptr;
};

typedef std::unordered_map<std::wstring, class ResourceFilter> ResourceFilters;
extern ResourceFilters resourceFilters;

// The ResourcePool holds a pool of cached resources for when a single copy
// operation or a custom resource may be copied to from multiple distinct
// incompatible resources (e.g. they may have differing sizes). This saves us
// from having to destroy the old cache and create a new one any time the game
// switches.
//
// The hash we are using is crc32c for the moment, which I think should (though
// I have not verified) produce distinct hashes for all distinct permutations
// of resource types and descriptions. We don't explicitly introduce any
// variations for different resource types, instead relying on the fact that
// the description size of each resource type is unique - and it would be
// highly unusual (though not forbidden) to mix different resource types in a
// single pool anyway.
typedef unordered_map<uint32_t, pair<ID3D11Resource*, ID3D11Device*>> ResourcePoolCache;
class ResourcePool
{
public:
	ResourcePoolCache cache;

	~ResourcePool();

	void emplace(uint32_t hash, ID3D11Resource *resource, ID3D11Device *device);
};

class CustomResourcePool;

class CustomResource
{
public:
	wstring name;

	ID3D11Resource *resource;
	std::unique_ptr<ResourceHandleInfo> handle_info;
	ResourcePool resource_pool;
	ID3D11Device *device;
	ID3D11View *view;
	bool is_null;

	D3D11_BIND_FLAG bind_flags;
	D3D11_RESOURCE_MISC_FLAG misc_flags;

	UINT stride;
	UINT offset;
	UINT buf_size;
	DXGI_FORMAT format;

	UINT source_stride;

	int max_copies_per_frame;
	unsigned frame_no;
	int copies_this_frame;

	CustomResourcePool* pool;
	int pool_index;

	wstring filename;
	bool substantiated;

	// Used to override description when copying or synthesise resources
	// from scratch:
	CustomResourceType override_type;
	CustomResourceBindFlags override_bind_flags;
	ResourceMiscFlags override_misc_flags;
	DXGI_FORMAT override_format;
	CustomColorSpace override_color_space;
	int override_width;
	int override_height;
	int override_depth;
	int override_mips;
	int override_array;
	int override_msaa;
	int override_msaa_quality;
	int override_byte_width;
	int override_stride;

	float width_multiply;
	float height_multiply;

	void *initial_data;
	size_t initial_data_size;

	CustomResource();
	~CustomResource();

	bool AddFlags(D3D11_BIND_FLAG extra_bind_flags, D3D11_RESOURCE_MISC_FLAG extra_misc_flags, bool recursive = true);
	void InitializeHandleInfo(void* data, size_t data_size);
	void SetHandleInfo(ID3D11Resource* source, size_t offset, size_t data_size);
	ResourceHandleInfo* GetHandleInfo();
	void Substantiate(ID3D11Device *mOrigDevice, D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags);
	void OverrideBufferDesc(D3D11_BUFFER_DESC *desc);
	void OverrideTexDesc(D3D11_TEXTURE1D_DESC *desc);
	void OverrideTexDesc(D3D11_TEXTURE2D_DESC *desc);
	void OverrideTexDesc(D3D11_TEXTURE3D_DESC *desc);
	void OverrideOutOfBandInfo(DXGI_FORMAT *format, UINT *stride);
	void ResetRuntimeState();
	void CopyMetadataFrom(const CustomResource& src);
	void expire(ID3D11Device *mOrigDevice1, ID3D11DeviceContext *mOrigContext1);

private:
	bool HasPNGsRGBChunk(wstring filename);
	DirectX::WIC_LOADER_FLAGS GetWICFlags(wstring filename);
	DirectX::DDS_LOADER_FLAGS GetDDSFlags();
	void LoadFromFile(ID3D11Device *mOrigDevice);
	void LoadBufferFromFile(ID3D11Device *mOrigDevice);
	void SubstantiateBuffer(ID3D11Device *mOrigDevice, void **buf, DWORD size);
	void SubstantiateTexture1D(ID3D11Device *mOrigDevice);
	void SubstantiateTexture2D(ID3D11Device *mOrigDevice);
	void SubstantiateTexture3D(ID3D11Device *mOrigDevice);
};

typedef std::unordered_map<std::wstring, class CustomResource> CustomResources;
extern CustomResources customResources;

enum class PoolIndexType : uint8_t {
	INVALID          = 0b00000000,

	// Direct Index Types
	RING             = 0b00000001,
	STATIC           = 0b00000010,

	// Index Table Based Types
	FIFO             = 0b00000100,
	SPATIAL          = 0b00001000,

	INDEX_TABLE_MASK = 0b00001100,
};
SENSIBLE_ENUM(PoolIndexType);

static constexpr EnumName_t<const wchar_t*, PoolIndexType> PoolIndexTypeNames[] = {
	{L"ring",    PoolIndexType::RING},
	{L"fifo",    PoolIndexType::FIFO},
	{L"static",  PoolIndexType::STATIC},
	{L"spatial", PoolIndexType::SPATIAL},
	{nullptr, PoolIndexType::INVALID} // End of list marker
};

struct PoolElement
{
	enum class Type
	{
		None,
		Resource,
		Variable,
		Mixed,
	};

	enum class ResetType
	{
		All,
		Resource,
		Variable
	};

	Type type = Type::None;
	CustomResource* resource = nullptr;      // Lifetime managed by global resource registry `customResources`.
	CommandListVariable* variable = nullptr; // Lifetime managed by global variable registry `command_list_globals`.
};

class CustomResourcePool
{
public:
	wstring name;

	PoolIndexType index_type = PoolIndexType::RING;
	bool lazy_initialization = true;
	bool element_type_switch_reset = true;
	bool allocate_slot_on_missing = false;
	unsigned expiration_timeout_frames = UINT32_MAX;
	bool reset_expired_elements = false;
	bool read_refreshes_expiration = false;
	uint32_t spatial_radius = 0;

	CustomResource* resource_template = nullptr;
	std::unique_ptr<CommandListVariable> variable_template;

	// Portable index math. Config fields are mirrored from this pool's
	// public fields in Initialize (backend fields stay the source of truth
	// until the parse code moves to Core in Batch 4).
	xxmi::core::PoolIndex index;

	void Initialize(size_t pool_size);
	bool PropagateFlags(D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags);

	size_t RingIndex(float id) const;
	size_t GetElementIndex(float id, bool use_ring_index, bool is_assignment);
	CustomResource* GetResource(float id, bool template_lookup, bool use_ring_index, bool is_assignment);
	CommandListVariable* GetVariable(float id, bool template_lookup, bool use_ring_index, bool is_assignment);
	size_t GetPoolSize();
	unsigned GetLastUpdateFrame(float id, bool use_ring_index);

	bool SetSourcePool(CustomResourcePool* source);
	CustomResourcePool* ResolvePool();
	void CopyMetadataFrom(const CustomResourcePool& other);

	void ResetElements(PoolElement::ResetType reset_type = PoolElement::ResetType::All);
	void ResetPool(bool reset_elements = true);

private:
	void InitializeResource(size_t pool_index);
	void InitializeVariable(size_t pool_index);

	void SwitchElementType(PoolElement& element, PoolElement::Type new_type);

	void ResetResource(CustomResource* custom_resource);
	void ResetVariable(CommandListVariable* variable);
	void ResetElement(size_t pool_index, PoolElement::ResetType reset_type = PoolElement::ResetType::All);

	CustomResourcePool* source_pool = nullptr;

	size_t pool_size = 0;

	std::vector<PoolElement> elements;
};

typedef std::unordered_map<std::wstring, CustomResourcePool> CustomResourcePools;
extern CustomResourcePools customResourcePools;

// Bind flags of a custom resource referenced into another custom resource or
// pool depend on where that destination is referenced in turn, which may be
// parsed later (section parse order is arbitrary). Edges are collected while
// parsing and resolved to a fixed point once every command list is parsed.
void ClearDeferredBindFlags();
void PropagateDeferredBindFlags();

// Forward declaration since TextureOverride also contains a command list
struct TextureOverride;

enum class ResourceCopyTargetType : uint32_t {
	INVALID                = 0b00000000000000000000000000000000, // 0x00000000

	// D3D resources
	EMPTY                  = 0b00000000000000000000000000000001, // 0x00000001
	CONSTANT_BUFFER        = 0b00000000000000000000000000000010, // 0x00000002
	SHADER_RESOURCE        = 0b00000000000000000000000000000100, // 0x00000004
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
	// Placeholder            = 0b00000000000000001000000000000000,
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
	{L"ResourceBindFlags", ResourceCopyTargetEvaluationMode::RESOURCE_BIND_FLAGS},

	{L"PoolIdentity", ResourceCopyTargetEvaluationMode::POOL_IDENTITY},
	{L"PoolSize", ResourceCopyTargetEvaluationMode::POOL_SIZE},
	{L"PoolIndex", ResourceCopyTargetEvaluationMode::POOL_INDEX},
	{L"PoolFullRangeResource", ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE},
	{L"PoolFullRangeVariable", ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE},
	{L"PoolRange", ResourceCopyTargetEvaluationMode::POOL_RANGE},
	{L"SlotRange", ResourceCopyTargetEvaluationMode::SLOT_RANGE},

	{L"Variable", ResourceCopyTargetEvaluationMode::VARIABLE},

	{L"LayoutElementFormat", ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT},
	{L"LayoutElementOffset", ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET},

	{nullptr, ResourceCopyTargetEvaluationMode::INVALID} // End of list marker
};

class CommandListExpression;

struct MemberArg
{
	enum class Type {
		None = 0,
		Float,
		Signed,
		Unsigned,
		String,
		Hash,
		Resource,
		Filter,
	};

	Type type = Type::None;

	unique_ptr<CommandListExpression> expression;

	std::wstring constant_string;
	uint64_t constant_hash;
	std::unique_ptr<ResourceCopyTarget> resource;
	std::unique_ptr<ResourceFilterTarget> filter;

	float GetValue(CommandListState* state);
	const std::wstring& GetString() const;
};

enum class IniParserResult : uint8_t {
	TOKEN_NOT_FOUND = 0,
	TOKEN_FOUND = 1,
	SYNTAX_ERROR = 2,
};


class SyntaxTarget
{
public:
	static constexpr size_t MAX_MEMBER_ARGS_COUNT = 4;
	std::array<MemberArg, MAX_MEMBER_ARGS_COUNT> member_args{};

private:
	static IniParserResult extract_arguments(const wchar_t* target, size_t& length, const wchar_t*& args_start, const wchar_t*& args_end);
	static bool suffix_equals(const wchar_t* str, size_t len, const wchar_t* suffix, size_t suffix_len);

protected:

    template<typename Mode>
    struct MemberInfo {
        const wchar_t* keyword;
        size_t len;
        Mode mode;
        std::array<MemberArg::Type, MAX_MEMBER_ARGS_COUNT> args{};

        size_t num_args() const
        {
            size_t n = 0;
            while (n < args.size() && args[n] != MemberArg::Type::None)
                ++n;
            return n;
        }
    };

    template<typename Mode>
    bool ParseMemberArguments(
        const MemberInfo<Mode>& member,
        const wchar_t* args_start,
        const wchar_t* args_end,
        const wstring* ini_namespace,
        CommandListScope* scope);

	template<typename Mode, size_t N>
	IniParserResult ParseTargetMember(
		const MemberInfo<Mode>(&members)[N],
		const wchar_t*& target,
		size_t& length,
		wstring& temp_target,
		Mode& evaluation_mode,
		const wstring* ini_namespace,
		CommandListScope* scope);
};


enum class ShaderTargetEvaluationMode : uint32_t {
	INVALID            = 0b00000000000000000000000000000000,

	SHADER             = 0b00000000000000000000000000000001,

	DCL_CB_MASK        = 0b00000000000000000000000000000010,
	DCL_CB_TYPE        = 0b00000000000000000000000000000100,
	DCL_CB_SIZE        = 0b00000000000000000000000000001000,

	DCL_SRV_MASK       = 0b00000000000000000000000000010000,
	DCL_SRV_TYPE       = 0b00000000000000000000000000100000,
	DCL_SRV_DIMENSION  = 0b00000000000000000000000001000000,
	DCL_SRV_STRIDE     = 0b00000000000000000000000010000000,

	DCL_CB_SLOT_COUNT  = 0b00000000000000000000000100000000,
	DCL_CB_FIRST_SLOT  = 0b00000000000000000000001000000000,
	DCL_CB_LAST_SLOT   = 0b00000000000000000000010000000000,

	DCL_SRV_SLOT_COUNT = 0b00000000000000000000100000000000,
	DCL_SRV_FIRST_SLOT = 0b00000000000000000001000000000000,
	DCL_SRV_LAST_SLOT  = 0b00000000000000000010000000000000,
};
SENSIBLE_ENUM(ShaderTargetEvaluationMode);
//static EnumName_t<const wchar_t*, ShaderTargetEvaluationMode> ShaderTargetEvaluationModeNames[] = {
//	{L"Shader", ShaderTargetEvaluationMode::SHADER},
//
//	{NULL, ShaderTargetEvaluationMode::INVALID} // End of list marker
//};


class ShaderTarget : public SyntaxTarget
{
public:
	using MemberInfo = SyntaxTarget::MemberInfo<ShaderTargetEvaluationMode>;

	ShaderTargetEvaluationMode evaluation_mode = ShaderTargetEvaluationMode::SHADER;
	wchar_t shader_type = L'\0';

	bool ParseTarget(const wchar_t* target, bool is_source, const wstring* ini_namespace, CommandListScope* scope);

private:
	IniParserResult ParseTargetMember(const wchar_t*& target, size_t& length, wstring& temp_target, const wstring* ini_namespace, CommandListScope* scope);
	IniParserResult ParseShaderPipelineSlot(const wchar_t*& target, size_t length, bool is_source);
};


// A resource and how to read it: the view it came from,
// plus the buffer layout that neither of them always knows on its own.
// A structured buffer's stride comes from the resource,
// a typed buffer's from the view's format,
// a constant buffer's region from the call that bound it.
// The copy pipeline passes all of this around as one value:
// every stage either forwards it untouched, or fills in what was still unknown.
struct ResourceCopyInfo {
	ID3D11Resource *resource = nullptr;
	ID3D11View *view = nullptr;
	UINT stride = 0;
	UINT offset = 0; // In bytes
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
	UINT size = 0;   // In bytes

	ResourceCopyInfo() {}
	ResourceCopyInfo(ID3D11Resource *resource, ID3D11View *view) :
		resource(resource), view(view)
	{}

	// Adopts the layout of the other side of the copy;
	// keeps the resource, view and size of this one:
	void TakeLayoutFrom(const ResourceCopyInfo &other)
	{
		stride = other.stride;
		offset = other.offset;
		format = other.format;
	}
};

// D3D11 keeps a resource's description behind a GetDesc() of its own per dimension,
// with no field in common between the four.
// This reads whichever one applies into the shape the <target>->Property accessors below ask about,
// so that each of them is left with only the property it is for.
struct ResourceDescInfo {
	D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
	UINT width = 0;       // ByteWidth for a buffer
	UINT height = 0;      // 1 for a 1D texture, 0 for a buffer
	UINT array_size = 0;  // 1D and 2D textures only
	UINT mip_levels = 0;  // Textures only
	UINT stride = 0;      // StructureByteStride, buffers only
	UINT bind_flags = 0;
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; // Buffers have none

	bool is_buffer() const { return dimension == D3D11_RESOURCE_DIMENSION_BUFFER; }
	// A 3D texture has depth where the other two have an array size,
	// so it is not one of these:
	bool has_array() const
	{
		return dimension == D3D11_RESOURCE_DIMENSION_TEXTURE1D
			|| dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D;
	}
	bool is_texture() const
	{
		return has_array() || dimension == D3D11_RESOURCE_DIMENSION_TEXTURE3D;
	}
};

// What two property reads have to agree on to be reading the same resource.
// Not the ResourceCopyTarget itself:
// every operand of an expression holds its own copy of the target it reads,
// so `ps-t0->Width` and `ps-t0->Height` arrive as two targets naming one slot.
// Every field is a plain member of the target, so building a key resolves nothing and costs nothing.
struct ResolvedResourceKey {
	ResourceCopyTargetType type = ResourceCopyTargetType::INVALID;
	wchar_t shader_type = L'\0';
	unsigned slot = 0;
	// A custom resource named directly, or indexed statically (PoolFoo[0]):
	const CustomResource *custom_resource = nullptr;
	// A bare pool, which answers for its template, and tells two of them apart:
	const CustomResourcePool *pool = nullptr;

	bool operator==(const ResolvedResourceKey &other) const
	{
		return type == other.type && shader_type == other.shader_type
			&& slot == other.slot && custom_resource == other.custom_resource
			&& pool == other.pool;
	}
};

// A target resolved to what it holds, with the description read off it at most once however many properties ask,
// and the texture filter index worked out at most once however many conditions compare it.
// Owns the references it resolved.
struct ResolvedResource {
	ResolvedResource() = default;
	ResolvedResource(const ResolvedResource &) = delete;
	ResolvedResource &operator=(const ResolvedResource &) = delete;

	ResolvedResourceKey key;
	ResourceCopyInfo info;

	// Only once info.resource is known to be there:
	// a target with nothing bound resolves to no resource, and has no description to read:
	const ResourceDescInfo &Description();

	// What `o0 == 1234` compares:
	// the filter_index of the highest priority [TextureOverride] matching this resource,
	// which costs a handle info lookup, the global lock and a walk of its candidates to work out.
	// Filled by the first condition that asks, read by the rest.
	bool FilterIndex(float *filter_index) const;
	void SetFilterIndex(float filter_index);

	void Release();

private:
	ResourceDescInfo desc;
	bool described = false;
	float filter = 0.0f;
	bool filtered = false;
};

// A resolve made for one read, which the read is finished with at the end of its scope:
// released here unless it is one the run keeps.
class ResolvedResourceRead {
public:
	ResolvedResourceRead(ResourceCopyTarget &target, CommandListState *state, CustomResource *custom_resource = nullptr);
	~ResolvedResourceRead();
	ResolvedResourceRead(const ResolvedResourceRead &) = delete;
	ResolvedResourceRead &operator=(const ResolvedResourceRead &) = delete;

	ResolvedResource *operator->() { return resolved; }
	ResolvedResource &operator*() { return *resolved; }

private:
	// Where a resolve goes when the run has no cache to keep it in:
	ResolvedResource local;
	ResolvedResource *resolved;
};

class ResourceCopyTarget : public SyntaxTarget
{
public:
    using MemberInfo = SyntaxTarget::MemberInfo<ResourceCopyTargetEvaluationMode>;

	ResourceCopyTargetType type = ResourceCopyTargetType::INVALID;
	ResourceCopyTargetEvaluationMode evaluation_mode = ResourceCopyTargetEvaluationMode::RESOURCE;
	wchar_t shader_type = L'\0';
	unsigned slot = 0;

	CustomResourcePool* custom_resource_pool = nullptr;
	std::unique_ptr<CommandListExpression> pool_dynamic_index_expression = nullptr;

	// Pipeline slot given as an expression (ps-t[$i]); slot is resolved
	// at runtime and must stay below max_slot:
	std::unique_ptr<CommandListExpression> slot_expression = nullptr;
	unsigned max_slot = 0;

	// Inclusive bounds for SLOT_RANGE (ps-t[$a:$b]) and POOL_RANGE
	// (PoolFoo[$a:$b]) targets. Null for a bare "ps-t" / "PoolFoo" side,
	// which inherits the other side's bounds:
	std::unique_ptr<CommandListExpression> range_start = nullptr;
	std::unique_ptr<CommandListExpression> range_end = nullptr;

	ResourceFilter* slot_filter = nullptr;

	bool forbid_view_cache = false;

	// allow_range: accept ps-t[$a:$b] / PoolFoo[$a:$b] / bare ps-t targets,
	// only meaningful for commands that iterate the range.
	bool ParseTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, CommandListScope* scope, bool allow_custom = true, bool allow_range = false);
	bool IsRange() const;

	// Slot for this draw, or UINT_MAX (with a warning) if a dynamic slot
	// expression is out of range:
	unsigned ResolveSlot(CommandListState *state);
	// Range bounds for this draw; false (with a warning) if invalid. Pool
	// bounds may be negative or past the end, they wrap like PoolFoo[-1]:
	bool ResolveRange(CommandListState *state, int *first, unsigned *count);
	// Pool size or slot count, whichever bounds this target's range:
	unsigned RangeLimit();

	void SetCustomResource(CustomResource* resource);

	template<typename StaticT, typename Getter>
	StaticT* GetPoolObject(StaticT* static_object, CommandListState* state, bool is_assignment, Getter getter);

	CustomResource* GetCustomResource(CommandListState* state, bool is_assignment = false);
	CommandListVariable* GetPoolVariable(CommandListState* state, bool is_assignment = false);
	ResourceFilter* GetSlotFilter() { return slot_filter ? slot_filter->ResolveFilter() : nullptr; };

	// What the target holds right now, with the layout it is bound with filled into info.
	// The caller owns a reference on the resource returned and on info->view,
	// and info->resource is left alone.
	// dst is only used to substantiate a custom resource with the bind flags its destination needs.
	// resolved_custom is the custom resource the caller has already resolved,
	// so that a dynamic pool index (PoolFoo[$i]) is evaluated once, not twice.
	ID3D11Resource *GetResource(CommandListState *state, ResourceCopyInfo *info, ResourceCopyTarget *dst=nullptr,
			CustomResource *resolved_custom=nullptr);
	void SetResource(CommandListState *state, const ResourceCopyInfo &binding);

	void FindTextureOverrides(
			CommandListState *state,
			bool *resource_found,
			TextureOverrideMatches *matches);
	// The same matching, for a resource already resolved,
	// which is how a filter index comparison gets at it without resolving again:
	void MatchTextureOverrides(CommandListState *state, const ResourceCopyInfo &info, TextureOverrideMatches *matches);
	float TextureFilterIndex(CommandListState *state);

	float GetResourceId(CommandListState* state);
	float GetPoolId();
	float GetResourceStride(CommandListState* state);
	float GetResourceSize(CommandListState* state);
	float GetResourceOffset(CommandListState* state);
	float GetResourceRegionHash(CommandListState* state);
	float GetResourceSpatialHash(CommandListState* state);
	float GetResourceFormat(CommandListState* state);
	float GetResourceWidth(CommandListState* state);
	float GetResourceHeight(CommandListState* state);
	float GetResourceArray(CommandListState* state);
	float GetResourceMips(CommandListState* state);
	float GetResourceHammingDistance(CommandListState* state);
	D3D11_BIND_FLAG GetResourceBindFlags(CommandListState *state);
	float GetPoolElementLastFrame(CommandListState* state);

	D3D11_BIND_FLAG BindFlags(CommandListState *state, D3D11_RESOURCE_MISC_FLAG *misc_flags=nullptr);

private:
	friend class ResolvedResourceRead;

	// What every <target>->Property accessor shares.
	// ResourceProperty() resolves the target, hands read() the resource, and releases what it resolved;
	// TryResolvePropertyMetadata() checks whether the property lookup can proceed;
	// BufferRegionOffset() is where in a buffer slot the contents start.
	template <typename ReadProperty>
	float ResourceProperty(CommandListState *state, ReadProperty read, CustomResource *custom_resource = nullptr);
	ResolvedResource *ResolveForProperty(CommandListState *state, ResolvedResource *local, CustomResource *custom_resource = nullptr);
	bool TryResolvePropertyMetadata(CommandListState *state, CustomResource **custom_resource);
	UINT BufferRegionOffset(CommandListState *state, const ResourceCopyInfo &info);

	void StoreInCustomResource(CommandListState *state, const ResourceCopyInfo &binding);

	bool AcceptParsedTarget(IniParserResult ret, bool allow_range) const;
	bool ParseRangeBounds(const wstring& text, size_t colon, const wstring* ini_namespace, CommandListScope* scope);
	IniParserResult ParseTargetPrefix(const wchar_t*& target, size_t& length);
	IniParserResult ParseTargetMember(const wchar_t*& target, size_t& length, wstring& temp_target, const wstring* ini_namespace, CommandListScope* scope);
	IniParserResult ParseTargetPipelineSlot(const wchar_t*& target, size_t length, bool is_source, const wstring* ini_namespace, CommandListScope* scope);
	IniParserResult ParseTargetSlotExpression(const wchar_t* text, size_t length, const wstring* ini_namespace, CommandListScope* scope);
	IniParserResult ParseTargetCustomResource(const wchar_t*& target, size_t length, const wstring* ini_namespace, CommandListScope* scope);
	IniParserResult ParseTargetPool(const wchar_t*& target, size_t length, const wstring* ini_namespace, CommandListScope* scope, bool is_source);

	CustomResource* static_custom_resource = nullptr;  // Read access should go via GetCustomResource
	CommandListVariable* static_pool_variable = nullptr;
};

enum class ResourceCopyOptions {
	INVALID         = 0b0000000000000000,

	COPY            = 0b0000000000000001,
	RESOLVE_MSAA    = 0b0000000000001000,
	COPY_DESC       = 0b0000000010000000,
	REFERENCE       = 0b0000000000000010,
	
	COPY_MASK       = 0b0000000011001001, // Anything that implies a copy
	COPY_TYPE_MASK  = 0b0000000011001011, // Anything that implies a copy or a reference

	UNLESS_NULL     = 0b0000000000000100,
	MONO            = 0b0000000000100000,
	SET_VIEWPORT    = 0b0000000100000000,
	NO_VIEW_CACHE   = 0b0000001000000000,
	RAW_VIEW        = 0b0000010000000000,
	
	UNKNOWN         = 0b1000000000000000, // Parsing encountered unknown options
};
SENSIBLE_ENUM(ResourceCopyOptions);
static constexpr EnumName_t<const wchar_t *, ResourceCopyOptions> ResourceCopyOptionNames[] = {
	{L"copy", ResourceCopyOptions::COPY},
	{L"ref", ResourceCopyOptions::REFERENCE},
	{L"reference", ResourceCopyOptions::REFERENCE},
	{L"copy_desc", ResourceCopyOptions::COPY_DESC},
	{L"copy_description", ResourceCopyOptions::COPY_DESC},
	{L"unless_null", ResourceCopyOptions::UNLESS_NULL},
	{L"mono", ResourceCopyOptions::MONO},
	{L"set_viewport", ResourceCopyOptions::SET_VIEWPORT},
	{L"no_view_cache", ResourceCopyOptions::NO_VIEW_CACHE},
	{L"raw", ResourceCopyOptions::RAW_VIEW},

	// This one currently depends on device support for resolving the
	// given texture format (D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE), and
	// currently has no fallback, so we can't rely on it - don't encourage
	// people to use it and don't document it. TODO: Implement a fallback
	// using a shader to resolve any unsupported formats.
	{L"resolve_msaa", ResourceCopyOptions::RESOLVE_MSAA},

	{nullptr, ResourceCopyOptions::INVALID} // End of list marker
};
// TODO: Add support for more behaviour modifiers, here's a few ideas
// off the top of my head - I don't intend to implement all these
// unless we have a proven need for them or maybe if they are trivial
// and have real potential to be useful later. For now they are just
// food for thought:
//
// view_format= - override DXGI Format when creating a view
// if_dest_is_null - only perform the operation if the destination is not currently assigned
// if_dest_is_compatible - only perform the operation if the destination exists, and is compatible with the source
// if_dest_is_null_or_incompatible - only perform the operation if the destination is not currently assigned, or is incompatible
// copy_subresource_region=... - Use copy_subresource_region instead of copy_resource
// mip_map, array, etc. - create a view that exposes only part of the resource
// overwrite - instead of creating a new resource for a copy operation, overwrite the resource already assigned to the destination (if it exists and is compatible)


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

class ResourceFilterTarget : public SyntaxTarget
{
public:
	using MemberInfo = SyntaxTarget::MemberInfo<ResourceFilterTargetEvaluationMode>;

	ResourceFilterTargetType type = ResourceFilterTargetType::INVALID;
	ResourceFilterTargetEvaluationMode evaluation_mode = ResourceFilterTargetEvaluationMode::INVALID;

	bool ParseTarget(const wchar_t* target, bool is_source, const wstring* ini_namespace, CommandListScope* scope);
	ResourceFilter* GetFilter() { return filter ? filter->ResolveFilter() : nullptr; }

	float GetFilterId(CommandListState* state);

	ResourceFilter* filter = nullptr;

private:
	IniParserResult ParseTargetPrefix(const wchar_t*& target, size_t& length);
	IniParserResult ParseTargetMember(const wchar_t*& target, size_t& length, wstring& temp_target, const wstring* ini_namespace, CommandListScope* scope);
};


class ResourceFilterCopyOperation : public D3D11ScriptCommand {
public:
	ResourceFilterTarget src;
	ResourceFilterTarget dst;
	ResourceCopyOptions options;

	void run(CommandListState*) override;

private:
	// The dispatch shape is portable (Core FilterCopy.h); the failed_root
	// cycle detection compares ResourceFilter* roots, so it stays here in the
	// injected copy_filter_fields callback:
	xxmi::ResourceFilterCopyOperation portable;
	ResourceFilter* failed_root = nullptr;
};


// What a ResourceCopyOperation would have bound to its destination slot,
// collected by a batch so several slots can be set with one call. The
// references are owned by the batch.
struct DeferredBinding {
	ID3D11Resource *resource = nullptr;
	ID3D11View *view = nullptr;
	UINT offset = 0;   // Constant buffers only, in bytes
	UINT size = 0;
	bool assigned = false; // false: unless_null kept the current binding
};

// Which side of a batchable copy the batch owns:
// a bind batch drives the destination slot, a fetch batch reads the source.
// Everything in the optimiser that differs between the two is selected by this.
enum class BatchDirection {
	Bind,
	Fetch,
};

// Where a copy keeps the resource and view it creates between runs.
// Normally they live in the ResourceCopyOperation, so each line gets its own.
// A copy to a custom resource caches them on the custom resource instead,
// so that several lines copying to the same destination share one resource.
struct ResourceCopyCache {
	CustomResource *custom_resource = nullptr; // Only a custom resource destination has one
	ID3D11Resource **resource = nullptr;
	ID3D11Device **device = nullptr;           // Only a custom resource records it
	ResourcePool *pool = nullptr;
	ID3D11View **view = nullptr;
};

class ResourceCopyOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options;

	ID3D11Resource *cached_resource;
	ResourcePool resource_pool;
	ID3D11View *cached_view;

	// Set by ShaderResourceBindBatch while it runs this operation: the
	// resolved binding is handed back through here instead of being bound.
	DeferredBinding *deferred = nullptr;

	// Set by PoolRangeCopyOperation, whose element operation has no ini_line of its own:
	// logs name the outer command's line instead of a per-draw copy.
	wstring *log_line = nullptr;

	ResourceCopyOperation();
	~ResourceCopyOperation();

	void CopyResourceToResource(CommandListState* state, const ResourceCopyInfo& src_info);
	void CopyResourceToPool(CommandListState* state, const ResourceCopyInfo& src_info);
	// Copies a resolved source to the destination,
	// then releases what the caller got from GetResource():
	void CopyResolvedSource(CommandListState* state, const ResourceCopyInfo& src_info);

	void run(CommandListState*) override;
	// Used by ShaderResourceFetchBatch, which fetched the source itself:
	virtual void RunWithSource(CommandListState* state, ID3D11Resource* src_resource, ID3D11View* src_view);
	// The slot a batch groups this operation by.
	// A folded if/elif/else chain overrides it:
	// the slot it drives is its branches', not its own.
	virtual const ResourceCopyTarget& BatchTarget(BatchDirection direction) const;
	virtual bool IsBatchable() const { return true; }

private:
	// src_info by value: each destination refines its own copy of it.
	void CopyResourceToTarget(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo src_info);

	// The stages of CopyResourceToTarget(), in the order it runs them:
	bool PrepareDestination(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, ResourceCopyCache* cache);
	bool WithinCopyBudget(CommandListState* state, CustomResource* custom_resource);
	void LogBindFlags(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyCache& cache, const ResourceCopyInfo& src_info);
	bool CopyToCachedResource(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info);
	void ReferenceSource(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info);
	void BindCopyResult(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info);
	void SetOrDeferResource(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& binding);
};

// Adjacent resource copies between a contiguous range of shader resource
// slots and custom resources, merged by the optimiser into a single
// XXGet/SetShaderResources call. The operations still resolve their own
// views and run in ini order, so duplicate slots and unless_null keep their
// sequential meaning.
class ShaderResourceBatch : public D3D11ScriptCommand {
public:
	wchar_t shader_type = L'\0';
	unsigned first_slot = 0;
	unsigned count = 0;
	// Bind only: at least one operation is unless_null, so the batch reads
	// the current bindings of its whole range first and only overwrites the
	// slots whose operation actually assigned something. Everything else
	// (unless_null slots with a null source, gaps between slots) is written
	// back as it was:
	bool prefetch_current_bindings = false;
	std::vector<std::shared_ptr<ResourceCopyOperation>> operations;
};

// "<stage>-tN = ref ResourceFoo" lines: one XXSetShaderResources
class ShaderResourceBindBatch : public ShaderResourceBatch {
public:
	void run(CommandListState*) override;
};

// "ResourceFoo = ref <stage>-tN" lines: one XXGetShaderResources
class ShaderResourceFetchBatch : public ShaderResourceBatch {
public:
	void run(CommandListState*) override;
};

// One branch of an if/elif/else chain folded into a ConditionalSlotCopyOperation:
// condition is NULL for the unconditional terminal branch,
// the else, or the "no branch taken" sentinel below.
// op is NULL when that branch makes no assignment at all:
// a missing else leaves the current binding, the same as unless_null.
struct ConditionalSlotBranch {
	CommandListExpression *condition;
	std::shared_ptr<ResourceCopyOperation> op;
};

// A chain of if/elif/else where every reachable branch targets the same slot,
// always a fixed one, folded by the optimiser into a single operation.
// It can then sit inside a ShaderResourceBindBatch/FetchBatch,
// instead of acting as a hard break.
//
// The conditions are evaluated at run time, and whichever branch matched runs.
// Its own dst/src are never used:
// the copy belongs to the branch, and the batch groups by BatchTarget().
class ConditionalSlotCopyOperation : public ResourceCopyOperation {
public:
	BatchDirection direction = BatchDirection::Bind;
	std::vector<ConditionalSlotBranch> branches;
	// The chain this was folded from, held for two reasons:
	// `branches` points into its CommandListExpressions,
	// and an operation left out of a batch goes back in as the chain itself:
	std::shared_ptr<CommandListCommand> source_if;

	void run(CommandListState*) override;
	void RunWithSource(CommandListState* state, ID3D11Resource* src_resource, ID3D11View* src_view) override;
	const ResourceCopyTarget& BatchTarget(BatchDirection direction) const override;

private:
	// The branch whose condition holds, or NULL when no branch is taken:
	ConditionalSlotBranch* MatchingBranch(CommandListState *state);

	// Branch matching and dispatch are portable (Core ConditionalSlotCopy.h);
	// the deferred-binding handoff stays here, injected per run:
	void SyncPortableBranches(CommandListState *state);
	xxmi::ConditionalSlotCopyOperation portable;
};

void merge_shader_resource_batches(CommandList *command_list);

// "<stage>-t[$a:$b] = ref PoolFoo[$c:$d]" / "= ref ResourceFoo" / "= null" and
struct SlotRangeBindings;

// "PoolFoo[$c:$d] = ref <stage>-t[$a:$b]" for t, u and cb slots. Bounds are
// evaluated per run and the whole range goes through one XXGet/Set call.
class SlotRangeCopyOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	~SlotRangeCopyOperation();

	void run(CommandListState*) override;
	bool optimise(xxmi::d3d11::D3D11Device *device) override;

private:
	// One cached view per slot for binds that need a view of the slot's
	// type created for the source resource:
	std::vector<ID3D11View*> cached_views;
	// Plain ref copies are done inline; anything else runs a regular
	// single slot operation per slot and only shares the bind call:
	std::vector<std::unique_ptr<ResourceCopyOperation>> slot_ops;

	bool UsesSlotOps() const;
	ResourceCopyOperation* SlotOp(unsigned index, unsigned slot);
	void RunBind(CommandListState *state, unsigned first, unsigned count, int pool_first);
	void RunFetch(CommandListState *state, unsigned first, unsigned count, int pool_first);
	// One slot of the range each, index into the bindings and slot on the
	// pipeline. The fetch pair borrows the slot's resource from the caller:
	void BindSlotOp(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source);
	void BindSlotRef(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source);
	void FetchSlotOp(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource);
	void FetchSlotRef(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource);
	ID3D11View* ViewForSlot(CommandListState *state, unsigned index, ID3D11Resource *resource, ID3D11View *src_view);
};

// "PoolFoo[$a:$b] = ref PoolBar[$c:$d]":
// the equivalent single element line for each element, with unless_null judged per element.
class PoolRangeCopyOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	bool optimise(xxmi::d3d11::D3D11Device *device) override;
	void run(CommandListState*) override;

private:
	// FORWARD and BACKWARD run the copy, NONE has nothing to copy,
	// INVALID is an error that was already logged:
	enum class Order { FORWARD, BACKWARD, NONE, INVALID };

	static void WarnWraps(void *context);
	Order CopyOrder(int src_first, int dst_first, unsigned count);
	void CopyElement(CommandListState *state, ResourceCopyOperation &element_op, int src_first, int dst_first, unsigned index);
};

class PoolCopyOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options;

	void CopyPoolToPool(CommandListState* state);

	void run(CommandListState*) override;

private:
	// The dispatch shape is portable (Core PoolCopyOperation.h); the pool
	// actions and the failed_root cycle logic stay in the backend and are
	// injected as callbacks:
	xxmi::PoolCopyOperation portable;
	CustomResourcePool* failed_root = nullptr;
};

class SnapshotInitialTexturesOperation : public D3D11ScriptCommand
{
public:
	void run(CommandListState* state) override;
};

class RestoreInitialTexturesOperation : public ResourceCopyOperation
{
public:
	RestoreInitialTexturesOperation();

	void run(CommandListState* state) override;

	bool IsBatchable() const override { return false; }
};

class SlotFilterOperation : public ResourceCopyOperation
{
public:
	static constexpr UINT SLOT_COUNT = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;

	void ReplaceBestMatchingTextures(CommandListState* state, const ResourceCopyInfo& source_info, const std::array<uint8_t, SLOT_COUNT>& distances, unsigned best_distance);

	void OverrideMatchingTextures(CommandListState* state);

	void run(CommandListState*) override;

	bool IsBatchable() const override { return false; }
};

class LayoutElementOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget dst;
	InputLayoutElementOverride override;

	LayoutElementOperation() {};
	~LayoutElementOperation() {};

	void run(CommandListState*) override;
};

class ResourceStagingOperation : public ResourceCopyOperation {
public:
	bool staging;

	ResourceStagingOperation();

	HRESULT map(CommandListState *state, D3D11_MAPPED_SUBRESOURCE *map);
	void unmap(CommandListState *state);
};

class CommandListToken {
public:
	wstring token;
	size_t token_pos;

	CommandListToken(size_t token_pos, wstring token=L"") :
		token_pos(token_pos), token(token)
	{}
	virtual ~CommandListToken() {}; // Because C++
};

// Expression nodes that are evaluatable - nodes start off as non-evaluatable
// tokens and are later transformed into evaluatable operators and operands
// that inherit from this class.
class CommandListEvaluatable {
public:
	virtual ~CommandListEvaluatable() {}; // Because C++

	virtual float evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device=nullptr) = 0;
	virtual bool static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device=nullptr, bool evaluate_variables=false) = 0;
	virtual bool optimise(xxmi::d3d11::D3D11Device *device, std::shared_ptr<CommandListEvaluatable> *replacement) = 0;
};

// Indicates that this node can be used as an operand, checked when
// transforming operators to bind adjacent operands. Includes groups of syntax
// that as a whole could be an operand, such as everything between parenthesis,
// and even (transformed) operators. Essentially, everything that is or will
// eventually become evaluatable
class CommandListOperandBase {
public:
};

// Indicates this node requires finalisation - replaces syntax parsing trees
// with evaluatable operands and operators
class CommandListFinalisable {
public:
	virtual std::shared_ptr<CommandListEvaluatable> finalise() = 0;
};

// Signifies that a node contains other syntax trees that can be walked over.
// Keeping things simple by just returning a vector of contained syntax trees
// that the caller can iterate over - note that this vector will not iterate
// over all the tokens in those syntax trees, just the trees themselves.
// Alternatives are implementing our own iterator, or the visitor pattern.
class CommandListWalkable {
public:
	typedef std::vector<std::shared_ptr<CommandListWalkable>> Walk;
	virtual Walk walk() = 0;
};

class CommandListSyntaxTree :
	public CommandListToken,
	public CommandListOperandBase,
	public CommandListFinalisable,
	public CommandListWalkable {
public:
	typedef std::vector<std::shared_ptr<CommandListToken>> Tokens;
	Tokens tokens;

	CommandListSyntaxTree(size_t token_pos) :
		CommandListToken(token_pos)
	{}
	std::shared_ptr<CommandListEvaluatable> finalise() override;
	Walk walk() override;
};

// Placeholder for operator tokens from the tokenisation stage. These will all
// be transformed into proper operators later in the expression parsing, and
// there should be none left in the final tree.
class CommandListOperatorToken : public CommandListToken {
public:
	CommandListOperatorToken(size_t token_pos, wstring token=L"") :
		CommandListToken(token_pos, token)
	{}
};

// Base class for operators. Subclass this and provide a static pattern and
// concrete evaluate function to implement an operator, then use the factory
// template below to transform matching operator tokens into these.
class CommandListOperator :
	public CommandListOperatorToken,
	public CommandListEvaluatable,
	public CommandListFinalisable,
	public CommandListOperandBase,
	public CommandListWalkable {
public:
	std::shared_ptr<CommandListToken> lhs_tree;
	std::shared_ptr<CommandListToken> rhs_tree;
	std::shared_ptr<CommandListEvaluatable> lhs;
	std::shared_ptr<CommandListEvaluatable> rhs;

	CommandListOperator(
			std::shared_ptr<CommandListToken> lhs,
			CommandListOperatorToken &t,
			std::shared_ptr<CommandListToken> rhs
		) : CommandListOperatorToken(t), lhs_tree(lhs), rhs_tree(rhs)
	{}

	std::shared_ptr<CommandListEvaluatable> finalise() override;
	float evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device=nullptr) override;
	bool static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device=nullptr, bool evaluate_variables=false) override;
	bool optimise(xxmi::d3d11::D3D11Device *device, std::shared_ptr<CommandListEvaluatable> *replacement) override;
	Walk walk() override;

	static const wchar_t* pattern() { return L"<IMPLEMENT ME>"; }
	virtual float evaluate(float lhs, float rhs) = 0;
};

// Abstract base factory class for defining operators. Statically instantiate
// the template below for each implemented operator.
class CommandListOperatorFactoryBase {
public:
	virtual const wchar_t* pattern() = 0;
	virtual std::shared_ptr<CommandListOperator> create(
			std::shared_ptr<CommandListToken> lhs,
			CommandListOperatorToken &t,
			std::shared_ptr<CommandListToken> rhs) = 0;
};

// Template factory class for defining operators. Statically instantiate this
// and pass it in a list to transform_operators to transform all matching
// operator tokens in the syntax tree into fully fledged operators
template <class T>
class CommandListOperatorFactory : public CommandListOperatorFactoryBase {
public:
	const wchar_t* pattern() override {
		return T::pattern();
	}

	std::shared_ptr<CommandListOperator> create(
			std::shared_ptr<CommandListToken> lhs,
			CommandListOperatorToken &t,
			std::shared_ptr<CommandListToken> rhs) override
	{
		return std::make_shared<T>(lhs, t, rhs);
	}
};

enum class ParamOverrideType {
	INVALID,
	VALUE,
	INI_PARAM,
	VARIABLE,
	RT_WIDTH,
	RT_HEIGHT,
	RES_WIDTH,
	RES_HEIGHT,
	WINDOW_WIDTH,
	WINDOW_HEIGHT,
	TEXTURE,	// Needs shader type and slot number specified in
	SHADER,		// [ShaderOverride]. [TextureOverride] sections can
			// specify filter_index=N to define the value passed in
			// here. Special values for no [TextureOverride]
			// section = 0.0, or [TextureOverride] with no
			// filter_index = 1.0
	VERTEX_COUNT,
	INDEX_COUNT,
	INSTANCE_COUNT,
	FIRST_VERTEX,
	FIRST_INDEX,
	FIRST_INSTANCE,
	THREAD_GROUP_COUNT_X,
	THREAD_GROUP_COUNT_Y,
	THREAD_GROUP_COUNT_Z,
	INDIRECT_OFFSET,
	DRAW_TYPE,
	CURSOR_VISIBLE,
	CURSOR_SCREEN_X, // Cursor in screen coordinates in pixels
	CURSOR_SCREEN_Y,
	CURSOR_WINDOW_X, // Cursor in window client area coordinates in pixels
	CURSOR_WINDOW_Y,
	CURSOR_X,        // Cursor position scaled so that client area is the range [0:1]
	CURSOR_Y,
	CURSOR_HOTSPOT_X,
	CURSOR_HOTSPOT_Y,
	TIME,
	SCISSOR_LEFT,   // May have an optional scissor rectangle index
	SCISSOR_TOP,    // specified, which is parsed in code, or not -
	SCISSOR_RIGHT,  // in which case it will match the keyword list
	SCISSOR_BOTTOM,
	HUNTING,
	FRAME_ANALYSIS,
	EFFECTIVE_DPI, // For calculating UI scaling factor on 4K+. Note not the same thing as raw DPI.
	SLI,
	STEREO_ACTIVE,
	STEREO_AVAILABLE,
	FRAME_NUMBER,
	DRAW_NUMBER,
	DISPATCH_NUMBER,
	FRAME_TIME,
	FPS,
	RESOURCE_FILTER,
};
static constexpr EnumName_t<const wchar_t *, ParamOverrideType> ParamOverrideTypeNames[] = {
	{L"rt_width", ParamOverrideType::RT_WIDTH},
	{L"rt_height", ParamOverrideType::RT_HEIGHT},
	{L"res_width", ParamOverrideType::RES_WIDTH},
	{L"res_height", ParamOverrideType::RES_HEIGHT},
	{L"window_width", ParamOverrideType::WINDOW_WIDTH},
	{L"window_height", ParamOverrideType::WINDOW_HEIGHT},
	{L"vertex_count", ParamOverrideType::VERTEX_COUNT},
	{L"index_count", ParamOverrideType::INDEX_COUNT},
	{L"instance_count", ParamOverrideType::INSTANCE_COUNT},
	{L"first_vertex", ParamOverrideType::FIRST_VERTEX},
	{L"first_index", ParamOverrideType::FIRST_INDEX},
	{L"first_instance", ParamOverrideType::FIRST_INSTANCE},
	{L"thread_group_count_x", ParamOverrideType::THREAD_GROUP_COUNT_X},
	{L"thread_group_count_y", ParamOverrideType::THREAD_GROUP_COUNT_Y},
	{L"thread_group_count_z", ParamOverrideType::THREAD_GROUP_COUNT_Z},
	{L"indirect_offset", ParamOverrideType::INDIRECT_OFFSET},
	{L"draw_type", ParamOverrideType::DRAW_TYPE},
	{L"cursor_showing", ParamOverrideType::CURSOR_VISIBLE},
	{L"cursor_screen_x", ParamOverrideType::CURSOR_SCREEN_X},
	{L"cursor_screen_y", ParamOverrideType::CURSOR_SCREEN_Y},
	{L"cursor_window_x", ParamOverrideType::CURSOR_WINDOW_X},
	{L"cursor_window_y", ParamOverrideType::CURSOR_WINDOW_Y},
	{L"cursor_x", ParamOverrideType::CURSOR_X},
	{L"cursor_y", ParamOverrideType::CURSOR_Y},
	{L"cursor_hotspot_x", ParamOverrideType::CURSOR_HOTSPOT_X},
	{L"cursor_hotspot_y", ParamOverrideType::CURSOR_HOTSPOT_Y},
	{L"time", ParamOverrideType::TIME},
	{L"scissor_left", ParamOverrideType::SCISSOR_LEFT},
	{L"scissor_top", ParamOverrideType::SCISSOR_TOP},
	{L"scissor_right", ParamOverrideType::SCISSOR_RIGHT},
	{L"scissor_bottom", ParamOverrideType::SCISSOR_BOTTOM},
	{L"hunting", ParamOverrideType::HUNTING},
	{L"frame_analysis", ParamOverrideType::FRAME_ANALYSIS},
	{L"effective_dpi", ParamOverrideType::EFFECTIVE_DPI},
	{L"sli", ParamOverrideType::SLI},
	{L"stereo_active", ParamOverrideType::STEREO_ACTIVE},
	{L"stereo_available", ParamOverrideType::STEREO_AVAILABLE},
	{L"frame_number", ParamOverrideType::FRAME_NUMBER},
	{L"draw_number", ParamOverrideType::DRAW_NUMBER},
	{L"dispatch_number", ParamOverrideType::DISPATCH_NUMBER},
	{L"frame_time", ParamOverrideType::FRAME_TIME},
	{L"fps", ParamOverrideType::FPS},
	{L"resource_filter", ParamOverrideType::RESOURCE_FILTER},
	{nullptr, ParamOverrideType::INVALID} // End of list marker
};
class CommandListOperand :
	public CommandListToken,
	public CommandListOperandBase,
	public CommandListEvaluatable {
	float process_texture_filter(CommandListState*);
	float process_shader_filter(CommandListState*);
	float process_resource_filter(CommandListState*);
public:
	// TODO: Break up into separate classes for each operand type
	ParamOverrideType type;
	float val;

	// For INI_PARAM type (Core IniParamRef slot model):
	xxmi::core::IniParamRef param;

	// For VARIABLE type:
	float *var_ftarget;

	// For texture filters:
	ResourceCopyTarget texture_filter_target;
	ShaderTarget shader_target;
	ResourceFilterTarget filter_target;

	// For scissor rectangle:
	unsigned scissor;

	CommandListOperand(size_t pos, wstring token=L"") :
		CommandListToken(pos, token),
		type(ParamOverrideType::INVALID),
		val(FLT_MAX),
		param(0, xxmi::core::IniParamComponent::Type::X),
		var_ftarget(nullptr),
		scissor(0)
	{}

	bool parse_float(std::wstring_view operand, const wstring* ini_namespace, CommandListScope* scope, size_t& out_length);
	bool parse_ini_param(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_variable(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_slot(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_target(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_shader(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_resource_filter(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_scissor(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);
	bool parse_ini_keywords(const wstring* operand, const wstring* ini_namespace, CommandListScope* scope);

	float evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device=nullptr) override;
	bool static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device=nullptr, bool evaluate_variables=false) override;
	bool optimise(xxmi::d3d11::D3D11Device *device, std::shared_ptr<CommandListEvaluatable> *replacement) override;
};

// Holds the resolves made during one command list run,
// so that every property read and every texture filter comparison of one resource shares a single resolve of it.
// Anything that binds clears them all: see SetResource().
class ResolvedResourceScope {
public:
	explicit ResolvedResourceScope(CommandListState *state);
	~ResolvedResourceScope();
	ResolvedResourceScope(const ResolvedResourceScope &) = delete;
	ResolvedResourceScope &operator=(const ResolvedResourceScope &) = delete;

private:
	// A run reads a handful of distinct things: vb0, vb2, so0, a couple of slots, a custom resource or two.
	// Past that, a resolve happens as it did before rather than evicting anything.
	ResolvedResource resolved[8];
	CommandListState *owner;
};

class CommandListExpression : public xxmi::Expression {
public:
	std::shared_ptr<CommandListEvaluatable> evaluatable;

	bool parse(const wstring *expression, const wstring *ini_namespace, CommandListScope *scope);
	float evaluate(xxmi::ExecutionContext &context) override;
	float evaluate(CommandListState *state, xxmi::d3d11::D3D11Device *device=nullptr);
	bool static_evaluate(float *ret, xxmi::d3d11::D3D11Device *device=nullptr, bool evaluate_variables=false);
	bool optimise(xxmi::d3d11::D3D11Device *device);
};

class AssignmentCommand : public D3D11ScriptCommand {
public:
	CommandListExpression expression;

	bool optimise(xxmi::d3d11::D3D11Device *device) override;
};

class ParamOverride : public AssignmentCommand {
public:
	// Delegates to the portable Core command; the param slot resolves to
	// &G->config.iniParams[idx][component] through the flat IniParamRef slot:
	xxmi::core::IniParamRef param;

	ParamOverride() :
		param(-1, xxmi::core::IniParamComponent::Type::INVALID)
	{}

	void run(CommandListState*) override;

private:
	xxmi::ParamOverride portable;
};

class VariableAssignment : public AssignmentCommand {
public:
	CommandListVariable *var;

	VariableAssignment() :
		var(nullptr)
	{}

	void run(CommandListState*) override;

private:
	xxmi::VariableAssignment portable;
};

class PoolVariableOperation : public AssignmentCommand {
public:
	ResourceCopyTarget dst;

	bool optimise(xxmi::d3d11::D3D11Device* device) override;
	void run(CommandListState*) override;

private:
	// The variable-write shape is portable (Core PoolVariableOperation.h);
	// per-run pool resolution is injected as the get_variable callback:
	xxmi::PoolVariableOperation portable;
};

class IfCommand : public D3D11ScriptCommand, public xxmi::ConditionalBranches {
public:
	CommandListExpression expression;
	wstring section;

	bool static_evaluated = false;
	bool is_static = false;
	float static_val = 0.0f;

	IfCommand(const wchar_t *section, bool else_if = false);

	void run(CommandListState*) override;
	bool optimise(xxmi::d3d11::D3D11Device *device) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;

private:
	// The run logic is portable (Core IfCommand.h); the branch lists stay
	// owned by this class and its registries and are mirrored into the
	// portable command at run time:
	xxmi::IfCommand portable;
};

class CommandPlaceholder : public D3D11ScriptCommand {
public:
	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};
class ElsePlaceholder : public CommandPlaceholder, public xxmi::ElseMarker {
};

class CheckTextureOverrideCommand : public D3D11ScriptCommand {
public:
	// For processing command lists in TextureOverride sections:
	ResourceCopyTarget target;
	bool run_pre_and_post_together;

	CheckTextureOverrideCommand() :
		run_pre_and_post_together(false)
	{}

	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

enum class DrawCommandType {
	INVALID,
	DRAW,
	DRAW_AUTO,
	DRAW_INDEXED,
	DRAW_INDEXED_INSTANCED,
	DRAW_INDEXED_INSTANCED_INDIRECT,
	DRAW_INSTANCED,
	DRAW_INSTANCED_INDIRECT,
	DISPATCH,
	DISPATCH_INDIRECT,

	// 3DMigoto special draw commands:
	FROM_CALLER,
	AUTO_VERTEX_COUNT,
	AUTO_INDEX_COUNT,
	AUTO_INDEX_INSTANCE_COUNT,
};

class DrawCommand : public D3D11ScriptCommand {
public:
	wstring ini_section;
	DrawCommandType type;

	CommandListExpression args[5];
	ResourceCopyTarget indirect_buffer;

	DrawCommand() :
		type(DrawCommandType::INVALID)
	{}

	void do_indirect_draw_call(CommandListState *state, const char *name,
		void (__stdcall ID3D11DeviceContext::*IndirectDrawCall)(THIS_
		ID3D11Buffer *pBufferForArgs,
		UINT AlignedByteOffsetForArgs));
	inline void eval_args(int nargs, INT result[5], CommandListState *state);
	void run(CommandListState*) override;
};

class StoreCommand : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	CommandListVariable* var = nullptr;
	ResourceCopyTarget pool_var;
	unique_ptr<CommandListExpression> offset_expression;

	wstring ini_section;

	void run(CommandListState*) override;

	bool CalculateCopyRegion(
		const D3D11_BUFFER_DESC& desc,
		const UINT value_size,
		UINT64 value_byte_offset,
		UINT64* copy_offset,
		UINT64* copy_size,
		UINT* value_offset);
	bool ReadValueFromGPU(
		xxmi::d3d11::D3D11Context* context,
		ID3D11DeviceContext* orig_context,
		ID3D11Resource* src_resource,
		UINT64 copy_offset,
		UINT64 copy_size,
		UINT value_offset,
		float& value);
	bool TryReadValueFromCache(ID3D11Resource* resource, UINT64 byte_offset, float& value);
	void SetOutputValue(CommandListState* state, float value);
};

class ClearViewCommand : public D3D11ScriptCommand {
public:
	ResourceCopyTarget target;

	FLOAT dsv_depth;
	UINT8 dsv_stencil;

	// If neither "depth" or "stencil" are specified, both will be used:
	bool clear_depth;
	bool clear_stencil;

	// fval is used for RTV colours and UAVs when clearing them with
	// floating point values. uval is used for UAVs if nothing looked like
	// a float.
	FLOAT fval[4];
	UINT uval[4];
	bool clear_uav_uint;

	ClearViewCommand();

	ID3D11View* create_best_view(ID3D11Resource *resource, CommandListState *state, ResourceCopyInfo info);
	void clear_unknown_view(ID3D11View*, CommandListState *state);

	void run(CommandListState*) override;
};

class ResetPerFrameLimitsCommand : public D3D11ScriptCommand {
public:
	CustomShader *shader;
	CustomResource *resource;

	ResetPerFrameLimitsCommand() :
		shader(nullptr),
		resource(nullptr)
	{}

	void run(CommandListState*) override;

private:
	// Delegates to the portable Core command with the counter pointers injected:
	xxmi::ResetPerFrameLimitsCommand portable;
};

class FrameAnalysisChangeOptionsCommand : public D3D11ScriptCommand {
public:
	FrameAnalysisOptions analyse_options;

	FrameAnalysisChangeOptionsCommand(wstring *val);

	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

class FrameAnalysisDumpCommand : public D3D11ScriptCommand {
public:
	ResourceCopyTarget target;
	wstring target_name;
	FrameAnalysisOptions analyse_options;

	void run(CommandListState*) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

class Draw3DMigotoOverlayCommand : public D3D11ScriptCommand {
public:
	wstring ini_section;

	Draw3DMigotoOverlayCommand(const wchar_t *section) :
		ini_section(section)
	{}

	void run(CommandListState*) override;
};

class CopyCommandListCommand : public D3D11ScriptCommand
{
public:
	// Delegates to the portable Core command, which holds the sections.
	xxmi::CopyCommandListCommand portable;

	virtual void run(CommandListState* state) override;
};

bool ParseRunExplicitCommandList(const wchar_t *section,
		const wchar_t *key, wstring *val,
		CommandList *explicit_command_list,
		CommandList *pre_command_list,
		CommandList *post_command_list,
		const wstring *ini_namespace);

bool ParseCommandListGeneralCommands(const wchar_t *section,
		const wchar_t *key, wstring *val,
		CommandList *explicit_command_list,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wstring *ini_namespace);
bool ParseCommandListIniParamOverride(const wchar_t *section,
		const wchar_t *key, wstring *val, CommandList *command_list,
		const wstring *ini_namespace);
bool ParseCommandListVariableAssignment(const wchar_t *section,
		const wchar_t *key, wstring *val, const wstring *raw_line,
		CommandList *command_list, CommandList *pre_command_list, CommandList *post_command_list,
		const wstring *ini_namespace);
bool ParseCommandListResourceCopyTargetDirective(const wchar_t *section,
		const wchar_t *key, wstring *val, CommandList *command_list,
		const wstring *ini_namespace);
bool ParseCommandListResourceFilterTargetDirective(const wchar_t* section,
		const wchar_t* key, wstring* val, CommandList* command_list,
		const wstring* ini_namespace);
bool ParseCommandListFlowControl(const wchar_t *section, const wstring *line,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wstring *ini_namespace);
std::shared_ptr<RunLinkedCommandList>
		LinkCommandLists(CommandList *dst, CommandList *link, const wstring *ini_line);
void optimise_command_lists(xxmi::d3d11::D3D11Device *device);

enum class SeparatorMode
{
	Comma,
	Space,
};

class CommandArgumentReader
{
public:
	enum class PeekMode
	{
		// Stops at whitespace or commas. Used for individual tokens such as identifiers, variables, enums and numeric values.
		Token,
		// Stops only at commas, allowing embedded whitespace. Used for parsing expressions that may contain spaces.
		Argument,
	};

	CommandArgumentReader(const wchar_t* command, const wstring& input, const wchar_t* section, const wstring* ini_namespace, CommandListScope* scope) :
		m_command(command),
		m_input(input),
		m_pos(0),
		m_section(section),
		m_ini_namespace(ini_namespace),
		m_scope(scope)
	{
		LogDebugW(L"Parsing `%ls` arguments: \"%ls\"\n", m_command, m_input.c_str());
	}

	bool PeekToken(wstring* token, PeekMode mode = PeekMode::Token);
	bool ConsumeToken();
	bool GetToken(wstring* token, PeekMode mode = PeekMode::Token);

	template<typename T>
	bool GetEnum(const EnumName_t<const wchar_t*, T>* names, T invalid, T* out);
	bool GetVariable(CommandListVariable*& out, bool is_source, PeekMode mode = PeekMode::Token);
	bool GetTarget(ResourceCopyTarget* out, bool is_source, PeekMode mode = PeekMode::Token, bool validate = true, bool allow_range = false);
	bool GetFilter(ResourceFilterTarget* out, bool is_source, PeekMode mode = PeekMode::Token, bool validate = true);
	bool GetFloat(float* out);
	bool GetHash(uint64_t* out);
	bool GetExpression(unique_ptr<CommandListExpression>* out);

	bool ConsumeSeparator(SeparatorMode separator_mode);
	bool Finished();

	const wstring& Error() const { return m_error; }
	size_t ErrorPosition() const { return m_error_pos; }
	bool Fail() const;

private:
	const wchar_t* m_section;
	const wstring* m_ini_namespace;
	CommandListScope* m_scope;
	const wchar_t* m_command;

	const wstring& m_input;
	size_t m_pos;

	wstring m_peek_token;
	size_t m_peek_start_pos = 0;
	size_t m_peek_end_pos = 0;
	bool m_has_peek_token = false;
	PeekMode m_peek_mode = PeekMode::Token;

	wstring m_error;
	size_t m_error_pos = 0;

	void SetError(const wstring& error, size_t pos);
	void SkipWhitespace();

	// token_end_pos points to the first character after the token, before any separators or whitespace.
	bool GetTokenInternal(size_t pos, wstring* token, size_t* token_trimmed_end_pos = nullptr, PeekMode mode = PeekMode::Token);
};
