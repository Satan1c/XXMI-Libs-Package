#pragma once

#include <algorithm>
#include <vector>
#include <cstdint>
#include "Common/GraphicsEvent.h"
#include <string>
#include <memory>
#include <cstddef>
#include <forward_list>
#include "Core/Commands/ScriptCommand.h"
#include "Core/Variables/Variables.h"

namespace xxmi {

// The gates that skipped a pre run, one entry per skipped run, for the post list of the same pair to skip as well.
// The caller that runs the pair owns the ledger (a draw, a swap chain, a key override or a hook's stack),
// so another pair, thread or context never sees its entries.
using PreSkips = std::vector<const void*>;

// A gate can run a section's pre list more than once in one pair, and its readiness can change between the runs.
// Each skipped run is one entry, so the post list skips as many runs as the pre list did.
inline void note_pre_skip(PreSkips &skips, const void *gate, const bool skipped)
{
	if (skipped)
		skips.push_back(gate);
}

inline bool take_pre_skip(PreSkips &skips, const void *gate)
{
	const auto found = std::find(skips.begin(), skips.end(), gate);

	if (found == skips.end())
		return false;

	skips.erase(found);
	return true;
}

}

class FPSCounter
{
public:
	explicit FPSCounter(const float smoothing = 0.1f, const float min_fps = 1.0f) :
		m_smoothing(std::clamp(smoothing, 0.0f, 1.0f)),
		m_max_delta(static_cast<uint64_t>(1'000'000.0f / (std::max)(min_fps, 0.001f)))
	{}

	void Update(uint64_t system_tick_count);
	[[nodiscard]] float GetFPS() const;

private:
	float m_smoothing;
	uint64_t m_max_delta;

	uint64_t m_last_tick = 0;
	float m_average_frame_time = 0.0f;
	float m_fps = 0.0f;
	bool m_initialized = false;
};

inline void FPSCounter::Update(const uint64_t system_tick_count)
{
	if (!m_initialized)
	{
		m_last_tick = system_tick_count;
		m_initialized = true;
		return;
	}

	const uint64_t delta = system_tick_count - m_last_tick;
	m_last_tick = system_tick_count;

	// Ignore zero frame times and long pauses.
	if (delta == 0 || delta > m_max_delta)
		return;

	const float frame_time = static_cast<float>(delta) / 1'000'000.0f;

	if (m_average_frame_time == 0.0f)
		m_average_frame_time = frame_time;
	else
		m_average_frame_time += (frame_time - m_average_frame_time) * m_smoothing;

	m_fps = 1.0f / m_average_frame_time;
}

inline float FPSCounter::GetFPS() const
{
	return m_fps;
}

namespace xxmi {

class ExecutionContext;

// Lets a backend hold a program back until what it depends on is ready,
// without the runtime knowing what that is.
class LoadGate {
public:
	virtual ~LoadGate() = default;

	// Called for each run of the program the gate is attached to, with that run's context;
	// false skips the whole run.
	virtual bool Allows(ExecutionContext &context, bool post) = 0;
};

}

namespace xxmi {

class ExecutionContext {
public:
	explicit ExecutionContext(const GraphicsEvent event = {}) : event(event) {}
	virtual ~ExecutionContext() = default;
	virtual bool SkipDraw() { return false; }

	// Portable log hook for script commands.
	// The DX11 backend overrides this to route to FrameAnalysisLog with the recursion/extra-indent prefix;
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

	// Points at the ledger of the pre/post pair this run belongs to when the caller that runs the pair owns one.
	// Without one, the run keeps its own, which is right for lists run together in one context.
	PreSkips *shared_pre_skips = nullptr;

	PreSkips &pre_skips() { return shared_pre_skips ? *shared_pre_skips : own_pre_skips; }

private:
	PreSkips own_pre_skips;
};

}

namespace xxmi {

// A load gate whose post list skips exactly the runs its pre list skipped,
// so that the two lists of a section both run or both skip, whenever the files finish loading in between.
// The skips live in the run's pair ledger, not in the gate.
class PairedLoadGate : public LoadGate {
public:
	explicit PairedLoadGate(const bool has_pre) :
		has_pre(has_pre)
	{}

	bool Allows(ExecutionContext &context, const bool post) final
	{
		PreSkips &skips = context.pre_skips();

		// A shader regex can link a pre list into a section whose gate was built without one,
		// so the ledger is asked first:
		if (post) {
			if (take_pre_skip(skips, this))
				return false;

			if (has_pre)
				return true;
		}

		const bool ready = IsReady(context);

		if (!post)
			note_pre_skip(skips, this, !ready);

		return ready;
	}

protected:
	virtual bool IsReady(ExecutionContext &context) = 0;

private:
	bool has_pre;
};

}

namespace xxmi {

class ExecutionContext;
class ScriptProgram;

struct ElseMarker {};

class ConditionalBranches {
public:
	explicit ConditionalBranches(bool else_if = false);
	virtual ~ConditionalBranches() = default;

