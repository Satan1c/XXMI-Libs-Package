#pragma once

// An ini param addressed as `param[index]` or `x[row]`, optionally as a `[first:last]` range.
// `param[index]` counts single floats across rows, `x[row]` counts rows of one component.
// The text is parsed in Script/Expressions/IndexedIniParamParser.h.

#include "Expression.h"
#include "ExpressionNode.h"
#include "OperandNode.h"
#include "../Runtime/ExecutionContext.h"
#include "../IniParam.h"

#include <optional>
#include <string>

namespace xxmi {

// D3D11_REQ_TEXTURE1D_U_DIMENSION: the ini params are uploaded as a 1D texture.
constexpr int MAX_INI_PARAM_ROWS = 16384;

// Validates before converting to int, including for NaN and infinity.
// Returns -1 for an index outside [0, limit).
int CheckedIniParamIndex(float value, int limit);

struct IndexedIniParamBound {
	// Null when the bound is a literal.
	ExpressionNodePtr node;
	int literal = -1;

	int Resolve(int limit, ExecutionContext *context) const;
};

struct IndexedIniParam {
	IndexedIniParamBound first;
	std::optional<IndexedIniParamBound> last;
	// INVALID for `param[index]`.
	core::IniParamComponent::Type component = core::IniParamComponent::Type::INVALID;
	std::wstring name;
	// Resolve() runs every time the command list does, so it warns only once.
	bool warned = false;

	[[nodiscard]] int Row(int index) const;
	[[nodiscard]] int Limit(int rows) const;

	// Literal indices and bounds reserve their rows when the INI loads.
	void Reserve() const;

	// False when an index is out of range, a range is reversed, or a nested read failed.
	bool Resolve(ExecutionContext *context, int *start, int *end);
	[[nodiscard]] float &At(int index) const;
	float Read(ExecutionContext *context);
};

// Reads one element, and needs no command list when its index does not.
class IndexedIniParamOperand final : public OperandNode {
public:
	IndexedIniParam param;

	[[nodiscard]] bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *context) override { return param.Read(context); }
};

// Evaluates an ini param assignment, returning false if a nested indexed read failed.
// Inline so that the commands that use it link without the rest of this file.
inline bool EvaluateIniParamAssignment(Expression &expression, ExecutionContext &context, float *value)
{
	const unsigned invalid_reads = context.invalid_ini_param_reads;

	*value = expression.evaluate(context);
	return invalid_reads == context.invalid_ini_param_reads;
}

}
