#include "FrameAnalysisParse.h"

#include <algorithm>
#include <string_view>

#include "FrameAnalysisSpecs.h"
#include "OptionParse.h"

namespace xxmi {

namespace {

// The name ends up in file names, so the characters Windows reserves for paths are replaced.
std::wstring DumpTargetName(const wchar_t *section, const std::wstring &target)
{
	constexpr std::wstring_view reserved = L"<>:\"/\\|?*";

	std::wstring name = L"[" + std::wstring(section) + L"]-" + target;
	std::replace_if(name.begin(), name.end(), [reserved](wchar_t c) { return reserved.find(c) != std::wstring_view::npos; }, L'_');

	return name;
}

}

bool ParseFrameAnalysisOptionsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	FrameAnalysisOptionsSpec spec;

	spec.options = ParseOptionString(environment, FrameAnalysisOptionNames, value);

	return AddCommandToList(environment, factory.CreateFrameAnalysisOptions(std::move(spec)), PreListDefault(lists), section, key, &value);
}

bool ParseFrameAnalysisDumpCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory)
{
	FrameAnalysisDumpSpec spec;
	std::optional<std::wstring> target;

	spec.options = ParseOptionString(environment, FrameAnalysisOptionNames, value, &target);
	if (!target)
		return false;

	if (!ParseResourceTarget(target->c_str(), true, ini_namespace, lists.pre_list->scope, true, true, environment, &spec.target))
		return false;

	// A whole pool has no resource of its own to dump, only its elements do.
	if (spec.target.spec.type == ResourceCopyTargetType::POOL
			&& spec.target.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::POOL_RANGE) {
		environment.Warn(L"dump needs a pool element or a pool range: " + *target + L"\n", false);
		return false;
	}

	spec.target_name = DumpTargetName(section, *target);

	return AddCommandToList(environment, factory.CreateFrameAnalysisDump(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
