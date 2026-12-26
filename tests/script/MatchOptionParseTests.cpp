// Pins the value forms the match_ options accept: numbers, operators, field operands, flags and masks,
// names, hash values, and the input they reject.
#include "Script/Host/IniHost.h"
#include "Script/Ini/SectionParse.h"
#include "Script/Ini/IniSettings.h"
#include "tests/test_support.h"

#include <algorithm>
#include <climits>
#include <string>
#include <vector>

using namespace xxmi;
using core::DhashSource;
using core::DrawCallCounts;
using core::EvaluateFilter;
using core::FilterResource;
using core::FilterResult;
using core::FuzzyMatch;
using core::FuzzyMatchOp;
using core::FuzzyMatchOperandType;
using core::FuzzyResolution;
using core::FuzzyResourceDesc;
using core::FuzzyResourceMatch;

namespace {

IniSections sections;
std::vector<std::wstring> warnings;
std::vector<std::wstring> filter_warnings;
FilterDesc filter;

void Warn(const std::wstring &message)
{
	warnings.push_back(message);
}

void Ignore(const std::wstring &)
{
}

const TextureOverrideParsePolicy policy = {Ignore, Warn, Warn};

void Reset()
{
	sections.clear();
	warnings.clear();
	filter_warnings.clear();
	SetIniSettingsSections(sections);

	host::SetIniHostPolicy({
		.evaluate_expression = nullptr,
		.warn = Warn,
		.log_debug = nullptr,
		.log_int = nullptr,
		.log_bool = nullptr,
		.log_float = nullptr,
		.section_namespace = nullptr,
		.log_info = Ignore,
		.fatal = nullptr,
		.log_narrow_setting = nullptr,
		.warn_narrow_value = nullptr,
	});
}

void Add(const wchar_t *section, const wchar_t *key, const wchar_t *value)
{
	sections[section].kv_map[key] = value;
	sections[section].kv_vec.emplace_back(key, value, L"", L"");
}

FuzzyMatch ParseNumeric(const wchar_t *text)
{
	FuzzyMatch match;
	warnings.clear();
	ParseFuzzyNumericMatchExpression(text, &match, policy);
	return match;
}

FilterDesc &FindFilter(const std::wstring &)
{
	return filter;
}

FilterDesc ParseFilter(const wchar_t *key, const wchar_t *value)
{
	Reset();
	filter = FilterDesc();
	Add(L"FilterX", key, value);
	ParseFilterSections(sections, FindFilter, Ignore, Warn);
	return filter;
}

bool ParseOverride(FuzzyResourceMatch *fuzzy)
{
	return ParseTextureOverrideFuzzyMatch(L"TextureOverrideX", fuzzy, policy);
}

FuzzyResourceDesc TextureDesc()
{
	FuzzyResourceDesc desc;
	desc.Usage = 0;
	desc.BindFlags = 0x28;
	desc.Format = 98;
	desc.Width = 1024;
	desc.Height = 512;
	desc.Depth = 1;
	desc.ArraySize = 1;
	desc.MipLevels = 11;
	return desc;
}

}

static void ExpectTerm(const FuzzyMatch &match, const FuzzyMatchOp op, const uint32_t val)
{
	EXPECT_TRUE(match.op == op);
	EXPECT_TRUE(match.rhs_type1 == FuzzyMatchOperandType::VALUE);
	EXPECT_EQ(match.val, val);
	EXPECT_EQ(match.numerator, 1u);
	EXPECT_EQ(match.denominator, 1u);
}

static void TestPlainNumbersAndOperators()
{
	Reset();

	ExpectTerm(ParseNumeric(L"256"), FuzzyMatchOp::EQUAL, 256);
	ExpectTerm(ParseNumeric(L"0"), FuzzyMatchOp::EQUAL, 0);
	ExpectTerm(ParseNumeric(L"007"), FuzzyMatchOp::EQUAL, 7);
	ExpectTerm(ParseNumeric(L"4294967295"), FuzzyMatchOp::EQUAL, UINT_MAX);
	ExpectTerm(ParseNumeric(L"=256"), FuzzyMatchOp::EQUAL, 256);
	ExpectTerm(ParseNumeric(L"!256"), FuzzyMatchOp::NOT_EQUAL, 256);
	ExpectTerm(ParseNumeric(L"<256"), FuzzyMatchOp::LESS, 256);
	ExpectTerm(ParseNumeric(L"<=256"), FuzzyMatchOp::LESS_EQUAL, 256);
	ExpectTerm(ParseNumeric(L">256"), FuzzyMatchOp::GREATER, 256);
	ExpectTerm(ParseNumeric(L">=256"), FuzzyMatchOp::GREATER_EQUAL, 256);
	ExpectTerm(ParseNumeric(L">= 256"), FuzzyMatchOp::GREATER_EQUAL, 256);
	ExpectTerm(ParseNumeric(L"! 256"), FuzzyMatchOp::NOT_EQUAL, 256);
	ExpectTerm(ParseNumeric(L" 256"), FuzzyMatchOp::EQUAL, 256);
	EXPECT_TRUE(warnings.empty());
}

