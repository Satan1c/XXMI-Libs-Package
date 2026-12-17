#include "IniProgram.h"

#include <algorithm>
#include <cwctype>
#include <iterator>

#include "../../Core/Runtime/ScriptProgram.h"
#include "TimingPrefix.h"

namespace xxmi {

void CompileIniProgram(const wchar_t *section, IniSectionVector &lines, ScriptProgram &pre,
		ScriptProgram *post, const wchar_t *const *whitelist, const std::wstring_view user_namespace,
		const IniProgramParser &parse, const IniProgramWarning warn)
{
	IniSectionSet whitelisted_keys;
	VariableScope scope;
	scope.emplace_front();

	pre.ini_section = section;
	pre.post = false;
	pre.scope = &scope;
	if (post) {
		post->ini_section = section;
		post->post = true;
		post->scope = &scope;
	}

	for (auto &entry : lines) {
		auto &key = entry.first;
		auto &value = entry.second;
		auto &raw = entry.raw_line;
		// The ordered command lines are normalized independently of the key-value map.
		std::transform(key.begin(), key.end(), key.begin(), towlower);
		std::transform(value.begin(), value.end(), value.begin(), towlower);
		std::transform(raw.begin(), raw.end(), raw.begin(), towlower);

		if (whitelist) {
			auto setting = whitelist;
			for (; *setting && key != *setting; ++setting) {}
			if (*setting) {
				if (!whitelisted_keys.insert(key).second)
					warn(L"Duplicate non-command list key found: " + key + L"\n - [" + section + L"]\n");
				continue;
			}
		}

		auto *destination = &pre;
		ScriptProgram *explicit_destination = nullptr;
		const wchar_t *command_key = key.c_str();
		if (post) {
			bool is_post;
			if (const size_t prefix = TimingPrefixLength(key, &is_post)) {
				command_key += prefix;
				explicit_destination = is_post ? post : &pre;
				if (is_post)
					destination = post;
			}
		}

		if (parse({.section = section, .key = command_key, .value = &value, .raw = &raw, .destination = destination, .explicit_destination = explicit_destination,
				.pre = &pre, .post = post, .name_space = &entry.ini_namespace}))
			continue;

		// Unknown persistent entries are reported separately by the host.
		if (!user_namespace.empty() && entry.ini_namespace == user_namespace)
			continue;

		warn(L"Unrecognised entry: " + raw + L"\n - [" + section + L"] @ [" + entry.ini_namespace + L"]\n");
	}

	if (std::distance(scope.begin(), scope.end()) != 1)
		warn(std::wstring(L"Scope unbalanced\n - [") + section + L"]\n");

	pre.scope = nullptr;
	if (post)
		post->scope = nullptr;
}

}
