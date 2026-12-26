#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The files an HLSL shader included when it was compiled, and the text form saved next to its cached binary.
// Fixes are shipped in archives that do not keep one clock, so a content hash identifies each file, not its write time.

namespace xxmi::core {

struct ShaderInclude {
	std::string path; // UTF-8
	uint64_t content_hash;

	bool operator==(const ShaderInclude &) const = default;
};

typedef std::vector<ShaderInclude> ShaderIncludeList;

// Paths inside the shader's directory are saved relative to it, so the list stays valid when the fix is moved.
// The directory ends with its separator.
std::string format_shader_includes(const ShaderIncludeList &includes, std::string_view shader_directory);

// Nothing when the text is damaged.
std::optional<ShaderIncludeList> parse_shader_includes(std::string_view text, std::string_view shader_directory);

// May report an #include that is commented out, but never misses one.
bool mentions_include(std::string_view hlsl);

}
