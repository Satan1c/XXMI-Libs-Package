#pragma once

#include <memory>
#include <string>

#include "BackendObject.h"
#include "BackendResource.h"
#include "ParseEnvironment.h"
#include "ResourceTargetSpec.h"
#include "TargetMembers.h"

namespace xxmi {

// Everything the ini says about a command-list target, with the backend objects it names already looked up.
struct ParsedResourceTarget {
	ResourceTargetSpec spec;
	ParsedMemberArgs member_args;

	// A custom resource named directly or indexed statically (PoolFoo[0]):
	BackendResource *custom_resource = nullptr;
	BackendObject *pool = nullptr;
	ScriptVariable *pool_variable = nullptr;
	std::unique_ptr<Expression> pool_dynamic_index;

	std::unique_ptr<Expression> slot_expression;
	// Bounds of a slot or pool range:
	std::unique_ptr<Expression> range_start;
	std::unique_ptr<Expression> range_end;
	BackendObject *slot_filter = nullptr;
};

// allow_range accepts ps-t[$a:$b], PoolFoo[$a:$b] and the bare forms, for commands that iterate the range.
bool ParseResourceTarget(const wchar_t *target, bool is_source, const std::wstring *ini_namespace, VariableScope *scope,
		bool allow_custom, bool allow_range, ParseEnvironment &environment, ParsedResourceTarget *out);

}
