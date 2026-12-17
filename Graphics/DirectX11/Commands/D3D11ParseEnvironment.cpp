#include "D3D11ParseEnvironment.h"

#include <d3d11_1.h>

#include "../IniHandler.h"
#include "CommandList.h"
#include "D3D11Operands.h"
#include "../../../Core/Overrides/PresetOverride.h"
#include "SoundLookup.h"
#include "Core/Logging/log.h"

namespace xxmi::d3d11 {

const BackendLimits &D3D11ParseEnvironment::Limits() const
{
	static constexpr BackendLimits limits = {
		D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,
		D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT,
		D3D11_SO_STREAM_COUNT,
		D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT,
		D3D11_1_UAV_SLOT_COUNT,
		D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT,
	};
	return limits;
}

void D3D11ParseEnvironment::Warn(const std::wstring &message, const bool monospace)
{
	LogOverlayW(monospace ? LOG_WARNING_MONOSPACE : LOG_WARNING, L"%ls", message.c_str());
}

void D3D11ParseEnvironment::Notice(const std::wstring &message)
{
	LogOverlayW(LOG_NOTICE, L"%ls", message.c_str());
}

void D3D11ParseEnvironment::Dire(const std::wstring &message)
{
	LogOverlayW(LOG_DIRE, L"%ls", message.c_str());
}

void D3D11ParseEnvironment::Debug(const std::wstring &message)
{
	LogDebugW(L"%ls", message.c_str());
}

const wchar_t *D3D11ParseEnvironment::SectionPrefix(const std::wstring &section) const
{
	return ::SectionPrefix(section.c_str());
}

BackendResource *D3D11ParseEnvironment::FindCustomResource(const std::wstring &key)
{
	auto resource = customResources.find(key);
	return resource != customResources.end() ? &resource->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindPool(const std::wstring &key)
{
	auto pool = customResourcePools.find(key);
	return pool != customResourcePools.end() ? &pool->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindFilter(const std::wstring &key)
{
	auto filter = resourceFilters.find(key);
	return filter != resourceFilters.end() ? &filter->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindCustomShader(const std::wstring &key)
{
	auto shader = customShaders.find(key);
	return shader != customShaders.end() ? &shader->second : nullptr;
}

const std::wstring &D3D11ParseEnvironment::FilterName(const BackendObject &filter) const
{
	return static_cast<const ResourceFilter &>(filter).name;
}

ExplicitCommandListSection *D3D11ParseEnvironment::FindExplicitCommandList(const std::wstring &key)
{
	auto section = explicitCommandListSections.find(key);
	return section != explicitCommandListSections.end() ? &section->second : nullptr;
}

PresetOverride *D3D11ParseEnvironment::FindPreset(const std::wstring &key)
{
	auto preset = presetOverrides.find(key);
	return preset != presetOverrides.end() ? &preset->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindSound(const std::wstring &key)
{
	return FindSoundByKey(key);
}

bool D3D11ParseEnvironment::SoundOverlaps(const BackendObject &sound) const
{
	return SoundOverlaps(sound);
}

void D3D11ParseEnvironment::RegisterConditionalBranches(ConditionalBranches &branches)
{
	::RegisterConditionalBranches(branches);
}

bool D3D11ParseEnvironment::SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const
{
	return get_section_namespace(section, ini_namespace);
}

int *D3D11ParseEnvironment::CopiesThisFrame(BackendResource &resource)
{
	return &static_cast<CustomResource &>(resource).copies_this_frame;
}

int *D3D11ParseEnvironment::ExecutionsThisFrame(BackendObject &shader)
{
	return &static_cast<CustomShader &>(shader).executions_this_frame;
}

bool D3D11ParseEnvironment::PoolHasStaticIndex(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).index_type == PoolIndexType::STATIC;
}

BackendResource *D3D11ParseEnvironment::StaticPoolResource(BackendObject &pool, const float index, const bool is_assignment)
{
	return static_cast<CustomResourcePool &>(pool).GetResource(index, false, false, is_assignment);
}

BackendResource *D3D11ParseEnvironment::PoolTemplateResource(BackendObject &pool)
{
	return static_cast<CustomResourcePool &>(pool).GetResource(FLT_MAX, true, false, false);
}

ScriptVariable *D3D11ParseEnvironment::StaticPoolVariable(BackendObject &pool, const float index, const bool is_assignment)
{
	return static_cast<CustomResourcePool &>(pool).GetVariable(index, false, false, is_assignment);
}

const std::wstring &D3D11ParseEnvironment::PoolName(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).name;
}

bool D3D11ParseEnvironment::PoolPersistsVariables(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).variable_template->flags & VariableFlags::PERSIST;
}

void D3D11ParseEnvironment::PropagatePoolFlags(BackendObject &src, BackendObject &dst)
{
	const CustomResource *destination = static_cast<CustomResourcePool &>(dst).resource_template;

	static_cast<CustomResourcePool &>(src).PropagateFlags(destination->bind_flags, destination->misc_flags);
}

bool D3D11ParseEnvironment::PropagatePoolUsage(BackendObject &pool, const ResourceUsageFlags &needed)
{
	return static_cast<CustomResourcePool &>(pool).PropagateFlags((D3D11_BIND_FLAG)needed.bind, (D3D11_RESOURCE_MISC_FLAG)needed.misc);
}

void D3D11ParseEnvironment::DeferBindFlagsPropagation(BackendResource &src, BackendResource &dst)
{
	::DeferBindFlagsPropagation(static_cast<CustomResource *>(&src), static_cast<CustomResource *>(&dst));
}

void D3D11ParseEnvironment::FinaliseCommand(ScriptCommand &command)
{
	if (auto *d3d11_command = dynamic_cast<D3D11ScriptCommand *>(&command))
		d3d11_command->finalise();
}

void D3D11ParseEnvironment::NoteCacheReadTarget(const ResourceTargetSpec &spec)
{
	::NoteCacheReadTarget(spec);
}

const OperandRegistry *D3D11ParseEnvironment::Operands(const char *caller)
{
	return GetExpressionOperands(caller);
}

D3D11ParseEnvironment &GetD3D11ParseEnvironment()
{
	static D3D11ParseEnvironment environment;
	return environment;
}

}
