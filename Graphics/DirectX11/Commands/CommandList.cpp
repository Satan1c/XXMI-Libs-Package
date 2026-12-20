// Include before util.h (or any header that includes util.h) to get pretty
// version of LockResourceCreationMode:
// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include <vector>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Commands/CommandParsers.h"
#include "Core/Expressions/Expressions.h"

CustomResources customResources;
CustomResourcePools customResourcePools;
CustomShaders customShaders;
ResourceFilters resourceFilters;
ExplicitCommandListSections explicitCommandListSections;
std::vector<CommandList*> registered_command_lists;
std::unordered_set<CommandList*> command_lists_profiling;
std::unordered_set<CommandListCommand*> command_lists_cmd_profiling;
std::vector<std::shared_ptr<CommandList>> dynamically_allocated_command_lists;

void CheckTextureOverrideCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = &dynamic_cast<CommandListState &>(context);

	ResourceCopyTarget *saved_this = nullptr;
	bool saved_post;
	unsigned i;

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	// A range checks every slot or element in turn,
	// as the equivalent single lines would. "this" refers to the one being checked:
	int first = static_cast<int>(target.spec.slot);
	unsigned count = 1;
	if (target.IsRange() && !target.ResolveRange(state, &first, &count))
		return;

	saved_this = state->this_target;
	for (unsigned s = 0; s < count; s++) {
		TextureOverrideMatches matches;
		// Each slot or element of a range is checked through a local target,
		// rather than rewriting the command's own, which every context running it shares:
		ResourceCopyTarget range_target;
		ResourceCopyTarget &checked = target.IsRange() ? range_target : target;

		if (target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE) {
			// Range bounds are element indices on every pool type,
			// and checking an element does not count as updating it:
			CustomResource *element = pool_element(target.custom_resource_pool, first, s, false);

			range_target.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
			range_target.SetCustomResource(element);
			COMMAND_LIST_LOG(state, "  checktextureoverride = %S\n", element ? element->name.c_str() : L"null");
		} else if (target.IsRange()) {
			range_target.spec.type = target.spec.type;
			range_target.spec.shader_type = target.spec.shader_type;
			range_target.spec.slot = (unsigned)first + s;
			COMMAND_LIST_LOG(state, "  checktextureoverride = %s\n", slot_log_name(range_target, range_target.spec.slot).c_str());
		}

		// A "this" resolved for the previous target would answer for this one:
		invalidate_resolved_resources(state);
		state->this_target = &checked;
		checked.FindTextureOverrides(state, nullptr, &matches);

		if (run_pre_and_post_together) {
			saved_post = state->post;
			state->post = false;
			for (i = 0; i < matches.size(); i++)
				RunD3D11Script(&matches[i]->command_list, state);
			state->post = true;
			for (i = 0; i < matches.size(); i++)
				RunD3D11Script(&matches[i]->post_command_list, state);
			state->post = saved_post;
		} else {
			for (i = 0; i < matches.size(); i++) {
				if (state->post)
					RunD3D11Script(&matches[i]->post_command_list, state);
				else
					RunD3D11Script(&matches[i]->command_list, state);
			}
		}
	}

	invalidate_resolved_resources(state);
	state->this_target = saved_this;
}

bool CheckTextureOverrideCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	if (run_pre_and_post_together)
		return (ignore_cto_pre && ignore_cto_post);

	if (post)
		return ignore_cto_post;
	return ignore_cto_pre;
}

ClearViewCommand::ClearViewCommand() :
	dsv_depth(0.0),
	dsv_stencil(0),
	clear_depth(false),
	clear_stencil(false),
	clear_uav_uint(false)
{
	memset(fval, 0, sizeof(fval));
	memset(uval, 0, sizeof(uval));
}

bool ParseCommandListGeneralCommands(const wchar_t *section,
		const wchar_t *key, const wstring *val,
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

std::shared_ptr<xxmi::RunLinkedCommandList>
LinkCommandLists(CommandList *dst, CommandList *link, const wstring *ini_line)
{
	xxmi::RunLinkedCommandList *operation = new xxmi::RunLinkedCommandList(link);
	operation->ini_line = *ini_line;
	std::shared_ptr<xxmi::RunLinkedCommandList> p(operation);
	dst->commands.push_back(p);
	return p;
}

void RegisterConditionalBranches(const xxmi::ConditionalBranches &branches)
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
	LogOverlay(LOG_DIRE, "BUG: Placeholder command executed: %S\n", ini_line.c_str());
}

bool CommandPlaceholder::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	LogOverlayW(LOG_WARNING, L"Command not terminated\n - [%ls]\n", ini_line.c_str());
	return true;
}

CommandListExpression &as_command_list_expression(xxmi::Expression &expression)
{
	assert(dynamic_cast<CommandListExpression *>(&expression));
	return static_cast<CommandListExpression &>(expression);
}

// The parser never hands out an expression without a tree;
// a command that lost it is left evaluating to zero.
bool optimise_command_list_expression(CommandListExpression &expression)
{
	if (!expression.evaluatable) {
		LogOverlay(LOG_DIRE, "BUG: Non-evaluatable expression, please report this and provide your d3dx.ini\n");
		expression.evaluatable = std::make_shared<xxmi::ConstantNode>(0.0f);
		return false;
	}

	return expression.optimise();
}

static void optimise_pool_variable_operation(const PoolVariableOperation &operation)
{
	CommandListExpression *index = operation.target->dst.pool_dynamic_index_expression.get();

	if (index && !optimise_command_list_expression(*index))
		return;

	optimise_command_list_expression(as_command_list_expression(*operation.expression));
}

