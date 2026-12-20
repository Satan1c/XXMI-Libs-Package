#include "Script/Commands/CommandParsers.h"

#include "Script/Commands/CommandSpecs.h"
#include "Script/Commands/ParseEnvironment.h"

namespace xxmi {

bool ParseRunShaderCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	RunCustomShaderSpec spec;

	spec.shader = FindBySectionName(environment, value, ini_namespace, nullptr,
			[&environment](const std::wstring &name) { return environment.FindCustomShader(name); });
	if (!spec.shader)
		return false;

	return AddCommandToList(environment, factory.CreateRunCustomShader(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
