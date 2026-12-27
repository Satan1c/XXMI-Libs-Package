#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include "Common/EnumName.h"
#include <ctime>
#include <set>
#include <unordered_map>
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/Threading/Threading.h"
#include <vector>
#include "Core/Values.h"
#include "Core/DecompilerSettings.h"

// Matches the Windows MAX_PATH, which globals.h asserts.
inline constexpr size_t PATH_CAPACITY = 260;

struct ConfigState
{
	std::string gDefaultLocale;
	bool bIntendedTargetExe = false;
	bool gReloadConfigPending = false;
	bool gConfigInitialized = false;
	bool gWipeUserConfig = false;
	bool gShowWarnings = true;
	bool clear_unknown_settings = true;
	uint32_t current_unknown_settings_hash = 0;
	uint32_t last_unknown_settings_hash = 0;
	float gSettingsSaveTime = 0;
	const std::wstring gDefaultNamespace = L"d3dx.ini";
	std::wstring user_config;
	bool user_config_dirty = false;

	int SCREEN_WIDTH = -1;
	int SCREEN_HEIGHT = -1;
	int SCREEN_REFRESH = -1;
	int SCREEN_FULLSCREEN = 0;
	bool implicit_post_checktextureoverride_used = false;
	// An ini being loaded reads src-ps-t0 or another slot as the game bound it.
	bool game_bindings_used = false;
	bool config_reloadable = false;
	int iniParamsReserved = 0;
	int IniParamsReg = 0;
	int gDllInitializationDelay = 0;
	int gSettingsAutoSaveInterval = 0;
	int gConfigInitializationDelay = 0;
	bool gSkipEarlyIncludesLoad = true;
	int gFallbackScreenWidth = 0;
	int gFallbackScreenHeight = 0;

	// The first load can skip the includes, which leaves user_config empty:
	// the root ini's namespace is empty too, and must not pass for the user config.
	bool IsUserConfig(const std::wstring &ini_namespace) const { return !user_config.empty() && ini_namespace == user_config; }
};

enum class FrameAnalysisOptions {
	INVALID         = 0,

	// Bind selection:
	DUMP_RT         = 0x00000001,
	DUMP_DEPTH      = 0x00000002,
	DUMP_SRV        = 0x00000004,
	DUMP_CB         = 0x00000008,
	DUMP_VB         = 0x00000010,
	DUMP_IB         = 0x00000020,

	// Format selection:
	FMT_2D_AUTO     = 0x00000040,
	FMT_2D_JPS      = 0x00000080,
	FMT_2D_DDS      = 0x00000100,
	FMT_BUF_BIN     = 0x00000200,
	FMT_BUF_TXT     = 0x00000400,
	FMT_DESC        = 0x00000800,

	// Masks:
	DUMP_XB_MASK    = 0x00000038, // CB+VB+IB, to check if a user specified any of these
	FMT_2D_MASK     = 0x000009c0, // Mask of Texture2D formats
	FMT_BUF_MASK    = 0x00000e00, // Mask of Buffer formats

	// Legacy bind + format combo options:
	DUMP_RT_JPS     = 0x00000081,
	DUMP_RT_DDS     = 0x00000301,
	DUMP_DEPTH_JPS  = 0x00000082,
	DUMP_DEPTH_DDS  = 0x00000302,
	DUMP_TEX_JPS    = 0x00000084,
	DUMP_TEX_DDS    = 0x00000304,
	DUMP_CB_TXT     = 0x00000408,
	DUMP_VB_TXT     = 0x00000410,
	DUMP_IB_TXT     = 0x00000420,

