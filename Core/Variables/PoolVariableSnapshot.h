#pragma once

// The pure parts of binding a variable pool as a typed shader buffer:
// the value shape the ini parser accepts, the size the buffer may have,
// and the float-per-element snapshot that is uploaded.

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace xxmi::core {

// The ini parser has already lowercased the value, so this matches `$PoolFoo` too.
inline constexpr std::wstring_view POOL_BINDING_PREFIX = L"$pool";

// `$PoolFoo` binds the whole pool; `$PoolFoo[0]` is a single variable and not a binding.
inline bool IsPoolBindingValue(const std::wstring_view value)
{
	return value.starts_with(POOL_BINDING_PREFIX) && value.find(L'[') == std::wstring_view::npos;
}

// The buffer byte width is a UINT, so it has to fit once multiplied by the float size.
inline bool IsValidPoolBufferSize(const size_t pool_size)
{
	return pool_size && pool_size <= UINT32_MAX / sizeof(float);
}

// value_at(i) supplies the value of element i, already resolved to the pool default when unset.
template <typename ValueAt>
bool SnapshotPoolValues(const size_t pool_size, ValueAt value_at, std::vector<float> &values)
{
	if (!IsValidPoolBufferSize(pool_size))
		return false;

	values.resize(pool_size);

	for (size_t i = 0; i < values.size(); ++i)
		values[i] = value_at(i);

	return true;
}

}
