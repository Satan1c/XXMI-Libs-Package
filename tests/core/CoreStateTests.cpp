// Includes every Core/State header to prove they are free of Windows and D3D types.
// Then pins a few defaults of the aggregate.
#include "Core/State/CoreState.h"

#include <cstdio>
#include <type_traits>

static int failures = 0;

#define CHECK(cond) \
	do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static void check_frame_time()
{
	TimingState timing;
	timing.ticks_at_launch = 5'000'000;

	timing.StartFrame(7'000'000);
	CHECK(timing.gFrameTime == 0.0f);
	CHECK(timing.gTime == 2.0f);

	timing.StartFrame(7'500'000);
	CHECK(timing.gFrameTime == 0.5f);
	CHECK(timing.gTime == 2.5f);
}

int main()
{
	static_assert(std::is_base_of_v<CoreState, CoreState>);

	const CoreState state;

	CHECK(state.config.gShowWarnings);
	CHECK(state.config.SCREEN_WIDTH == -1);
	CHECK(state.config.gDefaultNamespace == L"d3dx.ini");
	CHECK(state.config.gSkipEarlyIncludesLoad);

	CHECK(state.timing.frame_no == 0);
	CHECK(state.timing.gFPSCounter.GetFPS() == 0.0f);

	CHECK(!shader_regex_cache_enabled(false, false));
	CHECK(!shader_regex_cache_enabled(false, true));
	CHECK(shader_regex_cache_enabled(true, false));
	CHECK(!shader_regex_cache_enabled(true, true));

	CHECK(state.hunting.hunting == HUNTING_MODE_DISABLED);
	CHECK(state.hunting.marking_mode == MarkingMode::INVALID);
	CHECK(state.hunting.fix_enabled);
	CHECK(state.hunting.mSelectedVertexShader == static_cast<uint64_t>(-1));
	CHECK(state.hunting.mSelectedIndexBuffer == static_cast<uint32_t>(-1));

	CHECK(state.resources.shader_hash_type == ShaderHashType::FNV);
	CHECK(state.resources.cache_resource_data == static_cast<DataCacheBindFlags>(0));
	CHECK(state.resources.allow_buffer_resize);

	CHECK(state.shaders.SHADER_PATH[0] == 0);
	CHECK(sizeof(state.shaders.SHADER_PATH) == PATH_CAPACITY * sizeof(wchar_t));

	CHECK(state.analysis.def_analyse_options == FrameAnalysisOptions::INVALID);
	CHECK(!state.analysis.analyse_frame);

	CHECK(state.runtime.mResolutionInfo.width == -1);
	CHECK(state.runtime.mResolutionInfo.from == GetResolutionFrom::INVALID);

	check_frame_time();

	return failures ? 1 : 0;
}
