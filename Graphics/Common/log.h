#pragma once

using namespace std;

#include <string>
#include <ctime>
#include <chrono>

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

#define LogWarning(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) { LogWriteSlice logWrite_; fprintf(LogFile, fmt, __VA_ARGS__); } } while (0)
#define vLogWarning(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) { LogWriteSlice logWrite_; vfprintf(LogFile, fmt, va_args); } } while (0)
#define LogWarningW(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) { LogWriteSlice logWrite_; fwprintf(LogFile, fmt, __VA_ARGS__); } } while (0)
#define vLogWarningW(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::WARNING) { LogWriteSlice logWrite_; vfwprintf(LogFile, fmt, va_args); } } while (0)

#define LogInfo(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) { LogWriteSlice logWrite_; fprintf(LogFile, fmt, __VA_ARGS__); } } while (0)
#define vLogInfo(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) { LogWriteSlice logWrite_; vfprintf(LogFile, fmt, va_args); } } while (0)
#define LogInfoW(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) { LogWriteSlice logWrite_; fwprintf(LogFile, fmt, __VA_ARGS__); } } while (0)
#define vLogInfoW(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::INFO) { LogWriteSlice logWrite_; vfwprintf(LogFile, fmt, va_args); } } while (0)

#define LogDebug(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) { LogWriteSlice logWrite_; fprintf(LogFile, fmt, __VA_ARGS__); } } while (0)
#define vLogDebug(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) { LogWriteSlice logWrite_; vfprintf(LogFile, fmt, va_args); } } while (0)
#define LogDebugW(fmt, ...) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) { LogWriteSlice logWrite_; fwprintf(LogFile, fmt, __VA_ARGS__); } } while (0)
#define vLogDebugW(fmt, va_args) \
	do { if (gLogVerbosity >= LogVerbosity::DEBUG) { LogWriteSlice logWrite_; vfwprintf(LogFile, fmt, va_args); } } while (0)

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

	time_t ltime = time(0);
	localtime_s(&timestruct, &ltime);
	asctime_s(cTime, sizeof(cTime), &timestruct);

	timeStr = cTime;
	return timeStr;
}

