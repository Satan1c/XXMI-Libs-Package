// Core/FuzzyMatch.cpp
#include "Core/FuzzyMatch.h"
#include <algorithm>
#include <list>
#include <mutex>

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

	if (op >= FuzzyMatchOp::NEVER)
		return matches_special(lhs, &desc, &resolution);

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

	if (op >= FuzzyMatchOp::NEVER)
		return matches_special(lhs, nullptr, nullptr);

	if (rhs_type1 != FuzzyMatchOperandType::VALUE)
		return false;

	return matches_common(lhs, val);
}

// Without a desc the caller has no resource, so only draw call style values can be tested.
bool FuzzyMatch::matches_special(const uint32_t lhs, const FuzzyResourceDesc *desc, const FuzzyResolution *resolution) const
{
	if (op != FuzzyMatchOp::EXPRESSION || !expression)
		return false;

	return desc ? expression->matches(lhs, *desc, *resolution) : expression->matches_uint(lhs);
}

bool FuzzyMatch::exact_values(std::vector<uint32_t> &values) const
{
	if (op == FuzzyMatchOp::EXPRESSION)
		return expression && expression->exact_values(values);

	if (op != FuzzyMatchOp::EQUAL || rhs_type1 != FuzzyMatchOperandType::VALUE)
		return false;

	values.push_back(val);
	return true;
}

