#pragma once

#include "../../Script/Runtime/ExecutionContext.h"

#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

namespace xxmi {

// A callback that receives the running context,
// so a command built once at parse time captures no per-run state.
// A callable taking no arguments is accepted too and ignores the context.
class ContextAction {
public:
	ContextAction() = default;
	ContextAction(std::nullptr_t) {}

	template <typename F,
		std::enable_if_t<std::is_invocable_v<F &, ExecutionContext &>, int> = 0>
	ContextAction(F fn) : fn_(std::move(fn)) {}

	template <typename F,
		std::enable_if_t<!std::is_invocable_v<F &, ExecutionContext &> && std::is_invocable_v<F &>, int> = 0>
	ContextAction(F fn) : fn_([fn = std::move(fn)](ExecutionContext &) mutable { fn(); }) {}

	explicit operator bool() const { return static_cast<bool>(fn_); }
	void operator()(ExecutionContext &context) const { fn_(context); }

private:
	std::function<void(ExecutionContext &)> fn_;
};

}
