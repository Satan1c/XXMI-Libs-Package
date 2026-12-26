// Injector.cpp : Defines the entry point for the console application.
//

#include "stdafx.h"
#include "Injector/Injector.h"
#include "Injector/HookType.h"
#include "Injector/InjectionCheck.h"
#include "Injector/IniParserLite.h"

#include <windows.h>
#include <stdio.h>

static void wait_keypress(const char *msg)
{
	puts(msg);
	getchar();
}

static void wait_exit(int code=0, const char *msg="\nPress enter to close...\n")
{
	wait_keypress(msg);
	exit(code);
}

static void exit_usage(const char *msg)
{
	//                                                          80 column limit --------> \n
	printf("The Loader is not configured correctly. Please copy the 3DMigoto d3d11.dll\n"
	       "and d3dx.ini into this directory, then edit the d3dx.ini's [Loader] section\n"
	       "to set the target executable and 3DMigoto module name.\n"
	       "\n"
	       "%s", msg);

	wait_exit(EXIT_FAILURE);
}

// Returns the matching description, which points into buf, or nullptr if the module is not 3DMigoto.
static const char* find_3dmigoto_description(const char *buf, const char *module_path)
{
	// https://docs.microsoft.com/en-gb/windows/desktop/api/winver/nf-winver-verqueryvaluea
	struct LANGANDCODEPAGE {
		WORD wLanguage;
		WORD wCodePage;
	} *translate_query;
	char id[50];
	char *file_description = nullptr;
	unsigned int query_size, file_desc_size;
	HRESULT hr;
	unsigned i;

	if (!VerQueryValueA(buf, "\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translate_query), &query_size))
		wait_exit(EXIT_FAILURE, "3DMigoto file information query failed\n");

	// Look for the 3DMigoto file description in all language blocks... We
	// could likely skip the loop since we know which language it should be
	// in, but for some reason we included it in the German section which
	// we might want to change, so this way we won't need to adjust this
	// code if we do:
	for (i = 0; i < (query_size / sizeof(struct LANGANDCODEPAGE)); i++) {
		hr = _snprintf_s(id, 50, 50, "\\StringFileInfo\\%04x%04x\\FileDescription",
				translate_query[i].wLanguage,
				translate_query[i].wCodePage);
		if (FAILED(hr))
			wait_exit(EXIT_FAILURE, "3DMigoto file description query bugged\n");

		if (!VerQueryValueA(buf, id, reinterpret_cast<void**>(&file_description), &file_desc_size))
			wait_exit(EXIT_FAILURE, "3DMigoto file description query failed\n");

		// Only look for the 3Dmigoto prefix. We've had a whitespace
		// error in the description for all this time that we want to
		// ignore, and we later might want to add other 3DMigoto DLLs
		// with injection support.
		// XXMI puts its own name before the prefix.
		printf("%s description: \"%s\"\n", module_path, file_description);
		if (strstr(file_description, "3Dmigoto"))
			return file_description;
	}

	return nullptr;
}

static void check_3dmigoto_version(const char *module_path, const char *ini_section)
{
	VS_FIXEDFILEINFO *query = nullptr;
	const char *description;
	DWORD pointless_handle = 0;
	unsigned int size;
	char *buf;

	size = GetFileVersionInfoSizeA(module_path, &pointless_handle);
	if (!size)
		wait_exit(EXIT_FAILURE, "3DMigoto version size check failed\n");

	buf = new char[size];

	if (!GetFileVersionInfoA(module_path, pointless_handle, size, buf))
		wait_exit(EXIT_FAILURE, "3DMigoto version info check failed\n");

	description = find_3dmigoto_description(buf, module_path);
	if (!description) {
		printf("ERROR: The requested module \"%s\" is not 3DMigoto\n"
		       "Please ensure that [Loader] \"module\" is set correctly and the DLL is in place.", module_path);
		wait_exit(EXIT_FAILURE);
	}

	if (!VerQueryValueA(buf, "\\", reinterpret_cast<void**>(&query), &size))
		wait_exit(EXIT_FAILURE, "3DMigoto version query check failed\n");

	printf("3DMigoto Version %lu.%lu.%lu\n",
			query->dwProductVersionMS >> 16,
			query->dwProductVersionMS & 0xffff,
			query->dwProductVersionLS >> 16);

	// XXMI has its own version numbers (0.0.0 in an unstamped build),
	// so the minimum only applies to the original 3DMigoto, which has no name before "3Dmigoto".
	if (!strncmp(description, "3Dmigoto", 8) && (query->dwProductVersionMS <  0x00010003 ||
	    query->dwProductVersionMS == 0x00010003 && query->dwProductVersionLS < 0x000f0000)) {
		wait_exit(EXIT_FAILURE, "This version of 3DMigoto is too old to be safely loaded - please use 1.3.15 or later\n");
	}

	delete [] buf;
}

// The shared scan lives in InjectionCheck.cpp.
// A duplicate 3DMigoto copy is reported by the scan, so the console loader only terminates.
static void on_duplicate_copy_console(const wchar_t *module_path)
{
	wait_exit(EXIT_FAILURE);
}

static void wait_for_target(const char *target_a, const wchar_t *module_path, bool wait, int delay, bool launched)
{
	wchar_t target_w[MAX_PATH];
	const InjectionCheckPolicy policy = {
		L"Unable to verify if 3DMigoto was successfully loaded:",
		L"Unable to verify if 3DMigoto was successfully loaded:",
		L"Unable to verify if 3DMigoto was successfully loaded:",
		L"Unable to verify if 3DMigoto was successfully loaded:",
		on_duplicate_copy_console
	};

	if (!MultiByteToWideChar(CP_UTF8, 0, target_a, -1, target_w, MAX_PATH))
		return;

	for (int seconds = 0; wait || delay == -1; seconds++) {
		if (check_for_running_target(target_w, module_path, policy) && delay != -1)
			break;
		Sleep(1000);

		if (launched && seconds == 3) {
			printf("\nStill waiting for the game to start...\n"
			       "If the game does not launch automatically, leave this window open and run it manually.\n"
			       "You can also adjust/remove the [Loader] launch= option in the d3dx.ini as desired.\n\n");
		}
	}

	for (int i = delay; i > 0; i--) {
		printf("Shutting down loader in %i...\r", i);
		Sleep(1000);
		check_for_running_target(target_w, module_path, policy);
	}
	printf("\n");
}

static void elevate_privileges()
{
	DWORD size = sizeof(TOKEN_ELEVATION);
	TOKEN_ELEVATION Elevation;
	wchar_t path[MAX_PATH];
	HANDLE token = nullptr;
	int rc;

	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
		return;

	if (!GetTokenInformation(token, TokenElevation, &Elevation, sizeof(Elevation), &size)) {
		CloseHandle(token);
		return;
	}

	CloseHandle(token);

	if (Elevation.TokenIsElevated)
		return;

	if (!GetModuleFileName(nullptr, path, MAX_PATH))
		return;

	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	rc = static_cast<int>(reinterpret_cast<uintptr_t>(ShellExecute(nullptr, L"runas", path, nullptr, nullptr, SW_SHOWNORMAL)));
	if (rc > 32) // Success
		exit(0);
	if (rc == SE_ERR_ACCESSDENIED)
		wait_exit(EXIT_FAILURE, "Unable to run as admin: Access Denied\n");
	printf("Unable to run as admin: %d\n", rc);
	wait_exit(EXIT_FAILURE);
}

wchar_t* deduce_working_directory(const wchar_t *setting, wchar_t dir[MAX_PATH])
{
	DWORD ret;
	wchar_t *file_part = nullptr;

	ret = GetFullPathName(setting, MAX_PATH, dir, &file_part);
	if (!ret || ret >= MAX_PATH)
		return nullptr;

	ret = GetFileAttributes(dir);
	if (ret == INVALID_FILE_ATTRIBUTES)
		return nullptr;

	if (!(ret & FILE_ATTRIBUTE_DIRECTORY) && file_part)
		*file_part = '\0';

	printf("Using working directory: \"%S\"\n", dir);

	return dir;
}

static int read_hook_type(const char *ini_section)
{
	char setting[MAX_PATH];

	if (!find_ini_setting_lite(ini_section, "hook_proc", setting, MAX_PATH))
		return WH_CBT;

	const std::optional<int> hook_type = parse_hook_type(setting);
	if (!hook_type) {
		printf("ERROR: [Loader] \"hook_proc\" is set to \"%s\", which is not a known hook type.\n"
		       "Use a WH_* name such as WH_CBT, or a number.\n", setting);
		wait_exit(EXIT_FAILURE);
	}

	return *hook_type;
}

int main()
{
	char *buf, target[MAX_PATH], setting[MAX_PATH], module_path[MAX_PATH];
	wchar_t setting_w[MAX_PATH], working_dir[MAX_PATH];
	const wchar_t *working_dir_p = nullptr;
	DWORD filesize, readsize;
	const char *ini_section;
	wchar_t module_full_path[MAX_PATH];
	int rc = EXIT_FAILURE;
	HANDLE ini_file;
	HMODULE module;
	int hook_proc;
	FARPROC fn;
	HHOOK hook;
	bool launch;

	CreateMutexA(0, FALSE, "Local\\3DMigotoLoader");
	if (GetLastError() == ERROR_ALREADY_EXISTS)
		wait_exit(EXIT_FAILURE, "ERROR: Another instance of the 3DMigoto Loader is already running. Please close it and try again\n");

	printf("\n------------------------------- 3DMigoto Loader ------------------------------\n\n");

	ini_file = CreateFile(L"d3dx.ini", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (ini_file == INVALID_HANDLE_VALUE)
		exit_usage("Unable to open d3dx.ini\n");

	filesize = GetFileSize(ini_file, nullptr);
	buf = new char[filesize + 1];
	if (!buf)
		wait_exit(EXIT_FAILURE, "Unable to allocate d3dx.ini buffer\n");

	if (!ReadFile(ini_file, buf, filesize, &readsize, 0) || filesize != readsize)
		wait_exit(EXIT_FAILURE, "Error reading d3dx.ini\n");

	// IniParserLite scans for a NUL terminator;
	// the file content alone does not guarantee one,
	// so terminate the buffer explicitly.
	// Without this the parser can read past the end of the allocation.
	buf[filesize] = '\0';

	CloseHandle(ini_file);

	ini_section = find_ini_section_lite(buf, "loader");
	if (!ini_section)
		exit_usage("d3dx.ini missing required [Loader] section\n");

	// Check that the target is configured. We don't do anything with this
	// setting from here other than to make sure it is set, because the
	// injection method we are using cannot single out a specific process.
	// Once 3DMigoto has been injected it into a process it will check this
	// value and bail if it is in the wrong one.
	if (!find_ini_setting_lite(ini_section, "target", target, MAX_PATH))
		exit_usage("d3dx.ini [Loader] section missing required \"target\" setting\n");

	if (!find_ini_setting_lite(ini_section, "module", module_path, MAX_PATH))
		exit_usage("d3dx.ini [Loader] section missing required \"module\" setting\n");

	// We've had support for this injection method in 3DMigoto since 1.3.5,
	// however until 1.3.15 it lacked the check in DllMain to bail out of
	// unwanted processes, so that is the first version we consider safe to
	// use for injection and by default we will not allow older DLLs.
	// Disabling this version check can allow the injector to work with
	// third party DLLs that support the same injection method, such as
	// Helix Mod.
	if (find_ini_bool_lite(ini_section, "check_version", true))
		check_3dmigoto_version(module_path, ini_section);

	if (find_ini_bool_lite(ini_section, "require_admin", false))
		elevate_privileges();

	module = LoadLibraryA(module_path);
	if (!module) {
		printf("Unable to load 3DMigoto \"%s\"\n", module_path);
		wait_exit(EXIT_FAILURE);
	}

	GetModuleFileName(module, module_full_path, MAX_PATH);
	printf("Loaded %S\n\n", module_full_path);

	if (find_ini_setting_lite(ini_section, "entry_point", setting, MAX_PATH))
		fn = GetProcAddress(module, setting);
	else
		fn = GetProcAddress(module, "CBTProc");
	if (!fn) {
		wait_exit(EXIT_FAILURE, "Module does not support injection method\n"
			"Make sure this is a recent 3DMigoto d3d11.dll\n");
	}

	hook_proc = read_hook_type(ini_section);
	hook = SetWindowsHookEx(hook_proc, reinterpret_cast<HOOKPROC>(fn), module, 0);
	if (!hook)
		wait_exit(EXIT_FAILURE, "Error installing hook\n");

	rc = EXIT_SUCCESS;

	launch = find_ini_setting_lite(ini_section, "launch", setting, MAX_PATH);
	if (launch) {
		printf("3DMigoto ready, launching \"%s\"...\n", setting);
		CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

		if (!MultiByteToWideChar(CP_UTF8, 0, setting, -1, setting_w, MAX_PATH))
			wait_exit(EXIT_FAILURE, "Invalid launch setting\n");

		working_dir_p = deduce_working_directory(setting_w, working_dir);

		ShellExecute(nullptr, nullptr, setting_w, nullptr, working_dir_p, SW_SHOWNORMAL);
	} else {
		printf("3DMigoto ready - Now run the game.\n");
	}

	wait_for_target(target, module_full_path,
			find_ini_bool_lite(ini_section, "wait_for_target", true),
			find_ini_int_lite(ini_section, "delay", 0), launch);

	UnhookWindowsHookEx(hook);
	delete [] buf;

	return rc;
}

