#include "DxgiFormatNames.h"

#include <cctype>
#include <cstdint>
#include <iterator>
#include <string_view>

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

	auto unsigned_value = static_cast<std::uint32_t>(negative ? -value : value);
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
