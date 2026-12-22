#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace xxmi {

namespace utf8_detail {

constexpr std::uint32_t REPLACEMENT_CHARACTER = 0xFFFD;
constexpr std::uint32_t MAX_CODE_POINT = 0x10FFFF;
constexpr std::uint32_t HIGH_SURROGATE_FIRST = 0xD800;
constexpr std::uint32_t LOW_SURROGATE_FIRST = 0xDC00;
constexpr std::uint32_t SURROGATE_LAST = 0xDFFF;

constexpr bool is_high_surrogate(const std::uint32_t unit)
{
	return unit >= HIGH_SURROGATE_FIRST && unit < LOW_SURROGATE_FIRST;
}

constexpr bool is_low_surrogate(const std::uint32_t unit)
{
	return unit >= LOW_SURROGATE_FIRST && unit <= SURROGATE_LAST;
}

inline void append_code_point(std::string &out, const std::uint32_t code_point)
{
	if (code_point < 0x80) {
		out.push_back(static_cast<char>(code_point));
	} else if (code_point < 0x800) {
		out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
		out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
	} else if (code_point < 0x10000) {
		out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
		out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
	} else {
		out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
		out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
		out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
		out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
	}
}

// Reads the code point at text[index].
// A UTF-16 surrogate pair consumes two units and advances index to the second.
// A lone surrogate or a value above U+10FFFF becomes U+FFFD.
inline std::uint32_t decode_code_point(const std::wstring_view text, std::size_t &index)
{
	const auto unit = static_cast<std::uint32_t>(text[index]);

	if constexpr (sizeof(wchar_t) == 2) {
		if (is_high_surrogate(unit) && index + 1 < text.size()
				&& is_low_surrogate(static_cast<std::uint32_t>(text[index + 1]))) {
			const auto low = static_cast<std::uint32_t>(text[++index]);
			return 0x10000 + ((unit - HIGH_SURROGATE_FIRST) << 10) + (low - LOW_SURROGATE_FIRST);
		}
	}

	const bool surrogate = unit >= HIGH_SURROGATE_FIRST && unit <= SURROGATE_LAST;
	if (surrogate || unit > MAX_CODE_POINT)
		return REPLACEMENT_CHARACTER;

	return unit;
}

}

// Encodes wide text as UTF-8 on any platform:
// wchar_t holds UTF-16 on Windows and UTF-32 elsewhere.
// Lone surrogates and values above U+10FFFF become U+FFFD.
inline std::string wide_to_utf8(const std::wstring_view text)
{
	std::string out;
	out.reserve(text.size());

	for (std::size_t i = 0; i < text.size(); i++) {
		utf8_detail::append_code_point(out, utf8_detail::decode_code_point(text, i));
	}

	return out;
}

}
