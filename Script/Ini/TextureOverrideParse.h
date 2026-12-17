#pragma once

#include "../../Core/Overrides/TextureOverride.h"
#include "IniDocument.h"

namespace xxmi {

struct TextureOverrideParsePolicy {
	void (*log)(const std::wstring &message);
	void (*warn)(const std::wstring &message);
	void (*dire)(const std::wstring &message);
};

extern const wchar_t *TextureOverrideIniKeys[];

void ParseFuzzyNumericMatchExpression(const wchar_t *setting, core::FuzzyMatch *matcher, const TextureOverrideParsePolicy &policy);
bool ParseTextureOverrideCommon(const wchar_t *section, TextureOverride *override, bool allow_buffer_resize, const TextureOverrideParsePolicy &policy);
bool TextureOverrideHasFuzzyKeys(const IniSections &sections, const wchar_t *section);
bool ParseTextureOverrideFuzzyMatch(const wchar_t *section, core::FuzzyResourceMatch *fuzzy, const TextureOverrideParsePolicy &policy);

}
