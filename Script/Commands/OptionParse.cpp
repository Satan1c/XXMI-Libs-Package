#include "OptionParse.h"

namespace xxmi {

OptionWord NextOptionWord(const std::wstring &text, size_t &pos)
{
	while (pos < text.size() && text[pos] == L' ')
		pos++;

	const size_t start = pos;
	while (pos < text.size() && text[pos] != L' ')
		pos++;

	std::wstring word = text.substr(start, pos - start);
	if (pos < text.size())
		pos++;

	return {std::move(word), start};
}

}
