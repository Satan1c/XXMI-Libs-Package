#pragma once

#include "../../../Core/Runtime/ScriptProgram.h"

#include <string>

namespace xxmi::d3d11 {
class D3D11Device;
class D3D11Context;
}

// Remembers which ini file each top-level command of a global list (Present, Constants, ...) came from,
// so BuildPartitionedListGates can gate each ini file's part of the merged list on its own.
// Construct before parsing a line, call Record() after it was parsed.
class CommandNamespaceRecorder {
public:
	CommandNamespaceRecorder(const wchar_t *list_id, xxmi::ScriptProgram *pre, xxmi::ScriptProgram *post);
	void Record(const std::wstring &ini_namespace);

private:
	xxmi::ScriptProgram *pre;
	xxmi::ScriptProgram *post;
	size_t pre_count = 0;
	size_t post_count = 0;
	bool active;
};

// Gates each ini file's part of the global lists, then forgets which file each command came from.
void BuildPartitionedListGates();

// [Constants] runs once, so a part of it that was held back must be retried until it has run.
void RetryPendingConstants(xxmi::d3d11::D3D11Device *device, xxmi::d3d11::D3D11Context *context);
