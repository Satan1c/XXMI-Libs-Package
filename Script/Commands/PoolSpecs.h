#pragma once

#include <memory>

#include "../../Core/Expressions/Expression.h"
#include "ResourceCopySpec.h"

namespace xxmi {

// Pool = ref PoolOther, or Pool = null in one of its forms.
struct PoolCopySpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

// $Pool[0] = expression, or every variable of the pool for $Pool[*].
struct PoolVariableSpec {
	ParsedResourceTarget dst;
	std::unique_ptr<Expression> expression;
};

// ps-t0 = $Pool: the whole variable pool as one shader buffer.
struct PoolBindingSpec {
	ParsedResourceTarget dst;
	BackendObject *pool = nullptr;
};

}
