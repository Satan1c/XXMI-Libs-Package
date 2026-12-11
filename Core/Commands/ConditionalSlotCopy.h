#pragma once

// Portable conditional slot copy dispatch moved from
// Graphics/DirectX11/Commands/CommandList.cpp (ConditionalSlotCopyOperation:9300).
// The ResourceCopyOperation payload (J-2) stays backend; branch conditions and
// the per-branch run are injected.

#include "../../Script/Commands/ScriptCommand.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Expressions/Expression.h"

#include <functional>
#include <string>
#include <vector>

namespace xxmi {

struct ConditionalSlotBranchPortable {
	Expression *condition;                  // NULL = always-taken (else)
	std::function<void(ExecutionContext&)> run_branch;
};

class ConditionalSlotCopyOperation : public ScriptCommand {
public:
	std::vector<ConditionalSlotBranchPortable> branches;

	void run(ExecutionContext &context) override
	{
		const ConditionalSlotBranchPortable *branch = MatchingBranch(context);
		if (!branch) {
			if (context.ScriptLogEnabled())
				context.ScriptLog((ini_line + L": no branch taken, keeping the current binding\n").c_str());
			return;
		}

		branch->run_branch(context);
	}

private:
	ConditionalSlotBranchPortable* MatchingBranch(ExecutionContext &context)
	{
		for (auto &branch : branches) {
			if (!branch.condition || branch.condition->evaluate(context))
				return &branch;
		}
		return nullptr;
	}
};

}