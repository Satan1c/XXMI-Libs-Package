#pragma once

#include <windows.h>

// Injector.cpp defines this as dllexport before it includes the header.
#ifndef DLL_EXPORT
#define DLL_EXPORT extern "C" __declspec(dllimport)
#endif

// All of these return EXIT_SUCCESS or an error code; the codes are listed above the definitions in Injector.cpp.

DLL_EXPORT int HookLibrary(LPCWSTR module_path, HHOOK *hook, HANDLE *mutex);

DLL_EXPORT int WaitForInjection(LPCWSTR module_path, LPCWSTR target_process, int timeout = 10);

DLL_EXPORT int UnhookLibrary(const HHOOK *hook, const HANDLE* mutex);

DLL_EXPORT int StartProcess(LPCWSTR exe_path, LPCWSTR work_dir, LPCWSTR start_args);

DLL_EXPORT int Inject(DWORD pid, LPCWSTR module_path, int timeout = 15);
