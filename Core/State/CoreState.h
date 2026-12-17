#pragma once

#include "ConfigState.h"
#include "FrameAnalysisState.h"
#include "HuntingState.h"
#include "ResourceState.h"
#include "RuntimeState.h"
#include "ShaderState.h"
#include "TimingState.h"
#include "../Threading/AsyncApplyBudget.h"

// API-agnostic global state; the backend's Globals derives from it.
struct CoreState
{
	ConfigState config;
	TimingState timing;
	HuntingState hunting;
	ResourceState resources;
	ShaderState shaders;
	FrameAnalysisState analysis;
	RuntimeState runtime;
	xxmi::core::AsyncApplyBudget async_apply_budget;
};

// Defined by the platform layer next to the instance it returns.
CoreState& core_state();
