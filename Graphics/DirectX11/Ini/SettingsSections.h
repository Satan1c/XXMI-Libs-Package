#pragma once

#include "Core/Logging/log.h"

void LoadLoggingGlobals();
void LoadSystemInitGlobals();
void LoadSystemGlobals();
void LoadDeviceGlobals();
void LoadRenderingGlobals();
void LoadExportGlobals();
void LoadIniParamGlobals();
void LoadDecompilerGlobals();
void apply_cache_resource_data();
bool ReadEarlyIniBool(const wchar_t *section, const wchar_t *key, bool def, const wchar_t *iniFile);
void ApplyLogVerbosity(LogVerbosity level, const wchar_t *logFilename, bool unbuffered);
void ApplyIncludedLogLevel(const wchar_t *logFilename);
