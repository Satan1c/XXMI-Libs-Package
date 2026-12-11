#pragma once

// Portable command-list copy moved from Graphics/DirectX11/Commands/CommandList.cpp
// (CopyCommandListCommand:1881). Cycle detection is pure; the cycle warning is
// injected (the DX11 adapter routes it to LogOverlayW).

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Runtime/ScriptProgram.h"

#include <functional>
#include <string>

namespace xxmi {

struct ExplicitCommandListSection; // from RunCommands.h

class CopyCommandListCommand : public ScriptCommand {
public:
	ExplicitCommandListSection *dst;
	ExplicitCommandListSection *src;

	// Set by the backend to surface cycle warnings (LogOverlayW there):
	std::function<void(const wchar_t*)> warn;

	// Enters "failed" state when recursively resolved SRC root is DST,
	// bailing on cyclic reference to avoid runtime overhead from warning spam:
	ScriptProgram *failed_root = nullptr;

	CopyCommandListCommand() :
		dst(nullptr),
		src(nullptr)
	{}

	void run(ExecutionContext &context) override;
};

}
