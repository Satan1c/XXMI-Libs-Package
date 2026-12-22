#include "Injector/InjectionCheck.h"

#include <stdio.h>
#include <tlhelp32.h>

#include <set>

// The shared scan is used by two executables with independent process lifetimes,
// so the per-run PID sets are function-local statics.

static bool log_target_process_once(const DWORD process_id)
{
	static std::set<DWORD> logged_pids;

	return logged_pids.insert(process_id).second;
}

static bool verify_injection(PROCESSENTRY32 *pe, const wchar_t *module,
		const InjectionCheckPolicy &policy)
{
	HANDLE snapshot;
	MODULEENTRY32 me;
	const wchar_t *basename = wcsrchr(module, '\\');
	bool rc = false;
	static std::set<DWORD> pids;
	wchar_t exe_path[MAX_PATH], mod_path[MAX_PATH];

	if (basename)
		basename++;
	else
		basename = module;

	do {
		snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pe->th32ProcessID);
	} while (snapshot == INVALID_HANDLE_VALUE && GetLastError() == ERROR_BAD_LENGTH);
	if (snapshot == INVALID_HANDLE_VALUE) {
		printf("%S (%lu): %ls %lu\n",
				pe->szExeFile, pe->th32ProcessID, policy.module_snapshot_error, GetLastError());
		return false;
	}

	me.dwSize = sizeof(MODULEENTRY32);
	if (!Module32First(snapshot, &me)) {
		printf("%S (%lu): %ls %lu\n",
				pe->szExeFile, pe->th32ProcessID, policy.module_list_error, GetLastError());
		goto out_close;
	}

	// First module is the executable, and this is how we get the full path:
	if (log_target_process_once(pe->th32ProcessID))
		printf("Target process found (%lu): %S\n", pe->th32ProcessID, me.szExePath);
	wcscpy_s(exe_path, MAX_PATH, me.szExePath);

	rc = false;
	while (Module32Next(snapshot, &me)) {
		if (_wcsicmp(me.szModule, basename))
			continue;

		if (!_wcsicmp(me.szExePath, module)) {
			if (!pids.count(pe->th32ProcessID)) {
				printf("%lu: 3DMigoto loaded :)\n", pe->th32ProcessID);
				pids.insert(pe->th32ProcessID);
			}
			rc = true;
		} else {
			wcscpy_s(mod_path, MAX_PATH, me.szExePath);
			wcsrchr(exe_path, L'\\')[1] = '\0';
			wcsrchr(mod_path, L'\\')[1] = '\0';
			if (!_wcsicmp(exe_path, mod_path)) {
				printf("\n\n\n"
				       "WARNING: Found a second copy of 3DMigoto loaded from the game directory:\n"
				       "%S\n"
				       "This may crash - please remove the copy in the game directory and try again\n\n\n",
				       me.szExePath);
				if (policy.on_duplicate_copy)
					policy.on_duplicate_copy(me.szExePath);
			}
		}
	}

out_close:
	CloseHandle(snapshot);
	return rc;
}

bool check_for_running_target(const LPCWSTR target, const LPCWSTR module, const InjectionCheckPolicy &policy)
{
	// https://docs.microsoft.com/en-us/windows/desktop/ToolHelp/taking-a-snapshot-and-viewing-processes
	HANDLE snapshot;
	PROCESSENTRY32 pe;
	bool rc = false;
	const wchar_t *basename = wcsrchr(target, '\\');

	if (basename)
		basename++;
	else
		basename = target;

	snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) {
		printf("%ls %lu\n", policy.process_snapshot_error, GetLastError());
		return false;
	}

	pe.dwSize = sizeof(PROCESSENTRY32);
	if (!Process32First(snapshot, &pe)) {
		printf("%ls %lu\n", policy.process_list_error, GetLastError());
		goto out_close;
	}

	do {
		if (_wcsicmp(pe.szExeFile, basename))
			continue;

		rc = verify_injection(&pe, module, policy) || rc;
	} while (Process32Next(snapshot, &pe));

out_close:
	CloseHandle(snapshot);
	return rc;
}