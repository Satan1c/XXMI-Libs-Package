#pragma once

#include "Graphics/DirectX11/D3D11Objects.h"
#include <atomic>
#include <memory>
#include <array>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <forward_list>
#include <d3d11_1.h>
#include <DirectXMath.h>
#include "Graphics/DirectX11/util.h"
#include <WICTextureLoader.h>
#include <DDSTextureLoader.h>
#include "Graphics/DirectX11/DrawCallInfo.h"
#include "Graphics/DirectX11/Resources/ResourceHash.h"
#include "Graphics/DirectX11/Resources/D3D11InputLayout.h"
#include "Graphics/DirectX11/D3D11ScriptBackend.h"
#include "Graphics/DirectX11/Commands/PendingBinds.h"
#include "Script/Commands/ArgumentReader.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Core/PoolIndex.h"
#include "Core/Values.h"
#include "Core/State/CoreState.h"
#include "Core/Threading/Threading.h"
#include "Core/Commands/ScriptCommands.h"
#include "Core/Commands/ResourceCommands.h"
#include "Core/FilterMatch.h"
#include "Core/FilterPoolEntries.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Commands/TargetSpecs.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Commands/CommandSpecs.h"
#include "Script/Ini/ResourceDesc.h"
#include "Script/Ini/SectionParse.h"

// Forward declarations instead of #includes to resolve circular includes (we
// include D3D11*.h, which includes Globals.h, which includes us):
enum class FrameAnalysisOptions;
class ResourceFilterTarget;

extern std::vector<CommandList*> registered_command_lists;
extern std::unordered_set<CommandList*> command_lists_profiling;
extern std::unordered_set<CommandListCommand*> command_lists_cmd_profiling;
void clear_command_list_profiling();

class D3D11ScriptCommand : public CommandListCommand {
public:
	// Builds anything derived from the parsed fields once, after the parser set ini_line,
	// so run() never has to touch shared state:
	virtual void finalise() {}
	virtual bool optimise(xxmi::d3d11::D3D11Device *device) { return false; }
	virtual bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) { return false; }
protected:
	// Only true for a command that neither depends on nor changes the real bindings,
	// except through the points that flush for themselves,
	// such as ResourceCopyTarget::GetResource() and SetResource().
	// Anything else has them flushed before it runs, by EnterD3D11Command().
	// Set by the constructor, or by finalise() when it depends on the parsed fields.
	bool keeps_binds = false;
};

// Forward declaration to avoid circular reference since Override.h includes
// D3D11Device.h includes D3D11Context.h includes CommandList.h
namespace xxmi { class PresetOverride; }

class PresetCommand : public D3D11ScriptCommand {
public:
	xxmi::PresetOverride *preset;
	bool exclude;

	PresetCommand() :
		preset(nullptr),
		exclude(false)
	{
		// Only triggers an override that is applied later, on present:
		keeps_binds = true;
	}

	void run(xxmi::ExecutionContext &context) override;
};

// One explicit command list section, as stored in explicitCommandListSections.
// The shape moved to Core
// (ScriptCommands.h) so the portable command can hold a pointer to it;
// CommandList is xxmi::ScriptProgram,
// so the two are the same type and there is exactly one definition.
using ExplicitCommandListSection = xxmi::ExplicitCommandListSection;

typedef std::unordered_map<std::wstring, ExplicitCommandListSection> ExplicitCommandListSections;
extern ExplicitCommandListSections explicitCommandListSections;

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
	INVALID                            = static_cast<signed>(0xffffffff),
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

class CustomShader : public xxmi::BackendObject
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

	// Whether its command lists may bind a compute shader slot, settled when they are optimised.
	bool writes_compute_slots;

	bool substantiated;
	bool warned_state_not_created;

	int max_executions_per_frame;
	unsigned frame_no;
	int executions_this_frame;

	CustomShader();
	~CustomShader();

	bool compile(char type, wchar_t *filename, const wstring *wname, const wstring *mod_namespace);
	void substantiate(ID3D11Device *mOrigDevice);
	void check_state_created(HRESULT hr, const wchar_t *state_name);

	void merge_blend_states(ID3D11BlendState *state, const FLOAT blend_factor[4], UINT sample_mask, ID3D11Device *mOrigDevice);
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

	void run(xxmi::ExecutionContext &context) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};


using xxmi::CustomResourceType;
using xxmi::CustomResourceTypeNames;
using xxmi::CustomColorSpace;
using xxmi::CustomColorSpaceNames;
using xxmi::CustomResourceBindFlags;
using xxmi::CustomResourceBindFlagNames;
using xxmi::CustomResourceDesc;

