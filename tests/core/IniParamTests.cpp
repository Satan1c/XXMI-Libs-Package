#include "../../Core/IniParam.h"

#include <cassert>

using namespace xxmi::core;

int main()
{
	IniParamRef ref;
	assert(ParseIniParamName(L"x", &ref));
	assert(ref.idx == 0 && ref.component == IniParamComponent::Type::X && ref.chr() == 'x');
	assert(ref.slot() == 0);

	assert(ParseIniParamName(L"w7", &ref));
	assert(ref.idx == 7 && ref.component == IniParamComponent::Type::W);
	// XMFLOAT4-style flat slot: param 7, component w -> 7*4+3:
	assert(ref.slot() == 31);

	assert(ParseIniParamName(L"Z12", &ref));
	assert(ref.idx == 12 && ref.component == IniParamComponent::Type::Z);

	assert(!ParseIniParamName(L"", &ref));
	assert(!ParseIniParamName(L"xx", &ref));
	assert(!ParseIniParamName(L"1x", &ref));
	assert(!ParseIniParamName(L"x-", &ref));
	assert(!ParseIniParamName(L"x ", &ref));

	// Ordering matches member-pointer address order (x < y < z < w):
	const IniParamRef a(1, IniParamComponent::Type::X);
	const IniParamRef b(1, IniParamComponent::Type::Y);
	assert(a < b);
	const IniParamRef c(2, IniParamComponent::Type::X);
	assert(b < c);
}
