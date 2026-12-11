#include "../../Core/FlatHashMap.h"

#include <cassert>

using namespace xxmi::core;

int main()
{
	FlatHashMap<uint32_t, size_t> map(4);
	size_t out;
	assert(!map.find(42, out));
	map.insert(42, 3);
	assert(map.find(42, out) && out == 3);
	map.insert(42, 5);
	assert(map.find(42, out) && out == 5);
	assert(map.erase(42));
	assert(!map.find(42, out));
	assert(!map.erase(42));
}