// The Core enum cannot name the D3D11 flags, so pin its bit values here.
static_assert(static_cast<int>(DataCacheBindFlags::VERTEX_BUFFER) == D3D11_BIND_VERTEX_BUFFER);
static_assert(static_cast<int>(DataCacheBindFlags::INDEX_BUFFER) == D3D11_BIND_INDEX_BUFFER);
static_assert(static_cast<int>(DataCacheBindFlags::CONSTANT_BUFFER) == D3D11_BIND_CONSTANT_BUFFER);
static_assert(static_cast<int>(DataCacheBindFlags::SHADER_RESOURCE) == D3D11_BIND_SHADER_RESOURCE);
static_assert(static_cast<int>(DataCacheBindFlags::UNORDERED_ACCESS) == D3D11_BIND_UNORDERED_ACCESS);

// The portable Script enums cannot name the D3D11 and DirectXTK values either.
static_assert(static_cast<int>(CustomResourceBindFlags::VERTEX_BUFFER) == D3D11_BIND_VERTEX_BUFFER);
static_assert(static_cast<int>(CustomResourceBindFlags::INDEX_BUFFER) == D3D11_BIND_INDEX_BUFFER);
static_assert(static_cast<int>(CustomResourceBindFlags::CONSTANT_BUFFER) == D3D11_BIND_CONSTANT_BUFFER);
static_assert(static_cast<int>(CustomResourceBindFlags::SHADER_RESOURCE) == D3D11_BIND_SHADER_RESOURCE);
static_assert(static_cast<int>(CustomResourceBindFlags::STREAM_OUTPUT) == D3D11_BIND_STREAM_OUTPUT);
static_assert(static_cast<int>(CustomResourceBindFlags::RENDER_TARGET) == D3D11_BIND_RENDER_TARGET);
static_assert(static_cast<int>(CustomResourceBindFlags::DEPTH_STENCIL) == D3D11_BIND_DEPTH_STENCIL);
static_assert(static_cast<int>(CustomResourceBindFlags::UNORDERED_ACCESS) == D3D11_BIND_UNORDERED_ACCESS);
static_assert(static_cast<int>(CustomResourceBindFlags::DECODER) == D3D11_BIND_DECODER);
static_assert(static_cast<int>(CustomResourceBindFlags::VIDEO_ENCODER) == D3D11_BIND_VIDEO_ENCODER);
static_assert(static_cast<int>(CustomColorSpace::DEFAULT) == DirectX::WIC_LOADER_FLAGS::WIC_LOADER_DEFAULT);
static_assert(static_cast<int>(CustomColorSpace::SRGB) == DirectX::WIC_LOADER_FLAGS::WIC_LOADER_FORCE_SRGB);
static_assert(static_cast<int>(CustomColorSpace::LINEAR) == DirectX::WIC_LOADER_FLAGS::WIC_LOADER_IGNORE_SRGB);

class ResourceFilter : public xxmi::BackendObject, public xxmi::FilterDesc
{
public:
	ResourceFilter* ResolveFilter();
	bool SetSource(ResourceFilter* source);
	void CopyMetadataFrom(const ResourceFilter& src);

	// What an evaluation reads: a copy from another filter swaps the whole set, so the snapshot stays valid.
	std::shared_ptr<const xxmi::core::FilterRules> RulesSnapshot() const { return published_rules.Get(rules); }

private:
	ResourceFilter* source_filter = nullptr;
	xxmi::core::PublishedFilterRules published_rules;
};

// Bumped whenever the rules of any filter may have changed,
// so that a pool keyed by filters rebuilds its hash index.
uint64_t FilterRulesRevision();
void BumpFilterRulesRevision();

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

// What a background read of a custom resource's file produced.
struct LoadedResourceFile {
	HRESULT hr = E_FAIL;
	bool open_failed = false;
	std::vector<uint8_t> data;
};
using CustomResourceFileReads = xxmi::core::PendingGroup<LoadedResourceFile>;

// The reads of the files of one mod's buffers, or of its textures, that become ready together.
// The jobs capture the group, so they outlive a reload that drops the resources.
struct CustomResourceFileGroup {
	explicit CustomResourceFileGroup(std::vector<wstring> names) : filenames(std::move(names)), reads(filenames.size()) {}

	std::vector<wstring> filenames;
	CustomResourceFileReads reads;
};

