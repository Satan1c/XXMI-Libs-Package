// EnumName edge cases: the full-string lookup needs the whole name (1.4.6 _wcsicmp),
// the lengthed lookup stays a prefix compare (1.4.6 _wcsnicmp).
#include "Core/Overrides/Overrides.h"
#include "Core/State/CoreState.h"
#include "Common/EnumName.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi;
using namespace xxmi::core;

enum class EdgeFlags {
	INVALID = 0,
	A = 0b001,
	B = 0b010,
	C = 0b100,
};
SENSIBLE_ENUM(EdgeFlags)

static constexpr xxmi::EnumName_t<const wchar_t*, EdgeFlags> EdgeFlagNames[] = {
	{ .name = L"alpha", .val = EdgeFlags::A },
	{ .name = L"beta", .val = EdgeFlags::B },
	{ .name = L"gamma", .val = EdgeFlags::C },
	{ .name = nullptr, .val = EdgeFlags::INVALID },
};

// Sentinel-less constexpr table:
// the size-based span API is what lets tables drop the { nullptr,
// INVALID } terminator.
static constexpr xxmi::EnumName_t<const wchar_t*, EdgeFlags> EdgeFlagNoSentinel[] = {
	{ .name = L"alpha", .val = EdgeFlags::A },
	{ .name = L"beta", .val = EdgeFlags::B },
	{ .name = L"gamma", .val = EdgeFlags::C },
};

enum class ByteFlags : uint8_t {
	NONE = 0,
	LOW = 0x01,
	HIGH = 0x80,
	ALL = 0xff,
};
SENSIBLE_ENUM(ByteFlags)

enum class WordFlags : uint16_t {
	NONE = 0,
	LOW = 0x0001,
	HIGH = 0x8000,
	ALL = 0xffff,
};
SENSIBLE_ENUM(WordFlags)

// The compound operators must write only the enum they are given:
// a write through int& clears or rewrites the neighbours of a smaller enum.
template <class Flags>
struct FlagNeighbours {
	Flags first = Flags::NONE;
	Flags second = Flags::ALL;
	Flags third = Flags::ALL;
	Flags fourth = Flags::ALL;
};

template <class Flags>
static void check_compound_operators_keep_neighbours()
{
	FlagNeighbours<Flags> flags;

	flags.first |= Flags::HIGH;
	EXPECT_TRUE(flags.first == Flags::HIGH);
	flags.first |= Flags::LOW;
	flags.first &= Flags::HIGH;
	EXPECT_TRUE(flags.first == Flags::HIGH);
	flags.first ^= Flags::ALL;
	EXPECT_TRUE(static_cast<int>(flags.first) == (static_cast<int>(Flags::ALL) & ~static_cast<int>(Flags::HIGH)));
	flags.first &= Flags::NONE;
	EXPECT_TRUE(flags.first == Flags::NONE);

	EXPECT_TRUE(flags.second == Flags::ALL);
	EXPECT_TRUE(flags.third == Flags::ALL);
	EXPECT_TRUE(flags.fourth == Flags::ALL);
}

int main()
{
	check_compound_operators_keep_neighbours<ByteFlags>();
	check_compound_operators_keep_neighbours<WordFlags>();

	// Empty query misses, as _wcsicmp(L"", name) does:
	bool found;
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);

	// Exact name, then the same name in other case:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"beta", EdgeFlags::INVALID, &found), EdgeFlags::B);
	EXPECT_TRUE(found);
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"BETA", EdgeFlags::INVALID), EdgeFlags::B);
	// A prefix of an entry misses:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"bet", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);
	// Text longer than the entry misses:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"betax", EdgeFlags::INVALID), EdgeFlags::INVALID);

	// Real wide table used by the ini parsers:
	EXPECT_EQ(lookup_enum_val(ShaderHashNames, L"Embedded", ShaderHashType::INVALID), ShaderHashType::EMBEDDED);
	EXPECT_EQ(lookup_enum_val(ShaderHashNames, L"3dmigoto", ShaderHashType::INVALID), ShaderHashType::FNV);
	EXPECT_EQ(lookup_enum_val(ShaderHashNames, L"3d", ShaderHashType::INVALID), ShaderHashType::INVALID);
	EXPECT_EQ(lookup_enum_val(ShaderHashNames, L"", ShaderHashType::INVALID), ShaderHashType::INVALID);
	EXPECT_EQ(lookup_enum_val(ShaderHashNames, L"bytecodes", ShaderHashType::INVALID), ShaderHashType::INVALID);

	// Real narrow table:
	EXPECT_EQ(lookup_enum_val(TransitionTypeNames, "COSINE", TransitionType::INVALID), TransitionType::COSINE);
	EXPECT_EQ(lookup_enum_val(TransitionTypeNames, "lin", TransitionType::INVALID), TransitionType::INVALID);
	EXPECT_EQ(lookup_enum_val(TransitionTypeNames, "", TransitionType::INVALID), TransitionType::INVALID);
	EXPECT_EQ(lookup_enum_val(TransitionTypeNames, "linear2", TransitionType::INVALID), TransitionType::INVALID);

	// Prefix path (with the len parameter) uses _wcsnicmp semantics:
	wchar_t prefix[] = L"bet";
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, prefix, 3, EdgeFlags::INVALID), EdgeFlags::B);
	// A prefix longer than the entry misses:
	wchar_t longprefix[] = L"betax";
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, longprefix, 5, EdgeFlags::INVALID), EdgeFlags::INVALID);

	// Reverse lookup (lookup_enum_name): T3 must be the enum type itself
	// (SENSIBLE_ENUM provides no int == enum-class operator):
	EXPECT_EQ(lookup_enum_name(EdgeFlagNames, EdgeFlags::B), L"beta");
	EXPECT_TRUE(lookup_enum_name(EdgeFlagNames, static_cast<EdgeFlags>(0x200)) == nullptr);

	// Size-based span API on a sentinel-less constexpr table:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"GAMMA", EdgeFlags::INVALID, &found), EdgeFlags::C);
	EXPECT_TRUE(found);
	// Full-string variant with count needs the whole name:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"bet", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"", EdgeFlags::INVALID), EdgeFlags::INVALID);
	// Prefix variant with count:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"bet", 3, EdgeFlags::INVALID), EdgeFlags::B);
	// Miss returns the default and clears found:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"zzz", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);
	// Count shorter than the table truncates the scan:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 2, L"gamma", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);
	// Span reverse lookup:
	EXPECT_EQ(lookup_enum_name(EdgeFlagNoSentinel, 3, EdgeFlags::C), L"gamma");
	EXPECT_TRUE(lookup_enum_name(EdgeFlagNoSentinel, 3, static_cast<EdgeFlags>(0x200)) == nullptr);

	return 0;
}
