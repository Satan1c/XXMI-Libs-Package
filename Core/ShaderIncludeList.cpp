#include "Core/ShaderIncludeList.h"

#include <charconv>
#include <cinttypes>
#include <cstdio>

namespace xxmi::core {

// One line per file: the hash, the kind of path, the path.
static constexpr size_t HASH_DIGITS = 16;
static constexpr size_t PATH_OFFSET = HASH_DIGITS + 3;
static constexpr char RELATIVE_PATH = 'r';
static constexpr char UNCHANGED_PATH = 'u';

std::string format_shader_includes(const ShaderIncludeList &includes, const std::string_view shader_directory)
{
	std::string text;

	for (const ShaderInclude &include : includes) {
		const bool relative = !shader_directory.empty() && include.path.starts_with(shader_directory);

		char prefix[PATH_OFFSET + 1];
		std::snprintf(prefix, sizeof(prefix), "%016" PRIx64 " %c ", include.content_hash, relative ? RELATIVE_PATH : UNCHANGED_PATH);

		text += prefix;
		text += include.path.substr(relative ? shader_directory.size() : 0);
		text += '\n';
	}

	return text;
}

static std::optional<ShaderInclude> parse_line(const std::string_view line, const std::string_view shader_directory)
{
	if (line.size() <= PATH_OFFSET || line[HASH_DIGITS] != ' ' || line[PATH_OFFSET - 1] != ' ')
		return std::nullopt;

	ShaderInclude include;
	const char *hash_end = line.data() + HASH_DIGITS;
	const auto parsed = std::from_chars(line.data(), hash_end, include.content_hash, 16);
	if (parsed.ec != std::errc() || parsed.ptr != hash_end)
		return std::nullopt;

	const char kind = line[HASH_DIGITS + 1];
	if (kind != RELATIVE_PATH && kind != UNCHANGED_PATH)
		return std::nullopt;

	if (kind == RELATIVE_PATH)
		include.path = shader_directory;
	include.path += line.substr(PATH_OFFSET);

	return include;
}

std::optional<ShaderIncludeList> parse_shader_includes(std::string_view text, const std::string_view shader_directory)
{
	ShaderIncludeList includes;

	while (!text.empty()) {
		const size_t end = text.find('\n');
		if (end == std::string_view::npos)
			return std::nullopt;

		std::optional<ShaderInclude> include = parse_line(text.substr(0, end), shader_directory);
		if (!include)
			return std::nullopt;

		includes.push_back(std::move(*include));
		text.remove_prefix(end + 1);
	}

	return includes;
}

bool mentions_include(const std::string_view hlsl)
{
	for (size_t pos = hlsl.find('#'); pos != std::string_view::npos; pos = hlsl.find('#', pos + 1)) {
		const size_t directive = hlsl.find_first_not_of(" \t", pos + 1);

		if (directive != std::string_view::npos && hlsl.substr(directive).starts_with("include"))
			return true;
	}

	return false;
}

}
