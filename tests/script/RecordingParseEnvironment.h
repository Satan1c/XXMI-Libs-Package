#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Core/Commands/ScriptCommands.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Overrides/Overrides.h"
#include "Script/Commands/ParseEnvironment.h"

struct RecordedWarning {
	std::wstring message;
	bool monospace;
};

class FakeBackendObject : public xxmi::BackendObject {
public:
	std::wstring name;
	int executions_this_frame = 0;
	// What FilterHasMatchKey reports when this object is a filter:
	bool match_key = true;
};

class FakeResource : public xxmi::BackendResource {
public:
	std::wstring name;
	int copies_this_frame = 0;
	xxmi::ResourceUsageFlags flags;
	std::vector<xxmi::ResourceUsageFlags> requested;

	xxmi::ResourceUsageFlags UsageFlags() const override { return flags; }
	const std::wstring &Name() const override { return name; }
	bool AddUsageFlags(const xxmi::ResourceUsageFlags &extra) override
	{
		requested.push_back(extra);
		return xxmi::MergeUsageFlags(flags, extra) == xxmi::UsageFlagsResult::ADDED;
	}
};

// The only variables the fake registry resolves:
// any other "$name" fails to parse, which is how a test makes an expression unparsable.
inline std::shared_ptr<xxmi::OperandNode> ResolveFakeVariable(const std::wstring &token, const xxmi::OperandLookupScope &)
{
	static const std::map<std::wstring, float> variables = {{L"$x", 2.0f}, {L"$i", 3.0f}, {L"$offset", 10.0f},
			{L"$a", 1.0f}, {L"$b", 2.0f}, {L"$c", 3.0f}, {L"$d", 4.0f}, {L"$v", 4.0f}};

	const auto it = variables.find(token);
	if (it == variables.end())
		return nullptr;

	return std::make_shared<xxmi::ConstantNode>(it->second);
}

// Stands for the pool variables the compound assignment tests write to.
inline std::shared_ptr<xxmi::OperandNode> ResolveFakePoolVariable(const std::wstring &token, const xxmi::OperandLookupScope &)
{
	if (token != L"$poolfoo[$i]" && token != L"$poolfoo[0]")
		return nullptr;

	return std::make_shared<xxmi::ConstantNode>(5.0f);
}

// Stands for a keyword that starts with "null", for the pool reset tests.
inline std::shared_ptr<xxmi::OperandNode> MakeFakeKeyword(const uint32_t kind)
{
	return std::make_shared<xxmi::ConstantNode>(static_cast<float>(kind));
}

inline float EvaluateParsed(xxmi::Expression &expression)
{
	float value = 0;

	static_cast<xxmi::CommandListExpression &>(expression).static_evaluate(&value, true);

	return value;
}

struct DeferredFlagsCall {
	xxmi::BackendResource *src;
	xxmi::BackendResource *dst;
};

struct StaticPoolCall {
	float index;
	bool is_assignment;
};

// Stands in for the backend: sections are looked up in plain maps, and every call a parser makes is recorded.
class RecordingParseEnvironment : public xxmi::ParseEnvironment {
public:
	std::vector<RecordedWarning> warnings;
	std::vector<std::wstring> notices;
	std::vector<std::wstring> dires;
	std::vector<std::wstring> debug_lines;

	std::map<std::wstring, FakeResource> resources;
	std::map<std::wstring, FakeBackendObject> pools;
	std::map<std::wstring, FakeBackendObject> filters;
	std::map<std::wstring, FakeBackendObject> shaders;
	std::set<std::wstring> static_pools;
	std::set<std::wstring> filter_pools;
	std::map<std::wstring, xxmi::ExplicitCommandListSection> command_lists;
	std::map<std::wstring, xxmi::PresetOverride> presets;
	std::map<std::wstring, FakeBackendObject> sounds;
	std::set<std::wstring> overlapping_sounds;
	std::vector<xxmi::ConditionalBranches *> registered_branches;
	std::map<std::wstring, std::wstring> section_namespaces;

	std::vector<StaticPoolCall> static_resource_calls;
	std::vector<StaticPoolCall> static_variable_calls;
	std::vector<xxmi::ResourceTargetSpec> cache_read_notes;
	std::vector<xxmi::ScriptCommand *> finalised_commands;
	std::vector<std::wstring> finalised_ini_lines;

	FakeResource static_resource;
	FakeResource pool_template;
	bool pool_has_template = true;
	std::vector<DeferredFlagsCall> deferred_flags;
	std::set<std::wstring> persistent_pools;
	size_t pool_size = 1024;
	std::vector<std::wstring> propagated_pools;
	std::vector<xxmi::ResourceUsageFlags> pool_usage_requests;
	bool pool_accepts_usage = true;
	xxmi::OperandRegistry operands;
	bool operands_registered = true;
	xxmi::ScriptVariable static_variable{L"$pooled", 0, xxmi::VariableFlags::NONE};

	RecordingParseEnvironment()
	{
		operands.add_resolver(xxmi::OperandStage::Variable, ResolveFakeVariable);
		operands.add_resolver(xxmi::OperandStage::Target, ResolveFakePoolVariable);
		operands.add_keyword(L"nullx", MakeFakeKeyword, 7);
	}

