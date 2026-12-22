#pragma once

using namespace std;

#include <string>
#include <ctime>
#include <chrono>
#include <cstdarg>
#include <cstdio>

// Wrappers to make logging cleaner.

enum class LogVerbosity : int8_t {
	INVALID = -1,
	DISABLED = 0,
	WARNING = 1,
	INFO = 2,
	DEBUG = 3,
};

extern FILE* LogFile;
extern LogVerbosity gLogVerbosity;
extern bool gLogDebug;

// Note that for now I've left the definitions of LogFile and LogDebug as they
// were - either declared locally in a file, as an extern, or from another
// namespace altogether. At some point this needs to be cleaned up, but it's
// probably not worth doing so unless we were switching to use a central
// logging framework.

// Sums the time the log macros spend writing on the one thread that turned it on,
// so the config reload can report how much of its time is log output.
struct LogWriteStats {
	bool active = false;
	std::chrono::steady_clock::duration total{};
	unsigned writes = 0;
};

// A function-local static instead of an inline variable:
// the BinaryDecompiler target includes this header at C++14.
inline LogWriteStats &GetLogWriteStats()
{
	static thread_local LogWriteStats stats;
	return stats;
}

class LogWriteSlice {
public:
	LogWriteSlice() : counting(GetLogWriteStats().active)
	{
		if (counting)
			start = std::chrono::steady_clock::now();
	}

	~LogWriteSlice()
	{
		if (!counting)
			return;

		LogWriteStats &stats = GetLogWriteStats();

		stats.total += std::chrono::steady_clock::now() - start;
		stats.writes++;
	}

	LogWriteSlice(const LogWriteSlice &) = delete;
	LogWriteSlice &operator=(const LogWriteSlice &) = delete;

private:
	const bool counting;
	std::chrono::steady_clock::time_point start;
};

// The timed writes stay out of line so the log macros expand to a single call:
// they are used at thousands of call sites, and inlining the slice into each grew the DLL.
// They are inline functions only so every target that includes this header links without a .cpp.
#if defined(_MSC_VER)
#define LOG_NOINLINE __declspec(noinline)
#define LOG_PRINTF_FORMAT(fmt_index, first_arg)
#define LOG_FORMAT_STRING _Printf_format_string_
#else
#define LOG_NOINLINE __attribute__((noinline))
#define LOG_PRINTF_FORMAT(fmt_index, first_arg) __attribute__((format(printf, fmt_index, first_arg)))
#define LOG_FORMAT_STRING
#endif

LOG_NOINLINE LOG_PRINTF_FORMAT(2, 0) inline void vLogWriteTimed(FILE *file, const char *fmt, const va_list args)
{
	const LogWriteSlice slice;

	vfprintf(file, fmt, args);
}

LOG_NOINLINE inline void vLogWriteTimedW(FILE *file, const wchar_t *fmt, const va_list args)
{
	const LogWriteSlice slice;

	vfwprintf(file, fmt, args);
}

LOG_NOINLINE LOG_PRINTF_FORMAT(2, 3) inline void LogWriteTimed(FILE *file, LOG_FORMAT_STRING const char *fmt, ...)
{
	va_list args;

	va_start(args, fmt);
	vLogWriteTimed(file, fmt, args);
	va_end(args);
}

LOG_NOINLINE inline void LogWriteTimedW(FILE *file, const wchar_t *fmt, ...)
{
	va_list args;

	va_start(args, fmt);
	vLogWriteTimedW(file, fmt, args);
	va_end(args);
}

#define LogWarning(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) LogWriteTimed(LogFile, fmt, __VA_ARGS__); } while (0)
#define vLogWarning(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) vLogWriteTimed(LogFile, fmt, va_args); } while (0)
#define LogWarningW(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) LogWriteTimedW(LogFile, fmt, __VA_ARGS__); } while (0)
#define vLogWarningW(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) vLogWriteTimedW(LogFile, fmt, va_args); } while (0)

#define LogInfo(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) LogWriteTimed(LogFile, fmt, __VA_ARGS__); } while (0)
#define vLogInfo(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) vLogWriteTimed(LogFile, fmt, va_args); } while (0)
#define LogInfoW(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) LogWriteTimedW(LogFile, fmt, __VA_ARGS__); } while (0)
#define vLogInfoW(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) vLogWriteTimedW(LogFile, fmt, va_args); } while (0)

#define LogDebug(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) LogWriteTimed(LogFile, fmt, __VA_ARGS__); } while (0)
#define vLogDebug(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) vLogWriteTimed(LogFile, fmt, va_args); } while (0)
#define LogDebugW(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) LogWriteTimedW(LogFile, fmt, __VA_ARGS__); } while (0)
#define vLogDebugW(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) vLogWriteTimedW(LogFile, fmt, va_args); } while (0)

// Aliases for the above functions that we use to denote that omitting the
// newline was done intentionally. For now this is just for our reference, but
// later we might actually make the default function insert a newline:
#define LogInfoNoNL LogInfo
#define LogInfoWNoNL LogInfoW
#define LogDebugNoNL LogDebug
#define LogDebugWNoNL LogDebugW

// Overlay notification levels, declared here rather than in Overlay.h:
// templates in util.h refer to them, and with two-phase lookup
// (/permissive-) non-dependent names must be declared before the template.
enum LogLevel {
	LOG_DIRE,
	LOG_WARNING,
	LOG_WARNING_MONOSPACE,
	LOG_NOTICE,
	LOG_INFO,

	NUM_LOG_LEVELS
};

// Implemented in Graphics/DirectX11/Diagnostics/Overlay.cpp
void LogOverlayW(LogLevel level, const wchar_t *fmt, ...);
void LogOverlay(LogLevel level, const char *fmt, ...);

static string LogTime()
{
	string timeStr;
	char cTime[32];
	tm timestruct;

	const time_t ltime = time(0);
	localtime_s(&timestruct, &ltime);
	asctime_s(cTime, sizeof(cTime), &timestruct);

	timeStr = cTime;
	return timeStr;
}

