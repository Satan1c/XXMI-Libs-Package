#include "Script/Ini/SectionParse.h"

#include "Core/Values.h"
#include "Core/Text.h"
#include "Script/Ini/ResourceDesc.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Ini/ResourceMatchNames.h"

#include <cwchar>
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

static void parse_fuzzy_numeric_match_expression_error(const wchar_t *text, const TextureOverrideParsePolicy &policy)
{
	policy.warn(wstring(L"Unable to parse expression - must be in the simple form:\n"
		L"    [ operator ] value | field_name [ * field_name ] [ * multiplier ] [ / divider ]\n"
		L"    Parse error on text: \"") + text + L"\"\n");
}

static bool parse_fuzzy_field_name(const wchar_t **ptr, FuzzyMatchOperandType *field_type)
{
	bool ret;

	// whitespace
	for (; **ptr == L' '; ++*ptr);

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

	// Check field name terminated by whitespace
	ret = (**ptr == L'\0' || **ptr == L' ');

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
	if (!parse_fuzzy_field_name(ptr, &matcher->rhs_type2)) {
		parse_fuzzy_numeric_match_expression_error(*ptr, policy);
		return false;
	}

	// numerator?
	if (**ptr == L'*') {
		ret = ScanNumbers(++*ptr, L"%u%n", &matcher->numerator, &len);

		if (ret == 0 || ret == EOF) {
			parse_fuzzy_numeric_match_expression_error(*ptr, policy);
			return false;
		}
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

		if (ret == 0 || ret == EOF) {
			parse_fuzzy_numeric_match_expression_error(*ptr, policy);
			return false;
		}

		if (matcher->denominator == 0) {
			matcher->denominator = 1;
			policy.warn(wstring(L"Denominator is zero: ") + *ptr + L"\n");

			return true;
		}

		*ptr += len;
	}

	if (**ptr) {
		parse_fuzzy_numeric_match_expression_error(*ptr, policy);
		return false;
	}

	return true;
}

void ParseFuzzyNumericMatchExpression(const wchar_t *setting, FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy)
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
		return;

	// field_name
	if (!parse_fuzzy_field_name(&ptr, &matcher->rhs_type1))
		return parse_fuzzy_numeric_match_expression_error(ptr, policy);

	if (!parse_fuzzy_numerator(&ptr, matcher, policy))
		return;

	// whitespace
	for (; *ptr == L' '; ptr++);

	parse_fuzzy_denominator(&ptr, matcher, policy);
}

