#pragma once

#include "Core/Variables/Variables.h"
#include "Script/Ini/IniDocument.h"
#include "Script/Ini/ResourceDesc.h"
#include "Core/FilterMatch.h"
#include "Core/Overrides/Overrides.h"

namespace xxmi {

using IniFloatInitializer = bool (*)(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, float &out, bool warn, const std::wstring *ini_namespace);

// Also used by pool variables, which share the persistent variable registry.
ScriptVariable *RegisterGlobalVariable(const std::wstring &name, float fval, VariableFlags flags);

// Parses global declarations and removes them from the Constants command list.
void ParseConstantsSection(IniFloatInitializer parse_float);

}

namespace xxmi {

struct FilterDesc {
	std::wstring name;
	bool is_empty = true;

	std::uint64_t match_dhash = 0;
	DxgiFormatCode match_format = 0; // DXGI_FORMAT_UNKNOWN
	float match_confidence = 0.75f;

	// Every match_ option; the scalar fields above hold the first match_dhash and match_format for script reads.
	core::FilterRules rules;
};

using FilterLookup = FilterDesc &(*)(const std::wstring &id);

// The backend owns live filter objects and provides their descriptions in-place.
void ParseFilterSections(IniSections &ini_sections, FilterLookup get_filter,
		void (*log_section)(const std::wstring &), void (*warn)(const std::wstring &));

}

namespace xxmi {

using ShaderOverrideCompile = void (*)(const wchar_t *id, ScriptProgram *pre, ScriptProgram *post,
		const wchar_t *keys[]);
using ShaderOverrideCompileLine = void (*)(const wchar_t *id, const wchar_t *key, const wchar_t *value,
		ScriptProgram *program, const std::wstring *ini_namespace);
using IniSectionLog = void (*)(const std::wstring &message);

// The backend supplies command compilation and owns the lock protecting the override map.
void ParseShaderOverrideSections(IniSections &ini_sections, ShaderOverrideMap &overrides,
		ShaderOverrideCompile compile, ShaderOverrideCompileLine compile_line,
		IniSectionLog log_info, IniSectionLog warn, IniSectionLog notice);

}

namespace xxmi {

struct TextureOverrideParsePolicy {
	void (*log)(const std::wstring &message);
	void (*warn)(const std::wstring &message);
	void (*dire)(const std::wstring &message);
};

extern const wchar_t *TextureOverrideIniKeys[];

void ParseFuzzyNumericMatchExpression(const wchar_t *setting, core::FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy);
void ParseDrawCallMatch(const wchar_t *section, core::DrawCallMatch *match, const TextureOverrideParsePolicy &policy);
void ParseTextureOverrideCommon(const wchar_t *section, TextureOverride *override, bool allow_buffer_resize, const TextureOverrideParsePolicy &policy);
bool TextureOverrideHasFuzzyKeys(const IniSections &sections, const wchar_t *section);
// default_usage adds match_usage = default when the section has none, as TextureOverride sections always have.
bool ParseTextureOverrideFuzzyMatch(const wchar_t *section, core::FuzzyResourceMatch *fuzzy, const TextureOverrideParsePolicy &policy,
		bool default_usage = true);

}

namespace xxmi {

// Fills the existing malloc/realloc buffer fields.
// Quoted text may imply an out-of-band byte format without changing the section's explicit override.
using ResourceDataWarning = void (*)(const std::string &message);

void ParseResourceInitialData(CustomResourceDesc &resource, const wchar_t *section, DxgiFormatCode &runtime_format,
		ResourceDataWarning warn_narrow);

}

namespace xxmi {

struct SoundPlayOptions {
	bool loop;
	bool overlap;
	bool stream; // Never with overlap
};

SoundPlayOptions ParseSoundPlayOptions(const wchar_t *section_name, void (*warn)(const std::wstring &message));

using SectionFilenameResolver = std::wstring (*)(const wchar_t *section_name, const wchar_t *filename);

std::wstring ResourceSectionId(const wchar_t *section_name, const wchar_t *suffix = nullptr);

// The backend inserts its live resource before calling this parser, and supplies filename resolution.
void ParseResourceSectionDesc(const wchar_t *section_name, CustomResourceDesc &resource,
		uint32_t &uav_counter, DxgiFormatCode &runtime_format, SectionFilenameResolver resolve_filename,
		void (*warn_option)(wchar_t *), ResourceDataWarning warn_narrow);

}
