#include "Script/Ini/SectionParse.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Host/IniHost.h"
#include "Core/Variables/Variables.h"
#include <cwchar>
#include <iterator>
#include "Script/Ini/ResourceDesc.h"
#include "Script/Ini/IniDocument.h"
#include "Core/FuzzyMatch.h"
#include <algorithm>
#include <cwctype>
#include <cstdlib>
#include "Core/Values.h"

namespace xxmi {

using std::wstring;

static constexpr EnumName_t<const wchar_t *, VariableFlags> VariableFlagNames[] = {
	{L"global",  VariableFlags::GLOBAL},
	{L"persist", VariableFlags::PERSIST},
	{L"locked",  VariableFlags::LOCKED},

	{nullptr,       VariableFlags::INVALID} // End of list marker
};

// Stops parsing when it hits an unrecognised keyword and returns the position without throwing any errors.
// It also doesn't modify the option_string, allowing it to be used with C++ strings.
template <class T1, class T2>
static T2 parse_enum_option_string_prefix(EnumName_t<T1, T2> const *enum_names, const T1 option_string, T1 *unrecognised)
{
	T1 ptr = option_string, cur;
	T2 ret = static_cast<T2>(0);
	T2 tmp = T2::INVALID;
	size_t len;

	if (unrecognised)
		*unrecognised = nullptr;

	while (*ptr) {
		// Skip over whitespace:
		for (; *ptr == L' '; ptr++) {}

		// Mark start of current entry:
		cur = ptr;

		// Scan until the next whitespace or end of string:
		for (; *ptr && *ptr != L' '; ptr++) {}

		// Note word length:
		len = ptr - cur;

		// Advance pointer if not at end of string:
		if (*ptr)
			ptr++;

		// Lookup the value of the current entry:
		tmp = core::lookup_enum_val<T1, T2> (enum_names, cur, len, T2::INVALID);
		if (tmp != T2::INVALID) {
			ret |= tmp;
		} else {
			if (unrecognised)
				*unrecognised = cur;
			return ret;
		}
	}
	return ret;
}

ScriptVariable *RegisterGlobalVariable(const wstring &name, const float fval, const VariableFlags flags)
{
	const auto inserted = command_list_globals.emplace(name, ScriptVariable{name, fval, flags});
	if (!inserted.second) {
		return nullptr;
	}

	if (flags & VariableFlags::PERSIST)
		persistent_variables.emplace_back(&inserted.first->second);

	wchar_t value[64];
	std::swprintf(value, std::size(value), L"%f", fval);
	LogIniSettingValue(L"global " + name, value);

	return &inserted.first->second;
}

// The Variable Name will either be in the Key if this Line also includes an assignment,
// or in raw_line if it does not.
// It is Converted to Lower Case since Ini Files are supposed to be Case Insensitive.
static wstring lowercase_line_name(const IniLine &entry)
{
	wstring name = entry.first.empty() ? entry.raw_line : entry.first;

	for (wchar_t &c : name)
		c = xxmi::ascii_tolower(c);

	return name;
}

// Registers one global declaration; a rejected line is warned about and dropped.
static void declare_global(const IniLine &entry, const wchar_t *name_pos, const VariableFlags flags,
		const IniFloatInitializer parse_float, const host::IniHostPolicy &policy)
{
	const wstring *ini_namespace = &entry.ini_namespace;
	wstring name = name_pos;

	if (!xxmi::valid_variable_name(name)) {
		if (policy.warn)
			policy.warn(L"Illegal Global Variable Name: \"" + name + L"\"\n - [Constants] @ [" + *ini_namespace + L"]\n");
		return;
	}

	if (!ini_namespace->empty())
		name = xxmi::get_namespaced_var_name_lower(name, ini_namespace);

	// Initialisation is Optional and Deferred until the Command List is Run.
	// If the Initialiser is Present and Simple.
	float fval = 0.0f;
	if (!entry.second.empty())
	{
		if (!parse_float(L"Constants", entry.first.c_str(), entry.second, fval, true, ini_namespace))
			return;
	}

	if (!RegisterGlobalVariable(name, fval, flags)) {
		if (policy.warn)
			policy.warn(L"Redeclaration of " + name + L"\n - [Constants] @ [" + *ini_namespace + L"]\n");
	}
}

void ParseConstantsSection(const IniFloatInitializer parse_float)
{
	IniSectionVector* section = nullptr;

	// The naming on this one is historical - [Constants] used to define iniParams that couldn't change,
	// then later we allowed them to be changed by key inputs and this became the initial state,
	// and now this is implemented as a command list run on immediate context creation & config reload,
	// which allows it to be used for any one time initialisation.
	const auto &policy = host::GetIniHostPolicy();
	if (policy.log_info)
		policy.log_info(L"[Constants]\n");

	// We pass this section in two stages - the first pass is only looking for global variable declarations, and the second pass is as any other command list (with one extra flag to tell it not to warn about the "global" keyword). The reason for this is so that a global variable defined in an included config file can be set from the [Constants] section in the main d3dx.ini or potentially another config file (d3dx_user.ini?). This covers cases such as setting the 3dvision2sbs mode, but still ensures that setting the variable will throw an error if 3dvision2sbs.ini was not included.

	command_list_globals.clear();
	persistent_variables.clear();
	GetIniSection(&section, L"Constants");

	// Process Globals while Compacting the Vector in-place.
	//
	// Previously each Global was Removed with vector::erase(),
	// which Shifted every Following IniLine and therefore repeatedly Assigned it's Four WStrings.
	// Instead, move each Non-Global Entry down once and Re:Size the Vector after the Pass.
	size_t write_index = 0;

	for (size_t read_index = 0; read_index < section->size(); ++read_index)
	{
		IniLine& entry = (*section)[read_index];
		const wstring name = lowercase_line_name(entry);
		const wchar_t* name_pos;

		// Globals do not Support Pre/Post since they are Declarations with Static Initialisers,
		// where Pre/Post doesn't make sense
		// (and [Constants] doesn't Support them as yet either)

		const VariableFlags flags = parse_enum_option_string_prefix<const wchar_t*, VariableFlags>
			(VariableFlagNames, name.c_str(), &name_pos);

		if (!(flags & VariableFlags::GLOBAL))
		{
			// Keep Non-Global Entries in their Original Order.
			// Move instead of Copy so the WStrings are Transferred without Allocating/Copying their Contents.
			if (write_index != read_index)
				(*section)[write_index] = std::move(entry);

			++write_index;
			continue;
		}

		// Global Entries are Intentionally not Copied into the Compacted Vector,
		// so they will not be Processed during the Second Pass.
		declare_global(entry, name_pos, flags, parse_float, policy);
	}

	// Remove the Trailing Entries left behind by the Compacting Pass.
	section->erase(section->begin() + write_index, section->end());
}

}