// Handle buffer resize aka vertex limit raise feature; false when the override must be skipped.
static bool parse_buffer_resize(const wchar_t *id, TextureOverride *override, const TextureOverrideParsePolicy &policy)
{
	bool found;

	const int override_vertex_count = GetIniInt(id, L"override_vertex_count", -1, &found);
	if (override_vertex_count > 0) {
		// Ensure that stride is specified.
		const int override_byte_stride = GetIniInt(id, L"override_byte_stride", -1, nullptr);
		if (override_byte_stride <= 0) {
			policy.dire(L"Failed to detect stride for override_vertex_count=" + std::to_wstring(override_vertex_count)
				+ L", please set override_byte_stride!\n - [" + override->ini_section + L"]\n");
			return false;
		}
		int byte_width = 0;
		if (!checked_int_product(override_byte_stride, override_vertex_count, &byte_width)) {
			policy.dire(L"override_byte_stride * override_vertex_count does not fit in 32 bits, skipping the override.\n - ["
				+ override->ini_section + L"]\n");
			return false;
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
	} else if (wcsstr(override->ini_section.c_str(), L"VertexLimitRaise") != 0) {
		// Fall back to ~8MB buffer to mimic original GIMI behaviour if `VertexLimitRaise` keyword is found in the section header.
		override->override_byte_width = 8800000;
	} else {
		// Do not override original buffer size.
		override->override_byte_width = -1;
	}

	return true;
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

bool ParseTextureOverrideCommon(const wchar_t *id, TextureOverride *override, bool allow_buffer_resize, const TextureOverrideParsePolicy &policy)
{
	wchar_t setting[INI_SETTINGS_BUFFER];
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

	if (allow_buffer_resize && !parse_buffer_resize(id, override, policy))
		return false;

	parse_iterations(id, override, policy);

	override->filter_index = GetIniFloat(id, L"filter_index", FLT_MAX, nullptr);

	override->expand_region_copy = GetIniBool(id, L"expand_region_copy", false, nullptr);
	override->deny_cpu_read = GetIniBool(id, L"deny_cpu_read", false, nullptr);

	// Draw call context matching:
	if (GetIniStringAndLog(id, L"match_first_vertex", 0, setting, INI_SETTINGS_BUFFER)) {
		ParseFuzzyNumericMatchExpression(setting, &override->match_first_vertex, policy);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_first_index", 0, setting, INI_SETTINGS_BUFFER)) {
		ParseFuzzyNumericMatchExpression(setting, &override->match_first_index, policy);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_first_instance", 0, setting, INI_SETTINGS_BUFFER)) {
		ParseFuzzyNumericMatchExpression(setting, &override->match_first_instance, policy);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_vertex_count", 0, setting, INI_SETTINGS_BUFFER)) {
		ParseFuzzyNumericMatchExpression(setting, &override->match_vertex_count, policy);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_index_count", 0, setting, INI_SETTINGS_BUFFER)) {
		ParseFuzzyNumericMatchExpression(setting, &override->match_index_count, policy);
		override->has_draw_context_match = true;
	}
	if (GetIniStringAndLog(id, L"match_instance_count", 0, setting, INI_SETTINGS_BUFFER)) {
		ParseFuzzyNumericMatchExpression(setting, &override->match_instance_count, policy);
		override->has_draw_context_match = true;
	}

	return true;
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

template <class T>
static bool parse_masked_flags_field(const wstring &setting, unsigned *val, unsigned *mask,
		EnumName_t<const wchar_t *, T> const *enum_names, const TextureOverrideParsePolicy &policy)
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

		tmp = static_cast<unsigned>(core::lookup_enum_val<const wchar_t*, T>
			(enum_names, token.c_str(), (T)0));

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

bool ParseTextureOverrideFuzzyMatch(const wchar_t *section, FuzzyResourceMatch *fuzzy, const TextureOverrideParsePolicy &policy)
{
	wchar_t setting[INI_SETTINGS_BUFFER];
	bool found;
	int ival;

	ival = GetIniEnum(section, L"match_type",
			static_cast<int>(FuzzyResourceType::UNKNOWN), &found,
			L"D3D11_RESOURCE_DIMENSION_", ResourceDimensions,
			std::size(ResourceDimensions), 1);
	fuzzy->set_resource_type(static_cast<FuzzyResourceType>(ival));

	// We always use match_usage=default if it is not explicitly specified,
	// since forcing the stereo mode doesn't make much sense for other usage types,
	// and forcing immutable resources to mono/stereo is suspected,
	// though not confirmed of possibly contributing to some driver crashes,
	// and this shouldn't hurt if that is not the case:
	// https://forums.geforce.com/default/topic/1029242/3d-vision/mass-effect-andromeda-100-plus-10-3d-vision-ready-fix/post/5279617/#5279617
	//
	// If someone needs to match a different usage type they can always explicitly specify it, or match by hash.
	ival = GetIniEnum(section, L"match_usage",
			0, &found, L"D3D11_USAGE_",
			ResourceUsage, std::size(ResourceUsage), 0);
	fuzzy->Usage.op = FuzzyMatchOp::EQUAL;
	fuzzy->Usage.val = ival;

	// Flags
	if (GetIniStringAndLog(section, L"match_bind_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		if (parse_masked_flags_field(setting, &fuzzy->BindFlags.val, &fuzzy->BindFlags.mask, CustomResourceBindFlagNames, policy)) {
			fuzzy->BindFlags.op = FuzzyMatchOp::EQUAL;
		}
	}
	if (GetIniStringAndLog(section, L"match_cpu_access_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		if (parse_masked_flags_field(setting, &fuzzy->CPUAccessFlags.val, &fuzzy->CPUAccessFlags.mask, ResourceCPUAccessFlagNames, policy)) {
			fuzzy->CPUAccessFlags.op = FuzzyMatchOp::EQUAL;
		}
	}
	if (GetIniStringAndLog(section, L"match_misc_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		if (parse_masked_flags_field(setting, &fuzzy->MiscFlags.val, &fuzzy->MiscFlags.mask, ResourceMiscFlagNames, policy)) {
			fuzzy->MiscFlags.op = FuzzyMatchOp::EQUAL;
		}
	}

	// Format string
	if (GetIniStringAndLog(section, L"match_format", 0, setting, INI_SETTINGS_BUFFER)) {
		fuzzy->Format.val = ParseDxgiFormatCode(setting, true);
		if (fuzzy->Format.val == static_cast<uint32_t>(kDxgiFormatInvalid))
			policy.warn(wstring(L"Unknown format \"") + setting + L"\"\n");
		else
			fuzzy->Format.op = FuzzyMatchOp::EQUAL;
	}

	// Simple numeric expressions:
	if (GetIniStringAndLog(section, L"match_byte_width", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->ByteWidth, policy);
	if (GetIniStringAndLog(section, L"match_stride", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->StructureByteStride, policy);
	if (GetIniStringAndLog(section, L"match_mips", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->MipLevels, policy);
	if (GetIniStringAndLog(section, L"match_width", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->Width, policy);
	if (GetIniStringAndLog(section, L"match_height", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->Height, policy);
	if (GetIniStringAndLog(section, L"match_depth", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->Depth, policy);
	if (GetIniStringAndLog(section, L"match_array", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->ArraySize, policy);
	if (GetIniStringAndLog(section, L"match_msaa", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->SampleDesc_Count, policy);
	if (GetIniStringAndLog(section, L"match_msaa_quality", 0, setting, INI_SETTINGS_BUFFER))
		ParseFuzzyNumericMatchExpression(setting, &fuzzy->SampleDesc_Quality, policy);

	if (!fuzzy->update_types_matched()) {
		policy.warn(wstring(L"Section can never match any resources\n - [") + section + L"]\n");
		return false;
	}

	return true;
}

}
