#include "OperandRegistry.h"

#include "../State/CoreState.h"

#include <cassert>

namespace xxmi {

namespace {

class VariableNode final : public OperandNode {
public:
	explicit VariableNode(float *target) : target(target) {}

	[[nodiscard]] bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *) override { return *target; }

	bool static_evaluate(float *ret, const bool evaluate_variables) override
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
	explicit CoreValueOperand(const CoreValue kind) : kind(kind), state(core_state()) {}

	[[nodiscard]] bool allowed_outside_command_list() const override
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

	bool static_evaluate(float *ret, const bool evaluate_variables) override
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

	[[nodiscard]] float read() const
	{
		switch (kind) {
		case CoreValue::ResolutionWidth:
			return static_cast<float>(state.runtime.mResolutionInfo.width);
		case CoreValue::ResolutionHeight:
			return static_cast<float>(state.runtime.mResolutionInfo.height);
		case CoreValue::Time:
			return state.timing.gTime;
		case CoreValue::FrameTime:
			return state.timing.gFrameTime;
		case CoreValue::Fps:
			return state.timing.gFPSCounter.GetFPS();
		case CoreValue::FrameNumber:
			return static_cast<float>(state.timing.frame_no);
		case CoreValue::Hunting:
			return static_cast<float>(state.hunting.hunting);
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
	{.name = L"res_width", .kind = CoreValue::ResolutionWidth},
	{.name = L"res_height", .kind = CoreValue::ResolutionHeight},
	{.name = L"time", .kind = CoreValue::Time},
	{.name = L"frame_time", .kind = CoreValue::FrameTime},
	{.name = L"fps", .kind = CoreValue::Fps},
	{.name = L"frame_number", .kind = CoreValue::FrameNumber},
	{.name = L"hunting", .kind = CoreValue::Hunting},
	{.name = L"frame_analysis", .kind = CoreValue::FrameAnalysis},
	{.name = L"sli", .kind = CoreValue::Unsupported},
	{.name = L"stereo_active", .kind = CoreValue::Unsupported},
	{.name = L"stereo_available", .kind = CoreValue::Unsupported},
};

std::shared_ptr<OperandNode> make_core_value(uint32_t kind)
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
