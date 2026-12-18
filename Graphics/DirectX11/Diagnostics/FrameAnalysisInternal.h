#pragma once

// Shared by the FrameAnalysis*.cpp files that make up frame analysis.

#include "FrameAnalysis.h"

#define FALogInfo(fmt, ...) { \
	FrameAnalysisLogW("3DMigoto " fmt, __VA_ARGS__); \
} while (0)

#define FALogErr(fmt, ...) { \
	LogInfoW("Frame Analysis: " fmt, __VA_ARGS__); \
	FrameAnalysisLogW("3DMigoto " fmt, __VA_ARGS__); \
} while (0)