namespace xxmi {

static constexpr size_t kTextureHashDigits = 8;
static constexpr size_t kDhashDigits = 16;

static void warn_bad_hash(const wchar_t *section_name, const wchar_t *key, const std::wstring_view text,
		const std::wstring &error, void (*warn)(const std::wstring &))
{
	std::wstring message = L"Unable to parse ";

	message += key;
	message += L" \"";
	message += text;
	message += L"\", it never matches: ";
	message += error;
	message += L"\n - [";
	message += section_name;
	message += L"]\n";
	warn(message);
}

static void parse_hash_list(const wchar_t *section_name, const wchar_t *key, const size_t max_digits,
		std::vector<uint64_t> &out, core::FilterRules &rules, void (*warn)(const std::wstring &))
{
	wchar_t setting[INI_SETTINGS_BUFFER];

	if (!GetIniStringAndLog(section_name, key, 0, setting, INI_SETTINGS_BUFFER))
		return;

	std::wstring error;

	if (core::ParseHashList(setting, max_digits, out, error))
		return;

	out.clear();
	rules.never_matches = true;
	warn_bad_hash(section_name, key, setting, error, warn);
}

// A bad entry is left out, so the valid ones still match. Without a valid entry the filter never matches.
static void parse_dhash(const wchar_t *section_name, FilterDesc &filter, void (*warn)(const std::wstring &))
{
	wchar_t setting[INI_SETTINGS_BUFFER];
	if (!GetIniStringAndLog(section_name, L"match_dhash", 0, setting, INI_SETTINGS_BUFFER))
		return;

	std::vector<uint64_t> &dhashes = filter.rules.dhashes;

	for (const std::wstring_view entry : core::SplitTrimmed(setting, L'|')) {
		std::vector<uint64_t> parsed;
		std::wstring error;

		if (core::ParseHashList(entry, kDhashDigits, parsed, error))
			dhashes.push_back(parsed.front());
		else
			warn_bad_hash(section_name, L"match_dhash", entry, error, warn);
	}

	if (dhashes.empty())
		filter.rules.never_matches = true;
	else
		filter.match_dhash = dhashes.front();
}

// A filter with no match option, or with nothing but match_confidence, compares the dhash against 0, as it always did.
// The format narrows the resource types by itself, so only an explicit match_type counts as a type option.
static bool uses_legacy_zero_dhash(const wchar_t *section_name, const core::FilterRules &rules)
{
	wchar_t setting[INI_SETTINGS_BUFFER];
	if (GetIniString(section_name, L"match_type", nullptr, setting, INI_SETTINGS_BUFFER))
		return false;

	return rules.hashes.empty() && rules.dhashes.empty() && !rules.draw.has_draw_context_match
		&& rules.resource.Format.op == core::FuzzyMatchOp::ALWAYS && !rules.resource.constrains_fields(false);
}

// An unknown format used to leave a filter that matched nothing, so keep that.
// The option parser has warned about the format name already.
static void apply_legacy_format(const wchar_t *section_name, FilterDesc &filter)
{
	core::FilterRules &rules = filter.rules;

	if (rules.resource.Format.op == core::FuzzyMatchOp::EQUAL) {
		filter.match_format = static_cast<DxgiFormatCode>(rules.resource.Format.val);
		LogIniSettingValue(L"match_format", std::string(DxgiFormatName(filter.match_format)));
		return;
	}

	wchar_t setting[INI_SETTINGS_BUFFER];
	if (rules.resource.Format.op == core::FuzzyMatchOp::ALWAYS && GetIniString(section_name, L"match_format", nullptr, setting, INI_SETTINGS_BUFFER)) {
		filter.match_format = kDxgiFormatInvalid;
		rules.never_matches = true;
	}
}

static void ParseFilterSection(const wchar_t *section_name,
		FilterDesc &filter, void (*log)(const std::wstring &), void (*warn)(const std::wstring &))
{
	const TextureOverrideParsePolicy policy = {log, warn, warn};
	core::FilterRules &rules = filter.rules;

	rules.priority = GetIniInt(section_name, L"match_priority", 0, &rules.has_priority);

	if (!ParseTextureOverrideFuzzyMatch(section_name, &rules.resource, policy, false))
		rules.never_matches = true;
	ParseDrawCallMatch(section_name, &rules.draw, policy);
	parse_hash_list(section_name, L"match_hash", kTextureHashDigits, rules.hashes, rules, warn);
	parse_dhash(section_name, filter, warn);

	bool found = false;
	filter.match_confidence = GetIniFloat(section_name, L"match_confidence", 0.75f, &found);
	filter.match_confidence = std::min(std::max(0.0f, filter.match_confidence), 1.0f);
	rules.confidence = filter.match_confidence;
	const bool has_confidence = found;

	apply_legacy_format(section_name, filter);

	rules.legacy_zero_dhash = uses_legacy_zero_dhash(section_name, rules);
	filter.is_empty = !(has_confidence || !rules.legacy_zero_dhash);
}

void ParseFilterSections(IniSections &ini_sections, FilterLookup get_filter,
		void (*log_section)(const std::wstring &), void (*warn)(const std::wstring &))
{
	const IniSections::iterator lower = ini_sections.lower_bound(std::wstring(L"Filter"));
	const IniSections::iterator upper = prefix_upper_bound(ini_sections, std::wstring(L"Filter"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		const std::wstring section_name = i->first;

		log_section(L"[" + section_name + L"]\n");

		std::wstring filter_id(section_name);
		std::transform(filter_id.begin(), filter_id.end(), filter_id.begin(), ::towlower);

		FilterDesc &filter = get_filter(filter_id);
		filter.name = filter_id;
		ParseFilterSection(section_name.c_str(), filter, log_section, warn);
	}
}

}

namespace xxmi {

using std::wstring;

static const wchar_t *true_false_overrule[] = {
	L"false", // GetIniBoolIntOrEnum will also accept 0/false/no/off
	L"true", // GetIniBoolIntOrEnum will also accept 1/true/yes/on
	L"overrule", // GetIniBoolIntOrEnum will also accept 2
};

struct DuplicateHashWarning {
	std::uint64_t hash;
	wstring message;
};

static void check_shaderoverride_duplicates(const bool duplicate, const wchar_t *id, ShaderOverride *override, const std::uint64_t hash,
		std::vector<DuplicateHashWarning> &duplicate_warnings)
{
	int allow_duplicates;

	// Options to permit ShaderOverride sections with duplicate hashes.
	// This has to be explicitly opted in to and the section names still have to be unique (or namespaced),
	// and Note that you won't get warnings of duplicate settings between the sections,
	// but at least we try not to clobber their values from earlier sections with the defaults.
	allow_duplicates = GetIniBoolIntOrEnum(id, L"allow_duplicate_hash", 0, nullptr,
			nullptr, true_false_overrule, std::size(true_false_overrule), 0);

	if (allow_duplicates == 2 || override->allow_duplicate_hashes == 2) {
		// Overrule - one section said it doesn't care if any other sections have the same hash.
		// Mostly for use with third party mods where a mod author may not be able to change another mod directly,
		// but has confirmed that the two are ok to work together.
		// Far from perfect since it might allow other actual conflicts to go through unchecked,
		// but a reasonable compromise.
		allow_duplicates = 2;
	} else {
		// Cooperative - all sections sharing the same hash must opt in and will warn if even one section does not.
		// This is intended that scripts will set this flag on any sections they create,
		// so that if a user creates a ShaderOverride with the same hash they will get a warning at first,
		// but can choose to allow it,
		// so that they can add their own commands without having to merge them with the section from the script,
		// allowing all the auto generated sections to be grouped together.
		// The section names still have to be distinct,
		// which offers protection against scripts adding multiple identical sections if run multiple times.
		allow_duplicates = allow_duplicates && override->allow_duplicate_hashes;
	}

	if (duplicate && !allow_duplicates) {
		wchar_t hash_text[17];
		std::swprintf(hash_text, std::size(hash_text), L"%16llx", static_cast<unsigned long long>(hash));
		duplicate_warnings.push_back({ hash, L"Possible Mod Conflict: Duplicate ShaderOverride hash=" + wstring(hash_text) +
			L"\n[" + override->first_ini_section + L"]\n[" + id +
			L"]\nIf this is intentional, add allow_duplicate_hash=true or allow_duplicate_hash=overrule to suppress warning\n" });
	}

	override->allow_duplicate_hashes = allow_duplicates;
}

// Runs after every section is read, since any of them can overrule the ones before it.
static void warn_of_shaderoverride_duplicates(const std::vector<DuplicateHashWarning> &duplicate_warnings,
		const ShaderOverrideMap &overrides, const IniSectionLog warn)
{
	for (const DuplicateHashWarning &duplicate : duplicate_warnings) {
		if (overrides.at(duplicate.hash).allow_duplicate_hashes != 2)
			warn(duplicate.message);
	}
}

static void warn_deprecated_shaderoverride_options(const wchar_t *id, const ShaderOverride *override, const IniSectionLog notice)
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

// List of keys in [ShaderOverride] sections that are processed in this function.
// Used by ParseCommandList to find any unrecognised lines.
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
		const ShaderOverrideCompile compile, const ShaderOverrideCompileLine compile_line,
		const IniSectionLog log_info, const IniSectionLog warn, const IniSectionLog notice)
{
	IniSections::iterator lower, upper, i;
	wchar_t setting[INI_SETTINGS_BUFFER];
	const wchar_t *id;
	ShaderOverride *override;
	std::uint64_t hash;
	bool duplicate, found;
	bool disable_scissor;
	std::vector<DuplicateHashWarning> duplicate_warnings;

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

		check_shaderoverride_duplicates(duplicate, id, override, hash, duplicate_warnings);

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

	warn_of_shaderoverride_duplicates(duplicate_warnings, overrides, warn);
}

}

