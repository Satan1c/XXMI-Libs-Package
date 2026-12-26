#include "Script/Ini/SectionParse.h"

#include "Core/Values.h"
#include "Core/FuzzyMatch.h"
#include "Core/Text.h"
#include "Script/Ini/ResourceDesc.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Ini/ResourceMatchNames.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <sstream>

namespace xxmi {

using std::wstring;
using core::FuzzyMatch;
using core::FuzzyMatchOp;
using core::FuzzyMatchOperandType;
using core::FuzzyResourceMatch;
using core::FuzzyResourceType;

// For fuzzy matching instead of using hash. Using terms consistent with [Resource] section.
// TODO: Consider providing MS naming aliases.
// If any of these appear in a section that also contains a hash= the parser will issue an error,
// since hash is always a specific match they cannot be mixed.
// Macro so this can be included in multiple string lists.
#define TEXTURE_OVERRIDE_FUZZY_MATCHES \
	L"match_type", \
	L"match_usage", \
	L"match_bind_flags", \
	L"match_cpu_access_flags", \
	L"match_misc_flags", \
	L"match_byte_width", \
	L"match_stride", \
	L"match_mips", \
	L"match_format", \
	L"match_width", \
	L"match_height", \
	L"match_depth", \
	L"match_array", \
	L"match_msaa", \
	L"match_msaa_quality"

// These match the draw context,
// and may be used in conjunction with either hash or fuzzy description matching:
#define TEXTURE_OVERRIDE_DRAW_CALL_MATCHES \
	L"match_first_vertex", \
	L"match_first_index", \
	L"match_first_instance", \
	L"match_vertex_count", \
	L"match_index_count", \
	L"match_instance_count"

// List of keys in [TextureOverride] sections that are processed in this function.
// Used by ParseCommandList to find any unrecognised lines.
const wchar_t *TextureOverrideIniKeys[] = {
	L"hash",
	L"format",
	L"width",
	L"height",
	L"width_multiply",
	L"height_multiply",
	L"override_byte_stride",
	L"override_vertex_count",
	L"uav_byte_stride",
	L"iteration",
	L"filter_index",
	L"expand_region_copy",
	L"deny_cpu_read",
	L"match_priority",
	TEXTURE_OVERRIDE_FUZZY_MATCHES,
	TEXTURE_OVERRIDE_DRAW_CALL_MATCHES,
	nullptr
};
// List of keys for fuzzy matching that cannot be used together with hash:
static const wchar_t *TextureOverrideFuzzyMatchesIniKeys[] = {
	TEXTURE_OVERRIDE_FUZZY_MATCHES,
	nullptr
};

static bool parse_fuzzy_numeric_match_expression_error(const wchar_t *text, const TextureOverrideParsePolicy &policy)
{
	wstring message = L"Unable to parse expression - must be in the simple form:\n"
		L"    [ operator ] value | field_name [ * field_name ] [ * multiplier ] [ / divider ]\n"
		L"    Parse error on text: \"";
	message += text;
	message += L"\"\n";
	policy.warn(message);
	return false;
}

static bool parse_fuzzy_field_name(const wchar_t **ptr, FuzzyMatchOperandType *field_type)
{
	bool ret;

	// whitespace
	for (; **ptr == L' '; ++*ptr);

	const wchar_t *const name = *ptr;

	if (!wcsncmp(*ptr, L"width", 5)) {
		*field_type = FuzzyMatchOperandType::WIDTH;
		*ptr += 5;
	} else if (!wcsncmp(*ptr, L"height", 6)) {
		*field_type = FuzzyMatchOperandType::HEIGHT;
		*ptr += 6;
	} else if (!wcsncmp(*ptr, L"depth", 5)) {
		*field_type = FuzzyMatchOperandType::DEPTH;
		*ptr += 5;
	} else if (!wcsncmp(*ptr, L"array", 5)) {
		*field_type = FuzzyMatchOperandType::ARRAY;
		*ptr += 5;
	} else if (!wcsncmp(*ptr, L"res_width", 9)) {
		*field_type = FuzzyMatchOperandType::RES_WIDTH;
		*ptr += 9;
	} else if (!wcsncmp(*ptr, L"res_height", 10)) {
		*field_type = FuzzyMatchOperandType::RES_HEIGHT;
		*ptr += 10;
	}

	// Check field name terminated by whitespace or the next operator
	ret = (**ptr == L'\0' || **ptr == L' ' || (*ptr != name && (**ptr == L'*' || **ptr == L'/')));

	// whitespace
	for (; **ptr == L' '; ++*ptr);

	return ret;
}

// operator. Make sure to check <= before < because of overlapping prefix:
static void parse_fuzzy_operator(const wchar_t **ptr, FuzzyMatch *matcher)
{
	if (!wcsncmp(*ptr, L"<=", 2)) {
		matcher->op = FuzzyMatchOp::LESS_EQUAL;
		*ptr += 2;
	} else if (!wcsncmp(*ptr, L">=", 2)) {
		matcher->op = FuzzyMatchOp::GREATER_EQUAL;
		*ptr += 2;
	} else if (!wcsncmp(*ptr, L"=", 1)) {
		matcher->op = FuzzyMatchOp::EQUAL;
		(*ptr)++;
	} else if (!wcsncmp(*ptr, L"!", 1)) {
		matcher->op = FuzzyMatchOp::NOT_EQUAL;
		(*ptr)++;
	} else if (!wcsncmp(*ptr, L"<", 1)) {
		matcher->op = FuzzyMatchOp::LESS;
		(*ptr)++;
	} else if (!wcsncmp(*ptr, L">", 1)) {
		matcher->op = FuzzyMatchOp::GREATER;
		(*ptr)++;
	} else {
		matcher->op = FuzzyMatchOp::EQUAL;
	}
}

// "* numerator" or "* field_name [ * numerator ]" after the first field name.
static bool parse_fuzzy_numerator(const wchar_t **ptr, FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy)
{
	int len;

	if (**ptr != L'*')
		return true;

	int ret = ScanNumbers(++*ptr, L"%u%n", &matcher->numerator, &len);

	if (ret != 0 && ret != EOF) {
		*ptr += len;
		return true;
	}

	// No numerator (yet?). Check for 2nd named field?
	// In RE7: 'match_byte_width = res_width * res_height'
	if (!parse_fuzzy_field_name(ptr, &matcher->rhs_type2))
		return parse_fuzzy_numeric_match_expression_error(*ptr, policy);

	// numerator?
	if (**ptr == L'*') {
		ret = ScanNumbers(++*ptr, L"%u%n", &matcher->numerator, &len);

		if (ret == 0 || ret == EOF)
			return parse_fuzzy_numeric_match_expression_error(*ptr, policy);
		*ptr += len;
	}

	return true;
}

// An optional "/ divider", after which nothing may follow.
static bool parse_fuzzy_denominator(const wchar_t **ptr, FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy)
{
	int len;

	if (**ptr == L'/') {
		const int ret = ScanNumbers(++*ptr, L"%u%n", &matcher->denominator, &len);

		if (ret == 0 || ret == EOF)
			return parse_fuzzy_numeric_match_expression_error(*ptr, policy);

		if (matcher->denominator == 0) {
			matcher->denominator = 1;
			policy.warn(wstring(L"Denominator is zero: ") + *ptr + L"\n");

			return true;
		}

		*ptr += len;
	}

	if (**ptr)
		return parse_fuzzy_numeric_match_expression_error(*ptr, policy);

	return true;
}

// A single term, which reports its own errors. Returns false when it could not parse the text.
static bool parse_fuzzy_numeric_term(const wchar_t *setting, FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy)
{
	const wchar_t *ptr = setting;
	int ret, len;

	// For now we're just supporting fairly simple expressions in the form:
	//
	//   [ operator ] ( value | ( field_name [ * multiplier ] [ / divider ] ) )
	//
	//     operator   =   "=" | "!" | "<" | ">" | "<=" | ">="
	//     field_name =   "width" | "height" | "depth" | "array" | "res_width" | "res_height"
	//     value, multiplier and divider are integers.
	//
	// That should be enough to match most things we need, including aspect ratios, downsampled resources, etc.
	// We can add a full expression parser later if we really want.

	parse_fuzzy_operator(&ptr, matcher);

	// whitespace
	for (; *ptr == L' '; ptr++);

	// Try parsing remaining string as integer. Has to reach end of string.
	ret = ScanNumbers(ptr, L"%u%n", &matcher->val, &len);

	if (ret != 0 && ret != EOF && len == wcslen(ptr))
		return true;

	// field_name
	if (!parse_fuzzy_field_name(&ptr, &matcher->rhs_type1))
		return parse_fuzzy_numeric_match_expression_error(ptr, policy);

	if (!parse_fuzzy_numerator(&ptr, matcher, policy))
		return false;

	// whitespace
	for (; *ptr == L' '; ptr++);

	return parse_fuzzy_denominator(&ptr, matcher, policy);
}

// Names take "|" and "!" as well, so "!" alone already makes a list.
static bool has_list_syntax(const wchar_t *setting, const core::FuzzyListKind kind)
{
	if (core::HasListSyntax(setting))
		return true;

	return kind == core::FuzzyListKind::NAME && wcschr(setting, L'!');
}

// A failed list matches nothing, and says why unless the term parser has already.
// A key and section name the ini line in the warning.
static void parse_match_list(const wchar_t *setting, const core::FuzzyListKind kind,
		const core::FuzzyTermParser &parse_term, FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy,
		const wchar_t *section = nullptr, const wchar_t *key = nullptr)
{
	wstring error;
	FuzzyMatch parsed;

	if (!core::ParseFuzzyList(setting, kind, parse_term, parsed, error) && !error.empty()) {
		wstring message = L"Unable to parse ";
		if (key) {
			message += key;
			message += L" ";
		}
		message += L"\"";
		message += setting;
		message += L"\": ";
		message += error;
		message += L"\n";
		if (section) {
			message += L" - [";
			message += section;
			message += L"]\n";
		}
		policy.warn(message);
	}

	*matcher = std::move(parsed);
}

void ParseFuzzyNumericMatchExpression(const wchar_t *setting, FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy)
{
	if (!has_list_syntax(setting, core::FuzzyListKind::NUMBER)) {
		parse_fuzzy_numeric_term(setting, matcher, policy);
		return;
	}

	const auto parse_term = [&policy](const std::wstring_view term, FuzzyMatch &out, wstring &) {
		return parse_fuzzy_numeric_term(wstring(term).c_str(), &out, policy);
	};
	parse_match_list(setting, core::FuzzyListKind::NUMBER, parse_term, matcher, policy);
}

void ParseDrawCallMatch(const wchar_t *id, core::DrawCallMatch *match, const TextureOverrideParsePolicy &policy)
{
	// A table keeps the per-key parsing in one place instead of inlining it once per key.
	static const struct {
		const wchar_t *key;

		FuzzyMatch core::DrawCallMatch::*field;
	} options[] = {
		{L"match_first_vertex", &core::DrawCallMatch::match_first_vertex},
		{L"match_first_index", &core::DrawCallMatch::match_first_index},
		{L"match_first_instance", &core::DrawCallMatch::match_first_instance},
		{L"match_vertex_count", &core::DrawCallMatch::match_vertex_count},
		{L"match_index_count", &core::DrawCallMatch::match_index_count},
		{L"match_instance_count", &core::DrawCallMatch::match_instance_count},
	};

	wchar_t setting[INI_SETTINGS_BUFFER];

	for (const auto &option : options) {
		if (!GetIniStringAndLog(id, option.key, 0, setting, INI_SETTINGS_BUFFER))
			continue;

		ParseFuzzyNumericMatchExpression(setting, &(match->*option.field), policy);
		match->has_draw_context_match = true;
	}
}

static bool has_vertex_limit_raise_keyword(const wstring &section)
{
	constexpr std::wstring_view keyword = L"VertexLimitRaise";

	return !std::ranges::search(section, keyword, {}, towlower, towlower).empty();
}

// Handle buffer resize aka vertex limit raise feature; a bad key leaves the buffer at its original size.
static void parse_buffer_resize(const wchar_t *id, TextureOverride *override, const TextureOverrideParsePolicy &policy)
{
	bool found;

	const int override_vertex_count = GetIniInt(id, L"override_vertex_count", -1, &found);
	if (override_vertex_count > 0) {
		// Ensure that stride is specified.
		const int override_byte_stride = GetIniInt(id, L"override_byte_stride", -1, nullptr);
		if (override_byte_stride <= 0) {
			policy.dire(L"Failed to detect stride for override_vertex_count=" + std::to_wstring(override_vertex_count)
				+ L", please set override_byte_stride!\n - [" + override->ini_section + L"]\n");
			return;
		}
		int byte_width = 0;
		if (!checked_int_product(override_byte_stride, override_vertex_count, &byte_width)) {
			policy.dire(L"override_byte_stride * override_vertex_count does not fit in 32 bits, skipping the resize.\n - ["
				+ override->ini_section + L"]\n");
			return;
		}

		// Override buffer size according to section params.
		override->override_byte_width = byte_width;

		// Handle UAV resize
		const int uav_byte_stride = GetIniInt(id, L"uav_byte_stride", -1, &found);
		if (uav_byte_stride > 0) {
			// Use StructureByteStride override (useful when actual buffer stride is different from the one declared by a game)
			override->override_num_elements = byte_width / uav_byte_stride;
		} else {
			// Use VertexCount override
			override->override_num_elements = override_vertex_count;
		}
	} else if (has_vertex_limit_raise_keyword(override->ini_section)) {
		// Fall back to ~8MB buffer to mimic original GIMI behaviour if `VertexLimitRaise` keyword is found in the section header.
		override->override_byte_width = 8800000;
	} else {
		// Do not override original buffer size.
		override->override_byte_width = -1;
	}
}

static void parse_iterations(const wchar_t *id, TextureOverride *override, const TextureOverrideParsePolicy &policy)
{
	wchar_t setting[INI_SETTINGS_BUFFER];

	if (!GetIniString(id, L"Iteration", 0, setting, INI_SETTINGS_BUFFER))
		return;

	// TODO: This supports more iterations than the
	// ShaderOverride iteration parameter, and it's not clear why there is a difference.
	// This seems like the better way, but should change it to use my list parsing code,
	// rather than hard coding a maximum of 10 supported iterations.
	override->iterations.clear();
	override->iterations.push_back(0);
	int values[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	ScanNumbers(setting, L"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", values + 0, values + 1, values + 2, values + 3, values + 4, values + 5, values + 6, values + 7, values + 8, values + 9);
	for (int j = 0; j < 10; ++j)
	{
		if (values[j] <= 0) break;
		override->iterations.push_back(values[j]);
		policy.log(L"  Iteration=" + std::to_wstring(values[j]) + L"\n");
	}
}

// These keys apply when the game creates the resource, and there is no draw call to match at that point.
static void warn_of_unused_creation_keys(const wchar_t *id, const TextureOverride &override, const TextureOverrideParsePolicy &policy)
{
	const bool changes_desc = override.format != -1 || override.width != -1 || override.height != -1
		|| override.width_multiply != 1.0f || override.height_multiply != 1.0f;

	if (override.has_draw_context_match && changes_desc)
		policy.warn(wstring(L"format, width, height, width_multiply and height_multiply do nothing"
			L" in a section with draw call match options\n - [") + id + L"]\n");
}

void ParseTextureOverrideCommon(const wchar_t *id, TextureOverride *override, bool allow_buffer_resize, const TextureOverrideParsePolicy &policy)
{
	bool found;

	// Priority can be used for both fuzzy resource description matching and draw context matching.
	// It can also indicate that a duplicate hash is intentional, since it defines an order between the sections.
	override->priority = GetIniInt(id, L"match_priority", 0, &found);
	if (found)
		override->has_match_priority = true;

	override->format = GetIniInt(id, L"Format", -1, nullptr);
	override->width = GetIniInt(id, L"Width", -1, nullptr);
	override->height = GetIniInt(id, L"Height", -1, nullptr);
	override->width_multiply = GetIniFloat(id, L"width_multiply", 1.0f, nullptr);
	override->height_multiply = GetIniFloat(id, L"height_multiply", 1.0f, nullptr);

	if (allow_buffer_resize)
		parse_buffer_resize(id, override, policy);

	parse_iterations(id, override, policy);

	override->filter_index = GetIniFloat(id, L"filter_index", FLT_MAX, nullptr);

	override->expand_region_copy = GetIniBool(id, L"expand_region_copy", false, nullptr);
	override->deny_cpu_read = GetIniBool(id, L"deny_cpu_read", false, nullptr);

	ParseDrawCallMatch(id, override, policy);
	warn_of_unused_creation_keys(id, *override, policy);
}

bool TextureOverrideHasFuzzyKeys(const IniSections &sections, const wchar_t *section)
{
	int i;

	const auto found = sections.find(section);
	if (found == sections.end())
		return false;

	for (i = 0; TextureOverrideFuzzyMatchesIniKeys[i]; i++) {
		if (found->second.kv_map.count(TextureOverrideFuzzyMatchesIniKeys[i]))
			return true;
	}

	return false;
}

static void log_flags(unsigned value, unsigned mask, const TextureOverrideParsePolicy &policy)
{
	wchar_t text[48];
	std::swprintf(text, std::size(text), L"    Using: 0x%08x / 0x%08x\n", value, mask);
	policy.log(text);
}

// Looks one flag name up in its enum table; 0 when the name is unknown.
using FlagLookup = unsigned (*)(const wchar_t *name);

template <class T>
static unsigned lookup_flag(EnumName_t<const wchar_t *, T> const *enum_names, const wchar_t *name)
{
	return static_cast<unsigned>(core::lookup_enum_val<const wchar_t *, T>(enum_names, name, static_cast<T>(0)));
}

static unsigned lookup_bind_flag(const wchar_t *name) { return lookup_flag(CustomResourceBindFlagNames, name); }
static unsigned lookup_cpu_access_flag(const wchar_t *name) { return lookup_flag(ResourceCPUAccessFlagNames, name); }
static unsigned lookup_misc_flag(const wchar_t *name) { return lookup_flag(ResourceMiscFlagNames, name); }

static bool parse_masked_flags_field(const wstring &setting, unsigned *val, unsigned *mask,
		const FlagLookup lookup, const TextureOverrideParsePolicy &policy)
{
	std::vector<std::wstring> tokens;
	std::wstring token;
	int ret, len1 = 0, len2 = 0;
	unsigned i;
	bool use_mask = false;
	bool set;
	unsigned tmp;

	// Allow empty strings and 0 to indicate it matches 0 / 0xffffffff:
	if (!setting.size() || !setting.compare(L"0")) {
		*val = 0;
		*mask = 0xffffffff;
		log_flags(*val, *mask, policy);
		return true;
	}

	// Try parsing the field as a hex string with an optional mask:
	ret = ScanNumbers(setting.c_str(), L"0x%x%n / 0x%x%n", val, &len1, mask, &len2);
	if (ret != 0 && ret != EOF && (len1 == setting.length() || len2 == setting.length())) {
		if (ret == 2)
			*mask = 0xffffffff;
		log_flags(*val, *mask, policy);
		return true;
	}

	std::wistringstream stream(setting);
	while (std::getline(stream, token, L' '))
		tokens.push_back(token);
	*val = 0;
	*mask = 0;

	for (i = 0; i < tokens.size(); i++) {
		if (tokens[i][0] == L'+') {
			token = tokens[i].substr(1);
			use_mask = true;
			set = true;
		} else if (tokens[i][0] == L'-') {
			token = tokens[i].substr(1);
			use_mask = true;
			set = false;
		} else {
			token = tokens[i];
			set = true;
		}

		tmp = lookup(token.c_str());

		if (!tmp) {
			policy.warn(L"Invalid flag " + token + L"\n");
			return false;
		}

		if ((*mask & tmp) == tmp) {
			policy.warn(L"Duplicate flag " + token + L"\n");
			return false;
		}

		*mask |= tmp;
		if (set)
			*val |= tmp;
	}

	if (!use_mask)
		*mask = 0xffffffff;
	log_flags(*val, *mask, policy);

	return true;
}

// Alternatives of flag sets: "shader_resource | shader_resource render_target".
static void parse_flags_option(const wchar_t *setting, FuzzyMatch *match,
		const FlagLookup lookup, const TextureOverrideParsePolicy &policy)
{
	if (!has_list_syntax(setting, core::FuzzyListKind::FLAGS)) {
		if (parse_masked_flags_field(setting, &match->val, &match->mask, lookup, policy))
			match->op = FuzzyMatchOp::EQUAL;
		return;
	}

	const auto parse_term = [&](const std::wstring_view term, FuzzyMatch &out, wstring &) {
		if (!parse_masked_flags_field(wstring(term), &out.val, &out.mask, lookup, policy))
			return false;

		out.op = FuzzyMatchOp::EQUAL;
		return true;
	};
	parse_match_list(setting, core::FuzzyListKind::FLAGS, parse_term, match, policy);
}

// An enum name in a list of names, after the optional prefix.
static auto enum_term_parser(const wchar_t *prefix, const wchar_t *names[], const int names_len, const int first)
{
	return [=](const std::wstring_view term, FuzzyMatch &out, wstring &error) {
		try {
			out.val = static_cast<uint32_t>(ParseEnum(wstring(term).c_str(), prefix, names, names_len, first));
		} catch (const EnumParseError &) {
			error = L"Unrecognised name \"" + wstring(term) + L"\"";
			return false;
		}

		out.op = FuzzyMatchOp::EQUAL;
		return true;
	};
}

static auto format_term_parser()
{
	return [](const std::wstring_view term, FuzzyMatch &out, wstring &error) {
		out.val = ParseDxgiFormatCode(wstring(term).c_str(), true);
		if (out.val == static_cast<uint32_t>(kDxgiFormatInvalid)) {
			error = L"Unknown format \"" + wstring(term) + L"\"";
			return false;
		}

		out.op = FuzzyMatchOp::EQUAL;
		return true;
	};
}

// match_type = buffer | texture2d, or "!buffer" for everything else.
// Returns false when the setting is a single name, which the enum parser handles.
static bool parse_resource_type_list(const wchar_t *section, FuzzyResourceMatch *fuzzy, const TextureOverrideParsePolicy &policy)
{
	wchar_t setting[INI_SETTINGS_BUFFER];
	if (!GetIniString(section, L"match_type", nullptr, setting, INI_SETTINGS_BUFFER)
	 || !has_list_syntax(setting, core::FuzzyListKind::NAME))
		return false;

	GetIniStringAndLog(section, L"match_type", 0, setting, INI_SETTINGS_BUFFER);

	// The list parser numbers the types as ResourceDimensions does, and a bad name leaves nothing allowed.
	FuzzyMatch types;
	const auto parse_term = enum_term_parser(L"D3D11_RESOURCE_DIMENSION_", ResourceDimensions, std::size(ResourceDimensions), 1);
	parse_match_list(setting, core::FuzzyListKind::NAME, parse_term, &types, policy);

	fuzzy->matches_buffer = types.matches_uint(static_cast<uint32_t>(FuzzyResourceType::BUFFER));
	fuzzy->matches_tex1d = types.matches_uint(static_cast<uint32_t>(FuzzyResourceType::TEXTURE1D));
	fuzzy->matches_tex2d = types.matches_uint(static_cast<uint32_t>(FuzzyResourceType::TEXTURE2D));
	fuzzy->matches_tex3d = types.matches_uint(static_cast<uint32_t>(FuzzyResourceType::TEXTURE3D));

	return true;
}

bool ParseTextureOverrideFuzzyMatch(const wchar_t *section, FuzzyResourceMatch *fuzzy, const TextureOverrideParsePolicy &policy,
		const bool default_usage)
{
	wchar_t setting[INI_SETTINGS_BUFFER];
	bool found;
	int ival;

	if (!parse_resource_type_list(section, fuzzy, policy)) {
		ival = GetIniEnum(section, L"match_type",
				static_cast<int>(FuzzyResourceType::UNKNOWN), &found,
				L"D3D11_RESOURCE_DIMENSION_", ResourceDimensions,
				std::size(ResourceDimensions), 1);
		fuzzy->set_resource_type(static_cast<FuzzyResourceType>(ival));
	}

	// We always use match_usage=default if it is not explicitly specified,
	// since forcing the stereo mode doesn't make much sense for other usage types,
	// and forcing immutable resources to mono/stereo is suspected,
	// though not confirmed of possibly contributing to some driver crashes,
	// and this shouldn't hurt if that is not the case:
	// https://forums.geforce.com/default/topic/1029242/3d-vision/mass-effect-andromeda-100-plus-10-3d-vision-ready-fix/post/5279617/#5279617
	//
	// If someone needs to match a different usage type they can always explicitly specify it, or match by hash.
	// Filters match what they are given and nothing else, so they skip the default.
	const bool has_usage = GetIniString(section, L"match_usage", nullptr, setting, INI_SETTINGS_BUFFER) != 0;
	if (has_usage && has_list_syntax(setting, core::FuzzyListKind::NAME)) {
		GetIniStringAndLog(section, L"match_usage", 0, setting, INI_SETTINGS_BUFFER);
		const auto parse_term = enum_term_parser(L"D3D11_USAGE_", ResourceUsage, std::size(ResourceUsage), 0);
		parse_match_list(setting, core::FuzzyListKind::NAME, parse_term, &fuzzy->Usage, policy);
	} else if (default_usage || has_usage) {
		ival = GetIniEnum(section, L"match_usage",
				0, &found, L"D3D11_USAGE_",
				ResourceUsage, std::size(ResourceUsage), 0);
		fuzzy->Usage.op = FuzzyMatchOp::EQUAL;
		fuzzy->Usage.val = ival;
	}

	// Flags
	if (GetIniStringAndLog(section, L"match_bind_flags", 0, setting, INI_SETTINGS_BUFFER))
		parse_flags_option(setting, &fuzzy->BindFlags, lookup_bind_flag, policy);
	if (GetIniStringAndLog(section, L"match_cpu_access_flags", 0, setting, INI_SETTINGS_BUFFER))
		parse_flags_option(setting, &fuzzy->CPUAccessFlags, lookup_cpu_access_flag, policy);
	if (GetIniStringAndLog(section, L"match_misc_flags", 0, setting, INI_SETTINGS_BUFFER))
		parse_flags_option(setting, &fuzzy->MiscFlags, lookup_misc_flag, policy);

	// Format string
	if (GetIniStringAndLog(section, L"match_format", 0, setting, INI_SETTINGS_BUFFER)) {
		if (has_list_syntax(setting, core::FuzzyListKind::NAME)) {
			const auto parse_term = format_term_parser();
			parse_match_list(setting, core::FuzzyListKind::NAME, parse_term, &fuzzy->Format, policy, section, L"match_format");
		} else {
			fuzzy->Format.val = ParseDxgiFormatCode(setting, true);
			if (fuzzy->Format.val == static_cast<uint32_t>(kDxgiFormatInvalid))
				policy.warn(wstring(L"Unknown format \"") + setting + L"\" in match_format\n - [" + section + L"]\n");
			else
				fuzzy->Format.op = FuzzyMatchOp::EQUAL;
		}
	}

	// Simple numeric expressions:
	static const struct {
		const wchar_t *key;
		FuzzyMatch FuzzyResourceMatch::*field;
	} numeric_options[] = {
		{L"match_byte_width", &FuzzyResourceMatch::ByteWidth},
		{L"match_stride", &FuzzyResourceMatch::StructureByteStride},
		{L"match_mips", &FuzzyResourceMatch::MipLevels},
		{L"match_width", &FuzzyResourceMatch::Width},
		{L"match_height", &FuzzyResourceMatch::Height},
		{L"match_depth", &FuzzyResourceMatch::Depth},
		{L"match_array", &FuzzyResourceMatch::ArraySize},
		{L"match_msaa", &FuzzyResourceMatch::SampleDesc_Count},
		{L"match_msaa_quality", &FuzzyResourceMatch::SampleDesc_Quality},
	};
	for (const auto &option : numeric_options) {
		if (GetIniStringAndLog(section, option.key, 0, setting, INI_SETTINGS_BUFFER))
			ParseFuzzyNumericMatchExpression(setting, &(fuzzy->*option.field), policy);
	}

	if (!fuzzy->update_types_matched()) {
		policy.warn(wstring(L"Section can never match any resources\n - [") + section + L"]\n");
		return false;
	}

	return true;
}

}
