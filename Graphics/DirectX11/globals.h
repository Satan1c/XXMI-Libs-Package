#pragma once

#include <d3d11_1.h>
#include <ctime>
#include <vector>
#include <set>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <atomic>

#include "DirectXMath.h"
#include "util.h"
#include "../../HLSLDecompiler/DecompileHLSL.h"

#include "../../Core/State/CoreState.h"
#include "Resources/ResourceHash.h"
#include "Shaders/ShaderRegex.h"
#include "Shaders/ShaderRegexJob.h"
#include "Commands/CommandListType.h"
#include "Diagnostics/profiling.h"
#include "../../Platform/Windows/Os/lock.h"
#include "../../Platform/Windows/Os/ModuleHandle.h"
#include "../../Graphics/DirectX11/Input/input.h"

static_assert(PATH_CAPACITY == MAX_PATH);

static constexpr EnumName_t<const wchar_t*, LogVerbosity> LogVerbosityNames[] = {
	{L"disabled", LogVerbosity::DISABLED},
	{L"warning",  LogVerbosity::WARNING},
	{L"info",     LogVerbosity::INFO},
	{L"debug",    LogVerbosity::DEBUG},
	{nullptr,        LogVerbosity::INVALID} // End of list marker
};

// Strategy: This OriginalShaderInfo record and associated map is to allow us to keep track of every
//	pixelshader and vertexshader that are compiled from hlsl text from the ShaderFixes
//	folder.  This keeps track of the original shader information using the ID3D11VertexShader*
//	or ID3D11PixelShader* as a master key to the key map.
//	We are using the base class of ID3D11DeviceChild* since both descend from that, and that allows
//	us to use the same structure for Pixel and Vertex shaders both.

// Info saved about originally overridden shaders passed in by the game in CreateVertexShader or
// CreatePixelShader that have been loaded as HLSL
//	shaderType is "vs" or "ps" or maybe later "gs" (type wstring for file name use)
//	shaderModel is only filled in when a shader is replaced.  (type string for old D3 API use)
//	linkage is passed as a parameter, seems to be rarely if ever used.
//	byteCode is the original shader byte code passed in by game, or recompiled by override.
//	timeStamp allows reloading/recompiling only modified shaders
//	replacement is either ID3D11VertexShader or ID3D11PixelShader
//  found is used to revert shaders that are deleted from ShaderFixes
//  infoText is shown in the OSD when the shader is actively selected.
struct OriginalShaderInfo
{
	UINT64 hash;
	std::wstring shaderType;
	std::string shaderModel;
	ID3D11ClassLinkage* linkage;
	ID3DBlob* byteCode;
	FILETIME timeStamp;
	ID3D11DeviceChild* replacement;
	bool found;
	bool deferred_replacement_candidate;
	bool deferred_replacement_processed;
	std::wstring infoText;

	// The background ShaderRegex analysis in flight for this shader, if any.
	// Dropping it orphans the job, which then completes into nobody.
	std::shared_ptr<ShaderRegexJobSlot> regex_job;
};

// Call this after any CreateXXXShader call to ensure that all references to
// the handle have been removed in the event that it has been reused:
void CleanupShaderMaps(ID3D11DeviceChild *handle);

// Key is the overridden shader that was given back to the game at CreateVertexShader (vs or ps)
typedef std::unordered_map<ID3D11DeviceChild *, OriginalShaderInfo> ShaderReloadMap;

// TODO: We can probably merge this into ShaderReloadMap
typedef std::unordered_map<ID3D11DeviceChild *, ID3D11DeviceChild *> ShaderReplacementMap;

// Key is shader, value is hash key.
typedef std::unordered_map<ID3D11DeviceChild *, UINT64> ShaderMap;