class CustomResource : public xxmi::BackendResource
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

	// Applied to a UAV slot whenever this resource is bound there;
	// D3D11 only reads it for a view created with an append or counter flag:
	UINT uav_counter;

	UINT source_stride;

	unsigned frame_no;
	int copies_this_frame;

	CustomResourcePool* pool;
	int pool_index;

	CustomResourceDesc ini_desc;
	bool substantiated;

	// The background reads (async_resource_load) this resource's file belongs to, and its place in them.
	// Dropping the group orphans its jobs, which then complete into nobody.
	// file_requested is set once this resource has joined the reads, whoever posted them.
	std::shared_ptr<CustomResourceFileGroup> file_group;
	size_t file_group_index = 0;
	bool file_requested = false;

	CustomResource();
	~CustomResource();

	bool IsBuffer() const;
	DXGI_FORMAT OverrideFormat() const { return static_cast<DXGI_FORMAT>(ini_desc.override_format); }
	// A failed read ends it too, so a missing file is not pending:
	bool IsFileLoadPending() const { return file_requested; }
	bool AddFlags(D3D11_BIND_FLAG extra_bind_flags, D3D11_RESOURCE_MISC_FLAG extra_misc_flags, bool recursive = true);
	xxmi::ResourceUsageFlags UsageFlags() const override;
	const std::wstring &Name() const override { return name; }
	bool AddUsageFlags(const xxmi::ResourceUsageFlags &extra) override;
	void InitializeHandleInfo(void* data, size_t data_size);
	void SetHandleInfo(ID3D11Resource* source, size_t offset, size_t data_size, size_t resolved_offset);
	ResourceHandleInfo* GetHandleInfo() const;
	void Substantiate(ID3D11Device *mOrigDevice, D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags);
	bool AdvanceFileLoad(ID3D11Device *mOrigDevice1, D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags);
	void OverrideBufferDesc(D3D11_BUFFER_DESC *desc) const;
	void OverrideTexDesc(D3D11_TEXTURE1D_DESC *desc) const;
	void OverrideTexDesc(D3D11_TEXTURE2D_DESC *desc) const;
	void OverrideTexDesc(D3D11_TEXTURE3D_DESC *desc) const;
	void OverrideOutOfBandInfo(DXGI_FORMAT *format, UINT *stride) const;
	void ResetRuntimeState();
	void CopyMetadataFrom(const CustomResource& src);
	void expire(ID3D11Device *mOrigDevice1, ID3D11DeviceContext *mOrigContext1);

private:
	bool HasPNGsRGBChunk(std::span<const uint8_t> data);
	DirectX::WIC_LOADER_FLAGS GetWICFlags(std::span<const uint8_t> data);
	DirectX::DDS_LOADER_FLAGS GetDDSFlags() const;
	void LoadFromFile(ID3D11Device *mOrigDevice, std::vector<uint8_t> *preread = nullptr);
	void StartFileRead();
	void FinishFileRead(ID3D11Device *mOrigDevice);
	void CreateBufferFromData(ID3D11Device *mOrigDevice, const std::vector<uint8_t> &data);
	void SubstantiateLoadedBuffer(ID3D11Device *mOrigDevice, const void *buf, DWORD size);
	void LoadBufferFromFile(ID3D11Device *mOrigDevice);
	void SubstantiateIniBuffer(ID3D11Device *mOrigDevice);
	void SubstantiateBuffer(ID3D11Device *mOrigDevice, const void *buf, DWORD size);
	void SubstantiateTexture1D(ID3D11Device *mOrigDevice);
	void SubstantiateTexture2D(ID3D11Device *mOrigDevice);
	void SubstantiateTexture3D(ID3D11Device *mOrigDevice);
};

// Makes the resources' file reads land together; the group holds filenames, not resources.
void group_custom_resource_reads(const std::vector<CustomResource*> &members);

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

	// Keyed by filters, not by index; the index math does not apply.
	FILTER           = 0b00010000,
};
SENSIBLE_ENUM(PoolIndexType);

static constexpr EnumName_t<const wchar_t*, PoolIndexType> PoolIndexTypeNames[] = {
	{L"ring",    PoolIndexType::RING},
	{L"fifo",    PoolIndexType::FIFO},
	{L"static",  PoolIndexType::STATIC},
	{L"spatial", PoolIndexType::SPATIAL},
	{L"filter",  PoolIndexType::FILTER},
	{nullptr, PoolIndexType::INVALID} // End of list marker
};

struct PoolElement
{
	enum class Type
	{
		None,
		Resource,
		Variable,
		Sound,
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
	xxmi::BackendObject* sound = nullptr;    // Lifetime managed by the sound engine.
	bool template_data_dropped = false;      // Set by `PoolFoo[*] = null`, for a resource that is created after it.
};

class CustomResourcePool : public xxmi::BackendObject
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

	// Filter index type: resources (CustomResource), variables and sounds, picked by the filter (ResourceFilter) that matches a resource.
	// Storing a resource loads nothing; its file is loaded when the resource a match returns is bound.
	xxmi::core::FilterPoolEntries filter_entries;

	void Initialize(size_t pool_size);
	bool PropagateFlags(D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags);

	size_t RingIndex(float id) const;
	CustomResource* GetResource(float id, bool template_lookup, bool use_ring_index, bool is_assignment);
	CommandListVariable* GetVariable(float id, bool template_lookup, bool use_ring_index, bool is_assignment);
	bool SnapshotVariableValues(std::vector<float>& values);

	// Null when the element does not exist or holds no sound.
	xxmi::BackendObject* GetSound(float id, bool use_ring_index);
	xxmi::BackendObject* SoundAt(int pool_index) const;
	void SetSound(float id, bool use_ring_index, xxmi::BackendObject* sound);

