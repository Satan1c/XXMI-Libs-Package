#pragma once

#include <string>

// Core/BindHazardBarrier.h

// Bind-hazard barrier detection moved from Graphics/DirectX11/Commands/BindHazards.cpp
// (IsBindHazardBarrier:148). Pure string logic: no COM, no globals.
// The backend keeps the BindHazardTracker
// (it needs ResourceCopyOperation from CommandList.h).


namespace xxmi {

// Lines after which the slots may hold something else,
// or which only some draws run: flow-control statements, else/endif,
// and the command-list runners (run,
// checktextureoverride) whose binds are not followed.
bool IsBindHazardBarrier(const wchar_t *key, const std::wstring &line);

}
