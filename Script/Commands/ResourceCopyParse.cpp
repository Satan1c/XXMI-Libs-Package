#include "ResourceCopyParse.h"

#include "ArgumentReader.h"
#include "TargetUsage.h"

using std::wstring;

namespace xxmi {

namespace {

ResourceCopyOptions GuessCopyType(const ResourceTargetSpec &dst, const ResourceTargetSpec &src)
{
	// If the copy method was not speficied make a guess.
	// References aren't always safe (e.g. a resource can't be both
	// an input and an output), and a resource may not have been
	// created with the right usage flags, so we'll err on the side
	// of doing a full copy if we aren't fairly sure.
	//
	// If we're merely copying a resource from one shader to
	// another without changnig the usage (e.g. giving the vertex
	// shader access to a constant buffer or texture from the pixel
	// shader) a reference is probably safe (unless the game
	// reassigns it to a different usage later and doesn't know
	// that our reference is still bound somewhere), but it would
	// not be safe to give a vertex shader access to the depth
	// buffer of the output merger stage, for example.
	//
	// If we are copying a resource into a custom resource (e.g.
	// for use from another draw call), do a full copy by default
	// in case the game alters the original.
	//
	// If we are assigning a render target, do so by reference
	// since we probably want the result reflected in the resource
	// we assigned to it. Mostly this would already work due to the
	// custom resource rules, but adding this rule should make
	// assigning the back buffer to a render target work.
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
// reference that are in turn bound to the pipeline we may not
// propagate all the bind flags correctly depending on the order
// everything is parsed. We'd need to construct a dependency graph
// to fix this, but it's not clear that this combination would really
// be used in practice, so for now this will do. Update: We now
// or in the bind flags in use when the custom resource is first
// Substantiate()ed, which will cover most of these missing cases - the
// remaining exceptions would be where differing bind flags are used at
// different times and we still can't deduce it here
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

	bool ok = args.GetParsedTarget(&attempt, true, ArgumentReader::PeekMode::Token, false, true);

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
	size_t unknown_token_count = 0;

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

		unknown_token_count++;

		if (unknown_token_count > 1 && !args.Finished())
		{
			environment.Warn(L"WARNING: Unknown option: " + token + L"\n", false);
			*options |= ResourceCopyOptions::UNKNOWN;
		}
	}

	if (*options & ResourceCopyOptions::UNKNOWN) {
		environment.Warn(L"Resource copy source contains invalid options: \"" + wstring(key) + L" = " + value
				+ L"\"\n - [" + wstring(section) + L"] @ [" + *ini_namespace + L"]\n", false);
	}

	return src_found;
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
