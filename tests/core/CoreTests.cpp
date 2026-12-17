// Compile-verification of the planned Core/*.h|cpp bodies, run through the
// portable gate command (clang++ -std=c++20 -Wall -Wextra -Werror -g
// -fsanitize=address,undefined).

#include "../../Core/Hash.h"
#include "../../Core/ShaderRegexText.h"
#include "../../Graphics/Common/EnumName.h"
#include "../../Core/IniParam.h"
#include "../../Core/PoolIndex.h"
#include "../../Core/FlatHashMap.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace xxmi;
using namespace xxmi::core;

static void TestHash()
{
	// BitCast round-trip:
	assert(BitCastToFloat(BitCastToUint(1.5f)) == 1.5f);

	// EncodeFloat30 keeps float equality == integer equality:
	for (uint32_t i = 0; i < 1000; i += 7) {
		const float a = EncodeFloat30(i);
		const float b = EncodeFloat30(i);
		const float c = EncodeFloat30(i + 1);
		assert(a == b);
		if (i + 1 < 0x3FFFFFFF)
			assert(a != c);
	}
	// Encoding is lossy; equality is what matters:
	assert(EncodeFloat30(0x3FFFFFFEu) < EncodeFloat30(0x3FFFFFFFu));

	// Reference CRC-32C ("123456789" = 0xE3069283, check value for the
	// Castagnoli polynomial):
	assert(crc32c(0, "123456789", 9) == 0xE3069283u);
	assert(crc32c(0xFFFFFFFFu, "123456789", 9) == 0xA71C05DFu); // cross-checked against an independent C reference

	// Chained append matches single-shot over the concatenation:
	assert(crc32c(crc32c(0, "123", 3), "456789", 6) == crc32c(0, "123456789", 9));

	// FNV starts at 0, not the standard offset basis: first octet survives
	// as-is (0 * prime == 0), then h = (h * prime) ^ octet per byte
	// (cross-checked against an independent C reference):
	assert(fnv_64_buf("a", 1) == 0x61ULL);
	assert(fnv_64_buf("ab", 2) == 0x000061000000A4B1ULL);
	assert(fnv_64_buf("", 0) == 0);

	// Spatial packing round-trip:
	const uint32_t packed = PackCellCoords(1.0f, 0.0f, -1.0f, 0.125f);
	const GridPos g = UnpackCellCoords(packed);
	assert(g.x == 8 && g.y == 0 && g.z == 4088u); // -8 wraps into the 12-bit torus

	// Torus wrap distance:
	assert(SpatialDistanceChebyshev(g, UnpackCellCoords(packed)) == 0);
	constexpr GridPos far = { .x = 4095, .y = 255, .z = 4095 };
	assert(SpatialDistanceChebyshev(far, far) == 0);
	constexpr GridPos near0 = { .x = 1, .y = 1, .z = 1 };
	assert(SpatialDistanceChebyshev(near0, far) == 2); // (2, 2, 2) wrapped

	// Hamming:
	assert(HammingDistance(0, 0) == 0);
	assert(HammingDistance(0, 1) == 64);
	assert(HammingDistance(0xFFFFFFFFFFFFFFFFULL, 0) == 64);
	assert(HammingDistance(0xF0F0F0F0F0F0F0F0ULL, 0) == 64);
	assert(HammingDistance(0xFULL, 0xEULL) == 1);
	assert(HammingDistance(0xFULL, 0xF0ULL) == 8);
}

static void TestShaderRegexText()
{
	std::string text = "// shader model: 5.0\n\ndcl_temps 4\ndcl_1 void f()\n{\n}\n";
	std::string model;
		// Behaviour preserved verbatim from ShaderRegex.cpp (confirmed by a
	// debug build): for text starting with "// ..." the first find("\n")
	// lands on the line's own terminator, and the substr span collapses to
	// empty. This is the exact behaviour the shader pipeline sees today.
	assert(get_shader_model(&text, &model));
	assert(model.empty());

	std::string text2 = "x\nshader_model: ps_5_0\ny\n";
	std::string model2;
	assert(get_shader_model(&text2, &model2) && model2 == "shader_model: ps_5_0");

	size_t pos;
	assert(find_dcl_temps(&text, &pos));
	assert(get_dcl_temps(&text) == 4);
	assert(update_dcl_temps(&text, 8));
	assert(get_dcl_temps(&text) == 8);

	size_t dcl_end;
	assert(find_dcl_end(&text, &dcl_end));
	const ShaderRegexDeclarations decls = { "dcl_constantbuffer cb0[2]", "dcl_temps 8" };
	// Second entry already present after first insert -> only first patches:
	assert(insert_declarations(&text, &decls));
	assert(text.find("dcl_constantbuffer cb0[2]") != std::string::npos);

	// Preserved original quirk: when no "\ndcl_" exists, rfind's npos + 1
	// wraps to 0 and find("\n", 0) hits the first newline, so find_dcl_end
	// returns true at position 15. The Core keeps this byte-identical; do
	// not "fix" it here without checking the backend callers.
	std::string bare = "// nothing here\n";
	size_t end2;
	assert(find_dcl_end(&bare, &end2) && end2 == 15);
	// insert_declarations then inserts before the first newline:
	assert(insert_declarations(&bare, &decls));
	assert(bare.find("dcl_constantbuffer cb0[2]") != std::string::npos);
}

