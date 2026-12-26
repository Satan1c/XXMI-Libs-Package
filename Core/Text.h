#pragma once

#include <climits>
#include <cwchar>
#include <string>
#include <string_view>
#include <optional>
#include <vector>
#include <algorithm>
#include <cwctype>
#include <cstdio>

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

// The text in the current locale's multibyte encoding, whole and terminated.
// It stops at the first character the locale cannot convert, as the wcstombs calls it replaces did.
inline std::string locale_narrow(const wchar_t *text)
{
	std::string out;
	std::mbstate_t state{};
	char converted[MB_LEN_MAX];

	for (; *text; ++text) {
		size_t length = static_cast<size_t>(-1);

#ifdef _MSC_VER
		// With the DLL's CRT defines, wcrtomb returns one less than the byte count here.
		wcrtomb_s(&length, converted, *text, &state);
#else
		length = std::wcrtomb(converted, *text, &state);
#endif

		if (length == static_cast<size_t>(-1))
			break;

		out.append(converted, length);
	}

	return out;
}

}

namespace xxmi {

// The extension of the last path component with its dot, or empty when it has none.
inline std::wstring_view file_extension(const std::wstring_view path)
{
	const size_t name_start = path.find_last_of(L"\\/");
	const std::wstring_view name = name_start == std::wstring_view::npos ? path : path.substr(name_start + 1);
	const size_t dot = name.rfind(L'.');

	if (dot == std::wstring_view::npos)
		return {};

	return name.substr(dot);
}

// The directory with its trailing backslash, or empty when the path has no separator.
inline std::wstring_view directory_part(const std::wstring_view path)
{
	const size_t separator = path.find_last_of(L"\\/");

	return separator == std::wstring_view::npos ? std::wstring_view() : path.substr(0, separator + 1);
}

inline std::wstring_view without_extension(const std::wstring_view path)
{
	return path.substr(0, path.size() - file_extension(path).size());
}

inline std::wstring_view trim_trailing_spaces(std::wstring_view text)
{
	while (!text.empty() && text.back() == L' ')
		text.remove_suffix(1);

	return text;
}

// The end of the path that is as long as the given tail, for the caller to compare with it.
// Nothing when it would start inside a folder or file name: "Game.exe" must not match "MyGame.exe".
inline std::optional<std::wstring_view> path_end_for(const std::wstring_view path, const std::wstring_view tail)
{
	if (tail.empty() || path.size() < tail.size())
		return std::nullopt;

	const size_t start = path.size() - tail.size();
	if (start > 0 && tail.front() != L'\\' && path[start - 1] != L'\\')
		return std::nullopt;

	return path.substr(start);
}

// Splits "name1,name2 name3" at any run of commas and whitespace.
inline std::vector<std::string> split_name_list(const std::string_view text)
{
	constexpr std::string_view separators = ", \t\r\n\v\f";
	std::vector<std::string> names;

	size_t start = text.find_first_not_of(separators);
	while (start != std::string_view::npos) {
		const size_t end = std::min(text.find_first_of(separators, start), text.size());

		names.emplace_back(text.substr(start, end - start));
		start = text.find_first_not_of(separators, end);
	}

	return names;
}

// The path with its trailing extension swapped for another; nothing when it does not end with the old one.
inline std::optional<std::wstring> replace_extension(const std::wstring_view path, const std::wstring_view from,
		const std::wstring_view to)
{
	if (path.size() < from.size() || path.substr(path.size() - from.size()) != from)
		return std::nullopt;

	return std::wstring(path.substr(0, path.size() - from.size())).append(to);
}

// The sibling shader files that would shadow the given one.
// An HLSL file (its name has "_replace") conflicts with assembly files;
// an assembly file conflicts with HLSL files, text or binary.
inline std::vector<std::wstring> conflicting_shader_paths(const std::wstring_view path)
{
	const size_t name_start = directory_part(path).size();
	const std::wstring_view name = path.substr(name_start);
	const size_t replace_pos = name.find(L"_replace");
	const size_t dot_pos = name.find(L'.');
	const bool is_hlsl = replace_pos != std::wstring_view::npos;

	if (!is_hlsl && dot_pos == std::wstring_view::npos)
		return {};

	const std::wstring stem(path.substr(0, name_start + (is_hlsl ? replace_pos : dot_pos)));
	const std::wstring_view suffix = is_hlsl ? L"" : L"_replace";

	return { stem + std::wstring(suffix) + L".txt", stem + std::wstring(suffix) + L".bin" };
}

// A path of this many characters plus its terminator fits a buffer of the given capacity.
inline bool fits_path_buffer(const size_t chars, const size_t capacity)
{
	return chars < capacity;
}

}

namespace xxmi {

// Returns the position after the bracket that closes the one at text, or after text itself when it is left open.
inline const char *SkipBrackets(const char *const text)
{
	int depth = 0;

	for (const char *pos = text; *pos; pos++) {
		if (*pos == '(' || *pos == '[')
			depth++;
		else if ((*pos == ')' || *pos == ']') && --depth == 0)
			return pos + 1;
	}

	return text + 1;
}

// Returns the position of the next comma outside brackets, or the end of the text.
inline const char *FindListItemEnd(const char *text)
{
	while (*text && *text != ',')
		text = *text == '(' || *text == '[' ? SkipBrackets(text) : text + 1;

	return text;
}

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
