// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandArgumentReader.h"
#include "CommandListLog.h"
#include "../../../Core/Runtime/FlowControl.h"
#include "D3D11CommandFactory.h"
#include "../../../Script/Commands/CheckTextureOverrideParse.h"
#include "../../../Script/Commands/ClearViewParse.h"
#include "../../../Script/Commands/DrawParse.h"
#include "../../../Script/Commands/FixedKeywordParse.h"
#include "../../../Script/Commands/FrameAnalysisParse.h"
#include "../../../Script/Commands/PresetParse.h"
#include "../../../Script/Commands/ResetLimitsParse.h"
#include "../../../Script/Commands/RunCommandListParse.h"
#include "../../../Script/Commands/RunShaderParse.h"
#include "../../../Script/Commands/StoreParse.h"
#include "../../../Script/Commands/SoundParse.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


#pragma region CommandParsers

bool ParseCommandListGeneralCommands(const wchar_t *section,
		const wchar_t *key, wstring *val,
		CommandList *explicit_command_list,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wstring *ini_namespace)
{
	if (!wcscmp(key, L"checktextureoverride"))
		return xxmi::ParseCheckTextureOverrideCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"run")) {
		if (!wcsncmp(val->c_str(), L"customshader", 12) || !wcsncmp(val->c_str(), L"builtincustomshader", 19))
			return xxmi::ParseRunShaderCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
					xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

		if (!wcsncmp(val->c_str(), L"commandlist", 11) || !wcsncmp(val->c_str(), L"builtincommandlist", 18))
			return xxmi::ParseRunCommandListCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
					xxmi::d3d11::GetD3D11ParseEnvironment());
	}

	if (!wcscmp(key, L"preset"))
		return xxmi::ParsePresetCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list}, false,
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());
	if (!wcscmp(key, L"exclude_preset"))
		return xxmi::ParsePresetCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list}, true,
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"reset_per_frame_limits"))
		return xxmi::ParseResetPerFrameLimitsCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment());

	if (!wcscmp(key, L"play"))
		return xxmi::ParsePlaySoundCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"stop"))
		return xxmi::ParseStopSoundCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"clear"))
		return xxmi::ParseClearViewCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"analyse_options"))
		return xxmi::ParseFrameAnalysisOptionsCommand(section, key, *val, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"dump"))
		return xxmi::ParseFrameAnalysisDumpCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcscmp(key, L"store"))
		return xxmi::ParseStoreCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (!wcsncmp(key, L"commandlist", 11))
		return xxmi::ParseCopyCommandListCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
				xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());

	if (xxmi::ParseFixedKeywordCommand(section, key, *val, {explicit_command_list, nullptr, pre_command_list, post_command_list},
			xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory()))
		return true;

	return xxmi::ParseDrawCommand(section, key, *val, ini_namespace, {explicit_command_list, nullptr, pre_command_list, post_command_list},
			xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());
}

#pragma endregion CommandParsers


#pragma region CommandListRuntimePart2

std::shared_ptr<xxmi::RunLinkedCommandList>
LinkCommandLists(CommandList *dst, CommandList *link, const wstring *ini_line)
{
	xxmi::RunLinkedCommandList *operation = new xxmi::RunLinkedCommandList(link);
	operation->ini_line = *ini_line;
	std::shared_ptr<xxmi::RunLinkedCommandList> p(operation);
	dst->commands.push_back(p);
	return p;
}

#pragma endregion CommandListRuntimePart2


#pragma region ParseFlowControl

void RegisterConditionalBranches(xxmi::ConditionalBranches &branches)
{
	// Placed in this data structure so they stay alive until after the optimisation stage,
	// even if the IfCommand is freed, e.g. by being optimised out:
	dynamically_allocated_command_lists.push_back(branches.true_commands_pre);
	dynamically_allocated_command_lists.push_back(branches.true_commands_post);
	dynamically_allocated_command_lists.push_back(branches.false_commands_pre);
	dynamically_allocated_command_lists.push_back(branches.false_commands_post);

	// And registered for later optimisation:
	registered_command_lists.push_back(branches.true_commands_pre.get());
	registered_command_lists.push_back(branches.true_commands_post.get());
	registered_command_lists.push_back(branches.false_commands_pre.get());
	registered_command_lists.push_back(branches.false_commands_post.get());
}

void CommandPlaceholder::run(xxmi::ExecutionContext &context)
{
	EnterD3D11Command(context, keeps_binds);

	LogOverlay(LOG_DIRE, "BUG: Placeholder command executed: %S\n", ini_line.c_str());
}

bool CommandPlaceholder::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	LogOverlayW(LOG_WARNING, L"Command not terminated\n - [%ls]\n", ini_line.c_str());
	return true;
}

#pragma endregion ParseFlowControl
