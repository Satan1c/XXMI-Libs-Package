#pragma once

#include "Platform/Windows/Os/lock.h"
#include <d3d11_1.h>
#include <ctime>
#include <vector>
#include <set>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <optional>
#include <atomic>
#include "DirectXMath.h"
#include "Graphics/DirectX11/util.h"
#include "HLSLDecompiler/DecompileHLSL.h"
#include "Core/DeviceShaders.h"
#include "Core/ShaderIncludeList.h"
#include "Core/State/CoreState.h"
#include "Core/Overrides/Overrides.h"
#include "Graphics/DirectX11/Resources/ResourceHash.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Graphics/DirectX11/Commands/CommandListType.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Platform/Windows/Os/System.h"
#include "Graphics/DirectX11/Input/input.h"

static_assert(PATH_CAPACITY == MAX_PATH);
static_assert(sizeof(xxmi::core::Float4) == sizeof(DirectX::XMFLOAT4));
static_assert(alignof(xxmi::core::Float4) == alignof(DirectX::XMFLOAT4));

static constexpr EnumName_t<const wchar_t*, LogVerbosity> LogVerbosityNames[] = {
	{L"disabled", LogVerbosity::DISABLED},
	{L"warning",  LogVerbosity::WARNING},
	{L"info",     LogVerbosity::INFO},
	{L"debug",    LogVerbosity::DEBUG},
	{nullptr,        LogVerbosity::INVALID} // End of list marker
};

// The ShaderFixes file a replacement shader was made from.
struct ShaderSource
{
	FILETIME timeStamp = {};

	// An HLSL and an ASM file can have the same write time, so the time alone does not tell which one is live:
	bool hlsl = false;

	// Empty also when the included files are not known:
	// caches from earlier versions and the standard include handler do not list them.
	xxmi::core::ShaderIncludeList includes;
};

// Strategy: This OriginalShaderInfo record and associated map is to allow us to keep track of every
//	pixelshader and vertexshader that are compiled from hlsl text from the ShaderFixes
//	folder.  This keeps track of the original shader information using the ID3D11VertexShader*
//	or ID3D11PixelShader* as a master key to the key map.
//	We are using the base class of ID3D11DeviceChild* since both descend from that, and that allows
//	us to use the same structure for Pixel and Vertex shaders both.

// Info saved about originally overridden shaders passed in by the game in CreateVertexShader or
// CreatePixelShader that have been loaded as HLSL
//	device is the wrapper the shader was created on, only compared and never dereferenced.
//	shaderType is "vs" or "ps" or maybe later "gs" (type wstring for file name use)
//	shaderModel is only filled in when a shader is replaced.  (type string for old D3 API use)
//	linkage is passed as a parameter, seems to be rarely if ever used.
//	byteCode is the original shader byte code passed in by game, or recompiled by override.
//	source allows reloading/recompiling only modified shaders.
//	replacement is either ID3D11VertexShader or ID3D11PixelShader
//  found is used to revert shaders that are deleted from ShaderFixes
//  infoText is shown in the OSD when the shader is actively selected.
struct OriginalShaderInfo
{
	const xxmi::d3d11::D3D11Device *device;
	UINT64 hash;
	std::wstring shaderType;
	std::string shaderModel;
	ID3D11ClassLinkage* linkage;
	ID3DBlob* byteCode;
	ShaderSource source;
	ID3D11DeviceChild* replacement;
	bool found;
	bool deferred_replacement_candidate;
	bool deferred_replacement_processed;
	std::wstring infoText;

	// Hash of the ShaderRegex patch in the replacement slot, to keep that shader when a reload gives the same bytecode.
	UINT64 regex_patch_hash = 0;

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

typedef xxmi::core::DeviceShaders<ShaderReplacementMap, ShaderReloadMap> DeviceShaders;

// Empties the shader maps of the wrapper's shaders, while the wrapper is still registered on its device.
// The caller must hold G->locks.mCriticalSection, and leave it before ReleaseDeviceShaders().
DeviceShaders TakeDeviceShaders(const xxmi::d3d11::D3D11Device *wrapper);
void ReleaseDeviceShaders(DeviceShaders taken);

// Key is shader, value is hash key.
typedef std::unordered_map<ID3D11DeviceChild *, UINT64> ShaderMap;

typedef std::unordered_map<ID3D11Resource *, ResourceHandleInfo> ResourceMap;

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

struct Globals : RuntimeGlobals
{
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
		std::set<ID3D11Resource *> mVisitedRenderTargets;						// std::set is sorted for consistent order while hunting
		ID3D11Resource *mSelectedRenderTarget = reinterpret_cast<ID3D11Resource *>(-1);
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
		// contexts then know their cached ShaderOverride pointers are stale,
		// and a deferred replacement knows its snapshot of the overrides is.
		std::atomic<UINT64> shader_override_generation{1};
		// Set by a config reload when shaders may still hold a ShaderRegex patch.
		// Draws then look for patches to revert even when no ShaderRegex section is left.
		std::atomic<bool> may_have_regex_patches{false};
		// Patches that a draw has swapped out, released at the next config reload instead of in the middle of a draw.
		std::vector<Microsoft::WRL::ComPtr<ID3D11DeviceChild>> retired_regex_patches;
		TextureOverrideMap mTextureOverrideMap;
		FuzzyTextureOverrides mFuzzyTextureOverrides;

		std::unordered_map<UINT64, ShaderBindings> mShaderBindingsCache;

		unordered_map<uint32_t, TextureOverrideFuzzyMatches> mTextureOverrideDrawIndexMap;  // Contains hash+TextureOverrides pairs indexed by match_index_count
		unordered_map<uint32_t, TextureOverrideFuzzyMatches> mTextureOverrideDrawVertexMap; // Contains hash+TextureOverrides pairs indexed by match_vertex_count
		//
		// Relations
		std::map<UINT64, ShaderInfoData> mVertexShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mHullShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mDomainShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mGeometryShaderInfo;		// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mPixelShaderInfo;			// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
		std::map<UINT64, ShaderInfoData> mComputeShaderInfo;		// std::map so that ShaderUsage.txt is sorted - lookup time is O(log N)
	} shaders_d3d11;

	struct RuntimeWin32
	{
		HWND hWnd = nullptr; // To translate mouse coordinates to the window
	} runtime_win32;
	Globals()
	{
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

	const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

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

// CreateXShader inserts and CleanupShaderMaps erases under mCriticalSection from any thread,
// so a reader outside that lock copies the hash out under it instead of holding an iterator.
static inline std::optional<UINT64> find_shader_hash(ID3D11DeviceChild *shader)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const auto it = lookup_shader_hash(shader);

	return it == G->shaders_d3d11.mShaders.end() ? std::nullopt : std::optional<UINT64>(it->second);
}

// Only the lookup needs the lock: entries are never erased and never change once inserted,
// and unordered_map keeps node addresses stable across a rehash by a concurrent insert.
static inline const ShaderBindings *find_shader_bindings(UINT64 hash)
{
	CriticalSectionGuard(&G->locks.mShaderBindingsLock);

	const auto it = G->shaders_d3d11.mShaderBindingsCache.find(hash);

	return it == G->shaders_d3d11.mShaderBindingsCache.end() ? nullptr : &it->second;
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

// Defined by the composition root (Platform/Windows/Root/DllMain.cpp):
// a link-time seam, so the DX11 entry points need no Root include.
void InitializeDLL();
