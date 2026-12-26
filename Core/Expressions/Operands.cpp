#include "Core/Expressions/Expressions.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"
#include <algorithm>
#include <cassert>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace xxmi {

namespace {

constexpr int FLOATS_PER_ROW = 4;

}

int CheckedIniParamIndex(const float value, const int limit)
{
	return value >= 0 && value < static_cast<float>(limit) ? static_cast<int>(value) : -1;
}

int IndexedIniParamBound::Resolve(const int limit, ExecutionContext *context) const
{
	if (node)
		return CheckedIniParamIndex(node->evaluate(context), limit);

	return literal < limit ? literal : -1;
}

int IndexedIniParam::Row(const int index) const
{
	return component != core::IniParamComponent::Type::INVALID ? index : index / FLOATS_PER_ROW;
}

int IndexedIniParam::Limit(const int rows) const
{
	return component != core::IniParamComponent::Type::INVALID ? rows : rows * FLOATS_PER_ROW;
}

void IndexedIniParam::Reserve() const
{
	const int highest = last ? std::max(first.literal, last->literal) : first.literal;

	if (highest >= 0)
		core_state().config.iniParamsReserved = std::max(core_state().config.iniParamsReserved, Row(highest) + 1);
}

bool IndexedIniParam::Resolve(ExecutionContext *context, int *start, int *end)
{
	const size_t rows = std::min<size_t>(IniParamRows(), MAX_INI_PARAM_ROWS);
	const int limit = Limit(static_cast<int>(rows));
	const unsigned invalid_reads = context ? context->invalid_ini_param_reads : 0;

	*start = first.Resolve(limit, context);
	*end = last ? last->Resolve(limit, context) : *start;

	if (context && invalid_reads != context->invalid_ini_param_reads)
		return false;

	if (*start >= 0 && *end >= *start)
		return true;

	if (!warned) {
		warned = true;
		LogOverlayWarning(L"IniParam target " + name + L" is out of range or reversed (" +
				std::to_wstring(limit) + L" indices available)\n");
	}
	return false;
}

float &IndexedIniParam::At(const int index) const
{
	auto slot = static_cast<size_t>(index);

	if (component != core::IniParamComponent::Type::INVALID)
		slot = static_cast<size_t>(index) * FLOATS_PER_ROW + core::IniParamComponent::IndexOf(component);

	return *IniParamSlot(slot);
}

float IndexedIniParam::Read(ExecutionContext *context)
{
	// Device-only conditions also need to track failed reads inside an index expression.
	if (!context && first.node) {
		ExecutionContext condition_context;
		return Read(&condition_context);
	}

	int index, end;

	if (Resolve(context, &index, &end))
		return At(index);

	if (context)
		++context->invalid_ini_param_reads;

	return 0;
}

}

namespace xxmi {

namespace {

class VariableNode final : public OperandNode {
public:
	explicit VariableNode(float *target) : target(target) {}

	[[nodiscard]] bool allowed_outside_command_list() const override { return true; }
	float evaluate(ExecutionContext *) override { return *target; }

	bool static_evaluate(float *ret, const bool evaluate_variables) override
	{
		if (!evaluate_variables)
			return false;

		*ret = *target;
		return true;
	}

private:
	float *target;
};

enum class CoreValue : uint32_t {
	ResolutionWidth,
	ResolutionHeight,
	Time,
	FrameTime,
	Fps,
	FrameNumber,
	Hunting,
	FrameAnalysis,
	// SLI and stereo are not supported, so they read as a constant zero.
	Unsupported,
};

// Operands cache the state reference once: it never moves,
// and evaluation must not pay for a lookup per node.
class CoreValueOperand final : public OperandNode {
public:
	explicit CoreValueOperand(const CoreValue kind) : kind(kind), state(core_state()) {}

	[[nodiscard]] bool allowed_outside_command_list() const override
	{
		switch (kind) {
		case CoreValue::FrameTime:
		case CoreValue::Fps:
		case CoreValue::FrameAnalysis:
			return false;
		default:
			return true;
		}
	}

	float evaluate(ExecutionContext *) override { return read(); }

	bool static_evaluate(float *ret, const bool evaluate_variables) override
	{
		switch (kind) {
		case CoreValue::Time:
		case CoreValue::FrameTime:
		case CoreValue::FrameNumber:
			if (!evaluate_variables)
				return false;

			*ret = read();
			return true;
		case CoreValue::Hunting:
		case CoreValue::FrameAnalysis:
			// Only ever on while hunting is, so they fold to zero while it is disabled.
			if (state.hunting.hunting != HUNTING_MODE_DISABLED)
				return false;

			*ret = 0;
			return true;
		case CoreValue::Unsupported:
			*ret = 0;
			return true;
		default:
			return false;
		}
	}

private:
	CoreValue kind;
	CoreState &state;

