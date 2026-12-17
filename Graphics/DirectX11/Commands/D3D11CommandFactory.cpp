#include "D3D11CommandFactory.h"

#include <algorithm>

#include "CommandList.h"
#include "PlaySoundCommand.h"
#include "StopSoundCommand.h"

namespace xxmi::d3d11 {

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateResourceCopy(ResourceCopySpec &&spec)
{
	auto operation = std::make_unique<ResourceCopyOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSlotFilter(SlotFilterSpec &&spec)
{
	auto operation = std::make_unique<SlotFilterOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSlotRangeCopy(SlotRangeSpec &&spec)
{
	auto operation = std::make_unique<SlotRangeCopyOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreatePoolRangeCopy(PoolRangeSpec &&spec)
{
	auto operation = std::make_unique<PoolRangeCopyOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateLayoutElement(LayoutElementSpec &&spec)
{
	auto operation = std::make_unique<LayoutElementOperation>();

	operation->override.replace.format = (DXGI_FORMAT)spec.format;
	operation->override.replace.aligned_byte_offset = spec.aligned_byte_offset;
	operation->override.match.semantic_name = std::move(spec.semantic_name);
	operation->override.match.input_slot = spec.input_slot;
	operation->dst.Adopt(std::move(spec.dst));

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateDraw(DrawSpec &&spec)
{
	auto operation = std::make_unique<DrawCommand>();

	operation->type = spec.type;
	operation->ini_section = std::move(spec.section);

	for (size_t i = 0; i < spec.args.size(); i++) {
		if (!spec.args[i])
			continue;

		// Only CommandListExpressions come out of the D3D11 environment.
		operation->args[i].evaluatable = std::move(static_cast<CommandListExpression &>(*spec.args[i]).evaluatable);
	}

	if (spec.indirect_buffer)
		operation->indirect_buffer.Adopt(std::move(*spec.indirect_buffer));

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateStore(StoreSpec &&spec)
{
	auto operation = std::make_unique<StoreCommand>();

	operation->ini_section = std::move(spec.section);
	operation->var = spec.variable;
	operation->src.Adopt(std::move(spec.source));

	if (spec.pool_variable)
		operation->pool_var.Adopt(std::move(*spec.pool_variable));

	// Only CommandListExpressions come out of the D3D11 environment.
	operation->offset_expression.reset(static_cast<CommandListExpression *>(spec.offset.release()));

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateClearView(ClearViewSpec &&spec)
{
	auto operation = std::make_unique<ClearViewCommand>();

	operation->target.Adopt(std::move(spec.target));
	operation->dsv_depth = spec.depth_value;
	operation->dsv_stencil = spec.stencil_value;
	operation->clear_depth = spec.clear_depth;
	operation->clear_stencil = spec.clear_stencil;
	operation->clear_uav_uint = spec.clear_uav_uint;

	std::copy(spec.float_values.begin(), spec.float_values.end(), operation->fval);
	std::copy(spec.uint_values.begin(), spec.uint_values.end(), operation->uval);

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateRunCustomShader(RunCustomShaderSpec &&spec)
{
	auto operation = std::make_unique<RunCustomShaderCommand>();

	operation->custom_shader = static_cast<CustomShader *>(spec.shader);

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateCheckTextureOverride(CheckTextureOverrideSpec &&spec)
{
	auto operation = std::make_unique<CheckTextureOverrideCommand>();

	operation->target.Adopt(std::move(spec.target));
	operation->run_pre_and_post_together = spec.run_pre_and_post_together;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreatePreset(PresetSpec &&spec)
{
	auto operation = std::make_unique<PresetCommand>();

	operation->preset = spec.preset;
	operation->exclude = spec.exclude;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateFrameAnalysisDump(FrameAnalysisDumpSpec &&spec)
{
	auto operation = std::make_unique<FrameAnalysisDumpCommand>();

	operation->target.Adopt(std::move(spec.target));
	operation->target_name = std::move(spec.target_name);
	operation->analyse_options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateFrameAnalysisOptions(FrameAnalysisOptionsSpec &&spec)
{
	return std::make_unique<FrameAnalysisChangeOptionsCommand>(spec.options);
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateCopyCommandList(CopyCommandListSpec &&spec)
{
	auto operation = std::make_unique<CopyCommandListCommand>();

	operation->src = spec.src;
	operation->dst = spec.dst;

	// The Core command does the cycle detection; the warning goes to the overlay:
	operation->warn = [](const wchar_t *message) {
		LogOverlayW(LOG_NOTICE, L"%ls", message);
	};

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreatePlaySound(PlaySoundSpec &&spec)
{
	return MakePlaySoundCommand(std::move(spec));
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateStopSound(StopSoundSpec &&spec)
{
	return MakeStopSoundCommand(std::move(spec));
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateOverlayDraw(const wchar_t *section)
{
	return std::make_unique<Draw3DMigotoOverlayCommand>(section);
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSnapshotInitialTextures()
{
	return std::make_unique<SnapshotInitialTexturesOperation>();
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateRestoreInitialTextures()
{
	return std::make_unique<RestoreInitialTexturesOperation>();
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateElsePlaceholder()
{
	return std::make_unique<ElsePlaceholder>();
}

D3D11CommandFactory &GetD3D11CommandFactory()
{
	static D3D11CommandFactory factory;
	return factory;
}

}
