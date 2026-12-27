#include "Script/Commands/CommandParsers.h"
#include "Core/State/CoreState.h"
#include "Script/Commands/ArgumentReader.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Commands/ParseEnvironment.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Commands/CommandSpecs.h"
#include <algorithm>
#include <cwctype>
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Ini/ResourceDesc.h"
#include <bit>
#include <cwchar>
#include <sstream>
#include "Core/Text.h"

using std::wstring;

namespace xxmi {

namespace {

ResourceCopyOptions GuessCopyType(const ResourceTargetSpec &dst, const ResourceTargetSpec &src)
{
	// If the copy method was not speficied make a guess.
	// References aren't always safe (e.g. a resource can't be both an input and an output),
	// and a resource may not have been created with the right usage flags,
	// so we'll err on the side of doing a full copy if we aren't fairly sure.
	//
	// If we're merely copying a resource from one shader to another without changnig the usage
	// (e.g. giving the vertex shader access to a constant buffer or texture from the pixel shader) a reference is probably safe
	// (unless the game reassigns it to a different usage later and doesn't know that our reference is still bound somewhere),
	// but it would not be safe to give a vertex shader access to the depth buffer of the output merger stage, for example.
	//
	// If we are copying a resource into a custom resource (e.g.
	// for use from another draw call), do a full copy by default in case the game alters the original.
	//
	// If we are assigning a render target,
	// do so by reference since we probably want the result reflected in the resource we assigned to it.
	// Mostly this would already work due to the custom resource rules,
	// but adding this rule should make assigning the back buffer to a render target work.
	if (dst.type == ResourceCopyTargetType::CUSTOM_RESOURCE
		|| dst.type == ResourceCopyTargetType::POOL)
		return ResourceCopyOptions::COPY;
	if (dst.type == ResourceCopyTargetType::RENDER_TARGET)
		return ResourceCopyOptions::REFERENCE;
	if (src.type == ResourceCopyTargetType::CUSTOM_RESOURCE)
		return ResourceCopyOptions::REFERENCE;
	if (src.type == dst.type)
		return ResourceCopyOptions::REFERENCE;
	if (dst.type == ResourceCopyTargetType::SHADER_RESOURCE
			&& (src.type == ResourceCopyTargetType::INI_PARAMS
				|| src.type == ResourceCopyTargetType::CURSOR_MASK
				|| src.type == ResourceCopyTargetType::CURSOR_COLOR))
		return ResourceCopyOptions::REFERENCE;

	return ResourceCopyOptions::COPY;
}

// FIXME: If custom resources are copied to other custom resources by
// reference that are in turn bound to the pipeline we may not propagate all the bind flags correctly depending on the order everything is parsed.
// We'd need to construct a dependency graph to fix this,
// but it's not clear that this combination would really be used in practice, so for now this will do.
// Update: We now or in the bind flags in use when the custom resource is first Substantiate()ed,
// which will cover most of these missing cases - the remaining exceptions would be where differing bind flags are used at different times and we still can't deduce it here
//
// FIXME: The constant buffer bind flag can't be combined with others
bool AddReferenceFlags(const wchar_t *section, const wstring *ini_namespace, const ParsedResourceTarget &src,
		const ParsedResourceTarget &dst, ParseEnvironment &environment)
{
	BackendResource *source = CustomResourceOf(src, environment);
	if (!source)
		return false;

	ResourceUsageFlags needed;
	if (!UsageNeededBy(dst, environment, &needed))
		return false;

	if (!source->AddUsageFlags(needed)) {
		environment.Warn(L"To use resources with incompatible flags explicitly add 'copy' keyword, e.g. 'vs-cb0 = copy ResourceRWBufferCB'\n - ["
				+ wstring(section) + L"] @ [" + *ini_namespace + L"]\n", false);
		return false;
	}

	// dst may gain more flags from sections parsed after this one,
	// resolved by the backend once parsing is complete.
	if (dst.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE || dst.spec.type == ResourceCopyTargetType::POOL) {
		if (BackendResource *destination = CustomResourceOf(dst, environment))
			environment.DeferBindFlagsPropagation(*source, *destination);
	}

	return true;
}

// Carries on from what an earlier, failed attempt recognised, the way a target parsed in place always did.
void MergeParsedTarget(ParsedResourceTarget &into, ParsedResourceTarget &&from)
{
	into.spec = from.spec;

	if (from.pool)
		into.pool = from.pool;
	if (from.custom_resource)
		into.custom_resource = from.custom_resource;
	if (from.pool_variable)
		into.pool_variable = from.pool_variable;
	if (from.static_pool_index)
		into.static_pool_index = from.static_pool_index;
	if (from.slot_filter)
		into.slot_filter = from.slot_filter;

	if (from.pool_dynamic_index)
		into.pool_dynamic_index = std::move(from.pool_dynamic_index);
	if (from.slot_expression)
		into.slot_expression = std::move(from.slot_expression);
	if (from.range_start)
		into.range_start = std::move(from.range_start);
	if (from.range_end)
		into.range_end = std::move(from.range_end);

	for (size_t i = 0; i < from.member_args.size(); i++) {
		ParsedMemberArg &arg = from.member_args[i];
		if (arg.type == MemberArgType::None)
			continue;

		std::unique_ptr<ParsedResourceTarget> resource = std::move(into.member_args[i].resource);
		into.member_args[i] = std::move(arg);
		if (!into.member_args[i].resource)
			into.member_args[i].resource = std::move(resource);
	}
}

bool ReadSourceTarget(ArgumentReader &args, ParsedResourceTarget *src)
{
	ParsedResourceTarget attempt;
	attempt.spec = src->spec;

	const bool ok = args.GetParsedTarget(&attempt, true, ArgumentReader::PeekMode::Token, false, true);

	MergeParsedTarget(*src, std::move(attempt));

	return ok;
}

}

bool ParseResourceCopySource(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedResourceTarget *src, ResourceCopyOptions *options)
{
	wstring token;
	ResourceCopyOptions option;
	bool src_found = false;
	std::vector<wstring> unknown_words;

	ArgumentReader args(L"resource_copy", value, section, ini_namespace, scope, environment);

	while (args.PeekToken(&token))
	{
		if (args.GetEnum(ResourceCopyOptionNames, ResourceCopyOptions::INVALID, &option))
		{
			*options |= option;
			continue;
		}

		if (!src_found && ReadSourceTarget(args, src))
		{
			src_found = true;
			continue;
		}

		args.ConsumeToken();

		if (!args.Finished())
		{
			if (!args.ConsumeSeparator(SeparatorMode::Space))
				return args.Fail();
		}

		unknown_words.push_back(token);
	}

	if (WarnUnknownCopyWords(environment, unknown_words, src_found))
		*options |= ResourceCopyOptions::UNKNOWN;

	if (*options & ResourceCopyOptions::UNKNOWN) {
		environment.Warn(L"Resource copy source contains invalid options: \"" + wstring(key) + L" = " + value
				+ L"\"\n - [" + wstring(section) + L"] @ [" + *ini_namespace + L"]\n", false);
	}

	return src_found;
}

bool LinkReferenceFlags(const wchar_t *section, const wstring *ini_namespace, const ParsedResourceTarget &src,
		const ParsedResourceTarget &dst, ParseEnvironment &environment)
{
	return AddReferenceFlags(section, ini_namespace, src, dst, environment);
}

std::unique_ptr<ScriptCommand> ParseResourceCopyOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	if (!(options & ResourceCopyOptions::COPY_TYPE_MASK))
		options |= GuessCopyType(dst.spec, src.spec);

