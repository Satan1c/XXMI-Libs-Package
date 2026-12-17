#pragma once

#include <vector>

#include "CoreState.h"
#include "../Math/Float4.h"
#include "../Runtime/ScriptProgram.h"
#include "../../HLSLDecompiler/DecompileHLSL.h"

// The API-neutral half of the backend's Globals:
// API-neutral code reaches it through GetRuntimeGlobals() without a backend header.
struct RuntimeGlobals : CoreState
{
	struct ConfigD3D11
	{
		std::vector<xxmi::core::Float4> iniParams;
	} config_d3d11;

	struct RuntimeD3D11
	{
		DecompilerSettings decompiler_settings{};
		xxmi::ScriptProgram present_command_list{};
		xxmi::ScriptProgram post_present_command_list{};
		xxmi::ScriptProgram clear_rtv_command_list{};
		xxmi::ScriptProgram post_clear_rtv_command_list{};
		xxmi::ScriptProgram clear_dsv_command_list{};
		xxmi::ScriptProgram post_clear_dsv_command_list{};
		xxmi::ScriptProgram clear_uav_float_command_list{};
		xxmi::ScriptProgram post_clear_uav_float_command_list{};
		xxmi::ScriptProgram clear_uav_uint_command_list{};
		xxmi::ScriptProgram post_clear_uav_uint_command_list{};
		xxmi::ScriptProgram constants_command_list{};
		xxmi::ScriptProgram post_constants_command_list{};
	} runtime_d3d11;

	RuntimeGlobals()
	{
		int i;

		shaders.SHADER_PATH[0] = 0;
		shaders.SHADER_CACHE_PATH[0] = 0;

		analysis.ANALYSIS_PATH[0] = 0;

		for (i = 0; i < 4; i++)
			runtime.gTuneValue[i] = 1.0f;

		for (i = 0; i < 11; i++)
			config.FILTER_REFRESH[i] = 0;
	}
};

// Defined by the backend next to the instance it returns.
RuntimeGlobals& GetRuntimeGlobals();
