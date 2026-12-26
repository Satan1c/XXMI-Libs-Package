#include "Script/Ini/SectionParse.h"
#include "Core/Text.h"
#include "Script/Ini/ResourceDesc.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Host/IniHost.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <sstream>
#include <vector>
#include <cctype>
#include <cstdint>
#include <string_view>

namespace xxmi {

namespace {

enum class ResourceDataFormat : DxgiFormatCode {
	UNSET = kFormatCodeUnset,
	R32G32B32A32_FLOAT = 2,
	R32G32B32A32_UINT = 3,
	R32G32B32A32_SINT = 4,
	R32G32B32_FLOAT = 6,
	R32G32B32_UINT = 7,
	R32G32B32_SINT = 8,
	R16G16B16A16_FLOAT = 10,
	R16G16B16A16_UNORM = 11,
	R16G16B16A16_UINT = 12,
	R16G16B16A16_SNORM = 13,
	R16G16B16A16_SINT = 14,
	R32G32_FLOAT = 16,
	R32G32_UINT = 17,
	R32G32_SINT = 18,
	R8G8B8A8_UNORM = 28,
	R8G8B8A8_UNORM_SRGB = 29,
	R8G8B8A8_UINT = 30,
	R8G8B8A8_SNORM = 31,
	R8G8B8A8_SINT = 32,
	R16G16_FLOAT = 34,
	R16G16_UNORM = 35,
	R16G16_UINT = 36,
	R16G16_SNORM = 37,
	R16G16_SINT = 38,
	D32_FLOAT = 40,
	R32_FLOAT = 41,
	R32_UINT = 42,
	R32_SINT = 43,
	R8G8_UNORM = 49,
	R8G8_UINT = 50,
	R8G8_SNORM = 51,
	R8G8_SINT = 52,
	R16_FLOAT = 54,
	D16_UNORM = 55,
	R16_UNORM = 56,
	R16_UINT = 57,
	R16_SNORM = 58,
	R16_SINT = 59,
	R8_UNORM = 61,
	R8_UINT = 62,
	R8_SNORM = 63,
	R8_SINT = 64,
	A8_UNORM = 65,
	R1_UNORM = 66,
	R8G8_B8G8_UNORM = 68,
	G8R8_G8B8_UNORM = 69,
	B8G8R8A8_UNORM = 87,
	B8G8R8X8_UNORM = 88,
	B8G8R8A8_UNORM_SRGB = 91,
	B8G8R8X8_UNORM_SRGB = 93,
};

void warn(const std::wstring &message)
{
	const auto &policy = host::GetIniHostPolicy();
	if (policy.warn)
		policy.warn(message);
}

void warn_narrow_value(const std::wstring &prefix, const std::string &value, const std::wstring &suffix)
{
	const auto &policy = host::GetIniHostPolicy();
	if (policy.warn_narrow_value)
		policy.warn_narrow_value(prefix, value, suffix);
}

void warn_float(const ResourceDataWarning warn_narrow, const char *format, const float value)
{
	char message[160];
	std::snprintf(message, std::size(message), format, value);
	warn_narrow(message);
}

static const char *type_to_format(float)
{
	return "%f%n";
}

static const char *type_to_format(const unsigned int)
{
	return "%u%n";
}

static const char *type_to_format(const signed int)
{
	return "%i%n";
}

static const char *type_to_format(const unsigned short)
{
	return "%hu%n";
}

static const char *type_to_format(const signed short)
{
	return "%hi%n";
}

static const char *type_to_format(const unsigned char)
{
	return "%hhu%n";
}

static const char *type_to_format(const signed char)
{
	return "%hhi%n";
}

// Hands each token to on_hex as the bits of a "0x" value, or to on_number as a T.
template <typename T, typename OnHex, typename OnNumber>
static void scan_data_tokens(std::istringstream *tokens, const OnHex on_hex, const OnNumber on_number)
{
	std::string token;
	T val = 0;
	int ret, len = 0;
	unsigned long long uval;

	while (std::getline(*tokens, token, ' ')) {
		if (token.empty())
			continue;

		ret = ScanNumbers(token.c_str(), "0x%llx%n", &uval, &len);
		if (ret != 0 && ret != EOF && static_cast<size_t>(len) == token.length()) {
			on_hex(uval);
			continue;
		}

		ret = ScanNumbers(token.c_str(), type_to_format(val), &val, &len);
		if (ret != 0 && ret != EOF && static_cast<size_t>(len) == token.length()) {
			on_number(val);
			continue;
		}

		warn_narrow_value(L"String-to-typed-array parse error: ", token, L"\n");
	}
}

// Hex tokens are bit patterns, truncated to the destination width.
// Keep the original little-endian byte interpretation without aliasing.
template <typename T>
static T value_from_bits(const unsigned long long bits)
{
	static_assert(sizeof(T) <= sizeof(bits));

	if constexpr (sizeof(T) == 1)
		return std::bit_cast<T>(static_cast<uint8_t>(bits));
	else if constexpr (sizeof(T) == 2)
		return std::bit_cast<T>(static_cast<uint16_t>(bits));
	else
		return std::bit_cast<T>(static_cast<uint32_t>(bits));
}

template <typename T>
static std::vector<T> string_to_typed_array(std::istringstream *tokens)
{
	std::vector<T> list;

	scan_data_tokens<T>(tokens,
		[&list](const unsigned long long bits) { list.push_back(value_from_bits<T>(bits)); },
		[&list](const T val) { list.push_back(val); });

	return list;
}

template <typename T>
static void ConstructInitialData(CustomResourceDesc &resource, std::istringstream *tokens)
{
	const std::vector<T> vals = string_to_typed_array<T>(tokens);

	std::vector<unsigned char> bytes(sizeof(T) * vals.size());
	if (!bytes.empty())
		memcpy(bytes.data(), vals.data(), bytes.size());

	resource.initial_data = std::make_shared<const std::vector<unsigned char>>(std::move(bytes));
}

template <typename Integer>
static void StoreNormalized(unsigned char *dst, const Integer value)
{
	memcpy(dst, &value, sizeof(value));
}

static float ClampNormalized(float val, const bool snorm, const ResourceDataWarning warn_narrow)
{
	if (std::isnan(val)) {
		warn_float(warn_narrow, "Special value unsupported as normalized integer: %f\n", val);
		return 0;
	}

	if (snorm) {
		if (val < -1.0 || val > 1.0)
			warn_float(warn_narrow, "Value out of [-1, +1] range: %f\n", val);
		return std::max(std::min(val, 1.0f), -1.0f);
	}

	if (val < 0.0 || val > 1.0)
		warn_float(warn_narrow, "Value out of [0, +1] range: %f\n", val);
	return std::max(std::min(val, 1.0f), 0.0f);
}

static void store_normalized_value(unsigned char *dst, const int bytes, const bool snorm, const float val)
{
	if (bytes == 2) {
		if (snorm)
			StoreNormalized(dst, static_cast<int16_t>(val * 0x7fff));
		else
			StoreNormalized(dst, static_cast<uint16_t>(val * 0xffff));
	} else {
		if (snorm)
			StoreNormalized(dst, static_cast<int8_t>(val * 0x7f));
		else
			StoreNormalized(dst, static_cast<uint8_t>(val * 0xff));
	}
}

static void store_channel_bits(unsigned char *dst, const int bytes, const unsigned long long bits, const ResourceDataWarning warn_narrow)
{
	if (bits >> (bytes * 8)) {
		char message[80];
		std::snprintf(message, std::size(message), "Value too wide for the %i-bit channel: 0x%llx\n", bytes * 8, bits);
		warn_narrow(message);
	}

	if (bytes == 2)
		StoreNormalized(dst, static_cast<uint16_t>(bits));
	else
		StoreNormalized(dst, static_cast<uint8_t>(bits));
}

static void ConstructInitialDataNorm(CustomResourceDesc &resource, std::istringstream *tokens, const int bytes, const bool snorm, const ResourceDataWarning warn_narrow)
{
	std::vector<unsigned char> buf;

	const auto add_channel = [&buf, bytes] {
		buf.resize(buf.size() + bytes);
		return buf.data() + buf.size() - bytes;
	};

	scan_data_tokens<float>(tokens,
		[&](const unsigned long long bits) { store_channel_bits(add_channel(), bytes, bits, warn_narrow); },
		[&](const float val) { store_normalized_value(add_channel(), bytes, snorm, ClampNormalized(val, snorm, warn_narrow)); });

	resource.initial_data = std::make_shared<const std::vector<unsigned char>>(std::move(buf));
}

// The text becomes buffer bytes one character at a time, so keep the legacy byte-per-character mapping.
static std::string text_to_data_bytes(const std::wstring &text)
{
	constexpr wchar_t MAX_BYTE_CHARACTER = 0xFF;
	std::string bytes;

	bytes.reserve(text.size());
	for (const wchar_t c : text)
		bytes.push_back(c <= MAX_BYTE_CHARACTER ? static_cast<char>(c) : '?');

	return bytes;
}

static void ConstructInitialDataString(CustomResourceDesc &resource, const std::string *data, DxgiFormatCode &runtime_format, const ResourceDataWarning warn_narrow)
{
	// Currently this requires a byte array format,
	// though we could possibly add utf32 (...
	// or the worst-of-all-worlds utf16) in the future to support text shaders with international character support.
	// The format cannot currently be specified inline, though we will allow it to be implied if not specified.
	switch(static_cast<ResourceDataFormat>(resource.override_format)) {
	case ResourceDataFormat::UNSET:
		runtime_format = static_cast<DxgiFormatCode>(ResourceDataFormat::R8_UINT);
		// Fall through
	case ResourceDataFormat::R8_UINT:
	case ResourceDataFormat::R8_SINT:
		// Drop the surrounding quotes; a shorter setting has no payload.
		if (data->length() < 2)
			return;
		resource.initial_data = std::make_shared<const std::vector<unsigned char>>(data->begin() + 1, data->end() - 1);
		return;
	default:
		warn_narrow("Unsupported format for specifying initial data as text\n");
		return;
	}
}

// One initial data format per case; the cases only differ in the element type and normalisation.
static void construct_initial_data_for_format(CustomResourceDesc &resource, std::istringstream *tokens, const ResourceDataFormat format,
		const std::string &token, const wchar_t *section, const ResourceDataWarning warn_narrow)
{
	switch (format) {
	case ResourceDataFormat::R32G32B32A32_FLOAT:
	case ResourceDataFormat::R32G32B32_FLOAT:
	case ResourceDataFormat::R32G32_FLOAT:
	case ResourceDataFormat::D32_FLOAT:
	case ResourceDataFormat::R32_FLOAT:
		ConstructInitialData<float>(resource, tokens);
		break;

	case ResourceDataFormat::R32G32B32A32_UINT:
	case ResourceDataFormat::R32G32B32_UINT:
	case ResourceDataFormat::R32G32_UINT:
	case ResourceDataFormat::R32_UINT:
		ConstructInitialData<unsigned int>(resource, tokens);
		break;

	case ResourceDataFormat::R32G32B32A32_SINT:
	case ResourceDataFormat::R32G32B32_SINT:
	case ResourceDataFormat::R32G32_SINT:
	case ResourceDataFormat::R32_SINT:
		ConstructInitialData<signed int>(resource, tokens);
		break;

	// TODO: 16-bit floats:
	// case ResourceDataFormat::R16G16B16A16_FLOAT:
	// case ResourceDataFormat::R16G16_FLOAT:
	// case ResourceDataFormat::R16_FLOAT:
	// 	break;

	case ResourceDataFormat::R16G16B16A16_UNORM:
	case ResourceDataFormat::R16G16_UNORM:
	case ResourceDataFormat::D16_UNORM:
	case ResourceDataFormat::R16_UNORM:
		ConstructInitialDataNorm(resource, tokens, 2, false, warn_narrow);
		break;

	case ResourceDataFormat::R16G16B16A16_SNORM:
	case ResourceDataFormat::R16G16_SNORM:
	case ResourceDataFormat::R16_SNORM:
		ConstructInitialDataNorm(resource, tokens, 2, true, warn_narrow);
		break;

	case ResourceDataFormat::R16G16B16A16_UINT:
	case ResourceDataFormat::R16G16_UINT:
	case ResourceDataFormat::R16_UINT:
		ConstructInitialData<unsigned short>(resource, tokens);
		break;

	case ResourceDataFormat::R16G16B16A16_SINT:
	case ResourceDataFormat::R16G16_SINT:
	case ResourceDataFormat::R16_SINT:
		ConstructInitialData<signed short>(resource, tokens);
		break;

	case ResourceDataFormat::R8G8B8A8_UNORM:
	case ResourceDataFormat::R8G8B8A8_UNORM_SRGB:
	case ResourceDataFormat::R8G8_UNORM:
	case ResourceDataFormat::R8_UNORM:
	case ResourceDataFormat::A8_UNORM:
	case ResourceDataFormat::R8G8_B8G8_UNORM:
	case ResourceDataFormat::G8R8_G8B8_UNORM:
	case ResourceDataFormat::B8G8R8A8_UNORM:
	case ResourceDataFormat::B8G8R8A8_UNORM_SRGB:
	// TODO: Not positive if I want to auto-expand the unused field to 0,
	// or parse it like the A8 versions. Putting off the decision:
	//	case ResourceDataFormat::B8G8R8X8_UNORM:
	//	case ResourceDataFormat::B8G8R8X8_UNORM_SRGB:
		ConstructInitialDataNorm(resource, tokens, 1, false, warn_narrow);
		break;

	case ResourceDataFormat::R8G8B8A8_SNORM:
	case ResourceDataFormat::R8G8_SNORM:
	case ResourceDataFormat::R8_SNORM:
		ConstructInitialDataNorm(resource, tokens, 1, true, warn_narrow);
		break;

	case ResourceDataFormat::R8G8B8A8_UINT:
	case ResourceDataFormat::R8G8_UINT:
	case ResourceDataFormat::R8_UINT:
		ConstructInitialData<unsigned char>(resource, tokens);
		break;

	case ResourceDataFormat::R8G8B8A8_SINT:
	case ResourceDataFormat::R8G8_SINT:
	case ResourceDataFormat::R8_SINT:
		ConstructInitialData<signed char>(resource, tokens);
		break;

	// TODO: case ResourceDataFormat::R1_UNORM:

	default:
		warn_narrow_value(L"Unsupported format ", token, L" for specifying initial data\n - [" + std::wstring(section) + L"]\n");
		return;
	}
}

}

// A structured or raw buffer has no format of its own, and a stride asks for a buffer without one.
static bool IsTypedBufferWithoutFormat(const CustomResourceDesc &resource)
{
	return resource.override_type == CustomResourceType::BUFFER && resource.override_format == kFormatCodeUnset
			&& resource.override_stride == -1;
}

void ParseResourceInitialData(CustomResourceDesc &resource, const wchar_t *section, DxgiFormatCode &runtime_format, const ResourceDataWarning warn_narrow)
{
	std::string setting, token;
	ResourceDataFormat format;

	if (!GetIniStringAndLog(section, L"data", nullptr, &setting))
		return;

	std::istringstream tokens(setting);

	switch (resource.override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			break;
		default:
			warn(L"Initial data currently only supported on buffers\n - [" + std::wstring(section) + L"]\n");
			// TODO: Support Textures as well (remember to fill out row/depth pitch)
			return;
	}

	if (!resource.filename.empty()) {
		warn(L"Initial data and filename cannot be used together\n - [" + std::wstring(section) + L"]\n");
		return;
	}

	// Check for text data:
	if (setting.length() >= 2 && setting.front() == '"' && setting.back() == '"') {
		std::wstring wide_setting;
		GetIniString(section, L"data", nullptr, &wide_setting);

		const std::string bytes = text_to_data_bytes(wide_setting);
		return ConstructInitialDataString(resource, &bytes, runtime_format, warn_narrow);
	}

	// The format can be specified inline as the first entry in the data line, or separately as its own setting.
	// Specifying it inline is mostly intended for structured buffers,
	// where the resource doesn't have one format, but we might still want to specify initial data,
	// and we will need a format for that.
	// Later we might expand this to allow formats to be specified elsewhere in the data line to switch parsing formats on the fly for more complex structured buffers.
	// e.g. data = R32_FLOAT 1 2 3 4
	std::getline(tokens, token, ' ');
	format = static_cast<ResourceDataFormat>(ParseDxgiFormatCode(token.c_str(), false));
	if (format == ResourceDataFormat::UNSET) {
		format = static_cast<ResourceDataFormat>(resource.override_format);
		tokens.seekg(0);
	}
	else if (IsTypedBufferWithoutFormat(resource)) {
		runtime_format = static_cast<DxgiFormatCode>(format);
	}

	construct_initial_data_for_format(resource, &tokens, format, token, section, warn_narrow);
}

}

