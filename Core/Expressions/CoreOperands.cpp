#include "OperandRegistry.h"

#include "../State/CoreState.h"

#include <cassert>

namespace xxmi {

namespace {

class VariableNode final : public OperandNode {
public:
	explicit VariableNode(float *target) : target(target) {}

	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *) override { return *target; }

	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		if (!evaluate_variables)
			return false;

		*ret = *target;
		return true;
	}

private:
	float *target;
};

enum class CoreValue : uint32_t {
	ResolutionWidth,
	ResolutionHeight,
	Time,
	FrameTime,
	Fps,
	FrameNumber,
	Hunting,
	FrameAnalysis,
	// SLI and stereo are not supported, so they read as a constant zero.
	Unsupported,
};

// Operands cache the state reference once: it never moves,
// and evaluation must not pay for a lookup per node.
class CoreValueOperand final : public OperandNode {
public:
	explicit CoreValueOperand(CoreValue kind) : kind(kind), state(core_state()) {}

	bool allowed_outside_command_list() const override
	{
		switch (kind) {
		case CoreValue::FrameTime:
		case CoreValue::Fps:
		case CoreValue::FrameAnalysis:
			return false;
		default:
			return true;
		}
	}

	float evaluate(ExecutionContext *) override { return read(); }

	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		switch (kind) {
		case CoreValue::Time:
		case CoreValue::FrameTime:
		case CoreValue::FrameNumber:
			if (!evaluate_variables)
				return false;

			*ret = read();
			return true;
		case CoreValue::Hunting:
		case CoreValue::FrameAnalysis:
			// Only ever on while hunting is, so they fold to zero while it is disabled.
			if (state.hunting.hunting != HUNTING_MODE_DISABLED)
				return false;

			*ret = 0;
			return true;
		case CoreValue::Unsupported:
			*ret = 0;
			return true;
		default:
			return false;
		}
	}

private:
	CoreValue kind;
	CoreState &state;

	float read() const
	{
		switch (kind) {
		case CoreValue::ResolutionWidth:
			return (float)state.runtime.mResolutionInfo.width;
		case CoreValue::ResolutionHeight:
			return (float)state.runtime.mResolutionInfo.height;
		case CoreValue::Time:
			return state.timing.gTime;
		case CoreValue::FrameTime:
			return state.timing.gFrameTime;
		case CoreValue::Fps:
			return state.timing.gFPSCounter.GetFPS();
		case CoreValue::FrameNumber:
			return (float)state.timing.frame_no;
		case CoreValue::Hunting:
			return (float)state.hunting.hunting;
		case CoreValue::FrameAnalysis:
			return state.analysis.analyse_frame;
		case CoreValue::Unsupported:
			return 0;
		}

		assert(false); // Should never happen.
		return 0;
	}
};

constexpr KeywordRow<CoreValue> core_keywords[] = {
	{L"res_width", CoreValue::ResolutionWidth, 2},
	{L"res_height", CoreValue::ResolutionHeight, 3},
	{L"time", CoreValue::Time, 26},
	{L"frame_time", CoreValue::FrameTime, 40},
	{L"fps", CoreValue::Fps, 41},
	{L"frame_number", CoreValue::FrameNumber, 37},
	{L"hunting", CoreValue::Hunting, 31},
	{L"frame_analysis", CoreValue::FrameAnalysis, 32},
	{L"sli", CoreValue::Unsupported, 34},
	{L"stereo_active", CoreValue::Unsupported, 35},
	{L"stereo_available", CoreValue::Unsupported, 36},
};

std::shared_ptr<OperandNode> make_core_value(uint32_t kind, uint32_t)
{
	return std::make_shared<CoreValueOperand>(static_cast<CoreValue>(kind));
}

std::shared_ptr<OperandNode> resolve_variable(const std::wstring &token, const OperandContext &context)
{
	ScriptVariable *variable = nullptr;

	if (!find_local_variable(token, context.scope, &variable) &&
	    !find_global_variable(token, context.ini_namespace, &variable))
		return nullptr;

	return std::make_shared<VariableNode>(&variable->fval);
}

}

void RegisterCoreOperands(OperandRegistry &registry)
{
	registry.add_resolver(OperandStage::Variable, resolve_variable);
	registry.add_keywords(core_keywords, make_core_value);
}

}
