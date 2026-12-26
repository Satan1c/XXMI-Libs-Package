#include "InjectorLib/Injector.h"
#include "Injector/InjectionCheck.h"

#include <windows.h>
#include <stdio.h>

#define DLL_EXPORT extern "C" __declspec(dllexport)


HMODULE *module = new HMODULE;


// The shared scan lives in InjectionCheck.cpp;
// this policy keeps the library's diagnostics and continues after a duplicate 3DMigoto copy.
static void on_duplicate_copy_library(const wchar_t *module_path)
{
	(void)module_path;
}

static bool check_for_running_target(LPCWSTR target, LPCWSTR module)
{
	const InjectionCheckPolicy policy = {
		L"Check Failed: Invalid Handle:",
		L"Check Failed: No Processes:",
		L"Verification Failed: Invalid Handle:",
		L"Verification Failed: No Modules:",
		on_duplicate_copy_library
	};

	return check_for_running_target(target, module, policy);
}


// ----------------------------------------------------------------------------
// Setups global Windows Hook for target library
// Note:Make sure to remove hook with UnhookLibrary afterfards!
//
// Error codes:
// 100 - Another instance of 3DMigotoLoader is running
// 200 - Failed to load provided library
// 300 - Library is missing expected entry point
// 400 - Failed to setup windows hook

DLL_EXPORT int HookLibrary(LPCWSTR module_path, HHOOK *hook, HANDLE *mutex)
{
	FARPROC fn;
	*mutex = CreateMutexA(0, FALSE, "Local\\3DMigotoLoader");
	if (GetLastError() == ERROR_ALREADY_EXISTS) {
		return 100;
	}

	//module = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_SYSTEM32);

	*module = LoadLibraryExW(module_path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!*module) {
		return 200;
	}

	// Check if dll has CBTProc callback
	fn = GetProcAddress(*module, "CBTProc");
	if (!fn) {
		return 300;
	}

	// Setup hook for loaded dll
	*hook = SetWindowsHookEx(WH_CBT, reinterpret_cast<HOOKPROC>(fn), *module, 0);
	if (!*hook) {
		return 400;
	}

	return EXIT_SUCCESS;
}


// ----------------------------------------------------------------------------
// Waits for given process to spawn (or untill timeout) and checks if module with given path was injected into it
DLL_EXPORT int WaitForInjection(LPCWSTR module_path, LPCWSTR target_process, int timeout = 10)
{
	for (int seconds = 0; seconds < +timeout; seconds++) {
		if (check_for_running_target(target_process, module_path))
			return EXIT_SUCCESS;
		Sleep(1000);
	}
	return EXIT_FAILURE;
}


// ----------------------------------------------------------------------------
// Removes installed hook for given handle and removes the Local\\3DMigotoLoader mutex
DLL_EXPORT int UnhookLibrary(const HHOOK *hook, const HANDLE* mutex)
{
	CloseHandle(*mutex);
	if (UnhookWindowsHookEx(*hook)) {
		if (FreeLibrary(*module)) {
			return EXIT_SUCCESS;
		}
	}
	return EXIT_FAILURE;
}


// ----------------------------------------------------------------------------
// Launches target exe file with provided args and working directory
DLL_EXPORT int StartProcess(LPCWSTR exe_path, LPCWSTR work_dir, LPCWSTR start_args)
{
	HINSTANCE result = ShellExecute(nullptr, nullptr, exe_path, start_args, work_dir, SW_SHOWNORMAL);

	// ShellExecute returns 0 when it is out of memory or resources, which the caller would read as success.
	if (!result) {
		return ERROR_NOT_ENOUGH_MEMORY;
	}

	if (reinterpret_cast<INT_PTR>(result) <= 32) {
		return reinterpret_cast<INT_PTR>(result);
	}
	return EXIT_SUCCESS;
}


// ----------------------------------------------------------------------------
// Injects a dll into a process using WriteProcessMemory
//
// Error codes:
//100 - Process not found / cannot open
//110 - Invalid DLL path
//120 - Failed to resolve kernel32.dll
//130 - Failed to resolve LoadLibraryW
//200 - Failed to allocate remote memory
//300 - Failed to write DLL path
//400 - Failed to create remote thread
//500 - Injection thread timed out
//510 - Injection thread wait failed
//600 - DLL injection failed (LoadLibraryW returned NULL)
//700 - Unknown error
DLL_EXPORT int Inject(DWORD pid, LPCWSTR module_path, int timeout = 15)
{
	HANDLE process, thread = nullptr;
	LPVOID memory = nullptr;
	DWORD thread_exit_code = 0;
	int exit_code = EXIT_SUCCESS;

	// Open process with minimal rights
	process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);

	if (!process)
		return 100;

	// Validate DLL path
	if (!module_path || GetFileAttributesW(module_path) == INVALID_FILE_ATTRIBUTES) {
		CloseHandle(process);
		return 110;
	}

	// Resolve LoadLibraryW
	HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
	if (!kernel32) {
		CloseHandle(process);
		return 120;
	}

	FARPROC load_library = GetProcAddress(kernel32, "LoadLibraryW");
	if (!load_library) {
		CloseHandle(process);
		return 130;
	}

	// Length of module path in bytes
	// Path is a wide string so the length must be multiplied by the size of a wide character
	const size_t module_path_length = (wcslen(module_path) + 1) * sizeof(wchar_t);

	// Allocate memory to hold the module path
	memory = VirtualAllocEx(process, nullptr, module_path_length, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

	if (!memory) {
		CloseHandle(process);
		return 200;
	}

	// Write module path to allocated memory
	if (!WriteProcessMemory(process, memory, module_path, module_path_length, nullptr)) {
		VirtualFreeEx(process, memory, 0, MEM_RELEASE);
		CloseHandle(process);
		return 300;
	}

	// Create a thread in the process to load the module from path in memory
	thread = CreateRemoteThreadEx(process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(load_library), memory, 0, nullptr, nullptr);

	if (!thread) {
		VirtualFreeEx(process, memory, 0, MEM_RELEASE);
		CloseHandle(process);
		return 400;
	}

	// Wait for completion
	const DWORD wait_code = WaitForSingleObject(thread, timeout * 1000);

	// The remote thread may still be reading the path after a timeout or a failed wait,
	// so the allocation is left in the target: freeing it could crash the game.
	if (wait_code == WAIT_TIMEOUT) {
		CloseHandle(thread);
		CloseHandle(process);
		return 500;
	}

	if (wait_code == WAIT_FAILED) {
		CloseHandle(thread);
		CloseHandle(process);
		return 510;
	}

	// Check LoadLibraryW result
	if (!GetExitCodeThread(thread, &thread_exit_code)) {
		exit_code = 700; // Unknown error
	} else if (thread_exit_code == 0) {
		exit_code = 600; // LoadLibrary failed
	}

	// Cleanup
	CloseHandle(thread);
	VirtualFreeEx(process, memory, 0, MEM_RELEASE);
	CloseHandle(process);

	return exit_code;
}


DLL_EXPORT BOOL APIENTRY DllMain(
	_In_  HINSTANCE hinstDLL,
	_In_  DWORD fdwReason,
	_In_  LPVOID lpvReserved)
{
	switch (fdwReason)
	{
		case DLL_PROCESS_ATTACH:
			return true;

		case DLL_PROCESS_DETACH:
			break;

		case DLL_THREAD_ATTACH:
			break;

		case DLL_THREAD_DETACH:
			break;
	}
	return true;
}