static void TestOperatorMeaning()
{
	const FuzzyResourceDesc desc = TextureDesc();
	const FuzzyResolution resolution(1920, 1080);

	FuzzyMatch equal = ParseNumeric(L"1024");
	EXPECT_TRUE(equal.matches(1024, desc, resolution));
	EXPECT_FALSE(equal.matches(1023, desc, resolution));

	FuzzyMatch not_equal = ParseNumeric(L"!1024");
	EXPECT_FALSE(not_equal.matches(1024, desc, resolution));
	EXPECT_TRUE(not_equal.matches(1025, desc, resolution));

	FuzzyMatch less = ParseNumeric(L"<1024");
	EXPECT_TRUE(less.matches(1023, desc, resolution));
	EXPECT_FALSE(less.matches(1024, desc, resolution));

	FuzzyMatch less_equal = ParseNumeric(L"<=1024");
	EXPECT_TRUE(less_equal.matches(1024, desc, resolution));
	EXPECT_FALSE(less_equal.matches(1025, desc, resolution));

	FuzzyMatch greater = ParseNumeric(L">1024");
	EXPECT_TRUE(greater.matches(1025, desc, resolution));
	EXPECT_FALSE(greater.matches(1024, desc, resolution));

	FuzzyMatch greater_equal = ParseNumeric(L">=1024");
	EXPECT_TRUE(greater_equal.matches(1024, desc, resolution));
	EXPECT_FALSE(greater_equal.matches(1023, desc, resolution));

	EXPECT_TRUE(equal.matches_uint(1024));
	EXPECT_FALSE(equal.matches_uint(1));
	EXPECT_TRUE(greater_equal.matches_uint(2000));
}

static void TestFieldOperands()
{
	Reset();

	struct Case {
		const wchar_t *text;
		FuzzyMatchOperandType type;
	};
	const Case cases[] = {
		{L"width", FuzzyMatchOperandType::WIDTH},
		{L"height", FuzzyMatchOperandType::HEIGHT},
		{L"depth", FuzzyMatchOperandType::DEPTH},
		{L"array", FuzzyMatchOperandType::ARRAY},
		{L"res_width", FuzzyMatchOperandType::RES_WIDTH},
		{L"res_height", FuzzyMatchOperandType::RES_HEIGHT},
	};
	for (const Case &c : cases) {
		const FuzzyMatch match = ParseNumeric(c.text);
		EXPECT_TRUE(match.op == FuzzyMatchOp::EQUAL);
		EXPECT_TRUE(match.rhs_type1 == c.type);
		EXPECT_TRUE(match.rhs_type2 == FuzzyMatchOperandType::VALUE);
		EXPECT_TRUE(warnings.empty());
	}

	const FuzzyMatch operator_field = ParseNumeric(L"<= height");
	EXPECT_TRUE(operator_field.op == FuzzyMatchOp::LESS_EQUAL);
	EXPECT_TRUE(operator_field.rhs_type1 == FuzzyMatchOperandType::HEIGHT);
}

static void TestMultipliersAndDivisors()
{
	Reset();
	const FuzzyResourceDesc desc = TextureDesc();
	const FuzzyResolution resolution(1920, 1080);

	FuzzyMatch times = ParseNumeric(L"width * 2");
	EXPECT_TRUE(times.rhs_type1 == FuzzyMatchOperandType::WIDTH);
	EXPECT_EQ(times.numerator, 2u);
	EXPECT_EQ(times.denominator, 1u);
	EXPECT_TRUE(times.matches(2048, desc, resolution));

	FuzzyMatch divided = ParseNumeric(L"width / 4");
	EXPECT_EQ(divided.numerator, 1u);
	EXPECT_EQ(divided.denominator, 4u);
	EXPECT_TRUE(divided.matches(256, desc, resolution));

	FuzzyMatch ratio = ParseNumeric(L"width * 3 / 4");
	EXPECT_EQ(ratio.numerator, 3u);
	EXPECT_EQ(ratio.denominator, 4u);
	EXPECT_TRUE(ratio.matches(768, desc, resolution));

	FuzzyMatch two_fields = ParseNumeric(L"res_width * res_height");
	EXPECT_TRUE(two_fields.rhs_type1 == FuzzyMatchOperandType::RES_WIDTH);
	EXPECT_TRUE(two_fields.rhs_type2 == FuzzyMatchOperandType::RES_HEIGHT);
	EXPECT_TRUE(two_fields.matches(1920u * 1080u, desc, resolution));

	FuzzyMatch two_fields_scaled = ParseNumeric(L"res_width * res_height * 2");
	EXPECT_EQ(two_fields_scaled.numerator, 2u);
	EXPECT_TRUE(two_fields_scaled.matches(1920u * 1080u * 2u, desc, resolution));

	FuzzyMatch resolution_half = ParseNumeric(L"res_width / 2");
	EXPECT_TRUE(resolution_half.matches(960, desc, resolution));

	// The spaces around the operators are optional.
	EXPECT_EQ(ParseNumeric(L"width/4").denominator, 4u);
	EXPECT_EQ(ParseNumeric(L"width*2").numerator, 2u);
	FuzzyMatch packed = ParseNumeric(L"res_width*res_height*3/2");
	EXPECT_TRUE(packed.rhs_type2 == FuzzyMatchOperandType::RES_HEIGHT);
	EXPECT_EQ(packed.numerator, 3u);
	EXPECT_EQ(packed.denominator, 2u);

	// Integer division truncates after the multiplication.
	FuzzyMatch truncated = ParseNumeric(L"width * 1 / 3");
	EXPECT_TRUE(truncated.matches(341, desc, resolution));

	// The resolution defaults to -1, which reads as UINT_MAX.
	FuzzyMatch unknown_resolution = ParseNumeric(L"res_width");
	EXPECT_TRUE(unknown_resolution.matches(UINT_MAX, desc, FuzzyResolution()));

	EXPECT_TRUE(warnings.empty());
}

static void TestDrawCallOperandsNeverMatch()
{
	// matches_uint has no resource to read a field from.
	const FuzzyMatch field = ParseNumeric(L"width");
	EXPECT_FALSE(field.matches_uint(1024));
	EXPECT_FALSE(field.matches_uint(0));
}

