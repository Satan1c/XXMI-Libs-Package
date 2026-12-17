#include "CheckTextureOverrideParse.h"

#include "../../Core/State/CoreState.h"
#include "OverrideSpecs.h"

namespace xxmi {

bool ParseCheckTextureOverrideCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	CheckTextureOverrideSpec spec;

	// Parsed like the targets of texture filtering and resource copying.
	if (!ParseResourceTarget(value.c_str(), true, ini_namespace, lists.pre_list->scope, true, true, environment, &spec.target))
		return false;

	// A whole pool has no resource of its own to check, only its elements do.
	if (spec.target.spec.type == ResourceCopyTargetType::POOL && !spec.target.spec.IsRange()) {
		environment.Warn(L"checktextureoverride needs a pool element or a pool range: " + value + L"\n", false);
		return false;
	}

	if (lists.explicit_list)
		spec.run_pre_and_post_together = true;
	else if (lists.post_list)
		core_state().config.implicit_post_checktextureoverride_used = true;

	return AddCommandToList(environment, factory.CreateCheckTextureOverride(std::move(spec)), lists, section, key, &value);
}

}