	[[nodiscard]] float read() const
	{
		switch (kind) {
		case CoreValue::ResolutionWidth:
			return static_cast<float>(state.runtime.mResolutionInfo.width);
		case CoreValue::ResolutionHeight:
			return static_cast<float>(state.runtime.mResolutionInfo.height);
		case CoreValue::Time:
			return state.timing.gTime;
		case CoreValue::FrameTime:
			return state.timing.gFrameTime;
		case CoreValue::Fps:
			return state.timing.gFPSCounter.GetFPS();
		case CoreValue::FrameNumber:
			return static_cast<float>(state.timing.frame_no);
		case CoreValue::Hunting:
			return static_cast<float>(state.hunting.hunting);
		case CoreValue::FrameAnalysis:
			return state.analysis.analyse_frame;
		case CoreValue::Unsupported:
			return 0;
		}

		assert(false); // Should never happen.

		return 0;
	}
};

constexpr KeywordRow<CoreValue> core_keywords[] = {
	{.name = L"res_width", .kind = CoreValue::ResolutionWidth},
	{.name = L"res_height", .kind = CoreValue::ResolutionHeight},
	{.name = L"time", .kind = CoreValue::Time},
	{.name = L"frame_time", .kind = CoreValue::FrameTime},
	{.name = L"fps", .kind = CoreValue::Fps},
	{.name = L"frame_number", .kind = CoreValue::FrameNumber},
	{.name = L"hunting", .kind = CoreValue::Hunting},
	{.name = L"frame_analysis", .kind = CoreValue::FrameAnalysis},
	{.name = L"sli", .kind = CoreValue::Unsupported},
	{.name = L"stereo_active", .kind = CoreValue::Unsupported},
	{.name = L"stereo_available", .kind = CoreValue::Unsupported},
};

std::shared_ptr<OperandNode> make_core_value(const uint32_t kind)
{
	return std::make_shared<CoreValueOperand>(static_cast<CoreValue>(kind));
}

std::shared_ptr<OperandNode> resolve_variable(const std::wstring &token, const OperandLookupScope &context)
{
	ScriptVariable *variable = nullptr;

	if (!find_local_variable(token, context.scope, &variable) &&
	    !find_global_variable(token, context.ini_namespace, &variable))
		return nullptr;

	return std::make_shared<VariableNode>(&variable->fval);
}

}

void RegisterCoreOperands(OperandRegistry &registry)
{
	registry.add_resolver(OperandStage::Variable, resolve_variable);
	registry.add_keywords(core_keywords, make_core_value);
}

}

namespace xxmi {

static uint32_t popcount(uint32_t x)
{
	uint32_t count = 0;

	while (x) {
		x &= x - 1;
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

	const CoreState &state = core_state();
	uint32_t seed = state.timing.frame_no;
	seed += 0x9e3779b9 * call_counter++;
	seed ^= static_cast<uint32_t>(state.timing.gSystemTickCount);

	const uint32_t value = hash32(seed);
	const float normalized = static_cast<float>(value & 0x00ffffff) / 16777216.0f;

	return normalized * max * sign;
}

// A plain cast is undefined for NaN and for values the integer type cannot hold.
static int64_t to_integer(const float value, const int64_t lowest, const int64_t highest)
{
	if (std::isnan(value))
		return 0;

	return static_cast<int64_t>(std::clamp(static_cast<double>(value),
			static_cast<double>(lowest), static_cast<double>(highest)));
}

static int32_t to_int32(const float value)
{
	return static_cast<int32_t>(to_integer(value, INT32_MIN, INT32_MAX));
}

// Covers the signed and the unsigned range: a negative value keeps its two's complement bits.
static uint32_t to_uint32(const float value)
{
	return static_cast<uint32_t>(to_integer(value, INT32_MIN, UINT32_MAX));
}

// Only the low five bits count, as in the shift instructions of x86.
static int shift_count(const float value)
{
	return to_int32(value) & 31;
}

// Compares the bit patterns, which tells -0.0 from +0.0.
static uint32_t bits_of(const float value)
{
	return std::bit_cast<uint32_t>(value);
}

// name, level, pattern, expression over lhs and rhs.
// Order within a level matters: the first pattern that matches wins.
#define XXMI_OPERATORS(X) \
	/* Highest precedence, so that negative numbers work. */ \
	X(unary_not,          Unary, L"!",  (!rhs)) \
	X(bitwise_not,        Unary, L"~",  (~to_int32(rhs))) \
	X(unary_negate,       Unary, L"-",  (-rhs)) \
	X(unary_plus,         Unary, L"+",  (+rhs)) \
	X(countbits,          Unary, L"countbits", popcount(to_uint32(rhs))) \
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
	X(left_shift,         Shift, L"<<", (to_int32(lhs) << shift_count(rhs))) \
	X(right_shift,        Shift, L">>", (to_int32(lhs) >> shift_count(rhs))) \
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
	X(bitwise_and,        BitwiseAnd, L"&", (to_int32(lhs) & to_int32(rhs))) \
	X(bitwise_xor,        BitwiseXor, L"^", (to_int32(lhs) ^ to_int32(rhs))) \
	X(bitwise_or,         BitwiseOr,  L"|", (to_int32(lhs) | to_int32(rhs))) \
	X(logical_and,        And, L"&&", (lhs && rhs)) \
	X(logical_or,         Or,  L"||", (lhs || rhs))

#define XXMI_DEFINE_OPERATOR(name, level, pattern, fn) \
	static float apply_##name([[maybe_unused]] float lhs, [[maybe_unused]] float rhs) { return static_cast<float>(fn); }

XXMI_OPERATORS(XXMI_DEFINE_OPERATOR)

#define XXMI_OPERATOR_ENTRY(name, level, pattern, fn) {pattern, OperatorLevel::level, apply_##name, apply_##name == apply_random},

static constexpr OperatorDefinition definitions[] = {
	XXMI_OPERATORS(XXMI_OPERATOR_ENTRY)
};

std::span<const OperatorDefinition> operator_definitions()
{
	return definitions;
}

}