	if (src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE && (options & ResourceCopyOptions::REFERENCE)
			&& !AddReferenceFlags(section, ini_namespace, src, dst, environment))
		return nullptr;

	ResourceCopySpec spec;
	spec.dst = std::move(dst);
	spec.src = std::move(src);
	spec.options = options;

	return factory.CreateResourceCopy(std::move(spec));
}

}

using std::wstring;

namespace xxmi {

namespace {

struct DirectiveLine {
	const wchar_t *section;
	const wchar_t *key;
	const wstring &value;
	const wstring *ini_namespace;
	VariableScope *scope;
	ParseEnvironment &environment;
	CommandFactory &factory;
};

bool IsSlotRange(const ParsedResourceTarget &target)
{
	return target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;
}

bool IsPoolRange(const ParsedResourceTarget &target)
{
	return target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE;
}

bool IsPoolVariableRange(const ParsedResourceTarget &target)
{
	return target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE;
}

std::unique_ptr<ScriptCommand> ParsePoolVariableDirective(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	return ParsePoolVariableOperation(line.section, line.key, line.value, line.ini_namespace, line.scope, nullptr,
			std::move(dst), line.environment, line.factory);
}

bool WarnOnLine(const DirectiveLine &line, const std::initializer_list<std::wstring_view> parts)
{
	WarnLine(line.environment, line.ini_namespace, parts);
	return false;
}

// A filter pool gives a slot or resource only what a match picks, not the pool or a variable.
bool CanTakeFromFilterPool(const DirectiveLine &line, const ParsedResourceTarget &dst, const ParsedResourceTarget &src)
{
	if (!src.pool || !line.environment.PoolIsFilterIndexed(*src.pool))
		return true;

	const bool takes_whole_pool = src.spec.type == ResourceCopyTargetType::POOL && dst.spec.type != ResourceCopyTargetType::POOL;

	if (src.spec.type != ResourceCopyTargetType::VARIABLE && !takes_whole_pool)
		return true;

	return WarnOnLine(line, { FilterPoolAdvice(line.environment.PoolName(*src.pool), FilterPoolUse::ASSIGN_TO_RESOURCE) });
}

// "$PoolFoo = 1" names no entry of a filter pool. "null" resets the pool,
// and a value left in the user config is reported as an unknown setting.
bool CanAssignToPool(const DirectiveLine &line, const ParsedResourceTarget &dst)
{
	if (!line.environment.PoolIsFilterIndexed(*dst.pool) || line.value == L"null"
			|| *line.ini_namespace == core_state().config.user_config)
		return true;

	return WarnOnLine(line, { FilterPoolAdvice(line.environment.PoolName(*dst.pool), FilterPoolUse::WRITE) });
}

// A matched resource is only known when the line runs, which a slot filter or a range cannot wait for.
bool CanTakeMatchedSource(const DirectiveLine &line, const ParsedResourceTarget &dst, const ParsedResourceTarget &src)
{
	if (!src.spec.pool_match && !src.spec.IsGameBindingMatch())
		return true;

	if (dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::SLOT_FILTER && !IsSlotRange(dst) && !IsPoolRange(dst))
		return true;

	return WarnOnLine(line, { src.spec.pool_match ? L"Pool->Match(x)" : L"src-<slot>->Match(x)", L" cannot be assigned to a slot filter or a range: assign it to one slot or resource" });
}

// A filter pool has no elements to copy a resource into: its entries are stored one filter at a time.
bool CanFillPool(const DirectiveLine &line, const ParsedResourceTarget &dst, const ParsedResourceTarget &src)
{
	if (dst.spec.type != ResourceCopyTargetType::POOL || !dst.pool || !line.environment.PoolIsFilterIndexed(*dst.pool))
		return true;

	if (src.spec.type == ResourceCopyTargetType::EMPTY || src.spec.type == ResourceCopyTargetType::POOL)
		return true;

	const wstring &name = line.environment.PoolName(*dst.pool);

	return WarnOnLine(line, { L"Cannot copy a resource into filter pool ", name, L": store it with ", name,
			L"[Filter.Name] = ref Resource.Name" });
}

// Chooses by the kinds of the two sides once the source is known.
std::unique_ptr<ScriptCommand> ParseOperationBySource(const DirectiveLine &line, ParsedResourceTarget &&dst,
		ParsedResourceTarget &&src, const ResourceCopyOptions options)
{
	if (!CanTakeFromFilterPool(line, dst, src) || !CanTakeMatchedSource(line, dst, src) || !CanFillPool(line, dst, src))
		return nullptr;

	// It would otherwise copy the whole pool; only a pool variable range reads a variable range:
	if (IsPoolVariableRange(src)) {
		WarnAtSection(line.environment, POOL_VARIABLE_RANGE_ERROR + wstring(line.key) + L" = " + line.value, line.section,
				line.ini_namespace);
		return nullptr;
	}

	if (dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_FILTER)
		return ParseSlotFilterOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	if (IsSlotRange(dst) || IsSlotRange(src))
		return ParseSlotRangeOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	if (IsPoolRange(dst) || IsPoolRange(src))
		return ParsePoolRangeOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	switch (src.spec.type) {
	case ResourceCopyTargetType::VARIABLE:
		// Only legal when the destination is a pool variable, which the caller has already diverted.
		return nullptr;

	case ResourceCopyTargetType::POOL:
		if (dst.spec.type != ResourceCopyTargetType::POOL)
			return nullptr;
		return ParsePoolCopyOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	case ResourceCopyTargetType::EMPTY:
		// "PoolFoo = null", "PoolFoo[*] = null" and "$PoolFoo[*] = null" reset a pool; "ResourceFoo = null" a resource.
		if (dst.spec.type == ResourceCopyTargetType::POOL)
			return ParsePoolCopyOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
					line.environment, line.factory);
		break;

	default:
		break;
	}

