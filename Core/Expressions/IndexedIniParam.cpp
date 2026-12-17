#include "IndexedIniParam.h"

#include "../Runtime/ExecutionContext.h"
#include "../Runtime/RuntimeBackend.h"
#include "../State/CoreState.h"

#include <algorithm>

namespace xxmi {

namespace {

constexpr int FLOATS_PER_ROW = 4;

}

int CheckedIniParamIndex(const float value, const int limit)
{
	return value >= 0 && value < static_cast<float>(limit) ? static_cast<int>(value) : -1;
}

int IndexedIniParamBound::Resolve(const int limit, ExecutionContext *context) const
{
	if (node)
		return CheckedIniParamIndex(node->evaluate(context), limit);

	return literal < limit ? literal : -1;
}

int IndexedIniParam::Row(const int index) const
{
	return component != core::IniParamComponent::Type::INVALID ? index : index / FLOATS_PER_ROW;
}

int IndexedIniParam::Limit(const int rows) const
{
	return component != core::IniParamComponent::Type::INVALID ? rows : rows * FLOATS_PER_ROW;
}

void IndexedIniParam::Reserve() const
{
	int highest = last ? std::max(first.literal, last->literal) : first.literal;

	if (highest >= 0)
		core_state().config.iniParamsReserved = std::max(core_state().config.iniParamsReserved, Row(highest) + 1);
}

bool IndexedIniParam::Resolve(ExecutionContext *context, int *start, int *end)
{
	const size_t rows = std::min<size_t>(IniParamRows(), MAX_INI_PARAM_ROWS);
	const int limit = Limit(static_cast<int>(rows));
	const unsigned invalid_reads = context ? context->invalid_ini_param_reads : 0;

	*start = first.Resolve(limit, context);
	*end = last ? last->Resolve(limit, context) : *start;

	if (context && invalid_reads != context->invalid_ini_param_reads)
		return false;

	if (*start >= 0 && *end >= *start)
		return true;

	if (!warned) {
		warned = true;
		LogOverlayWarning(L"IniParam target " + name + L" is out of range or reversed (" +
				std::to_wstring(limit) + L" indices available)\n");
	}
	return false;
}

float &IndexedIniParam::At(const int index) const
{
	size_t slot = static_cast<size_t>(index);

	if (component != core::IniParamComponent::Type::INVALID)
		slot = static_cast<size_t>(index) * FLOATS_PER_ROW + core::IniParamComponent::IndexOf(component);

	return *IniParamSlot(slot);
}

float IndexedIniParam::Read(ExecutionContext *context)
{
	// Device-only conditions also need to track failed reads inside an index expression.
	if (!context && first.node) {
		ExecutionContext condition_context;
		return Read(&condition_context);
	}

	int index, end;

	if (Resolve(context, &index, &end))
		return At(index);

	if (context)
		++context->invalid_ini_param_reads;

	return 0;
}

}
