#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "../../Core/Expressions/OperandRegistry.h"

namespace xxmi {

// A failed parse leaves node null and describes the error:
// `error_pos` is the character offset the message points at.
struct ExpressionParseResult {
	ExpressionNodePtr node;
	std::wstring error;
	std::size_t error_pos = 0;
	// Only ParseCompoundExpression sets it:
	// the error belongs to the target text rather than the right hand side.
	bool error_in_target = false;
};

// Parses an arithmetic expression into an evaluable tree.
// Operand names (variables, keywords, slots) are looked up in the registry,
// which must have been filled before the first parse.
ExpressionParseResult ParseExpression(const std::wstring &expression, const OperandRegistry &registry, const OperandContext &context);

// Parses "target op (rhs)" for a compound assignment such as "$x += 1".
// The right hand side is parsed as a tree of its own, so it is evaluated whole.
ExpressionParseResult ParseCompoundExpression(const std::wstring &target, const std::wstring &op, const std::wstring &rhs,
		const OperandRegistry &registry, const OperandContext &context);

// The float token must be a view of a null-terminated string or its suffix.
bool ParseFloatToken(std::wstring_view input, float &out, std::size_t &length);
bool ParseHashToken(const std::wstring &input, std::uint64_t &out, std::size_t &length);
// Whole-string values used by INI settings and resource declarations.
bool TryParseFloatLiteral(const std::wstring &val, float &out);
bool TryParseIntLiteral(const std::wstring &val, int &out);

}
