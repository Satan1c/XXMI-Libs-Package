#pragma once

#include <type_traits>
#include <cstdint>
#include <limits>
#include <cmath>
#include <cstddef>

namespace xxmi::core {

// Portable stand-in for DirectX::XMFLOAT4, so Core state needs no DirectXMath.
// The backend copies arrays of it into GPU buffers byte for byte:
// Graphics/DirectX11/globals.h asserts it matches XMFLOAT4.
struct Float4
{
	float x;
	float y;
	float z;
	float w;
};

static_assert(sizeof(Float4) == 4 * sizeof(float));
static_assert(alignof(Float4) == alignof(float));
static_assert(std::is_standard_layout_v<Float4>);
static_assert(std::is_trivially_copyable_v<Float4>);

}

namespace xxmi {

// Multiplies two ints from an ini file; false when the product does not fit an int.
// The output is left unchanged on failure.
inline bool checked_int_product(const int a, const int b, int *out)
{
	const int64_t product = static_cast<int64_t>(a) * b;

	if (product < std::numeric_limits<int>::min() || product > std::numeric_limits<int>::max())
		return false;

	*out = static_cast<int>(product);
	return true;
}

}

namespace xxmi {

// Slot numbers come from ini expressions, so they can be negative, NaN or huge.
// A plain (UINT) cast of those is undefined, and the result indexes fixed-size tables.
inline bool slot_from_float(const float value, const size_t slot_count, size_t *slot)
{
	if (!std::isfinite(value) || value < 0.0f || value >= static_cast<float>(slot_count))
		return false;

	*slot = static_cast<size_t>(value);

	return true;
}

// Offsets, sizes and draw arguments are ini expressions too:
// a value outside the range saturates and NaN becomes zero, instead of an undefined cast.
inline uint32_t uint_from_float(const float value)
{
	if (std::isnan(value) || value <= 0.0f)
		return 0;

	if (value >= static_cast<float>(std::numeric_limits<uint32_t>::max()))
		return std::numeric_limits<uint32_t>::max();

	return static_cast<uint32_t>(value);
}

inline int32_t int_from_float(const float value)
{
	if (std::isnan(value))
		return 0;

	if (value <= static_cast<float>(std::numeric_limits<int32_t>::min()))
		return std::numeric_limits<int32_t>::min();

	if (value >= static_cast<float>(std::numeric_limits<int32_t>::max()))
		return std::numeric_limits<int32_t>::max();

	return static_cast<int32_t>(value);
}

}

namespace xxmi {

// The pUAVInitialCounts entry that leaves a UAV's hidden counter alone,
// and what every resource holds until its ini section sets one.
constexpr uint32_t UAV_COUNT_KEEP = UINT32_MAX;

// A uav_counter ini value. -1 is the keep sentinel written out,
// so any other negative number is a typo, not a count of four billion.
inline bool ParseUavCounter(const int value, uint32_t *counter)
{
	if (value < -1)
		return false;

	*counter = static_cast<uint32_t>(value);
	return true;
}

} // namespace xxmi

// IniParam name parsing ("x", "y7", "w12") and the param-slot model.
// Replaces the DirectX::XMFLOAT4::* member-pointer addressing from Graphics/DirectX11/util.h ParseIniParamName with a plain float index.
//
// Storage layout: float slot = param_idx * 4 + component (0=x, 1=y, 2=z, 3=w),
// so G->iniParams[i].x == ini_params[slot_of(OverrideParam(i, X))].


namespace xxmi::core {

struct IniParamComponent {
	enum class Type { INVALID = -1, X, Y, Z, W };

	static int IndexOf(const Type t) { return static_cast<int>(t); }
	static char CharOf(const Type t) { return "xyzw"[static_cast<int>(t)]; }
	static Type FromChar(const wchar_t c)
	{
		if (c == L'x' || c == L'X')
			return Type::X;
		if (c == L'y' || c == L'Y')
			return Type::Y;
		if (c == L'z' || c == L'Z')
			return Type::Z;
		if (c == L'w' || c == L'W')
			return Type::W;
		return Type::INVALID;
	}
};

struct IniParamRef
{
	int idx;
	IniParamComponent::Type component;

	IniParamRef() : idx(0), component(IniParamComponent::Type::INVALID) {}

	IniParamRef(const int idx, const IniParamComponent::Type component) :
		idx(idx),
		component(component)
	{}

	[[nodiscard]] char chr() const
	{
		return IniParamComponent::CharOf(component);
	}

	// Flat index into std::vector<float> storage laid out XMFLOAT4-style
	// (4 components per param):
	[[nodiscard]] size_t slot() const
	{
		return static_cast<size_t>(idx) * 4 + static_cast<size_t>(IniParamComponent::IndexOf(component));
	}
};

inline bool operator<(const IniParamRef &lhs, const IniParamRef &rhs)
{
	if (lhs.idx != rhs.idx)
		return lhs.idx < rhs.idx;
	return IniParamComponent::IndexOf(lhs.component) < IniParamComponent::IndexOf(rhs.component);
}

// Parses the name of one of the IniParam constants: x, y, z, w, x1, y1, ...,
// z7, w7. Mirrors the swscanf_s("%lc%n%u%n") original exactly:
// a single component letter, then optional whitespace,
// '+' and unsigned digits to the end of the string; anything else
// (a second letter, a stray sign, a leftover character) fails.
// The index accumulates in uint32_t like %u does,
// so a 32-bit wrap matches the original's stored int;
// indices above INT_MAX only ever came from overflowed %u and reserve no realistic amount of IniParams.
inline bool ParseIniParamName(const wchar_t *name, IniParamRef *out)
{
	const IniParamComponent::Type t = IniParamComponent::FromChar(name[0]);
	if (t == IniParamComponent::Type::INVALID)
		return false;

	const wchar_t *p = name + 1;

	// Letter only, no index:
	if (*p == 0) {
		*out = IniParamRef(0, t);
		return true;
	}

	// swscanf %u skips leading whitespace and accepts a leading '+':
	while (*p == L' ' || *p == L'\t')
		p++;
	if (*p == L'+')
		p++;

	// Unsigned digits to the end of the string:
	if (*p == 0)
		return false;

	uint32_t idx = 0;
	for (; *p; p++) {
		if (*p < L'0' || *p > L'9')
			return false;
		idx = idx * 10 + (*p - L'0');
	}

	*out = IniParamRef(static_cast<int>(idx), t);
	return true;
}

}