// The Core commands have no D3D11ScriptCommand to carry the pass hooks,
// so it reaches into them here, in the same order as the other commands:
static void optimise_core_command(CommandListCommand *command, const xxmi::d3d11::D3D11Device *device)
{
	if (const auto *param = dynamic_cast<xxmi::ParamOverride*>(command))
		optimise_command_list_expression(as_command_list_expression(*param->expression));
	else if (const auto *assignment = dynamic_cast<xxmi::VariableAssignment*>(command))
		optimise_command_list_expression(as_command_list_expression(*assignment->expression));
	else if (const auto *if_command = dynamic_cast<xxmi::IfCommand*>(command))
		optimise_command_list_expression(as_command_list_expression(*if_command->expression));
	else if (const auto *pool_variable = dynamic_cast<PoolVariableOperation*>(command))
		optimise_pool_variable_operation(*pool_variable);
}

static void optimise_command(CommandListCommand *command, xxmi::d3d11::D3D11Device *device)
{
	if (auto *d3d11_command = dynamic_cast<D3D11ScriptCommand*>(command))
		d3d11_command->optimise(device);
	else
		optimise_core_command(command, device);
}

static bool if_command_noop(xxmi::IfCommand &command, const bool post)
{
	if ((post && !command.post_finalised) || (!post && !command.pre_finalised)) {
		LogOverlayW(LOG_WARNING, L"Statement \"if\" missing \"endif\":\n - \"%ls\"\n", command.ini_line.c_str());
		return true;
	}

	if (!command.static_evaluated)
	{
		command.is_static = as_command_list_expression(*command.expression).static_evaluate(&command.static_val);
		command.static_evaluated = true;
	}

	if (command.is_static) {
		if (command.static_val) {
			command.false_commands_pre->clear();
			command.false_commands_post->clear();
		}
		else {
			command.true_commands_pre->clear();
			command.true_commands_post->clear();
		}
	}

	if (post)
		return command.true_commands_post->noop() && command.false_commands_post->noop();

	return command.true_commands_pre->noop() && command.false_commands_pre->noop();
}

static bool command_noop(CommandListCommand *command, const bool post, const bool ignore_cto_pre, const bool ignore_cto_post)
{
	if (auto *d3d11_command = dynamic_cast<D3D11ScriptCommand*>(command))
		return d3d11_command->noop(post, ignore_cto_pre, ignore_cto_post);
	if (const auto *run_explicit = dynamic_cast<xxmi::RunExplicitCommandList*>(command))
		return run_explicit->noop(post);
	if (const auto *run_linked = dynamic_cast<xxmi::RunLinkedCommandList*>(command))
		return run_linked->noop();
	if (auto *if_command = dynamic_cast<xxmi::IfCommand*>(command))
		return if_command_noop(*if_command, post);

	return false;
}

void optimise_command_lists(xxmi::d3d11::D3D11Device *device)
{
	bool making_progress;
	bool ignore_cto_pre, ignore_cto_post;
	size_t i;
	CommandList::Commands::iterator new_end;
	DWORD start;

	LogInfo("Optimising command lists...\n");
	start = GetTickCount();

	for (CommandList *command_list : registered_command_lists) {
		for (i = 0; i < command_list->commands.size(); i++)
			optimise_command(command_list->commands[i].get(), device);
	}

	do {
		making_progress = false;
		ignore_cto_pre = true;
		ignore_cto_post = true;

		// If all TextureOverride sections have empty command lists of either pre or post,
		// we can treat checktextureoverride as a noop.
		// This is intended to catch the case where we only have "pre" commands in the TextureOverride sections to optimise out the implicit "post checktextureoverride" commands,
		// as these can add up if they are used on very common shaders (e.g.
		// in DOAXVV this can easily save 0.2fps on a 4GHz CPU,
		// more on a slower CPU since this command is used in the shadow map shaders)
		//
		// FIXME: This should itself ignore any checktextureoverrides
		// inside these command lists
		for (auto &tolkv : G->shaders_d3d11.mTextureOverrideMap) {
			for (TextureOverride &to : tolkv.second) {
				ignore_cto_pre = ignore_cto_pre && to.command_list.noop();
				ignore_cto_post = ignore_cto_post && to.post_command_list.noop();
			}
		}
		for (auto &tof : G->shaders_d3d11.mFuzzyTextureOverrides) {
			ignore_cto_pre = ignore_cto_pre && tof->texture_override->command_list.noop();
			ignore_cto_post = ignore_cto_post && tof->texture_override->post_command_list.noop();
		}

		// Go through each registered command list and remove any commands that are noops to eliminate the runtime overhead of processing these
		for (CommandList *command_list : registered_command_lists) {
			for (i = 0; i < command_list->commands.size(); ) {
				CommandListCommand *command = command_list->commands[i].get();

				if (command && command_noop(command, command_list->post, ignore_cto_pre, ignore_cto_post)) {
					LogInfo("Optimised out %s %S\n",
							command_list->post ? "post" : "pre",
							command_list->commands[i]->ini_line.c_str());
					command_list->commands.erase(command_list->commands.begin() + i);
					making_progress = true;
					continue;
				}
				i++;
			}
		}

		// TODO: Merge adjacent commands if possible,
		// e.g. all the commands in BuiltInCommandListUnbindAllRenderTargets would be good candidates to merge into a single command.
		// We could add a special command for that particular case,
		// but would be nice if this sort of thing worked more generally.
	} while (making_progress);

	for (CommandList *command_list : registered_command_lists)
		merge_shader_resource_batches(command_list);

	Profiling::update_cto_warning(!ignore_cto_post);

	LogInfo("Command List Optimiser finished after %ums\n", GetTickCount() - start);
	registered_command_lists.clear();
	dynamically_allocated_command_lists.clear();
}
