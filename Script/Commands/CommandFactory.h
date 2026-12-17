#pragma once

#include <memory>

#include "../../Core/Commands/ScriptCommand.h"
#include "ClearViewSpecs.h"
#include "CommandListSpecs.h"
#include "DrawSpecs.h"
#include "FilterSpecs.h"
#include "FrameAnalysisSpecs.h"
#include "LayoutSpecs.h"
#include "OverrideSpecs.h"
#include "PoolSpecs.h"
#include "RangeSpecs.h"
#include "ResourceCopySpec.h"
#include "RunShaderSpecs.h"
#include "SoundSpecs.h"
#include "StoreSpecs.h"

namespace xxmi {

// Creates the backend command objects that parsers produce, one Create<Kind> method per command kind.
// Each takes over what its spec holds.
class CommandFactory {
public:
	virtual ~CommandFactory() = default;

	virtual std::unique_ptr<ScriptCommand> CreateResourceCopy(ResourceCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolCopy(PoolCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolVariableOperation(PoolVariableSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateBindPoolVariables(PoolBindingSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFilterCopy(FilterCopySpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSlotFilter(SlotFilterSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSlotRangeCopy(SlotRangeSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePoolRangeCopy(PoolRangeSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateLayoutElement(LayoutElementSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateDraw(DrawSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateStore(StoreSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateClearView(ClearViewSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateRunCustomShader(RunCustomShaderSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateCheckTextureOverride(CheckTextureOverrideSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePreset(PresetSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFrameAnalysisDump(FrameAnalysisDumpSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateFrameAnalysisOptions(FrameAnalysisOptionsSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateCopyCommandList(CopyCommandListSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreatePlaySound(PlaySoundSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateStopSound(StopSoundSpec &&spec) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateOverlayDraw(const wchar_t *section) = 0;
	virtual std::unique_ptr<ScriptCommand> CreateSnapshotInitialTextures() = 0;
	virtual std::unique_ptr<ScriptCommand> CreateRestoreInitialTextures() = 0;
	// Stands for an "else" until the matching "endif" closes the branches.
	virtual std::unique_ptr<ScriptCommand> CreateElsePlaceholder() = 0;
};

}