	// Elements of a static pool are looked up once, while parsing, which is no update of the element.
	// Each run then reports its access through RecordStaticAccess:
	CustomResource* GetStaticResource(float id, bool is_assignment);
	CommandListVariable* GetStaticVariable(float id, bool is_assignment);
	void RecordStaticAccess(size_t pool_index, bool is_assignment, PoolElement::Type accessed_type);

	size_t GetPoolSize();
	bool MayHavePendingFile(int first, unsigned count);
	unsigned GetLastUpdateFrame(float id, bool use_ring_index);

	bool SetSourcePool(CustomResourcePool* source);
	CustomResourcePool* ResolvePool();
	void CopyMetadataFrom(const CustomResourcePool& other);

	void ResetElements(PoolElement::ResetType reset_type = PoolElement::ResetType::All);
	void ResetPool(bool reset_elements = true);

private:
	// An element found by id, copied out of the tables; the index is SIZE_MAX when the id has no element.
	struct ElementLookup
	{
		size_t pool_index = SIZE_MAX;
		PoolElement element;
		bool lazy = false;
	};

	ElementLookup LookupElement(float id, bool use_ring_index, bool is_assignment, PoolElement::Type assigned_type);
	ElementLookup LookupStaticElement(float id, bool is_assignment, PoolElement::Type assigned_type);
	ElementLookup CopyElement(xxmi::core::PoolSlots<PoolElement>::Tables& tables, size_t pool_index,
			bool is_assignment, PoolElement::Type assigned_type);
	PoolElement ElementAt(size_t pool_index) const;
	size_t TableSize() const;

	void MirrorSettings(xxmi::core::PoolSlots<PoolElement>::Tables& tables);
	void InitializeElements(size_t pool_size);

	CustomResource* InitializeResourceOnce(size_t pool_index);
	CommandListVariable* InitializeVariableOnce(size_t pool_index);
	CustomResource* InitializeResource(size_t pool_index);
	CommandListVariable* InitializeVariable(size_t pool_index);

	CustomResource* ResolveResource(const ElementLookup& found);
	CommandListVariable* ResolveVariable(const ElementLookup& found);

	void AssignElementType(PoolElement& element, PoolElement::Type assigned_type);
	void SwitchElementType(PoolElement& element, PoolElement::Type new_type);

	void ResetResource(CustomResource* custom_resource);
	void DropResourceData(CustomResource* custom_resource);
	void DropElementResource(PoolElement& element);
	void ResetVariable(CommandListVariable* variable) const;
	void ResetElement(PoolElement& element, PoolElement::ResetType reset_type = PoolElement::ResetType::All);

	std::atomic<CustomResourcePool*> source_pool = nullptr;

	// The config fields of its PoolIndex are mirrored from this pool's public fields in Initialize.
	// Command lists on several threads use it, so every access goes through its lock.
	mutable xxmi::core::PoolSlots<PoolElement> slots;
};

typedef std::unordered_map<std::wstring, CustomResourcePool> CustomResourcePools;
extern CustomResourcePools customResourcePools;

// Looks the name up in the ini namespace first, then globally:
CustomResourcePool* FindCustomResourcePool(const wstring& name, const wstring* ini_namespace);

// Bind flags of a custom resource referenced into another custom resource or
// pool depend on where that destination is referenced in turn, which may be
// parsed later (section parse order is arbitrary). Edges are collected while
// parsing and resolved to a fixed point once every command list is parsed.
void ClearDeferredBindFlags();
void PropagateDeferredBindFlags();
void DeferBindFlagsPropagation(CustomResource* src, CustomResource* dst);

// Forward declaration since TextureOverride also contains a command list
struct TextureOverride;

using xxmi::ResourceCopyTargetType;
using xxmi::ResourceCopyTargetTypeNames;
using xxmi::ResourceCopyTargetEvaluationMode;
using xxmi::ResourceCopyTargetEvaluationModeNames;
using xxmi::ResourceTargetSpec;
using xxmi::ResourceCopyOptions;
using xxmi::ResourceCopyOptionNames;
using xxmi::ResourceFilterTargetType;
using xxmi::ResourceFilterTypeNames;
using xxmi::ResourceFilterTargetEvaluationMode;
using xxmi::ResourceFilterTargetEvaluationModeNames;

using xxmi::CommandListExpression;

struct MemberArg
{
	using Type = xxmi::MemberArgType;

	Type type = Type::None;

	unique_ptr<CommandListExpression> expression;

	std::wstring constant_string;
	uint64_t constant_hash;
	std::unique_ptr<ResourceCopyTarget> resource;
	std::unique_ptr<ResourceFilterTarget> filter;
	std::unique_ptr<xxmi::ParsedSlotMatch> match;

	float GetValue(CommandListState* state) const;
	const std::wstring& GetString() const;
};

using xxmi::IniParserResult;


class SyntaxTarget
{
public:
	static constexpr size_t MAX_MEMBER_ARGS_COUNT = xxmi::kMaxMemberArgs;
	std::array<MemberArg, MAX_MEMBER_ARGS_COUNT> member_args{};

protected:
	template<typename Mode>
	using MemberInfo = xxmi::MemberInfo<Mode>;

