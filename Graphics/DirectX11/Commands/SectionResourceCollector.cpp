#include "SectionResourceCollector.h"

#include "../../../Core/Commands/IfCommand.h"
#include "../../../Core/Commands/RunCommands.h"

void SectionResource::UnionFlags(D3D11_BIND_FLAG *bind_flags, D3D11_RESOURCE_MISC_FLAG *misc_flags) const
{
	for (ResourceCopyTarget *destination : destinations) {
		D3D11_RESOURCE_MISC_FLAG misc = (D3D11_RESOURCE_MISC_FLAG)0;
		D3D11_BIND_FLAG bind = destination->BindFlags(nullptr, &misc);

		*bind_flags = (D3D11_BIND_FLAG)(*bind_flags | bind);
		*misc_flags = (D3D11_RESOURCE_MISC_FLAG)(*misc_flags | misc);
	}
}

namespace {

bool IsReference(ResourceCopyOptions options)
{
	return (options & ResourceCopyOptions::REFERENCE) != 0;
}

// A dynamic pool index (PoolFoo[$i]) picks its element at run time, so only a resource named directly is known here.
CustomResource *StaticFileResource(ResourceCopyTarget &target)
{
	if (target.spec.type != ResourceCopyTargetType::CUSTOM_RESOURCE || target.pool_dynamic_index_expression)
		return nullptr;

	CustomResource *resource = target.GetCustomResource(nullptr, true);

	return resource && !resource->ini_desc.filename.empty() ? resource : nullptr;
}

}

void SectionResourceCollector::AddProgram(xxmi::ScriptProgram &program)
{
	xxmi::ScriptProgram *resolved = program.ResolveCommandList();

	// Command lists may run each other in a cycle:
	if (!visited.insert(resolved).second)
		return;

	for (auto &command : resolved->commands)
		AddCommand(*command);
}

void SectionResourceCollector::AddCommand(xxmi::ScriptCommand &command)
{
	// Checked before its base class, which it derives from: it always takes its destination's flags.
	if (auto *filter = dynamic_cast<SlotFilterOperation*>(&command))
		return AddCopy(filter->src, filter->dst, true);
	if (auto *copy = dynamic_cast<ResourceCopyOperation*>(&command))
		return AddCopy(copy->src, copy->dst, IsReference(copy->options));
	if (auto *copy = dynamic_cast<SlotRangeCopyOperation*>(&command))
		return AddCopy(copy->src, copy->dst, IsReference(copy->options) || !copy->UsesSlotOps());

	// The elements of a pool range are picked at run time, so it adds nothing:
	if (auto *copy = dynamic_cast<PoolRangeCopyOperation*>(&command))
		return AddTargets({&copy->src});
	if (auto *layout = dynamic_cast<LayoutElementOperation*>(&command))
		return AddTargets({&layout->dst});
	if (auto *draw = dynamic_cast<DrawCommand*>(&command))
		return AddTargets({&draw->indirect_buffer});
	if (auto *store = dynamic_cast<StoreCommand*>(&command))
		return AddTargets({&store->src});
	if (auto *clear = dynamic_cast<ClearViewCommand*>(&command))
		return AddTargets({&clear->target});
	if (auto *dump = dynamic_cast<FrameAnalysisDumpCommand*>(&command))
		return AddTargets({&dump->target});

	AddNestedPrograms(command);
}

std::vector<SectionResource> SectionResourceCollector::Take()
{
	return std::move(resources);
}

SectionResource &SectionResourceCollector::Entry(CustomResource *resource)
{
	auto inserted = indices.emplace(resource, resources.size());

	if (inserted.second)
		resources.push_back({resource, {}});

	return resources[inserted.first->second];
}

void SectionResourceCollector::AddTarget(ResourceCopyTarget &target, ResourceCopyTarget *flags_from)
{
	CustomResource *resource = StaticFileResource(target);

	if (!resource)
		return;

	SectionResource &entry = Entry(resource);

	if (flags_from)
		entry.destinations.push_back(flags_from);
}

void SectionResourceCollector::AddTargets(std::initializer_list<ResourceCopyTarget*> targets)
{
	for (ResourceCopyTarget *target : targets)
		AddTarget(*target);
}

// GetResource() only gets the destination for a reference copy:
// any other copy substantiates its source with no flags.
// The destination is never substantiated at the assignment, so it is not loaded here.
void SectionResourceCollector::AddCopy(ResourceCopyTarget &src, ResourceCopyTarget &dst, bool src_takes_dst_flags)
{
	AddTarget(src, src_takes_dst_flags ? &dst : nullptr);
}

void SectionResourceCollector::AddBranch(const std::shared_ptr<xxmi::ScriptProgram> &branch)
{
	if (branch)
		AddProgram(*branch);
}

void SectionResourceCollector::AddNestedPrograms(xxmi::ScriptCommand &command)
{
	if (auto *run = dynamic_cast<xxmi::RunExplicitCommandList*>(&command)) {
		if (run->command_list_section) {
			AddProgram(run->command_list_section->command_list);
			AddProgram(run->command_list_section->post_command_list);
		}
	} else if (auto *link = dynamic_cast<xxmi::RunLinkedCommandList*>(&command)) {
		AddProgram(*link->link);
	} else if (auto *shader = dynamic_cast<RunCustomShaderCommand*>(&command)) {
		if (shader->custom_shader) {
			AddProgram(shader->custom_shader->command_list);
			AddProgram(shader->custom_shader->post_command_list);
		}
	} else if (auto *branches = dynamic_cast<xxmi::IfCommand*>(&command)) {
		AddBranch(branches->true_commands_pre);
		AddBranch(branches->true_commands_post);
		AddBranch(branches->false_commands_pre);
		AddBranch(branches->false_commands_post);
	}
}
