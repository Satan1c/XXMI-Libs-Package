#pragma once

#include <memory>
#include <vector>

#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Commands/CommandSpecs.h"

class NoopCommand : public xxmi::ScriptCommand {
public:
	void run(xxmi::ExecutionContext &) override {}
};

class ElseNoopCommand : public NoopCommand, public xxmi::ElseMarker {};

// Keeps the spec of every command it is asked to create.
class RecordingCommandFactory : public xxmi::CommandFactory {
public:
	std::vector<xxmi::ResourceCopySpec> copies;

	std::vector<xxmi::PoolCopySpec> pool_copies;
	std::vector<xxmi::PoolVariableSpec> pool_variable_operations;
	std::vector<xxmi::IniParamRangeCopySpec> ini_param_range_copies;
	std::vector<xxmi::PoolBindingSpec> pool_bindings;
	std::vector<xxmi::FilterPoolStoreSpec> filter_pool_stores;
	std::vector<xxmi::PoolSoundSpec> pool_sounds;

	std::vector<xxmi::FilterCopySpec> filter_copies;
	std::vector<xxmi::SlotFilterSpec> slot_filters;
	std::vector<xxmi::SlotRangeSpec> slot_ranges;
	std::vector<xxmi::PoolRangeSpec> pool_ranges;

	std::vector<xxmi::LayoutElementSpec> layout_elements;

	std::vector<xxmi::DrawSpec> draws;

	std::vector<xxmi::StoreSpec> stores;

	std::vector<xxmi::StoreSpec> async_stores;

	std::vector<xxmi::ClearViewSpec> clears;

	std::vector<xxmi::RunCustomShaderSpec> shader_runs;

	std::vector<xxmi::CheckTextureOverrideSpec> texture_override_checks;
	std::vector<xxmi::PresetSpec> presets;
	std::vector<xxmi::FrameAnalysisDumpSpec> analysis_dumps;
	std::vector<xxmi::FrameAnalysisOptionsSpec> analysis_options;
	std::vector<xxmi::CopyCommandListSpec> command_list_copies;

	std::vector<xxmi::PlaySoundSpec> sound_plays;
	std::vector<xxmi::StopSoundSpec> sound_stops;
	std::vector<xxmi::SetSoundPropertySpec> sound_settings;
	int else_placeholders = 0;

	std::vector<std::wstring> overlay_sections;
	int snapshots = 0;
	int restores = 0;

	std::unique_ptr<xxmi::ScriptCommand> CreateResourceCopy(xxmi::ResourceCopySpec &&spec) override
	{
		copies.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreatePoolCopy(xxmi::PoolCopySpec &&spec) override
	{
		pool_copies.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreatePoolVariableOperation(xxmi::PoolVariableSpec &&spec) override
	{
		pool_variable_operations.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateIniParamRangeCopy(xxmi::IniParamRangeCopySpec &&spec) override
	{
		ini_param_range_copies.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateBindPoolVariables(xxmi::PoolBindingSpec &&spec) override
	{
		pool_bindings.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateFilterPoolStore(xxmi::FilterPoolStoreSpec &&spec) override
	{
		filter_pool_stores.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreatePoolSoundStore(xxmi::PoolSoundSpec &&spec) override
	{
		pool_sounds.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateFilterCopy(xxmi::FilterCopySpec &&spec) override
	{
		filter_copies.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateSlotFilter(xxmi::SlotFilterSpec &&spec) override
	{
		slot_filters.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateSlotRangeCopy(xxmi::SlotRangeSpec &&spec) override
	{
		slot_ranges.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreatePoolRangeCopy(xxmi::PoolRangeSpec &&spec) override
	{
		pool_ranges.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateLayoutElement(xxmi::LayoutElementSpec &&spec) override
	{
		layout_elements.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateDraw(xxmi::DrawSpec &&spec) override
	{
		draws.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateStore(xxmi::StoreSpec &&spec) override
	{
		stores.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateStoreAsync(xxmi::StoreSpec &&spec) override
	{
		async_stores.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateClearView(xxmi::ClearViewSpec &&spec) override
	{
		clears.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateRunCustomShader(xxmi::RunCustomShaderSpec &&spec) override
	{
		shader_runs.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateCheckTextureOverride(xxmi::CheckTextureOverrideSpec &&spec) override
	{
		texture_override_checks.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreatePreset(xxmi::PresetSpec &&spec) override
	{
		presets.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateFrameAnalysisDump(xxmi::FrameAnalysisDumpSpec &&spec) override
	{
		analysis_dumps.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateFrameAnalysisOptions(xxmi::FrameAnalysisOptionsSpec &&spec) override
	{
		analysis_options.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateCopyCommandList(xxmi::CopyCommandListSpec &&spec) override
	{
		command_list_copies.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreatePlaySound(xxmi::PlaySoundSpec &&spec) override
	{
		sound_plays.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateStopSound(xxmi::StopSoundSpec &&spec) override
	{
		sound_stops.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateSetSoundProperty(xxmi::SetSoundPropertySpec &&spec) override
	{
		sound_settings.push_back(std::move(spec));
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateOverlayDraw(const wchar_t *section) override
	{
		overlay_sections.push_back(section);
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateSnapshotInitialTextures() override
	{
		snapshots++;
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateRestoreInitialTextures() override
	{
		restores++;
		return std::make_unique<NoopCommand>();
	}

	std::unique_ptr<xxmi::ScriptCommand> CreateElsePlaceholder() override
	{
		else_placeholders++;
		return std::make_unique<ElseNoopCommand>();
	}
};