	const xxmi::BackendLimits &Limits() const override
	{
		static constexpr xxmi::BackendLimits limits = {8, 32, 4, 128, 64, 15};
		return limits;
	}
	void Warn(const std::wstring &message, const bool monospace) override { warnings.push_back({message, monospace}); }
	void Notice(const std::wstring &message) override { notices.push_back(message); }
	void Dire(const std::wstring &message) override { dires.push_back(message); }
	void Debug(const std::wstring &message) override { debug_lines.push_back(message); }

	const wchar_t *SectionPrefix(const std::wstring &section) const override
	{
		if (section.rfind(L"resource", 0) == 0)
			return L"resource";
		if (section.rfind(L"pool", 0) == 0)
			return L"pool";
		if (section.rfind(L"filter", 0) == 0)
			return L"filter";
		if (section.rfind(L"customshader", 0) == 0)
			return L"customshader";
		if (section.rfind(L"commandlist", 0) == 0)
			return L"commandlist";
		if (section.rfind(L"preset", 0) == 0)
			return L"preset";
		if (section.rfind(L"sound", 0) == 0)
			return L"sound";
		return nullptr;
	}

	xxmi::BackendResource *FindCustomResource(const std::wstring &key) override { return Find(resources, key); }
	xxmi::BackendObject *FindPool(const std::wstring &key) override { return Find(pools, key); }
	xxmi::BackendObject *FindFilter(const std::wstring &key) override { return Find(filters, key); }
	xxmi::BackendObject *FindCustomShader(const std::wstring &key) override { return Find(shaders, key); }
	const std::wstring &FilterName(const xxmi::BackendObject &filter) const override
	{
		return static_cast<const FakeBackendObject &>(filter).name;
	}
	bool FilterHasMatchKey(const xxmi::BackendObject &filter) const override
	{
		return static_cast<const FakeBackendObject &>(filter).match_key;
	}
	xxmi::ExplicitCommandListSection *FindExplicitCommandList(const std::wstring &key) override { return Find(command_lists, key); }
	xxmi::PresetOverride *FindPreset(const std::wstring &key) override { return Find(presets, key); }
	xxmi::BackendObject *FindSound(const std::wstring &key) override { return Find(sounds, key); }
	bool SoundOverlaps(const xxmi::BackendObject &sound) const override
	{
		return overlapping_sounds.count(static_cast<const FakeBackendObject &>(sound).name) != 0;
	}
	void RegisterConditionalBranches(xxmi::ConditionalBranches &branches) override { registered_branches.push_back(&branches); }
	bool SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const override
	{
		const auto it = section_namespaces.find(section);
		if (it == section_namespaces.end())
			return false;

		*ini_namespace = it->second;
		return true;
	}
	int *CopiesThisFrame(xxmi::BackendResource &resource) override { return &static_cast<FakeResource &>(resource).copies_this_frame; }
	int *ExecutionsThisFrame(xxmi::BackendObject &shader) override
	{
		return &static_cast<FakeBackendObject &>(shader).executions_this_frame;
	}

	bool PoolHasStaticIndex(const xxmi::BackendObject &pool) const override
	{
		for (const auto &entry : pools)
			if (&entry.second == &pool)
				return static_pools.contains(entry.first);
		return false;
	}
	bool PoolIsFilterIndexed(const xxmi::BackendObject &pool) const override
	{
		for (const auto &entry : pools)
			if (&entry.second == &pool)
				return filter_pools.contains(entry.first);
		return false;
	}
	xxmi::BackendResource *StaticPoolResource(xxmi::BackendObject &, const float index, const bool is_assignment) override
	{
		static_resource_calls.push_back({index, is_assignment});
		return &static_resource;
	}
	xxmi::BackendResource *PoolTemplateResource(xxmi::BackendObject &) override
	{
		return pool_has_template ? &pool_template : nullptr;
	}
	xxmi::ScriptVariable *StaticPoolVariable(xxmi::BackendObject &, const float index, const bool is_assignment) override
	{
		static_variable_calls.push_back({index, is_assignment});
		return &static_variable;
	}

	const std::wstring &PoolName(const xxmi::BackendObject &pool) const override
	{
		return static_cast<const FakeBackendObject &>(pool).name;
	}
	bool PoolPersistsVariables(const xxmi::BackendObject &pool) const override
	{
		return persistent_pools.count(PoolName(pool)) != 0;
	}
	size_t PoolSize(xxmi::BackendObject &) const override { return pool_size; }
	void PropagatePoolFlags(xxmi::BackendObject &src, xxmi::BackendObject &) override
	{
		propagated_pools.push_back(PoolName(src));
	}
	bool PropagatePoolUsage(xxmi::BackendObject &pool, const xxmi::ResourceUsageFlags &needed) override
	{
		propagated_pools.push_back(PoolName(pool));
		pool_usage_requests.push_back(needed);
		return pool_accepts_usage;
	}

	void DeferBindFlagsPropagation(xxmi::BackendResource &src, xxmi::BackendResource &dst) override
	{
		deferred_flags.push_back({&src, &dst});
	}

	void FinaliseCommand(xxmi::ScriptCommand &command) override
	{
		finalised_commands.push_back(&command);
		finalised_ini_lines.push_back(command.ini_line);
	}

	void NoteCacheReadTarget(const xxmi::ResourceTargetSpec &spec) override { cache_read_notes.push_back(spec); }

	const xxmi::OperandRegistry *Operands(const char *) override { return operands_registered ? &operands : nullptr; }

private:
	template <typename Fake>
	static Fake *Find(std::map<std::wstring, Fake> &table, const std::wstring &key)
	{
		const auto it = table.find(key);
		return it == table.end() ? nullptr : &it->second;
	}
};
