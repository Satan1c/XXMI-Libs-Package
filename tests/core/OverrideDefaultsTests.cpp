// Pins the defaults and name tables of the override types that moved out of
// the DirectX11 globals.h.
#include "Core/Input/InputListener.h"
#include "Core/Overrides/ShaderOverride.h"
#include "Core/Overrides/TextureOverride.h"
#include "Core/State/ResourceState.h"

#include <cstdio>

static int failures = 0;

#define CHECK(cond) \
	do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

int main()
{
	ShaderOverride shader;
	CHECK(shader.depth_filter == DepthBufferFilter::NONE);
	CHECK(shader.allow_duplicate_hashes == 1);
	CHECK(shader.filter_index == FLT_MAX);
	CHECK(shader.model[0] == '\0');

	TextureOverride texture;
	CHECK(texture.format == -1);
	CHECK(texture.width_multiply == 1.0f);
	CHECK(texture.filter_index == FLT_MAX);
	CHECK(!texture.has_match_priority);

	CHECK(DepthBufferFilterNames[1].val == DepthBufferFilter::DEPTH_ACTIVE);
	CHECK(xxmi::InputDisableScopeNames[1].val == xxmi::InputDisableScope::ALL);

	ShaderOverrideMap shaders;
	shaders[1];
	CHECK(shaders.size() == 1);

	TextureOverrideMap textures;
	textures[1].emplace_back();
	CHECK(textures[1].size() == 1);

	CHECK(AsyncQueryType::COUNTER != AsyncQueryType::QUERY);

	return failures ? 1 : 0;
}