enum class TestFlags {
	INVALID = 0,
	A = 0b001,
	B = 0b010,
	C = 0b100,
};
SENSIBLE_ENUM(TestFlags)

static constexpr EnumName_t<const wchar_t*, TestFlags> TestFlagNames[] = {
	{ .name = L"a", .val = TestFlags::A },
	{ .name = L"b", .val = TestFlags::B },
	{ .name = L"c", .val = TestFlags::C },
	{ .name = nullptr, .val = TestFlags::INVALID },
};

static void TestEnumName()
{
	bool found;
	const TestFlags value = lookup_enum_val(TestFlagNames, L"A", 1, TestFlags::INVALID, &found);
	assert(found);
	assert(value == TestFlags::A);
	// Whole-string, case-insensitive path (_autoicmp):
	assert(lookup_enum_val(TestFlagNames, L"C", TestFlags::INVALID) == TestFlags::C);
	wchar_t buf[] = L"b";
	assert(lookup_enum_val(TestFlagNames, buf, TestFlags::INVALID) == TestFlags::B);
	// Mismatched full string misses (not a prefix match):
	assert(lookup_enum_val(TestFlagNames, L"ab", TestFlags::INVALID) == TestFlags::INVALID);

	// Prefix path (_wcsnicmp semantics):
	wchar_t prefix[] = L"ab c";
	const TestFlags prefix_flags = lookup_enum_val(TestFlagNames, prefix, 1, TestFlags::INVALID);
	assert(prefix_flags & TestFlags::A && !(prefix_flags & TestFlags::B));

	bool miss_found = true;
	const TestFlags missing = lookup_enum_val(TestFlagNames, L"zzz", TestFlags::INVALID, &miss_found);
	assert(!miss_found && missing == TestFlags::INVALID);

	// Narrow (const char*) name tables instantiate too (folded from
	// EnumNameTests.cpp; the char* enum path in IniHandler.cpp):
	{
		static constexpr EnumName_t<const char *, TestFlags> NarrowNames[] = {
			{ .name = "a", .val = TestFlags::A },
			{ .name = "b", .val = TestFlags::B },
			{ .name = nullptr, .val = TestFlags::INVALID },
		};
		assert(lookup_enum_val(NarrowNames, "b", TestFlags::INVALID) == TestFlags::B);
		assert(lookup_enum_val(NarrowNames, "B", TestFlags::INVALID) == TestFlags::B);
		assert(lookup_enum_val(NarrowNames, "zzz", TestFlags::INVALID) == TestFlags::INVALID);
	}

	// Reverse name lookup (folded from EnumNameTests.cpp):
	assert(wcscmp(lookup_enum_name(TestFlagNames, TestFlags::B), L"b") == 0);
	assert(lookup_enum_name(TestFlagNames, static_cast<TestFlags>(0b1000)) == nullptr);
}

static void TestIniParam()
{
	IniParamRef ref;
	assert(ParseIniParamName(L"x", &ref));
	assert(ref.idx == 0 && ref.component == IniParamComponent::Type::X && ref.chr() == 'x');
	assert(ref.slot() == 0);

	assert(ParseIniParamName(L"w7", &ref));
	assert(ref.idx == 7 && ref.component == IniParamComponent::Type::W);
	// XMFLOAT4-style flat slot: param 7, component w -> 7*4+3:
	assert(ref.slot() == 31);

	assert(ParseIniParamName(L"Z12", &ref));
	assert(ref.idx == 12 && ref.component == IniParamComponent::Type::Z);

	assert(!ParseIniParamName(L"", &ref));
	assert(!ParseIniParamName(L"xx", &ref));
	assert(!ParseIniParamName(L"1x", &ref));
	assert(!ParseIniParamName(L"x-", &ref));
	assert(!ParseIniParamName(L"x ", &ref));

	// Ordering matches member-pointer address order (x < y < z < w):
	const IniParamRef a(1, IniParamComponent::Type::X);
	const IniParamRef b(1, IniParamComponent::Type::Y);
	assert(a < b);
	const IniParamRef c(2, IniParamComponent::Type::X);
	assert(b < c);
}

static void TestFlatHashMap()
{
	FlatHashMap<uint32_t, size_t> map(4);
	size_t out;
	assert(!map.find(42, out));
	map.insert(42, 3);
	assert(map.find(42, out) && out == 3);
	map.insert(42, 5);
	assert(map.find(42, out) && out == 5);
	assert(map.erase(42));
	assert(!map.find(42, out));
	assert(!map.erase(42));
}

