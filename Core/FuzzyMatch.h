#pragma once

// Fuzzy texture override matching core, moved from
// Graphics/DirectX11/Resources/ResourceHash.cpp (FuzzyMatch + matching
// logic: 1637-1910) and ResourceHash.h (FuzzyMatchOp, FuzzyMatchOperandType,
// FuzzyMatch, FuzzyMatchResourceDesc: 535-628).
//
// The backend keeps its COM-coupled wrapper (FuzzyMatchResourceDesc owns a
// TextureOverride*); this header holds the pure matching logic:
// - FuzzyMatch: the per-field matcher (op/operand/value/mask/fraction).
// - FuzzyResourceDesc: a POD view of the resource-description fields the
//   matcher reads (Usage, BindFlags, CPUAccessFlags, MiscFlags, ByteWidth,
//   StructureByteStride, MipLevels, Format, Width, Height, Depth, ArraySize,
//   SampleDesc_Count, SampleDesc_Quality). The backend fills it from each
//   D3D11_*_DESC before calling matches().
// - FuzzyResolution: the injected resolution source (width/height as int,
//   matching ResolutionInfo's -1 default which converts to UINT_MAX when
//   used as UINT).
//
// The int -> UINT conversion for RES_WIDTH/RES_HEIGHT is load-bearing:
// ResolutionInfo defaults to -1, which becomes UINT_MAX in the matcher.

#include <cstdint>

namespace xxmi::core {

enum class FuzzyMatchOp : uint32_t {
	ALWAYS,
	EQUAL,
	LESS,
	LESS_EQUAL,
	GREATER,
	GREATER_EQUAL,
	NOT_EQUAL,
};

enum class FuzzyMatchOperandType : uint32_t {
	VALUE,
	WIDTH,      // Width, Height & Depth useful for checking
	HEIGHT,     // for square/cube/rectangular textures.
	DEPTH,
	ARRAY,      // Probably not useful, but similar to depth
	RES_WIDTH,  // Useful for detecting full screen buffers
	RES_HEIGHT, // including arbitrary multiples of the resolution
};

// Injected resolution source. int (not uint32_t) because ResolutionInfo
// defaults to -1 and the matcher relies on the int -> UINT conversion.
struct FuzzyResolution {
	int width;
	int height;

	FuzzyResolution() : width(-1), height(-1) {}
	FuzzyResolution(const int w, const int h) : width(w), height(h) {}
};

// POD view of the resource-description fields the matcher reads. The
// backend fills this from D3D11_BUFFER_DESC / TEXTURE1D/2D/3D_DESC before
// calling FuzzyMatch::matches().
struct FuzzyResourceDesc {
	uint32_t Usage = 0;
	uint32_t BindFlags = 0;
	uint32_t CPUAccessFlags = 0;
	uint32_t MiscFlags = 0;
	uint32_t ByteWidth = 0;
	uint32_t StructureByteStride = 0;
	uint32_t MipLevels = 0;
	uint32_t Format = 0;
	uint32_t Width = 0;
	uint32_t Height = 0;
	uint32_t Depth = 0;
	uint32_t ArraySize = 0;
	uint32_t SampleDesc_Count = 0;
	uint32_t SampleDesc_Quality = 0;
};

class FuzzyMatch {
	[[nodiscard]] bool matches_common(uint32_t lhs, uint32_t effective) const;
public:
	FuzzyMatchOp op;
	FuzzyMatchOperandType rhs_type1;
	FuzzyMatchOperandType rhs_type2;

	// TODO: Support more operand types, such as texture/resolution
	// width/height. Maybe for advanced usage even allow an operand to be
	// an ini param so it can be changed on the fly (might be useful for
	// MEA to replace the mid-game profile switch, but I'd be surprised if
	// there isn't a better way to achieve that).
	uint32_t val;
	uint32_t mask;
	uint32_t numerator;
	uint32_t denominator;

	FuzzyMatch();
	[[nodiscard]] bool matches(uint32_t lhs, const FuzzyResourceDesc &desc, const FuzzyResolution &resolution) const;
	[[nodiscard]] bool matches_uint(uint32_t lhs) const;
};

// Resource type codes follow the legacy INI dimension vocabulary.
enum class FuzzyResourceType {
	UNKNOWN, BUFFER, TEXTURE1D, TEXTURE2D, TEXTURE3D,
};

// The per-field constraints and the types of resources that can satisfy them.
struct FuzzyResourceMatch {
	bool matches_buffer = true;
	bool matches_tex1d = true;
	bool matches_tex2d = true;
	bool matches_tex3d = true;

	// TODO: Consider making this a vector we iterate over so we only
	// process tests specified in this texture override
	FuzzyMatch Usage;               // Common
	FuzzyMatch BindFlags;           // Common
	FuzzyMatch CPUAccessFlags;      // Common
	FuzzyMatch MiscFlags;           // Common
	FuzzyMatch ByteWidth;           // Buffer+StructuredBuffer
	FuzzyMatch StructureByteStride; //        StructuredBuffer open question: I think I may have seen this later set to 0 if it was initially set on a regular buffer?
	FuzzyMatch MipLevels;           // 1D+2D+3D open question: need to check what happens for resources created with mips=0 and mips generated later
	FuzzyMatch Format;              // 1D+2D+3D
	FuzzyMatch Width;               // 1D+2D+3D
	FuzzyMatch Height;              //    2D+3D
	FuzzyMatch Depth;               //       3D
	FuzzyMatch ArraySize;           // 1D+2D
	FuzzyMatch SampleDesc_Count;    //    2D
	FuzzyMatch SampleDesc_Quality;  //    2D    open question: can anything change here if count=1?

	void set_resource_type(FuzzyResourceType type);
	bool update_types_matched();
};

} // namespace xxmi
