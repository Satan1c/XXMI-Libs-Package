#include "Core/Hash.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cctype>

namespace xxmi::core {

float EncodeFloat30(const uint32_t hash)
{
	// IEEE-754 float layout:
	//   [ sign:1 ][ exponent:8 ][ mantissa:23 ]
	//
	// We encode 30 bits as:
	//   [ exponent payload:7 ][ mantissa payload:23 ]
	//
	// The sign bit is always zero, and the exponent range is limited to [1, 128] so we never produce:
	//   exponent == 0   -> zero / subnormal values
	//   exponent == 255 -> infinity / NaN values
	//
	// This guarantees that float equality behaves exactly like integer equality for all encoded values.

	// Keep 30 bits.
	constexpr uint32_t payload_mask = 0x3FFFFFFFu; // Lower 30 bits
	const uint32_t payload = hash & payload_mask;

	// Upper 7 bits become the exponent.
	// Add 1 so the exponent range is [1, 128] instead of [0, 127].
	const uint32_t exponent = 1u + (payload >> 23);

	// Lower 23 bits become the mantissa.
	constexpr uint32_t mantissa_mask = 0x007FFFFFu; // Lower 23 bits
	const uint32_t mantissa = payload & mantissa_mask;

	// Construct the final IEEE-754 bit pattern.
	const uint32_t float_bits = (exponent << 23) | mantissa;

	return std::bit_cast<float>(float_bits);
}

uint64_t HashPointer(const void *p)
{
	auto x = reinterpret_cast<uint64_t>(p);

	x ^= x >> 33;
	x *= 0xff51afd7ed558ccdULL;  // Murmur finalizer for better bit-mixing
	x ^= x >> 33;

	return x;
}

uint32_t HashUnsigned32(uint32_t u)
{
	u ^= u >> 16;
	u *= 0x85ebca6b; // Murmur finalizer for better bit-mixing
	u ^= u >> 13;

	return u;
}

// Reflected Castagnoli polynomial 0x82F63B78.
// The build loop is integer-only and constexpr-evaluable,
// so the table is computed at compile time and initialized before dynamic initialization
// (constinit): no lazy-build race, no runtime branch on the hash path.
static constexpr std::array<uint32_t, 256> BuildCrc32cTable()
{
	std::array<uint32_t, 256> table{};

	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++)
			c = c & 1 ? 0x82F63B78u ^ (c >> 1) : c >> 1;
		table[i] = c;
	}

	return table;
}

static constinit std::array<uint32_t, 256> kCrc32cTable = BuildCrc32cTable();

uint32_t crc32c(uint32_t seed, const void *buffer, const size_t length)
{
	const auto *data = static_cast<const uint8_t*>(buffer);

	seed = ~seed;
	for (size_t i = 0; i < length; i++)
		seed = kCrc32cTable[(seed ^ data[i]) & 0xFF] ^ (seed >> 8);

	return ~seed;
}

uint64_t fnv_64_buf(const void *buf, const size_t len)
{
	uint64_t hval = 0;
	const auto *bp = static_cast<const unsigned char*>(buf);
	const auto *be = bp + len;

	// FNV-1 hash each octet of the buffer
	while (bp < be)
	{
		// 64 bit magic FNV-0 and FNV-1 prime
		constexpr uint64_t FNV_64_PRIME = 0x100000001b3ULL;

		// multiply by the 64 bit FNV magic prime mod 2^64
		hval *= FNV_64_PRIME;
		// xor the bottom with the current octet
		hval ^= static_cast<uint64_t>(*bp++);
	}
	return hval;
}

// Number of bits allocated to each axis.
constexpr uint32_t X_BITS = 12; // Points to the right.
constexpr uint32_t Y_BITS = 8;  // Points straight up.
constexpr uint32_t Z_BITS = 12; // Points away from the camera (depth increases deeper into the screen).

constexpr uint32_t X_MASK = (1u << X_BITS) - 1; // 4095
constexpr uint32_t Y_MASK = (1u << Y_BITS) - 1; // 255
constexpr uint32_t Z_MASK = (1u << Z_BITS) - 1; // 4095

constexpr uint32_t X_SIZE = 1u << X_BITS; // 4096
constexpr uint32_t Y_SIZE = 1u << Y_BITS; // 256
constexpr uint32_t Z_SIZE = 1u << Z_BITS; // 4096

constexpr uint32_t X_SHIFT = Y_BITS + Z_BITS;
constexpr uint32_t Y_SHIFT = Z_BITS;
// Z_SHIFT = 0, omitted (unused -Werror).

// Quantizes XYZ coords to grid cells.
static int32_t WorldToCell(const float v, const float cell_size)
{
	return static_cast<int32_t>(std::floor(v / cell_size));
}

// Wraps coordinate into the representable range for a given axis,
// forcing it to stay within 4096x256x4096 cells grid. Coordinates are stored modulo the axis size,
// effectively treating the grid as a torus along each dimension.
static uint32_t WrapCellCoord(const int32_t c, const uint32_t mask)
{
	return static_cast<uint32_t>(c) & mask;
}

