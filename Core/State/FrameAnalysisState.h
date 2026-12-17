#pragma once

#include <unordered_set>
#include "../../Graphics/Common/EnumName.h"
#include "PathCapacity.h"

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
