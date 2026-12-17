#include "SlotParse.h"

#include "FilterSpecs.h"
#include "RangeSpecs.h"
#include "SectionWarning.h"
#include "TargetUsage.h"

using std::wstring;

namespace xxmi {

namespace {

ResourceCopyOptions DefaultSlotFilterOption(ResourceCopyTargetType src_type)
{
	switch (src_type)
	{
	case ResourceCopyTargetType::SHADER_RESOURCE:
	case ResourceCopyTargetType::CUSTOM_RESOURCE:
	case ResourceCopyTargetType::INI_PARAMS:
	case ResourceCopyTargetType::CURSOR_MASK:
	case ResourceCopyTargetType::CURSOR_COLOR:
		return ResourceCopyOptions::REFERENCE;

	default:
		return ResourceCopyOptions::COPY;
	}
}

// A referenced custom resource must support SRV binding.
bool CanReferenceAsShaderResource(const wchar_t *section, const wstring *ini_namespace,
		const ParsedResourceTarget &dst, const ParsedResourceTarget &src, ParseEnvironment &environment)
{
	BackendResource *source = CustomResourceOf(src, environment);
	if (!source)
		return false;

	ResourceUsageFlags needed;
	if (!UsageNeededBy(dst, environment, &needed))
		return false;

	if (source->AddUsageFlags(needed))
		return true;

	WarnAtSection(environment, L"Cannot reference `" + source->Name() + L"` as a shader resource; use the `copy` option instead",
			section, ini_namespace);

	return false;
}

bool SlotRangeSidesFit(const wchar_t *section, const wstring *ini_namespace, bool bind,
		const ParsedResourceTarget &dst, const ParsedResourceTarget &src, ParseEnvironment &environment)
{
	const ParsedResourceTarget &other = bind ? src : dst;
	bool other_is_pool = other.spec.type == ResourceCopyTargetType::POOL;

	if (bind) {
		// ps-t[$a:$b] = ref PoolFoo[$c:$d] | ref ResourceFoo | null
		bool src_ok = other_is_pool
			|| (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE && src.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE)
			|| src.spec.type == ResourceCopyTargetType::EMPTY;
		if (!src_ok) {
			WarnAtSection(environment, L"Slot range destination needs a pool, custom resource or null source", section, ini_namespace);
			return false;
		}
	} else if (!other_is_pool) {
		// PoolFoo[$c:$d] = ref ps-t[$a:$b]
		WarnAtSection(environment, L"Slot range source needs a pool destination", section, ini_namespace);
		return false;
	}

	// Each side states its own bounds, so that a range is visible in the ini
	// line without reading the other side of the assignment:
	if (other_is_pool && other.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::POOL_RANGE) {
		WarnAtSection(environment, L"A pool opposite a slot range needs explicit bounds", section, ini_namespace);
		return false;
	}

	return true;
}

bool AddFlagsToRangeSource(const ParsedResourceTarget &src, const ResourceUsageFlags &needed, ParseEnvironment &environment)
{
	if (src.spec.type == ResourceCopyTargetType::POOL)
		return src.pool && environment.PropagatePoolUsage(*src.pool, needed);

	BackendResource *source = CustomResourceOf(src, environment);

	return source && source->AddUsageFlags(needed);
}

// Same parse time bind flag propagation as a plain resource copy.
bool CanReferenceInSlotRange(const wchar_t *section, const wstring *ini_namespace, const ParsedResourceTarget &dst,
		const ParsedResourceTarget &src, ParseEnvironment &environment)
{
	ResourceUsageFlags needed;

	if (UsageNeededBy(dst, environment, &needed) && AddFlagsToRangeSource(src, needed, environment))
		return true;

	WarnAtSection(environment, L"Slot range source has incompatible bind flags", section, ini_namespace);

	return false;
}

// The source pool takes on the flags the destination pool needs, now and for what is parsed later.
bool CanReferencePoolRange(const wchar_t *section, const wstring *ini_namespace, const ParsedResourceTarget &dst,
		const ParsedResourceTarget &src, ParseEnvironment &environment)
{
	if (!src.pool || !dst.pool)
		return false;

	BackendResource *from = environment.PoolTemplateResource(*src.pool);
	BackendResource *to = environment.PoolTemplateResource(*dst.pool);
	if (!from || !to)
		return false;

	if (!environment.PropagatePoolUsage(*src.pool, to->UsageFlags())) {
		WarnAtSection(environment, L"Pool range source has incompatible bind flags", section, ini_namespace);
		return false;
	}

	environment.DeferBindFlagsPropagation(*from, *to);

	return true;
}

}

std::unique_ptr<ScriptCommand> ParseSlotFilterOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	if (dst.spec.shader_type != L'p' || dst.spec.type != ResourceCopyTargetType::SHADER_RESOURCE)
	{
		WarnAtSection(environment, L"Work in progress - slot filtering is only supported for ps-t slots", section, ini_namespace);
		return nullptr;
	}

	// Configure the destination as a pixel-shader SRV.
	// Its slot is selected dynamically when the matching textures are overridden.
	dst.spec.evaluation_mode = ResourceCopyTargetEvaluationMode::RESOURCE;
	dst.spec.max_slot = environment.Limits().shader_resources;

	if (!(options & ResourceCopyOptions::COPY_TYPE_MASK))
		options |= DefaultSlotFilterOption(src.spec.type);

	if (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE && (options & ResourceCopyOptions::REFERENCE)
			&& !CanReferenceAsShaderResource(section, ini_namespace, dst, src, environment))
		return nullptr;

	SlotFilterSpec spec;
	spec.dst = std::move(dst);
	spec.src = std::move(src);
	spec.options = options;

	return factory.CreateSlotFilter(std::move(spec));
}

std::unique_ptr<ScriptCommand> ParseSlotRangeOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	bool bind = dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;

	if (!SlotRangeSidesFit(section, ini_namespace, bind, dst, src, environment))
		return nullptr;

	// Same defaults as a plain resource copy: binding a custom
	// resource is a reference, fetching into one is a full copy.
	if (!(options & ResourceCopyOptions::COPY_TYPE_MASK))
		options |= bind ? ResourceCopyOptions::REFERENCE : ResourceCopyOptions::COPY;

	if (bind && src.spec.type != ResourceCopyTargetType::EMPTY && (options & ResourceCopyOptions::REFERENCE)
			&& !CanReferenceInSlotRange(section, ini_namespace, dst, src, environment))
		return nullptr;

	SlotRangeSpec spec;
	spec.dst = std::move(dst);
	spec.src = std::move(src);
	spec.options = options;

	return factory.CreateSlotRangeCopy(std::move(spec));
}

std::unique_ptr<ScriptCommand> ParsePoolRangeOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	// A range on one side only would be dropped silently, by whichever generic copy the line falls through to:
	if (dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::POOL_RANGE
		|| src.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::POOL_RANGE)
	{
		WarnAtSection(environment, L"A pool range pairs only with a slot range or another pool range", section, ini_namespace);
		return nullptr;
	}

	// The default of a single `PoolFoo[0] = PoolBar[0]` line,
	// whose destination is a custom resource:
	if (!(options & ResourceCopyOptions::COPY_TYPE_MASK))
		options |= ResourceCopyOptions::COPY;

	if ((options & ResourceCopyOptions::REFERENCE) && !CanReferencePoolRange(section, ini_namespace, dst, src, environment))
		return nullptr;

	PoolRangeSpec spec;
	spec.dst = std::move(dst);
	spec.src = std::move(src);
	spec.options = options;

	return factory.CreatePoolRangeCopy(std::move(spec));
}

}