	// Takes over the arguments the portable parser produced, wrapping them in the D3D11 types.
	void AdoptMemberArgs(xxmi::ParsedMemberArgs &&parsed);
	// The inverse: hands the arguments back to the portable side, leaving this target without them.
	xxmi::ParsedMemberArgs ReleaseMemberArgs();
};


using xxmi::ShaderTargetEvaluationMode;


class ShaderTarget : public SyntaxTarget
{
public:
	ShaderTargetEvaluationMode evaluation_mode = ShaderTargetEvaluationMode::SHADER;
	wchar_t shader_type = L'\0';

	bool ParseTarget(const wchar_t* target, bool is_source, const wstring* ini_namespace, CommandListScope* scope);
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
	UINT uav_counter = xxmi::UAV_COUNT_KEEP; // Only for a UAV slot

	// The custom resource a source resolved to, for the stage that needs more of it than the layout above.
	CustomResource *custom_source = nullptr;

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
	xxmi::SlotKey slot;
	// A custom resource named directly, or indexed statically (PoolFoo[0]):
	const CustomResource *custom_resource = nullptr;
	// A bare pool, which answers for its template, and tells two of them apart:
	const CustomResourcePool *pool = nullptr;

	bool operator==(const ResolvedResourceKey&) const = default;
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

	ResourceTargetSpec spec;

	CustomResourcePool* custom_resource_pool = nullptr;
	std::unique_ptr<CommandListExpression> pool_dynamic_index_expression = nullptr;

	// Pipeline slot given as an expression (ps-t[$i]); slot is resolved
	// at runtime and must stay below spec.max_slot:
	std::unique_ptr<CommandListExpression> slot_expression = nullptr;

	// Inclusive bounds for SLOT_RANGE (ps-t[$a:$b]) and POOL_RANGE
	// (PoolFoo[$a:$b]) targets. Null for a bare "ps-t" / "PoolFoo" side,
	// which inherits the other side's bounds:
	std::unique_ptr<CommandListExpression> range_start = nullptr;
	std::unique_ptr<CommandListExpression> range_end = nullptr;

	ResourceFilter* slot_filter = nullptr;

	// The entry $PoolFoo[Filter.A] names on a filter pool.
	xxmi::core::FilterPoolEntry* filter_entry = nullptr;

	// allow_range: accept ps-t[$a:$b] / PoolFoo[$a:$b] / bare ps-t targets,
	// only meaningful for commands that iterate the range.
	bool ParseTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, CommandListScope* scope, bool allow_custom = true, bool allow_range = false);
	bool IsRange() const;

	// What the portable parser reads and fills in: a target that carries on from the state it is in now,
	// and the means to take back what the parser produced, whether it finished or not.
	xxmi::ParsedResourceTarget PartialParse() const;
	void Adopt(xxmi::ParsedResourceTarget &&parsed);
	xxmi::ParsedResourceTarget Release();

	// Slot for this draw, or UINT_MAX (with a warning) if a dynamic slot
	// expression is out of range:
	unsigned ResolveSlot(CommandListState *state) const;
	// The slot src-ps-t[FilterA] picks for this read, or UINT_MAX when the filter matches none:
	unsigned MatchGameSlot(CommandListState *state) const;
	// Range bounds for this draw; false (with a warning) if invalid. Pool
	// bounds may be negative or past the end, they wrap like PoolFoo[-1]:
	bool ResolveRange(CommandListState *state, int *first, unsigned *count);
	// Pool size or slot count, whichever bounds this target's range:
	unsigned RangeLimit() const;

	void SetCustomResource(CustomResource* resource);

	template<typename StaticT, typename Getter>
	StaticT* GetPoolObject(StaticT* static_object, CommandListState* state, bool is_assignment, Getter getter);

	CustomResource* GetCustomResource(CommandListState* state, bool is_assignment = false);
	// The filter pool entry PoolFoo->Match(x) picks right now, or null.
	xxmi::core::FilterPoolEntry* MatchPoolEntry(CommandListState* state);
	// A variable of a filter pool has no CommandListVariable: go through the two functions below.
	CommandListVariable* GetPoolVariable(CommandListState* state, bool is_assignment = false);
	float ReadPoolVariable(CommandListState* state);
	void WritePoolVariable(CommandListState* state, float value);
	xxmi::BackendObject* GetPoolSound(CommandListState* state);
	// The sounds of PoolFoo[$a:$b] or PoolFoo[*], each one once. Elements without a sound are left out.
	std::vector<xxmi::BackendObject*> GetPoolRangeSounds(CommandListState* state);
	void SetPoolSound(CommandListState* state, xxmi::BackendObject* sound);
	ResourceFilter* GetSlotFilter() const { return slot_filter ? slot_filter->ResolveFilter() : nullptr; };

	// What the target holds right now, with the layout it is bound with filled into info.
	// The caller owns a reference on the resource returned and on info->view,
	// and info->resource is left alone.
	// dst is only used to substantiate a custom resource with the bind flags its destination needs.
	// resolved_custom is the custom resource the caller has already resolved,
	// so that a dynamic pool index (PoolFoo[$i]) is evaluated once, not twice.
	ID3D11Resource *GetResource(CommandListState *state, ResourceCopyInfo *info, ResourceCopyTarget *dst=nullptr,
			CustomResource *resolved_custom=nullptr);
	void SetResource(CommandListState *state, const ResourceCopyInfo &binding);
	// "this" in a section run for a src- slot or by a clear call, which SetResource() leaves as it is.
	bool IsReadOnlyThis(const CommandListState *state) const;

	void FindTextureOverrides(
			CommandListState *state,
			bool *resource_found,
			TextureOverrideMatches *matches);
	// The same matching, for a resource already resolved,
	// which is how a filter index comparison gets at it without resolving again:
	void MatchTextureOverrides(CommandListState *state, const ResourceCopyInfo &info, TextureOverrideMatches *matches) const;
	xxmi::core::FilterIndexLookup MatchFilterIndex(CommandListState *state, const ResourceCopyInfo &info) const;
	float TextureFilterIndex(CommandListState *state);

	float GetResourceId(CommandListState* state);
	float GetPoolId() const;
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
	float GetResourceMatch(CommandListState* state);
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
	UINT BufferRegionOffset(CommandListState *state, const ResourceCopyInfo &info) const;

	void StoreInCustomResource(CommandListState *state, const ResourceCopyInfo &binding);
	void RecordStaticPoolAccess(const CommandListState *state, bool is_assignment, PoolElement::Type accessed_type) const;
	bool FollowsPoolReference() const;

	CustomResource* MatchPoolResource(CommandListState* state);
	float PoolElementId(CommandListState* state) const;

	CustomResource* static_custom_resource = nullptr;  // Read access should go via GetCustomResource
	CommandListVariable* static_pool_variable = nullptr;
	size_t static_pool_slot = SIZE_MAX;  // Element of custom_resource_pool that either of them belongs to
	float static_pool_index = 0.0f;  // The index as written, which a referenced pool wraps by its own size
};

