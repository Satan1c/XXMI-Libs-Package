#pragma once

#include "../../Graphics/Common/GraphicsEvent.h"

#include <string>

namespace xxmi {

class ExecutionContext {
public:
	explicit ExecutionContext(const GraphicsEvent event = {}) : event(event) {}
	virtual ~ExecutionContext() = default;
	virtual bool SkipDraw() { return false; }

	// Portable log hook for script commands. The DX11 backend overrides this
	// to route to FrameAnalysisLog with the recursion/extra-indent prefix;
	// other backends and the portable tests leave it as the default no-op.
	virtual void ScriptLog(const wchar_t *) {}

	// Commands check this before building a log line:
	// a run with logging off must not allocate for text nobody reads.
	// True by default so a portable context that captures ScriptLog sees every line.
	[[nodiscard]] virtual bool ScriptLogEnabled() const { return true; }

	void ScriptLogLine(const std::wstring &line)
	{
		if (ScriptLogEnabled())
			ScriptLog((line + L"\n").c_str());
	}

	const GraphicsEvent event;
	bool post = false;

	// Set by anything that changed an ini param, for the backend to upload once the run is over.
	bool update_params = false;
	bool aborted = false;

	// Counts the reads of an indexed ini param that were out of range:
	// an assignment compares it before and after to tell that a nested read failed.
	unsigned invalid_ini_param_reads = 0;
	int recursion = 0;
	int extra_indent = 0;
};

}