	// Misc options:
	CLEAR_RT        = 0x00001000,
	FILENAME_REG    = 0x00002000,
	FILENAME_HANDLE = 0x00004000,
	PERSIST         = 0x00008000, // Used by shader/texture triggers
	MONO            = 0x00020000,
	STEREO_MASK     = 0x00030000,
	HOLD            = 0x00040000,
	DUMP_ON_UNMAP   = 0x00080000,
	DUMP_ON_UPDATE  = 0x00100000,
	SHARE_DEDUPED   = 0x00200000,
	DEFRD_CTX_IMM   = 0x00400000,
	DEFRD_CTX_DELAY = 0x00800000,
	DEFRD_CTX_MASK  = 0x00c00000,
	SYMLINK         = 0x01000000,
	DEPRECATED      = static_cast<signed>(0x80000000),
};
SENSIBLE_ENUM(FrameAnalysisOptions);
static constexpr xxmi::EnumName_t<const wchar_t *, FrameAnalysisOptions> FrameAnalysisOptionNames[] = {
	// Bind flag selection:
	{.name = L"dump_rt", .val = FrameAnalysisOptions::DUMP_RT},
	{.name = L"dump_depth", .val = FrameAnalysisOptions::DUMP_DEPTH},
	{.name = L"dump_tex", .val = FrameAnalysisOptions::DUMP_SRV},
	{.name = L"dump_cb", .val = FrameAnalysisOptions::DUMP_CB},
	{.name = L"dump_vb", .val = FrameAnalysisOptions::DUMP_VB},
	{.name = L"dump_ib", .val = FrameAnalysisOptions::DUMP_IB},

	// Texture2D format selection:
	{.name = L"jps", .val = FrameAnalysisOptions::FMT_2D_JPS},
	{.name = L"jpg", .val = FrameAnalysisOptions::FMT_2D_JPS},
	{.name = L"jpeg", .val = FrameAnalysisOptions::FMT_2D_JPS},
	{.name = L"dds", .val = FrameAnalysisOptions::FMT_2D_DDS},
	{.name = L"jps_dds", .val = FrameAnalysisOptions::FMT_2D_AUTO},
	{.name = L"jpg_dds", .val = FrameAnalysisOptions::FMT_2D_AUTO},
	{.name = L"jpeg_dds", .val = FrameAnalysisOptions::FMT_2D_AUTO},

	// Buffer format selection:
	{.name = L"buf", .val = FrameAnalysisOptions::FMT_BUF_BIN},
	{.name = L"txt", .val = FrameAnalysisOptions::FMT_BUF_TXT},

	{.name = L"desc", .val = FrameAnalysisOptions::FMT_DESC},

	// Misc options:
	{.name = L"clear_rt", .val = FrameAnalysisOptions::CLEAR_RT},
	{.name = L"persist", .val = FrameAnalysisOptions::PERSIST},
	{.name = L"mono", .val = FrameAnalysisOptions::MONO},
	{.name = L"filename_reg", .val = FrameAnalysisOptions::FILENAME_REG},
	{.name = L"filename_handle", .val = FrameAnalysisOptions::FILENAME_HANDLE},
	{.name = L"log", .val = FrameAnalysisOptions::DEPRECATED}, // Left in the list for backwards compatibility, but this is now always enabled
	{.name = L"hold", .val = FrameAnalysisOptions::HOLD},
	{.name = L"dump_on_unmap", .val = FrameAnalysisOptions::DUMP_ON_UNMAP},
	{.name = L"dump_on_update", .val = FrameAnalysisOptions::DUMP_ON_UPDATE},
	{.name = L"deferred_ctx_immediate", .val = FrameAnalysisOptions::DEFRD_CTX_IMM},
	{.name = L"deferred_ctx_accurate", .val = FrameAnalysisOptions::DEFRD_CTX_DELAY},
	{.name = L"share_dupes", .val = FrameAnalysisOptions::SHARE_DEDUPED},
	{.name = L"symlink", .val = FrameAnalysisOptions::SYMLINK},

	// Legacy combo options:
	{.name = L"dump_rt_jps", .val = FrameAnalysisOptions::DUMP_RT_JPS},
	{.name = L"dump_rt_dds", .val = FrameAnalysisOptions::DUMP_RT_DDS},
	{.name = L"dump_depth_jps", .val = FrameAnalysisOptions::DUMP_DEPTH_JPS}, // Doesn't work yet
	{.name = L"dump_depth_dds", .val = FrameAnalysisOptions::DUMP_DEPTH_DDS},
	{.name = L"dump_tex_jps", .val = FrameAnalysisOptions::DUMP_TEX_JPS},
	{.name = L"dump_tex_dds", .val = FrameAnalysisOptions::DUMP_TEX_DDS},
	{.name = L"dump_cb_txt", .val = FrameAnalysisOptions::DUMP_CB_TXT},
	{.name = L"dump_vb_txt", .val = FrameAnalysisOptions::DUMP_VB_TXT},
	{.name = L"dump_ib_txt", .val = FrameAnalysisOptions::DUMP_IB_TXT},

	{.name = nullptr, .val = FrameAnalysisOptions::INVALID} // End of list marker
};