namespace xxmi {

// Indexed by the DXGI_FORMAT value.
static const char *const dxgi_format_names[] = {
	"UNKNOWN",
	"R32G32B32A32_TYPELESS",
	"R32G32B32A32_FLOAT",
	"R32G32B32A32_UINT",
	"R32G32B32A32_SINT",
	"R32G32B32_TYPELESS",
	"R32G32B32_FLOAT",
	"R32G32B32_UINT",
	"R32G32B32_SINT",
	"R16G16B16A16_TYPELESS",
	"R16G16B16A16_FLOAT",
	"R16G16B16A16_UNORM",
	"R16G16B16A16_UINT",
	"R16G16B16A16_SNORM",
	"R16G16B16A16_SINT",
	"R32G32_TYPELESS",
	"R32G32_FLOAT",
	"R32G32_UINT",
	"R32G32_SINT",
	"R32G8X24_TYPELESS",
	"D32_FLOAT_S8X24_UINT",
	"R32_FLOAT_X8X24_TYPELESS",
	"X32_TYPELESS_G8X24_UINT",
	"R10G10B10A2_TYPELESS",
	"R10G10B10A2_UNORM",
	"R10G10B10A2_UINT",
	"R11G11B10_FLOAT",
	"R8G8B8A8_TYPELESS",
	"R8G8B8A8_UNORM",
	"R8G8B8A8_UNORM_SRGB",
	"R8G8B8A8_UINT",
	"R8G8B8A8_SNORM",
	"R8G8B8A8_SINT",
	"R16G16_TYPELESS",
	"R16G16_FLOAT",
	"R16G16_UNORM",
	"R16G16_UINT",
	"R16G16_SNORM",
	"R16G16_SINT",
	"R32_TYPELESS",
	"D32_FLOAT",
	"R32_FLOAT",
	"R32_UINT",
	"R32_SINT",
	"R24G8_TYPELESS",
	"D24_UNORM_S8_UINT",
	"R24_UNORM_X8_TYPELESS",
	"X24_TYPELESS_G8_UINT",
	"R8G8_TYPELESS",
	"R8G8_UNORM",
	"R8G8_UINT",
	"R8G8_SNORM",
	"R8G8_SINT",
	"R16_TYPELESS",
	"R16_FLOAT",
	"D16_UNORM",
	"R16_UNORM",
	"R16_UINT",
	"R16_SNORM",
	"R16_SINT",
	"R8_TYPELESS",
	"R8_UNORM",
	"R8_UINT",
	"R8_SNORM",
	"R8_SINT",
	"A8_UNORM",
	"R1_UNORM",
	"R9G9B9E5_SHAREDEXP",
	"R8G8_B8G8_UNORM",
	"G8R8_G8B8_UNORM",
	"BC1_TYPELESS",
	"BC1_UNORM",
	"BC1_UNORM_SRGB",
	"BC2_TYPELESS",
	"BC2_UNORM",
	"BC2_UNORM_SRGB",
	"BC3_TYPELESS",
	"BC3_UNORM",
	"BC3_UNORM_SRGB",
	"BC4_TYPELESS",
	"BC4_UNORM",
	"BC4_SNORM",
	"BC5_TYPELESS",
	"BC5_UNORM",
	"BC5_SNORM",
	"B5G6R5_UNORM",
	"B5G5R5A1_UNORM",
	"B8G8R8A8_UNORM",
	"B8G8R8X8_UNORM",
	"R10G10B10_XR_BIAS_A2_UNORM",
	"B8G8R8A8_TYPELESS",
	"B8G8R8A8_UNORM_SRGB",
	"B8G8R8X8_TYPELESS",
	"B8G8R8X8_UNORM_SRGB",
	"BC6H_TYPELESS",
	"BC6H_UF16",
	"BC6H_SF16",
	"BC7_TYPELESS",
	"BC7_UNORM",
	"BC7_UNORM_SRGB",
	"AYUV",
	"Y410",
	"Y416",
	"NV12",
	"P010",
	"P016",
	"420_OPAQUE",
	"YUY2",
	"Y210",
	"Y216",
	"NV11",
	"AI44",
	"IA44",
	"P8",
	"A8P8",
	"B4G4R4A4_UNORM"
};

static constexpr std::string_view FORMAT_PREFIX = "DXGI_FORMAT_";
// The narrowed text is capped like the fixed buffer it replaces.
static constexpr std::size_t MAX_FORMAT_TEXT = 41;

const char *DxgiFormatName(const unsigned int code)
{
	if (code < std::size(dxgi_format_names))
		return dxgi_format_names[code];
	return "UNKNOWN";
}

static bool EqualsInsensitive(const char *a, const char *b)
{
	for (; *a && *b; a++, b++) {
		if (std::toupper(static_cast<unsigned char>(*a)) != std::toupper(static_cast<unsigned char>(*b)))
			return false;
	}
	return *a == *b;
}

static bool EqualsInsensitivePrefix(const char *text, const std::string_view prefix)
{
	for (const char expected : prefix) {
		if (std::toupper(static_cast<unsigned char>(*text)) != expected)
			return false;
		text++;
	}
	return true;
}

static bool ParseDecimal(const char *text, DxgiFormatCode *code)
{
	const char *p = text;
	while (std::isspace(static_cast<unsigned char>(*p)))
		p++;

	bool negative = false;
	if (*p == '+' || *p == '-')
		negative = *p++ == '-';
	if (!std::isdigit(static_cast<unsigned char>(*p)))
		return false;

	unsigned long long value = 0;
	for (; std::isdigit(static_cast<unsigned char>(*p)); p++)
		value = (value * 10 + (*p - '0')) & 0xffffffffULL;
	if (*p)
		return false;

	auto unsigned_value = static_cast<std::uint32_t>(negative ? 0ULL - value : value);
	*code = static_cast<DxgiFormatCode>(unsigned_value);
	return true;
}

DxgiFormatCode ParseDxgiFormatCode(const char *text, const bool allow_numeric)
{
	DxgiFormatCode code;
	if (allow_numeric && ParseDecimal(text, &code))
		return code;

	if (EqualsInsensitivePrefix(text, FORMAT_PREFIX))
		text += FORMAT_PREFIX.size();

	for (std::size_t format = 0; format < std::size(dxgi_format_names); format++) {
		if (EqualsInsensitive(text, dxgi_format_names[format]))
			return static_cast<DxgiFormatCode>(format);
	}

	return kDxgiFormatInvalid;
}

DxgiFormatCode ParseDxgiFormatCode(const wchar_t *text, const bool allow_numeric)
{
	char narrow[MAX_FORMAT_TEXT + 1];
	std::size_t length = 0;

	for (; text[length] && length < MAX_FORMAT_TEXT; length++)
		narrow[length] = text[length] < 0x80 ? static_cast<char>(text[length]) : '?';
	narrow[length] = '\0';

	return ParseDxgiFormatCode(narrow, allow_numeric);
}

}