static void TestRejectedNumericInput()
{
	Reset();

	const wchar_t *const rejected[] = {
		L"abc", L"width * abc", L"widths", L"*2", L"/2", L"width / abc", L"width / 2 extra", L"256 extra", L"256 256",
		L"width width", L"res_width * res_height * res_width", L"<> 5", L"== 5", L"width /",
	};
	for (const wchar_t *text : rejected) {
		ParseNumeric(text);
		EXPECT_FALSE(warnings.empty());
		EXPECT_TRUE(warnings[0].find(L"Unable to parse expression") != std::wstring::npos);
	}

	// A zero divisor is replaced by 1 with a warning of its own.
	const FuzzyMatch zero_divisor = ParseNumeric(L"width / 0");
	EXPECT_FALSE(warnings.empty());
	EXPECT_TRUE(warnings[0].find(L"Denominator is zero") != std::wstring::npos);
	EXPECT_EQ(zero_divisor.denominator, 1u);
	EXPECT_TRUE(zero_divisor.rhs_type1 == FuzzyMatchOperandType::WIDTH);
}

// The options are split in groups, since no resource type has all of these fields.
static void TestNumericOptionsFillTheirFields()
{
	Reset();
	Add(L"TextureOverrideX", L"match_byte_width", L"256");
	Add(L"TextureOverrideX", L"match_stride", L"16");
	FuzzyResourceMatch buffer;
	EXPECT_TRUE(ParseOverride(&buffer));
	ExpectTerm(buffer.ByteWidth, FuzzyMatchOp::EQUAL, 256);
	ExpectTerm(buffer.StructureByteStride, FuzzyMatchOp::EQUAL, 16);

	Reset();
	Add(L"TextureOverrideX", L"match_mips", L">1");
	Add(L"TextureOverrideX", L"match_width", L">=512");
	Add(L"TextureOverrideX", L"match_height", L"<=512");
	Add(L"TextureOverrideX", L"match_depth", L"1");
	FuzzyResourceMatch volume;
	EXPECT_TRUE(ParseOverride(&volume));
	ExpectTerm(volume.MipLevels, FuzzyMatchOp::GREATER, 1);
	ExpectTerm(volume.Width, FuzzyMatchOp::GREATER_EQUAL, 512);
	ExpectTerm(volume.Height, FuzzyMatchOp::LESS_EQUAL, 512);
	ExpectTerm(volume.Depth, FuzzyMatchOp::EQUAL, 1);

	Reset();
	Add(L"TextureOverrideX", L"match_array", L"6");
	Add(L"TextureOverrideX", L"match_msaa", L"4");
	Add(L"TextureOverrideX", L"match_msaa_quality", L"!0");
	FuzzyResourceMatch multisampled;
	EXPECT_TRUE(ParseOverride(&multisampled));
	ExpectTerm(multisampled.ArraySize, FuzzyMatchOp::EQUAL, 6);
	ExpectTerm(multisampled.SampleDesc_Count, FuzzyMatchOp::EQUAL, 4);
	ExpectTerm(multisampled.SampleDesc_Quality, FuzzyMatchOp::NOT_EQUAL, 0);
	EXPECT_TRUE(warnings.empty());
}

static void TestUsageDefaultsAndNames()
{
	Reset();
	FuzzyResourceMatch fuzzy;
	EXPECT_TRUE(ParseOverride(&fuzzy));
	ExpectTerm(fuzzy.Usage, FuzzyMatchOp::EQUAL, 0);
	EXPECT_TRUE(fuzzy.Format.op == FuzzyMatchOp::ALWAYS);
	EXPECT_TRUE(fuzzy.BindFlags.op == FuzzyMatchOp::ALWAYS);

	Reset();
	Add(L"TextureOverrideX", L"match_usage", L"immutable");
	FuzzyResourceMatch immutable;
	EXPECT_TRUE(ParseOverride(&immutable));
	ExpectTerm(immutable.Usage, FuzzyMatchOp::EQUAL, 1);

	Reset();
	Add(L"TextureOverrideX", L"match_usage", L"D3D11_USAGE_STAGING");
	FuzzyResourceMatch staging;
	EXPECT_TRUE(ParseOverride(&staging));
	ExpectTerm(staging.Usage, FuzzyMatchOp::EQUAL, 3);

	Reset();
	Add(L"TextureOverrideX", L"match_usage", L"bogus");
	FuzzyResourceMatch unknown;
	EXPECT_TRUE(ParseOverride(&unknown));
	ExpectTerm(unknown.Usage, FuzzyMatchOp::EQUAL, 0);
	EXPECT_FALSE(warnings.empty());
}

static void TestMatchTypeNames()
{
	Reset();
	Add(L"TextureOverrideX", L"match_type", L"buffer");
	FuzzyResourceMatch buffer;
	EXPECT_TRUE(ParseOverride(&buffer));
	EXPECT_TRUE(buffer.matches_buffer);
	EXPECT_FALSE(buffer.matches_tex1d || buffer.matches_tex2d || buffer.matches_tex3d);

	Reset();
	Add(L"TextureOverrideX", L"match_type", L"D3D11_RESOURCE_DIMENSION_TEXTURE2D");
	FuzzyResourceMatch tex2d;
	EXPECT_TRUE(ParseOverride(&tex2d));
	EXPECT_TRUE(tex2d.matches_tex2d);
	EXPECT_FALSE(tex2d.matches_buffer || tex2d.matches_tex1d || tex2d.matches_tex3d);

	Reset();
	Add(L"TextureOverrideX", L"match_type", L"unknown");
	FuzzyResourceMatch any;
	EXPECT_TRUE(ParseOverride(&any));
	EXPECT_TRUE(any.matches_buffer && any.matches_tex1d && any.matches_tex2d && any.matches_tex3d);

	Reset();
	Add(L"TextureOverrideX", L"match_type", L"bogus");
	FuzzyResourceMatch bogus;
	EXPECT_TRUE(ParseOverride(&bogus));
	EXPECT_FALSE(warnings.empty());
	EXPECT_TRUE(bogus.matches_buffer && bogus.matches_tex2d);
}

