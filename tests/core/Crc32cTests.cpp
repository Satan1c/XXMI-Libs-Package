// Known answers and a bitwise reference for the software CRC-32C.
// The old backend called crc32c_append (ThirdPartyLibs/CRC32C):
// it inverts the seed on entry and the result on exit, as crc32c() does,
// so a result of one call is a valid seed for the next.
#include "Core/Hash.h"
#include "tests/test_support.h"

#include <array>
#include <cstdint>
#include <vector>

using namespace xxmi::core;

// Bit-at-a-time Castagnoli CRC, independent of the table in Core/Hash.cpp.
static uint32_t ReferenceCrc32c(const uint32_t seed, const uint8_t *data, const size_t length)
{
	uint32_t crc = ~seed;

	for (size_t i = 0; i < length; i++) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
	}

	return ~crc;
}

static std::vector<uint8_t> PatternBytes(const size_t length)
{
	std::vector<uint8_t> bytes(length);
	uint32_t state = 0x12345678u;

	for (uint8_t &byte : bytes) {
		state = state * 1664525u + 1013904223u;
		byte = static_cast<uint8_t>(state >> 24);
	}

	return bytes;
}

static void TestKnownAnswers()
{
	EXPECT_EQ(crc32c(0, "123456789", 9), 0xE3069283u);
	EXPECT_EQ(crc32c(0xFFFFFFFFu, "123456789", 9), 0xA71C05DFu);

	// RFC 3720 appendix B.4:
	std::array<uint8_t, 32> bytes{};
	EXPECT_EQ(crc32c(0, bytes.data(), bytes.size()), 0x8A9136AAu);

	bytes.fill(0xFF);
	EXPECT_EQ(crc32c(0, bytes.data(), bytes.size()), 0x62A8AB43u);

	for (size_t i = 0; i < bytes.size(); i++)
		bytes[i] = static_cast<uint8_t>(i);
	EXPECT_EQ(crc32c(0, bytes.data(), bytes.size()), 0x46DD794Eu);

	for (size_t i = 0; i < bytes.size(); i++)
		bytes[i] = static_cast<uint8_t>(31 - i);
	EXPECT_EQ(crc32c(0, bytes.data(), bytes.size()), 0x113FDB5Cu);
}

static void TestEmptyInput()
{
	// Inverting twice leaves the seed unchanged:
	for (const uint32_t seed : {0u, 1u, 0x80000000u, 0xE3069283u, 0xFFFFFFFFu}) {
		EXPECT_EQ(crc32c(seed, "", 0), seed);
		EXPECT_EQ(crc32c(seed, nullptr, 0), seed);
	}
}

static void TestUnalignedStarts()
{
	const std::vector<uint8_t> bytes = PatternBytes(80);

	for (size_t offset = 0; offset < 8; offset++) {
		for (const size_t length : {1u, 7u, 8u, 9u, 33u, 64u}) {
			EXPECT_EQ(crc32c(0, bytes.data() + offset, length), ReferenceCrc32c(0, bytes.data() + offset, length));
			EXPECT_EQ(crc32c(0xDEADBEEFu, bytes.data() + offset, length), ReferenceCrc32c(0xDEADBEEFu, bytes.data() + offset, length));
		}
	}
}

static void TestLengthsOneToSixtyFour()
{
	const std::vector<uint8_t> bytes = PatternBytes(64);

	for (size_t length = 1; length <= bytes.size(); length++)
		EXPECT_EQ(crc32c(0, bytes.data(), length), ReferenceCrc32c(0, bytes.data(), length));
}

static void TestChainedCalls()
{
	const std::vector<uint8_t> bytes = PatternBytes(64);
	const uint32_t whole = crc32c(0, bytes.data(), bytes.size());

	for (size_t split = 0; split <= bytes.size(); split++) {
		const uint32_t first = crc32c(0, bytes.data(), split);
		EXPECT_EQ(crc32c(first, bytes.data() + split, bytes.size() - split), whole);
	}

	// Three pieces, as the input layout hash chains its fields:
	const uint32_t a = crc32c(0, bytes.data(), 5);
	const uint32_t b = crc32c(a, bytes.data() + 5, 20);
	EXPECT_EQ(crc32c(b, bytes.data() + 25, 39), whole);
}

int main()
{
	TestKnownAnswers();
	TestEmptyInput();
	TestUnalignedStarts();
	TestLengthsOneToSixtyFour();
	TestChainedCalls();
	return 0;
}
