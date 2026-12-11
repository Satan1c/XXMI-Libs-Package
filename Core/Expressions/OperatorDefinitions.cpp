#include "Operators.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "../State/CoreState.h"

namespace xxmi {

static uint32_t popcount(uint32_t x)
{
	uint32_t count = 0;

	while (x) {
		x &= (x - 1);
		count++;
	}

	return count;
}

static uint32_t hash32(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7feb352d;
	x ^= x >> 15;
	x *= 0x846ca68b;
	x ^= x >> 16;
	return x;
}

static float random_scaled(float max)
{
	static uint32_t call_counter = 0;

	if (max == 0.0f)
		return 0.0f;

	const float sign = max < 0.0f ? -1.0f : 1.0f;
	max = std::fabs(max);

	CoreState &state = core_state();
	uint32_t seed = state.timing.frame_no;
	seed += 0x9e3779b9 * call_counter++;
	seed ^= static_cast<uint32_t>(state.timing.gSystemTickCount);

	const uint32_t value = hash32(seed);
	const float normalized = (value & 0x00ffffff) / 16777216.0f;

	return normalized * max * sign;
}

// Compares the bit patterns, which tells -0.0 from +0.0.
static uint32_t bits_of(float value)
{
	uint32_t bits;

	std::memcpy(&bits, &value, sizeof(bits));
	return bits;
}

// name, level, pattern, expression over lhs and rhs.
// Order within a level matters: the first pattern that matches wins.
#define XXMI_OPERATORS(X) \
	/* Highest precedence, so that negative numbers work. */ \
	X(unary_not,          Unary, L"!",  (!rhs)) \
	X(bitwise_not,        Unary, L"~",  (~(int32_t)rhs)) \
	X(unary_negate,       Unary, L"-",  (-rhs)) \
	X(unary_plus,         Unary, L"+",  (+rhs)) \
	X(countbits,          Unary, L"countbits", popcount((uint32_t)rhs)) \
	X(sin,                Unary, L"sin",   std::sin(rhs)) \
	X(cos,                Unary, L"cos",   std::cos(rhs)) \
	X(tan,                Unary, L"tan",   std::tan(rhs)) \
	X(asin,               Unary, L"asin",  std::asin(rhs)) \
	X(acos,               Unary, L"acos",  std::acos(rhs)) \
	X(atan,               Unary, L"atan",  std::atan(rhs)) \
	X(abs,                Unary, L"abs",   std::abs(rhs)) \
	X(sign,               Unary, L"sign",  (rhs > 0) - (rhs < 0)) \
	X(ceil,               Unary, L"ceil",  std::ceil(rhs)) \
	X(floor,              Unary, L"floor", std::floor(rhs)) \
	X(trunc,              Unary, L"trunc", std::trunc(rhs)) \
	X(round,              Unary, L"round", std::round(rhs)) \
	X(frac,               Unary, L"frac",  rhs - std::floor(rhs)) \
	X(sqrt,               Unary, L"sqrt",  std::sqrt(rhs)) \
	X(rsqrt,              Unary, L"rsqrt", 1.0 / std::sqrt(rhs)) \
	X(exp,                Unary, L"exp",   std::exp(rhs)) \
	X(exp2,               Unary, L"exp2",  std::exp2(rhs)) \
	X(log,                Unary, L"log",   std::log(rhs)) \
	X(log2,               Unary, L"log2",  std::log2(rhs)) \
	X(saturate,           Unary, L"saturate", std::max(0.0f, std::min(rhs, 1.0f))) \
	X(random,             Unary, L"random", random_scaled(rhs)) \
	/* Right-associative and below unary, so that 4**-2 is a square root. */ \
	X(exponent,           Exponent, L"**", std::pow(lhs, rhs)) \
	X(multiplication,     Multiplication, L"*",  (lhs * rhs)) \
	X(division,           Multiplication, L"/",  (lhs / rhs)) \
	X(floor_division,     Multiplication, L"//", std::floor(lhs / rhs)) \
	X(modulus,            Multiplication, L"%",  std::fmod(lhs, rhs)) \
	X(addition,           AddSubtract, L"+", (lhs + rhs)) \
	X(subtraction,        AddSubtract, L"-", (lhs - rhs)) \
	X(left_shift,         Shift, L"<<", ((int32_t)lhs << (int32_t)rhs)) \
	X(right_shift,        Shift, L">>", ((int32_t)lhs >> (int32_t)rhs)) \
	X(less,               Relational, L"<",  (lhs < rhs)) \
	X(less_equal,         Relational, L"<=", (lhs <= rhs)) \
	X(greater,            Relational, L">",  (lhs > rhs)) \
	X(greater_equal,      Relational, L">=", (lhs >= rhs)) \
	/* The triple forms compare bit patterns: the only way to test for the */ \
	/* negative zero that texture filtering uses to mean "nothing bound". */ \
	X(equality,           Equality, L"==",  (lhs == rhs)) \
	X(inequality,         Equality, L"!=",  (lhs != rhs)) \
	X(identical,          Equality, L"===", (bits_of(lhs) == bits_of(rhs))) \
	X(not_identical,      Equality, L"!==", (bits_of(lhs) != bits_of(rhs))) \
	X(bitwise_and,        BitwiseAnd, L"&", ((int32_t)lhs & (int32_t)rhs)) \
	X(bitwise_xor,        BitwiseXor, L"^", ((int32_t)lhs ^ (int32_t)rhs)) \
	X(bitwise_or,         BitwiseOr,  L"|", ((int32_t)lhs | (int32_t)rhs)) \
	X(logical_and,        And, L"&&", (lhs && rhs)) \
	X(logical_or,         Or,  L"||", (lhs || rhs))

#define XXMI_DEFINE_OPERATOR(name, level, pattern, fn) \
	class name##_node final : public OperatorNode { \
	public: \
		using OperatorNode::OperatorNode; \
		float apply([[maybe_unused]] float lhs, [[maybe_unused]] float rhs) override { return (float)(fn); } \
	}; \
	static std::shared_ptr<OperatorNode> create_##name(ExpressionNodePtr lhs, ExpressionNodePtr rhs) \
	{ \
		return std::make_shared<name##_node>(std::move(lhs), std::move(rhs)); \
	}

XXMI_OPERATORS(XXMI_DEFINE_OPERATOR)

#define XXMI_OPERATOR_ENTRY(name, level, pattern, fn) {pattern, OperatorLevel::level, create_##name},

static const OperatorDefinition definitions[] = {
	XXMI_OPERATORS(XXMI_OPERATOR_ENTRY)
};

std::span<const OperatorDefinition> operator_definitions()
{
	return definitions;
}

}
