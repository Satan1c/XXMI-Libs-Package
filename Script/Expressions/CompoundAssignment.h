#pragma once

#include <string>

namespace xxmi {

// "$x += 1" as handed to the assignment parser of its target:
// the target "$x", the operator "+" and the line as written.
struct CompoundAssignment {
	std::wstring target;
	std::wstring op;
	std::wstring line;
};

// Takes the key "$x +" and the value "1" (from "$x += 1") apart:
// fills target and op, and returns the right hand side in `rhs`.
// Returns false when the line is not a compound assignment.
bool SplitCompoundAssignment(const wchar_t *key, const std::wstring &val,
		CompoundAssignment &compound, std::wstring &rhs);

// Whitespace inside brackets belongs to a pool index ($Pool[$i + 1]);
// anywhere else it would leave junk next to the target ("$x ++= 1", "$x foo += 1").
bool IsSingleToken(const std::wstring &target);

}
