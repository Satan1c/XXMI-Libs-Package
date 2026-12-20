#pragma once

#include <string>
#include <string_view>
#include <algorithm>
#include <cwctype>
#include <cstdio>
#include <cwchar>

namespace xxmi {

// Keeps the low byte of each wide character, as the 1.4.6 readers did.
// The cast is explicit: MSVC warns about the implicit loss (C4244).
inline std::string narrow_low_bytes(const std::wstring_view text)
{
	std::string out;
	out.reserve(text.size());

	for (const wchar_t c : text) {
		out.push_back(static_cast<char>(c));
	}

	return out;
}

}

namespace xxmi {

inline bool StartsWithNoCase(const std::wstring_view text, const std::wstring_view prefix)
{
	return text.size() >= prefix.size() &&
		std::equal(prefix.begin(), prefix.end(), text.begin(),
			[](const wchar_t a, const wchar_t b) { return std::towlower(a) == std::towlower(b); });
}

}

namespace xxmi {

// True for %s, %c, %[ (and their wide forms), which the _s variants read with an extra size argument.
template <typename Char>
constexpr bool HasTextConversion(const Char *format)
{
	for (; *format; format++) {
		if (*format != '%')
			continue;

		format++;
		if (*format == '%')
			continue;

		// Skip assignment suppression, width and length modifiers up to the conversion letter.
		while (*format && (*format == '*' || (*format >= '0' && *format <= '9') || *format == 'h' || *format == 'l'
				|| *format == 'L' || *format == 'q' || *format == 'j' || *format == 'z' || *format == 't'
				|| *format == 'I' || *format == 'w'))
			format++;

		if (*format == 's' || *format == 'S' || *format == 'c' || *format == 'C' || *format == '[')
			return true;
		if (!*format)
			break;
	}

	return false;
}

// Wrappers over sscanf and swscanf for numeric conversions only (%u, %x, %f, %n ...).
// For those, the _s variants accept exactly the same input and need no buffer sizes.
// %s, %c and %[ would need a size argument per output,
// so they fail with EOF instead of reading a missing argument.
// The _s functions are MSVC-only, so other compilers get the standard ones.
template <typename... Out>
int ScanNumbers(const char *text, const char *format, Out *...out)
{
	if (HasTextConversion(format))
		return EOF;

#ifdef _MSC_VER
	return sscanf_s(text, format, out...);
#else
	return std::sscanf(text, format, out...);
#endif
}

template <typename... Out>
int ScanNumbers(const wchar_t *text, const wchar_t *format, Out *...out)
{
	if (HasTextConversion(format))
		return EOF;

#ifdef _MSC_VER
	return swscanf_s(text, format, out...);
#else
	return std::swscanf(text, format, out...);
#endif
}

}

namespace xxmi {

// Returns the text up to (excluding) the newline that ends line max_lines.
inline std::wstring ClipToLines(const std::wstring &text, const size_t max_lines)
{
	size_t end = 0;

	for (size_t line = 0; line < max_lines; line++) {
		end = text.find(L'\n', end);
		if (end == std::wstring::npos)
			return text;
		if (line + 1 < max_lines)
			end++;
	}

	return text.substr(0, end);
}

}