	return ParseResourceCopyOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
			line.environment, line.factory);
}

std::unique_ptr<ScriptCommand> ParseCopyDirective(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	std::unique_ptr<ScriptCommand> binding = ParsePoolVariableBinding(dst, line.value, line.ini_namespace,
			line.environment, line.factory);
	if (binding)
		return binding;

	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
	if (!ParseResourceCopySource(line.section, line.key, line.value, line.ini_namespace, line.scope, line.environment,
			&src, &options))
		return nullptr;

	return ParseOperationBySource(line, std::move(dst), std::move(src), options);
}

std::unique_ptr<ScriptCommand> ParseFilterPoolDirective(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
	if (!ParseResourceCopySource(line.section, line.key, line.value, line.ini_namespace, line.scope, line.environment,
			&src, &options))
		return nullptr;

	return ParseFilterPoolStore(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
			line.environment, line.factory);
}

// One element, one filter pool entry or every element, not a variable, a property or a range.
bool AssignsPoolElement(const ParsedResourceTarget &dst)
{
	if (!dst.pool)
		return false;

	switch (dst.spec.evaluation_mode) {
	case ResourceCopyTargetEvaluationMode::POOL_FILTER_ENTRY:
	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE:
		return true;

	case ResourceCopyTargetEvaluationMode::RESOURCE:
		return dst.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE;

	default:
		return false;
	}
}