enum class DepthBufferFilter {
	INVALID = -1,
	NONE,
	DEPTH_ACTIVE,
	DEPTH_INACTIVE,
};
static constexpr EnumName_t<const wchar_t *, DepthBufferFilter> DepthBufferFilterNames[] = {
	{L"none", DepthBufferFilter::NONE},
	{L"depth_active", DepthBufferFilter::DEPTH_ACTIVE},
	{L"depth_inactive", DepthBufferFilter::DEPTH_INACTIVE},
	{nullptr, DepthBufferFilter::INVALID} // End of list marker
};

struct ShaderOverride {
	std::wstring first_ini_section;
	DepthBufferFilter depth_filter;
	char model[20]; // More than long enough for even ps_4_0_level_9_0
	int allow_duplicate_hashes;
	float filter_index, backup_filter_index;

	CommandList command_list;
	CommandList post_command_list;

	ShaderOverride() :
		depth_filter(DepthBufferFilter::NONE),
		allow_duplicate_hashes(1),
		filter_index(FLT_MAX),
		backup_filter_index(FLT_MAX)
	{
		model[0] = '\0';
	}
};
typedef std::unordered_map<UINT64, struct ShaderOverride> ShaderOverrideMap;

struct TextureOverride {
	std::wstring ini_section;
	int format;
	int width;
	int height;
	float width_multiply;
	float height_multiply;
	int override_byte_width;
	int override_num_elements;
	std::vector<int> iterations;
	bool expand_region_copy;
	bool deny_cpu_read;
	float filter_index;
	float backup_filter_index;

	bool has_draw_context_match;
	bool has_match_priority;
	int priority;
	FuzzyMatch match_first_vertex;
	FuzzyMatch match_first_index;
	FuzzyMatch match_first_instance;
	FuzzyMatch match_vertex_count;
	FuzzyMatch match_index_count;
	FuzzyMatch match_instance_count;

	CommandList command_list;
	CommandList post_command_list;

	TextureOverride() :
		format(-1),
		width(-1),
		height(-1),
		width_multiply(1.0),
		height_multiply(1.0),
		override_byte_width(-1),
		override_num_elements(-1),
		expand_region_copy(false),
		deny_cpu_read(false),
		filter_index(FLT_MAX),
		has_draw_context_match(false),
		has_match_priority(false),
		priority(0)
	{}
};

typedef std::unordered_map<ID3D11Resource *, ResourceHandleInfo> ResourceMap;

// The TextureOverrideList will be sorted because we want multiple
// [TextureOverrides] that share the same hash (differentiated by draw context
// matching) to always be processed in the same order for consistent results.
// We can't use a std::set to enforce this ordering, as that makes the
// TextureOverrides const, but there are a few places we modify it. Instead, we
// will sort it in the ini parser when we create the list.
typedef std::vector<struct TextureOverride> TextureOverrideList;
typedef std::unordered_map<uint32_t, TextureOverrideList> TextureOverrideMap;

// We use this when collecting resource info for ShaderUsage.txt to take a
// snapshot of the resource handle, hash and original hash. We used to just
// save the resource handle, but that was problematic since handles can get
// reused, and so we could record the wrong hash in the ShaderUsage.txt
struct ResourceSnapshot
{
	ID3D11Resource *handle;
	uint32_t hash;
	uint32_t orig_hash;

	ResourceSnapshot(ID3D11Resource *handle, uint32_t hash, uint32_t orig_hash):
		handle(handle), hash(hash), orig_hash(orig_hash)
	{}
};
static inline bool operator<(const ResourceSnapshot &lhs, const ResourceSnapshot &rhs)
{
	if (lhs.orig_hash != rhs.orig_hash)
		return (lhs.orig_hash < rhs.orig_hash);
	if (lhs.hash != rhs.hash)
		return (lhs.hash < rhs.hash);
	return (lhs.handle < rhs.handle);
}

struct ShaderInfoData
{
	// All are std::map or std::set so that ShaderUsage.txt is sorted - lookup time is O(log N)
	std::map<int, std::set<ResourceSnapshot>> ResourceRegisters;
	std::set<UINT64> PeerShaders;
	std::vector<std::set<ResourceSnapshot>> RenderTargets;
	std::map<int, std::set<ResourceSnapshot>> UAVs;
	std::set<ResourceSnapshot> DepthTargets;
};

