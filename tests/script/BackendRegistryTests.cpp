// register_backend contract. The registry is a fixed 8-slot array with no
// reset seam, so this binary compiles GraphicsBackend.cpp itself with a
// local NDEBUG define: the release drop path (null + overflow) is the only
// one a test can observe without a reset seam. The debug asserts at
// GraphicsBackend.cpp:23-27 are therefore NOT exercised here (they need the
// release path suppressed); they are covered by a debug-build assertion in
// the MSBuild-only tier if desired.
#include "Graphics/Common/GraphicsBackend.h"

#define NDEBUG
#include <cstdio>
#include "Graphics/Common/GraphicsBackend.cpp"
#undef NDEBUG

#include "tests/test_support.h"

using namespace xxmi;

namespace {
class StubBackend final : public GraphicsBackend {
public:
	GraphicsApi api() const override { return GraphicsApi::Vulkan; }
	const wchar_t *name() const override { return L"Stub"; }
	void run_script(void *, void *) override {}
};
}

int main()
{
	const StubBackend b;
	BackendRegistry::register_backend(&b);
	EXPECT_TRUE(BackendRegistry::find(GraphicsApi::Vulkan) == &b);
	EXPECT_TRUE(BackendRegistry::find(GraphicsApi::DirectX11) == nullptr);

	// Under NDEBUG the null and overflow guards drop deterministically:
	BackendRegistry::register_backend(nullptr); // must not crash
	for (int i = 0; i < 16; i++) {
		StubBackend extra;
		BackendRegistry::register_backend(&extra); // overflow: dropped
	}

	return 0;
}
