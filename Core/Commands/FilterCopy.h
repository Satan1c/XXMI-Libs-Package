#pragma once

// Portable filter copy dispatch moved from
// Graphics/DirectX11/Commands/CommandList.cpp (ResourceFilterCopyOperation:3676).
// The ResourceFilter payload stays backend; the dispatch shape is injected.

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"

#include "ContextAction.h"

#include <string>

namespace xxmi {

class ResourceFilterCopyOperation : public ScriptCommand {
public:
	enum class SourceKind { FILTER, EMPTY };
	SourceKind src_kind;

	// Injected filter actions:
	ContextAction enter_command;        // EnterD3D11Command(context, false): flush the pending binds
	ContextAction copy_filter_fields;   // dst.filter->CopyMetadataFrom(*src.filter)
	ContextAction copy_filter_by_ref;   // dst.filter->SetSource(src.filter) + failed_root handling
	ContextAction reset_filter;         // dst.filter->SetSource(nullptr)

	ResourceFilterCopyOperation() :
		src_kind(SourceKind::EMPTY)
	{}

	void run(ExecutionContext &context) override
	{
		if (enter_command)
			enter_command(context);

		// The original logged "%S\n" (CommandList.cpp:3714):
		context.ScriptLogLine(ini_line);

		switch (src_kind)
		{
		case SourceKind::FILTER:
			if (copy_filter_fields)
				copy_filter_fields(context);
			return;

		case SourceKind::EMPTY:
			if (reset_filter)
				reset_filter(context);
			return;
		}
	}
};

}