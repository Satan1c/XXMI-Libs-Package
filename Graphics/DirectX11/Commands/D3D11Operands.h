#pragma once

#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Core/Expressions/Expressions.h"

void UpdateCursorInfo(CommandListState *state);
void UpdateCursorInfoEx(CommandListState *state);
void UpdateCursorResources(CommandListState *state);
float HeuristicGetWindowWidth(CommandListState *state);
float HeuristicGetWindowHeight(CommandListState *state);

void ProcessParamRTSize(CommandListState *state);
void UpdateScissorInfo(CommandListState *state);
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

		return static_cast<Derived *>(this)->read(dynamic_cast<CommandListState &>(*context));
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
class TextureOperand final : public D3D11StateOperand<TextureOperand> {
public:
	ResourceCopyTarget target;

	float read(CommandListState &state) { return ProcessTextureFilter(&state, target); }
};

void RegisterD3D11Operands(xxmi::OperandRegistry &registry);

// Fills the operand registry the expression parser resolves names through.
// The composition root calls it once before the first config load;
// later calls are no-ops.
void RegisterExpressionOperands();

// The registry the parser resolves names through, null before the registration.
// The caller names the parse in the error that is logged then.
const xxmi::OperandRegistry *GetExpressionOperands(const char *caller);
