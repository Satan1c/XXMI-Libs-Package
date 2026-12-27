#pragma once

#include "Common/EnumName.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Commands/TargetSpecs.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include "Core/Expressions/Expressions.h"
#include "Core/State/CoreState.h"
#include "Script/Ini/ResourceDesc.h"
#include "Core/Variables/Variables.h"
#include "Core/Commands/ScriptCommand.h"

namespace xxmi {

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

	// This one currently depends on device support for resolving the given texture format
	// (D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE), and currently has no fallback,
	// so we can't rely on it - don't encourage people to use it and don't document it.
	// TODO: Implement a fallback using a shader to resolve any unsupported formats.
	{L"resolve_msaa", ResourceCopyOptions::RESOLVE_MSAA},

	{nullptr, ResourceCopyOptions::INVALID} // End of list marker
};
// TODO: Add support for more behaviour modifiers, here's a few ideas
// off the top of my head - I don't intend to implement all these unless we have a proven need for them or maybe if they are trivial and have real potential to be useful later.
// For now they are just food for thought:
//
// view_format= - override DXGI Format when creating a view
// if_dest_is_null - only perform the operation if the destination is not currently assigned
//
// if_dest_is_compatible - only perform the operation if the destination exists, and is compatible with the source
//
// if_dest_is_null_or_incompatible - only perform the operation if the destination is not currently assigned, or is incompatible
//
// copy_subresource_region=... - Use copy_subresource_region instead of copy_resource
// mip_map, array, etc. - create a view that exposes only part of the resource
//
// overwrite - instead of creating a new resource for a copy operation, overwrite the resource already assigned to the destination (if it exists and is compatible)

// A resource copy as the ini wrote it: the two targets and the options between them.
struct ResourceCopySpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

}

namespace xxmi {

// FilterFoo = null, or FilterFoo = ref FilterBar.
struct FilterCopySpec {
	ParsedFilterTarget dst;
	ParsedFilterTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

// ps-t[FilterFoo] = ref ResourceBar: the destination slot is chosen at run time by the filter.
struct SlotFilterSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

}

namespace xxmi {

// "clear = ResourceFoo 1.0 0.5 0.0 1.0", "clear = oD depth stencil 1 0" and the other clear forms.
struct ClearViewSpec {
	ParsedResourceTarget target;

	float depth_value = 0;
	uint8_t stencil_value = 0;

	// With neither of depth and stencil set, a depth stencil view clears both.
	bool clear_depth = false;
	bool clear_stencil = false;

	// The colour as floats for render targets and UAVs that clear as floats,
	// and as integers for the UAVs that do not, when the values looked like integers or "int" was given.
	std::array<float, 4> float_values{};
	std::array<unsigned, 4> uint_values{};
	bool clear_uav_uint = false;
};

}

namespace xxmi {

struct ExplicitCommandListSection;

// "CommandListFoo = CommandListBar":
// replaces the commands of dst with those of src, or with none when src is null.
struct CopyCommandListSpec {
	ExplicitCommandListSection *src = nullptr;
	ExplicitCommandListSection *dst = nullptr;
};

}

namespace xxmi {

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

inline constexpr size_t kMaxDrawArguments = 5;

// "draw = 3, 0", "dispatchindirect = ResourceArgs, 16" and the other draw and dispatch keys.
struct DrawSpec {
	DrawCommandType type = DrawCommandType::INVALID;
	std::wstring section;

	// The first arguments are set, as many as the type takes:
	std::array<std::unique_ptr<Expression>, kMaxDrawArguments> args;
	std::optional<ParsedResourceTarget> indirect_buffer;
};

}

namespace xxmi {

// "analyse_options = dump_rt jps": changes the options of the frame analysis in progress.
struct FrameAnalysisOptionsSpec {
	FrameAnalysisOptions options = FrameAnalysisOptions::INVALID;
};

// "dump = dump_rt ps-t0": dumps one resource, named in the files after the section and the target as written.
struct FrameAnalysisDumpSpec {
	ParsedResourceTarget target;
	std::wstring target_name;
	FrameAnalysisOptions options = FrameAnalysisOptions::INVALID;
};

}

namespace xxmi {

// What a layout element override leaves alone.
inline constexpr unsigned kLayoutValueUnchanged = UINT32_MAX;

// vb0->ElementFormat(BLENDINDICES, 0) = R16G16B16A16_FLOAT, or vb0->ElementOffset(...) = 8.
// The semantic index stays in dst's member arguments, as it is evaluated at run time.
struct LayoutElementSpec {
	ParsedResourceTarget dst;
	std::string semantic_name;
	unsigned input_slot = 0;
	DxgiFormatCode format = 0;
	unsigned aligned_byte_offset = kLayoutValueUnchanged;
};

}

namespace xxmi {

class PresetOverride;

// "checktextureoverride = ps-t0": runs the command lists of the texture override the target resolves to.
struct CheckTextureOverrideSpec {
	ParsedResourceTarget target;
	// With an explicit list the pre and post lists of the override run together.
	bool run_pre_and_post_together = false;
};

// "preset = PresetFoo" and "exclude_preset = PresetFoo".
struct PresetSpec {
	PresetOverride *preset = nullptr;
	bool exclude = false;
};

}

namespace xxmi {

// Pool = ref PoolOther, or Pool = null in one of its forms.
struct PoolCopySpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

// Pool[Filter.Name] = ref Resource.Name, or null to remove the entry.
// The pool keeps a link to the resource, so nothing is loaded until the pool matches.
struct FilterPoolStoreSpec {
	ParsedResourceTarget dst;
	BackendResource *resource = nullptr;
};

// Pool[0] = SoundFoo, or every element for Pool[*], or an entry for Pool[Filter.Name].
struct PoolSoundSpec {
	ParsedResourceTarget dst;
	BackendObject *sound = nullptr;
};

// $Pool[0] = expression, or every variable of the pool for $Pool[*], or a range for $Pool[$a:$b].
// $PoolFoo[$a:$b] = $PoolBar[$c:$d] has a source and no expression.
// $PoolFoo[0] = null has neither and stores the pool's declared default.
struct PoolVariableSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	std::unique_ptr<Expression> expression;
	// Set for a compound assignment to a dynamic index, where expression is only the right hand side.
	std::shared_ptr<OperatorNode> compound_operator;
};

// param[$a:$b] = $PoolFoo[$c:$d]: one pool variable per index of the target.
struct IniParamRangeCopySpec {
	IndexedIniParam target;
	ParsedResourceTarget src;
};

// ps-t0 = $Pool: the whole variable pool as one shader buffer.
struct PoolBindingSpec {
	ParsedResourceTarget dst;
	BackendObject *pool = nullptr;
};

}

