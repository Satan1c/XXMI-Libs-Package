// Core/FuzzyMatch.cpp
#include "FuzzyMatch.h"

namespace xxmi::core {

FuzzyMatch::FuzzyMatch()
{
	op = FuzzyMatchOp::ALWAYS;
	rhs_type1 = FuzzyMatchOperandType::VALUE;
	rhs_type2 = FuzzyMatchOperandType::VALUE;
	val = 0;
	mask = 0xffffffff;
	numerator = 1;
	denominator = 1;
}

static uint32_t eval_field(const FuzzyMatchOperandType type, const uint32_t val,
		const FuzzyResourceDesc &desc, const FuzzyResolution &resolution)
{
	switch (type) {
		case FuzzyMatchOperandType::VALUE:
			return val;
		case FuzzyMatchOperandType::WIDTH:
			return desc.Width;
		case FuzzyMatchOperandType::HEIGHT:
			return desc.Height;
		case FuzzyMatchOperandType::DEPTH:
			return desc.Depth;
		case FuzzyMatchOperandType::ARRAY:
			return desc.ArraySize;
		case FuzzyMatchOperandType::RES_WIDTH:
			return static_cast<uint32_t>(resolution.width);
		case FuzzyMatchOperandType::RES_HEIGHT:
			return static_cast<uint32_t>(resolution.height);
	}

	return val;
}

bool FuzzyMatch::matches(const uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const
{
	uint32_t effective;

	// Common case:
	if (op == FuzzyMatchOp::ALWAYS)
		return true;

	effective = eval_field(rhs_type1, val, desc, resolution);

	// Second named field, for match_byte_width = res_width * res_height in RE7
	effective *= eval_field(rhs_type2, 1, desc, resolution);

	return matches_common(lhs, effective);
}

bool FuzzyMatch::matches_uint(const uint32_t lhs) const
{
	// Common case:
	if (op == FuzzyMatchOp::ALWAYS)
		return true;

	if (rhs_type1 != FuzzyMatchOperandType::VALUE)
		return false;

	return matches_common(lhs, val);
}

bool FuzzyMatch::matches_common(const uint32_t lhs, uint32_t effective) const
{
	// For now just supporting a single integer numerator and denominator,
	// which should be sufficient to match most aspect ratios, downsampled
	// textures and so on. TODO: Add a full expression evaluator.
	if (!denominator)
		return false;
	effective = effective * numerator / denominator;

	switch (op) {
		case FuzzyMatchOp::ALWAYS:
			// Handled by callers before reaching here
			break;
		case FuzzyMatchOp::EQUAL:
			// Only case that the mask applies to, for flags fields
			return (lhs & mask) == effective;
		case FuzzyMatchOp::LESS:
			return lhs < effective;
		case FuzzyMatchOp::LESS_EQUAL:
			return lhs <= effective;
		case FuzzyMatchOp::GREATER:
			return lhs > effective;
		case FuzzyMatchOp::GREATER_EQUAL:
			return lhs >= effective;
		case FuzzyMatchOp::NOT_EQUAL:
			return lhs != effective;
	}

	return false;
}

} // namespace xxmi
