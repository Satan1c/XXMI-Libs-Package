#pragma once

// The canonical log-capturing ExecutionContext for the portable tests,
// replacing the 10 copy-pasted LogContext mocks. Kept in its own header so
// pure-utility tests (Hash, FlatHashMap) that never touch ExecutionContext
// do not drag it in.

#include "../Script/Runtime/ExecutionContext.h"

#include <vector>

namespace xxmi_test {

class LogContext : public xxmi::ExecutionContext {
public:
	std::vector<std::wstring> logs;
	std::vector<std::wstring> warnings;
	int skip_draw_calls = 0;

	bool SkipDraw() override { skip_draw_calls++; return true; }
	void ScriptLog(const wchar_t *msg) override { logs.emplace_back(msg); }
};

}