namespace xxmi {

// ps-t[$a:$b] = ref PoolFoo[$c:$d], or the pool range on the left and the slot range on the right.
struct SlotRangeSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

// PoolFoo[$a:$b] = ref PoolBar[$c:$d].
struct PoolRangeSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

}

namespace xxmi {

// "run = CustomShaderFoo": the shader is the backend's own object, which parsers hold without looking inside.
struct RunCustomShaderSpec {
	BackendObject *shader = nullptr;
};

}

namespace xxmi {

// "play = SoundFoo" or "play = SoundFoo, <expression>": the sound is the backend's own object.
struct PlaySoundSpec {
	ParsedSoundTarget target;
	// Empty unless the line gave a start offset in milliseconds.
	std::unique_ptr<Expression> start_ms;
};

// "stop = SoundFoo"
struct StopSoundSpec {
	ParsedSoundTarget target;
};

// "SoundFoo->volume = <expression>", for a property that SettableSoundRange gives a range.
struct SetSoundPropertySpec {
	ParsedSoundTarget target;
	SoundProperty property = SoundProperty::INVALID;
	std::unique_ptr<Expression> value;
	// Set for a compound assignment, where value is only the right hand side.
	std::shared_ptr<OperatorNode> compound_operator;
};

}

namespace xxmi {

// "store = $var, ResourceBuffer, offset": reads one value out of a buffer into a variable or a pool variable,
// or as many consecutive values as a pool variable range holds. "store_async" takes the same arguments.
struct StoreSpec {
	std::wstring section;

	// Exactly one of the two destinations is set:
	ScriptVariable *variable = nullptr;
	std::optional<ParsedResourceTarget> pool_variable;

	ParsedResourceTarget source;
	std::unique_ptr<Expression> offset;
};

}

namespace xxmi {

// Creates the backend command objects that parsers produce, one Create<Kind> method per command kind.
// Each takes over what its spec holds.
class CommandFactory {
public:
	virtual ~CommandFactory() = default;

	virtual std::unique_ptr<ScriptCommand> CreateResourceCopy(ResourceCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolCopy(PoolCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolVariableOperation(PoolVariableSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateIniParamRangeCopy(IniParamRangeCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateBindPoolVariables(PoolBindingSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFilterPoolStore(FilterPoolStoreSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolSoundStore(PoolSoundSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFilterCopy(FilterCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSlotFilter(SlotFilterSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSlotRangeCopy(SlotRangeSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolRangeCopy(PoolRangeSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateLayoutElement(LayoutElementSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateDraw(DrawSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateStore(StoreSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateStoreAsync(StoreSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateClearView(ClearViewSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateRunCustomShader(RunCustomShaderSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateCheckTextureOverride(CheckTextureOverrideSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePreset(PresetSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFrameAnalysisDump(FrameAnalysisDumpSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFrameAnalysisOptions(FrameAnalysisOptionsSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateCopyCommandList(CopyCommandListSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePlaySound(PlaySoundSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateStopSound(StopSoundSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSetSoundProperty(SetSoundPropertySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateOverlayDraw(const wchar_t *section) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSnapshotInitialTextures() = 0;
	virtual std::unique_ptr<ScriptCommand> CreateRestoreInitialTextures() = 0;
	// Stands for an "else" until the matching "endif" closes the branches.
	virtual std::unique_ptr<ScriptCommand> CreateElsePlaceholder() = 0;
};

}