struct FrameAnalysisState
{
	bool frame_analysis_registered = false;
	bool analyse_frame = false;
	unsigned analyse_frame_no = 0;
	wchar_t ANALYSIS_PATH[PATH_CAPACITY]{};
	FrameAnalysisOptions def_analyse_options = FrameAnalysisOptions::INVALID;
	FrameAnalysisOptions cur_analyse_options = FrameAnalysisOptions::INVALID;
	std::unordered_set<void*> frame_analysis_seen_rts;
};

enum HuntingMode {
	HUNTING_MODE_DISABLED = 0,
	HUNTING_MODE_ENABLED = 1,
	HUNTING_MODE_SOFT_DISABLED = 2,
};

enum class MarkingMode {
	SKIP,
	ORIGINAL,
	PINK,
	MONO,

	INVALID, // Must be last - used for next_marking_mode
};
static constexpr xxmi::EnumName_t<const wchar_t *, MarkingMode> MarkingModeNames[] = {
	{.name = L"skip", .val = MarkingMode::SKIP},
	{.name = L"mono", .val = MarkingMode::MONO},
	{.name = L"original", .val = MarkingMode::ORIGINAL},
	{.name = L"pink", .val = MarkingMode::PINK},
	{.name = nullptr, .val = MarkingMode::INVALID} // End of list marker
};

enum class MarkingAction {
	INVALID    = 0,
	CLIPBOARD  = 0x0000001,
	HLSL       = 0x0000002,
	ASM        = 0x0000004,
	REGEX      = 0x0000008,
	DUMP_MASK  = 0x000000e, // HLSL, Assembly and/or ShaderRegex is selected
	MONO_SS    = 0x0000010,
	SS_IF_PINK = 0x0000040,

	DEFAULT    = 0x0000003,
};
SENSIBLE_ENUM(MarkingAction);
static constexpr xxmi::EnumName_t<const wchar_t *, MarkingAction> MarkingActionNames[] = {
	{.name = L"hlsl", .val = MarkingAction::HLSL},
	{.name = L"asm", .val = MarkingAction::ASM},
	{.name = L"assembly", .val = MarkingAction::ASM},
	{.name = L"regex", .val = MarkingAction::REGEX},
	{.name = L"ShaderRegex", .val = MarkingAction::REGEX},
	{.name = L"clipboard", .val = MarkingAction::CLIPBOARD},
	{.name = L"mono_snapshot", .val = MarkingAction::MONO_SS},
	{.name = L"snapshot_if_pink", .val = MarkingAction::SS_IF_PINK},
	{.name = nullptr, .val = MarkingAction::INVALID} // End of list marker
};

struct HuntingState
{
	MarkingMode marking_mode = MarkingMode::INVALID;
	MarkingAction marking_actions = MarkingAction::INVALID;

	uint32_t hunting = HUNTING_MODE_DISABLED;
	int overlay_buffer_hash_lifetime = -1;
	bool fix_enabled = true;
	bool show_original_enabled = false;
	time_t huntTime = 0;
	bool verbose_overlay = false;
	bool suppress_overlay = false;
	std::set<uint32_t> gVisitedVertexBufferSlotIds;
	int32_t gSelectedVertexBufferSlotId = -1;
	bool gResetSelectedVertexBufferSlotId = false;
	std::unordered_map<uint32_t, unsigned> mVisitedIndexBuffersLastSeenFrame;
	std::unordered_map<uint32_t, unsigned> mVisitedVertexBuffersLastSeenFrame;