// The sound of "SoundFoo" or "ref SoundFoo", or null: an element only links to it, so there is no copy.
BackendObject *FindSoundSource(const DirectiveLine &line)
{
	ArgumentReader args(L"pool_sound", line.value, line.section, line.ini_namespace, line.scope, line.environment);
	ResourceCopyOptions option = ResourceCopyOptions::INVALID;
	wstring name;

	if (args.GetEnum(ResourceCopyOptionNames, ResourceCopyOptions::INVALID, &option)
			&& option != ResourceCopyOptions::REFERENCE)
		return nullptr;

	if (!args.GetToken(&name) || !args.Finished())
		return nullptr;

	return FindSoundByName(line.environment, name, line.ini_namespace);
}

std::unique_ptr<ScriptCommand> ParseOperationByDestination(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	BackendObject *sound = AssignsPoolElement(dst) ? FindSoundSource(line) : nullptr;
	if (sound)
		return line.factory.CreatePoolSoundStore({.dst = std::move(dst), .sound = sound});

	switch (dst.spec.evaluation_mode) {
	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT:
	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET:
		return ParseLayoutElementOperation(line.section, line.ini_namespace, std::move(dst), line.value,
				line.environment, line.factory);

	case ResourceCopyTargetEvaluationMode::POOL_FILTER_ENTRY:
		return ParseFilterPoolDirective(line, std::move(dst));

	case ResourceCopyTargetEvaluationMode::POOL_IDENTITY:
		if (!CanAssignToPool(line, dst))
			return nullptr;
		return ParseCopyDirective(line, std::move(dst));

	case ResourceCopyTargetEvaluationMode::VARIABLE:
	case ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE:
		return ParsePoolVariableDirective(line, std::move(dst));

	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE:
		// "null" is a pool reset, which the generic copy parser handles.
		if (line.value != L"null")
			return ParsePoolVariableDirective(line, std::move(dst));
		[[fallthrough]];

	default:
		return ParseCopyDirective(line, std::move(dst));
	}
}

