#pragma once

#include "Script/Commands/ParseEnvironment.h"
#include "Script/Commands/CommandSpecs.h"
#include "Graphics/DirectX11/D3D11ScriptBackend.h"
#include "Core/Expressions/Expressions.h"
#include "Script/Commands/ArgumentReader.h"

namespace xxmi::d3d11 {

class D3D11ParseEnvironment final : public ParseEnvironment {
public:
	const BackendLimits &Limits() const override;
	void Warn(const std::wstring &message, bool monospace) override;
	void Notice(const std::wstring &message) override;
	void Dire(const std::wstring &message) override;
	void Debug(const std::wstring &message) override;

	const wchar_t *SectionPrefix(const std::wstring &section) const override;

	BackendResource *FindCustomResource(const std::wstring &key) override;
	BackendObject *FindPool(const std::wstring &key) override;
	BackendObject *FindFilter(const std::wstring &key) override;
	BackendObject *FindCustomShader(const std::wstring &key) override;
	const std::wstring &FilterName(const BackendObject &filter) const override;
	bool FilterHasMatchKey(const BackendObject &filter) const override;
	ExplicitCommandListSection *FindExplicitCommandList(const std::wstring &key) override;
	PresetOverride *FindPreset(const std::wstring &key) override;
	BackendObject *FindSound(const std::wstring &key) override;
	bool SoundOverlaps(const BackendObject &sound) const override;
	bool SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const override;
	int *CopiesThisFrame(BackendResource &resource) override;
	int *ExecutionsThisFrame(BackendObject &shader) override;

	bool PoolHasStaticIndex(const BackendObject &pool) const override;
	bool PoolIsFilterIndexed(const BackendObject &pool) const override;
	BackendResource *StaticPoolResource(BackendObject &pool, float index, bool is_assignment) override;
	BackendResource *PoolTemplateResource(BackendObject &pool) override;
	ScriptVariable *StaticPoolVariable(BackendObject &pool, float index, bool is_assignment) override;

	const std::wstring &PoolName(const BackendObject &pool) const override;
	bool PoolPersistsVariables(const BackendObject &pool) const override;
	size_t PoolSize(BackendObject &pool) const override;
	void PropagatePoolFlags(BackendObject &src, BackendObject &dst) override;
	bool PropagatePoolUsage(BackendObject &pool, const ResourceUsageFlags &needed) override;

	void RegisterConditionalBranches(ConditionalBranches &branches) override;
	void DeferBindFlagsPropagation(BackendResource &src, BackendResource &dst) override;
	void FinaliseCommand(ScriptCommand &command) override;
	void NoteCacheReadTarget(const ResourceTargetSpec &spec) override;

	const OperandRegistry *Operands(const char *caller) override;
};

D3D11ParseEnvironment &GetD3D11ParseEnvironment();

}

namespace xxmi::d3d11 {

class D3D11CommandFactory final : public CommandFactory {
public:
	std::unique_ptr<ScriptCommand> CreateResourceCopy(ResourceCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolCopy(PoolCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolVariableOperation(PoolVariableSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateIniParamRangeCopy(IniParamRangeCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateBindPoolVariables(PoolBindingSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFilterPoolStore(FilterPoolStoreSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolSoundStore(PoolSoundSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFilterCopy(FilterCopySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateSlotFilter(SlotFilterSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateSlotRangeCopy(SlotRangeSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePoolRangeCopy(PoolRangeSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateLayoutElement(LayoutElementSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateDraw(DrawSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateStore(StoreSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateStoreAsync(StoreSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateClearView(ClearViewSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateRunCustomShader(RunCustomShaderSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateCheckTextureOverride(CheckTextureOverrideSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePreset(PresetSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFrameAnalysisDump(FrameAnalysisDumpSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateFrameAnalysisOptions(FrameAnalysisOptionsSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateCopyCommandList(CopyCommandListSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreatePlaySound(PlaySoundSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateStopSound(StopSoundSpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateSetSoundProperty(SetSoundPropertySpec &&spec) override;
	std::unique_ptr<ScriptCommand> CreateOverlayDraw(const wchar_t *section) override;
	std::unique_ptr<ScriptCommand> CreateSnapshotInitialTextures() override;
	std::unique_ptr<ScriptCommand> CreateRestoreInitialTextures() override;
	std::unique_ptr<ScriptCommand> CreateElsePlaceholder() override;
};

D3D11CommandFactory &GetD3D11CommandFactory();

}

class ResourceCopyTarget;

using xxmi::CommandListExpression;

using xxmi::SeparatorMode;

class CommandArgumentReader : public xxmi::ArgumentReader
{
public:
	using PeekMode = xxmi::ArgumentReader::PeekMode;

	CommandArgumentReader(const wchar_t* command, const std::wstring& input, const wchar_t* section, const std::wstring* ini_namespace, CommandListScope* scope) :
		ArgumentReader(command, input, section, ini_namespace, scope, xxmi::d3d11::GetD3D11ParseEnvironment())
	{
	}

	bool GetTarget(ResourceCopyTarget* out, bool is_source, PeekMode mode = PeekMode::Token, bool validate = true, bool allow_range = false);
	bool GetExpression(std::unique_ptr<CommandListExpression>* out);
};