static void TestTypesNarrowedByFields()
{
	Reset();
	Add(L"TextureOverrideX", L"match_byte_width", L"64");
	FuzzyResourceMatch buffer;
	EXPECT_TRUE(ParseOverride(&buffer));
	EXPECT_TRUE(buffer.matches_buffer);
	EXPECT_FALSE(buffer.matches_tex1d || buffer.matches_tex2d || buffer.matches_tex3d);

	Reset();
	Add(L"TextureOverrideX", L"match_depth", L"1");
	FuzzyResourceMatch volume;
	EXPECT_TRUE(ParseOverride(&volume));
	EXPECT_TRUE(volume.matches_tex3d);
	EXPECT_FALSE(volume.matches_buffer || volume.matches_tex1d || volume.matches_tex2d);

	Reset();
	Add(L"TextureOverrideX", L"match_type", L"buffer");
	Add(L"TextureOverrideX", L"match_width", L"256");
	FuzzyResourceMatch impossible;
	EXPECT_FALSE(ParseOverride(&impossible));
	EXPECT_FALSE(warnings.empty());
}

static void TestFormatNames()
{
	Reset();
	Add(L"TextureOverrideX", L"match_format", L"BC7_UNORM");
	FuzzyResourceMatch name;
	EXPECT_TRUE(ParseOverride(&name));
	ExpectTerm(name.Format, FuzzyMatchOp::EQUAL, 98);

	Reset();
	Add(L"TextureOverrideX", L"match_format", L"DXGI_FORMAT_bc7_unorm_srgb");
	FuzzyResourceMatch prefixed;
	EXPECT_TRUE(ParseOverride(&prefixed));
	ExpectTerm(prefixed.Format, FuzzyMatchOp::EQUAL, 99);

	Reset();
	Add(L"TextureOverrideX", L"match_format", L"28");
	FuzzyResourceMatch number;
	EXPECT_TRUE(ParseOverride(&number));
	ExpectTerm(number.Format, FuzzyMatchOp::EQUAL, 28);

	Reset();
	Add(L"TextureOverrideX", L"match_format", L"NOT_A_FORMAT");
	FuzzyResourceMatch unknown;
	EXPECT_TRUE(ParseOverride(&unknown));
	EXPECT_TRUE(unknown.Format.op == FuzzyMatchOp::ALWAYS);
	EXPECT_FALSE(warnings.empty());
	EXPECT_TRUE(warnings[0].find(L"Unknown format \"NOT_A_FORMAT\" in match_format") != std::wstring::npos);
	EXPECT_TRUE(warnings[0].find(L" - [TextureOverrideX]\n") != std::wstring::npos);
}

static void ExpectFlags(const wchar_t *key, const wchar_t *value, const FuzzyMatchOp op, const uint32_t val, const uint32_t mask)
{
	Reset();
	Add(L"TextureOverrideX", key, value);
	FuzzyResourceMatch fuzzy;
	EXPECT_TRUE(ParseOverride(&fuzzy));

	const FuzzyMatch &flags = std::wstring(key) == L"match_bind_flags" ? fuzzy.BindFlags
			: std::wstring(key) == L"match_cpu_access_flags" ? fuzzy.CPUAccessFlags : fuzzy.MiscFlags;
	EXPECT_TRUE(flags.op == op);
	if (op != FuzzyMatchOp::EQUAL)
		return;
	EXPECT_EQ(flags.val, val);
	EXPECT_EQ(flags.mask, mask);
}

static void TestFlagsAndMasks()
{
	// Names set bits, all other bits must be clear.
	ExpectFlags(L"match_bind_flags", L"shader_resource", FuzzyMatchOp::EQUAL, 0x8, 0xffffffff);
	ExpectFlags(L"match_bind_flags", L"shader_resource render_target", FuzzyMatchOp::EQUAL, 0x28, 0xffffffff);
	ExpectFlags(L"match_bind_flags", L"SHADER_RESOURCE", FuzzyMatchOp::EQUAL, 0x8, 0xffffffff);

	// A + or - prefix turns the names into a mask of the named bits.
	ExpectFlags(L"match_bind_flags", L"+shader_resource -render_target", FuzzyMatchOp::EQUAL, 0x8, 0x28);
	ExpectFlags(L"match_bind_flags", L"+shader_resource", FuzzyMatchOp::EQUAL, 0x8, 0x8);
	ExpectFlags(L"match_bind_flags", L"-render_target", FuzzyMatchOp::EQUAL, 0, 0x20);

	ExpectFlags(L"match_bind_flags", L"0x28", FuzzyMatchOp::EQUAL, 0x28, 0xffffffff);
	ExpectFlags(L"match_bind_flags", L"0x8 / 0xc", FuzzyMatchOp::EQUAL, 0x8, 0xc);
	ExpectFlags(L"match_cpu_access_flags", L"0x0 / 0x10000", FuzzyMatchOp::EQUAL, 0, 0x10000);
	ExpectFlags(L"match_misc_flags", L"0x4 / 0x4", FuzzyMatchOp::EQUAL, 0x4, 0x4);
	ExpectFlags(L"match_bind_flags", L"0", FuzzyMatchOp::EQUAL, 0, 0xffffffff);

	ExpectFlags(L"match_cpu_access_flags", L"write", FuzzyMatchOp::EQUAL, 0x10000, 0xffffffff);
	ExpectFlags(L"match_cpu_access_flags", L"+read", FuzzyMatchOp::EQUAL, 0x20000, 0x20000);
	ExpectFlags(L"match_misc_flags", L"texturecube", FuzzyMatchOp::EQUAL, 0x4, 0xffffffff);
	ExpectFlags(L"match_misc_flags", L"generate_mips shared", FuzzyMatchOp::EQUAL, 0x3, 0xffffffff);

	// Only EQUAL applies the mask.
	Reset();
	Add(L"TextureOverrideX", L"match_bind_flags", L"+shader_resource");
	FuzzyResourceMatch fuzzy;
	EXPECT_TRUE(ParseOverride(&fuzzy));
	const FuzzyResolution resolution(1920, 1080);
	FuzzyResourceDesc desc = TextureDesc();
	EXPECT_TRUE(fuzzy.BindFlags.matches(desc.BindFlags, desc, resolution));
	desc.BindFlags = 0x20;
	EXPECT_FALSE(fuzzy.BindFlags.matches(desc.BindFlags, desc, resolution));
}

