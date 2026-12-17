#pragma once

#include <optional>
#include <string>

#include "../../Graphics/Common/EnumName.h"
#include "ParseEnvironment.h"

namespace xxmi {

struct OptionWord {
	std::wstring text;
	size_t start;
};

// The next space separated word at or after pos, which then moves past the word and the one space that ends it.
// A list that ends in several spaces yields empty words, which the lookup below matches to the first option.
OptionWord NextOptionWord(const std::wstring &text, size_t &pos);

// Every word must be an option: the first one that is not goes to unrecognised when the caller can take one,
// any other is warned about and marks the result INVALID.
template <typename T>
T ParseOptionString(ParseEnvironment &environment, const EnumName_t<const wchar_t *, T> *names, const std::wstring &text,
		std::optional<std::wstring> *unrecognised = nullptr)
{
	T result = static_cast<T>(0);
	size_t pos = 0;

	if (unrecognised)
		unrecognised->reset();

	while (pos < text.size()) {
		OptionWord word = NextOptionWord(text, pos);
		T option = core::lookup_enum_val(names, word.text.c_str(), T::INVALID);

		if (option != T::INVALID) {
			result |= option;
			continue;
		}

		if (unrecognised && !*unrecognised) {
			*unrecognised = std::move(word.text);
			continue;
		}

		environment.Warn(L"WARNING: Unknown option: " + word.text + L"\n", false);
		result |= T::INVALID;
	}

	return result;
}

template <typename T>
struct OptionPrefix {
	T options = static_cast<T>(0);
	// The text from the first word that is no option on; empty when every word was one.
	std::optional<std::wstring> rest;
};

// Stops quietly at the first word that is not an option.
template <typename T>
OptionPrefix<T> ParseOptionPrefix(const EnumName_t<const wchar_t *, T> *names, const std::wstring &text)
{
	OptionPrefix<T> prefix;
	size_t pos = 0;

	while (pos < text.size()) {
		OptionWord word = NextOptionWord(text, pos);
		T option = core::lookup_enum_val(names, word.text.c_str(), T::INVALID);

		if (option == T::INVALID) {
			prefix.rest = text.substr(word.start);
			break;
		}

		prefix.options |= option;
	}

	return prefix;
}

}
