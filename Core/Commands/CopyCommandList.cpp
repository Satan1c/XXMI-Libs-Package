// Core/Commands/CopyCommandList.cpp:
#include "CopyCommandList.h"
#include "RunCommands.h"

#include <cassert>

namespace xxmi {

void CopyCommandListCommand::run(ExecutionContext &context)
{
	// Operation enters "failed" state when recursively resolved SRC root is DST.
	// It allows to bail on cyclic reference to avoid runtime overhead from warnings spam.
	if (failed_root) {
		if (src && failed_root != src->command_list.ResolveCommandList())
			failed_root = nullptr;  // Recover from "failed" state if SRC root changed.
		else
			return;
	}

	// The original logged "%S\n" (CommandList.cpp:1891); ScriptLog carries
	// the whole line, so the newline belongs to the string:
	context.ScriptLog((ini_line + L"\n").c_str());

	if (!dst->command_list.SetSourceCommandList(src ? &src->command_list : nullptr)) {
		if (!src) {
			assert(false); // Should never happen.
			return;
		}
		if (warn)
			warn((L"Ignoring cyclic command list reference `" + dst->command_list.ini_section
				+ L"` <=> `" + src->command_list.ini_section + L"`\n").c_str());
		// Cyclic reference encountered. Enter "failed" state.
		failed_root = src->command_list.ResolveCommandList();
		return;
	}

	if (!dst->post_command_list.SetSourceCommandList(src ? &src->post_command_list : nullptr)) {
		if (!src) {
			assert(false); // Should never happen.
			return;
		}
		if (warn)
			warn((L"Ignoring cyclic command list reference `" + dst->post_command_list.ini_section
				+ L"` <=> `" + src->post_command_list.ini_section + L"`\n").c_str());
		// Cyclic reference encountered. Enter "failed" state.
		failed_root = src->command_list.ResolveCommandList();  // Both pre and post are synced.
		return;
	}
}

}