	bool pre_finalised = false;
	bool post_finalised = false;
	bool has_nested_else_if = false;
	const bool is_else_if;

	// The compiler keeps these alive while optimizing registered branch programs.
	std::shared_ptr<ScriptProgram> true_commands_pre;
	std::shared_ptr<ScriptProgram> true_commands_post;
	std::shared_ptr<ScriptProgram> false_commands_pre;
	std::shared_ptr<ScriptProgram> false_commands_post;
};

bool CloseConditionalBranches(ScriptProgram &program, bool post);
ScriptProgram &BranchForPhase(const ExecutionContext &context, ScriptProgram &pre, ScriptProgram &post);

}

// Link-time seam: each graphics API DLL defines these in its own sources,
// and the host tests link the stubs in tests/support/RuntimeBackendStubs.cpp.



// Lets GCC and Clang check the arguments against a printf-style format;
// MSVC has no equivalent attribute and skips it.
#if defined(__GNUC__) || defined(__clang__)
#define XXMI_PRINTF_FORMAT(format_index, first_arg) __attribute__((format(printf, format_index, first_arg)))
#else
#define XXMI_PRINTF_FORMAT(format_index, first_arg)
#endif

namespace xxmi {

class ScriptProgram;
class ScriptRunObserver;

// Instruments the nested lists a command runs, for profiling and block tracking.
ScriptRunObserver *ScriptObserver();

// The storage of one ini param component, as a flat index (IniParamRef::slot()).
float *IniParamSlot(std::size_t slot);

// How many rows of four floats the ini params currently hold.
std::size_t IniParamRows();

// Milliseconds on a clock that only moves forward, read live:
// input repeat and override transitions time themselves against it,
// not against the per-frame sample in TimingState.
std::uint64_t MonotonicMs();

// Runs a command list on the immediate context,
// of the device that is dispatching overrides.
// The pre and post runs of one override pass the same ledger, which its gates skip through.
void RunOverrideProgram(ScriptProgram &program, bool post, PreSkips &pre_skips);

// Writes the ini params to the GPU after an override changed them.
void UploadIniParams();

// Shows a warning on the overlay, and logs it.
void LogOverlayWarning(const std::wstring &message);

// printf-style lines for the backend log, dropped below the named verbosity.
void LogInfoMessage(const char *format, ...) XXMI_PRINTF_FORMAT(1, 2);
void LogDebugMessage(const char *format, ...) XXMI_PRINTF_FORMAT(1, 2);

}

namespace xxmi {

class ScriptProgram {
public:
	// Using vector of pointers to allow mixed types, and shared_ptr to handle destruction of each object:
	typedef std::vector<std::shared_ptr<ScriptCommand>> Commands;
	Commands commands;

	// For local/static variables.
	// These are only used in the main pre command list as the post command list and any sub command lists
	// (if blocks, etc) shares the same local variables and scope object as the pre list.
	// static_vars used to hold the variables in the pre command list,
	// so they can be freed along with the command list,
	// but at runtime they are accessed directly by pointer.
	// forward_list is used because it doesn't invalidate pointers on insertion like vectors do.
	std::forward_list<ScriptVariable> static_vars;
	VariableScope *scope = nullptr;

	// For performance metrics:
	std::wstring ini_section;
	bool post = false;
	std::int64_t time_spent_inclusive = 0;
	std::int64_t time_spent_exclusive = 0;
	unsigned executions = 0;
	unsigned profiling_generation = 0;

	bool runtime_populated = false;

	// Shared, because a program is copied by value in places (key overrides):
	std::shared_ptr<LoadGate> load_gate;

	void clear();

	bool SetSourceCommandList(ScriptProgram* source);
	ScriptProgram* ResolveCommandList();
	bool noop();
	// What the runtime skips: a list that resolves to no commands, runtime populated or not.
	bool empty();

private:
	ScriptProgram* source_command_list = nullptr;
};

}

namespace xxmi {

class ExecutionContext;
class ScriptCommand;
class ScriptProgram;

struct ScriptRunTiming {
	std::int64_t list_start_time = 0;
	std::int64_t cmd_start_time = 0;
	std::int64_t saved_recursive_time = 0;
};

class ScriptRunObserver {
public:
	virtual ~ScriptRunObserver() = default;

	virtual void RecursionLimit(const ScriptProgram &) {}
	virtual void BeginBlock(const ExecutionContext &) {}
	virtual void EndBlock(const ExecutionContext &) {}
	virtual void BeginProgram(ScriptProgram &, ExecutionContext &, ScriptRunTiming &) {}
	virtual void EndProgram(ScriptProgram &, ExecutionContext &, const ScriptRunTiming &) {}
	[[nodiscard]] virtual bool ProfileCommands() const { return false; }
	virtual void BeginCommand(ScriptCommand &, ScriptRunTiming &) {}
	virtual void EndCommand(ScriptCommand &, const ExecutionContext &, const ScriptRunTiming &) {}
};

void RunScriptProgram(ScriptProgram &program, ExecutionContext &context,
		bool recursive = true, ScriptRunObserver *observer = nullptr);

}
