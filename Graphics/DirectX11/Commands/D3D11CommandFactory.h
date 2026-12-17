#pragma once

#include "../../../Script/Commands/CommandFactory.h"

namespace xxmi::d3d11 {

class D3D11CommandFactory final : public CommandFactory {
public:
	std::unique_ptr<ScriptCommand> CreateResourceCopy(ResourceCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolCopy(PoolCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolVariableOperation(PoolVariableSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateBindPoolVariables(PoolBindingSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFilterCopy(FilterCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateSlotFilter(SlotFilterSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateSlotRangeCopy(SlotRangeSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolRangeCopy(PoolRangeSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateLayoutElement(LayoutElementSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateDraw(DrawSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateStore(StoreSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateClearView(ClearViewSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateRunCustomShader(RunCustomShaderSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateCheckTextureOverride(CheckTextureOverrideSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePreset(PresetSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFrameAnalysisDump(FrameAnalysisDumpSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFrameAnalysisOptions(FrameAnalysisOptionsSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateCopyCommandList(CopyCommandListSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePlaySound(PlaySoundSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateStopSound(StopSoundSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateOverlayDraw(const wchar_t *section) override;
	std::unique_ptr<ScriptCommand> CreateSnapshotInitialTextures() override;
	std::unique_ptr<ScriptCommand> CreateRestoreInitialTextures() override;
	std::unique_ptr<ScriptCommand> CreateElsePlaceholder() override;
};

D3D11CommandFactory &GetD3D11CommandFactory();

}