	std::set<uint32_t> mVisitedIndexBuffers;		        // std::set is sorted for consistent order while hunting
	uint32_t mSelectedIndexBuffer = static_cast<uint32_t>(-1);
	int mSelectedIndexBufferPos = -1;
	std::set<uint64_t> mSelectedIndexBuffer_VertexShader;		// std::set so that shaders used with an index buffer will be sorted in log when marked
	std::set<uint64_t> mSelectedIndexBuffer_PixelShader;		// std::set so that shaders used with an index buffer will be sorted in log when marked

	std::set<uint32_t> mVisitedVertexBuffers;		        // std::set is sorted for consistent order while hunting
	uint32_t mSelectedVertexBuffer = static_cast<uint32_t>(-1);
	int mSelectedVertexBufferPos = -1;
	std::set<uint64_t> mSelectedVertexBuffer_VertexShader;	// std::set so that shaders used with an index buffer will be sorted in log when marked
	std::set<uint64_t> mSelectedVertexBuffer_PixelShader;		// std::set so that shaders used with an index buffer will be sorted in log when marked

	std::set<uint64_t> mVisitedVertexShaders;					// Only shaders seen since last hunting timeout; std::set for consistent order while hunting
	uint64_t mSelectedVertexShader = static_cast<uint64_t>(-1);				 			// Hash.  -1 now for unselected state. The shader selected using Input object.
	int mSelectedVertexShaderPos = -1;							// -1 for unselected state.
	std::set<uint32_t> mSelectedVertexShader_IndexBuffer;	// std::set so that index buffers used with a shader will be sorted in log when marked
	std::set<uint32_t> mSelectedVertexShader_VertexBuffer;	// std::set so that index buffers used with a shader will be sorted in log when marked

	std::set<uint64_t> mVisitedPixelShaders;					// std::set is sorted for consistent order while hunting
	uint64_t mSelectedPixelShader = static_cast<uint64_t>(-1);							// Hash.  -1 now for unselected state.
	int mSelectedPixelShaderPos = -1;							// -1 for unselected state.
	std::set<uint32_t> mSelectedPixelShader_IndexBuffer;	// std::set so that index buffers used with a shader will be sorted in log when marked
	std::set<uint32_t> mSelectedPixelShader_VertexBuffer;	// std::set so that index buffers used with a shader will be sorted in log when marked
	std::set<uint64_t> mVisitedComputeShaders;
	uint64_t mSelectedComputeShader = static_cast<uint64_t>(-1);
	int mSelectedComputeShaderPos = -1;

	std::set<uint64_t> mVisitedGeometryShaders;
	uint64_t mSelectedGeometryShader = static_cast<uint64_t>(-1);
	int mSelectedGeometryShaderPos = -1;

	std::set<uint64_t> mVisitedDomainShaders;
	uint64_t mSelectedDomainShader = static_cast<uint64_t>(-1);
	int mSelectedDomainShaderPos = -1;

	std::set<uint64_t> mVisitedHullShaders;
	uint64_t mSelectedHullShader = static_cast<uint64_t>(-1);
	int mSelectedHullShaderPos = -1;
	int mSelectedRenderTargetPos = -1;
};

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
	bool track_game_bindings = false;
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

enum class GetResolutionFrom {
	INVALID       = -1,
	SWAP_CHAIN,
	DEPTH_STENCIL,
};
static constexpr xxmi::EnumName_t<const wchar_t *, GetResolutionFrom> GetResolutionFromNames[] = {
	{.name = L"swap_chain", .val = GetResolutionFrom::SWAP_CHAIN},
	{.name = L"depth_stencil", .val = GetResolutionFrom::DEPTH_STENCIL},
	{.name = nullptr, .val = GetResolutionFrom::INVALID} // End of list marker
};

struct ResolutionInfo
{
	int width, height;
	GetResolutionFrom from;

	ResolutionInfo() :
		width(-1),
		height(-1),
		from(GetResolutionFrom::INVALID)
	{}
};

struct RuntimeState
{
	bool SCISSOR_DISABLE = false;
	ResolutionInfo mResolutionInfo{};
	bool constants_run = false;
	bool gForceDetectColorSpace = false;
};

struct ShaderModelCacheEntry {
	std::string shaderModel;
};

