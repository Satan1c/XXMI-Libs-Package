#include "ResetLimitsParse.h"

#include "../../Core/Commands/ResetPerFrameLimits.h"
#include "SectionLookup.h"

namespace xxmi {

namespace {

bool StartsWith(const std::wstring &value, const wchar_t *prefix)
{
	return value.rfind(prefix, 0) == 0;
}

bool ResolveResourceCounter(const std::wstring &value, const std::wstring *ini_namespace, ParseEnvironment &environment,
		ResetPerFrameLimitsCommand &command)
{
	BackendResource *resource = FindBySectionName(environment, value, ini_namespace, nullptr,
			[&environment](const std::wstring &name) { return environment.FindCustomResource(name); });
	if (!resource)
		return false;

	command.resource_copies = environment.CopiesThisFrame(*resource);

	return true;
}

bool ResolveShaderCounter(const std::wstring &value, const std::wstring *ini_namespace, ParseEnvironment &environment,
		ResetPerFrameLimitsCommand &command)
{
	BackendObject *shader = FindBySectionName(environment, value, ini_namespace, nullptr,
			[&environment](const std::wstring &name) { return environment.FindCustomShader(name); });
	if (!shader)
		return false;

	command.shader_executions = environment.ExecutionsThisFrame(*shader);

	return true;
}

}

bool ParseResetPerFrameLimitsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment)
{
	auto command = std::make_unique<ResetPerFrameLimitsCommand>();

	if (StartsWith(value, L"resource") && !ResolveResourceCounter(value, ini_namespace, environment, *command))
		return false;

	if ((StartsWith(value, L"customshader") || StartsWith(value, L"builtincustomshader"))
			&& !ResolveShaderCounter(value, ini_namespace, environment, *command))
		return false;

	return AddCommandToList(environment, std::move(command), PreListDefault(lists), section, key, &value);
}

}
