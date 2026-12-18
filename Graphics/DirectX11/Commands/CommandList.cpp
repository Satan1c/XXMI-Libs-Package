// Include before util.h (or any header that includes util.h) to get pretty
// version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"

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
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


CustomResources customResources;
CustomResourcePools customResourcePools;
CustomShaders customShaders;
ResourceFilters resourceFilters;
ExplicitCommandListSections explicitCommandListSections;
std::vector<CommandList*> registered_command_lists;
std::unordered_set<CommandList*> command_lists_profiling;
std::unordered_set<CommandListCommand*> command_lists_cmd_profiling;
std::vector<std::shared_ptr<CommandList>> dynamically_allocated_command_lists;


#pragma region Commands


void CheckTextureOverrideCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	ResourceCopyTarget *saved_this = nullptr;
	bool saved_post;
	unsigned i;

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	// A range checks every slot or element in turn, as the equivalent single
	// lines would. "this" refers to the one being checked:
	int first = (int)target.spec.slot;
	unsigned count = 1;
	if (target.IsRange() && !target.ResolveRange(state, &first, &count))
		return;

	saved_this = state->this_target;
	TextureOverrideMatches matches;
	std::optional<ResourceCopyTarget> range_target;
	for (unsigned s = 0; s < count; s++) {
		matches.clear();

		// Each slot or element of a range is checked through a local target,
		// rather than rewriting the command's own, which every context
		// running it shares:
		range_target.reset();
		if (target.IsRange())
			range_target.emplace();
		ResourceCopyTarget &checked = target.IsRange() ? *range_target : target;

		if (target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE) {
			// Range bounds are element indices on every pool type, and
			// checking an element does not count as updating it:
			CustomResource *element = pool_element(target.custom_resource_pool, first, s, false);

			range_target->spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
			range_target->SetCustomResource(element);
			COMMAND_LIST_LOG(state, "  checktextureoverride = %S\n", element ? element->name.c_str() : L"null");
		} else if (target.IsRange()) {
			range_target->spec.type = target.spec.type;
			range_target->spec.shader_type = target.spec.shader_type;
			range_target->spec.slot = (unsigned)first + s;
			if (G->analysis.analyse_frame || gLogDebug)
				COMMAND_LIST_LOG(state, "  checktextureoverride = %s\n", slot_log_name(*range_target, range_target->spec.slot).c_str());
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

#pragma endregion Commands