static void TestPoolIndex()
{
	// RING: signed modulo:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::RING;
		pool.Initialize(3);
		assert(pool.GetPoolSize() == 3);
		assert(pool.RingIndex(3.0f) == 0);
		assert(pool.RingIndex(-1.0f) == 2);
		assert(pool.RingIndex(0.0f) == 0);
		assert(pool.GetElementIndex(4.0f, false, false, {}) == 1);
	}

	// FIFO: stable assignment, eviction, read-miss:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.Initialize(2);

		PoolIndexEnv env;
		size_t s0 = pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		size_t s1 = pool.GetElementIndex(BitCastToFloat(22), false, true, env);
		size_t s2 = pool.GetElementIndex(BitCastToFloat(33), false, true, env);
		assert(s0 != s1);
		assert(s2 == s0); // evicts UID 11
		// Existing assignment survives:
		assert(pool.GetElementIndex(BitCastToFloat(22), false, false, env) == s1);
		// Read miss on empty pool without allocation:
		pool.allocate_slot_on_missing = false;
		assert(pool.GetElementIndex(BitCastToFloat(44), false, false, env) == SIZE_MAX);
	}

	// SPATIAL: same cell same slot, nearby reuse, frame-time scaling:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::SPATIAL;
		pool.allocate_slot_on_missing = true;
		pool.spatial_radius = 1;
		pool.Initialize(2);

		PoolIndexEnv env;
		// effective_radius = ceil(spatial_radius * frame_scale). With
		// frame_scale 1.0 the reuse radius is 1 cell; cells 0 and 80 are
		// 80 apart, an unambiguous miss.
		env.frame_scale = 1.0f;
		uint32_t cell_a = PackCellCoords(0.0f, 0.0f, 0.0f, 0.125f);
		uint32_t cell_b = PackCellCoords(0.1f, 0.0f, 0.0f, 0.125f); // same cell
		uint32_t cell_c = PackCellCoords(10.0f, 0.0f, 0.0f, 0.125f); // far: cell 80

		size_t ia = pool.GetElementIndex(BitCastToFloat(cell_a), false, true, env);
		size_t ib = pool.GetElementIndex(BitCastToFloat(cell_b), false, true, env);
		size_t ic = pool.GetElementIndex(BitCastToFloat(cell_c), false, true, env);
		assert(ia == ib);
		assert(ic != ia);
		assert(ic == 1); // second slot

		// Exact cell hit ignores radius:
		size_t ia2 = pool.GetElementIndex(BitCastToFloat(cell_a), false, false, env);
		assert(ia2 == ia);

		// Read inside radius hits, outside misses (no allocation):
		pool.allocate_slot_on_missing = false;
		size_t near_hit = pool.GetElementIndex(BitCastToFloat(cell_b), false, false, env);
		assert(near_hit == ia);
		size_t far_miss = pool.GetElementIndex(BitCastToFloat(PackCellCoords(20.0f, 0.0f, 0.0f, 0.125f)), false, false, env);
		assert(far_miss == SIZE_MAX); // cell 160, 80 from both occupied slots
	}

	// Expiry: dedup per frame, timeout erases keyed slots:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.expiration_timeout_frames = 10;
		size_t reset_count = 0;
		pool.reset_expired_elements = true;
		pool.reset_element = [&](size_t) { reset_count++; };
		pool.Initialize(2);

		PoolIndexEnv env;
		env.frame_no = 100;
		size_t s = pool.GetElementIndex(BitCastToFloat(7), false, true, env);
		assert(s != SIZE_MAX);
		assert(pool.GetLastUpdateFrame(BitCastToFloat(7), false, env) == 100);

		env.frame_no = 105; // not yet expired
		assert(pool.GetElementIndex(BitCastToFloat(7), false, false, env) == s);
		assert(reset_count == 0);

		env.frame_no = 200; // 200 - 100 > 10: expire
		// Any index call runs expiry; FIFO always allocates via
		// (last_replacement_index + 1) % pool_size, so the fresh UID lands
		// in the next slot rather than the just-freed one:
		size_t other = pool.GetElementIndex(BitCastToFloat(9), false, true, env);
		assert(other != SIZE_MAX);
		assert(reset_count == 1);
		assert(other == 1);
		assert(pool.GetLastUpdateFrame(BitCastToFloat(9), false, env) == 200);
	}

	// Read refresh: without read_refreshes_expiration reads don't postpone:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::RING;
		pool.expiration_timeout_frames = 10;
		pool.Initialize(3);

		PoolIndexEnv env;
		env.frame_no = 50;
		pool.GetElementIndex(0.0f, false, true, env);
		assert(pool.GetLastUpdateFrame(0.0f, false, env) == 50);

		env.frame_no = 60;
		pool.GetElementIndex(0.0f, false, false, env); // read, no postpone
		assert(pool.GetLastUpdateFrame(0.0f, false, env) == 50);
	}
}

int main()
{
	TestHash();
	TestShaderRegexText();
	TestEnumName();
	TestIniParam();
	TestFlatHashMap();
	TestPoolIndex();
}
