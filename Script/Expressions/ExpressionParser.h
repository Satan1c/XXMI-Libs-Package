#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace xxmi {

// The float token must be a view of a null-terminated string or its suffix.
bool ParseFloatToken(std::wstring_view input, float &out, std::size_t &length);
bool ParseHashToken(const std::wstring &input, std::uint64_t &out, std::size_t &length);
float WcstofWithInfinity(const wchar_t *str, wchar_t **end);

}