constexpr uint32_t SIGN_BIT = 0x80000000;
// Clearing it in an id whose bits are a NaN gives the id of the cell 1024 away along x.
constexpr uint32_t NAN_ESCAPE_BIT = 0x40000000;

static bool IsNanBits(const uint32_t bits)
{
	return std::isnan(BitCastToFloat(bits));
}

// Ini scripts hold a packed cell as a float, where a NaN never compares equal,
// -1 means an unknown hash, and 0 is what a failed read returns.
static uint32_t EscapeReservedIds(const uint32_t packed)
{
	const uint32_t id = IsNanBits(packed) ? packed ^ NAN_ESCAPE_BIT : packed;

	if (id == 0 || id == BitCastToUint(-1.0f))
		return id + 1;

	return id;
}

// An escaped id has two cells, and the one nearer to the origin is the likely one:
// with the sign bit that is x = -8 to -1, the escaped cell, and without it the plain cell.
static uint32_t RestoreNanBits(const uint32_t id)
{
	const uint32_t escaped = id | NAN_ESCAPE_BIT;

	return (id & SIGN_BIT) && IsNanBits(escaped) ? escaped : id;
}

uint32_t PackCellCoords(const float x, const float y, const float z, const float cell_size)
{
	return EscapeReservedIds((WrapCellCoord(WorldToCell(x, cell_size), X_MASK) << X_SHIFT) |
		(WrapCellCoord(WorldToCell(y, cell_size), Y_MASK) << Y_SHIFT) |
		WrapCellCoord(WorldToCell(z, cell_size), Z_MASK));
}

GridPos UnpackCellCoords(const uint32_t id)
{
	const uint32_t packed = RestoreNanBits(id);

	return {
		.x = (packed >> (Y_BITS + Z_BITS)) & X_MASK,
		.y = (packed >> Z_BITS) & Y_MASK,
		 .z = packed & Z_MASK
	};
}

// Computes the shortest wrapped distance between two coordinates along a single axis.
template <uint32_t Size>
static uint32_t AxisDistance(const uint32_t a, const uint32_t b)
{
	const uint32_t d = a > b ? a - b : b - a;

	// Wrap around the torus.
	const uint32_t wrapped = Size - d;
	return d < wrapped ? d : wrapped;
}

uint32_t SpatialDistanceChebyshev(const GridPos &a, const GridPos &b)
{
	const uint32_t dx = AxisDistance<X_SIZE>(a.x, b.x);
	const uint32_t dy = AxisDistance<Y_SIZE>(a.y, b.y);
	const uint32_t dz = AxisDistance<Z_SIZE>(a.z, b.z);

	return (std::max)(dx, (std::max)(dy, dz));
}

unsigned HammingDistance(const uint64_t a, const uint64_t b)
{
	// Treat an all-zero dHash as maximally different from any non-zero dHash.
	// A zero dHash is produced when:
	// * All 64 luminance comparison operations produce zero bits.
	// * The flat-color fallback produces an all-zero RGBA value.
	// This safeguard prevents false near-matches between zero-hash images and non-zero hashes that differ in only a few bits.
	if ((a == 0) != (b == 0))
		return 64;

	return static_cast<unsigned>(std::popcount(a ^ b));
}

}

namespace xxmi {

uint64_t CalculateInputLayoutHash(const InputElementDesc *pElements, const unsigned numElements,
		const void *shaderSignature, const size_t signatureSize)
{
	uint32_t layoutHash = core::crc32c(0, &numElements, sizeof(numElements));

	for (unsigned i = 0; i < numElements; ++i)
	{
		const auto &[semanticName, semanticIndex, format, inputSlot, alignedByteOffset, inputSlotClass, instanceDataStepRate] = pElements[i];

		if (semanticName)
		{
			// Normalize semantic name the same way D3D11InputLayout does
			// (case-insensitive comparison):
			for (const char *p = semanticName; *p; ++p)
			{
				char c = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
				layoutHash = core::crc32c(layoutHash, &c, sizeof(c));
			}
		}

		layoutHash = core::crc32c(layoutHash, &semanticIndex, sizeof(semanticIndex));
		layoutHash = core::crc32c(layoutHash, &format, sizeof(format));
		layoutHash = core::crc32c(layoutHash, &inputSlot, sizeof(inputSlot));
		layoutHash = core::crc32c(layoutHash, &alignedByteOffset, sizeof(alignedByteOffset));
		layoutHash = core::crc32c(layoutHash, &inputSlotClass, sizeof(inputSlotClass));
		layoutHash = core::crc32c(layoutHash, &instanceDataStepRate, sizeof(instanceDataStepRate));
	}

	uint32_t signatureHash = 0;
	if (shaderSignature && signatureSize)
		signatureHash = core::crc32c(0, shaderSignature, signatureSize);

	return (static_cast<uint64_t>(signatureHash) << 32) | static_cast<uint64_t>(layoutHash);
}

}
