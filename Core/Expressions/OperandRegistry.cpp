#include "OperandRegistry.h"

#include <algorithm>

namespace xxmi {

static std::wstring lowercase(const std::wstring &name)
{
	std::wstring lower = name;

	for (wchar_t &c : lower)
		c = ascii_tolower(c);

	return lower;
}

bool OperandRegistry::has_keyword(const std::wstring &name) const
{
	return std::any_of(keywords.begin(), keywords.end(), [&](const Keyword &keyword) { return keyword.name == name; });
}

void OperandRegistry::add_resolver(OperandStage stage, OperandResolver resolver)
{
	resolvers[static_cast<size_t>(stage)].push_back(resolver);
}

void OperandRegistry::add_keyword(const wchar_t *name, OperandFactory factory, uint32_t kind, uint32_t order)
{
	Keyword keyword{lowercase(name), factory, kind, order};

	if (has_keyword(keyword.name)) {
		duplicates.push_back(keyword.name);
		return;
	}

	auto after = std::upper_bound(keywords.begin(), keywords.end(), order,
		[](uint32_t order, const Keyword &other) { return order < other.order; });
	keywords.insert(after, std::move(keyword));
}

std::shared_ptr<OperandNode> OperandRegistry::resolve(OperandStage stage, const std::wstring &token, const OperandContext &context) const
{
	for (OperandResolver resolver : resolvers[static_cast<size_t>(stage)]) {
		if (auto node = resolver(token, context))
			return node;
	}

	if (stage != OperandStage::Keyword)
		return nullptr;

	// Whole-token match, as the base lookup does:
	// a token that is a prefix of a keyword (`resource` of `resource_filter`) must fall through to the targets.
	const std::wstring lower = lowercase(token);
	for (const Keyword &keyword : keywords) {
		if (keyword.name == lower)
			return keyword.factory(keyword.kind);
	}

	return nullptr;
}

}