static void TestRejectedFlags()
{
	const wchar_t *const rejected[] = {
		L"bogus", L"shader_resource bogus", L"shader_resource shader_resource", L"+shader_resource -shader_resource",
	};
	for (const wchar_t *text : rejected) {
		Reset();
		Add(L"TextureOverrideX", L"match_bind_flags", text);
		FuzzyResourceMatch fuzzy;
		EXPECT_TRUE(ParseOverride(&fuzzy));
		EXPECT_TRUE(fuzzy.BindFlags.op == FuzzyMatchOp::ALWAYS);
		EXPECT_FALSE(warnings.empty());
	}
}

static void TestDrawCallOptions()
{
	Reset();
	Add(L"TextureOverrideX", L"match_first_vertex", L"1");
	Add(L"TextureOverrideX", L"match_first_index", L">=2");
	Add(L"TextureOverrideX", L"match_first_instance", L"!3");
	Add(L"TextureOverrideX", L"match_vertex_count", L"<4");
	Add(L"TextureOverrideX", L"match_index_count", L"1234");
	Add(L"TextureOverrideX", L"match_instance_count", L">5");
	Add(L"TextureOverrideX", L"match_priority", L"-3");

	TextureOverride override;
	ParseTextureOverrideCommon(L"TextureOverrideX", &override, false, policy);

	EXPECT_TRUE(override.has_draw_context_match);
	EXPECT_TRUE(override.has_match_priority);
	EXPECT_EQ(override.priority, -3);
	ExpectTerm(override.match_first_vertex, FuzzyMatchOp::EQUAL, 1);
	ExpectTerm(override.match_first_index, FuzzyMatchOp::GREATER_EQUAL, 2);
	ExpectTerm(override.match_first_instance, FuzzyMatchOp::NOT_EQUAL, 3);
	ExpectTerm(override.match_vertex_count, FuzzyMatchOp::LESS, 4);
	ExpectTerm(override.match_index_count, FuzzyMatchOp::EQUAL, 1234);
	ExpectTerm(override.match_instance_count, FuzzyMatchOp::GREATER, 5);

	Reset();
	TextureOverride none;
	ParseTextureOverrideCommon(L"TextureOverrideX", &none, false, policy);
	EXPECT_FALSE(none.has_draw_context_match);
	EXPECT_FALSE(none.has_match_priority);
	EXPECT_EQ(none.priority, 0);
	EXPECT_TRUE(none.match_index_count.op == FuzzyMatchOp::ALWAYS);
}

static void TestRejectedDrawCallOption()
{
	Reset();
	Add(L"TextureOverrideX", L"match_index_count", L"many");

	TextureOverride override;
	ParseTextureOverrideCommon(L"TextureOverrideX", &override, false, policy);
	EXPECT_FALSE(warnings.empty());
	EXPECT_TRUE(override.has_draw_context_match);
}

static TextureOverride ParseResize(const wchar_t *section, const wchar_t *count, const wchar_t *stride)
{
	Reset();
	Add(section, L"filter_index", L"3");
	if (count)
		Add(section, L"override_vertex_count", count);
	if (stride)
		Add(section, L"override_byte_stride", stride);

	TextureOverride override;
	override.ini_section = section;
	ParseTextureOverrideCommon(section, &override, true, policy);
	return override;
}

static void TestBufferResize()
{
	TextureOverride override = ParseResize(L"TextureOverrideX", L"100", L"40");
	EXPECT_EQ(override.override_byte_width, 4000);
	EXPECT_TRUE(warnings.empty());

	// A bad key only loses the resize, the rest of the section still counts.
	for (const wchar_t *stride : { static_cast<const wchar_t *>(nullptr), L"100000000" }) {
		override = ParseResize(L"TextureOverrideX", L"100", stride);
		EXPECT_EQ(override.override_byte_width, -1);
		EXPECT_EQ(override.filter_index, 3.0f);
		EXPECT_EQ(warnings.size(), size_t(1));
	}

	EXPECT_EQ(ParseResize(L"TextureOverrideFooVertexLimitRaise", nullptr, nullptr).override_byte_width, 8800000);
	EXPECT_EQ(ParseResize(L"TextureOverrideFooVertexlimitraise", nullptr, nullptr).override_byte_width, 8800000);
	EXPECT_EQ(ParseResize(L"TextureOverrideFooVertexLimit", nullptr, nullptr).override_byte_width, -1);
}

static void TestCreationKeysWithDrawCallOptions()
{
	Reset();
	Add(L"TextureOverrideX", L"width_multiply", L"2");
	TextureOverride override;
	ParseTextureOverrideCommon(L"TextureOverrideX", &override, false, policy);
	EXPECT_TRUE(warnings.empty());

	Add(L"TextureOverrideX", L"match_index_count", L"100");
	ParseTextureOverrideCommon(L"TextureOverrideX", &override, false, policy);
	EXPECT_EQ(warnings.size(), size_t(1));
	EXPECT_TRUE(warnings[0].ends_with(L" - [TextureOverrideX]\n"));
}

