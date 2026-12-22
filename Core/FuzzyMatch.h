#pragma once

#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include <string_view>
#include <type_traits>

// Fuzzy texture override matching core,
// moved from Graphics/DirectX11/Resources/ResourceHash.cpp
// (FuzzyMatch + matching logic: 1637-1910) and ResourceHash.h (FuzzyMatchOp,
// FuzzyMatchOperandType, FuzzyMatch, FuzzyMatchResourceDesc: 535-628).
//
// The backend keeps its COM-coupled wrapper (FuzzyMatchResourceDesc owns a TextureOverride*);
// this header holds the pure matching logic:
// - FuzzyMatch: the per-field matcher (op/operand/value/mask/fraction).
// - FuzzyResourceDesc: a POD view of the resource-description fields the matcher reads
//   (Usage, BindFlags, CPUAccessFlags, MiscFlags, ByteWidth, StructureByteStride, MipLevels,
//   Format, Width, Height, Depth, ArraySize, SampleDesc_Count, SampleDesc_Quality).
//   The backend fills it from each D3D11_*_DESC before calling matches().
// - FuzzyResolution: the injected resolution source (width/height as int,
//   matching ResolutionInfo's -1 default which converts to UINT_MAX when used as UINT).
//
// The int -> UINT conversion for RES_WIDTH/RES_HEIGHT is load-bearing:
// ResolutionInfo defaults to -1, which becomes UINT_MAX in the matcher.


namespace xxmi::core {

struct FuzzyExpression;

enum class FuzzyMatchOp : uint32_t {
	ALWAYS,
	EQUAL,
	LESS,
	LESS_EQUAL,
	GREATER,
	GREATER_EQUAL,
	NOT_EQUAL,

	// Everything from NEVER on takes the slow path in matches():
	// a failed parse or an impossible range, and a list or range in expression.
	NEVER,
	EXPRESSION,
};

enum class FuzzyMatchOperandType : uint32_t {
	VALUE,
	WIDTH,      // Width, Height & Depth useful for checking
	HEIGHT,     // for square/cube/rectangular textures.
	DEPTH,
	ARRAY,      // Probably not useful, but similar to depth
	RES_WIDTH,  // Useful for detecting full screen buffers
	RES_HEIGHT, // including arbitrary multiples of the resolution
};

// Injected resolution source. int
// (not uint32_t) because ResolutionInfo defaults to -1 and the matcher relies on the int -> UINT conversion.
struct FuzzyResolution {
	int width;
	int height;

	FuzzyResolution() : width(-1), height(-1) {}
	FuzzyResolution(const int w, const int h) : width(w), height(h) {}
};

// POD view of the resource-description fields the matcher reads.
// The backend fills this from D3D11_BUFFER_DESC / TEXTURE1D/2D/3D_DESC before calling FuzzyMatch::matches().
struct FuzzyResourceDesc {
	uint32_t Usage = 0;
	uint32_t BindFlags = 0;
	uint32_t CPUAccessFlags = 0;
	uint32_t MiscFlags = 0;
	uint32_t ByteWidth = 0;
	uint32_t StructureByteStride = 0;
	uint32_t MipLevels = 0;
	uint32_t Format = 0;
	uint32_t Width = 0;
	uint32_t Height = 0;
	uint32_t Depth = 0;
	uint32_t ArraySize = 0;
	uint32_t SampleDesc_Count = 0;
	uint32_t SampleDesc_Quality = 0;
};

class FuzzyMatch {
	[[nodiscard]] bool matches_common(uint32_t lhs, uint32_t effective) const;
	[[nodiscard]] bool matches_special(uint32_t lhs, const FuzzyResourceDesc *desc, const FuzzyResolution *resolution) const;
public:
	FuzzyMatchOp op;
	FuzzyMatchOperandType rhs_type1;
	FuzzyMatchOperandType rhs_type2;

	// TODO: Support more operand types, such as texture/resolution
	// width/height. Maybe for advanced usage even allow an operand to be an ini param,
	// so it can be changed on the fly
	// (might be useful for MEA to replace the mid-game profile switch,
	// but I'd be surprised if there isn't a better way to achieve that).
	uint32_t val;
	uint32_t mask;
	uint32_t numerator;
	uint32_t denominator;

	// Set only when op is EXPRESSION; owned by the expression pool.
	const FuzzyExpression *expression = nullptr;

	FuzzyMatch();
	[[nodiscard]] bool matches(uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const;
	[[nodiscard]] bool matches_uint(uint32_t lhs) const;

	// The values a draw call lookup table can be keyed on:
	// one value for a plain equality, several for a list of them.
	// Returns false for every other match, which needs the full test per draw call.
	[[nodiscard]] bool exact_values(std::vector<uint32_t> &values) const;
	[[nodiscard]] bool operator==(const FuzzyMatch &) const = default;
};

// Resource type codes follow the legacy INI dimension vocabulary.
enum class FuzzyResourceType {
	UNKNOWN, BUFFER, TEXTURE1D, TEXTURE2D, TEXTURE3D,
};

// The per-field constraints and the types of resources that can satisfy them.
struct FuzzyResourceMatch {
	bool matches_buffer = true;
	bool matches_tex1d = true;
	bool matches_tex2d = true;
	bool matches_tex3d = true;

