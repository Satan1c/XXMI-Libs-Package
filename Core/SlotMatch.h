#pragma once

// The argument of `<slot>->Match(...)`: filter names and texture hashes joined by `~ ! & ^ |` and parentheses.
// The tree is built once when the ini loads, so a draw call evaluates it without allocating.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace xxmi::core {

enum class SlotMatchOp : uint8_t {
	HASH,
	FILTER,
	NOT,
	AND,
	XOR,
	OR,
};

struct SlotMatchNode {
	SlotMatchOp op = SlotMatchOp::HASH;
	// HASH: the texture hash. FILTER: the index the resolver gave the name.
	// NOT: the operand node. AND, XOR, OR: the left operand node.
	uint32_t a = 0;
	// AND, XOR, OR: the right operand node.
	uint32_t b = 0;
};

// Nodes are in post-order: the root is the last one, and an operand sits before the node that uses it.
struct SlotMatchTree {
	std::vector<SlotMatchNode> nodes;
};

// Maps a filter name to the index the tree keeps for it; false for an unknown name.
// Non-owning: it only has to outlive the ParseSlotMatch call.
struct SlotMatchResolver {
	bool (*resolve)(void *context, std::wstring_view name, uint32_t &filter) = nullptr;
	void *context = nullptr;
};

struct SlotMatchError {
	std::wstring message;
	// Offset in the parsed text of the character the message is about.
	size_t position = 0;
};

// A term of exactly 8 hex digits, with an optional 0x, is a texture hash even when a filter has that name.
// Any other term that starts with a digit is an error, since only hashes are numbers here.
[[nodiscard]] bool ParseSlotMatch(std::wstring_view text, const SlotMatchResolver &resolver, SlotMatchTree &tree,
		SlotMatchError &error);

// Tests one HASH or FILTER node against the resource being matched.
struct SlotMatchLeaves {
	bool (*test)(void *context, const SlotMatchNode &leaf) = nullptr;
	void *context = nullptr;
};

// `&` and `|` stop at the first operand that decides the result, so the leaf they skip is never tested.
// `^` tests both.
// An empty slot reads as false whatever the expression, `~` included, and no leaf is tested.
[[nodiscard]] bool EvaluateSlotMatch(const SlotMatchTree &tree, bool slot_has_resource, const SlotMatchLeaves &leaves);

} // namespace xxmi::core
