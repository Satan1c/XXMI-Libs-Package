#include "RunCommandListParse.h"

#include <algorithm>
#include <cwctype>

#include "../../Core/Commands/RunCommands.h"
#include "CommandListSpecs.h"
#include "OptionParse.h"
#include "ResourceCopySpec.h"
#include "SectionLookup.h"
#include "SectionWarning.h"

namespace xxmi {

namespace {

bool StartsWith(const std::wstring &value, const wchar_t *prefix)
{
	return value.rfind(prefix, 0) == 0;
}

// A source that names no command list copies nothing, like "null" does.
bool ReadCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		ParseEnvironment &environment, ExplicitCommandListSection **src)
{
	*src = nullptr;

	if (StartsWith(value, L"null"))
		return true;

	OptionPrefix<ResourceCopyOptions> prefix = ParseOptionPrefix(ResourceCopyOptionNames, value);

	if (prefix.options != ResourceCopyOptions::INVALID && prefix.options != ResourceCopyOptions::REFERENCE)
		WarnAtSection(environment, L"CommandList copy source contains invalid options: \"" + std::wstring(key) + L" = " + value + L"\"",
				section, ini_namespace);

	if (!prefix.rest)
		return false;

	if (!StartsWith(*prefix.rest, L"commandlist"))
		return true;

	*src = FindExplicitCommandList(environment, *prefix.rest, ini_namespace);

	return *src != nullptr;
}

// Overwriting a list that another namespace filled in would too easily break libraries.
bool OverwritesForeignCommands(const ExplicitCommandListSection &dst, const std::wstring &ini_namespace, ParseEnvironment &environment)
{
	if (dst.command_list.commands.empty() && dst.post_command_list.commands.empty())
		return false;

	std::wstring dst_namespace;

	return environment.SectionNamespace(dst.command_list.ini_section.c_str(), &dst_namespace) && ini_namespace != dst_namespace;
}

}

ExplicitCommandListSection *FindExplicitCommandList(ParseEnvironment &environment, const std::wstring &name,
		const std::wstring *ini_namespace)
{
	std::wstring lowered = name;
	std::transform(lowered.begin(), lowered.end(), lowered.begin(), ::towlower);

	return FindBySectionName(environment, lowered, ini_namespace, nullptr,
			[&environment](const std::wstring &key) { return environment.FindExplicitCommandList(key); });
}

bool ParseRunCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment)
{
	auto command = std::make_unique<RunExplicitCommandList>();

	command->command_list_section = FindExplicitCommandList(environment, value, ini_namespace);
	if (!command->command_list_section)
		return false;

	// With an explicit list the pre and post lists run together, which makes "post run = CommandListFoo" less surprising.
	command->run_pre_and_post_together = lists.explicit_list != nullptr;

	return AddCommandToList(environment, std::move(command), lists, section, key, &value);
}

bool ParseCopyCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	CopyCommandListSpec spec;

	if (!ReadCopySource(section, key, value, ini_namespace, environment, &spec.src))
		return false;

	spec.dst = FindExplicitCommandList(environment, key, ini_namespace);
	if (!spec.dst)
		return false;

	if (spec.src && OverwritesForeignCommands(*spec.dst, *ini_namespace, environment)) {
		WarnAtSection(environment, L"Overriding non-empty CommandList from different namespace is not allowed: \""
				+ std::wstring(key) + L" = " + value + L"\"", section, ini_namespace);
		return false;
	}

	spec.dst->command_list.runtime_populated = true;
	spec.dst->post_command_list.runtime_populated = true;

	return AddCommandToList(environment, factory.CreateCopyCommandList(std::move(spec)), lists, section, key, &value);
}

}
