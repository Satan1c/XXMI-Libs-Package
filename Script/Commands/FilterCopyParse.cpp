#include "FilterCopyParse.h"

#include "ArgumentReader.h"
#include "FilterSpecs.h"
#include "FilterTargetParse.h"

using std::wstring;

namespace xxmi {

namespace {

// A null source has no filter, and so no name.
wstring FilterNameOf(const ParsedFilterTarget &target, ParseEnvironment &environment)
{
	return target.filter ? environment.FilterName(*target.filter) : L"null";
}

// Text kept as the original format string printed it: no space after the "@".
void WarnFilterCopyUnsupported(const wchar_t *section, const wstring *ini_namespace, const wchar_t *option,
		const ParsedFilterTarget &dst, const ParsedFilterTarget &src, ParseEnvironment &environment)
{
	environment.Warn(L"WIP: Filter `" + wstring(option) + L"` is not supported (`" + FilterNameOf(src, environment) + L" = "
			+ option + L" " + FilterNameOf(dst, environment) + L"`)\n - [" + section + L"] @[" + *ini_namespace + L"]\n", false);
}

}

bool ParseFilterCopySource(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedFilterTarget *src, ResourceCopyOptions *options)
{
	wstring token;
	ResourceCopyOptions option;
	bool src_found = false;
	size_t unknown_token_count = 0;

	ArgumentReader args(L"filter_copy", value, section, ini_namespace, scope, environment);

	while (args.PeekToken(&token))
	{
		if (args.GetEnum(ResourceCopyOptionNames, ResourceCopyOptions::INVALID, &option))
		{
			*options |= option;
			continue;
		}

		if (!src_found && args.GetParsedFilter(src, true, ArgumentReader::PeekMode::Token, true))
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
		environment.Warn(L"Filter copy source contains invalid options: \"" + wstring(key) + L" = " + value
				+ L"\"\n - [" + wstring(section) + L"] @ [" + *ini_namespace + L"]\n", false);
	}

	return src_found;
}

std::unique_ptr<ScriptCommand> ParseFilterCopyOperation(const wchar_t *section, const wstring *ini_namespace,
		const ParsedFilterTarget &dst, const ParsedFilterTarget &src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	// DST must be non-evaluatable filter target.
	if (dst.type != ResourceFilterTargetType::FILTER || dst.evaluation_mode != ResourceFilterTargetEvaluationMode::INVALID)
		return nullptr;

	// SRC must be non-evaluatable filter target or empty target.
	if (src.type == ResourceFilterTargetType::INVALID || src.evaluation_mode != ResourceFilterTargetEvaluationMode::INVALID)
		return nullptr;

	if (!(options & ResourceCopyOptions::REFERENCE) && (options & ResourceCopyOptions::COPY_TYPE_MASK)) {
		if (options & ResourceCopyOptions::COPY)
			WarnFilterCopyUnsupported(section, ini_namespace, L"copy", dst, src, environment);
		else if (options & ResourceCopyOptions::COPY_DESC)
			WarnFilterCopyUnsupported(section, ini_namespace, L"copy_desc", dst, src, environment);
		return nullptr;
	}

	FilterCopySpec spec;
	spec.dst = dst;
	spec.src = src;
	spec.options = options;
	spec.options |= ResourceCopyOptions::REFERENCE;

	return factory.CreateFilterCopy(std::move(spec));
}

std::unique_ptr<ScriptCommand> ParseFilterTargetDirective(const wchar_t *section, const wchar_t *key,
		const wstring &value, const wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, CommandFactory &factory)
{
	ParsedFilterTarget dst;
	if (!ParseFilterTarget(key, false, ini_namespace, scope, environment, &dst))
		return nullptr;

	ParsedFilterTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
	if (!ParseFilterCopySource(section, key, value, ini_namespace, scope, environment, &src, &options))
		return nullptr;

	// 1. Copy null to Filter (reset filter proxy mode).
	//   FilterFoo = null
	// 2. Copy Filter To Filter
	//   FilterFoo = copy FilterFoo
	//   FilterFoo = ref FilterFoo
	return ParseFilterCopyOperation(section, ini_namespace, dst, src, options, environment, factory);
}

}
