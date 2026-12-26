#pragma once

#include <cctype>
#include <charconv>
#include <optional>
#include <string_view>
#include <system_error>

// Portable on purpose, so the host tests can build it: the values are those of the WH_* macros in WinUser.h.
struct HookTypeName
{
	std::string_view name;
	int value;
};

constexpr HookTypeName hook_type_names[] = {
	{"WH_MSGFILTER", -1},
	{"WH_JOURNALRECORD", 0},
	{"WH_JOURNALPLAYBACK", 1},
	{"WH_KEYBOARD", 2},
	{"WH_GETMESSAGE", 3},
	{"WH_CALLWNDPROC", 4},
	{"WH_CBT", 5},
	{"WH_SYSMSGFILTER", 6},
	{"WH_MOUSE", 7},
	{"WH_DEBUG", 9},
	{"WH_SHELL", 10},
	{"WH_FOREGROUNDIDLE", 11},
	{"WH_CALLWNDPROCRET", 12},
	{"WH_KEYBOARD_LL", 13},
	{"WH_MOUSE_LL", 14},
};

inline bool equals_hook_type_name(const std::string_view text, const std::string_view name)
{
	if (text.size() != name.size())
		return false;

	for (size_t i = 0; i < text.size(); i++) {
		if (toupper(static_cast<unsigned char>(text[i])) != name[i])
			return false;
	}

	return true;
}

// Accepts a WH_* name in any case or a whole decimal number, and nothing else.
inline std::optional<int> parse_hook_type(const std::string_view text)
{
	for (const HookTypeName &hook_type : hook_type_names) {
		if (equals_hook_type_name(text, hook_type.name))
			return hook_type.value;
	}

	int number = 0;
	const char *end = text.data() + text.size();
	const std::from_chars_result result = std::from_chars(text.data(), end, number);

	if (result.ec != std::errc() || result.ptr != end)
		return std::nullopt;

	return number;
}
