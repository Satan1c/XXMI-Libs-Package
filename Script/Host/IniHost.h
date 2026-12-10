#pragma once

#include "../Ini/IniDocument.h"
#include "../Commands/CommandRegistry.h"

#include <span>

namespace xxmi {
namespace host {

// Graphics-agnostic INI host: the command-list parser dispatch and the
// settings getters, extracted from the legacy graphics-side IniHandler.
// Operates on IniSections/ScriptProgram only - no D3D, no globals.

// Dispatches one INI line through the command parser table in order.
// The host (backend) supplies its parser table, the IniParsePolicy pattern.
bool ParseCommandListLine(const IniCommandLine &line,
		std::span<const CommandParser> parsers);

// Settings accessors over the loaded sections. `sections` is owned by the
// host caller; GetIniSection reports whether the section exists.
bool GetIniSection(IniSections &sections, IniSectionVector **key_vals,
		const wchar_t *section);
int GetIniInt(IniSections &sections, const wchar_t *section, const wchar_t *key,
		int def, bool *found, bool warn = true);
bool GetIniBool(IniSections &sections, const wchar_t *section, const wchar_t *key,
		bool def, bool *found, bool warn = true);
float GetIniFloat(IniSections &sections, const wchar_t *section, const wchar_t *key,
		float def, bool *found);

}
}
