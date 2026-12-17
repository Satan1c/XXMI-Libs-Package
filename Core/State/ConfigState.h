#pragma once

#include <cstdint>
#include <string>
#include "PathCapacity.h"

struct ConfigState
{
	std::string gDefaultLocale;
	bool bIntendedTargetExe = false;
	bool gReloadConfigPending = false;
	bool gConfigInitialized = false;
	bool gWipeUserConfig = false;
	bool gShowWarnings = true;
	bool clear_unknown_settings = true;
	uint32_t current_unknown_settings_hash = 0;
	uint32_t last_unknown_settings_hash = 0;
	float gSettingsSaveTime = 0;
	const std::wstring gDefaultNamespace = L"d3dx.ini";
	std::wstring user_config;
	bool user_config_dirty = false;

	int SCREEN_WIDTH = -1;
	int SCREEN_HEIGHT = -1;
	int SCREEN_REFRESH = -1;
	int SCREEN_FULLSCREEN = 0;
	int FILTER_REFRESH[11]{};
	bool SCREEN_ALLOW_COMMANDS = false;
	bool implicit_post_checktextureoverride_used = false;
	bool config_reloadable = false;
	int iniParamsReserved = 0;
	int IniParamsReg = 0;
	int gDllInitializationDelay = 0;
	int gSettingsAutoSaveInterval = 0;
	int gConfigInitializationDelay = 0;
	bool gSkipEarlyIncludesLoad = true;
	int gFallbackScreenWidth = 0;
	int gFallbackScreenHeight = 0;
};
