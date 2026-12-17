#pragma once

#include "../../../Script/Commands/ParseEnvironment.h"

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
	ExplicitCommandListSection *FindExplicitCommandList(const std::wstring &key) override;
	PresetOverride *FindPreset(const std::wstring &key) override;
	BackendObject *FindSound(const std::wstring &key) override;
	bool SoundOverlaps(const BackendObject &sound) const override;
	bool SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const override;
	int *CopiesThisFrame(BackendResource &resource) override;
	int *ExecutionsThisFrame(BackendObject &shader) override;

	bool PoolHasStaticIndex(const BackendObject &pool) const override;
	BackendResource *StaticPoolResource(BackendObject &pool, float index, bool is_assignment) override;
	BackendResource *PoolTemplateResource(BackendObject &pool) override;
	ScriptVariable *StaticPoolVariable(BackendObject &pool, float index, bool is_assignment) override;

	const std::wstring &PoolName(const BackendObject &pool) const override;
	bool PoolPersistsVariables(const BackendObject &pool) const override;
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
