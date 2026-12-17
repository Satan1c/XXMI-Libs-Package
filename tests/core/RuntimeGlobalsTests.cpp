// Includes Core/State/RuntimeGlobals.h to prove it is free of DirectX headers.
// GetRuntimeGlobals() is only declared there, so nothing needs linking.
#include "Core/State/RuntimeGlobals.h"

#include <cstdio>
#include <type_traits>

static int failures = 0;

#define CHECK(cond) \
	do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

int main()
{
	static_assert(std::is_base_of_v<CoreState, RuntimeGlobals>);

	RuntimeGlobals::ConfigD3D11 config;
	config.iniParams.push_back({1.0f, 2.0f, 3.0f, 4.0f});

	CHECK(config.iniParams.size() == 1);
	CHECK(config.iniParams[0].x == 1.0f);
	CHECK(config.iniParams[0].w == 4.0f);

	return failures ? 1 : 0;
}