bool AddToList(ParseEnvironment &environment, std::unique_ptr<ScriptCommand> operation, ScriptProgram &list,
		const wchar_t *section, const wchar_t *key, const wstring &value)
{
	if (!operation)
		return false;

	return AddCommandToList(environment, std::move(operation), {nullptr, &list, nullptr, nullptr}, section, key, &value);
}

}

bool ParseResourceCopyTargetDirective(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory)
{
	const DirectiveLine line{section, key, value, ini_namespace, list.scope, environment, factory};

	ParsedResourceTarget dst;

	// A pool variable target fails the target parse but is still the line's destination.
	if (!ParseResourceTarget(key, false, ini_namespace, list.scope, true, true, environment, &dst)
			&& dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::VARIABLE)
		return false;

	if (dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE && HasPoolIndexRange(key)) {
		if (!dst.rejected)
			WarnAtSection(environment, POOL_VARIABLE_RANGE_ERROR + wstring(key) + L" = " + value, section, ini_namespace);

		return false;
	}

	return AddToList(environment, ParseOperationByDestination(line, std::move(dst)), list, section, key, value);
}

bool ParseResourceFilterTargetDirective(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory)
{
	return AddToList(environment, ParseFilterTargetDirective(section, key, value, ini_namespace, list.scope, environment, factory),
			list, section, key, value);
}

}

using std::wstring;

