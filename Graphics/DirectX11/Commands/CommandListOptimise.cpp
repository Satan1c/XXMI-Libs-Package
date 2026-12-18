// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandArgumentReader.h"
#include "CommandListLog.h"
#include "SectionGateInstaller.h"
#include "../../../Core/Runtime/FlowControl.h"
#include "../../../Core/Commands/IndexedParamOverride.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Core/FilterIndexLookup.h"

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


#pragma region CommandListOptimisation

static CommandListExpression &as_command_list_expression(xxmi::Expression &expression)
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
		expression.evaluatable = std::make_shared<xxmi::ConstantNode>(0);
		return false;
	}

	return expression.optimise();
}

static void optimise_pool_variable_operation(PoolVariableOperation &operation)
{
	CommandListExpression *index = operation.target->dst.pool_dynamic_index_expression.get();

	if (index && !optimise_command_list_expression(*index))
		return;

	optimise_command_list_expression(as_command_list_expression(*operation.expression));
}

// The Core commands have no D3D11ScriptCommand to carry the pass hooks,
// so it reaches into them here, in the same order as the other commands:
static void optimise_core_command(CommandListCommand *command, xxmi::d3d11::D3D11Device *device)
{
	if (auto *param = dynamic_cast<xxmi::ParamOverride*>(command))
		optimise_command_list_expression(as_command_list_expression(*param->expression));
	else if (auto *indexed = dynamic_cast<xxmi::IndexedParamOverride*>(command))
		optimise_command_list_expression(as_command_list_expression(*indexed->expression));
	else if (auto *assignment = dynamic_cast<xxmi::VariableAssignment*>(command))
		optimise_command_list_expression(as_command_list_expression(*assignment->expression));
	else if (auto *if_command = dynamic_cast<xxmi::IfCommand*>(command))
		optimise_command_list_expression(as_command_list_expression(*if_command->expression));
	else if (auto *pool_variable = dynamic_cast<PoolVariableOperation*>(command))
		optimise_pool_variable_operation(*pool_variable);
}

static void optimise_command(CommandListCommand *command, xxmi::d3d11::D3D11Device *device)
{
	if (auto *d3d11_command = dynamic_cast<D3D11ScriptCommand*>(command))
		d3d11_command->optimise(device);
	else
		optimise_core_command(command, device);
}

static bool if_command_noop(xxmi::IfCommand &command, bool post)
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

static bool command_noop(CommandListCommand *command, bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	if (auto *d3d11_command = dynamic_cast<D3D11ScriptCommand*>(command))
		return d3d11_command->noop(post, ignore_cto_pre, ignore_cto_post);
	if (auto *run_explicit = dynamic_cast<xxmi::RunExplicitCommandList*>(command))
		return run_explicit->noop(post);
	if (auto *run_linked = dynamic_cast<xxmi::RunLinkedCommandList*>(command))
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

	LogInfo("Optimising command lists...\n");
	ScopedPhaseTimer optimiser_timer("optimiser");

	for (CommandList *command_list : registered_command_lists) {
		for (i = 0; i < command_list->commands.size(); i++)
			optimise_command(command_list->commands[i].get(), device);
	}

	do {
		making_progress = false;
		ignore_cto_pre = true;
		ignore_cto_post = true;

		// If all TextureOverride sections have empty command lists of either pre or post, we can treat checktextureoverride as a noop.
		// This is intended to catch the case where we only have "pre" commands in the TextureOverride sections to optimise out the implicit "post checktextureoverride" commands,
		// as these can add up if they are used on very common shaders (e.g. in DOAXVV this can easily save 0.2fps on a 4GHz CPU,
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

		// TODO: Merge adjacent commands if possible, e.g. all the commands in BuiltInCommandListUnbindAllRenderTargets would be good candidates to merge into a single command.
		// We could add a special command for that particular case, but would be nice if this sort of thing worked more generally.
	} while (making_progress);

	Profiling::update_cto_warning(!ignore_cto_post);

	BuildSectionLoadGates();

	registered_command_lists.clear();
	dynamically_allocated_command_lists.clear();
}

#pragma endregion CommandListOptimisation
