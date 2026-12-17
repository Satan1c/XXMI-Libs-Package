#pragma once

#include <string>

namespace xxmi {

class ParseEnvironment;

bool CheckIncludeCondition(ParseEnvironment &environment, const std::wstring &value, const std::wstring &ini_namespace,
		void (*log_info)(const std::wstring &), void (*warn)(const std::wstring &));
bool ParseIniFloat(ParseEnvironment &environment, const std::wstring &ini_namespace,
		const wchar_t *section, const wchar_t *key, const std::wstring &value, float &out, bool warn,
		void (*warning)(const std::wstring &));
bool EvaluateIniExpression(ParseEnvironment &environment, const std::wstring &ini_namespace,
		const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring &raw,
		const wchar_t *type_name, bool warn, bool &warned, bool &parsed, float &out,
		void (*warning)(const std::wstring &));

}