namespace xxmi {

SoundPlayOptions ParseSoundPlayOptions(const wchar_t *section_name, void (*warn)(const std::wstring &message))
{
	SoundPlayOptions options = {
		.loop = GetIniBool(section_name, L"loop", false, nullptr),
		.overlap = GetIniBool(section_name, L"overlap", false, nullptr),
		.stream = GetIniBool(section_name, L"stream", false, nullptr),
	};

	if (options.stream && options.overlap) {
		warn(L"A streamed sound has one voice, so overlap is ignored\n - [" + std::wstring(section_name) + L"]\n");
		options.overlap = false;
	}

	if (options.loop && options.overlap) {
		warn(L"An overlapping sound plays once, so loop is ignored\n - [" + std::wstring(section_name) + L"]\n");
		options.loop = false;
	}

	return options;
}

using std::wstring;

namespace {

void warn(const std::wstring &message)
{
	const auto &policy = host::GetIniHostPolicy();
	if (policy.warn)
		policy.warn(message);
}

static void ParseUavCounterKey(const wchar_t *section_name, uint32_t &uav_counter)
{
	const int value = GetIniInt(section_name, L"uav_counter", -1, nullptr);

	if (!ParseUavCounter(value, &uav_counter))
		warn(L"Invalid uav_counter: " + std::to_wstring(value) + L" (use 0 or more, or -1 to leave the count alone)\n - [" + section_name + L"]\n");
}

}

std::wstring ResourceSectionId(const wchar_t *section_name, const wchar_t *resource_id_suffix)
{
	wstring resource_id(section_name);
	if (resource_id_suffix != nullptr) {
		resource_id += L"_";
		resource_id += resource_id_suffix;
	}

	// Convert section name to lower case so our keys will be consistent in the unordered_map:
	std::transform(resource_id.begin(), resource_id.end(), resource_id.begin(), ::towlower);

	return resource_id;
}

void ParseResourceSectionDesc(const wchar_t *section_name, CustomResourceDesc &resource,
		uint32_t &uav_counter, DxgiFormatCode &runtime_format, const SectionFilenameResolver resolve_filename,
		void (*warn_option)(wchar_t *), const ResourceDataWarning warn_narrow)
{
	wchar_t setting[INI_SETTINGS_BUFFER];

	resource.max_copies_per_frame = GetIniInt(section_name, L"max_copies_per_frame", 0, nullptr);

	if (GetIniStringAndLog(section_name, L"filename", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.filename = resolve_filename(section_name, setting);
	}

	resource.override_type = GetIniEnumClass(section_name, L"type", CustomResourceType::INVALID, nullptr, CustomResourceTypeNames);

	if (GetIniString(section_name, L"format", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.override_format = ParseDxgiFormatCode(setting, true);
		if (resource.override_format == kDxgiFormatInvalid) {
			warn(L"Unknown format \"" + std::wstring(setting) + L"\"\n - [" + section_name + L"]\n");
		} else {
			LogIniSettingValue(L"format", std::string(DxgiFormatName(resource.override_format)));
		}
	}

	resource.override_color_space = GetIniEnumClass(section_name, L"color_space", CustomColorSpace::DEFAULT, nullptr, CustomColorSpaceNames);
	resource.override_width = GetIniInt(section_name, L"width", -1, nullptr);
	resource.override_height = GetIniInt(section_name, L"height", -1, nullptr);
	resource.override_depth = GetIniInt(section_name, L"depth", -1, nullptr);
	resource.override_mips = GetIniInt(section_name, L"mips", -1, nullptr);
	resource.override_array = GetIniInt(section_name, L"array", -1, nullptr);
	resource.override_msaa = GetIniInt(section_name, L"msaa", -1, nullptr);
	resource.override_msaa_quality = GetIniInt(section_name, L"msaa_quality", -1, nullptr);
	resource.override_byte_width = GetIniInt(section_name, L"byte_width", -1, nullptr);
	resource.override_stride = GetIniInt(section_name, L"stride", -1, nullptr);
	ParseUavCounterKey(section_name, uav_counter);

	resource.width_multiply = GetIniFloat(section_name, L"width_multiply", 1.0f, nullptr);
	resource.height_multiply = GetIniFloat(section_name, L"height_multiply", 1.0f, nullptr);

	if (GetIniStringAndLog(section_name, L"bind_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.override_bind_flags = ParseEnumOptionString<const wchar_t*, CustomResourceBindFlags, wchar_t*>
			(CustomResourceBindFlagNames, setting, nullptr, warn_option);
	}

	if (GetIniStringAndLog(section_name, L"misc_flags", 0, setting, INI_SETTINGS_BUFFER)) {
		resource.override_misc_flags = ParseEnumOptionString<const wchar_t*, ResourceMiscFlags, wchar_t*>
			(ResourceMiscFlagNames, setting, nullptr, warn_option);
	}

	ParseResourceInitialData(resource, section_name, runtime_format, warn_narrow);
}

}