	// TODO: Consider making this a vector we iterate over so we only
	// process tests specified in this texture override
	FuzzyMatch Usage;               // Common
	FuzzyMatch BindFlags;           // Common
	FuzzyMatch CPUAccessFlags;      // Common
	FuzzyMatch MiscFlags;           // Common
	FuzzyMatch ByteWidth;           // Buffer+StructuredBuffer
	FuzzyMatch StructureByteStride; //        StructuredBuffer open question: I think I may have seen this later set to 0 if it was initially set on a regular buffer?
	FuzzyMatch MipLevels;           // 1D+2D+3D open question: need to check what happens for resources created with mips=0 and mips generated later
	FuzzyMatch Format;              // 1D+2D+3D
	FuzzyMatch Width;               // 1D+2D+3D
	FuzzyMatch Height;              //    2D+3D
	FuzzyMatch Depth;               //       3D
	FuzzyMatch ArraySize;           // 1D+2D
	FuzzyMatch SampleDesc_Count;    //    2D
	FuzzyMatch SampleDesc_Quality;  //    2D    open question: can anything change here if count=1?

	void set_resource_type(FuzzyResourceType type);
	bool update_types_matched();

	// True when any field narrows what can match; the format is skipped when include_format is false.
	[[nodiscard]] bool constrains_fields(bool include_format = true) const;

	// Tests every field this resource type has, against the description.
	[[nodiscard]] bool matches(FuzzyResourceType type, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const;
};

} // namespace xxmi

// Lists and ranges for one fuzzy match option:
// "256 | 512", ">= 256 & <= 1024", "256:1024 | 4096", "256:2048 & !1024".
// An expression is an OR of clauses; a clause is an AND of literals.



namespace xxmi::core {

// lower and upper are both tested; upper stays ALWAYS for a literal that is not a range.
// negate inverts the combined result, which is how "!256:512" excludes a range.
struct FuzzyLiteral {
	FuzzyMatch lower;
	FuzzyMatch upper;
	bool negate = false;

	// Set on the last literal of each clause.
	bool ends_clause = false;

	[[nodiscard]] bool matches(uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const;
	[[nodiscard]] bool matches_uint(uint32_t lhs) const;
	[[nodiscard]] bool is_plain() const { return !negate && upper.op == FuzzyMatchOp::ALWAYS; }
	[[nodiscard]] bool operator==(const FuzzyLiteral &) const = default;
};

// The clauses sit one after the other in a single vector, so a match walks flat memory.
struct FuzzyExpression {
	std::vector<FuzzyLiteral> literals;

	[[nodiscard]] bool matches(uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const;
	[[nodiscard]] bool matches_uint(uint32_t lhs) const;
	[[nodiscard]] bool exact_values(std::vector<uint32_t> &values) const;
	[[nodiscard]] bool operator==(const FuzzyExpression &) const = default;
};

// Expressions are immutable and live until the process ends, and equal ones share an entry.
// A FuzzyMatch only holds a pointer, so it stays trivially copyable and destroyed,
// and reloading an unchanged ini does not grow the pool; each edited expression adds one entry of a few hundred bytes.
[[nodiscard]] const FuzzyExpression *InternFuzzyExpression(FuzzyExpression &&expression);

} // namespace xxmi::core

// Parser for the list and range syntax of the match_ options.
// The text of a single term is left to the caller, since each option has its own names and operators.
//
//   list    = clause { "|" clause }          any of the clauses
//   clause  = literal { "&" literal }        all of the literals ("&" binds tighter than "|")
//   literal = [ "!" ] term | bound ":" bound
//
// A range "a:b" is inclusive on both ends, and "!a:b" excludes it.



namespace xxmi::core {

enum class FuzzyListKind {
	// Terms are numeric expressions; ranges and "!" are available.
	NUMBER,
	// Terms are names; "!" excludes one, ranges are an error.
	NAME,
	// Terms are flag sets; only "|" is available.
	FLAGS,
};

// Parses one term into out. Sets error to explain a failure, or leaves it empty when the callback has already reported it.
// A non-owning view of a callable like std::string_view: it must not outlive the callable it was made from.
class FuzzyTermParser {
public:
	template <typename Callable> requires std::is_object_v<Callable>
	FuzzyTermParser(const Callable &callable)
		: context(&callable)
		, call([](const void *self, const std::wstring_view term, FuzzyMatch &out, std::wstring &error) {
			return (*static_cast<const Callable *>(self))(term, out, error);
		})
	{}

	// A temporary would dangle in the stored pointer once its statement ends.
	template <typename Callable> FuzzyTermParser(const Callable &&) = delete;

	bool operator()(const std::wstring_view term, FuzzyMatch &out, std::wstring &error) const
	{
		return call(context, term, out, error);
	}

private:
	const void *context;
	bool (*call)(const void *, std::wstring_view, FuzzyMatch &, std::wstring &);
};

// True when the text needs the list parser; anything else is a single term for the old parser.
[[nodiscard]] bool HasListSyntax(std::wstring_view text);

// Splits at a separator and trims spaces and tabs around each piece. Empty pieces are kept.
[[nodiscard]] std::vector<std::wstring_view> SplitTrimmed(std::wstring_view text, wchar_t separator);

// On failure, out matches nothing and error says why (empty when parse_term has reported it already).
[[nodiscard]] bool ParseFuzzyList(std::wstring_view text, FuzzyListKind kind, const FuzzyTermParser &parse_term,
		FuzzyMatch &out, std::wstring &error);

// Hex hashes joined by "|", each up to max_digits digits with an optional 0x prefix.
[[nodiscard]] bool ParseHashList(std::wstring_view text, size_t max_digits, std::vector<uint64_t> &out, std::wstring &error);

} // namespace xxmi::core
