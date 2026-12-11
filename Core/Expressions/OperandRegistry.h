#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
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
	Count,
};

// Returns null when the token is not an operand of this resolver's kind.
using OperandResolver = std::shared_ptr<OperandNode> (*)(const std::wstring &token, const OperandContext &context);

// Builds the operand of a keyword from the kind and param of its table row.
using OperandFactory = std::shared_ptr<OperandNode> (*)(uint32_t kind, uint32_t param);

// A row of a keyword table: constexpr data, one table per operand category.
// order is the keyword's position in the original single table:
// it picks the winner when a token is a prefix of several keywords.
template <typename Kind>
struct KeywordRow {
	const wchar_t *name;
	Kind kind;
	uint32_t order;
	uint32_t param = 0;
};

// Maps operand names to the nodes that read them.
// Filled by explicit registration before any expression is parsed;
// only the parser consults it, never evaluation.
class OperandRegistry {
public:
	void add_resolver(OperandStage stage, OperandResolver resolver);

	// Matched case-insensitively in the Keyword stage:
	// a token that is a prefix of a keyword resolves to the lowest order among them.
	void add_keyword(const wchar_t *name, OperandFactory factory, uint32_t kind, uint32_t order, uint32_t param = 0);

	template <typename Kind, size_t Count>
	void add_keywords(const KeywordRow<Kind> (&rows)[Count], OperandFactory factory)
	{
		for (const KeywordRow<Kind> &row : rows)
			add_keyword(row.name, factory, static_cast<uint32_t>(row.kind), row.order, row.param);
	}

	std::shared_ptr<OperandNode> resolve(OperandStage stage, const std::wstring &token, const OperandContext &context) const;

	bool empty() const;

private:
	static constexpr size_t stage_count = static_cast<size_t>(OperandStage::Count);

	struct Keyword {
		std::wstring name;
		OperandFactory factory;
		uint32_t kind;
		uint32_t order;
		uint32_t param;
	};

	std::vector<OperandResolver> resolvers[stage_count];
	// Sorted by order, then by registration.
	std::vector<Keyword> keywords;
};

// Registers the operands that read only Core state:
// variables, time, resolution, hunting, frame analysis and the constants.
void RegisterCoreOperands(OperandRegistry &registry);

}
