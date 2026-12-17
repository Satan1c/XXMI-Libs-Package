#pragma once

#include "CommandList.h"

#include <initializer_list>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// A file-backed custom resource a program can reach,
// and the destinations of the reference copies that read it.
struct SectionResource {
	CustomResource *resource;
	std::vector<ResourceCopyTarget*> destinations;

	// The bind and misc flags ResourceCopyTarget::GetResource would add on a first use through each destination.
	// There is no draw state to ask, so a destination that only the state can answer (this) adds none.
	void UnionFlags(D3D11_BIND_FLAG *bind_flags, D3D11_RESOURCE_MISC_FLAG *misc_flags) const;
};

// The file-backed custom resources a program can reach, through every nested list and branch.
class SectionResourceCollector {
public:
	void AddProgram(xxmi::ScriptProgram &program);
	void AddCommand(xxmi::ScriptCommand &command);

	std::vector<SectionResource> Take();

private:
	std::unordered_set<xxmi::ScriptProgram*> visited;
	std::unordered_map<CustomResource*, size_t> indices;
	std::vector<SectionResource> resources;

	SectionResource &Entry(CustomResource *resource);
	void AddTarget(ResourceCopyTarget &target, ResourceCopyTarget *flags_from = nullptr);
	void AddTargets(std::initializer_list<ResourceCopyTarget*> targets);
	void AddCopy(ResourceCopyTarget &src, ResourceCopyTarget &dst, bool src_takes_dst_flags);
	void AddBranch(const std::shared_ptr<xxmi::ScriptProgram> &branch);
	void AddNestedPrograms(xxmi::ScriptCommand &command);
};