enum class AsyncQueryType
{
	QUERY,
	PREDICATE,
	COUNTER,
};

static constexpr EnumName_t<const wchar_t*, InputDisableScope> InputDisableScopeNames[] = {
	{L"mods", InputDisableScope::MODS},
	{L"all", InputDisableScope::ALL},

	{nullptr, InputDisableScope::INVALID} // End of list marker
};

struct Globals : CoreState
{
	struct ConfigD3D11
	{
		std::vector<DirectX::XMFLOAT4> iniParams;
	} config_d3d11;

	struct Locks
	{
		// Statistics
		///////////////////////////////////////////////////////////////////////
		//                                                                   //
		//                  <==============================>                 //
		//                  < AB-BA TYPE DEADLOCK WARNING! >                 //
		//                  <==============================>                 //
		//                                                                   //
		// mResources is now protected by its own lock.                      //
		//                                                                   //
		// Never call into DirectX while holding g->mResourcesLock. DirectX  //
		// can take a lock of it's own, introducing a locking dependency. At //
		// other times DirectX can call into our resource release tracker    //
		// with their lock held, and we take the G->locks.mResourcesLock, which    //
		// is another locking order dependency in the other direction,       //
		// leading to an AB-BA type deadlock.                                //
		//                                                                   //
		// If you ever need to obtain both mCriticalSection and              //
		// mResourcesLock simultaneously, be sure to take mCriticalSection   //
		// first so as not to introduce a three way AB-BC-CA deadlock.       //
		//                                                                   //
		// It's recommended to enable debug_locks=1 when working on any code //
		// dealing with these locks to detect ordering violations that have  //
		// the potential to lead to a deadlock if the timing is unfortunate. //
		//                                                                   //
		///////////////////////////////////////////////////////////////////////
		CRITICAL_SECTION mCriticalSection{};
		CRITICAL_SECTION mShaderBindingsLock{};
		CRITICAL_SECTION mResourcesLock{};
	} locks;

	struct HuntingD3D11
	{
		DrawCallInfo gSelectedIndexBufferDrawInfo{};
		DrawCallInfo gSelectedVertexBufferDrawInfo{};
		ID3D11PixelShader* mPinkingShader = nullptr;						// Special pixels shader to mark a selection with hot pink.
		std::set<ID3D11Resource *> mVisitedRenderTargets;						// std::set is sorted for consistent order while hunting
		ID3D11Resource *mSelectedRenderTarget = (ID3D11Resource *)-1;
		// Snapshot of all targets for selection.
		ID3D11Resource *mSelectedRenderTargetSnapshot = nullptr;
		std::set<ID3D11Resource *> mSelectedRenderTargetSnapshotList;			// std::set so that render targets will be sorted in log when marked
	} hunting_d3d11;

	struct ResourcesD3D11
	{
		ResourceMap mResources;

		std::unordered_map<ID3D11Asynchronous*, AsyncQueryType> mQueryTypes;
		ResourceInfoMap mResourceInfo;
	} resources_d3d11;

	struct ShadersD3D11
	{
		ShaderMap mShaders;										// All shaders ever registered with CreateXXXShader
		ShaderReloadMap mReloadedShaders;						// Shaders that were reloaded live from ShaderFixes
		ShaderReplacementMap mOriginalShaders;					// When MarkingMode=Original, switch to original. Also used for show_original and shader reversion
		ShaderOverrideMap mShaderOverrideMap;
		// Bumped whenever mShaderOverrideMap gains or loses entries:
		// contexts then know their cached ShaderOverride pointers are stale.
		std::atomic<UINT64> shader_override_generation{1};
		// Bumped whenever an mReloadedShaders entry is added, erased or gets a new replacement:
		// contexts then know their cached replacement lookups are stale.
		std::atomic<UINT64> reloaded_shader_generation{1};
		void reloaded_shaders_changed() { reloaded_shader_generation.fetch_add(1, std::memory_order_release); }
		TextureOverrideMap mTextureOverrideMap;
		FuzzyTextureOverrides mFuzzyTextureOverrides;

