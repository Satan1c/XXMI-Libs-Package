// Shared injection-verification logic for the console loader and the InjectorLib DLL.
// The two products used to carry byte-identical copies of this mechanism;
// they differ only in diagnostic text and in what happens when a second copy of 3DMigoto is found loaded from the game directory,
// which the InjectionCheckPolicy captures.
//
// C++14-compatible: most consuming configurations build at the v143 default.

#pragma once

#include <windows.h>

// Per-product hooks into the shared scan.
struct InjectionCheckPolicy
{
	// Printed when the process list cannot be taken or walked.
	const wchar_t *process_snapshot_error;
	const wchar_t *process_list_error;

	// Printed after the process name and id,
	// when the module list cannot be taken or walked.
	const wchar_t *module_snapshot_error;
	const wchar_t *module_list_error;

	// Called after the duplicate-copy warning when a second copy of 3DMigoto is loaded from the game directory.
	// The console loader terminates; the library warns and continues.
	void (*on_duplicate_copy)(const wchar_t *module_path);
};

// Scans running processes for the target executable and verifies that the module with the given full path is loaded into it.
// Returns true if any matching process has the module loaded.
bool check_for_running_target(LPCWSTR target, LPCWSTR module, const InjectionCheckPolicy &policy);