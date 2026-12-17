#include "ShaderOverrideParse.h"
#include "IniSettings.h"
#include "IniSectionRules.h"

#include <cstdlib>
#include <cwchar>
#include <iterator>

namespace xxmi {

using std::wstring;

static const wchar_t *true_false_overrule[] = {
	L"false", // GetIniBoolIntOrEnum will also accept 0/false/no/off
	L"true", // GetIniBoolIntOrEnum will also accept 1/true/yes/on
	L"overrule", // GetIniBoolIntOrEnum will also accept 2
};

static void check_shaderoverride_duplicates(bool duplicate, const wchar_t *id, ShaderOverride *override, std::uint64_t hash, IniSectionLog warn)
{
	int allow_duplicates;

	// Options to permit ShaderOverride sections with duplicate hashes.
	// This has to be explicitly opted in to and the section names still
	// have to be unique (or namespaced), and Note that you won't get
	// warnings of duplicate settings between the sections, but at least we
	// try not to clobber their values from earlier sections with the
	// defaults.
	allow_duplicates = GetIniBoolIntOrEnum(id, L"allow_duplicate_hash", 0, nullptr,
			nullptr, true_false_overrule, std::size(true_false_overrule), 0);

	if (allow_duplicates == 2 || override->allow_duplicate_hashes == 2) {
		// Overrule - one section said it doesn't care if any other
		// sections have the same hash. Mostly for use with third party
		// mods where a mod author may not be able to change another
		// mod directly, but has confirmed that the two are ok to work
		// together. Far from perfect since it might allow other actual
		// conflicts to go through unchecked, but a reasonable
		// compromise.
		allow_duplicates = 2;
	} else {
		// Cooperative - all sections sharing the same hash must opt in
		// and will warn if even one section does not. This is intended
		// that scripts will set this flag on any sections they create
		// so that if a user creates a ShaderOverride with the same
		// hash they will get a warning at first, but can choose to
		// allow it so that they can add their own commands without
		// having to merge them with the section from the script,
		// allowing all the auto generated sections to be grouped
		// together. The section names still have to be distinct, which
		// offers protection against scripts adding multiple identical
		// sections if run multiple times.
		allow_duplicates = allow_duplicates && override->allow_duplicate_hashes;
	}

	if (duplicate && !allow_duplicates) {
		wchar_t hash_text[17];
		std::swprintf(hash_text, std::size(hash_text), L"%16llx", static_cast<unsigned long long>(hash));
		warn(L"Possible Mod Conflict: Duplicate ShaderOverride hash=" + wstring(hash_text) +
			L"\n[" + override->first_ini_section + L"]\n[" + id +
			L"]\nIf this is intentional, add allow_duplicate_hash=true or allow_duplicate_hash=overrule to suppress warning\n");
	}

	override->allow_duplicate_hashes = allow_duplicates;
}

static void warn_deprecated_shaderoverride_options(const wchar_t *id, ShaderOverride *override, IniSectionLog notice)
{
	if (override->depth_filter != DepthBufferFilter::NONE) {
		notice(L"NOTICE: [" + wstring(id) + L"] used deprecated depth_filter option. Consider texture filtering for more flexibility:\n"
			L"\n"
			L"[" + wstring(id) + L"]\n"
			L"x = oD\n"
			L"\n"
			L"In the shader:\n"
			L"if (asint(IniParams[0].x) == asint(-0.0)) {\n"
			L"    // No depth buffer bound\n"
			L"} else {\n"
			L"    // Depth buffer bound\n"
			L"}\n"
			L"\n"
			L"Or in assembly:\n"
			L"dcl_resource_texture1d (float,float,float,float) t120\n"
			L"ld_indexable(texture1d)(float,float,float,float) r0.x, l(0, 0, 0, 0), t120.xyzw\n"
			L"ieq r0.x, r0.x, l(0x80000000)\n"
			L"if_nz r0.x\n"
			L"    // No depth buffer bound\n"
			L"else\n"
			L"    // Depth buffer bound\n"
			L"endif\n");
	}
}

// List of keys in [ShaderOverride] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
static const wchar_t *ShaderOverrideIniKeys[] = {
	L"hash",
	L"allow_duplicate_hash",
	L"depth_filter",
	L"model",
	L"disable_scissor",
	L"filter_index",
	nullptr
};
void ParseShaderOverrideSections(IniSections &ini_sections, ShaderOverrideMap &overrides,
		ShaderOverrideCompile compile, ShaderOverrideCompileLine compile_line,
		IniSectionLog log_info, IniSectionLog warn, IniSectionLog notice)
{
	IniSections::iterator lower, upper, i;
	wchar_t setting[INI_SETTINGS_BUFFER];
	const wchar_t *id;
	ShaderOverride *override;
	std::uint64_t hash;
	bool duplicate, found;
	bool disable_scissor;

	overrides.clear();

	lower = ini_sections.lower_bound(wstring(L"ShaderOverride"));
	upper = prefix_upper_bound(ini_sections, wstring(L"ShaderOverride"));
	for (i = lower; i != upper; i++) {
		id = i->first.c_str();

		log_info(L"[" + wstring(id) + L"]\n");

		hash = GetIniHash(id, L"Hash", 0, &found);
		if (!found) {
			warn(L"Section missing Hash=\n - [" + wstring(id) + L"]\n");
			continue;
		}

		duplicate = !!overrides.count(hash);
		override = &overrides[hash];
		if (!duplicate)
			override->first_ini_section = id;

		check_shaderoverride_duplicates(duplicate, id, override, hash, warn);

		override->depth_filter = GetIniEnumClass(id, L"depth_filter", DepthBufferFilter::NONE, nullptr, DepthBufferFilterNames);

		// Superior partner shader filtering that also supports a bound/unbound case
		override->filter_index = GetIniFloat(id, L"filter_index", FLT_MAX, nullptr);
		// Backup version not affected by ShaderRegex:
		override->backup_filter_index = override->filter_index;

		if (GetIniStringAndLog(id, L"model", 0, setting, INI_SETTINGS_BUFFER)) {
			wcstombs(override->model, setting, std::size(override->model));
			override->model[std::size(override->model) - 1] = '\0';
		}

		compile(id, &override->command_list, &override->post_command_list, ShaderOverrideIniKeys);

		// For backwards compatibility with Nier Automata fix,
		// translate disable_scissor into an equivalent command list:
		disable_scissor = GetIniBool(id, L"disable_scissor", false, &found);
		if (found) {
			wstring ini_namespace;
			get_section_namespace(id, &ini_namespace);

			if (disable_scissor)
				compile_line(id, L"run", L"builtincustomshaderdisablescissorclipping", &override->command_list, &ini_namespace);
			else
				compile_line(id, L"run", L"builtincustomshaderenablescissorclipping", &override->command_list, &ini_namespace);
		}

		warn_deprecated_shaderoverride_options(id, override, notice);
	}
}

}
