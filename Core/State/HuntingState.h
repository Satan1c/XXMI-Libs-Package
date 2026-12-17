#pragma once

#include <cstdint>
#include <ctime>
#include <set>
#include <unordered_map>
#include "../../Graphics/Common/EnumName.h"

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
