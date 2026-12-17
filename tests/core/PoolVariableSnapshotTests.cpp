#include "../../Core/Variables/PoolVariableSnapshot.h"

#include <cassert>

using namespace xxmi::core;

int main()
{
	// Only a whole-pool value is a binding, in either case the parser leaves it:
	assert(IsPoolBindingValue(L"$poolfoo"));
	assert(!IsPoolBindingValue(L"$poolfoo[0]"));
	assert(!IsPoolBindingValue(L"$poolfoo[$i]"));
	assert(!IsPoolBindingValue(L"poolfoo"));
	assert(!IsPoolBindingValue(L"$pol"));
	assert(IsPoolBindingValue(L"$pool"));

	// An empty pool or one whose bytes overflow a UINT has no buffer:
	assert(!IsValidPoolBufferSize(0));
	assert(IsValidPoolBufferSize(1));
	assert(IsValidPoolBufferSize(UINT32_MAX / sizeof(float)));
	assert(!IsValidPoolBufferSize(UINT32_MAX / sizeof(float) + 1));

	// Elements are written in physical index order:
	std::vector<float> values;
	assert(SnapshotPoolValues(3, [](size_t i) { return static_cast<float>(i) * 2.0f; }, values));
	assert(values.size() == 3);
	assert(values[0] == 0.0f && values[1] == 2.0f && values[2] == 4.0f);

	// A rejected size leaves the output alone:
	assert(!SnapshotPoolValues(0, [](size_t) { return 1.0f; }, values));
	assert(values.size() == 3);
}
