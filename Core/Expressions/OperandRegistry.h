#pragma once

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "../Variables/VariableStorage.h"
#include "OperandNode.h"

namespace xxmi {

struct OperandContext {
	const std::wstring *ini_namespace;
	VariableScope *scope;
};

// The kinds of operand token the parser asks for, in the order it asks.
// An earlier stage wins when a token matches in more than one.
enum class OperandStage {
	Variable,
	Slot,
	IniParam,
	Keyword,
	Scissor,
	Target,
	Filter,
	Shader,
};

// Returns null when the token is not an operand of this resolver's kind.
using OperandResolver = std::function<std::shared_ptr<OperandNode>(const std::wstring &token, const OperandContext &context)>;
using OperandFactory = std::function<std::shared_ptr<OperandNode>()>;

// Maps operand names to the nodes that read them.
// Filled by explicit registration before any expression is parsed;
// only the parser consults it, never evaluation.
class OperandRegistry {
public:
	void add_resolver(OperandStage stage, OperandResolver resolver);

	// Matched case-insensitively against a whole token in the Keyword stage.
	void add_keyword(const std::wstring &name, OperandFactory factory);

	std::shared_ptr<OperandNode> resolve(OperandStage stage, const std::wstring &token, const OperandContext &context) const;

	bool empty() const;
	void clear();

private:
	static constexpr size_t stage_count = 8;

	std::vector<OperandResolver> resolvers[stage_count];
	std::unordered_map<std::wstring, OperandFactory> keywords;
};

// Registers the operands that read only Core state:
// variables, time, resolution, hunting, frame analysis and the constants.
void RegisterCoreOperands(OperandRegistry &registry);

}