namespace xxmi {

namespace {

ResourceCopyOptions DefaultSlotFilterOption(const ResourceCopyTargetType src_type)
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

bool SlotRangeSidesFit(const wchar_t *section, const wstring *ini_namespace, const bool bind,
		const ParsedResourceTarget &dst, const ParsedResourceTarget &src, ParseEnvironment &environment)
{
	const ParsedResourceTarget &other = bind ? src : dst;
	const bool other_is_pool = other.spec.type == ResourceCopyTargetType::POOL;

	if (bind) {
		// ps-t[$a:$b] = ref PoolFoo[$c:$d] | ref ResourceFoo | null
		const bool src_ok = other_is_pool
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

	// Each side states its own bounds,
	// so that a range is visible in the ini line without reading the other side of the assignment:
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
	const bool bind = dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;

	if (!SlotRangeSidesFit(section, ini_namespace, bind, dst, src, environment))
		return nullptr;

	// Same defaults as a plain resource copy:
	// binding a custom resource is a reference, fetching into one is a full copy.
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

using std::wstring;

namespace xxmi {

namespace {

struct FilterLookup {
	ParseEnvironment &environment;
	const wstring *ini_namespace;
	ParsedSlotMatch &out;
};

bool resolve_filter(void *context, const std::wstring_view name, uint32_t &index)
{
	FilterLookup &lookup = *static_cast<FilterLookup *>(context);

	BackendObject *filter = FindBySectionName(lookup.environment, wstring(name), lookup.ini_namespace, nullptr,
			[&](const wstring &key) { return lookup.environment.FindFilter(key); });
	if (!filter)
		return false;

	std::vector<BackendObject *> &filters = lookup.out.filters;
	const auto known = std::find(filters.begin(), filters.end(), filter);

	if (known != filters.end()) {
		index = static_cast<uint32_t>(known - filters.begin());
		return true;
	}

	// push_back may reallocate, which invalidates `known`, so the index is taken first.
	index = static_cast<uint32_t>(filters.size());
	filters.push_back(filter);
	return true;
}

}

bool ParseSlotMatchArgument(const std::wstring_view text, const wstring *ini_namespace, ParseEnvironment &environment,
		ParsedSlotMatch &out, core::SlotMatchError &error)
{
	out.filters.clear();

	FilterLookup lookup{ environment, ini_namespace, out };
	const core::SlotMatchResolver resolver{ resolve_filter, &lookup };

	return core::ParseSlotMatch(text, resolver, out.tree, error);
}

}

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t kMaxSemanticNameLength = 256;

bool ParseReplacement(const wchar_t *section, const wstring *ini_namespace, const wstring &value,
		ParseEnvironment &environment, LayoutElementSpec &spec, const ResourceCopyTargetEvaluationMode mode)
{
	switch (mode)
	{
	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT:
		spec.format = ParseDxgiFormatCode(value.c_str(), true);
		if (spec.format != kDxgiFormatInvalid)
			return true;

		WarnAtSection(environment, L"Unknown format \"" + value + L"\"", section, ini_namespace);
		return false;

	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET:
	{
		float aligned_byte_offset;
		if (!TryParseFloatLiteral(value, aligned_byte_offset))
			return false;

		// Written so that NaN fails too. The limit is the marker for an offset the line leaves alone.
		if (!(aligned_byte_offset >= 0.0f && aligned_byte_offset < static_cast<float>(kLayoutValueUnchanged))) {
			WarnAtSection(environment, L"ElementOffset needs a byte offset of 0 or more: \"" + value + L"\"", section, ini_namespace);
			return false;
		}

		spec.aligned_byte_offset = static_cast<unsigned>(aligned_byte_offset);
		return true;
	}

	default:
		return false;
	}
}

// SemanticName must be [A-Z_0-9] with max length of 256.
bool ParseSemanticName(wstring name, std::string *out)
{
	std::transform(name.begin(), name.end(), name.begin(), ::towupper);
	if (name.size() > kMaxSemanticNameLength
			|| name.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != wstring::npos)
		return false;

	// The check above leaves only ASCII, so each character fits in a char.
	out->assign(name.size(), '\0');
	std::transform(name.begin(), name.end(), out->begin(), [](const wchar_t c) { return static_cast<char>(c); });

	return true;
}

}

std::unique_ptr<ScriptCommand> ParseLayoutElementOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, const wstring &value, ParseEnvironment &environment, CommandFactory &factory)
{
	if (dst.spec.type != ResourceCopyTargetType::VERTEX_BUFFER || dst.slot_expression)
		return nullptr;

	LayoutElementSpec spec;
	if (!ParseReplacement(section, ini_namespace, value, environment, spec, dst.spec.evaluation_mode))
		return nullptr;

	if (!ParseSemanticName(dst.member_args[0].constant_string, &spec.semantic_name))
		return nullptr;

	spec.input_slot = dst.spec.slot;
	spec.dst = std::move(dst);

	return factory.CreateLayoutElement(std::move(spec));
}

}

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t kClearChannels = 4;

// Tries the word as a hex value first: that way the user did not intend floats,
// and integers that need more than 24 significant bits survive, e.g. 0xffffffff cannot be stored as a float.
bool ReadHexValue(const wstring &token, ClearViewSpec &spec, const size_t index)
{
	unsigned value;
	int length;
	const int matched = ScanNumbers(token.c_str(), L"0x%x%n", &value, &length);

	if (matched == 0 || matched == EOF || static_cast<size_t>(length) != token.length())
		return false;

	spec.uint_values[index] = value;
	spec.float_values[index] = std::bit_cast<float>(value);
	spec.clear_uav_uint = true;

	return true;
}

// A float may be what the user meant or an integer: floats are assumed,
// and both arrays hold it in case an integer clear turns out to be needed.
bool ReadFloatValue(const wstring &token, ClearViewSpec &spec, const size_t index)
{
	float value;
	int length;
	const int matched = ScanNumbers(token.c_str(), L"%f%n", &value, &length);

	if (matched == 0 || matched == EOF || static_cast<size_t>(length) != token.length())
		return false;

	spec.float_values[index] = value;
	spec.uint_values[index] = static_cast<unsigned>(value);

	return true;
}

bool ReadValue(const wstring &token, ClearViewSpec &spec, const size_t index)
{
	return ReadHexValue(token, spec, index) || ReadFloatValue(token, spec, index);
}

bool ReadOption(const wstring &token, ClearViewSpec &spec)
{
	if (token == L"int")
		spec.clear_uav_uint = true;
	else if (token == L"depth")
		spec.clear_depth = true;
	else if (token == L"stencil")
		spec.clear_stencil = true;
	else
		return false;

	return true;
}

bool ReadTarget(const wstring &token, const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ClearViewSpec &spec)
{
	// A failed parse is kept too: only the recognised type decides whether the next word may be the target.
	ParsedResourceTarget attempt;
	attempt.spec = spec.target.spec;

	const bool parsed = ParseResourceTarget(token.c_str(), true, ini_namespace, scope, true, false, environment, &attempt);
	spec.target = std::move(attempt);

	if (parsed && spec.target.spec.game_binding) {
		WarnLine(environment, ini_namespace, { L"Cannot clear ", token, L": it is read-only" });
		return false;
	}

	return parsed;
}

bool ReadWords(const wstring &value, const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ClearViewSpec &spec, size_t *value_count)
{
	std::wistringstream words(value);
	wstring token;

	while (std::getline(words, token, L' ')) {
		if (spec.target.spec.type == ResourceCopyTargetType::INVALID
				&& ReadTarget(token, ini_namespace, scope, environment, spec))
			continue;

		if (*value_count < kClearChannels && ReadValue(token, spec, *value_count)) {
			(*value_count)++;
			continue;
		}

		if (!ReadOption(token, spec))
			return false;
	}

	return spec.target.spec.type != ResourceCopyTargetType::INVALID;
}

// The first value is the depth, the second the stencil, unless only the stencil is cleared:
// then the first is.
// The last value given fills the channels after it, which lets a single value clear every channel of a view;
// that happens after the depth stencil values are noted, since the depth must never reach the stencil.
void SettleValues(ClearViewSpec &spec, const size_t value_count)
{
	spec.depth_value = spec.float_values[0];
	spec.stencil_value = static_cast<uint8_t>(spec.uint_values[1]);
	if (spec.clear_stencil && !spec.clear_depth)
		spec.stencil_value = static_cast<uint8_t>(spec.uint_values[0]);

	for (size_t i = std::max<size_t>(1, value_count); i < kClearChannels; i++) {
		spec.uint_values[i] = spec.uint_values[i - 1];
		spec.float_values[i] = spec.float_values[i - 1];
	}
}

}

bool ParseClearViewCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	ClearViewSpec spec;
	size_t value_count = 0;

	if (!ReadWords(value, ini_namespace, lists.pre_list->scope, environment, spec, &value_count))
		return false;

	SettleValues(spec, value_count);

	return AddCommandToList(environment, factory.CreateClearView(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