static void TestFilterOptions()
{
	FilterDesc parsed = ParseFilter(L"match_dhash", L"deadbeef");
	EXPECT_EQ(parsed.match_dhash, uint64_t(0xdeadbeef));
	EXPECT_FALSE(parsed.is_empty);

	parsed = ParseFilter(L"match_dhash", L"1363895a02495a04");
	EXPECT_EQ(parsed.match_dhash, uint64_t(0x1363895a02495a04));

	parsed = ParseFilter(L"match_dhash", L"ffffffffffffffff");
	EXPECT_EQ(parsed.match_dhash, uint64_t(0xffffffffffffffff));

	parsed = ParseFilter(L"match_dhash", L"not a hash");
	EXPECT_EQ(parsed.match_dhash, uint64_t(0));
	EXPECT_TRUE(parsed.is_empty);
	EXPECT_TRUE(parsed.rules.never_matches);
	EXPECT_EQ(warnings.size(), size_t(1));
	EXPECT_TRUE(warnings[0].find(L"never matches") != std::wstring::npos);

	parsed = ParseFilter(L"match_format", L"BC7_UNORM");
	EXPECT_EQ(parsed.match_format, 98);
	EXPECT_FALSE(parsed.is_empty);

	parsed = ParseFilter(L"match_format", L"DXGI_FORMAT_R8G8B8A8_UNORM");
	EXPECT_EQ(parsed.match_format, 28);

	parsed = ParseFilter(L"match_format", L"NOT_A_FORMAT");
	EXPECT_TRUE(parsed.is_empty);
	EXPECT_FALSE(warnings.empty());

	parsed = ParseFilter(L"match_confidence", L"0.5");
	EXPECT_EQ(parsed.match_confidence, 0.5f);
	EXPECT_FALSE(parsed.is_empty);

	parsed = ParseFilter(L"match_confidence", L"7");
	EXPECT_EQ(parsed.match_confidence, 1.0f);

	parsed = ParseFilter(L"unrelated", L"1");
	EXPECT_EQ(parsed.match_confidence, 0.75f);
	EXPECT_EQ(parsed.match_dhash, uint64_t(0));
	EXPECT_EQ(parsed.match_format, 0);
	EXPECT_TRUE(parsed.is_empty);
}

static bool Matches(const FuzzyMatch &match, const uint32_t value)
{
	return match.matches(value, TextureDesc(), FuzzyResolution(1920, 1080));
}

static FuzzyMatch ParseKey(const wchar_t *key, const wchar_t *value, const bool expect_warning = false)
{
	Reset();
	Add(L"TextureOverrideX", key, value);

	FuzzyResourceMatch fuzzy;
	ParseOverride(&fuzzy);
	EXPECT_EQ(!warnings.empty(), expect_warning);

	if (std::wstring(key) == L"match_width")
		return fuzzy.Width;
	if (std::wstring(key) == L"match_format")
		return fuzzy.Format;
	if (std::wstring(key) == L"match_usage")
		return fuzzy.Usage;
	if (std::wstring(key) == L"match_bind_flags")
		return fuzzy.BindFlags;
	return fuzzy.Width;
}

static void TestListsAndRanges()
{
	FuzzyMatch width = ParseKey(L"match_width", L"256 | 512 | 1024");
	EXPECT_TRUE(Matches(width, 512));
	EXPECT_FALSE(Matches(width, 511));

	width = ParseKey(L"match_width", L">= 256 & <= 1024");
	EXPECT_TRUE(Matches(width, 256));
	EXPECT_FALSE(Matches(width, 2048));

	width = ParseKey(L"match_width", L"256:1024 | 4096");
	EXPECT_TRUE(Matches(width, 1024));
	EXPECT_TRUE(Matches(width, 4096));
	EXPECT_FALSE(Matches(width, 2048));

	width = ParseKey(L"match_width", L"256:2048 & !1024");
	EXPECT_TRUE(Matches(width, 2048));
	EXPECT_FALSE(Matches(width, 1024));

	// Field operands are still terms, so a range can use them.
	width = ParseKey(L"match_width", L"width / 2 : width");
	EXPECT_TRUE(Matches(width, 512));
	EXPECT_FALSE(Matches(width, 2048));

	width = ParseKey(L"match_width", L"res_width | width * 2");
	EXPECT_TRUE(Matches(width, 1920));
	EXPECT_TRUE(Matches(width, 2048));
}

static void TestListErrorsMatchNothing()
{
	for (const wchar_t *text : {L"1024:256", L"1 | | 2", L"256 | abc", L"1:2:3", L"256:", L">= 1 : 5"}) {
		const FuzzyMatch width = ParseKey(L"match_width", text, true);
		EXPECT_TRUE(width.op == FuzzyMatchOp::NEVER);
		EXPECT_FALSE(Matches(width, 0));
		EXPECT_FALSE(Matches(width, 256));
	}
}

static void TestNameLists()
{
	FuzzyMatch format = ParseKey(L"match_format", L"BC7_UNORM | BC7_UNORM_SRGB");
	EXPECT_TRUE(Matches(format, 98));
	EXPECT_TRUE(Matches(format, 99));
	EXPECT_FALSE(Matches(format, 28));

	format = ParseKey(L"match_format", L"!BC7_UNORM");
	EXPECT_FALSE(Matches(format, 98));
	EXPECT_TRUE(Matches(format, 28));

	format = ParseKey(L"match_format", L"BC7_UNORM | NOT_A_FORMAT", true);
	EXPECT_TRUE(format.op == FuzzyMatchOp::NEVER);
	EXPECT_TRUE(warnings[0].find(L"Unable to parse match_format") != std::wstring::npos);
	EXPECT_TRUE(warnings[0].find(L" - [TextureOverrideX]\n") != std::wstring::npos);

	format = ParseKey(L"match_format", L"BC7_UNORM:BC7_UNORM_SRGB", true);
	EXPECT_TRUE(format.op == FuzzyMatchOp::NEVER);

	FuzzyMatch usage = ParseKey(L"match_usage", L"default | immutable");
	EXPECT_TRUE(Matches(usage, 0));
	EXPECT_TRUE(Matches(usage, 1));
	EXPECT_FALSE(Matches(usage, 2));

	usage = ParseKey(L"match_usage", L"!staging");
	EXPECT_TRUE(Matches(usage, 0));
	EXPECT_FALSE(Matches(usage, 3));
}