// The packed ShaderRegex cache is used only while cache_shaders is on;
// disable_shader_regex_cache then turns it off for diagnostics.
// Reads and writes share this so they cannot disagree:
inline bool shader_regex_cache_enabled(const bool cache_shaders, const bool disable_regex_cache)
{
	return cache_shaders && !disable_regex_cache;
}

struct ShaderState
{
	static constexpr uint64_t DEFAULT_SHADER_CACHE_READ_AHEAD = 128 * 1024;

	wchar_t SHADER_PATH[PATH_CAPACITY]{};
	wchar_t SHADER_CACHE_PATH[PATH_CAPACITY]{};
	int EXPORT_HLSL = 0;		// 0=off, 1=HLSL only, 2=HLSL+OriginalASM, 3= HLSL+OriginalASM+recompiledASM
	bool EXPORT_SHADERS = false;
	bool EXPORT_FIXED = false;
	bool EXPORT_BINARY = false;
	bool CACHE_SHADERS = false;
	uint64_t SHADER_CACHE_READ_AHEAD = DEFAULT_SHADER_CACHE_READ_AHEAD;	// bytes; the ini loader always sets it
	bool DISABLE_REGEX_CACHE = false;
	bool async_shader_regex = false;
	bool DumpUsage = false;
	bool assemble_signature_comments{};
	bool disassemble_undecipherable_custom_data{};
	bool patch_cb_offsets{};
	int recursive_include{};

	std::unordered_map<uint64_t, ShaderModelCacheEntry> mShaderModelCache;
};

struct TimingState
{
	uint64_t ticks_at_launch = 0;
	uint64_t gSystemTickCount = 0;
	float gTime = 0;
	float gFrameTime = 0;
	FPSCounter gFPSCounter{ 0.1f, 1.0f };
	unsigned frame_no = 0;

	void StartFrame(uint64_t system_tick_count);
};

inline void TimingState::StartFrame(const uint64_t system_tick_count)
{
	// The first frame has no previous one to measure from:
	if (gSystemTickCount)
		gFrameTime = (system_tick_count - gSystemTickCount) / 1'000'000.0f;
	gTime = (system_tick_count - ticks_at_launch) / 1'000'000.0f;

	gSystemTickCount = system_tick_count;

	gFPSCounter.Update(system_tick_count);
}

// API-agnostic global state; the backend's Globals derives from it.
struct CoreState
{
	ConfigState config;
	TimingState timing;
	HuntingState hunting;
	ResourceState resources;
	ShaderState shaders;
	FrameAnalysisState analysis;
	RuntimeState runtime;
	xxmi::core::AsyncApplyBudget async_apply_budget;
};

// Defined by the platform layer next to the instance it returns.
CoreState& core_state();

// The API-neutral half of the backend's Globals:
// API-neutral code reaches it through GetRuntimeGlobals() without a backend header.
struct RuntimeGlobals : CoreState
{
	struct ConfigD3D11
	{
		std::vector<xxmi::core::Float4> iniParams;
	} config_d3d11;

	struct RuntimeD3D11
	{
		DecompilerSettings decompiler_settings{};
		xxmi::ScriptProgram present_command_list{};
		xxmi::ScriptProgram post_present_command_list{};
		xxmi::ScriptProgram clear_rtv_command_list{};
		xxmi::ScriptProgram post_clear_rtv_command_list{};
		xxmi::ScriptProgram clear_dsv_command_list{};
		xxmi::ScriptProgram post_clear_dsv_command_list{};
		xxmi::ScriptProgram clear_uav_float_command_list{};
		xxmi::ScriptProgram post_clear_uav_float_command_list{};
		xxmi::ScriptProgram clear_uav_uint_command_list{};
		xxmi::ScriptProgram post_clear_uav_uint_command_list{};
		xxmi::ScriptProgram constants_command_list{};
		xxmi::ScriptProgram post_constants_command_list{};
	} runtime_d3d11;

	RuntimeGlobals()
	{
		shaders.SHADER_PATH[0] = 0;
		shaders.SHADER_CACHE_PATH[0] = 0;

		analysis.ANALYSIS_PATH[0] = 0;
	}
};

// Defined by the backend next to the instance it returns.
RuntimeGlobals& GetRuntimeGlobals();
