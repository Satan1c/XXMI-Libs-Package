#include "OperandRegistry.h"

namespace xxmi {

static std::wstring lowercase(const std::wstring &name)
{
	std::wstring lower = name;

	for (wchar_t &c : lower)
		c = ascii_tolower(c);

	return lower;
}

void OperandRegistry::add_resolver(OperandStage stage, OperandResolver resolver)
{
	resolvers[static_cast<size_t>(stage)].push_back(std::move(resolver));
}

void OperandRegistry::add_keyword(const std::wstring &name, OperandFactory factory)
{
	keywords[lowercase(name)] = std::move(factory);
}

std::shared_ptr<OperandNode> OperandRegistry::resolve(OperandStage stage, const std::wstring &token, const OperandContext &context) const
{
	for (const OperandResolver &resolver : resolvers[static_cast<size_t>(stage)]) {
		if (auto node = resolver(token, context))
			return node;
	}

	if (stage != OperandStage::Keyword)
		return nullptr;

	auto keyword = keywords.find(lowercase(token));
	if (keyword == keywords.end())
		return nullptr;

	return keyword->second();
}

bool OperandRegistry::empty() const
{
	if (!keywords.empty())
		return false;

	for (const auto &stage : resolvers) {
		if (!stage.empty())
			return false;
	}

	return true;
}

void OperandRegistry::clear()
{
	for (auto &stage : resolvers)
		stage.clear();

	keywords.clear();
}

}