// Buffer types that region hashes and store read from the data cache, collected while the command lists are parsed.
void ClearRegionHashTypes();
void NoteCacheReadTarget(const xxmi::ResourceTargetSpec &spec);
DataCacheBindFlags RegionHashTypes();


class ResourceFilterTarget
{
public:
	ResourceFilterTargetType type = ResourceFilterTargetType::INVALID;
	ResourceFilterTargetEvaluationMode evaluation_mode = ResourceFilterTargetEvaluationMode::INVALID;

	bool ParseTarget(const wchar_t* target, bool is_source, const wstring* ini_namespace, CommandListScope* scope);
	ResourceFilter* GetFilter() const { return filter ? filter->ResolveFilter() : nullptr; }

	float GetFilterId(CommandListState* state);

	// The portable parser fills a ParsedFilterTarget; Adopt() takes its result over.
	xxmi::ParsedFilterTarget Parsed() const;
	void Adopt(xxmi::ParsedFilterTarget &&parsed);

	ResourceFilter* filter = nullptr;
};


// What a ResourceCopyOperation would have bound to its destination slot,
// collected by a slot range so several slots can be set with one call.
// The references are owned by the range.
struct DeferredBinding {
	ID3D11Resource *resource = nullptr;
	ID3D11View *view = nullptr;
	UINT offset = 0;   // Constant buffers only, in bytes
	UINT size = 0;
	UINT uav_counter = xxmi::UAV_COUNT_KEEP; // UAV slots only
	bool assigned = false; // false: unless_null kept the current binding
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

	// Set by SlotRangeCopyOperation while it runs this operation:
	// the resolved binding is handed back through here instead of being bound.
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

	void run(xxmi::ExecutionContext &context) override;
	// Settles keeps_binds from the parsed destination and options:
	// they are final once the command is added to its list.
	// SET_VIEWPORT makes it false.
	// So does a destination other than a shader resource, a constant buffer, a custom resource or an input assembler slot:
	void finalise() override;

	// The parts of a copy to a custom resource that SlotRangeCopyOperation needs too.
	// False means the copy must not go ahead:
	static bool PrepareCustomDestination(CommandListState* state, CustomResource* custom_resource, ResourceCopyInfo* src_info);
	static void SetRefHandleInfo(CustomResource* custom_resource, const ResourceCopyInfo& src_info, UINT size);

private:
	// src_info by value: each destination refines its own copy of it.
	void CopyResourceToTarget(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo src_info);