		std::unordered_map<UINT64, ShaderBindings> mShaderBindingsCache;

		unordered_map<uint32_t, TextureOverrideFuzzyMatches> mTextureOverrideDrawIndexMap;  // Contains hash+TextureOverrides pairs indexed by match_index_count
		unordered_map<uint32_t, TextureOverrideFuzzyMatches> mTextureOverrideDrawVertexMap; // Contains hash+TextureOverrides pairs indexed by match_vertex_count
		// Relations
		std::map<UINT64, ShaderInfoData> mVertexShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mHullShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mDomainShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mGeometryShaderInfo;		// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mPixelShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mComputeShaderInfo;		// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
	} shaders_d3d11;

	struct RuntimeD3D11
	{
		DecompilerSettings decompiler_settings{};
		CommandList present_command_list{};
		CommandList post_present_command_list{};
		CommandList clear_rtv_command_list{};
		CommandList post_clear_rtv_command_list{};
		CommandList clear_dsv_command_list{};
		CommandList post_clear_dsv_command_list{};
		CommandList clear_uav_float_command_list{};
		CommandList post_clear_uav_float_command_list{};
		CommandList clear_uav_uint_command_list{};
		CommandList post_clear_uav_uint_command_list{};
		CommandList constants_command_list{};
		CommandList post_constants_command_list{};
		HWND hWnd = nullptr; // To translate mouse coordinates to the window
	} runtime_d3d11;
	Globals()
	{
		int i;

		shaders.SHADER_PATH[0] = 0;
		shaders.SHADER_CACHE_PATH[0] = 0;

		analysis.ANALYSIS_PATH[0] = 0;

		for (i = 0; i < 4; i++)
			runtime.gTuneValue[i] = 1.0f;

		for (i = 0; i < 11; i++)
			config.FILTER_REFRESH[i] = 0;

		timing.ticks_at_launch = GetSystemTicks();
	}
};

inline bool& get_com_initialized()
{
	static thread_local bool com_initialized = false;
	return com_initialized;
}

inline bool EnsureCOM()
{
	bool& com_initialized = get_com_initialized();

	if (com_initialized)
		return true;

	HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

	if (hr == RPC_E_CHANGED_MODE)
		return true;

	if (FAILED(hr))
		return false;

	com_initialized = true;

	return true;
}

extern Globals *G;

static inline ShaderMap::iterator lookup_shader_hash(ID3D11DeviceChild *shader)
{
	return Profiling::lookup_map(G->shaders_d3d11.mShaders, shader, &Profiling::shader_hash_lookup_overhead);
}

static inline ShaderReloadMap::iterator lookup_reloaded_shader(ID3D11DeviceChild *shader)
{
	return Profiling::lookup_map(G->shaders_d3d11.mReloadedShaders, shader, &Profiling::shader_reload_lookup_overhead);
}

static inline ShaderReplacementMap::iterator lookup_original_shader(ID3D11DeviceChild *shader)
{
	return Profiling::lookup_map(G->shaders_d3d11.mOriginalShaders, shader, &Profiling::shader_original_lookup_overhead);
}

static inline ShaderOverrideMap::iterator lookup_shaderoverride(UINT64 hash)
{
	return Profiling::lookup_map(G->shaders_d3d11.mShaderOverrideMap, hash, &Profiling::shaderoverride_lookup_overhead);
}

static inline ResourceMap::iterator lookup_resource_handle_info(ID3D11Resource *resource)
{
	return Profiling::lookup_map(G->resources_d3d11.mResources, resource, &Profiling::texture_handle_info_lookup_overhead);
}

static inline TextureOverrideMap::iterator lookup_textureoverride(uint32_t hash)
{
	return Profiling::lookup_map(G->shaders_d3d11.mTextureOverrideMap, hash, &Profiling::textureoverride_lookup_overhead);
}
