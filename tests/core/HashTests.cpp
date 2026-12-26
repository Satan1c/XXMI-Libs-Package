#include "Core/Hash.h"

#include <cassert>
#include <cmath>

using namespace xxmi::core;

int main()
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

	// Reference CRC-32C ("123456789" = 0xE3069283,
	// check value for the Castagnoli polynomial):
	assert(crc32c(0, "123456789", 9) == 0xE3069283u);
	assert(crc32c(0xFFFFFFFFu, "123456789", 9) == 0xA71C05DFu); // cross-checked against an independent C reference

	// Chained append matches single-shot over the concatenation:
	assert(crc32c(crc32c(0, "123", 3), "456789", 6) == crc32c(0, "123456789", 9));

	// FNV starts at 0, not the standard offset basis:
	// first octet survives as-is (0 * prime == 0), then h =
	// (h * prime) ^ octet per byte
	// (cross-checked against an independent C reference):
	assert(fnv_64_buf("a", 1) == 0x61ULL);
	assert(fnv_64_buf("ab", 2) == 0x000061000000A4B1ULL);

	// Spatial packing round-trip:
	const uint32_t packed = PackCellCoords(1.0f, 0.0f, -1.0f, 0.125f);
	const GridPos g = UnpackCellCoords(packed);
	assert(g.x == 8 && g.y == 0 && g.z == 4088u); // -8 wraps into the 12-bit torus

	// Cells -8 to -1 and 2040 to 2047 on x have the bits of a NaN, which never compares equal in an ini script.
	// They move to the cells 1024 away, and the ones next to the origin unpack to where they are:
	for (int x = -8; x < 0; x++) {
		const uint32_t id = PackCellCoords(static_cast<float>(x), 3.0f, 5.0f, 1.0f);
		const GridPos cell = UnpackCellCoords(id);

		assert(!std::isnan(BitCastToFloat(id)));
		assert(id == PackCellCoords(static_cast<float>(x - 1024), 3.0f, 5.0f, 1.0f));
		assert(cell.x == static_cast<uint32_t>(x) + 4096u && cell.y == 3 && cell.z == 5);
	}
	for (int x = 2040; x < 2048; x++) {
		const uint32_t id = PackCellCoords(static_cast<float>(x), 3.0f, 5.0f, 1.0f);

		assert(!std::isnan(BitCastToFloat(id)));
		assert(UnpackCellCoords(id).x == static_cast<uint32_t>(x) - 1024u);
	}

	// Nor can a cell be 0, a failed read, or -1, an unknown hash:
	assert(PackCellCoords(0.0f, 0.0f, 0.0f, 1.0f) == 1);
	assert(PackCellCoords(-1032.0f, 0.0f, 0.0f, 1.0f) == 0xBF800000u + 1);
	assert(PackCellCoords(-1.0f, -1.0f, -1.0f, 1.0f) == 0xBFFFFFFFu);

	// Every other cell keeps its id, infinities included:
	assert(packed == 0x00800FF8u);
	assert(PackCellCoords(0.0f, 0.0f, 1.0f, 1.0f) == 1);
	assert(PackCellCoords(-9.0f, 1.0f, 2.0f, 1.0f) == 0xFF701002u);
	assert(PackCellCoords(-8.0f, 0.0f, 0.0f, 1.0f) == 0xFF800000u);
	assert(PackCellCoords(1016.0f, 1.0f, 2.0f, 1.0f) == 0x3F801002u);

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