static void TestFlagLists()
{
	const FuzzyMatch flags = ParseKey(L"match_bind_flags", L"shader_resource | shader_resource render_target");
	EXPECT_TRUE(Matches(flags, 0x8));
	EXPECT_TRUE(Matches(flags, 0x28));
	EXPECT_FALSE(Matches(flags, 0x20));

	const FuzzyMatch masked = ParseKey(L"match_bind_flags", L"+shader_resource | +render_target");
	EXPECT_TRUE(Matches(masked, 0x8));
	EXPECT_TRUE(Matches(masked, 0x20));
	EXPECT_FALSE(Matches(masked, 0x10));

	const FuzzyMatch hex_masked = ParseKey(L"match_bind_flags", L"0x8 / 0xc | 0x20");
	EXPECT_TRUE(Matches(hex_masked, 0x18));
	EXPECT_FALSE(Matches(hex_masked, 0xc));
	EXPECT_TRUE(Matches(hex_masked, 0x20));
	EXPECT_FALSE(Matches(hex_masked, 0x30));

	EXPECT_TRUE(ParseKey(L"match_bind_flags", L"shader_resource | bogus", true).op == FuzzyMatchOp::NEVER);
	EXPECT_TRUE(ParseKey(L"match_bind_flags", L"shader_resource & render_target", true).op == FuzzyMatchOp::NEVER);
}

static void TestTypeLists()
{
	Reset();
	Add(L"TextureOverrideX", L"match_type", L"buffer | texture3d");
	FuzzyResourceMatch fuzzy;
	EXPECT_TRUE(ParseOverride(&fuzzy));
	EXPECT_TRUE(fuzzy.matches_buffer && fuzzy.matches_tex3d);
	EXPECT_FALSE(fuzzy.matches_tex1d || fuzzy.matches_tex2d);

	Reset();
	Add(L"TextureOverrideX", L"match_type", L"!buffer");
	FuzzyResourceMatch rest;
	EXPECT_TRUE(ParseOverride(&rest));
	EXPECT_FALSE(rest.matches_buffer);
	EXPECT_TRUE(rest.matches_tex1d && rest.matches_tex2d && rest.matches_tex3d);

	Reset();
	Add(L"TextureOverrideX", L"match_type", L"buffer | bogus");
	FuzzyResourceMatch bad;
	EXPECT_FALSE(ParseOverride(&bad));
	EXPECT_FALSE(warnings.empty());
}

static void TestDrawCallLists()
{
	Reset();
	Add(L"TextureOverrideX", L"match_index_count", L"300 | 600");
	Add(L"TextureOverrideX", L"match_first_vertex", L"0:10");

	TextureOverride override;
	ParseTextureOverrideCommon(L"TextureOverrideX", &override, false, policy);

	core::DrawCallCounts counts;
	counts.IndexCount = 600;
	counts.FirstVertex = 5;
	EXPECT_TRUE(override.matches_draw(&counts));
	counts.IndexCount = 301;
	EXPECT_FALSE(override.matches_draw(&counts));
	counts.IndexCount = 300;
	counts.FirstVertex = 11;
	EXPECT_FALSE(override.matches_draw(&counts));

	std::vector<uint32_t> values;
	EXPECT_TRUE(override.match_index_count.exact_values(values));
	EXPECT_EQ(values.size(), size_t(2));
}

static void TestFilterSkipsUsageDefault()
{
	Reset();
	Add(L"FilterX", L"match_width", L"256");
	FuzzyResourceMatch fuzzy;
	EXPECT_TRUE(ParseTextureOverrideFuzzyMatch(L"FilterX", &fuzzy, policy, false));
	EXPECT_TRUE(fuzzy.Usage.op == FuzzyMatchOp::ALWAYS);

	Reset();
	Add(L"FilterX", L"match_usage", L"dynamic");
	FuzzyResourceMatch given;
	EXPECT_TRUE(ParseTextureOverrideFuzzyMatch(L"FilterX", &given, policy, false));
	ExpectTerm(given.Usage, FuzzyMatchOp::EQUAL, 2);
}

static FilterResult EvaluateParsed(const FilterDesc &parsed, const FilterResource &resource, const DrawCallCounts *draw = nullptr, const uint64_t dhash = 0)
{
	struct Probe { uint64_t value; } probe = {dhash};
	const DhashSource source = {[](void *context, uint64_t &out) {
		out = static_cast<Probe *>(context)->value;
		return true;
	}, &probe};
	return EvaluateFilter(parsed.rules, resource, draw, FuzzyResolution(1920, 1080), source);
}

static FilterResource Texture2D(const uint32_t hash, const uint32_t width)
{
	FilterResource resource;
	resource.hash = hash;
	resource.type = core::FuzzyResourceType::TEXTURE2D;
	resource.desc = TextureDesc();
	resource.desc.Width = width;
	return resource;
}

static void TestFilterHashAndDescription()
{
	FilterDesc parsed = ParseFilter(L"match_hash", L"deadbeef | 80000001");
	EXPECT_FALSE(parsed.is_empty);
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(0x80000001u, 64)).matched);
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(0x80000001u, 64)).by_hash);
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(0xdeadbeef, 64)).matched);
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(0x1, 64)).matched);

	parsed = ParseFilter(L"match_hash", L"123456789");
	EXPECT_TRUE(parsed.rules.never_matches);
	EXPECT_FALSE(warnings.empty());

	parsed = ParseFilter(L"match_width", L"256:1024 | 4096");
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(1, 512)).matched);
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(1, 2048)).matched);
	EXPECT_FALSE(parsed.is_empty);
	EXPECT_FALSE(parsed.rules.legacy_zero_dhash);

	// Filters do not default match_usage, so an immutable texture still matches.
	parsed = ParseFilter(L"match_format", L"BC7_UNORM | BC7_UNORM_SRGB");
	FilterResource immutable = Texture2D(1, 64);
	immutable.desc.Usage = 1;
	EXPECT_TRUE(EvaluateParsed(parsed, immutable, nullptr, 0).matched);

	parsed = ParseFilter(L"match_width", L"1024:256");
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(1, 512)).matched);
	EXPECT_FALSE(warnings.empty());
}

