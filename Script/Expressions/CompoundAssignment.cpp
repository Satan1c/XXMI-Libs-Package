#include "CompoundAssignment.h"

#include <cwchar>
#include <cwctype>

namespace xxmi {

bool SplitCompoundAssignment(const wchar_t *key, const std::wstring &val,
		CompoundAssignment &compound, std::wstring &rhs)
{
	// Longest first so "<<" is not taken as "<":
	static const wchar_t *compound_operators[] = {
		L"**", L"//", L"<<", L">>", L"&&", L"||",
		L"+", L"-", L"*", L"/", L"%", L"&", L"|", L"^",
	};

	// The ini reader split "$x += 1" at the "=",
	// which leaves the operator at the end of the key:
	const size_t key_len = std::wcslen(key);
	for (const wchar_t *candidate : compound_operators) {
		size_t len = std::wcslen(candidate);
		if (key_len > len && !std::wcscmp(key + key_len - len, candidate)) {
			compound.target.assign(key, key_len - len);
			compound.op = candidate;
			rhs = val;
			break;
		}
	}

	if (compound.op.empty() || rhs.empty())
		return false;

	// "$x +" keeps the space before the operator:
	compound.target.erase(compound.target.find_last_not_of(L" \t") + 1);
	return !compound.target.empty();
}

bool IsSingleToken(const std::wstring &target)
{
	int depth = 0;

	for (const wchar_t c : target) {
		if (c == L'[')
			depth++;
		else if (c == L']')
			depth--;
		else if (depth <= 0 && std::iswspace(c))
			return false;
	}

	return true;
}

}
