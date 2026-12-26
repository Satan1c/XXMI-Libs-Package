#include "Graphics/DirectX11/Shaders/ShaderIncludeFiles.h"

#include "Core/Hash.h"
#include "Core/Logging/log.h"
#include "Core/Text.h"
#include "Graphics/DirectX11/util.h"
#include "Platform/Windows/Os/System.h"

using xxmi::core::ShaderInclude;
using xxmi::core::ShaderIncludeList;

static std::wstring include_list_path(const wchar_t *cache_path)
{
	return std::wstring(cache_path) + L".includes";
}

static std::string shader_directory(const wchar_t *cache_path)
{
	return to_utf8(std::wstring(xxmi::directory_part(cache_path)));
}

static bool file_exists(const std::wstring &path)
{
	return GetFileAttributes(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::optional<std::string> read_whole_file(const std::wstring &path)
{
	const HANDLE f = CreateFile(path.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
		return std::nullopt;

	const DWORD size = GetFileSize(f, 0);
	std::string content(size == INVALID_FILE_SIZE ? 0 : size, '\0');
	DWORD read = 0;
	const bool complete = size != INVALID_FILE_SIZE && ReadFile(f, content.data(), size, &read, 0) && read == size;
	CloseHandle(f);

	if (!complete)
		return std::nullopt;

	return content;
}

bool ShaderIncludesUnchanged(const ShaderIncludeList &includes)
{
	for (const ShaderInclude &include : includes) {
		const std::optional<std::string> content = read_whole_file(utf8_to_wstring(include.path));

		if (!content || xxmi::core::fnv_64_buf(content->data(), content->size()) != include.content_hash) {
			LogInfo("    included file changed: %s\n", include.path.c_str());
			return false;
		}
	}

	return true;
}

bool CachedShaderIncludesUnchanged(const wchar_t *cache_path, ShaderIncludeList *includes)
{
	const std::wstring list_path = include_list_path(cache_path);

	includes->clear();
	if (!file_exists(list_path))
		return true;

	const std::optional<std::string> text = read_whole_file(list_path);
	std::optional<ShaderIncludeList> saved;
	if (text)
		saved = xxmi::core::parse_shader_includes(*text, shader_directory(cache_path));

	if (!saved) {
		LogInfo("    unable to read the included files from %S\n", list_path.c_str());
		return false;
	}

	*includes = std::move(*saved);
	return ShaderIncludesUnchanged(*includes);
}

static bool save_include_list(const wchar_t *cache_path, const ShaderIncludeList &includes)
{
	const std::wstring list_path = include_list_path(cache_path);

	// A list left by an earlier version of the shader would make the new cache look stale:
	if (includes.empty())
		return !file_exists(list_path) || DeleteFile(list_path.c_str());

	FILE *fw = nullptr;
	wfopen_ensuring_access(&fw, list_path.c_str(), L"wb");
	if (!fw)
		return false;

	const std::string text = xxmi::core::format_shader_includes(includes, shader_directory(cache_path));
	const bool written = fwrite(text.data(), 1, text.size(), fw) == text.size();

	return fclose(fw) == 0 && written;
}

void ValidateCachedShader(const wchar_t *cache_path, const FILETIME *hlsl_write_time, const ShaderIncludeList &includes)
{
	// Without the write time of the HLSL file the cache counts as stale:
	// an unsaved list then costs a recompile, instead of hiding changes to the included files.
	if (!save_include_list(cache_path, includes)) {
		LogInfo("    error writing the included files of %S, it will not be used\n", cache_path);
		return;
	}

	set_file_last_write_time(cache_path, hlsl_write_time);
}