static void TestFilterDrawCallAndPriority()
{
	FilterDesc parsed = ParseFilter(L"match_index_count", L"300 | 600");
	DrawCallCounts counts;
	counts.IndexCount = 600;
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(1, 64)).matched);
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(1, 64), &counts).matched);

	parsed = ParseFilter(L"match_priority", L"5");
	EXPECT_EQ(EvaluateParsed(parsed, Texture2D(1, 64)).priority, 5);
	EXPECT_TRUE(parsed.rules.has_priority);
	EXPECT_TRUE(parsed.is_empty);
}

static void TestFilterDhashList()
{
	FilterDesc parsed = ParseFilter(L"match_dhash", L"ff | f0f0");
	EXPECT_EQ(parsed.match_dhash, uint64_t(0xff));
	EXPECT_EQ(parsed.rules.dhashes.size(), size_t(2));
	EXPECT_FALSE(parsed.is_empty);
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(1, 64), nullptr, 0xf0f1).matched);
	EXPECT_EQ(EvaluateParsed(parsed, Texture2D(1, 64), nullptr, 0xf0f1).dhash_distance, 1u);

	// A bad entry never matches, the valid ones of the same list still do.
	parsed = ParseFilter(L"match_dhash", L"xyz | ff | 12345678901234567");
	EXPECT_EQ(warnings.size(), size_t(2));
	EXPECT_EQ(parsed.match_dhash, uint64_t(0xff));
	EXPECT_TRUE(EvaluateParsed(parsed, Texture2D(1, 64), nullptr, 0xff).matched);
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(1, 64), nullptr, ~uint64_t(0xff)).matched);

	parsed = ParseFilter(L"match_dhash", L"xyz | not a hash");
	EXPECT_EQ(warnings.size(), size_t(2));
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(1, 64), nullptr, 0).matched);
	parsed = ParseFilter(L"match_dhash", L"xyz");
	EXPECT_FALSE(EvaluateParsed(parsed, Texture2D(1, 64), nullptr, 0).matched);

	// With no option, or only match_confidence, the dhash is compared against 0 as before.
	parsed = ParseFilter(L"match_confidence", L"0.5");
	EXPECT_TRUE(parsed.rules.legacy_zero_dhash);
	parsed = ParseFilter(L"match_hash", L"1");
	EXPECT_FALSE(parsed.rules.legacy_zero_dhash);

	// A format is a match option like any other, so a format-only filter has no dhash condition.
	parsed = ParseFilter(L"match_format", L"BC7_UNORM");
	EXPECT_FALSE(parsed.rules.legacy_zero_dhash);
	FilterResource bc7 = Texture2D(1, 64);
	bc7.desc.Format = 98;
	EXPECT_TRUE(EvaluateParsed(parsed, bc7, nullptr, 0xff).matched);
	bc7.desc.Format = 28;
	EXPECT_FALSE(EvaluateParsed(parsed, bc7, nullptr, 0).matched);
}

static TextureOverride MakeOverride(const wchar_t *section, const int priority)
{
	TextureOverride override;
	override.ini_section = section;
	override.priority = priority;
	return override;
}

static void TestOverrideSortOrder()
{
	const TextureOverride low = MakeOverride(L"TextureOverrideZ", -1);
	const TextureOverride mid_a = MakeOverride(L"TextureOverrideA", 0);
	const TextureOverride mid_b = MakeOverride(L"TextureOverrideB", 0);
	const TextureOverride high = MakeOverride(L"TextureOverrideA", 5);

	EXPECT_TRUE(TextureOverrideLess(low, mid_a));
	EXPECT_FALSE(TextureOverrideLess(mid_a, low));
	EXPECT_TRUE(TextureOverrideLess(mid_a, mid_b));
	EXPECT_FALSE(TextureOverrideLess(mid_b, mid_a));
	EXPECT_FALSE(TextureOverrideLess(mid_a, mid_a));
	EXPECT_TRUE(TextureOverrideLess(mid_b, high));

	TextureOverrideList list = {high, mid_b, low, mid_a};
	std::sort(list.begin(), list.end(), TextureOverrideLess);
	EXPECT_TRUE(list[0].ini_section == L"TextureOverrideZ");
	EXPECT_TRUE(list[1].ini_section == L"TextureOverrideA" && list[1].priority == 0);
	EXPECT_TRUE(list[2].ini_section == L"TextureOverrideB");
	EXPECT_TRUE(list[3].priority == 5);
}

int main()
{
	TestPlainNumbersAndOperators();
	TestOperatorMeaning();
	TestFieldOperands();
	TestMultipliersAndDivisors();
	TestDrawCallOperandsNeverMatch();
	TestRejectedNumericInput();
	TestNumericOptionsFillTheirFields();
	TestUsageDefaultsAndNames();
	TestMatchTypeNames();
	TestTypesNarrowedByFields();
	TestFormatNames();
	TestFlagsAndMasks();
	TestRejectedFlags();
	TestDrawCallOptions();
	TestRejectedDrawCallOption();
	TestBufferResize();
	TestCreationKeysWithDrawCallOptions();
	TestFilterOptions();
	TestOverrideSortOrder();
	TestListsAndRanges();
	TestListErrorsMatchNothing();
	TestNameLists();
	TestFlagLists();
	TestTypeLists();
	TestDrawCallLists();
	TestFilterSkipsUsageDefault();
	TestFilterHashAndDescription();
	TestFilterDrawCallAndPriority();
	TestFilterDhashList();
	return 0;
}
