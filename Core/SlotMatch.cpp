#include "Core/SlotMatch.h"

#include <cwctype>
#include <iterator>
#include <utility>

namespace xxmi::core {

namespace {

// The node limit keeps a hostile line from making the recursion in evaluation deep.
constexpr size_t kMaxNodes = 256;
constexpr unsigned kMaxNesting = 32;
constexpr size_t kHashDigits = 8;

struct BinaryLevel {
	wchar_t symbol;
	SlotMatchOp op;
};

// Loosest first: each level is made of operands of the next one.
constexpr BinaryLevel kBinaryLevels[] = {
	{ L'|', SlotMatchOp::OR },
	{ L'^', SlotMatchOp::XOR },
	{ L'&', SlotMatchOp::AND },
};

bool is_term_end(const wchar_t c)
{
	switch (c) {
	case L'|': case L'&': case L'^': case L'~': case L'!': case L'(': case L')':
		return true;
	default:
		return iswspace(c) != 0;
	}
}

constexpr bool is_hex_digit(const wchar_t c)
{
	return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

constexpr uint32_t hex_value(const wchar_t c)
{
	if (c >= L'a')
		return static_cast<uint32_t>(c - L'a') + 10;
	if (c >= L'A')
		return static_cast<uint32_t>(c - L'A') + 10;
	return static_cast<uint32_t>(c - L'0');
}

// 8 hex digits with an optional 0x prefix.
bool read_hash(std::wstring_view term, uint32_t &hash)
{
	if (term.size() > 2 && term[0] == L'0' && (term[1] == L'x' || term[1] == L'X'))
		term.remove_prefix(2);

	if (term.size() != kHashDigits)
		return false;

	uint32_t value = 0;
	for (const wchar_t c : term) {
		if (!is_hex_digit(c))
			return false;
		value = (value << 4) | hex_value(c);
	}

	hash = value;
	return true;
}

class Parser {
public:
	Parser(const std::wstring_view text, const SlotMatchResolver &resolver, SlotMatchTree &tree, SlotMatchError &error) :
		m_text(text),
		m_resolver(resolver),
		m_tree(tree),
		m_error(error)
	{
	}

	bool Parse()
	{
		m_tree.nodes.clear();

		if (!ParseLevel(0))
			return false;

		SkipSpace();

		if (m_pos < m_text.size())
			return Fail(m_text[m_pos] == L')' ? L"Unmatched )" : L"Expected an operator, got `" + Rest() + L"`");

		return true;
	}

private:
	const std::wstring_view m_text;
	const SlotMatchResolver &m_resolver;
	SlotMatchTree &m_tree;
	SlotMatchError &m_error;
	size_t m_pos = 0;
	unsigned m_nesting = 0;

	bool Fail(std::wstring message)
	{
		m_error.message = std::move(message);
		m_error.position = m_pos;
		return false;
	}

	std::wstring Rest() const { return std::wstring(m_text.substr(m_pos)); }

	void SkipSpace()
	{
		while (m_pos < m_text.size() && iswspace(m_text[m_pos]))
			++m_pos;
	}

	wchar_t Peek()
	{
		SkipSpace();
		return m_pos < m_text.size() ? m_text[m_pos] : L'\0';
	}

	uint32_t Root() const { return static_cast<uint32_t>(m_tree.nodes.size() - 1); }

	bool Push(const SlotMatchNode &node)
	{
		if (m_tree.nodes.size() >= kMaxNodes)
			return Fail(L"The Match expression is too long");

		m_tree.nodes.push_back(node);
		return true;
	}

	bool ParseLevel(const size_t level)
	{
		if (level == std::size(kBinaryLevels))
			return ParseUnary();

		if (!ParseLevel(level + 1))
			return false;

		while (Peek() == kBinaryLevels[level].symbol) {
			const uint32_t left = Root();
			++m_pos;

			if (!ParseLevel(level + 1))
				return false;

			if (!Push({ kBinaryLevels[level].op, left, Root() }))
				return false;
		}

		return true;
	}

	bool ParseUnary()
	{
		const wchar_t c = Peek();

		if (c != L'~' && c != L'!')
			return ParsePrimary();

		++m_pos;

		if (!Enter() || !ParseUnary())
			return false;

		--m_nesting;
		return Push({ SlotMatchOp::NOT, Root(), 0 });
	}

	bool Enter()
	{
		if (++m_nesting > kMaxNesting)
			return Fail(L"The Match expression is nested too deeply");

		return true;
	}

	bool ParsePrimary()
	{
		if (Peek() != L'(')
			return ParseTerm();

		++m_pos;

		if (!Enter() || !ParseLevel(0))
			return false;

		if (Peek() != L')')
			return Fail(L"Missing )");

		++m_pos;
		--m_nesting;
		return true;
	}

	// A name may start with a namespace, whose first segment can hold any character:
	// `\path\to\mod.ini\FilterA`.
	size_t FindTermEnd(const size_t start) const
	{
		size_t pos = start;

		if (m_text[pos] == L'\\') {
			const size_t close = m_text.find(L'\\', pos + 1);
			pos = close == std::wstring_view::npos ? m_text.size() : close + 1;
		}

		while (pos < m_text.size() && !is_term_end(m_text[pos]))
			++pos;

		return pos;
	}

	bool ParseTerm()
	{
		if (m_pos >= m_text.size())
			return Fail(L"Expected a filter name or a texture hash");

		if (is_term_end(m_text[m_pos]))
			return Fail(L"Expected a filter name or a texture hash, got `" + std::wstring(1, m_text[m_pos]) + L"`");

		const size_t start = m_pos;
		const size_t end = FindTermEnd(start);
		const std::wstring_view term = m_text.substr(start, end - start);
		m_pos = end;

		uint32_t hash = 0;
		if (read_hash(term, hash))
			return Push({ SlotMatchOp::HASH, hash, 0 });

		if (iswdigit(term[0])) {
			m_pos = start;
			return Fail(L"Not a texture hash: `" + std::wstring(term) + L"` (a hash is 8 hex digits)");
		}

		return ParseFilterName(term, start);
	}

	bool ParseFilterName(const std::wstring_view name, const size_t start)
	{
		uint32_t filter = 0;

		if (!m_resolver.resolve || !m_resolver.resolve(m_resolver.context, name, filter)) {
			m_pos = start;
			return Fail(L"Unknown filter: " + std::wstring(name));
		}

		return Push({ SlotMatchOp::FILTER, filter, 0 });
	}
};

bool evaluate_node(const SlotMatchTree &tree, const SlotMatchLeaves &leaves, const uint32_t index)
{
	const SlotMatchNode &node = tree.nodes[index];

	switch (node.op) {
	case SlotMatchOp::HASH:
	case SlotMatchOp::FILTER:
		return leaves.test(leaves.context, node);
	case SlotMatchOp::NOT:
		return !evaluate_node(tree, leaves, node.a);
	case SlotMatchOp::AND:
		return evaluate_node(tree, leaves, node.a) && evaluate_node(tree, leaves, node.b);
	case SlotMatchOp::OR:
		return evaluate_node(tree, leaves, node.a) || evaluate_node(tree, leaves, node.b);
	case SlotMatchOp::XOR:
		return evaluate_node(tree, leaves, node.a) != evaluate_node(tree, leaves, node.b);
	}

	return false;
}

} // namespace

bool ParseSlotMatch(const std::wstring_view text, const SlotMatchResolver &resolver, SlotMatchTree &tree, SlotMatchError &error)
{
	Parser parser(text, resolver, tree, error);

	return parser.Parse();
}

bool EvaluateSlotMatch(const SlotMatchTree &tree, const bool slot_has_resource, const SlotMatchLeaves &leaves)
{
	if (!slot_has_resource || tree.nodes.empty() || !leaves.test)
		return false;

	return evaluate_node(tree, leaves, static_cast<uint32_t>(tree.nodes.size() - 1));
}

} // namespace xxmi::core
