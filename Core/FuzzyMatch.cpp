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
	// Common case:
	if (op == FuzzyMatchOp::ALWAYS)
		return true;

	uint32_t effective = eval_field(rhs_type1, val, desc, resolution);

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

void FuzzyResourceMatch::set_resource_type(FuzzyResourceType type)
{
	switch(type) {
		case FuzzyResourceType::BUFFER:
			matches_tex1d = matches_tex2d = matches_tex3d = false;
			return;
		case FuzzyResourceType::TEXTURE1D:
			matches_buffer = matches_tex2d = matches_tex3d = false;
			return;
		case FuzzyResourceType::TEXTURE2D:
			matches_buffer = matches_tex1d = matches_tex3d = false;
			return;
		case FuzzyResourceType::TEXTURE3D:
			matches_buffer = matches_tex1d = matches_tex2d = false;
			return;
		case FuzzyResourceType::UNKNOWN:
			return;
	}
}

bool FuzzyResourceMatch::update_types_matched()
{
	// This will remove the flags for types of resources we cannot match
	// based on what fields we are matching and what resource types they
	// apply to. We do not set a flag if it was already cleared, since the
	// user may have already specified a specific resource type. If we are
	// left with no possible resource types we can match we will return
	// false so that the caller knows this is invalid.

	if (FuzzyMatchOp::ALWAYS != ByteWidth.op
	 || FuzzyMatchOp::ALWAYS != StructureByteStride.op)
		matches_tex1d = matches_tex2d = matches_tex3d = false;

	if (FuzzyMatchOp::ALWAYS != MipLevels.op
	 || FuzzyMatchOp::ALWAYS != Format.op
	 || FuzzyMatchOp::ALWAYS != Width.op)
		matches_buffer = false;

	if (FuzzyMatchOp::ALWAYS != Height.op)
		matches_buffer = matches_tex1d = false;

	if (FuzzyMatchOp::ALWAYS != Depth.op)
		matches_buffer = matches_tex1d = matches_tex2d = false;

	if (FuzzyMatchOp::ALWAYS != ArraySize.op)
		matches_buffer = matches_tex3d = false;

	if (FuzzyMatchOp::ALWAYS != SampleDesc_Count.op
	 || FuzzyMatchOp::ALWAYS != SampleDesc_Quality.op)
		matches_buffer = matches_tex1d = matches_tex3d = false;

	return matches_buffer || matches_tex1d || matches_tex2d || matches_tex3d;
}

} // namespace xxmi
