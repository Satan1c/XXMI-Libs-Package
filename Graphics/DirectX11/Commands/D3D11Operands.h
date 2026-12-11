#pragma once

#include "CommandList.h"
#include "../../../Core/Expressions/OperandNode.h"
#include "../../../Core/Expressions/OperandRegistry.h"

// Defined in CommandList.cpp, which owns the per-run caches they fill.
void ProcessParamRTSize(CommandListState *state);
void UpdateScissorInfo(CommandListState *state);
void UpdateCursorInfo(CommandListState *state);
void UpdateCursorInfoEx(CommandListState *state);
float HeuristicGetWindowWidth(CommandListState *state);
float HeuristicGetWindowHeight(CommandListState *state);
float ProcessTextureFilter(CommandListState *state, ResourceCopyTarget &texture_filter_target);
float ProcessShaderFilter(CommandListState *state, ShaderTarget &shader_target);
float ProcessResourceFilter(CommandListState *state, ResourceFilterTarget &filter_target);

// Operands that read DX11 state: they only evaluate inside a command list.
// Derived supplies float read(CommandListState &) and is called without a virtual hop.
template <typename Derived>
class D3D11StateOperand : public xxmi::OperandNode {
public:
	float evaluate(xxmi::ExecutionContext *context) final
	{
		if (!context)
			return evaluate_outside_command_list();

		return static_cast<Derived *>(this)->read(as_d3d11_state(*context));
	}

private:
	static float evaluate_outside_command_list()
	{
		// FIXME: Some of these only use the state object for cache,
		// and could still be evaluated if we forgo the cache
		LogOverlay(LOG_WARNING, "BUG: Operand cannot be evaluated outside of a command list\n");
		return 0;
	}
};

// A texture slot, resource or pool variable read.
// Declared here because the batching pass recognises it by type.
class TextureOperand final : public D3D11StateOperand<TextureOperand> {
public:
	ResourceCopyTarget target;

	float read(CommandListState &state) { return ProcessTextureFilter(&state, target); }
};

void RegisterD3D11Operands(xxmi::OperandRegistry &registry);
