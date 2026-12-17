#pragma once

namespace xxmi {

class ExecutionContext;

class Expression {
public:
	virtual ~Expression() = default;
	virtual float evaluate(ExecutionContext &context) = 0;
};

}