	// The stages of CopyResourceToTarget(), in the order it runs them:
	bool PrepareDestination(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, ResourceCopyCache* cache);
	static bool WithinCopyBudget(CommandListState* state, CustomResource* custom_resource);
	void LogBindFlags(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyCache& cache, const ResourceCopyInfo& src_info) const;
	bool CopyToCachedResource(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info);
	void ReferenceSource(CommandListState* state, ResourceCopyTarget& dst_target, ResourceCopyInfo* src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info);
	void BindCopyResult(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& src_info, const ResourceCopyCache& cache, ResourceCopyInfo* dst_info);
	void SetOrDeferResource(CommandListState* state, ResourceCopyTarget& dst_target, const ResourceCopyInfo& binding) const;
	bool LinkSound(CommandListState* state, xxmi::BackendObject* sound);
	void ClearPoolElement(CommandListState* state);
	void WarnNothingToCopy(CommandListState* state);
	void WarnReadOnlyThis(const CommandListState* state) const;

	// Several contexts can run this command at once.
	std::atomic<bool> warned_nothing_to_copy = false;
	mutable std::atomic<bool> warned_read_only_this = false;
};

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

	void run(xxmi::ExecutionContext &context) override;
	bool optimise(xxmi::d3d11::D3D11Device *device) override;
	bool UsesSlotOps() const;

private:
	// One cached view per slot for binds that need a view of the slot's
	// type created for the source resource:
	std::vector<ID3D11View*> cached_views;
	// Plain ref copies are done inline; anything else runs a regular
	// single slot operation per slot and only shares the bind call:
	std::vector<std::unique_ptr<ResourceCopyOperation>> slot_ops;

	ResourceCopyOperation* SlotOp(unsigned index, unsigned slot);
	void RunBind(CommandListState *state, unsigned first, unsigned count, int pool_first);
	void RunFetch(CommandListState *state, unsigned first, unsigned count, int pool_first);
	// One slot of the range each, index into the bindings and slot on the
	// pipeline. The fetch pair borrows the slot's resource from the caller:
	void BindSlotOp(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source);
	void BindSlotRef(CommandListState *state, SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *source);
	void FetchSlotOp(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource);
	void FetchSlotRef(CommandListState *state, const SlotRangeBindings &bindings, unsigned index, unsigned slot, CustomResource *element, ID3D11Resource *resource) const;
	ID3D11View* ViewForSlot(CommandListState *state, unsigned index, ID3D11Resource *resource, ResourceCopyInfo src_info);
};

// "PoolFoo[$a:$b] = ref PoolBar[$c:$d]":
// the equivalent single element line for each element, with unless_null judged per element.
class PoolRangeCopyOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	bool optimise(xxmi::d3d11::D3D11Device *device) override;
	void run(xxmi::ExecutionContext &context) override;

private:
	// FORWARD and BACKWARD run the copy, NONE has nothing to copy,
	// INVALID is an error that was already logged:
	enum class Order { FORWARD, BACKWARD, NONE, INVALID };

	static void WarnWraps(void *context);
	Order CopyOrder(int src_first, int dst_first, unsigned count);
	void CopyElement(CommandListState *state, ResourceCopyOperation &element_op, int src_first, int dst_first, unsigned index) const;
};

class SnapshotInitialTexturesOperation : public D3D11ScriptCommand
{
public:
	void run(xxmi::ExecutionContext &context) override;
};

class RestoreInitialTexturesOperation : public ResourceCopyOperation
{
public:
	RestoreInitialTexturesOperation();

	// Always flushes the pending binds, whatever the destination:
	void finalise() override { keeps_binds = false; }

	void run(xxmi::ExecutionContext &context) override;
};

class SlotFilterOperation : public ResourceCopyOperation
{
public:
	static constexpr UINT SLOT_COUNT = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;

	void ReplaceBestMatchingTextures(CommandListState* state, const ResourceCopyInfo& source_info, const std::array<uint8_t, SLOT_COUNT>& distances, unsigned best_distance);

	void OverrideMatchingTextures(CommandListState* state);

	// Always flushes the pending binds, whatever the destination:
	void finalise() override { keeps_binds = false; }

	void run(xxmi::ExecutionContext &context) override;
};

class LayoutElementOperation : public D3D11ScriptCommand {
public:
	ResourceCopyTarget dst;
	InputLayoutElementOverride override;

	LayoutElementOperation() {};
	~LayoutElementOperation() {};

	void run(xxmi::ExecutionContext &context) override;
};

class ResourceStagingOperation : public ResourceCopyOperation {
public:
	bool staging;

	ResourceStagingOperation();

	HRESULT map(CommandListState *state, D3D11_MAPPED_SUBRESOURCE *map);
	void unmap(CommandListState *state);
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
	// The lookup is a linear scan, so the capacity is kept to what a long run plausibly reads.
	static constexpr unsigned CAPACITY = 64;

	// Raw storage, with an entry constructed only when a resolve takes it:
	// a run that resolves nothing pays for none of them, however much room there is.
	alignas(ResolvedResource) unsigned char storage[CAPACITY * sizeof(ResolvedResource)];
	CommandListState *owner;
};

