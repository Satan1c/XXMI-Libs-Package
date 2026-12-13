#pragma once

// Portable pool copy moved from Graphics/DirectX11/Commands/CommandList.cpp
// (PoolCopyOperation:4799, CopyPoolToPool:4750). Pool operations are injected
// as callbacks because CustomResourcePool is a backend type (F25).

#include "ScriptCommand.h"
#include "../Runtime/ExecutionContext.h"

#include "ContextAction.h"

#include <string>

namespace xxmi {

class PoolCopyOperation : public ScriptCommand {
public:
	// Resolved source kind at parse time:
	enum class SourceKind { POOL, EMPTY };
	SourceKind src_kind;

	// Injected pool actions (backend resolves the ResourceCopyTarget):
	ContextAction enter_command;            // EnterD3D11Command(context, false): flush the pending binds
	ContextAction invalidate_resolved;      // invalidate_resolved_resources(state)
	ContextAction copy_pool_to_pool;        // CopyPoolToPool body (metadata/ref + failed_root)
	ContextAction reset_elements_resource;  // ResetElements(ResetType::Resource)
	ContextAction reset_elements_variable;  // ResetElements(ResetType::Variable)
	ContextAction reset_pool;               // ResetPool(false)

	// Destination evaluation mode for the EMPTY source (POOL_FULL_RANGE_*):
	enum class EmptyDstMode { POOL_FULL_RANGE_RESOURCE, POOL_FULL_RANGE_VARIABLE, RESET_POOL };
	EmptyDstMode empty_dst_mode;

	PoolCopyOperation() :
		src_kind(SourceKind::EMPTY),
		empty_dst_mode(EmptyDstMode::RESET_POOL)
	{}

	void run(ExecutionContext &context) override
	{
		if (enter_command)
			enter_command(context);

		// The original logged "%S\n" (CommandList.cpp:4810):
		context.ScriptLogLine(ini_line);

		// Pools change without going through SetResource():
		if (invalidate_resolved)
			invalidate_resolved(context);

		switch (src_kind)
		{
		case SourceKind::POOL:
			if (copy_pool_to_pool)
				copy_pool_to_pool(context);
			return;

		case SourceKind::EMPTY:
			switch (empty_dst_mode)
			{
			case EmptyDstMode::POOL_FULL_RANGE_RESOURCE:
				if (reset_elements_resource)
					reset_elements_resource(context);
				return;

			case EmptyDstMode::POOL_FULL_RANGE_VARIABLE:
				if (reset_elements_variable)
					reset_elements_variable(context);
				return;

			default:
				if (reset_pool)
					reset_pool(context);
				return;
			}
		}
	}
};

}
