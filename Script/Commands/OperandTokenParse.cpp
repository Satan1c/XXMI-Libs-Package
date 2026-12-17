#include "OperandTokenParse.h"

#include <cwchar>
#include <string_view>

#include "../../Graphics/Common/EnumName.h"
#include "../Ini/CustomResourceDesc.h"
#include "../Ini/DxgiFormatNames.h"

namespace xxmi {

namespace {

struct ScissorSideName {
	const wchar_t *name;
	ScissorSide side;
};

constexpr ScissorSideName scissor_side_names[] = {
	{L"left", ScissorSide::Left},
	{L"top", ScissorSide::Top},
	{L"right", ScissorSide::Right},
	{L"bottom", ScissorSide::Bottom},
};

constexpr std::wstring_view dxgi_format_prefix = L"dxgi_format_";
constexpr std::wstring_view d3d11_bind_prefix = L"d3d11_bind_";

// The shortest suffix each prefix is followed by in a valid keyword.
constexpr size_t dxgi_format_min_suffix = 2;
constexpr size_t d3d11_bind_min_suffix = 7;

bool has_keyword_prefix(const std::wstring &token, std::wstring_view prefix, size_t min_suffix)
{
	return token.size() >= prefix.size() + min_suffix && !token.compare(0, prefix.size(), prefix);
}

bool parse_scissor_side(const wchar_t *side, ScissorSide *out)
{
	for (const ScissorSideName &entry : scissor_side_names) {
		if (!wcscmp(side, entry.name)) {
			*out = entry.side;
			return true;
		}
	}

	return false;
}

}

bool ParseScissorToken(const std::wstring &token, const unsigned count, ScissorToken *out)
{
	unsigned index = 0;
	int side_start = 0;
	int ret = swscanf(token.c_str(), L"scissor%u_%n", &index, &side_start);

	if (ret != 1 || index >= count)
		return false;

	if (!parse_scissor_side(token.c_str() + side_start, &out->side))
		return false;

	out->index = index;

	return true;
}

bool ParseConstantKeyword(const std::wstring &token, float *out)
{
	if (has_keyword_prefix(token, dxgi_format_prefix, dxgi_format_min_suffix)) {
		DxgiFormatCode format = ParseDxgiFormatCode(token.c_str(), false);
		if (format == kDxgiFormatInvalid)
			return false;

		*out = (float)format;
		return true;
	}

	if (has_keyword_prefix(token, d3d11_bind_prefix, d3d11_bind_min_suffix)) {
		CustomResourceBindFlags flags = core::lookup_enum_val<const wchar_t *, CustomResourceBindFlags>(
			CustomResourceBindFlagNames, token.c_str() + d3d11_bind_prefix.size(), CustomResourceBindFlags::INVALID);

		if (flags == CustomResourceBindFlags::INVALID)
			return false;

		*out = (float)flags;
		return true;
	}

	return false;
}

}