// What the portable pool variable write acts on, shared by the actions injected into it:
struct PoolVariableTarget {
	ResourceCopyTarget dst;
	// Only a range copy has a source target:
	ResourceCopyTarget src;
};

// Carries the target for the optimisation pass:
// dst.pool_dynamic_index_expression is a D3D11 expression that a Core command cannot hold.
class PoolVariableOperation : public xxmi::PoolVariableOperation {
public:
	std::shared_ptr<PoolVariableTarget> target;
};

// Carries the source for the optimisation pass, like PoolVariableOperation.
class IniParamRangeCopy : public xxmi::IniParamRangeCopy {
public:
	std::shared_ptr<PoolVariableTarget> pools;
};

class CommandPlaceholder : public D3D11ScriptCommand {
public:
	CommandPlaceholder() { keeps_binds = true; }

	void run(xxmi::ExecutionContext &context) override;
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

	void run(xxmi::ExecutionContext &context) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

using xxmi::DrawCommandType;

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
	void run(xxmi::ExecutionContext &context) override;

private:
	void WarnNotABuffer();

	// Several contexts can run this command at once.
	std::atomic<bool> warned_not_a_buffer = false;
};

// The arguments that Store and store_async share: $var, $Pool[index] or $Pool[a:b], then the source and the offset.
class StoreCommandBase : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	CommandListVariable* var = nullptr;
	ResourceCopyTarget pool_var;
	unique_ptr<CommandListExpression> offset_expression;

protected:
	[[nodiscard]] bool WritesRange() const;
	// first is what ResolveRange returned for pool_var:
	CommandListVariable* RangeVariable(int first, unsigned element) const;
	UINT64 EvaluateByteOffset(CommandListState* state) const;
};

class StoreCommand : public StoreCommandBase {
public:
	wstring ini_section;

	void run(xxmi::ExecutionContext &execution_context) override;

	void StoreRange(CommandListState* state, ID3D11Resource* src_resource);
	void ReadValues(CommandListState* state, ID3D11Resource* src_resource, std::span<float> values);
	void ReadValuesFromGPU(CommandListState* state, ID3D11Buffer* src_buffer, const D3D11_BUFFER_DESC& src_desc,
		size_t byte_offset, std::span<float> values);
	bool TryReadValuesFromCache(ID3D11Resource* resource, size_t byte_offset, std::span<float> values);
	void SetOutputValue(CommandListState* state, float value);

private:
	void WarnDeferredContext();

	// Several contexts can run this command at once.
	std::atomic<bool> warned_deferred_context = false;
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

	ID3D11View* create_best_view(ID3D11Resource *resource, CommandListState *state, ResourceCopyInfo info) const;
	void clear_unknown_view(ID3D11View*, CommandListState *state) const;

	void run(xxmi::ExecutionContext &context) override;

private:
	void WarnNotClearable() const;

	// Several contexts can run this command at once.
	mutable std::atomic<bool> warned_not_clearable = false;
};

class FrameAnalysisChangeOptionsCommand : public D3D11ScriptCommand {
public:
	FrameAnalysisOptions analyse_options;

	explicit FrameAnalysisChangeOptionsCommand(const FrameAnalysisOptions options) :
		analyse_options(options)
	{}

	void run(xxmi::ExecutionContext &context) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

class FrameAnalysisDumpCommand : public D3D11ScriptCommand {
public:
	ResourceCopyTarget target;
	wstring target_name;
	FrameAnalysisOptions analyse_options;

	void run(xxmi::ExecutionContext &context) override;
	bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) override;
};

class Draw3DMigotoOverlayCommand : public D3D11ScriptCommand {
public:
	wstring ini_section;

	Draw3DMigotoOverlayCommand(const wchar_t *section) :
		ini_section(section)
	{}

	void run(xxmi::ExecutionContext &context) override;
};

bool ParseCommandListGeneralCommands(const wchar_t *section,
		const wchar_t *key, const std::wstring *val,
		CommandList *explicit_command_list,
		CommandList *pre_command_list, CommandList *post_command_list,
		const std::wstring *ini_namespace);
// Keeps the branches of an if command alive and queues them for the optimisation pass.
void RegisterConditionalBranches(const xxmi::ConditionalBranches &branches);
// XXX: If the linked command is ever used for a purpose other than ShaderRegex,
// make sure the unlink_command_lists_and_filter_index function won't break whatever it is used for.
std::shared_ptr<xxmi::RunLinkedCommandList>
		LinkCommandLists(CommandList *dst, CommandList *link, const std::wstring *ini_line);
void optimise_command_lists(xxmi::d3d11::D3D11Device *device);

// Adds consistent "3DMigoto" prefix to frame analysis log with appropriate level of indentation for the current recursion level.
// Using a macro instead of a function for this to concatenate static strings:
#define COMMAND_LIST_LOG(state, fmt, ...) \
	do { \
		(state)->mContext->FrameAnalysisLog("3DMigoto%*s " fmt, state->recursion + state->extra_indent, "", __VA_ARGS__); \
	} while (0)
