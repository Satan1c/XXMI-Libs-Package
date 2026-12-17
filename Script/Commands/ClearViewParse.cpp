#include "ClearViewParse.h"

#include <algorithm>
#include <bit>
#include <cwchar>
#include <sstream>

#include "ClearViewSpecs.h"

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t kClearChannels = 4;

// Tries the word as a hex value first: that way the user did not intend floats,
// and integers that need more than 24 significant bits survive, e.g. 0xffffffff cannot be stored as a float.
bool ReadHexValue(const wstring &token, ClearViewSpec &spec, size_t index)
{
	unsigned value;
	int length;
	int matched = swscanf(token.c_str(), L"0x%x%n", &value, &length);

	if (matched == 0 || matched == EOF || static_cast<size_t>(length) != token.length())
		return false;

	spec.uint_values[index] = value;
	spec.float_values[index] = std::bit_cast<float>(value);
	spec.clear_uav_uint = true;

	return true;
}

// A float may be what the user meant or an integer: floats are assumed, and both arrays hold it
// in case an integer clear turns out to be needed.
bool ReadFloatValue(const wstring &token, ClearViewSpec &spec, size_t index)
{
	float value;
	int length;
	int matched = swscanf(token.c_str(), L"%f%n", &value, &length);

	if (matched == 0 || matched == EOF || static_cast<size_t>(length) != token.length())
		return false;

	spec.float_values[index] = value;
	spec.uint_values[index] = static_cast<unsigned>(value);

	return true;
}

bool ReadValue(const wstring &token, ClearViewSpec &spec, size_t index)
{
	return ReadHexValue(token, spec, index) || ReadFloatValue(token, spec, index);
}

bool ReadOption(const wstring &token, ClearViewSpec &spec)
{
	if (token == L"int")
		spec.clear_uav_uint = true;
	else if (token == L"depth")
		spec.clear_depth = true;
	else if (token == L"stencil")
		spec.clear_stencil = true;
	else
		return false;

	return true;
}

bool ReadTarget(const wstring &token, const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ClearViewSpec &spec)
{
	// A failed parse is kept too: only the recognised type decides whether the next word may be the target.
	ParsedResourceTarget attempt;
	attempt.spec = spec.target.spec;

	const bool parsed = ParseResourceTarget(token.c_str(), true, ini_namespace, scope, true, false, environment, &attempt);
	spec.target = std::move(attempt);

	return parsed;
}

bool ReadWords(const wstring &value, const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ClearViewSpec &spec, size_t *value_count)
{
	std::wistringstream words(value);
	wstring token;

	while (std::getline(words, token, L' ')) {
		if (spec.target.spec.type == ResourceCopyTargetType::INVALID
				&& ReadTarget(token, ini_namespace, scope, environment, spec))
			continue;

		if (*value_count < kClearChannels && ReadValue(token, spec, *value_count)) {
			(*value_count)++;
			continue;
		}

		if (!ReadOption(token, spec))
			return false;
	}

	return spec.target.spec.type != ResourceCopyTargetType::INVALID;
}

// The first value is the depth, the second the stencil, unless only the stencil is cleared: then the first is.
// The last value given fills the channels after it, which lets a single value clear every channel of a view;
// that happens after the depth stencil values are noted, since the depth must never reach the stencil.
void SettleValues(ClearViewSpec &spec, size_t value_count)
{
	spec.depth_value = spec.float_values[0];
	spec.stencil_value = static_cast<uint8_t>(spec.uint_values[1]);
	if (spec.clear_stencil && !spec.clear_depth)
		spec.stencil_value = static_cast<uint8_t>(spec.uint_values[0]);

	for (size_t i = std::max<size_t>(1, value_count); i < kClearChannels; i++) {
		spec.uint_values[i] = spec.uint_values[i - 1];
		spec.float_values[i] = spec.float_values[i - 1];
	}
}

}

bool ParseClearViewCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	ClearViewSpec spec;
	size_t value_count = 0;

	if (!ReadWords(value, ini_namespace, lists.pre_list->scope, environment, spec, &value_count))
		return false;

	SettleValues(spec, value_count);

	return AddCommandToList(environment, factory.CreateClearView(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
