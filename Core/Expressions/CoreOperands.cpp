#include "OperandRegistry.h"

#include "../State/CoreState.h"

namespace xxmi {

namespace {

// Operands cache the state reference once: it never moves,
// and evaluation must not pay for a lookup per node.
class CoreStateOperand : public OperandNode {
protected:
	CoreStateOperand() : state(core_state()) {}

	CoreState &state;
};

class VariableNode final : public OperandNode {
public:
	explicit VariableNode(float *target) : target(target) {}

	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return *target; }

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

class ResolutionWidthNode final : public CoreStateOperand {
public:
	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return (float)state.runtime.mResolutionInfo.width; }
};

class ResolutionHeightNode final : public CoreStateOperand {
public:
	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return (float)state.runtime.mResolutionInfo.height; }
};

class TimeNode final : public CoreStateOperand {
public:
	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return state.timing.gTime; }

	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		if (!evaluate_variables)
			return false;

		*ret = state.timing.gTime;
		return true;
	}
};

class FrameTimeNode final : public CoreStateOperand {
public:
	float evaluate(ExecutionContext *context) override { return state.timing.gFrameTime; }

	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		if (!evaluate_variables)
			return false;

		*ret = state.timing.gFrameTime;
		return true;
	}
};

class FpsNode final : public CoreStateOperand {
public:
	float evaluate(ExecutionContext *context) override { return state.timing.gFPSCounter.GetFPS(); }
};

class FrameNumberNode final : public CoreStateOperand {
public:
	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return (float)state.timing.frame_no; }

	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		if (!evaluate_variables)
			return false;

		*ret = (float)state.timing.frame_no;
		return true;
	}
};

// Hunting and frame analysis are only ever on while hunting is,
// so they fold to zero for as long as it is disabled.
class HuntingFoldingOperand : public CoreStateOperand {
public:
	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		if (state.hunting.hunting != HUNTING_MODE_DISABLED)
			return false;

		*ret = 0;
		return true;
	}
};

class HuntingNode final : public HuntingFoldingOperand {
public:
	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return (float)state.hunting.hunting; }
};

class FrameAnalysisNode final : public HuntingFoldingOperand {
public:
	float evaluate(ExecutionContext *context) override { return state.analysis.analyse_frame; }
};

// SLI and stereo are not supported, so they read as a constant zero.
class UnsupportedFeatureNode final : public OperandNode {
public:
	bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return 0; }

	bool static_evaluate(float *ret, bool evaluate_variables) override
	{
		*ret = 0;
		return true;
	}
};

template <class Node>
OperandFactory factory_of()
{
	return [] { return std::make_shared<Node>(); };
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

	registry.add_keyword(L"res_width", factory_of<ResolutionWidthNode>());
	registry.add_keyword(L"res_height", factory_of<ResolutionHeightNode>());
	registry.add_keyword(L"time", factory_of<TimeNode>());
	registry.add_keyword(L"frame_time", factory_of<FrameTimeNode>());
	registry.add_keyword(L"fps", factory_of<FpsNode>());
	registry.add_keyword(L"frame_number", factory_of<FrameNumberNode>());
	registry.add_keyword(L"hunting", factory_of<HuntingNode>());
	registry.add_keyword(L"frame_analysis", factory_of<FrameAnalysisNode>());
	registry.add_keyword(L"sli", factory_of<UnsupportedFeatureNode>());
	registry.add_keyword(L"stereo_active", factory_of<UnsupportedFeatureNode>());
	registry.add_keyword(L"stereo_available", factory_of<UnsupportedFeatureNode>());
}

}