bool FuzzyMatch::matches_common(const uint32_t lhs, uint32_t effective) const
{
	// For now just supporting a single integer numerator and denominator,
	// which should be sufficient to match most aspect ratios,
	// downsampled textures and so on. TODO: Add a full expression evaluator.
	if (!denominator)
		return false;
	effective = effective * numerator / denominator;

	switch (op) {
		case FuzzyMatchOp::ALWAYS:
		case FuzzyMatchOp::NEVER:
		case FuzzyMatchOp::EXPRESSION:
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

bool FuzzyResourceMatch::matches(const FuzzyResourceType type, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const
{
	const auto check = [&](const FuzzyMatch &match, const uint32_t lhs) {
		return match.matches(lhs, desc, resolution);
	};

	const bool type_allowed = (type == FuzzyResourceType::BUFFER && matches_buffer)
		|| (type == FuzzyResourceType::TEXTURE1D && matches_tex1d)
		|| (type == FuzzyResourceType::TEXTURE2D && matches_tex2d)
		|| (type == FuzzyResourceType::TEXTURE3D && matches_tex3d);

	if (!type_allowed)
		return false;

	if (!check(Usage, desc.Usage) || !check(BindFlags, desc.BindFlags)
	 || !check(CPUAccessFlags, desc.CPUAccessFlags) || !check(MiscFlags, desc.MiscFlags))
		return false;

	if (type == FuzzyResourceType::BUFFER)
		return check(ByteWidth, desc.ByteWidth) && check(StructureByteStride, desc.StructureByteStride);

	if (!check(MipLevels, desc.MipLevels) || !check(Format, desc.Format) || !check(Width, desc.Width))
		return false;

	switch (type) {
		case FuzzyResourceType::TEXTURE1D:
			return check(ArraySize, desc.ArraySize);
		case FuzzyResourceType::TEXTURE2D:
			return check(Height, desc.Height) && check(ArraySize, desc.ArraySize)
				&& check(SampleDesc_Count, desc.SampleDesc_Count)
				&& check(SampleDesc_Quality, desc.SampleDesc_Quality);
		case FuzzyResourceType::TEXTURE3D:
			return check(Height, desc.Height) && check(Depth, desc.Depth);
		default:
			return false;
	}
}

bool FuzzyResourceMatch::constrains_anything() const
{
	if (!(matches_buffer && matches_tex1d && matches_tex2d && matches_tex3d))
		return true;

	const FuzzyMatch *const fields[] = {
		&Usage, &BindFlags, &CPUAccessFlags, &MiscFlags, &ByteWidth, &StructureByteStride, &MipLevels,
		&Format, &Width, &Height, &Depth, &ArraySize, &SampleDesc_Count, &SampleDesc_Quality,
	};
	for (const FuzzyMatch *field : fields) {
		if (field->op != FuzzyMatchOp::ALWAYS)
			return true;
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
	// This will remove the flags for types of resources we cannot match based on what fields we are matching and what resource types they apply to.
	// We do not set a flag if it was already cleared, since the user may have already specified a specific resource type.
	// If we are left with no possible resource types we can match we will return false so that the caller knows this is invalid.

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

namespace xxmi::core {

namespace {

// A draw call has no resource to read a field from, so a literal that needs one never matches.
// This holds under negation too: "!width:height" must not pass for draw calls.
bool needs_resource(const FuzzyMatch &match)
{
	return match.op != FuzzyMatchOp::ALWAYS
		&& (match.rhs_type1 != FuzzyMatchOperandType::VALUE || match.rhs_type2 != FuzzyMatchOperandType::VALUE);
}

// A failed literal skips the rest of its clause; one passing clause is enough.
template <typename Test>
bool any_clause_passes(const std::vector<FuzzyLiteral> &literals, const Test &test)
{
	bool clause_passes = true;

	for (const FuzzyLiteral &literal : literals) {
		clause_passes = clause_passes && test(literal);
		if (!literal.ends_clause)
			continue;

		if (clause_passes)
			return true;
		clause_passes = true;
	}

	return false;
}

struct ExpressionPool {
	std::mutex lock;
	std::list<FuzzyExpression> expressions;
};

// Never destroyed: matchers on other threads may still read the pool while the process shuts down.
ExpressionPool &pool()
{
	static ExpressionPool *const instance = new ExpressionPool;
	return *instance;
}

} // namespace

bool FuzzyLiteral::matches(const uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const
{
	const bool inside = lower.matches(lhs, desc, resolution) && upper.matches(lhs, desc, resolution);
	return inside != negate;
}

bool FuzzyLiteral::matches_uint(const uint32_t lhs) const
{
	if (needs_resource(lower) || needs_resource(upper))
		return false;

	const bool inside = lower.matches_uint(lhs) && upper.matches_uint(lhs);
	return inside != negate;
}

bool FuzzyExpression::matches(const uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const
{
	return any_clause_passes(literals, [&](const FuzzyLiteral &literal) { return literal.matches(lhs, desc, resolution); });
}

bool FuzzyExpression::matches_uint(const uint32_t lhs) const
{
	return any_clause_passes(literals, [&](const FuzzyLiteral &literal) { return literal.matches_uint(lhs); });
}

bool FuzzyExpression::exact_values(std::vector<uint32_t> &values) const
{
	std::vector<uint32_t> found;

	for (const FuzzyLiteral &literal : literals) {
		const FuzzyMatch &term = literal.lower;
		const bool exact = literal.ends_clause && literal.is_plain() && term.op == FuzzyMatchOp::EQUAL
			&& term.rhs_type1 == FuzzyMatchOperandType::VALUE;
		if (!exact)
			return false;
		found.push_back(term.val);
	}

	// A repeated value would index the same override twice under one key.
	std::sort(found.begin(), found.end());
	found.erase(std::unique(found.begin(), found.end()), found.end());

	values.insert(values.end(), found.begin(), found.end());
	return !found.empty();
}

const FuzzyExpression *InternFuzzyExpression(FuzzyExpression &&expression)
{
	ExpressionPool &shared = pool();
	const std::lock_guard<std::mutex> guard(shared.lock);

	const auto known = std::find(shared.expressions.begin(), shared.expressions.end(), expression);
	if (known != shared.expressions.end())
		return &*known;

	return &shared.expressions.emplace_back(std::move(expression));
}

} // namespace xxmi::core

namespace xxmi::core {

namespace {

// Trimming uses plain loops: the std::wstring_view find_first_not_of family pulls a vectorised search into the binary.
bool is_blank(const wchar_t c)
{
	return c == L' ' || c == L'\t';
}

std::wstring_view trim(std::wstring_view text)
{
	while (!text.empty() && is_blank(text.front()))
		text.remove_prefix(1);
	while (!text.empty() && is_blank(text.back()))
		text.remove_suffix(1);

	return text;
}

bool contains(const std::wstring_view text, const wchar_t c)
{
	for (const wchar_t each : text) {
		if (each == c)
			return true;
	}

	return false;
}

bool is_operator_start(const wchar_t c)
{
	return c == L'<' || c == L'>' || c == L'=' || c == L'!';
}

FuzzyMatch never_matches()
{
	FuzzyMatch match;
	match.op = FuzzyMatchOp::NEVER;
	return match;
}

bool fail(std::wstring &error, const wchar_t *message)
{
	error = message;
	return false;
}

// The message, then the text it is about in quotes.
bool fail(std::wstring &error, const wchar_t *message, const std::wstring_view text)
{
	error = message;
	error += L" \"";
	error += text;
	error += L'"';
	return false;
}

bool parse_bound(const std::wstring_view text, const FuzzyTermParser &parse_term, const FuzzyMatchOp op,
		FuzzyMatch &out, std::wstring &error)
{
	if (text.empty() || is_operator_start(text.front()))
		return fail(error, L"A range needs a plain value on each side of the ':', got", text);

	if (!parse_term(text, out, error))
		return false;

	out.op = op;
	return true;
}

bool is_empty_range(const FuzzyMatch &lower, const FuzzyMatch &upper)
{
	const bool plain = lower.rhs_type1 == FuzzyMatchOperandType::VALUE && lower.rhs_type2 == FuzzyMatchOperandType::VALUE
		&& upper.rhs_type1 == FuzzyMatchOperandType::VALUE && upper.rhs_type2 == FuzzyMatchOperandType::VALUE;

	// The bounds are scaled by their own fractions, so compare what the matcher would compare.
	const auto scaled = [](const FuzzyMatch &m) {
		return m.denominator ? static_cast<uint64_t>(m.val) * m.numerator / m.denominator : 0;
	};

	return plain && scaled(lower) > scaled(upper);
}

bool parse_range(std::wstring_view text, const FuzzyTermParser &parse_term, FuzzyLiteral &out, std::wstring &error)
{
	if (text.front() == L'!') {
		out.negate = true;
		text = trim(text.substr(1));
	}

	const size_t colon = text.find(L':');
	if (contains(text.substr(colon + 1), L':'))
		return fail(error, L"A range has a single ':' in", text);

	if (!parse_bound(trim(text.substr(0, colon)), parse_term, FuzzyMatchOp::GREATER_EQUAL, out.lower, error)
	 || !parse_bound(trim(text.substr(colon + 1)), parse_term, FuzzyMatchOp::LESS_EQUAL, out.upper, error))
		return false;

	if (is_empty_range(out.lower, out.upper))
		return fail(error, L"The range is empty, the lower bound is above the upper bound:", text);

	return true;
}

bool parse_name(std::wstring_view text, const FuzzyTermParser &parse_term, FuzzyLiteral &out, std::wstring &error)
{
	const bool exclude = !text.empty() && text.front() == L'!';
	if (exclude)
		text = trim(text.substr(1));

	if (!parse_term(text, out.lower, error))
		return false;

	if (exclude)
		out.lower.op = FuzzyMatchOp::NOT_EQUAL;
	return true;
}

bool parse_literal(const std::wstring_view text, const FuzzyListKind kind, const FuzzyTermParser &parse_term,
		FuzzyLiteral &out, std::wstring &error)
{
	if (text.empty())
		return fail(error, L"Empty term in the list");

	const bool has_range = contains(text, L':');
	if (kind == FuzzyListKind::NAME) {
		if (has_range)
			return fail(error, L"A name cannot be used in a range:", text);
		return parse_name(text, parse_term, out, error);
	}

	if (has_range)
		return parse_range(text, parse_term, out, error);

	return parse_term(text, out.lower, error);
}

bool parse_clause(const std::wstring_view text, const FuzzyListKind kind, const FuzzyTermParser &parse_term,
		std::vector<FuzzyLiteral> &out, std::wstring &error)
{
	for (const std::wstring_view part : SplitTrimmed(text, L'&')) {
		FuzzyLiteral literal;
		if (!parse_literal(part, kind, parse_term, literal, error))
			return false;
		out.push_back(literal);
	}

	return true;
}

bool parse_flag_alternative(const std::wstring_view text, const FuzzyTermParser &parse_term,
		std::vector<FuzzyLiteral> &out, std::wstring &error)
{
	if (contains(text, L'&') || contains(text, L':'))
		return fail(error, L"Flags only support '|' between alternatives:", text);
	if (text.empty())
		return fail(error, L"Empty term in the list");

	FuzzyLiteral literal;
	if (!parse_term(text, literal.lower, error))
		return false;

	out.push_back(literal);
	return true;
}

bool parse_expression(const std::wstring_view text, const FuzzyListKind kind, const FuzzyTermParser &parse_term,
		FuzzyExpression &out, std::wstring &error)
{
	for (const std::wstring_view part : SplitTrimmed(text, L'|')) {
		const bool ok = kind == FuzzyListKind::FLAGS
			? parse_flag_alternative(part, parse_term, out.literals, error)
			: parse_clause(part, kind, parse_term, out.literals, error);
		if (!ok)
			return false;

		out.literals.back().ends_clause = true;
	}

	return true;
}

// One plain term needs no expression, so it keeps the cheap single value path.
FuzzyMatch finish(FuzzyExpression &&expression)
{
	if (expression.literals.size() == 1 && expression.literals[0].is_plain())
		return expression.literals[0].lower;

	FuzzyMatch match;
	match.op = FuzzyMatchOp::EXPRESSION;
	match.expression = InternFuzzyExpression(std::move(expression));
	return match;
}

int hex_digit(const wchar_t c)
{
	if (c >= L'0' && c <= L'9')
		return c - L'0';
	if (c >= L'a' && c <= L'f')
		return c - L'a' + 10;
	if (c >= L'A' && c <= L'F')
		return c - L'A' + 10;
	return -1;
}

bool parse_hash(std::wstring_view text, const size_t max_digits, uint64_t &out, std::wstring &error)
{
	if (text.size() > 2 && text[0] == L'0' && (text[1] == L'x' || text[1] == L'X'))
		text.remove_prefix(2);

	if (text.empty() || text.size() > max_digits)
		return fail(error, (L"A hash has 1 to " + std::to_wstring(max_digits) + L" hex digits, got").c_str(), text);

	uint64_t value = 0;
	for (const wchar_t c : text) {
		const int digit = hex_digit(c);
		if (digit < 0)
			return fail(error, L"Not a hex hash:", text);
		value = value << 4 | static_cast<uint64_t>(digit);
	}

	out = value;
	return true;
}

} // namespace

bool HasListSyntax(const std::wstring_view text)
{
	return contains(text, L'|') || contains(text, L'&') || contains(text, L':');
}

std::vector<std::wstring_view> SplitTrimmed(const std::wstring_view text, const wchar_t separator)
{
	std::vector<std::wstring_view> parts;

	size_t start = 0;
	for (;;) {
		const size_t end = text.find(separator, start);
		if (end == std::wstring_view::npos) {
			parts.push_back(trim(text.substr(start)));
			return parts;
		}

		parts.push_back(trim(text.substr(start, end - start)));
		start = end + 1;
	}
}

bool ParseFuzzyList(const std::wstring_view text, const FuzzyListKind kind, const FuzzyTermParser &parse_term,
		FuzzyMatch &out, std::wstring &error)
{
	FuzzyExpression expression;
	error.clear();

	if (!parse_expression(text, kind, parse_term, expression, error)) {
		out = never_matches();
		return false;
	}

	out = finish(std::move(expression));
	return true;
}

bool ParseHashList(const std::wstring_view text, const size_t max_digits, std::vector<uint64_t> &out, std::wstring &error)
{
	std::vector<uint64_t> hashes;

	for (const std::wstring_view part : SplitTrimmed(text, L'|')) {
		uint64_t hash = 0;
		if (!parse_hash(part, max_digits, hash, error))
			return false;
		hashes.push_back(hash);
	}

	out = std::move(hashes);
	return true;
}

} // namespace xxmi::core
