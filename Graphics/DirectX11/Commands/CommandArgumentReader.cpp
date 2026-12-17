#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandArgumentReader.h"

#pragma region CommandArgumentReader

bool CommandArgumentReader::GetTarget(ResourceCopyTarget* out, bool is_source, PeekMode mode, bool validate, bool allow_range)
{
	xxmi::ParsedResourceTarget parsed = out->PartialParse();

	bool ok = GetParsedTarget(&parsed, is_source, mode, validate, allow_range);

	out->Adopt(std::move(parsed));

	return ok;
}

bool CommandArgumentReader::GetExpression(unique_ptr<CommandListExpression>* out)
{
	std::unique_ptr<xxmi::Expression> expression;

	if (!GetParsedExpression(&expression))
		return false;

	// Only CommandListExpressions come out of the D3D11 environment.
	out->reset(static_cast<CommandListExpression*>(expression.release()));

	return true;
}

#pragma endregion CommandArgumentReader
