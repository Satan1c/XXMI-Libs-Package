#include "SectionGateInstaller.h"

#include "CommandList.h"
#include "PartitionedListGates.h"
#include "SectionLoadGate.h"
#include "../globals.h"

namespace {

// A command's own gate is checked by the program it runs from,
// so a gate set by an earlier section is kept: the commands are the same.
void AttachGate(xxmi::ScriptProgram &program, const std::shared_ptr<SectionLoadGate> &gate)
{
	xxmi::ScriptProgram *resolved = program.ResolveCommandList();

	if (!resolved->load_gate)
		resolved->load_gate = gate;
}

void GateSection(const std::wstring &name, xxmi::ScriptProgram &pre, xxmi::ScriptProgram &post)
{
	if (pre.ResolveCommandList()->load_gate || post.ResolveCommandList()->load_gate)
		return;

	SectionResourceCollector collector;
	collector.AddProgram(pre);
	collector.AddProgram(post);

	auto gate = MakeSectionLoadGate(name, collector, !pre.empty());
	if (!gate)
		return;

	AttachGate(pre, gate);
	AttachGate(post, gate);
}

void GateExplicitSections()
{
	for (auto &entry : explicitCommandListSections)
		GateSection(entry.first, entry.second.command_list, entry.second.post_command_list);
}

void GateShaderOverrides()
{
	for (auto &entry : G->shaders_d3d11.mShaderOverrideMap) {
		ShaderOverride &shader_override = entry.second;
		GateSection(shader_override.first_ini_section, shader_override.command_list, shader_override.post_command_list);
	}
}

void GateTextureOverride(TextureOverride &texture_override)
{
	GateSection(texture_override.ini_section, texture_override.command_list, texture_override.post_command_list);
}

void GateTextureOverrides()
{
	for (auto &entry : G->shaders_d3d11.mTextureOverrideMap) {
		for (TextureOverride &texture_override : entry.second)
			GateTextureOverride(texture_override);
	}

	for (auto &fuzzy : G->shaders_d3d11.mFuzzyTextureOverrides)
		GateTextureOverride(*fuzzy->texture_override);
}

}

void BuildSectionLoadGates()
{
	if (G->resources.async_resource_load) {
		GateExplicitSections();
		GateShaderOverrides();
		GateTextureOverrides();
	}

	BuildPartitionedListGates();
}
