#include "../../../Platform/Windows/Os/lock.h"

#include "D3D11Operands.h"

#include <atomic>
#include <cassert>
#include <mutex>

#pragma region CommandListExpressions

// Explicit rather than self-registering, so a missing call shows up as an error instead of an empty parse.
static xxmi::OperandRegistry expression_operands;
static std::once_flag expression_operands_once;

// Set only after the fill: a throw part-way through leaves the registry unobservable.
static std::atomic<bool> expression_operands_registered;

static void report_duplicate_keywords(const xxmi::OperandRegistry &registry)
{
	for (const std::wstring &name : registry.duplicate_keywords()) {
		LogOverlayW(LOG_DIRE, L"BUG: Operand keyword registered twice: %ls\n", name.c_str());
		assert(false);
	}
}

static void fill_expression_operands()
{
	xxmi::OperandRegistry filled;

	xxmi::RegisterCoreOperands(filled);
	RegisterD3D11Operands(filled);
	report_duplicate_keywords(filled);

	expression_operands = std::move(filled);
	expression_operands_registered.store(true, std::memory_order_release);
}

void RegisterExpressionOperands()
{
	std::call_once(expression_operands_once, fill_expression_operands);
}

const xxmi::OperandRegistry *GetExpressionOperands(const char *caller)
{
	if (!expression_operands_registered.load(std::memory_order_acquire)) {
		LogOverlay(LOG_DIRE, "ERROR: %s: expression operands not registered before parsing\n", caller);
		assert(expression_operands_registered.load(std::memory_order_acquire));
		return nullptr;
	}

	return &expression_operands;
}

#pragma endregion CommandListExpressions
