#pragma once

// Portable filter copy dispatch moved from
// Graphics/DirectX11/Commands/CommandList.cpp (ResourceFilterCopyOperation:3676).
// The ResourceFilter payload stays backend; the dispatch shape is injected.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"

#include "ContextAction.h"

#include <string>

namespace xxmi {

class ResourceFilterCopyOperation : public ScriptCommand {
public:
	enum class SourceKind { FILTER, EMPTY };
	SourceKind src_kind;

	// Injected filter actions:
	ContextAction copy_filter_fields;   // dst.filter->CopyMetadataFrom(*src.filter)
	ContextAction copy_filter_by_ref;   // dst.filter->SetSource(src.filter) + failed_root handling
	ContextAction reset_filter;         // dst.filter->SetSource(nullptr)

	ResourceFilterCopyOperation() :
		src_kind(SourceKind::EMPTY)
	{}

	void run(ExecutionContext &context) override
	{
		// The original logged "%S\n" (CommandList.cpp:3714):
		context.ScriptLog((ini_line + L"\n").c_str());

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